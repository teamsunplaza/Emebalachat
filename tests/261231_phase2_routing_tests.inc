// 261231_P2 (Phase 2, group 4): routing and cloud-client fixes from FIX_SPEC.md.
// FIX-030 pins the Google capability gate over all 108 registry rows. FIX-031
// keeps transient probe failures out of the persisted verdict cache. FIX-034
// pins HTTP-status classification and the pre-fallback consultation. FIX-035
// exercises the mtime/size consent-origin cache against a temporary file.
#include "../src/user_language_probe.hpp"

#include <array>
#include <set>
#include <string>

namespace emebalachat {
// 261231_P2 seams owned by engine.cpp / google_translate.hpp. The orchestrator
// registers this suite after the existing language/probe/Google/OpenAI suites.
bool GoogleTargetRoutingAllowed(std::string_view target_code);
bool ReadOpenAiHttpConsentOriginCached(const std::filesystem::path& path,
                                       std::string& origin);
} // namespace emebalachat

namespace phase2_routing_test {

bool ReadSource(const std::wstring& relative, std::string& out) {
    const std::filesystem::path path = ResolveRepoFile(relative);
    if (path.empty()) return false;
    std::ifstream in(path, std::ios::binary);
    if (!in) return false;
    out.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    return !out.empty();
}

bool WriteFixture(const std::filesystem::path& path, const std::string& text) {
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (!out) return false;
    out.write(text.data(), static_cast<std::streamsize>(text.size()));
    return out.good();
}

bool ReadFileTime(const std::filesystem::path& path, FILETIME& mtime) {
    WIN32_FILE_ATTRIBUTE_DATA data{};
    if (!::GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &data)) return false;
    mtime = data.ftLastWriteTime;
    return true;
}

bool SetFileTime(const std::filesystem::path& path, const FILETIME& mtime) {
    HANDLE file = ::CreateFileW(path.c_str(), FILE_WRITE_ATTRIBUTES,
                                FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return false;
    const BOOL ok = ::SetFileTime(file, nullptr, nullptr, &mtime);
    ::CloseHandle(file);
    return ok != FALSE;
}

bool AddOneHundredNanosecondTicks(FILETIME& value, ULONGLONG ticks) {
    ULARGE_INTEGER parts{};
    parts.LowPart = value.dwLowDateTime;
    parts.HighPart = value.dwHighDateTime;
    parts.QuadPart += ticks;
    value.dwLowDateTime = parts.LowPart;
    value.dwHighDateTime = parts.HighPart;
    return TRUE;
}

std::size_t WaitDrain(UserLanguageProbeService& service, std::size_t wanted) {
    std::size_t drained = 0;
    for (int i = 0; i < 10000 && drained < wanted; ++i) {
        drained += service.DrainOutcomes();
        if (drained < wanted) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    return drained;
}

} // namespace phase2_routing_test

void Test261231Phase2Routing() {
    std::cout << "[RUN] Testing 261231_P2 routing and cloud-client fixes..." << std::endl;
    const int failures_before = g_failed_count;

    // FIX-030: one decision per registry row, including AUTO's all-engine bit.
    {
        const auto& languages = GetSupportedLanguages();
        TEST_CHECK(languages.size() == 108,
                   "FIX-030: the full registry still has 108 rows (AUTO + 107 targets)");
        std::set<std::string> refused;
        for (const LanguageInfo& language : languages) {
            const bool expected = (language.engine_mask & kLangGoogle) != 0;
            const bool allowed = GoogleTargetRoutingAllowed(language.code);
            TEST_CHECK(allowed == expected,
                       "FIX-030: the Google routing gate agrees with each row's kLangGoogle bit");
            if (!allowed) refused.insert(language.code);
        }
        TEST_CHECK(refused == std::set<std::string>({"BO", "NN", "WAR", "KK-ARAB", "MN-MONG"}),
                   "FIX-030: exactly BO/NN/WAR/KK-ARAB/MN-MONG are refused");
        TEST_CHECK(!GoogleTargetRoutingAllowed("bo") &&
                       !GoogleTargetRoutingAllowed("kk-arab") &&
                       !GoogleTargetRoutingAllowed("mn-mong"),
                   "FIX-030: the gate normalizes case before reading the capability mask");
        TEST_CHECK(GoogleTargetRoutingAllowed("ko") && GoogleTargetRoutingAllowed("en"),
                   "FIX-030: Google-covered targets pass the gate");
    }

    // FIX-031: EngineFailed never writes a verdict, so the next pick probes again.
    {
        AppConfig config;
        TEST_CHECK(config.AddUserLanguage(MakeUserLanguage("Samplelandic", "")) ==
                       UserLanguageWriteResult::Applied,
                   "FIX-031: the probe fixture entry registers");
        config.openai.model = "gpt-test";
        UserLanguageProbeService service(config, nullptr);
        service.SetTransportForTest(
            [](std::string_view, std::string_view, std::string_view, std::string_view,
               TranslationStatus& status) -> std::wstring {
                status = TranslationStatus::EngineFailed;
                return L"nonempty transport failure text";
            });
        TEST_CHECK(service.RunOneBlockingForTest(LanguageEngine::OpenAi, "Samplelandic"),
                   "FIX-031: an EngineFailed probe completes without crashing");
        TEST_CHECK(FindUserLanguageProbe(config.user_languages[0], "openai", "gpt-test") == nullptr &&
                       config.user_languages[0].probes.empty(),
                   "FIX-031: EngineFailed persists no verdict even with nonempty output");
        TEST_CHECK(UserLanguageProbeFirstUseWanted(
                       LanguageEngine::OpenAi, &config.user_languages[0], nullptr, false),
                   "FIX-031: the next pick still wants a probe after EngineFailed");

        service.SetTransportForTest(
            [](std::string_view, std::string_view, std::string_view, std::string_view,
               TranslationStatus& status) -> std::wstring {
                status = TranslationStatus::Ok;
                return ToUtf16(std::string(kUserLanguageProbeSentence));
            });
        TEST_CHECK(service.MaybeTriggerForPick(LanguageEngine::OpenAi, "Samplelandic") &&
                       phase2_routing_test::WaitDrain(service, 1) == 1,
                   "FIX-031: the next pick re-probes after the transient failure");
        const UserLanguageProbe* probe =
            FindUserLanguageProbe(config.user_languages[0], "openai", "gpt-test");
        TEST_CHECK(probe != nullptr && probe->status == UserLanguageProbeStatus::Unsupported &&
                       probe->evidence.find("reason=echo") != std::string::npos,
                   "FIX-031: Ok plus degenerate output persists Unsupported");
        TEST_CHECK(!service.MaybeTriggerForPick(LanguageEngine::OpenAi, "Samplelandic"),
                   "FIX-031: a persisted Ok/degenerate verdict suppresses another probe");
    }

    // FIX-031: a throwing transport is transient too and leaves no fresh verdict.
    {
        AppConfig config;
        TEST_CHECK(config.AddUserLanguage(MakeUserLanguage("Throwish", "")) ==
                       UserLanguageWriteResult::Applied,
                   "FIX-031: the throwing-transport fixture entry registers");
        config.openai.model = "gpt-test";
        UserLanguageProbeService service(config, nullptr);
        service.SetTransportForTest([](std::string_view, std::string_view, std::string_view,
                                       std::string_view) -> std::wstring {
            throw std::runtime_error("simulated probe transport failure");
        });
        TEST_CHECK(service.RunOneBlockingForTest(LanguageEngine::OpenAi, "Throwish"),
                   "FIX-031: a throwing transport completes the guarded probe path");
        TEST_CHECK(config.user_languages[0].probes.empty(),
                   "FIX-031: a throwing transport persists no Unsupported verdict");
    }

    // FIX-034: throttling fails the chunk; transport/5xx retain failover.
    {
        TEST_CHECK(classify_google_status(200) == GoogleHttpStatusClass::Ok,
                   "FIX-034: HTTP 200 is Ok");
        TEST_CHECK(classify_google_status(403) == GoogleHttpStatusClass::Throttled &&
                       classify_google_status(429) == GoogleHttpStatusClass::Throttled,
                   "FIX-034: HTTP 403/429 are Throttled");
        TEST_CHECK(classify_google_status(500) == GoogleHttpStatusClass::FailoverAllowed &&
                       classify_google_status(503) == GoogleHttpStatusClass::FailoverAllowed &&
                       classify_google_status(0) == GoogleHttpStatusClass::FailoverAllowed,
                   "FIX-034: transport failures and 5xx allow failover");
        std::string source;
        const bool source_ok = phase2_routing_test::ReadSource(L"src\\google_translate.cpp", source);
        const std::size_t classifier_at = source.find("classify_google_status(primary_status)");
        const std::size_t suppressed_at = source.find("fallback GET suppressed", classifier_at);
        const std::size_t fallback_at = source.find("// Fallback: translate.googleapis.com with gtx endpoint");
        TEST_CHECK(source_ok && classifier_at != std::string::npos &&
                       suppressed_at != std::string::npos && fallback_at != std::string::npos &&
                       classifier_at < suppressed_at && suppressed_at < fallback_at,
                   "FIX-034: TranslateChunkUtf8 classifies and fails throttling before gtx fallback");
    }

    // FIX-035: same signature is cached, mtime changes re-read, torn writes keep
    // the last-known-good origin, and an unreadable first read fails closed.
    {
        wchar_t temp_directory[MAX_PATH]{};
        wchar_t temp_file[MAX_PATH]{};
        TEST_CHECK(::GetTempPathW(MAX_PATH, temp_directory) > 0 &&
                       ::GetTempFileNameW(temp_directory, L"eb2", 0, temp_file) != 0,
                   "FIX-035: the temporary consent fixture is created");
        const std::filesystem::path fixture(temp_file);
        const std::string first =
            "{\"openai\":{\"http_consent_origin\":\"first.example:8080\"}}";
        const std::string second =
            "{\"openai\":{\"http_consent_origin\":\"other.example:8080\"}}";
        FILETIME original_time{};
        TEST_CHECK(phase2_routing_test::WriteFixture(fixture, first) &&
                       phase2_routing_test::ReadFileTime(fixture, original_time),
                   "FIX-035: the first valid fixture and its signature are written");
        std::string origin;
        TEST_CHECK(ReadOpenAiHttpConsentOriginCached(fixture, origin) &&
                       origin == "first.example:8080",
                   "FIX-035: the first read returns the persisted origin");

        TEST_CHECK(phase2_routing_test::WriteFixture(fixture, second) &&
                       phase2_routing_test::SetFileTime(fixture, original_time),
                   "FIX-035: a same-size rewrite restores the original mtime");
        origin.clear();
        TEST_CHECK(ReadOpenAiHttpConsentOriginCached(fixture, origin) &&
                       origin == "first.example:8080",
                   "FIX-035: an unchanged mtime/size signature serves the cached value");

        FILETIME bumped_time = original_time;
        phase2_routing_test::AddOneHundredNanosecondTicks(bumped_time, 10000000ULL);
        TEST_CHECK(phase2_routing_test::SetFileTime(fixture, bumped_time),
                   "FIX-035: the fixture mtime is bumped by one second");
        origin.clear();
        TEST_CHECK(ReadOpenAiHttpConsentOriginCached(fixture, origin) &&
                       origin == "other.example:8080",
                   "FIX-035: an mtime change re-reads the file");

        TEST_CHECK(phase2_routing_test::WriteFixture(
                       fixture, "{\"openai\":{\"http_consent_origin\":"),
                   "FIX-035: a torn JSON write replaces the fixture");
        origin.clear();
        TEST_CHECK(ReadOpenAiHttpConsentOriginCached(fixture, origin) &&
                       origin == "other.example:8080",
                   "FIX-035: a torn write returns the last-known-good origin");

        const std::filesystem::path missing = fixture.wstring() + L".missing";
        origin = "stale";
        TEST_CHECK(!ReadOpenAiHttpConsentOriginCached(missing, origin) && origin.empty(),
                   "FIX-035: an unreadable file fails closed with no origin evidence");
    }

    std::cout << "[" << (g_failed_count == failures_before ? "PASS" : "FAIL")
              << "] 261231_P2 routing (failures this suite: "
              << (g_failed_count - failures_before) << ")" << std::endl;
}
