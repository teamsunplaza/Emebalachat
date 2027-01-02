// ---------------------------------------------------------------------------
// telemetry_payload.cpp (261226_0001 Wave 4a Unit G, T4a telemetry)
// See the header contract. Pure builder + classifiers + the three runtime
// probes (OS family, GPU class, UTC clock) + the config collector.
// ---------------------------------------------------------------------------

#include "telemetry_payload.hpp"

#include <atomic>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <string>
#include <system_error>

#include <windows.h>
#include <bcrypt.h>
#include <dxgi.h>
#include <dxgi1_4.h>

#include "config.hpp"
#include "engine_host_json_util.hpp"
#include "engine_host_registry.hpp"
#include "openai_compatible_client.hpp"
#include "ui/builtin_model_identity.hpp"
#include "version.hpp"

namespace emebalachat {
namespace telemetry {

namespace {

constexpr std::uint64_t kGpuFreeVramFloorBytes = 1536ull * 1024ull * 1024ull;

std::atomic<unsigned> g_provider_bits{0};

bool EqualsIgnoreCaseAscii(std::string_view a, std::string_view b) {
    if (a.size() != b.size()) return false;
    for (std::size_t i = 0; i < a.size(); ++i) {
        char ca = a[i];
        char cb = b[i];
        if (ca >= 'A' && ca <= 'Z') ca = static_cast<char>(ca - 'A' + 'a');
        if (cb >= 'A' && cb <= 'Z') cb = static_cast<char>(cb - 'A' + 'a');
        if (ca != cb) return false;
    }
    return true;
}

std::string LowerAscii(std::string_view s) {
    std::string out;
    out.reserve(s.size());
    for (const char ch : s) {
        out += (ch >= 'A' && ch <= 'Z') ? static_cast<char>(ch - 'A' + 'a') : ch;
    }
    return out;
}

std::string SanitizeAppVersion(std::string_view raw) {
    if (raw.empty() || raw.size() > 32) return "unknown";
    std::string out;
    out.reserve(raw.size());
    for (const char ch : raw) {
        const bool ok = (ch >= '0' && ch <= '9') || (ch >= 'A' && ch <= 'Z') ||
                        (ch >= 'a' && ch <= 'z') || ch == '.' || ch == '_' ||
                        ch == '-';
        if (!ok) return "unknown";
        out += ch;
    }
    return out;
}

} // namespace

// ---- request headers -------------------------------------------------------

std::wstring BuildTelemetryRequestHeaders(const wchar_t* token) {
    std::wstring headers =
        L"Content-Type: application/json\r\nAccept: application/json\r\n";
    if (token != nullptr && token[0] != L'\0') {
        headers += L"x-emebala-token: ";
        headers += token;
        headers += L"\r\n";
    }
    return headers;
}

// ---- enum -> wire tokens --------------------------------------------------

const char* TelemetryOsFamilyName(TelemetryOsFamily value) {
    switch (value) {
        case TelemetryOsFamily::Win10: return "win10";
        case TelemetryOsFamily::Win11: return "win11";
        case TelemetryOsFamily::Other:
        default: return "other";
    }
}

const char* TelemetryGpuClassName(TelemetryGpuClass value) {
    switch (value) {
        case TelemetryGpuClass::CudaUsed: return "cuda_used";
        case TelemetryGpuClass::VulkanUsed: return "vulkan_used";
        case TelemetryGpuClass::CpuOnly: return "cpu_only";
        case TelemetryGpuClass::Unknown:
        default: return "unknown";
    }
}

const char* TelemetryEngineModeName(TelemetryEngineMode value) {
    switch (value) {
        case TelemetryEngineMode::Auto: return "auto";
        case TelemetryEngineMode::Local: return "local";
        case TelemetryEngineMode::Google: return "google";
        case TelemetryEngineMode::OpenAi: return "openai";
        case TelemetryEngineMode::UserGguf: return "user_gguf";
        default: return "auto";
    }
}

const char* TelemetryBuiltinModelName(TelemetryBuiltinModel value) {
    switch (value) {
        case TelemetryBuiltinModel::HyMt3: return "hy-mt3-1.8b-q8_0";
        case TelemetryBuiltinModel::HyMt2: return "hy-mt2-1.8b-q8_0";
        case TelemetryBuiltinModel::FamilyOnly: return "builtin-family-only";
        case TelemetryBuiltinModel::Absent: return "builtin-absent";
        case TelemetryBuiltinModel::Unknown:
        default: return "builtin-unknown";
    }
}

const char* TelemetryUserGgufBucketName(TelemetryUserGgufBucket value) {
    switch (value) {
        case TelemetryUserGgufBucket::None: return "none";
        case TelemetryUserGgufBucket::Lt2Gb: return "custom_lt_2gb";
        case TelemetryUserGgufBucket::Gb2To5: return "custom_2_5gb";
        case TelemetryUserGgufBucket::Gt5Gb: return "custom_gt_5gb";
        case TelemetryUserGgufBucket::UnknownBucket:
        default: return "custom_unknown";
    }
}

const char* TelemetryOpenAiClassName(TelemetryOpenAiClass value) {
    switch (value) {
        case TelemetryOpenAiClass::OpenAiOfficial: return "openai_official";
        case TelemetryOpenAiClass::AnthropicCompat: return "anthropic_compat";
        case TelemetryOpenAiClass::GoogleGeminiCompat: return "google_gemini_compat";
        case TelemetryOpenAiClass::OpenRouter: return "openrouter";
        case TelemetryOpenAiClass::LocalLoopback: return "local_loopback";
        case TelemetryOpenAiClass::OtherHttps: return "other_https";
        case TelemetryOpenAiClass::OtherHttp: return "other_http";
        case TelemetryOpenAiClass::None:
        default: return "none";
    }
}

// ---- the single payload builder -------------------------------------------

std::string BuildTelemetryPayload(const TelemetryPayloadInput& input) {
    const std::string app_ver = SanitizeAppVersion(input.app_ver);
    const std::string utc_date =
        IsValidTelemetryUtcDate(input.utc_date) ? input.utc_date
                                                : std::string("1970-01-01");
    std::string out;
    out.reserve(384);
    out += "{";
    out += "\"schema\":";
    out += std::to_string(kTelemetrySchemaVersion);
    out += ",\"app\":\"";
    out += kTelemetryAppId;
    out += "\",\"app_ver\":\"";
    out += app_ver;
    out += "\",\"utc_date\":\"";
    out += utc_date;
    out += "\",\"os_family\":\"";
    out += TelemetryOsFamilyName(input.os_family);
    out += "\",\"gpu_class\":\"";
    out += TelemetryGpuClassName(input.gpu_class);
    out += "\",\"engine_mode\":\"";
    out += TelemetryEngineModeName(input.engine_mode);
    out += "\",\"providers\":{\"local_builtin\":";
    out += input.provider_local_builtin ? "1" : "0";
    out += ",\"user_gguf\":";
    out += input.provider_user_gguf ? "1" : "0";
    out += ",\"google\":";
    out += input.provider_google ? "1" : "0";
    out += ",\"openai_compat\":";
    out += input.provider_openai_compat ? "1" : "0";
    out += "},\"builtin_model\":\"";
    out += TelemetryBuiltinModelName(input.builtin_model);
    out += "\",\"user_gguf_bucket\":\"";
    out += TelemetryUserGgufBucketName(input.user_gguf_bucket);
    out += "\",\"openai_provider_class\":\"";
    out += TelemetryOpenAiClassName(input.openai_provider_class);
    out += "\"}";
    return out;
}

const char* CanonicalTelemetrySchemaDocument() {
    return "emebala-telemetry-schema=1;"
           "app=emebala-chat;"
           "keys=schema,app,app_ver,utc_date,os_family,gpu_class,engine_mode,"
           "providers.local_builtin,providers.user_gguf,providers.google,"
           "providers.openai_compat,builtin_model,user_gguf_bucket,"
           "openai_provider_class;"
           "os_family=win10|win11|other;"
           "gpu_class=cuda_used|vulkan_used|cpu_only|unknown;"
           "engine_mode=auto|local|google|openai|user_gguf;"
           "builtin_model=hy-mt3-1.8b-q8_0|hy-mt2-1.8b-q8_0|"
           "builtin-family-only|builtin-absent|builtin-unknown;"
           "user_gguf_bucket=none|custom_lt_2gb|custom_2_5gb|custom_gt_5gb|"
           "custom_unknown;"
           "openai_provider_class=none|openai_official|anthropic_compat|"
           "google_gemini_compat|openrouter|local_loopback|other_https|"
           "other_http";
}

std::string TelemetrySchemaHashHex() {
    const char* doc = CanonicalTelemetrySchemaDocument();
    const ULONG doc_len = static_cast<ULONG>(std::strlen(doc));
    unsigned char digest[32] = {};
    BCRYPT_ALG_HANDLE alg = nullptr;
    if (::BCryptOpenAlgorithmProvider(&alg, BCRYPT_SHA256_ALGORITHM, nullptr, 0) < 0) {
        return std::string();
    }
    BCRYPT_HASH_HANDLE hash = nullptr;
    bool ok = false;
    if (::BCryptCreateHash(alg, &hash, nullptr, 0, nullptr, 0, 0) >= 0) {
        ok = ::BCryptHashData(hash, reinterpret_cast<PUCHAR>(const_cast<char*>(doc)),
                              doc_len, 0) >= 0 &&
             ::BCryptFinishHash(hash, digest, sizeof(digest), 0) >= 0;
        ::BCryptDestroyHash(hash);
    }
    ::BCryptCloseAlgorithmProvider(alg, 0);
    if (!ok) return std::string(kTelemetrySchemaHash);
    static const char kHex[] = "0123456789abcdef";
    std::string out;
    out.reserve(64);
    for (const unsigned char byte : digest) {
        out += kHex[(byte >> 4) & 0x0F];
        out += kHex[byte & 0x0F];
    }
    return out;
}

// ---- pure classifiers -----------------------------------------------------

TelemetryOpenAiClass ClassifyOpenAiProviderUrl(std::string_view base_url) {
    // Trim ASCII spaces.
    while (!base_url.empty() && (base_url.front() == ' ' || base_url.front() == '\t')) {
        base_url.remove_prefix(1);
    }
    while (!base_url.empty() && (base_url.back() == ' ' || base_url.back() == '\t' ||
                                 base_url.back() == '\r' || base_url.back() == '\n')) {
        base_url.remove_suffix(1);
    }
    const std::size_t scheme_pos = base_url.find("://");
    if (scheme_pos == std::string_view::npos) return TelemetryOpenAiClass::None;
    const std::string_view scheme = base_url.substr(0, scheme_pos);
    const bool is_https = EqualsIgnoreCaseAscii(scheme, "https");
    const bool is_http = EqualsIgnoreCaseAscii(scheme, "http");
    if (!is_https && !is_http) return TelemetryOpenAiClass::None;

    std::string_view rest = base_url.substr(scheme_pos + 3);
    const std::size_t authority_end = rest.find_first_of("/?#");
    if (authority_end != std::string_view::npos) rest = rest.substr(0, authority_end);
    if (rest.empty()) return TelemetryOpenAiClass::None;

    // Strip userinfo: everything up to the LAST '@' in the authority.
    const std::size_t at = rest.rfind('@');
    if (at != std::string_view::npos) rest = rest.substr(at + 1);
    if (rest.empty()) return TelemetryOpenAiClass::None;

    // Host extraction: bracketed IPv6 literal or host[:port].
    std::string host;
    if (rest.front() == '[') {
        const std::size_t close = rest.find(']');
        if (close == std::string_view::npos) return TelemetryOpenAiClass::None;
        host = LowerAscii(rest.substr(1, close - 1));
    } else {
        const std::size_t colon = rest.find(':');
        host = LowerAscii(colon == std::string_view::npos ? rest : rest.substr(0, colon));
    }
    if (host.empty()) return TelemetryOpenAiClass::None;

    // Loopback first: a local server is local regardless of scheme/port.
    if (host == "localhost" || host == "::1" || host == "0:0:0:0:0:0:0:1") {
        return TelemetryOpenAiClass::LocalLoopback;
    }
    // IPv4 loopback = 127.0.0.0/8 ONLY: the host must be a valid dotted-quad
    // (four decimal octets 0..255, no suffix) before "127." means loopback —
    // "127.evil.com" or "127.999.0.1" are NOT loopback.
    {
        int octets[4] = {0, 0, 0, 0};
        int octet_count = 0;
        std::size_t pos = 0;
        bool valid_quad = true;
        while (pos <= host.size()) {
            const std::size_t dot = host.find('.', pos);
            const std::string_view part =
                dot == std::string::npos ? std::string_view(host).substr(pos)
                                         : std::string_view(host).substr(pos, dot - pos);
            if (part.empty() || part.size() > 3 || octet_count >= 4) {
                valid_quad = false;
                break;
            }
            int value = 0;
            for (const char ch : part) {
                if (ch < '0' || ch > '9') {
                    valid_quad = false;
                    break;
                }
                value = value * 10 + (ch - '0');
            }
            if (!valid_quad || value > 255) {
                valid_quad = false;
                break;
            }
            octets[octet_count++] = value;
            if (dot == std::string::npos) break;
            pos = dot + 1;
        }
        if (valid_quad && octet_count == 4 && octets[0] == 127) {
            return TelemetryOpenAiClass::LocalLoopback;
        }
    }
    if (host == "api.openai.com") return TelemetryOpenAiClass::OpenAiOfficial;
    if (host == "api.anthropic.com") return TelemetryOpenAiClass::AnthropicCompat;
    if (host == "generativelanguage.googleapis.com") {
        return TelemetryOpenAiClass::GoogleGeminiCompat;
    }
    if (host == "openrouter.ai") return TelemetryOpenAiClass::OpenRouter;
    return is_https ? TelemetryOpenAiClass::OtherHttps
                    : TelemetryOpenAiClass::OtherHttp;
}

TelemetryUserGgufBucket ClassifyUserGgufSizeBytes(bool size_known,
                                                  std::uint64_t size_bytes) {
    if (!size_known || size_bytes == 0) return TelemetryUserGgufBucket::UnknownBucket;
    if (size_bytes < kUserGgufLt2GbBytes) return TelemetryUserGgufBucket::Lt2Gb;
    if (size_bytes <= kUserGgufGt5GbBytes) return TelemetryUserGgufBucket::Gb2To5;
    return TelemetryUserGgufBucket::Gt5Gb;
}

TelemetryEngineMode ParseTelemetryEngineMode(std::string_view token) {
    if (token == "local") return TelemetryEngineMode::Local;
    if (token == "google") return TelemetryEngineMode::Google;
    if (token == "openai") return TelemetryEngineMode::OpenAi;
    if (token == "user_gguf") return TelemetryEngineMode::UserGguf;
    return TelemetryEngineMode::Auto;
}

TelemetryBuiltinModel ClassifyBuiltinModelIdentity(const BuiltinModelIdentity& identity) {
    using enginehost::kBuiltinCanonicalStem;
    using enginehost::kBuiltinLegacyStem;
    switch (identity.status) {
        case BuiltinModelIdentityStatus::kOfficialStemKnown:
            if (identity.official_stem == kBuiltinCanonicalStem) {
                return TelemetryBuiltinModel::HyMt3;
            }
            if (identity.official_stem == kBuiltinLegacyStem) {
                return TelemetryBuiltinModel::HyMt2;
            }
            return TelemetryBuiltinModel::Unknown;
        case BuiltinModelIdentityStatus::kFamilyOnly:
            return TelemetryBuiltinModel::FamilyOnly;
        case BuiltinModelIdentityStatus::kAbsent:
            return TelemetryBuiltinModel::Absent;
        case BuiltinModelIdentityStatus::kUnknown:
        default:
            return TelemetryBuiltinModel::Unknown;
    }
}

// ---- runtime probes -------------------------------------------------------

TelemetryOsFamily DetectTelemetryOsFamily() {
    using RtlGetVersionFn = LONG(WINAPI*)(PRTL_OSVERSIONINFOW);
    const HMODULE ntdll = ::GetModuleHandleW(L"ntdll.dll");
    if (ntdll == nullptr) return TelemetryOsFamily::Other;
    const auto fn = reinterpret_cast<RtlGetVersionFn>(
        reinterpret_cast<void*>(::GetProcAddress(ntdll, "RtlGetVersion")));
    if (fn == nullptr) return TelemetryOsFamily::Other;
    RTL_OSVERSIONINFOW info{};
    info.dwOSVersionInfoSize = sizeof(info);
    if (fn(&info) != 0) return TelemetryOsFamily::Other;
    if (info.dwBuildNumber >= 22000u) return TelemetryOsFamily::Win11;
    if (info.dwBuildNumber >= 10240u) return TelemetryOsFamily::Win10;
    return TelemetryOsFamily::Other;
}

namespace {

bool QueryFreeVramBytes(std::uint64_t& out_free_bytes) {
    out_free_bytes = 0;
    struct ComReleaseGuard {
        IUnknown* p;
        ~ComReleaseGuard() {
            if (p) p->Release();
        }
    };
    IDXGIFactory1* factory_raw = nullptr;
    if (FAILED(::CreateDXGIFactory1(IID_PPV_ARGS(&factory_raw))) || factory_raw == nullptr) {
        return false;
    }
    ComReleaseGuard factory{factory_raw};
    IDXGIAdapter1* best = nullptr;
    unsigned long long best_dedicated = 0;
    for (UINT i = 0;; ++i) {
        IDXGIAdapter1* adapter = nullptr;
        const HRESULT enum_hr = factory_raw->EnumAdapters1(i, &adapter);
        if (enum_hr == DXGI_ERROR_NOT_FOUND) break;
        if (FAILED(enum_hr) || adapter == nullptr) {
            if (adapter) adapter->Release();
            break;
        }
        DXGI_ADAPTER_DESC1 desc{};
        const bool candidate =
            SUCCEEDED(adapter->GetDesc1(&desc)) &&
            (desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) == 0 &&
            desc.DedicatedVideoMemory > 0;
        if (candidate && desc.DedicatedVideoMemory > best_dedicated) {
            if (best) best->Release();
            best = adapter;
            best_dedicated = desc.DedicatedVideoMemory;
        } else {
            adapter->Release();
        }
    }
    if (best == nullptr) return false;
    IDXGIAdapter3* adapter3 = nullptr;
    const HRESULT qi_hr = best->QueryInterface(IID_PPV_ARGS(&adapter3));
    best->Release();
    if (FAILED(qi_hr) || adapter3 == nullptr) return false;
    ComReleaseGuard adapter3_guard{adapter3};
    DXGI_QUERY_VIDEO_MEMORY_INFO info{};
    if (FAILED(adapter3->QueryVideoMemoryInfo(0, DXGI_MEMORY_SEGMENT_GROUP_LOCAL, &info))) {
        return false;
    }
    out_free_bytes = info.Budget > info.CurrentUsage
                         ? static_cast<std::uint64_t>(info.Budget - info.CurrentUsage)
                         : 0ull;
    return true;
}

bool ModuleImagePresent(const wchar_t* dll_name) {
    // Data-file mapping only: never executes DllMain and unloads at once.
    const HMODULE mod = ::LoadLibraryExW(dll_name, nullptr, LOAD_LIBRARY_AS_DATAFILE);
    if (mod == nullptr) return false;
    ::FreeLibrary(mod);
    return true;
}

TelemetryGpuOverride ReadGpuOverrideEnv() {
    wchar_t buf[16] = {};
    const DWORD n = ::GetEnvironmentVariableW(L"EMEBALA_MT_GPU", buf, 16);
    if (n == 0 || n >= 16) return TelemetryGpuOverride::Auto;
    if (wcscmp(buf, L"0") == 0) return TelemetryGpuOverride::ForceCpu;
    if (wcscmp(buf, L"1") == 0) return TelemetryGpuOverride::ForceGpu;
    return TelemetryGpuOverride::Auto;
}

} // namespace

TelemetryGpuClass ClassifyTelemetryGpuClass(TelemetryGpuOverride override_mode,
                                            bool dxgi_ok,
                                            std::uint64_t free_vram_bytes,
                                            bool cuda_runtime_present,
                                            bool vulkan_runtime_present) {
    if (override_mode == TelemetryGpuOverride::ForceCpu) {
        return TelemetryGpuClass::CpuOnly;
    }
    const auto PickBackend = [&]() {
        if (cuda_runtime_present) return TelemetryGpuClass::CudaUsed;
        if (vulkan_runtime_present) return TelemetryGpuClass::VulkanUsed;
        return TelemetryGpuClass::CpuOnly;
    };
    if (override_mode == TelemetryGpuOverride::ForceGpu) {
        return PickBackend();
    }
    if (!dxgi_ok) return TelemetryGpuClass::Unknown;
    if (free_vram_bytes < kGpuFreeVramFloorBytes) return TelemetryGpuClass::CpuOnly;
    return PickBackend();
}

TelemetryGpuClass ProbeTelemetryGpuClass() {
    const TelemetryGpuOverride override_mode = ReadGpuOverrideEnv();
    std::uint64_t free_bytes = 0;
    const bool dxgi_ok = QueryFreeVramBytes(free_bytes);
    const bool cuda_runtime_present =
        ModuleImagePresent(L"cublas64_13.dll") ||
        ModuleImagePresent(L"cudart64_13.dll");
    const bool vulkan_runtime_present = ModuleImagePresent(L"vulkan-1.dll");
    return ClassifyTelemetryGpuClass(override_mode, dxgi_ok, free_bytes,
                                     cuda_runtime_present, vulkan_runtime_present);
}

std::string CurrentUtcDateUtf8() {
    SYSTEMTIME st{};
    ::GetSystemTime(&st);
    char buffer[16] = {};
    std::snprintf(buffer, sizeof(buffer), "%04u-%02u-%02u",
                  static_cast<unsigned>(st.wYear), static_cast<unsigned>(st.wMonth),
                  static_cast<unsigned>(st.wDay));
    return std::string(buffer);
}

std::string CurrentUtcTimestampIso() {
    SYSTEMTIME st{};
    ::GetSystemTime(&st);
    char buffer[24] = {};
    std::snprintf(buffer, sizeof(buffer), "%04u-%02u-%02uT%02u:%02u:%02uZ",
                  static_cast<unsigned>(st.wYear), static_cast<unsigned>(st.wMonth),
                  static_cast<unsigned>(st.wDay), static_cast<unsigned>(st.wHour),
                  static_cast<unsigned>(st.wMinute), static_cast<unsigned>(st.wSecond));
    return std::string(buffer);
}

// ---- session provider bits ------------------------------------------------

void NoteTelemetryProviderUsed(TelemetryProvider provider) {
    g_provider_bits.fetch_or(1u << static_cast<unsigned>(provider),
                             std::memory_order_relaxed);
}

void NoteTelemetryProviderUsedForEngine(std::string_view engine_token) {
    if (engine_token == "local") {
        NoteTelemetryProviderUsed(TelemetryProvider::LocalBuiltin);
    } else if (engine_token == "user_gguf") {
        NoteTelemetryProviderUsed(TelemetryProvider::UserGguf);
    } else if (engine_token == "google") {
        NoteTelemetryProviderUsed(TelemetryProvider::Google);
    } else if (engine_token == "openai") {
        NoteTelemetryProviderUsed(TelemetryProvider::OpenAiCompat);
    } else if (engine_token == "auto" || engine_token.empty()) {
        NoteTelemetryProviderUsed(TelemetryProvider::LocalBuiltin);
        NoteTelemetryProviderUsed(TelemetryProvider::Google);
    }
}

unsigned TelemetryProviderBits() {
    return g_provider_bits.load(std::memory_order_relaxed);
}

void ResetTelemetryProviderBitsForTest() {
    g_provider_bits.store(0, std::memory_order_relaxed);
}

// ---- config collector -----------------------------------------------------

namespace {

TelemetryUserGgufBucket ResolveUserGgufBucket(const AppConfig::Snapshot& snap,
                                              TelemetryEngineMode mode) {
    if (snap.user_model_id.empty()) {
        return mode == TelemetryEngineMode::UserGguf
                   ? TelemetryUserGgufBucket::UnknownBucket
                   : TelemetryUserGgufBucket::None;
    }
    auto loaded = engine_host_registry::LoadDefaultRegistry();
    if (loaded.status != engine_host_registry::LoadStatus::Ok) {
        return TelemetryUserGgufBucket::UnknownBucket;
    }
    const auto* model = loaded.registry.FindModel(snap.user_model_id);
    if (model == nullptr) return TelemetryUserGgufBucket::UnknownBucket;
    std::uint64_t size_bytes = model->size_bytes;
    if (size_bytes == 0 && !model->files.empty() &&
        engine_host_json::IsBareFilename(model->files[0])) {
        const std::filesystem::path dir = engine_host_registry::DefaultModelsDir();
        if (!dir.empty()) {
            std::error_code ec;
            const std::uintmax_t file_size =
                std::filesystem::file_size(dir / model->files[0], ec);
            if (!ec) size_bytes = static_cast<std::uint64_t>(file_size);
        }
    }
    return ClassifyUserGgufSizeBytes(size_bytes > 0, size_bytes);
}

} // namespace

TelemetryPayloadInput CollectTelemetryPayloadInput(const AppConfig& config,
                                                   const BuiltinModelIdentity& identity,
                                                   std::string_view utc_date_override) {
    TelemetryPayloadInput input;
    const AppConfig::Snapshot snap = config.GetSnapshot();
    const OpenAiConfig openai = config.GetOpenAiConfig();

    input.app_ver = std::string(kAppVersionA);
    input.utc_date = IsValidTelemetryUtcDate(utc_date_override)
                         ? std::string(utc_date_override)
                         : CurrentUtcDateUtf8();
    input.os_family = DetectTelemetryOsFamily();
    input.gpu_class = ProbeTelemetryGpuClass();
    input.engine_mode = ParseTelemetryEngineMode(snap.engine_type);

    const unsigned bits = TelemetryProviderBits();
    const bool openai_configured = !openai.base_url.empty() &&
                                   !openai.model.empty() &&
                                   !openai.api_key_dpapi.empty();
    input.provider_local_builtin =
        input.engine_mode == TelemetryEngineMode::Auto ||
        input.engine_mode == TelemetryEngineMode::Local ||
        (bits & (1u << static_cast<unsigned>(TelemetryProvider::LocalBuiltin))) != 0;
    input.provider_user_gguf =
        input.engine_mode == TelemetryEngineMode::UserGguf ||
        (bits & (1u << static_cast<unsigned>(TelemetryProvider::UserGguf))) != 0;
    input.provider_google =
        input.engine_mode == TelemetryEngineMode::Google ||
        input.engine_mode == TelemetryEngineMode::Auto ||
        (bits & (1u << static_cast<unsigned>(TelemetryProvider::Google))) != 0;
    input.provider_openai_compat =
        input.engine_mode == TelemetryEngineMode::OpenAi || openai_configured ||
        (bits & (1u << static_cast<unsigned>(TelemetryProvider::OpenAiCompat))) != 0;

    input.builtin_model = ClassifyBuiltinModelIdentity(identity);
    input.user_gguf_bucket = ResolveUserGgufBucket(snap, input.engine_mode);
    input.openai_provider_class = ClassifyOpenAiProviderUrl(openai.base_url);
    return input;
}

} // namespace telemetry
} // namespace emebalachat
