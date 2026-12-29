// ---------------------------------------------------------------------------
// 261128_0001 (v0.10.11) — the CORE-DIALOG CHROME unit's suite.
//
// The settings-tray chrome unit (tests/261128_settings_tray_chrome_tests.inc)
// wired the hub and the tray to window_chrome.hpp; THIS unit wires the three
// most used core surfaces — the language search palette
// (src/ui/language_search_palette.cpp), the OpenAI settings dialog
// (src/ui/openai_settings_window.cpp) and the GGUF model manager
// (src/ui/gguf_model_manager_window.cpp, all THREE of its dialogs) — and
// proves, mechanically:
//
//   A. Per-dialog chrome pins — each file includes window_chrome.hpp; paints
//      from the ACTIVE theme tokens through ApplyDialogDarkChrome +
//      ApplyDarkExplorerThemeTree; routes all five WM_CTLCOLOR* messages
//      through its own DarkDialogBrushes::HandleCtlColor holder; and releases
//      that holder on WM_DESTROY. Zero OWNERDRAW anywhere (native controls
//      keep v6 UIE/IME). The GGUF file's THREE procs are nested modals, so
//      each proc must own its OWN holder (a nested dialog's destroy cleanup
//      must never reset the manager's brushes).
//
//   B. Ordering pins — chrome runs AFTER the runtime controls exist (the
//      palette's CreateChildren, the HF dialog's msctls_progress32, the
//      manager's duplicate-warning pair), so the DarkMode_Explorer tree walk
//      covers them.
//
//   C. Unchanged-behavior pins — the palette's keyboard focus discipline
//      (focus returns to the cue EDIT) and theme refresh path are intact; the
//      OpenAI profile/temperature controls and the 24-item template are
//      intact; the GGUF state machines (HF marquee/download cancel, rename
//      loop, duplicate cleanup) and their templates are intact.
//
//   D. Live behavior — DarkDialogBrushes holder isolation (the nested-dialog
//      model): resetting one holder never touches another. No window is
//      created.
//
// Fixtures: repository files only (A/B/C); process-local GDI brushes (D).
// ---------------------------------------------------------------------------

#include "../src/ui/window_chrome.hpp"

namespace {

// Uniquely named so this .inc never collides with the settings-tray suite's
// ReadRepoText/RegionBetween (all .inc files share one TU).
std::string CdcReadText(const wchar_t* rel) {
    const std::filesystem::path path = ResolveRepoFile(rel);
    if (path.empty()) {
        return std::string();
    }
    std::ifstream in(path, std::ios::binary);
    return std::string((std::istreambuf_iterator<char>(in)),
                       std::istreambuf_iterator<char>());
}

// The region between `begin_marker` and `end_marker` (first occurrence of
// each after the begin), or an empty string when a marker is missing.
std::string CdcRegion(const std::string& text, const char* begin_marker,
                      const char* end_marker) {
    const std::size_t begin = text.find(begin_marker);
    if (begin == std::string::npos) {
        return std::string();
    }
    const std::size_t end = text.find(end_marker, begin + std::char_traits<char>::length(begin_marker));
    if (end == std::string::npos) {
        return std::string();
    }
    return text.substr(begin, end - begin);
}

// The five CTLCOLOR reflections every wired dialog proc must route.
bool CdcAllCtlColorMessages(const std::string& region) {
    for (const char* msg : {"WM_CTLCOLORDLG", "WM_CTLCOLORSTATIC",
                            "WM_CTLCOLORBTN", "WM_CTLCOLOREDIT",
                            "WM_CTLCOLORLISTBOX"}) {
        if (region.find(msg) == std::string::npos) {
            return false;
        }
    }
    return true;
}

} // namespace

void TestCoreDialogChrome() {
    std::cout << "[RUN] Testing 261128_0001 core-dialog chrome wiring..."
              << std::endl;
    const int failures_before = g_failed_count;

    namespace chrome = emebalachat::ui::chrome;

    const std::string palette = CdcReadText(L"src\\ui\\language_search_palette.cpp");
    const std::string openai = CdcReadText(L"src\\ui\\openai_settings_window.cpp");
    const std::string gguf = CdcReadText(L"src\\ui\\gguf_model_manager_window.cpp");
    TEST_CHECK(!palette.empty(),
               "261128 cdc: language_search_palette.cpp resolves via "
               "ResolveRepoFile");
    TEST_CHECK(!openai.empty(),
               "261128 cdc: openai_settings_window.cpp resolves via "
               "ResolveRepoFile");
    TEST_CHECK(!gguf.empty(),
               "261128 cdc: gguf_model_manager_window.cpp resolves via "
               "ResolveRepoFile");

    // ---- A1. Palette source pins ------------------------------------------

    TEST_CHECK(palette.find("window_chrome.hpp") != std::string::npos,
               "261128 cdc: the palette includes window_chrome.hpp");
    TEST_CHECK(palette.find("PaletteGdiColor(") != std::string::npos,
               "261128 cdc: the palette owns the RRGGBB->BBGGRR GDI converter");
    TEST_CHECK(palette.find("static ui::chrome::DarkDialogBrushes brushes") !=
                   std::string::npos,
               "261128 cdc: the palette's brush set lives in a function-static "
               "holder");
    TEST_CHECK(palette.find("ui::GetActiveTheme()") != std::string::npos &&
                   palette.find("ApplyDialogDarkChrome(hwnd") != std::string::npos,
               "261128 cdc: ApplyPaletteChrome paints from the active theme "
               "via ApplyDialogDarkChrome");
    TEST_CHECK(palette.find("ApplyDarkExplorerThemeTree(hwnd)") !=
                   std::string::npos,
               "261128 cdc: DarkMode_Explorer applied to the palette tree "
               "(root + every child)");
    TEST_CHECK(CdcAllCtlColorMessages(palette),
               "261128 cdc: the palette handles all five WM_CTLCOLOR* messages");
    TEST_CHECK(palette.find(
                   "PaletteDarkBrushes().HandleCtlColor(msg, reinterpret_cast<HDC>(wParam), reinterpret_cast<HWND>(lParam))") !=
                   std::string::npos,
               "261128 cdc: palette CTLCOLOR messages route through "
               "DarkDialogBrushes::HandleCtlColor");
    TEST_CHECK(palette.find("PaletteDarkBrushes().Reset();") != std::string::npos,
               "261128 cdc: the palette brush set is released on WM_DESTROY");
    TEST_CHECK(palette.find("case WM_ERASEBKGND:") != std::string::npos,
               "261128 cdc: the palette popup face fills with the dark dialog "
               "brush (a WS_POPUP gets no WM_CTLCOLORDLG)");
    TEST_CHECK(palette.find("OWNERDRAW") == std::string::npos,
               "261128 cdc: the palette has zero owner draw (native EDIT/"
               "LISTBOX keep v6 IME/UIA)");

    // Ordering: the tree walk must see the children.
    {
        const std::size_t children = palette.find("CreateChildren(w)");
        const std::size_t chrome = palette.find("ApplyPaletteChrome(w.hwnd);");
        TEST_CHECK(children != std::string::npos && chrome != std::string::npos,
                   "261128 cdc: palette init calls CreateChildren and "
                   "ApplyPaletteChrome");
        TEST_CHECK(children != std::string::npos && chrome != std::string::npos &&
                       chrome > children,
                   "261128 cdc: ApplyPaletteChrome runs AFTER CreateChildren "
                   "(the EDIT/LISTBOX/STATIC children join the dark tree walk)");
    }

    // ---- A2. OpenAI settings source pins ----------------------------------

    TEST_CHECK(openai.find("window_chrome.hpp") != std::string::npos,
               "261128 cdc: the OpenAI dialog includes window_chrome.hpp");
    TEST_CHECK(openai.find("OpenAiGdiColor(") != std::string::npos,
               "261128 cdc: the OpenAI dialog owns the GDI color converter");
    TEST_CHECK(openai.find("static ui::chrome::DarkDialogBrushes brushes") !=
                   std::string::npos,
               "261128 cdc: the OpenAI brush set lives in a function-static "
               "holder");
    TEST_CHECK(openai.find("ui::GetActiveTheme()") != std::string::npos &&
                   openai.find("ApplyDialogDarkChrome(dlg") != std::string::npos,
               "261128 cdc: ApplyOpenAiChrome paints from the active theme via "
               "ApplyDialogDarkChrome");
    TEST_CHECK(openai.find("ApplyDarkExplorerThemeTree(dlg)") != std::string::npos,
               "261128 cdc: DarkMode_Explorer applied to the OpenAI dialog "
               "tree (root + every child)");
    TEST_CHECK(CdcAllCtlColorMessages(openai),
               "261128 cdc: the OpenAI dialog handles all five WM_CTLCOLOR* "
               "messages");
    TEST_CHECK(openai.find(
                   "OpenAiDarkBrushes().HandleCtlColor(msg, reinterpret_cast<HDC>(wp), reinterpret_cast<HWND>(lp))") !=
                   std::string::npos,
               "261128 cdc: OpenAI CTLCOLOR messages route through "
               "DarkDialogBrushes::HandleCtlColor");
    TEST_CHECK(openai.find("OpenAiDarkBrushes().Reset();") != std::string::npos,
               "261128 cdc: the OpenAI brush set is released on WM_DESTROY");
    TEST_CHECK(openai.find("OWNERDRAW") == std::string::npos,
               "261128 cdc: the OpenAI dialog has zero owner draw (native "
               "controls keep v6 IME/UIA)");

    // Ordering: chrome applied LAST in WM_INITDIALOG.
    {
        const std::string init =
            CdcRegion(openai, "case WM_INITDIALOG:", "case WM_TIMER:");
        TEST_CHECK(!init.empty(), "261128 cdc: OpenAI WM_INITDIALOG located");
        if (!init.empty()) {
            const std::size_t refill =
                init.find("RefillOpenAiProfileCombo(dlg, st, st->profiles.size());");
            const std::size_t chrome = init.find("ApplyOpenAiChrome(dlg);");
            TEST_CHECK(refill != std::string::npos && chrome != std::string::npos &&
                           chrome > refill,
                       "261128 cdc: ApplyOpenAiChrome runs LAST in "
                       "WM_INITDIALOG (every control joins the tree walk)");
        }
    }

    // ---- A3. GGUF manager source pins (three nested dialogs) --------------

    TEST_CHECK(gguf.find("window_chrome.hpp") != std::string::npos,
               "261128 cdc: the GGUF manager includes window_chrome.hpp");
    TEST_CHECK(gguf.find("GgufGdiColor(") != std::string::npos,
               "261128 cdc: the GGUF manager owns the GDI color converter");
    {
        std::size_t count = 0;
        for (std::size_t at = gguf.find("static ui::chrome::DarkDialogBrushes brushes");
             at != std::string::npos;
             at = gguf.find("static ui::chrome::DarkDialogBrushes brushes",
                            at + 1)) {
            ++count;
        }
        TEST_CHECK(count == 3,
                   "261128 cdc: each of the three GGUF dialog procs owns its "
                   "OWN brush holder (nested-modal isolation)");
    }
    TEST_CHECK(gguf.find("ApplyDialogDarkChrome(dlg") != std::string::npos &&
                   gguf.find("ApplyDarkExplorerThemeTree(dlg)") !=
                       std::string::npos,
               "261128 cdc: ApplyGgufDarkChrome paints from the active theme "
               "via ApplyDialogDarkChrome + the all-children theme walk");
    TEST_CHECK(gguf.find("OWNERDRAW") == std::string::npos,
               "261128 cdc: the GGUF dialogs have zero owner draw (native "
               "controls keep v6 IME/UIA)");

    struct GgufProcPin {
        const char* region_begin;
        const char* holder;
    };
    for (const GgufProcPin& pin :
         {GgufProcPin{"INT_PTR CALLBACK RenameModelProc(", "RenameDarkBrushes()"},
          GgufProcPin{"INT_PTR CALLBACK HfAddProc(", "HfAddDarkBrushes()"},
          GgufProcPin{"INT_PTR CALLBACK GgufManagerProc(", "ManagerDarkBrushes()"}}) {
        const std::string region = CdcRegion(gguf, pin.region_begin, "\n}\n");
        TEST_CHECK(!region.empty(), std::string("261128 cdc: ") + pin.region_begin +
                                        " region located");
        if (region.empty()) {
            continue;
        }
        TEST_CHECK(region.find(std::string("ApplyGgufDarkChrome(dlg, ") +
                                   pin.holder + ");") != std::string::npos,
                   std::string("261128 cdc: ") + pin.region_begin +
                       " applies the chrome with its OWN holder");
        TEST_CHECK(CdcAllCtlColorMessages(region),
                   std::string("261128 cdc: ") + pin.region_begin +
                       " handles all five WM_CTLCOLOR* messages");
        TEST_CHECK(region.find(std::string(pin.holder) +
                               ".HandleCtlColor(msg, reinterpret_cast<HDC>(wp), reinterpret_cast<HWND>(lp))") !=
                       std::string::npos,
                   std::string("261128 cdc: ") + pin.region_begin +
                       " routes CTLCOLOR through its OWN HandleCtlColor holder");
        TEST_CHECK(region.find(std::string(pin.holder) + ".Reset();") !=
                       std::string::npos,
                   std::string("261128 cdc: ") + pin.region_begin +
                       " releases its OWN brush set on WM_DESTROY");
    }

    // Ordering: the runtime-created controls join the tree walk.
    {
        const std::string hf = CdcRegion(gguf, "INT_PTR CALLBACK HfAddProc(", "\n}\n");
        const std::size_t prog = hf.find("PBM_SETMARQUEE");
        const std::size_t chrome = hf.find("ApplyGgufDarkChrome(dlg, HfAddDarkBrushes());");
        TEST_CHECK(!hf.empty() && prog != std::string::npos &&
                       chrome != std::string::npos && chrome > prog,
                   "261128 cdc: HF chrome runs AFTER the runtime "
                   "msctls_progress32 exists");
        const std::string mgr =
            CdcRegion(gguf, "INT_PTR CALLBACK GgufManagerProc(", "\n}\n");
        const std::size_t dup = mgr.find("ApplyDuplicateWarning(dlg, st);");
        const std::size_t mgr_chrome =
            mgr.find("ApplyGgufDarkChrome(dlg, ManagerDarkBrushes());");
        TEST_CHECK(!mgr.empty() && dup != std::string::npos &&
                       mgr_chrome != std::string::npos && mgr_chrome > dup,
                   "261128 cdc: manager chrome runs AFTER the runtime "
                   "duplicate-warning pair exists");
    }

    // ---- C. Unchanged-behavior pins ---------------------------------------

    // Palette: keyboard focus discipline (the cue EDIT keeps focus) and the
    // theme refresh / DPI path are untouched.
    {
        std::size_t count = 0;
        for (std::size_t at = palette.find("::SetFocus(w->cue);");
             at != std::string::npos;
             at = palette.find("::SetFocus(w->cue);", at + 1)) {
            ++count;
        }
        TEST_CHECK(count >= 2,
                   "261128 cdc: the palette still returns focus to the cue "
                   "EDIT (LBN_SETFOCUS + LBN_SELCHANGE arms intact)");
        TEST_CHECK(palette.find("HandleNavigationKey") != std::string::npos,
                   "261128 cdc: the palette's keyboard pre-translate hook is "
                   "untouched");
        TEST_CHECK(palette.find("case WM_DPICHANGED:") != std::string::npos,
                   "261128 cdc: the palette's theme/DPI refresh path is "
                   "untouched");
    }

    // OpenAI: profile/temperature controls and the frozen template intact.
    for (const char* marker :
         {"SyncTemperatureControls(", "RefillOpenAiProfileCombo(",
          "PlanOpenAiReasoningComboPopulate(", "IDC_TEMP_MODE", "IDC_TEMP_VALUE",
          "IDC_TEMP_WARN", "tb.Begin(title, 492, kOpenAiDesignHeightDlu, /*itemCount=*/37);"}) {
        TEST_CHECK(openai.find(marker) != std::string::npos,
                   std::string("261128 cdc: OpenAI control/logic marker "
                               "unchanged: ") + marker);
    }

    // GGUF: state machines and templates intact.
    for (const char* marker :
         {"st->marquee_active = true;", "st->marquee_active = false;",
          "HfJoinWorker(st);", "st->cancel.store(true);", "PBS_MARQUEE",
          "RunDuplicateCleanup", "NormalizeHfUrl(",
          "tb.Begin(dlg_title, 220, 54, /*itemCount=*/4);",
          "tb.Begin(title, 284, 112, /*itemCount=*/8);",
          "tb.Begin(title, 262, 92, /*itemCount=*/5);"}) {
        TEST_CHECK(gguf.find(marker) != std::string::npos,
                   std::string("261128 cdc: GGUF state-machine/template marker "
                               "unchanged: ") + marker);
    }

    // ---- D. Live behavior: holder isolation (the nested-modal model) -------

    {
        chrome::DarkDialogBrushes outer;
        chrome::DarkDialogBrushes inner;
        outer.SetColors(RGB(0x22, 0x25, 0x2B), RGB(0x28, 0x2B, 0x32),
                        RGB(0xF3, 0xF4, 0xF6), RGB(0xA1, 0xA6, 0xB0));
        inner.SetColors(RGB(0x16, 0x16, 0x15), RGB(0x24, 0x24, 0x21),
                        RGB(0xF4, 0xF1, 0xEA), RGB(0xA8, 0xA4, 0x9C));
        TEST_CHECK(outer.dlg != nullptr && inner.dlg != nullptr &&
                       outer.dlg != inner.dlg,
                   "261128 cdc: two live holders own distinct brush objects");

        // The nested dialog's destroy cleanup resets ONLY its own holder.
        inner.Reset();
        TEST_CHECK(inner.dlg == nullptr && inner.edit == nullptr,
                   "261128 cdc: the inner holder resets clean");
        TEST_CHECK(outer.dlg != nullptr && outer.edit != nullptr,
                   "261128 cdc: the outer holder survives the inner reset "
                   "(nested-modal isolation)");
        TEST_CHECK(outer.HandleCtlColor(WM_CTLCOLORLISTBOX, nullptr) ==
                       outer.edit,
                   "261128 cdc: the surviving holder still reflects its "
                   "field brush");
        outer.Reset();
        TEST_CHECK(outer.dlg == nullptr && outer.edit == nullptr,
                   "261128 cdc: the outer holder resets clean too");
    }

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] 261128_0001 core-dialog chrome tests completed."
                  << std::endl;
    } else {
        std::cout << "[FAIL] 261128_0001 core-dialog chrome tests: "
                  << (g_failed_count - failures_before) << " check(s) failed."
                  << std::endl;
    }
}
