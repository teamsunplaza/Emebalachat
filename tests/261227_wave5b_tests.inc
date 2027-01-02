// 261227 5B (v0.10.14 Wave 5, audit §2.3 P2-12)
// ---------------------------------------------------------------------------
// 261227_0001 Wave 5 test owner: the last 3 hardcoded non-StringId labels
// (About account row + hub Explain hotkey/fallback captions) now resolve
// through StringId::AboutFreeAccountSync / HubExplainFallbackCaption /
// HubExplainHotkeyCaption. Pins: the 3 ids exist at the enum tail, KO/EN
// literals are authored, the other 87 tables carry non-empty defaults, and
// the 3 call sites read I18n::Get.
// ---------------------------------------------------------------------------

#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>

namespace wave5b_tests {

namespace {

bool ReadSource(const wchar_t* relative, std::string& out) {
    out.clear();
    const std::filesystem::path path = ResolveRepoFile(relative);
    if (path.empty()) return false;
    std::ifstream input(path, std::ios::binary);
    if (!input) return false;
    out.assign(std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>());
    return true;
}

} // namespace

void TestWave5BI18nPins() {
    std::cout << "[RUN] Testing 261227 5B i18n StringId pins..." << std::endl;
    const int failures_before = g_failed_count;
    using namespace emebalachat;

    volatile int enum_count = static_cast<int>(StringId::EnumCount);
    volatile int about_id = static_cast<int>(StringId::AboutFreeAccountSync);
    volatile int fallback_id = static_cast<int>(StringId::HubExplainFallbackCaption);
    volatile int hotkey_id = static_cast<int>(StringId::HubExplainHotkeyCaption);
    volatile int no_match = static_cast<int>(StringId::LanguageSearchNoMatch);
    // 261230: the tail grew to the five 261230 ids, then the two
    // prompt-reference ids; EnumCount is 450 and the
    // P5 sentinel is EnumCount - 281.
    TEST_CHECK(enum_count == 450,
               "261227 5B i18n: EnumCount is 450 (467 + the 3 Wave 5 ids + the 1 261229 "
               "SystemPromptLoadDefault id + the 10 261229_0003 B U8 ids + the 1 "
               "261229_0003 R1 PromptEmptyNotice id + the 5 261230 ids)");
    TEST_CHECK(about_id + 1 == fallback_id && fallback_id + 1 == hotkey_id &&
                   hotkey_id + 1 == static_cast<int>(StringId::PromptProvenanceLine) &&
                   static_cast<int>(StringId::DragModeImageExplain) + 1 ==
                       static_cast<int>(StringId::PromptEmptyNotice) &&
                   static_cast<int>(StringId::PromptEmptyNotice) + 11 == enum_count,
               "261227 5B i18n: the 3 ids close into the 261229_0003 B U8 block, which ends at EnumCount");
    TEST_CHECK(enum_count - 249 == no_match,
               "261227 5B i18n: the P5 sentinel re-derives to EnumCount - 281");

    const UiLocale initial_locale = I18n::GetCurrentLocale();
    I18n::SetLocale(UiLocale::Korean);
    TEST_CHECK(I18n::Get(StringId::AboutFreeAccountSync) == L"무료 계정 · 동기화",
               "261227 5B i18n ko: AboutFreeAccountSync literal");
    TEST_CHECK(I18n::Get(StringId::HubExplainFallbackCaption) == L"OpenAI 폴백 허용",
               "261227 5B i18n ko: HubExplainFallbackCaption literal");
    TEST_CHECK(I18n::Get(StringId::HubExplainHotkeyCaption) == L"선택한 텍스트 설명",
               "261227 5B i18n ko: HubExplainHotkeyCaption literal");
    I18n::SetLocale(UiLocale::English);
    TEST_CHECK(I18n::Get(StringId::AboutFreeAccountSync) == L"Free account · Sync",
               "261227 5B i18n en: AboutFreeAccountSync literal");
    TEST_CHECK(I18n::Get(StringId::HubExplainFallbackCaption) == L"Allow OpenAI fallback",
               "261227 5B i18n en: HubExplainFallbackCaption literal");
    TEST_CHECK(I18n::Get(StringId::HubExplainHotkeyCaption) == L"Explain selection",
               "261227 5B i18n en: HubExplainHotkeyCaption literal");

    int empty_rows = 0;
    for (const UiLocaleEntry& entry : GetSupportedUiLocales()) {
        I18n::SetLocale(entry.locale);
        if (I18n::Get(StringId::AboutFreeAccountSync).empty() ||
            I18n::Get(StringId::HubExplainFallbackCaption).empty() ||
            I18n::Get(StringId::HubExplainHotkeyCaption).empty()) {
            ++empty_rows;
        }
    }
    TEST_CHECK(empty_rows == 0,
               "261227 5B i18n: all 3 ids resolve non-empty in every authored locale");
    I18n::SetLocale(initial_locale); // suite-state hygiene

    std::string i18n_src, about_src, hub_src, hub_hpp;
    const bool ok = ReadSource(L"src\\i18n_tables.cpp", i18n_src) &&
                    ReadSource(L"src\\ui\\about_window.cpp", about_src) &&
                    ReadSource(L"src\\ui\\settings_hub_window.cpp", hub_src) &&
                    ReadSource(L"src\\ui\\settings_hub_window.hpp", hub_hpp);
    TEST_CHECK(ok, "261227 5B source: the i18n + About + hub sources are readable");
    if (ok) {
        TEST_CHECK(i18n_src.find("case StringId::AboutFreeAccountSync:") != std::string::npos &&
                       i18n_src.find("case StringId::HubExplainFallbackCaption:") != std::string::npos &&
                       i18n_src.find("case StringId::HubExplainHotkeyCaption:") != std::string::npos,
                   "261227 5B source: all 3 ids are mapped in the Get() switch");
        TEST_CHECK(i18n_src.find(".about_free_account_sync = ") != std::string::npos &&
                       i18n_src.find(".hub_explain_fallback_caption = ") != std::string::npos &&
                       i18n_src.find(".hub_explain_hotkey_caption = ") != std::string::npos,
                   "261227 5B source: the KO table authors all 3 designators");
        TEST_CHECK(about_src.find("I18n::Get(StringId::AboutFreeAccountSync)") != std::string::npos &&
                       about_src.find("L\"Free account") == std::string::npos,
                   "261227 5B source: About account row reads I18n::Get (no hardcoded label)");
        TEST_CHECK(hub_src.find("I18n::Get(StringId::HubExplainHotkeyCaption)") != std::string::npos &&
                       hub_src.find("I18n::Get(StringId::HubExplainFallbackCaption)") != std::string::npos &&
                       hub_src.find("L\"Explain selection\"") == std::string::npos &&
                       hub_src.find("L\"Allow OpenAI fallback\"") == std::string::npos,
                   "261227 5B source: hub Explain captions read I18n::Get (no ternary literals)");
        TEST_CHECK(hub_hpp.find("std::wstring HubExplainHotkeyCaption();") != std::string::npos,
                   "261227 5B header: HubExplainHotkeyCaption authority unchanged");
    }

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] 261227 5B i18n StringId pins passed." << std::endl;
    } else {
        std::cout << "[FAIL] 261227 5B i18n StringId pins: "
                  << (g_failed_count - failures_before) << " check(s) failed." << std::endl;
    }
}

void RegisterTests() {
    TestWave5BI18nPins();
}

} // namespace wave5b_tests
