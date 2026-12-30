#pragma once

// 261128_0001 (v0.10.11 chrome foundation): lightweight, header-only native
// window chrome helper. Research P2 + designer §4.2/§4.3.
//
// Wiring (261128_0001 settings-tray chrome unit): the settings hub
// (settings_hub_window.cpp) and the tray menu (tray.cpp) consume this
// header; everything else stays untouched.
//
// Contract: every Win32 call here is FAIL-SOFT. Windows 10 lacks the
// Win11-only DWM attributes (DwmSetWindowAttribute returns E_INVALIDARG) and
// pre-1903 builds lack the immersive-dark attr, so each wrapper gates on the
// OS build and returns false instead of raising; callers may ignore the
// result and keep the current light/angular look (zero regression on Win10).
// The uxtheme ordinals are UNDOCUMENTED: they are resolved dynamically with
// GetProcAddress + null checks and only invoked when the build gate says the
// ordinal has the semantics we mean (ordinal 135 is AllowDarkModeForApp
// before build 18362 and SetPreferredAppMode from 18362 on — research C-29).
//
// No Mica requirement: DWMWA_SYSTEMBACKDROP_TYPE (38) is exposed fail-soft
// for opt-in callers only; nothing in this unit demands it (22523+ gate).

#include <windows.h>

#include <dwmapi.h>
#include <uxtheme.h> // SetWindowTheme ("DarkMode_Explorer" dialog roots)

namespace emebalachat {
namespace ui {
namespace chrome {

// ---- DWMWINDOWATTRIBUTE ids (numeric on purpose: SDK headers older than
// the Windows 11 SDK do not declare 33..38, and /W4 must stay clean) ----
inline constexpr DWORD kAttrImmersiveDarkMode = 20;        // Win10 1903+
inline constexpr DWORD kAttrWindowCornerPreference = 33;   // Win11 22000+
inline constexpr DWORD kAttrBorderColor = 34;              // Win11 22000+
inline constexpr DWORD kAttrCaptionColor = 35;             // Win11 22000+
inline constexpr DWORD kAttrSystemBackdropType = 38;       // Win11 22523+

// DWMWA_COLOR_DEFAULT (0xFFFFFFFF): the documented "let the system draw it"
// value for the two colour attributes. Declared numerically for the same
// reason as the ids above - older SDK headers do not name it.
inline constexpr DWORD kDwmColorDefault = 0xFFFFFFFFu;

// DWM_WINDOW_CORNER_PREFERENCE: DWMWCP_DEFAULT=0, DONOTROUND=1, ROUND=2,
// ROUNDSMALL=3. Designer §4.2 asks for DWMWCP_ROUND on Win11.
inline constexpr int kCornerPreferenceRound = 2;

// 261129_0200 (Proposal B unit 3, spec §5.1-3): the High Contrast delegation
// gate. When a system High Contrast theme is active, every hub chrome paint
// (tab strip / push / toggle / combo subclasses in settings_hub_chrome.hpp)
// must hand the pixels back to the system so the user's palette is honoured
// end-to-end. Pure flag half (headless-testable) + the SPI wrapper (fail-soft:
// a failed query reads "not active", keeping the themed path).
constexpr bool HighContrastActiveFromFlags(DWORD high_contrast_flags) {
    return (high_contrast_flags & HCF_HIGHCONTRASTON) != 0;
}
inline bool ShouldUseSystemHighContrastColors() {
    HIGHCONTRASTW hc{};
    hc.cbSize = sizeof(hc);
    if (!::SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof(hc), &hc, 0)) {
        return false;
    }
    return HighContrastActiveFromFlags(hc.dwFlags);
}

// uxtheme.dll private ordinals (undocumented; multi-source corroborated —
// win32metadata#2003, Wine uxtheme exports, docs.rs darkmode hook):
//   135 = AllowDarkModeForApp (build < 18362) / SetPreferredAppMode (>= 18362)
//   136 = FlushMenuThemes
inline constexpr int kOrdinalSetPreferredAppMode = 135;
inline constexpr int kOrdinalFlushMenuThemes = 136;

// PreferredAppMode values for ordinal 135 from build 18362 on
// (Default=0, AllowDark=1, ForceDark=2, ForceLight=3, Max=4). The designer
// spec (§4.3) pins 2 = ForceDark: every shipped theme is dark, so the tray
// menu must render dark even when Windows itself is in light mode.
inline constexpr int kPreferredAppModeForceDark = 2;

// ---- OS build gates (research C-28/C-29, designer §9 Win10 fallback) ----
inline constexpr DWORD kBuildWin101903 = 18362;  // attr 20 + ordinal split
inline constexpr DWORD kBuildWin11 = 22000;      // attrs 33/34/35
inline constexpr DWORD kBuildWin11_22H2 = 22523; // attr 38 (backdrop)

// ---- pure decision helpers (headless-testable, no Win32 calls) ----
// build == 0 means "query failed / unknown" and every gate returns false:
// unknown OS keeps the current light/angular chrome (no regression).

// Attr 20 (DWMWA_USE_IMMERSIVE_DARK_MODE): Win10 1903+ / Win11.
constexpr bool SupportsImmersiveDarkCaption(DWORD build) {
    return build >= kBuildWin101903;
}

// Attrs 33/34/35: Win11 only (22000+); Win10 gets E_INVALIDARG, skipped.
constexpr bool SupportsWin11WindowChrome(DWORD build) {
    return build >= kBuildWin11;
}

// Attr 38 (DWMWA_SYSTEMBACKDROP_TYPE): Win11 22523+ only; opt-in, never
// required by this unit (no Mica requirement).
constexpr bool SupportsSystemBackdrop(DWORD build) {
    return build >= kBuildWin11_22H2;
}

// The 18362 gate for BOTH uxtheme ordinals: below 18362 ordinal 135 has
// different semantics (AllowDarkModeForApp), so this unit omits both calls
// entirely and falls back to the current light menu behavior (designer §4.3:
// "18362 미만이면 호출 생략 → 라이트 폘백").
constexpr bool ShouldCallUxThemeDarkEntries(DWORD build) {
    return build >= kBuildWin101903;
}

// ---- runtime wrappers (all fail-soft; HRESULTs are reported, never fatal) ----

// OS build number via ntdll!RtlGetVersion (dynamic + null-checked, unlike
// GetVersionEx it is not shimmed by the supportedOS manifest). Returns 0 when
// unavailable, which every gate above treats as "keep current look".
inline DWORD QueryWindowsBuildNumber() {
    typedef LONG(WINAPI* RtlGetVersionFn)(LPOSVERSIONINFOW);
    HMODULE ntdll = ::GetModuleHandleW(L"ntdll.dll");
    RtlGetVersionFn rtl_get_version =
        ntdll ? reinterpret_cast<RtlGetVersionFn>(
                    ::GetProcAddress(ntdll, "RtlGetVersion"))
              : nullptr;
    if (!rtl_get_version) {
        return 0;
    }
    OSVERSIONINFOW info = {};
    info.dwOSVersionInfoSize = sizeof(info);
    if (rtl_get_version(&info) != 0) {
        return 0;
    }
    return info.dwBuildNumber;
}

// Attr 20: dark caption/titlebar for one HWND (designer §4.2 first bullet).
// Gate: build >= 18362. Returns whether DWM accepted the attribute.
inline bool ApplyDarkCaption(HWND hwnd, bool enable) {
    if (!hwnd || !SupportsImmersiveDarkCaption(QueryWindowsBuildNumber())) {
        return false;
    }
    const BOOL value = enable ? TRUE : FALSE;
    const HRESULT hr = ::DwmSetWindowAttribute(
        hwnd, kAttrImmersiveDarkMode, &value, sizeof(value));
    return SUCCEEDED(hr);
}

// Win11-only trio: rounded corners (33), caption fill (35), border color (34).
// Each DwmSetWindowAttribute call is independent and fail-soft; on Win10 the
// build gate skips all three (current angular window with default border =
// no regression, designer D-10). The corner preference is a CALLER input
// (261129_0200 Proposal B unit 3: the settings hub passes its active theme's
// chrome.dwm_corner_preference 2/3/1); the default keeps every pre-existing
// three-argument call and pin untouched.
inline bool ApplyWin11WindowChrome(HWND hwnd, COLORREF caption_color,
                                   COLORREF border_color,
                                   int corner_preference = kCornerPreferenceRound) {
    if (!hwnd || !SupportsWin11WindowChrome(QueryWindowsBuildNumber())) {
        return false;
    }
    bool accepted = false;
    const int corner = corner_preference;
    accepted = SUCCEEDED(::DwmSetWindowAttribute(
                  hwnd, kAttrWindowCornerPreference, &corner, sizeof(corner))) ||
              accepted;
    accepted = SUCCEEDED(::DwmSetWindowAttribute(
                  hwnd, kAttrCaptionColor, &caption_color,
                  sizeof(caption_color))) ||
              accepted;
    accepted = SUCCEEDED(::DwmSetWindowAttribute(
                  hwnd, kAttrBorderColor, &border_color,
                  sizeof(border_color))) ||
              accepted;
    return accepted;
}

// Attr 38: system backdrop type (DWMSBT_AUTO=0, DWMSBT_NONE=1,
// DWMSBT_MAINWINDOW=2, DWMSBT_TRANSIENTWINDOW=3, DWMSBT_TABBEDWINDOW=4).
// Opt-in only — the design keeps solid canvas fills and explicitly does not
// require Mica; pre-22523 builds are gated out fail-soft. 261230: the only
// production call left is the explicit DWMSBT_NONE opaque declaration below.
inline bool ApplySystemBackdrop(HWND hwnd, int backdrop_type) {
    if (!hwnd || !SupportsSystemBackdrop(QueryWindowsBuildNumber())) {
        return false;
    }
    const HRESULT hr = ::DwmSetWindowAttribute(
        hwnd, kAttrSystemBackdropType, &backdrop_type, sizeof(backdrop_type));
    return SUCCEEDED(hr);
}

// 261129_0200 fix-r2 (review R2-3): the INVERSE of ApplyWin11WindowChrome's
// two colour attributes. The caption fill (35) and border colour (34) are
// per-window DWM STATE: SetWindowTheme(L"") and a repaint do not undo them, so
// a live High Contrast activation that only reverted attr 20 left the theme's
// dark caption/border under the user's system palette. DWMWA_COLOR_DEFAULT
// (0xFFFFFFFF) hands both back to the system. Fail-soft per attribute (Win10
// answers E_INVALIDARG on the build gate, a rejected attribute never aborts
// the other); returns whether ANY attribute was accepted.
inline bool ResetWin11WindowChromeColors(HWND hwnd) {
    if (!hwnd || !SupportsWin11WindowChrome(QueryWindowsBuildNumber())) {
        return false;
    }
    bool accepted = false;
    accepted = SUCCEEDED(::DwmSetWindowAttribute(
                  hwnd, kAttrCaptionColor, &kDwmColorDefault,
                  sizeof(kDwmColorDefault))) ||
              accepted;
    accepted = SUCCEEDED(::DwmSetWindowAttribute(
                  hwnd, kAttrBorderColor, &kDwmColorDefault,
                  sizeof(kDwmColorDefault))) ||
              accepted;
    return accepted;
}

// uxtheme!SetWindowTheme (a NORMAL export, hence the uxtheme link): paints
// one dialog root's non-client/parts with the DarkMode_Explorer theme.
// Fail-soft: HRESULT returned, never fatal. Gate matches the dark caption
// (18362) so the dark-control layer and the dark caption switch together.
inline bool ApplyDarkExplorerTheme(HWND hwnd) {
    if (!hwnd || !SupportsImmersiveDarkCaption(QueryWindowsBuildNumber())) {
        return false;
    }
    const HRESULT hr = ::SetWindowTheme(hwnd, L"DarkMode_Explorer", nullptr);
    return SUCCEEDED(hr);
}

// The uxtheme module handle, loaded once and held for process lifetime on
// purpose: the private state the ordinals write must outlive the call.
inline HMODULE UxThemeModule() {
    // 261227 P2-01 (CWE-427): uxtheme.dll is not a KnownDLL, so a bare
    // LoadLibraryW honours the standard search order and a planted copy could
    // win. System32-only search matches dpi.cpp's shcore loads; the ordinal
    // 135/136 GetProcAddress logic and the 18362 gate are unchanged, and a
    // failed load still degrades fail-soft through the existing null checks.
    static HMODULE uxtheme =
        ::LoadLibraryExW(L"uxtheme.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    return uxtheme;
}

// Process-wide dark app mode: ordinal 135 SetPreferredAppMode(ForceDark=2)
// from build 18362 (null-checked, dynamically resolved). Below 18362 the
// call is OMITTED (ordinal 135 would mean AllowDarkModeForApp there) and the
// light fallback keeps today's behavior.
inline bool EnableDarkAppMode() {
    if (!ShouldCallUxThemeDarkEntries(QueryWindowsBuildNumber())) {
        return false;
    }
    HMODULE uxtheme = UxThemeModule();
    if (!uxtheme) {
        return false;
    }
    typedef int(WINAPI* SetPreferredAppModeFn)(int);
    SetPreferredAppModeFn set_mode = reinterpret_cast<SetPreferredAppModeFn>(
        ::GetProcAddress(uxtheme, MAKEINTRESOURCEA(kOrdinalSetPreferredAppMode)));
    if (!set_mode) {
        return false;
    }
    set_mode(kPreferredAppModeForceDark);
    return true;
}

// uxtheme!FlushMenuThemes (ordinal 136): call right before TrackPopupMenuEx
// so a dark menu repaints with the mode EnableDarkAppMode just set. Same
// 18362 gate + null check; returns false (no-op) otherwise.
inline bool FlushDarkMenuThemes() {
    if (!ShouldCallUxThemeDarkEntries(QueryWindowsBuildNumber())) {
        return false;
    }
    HMODULE uxtheme = UxThemeModule();
    if (!uxtheme) {
        return false;
    }
    typedef void(WINAPI* FlushMenuThemesFn)();
    FlushMenuThemesFn flush = reinterpret_cast<FlushMenuThemesFn>(
        ::GetProcAddress(uxtheme, MAKEINTRESOURCEA(kOrdinalFlushMenuThemes)));
    if (!flush) {
        return false;
    }
    flush();
    return true;
}

// ---- 261128_0001 (settings-tray chrome wiring): shared fail-soft dark
// dialog painting. Designer-report.md §4 item 4: WM_CTLCOLOR* for
// DLG/STATIC/BTN/EDIT/LISTBOX with the ACTIVE theme's tokens, layered on
// DarkMode_Explorer so either mechanism alone already renders dark. ----

// The GDI brush set one dark dialog needs. Theme-agnostic on purpose: the
// caller converts its own theme tokens (the hub uses its HubGdiColor) so this
// header stays free of theme.hpp/d2d1 weight and stays headless-includable
// from any TU. Brush LIFETIME contract: SetColors() deletes the previous
// brushes (a theme preview therefore recolors at once), Reset() on
// WM_DESTROY; a returned brush must never be deleted while a CTLCOLOR
// reflection can still reference it.
struct DarkDialogBrushes {
    HBRUSH dlg = nullptr;   // dialog + static + button face (surface_card)
    HBRUSH edit = nullptr;  // edit/listbox field face (surface_elevated)
    COLORREF bg = 0;
    COLORREF edit_bg = 0;
    COLORREF text = 0;        // editable text (text_primary)
    COLORREF static_text = 0; // label text (text_secondary)

    DarkDialogBrushes() = default;
    DarkDialogBrushes(const DarkDialogBrushes&) = delete;
    DarkDialogBrushes& operator=(const DarkDialogBrushes&) = delete;

    ~DarkDialogBrushes() { Reset(); }

    void SetColors(COLORREF dialog_bg, COLORREF field_bg, COLORREF text_color,
                   COLORREF label_color) {
        Reset();
        bg = dialog_bg;
        edit_bg = field_bg;
        text = text_color;
        static_text = label_color;
        dlg = ::CreateSolidBrush(bg);
        edit = ::CreateSolidBrush(edit_bg);
    }

    void Reset() {
        if (dlg != nullptr) {
            ::DeleteObject(dlg);
            dlg = nullptr;
        }
        if (edit != nullptr) {
            ::DeleteObject(edit);
            edit = nullptr;
        }
    }

    // The one entry point a dialog proc switches on: pass the raw
    // WM_CTLCOLOR* message number. Returns the brush to reflect (or nullptr
    // for an unhandled message, so the caller keeps default processing).
    // A null dc is tolerated (headless smoke): the brush is still returned,
    // only the text/bk color calls are skipped.
    //
    // 261129_0001 (native-color fix): the two-argument form is kept for
    // source compatibility; every wired dialog proc passes the CONTROL hwnd
    // (the WM_CTLCOLOR* lParam) so the child-aware answers below can run.
    // Measured 261129 (hidden real-hub + synthetic captures, Win11 26200).
    // The WCAG figures below come from designer-report-visual-final.md, whose
    // SHOWN private-desktop captures are the authority. An earlier never-shown
    // memory-DC route reported a much weaker pairing for the same combos; that
    // route carries no closed-text pixels at all (its memory-DC capture is a
    // flat unpainted-sentinel + arrow stub, and its in-dialog capture is a dark
    // interior + white frame), so its figure measured capture stubs rather than
    // rendered text. The shown captures supersede it: the combo defect is a
    // system-palette mismatch, not a measured low ratio.
    //   * disabled EDIT text is COLOR_GRAYTEXT-hardwired (SetTextColor is
    //     ignored) — flipping the FACE to the classic button face keeps the
    //     native graytext pair readable: verified 4.54:1 for #6D6D6D on
    //     #F0F0F0 (designer F8). The pre-fix dark-on-dark blend is ~1.2:1,
    //     measured 1.19-1.32 on the three theme cards and pinned <1.6:1 by the
    //     suite baseline;
    //   * the classic ComboBox closed display paints the CTLCOLOR answer's
    //     brush+text, so it gets the system window-face/window-text pair
    //     (COLOR_WINDOWTEXT, so a High Contrast palette is honoured): 21:1 on
    //     the default palette (designer §6), replacing the pre-fix mismatched
    //     palette pair measured 6.19:1 (#5E6064 on #FDFDFD, designer F3);
    //   * classic push/check/radio labels are painted by the CLASSIC theme
    //     itself (UsesClassicDialogTheme put them on the standard theme);
    //     WM_CTLCOLORBTN is honoured only for owner-drawn buttons, a class the
    //     push-only branch-(c) test excludes, so branch (c) never moves a
    //     native push pixel.
    // Statics, enabled edits, read-only edits and listboxes keep the
    // original token answers below (measured readable before and after).
    HBRUSH HandleCtlColor(UINT msg, HDC dc) const {
        return HandleCtlColor(msg, dc, nullptr);
    }

    HBRUSH HandleCtlColor(UINT msg, HDC dc, HWND ctl) const {
        if (ctl != nullptr) {
            wchar_t cls[32] = {};
            ::GetClassNameW(ctl, cls, 31);
            const LONG style = ::GetWindowLongW(ctl, GWL_STYLE);
            const bool is_edit = ::lstrcmpiW(cls, L"Edit") == 0;
            const bool is_combo = ::lstrcmpiW(cls, L"ComboBox") == 0;
            const bool is_button = ::lstrcmpiW(cls, L"Button") == 0;
            const LONG btype = style & 0x0F;
            const bool is_push = is_button &&
                                 (btype == BS_PUSHBUTTON ||
                                  btype == BS_DEFPUSHBUTTON);
            // (a) disabled EDIT: graytext-hardwired text => light face.
            if (is_edit && (style & WS_DISABLED) != 0) {
                if (dc != nullptr) {
                    ::SetTextColor(dc, ::GetSysColor(COLOR_GRAYTEXT));
                    ::SetBkColor(dc, ::GetSysColor(COLOR_BTNFACE));
                }
                return ::GetSysColorBrush(COLOR_BTNFACE);
            }
            // (b) classic ComboBox closed display: window face + system
            // window text (the pair the classic combo paints from this
            // answer; COLOR_WINDOWTEXT keeps a High Contrast palette
            // honoured instead of hard-coding near-black).
            if (is_combo &&
                (msg == WM_CTLCOLOREDIT || msg == WM_CTLCOLORSTATIC)) {
                if (dc != nullptr) {
                    ::SetTextColor(dc, ::GetSysColor(COLOR_WINDOWTEXT));
                    ::SetBkColor(dc, ::GetSysColor(COLOR_WINDOW));
                }
                return ::GetSysColorBrush(COLOR_WINDOW);
            }
            // (c) classic push label: an INERT DC-color set for native push
            // buttons. WM_CTLCOLORBTN is honoured ONLY for owner-drawn
            // buttons, so on a BS_PUSHBUTTON/BS_DEFPUSHBUTTON these calls set
            // the DC but do NOT move a pixel, and the branch is kept purely
            // because it is harmless DC hygiene. It is NOT an owner-draw
            // defense: BS_OWNERDRAW (0x0B) fails the push-only is_push test,
            // so a real owner-draw button never reaches branch (c) and takes
            // the switch's dlg-brush answer instead. The push/check/radio
            // legibility comes from the classic theme's own label paint (the
            // UsesClassicDialogTheme carve-out). Do not "fix" contrast here.
            if (is_push && msg == WM_CTLCOLORBTN && dc != nullptr) {
                ::SetTextColor(dc, (style & WS_DISABLED) != 0
                                       ? ::GetSysColor(COLOR_GRAYTEXT)
                                       : ::GetSysColor(COLOR_BTNTEXT));
                ::SetBkColor(dc, ::GetSysColor(COLOR_BTNFACE));
            }
        }
        switch (msg) {
        case WM_CTLCOLORDLG:
            return dlg;
        case WM_CTLCOLORSTATIC:
            if (dc != nullptr) {
                ::SetTextColor(dc, static_text);
                ::SetBkColor(dc, bg);
            }
            return dlg;
        case WM_CTLCOLORBTN:
            // BUTTON-family children are on the classic theme (see
            // UsesClassicDialogTheme); WM_CTLCOLORBTN is honoured only for
            // owner-drawn buttons, so this answer does NOT own push/check/
            // radio label pixels. It supplies the parent-face brush for the
            // transparency seam. Branch (c) above is inert push-button DC
            // hygiene, not an owner-draw defense: BS_OWNERDRAW fails its
            // push-only class test, so an owner-drawn button arrives here and
            // takes this dlg answer with no DC text colors set.
            return dlg;
        case WM_CTLCOLOREDIT:
        case WM_CTLCOLORLISTBOX:
            if (dc != nullptr) {
                ::SetTextColor(dc, text);
                ::SetBkColor(dc, edit_bg);
            }
            return edit;
        default:
            return nullptr;
        }
    }
};

// 261230: explicitly opaque. Same treatment as the settings hub
// (ApplyHubMicaBackdrop): without the declaration, GDI-painted client
// pixels composite with row banding on some desktops; headless captures
// bypass DWM so only a live screen shows it. Zero frame margins and
// DWMSBT_NONE (fail-soft: the attr-38 call keeps the ApplySystemBackdrop
// build gate, and zero margins are a no-op on Win10).
inline bool ApplyOpaqueSystemBackdrop(HWND hwnd) {
    if (hwnd == nullptr) {
        return false;
    }
    const MARGINS none{0, 0, 0, 0};
    ::DwmExtendFrameIntoClientArea(hwnd, &none);
    return ApplySystemBackdrop(hwnd, static_cast<int>(DWMSBT_NONE));
}

// One call a dialog makes on WM_INITDIALOG (and again after a live theme
// preview moves the active tokens): dark caption (attr 20), the Win11 trio
// (33/34/35, caption = caption_color, border = border_color; fail-soft on
// Win10 per designer §9), the DarkMode_Explorer root theme, and the
// 261230 explicit opaque declaration (zero frame margins + DWMSBT_NONE).
// Every step keeps the current look when its gate refuses, so a pre-1903
// build renders exactly as before.
inline bool ApplyDialogDarkChrome(HWND hwnd, COLORREF caption_color,
                                  COLORREF border_color) {
    if (hwnd == nullptr) {
        return false;
    }
    bool applied = ApplyDarkCaption(hwnd, true);
    applied = ApplyWin11WindowChrome(hwnd, caption_color, border_color) ||
              applied;
    applied = ApplyDarkExplorerTheme(hwnd) || applied;
    applied = ApplyOpaqueSystemBackdrop(hwnd) || applied;
    return applied;
}

// DarkMode_Explorer over EVERY hwnd of the tree (the designer's "all hwnd
// children including dark Explorer edit/list themes"): the dialog root plus
// each child (edits, listboxes, combos, the runtime tab strip). EnumChild-
// Windows is fail-soft per window — one failure never aborts the walk.
//
// 261129_0001 (native-color fix, measured on Win11 26200): BUTTON-family
// (push/defpush/checkbox/radio) and COMBOBOX children are put on the STANDARD
// (classic) theme instead — DarkMode_Explorer left AUTORADIO/AUTOCHECK labels
// black-on-dark, and on the closed dropdown-list combo it paired a light
// face-group with a dark-variant ink group that the shown private-desktop
// capture measured at 6.19:1 (#5E6064 on #FDFDFD, designer-report-visual-
// final.md F3). An earlier never-shown memory-DC route reported that same
// combo as a near-invisible pairing; the shown captures supersede it (that
// route carries no closed-text pixels), so the defect is described as a
// system-palette MISMATCH, not as a measured low ratio.
// Classic rendering + the child-aware DarkDialogBrushes answers own those
// colors end-to-end (measured: radio labels light, checkbox glyph visible,
// combo pair 21:1 on the default system palette). Everything else (dialog
// root, edits, listboxes, the tab strip) is unchanged.
inline bool UsesClassicDialogTheme(HWND hwnd) {
    wchar_t cls[32] = {};
    if (::GetClassNameW(hwnd, cls, 31) <= 0) {
        return false;
    }
    if (::lstrcmpiW(cls, L"ComboBox") == 0) {
        return true;
    }
    if (::lstrcmpiW(cls, L"Button") == 0) {
        const LONG type = ::GetWindowLongW(hwnd, GWL_STYLE) & 0x0F;
        return type == BS_PUSHBUTTON || type == BS_DEFPUSHBUTTON ||
               type == BS_AUTOCHECKBOX || type == BS_AUTORADIOBUTTON;
    }
    return false;
}

inline void ApplyDarkExplorerThemeTree(HWND root) {
    if (root == nullptr) {
        return;
    }
    ApplyDarkExplorerTheme(root);
    struct EnumCtx {
        // No payload needed: the gate + null checks live in
        // ApplyDarkExplorerTheme itself.
    } ctx;
    ::EnumChildWindows(
        root,
        [](HWND hwnd, LPARAM lp) -> BOOL {
            (void)lp;
            if (UsesClassicDialogTheme(hwnd)) {
                ::SetWindowTheme(hwnd, L"", L"");
            } else {
                ApplyDarkExplorerTheme(hwnd);
            }
            return TRUE;
        },
        reinterpret_cast<LPARAM>(&ctx));
}

// 261129_0200 fix-r1 (review C5): the inverse walk for a LIVE High Contrast
// toggle. ApplyDarkExplorerThemeTree (and the DWM dark caption) are window
// STATE, not paint - once applied they survive the HC activation that gates
// every future ApplyHubChrome call, leaving a themed caption/tree under the
// user's system palette. This clears the theme back to the system default
// over the same tree (SetWindowTheme(L"") is the documented reset; the
// classic-theme carve-out already carried the same L"" reset), and the
// caller pairs it with ApplyDarkCaption(hwnd, false) for attr 20. Fail-soft
// end to end; the caller repaints afterwards.
inline void RevertDarkExplorerThemeTree(HWND root) {
    if (root == nullptr) {
        return;
    }
    const HRESULT hr_root = ::SetWindowTheme(root, L"", L"");
    (void)hr_root;
    ::EnumChildWindows(
        root,
        [](HWND hwnd, LPARAM lp) -> BOOL {
            (void)lp;
            const HRESULT hr = ::SetWindowTheme(hwnd, L"", L"");
            (void)hr;
            return TRUE;
        },
        0);
}

} // namespace chrome
} // namespace ui
} // namespace emebalachat
