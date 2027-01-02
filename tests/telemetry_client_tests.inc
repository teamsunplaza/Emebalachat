// ---------------------------------------------------------------------------
// telemetry_client_tests.inc — 261226_0001 Wave 4a Unit G (T4a telemetry)
// + Wave 4a remediation (P1-1..P2-12 + 127/8 classifier fix)
//
// Zero-network suite for the anonymous usage-stats surface:
//   (1) payload builder exact schema-1 document + HARD BAN allowlist pins;
//   (2) pure classifiers (OpenAI provider class incl. strict 127.0.0.0/8,
//       GGUF size bucket, built-in model, engine mode, UTC date, GPU class);
//   (3) consent state machine + one-time prompt latch + rate-cap decisions +
//       D1 consent record + WriteTelemetryConsentToConfig / Stamp / Record;
//   (4) counting transport seam: 0 sends when unset/declined, exactly 1 when
//       granted, preview bytes == sender bytes, no retry on 429/5xx, 503 keeps
//       last-sent empty while the attempt cap advances, midnight crossing uses
//       the ONE captured date, trickle deadline aborts at the 5 s budget;
//   (5) background service + completion callback + withdrawal re-arm race +
//       PersistTelemetryConsentChoice (send-after-persist, failed-save revert);
//   (6) config keys round trip / absent-key-safe / schema+policy+hash reset;
//   (7) i18n EnumCount 444, sentinel -225, neutral title/body copy,
//       schema-change clause, processor/cross-border/retention/contact/
//       withdrawal disclosures in legal + Hub description;
//   (8) consent dialog template byte-walk (default focus = Don't Share, equal
//       weight buttons) + live preview behavior + exact URL gate;
//   (9) Hub Tab 4 telemetry section (Don't-Share first, tri-state, R5-03);
//  (10) source pins (WinHTTP hardening, handle mutex, deadline, persist-before-
//       send ordering, worker Content-Length contract, CMake option wiring).
// ---------------------------------------------------------------------------

#include "telemetry_client.hpp"
#include "telemetry_payload.hpp"
#include "ui/builtin_model_identity.hpp"
#include "ui/openai_settings_window.hpp" // TemplateBuilder
#include "ui/settings_hub_window.hpp"
#ifndef EMEBALA_DISABLE_TELEMETRY
#include "ui/telemetry_consent_dialog.hpp"
#endif

#include <atomic>
#include <chrono>
#include <commctrl.h>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace telemetry_test_detail {

std::string LoadRepoSrcFile(const wchar_t* rel) {
    std::string out;
    if (!ReadRepoSrc(rel, out)) return std::string{};
    return out;
}

bool DiagCallContains(const std::string& source, const std::string& needle) {
    std::size_t pos = 0;
    while ((pos = source.find("DIAG_", pos)) != std::string::npos) {
        const std::size_t args = source.find('(', pos + 5);
        if (args == std::string::npos) return true;
        const std::size_t end = source.find(");", args + 1);
        if (end == std::string::npos) return true;
        if (source.substr(pos, end - pos).find(needle) != std::string::npos) {
            return true;
        }
        pos = end + 2;
    }
    return false;
}

WORD ReadWordLocal(const BYTE* p, size_t off) {
    return static_cast<WORD>(p[off] | (static_cast<WORD>(p[off + 1]) << 8));
}

DWORD ReadDwordLocal(const BYTE* p, size_t off) {
    return static_cast<DWORD>(p[off]) | (static_cast<DWORD>(p[off + 1]) << 8) |
           (static_cast<DWORD>(p[off + 2]) << 16) |
           (static_cast<DWORD>(p[off + 3]) << 24);
}

std::wstring ReadStringLocal(const BYTE* p, size_t* off) {
    std::wstring out;
    for (;;) {
        const wchar_t ch = static_cast<wchar_t>(ReadWordLocal(p, *off));
        *off += 2;
        if (ch == L'\0') break;
        out += ch;
    }
    return out;
}

#ifndef EMEBALA_DISABLE_TELEMETRY

using emebalachat::telemetry::TelemetryPayloadInput;
using emebalachat::telemetry::TelemetryTransport;
using emebalachat::telemetry::TelemetryTransportResponse;

class CountingTransport final : public TelemetryTransport {
public:
    TelemetryTransportResponse PostPing(std::string_view body,
                                        const std::atomic<bool>* abort) override {
        TelemetryTransportResponse r;
        if (abort != nullptr && abort->load(std::memory_order_acquire)) {
            r.transport_failed = true;
            return r;
        }
        std::lock_guard<std::mutex> lock(mu);
        bodies.emplace_back(body);
        r.status = scripted_status;
        r.body_bytes = 0;
        r.transport_failed = (scripted_status == 0);
        return r;
    }
    void Reset(int status) {
        std::lock_guard<std::mutex> lock(mu);
        bodies.clear();
        scripted_status = status;
    }
    std::size_t Calls() {
        std::lock_guard<std::mutex> lock(mu);
        return bodies.size();
    }
    std::string LastBody() {
        std::lock_guard<std::mutex> lock(mu);
        return bodies.empty() ? std::string() : bodies.back();
    }

private:
    std::mutex mu;
    std::vector<std::string> bodies;
    int scripted_status = 200;
};

// A server that drips forever (polls the abort latch every 5 ms). The absolute
// wire deadline must cut it off (remediation P1-4).
class TrickleTransport final : public TelemetryTransport {
public:
    TelemetryTransportResponse PostPing(std::string_view body,
                                        const std::atomic<bool>* abort) override {
        ++calls_;
        for (int i = 0; i < 400; ++i) { // 2 s of trickle
            if (abort != nullptr && abort->load(std::memory_order_acquire)) {
                TelemetryTransportResponse r;
                r.transport_failed = true;
                return r;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
        last_body_.assign(body);
        TelemetryTransportResponse r;
        r.status = 200;
        r.transport_failed = false;
        return r;
    }
    int calls() const { return calls_; }

private:
    int calls_ = 0;
    std::string last_body_;
};

TelemetryPayloadInput FixedPayloadInput() {
    TelemetryPayloadInput in;
    in.app_ver = "0.10.14";
    in.utc_date = "2026-12-26";
    in.os_family = emebalachat::telemetry::TelemetryOsFamily::Win11;
    in.gpu_class = emebalachat::telemetry::TelemetryGpuClass::CudaUsed;
    in.engine_mode = emebalachat::telemetry::TelemetryEngineMode::Auto;
    in.provider_local_builtin = true;
    in.provider_user_gguf = false;
    in.provider_google = false;
    in.provider_openai_compat = true;
    in.builtin_model = emebalachat::telemetry::TelemetryBuiltinModel::HyMt3;
    in.user_gguf_bucket = emebalachat::telemetry::TelemetryUserGgufBucket::None;
    in.openai_provider_class = emebalachat::telemetry::TelemetryOpenAiClass::OtherHttps;
    return in;
}

const char* const kExpectedPayload =
    "{\"schema\":1,\"app\":\"emebala-chat\",\"app_ver\":\"0.10.14\","
    "\"utc_date\":\"2026-12-26\",\"os_family\":\"win11\","
    "\"gpu_class\":\"cuda_used\",\"engine_mode\":\"auto\","
    "\"providers\":{\"local_builtin\":1,\"user_gguf\":0,\"google\":0,"
    "\"openai_compat\":1},\"builtin_model\":\"hy-mt3-1.8b-q8_0\","
    "\"user_gguf_bucket\":\"none\",\"openai_provider_class\":\"other_https\"}";

#endif // !EMEBALA_DISABLE_TELEMETRY

} // namespace telemetry_test_detail

namespace telemetry_tests {

using namespace emebalachat;

// (1) CMake option / kill-switch wiring pin (compiles in BOTH build modes).
void TestTelemetryCmakeWiring() {
    std::cout << "[RUN] Testing telemetry CMake option + kill-switch wiring..." << std::endl;
    const int failures_before = g_failed_count;
    const std::string cmake = telemetry_test_detail::LoadRepoSrcFile(L"CMakeLists.txt");
    TEST_CHECK(!cmake.empty(), "telemetry cmake: CMakeLists.txt resolves");
    TEST_CHECK(cmake.find("option(EMEBALA_TELEMETRY ") != std::string::npos,
               "telemetry cmake: option(EMEBALA_TELEMETRY) exists");
    TEST_CHECK(cmake.find("set(EMEBALA_CORE_TELEMETRY_SOURCES)") != std::string::npos &&
                   cmake.find("if (EMEBALA_TELEMETRY)") != std::string::npos,
               "telemetry cmake: the source list is empty by default and filled under if (EMEBALA_TELEMETRY)");
    const std::size_t on_pos = cmake.find("if (EMEBALA_TELEMETRY)");
    const std::size_t payload_pos = cmake.find("src/telemetry_payload.cpp");
    const std::size_t client_pos = cmake.find("src/telemetry_client.cpp");
    const std::size_t dialog_pos = cmake.find("src/ui/telemetry_consent_dialog.cpp");
    TEST_CHECK(payload_pos != std::string::npos && client_pos != std::string::npos &&
                   dialog_pos != std::string::npos,
               "telemetry cmake: the three telemetry sources are listed");
    TEST_CHECK(on_pos != std::string::npos && on_pos < payload_pos &&
                   payload_pos < client_pos && client_pos < dialog_pos,
               "telemetry cmake: the three sources sit inside the ON branch");
    const std::size_t off_pos = cmake.find("if (NOT EMEBALA_TELEMETRY)");
    TEST_CHECK(off_pos != std::string::npos && dialog_pos < off_pos &&
                   cmake.find("target_compile_definitions(Emebalachat_core PUBLIC EMEBALA_DISABLE_TELEMETRY)",
                              off_pos) != std::string::npos,
               "telemetry cmake: OFF defines EMEBALA_DISABLE_TELEMETRY on the core target (PUBLIC)");
    TEST_CHECK(cmake.find("${EMEBALA_CORE_TELEMETRY_SOURCES}") != std::string::npos,
               "telemetry cmake: core consumes ${EMEBALA_CORE_TELEMETRY_SOURCES}");
#ifdef EMEBALA_DISABLE_TELEMETRY
    TEST_CHECK(true, "telemetry kill switch: this build compiled with EMEBALA_DISABLE_TELEMETRY");
#else
    TEST_CHECK(cmake.find("Emebala telemetry: ENABLED") != std::string::npos,
               "telemetry cmake: the ON branch announces ENABLED");
#endif
    if (g_failed_count == failures_before) {
        std::cout << "[PASS] telemetry CMake wiring completed." << std::endl;
    } else {
        std::cout << "[FAIL] telemetry CMake wiring: "
                  << (g_failed_count - failures_before) << " check(s) failed." << std::endl;
    }
}

#ifndef EMEBALA_DISABLE_TELEMETRY

using namespace emebalachat::telemetry;
using telemetry_test_detail::CountingTransport;

// (2) payload builder: exact schema + HARD BAN list --------------------------
void TestTelemetryPayloadBuilder() {
    std::cout << "[RUN] Testing telemetry payload builder + hard-ban allowlist..." << std::endl;
    const int failures_before = g_failed_count;

    // Exact document, field order = blueprint §4.3.
    const TelemetryPayloadInput in = telemetry_test_detail::FixedPayloadInput();
    const std::string json = BuildTelemetryPayload(in);
    TEST_CHECK(json == telemetry_test_detail::kExpectedPayload,
               "payload: the schema-1 document is byte-exact (11 top-level keys, "
               "providers sub-object, fixed field order)");
    TEST_CHECK(json.size() <= kTelemetryMaxPayloadBytes,
               "payload: the document stays inside the 1024 B collector cap");
    TEST_CHECK(kTelemetrySchemaVersion == 1 && std::string(kTelemetryAppId) == "emebala-chat",
               "payload: schema 1, app emebala-chat");

    // Free-form value sanitization: version and date can never inject JSON.
    {
        TelemetryPayloadInput bad = in;
        bad.app_ver = "0.10.14\"},{\"inject\":1";
        bad.utc_date = "2026-13-40";
        const std::string out = BuildTelemetryPayload(bad);
        TEST_CHECK(out.find("\"app_ver\":\"unknown\"") != std::string::npos,
                   "payload: app_ver outside [0-9A-Za-z._-] becomes unknown");
        TEST_CHECK(out.find("\"utc_date\":\"1970-01-01\"") != std::string::npos,
                   "payload: an invalid utc_date degrades to the epoch date");
        TEST_CHECK(out.find("inject") == std::string::npos,
                   "payload: a hostile app_ver cannot reach the document");
        TEST_CHECK(IsValidTelemetryUtcDate("2026-12-26") &&
                       !IsValidTelemetryUtcDate("2026-13-26") &&
                       !IsValidTelemetryUtcDate("2026-12-32") &&
                       !IsValidTelemetryUtcDate("2026-12-2") &&
                       !IsValidTelemetryUtcDate("20261226") &&
                       !IsValidTelemetryUtcDate("2026-1a-26"),
                   "payload: IsValidTelemetryUtcDate grammar is strict");
    }

    // Allowlist of JSON keys: every key emitted is one of the schema keys.
    {
        const char* const allowed_keys[] = {
            "schema", "app", "app_ver", "utc_date", "os_family", "gpu_class",
            "engine_mode", "providers", "local_builtin", "user_gguf", "google",
            "openai_compat", "builtin_model", "user_gguf_bucket",
            "openai_provider_class"};
        bool keys_ok = true;
        for (std::size_t i = 0; i < json.size(); ++i) {
            if (json[i] != '"') continue;
            const std::size_t close = json.find('"', i + 1);
            if (close == std::string::npos) break;
            if (close + 1 < json.size() && json[close + 1] == ':') {
                const std::string key = json.substr(i + 1, close - i - 1);
                bool allowed = false;
                for (const char* k : allowed_keys) {
                    if (key == k) allowed = true;
                }
                if (!allowed) keys_ok = false;
            }
            i = close;
        }
        TEST_CHECK(keys_ok, "payload: only allowlisted schema keys are ever emitted");
    }
    // HARD BAN key names never appear as keys.
    {
        const char* const banned[] = {
            "user_id", "email", "jwt", "install_id", "machine_guid", "mac",
            "hostname", "username", "sid", "ip", "text", "language",
            "language_pair", "window_title", "process_name", "count",
            "model_path", "files", "user_model_id", "base_url", "api_key",
            "key", "model", "custom"};
        bool none_banned = true;
        for (const char* b : banned) {
            const std::string needle = std::string("\"") + b + "\":";
            if (json.find(needle) != std::string::npos) none_banned = false;
        }
        TEST_CHECK(none_banned, "payload: no HARD BAN identifier is a JSON key");
    }

    // Hostile config values never reach the wire (collector pin).
    {
        AppConfig cfg;
        cfg.engine_type = "user_gguf";
        cfg.user_model_id = "model_secret_ABC123";
        cfg.openai.base_url = "https://secret-host.internal/v1?token=jwt_ABC";
        cfg.openai.model = "azure-deployment-secret-7";
        cfg.openai.api_key_dpapi = "dpapi_secret_blob";
        cfg.model_path = "C:\\Users\\alice\\secret.gguf";
        cfg.hotkey_toggle = "secret_hotkey";
        const BuiltinModelIdentity identity; // Unknown
        const std::string out = BuildTelemetryPayload(
            CollectTelemetryPayloadInput(cfg, identity));
        TEST_CHECK(out.find("secret") == std::string::npos &&
                       out.find("alice") == std::string::npos &&
                       out.find("model_secret") == std::string::npos &&
                       out.find("jwt_ABC") == std::string::npos &&
                       out.find("azure") == std::string::npos &&
                       out.find("dpapi") == std::string::npos &&
                       out.find("secret-host") == std::string::npos,
                   "payload: user_model_id / base_url / model / key / model_path "
                   "never leak into the built document");
        TEST_CHECK(out.find("\"user_gguf_bucket\":\"custom_unknown\"") != std::string::npos &&
                       out.find("\"openai_provider_class\":\"other_https\"") != std::string::npos,
                   "payload: user GGUF bucket and OpenAI class derive to safe enums");
        TEST_CHECK(out.size() <= kTelemetryMaxPayloadBytes,
                   "payload: collected hostile-config document stays under 1024 B");
    }

    // ONE captured UTC date override (remediation P1-2): the collector uses the
    // caller's captured date; an invalid override falls back to the clock.
    {
        AppConfig cfg;
        const BuiltinModelIdentity identity;
        const std::string captured =
            BuildTelemetryPayload(CollectTelemetryPayloadInput(cfg, identity, "2026-12-26"));
        TEST_CHECK(captured.find("\"utc_date\":\"2026-12-26\"") != std::string::npos,
                   "payload: CollectTelemetryPayloadInput uses the captured UTC date");
        const std::string fallback =
            BuildTelemetryPayload(CollectTelemetryPayloadInput(cfg, identity, "2026-13-40"));
        TEST_CHECK(fallback.find("\"utc_date\":\"2026-13-40\"") == std::string::npos &&
                       fallback.find("\"utc_date\":\"1970-01-01\"") == std::string::npos &&
                       fallback.find("\"utc_date\":\"20") != std::string::npos,
                   "payload: an invalid date override falls back to the system clock date");
    }

    // Schema hash + canonical document (compile-time constant == computed hash).
    {
        const std::string hash = TelemetrySchemaHashHex();
        bool hex = hash.size() == 64;
        for (const char ch : hash) {
            if (!((ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'f'))) hex = false;
        }
        TEST_CHECK(hex, "payload: telemetry_schema_hash is 64 lowercase hex chars");
        TEST_CHECK(hash == TelemetrySchemaHashHex(),
                   "payload: schema hash is deterministic");
        TEST_CHECK(hash == kTelemetrySchemaHash,
                   "payload: the compile-time kTelemetrySchemaHash equals the computed hash");
        const std::string doc = CanonicalTelemetrySchemaDocument();
        TEST_CHECK(doc.find("hy-mt3-1.8b-q8_0") != std::string::npos &&
                       doc.find("google_gemini_compat") != std::string::npos &&
                       doc.find("custom_gt_5gb") != std::string::npos,
                   "payload: canonical schema document names every allowlisted enum");
    }

    // Enum token coverage (every wire token is a non-empty lowercase token).
    {
        const TelemetryOsFamily os_values[] = {TelemetryOsFamily::Win10,
                                               TelemetryOsFamily::Win11,
                                               TelemetryOsFamily::Other};
        bool ok = true;
        for (TelemetryOsFamily v : os_values) {
            const std::string t = TelemetryOsFamilyName(v);
            if (t.empty()) ok = false;
            for (char c : t) {
                if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_')) ok = false;
            }
        }
        const std::string gpu_names = std::string(TelemetryGpuClassName(TelemetryGpuClass::CudaUsed)) +
            TelemetryGpuClassName(TelemetryGpuClass::VulkanUsed) +
            TelemetryGpuClassName(TelemetryGpuClass::CpuOnly) +
            TelemetryGpuClassName(TelemetryGpuClass::Unknown);
        TEST_CHECK(ok && gpu_names == "cuda_usedvulkan_usedcpu_onlyunknown",
                   "payload: enum wire tokens match the blueprint spelling");
        TEST_CHECK(std::string(TelemetryEngineModeName(TelemetryEngineMode::UserGguf)) ==
                           "user_gguf" &&
                       std::string(TelemetryBuiltinModelName(TelemetryBuiltinModel::HyMt3)) ==
                           "hy-mt3-1.8b-q8_0" &&
                       std::string(TelemetryBuiltinModelName(TelemetryBuiltinModel::HyMt2)) ==
                           "hy-mt2-1.8b-q8_0" &&
                       std::string(TelemetryUserGgufBucketName(
                           TelemetryUserGgufBucket::Gb2To5)) == "custom_2_5gb" &&
                       std::string(TelemetryOpenAiClassName(
                           TelemetryOpenAiClass::GoogleGeminiCompat)) ==
                           "google_gemini_compat",
                   "payload: engine / builtin / bucket / openai tokens match §4.3");
    }

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] telemetry payload builder completed." << std::endl;
    } else {
        std::cout << "[FAIL] telemetry payload builder: "
                  << (g_failed_count - failures_before) << " check(s) failed." << std::endl;
    }
}

// (3) pure classifiers -------------------------------------------------------
void TestTelemetryClassification() {
    std::cout << "[RUN] Testing telemetry classifiers..." << std::endl;
    const int failures_before = g_failed_count;

    TEST_CHECK(ClassifyOpenAiProviderUrl("") == TelemetryOpenAiClass::None &&
                   ClassifyOpenAiProviderUrl("ftp://example.com") == TelemetryOpenAiClass::None &&
                   ClassifyOpenAiProviderUrl("not a url") == TelemetryOpenAiClass::None &&
                   ClassifyOpenAiProviderUrl("https://") == TelemetryOpenAiClass::None,
               "classify: empty / invalid URLs map to none");
    TEST_CHECK(ClassifyOpenAiProviderUrl("https://api.openai.com/v1") ==
                   TelemetryOpenAiClass::OpenAiOfficial &&
                   ClassifyOpenAiProviderUrl("https://API.OPENAI.COM") ==
                       TelemetryOpenAiClass::OpenAiOfficial &&
                   ClassifyOpenAiProviderUrl("https://user:pw@api.openai.com/v1") ==
                       TelemetryOpenAiClass::OpenAiOfficial,
               "classify: api.openai.com -> openai_official (case + userinfo tolerated)");
    TEST_CHECK(ClassifyOpenAiProviderUrl("https://api.anthropic.com") ==
                   TelemetryOpenAiClass::AnthropicCompat &&
                   ClassifyOpenAiProviderUrl("https://generativelanguage.googleapis.com/v1beta") ==
                       TelemetryOpenAiClass::GoogleGeminiCompat &&
                   ClassifyOpenAiProviderUrl("https://openrouter.ai/api/v1") ==
                       TelemetryOpenAiClass::OpenRouter,
               "classify: anthropic / gemini / openrouter hosts");
    TEST_CHECK(ClassifyOpenAiProviderUrl("http://localhost:11434/v1") ==
                   TelemetryOpenAiClass::LocalLoopback &&
                   ClassifyOpenAiProviderUrl("http://127.0.0.1:8080/v1") ==
                       TelemetryOpenAiClass::LocalLoopback &&
                   ClassifyOpenAiProviderUrl("http://[::1]:8080/v1") ==
                       TelemetryOpenAiClass::LocalLoopback &&
                   ClassifyOpenAiProviderUrl("https://evil.example@127.0.0.1/v1") ==
                       TelemetryOpenAiClass::LocalLoopback,
               "classify: loopback hosts -> local_loopback (last-@ userinfo stripped)");
    // 127.0.0.0/8 ONLY for a real dotted-quad (qwen P3 remediation): a hostname
    // starting with "127." or an out-of-range octet is NOT loopback.
    TEST_CHECK(ClassifyOpenAiProviderUrl("http://127.255.0.1") ==
                   TelemetryOpenAiClass::LocalLoopback &&
                   ClassifyOpenAiProviderUrl("https://127.0.0.1.evil.example/v1") ==
                       TelemetryOpenAiClass::OtherHttps &&
                   ClassifyOpenAiProviderUrl("https://127.evil.com/v1") ==
                       TelemetryOpenAiClass::OtherHttps &&
                   ClassifyOpenAiProviderUrl("https://127.999.0.1/v1") ==
                       TelemetryOpenAiClass::OtherHttps &&
                   ClassifyOpenAiProviderUrl("https://127.1/v1") ==
                       TelemetryOpenAiClass::OtherHttps &&
                   ClassifyOpenAiProviderUrl("https://127.0.0.256/v1") ==
                       TelemetryOpenAiClass::OtherHttps,
               "classify: 127. loopback requires four valid octets (127.0.0.0/8 only)");
    TEST_CHECK(ClassifyOpenAiProviderUrl("https://my-vllm.internal/v1") ==
                   TelemetryOpenAiClass::OtherHttps &&
                   ClassifyOpenAiProviderUrl("http://10.0.0.5:8000") ==
                       TelemetryOpenAiClass::OtherHttp,
               "classify: other hosts -> other_https / other_http");

    TEST_CHECK(ClassifyUserGgufSizeBytes(false, 0) == TelemetryUserGgufBucket::UnknownBucket &&
                   ClassifyUserGgufSizeBytes(true, 0) == TelemetryUserGgufBucket::UnknownBucket &&
                   ClassifyUserGgufSizeBytes(true, kUserGgufLt2GbBytes - 1) ==
                       TelemetryUserGgufBucket::Lt2Gb &&
                   ClassifyUserGgufSizeBytes(true, kUserGgufLt2GbBytes) ==
                       TelemetryUserGgufBucket::Gb2To5 &&
                   ClassifyUserGgufSizeBytes(true, kUserGgufGt5GbBytes) ==
                       TelemetryUserGgufBucket::Gb2To5 &&
                   ClassifyUserGgufSizeBytes(true, kUserGgufGt5GbBytes + 1) ==
                       TelemetryUserGgufBucket::Gt5Gb,
               "classify: GGUF size buckets (unknown / <2 / 2..5 / >5 GiB)");

    {
        BuiltinModelIdentity id;
        id.status = BuiltinModelIdentityStatus::kOfficialStemKnown;
        id.official_stem = enginehost::kBuiltinCanonicalStem;
        TEST_CHECK(ClassifyBuiltinModelIdentity(id) == TelemetryBuiltinModel::HyMt3,
                   "classify: canonical official stem -> hy-mt3-1.8b-q8_0");
        id.official_stem = enginehost::kBuiltinLegacyStem;
        TEST_CHECK(ClassifyBuiltinModelIdentity(id) == TelemetryBuiltinModel::HyMt2,
                   "classify: legacy official stem -> hy-mt2-1.8b-q8_0");
        id.official_stem = "Custom-7B";
        TEST_CHECK(ClassifyBuiltinModelIdentity(id) == TelemetryBuiltinModel::Unknown,
                   "classify: an unexpected stem is never serialized (builtin-unknown)");
        id.status = BuiltinModelIdentityStatus::kFamilyOnly;
        id.official_stem.clear();
        TEST_CHECK(ClassifyBuiltinModelIdentity(id) == TelemetryBuiltinModel::FamilyOnly &&
                       ClassifyBuiltinModelIdentity(BuiltinModelIdentity{}) ==
                           TelemetryBuiltinModel::Unknown,
                   "classify: family-only and unknown states map to their enums");
        id.status = BuiltinModelIdentityStatus::kAbsent;
        TEST_CHECK(ClassifyBuiltinModelIdentity(id) == TelemetryBuiltinModel::Absent,
                   "classify: absent maps to builtin-absent");
    }

    TEST_CHECK(ParseTelemetryEngineMode("auto") == TelemetryEngineMode::Auto &&
                   ParseTelemetryEngineMode("local") == TelemetryEngineMode::Local &&
                   ParseTelemetryEngineMode("google") == TelemetryEngineMode::Google &&
                   ParseTelemetryEngineMode("openai") == TelemetryEngineMode::OpenAi &&
                   ParseTelemetryEngineMode("user_gguf") == TelemetryEngineMode::UserGguf &&
                   ParseTelemetryEngineMode("bogus") == TelemetryEngineMode::Auto,
               "classify: engine mode allowlist (unknown -> auto)");

    using O = TelemetryGpuOverride;
    TEST_CHECK(ClassifyTelemetryGpuClass(O::ForceCpu, true, 8ull << 30, true, true) ==
                   TelemetryGpuClass::CpuOnly,
               "gpu: EMEBALA_MT_GPU=0 forces cpu_only");
    TEST_CHECK(ClassifyTelemetryGpuClass(O::Auto, false, 0, true, false) ==
                   TelemetryGpuClass::Unknown,
               "gpu: DXGI failure -> unknown");
    TEST_CHECK(ClassifyTelemetryGpuClass(O::Auto, true, 1ull << 30, true, true) ==
                   TelemetryGpuClass::CpuOnly,
               "gpu: below the 1.5 GiB floor -> cpu_only");
    TEST_CHECK(ClassifyTelemetryGpuClass(O::Auto, true, 2ull << 30, true, true) ==
                   TelemetryGpuClass::CudaUsed &&
                   ClassifyTelemetryGpuClass(O::Auto, true, 2ull << 30, false, true) ==
                       TelemetryGpuClass::VulkanUsed &&
                   ClassifyTelemetryGpuClass(O::Auto, true, 2ull << 30, false, false) ==
                       TelemetryGpuClass::CpuOnly,
               "gpu: above the floor -> cuda_used > vulkan_used > cpu_only priority");
    TEST_CHECK(ClassifyTelemetryGpuClass(O::ForceGpu, false, 0, true, false) ==
                   TelemetryGpuClass::CudaUsed,
               "gpu: forced GPU still classifies the backend");

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] telemetry classifiers completed." << std::endl;
    } else {
        std::cout << "[FAIL] telemetry classifiers: "
                  << (g_failed_count - failures_before) << " check(s) failed." << std::endl;
    }
}

// 270101 W1R-DRIFT-15: compiled shared-token request header -----------------
void TestTelemetryTokenHeader() {
    std::cout << "[RUN] Testing telemetry shared-token request header..."
              << std::endl;
    const int failures_before = g_failed_count;
    const std::wstring base_headers =
        L"Content-Type: application/json\r\nAccept: application/json\r\n";
    const std::wstring token(EMEBALA_TELEMETRY_TOKEN);
    const std::wstring headers = BuildTelemetryRequestHeaders(EMEBALA_TELEMETRY_TOKEN);

    if (token.empty()) {
        TEST_CHECK(headers == base_headers,
                   "270101 W1R-DRIFT-15: an empty compiled token omits the header");
    } else {
        const std::wstring expected =
            base_headers + L"x-emebala-token: " + token + L"\r\n";
        TEST_CHECK(headers == expected,
                   "270101 W1R-DRIFT-15: the header carries exactly the compiled token");
    }
    TEST_CHECK(BuildTelemetryRequestHeaders(L"") == base_headers,
               "270101 W1R-DRIFT-15: an empty token argument omits the header");
    TEST_CHECK(BuildTelemetryRequestHeaders(nullptr) == base_headers,
               "270101 W1R-DRIFT-15: a null token argument omits the header");

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] telemetry shared-token request header completed."
                  << std::endl;
    } else {
        std::cout << "[FAIL] telemetry shared-token request header: "
                  << (g_failed_count - failures_before) << " check(s) failed."
                  << std::endl;
    }
}

// (4) consent state machine + prompt latch + write/stamp/record helpers ------
void TestTelemetryConsentStateMachine() {
    std::cout << "[RUN] Testing telemetry consent state machine + prompt latch..." << std::endl;
    const int failures_before = g_failed_count;

    TEST_CHECK(std::string(TelemetryConsentToken(TelemetryConsent::Unset)) == "unset" &&
                   std::string(TelemetryConsentToken(TelemetryConsent::Granted)) == "granted" &&
                   std::string(TelemetryConsentToken(TelemetryConsent::Declined)) == "declined" &&
                   ParseTelemetryConsent("granted") == TelemetryConsent::Granted &&
                   ParseTelemetryConsent("declined") == TelemetryConsent::Declined &&
                   ParseTelemetryConsent("unset") == TelemetryConsent::Unset &&
                   ParseTelemetryConsent("true") == TelemetryConsent::Unset &&
                   ParseTelemetryConsent("") == TelemetryConsent::Unset,
               "consent: string tokens only (a bool never coerces to granted)");

    TEST_CHECK(EffectiveTelemetryConsent("granted", 1) == TelemetryConsent::Granted &&
                   EffectiveTelemetryConsent("declined", 1) == TelemetryConsent::Declined &&
                   EffectiveTelemetryConsent("granted", 2) == TelemetryConsent::Unset &&
                   EffectiveTelemetryConsent("declined", 0) == TelemetryConsent::Unset,
               "consent: a schema-version mismatch resets the effective consent to unset");

    // One-time modal trigger (remediation P1-1).
    TEST_CHECK(DecideTelemetryConsentModal(true, TelemetryConsent::Unset, false) ==
                   TelemetryModalDecision::SkipFreshInstall,
               "modal: fresh install (privacy notice fired this run) skips the modal");
    TEST_CHECK(DecideTelemetryConsentModal(false, TelemetryConsent::Unset, false) ==
                   TelemetryModalDecision::Show,
               "modal: post-upgrade unset consent shows the modal once");
    TEST_CHECK(DecideTelemetryConsentModal(false, TelemetryConsent::Unset, true) ==
                   TelemetryModalDecision::SkipPrompted,
               "modal: a persisted prompt latch suppresses a restart-mid-modal re-show");
    TEST_CHECK(DecideTelemetryConsentModal(false, TelemetryConsent::Granted, false) ==
                       TelemetryModalDecision::SkipDecided &&
                   DecideTelemetryConsentModal(false, TelemetryConsent::Declined, true) ==
                       TelemetryModalDecision::SkipDecided,
               "modal: an existing grant/decline never re-prompts");

    // Restart-mid-modal simulation: latch persisted before the modal; a restart
    // loads a config with consent still "unset" + latch true -> no second modal.
    {
        std::error_code ec;
        const std::filesystem::path base =
            std::filesystem::temp_directory_path() /
            ("emebala_telemetry_latch_" + std::to_string(::GetCurrentProcessId()));
        std::filesystem::create_directories(base, ec);
        const std::filesystem::path cfg = base / "config.json";
        {
            AppConfig run1;
            run1.SetTelemetrySchemaVersion(kTelemetrySchemaVersion);
            TEST_CHECK(DecideTelemetryConsentModal(false,
                           EffectiveTelemetryConsent(run1.GetSnapshot().telemetry_consent,
                                                    run1.GetSnapshot().telemetry_schema_version),
                           run1.GetSnapshot().telemetry_prompt_shown) ==
                           TelemetryModalDecision::Show,
                       "latch: first post-upgrade run is due to show the modal");
            run1.SetTelemetryPromptShown(true); // latch BEFORE showing
            TEST_CHECK(run1.SaveToFile(cfg), "latch: prompt latch persists before the modal");
            TEST_CHECK(run1.GetSnapshot().telemetry_consent == "unset",
                       "latch: consent stays unset until an explicit click");
        }
        // Simulated restart mid-modal (no choice was made).
        AppConfig run2;
        TEST_CHECK(run2.LoadFromFile(cfg), "latch: restart reloads the config");
        const auto snap = run2.GetSnapshot();
        TEST_CHECK(snap.telemetry_prompt_shown && snap.telemetry_consent == "unset",
                   "latch: restart sees the latch, not a consent");
        TEST_CHECK(DecideTelemetryConsentModal(
                       false, EffectiveTelemetryConsent(snap.telemetry_consent,
                                                        snap.telemetry_schema_version),
                       snap.telemetry_prompt_shown) == TelemetryModalDecision::SkipPrompted,
                   "latch: a restart between show and choice shows NO second modal");
        std::filesystem::remove(cfg, ec);
        std::filesystem::remove(base, ec);
    }

    const TelemetryConsentRecord rec =
        MakeTelemetryConsentRecord(TelemetryConsent::Granted, "2026-12-26T01:02:03Z");
    TEST_CHECK(rec.consent == "granted" &&
                   rec.consent_at_utc == "2026-12-26T01:02:03Z" &&
                   rec.policy_version == kTelemetryPolicyVersion &&
                   rec.schema_version == kTelemetrySchemaVersion &&
                   rec.schema_hash == kTelemetrySchemaHash && rec.schema_hash.size() == 64,
               "consent: the D1 consent record carries consent + timestamp + policy + schema hash");
    const TelemetryConsentRecord dec =
        MakeTelemetryConsentRecord(TelemetryConsent::Declined, "2026-12-26T01:02:03Z");
    TEST_CHECK(dec.consent == "declined",
               "consent: a decline is recorded as its own token");

    // Rate-cap / send decision table (uses the ATTEMPT-day cap date).
    TEST_CHECK(!DecideTelemetrySend(TelemetryConsent::Unset, 1, "", "2026-12-26", false).should_send,
               "decide: unset -> 0 sends");
    TEST_CHECK(!DecideTelemetrySend(TelemetryConsent::Declined, 1, "", "2026-12-26", false).should_send,
               "decide: declined -> 0 sends");
    TEST_CHECK(!DecideTelemetrySend(TelemetryConsent::Granted, 2, "", "2026-12-26", false).should_send,
               "decide: schema mismatch -> 0 sends");
    TEST_CHECK(!DecideTelemetrySend(TelemetryConsent::Granted, 1, "2026-12-26", "2026-12-26", false).should_send,
               "decide: already attempted today -> rate capped (max 1 ping / UTC day)");
    TEST_CHECK(!DecideTelemetrySend(TelemetryConsent::Granted, 1, "", "2026-12-26", true).should_send,
               "decide: this process already attempted today -> 0 sends");
    TEST_CHECK(!DecideTelemetrySend(TelemetryConsent::Granted, 1, "", "bad-date", false).should_send,
               "decide: an invalid UTC date never sends");
    TEST_CHECK(DecideTelemetrySend(TelemetryConsent::Granted, 1, "2026-12-25", "2026-12-26", false).should_send,
               "decide: granted + yesterday + new day -> exactly one ping due");
    TEST_CHECK(DecideTelemetrySend(TelemetryConsent::Granted, 1, "", "2026-12-26", false).should_send,
               "decide: granted + never attempted -> one ping due");

    // Shared writer: attempt cap advances, last-sent ONLY via RecordTelemetrySendSuccess.
    {
        SetRuntimeTelemetryConsent(TelemetryConsent::Unset);
        AppConfig c;
        const TelemetryConsentWriteOutcome w = WriteTelemetryConsentToConfig(
            c, TelemetryConsent::Granted, "2026-12-26T01:02:03Z", "2026-12-26", true);
        TEST_CHECK(w.granted && w.send_due && w.send_utc_date == "2026-12-26",
                   "write: granting on a fresh day is due with the captured date");
        const auto snap = c.GetSnapshot();
        TEST_CHECK(RuntimeTelemetryConsent() == TelemetryConsent::Granted &&
                       snap.telemetry_consent == "granted" &&
                       snap.telemetry_consent_at_utc == "2026-12-26T01:02:03Z" &&
                       snap.telemetry_policy_version == kTelemetryPolicyVersion &&
                       snap.telemetry_schema_hash == kTelemetrySchemaHash &&
                       snap.telemetry_last_attempt_utc_date == "2026-12-26" &&
                       snap.telemetry_last_sent_utc_date.empty(),
                   "write: record + attempt cap written; last-sent stays empty until a 2xx");
        const TelemetryConsentWriteOutcome w2 = WriteTelemetryConsentToConfig(
            c, TelemetryConsent::Granted, "2026-12-26T02:00:00Z", "2026-12-26", true);
        TEST_CHECK(w2.granted && !w2.send_due,
                   "write: the same captured UTC day is rate capped");
        const TelemetryConsentWriteOutcome w3 = WriteTelemetryConsentToConfig(
            c, TelemetryConsent::Granted, "2026-12-27T00:00:01Z", "2026-12-27", true);
        TEST_CHECK(w3.send_due && w3.send_utc_date == "2026-12-27" &&
                       c.GetSnapshot().telemetry_last_attempt_utc_date == "2026-12-27",
                   "write: the next captured UTC day allows one more attempt");
        RecordTelemetrySendSuccess(c, "2026-12-27");
        TEST_CHECK(c.GetSnapshot().telemetry_last_sent_utc_date == "2026-12-27",
                   "record: a confirmed 2xx sets last-sent to the captured date");
        const TelemetryConsentWriteOutcome w4 = WriteTelemetryConsentToConfig(
            c, TelemetryConsent::Declined, "2026-12-27T03:00:00Z", "2026-12-27", true);
        TEST_CHECK(!w4.granted && !w4.send_due &&
                       RuntimeTelemetryConsent() == TelemetryConsent::Declined &&
                       c.GetSnapshot().telemetry_consent == "declined",
                   "write: a decline records the decision and closes the gate");
    }
    // Already-granted stamp helper.
    {
        AppConfig s;
        s.SetTelemetryConsentRecord("granted", 1, "2026-12-26T01:02:03Z",
                                    kTelemetryPolicyVersion, kTelemetrySchemaHash);
        TEST_CHECK(StampTelemetryAttemptForToday(s, "2026-12-26") &&
                       s.GetSnapshot().telemetry_last_attempt_utc_date == "2026-12-26",
                   "stamp: a due granted day stamps the attempt cap only");
        TEST_CHECK(s.GetSnapshot().telemetry_last_sent_utc_date.empty(),
                   "stamp: last-sent is never touched");
        TEST_CHECK(!StampTelemetryAttemptForToday(s, "2026-12-26"),
                   "stamp: the same captured day is already capped");
        TEST_CHECK(StampTelemetryAttemptForToday(s, "2026-12-27"),
                   "stamp: the next captured day is due again");
        AppConfig declined;
        declined.SetTelemetryConsentRecord("declined", 1, "2026-12-26T01:02:03Z",
                                           kTelemetryPolicyVersion, kTelemetrySchemaHash);
        TEST_CHECK(!StampTelemetryAttemptForToday(declined, "2026-12-26"),
                   "stamp: a declined config never stamps or sends");
        SetRuntimeTelemetryConsent(TelemetryConsent::Unset);
    }

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] telemetry consent state machine completed." << std::endl;
    } else {
        std::cout << "[FAIL] telemetry consent state machine: "
                  << (g_failed_count - failures_before) << " check(s) failed." << std::endl;
    }
}

// (5) counting transport seam + deadline + service + persist -----------------
void TestTelemetryCountingTransport() {
    std::cout << "[RUN] Testing telemetry counting transport seam + service..." << std::endl;
    const int failures_before = g_failed_count;

    CountingTransport fake;
    const TelemetryPayloadInput in = telemetry_test_detail::FixedPayloadInput();
    const std::string expected = BuildTelemetryPayload(in);

    // 0 sends when unset / declined.
    {
        const TelemetryAttemptResult r1 =
            RunTelemetryAttempt(fake, TelemetryConsent::Unset, 1, "", "2026-12-26", false, in);
        const TelemetryAttemptResult r2 =
            RunTelemetryAttempt(fake, TelemetryConsent::Declined, 1, "", "2026-12-26", false, in);
        TEST_CHECK(!r1.sent && !r2.sent && fake.Calls() == 0,
                   "transport: unset and declined produce 0 sends");
    }
    // Schema mismatch / rate cap / attempted -> 0 sends.
    {
        TEST_CHECK(!RunTelemetryAttempt(fake, TelemetryConsent::Granted, 2, "", "2026-12-26",
                                        false, in).sent &&
                       !RunTelemetryAttempt(fake, TelemetryConsent::Granted, 1, "2026-12-26",
                                            "2026-12-26", false, in).sent &&
                       !RunTelemetryAttempt(fake, TelemetryConsent::Granted, 1, "", "2026-12-26",
                                            true, in).sent &&
                       fake.Calls() == 0,
                   "transport: schema mismatch / same-day / already-attempted produce 0 sends");
    }
    // Granted on a due day -> exactly 1 send with the exact preview bytes.
    {
        fake.Reset(200);
        const TelemetryAttemptResult r = RunTelemetryAttempt(
            fake, TelemetryConsent::Granted, 1, "2026-12-25", "2026-12-26", false, in);
        TEST_CHECK(r.sent && r.ok && r.http_status == 200 && fake.Calls() == 1,
                   "transport: granted on a due day -> exactly 1 send");
        TEST_CHECK(fake.LastBody() == expected,
                   "transport: the wire body is byte-identical to BuildTelemetryPayload "
                   "(preview == sender, single source of truth)");
    }
    // 429 / 503 / transport failure: fail-silent, ONE call, zero retry.
    for (const int status : {429, 500, 503, 0}) {
        fake.Reset(status);
        const TelemetryAttemptResult r = RunTelemetryAttempt(
            fake, TelemetryConsent::Granted, 1, "", "2026-12-26", false, in);
        TEST_CHECK(r.sent && !r.ok && r.http_status == status && fake.Calls() == 1,
                   "transport: 429/5xx/transport failure is fail-silent with exactly one "
                   "attempt (no retry storm)");
    }

    // Truthful last-sent: a 503 advances the attempt cap only; a 200 sets it.
    {
        SetRuntimeTelemetryConsent(TelemetryConsent::Unset);
        AppConfig c;
        // Decision-time cap captured BEFORE the attempt stamp (the writer
        // makes the due decision against the previous cap, then stamps it).
        const std::string cap_before = c.GetSnapshot().telemetry_last_attempt_utc_date;
        WriteTelemetryConsentToConfig(c, TelemetryConsent::Granted,
                                      "2026-12-26T01:02:03Z", "2026-12-26", true);
        TEST_CHECK(c.GetSnapshot().telemetry_last_attempt_utc_date == "2026-12-26",
                   "503 setup: the attempt-day cap was stamped before the send");
        fake.Reset(503);
        const TelemetryAttemptResult failed = RunTelemetryAttempt(
            fake, TelemetryConsent::Granted, 1, cap_before, "2026-12-26", false, in);
        TEST_CHECK(failed.sent && !failed.ok && fake.Calls() == 1,
                   "503: one attempt made, failed silently");
        TEST_CHECK(c.GetSnapshot().telemetry_last_sent_utc_date.empty(),
                   "503: telemetry_last_sent_utc_date does NOT advance");
        TEST_CHECK(c.GetSnapshot().telemetry_last_attempt_utc_date == "2026-12-26" &&
                       !DecideTelemetrySend(TelemetryConsent::Granted, 1,
                                            c.GetSnapshot().telemetry_last_attempt_utc_date,
                                            "2026-12-26", false).should_send,
                   "503: the attempt-day cap advanced and blocks a second attempt today");
        AppConfig c2;
        const std::string cap_before2 = c2.GetSnapshot().telemetry_last_attempt_utc_date;
        WriteTelemetryConsentToConfig(c2, TelemetryConsent::Granted,
                                      "2026-12-26T01:02:03Z", "2026-12-26", true);
        fake.Reset(200);
        const TelemetryAttemptResult ok = RunTelemetryAttempt(
            fake, TelemetryConsent::Granted, 1, cap_before2, "2026-12-26", false, in);
        TEST_CHECK(ok.sent && ok.ok, "200: the attempt succeeded");
        RecordTelemetrySendSuccess(c2, "2026-12-26");
        TEST_CHECK(c2.GetSnapshot().telemetry_last_sent_utc_date == "2026-12-26",
                   "200: last-sent becomes the captured date");
    }

    // Midnight-crossing simulation: ONE captured date threads decision,
    // persistence, payload and sender (remediation P1-2).
    {
        SetRuntimeTelemetryConsent(TelemetryConsent::Unset);
        AppConfig c;
        const BuiltinModelIdentity identity;
        const std::string captured = "2026-12-26";
        const TelemetryPayloadInput collected =
            CollectTelemetryPayloadInput(c, identity, captured);
        const std::string cap_before = c.GetSnapshot().telemetry_last_attempt_utc_date;
        const TelemetryConsentWriteOutcome w = WriteTelemetryConsentToConfig(
            c, TelemetryConsent::Granted, "2026-12-26T23:59:59Z", captured, true);
        TEST_CHECK(w.send_due && w.send_utc_date == captured &&
                       c.GetSnapshot().telemetry_last_attempt_utc_date == captured,
                   "rollover: persistence stamps the ONE captured date");
        fake.Reset(200);
        const TelemetryAttemptResult r = RunTelemetryAttempt(
            fake, TelemetryConsent::Granted, 1, cap_before, captured, false, collected);
        TEST_CHECK(r.sent && r.ok &&
                       fake.LastBody().find("\"utc_date\":\"2026-12-26\"") != std::string::npos,
                   "rollover: the sender transmits the captured date (not a fresh clock read)");
        RecordTelemetrySendSuccess(c, captured);
        TEST_CHECK(c.GetSnapshot().telemetry_last_sent_utc_date == "2026-12-26",
                   "rollover: last-sent is the captured date");
        TEST_CHECK(!DecideTelemetrySend(TelemetryConsent::Granted, 1,
                                        c.GetSnapshot().telemetry_last_attempt_utc_date,
                                        captured, false).should_send,
                   "rollover: the cap holds for the captured day");
        TEST_CHECK(DecideTelemetrySend(TelemetryConsent::Granted, 1,
                                       c.GetSnapshot().telemetry_last_attempt_utc_date,
                                       "2026-12-27", false).should_send,
                   "rollover: the next UTC day is eligible again");
    }

    // Absolute 5 s wire deadline: a trickle beyond the budget is aborted, the
    // attempt is counted, and last-sent stays empty (remediation P1-4).
    {
        telemetry_test_detail::TrickleTransport trickle;
        SetRuntimeTelemetryConsent(TelemetryConsent::Unset);
        AppConfig c;
        const std::string cap_before = c.GetSnapshot().telemetry_last_attempt_utc_date;
        WriteTelemetryConsentToConfig(c, TelemetryConsent::Granted,
                                      "2026-12-26T01:00:00Z", "2026-12-26", true);
        const auto t0 = std::chrono::steady_clock::now();
        const TelemetryAttemptResult r = RunTelemetryAttempt(
            trickle, TelemetryConsent::Granted, 1, cap_before, "2026-12-26", false, in,
            /*deadline_ms=*/120);
        const auto elapsed_ms =
            std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::steady_clock::now() - t0)
                .count();
        volatile int deadline_ms_value = kTelemetryWireDeadlineMs;
        TEST_CHECK(deadline_ms_value == 5000,
                   "deadline: the production wire deadline is 5000 ms");
        TEST_CHECK(trickle.calls() == 1 && r.sent && !r.ok && r.reason == "timeout",
                   "deadline: a trickle beyond the deadline is aborted and counted as one attempt");
        TEST_CHECK(elapsed_ms >= 100 && elapsed_ms < 3000,
                   "deadline: the watchdog fires at the deadline (not after the trickle)");
        TEST_CHECK(c.GetSnapshot().telemetry_last_attempt_utc_date == "2026-12-26" &&
                       c.GetSnapshot().telemetry_last_sent_utc_date.empty(),
                   "deadline: attempt cap advanced, last-sent stays empty");
    }

    // Background service: gate + once-per-day + completion callback +
    // withdrawal re-arm race (remediation P2-6).
    {
        TelemetryService& svc = TelemetryService::Instance();
        svc.ResetForTest();
        fake.Reset(204);
        svc.SetTransportForTest(&fake);
        std::string cb_date;
        int cb_calls = 0;
        bool cb_ok = false;
        svc.SetCompletionCallback([&](const std::string& date, bool ok) {
            cb_date = date;
            cb_ok = ok;
            ++cb_calls;
        });
        SetRuntimeTelemetryConsent(TelemetryConsent::Unset);
        TEST_CHECK(!svc.StartSendAsync(in, "2026-12-26") && fake.Calls() == 0,
                   "service: unset runtime gate -> StartSendAsync refuses");
        SetRuntimeTelemetryConsent(TelemetryConsent::Declined);
        TEST_CHECK(!svc.StartSendAsync(in, "2026-12-26") && fake.Calls() == 0,
                   "service: declined runtime gate -> StartSendAsync refuses");
        SetRuntimeTelemetryConsent(TelemetryConsent::Granted);
        TEST_CHECK(svc.StartSendAsync(in, "2026-12-26"),
                   "service: granted -> a background send is launched");
        TEST_CHECK(svc.WaitIdleForTest(5000), "service: the background send finishes");
        TEST_CHECK(svc.AttemptCountForTest() == 1 && fake.Calls() == 1 &&
                       fake.LastBody() == expected && svc.LastHttpStatus() == 204 &&
                       svc.LastAttemptOk(),
                   "service: exactly 1 send with the exact payload");
        TEST_CHECK(cb_calls == 1 && cb_ok && cb_date == "2026-12-26",
                   "service: completion callback receives the captured date + 2xx verdict");
        TEST_CHECK(!svc.StartSendAsync(in, "2026-12-26") && fake.Calls() == 1,
                   "service: a second start on the same UTC day is refused (rate cap)");
        SetRuntimeTelemetryConsent(TelemetryConsent::Declined);
        TEST_CHECK(RuntimeTelemetryConsent() == TelemetryConsent::Declined &&
                       !svc.StartSendAsync(in, "2026-12-27") && fake.Calls() == 1,
                   "service: consent withdrawal cancels the gate (fail closed)");

        // 503 completion reports ok=false (caller leaves last-sent untouched).
        svc.ResetForTest();
        fake.Reset(503);
        svc.SetTransportForTest(&fake);
        int fail_calls = 0;
        bool fail_ok = true;
        svc.SetCompletionCallback([&](const std::string&, bool ok) {
            ++fail_calls;
            fail_ok = ok;
        });
        SetRuntimeTelemetryConsent(TelemetryConsent::Granted);
        TEST_CHECK(svc.StartSendAsync(in, "2026-12-26") && svc.WaitIdleForTest(5000),
                   "service: 503 attempt completes");
        TEST_CHECK(fail_calls == 1 && !fail_ok && !svc.LastAttemptOk(),
                   "service: a 503 completion reports ok=false");

        // Withdrawal between the outer check and the abort re-arm: zero sends.
        svc.ResetForTest();
        fake.Reset(200);
        svc.SetTransportForTest(&fake);
        SetRuntimeTelemetryConsent(TelemetryConsent::Granted);
        int hook_calls = 0;
        svc.SetWithdrawHookForTest([&]() {
            ++hook_calls;
            SetRuntimeTelemetryConsent(TelemetryConsent::Declined);
        });
        TEST_CHECK(!svc.StartSendAsync(in, "2026-12-26"),
                   "withdraw race: StartSendAsync refuses after withdrawal during re-arm");
        TEST_CHECK(svc.WaitIdleForTest(1000) && fake.Calls() == 0 &&
                       svc.AttemptCountForTest() == 0 && hook_calls == 1,
                   "withdraw race: zero sends and no attempt counted");
        svc.ResetForTest();
        SetRuntimeTelemetryConsent(TelemetryConsent::Unset);
    }

    // PersistTelemetryConsentChoice: persist-then-send ordering + failed-save
    // revert (hub parity, remediation P1-3).
    {
        SetRuntimeTelemetryConsent(TelemetryConsent::Unset);
        std::error_code ec;
        const std::filesystem::path base =
            std::filesystem::temp_directory_path() /
            ("emebala_telemetry_cfg_" + std::to_string(::GetCurrentProcessId()));
        std::filesystem::create_directories(base, ec);
        const std::filesystem::path cfg = base / "config.json";
        {
            AppConfig c;
            c.SaveToFile(cfg);
            const TelemetryConsentPersistResult pr = PersistTelemetryConsentChoice(
                c, TelemetryConsent::Granted, "2026-12-26T01:02:03Z", "2026-12-26", cfg);
            TEST_CHECK(pr.persisted && pr.send_due,
                       "persist: granting on a fresh day persists and marks send_due");
            TEST_CHECK(RuntimeTelemetryConsent() == TelemetryConsent::Granted,
                       "persist: runtime gate is granted");
            const auto snap = c.GetSnapshot();
            TEST_CHECK(snap.telemetry_consent == "granted" &&
                           snap.telemetry_schema_version == 1 &&
                           snap.telemetry_consent_at_utc == "2026-12-26T01:02:03Z" &&
                           snap.telemetry_policy_version == kTelemetryPolicyVersion &&
                           snap.telemetry_schema_hash == kTelemetrySchemaHash &&
                           snap.telemetry_last_attempt_utc_date == "2026-12-26" &&
                           snap.telemetry_last_sent_utc_date.empty(),
                       "persist: record + attempt cap written; last-sent stays empty until 2xx");
            AppConfig re;
            TEST_CHECK(re.LoadFromFile(cfg) &&
                           re.GetSnapshot().telemetry_consent == "granted" &&
                           re.GetSnapshot().telemetry_last_attempt_utc_date == "2026-12-26" &&
                           re.GetSnapshot().telemetry_last_sent_utc_date.empty() &&
                           re.GetSnapshot().telemetry_schema_hash == kTelemetrySchemaHash,
                       "persist: attempt cap survives save -> reload; last-sent not faked");
            RecordTelemetrySendSuccess(c, "2026-12-26");
            TEST_CHECK(c.SaveToFile(cfg), "persist: 2xx confirmation saves");
            AppConfig re2;
            TEST_CHECK(re2.LoadFromFile(cfg) &&
                           re2.GetSnapshot().telemetry_last_sent_utc_date == "2026-12-26",
                       "persist: the true last-sent date survives save -> reload");
            const TelemetryConsentPersistResult pr2 = PersistTelemetryConsentChoice(
                c, TelemetryConsent::Declined, "2026-12-26T02:00:00Z", "2026-12-26", cfg);
            TEST_CHECK(pr2.persisted && !pr2.send_due &&
                           RuntimeTelemetryConsent() == TelemetryConsent::Declined &&
                           c.GetSnapshot().telemetry_consent == "declined" &&
                           c.GetSnapshot().telemetry_last_sent_utc_date == "2026-12-26" &&
                           c.GetSnapshot().telemetry_last_attempt_utc_date == "2026-12-26",
                       "persist: declining persists, never sends, keeps the send dates");
        }
        {
            // Modal-path failed save reverts record + last-sent + last-attempt.
            AppConfig seed;
            seed.SetTelemetryConsentRecord("granted", 1, "2026-12-25T00:00:00Z",
                                           kTelemetryPolicyVersion, kTelemetrySchemaHash);
            seed.SetTelemetryLastAttemptUtcDate("2026-12-25");
            seed.SetTelemetryLastSentUtcDate("2026-12-25");
            seed.SaveToFile(cfg);
            AppConfig loaded;
            TEST_CHECK(loaded.LoadFromFile(cfg), "persist: seeded config reloads");
            SetRuntimeTelemetryConsent(TelemetryConsent::Declined);
            const TelemetryConsentPersistResult pr = PersistTelemetryConsentChoice(
                loaded, TelemetryConsent::Granted, "2026-12-26T01:02:03Z", "2026-12-26",
                cfg, [](AppConfig&) { return false; });
            const auto snap = loaded.GetSnapshot();
            TEST_CHECK(!pr.persisted && !pr.send_due,
                       "persist: a failed save never reports send_due");
            TEST_CHECK(snap.telemetry_consent == "granted" &&
                           snap.telemetry_last_sent_utc_date == "2026-12-25" &&
                           snap.telemetry_last_attempt_utc_date == "2026-12-25",
                       "persist: failed save reverts last-sent + last-attempt + record "
                       "(hub parity)");
            TEST_CHECK(RuntimeTelemetryConsent() == TelemetryConsent::Granted,
                       "persist: runtime gate keeps the pushed state on failed save");
            SetRuntimeTelemetryConsent(TelemetryConsent::Unset);
        }
        std::filesystem::remove(cfg, ec);
        std::filesystem::remove(base, ec);
    }

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] telemetry counting transport completed." << std::endl;
    } else {
        std::cout << "[FAIL] telemetry counting transport: "
                  << (g_failed_count - failures_before) << " check(s) failed." << std::endl;
    }
}

// (6) config keys round-trip / absent-key-safe / schema+policy+hash reset -----
void TestTelemetryConfigKeys() {
    std::cout << "[RUN] Testing telemetry config keys..." << std::endl;
    const int failures_before = g_failed_count;

    static_assert(emebalachat::telemetry::kTelemetrySchemaVersion == 1,
                  "telemetry: config schema version is 1");

    {
        AppConfig c;
        const auto snap = c.GetSnapshot();
        TEST_CHECK(snap.telemetry_consent == "unset" &&
                       snap.telemetry_schema_version == 1 &&
                       snap.telemetry_last_sent_utc_date.empty() &&
                       snap.telemetry_last_attempt_utc_date.empty() &&
                       !snap.telemetry_prompt_shown &&
                       snap.telemetry_consent_at_utc.empty() &&
                       snap.telemetry_policy_version.empty() &&
                       snap.telemetry_schema_hash.empty(),
                   "config: absent keys default to unset / 1 / empty / latch false (absent-key-safe)");
        const std::string json = c.ToJsonString();
        TEST_CHECK(json.find("\"telemetry_consent\": \"unset\"") != std::string::npos &&
                       json.find("\"telemetry_schema_version\": 1") != std::string::npos &&
                       json.find("\"telemetry_last_sent_utc_date\": \"\"") != std::string::npos &&
                       json.find("\"telemetry_last_attempt_utc_date\": \"\"") != std::string::npos &&
                       json.find("\"telemetry_prompt_shown\": false") != std::string::npos &&
                       json.find("\"telemetry_consent_at_utc\": \"\"") != std::string::npos &&
                       json.find("\"telemetry_policy_version\": \"\"") != std::string::npos &&
                       json.find("\"telemetry_schema_hash\": \"\"") != std::string::npos,
                   "config: all eight telemetry keys are always serialized");
    }
    {
        AppConfig c;
        c.SetTelemetryConsentRecord("granted", 1, "2026-12-26T01:02:03Z",
                                    kTelemetryPolicyVersion, kTelemetrySchemaHash);
        c.SetTelemetryLastSentUtcDate("2026-12-26");
        c.SetTelemetryLastAttemptUtcDate("2026-12-26");
        c.SetTelemetryPromptShown(true);
        const std::string json = c.ToJsonString();
        AppConfig re;
        TEST_CHECK(re.FromJsonString(json), "config: JSON re-parses");
        const auto snap = re.GetSnapshot();
        TEST_CHECK(snap.telemetry_consent == "granted" &&
                       snap.telemetry_schema_version == 1 &&
                       snap.telemetry_consent_at_utc == "2026-12-26T01:02:03Z" &&
                       snap.telemetry_policy_version == kTelemetryPolicyVersion &&
                       snap.telemetry_schema_hash == kTelemetrySchemaHash &&
                       snap.telemetry_last_sent_utc_date == "2026-12-26" &&
                       snap.telemetry_last_attempt_utc_date == "2026-12-26" &&
                       snap.telemetry_prompt_shown,
                   "config: all eight keys round-trip through JSON");
    }
    {
        // Unknown token normalizes to unset.
        AppConfig c;
        TEST_CHECK(c.FromJsonString("{\"telemetry_consent\":\"yes\"}"),
                   "config: unknown consent token parses");
        TEST_CHECK(c.GetSnapshot().telemetry_consent == "unset",
                   "config: an unknown consent token normalizes to unset");
        // Missing schema version with a stored consent -> reset to unset.
        AppConfig missing_ver;
        TEST_CHECK(missing_ver.FromJsonString("{\"telemetry_consent\":\"granted\"}"),
                   "config: missing-version consent parses");
        TEST_CHECK(missing_ver.GetSnapshot().telemetry_consent == "unset" &&
                       missing_ver.GetSnapshot().telemetry_prompt_shown == false,
                   "config: a MISSING telemetry_schema_version resets consent to unset (re-prompt)");
        // Latch-only state (restart mid-modal) survives a sound schema version.
        AppConfig latch_only;
        TEST_CHECK(latch_only.FromJsonString(
                       "{\"telemetry_consent\":\"unset\","
                       "\"telemetry_schema_version\":1,"
                       "\"telemetry_prompt_shown\":true}"),
                   "config: latch-only state parses");
        TEST_CHECK(latch_only.GetSnapshot().telemetry_consent == "unset" &&
                       latch_only.GetSnapshot().telemetry_prompt_shown == true,
                   "config: a persisted prompt latch alone is preserved (no nag)");
        // Positive direction: sound version + policy + schema hash -> kept.
        AppConfig sound;
        const std::string sound_json =
            std::string("{\"telemetry_consent\":\"granted\",\"telemetry_schema_version\":1,") +
            "\"telemetry_policy_version\":\"" + kTelemetryPolicyVersion + "\"," +
            "\"telemetry_schema_hash\":\"" + kTelemetrySchemaHash + "\"," +
            "\"telemetry_last_sent_utc_date\":\"2026-12-26\",\"telemetry_prompt_shown\":true}";
        TEST_CHECK(sound.FromJsonString(sound_json), "config: sound consent parses");
        TEST_CHECK(sound.GetSnapshot().telemetry_consent == "granted" &&
                       sound.GetSnapshot().telemetry_last_sent_utc_date == "2026-12-26" &&
                       sound.GetSnapshot().telemetry_prompt_shown,
                   "config: matching version + policy + schema hash keeps the consent");
        // Policy-version mismatch -> reset to unset.
        AppConfig bad_policy;
        const std::string bad_policy_json =
            std::string("{\"telemetry_consent\":\"granted\",\"telemetry_schema_version\":1,") +
            "\"telemetry_policy_version\":\"old-policy\"," +
            "\"telemetry_schema_hash\":\"" + kTelemetrySchemaHash + "\","
            "\"telemetry_prompt_shown\":true}";
        TEST_CHECK(bad_policy.FromJsonString(bad_policy_json),
                   "config: policy-mismatch consent parses");
        TEST_CHECK(bad_policy.GetSnapshot().telemetry_consent == "unset" &&
                       bad_policy.GetSnapshot().telemetry_prompt_shown == false,
                   "config: a policy-version mismatch resets consent to unset (re-prompt)");
        // Schema-hash mismatch -> reset to unset.
        AppConfig bad_hash;
        const std::string bad_hash_json =
            std::string("{\"telemetry_consent\":\"granted\",\"telemetry_schema_version\":1,") +
            "\"telemetry_policy_version\":\"" + kTelemetryPolicyVersion + "\"," +
            "\"telemetry_schema_hash\":\"" + std::string(64, 'b') + "\","
            "\"telemetry_prompt_shown\":true}";
        TEST_CHECK(bad_hash.FromJsonString(bad_hash_json),
                   "config: hash-mismatch consent parses");
        TEST_CHECK(bad_hash.GetSnapshot().telemetry_consent == "unset" &&
                       bad_hash.GetSnapshot().telemetry_prompt_shown == false,
                   "config: a schema-hash mismatch resets consent to unset (re-prompt)");
        // Invalid last-sent / last-attempt dates are cleared.
        AppConfig bad_date;
        TEST_CHECK(bad_date.FromJsonString(
                       "{\"telemetry_last_sent_utc_date\":\"yesterday\","
                       "\"telemetry_last_attempt_utc_date\":\"2026-13-40\"}"),
                   "config: invalid dates parse");
        TEST_CHECK(bad_date.GetSnapshot().telemetry_last_sent_utc_date.empty() &&
                       bad_date.GetSnapshot().telemetry_last_attempt_utc_date.empty(),
                   "config: malformed send dates are dropped, never used");
        // Schema change: a stored different version resets consent + record +
        // latch.
        AppConfig future;
        TEST_CHECK(future.FromJsonString(
                       "{\"telemetry_consent\":\"granted\","
                       "\"telemetry_schema_version\":2,"
                       "\"telemetry_policy_version\":\"2026-12-26\","
                       "\"telemetry_schema_hash\":\"deadbeef\","
                       "\"telemetry_prompt_shown\":true,"
                       "\"telemetry_last_sent_utc_date\":\"2026-12-01\","
                       "\"telemetry_last_attempt_utc_date\":\"2026-12-01\"}"),
                   "config: future schema version parses");
        const auto snap = future.GetSnapshot();
        TEST_CHECK(snap.telemetry_consent == "unset" &&
                       snap.telemetry_schema_version == 1 &&
                       snap.telemetry_consent_at_utc.empty() &&
                       snap.telemetry_policy_version.empty() &&
                       snap.telemetry_schema_hash.empty() &&
                       !snap.telemetry_prompt_shown &&
                       snap.telemetry_last_sent_utc_date.empty() &&
                       snap.telemetry_last_attempt_utc_date.empty(),
                   "config: schema change resets consent to unset, clears record, dates and latch");
    }
    {
        // LoadFromFile persists the schema reset immediately.
        std::error_code ec;
        const std::filesystem::path base =
            std::filesystem::temp_directory_path() /
            ("emebala_telemetry_reset_" + std::to_string(::GetCurrentProcessId()));
        std::filesystem::create_directories(base, ec);
        const std::filesystem::path cfg = base / "config.json";
        {
            std::ofstream out(cfg, std::ios::binary);
            out << "{\n  \"telemetry_consent\": \"granted\",\n"
                   "  \"telemetry_schema_version\": 2,\n"
                   "  \"telemetry_prompt_shown\": true,\n"
                   "  \"telemetry_consent_at_utc\": \"2026-12-01T00:00:00Z\"\n}\n";
        }
        AppConfig c;
        TEST_CHECK(c.LoadFromFile(cfg), "config: schema-change file loads");
        TEST_CHECK(c.GetSnapshot().telemetry_consent == "unset" &&
                       c.GetSnapshot().telemetry_schema_version == 1 &&
                       !c.GetSnapshot().telemetry_prompt_shown,
                   "config: loaded schema-change consent resets to unset + latch cleared");
        std::ifstream in(cfg, std::ios::binary);
        const std::string raw((std::istreambuf_iterator<char>(in)),
                              std::istreambuf_iterator<char>());
        TEST_CHECK(raw.find("\"telemetry_consent\": \"unset\"") != std::string::npos &&
                       raw.find("\"telemetry_schema_version\": 1") != std::string::npos &&
                       raw.find("\"telemetry_prompt_shown\": false") != std::string::npos,
                   "config: the reset is persisted back to disk (one-time re-prompt)");
        std::filesystem::remove(cfg, ec);
        std::filesystem::remove(base, ec);
    }

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] telemetry config keys completed." << std::endl;
    } else {
        std::cout << "[FAIL] telemetry config keys: "
                  << (g_failed_count - failures_before) << " check(s) failed." << std::endl;
    }
}

// (7) i18n pins --------------------------------------------------------------
void TestTelemetryI18n() {
    std::cout << "[RUN] Testing telemetry i18n pins..." << std::endl;
    const int failures_before = g_failed_count;

    volatile int enum_count = static_cast<int>(StringId::EnumCount);
    volatile int sentinel_id = static_cast<int>(StringId::LanguageSearchNoMatch);
    // 261230: the tail grew to the five 261230 ids; the two prompt-reference
    // ids then closed it, so EnumCount is 450.
    TEST_CHECK(enum_count == 450,
               "telemetry i18n: EnumCount is 450 (435 + the 2 FIX-1 F1 supporter-notice ids + "
               "the 38 trailing 261226/261227/261229 ids + the 1 261229_0003 R1 PromptEmptyNotice id "
               "+ the 5 261230 ids + the 2 261230 prompt-reference ids)");
    TEST_CHECK(enum_count - 249 == sentinel_id,
               "telemetry i18n: P5 sentinel re-derives to EnumCount - 249");

    const UiLocale before = I18n::GetCurrentLocale();
    I18n::SetLocale(UiLocale::Korean);
    const std::wstring ko_title = I18n::Get(StringId::TelemetryConsentTitle);
    const std::wstring ko_body = I18n::Get(StringId::TelemetryConsentBody);
    const std::wstring ko_legal = I18n::Get(StringId::TelemetryConsentLegal);
    const std::wstring ko_preview = I18n::Get(StringId::TelemetryConsentPreviewLink);
    const std::wstring ko_source = I18n::Get(StringId::TelemetryConsentSourceLink);
    const std::wstring ko_privacy = I18n::Get(StringId::TelemetryConsentPrivacyLink);
    const std::wstring ko_accept = I18n::Get(StringId::TelemetryConsentAccept);
    const std::wstring ko_decline = I18n::Get(StringId::TelemetryConsentDecline);
    const std::wstring ko_fine = I18n::Get(StringId::TelemetryConsentFinePrint);
    const std::wstring ko_section = I18n::Get(StringId::TelemetrySection);
    const std::wstring ko_share = I18n::Get(StringId::TelemetryShareLabel);
    const std::wstring ko_dont = I18n::Get(StringId::TelemetryDontShareLabel);
    const std::wstring ko_desc = I18n::Get(StringId::TelemetryDescription);
    const std::wstring ko_btn = I18n::Get(StringId::TelemetryPreviewButton);
    const std::wstring ko_never = I18n::Get(StringId::TelemetryLastSentNever);
    const std::wstring ko_date = I18n::Get(StringId::TelemetryLastSentDate);
    const std::wstring ko_ptitle = I18n::Get(StringId::TelemetryPreviewTitle);
    I18n::SetLocale(UiLocale::English);
    const std::wstring en_title = I18n::Get(StringId::TelemetryConsentTitle);
    const std::wstring en_body = I18n::Get(StringId::TelemetryConsentBody);
    const std::wstring en_legal = I18n::Get(StringId::TelemetryConsentLegal);
    const std::wstring en_accept = I18n::Get(StringId::TelemetryConsentAccept);
    const std::wstring en_decline = I18n::Get(StringId::TelemetryConsentDecline);
    const std::wstring en_desc = I18n::Get(StringId::TelemetryDescription);
    const std::wstring en_never = I18n::Get(StringId::TelemetryLastSentNever);
    const std::wstring en_date = I18n::Get(StringId::TelemetryLastSentDate);
    I18n::SetLocale(before);

    const std::wstring* const all_ko[] = {
        &ko_title, &ko_body, &ko_legal, &ko_preview, &ko_source, &ko_privacy,
        &ko_accept, &ko_decline, &ko_fine, &ko_section, &ko_share, &ko_dont,
        &ko_desc, &ko_btn, &ko_never, &ko_date, &ko_ptitle};
    bool all_nonempty = true;
    for (const std::wstring* s : all_ko) {
        if (s->empty()) all_nonempty = false;
    }
    TEST_CHECK(all_nonempty, "telemetry i18n: all 17 KO strings are non-empty");
    TEST_CHECK(!en_title.empty() && !en_body.empty() && !en_legal.empty() &&
                   !en_accept.empty() && !en_decline.empty() && !en_desc.empty() &&
                   !en_never.empty() && !en_date.empty(),
               "telemetry i18n: EN strings are non-empty");
    TEST_CHECK(ko_title != en_title && ko_body != en_body &&
                   ko_decline != en_decline,
               "telemetry i18n: KO is authored (differs from the EN drafts)");

    // Neutral title (remediation HIGH P1-8): no "favor" framing.
    TEST_CHECK(ko_title == L"\uC775\uBA85 \uC0AC\uC6A9 \uD1B5\uACC4 \uC218\uC9D1(\uC120\uD0DD)",
               "telemetry i18n: KO title is the neutral optional-stats title");
    TEST_CHECK(en_title == L"Optional anonymous usage statistics",
               "telemetry i18n: EN title is the neutral optional-stats title");
    TEST_CHECK(ko_title.find(L"\uBD80\uD0C1") == std::wstring::npos &&
                   ko_body.find(L"\uC81C\uBC1C") == std::wstring::npos &&
                   ko_body.find(L"\uC791\uC740 \uD300") == std::wstring::npos &&
                   ko_body.find(L"\uAC10\uC0AC") == std::wstring::npos,
               "telemetry i18n: KO copy has no favor/plea/small-team/guilt framing");
    TEST_CHECK(en_body.find(L"please") == std::wstring::npos &&
                   en_body.find(L"small independent team") == std::wstring::npos &&
                   en_body.find(L"Thank you") == std::wstring::npos &&
                   en_body.find(L"favor") == std::wstring::npos,
               "telemetry i18n: EN copy has no plea/small-team/guilt framing");

    TEST_CHECK(ko_body.find(L"\uAE30\uBCF8\uAC12\uC740 \uAEBC\uC9D0") != std::wstring::npos,
               "telemetry i18n: KO body states the off-by-default choice");
    TEST_CHECK(en_body.find(L"off by default") != std::wstring::npos &&
                   en_body.find(L"Settings -> Account & Privacy") != std::wstring::npos,
               "telemetry i18n: EN body states off-by-default + where to change it");
    TEST_CHECK(ko_body.find(L"\uACC4\uC815 \uBC0F \uAC1C\uC778\uC815\uBCF4") != std::wstring::npos,
               "telemetry i18n: KO body names [Settings > Account & Privacy]");
    TEST_CHECK(ko_body.find(L"openai") == std::wstring::npos ||
                   ko_body.find(L"OpenAI") != std::wstring::npos,
               "telemetry i18n: KO body keeps the factual benefit list");

    // "Never ask again" gets the schema-change clause (remediation P3-10).
    TEST_CHECK(ko_body.find(L"스키마가 바뀌는") != std::wstring::npos,
               "telemetry i18n: KO never-ask-again copy carries the schema-change clause");
    TEST_CHECK(en_body.find(L"unless the data schema changes") != std::wstring::npos,
               "telemetry i18n: EN never-ask-again copy carries the schema-change clause");

    // Processor / cross-border / retention / contact / withdrawal disclosures.
    TEST_CHECK(ko_legal.find(L"Cloudflare") != std::wstring::npos &&
                   ko_legal.find(L"\uBBF8\uAD6D/\uAE00\uB85C\uBC8C \uC5E3\uC9C0") != std::wstring::npos &&
                   ko_legal.find(L"Analytics Engine") != std::wstring::npos &&
                   ko_legal.find(L"3\uAC1C\uC6D4") != std::wstring::npos &&
                   ko_legal.find(L"teamsunplaza@gmail.com") != std::wstring::npos &&
                   ko_legal.find(L"\uCCA0\uD68C") != std::wstring::npos,
               "telemetry i18n: KO legal line discloses processor + cross-border + AE "
               "timestamp/3 months + contact + withdrawal path");
    TEST_CHECK(en_legal.find(L"Cloudflare") != std::wstring::npos &&
                   en_legal.find(L"US/global edge") != std::wstring::npos &&
                   en_legal.find(L"Analytics Engine") != std::wstring::npos &&
                   en_legal.find(L"event timestamp") != std::wstring::npos &&
                   en_legal.find(L"3 months") != std::wstring::npos &&
                   en_legal.find(L"teamsunplaza@gmail.com") != std::wstring::npos &&
                   en_legal.find(L"Withdraw") != std::wstring::npos,
               "telemetry i18n: EN legal line discloses processor + cross-border + AE "
               "event timestamp/3 months + contact + withdrawal path");
    TEST_CHECK(ko_desc.find(L"Cloudflare") != std::wstring::npos &&
                   ko_desc.find(L"\uBBF8\uAD6D/\uAE00\uB85C\uBC8C \uC5E3\uC9C0") != std::wstring::npos &&
                   ko_desc.find(L"Analytics Engine") != std::wstring::npos &&
                   ko_desc.find(L"3\uAC1C\uC6D4") != std::wstring::npos &&
                   ko_desc.find(L"teamsunplaza@gmail.com") != std::wstring::npos &&
                   ko_desc.find(L"\uCCA0\uD68C") != std::wstring::npos &&
                   ko_desc.find(L"\uBCF4\uB0B4\uC9C0 \uC54A\uAE30") != std::wstring::npos,
               "telemetry i18n: KO Hub description carries processor + cross-border + "
               "retention + contact + withdrawal path");
    TEST_CHECK(en_desc.find(L"Cloudflare") != std::wstring::npos &&
                   en_desc.find(L"US/global edge") != std::wstring::npos &&
                   en_desc.find(L"Analytics Engine") != std::wstring::npos &&
                   en_desc.find(L"event timestamp") != std::wstring::npos &&
                   en_desc.find(L"3 months") != std::wstring::npos &&
                   en_desc.find(L"teamsunplaza@gmail.com") != std::wstring::npos &&
                   en_desc.find(L"Withdraw") != std::wstring::npos &&
                   en_desc.find(L"Don't share") != std::wstring::npos,
               "telemetry i18n: EN Hub description carries processor + cross-border + "
               "retention + contact + withdrawal path");
    TEST_CHECK(ko_date.find(L"{d}") != std::wstring::npos &&
                   en_date.find(L"{d}") != std::wstring::npos,
               "telemetry i18n: the last-sent row carries the {d} date token");
    TEST_CHECK(ko_never != ko_date && en_never != en_date,
               "telemetry i18n: never-sent and dated rows are distinct strings");

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] telemetry i18n pins completed." << std::endl;
    } else {
        std::cout << "[FAIL] telemetry i18n pins: "
                  << (g_failed_count - failures_before) << " check(s) failed." << std::endl;
    }
}

// (8) consent dialog template + live preview ---------------------------------
void TestTelemetryDialogAndPreview() {
    std::cout << "[RUN] Testing telemetry consent dialog template + live preview..." << std::endl;
    const int failures_before = g_failed_count;

    {
        emebalachat::TemplateBuilder tb;
        tb.Begin(L"probe", 380, 220, kTelemetryConsentItemCount);
        emebalachat::BuildTelemetryConsentTemplate(tb);
        const BYTE* base = reinterpret_cast<const BYTE*>(tb.Get());
        TEST_CHECK(base != nullptr, "consent dialog: template buffer is non-null");
        if (base != nullptr) {
            const WORD cdit = telemetry_test_detail::ReadWordLocal(base, 8);
            TEST_CHECK(cdit == kTelemetryConsentItemCount && cdit == 9,
                       "consent dialog: exactly 9 template items");
            size_t off = 18;
            off += 2; // menu
            off += 2; // class
            off += 2 * (1 + std::wstring(L"probe").size());
            off += 2; // pointsize
            off += 2 * (1 + std::wstring(L"Segoe UI").size());
            bool saw_body = false, saw_preview = false, saw_source = false,
                 saw_privacy = false, saw_json = false, saw_legal = false,
                 saw_fine = false, saw_decline = false, saw_accept = false;
            bool json_hidden = false;
            DWORD decline_style = 0, accept_style = 0;
            WORD decline_x = 0, decline_cx = 0, accept_x = 0, accept_cx = 0;
            int items = 0;
            bool walk_ok = true;
            for (WORD i = 0; i < cdit && walk_ok; ++i) {
                off += (4 - off % 4) % 4;
                if (off + 22 > tb.size()) {
                    walk_ok = false;
                    break;
                }
                const DWORD style = telemetry_test_detail::ReadDwordLocal(base, off);
                const WORD x = telemetry_test_detail::ReadWordLocal(base, off + 8);
                const WORD cx = telemetry_test_detail::ReadWordLocal(base, off + 12);
                const WORD id = telemetry_test_detail::ReadWordLocal(base, off + 16);
                size_t toff = off + 22;
                telemetry_test_detail::ReadStringLocal(base, &toff);
                if (id == kIdTelemetryConsentBody) saw_body = true;
                if (id == kIdTelemetryConsentPreview) saw_preview = true;
                if (id == kIdTelemetryConsentSource) saw_source = true;
                if (id == kIdTelemetryConsentPrivacy) saw_privacy = true;
                if (id == kIdTelemetryConsentJson) {
                    saw_json = true;
                    json_hidden = (style & WS_VISIBLE) == 0;
                }
                if (id == kIdTelemetryConsentLegal) saw_legal = true;
                if (id == kIdTelemetryConsentFinePrint) saw_fine = true;
                if (id == IDCANCEL) {
                    saw_decline = true;
                    decline_style = style;
                    decline_x = x;
                    decline_cx = cx;
                }
                if (id == IDOK) {
                    saw_accept = true;
                    accept_style = style;
                    accept_x = x;
                    accept_cx = cx;
                }
                ++items;
                off = toff + 2;
            }
            TEST_CHECK(walk_ok && items == cdit,
                       "consent dialog: every template item walks cleanly");
            TEST_CHECK(saw_body && saw_preview && saw_source && saw_privacy &&
                           saw_json && saw_legal && saw_fine && saw_decline && saw_accept,
                       "consent dialog: body / 3 links / inline JSON / legal / fine print / 2 buttons");
            TEST_CHECK(json_hidden,
                       "consent dialog: the inline JSON preview starts hidden (no preview before click)");
            TEST_CHECK((decline_style & 0x0F) == BS_DEFPUSHBUTTON &&
                           (accept_style & 0x0F) == BS_PUSHBUTTON,
                       "consent dialog: DEFAULT FOCUS is [Don't Share] (BS_DEFPUSHBUTTON), "
                       "Share is a plain push button");
            TEST_CHECK(decline_x < accept_x && decline_cx == accept_cx,
                       "consent dialog: equal-weight buttons, Don't Share on the LEFT");
        }
    }
    {
        emebalachat::TemplateBuilder tb;
        tb.Begin(L"probe", 380, 248, kTelemetryPreviewItemCount);
        emebalachat::BuildTelemetryPreviewTemplate(tb);
        const BYTE* base = reinterpret_cast<const BYTE*>(tb.Get());
        TEST_CHECK(base != nullptr &&
                       telemetry_test_detail::ReadWordLocal(base, 8) == kTelemetryPreviewItemCount,
                   "preview dialog: 2 template items");
    }
    {
        // Live preview = the SAME builder the sender uses.
        const TelemetryPayloadInput in = telemetry_test_detail::FixedPayloadInput();
        const std::string expected = BuildTelemetryPayload(in);
        int provider_calls = 0;
        HWND dlg = emebalachat::CreateTelemetryConsentDialogForTest([&]() {
            ++provider_calls;
            return BuildTelemetryPayload(in);
        });
        TEST_CHECK(dlg != nullptr, "consent dialog: the headless hidden dialog is created");
        if (dlg != nullptr) {
            TEST_CHECK(emebalachat::ReadTelemetryConsentJsonForTest(dlg).empty(),
                       "consent dialog: the JSON field is empty before Preview is clicked");
            TEST_CHECK(emebalachat::ClickTelemetryConsentPreviewForTest(dlg),
                       "consent dialog: Preview click dispatches");
            const std::wstring shown = emebalachat::ReadTelemetryConsentJsonForTest(dlg);
            TEST_CHECK(provider_calls == 1 && shown == ToUtf16(expected),
                       "consent dialog: Preview shows the EXACT BuildTelemetryPayload() output");
            HWND edit = ::GetDlgItem(dlg, kIdTelemetryConsentJson);
            TEST_CHECK(edit != nullptr &&
                           (::GetWindowLongPtrW(edit, GWL_STYLE) & WS_VISIBLE) != 0,
                       "consent dialog: the JSON field becomes visible after Preview");
            TEST_CHECK(emebalachat::ClickTelemetryConsentPreviewForTest(dlg) &&
                           provider_calls == 2,
                       "consent dialog: Preview is live (rebuilds on each click)");
            emebalachat::CloseTelemetryConsentDialogForTest();
        }
        HWND preview = emebalachat::CreateTelemetryPreviewDialogForTest(expected);
        TEST_CHECK(preview != nullptr,
                   "preview dialog: the headless hidden preview dialog is created");
        if (preview != nullptr) {
            HWND edit = ::GetDlgItem(preview, kIdTelemetryPreviewJson);
            std::wstring text;
            if (edit != nullptr) {
                const int len = ::GetWindowTextLengthW(edit);
                if (len > 0) {
                    text.resize(static_cast<std::size_t>(len) + 1, L'\0');
                    const int got = ::GetWindowTextW(edit, text.data(),
                                                     static_cast<int>(text.size()));
                    if (got > 0) text.resize(static_cast<std::size_t>(got));
                }
            }
            TEST_CHECK(text == ToUtf16(expected),
                       "preview dialog: shows the exact JSON passed by the caller");
            emebalachat::CloseTelemetryPreviewDialogForTest();
        }
    }

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] telemetry consent dialog completed." << std::endl;
    } else {
        std::cout << "[FAIL] telemetry consent dialog: "
                  << (g_failed_count - failures_before) << " check(s) failed." << std::endl;
    }
}

// (9) Hub Tab 4 telemetry section -------------------------------------------
void TestTelemetryHubSection() {
    std::cout << "[RUN] Testing telemetry Hub Tab 4 section..." << std::endl;
    const int failures_before = g_failed_count;
    namespace sh = emebalachat::settings_hub;

    TEST_CHECK(sh::HubControlTab(sh::kIdTelemetrySection) == 4 &&
                   sh::HubControlTab(sh::kIdTelemetryShare) == 4 &&
                   sh::HubControlTab(sh::kIdTelemetryDontShare) == 4 &&
                   sh::HubControlTab(sh::kIdTelemetryDescription) == 4 &&
                   sh::HubControlTab(sh::kIdTelemetryPreview) == 4 &&
                   sh::HubControlTab(sh::kIdTelemetryLastSent) == 4,
               "hub tab4: all six telemetry controls map to Tab 4");
    volatile int hub_page_controls = static_cast<int>(sh::kHubPageControlCount);
    volatile int hub_item_count = static_cast<int>(sh::kHubItemCount);
    TEST_CHECK(hub_page_controls == 95 && hub_item_count == 98,
               "hub tab4: 270101 W1R settles the counts at 95 page controls / 98 items");

    // Radio order (remediation P2-12): Don't Share FIRST, Share second.
    {
        const std::string hub_cpp =
            telemetry_test_detail::LoadRepoSrcFile(L"src\\ui\\settings_hub_window.cpp");
        const std::size_t dont_pos = hub_cpp.find("kIdTelemetryDontShare, BTN_CLS,");
        const std::size_t share_pos = hub_cpp.find("kIdTelemetryShare, BTN_CLS,");
        TEST_CHECK(dont_pos != std::string::npos && share_pos != std::string::npos &&
                       dont_pos < share_pos,
                   "hub tab4: the Don't share radio is created BEFORE Share");
        TEST_CHECK(hub_cpp.find("kIdTelemetryShare, BTN_CLS,\n               caption(kIdTelemetryShare));\n    tb.AddItem(LBL, 8, 226") !=
                       std::string::npos,
                   "hub tab4: Share is the second radio of the group (no WS_GROUP half)");
    }

    // R5-03 parity: the visible seed follows the RUNTIME gate, the persisted
    // mirror follows the config document; an unedited divergence folds to a
    // real change so [OK] persists what the radios visibly show.
    {
        AppConfig cfg;
        cfg.SetTelemetryConsent("granted");
        cfg.SetTelemetryConsentAtUtc("2026-12-26T01:00:00Z");
        cfg.SetTelemetryPolicyVersion(emebalachat::telemetry::kTelemetryPolicyVersion);
        cfg.SetTelemetrySchemaHash(emebalachat::telemetry::kTelemetrySchemaHash);
        SetRuntimeTelemetryConsent(TelemetryConsent::Declined);
        const sh::HubDraft seed = sh::MakeHubDraft(cfg, emebalachat::HubRuntimeState{});
        TEST_CHECK(seed.telemetry_consent == "declined" &&
                       seed.telemetry_consent_persisted == "granted",
                   "hub tab4: draft seeds visible consent from the runtime gate and keeps the "
                   "persisted mirror");
        const sh::HubApplyPlan plan = sh::FoldHubDraft(seed, seed);
        TEST_CHECK(plan.ok && plan.any_change && plan.telemetry_consent == "declined",
                   "hub tab4: an unedited divergent seed folds to the visible (withdrawn) token");
        SetRuntimeTelemetryConsent(TelemetryConsent::Unset);
    }
    {
        // Runtime tri-state radios on the real hidden hub.
        AppConfig cfg;
        HWND hub = emebalachat::CreateSettingsHubForTest(cfg, emebalachat::HubRuntimeState{},
                                                         HWND_MESSAGE);
        TEST_CHECK(hub != nullptr, "hub tab4: headless hub creates");
        if (hub != nullptr) {
            const auto select_tab = [](HWND root, int page) {
                HWND tab = ::GetDlgItem(root, sh::kIdTab);
                if (tab == nullptr) return;
                ::SendMessageW(tab, TCM_SETCURSEL, static_cast<WPARAM>(page), 0);
                NMHDR nm = {};
                nm.hwndFrom = tab;
                nm.idFrom = sh::kIdTab;
                nm.code = TCN_SELCHANGE;
                ::SendMessageW(root, WM_NOTIFY, 0, reinterpret_cast<LPARAM>(&nm));
            };
            const auto checked = [](HWND root, WORD id) {
                HWND c = ::GetDlgItem(root, id);
                return c != nullptr &&
                       ::SendMessageW(c, BM_GETCHECK, 0, 0) == BST_CHECKED;
            };
            select_tab(hub, 4);
            // unset: neither radio checked (true tri-state).
            TEST_CHECK(!checked(hub, sh::kIdTelemetryShare) &&
                           !checked(hub, sh::kIdTelemetryDontShare),
                       "hub tab4: unset consent renders neither radio checked");
            ::DestroyWindow(hub);
        }
    }
    {
        AppConfig cfg;
        SetRuntimeTelemetryConsent(TelemetryConsent::Granted);
        HWND hub = emebalachat::CreateSettingsHubForTest(cfg, emebalachat::HubRuntimeState{},
                                                         HWND_MESSAGE);
        TEST_CHECK(hub != nullptr, "hub tab4: headless hub creates (granted)");
        if (hub != nullptr) {
            const auto checked = [](HWND root, WORD id) {
                HWND c = ::GetDlgItem(root, id);
                return c != nullptr &&
                       ::SendMessageW(c, BM_GETCHECK, 0, 0) == BST_CHECKED;
            };
            TEST_CHECK(checked(hub, sh::kIdTelemetryShare) &&
                           !checked(hub, sh::kIdTelemetryDontShare),
                       "hub tab4: granted runtime gate checks Share (R5-03 seeding)");
            HWND last = ::GetDlgItem(hub, sh::kIdTelemetryLastSent);
            wchar_t buf[128] = {};
            if (last != nullptr) ::GetWindowTextW(last, buf, 128);
            TEST_CHECK(std::wstring(buf) == I18n::Get(StringId::TelemetryLastSentNever),
                       "hub tab4: an empty last-sent date renders the Never row");
            ::DestroyWindow(hub);
        }
        SetRuntimeTelemetryConsent(TelemetryConsent::Unset);
    }
    {
        // Truthful last-sent: the hub row renders the CONFIRMED date from
        // config and refreshes through RefreshLiveTelemetrySection (the posted
        // kMsgTelemetryStateChanged handler).
        AppConfig cfg;
        cfg.SetTelemetryConsentRecord("granted", 1, "2026-12-26T01:00:00Z",
                                      emebalachat::telemetry::kTelemetryPolicyVersion,
                                      emebalachat::telemetry::kTelemetrySchemaHash);
        cfg.SetTelemetryLastAttemptUtcDate("2026-12-26");
        cfg.SetTelemetryLastSentUtcDate("2026-12-26");
        SetRuntimeTelemetryConsent(TelemetryConsent::Granted);
        HWND hub = emebalachat::CreateSettingsHubForTest(cfg, emebalachat::HubRuntimeState{},
                                                         HWND_MESSAGE);
        TEST_CHECK(hub != nullptr, "hub tab4: headless hub creates (last-sent)");
        if (hub != nullptr) {
            HWND last = ::GetDlgItem(hub, sh::kIdTelemetryLastSent);
            wchar_t buf[128] = {};
            if (last != nullptr) ::GetWindowTextW(last, buf, 128);
            std::wstring expected = I18n::Get(StringId::TelemetryLastSentDate);
            const std::size_t pos = expected.find(L"{d}");
            if (pos != std::wstring::npos) expected.replace(pos, 3, L"2026-12-26");
            TEST_CHECK(std::wstring(buf) == expected,
                       "hub tab4: the Last sent row shows the confirmed 2xx date");
            // A newer confirmed date appears when RefreshLiveTelemetrySection runs.
            cfg.SetTelemetryLastSentUtcDate("2026-12-27");
            emebalachat::RefreshLiveTelemetrySection();
            wchar_t buf2[128] = {};
            if (last != nullptr) ::GetWindowTextW(last, buf2, 128);
            std::wstring expected2 = I18n::Get(StringId::TelemetryLastSentDate);
            const std::size_t pos2 = expected2.find(L"{d}");
            if (pos2 != std::wstring::npos) expected2.replace(pos2, 3, L"2026-12-27");
            TEST_CHECK(std::wstring(buf2) == expected2,
                       "hub tab4: RefreshLiveTelemetrySection re-renders the true date");
            ::DestroyWindow(hub);
        }
        SetRuntimeTelemetryConsent(TelemetryConsent::Unset);
    }

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] telemetry Hub Tab 4 section completed." << std::endl;
    } else {
        std::cout << "[FAIL] telemetry Hub Tab 4 section: "
                  << (g_failed_count - failures_before) << " check(s) failed." << std::endl;
    }
}

// (10) source pins + worker contract -----------------------------------------
void TestTelemetrySourcePins() {
    std::cout << "[RUN] Testing telemetry source + worker pins..." << std::endl;
    const int failures_before = g_failed_count;

    const std::string client_cpp = telemetry_test_detail::LoadRepoSrcFile(L"src\\telemetry_client.cpp");
    const std::string payload_cpp = telemetry_test_detail::LoadRepoSrcFile(L"src\\telemetry_payload.cpp");
    const std::string payload_hpp = telemetry_test_detail::LoadRepoSrcFile(L"src\\telemetry_payload.hpp");
    const std::string main_cpp = telemetry_test_detail::LoadRepoSrcFile(L"src\\main.cpp");
    const std::string hub_cpp =
        telemetry_test_detail::LoadRepoSrcFile(L"src\\ui\\settings_hub_window.cpp");
    const std::string dialog_cpp =
        telemetry_test_detail::LoadRepoSrcFile(L"src\\ui\\telemetry_consent_dialog.cpp");
    const std::string worker_js = telemetry_test_detail::LoadRepoSrcFile(L"telemetry\\worker.js");
    const std::string wrangler_toml =
        telemetry_test_detail::LoadRepoSrcFile(L"telemetry\\wrangler.toml");
    TEST_CHECK(!client_cpp.empty() && !payload_cpp.empty() && !payload_hpp.empty() &&
               !main_cpp.empty() && !hub_cpp.empty() && !dialog_cpp.empty() &&
               !worker_js.empty() && !wrangler_toml.empty(),
               "telemetry pins: all telemetry sources resolve");

    // WinHTTP hardening (blueprint §0.3.8 / §4.4).
    TEST_CHECK(client_cpp.find("WINHTTP_OPTION_REDIRECT_POLICY_NEVER") != std::string::npos &&
                   client_cpp.find("WINHTTP_OPTION_SECURE_PROTOCOLS") != std::string::npos &&
                   client_cpp.find("WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_2") != std::string::npos &&
                   client_cpp.find("ERROR_INVALID_PARAMETER") != std::string::npos &&
                   client_cpp.find("WINHTTP_FLAG_SECURE") != std::string::npos,
               "telemetry client: redirects NEVER (fail-closed) + TLS 1.2|1.3 with 1.2 fallback");
    TEST_CHECK(client_cpp.find("WINHTTP_DISABLE_COOKIES") != std::string::npos &&
                   client_cpp.find("WINHTTP_DISABLE_AUTHENTICATION") != std::string::npos &&
                   client_cpp.find("L\"POST\"") != std::string::npos &&
                   client_cpp.find("L\"EmebalaChat/\"") != std::string::npos,
               "telemetry client: POST only, cookies/auth disabled, UA EmebalaChat/<ver>");
    TEST_CHECK(client_cpp.find("L\"Authorization") == std::string::npos &&
                   client_cpp.find("\"Authorization:") == std::string::npos,
               "telemetry client: no Authorization header anywhere");

    // 270101 W1R-DRIFT-15: the production transport uses the same tested header
    // builder, and no diagnostic call can print the header name or token macro.
    const std::size_t token_headers =
        client_cpp.find("BuildTelemetryRequestHeaders(EMEBALA_TELEMETRY_TOKEN)");
    const std::size_t add_headers = client_cpp.find("::WinHttpAddRequestHeaders(");
    const std::size_t headers_arg = client_cpp.find("headers.c_str()", add_headers);
    const std::size_t send_request = client_cpp.find("::WinHttpSendRequest(");
    TEST_CHECK(token_headers != std::string::npos &&
                   add_headers != std::string::npos &&
                   headers_arg != std::string::npos &&
                   send_request != std::string::npos &&
                   token_headers < add_headers && add_headers < headers_arg &&
                   headers_arg < send_request,
               "270101 W1R-DRIFT-15: real PostPing adds the built token header before send");
    TEST_CHECK(payload_cpp.find("L\"x-emebala-token: \"") != std::string::npos &&
                   payload_cpp.find("if (token != nullptr && token[0] != L'\\0')") !=
                       std::string::npos,
               "270101 W1R-DRIFT-15: the header builder omits an empty token");
    TEST_CHECK(!telemetry_test_detail::DiagCallContains(client_cpp, "EMEBALA_TELEMETRY_TOKEN") &&
                   !telemetry_test_detail::DiagCallContains(client_cpp, "x-emebala-token") &&
                   !telemetry_test_detail::DiagCallContains(client_cpp, "token") &&
                   !telemetry_test_detail::DiagCallContains(client_cpp, "headers") &&
                   !telemetry_test_detail::DiagCallContains(payload_cpp, "EMEBALA_TELEMETRY_TOKEN") &&
                   !telemetry_test_detail::DiagCallContains(payload_cpp, "x-emebala-token") &&
                   !telemetry_test_detail::DiagCallContains(payload_cpp, "token") &&
                   !telemetry_test_detail::DiagCallContains(payload_cpp, "headers"),
               "270101 W1R-DRIFT-15: DIAG calls never contain the token header or value");
    TEST_CHECK(client_cpp.find("WinHttpSetTimeouts(session, 500, 1500, 1000, 2000)") !=
                   std::string::npos,
               "telemetry client: phase timeouts sum to the <= 5 s budget");
    TEST_CHECK(client_cpp.find("THREAD_PRIORITY_LOWEST") != std::string::npos &&
                   client_cpp.find("kTelemetryMaxResponseBytes") != std::string::npos,
               "telemetry client: low-priority background send + 4 KiB response cap");
    TEST_CHECK(payload_hpp.find("\"telemetry.emebala.org\"") != std::string::npos &&
                   payload_hpp.find("\"/v1/ping\"") != std::string::npos &&
                   payload_hpp.find("RATE_LIMIT_KV") == std::string::npos,
               "telemetry payload: endpoint is a compile-time fixed HTTPS host/path");

    // Absolute monotonic 5 s deadline (remediation P1-4): steady_clock budget
    // + watchdog aborting the handle + read-loop expiry checks.
    TEST_CHECK(payload_hpp.find("kTelemetryWireDeadlineMs = 5000") != std::string::npos &&
                   client_cpp.find("std::chrono::steady_clock::now() +\n"
                                   "        std::chrono::milliseconds(kTelemetryWireDeadlineMs)") !=
                       std::string::npos &&
                   client_cpp.find("RunTransportBounded") != std::string::npos &&
                   client_cpp.find("WinHttpTelemetryTransport::AbortCurrent();") != std::string::npos &&
                   client_cpp.find("const auto expired = [&deadline]() {") != std::string::npos &&
                   client_cpp.find("expired();") != std::string::npos,
               "telemetry client: one absolute 5 s monotonic deadline with abort/close at expiry");

    // Handle race (remediation P2-5): every state_->handle read is under mu.
    TEST_CHECK(client_cpp.find("std::lock_guard<std::mutex> lock(state_->mu);\n"
                               "        return state_->closed_by_abort ? nullptr : state_->handle;") !=
                   std::string::npos,
               "telemetry client: ScopedTelemetryRequest::get() reads state_->handle under state_->mu");
    TEST_CHECK(client_cpp.find("return state_->closed_by_abort ? nullptr : state_->handle;") !=
                       std::string::npos &&
                   client_cpp.find("HINTERNET get() const {\n        if (!state_) return nullptr;") !=
                       std::string::npos,
               "telemetry client: the handle accessor is the single locked reader");

    // Withdrawal re-arm race (remediation P2-6): re-check consent after the
    // abort latch re-arm inside StartSendAsync + a worker-side consent gate.
    TEST_CHECK(client_cpp.find("abort_.store(false, std::memory_order_release);") !=
                       std::string::npos &&
                   client_cpp.find("if (RuntimeTelemetryConsent() != TelemetryConsent::Granted ||\n"
                                   "            abort_.load(std::memory_order_acquire)) {") !=
                       std::string::npos &&
                   client_cpp.find("RuntimeTelemetryConsent() != TelemetryConsent::Granted) {\n"
                                   "                response.transport_failed = true; // zero network sends") !=
                       std::string::npos,
               "telemetry client: consent is re-checked after the abort re-arm and in the worker");

    // Consent withdrawal cancels in-flight (R2-16 parity) + service shutdown.
    TEST_CHECK(client_cpp.find("if (consent != TelemetryConsent::Granted) {") !=
                       std::string::npos &&
                   client_cpp.find("CancelInFlightTelemetry();") != std::string::npos,
               "telemetry client: non-granted consent immediately cancels in-flight sends");

    // main.cpp ordering: login latch BEFORE the modal, persist BEFORE send;
    // fresh-install precedence; captured date threading; completion callback;
    // shutdown sweep; hub after_apply send.
    {
        const std::size_t latch_set = main_cpp.find("config.SetTelemetryPromptShown(true);");
        const std::size_t latch_save = main_cpp.find("config.SaveToFile()", latch_set);
        const std::size_t modal_show = main_cpp.find("ShowTelemetryConsentDialog(");
        TEST_CHECK(latch_set != std::string::npos && latch_save != std::string::npos &&
                       modal_show != std::string::npos &&
                       latch_set < latch_save && latch_save < modal_show,
                   "main: the prompt latch is persisted BEFORE the modal is displayed");
        TEST_CHECK(main_cpp.find("DecideTelemetryConsentModal(\n"
                                 "            privacy_notice_fired_this_run, effective, config.telemetry_prompt_shown)") !=
                       std::string::npos,
                   "main: the modal trigger uses the fresh-install + prompt-latch decision");
        const std::size_t persist = main_cpp.find("PersistTelemetryConsentChoice(");
        const std::size_t start = main_cpp.find("StartSendAsync(", persist);
        TEST_CHECK(persist != std::string::npos && start != std::string::npos &&
                       persist < start,
                   "main: consent is persisted BEFORE the background send starts "
                   "(send-after-persist ordering)");
        TEST_CHECK(main_cpp.find("StampTelemetryAttemptForToday(config, today_utc)") !=
                       std::string::npos &&
                       main_cpp.find("RecordTelemetrySendSuccess(config, captured_date)") !=
                           std::string::npos,
                   "main: attempt cap stamped before the send; last-sent only from the 2xx callback");
        // 270101 WAVE-D Phase 3: the completion arm is ControllerWndProc's, in
        // src/app_controller.cpp.
        std::string ctrl_cpp;
        const bool ctrl_read = ReadAppControllerSrc(ctrl_cpp);
        TEST_CHECK(ctrl_read && ctrl_cpp.find("kMsgTelemetryStateChanged") != std::string::npos &&
                       ctrl_cpp.find("emebalachat::RefreshLiveTelemetrySection();") !=
                           std::string::npos,
                   "main: completion posts kMsgTelemetryStateChanged -> RefreshLiveTelemetrySection");
        TEST_CHECK(main_cpp.find("TelemetryService::Instance().Shutdown();") != std::string::npos &&
                       main_cpp.find("SetCompletionCallback(nullptr);") != std::string::npos,
                   "main: shutdown sweep cancels + joins and clears the completion callback");
        TEST_CHECK(main_cpp.find("result.telemetry_send_utc_date") != std::string::npos &&
                       main_cpp.find("engine.GetActiveBuiltinModelIdentity(), send_date)") !=
                           std::string::npos,
                   "main: hub after_apply threads the hub's captured UTC date into payload + sender");
        TEST_CHECK(main_cpp.find("SetRuntimeTelemetryConsent(") != std::string::npos &&
                       main_cpp.find("EffectiveTelemetryConsent(") != std::string::npos,
                   "main: runtime gate seeded from the persisted effective consent");
    }

    // Hub: ONE captured date, runtime push + record + attempt BEFORE save,
    // failed-save revert incl. last-sent/last-attempt, radio order.
    {
        const std::size_t apply_call =
            hub_cpp.find("ApplyHubTelemetryConsentToConfig(\n        *st->config, plan.telemetry_consent, tel_moved, telemetry_today)");
        const std::size_t save_pos = hub_cpp.find("bool save_failed = false;");
        TEST_CHECK(apply_call != std::string::npos && save_pos != std::string::npos &&
                       apply_call < save_pos,
                   "hub: telemetry runtime push + record + attempt stamp happen before SaveToFile");
        TEST_CHECK(hub_cpp.find("const std::string telemetry_today = HubTelemetryTodayUtc();") !=
                       std::string::npos &&
                       hub_cpp.find("result.telemetry_send_utc_date = tel_outcome.send_utc_date;") !=
                           std::string::npos,
                   "hub: ONE captured UTC date spans decision, persistence and after_apply");
        TEST_CHECK(hub_cpp.find("SetTelemetryConsentRecord(tel_consent_before") !=
                       std::string::npos &&
                   hub_cpp.find("SetTelemetryLastSentUtcDate(tel_last_sent_before)") !=
                       std::string::npos &&
                   hub_cpp.find("SetTelemetryLastAttemptUtcDate(tel_last_attempt_before)") !=
                       std::string::npos,
                   "hub: failed-save arm reverts consent record + last-sent + last-attempt "
                   "(runtime fails closed)");
        TEST_CHECK(hub_cpp.find("ShowHubTelemetryPreview(") != std::string::npos &&
                       hub_cpp.find("BuildHubTelemetryPreviewJson(") != std::string::npos,
                   "hub: Preview Exact JSON uses the shared collector + builder");
        TEST_CHECK(hub_cpp.find("plan.telemetry_consent != seed.telemetry_consent_persisted") !=
                       std::string::npos,
                   "hub: the fold diffs the visible token against the persisted mirror");
    }

    // Dialog: exact-match URL gate (remediation LOW).
    TEST_CHECK(dialog_cpp.find("std::strcmp(url, telemetry::kTelemetrySourceUrl) == 0") !=
                       std::string::npos &&
                   dialog_cpp.find("std::strcmp(url, telemetry::kTelemetryPrivacyPolicyUrl) == 0") !=
                       std::string::npos,
               "consent dialog: OpenFixedUrl exact-matches the two allowed constants");

    // Worker contract (telemetry/worker.js): strict POST-only /v1/ping,
    // required valid Content-Length <= 1024 BEFORE reading the body, exact-key
    // allowlist, +-1 day server-date window, isolated Analytics Engine binding.
    TEST_CHECK(worker_js.find("url.pathname !== \"/v1/ping\"") != std::string::npos &&
                   worker_js.find("request.method !== \"POST\"") != std::string::npos &&
                   worker_js.find("application/json") != std::string::npos,
               "worker: strict POST-only /v1/ping + application/json");
    TEST_CHECK(worker_js.find("MAX_BODY_BYTES = 1024") != std::string::npos &&
                   worker_js.find("plainResponse(413)") != std::string::npos &&
                   worker_js.find("hasExactKeys(value, ALLOWED_KEYS)") != std::string::npos &&
                   worker_js.find("hasExactKeys(value.providers, ALLOWED_PROVIDER_KEYS)") !=
                       std::string::npos,
               "worker: 1024 B cap + exact-key allowlist (additionalProperties:false)");
    TEST_CHECK(worker_js.find("const declaredLength = request.headers.get(\"content-length\");") !=
                       std::string::npos &&
                   worker_js.find("if (declaredLength === null) return plainResponse(413);") !=
                       std::string::npos &&
                   worker_js.find("if (!Number.isInteger(declared) || declared <= 0 || declared > MAX_BODY_BYTES) {") !=
                       std::string::npos,
               "worker: a valid Content-Length <= 1024 is required BEFORE reading the body");
    TEST_CHECK(worker_js.find("const todayMs = Date.UTC(now.getUTCFullYear(), now.getUTCMonth(), now.getUTCDate());") !=
                       std::string::npos &&
                   worker_js.find("Math.abs(dateMs - todayMs) > dayMs") != std::string::npos,
               "worker: utc_date must be within +-1 day of the server UTC DATE");
    TEST_CHECK(worker_js.find("indexes: [\"emebala_telemetry\"]") != std::string::npos &&
                   worker_js.find("env.TELEMETRY_AE.writeDataPoint") != std::string::npos,
               "worker: constant sampling index + Analytics Engine dataset binding");
    TEST_CHECK(worker_js.find("\"Access-Control-Allow-Origin\":") == std::string::npos,
               "worker: no Access-Control-Allow-Origin header is emitted");
    TEST_CHECK(wrangler_toml.find("dataset = \"emebala_telemetry\"") != std::string::npos &&
                   wrangler_toml.find("custom_domain = true") != std::string::npos &&
                   wrangler_toml.find("\n[[kv_namespaces]]") == std::string::npos,
               "wrangler: isolated Analytics Engine binding, custom domain, NO KV namespace");

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] telemetry source + worker pins completed." << std::endl;
    } else {
        std::cout << "[FAIL] telemetry source + worker pins: "
                  << (g_failed_count - failures_before) << " check(s) failed." << std::endl;
    }
}

void RunTelemetrySuite() {
    TestTelemetryCmakeWiring();
    TestTelemetryPayloadBuilder();
    TestTelemetryClassification();
    TestTelemetryTokenHeader();
    TestTelemetryConsentStateMachine();
    TestTelemetryCountingTransport();
    TestTelemetryConfigKeys();
    TestTelemetryI18n();
    TestTelemetryDialogAndPreview();
    TestTelemetryHubSection();
    TestTelemetrySourcePins();
}

#else // EMEBALA_DISABLE_TELEMETRY

void RunTelemetrySuite() {
    TestTelemetryCmakeWiring();
    std::cout << "[PASS] telemetry disabled build: kill-switch pins only." << std::endl;
}

#endif // EMEBALA_DISABLE_TELEMETRY

} // namespace telemetry_tests
