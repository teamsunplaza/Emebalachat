// 261226_0001 Wave 1 follow-up Unit D2: hub/tray captions and badge persistence.

#include <string>

#include "../src/config.hpp"
#include "../src/i18n.hpp"
#include "../src/ui/settings_hub_window.hpp"
#include "../src/ui/tray.hpp"

namespace unit_d2_tests {

bool ReadSource(const wchar_t* rel, std::string& out) {
    out.clear();
    const std::filesystem::path path = ResolveRepoFile(rel);
    if (path.empty()) return false;
    std::ifstream in(path, std::ios::binary);
    if (!in) return false;
    out.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    std::string normalized;
    normalized.reserve(out.size());
    for (std::size_t i = 0; i < out.size(); ++i) {
        if (out[i] == '\r' && i + 1 < out.size() && out[i + 1] == '\n') continue;
        normalized.push_back(out[i]);
    }
    out.swap(normalized);
    return true;
}

std::string BodyAfter(const std::string& src, const std::string& needle,
                      const std::string& end_needle) {
    const std::size_t begin = src.find(needle);
    if (begin == std::string::npos) return {};
    const std::size_t end = src.find(end_needle, begin + needle.size());
    return end == std::string::npos ? std::string{}
                                    : src.substr(begin, end - begin);
}

void TestBadgeVisiblePersistence() {
    std::cout << "[RUN] Testing Unit D2 badge_visible persistence..." << std::endl;
    const int failures_before = g_failed_count;

    AppConfig defaults;
    TEST_CHECK(defaults.badge_visible && defaults.GetSnapshot().badge_visible,
               "D2 badge: default is true in the member and Snapshot");
    for (const bool value : {false, true}) {
        AppConfig writer;
        writer.SetBadgeVisible(value);
        TEST_CHECK(writer.badge_visible == value &&
                       writer.GetSnapshot().badge_visible == value,
                   "D2 badge: SetBadgeVisible reaches the member and Snapshot");
        const std::string json = writer.ToJsonString();
        TEST_CHECK(json.find(std::string("\"badge_visible\": ") +
                                 (value ? "true" : "false")) != std::string::npos,
                   "D2 badge: ToJsonString always emits badge_visible");
        AppConfig reader;
        reader.SetBadgeVisible(!value);
        TEST_CHECK(reader.FromJsonString(json) &&
                       reader.badge_visible == value &&
                       reader.GetSnapshot().badge_visible == value,
                   "D2 badge: real ToJsonString/FromJsonString round trip preserves both values");
    }
    AppConfig absent;
    TEST_CHECK(absent.FromJsonString("{}") && absent.badge_visible &&
                   absent.GetSnapshot().badge_visible,
               "D2 badge: an absent key keeps the default true");

    AppConfig hub_config;
    hub_config.SetBadgeVisible(false);
    const HubRuntimeState runtime;
    const settings_hub::HubDraft seed =
        settings_hub::MakeHubDraft(hub_config, runtime);
    TEST_CHECK(!seed.badge_visible,
               "D2 badge: the hub draft reads AppConfig::Snapshot");
    settings_hub::HubDraft edited = seed;
    edited.badge_visible = true;
    const settings_hub::HubApplyPlan plan =
        settings_hub::FoldHubDraft(edited, seed);
    TEST_CHECK(plan.ok && plan.any_change && plan.badge_visible,
               "D2 badge: the checkbox-only edit folds to a persisted change");

    std::string config_hpp;
    std::string config_cpp;
    std::string config_storage_cpp;
    std::string hub_cpp;
    std::string hub_hpp;
    std::string tray_cpp;
    std::string tray_hpp;
    std::string main_cpp;
    const bool readable = ReadSource(L"src\\config.hpp", config_hpp) &&
                          ReadSource(L"src\\config.cpp", config_cpp) &&
                          ReadSource(L"src\\config_storage.cpp", config_storage_cpp) &&
                          ReadSource(L"src\\ui\\settings_hub_window.cpp", hub_cpp) &&
                          ReadSource(L"src\\ui\\settings_hub_window.hpp", hub_hpp) &&
                          ReadSource(L"src\\ui\\tray.cpp", tray_cpp) &&
                          ReadSource(L"src\\ui\\tray.hpp", tray_hpp) &&
                          ReadSource(L"src\\main.cpp", main_cpp);
    TEST_CHECK(readable, "D2 badge: all wiring sources are readable");
    if (readable) {
        TEST_CHECK(config_hpp.find("void SetBadgeVisible(bool visible);") !=
                       std::string::npos &&
                       config_hpp.find("bool badge_visible = true;") !=
                           std::string::npos &&
                       config_cpp.find("s.badge_visible = badge_visible;") !=
                           std::string::npos &&
                       config_storage_cpp.find("badge_visible = (v == \"true\");") !=
                           std::string::npos &&
                       config_storage_cpp.find("\\\"badge_visible\\\": ") != std::string::npos,
                   "D2 badge: config owns the locked verb and Snapshot; storage owns the loader and serializer");
        TEST_CHECK(hub_cpp.find("draft.badge_visible = snap.badge_visible;") !=
                       std::string::npos &&
                       hub_cpp.find("st->config->SetBadgeVisible(badge_value);") !=
                           std::string::npos &&
                       hub_cpp.find("set_badge_visible") == std::string::npos &&
                       hub_hpp.find("set_badge_visible") == std::string::npos,
                   "D2 badge: the hub reads Snapshot and persists through the locked verb");
        const std::string toggle = BodyAfter(
            main_cpp, "trayCallbacks.on_toggle_badge = [&]() {", "\n    };");
        TEST_CHECK(toggle.find("config.SetBadgeVisible(next);") != std::string::npos &&
                       toggle.find("config.SaveToFile();") != std::string::npos &&
                       toggle.find("badge.SetVisible(next);") != std::string::npos,
                   "D2 badge: the tray toggle persists and applies one coherent value");
        // 270101 WAVE-D Phase 3: the double-click arm is ControllerWndProc's,
        // now in src/app_controller.cpp.
        std::string ctrl_cpp;
        const bool ctrl_read = ReadAppControllerSrc(ctrl_cpp);
        TEST_CHECK(main_cpp.find("badge.SetVisible(config.GetSnapshot().badge_visible);") !=
                       std::string::npos &&
                       ctrl_read &&
                       ctrl_cpp.find("g_pTray->ToggleBadgeVisibility();") !=
                           std::string::npos,
                   "D2 badge: startup and controller double-click use the persisted path");
        TEST_CHECK(tray_hpp.find("void ToggleBadgeVisibility();") != std::string::npos &&
                       tray_cpp.find("void SystemTray::ToggleBadgeVisibility()") !=
                           std::string::npos,
                   "D2 badge: menu and double-click share the tray toggle entry point");
    }

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] Unit D2 badge_visible persistence passed." << std::endl;
    } else {
        std::cout << "[FAIL] Unit D2 badge_visible persistence: "
                  << (g_failed_count - failures_before) << " check(s) failed."
                  << std::endl;
    }
}

void TestUnitD2I18n() {
    std::cout << "[RUN] Testing Unit D2 captions and sentinels..." << std::endl;
    const int failures_before = g_failed_count;

    const UiLocale initial = I18n::GetCurrentLocale();
    I18n::SetLocale(UiLocale::English);
    TEST_CHECK(I18n::Get(StringId::HubTabFeatures) == L"Features & Prompts" &&
                   I18n::Get(StringId::HubTabAccount) == L"Account & Privacy" &&
                   I18n::Get(StringId::TrayEngineAuto) ==
                       L"Auto (local first, cloud fallback)",
               "D2 i18n: English captions match the authored copy");
    TEST_CHECK(settings_hub::HubTabCaptionText(3) == L"Features & Prompts" &&
                   settings_hub::HubTabCaptionText(4) == L"Account & Privacy",
               "D2 i18n: the new hub captions come from StringIds");
    I18n::SetLocale(UiLocale::Korean);
    TEST_CHECK(I18n::Get(StringId::HubTabFeatures) == L"기능 및 프롬프트" &&
                   I18n::Get(StringId::HubTabAccount) == L"계정 및 개인정보" &&
                   I18n::Get(StringId::TrayEngineAuto) == L"자동 (로컬 우선, 클라우드 보조)",
               "D2 i18n: Korean captions match the authored copy");
    TEST_CHECK(settings_hub::HubTabCaptionText(3) == L"기능 및 프롬프트" &&
                   settings_hub::HubTabCaptionText(4) == L"계정 및 개인정보",
               "D2 i18n: hub caption localization changes with the UI locale");
    I18n::SetLocale(initial);

    const StringId ids[] = {StringId::HubTabFeatures, StringId::HubTabAccount,
                            StringId::TrayEngineAuto};
    int empty_cells = 0;
    for (const UiLocaleEntry& entry : GetSupportedUiLocales()) {
        I18n::SetLocale(entry.locale);
        for (const StringId id : ids) {
            if (I18n::Get(id).empty()) ++empty_cells;
        }
    }
    I18n::SetLocale(initial);
    TEST_CHECK(empty_cells == 0,
               "D2 i18n: all three captions resolve non-empty in all 89 locales");

    volatile int enum_count = static_cast<int>(StringId::EnumCount);
    volatile int features = static_cast<int>(StringId::HubTabFeatures);
    volatile int account = static_cast<int>(StringId::HubTabAccount);
    volatile int tray_auto = static_cast<int>(StringId::TrayEngineAuto);
    volatile int unit_c_last = static_cast<int>(StringId::OpenAiParamStrippedHint);
    volatile int no_match = static_cast<int>(StringId::LanguageSearchNoMatch);
    volatile int explain_first = static_cast<int>(StringId::SettingsExplainOnDrag);
    volatile int explain_last = static_cast<int>(StringId::ExplainModeContext);
    // 261229_0003 R1 (fix 3): PromptEmptyNotice at the enum tail: 481 -> 482.
    TEST_CHECK(enum_count == 450 && unit_c_last + 1 == features &&
                   features + 1 == account && account + 1 == tray_auto &&
                   tray_auto + 1 == explain_first && explain_last == explain_first + 21 &&
                   explain_last + 1 == static_cast<int>(StringId::AccountAuthDisabled) &&
                   static_cast<int>(StringId::AuthResetSentExpiry) + 1 == static_cast<int>(StringId::TelemetryConsentTitle) &&
                   static_cast<int>(StringId::TelemetryPreviewTitle) == static_cast<int>(StringId::TelemetryConsentTitle) + 16 &&
                   static_cast<int>(StringId::TelemetryPreviewTitle) + 1 == static_cast<int>(StringId::SupporterNoticeTitle) &&
                   static_cast<int>(StringId::SupporterNoticeBody) + 1 == static_cast<int>(StringId::OpenAiSectionConnection) && static_cast<int>(StringId::OpenAiSectionConnection) + 1 == static_cast<int>(StringId::OpenAiSectionTranslateModel) && static_cast<int>(StringId::OpenAiSectionTranslateModel) + 1 == static_cast<int>(StringId::OpenAiSectionExplainModel) && static_cast<int>(StringId::OpenAiSectionExplainModel) + 1 == static_cast<int>(StringId::OpenAiExplainModelLabel) && static_cast<int>(StringId::OpenAiExplainModelLabel) + 1 == static_cast<int>(StringId::OpenAiExplainModelSameAsTranslate) && static_cast<int>(StringId::OpenAiExplainModelSameAsTranslate) + 1 == static_cast<int>(StringId::OpenAiExplainModelHint) && static_cast<int>(StringId::OpenAiExplainModelHint) + 37 == enum_count && enum_count - 249 == no_match,
               "D2 i18n: EnumCount is 450 (the 24 Wave 2 Explain ids + the 30 Wave 3 "
               "account ids + the 2 FIX-1 F1 supporter-notice ids + the 3 261227 5B ids "
               "+ the 1 261229 SystemPromptLoadDefault id + the 5 261230 ids close the "
               "tail) and both tail sentinels are re-derived");

    std::string i18n_cpp;
    std::string tray_cpp;
    std::string hub_cpp;
    if (ReadSource(L"src\\i18n_tables.cpp", i18n_cpp) &&
        ReadSource(L"src\\ui\\tray.cpp", tray_cpp) &&
        ReadSource(L"src\\ui\\settings_hub_window.cpp", hub_cpp)) {
        TEST_CHECK(i18n_cpp.find("case StringId::HubTabFeatures: return s.hub_tab_features;") !=
                       std::string::npos &&
                       i18n_cpp.find("case StringId::HubTabAccount: return s.hub_tab_account;") !=
                           std::string::npos &&
                       i18n_cpp.find("case StringId::TrayEngineAuto: return s.tray_engine_auto;") !=
                           std::string::npos,
                   "D2 i18n: all three Get() cases map to their struct members");
        TEST_CHECK(tray_cpp.find("I18n::Get(StringId::TrayEngineAuto)") !=
                       std::string::npos &&
                       tray_cpp.find("L\"Auto (local first, cloud fallback)\"") ==
                           std::string::npos,
                   "D2 i18n: the tray Auto row has no English literal");
        TEST_CHECK(hub_cpp.find("kHubTabFeaturesCaption") == std::string::npos &&
                       hub_cpp.find("kHubTabAccountCaption") == std::string::npos &&
                       hub_cpp.find("L\"Features & Prompts\"") == std::string::npos &&
                       hub_cpp.find("L\"Account & Privacy\"") == std::string::npos,
                   "D2 i18n: the hub tab caption builder has no English literals");
    } else {
        TEST_CHECK(false, "D2 i18n: caption sources must be readable");
    }

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] Unit D2 captions and sentinels passed." << std::endl;
    } else {
        std::cout << "[FAIL] Unit D2 captions and sentinels: "
                  << (g_failed_count - failures_before) << " check(s) failed."
                  << std::endl;
    }
}

} // namespace unit_d2_tests
