#include "config.hpp"
#include "config_internal.hpp"
#include "config_json_codec.hpp"

#include "diag_logger.hpp"
#include "engine_client_policy_sync.hpp"
#include "language_alias.hpp"
#include "telemetry_payload.hpp"
#include "unicode_utils.hpp"
#include "win32_input.hpp"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <mutex>
#include <sstream>
#include <windows.h>
#include <shlobj.h>
#include <objbase.h>
#include <bcrypt.h>

namespace emebalachat {

using config_detail::CapOpenAiConfigField;
using config_detail::CapUserLanguageField;
using config_detail::CleanUserLanguageField;
using config_detail::kOpenAiMigrationNameTemplate;
using config_detail::ClampOpenAiTemperature;
using config_detail::MakeSystemPromptScopeState;
using config_detail::TrimAsciiSpaceView;
using config_detail::UnboundAppConfigFallback;
using config_json::EscapeJsonString;
using config_json::SimpleJsonReader;

// 261226_0001 Wave 4a Unit G: the schema version the config consent state
// machine compares against. Byte-equal to telemetry::kTelemetrySchemaVersion
// (pinned by tests/telemetry_client_tests.inc); duplicated as a plain constant
// so this TU never calls a telemetry symbol in EMEBALA_TELEMETRY=OFF builds.
inline constexpr int kConfigTelemetrySchemaVersion = 1;
inline constexpr const char* kConfigTelemetryPolicyVersion =
    telemetry::kTelemetryPolicyVersion;
inline constexpr const char* kConfigTelemetrySchemaHash =
    telemetry::kTelemetrySchemaHash;

namespace {

// REQ-043: parse the nested "engine_host" object captured verbatim by the
// codec reader. Existing-field convention applies: absent keys keep the
// current (default-initialized) values; a malformed block keeps ALL defaults;
// idle_exit_ms is validated as an integer — 0/negative restore the default
// policy, values above the 24h ceiling clamp, unparseable resets to default
// (the top_k clamp/reset precedent).
// REQ-060: worker_idle_ms follows the same shape — 0/negative restore the
// 90000 default policy, values below the 5 s floor clamp up, values above
// the 24h ceiling clamp down, unparseable resets to default. warmup is
// strict true-only (any non-"true" literal -> false, the enabled/spawn
// discipline).
void ParseEngineHostBlock(const std::string& raw, EngineHostConfig& out) {
    SimpleJsonReader reader(raw);
    std::vector<std::pair<std::string, std::string>> pairs;
    if (!reader.ParseObject(pairs)) {
        return; // malformed block: keep defaults
    }
    for (const auto& [k, v] : pairs) {
        if (k == "enabled") {
            out.enabled = (v == "true");
        } else if (k == "spawn") {
            out.spawn = (v == "true");
        } else if (k == "idle_exit_ms") {
            try {
                const long long ms = std::stoll(v);
                if (ms <= 0) {
                    out.idle_exit_ms = 600000; // 0 means "use the default policy"
                } else if (ms > 86400000LL) {
                    out.idle_exit_ms = 86400000; // 24 h ceiling
                } else {
                    out.idle_exit_ms = static_cast<int>(ms);
                }
            } catch (...) {
                out.idle_exit_ms = 600000; // unparseable -> default
            }
        } else if (k == "worker_idle_ms") {
            // REQ-060: translation-worker idle eviction budget.
            try {
                const long long ms = std::stoll(v);
                if (ms <= 0) {
                    out.worker_idle_ms = 90000; // 0 means "use the default policy"
                } else if (ms < 5000) {
                    out.worker_idle_ms = 5000; // 5 s floor
                } else if (ms > 86400000LL) {
                    out.worker_idle_ms = 86400000; // 24 h ceiling
                } else {
                    out.worker_idle_ms = static_cast<int>(ms);
                }
            } catch (...) {
                out.worker_idle_ms = 90000; // unparseable -> default
            }
        } else if (k == "warmup") {
            // REQ-060: strict true-only, same discipline as enabled/spawn.
            out.warmup = (v == "true");
        }
    }
}

// ---- 261122_0001 fix-A1 (R1-03): the OpenAI block/profile FIELD CAPS --------
//
// ApplyOpenAiConfigPair below is the shared parse choke point for BOTH the
// active "openai" block and every "openai_profiles" entry (the B-U1 contract:
// an entry body IS the block shape plus "name"), so capping here bounds every
// load-time copy of these fields at once. The caps sit far above any honest
// value (a base URL, a model id, a base64 DPAPI blob — real-world values are
// tens to low-hundreds of bytes) yet keep a hostile hand-edited config from
// feeding multi-MB strings x kMaxOpenAiProfiles into load-time copies and
// per-chunk request bodies (the R1-03 finding). Truncation (not drop) at a
// UTF-8 code-point boundary, the kMaxUserLanguage* cap precedent; honest
// configs never reach the caps, so no behavior changes for them.
constexpr std::size_t kMaxOpenAiBaseUrlConfigBytes = 2048;
constexpr std::size_t kMaxOpenAiModelConfigBytes = 512;
constexpr std::size_t kMaxOpenAiApiKeyDpapiConfigBytes = 16384;
// V10F-R1 F-17: the http_consent_origin scope ("host:port") is bounded like
// the other openai strings, so a hand-edited config cannot smuggle a
// multi-MB value that rides verbatim into every consent check + rewrite.
// 256 is far above any real host:port (DNS <= 253 + ":65535") yet bounded.
constexpr std::size_t kMaxOpenAiHttpConsentOriginConfigBytes = 256;

// Byte cap that never splits a UTF-8 code point (CapUserLanguageField's rule
// restated beside this choke point so this anonymous namespace stays
// independent of the P9a domain helper in config.cpp).
std::string CapOpenAiConfigField(std::string_view text, std::size_t max_bytes) {
    if (text.size() <= max_bytes) {
        return std::string(text);
    }
    std::size_t pos = 0;
    std::size_t last_boundary = 0;
    while (pos < text.size()) {
        std::size_t consumed = 1;
        language_alias_detail::DecodeUtf8CodePoint(text, pos, consumed);
        pos += consumed;
        if (pos > max_bytes) {
            break;
        }
        last_boundary = pos;
    }
    return std::string(text.substr(0, last_boundary));
}

// 261122_0001 fix-A1 (R1-03): the integrity digest's only trustworthy wire
// shape — exactly 64 lowercase hex chars. Anything else (wrong length,
// uppercase, non-hex, empty) fails CLOSED: the digest is dropped TOGETHER
// with the key material it vouches for (see ApplyOpenAiConfigPair).
bool IsOpenAiSha256DigestWellFormed(std::string_view digest) {
    if (digest.size() != 64) {
        return false;
    }
    for (const char c : digest) {
        const bool hex = (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f');
        if (!hex) {
            return false;
        }
    }
    return true;
}

// REQ-045 P4-3 (design §3b): applies ONE parsed key/value pair of the OpenAI
// block to `out`. Shared by ParseOpenAiBlock (the active "openai" block) and
// the 261122_0001 B-U1 profile-entry parser: an openai_profiles entry body IS
// the openai block shape plus "name", so the two parsers must agree on the
// exact field semantics (lenient absent-key posture, the reasoning_effort
// clamp, the 261122_0001 fix-A1 field caps + digest shape check) and this
// function is that single source of truth. 261128_0001: the opt-in
// temperature pair ("send_temperature"/"temperature") is deliberately NOT
// routed through here — it cannot live on the frozen OpenAiConfig shape, so
// ParseOpenAiTemperatureControls (active block) and ParseOpenAiProfileEntry
// (entries) handle it directly with the shared ClampOpenAiTemperature choke.
void ApplyOpenAiConfigPair(const std::string& k, const std::string& v, OpenAiConfig& out) {
    if (k == "base_url") {
        // 261122_0001 fix-A1 (R1-03): cap at the shared choke point.
        out.base_url = CapOpenAiConfigField(v, kMaxOpenAiBaseUrlConfigBytes);
    } else if (k == "model") {
        out.model = CapOpenAiConfigField(v, kMaxOpenAiModelConfigBytes);
    } else if (k == "api_key_dpapi") {
        out.api_key_dpapi = CapOpenAiConfigField(v, kMaxOpenAiApiKeyDpapiConfigBytes);
    } else if (k == "api_key_sha256") {
        // 261122_0001 fix-A1 (R1-03, fail-closed): the digest must be exactly
        // 64 lowercase hex chars; ANYTHING else means the pair is untrustworthy
        // and both key fields clear together (a half-pair is the refuse-
        // forever shape, REQ-050 b6f98da / REQ-051 pair atomicity — never
        // leave a blob whose integrity claim failed, and never a digest
        // vouching for a blob that is not there). Honest saves always write a
        // well-formed pair, so this only bites hand-edited files. A dpapi
        // value listed AFTER a malformed digest lands without a digest, the
        // same state omitting the digest key entirely already produces
        // (WithUnprotectedKey skips the check for an empty sha256), so no new
        // runtime capability is introduced.
        if (IsOpenAiSha256DigestWellFormed(v)) {
            out.api_key_sha256 = v;
        } else {
            out.api_key_sha256.clear();
            out.api_key_dpapi.clear();
        }
    } else if (k == "http_consent_given") {
        out.http_consent_given = (v == "true");
    } else if (k == "reasoning_effort") {
        // 261121_0001 U-H (contract C2): the reasoning effort sent to the
        // OpenAI-compatible endpoint. "" (absent key, empty value) means
        // "send no reasoning_effort at all" - the mandatory default,
        // because a non-reasoning model answers HTTP 400 to that key. Any
        // other value is kept, bounded by the clamp below: which efforts a
        // gateway accepts is only known from its own /v1/models metadata,
        // so a whitelist here could reject a value the server itself
        // advertised. The value is JSON-escaped on the write side, so it
        // can never break the file.
        //
        // G-2 (261121_0001 fix round 2, SEC-F02): clamp the READ to
        // kMaxOpenAiReasoningEffortConfigChars. Legitimate tokens are
        // <= 8 chars (none|minimal|low|medium|high|xhigh); the settings
        // combo caps its items at 32. A hand-edited (hostile) config.json
        // could otherwise carry a multi-MB value that rides verbatim into
        // EVERY per-chunk request body and every config rewrite. 64 is
        // far above any real token yet bounded, and the truncation (not
        // drop) keeps a long-but-real token usable in diagnosis.
        constexpr std::size_t kMaxOpenAiReasoningEffortConfigChars = 64;
        out.reasoning_effort = (v.size() <= kMaxOpenAiReasoningEffortConfigChars)
                                   ? v
                                   : v.substr(0, kMaxOpenAiReasoningEffortConfigChars);
    } else if (k == "explain_reasoning_effort") {
        // 261229_0002 Wave 5: the Explain leg's own effort, the SAME free
        // string + 64-char clamp as reasoning_effort (an explain-only override;
        // "" = follow the translate block's effort). The profile-entry parser
        // rides this choke point too, so a library entry carrying the key
        // populates the same field — it is ignored there (the explain run
        // reads the ACTIVE block only), exactly like reasoning_effort.
        constexpr std::size_t kMaxOpenAiReasoningEffortConfigChars = 64;
        out.explain_reasoning_effort =
            (v.size() <= kMaxOpenAiReasoningEffortConfigChars)
                ? v
                : v.substr(0, kMaxOpenAiReasoningEffortConfigChars);
    }
}

// REQ-045 P4-3 (design §3b): parse the nested "openai" object captured
// verbatim by the reader (same convention as ParseEngineHostBlock above).
// Absent keys keep the default-initialized values; a malformed block keeps
// ALL defaults. The key is stored DPAPI-protected (never cleartext); the
// digest is expected to be exactly 64 lowercase hex chars when present.
void ParseOpenAiBlock(const std::string& raw, OpenAiConfig& out) {
    SimpleJsonReader reader(raw);
    std::vector<std::pair<std::string, std::string>> pairs;
    if (!reader.ParseObject(pairs)) {
        return; // malformed block: keep defaults
    }
    for (const auto& [k, v] : pairs) {
        ApplyOpenAiConfigPair(k, v, out);
    }
}

// V10F-R1 F-17: reads the "http_consent_origin" key out of the raw nested
// "openai" block text. Kept OUT of ApplyOpenAiConfigPair on purpose: that
// choke point feeds BOTH the active block and the openai_profiles entry
// parser, and the consent scope is a property of the ACTIVE block only (a
// profile-library entry is a passive record; its boolean http_consent_given
// stays the legacy shape). Absent key or malformed block -> "" (the
// compile-time default). The value is capped at the shared UTF-8-safe
// boundary like the other openai strings.
std::string ParseOpenAiHttpConsentOrigin(const std::string& raw) {
    SimpleJsonReader reader(raw);
    std::vector<std::pair<std::string, std::string>> pairs;
    if (!reader.ParseObject(pairs)) {
        return {};
    }
    for (const auto& [k, v] : pairs) {
        if (k == "http_consent_origin") {
            return CapOpenAiConfigField(v, kMaxOpenAiHttpConsentOriginConfigBytes);
        }
    }
    return {};
}

// ---- 261128_0001 (v0.10.11): the OpenAI opt-in temperature pair ------------
//
// The pair lives OUTSIDE ApplyOpenAiConfigPair on purpose: that choke point
// writes into OpenAiConfig, which src/openai_compatible_client.hpp owns (the
// http_consent_origin file-boundary rule). The ACTIVE block reads the pair
// from the raw block text below (ParseOpenAiHttpConsentOrigin's posture);
// each openai_profiles entry reads the same two key names in
// ParseOpenAiProfileEntry (the entry body is the block shape plus "name", so
// both surfaces carry identical keys and semantics).


// Text -> clamped float at the JSON choke point (the SEC-B posture): stof
// throws on junk -> default; "nan"/"inf" parse but are non-finite -> default.
float ParseOpenAiTemperatureText(const std::string& v) {
    try {
        return ClampOpenAiTemperature(std::stof(v));
    } catch (...) {
        return 0.2f;
    }
}

// Reads the pair out of the raw nested "openai" block text. Absent keys or a
// malformed block -> the compile-time defaults (false / 0.2f): a
// pre-261128_0001 config.json loads with the opt-in OFF, so no request bytes
// change until the user enables it (unknown block keys are ignored by
// construction — only the two names are matched).
// 261229_0002 Wave 5: the struct ALSO carries the Explain leg's own pair
// (explain_send_temperature / explain_temperature, same names + semantics as
// the translate pair; the effort sibling rides ApplyOpenAiConfigPair). Both
// pairs default OFF so a pre-Wave-5 file loads with the Explain body
// byte-identical to the translate block's defaults (the old leak of the
// translate pair into the explain leg ends only when the user opts in here).
struct OpenAiTemperatureControls {
    bool send_temperature = false;
    float temperature = 0.2f;
    bool explain_send_temperature = false;
    float explain_temperature = 0.2f;
};

OpenAiTemperatureControls ParseOpenAiTemperatureControls(const std::string& raw) {
    OpenAiTemperatureControls out;
    SimpleJsonReader reader(raw);
    std::vector<std::pair<std::string, std::string>> pairs;
    if (!reader.ParseObject(pairs)) {
        return out; // malformed block: keep defaults
    }
    for (const auto& [k, v] : pairs) {
        if (k == "send_temperature") {
            // Same tolerant-bool posture as http_consent_given: only the
            // exact string "true" reads as true.
            out.send_temperature = (v == "true");
        } else if (k == "temperature") {
            out.temperature = ParseOpenAiTemperatureText(v);
        } else if (k == "explain_send_temperature") {
            out.explain_send_temperature = (v == "true");
        } else if (k == "explain_temperature") {
            out.explain_temperature = ParseOpenAiTemperatureText(v);
        }
    }
    return out;
}


} // namespace
namespace {

// Skips JSON trivia (whitespace plus the // and /* */ comments this reader
// supports everywhere else), starting at `pos`.
std::size_t SkipDeclaredLanguagesTrivia(std::string_view text, std::size_t pos) {
    while (pos < text.size()) {
        const char c = text[pos];
        if (std::isspace(static_cast<unsigned char>(c))) {
            ++pos;
        } else if (c == '/' && pos + 1 < text.size() && text[pos + 1] == '/') {
            pos += 2;
            while (pos < text.size() && text[pos] != '\n') {
                ++pos;
            }
        } else if (c == '/' && pos + 1 < text.size() && text[pos + 1] == '*') {
            pos += 2;
            while (pos + 1 < text.size() && !(text[pos] == '*' && text[pos + 1] == '/')) {
                ++pos;
            }
            pos = (pos + 1 < text.size()) ? pos + 2 : text.size();
        } else {
            break;
        }
    }
    return pos;
}

// Parses the raw captured value of "openai_declared_languages" - a JSON array
// of strings - into the RAW tokens the sanitizer then canonicalizes. Nothing is
// trusted: a non-array value, a non-string element, a truncated escape or an
// unterminated group stops the walk and the tokens collected so far are kept.
// A malformed declaration therefore reads as "not declared" (or as its valid
// prefix) instead of failing the whole load, the same lenient posture
// ParseOpenAiBlock takes with a malformed nested block. Never logs content.
std::vector<std::string> ParseOpenAiDeclaredLanguagesArray(std::string_view raw) {
    std::vector<std::string> tokens;
    std::size_t pos = SkipDeclaredLanguagesTrivia(raw, 0);
    if (pos >= raw.size() || raw[pos] != '[') {
        return tokens; // not an array: nothing declared
    }
    ++pos;
    bool needs_comma = false;
    while (true) {
        pos = SkipDeclaredLanguagesTrivia(raw, pos);
        if (pos >= raw.size()) {
            return tokens; // unterminated array
        }
        if (raw[pos] == ']') {
            return tokens;
        }
        if (needs_comma) {
            if (raw[pos] != ',') {
                return tokens; // missing separator: stop, keep the prefix
            }
            ++pos;
            pos = SkipDeclaredLanguagesTrivia(raw, pos);
            if (pos < raw.size() && raw[pos] == ']') {
                return tokens; // trailing comma
            }
        }
        if (pos >= raw.size() || raw[pos] != '\"') {
            return tokens; // non-string element
        }
        ++pos;
        std::string token;
        bool closed = false;
        while (pos < raw.size()) {
            const char c = raw[pos++];
            if (c == '\"') {
                closed = true;
                break;
            }
            if (c != '\\') {
                token += c;
                continue;
            }
            if (pos >= raw.size()) {
                return tokens; // truncated escape
            }
            const char esc = raw[pos++];
            switch (esc) {
                case '\"': token += '\"'; break;
                case '\\': token += '\\'; break;
                case '/': token += '/'; break;
                case 'b': token += '\b'; break;
                case 'f': token += '\f'; break;
                case 'n': token += '\n'; break;
                case 'r': token += '\r'; break;
                case 't': token += '\t'; break;
                case 'u': {
                    // Same escape decoder the object reader uses (lone
                    // surrogates -> U+FFFD, truncated/non-hex fails).
                    if (!AppendJsonUnicodeEscape(token, raw, pos)) {
                        return tokens;
                    }
                    break;
                }
                default: token += esc; break;
            }
        }
        if (!closed) {
            return tokens; // unterminated string
        }
        tokens.push_back(std::move(token));
        needs_comma = true;
    }
}

} // namespace

namespace {

// 261230 (vision trust): reads the "vision_trusted_models" key out of the raw
// nested "openai" block text (the ParseOpenAiHttpConsentOrigin posture: the
// ACTIVE block only, so a profile-library entry carrying the key is ignored).
// Absent key or malformed block -> empty list (no trust entries). The value is
// a JSON array of strings collected by the shared array walker; the normalizer
// applies the cap / trim / origin|model binding rules.
std::vector<std::string> ParseOpenAiVisionTrustedModels(const std::string& raw) {
    SimpleJsonReader reader(raw);
    std::vector<std::pair<std::string, std::string>> pairs;
    if (!reader.ParseObject(pairs)) {
        return {};
    }
    for (const auto& [k, v] : pairs) {
        if (k == "vision_trusted_models") {
            return NormalizeOpenAiVisionTrustedModels(
                ParseOpenAiDeclaredLanguagesArray(v));
        }
    }
    return {};
}

// 261231 FIX 2: reads the "explain_image_consent_once" bool out of the raw
// nested "openai" block text (the ParseOpenAiVisionTrustedModels posture: the
// ACTIVE block only). Absent/malformed -> false, so every pre-261231 config
// keeps asking for the first image consent.
bool ParseOpenAiExplainImageConsentOnce(const std::string& raw) {
    SimpleJsonReader reader(raw);
    std::vector<std::pair<std::string, std::string>> pairs;
    if (!reader.ParseObject(pairs)) {
        return false;
    }
    for (const auto& [k, v] : pairs) {
        if (k == "explain_image_consent_once") {
            // 261231 FIX 7: exact boolean literal only (the sibling
            // custom_prompt_to_engine_enabled discipline) - a hand-edited
            // "TRUE"/"True" string never grants the once status.
            return v == "true";
        }
    }
    return false;
}

// 261231 FIX 5: reads the "explain_image_consent_origin" string out of the
// raw nested "openai" block text (the ParseOpenAiVisionTrustedModels
// posture: the ACTIVE block only). Absent/malformed -> empty, so an origin
// that cannot be proven re-shows the card.
std::string ParseOpenAiExplainImageConsentOrigin(const std::string& raw) {
    SimpleJsonReader reader(raw);
    std::vector<std::pair<std::string, std::string>> pairs;
    if (!reader.ParseObject(pairs)) {
        return {};
    }
    for (const auto& [k, v] : pairs) {
        if (k == "explain_image_consent_origin") {
            return v;
        }
    }
    return {};
}

} // namespace
// Splits a JSON array's text into its top-level OBJECT spans. String-,
// escape-, and comment-aware and brace-balanced, so a nested "probes" array
// belongs to its owning entry and a brace inside a string or a note can never
// truncate a span. Tolerant by design: malformed text yields whatever balanced
// spans exist, and the caller gates each span through the strict reader (a bad
// element is skipped, never a hard load failure - a hand-edited block must not
// brick the config).
// 261116_0003 P9a fix PR9-08: comment-aware. A hand-edited block may carry
// // line or /* */ block notes; a brace inside a note must not perturb the
// depth scan (the live finding: one commented "}" swallowed every following
// entry and the next save persisted the loss). Comments are skipped while
// bracket-scanning, and the strict span reader is comment-aware too
// (SkipWhitespace skips // and /* */ notes between tokens), so a noted entry
// parses normally instead of being dropped: 261116_0003 P9a fix2 PR10-09
// corrects the earlier claim that such an entry fails the span reader.
std::vector<std::string_view> SplitTopLevelJsonObjects(std::string_view array_text) {
    std::vector<std::string_view> objects;
    std::size_t pos = 0;
    std::size_t start = 0;
    int depth = 0;
    bool in_string = false;
    bool in_line_comment = false;
    bool in_block_comment = false;
    while (pos < array_text.size()) {
        const char c = array_text[pos];
        if (in_line_comment) {
            if (c == '\n') {
                in_line_comment = false;
            }
            ++pos;
            continue;
        }
        if (in_block_comment) {
            if (c == '*' && pos + 1 < array_text.size() && array_text[pos + 1] == '/') {
                in_block_comment = false;
                pos += 2;
                continue;
            }
            ++pos;
            continue;
        }
        if (in_string) {
            if (c == '\\' && pos + 1 < array_text.size()) {
                pos += 2; // skip the escaped character (may be an escaped quote)
                continue;
            }
            if (c == '\"') {
                in_string = false;
            }
            ++pos;
            continue;
        }
        if (c == '\"') {
            in_string = true;
        } else if (c == '/' && pos + 1 < array_text.size() && array_text[pos + 1] == '/') {
            in_line_comment = true;
            pos += 2;
            continue;
        } else if (c == '/' && pos + 1 < array_text.size() && array_text[pos + 1] == '*') {
            in_block_comment = true;
            pos += 2;
            continue;
        } else if (c == '{') {
            if (depth == 0) {
                start = pos;
            }
            ++depth;
        } else if (c == '}') {
            if (depth > 0) {
                --depth;
                if (depth == 0) {
                    objects.push_back(array_text.substr(start, pos + 1 - start));
                }
            }
        }
        ++pos;
    }
    return objects;
}

// One object span through the strict reader. The reader keeps a VIEW of the
// text it parses, so the storage is owned here and outlives the call.
bool ParseJsonObjectSpan(std::string_view span,
                         std::vector<std::pair<std::string, std::string>>& out,
                         bool raw_values = false) {
    const std::string text(span);
    SimpleJsonReader reader(text);
    return reader.ParseObject(out, raw_values);
}
// Probe-status token <-> stored enum. "checking" and "user_overridden" are
// runtime/display states with no persisted direction: both read back as
// Unknown so a crashed run or a hand-edit cannot leave a language stuck.
UserLanguageProbeStatus ParseProbeStatusToken(std::string_view token) {
    if (EqualsIgnoreCaseAscii<char>(token, "supported")) {
        return UserLanguageProbeStatus::Supported;
    }
    if (EqualsIgnoreCaseAscii<char>(token, "unsupported")) {
        return UserLanguageProbeStatus::Unsupported;
    }
    return UserLanguageProbeStatus::Unknown;
}

const char* ProbeStatusToken(UserLanguageProbeStatus status) {
    switch (status) {
        case UserLanguageProbeStatus::Supported: return "supported";
        case UserLanguageProbeStatus::Unsupported: return "unsupported";
        case UserLanguageProbeStatus::Checking:
        case UserLanguageProbeStatus::UserOverridden:
        case UserLanguageProbeStatus::Unknown:
            break;
    }
    return "unknown";
}
// A registry code token, canonicalized. "" for anything the registry does not
// hold (D5's "free-form engines only") and for AUTO (a user language is a real
// target language; auto-detect is a source marker).
std::string NormalizeRegisteredUserLanguageCode(std::string_view token) {
    const LanguageInfo* row = FindLanguageByCode(TrimAsciiSpaceView(token));
    if (row == nullptr || row->code == "AUTO") {
        return {};
    }
    return row->code;
}
// The per-entry "probes" cache array (defined below the entry parser).
void ParseUserLanguageProbesBlock(const std::string& raw, std::vector<UserLanguageProbe>& out);

// One "user_languages" array element. A nullopt-style absence of the derived
// keys (code / script) is re-derived, which keeps a hand-written entry usable;
// an EXPLICIT code (including "") and a recognized NON-ZERO script token are
// trusted verbatim, because a recorded decision must not silently change under
// the user. A zero/unknown script token is re-inferred (fail-open recovery).
// 261116_0003 P9a fix PR9-03: the stored names go through the sanitizer/cap
// (controls + bidi marks stripped, byte-capped) so a hand-edited file cannot
// smuggle prompt-reordering characters or unbounded text into the block.
void ParseUserLanguagesBlock(const std::string& raw, std::vector<UserLanguage>& out) {
    for (const std::string_view span : SplitTopLevelJsonObjects(raw)) {
        if (out.size() >= kMaxUserLanguages) {
            break;
        }
        std::vector<std::pair<std::string, std::string>> pairs;
        if (!ParseJsonObjectSpan(span, pairs)) {
            continue;
        }
        UserLanguage language;
        bool has_code_key = false;
        bool has_script_key = false;
        for (const auto& [k, v] : pairs) {
            if (k == "native_name") {
                language.native_name =
                    CleanUserLanguageField(TrimAsciiSpaceView(v), kMaxUserLanguageNameBytes);
            } else if (k == "english_name") {
                language.english_name =
                    CleanUserLanguageField(TrimAsciiSpaceView(v), kMaxUserLanguageNameBytes);
            } else if (k == "code") {
                language.code = NormalizeRegisteredUserLanguageCode(v);
                has_code_key = true;
            } else if (k == "script") {
                language.script_mask = UserLanguageScriptMaskFromToken(v);
                has_script_key = true;
            } else if (k == "probes") {
                ParseUserLanguageProbesBlock(v, language.probes);
            }
        }
        if (language.native_name.empty()) {
            continue; // the one required field: an unnamed entry cannot be offered
        }
        if (!has_code_key) {
            language.code =
                ResolveUserLanguageCode(language.native_name, language.english_name).code;
        }
        if (!has_script_key || language.script_mask == 0) {
            language.script_mask = InferUserLanguageScript(language.native_name);
            if (language.script_mask == 0 && !language.code.empty()) {
                language.script_mask = ScriptMaskForLanguageCode(language.code);
            }
        }
        out.push_back(std::move(language));
    }
}

void ParseUserLanguageProbesBlock(const std::string& raw, std::vector<UserLanguageProbe>& out) {
    for (const std::string_view span : SplitTopLevelJsonObjects(raw)) {
        if (out.size() >= kMaxUserLanguageProbes) {
            break;
        }
        std::vector<std::pair<std::string, std::string>> pairs;
        if (!ParseJsonObjectSpan(span, pairs)) {
            continue;
        }
        UserLanguageProbe probe;
        for (const auto& [k, v] : pairs) {
            // 261116_0003 P9a fix PR9-05: every string field is byte-capped at
            // the parse choke point (engine is the stable cache key token,
            // model/evidence/checked_at are cache metadata).
            if (k == "engine") {
                probe.engine = CapUserLanguageField(TrimAsciiSpaceView(v),
                                                    kMaxUserLanguageProbeEngineBytes);
            } else if (k == "model") {
                probe.model = CapUserLanguageField(v, kMaxUserLanguageProbeModelBytes);
            } else if (k == "status") {
                probe.status = ParseProbeStatusToken(v);
            } else if (k == "override") {
                probe.override_status = ParseProbeStatusToken(v);
            } else if (k == "checked_at") {
                probe.checked_at = CapUserLanguageField(TrimAsciiSpaceView(v),
                                                        kMaxUserLanguageProbeCheckedAtBytes);
            } else if (k == "evidence") {
                probe.evidence = CapUserLanguageField(v, kMaxUserLanguageProbeEvidenceBytes);
            }
        }
        if (probe.engine.empty()) {
            continue; // not addressable without its cache key
        }
        // 261116_0003 P9a fix PR9-05: duplicate (engine, model) keys within one
        // entry keep the FIRST occurrence (a shadowed verdict must not flip the
        // cached answer, and duplicates must not exhaust the slot cap).
        bool duplicate_key = false;
        for (const UserLanguageProbe& existing : out) {
            if (existing.engine == probe.engine && existing.model == probe.model) {
                duplicate_key = true;
                break;
            }
        }
        if (duplicate_key) {
            continue;
        }
        out.push_back(std::move(probe));
    }
}

// 261122_0001 B-U1 (design-pick §1/§2): one "openai_profiles" array entry.
// The entry body is the openai block shape plus "name" plus the 261128_0001
// temperature pair: name and every non-name key of the 6-field shape route
// through ApplyOpenAiConfigPair verbatim (identical semantics to the active
// block, key material included — the DPAPI blob and digest round-trip as
// opaque strings and are never logged), while "send_temperature"/"temperature"
// are intercepted here and clamped through the shared ParseOpenAiTemperatureText
// choke. The name is byte-capped on a UTF-8 code-point boundary at the parse
// choke point; control/bidi sanitizing is the dialog's save-time duty
// (design-pick §7), NOT the load path's.
void ParseOpenAiProfileEntry(const std::vector<std::pair<std::string, std::string>>& pairs,
                             OpenAiProfile& out) {
    // 261203_0001 SP-1: the entry's OWN system-prompt pair, captured here and
    // normalized through the shared MakeSystemPromptScopeState choke (the
    // send_temperature pair posture — never through ApplyOpenAiConfigPair,
    // which writes the frozen OpenAiConfig shape).
    std::string prompt_text;
    std::string prompt_override;
    bool prompt_key_seen = false;
    bool prompt_text_key_seen = false;
    bool prompt_override_key_seen = false;
    for (const auto& [k, v] : pairs) {
        if (k == "name") {
            out.name = CapUserLanguageField(v, kMaxOpenAiProfileNameBytes);
        } else if (k == "send_temperature") {
            // 261128_0001: the entry's OWN pair — routed here, never through
            // ApplyOpenAiConfigPair (that choke point writes the frozen
            // OpenAiConfig shape). Absent key -> the compile-time default on
            // a fresh entry; only the exact string "true" enables the send.
            out.send_temperature = (v == "true");
        } else if (k == "temperature") {
            // 261128_0001: same ParseOpenAiTemperatureText choke point the
            // active block uses, so both surfaces clamp byte-identically.
            out.temperature = ParseOpenAiTemperatureText(v);
        } else if (k == "system_prompt") {
            prompt_text = v;
            prompt_key_seen = true;
            prompt_text_key_seen = true;
        } else if (k == "system_prompt_override") {
            prompt_override = v;
            prompt_key_seen = true;
            prompt_override_key_seen = true;
        } else {
            ApplyOpenAiConfigPair(k, v, out.cfg);
        }
    }
    if (prompt_key_seen) {
        // SP1-05/06: presence flags preserve an explicit empty/invalid token;
        // value-based presence would silently turn it into the absent-token arm.
        out.prompt = MakeSystemPromptScopeState(prompt_override, prompt_text,
                                                prompt_override_key_seen,
                                                prompt_text_key_seen);
    }
}

// 261122_0001 B-U1 (design-pick §1/§2): the "openai_profiles" raw array
// (captured verbatim by the top-level reader, the openai_declared_languages
// posture). Lenient by contract: a non-array value reads as an EMPTY library
// (the '[' gate below — an object-typed value must not synthesize entries out
// of its braces); a malformed single entry span is SKIPPED, never a hard load
// failure (a hand-edited block must not brick the config, the
// ParseUserLanguagesBlock precedent); entries past kMaxOpenAiProfiles are
// dropped. Never logs content — key fields are opaque material.
void ParseOpenAiProfilesBlock(const std::string& raw, std::vector<OpenAiProfile>& out) {
    const std::string_view trimmed = TrimAsciiSpaceView(raw);
    if (trimmed.empty() || trimmed.front() != '[') {
        return; // not an array: empty library
    }
    for (const std::string_view span : SplitTopLevelJsonObjects(trimmed)) {
        if (out.size() >= kMaxOpenAiProfiles) {
            break;
        }
        std::vector<std::pair<std::string, std::string>> pairs;
        if (!ParseJsonObjectSpan(span, pairs)) {
            continue; // malformed entry: skip it, keep the rest
        }
        OpenAiProfile profile;
        ParseOpenAiProfileEntry(pairs, profile);
        out.push_back(std::move(profile));
    }
}

// 261116_0003 P9a fix2 PR10-04: skips ASCII whitespace plus // line and
// /* */ block notes from `pos`. Returns false when a block note is never
// terminated (the caller then treats the text as malformed).
bool SkipJsonTrivia(std::string_view text, std::size_t& pos) {
    while (pos < text.size()) {
        const char c = text[pos];
        if (std::isspace(static_cast<unsigned char>(c))) {
            ++pos;
        } else if (c == '/' && pos + 1 < text.size() && text[pos + 1] == '/') {
            pos += 2;
            while (pos < text.size() && text[pos] != '\n') {
                ++pos;
            }
        } else if (c == '/' && pos + 1 < text.size() && text[pos + 1] == '*') {
            pos += 2;
            while (pos + 1 < text.size() && !(text[pos] == '*' && text[pos + 1] == '/')) {
                ++pos;
            }
            if (pos + 1 >= text.size()) {
                pos = text.size();
                return false; // unterminated block note
            }
            pos += 2;
        } else {
            break;
        }
    }
    return true;
}

// 261116_0003 P9a fix2 PR10-04: the index just past the matching ']' of the
// array group that STARTS the text, 0 when there is none. String- and
// comment-aware (the same discipline as the value capture) so a "]" inside a
// stored name or a note cannot close the group early.
std::size_t JsonArrayGroupEnd(std::string_view text) {
    if (text.empty() || text.front() != '[') {
        return 0;
    }
    // 261116_0003 P9a fix3 PR11-02: the unmatched openers live on a stack so
    // a closer must match its OWN group. The former single depth counter
    // accepted a mismatched closer ("[1}", "[{\"a\":1]") as this group's end,
    // and the carrier round-tripped strict-JSON-invalid text verbatim.
    std::vector<char> openers;
    bool in_string = false;
    bool in_line_comment = false;
    bool in_block_comment = false;
    std::size_t pos = 0;
    while (pos < text.size()) {
        const char c = text[pos];
        if (in_line_comment) {
            if (c == '\n') {
                in_line_comment = false;
            }
            ++pos;
            continue;
        }
        if (in_block_comment) {
            if (c == '*' && pos + 1 < text.size() && text[pos + 1] == '/') {
                in_block_comment = false;
                pos += 2;
                continue;
            }
            ++pos;
            continue;
        }
        if (in_string) {
            if (c == '\\' && pos + 1 < text.size()) {
                pos += 2; // skip the escaped character
                continue;
            }
            if (c == '\"') {
                in_string = false;
            }
            ++pos;
            continue;
        }
        if (c == '\"') {
            in_string = true;
        } else if (c == '/' && pos + 1 < text.size() && text[pos + 1] == '/') {
            in_line_comment = true;
            pos += 2;
            continue;
        } else if (c == '/' && pos + 1 < text.size() && text[pos + 1] == '*') {
            in_block_comment = true;
            pos += 2;
            continue;
        } else if (c == '{' || c == '[') {
            openers.push_back(c);
        } else if (c == '}' || c == ']') {
            if (openers.empty() ||
                (openers.back() == '{' && c != '}') ||
                (openers.back() == '[' && c != ']')) {
                return 0; // a closer with the wrong opener: malformed
            }
            openers.pop_back();
            if (openers.empty()) {
                return pos + 1; // the outermost '[' just closed: the group ends
            }
        }
        ++pos;
    }
    return 0;
}

// 261116_0003 P9a fix2 PR10-04: carrier eligibility is bracket-BALANCE based,
// not a front/back character test. Two hand-edit shapes defeated that test: a
// trailing note after the array ("[1] // written by a newer build") left the
// span's last byte inside the note, so the future block was silently dropped,
// and a multi-group span ("[1] [2]") was accepted as if it were one array.
// The scan finds the first group's matching ']' and accepts only when nothing
// but trivia follows it; `out_span` is that balanced group's exact bytes (the
// trailing note is NOT part of the preserved value, so the re-emitted line
// stays valid JSON).
bool IsSingleJsonArraySpan(std::string_view text, std::string& out_span) {
    const std::size_t end = JsonArrayGroupEnd(text);
    if (end == 0) {
        return false;
    }
    std::size_t tail = end;
    if (!SkipJsonTrivia(text, tail) || tail != text.size()) {
        return false; // a second group or trailing junk: not one array value
    }
    out_span = std::string(text.substr(0, end));
    return true;
}

// 261205_0002 S2: strict preset-bank parser. Unlike the lenient profile reader,
// malformed entries are authoritative and must not be skipped. Raw values retain
// their quotes so a number/object can never masquerade as a string; decoding is
// then delegated to the same JSON string parser every other field uses.
bool ParseSystemPromptPresetString(std::string_view raw, std::string& out) {
    std::string_view trimmed = TrimAsciiSpaceView(raw);
    // Raw object capture retains the field's trailing comma. It is a field
    // separator, not part of the string value.
    if (!trimmed.empty() && trimmed.back() == ',') {
        trimmed = TrimAsciiSpaceView(trimmed.substr(0, trimmed.size() - 1));
    }
    if (trimmed.size() < 2 || trimmed.front() != '"') {
        return false;
    }
    const std::string wrapped = "{\"value\":" + std::string(trimmed) + "}";
    SimpleJsonReader reader(wrapped);
    std::vector<std::pair<std::string, std::string>> pairs;
    if (!reader.ParseObject(pairs) || pairs.size() != 1 || pairs[0].first != "value") {
        return false;
    }
    out = std::move(pairs[0].second);
    return true;
}

std::size_t SystemPromptPresetGroupEnd(std::string_view text, std::size_t start) {
    std::vector<char> openers;
    bool in_string = false;
    bool line_comment = false;
    bool block_comment = false;
    for (std::size_t pos = start; pos < text.size(); ++pos) {
        const char c = text[pos];
        if (line_comment) {
            if (c == '\n') line_comment = false;
            continue;
        }
        if (block_comment) {
            if (c == '*' && pos + 1 < text.size() && text[pos + 1] == '/') {
                block_comment = false;
                ++pos;
            }
            continue;
        }
        if (in_string) {
            if (c == '\\') {
                ++pos;
            } else if (c == '"') {
                in_string = false;
            }
            continue;
        }
        if (c == '"') {
            in_string = true;
        } else if (c == '/' && pos + 1 < text.size() && text[pos + 1] == '/') {
            line_comment = true;
            ++pos;
        } else if (c == '/' && pos + 1 < text.size() && text[pos + 1] == '*') {
            block_comment = true;
            ++pos;
        } else if (c == '{' || c == '[') {
            openers.push_back(c);
        } else if (c == '}' || c == ']') {
            if (openers.empty() ||
                (openers.back() == '{' && c != '}') ||
                (openers.back() == '[' && c != ']')) {
                return 0;
            }
            openers.pop_back();
            if (openers.empty()) return pos + 1;
        }
    }
    return 0;
}

bool ParseSystemPromptPresetsBlock(
    std::string_view raw,
    std::array<SystemPromptPresetEntry, kSystemPromptPresetSlots>& out,
    bool& invalid) {
    out = {};
    invalid = false;
    const std::string_view captured = TrimAsciiSpaceView(raw);
    if (captured.empty() || captured.front() != '[') {
        invalid = true;
        return false;
    }
    // CaptureRawValue includes the enclosing separator. Only the exact array
    // span is the value; a missing comma in the parent remains a parent error.
    const std::size_t captured_end = JsonArrayGroupEnd(captured);
    const std::string_view value = captured.substr(0, captured_end);
    const std::size_t array_end = captured_end;
    std::size_t tail = array_end;
    if (array_end == 0 || !SkipJsonTrivia(value, tail) || tail != value.size()) {
        invalid = true;
        return false;
    }
    std::size_t pos = 1;
    std::size_t count = 0;
    while (pos < array_end - 1) {
        if (!SkipJsonTrivia(value, pos)) {
            invalid = true;
            return false;
        }
        if (pos >= array_end - 1) break;
        const std::size_t start = pos;
        std::size_t end = 0;
        if (value[pos] == '"') {
            end = pos + 1;
            while (end < array_end) {
                if (value[end] == '\\') {
                    end += 2;
                    continue;
                }
                if (value[end++] == '"') break;
            }
        } else if (value[pos] == '{' || value[pos] == '[') {
            end = SystemPromptPresetGroupEnd(value, pos);
        } else {
            end = pos;
            while (end < array_end && value[end] != ',' && value[end] != ']') ++end;
        }
        if (end <= start || end > array_end) {
            invalid = true;
            return false;
        }
        if (count >= kSystemPromptPresetSlots) {
            invalid = true;  // never silently drop a fourth entry
            return false;
        }
        const std::string_view entry_value = value.substr(start, end - start);
        SystemPromptPresetEntry entry;
        entry.occupied = true;
        std::vector<std::pair<std::string, std::string>> pairs;
        if (entry_value.empty() || entry_value.front() != '{' ||
            !ParseJsonObjectSpan(entry_value, pairs, true)) {
            entry.invalid = true;
        } else {
            bool has_name = false;
            bool has_text = false;
            for (const auto& [key, field] : pairs) {
                if (key == "name") {
                    has_name = true;
                    if (!ParseSystemPromptPresetString(field, entry.name)) {
                        entry.invalid = true;
                    }
                } else if (key == "text") {
                    has_text = true;
                    if (!ParseSystemPromptPresetString(field, entry.text)) {
                        entry.invalid = true;
                    }
                }
            }
            if (!has_name || !has_text ||
                entry.name.size() > kMaxSystemPromptPresetNameBytes ||
                entry.text.size() > kMaxSystemPromptConfigBytes) {
                entry.invalid = true;
            }
        }
        out[count++] = std::move(entry);
        pos = end;
        if (!SkipJsonTrivia(value, pos)) {
            invalid = true;
            return false;
        }
        if (pos < array_end - 1) {
            if (value[pos] != ',') {
                invalid = true;
                return false;
            }
            ++pos;
            std::size_t next = pos;
            if (!SkipJsonTrivia(value, next)) {
                invalid = true;
                return false;
            }
            if (next >= array_end - 1) {
                invalid = true;  // trailing comma: no fourth/synthetic entry
                return false;
            }
        }
    }
    return !invalid;
}

// Serializes the block: an empty array as "[]", otherwise the writer's exact
// emission shape (schema doc in config.hpp). A newer-schema block is returned
// verbatim (forward-compat preservation).
std::string SerializeUserLanguages(const std::vector<UserLanguage>& languages,
                                   const std::string& forward_compat_json) {
    if (!forward_compat_json.empty()) {
        return forward_compat_json;
    }
    if (languages.empty()) {
        return "[]";
    }
    std::ostringstream ss;
    ss << "[\n";
    for (std::size_t i = 0; i < languages.size(); ++i) {
        const UserLanguage& language = languages[i];
        ss << "    {\n";
        ss << "      \"native_name\": \"" << EscapeJsonString(language.native_name) << "\",\n";
        ss << "      \"english_name\": \"" << EscapeJsonString(language.english_name) << "\",\n";
        ss << "      \"code\": \"" << EscapeJsonString(language.code) << "\",\n";
        ss << "      \"script\": \"" << EscapeJsonString(UserLanguageScriptToken(language.script_mask))
           << "\",\n";
        ss << "      \"probes\": ";
        if (language.probes.empty()) {
            ss << "[]";
        } else {
            ss << "[\n";
            for (std::size_t p = 0; p < language.probes.size(); ++p) {
                const UserLanguageProbe& probe = language.probes[p];
                ss << "        {\"engine\": \"" << EscapeJsonString(probe.engine)
                   << "\", \"model\": \"" << EscapeJsonString(probe.model)
                   << "\", \"status\": \"" << ProbeStatusToken(probe.status)
                   << "\", \"override\": \"" << ProbeStatusToken(probe.override_status)
                   << "\", \"checked_at\": \"" << EscapeJsonString(probe.checked_at)
                   << "\", \"evidence\": \"" << EscapeJsonString(probe.evidence) << "\"}"
                   << (p + 1 < language.probes.size() ? "," : "") << "\n";
            }
            ss << "      ]";
        }
        ss << "\n    }" << (i + 1 < languages.size() ? "," : "") << "\n";
    }
    ss << "  ]";
    return ss.str();
}

// 261122_0001 B-U1 (design-pick §1): the "openai_profiles" writer for a
// NON-EMPTY library; the caller gates on that (an empty-but-touched library is
// emitted by the caller as an explicit [], 261122_0001 fix-A1 R1-12, never
// through this function). The entry shape is name + the 6-field openai block
// in the block's own field order + the 261128_0001 temperature pair, so an
// entry differs from the active block only by the extra name line. Key
// material is emitted as the same opaque dpapi/sha256 pair as the active
// block, never cleartext and never any other field.
std::string SerializeOpenAiProfiles(const std::vector<OpenAiProfile>& profiles) {
    std::ostringstream ss;
    ss << "[\n";
    for (std::size_t i = 0; i < profiles.size(); ++i) {
        const OpenAiProfile& profile = profiles[i];
        ss << "    {\n";
        ss << "      \"name\": \"" << EscapeJsonString(profile.name) << "\",\n";
        ss << "      \"base_url\": \"" << EscapeJsonString(profile.cfg.base_url) << "\",\n";
        ss << "      \"model\": \"" << EscapeJsonString(profile.cfg.model) << "\",\n";
        ss << "      \"reasoning_effort\": \"" << EscapeJsonString(profile.cfg.reasoning_effort)
           << "\",\n";
        ss << "      \"api_key_dpapi\": \"" << EscapeJsonString(profile.cfg.api_key_dpapi)
           << "\",\n";
        ss << "      \"api_key_sha256\": \"" << EscapeJsonString(profile.cfg.api_key_sha256)
           << "\",\n";
        ss << "      \"http_consent_given\": "
           << (profile.cfg.http_consent_given ? "true" : "false") << ",\n";
        // 261128_0001: the entry's own temperature pair, ALWAYS emitted (the
        // sticky-key policy of this entry shape), so a stored profile carries
        // its values across save/load; a pre-261128_0001 reader ignores both
        // keys (ApplyOpenAiConfigPair has no branch for them) and a
        // pre-261128_0001 entry reads as the compile-time defaults.
        ss << "      \"send_temperature\": "
           << (profile.send_temperature ? "true" : "false") << ",\n";
        ss << "      \"temperature\": " << profile.temperature;
        // 261203_0001 SP-1: the entry's own system-prompt pair, emitted ONLY
        // while the scope is non-inherit (the fold-gated discipline), so a
        // pre-SP-1 entry keeps its historical shape and round-trips
        // byte-identically. Empty is custom+"" on the wire; Builtin carries
        // the override token alone.
        if (profile.prompt.mode == SystemPromptMode::Custom ||
            profile.prompt.mode == SystemPromptMode::Empty) {
            ss << ",\n      \"system_prompt\": \"" << EscapeJsonString(profile.prompt.text)
               << "\",\n      \"system_prompt_override\": \"custom\"";
        } else if (profile.prompt.mode == SystemPromptMode::Builtin) {
            ss << ",\n      \"system_prompt_override\": \"builtin\"";
        }
        ss << "\n";
        ss << "    }" << (i + 1 < profiles.size() ? "," : "") << "\n";
    }
    ss << "  ]";
    return ss.str();
}
namespace {

// True when `joined` (already lexically normalised) stays inside `base`
// (already normalised). Same containment rule IsValidModelPath applies at
// validation time, so absolutizing a relative path here cannot silently widen
// the path-traversal guard that commit 46ff978 (M3 security) introduced.
//
// A6/W3 (session 260910_0007): the former file-local LowerPathAscii mirror of
// engine.cpp's LowerAscii is removed; the containment expression (itself a
// byte-identical twin of IsValidModelPath's) now lives once in
// IsPathContainedIgnoreCaseAscii (unicode_utils.hpp). Fold-equivalence:
// LowerPathAscii ran std::tolower under this project's default "C" CRT locale
// (no setlocale call exists anywhere in src/), where tolower maps only
// 'A'-'Z' with +32 and passes high bytes (>= 0x80, e.g. UTF-8 lead/continuation
// bytes) through unchanged — exactly the shared template's fold set, so the
// comparison result is unchanged for every input (REF-3.1 precedent).
bool PathInsideBase(const std::filesystem::path& joined,
                    const std::filesystem::path& base) {
    const std::string j = joined.generic_string();
    const std::string b = base.generic_string();
    return IsPathContainedIgnoreCaseAscii<char>(j, b);
}

} // namespace
namespace {

// R1-13 (code review mimoflash F-04): preserve a config.json the parser
// REJECTED, before anything can overwrite it. FromJsonString leaves every field
// at its default when it fails, and wWinMain's unconditional exit save then
// atomically replaces the user's document with those defaults, so a hand-edited
// setting would be unrecoverable. Copy the ORIGINAL bytes once, as a sibling:
//   config.json -> config.json.bak
// Rules: an existing .bak is never overwritten (an older rescue copy is never
// clobbered by a newer malformation), and a healthy load never reaches this
// function, so a normal config.json never grows a sibling. The diag line is
// shape-only: byte count + copy outcome, never the document content.
void PreserveMalformedConfigBackup(const std::filesystem::path& target_path,
                                   std::size_t original_bytes) {
    std::filesystem::path backup_path = target_path;
    backup_path += ".bak";
    std::error_code ec;
    if (std::filesystem::exists(backup_path, ec)) {
        DIAG_F("CONFIG/001: config.json failed to parse (len=%zu); an existing .bak was kept "
               "unchanged\n", original_bytes);
        return;
    }
    const bool copied = std::filesystem::copy_file(
        target_path, backup_path, std::filesystem::copy_options::skip_existing, ec);
    DIAG_F("CONFIG/002: config.json failed to parse (len=%zu); original copied to .bak "
           "(copied=%d ec=%d)\n", original_bytes, copied ? 1 : 0, ec.value());
}

// 261231_P2 FIX-054: reparse-safe config READ. The writer already creates its
// temp file with CREATE_NEW + FILE_FLAG_OPEN_REPARSE_POINT and rejects a
// reparse point via GetFileInformationByHandle (R2-18/R5-01); the read side
// used a plain std::ifstream, which FOLLOWS a symlink/junction planted at
// config.json (or at any ancestor) and would load an attacker-chosen document
// (CWE-59, same-user tier hygiene asymmetry). This helper opens the file with
// the SAME OPEN_REPARSE_POINT discipline, rejects any reparse attribute
// (fail closed: the caller treats it as an unreadable config, never as a
// missing one, so the caller does not overwrite through the link), and reads
// the bytes from the handle. Shape-only DIAG: Win32 error / attribute bitmask,
// never the path or the document bytes.
bool ReadConfigFileReparseSafe(const std::filesystem::path& path,
                               std::string& out_bytes) {
    out_bytes.clear();
    const HANDLE h = ::CreateFileW(
        path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
        nullptr, OPEN_EXISTING,
        FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    if (h == INVALID_HANDLE_VALUE) {
        DIAG_F("CFG/Read/001: config open refused (err=%d)\n",
               static_cast<int>(::GetLastError()));
        return false;
    }
    BY_HANDLE_FILE_INFORMATION info{};
    const BOOL info_ok = ::GetFileInformationByHandle(h, &info);
    if (!info_ok ||
        (info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0) {
        const DWORD err = info_ok ? DWORD{0} : ::GetLastError();
        DIAG_F("CFG/Read/002: config reparse rejected (attrs=%lx err=%d)\n",
               static_cast<unsigned long>(info.dwFileAttributes),
               static_cast<int>(err));
        ::CloseHandle(h);
        return false;
    }
    std::string bytes;
    char chunk[4096];
    for (;;) {
        DWORD got = 0;
        if (!::ReadFile(h, chunk, sizeof(chunk), &got, nullptr)) {
            DIAG_F("CFG/Read/003: config read failed (err=%d)\n",
                   static_cast<int>(::GetLastError()));
            ::CloseHandle(h);
            return false;
        }
        if (got == 0) {
            break;
        }
        bytes.append(chunk, got);
    }
    ::CloseHandle(h);
    out_bytes = std::move(bytes);
    return true;
}

// 261231_P2 FIX-050: the unknown-key forward-compat carrier. The writer emits
// a fixed KNOWN-key list, so a key this build does not recognise (a newer
// build's key after a downgrade, or a hand-added annotation) was silently
// dropped on the next save - the round trip was lossy everywhere except the
// user_languages block, which has its own carrier. This carrier captures every
// UNKNOWN top-level key and every unknown key inside the two opaque nested
// blocks ("openai", "engine_host") RAW (the reader's CaptureRawValue span,
// never decoded and never re-escaped), and the writer re-emits each span
// verbatim at the END of its own block (key order normalises; the VALUE bytes
// are preserved byte-for-byte). config.hpp is outside this unit's write set,
// so no new member could be declared; the carrier instead rides the existing
// private string user_languages_forward_compat_version_raw_ (see the encode
// notes below), which is inert while the newer-schema user_languages carrier
// is not armed. Every successful FromJsonString rebuilds it for THIS object.
struct UnknownKeyCarrier {
    // Raw "key", raw JSON value span pairs, in source order.
    std::vector<std::pair<std::string, std::string>> top_level;
    std::vector<std::pair<std::string, std::string>> openai;
    std::vector<std::pair<std::string, std::string>> engine_host;
    bool empty() const {
        return top_level.empty() && openai.empty() && engine_host.empty();
    }
};

// 261231_P2 FIX-050: the carrier is stored INSIDE the AppConfig object, in the
// private string member user_languages_forward_compat_version_raw_ - the one
// private string that is INERT while the newer-schema user_languages carrier
// (user_languages_forward_compat_json_) is empty, which is the normal case.
// config.hpp is outside this unit's write set, so no new member may be added;
// a translation-unit map keyed by object address was rejected because a
// default-constructed AppConfig reusing a dead object's stack slot would
// inherit stale keys and break the byte-identity pins. A per-instance member
// has exactly the right lifetime. Encoding (self-delimiting, binary-safe):
//   "EMEBALA_UNK_V1|" <count_top> "|" <count_openai> "|" <count_eh> "|"
//   then for each bucket in order, <klen> ":" <key> <vlen> ":" <value> ";"
// The values are raw JSON spans (CaptureRawValue bytes), so no escaping is
// needed. When the user_languages forward-compat carrier IS armed the member
// holds the raw version text instead and unknown keys are not carried (the
// downgrade-pair edge case; documented contract, pinned by the tests).
bool IsKnownTopLevelConfigKey(std::string_view k) {
    // The 66 keys the FromJsonString reader recognises. Keep in lockstep with
    // the reader's k == "..." ladder (a new known key MUST be added here or it
    // would be captured as unknown AND emitted twice).
    static const char* const kKeys[] = {
        // 270101 W1R-3C: "account_news_optin" (66 keys now) removed from the
        // known set with the dead reader — a legacy file carrying it round
        // trips through the unknown-key carrier.
        "account_auth_enabled", "auto_send",
        "back_translation_enabled", "badge_visible", "badge_x", "badge_y",
        "cloud_fallback_enabled", "custom_prompt_to_engine_enabled",
        "diag_log_content", "diag_log_enabled", "drag_hotkey",
        "drag_source_language", "drag_target_language", "drag_target_pinned",
        "drag_to_translate", "engine_host", "engine_type",
        "explain_allow_openai_fallback", "explain_cloud_consent",
        "explain_cloud_consent_origin", "explain_on_drag",
        "explain_openai_model", "explain_system_prompt",
        "hotkey_explain_selection", "hotkey_lang", "hotkey_mode",
        "hotkey_selection_translate", "hotkey_toggle", "local",
        "local_context_enabled", "model_path", "openai",
        "openai_declared_languages", "openai_model_history", "openai_profiles",
        "privacy_notice_shown", "repetition_penalty", "sandbox_shown",
        "smart_bypass_pulse", "sound_enabled", "source_language",
        "system_prompt", "system_prompt_override", "system_prompt_presets",
        "target_language", "telemetry_consent", "telemetry_consent_at_utc",
        "telemetry_last_attempt_utc_date", "telemetry_last_sent_utc_date",
        "telemetry_policy_version", "telemetry_prompt_shown",
        "telemetry_schema_hash", "telemetry_schema_version", "temperature",
        "tooltip_font_scale", "top_k", "top_p", "tutorial_shown",
        "type_source_language", "type_target_language", "ui_language",
        "ui_theme", "user_gguf", "user_languages", "user_languages_version",
        "user_model_id"};
    for (const char* known : kKeys) {
        if (k == known) return true;
    }
    return false;
}

bool IsKnownOpenAiBlockKey(std::string_view k) {
    // The keys ParseOpenAiBlock / ApplyOpenAiConfigPair and the sibling raw
    // block readers (http_consent_origin, the temperature pair, the system
    // prompt pair, vision_trusted_models, the image consent pair) consume.
    static const char* const kKeys[] = {
        "api_key_dpapi", "api_key_sha256", "base_url",
        "explain_image_consent_once", "explain_image_consent_origin",
        "explain_reasoning_effort", "explain_send_temperature",
        "explain_temperature", "http_consent_given", "http_consent_origin",
        "model", "reasoning_effort", "send_temperature", "system_prompt",
        "system_prompt_override", "temperature", "vision_trusted_models"};
    for (const char* known : kKeys) {
        if (k == known) return true;
    }
    return false;
}

bool IsKnownEngineHostBlockKey(std::string_view k) {
    // The keys ParseEngineHostBlock consumes (REQ-043 + REQ-060).
    static const char* const kKeys[] = {"enabled", "idle_exit_ms", "spawn",
                                        "warmup", "worker_idle_ms"};
    for (const char* known : kKeys) {
        if (k == known) return true;
    }
    return false;
}

// 261231_P2 FIX-050 (review defect 1): defense-in-depth validation of a cut
// object/array span: it must start with '{' or '[', end at the matching closer,
// and be balanced with string literals (escapes included) and comments skipped.
// A span that fails here is NEVER carried (the writer would otherwise commit
// malformed JSON that the next load rejects -> defaults + .bak).
bool ValidateBalancedJsonValue(std::string_view text) {
    if (text.empty()) return false;
    if (text.front() != '{' && text.front() != '[') return false;
    std::vector<char> openers;
    bool in_string = false;
    std::size_t i = 0;
    const std::size_t n = text.size();
    while (i < n) {
        const char c = text[i];
        if (in_string) {
            if (c == '\\' && i + 1 < n) {
                i += 2;
                continue;
            }
            if (c == '"') in_string = false;
            ++i;
            continue;
        }
        if (c == '"') {
            in_string = true;
        } else if (c == '{' || c == '[') {
            openers.push_back(c);
        } else if (c == '}' || c == ']') {
            if (openers.empty() ||
                (openers.back() == '{' && c != '}') ||
                (openers.back() == '[' && c != ']')) {
                return false;
            }
            openers.pop_back();
        }
        ++i;
    }
    return !in_string && openers.empty();
}

// 261231_P2 FIX-050 (review defect 1): a CaptureRawValue span of an
// object/array value is the balanced group followed by whatever trivia sat
// between the value and the enclosing ',' / '}'. Re-emitting a span verbatim
// with a TRAILING comment would comment out the writer's own comma, so the
// span is trimmed to its own syntactic end. The scanner is COMMENT-AWARE:
//   * string literals (with escapes) are skipped, so a "//" or "/*" inside a
//     string never opens a comment and a '{' inside a string never moves the
//     balance;
//   * // line comments run to the newline, /* block comments to their */
//     (an unterminated trailing comment ends at the span end);
//   * a comment INSIDE an object/array value is replaced by a single space in
//     the emitted slice so the re-emitted JSON stays valid without the
//     comment (the old code stopped the scan at the comment, producing an
//     unbalanced fragment that the writer then committed as malformed JSON).
// The result is VALIDATED (balanced, closed at its closer) before it is
// returned; an invalid span returns an empty string and the caller skips
// capturing that key (defense in depth, documented contract: a key whose
// value cannot be cut into a self-contained valid JSON value is not carried).
std::string SpanToSyntacticEnd(std::string_view span) {
    std::size_t i = 0;
    const std::size_t n = span.size();
    while (i < n && std::isspace(static_cast<unsigned char>(span[i]))) ++i;
    if (i >= n) return {};
    const char first = span[i];
    if (first == '"') {
        // String value: through the closing quote (escapes kept).
        ++i;
        while (i < n) {
            const char c = span[i];
            if (c == '\\' && i + 1 < n) {
                i += 2;
                continue;
            }
            ++i;
            if (c == '"') {
                return std::string(span.substr(0, i));
            }
        }
        return {}; // unterminated string: do not carry it
    }
    if (first == '{' || first == '[') {
        std::vector<char> openers;
        bool in_string = false;
        std::string out;
        out.reserve(n - i);
        std::size_t j = i;
        while (j < n) {
            const char c = span[j];
            if (in_string) {
                out += c;
                if (c == '\\' && j + 1 < n) {
                    out += span[j + 1];
                    j += 2;
                    continue;
                }
                if (c == '"') in_string = false;
                ++j;
                continue;
            }
            if (c == '"') {
                in_string = true;
                out += c;
                ++j;
                continue;
            }
            if (c == '/' && j + 1 < n && span[j + 1] == '/') {
                // Line comment: skip through the newline (keep the newline).
                j += 2;
                while (j < n && span[j] != '\n') ++j;
                if (!out.empty() && out.back() != ' ' && out.back() != '\n' &&
                    out.back() != '\t' && out.back() != '\r') {
                    out += ' ';
                }
                continue;
            }
            if (c == '/' && j + 1 < n && span[j + 1] == '*') {
                // Block comment: skip through the closing */ (or the span end).
                j += 2;
                while (j + 1 < n && !(span[j] == '*' && span[j + 1] == '/')) ++j;
                j = (j + 1 < n) ? j + 2 : n;
                if (!out.empty() && out.back() != ' ' && out.back() != '\n' &&
                    out.back() != '\t' && out.back() != '\r') {
                    out += ' ';
                }
                continue;
            }
            if (c == '{' || c == '[') {
                openers.push_back(c);
            } else if (c == '}' || c == ']') {
                if (openers.empty() ||
                    (openers.back() == '{' && c != '}') ||
                    (openers.back() == '[' && c != ']')) {
                    return {}; // mismatched closer: do not carry it
                }
                openers.pop_back();
                out += c;
                ++j;
                if (openers.empty()) {
                    // Closed at its own closer: trim any trailing whitespace the
                    // comment collapse left, then validate the result.
                    while (!out.empty() &&
                           std::isspace(static_cast<unsigned char>(out.back()))) {
                        out.pop_back();
                    }
                    return ValidateBalancedJsonValue(out) ? out : std::string();
                }
                continue;
            }
            out += c;
            ++j;
        }
        return {}; // never closed: do not carry it
    }
    // Primitive (number/true/false/null): runs to its delimiter; a comment
    // ends the value (the writer re-emits the primitive without it).
    std::size_t j = i;
    while (j < n && span[j] != ',' && span[j] != '}' && span[j] != ']' &&
           !std::isspace(static_cast<unsigned char>(span[j])) &&
           !(span[j] == '/' && j + 1 < n &&
             (span[j + 1] == '/' || span[j + 1] == '*'))) {
        ++j;
    }
    if (j == i) return {};
    const std::string prim(span.substr(i, j - i));
    return prim;
}

// Collect the unknown keys of one raw object block (raw_values=true: each
// value is the CaptureRawValue source span, byte-verbatim in the document).
void CollectUnknownBlockKeys(
    const std::string& raw_block,
    bool (*is_known)(std::string_view),
    std::vector<std::pair<std::string, std::string>>& out) {
    if (raw_block.empty() || raw_block.front() != '{') return;
    SimpleJsonReader block_reader(raw_block);
    std::vector<std::pair<std::string, std::string>> block_pairs;
    if (!block_reader.ParseObject(block_pairs, /*raw_values=*/true)) return;
    for (auto& [k, v] : block_pairs) {
        if (!is_known(k)) {
            std::string cut = SpanToSyntacticEnd(v);
            if (cut.empty()) continue; // uncuttable value: skip (fail closed)
            out.emplace_back(std::move(k), std::move(cut));
        }
    }
}

// Capture the unknown-key carrier from the RAW document (called under mutex_).
// The RAW reader is the same SimpleJsonReader with raw_values=true, so every
// value span is the document's own bytes (objects/arrays balanced, strings
// escaped, primitives delimiter-bounded) - re-emitting a span can never
// fabricate a sibling key (the user_languages carrier's PR9-04 rule).
UnknownKeyCarrier CaptureUnknownKeyCarrier(std::string_view json) {
    UnknownKeyCarrier carrier;
    SimpleJsonReader raw_reader(json);
    std::vector<std::pair<std::string, std::string>> raw_pairs;
    if (!raw_reader.ParseObject(raw_pairs, /*raw_values=*/true)) {
        return carrier;
    }
    for (auto& [k, v] : raw_pairs) {
        if (k == "openai") {
            CollectUnknownBlockKeys(v, &IsKnownOpenAiBlockKey, carrier.openai);
        } else if (k == "engine_host") {
            CollectUnknownBlockKeys(v, &IsKnownEngineHostBlockKey, carrier.engine_host);
        } else if (!IsKnownTopLevelConfigKey(k)) {
            std::string cut = SpanToSyntacticEnd(v);
            if (cut.empty()) continue; // uncuttable value: skip (fail closed)
            carrier.top_level.emplace_back(std::move(k), std::move(cut));
        }
    }
    return carrier;
}

constexpr const char kUnknownCarrierMagic[] = "EMEBALA_UNK_V1|";

std::string EncodeUnknownKeyCarrier(const UnknownKeyCarrier& carrier) {
    if (carrier.empty()) return {};
    std::string out(kUnknownCarrierMagic);
    out += std::to_string(carrier.top_level.size());
    out += "|";
    out += std::to_string(carrier.openai.size());
    out += "|";
    out += std::to_string(carrier.engine_host.size());
    out += "|";
    const auto append_bucket = [&out](const std::vector<std::pair<std::string, std::string>>& bucket) {
        for (const auto& [k, v] : bucket) {
            out += std::to_string(k.size());
            out += ":";
            out += k;
            out += std::to_string(v.size());
            out += ":";
            out += v;
            out += ";";
        }
    };
    append_bucket(carrier.top_level);
    append_bucket(carrier.openai);
    append_bucket(carrier.engine_host);
    return out;
}

bool DecodeUnknownKeyBucket(std::string_view text, std::size_t& pos,
                            std::size_t count,
                            std::vector<std::pair<std::string, std::string>>& out) {
    const auto read_size = [&text, &pos](std::size_t& value) -> bool {
        if (pos >= text.size() || text[pos] < '0' || text[pos] > '9') return false;
        std::size_t v = 0;
        while (pos < text.size() && text[pos] >= '0' && text[pos] <= '9') {
            v = v * 10 + static_cast<std::size_t>(text[pos] - '0');
            if (v > text.size()) return false; // cannot exceed the buffer
            ++pos;
        }
        if (pos >= text.size() || text[pos] != ':') return false;
        ++pos;
        value = v;
        return true;
    };
    out.clear();
    for (std::size_t i = 0; i < count; ++i) {
        std::size_t klen = 0, vlen = 0;
        if (!read_size(klen)) return false;
        if (pos + klen > text.size()) return false;
        std::string key(text.substr(pos, klen));
        pos += klen;
        if (!read_size(vlen)) return false;
        if (pos + vlen > text.size()) return false;
        std::string val(text.substr(pos, vlen));
        pos += vlen;
        if (pos >= text.size() || text[pos] != ';') return false;
        ++pos;
        out.emplace_back(std::move(key), std::move(val));
    }
    return true;
}

UnknownKeyCarrier DecodeUnknownKeyCarrier(std::string_view encoded) {
    UnknownKeyCarrier carrier;
    const std::size_t magic_len = sizeof(kUnknownCarrierMagic) - 1;
    if (encoded.size() < magic_len ||
        encoded.substr(0, magic_len) != std::string_view(kUnknownCarrierMagic)) {
        return carrier;
    }

    std::size_t pos = magic_len;
    const auto read_count = [&encoded, &pos](std::size_t& value) -> bool {
        if (pos >= encoded.size() || encoded[pos] < '0' || encoded[pos] > '9') return false;
        std::size_t v = 0;
        while (pos < encoded.size() && encoded[pos] >= '0' && encoded[pos] <= '9') {
            v = v * 10 + static_cast<std::size_t>(encoded[pos] - '0');
            if (v > encoded.size()) return false;
            ++pos;
        }
        if (pos >= encoded.size() || encoded[pos] != '|') return false;
        ++pos;
        value = v;
        return true;
    };
    std::size_t n_top = 0, n_oa = 0, n_eh = 0;
    if (!read_count(n_top) || !read_count(n_oa) || !read_count(n_eh)) {
        return carrier;
    }
    if (n_top + n_oa + n_eh > 4096) return UnknownKeyCarrier{}; // sanity cap
    UnknownKeyCarrier decoded;
    if (!DecodeUnknownKeyBucket(encoded, pos, n_top, decoded.top_level) ||
        !DecodeUnknownKeyBucket(encoded, pos, n_oa, decoded.openai) ||
        !DecodeUnknownKeyBucket(encoded, pos, n_eh, decoded.engine_host)) {
        return UnknownKeyCarrier{}; // malformed payload: fail closed (no keys)
    }
    return decoded;
}

// Emit one carrier member: a comma + newline separator in the writer's own
// indentation, the JSON-escaped key and the RAW value span verbatim. The
// caller's last known key already had its newline suppressed, so the
// leading comma here always continues a valid member list.
void EmitUnknownKeyMembers(
    std::ostream& ss,
    const std::vector<std::pair<std::string, std::string>>& members,
    const char* indent) {
    for (const auto& [k, raw] : members) {
        ss << ",\n" << indent << "\"" << EscapeJsonString(k)
           << "\": " << raw;
    }
}

} // namespace
namespace {

// 270101 W1R-SEC14: test-only override of the temp-name nonce (empty =
// production CSPRNG). Guarded like the other test seams in this repo; only
// tests reach it through SetConfigTempNonceHexForTest.
std::mutex g_config_temp_nonce_mu;
std::wstring g_config_temp_nonce_override;

// 270101 W1R-SEC14: 64-bit CSPRNG nonce as 16 lowercase hex chars - the same
// shape engine_client_policy_sync.cpp's Hex16(NextTempNonce()) emits, but with
// a CNG system-preferred-RNG source (BCryptGenRandom, the update_checker.hpp
// GenerateUpdateLeafNonce idiom) instead of a SplitMix sequence. Empty on
// CSPRNG failure: the caller refuses the save rather than fall back to a
// predictable name that a local process could pre-plant.
std::wstring GenerateConfigTempNonceHex16() {
    {
        std::lock_guard<std::mutex> lk(g_config_temp_nonce_mu);
        if (!g_config_temp_nonce_override.empty()) {
            return g_config_temp_nonce_override;
        }
    }
    unsigned char bytes[8] = {};
    if (::BCryptGenRandom(nullptr, bytes, static_cast<ULONG>(sizeof(bytes)),
                          BCRYPT_USE_SYSTEM_PREFERRED_RNG) != 0) {
        return {};
    }
    static constexpr wchar_t kHex[] = L"0123456789abcdef";
    std::wstring out;
    out.reserve(16);
    for (const unsigned char b : bytes) {
        out += kHex[b >> 4];
        out += kHex[b & 0x0F];
    }
    return out;
}

} // namespace

// REQ-R11 (audit §4 M3): directory of the running executable. Shared seam for
// GetDefaultConfigPath() and ResolveModelPath(): anything launched with a CWD
// that is NOT the install directory (Run-registry autostart uses
// C:\Windows\System32) must anchor relative paths here, never at the CWD.
std::filesystem::path GetExecutableDir() {
    // 270101 W1R-F13: growable module-path query. The old fixed MAX_PATH
    // buffer truncated a deep-install path (GetModuleFileNameW reports the
    // buffer size on truncation) and silently fell back to the CWD, which
    // under Run-registry autostart is C:\Windows\System32. Grow until the
    // query reports the complete length.
    const std::wstring exe_path = GrowWin32PathBuffer(
        MAX_PATH, kGrowableWin32PathMaxChars,
        [](wchar_t* buffer, std::size_t capacity, std::size_t& produced) {
            const DWORD copied = ::GetModuleFileNameW(
                nullptr, buffer, static_cast<DWORD>(capacity));
            if (copied == 0) {
                return GrowablePathStep::Failed;
            }
            if (copied >= capacity) {
                return GrowablePathStep::NeedMore; // may be truncated
            }
            produced = static_cast<std::size_t>(copied);
            return GrowablePathStep::Done;
        });
    if (!exe_path.empty()) {
        std::filesystem::path dir = std::filesystem::path(exe_path).parent_path();
        if (!dir.empty()) {
            return dir;
        }
    }
    // Fallback only when the module-path query itself fails (or truncates):
    // the previous CWD-based behavior. current_path() can also fail; return an
    // empty path rather than throwing so callers can detect "no anchor".
    std::error_code ec;
    std::filesystem::path cwd = std::filesystem::current_path(ec);
    return ec ? std::filesystem::path{} : cwd;
}

// REQ-R11 (audit §4 M3): pure path arithmetic, no disk access (see header doc).
// UTF-8 in, UTF-8 out: the raw strings are widened via the repo's CP_UTF8
// ToUtf16 seam, joined in the wide domain (where the exe directory is already
// lossless from GetModuleFileNameW), and folded back with ToUtf8. This matches
// how TranslationManager/llama.cpp consume the path (UTF-8 std::string) and
// never reintroduces a lossy ANSI-code-page conversion.
std::string ResolveModelPath(std::string_view raw_path,
                             std::string_view base_dir) {
    if (raw_path.empty()) {
        return {};
    }

    const std::filesystem::path raw{ToUtf16(raw_path)};
    if (raw.is_absolute()) {
        // Absolute paths define their own location; only collapse '.'/'..'.
        return ToUtf8(raw.lexically_normal().native());
    }

    std::filesystem::path base;
    if (!base_dir.empty()) {
        base = std::filesystem::path{ToUtf16(base_dir)}.lexically_normal();
    } else {
        base = GetExecutableDir().lexically_normal();
    }
    if (base.empty()) {
        // No anchor available (module path AND CWD both unresolvable): keep the
        // legacy CWD-relative meaning instead of inventing a wrong directory.
        return ToUtf8(raw.lexically_normal().native());
    }

    const std::filesystem::path joined = (base / raw).lexically_normal();
    if (!PathInsideBase(joined, base)) {
        // '..' escape: DO NOT hand back an absolute path outside the install
        // directory (that would launder a traversal past IsValidModelPath's
        // containment rule). Return the collapsed relative path so validation
        // still sees a relative path and rejects it fail-closed.
        return ToUtf8(raw.lexically_normal().native());
    }
    return ToUtf8(joined.native());
}

// REQ-029-B: config 단일 진실 경로. 설치본(Program Files, BUILTIN\Users:RX)에서는
// exe-dir 쓰기가 불가하므로 %LOCALAPPDATA%\Emebalachat\config.json으로 통일한다.
// 실패 시 empty 반환 → 호출자(GetDefaultConfigPath)가 exe-dir 폐백.
std::filesystem::path AppConfig::GetLocalAppDataConfigPath() {
    PWSTR known = nullptr;
    std::filesystem::path result;
    if (SUCCEEDED(::SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &known))) {
        result = std::filesystem::path(known) / "Emebalachat" / "config.json";
        ::CoTaskMemFree(known);
    }
    return result;  // 실패 시 empty → 호출자가 exe-dir 폐백
}
std::filesystem::path AppConfig::GetDefaultConfigPath() {
    // REQ-029-B (설계서 §2.1 3-b): %LOCALAPPDATA% 우선, empty면 exe-dir 폐백,
    // 그마저 empty면 current_path 폐백(기존 동작 호환).
    const std::filesystem::path lad = GetLocalAppDataConfigPath();
    if (!lad.empty()) {
        return lad;
    }
    const std::filesystem::path exe_dir = GetExecutableDir();
    if (!exe_dir.empty()) {
        return exe_dir / "config.json";
    }
    return std::filesystem::current_path() / "config.json";
}

bool AppConfig::LoadFromFile(const std::filesystem::path& path) {
    std::filesystem::path target_path = path.empty() ? GetDefaultConfigPath() : path;

    // 261231_P2 FIX-054: fail closed when ANY existing component of the config
    // path is a reparse point (a symlink/junction planted at config.json or an
    // ancestor). This mirrors the write side's CREATE_NEW + OPEN_REPARSE_POINT
    // discipline (R2-18) and the account_store path-chain guard. Refusing here
    // also keeps the fresh-install auto-create branch from writing defaults
    // THROUGH a link. Shape-only DIAG (no path, no bytes).
    if (engine_client_policy_sync::PathChainHasReparsePoint(target_path)) {
        DIAG_F("CFG/Read/004: reparse point in config path chain; load refused\n");
        return false;
    }

    // REQ-029-B 마이그레이션: 신규 경로(%LOCALAPPDATA%)에 config가 없고
    // 레거시 exe-dir에만 있으면, 레거시를 읽어 신규 경로로 이관한다.
    // - 신규 경로가 이미 있으면 레거시는 무시(신규가 진실).
    // - 명시적 path 인자가 주어진 테스트/특수 호출은 마이그레이션 대상 아님.
    // - 레거시는 삭제하지 않고 읽기 전용으로 잔존시켜 롤백 여지 보존.
    // 프로세스 시작 시 main.cpp의 인자 없는 LoadFromFile() 호출 1회만 이 분기를
    // 타므로(설계서 §2.5: 스레드 생성 전, 1회, 원자적), 부작용 창은 없다.
    if (path.empty()) {  // 기본 경로 사용 시에만 마이그레이션 판단
        const std::filesystem::path exe_dir = GetExecutableDir();
        if (!exe_dir.empty()) {  // exe-dir 해석 실패 시 판단 보류(설계서 가드 강화)
            const std::filesystem::path legacy = exe_dir / "config.json";
            std::error_code ec_new, ec_legacy;
            const bool new_exists = std::filesystem::exists(target_path, ec_new);
            const bool legacy_exists = std::filesystem::exists(legacy, ec_legacy);
            const bool same_file = !legacy.empty() && !target_path.empty() &&
                                   std::filesystem::equivalent(legacy, target_path, ec_new) && !ec_new;
            if (!new_exists && legacy_exists && !same_file) {
                // 1) 레거시를 메모리로 로드
                // 261231_P2 FIX-054: the legacy read rides the SAME
                // reparse-safe reader as the primary path (a planted
                // junction at the exe-dir legacy file must not launder a
                // foreign document into the new location either).
                std::string legacy_document;
                if (ReadConfigFileReparseSafe(legacy, legacy_document)) {
                    if (FromJsonString(legacy_document)) {
                        // 2) 신규 경로로 저장 (디렉터리 자동 생성은 SaveToFileLocked가 담당)
                        // 3) 레거시는 삭제하지 않고 읽기 전용으로 잔존시켜 롤백 여지 보존
                        SaveToFile(target_path);
                    }
                }
            }
        }
    }

    if (!std::filesystem::exists(target_path)) {
        // Auto-create config file with defaults.
        // Phase 3 (REQ-007, plan §1.4/§2.3): the fresh-install drag target must
        // already be the OS-resolved default, not the compile-time "English"
        // placeholder, BEFORE the save below writes the sticky keys - plan §2.3
        // pins that "the saved value equals the default", and the default is
        // defined as (auto / OS language). Without this, first launch would
        // persist "English" as sticky and REQ-007 could never take effect.
        // The type pair's compile-time defaults already equal the system
        // defaults (REQ-015/016), so only the drag pair needs resolution.
        SetDragLanguages("Auto Detect", ResolveDragDefaultTarget());
        SaveToFile(target_path);
        return true;
    }

    // 261231_P2 FIX-054: reparse-safe read (the write side's CREATE_NEW +
    // OPEN_REPARSE_POINT discipline mirrored on the read path; a planted
    // symlink/junction at config.json fails closed instead of feeding the
    // loader an attacker-chosen document). Same failure status as the old
    // open failure: an unreadable config reads as a failed load, never as
    // "missing" (which would auto-create defaults and overwrite the link).
    std::string document;
    if (!ReadConfigFileReparseSafe(target_path, document)) {
        return false;
    }
    if (FromJsonString(document)) {
        // 261226_0001 Wave 2 Unit E: an absent "explain_on_drag" key was
        // seeded from drag_to_translate during the parse; persist that seeded
        // value immediately so the next load reads an explicit key (the
        // absent-key -> sticky transition the other toggles use).
        if (explain_on_drag_seeded_ || telemetry_schema_reset_seeded_) {
            SaveToFile(target_path);
        }
        return true;
    }
    // R1-13: the document did not parse, so every field is still at its
    // default and the next save (wWinMain's unconditional exit save, or any
    // settings change made in this session) would atomically replace the
    // user's file with those defaults. Preserve the exact bytes FIRST; a
    // healthy load never reaches this line, so a normal config.json round-trip
    // never produces a .bak.
    PreserveMalformedConfigBackup(target_path, document.size());
    return false;
}

bool AppConfig::SaveToFile(const std::filesystem::path& path) const {
    // 261229 W5: the unbound GetAppConfig() fallback carries no loaded
    // document; saving it would atomically overwrite config.json with
    // compile-time defaults, so it refuses. The zoom helpers keep their
    // in-memory scale for the session in that case (no persistence seam bound).
    if (this == &UnboundAppConfigFallback()) {
        return false;
    }
    std::filesystem::path target_path = path.empty() ? GetDefaultConfigPath() : path;
    std::lock_guard<std::mutex> lock(mutex_); // I4: serialize saves + field reads
    return SaveToFileLocked(target_path);
}

// 270101 W1R-SEC14: test seam for the temp-name nonce. nullptr or an empty
// string restores the production CSPRNG source.
void SetConfigTempNonceHexForTest(const wchar_t* hex16) {
    std::lock_guard<std::mutex> lk(g_config_temp_nonce_mu);
    g_config_temp_nonce_override = (hex16 == nullptr) ? std::wstring() : std::wstring(hex16);
}

bool AppConfig::SaveToFileLocked(const std::filesystem::path& target_path) const {
    // SP1-06: never replace the source file with a lossy interpretation of an
    // invalid prompt. Refuse before creating the temp file, leaving the original
    // over-cap/malformed document byte-untouched for the user to repair.
    if (HasInvalidSystemPromptsLocked()) {
        DIAG_F("CFG/Save/004: save refused, invalid system prompt scope or preset bank\n");
        return false;
    }
    // Caller MUST hold mutex_ (SaveToFile). The lock serializes INTRA-PROCESS
    // writers; the unique pid+counter temp name (below) covers cross-process
    // writers and stale leftovers from crashed runs.
    // R2-18 (261128_0001 security close): the temp file is created with a
    // reparse-safe handle (CREATE_NEW + an explicit REPARSE_POINT rejection)
    // and every failure path after the create runs the RAII cleanup, so a
    // planted symlink at the temp path can never redirect the write, and a
    // failed save leaves no orphan temp file behind (the same class closed in
    // the policy writer).
    // R6-01 (261128_0001 last micro): the guard is ARMED only after CreateFileW
    // succeeds. On a CREATE_NEW collision the object at the temp name (a plant
    // or a stale orphan) pre-existed this save and is not ours to delete, and
    // removing it would also be a false CFG/Save/001 cleanup.
    class SaveTempGuard {
      public:
        SaveTempGuard() = default;
        void Arm(const std::filesystem::path& p) {
            path_ = p;
            armed_ = true;
        }
        ~SaveTempGuard() {
            if (armed_ && !released_) {
                std::error_code ec;
                std::filesystem::remove(path_, ec); // best effort, no throw
                if (ec) {
                    // R5-04 (261128_0001 final close, security-reviewer finding
                    // 7): a temp the guard could not delete is a residue the user
                    // never sees, so it gets ONE shape-only line (the Win32 error
                    // code only - never the config bytes, never a path).
                    DIAG_F("CFG/Save/001: config temp cleanup failed (err=%d)\n",
                           static_cast<int>(ec.value()));
                }
            }
        }
        void Release() { released_ = true; }

      private:
        std::filesystem::path path_;
        bool armed_ = false;
        bool released_ = false;
    };

    try {
        if (target_path.has_parent_path()) {
            std::filesystem::create_directories(target_path.parent_path());
        }

        std::filesystem::path tmp_path = target_path;
        // F-07 (v0.10.5 review round 1): a UNIQUE temp name (pid + a
        // process-local counter + 270101 W1R-SEC14: a 64-bit CSPRNG hex nonce).
        // The caller-held mutex serializes INTRA-PROCESS saves only; the old
        // fixed ".tmp" sibling could collide with a concurrent writer in
        // another process (or a leftover from a crashed run) and corrupt the
        // config. The pid+counter pair alone was still predictable
        // (<target>.tmp.<pid>.<seq>), so a same-user process could pre-plant
        // the next sequence name and force a deterministic save DoS; the
        // BCryptGenRandom nonce removes that predictability (and the CREATE_NEW
        // open below still refuses any occupied name).
        static std::atomic<unsigned long long> save_tmp_seq{0};
        const std::wstring temp_nonce = GenerateConfigTempNonceHex16();
        if (temp_nonce.empty()) {
            // 270101 W1R-SEC14: fail closed - never fall back to a predictable
            // temp name when the CSPRNG is unavailable. Shape-only (no path).
            DIAG_F("CFG/Save/005: config temp nonce unavailable (CSPRNG failure); save refused\n");
            return false;
        }
        tmp_path += L".tmp." + std::to_wstring(::GetCurrentProcessId()) + L"." +
                     std::to_wstring(save_tmp_seq.fetch_add(1, std::memory_order_relaxed)) +
                     L"." + temp_nonce;
        SaveTempGuard temp_guard; // R2-18/R6-01: armed after the create succeeds

        std::string json_data = ToJsonStringLocked();
        {
            // CREATE_NEW: fail if anything (a crashed-run leftover or a
            // planted file) already occupies the unique name. The name is
            // pid+counter-unique, so this cannot collide with a legitimate
            // concurrent writer; a collision means tampering or a stale
            // orphan, and both must lose the write, not truncate the target.
            const HANDLE h = ::CreateFileW(
                tmp_path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW,
                FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
            if (h == INVALID_HANDLE_VALUE) {
                // R5-01 (261128_0001 final close): which of the two create-stage
                // refusals fired is the security signal (a collision means the
                // unique name was occupied - tampering or a stale orphan - and an
                // ACL/volume error is something else entirely). Shape-only: the
                // Win32 code, never the path or the bytes.
                // R6-01: the guard stays UNARMED here - whatever occupies the
                // temp name pre-existed this save and is left byte-untouched
                // (no delete, no false CFG/Save/001 cleanup).
                DIAG_F("CFG/Save/002: config temp create refused (err=%d)\n",
                       static_cast<int>(::GetLastError()));
                return false;
            }
            temp_guard.Arm(tmp_path); // R6-01: from here the temp IS ours
            // R2-18 reparse-safety: with OPEN_REPARSE_POINT the handle opens
            // the reparse point itself; refuse to write through anything that
            // IS one (a symlink/junction planted at the temp path must not
            // redirect the config bytes elsewhere).
            BY_HANDLE_FILE_INFORMATION info{};
            const BOOL info_ok = ::GetFileInformationByHandle(h, &info);
            // R6-02 (261128_0001 last micro): only a real
            // GetFileInformationByHandle failure carries a Win32 code; a pure
            // reparse rejection has none, so it logs err=0 instead of a stale
            // unrelated GetLastError().
            const DWORD reparse_err = info_ok ? DWORD{0} : ::GetLastError();
            if (!info_ok ||
                (info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0) {
                ::CloseHandle(h);
                // R5-01: a reparse rejection is a TAMPERING signal worth a line of
                // its own; the attributes are logged as a bitmask only (shape).
                DIAG_F("CFG/Save/003: config temp reparse rejected (attrs=%lx err=%d)\n",
                       static_cast<unsigned long>(info.dwFileAttributes),
                       static_cast<int>(reparse_err));
                return false;
            }
            const auto write_all = [](HANDLE handle, const char* data,
                                      size_t size) -> bool {
                size_t written_total = 0;
                while (written_total < size) {
                    DWORD written = 0;
                    if (!::WriteFile(handle, data + written_total,
                                     static_cast<DWORD>(size - written_total),
                                     &written, nullptr)) {
                        return false;
                    }
                    // R5-02 (261128_0001 final close, security-reviewer finding 4):
                    // a TRUE return with a zero byte count would leave
                    // written_total frozen and spin this loop forever WHILE HOLDING
                    // mutex_ (the GUI thread, every snapshot reader and every other
                    // save would block). No progress is a write failure: bail out
                    // and let the guard remove the partial temp. The bound is the
                    // progress test itself, so a short write still advances normally.
                    if (written == 0) {
                        return false;
                    }
                    written_total += written;
                }
                return true;
            };
            const bool ok = write_all(h, json_data.data(), json_data.size()) &&
                            ::FlushFileBuffers(h);
            ::CloseHandle(h);
            if (!ok) {
                return false;
            }
        }

        // 270101 W1R-SEC14: fail closed when the target path (or any ancestor)
        // is now a symlink/junction. Reusing the shared link-tag-aware
        // PathChainHasReparsePoint keeps the read side's CFG/Read/004 guard and
        // this pre-rename check on one definition; checked as close to the move
        // as the API allows, after the temp is written, so one created during
        // the save window is still caught. The guard removes the temp on the
        // refusal (it is armed and not released).
        if (engine_client_policy_sync::PathChainHasReparsePoint(target_path)) {
            DIAG_F("CFG/Save/006: reparse point in config target chain; save aborted before the rename\n");
            return false;
        }

        // Atomic swap replacing target file safely
        // Backend P2-6 (v0.10.5 handoff section 4.4 item 10): short backoff
        // retry. A transient sharing/lock violation (OneDrive sync, AV scan,
        // an editor holding the file) used to lose the whole save on the
        // first attempt; retry transient errors up to 3 times with a
        // growing backoff before the rename fallback.
        for (int move_attempt = 0; move_attempt < 3; ++move_attempt) {
            if (::MoveFileExW(tmp_path.c_str(), target_path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
                temp_guard.Release(); // the temp name IS the target now
                return true;
            }
            const DWORD move_err = ::GetLastError();
            if (move_err != ERROR_SHARING_VIOLATION && move_err != ERROR_LOCK_VIOLATION &&
                move_err != ERROR_ACCESS_DENIED) {
                break; // non-transient: straight to the rename fallback
            }
            ::Sleep(static_cast<DWORD>(100 * (move_attempt + 1))); // 100, 200 ms
        }

        // Fallback standard rename
        std::error_code ec;
        std::filesystem::rename(tmp_path, target_path, ec);
        if (!ec) {
            temp_guard.Release();
            return true;
        }
        return false;
    } catch (...) {
        return false;
    }
}
std::string AppConfig::ToJsonString() const {
    std::lock_guard<std::mutex> lock(mutex_); // I4
    return ToJsonStringLocked();
}

std::string AppConfig::ToJsonStringLocked() const {
    // Caller MUST hold mutex_ (ToJsonString / SaveToFileLocked).
    // 261231_P2 FIX-050: the unknown-key carrier for THIS object (see
    // UnknownKeyCarrier above). It is re-emitted at the end of each owning
    // block; an object that never loaded an unknown key renders no extra
    // bytes, so every existing byte-identity pin stays green.
    // The carrier lives in user_languages_forward_compat_version_raw_
    // whenever the newer-schema user_languages carrier is NOT armed
    // (see EncodeUnknownKeyCarrier above).
    const UnknownKeyCarrier unknown_keys =
        user_languages_forward_compat_json_.empty()
            ? DecodeUnknownKeyCarrier(user_languages_forward_compat_version_raw_)
            : UnknownKeyCarrier{};
    std::ostringstream ss;
    ss << "{\n";
    ss << "  \"ui_language\": \"" << EscapeJsonString(ui_language) << "\",\n";
    ss << "  \"ui_theme\": \"" << EscapeJsonString(NormalizeUiTheme(ui_theme)) << "\",\n";
    ss << "  \"engine_type\": \"" << EscapeJsonString(engine_type) << "\",\n";
    ss << "  \"model_path\": \"" << EscapeJsonString(model_path) << "\",\n";
    // REQ-045 P4-5 (item 3a-2): ALWAYS serialized so a round trip preserves
    // the user's third-party model pick (same sticky-key policy as model_path).
    ss << "  \"user_model_id\": \"" << EscapeJsonString(user_model_id) << "\",\n";
    ss << "  \"source_language\": \"" << EscapeJsonString(source_language) << "\",\n";
    ss << "  \"target_language\": \"" << EscapeJsonString(target_language) << "\",\n";
    // Phase 3 (plan §2.3): the four context keys are ALWAYS serialized; the
    // sticky distinction lives in FromJsonString's key-presence check, and the
    // defaults-vs-user values are observationally identical until mutated.
    ss << "  \"drag_source_language\": \"" << EscapeJsonString(drag_source_language) << "\",\n";
    ss << "  \"drag_target_language\": \"" << EscapeJsonString(drag_target_language) << "\",\n";
    ss << "  \"drag_target_pinned\": " << (drag_target_pinned ? "true" : "false") << ",\n";
    ss << "  \"type_source_language\": \"" << EscapeJsonString(type_source_language) << "\",\n";
    ss << "  \"type_target_language\": \"" << EscapeJsonString(type_target_language) << "\",\n";
    // 261116_0003 P9a (plan §3 D5/D6): the user-language block and its schema
    // version are ALWAYS serialized (an empty registry as "[]"), same sticky-key
    // policy as the other blocks - the version stays visible and a round trip
    // cannot lose it. A block written by a NEWER schema version is re-emitted
    // verbatim together with ITS declared version (kUserLanguagesSchemaVersion),
    // so the next load keeps preserving it instead of reinterpreting it.
    const bool preserving_forward_compat = !user_languages_forward_compat_json_.empty();
    // 261116_0003 P9a fix PR9-09: a parsed newer version round-trips as its
    // integer; an unparseable one ("abc", "2junk") round-trips as its ORIGINAL
    // text, never as a number this build never saw.
    // 261116_0003 P9a fix2 PR10-01: that preserved text is emitted as a QUOTED,
    // escaped JSON string. The text is kept RAW in memory (never interpreted
    // as a version), so re-emitting it unquoted let a crafted
    // `"user_languages_version": "2\", \"cloud_fallback_enabled\": true"`
    // fabricate sibling config keys on the next save (the sibling-key class
    // PR9-04 closed for the block value). The read side DOES decode the
    // emission: the reader's ParseString unescapes the quoted form back to
    // the same text, so the carrier still round-trips.
    // 261116_0003 P9a fix2 PR10-02: an empty or whitespace-only version text
    // takes the same quoted path (it emits `""`), so the carrier is never armed
    // with the 0 numeric sentinel whose next load reads as "current version"
    // and half-parses the preserved newer block as v1.
    const std::string emitted_user_languages_version =
        preserving_forward_compat
            ? (user_languages_forward_compat_version_text_
                   ? "\"" + EscapeJsonString(user_languages_forward_compat_version_raw_) + "\""
                   : std::to_string(user_languages_forward_compat_version_))
            : std::to_string(kUserLanguagesSchemaVersion);
    ss << "  \"user_languages_version\": " << emitted_user_languages_version << ",\n";
    ss << "  \"user_languages\": "
       << SerializeUserLanguages(user_languages, user_languages_forward_compat_json_) << ",\n";
    ss << "  \"auto_send\": " << (auto_send.load(std::memory_order_relaxed) ? "true" : "false") << ",\n";
    ss << "  \"sound_enabled\": " << (sound_enabled.load(std::memory_order_relaxed) ? "true" : "false") << ",\n";
    // 261108_0002 (WS3): ALWAYS serialized (same sticky-key policy as the
    // other toggles) so a round trip preserves the user's opt-in; the key is
    // absent on every pre-261108 config.json and then reads as false.
    ss << "  \"back_translation_enabled\": " << (back_translation_enabled.load(std::memory_order_relaxed) ? "true" : "false") << ",\n";
    ss << "  \"drag_to_translate\": " << (drag_to_translate ? "true" : "false") << ",\n";
    // 261226_0001 Wave 2 Unit E: ALWAYS serialized (same sticky-key policy as
    // the other toggles) so a round trip preserves the user's choice; a config
    // that never carried the key was seeded from drag_to_translate at load.
    ss << "  \"explain_on_drag\": " << (explain_on_drag ? "true" : "false") << ",\n";
    ss << "  \"explain_allow_openai_fallback\": "
       << (explain_allow_openai_fallback ? "true" : "false") << ",\n";
    ss << "  \"explain_cloud_consent\": " << (explain_cloud_consent ? "true" : "false") << ",\n";
    // 261229: the consent's origin companion rides DIRECTLY next to its bool
    // (the pair is written together) and is ALWAYS serialized (the sticky-key
    // policy, same as the bool); "" (every pre-261229 file) reads as "no
    // origin recorded" = legacy grant.
    ss << "  \"explain_cloud_consent_origin\": \""
       << EscapeJsonString(explain_cloud_consent_origin) << "\",\n";
    // 261226_0001 F8: the Explain model override is ALWAYS serialized (the
    // sticky-key policy) so the round trip preserves the user's pick; "" means
    // "follow the translate model" and is the value every pre-F8 file reads as.
    ss << "  \"explain_openai_model\": \"" << EscapeJsonString(explain_openai_model) << "\",\n";
    ss << "  \"explain_system_prompt\": \"" << EscapeJsonString(explain_system_prompt) << "\",\n";
    // 261226_0001 Wave 3 Unit F: ALWAYS serialized (same sticky-key policy as
    // the other toggles) so a round trip preserves the readiness flag; the key
    // is absent on every pre-261226 config.json and then reads as false.
    ss << "  \"account_auth_enabled\": " << (account_auth_enabled ? "true" : "false") << ",\n";
    // 270101 W1R-3C: the "account_news_optin" serialize line removed with the
    // dead key (sticky-key policy no longer applies to it).
    // 261226_0001 Wave 4a Unit G (T4a telemetry, blueprint §4.2): the six
    // additive telemetry keys are ALWAYS serialized (sticky-key policy) so a
    // round trip preserves the consent token and its D1 consent record.
    // telemetry_consent is a STRING token ("unset" | "granted" | "declined");
    // telemetry_last_sent_utc_date is "" or "YYYY-MM-DD".
    ss << "  \"telemetry_consent\": \"" << EscapeJsonString(telemetry_consent) << "\",\n";
    ss << "  \"telemetry_schema_version\": " << telemetry_schema_version << ",\n";
    ss << "  \"telemetry_last_sent_utc_date\": \""
       << EscapeJsonString(telemetry_last_sent_utc_date) << "\",\n";
    ss << "  \"telemetry_consent_at_utc\": \"" << EscapeJsonString(telemetry_consent_at_utc)
       << "\",\n";
    ss << "  \"telemetry_policy_version\": \"" << EscapeJsonString(telemetry_policy_version)
       << "\",\n";
    ss << "  \"telemetry_schema_hash\": \"" << EscapeJsonString(telemetry_schema_hash)
       << "\",\n";
    // 261226_0001 Wave 4a remediation P1-1/P1-3: the modal prompt
    // latch + the attempt-day cap (separate from the confirmed send date).
    ss << "  \"telemetry_prompt_shown\": "
       << (telemetry_prompt_shown ? "true" : "false") << ",\n";
    ss << "  \"telemetry_last_attempt_utc_date\": \""
       << EscapeJsonString(telemetry_last_attempt_utc_date) << "\",\n";
    // 261226_0001 Wave 0.2 Unit C: ALWAYS serialized (same sticky-key policy as
    // the other toggles) so a round trip preserves the user's choice; the key
    // is absent on every pre-261226 config.json and then reads as true.
    ss << "  \"smart_bypass_pulse\": " << (smart_bypass_pulse ? "true" : "false") << ",\n";
    ss << "  \"badge_visible\": " << (badge_visible ? "true" : "false") << ",\n";
    ss << "  \"cloud_fallback_enabled\": " << (cloud_fallback_enabled ? "true" : "false") << ",\n";
    // 261123_0001 ctx-pilot: ALWAYS serialized (same sticky-key policy as the
    // other toggles) so a round trip preserves the user's choice; the key is
    // absent on every pre-261123 config.json and then reads as false.
    ss << "  \"local_context_enabled\": " << (local_context_enabled ? "true" : "false") << ",\n";
    // 261231 A4: ALWAYS serialized (same sticky-key policy as the sibling
    // toggles); the key is absent on every pre-261231 config.json and then
    // reads as the compile-time default true (the kill switch is on).
    ss << "  \"custom_prompt_to_engine_enabled\": "
       << (custom_prompt_to_engine_enabled ? "true" : "false") << ",\n";
    // REQ-043 (plan §5.1-2): the engine_host block is ALWAYS serialized so a
    // round trip preserves the values (same sticky-key policy as the Phase 3
    // language keys).
    ss << "  \"engine_host\": {\n";
    ss << "    \"enabled\": " << (engine_host.enabled ? "true" : "false") << ",\n";
    ss << "    \"spawn\": " << (engine_host.spawn ? "true" : "false") << ",\n";
    ss << "    \"idle_exit_ms\": " << engine_host.idle_exit_ms << ",\n";
    // REQ-060: the two new keys are ALWAYS serialized too (same sticky-key
    // policy), so an untouched round trip writes back the defaults.
    ss << "    \"worker_idle_ms\": " << engine_host.worker_idle_ms << ",\n";
    ss << "    \"warmup\": " << (engine_host.warmup ? "true" : "false");
    // 261231_P2 FIX-050: unknown engine_host.* keys re-emitted verbatim
    // (the newline the known tail above used to carry now follows the
    // extension).
    EmitUnknownKeyMembers(ss, unknown_keys.engine_host, "    ");
    ss << "\n  },\n";
    // REQ-045 P4-3 (design §3b): the openai block is ALWAYS serialized so a
    // round trip preserves the values (same sticky-key policy as engine_host).
    // The key is written DPAPI-protected, never in cleartext.
    ss << "  \"openai\": {\n";
    ss << "    \"base_url\": \"" << EscapeJsonString(openai.base_url) << "\",\n";
    ss << "    \"model\": \"" << EscapeJsonString(openai.model) << "\",\n";
    // 261121_0001 U-H (contract C2): ALWAYS serialized like every other key of
    // this block (the sticky-key policy above), so a round trip cannot lose
    // the user's pick and a config.json written by this build always shows the
    // setting. The encoded value "" means UNSET: the request body then omits
    // the reasoning_effort key entirely (a non-reasoning model rejects it with
    // HTTP 400), which is why "" is the default and can never be confused with
    // the standard "none" effort value.
    ss << "    \"reasoning_effort\": \"" << EscapeJsonString(openai.reasoning_effort) << "\",\n";
    // 261229_0002 Wave 5: the Explain leg's own effort, ALWAYS serialized
    // (the sticky-key policy of this block). "" = follow the translate block's
    // reasoning_effort (the pre-Wave-5 shape); a non-empty value overrides the
    // ExplainCompletion body ONLY.
    ss << "    \"explain_reasoning_effort\": \"" << EscapeJsonString(openai.explain_reasoning_effort)
       << "\",\n";
    ss << "    \"api_key_dpapi\": \"" << EscapeJsonString(openai.api_key_dpapi) << "\",\n";
    ss << "    \"api_key_sha256\": \"" << EscapeJsonString(openai.api_key_sha256) << "\",\n";
    ss << "    \"http_consent_given\": " << (openai.http_consent_given ? "true" : "false") << ",\n";
    // V10F-R1 F-17: ALWAYS serialized (the sticky-key policy of this block),
    // so a round trip preserves the consented origin next to the consent
    // itself; "" is the default (no origin ever consented). The value is
    // JSON-escaped on the write side, so it can never break the file.
    ss << "    \"http_consent_origin\": \"" << EscapeJsonString(openai_http_consent_origin)
       << "\",\n";
    // 261203_0001 SP-1: the openai-GLOBAL system-prompt pair, emitted INSIDE
    // the block ONLY while the scope is non-inherit (the fold-gated emission
    // discipline — both keys are absent on every pre-SP-1 file, so an
    // untouched block round-trips byte-identical). Empty is custom+"" on the
    // wire; Builtin carries the override token alone. Inserted ahead of the
    // always-emitted temperature tail so the block keeps valid trailing
    // commas in every branch.
    if (openai_prompt.mode == SystemPromptMode::Custom ||
        openai_prompt.mode == SystemPromptMode::Empty) {
        ss << "    \"system_prompt\": \"" << EscapeJsonString(openai_prompt.text)
           << "\",\n";
        ss << "    \"system_prompt_override\": \"custom\",\n";
    } else if (openai_prompt.mode == SystemPromptMode::Builtin) {
        ss << "    \"system_prompt_override\": \"builtin\",\n";
    }
    // 261128_0001 (v0.10.11): the opt-in temperature pair, ALWAYS serialized
    // (the sticky-key policy of this block), so an untouched round trip writes
    // back the defaults (false / 0.2) and a pre-261128_0001 reader ignores
    // both keys (ApplyOpenAiConfigPair has no branch for them).
    ss << "    \"send_temperature\": " << (openai_send_temperature ? "true" : "false") << ",\n";
    ss << "    \"temperature\": " << openai_temperature << ",\n";
    // 261229_0002 Wave 5: the Explain leg's own opt-in pair, ALWAYS serialized
    // with the same sticky-key policy (a pre-Wave-5 reader ignores both keys).
    // false (the default) emits no "temperature" on the explain body at all —
    // the translate pair never leaks into the explain leg.
    ss << "    \"explain_send_temperature\": "
       << (explain_send_temperature ? "true" : "false") << ",\n";
    ss << "    \"explain_temperature\": " << explain_temperature;
    // 261230 (vision trust): the per-(origin, model) trust list, emitted ONLY
    // while non-empty (the openai_model_history posture: absent == no trust
    // entries, so every pre-261230 config.json round-trips byte-identical and
    // an older reader ignores the unknown in-block key).
    if (!openai_vision_trusted_models.empty()) {
        ss << ",\n    \"vision_trusted_models\": [";
        for (std::size_t i = 0; i < openai_vision_trusted_models.size(); ++i) {
            if (i != 0) {
                ss << ", ";
            }
            ss << "\"" << EscapeJsonString(openai_vision_trusted_models[i]) << "\"";
        }
        ss << "]";
    }
    // 261231 FIX 2: the one-time image-send consent record, emitted ONLY while
    // true (absent == the card still shows; a pre-261231 file round-trips
    // byte-identical and an older reader ignores the unknown in-block key).
    if (explain_image_consent_once) {
        ss << ",\n    \"explain_image_consent_once\": true";
        // 261231 FIX 5: the grant is bound to the canonical origin it was
        // confirmed for (emitted only alongside the true flag).
        ss << ",\n    \"explain_image_consent_origin\": \""
           << EscapeJsonString(explain_image_consent_origin) << "\"";
    }
    // 261231_P2 FIX-050: unknown openai.* keys re-emitted verbatim at the
    // end of the block (key order normalises; values keep their source
    // bytes).
    EmitUnknownKeyMembers(ss, unknown_keys.openai, "    ");
    ss << "\n  },\n";
    // 261203_0001 SP-1: the COMMON pair (two top-level keys), emitted ONLY
    // while the scope is non-inherit. A pre-SP-1 config.json has neither key,
    // so the round trip stays byte-identical until the user edits the scope.
    if (common_system_prompt.mode == SystemPromptMode::Custom ||
        common_system_prompt.mode == SystemPromptMode::Empty) {
        ss << "  \"system_prompt\": \"" << EscapeJsonString(common_system_prompt.text)
           << "\",\n";
        ss << "  \"system_prompt_override\": \"custom\",\n";
    } else if (common_system_prompt.mode == SystemPromptMode::Builtin) {
        ss << "  \"system_prompt_override\": \"builtin\",\n";
    }
    // 261122_0001 B-U1 + fix-A1 (R1-12): the library is emitted while
    // non-empty; an EMPTY library emits an explicit [] once the fold has been
    // touched (openai_profiles_set — a delete-all is a real edit the next
    // load must not migrate away). The key stays omitted only while never
    // set, keeping every pre-261122_0001 config.json byte-identical (the
    // openai_declared_languages precedent).
    if (!openai_profiles.empty()) {
        ss << "  \"openai_profiles\": " << SerializeOpenAiProfiles(openai_profiles) << ",\n";
    } else if (openai_profiles_set) {
        ss << "  \"openai_profiles\": [],\n";
    }
    // 261205_0002 S2: one shared bank, emitted only after an explicit touch.
    // Slot order is storage order; cleared slots become empty entries so the
    // three UI positions remain stable across save/load. No text is preseeded.
    if (system_prompt_presets_set) {
        const bool any_occupied = std::any_of(
            system_prompt_presets.begin(), system_prompt_presets.end(),
            [](const SystemPromptPresetEntry& preset) { return preset.occupied; });
        if (!any_occupied) {
            ss << "  \"system_prompt_presets\": [],\n";
        } else {
            ss << "  \"system_prompt_presets\": [";
            for (std::size_t i = 0; i < kSystemPromptPresetSlots; ++i) {
                if (i != 0) ss << ", ";
                const auto& preset = system_prompt_presets[i];
                if (preset.occupied) {
                    ss << "{\"name\": \"" << EscapeJsonString(preset.name)
                       << "\", \"text\": \"" << EscapeJsonString(preset.text) << "\"}";
                } else {
                    ss << "{\"name\": \"\", \"text\": \"\"}";
                }
            }
            ss << "],\n";
        }
    }
    // 261116_0003 P9c-1a: the OpenAI declared-language set, emitted ONLY while
    // non-empty. Unlike the openai block above (sticky keys, so an untouched
    // round trip rewrites the defaults), an EMPTY set carries no information:
    // "key absent" already means "not declared", so omitting it keeps every
    // pre-P9c config.json byte-identical and adds no noise to new ones. The
    // member holds the canonical form (registry codes, registry order), so the
    // emitted order is stable for any input order.
    if (!openai_declared_languages.empty()) {
        ss << "  \"openai_declared_languages\": [";
        for (std::size_t i = 0; i < openai_declared_languages.size(); ++i) {
            if (i != 0) {
                ss << ", ";
            }
            ss << "\"" << EscapeJsonString(openai_declared_languages[i]) << "\"";
        }
        ss << "],\n";
    }
    // 261226_0001 F8: the model-id history, emitted ONLY while non-empty (the
    // openai_declared_languages posture: absent == no history, so every pre-F8
    // config.json stays byte-identical and an untouched new file adds no noise).
    if (!openai_model_history.empty()) {
        ss << "  \"openai_model_history\": [";
        for (std::size_t i = 0; i < openai_model_history.size(); ++i) {
            if (i != 0) {
                ss << ", ";
            }
            ss << "\"" << EscapeJsonString(openai_model_history[i]) << "\"";
        }
        ss << "],\n";
    }
    // 261203_0001 SP-1: the local / user_gguf scope objects, emitted ONLY
    // while the respective scope is non-inherit. Both are NEW top-level
    // objects (assumption A2) whose only members are the pair; absent on
    // every pre-SP-1 file, so the round trip stays byte-identical until a
    // scope is edited. Empty is custom+"" on the wire; Builtin carries the
    // override token alone.
    if (local_prompt.mode != SystemPromptMode::Inherit) {
        ss << "  \"local\": {\n";
        if (local_prompt.mode == SystemPromptMode::Custom ||
            local_prompt.mode == SystemPromptMode::Empty) {
            ss << "    \"system_prompt\": \"" << EscapeJsonString(local_prompt.text)
               << "\",\n";
            ss << "    \"system_prompt_override\": \"custom\"\n";
        } else {
            ss << "    \"system_prompt_override\": \"builtin\"\n";
        }
        ss << "  },\n";
    }
    if (user_gguf_prompt.mode != SystemPromptMode::Inherit) {
        ss << "  \"user_gguf\": {\n";
        if (user_gguf_prompt.mode == SystemPromptMode::Custom ||
            user_gguf_prompt.mode == SystemPromptMode::Empty) {
            ss << "    \"system_prompt\": \"" << EscapeJsonString(user_gguf_prompt.text)
               << "\",\n";
            ss << "    \"system_prompt_override\": \"custom\"\n";
        } else {
            ss << "    \"system_prompt_override\": \"builtin\"\n";
        }
        ss << "  },\n";
    }
    ss << "  \"diag_log_enabled\": " << (diag_log_enabled ? "true" : "false") << ",\n";
    ss << "  \"diag_log_content\": " << (diag_log_content ? "true" : "false") << ",\n";
    ss << "  \"privacy_notice_shown\": " << (privacy_notice_shown ? "true" : "false") << ",\n";
    // 261226_0001 Wave 0.2 Unit C: ALWAYS serialized (same sticky-key policy);
    // a pre-261226 config.json lacks the key and reads as false (card eligible).
    ss << "  \"sandbox_shown\": " << (sandbox_shown ? "true" : "false") << ",\n";
    // 261226_0001 F6: ALWAYS serialized (same sticky-key policy); a pre-261226
    // config.json lacks the key and reads as false (tutorial eligible once).
    ss << "  \"tutorial_shown\": " << (tutorial_shown ? "true" : "false") << ",\n";
    ss << "  \"drag_hotkey\": \"" << EscapeJsonString(drag_hotkey) << "\",\n";
    ss << "  \"hotkey_toggle\": \"" << EscapeJsonString(hotkey_toggle) << "\",\n";
    ss << "  \"hotkey_lang\": \"" << EscapeJsonString(hotkey_lang) << "\",\n";
    ss << "  \"hotkey_mode\": \"" << EscapeJsonString(hotkey_mode) << "\",\n";
    // V10F (L4-C, session 261122_0002 P2-D): the explicit selection-translate
    // combo. Emitted next to the other hotkeys so a reader sees the whole
    // hotkey surface in one block; a pre-V10F config.json has no such key and
    // keeps the compile-time default (the FromJsonString branch below leaves
    // the member untouched on absence, the REQ-201/diag-key precedent).
    ss << "  \"hotkey_selection_translate\": \"" << EscapeJsonString(hotkey_selection_translate) << "\",\n";
    // 261226_0001 Wave 2 Unit E: the optional selection-explain hotkey (default
    // "" = unset); always serialized so a round trip keeps a bound chord.
    ss << "  \"hotkey_explain_selection\": \"" << EscapeJsonString(hotkey_explain_selection) << "\",\n";
    ss << "  \"temperature\": " << temperature << ",\n";
    ss << "  \"top_p\": " << top_p << ",\n";
    ss << "  \"top_k\": " << top_k << ",\n";
    ss << "  \"repetition_penalty\": " << repetition_penalty << ",\n";
    // 261229 W5: the shared reading-text zoom, emitted ONLY while it differs
    // from the 1.0 default (the openai_declared_languages / openai_model_history
    // fold-gated posture): an untouched config.json stays byte-identical, and
    // an absent key reads back as the 1.0 default in the parser below.
    // The epsilon keeps a float-rounding residue of a -/+ round trip
    // (e.g. 1.0 - 0.15 + 0.15 -> 0.99999994) from printing as a bare "1".
    if (std::fabs(tooltip_font_scale - 1.0f) > 1e-4f) {
        ss << "  \"tooltip_font_scale\": " << tooltip_font_scale << ",\n";
    }
    ss << "  \"badge_x\": " << badge_x << ",\n";
    ss << "  \"badge_y\": " << badge_y;
    // 261231_P2 FIX-050: unknown top-level keys re-emitted verbatim at
    // the end of the document (the badge_y line above no longer carries
    // the final newline; the block close supplies it).
    EmitUnknownKeyMembers(ss, unknown_keys.top_level, "  ");
    ss << "\n}\n";
    return ss.str();
}

SystemPromptScopeState ParseSystemPromptPair(std::string_view raw_block) {
    if (raw_block.find_first_not_of(" \t\r\n") == std::string_view::npos) return {};
    SimpleJsonReader reader(raw_block);
    std::vector<std::pair<std::string, std::string>> pairs;
    if (!reader.ParseObject(pairs)) {
        SystemPromptScopeState invalid;
        invalid.mode = SystemPromptMode::Invalid;
        invalid.touched = true;
        return invalid;
    }
    std::string text;
    std::string override_token;
    bool text_key_present = false;
    bool override_key_present = false;
    for (const auto& [k, v] : pairs) {
        if (k == "system_prompt") {
            text = v;
            text_key_present = true;
        } else if (k == "system_prompt_override") {
            override_token = v;
            override_key_present = true;
        }
    }
    return MakeSystemPromptScopeState(override_token, text,
                                      override_key_present, text_key_present);
}

bool AppConfig::FromJsonString(std::string_view json) {
    SimpleJsonReader reader(json);
    std::vector<std::pair<std::string, std::string>> pairs;
    if (!reader.ParseObject(pairs)) {
        // 261231_P2 FIX-050: a failed load keeps defaults; clear the
        // in-object unknown-key carrier so a previous document's keys
        // cannot leak into the next save.
        const std::lock_guard<std::mutex> lock(mutex_);
        if (user_languages_forward_compat_json_.empty()) {
            user_languages_forward_compat_version_raw_.clear();
        }
        return false; // Retain defaults on parse failure
    }

    const std::lock_guard<std::mutex> lock(mutex_); // I4: writes are visible to all reader threads
    // 261231_P2 FIX-050: the in-object unknown-key carrier is rebuilt
    // from THIS document at the end of the parse (after the
    // user_languages block decided which use the shared member has).
    // 261209_0001 U5: identities describe this process's target-value history,
    // not persisted config history. Every successful load starts a new epoch.
    type_target_revision_ = 0;
    drag_target_revision_ = 0;
    bool has_new_schema = false; // Phase 3: drag_target_language key present?
    // 261226_0001 Wave 2 Unit E: the Explain bar toggle's PRESENCE flag. An
    // absent key seeds from drag_to_translate (after the loop, once every key
    // is parsed) and marks the load for an immediate persist.
    bool has_explain_on_drag_key = false;
    // 261226_0001 Wave 4a Unit G (T4a telemetry): deferred consent-state
    // normalization (schema-version reset) after the loop.
    int raw_telemetry_schema_version = 0;
    bool has_telemetry_schema_version_key = false;
    // 261116_0003 P9a: the user-language block is DEFERRED to after the loop.
    // The version key may appear after the array in a hand-edited file, and the
    // version decides whether the array is parsed or preserved verbatim.
    // 261116_0003 P9a fix PR9-04/PR9-09: the block value is the RAW source
    // text (the reader captured it undecoded), and the version text is kept
    // for the strict digit-only validation below.
    std::string raw_user_languages;
    bool has_user_languages_key = false;
    std::string raw_user_languages_version;
    bool has_user_languages_version_key = false;
    // 261116_0003 P9c-1a: the declared-language array is captured RAW too (an
    // array value always is) and parsed after the loop.
    std::string raw_openai_declared_languages;
    bool has_openai_declared_languages_key = false;
    // 261226_0001 F8: the model-id history array (same RAW capture posture);
    // normalized after the loop.
    std::string raw_openai_model_history;
    bool has_openai_model_history_key = false;
    // 261122_0001 B-U1: the profile library array is captured RAW (the same
    // posture) and parsed after the loop, next to the migration check.
    std::string raw_openai_profiles;
    bool has_openai_profiles_key = false;
    // 261205_0002 S2: capture the optional preset bank raw to preserve value types.
    std::string raw_system_prompt_presets;
    bool has_system_prompt_presets_key = false;
    // 261203_0001 SP-1: the COMMON pair rides the top level as two decoded
    // string keys (scalar posture, like the other top-level strings); the
    // scope is normalized after the loop next to the other deferred blocks.
    std::string raw_common_system_prompt_text;
    bool has_common_system_prompt_text_key = false;
    std::string raw_common_system_prompt_override;
    bool has_common_system_prompt_override_key = false;
    for (const auto& [k, v] : pairs) {
        if (k == "ui_language") {
            ui_language = v;
        } else if (k == "ui_theme") {
            ui_theme = NormalizeUiTheme(v);
        } else if (k == "engine_type") {
            engine_type = v;
        } else if (k == "model_path") {
            model_path = v;
        } else if (k == "user_model_id") {
            // REQ-045 P4-5 (item 3a-2): key absent on every pre-REQ-045
            // config.json => the field keeps its compile-time default ""
            // (the pinned Hy-MT2 model keeps serving, AC-4).
            user_model_id = v;
        } else if (k == "source_language") {
            source_language = v;      // legacy
        } else if (k == "target_language") {
            target_language = v;      // legacy
        } else if (k == "drag_source_language") {
            drag_source_language = v;
        } else if (k == "drag_target_language") {
            drag_target_language = v;
            has_new_schema = true;
        } else if (k == "drag_target_pinned") {
            // F2: user-picked target provenance. Key absent on every pre-F2
            // config => pinned stays false (AUTO default, re-pivotable),
            // which is the correct backward-compatible reading.
            drag_target_pinned = (v == "true");
        } else if (k == "type_source_language") {
            type_source_language = v;
        } else if (k == "type_target_language") {
            type_target_language = v;
        } else if (k == "auto_send") {
            auto_send.store(v == "true", std::memory_order_relaxed);
        } else if (k == "sound_enabled") {
            sound_enabled.store(v == "true", std::memory_order_relaxed);
        } else if (k == "back_translation_enabled") {
            // 261108_0002 (WS3): key absent on every pre-261108 config.json =>
            // the field keeps its compile-time default false (opt-in card).
            back_translation_enabled.store(v == "true", std::memory_order_relaxed);
        } else if (k == "drag_to_translate") {
            drag_to_translate = (v == "true");
        } else if (k == "smart_bypass_pulse") {
            // 261226_0001 Wave 0.2 Unit C: key absent on every pre-261226
            // config.json => the field keeps its compile-time default true.
            smart_bypass_pulse = (v == "true");
        } else if (k == "badge_visible") {
            // 261226_0001 Wave 1 follow-up Unit D2: absent keeps true, matching
            // the pre-persistence startup behavior.
            badge_visible = (v == "true");
        } else if (k == "cloud_fallback_enabled") {
            cloud_fallback_enabled = (v == "true");
        } else if (k == "local_context_enabled") {
            // 261123_0001 ctx-pilot: key absent on every pre-261123 config.json
            // => the field keeps its compile-time default false (the pilot
            // starts disabled). The same tolerant bool discipline as the
            // sibling bools: only the exact string "true" reads as true.
            local_context_enabled = (v == "true");
        } else if (k == "custom_prompt_to_engine_enabled") {
            // 261231 A4: key absent on every pre-261231 config.json => the
            // field keeps its compile-time default true (the kill switch is
            // on). Same tolerant bool discipline as the sibling bools: only
            // the exact string "true" reads as true, so a malformed value
            // fails CLOSED (no custom prompt reaches the engine).
            custom_prompt_to_engine_enabled = (v == "true");
        } else if (k == "engine_host") {
            // REQ-043: nested block captured verbatim by the reader; absent
            // on every pre-REQ-043 config.json => the defaults survive.
            ParseEngineHostBlock(v, engine_host);
        } else if (k == "openai") {
            // REQ-045 P4-3: nested block captured verbatim by the reader;
            // absent on every pre-REQ-045 config.json => the defaults survive.
            ParseOpenAiBlock(v, openai);
            // V10F-R1 F-17: the consent origin rides the same raw block (the
            // active block only; profile entries carry no scope).
            openai_http_consent_origin = ParseOpenAiHttpConsentOrigin(v);
            // 261128_0001 (v0.10.11): the opt-in temperature pair rides the
            // same raw block (the ParseOpenAiHttpConsentOrigin posture —
            // absent keys -> compile-time defaults false / 0.2f, so every
            // pre-261128_0001 config loads with the send OFF).
            const OpenAiTemperatureControls temperature_controls =
                ParseOpenAiTemperatureControls(v);
            openai_send_temperature = temperature_controls.send_temperature;
            openai_temperature = temperature_controls.temperature;
            // 261229_0002 Wave 5: the Explain leg's own pair rides the same raw
            // block (absent keys -> false / 0.2f, so the explain body keeps the
            // pre-Wave-5 default shape until the user opts in here).
            explain_send_temperature = temperature_controls.explain_send_temperature;
            explain_temperature = temperature_controls.explain_temperature;
            // 261203_0001 SP-1: the openai-GLOBAL system-prompt pair rides
            // the same raw block (the same posture — absent keys ->
            // Inherit+untouched, so every pre-SP-1 config loads untouched and
            // the request bytes stay identical).
            openai_prompt = ParseSystemPromptPair(v);
            // 261230 (vision trust): the (origin|model) trust list rides the
            // same raw block (the ParseOpenAiHttpConsentOrigin posture: absent
            // key -> empty list, so every pre-261230 config loads untrusted).
            openai_vision_trusted_models = ParseOpenAiVisionTrustedModels(v);
            // 261231 FIX 2: the one-time image-send consent record rides the
            // same raw block; absent -> false (every pre-261231 config still
            // asks for its first image consent).
            explain_image_consent_once = ParseOpenAiExplainImageConsentOnce(v);
            // 261231 FIX 5: the origin the grant belongs to rides the same
            // raw block; absent -> empty (the gate re-asks once).
            explain_image_consent_origin = ParseOpenAiExplainImageConsentOrigin(v);
        } else if (k == "system_prompt") {
            // 261203_0001 SP-1: the COMMON pair's payload (a top-level
            // string, decoded by the reader). Key absent on every pre-SP-1
            // config.json => the scope stays Inherit+untouched (handled with
            // its sibling key after the loop).
            raw_common_system_prompt_text = v;
            has_common_system_prompt_text_key = true;
        } else if (k == "system_prompt_override") {
            raw_common_system_prompt_override = v;
            has_common_system_prompt_override_key = true;
        } else if (k == "local") {
            // 261203_0001 SP-1: NEW top-level object, captured RAW by the
            // reader; parsed through the shared choke. A PRESENT object is
            // authoritative for the scope; an ABSENT key keeps the member
            // (the reader-wide top-level convention).
            if (SystemPromptScopeState parsed = ParseSystemPromptPair(v); parsed.touched) {
                local_prompt = std::move(parsed);
            }
        } else if (k == "user_gguf") {
            // 261203_0001 SP-1: the user-GGUF scope object (the "local"
            // discipline verbatim).
            if (SystemPromptScopeState parsed = ParseSystemPromptPair(v); parsed.touched) {
                user_gguf_prompt = std::move(parsed);
            }
        } else if (k == "openai_declared_languages") {
            // 261116_0003 P9c-1a: an ARRAY value is captured RAW by the reader
            // (the same path engine_host takes for its object), so the text is
            // parsed after the loop, next to the publish that mirrors it into
            // the engine-view filter.
            raw_openai_declared_languages = v;
            has_openai_declared_languages_key = true;
        } else if (k == "openai_profiles") {
            // 261122_0001 B-U1: an ARRAY value is captured RAW by the reader,
            // parsed after the loop next to the migration check (the key's
            // PRESENCE suppresses the synthesis, so both need their flags).
            raw_openai_profiles = v;
            has_openai_profiles_key = true;
        } else if (k == "system_prompt_presets") {
            raw_system_prompt_presets = v;
            has_system_prompt_presets_key = true;
        } else if (k == "user_languages_version") {
            // 261116_0003 P9a fix PR9-09: the text is validated STRICTLY
            // (digit-only) in the deferred handling below; a non-numeric or
            // newer version is never guessed at as the current version.
            raw_user_languages_version = v;
            has_user_languages_version_key = true;
        } else if (k == "user_languages") {
            // 261116_0003 P9a: deferred (see the declaration above).
            raw_user_languages = v;
            has_user_languages_key = true;
        } else if (k == "diag_log_enabled") {
            // REQ-201: key absent on every pre-260911 config.json => the field
            // keeps its compile-time default false (opt-in log FILE sink — the
            // release posture ships with logging OFF).
            diag_log_enabled = (v == "true");
        } else if (k == "diag_log_content") {
            // REQ-003: key absent on every pre-260909 config.json => the field
            // keeps its compile-time default false (opt-in content logging).
            diag_log_content = (v == "true");
        } else if (k == "privacy_notice_shown") {
            // REQ-208/SEC-1: key absent on every pre-260911 config.json => the
            // field keeps its compile-time default false, so a fresh install
            // fires the first-run privacy popup (the blocking serving gate —
            // design 144800 §2.3/§2.6 option (i)).
            privacy_notice_shown = (v == "true");
        } else if (k == "sandbox_shown") {
            // 261226_0001 Wave 0.2 Unit C: key absent on every pre-261226
            // config.json => the field keeps its compile-time default false
            // (the first-run sandbox card stays eligible once).
            sandbox_shown = (v == "true");
        } else if (k == "tutorial_shown") {
            // 261226_0001 F6: key absent on every pre-261226 config.json =>
            // the field keeps its compile-time default false, so the first-run
            // interactive tutorial stays eligible once.
            tutorial_shown = (v == "true");
        } else if (k == "drag_hotkey") {
            drag_hotkey = v;
        } else if (k == "badge_x") {
            try { badge_x = std::stoi(v); } catch (...) {}
        } else if (k == "badge_y") {
            try { badge_y = std::stoi(v); } catch (...) {}
        } else if (k == "hotkey_toggle") {
            hotkey_toggle = v;
        } else if (k == "hotkey_lang") {
            hotkey_lang = v;
        } else if (k == "hotkey_mode") {
            hotkey_mode = v;
        } else if (k == "explain_on_drag") {
            // 261226_0001 Wave 2 Unit E: PRESENT key is authoritative. The
            // absent-key seeding runs after the loop (from drag_to_translate).
            explain_on_drag = (v == "true");
            has_explain_on_drag_key = true;
        } else if (k == "explain_allow_openai_fallback") {
            // Key absent on every pre-261226 config.json => keeps false.
            explain_allow_openai_fallback = (v == "true");
        } else if (k == "explain_cloud_consent") {
            // SEC-04 dedicated cloud consent: absent => false (never inferred
            // from cloud_fallback_enabled or the engine type).
            explain_cloud_consent = (v == "true");
        } else if (k == "explain_cloud_consent_origin") {
            // 261229: the origin companion of the consent bool (a decoded
            // top-level string, the explain_openai_model posture). Absent =>
            // "" = legacy grant with no recorded host, which the egress gate
            // treats exactly as before. A garbage/non-matching value can only
            // INVALIDATE a grant at the gate (fail closed), so no repair here.
            explain_cloud_consent_origin = v;
        } else if (k == "explain_system_prompt") {
            // 261226_0001 F4: plain string only. Validate the raw JSON type and
            // byte cap before accepting; an over-cap/non-string value is ignored
            // and never joins the translation Invalid/save-refusal contract.
            // 261226_0001 3-seat remediation (seat B P2): the cap is measured on
            // the DECODED value, the same unit SetExplainSystemPrompt caps on
            // save (CapOpenAiConfigField over the decoded bytes). Measuring the
            // raw escaped bytes here made an escape-heavy prompt (newlines,
            // quotes, backslashes) that SAVED at the 16384-byte cap fail the
            // reload check and be silently dropped.
            std::vector<std::pair<std::string, std::string>> raw_pairs;
            SimpleJsonReader raw_reader(json);
            if (raw_reader.ParseObject(raw_pairs, true)) {
                for (const auto& [raw_key, raw_value] : raw_pairs) {
                    if (raw_key == k && raw_value.size() >= 2 &&
                        raw_value.front() == '\"' && raw_value.back() == '\"' &&
                        v.size() <= kMaxSystemPromptConfigBytes) {
                        explain_system_prompt = v;
                    }
                }
            }
        } else if (k == "explain_openai_model") {
            // 261226_0001 F8: the Explain model override. Absent => "" = follow
            // the translate model (every pre-F8 config.json). The value is a
            // raw model id; the writer escapes it, so the reader's decoded text
            // round-trips unchanged.
            explain_openai_model = v;
        } else if (k == "openai_model_history") {
            // 261226_0001 F8: an ARRAY value is captured RAW by the reader;
            // normalized (cap / trim / dedupe) after the loop.
            raw_openai_model_history = v;
            has_openai_model_history_key = true;
        } else if (k == "account_auth_enabled") {
            // 261226_0001 Wave 3 Unit F; v0.10.14 FIX-1 F1: absent => the
            // compile-time default TRUE (email/password sign-in is the
            // working path); an explicit "false" still restores the full
            // zero-surface gate.
            account_auth_enabled = (v == "true");
        } else if (k == "telemetry_consent") {
            // 261226_0001 Wave 4a Unit G: absent => "unset" (the one-time
            // modal is still due; NEVER defaulted to granted). Normalized
            // after the loop.
            telemetry_consent = v;
        } else if (k == "telemetry_schema_version") {
            // Deferred normalization: any version != the current schema
            // resets the consent to "unset" (re-prompt) after the loop.
            raw_telemetry_schema_version = 0;
            try {
                raw_telemetry_schema_version = std::stoi(v);
            } catch (...) {
                raw_telemetry_schema_version = 0;
            }
            has_telemetry_schema_version_key = true;
        } else if (k == "telemetry_last_sent_utc_date") {
            telemetry_last_sent_utc_date = v;
        } else if (k == "telemetry_consent_at_utc") {
            telemetry_consent_at_utc = v;
        } else if (k == "telemetry_policy_version") {
            telemetry_policy_version = v;
        } else if (k == "telemetry_schema_hash") {
            telemetry_schema_hash = v;
        } else if (k == "telemetry_prompt_shown") {
            telemetry_prompt_shown = (v == "true");
        } else if (k == "telemetry_last_attempt_utc_date") {
            telemetry_last_attempt_utc_date = v;
        } else if (k == "hotkey_explain_selection") {
            // Stored verbatim like every other hotkey_* field; unset/invalid
            // simply leaves the hotkey unregistered.
            hotkey_explain_selection = v;
        } else if (k == "hotkey_selection_translate") {
            // V10F (L4-C, 261122_0002 P2-D): stored verbatim, exactly like the
            // other hotkey_* fields - the pure ParseHotkey seam in hook
            // Start() owns validation and falls back to the default spec, so a
            // junk value here can never disable the flow or be re-saved as a
            // non-parseable combo by itself.
            hotkey_selection_translate = v;
        } else if (k == "temperature") {
            // SEC Batch B (Medium 3 hardening, accepted per 235914 §5): clamp at
            // the single JSON choke point. std::stof accepts quoted "nan"/"inf"
            // strings, so std::isfinite + range tests run here; a non-finite or
            // out-of-range value falls back to the field default (config.hpp
            // sampler note: 0.0f/0.6f/20/1.0f since v0.10.7 U4, Batch 2 grid 260913_0002).
            // Upper-edge temperature saturates to 2.0 (report spec); 0 stays
            // meaningful (engine greedy branch, engine.cpp L1004).
            try { float t = std::stof(v);
                  // (t > 2.0f ? 2.0f : t) saturation instead of std::min:
                  // <windows.h> above is included without NOMINMAX, so the
                  // min macro would corrupt the std::min qualified call.
                  temperature = (std::isfinite(t) && t >= 0.0f) ? (t > 2.0f ? 2.0f : t) : 0.0f; } catch (...) {}
        } else if (k == "top_p") {
            try { float p = std::stof(v);
                  top_p = (std::isfinite(p) && p > 0.0f && p <= 1.0f) ? p : 0.6f; } catch (...) {}
        } else if (k == "top_k") {
            try { int k_ = std::stoi(v);
                  top_k = (k_ >= 0 && k_ <= 1000) ? k_ : 20; } catch (...) {}
        } else if (k == "repetition_penalty") {
            try { float r = std::stof(v);
                  repetition_penalty = (std::isfinite(r) && r >= 1.0f && r <= 2.0f) ? r : 1.0f; } catch (...) {}
        } else if (k == "tooltip_font_scale") {
            // 261229 W5: shared reading-text zoom. Fail-soft like the sampling
            // floats above: unparseable / non-finite ("nan"/"inf" parse through
            // std::stof) keeps the 1.0 default; a FINITE value is stored RAW.
            // The clamp lives on READ (src/ui/text_zoom.hpp's TextZoomScale()),
            // so a hand-edited out-of-range value clamps when used instead of
            // being rewritten here.
            try { float z = std::stof(v);
                  if (std::isfinite(z)) tooltip_font_scale = z; } catch (...) {}
        }
    }
    // Phase 3 migration (plan §2.1): no new-schema keys => this is a pre-Phase-3
    // config.json. RESET the four context fields to the system defaults instead
    // of copying the legacy shared pair (REQ-020 alignment: copying e.g. a
    // legacy "Korean" into type_target_language would violate REQ-016's English
    // default). The legacy source_language/target_language keys stay parsed
    // (deprecated schema members, Batch 2 removes the last runtime reads).
    // The next SaveToFile persists the new keys, so from then on the values are
    // sticky (REQ-008/009). ResolveDragDefaultTarget() locks nothing - mutex_ is
    // non-recursive but the call is safe (pure read-only locale query).
    if (!has_new_schema) {
        drag_source_language = "Auto Detect";              // REQ-006
        drag_target_language = ResolveDragDefaultTarget(); // REQ-007 (OS lang)
        drag_target_pinned = false;                         // F2: never-touched default
        type_source_language = "Auto Detect";              // REQ-015
        type_target_language = "English";                  // REQ-016
    }
    if (has_user_languages_key) {
        // 261116_0003 P9a fix PR9-09: STRICT digit-only version parse; an
        // ABSENT key is version 1. Anything else, an unparseable text
        // ("abc", "2junk") or a parsed version newer than this build, is never
        // guessed at: the block is preserved verbatim (forward compat,
        // kUserLanguagesSchemaVersion) so a downgrade cannot half-read it.
        int declared_version = kUserLanguagesSchemaVersion;
        bool version_is_current = true;
        bool version_digits_only = false;
        std::string version_text;
        if (has_user_languages_version_key) {
            version_text = std::string(TrimAsciiSpaceView(raw_user_languages_version));
            version_digits_only = !version_text.empty() &&
                std::all_of(version_text.begin(), version_text.end(),
                            [](char c) { return c >= '0' && c <= '9'; });
            if (version_digits_only) {
                try {
                    declared_version = std::stoi(version_text);
                } catch (...) {
                    // A digit run outside int range: the raw text is the only
                    // faithful form, so it takes the verbatim round trip too.
                    version_digits_only = false;
                    declared_version = kUserLanguagesSchemaVersion + 1;
                }
            }
            version_is_current =
                version_digits_only && declared_version <= kUserLanguagesSchemaVersion;
        }
        // The block is authoritative when PRESENT (it replaces the in-memory
        // registry, so a save-after-load round trip is lossless); when the key
        // is ABSENT the field keeps its current value, exactly like every other
        // key in this reader.
        if (!version_is_current) {
            // 261116_0003 P9a fix PR9-04: the carrier preserves ONLY a
            // bracket-balanced ARRAY span, re-emitted byte-identically (the
            // raw capture was never decoded, so a string value keeps its
            // quotes and escapes and can never be re-emitted unquoted to
            // fabricate sibling config keys). A non-array value FAILS CLOSED:
            // no carrier, the registry reads empty and the next save writes a
            // clean current-version block.
            // 261116_0003 P9a fix2 PR10-04: eligibility scans to the matching
            // ']' instead of testing the first/last byte, and the stored span
            // is that balanced group alone (a trailing "// next-version note"
            // is trivia, not part of the array value).
            const std::string_view trimmed_block = TrimAsciiSpaceView(raw_user_languages);
            std::string carrier_block;
            if (IsSingleJsonArraySpan(trimmed_block, carrier_block)) {
                user_languages_forward_compat_json_ = std::move(carrier_block);
                if (version_digits_only) {
                    user_languages_forward_compat_version_ = declared_version;
                    user_languages_forward_compat_version_raw_.clear();
                    user_languages_forward_compat_version_text_ = false;
                } else {
                    user_languages_forward_compat_version_ = 0;
                    user_languages_forward_compat_version_raw_ = version_text;
                    // 261116_0003 P9a fix2 PR10-02: text-typed version,
                    // including the EMPTY text an empty/whitespace-only
                    // `user_languages_version` yields. The save emits it
                    // quoted, so the next load preserves the block again
                    // instead of reading the old 0 sentinel as "current".
                    user_languages_forward_compat_version_text_ = true;
                }
            } else {
                user_languages_forward_compat_json_.clear();
                user_languages_forward_compat_version_ = 0;
                user_languages_forward_compat_version_raw_.clear();
                user_languages_forward_compat_version_text_ = false;
            }
            user_languages.clear();
        } else {
            user_languages_forward_compat_json_.clear();
            user_languages_forward_compat_version_ = 0;
            user_languages_forward_compat_version_raw_.clear();
            user_languages_forward_compat_version_text_ = false;
            std::vector<UserLanguage> parsed;
            ParseUserLanguagesBlock(raw_user_languages, parsed);
            user_languages = std::move(parsed);
        }
    }
    // 261116_0003 P9c-1a: mirror the declaration into the engine-view filter.
    // A PRESENT key replaces the set (the block is authoritative, the same rule
    // the user_languages block follows); an ABSENT key keeps the member's
    // current value, exactly like every other key in this reader. The publish
    // therefore runs on BOTH branches: the snapshot must always mirror the
    // member the menus are documented to render (a stale snapshot would filter
    // the OpenAI views with a set this document never named). The publish
    // sanitizes, so the stored member and the filtered views hold the same
    // canonical set; an unknown code is dropped and the load still succeeds.
    if (has_openai_declared_languages_key) {
        openai_declared_languages = PublishOpenAiDeclaredLanguages(
            ParseOpenAiDeclaredLanguagesArray(raw_openai_declared_languages));
    } else {
        PublishOpenAiDeclaredLanguages(openai_declared_languages);
    }
    // 261226_0001 F8: the model-id history. PRESENT is authoritative (an empty
    // array clears it); ABSENT keeps the member (the default is empty on a
    // fresh load). The SAME normalization the locked verb applies runs here, so
    // the stored value survives the round trip unchanged.
    if (has_openai_model_history_key) {
        openai_model_history =
            NormalizeOpenAiModelHistory(ParseOpenAiDeclaredLanguagesArray(raw_openai_model_history));
    }
    // 261203_0001 SP-1: a PRESENT common pair (either key) is authoritative —
    // it replaces the scope, the same top-level convention every other key
    // follows; an ABSENT pair keeps the member untouched. The normalization
    // runs through the SAME MakeSystemPromptScopeState choke the block
    // surfaces use, so every surface derives the four states identically.
    if (has_common_system_prompt_text_key || has_common_system_prompt_override_key) {
        common_system_prompt =
            MakeSystemPromptScopeState(raw_common_system_prompt_override,
                                       raw_common_system_prompt_text,
                                       has_common_system_prompt_override_key,
                                       has_common_system_prompt_text_key);
    }
    if (has_system_prompt_presets_key) {
        // 261205_0002 S2: PRESENT is authoritative, including [] and malformed
        // values. Never rewrite damaged input until an explicit repair lands.
        // Fix round 2 (R2-03): the load path is a documented flag writer too,
        // so a true->false container-flag transition is DIAG_F-logged here as
        // well (shape only — never user content).
        const bool presets_invalid_was = system_prompt_presets_invalid;
        system_prompt_presets_set = true;
        ParseSystemPromptPresetsBlock(raw_system_prompt_presets,
                                      system_prompt_presets,
                                      system_prompt_presets_invalid);
        if (presets_invalid_was && !system_prompt_presets_invalid) {
            DIAG_F("CFG/SPreset/007: preset-bank invalid flag true->false "
                   "verb=FromJsonString slot=-1\n");
        }
    }
    // 261122_0001 B-U1 (design-pick §2 "마이그레이션"): a PRESENT key is
    // authoritative — it replaces the in-memory library, exactly like the
    // user_languages block. An ABSENT key never erases: when the "openai"
    // block is non-empty (any of the four identity/key fields set — consent
    // alone is not "configured"), ONE profile is synthesized from it with a
    // name derived through the pure helpers under the FIXED migration
    // template, so the same input file always yields the same library. The
    // "openai" block itself is copied BYTE-IDENTICALLY (never moved, never
    // rewritten); when it is empty the member keeps its current value, the
    // reader-wide absent-key convention.
    // 261122_0001 fix-A1 (R1-03): the synthesized profile inherits the
    // field caps and the fail-closed digest check for free — `openai` above
    // was parsed through the shared capped ApplyOpenAiConfigPair choke point,
    // so its four identity/key fields are already capped/shape-checked when
    // they are copied here.
    if (has_openai_profiles_key) {
        std::vector<OpenAiProfile> parsed_profiles;
        ParseOpenAiProfilesBlock(raw_openai_profiles, parsed_profiles);
        openai_profiles = std::move(parsed_profiles);
        // 261122_0001 fix-A1 (R1-12): a PRESENT key marks the fold touched, so
        // a re-save keeps emitting [] and the migration below cannot re-run on
        // the round trip ("deleted all profiles" survives reload + save).
        openai_profiles_set = true;
    } else if (!openai.base_url.empty() || !openai.model.empty() ||
               !openai.api_key_dpapi.empty() || !openai.api_key_sha256.empty()) {
        OpenAiProfile synthesized;
        synthesized.name = MakeOpenAiProfileName(
            OpenAiHostAbbrev(openai.base_url), openai.model,
            kOpenAiMigrationNameTemplate);
        synthesized.cfg = openai;
        // 261128_0001: the synthesized mirror inherits the active block's
        // temperature pair too, so a legacy config's opt-in survives the
        // one-shot migration exactly like its endpoint identity does.
        synthesized.send_temperature = openai_send_temperature;
        synthesized.temperature = openai_temperature;
        // 261203_0001 SP-1: the synthesized mirror inherits the active
        // block's system-prompt scope too (the send_temperature precedent),
        // so a legacy config's openai-global prompt survives the one-shot
        // migration exactly like its endpoint identity does.
        synthesized.prompt = openai_prompt;
        openai_profiles.clear();
        openai_profiles.push_back(std::move(synthesized));
    }
    // 261226_0001 Wave 2 Unit E (decisions.md 2026-12-26, locked decision):
    // absent-key seeding. A config.json with no "explain_on_drag" key takes the
    // value of drag_to_translate AS LOADED in this same parse, so a user who
    // turned the drag bar off is never resurrected into a bar by the upgrade
    // (and a downgrade that dropped the key re-seeds identically on the next
    // upgrade). LoadFromFile persists the seeded value immediately.
    if (!has_explain_on_drag_key) {
        explain_on_drag = drag_to_translate;
        explain_on_drag_seeded_ = true;
    } else {
        explain_on_drag_seeded_ = false;
    }
    // 261226_0001 Wave 4a Unit G (T4a telemetry consent state machine,
    // blueprint §4.2 + decisions.md 2026-12-26 D1); remediation P1-1/P3-11:
    // normalize the consent token and enforce the schema/policy/hash reset.
    // A config whose consent record does not match the CURRENT schema
    // version + policy version + schema hash never inherits that consent:
    // reset to "unset", clear the record, the send dates and the prompt
    // latch, and mark the reset for an immediate persist (LoadFromFile saves
    // it, the explain_on_drag_seeded_ pattern) so the re-prompt is one-time.
    // A MISSING telemetry_schema_version counts as a mismatch (re-prompt).
    // A file with no telemetry state at all keeps the safe defaults and
    // never triggers a write.
    if (telemetry_consent != "granted" && telemetry_consent != "declined") {
        telemetry_consent = "unset";
    }
    {
        const bool has_any_state =
            has_telemetry_schema_version_key || telemetry_consent != "unset" ||
            telemetry_prompt_shown || !telemetry_consent_at_utc.empty() ||
            !telemetry_policy_version.empty() || !telemetry_schema_hash.empty() ||
            !telemetry_last_sent_utc_date.empty() ||
            !telemetry_last_attempt_utc_date.empty();
        if (!has_any_state) {
            telemetry_schema_version = kConfigTelemetrySchemaVersion;
            telemetry_schema_reset_seeded_ = false;
        } else {
            const bool version_ok =
                has_telemetry_schema_version_key &&
                raw_telemetry_schema_version == kConfigTelemetrySchemaVersion;
            const bool record_ok =
                telemetry_policy_version == kConfigTelemetryPolicyVersion &&
                telemetry_schema_hash == kConfigTelemetrySchemaHash;
            const bool consent_unset =
                telemetry_consent.empty() || telemetry_consent == "unset";
            const bool mismatch = !version_ok || (!consent_unset && !record_ok);
            if (mismatch) {
                telemetry_consent = "unset";
                telemetry_consent_at_utc.clear();
                telemetry_policy_version.clear();
                telemetry_schema_hash.clear();
                telemetry_schema_version = kConfigTelemetrySchemaVersion;
                telemetry_last_sent_utc_date.clear();
                telemetry_last_attempt_utc_date.clear();
                telemetry_prompt_shown = false;
                telemetry_schema_reset_seeded_ = true;
            } else {
                telemetry_schema_version = raw_telemetry_schema_version;
                telemetry_schema_reset_seeded_ = false;
            }
        }
    }
    if (!telemetry_last_sent_utc_date.empty() &&
        !telemetry::IsValidTelemetryUtcDate(telemetry_last_sent_utc_date)) {
        telemetry_last_sent_utc_date.clear();
    }
    if (!telemetry_last_attempt_utc_date.empty() &&
        !telemetry::IsValidTelemetryUtcDate(telemetry_last_attempt_utc_date)) {
        telemetry_last_attempt_utc_date.clear();
    }
    // 261231_P2 FIX-050: store this document's unknown top-level and nested
    // block keys RAW in the in-object carrier (the member is free while
    // the newer-schema user_languages carrier is not armed).
    if (user_languages_forward_compat_json_.empty()) {
        user_languages_forward_compat_version_raw_ =
            EncodeUnknownKeyCarrier(CaptureUnknownKeyCarrier(json));
    }
    return true;
}

} // namespace emebalachat
