// 261226_0001 fix5b (v0.10.14): About > tutorial-rewatch row.
//
// The first-run interactive tutorial played once and could never be seen
// again; fix5b adds a quiet icon+label row to the About card (the app's
// introduction surface) that replays it on demand. This suite pins:
//   (1) i18n — EnumCount 471 (465 + the 2 new ids + the 3 261227 5B ids + the
//       1 261229 SystemPromptLoadDefault id), the
//       KO/EN literals, the English-carry for all 87 other tables, and the
//       re-derived P5 sentinel (EnumCount - 281 == LanguageSearchNoMatch; the
//       261229_0003 R1 PromptEmptyNotice id moved it from - 269);
//   (2) source — the About row (render / hover / click / hint tooltip), the
//       main.cpp registration + gate wiring, the modal latch, and the
//       i18n.cpp tail order (the new struct slot ahead of the AUTO chip);
//   (3) behavior — DispatchTutorialRewatch calls the show action EXACTLY
//       ONCE when eligible and ZERO times while the tutorial is already
//       visible or a modal owns the screen.

void TestFix5bTutorialRewatchRow() {
    std::cout << "[RUN] Testing fix5b About tutorial-rewatch row..." << std::endl;
    const int failures_before = g_failed_count;
    using namespace emebalachat;

    // ---- (1) i18n: EnumCount 471, the two ids, P5 sentinel -259 ----------
    volatile int enum_count = static_cast<int>(StringId::EnumCount);
    volatile int row_id = static_cast<int>(StringId::AboutTutorialRow);
    volatile int hint_id = static_cast<int>(StringId::AboutTutorialRowHint);
    volatile int sync_id = static_cast<int>(StringId::AboutFreeAccountSync);
    volatile int fallback_id = static_cast<int>(StringId::HubExplainFallbackCaption);
    volatile int hotkey_caption_id = static_cast<int>(StringId::HubExplainHotkeyCaption);
    volatile int no_match = static_cast<int>(StringId::LanguageSearchNoMatch);
    // 261230: tail ids through the five 261230 ids + the two prompt-reference
    // ids; EnumCount is 450.
    TEST_CHECK(enum_count == 450,
               "fix5b i18n: EnumCount is 450 (465 + the 2 About row ids + the 3 261227 5B "
               "ids + the 1 261229 SystemPromptLoadDefault id + the 5 261230 ids)");
    TEST_CHECK(row_id + 1 == hint_id && hint_id + 1 == sync_id &&
                   sync_id + 1 == fallback_id && fallback_id + 1 == hotkey_caption_id &&
                   hotkey_caption_id + 1 == static_cast<int>(StringId::PromptProvenanceLine) &&
                   static_cast<int>(StringId::DragModeImageExplain) + 1 ==
                       static_cast<int>(StringId::PromptEmptyNotice) &&
                   static_cast<int>(StringId::PromptEmptyNotice) + 11 == enum_count,
               "fix5b i18n: AboutTutorialRow + 1 == AboutTutorialRowHint, then the 3 "
               "261227 5B ids close into the 261229_0003 B U8 block at the tail");
    TEST_CHECK(enum_count - 249 == no_match,
               "fix5b i18n: the P5 sentinel re-derives to EnumCount - 281");

    const UiLocale initial_locale = I18n::GetCurrentLocale();
    I18n::SetLocale(UiLocale::Korean);
    TEST_CHECK(I18n::Get(StringId::AboutTutorialRow) ==
                   L"인터랙티브 시작 튜토리얼 다시 보기",
               "fix5b i18n ko: AboutTutorialRow literal");
    TEST_CHECK(I18n::Get(StringId::AboutTutorialRowHint) ==
                   L"글자 없이, 애니메이션으로 배우는 36초",
               "fix5b i18n ko: AboutTutorialRowHint literal");
    I18n::SetLocale(UiLocale::English);
    TEST_CHECK(I18n::Get(StringId::AboutTutorialRow) ==
                   L"Replay the interactive tutorial",
               "fix5b i18n en: AboutTutorialRow literal");
    TEST_CHECK(I18n::Get(StringId::AboutTutorialRowHint) ==
                   L"A 36-second, wordless animated tour",
               "fix5b i18n en: AboutTutorialRowHint literal");
    // The 87 non-KO/EN designated tables inherit the English struct
    // defaults; every authored locale must still resolve both non-empty.
    int empty_rows = 0;
    for (const UiLocaleEntry& entry : GetSupportedUiLocales()) {
        I18n::SetLocale(entry.locale);
        if (I18n::Get(StringId::AboutTutorialRow).empty() ||
            I18n::Get(StringId::AboutTutorialRowHint).empty()) {
            ++empty_rows;
        }
    }
    TEST_CHECK(empty_rows == 0,
               "fix5b i18n: both ids resolve non-empty in every authored locale");
    I18n::SetLocale(initial_locale); // suite-state hygiene

    // ---- (2) source pins: the About row + the main.cpp seam ---------------
    std::string abt_h, abt_c, main_src, i18n_src;
    TEST_CHECK(ReadRepoSrc(L"src\\ui\\about_window.hpp", abt_h),
               "fix5b source: about_window.hpp readable");
    TEST_CHECK(ReadRepoSrc(L"src\\ui\\about_window.cpp", abt_c),
               "fix5b source: about_window.cpp readable");
    TEST_CHECK(ReadRepoSrc(L"src\\main.cpp", main_src),
               "fix5b source: main.cpp readable");
    TEST_CHECK(ReadRepoSrc(L"src\\i18n_tables.cpp", i18n_src),
               "fix5b source: i18n_tables.cpp readable");

    auto count_of = [](const std::string& hay, const std::string& needle) {
        std::size_t n = 0, pos = 0;
        while ((pos = hay.find(needle, pos)) != std::string::npos) {
            ++n;
            pos += needle.size();
        }
        return n;
    };

    TEST_CHECK(abt_h.find("SetTutorialRewatchCallback") != std::string::npos &&
                   abt_h.find("DispatchTutorialRewatch") != std::string::npos &&
                   abt_h.find("kHoverTutorial") != std::string::npos,
               "fix5b hpp: the rewatch callback seam, the pure gate and the hover id are declared");
    TEST_CHECK(abt_c.find("I18n::Get(StringId::AboutTutorialRow)") != std::string::npos,
               "fix5b render: the row draws the localized label");
    TEST_CHECK(abt_c.find("I18n::Get(StringId::AboutTutorialRowHint)") != std::string::npos,
               "fix5b a11y: the hover tooltip carries the localized hint");
    TEST_CHECK(count_of(abt_c, "kHoverTutorial") >= 3,
               "fix5b render: the row paints, hover-tests and tooltip-ties kHoverTutorial");
    TEST_CHECK(abt_c.find("tutorial_rect_ = D2D1::RectF") != std::string::npos &&
                   count_of(abt_c, "IsPointInRect(pThis->tutorial_rect_, x, y)") >= 3,
               "fix5b hit-test: tutorial_rect_ is computed in Render and hit by "
               "the cursor, hover and click paths");
    TEST_CHECK(abt_c.find("152.0f") != std::string::npos &&
                   abt_c.find("172.0f") != std::string::npos &&
                   abt_c.find("191.0f") != std::string::npos,
               "fix5b layout: account row 152..172, tutorial row 172..191 "
               "(the tagline starts at 191)");
    TEST_CHECK(abt_c.find("hover = kHoverTutorial;") != std::string::npos,
               "fix5b hover: WM_MOUSEMOVE assigns kHoverTutorial over the row");

    TEST_CHECK(main_src.find("about_window.SetTutorialRewatchCallback(") !=
                   std::string::npos,
               "fix5b wiring: main.cpp registers the About row callback");
    TEST_CHECK(main_src.find("DispatchTutorialRewatch(") != std::string::npos,
               "fix5b wiring: the rewatch request goes through the pure gate");
    TEST_CHECK(count_of(main_src, "first_run_tutorial.Show();") >= 2,
               "fix5b wiring: Show() is reached from BOTH the first-run trigger "
               "and the rewatch action");
    TEST_CHECK(main_src.find("emebalachat::TutorialWindow::IsVisibleOnAnyThread()") !=
                   std::string::npos,
               "fix5b guard: the rewatch reads the atomic visible publication (no double-show)");
    // 270101 WAVE-D Phase 3: the engine notice and the account-auth modal arm
    // live in the controller TU, so the latch census spans the GUI entry unit.
    {
        const std::string gui_src = ReadGuiEntryText();
        TEST_CHECK(main_src.find("g_screen_modal_depth") != std::string::npos &&
                       count_of(gui_src, "ScreenModalGuard modal_guard;") >= 5,
                   "fix5b guard: every screen-owning modal holds the latch (privacy "
                   "notice, telemetry consent, engine notice, account auth, cheat sheet)");
    }
    TEST_CHECK(main_src.find("LanguagePickerShowing()") != std::string::npos,
               "fix5b guard: the picker's modal loop is part of the rewatch gate");
    TEST_CHECK(main_src.find("config.SetTutorialShown(true);") !=
                       std::string::npos &&
                   count_of(main_src, "config.SetTutorialShown(true);") == 1,
               "fix5b callback: the shared outcome callback still persists "
               "tutorial_shown exactly once (idempotent on rewatch)");

    // i18n_tables.cpp: the generated Get() switch mapping + the KO designator ahead of the
    // AUTO chip, which stays the struct tail closer.
    TEST_CHECK(i18n_src.find("case StringId::AboutTutorialRow:") !=
                       std::string::npos &&
                   i18n_src.find("case StringId::AboutTutorialRowHint:") !=
                       std::string::npos,
               "fix5b i18n source: both ids are mapped in the Get() switch");
    const std::string ko_row = "    .about_tutorial_row = ";
    TEST_CHECK(count_of(i18n_src, ko_row) == 1,
               "fix5b i18n source: the KO table authors the row designator "
               "(EN is positional; the other 87 take the English defaults)");
    const std::size_t row_at = i18n_src.find(ko_row);
    const std::size_t chip_at =
        i18n_src.find(".language_search_auto_chip = ", row_at);
    TEST_CHECK(row_at != std::string::npos && chip_at != std::string::npos &&
                   row_at < chip_at,
               "fix5b i18n source: the new struct slots sit AHEAD of "
               "language_search_auto_chip (the tail closer)");

    // ---- (3) behavioral: the rewatch request ------------------------------
    int show_count = 0;
    const auto show_once = [&show_count]() { ++show_count; };
    TEST_CHECK(DispatchTutorialRewatch(false, false, show_once) &&
                   show_count == 1,
               "fix5b behavior: an eligible request dispatches Show exactly once");
    TEST_CHECK(!DispatchTutorialRewatch(true, false, show_once) &&
                   show_count == 1,
               "fix5b behavior: tutorial already visible -> 0 further Show() calls");
    TEST_CHECK(!DispatchTutorialRewatch(false, true, show_once) &&
                   show_count == 1,
               "fix5b behavior: a modal owns the screen -> 0 Show() calls");
    TEST_CHECK(!DispatchTutorialRewatch(true, true, show_once) &&
                   show_count == 1,
               "fix5b behavior: both guardrails hold together (double-click race)");
    TEST_CHECK(DispatchTutorialRewatch(false, false, nullptr),
               "fix5b behavior: an eligible request with no action still reports dispatched");

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] fix5b About tutorial-rewatch row passed." << std::endl;
    } else {
        std::cout << "[FAIL] fix5b About tutorial-rewatch row: "
                  << (g_failed_count - failures_before) << " check(s) failed."
                  << std::endl;
    }
}
