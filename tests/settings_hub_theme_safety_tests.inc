// ---------------------------------------------------------------------------
// 261129_0200 (Proposal B unit 3) — the settings-hub chrome theme-safety
// suite (architect-report T2: hook-ins #5/#7/#8 over the chrome subclass stack
// landed in src/ui/settings_hub_chrome.hpp).
//
// What this proves, over a REAL hidden hub (CreateSettingsHubForTest seam,
// HWND_MESSAGE parent, no-op save_config witness; AGENTS.md §10 zero screen
// intrusion):
//   * #5 GDI leak: 20 live theme-preview cycles (every theme radio click +
//     a full-dialog WM_PRINT that forces every chrome paint) plus a hub
//     destroy/re-open leave the process GDI object count FLAT
//     (GetGuiResources(GR_GDIOBJECTS) after <= before). The chrome resource
//     holder recreates only on a theme-key change and Reset()s on WM_DESTROY.
//   * #7 per-theme pixels, all 3 themes via the production BM_CLICK preview
//     path: the IDOK default-push dominant fill is the theme's accent_primary
//     and PAIRWISE DISTINCT across themes; the tab strip's pane band below
//     the tab row is pure surface_card (zero light TABP_PANE band, S4; 261229
//     One Surface keeps the strip as the deliberate surface_card plate); the
//     closed combo face is surface_elevated with light selection ink (never
//     the classic white island); the danger variant (kIdResetDefaults)
//     dominant is danger_fill; the checkbox face is the PAGE canvas
//     (surface_canvas since 261229 One Surface) with a border_strong glyph
//     outline and zero #FFFFFF pixels.
//   * #8 subclass parity + delegation: the pure id->kind contract counts
//     (tab 1 / push 21 / check 12 / radio 9 / combo 2 over the hub tables),
//     the cpp install(WM_INITDIALOG)/remove(WM_DESTROY) mirror pins, the High
//     Contrast first-branch delegation in every proc, and the DWM corner
//     pass-through (chrome.dwm_corner_preference -> ApplyWin11WindowChrome's
//     new 4th argument, default-argument compatibility preserved).
//
// Plus the pure paint-decision helper cases (push states x accent/danger,
// toggle/combo colors, the WCAG 3:1 box-border gate) that drive the same
// functions the procs call.
// ---------------------------------------------------------------------------

#include <commctrl.h>

#include "../src/ui/settings_hub_chrome.hpp"
#include "../src/ui/theme.hpp"
#include "../src/ui/window_chrome.hpp"

namespace {

double HcsLin(double c) {
    return c <= 0.04045 ? c / 12.92 : std::pow((c + 0.055) / 1.055, 2.4);
}
double HcsLum(DWORD rgb) {
    return 0.2126 * HcsLin(((rgb >> 16) & 0xFF) / 255.0) +
           0.7152 * HcsLin(((rgb >> 8) & 0xFF) / 255.0) +
           0.0722 * HcsLin((rgb & 0xFF) / 255.0);
}
double HcsContrast(DWORD a, DWORD b) {
    const double la = HcsLum(a), lb = HcsLum(b);
    const double hi = (la > lb) ? la : lb, lo = (la > lb) ? lb : la;
    return (hi + 0.05) / (lo + 0.05);
}

// One WM_PRINT pixel capture of a single hidden control (raw 0x00RRGGBB
// DWORDs, the little-endian DIB order - compare against raw tokens, NOT
// GdiOf; the 261129_0200 unit-2 finding 2 precedent).
struct HcsDib {
    bool ok = false;
    int w = 0, h = 0;
    std::vector<DWORD> px;
    DWORD dominant = 0;
    double light_pct = 0;  // pixels > 3x dominant luminance
    double dark_pct = 0;   // pixels < 0.5x dominant luminance
    int white = 0;         // #FFFFFF pixels
};

// The capture MESSAGE is a parameter so a gate can prove the arms agree:
// WM_PRINT and WM_PRINTCLIENT must produce the same dominant face (review
// R2-2 - the WM_PRINTCLIENT arm had no combo branch and painted a checkbox).
HcsDib HcsCaptureControlWith(HWND ctl, UINT message) {
    HcsDib out;
    RECT rc = {};
    ::GetClientRect(ctl, &rc);
    const int w = rc.right, h = rc.bottom;
    out.w = w;
    out.h = h;
    if (w <= 2 || h <= 2) return out;
    HDC screen = ::GetDC(nullptr);
    HDC mem = ::CreateCompatibleDC(screen);
    BITMAPINFO bmi = {};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = w;
    bmi.bmiHeader.biHeight = -h;
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    void* bits = nullptr;
    HBITMAP dib =
        ::CreateDIBSection(screen, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (dib == nullptr || bits == nullptr) {
        if (dib) ::DeleteObject(dib);
        ::DeleteDC(mem);
        ::ReleaseDC(nullptr, screen);
        return out;
    }
    HGDIOBJ old = ::SelectObject(mem, dib);
    std::memset(bits, 0x7E, static_cast<size_t>(w) * h * 4);
    ::SendMessageW(ctl, message, reinterpret_cast<WPARAM>(mem),
                   PRF_CLIENT | PRF_ERASEBKGND | PRF_CHILDREN);
    const DWORD* px = static_cast<const DWORD*>(bits);
    out.px.assign(px, px + static_cast<size_t>(w) * h);
    ::SelectObject(mem, old);
    ::DeleteObject(dib);
    ::DeleteDC(mem);
    ::ReleaseDC(nullptr, screen);
    out.ok = true;

    std::unordered_map<DWORD, int> hist;
    int painted = 0;
    for (const DWORD c : out.px) {
        const DWORD rgb = c & 0x00FFFFFF;
        if (rgb == 0x007E7E7E) continue;
        ++painted;
        ++hist[rgb];
        if (rgb == 0x00FFFFFF) ++out.white;
    }
    if (hist.empty()) return out;
    int best = 0;
    for (const auto& e : hist) {
        if (e.second > best) {
            best = e.second;
            out.dominant = e.first;
        }
    }
    const double dom_l = HcsLum(out.dominant);
    for (const auto& e : hist) {
        if (e.first == out.dominant) continue;
        const double cl = HcsLum(e.first);
        if (cl > 3.0 * dom_l + 0.01) out.light_pct += 100.0 * e.second / painted;
        if (cl < 0.5 * dom_l) out.dark_pct += 100.0 * e.second / painted;
    }
    return out;
}

DWORD HcsCountColor(const HcsDib& dib, DWORD color) {
    DWORD n = 0;
    for (const DWORD c : dib.px) {
        if ((c & 0x00FFFFFF) == (color & 0x00FFFFFF)) ++n;
    }
    return n;
}

// WM_PRINT wrapper (the default the existing gates read).
HcsDib HcsCaptureControl(HWND ctl) {
    return HcsCaptureControlWith(ctl, WM_PRINT);
}

// Pixels of `dib` in the horizontal band [y0, y1) that are NOT `color`.
int HcsBandNotColor(const HcsDib& dib, int y0, int y1, DWORD color) {
    int bad = 0;
    for (int y = y0; y < y1 && y < dib.h; ++y) {
        for (int x = 0; x < dib.w; ++x) {
            if ((dib.px[static_cast<size_t>(y) * dib.w + x] & 0x00FFFFFF) !=
                (color & 0x00FFFFFF))
                ++bad;
        }
    }
    return bad;
}

// The TCN_SELCHANGE production path (TCM_SETCURSEL is silent; the notify
// drives ShowPage) - the 261129_0200 unit-2 precedent.
void HcsSelectPage(HWND dlg, int page) {
    HWND tab = ::GetDlgItem(dlg, emebalachat::settings_hub::kIdTab);
    if (tab == nullptr) return;
    ::SendMessageW(tab, TCM_SETCURSEL, static_cast<WPARAM>(page), 0);
    NMHDR nm = {};
    nm.hwndFrom = tab;
    nm.idFrom = emebalachat::settings_hub::kIdTab;
    nm.code = TCN_SELCHANGE;
    ::SendMessageW(dlg, WM_NOTIFY, 0, reinterpret_cast<LPARAM>(&nm));
}

emebalachat::HubActions HcsNoOpSeam() {
    namespace sh = emebalachat::settings_hub;
    emebalachat::HubActions seam;
    seam.open_openai = [] {};
    seam.open_gguf_manager = [] {};
    seam.open_model_download = [] {};
    seam.open_user_language = [] {};
    seam.open_user_language_manager = [] {};
    seam.open_cheat_sheet = [] {};
    seam.check_updates = [] {};
    seam.reset_defaults = [] {};
    seam.open_ui_language_picker = [] {};
    seam.change_typing_pair = [] {};
    seam.change_drag_pair = [] {};
    seam.change_typing_target = [] {};
    seam.change_drag_target = [] {};
    seam.apply_extra = [](const sh::HubExtraSettings&) {};
    seam.after_apply = [](const sh::HubApplyResult&) {};
    // R2-06: the persist step is a witness that writes NOTHING.
    seam.save_config = [](emebalachat::AppConfig&) { return true; };
    return seam;
}

HWND HcsCreateHub() {
    emebalachat::AppConfig* cfg = new emebalachat::AppConfig();
    emebalachat::HubRuntimeState* runtime =
        new emebalachat::HubRuntimeState();
    HWND dlg = emebalachat::CreateSettingsHubForTest(*cfg, *runtime,
                                                     HWND_MESSAGE);
    delete runtime;
    delete cfg;
    return dlg;
}

} // namespace

void TestSettingsHubThemeSafety() {
    std::cout << "[RUN] Testing 261129_0200 hub chrome theme safety (T2 "
                 "#5/#7/#8)..." << std::endl;
    const int failures_before = g_failed_count;

    namespace sh = emebalachat::settings_hub;
    namespace hc = emebalachat::ui::hubchrome;
    namespace chrome = emebalachat::ui::chrome;
    namespace ui = emebalachat::ui;

    // ---- #8a. the pure id->kind contract (subclass parity map) -------------
    {
        int tab = 0, push = 0, check = 0, radio = 0, combo = 0, none = 0;
        const WORD all[] = {static_cast<WORD>(sh::kIdTab), IDOK, IDCANCEL};
        auto tally = [&](WORD id) {
            switch (hc::HubChromeKindForId(id)) {
                case hc::kHubChromeTabStrip: ++tab; break;
                case hc::kHubChromePushButton: ++push; break;
                case hc::kHubChromeCheckToggle: ++check; break;
                case hc::kHubChromeRadioToggle: ++radio; break;
                case hc::kHubChromeClosedCombo: ++combo; break;
                default: ++none; break;
            }
        };
        for (WORD id : all) tally(id);
        for (std::size_t i = 0; i < sh::kHubPageControlCount; ++i)
            tally(sh::kHubPageControlIds[i]);
        // 261226_0001 review remediation: the four ids the blueprint §6.3
        // defect list named as missing are classified now, so the push count
        // moves 15 -> 18 (the four are kIdTypingTargetChange,
        // kIdDragTargetChange, kIdSystemPromptEditor and kIdSupportEmebala; the
        // support button is footer chrome outside the page table, so only the
        // other three reach this tally).
        // 6-seat remediation (W2.5): the two Explain checkboxes joined the
        // check-toggle group, so the check tally moves 10 -> 12.
        // 261227_0001 P1-11(d): the three Tab-4 push buttons and two Tab-4
        // radios join their chrome groups, moving push 18 -> 21 and radio 7 -> 9.
        TEST_CHECK(tab == 1 && push == 21 && check == 12 && radio == 9 &&
                       combo == 2,
                   "261227 w0-b2 P1-11(d): the chrome contract owns exactly tab "
                   "1 / push 21 / check 12 / radio 9 / combo 2 of the hub tables "
                   "(+ the 2 Explain checkboxes, W2.5; + 5 Tab-4 controls)");
        TEST_CHECK(hc::HubChromeKindForId(sh::kIdTypingTargetChange) ==
                           hc::kHubChromePushButton &&
                       hc::HubChromeKindForId(sh::kIdDragTargetChange) ==
                           hc::kHubChromePushButton &&
                       hc::HubChromeKindForId(sh::kIdSystemPromptEditor) ==
                           hc::kHubChromePushButton &&
                       hc::HubChromeKindForId(sh::kIdSupportEmebala) ==
                           hc::kHubChromePushButton,
                   "261226 t1-ia T2 #8: the four omitted ids classify as push "
                   "buttons (blueprint §6.3 defect 6)");
        TEST_CHECK(hc::HubChromeKindForId(sh::kIdHotkeyToggle) ==
                           hc::kHubChromeNone &&
                       hc::HubChromeKindForId(sh::kIdUiThemeLabel) ==
                           hc::kHubChromeNone &&
                       hc::HubChromeKindForId(sh::kIdSamplingStatus) ==
                           hc::kHubChromeNone,
                   "261129 u3 T2 #8: edits/labels own no chrome paint (the "
                   "subclass stack never touches non-chrome controls)");
    }

    // ---- #8b. the pure paint-decision helpers (the same fns the procs call)-
    {
        hc::HubChromePalette p;
        p.surface_card = 0x22252B;
        p.surface_canvas = 0x1C1D21;
        p.surface_elevated = 0x202127;
        p.surface_hover = 0x333843;
        p.surface_pressed = 0x17191D;
        p.text_primary = 0xF3F5F8;
        p.text_secondary = 0xB6BCC7;
        p.text_dim = 0x9CA4B3;
        p.accent_primary = 0x60CDFF;
        p.accent_subtle = 0x16394D;
        p.accent_ink = 0x0B141A;
        p.danger_fill = 0x3B1A1E;
        p.danger_hover = 0x522329;
        p.danger_stroke = 0xE0564A;
        p.danger_ink = 0xFFD4D8;
        p.border_strong = 0x747C8C;
        p.focus_ring = 0x7AD7FF;

        TEST_CHECK(hc::HubPushFill(p, hc::kHubPushNormal, false, false) ==
                           p.surface_elevated &&
                       hc::HubPushFill(p, hc::kHubPushHover, false, false) ==
                           p.surface_hover &&
                       hc::HubPushFill(p, hc::kHubPushPressed, false, false) ==
                           p.surface_pressed &&
                       hc::HubPushFill(p, hc::kHubPushDisabled, false, false) ==
                           p.surface_pressed,
                   "261129 u3: push fills track state on the plain variant");
        TEST_CHECK(hc::HubPushFill(p, hc::kHubPushNormal, true, false) ==
                           p.accent_primary &&
                       hc::HubPushInk(p, hc::kHubPushNormal, true, false) ==
                           p.accent_ink &&
                       hc::HubPushBorder(p, hc::kHubPushNormal, true, false) ==
                           0,
                   "261129 u3: the accent (IDOK) variant is accent_primary on "
                   "accent_ink, frameless");
        TEST_CHECK(hc::HubPushFill(p, hc::kHubPushNormal, false, true) ==
                           p.danger_fill &&
                       hc::HubPushFill(p, hc::kHubPushHover, false, true) ==
                           p.danger_hover &&
                       hc::HubPushInk(p, hc::kHubPushNormal, false, true) ==
                           p.danger_ink &&
                       hc::HubPushBorder(p, hc::kHubPushNormal, false, true) ==
                           p.danger_stroke,
                   "261129 u3: the danger variant rides danger_fill/hover/"
                   "stroke/ink");
        TEST_CHECK(hc::HubPushInk(p, hc::kHubPushDisabled, true, false) ==
                           p.text_dim &&
                       hc::HubPushInk(p, hc::kHubPushDisabled, false, true) ==
                           p.text_dim,
                   "261129 u3: every disabled push reads text_dim");
        TEST_CHECK(hc::HubToggleBoxFill(p, true) == p.accent_primary &&
                       hc::HubToggleBoxFill(p, false) == p.surface_canvas &&
                       hc::HubToggleMarkInk(p, true) == p.accent_ink,
                   "261129 u3 / 261229 One Surface: the checked toggle is "
                   "accent_primary carrying an accent_ink mark; the unchecked "
                   "box is the page canvas face (surface_canvas)");
        TEST_CHECK(hc::HubToggleLabelInk(p, true, false) == p.text_primary &&
                       hc::HubToggleLabelInk(p, false, false) ==
                           p.text_secondary &&
                       hc::HubToggleLabelInk(p, false, true) == p.text_dim,
                   "261129 u3: toggle labels track checked/disabled");
        TEST_CHECK(hc::HubComboFace(p, false) == p.surface_elevated &&
                       hc::HubComboFace(p, true) == p.surface_pressed &&
                       hc::HubComboInk(p, false) == p.text_primary,
                   "261129 u3: the closed combo face is the elevated surface "
                   "(never the system window face)");
        TEST_CHECK(HcsContrast(hc::HubToggleBoxBorder(p, false, false),
                               p.surface_canvas) >= 3.0,
                   "261129 u3 / 261229 One Surface: the toggle outline is "
                   ">= 3:1 on the page canvas the box sits on");

        // Geometry pure helpers.
        TEST_CHECK(hc::HubToggleBoxSize(96) == 13 &&
                       hc::HubToggleBoxSize(192) == 26,
                   "261129 u3: the toggle box scales with DPI");
        TEST_CHECK(hc::HubTabRowHeight(13) > 13 &&
                       hc::HubTabRowHeight(20) > hc::HubTabRowHeight(13),
                   "261129 u3: the tab row height pads the caption height");
        TEST_CHECK(hc::HubChromeRadius(0.0f, 96) == 0 &&
                       hc::HubChromeRadius(5.0f, 96) == 5,
                   "261129 u3: radii pass through (Monolith stays square)");
        TEST_CHECK(ui::ScaleDipsToPixels(0, 144) == 0,
                   "261129 u3 T2 #8: ScaleDipsToPixels(0,144) == 0");
    }

    // ---- #8c. the wiring pins (install/remove mirror, DWM corner, HC) ------
    {
        std::string hub_cpp;
        TEST_CHECK(ReadRepoSrc(L"src\\ui\\settings_hub_window.cpp", hub_cpp),
                   "261129 u3: settings_hub_window.cpp resolves for the pins");
        // 270101 W1R Wave E2-H: the chrome/restyle/brush pins below target
        // the paint module that moved to settings_hub_paint.cpp; append it to
        // the hub reader so they keep their pre-split proof strength.
        std::string hub_paint_src;
        TEST_CHECK(ReadRepoSrc(L"src\\ui\\settings_hub_paint.cpp", hub_paint_src),
                   "270101 E2-H: settings_hub_paint.cpp resolves for the pins");
        hub_cpp += hub_paint_src;
        if (!hub_cpp.empty()) {
            const std::string init = RegionBetween(
                hub_cpp, "case WM_INITDIALOG:", "case WM_NOTIFY:");
            TEST_CHECK(!init.empty() &&
                           init.find("InstallHubChrome(dlg);") !=
                               std::string::npos &&
                           init.find("ApplyHubChrome(dlg);") !=
                               std::string::npos &&
                           init.find("InstallHubChrome(dlg);") >
                               init.find("ApplyHubChrome(dlg);"),
                       "261129 u3 T2 #8: WM_INITDIALOG installs the chrome "
                       "subclass stack right after ApplyHubChrome");
            const std::string destroy =
                RegionBetween(hub_cpp, "case WM_DESTROY:", "\n    }\n");
            TEST_CHECK(!destroy.empty() &&
                           destroy.find("RemoveHubChrome(dlg);") !=
                               std::string::npos &&
                           destroy.find("RemoveHubChrome(dlg);") <
                               destroy.find("HubDarkBrushes().Reset()"),
                       "261129 u3 T2 #8: WM_DESTROY removes the chrome "
                       "subclasses BEFORE the brush holders reset");
            TEST_CHECK(destroy.find("HubChromeResources().Reset()") !=
                           std::string::npos,
                       "261129 u3 T2 #8: WM_DESTROY resets the chrome GDI "
                       "holder (the leak gate's release path)");
            // The DEFINITION site (the forward declaration above
            // PreviewHubTheme matches the same prefix - start past it).
            const size_t apply_pos =
                hub_cpp.find("void ApplyHubChrome(HWND dlg) {");
            const std::string apply =
                apply_pos == std::string::npos
                    ? std::string()
                    : hub_cpp.substr(
                          apply_pos,
                          hub_cpp.find("\n}\n", apply_pos) - apply_pos);
            TEST_CHECK(!apply.empty() &&
                           apply.find("dwm_corner_preference") !=
                               std::string::npos &&
                           apply.find("ApplyWin11WindowChrome(dlg") !=
                               std::string::npos,
                       "261129 u3 T2 #8: ApplyHubChrome passes the per-theme "
                       "dwm_corner_preference to the Win11 chrome");
            // 261129_0200 (Proposal B unit 5, spec §5.1-3): the High Contrast
            // gate must actually EXIST on the DWM/uxtheme layer. The
            // subclasses delegate their pixels, but the window attributes and
            // the DarkMode_Explorer tree are state no paint can undo - so
            // ApplyHubChrome has to bail out before touching them. The gate
            // must sit BEFORE the SetColors / ApplyDialogDarkChrome calls.
            const size_t hc_in_apply = apply.find(
                "ui::chrome::ShouldUseSystemHighContrastColors()");
            const size_t first_chrome_call = apply.find(
                "HubDarkBrushes().SetColors(");
            TEST_CHECK(hc_in_apply != std::string::npos &&
                           first_chrome_call != std::string::npos &&
                           hc_in_apply < first_chrome_call &&
                           apply.find("return;") != std::string::npos,
                       "261129 u5 T4: ApplyHubChrome returns EARLY on a High "
                       "Contrast desktop (no themed DWM attrs / explorer tree)");
            // The brush layer is the un-subclassed remainder (labels, edits,
            // page hosts); it must defer to the system colors under HC as well,
            // or the labels stay themed while the controls go native.
            TEST_CHECK(hub_cpp.find("if (ui::chrome::ShouldUseSystemHighContrast"
                                    "Colors()) {\n            return FALSE;\n"
                                    "        }") != std::string::npos,
                       "261129 u5 T4: the hub CTLCOLOR path answers FALSE under "
                       "High Contrast (system colors for labels/edits)");
            // The re-entrancy guard. SetWindowTheme delivers WM_THEMECHANGED
            // synchronously back to the window, and ApplyHubChrome calls it via
            // ApplyDarkExplorerThemeTree - so WM_THEMECHANGED ->
            // RestyleHub -> ApplyHubChrome -> SetWindowTheme -> WM_THEMECHANGED
            // is a live recursion that overflows the stack (measured: the suite
            // died with 0xC00000FD at the first real hub before the guard).
            TEST_CHECK(hub_cpp.find("bool g_restyling_hub = false;") !=
                               std::string::npos &&
                           hub_cpp.find("if (g_restyling_hub) {\n        return;") !=
                               std::string::npos,
                       "261129 u5 T4: RestyleHub is re-entrancy guarded against "
                       "the WM_THEMECHANGED its own SetWindowTheme raises");
            TEST_CHECK(hub_cpp.find("HubRestyleGuard guard(g_restyling_hub);") !=
                           std::string::npos,
                       "261129 u5 T4: the re-entrancy guard restores its flag "
                       "through RAII (no early return can strand it)");
            // 261129_0200 fix-r2 (review R2-3): the HC branch must ALSO reset
            // the Win11 caption/border COLOURS. They are DWM window state that
            // a repaint and SetWindowTheme(L"") both leave in place, so the
            // round-1 revert (attr 20 + the tree) kept the theme's dark
            // caption/border under the user's palette. The reset has to sit in
            // the same early-return block, before the themed path.
            {
                const size_t hc_branch = apply.find(
                    "ui::chrome::ShouldUseSystemHighContrastColors()");
                const size_t reset_pos =
                    apply.find("ResetWin11WindowChromeColors(dlg)");
                const size_t tree_revert =
                    apply.find("RevertDarkExplorerThemeTree(dlg)");
                TEST_CHECK(hc_branch != std::string::npos &&
                               reset_pos != std::string::npos &&
                               tree_revert != std::string::npos &&
                               hc_branch < reset_pos && reset_pos < tree_revert,
                           "261129 fix-r2 R2-3: ApplyHubChrome's High Contrast "
                           "branch resets the Win11 caption/border colours "
                           "(DWMWA_COLOR_DEFAULT) alongside the attr-20 and "
                           "explorer-tree reverts");
            }
            // The helper itself: both colour attributes reset, fail-soft, and
            // the OS-build gate that keeps Win10 untouched.
            {
                std::string chrome_src;
                TEST_CHECK(ReadRepoSrc(L"src\\ui\\window_chrome.hpp",
                                       chrome_src),
                           "261129 fix-r2 R2-3: window_chrome.hpp resolves "
                           "for the reset pins");
                if (!chrome_src.empty()) {
                    const size_t fn = chrome_src.find(
                        "inline bool ResetWin11WindowChromeColors(HWND hwnd)");
                    const std::string body =
                        fn == std::string::npos
                            ? std::string()
                            : chrome_src.substr(
                                  fn, chrome_src.find("\n}\n", fn) - fn);
                    TEST_CHECK(!body.empty() &&
                                   body.find("kAttrCaptionColor") !=
                                       std::string::npos &&
                                   body.find("kAttrBorderColor") !=
                                       std::string::npos &&
                                   body.find("kDwmColorDefault") !=
                                       std::string::npos,
                               "261129 fix-r2 R2-3: the reset helper writes "
                               "DWMWA_COLOR_DEFAULT to BOTH attr 35 (caption) "
                               "and attr 34 (border)");
                    TEST_CHECK(!body.empty() &&
                                   body.find(
                                       "SupportsWin11WindowChrome(Query"
                                       "WindowsBuildNumber())") !=
                                       std::string::npos,
                               "261129 fix-r2 R2-3: the reset is gated on the "
                               "Win11 build (Win10 keeps its default colours "
                               "and never sees an E_INVALIDARG call)");
                    TEST_CHECK(chrome_src.find("kDwmColorDefault = 0xFFFFFFFFu") !=
                                   std::string::npos,
                               "261129 fix-r2 R2-3: kDwmColorDefault is the "
                               "documented 0xFFFFFFFF system-default value");
                }
                TEST_CHECK(!chrome::ResetWin11WindowChromeColors(nullptr),
                           "261129 fix-r2 R2-3: the reset is a no-op on a null "
                           "window (fail-soft)");
            }
        }
        std::string hdr;
        TEST_CHECK(ReadRepoSrc(L"src\\ui\\settings_hub_chrome.hpp", hdr),
                   "261129 u3: settings_hub_chrome.hpp resolves for the pins");
        if (!hdr.empty()) {
            size_t n = 0;
            for (size_t pos = hdr.find("ShouldUseSystemHighContrastColors");
                 pos != std::string::npos;
                 pos = hdr.find("ShouldUseSystemHighContrastColors",
                                pos + 1)) {
                ++n;
            }
            TEST_CHECK(n >= 5,
                       "261129 u3 T2 #8: every chrome proc delegates to the "
                       "High Contrast gate first (spec §5.1-3)");
            TEST_CHECK(hdr.find("SetWindowSubclass") != std::string::npos &&
                           hdr.find("RemoveWindowSubclass") !=
                               std::string::npos,
                       "261129 u3 T2 #8: the stack installs AND removes "
                       "subclasses (parity lives in one header)");
            // 261129_0200 fix-r1 (review C1): WM_PAINT must route through the
            // SAME paint body as WM_PRINTCLIENT/WM_PRINT in EVERY proc - the
            // pre-fix stack only served the capture route and a shown window
            // rendered native classic chrome. The behavioral half (a real
            // RDW_UPDATENOW paint on a real control) lives in #8e below.
            size_t paint_procs = 0;
            for (size_t pos = hdr.find(
                     "msg == WM_ERASEBKGND || msg == WM_PAINT");
                 pos != std::string::npos;
                 pos = hdr.find("msg == WM_ERASEBKGND || msg == WM_PAINT",
                                pos + 1)) {
                ++paint_procs;
            }
            TEST_CHECK(paint_procs == 4,
                       "261129 fix-r1 C1: all four chrome procs dispatch "
                       "WM_PAINT through the shared paint body");
            TEST_CHECK(hdr.find("if (msg == WM_PAINT)") != std::string::npos &&
                           hdr.find("BeginPaint") != std::string::npos,
                       "261129 fix-r1 C1: the dispatch arm paints WM_PAINT "
                       "with BeginPaint/EndPaint around the shared body");
            // 261129_0200 fix-r1 (review C4): every RemoveWindowSubclass call
            // must pass the INSTALL id (0) - the ref-data distinction lives
            // in dwRefData only (the pre-fix removes passed the ref as the
            // id and silently failed for the danger push / radios / combo
            // child). The behavioral count lives in #8e below.
            TEST_CHECK(hdr.find("RemoveWindowSubclass(ctl, ChromePushButton"
                                "Subclass, ref)") == std::string::npos &&
                           hdr.find("RemoveWindowSubclass(ctl, "
                                    "ChromeToggleSubclass, 1)") ==
                               std::string::npos &&
                           hdr.find("RemoveWindowSubclass(child, "
                                    "ChromeComboSubclass, 2)") ==
                               std::string::npos,
                       "261129 fix-r1 C4: no removal passes the ref value as "
                       "the subclass id anymore");
            TEST_CHECK(hdr.find("OWNER" "DRAW") == std::string::npos,
                       "261129 u3: the chrome header carries no OWNER" "DRAW "
                       "string (comments included, C16)");
            // 261129_0200 fix-r2 (review R2-10): the removal mirror's danger
            // id is GONE, not (void)-discarded. The round-1 patch kept the
            // parameter and silenced it, so the signature still advertised a
            // distinction the removals cannot make.
            TEST_CHECK(hdr.find("RemoveHubChromeControl(HWND ctl)") !=
                               std::string::npos &&
                           hdr.find("RemoveHubChromeControl(HWND ctl, "
                                    "WORD danger_push_id)") ==
                               std::string::npos &&
                           hdr.find("(void)danger_push_id") ==
                               std::string::npos,
                       "261129 fix-r2 R2-10: RemoveHubChromeControl takes no "
                       "danger id and keeps no silenced parameter (the id-0 "
                       "rule is the only thing the mirror can express)");
        }
    }

    // ---- #8e. behavioral subclass install/remove parity (review C4) --------
    //
    // Source pins cannot prove (proc, uIdSubclass) actually matches at
    // runtime, so this drives the REAL install/remove pair over synthetic
    // controls of every shape the pre-fix code mishandled: the danger-variant
    // push (install ref=1), the radio toggle (install ref=1) and the closed
    // combo + its display child (install ref=0/2). Every removal must return
    // TRUE (install id 0 == removal id 0) and a second removal must fail.
    {
        HWND parent = ::CreateWindowExW(0, L"STATIC", L"", 0, 0, 0, 0, 0,
                                        HWND_MESSAGE, nullptr, nullptr,
                                        nullptr);
        TEST_CHECK(parent != nullptr,
                   "261129 fix-r1 C4: the synthetic chrome parent creates");
        if (parent != nullptr) {
            const WORD kDangerId = 40001;
            HWND push = ::CreateWindowExW(
                0, L"BUTTON", L"push", WS_CHILD | BS_PUSHBUTTON, 10, 10, 80,
                23, parent, reinterpret_cast<HMENU>(INT_PTR(kDangerId)),
                nullptr, nullptr);
            HWND radio = ::CreateWindowExW(
                0, L"BUTTON", L"radio", WS_CHILD | BS_AUTORADIOBUTTON, 10, 40,
                80, 23, parent, reinterpret_cast<HMENU>(INT_PTR(40002)),
                nullptr, nullptr);
            HWND combo = ::CreateWindowExW(
                0, L"COMBOBOX", L"", WS_CHILD | CBS_DROPDOWNLIST, 10, 70, 120,
                60, parent, reinterpret_cast<HMENU>(INT_PTR(40003)), nullptr,
                nullptr);
            TEST_CHECK(push != nullptr && radio != nullptr && combo != nullptr,
                       "261129 fix-r1 C4: the synthetic chrome controls "
                       "create (push / radio / closed combo)");
            int installed = 0, removed = 0;
            installed += hc::InstallHubChromeControl(push, kDangerId) ? 1 : 0;
            installed += hc::InstallHubChromeControl(radio, kDangerId) ? 1 : 0;
            installed += hc::InstallHubChromeControl(combo, kDangerId) ? 1 : 0;
            // 261129_0200 fix-r2 (review R2-10): the removal mirror takes no
            // danger id - the parameter R2-10 flagged as dead is gone, so the
            // signature cannot express a per-shape id at all.
            removed += hc::RemoveHubChromeControl(push) ? 1 : 0;
            removed += hc::RemoveHubChromeControl(radio) ? 1 : 0;
            removed += hc::RemoveHubChromeControl(combo) ? 1 : 0;
            std::cout << "[NOTE] 261129 fix-r1 C4 synthetic chrome "
                         "installed="
                      << installed << " removed=" << removed << std::endl;
            TEST_CHECK(installed == 3 && removed == 3,
                       "261129 fix-r1 C4: install count EQUALS remove count "
                       "BEHAVIORALLY over the danger push / radio / combo "
                       "shapes (removals pass the install id 0)");
            // The combo's display child rode its own ref (2); after the
            // mirror it must be gone too (a fresh id-0 removal fails).
            if (combo != nullptr) {
                if (HWND child = ::GetWindow(combo, GW_CHILD)) {
                    TEST_CHECK(
                        ::RemoveWindowSubclass(child, hc::ChromeComboSubclass,
                                               0) == FALSE,
                        "261129 fix-r1 C4: the combo display child subclass "
                        "came off with the mirror (id 0 matched)");
                }
            }
            if (push != nullptr) {
                TEST_CHECK(hc::RemoveHubChromeControl(push) == FALSE,
                           "261129 fix-r1 C4: a second removal fails (the "
                           "id-0 entry is really gone, no double-remove "
                           "phantom success)");
            }
            ::DestroyWindow(parent);
        }
    }

    // ---- #8g. the WM_PRINTCLIENT arm paints the combo body (review R2-2) -----
    //
    // The dispatch helper claims ONE paint body per control across
    // WM_PAINT / WM_PRINTCLIENT / WM_PRINT, but the WM_PRINTCLIENT ternary had
    // no role-5 branch: a combo fell through to the TOGGLE body and painted an
    // unchecked checkbox glyph + caption. Source pins cannot see that (both
    // arms call plausible paint functions), so capture a REAL closed combo
    // through BOTH messages and require the same dominant face.
    {
        HWND parent = ::CreateWindowExW(0, L"STATIC", L"", 0, 0, 0, 8, 8,
                                        HWND_MESSAGE, nullptr, nullptr,
                                        nullptr);
        HWND combo = nullptr;
        if (parent != nullptr) {
            combo = ::CreateWindowExW(
                0, L"COMBOBOX", L"", WS_CHILD | WS_VISIBLE | CBS_DROPDOWNLIST,
                0, 0, 160, 80, parent,
                reinterpret_cast<HMENU>(INT_PTR(40101)), nullptr, nullptr);
        }
        TEST_CHECK(combo != nullptr,
                   "261129 fix-r2 R2-2: the synthetic closed combo creates");
        if (combo != nullptr) {
            // The two items the production combos carry, so the item list is
            // the real shape (a caption is drawn, not an empty face).
            ::SendMessageW(combo, CB_ADDSTRING, 0,
                           reinterpret_cast<LPARAM>(
                               emebalachat::I18n::Get(
                                   emebalachat::StringId::LoadModeOnUse)
                                   .c_str()));
            ::SendMessageW(combo, CB_SETCURSEL, 0, 0);
            TEST_CHECK(hc::InstallHubChromeControl(combo, 0),
                       "261129 fix-r2 R2-2: the chrome stack installs on the "
                       "synthetic combo");
            const HcsDib via_print = HcsCaptureControlWith(combo, WM_PRINT);
            const HcsDib via_printclient =
                HcsCaptureControlWith(combo, WM_PRINTCLIENT);
            const ::ui::ThemeTokens& t = ::ui::GetActiveTheme();
            TEST_CHECK(via_print.ok && via_print.dominant == t.surface_elevated,
                       "261129 fix-r2 R2-2: the WM_PRINT arm paints the combo "
                       "body (surface_elevated face)");
            TEST_CHECK(via_printclient.ok &&
                           via_printclient.dominant == t.surface_elevated,
                       "261129 fix-r2 R2-2: the WM_PRINTCLIENT arm paints the "
                       "SAME combo body (surface_elevated face, not the toggle "
                       "body's surface_canvas checkbox)");
            // Discriminating: the pre-fix arm sent role 5 to the toggle body,
            // whose face is surface_canvas (261229) and whose glyph is a
            // checkbox - the dominant colors therefore differed. Pin that
            // they do not.
            TEST_CHECK(via_printclient.ok &&
                           via_printclient.dominant == via_print.dominant,
                       "261129 fix-r2 R2-2: WM_PRINT and WM_PRINTCLIENT agree "
                       "on the combo's dominant pixel (one body, as the header "
                       "contract claims)");
            // The toggle body would leave a surface_canvas dominant (261229
            // One Surface: the page face erase); assert the capture is NOT
            // that, so a regression to the old ternary fails even if the
            // active theme's two faces ever converge in value.
            TEST_CHECK(!(via_printclient.ok &&
                         via_printclient.dominant == t.surface_canvas),
                       "261129 fix-r2 R2-2 / 261229: the WM_PRINTCLIENT capture "
                       "is not the toggle body's page face (the pre-fix defect)");
            hc::RemoveHubChromeControl(combo);
        }
        if (parent != nullptr) ::DestroyWindow(parent);
    }

    // ---- #8h. the CB_GETLBTEXTLEN guard (review R2-9) ----------------------
    //
    // PaintHubChromeCombo fills a fixed wchar_t[256] only when the item length
    // answers 0 < len < 256 (review C11). Every real hub combo carries short
    // localized captions, so the guard had no query that could reach it. This
    // drives a REAL combo holding a 300+ character item: the guarded capture
    // must paint the face and leave the caption EMPTY (fail-soft), never
    // truncate into the buffer or overrun it.
    {
        HWND parent = ::CreateWindowExW(0, L"STATIC", L"", 0, 0, 0, 8, 8,
                                        HWND_MESSAGE, nullptr, nullptr,
                                        nullptr);
        HWND combo = nullptr;
        if (parent != nullptr) {
            combo = ::CreateWindowExW(
                0, L"COMBOBOX", L"", WS_CHILD | WS_VISIBLE | CBS_DROPDOWNLIST,
                0, 0, 200, 80, parent,
                reinterpret_cast<HMENU>(INT_PTR(40102)), nullptr, nullptr);
        }
        TEST_CHECK(combo != nullptr,
                   "261129 fix-r2 R2-9: the over-long-item combo creates");
        if (combo != nullptr) {
            std::wstring long_item(320, L'W');
            ::SendMessageW(combo, CB_ADDSTRING, 0,
                           reinterpret_cast<LPARAM>(long_item.c_str()));
            ::SendMessageW(combo, CB_SETCURSEL, 0, 0);
            // The guard's own precondition through the real control.
            const LRESULT len = ::SendMessageW(combo, CB_GETLBTEXTLEN, 0, 0);
            TEST_CHECK(len >= 256,
                       "261129 fix-r2 R2-9: the synthetic item really answers "
                       "a length at or above the fixed 256-wchar buffer");
            TEST_CHECK(hc::InstallHubChromeControl(combo, 0),
                       "261129 fix-r2 R2-9: the chrome stack installs on the "
                       "over-long-item combo");
            const HcsDib cap = HcsCaptureControl(combo);
            const ::ui::ThemeTokens& t = ::ui::GetActiveTheme();
            TEST_CHECK(cap.ok && cap.dominant == t.surface_elevated,
                       "261129 fix-r2 R2-9: the guarded body still paints the "
                       "combo face with an over-long item selected");
            // The ink is drawn from the item ONLY when the guard admits it; an
            // over-long item leaves text[0] == L'\0', so the body draws the
            // face plus chevron and NO text ink at all. `light_pct` counts
            // pixels brighter than 3x the dominant: with no caption, only the
            // chevron (text_dim) and the 1px border remain.
            const DWORD text_primary_px = HcsCountColor(cap, t.text_primary);
            TEST_CHECK(text_primary_px == 0,
                       "261129 fix-r2 R2-9: the over-long item draws NO caption "
                       "ink (the guard leaves the buffer empty instead of "
                       "truncating a 320-char string into it)");
            // Non-vacuity: the same capture route DOES render text_primary
            // pixels for a legal item, so the zero above is the guard, not a
            // dead sample.
            ::SendMessageW(combo, CB_RESETCONTENT, 0, 0);
            ::SendMessageW(
                combo, CB_ADDSTRING, 0,
                reinterpret_cast<LPARAM>(
                    emebalachat::I18n::Get(emebalachat::StringId::LoadModeOnUse)
                        .c_str()));
            ::SendMessageW(combo, CB_SETCURSEL, 0, 0);
            ::RedrawWindow(combo, nullptr, nullptr,
                           RDW_INVALIDATE | RDW_ERASE | RDW_UPDATENOW);
            const HcsDib short_cap = HcsCaptureControl(combo);
            TEST_CHECK(HcsCountColor(short_cap, t.text_primary) > 0,
                       "261129 fix-r2 R2-9: a legal-length item DOES draw its "
                       "caption ink on the same capture route (the zero above "
                       "is the guard, not an empty sample)");
            hc::RemoveHubChromeControl(combo);
        }
        if (parent != nullptr) ::DestroyWindow(parent);
    }

    // ---- #8f. the High Contrast seam binds to its real definition (C7) -----
    //
    // The chrome header declares the gate in the SAME namespace the chrome
    // helper header defines it (emebalachat::ui::chrome). Taking the
    // function's address proves this TU binds that declaration to a real
    // definition; the pre-fix declaration nested in hubchrome::chrome was an
    // unrelated, never-defined symbol.
    TEST_CHECK(&emebalachat::ui::chrome::ShouldUseSystemHighContrastColors !=
                   nullptr,
               "261129 fix-r1 C7: the chrome header's HC seam declaration "
               "resolves to the ui::chrome definition (self-contained header)");

    // ---- #8d. the High Contrast gate itself --------------------------------
    TEST_CHECK(!chrome::HighContrastActiveFromFlags(0) &&
                   chrome::HighContrastActiveFromFlags(0x1),
               "261129 u3 T2 #8: HighContrastActiveFromFlags reads the ON bit");
    {
        HIGHCONTRASTW hcw{};
        hcw.cbSize = sizeof(hcw);
        const BOOL ok = ::SystemParametersInfoW(SPI_GETHIGHCONTRAST,
                                                sizeof(hcw), &hcw, 0);
        TEST_CHECK(ok != FALSE, "261129 u3: SPI_GETHIGHCONTRAST queries");
        if (ok != FALSE) {
            TEST_CHECK(chrome::ShouldUseSystemHighContrastColors() ==
                           chrome::HighContrastActiveFromFlags(hcw.dwFlags),
                       "261129 u3 T2 #8: the gate matches the live system "
                       "query");
        }
        // The 4-arg corner call stays fail-soft on null (and on Win10).
        TEST_CHECK(!chrome::ApplyWin11WindowChrome(nullptr, 0, 0, 1),
                   "261129 u3 T2 #8: the corner-preference overload is a "
                   "no-op on null");
    }

    // ---- the real hidden hub: seam + R2-06 witness -------------------------
    const emebalachat::HubActions saved_actions = emebalachat::GetHubActions();
    struct HcsSeamGuard {
        const emebalachat::HubActions& saved;
        ~HcsSeamGuard() { emebalachat::SetHubActions(saved); }
    } seam_guard{saved_actions};
    emebalachat::SetHubActions(HcsNoOpSeam());
    TEST_CHECK(static_cast<bool>(emebalachat::GetHubActions().save_config),
               "261129 u3 R2-06: the seam carries a save_config witness");

    const ::ui::ThemeId saved_theme = ::ui::GetActiveThemeId();
    const DWORD gdi_before = ::GetGuiResources(::GetCurrentProcess(),
                                               GR_GDIOBJECTS);

    HWND dlg = HcsCreateHub();
    TEST_CHECK(dlg != nullptr && ::IsWindow(dlg),
               "261129 u3: the real hidden hub is created (never shown)");
    if (dlg != nullptr) {
        static const WORD kThemeRadios[3] = {sh::kIdThemeFluent,
                                             sh::kIdThemeEditorial,
                                             sh::kIdThemeMonolith};
        DWORD ok_dominant[3] = {0, 0, 0};
        DWORD tab_dominant[3] = {0, 0, 0};
        DWORD combo_dominant[3] = {0, 0, 0};

        for (int ti = 0; ti < 3; ++ti) {
            // The production preview path (BM_CLICK -> WM_COMMAND ->
            // PreviewHubTheme -> RestyleHub + RedrawWindow RDW_UPDATENOW;
            // the tray-chrome pin asserts the direct ApplyHubChrome call is
            // gone).
            ::SendMessageW(::GetDlgItem(dlg, kThemeRadios[ti]), BM_CLICK, 0, 0);
            const ::ui::ThemeTokens& t = ::ui::GetActiveTheme();

            // #7a: [확인] (the default push = the accent variant: accent_primary
            // face carrying the DARK accent_ink caption).
            const HcsDib ok_cap = HcsCaptureControl(::GetDlgItem(dlg, IDOK));
            TEST_CHECK(ok_cap.ok && ok_cap.w > 10 && ok_cap.h > 6,
                       "261129 u3 T2 #7: the IDOK capture materializes "
                       "(the subclass paints under WM_PRINT)");
            if (ok_cap.ok) {
                ok_dominant[ti] = ok_cap.dominant;
                std::cout << "[NOTE] 261129 u3 IDOK theme=" << ti
                          << " dominant=#" << std::hex << ok_cap.dominant
                          << " dark=" << ok_cap.dark_pct
                          << " light=" << ok_cap.light_pct << std::dec
                          << std::endl;
                TEST_CHECK(ok_cap.dominant == t.accent_primary,
                           "261129 u3 T2 #7: the IDOK dominant fill is the "
                           "theme's accent_primary (the accent variant)");
                TEST_CHECK(ok_cap.dark_pct >= 1.0,
                           "261129 u3 T2 #7: the IDOK caption ink is the "
                           "dark accent_ink on the bright accent fill");
                TEST_CHECK(ok_cap.white == 0,
                           "261129 u3 T2 #7: zero #FFFFFF pixels on the "
                           "accent button");
            }

            // #7b: the tab strip - the pane band below the row is OUR card
            // fill (zero light TABP_PANE band, S4).
            HWND tab = ::GetDlgItem(dlg, sh::kIdTab);
            const HcsDib tab_cap = HcsCaptureControl(tab);
            TEST_CHECK(tab_cap.ok && tab_cap.h > 8,
                       "261129 u3 T2 #7: the tab-strip capture materializes");
            if (tab_cap.ok) {
                tab_dominant[ti] = tab_cap.dominant;
                TEST_CHECK(tab_cap.dominant == t.surface_card,
                           "261129 u3 T2 #7: the tab strip dominant is "
                           "surface_card (the light pane band is gone)");
                const int band_bad =
                    HcsBandNotColor(tab_cap, tab_cap.h - 3, tab_cap.h,
                                    t.surface_card);
                TEST_CHECK(band_bad == 0,
                           "261129 u3 T2 #7 (S4): the strip's bottom band is "
                           "pure surface_card (zero light band)");
                TEST_CHECK(tab_cap.white == 0,
                           "261129 u3 T2 #7 (S4): zero #FFFFFF pixels on the "
                           "tab strip");
            }

            // #7c: the closed combo - the theme elevated face, light ink.
            HcsSelectPage(dlg, 2); // 261226 t1-ia: Engines & Models
            const HcsDib combo_cap =
                HcsCaptureControl(::GetDlgItem(dlg, sh::kIdWarmupCombo));
            TEST_CHECK(combo_cap.ok && combo_cap.w > 10,
                       "261129 u3 T2 #7: the closed-combo capture "
                       "materializes");
            if (combo_cap.ok) {
                combo_dominant[ti] = combo_cap.dominant;
                TEST_CHECK(combo_cap.dominant == t.surface_elevated,
                           "261129 u3 T2 #7: the closed combo face is the "
                           "theme's surface_elevated (never the classic "
                           "white island)");
                TEST_CHECK(combo_cap.light_pct >= 1.0,
                           "261129 u3 T2 #7: the closed combo carries light "
                           "selection ink on the dark face");
            }
        }
        TEST_CHECK(ok_dominant[0] != ok_dominant[1] &&
                       ok_dominant[0] != ok_dominant[2] &&
                       ok_dominant[1] != ok_dominant[2],
                   "261129 u3 T2 #7: the IDOK pixels are PAIRWISE DISTINCT "
                   "across the three themes (3-theme differentiation)");

        // #7d: the danger variant + a checkbox (on their owning pages).
        ::SendMessageW(::GetDlgItem(dlg, sh::kIdThemeMonolith), BM_CLICK, 0, 0);
        const ::ui::ThemeTokens& mt = ::ui::GetActiveTheme();
        HcsSelectPage(dlg, 5); // 261226 t1-ia: Advanced
        const HcsDib danger_cap =
            HcsCaptureControl(::GetDlgItem(dlg, sh::kIdResetDefaults));
        TEST_CHECK(danger_cap.ok, "261129 u3 T2 #7: the danger capture "
                                  "materializes");
        if (danger_cap.ok) {
            TEST_CHECK(danger_cap.dominant == mt.danger_fill,
                       "261129 u3 T2 #7: kIdResetDefaults dominant is "
                       "danger_fill (the danger variant)");
            TEST_CHECK(danger_cap.white == 0,
                       "261129 u3 T2 #7: zero #FFFFFF pixels on the danger "
                       "button");
        }
        HcsSelectPage(dlg, 0);
        const HcsDib check_cap =
            HcsCaptureControl(::GetDlgItem(dlg, sh::kIdAutoSend));
        TEST_CHECK(check_cap.ok, "261129 u3 T2 #7: the checkbox capture "
                                 "materializes");
        if (check_cap.ok) {
            TEST_CHECK(check_cap.dominant == mt.surface_canvas,
                       "261129 u3 T2 #7 / 261229 One Surface: the checkbox face "
                       "is the page canvas face (surface_canvas, seamless)");
            TEST_CHECK(HcsCountColor(check_cap, mt.border_strong) >= 4,
                       "261129 u3 T2 #7: the checkbox glyph outline is the "
                       "border_strong color (>= 3:1 on the page canvas)");
            TEST_CHECK(check_cap.white == 0,
                       "261129 u3 T2 #7: zero #FFFFFF pixels on the "
                       "checkbox");
        }
        HcsSelectPage(dlg, 0);

        // ---- #7e. the LIVE WM_PAINT path (review C1/R2-5 witness) -------------
        //
        // 261129_0200 fix-r2 (review R2-5): the round-1 witness could not
        // fail. Every hub control is hidden, so HubChromeIsHidden short-
        // circuited the dispatch BEFORE the new arm, and DefSubclassProc's
        // native handler still ran BeginPaint/EndPaint - the update-region
        // check therefore passed with the arm deleted, and the follow-up
        // assertion was another WM_PRINT capture (the pre-fix evidence the fix
        // list rejected).
        //
        // This witness observes a SIDE EFFECT only the dispatch can produce:
        // it resets the function-static chrome GDI holder, delivers a real
        // WM_PAINT through the subclass proc, and requires the holder to be
        // re-Acquired (12 GDI objects). The native class proc never touches
        // that holder, so deleting the WM_PAINT arm makes this fail.
        //
        // The control is VISIBLE (own WS_VISIBLE bit) so HubChromeIsHidden does
        // not short-circuit; a hidden hub control could never reach the arm -
        // that was the round-1 vacuity. The message is delivered with
        // SendMessageW because a never-shown window gets no driver-delivered
        // paint (AGENTS.md §10: no window may be shown), and the arm is the
        // same code either way - it owns BeginPaint/EndPaint for the region.
        {
            HWND parent = ::CreateWindowExW(0, L"STATIC", L"", 0, 0, 0, 8, 8,
                                            HWND_MESSAGE, nullptr, nullptr,
                                            nullptr);
            HWND combo = nullptr;
            if (parent != nullptr) {
                combo = ::CreateWindowExW(
                    0, L"COMBOBOX", L"",
                    WS_CHILD | WS_VISIBLE | CBS_DROPDOWNLIST, 0, 0, 160, 60,
                    parent, reinterpret_cast<HMENU>(INT_PTR(40103)), nullptr,
                    nullptr);
            }
            TEST_CHECK(combo != nullptr,
                       "261129 fix-r2 R2-5: the live-paint witness control "
                       "creates");
            if (combo != nullptr) {
                ::SendMessageW(combo, CB_ADDSTRING, 0,
                               reinterpret_cast<LPARAM>(
                                   emebalachat::I18n::Get(
                                       emebalachat::StringId::LoadModeOnUse)
                                       .c_str()));
                ::SendMessageW(combo, CB_SETCURSEL, 0, 0);
                TEST_CHECK(hc::InstallHubChromeControl(combo, 0),
                           "261129 fix-r2 R2-5: the chrome stack installs on "
                           "the witness control");
                // Warm the holder (the capture gates need it anyway), then
                // reset it so the next Acquire is observable.
                const bool warmed = hc::HubChromeResources().Acquire(
                    hc::AcquireHubChromePalette());
                TEST_CHECK(warmed,
                           "261129 fix-r2 R2-5: the chrome resource set "
                           "acquires from the active theme (the witness needs "
                           "a real side effect to observe)");
                hc::HubChromeResources().Reset();
                // 261129_0200 p3 (review R3-3): track the ARM, not only the
                // process-wide GDI count (whose delta shrinks with the
                // resource set's object count) - the holder's own ok() must
                // flip false -> live across the paint.
                TEST_CHECK(!hc::HubChromeResources().ok(),
                           "261129 fix-r2 R2-5 / p3 R3-3: the chrome holder "
                           "is COLD after Reset (ok() false before the "
                           "paint)");
                const DWORD gdi_before_cycle =
                    ::GetGuiResources(::GetCurrentProcess(), GR_GDIOBJECTS);
                ::SendMessageW(combo, WM_PAINT, 0, 0);
                const DWORD gdi_after_cycle =
                    ::GetGuiResources(::GetCurrentProcess(), GR_GDIOBJECTS);
                std::cout << "[NOTE] 261129 fix-r2 R2-5 gdi before="
                          << gdi_before_cycle << " after=" << gdi_after_cycle
                          << " delta="
                          << (static_cast<long>(gdi_after_cycle) -
                              static_cast<long>(gdi_before_cycle))
                          << " warmed=" << (warmed ? 1 : 0) << std::endl;
                TEST_CHECK(warmed && gdi_after_cycle > gdi_before_cycle,
                           "261129 fix-r2 R2-5: a real WM_PAINT through the "
                           "subclass re-Acquired the chrome resource set (the "
                           "dispatch arm ran; a deleted arm leaves the count "
                           "flat)");
                TEST_CHECK(hc::HubChromeResources().ok(),
                           "261129 fix-r2 R2-5 / p3 R3-3: the WM_PAINT flipped "
                           "the holder ok() false -> live (the arm re-Acquired "
                           "the resource set; the GDI delta above is only a "
                           "side channel)");
                // The live path's own bookkeeping: the arm consumes the
                // invalidated region rather than stranding it.
                ::RedrawWindow(combo, nullptr, nullptr,
                               RDW_INVALIDATE | RDW_ERASE | RDW_UPDATENOW);
                RECT ur{};
                ::GetUpdateRect(combo, &ur, FALSE);
                TEST_CHECK(ur.right <= ur.left && ur.bottom <= ur.top,
                           "261129 fix-r2 R2-5: the WM_PAINT cycle consumed "
                           "the update region (no paint was stranded)");
                const HcsDib cap = HcsCaptureControl(combo);
                TEST_CHECK(cap.ok &&
                               cap.dominant == ::ui::GetActiveTheme().surface_elevated,
                           "261129 fix-r2 R2-5: after the live cycle the face "
                           "is the theme's surface_elevated");
                hc::RemoveHubChromeControl(combo);
            }
            if (parent != nullptr) ::DestroyWindow(parent);
        }

        // ---- #5: the 20-cycle GDI leak gate --------------------------------
        for (int cycle = 0; cycle < 20; ++cycle) {
            for (int ti = 0; ti < 3; ++ti) {
                ::SendMessageW(::GetDlgItem(dlg, kThemeRadios[ti]), BM_CLICK,
                               0, 0);
            }
            // A full-dialog print forces every chrome paint (children incl.).
            HDC screen = ::GetDC(nullptr);
            RECT rc{};
            ::GetClientRect(dlg, &rc);
            HDC mem = ::CreateCompatibleDC(screen);
            HBITMAP dib = ::CreateCompatibleBitmap(screen, rc.right, rc.bottom);
            HGDIOBJ old = ::SelectObject(mem, dib);
            ::SendMessageW(dlg, WM_PRINT, reinterpret_cast<WPARAM>(mem),
                           PRF_CLIENT | PRF_ERASEBKGND | PRF_CHILDREN);
            ::SelectObject(mem, old);
            ::DeleteObject(dib);
            ::DeleteDC(mem);
            ::ReleaseDC(nullptr, screen);
        }
        ::DestroyWindow(dlg);
        dlg = HcsCreateHub(); // one destroy/re-open ride along
        TEST_CHECK(dlg != nullptr && ::IsWindow(dlg),
                   "261129 u3 T2 #5: the hub re-opens after the cycles");
        if (dlg != nullptr) {
            ::SendMessageW(::GetDlgItem(dlg, sh::kIdThemeFluent), BM_CLICK, 0,
                           0);
            ::DestroyWindow(dlg);
            dlg = nullptr;
        }
    }
    const DWORD gdi_after =
        ::GetGuiResources(::GetCurrentProcess(), GR_GDIOBJECTS);
    std::cout << "[NOTE] 261129 u3 GDI objects before=" << gdi_before
              << " after=" << gdi_after << std::endl;
    TEST_CHECK(gdi_after <= gdi_before,
               "261129 u3 T2 #5: 20 theme cycles + a re-open leak ZERO GDI "
               "objects (GetGuiResources after <= before)");

    ::ui::SetActiveTheme(saved_theme);

    // ---- T3 (unit 4) S9: the NAMED-PRESET READ-ONLY LOCK, behaviorally ------
    //
    // Source pins cannot prove the lock actually engages, so this walks a REAL
    // hidden hub through the three transitions the user can make and reads the
    // EDITs' own ES_READONLY bit back (EM_GETOPTIONS is not reliable on every
    // build; the style bit is what the common control actually consults).
    //
    // The distinction this guards is the one the v3 review called out: before
    // the unit, picking "Accurate" left four editable fields whose EN_CHANGE
    // silently flipped the radio to Custom - so the dialog claimed a preset it
    // was no longer showing. Now a named preset locks, and Custom (or a manual
    // edit, which flips to Custom) releases.
    {
        const emebalachat::HubActions saved_preset_actions =
            emebalachat::GetHubActions();
        struct HcsPresetGuard {
            const emebalachat::HubActions& saved;
            ~HcsPresetGuard() { emebalachat::SetHubActions(saved); }
        } preset_guard{saved_preset_actions};

        // apply_extra must be wired or SyncSamplingGates disables the whole
        // block (and a WS_DISABLED EDIT answers ES_READONLY ambiguously).
        emebalachat::HubActions seam = HcsNoOpSeam();
        emebalachat::SetHubActions(seam);

        HWND preset_dlg = HcsCreateHub();
        TEST_CHECK(preset_dlg != nullptr && ::IsWindow(preset_dlg),
                   "261129 u4 T3: the real hidden hub is created for the "
                   "preset-lock walk (never shown)");
        if (preset_dlg != nullptr) {
            auto edit_read_only = [&](int id) {
                HWND edit = ::GetDlgItem(preset_dlg, id);
                if (edit == nullptr) return -1;
                const LONG_PTR style = ::GetWindowLongPtrW(edit, GWL_STYLE);
                return (style & ES_READONLY) != 0 ? 1 : 0;
            };
            auto all_quad_locked = [&](int want) {
                const int quad[] = {sh::kIdTemperature, sh::kIdTopP,
                                    sh::kIdTopK, sh::kIdRepPenalty};
                for (int id : quad) {
                    if (edit_read_only(id) != want) return false;
                }
                return true;
            };

            // 1) A named preset click -> all four READ-ONLY.
            ::SendMessageW(::GetDlgItem(preset_dlg, sh::kIdPresetAccurate), BM_CLICK,
                           0, 0);
            TEST_CHECK(all_quad_locked(1),
                       "261129 u4 T3/S9: selecting a named preset locks the "
                       "sampling quad (ES_READONLY on all four edits)");
            std::cout << "[NOTE] 261129 u4 T3 preset=accurate read_only="
                      << edit_read_only(sh::kIdTemperature) << std::endl;

            // 3) S9 spec COLORS (architect-report §156): a read-only EDIT
            // answers WM_CTLCOLOREDIT with the static look (page canvas face +
            // text_dim since 261229 One Surface); an editable one keeps the
            // elevated-field + text_primary answer. Asks the REAL dialog proc
            // with a memory DC and reads the DC colors back (behavioral, no
            // source pins).
            {
                HDC probe_dc = ::CreateCompatibleDC(nullptr);
                TEST_CHECK(probe_dc != nullptr,
                           "261129 u4 T3/S9: the ctlcolor probe DC exists");
                if (probe_dc != nullptr) {
                    const ui::ThemeTokens& tk = ui::GetActiveTheme();
                    const auto rgb = [](UINT32 v) {
                        return static_cast<COLORREF>(((v & 0xFFu) << 16) |
                                                     (v & 0xFF00u) |
                                                     ((v >> 16) & 0xFFu));
                    };
                    auto ask = [&](int id, COLORREF& fg, COLORREF& bg) -> bool {
                        HWND edit = ::GetDlgItem(preset_dlg, id);
                        if (edit == nullptr) return false;
                        const INT_PTR r = ::SendMessageW(
                            preset_dlg, WM_CTLCOLOREDIT,
                            reinterpret_cast<WPARAM>(probe_dc),
                            reinterpret_cast<LPARAM>(edit));
                        if (r == 0) return false;  // FALSE: spec answer absent
                        fg = ::GetTextColor(probe_dc);
                        bg = ::GetBkColor(probe_dc);
                        return true;
                    };
                    COLORREF fg = 0, bg = 0;
                    TEST_CHECK(ask(sh::kIdTemperature, fg, bg) &&
                                   fg == rgb(tk.text_dim) &&
                                   bg == rgb(tk.surface_canvas),
                               "261129 u4 T3/S9 / 261229 One Surface: a "
                               "read-only EDIT answers WM_CTLCOLOREDIT with "
                               "the page canvas face + text_dim (the spec's "
                               "static look)");
                    std::cout << "[NOTE] 261129 u4 T3 ro_colors fg=#"
                              << std::hex << fg << " bg=#" << bg << std::dec
                              << std::endl;
                    TEST_CHECK(ask(sh::kIdHotkeyToggle, fg, bg) &&
                                   fg == rgb(tk.text_primary) &&
                                   bg == rgb(tk.surface_elevated),
                               "261129 u4 T3/S9: an editable EDIT keeps the "
                               "elevated-field + primary-text answer");
                    ::DeleteDC(probe_dc);
                }
            }

            // 2) Every named preset locks; Custom releases.
            static const int kNamed[2] = {sh::kIdPresetNatural,
                                          sh::kIdPresetBalanced};
            for (int id : kNamed) {
                ::SendMessageW(::GetDlgItem(preset_dlg, id), BM_CLICK, 0, 0);
                TEST_CHECK(all_quad_locked(1),
                           "261129 u4 T3/S9: every named preset locks the quad");
            }
            ::SendMessageW(::GetDlgItem(preset_dlg, sh::kIdPresetCustom), BM_CLICK, 0,
                           0);
            std::cout << "[NOTE] 261129 u4 T3 preset=custom checked="
                      << (::IsDlgButtonChecked(preset_dlg, sh::kIdPresetCustom) ==
                                  BST_CHECKED
                              ? 1
                              : 0)
                      << " ro=" << edit_read_only(sh::kIdTemperature)
                      << edit_read_only(sh::kIdTopP)
                      << edit_read_only(sh::kIdTopK)
                      << edit_read_only(sh::kIdRepPenalty) << std::endl;
            TEST_CHECK(all_quad_locked(0),
                       "261129 u4 T3/S9: the Custom radio releases the lock "
                       "(hand editing is the explicit custom slot)");
            ::SendMessageW(::GetDlgItem(preset_dlg, sh::kIdPresetBalanced), BM_CLICK,
                           0, 0);
            TEST_CHECK(all_quad_locked(1),
                       "261129 u4 T3/S9: re-selecting a named preset re-locks");

            // 3) A manual edit must still reach us (a read-only EDIT keeps
            //    routing EN_CHANGE) and must release the lock by flipping the
            //    radio to Custom - the user is never trapped in a stale preset.
            //
            //    WM_SETTEXT on an EDIT already raises EN_CHANGE to its parent,
            //    so that ONE call is the whole user action. Posting a second
            //    EN_CHANGE by hand would deliver the notification twice and
            //    measure a re-entrant state instead of the real one.
            HWND temp = ::GetDlgItem(preset_dlg, sh::kIdTemperature);
            ::SendMessageW(temp, WM_SETTEXT, 0,
                           reinterpret_cast<LPARAM>(L"0.55"));
            const bool custom_lit =
                ::IsDlgButtonChecked(preset_dlg, sh::kIdPresetCustom) == BST_CHECKED;
            TEST_CHECK(custom_lit && all_quad_locked(0),
                       "261129 u4 T3/S9: a manual quad edit flips the radio to "
                       "Custom and releases the lock");

            ::DestroyWindow(preset_dlg);
            preset_dlg = nullptr;
        }
        emebalachat::SetHubActions(saved_preset_actions);
    }

    // ---- #9. 261229 One Surface: every label answers the canvas brush ------
    //
    // The CEO's "글씨 뒤에만 밑줄" was a per-label fill: WM_CTLCOLORSTATIC
    // answered a tone of its own (surface_card / banner fills), so every STATIC
    // painted a caption-sized rectangle. The One Surface contract: the dialog
    // face, the page hosts and EVERY label background read the one
    // surface_canvas brush; the Advanced danger zone (its scope sentence) is
    // the only filled exception. This walks the REAL hidden hub across all
    // three themes and asks the REAL proc (root subclass + dialog proc) for
    // every STATIC page control: the answered brush must be the page canvas
    // color (the scope sentence: the 55%-over-canvas danger blend), the shared
    // label answer (lp = 0) must be the canvas brush, and the nine section
    // headers must carry text_primary ink.
    {
        const emebalachat::HubActions saved_one_surface =
            emebalachat::GetHubActions();
        struct HcsOneSurfaceGuard {
            const emebalachat::HubActions& saved;
            ~HcsOneSurfaceGuard() { emebalachat::SetHubActions(saved); }
        } one_surface_guard{saved_one_surface};
        emebalachat::SetHubActions(HcsNoOpSeam());

        const ::ui::ThemeId saved_one_surface_theme = ::ui::GetActiveThemeId();
        HWND surface_dlg = HcsCreateHub();
        TEST_CHECK(surface_dlg != nullptr && ::IsWindow(surface_dlg),
                   "261229 One Surface: the real hidden hub is created for the "
                   "label-brush walk (never shown)");
        if (surface_dlg != nullptr) {
            static const WORD kRadios[3] = {sh::kIdThemeFluent,
                                            sh::kIdThemeEditorial,
                                            sh::kIdThemeMonolith};
            static const WORD kHeaders[9] = {
                sh::kIdUiThemeLabel,    sh::kIdHotkeyHeader,
                sh::kIdWarmupLabel,     sh::kIdActiveEngineLabel,
                sh::kIdUserLangHeader,  sh::kIdSamplingSection,
                sh::kIdExplainSection,  sh::kIdAccountSection,
                sh::kIdTelemetrySection};
            const auto rgb_of = [](UINT32 v) {
                return static_cast<COLORREF>(((v & 0xFFu) << 16) |
                                             (v & 0xFF00u) |
                                             ((v >> 16) & 0xFFu));
            };
            for (int ti = 0; ti < 3; ++ti) {
                ::SendMessageW(::GetDlgItem(surface_dlg, kRadios[ti]), BM_CLICK, 0, 0);
                const ::ui::ThemeTokens& t = ::ui::GetActiveTheme();
                HDC probe = ::CreateCompatibleDC(nullptr);
                TEST_CHECK(probe != nullptr,
                           "261229 One Surface: the ctlcolor probe DC exists");
                if (probe == nullptr) continue;
                const auto brush_color = [&](HBRUSH b, COLORREF& out) {
                    LOGBRUSH lb{};
                    if (b == nullptr || ::GetObjectW(b, sizeof(lb), &lb) == 0)
                        return false;
                    out = lb.lbColor;
                    return true;
                };
                // The shared label answer (lp = 0: the DarkDialogBrushes dlg
                // brush) must be the page canvas token.
                COLORREF shared_color = 0;
                const HBRUSH shared = reinterpret_cast<HBRUSH>(::SendMessageW(
                    surface_dlg, WM_CTLCOLORSTATIC, reinterpret_cast<WPARAM>(probe), 0));
                TEST_CHECK(brush_color(shared, shared_color) &&
                               shared_color == rgb_of(t.surface_canvas) &&
                               ::GetBkColor(probe) == rgb_of(t.surface_canvas),
                           "261229 One Surface: the shared STATIC answer is the "
                           "surface_canvas dialog brush in every theme");
                const COLORREF danger_zone = rgb_of(::ui::BlendOver(
                    hc::HubBannerFill(hc::AcquireHubChromePalette(),
                                      hc::HubBannerKind::kDanger),
                    0.55f, t.surface_canvas));
                int statics = 0, strips = 0, headers = 0, header_ink_bad = 0;
                std::string first_bad;
                std::vector<HWND> children;
                ::EnumChildWindows(
                    surface_dlg,
                    [](HWND hwnd, LPARAM lparam) -> BOOL {
                        auto* out = reinterpret_cast<std::vector<HWND>*>(lparam);
                        if (out != nullptr) out->push_back(hwnd);
                        return TRUE;
                    },
                    reinterpret_cast<LPARAM>(&children));
                for (HWND child : children) {
                    wchar_t cls[32] = {};
                    if (::GetClassNameW(child, cls, 31) <= 0) continue;
                    if (::lstrcmpiW(cls, L"Static") != 0) continue;
                    const WORD id = static_cast<WORD>(::GetDlgCtrlID(child));
                    // Page hosts are containers (id not a page control) - they
                    // answer the same canvas brush and are not labels.
                    if (sh::HubControlTab(id) < 0) continue;
                    ++statics;
                    ::SetTextColor(probe, 0);
                    ::SetBkColor(probe, 0);
                    const HBRUSH b = reinterpret_cast<HBRUSH>(::SendMessageW(
                        surface_dlg, WM_CTLCOLORSTATIC, reinterpret_cast<WPARAM>(probe),
                        reinterpret_cast<LPARAM>(child)));
                    COLORREF bc = 0;
                    const COLORREF want = (id == sh::kIdResetScopeLabel)
                                              ? danger_zone
                                              : rgb_of(t.surface_canvas);
                    if (!brush_color(b, bc) || bc != want) {
                        ++strips;
                        if (first_bad.empty()) {
                            first_bad = "theme=" + std::to_string(ti) +
                                        " id=" + std::to_string(id);
                        }
                    }
                    bool is_header = false;
                    for (WORD hid : kHeaders) {
                        if (hid == id) is_header = true;
                    }
                    if (is_header) {
                        ++headers;
                        if (::GetTextColor(probe) != rgb_of(t.text_primary))
                            ++header_ink_bad;
                    }
                }
                std::cout << "[NOTE] 261229 One Surface theme=" << ti
                          << " statics=" << statics << " strips=" << strips
                          << " headers=" << headers
                          << " bad_header_ink=" << header_ink_bad
                          << " first=" << first_bad << std::endl;
                TEST_CHECK(statics >= 30 && strips == 0,
                           "261229 One Surface: every STATIC label answers the "
                           "page canvas brush (only the danger-zone scope "
                           "sentence answers the danger fill) - zero per-label "
                           "fill strips in every theme");
                TEST_CHECK(headers == 9 && header_ink_bad == 0,
                           "261229 One Surface: the nine section headers carry "
                           "text_primary ink (promoted above the body labels)");
                ::DeleteDC(probe);
            }
            ::DestroyWindow(surface_dlg);
        }
        ::ui::SetActiveTheme(saved_one_surface_theme);
        emebalachat::SetHubActions(saved_one_surface);
    }

    // ---- #9b. 261229 One Surface source pins (no per-label fill survives) ---
    {
        std::string hub_cpp, hub_paint_src, chrome_hpp;
        const bool have =
            ReadRepoSrc(L"src\\ui\\settings_hub_window.cpp", hub_cpp) &&
            ReadRepoSrc(L"src\\ui\\settings_hub_chrome.hpp", chrome_hpp);
        TEST_CHECK(have,
                   "261229 One Surface source pins: sources are readable");
        // 270101 W1R Wave E2-H: the One Surface paint pins target the paint
        // module that moved to settings_hub_paint.cpp; append it to the hub
        // reader (same pre-split proof strength).
        TEST_CHECK(ReadRepoSrc(L"src\\ui\\settings_hub_paint.cpp", hub_paint_src),
                   "270101 E2-H: settings_hub_paint.cpp resolves for the pins");
        hub_cpp += hub_paint_src;
        if (have) {
            TEST_CHECK(hub_cpp.find(
                           "HubDarkBrushes().SetColors(HubGdiColor(t.surface_canvas),") !=
                           std::string::npos,
                       "261229 One Surface pin: the dialog/static face brush "
                       "is created from surface_canvas (the one label-face "
                       "authority)");
            const std::string mprint_client = RegionBetween(
                hub_cpp, "case WM_PRINTCLIENT: {", "case WM_PRINT: {");
            TEST_CHECK(!mprint_client.empty() &&
                           mprint_client.find("HubGdiColor(t.surface_canvas)") !=
                               std::string::npos &&
                           mprint_client.find("HubGdiColor(t.surface_card)") ==
                               std::string::npos,
                       "261229 One Surface pin: the WM_PRINTCLIENT face fill "
                       "is surface_canvas (capture parity)");
            const std::string custom = RegionBetween(
                hub_cpp, "HBRUSH HubCustomStaticBrush(HWND dlg, HWND ctl, HDC dc) {",
                "bool HubUnionControlRect(");
            TEST_CHECK(!custom.empty() &&
                           custom.find("elevated_") == std::string::npos &&
                           custom.find("kIdDeclaredSummary") == std::string::npos &&
                           custom.find("danger_zone_") != std::string::npos &&
                           custom.find("HubBannerInk(pal, banner_kind)") !=
                               std::string::npos &&
                           custom.find("HubChromeBannerBrush(") == std::string::npos &&
                           custom.find("warning_fill_") == std::string::npos &&
                           custom.find("danger_fill_") == std::string::npos,
                       "261229 One Surface pin: the custom STATIC answer "
                       "changes INK only (danger-zone fill, header ink, verdict "
                       "ink); no per-label fill brush survives");
            const std::string frame = RegionBetween(
                hub_cpp, "void HubPaintCardFrame(HDC dc, const RECT& rc, int tone,",
                "// Active Routing card:");
            TEST_CHECK(!frame.empty() &&
                           frame.find("HBRUSH fill = res.canvas_;") !=
                               std::string::npos &&
                           frame.find("res.danger_zone_") != std::string::npos &&
                           frame.find("elevated_") == std::string::npos,
                       "261229 One Surface pin: section cards are framed "
                       "containers on the page canvas (fill = res.canvas_; the "
                       "danger zone is the sole fill)");
            TEST_CHECK(hub_cpp.find("PaintHubCalloutFrames") == std::string::npos &&
                           hub_cpp.find("kHubCardElevated") == std::string::npos &&
                           hub_cpp.find("res.elevated_") == std::string::npos &&
                           hub_cpp.find("res.card_") == std::string::npos,
                       "261229 One Surface pin: the near-text-width callout "
                       "frame painter, the elevated card tone and every "
                       "per-card/card-fill brush reference are gone");
            TEST_CHECK(chrome_hpp.find(
                           "BlendOver(t.state_ready, 0.18f, p.surface_canvas)") !=
                               std::string::npos &&
                           chrome_hpp.find(
                               "BlendOver(p.accent_primary, 0.25f, p.surface_card)") ==
                               std::string::npos &&
                           chrome_hpp.find(
                               "BlendOver(p.accent_primary, 0.25f, p.surface_canvas)") !=
                               std::string::npos &&
                           chrome_hpp.find(
                               "::FillRect(dc, &rc, HubChromeResources().canvas());") !=
                               std::string::npos,
                       "261229 One Surface pin: the chrome header rebases its "
                       "blends on the canvas page face (erase face, pulse pens, "
                       "ready banner)");
        }
    }

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] 261129_0200 hub chrome theme safety passed."
                  << std::endl;
    } else {
        std::cout << "[FAIL] 261129_0200 hub chrome theme safety: "
                  << (g_failed_count - failures_before) << " check(s) failed."
                  << std::endl;
    }
}
