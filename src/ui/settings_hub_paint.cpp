// V10F UX-2 (261122_0002 P3-C3): the settings hub window paint module.
// 270101 W1R Wave E2-H (option B): this TU is the VERBATIM home of the
// settings-hub paint regions that used to live in settings_hub_window.cpp:
// the runtime page hosts (kHubPageHostSubclassId, HubPageHostSubclass and
// CreatePageHosts) and the chrome/cards/painters/measured-layout block
// (HubGdiColor through ApplyHubMeasuredLayout). Nothing is redesigned here:
// same theme tokens, High Contrast gate, RTL mirroring, GDI holders, measured
// layout planners, paint order and pixel output. The shell keeps SECTION A,
// the control helpers, the tab strip, WndProc, the apply path and the entry
// points; the hub TUs share only what settings_hub_internal.hpp declares.
// Two tiny teardown bridges (ResetHubHeaderFonts / ResetHubCardResources) let
// the shell's WM_DESTROY keep its verbatim ordering while the two GDI holders
// stay file-local to this TU.

#include "settings_hub_window.hpp"
#include "settings_hub_internal.hpp"

#include "diag_logger.hpp"  // 270102 E4-A: canonical Emebala_common header
#include "theme.hpp" // ui::SetActiveTheme / GetThemeTokens / BlendOver (paint)
#include "dpi.hpp" // 261129_0200 (Proposal B unit 2): ui::WindowDpi / ScaleDipsToPixels
#include "window_chrome.hpp" // 261128_0001: shared fail-soft dark dialog chrome
#include "settings_hub_chrome.hpp" // 261129_0200 (Proposal B unit 3): the
                   // hub chrome subclass stack (banner fill/ink + radius)

#include <algorithm> // std::max
#include <cmath>     // 261227 3B: std::cos / std::sin (sampling lock shackle)
#include <string>
#include <string_view>

#include <commctrl.h> // SetWindowSubclass / RemoveWindowSubclass / DefSubclassProc

namespace emebalachat {
namespace settings_hub {
namespace {

// 261203_0001 (hub paint persistence): the host paint subclass, defined after
// PaintHubDecorations (it borrows that pass). Declared here because
// CreatePageHosts registers it on every host it materializes. The id is the
// SetWindowSubclass/RemoveWindowSubclass match key - the ref data stays 0, so
// removal can never miss the way the chrome stack's danger/radio refs once
// did (settings_hub_chrome.hpp R2-10).
constexpr UINT_PTR kHubPageHostSubclassId = 1;
LRESULT CALLBACK HubPageHostSubclass(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp,
                                     UINT_PTR uid, DWORD_PTR ref);

} // namespace

// 261129_0200 (Proposal B unit 2, ADR-2), extended to SIX by 261226_0001
// T1-IA: the RUNTIME page backdrop hosts - one opaque card surface per page,
// created right after the tab
// strip (so the ApplyHubChrome tree walk below covers them) and pushed to
// the BOTTOM of the z-order, behind every template control. NO reparenting:
// the page controls stay direct children of the dialog (IsDialogMessageW tab
// order walks direct children only; GetDlgItem pins resolve template
// children; the template byte pins stay at 79 items). Visibility is ShowPage's
// alone - the hosts are created WITHOUT WS_VISIBLE. The rect is the shared
// page content band (kHubPageBandDlu: x 8..452, y 36..292 DLU on the 460 x 320
// surface) through the dialog's own metric.
// 261201_0001 (settings-live-paint): WS_CLIPSIBLINGS is MANDATORY on the
// hosts. STATIC carries CS_PARENTDC, so without it each host erases onto the
// parent dialog's single client surface UNCLIPPED by the sibling controls
// above it; USER dispatches the paint cycle top-z first, so the bottom-z
// host paints LAST and its opaque page-face fill overdraws the entire
// page band on the SHOWN window (headless WM_PRINT walks were fixed
// bottom-up in 05a263c, which is why captures were green while the live
// window was blank). Offscreen probe-verified (docs/261201_0001_session_
// settings-live-paint/debug-report.md): with the flag, USER clips the host's
// output against the controls and the band paints; without it, 0 non-card px.
void CreatePageHosts(HWND dlg) {
    RECT rc = kHubPageBandDlu;
    ::MapDialogRect(dlg, &rc);
    for (std::size_t p = 0; p < kHubPageHostCount; ++p) {
        HWND host = ::CreateWindowExW(
            0, L"STATIC", L"", SS_NOPREFIX | WS_CHILD | WS_CLIPSIBLINGS,
            rc.left, rc.top,
            rc.right - rc.left, rc.bottom - rc.top, dlg,
            reinterpret_cast<HMENU>(static_cast<INT_PTR>(kHubPageHostIds[p])),
            ::GetModuleHandleW(nullptr), nullptr);
        if (host == nullptr) {
            DIAG_F("UI/SettingsHub/015: page host %zu creation failed (GLE %lu)\n",
                   p, ::GetLastError());
            continue;
        }
        if (HFONT font = reinterpret_cast<HFONT>(
                ::SendMessageW(dlg, WM_GETFONT, 0, 0))) {
            ::SendMessageW(host, WM_SETFONT, reinterpret_cast<WPARAM>(font),
                           TRUE);
        }
        // Behind the controls: every template child was created first, so a
        // single HWND_BOTTOM pass per host parks the whole host set at the
        // bottom (mutual host order is irrelevant - only one shows at a time).
        ::SetWindowPos(host, HWND_BOTTOM, 0, 0, 0, 0,
                       SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
        // 261203_0001 (hub paint persistence): the host OWNS the card fill and
        // the decorations in ONE paint pass. The parent's own WM_PAINT route
        // (PaintHubDecorations on the dialog DC) is still walked, but the
        // opaque host paints LAST on a shown window, so the swatch chips, the
        // capture ring and the Advanced danger frame it had drawn were
        // overpainted by the host's page-face fill (the swatches vanished
        // on first show; tab switches and theme clicks repainted them back
        // only until the next host cycle). Registration failure is fail-soft:
        // the host keeps its plain face and the parent route is unchanged.
        if (::SetWindowSubclass(host, HubPageHostSubclass,
                                kHubPageHostSubclassId, 0) != TRUE) {
            DIAG_F("UI/SettingsHub/016: page host %zu paint subclass "
                   "registration failed (GLE %lu)\n",
                   p, ::GetLastError());
        }
    }
}

// ---- WM_PAINT decorations: the dialog paints, the controls stay native -----

// ThemeTokens carry 0xRRGGBB; GDI wants 0xBBGGRR.
COLORREF HubGdiColor(UINT32 rgb) {
    return static_cast<COLORREF>(((rgb & 0xFF0000) >> 16) |
                                 (rgb & 0x00FF00) |
                                 ((rgb & 0x0000FF) << 16));
}

// 261128_0001 (chrome wiring): the hub's dark chrome in one place (the
// forward declaration above PreviewHubTheme resolves here). The brush set
// lives in a function-static because HubDialogState is copy-assigned at open
// time (a raw handle member would double-delete); the single-instance hub +
// GUI-thread-only access make that safe. SetColors deletes the previous
// brushes, so a live theme preview recolors the chrome at once.
ui::chrome::DarkDialogBrushes& HubDarkBrushes() {
    static ui::chrome::DarkDialogBrushes brushes;
    return brushes;
}

namespace {

// 261129_0200 (Proposal B unit 4/5, spec §3.2.6): the SECTION headers the
// themed typography applies to - the General theme label, the General hotkey
// header, the Engines warmup + active-engine labels, the Languages "My
// languages" header, and the Advanced sampling header. Every one is a
// LBL|GRP STATIC in the template, so they are exactly the "section" rows and
// no body label is swept up by accident.
// 261209_0001: the pair group headings are body labels, not header-font rows.
// 261227 P1-11: the Features Explain / Account / Telemetry section groups join
// the header set (they are LBL|GRP section rows too, and were rendering in the
// body font while every other section header carried the themed typography).
const WORD kHubHeaderIds[9] = {kIdUiThemeLabel,     kIdHotkeyHeader,
                               kIdWarmupLabel,      kIdActiveEngineLabel,
                               kIdUserLangHeader,   kIdSamplingSection,
                               kIdExplainSection,   kIdAccountSection,
                               kIdTelemetrySection};

// 261229 One Surface: the header-membership test the WM_CTLCOLORSTATIC answer
// reads (the section headers are promoted to text_primary ink - k31pro-max
// §3.4 - on the page brush, never on a fill of their own).
bool HubIsHeaderId(WORD id) {
    for (WORD header : kHubHeaderIds) {
        if (header == id) return true;
    }
    return false;
}

// 261129_0200 (Proposal B unit 4/5, spec §2.1): the section-header typography
// holder. The three themes differentiate their headers by size and weight
// (chrome.header_point_size / header_weight). 261129_0200 fix-r1 (review C8,
// F-04/F-05): the height is derived from the AUTHORED POINT SIZE at the
// window's DPI (points * DPI / 72), not from the dialog font's leading-
// inclusive tmHeight passed as a negative (character) height - the old math
// rendered the headers ~1 leading factor larger than the 9.5/10/8.5pt ladder
// and discarded the DPI input. The face is the theme's own font_ui (the
// token the review found referenced zero times).
//
// Lifecycle rules this holder exists to satisfy (spec §5.1-2, verbatim):
//   * The font is owned HERE, never in HubDialogState - that struct is
//     copy-assigned at open time, so a raw HFONT member would double-free.
//     Same function-static-RAII pattern as HubDarkBrushes above and
//     HubChromeResources in the chrome header.
//   * Apply() creates the NEW font, selects it onto every header control,
//     and only THEN deletes the previous one - so the font a control is
//     using is never the font being freed.
//   * Reset() first restores the DIALOG font on every header, then frees.
//   * WM_DESTROY calls Reset() while the controls still exist, before the
//     chrome subclasses come off (see the WM_DESTROY order).
class HubHeaderFontSet {
public:
    HubHeaderFontSet() = default;
    HubHeaderFontSet(const HubHeaderFontSet&) = delete;
    HubHeaderFontSet& operator=(const HubHeaderFontSet&) = delete;
    ~HubHeaderFontSet() { Release(); }

    // (Re)creates the header font for the active theme at the window's DPI and
    // selects it onto every header control. Returns the number of controls
    // that took it (0 = nothing to do or creation failed: the dialog font
    // stays, which is exactly the pre-fix rendering, so a failure is a
    // no-op rather than a broken dialog).
    int Apply(HWND dlg, const ui::ThemeTokens& t) {
        if (dlg == nullptr) return 0;
        const UINT dpi = ui::WindowDpi(dlg);
        // 261129_0200 fix-r1 (review C8, F-04): the authored point size, in
        // pixels, at the window's DPI. The conversion is the shared pure
        // helper HubHeaderHeightPx, so the 96/144-DPI + face pin in the layout
        // suite drives the exact expression this call evaluates (review R2-8:
        // the round-1 metric had no gate at all).
        const int height_16 =
            settings_hub::HubHeaderHeightPx(t.chrome.header_point_size,
                                            static_cast<int>(dpi));
        if (height_16 <= 0) return 0;
        const int weight = t.chrome.header_weight > 0 ? t.chrome.header_weight : FW_SEMIBOLD;
        HFONT next = ::CreateFontW(
            -height_16, 0, 0, 0, weight, FALSE, FALSE, FALSE,
            DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
            CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, t.font_ui);
        if (next == nullptr) return 0;
        int applied = 0;
        for (WORD id : kHubHeaderIds) {
            if (HWND header = ::GetDlgItem(dlg, id)) {
                ::SendMessageW(header, WM_SETFONT,
                               reinterpret_cast<WPARAM>(next), FALSE);
                ++applied;
            }
        }
        // Apply-then-delete: every control already points at `next`, so the old
        // handle is unreferenced before it is freed.
        if (font_ != nullptr) ::DeleteObject(font_);
        font_ = next;
        return applied;
    }

    // Restores the dialog font on every header, then frees our handle. Safe to
    // call repeatedly and safe on a half-initialized dialog.
    void Reset(HWND dlg) {
        if (dlg != nullptr && font_ != nullptr) {
            HFONT dialog_font =
                reinterpret_cast<HFONT>(::SendMessageW(dlg, WM_GETFONT, 0, 0));
            for (WORD id : kHubHeaderIds) {
                if (HWND header = ::GetDlgItem(dlg, id)) {
                    ::SendMessageW(header, WM_SETFONT,
                                   reinterpret_cast<WPARAM>(dialog_font), FALSE);
                }
            }
        }
        Release();
    }

    HFONT get() const { return font_; }

private:
    void Release() {
        if (font_ != nullptr) {
            ::DeleteObject(font_);
            font_ = nullptr;
        }
    }
    HFONT font_ = nullptr;
};

HubHeaderFontSet& HubHeaderFonts() {
    static HubHeaderFontSet fonts;
    return fonts;
}

// 261129_0200 (Proposal B unit 4/5): the ONE re-style entry point. A theme
// preview, a DPI change, a High Contrast toggle and a WM_THEMECHANGED all move
// the same three things - the header typography, the chrome palette/tree, and
// the painted pixels - so they share this function instead of each doing its
// own partial job (the review's S10 root cause was exactly that kind of drift).
// The header font is re-applied BEFORE the repaint so the paint and the
// measured layout both see the final typography.
//
// 261129_0200 (Proposal B unit 5, re-entrancy guard): `ApplyHubChrome` ->
// `ApplyDarkExplorerThemeTree` -> `SetWindowTheme` makes Windows deliver
// `WM_THEMECHANGED` back to this dialog SYNCHRONOUSLY, from inside the call
// (measured on Win11 26200: the message arrives before SetWindowTheme returns).
// The WM_THEMECHANGED branch re-enters this function, so without a guard the
// chain recurses until the stack overflows (0xC00000FD, deterministic on the
// first real hub). A nested re-style carries no new state - the outer call is
// already applying the newest tokens - so it returns immediately. The flag is
// GUI-thread-only, like every other static in this file, and is restored by an
// RAII guard so an early return can never strand it set.
namespace {
struct HubRestyleGuard {
    bool& flag;
    bool previous;
    explicit HubRestyleGuard(bool& f) : flag(f), previous(f) { flag = true; }
    ~HubRestyleGuard() { flag = previous; }
    HubRestyleGuard(const HubRestyleGuard&) = delete;
    HubRestyleGuard& operator=(const HubRestyleGuard&) = delete;
};
} // namespace

} // namespace

void RestyleHub(HWND dlg, bool relayout) {
    if (g_restyling_hub) {
        return; // a WM_THEMECHANGED raised by our own re-style; outer owns it
    }
    const HubRestyleGuard guard(g_restyling_hub);
    const ui::ThemeTokens& t = ui::GetActiveTheme();
    HubHeaderFonts().Apply(dlg, t);
    ApplyHubChrome(dlg);
    if (relayout) {
        // The header font changes a header's extents; anything the measured
        // layout derives from a header must re-run AFTER the font swap (the
        // unit-2 handoff note). The dialog font itself is unchanged, so this
        // only matters for header-driven rows - cheap and always correct.
        ApplyHubMeasuredLayout(dlg);
    }
    ::RedrawWindow(dlg, nullptr, nullptr,
                   RDW_INVALIDATE | RDW_ERASE | RDW_FRAME | RDW_ALLCHILDREN |
                       RDW_UPDATENOW);
}

// 261129_0200 (Proposal B unit 3): the palette provider the chrome subclass
// stack reads at PAINT time is defined at emebalachat::ui::hubchrome scope in
// SECTION B below (this anonymous namespace cannot open it); the install/
// remove helpers here are its only hub-side callers.

// Installs/removes the chrome subclass stack over every chrome control (the
// tab strip, [확인]/[취소], the page push buttons, checks, radios and the two
// closed combos). Install count MUST equal remove count (the T2 parity gate).
int InstallHubChrome(HWND dlg) {
    int installed = 0;
    if (HWND tab = ::GetDlgItem(dlg, kIdTab)) {
        installed +=
            ui::hubchrome::InstallHubChromeControl(tab, kIdResetDefaults) ? 1
                                                                          : 0;
    }
    const WORD footer[] = {IDOK, IDCANCEL, kIdSupportEmebala};
    for (WORD id : footer) {
        if (HWND c = ::GetDlgItem(dlg, id)) {
            installed +=
                ui::hubchrome::InstallHubChromeControl(c, kIdResetDefaults,
                                                       kIdSupportEmebala)
                    ? 1
                    : 0;
        }
    }
    for (std::size_t i = 0; i < kHubPageControlCount; ++i) {
        if (HWND c = ::GetDlgItem(dlg, kHubPageControlIds[i])) {
            installed +=
                ui::hubchrome::InstallHubChromeControl(c, kIdResetDefaults)
                    ? 1
                    : 0;
        }
    }
    return installed;
}
int RemoveHubChrome(HWND dlg) {
    int removed = 0;
    if (HWND tab = ::GetDlgItem(dlg, kIdTab)) {
        removed += ui::hubchrome::RemoveHubChromeControl(tab) ? 1 : 0;
    }
    const WORD footer[] = {IDOK, IDCANCEL, kIdSupportEmebala};
    for (WORD id : footer) {
        if (HWND c = ::GetDlgItem(dlg, id)) {
            removed += ui::hubchrome::RemoveHubChromeControl(c) ? 1 : 0;
        }
    }
    for (std::size_t i = 0; i < kHubPageControlCount; ++i) {
        if (HWND c = ::GetDlgItem(dlg, kHubPageControlIds[i])) {
            removed += ui::hubchrome::RemoveHubChromeControl(c) ? 1 : 0;
        }
    }
    return removed;
}

namespace {

// ---- 261230: the hub is an OPAQUE window, full stop. ----------------------
// The 261227 3B "opt-in Mica Alt" (tabbed-window system backdrop + full frame
// extension) was removed on the CEO's directive: with the DWM frame extended
// over the whole client, GDI-painted pixels composited against the
// blurred-wallpaper backdrop and produced full-window banding plus desktop
// bleed-through on real screens (headless WM_PRINT captures bypass DWM, which
// is why the pins stayed green). One Surface already made every surface token
// fully opaque; the only translucent layer left was this backdrop, so it is
// gone. The function is kept (and still re-run on every re-style, the High
// Contrast branch and DPI change) so the re-assertion of "no extension, no
// backdrop" can never silently regress.
inline constexpr int kHubBackdropNone = static_cast<int>(DWMSBT_NONE);

// Always reverts: zero frame margins + DWMSBT_NONE. Never extends the frame,
// never applies a system backdrop, regardless of build/composition/personalize
// state (261230).
bool ApplyHubMicaBackdrop(HWND dlg) {
    const MARGINS none{0, 0, 0, 0};
    ::DwmExtendFrameIntoClientArea(dlg, &none);
    ui::chrome::ApplySystemBackdrop(dlg, kHubBackdropNone);
    return false;
}

} // namespace

void ApplyHubChrome(HWND dlg) {
    // 261129_0200 (Proposal B unit 5, spec §5.1-3): a system High Contrast
    // desktop owns EVERY colour decision on this dialog. The chrome subclasses
    // already hand their pixels back (each proc's first branch delegates), but
    // the DWM attributes and the DarkMode_Explorer tree are process/window
    // state that no paint path can undo - so the gate has to be HERE.
    // 261129_0200 fix-r1 (review C5): a LIVE toggle (the hub open while HC
    // turns on) must also UNDO the state applied earlier in the session -
    // revert the dark caption, the explorer tree and the Win11 caption/border
    // COLOURS (both fail-soft), so the switch lands on system colors end to
    // end instead of keeping a themed caption/tree/border under the HC
    // palette.
    // 261129_0200 fix-r2 (review R2-3): attrs 34/35 are the piece that made
    // the "system colors end to end" claim false - DWM keeps them across a
    // repaint and across SetWindowTheme(L""), so the reset is explicit.
    // Fail-soft by construction: the query answering "not active" keeps the
    // themed path, so a refused SPI_GETHIGHCONTRAST never blanks the chrome.
    if (ui::chrome::ShouldUseSystemHighContrastColors()) {
        ui::chrome::ApplyDarkCaption(dlg, false);
        ui::chrome::ResetWin11WindowChromeColors(dlg);
        ui::chrome::RevertDarkExplorerThemeTree(dlg);
        // 261227 3B: a live High Contrast toggle also reverts the opt-in Mica
        // Alt backdrop (margins reset + DWMSBT_NONE, fail-soft).
        ApplyHubMicaBackdrop(dlg);
        return;
    }
    const ui::ThemeTokens& t = ui::GetActiveTheme();
    // 261229 One Surface (k31pro-max §3.5.1): the dialog face brush is the
    // PAGE token (surface_canvas). Dialog face, page-host faces and every
    // label background read this one brush, so a label can never paint a
    // caption-sized strip of a second tone (the CEO's "밑줄" defect).
    HubDarkBrushes().SetColors(HubGdiColor(t.surface_canvas),
                               HubGdiColor(t.surface_elevated),
                               HubGdiColor(t.text_primary),
                               HubGdiColor(t.text_secondary));
    ui::chrome::ApplyDialogDarkChrome(dlg, HubGdiColor(t.surface_canvas),
                                      HubGdiColor(t.border_outer));
    // 261129_0200 (Proposal B unit 3): the per-theme DWM corner rides the
    // chrome style (Fluent ROUND=2 / Editorial ROUNDSMALL=3 / Monolith
    // DONOTROUND=1); fail-soft on Win10 per the shared gate.
    ui::chrome::ApplyWin11WindowChrome(dlg, HubGdiColor(t.surface_canvas),
                                       HubGdiColor(t.border_outer),
                                       t.chrome.dwm_corner_preference);
    // DarkMode_Explorer on the root AND every hwnd child (edits, combos, the
    // runtime tab strip) — the designer's "all children" rule.
    ui::chrome::ApplyDarkExplorerThemeTree(dlg);
    // 261227 3B (audit §4.2): the retired Mica Alt path is reverted on every
    // 261230 re-style so the hub canvas stays opaque across theme, HC and DPI
    // changes; no live build/composition gate can opt back into a backdrop.
    ApplyHubMicaBackdrop(dlg);
}

namespace {

// A control's rect in dialog-client pixels (empty when the control is gone).
RECT HubControlRect(HWND dlg, int id) {
    RECT rc{};
    if (HWND c = ::GetDlgItem(dlg, id)) {
        ::GetWindowRect(c, &rc);
        ::MapWindowPoints(HWND_DESKTOP, dlg, reinterpret_cast<POINT*>(&rc), 2);
    }
    return rc;
}

// 261129_0200 (Proposal B unit 2): the OWN WS_VISIBLE bit (GWL_STYLE), not
// IsWindowVisible. The headless suites drive a HIDDEN hub (AGENTS.md §10),
// where the ancestor-chain answer is always false; the S1/S2 paint guards and
// the visibility sweep need the control's OWN page state (the same bit
// spec §5.2 #1 pins).
bool HubOwnVisible(HWND hwnd) {
    return hwnd != nullptr &&
           (::GetWindowLongW(hwnd, GWL_STYLE) & WS_VISIBLE) != 0;
}

// DLU -> dialog-client px on one axis (MapDialogRect is the dialog-font-aware
// authority; the horizontal and vertical base units differ, hence the split).
int HubDluX(HWND dlg, int v) {
    RECT rc{0, 0, v, 0};
    ::MapDialogRect(dlg, &rc);
    return rc.right;
}
int HubDluY(HWND dlg, int v) {
    RECT rc{0, 0, 0, v};
    ::MapDialogRect(dlg, &rc);
    return rc.bottom;
}

// The live theme swatch rail: one miniature chip (canvas/card/elevated bands
// + an accent stripe) per theme radio, drawn by the DIALOG in its own paint.
// The radios stay native BS_AUTORADIOBUTTON; the chips are pure decoration
// (no UIA nodes), sitting in the gutter the narrowed radios freed.
void DrawThemeSwatchRail(HWND dlg, HDC dc) {
    // S1 (261129_0200 Proposal B unit 2): the guard coexists with the WM_PAINT
    // page dispatch - the chips live in the gutters BESIDE the theme radios,
    // so they may only paint while those radios' own page shows. Reading the
    // hidden radios' coords on another tab was exactly the S1 ghost.
    if (!HubOwnVisible(::GetDlgItem(dlg, kIdThemeFluent))) {
        return;
    }
    // 261129_0200 fix-r1 (review C6): the chip stopped painting at rc.right + 4
    // (which landed on the NEXT radio's glyph) and moved into the reserved
    // gutter.
    // 261129_0200 fix-r2 (review R2-4; p3 R3-1 restates the shipped
    // geometry): the gutter is OUTSIDE this control's client rect, not inside
    // it. The chip is painted by the PARENT while the radio is a separate
    // HWND, so a chip drawn inside rc was destroyed by any radio self-repaint
    // (focus rect, BM_SETCHECK, the subclass's own WS_ERASEBKGND card fill)
    // with nothing invalidating the parent to restore it. The apply shrinks
    // each radio by chip_w + gap (HubThemeRailChipGutter) so this painter can
    // draw the chip in the freed strip: chip.left == rc.right + gap and
    // chip.right == rc.right + gap + chip_w, i.e. strictly clear of every
    // child rect (the HubThemeRailChipRect formula; the selected-theme ring
    // inflates by min(gap, 2) and stays inside the remaining slack). The
    // caption is measured here with the SAME dialog font the planner
    // measures, and the fit check keeps painter and planner from drifting
    // apart.
    if (ui::chrome::ShouldUseSystemHighContrastColors()) {
        return; // themed decoration must not fight the HC palette (C5)
    }
    const ui::ThemeTokens& active = ui::GetActiveTheme();
    static const WORD kThemeRadioIds[3] = {kIdThemeFluent, kIdThemeEditorial,
                                           kIdThemeMonolith};
    RECT chip_dlu{0, 0, 16, 10};
    ::MapDialogRect(dlg, &chip_dlu);
    const int chip_w = chip_dlu.right - chip_dlu.left;
    const int chip_h = chip_dlu.bottom - chip_dlu.top;
    const UINT dpi = ui::WindowDpi(dlg);
    // The same metrics the planner feeds HubThemeRailLayoutFor.
    const int glyph_w = ui::ScaleDipsToPixels(20, dpi);
    const int gap = ui::ScaleDipsToPixels(4, dpi);
    // 261231_P2 FIX-060: under an RTL UI locale the chip is reflected into
    // the control's LEADING (left) gutter instead of the trailing one.
    const bool rtl_decor = HubDecorationsRtl();
    HDC mdc = ::GetDC(dlg);
    for (int i = 0; i < 3; ++i) {
        const RECT rc = HubControlRect(dlg, kThemeRadioIds[i]);
        if (rc.right <= rc.left || rc.bottom <= rc.top) continue;
        // The caption extent in the radio's own (dialog) font.
        int caption_cx = 0;
        if (mdc != nullptr) {
            wchar_t caption[96] = {};
            ::GetWindowTextW(::GetDlgItem(dlg, kThemeRadioIds[i]), caption, 95);
            HGDIOBJ old_font = ::SelectObject(
                mdc, reinterpret_cast<HGDIOBJ>(::SendMessageW(
                         ::GetDlgItem(dlg, kThemeRadioIds[i]), WM_GETFONT, 0,
                         0)));
            SIZE sz{};
            if (caption[0] != L'\0' &&
                ::GetTextExtentPoint32W(
                    mdc, caption,
                    static_cast<int>(std::char_traits<wchar_t>::length(
                        caption)),
                    &sz) != FALSE) {
                caption_cx = static_cast<int>(sz.cx);
            }
            ::SelectObject(mdc, old_font);
        }
        // The chip lives in the strip the apply freed on this control's right
        // edge (one chip plus `gap`), so its left edge is `gap` clear of the
        // radio's right edge - never under the control, and never on the next
        // radio's glyph.
        // Guard: the applied rect must still hold glyph + caption, otherwise
        // the rail cell was clamped and the freed strip is not really there -
        // skip the chip rather than spill it onto the neighbour.
        if (rc.right - rc.left < glyph_w + caption_cx) {
            continue; // clamped cell: keep the caption, skip the decoration
        }
        RECT chip{rc.right + gap,
                  rc.top + ((rc.bottom - rc.top) - chip_h) / 2,
                  rc.right + gap + chip_w,
                  rc.top + ((rc.bottom - rc.top) + chip_h) / 2};
        // 261231_P2 FIX-060: reflect the chip about the radio's own span, so
        // its LTR trailing gutter becomes the RTL leading gutter (gap-clear of
        // rc.left, the exact mirror of the LTR gap-clear-of-rc.right).
        if (rtl_decor) {
            chip = HubMirrorRectInSpan(chip, rc.left, rc.right);
        }
        const ui::ThemeTokens& tokens =
            ui::GetThemeTokens(static_cast<ui::ThemeId>(i));
        const int band = (chip.right - chip.left + 2) / 3;
        const UINT32 fill_colors[3] = {tokens.surface_canvas, tokens.surface_card,
                                       tokens.surface_elevated};
        for (int b = 0; b < 3; ++b) {
            RECT fill{chip.left + b * band, chip.top,
                      b == 2 ? chip.right : chip.left + (b + 1) * band,
                      chip.bottom};
            HBRUSH brush = ::CreateSolidBrush(HubGdiColor(fill_colors[b]));
            ::FillRect(dc, &fill, brush);
            ::DeleteObject(brush);
        }
        RECT stripe{chip.left, chip.bottom - 2, chip.right, chip.bottom};
        HBRUSH brush = ::CreateSolidBrush(HubGdiColor(tokens.accent_primary));
        ::FillRect(dc, &stripe, brush);
        ::DeleteObject(brush);
        if (::IsDlgButtonChecked(dlg, kThemeRadioIds[i]) == BST_CHECKED) {
            // The selected-theme ring inflates the chip by `ring_pad`, which
            // must stay inside the freed gap or it would print on the radio.
            const int ring_pad = gap > 2 ? 2 : gap;
            HPEN pen = ::CreatePen(PS_SOLID, 2, HubGdiColor(active.accent_primary));
            HGDIOBJ old_pen = ::SelectObject(dc, pen);
            HGDIOBJ old_brush = ::SelectObject(dc, ::GetStockObject(HOLLOW_BRUSH));
            ::RoundRect(dc, chip.left - ring_pad, chip.top - ring_pad,
                        chip.right + ring_pad, chip.bottom + ring_pad, 3, 3);
            ::SelectObject(dc, old_brush);
            ::SelectObject(dc, old_pen);
            ::DeleteObject(pen);
        }
    }
    if (mdc != nullptr) ::ReleaseDC(dlg, mdc);
}

// Color+shape chrome the native controls cannot express without owner draw:
// the capture ring (accent while waiting, danger after an invalid commit) and
// the danger-zone frame + separator around [기본값 리셋…]. All colors come
// from the LIVE theme tokens, so a theme preview recolors the chrome at once.
void DrawCaptureAndDangerChrome(HWND dlg, HDC dc, const HubDialogState* st) {
    const ui::ThemeTokens& tokens = ui::GetActiveTheme();
    if (st != nullptr && st->capture_slot >= 0) {
        RECT rc = HubControlRect(dlg, kHotkeyEditIds[st->capture_slot]);
        // The capture ring is General-page chrome: guard on the armed EDIT's
        // own page state (S1 rule), so a capture left armed can never ring a
        // hidden edit from another tab.
        if (rc.right > rc.left &&
            HubOwnVisible(::GetDlgItem(dlg, kHotkeyEditIds[st->capture_slot]))) {
            ::InflateRect(&rc, 2, 2);
            const UINT32 ring =
                st->capture_invalid ? tokens.danger_stroke : tokens.accent_primary;
            HPEN pen = ::CreatePen(PS_SOLID, 2, HubGdiColor(ring));
            HGDIOBJ old_pen = ::SelectObject(dc, pen);
            HGDIOBJ old_brush = ::SelectObject(dc, ::GetStockObject(HOLLOW_BRUSH));
            ::RoundRect(dc, rc.left, rc.top, rc.right, rc.bottom, 4, 4);
            ::SelectObject(dc, old_brush);
            ::SelectObject(dc, old_pen);
            ::DeleteObject(pen);
        }
    }
    // S2 (261129_0200): the danger zone is Advanced-page chrome - guard on
    // the reset button's own page state so the frame + separator can never
    // ghost onto tabs 0..2.
    if (!HubOwnVisible(::GetDlgItem(dlg, kIdResetDefaults))) {
        return;
    }
    RECT dz = HubControlRect(dlg, kIdResetDefaults);
    if (dz.right > dz.left) {
        ::InflateRect(&dz, kHubDangerFrameInflate, kHubDangerFrameInflate);
        HPEN pen = ::CreatePen(PS_SOLID, 1, HubGdiColor(tokens.danger_stroke));
        HGDIOBJ old_pen = ::SelectObject(dc, pen);
        HGDIOBJ old_brush = ::SelectObject(dc, ::GetStockObject(HOLLOW_BRUSH));
        ::RoundRect(dc, dz.left, dz.top, dz.right, dz.bottom, 4, 4);
        // The separator: position+shape coding above the danger zone, so color
        // is never the only signal (the designer's D1 double defense).
        // S2 fix (261129_0200): border_subtle is an ALPHA pair - GDI ignores
        // alpha, so the raw token was a pure #FFFFFF line on Fluent. Composite
        // it over the surface it sits on first (ui::BlendOver, theme.hpp's own
        // rule for GDI consumers).
        // 261203_0001 fix round 4 (R4-01): the drop rides the shared
        // kHubDangerSeparatorDrop, and the Advanced flow above reserves that
        // same reach (+1 px) under the scope sentence - the row the line needs
        // is no longer inside an opaque STATIC, which erased it (337 px
        // parent-only vs 2 px in the full composite).
        // 261229 One Surface (k31pro-max §3.5.6): the separator sits on the
        // page face (surface_canvas) now, so its border_subtle blend rebases
        // card -> canvas (Fluent 0x2E2F33).
        const COLORREF sep_color = HubGdiColor(ui::BlendOver(
            tokens.border_subtle, tokens.border_subtle_alpha,
            tokens.surface_canvas));
        const int sep_y = dz.top - kHubDangerSeparatorDrop;
        HPEN sep_pen = ::CreatePen(PS_SOLID, 1, sep_color);
        ::SelectObject(dc, sep_pen);
        ::MoveToEx(dc, dz.left, sep_y, nullptr);
        ::LineTo(dc, dz.right, sep_y);
        ::SelectObject(dc, old_brush);
        ::SelectObject(dc, old_pen);
        ::DeleteObject(sep_pen);
        ::DeleteObject(pen);
    }
}

// ---------------------------------------------------------------------------
// 261227 3B (audit §4.4 Settings Hub highlights): SECTION CARDS, painted
// INSIDE the page host's own pass (HubPageHostSubclass). 261229 One Surface:
// the cards are framed containers on the one canvas page - the former
// near-text-width callout fills are gone (verdicts/callouts are ink-only).
//   * ZERO new HWNDs: every card/pill/badge is host-painted behind the
//     native controls; kHubItemCount (98) and kHubPageControlCount (95) stay.
//   * PAINT ONLY: no control rect moves, so the 89-locale x 96/144/192-DPI
//     layout sweeps keep exactly the text space they had.
//   * Capture parity: the cards live in the HOST pass (not the dialog WM_PRINT
//     route), so the visibility suite's parent-only ghost capture stays
//     card-free and the live surface shows the grouped pages.
//   * GDI handles live in ONE theme-keyed holder (HubCardResourceSet, the
//     HubChromeResources pattern): a live theme preview recreates the set once
//     and the 20-cycle leak gate sees a constant object count.
// ---------------------------------------------------------------------------

// 261229 One Surface: the section cards are FRAMED containers on the one page
// surface. Every label/STATIC in the hub answers the shared canvas dialog
// brush, so a card may not carry a second fill tone (that is what painted
// caption-sized strips on the page); kSurface = page-canvas fill + the
// surface_card-blended border_subtle hairline (0x34363C Fluent, unchanged);
// kDanger stays the ONE semantic fill exception (danger_fill at 55% over the
// page canvas, k31pro-max §3.1-3.3). The former kElevated card tone is gone:
// surface_elevated is a FIELD face only (edit/combo/push, inside borders).
enum HubCardTone : int {
    kHubCardSurface = 0,
    kHubCardDanger = 1,
};

struct HubCardResourceSet {
    HubCardResourceSet() = default;
    HubCardResourceSet(const HubCardResourceSet&) = delete;
    HubCardResourceSet& operator=(const HubCardResourceSet&) = delete;
    ~HubCardResourceSet() { Reset(); }

    bool Acquire(const ui::ThemeTokens& t) {
        if (valid_ && theme_ == t.id) return true;
        Reset();
        theme_ = t.id;
        canvas_ = ::CreateSolidBrush(HubGdiColor(t.surface_canvas));
        warning_fill_ = ::CreateSolidBrush(HubGdiColor(t.warning_fill));
        danger_fill_ = ::CreateSolidBrush(HubGdiColor(t.danger_fill));
        // 261229 One Surface (k31pro-max §3.5.3): the danger zone is a banner
        // over the PAGE face - the fill comes from HubBannerFill (the single
        // banner-fill authority) at 55% over surface_canvas (Fluent 0x2D1B1F).
        const ui::hubchrome::HubChromePalette pal =
            ui::hubchrome::AcquireHubChromePalette();
        danger_zone_ = ::CreateSolidBrush(HubGdiColor(ui::BlendOver(
            ui::hubchrome::HubBannerFill(pal,
                                         ui::hubchrome::HubBannerKind::kDanger),
            0.55f, t.surface_canvas)));
        accent_ = ::CreateSolidBrush(HubGdiColor(t.accent_primary));
        // Card frame: border_subtle blended over surface_card (unchanged).
        border_card_ = ::CreatePen(
            PS_SOLID, 1,
            HubGdiColor(ui::BlendOver(t.border_subtle, t.border_subtle_alpha,
                                      t.surface_card)));
        // Full-width rules that sit on the page face (footer separator): the
        // border_subtle blend over surface_canvas (Fluent 0x2E2F33).
        border_canvas_ = ::CreatePen(
            PS_SOLID, 1,
            HubGdiColor(ui::BlendOver(t.border_subtle, t.border_subtle_alpha,
                                      t.surface_canvas)));
        border_warning_ = ::CreatePen(PS_SOLID, 1, HubGdiColor(t.warning_stroke));
        border_danger_ = ::CreatePen(PS_SOLID, 1, HubGdiColor(t.danger_stroke));
        border_ready_ = ::CreatePen(PS_SOLID, 1, HubGdiColor(t.state_ready));
        border_strong_ = ::CreatePen(PS_SOLID, 1, HubGdiColor(t.border_strong));
        valid_ = ok();
        return valid_;
    }

    bool ok() const {
        return canvas_ != nullptr && warning_fill_ != nullptr &&
               danger_fill_ != nullptr && danger_zone_ != nullptr &&
               accent_ != nullptr && border_card_ != nullptr &&
               border_canvas_ != nullptr && border_warning_ != nullptr &&
               border_danger_ != nullptr && border_ready_ != nullptr &&
               border_strong_ != nullptr;
    }

    void Reset() {
        HBRUSH* brushes[] = {&canvas_,       &warning_fill_, &danger_fill_,
                             &danger_zone_,  &accent_};
        for (HBRUSH* b : brushes) {
            if (*b != nullptr) ::DeleteObject(*b);
            *b = nullptr;
        }
        HPEN* pens[] = {&border_card_,    &border_canvas_,  &border_warning_,
                        &border_danger_,  &border_ready_,   &border_strong_};
        for (HPEN* p : pens) {
            if (*p != nullptr) ::DeleteObject(*p);
            *p = nullptr;
        }
        valid_ = false;
    }

    bool valid_ = false;
    ui::ThemeId theme_ = ui::ThemeId::Fluent;
    HBRUSH canvas_ = nullptr;
    HBRUSH warning_fill_ = nullptr;
    HBRUSH danger_fill_ = nullptr;
    // BlendOver(HubBannerFill(kDanger), 0.55, surface_canvas)
    HBRUSH danger_zone_ = nullptr;
    HBRUSH accent_ = nullptr;
    HPEN border_card_ = nullptr;
    HPEN border_canvas_ = nullptr;
    HPEN border_warning_ = nullptr;
    HPEN border_danger_ = nullptr;
    HPEN border_ready_ = nullptr;
    HPEN border_strong_ = nullptr;
};

HubCardResourceSet& HubCardResources() {
    static HubCardResourceSet resources;
    return resources;
}

// Semantic callout tones shared by the verdict/callout ink answer (one
// authority with the chrome header's HubChromeBannerKind classifier).
enum HubCalloutKind : int {
    kHubCalloutNone = 0,
    kHubCalloutWarning = 1,
    kHubCalloutDanger = 2,
    kHubCalloutReady = 3,
};

// 261228: the chrome header owns the banner classifier so the root subclass
// and the dialog's WM_CTLCOLORSTATIC fallback cannot drift apart.
HubCalloutKind HubCalloutKindFor(HWND dlg, WORD id) {
    if (HWND ctl = ::GetDlgItem(dlg, id)) {
        switch (ui::hubchrome::HubChromeBannerKind(ctl)) {
        case ui::hubchrome::HubBannerKind::kDanger:
            return kHubCalloutDanger;
        case ui::hubchrome::HubBannerKind::kWarning:
            return kHubCalloutWarning;
        case ui::hubchrome::HubBannerKind::kReady:
            return kHubCalloutReady;
        case ui::hubchrome::HubBannerKind::kNone:
        default:
            return kHubCalloutNone;
        }
    }
    return kHubCalloutNone;
}

} // namespace

// The WM_CTLCOLORSTATIC answer for the controls that are NOT plain labels on
// the page face. 261229 One Surface: a label carries ink, the page carries the
// fill - so every branch answers the SAME canvas brush the shared dialog
// answer uses (never a caption-sized fill of a second tone):
//   * the Advanced danger-zone scope sentence sits on the sole semantic fill
//     exception (danger_zone_, the 55%-over-canvas danger banner),
//   * the nine section headers (kHubHeaderIds) are promoted to text_primary
//     ink on the page brush (k31pro-max §3.4),
//   * verdict/callout captions are colored INK on the page brush
//     (HubBannerInk: state_ready / warning_ink / danger_ink) - no tinted chip.
// Every other control returns nullptr and keeps the shared DarkDialogBrushes
// answer (the canvas dialog brush + text_secondary ink).
HBRUSH HubCustomStaticBrush(HWND dlg, HWND ctl, HDC dc) {
    if (dlg == nullptr || ctl == nullptr) return nullptr;
    const WORD id = static_cast<WORD>(::GetDlgCtrlID(ctl));
    const ui::ThemeTokens& t = ui::GetActiveTheme();
    HubCardResourceSet& res = HubCardResources();
    if (!res.Acquire(t)) return nullptr;
    HBRUSH brush = nullptr;
    COLORREF ink = 0;
    COLORREF bk = HubGdiColor(t.surface_canvas);
    if (id == kIdResetScopeLabel) {
        // The danger-zone card is the ONE semantic fill exception: the scope
        // sentence sits on its 55%-over-canvas danger fill and answers the
        // matching brush (one authority with HubBannerFill(kDanger)).
        const ui::hubchrome::HubChromePalette pal =
            ui::hubchrome::AcquireHubChromePalette();
        brush = res.danger_zone_;
        ink = HubGdiColor(t.danger_ink);
        bk = HubGdiColor(ui::BlendOver(
            ui::hubchrome::HubBannerFill(pal,
                                         ui::hubchrome::HubBannerKind::kDanger),
            0.55f, t.surface_canvas));
    } else if (HubIsHeaderId(id)) {
        brush = res.canvas_;
        ink = HubGdiColor(t.text_primary);
    } else if (id == kIdUiLanguageValue || id == kIdTypingPairValue ||
               id == kIdTypingTargetValue || id == kIdDragPairValue ||
               id == kIdDragTargetValue || id == kIdTelemetryLastSent) {
        brush = res.canvas_;
        ink = HubGdiColor(t.text_primary);
    } else if (id == kIdWarmupDesc || id == kIdUserLangSummary ||
               id == kIdAccountGuestHint ||
               id == kIdTelemetryDescription ||
               id == kIdSystemPromptStatus) {
        brush = res.canvas_;
        ink = HubGdiColor(t.text_dim);
    } else {
        const HubCalloutKind kind = HubCalloutKindFor(dlg, id);
        ui::hubchrome::HubBannerKind banner_kind =
            ui::hubchrome::HubBannerKind::kNone;
        if (kind == kHubCalloutDanger)
            banner_kind = ui::hubchrome::HubBannerKind::kDanger;
        else if (kind == kHubCalloutWarning)
            banner_kind = ui::hubchrome::HubBannerKind::kWarning;
        else if (kind == kHubCalloutReady)
            banner_kind = ui::hubchrome::HubBannerKind::kReady;
        if (banner_kind != ui::hubchrome::HubBannerKind::kNone) {
            const ui::hubchrome::HubChromePalette pal =
                ui::hubchrome::AcquireHubChromePalette();
            brush = res.canvas_;
            ink = HubGdiColor(ui::hubchrome::HubBannerInk(pal, banner_kind));
        }
    }
    if (brush == nullptr) return nullptr;
    if (dc != nullptr) {
        ::SetTextColor(dc, ink);
        ::SetBkColor(dc, bk);
    }
    return brush;
}

namespace {

bool HubUnionControlRect(HWND dlg, const WORD* ids, int count, RECT& out) {
    bool any = false;
    for (int i = 0; i < count; ++i) {
        const RECT r = HubControlRect(dlg, ids[i]);
        if (r.right <= r.left || r.bottom <= r.top) continue;
        if (!any) {
            out = r;
            any = true;
        } else {
            RECT u{};
            if (::UnionRect(&u, &out, &r) != FALSE) out = u;
        }
    }
    return any;
}

// The 16 card membership sets (audit §4.4). The existing kHubHeaderIds section
// headers stay the card titles where a card has one (Appearance & Language's
// theme label, Keyboard Shortcuts, Active Routing, Load Policy, My Languages,
// Sampling, Explain, Account, Telemetry); the remaining cards are framed
// groups (no new StringId: EnumCount stays 467).
const WORD kCardGeneralBehavior[] = {
    kIdAutoSend, kIdBackTranslation, kIdLocalContext, kIdSound, kIdBadge,
    kIdStartWithWindows, kIdDragToTranslate};
const WORD kCardGeneralAppearance[] = {
    kIdUiLanguageLabel, kIdUiLanguageValue, kIdUiLanguageSearch,
    kIdUiThemeLabel, kIdThemeFluent, kIdThemeEditorial, kIdThemeMonolith};
const WORD kCardGeneralShortcuts[] = {
    kIdHotkeyHeader,
    kIdHotkeyToggleLabel, kIdHotkeyToggle, kIdHotkeyToggleMsg,
    kIdHotkeyLangLabel, kIdHotkeyLang, kIdHotkeyLangMsg,
    kIdHotkeyModeLabel, kIdHotkeyMode, kIdHotkeyModeMsg,
    kIdHotkeySelectionLabel, kIdHotkeySelection, kIdHotkeySelectionMsg,
    kIdHotkeyExplainLabel, kIdHotkeyExplain, kIdHotkeyExplainMsg,
    kIdCheatSheet};
const WORD kCardLanguagesPair[] = {
    kIdTypingPairLabel, kIdTypingPairValue, kIdTypingPairChange,
    kIdTypingTargetValue, kIdTypingTargetChange,
    kIdDragPairLabel, kIdDragPairValue, kIdDragPairChange,
    kIdDragTargetValue, kIdDragTargetChange};
const WORD kCardLanguagesUser[] = {
    kIdUserLangHeader, kIdUserLangSummary, kIdUserLangAdd, kIdUserLangManage};
const WORD kCardEnginesLoadPolicy[] = {
    kIdWarmupLabel, kIdWarmupCombo, kIdWarmupDesc};
const WORD kCardEnginesRouting[] = {
    kIdActiveEngineLabel, kIdActiveEngineCombo, kIdCloudFallbackEngines};
const WORD kCardEnginesTools[] = {
    kIdOpenAi, kIdGgufManager, kIdModelDownload, kIdResetDeclared,
    kIdDeclaredSummary};
const WORD kCardFeaturesExplain[] = {
    kIdExplainSection, kIdExplainOnDrag, kIdExplainAllowOpenAiFallback,
    kIdExplainPrivacyNotice};
const WORD kCardFeaturesPrompts[] = {
    kIdSystemPromptEditor, kIdSystemPromptStatus};
const WORD kCardAccountDiagnostics[] = {
    kIdDiagLogEnabled, kIdDiagLogContent, kIdDiagContentWarning};
const WORD kCardAccountAccount[] = {
    kIdAccountSection, kIdAccountStatus, kIdAccountSignIn, kIdAccountSignOut,
    kIdAccountPortalBtn, kIdAccountGuestHint};
const WORD kCardAccountTelemetry[] = {
    kIdTelemetrySection, kIdTelemetryDontShare, kIdTelemetryShare,
    kIdTelemetryDescription, kIdTelemetryPreview, kIdTelemetryLastSent};
const WORD kCardAdvancedSampling[] = {
    kIdSamplingSection, kIdPresetAccurate, kIdPresetNatural, kIdPresetBalanced,
    kIdPresetCustom, kIdTemperatureLabel, kIdTemperature, kIdTopPLabel,
    kIdTopP, kIdTopKLabel, kIdTopK, kIdRepPenaltyLabel, kIdRepPenalty,
    kIdSamplingStatus};
const WORD kCardAdvancedMaintenance[] = {
    kIdOpenConfigFolder, kIdCheckUpdates};
const WORD kCardAdvancedDanger[] = {
    kIdResetScopeLabel, kIdResetDefaults};

#define HUB_CARD_IDS(array) array, static_cast<int>(sizeof(array) / sizeof(array[0]))
struct HubCardDef {
    int page;
    int tone;
    const WORD* ids;
    int id_count;
};
// Ordered per page TOP -> BOTTOM so the overlap clamp can trim the upper card
// when a verbose locale's wrapped label grows into the band below.
const HubCardDef kHubCardDefs[] = {
    {0, kHubCardSurface, HUB_CARD_IDS(kCardGeneralBehavior)},
    {0, kHubCardSurface, HUB_CARD_IDS(kCardGeneralAppearance)},
    {0, kHubCardSurface, HUB_CARD_IDS(kCardGeneralShortcuts)},
    {1, kHubCardSurface, HUB_CARD_IDS(kCardLanguagesPair)},
    {1, kHubCardSurface, HUB_CARD_IDS(kCardLanguagesUser)},
    {2, kHubCardSurface, HUB_CARD_IDS(kCardEnginesLoadPolicy)},
    {2, kHubCardSurface, HUB_CARD_IDS(kCardEnginesRouting)},
    {2, kHubCardSurface, HUB_CARD_IDS(kCardEnginesTools)},
    {3, kHubCardSurface, HUB_CARD_IDS(kCardFeaturesExplain)},
    {3, kHubCardSurface, HUB_CARD_IDS(kCardFeaturesPrompts)},
    {4, kHubCardSurface, HUB_CARD_IDS(kCardAccountDiagnostics)},
    {4, kHubCardSurface, HUB_CARD_IDS(kCardAccountAccount)},
    {4, kHubCardSurface, HUB_CARD_IDS(kCardAccountTelemetry)},
    {5, kHubCardSurface, HUB_CARD_IDS(kCardAdvancedSampling)},
    {5, kHubCardSurface, HUB_CARD_IDS(kCardAdvancedMaintenance)},
    {5, kHubCardDanger, HUB_CARD_IDS(kCardAdvancedDanger)},
};
#undef HUB_CARD_IDS
static_assert(static_cast<int>(sizeof(kHubCardDefs) / sizeof(kHubCardDefs[0])) ==
                  kHubSectionCardCount,
              "261227 3B: the painted section-card map matches the header pin");

struct HubCardPaintRect {
    RECT rc{};
    int tone = kHubCardSurface;
};

// Paints one rounded panel (fill + 1px border). radius_arg is the RoundRect
// ellipse DIAMETER in px (0 -> square Rectangle, Monolith).
void HubPaintRoundPanel(HDC dc, const RECT& rc, int radius_arg, HBRUSH fill,
                        HPEN pen) {
    if (dc == nullptr || rc.right <= rc.left || rc.bottom <= rc.top) return;
    // A null fill means "outline only": select HOLLOW_BRUSH so the DC's
    // current brush (white on a fresh memory DC) can never flood the panel.
    HGDIOBJ old_brush = ::SelectObject(
        dc, fill != nullptr ? static_cast<HGDIOBJ>(fill)
                            : ::GetStockObject(HOLLOW_BRUSH));
    HGDIOBJ old_pen =
        pen != nullptr ? ::SelectObject(dc, pen)
                       : ::SelectObject(dc, ::GetStockObject(NULL_PEN));
    if (radius_arg > 0) {
        ::RoundRect(dc, rc.left, rc.top, rc.right, rc.bottom, radius_arg,
                    radius_arg);
    } else {
        ::Rectangle(dc, rc.left, rc.top, rc.right, rc.bottom);
    }
    if (old_brush != nullptr) ::SelectObject(dc, old_brush);
    if (old_pen != nullptr) ::SelectObject(dc, old_pen);
}

// Plans the active page's cards in dialog-client px from the controls the
// measured layout ALREADY placed (paint only: no rect is moved). Horizontal
// extent is the page band the host owns; vertical extent is the member control
// union + a 2-DIP pad, clamped to the host and de-overlapped top to bottom.
int HubBuildPageCards(HWND dlg, int page, HubCardPaintRect* out, int cap) {
    const UINT dpi = ui::WindowDpi(dlg);
    const int pad_v = ui::ScaleDipsToPixels(2, dpi);
    const int min_gap = 1;
    const RECT host = HubControlRect(dlg, kHubPageHostIds[page]);
    const bool have_host = host.right > host.left && host.bottom > host.top;
    int count = 0;
    for (const HubCardDef& def : kHubCardDefs) {
        if (def.page != page || count >= cap) continue;
        RECT r{};
        if (!HubUnionControlRect(dlg, def.ids, def.id_count, r)) continue;
        r.top -= pad_v;
        r.bottom += pad_v;
        if (have_host) {
            r.left = host.left;
            r.right = host.right;
            if (r.top < host.top) r.top = host.top;
            if (r.bottom > host.bottom) r.bottom = host.bottom;
        } else {
            r.left -= pad_v;
            r.right += pad_v;
        }
        if (r.bottom <= r.top) continue;
        if (count > 0 && r.top < out[count - 1].rc.bottom + min_gap) {
            const int trimmed = r.top - min_gap;
            if (trimmed > out[count - 1].rc.top + 4) {
                out[count - 1].rc.bottom = trimmed;
            } else {
                r.top = out[count - 1].rc.bottom + min_gap;
            }
        }
        if (r.bottom <= r.top) continue;
        out[count].rc = r;
        out[count].tone = def.tone;
        ++count;
    }
    return count;
}

void HubPaintCardFrame(HDC dc, const RECT& rc, int tone,
                       const ui::ThemeTokens& t, UINT dpi,
                       const HubCardResourceSet& res) {
    // 261229 One Surface: a section card is a FRAMED container on the page
    // face. The fill IS the page canvas brush (one brush authority, so no
    // label inside can ever disagree with its container) and the 1px frame is
    // border_subtle blended over surface_card. The danger zone is the one
    // semantic fill exception.
    HBRUSH fill = res.canvas_;
    HPEN pen = res.border_card_;
    if (tone == kHubCardDanger) {
        fill = res.danger_zone_;
        pen = res.border_danger_;
    }
    if (fill == nullptr || pen == nullptr) return;
    const int radius =
        ui::hubchrome::HubChromeRadius(t.chrome.hub_card_radius, dpi) * 2;
    HubPaintRoundPanel(dc, rc, radius, fill, pen);
}

// Active Routing card: the live built-in model status pill (Hy-MT3 1.8B /
// Hy-MT2 1.8B / family-only / Unavailable) in the header row's right gutter.
// Never overlaps the header STATIC: in a locale whose header reaches the
// gutter the pill is skipped (fail-soft, no clipped text).
void PaintHubModelStatusPill(HWND dlg, HDC dc, const HubDialogState* st,
                             const RECT& card, const ui::ThemeTokens& t,
                             UINT dpi, const HubCardResourceSet& res) {
    if (st == nullptr || dc == nullptr) return;
    const BuiltinModelIdentity& id = st->runtime.local_model_identity;
    const std::wstring text = FormatBuiltinModelShortLabel(id);
    if (text.empty()) return;
    // 261229 One Surface: the neutral state rides the page face (NOT
    // surface_elevated - that token is a field face only now).
    HBRUSH fill = res.canvas_;
    HPEN pen = res.border_strong_;
    COLORREF ink = HubGdiColor(t.text_secondary);
    switch (id.status) {
    case BuiltinModelIdentityStatus::kOfficialStemKnown:
        fill = res.canvas_;
        pen = res.border_ready_;
        ink = HubGdiColor(t.state_ready);
        break;
    case BuiltinModelIdentityStatus::kFamilyOnly:
        fill = res.warning_fill_;
        pen = res.border_warning_;
        ink = HubGdiColor(t.warning_ink);
        break;
    case BuiltinModelIdentityStatus::kAbsent:
        fill = res.danger_fill_;
        pen = res.border_danger_;
        ink = HubGdiColor(t.danger_ink);
        break;
    default:
        break;
    }
    if (fill == nullptr || pen == nullptr) return;
    HFONT font = reinterpret_cast<HFONT>(::SendMessageW(dlg, WM_GETFONT, 0, 0));
    HGDIOBJ old_font = font != nullptr ? ::SelectObject(dc, font) : nullptr;
    SIZE sz{};
    if (::GetTextExtentPoint32W(dc, text.c_str(),
                                static_cast<int>(text.size()), &sz) == FALSE) {
        sz.cx = 0;
        sz.cy = 0;
    }
    const int pad_x = ui::ScaleDipsToPixels(6, dpi);
    const int pad_y = ui::ScaleDipsToPixels(2, dpi);
    const int text_w = static_cast<int>(sz.cx);
    const int text_h = static_cast<int>(sz.cy);
    const int pill_w = text_w + 2 * pad_x;
    const int pill_h = (text_h > 0 ? text_h : ui::ScaleDipsToPixels(12, dpi)) +
                       2 * pad_y;
    const RECT hr = HubControlRect(dlg, kIdActiveEngineLabel);
    const bool have_header = hr.right > hr.left && hr.bottom > hr.top;
    const int right = card.right - ui::ScaleDipsToPixels(6, dpi);
    const int left = right - pill_w;
    const int cy = have_header ? (hr.top + hr.bottom) / 2
                               : card.top + pill_h / 2 + ui::ScaleDipsToPixels(3, dpi);
    // 261231_P2 FIX-060: under an RTL UI locale the pill anchors to the
    // card's LEADING gutter (the LTR trailing-edge rect reflected about the
    // card span) and the header-overlap fit test mirrors with it.
    const bool rtl_decor = HubDecorationsRtl();
    const RECT pill_ltr{left, cy - pill_h / 2, right, cy + pill_h / 2};
    const RECT pill = rtl_decor
                          ? HubMirrorRectInSpan(pill_ltr, card.left, card.right)
                          : pill_ltr;
    const int edge_gap = ui::ScaleDipsToPixels(6, dpi);
    const bool fits = !have_header ||
                      (rtl_decor ? pill.right + edge_gap < hr.left
                                 : left > hr.right + edge_gap);
    if (fits && pill.left >= card.left && pill.right <= card.right) {
        HubPaintRoundPanel(dc, pill, pill_h, fill, pen);
        const int old_bk = ::SetBkMode(dc, TRANSPARENT);
        const COLORREF old_ink = ::SetTextColor(dc, ink);
        RECT tr = pill;
        ::DrawTextW(dc, text.c_str(), -1, &tr,
                    DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
        ::SetTextColor(dc, old_ink);
        ::SetBkMode(dc, old_bk);
    }
    if (old_font != nullptr) ::SelectObject(dc, old_font);
}

// Sampling card: lock badge when a named preset OR temperature == 0 pins the
// quad (the same live predicate SyncSamplingGates applies). Icon-only so no
// new StringId is needed; the refusal banner itself is the kIdSamplingStatus
// danger callout above.
void PaintHubSamplingLockBadge(HWND dlg, HDC dc, const HubDialogState* st,
                               const RECT& card, const ui::ThemeTokens& t,
                               UINT dpi, const HubCardResourceSet& res) {
    if (st == nullptr || dc == nullptr) return;
    if (!st->actions.apply_extra) return;
    const int engine_idx = ReadComboIndex(dlg, kIdActiveEngineCombo, 0);
    const std::string_view token = HubEngineTokenAt(engine_idx);
    if (token == "openai" || token == "google") return;
    const bool named = PresetIsNamedReadOnly(SelectedPreset(dlg));
    float temperature = -1.0f;
    const bool greedy =
        ParseHubFloat(ReadEditUtf8(dlg, kIdTemperature), kHubTemperatureMin,
                      kHubTemperatureMax, temperature) &&
        temperature == 0.0f;
    if (!named && !greedy) return;
    if (res.accent_ == nullptr || res.canvas_ == nullptr) return;
    const RECT hr = HubControlRect(dlg, kIdSamplingSection);
    const bool have_header = hr.right > hr.left && hr.bottom > hr.top;
    const int s = ui::ScaleDipsToPixels(14, dpi);
    const int right = card.right - ui::ScaleDipsToPixels(6, dpi);
    const int left = right - s;
    // 261231_P2 FIX-060: under RTL the badge anchors to the card's LEADING
    // gutter (LTR rect reflected about the card span) and the header-overlap
    // skip mirrors with it.
    const bool rtl_decor = HubDecorationsRtl();
    const RECT badge_box = rtl_decor
                               ? HubMirrorRectInSpan(RECT{left, 0, right, s},
                                                     card.left, card.right)
                               : RECT{left, 0, right, s};
    const int draw_left = rtl_decor ? static_cast<int>(badge_box.left) : left;
    const int edge_gap = ui::ScaleDipsToPixels(4, dpi);
    if (have_header &&
        (rtl_decor ? (draw_left + s + edge_gap > hr.left)
                   : (left <= hr.right + edge_gap))) {
        return;
    }
    const int cy = have_header ? (hr.top + hr.bottom) / 2
                               : card.top + s / 2 + ui::ScaleDipsToPixels(3, dpi);
    const int top = cy - s / 2;
    const int stroke = (std::max)(1, s / 7);
    HPEN pen = ::CreatePen(PS_SOLID, stroke, HubGdiColor(t.accent_primary));
    if (pen == nullptr) return;
    HGDIOBJ old_pen = ::SelectObject(dc, pen);
    HGDIOBJ old_brush = ::SelectObject(dc, ::GetStockObject(HOLLOW_BRUSH));
    // Shackle: a 9-point arch polyline (left base -> top -> right base).
    POINT pts[9];
    const double cx = static_cast<double>(draw_left) + s * 0.5;
    const double r = s * 0.26;
    const double base_y = static_cast<double>(top) + s * 0.56;
    for (int i = 0; i < 9; ++i) {
        const double a =
            3.14159265358979323846 * (static_cast<double>(i) / 8.0);
        pts[i].x = static_cast<LONG>(cx - std::cos(a) * r);
        pts[i].y = static_cast<LONG>(base_y - std::sin(a) * r);
    }
    ::Polyline(dc, pts, 9);
    // Body: accent rounded block with a page-face keyhole notch.
    ::SelectObject(dc, res.accent_);
    ::RoundRect(dc, draw_left + static_cast<int>(s * 0.16),
                top + static_cast<int>(s * 0.48),
                draw_left + static_cast<int>(s * 0.84),
                top + static_cast<int>(s * 0.96), s / 4, s / 4);
    HGDIOBJ old_pen2 = ::SelectObject(dc, ::GetStockObject(NULL_PEN));
    ::SelectObject(dc, res.canvas_);
    const int kh = (std::max)(2, s / 8);
    const int kx = draw_left + s / 2;
    const int ky = top + static_cast<int>(s * 0.72);
    ::Ellipse(dc, kx - kh / 2, ky - kh / 2, kx + kh / 2, ky + kh / 2);
    ::SelectObject(dc, old_pen2);
    ::SelectObject(dc, old_brush);
    ::SelectObject(dc, old_pen);
    ::DeleteObject(pen);
}

// The host-pass entry point: framed cards -> status pill / lock badge. Called
// from HubPageHostSubclass AFTER its face fill and BEFORE PaintHubDecorations
// (so the swatch chips / capture ring / danger frame draw on top of the card
// frames). 261229 One Surface: the near-text-width callout frames are gone -
// verdict/callout rows render as colored ink on the page face (answered by
// WM_CTLCOLORSTATIC, never painted as a strip).
void PaintHubSectionCards(HWND host, HDC dc, const HubDialogState* st) {
    if (host == nullptr || dc == nullptr) return;
    HWND dlg = ::GetParent(host);
    if (dlg == nullptr) return;
    const int page =
        HubPageHostIndex(static_cast<WORD>(::GetDlgCtrlID(host)));
    if (page < 0) return;
    const ui::ThemeTokens& t = ui::GetActiveTheme();
    HubCardResourceSet& res = HubCardResources();
    if (!res.Acquire(t)) return;
    const UINT dpi = ui::WindowDpi(dlg);
    HubCardPaintRect cards[kHubSectionCardCount];
    const int count = HubBuildPageCards(dlg, page, cards, kHubSectionCardCount);
    // 261231_P2 FIX-060: the card frames span the host band edge to edge
    // (card.left == host.left, card.right == host.right), so the frame rect is
    // already symmetric; the RTL seam is still applied so the painter follows
    // the same one-path rule as its siblings (a symmetric span mirrors to
    // itself). The pill/badge anchors inside the card mirror in their own
    // painters.
    const bool rtl_decor = HubDecorationsRtl();
    for (int i = 0; i < count; ++i) {
        const RECT frame = rtl_decor
                               ? HubMirrorRectInSpan(cards[i].rc, cards[i].rc.left,
                                                     cards[i].rc.right)
                               : cards[i].rc;
        HubPaintCardFrame(dc, frame, cards[i].tone, t, dpi, res);
    }
    WORD anchor_id = 0;
    if (page == 2) {
        anchor_id = kIdActiveEngineLabel;
    } else if (page == 5) {
        anchor_id = kIdSamplingSection;
    }
    if (anchor_id != 0) {
        const RECT ar = HubControlRect(dlg, anchor_id);
        if (ar.bottom > ar.top) {
            for (int i = 0; i < count; ++i) {
                if (ar.top >= cards[i].rc.top &&
                    ar.bottom <= cards[i].rc.bottom) {
                    if (page == 2) {
                        PaintHubModelStatusPill(dlg, dc, st, cards[i].rc, t,
                                                dpi, res);
                    } else {
                        PaintHubSamplingLockBadge(dlg, dc, st, cards[i].rc, t,
                                                  dpi, res);
                    }
                    break;
                }
            }
        }
    }
}

// 261227 3B (audit §4.4 footer): subtle unsaved-changes dot LEFT of the
// Gumroad heart link. The hub keeps no stored dirty flag; the state derives
// from the SAME fold [확인] runs (FoldHubDraft against the seed layout), so the
// dot can never contradict what Apply would persist (an unparsable field reads
// as unsaved, matching the refused-apply posture).
void DrawHubFooterDirtyDot(HWND dlg, HDC dc, const HubDialogState* st) {
    if (st == nullptr || st->config == nullptr || dc == nullptr) return;
    const HubDraft edited = ReadDraftFromControls(dlg, st->seed);
    const HubApplyPlan plan = FoldHubDraft(edited, st->seed);
    if (!plan.any_change && plan.ok) return;
    const RECT heart = HubControlRect(dlg, kIdSupportEmebala);
    if (heart.right <= heart.left || heart.bottom <= heart.top) return;
    const ui::ThemeTokens& t = ui::GetActiveTheme();
    HubCardResourceSet& res = HubCardResources();
    if (!res.Acquire(t) || res.accent_ == nullptr) return;
    const UINT dpi = ui::WindowDpi(dlg);
    const int dia = (std::max)(4, ui::ScaleDipsToPixels(6, dpi));
    const int gap = ui::ScaleDipsToPixels(6, dpi);
    // 261231_P2 FIX-060: the dot sits on the heart's LEADING side - left of
    // it in LTR, right of it under an RTL UI locale (the LTR centre reflected
    // about the heart's own span).
    const int cx_ltr = static_cast<int>(heart.left) - gap - dia / 2;
    const int cx = HubDecorationsRtl()
                       ? HubMirrorXInSpan(cx_ltr, static_cast<int>(heart.left),
                                          static_cast<int>(heart.right))
                       : cx_ltr;
    const int cy = (heart.top + heart.bottom) / 2;
    HGDIOBJ old_brush = ::SelectObject(dc, res.accent_);
    HGDIOBJ old_pen = ::SelectObject(dc, ::GetStockObject(NULL_PEN));
    ::Ellipse(dc, cx - dia / 2, cy - dia / 2, cx + dia / 2, cy + dia / 2);
    ::SelectObject(dc, old_brush);
    ::SelectObject(dc, old_pen);
}

// 261229 One Surface (k31pro-max §2.2 / §3.1): the footer's only boundary is
// one FULL-WIDTH 1px border_subtle rule over the page canvas (Fluent 0x2E2F33),
// placed in the clear row between the page band and the [확인] row. It spans
// the host band's full width - never a text-width rule - and rides the parent
// route only: the host pass clips to the page band, so the rule can never
// double-draw or be erased by the host's opaque face.
void DrawHubFooterSeparator(HWND dlg, HDC dc) {
    if (dlg == nullptr || dc == nullptr) return;
    const RECT ok = HubControlRect(dlg, IDOK);
    if (ok.right <= ok.left || ok.bottom <= ok.top) return;
    const RECT host = HubControlRect(dlg, kHubPageHostIds[0]);
    if (host.right <= host.left || host.bottom <= host.top) return;
    const int y_top = static_cast<int>(host.bottom);
    const int y_bottom = static_cast<int>(ok.top);
    if (y_bottom - y_top < 3) return; // no clear row between band and buttons
    const ui::ThemeTokens& t = ui::GetActiveTheme();
    HubCardResourceSet& res = HubCardResources();
    if (!res.Acquire(t) || res.border_canvas_ == nullptr) return;
    const int y = y_top + (y_bottom - y_top) / 2;
    // 261231_P2 FIX-060: the rule spans the host band edge to edge; under RTL
    // the endpoints run through the mirror helper so the stroke direction
    // flips with the UI locale (a symmetric span: the pixels are unchanged).
    const bool rtl_decor = HubDecorationsRtl();
    const int seg_left = rtl_decor
                             ? HubMirrorXInSpan(static_cast<int>(host.left),
                                                static_cast<int>(host.left),
                                                static_cast<int>(host.right))
                             : static_cast<int>(host.left);
    const int seg_right = rtl_decor
                              ? HubMirrorXInSpan(static_cast<int>(host.right),
                                                 static_cast<int>(host.left),
                                                 static_cast<int>(host.right))
                              : static_cast<int>(host.right);
    HGDIOBJ old_pen = ::SelectObject(dc, res.border_canvas_);
    ::MoveToEx(dc, seg_left, y, nullptr);
    ::LineTo(dc, seg_right, y);
    if (old_pen != nullptr) ::SelectObject(dc, old_pen);
}

} // namespace

// 261129_0200 (Proposal B unit 2): the parent-painted decoration surface,
// shared by WM_PAINT and WM_PRINTCLIENT so a headless WM_PRINT capture paints
// exactly what a shown window paints (the T1 ghost-pixel gate needs the ACTIVE
// page's chrome and NOTHING from the other pages). The page dispatch reads the
// hosts' own visibility; the draw functions carry their own control-level
// guards (the S1/S2 "guard coexistence" rule).
void PaintHubDecorations(HWND dlg, HDC dc, const HubDialogState* st) {
    // 261129_0200 fix-r1 (review C5): under a High Contrast desktop every
    // themed decoration (capture ring, danger frame, swatch rail) must stay
    // off the surface - the system palette owns those pixels end to end.
    if (ui::chrome::ShouldUseSystemHighContrastColors()) {
        return;
    }
    // 261231_P2 FIX-060: the decoration pass flips its leading-edge geometry
    // under an RTL UI locale. This dispatch owns no coordinates; each painter
    // below reads the same HubDecorationsRtl() seam for its own anchor.
    const bool rtl_decor = HubDecorationsRtl();
    (void)rtl_decor;
    const HWND host_general = ::GetDlgItem(dlg, kIdPageHostGeneral);
    const HWND host_advanced = ::GetDlgItem(dlg, kIdPageHostAdvanced);
    if (HubOwnVisible(host_general)) {
        DrawThemeSwatchRail(dlg, dc); // + its own radio guard
    }
    if (HubOwnVisible(host_general) || HubOwnVisible(host_advanced)) {
        DrawCaptureAndDangerChrome(dlg, dc, st); // + its own edit/reset guards
    }
    // 261229 One Surface: the full-width footer hairline above the button row.
    DrawHubFooterSeparator(dlg, dc);
    // 261227 3B (audit §4.4 footer): the unsaved-changes dot left of the
    // Gumroad heart link. Parent-painted (the host pass clips to the page band
    // so the footer surface is the dialog's own route).
    DrawHubFooterDirtyDot(dlg, dc, st);
}

namespace {

// 261203_0001 (hub paint persistence): the page host's OWN paint pass.
//
// WHY THIS EXISTS: the parent paints the swatch rail, the capture ring and the
// danger frame into the DIALOG's DC, but each host is an OPAQUE STATIC at the
// BOTTOM of the z-order, and USER paints the bottom-most child last. On a
// shown window the host's opaque page-face fill (surface_canvas since 261229)
// therefore lands ON TOP of every decoration the parent just drew in the page
// band. WS_CLIPSIBLINGS clips the
// host against its siblings' RECTANGLES only - the gutter pixels between them
// (where the chips live, by design: chip.left == radio.right + gap) and the
// ring/frame strips around the controls are not covered by any sibling, so
// they were erased. Captures stayed green because the test walk composites
// bottom-up (host first, parent decorations were never overpainted there).
//
// THE FIX: the host paints the framed cards AND the decorations in ONE DC pass,
// so no later fill can erase them, on every route that can produce them:
// first show, tab switch, theme click (RestyleHub's RDW_ALLCHILDREN) and both
// capture walks. The parent route is kept untouched - it still owns the
// non-host surfaces and every existing pin reads it.
//
// COORDINATES (the trap, measured 261203_0001 on a private desktop):
// PaintHubDecorations draws in DIALOG-CLIENT space, while the host DC's
// viewport origin depends on the route it arrived by:
//   * real WM_PAINT: GetViewportOrgEx answers (0,0) - the host's paint DC is
//     host-local (probe: org=(0,0), rcPaint=(0,0,400,300) for a 400x300 host).
//     A client-rect FillRect therefore paints the HOST and never the dialog
//     corner, and (0 - host_pos) is the translation to dialog space.
//   * the parent's WM_PRINT child walk: the DIALOG PROC has ALREADY set the
//     origin to the host's position in dialog-client space (the PRF_CHILDREN
//     arm above; probe: org=(40,30) for a host at dialog (40,30)), so
//     (org - host_pos) is (0,0) - already dialog space.
// Both routes therefore need exactly the same RELATIVE expression, which also
// preserves any transform a caller supplied. Pixel-verified: a decoration at
// dialog (200,150) drawn through this transform lands on that pixel on BOTH
// routes. Forcing the origin to -host_pos (the naive absolute form) would put
// it at twice the offset on the print route and one host-offset away on the
// paint route.
//
// High Contrast delegates EVERY message (erase included) so the system palette
// owns the host pixels end to end, matching the chrome stack's first branch.
// 261203_0001 R1-07: the WM_NCDESTROY self-removal runs ABOVE that branch -
// RemoveWindowSubclass is palette-neutral, so the subclass must not outlive
// its host on ANY desktop palette. The DefSubclassProc tail and the
// kHubPageHostSubclassId match key are unchanged.
LRESULT CALLBACK HubPageHostSubclass(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp,
                                     UINT_PTR /*uid*/, DWORD_PTR /*ref*/) {
    // 261203_0001 R1-07: self-removal FIRST, before the High Contrast
    // delegation. RemoveWindowSubclass is palette-neutral and must run on
    // every desktop palette: the old order sent WM_NCDESTROY straight to
    // DefSubclassProc on an HC system and skipped the removal, so the
    // lifecycle contract held only on the themed path. The id match key
    // (kHubPageHostSubclassId) and the DefSubclassProc tail are unchanged.
    if (msg == WM_NCDESTROY) {
        ::RemoveWindowSubclass(hwnd, HubPageHostSubclass,
                               kHubPageHostSubclassId);
        return ::DefSubclassProc(hwnd, msg, wp, lp);
    }
    if (ui::chrome::ShouldUseSystemHighContrastColors()) {
        return ::DefSubclassProc(hwnd, msg, wp, lp);
    }
    if (msg == WM_ERASEBKGND) {
        // Themed: the paint body below fills the WHOLE client rect, so the
        // classic STATIC erase would only flash the parent brush between the
        // two passes. Suppressed ONLY when that fill can actually happen -
        // a missing brush falls through to the native erase instead of
        // leaving the host unpainted (fail-soft, never a blank band).
        if (HubDarkBrushes().dlg != nullptr) return TRUE;
        return ::DefSubclassProc(hwnd, msg, wp, lp);
    }
    const bool is_paint = msg == WM_PAINT;
    if (!is_paint && msg != WM_PRINTCLIENT && msg != WM_PRINT) {
        return ::DefSubclassProc(hwnd, msg, wp, lp);
    }
    // WM_PRINT honours the caller's flags like the chrome subclasses do: the
    // face answers PRF_ERASEBKGND/PRF_CLIENT, the decorations are content and
    // need PRF_CLIENT (WM_PAINT / WM_PRINTCLIENT always mean "paint the
    // client", so they carry it implicitly).
    DWORD flags = 0;
    if (msg == WM_PRINT) {
        flags = static_cast<DWORD>(lp);
        if ((flags & (PRF_CLIENT | PRF_ERASEBKGND)) == 0) {
            return TRUE; // neither the face nor the content was requested
        }
    }
    PAINTSTRUCT ps{};
    bool began = false;
    HDC dc = reinterpret_cast<HDC>(wp);
    if (is_paint) {
        dc = ::BeginPaint(hwnd, &ps);
        began = true;
    }
    const bool want_decor =
        msg != WM_PRINT || (flags & PRF_CLIENT) != 0;
    if (dc != nullptr) {
        RECT client{};
        if (::GetClientRect(hwnd, &client) != FALSE) {
            // The SAME brush WM_CTLCOLORSTATIC hands the dialog and its labels
            // (surface_canvas since 261229 One Surface), so the host face can
            // never drift from the page its cards and labels sit on.
            HBRUSH face = HubDarkBrushes().dlg;
            if (face != nullptr) ::FillRect(dc, &client, face);
            // Fill FIRST, then translate: the face covers the host rect in the
            // caller's own space, the decorations below are dialog-relative.
            HWND dlg = want_decor ? ::GetParent(hwnd) : nullptr;
            if (dlg != nullptr) {
                const auto* st = reinterpret_cast<const HubDialogState*>(
                    ::GetWindowLongPtrW(dlg, GWLP_USERDATA));
                RECT host_rc{};
                ::GetWindowRect(hwnd, &host_rc);
                ::MapWindowPoints(HWND_DESKTOP, dlg,
                                  reinterpret_cast<POINT*>(&host_rc), 2);
                POINT org{};
                if (::GetViewportOrgEx(dc, &org) != FALSE) {
                    // RELATIVE (measured): the paint DC answers (0,0) for a
                    // host-local surface, the parent's WM_PRINT walk answers
                    // the host's dialog position - subtracting the host
                    // position yields dialog space from EITHER starting point
                    // and preserves a caller-supplied transform.
                    ::SetViewportOrgEx(dc, org.x - host_rc.left,
                                       org.y - host_rc.top, nullptr);
                    // 261227 3B (audit §4.4): the framed section cards, model
                    // status pill and sampling lock badge ride the host's own
                    // pass (dialog-client space, host clip): zero new HWNDs,
                    // and the parent-only capture route stays card-free
                    // (visibility ghost gate).
                    PaintHubSectionCards(hwnd, dc, st);
                    PaintHubDecorations(dlg, dc, st);
                    // 261228: the host owns the capture pulse and refusal glow
                    // after its opaque face, so the valid BeginPaint region
                    // cannot clip them away.
                    ui::hubchrome::HubChromePaintRootOverlays(dlg, dc);
                    ::SetViewportOrgEx(dc, org.x, org.y, nullptr);
                }
                // Origin query failure is fail-soft: the face above still
                // landed, and the parent route still draws the decorations.
            }
        }
    }
    if (began) ::EndPaint(hwnd, &ps);
    return is_paint ? 0 : 1;
}

} // namespace

// 261203_0001 (hub paint persistence): the ACTIVE page host owns the
// decoration pixels now, so every path that changes them must repaint the host
// as well as the dialog. The parent InvalidateRect calls stay (the parent route
// still draws the non-host surfaces and the pre-show state); this adds the
// surface the user actually reads. Never invalidates a hidden host: a hidden
// window receives no WM_PAINT at all, so only the active host's surface can go
// stale - and PaintHubDecorations gates every draw on the hosts' OWN
// visibility (HubOwnVisible), so only the shown page's chrome ever renders.
// There is no activeness check in the paint body; those two facts are what
// make the single-host invalidation correct (261203_0001 R1-05: rationale
// reworded - the old text described a paint-side page gate that no code path
// implements). Repainting the three hidden hosts per keystroke would be pure
// waste.
void InvalidateHubDecorationHost(HWND dlg) {
    HWND tab = ::GetDlgItem(dlg, kIdTab);
    int active = tab != nullptr
                     ? static_cast<int>(::SendMessageW(tab, TCM_GETCURSEL, 0, 0))
                     : 0;
    if (active < 0 || active >= static_cast<int>(kHubPageHostCount)) {
        active = 0;
    }
    if (HWND host = ::GetDlgItem(dlg, kHubPageHostIds[active])) {
        ::InvalidateRect(host, nullptr, FALSE); // the paint body fills
    }
}

namespace {

// One control onto its planned rect (runtime SetWindowPos - the template rows
// stay byte-identical, ADR-3).
void HubSetRect(HWND dlg, int id, const HubRect& r) {
    if (HWND c = ::GetDlgItem(dlg, id)) {
        ::SetWindowPos(c, nullptr, r.x, r.y, r.w, r.h,
                       SWP_NOZORDER | SWP_NOACTIVATE);
    }
}

// A measured caption pair onto its row (two columns while both captions fit,
// full-width stack otherwise - rows BELOW must be laid from the returned
// bottom). Returns the y just below the row.
int HubApplyPairRow(HWND dlg, int id_a, int id_b, int left_cx, int right_cx,
                    int top_y, const HubGeneralMetrics& m) {
    const int row_h = m.line_h + 2 * m.text_pad;
    const HubRowPairLayout row = HubRowPairLayoutFor(
        top_y, left_cx, right_cx, m.glyph_pad, m.page_left, m.col_x,
        m.page_right, row_h, m.row_gap);
    const HubRect ra{row.x0, row.y0, row.w0, row_h};
    const HubRect rb{row.x1, row.y1, row.w1, row_h};
    HubSetRect(dlg, id_a, ra);
    HubSetRect(dlg, id_b, rb);
    return row.bottom;
}

} // namespace

// 261129_0200 (Proposal B unit 2): the measured layout engine - the runtime
// half of the pure planners in the header. Measure once with the DIALOG's own
// font (the DS_SETFONT Segoe UI 9pt the template installs; the openai combo
// precedent), fill HubGeneralMetrics from MapDialogRect anchors +
// ScaleDipsToPixels paddings at the window's CURRENT DPI, plan through the
// pure functions, then SetWindowPos every row. Called from WM_INITDIALOG and
// WM_DPICHANGED - a DPI change re-measures with the rescaled font, so the
// 89-locale x 96/144-DPI gate describes what the window actually lays out.
void ApplyHubMeasuredLayout(HWND dlg) {
    const UINT dpi = ui::WindowDpi(dlg);
    HDC dc = ::GetDC(dlg);
    if (dc == nullptr) return;
    HFONT font = reinterpret_cast<HFONT>(::SendMessageW(dlg, WM_GETFONT, 0, 0));
    HGDIOBJ old_font = font ? ::SelectObject(dc, font) : nullptr;

    const auto measure_cx = [dc](const std::wstring& text) -> int {
        if (text.empty()) return 0;
        SIZE sz{};
        if (!::GetTextExtentPoint32W(dc, text.c_str(),
                                     static_cast<int>(text.size()), &sz)) {
            return 0;
        }
        return static_cast<int>(sz.cx);
    };
    TEXTMETRICW tm = {};
    ::GetTextMetricsW(dc, &tm);
    const int line_h = tm.tmHeight + tm.tmExternalLeading;

    // 261129_0200 fix-r1 (review C8, F-05): the section headers paint in the
    // themed header font, whose extent can exceed the DIALOG font's line
    // height. Measure the header font's own line height (when RestyleHub has
    // created it) so the header controls are sized for the font they
    // actually render in - the first init pass runs before the font exists
    // and falls back to the dialog metric; RestyleHub's relayout re-run then
    // applies the real one.
    int header_line_h = line_h;
    if (HFONT header_font = HubHeaderFonts().get()) {
        HGDIOBJ old_header = ::SelectObject(dc, header_font);
        TEXTMETRICW htm{};
        if (::GetTextMetricsW(dc, &htm)) {
            const int h = htm.tmHeight + htm.tmExternalLeading;
            if (h > header_line_h) header_line_h = h;
        }
        ::SelectObject(dc, old_header);
    }

    // 261129_0200 debug-fix (blind-qa '디자인 테마' clip, LIVE bug): the
    // header STRINGS render in the header font too, so a header's WIDTH must
    // be measured with that font - the dialog-font measure under-sizes the
    // row (Korean '디자인 테마': 63px dialog font vs 75px header font in a
    // 67px row -> STATIC clips the tail on a SHOWN window). First init pass
    // runs before RestyleHub creates the header font (nullptr -> the dialog
    // font, the old behavior); RestyleHub's relayout re-run then applies the
    // real one - the same two-pass contract as header_line_h above.
    const HFONT header_font_for_width = HubHeaderFonts().get();
    const auto measure_cx_font = [dc](const std::wstring& text,
                                      HFONT f) -> int {
        if (text.empty() || f == nullptr) return 0;
        HGDIOBJ prev = ::SelectObject(dc, f);
        SIZE sz{};
        const bool ok = ::GetTextExtentPoint32W(
                            dc, text.c_str(), static_cast<int>(text.size()),
                            &sz) != 0;
        ::SelectObject(dc, prev);
        return ok ? static_cast<int>(sz.cx) : 0;
    };

    HubGeneralMetrics m;
    m.top = HubDluY(dlg, 38);
    m.page_left = HubDluX(dlg, 8);
    m.col_x = HubDluX(dlg, 232);
    m.page_right = HubDluX(dlg, 452);
    m.page_bottom = HubDluY(dlg, 292);
    m.rail_x = HubDluX(dlg, 92);
    m.hotkey_edit_x = HubDluX(dlg, 132);
    m.line_h = line_h;
    m.row_pitch = ui::ScaleDipsToPixels(kHubGeneralRowPitchDip, dpi);
    m.edit_h = HubDluY(dlg, 13);
    m.toggle_cx[0] = measure_cx(I18n::Get(StringId::MenuAutoSend));
    m.toggle_cx[1] = measure_cx(I18n::Get(StringId::MenuBackTranslation));
    m.toggle_cx[2] = measure_cx(I18n::Get(StringId::SettingsLocalContext));
    m.toggle_cx[3] = measure_cx(I18n::Get(StringId::MenuSoundFeedback));
    m.toggle_cx[4] = measure_cx(I18n::Get(StringId::MenuShowBadge));
    m.toggle_cx[5] = measure_cx(I18n::Get(StringId::MenuStartWithWindows));
    m.toggle_cx[6] = measure_cx(I18n::Get(StringId::SettingsDragToTranslate));
    m.lang_label_cx = measure_cx(I18n::Get(StringId::MenuUiLanguage));
    m.lang_value_cx = measure_cx(I18n::Get(StringId::MenuUiLanguageAuto));
    m.lang_button_cx = measure_cx(I18n::Get(StringId::MenuSearchLangs));
    m.theme_label_cx =
        measure_cx_font(I18n::Get(StringId::MenuUiTheme),
                        header_font_for_width != nullptr ? header_font_for_width
                                                         : font);
    m.theme_cx[0] = measure_cx(I18n::Get(StringId::ThemeFluent));
    m.theme_cx[1] = measure_cx(I18n::Get(StringId::ThemeEditorial));
    m.theme_cx[2] = measure_cx(I18n::Get(StringId::ThemeMonolith));
    m.hotkey_label_cx[0] = measure_cx(I18n::Get(StringId::SettingsHotkeyToggle));
    m.hotkey_label_cx[1] = measure_cx(I18n::Get(StringId::SettingsHotkeyLang));
    m.hotkey_label_cx[2] = measure_cx(I18n::Get(StringId::SettingsHotkeyMode));
    m.hotkey_label_cx[3] =
        measure_cx(I18n::Get(StringId::SettingsHotkeySelection));
    m.hotkey_label_cx[4] = measure_cx(HubExplainHotkeyCaption());
    // The inline-verdict column sizes for the WIDEST verdict string (the
    // capture prompt lives in the EDIT; only verdicts render in the STATICs).
    {
        const int invalid_cx =
            measure_cx(I18n::Get(StringId::SettingsHotkeyCaptureInvalid));
        const int success_cx =
            measure_cx(I18n::Get(StringId::SettingsHotkeyCaptureSuccess));
        m.verdict_cx = invalid_cx > success_cx ? invalid_cx : success_cx;
    }
    m.cheat_cx = measure_cx(I18n::Get(StringId::MenuCheatSheet));
    m.glyph_pad = ui::ScaleDipsToPixels(20, dpi);
    m.text_pad = ui::ScaleDipsToPixels(4, dpi);
    m.gap = ui::ScaleDipsToPixels(4, dpi);
    m.row_gap = ui::ScaleDipsToPixels(2, dpi);
    m.group_gap = ui::ScaleDipsToPixels(8, dpi);
    m.section_gap = ui::ScaleDipsToPixels(8, dpi);
    m.chip_w = HubDluX(dlg, 16); // DrawThemeSwatchRail's chip metric
    m.rail_glyph_w = ui::ScaleDipsToPixels(20, dpi);
    m.hotkey_edit_min_w = HubDluX(dlg, 120);

    // ---- General page: the full measured flow (S3 / S8 / S10) -------------
    const HubGeneralPageLayout g = HubGeneralPageLayoutFor(m);
    static const WORD kToggleIds[7] = {
        kIdAutoSend, kIdBackTranslation, kIdLocalContext, kIdSound, kIdBadge,
        kIdStartWithWindows, kIdDragToTranslate};
    // 261129_0200 fix-r1 (review C3): apply the band planner's PER-CELL x/w.
    // The old loop parked every toggle at page_left at the FULL page width,
    // so in the two-column plan the later-created sibling of each pair
    // exactly covered the earlier one (one control of every pair unreachable
    // by mouse). The band layout is the same function the pure gate sweeps.
    const int toggle_button_h = m.line_h + 2 * m.text_pad;
    const HubToggleBandLayout toggle_bands = HubToggleBandLayoutFor(
        m.toggle_cx, m.glyph_pad, m.page_left, m.col_x, m.page_right, m.top,
        toggle_button_h, m.row_gap, m.group_gap, 0);
    for (int i = 0; i < 7; ++i) {
        if (HWND c = ::GetDlgItem(dlg, kToggleIds[i])) {
            ::SetWindowPos(c, nullptr, toggle_bands.x[i], toggle_bands.y[i],
                           toggle_bands.w[i], toggle_button_h,
                           SWP_NOZORDER | SWP_NOACTIVATE);
        }
    }
    HubSetRect(dlg, kIdUiLanguageLabel, g.lang_label);
    HubSetRect(dlg, kIdUiLanguageValue, g.lang_value);
    HubSetRect(dlg, kIdUiLanguageSearch, g.lang_button);
    HubSetRect(dlg, kIdUiThemeLabel, g.theme_label);
    static const WORD kThemeRadioIds[3] = {kIdThemeFluent, kIdThemeEditorial,
                                           kIdThemeMonolith};
    for (int i = 0; i < 3; ++i) {
        HubSetRect(dlg, kThemeRadioIds[i], g.theme_radios[i]);
    }
    HubSetRect(dlg, kIdHotkeyHeader, g.hotkey_header);
    // The headers on the other pages keep their template positions; only
    // their HEIGHT follows the header font so the enlarged type never clips.
    for (WORD header_id : {kIdWarmupLabel, kIdActiveEngineLabel,
                           kIdUserLangHeader, kIdSamplingSection}) {
        if (HWND c = ::GetDlgItem(dlg, header_id)) {
            RECT rc{};
            ::GetWindowRect(c, &rc);
            ::MapWindowPoints(HWND_DESKTOP, dlg, reinterpret_cast<POINT*>(&rc),
                              2);
            ::SetWindowPos(c, nullptr, rc.left, rc.top, rc.right - rc.left,
                           header_line_h, SWP_NOZORDER | SWP_NOACTIVATE);
        }
    }
    // 261227 3B (audit §4.4): the Sampling header is full-width in the
    // template; reserve a right gutter on its row for the painted lock badge
    // (PaintHubSamplingLockBadge). The kHubHeaderIds widen loop below still
    // re-widens the header to its measured caption whenever a verbose locale
    // needs the room - so no text space is lost, and the badge skips when
    // there is no gutter left.
    if (HWND sampling_header = ::GetDlgItem(dlg, kIdSamplingSection)) {
        RECT rc{};
        ::GetWindowRect(sampling_header, &rc);
        ::MapWindowPoints(HWND_DESKTOP, dlg, reinterpret_cast<POINT*>(&rc), 2);
        const int gutter = ui::ScaleDipsToPixels(26, dpi);
        const int want_w = (rc.right - rc.left) - gutter;
        if (want_w > 0) {
            ::SetWindowPos(sampling_header, nullptr, rc.left, rc.top, want_w,
                           rc.bottom - rc.top, SWP_NOZORDER | SWP_NOACTIVATE);
        }
    }
    static const WORD kHotkeyLabelIds[5] = {kIdHotkeyToggleLabel,
                                            kIdHotkeyLangLabel,
                                            kIdHotkeyModeLabel,
                                            kIdHotkeySelectionLabel,
                                            kIdHotkeyExplainLabel};
    for (int i = 0; i < 5; ++i) {
        HubSetRect(dlg, kHotkeyLabelIds[i], g.hotkey_labels[i]);
        HubSetRect(dlg, kHotkeyEditIds[i], g.hotkey_edits[i]);
        HubSetRect(dlg, kHotkeyMsgIds[i], g.hotkey_msgs[i]);
    }
    HubSetRect(dlg, kIdCheatSheet, g.cheat_button);

    const int row_h = m.line_h + 2 * m.text_pad;

    // ---- Engines page: measured combo widths + compacted action rows (S6/S10)
    {
        const int warmup_onuse = measure_cx(I18n::Get(StringId::LoadModeOnUse));
        const int warmup_pre = measure_cx(I18n::Get(StringId::LoadModeWarmup));
        const int warmup_cx = warmup_onuse > warmup_pre ? warmup_onuse : warmup_pre;
        const BuiltinModelIdentity local_id =
            g_live != nullptr ? g_live->runtime.local_model_identity
                              : BuiltinModelIdentity{};
        const int local_base_cx = measure_cx(I18n::Get(StringId::MenuEngineLocal));
        const int local_fmt_cx = measure_cx(emebalachat::FormatLocalEngineMenuLabel(
            I18n::Get(StringId::MenuEngineLocal), local_id));
        const int engine_labels_cx[5] = {
            measure_cx(I18n::Get(StringId::LanguageSearchAutoChip)),
            local_base_cx > local_fmt_cx ? local_base_cx : local_fmt_cx,
            measure_cx(I18n::Get(StringId::MenuEngineGoogle)),
            measure_cx(I18n::Get(StringId::MenuEngineOpenAi)),
            measure_cx(I18n::Get(StringId::MenuEngineUserGguf))};
        int engine_cx = 0;
        for (int i = 0; i < 5; ++i) {
            if (engine_labels_cx[i] > engine_cx) engine_cx = engine_labels_cx[i];
        }
        const int combo_warm = HubFitWidthFor(warmup_cx, m.glyph_pad,
                                              HubDluX(dlg, 240),
                                              m.page_right - m.page_left);
        const int combo_engine = HubFitWidthFor(engine_cx, m.glyph_pad,
                                                HubDluX(dlg, 240),
                                                m.page_right - m.page_left);
        // The two combos keep their template rows (the label/combo/desc stack
        // is already compact after the 261128 gap fix); widths are measured so
        // the S10 combo clipping is gone, and the OPENED list gets the same
        // measured width (the openai dropped-width precedent).
        if (HWND combo = ::GetDlgItem(dlg, kIdWarmupCombo)) {
            RECT rc{};
            ::GetWindowRect(combo, &rc);
            ::SetWindowPos(combo, nullptr, m.page_left, HubDluY(dlg, 52),
                           combo_warm, rc.bottom - rc.top,
                           SWP_NOZORDER | SWP_NOACTIVATE);
            ::SendMessageW(combo, CB_SETDROPPEDWIDTH,
                           static_cast<WPARAM>(combo_warm), 0);
        }
        if (HWND combo = ::GetDlgItem(dlg, kIdActiveEngineCombo)) {
            RECT rc{};
            ::GetWindowRect(combo, &rc);
            ::SetWindowPos(combo, nullptr, m.page_left, HubDluY(dlg, 110),
                           combo_engine, rc.bottom - rc.top,
                           SWP_NOZORDER | SWP_NOACTIVATE);
            ::SendMessageW(combo, CB_SETDROPPEDWIDTH,
                           static_cast<WPARAM>(combo_engine), 0);
        }
        // The four actions + the declared summary flow from the cloud switch:
        // measured pair rows (stacking pushes the rows below), then the
        // summary directly under them (the S6 dead-air reduction).
        const int openai_cx =
            measure_cx(I18n::Get(StringId::OpenAiSettingsAction));
        const int gguf_cx = measure_cx(I18n::Get(StringId::MenuManageGgufModels));
        // 261129_0200 (Proposal B unit 4): measure the caption the BUTTON renders,
        // which for these three actions carries an action ellipsis appended at
        // the template (the source strings stay unellipsized: ModelDlCaption is
        // also a dialog title, UserLangAddTitle also the add dialog's title).
        const int dl_cx = measure_cx(I18n::Get(StringId::ModelDlCaption) + L"\u2026");
        const int reset_decl_cx =
            measure_cx(I18n::Get(StringId::ResetDeclaredLanguages));
        int y = HubDluY(dlg, 176);
        y = HubApplyPairRow(dlg, kIdOpenAi, kIdGgufManager, openai_cx, gguf_cx,
                            y, m) +
            m.row_gap;
        y = HubApplyPairRow(dlg, kIdModelDownload, kIdResetDeclared, dl_cx,
                            reset_decl_cx, y, m) +
            m.section_gap;
        if (HWND summary = ::GetDlgItem(dlg, kIdDeclaredSummary)) {
            ::SetWindowPos(summary, nullptr, m.page_left, y,
                           m.page_right - m.page_left, m.line_h,
                           SWP_NOZORDER | SWP_NOACTIVATE);
        }
    }

    // ---- Languages page: explicit Source/Target rows (261209_0001) --------
    {
        // 261209_0001 review fix L-05: measure the actual rendered group text,
        // not the Source role label that shares the same row.
        const auto group_caption_cx = [&](WORD id) {
            HWND heading = ::GetDlgItem(dlg, id);
            if (heading == nullptr) return 0;
            const int length = ::GetWindowTextLengthW(heading);
            std::wstring caption(static_cast<std::size_t>(length) + 1, L'\0');
            if (length > 0) {
                ::GetWindowTextW(heading, caption.data(), length + 1);
                caption.resize(static_cast<std::size_t>(length));
            }
            return measure_cx(caption);
        };
        const int label_cx[4] = {group_caption_cx(kIdTypingPairLabel),
                                 measure_cx(I18n::Get(StringId::MenuTargetLang)),
                                 group_caption_cx(kIdDragPairLabel),
                                 measure_cx(I18n::Get(StringId::MenuTargetLang))};
        const int source_btn_cx = measure_cx(I18n::Get(StringId::MenuSourceLang) + L"\u2026");
        const int target_btn_cx = measure_cx(I18n::Get(StringId::MenuTargetLang) + L"\u2026");
        const int button_cx[4] = {source_btn_cx, target_btn_cx,
                                  source_btn_cx, target_btn_cx};
        const int add_cx = measure_cx(I18n::Get(StringId::UserLangAddTitle) + L"\u2026");
        const int manage_cx = measure_cx(I18n::Get(StringId::SettingsUserLangManage));
        const int user_button_cx[2] = {add_cx, manage_cx};
        const HubLanguagePairPageLayout plan = HubLanguagePairPageLayoutFor(
            m.page_left, m.page_right, m.page_bottom, HubDluY(dlg, 38),
            label_cx, button_cx, user_button_cx, m.text_pad, m.gap, row_h,
            m.line_h, header_line_h, m.section_gap);
        const WORD value_ids[4] = {kIdTypingPairValue, kIdTypingTargetValue,
                                   kIdDragPairValue, kIdDragTargetValue};
        const WORD button_ids[4] = {kIdTypingPairChange, kIdTypingTargetChange,
                                    kIdDragPairChange, kIdDragTargetChange};
        for (int i = 0; i < 4; ++i) {
            HubSetRect(dlg, value_ids[i], plan.rows[i].value);
            HubSetRect(dlg, button_ids[i], plan.rows[i].button);
        }
        // 261209_0001 review fix L-05: group headings use their rendered
        // caption's measured width and full row height.
        HubSetRect(dlg, kIdTypingPairLabel, plan.rows[0].label);
        HubSetRect(dlg, kIdDragPairLabel, plan.rows[2].label);
        HubSetRect(dlg, kIdUserLangHeader, plan.user_header);
        HubSetRect(dlg, kIdUserLangSummary, plan.user_summary);
        HubSetRect(dlg, kIdUserLangAdd,
                   HubRect{plan.user_actions.x0, plan.user_actions.y0,
                           plan.user_actions.w0,
                           plan.user_actions.bottom - plan.user_actions.y0});
        HubSetRect(dlg, kIdUserLangManage,
                   HubRect{plan.user_actions.x1, plan.user_actions.y1,
                           plan.user_actions.w1,
                           plan.user_actions.bottom - plan.user_actions.y1});
        if (!plan.fits) {
            DIAG_F("UI/SettingsHub/017: Languages page exceeds measured bounds\n");
        }
    }

    // ---- Advanced page: the action rows only (S6 measured widths) ----------
    {
        const int folder_cx = measure_cx(I18n::Get(StringId::OpenConfigFolder));
        const int update_cx = measure_cx(I18n::Get(StringId::UpdateCheck));
        const int reset_cx = measure_cx(I18n::Get(StringId::AboutResetButton));
        int y = HubDluY(dlg, 146);
        y = HubApplyPairRow(dlg, kIdOpenConfigFolder, kIdCheckUpdates, folder_cx,
                            update_cx, y, m) +
            m.section_gap;
        // 261226_0001 T1-IA: the system-prompt editor/status MOVED to tab 3, so
        // the maintenance pair flows straight into the danger zone.
        // The scope sentence + the danger-zone button flow under the pair
        // (stacking above must never collide with them).
        if (HWND scope = ::GetDlgItem(dlg, kIdResetScopeLabel)) {
            ::SetWindowPos(scope, nullptr, m.page_left, y,
                           m.page_right - m.page_left, 2 * m.line_h,
                           SWP_NOZORDER | SWP_NOACTIVATE);
        }
        // 261203_0001 fix round 4 (R4-01): reserve the danger chrome's own
        // reach below the sentence instead of one bare flow gap. With only
        // m.gap the separator row (button.top - 5) fell INSIDE the label rect,
        // and the opaque STATIC erased it on every full repaint (measured:
        // 337 px parent-only vs 2 px in the full composite). The clearance
        // keeps that row clear of the label on every theme and DPI.
        y += 2 * m.line_h + HubDangerZoneClearancePx(m.gap);
        if (HWND reset = ::GetDlgItem(dlg, kIdResetDefaults)) {
            const int w = HubFitWidthFor(reset_cx, m.text_pad, HubDluX(dlg, 190),
                                         (m.page_right - m.page_left) / 2);
            ::SetWindowPos(reset, nullptr, m.page_left, y, w, row_h,
                           SWP_NOZORDER | SWP_NOACTIVATE);
        }
    }

    // ---- Tab 3 Features / Tab 4 Account & Privacy: measured rows -----------
    // 261227 P1-11: these two pages kept their creation-DPI template rects, so
    // at 144/192 DPI the rescaled font outgrew the 96-DPI cells (the telemetry
    // description/preview clip in verbose locales). Re-map every row at the
    // CURRENT DPI, give the wrapping STATICs their measured text height, and
    // flow the preview button + last-sent row below the measured description.
    {
        const int page_w = m.page_right - m.page_left;
        const auto wrap_h = [dlg, dc](WORD id, int width, int line_h) -> int {
            HWND c = ::GetDlgItem(dlg, id);
            if (c == nullptr) return line_h;
            const int n = ::GetWindowTextLengthW(c);
            if (n <= 0) return line_h;
            std::wstring text(static_cast<std::size_t>(n) + 1, L'\0');
            ::GetWindowTextW(c, text.data(), n + 1);
            text.resize(static_cast<std::size_t>(n));
            RECT rc{0, 0, width > 0 ? width : 1, line_h * 64};
            ::DrawTextW(dc, text.c_str(), -1, &rc,
                        DT_CALCRECT | DT_WORDBREAK | DT_NOPREFIX);
            return rc.bottom > line_h ? rc.bottom : line_h;
        };
        // 261228: flow each page from one running y cursor. Measured wrapping
        // rows now push every following row instead of relying on fixed DLU y.
        int y = HubDluY(dlg, 38);
        const auto flow_full = [&](WORD id, int height) {
            HubSetRect(dlg, id, HubRect{m.page_left, y, page_w, height});
            y += height;
        };
        const auto minimum_h = [&](WORD id, int dlu_height) {
            return (std::max)(HubDluY(dlg, dlu_height),
                              wrap_h(id, page_w, m.line_h));
        };

        // Tab 3: the Explain section, its two switches, the wrapped privacy
        // notice, and the prompt editor/status rows.
        flow_full(kIdExplainSection, header_line_h);
        flow_full(kIdExplainOnDrag, row_h);
        flow_full(kIdExplainAllowOpenAiFallback, row_h);
        flow_full(kIdExplainPrivacyNotice, minimum_h(kIdExplainPrivacyNotice, 24));
        flow_full(kIdSystemPromptEditor, row_h);
        flow_full(kIdSystemPromptStatus, minimum_h(kIdSystemPromptStatus, 20));

        // Tab 4: the diagnostics pair + warning, the account block, and the
        // telemetry block.
        y = HubDluY(dlg, 38);
        flow_full(kIdDiagLogEnabled, row_h);
        flow_full(kIdDiagLogContent, row_h);
        flow_full(kIdDiagContentWarning, minimum_h(kIdDiagContentWarning, 20));
        flow_full(kIdAccountSection, header_line_h);
        flow_full(kIdAccountStatus, minimum_h(kIdAccountStatus, 20));
        const int account_gap = m.gap;
        const int account_w = (std::max)(0, (page_w - account_gap) / 2);
        HubSetRect(dlg, kIdAccountSignIn,
                   HubRect{m.page_left, y, account_w, row_h});
        HubSetRect(dlg, kIdAccountSignOut,
                   HubRect{m.page_left + account_w + account_gap, y,
                           account_w, row_h});
        y += row_h;
        // 261230: portal button (half row, left cell) + signed-out hint (full
        // width) flow under the sign-in row. 270101 W1R-DEADCTL: the retired
        // Reader-notice slot between them is gone with the control.
        HubSetRect(dlg, kIdAccountPortalBtn,
                   HubRect{m.page_left, y, account_w, row_h});
        y += row_h;
        flow_full(kIdAccountGuestHint, minimum_h(kIdAccountGuestHint, 11));
        flow_full(kIdTelemetrySection, header_line_h);
        flow_full(kIdTelemetryDontShare, row_h);
        flow_full(kIdTelemetryShare, row_h);
        const int desc_h =
            (std::max)(HubDluY(dlg, 40),
                       wrap_h(kIdTelemetryDescription, page_w, m.line_h) +
                           m.text_pad);
        flow_full(kIdTelemetryDescription, desc_h);
        const int preview_cx =
            measure_cx(I18n::Get(StringId::TelemetryPreviewButton));
        const int preview_w =
            HubFitWidthFor(preview_cx, m.text_pad, HubDluX(dlg, 150), page_w);
        const int preview_h = (std::max)(HubDluY(dlg, 14), row_h);
        HubSetRect(dlg, kIdTelemetryPreview,
                   HubRect{m.page_left, y, preview_w, preview_h});
        const int last_x = m.page_left + preview_w + m.gap;
        HubSetRect(dlg, kIdTelemetryLastSent,
                   HubRect{last_x, y + (preview_h - m.line_h) / 2,
                           (std::max)(0, m.page_right - last_x), m.line_h});
        y += preview_h;
    }

    // 261129_0200 debug-fix (blind-qa '디자인 테마' clip): the section headers
    // render in their OWN font (RestyleHub's header font); a template-width or
    // planner-width header whose own-font extent exceeds its rect clips its
    // tail on a SHOWN window (STATIC clips at the client rect). Widen any
    // header that overflows. kIdUiThemeLabel is already planner-sized from
    // the header-font measure above (this pass then agrees with it, and only
    // a font/planner drift would move it further); the template-positioned
    // headers (warmup/active-engine/user-languages/sampling) only had their
    // HEIGHT header-adjusted before this fix, so they are the real
    // beneficiaries.
    for (WORD header_id : kHubHeaderIds) {
        HWND header = ::GetDlgItem(dlg, header_id);
        if (header == nullptr) continue;
        wchar_t text[128] = {};
        ::GetWindowTextW(header, text, 127);
        if (text[0] == L'\0') continue;
        const HFONT f =
            reinterpret_cast<HFONT>(::SendMessageW(header, WM_GETFONT, 0, 0));
        const int need_cx = measure_cx_font(text, f) + m.text_pad;
        RECT rc{};
        ::GetWindowRect(header, &rc);
        ::MapWindowPoints(HWND_DESKTOP, dlg, reinterpret_cast<POINT*>(&rc), 2);
        if (need_cx > rc.right - rc.left) {
            ::SetWindowPos(header, nullptr, rc.left, rc.top, need_cx,
                           rc.bottom - rc.top, SWP_NOZORDER | SWP_NOACTIVATE);
        }
    }

    if (old_font) ::SelectObject(dc, old_font);
    ::ReleaseDC(dlg, dc);
}

// ---- 270101 W1R Wave E2-H: WM_DESTROY teardown bridges ---------------------
// The shell's WM_DESTROY calls these two in the verbatim holder-reset order;
// the holders themselves (HubHeaderFontSet and HubCardResourceSet) stay
// file-local to this TU.

// 261129_0200 (Proposal B unit 4/5, spec §5.1-2): the header font is restored
// onto the controls and freed BEFORE the chrome subclasses come off.
void ResetHubHeaderFonts(HWND dlg) {
    HubHeaderFonts().Reset(dlg);
}

// 261227 3B: the section-card GDI holder (same theme-keyed lifetime rule).
void ResetHubCardResources() {
    HubCardResources().Reset();
}

} // namespace settings_hub
} // namespace emebalachat
