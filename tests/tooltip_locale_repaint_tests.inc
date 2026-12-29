// ===========================================================================
// 261209_0001 U7 (v0.10.13 language-settings): tooltip locale-only repaint +
// custom-user picker producer data.
//
// Self-contained SECTION A suite. It never registers itself: later integration
// adds this include and calls TestTooltipLocaleRepaint() from tests/run_tests.cpp.
// It relies only on what tests/run_tests.cpp already provides (tooltip.hpp,
// language_search_palette.hpp, config.hpp, i18n.hpp, <fstream>, <string>,
// <thread>, the TEST_CHECK harness).
//
// Coverage:
//   (a) TestTooltipLocaleRepaintVisibleCard - a visible translation card
//       repaints on RepaintForLocaleChange() even when the target is
//       unchanged (the RefreshTargetLanguageFromConfig early return stays the
//       TARGET-SYNC path only), repaints again after a locale switch, and
//       never mutates target/source/pin/visibility. Target sync itself is
//       unchanged: a real target change still re-labels and re-renders, and
//       the same-value early return still does not.
//   (b) TestTooltipLocaleRepaintHiddenMessageNoWindow - no-window, hidden and
//       REQ-R08 message cards do not repaint (message/hidden semantics
//       preserved), and an off-GUI-thread call is the documented no-op.
//   (c) TestTooltipPickerUserVectorSupply - both tooltip picker producers
//       (source and target dropdowns) copy the resolved menu engine's
//       user_languages into PickerInit (source pins), and the data path
//       MenuEngineResolution -> PickerInit -> PickerState actually surfaces
//       the custom-user rows (headless, no modal picker).
// ===========================================================================

namespace {

// Reads a repo-relative source file the way the other source-pin suites do
// (exe dir, then one and two levels up - the test binary lives in build/).
std::string U7TipReadSrc(const char* rel) {
    std::string out;
    const char* prefixes[] = {"", "../", "../../"};
    for (const char* pre : prefixes) {
        std::ifstream in((std::string(pre) + rel).c_str(), std::ios::binary);
        if (in) {
            out.assign((std::istreambuf_iterator<char>(in)),
                       std::istreambuf_iterator<char>());
            break;
        }
    }
    return out;
}

size_t U7CountOf(const std::string& hay, const std::string& needle) {
    size_t n = 0;
    size_t pos = 0;
    while ((pos = hay.find(needle, pos)) != std::string::npos) {
        ++n;
        pos += needle.size();
    }
    return n;
}

// Function body = [marker, first column-0 `}` after it) - the same extraction
// the W5/C1+C2 brush pins use, so the shape stays consistent.
std::string U7FuncBody(const std::string& src, const std::string& marker) {
    const size_t i = src.find(marker);
    if (i == std::string::npos) return std::string();
    const size_t j = src.find("\n}", i);
    return src.substr(i, (j == std::string::npos ? src.size() : j) - i);
}

} // namespace

// (a) A visible translation card: locale-only repaint vs target sync.
static void TestTooltipLocaleRepaintVisibleCard() {
    std::cout << "[RUN] Testing 261209_0001 U7 tooltip locale repaint (visible card)..." << std::endl;
    const int failures_before = g_failed_count;

    const HINSTANCE hInst = ::GetModuleHandleW(nullptr);
    const UiLocale initial_locale = I18n::GetCurrentLocale();
    I18n::SetLocale(UiLocale::English);

    TooltipWindow tooltip;
    if (!tooltip.Create(hInst)) {
        std::cout << "[SKIP] U7 tooltip locale repaint: TooltipWindow could not be created." << std::endl;
        I18n::SetLocale(initial_locale);
        return;
    }

    tooltip.ShowTranslation(200, 200, L"안녕하세요", "KO", "English", L"Hello");
    ParkOffscreenForTest(tooltip.GetHwnd());
    TEST_CHECK(tooltip.IsVisible(), "U7: ShowTranslation publishes a visible translation card");
    TEST_CHECK(tooltip.GetTargetLang() == "English", "U7: the card starts on target English");
    TEST_CHECK(!tooltip.IsMessageMode(), "U7: the card starts in translation mode");
    TEST_CHECK(!tooltip.IsPinned(), "U7: a fresh card starts unpinned");

    const uint64_t render_before = tooltip.RenderCountForTest();

    // Same-target sync stays the target path's early return: no repaint.
    tooltip.RefreshTargetLanguageFromConfig("English");
    TEST_CHECK(tooltip.RenderCountForTest() == render_before,
               "U7: RefreshTargetLanguageFromConfig with an unchanged target does not repaint");
    TEST_CHECK(tooltip.GetTargetLang() == "English",
               "U7: the same-target sync keeps the target label");

    // The locale-only seam repaints even though the target is unchanged.
    tooltip.RepaintForLocaleChange();
    TEST_CHECK(tooltip.RenderCountForTest() == render_before + 1,
               "U7: RepaintForLocaleChange repaints a visible card with an unchanged target");
    TEST_CHECK(tooltip.IsVisible(), "U7: the repaint keeps the card visible");
    TEST_CHECK(tooltip.GetTargetLang() == "English", "U7: the repaint does not change the target");
    TEST_CHECK(tooltip.GetSourceText() == L"안녕하세요" &&
                   tooltip.GetSourceLangCode() == "KO" &&
                   tooltip.GetTranslatedText() == L"Hello",
               "U7: the repaint does not touch source/body content");
    TEST_CHECK(!tooltip.IsPinned(), "U7: the repaint does not change the pin state");

    // A real UI-locale switch repaints again, still target-neutral.
    I18n::SetLocale(UiLocale::Korean);
    tooltip.RepaintForLocaleChange();
    TEST_CHECK(tooltip.RenderCountForTest() == render_before + 2,
               "U7: a locale change repaints through the locale seam");
    TEST_CHECK(tooltip.GetTargetLang() == "English",
               "U7: the locale repaint leaves the target unchanged");
    TEST_CHECK(!tooltip.IsMessageMode() && tooltip.IsVisible(),
               "U7: the locale repaint preserves translation-mode visibility semantics");

    // Target sync itself is unchanged: a real change re-labels and re-renders.
    tooltip.RefreshTargetLanguageFromConfig("Korean");
    TEST_CHECK(tooltip.RenderCountForTest() == render_before + 3,
               "U7: a real target change still repaints through the target seam");
    TEST_CHECK(tooltip.GetTargetLang() == "Korean",
               "U7: a real target change still re-labels the target");

    // ... and the early return is still there for the NEW value.
    tooltip.RefreshTargetLanguageFromConfig("Korean");
    TEST_CHECK(tooltip.RenderCountForTest() == render_before + 3,
               "U7: the target seam keeps its same-value early return after a change");

    // One more locale repaint on the changed target: target stays put.
    tooltip.RepaintForLocaleChange();
    TEST_CHECK(tooltip.RenderCountForTest() == render_before + 4,
               "U7: the locale seam repaints again after a target change");
    TEST_CHECK(tooltip.GetTargetLang() == "Korean",
               "U7: the locale seam never mutates the target");

    tooltip.Dismiss();
    tooltip.Destroy();
    I18n::SetLocale(initial_locale);

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] U7 tooltip locale repaint (visible card) completed." << std::endl;
    } else {
        std::cout << "[FAIL] U7 tooltip locale repaint (visible card): "
                  << (g_failed_count - failures_before) << " check(s) failed." << std::endl;
    }
}

// (b) Hidden / message / no-window cards never repaint; off-thread is a no-op.
static void TestTooltipLocaleRepaintHiddenMessageNoWindow() {
    std::cout << "[RUN] Testing 261209_0001 U7 tooltip locale repaint (hidden/message/no-window)..." << std::endl;
    const int failures_before = g_failed_count;

    // ---- no-window: a default-constructed tooltip never renders -----------
    {
        TooltipWindow bare;
        bare.RepaintForLocaleChange();
        TEST_CHECK(bare.RenderCountForTest() == 0,
                   "U7: RepaintForLocaleChange on a windowless tooltip is a no-op");
        bare.RefreshTargetLanguageFromConfig("English");
        TEST_CHECK(bare.RenderCountForTest() == 0,
                   "U7: the target seam is also a no-op without a window");
    }

    const HINSTANCE hInst = ::GetModuleHandleW(nullptr);
    const UiLocale initial_locale = I18n::GetCurrentLocale();
    I18n::SetLocale(UiLocale::English);

    TooltipWindow tooltip;
    if (!tooltip.Create(hInst)) {
        std::cout << "[SKIP] U7 tooltip locale repaint: TooltipWindow could not be created." << std::endl;
        I18n::SetLocale(initial_locale);
        return;
    }

    // ---- hidden: the dismiss semantics are preserved ----------------------
    tooltip.ShowTranslation(200, 200, L"안녕하세요", "KO", "English", L"Hello");
    ParkOffscreenForTest(tooltip.GetHwnd());
    TEST_CHECK(tooltip.IsVisible(), "U7 hidden: the card shows before the dismiss");
    tooltip.Dismiss();
    TEST_CHECK(!tooltip.IsVisible(), "U7 hidden: Dismiss hides the card");
    {
        const uint64_t hidden_before = tooltip.RenderCountForTest();
        tooltip.RepaintForLocaleChange();
        TEST_CHECK(tooltip.RenderCountForTest() == hidden_before,
                   "U7: RepaintForLocaleChange does not repaint a hidden card");
        TEST_CHECK(!tooltip.IsVisible(),
                   "U7: the locale seam does not resurrect a hidden card");
        tooltip.RefreshTargetLanguageFromConfig("Korean");
        TEST_CHECK(tooltip.RenderCountForTest() == hidden_before,
                   "U7: the target seam keeps its hidden no-op");
        TEST_CHECK(!tooltip.IsVisible(),
                   "U7: the target seam does not resurrect a hidden card either");
    }

    // ---- message mode: the REQ-R08 notice keeps its message semantics -----
    tooltip.ShowMessage(200, 200, L"알림", L"본문");
    ParkOffscreenForTest(tooltip.GetHwnd());
    TEST_CHECK(tooltip.IsVisible(), "U7 message: the notice card shows");
    TEST_CHECK(tooltip.IsMessageMode(), "U7 message: the notice card is in message mode");
    {
        const uint64_t message_before = tooltip.RenderCountForTest();
        tooltip.RepaintForLocaleChange();
        TEST_CHECK(tooltip.RenderCountForTest() == message_before,
                   "U7: RepaintForLocaleChange does not repaint a message card");
        TEST_CHECK(tooltip.IsVisible() && tooltip.IsMessageMode(),
                   "U7: the locale seam preserves message-mode semantics");
        tooltip.RefreshTargetLanguageFromConfig("Korean");
        TEST_CHECK(tooltip.RenderCountForTest() == message_before,
                   "U7: the target seam keeps its message-mode no-op");
    }
    tooltip.Dismiss();

    // ---- cross-thread: the documented GUI-only no-op ----------------------
    tooltip.ShowTranslation(200, 200, L"안녕하세요", "KO", "English", L"Hello");
    ParkOffscreenForTest(tooltip.GetHwnd());
    TEST_CHECK(tooltip.IsVisible(), "U7 thread: the card shows for the thread probe");
    {
        const uint64_t thread_before = tooltip.RenderCountForTest();
        std::thread producer([&tooltip]() {
            tooltip.RepaintForLocaleChange();
        });
        producer.join();
        TEST_CHECK(tooltip.RenderCountForTest() == thread_before,
                   "U7: an off-GUI-thread RepaintForLocaleChange is a documented no-op");
        tooltip.RepaintForLocaleChange();
        TEST_CHECK(tooltip.RenderCountForTest() == thread_before + 1,
                   "U7: the same call on the GUI thread still repaints");
        TEST_CHECK(tooltip.IsVisible() && !tooltip.IsMessageMode(),
                   "U7: neither call altered the card's mode or visibility");
    }

    tooltip.Dismiss();
    tooltip.Destroy();
    I18n::SetLocale(initial_locale);

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] U7 tooltip locale repaint (hidden/message/no-window) completed." << std::endl;
    } else {
        std::cout << "[FAIL] U7 tooltip locale repaint (hidden/message/no-window): "
                  << (g_failed_count - failures_before) << " check(s) failed." << std::endl;
    }
}

// (c) Picker producer data: user_languages rides every tooltip picker request.
static void TestTooltipPickerUserVectorSupply() {
    std::cout << "[RUN] Testing 261209_0001 U7 tooltip picker user-language supply..." << std::endl;
    const int failures_before = g_failed_count;

    // ---- source pins: BOTH producers copy the resolved menu engine view ---
    const std::string tip = U7TipReadSrc("src/ui/tooltip.cpp");
    const std::string tipH = U7TipReadSrc("src/ui/tooltip.hpp");
    if (tip.empty() || tipH.empty()) {
        std::cout << "[SKIP] U7 picker supply: tooltip sources not resolvable from the test CWD." << std::endl;
        return;
    }
    TEST_CHECK(U7CountOf(tip, "language_palette::PickerInit picker_req;") == 2,
               "U7 supply: tooltip.cpp has exactly two picker request producers");
    TEST_CHECK(U7CountOf(tip, "picker_req.user_languages = menu_engine.user_languages;") == 2,
               "U7 supply: both picker producers copy the resolved user_languages");
    {
        const size_t construct = tip.find("language_palette::PickerInit picker_req;");
        const size_t supply = tip.find("picker_req.user_languages = menu_engine.user_languages;");
        TEST_CHECK(construct != std::string::npos && supply != std::string::npos &&
                       supply > construct && supply < tip.find("language_palette::PickerInit picker_req;", construct + 1),
                   "U7 supply: the source producer supplies users before its menu dispatch");
        const size_t construct2 = tip.find("language_palette::PickerInit picker_req;", construct + 1);
        const size_t supply2 = tip.find("picker_req.user_languages = menu_engine.user_languages;", supply + 1);
        TEST_CHECK(construct2 != std::string::npos && supply2 != std::string::npos &&
                       supply2 > construct2,
                   "U7 supply: the target producer supplies users before its menu dispatch");
    }

    // ---- structural pins: the two seams keep their distinct contracts -----
    const std::string repaint_body =
        U7FuncBody(tip, "void TooltipWindow::RepaintForLocaleChange() {");
    TEST_CHECK(!repaint_body.empty(), "U7 pins: RepaintForLocaleChange body located");
    TEST_CHECK(repaint_body.find("target_lang_") == std::string::npos,
               "U7 pins: the locale seam never compares or writes the target");
    TEST_CHECK(repaint_body.find("is_message_mode_") != std::string::npos &&
                   repaint_body.find("card_visibility_.IsVisible()") != std::string::npos,
               "U7 pins: the locale seam keeps the hidden/message gates");
    TEST_CHECK(repaint_body.find("Render();") != std::string::npos &&
                   repaint_body.find("UpdateLayered();") != std::string::npos,
               "U7 pins: the locale seam repaints through the existing Render/UpdateLayered pair");
    TEST_CHECK(repaint_body.find("GetCurrentThreadId()") != std::string::npos,
               "U7 pins: the locale seam keeps the GUI-thread contract");
    TEST_CHECK(U7CountOf(tipH, "void RepaintForLocaleChange();") == 1,
               "U7 pins: tooltip.hpp declares the public locale seam exactly once");

    const std::string target_body =
        U7FuncBody(tip, "void TooltipWindow::RefreshTargetLanguageFromConfig(std::string_view new_target) {");
    TEST_CHECK(!target_body.empty(), "U7 pins: RefreshTargetLanguageFromConfig body located");
    TEST_CHECK(target_body.find("if (target_lang_ == new_target)") != std::string::npos,
               "U7 pins: the target seam keeps its same-target early return");
    TEST_CHECK(target_body.find("kRefreshTargetLangMessage") != std::string::npos,
               "U7 pins: the target seam keeps its cross-thread marshal path");

    // ---- data path: MenuEngineResolution -> PickerInit -> PickerState -----
    // Exactly what both producers now do at menu-build time, verified headless
    // (no window, no modal picker): the user vector reaches the picker pool as
    // searchable custom rows.
    {
        using language_palette::PickerInit;
        using language_palette::PickerRole;
        using language_palette::PickerState;
        using language_palette::PickerSurface;

        UserLanguage first;
        first.native_name = "사용자 알파";
        first.english_name = "U7 Custom Alpha";
        UserLanguage second;
        second.native_name = "U7 Custom Beta";
        second.english_name = "U7 Custom Beta";

        TooltipWindow::MenuEngineResolution res;
        res.engine = LanguageEngine::OpenAi;
        res.is_auto = false;
        res.local_host_available = false;
        res.user_languages = {first, second};

        PickerInit req;
        req.surface = PickerSurface::TooltipPill;
        req.role = PickerRole::Source;
        req.engine = res.engine;
        req.source_code = "AUTO";
        req.target_code = "EN";
        req.user_languages = res.user_languages; // the U7 producer assignment

        PickerState state(req);
        TEST_CHECK(state.SetQuery("U7 Custom Alpha") && state.hits().size() == 1 &&
                       state.IsUserRow(state.hits()[0].language),
                   "U7 supply: the produced request surfaces the first custom row");
        TEST_CHECK(state.SetQuery("사용자 알파") && state.hits().size() == 1 &&
                       state.IsUserRow(state.hits()[0].language),
                   "U7 supply: the produced request surfaces native-name matches");
        state.ClearQuery();
        TEST_CHECK(state.hits().size() >= 2,
                   "U7 supply: the merged pool holds registry rows plus the two custom rows");
        if (state.hits().size() >= 2) {
            TEST_CHECK(state.UserForRow(state.hits()[state.hits().size() - 2].language) ==
                               &state.init().user_languages[0] &&
                           state.UserForRow(state.hits()[state.hits().size() - 1].language) ==
                               &state.init().user_languages[1],
                       "U7 supply: both custom rows land after the registry rows in config order");
        }

        // Target role: the same supply, still excluding AUTO (existing rule).
        PickerInit req_tgt;
        req_tgt.surface = PickerSurface::TooltipPill;
        req_tgt.role = PickerRole::Target;
        req_tgt.engine = res.engine;
        req_tgt.source_code = "AUTO";
        req_tgt.target_code = "EN";
        req_tgt.user_languages = res.user_languages;
        PickerState state_tgt(req_tgt);
        bool has_auto = false;
        for (const auto& hit : state_tgt.hits()) {
            if (hit.language && hit.language->code == "AUTO") has_auto = true;
        }
        TEST_CHECK(!has_auto, "U7 supply: the target-role request keeps AUTO unofferable");
        TEST_CHECK(state_tgt.SetQuery("U7 Custom Beta") && state_tgt.hits().size() == 1 &&
                       state_tgt.IsUserRow(state_tgt.hits()[0].language),
                   "U7 supply: the target-role request surfaces the second custom row");

        // An empty vector produces the pre-U7 pool shape (no synthetic rows).
        PickerInit req_empty;
        req_empty.surface = PickerSurface::TooltipPill;
        req_empty.role = PickerRole::Source;
        req_empty.engine = res.engine;
        PickerState state_empty(req_empty);
        bool any_user_row = false;
        for (const auto& hit : state_empty.hits()) {
            if (state_empty.IsUserRow(hit.language)) any_user_row = true;
        }
        TEST_CHECK(!any_user_row,
                   "U7 supply: an empty user vector adds no synthetic rows");
        TEST_CHECK(state_empty.hits().size() + 2 == state.hits().size(),
                   "U7 supply: the two users account for exactly two extra rows");
    }

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] U7 tooltip picker user-language supply completed." << std::endl;
    } else {
        std::cout << "[FAIL] U7 tooltip picker user-language supply: "
                  << (g_failed_count - failures_before) << " check(s) failed." << std::endl;
    }
}

static void TestTooltipLocaleRepaint() {
    TestTooltipLocaleRepaintVisibleCard();
    TestTooltipLocaleRepaintHiddenMessageNoWindow();
    TestTooltipPickerUserVectorSupply();
}
