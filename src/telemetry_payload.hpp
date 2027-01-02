#pragma once

// ---------------------------------------------------------------------------
// telemetry_payload (261226_0001 Wave 4a Unit G, T4a telemetry, blueprint §4.3)
//
// The ONE payload builder for the anonymous daily ping: the modal's live
// preview, the Hub Tab 4 preview, and the WinHTTP sender all call
// BuildTelemetryPayload() over inputs produced by
// CollectTelemetryPayloadInput(), so a preview can never lie about what is
// sent.
//
// STRICT ALLOWLIST (schema 1). Every value is an enum-derived constant; no
// free-form user string can ever reach the wire except the compile-time app
// version and the system UTC date, both sanitized here. NEVER serialized:
// user_id, email, jwt, install_id/UUID, machine_guid, MAC, hostname, Windows
// username, SID, raw IP, translation text, language pairs, window titles,
// process names, keystroke/char counts, sub-day timestamps, raw model_path,
// files[0], user_model_id, openai.base_url, API keys, or custom free-text
// model names. The unit suite pins this list against the emitted JSON.
//
// Compile-time kill switch: when the build is configured with
// -DEMEBALA_TELEMETRY=OFF the core defines EMEBALA_DISABLE_TELEMETRY and
// excludes this translation unit entirely (CMakeLists.txt).
// ---------------------------------------------------------------------------

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

namespace emebalachat {

struct AppConfig;
struct BuiltinModelIdentity;

namespace telemetry {

// ---- protocol constants (blueprint §4.3 / §4.4) ---------------------------

inline constexpr int kTelemetrySchemaVersion = 1;
inline constexpr const char* kTelemetryAppId = "emebala-chat";
// D1 consent-record policy version (telemetry_policy_version). Bump only with
// a copy/purpose change that requires fresh consent.
inline constexpr const char* kTelemetryPolicyVersion = "2026-12-26";
// SHA-256 (64 lowercase hex) of CanonicalTelemetrySchemaDocument(). Compile-time
// constant so config.cpp can compare telemetry_schema_hash in BOTH build modes
// (EMEBALA_TELEMETRY=OFF excludes telemetry_payload.cpp). Pinned equal to
// TelemetrySchemaHashHex() by the unit suite.
inline constexpr const char* kTelemetrySchemaHash =
    "df54fc1ce4f5e64fb6b3a71761cff1532e76ad1a48f9e4b64faaf26d6e7f00f3";

// Absolute wire deadline (261226_0001 Wave 4a remediation P1-4): ONE monotonic
// 5 s budget across the entire request (resolve/connect/send/receive AND the
// response drip loop), enforced by a watchdog that trips the abort latch and
// closes the in-flight WinHTTP handle.
inline constexpr int kTelemetryWireDeadlineMs = 5000;

// Compile-time fixed HTTPS endpoint (§4.4): never configurable at runtime.
inline constexpr const char* kTelemetryEndpointHost = "telemetry.emebala.org";
inline constexpr const char* kTelemetryEndpointPath = "/v1/ping";
inline constexpr unsigned short kTelemetryEndpointPort = 443;

// Collector caps (§4.4). The payload is ~320 bytes by construction; the server
// caps at 1024 B and rejects anything larger or unknown-keyed.
inline constexpr std::size_t kTelemetryMaxPayloadBytes = 1024;
inline constexpr std::size_t kTelemetryMaxResponseBytes = 4096;

// 270101 W1R-DRIFT-15: fixed request headers for the production transport.
// A null or empty token omits x-emebala-token; the compiled token is supplied
// by PostPing through EMEBALA_TELEMETRY_TOKEN. Pure and shared with tests.
std::wstring BuildTelemetryRequestHeaders(const wchar_t* token);

// Public links named by the consent modal (§4.5). Exact-match gated before
// any ShellExecuteW (the about-window external-link pattern).
inline constexpr const char* kTelemetrySourceUrl =
    "https://github.com/teamsunplaza/Emebalachat";
inline constexpr const char* kTelemetryPrivacyPolicyUrl =
    "https://www.emebala.org/privacy";
inline constexpr const char* kTelemetryContactEmail = "teamsunplaza@gmail.com";

// ---- allowlisted enums (§4.3) ---------------------------------------------

enum class TelemetryOsFamily : unsigned char { Win10, Win11, Other };
enum class TelemetryGpuClass : unsigned char { CudaUsed, VulkanUsed, CpuOnly, Unknown };
enum class TelemetryEngineMode : unsigned char { Auto, Local, Google, OpenAi, UserGguf };
enum class TelemetryBuiltinModel : unsigned char {
    HyMt3,
    HyMt2,
    FamilyOnly,
    Absent,
    Unknown
};
enum class TelemetryUserGgufBucket : unsigned char {
    None,
    Lt2Gb,
    Gb2To5,
    Gt5Gb,
    UnknownBucket
};
enum class TelemetryOpenAiClass : unsigned char {
    None,
    OpenAiOfficial,
    AnthropicCompat,
    GoogleGeminiCompat,
    OpenRouter,
    LocalLoopback,
    OtherHttps,
    OtherHttp
};

const char* TelemetryOsFamilyName(TelemetryOsFamily value);
const char* TelemetryGpuClassName(TelemetryGpuClass value);
const char* TelemetryEngineModeName(TelemetryEngineMode value);
const char* TelemetryBuiltinModelName(TelemetryBuiltinModel value);
const char* TelemetryUserGgufBucketName(TelemetryUserGgufBucket value);
const char* TelemetryOpenAiClassName(TelemetryOpenAiClass value);

// ---- the payload input + the single builder -------------------------------

struct TelemetryPayloadInput {
    std::string app_ver;   // sanitized: [0-9A-Za-z._-]{1,32}, else "unknown"
    std::string utc_date;  // validated YYYY-MM-DD, else "1970-01-01"
    TelemetryOsFamily os_family = TelemetryOsFamily::Other;
    TelemetryGpuClass gpu_class = TelemetryGpuClass::Unknown;
    TelemetryEngineMode engine_mode = TelemetryEngineMode::Auto;
    // providers.*: boolean 0|1 ("used today?"), never a call count.
    bool provider_local_builtin = false;
    bool provider_user_gguf = false;
    bool provider_google = false;
    bool provider_openai_compat = false;
    TelemetryBuiltinModel builtin_model = TelemetryBuiltinModel::Unknown;
    TelemetryUserGgufBucket user_gguf_bucket = TelemetryUserGgufBucket::None;
    TelemetryOpenAiClass openai_provider_class = TelemetryOpenAiClass::None;
};

// Emits the EXACT schema-1 JSON document (compact, field order = blueprint
// §4.3): schema, app, app_ver, utc_date, os_family, gpu_class, engine_mode,
// providers.{local_builtin,user_gguf,google,openai_compat}, builtin_model,
// user_gguf_bucket, openai_provider_class. Pure; the preview and the sender
// both call THIS function.
std::string BuildTelemetryPayload(const TelemetryPayloadInput& input);

// The canonical schema description whose SHA-256 is the local consent record
// telemetry_schema_hash (D1 amendment: Art. 7(1) demonstration). A future
// schema change alters this document, the hash, and the recorded version.
const char* CanonicalTelemetrySchemaDocument();
// 64 lowercase hex chars (CNG SHA-256 of CanonicalTelemetrySchemaDocument()).
std::string TelemetrySchemaHashHex();

// ---- pure classification helpers ------------------------------------------

// base_url -> provider class, CLIENT-SIDE only: the URL never leaves the PC.
// Empty/invalid -> None. Scheme and host compared case-insensitively; userinfo,
// path, query and port are ignored for the class (a loopback host is local
// regardless of scheme/port).
TelemetryOpenAiClass ClassifyOpenAiProviderUrl(std::string_view base_url);

// File-SIZE bucket only (never a filename): < 2 GiB, 2..5 GiB, > 5 GiB.
constexpr std::uint64_t kUserGgufLt2GbBytes = 2ull * 1024ull * 1024ull * 1024ull;
constexpr std::uint64_t kUserGgufGt5GbBytes = 5ull * 1024ull * 1024ull * 1024ull;
TelemetryUserGgufBucket ClassifyUserGgufSizeBytes(bool size_known,
                                                  std::uint64_t size_bytes);

TelemetryEngineMode ParseTelemetryEngineMode(std::string_view token);
TelemetryBuiltinModel ClassifyBuiltinModelIdentity(const BuiltinModelIdentity& identity);

// Strict "YYYY-MM-DD" grammar (10 chars, digits, separator '-', month 1..12,
// day 1..31). Inline so config.cpp (which must also validate the persisted
// telemetry_last_sent_utc_date even in EMEBALA_TELEMETRY=OFF builds) and the
// rate-cap tests share ONE definition.
inline bool IsValidTelemetryUtcDate(std::string_view date) {
    if (date.size() != 10) return false;
    if (date[4] != '-' || date[7] != '-') return false;
    for (std::size_t i = 0; i < date.size(); ++i) {
        if (i == 4 || i == 7) continue;
        if (date[i] < '0' || date[i] > '9') return false;
    }
    const int month = (date[5] - '0') * 10 + (date[6] - '0');
    const int day = (date[8] - '0') * 10 + (date[9] - '0');
    return month >= 1 && month <= 12 && day >= 1 && day <= 31;
}

// ---- runtime probes (side effects confined to these three) ----------------

// OS family from RtlGetVersion build number: >= 22000 win11, >= 10240 win10,
// otherwise (or probe failure) "other". Never a build number on the wire.
TelemetryOsFamily DetectTelemetryOsFamily();

// Best-effort GPU mode classification mirroring the worker's RT-C gate: the
// EMEBALA_MT_GPU override, the 1.5 GiB DXGI free-VRAM floor, and the presence
// of the CUDA / Vulkan runtime DLLs. Pure decision core exported below.
enum class TelemetryGpuOverride : int { Auto = -1, ForceCpu = 0, ForceGpu = 1 };
TelemetryGpuClass ClassifyTelemetryGpuClass(TelemetryGpuOverride override_mode,
                                            bool dxgi_ok,
                                            std::uint64_t free_vram_bytes,
                                            bool cuda_runtime_present,
                                            bool vulkan_runtime_present);
TelemetryGpuClass ProbeTelemetryGpuClass();

// System clock, UTC. date = "YYYY-MM-DD"; timestamp = "YYYY-MM-DDTHH:MM:SSZ".
std::string CurrentUtcDateUtf8();
std::string CurrentUtcTimestampIso();

// ---- session provider usage bits (in-memory ONLY, resets each process) ----

enum class TelemetryProvider : unsigned {
    LocalBuiltin = 0,
    UserGguf = 1,
    Google = 2,
    OpenAiCompat = 3,
};
void NoteTelemetryProviderUsed(TelemetryProvider provider);
void NoteTelemetryProviderUsedForEngine(std::string_view engine_token);
unsigned TelemetryProviderBits();
void ResetTelemetryProviderBitsForTest();

// ---- collector from the live config + built-in identity -------------------
// Used by the modal preview, the Hub preview, and the sender alike. Reads a
// locked config snapshot, the locked OpenAI block, the built-in identity, the
// user-GGUF registry size (bytes only), the OS/GPU probes, and the session
// provider bits. Nothing returned here can carry a banned field: every value
// is an enum or a sanitized constant.
// `utc_date_override`: the ONE UTC date the caller captured for this send
// (remediation P1-2: the rate-cap decision, persistence, payload and sender
// share one captured date, so a midnight rollover cannot split them). Empty
// (preview / tests) reads the system clock; an invalid override falls back to
// the system clock so an invalid date can never reach the wire.
TelemetryPayloadInput CollectTelemetryPayloadInput(const AppConfig& config,
                                                   const BuiltinModelIdentity& identity,
                                                   std::string_view utc_date_override = {});

} // namespace telemetry
} // namespace emebalachat
