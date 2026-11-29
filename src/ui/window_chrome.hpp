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

// DWM_WINDOW_CORNER_PREFERENCE: DWMWCP_DEFAULT=0, DONOTROUND=1, ROUND=2,
// ROUNDSMALL=3. Designer §4.2 asks for DWMWCP_ROUND on Win11.
inline constexpr int kCornerPreferenceRound = 2;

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

// Win11-only trio: rounded corners (33 = DWMWCP_ROUND), caption fill (35),
// border color (34). Each DwmSetWindowAttribute call is independent and
// fail-soft; on Win10 the build gate skips all three (current angular window
// with default border = no regression, designer D-10).
inline bool ApplyWin11WindowChrome(HWND hwnd, COLORREF caption_color,
                                   COLORREF border_color) {
    if (!hwnd || !SupportsWin11WindowChrome(QueryWindowsBuildNumber())) {
        return false;
    }
    bool accepted = false;
    const int corner = kCornerPreferenceRound;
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

// Attr 38: system backdrop type (0=auto, 1=main, 2=transient, 3=tabbed,
// 4=none). Opt-in only — the design keeps solid canvas fills and explicitly
// does not require Mica; pre-22523 builds are gated out fail-soft.
inline bool ApplySystemBackdrop(HWND hwnd, int backdrop_type) {
    if (!hwnd || !SupportsSystemBackdrop(QueryWindowsBuildNumber())) {
        return false;
    }
    const HRESULT hr = ::DwmSetWindowAttribute(
        hwnd, kAttrSystemBackdropType, &backdrop_type, sizeof(backdrop_type));
    return SUCCEEDED(hr);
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
    static HMODULE uxtheme = ::LoadLibraryW(L"uxtheme.dll");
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
    HBRUSH HandleCtlColor(UINT msg, HDC dc) const {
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
            // Push buttons/check boxes/radios keep v6 DarkMode_Explorer text;
            // only the parent-face brush is supplied (transparency seam).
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

// One call a dialog makes on WM_INITDIALOG (and again after a live theme
// preview moves the active tokens): dark caption (attr 20), the Win11 trio
// (33/34/35, caption = caption_color, border = border_color; fail-soft on
// Win10 per designer §9), and the DarkMode_Explorer root theme. Every step
// keeps the current look when its gate refuses, so a pre-1903 build renders
// exactly as before.
inline bool ApplyDialogDarkChrome(HWND hwnd, COLORREF caption_color,
                                  COLORREF border_color) {
    if (hwnd == nullptr) {
        return false;
    }
    bool applied = ApplyDarkCaption(hwnd, true);
    applied = ApplyWin11WindowChrome(hwnd, caption_color, border_color) ||
              applied;
    applied = ApplyDarkExplorerTheme(hwnd) || applied;
    return applied;
}

// DarkMode_Explorer over EVERY hwnd of the tree (the designer's "all hwnd
// children including dark Explorer edit/list themes"): the dialog root plus
// each child (edits, listboxes, combos, the runtime tab strip). EnumChild-
// Windows is fail-soft per window — one failure never aborts the walk.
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
            ApplyDarkExplorerTheme(hwnd);
            return TRUE;
        },
        reinterpret_cast<LPARAM>(&ctx));
}

} // namespace chrome
} // namespace ui
} // namespace emebalachat
