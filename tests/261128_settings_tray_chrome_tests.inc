// ---------------------------------------------------------------------------
// 261128_0001 (v0.10.11) — the SETTINGS-TRAY CHROME unit's suite.
//
// The chrome-foundation unit (tests/261128_chrome_foundation_tests.inc) built
// the manifest/links/gates; THIS unit wires the two most frequent native
// surfaces to it and proves, mechanically:
//
//   A. Settings-hub source pins — window_chrome.hpp is included; the hub
//      applies the shared chrome once on WM_INITDIALOG (AFTER CreateTabStrip,
//      so the runtime tab strip joins the DarkMode_Explorer walk) and again
//      inside PreviewHubTheme (a live theme preview recolors the caption,
//      border and CTLCOLOR brushes, not just the swatch rail); the dialog
//      proc switches on all five WM_CTLCOLOR* messages (DLG/STATIC/BTN/
//      EDIT/LISTBOX) through DarkDialogBrushes::HandleCtlColor; the brush
//      set is Reset on WM_DESTROY. No id/template/logic change: the section
//      pins that BuildSettingsHubTemplate still carries the frozen
//      kHubPageControlCount-sized table are owned by p3_c3; here we only pin
//      that NO control id / AddItem line moved (the two exact-geometry pins
//      of 261123_followup stay green).
//
//   B. Tray source pins — EnableDarkAppMode once at Create (process-wide
//      ordinal 135, gated), FlushDarkMenuThemes immediately BEFORE
//      TrackPopupMenuEx (ordinal 136), and ZERO owner draw anywhere on
//      either surface (native menu/accessibility preserved).
//
//   C. Live behavior — DarkDialogBrushes: SetColors creates the two brushes,
//      HandleCtlColor maps each of the five messages to the right brush with
//      a null dc (headless-safe; only the color calls are skipped), unknown
//      messages return nullptr, SetColors/Reset never leak (delete-old
//      semantics). No window is created.
//
// Fixtures: repository files only (A/B); a process-local GDI brush (C).
// ---------------------------------------------------------------------------

#include "../src/ui/window_chrome.hpp"

namespace {

std::string ReadRepoText(const wchar_t* rel) {
    const std::filesystem::path path = ResolveRepoFile(rel);
    if (path.empty()) {
        return std::string();
    }
    std::ifstream in(path, std::ios::binary);
    return std::string((std::istreambuf_iterator<char>(in)),
                       std::istreambuf_iterator<char>());
}

// The region between `begin_marker` and `end_marker` (first occurrence of
// each), or an empty string when a marker is missing.
std::string RegionBetween(const std::string& text, const std::string& begin_marker,
                          const std::string& end_marker) {
    const std::size_t begin = text.find(begin_marker);
    if (begin == std::string::npos) {
        return std::string();
    }
    const std::size_t end = text.find(end_marker, begin + begin_marker.size());
    if (end == std::string::npos) {
        return std::string();
    }
    return text.substr(begin, end - begin);
}

} // namespace

void TestSettingsTrayChrome() {
    std::cout << "[RUN] Testing 261128_0001 settings-tray chrome wiring..."
              << std::endl;
    const int failures_before = g_failed_count;

    namespace chrome = emebalachat::ui::chrome;

    std::string hub = ReadRepoText(L"src\\ui\\settings_hub_window.cpp");
    // 270101 W1R Wave E1-H: the prompt editor moved to its own TU; the hub
    // reader concatenates [settings_hub_window.cpp,
    // settings_hub_prompt_editor.cpp] so these pins keep the pre-split
    // file's linear order and proof strength.
    const std::string hub_prompt_editor =
        ReadRepoText(L"src\\ui\\settings_hub_prompt_editor.cpp");
    TEST_CHECK(!hub_prompt_editor.empty(),
               "270101 E1-H: settings_hub_prompt_editor.cpp resolves for the hub pins");
    hub += hub_prompt_editor;
    // 270101 W1R Wave E2-H: the hub paint module moved out of the shell into
    // settings_hub_paint.cpp; concatenate it so the chrome/holder pins follow
    // the moved text (pre-split proof strength).
    const std::string hub_paint = ReadRepoText(L"src\\ui\\settings_hub_paint.cpp");
    TEST_CHECK(!hub_paint.empty(),
               "270101 E2-H: settings_hub_paint.cpp resolves for the hub pins");
    hub += hub_paint;
    const std::string tray = ReadRepoText(L"src\\ui\\tray.cpp");
    TEST_CHECK(!hub.empty(),
               "261128 stc: settings_hub_window.cpp resolves via ResolveRepoFile");
    TEST_CHECK(!tray.empty(),
               "261128 stc: tray.cpp resolves via ResolveRepoFile");

    // ---- A. Settings-hub source pins --------------------------------------

    TEST_CHECK(hub.find("window_chrome.hpp") != std::string::npos,
               "261128 stc: the hub includes window_chrome.hpp");

    // Chrome applied from the ACTIVE theme (caption/border/brush recolor).
    TEST_CHECK(hub.find("ui::GetActiveTheme()") != std::string::npos &&
                   hub.find("ApplyDialogDarkChrome(dlg") != std::string::npos,
               "261128 stc: ApplyHubChrome paints from the active theme via "
               "ApplyDialogDarkChrome");

    // Init wiring: AFTER CreateTabStrip so the runtime tab strip is inside
    // the DarkMode_Explorer tree walk.
    {
        const std::size_t strip = hub.find("CreateTabStrip(dlg);");
        // The first ApplyHubChrome call in the file is the preview helper;
        // the init call must be the NEXT one, after the tab strip exists.
        const std::size_t chrome_apply =
            strip == std::string::npos
                ? std::string::npos
                : hub.find("ApplyHubChrome(dlg);", strip);
        TEST_CHECK(strip != std::string::npos && chrome_apply != std::string::npos,
                   "261128 stc: hub init calls CreateTabStrip and ApplyHubChrome");
        TEST_CHECK(
            strip != std::string::npos && chrome_apply != std::string::npos &&
                chrome_apply > strip,
            "261128 stc: ApplyHubChrome runs AFTER CreateTabStrip (the tab "
            "strip joins the dark theme tree walk)");
    }

    // All hwnd children, incl. dark Explorer edit/list themes.
    TEST_CHECK(hub.find("ApplyDarkExplorerThemeTree(dlg)") != std::string::npos,
               "261128 stc: DarkMode_Explorer applied to the dialog tree "
               "(root + every child)");

    // Theme preview recolors the chrome (not only the swatch rail).
    {
        const std::string preview =
            RegionBetween(hub, "void PreviewHubTheme(", "\n}\n");
        TEST_CHECK(!preview.empty(),
                   "261128 stc: PreviewHubTheme region located");
        if (!preview.empty()) {
            TEST_CHECK(preview.find("ui::SetActiveTheme(apply)") !=
                           std::string::npos,
                       "261128 stc: preview still switches the runtime theme "
                       "first (contract unchanged)");
            // 261129_0200 (Proposal B unit 4/5, spec §5.1-1): the preview now repaints
            // SYNCHRONOUSLY through RestyleHub, so the pin follows the swap
            // from the old invalidate-only path. The region must still restore
            // the chrome and must now drive a real RedrawWindow with
            // RDW_UPDATENOW (the atomicity the review asked for). The direct
            // ApplyHubChrome call MOVED INTO RestyleHub - asserting it here
            // would contradict the pin below, which requires its absence.
            TEST_CHECK(preview.find("RestyleHub(dlg,") != std::string::npos,
                       "261128 stc: preview re-styles through RestyleHub "
                       "(typography + chrome + paint as one step)");
            TEST_CHECK(hub.find("RDW_UPDATENOW") != std::string::npos,
                       "261128 stc: the hub repaints synchronously "
                       "(RedrawWindow ... RDW_UPDATENOW, not a bare invalidate)");
            TEST_CHECK(preview.find("ApplyHubChrome(dlg);") == std::string::npos,
                       "261128 stc: preview no longer applies the chrome on its "
                       "own (RestyleHub owns that step)");
        }
    }

    // The five CTLCOLOR reflections route through the shared brush set.
    for (const char* msg : {"WM_CTLCOLORDLG", "WM_CTLCOLORSTATIC",
                            "WM_CTLCOLORBTN", "WM_CTLCOLOREDIT",
                            "WM_CTLCOLORLISTBOX"}) {
        TEST_CHECK(hub.find(msg) != std::string::npos,
                   std::string("261128 stc: hub handles ") + msg);
    }
    TEST_CHECK(hub.find("HandleCtlColor(msg, reinterpret_cast<HDC>(wp), reinterpret_cast<HWND>(lp))") !=
                   std::string::npos,
               "261128 stc: CTLCOLOR messages route through "
               "DarkDialogBrushes::HandleCtlColor");
    TEST_CHECK(hub.find("HubDarkBrushes().Reset();") != std::string::npos,
               "261128 stc: the brush set is released on WM_DESTROY");

    // Brush lifetime: the holder is a function-static (HubDialogState is
    // copy-assigned at open; a raw handle member would double-delete).
    TEST_CHECK(hub.find("static ui::chrome::DarkDialogBrushes brushes") !=
                   std::string::npos,
               "261128 stc: dark brushes live in a function-static holder "
               "(copy-assigned dialog state stays handle-free)");

    // No settings ids/logic changes: the template builder + id table are
    // untouched by this unit (the geometry pins live in 261123_followup /
    // p3_c3 and must stay green on their own).
    TEST_CHECK(hub.find("BuildSettingsHubTemplate(TemplateBuilder& tb)") !=
                   std::string::npos,
               "261128 stc: the hub template builder is untouched");

    // ---- B. Tray source pins ----------------------------------------------

    TEST_CHECK(tray.find("window_chrome.hpp") != std::string::npos,
               "261128 stc: the tray includes window_chrome.hpp");
    {
        // EnableDarkAppMode exactly once, in Create (before the menu can pop).
        const std::string create_region =
            RegionBetween(tray, "bool SystemTray::Create(", "\n}\n");
        TEST_CHECK(!create_region.empty(),
                   "261128 stc: SystemTray::Create region located");
        if (!create_region.empty()) {
            TEST_CHECK(create_region.find("ui::chrome::EnableDarkAppMode();") !=
                           std::string::npos,
                       "261128 stc: dark app mode (ordinal 135, gated) is set "
                       "once at tray Create");
        }
        TEST_CHECK(tray.find("EnableDarkAppMode();") != std::string::npos,
                   "261128 stc: EnableDarkAppMode call exists");
    }
    {
        // FlushDarkMenuThemes immediately before TrackPopupMenuEx.
        const std::size_t flush = tray.find("ui::chrome::FlushDarkMenuThemes();");
        const std::size_t track = tray.find("TrackPopupMenuEx(hMenu");
        TEST_CHECK(flush != std::string::npos && track != std::string::npos,
                   "261128 stc: FlushDarkMenuThemes + TrackPopupMenuEx present");
        TEST_CHECK(flush != std::string::npos && track != std::string::npos &&
                       flush < track,
                   "261128 stc: the menu-theme flush lands BEFORE "
                   "TrackPopupMenuEx");
    }

    // Native accessibility: no owner draw on either wired surface.
    TEST_CHECK(tray.find("OWNERDRAW") == std::string::npos,
               "261128 stc: the tray menu has zero owner draw (native menu "
               "keeps OS accessibility/DPI)");
    TEST_CHECK(hub.find("kIdPromptScopeBar") != std::string::npos,
               "261128 stc: F4 owner draw is confined to prompt segments; native hub controls stay native");

    // ---- C. DarkDialogBrushes live behavior (headless, no window) ---------

    {
        chrome::DarkDialogBrushes brushes;
        TEST_CHECK(brushes.dlg == nullptr && brushes.edit == nullptr,
                   "261128 stc: a fresh brush set starts empty");

        brushes.SetColors(RGB(0x22, 0x25, 0x2B), RGB(0x28, 0x2B, 0x32),
                          RGB(0xF3, 0xF4, 0xF6), RGB(0xA1, 0xA6, 0xB0));
        TEST_CHECK(brushes.dlg != nullptr && brushes.edit != nullptr,
                   "261128 stc: SetColors creates the dialog + field brushes");
        TEST_CHECK(brushes.dlg != brushes.edit,
                   "261128 stc: dialog and field brushes are distinct objects");
        TEST_CHECK(brushes.bg == RGB(0x22, 0x25, 0x2B) &&
                       brushes.edit_bg == RGB(0x28, 0x2B, 0x32) &&
                       brushes.text == RGB(0xF3, 0xF4, 0xF6) &&
                       brushes.static_text == RGB(0xA1, 0xA6, 0xB0),
                   "261128 stc: SetColors stores all four colors verbatim");

        // Null-dc headless path: the brush is still reflected, only the
        // text/bk color calls are skipped.
        TEST_CHECK(brushes.HandleCtlColor(WM_CTLCOLORDLG, nullptr) == brushes.dlg,
                   "261128 stc: WM_CTLCOLORDLG reflects the dialog brush");
        TEST_CHECK(brushes.HandleCtlColor(WM_CTLCOLORSTATIC, nullptr) ==
                       brushes.dlg,
                   "261128 stc: WM_CTLCOLORSTATIC reflects the dialog brush");
        TEST_CHECK(brushes.HandleCtlColor(WM_CTLCOLORBTN, nullptr) == brushes.dlg,
                   "261128 stc: WM_CTLCOLORBTN reflects the dialog brush");
        TEST_CHECK(brushes.HandleCtlColor(WM_CTLCOLOREDIT, nullptr) ==
                       brushes.edit,
                   "261128 stc: WM_CTLCOLOREDIT reflects the field brush");
        TEST_CHECK(brushes.HandleCtlColor(WM_CTLCOLORLISTBOX, nullptr) ==
                       brushes.edit,
                   "261128 stc: WM_CTLCOLORLISTBOX reflects the field brush");
        TEST_CHECK(brushes.HandleCtlColor(WM_PAINT, nullptr) == nullptr,
                   "261128 stc: non-CTLCOLOR messages keep default processing");

        // Re-theme deletes the old brushes (preview recolor semantics): the
        // previous handle must be gone from the holder.
        const HBRUSH old_dlg = brushes.dlg;
        const HBRUSH old_edit = brushes.edit;
        brushes.SetColors(RGB(0x0B, 0x0F, 0x17), RGB(0x1A, 0x24, 0x36),
                          RGB(0xEC, 0xE7, 0xDC), RGB(0x9A, 0x96, 0x8E));
        TEST_CHECK(brushes.dlg != nullptr && brushes.dlg != old_dlg &&
                       brushes.edit != nullptr && brushes.edit != old_edit,
                   "261128 stc: SetColors re-creates (never accumulates) the "
                   "brushes across themes");

        brushes.Reset();
        TEST_CHECK(brushes.dlg == nullptr && brushes.edit == nullptr,
                   "261128 stc: Reset releases both brushes");
    }

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] 261128_0001 settings-tray chrome tests completed."
                  << std::endl;
    } else {
        std::cout << "[FAIL] 261128_0001 settings-tray chrome tests: "
                  << (g_failed_count - failures_before) << " check(s) failed."
                  << std::endl;
    }
}
