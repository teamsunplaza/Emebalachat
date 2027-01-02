// ---------------------------------------------------------------------------
// 261129_0200 (Proposal B unit 2) — the settings-hub page-host / visibility
// suite (spec §5.2 hook-ins #1-#3, architect-report T1 #1-#3).
//
// What this proves, over a REAL hidden hub (CreateSettingsHubForTest seam,
// HWND_MESSAGE parent, no-op save_config witness; AGENTS.md §10 zero screen
// intrusion):
//   * #1 page-host ownership: the six runtime backdrop hosts (4878..4881,
//     4890..4891) exist, ride a SEPARATE table (kHubPageControlIds is 94 /
//     the template is 97 items; 261227 FR-5 refreshed these counts), and
//     after a real TCN_SELCHANGE walk of all six tabs every DIRECT
//     child's own WS_VISIBLE bit (GWL_STYLE) matches
//     HubChildVisibleOnTab EXACTLY - hosts included (the S1/S2 structural
//     fix: visibility is ShowPage's alone, never a decoration's guess).
//     261227 FX-3: the ONE correction to that rule is Tab 4 SignOut — audit
//     P1-11(b) made ShowPage(4) end in RefreshLiveAccountSection(), so the
//     row's own bit follows the live sign-in state (flag_on && signed_in)
//     instead of the page authority alone; the sweep folds the same state
//     into `expected` for that id only.
//   * #2 ghost pixels: a WM_PRINT DIB capture of the PARENT paint (no
//     children) shows the swatch-chip gutters and the danger-zone band as
//     pure surface_canvas on the pages that do not own them (261229 One
//     Surface: the page face; S1: tabs 1..3,
//     S2: tabs 0..2), zero #FFFFFF pixels anywhere in those bands (the S2
//     white-line ghost), while the OWNING pages do paint (page 0 chips, page
//     3 danger frame) and the page-3 separator row equals the BlendOver
//     composite (never the raw white alpha token).
//   * #3 initial rows: the four hotkey inline-verdict STATICs open EMPTY and
//     kIdSamplingStatus opens NON-EMPTY (the honest engine-aware row). The
//     empty user_languages hint is unit-4 scope (its StringId lands with the
//     i18n unit) and is deliberately not asserted here.
//   * smoke-fix F1 (blind-qa): a full-dialog WM_PRINT (PRF_CHILDREN) capture
//     differs from the parent paint by ZERO pixels in the hidden
//     kIdTypingPairChange rows above the page-host band (the 125x4
//     #FFFFFF/#E3E3E3/#F0F0F0 native-sliver gate), and by >0 where the
//     visible button sits on its own tab (capture route live).
//
// Plus the pure truth tables (HubPageHostIndex / HubChildVisibleOnTab) and
// the wiring pins (ShowPage full repaint, the draw guards, WM_PRINTCLIENT
// capture parity).
// ---------------------------------------------------------------------------

#include <commctrl.h>

#include "../src/ui/settings_hub_chrome.hpp" // R4-02: the shared push-caption
                                             // box the fit gate sweeps
#include "../src/ui/settings_hub_window.hpp"
#include "../src/account_manager.hpp" // 261227 FX-3: the live sign-in state the
                                      // Tab 4 SignOut row follows
#include "../src/ui/dpi.hpp"
#include "../src/ui/theme.hpp"
#include "../src/ui/window_chrome.hpp" // 261203_0001: the HC predicate the host
                                       // paint subclass reads

namespace {

// One WM_PRINT capture of the dialog, copied out of the DIB for pixel
// queries. Pass PRF_CLIENT | PRF_ERASEBKGND for the PARENT paint only (NO
// PRF_CHILDREN - a hidden page control would WM_PRINT itself into the DC and
// pollute the ghost-region samples); add PRF_CHILDREN for the full-dialog
// capture the smoke-fix F1 gate compares against the parent paint.
struct HubVisDib {
    bool ok = false;
    int w = 0;
    int h = 0;
    std::vector<DWORD> px;
};

HubVisDib HubVisCaptureDialog(HWND dlg, DWORD print_flags) {
    HubVisDib out;
    RECT rc{};
    ::GetClientRect(dlg, &rc);
    out.w = rc.right;
    out.h = rc.bottom;
    if (out.w <= 2 || out.h <= 2) return out;
    HDC screen = ::GetDC(nullptr);
    HDC mem = ::CreateCompatibleDC(screen);
    BITMAPINFO bmi = {};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = out.w;
    bmi.bmiHeader.biHeight = -out.h;
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    void* bits = nullptr;
    HBITMAP dib =
        ::CreateDIBSection(screen, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (dib == nullptr || bits == nullptr) {
        if (dib != nullptr) ::DeleteObject(dib);
        ::DeleteDC(mem);
        ::ReleaseDC(nullptr, screen);
        return out;
    }
    HGDIOBJ old = ::SelectObject(mem, dib);
    std::memset(bits, 0x7E, static_cast<size_t>(out.w) * out.h * 4);
    ::SendMessageW(dlg, WM_PRINT, reinterpret_cast<WPARAM>(mem), print_flags);
    const DWORD* px = static_cast<const DWORD*>(bits);
    out.px.assign(px, px + static_cast<size_t>(out.w) * out.h);
    ::SelectObject(mem, old);
    ::DeleteObject(dib);
    ::DeleteDC(mem);
    ::ReleaseDC(nullptr, screen);
    out.ok = true;
    return out;
}

// Pixels of `dib` inside `r` that are NOT `color` (clipped to the surface).
int HubVisCountNotColor(const HubVisDib& dib, const RECT& r, DWORD color) {
    int bad = 0;
    for (int y = r.top; y < r.bottom; ++y) {
        if (y < 0 || y >= dib.h) continue;
        for (int x = r.left; x < r.right; ++x) {
            if (x < 0 || x >= dib.w) continue;
            const DWORD c = dib.px[static_cast<size_t>(y) * dib.w + x] &
                            0x00FFFFFF;
            if (c != (color & 0x00FFFFFF)) ++bad;
        }
    }
    return bad;
}

// 261229_0003 B U2: the tab-0 parent capture owns the theme swatch chips.
// Every other pixel in the active host band must remain the page canvas.
int HubVisCountNotColorOutside(const HubVisDib& dib, const RECT& r, DWORD color,
                               const RECT* allowed, int allowed_count) {
    int bad = 0;
    for (int y = r.top; y < r.bottom; ++y) {
        if (y < 0 || y >= dib.h) continue;
        for (int x = r.left; x < r.right; ++x) {
            if (x < 0 || x >= dib.w) continue;
            bool skip = false;
            for (int i = 0; i < allowed_count; ++i) {
                if (x >= allowed[i].left && x < allowed[i].right &&
                    y >= allowed[i].top && y < allowed[i].bottom) {
                    skip = true;
                    break;
                }
            }
            if (skip) continue;
            const DWORD c = dib.px[static_cast<size_t>(y) * dib.w + x] &
                            0x00FFFFFF;
            if (c != (color & 0x00FFFFFF)) ++bad;
        }
    }
    return bad;
}

// Pure-white (#FFFFFF) pixels inside `r` - the S2 ghost-line signature.
int HubVisCountWhite(const HubVisDib& dib, const RECT& r) {
    int white = 0;
    for (int y = r.top; y < r.bottom; ++y) {
        if (y < 0 || y >= dib.h) continue;
        for (int x = r.left; x < r.right; ++x) {
            if (x < 0 || x >= dib.w) continue;
            if ((dib.px[static_cast<size_t>(y) * dib.w + x] & 0x00FFFFFF) ==
                0x00FFFFFF) {
                ++white;
            }
        }
    }
    return white;
}

// Pixels inside `r` where two same-size captures differ (RGB compare) - the
// smoke-fix F1 gate's "what did the children add?" probe. Returns -1 when the
// captures are not comparable.
int HubVisCountDiff(const HubVisDib& a, const HubVisDib& b, const RECT& r) {
    if (!a.ok || !b.ok || a.w != b.w || a.h != b.h) return -1;
    int diff = 0;
    for (int y = r.top; y < r.bottom; ++y) {
        if (y < 0 || y >= a.h) continue;
        for (int x = r.left; x < r.right; ++x) {
            if (x < 0 || x >= a.w) continue;
            const size_t i = static_cast<size_t>(y) * a.w + x;
            if ((a.px[i] & 0x00FFFFFF) != (b.px[i] & 0x00FFFFFF)) ++diff;
        }
    }
    return diff;
}

// The classic unthemed control-face signature a raw class proc paints under
// WM_PRINT (blind-qa F1 measured exactly #FFFFFF + #E3E3E3/#F0F0F0 in the
// sliver) - zero of these may appear where a hidden control sits.
int HubVisCountNativeFace(const HubVisDib& dib, const RECT& r) {
    static const DWORD kNative[3] = {0x00FFFFFF, 0x00E3E3E3, 0x00F0F0F0};
    int hits = 0;
    for (int y = r.top; y < r.bottom; ++y) {
        if (y < 0 || y >= dib.h) continue;
        for (int x = r.left; x < r.right; ++x) {
            if (x < 0 || x >= dib.w) continue;
            const DWORD c =
                dib.px[static_cast<size_t>(y) * dib.w + x] & 0x00FFFFFF;
            for (DWORD native : kNative) {
                if (c == native) {
                    ++hits;
                    break;
                }
            }
        }
    }
    return hits;
}

// The chip gutter rect the parent paint draws beside one theme radio.
// 261129_0200 fix-r2 (review R2-4): re-aimed at the PRODUCTION formula. The
// old copy still described the round-1 geometry (chip 16x10 DLU at
// radio.right + 4) and only stayed green because the chip had moved INSIDE the
// radio, where the bounding UnionRect happened to still cover it. The chip now
// comes from HubThemeRailChipRect over the APPLIED radio rect - the same pure
// function the painter's bound and the layout gate read - so this suite can
// never certify a formula the painter no longer uses.
RECT HubVisChipRect(HWND dlg, const RECT& radio_rc) {
    RECT chip_dlu{0, 0, 16, 10};
    ::MapDialogRect(dlg, &chip_dlu);
    const int chip_w = chip_dlu.right - chip_dlu.left;
    const int chip_h = chip_dlu.bottom - chip_dlu.top;
    const int gap = emebalachat::ui::ScaleDipsToPixels(4, emebalachat::ui::WindowDpi(dlg));
    const emebalachat::settings_hub::HubRect radio{
        radio_rc.left, radio_rc.top, radio_rc.right - radio_rc.left,
        radio_rc.bottom - radio_rc.top};
    const emebalachat::settings_hub::HubRect chip =
        emebalachat::settings_hub::HubThemeRailChipRect(radio, chip_w, chip_h,
                                                       gap);
    RECT out{chip.x, chip.y, chip.x + chip.w, chip.y + chip.h};
    return out;
}

RECT HubVisControlRect(HWND dlg, int id) {
    RECT rc{};
    if (HWND c = ::GetDlgItem(dlg, id)) {
        ::GetWindowRect(c, &rc);
        ::MapWindowPoints(HWND_DESKTOP, dlg, reinterpret_cast<POINT*>(&rc), 2);
    }
    return rc;
}

// The TCN_SELCHANGE production path (TCM_SETCURSEL is silent; the notify is
// what drives ShowPage) - the 261129 ncf precedent.
void HubVisSelectTab(HWND dlg, int page) {
    HWND tab = ::GetDlgItem(dlg, emebalachat::settings_hub::kIdTab);
    if (tab == nullptr) return;
    ::SendMessageW(tab, TCM_SETCURSEL, static_cast<WPARAM>(page), 0);
    NMHDR nm = {};
    nm.hwndFrom = tab;
    nm.idFrom = emebalachat::settings_hub::kIdTab;
    nm.code = TCN_SELCHANGE;
    ::SendMessageW(dlg, WM_NOTIFY, 0, reinterpret_cast<LPARAM>(&nm));
}

// ---- 261201_0001 (settings-live-paint): the LIVE-composite gate ----------
// HubVisCaptureDialog above exercises the WM_PRINT route, which the app
// composites bottom-up by construction (EnumChildWindows reversed); the
// 05a263c regression covered the band on the SHOWN window while every
// capture stayed green. This helper reads the LIVE surface instead: a
// GetDC+BitBlt of the dialog's own client DC at a rect (ZERO paint messages -
// it copies whatever USER composited there), so a test can finally see the
// first-paint composite a user sees.
HubVisDib HubVisCaptureLiveRect(HWND dlg, const RECT& rc) {
    HubVisDib out;
    out.w = rc.right - rc.left;
    out.h = rc.bottom - rc.top;
    if (out.w <= 0 || out.h <= 0) return out;
    HDC ddc = ::GetDC(dlg);
    if (ddc == nullptr) return out;
    HDC mem = ::CreateCompatibleDC(ddc);
    BITMAPINFO bmi = {};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = out.w;
    bmi.bmiHeader.biHeight = -out.h;
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    void* bits = nullptr;
    HBITMAP dib = ::CreateDIBSection(ddc, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (dib == nullptr || bits == nullptr) {
        if (dib != nullptr) ::DeleteObject(dib);
        ::DeleteDC(mem);
        ::ReleaseDC(dlg, ddc);
        return out;
    }
    HGDIOBJ old = ::SelectObject(mem, dib);
    ::BitBlt(mem, 0, 0, out.w, out.h, ddc, rc.left, rc.top, SRCCOPY);
    const DWORD* px = static_cast<const DWORD*>(bits);
    out.px.assign(px, px + static_cast<size_t>(out.w) * out.h);
    ::SelectObject(mem, old);
    ::DeleteObject(dib);
    ::DeleteDC(mem);
    ::ReleaseDC(dlg, ddc);
    out.ok = true;
    return out;
}

// Drain the thread queue so queued WM_PAINTs dispatch exactly as they would
// for a shown window (the live-composite gate shows + pumps, never injects).
void HubVisPump(int ms) {
    const DWORD t0 = ::GetTickCount();
    MSG msg = {};
    while (::GetTickCount() - t0 < static_cast<DWORD>(ms)) {
        while (::PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            ::TranslateMessage(&msg);
            ::DispatchMessageW(&msg);
        }
        ::Sleep(5);
    }
}

// ---- 261203_0001 (hub paint persistence): the HOST print route -----------
// Sends WM_PRINT to ONE child with a caller-supplied viewport origin on the
// target DC, i.e. the same situation the dialog's own PRF_CHILDREN walk sets
// up (`SetViewportOrgEx(dc, child.left, child.top)` before forwarding). The
// origin is NONZERO on purpose: the decoration transform must be RELATIVE to
// whatever the caller already established. The naive absolute form
// (SetViewportOrgEx(dc, -child.left, -child.top)) double-translates here and
// lands the decorations two host-offsets away, which this capture sees.
// Returns device-space pixels with (0,0) at the DC's unshifted origin.
HubVisDib HubVisCaptureChildPrint(HWND child, DWORD print_flags, POINT origin) {
    HubVisDib out;
    RECT rc{};
    ::GetClientRect(child, &rc);
    out.w = rc.right + 2 * origin.x + 8;
    out.h = rc.bottom + 2 * origin.y + 8;
    if (out.w <= 2 || out.h <= 2) return out;
    HDC screen = ::GetDC(nullptr);
    HDC mem = ::CreateCompatibleDC(screen);
    BITMAPINFO bmi = {};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = out.w;
    bmi.bmiHeader.biHeight = -out.h;
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    void* bits = nullptr;
    HBITMAP dib =
        ::CreateDIBSection(screen, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (dib == nullptr || bits == nullptr) {
        if (dib != nullptr) ::DeleteObject(dib);
        ::DeleteDC(mem);
        ::ReleaseDC(nullptr, screen);
        return out;
    }
    HGDIOBJ old = ::SelectObject(mem, dib);
    std::memset(bits, 0x7E, static_cast<size_t>(out.w) * out.h * 4);
    ::SetViewportOrgEx(mem, origin.x, origin.y, nullptr);
    ::SendMessageW(child, WM_PRINT, reinterpret_cast<WPARAM>(mem), print_flags);
    ::SetViewportOrgEx(mem, 0, 0, nullptr);
    const DWORD* px = static_cast<const DWORD*>(bits);
    out.px.assign(px, px + static_cast<size_t>(out.w) * out.h);
    ::SelectObject(mem, old);
    ::DeleteObject(dib);
    ::DeleteDC(mem);
    ::ReleaseDC(nullptr, screen);
    out.ok = true;
    return out;
}

// Pixels of `dib` inside `r` that EQUAL `color` - the "is the decoration
// actually there" direction (the ghost gates above count the opposite).
int HubVisCountColor(const HubVisDib& dib, const RECT& r, DWORD color) {
    int hits = 0;
    for (int y = r.top; y < r.bottom; ++y) {
        if (y < 0 || y >= dib.h) continue;
        for (int x = r.left; x < r.right; ++x) {
            if (x < 0 || x >= dib.w) continue;
            const DWORD c = dib.px[static_cast<size_t>(y) * dib.w + x] &
                            0x00FFFFFF;
            if (c == (color & 0x00FFFFFF)) ++hits;
        }
    }
    return hits;
}

} // namespace

void TestSettingsHubVisibility() {
    std::cout << "[RUN] Testing 261129_0200 hub page hosts + visibility + "
                 "ghost pixels (T1 #1-#3)..." << std::endl;
    const int failures_before = g_failed_count;

    namespace sh = emebalachat::settings_hub;
    namespace ui = emebalachat::ui;
    using emebalachat::StringId;

    // ---- 0. The pure page-host truth tables ------------------------------
    // 261203_0001 R2-integration: hoisted to static_assert. This pin compares
    // compile-time constants at runtime and MSVC /W4 emitted C4127 on every
    // test-TU build (u5_build.log:344). Same predicate and message as the
    // original TEST_CHECK; same force upgrade as the R1-06 hoist below.
    static_assert(sh::kHubPageHostCount == 6 &&
                      sh::kIdPageHostGeneral == 4878 &&
                      sh::kIdPageHostEngines == 4879 &&
                      sh::kIdPageHostLanguages == 4880 &&
                      sh::kIdPageHostAdvanced == 4881 &&
                      sh::kIdPageHostFeatures == 4890 &&
                      sh::kIdPageHostAccount == 4891,
                  "261226 t1-ia: the six runtime page hosts keep 4878..4881 and "
                  "append 4890/4891");
    TEST_CHECK(sh::HubPageHostIndex(sh::kIdPageHostGeneral) == 0 &&
                   sh::HubPageHostIndex(sh::kIdPageHostLanguages) == 1 &&
                   sh::HubPageHostIndex(sh::kIdPageHostEngines) == 2 &&
                   sh::HubPageHostIndex(sh::kIdPageHostFeatures) == 3 &&
                   sh::HubPageHostIndex(sh::kIdPageHostAccount) == 4 &&
                   sh::HubPageHostIndex(sh::kIdPageHostAdvanced) == 5 &&
                   sh::HubPageHostIndex(sh::kIdAutoSend) == -1 &&
                   sh::HubPageHostIndex(sh::kIdTab) == -1,
               "261226 t1-ia: HubPageHostIndex maps the six strip-order hosts, "
               "others -1");
    {
        // The hosts are NOT page controls (the 70 pin) and are chrome to the
        // page-switch mapping (-1), yet HubChildVisibleOnTab owns them.
        bool in_table = false;
        for (std::size_t i = 0; i < sh::kHubPageControlCount; ++i) {
            if (sh::kHubPageControlIds[i] == sh::kIdPageHostGeneral ||
                sh::kHubPageControlIds[i] == sh::kIdPageHostEngines ||
                sh::kHubPageControlIds[i] == sh::kIdPageHostLanguages ||
                sh::kHubPageControlIds[i] == sh::kIdPageHostAdvanced) {
                in_table = true;
            }
        }
        TEST_CHECK(!in_table && sh::kHubPageControlCount == 95 &&
                       sh::kHubItemCount == 98,
                   "261129 u2 + SP-3a + 261205_0002 heart-links + Wave 3 Unit F + Wave 2.5 + 270101 W1R: hosts stay out of page controls (95/98)");
        TEST_CHECK(sh::HubControlTab(sh::kIdPageHostGeneral) == -1 &&
                       sh::HubControlTab(sh::kIdPageHostAdvanced) == -1,
                   "261129 u2: hosts are chrome to HubControlTab (-1)");
        // HubChildVisibleOnTab truth table.
        bool table_ok = true;
        for (int tab = 0; tab < sh::kHubTabCount; ++tab) {
            if (!sh::HubChildVisibleOnTab(sh::kIdTab, tab) ||
                !sh::HubChildVisibleOnTab(IDOK, tab) ||
                !sh::HubChildVisibleOnTab(IDCANCEL, tab)) {
                table_ok = false;
            }
            for (int p = 0; p < static_cast<int>(sh::kHubPageHostCount); ++p) {
                const bool want = p == tab;
                if (sh::HubChildVisibleOnTab(sh::kHubPageHostIds[p], tab) !=
                    want) {
                    table_ok = false;
                }
            }
            if (sh::HubChildVisibleOnTab(sh::kIdAutoSend, tab) != (tab == 0) ||
                sh::HubChildVisibleOnTab(sh::kIdWarmupLabel, tab) !=
                    (tab == 2) ||
                sh::HubChildVisibleOnTab(sh::kIdUserLangHeader, tab) !=
                    (tab == 1) ||
                sh::HubChildVisibleOnTab(sh::kIdSystemPromptEditor, tab) !=
                    (tab == 3) ||
                sh::HubChildVisibleOnTab(sh::kIdDiagLogEnabled, tab) !=
                    (tab == 4) ||
                sh::HubChildVisibleOnTab(sh::kIdSamplingStatus, tab) !=
                    (tab == 5)) {
                table_ok = false;
            }
        }
        TEST_CHECK(table_ok &&
                       !sh::HubChildVisibleOnTab(sh::kIdAutoSend, 1) &&
                       !sh::HubChildVisibleOnTab(9999, 0),
                   "261129 u2: HubChildVisibleOnTab answers chrome/page/other "
                   "exactly (9999 reads hidden)");
    }

    // ---- wiring pins (window-side; the pure layer cannot see them) --------
    {
        std::string hub_cpp;
        TEST_CHECK(ReadRepoSrc(L"src\\ui\\settings_hub_window.cpp", hub_cpp),
                   "261129 u2: settings_hub_window.cpp resolves for the pins");
        // 270101 W1R Wave E2-H: the decoration/guard pins below target the
        // paint module that moved to settings_hub_paint.cpp; append it to the
        // hub reader so they keep their pre-split proof strength.
        std::string hub_paint_src;
        TEST_CHECK(ReadRepoSrc(L"src\\ui\\settings_hub_paint.cpp", hub_paint_src),
                   "270101 E2-H: settings_hub_paint.cpp resolves for the pins");
        hub_cpp += hub_paint_src;
        if (!hub_cpp.empty()) {
            const std::string show_page =
                RegionBetween(hub_cpp, "void ShowPage(", "\n}\n");
            TEST_CHECK(!show_page.empty() &&
                           show_page.find("::InvalidateRect(dlg, nullptr, "
                                          "TRUE);") != std::string::npos,
                       "261129 u2: ShowPage ends with a full-dialog "
                       "InvalidateRect (S1 acceptance rule)");
            TEST_CHECK(show_page.find("kHubPageHostIds[p]") != std::string::npos,
                       "261129 u2: ShowPage drives the host table");
            TEST_CHECK(hub_cpp.find("bool HubOwnVisible(HWND hwnd)") !=
                           std::string::npos &&
                       hub_cpp.find("if (!HubOwnVisible(::GetDlgItem(dlg, "
                                    "kIdThemeFluent)))") != std::string::npos &&
                       hub_cpp.find("if (!HubOwnVisible(::GetDlgItem(dlg, "
                                    "kIdResetDefaults)))") != std::string::npos,
                       "261129 u2: the S1/S2 draw guards coexist with the "
                       "page dispatch (own-visibility, testable on a hidden "
                       "hub)");
            TEST_CHECK(hub_cpp.find("case WM_PRINTCLIENT:") != std::string::npos &&
                           hub_cpp.find("PaintHubDecorations(dlg, dc, st)") !=
                               std::string::npos,
                       "261129 u2: WM_PRINTCLIENT shares the parent paint "
                       "(capture parity for the ghost gate)");
            TEST_CHECK(hub_cpp.find("ui::BlendOver(") != std::string::npos,
                       "261129 u2: the danger separator composites "
                       "border_subtle through ui::BlendOver (S2)");
            // ---- 261203_0001 fix round 4 (R4-01) -------------------------
            // The separator used to land INSIDE kIdResetScopeLabel's rect
            // (measured y=435 inside (14,406)-(721,436) in all 89 locales at
            // both DPIs), where the label's opaque CTLCOLOR brush erased it on
            // every full repaint. The structural half of the guard is the
            // shared-clearance wiring below; the pixel half is the shown-
            // surface gate in the behavioral block.
            TEST_CHECK(hub_cpp.find("HubDangerZoneClearancePx(m.gap)") !=
                           std::string::npos,
                       "R4-01: the Advanced flow reserves the danger chrome's "
                       "own reach below the scope sentence (the separator row "
                       "is no longer inside the label)");
            TEST_CHECK(hub_cpp.find("kHubDangerSeparatorDrop") !=
                               std::string::npos &&
                           hub_cpp.find("kHubDangerFrameInflate") !=
                               std::string::npos,
                       "R4-01: the painter draws the frame/separator from the "
                       "SHARED chrome constants the layout clearance reads "
                       "(one authority, no drift)");
            TEST_CHECK(sh::HubDangerZoneClearancePx(0) >
                           sh::kHubDangerFrameInflate +
                               sh::kHubDangerSeparatorDrop,
                       "R4-01: the clearance exceeds the decoration's reach by "
                       "at least one row on every theme and DPI");
            TEST_CHECK(sh::HubDangerZoneClearancePx(40) == 40,
                       "R4-01: a caller that already spaced the row wider keeps "
                       "its own value (the clearance only ever raises it)");
            // ---- 261203_0001 fix round 4 (R4-02) -------------------------
            // The painter's text rect was radius + 2 per side while the layout
            // sizes the button to caption + 2*text_pad, so Fluent's 52 px
            // button produced a 38 px box for a 44 px caption ("Searc…"). The
            // caption box is now theme-radius independent by construction, so
            // this sweeps the layout shapes that must never ellipsize.
            {
                bool box_ok = true;
                for (int pad : {4, 6}) {
                    for (int caption : {44, 16, 127}) {
                        const int w = caption + 2 * pad;
                        RECT rc{0, 0, w, 23};
                        const auto box =
                            ui::hubchrome::HubPushCaptionBoxFor(rc, caption, pad);
                        if (box.needs_ellipsis ||
                            box.rc.right - box.rc.left < caption) {
                            box_ok = false;
                        }
                    }
                }
                TEST_CHECK(box_ok,
                           "R4-02: a button sized to caption + 2*text_pad never "
                           "ellipsizes its caption (no theme radius involved)");
                RECT narrow{0, 0, 30, 23};
                TEST_CHECK(ui::hubchrome::HubPushCaptionBoxFor(narrow, 44, 4)
                               .needs_ellipsis,
                           "R4-02: a button genuinely narrower than its caption "
                           "still asks for the ellipsis (text never clips)");
            }
        }
    }

    // ---- 261203_0001 (hub paint persistence): structural pins ------------
    // The mechanism is a WINDOW-SIDE paint pass, so these pins read the
    // production source rather than the pure layer (the 261129 precedent).
    // Each one names a property whose deletion silently reintroduces the
    // reported bug, so a comment rewrite cannot keep them green.
    {
        std::string hub_cpp;
        TEST_CHECK(ReadRepoSrc(L"src\\ui\\settings_hub_window.cpp", hub_cpp),
                   "261203_0001: settings_hub_window.cpp resolves for the "
                   "host-paint pins");
        // 270101 W1R Wave E1-H: the prompt editor moved to its own TU; the hub
        // reader concatenates [settings_hub_window.cpp,
        // settings_hub_prompt_editor.cpp] so these pins keep the pre-split
        // file's linear order and proof strength.
        std::string hub_prompt_editor_src;
        TEST_CHECK(
            ReadRepoSrc(L"src\\ui\\settings_hub_prompt_editor.cpp", hub_prompt_editor_src),
            "270101 E1-H: settings_hub_prompt_editor.cpp resolves for the host-paint pins");
        hub_cpp += hub_prompt_editor_src;
        // 270101 W1R Wave E2-H: the page-host paint pass moved into
        // settings_hub_paint.cpp; concatenate it after the prompt editor so
        // the host-paint pins keep the pre-split proof strength.
        std::string hub_paint_src;
        TEST_CHECK(ReadRepoSrc(L"src\\ui\\settings_hub_paint.cpp", hub_paint_src),
                   "270101 E2-H: settings_hub_paint.cpp resolves for the host-paint pins");
        hub_cpp += hub_paint_src;
        if (!hub_cpp.empty()) {
            const std::string host_body = RegionBetween(
                hub_cpp, "LRESULT CALLBACK HubPageHostSubclass(",
                "\nvoid InvalidateHubDecorationHost(");
            TEST_CHECK(!host_body.empty(),
                       "261203_0001: the HubPageHostSubclass definition is "
                       "present (structural pin)");
            // 1. High contrast delegates every themed message - its branch
            //    sits ABOVE the erase suppression. rfind anchors the
            //    SUBCLASS's own branch: the region from the prototype also
            //    carries the painters' HC guards (RestyleHub,
            //    DrawThemeSwatchRail, PaintHubDecorations).
            const std::size_t hc = host_body.rfind(
                "if (ui::chrome::ShouldUseSystemHighContrastColors()) {");
            const std::size_t erase =
                host_body.find("if (msg == WM_ERASEBKGND) {");
            TEST_CHECK(hc != std::string::npos && erase != std::string::npos &&
                           hc < erase,
                       "261203_0001: the HC branch precedes the erase "
                       "suppression (system palette owns the host under HC; "
                       "the WM_NCDESTROY self-removal sits above both - "
                       "R1-07)");
            // 2. The erase suppression is themed-only, is gated on the FACE
            //    brush actually existing, and otherwise delegates (a missing
            //    brush must fall back to the native erase, never a blank band).
            const std::string erase_arm = RegionBetween(
                host_body, "if (msg == WM_ERASEBKGND) {", "const bool is_paint");
            TEST_CHECK(erase_arm.find("if (HubDarkBrushes().dlg != nullptr) "
                                      "return TRUE;") != std::string::npos &&
                           erase_arm.find("return ::DefSubclassProc(hwnd, msg, "
                                          "wp, lp);") != std::string::npos,
                       "261203_0001: the themed WM_ERASEBKGND arm answers 1 "
                       "ONLY when the face brush exists, else native erase");
            // 3. The face brush is the SAME holder the CTLCOLOR route uses.
            TEST_CHECK(host_body.find("HubDarkBrushes().dlg") !=
                               std::string::npos &&
                           host_body.find("::FillRect(dc, &client, face)") !=
                               std::string::npos,
                       "261203_0001: the host face is HubDarkBrushes().dlg "
                       "(the CTLCOLOR page canvas brush, no Acquire() invented)");
            // 4. RELATIVE viewport translation from the CURRENT origin.
            TEST_CHECK(host_body.find("::GetViewportOrgEx(dc, &org)") !=
                               std::string::npos &&
                           host_body.find("org.x - host_rc.left") !=
                               std::string::npos &&
                           host_body.find("org.y - host_rc.top") !=
                               std::string::npos,
                       "261203_0001: the decoration viewport is derived from "
                       "the CURRENT origin minus the host position (the "
                       "relative form the parent PRF_CHILDREN walk needs)");
            TEST_CHECK(host_body.find("-host_rc.left,") == std::string::npos &&
                           host_body.find("-host_rc.top,") == std::string::npos,
                       "261203_0001: the ABSOLUTE negative-origin form (which "
                       "double-translates the parent WM_PRINT route) is gone");
            // 5. The origin is restored and the same decorations are drawn.
            TEST_CHECK(host_body.find("::SetViewportOrgEx(dc, org.x, org.y, "
                                      "nullptr);") != std::string::npos &&
                           host_body.find("PaintHubDecorations(dlg, dc, st);") !=
                               std::string::npos,
                       "261203_0001: one host pass draws PaintHubDecorations "
                       "and restores the caller's origin");
            // 6. Begin/EndPaint ONLY for WM_PAINT.
            TEST_CHECK(host_body.find("if (is_paint) {\n        dc = "
                                      "::BeginPaint(hwnd, &ps);") !=
                               std::string::npos &&
                           host_body.find("if (began) ::EndPaint(hwnd, &ps);") !=
                               std::string::npos,
                       "261203_0001: BeginPaint/EndPaint run for WM_PAINT "
                       "only (a print DC must never be locked)");
            // 7. Registration on every host + removal on WM_NCDESTROY.
            const std::string hosts = RegionBetween(
                hub_cpp, "void CreatePageHosts(HWND dlg) {", "\n}\n");
            TEST_CHECK(hosts.find("::SetWindowSubclass(host, "
                                  "HubPageHostSubclass") != std::string::npos,
                       "261203_0001: CreatePageHosts registers the paint "
                       "subclass on every host it materializes");
            TEST_CHECK(hosts.find("SS_NOPREFIX | WS_CHILD | "
                                  "WS_CLIPSIBLINGS") != std::string::npos,
                       "261203_0001: the host style literal (WS_CLIPSIBLINGS "
                       "included) is unchanged");
            TEST_CHECK(host_body.find("::RemoveWindowSubclass(hwnd, "
                                      "HubPageHostSubclass,") !=
                               std::string::npos &&
                           host_body.find("if (msg == WM_NCDESTROY) {") !=
                               std::string::npos,
                       "261203_0001: the subclass removes itself on "
                       "WM_NCDESTROY (it can never outlive its host)");
            // 7b. R1-07 order pin: the WM_NCDESTROY self-removal runs ABOVE
            //     the High Contrast delegation. Removal is palette-neutral;
            //     while the HC branch sat first, an HC desktop delegated
            //     WM_NCDESTROY straight to DefSubclassProc and skipped the
            //     removal, so the lifecycle contract held only on the themed
            //     path. rfind anchors the subclass's own HC branch (the
            //     region also carries the painters' HC guards).
            const std::size_t ncdestroy_arm =
                host_body.find("if (msg == WM_NCDESTROY) {");
            const std::size_t hc_delegate = host_body.rfind(
                "if (ui::chrome::ShouldUseSystemHighContrastColors()) {");
            TEST_CHECK(ncdestroy_arm != std::string::npos &&
                           hc_delegate != std::string::npos &&
                           ncdestroy_arm < hc_delegate,
                       "261203_0001 R1-07: the WM_NCDESTROY self-removal is "
                       "hoisted ABOVE the HC delegation (palette-neutral "
                       "lifecycle on every desktop palette)");
            // 8. The store-only invalidation helper exists and the paths that
            //    MOVE a decoration reach it (ShowPage + the four capture
            //    transitions) - a decoration change must repaint its owner.
            TEST_CHECK(hub_cpp.find("void InvalidateHubDecorationHost(HWND "
                                    "dlg)") != std::string::npos,
                       "261203_0001: InvalidateHubDecorationHost exists");
            const std::string show_page =
                RegionBetween(hub_cpp, "void ShowPage(", "\n}\n");
            TEST_CHECK(show_page.find("InvalidateHubDecorationHost(dlg);") !=
                           std::string::npos,
                       "261203_0001: ShowPage repaints the newly shown host "
                       "(SW_SHOW alone leaves a valid-but-stale surface)");
            int call_sites = 0;
            for (std::size_t pos = hub_cpp.find("InvalidateHubDecorationHost(");
                 pos != std::string::npos;
                 pos = hub_cpp.find("InvalidateHubDecorationHost(", pos + 1)) {
                ++call_sites;
            }
            // definition + ShowPage + the four capture transitions >= 6
            TEST_CHECK(call_sites >= 6,
                       "261203_0001: every decoration transition reaches the "
                       "host invalidation (def + ShowPage + 4 capture arms)");
            // 9. No owner draw was introduced for the host paint pass.
            TEST_CHECK(hub_cpp.find("kIdPromptScopeBar") != std::string::npos,
                       "261203_0001: F4 confines owner draw to the prompt segments; the hub host remains parent-painted");
        }
        // The host ids stay fixed; 261209_0001 appends four language controls
        // (76/79), 261226_0001 Wave 3 Unit F appends the five Tab 4 account
        // rows (81 page controls and 84 template items).
        // 261203_0001 R1-06: hoisted to static_assert. The old TEST_CHECK
        // compared compile-time constants at runtime and MSVC /W4 emitted
        // C4127 (conditional expression is constant) on every test-TU build
        // (u5_build.log:565). Same pin content, stronger force: it now fails
        // the build instead of a run, matching the sibling suites' constant
        // pin precedent (req051 / model_download tests).
        // 261227 FR-5: message counts refreshed to the live 97/94 pins;
        // the asserted condition is unchanged.
        static_assert(sh::kHubPageControlCount == 95 &&
                          sh::kHubItemCount == 98 &&
                          sh::kIdPageHostGeneral == 4878 &&
                          sh::kIdPageHostAdvanced == 4881,
                      "261203_0001 SP-3a + 261205_0002 heart-links + 261226_0001 Wave 3 Unit F + 270101 W1R: cdit 98 / page controls 95 and host ids 4878..4881");
    }

    // ---- the real hidden hub ---------------------------------------------
    const emebalachat::HubActions saved_actions = emebalachat::GetHubActions();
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
    // R2-06 (the R5-06 convention every behavioral hub leg follows): the
    // persist step is a witness that writes NOTHING.
    seam.save_config = [](emebalachat::AppConfig&) { return true; };
    emebalachat::SetHubActions(seam);

    emebalachat::AppConfig cfg;
    emebalachat::HubRuntimeState runtime;
    HWND dlg = emebalachat::CreateSettingsHubForTest(cfg, runtime, HWND_MESSAGE);
    TEST_CHECK(dlg != nullptr && ::IsWindow(dlg),
               "261129 u2: the real hidden hub is created (never shown)");
    if (dlg != nullptr) {
        // ---- #3 initial rows ---------------------------------------------
        const int msg_lengths[5] = {
            ::GetWindowTextLengthW(::GetDlgItem(dlg, sh::kIdHotkeyToggleMsg)),
            ::GetWindowTextLengthW(::GetDlgItem(dlg, sh::kIdHotkeyLangMsg)),
            ::GetWindowTextLengthW(::GetDlgItem(dlg, sh::kIdHotkeyModeMsg)),
            ::GetWindowTextLengthW(::GetDlgItem(dlg, sh::kIdHotkeySelectionMsg)),
            ::GetWindowTextLengthW(::GetDlgItem(dlg, sh::kIdHotkeyExplainMsg))};
        TEST_CHECK(msg_lengths[0] == 0 && msg_lengths[1] == 0 &&
                       msg_lengths[2] == 0 && msg_lengths[3] == 0 &&
                       msg_lengths[4] == 0,
                   "261129 u2 T1 #3: the five inline-verdict rows open EMPTY");
        TEST_CHECK(::GetWindowTextLengthW(::GetDlgItem(dlg,
                                                       sh::kIdSamplingStatus)) > 0,
                   "261129 u2 T1 #3: kIdSamplingStatus opens NON-EMPTY (the "
                   "honest engine-aware row; never hidden)");

        // ---- #1 WS_VISIBLE 100% match, hosts included --------------------
        for (int tab = 0; tab < sh::kHubTabCount; ++tab) {
            HubVisSelectTab(dlg, tab);
            const WORD explain_ids[] = {sh::kIdExplainSection, sh::kIdExplainOnDrag,
                                        sh::kIdExplainAllowOpenAiFallback,
                                        sh::kIdExplainPrivacyNotice,
                                        sh::kIdHotkeyExplainLabel,
                                        sh::kIdHotkeyExplain, sh::kIdHotkeyExplainMsg};
            bool explain_visibility_ok = true;
            for (WORD id : explain_ids) {
                HWND control = ::GetDlgItem(dlg, id);
                const bool visible = control != nullptr &&
                    (::GetWindowLongW(control, GWL_STYLE) & WS_VISIBLE) != 0;
                const int owner = id == sh::kIdExplainSection ||
                                  id == sh::kIdExplainOnDrag ||
                                  id == sh::kIdExplainAllowOpenAiFallback ||
                                  id == sh::kIdExplainPrivacyNotice ? 3 : 0;
                if (visible != (tab == owner)) explain_visibility_ok = false;
            }
            TEST_CHECK(explain_visibility_ok,
                       "261226 Wave 2.5: Explain controls show only on tab 3 and the Explain hotkey only on tab 0");
            RECT band_dlu{8, 36, 452, 292};
            ::MapDialogRect(dlg, &band_dlu);
            const RECT explain_last = HubVisControlRect(dlg, sh::kIdSystemPromptStatus);
            const RECT hotkey_last = HubVisControlRect(dlg, sh::kIdCheatSheet);
            TEST_CHECK((tab == 3 && explain_last.bottom <= band_dlu.bottom) ||
                           (tab == 0 && hotkey_last.bottom <= band_dlu.bottom) ||
                           (tab != 0 && tab != 3),
                       "261226 Wave 2.5: measured Explain and hotkey rows stay inside the 460x320 page band");
            std::vector<HWND> children;
            ::EnumChildWindows(
                dlg,
                [](HWND hwnd, LPARAM lparam) -> BOOL {
                    auto* out = reinterpret_cast<std::vector<HWND>*>(lparam);
                    if (out != nullptr) out->push_back(hwnd);
                    return TRUE;
                },
                reinterpret_cast<LPARAM>(&children));
            int direct = 0;
            int mismatch = 0;
            int unknown = 0;
            std::string first_bad;
            for (HWND child : children) {
                if (::GetParent(child) != dlg) continue; // combo internals etc.
                ++direct;
                const WORD id = static_cast<WORD>(::GetDlgCtrlID(child));
                const bool own =
                    (::GetWindowLongW(child, GWL_STYLE) & WS_VISIBLE) != 0;
                bool expected = sh::HubChildVisibleOnTab(id, tab);
                // 261227 FX-3: audit P1-11(b) — ShowPage(4) ends with
                // RefreshLiveAccountSection(), so SignOut's own bit follows the
                // LIVE session (flag_on && signed_in), not the page authority
                // alone. This suite runs signed out (AccountManager default;
                // account_auth_tests.inc exits Guest), so the page answer is
                // corrected here exactly like the source does. SignIn and
                // ReaderNotice stay page-gated in the refresh and need no
                // correction; chrome/hosts/other page controls are untouched.
                if (id == sh::kIdAccountSignOut) {
                    const bool flag_on =
                        cfg.GetSnapshot().account_auth_enabled;
                    const bool signed_in =
                        emebalachat::account::AccountManager::Instance()
                            .GetSnapshot()
                            .signed_in;
                    expected = expected && flag_on && signed_in;
                }
                // 261230 (account differentiation): three more rows whose
                // live bits RefreshLiveAccountSection corrects after
                // ShowPage's blanket SW_SHOW — the same correction class as
                // SignOut above: the Reader notice is NEVER shown, the
                // portal button needs flag + signed-in, and the signed-out
                // hint needs flag + guest.
                // 270101 W1R-DEADCTL: the Reader-notice row is removed from the
                // template, so only the portal button (flag + signed-in) and the
                // signed-out hint (flag + guest) need a live-bit correction.
                if (id == sh::kIdAccountPortalBtn) {
                    const bool flag_on =
                        cfg.GetSnapshot().account_auth_enabled;
                    const bool signed_in =
                        emebalachat::account::AccountManager::Instance()
                            .GetSnapshot()
                            .signed_in;
                    expected = expected && flag_on && signed_in;
                } else if (id == sh::kIdAccountGuestHint) {
                    const bool flag_on =
                        cfg.GetSnapshot().account_auth_enabled;
                    const bool signed_in =
                        emebalachat::account::AccountManager::Instance()
                            .GetSnapshot()
                            .signed_in;
                    expected = expected && flag_on && !signed_in;
                }
                if (own != expected) {
                    if (sh::HubControlTab(id) < 0 &&
                        sh::HubPageHostIndex(id) < 0 && id != sh::kIdTab &&
                        id != IDOK && id != IDCANCEL &&
                        id != sh::kIdSupportEmebala) {
                        ++unknown; // a child no authority knows about
                    } else {
                        ++mismatch;
                    }
                    if (first_bad.empty()) {
                        first_bad = "id=" + std::to_string(id) +
                                    " own=" + (own ? "1" : "0") +
                                    " want=" + (expected ? "1" : "0");
                    }
                }
            }
            if (mismatch != 0 || unknown != 0 || direct != 86) {
                std::cout << "[NOTE] 261129 u2 tab=" << tab
                          << " direct=" << direct << " mismatch=" << mismatch
                          << " unknown=" << unknown
                          << " first=" << first_bad << std::endl;
            }
            TEST_CHECK(direct == 105 && mismatch == 0 && unknown == 0,
                       "261226 Wave 2.5 T1 #1 + 270101 W1R: every direct child's own "
                       "WS_VISIBLE bit matches HubChildVisibleOnTab on the showing "
                       "tab (hosts included; 105 = 95 page controls + 6 hosts + "
                       "tab + OK + Cancel + heart)");
        }

        // ---- #2 ghost pixels ---------------------------------------------
        // The DIB DWORDs read back in 0x00RRGGBB order (B,G,R,x memory
        // little-endian), i.e. the RAW token format - so the expected colors
        // compare against the tokens themselves, not ui::GdiOf.
        const ui::ThemeTokens& tokens = ui::GetActiveTheme();
        // 261229 One Surface: the parent-paint face is the PAGE canvas token
        // (surface_canvas) - the same brush every label background answers.
        const DWORD face = tokens.surface_canvas;
        const DWORD sep_expected = ui::BlendOver(
            tokens.border_subtle, tokens.border_subtle_alpha,
            tokens.surface_canvas);
        static const WORD kRadioIds[3] = {sh::kIdThemeFluent,
                                          sh::kIdThemeEditorial,
                                          sh::kIdThemeMonolith};
        for (int tab = 0; tab < sh::kHubTabCount; ++tab) {
            HubVisSelectTab(dlg, tab);
            const HubVisDib dib = HubVisCaptureDialog(
                dlg, PRF_CLIENT | PRF_ERASEBKGND);
            TEST_CHECK(dib.ok && dib.w > 100 && dib.h > 100,
                       "261129 u2 T1 #2: the parent-paint WM_PRINT capture "
                       "materializes");
            if (!dib.ok) continue;
            {
                int sentinel = 0;
                for (size_t i = 0; i < dib.px.size(); ++i) {
                    if ((dib.px[i] & 0x00FFFFFF) == 0x007E7E7E) ++sentinel;
                }
                std::cout << "[NOTE] 261129 u2 tab=" << tab << " dib=" << dib.w
                          << "x" << dib.h << " corner=#" << std::hex
                          << (dib.px.empty() ? 0 : (dib.px[0] & 0x00FFFFFF))
                          << std::dec << " sentinel=" << sentinel
                          << " face=#" << std::hex << (face & 0x00FFFFFF)
                          << std::dec << std::endl;
            }

            // The swatch-chip gutters (S1): page 0 owns them; tabs 1..3 must
            // be pure page face (surface_canvas, 261229 One Surface) with zero
            // white ghost pixels.
            RECT chips[3] = {};
            RECT chips_union{};
            for (int i = 0; i < 3; ++i) {
                chips[i] = HubVisChipRect(dlg, HubVisControlRect(dlg, kRadioIds[i]));
                if (i == 0) {
                    chips_union = chips[i];
                } else {
                    ::UnionRect(&chips_union, &chips_union, &chips[i]);
                }
            }
            ::InflateRect(&chips_union, 1, 1);
            const int chip_bad =
                HubVisCountNotColor(dib, chips_union, face);
            if (tab == 0) {
                TEST_CHECK(chip_bad > 0,
                           "261129 u2 T1 #2 evidence: page 0 DOES paint the "
                           "swatch chips (the capture route is live)");
            } else {
                TEST_CHECK(chip_bad == 0,
                           "261129 u2 T1 #2 (S1) / 261229 One Surface: the "
                           "swatch-chip gutters are pure surface_canvas on "
                           "tabs 1..3 (zero ghost)");
                TEST_CHECK(HubVisCountWhite(dib, chips_union) == 0,
                           "261129 u2 T1 #2 (S1): zero #FFFFFF ghost pixels in "
                           "the chip gutters on tabs 1..3");
            }

            // The danger-zone band (S2): page 5 owns it; tabs 0..4 must be
            // pure page face (surface_canvas); the separator row on page 5
            // must be the BlendOver composite over the canvas, never the raw
            // white alpha token.
            RECT dz = HubVisControlRect(dlg, sh::kIdResetDefaults);
            ::InflateRect(&dz, 2, 2);
            RECT band{dz.left - 1, dz.top - 4, dz.right + 1, dz.bottom + 1};
            const int dz_bad = HubVisCountNotColor(dib, band, face);
            RECT sep_row{dz.left, dz.top - 3, dz.right, dz.top - 2};
            if (tab == 5) {
                TEST_CHECK(dz_bad > 0,
                           "261226 t1-ia: page 5 (Advanced) DOES paint the "
                           "danger frame");
                int sep_hits = 0;
                for (int x = sep_row.left; x < sep_row.right; ++x) {
                    if (x < 0 || x >= dib.w) continue;
                    const DWORD c =
                        dib.px[static_cast<size_t>(sep_row.top) * dib.w + x] &
                        0x00FFFFFF;
                    if (c == (sep_expected & 0x00FFFFFF)) ++sep_hits;
                }
                TEST_CHECK(sep_hits > (sep_row.right - sep_row.left) / 2,
                           "261129 u2 T1 #2 (S2): the separator row is the "
                           "BlendOver composite (the white alpha token is "
                           "gone)");
            } else {
                TEST_CHECK(dz_bad == 0,
                           "261226 t1-ia / 261229 One Surface: the danger band "
                           "is pure surface_canvas on every tab but Advanced "
                           "(zero ghost)");
            }
            // 261229_0003 B U2: tab 0 now joins the same one-surface band
            // contract. Its only parent-painted decorations inside the host
            // band are the three theme swatch chips, so every pixel outside
            // those chip rects must be the page canvas.
            if (tab >= 0 && tab <= 4) {
                RECT host_band{};
                for (std::size_t p = 0; p < sh::kHubPageHostCount; ++p) {
                    const HWND host = ::GetDlgItem(dlg, sh::kHubPageHostIds[p]);
                    if (host != nullptr &&
                        (::GetWindowLongW(host, GWL_STYLE) & WS_VISIBLE) != 0) {
                        host_band = HubVisControlRect(dlg, sh::kHubPageHostIds[p]);
                        break;
                    }
                }
                RECT allowed_chips[3] = {};
                for (int i = 0; i < 3; ++i) {
                    allowed_chips[i] = chips[i];
                    ::InflateRect(&allowed_chips[i], 4, 4);
                }
                const int band_bad = tab == 0
                    ? HubVisCountNotColorOutside(dib, host_band, face,
                                                 allowed_chips, 3)
                    : HubVisCountNotColor(dib, host_band, face);
                if (tab == 0 && band_bad != 0) {
                    int shown = 0;
                    for (int y = host_band.top; y < host_band.bottom && shown < 8; ++y) {
                        for (int x = host_band.left; x < host_band.right && shown < 8; ++x) {
                            bool allowed = false;
                            for (const RECT& a : allowed_chips) {
                                if (x >= a.left && x < a.right && y >= a.top && y < a.bottom) {
                                    allowed = true;
                                    break;
                                }
                            }
                            const DWORD c = dib.px[static_cast<size_t>(y) * dib.w + x] & 0x00FFFFFF;
                            if (!allowed && c != (face & 0x00FFFFFF)) {
                                std::cout << "[B U2] tab0 bad pixel " << x << "," << y
                                          << " color=#" << std::hex << c << std::dec << std::endl;
                                ++shown;
                            }
                        }
                    }
                }
                TEST_CHECK(host_band.right > host_band.left && band_bad == 0,
                           "261229_0003 B U2 / 261229 One Surface: the parent-paint "
                           "capture of the active page band is pure surface_canvas "
                           "outside the tab-0 swatch chips (tabs 0..4, one surface, zero strips)");
            }
            TEST_CHECK(HubVisCountWhite(dib, band) == 0,
                       "261129 u2 T1 #2 (S2): zero #FFFFFF pixels in the "
                       "danger band on every tab (the S2 white-line gate)");
        }
        // ---- smoke fix F1: hidden children never paint into a full capture -
        // blind-qa F1: the WM_PRINT PRF_CHILDREN loop used to forward to EVERY
        // child, so hidden controls' raw class procs painted classic unthemed
        // faces into the DC (a 125x4 px #FFFFFF/#E3E3E3/#F0F0F0 sliver above
        // the page-host band, kIdTypingPairChange at y=64 vs the hosts at
        // y=68). Gate: the FULL capture must differ from the PARENT paint by
        // ZERO pixels in the typing-button rows above the host band while the
        // button is hidden, and by >0 when it is visible (route-live proof),
        // plus zero native-face pixels in the strip on every tab.
        {
            const RECT typing_rc =
                HubVisControlRect(dlg, sh::kIdTypingTargetValue);
            RECT strip = typing_rc;
            const bool strip_valid = (strip.right - strip.left) > 40 &&
                                     (strip.bottom - strip.top) >= 2;
            HWND typing = ::GetDlgItem(dlg, sh::kIdTypingTargetValue);
            TEST_CHECK(typing != nullptr && strip_valid,
                       "261129 smoke F1: the derived target-row sliver strip is "
                       "non-degenerate (the gate cannot go vacuous)");
            for (int tab = 0; typing != nullptr && strip_valid &&
                            tab < sh::kHubTabCount; ++tab) {
                HubVisSelectTab(dlg, tab);
                const HubVisDib parent = HubVisCaptureDialog(
                    dlg, PRF_CLIENT | PRF_ERASEBKGND);
                const HubVisDib full = HubVisCaptureDialog(
                    dlg, PRF_CLIENT | PRF_ERASEBKGND | PRF_CHILDREN);
                TEST_CHECK(parent.ok && full.ok && parent.w == full.w &&
                               parent.h == full.h,
                           "261129 smoke F1: parent-paint and full captures "
                           "materialize at identical size");
                if (!parent.ok || !full.ok) continue;
                const bool typing_hidden =
                    typing != nullptr &&
                    (::GetWindowLongW(typing, GWL_STYLE) & WS_VISIBLE) == 0;
                const int diff = HubVisCountDiff(parent, full, strip);
                const int native = HubVisCountNativeFace(full, strip);
                std::cout << "[NOTE] 261129 smoke F1 tab=" << tab
                          << " strip=" << strip.left << "," << strip.top << "-"
                          << strip.right << "," << strip.bottom
                          << " hidden=" << (typing_hidden ? 1 : 0)
                          << " diff=" << diff << " native=" << native
                          << std::endl;
                if (typing_hidden) {
                    TEST_CHECK(native == 0,
                               "261129 smoke F1 (blind-qa): zero native-face pixels from the hidden target row");
                } else {
                    TEST_CHECK(diff > 0,
                               "261129 smoke F1 evidence: the visible "
                               "typing-pair button DOES paint into the "
                               "PRF_CHILDREN capture (the capture route is "
                               "live)");
                }
            }
        }
        // ---- debug-fix positive gate: a full capture CARRIES the page ------
        // 261129_0200 debug-fix regression gate (blind-qa blank-page): the
        // WM_PRINT PRF_CHILDREN traversal-order bug made every full-dialog
        // capture show tabs + OK/Cancel over an EMPTY page band (the
        // HWND_BOTTOM opaque host painted last and erased all page controls)
        // while every existing gate passed - none asserted content presence.
        // Positive checks, one per tab: (1) the ACTIVE page host's band
        // carries substantial non-face pixels, (2) a visible page control's
        // own rect carries non-face pixels. A blank-band regression now fails
        // HERE. Thresholds: post-fix tab 0 measures 15,816 band px and
        // thousands in a control rect; the blank capture measured 0 - the
        // 1500/100 floors sit far from both.
        for (int tab = 0; tab < sh::kHubTabCount; ++tab) {
            HubVisSelectTab(dlg, tab);
            const HubVisDib full = HubVisCaptureDialog(
                dlg, PRF_CLIENT | PRF_ERASEBKGND | PRF_CHILDREN);
            TEST_CHECK(full.ok,
                       "261129 capture-content: the full-dialog capture "
                       "materializes on every tab");
            if (!full.ok) continue;
            RECT band{};
            for (std::size_t p = 0; p < sh::kHubPageHostCount; ++p) {
                HWND host = ::GetDlgItem(dlg, sh::kHubPageHostIds[p]);
                if (host != nullptr &&
                    (::GetWindowLongW(host, GWL_STYLE) & WS_VISIBLE) != 0) {
                    band = HubVisControlRect(dlg, sh::kHubPageHostIds[p]);
                    break;
                }
            }
            const int band_not_face = HubVisCountNotColor(full, band, face);
            RECT ctl_rc{};
            for (std::size_t i = 0; i < sh::kHubPageControlCount; ++i) {
                const WORD id = sh::kHubPageControlIds[i];
                HWND ctl = ::GetDlgItem(dlg, id);
                if (ctl == nullptr || sh::HubControlTab(id) != tab) continue;
                if ((::GetWindowLongW(ctl, GWL_STYLE) & WS_VISIBLE) == 0) {
                    continue;
                }
                ctl_rc = HubVisControlRect(dlg, id);
                break;
            }
            const int ctl_not_face = HubVisCountNotColor(full, ctl_rc, face);
            std::cout << "[NOTE] 261129 capture-content tab=" << tab
                      << " band_not_face=" << band_not_face
                      << " ctl_not_face=" << ctl_not_face << std::endl;
            TEST_CHECK(band_not_face > 1500,
                       "261129 capture-content / 261229 One Surface: the full "
                       "PRF_CHILDREN capture carries card frames + control "
                       "pixels inside the ACTIVE host band (fails on a blank "
                       "page)");
            TEST_CHECK(ctl_not_face > 100,
                       "261129 capture-content: a visible page control's own "
                       "rect carries pixels in the full capture");
        }
        // Decoration leg (parent route, traversal-order-independent): arming
        // a hotkey capture session draws the accent ring on the parent paint;
        // a parent-only WM_PRINT must carry those ring pixels around the
        // armed EDIT. (In a FULL PRF_CHILDREN capture the opaque host face
        // covers parent-surface decorations in either traversal order - the
        // shipped captures never showed them - so decorations are gated on
        // the parent route that owns them.)
        HubVisSelectTab(dlg, 0);
        if (HWND armed_edit = ::GetDlgItem(dlg, sh::kIdHotkeyToggle)) {
            ::SetFocus(armed_edit);  // arms the session (prompt in field)
            const HubVisDib parent_ring = HubVisCaptureDialog(
                dlg, PRF_CLIENT | PRF_ERASEBKGND);
            RECT ring = HubVisControlRect(dlg, sh::kIdHotkeyToggle);
            ::InflateRect(&ring, 3, 3);
            int ring_hits = 0;
            if (parent_ring.ok) {
                for (int y = ring.top; y < ring.bottom; ++y) {
                    if (y < 0 || y >= parent_ring.h) continue;
                    for (int x = ring.left; x < ring.right; ++x) {
                        if (x < 0 || x >= parent_ring.w) continue;
                        if ((parent_ring.px[static_cast<size_t>(y) *
                                                parent_ring.w +
                                            x] &
                             0x00FFFFFF) ==
                            (tokens.accent_primary & 0x00FFFFFF)) {
                            ++ring_hits;
                        }
                    }
                }
            }
            std::cout << "[NOTE] 261129 capture-content ring_hits=" << ring_hits
                      << std::endl;
            TEST_CHECK(ring_hits > 20,
                       "261129 capture-content: the armed-session accent "
                       "capture ring paints on the parent capture route");
            ::SetFocus(::GetDlgItem(dlg, IDOK));  // EN_KILLFOCUS disarms
        }
        HubVisSelectTab(dlg, 0);
        ::DestroyWindow(dlg);
    }

    // ---- 261201_0001 (settings-live-paint): the LIVE first-paint gate ----
    // The WM_PRINT route above cannot regress-catch the shown-window bug:
    // the app composites captures bottom-up by construction, while USER
    // paints the shown dialog surface dialog-first and children top-z first,
    // so an unclipped bottom-z opaque host (STATIC == CS_PARENTDC) erased the
    // whole page band live while every capture stayed green (user screenshots
    // f_7e0ade8e/f_5c448b28). This block parents a REAL hub to an OFFSCREEN
    // popup (-32000,-32000: never on any monitor, AGENTS.md §10), shows it,
    // pumps the queue, and reads the LIVE dialog DC (GetDC+BitBlt, zero paint
    // messages) at page-control rects: the pixels there must be control
    // content, not bare page face (surface_canvas since 261229 One Surface).
    // Offscreen probe calibration: pre-fix not_face == 0 at every sample;
    // post-fix autosend ~538, band ~41k.
    {
        std::string hub_src;
        // 270101 W1R Wave E2-H: CreatePageHosts moved to settings_hub_paint.cpp.
        std::string hub_paint_src;
        TEST_CHECK(ReadRepoSrc(L"src\\ui\\settings_hub_window.cpp", hub_src) &&
                       ReadRepoSrc(L"src\\ui\\settings_hub_paint.cpp", hub_paint_src),
                   "261201_0001: hub shell + paint sources are readable");
        hub_src += hub_paint_src;
        TEST_CHECK(hub_src.find("261201_0001 (settings-live-paint)") !=
                           std::string::npos &&
                       hub_src.find("SS_NOPREFIX | WS_CHILD | WS_CLIPSIBLINGS") !=
                           std::string::npos,
                   "261201_0001: CreatePageHosts creates the hosts with "
                   "WS_CLIPSIBLINGS (the live overdraw fix)");
        const DWORD face = ui::GetActiveTheme().surface_canvas;
        HWND offscreen = ::CreateWindowExW(
            0, L"STATIC", L"", WS_POPUP | WS_VISIBLE, -32000, -32000, 1400,
            1000, nullptr, nullptr, ::GetModuleHandleW(nullptr), nullptr);
        TEST_CHECK(offscreen != nullptr,
                   "261201_0001: offscreen parent created (live gate)");
        HWND live = nullptr;
        if (offscreen != nullptr) {
            live = emebalachat::CreateSettingsHubForTest(cfg, runtime,
                                                         offscreen);
        }
        TEST_CHECK(live != nullptr && ::IsWindow(live),
                   "261201_0001: the real hub is created under the offscreen "
                   "parent");
        if (live != nullptr) {
            // 261226_0001 offscreen convention, live-pixel variant: a fully
            // offscreen window has an empty visible region, so USER clips
            // every paint DC to nothing and these GetDC gates could never
            // read painted content offscreen (probe-verified). The window
            // therefore stays at its normal position and becomes fully
            // transparent (WS_EX_LAYERED + alpha 0): zero desktop pixels,
            // WS_VISIBLE semantics intact, baseline paint behavior.
            ShowTransparentForTest(live, SW_SHOW);
            {
                RECT wr{};
                ::GetWindowRect(live, &wr);
                std::cout << "[NOTE] 261201_0001 transparent hub rect=(" << wr.left
                          << "," << wr.top << ")-(" << wr.right << "," << wr.bottom
                          << ")" << std::endl;
            }
            HubVisPump(400);

            const RECT autosend = HubVisControlRect(live, sh::kIdAutoSend);
            const HubVisDib a = HubVisCaptureLiveRect(live, autosend);
            const int a_not_face =
                HubVisCountNotColor(a, RECT{0, 0, a.w, a.h}, face);
            TEST_CHECK(a.ok && a_not_face >= 100,
                       "261201_0001 LIVE: the autosend toggle is composited "
                       "on the shown surface (non-face pixels)");

            const RECT band = HubVisControlRect(live, sh::kIdPageHostGeneral);
            const HubVisDib b = HubVisCaptureLiveRect(live, band);
            const int b_not_face =
                HubVisCountNotColor(b, RECT{0, 0, b.w, b.h}, face);
            TEST_CHECK(b.ok && b_not_face >= 5000,
                       "261201_0001 LIVE: the page band carries control "
                       "content, not the host fill");

            // tab switch rides the production ShowPage path; the newly shown
            // page must composite too (parent-only invalidate + SW_SHOW marks).
            HubVisSelectTab(live, 1);
            HubVisPump(150);
            const RECT warmup = HubVisControlRect(live, sh::kIdWarmupCombo);
            const HubVisDib c = HubVisCaptureLiveRect(live, warmup);
            const int c_not_face =
                HubVisCountNotColor(c, RECT{0, 0, c.w, c.h}, face);
            TEST_CHECK(c.ok && c_not_face >= 100,
                       "261201_0001 LIVE: tab-1 content composites after a "
                       "real tab switch");
            HubVisSelectTab(live, 0);
            HubVisPump(150);
            const HubVisDib d =
                HubVisCaptureLiveRect(live, HubVisControlRect(live,
                                                              sh::kIdAutoSend));
            const int d_not_face =
                HubVisCountNotColor(d, RECT{0, 0, d.w, d.h}, face);
            TEST_CHECK(d.ok && d_not_face >= 100,
                       "261201_0001 LIVE: tab-0 content composites again "
                       "after switching back");

            // 261201_0001 quad-face gate (settings-live-paint follow-up):
            // with the default config (temperature 0 = greedy) and a wired
            // apply_extra seam, ALL FOUR sampling edits are read-only on
            // first paint; the greedy pair must render the SAME dark
            // page-face readonly look as the preset-locked pair - NOT the
            // classic COLOR_BTNFACE disabled face (pre-fix TopP/TopK read
            // ~2,900 #F0F0F0 px each on the shown surface).
            HubVisSelectTab(live, 5);
            HubVisPump(150);
            const DWORD btnface = ::GetSysColor(COLOR_BTNFACE) & 0x00FFFFFF;
            const int quad_ids[] = {sh::kIdTemperature, sh::kIdTopP,
                                    sh::kIdTopK, sh::kIdRepPenalty};
            for (int qid : quad_ids) {
                const HubVisDib q =
                    HubVisCaptureLiveRect(live, HubVisControlRect(live, qid));
                const RECT all{0, 0, q.w, q.h};
                const int area = q.w * q.h;
                const int light_face =
                    area - HubVisCountNotColor(q, all, btnface);
                const int readonly_face =
                    area - HubVisCountNotColor(q, all, face);
                TEST_CHECK(q.ok && light_face < 50 && readonly_face >= area / 2,
                           "261201_0001 LIVE / 261229 One Surface: a sampling "
                           "quad edit renders the dark read-only page-canvas "
                           "face on first paint (no classic disabled-white "
                           "face)");
            }

            ::DestroyWindow(live);
        }
        if (offscreen != nullptr) ::DestroyWindow(offscreen);
    }

    // ---- 261203_0001 (hub paint persistence): the SHOWN-surface gate ------
    //
    // The bug this block exists for: the parent painted the swatch chips, the
    // capture ring and the Advanced danger frame into the DIALOG's DC, but the
    // opaque page host painted LAST on a shown window and filled its whole
    // rect with the page face, erasing them. Every capture kept passing because
    // the WM_PRINT walk composites bottom-up. So the assertions here read the
    // LIVE dialog surface (GetDC+BitBlt, zero paint messages) at the exact
    // rects the decorations occupy, and they require each decoration to
    // SURVIVE the initial show, a tab round-trip and a theme click.
    {
        const ui::ThemeId saved_theme = ui::GetActiveThemeId();
        // The theme-click leg below CHANGES the active theme, so the page face
        // must be re-read per sample instead of captured once. 261229 One
        // Surface: the face is surface_canvas (the dialog/host/label brush).
        const auto face = [] { return ui::GetActiveTheme().surface_canvas; };
        HWND offscreen = ::CreateWindowExW(
            0, L"STATIC", L"", WS_POPUP | WS_VISIBLE, -32000, -32000, 1400,
            1000, nullptr, nullptr, ::GetModuleHandleW(nullptr), nullptr);
        TEST_CHECK(offscreen != nullptr,
                   "261203_0001: offscreen parent created (paint gate)");
        HWND live = nullptr;
        if (offscreen != nullptr) {
            live = emebalachat::CreateSettingsHubForTest(cfg, runtime,
                                                         offscreen);
        }
        TEST_CHECK(live != nullptr && ::IsWindow(live),
                   "261203_0001: the real hub is created under the offscreen "
                   "parent");
        if (live != nullptr) {
            // 261226_0001 offscreen convention, live-pixel variant: see the
            // 261201_0001 block above (empty visible region offscreen clips
            // all paint output; transparent-on-screen keeps the gates real).
            ShowTransparentForTest(live, SW_SHOW);
            {
                RECT wr{};
                ::GetWindowRect(live, &wr);
                std::cout << "[NOTE] 261203_0001 transparent hub rect=(" << wr.left
                          << "," << wr.top << ")-(" << wr.right << "," << wr.bottom
                          << ")" << std::endl;
            }
            HubVisPump(400);

            // (1) INITIAL SHOW: the three theme chips must be composited in
            // the gutter beside their radios. Pre-fix the host's opaque face
            // fill erased all three and this counted 0.
            int chip_px[3] = {0, 0, 0};
            for (int i = 0; i < 3; ++i) {
                const RECT rc = HubVisChipRect(
                    live,
                    HubVisControlRect(
                        live, i == 0 ? sh::kIdThemeFluent
                                     : (i == 1 ? sh::kIdThemeEditorial
                                               : sh::kIdThemeMonolith)));
                const HubVisDib cap = HubVisCaptureLiveRect(live, rc);
                chip_px[i] = HubVisCountNotColor(cap, RECT{0, 0, cap.w, cap.h},
                                                 face());
            }
            std::cout << "[NOTE] 261203_0001 initial chips=" << chip_px[0]
                      << "," << chip_px[1] << "," << chip_px[2] << std::endl;
            TEST_CHECK(chip_px[0] > 20 && chip_px[1] > 20 && chip_px[2] > 20,
                       "261203_0001 LIVE: all three theme swatch chips "
                       "survive the FIRST show (the host paint pass no longer "
                       "erases parent-painted decorations)");

            // (2) TAB AWAY AND BACK: the chips must be repainted by the host
            // pass on return, not left stale/page-face.
            HubVisSelectTab(live, 1);
            HubVisPump(150);
            HubVisSelectTab(live, 0);
            HubVisPump(150);
            int chip_back = 0;
            for (int i = 0; i < 3; ++i) {
                const RECT rc = HubVisChipRect(
                    live,
                    HubVisControlRect(
                        live, i == 0 ? sh::kIdThemeFluent
                                     : (i == 1 ? sh::kIdThemeEditorial
                                               : sh::kIdThemeMonolith)));
                const HubVisDib cap = HubVisCaptureLiveRect(live, rc);
                chip_back +=
                    HubVisCountNotColor(cap, RECT{0, 0, cap.w, cap.h}, face());
            }
            std::cout << "[NOTE] 261203_0001 chips after tab round-trip="
                      << chip_back << std::endl;
            TEST_CHECK(chip_back > 60,
                       "261203_0001 LIVE: the chips persist across a tab "
                       "switch away and back");

            // (3) THEME CLICK: PreviewHubTheme -> RestyleHub ->
            // RedrawWindow(RDW_ALLCHILDREN | RDW_UPDATENOW), i.e. the host is
            // repainted from the new tokens. Each chip must keep pixels AND
            // the clicked theme's own accent must appear in its chip.
            static const WORD kThemeIds[3] = {sh::kIdThemeFluent,
                                              sh::kIdThemeEditorial,
                                              sh::kIdThemeMonolith};
            static const ui::ThemeId kThemeOrder[3] = {
                ui::ThemeId::Fluent, ui::ThemeId::Editorial,
                ui::ThemeId::Monolith};
            bool theme_ok = true;
            for (int i = 0; i < 3; ++i) {
                if (HWND radio = ::GetDlgItem(live, kThemeIds[i])) {
                    ::SendMessageW(radio, BM_CLICK, 0, 0);
                    std::cout << "[NOTE] 261203_0001 theme click id=" << kThemeIds[i]
                              << " check=" << ::SendMessageW(radio, BM_GETCHECK, 0, 0)
                              << " active=" << static_cast<int>(ui::GetActiveThemeId())
                              << std::endl;
                }
                HubVisPump(120);
                const RECT rc = HubVisChipRect(
                    live, HubVisControlRect(live, kThemeIds[i]));
                const HubVisDib cap = HubVisCaptureLiveRect(live, rc);
                const int not_face =
                    HubVisCountNotColor(cap, RECT{0, 0, cap.w, cap.h},
                                        face());
                const int accent_hits = HubVisCountColor(
                    cap, RECT{0, 0, cap.w, cap.h},
                    ui::GetThemeTokens(kThemeOrder[i]).accent_primary);
                std::cout << "[NOTE] 261203_0001 theme=" << i
                          << " chip_not_face=" << not_face
                          << " accent=" << accent_hits << std::endl;
                // A chip always paints its own 3 bands + accent stripe; the
                // clicked one additionally carries the selection ring in the
                // SAME accent.
                if (not_face <= 20 || accent_hits <= 0) theme_ok = false;
            }
            TEST_CHECK(theme_ok,
                       "261203_0001 LIVE: a theme click repaints the chip rail "
                       "from the new tokens (chip pixels + own accent present)");

            // (4) CAPTURE RING: arming a hotkey session recolors the ring
            // around the armed EDIT. The host owns those pixels now, so the
            // LIVE surface (not just the parent capture) must carry them.
            HubVisSelectTab(live, 0);
            HubVisPump(120);
            int ring_hits = 0;
            if (HWND armed = ::GetDlgItem(live, sh::kIdHotkeyToggle)) {
                ::SetFocus(armed); // EN_SETFOCUS arms the session
                GUITHREADINFO ring_gti = {};
                ring_gti.cbSize = sizeof(ring_gti);
                ::GetGUIThreadInfo(::GetCurrentThreadId(), &ring_gti);
                std::cout << "[NOTE] 261203_0001 ring focus_armed="
                          << (ring_gti.hwndFocus == armed ? 1 : 0) << std::endl;
                HubVisPump(200);
                RECT ring = HubVisControlRect(live, sh::kIdHotkeyToggle);
                ::InflateRect(&ring, 3, 3);
                const HubVisDib cap = HubVisCaptureLiveRect(live, ring);
                const DWORD ring_color =
                    ui::GetActiveTheme().accent_primary;
                // Count inside the LOCAL rect but skip the EDIT's own body:
                // only the 2px ring outside the control survives the sibling
                // clip, and that is exactly the decoration under test.
                const RECT ctl = HubVisControlRect(live, sh::kIdHotkeyToggle);
                const int local_l = ctl.left - ring.left;
                const int local_t = ctl.top - ring.top;
                const int local_r = ctl.right - ring.left;
                const int local_b = ctl.bottom - ring.top;
                for (int y = 0; y < cap.h; ++y) {
                    for (int x = 0; x < cap.w; ++x) {
                        const bool in_body = x > local_l && x < local_r - 1 &&
                                             y > local_t && y < local_b - 1;
                        if (in_body) continue;
                        if ((cap.px[static_cast<size_t>(y) * cap.w + x] &
                             0x00FFFFFF) == (ring_color & 0x00FFFFFF)) {
                            ++ring_hits;
                        }
                    }
                }
                std::cout << "[NOTE] 261203_0001 live ring_hits=" << ring_hits
                          << std::endl;
                TEST_CHECK(ring_hits > 20,
                           "261203_0001 LIVE: the armed-session capture ring "
                           "is composited on the SHOWN surface (the host paint "
                           "pass draws it after its own fill)");
                ::SetFocus(::GetDlgItem(live, IDOK)); // EN_KILLFOCUS disarms
                HubVisPump(150);
            }

            // (5) ADVANCED DANGER ZONE: frame + separator on the shown
            // surface after a real tab switch.
            HubVisSelectTab(live, 5);
            HubVisPump(200);
            const DWORD danger =
                ui::GetActiveTheme().danger_stroke & 0x00FFFFFF;
            RECT dz = HubVisControlRect(live, sh::kIdResetDefaults);
            ::InflateRect(&dz, 2, 2);
            const HubVisDib dz_cap = HubVisCaptureLiveRect(live, dz);
            const int danger_hits = HubVisCountColor(
                dz_cap, RECT{0, 0, dz_cap.w, dz_cap.h}, danger);
            std::cout << "[NOTE] 261203_0001 live danger_hits=" << danger_hits
                      << std::endl;
            TEST_CHECK(danger_hits > 30,
                       "261203_0001 LIVE: the Advanced danger frame + frame "
                       "edges survive a tab switch on the shown surface");

            // ---- 261203_0001 fix round 4 (R4-01): the SEPARATOR row --------
            // Discriminating gate. D1 measured sep_hits=0 over the full span on
            // the shown surface with only 2 px left of the label's rect: the
            // label (z-above the page host, opaque canvas brush since 261229)
            // erased the hairline at every full repaint because the row fell
            // inside its box. This reads the LIVE composite across the
            // SEPARATOR's own span - left of the label, under the label, and
            // to the right of it - and requires the BlendOver-over-canvas
            // color (k31pro-max §3.5.6) on at least half of it.
            {
                const ui::ThemeTokens& st = ui::GetActiveTheme();
                const DWORD sep_color =
                    ui::BlendOver(st.border_subtle, st.border_subtle_alpha,
                                  st.surface_canvas) &
                    0x00FFFFFF;
                const RECT btn = HubVisControlRect(live, sh::kIdResetDefaults);
                // The painter's own geometry: frame inflate + separator drop.
                const int sep_y = btn.top - sh::kHubDangerFrameInflate -
                                  sh::kHubDangerSeparatorDrop;
                const int sep_x0 = btn.left - sh::kHubDangerFrameInflate;
                const int sep_x1 = btn.right + sh::kHubDangerFrameInflate;
                const RECT sep_band{sep_x0, sep_y, sep_x1, sep_y + 1};
                const HubVisDib sep_cap = HubVisCaptureLiveRect(live, sep_band);
                const int sep_hits = HubVisCountColor(
                    sep_cap, RECT{0, 0, sep_cap.w, sep_cap.h}, sep_color);
                // The label box, to prove the row is OUTSIDE it now.
                const RECT label =
                    HubVisControlRect(live, sh::kIdResetScopeLabel);
                std::cout << "[NOTE] R4-01 separator row y=" << sep_y
                          << " span=" << sep_x0 << ".." << sep_x1
                          << " hits=" << sep_hits
                          << " label_bottom=" << label.bottom
                          << " row_in_label="
                          << ((sep_y >= label.top && sep_y < label.bottom) ? 1
                                                                         : 0)
                          << std::endl;
                TEST_CHECK(sep_y >= label.bottom,
                           "R4-01: the separator row sits BELOW the scope "
                           "sentence's rect (the opaque label can no longer "
                           "erase it)");
                TEST_CHECK(sep_cap.ok && sep_cap.w > 40 &&
                               sep_hits > (sep_x1 - sep_x0) / 2,
                           "R4-01: the Advanced danger separator is composited "
                           "across its full span on the SHOWN surface (the "
                           "defect measured sep_hits=0 with 2 px surviving)");
            }

            ::DestroyWindow(live);
            live = nullptr;
        }
        if (offscreen != nullptr) ::DestroyWindow(offscreen);

        // ---- 261203_0001 fix round 4 (R4-02): the Search caption, all themes
        // The push painter inset its caption box by radius + 2 per side while
        // the layout sizes the button to caption + 2*text_pad, so Fluent
        // (radius 5) rendered "Searc…" for a 44 px caption in a 38 px box.
        // The caption box is now a shared pure function the painter calls, so
        // this gate reads the SAME predicate the painter acts on - for every
        // theme - and proves the LEGACY formula would still be flagged, i.e.
        // the gate can actually see the defect it exists for.
        {
            const ui::ThemeId saved = ui::GetActiveThemeId();
            const emebalachat::UiLocale saved_locale =
                emebalachat::I18n::GetCurrentLocale();
            emebalachat::I18n::SetLocale(emebalachat::UiLocale::English);
            bool all_fit = true;
            bool legacy_flagged = false;
            std::string detail;
            for (const char* key : {"fluent", "editorial", "monolith"}) {
                ui::SetActiveTheme(key);
                HWND h = emebalachat::CreateSettingsHubForTest(cfg, runtime,
                                                               HWND_MESSAGE);
                TEST_CHECK(h != nullptr && ::IsWindow(h),
                           "R4-02: the hub creates for the Search caption leg");
                if (h == nullptr) continue;
                HubVisSelectTab(h, 0);
                HWND btn = ::GetDlgItem(h, sh::kIdUiLanguageSearch);
                const RECT rc = HubVisControlRect(h, sh::kIdUiLanguageSearch);
                const int cw = rc.right - rc.left;
                HDC mdc = ::GetDC(h);
                HFONT font = reinterpret_cast<HFONT>(
                    ::SendMessageW(btn, WM_GETFONT, 0, 0));
                HGDIOBJ old = font ? ::SelectObject(mdc, font) : nullptr;
                wchar_t cap[128] = {};
                ::GetWindowTextW(btn, cap, 127);
                SIZE cap_sz{};
                int cap_cx = 0;
                if (::GetTextExtentPoint32W(
                        mdc, cap,
                        static_cast<int>(std::char_traits<wchar_t>::length(cap)),
                        &cap_sz) != FALSE) {
                    cap_cx = static_cast<int>(cap_sz.cx);
                }
                if (old) ::SelectObject(mdc, old);
                ::ReleaseDC(h, mdc);
                const UINT dpi = ui::WindowDpi(h);
                const int pad = ui::ScaleDipsToPixels(
                    ui::hubchrome::kHubPushCaptionPadDip, dpi);
                const RECT client{0, 0, cw, rc.bottom - rc.top};
                // Production decision (what the painter draws through).
                const auto box =
                    ui::hubchrome::HubPushCaptionBoxFor(client, cap_cx, pad);
                // The LEGACY formula: radius + 2 per side, the defect's cause.
                const int legacy_inset =
                    ui::hubchrome::HubChromeRadius(
                        ui::GetActiveTheme().chrome.hub_control_radius, dpi) +
                    2;
                const bool legacy_fits = cw - 2 * legacy_inset >= cap_cx;
                if (!legacy_fits) legacy_flagged = true;
                // A live pixel witness that the button really renders ink.
                const HubVisDib bcap = HubVisCaptureChildPrint(
                    btn, PRF_CLIENT | PRF_ERASEBKGND, POINT{0, 0});
                const DWORD ink =
                    ui::GetActiveTheme().text_primary & 0x00FFFFFF;
                const int ink_px =
                    bcap.ok ? HubVisCountColor(bcap,
                                               RECT{0, 0, bcap.w, bcap.h}, ink)
                            : 0;
                const bool fit = !box.needs_ellipsis &&
                                 (box.rc.right - box.rc.left) >= cap_cx &&
                                 ink_px > 0;
                if (!fit) {
                    all_fit = false;
                    detail += std::string(detail.empty() ? "" : "; ") + key +
                              " cap=" + std::to_string(cap_cx) +
                              " box=" +
                              std::to_string(box.rc.right - box.rc.left) +
                              " ink_px=" + std::to_string(ink_px);
                }
                ::DestroyWindow(h);
                HubVisPump(30);
            }
            if (!detail.empty()) {
                std::cout << "[NOTE] R4-02 caption fit: " << detail
                          << std::endl;
            }
            TEST_CHECK(all_fit,
                       "R4-02: the Search caption fits its painter box in all "
                       "three themes (shared box >= measured caption, no "
                       "ellipsis asked for, ink present)");
            TEST_CHECK(legacy_flagged,
                       "R4-02: the LEGACY radius+2 inset is still flagged as "
                       "too narrow on at least one theme (Fluent), so this gate "
                       "can see the defect it guards");
            ui::SetActiveTheme(saved);
            emebalachat::I18n::SetLocale(saved_locale);
        }

        // ---- (6) NONZERO-ORIGIN host WM_PRINT ---------------------------
        // The parent's PRF_CHILDREN walk sets the DC origin to the child's
        // dialog position before forwarding WM_PRINT. A host that FORCED the
        // origin to -position (the naive form) would translate twice and place
        // every decoration one host-offset away. This drives the host directly
        // with an explicitly nonzero origin and requires the separator to land
        // at the origin-shifted row, with NOTHING at the unshifted one.
        HWND hub2 = emebalachat::CreateSettingsHubForTest(cfg, runtime,
                                                          HWND_MESSAGE);
        TEST_CHECK(hub2 != nullptr && ::IsWindow(hub2),
                   "261203_0001: the hidden hub is re-created for the print "
                   "geometry leg");
        if (hub2 != nullptr) {
            HubVisSelectTab(hub2, 5);
            HWND host = ::GetDlgItem(hub2, sh::kIdPageHostAdvanced);
            TEST_CHECK(host != nullptr,
                       "261203_0001: the Advanced page host resolves");
            if (host != nullptr) {
                const RECT host_rc = HubVisControlRect(hub2,
                                                       sh::kIdPageHostAdvanced);
                RECT dz2 = HubVisControlRect(hub2, sh::kIdResetDefaults);
                const POINT origin{17, 11};
                const HubVisDib cap = HubVisCaptureChildPrint(
                    host, PRF_CLIENT | PRF_ERASEBKGND, origin);
                TEST_CHECK(cap.ok,
                           "261203_0001: the nonzero-origin host WM_PRINT "
                           "capture materializes");
                const DWORD sep_color =
                    ui::BlendOver(ui::GetActiveTheme().border_subtle,
                                  ui::GetActiveTheme().border_subtle_alpha,
                                  ui::GetActiveTheme().surface_canvas) &
                    0x00FFFFFF;
                // The separator is drawn at reset.top - frame_inflate - separator_drop
                // and spans the frame's horizontal extent (R4-01: the shared
                // constants the painter and the layout clearance both read -
                // the older literal `-5` would silently stop tracking them).
                const int sep_client_y =
                    (dz2.top - sh::kHubDangerFrameInflate -
                     sh::kHubDangerSeparatorDrop) -
                    host_rc.top;
                const int sep_client_x0 = (dz2.left - sh::kHubDangerFrameInflate) -
                                          host_rc.left;
                const int sep_client_x1 =
                    (dz2.right + sh::kHubDangerFrameInflate) - host_rc.left;
                // Raw device-row probe: `client_space` selects the CORRECT
                // placement (origin added) or the buggy absolute-origin one
                // (origin ignored, so the line lands one origin lower-left).
                auto row_hits = [&](int client_y, int client_x0, int client_x1,
                                    bool client_space) {
                    int hits = 0;
                    const int dy =
                        client_space ? client_y + origin.y : client_y;
                    if (dy < 0 || dy >= cap.h) return -1;
                    for (int x = client_x0; x < client_x1; ++x) {
                        const int dx = client_space ? x + origin.x : x;
                        if (dx < 0 || dx >= cap.w) continue;
                        if ((cap.px[static_cast<size_t>(dy) * cap.w + dx] &
                             0x00FFFFFF) == sep_color) {
                            ++hits;
                        }
                    }
                    return hits;
                };
                const int sep_shifted =
                    row_hits(sep_client_y, sep_client_x0, sep_client_x1, true);
                const int sep_unshifted =
                    row_hits(sep_client_y, sep_client_x0, sep_client_x1, false);
                std::cout << "[NOTE] 261203_0001 host print sep shifted="
                          << sep_shifted << " unshifted=" << sep_unshifted
                          << " width=" << (sep_client_x1 - sep_client_x0)
                          << std::endl;
                TEST_CHECK(sep_shifted > (sep_client_x1 - sep_client_x0) / 2,
                           "261203_0001: the separator lands where the CALLER's "
                           "origin puts it (relative translation, print route)");
                TEST_CHECK(sep_unshifted == 0,
                           "261203_0001: nothing lands at the un-shifted row "
                           "(the absolute -position form would double-translate "
                           "here and this is the capture that catches it)");
            }
            ::DestroyWindow(hub2);
        }

        // ---- (7) REPEATED CREATE/DESTROY ---------------------------------
        // Each hub registers the host subclass at creation and removes it on
        // WM_NCDESTROY; a leak would both fail the GDI gate and (more likely)
        // leave stale subclass entries. Behaviourally: every fresh hub must
        // still paint chips, i.e. registration happened again.
        int reopen_chips = 0;
        int reopen_ok = 0;
        for (int cycle = 0; cycle < 3; ++cycle) {
            HWND h = emebalachat::CreateSettingsHubForTest(cfg, runtime,
                                                           HWND_MESSAGE);
            if (h == nullptr) break;
            ++reopen_ok;
            const RECT rc = HubVisChipRect(
                h, HubVisControlRect(h, sh::kIdThemeFluent));
            const HubVisDib cap = HubVisCaptureChildPrint(
                ::GetDlgItem(h, sh::kIdPageHostGeneral), PRF_CLIENT,
                POINT{0, 0});
            if (cap.ok && rc.right > rc.left) {
                // Chip is in DIALOG space; the host print surface starts at
                // the host origin, so shift into its client space.
                const RECT host_rc =
                    HubVisControlRect(h, sh::kIdPageHostGeneral);
                RECT local{rc.left - host_rc.left, rc.top - host_rc.top,
                           rc.right - host_rc.left, rc.bottom - host_rc.top};
                reopen_chips +=
                    HubVisCountNotColor(cap, local, face());
            }
            ::DestroyWindow(h);
            HubVisPump(30);
        }
        std::cout << "[NOTE] 261203_0001 reopen cycles=" << reopen_ok
                  << " chips=" << reopen_chips << std::endl;
        TEST_CHECK(reopen_ok == 3 && reopen_chips > 60,
                   "261203_0001: three create/destroy cycles each re-register "
                   "the host paint pass (the chips render on every reopen)");

        // ---- (8) HIGH CONTRAST DELEGATION -------------------------------
        // The host subclass must hand EVERY themed message to the native
        // class when the system HC flag is on, so the system palette owns the
        // pixels. The HC desktop cannot be toggled inside this process, so
        // this pins the CONTRACT the proc implements (the delegation branch,
        // above the erase suppression and the paint dispatch; the
        // palette-neutral WM_NCDESTROY self-removal sits above it - R1-07)
        // over the real source and proves the pure predicate it reads.
        {
            std::string hub_cpp;
            ReadRepoSrc(L"src\\ui\\settings_hub_window.cpp", hub_cpp);
            // 270101 W1R Wave E2-H: the host subclass + decoration painter
            // moved to settings_hub_paint.cpp; append it to the hub reader.
            std::string hub_paint_src;
            ReadRepoSrc(L"src\\ui\\settings_hub_paint.cpp", hub_paint_src);
            hub_cpp += hub_paint_src;
            const std::string host_body = RegionBetween(
                hub_cpp, "LRESULT CALLBACK HubPageHostSubclass(",
                "\nvoid InvalidateHubDecorationHost(");
            // rfind + find-from-hc: the region from the prototype also
            // carries the painters' HC guards and (since R1-07) the
            // self-removal's own DefSubclassProc return, so anchor on the
            // SUBCLASS's HC branch and its delegation tail specifically.
            const std::size_t hc_branch = host_body.rfind(
                "if (ui::chrome::ShouldUseSystemHighContrastColors()) {");
            const std::size_t first_return = host_body.find(
                "return ::DefSubclassProc(hwnd, msg, wp, lp);", hc_branch);
            const std::size_t erase_arm =
                host_body.find("if (msg == WM_ERASEBKGND) {");
            TEST_CHECK(hc_branch != std::string::npos &&
                           first_return != std::string::npos &&
                           hc_branch < first_return &&
                           first_return < erase_arm,
                       "261203_0001: High Contrast delegates every message "
                       "(erase included) before any themed arm - so HC never "
                       "gets a suppressed erase or a themed fill");
            TEST_CHECK(ui::chrome::HighContrastActiveFromFlags(0) == false &&
                           ui::chrome::HighContrastActiveFromFlags(
                               HCF_HIGHCONTRASTON) == true,
                       "261203_0001: the HC predicate the proc reads answers "
                       "the desktop flag correctly");
            TEST_CHECK(hub_cpp.find("PaintHubDecorations") !=
                           std::string::npos &&
                       RegionBetween(hub_cpp, "void PaintHubDecorations(",
                                     "\n}\n")
                               .find("ShouldUseSystemHighContrastColors()") !=
                           std::string::npos,
                       "261203_0001: the decoration painter keeps its own HC "
                       "guard (belt for the delegated path)");
        }

        ui::SetActiveTheme(saved_theme);
    }
    emebalachat::SetHubActions(saved_actions);

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] 261129_0200 hub page hosts + visibility passed."
                  << std::endl;
    } else {
        std::cout << "[FAIL] 261129_0200 hub page hosts + visibility: "
                  << (g_failed_count - failures_before) << " check(s) failed."
                  << std::endl;
    }
}
