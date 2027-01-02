#pragma once

// ---------------------------------------------------------------------------
// REQ-UC (session 260930_0004, update-checker track): the app-side manual
// update checker v1. A MANUAL "Check for updates" button lives in the About
// window (src/ui/about_window.cpp renders the six-state update zone per the
// design spec docs/260930_0004_session_update-checker/design/spec.md); this
// module is the brain + hands behind it:
//
//   updatelogic::  PURE seams, headless-unit-testable, NO network/file I/O:
//                  version parse/compare, minimal fail-closed JSON field
//                  extraction for the GitHub /releases/latest payload, the
//                  release-notes "SHA256:" hash-line parser, the download
//                  target path builder, MB size formatting, https URL split.
//   (root)         Thin WinHTTP/CNG I/O on worker threads (blocking calls,
//                  never on the GUI thread): CheckForUpdate, DownloadUpdate
//                  (progress callback + cancel + partial-file cleanup),
//                  ComputeFileSha256Hex (BCrypt, streaming), LaunchInstaller.
//
// Privacy/failure contract (design spec + session intent): failures are QUIET
// — the UI shows a single inline line, never a modal. Network errors and the
// GitHub 403 rate-limit map to dedicated quiet states; a missing/malformed
// release-notes hash line is a verification FAILURE (fail-closed), never a
// silent pass. Only https URLs are ever fetched (the redirect followers
// refuse other schemes AND any host outside the release-infra allowlist).
// Diagnostics are shape-only (DIAG_F, no content; network-derived strings are
// control-char sanitized before logging).
//
// Integrity threat model (D6, security review 260930_0004 Finding 4): the
// SHA-256 gate defends the publisher->user TRANSIT. The expected hash rides
// the same releases/latest response as the asset URL, so publisher-side
// compromise of the GitHub release defeats the scheme by design (an embedded
// per-version hash is infeasible: v0.12.0's digest cannot be known when
// v0.10.2 ships; Authenticode/WinVerifyTrust is the documented future
// upgrade). Convention: the FIRST "SHA256:" line binds to the FIRST ".exe"
// asset — per-file checksum lists must keep the installer line first, else
// verification fails closed (availability, never integrity).
//
// 261231_P2 (FIX-032) pin map: VerifyReleaseAgainstPinnedMap (below, pure)
// checks the digest advertised by the release notes against a compiled-in
// tag -> digest table (kPinnedReleaseDigests). The table is EMPTY today, so
// the check passes through and the behavior is unchanged; once a release has
// shipped through a signed pipeline the table can pin its digest, and a
// release body that contradicts a pin (or omits its hash line) is withheld
// fail-closed in CheckForUpdate. A tag the table does not know (a release
// newer than this binary) has no pin and keeps the transit-only scheme.
// Authenticode / WinVerifyTrust on the downloaded installer remains the
// future upgrade that removes the same-payload dependency entirely; it is
// NOT wired here (no certificate exists yet).
//
// BUILD NOTE (CMake boundary): the version-stamp stream owns CMakeLists.txt
// for this session, so this module is deliberately HEADER-ONLY (every
// function `inline`). about_window.cpp and run_tests.exe include it directly
// and link with zero CMake changes; update_checker.cpp is a pure
// include-the-header TU that the orchestrator can add to the Emebalachat_core
// source list later without touching any call site.
// ---------------------------------------------------------------------------

#include <array>
#include <atomic>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <cwchar>
#include <filesystem>
#include <functional>
#include <limits>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <windows.h>
#include <bcrypt.h>
#include <winhttp.h>

#include "diag_logger.hpp"
#include "unicode_utils.hpp" // AppendJsonUnicodeEscape (\u escape decode), ToUtf16/ToUtf8
#include "version.hpp"       // kAppVersionA (single source of truth)

namespace emebalachat {

// REQ-UC: GitHub REST endpoint for the latest (non-prerelease) release. The
// repo slug is factual brand data (never translated).
inline constexpr wchar_t kUpdateApiHost[] = L"api.github.com";
inline constexpr char    kUpdateApiPath[] = "/repos/teamsunplaza/Emebalachat/releases/latest";

// REQ-UC: truthful product UA (GitHub REQUIRES a User-Agent header; 403
// otherwise — google_translate.hpp carries the same product-UA pattern for
// its public endpoint). Built at runtime from kAppVersionW so version bumps
// cannot drift the UA string.
inline std::wstring UpdateCheckerUserAgent() {
    return L"Emebalachat/" + std::wstring(kAppVersionW) +
           L" (+https://github.com/teamsunplaza/Emebalachat)";
}

// ===========================================================================
// Pure logic (headless-testable; no I/O, no COM, no network)
// ===========================================================================
namespace updatelogic {

// REQ-UC: numeric version triplet. Pre-release/build suffixes are stripped at
// parse time (the /latest endpoint already excludes prereleases, and the
// session spec mandates ignoring them in comparisons anyway).
struct VersionTriplet {
    int major = 0;
    int minor = 0;
    int patch = 0;
};

// REQ-UC: parse "v0.10.2" / "0.10.2" / "1.2" / "v2" (1..3 dot-separated
// numeric components, optional leading 'v'/'V', optional -pre/+build suffix).
// Anything else (empty, non-numeric, 4+ components, signs) is MALFORMED ->
// nullopt (fail-closed: a malformed remote tag can never read as "newer").
inline std::optional<VersionTriplet> ParseVersion(std::string_view text) {
    std::string t(text);
    const size_t cut = t.find_first_of("-+");
    if (cut != std::string::npos) t.resize(cut); // strip prerelease/build
    if (!t.empty() && (t.front() == 'v' || t.front() == 'V')) t.erase(t.begin());
    if (t.empty()) return std::nullopt;

    VersionTriplet v;
    int component = 0;
    size_t pos = 0;
    while (pos <= t.size()) {
        const size_t dot = t.find('.', pos);
        const std::string part =
            t.substr(pos, dot == std::string::npos ? std::string::npos : dot - pos);
        if (part.empty() || part.size() > 9) return std::nullopt;
        int value = 0;
        for (const char c : part) {
            if (c < '0' || c > '9') return std::nullopt;
            value = value * 10 + (c - '0');
        }
        if (component == 0) v.major = value;
        else if (component == 1) v.minor = value;
        else if (component == 2) v.patch = value;
        else return std::nullopt; // 4+ components
        ++component;
        if (dot == std::string::npos) break;
        pos = dot + 1;
    }
    if (component == 0) return std::nullopt;
    return v;
}

// REQ-UC: three-way numeric triplet compare: <0 a<b, 0 equal, >0 a>b.
inline int CompareVersions(const VersionTriplet& a, const VersionTriplet& b) {
    if (a.major != b.major) return a.major < b.major ? -1 : 1;
    if (a.minor != b.minor) return a.minor < b.minor ? -1 : 1;
    if (a.patch != b.patch) return a.patch < b.patch ? -1 : 1;
    return 0;
}

struct ReleaseAsset {
    std::string name;
    std::string download_url;
    std::uint64_t size = 0; // bytes (GitHub "size" field; 0 when absent)
};

struct ReleaseInfo {
    std::string tag;      // "tag_name", e.g. "v0.11.0"
    std::string html_url; // release page (diagnostics only)
    std::string body;     // release notes (carries the SHA256: hash line)
    std::vector<ReleaseAsset> assets;
};

// ---- tiny fail-closed JSON field scanner ---------------------------------
// Hand-rolled for exactly the fields the flow consumes. Malformed input at
// any decision point fails the WHOLE parse (nullopt), never yields a
// half-known release.

inline void JsonSkipWs(std::string_view s, size_t& p) {
    while (p < s.size() && (s[p] == ' ' || s[p] == '\t' || s[p] == '\r' || s[p] == '\n')) ++p;
}

// Parse a JSON string starting at the opening quote (s[p] == '"').
inline bool JsonParseStringAt(std::string_view s, size_t& p, std::string& out) {
    if (p >= s.size() || s[p] != '"') return false;
    ++p;
    out.clear();
    while (p < s.size()) {
        const char c = s[p++];
        if (c == '"') return true;
        if (c == '\\') {
            if (p >= s.size()) return false;
            const char esc = s[p++];
            switch (esc) {
                case '"': out += '"'; break;
                case '\\': out += '\\'; break;
                case '/': out += '/'; break;
                case 'b': out += '\b'; break;
                case 'f': out += '\f'; break;
                case 'n': out += '\n'; break;
                case 'r': out += '\r'; break;
                case 't': out += '\t'; break;
                case 'u':
                    if (!AppendJsonUnicodeEscape(out, s, p)) return false; // lone surrogates -> U+FFFD
                    break;
                default: return false; // unknown escape: fail-closed
            }
        } else {
            out += c;
        }
    }
    return false; // unterminated
}

// Parse-at-position convenience for const positions (JsonFindObjectValue
// results): the caller's position is not advanced.
inline bool JsonParseStringValue(std::string_view s, size_t pos, std::string& out) {
    return JsonParseStringAt(s, pos, out);
}

// REQ-UC SEC (security review 260930_0004, Finding 3 / CWE-674): the JSON
// walker recurses per nesting level; the response body may come from a
// compromised endpoint, so nesting is hard-capped. Past the cap the input is
// treated as malformed (fail-closed) and the parse rejects the release.
inline constexpr unsigned kMaxJsonNestingDepth = 64;

// Skip one JSON value of any kind starting at p (primitive, string, array, or
// nested object — depth-walked, depth-capped). Returns false on malformed
// input or when `depth` exceeds kMaxJsonNestingDepth.
inline bool JsonSkipValue(std::string_view s, size_t& p, unsigned depth = 0) {
    if (depth > kMaxJsonNestingDepth) return false;
    JsonSkipWs(s, p);
    if (p >= s.size()) return false;
    const char c = s[p];
    if (c == '"') {
        std::string dummy;
        return JsonParseStringAt(s, p, dummy);
    }
    if (c == '{') {
        ++p;
        JsonSkipWs(s, p);
        if (p < s.size() && s[p] == '}') { ++p; return true; }
        while (p < s.size()) {
            std::string key;
            if (!JsonParseStringAt(s, p, key)) return false;
            JsonSkipWs(s, p);
            if (p >= s.size() || s[p] != ':') return false;
            ++p;
            if (!JsonSkipValue(s, p, depth + 1)) return false;
            JsonSkipWs(s, p);
            if (p < s.size() && s[p] == ',') { ++p; JsonSkipWs(s, p); continue; }
            if (p < s.size() && s[p] == '}') { ++p; return true; }
            return false;
        }
        return false;
    }
    if (c == '[') {
        ++p;
        JsonSkipWs(s, p);
        if (p < s.size() && s[p] == ']') { ++p; return true; }
        while (p < s.size()) {
            if (!JsonSkipValue(s, p, depth + 1)) return false;
            JsonSkipWs(s, p);
            if (p < s.size() && s[p] == ',') { ++p; continue; }
            if (p < s.size() && s[p] == ']') { ++p; return true; }
            return false;
        }
        return false;
    }
    // primitive: number/true/false/null — consume until , } ] or whitespace
    while (p < s.size() && s[p] != ',' && s[p] != '}' && s[p] != ']' &&
           s[p] != ' ' && s[p] != '\t' && s[p] != '\r' && s[p] != '\n') {
        ++p;
    }
    return true;
}

// Find the value position of `key` inside the object whose '{' sits at
// `obj_start`. Only the object's OWN keys are considered (nested objects are
// skipped whole via JsonSkipValue, depth-capped). Returns the value position,
// or nullopt when the key is absent / the object is malformed.
inline std::optional<size_t> JsonFindObjectValue(std::string_view s, size_t obj_start,
                                                 std::string_view key,
                                                 unsigned depth = 0) {
    size_t p = obj_start;
    JsonSkipWs(s, p);
    if (p >= s.size() || s[p] != '{') return std::nullopt;
    ++p;
    JsonSkipWs(s, p);
    if (p < s.size() && s[p] == '}') return std::nullopt;
    while (p < s.size()) {
        std::string k;
        if (!JsonParseStringAt(s, p, k)) return std::nullopt;
        JsonSkipWs(s, p);
        if (p >= s.size() || s[p] != ':') return std::nullopt;
        ++p;
        JsonSkipWs(s, p);
        if (k == key) return p;
        if (!JsonSkipValue(s, p, depth + 1)) return std::nullopt;
        JsonSkipWs(s, p);
        if (p < s.size() && s[p] == ',') { ++p; JsonSkipWs(s, p); continue; }
        if (p < s.size() && s[p] == '}') return std::nullopt;
        return std::nullopt;
    }
    return std::nullopt;
}

// Parse a non-negative integer at p (JSON number, digits only after ws).
inline bool JsonParseUint64At(std::string_view s, size_t p, std::uint64_t& out) {
    JsonSkipWs(s, p);
    std::uint64_t v = 0;
    bool any = false;
    while (p < s.size() && s[p] >= '0' && s[p] <= '9') {
        any = true;
        const unsigned digit = static_cast<unsigned>(s[p] - '0');
        if (v > (UINT64_MAX - digit) / 10) { out = UINT64_MAX; return true; } // clamp overflow
        v = v * 10 + digit;
        ++p;
    }
    if (!any) return false;
    out = v;
    return true;
}

// REQ-UC: parse the GitHub GET /repos/{owner}/{repo}/releases/latest payload
// into exactly what the flow needs. tag_name is REQUIRED (absent/malformed ->
// nullopt, fail-closed). assets[] entries keep browser_download_url + name +
// size; an entry without a URL cannot be picked and is skipped.
inline std::optional<ReleaseInfo> ParseLatestRelease(std::string_view json) {
    size_t root = 0;
    JsonSkipWs(json, root);
    if (root >= json.size() || json[root] != '{') return std::nullopt;

    // Whole-document well-formedness gate (fail-closed): an unterminated
    // string or a broken nested structure ANYWHERE in the payload rejects the
    // release, even when the four fields we read parsed cleanly first.
    {
        size_t validate = root;
        if (!JsonSkipValue(json, validate)) return std::nullopt;
    }

    ReleaseInfo info;
    if (const auto p = JsonFindObjectValue(json, root, "tag_name")) {
        if (!JsonParseStringValue(json, *p, info.tag) || info.tag.empty()) return std::nullopt;
    } else {
        return std::nullopt; // no tag -> no release
    }
    if (const auto p = JsonFindObjectValue(json, root, "html_url")) {
        JsonParseStringValue(json, *p, info.html_url); // best-effort (diagnostics)
    }
    if (const auto p = JsonFindObjectValue(json, root, "body")) {
        JsonParseStringValue(json, *p, info.body); // best-effort
    }
    if (const auto p = JsonFindObjectValue(json, root, "assets")) {
        size_t a = *p;
        JsonSkipWs(json, a);
        if (a < json.size() && json[a] == '[') {
            ++a;
            JsonSkipWs(json, a);
            if (a < json.size() && json[a] == ']') {
                ++a; // empty assets array
            } else {
                while (a < json.size()) {
                    JsonSkipWs(json, a);
                    if (a < json.size() && json[a] == ']') { ++a; break; }
                    if (json[a] != '{') break;
                    const size_t obj = a; // depth 1 (an element of the root array)
                    ReleaseAsset asset;
                    if (const auto up = JsonFindObjectValue(json, obj, "browser_download_url", 1)) {
                        JsonParseStringValue(json, *up, asset.download_url);
                    }
                    if (!asset.download_url.empty()) {
                        if (const auto np = JsonFindObjectValue(json, obj, "name", 1)) {
                            JsonParseStringValue(json, *np, asset.name);
                        }
                        if (const auto sp = JsonFindObjectValue(json, obj, "size", 1)) {
                            JsonParseUint64At(json, *sp, asset.size);
                        }
                        info.assets.push_back(std::move(asset));
                    }
                    if (!JsonSkipValue(json, a)) break; // consume this object (a sits at '{')
                    JsonSkipWs(json, a);
                    if (a < json.size() && json[a] == ',') { ++a; continue; }
                    if (a < json.size() && json[a] == ']') { ++a; break; }
                    break;
                }
            }
        }
    }
    return info;
}

// REQ-UC: find the verification hash line in the release notes: a line whose
// first non-blank content is "SHA256:" followed by exactly 64 hex chars (any
// case; trailing whitespace/CR tolerated). Returns the LOWERCASE digest, or
// nullopt when the line is ABSENT or MALFORMED — both are verification
// failures by design (fail-closed: no hash line, no install).
inline std::optional<std::string> ExtractSha256FromNotes(std::string_view body) {
    size_t pos = 0;
    while (pos <= body.size()) {
        const size_t eol = body.find('\n', pos);
        const std::string_view line = body.substr(
            pos, eol == std::string_view::npos ? std::string_view::npos : eol - pos);
        const size_t start = line.find_first_not_of(" \t");
        if (start != std::string_view::npos && line.substr(start, 7) == "SHA256:") {
            const std::string_view rest = line.substr(start + 7);
            const size_t hs = rest.find_first_not_of(" \t\r");
            if (hs == std::string_view::npos) return std::nullopt;
            const size_t he = rest.find_first_of(" \t\r", hs);
            const std::string_view token = rest.substr(
                hs, he == std::string_view::npos ? std::string_view::npos : he - hs);
            if (token.size() != 64) return std::nullopt;
            std::string out;
            out.reserve(64);
            for (const char c : token) {
                if (!std::isxdigit(static_cast<unsigned char>(c))) return std::nullopt;
                out += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            }
            return out;
        }
        if (eol == std::string_view::npos) break;
        pos = eol + 1;
    }
    return std::nullopt;
}

// ---- 261231_P2 (FIX-032): the compiled-in release digest pin map ----------
//
// The expected installer digest normally comes from the same releases/latest
// response that carries the asset URL (see the integrity threat model at the
// top of this header): a compromised release body can therefore pair a
// hostile installer with its own digest. VerifyReleaseAgainstPinnedMap is the
// temporary mitigation: a compiled-in tag -> digest table pins the digests of
// releases that were already published when this binary was built.
//
//   * table EMPTY (shipped today: no signing pipeline yet) -> Unpinned, the
//     caller keeps the transit-only scheme; zero behavior change.
//   * table non-empty, tag NOT pinned -> Unpinned: the release is newer than
//     the binary, so no pin can exist for it; the transit-only scheme holds.
//   * tag pinned -> the advertised digest must equal the pinned one; any
//     difference, a malformed pin, or a MISSING digest (empty string) is
//     Mismatch and the caller withholds the update fail-closed.
//
// Tag compare: ASCII case-insensitive, a leading 'v' on either side is
// ignored ("v0.10.14" == "0.10.14"). Digest compare: 64 hex chars, ASCII
// case-insensitive; anything else equals nothing. The first entry matching the
// tag wins (the generator emits one entry per tag). Pure + unit-pinned.
struct PinnedReleaseDigest {
    std::string_view tag;    // release tag_name, e.g. "v0.10.14"
    std::string_view sha256; // 64 hex chars of the installer digest (any case)
};

// The compiled-in pin table. EMPTY on purpose: every entry must name a real
// published release and its measured digest, so entries are added only after
// a release ships. Passing this empty table keeps CheckForUpdate unchanged.
inline constexpr std::array<PinnedReleaseDigest, 0> kPinnedReleaseDigests{};

enum class PinnedDigestVerdict {
    Unpinned, // no pin exists for this release (empty table or unknown tag)
    Match,    // the tag is pinned and the advertised digest equals the pin
    Mismatch  // the tag is pinned and the advertised digest differs / is absent
};

inline std::string NormalizePinnedTag(std::string_view tag) {
    std::string out;
    out.reserve(tag.size());
    for (const char c : tag) {
        out += (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c;
    }
    if (!out.empty() && out.front() == 'v') out.erase(out.begin());
    return out;
}

inline std::string NormalizePinnedDigest(std::string_view digest) {
    std::string out;
    out.reserve(digest.size());
    for (const char c : digest) {
        out += (c >= 'A' && c <= 'F') ? static_cast<char>(c - 'A' + 'a') : c;
    }
    return out;
}

inline bool IsLowerHexSha256(std::string_view digest) {
    if (digest.size() != 64) return false;
    for (const char c : digest) {
        if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) return false;
    }
    return true;
}

inline PinnedDigestVerdict VerifyReleaseAgainstPinnedMap(
    std::string_view tag, std::string_view digest,
    std::span<const PinnedReleaseDigest> table) {
    if (table.empty()) return PinnedDigestVerdict::Unpinned;
    const std::string want_tag = NormalizePinnedTag(tag);
    if (want_tag.empty()) return PinnedDigestVerdict::Unpinned;
    for (const PinnedReleaseDigest& entry : table) {
        if (NormalizePinnedTag(entry.tag) != want_tag) continue;
        const std::string pinned = NormalizePinnedDigest(entry.sha256);
        if (!IsLowerHexSha256(pinned)) return PinnedDigestVerdict::Mismatch; // malformed pin
        return NormalizePinnedDigest(digest) == pinned ? PinnedDigestVerdict::Match
                                                       : PinnedDigestVerdict::Mismatch;
    }
    return PinnedDigestVerdict::Unpinned; // tag newer than the table
}

// REQ-UC: the legacy download target %TEMP%\Emebalachat_Update_<ver>.exe. The
// tag is sanitized to [A-Za-z0-9._-] (leading 'v' kept; path separators and
// every other character dropped), so the built path can never escape the temp
// dir no matter what a hostile release tag says. Falls back to "update" when
// nothing safe remains.
// 270101 W1R-SEC10: the installer no longer stages here — AboutWindow uses
// BuildUpdateInstallerPath (per-user updates dir + random leaf suffix,
// CREATE_NEW). This builder stays as the pure legacy seam its pins cover.
inline std::wstring BuildDownloadTargetPath(std::wstring_view temp_dir, std::string_view version_tag) {
    std::wstring ver;
    if (!version_tag.empty() && (version_tag.front() == 'v' || version_tag.front() == 'V')) {
        version_tag.remove_prefix(1);
    }
    for (const char c : version_tag) {
        const unsigned char uc = static_cast<unsigned char>(c);
        if (std::isalnum(uc) || c == '.' || c == '_' || c == '-') {
            ver += static_cast<wchar_t>(uc);
        }
    }
    if (ver.empty()) ver = L"update";
    std::wstring out(temp_dir);
    if (!out.empty() && out.back() != L'\\') out += L'\\';
    out += L"Emebalachat_Update_";
    out += ver;
    out += L".exe";
    return out;
}

// 270101 W1R-SEC10: the random leaf suffix is exactly 16 lowercase hex chars
// (64 bits from the system CSPRNG). Anything else fails closed: no predictable
// leaf is ever produced silently.
inline bool IsLowerHex16(std::string_view s) {
    if (s.size() != 16) return false;
    for (const char c : s) {
        if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) return false;
    }
    return true;
}

// 270101 W1R-SEC10 (CWE-377 / CWE-367): the update installer leaf under the
// per-user updates directory:
//   <staging_dir>\Emebalachat_Update_<sanitized tag>_<16 hex nonce>.exe
// The random suffix makes the name unpredictable, so a pre-planted file at a
// fixed %TEMP% name can neither hijack nor block the download. Tag
// sanitization matches BuildDownloadTargetPath. Empty on an empty directory or
// a malformed nonce (fail closed).
inline std::wstring BuildUpdateInstallerPath(std::wstring_view staging_dir,
                                             std::string_view version_tag,
                                             std::string_view nonce_hex) {
    if (staging_dir.empty() || !IsLowerHex16(nonce_hex)) return std::wstring();
    std::string_view tag = version_tag;
    if (!tag.empty() && (tag.front() == 'v' || tag.front() == 'V')) tag.remove_prefix(1);
    std::wstring ver;
    for (const char c : tag) {
        const unsigned char uc = static_cast<unsigned char>(c);
        if (std::isalnum(uc) || c == '.' || c == '_' || c == '-') {
            ver += static_cast<wchar_t>(uc);
        }
    }
    if (ver.empty()) ver = L"update";
    std::wstring out(staging_dir);
    if (out.back() != L'\\' && out.back() != L'/') out += L'\\';
    out += L"Emebalachat_Update_";
    out += ver;
    out += L"_";
    for (const char c : nonce_hex) out += static_cast<wchar_t>(c);
    out += L".exe";
    return out;
}

// 270101 W1R-SEC10: rotates the random suffix of a leaf built by
// BuildUpdateInstallerPath (the bounded CREATE_NEW collision retry). Returns an
// empty string when `path` does not carry the exact ..._<16 hex>.exe shape or
// the new nonce is malformed (fail closed: a foreign name is never rewritten).
inline std::wstring RotateUpdateInstallerNonce(std::wstring_view path,
                                               std::string_view nonce_hex) {
    if (!IsLowerHex16(nonce_hex)) return std::wstring();
    constexpr std::wstring_view kSuffix = L".exe";
    if (path.size() <= kSuffix.size() + 17) return std::wstring(); // "_" + 16 + ".exe"
    if (path.substr(path.size() - kSuffix.size()) != kSuffix) return std::wstring();
    const std::wstring_view stem = path.substr(0, path.size() - kSuffix.size());
    if (stem[stem.size() - 17] != L'_') return std::wstring();
    const std::wstring_view old_nonce = stem.substr(stem.size() - 16);
    for (const wchar_t c : old_nonce) {
        if (!((c >= L'0' && c <= L'9') || (c >= L'a' && c <= L'f'))) return std::wstring();
    }
    std::wstring out(stem.substr(0, stem.size() - 16));
    for (const char c : nonce_hex) out += static_cast<wchar_t>(c);
    out += L".exe";
    return out;
}

// 270101 W1R-R05: the bounded staging-dir sweep deletes ONLY plain files whose
// leaf name is one this module's builder can produce:
//   Emebalachat_Update_<sanitized tag>_<16 lowercase hex>.exe
// The exact own prefix is checked on the FILE NAME (never a path), the ".exe"
// suffix is required, and the trailing "_" + 16-hex nonce must parse — so a
// user file that merely shares the prefix ("Emebalachat_Update_notes.txt", the
// legacy nonce-less name, or an uppercase suffix) is never a sweep target.
inline bool IsOwnUpdateStagingLeafName(std::wstring_view name) {
    constexpr std::wstring_view kPrefix = L"Emebalachat_Update_";
    if (name.size() <= kPrefix.size() || name.substr(0, kPrefix.size()) != kPrefix) {
        return false;
    }
    return !RotateUpdateInstallerNonce(name, "0000000000000000").empty();
}

// 270101 W1R-SEC10: 64 bits from the system CSPRNG as 16 lowercase hex chars.
// Empty on failure: the caller refuses the download rather than falling back to
// a predictable name.
inline std::string GenerateUpdateLeafNonce() {
    unsigned char bytes[8] = {};
    if (::BCryptGenRandom(nullptr, bytes, static_cast<ULONG>(sizeof(bytes)),
                          BCRYPT_USE_SYSTEM_PREFERRED_RNG) != 0) {
        return std::string();
    }
    static constexpr char kHex[] = "0123456789abcdef";
    std::string out;
    out.reserve(16);
    for (const unsigned char b : bytes) {
        out += kHex[b >> 4];
        out += kHex[b & 0x0F];
    }
    return out;
}

// REQ-UC: human size for the consent dialog ("about 700 MB"). Nearest MiB,
// never below 1 MB for a non-empty payload.
inline std::wstring FormatSizeMb(std::uint64_t bytes) {
    std::uint64_t mb = (bytes + 512 * 1024) / (1024 * 1024);
    if (mb == 0 && bytes > 0) mb = 1;
    wchar_t buf[32] = {};
    std::swprintf(buf, 32, L"%llu MB", static_cast<unsigned long long>(mb));
    return buf;
}

// REQ-UC: progress meta line "336 / 700 MB" (floor MiB, tabular numerals).
inline std::wstring FormatProgressMb(std::uint64_t received, std::uint64_t total) {
    wchar_t buf[64] = {};
    std::swprintf(buf, 64, L"%llu / %llu MB",
                  static_cast<unsigned long long>(received / (1024 * 1024)),
                  static_cast<unsigned long long>(total / (1024 * 1024)));
    return buf;
}

// REQ-UC: split an https URL into host + path for WinHttpConnect/OpenRequest.
// Pure + fail-closed: only the https scheme is accepted (the initial request
// and the redirect follower share this gate); userinfo/port are rejected for
// v1 (GitHub serves on the default port; INTERNET_DEFAULT_HTTPS_PORT is used).
inline std::optional<std::pair<std::string, std::string>> SplitHttpsUrl(std::string_view url) {
    constexpr std::string_view kPrefix = "https://";
    if (url.substr(0, kPrefix.size()) != kPrefix) return std::nullopt;
    const std::string_view rest = url.substr(kPrefix.size());
    const size_t slash = rest.find('/');
    const std::string_view host = rest.substr(0, slash);
    if (host.empty() || host.find('@') != std::string_view::npos ||
        host.find(':') != std::string_view::npos) {
        return std::nullopt;
    }
    return std::make_pair(std::string(host),
                          slash == std::string_view::npos
                              ? std::string("/")
                              : std::string(rest.substr(slash)));
}

// REQ-UC SEC (security review 260930_0004, Finding 2): redirect-target host
// allowlist. The asset URL and every redirect Location come from the release
// payload (attacker-influenceable under endpoint compromise), so the fetch may
// only ever talk to the GitHub release infrastructure — anything else fails
// closed. Pure + unit-pinned.
inline constexpr std::string_view kGitHubUserContentSuffix = ".githubusercontent.com";
inline bool IsAllowedUpdateHost(std::string_view host) {
    if (host == "api.github.com" || host == "github.com") return true;
    // *.githubusercontent.com (objects/release-assets/...): requires at least
    // one label char before the dot, so the bare domain does not match.
    return host.size() > kGitHubUserContentSuffix.size() &&
           host.compare(host.size() - kGitHubUserContentSuffix.size(),
                        kGitHubUserContentSuffix.size(), kGitHubUserContentSuffix) == 0;
}

// REQ-UC SEC (security review 260930_0004, Finding 1 / CWE-400): the download
// size gate. `received`/`content_length` are the live byte counters (the
// header value may be absent/lying); `advertised_size` is the JSON asset size
// (0 = unknown). Absolute sanity bound first (the spec installer is ~700 MB;
// a runaway/chunked stream must never fill the disk), then a cross-check
// against the advertised size so a replaced/wrong file fails fast. All
// arithmetic is overflow-safe. Pure + unit-pinned.
inline constexpr std::uint64_t kMaxDownloadBytes = 2ull * 1024 * 1024 * 1024; // 2 GiB
inline constexpr std::uint64_t kDownloadAdvertisedSlack = 64ull * 1024 * 1024;

enum class DownloadCapStatus {
    WithinCap,
    OverAbsoluteCap,   // > 2 GiB hard bound
    OverAdvertisedCap  // > advertised*2 + 64 MiB (advertised known)
};

inline DownloadCapStatus CheckDownloadCapCapped(std::uint64_t received,
                                                std::uint64_t content_length,
                                                std::uint64_t advertised_size,
                                                std::uint64_t absolute_cap,
                                                std::uint64_t slack) {
    if (content_length > absolute_cap || received > absolute_cap) {
        return DownloadCapStatus::OverAbsoluteCap;
    }
    if (advertised_size > 0) {
        // bound = advertised*2 + slack, saturated at the absolute cap so a
        // garbage (e.g. clamped UINT64_MAX) advertised size cannot overflow.
        std::uint64_t bound = absolute_cap;
        if (advertised_size <= (absolute_cap - slack) / 2) {
            bound = advertised_size * 2 + slack;
        }
        if (content_length > bound || received > bound) {
            return DownloadCapStatus::OverAdvertisedCap;
        }
    }
    return DownloadCapStatus::WithinCap;
}

inline DownloadCapStatus CheckDownloadCap(std::uint64_t received,
                                          std::uint64_t content_length,
                                          std::uint64_t advertised_size) {
    return CheckDownloadCapCapped(received, content_length, advertised_size,
                                  kMaxDownloadBytes, kDownloadAdvertisedSlack);
}

// 261231_P2 (FIX-036): single-value decimal parse of a Content-Length header
// value with SATURATING overflow. The legacy loop multiplied the accumulator without
// a bound, so an absurd header wrapped modulo 2^64 and the progress
// denominator (and the pre-stream cap input) read a small wrong number. Non-
// digit characters are still ignored (WinHTTP returns the raw header value);
// once the accumulator would exceed UINT64_MAX it clamps there instead of
// wrapping, and CheckDownloadCapCapped already classifies that as over-cap
// (OverAbsoluteCap). Pure + unit-pinned.
inline std::uint64_t ParseContentLengthSaturating(std::wstring_view value) {
    constexpr std::uint64_t kMax = (std::numeric_limits<std::uint64_t>::max)();
    std::uint64_t total = 0;
    for (const wchar_t c : value) {
        if (c < L'0' || c > L'9') continue;
        const std::uint64_t digit = static_cast<std::uint64_t>(c - L'0');
        if (total > (kMax - digit) / 10) return kMax; // would overflow: clamp
        total = total * 10 + digit;
    }
    return total;
}

// REQ-MD (260930_0004): the parameterized twin — the on-demand model download
// (1.91 GB model) raises the absolute cap to 4 GiB while keeping the same
// advertised cross-check. Pure + unit-pinned.
inline constexpr std::uint64_t kModelMaxDownloadBytes = 4ull * 1024 * 1024 * 1024; // 4 GiB

// REQ-MD (260930_0004): per-fetch options for DownloadUpdate. The update path
// keeps its pinned defaults; the model path passes an HF allowlist + a larger
// cap WITHOUT changing any update-path behavior (existing pins hold).
enum class DownloadPhase {
    Downloading, // default (no callback)
    Verifying    // bytes complete; streaming the SHA-256 (the 1.9 GB model
                 // hash takes seconds — the model dialog shows this phase)
};

// ---- V10F (RISK-02 Option A twin / BUG-10 transport half, 261122_0002 P2-A) --
//
// The abort slot for a blocking DownloadUpdate, cloned from
// src/ui/gguf_model_manager_window.cpp's HfAddDialogState / HfClearSlot
// protocol (~L761-798, the REQ-052 fix for the same 60 s GUI freeze). The
// download publishes its live hConnect/hRequest handles here while they exist;
// the OWNER thread (the dialog's cancel click, which already sets the cancel
// flag) calls AbortCurrent() to close them. WinHttpCloseHandle from another
// thread is WinHTTP's documented abort for a pending operation, so a transfer
// blocked in WinHttpQueryDataAvailable / WinHttpReadData for the whole 30 s
// receive timeout returns in milliseconds and `join()` no longer freezes the
// GUI thread.
//
// Single-owner contract (the HfClearSlot rules, verbatim):
//   * a slot is cleared under the mutex BEFORE its close; whoever cleared it
//     owns the single close, so no handle is ever closed twice;
//   * the worker never uses a handle the abort path closed (every post-close
//     API call fails, and the loop then reports Cancelled);
//   * ClearAndClose returns FALSE when the abort path already took the handle,
//     so the worker's guard stays silent instead of double-closing;
//   * an aborted transfer reports UpdateDownloadStatus::Cancelled, never a
//     half-read Ok/Failed.
// One slot serves ONE concurrent transfer (the update dialog and the model
// dialog each own their own). Non-copyable, non-movable: the handle identities
// belong to one owner. Header-only inline members so every including TU shares
// the definition (no .cpp for this module).
class DownloadAbortSlot {
public:
    enum class Kind { Connect, Request };

    DownloadAbortSlot() = default;
    DownloadAbortSlot(const DownloadAbortSlot&) = delete;
    DownloadAbortSlot& operator=(const DownloadAbortSlot&) = delete;

    // Publishes a freshly created handle. FALSE when the kind's slot is already
    // occupied (an overlapping transfer) OR the slot was aborted (270101
    // W1R-F10: the abort latch refuses every later handle, so a hop opened
    // after an AbortCurrent() call can never run un-abortable): the caller then
    // owns its own close.
    bool Publish(Kind kind, HINTERNET h) {
        if (h == nullptr) return false;
        std::lock_guard<std::mutex> lk(mu_);
        if (aborted_) return false;
        HINTERNET& slot = (kind == Kind::Connect) ? connect_ : request_;
        if (slot != nullptr) return false;
        slot = h;
        return true;
    }

    // Single-owner close from the WORKER side: TRUE when this call owned (and
    // performed) the close, FALSE when the abort path already closed the handle
    // (or when it was never published, which the caller tells apart with its
    // own `published` flag).
    bool ClearAndClose(Kind kind, HINTERNET h) {
        if (h == nullptr) return false;
        {
            std::lock_guard<std::mutex> lk(mu_);
            HINTERNET& slot = (kind == Kind::Connect) ? connect_ : request_;
            if (slot != h) return false;
            slot = nullptr;
        }
        ::WinHttpCloseHandle(h);
        return true;
    }

    // The OWNER-side abort: latches the sticky aborted_ flag UNCONDITIONALLY —
    // 270101 W1R-F10: an abort landing between redirect hops (nothing
    // published) must still poison every later Publish() and be observed by
    // the worker's WasAborted() checks instead of being lost, which is the
    // one-shot cancel-watcher race across 302 hops — then takes both handles
    // under the mutex and closes them outside it. TRUE when a handle was
    // closed (a transfer was in flight); a call while idle latches the flag
    // and returns false.
    bool AbortCurrent() {
        HINTERNET request = nullptr;
        HINTERNET connect = nullptr;
        {
            std::lock_guard<std::mutex> lk(mu_);
            aborted_ = true;
            request = request_;
            connect = connect_;
            request_ = nullptr;
            connect_ = nullptr;
        }
        if (request != nullptr) ::WinHttpCloseHandle(request);
        if (connect != nullptr) ::WinHttpCloseHandle(connect);
        return request != nullptr || connect != nullptr;
    }

    // Sticky per transfer: set by AbortCurrent (UNCONDITIONALLY, even when
    // nothing is published — 270101 W1R-F10), reset by ResetAborted() at the
    // start of a transfer. Read by the worker's failure mapping and Publish().
    bool WasAborted() const {
        std::lock_guard<std::mutex> lk(mu_);
        return aborted_;
    }

    void ResetAborted() {
        std::lock_guard<std::mutex> lk(mu_);
        aborted_ = false;
    }

private:
    mutable std::mutex mu_;
    HINTERNET connect_ = nullptr;
    HINTERNET request_ = nullptr;
    bool aborted_ = false;
};

// M1R2-05 (261203_0001 fix round 2, qwen security F3): how the output leaf is
// reserved. `TruncateExisting` is the pre-fix behaviour (CREATE_ALWAYS) and
// stays the DEFAULT, so every existing caller keeps its bytes and contract.
// `ExclusiveCreate` is the fail-closed staging mode for a leaf whose name this
// run has not published before: CREATE_NEW refuses a name that already exists
// (a plant, a stale artifact, a sibling run) and the handle is opened with
// FILE_FLAG_OPEN_REPARSE_POINT so the caller can prove it did not open a link.
// Choosing the mode is the CALLER's decision because only the caller knows
// whether the name is unique to this run.
enum class DownloadCreateMode {
    TruncateExisting, // CREATE_ALWAYS: the update path's %TEMP% installer
    ExclusiveCreate,  // CREATE_NEW | OPEN_REPARSE_POINT + handle attribute check
    // 270101 W1R-SEC10: the update installer's randomized staging leaf. Same
    // fail-closed CREATE_NEW | OPEN_REPARSE_POINT reservation as
    // ExclusiveCreate; on a name collision (ERROR_FILE_EXISTS /
    // ERROR_ALREADY_EXISTS) the leaf's random suffix is rotated and CREATE_NEW
    // is retried (bounded). The leaf actually created is reported through
    // DownloadOptions::effective_path_out.
    ExclusiveRandomLeaf
};

struct DownloadOptions {
    // Absolute byte cap (default: the update path's 2 GiB).
    std::uint64_t absolute_cap = kMaxDownloadBytes;
    // Host allowlist override; nullptr = the GitHub release allowlist.
    bool (*host_allowed)(std::string_view) = nullptr;
    // Phase notifications (empty = ignore). Called with Verifying right
    // before the post-download hash and never otherwise.
    std::function<void(DownloadPhase)> phase_cb;
    // V10F (BUG-10 transport half): the handle slot the download publishes into
    // so the owner can abort a blocked transfer. nullptr (the default) keeps
    // the pre-fix behaviour: the cancel flag is polled between 256 KiB reads
    // only. Both in-tree callers publish a slot: the About-window updater
    // passes its per-transfer DownloadAbortSlot (261122_0002 P2-E RISK-02) and
    // the model downloader publishes its process-wide slot (P2-A).
    DownloadAbortSlot* abort = nullptr;
    // M1R2-05: how the destination leaf is reserved. Default keeps every
    // existing caller byte-identical (CREATE_ALWAYS); the model downloader
    // opts into ExclusiveCreate for its run-scoped staging leaf.
    DownloadCreateMode create_mode = DownloadCreateMode::TruncateExisting;
    // 270101 W1R-SEC10: receives the leaf that was actually created (the
    // update installer's ExclusiveRandomLeaf rotates the random suffix after a
    // CREATE_NEW collision). Written on the worker thread before
    // DownloadUpdate returns Ok; nullptr = ignore.
    std::wstring* effective_path_out = nullptr;
};

} // namespace updatelogic

// ===========================================================================
// I/O (blocking worker-thread seams; never call from the GUI thread)
// ===========================================================================

enum class UpdateCheckStatus {
    UpToDate,        // remote tag <= our version
    UpdateAvailable, // remote tag parses and is strictly newer
    Offline,         // network failure, non-200 (non-rate-limit), or unparseable 200
    RateLimited      // HTTP 403 with X-RateLimit-Remaining: 0
};

struct UpdateCheckOutcome {
    UpdateCheckStatus status = UpdateCheckStatus::Offline;
    updatelogic::ReleaseInfo release; // valid only when status == UpdateAvailable
};

enum class UpdateDownloadStatus {
    Ok,           // downloaded AND SHA-256-verified
    Failed,       // network/IO failure (partial file deleted)
    HashMismatch, // hash line missing/malformed OR digest mismatch (deleted; fail-closed)
    Cancelled     // user cancel (partial file deleted)
};

namespace update_detail {

// REQ-UC SEC (security review 260930_0004, Finding 6 / CWE-117): network-
// derived strings (release tags, etc.) are control-char sanitized before they
// reach the diagnostics stream so a crafted tag cannot forge log lines.
inline std::string SanitizeForDiag(std::string_view s) {
    std::string out(s);
    for (auto& ch : out) {
        const unsigned char uc = static_cast<unsigned char>(ch);
        if (uc < 0x20 || uc == 0x7F) ch = '?';
    }
    return out;
}

// REQ-UC SEC (security review 260930_0004, Finding 2): pin WinHTTP's redirect
// policy to NEVER so redirects are handled ONLY by the explicit manual
// followers below (https scheme gate + host allowlist + hop cap). Without
// this, the WinHTTP default (WINHTTP_OPTION_REDIRECT_POLICY_DEFAULT) silently
// auto-follows https->https hops and the manual gates are dead code (the
// REQ-045 precedent at openai_compatible_client.cpp pins the same option for
// the same reason; the SDK constant WINHTTP_OPTION_REDIRECT_POLICY_NEVER == 0
// is used by name here).
// V10F-R1 (F-16, fix-list round 1): the SetOption RESULT is now returned and
// every caller FAILS CLOSED on false — the pre-fix void seam could not report
// a failed set, so a session that silently kept WinHTTP's default (FOLLOW)
// still fetched (the CWE-601 protection off with no trace; the REQ-045 R3 /
// F-5 precedent checks this option the same way).
inline bool PinRedirectPolicyNever(HINTERNET session) {
    DWORD policy = WINHTTP_OPTION_REDIRECT_POLICY_NEVER;
    return ::WinHttpSetOption(session, WINHTTP_OPTION_REDIRECT_POLICY,
                              &policy, sizeof(policy)) != FALSE;
}

// 270101 W1R-SEC10 (CWE-327 / CWE-400): the uniform WinHTTP session hardening
// the other clients carry (google_translate.cpp, openai_compatible_client.cpp,
// auth_client.cpp, telemetry_client.cpp): a TLS 1.2 | 1.3 floor (on pre-TLS1.3
// builds ERROR_INVALID_PARAMETER falls back to TLS 1.2 only; every other
// failure fails closed) and a 64 KiB response-header cap. `site` only flavors
// the shape-only diagnostic. The caller closes the session on false.
inline bool HardenWinHttpSession(HINTERNET session, const char* site) {
    DWORD protocols = WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_2;
#ifdef WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_3
    protocols |= WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_3;
#else
    protocols |= 0x00002000u; // TLS 1.3 flag value on older SDK headers
#endif
    if (!::WinHttpSetOption(session, WINHTTP_OPTION_SECURE_PROTOCOLS, &protocols,
                            sizeof(protocols))) {
        const DWORD tls_err = ::GetLastError();
        if (tls_err == ERROR_INVALID_PARAMETER) {
            DWORD tls12_only = WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_2;
            if (!::WinHttpSetOption(session, WINHTTP_OPTION_SECURE_PROTOCOLS,
                                    &tls12_only, sizeof(tls12_only))) {
                DIAG_F("UPDATE/%s/010: TLS 1.2 floor could not be set (err=%lu); failing closed\n",
                       site, ::GetLastError());
                return false;
            }
        } else {
            DIAG_F("UPDATE/%s/011: WINHTTP_OPTION_SECURE_PROTOCOLS failed (err=%lu); failing closed\n",
                   site, tls_err);
            return false;
        }
    }
    DWORD max_header_bytes = 64u * 1024u;
    if (!::WinHttpSetOption(session, WINHTTP_OPTION_MAX_RESPONSE_HEADER_SIZE,
                            &max_header_bytes, sizeof(max_header_bytes))) {
        DIAG_F("UPDATE/%s/012: WINHTTP_OPTION_MAX_RESPONSE_HEADER_SIZE failed (err=%lu); failing closed\n",
               site, ::GetLastError());
        return false;
    }
    return true;
}

// 270101 W1R-F04: coalescing interval for worker->GUI progress wake-ups. The
// download loop reports every chunk; posting one message per chunk floods the
// GUI thread's posted-message queue (USERPostMessageLimit = 10,000) and can
// drop the terminal wake-up with ERROR_NOT_ENOUGH_QUOTA.
inline constexpr ULONGLONG kProgressPostMinIntervalMs = 50;

// 270101 W1R-F04: deliver a worker->GUI TERMINAL wake-up (done / closed) that
// must never be silently dropped. Retries ONLY ERROR_NOT_ENOUGH_QUOTA (1816,
// a full posted-message queue) with a short bounded backoff (20 x 50 ms);
// any other failure (window gone) returns false immediately.
inline bool PostTerminalMessageWithRetry(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    constexpr int kMaxRetries = 20;
    constexpr DWORD kRetryBackoffMs = 50;
    for (int attempt = 0; attempt <= kMaxRetries; ++attempt) {
        if (::PostMessageW(hwnd, msg, wp, lp) != FALSE) return true;
        if (::GetLastError() != ERROR_NOT_ENOUGH_QUOTA) return false;
        if (attempt < kMaxRetries) ::Sleep(kRetryBackoffMs);
    }
    return false;
}

// 270101 W1R-R05: bounded best-effort sweep of the update installer staging
// directory (the ExclusiveRandomLeaf parent). Nothing else ever purges
// %LOCALAPPDATA%\Emebalachat\updates, so each new installer download first
// removes earlier runs' leaves. Rules:
//   * only a direct child whose FILE name is an own leaf
//     (Emebalachat_Update_<ver>_<16hex>.exe, IsOwnUpdateStagingLeafName);
//   * directories, symlinks / reparse points and anything unreadable are never
//     touched (symlink_status + is_regular_file);
//   * the leaf this transfer is about to create (keep_leaf_path) is never
//     deleted, even when a file of that name already exists;
//   * at most kUpdateStagingSweepMaxEntries directory entries are inspected;
//   * fail-silent: every filesystem call uses the error_code overloads, no
//     exception escapes, and a failed enumeration simply sweeps nothing.
inline constexpr int kUpdateStagingSweepMaxEntries = 32;

inline void SweepStaleUpdateLeaves(const std::wstring& keep_leaf_path) {
    namespace fs = std::filesystem;
    const fs::path keep(keep_leaf_path);
    const fs::path dir = keep.parent_path();
    if (dir.empty()) return;
    std::error_code ec;
    fs::directory_iterator it(dir, ec);
    if (ec) return;
    const fs::directory_iterator end;
    int seen = 0;
    int removed = 0;
    while (it != end && seen < kUpdateStagingSweepMaxEntries) {
        const fs::directory_entry& entry = *it;
        ++seen;
        std::error_code status_ec;
        const fs::file_status status = entry.symlink_status(status_ec);
        if (!status_ec && fs::is_regular_file(status)) {
            const std::wstring name = entry.path().filename().native();
            if (updatelogic::IsOwnUpdateStagingLeafName(name) && entry.path() != keep) {
                std::error_code rm_ec;
                if (fs::remove(entry.path(), rm_ec) && !rm_ec) ++removed;
            }
        }
        it.increment(ec);
        if (ec) break;
    }
    if (removed > 0) {
        DIAG_F("UPDATE/Download/011: swept %d stale installer leaf/leaves from the staging dir\n",
               removed);
    }
}

// REQ-UC: WinHTTP GET returning the status code + (2xx) body. Follows up to
// 5 redirects EXPLICITLY (the session policy is pinned to never-follow):
// Location is read from 301/302/303/307/308, re-targeted only when the new
// URL is https AND on the GitHub release-infra allowlist. Body is capped at
// max_body (fail-closed: overflow -> empty body). `rate_limited` is set when
// a 403 carries X-RateLimit-Remaining: 0.
inline bool HttpGetWithStatus(const std::wstring& host, const std::wstring& path,
                              std::string& out_body, long& out_status, bool& rate_limited,
                              size_t max_body, const std::atomic<bool>& cancel) {
    out_body.clear();
    out_status = 0;
    rate_limited = false;

    std::wstring cur_host = host;
    std::wstring cur_path = path;
    for (int hop = 0; hop < 6; ++hop) {
        if (cancel.load(std::memory_order_relaxed)) return false;

        HINTERNET hSession = ::WinHttpOpen(UpdateCheckerUserAgent().c_str(),
                                           WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
                                           WINHTTP_NO_PROXY_NAME,
                                           WINHTTP_NO_PROXY_BYPASS, 0);
        if (!hSession) return false;
        // 270101 W1R-SEC10: TLS 1.2|1.3 floor + 64 KiB response-header cap on
        // every session this header opens, fail-closed before any request.
        if (!HardenWinHttpSession(hSession, "HttpGet")) {
            ::WinHttpCloseHandle(hSession);
            return false;
        }
        // REQ-UC: the 12 s spec budget, split 3/3/3/3 across the phases.
        ::WinHttpSetTimeouts(hSession, 3000, 3000, 3000, 3000);
        // V10F-R1 (F-16): a session that cannot be pinned to never-follow is
        // abandoned BEFORE any request exists on it (fail-closed) — otherwise
        // the manual https + allowlist follower gates below are dead code.
        if (!PinRedirectPolicyNever(hSession)) {
            DIAG_F("UPDATE/HttpGet/002: cannot pin WINHTTP_OPTION_REDIRECT_POLICY_NEVER "
                   "(err=%lu); abandoning the request (fail-closed, F-16)\n",
                   ::GetLastError());
            ::WinHttpCloseHandle(hSession);
            return false;
        }

        HINTERNET hConnect = ::WinHttpConnect(hSession, cur_host.c_str(),
                                              INTERNET_DEFAULT_HTTPS_PORT, 0);
        if (!hConnect) { ::WinHttpCloseHandle(hSession); return false; }

        HINTERNET hRequest = ::WinHttpOpenRequest(hConnect, L"GET", cur_path.c_str(),
                                                  nullptr, WINHTTP_NO_REFERER,
                                                  WINHTTP_DEFAULT_ACCEPT_TYPES,
                                                  WINHTTP_FLAG_SECURE);
        if (!hRequest) {
            ::WinHttpCloseHandle(hConnect);
            ::WinHttpCloseHandle(hSession);
            return false;
        }

        // The GitHub v3 API documents the versioned Accept header; the asset
        // redirect target ignores it harmlessly. NOTE: WinHttpSendRequest's
        // dwHeadersLength counts CHARACTERS, not bytes (google_translate's
        // HttpGet relies on the same wstring::size() convention).
        const wchar_t kHeaders[] = L"Accept: application/vnd.github+json\r\n";
        if (!::WinHttpSendRequest(hRequest, kHeaders,
                                  static_cast<DWORD>(std::wcslen(kHeaders)),
                                  WINHTTP_NO_REQUEST_DATA, 0, 0, 0) ||
            !::WinHttpReceiveResponse(hRequest, nullptr)) {
            ::WinHttpCloseHandle(hRequest);
            ::WinHttpCloseHandle(hConnect);
            ::WinHttpCloseHandle(hSession);
            return false;
        }

        DWORD status_code = 0;
        DWORD status_size = sizeof(status_code);
        ::WinHttpQueryHeaders(hRequest,
                              WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                              WINHTTP_HEADER_NAME_BY_INDEX,
                              &status_code, &status_size, WINHTTP_NO_HEADER_INDEX);
        out_status = static_cast<long>(status_code);

        if (status_code == 301 || status_code == 302 || status_code == 303 ||
            status_code == 307 || status_code == 308) {
            wchar_t location[2048] = {};
            DWORD loc_size = sizeof(location);
            const BOOL have_loc =
                ::WinHttpQueryHeaders(hRequest, WINHTTP_QUERY_LOCATION,
                                      WINHTTP_HEADER_NAME_BY_INDEX,
                                      location, &loc_size, WINHTTP_NO_HEADER_INDEX);
            ::WinHttpCloseHandle(hRequest);
            ::WinHttpCloseHandle(hConnect);
            ::WinHttpCloseHandle(hSession);
            if (!have_loc) return false;
            const auto split = updatelogic::SplitHttpsUrl(ToUtf8(location));
            // Fail-closed: non-https target OR any host outside the GitHub
            // release-infra allowlist kills the fetch.
            if (!split || !updatelogic::IsAllowedUpdateHost(split->first)) return false;
            cur_host = ToUtf16(split->first);
            cur_path = ToUtf16(split->second);
            continue;
        }

        if (status_code == 403) {
            wchar_t remaining[64] = {};
            DWORD rem_size = sizeof(remaining);
            if (::WinHttpQueryHeaders(hRequest, WINHTTP_QUERY_CUSTOM,
                                      L"X-RateLimit-Remaining",
                                      remaining, &rem_size, WINHTTP_NO_HEADER_INDEX)) {
                std::wstring v(remaining);
                const size_t b = v.find_first_not_of(L" \t\r\n");
                const size_t e = v.find_last_not_of(L" \t\r\n");
                v = (b == std::wstring::npos) ? L"" : v.substr(b, e - b + 1);
                if (v == L"0") rate_limited = true;
            }
        }

        if (status_code == 200) {
            bool overflowed = false;
            DWORD avail = 0;
            while (::WinHttpQueryDataAvailable(hRequest, &avail) && avail > 0) {
                if (cancel.load(std::memory_order_relaxed)) {
                    ::WinHttpCloseHandle(hRequest);
                    ::WinHttpCloseHandle(hConnect);
                    ::WinHttpCloseHandle(hSession);
                    return false;
                }
                if (out_body.size() + static_cast<size_t>(avail) > max_body) {
                    overflowed = true;
                    break;
                }
                std::vector<char> buf(avail);
                DWORD read = 0;
                if (::WinHttpReadData(hRequest, buf.data(), avail, &read) && read > 0) {
                    out_body.append(buf.data(), read);
                    if (out_body.size() > max_body) { overflowed = true; break; }
                } else {
                    break;
                }
            }
            if (overflowed) {
                DIAG_F("UPDATE/HttpGet/001: response body exceeded %zu-byte cap; failing closed\n",
                       max_body);
                out_body.clear();
            }
        }

        ::WinHttpCloseHandle(hRequest);
        ::WinHttpCloseHandle(hConnect);
        ::WinHttpCloseHandle(hSession);
        return true;
    }
    return false; // redirect hop guard exhausted
}

} // namespace update_detail

// REQ-UC: blocking latest-release check (worker thread). Quiet by
// construction: every failure mode lands in Offline or RateLimited and the
// caller renders one inline line — no modal, ever.
inline UpdateCheckOutcome CheckForUpdate(const std::atomic<bool>& cancel) {
    UpdateCheckOutcome out;
    out.status = UpdateCheckStatus::Offline;

    std::string body;
    long status = 0;
    bool rate_limited = false;
    if (!update_detail::HttpGetWithStatus(kUpdateApiHost, ToUtf16(kUpdateApiPath),
                                          body, status, rate_limited,
                                          1024 * 1024 /* 1 MiB: release JSON is tens of KB */,
                                          cancel)) {
        return out; // transport failure (incl. user cancel) -> quiet offline
    }
    if (status == 403 && rate_limited) {
        out.status = UpdateCheckStatus::RateLimited;
        return out;
    }
    if (status != 200 || body.empty()) return out;

    const auto info = updatelogic::ParseLatestRelease(body);
    if (!info) {
        DIAG_F("UPDATE/Check/001: releases/latest payload unparseable (HTTP 200, %zu bytes); quiet offline\n",
               body.size());
        return out;
    }
    const auto remote = updatelogic::ParseVersion(info->tag);
    const auto local = updatelogic::ParseVersion(kAppVersionA);
    if (!remote || !local) {
        DIAG_F("UPDATE/Check/002: version parse failed (tag='%s'); quiet offline\n",
               update_detail::SanitizeForDiag(info->tag).c_str());
        return out;
    }
    if (updatelogic::CompareVersions(*remote, *local) > 0) {
        // 261231_P2 (FIX-032): the compiled-in pin table (empty today, so this
        // is a no-op pass-through) withholds a release whose notes advertise a
        // digest that contradicts the pin — or advertise none at all for a
        // pinned tag. Quiet like every other check failure (Offline), never a
        // modal; the release is simply not offered.
        const std::string notes_digest =
            updatelogic::ExtractSha256FromNotes(info->body).value_or(std::string());
        if (updatelogic::VerifyReleaseAgainstPinnedMap(
                info->tag, notes_digest, updatelogic::kPinnedReleaseDigests) ==
            updatelogic::PinnedDigestVerdict::Mismatch) {
            DIAG_F("UPDATE/Check/003: release %s contradicts the compiled-in digest pin; "
                   "update withheld (fail-closed, FIX-032)\n",
                   update_detail::SanitizeForDiag(info->tag).c_str());
            return out; // stays Offline: nothing offered, nothing downloaded
        }
        out.status = UpdateCheckStatus::UpdateAvailable;
        out.release = std::move(*info);
    } else {
        out.status = UpdateCheckStatus::UpToDate;
    }
    return out;
}

// REQ-UC: pick the asset to download — the FIRST asset whose name ends in
// ".exe" (case-INSENSITIVE, e.g. "SETUP.EXE" counts; Finding 5 fix); falls
// back to the first asset with a URL. Pure.
inline const updatelogic::ReleaseAsset* PickInstallerAsset(const updatelogic::ReleaseInfo& release) {
    const updatelogic::ReleaseAsset* first_with_url = nullptr;
    for (const auto& a : release.assets) {
        if (a.download_url.empty()) continue;
        if (!first_with_url) first_with_url = &a;
        if (a.name.size() >= 4) {
            char tail[4] = {};
            for (int i = 0; i < 4; ++i) {
                tail[i] = static_cast<char>(
                    std::tolower(static_cast<unsigned char>(a.name[a.name.size() - 4 + i])));
            }
            if (std::memcmp(tail, ".exe", 4) == 0) return &a;
        }
    }
    return first_with_url;
}

// REQ-UC: streaming SHA-256 (CNG/BCrypt) of a file, lowercase hex. bcrypt is
// already in the Emebalachat_core link set (openai_compatible_client); no new
// library is introduced. 1 MiB chunks keep a ~700 MB installer off the heap.
inline bool ComputeFileSha256Hex(const std::wstring& path, std::string& out_hex) {
    out_hex.clear();
    BCRYPT_ALG_HANDLE hAlg = nullptr;
    if (::BCryptOpenAlgorithmProvider(&hAlg, BCRYPT_SHA256_ALGORITHM, nullptr, 0) != 0) {
        return false;
    }
    struct AlgGuard {
        BCRYPT_ALG_HANDLE* p;
        ~AlgGuard() { if (p && *p) ::BCryptCloseAlgorithmProvider(*p, 0); }
    } alg_guard{&hAlg};

    BCRYPT_HASH_HANDLE hHash = nullptr;
    if (::BCryptCreateHash(hAlg, &hHash, nullptr, 0, nullptr, 0, 0) != 0) return false;
    struct HashGuard {
        BCRYPT_HASH_HANDLE* p;
        ~HashGuard() { if (p && *p) ::BCryptDestroyHash(*p); }
    } hash_guard{&hHash};

    HANDLE hFile = ::CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
                                 OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (hFile == INVALID_HANDLE_VALUE) return false;
    struct FileGuard {
        HANDLE h;
        ~FileGuard() { if (h != INVALID_HANDLE_VALUE) ::CloseHandle(h); }
    } file_guard{hFile};

    unsigned char digest[32] = {};
    std::vector<unsigned char> chunk(1024 * 1024);
    for (;;) {
        DWORD read = 0;
        if (!::ReadFile(hFile, chunk.data(), static_cast<DWORD>(chunk.size()), &read, nullptr)) {
            return false;
        }
        if (read == 0) break;
        if (::BCryptHashData(hHash, chunk.data(), read, 0) != 0) return false;
    }
    if (::BCryptFinishHash(hHash, digest, sizeof(digest), 0) != 0) return false;

    static constexpr char kHex[] = "0123456789abcdef";
    out_hex.reserve(64);
    for (const unsigned char b : digest) {
        out_hex += kHex[b >> 4];
        out_hex += kHex[b & 0x0F];
    }
    return true;
}

// REQ-UC: download + verify. Streams to dest_path (by default CREATE_ALWAYS
// truncates a stale partial from a previous attempt; `options.create_mode` can
// instead request the fail-closed ExclusiveCreate leaf described there),
// reports progress, honors cancel
// between chunks, follows redirects EXPLICITLY (session pinned to never-follow;
// https + GitHub allowlist gate on the initial URL and every hop), enforces
// the download size cap (absolute 2 GiB + advertised-size cross-check) on both
// the Content-Length and the live byte stream, then verifies the SHA-256
// against `expected_sha256` (already lowercase). A nullopt expected hash can
// never verify, so it is a HashMismatch by design AND by early return: the
// fail-closed gate sits before the output file exists and before any socket
// opens (V10F/ABT-U3), instead of downloading the whole payload only to delete
// it at the digest check. EVERY non-Ok exit deletes the partial file.
//
// V10F (BUG-10 transport half, 261122_0002 P2-A): `options.abort`, when
// non-null, receives the live hConnect/hRequest handles for the duration of
// each hop, so the OWNER thread can AbortCurrent() and close the socket under a
// blocked read (the 30 s freeze the model-download dialog's join() used to
// suffer). An aborted transfer reports Cancelled through the SAME failure
// mapping the cancel flag uses, so the partial file is deleted and the dialog's
// state machine sees the ordinary cancel arm.
inline UpdateDownloadStatus DownloadUpdate(
    std::string_view download_url,
    const std::wstring& dest_path,
    std::uint64_t advertised_size,
    const std::optional<std::string>& expected_sha256,
    const std::function<void(std::uint64_t received, std::uint64_t total)>& on_progress,
    const std::atomic<bool>& cancel,
    const updatelogic::DownloadOptions& options = updatelogic::DownloadOptions{}) {

    if (cancel.load(std::memory_order_relaxed)) return UpdateDownloadStatus::Cancelled;
    // V10F/ABT-U3 (261122_0002 P3-C6): a release whose notes carry no parseable
    // "SHA256:" line can never pass verification, so refuse it HERE — before the
    // CREATE_ALWAYS output file and before WinHttpOpen. Pre-fix the same
    // condition was only seen at the digest gate, i.e. after streaming the whole
    // ~700 MB installer and deleting it. The late `!expected_sha256` arm stays
    // as the defence-in-depth copy of this rule (it still carries the real
    // digest-mismatch case).
    if (!expected_sha256) {
        DIAG_F("UPDATE/Download/008: release notes carry no SHA256 line; refusing the download (fail-closed)\n");
        return UpdateDownloadStatus::HashMismatch;
    }
    if (options.abort != nullptr) {
        // A previous transfer's abort must not poison this one; the owner
        // contract is "set cancel, then AbortCurrent" WHILE this call runs.
        options.abort->ResetAborted();
    }

    // V10F (BUG-10): one failure mapping for the whole transfer. A call that
    // fails AFTER the abort path closed its handle (or after the cancel flag
    // was raised) is a user CANCEL, not a transfer failure: the dialog's cancel
    // button must land in Cancelled, which is also what deletes the partial.
    const auto fail_status = [&]() -> UpdateDownloadStatus {
        if (cancel.load(std::memory_order_relaxed) ||
            (options.abort != nullptr && options.abort->WasAborted())) {
            return UpdateDownloadStatus::Cancelled;
        }
        return UpdateDownloadStatus::Failed;
    };

    const auto host_ok = [&](const std::string& host) {
        return options.host_allowed ? options.host_allowed(host)
                                    : updatelogic::IsAllowedUpdateHost(host);
    };

    // Initial URL gate BEFORE the file exists: https only + allowlisted host.
    const auto initial = updatelogic::SplitHttpsUrl(download_url);
    if (!initial || !host_ok(initial->first)) {
        DIAG_F("UPDATE/Download/002: download URL rejected (non-https or non-allowlisted host; fail-closed)\n");
        return UpdateDownloadStatus::Failed;
    }

    // 270101 W1R-R05: bounded best-effort sweep of the update installer staging
    // dir BEFORE this transfer's leaf exists (so the keep-set is automatic) and
    // before any network/file work. Only the randomized installer mode is
    // swept; the model downloader's run-scoped leaves live in the models dir
    // and have their own sweep (SweepStaleStagingLeaves in model_downloader.cpp).
    if (options.create_mode == updatelogic::DownloadCreateMode::ExclusiveRandomLeaf) {
        update_detail::SweepStaleUpdateLeaves(dest_path);
    }

    // Output file: on destruction, close + delete UNLESS keep_file was set
    // (only the verified Ok path keeps it; HashMismatch deletes explicitly).
    // SEC Finding 8 note: if the process dies mid-download the worker thread is
    // terminated before this guard can run, leaving an orphaned partial — it
    // is never executed (launch requires full download + verified hash) and
    // the next attempt's CREATE_ALWAYS truncates it. The M1R2-05 exclusive
    // mode instead relies on the run-scoped name: a fresh run never reuses the
    // dead run's leaf. The MODEL downloader's run-scoped leaves are swept by
    // its own SweepStaleStagingLeaves pass (model_downloader.cpp); the update
    // installer's randomized leaves are swept by the bounded own-prefix pass at
    // this function's entry (270101 W1R-R05, SweepStaleUpdateLeaves) — there
    // is no other cleanup pass.
    struct OutFile {
        HANDLE h = INVALID_HANDLE_VALUE;
        std::wstring path;
        bool keep_file = false;
        ~OutFile() {
            if (h != INVALID_HANDLE_VALUE) ::CloseHandle(h);
            if (!keep_file && !path.empty()) ::DeleteFileW(path.c_str());
        }
    } out;
    out.path = dest_path;
    // M1R2-05 (261203_0001 fix round 2, qwen security F3): the disposition is
    // the caller's choice. TruncateExisting keeps the legacy path byte-for-byte
    // (a stale installer from a crashed attempt is truncated and reused).
    // ExclusiveCreate is the run-scoped staging mode: the leaf is reserved,
    // never reopened, and the handle opens the leaf itself rather than
    // following anything planted at the name, so a pre-created symlink or
    // junction can neither redirect the write nor be truncated through.
    // 270101 W1R-SEC10: ExclusiveRandomLeaf is the update installer's
    // randomized leaf (same CREATE_NEW | OPEN_REPARSE_POINT reservation, with a
    // bounded suffix rotation on a name collision below).
    const bool exclusive =
        options.create_mode != updatelogic::DownloadCreateMode::TruncateExisting;
    const bool random_leaf =
        options.create_mode == updatelogic::DownloadCreateMode::ExclusiveRandomLeaf;
    out.h = ::CreateFileW(dest_path.c_str(), GENERIC_WRITE, 0, nullptr,
                          exclusive ? CREATE_NEW : CREATE_ALWAYS,
                          exclusive ? (FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT)
                                    : FILE_ATTRIBUTE_NORMAL,
                          nullptr);
    if (out.h == INVALID_HANDLE_VALUE && random_leaf) {
        // 270101 W1R-SEC10: a CREATE_NEW collision (a pre-planted leaf at the
        // random name) rotates the random suffix and retries CREATE_NEW,
        // bounded to 6 fresh leaves; any other error fails closed below.
        DWORD create_err = ::GetLastError();
        for (int attempt = 0;
             attempt < 6 && (create_err == ERROR_FILE_EXISTS ||
                             create_err == ERROR_ALREADY_EXISTS);
             ++attempt) {
            const std::string rotated_nonce = updatelogic::GenerateUpdateLeafNonce();
            const std::wstring rotated =
                updatelogic::RotateUpdateInstallerNonce(dest_path, rotated_nonce);
            if (rotated.empty()) break;
            out.path = rotated;
            out.h = ::CreateFileW(rotated.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW,
                                  FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT,
                                  nullptr);
            if (out.h != INVALID_HANDLE_VALUE) break;
            create_err = ::GetLastError();
        }
        if (out.h == INVALID_HANDLE_VALUE) ::SetLastError(create_err);
    }
    if (out.h == INVALID_HANDLE_VALUE) {
        // M1R2-05: a failed EXCLUSIVE create means something this run did not
        // create occupies the staging name (a plant or a sibling's artifact),
        // so the guard must leave it byte-untouched and no bytes are written.
        if (exclusive) out.path.clear();
        DIAG_F("UPDATE/Download/001: cannot create '%ls' (GLE %lu)\n",
               dest_path.c_str(), ::GetLastError());
        return UpdateDownloadStatus::Failed;
    }
    // 270101 W1R-SEC10: from here on `out.path` is the leaf actually created
    // (the randomized mode may have rotated the suffix on a collision).
    if (exclusive) {
        // Defence in depth (mirrors the registry/config atomic writers): with
        // OPEN_REPARSE_POINT the handle names the leaf, so an attribute read
        // proves the object we wrote through is a plain file.
        BY_HANDLE_FILE_INFORMATION info{};
        if (!::GetFileInformationByHandle(out.h, &info) ||
            (info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0) {
            DIAG_F("UPDATE/Download/010: staging leaf refused (reparse point on the opened "
                   "handle, attrs=%lx); nothing written\n",
                   static_cast<unsigned long>(info.dwFileAttributes));
            return UpdateDownloadStatus::Failed; // OutFile removes the leaf it created
        }
    }

    std::uint64_t received = 0;
    std::uint64_t total = 0;

    // Explicit redirect follower: the session policy is pinned to never-follow,
    // so 301/302/303/307/308 are re-targeted here, one allowlisted https hop at
    // a time (hop cap 5). Progress math is unchanged by the cap checks (percent
    // derives from received/total only).
    std::wstring cur_host = ToUtf16(initial->first);
    std::wstring cur_path = ToUtf16(initial->second);
    bool got_200 = false;
    for (int hop = 0; hop < 6 && !got_200; ++hop) {
        if (cancel.load(std::memory_order_relaxed) ||
            (options.abort != nullptr && options.abort->WasAborted())) {
            return UpdateDownloadStatus::Cancelled; // OutFile deletes the partial
        }

        HINTERNET hSession = ::WinHttpOpen(UpdateCheckerUserAgent().c_str(),
                                            WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
                                            WINHTTP_NO_PROXY_NAME,
                                            WINHTTP_NO_PROXY_BYPASS, 0);
        if (!hSession) return UpdateDownloadStatus::Failed;
        // 270101 W1R-SEC10: TLS 1.2|1.3 floor + 64 KiB response-header cap
        // (fail-closed; the BUG-10 failure mapping keeps an abort-race
        // failure as Cancelled).
        if (!update_detail::HardenWinHttpSession(hSession, "Download")) {
            ::WinHttpCloseHandle(hSession);
            return fail_status();
        }
        // Big-file budget: generous per-phase caps so a slow link is not killed
        // mid-stream; user cancel still aborts promptly between chunks, and the
        // abort slot closes the socket for the stalled case (V10F, see below).
        ::WinHttpSetTimeouts(hSession, 5000, 10000, 10000, 30000);
        // V10F (BUG-10 transport half): this guard is the worker half of the
        // slot protocol. A handle published into DownloadOptions::abort is
        // closed through ClearAndClose, which is silent when the owner's
        // AbortCurrent() already closed it (exactly-once); an UNpublished
        // handle (no slot, or the slot was occupied) is closed right here, so
        // no handle can leak. `slot == nullptr` keeps the pre-fix behaviour
        // byte-for-byte (a caller without an abort slot; the About-updater
        // site DOES wire one via WireDownloadAbortSlot — V10F/RISK-02).
        struct SlotHandle {
            HINTERNET h = nullptr;
            updatelogic::DownloadAbortSlot* slot = nullptr;
            updatelogic::DownloadAbortSlot::Kind kind =
                updatelogic::DownloadAbortSlot::Kind::Request;
            bool published = false;
            ~SlotHandle() {
                if (h == nullptr) return;
                if (slot == nullptr) {
                    ::WinHttpCloseHandle(h);
                    return;
                }
                if (!slot->ClearAndClose(kind, h) && !published) {
                    ::WinHttpCloseHandle(h);
                }
            }
        } session_guard;
        session_guard.h = hSession; // session handles stay worker-local

        // V10F-R1 (F-16): a session that cannot be pinned to never-follow is
        // abandoned BEFORE Connect/OpenRequest (fail-closed, the same gate the
        // REQ-045 client carries) — sits after the SlotHandle guard so this
        // return path closes the session; the OutFile guard deletes the
        // (still-empty) partial. fail_status keeps the BUG-10 mapping: a pin
        // failure after the abort path closed the handle reads as Cancelled.
        if (!update_detail::PinRedirectPolicyNever(hSession)) {
            DIAG_F("UPDATE/Download/009: cannot pin WINHTTP_OPTION_REDIRECT_POLICY_NEVER "
                   "(err=%lu); abandoning the download (fail-closed, F-16)\n",
                   ::GetLastError());
            return fail_status();
        }

        HINTERNET hConnect = ::WinHttpConnect(hSession, cur_host.c_str(),
                                              INTERNET_DEFAULT_HTTPS_PORT, 0);
        if (!hConnect) return fail_status();
        SlotHandle connect_guard;
        connect_guard.h = hConnect;
        connect_guard.slot = options.abort;
        connect_guard.kind = updatelogic::DownloadAbortSlot::Kind::Connect;
        connect_guard.published = (options.abort != nullptr)
                                      ? options.abort->Publish(connect_guard.kind, hConnect)
                                      : false;
        // 270101 W1R-F10: an abort that landed between the loop-top check and
        // this Publish is refused by the latch; fail now as Cancelled instead
        // of running an un-abortable hop (the guard closes the unpublished
        // handle).
        if (options.abort != nullptr && !connect_guard.published &&
            options.abort->WasAborted()) {
            return fail_status();
        }

        HINTERNET hRequest = ::WinHttpOpenRequest(hConnect, L"GET", cur_path.c_str(),
                                                  nullptr, WINHTTP_NO_REFERER,
                                                  WINHTTP_DEFAULT_ACCEPT_TYPES,
                                                  WINHTTP_FLAG_SECURE);
        if (!hRequest) return fail_status();
        SlotHandle request_guard;
        request_guard.h = hRequest;
        request_guard.slot = options.abort;
        request_guard.kind = updatelogic::DownloadAbortSlot::Kind::Request;
        request_guard.published = (options.abort != nullptr)
                                      ? options.abort->Publish(request_guard.kind, hRequest)
                                      : false;
        // 270101 W1R-F10: same latch refusal as the connect Publish above.
        if (options.abort != nullptr && !request_guard.published &&
            options.abort->WasAborted()) {
            return fail_status();
        }

        if (!::WinHttpSendRequest(hRequest, WINHTTP_NO_ADDITIONAL_HEADERS, 0,
                                  WINHTTP_NO_REQUEST_DATA, 0, 0, 0) ||
            !::WinHttpReceiveResponse(hRequest, nullptr)) {
            // A failed call after the abort path closed the handle is a CANCEL,
            // not a transfer failure (the owner asked for it).
            return fail_status();
        }

        DWORD status_code = 0;
        DWORD status_size = sizeof(status_code);
        ::WinHttpQueryHeaders(hRequest, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                              WINHTTP_HEADER_NAME_BY_INDEX,
                              &status_code, &status_size, WINHTTP_NO_HEADER_INDEX);

        if (status_code == 301 || status_code == 302 || status_code == 303 ||
            status_code == 307 || status_code == 308) {
            wchar_t location[2048] = {};
            DWORD loc_size = sizeof(location);
            const BOOL have_loc =
                ::WinHttpQueryHeaders(hRequest, WINHTTP_QUERY_LOCATION,
                                      WINHTTP_HEADER_NAME_BY_INDEX,
                                      location, &loc_size, WINHTTP_NO_HEADER_INDEX);
            if (!have_loc) return UpdateDownloadStatus::Failed;
            const auto split = updatelogic::SplitHttpsUrl(ToUtf8(location));
            // Fail-closed: non-https target OR any host outside the allowlist
            // kills the download (partial deleted).
            if (!split || !host_ok(split->first)) {
                DIAG_F("UPDATE/Download/007: redirect to a non-https or non-allowlisted host refused (fail-closed)\n");
                return UpdateDownloadStatus::Failed;
            }
            cur_host = ToUtf16(split->first);
            cur_path = ToUtf16(split->second);
            continue;
        }

        if (status_code != 200) {
            DIAG_F("UPDATE/Download/003: asset GET returned HTTP %lu\n", status_code);
            return UpdateDownloadStatus::Failed;
        }
        got_200 = true;

        // Content-Length (display + cap input; may be absent or wrong).
        // 261231_P2 (FIX-036): saturating parse — an overflowing header clamps
        // at UINT64_MAX (over-cap below) instead of wrapping the accumulator.
        total = 0;
        {
            wchar_t length[64] = {};
            DWORD len_size = sizeof(length);
            if (::WinHttpQueryHeaders(hRequest, WINHTTP_QUERY_CONTENT_LENGTH,
                                      WINHTTP_HEADER_NAME_BY_INDEX,
                                      length, &len_size, WINHTTP_NO_HEADER_INDEX)) {
                total = updatelogic::ParseContentLengthSaturating(length);
            }
        }

        // SEC Finding 1: refuse absurd payloads BEFORE streaming (a fabricated
        // Content-Length dies here; a lying/absent one dies in the loop).
        if (updatelogic::CheckDownloadCapCapped(received, total, advertised_size,
                                                options.absolute_cap,
                                                updatelogic::kDownloadAdvertisedSlack) !=
            updatelogic::DownloadCapStatus::WithinCap) {
            DIAG_F("UPDATE/Download/006: Content-Length %llu exceeds the download cap (advertised %llu); failing closed\n",
                   static_cast<unsigned long long>(total),
                   static_cast<unsigned long long>(advertised_size));
            return UpdateDownloadStatus::Failed; // OutFile guard deletes the partial
        }

        if (on_progress) on_progress(received, total);
        std::vector<char> buf(256 * 1024);
        for (;;) {
            if (cancel.load(std::memory_order_relaxed) ||
                (options.abort != nullptr && options.abort->WasAborted())) {
                return UpdateDownloadStatus::Cancelled; // OutFile deletes the partial
            }
            DWORD avail = 0;
            if (!::WinHttpQueryDataAvailable(hRequest, &avail)) return fail_status();
            if (avail == 0) break;
            while (avail > 0) {
                const DWORD chunk =
                    avail > static_cast<DWORD>(buf.size()) ? static_cast<DWORD>(buf.size()) : avail;
                DWORD read = 0;
                if (!::WinHttpReadData(hRequest, buf.data(), chunk, &read) || read == 0) {
                    // V10F (BUG-10): after the owner closed the handle this is
                    // the ordinary abort path, i.e. a cancel.
                    return fail_status();
                }
                DWORD written = 0;
                if (!::WriteFile(out.h, buf.data(), read, &written, nullptr) || written != read) {
                    DIAG_F("UPDATE/Download/004: short write to '%ls'\n", out.path.c_str());
                    return UpdateDownloadStatus::Failed;
                }
                avail -= read;
                received += read;
                // Per-chunk cap check: a chunked/runaway stream fails fast,
                // long before the disk can fill.
                if (updatelogic::CheckDownloadCapCapped(received, total, advertised_size,
                                                        options.absolute_cap,
                                                        updatelogic::kDownloadAdvertisedSlack) !=
                    updatelogic::DownloadCapStatus::WithinCap) {
                    DIAG_F("UPDATE/Download/006: stream hit the download cap at %llu bytes (advertised %llu); failing closed\n",
                           static_cast<unsigned long long>(received),
                           static_cast<unsigned long long>(advertised_size));
                    return UpdateDownloadStatus::Failed; // OutFile guard deletes the partial
                }
            }
            if (on_progress) on_progress(received, total);
        }
    }
    if (!got_200) {
        return UpdateDownloadStatus::Failed; // redirect hop guard exhausted
    }

    // Close before hashing so the digest reads complete bytes; the file now
    // survives the OutFile guard (verification decides its final fate).
    if (!::FlushFileBuffers(out.h)) return UpdateDownloadStatus::Failed;
    ::CloseHandle(out.h);
    out.h = INVALID_HANDLE_VALUE;
    out.keep_file = true;

    std::string actual;
    if (options.phase_cb) options.phase_cb(updatelogic::DownloadPhase::Verifying);
    // 270101 W1R-SEC10: verify/delete/report the leaf actually created (the
    // randomized mode may have rotated the suffix on a CREATE_NEW collision).
    if (!ComputeFileSha256Hex(out.path, actual)) {
        ::DeleteFileW(out.path.c_str());
        return UpdateDownloadStatus::Failed;
    }
    if (!expected_sha256 || actual != *expected_sha256) {
        DIAG_F("UPDATE/Download/005: SHA-256 verification failed (expected %s, got %s); file deleted\n",
               expected_sha256 ? expected_sha256->c_str() : "(no hash line in release notes)",
               actual.c_str());
        ::DeleteFileW(out.path.c_str());
        return UpdateDownloadStatus::HashMismatch;
    }
    if (options.effective_path_out != nullptr) *options.effective_path_out = out.path;
    return UpdateDownloadStatus::Ok;
}

// REQ-UC: launch the verified installer (the installer handles the running
// app). The CALLER owns the app exit (PostQuitMessage on the GUI thread) —
// this helper only ShellExecuteWs. Returns false when the launch itself
// failed (the caller stays in the Ready state so the user can retry).
//
// TOCTOU note (security review 260930_0004, Finding 7 / CWE-367): the
// verified file sits at a predictable %TEMP% path between hashing and launch
// (and while "Later" parks it in Ready). Swapping it would require code
// already running as the SAME USER, which is outside the desktop-app threat
// model — same-user code can already do anything. Callers that have the
// release-notes digest at hand must go through LaunchVerifiedInstaller below,
// which re-hashes IMMEDIATELY before the launch and shrinks the swap window
// to the microseconds between the digest read and the process create; this
// plain LaunchInstaller stays as the ShellExecuteW primitive for callers
// without a digest (none today).
inline bool LaunchInstaller(const std::wstring& path) {
    HINSTANCE h = ::ShellExecuteW(nullptr, L"open", path.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    if (reinterpret_cast<INT_PTR>(h) <= 32) {
        DIAG_F("UPDATE/Launch/001: ShellExecuteW failed (INT_PTR %lld) for %ls\n",
               static_cast<long long>(reinterpret_cast<INT_PTR>(h)), path.c_str());
        return false;
    }
    return true;
}

// V10F-R1 (F-16, fix-list round 1): the launch-time re-hash that closes the
// CWE-367 window the TOCTOU note above documents. DownloadUpdate verified the
// digest once after the download, but the file then lives at a predictable
// %TEMP% path until the user clicks Install (possibly much later, after a
// "Later" park). This helper re-hashes the file IMMEDIATELY before the
// ShellExecuteW launch and fails closed on ANY doubt:
//   * no expected hash handed in          -> no launch (nothing to verify
//                                            against; fail-closed);
//   * the file cannot be read/hashed      -> no launch;
//   * the digest differs from the verified one -> no launch, and the swapped
//                                            file is DELETED so a retry can
//                                            never pick it up.
// Only a match reaches ShellExecuteW, so an attacker window that only existed
// between the download-time hash and the launch collapses to the
// microseconds between this re-read and the process create.
inline bool LaunchVerifiedInstaller(const std::wstring& path,
                                    const std::optional<std::string>& expected_sha256) {
    if (!expected_sha256.has_value()) {
        DIAG_F("UPDATE/Launch/003: no expected hash at launch time; refusing to launch "
               "(fail-closed, F-16)\n");
        return false;
    }
    std::string actual;
    if (!ComputeFileSha256Hex(path, actual) || actual != *expected_sha256) {
        DIAG_F("UPDATE/Launch/002: launch-time re-hash mismatch (or unreadable file); "
               "refusing to launch, file deleted (fail-closed, F-16)\n");
        ::DeleteFileW(path.c_str());
        return false;
    }
    return LaunchInstaller(path);
}

} // namespace emebalachat
