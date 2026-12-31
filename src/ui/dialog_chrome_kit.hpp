#pragma once

// ---------------------------------------------------------------------------
// 261227_0001 T2-1H (design-animation audit §4.1): the shared native-control
// chrome kit every secondary dialog adopts in Wave 4.
//
// One call paints the dialog background and themes the native child controls;
// a family of SetWindowSubclass painters then takes pixel ownership of push
// buttons, check/radio toggles, tab strips, combos and edit frames. Nothing
// here changes a control's template or draw style, so UIA, IME, keyboard
// activation, native scrollbars and IsDialogMessageW routing stay intact.
//
// House rules honored by this header:
//   * High Contrast first: every subclass proc delegates to DefSubclassProc as
//     its FIRST branch when a system High Contrast theme is active (the gate is
//     forward-declared below in the namespace that defines it, the same seam
//     pattern the hub chrome header uses; this header never names another
//     chrome header).
//   * Re-entrancy: WM_THEMECHANGED re-applies explorer themes under an RAII
//     guard, so a theme broadcast that re-enters the dialog cannot recurse
//     (the 0xC00000FD stack-overflow trap).
//   * Resource discipline: every brush/pen/font and the Direct2D DC target live
//     in one ChromeKitResources holder per dialog, keyed on (theme, DPI), so a
//     steady-state repaint creates zero GDI objects. The holder is released on
//     the dialog's WM_NCDESTROY and reused across theme cycles.
//   * Reduced motion: the progress control runs no timer when the OS reports
//     client-area animation off (SPI_GETCLIENTAREAANIMATION), repainting only on
//     value changes.
//   * GUI thread only: every entry point touches window state, GDI and
//     Direct2D, so it must be called from the thread that owns the hwnd.
// ---------------------------------------------------------------------------

#include <windows.h>
#include <commctrl.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>
#include <unordered_map>

#include "theme.hpp"
#include "../bidi_utils.hpp" // 261227 5A: IsRtlLocale (UI-direction seam)

namespace emebalachat {
namespace ui {

// The High Contrast delegation gate (same seam shape as the hub chrome header:
// declared here, defined in the chrome helper TU). Forward declaration only.
// 261227 1H-fix (W1R3 F-19): a translation unit that includes this header must
// also include the app header that defines this symbol (every secondary-dialog
// TU already does); a scratch TU can define it itself, which is what the unit
// probe does.
namespace chrome {
bool ShouldUseSystemHighContrastColors();
}

namespace dialogchrome {

// ---- forward declarations of what the kit needs from the rest of the app ----

// DWM corner preference values, mirrored numerically so this header keeps no
// dwmapi include: DWMWCP_DEFAULT 0 / DONOTROUND 1 / ROUND 2 / ROUNDSMALL 3.
inline constexpr int kCornerDefault = 0;
inline constexpr int kCornerDoNotRound = 1;
inline constexpr int kCornerRound = 2;
inline constexpr int kCornerRoundSmall = 3;
inline constexpr DWORD kDwmAttrWindowCornerPreference = 33;

// ---- pure math: DIP scaling, state colors, semantic pill colors -----------

// 261227 1H-fix (W1R3 F-14): the pull-inward clamp used by the project's DPI
// module, kept local so the kit stays self-contained.
inline POINT ClampOriginToWorkArea(int x, int y, int w, int h, int margin,
                                   const RECT& work) {
    if (x + w > work.right) x = work.right - w - margin;
    if (y + h > work.bottom) y = work.bottom - h - margin;
    if (x < work.left) x = work.left + margin;
    if (y < work.top) y = work.top + margin;
    return POINT{x, y};
}

constexpr int ScaleDip(int dip, UINT dpi) noexcept {
    const UINT d = (dpi >= 96u) ? dpi : 96u;
    return static_cast<int>((static_cast<long long>(dip) * static_cast<long long>(d) + 48ll) /
                            96ll);
}

// Linear lightening toward white by `pct` percent (hover lift).
constexpr UINT32 LightenRgb(UINT32 rgb, int pct) noexcept {
    const UINT32 p = static_cast<UINT32>(pct < 0 ? 0 : (pct > 100 ? 100 : pct));
    const UINT32 r = ((rgb >> 16) & 0xFFu) * (100u - p) / 100u + (255u * p) / 100u;
    const UINT32 g = ((rgb >> 8) & 0xFFu) * (100u - p) / 100u + (255u * p) / 100u;
    const UINT32 b = (rgb & 0xFFu) * (100u - p) / 100u + (255u * p) / 100u;
    return (r << 16) | (g << 8) | b;
}

// Linear darkening toward black by `pct` percent (pressed sink).
constexpr UINT32 DarkenRgb(UINT32 rgb, int pct) noexcept {
    const UINT32 p = static_cast<UINT32>(pct < 0 ? 0 : (pct > 100 ? 100 : pct));
    const UINT32 r = ((rgb >> 16) & 0xFFu) * (100u - p) / 100u;
    const UINT32 g = ((rgb >> 8) & 0xFFu) * (100u - p) / 100u;
    const UINT32 b = (rgb & 0xFFu) * (100u - p) / 100u;
    return (r << 16) | (g << 8) | b;
}

// The accent face per push state: hover lifts 12%, pressed sinks 16%. Both
// deltas are the audit's numbers and stay distinct from the normal fill, so the
// primary/IDOK button no longer paints one flat color in all three states.
constexpr UINT32 PrimaryHoverFill(UINT32 accent) noexcept { return LightenRgb(accent, 12); }
constexpr UINT32 PrimaryPressedFill(UINT32 accent) noexcept { return DarkenRgb(accent, 16); }

// ---- control kinds ---------------------------------------------------------

enum class PushKind : int {
    Normal = 0,
    Primary = 1,
    Danger = 2,
    Heart = 3,
};

enum class ToggleKind : int {
    Checkbox = 0,
    Radio = 1,
};

enum class StatusPillKind : int {
    Danger = 0,
    Warning = 1,
    Ready = 2,
    Neutral = 3,
};

struct StatusPillColors {
    UINT32 fill = 0;
    UINT32 ink = 0;
    UINT32 stroke = 0;
};

// Semantic pill palette. warning_fill/warning_ink are composited here because
// the frozen ThemeTokens prefix carries no warning pair yet (audit §4.3 adds
// them as tail tokens); until then the amber state_busy token is blended over
// the card at a fill weight and toward the primary ink at a text weight, which
// keeps the pill AA-readable on all three themes.
inline StatusPillColors StatusPillPalette(StatusPillKind kind, const ThemeTokens& t) noexcept {
    StatusPillColors c{};
    switch (kind) {
        case StatusPillKind::Danger:
            c.fill = t.danger_fill;
            c.ink = t.danger_ink;
            c.stroke = t.danger_stroke;
            break;
        case StatusPillKind::Warning:
            // 261227 1H-fix (W1R3 F-17): the warning family landed as tail
            // tokens in T2-1G, so the pill reads them directly.
            c.fill = t.warning_fill;
            c.ink = t.warning_ink;
            c.stroke = t.warning_stroke;
            break;
        case StatusPillKind::Ready:
            c.fill = t.accent_subtle;
            c.ink = t.state_ready;
            c.stroke = ::ui::BlendOver(t.state_ready, 0.55f, t.surface_card);
            break;
        case StatusPillKind::Neutral:
        default:
            c.fill = t.surface_elevated;
            c.ink = t.text_secondary;
            c.stroke = t.border_strong;
            break;
    }
    return c;
}

// ---- DPI without the dpi module (this header stays self-contained) ---------

inline UINT SystemDpiForMonitor() noexcept {
    HDC screen = ::GetDC(nullptr);
    if (screen == nullptr) return 96u;
    const int dpi = ::GetDeviceCaps(screen, LOGPIXELSY);
    ::ReleaseDC(nullptr, screen);
    return dpi >= 96 ? static_cast<UINT>(dpi) : 96u;
}

inline UINT DpiOfWindow(HWND hwnd) noexcept {
    using GetDpiForWindowFn = UINT(WINAPI*)(HWND);
    static const GetDpiForWindowFn fn = reinterpret_cast<GetDpiForWindowFn>(
        ::GetProcAddress(::GetModuleHandleW(L"user32.dll"), "GetDpiForWindow"));
    if (fn == nullptr || hwnd == nullptr || ::IsWindow(hwnd) == FALSE) return SystemDpiForMonitor();
    const UINT dpi = fn(hwnd);
    return dpi >= 96 ? dpi : SystemDpiForMonitor();
}

// ---- ChromeKitResources: one cached GDI/COM set per (dialog, theme, DPI) ----

// Bounded color caches. A paint asks for a color, the cache answers the same
// HBRUSH/HPEN on every later paint, so a control that repaints 60 times per
// second allocates nothing. Bounds are deliberately small: an exhausted cache
// declines (paint falls back to the dialog face) instead of growing forever.
class ChromeBrushCache {
public:
    ChromeBrushCache() = default;
    ChromeBrushCache(const ChromeBrushCache&) = delete;
    ChromeBrushCache& operator=(const ChromeBrushCache&) = delete;
    ~ChromeBrushCache() { Reset(); }

    HBRUSH Get(COLORREF rgb) {
        for (int i = 0; i < count_; ++i) {
            if (entries_[i].rgb == rgb) return entries_[i].brush;
        }
        if (count_ >= kCapacity) return nullptr;
        HBRUSH brush = ::CreateSolidBrush(rgb);
        if (brush == nullptr) return nullptr;
        entries_[count_].rgb = rgb;
        entries_[count_].brush = brush;
        ++count_;
        return brush;
    }

    void Reset() noexcept {
        for (int i = 0; i < count_; ++i) {
            if (entries_[i].brush != nullptr) ::DeleteObject(entries_[i].brush);
            entries_[i] = Entry{};
        }
        count_ = 0;
    }

private:
    static constexpr int kCapacity = 24;
    struct Entry {
        COLORREF rgb = 0;
        HBRUSH brush = nullptr;
    };
    Entry entries_[kCapacity] = {};
    int count_ = 0;
};

class ChromePenCache {
public:
    ChromePenCache() = default;
    ChromePenCache(const ChromePenCache&) = delete;
    ChromePenCache& operator=(const ChromePenCache&) = delete;
    ~ChromePenCache() { Reset(); }

    HPEN Get(COLORREF rgb, int width) {
        const int w = width > 0 ? width : 1;
        for (int i = 0; i < count_; ++i) {
            if (entries_[i].rgb == rgb && entries_[i].width == w) return entries_[i].pen;
        }
        if (count_ >= kCapacity) return nullptr;
        HPEN pen = ::CreatePen(PS_SOLID, w, rgb);
        if (pen == nullptr) return nullptr;
        entries_[count_].rgb = rgb;
        entries_[count_].width = w;
        entries_[count_].pen = pen;
        ++count_;
        return pen;
    }

    void Reset() noexcept {
        for (int i = 0; i < count_; ++i) {
            if (entries_[i].pen != nullptr) ::DeleteObject(entries_[i].pen);
            entries_[i] = Entry{};
        }
        count_ = 0;
    }

private:
    static constexpr int kCapacity = 16;
    struct Entry {
        COLORREF rgb = 0;
        int width = 0;
        HPEN pen = nullptr;
    };
    Entry entries_[kCapacity] = {};
    int count_ = 0;
};

// One shared Direct2D factory for the kit. Wave 1 unit 1A owns the process-wide
// graphics context; when it lands, main.cpp hands that factory over once via
// SetSharedD2DFactory, and every kit paint reuses it. Until then the kit keeps
// a single lazily created factory of its own (never one per paint).
inline ID2D1Factory*& SharedFactorySlot() noexcept {
    static ID2D1Factory* factory = nullptr;
    return factory;
}

// 261227 1H-fix (W1R3 F-20): the slot OWNS its reference. The caller may shut
// its graphics context down at any time, so the kit AddRefs on adopt and
// releases the previous factory instead of holding a raw borrowed pointer.
inline void SetSharedD2DFactory(ID2D1Factory* factory) noexcept {
    ID2D1Factory*& slot = SharedFactorySlot();
    if (factory != nullptr) factory->AddRef();
    if (slot != nullptr) slot->Release();
    slot = factory;
}

inline ID2D1Factory* EnsureFactory() noexcept {
    ID2D1Factory*& slot = SharedFactorySlot();
    if (slot != nullptr) return slot;
    ID2D1Factory* created = nullptr;
    if (SUCCEEDED(::D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED,
                                      __uuidof(ID2D1Factory), nullptr,
                                      reinterpret_cast<void**>(&created))) &&
        created != nullptr) {
        slot = created;
    }
    return slot;
}

class ChromeKitResources {
public:
    ChromeKitResources() = default;
    ChromeKitResources(const ChromeKitResources&) = delete;
    ChromeKitResources& operator=(const ChromeKitResources&) = delete;
    ~ChromeKitResources() { Release(); }

    // Rebuilds only when the theme key or the DPI moved. Colors are cached
    // lazily after this, so a theme cycle costs one reset, not one set per
    // control per repaint.
    bool Acquire(const ThemeTokens& t, UINT dpi) {
        const char* key = t.key != nullptr ? t.key : "fluent";
        if (ready_ && dpi_ == dpi && key_ == key) return true;
        Release();
        key_ = key;
        dpi_ = dpi;
        font_ = CreateUiFont(dpi);
        ready_ = true;
        if (target_ == nullptr) {
            if (ID2D1Factory* factory = EnsureFactory()) {
                factory->CreateDCRenderTarget(&kTargetProps, &target_);
            }
        }
        return ready_;
    }

    void Release() noexcept {
        brushes_.Reset();
        pens_.Reset();
        if (brush_ != nullptr) {
            brush_->Release();
            brush_ = nullptr;
        }
        if (target_ != nullptr) {
            target_->Release();
            target_ = nullptr;
        }
        // 261231_P2 (FIX-061 companion): a release reached with an unbalanced
        // selection must neither delete a still-selected DIB nor delete the DC
        // with it selected, and the handle must never outlive its DC. On the
        // balanced path old_bitmap_ is already null, so this is a no-op.
        if (mem_dc_ != nullptr && old_bitmap_ != nullptr) {
            ::SelectObject(mem_dc_, old_bitmap_);
        }
        old_bitmap_ = nullptr;
        if (dib_ != nullptr) {
            ::DeleteObject(dib_);
            dib_ = nullptr;
        }
        if (mem_dc_ != nullptr) {
            ::DeleteDC(mem_dc_);
            mem_dc_ = nullptr;
        }
        if (font_ != nullptr) {
            ::DeleteObject(font_);
            font_ = nullptr;
        }
        key_.clear();
        dpi_ = 0;
        ready_ = false;
        buf_w_ = 0;
        buf_h_ = 0;
    }

    bool ready() const noexcept { return ready_; }
    UINT dpi() const noexcept { return dpi_; }
    HFONT ui_font() const noexcept { return font_; }

    HBRUSH Brush(UINT32 rgb) { return brushes_.Get(::ui::GdiOf(rgb)); }
    HPEN Pen(UINT32 rgb, int width) { return pens_.Get(::ui::GdiOf(rgb), width); }

    // The cached DC render target, bound to the memory DC for this paint. A
    // target that lost its device is dropped and recreated on the next paint.
    ID2D1RenderTarget* BindTarget(HDC dc, const RECT& rc) noexcept {
        if (target_ == nullptr) {
            if (ID2D1Factory* factory = EnsureFactory()) {
                factory->CreateDCRenderTarget(&kTargetProps, &target_);
            }
        }
        if (target_ == nullptr) return nullptr;
        if (FAILED(target_->BindDC(dc, &rc))) {
            target_->Release();
            target_ = nullptr;
            return nullptr;
        }
        target_->SetDpi(96.0f, 96.0f);
        target_->SetTransform(D2D1::Matrix3x2F::Identity());
        return target_;
    }

    // 261227 1H-fix (W1R3 F-13): D2DERR_RECREATE_TARGET and every other EndDraw
    // failure route here, so the next paint binds (and if needed creates) a
    // fresh target instead of drawing into a lost device forever.
    void DropD2DTarget() noexcept {
        if (brush_ != nullptr) {
            brush_->Release();
            brush_ = nullptr;
        }
        if (target_ != nullptr) {
            target_->Release();
            target_ = nullptr;
        }
    }

    ID2D1SolidColorBrush* MutableBrush(ID2D1RenderTarget* rt, UINT32 rgb) noexcept {
        if (rt == nullptr) return nullptr;
        const D2D1_COLOR_F color = ::ui::ColorFromHex(rgb, 1.0f);
        if (brush_ == nullptr && FAILED(rt->CreateSolidColorBrush(color, &brush_))) {
            return nullptr;
        }
        if (brush_ != nullptr) brush_->SetColor(color);
        return brush_;
    }

    // Offscreen buffer: created when the control grows, reused otherwise.
    HDC BeginBuffer(int width, int height) {
        if (width <= 0 || height <= 0) return nullptr;
        if (mem_dc_ == nullptr) mem_dc_ = ::CreateCompatibleDC(nullptr);
        if (mem_dc_ == nullptr) return nullptr;
        // 261231_P2 (FIX-061): an unbalanced painter (a second BeginBuffer
        // without the matching EndBuffer) must never DeleteObject a still-
        // selected DIB nor overwrite the handle that restores the stock
        // bitmap. Put the previous selection back before any reallocation;
        // on the balanced path old_bitmap_ is null and this is a no-op.
        if (old_bitmap_ != nullptr) {
            ::SelectObject(mem_dc_, old_bitmap_);
            old_bitmap_ = nullptr;
        }
        if (dib_ == nullptr || width > buf_w_ || height > buf_h_) {
            if (dib_ != nullptr) {
                ::DeleteObject(dib_);
                dib_ = nullptr;
            }
            BITMAPINFO bi{};
            bi.bmiHeader.biSize = sizeof(bi.bmiHeader);
            bi.bmiHeader.biWidth = width;
            bi.bmiHeader.biHeight = -height;
            bi.bmiHeader.biPlanes = 1;
            bi.bmiHeader.biBitCount = 32;
            bi.bmiHeader.biCompression = BI_RGB;
            dib_ = ::CreateDIBSection(mem_dc_, &bi, DIB_RGB_COLORS, nullptr, nullptr, 0);
            buf_w_ = width;
            buf_h_ = height;
        }
        if (dib_ == nullptr) return nullptr;
        old_bitmap_ = ::SelectObject(mem_dc_, dib_);
        return mem_dc_;
    }

    void EndBuffer(HDC target, int width, int height) noexcept {
        if (mem_dc_ == nullptr || target == nullptr) return;
        ::BitBlt(target, 0, 0, width, height, mem_dc_, 0, 0, SRCCOPY);
        if (old_bitmap_ != nullptr) {
            ::SelectObject(mem_dc_, old_bitmap_);
            old_bitmap_ = nullptr;
        }
    }

private:
    static HFONT CreateUiFont(UINT dpi) noexcept {
        NONCLIENTMETRICSW ncm{};
        ncm.cbSize = sizeof(ncm);
        bool have = false;
        // The ForDpi variant returns the font already scaled for this DPI; the
        // plain query would hand back a primary-monitor-scaled height that a
        // second scale would blow up quadratically (audit P0-07).
        using SpiForDpiFn = BOOL(WINAPI*)(UINT, UINT, PVOID, UINT, UINT);
        static const SpiForDpiFn spi_for_dpi = reinterpret_cast<SpiForDpiFn>(
            ::GetProcAddress(::GetModuleHandleW(L"user32.dll"), "SystemParametersInfoForDpi"));
        if (spi_for_dpi != nullptr) {
            have = spi_for_dpi(SPI_GETNONCLIENTMETRICS, sizeof(ncm), &ncm, 0, dpi) != FALSE;
        }
        if (!have) {
            have = ::SystemParametersInfoW(SPI_GETNONCLIENTMETRICS, sizeof(ncm), &ncm, 0) != FALSE;
            if (have && dpi != 96u) {
                ncm.lfMessageFont.lfHeight =
                    ::MulDiv(ncm.lfMessageFont.lfHeight, static_cast<int>(dpi), 96);
            }
        }
        if (!have) {
            ncm.lfMessageFont.lfHeight = -::MulDiv(9, static_cast<int>(dpi), 72);
            ncm.lfMessageFont.lfWeight = FW_NORMAL;
            ::lstrcpynW(ncm.lfMessageFont.lfFaceName, L"Segoe UI",
                        LF_FACESIZE);
        }
        return ::CreateFontIndirectW(&ncm.lfMessageFont);
    }

    static inline const D2D1_RENDER_TARGET_PROPERTIES kTargetProps =
        D2D1::RenderTargetProperties(D2D1_RENDER_TARGET_TYPE_DEFAULT,
                                     D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM,
                                                       D2D1_ALPHA_MODE_IGNORE),
                                     96.0f, 96.0f, D2D1_RENDER_TARGET_USAGE_NONE,
                                     D2D1_FEATURE_LEVEL_DEFAULT);

    ChromeBrushCache brushes_;
    ChromePenCache pens_;
    ID2D1DCRenderTarget* target_ = nullptr;
    ID2D1SolidColorBrush* brush_ = nullptr;
    HDC mem_dc_ = nullptr;
    HBITMAP dib_ = nullptr;
    HGDIOBJ old_bitmap_ = nullptr;
    HFONT font_ = nullptr;
    std::string key_;
    UINT dpi_ = 0;
    int buf_w_ = 0;
    int buf_h_ = 0;
    bool ready_ = false;
};

// ---- per-dialog state ------------------------------------------------------

struct DialogChromeState {
    ThemeTokens tokens = ::ui::GetThemeTokens(::ui::ThemeId::Fluent);
    UINT dpi = 96;
    // The plate color a control clears its corners with (the dialog face).
    UINT32 plate_rgb = tokens.surface_canvas;
    int corner_pref = kCornerDefault;
    bool theme_apply_active = false; // re-entrancy guard while re-theming
    bool installed = false;          // ApplyDialogChrome succeeded
    // 261227 1H-fix (W1R3 F-05): an explicit latch, because `dpi == 0` can
    // never fire once the member default is 96 - the lazy path silently kept
    // Fluent tokens and 96-DPI metrics on a scaled monitor.
    bool initialized = false;
    ChromeKitResources resources;
};

inline constexpr UINT_PTR kSubclassRootCleanup = 0xDC00;
inline LRESULT CALLBACK RootCleanupProc(HWND, UINT, WPARAM, LPARAM, UINT_PTR, DWORD_PTR);

// 261227 1H-fix (W1R3 F-06): a root that never called ApplyDialogChrome still
// owns a resource holder once any painter runs, so the kit installs its own
// WM_NCDESTROY bookkeeper the first time it materializes that root.
inline void InstallRootCleanup(HWND root) {
    ::SetWindowSubclass(root, RootCleanupProc, kSubclassRootCleanup, 0);
}

inline std::unordered_map<HWND, DialogChromeState>& StateMap() {
    static std::unordered_map<HWND, DialogChromeState> states;
    return states;
}

inline HWND RootOf(HWND hwnd) noexcept {
    if (hwnd == nullptr || ::IsWindow(hwnd) == FALSE) return nullptr;
    HWND root = ::GetAncestor(hwnd, GA_ROOT);
    return root != nullptr ? root : hwnd;
}

// Lazily materializes state for a control whose dialog never called
// ApplyDialogChrome (a standalone painter install). The root cleanup subclass
// installed here is what makes the state actually die with the root window.
inline DialogChromeState& EnsureState(HWND hwnd) {
    static DialogChromeState detached;
    const HWND root = RootOf(hwnd);
    // 261227 1H-fix (W1R3 F-23): never key the map on a null root.
    if (root == nullptr) return detached;
    DialogChromeState& state = StateMap()[root];
    if (!state.initialized) {
        state.dpi = DpiOfWindow(root);
        state.tokens = ::ui::GetActiveTheme();
        state.plate_rgb = state.tokens.surface_canvas;
        state.corner_pref = state.tokens.chrome.dwm_corner_preference;
        state.initialized = true;
        InstallRootCleanup(root);
    }
    return state;
}

inline void ReleaseState(HWND hwnd) noexcept {
    const auto it = StateMap().find(hwnd);
    if (it == StateMap().end()) return;
    it->second.resources.Release();
    StateMap().erase(it);
}

inline LRESULT CALLBACK RootCleanupProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp,
                                        UINT_PTR sub, DWORD_PTR /*ref*/) {
    if (msg == WM_NCDESTROY) {
        ::RemoveWindowSubclass(hwnd, RootCleanupProc, sub);
        ReleaseState(hwnd);
    }
    return ::DefSubclassProc(hwnd, msg, wp, lp);
}

} // namespace dialogchrome
} // namespace ui
} // namespace emebalachat
namespace emebalachat {
namespace ui {
namespace dialogchrome {

// ---- transient hover / pressed tracking (GUI thread only) ------------------

inline std::unordered_map<HWND, unsigned>& FlagMap() {
    static std::unordered_map<HWND, unsigned> flags;
    return flags;
}

inline constexpr unsigned kFlagHover = 1u;
inline constexpr unsigned kFlagDown = 2u;

inline bool HasFlag(HWND hwnd, unsigned flag) {
    const auto it = FlagMap().find(hwnd);
    return it != FlagMap().end() && (it->second & flag) != 0;
}

inline void SetFlag(HWND hwnd, unsigned flag, bool on) {
    unsigned& value = FlagMap()[hwnd];
    value = on ? (value | flag) : (value & ~flag);
    if (value == 0) FlagMap().erase(hwnd);
}

inline void DropFlags(HWND hwnd) { FlagMap().erase(hwnd); }

// Click-tracking: the control must see the mouse leave and capture changes, so
// a drag-out or Esc never leaves a button painted pressed.
inline void TrackHover(HWND hwnd) {
    TRACKMOUSEEVENT tme{};
    tme.cbSize = sizeof(tme);
    tme.dwFlags = TME_LEAVE;
    tme.hwndTrack = hwnd;
    ::TrackMouseEvent(&tme);
}

inline bool FocusVisualHidden(HWND hwnd) {
    return (LOWORD(::SendMessageW(hwnd, WM_QUERYUISTATE, 0, 0)) & UISF_HIDEFOCUS) != 0;
}

// 261227 5A (audit §2.3 P2-12): the UI-locale direction seam the rest of the
// app already drives (bidi_utils IsRtlLocale over I18n::GetCurrentLocale, the
// same predicate about_window.cpp and explain_popover_window.cpp use). True
// for the 7 RTL UI locales ar/fa/ur/he/ug/ps/sd.
inline bool IsUiRtl() {
    return emebalachat::IsRtlLocale(emebalachat::I18n::GetCurrentLocale());
}

inline bool IsRtl(HWND hwnd) {
    // 261227 5A: the per-window layout mirror stays, and the UI-locale
    // direction joins it so the 7 RTL locales mirror every painter without a
    // WS_EX_LAYOUTRTL window style. LTR locales keep the exact old result.
    return (::GetWindowLongW(hwnd, GWL_EXSTYLE) & WS_EX_LAYOUTRTL) != 0 ||
           IsUiRtl();
}

// ---- paint primitives: Direct2D when the DC target binds, GDI otherwise -----

struct ChromePaint {
    HWND hwnd = nullptr;
    HDC dc = nullptr;
    // 261229 (language-picker crash fix): mutable — EndDraw() is const but
    // MUST clear our raw copy when the holder drops the device (see EndDraw).
    mutable ID2D1RenderTarget* rt = nullptr;
    ChromeKitResources* res = nullptr;
    DialogChromeState* state = nullptr;
    const ThemeTokens* t = nullptr;
    UINT dpi = 96;
    RECT client = {};

    int Width() const { return static_cast<int>(client.right - client.left); }
    int Height() const { return static_cast<int>(client.bottom - client.top); }
    bool d2d() const { return rt != nullptr; }

    void FillRectRgb(const RECT& rc, UINT32 rgb) const {
        if (dc == nullptr || res == nullptr) return;
        if (HBRUSH brush = res->Brush(rgb)) {
            ::FillRect(dc, &rc, brush);
        }
    }

    void FillRound(const RECT& rc, int radius, UINT32 rgb) const {
        if (dc == nullptr || res == nullptr) return;
        // 261227 1H-fix (W1R3 F-21): the D2D path needs no GDI brush, so a
        // saturated brush cache can no longer silently drop a fill.
        if (rt != nullptr) {
            if (ID2D1SolidColorBrush* d2d = res->MutableBrush(rt, rgb)) {
                const D2D1_ROUNDED_RECT rr = D2D1::RoundedRect(
                    D2D1::RectF(static_cast<float>(rc.left), static_cast<float>(rc.top),
                                static_cast<float>(rc.right), static_cast<float>(rc.bottom)),
                    static_cast<float>(radius), static_cast<float>(radius));
                rt->FillRoundedRectangle(rr, d2d);
            }
            return;
        }
        HBRUSH brush = res->Brush(rgb);
        if (brush == nullptr) return;
        HGDIOBJ old_brush = ::SelectObject(dc, brush);
        HGDIOBJ old_pen = ::SelectObject(dc, ::GetStockObject(NULL_PEN));
        if (radius > 0) {
            ::RoundRect(dc, rc.left, rc.top, rc.right, rc.bottom, radius * 2, radius * 2);
        } else {
            ::Rectangle(dc, rc.left, rc.top, rc.right, rc.bottom);
        }
        ::SelectObject(dc, old_pen);
        ::SelectObject(dc, old_brush);
    }

    void FillEllipse(const RECT& rc, UINT32 rgb) const {
        if (dc == nullptr || res == nullptr) return;
        if (rt != nullptr) {
            if (ID2D1SolidColorBrush* d2d = res->MutableBrush(rt, rgb)) {
                const D2D1_ELLIPSE el = D2D1::Ellipse(
                    D2D1::Point2F((rc.left + rc.right) * 0.5f, (rc.top + rc.bottom) * 0.5f),
                    (rc.right - rc.left) * 0.5f, (rc.bottom - rc.top) * 0.5f);
                rt->FillEllipse(el, d2d);
            }
            return;
        }
        HBRUSH brush = res->Brush(rgb);
        if (brush == nullptr) return;
        HGDIOBJ old_brush = ::SelectObject(dc, brush);
        HGDIOBJ old_pen = ::SelectObject(dc, ::GetStockObject(NULL_PEN));
        ::Ellipse(dc, rc.left, rc.top, rc.right, rc.bottom);
        ::SelectObject(dc, old_pen);
        ::SelectObject(dc, old_brush);
    }

    void StrokeRound(const RECT& rc, int radius, UINT32 rgb, int width) const {
        if (dc == nullptr || res == nullptr) return;
        const int w = width > 0 ? width : 1;
        if (rt != nullptr) {
            if (ID2D1SolidColorBrush* d2d = res->MutableBrush(rt, rgb)) {
                const float half = w * 0.5f;
                const D2D1_ROUNDED_RECT rr = D2D1::RoundedRect(
                    D2D1::RectF(rc.left + half, rc.top + half, rc.right - half,
                                rc.bottom - half),
                    static_cast<float>(radius), static_cast<float>(radius));
                rt->DrawRoundedRectangle(rr, d2d, static_cast<float>(w));
            }
            return;
        }
        HPEN pen = res->Pen(rgb, w);
        if (pen == nullptr) return;
        HGDIOBJ old_pen = ::SelectObject(dc, pen);
        HGDIOBJ old_brush = ::SelectObject(dc, ::GetStockObject(NULL_BRUSH));
        const int inset = w / 2;
        if (radius > 0) {
            ::RoundRect(dc, rc.left + inset, rc.top + inset, rc.right - inset,
                        rc.bottom - inset, radius * 2, radius * 2);
        } else {
            ::Rectangle(dc, rc.left + inset, rc.top + inset, rc.right - inset,
                        rc.bottom - inset);
        }
        ::SelectObject(dc, old_brush);
        ::SelectObject(dc, old_pen);
    }

    void StrokeEllipse(const RECT& rc, UINT32 rgb, int width) const {
        if (dc == nullptr || res == nullptr) return;
        const int w = width > 0 ? width : 1;
        if (rt != nullptr) {
            if (ID2D1SolidColorBrush* d2d = res->MutableBrush(rt, rgb)) {
                const float half = w * 0.5f;
                const D2D1_ELLIPSE el = D2D1::Ellipse(
                    D2D1::Point2F((rc.left + rc.right) * 0.5f, (rc.top + rc.bottom) * 0.5f),
                    (rc.right - rc.left) * 0.5f - half,
                    (rc.bottom - rc.top) * 0.5f - half);
                rt->DrawEllipse(el, d2d, static_cast<float>(w));
            }
            return;
        }
        HPEN pen = res->Pen(rgb, w);
        if (pen == nullptr) return;
        HGDIOBJ old_pen = ::SelectObject(dc, pen);
        HGDIOBJ old_brush = ::SelectObject(dc, ::GetStockObject(NULL_BRUSH));
        ::Ellipse(dc, rc.left, rc.top, rc.right, rc.bottom);
        ::SelectObject(dc, old_brush);
        ::SelectObject(dc, old_pen);
    }

    void Line(int x0, int y0, int x1, int y1, UINT32 rgb, int width) const {
        if (dc == nullptr || res == nullptr) return;
        const int w = width > 0 ? width : 1;
        if (rt != nullptr) {
            if (ID2D1SolidColorBrush* d2d = res->MutableBrush(rt, rgb)) {
                rt->DrawLine(D2D1::Point2F(static_cast<float>(x0), static_cast<float>(y0)),
                             D2D1::Point2F(static_cast<float>(x1), static_cast<float>(y1)),
                             d2d, static_cast<float>(w));
            }
            return;
        }
        HPEN pen = res->Pen(rgb, w);
        if (pen == nullptr) return;
        HGDIOBJ old_pen = ::SelectObject(dc, pen);
        ::MoveToEx(dc, x0, y0, nullptr);
        ::LineTo(dc, x1, y1);
        ::SelectObject(dc, old_pen);
    }

    // Caption / label text. Uses the control's own font (so dialogs keep their
    // typography) with themed ink; the kit font is the fallback.
    void Text(const wchar_t* text, const RECT& rc_box, UINT32 ink, UINT flags) const {
        if (dc == nullptr || text == nullptr || text[0] == L'\0') return;
        HGDIOBJ old_font = nullptr;
        HFONT control_font = reinterpret_cast<HFONT>(::SendMessageW(hwnd, WM_GETFONT, 0, 0));
        if (control_font == nullptr && res != nullptr) control_font = res->ui_font();
        if (control_font != nullptr) old_font = ::SelectObject(dc, control_font);
        const int old_mode = ::SetBkMode(dc, TRANSPARENT);
        const COLORREF old_color = ::SetTextColor(dc, ::ui::GdiOf(ink));
        RECT box = rc_box;
        ::DrawTextW(dc, text, -1, &box, flags);
        ::SetTextColor(dc, old_color);
        ::SetBkMode(dc, old_mode);
        if (old_font != nullptr) ::SelectObject(dc, old_font);
    }

    void BeginDraw() const {
        if (rt != nullptr) rt->BeginDraw();
    }
    // 261227 1H-fix (W1R3 F-13): a failed EndDraw drops the device so the next
    // paint can recreate it; the GDI fallback already covers the interim.
    // 261229 (language-picker crash root cause): the DropD2DTarget() releases
    // the render target the holder owns — OUR raw copy must be cleared in the
    // same breath. Callers that BeginDraw() again after a failed EndDraw
    // (layered palette faces) otherwise call BeginDraw on freed memory, whose
    // recycled vtable slot happened to be 0 -> CALL 0 -> 0xC0000005 in WM_PAINT.
    HRESULT EndDraw() const {
        if (rt == nullptr) return S_OK;
        const HRESULT hr = rt->EndDraw();
        if (FAILED(hr) && res != nullptr) {
            res->DropD2DTarget();
            rt = nullptr;
        }
        return hr;
    }
};

// Resolves the state/resources/target triple for one control paint. Returns
// false when the resources declined, so the caller hands the message back to
// the native class instead of leaving a blank control.
inline bool BeginControlPaint(HWND hwnd, ChromePaint& paint) {
    DialogChromeState& state = EnsureState(hwnd);
    if (!state.resources.Acquire(state.tokens, state.dpi)) return false;
    RECT rc{};
    if (::GetClientRect(hwnd, &rc) == FALSE) return false;
    paint.hwnd = hwnd;
    paint.res = &state.resources;
    paint.state = &state;
    paint.t = &state.tokens;
    paint.dpi = state.dpi;
    paint.client = rc;
    paint.dc = state.resources.BeginBuffer(paint.Width(), paint.Height());
    if (paint.dc == nullptr) return false;
    paint.rt = state.resources.BindTarget(paint.dc, rc);
    return true;
}

// The geometry half of a control paint runs inside BeginDraw/EndDraw, the text
// half after EndDraw on the same memory DC.
struct ControlPaintScope {
    ChromePaint paint;
    explicit ControlPaintScope(HDC out) : out_(out) {}
    ~ControlPaintScope() {
        if (!ok_) return;
        if (paint.res != nullptr) {
            paint.res->EndBuffer(out_, paint.Width(), paint.Height());
        }
    }
    ControlPaintScope(const ControlPaintScope&) = delete;
    ControlPaintScope& operator=(const ControlPaintScope&) = delete;
    bool Begin(HWND hwnd) {
        if (out_ == nullptr || hwnd == nullptr) return false;
        if (!BeginControlPaint(hwnd, paint)) return false;
        ok_ = true;
        return true;
    }
    HDC out_ = nullptr;
    bool ok_ = false;
};

} // namespace dialogchrome
} // namespace ui
} // namespace emebalachat
namespace emebalachat {
namespace ui {
namespace dialogchrome {

// ---- pure state palettes (headless-testable; no Win32 calls) ----------------

inline int PushStateOf(HWND hwnd) {
    const LONG style = ::GetWindowLongW(hwnd, GWL_STYLE);
    if ((style & WS_DISABLED) != 0) return 3;
    if (HasFlag(hwnd, kFlagDown) || (::SendMessageW(hwnd, BM_GETSTATE, 0, 0) & BST_PUSHED) != 0) {
        return 2;
    }
    if (HasFlag(hwnd, kFlagHover)) return 1;
    return 0;
}

inline UINT32 PushFillRgb(PushKind kind, int state, const ThemeTokens& t) noexcept {
    if (state == 3) return t.surface_pressed;
    if (kind == PushKind::Primary) {
        if (state == 2) return PrimaryPressedFill(t.accent_primary);
        if (state == 1) return PrimaryHoverFill(t.accent_primary);
        return t.accent_primary;
    }
    if (kind == PushKind::Danger) {
        // 261227 1H-fix (W1R3 F-15): danger hover and pressed were identical.
        if (state == 2) return DarkenRgb(t.danger_hover, 14);
        return state == 0 ? t.danger_fill : t.danger_hover;
    }
    if (state == 2) return t.surface_pressed;
    if (state == 1) return t.surface_hover;
    return t.surface_elevated;
}

inline UINT32 PushInkRgb(PushKind kind, int state, const ThemeTokens& t) noexcept {
    if (state == 3) return t.text_dim;
    switch (kind) {
        case PushKind::Primary: return t.accent_ink;
        case PushKind::Danger:  return t.danger_ink;
        case PushKind::Heart:   return t.text_primary;
        case PushKind::Normal:
        default:                return t.text_primary;
    }
}

// 0 = frameless (accent and disabled faces carry no outline).
inline UINT32 PushBorderRgb(PushKind kind, int state, const ThemeTokens& t) noexcept {
    if (state == 3 || kind == PushKind::Primary) return 0;
    return kind == PushKind::Danger ? t.danger_stroke : t.border_strong;
}

// Dialog control radius in DIP. The per-theme chrome style is the authority:
// Fluent 5, Editorial 2, Monolith 0 (a square, heritage surface).
inline int DialogControlRadiusDip(const ThemeTokens& t) noexcept {
    const float radius = t.chrome.hub_control_radius;
    return radius <= 0.0f ? 0 : static_cast<int>(radius + 0.5f);
}

// ---- push buttons ----------------------------------------------------------

inline bool PaintPushButton(HWND hwnd, HDC out, PushKind kind) {
    ControlPaintScope scope(out);
    if (!scope.Begin(hwnd)) return false;
    ChromePaint& p = scope.paint;
    const ThemeTokens& t = *p.t;
    const int state = PushStateOf(hwnd);
    const int radius = t.chrome.hub_control_radius <= 0.0f
                           ? 0
                           : ScaleDip(DialogControlRadiusDip(t), p.dpi);

    p.FillRectRgb(p.client, p.state->plate_rgb);
    p.BeginDraw();
    RECT body = p.client;
    ::InflateRect(&body, -1, -1);
    p.FillRound(body, radius, PushFillRgb(kind, state, t));
    const UINT32 border = PushBorderRgb(kind, state, t);
    if (border != 0) p.StrokeRound(body, radius, border, 1);
    p.EndDraw();

    // Caption. The heart variant reserves a square glyph slot at the leading
    // edge; the caption re-centers over the remaining width.
    wchar_t text[256] = {};
    ::GetWindowTextW(hwnd, text, 255);
    const UINT32 ink = PushInkRgb(kind, state, t);
    // 261227 5A (audit §2.3 P2-12): under an RTL UI locale the heart glyph
    // slot moves to the trailing (right) edge and the caption re-centres over
    // the remaining width to its left.
    const bool rtl = IsRtl(hwnd);
    int icon_slot = 0;
    if (kind == PushKind::Heart) {
        icon_slot = p.Height();
        RECT glyph = rtl
            ? RECT{p.client.right - icon_slot, p.client.top + ScaleDip(4, p.dpi),
                   p.client.right - ScaleDip(4, p.dpi),
                   p.client.bottom - ScaleDip(4, p.dpi)}
            : RECT{p.client.left + ScaleDip(4, p.dpi),
                   p.client.top + ScaleDip(4, p.dpi),
                   p.client.left + icon_slot,
                   p.client.bottom - ScaleDip(4, p.dpi)};
        p.Text(L"\u2665", glyph, t.danger_stroke,
               DT_SINGLELINE | DT_CENTER | DT_VCENTER | DT_NOPREFIX |
                   (rtl ? DT_RTLREADING : 0u));
    }
    if (text[0] != L'\0') {
        const int pad = ScaleDip(6, p.dpi);
        RECT box = p.client;
        if (rtl) {
            box.left += pad;
            box.right -= pad + icon_slot;
        } else {
            box.left += pad + icon_slot;
            box.right -= pad;
        }
        // 261227 1H-fix (W1R3 F-11): DT_RTLREADING alone silently drops the
        // centring; the reading flag is additive.
        p.Text(text, box, ink,
               DT_SINGLELINE | DT_CENTER | DT_VCENTER | DT_END_ELLIPSIS | DT_NOPREFIX |
                   (rtl ? DT_RTLREADING : 0u));
    }

    // Keyboard focus ring (suppressed while the user hides focus visuals).
    if (state != 3 && ::GetFocus() == hwnd && !FocusVisualHidden(hwnd)) {
        RECT ring = p.client;
        ::InflateRect(&ring, -1, -1);
        p.BeginDraw();
        p.StrokeRound(ring, radius, t.focus_ring, ScaleDip(2, p.dpi));
        p.EndDraw();
    }
    return true;
}

// ---- check / radio toggles -------------------------------------------------

inline bool PaintToggle(HWND hwnd, HDC out, ToggleKind kind) {
    ControlPaintScope scope(out);
    if (!scope.Begin(hwnd)) return false;
    ChromePaint& p = scope.paint;
    const ThemeTokens& t = *p.t;
    const LONG style = ::GetWindowLongW(hwnd, GWL_STYLE);
    const bool disabled = (style & WS_DISABLED) != 0;
    const bool checked = (::SendMessageW(hwnd, BM_GETCHECK, 0, 0) & BST_CHECKED) != 0;
    const bool radio = kind == ToggleKind::Radio;

    const int box = ScaleDip(14, p.dpi);
    // 261227 1H-fix (W1R3 F-16): clear the plate before the size bail-out, so a
    // too-small toggle cannot BitBlt the previous control's pixels.
    p.FillRectRgb(p.client, p.state->plate_rgb);
    if (p.Width() < box + 2 || p.Height() < 2) return true;
    const int top = p.client.top + (p.Height() - box) / 2;
    const bool rtl = IsRtl(hwnd);
    const int left = rtl ? p.client.right - box - 1 : p.client.left + 1;
    RECT brc{left, top, left + box, top + box};

    const UINT32 box_border = disabled ? t.text_dim : t.border_strong;
    const UINT32 box_fill = checked ? (disabled ? t.surface_pressed : t.accent_primary)
                                    : p.state->plate_rgb;
    int radius = 0;
    if (!radio && t.chrome.hub_control_radius > 0.0f) {
        const float box_radius = t.chrome.hub_control_radius > 3.0f
                                     ? 3.0f
                                     : t.chrome.hub_control_radius;
        radius = ScaleDip(static_cast<int>(box_radius + 0.5f), p.dpi);
    }

    p.BeginDraw();
    if (radio) {
        p.FillEllipse(brc, box_fill);
        p.StrokeEllipse(brc, box_border, 1);
    } else {
        p.FillRound(brc, radius, box_fill);
        p.StrokeRound(brc, radius, box_border, 1);
    }
    if (checked) {
        const UINT32 mark = disabled ? t.text_dim : t.accent_ink;
        if (radio) {
            const int dot = ScaleDip(4, p.dpi);
            RECT drc{(brc.left + brc.right) / 2 - dot, (brc.top + brc.bottom) / 2 - dot,
                     (brc.left + brc.right) / 2 + dot, (brc.top + brc.bottom) / 2 + dot};
            p.FillEllipse(drc, mark);
        } else {
            const int inset = ScaleDip(3, p.dpi);
            const int cx = (brc.left + brc.right) / 2 - ScaleDip(1, p.dpi);
            const int cy = (brc.top + brc.bottom) / 2;
            const int width = ScaleDip(2, p.dpi);
            p.Line(brc.left + inset, cy, cx, brc.bottom - inset, mark, width);
            p.Line(cx, brc.bottom - inset, brc.right - inset, brc.top + inset, mark, width);
        }
    }
    p.EndDraw();

    wchar_t text[256] = {};
    ::GetWindowTextW(hwnd, text, 255);
    if (text[0] != L'\0') {
        const int gap = ScaleDip(7, p.dpi);
        RECT box_rc = p.client;
        if (rtl) {
            box_rc.right = brc.left - gap;
        } else {
            box_rc.left = brc.right + gap;
        }
        const UINT32 ink = disabled ? t.text_dim
                                    : (checked ? t.text_primary : t.text_secondary);
        p.Text(text, box_rc, ink,
               DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS | DT_NOPREFIX |
                   (rtl ? DT_RIGHT | DT_RTLREADING : DT_LEFT));
    }

    if (!disabled && ::GetFocus() == hwnd && !FocusVisualHidden(hwnd)) {
        RECT ring = p.client;
        ::InflateRect(&ring, -1, -1);
        p.BeginDraw();
        p.StrokeRound(ring, 0, t.focus_ring, ScaleDip(1, p.dpi));
        p.EndDraw();
    }
    return true;
}

// ---- tab strip -------------------------------------------------------------

inline bool PaintTabStrip(HWND hwnd, HDC out) {
    ControlPaintScope scope(out);
    if (!scope.Begin(hwnd)) return false;
    ChromePaint& p = scope.paint;
    const ThemeTokens& t = *p.t;
    const int count = static_cast<int>(::SendMessageW(hwnd, TCM_GETITEMCOUNT, 0, 0));
    const int active = count > 0 ? static_cast<int>(::SendMessageW(hwnd, TCM_GETCURSEL, 0, 0)) : -1;
    const int radius = t.chrome.hub_tab_radius <= 0.0f
                           ? 0
                           : ScaleDip(static_cast<int>(t.chrome.hub_tab_radius + 0.5f), p.dpi);
    // 261227 5A (audit §2.3 P2-12): under an RTL UI locale every painted tab
    // item rect mirrors horizontally inside the strip client, so the per-theme
    // pill/underline/top cap, the separators, the captions and the focus ring
    // flip together. The native TabControl keeps its LTR item rects for
    // selection indices; TabMirrorPointerX mirrors pointer x so a click on a
    // painted item still selects the same index.
    const bool rtl = IsUiRtl();
    const auto mirror_item = [&](RECT r) -> RECT {
        if (!rtl) return r;
        return RECT{p.client.left + p.client.right - r.right, r.top,
                    p.client.left + p.client.right - r.left, r.bottom};
    };

    int row_bottom = 0;
    for (int i = 0; i < count; ++i) {
        RECT item{};
        if (::SendMessageW(hwnd, TCM_GETITEMRECT, static_cast<WPARAM>(i),
                           reinterpret_cast<LPARAM>(&item)) != FALSE) {
            row_bottom = item.bottom > row_bottom ? item.bottom : row_bottom;
        }
    }

    p.FillRectRgb(p.client, p.state->plate_rgb);
    if (t.chrome.section_hairline && row_bottom > 0) {
        RECT hair{0, row_bottom - 1, p.client.right, row_bottom};
        p.FillRectRgb(hair, ::ui::BlendOver(t.border_subtle, t.border_subtle_alpha,
                                            p.state->plate_rgb));
    }
    p.BeginDraw();
    for (int i = 0; i < count; ++i) {
        RECT item{};
        if (::SendMessageW(hwnd, TCM_GETITEMRECT, static_cast<WPARAM>(i),
                           reinterpret_cast<LPARAM>(&item)) == FALSE) {
            continue;
        }
        item = mirror_item(item);
        const bool is_active = i == active;
        if (t.chrome.tab_indicator == 0) {
            if (is_active) {
                RECT pill = item;
                ::InflateRect(&pill, -2, -2);
                p.FillRound(pill, radius, t.accent_subtle);
            }
        } else if (t.chrome.tab_indicator == 1) {
            if (is_active) {
                p.Line(item.left + 4, item.bottom - 2, item.right - 4, item.bottom - 2,
                       t.accent_primary, ScaleDip(2, p.dpi));
            }
        } else {
            if (is_active) {
                p.Line(item.left + 2, item.top + 1, item.right - 2, item.top + 1,
                       t.accent_primary, ScaleDip(2, p.dpi));
            } else {
                p.Line(item.right - 1, item.top + 3, item.right - 1, item.bottom - 3,
                       ::ui::BlendOver(t.border_subtle, t.border_subtle_alpha,
                                       p.state->plate_rgb),
                       1);
            }
        }
    }
    p.EndDraw();

    for (int i = 0; i < count; ++i) {
        RECT item{};
        if (::SendMessageW(hwnd, TCM_GETITEMRECT, static_cast<WPARAM>(i),
                           reinterpret_cast<LPARAM>(&item)) == FALSE) {
            continue;
        }
        item = mirror_item(item);
        wchar_t text[96] = {};
        TCITEMW tci{};
        tci.mask = TCIF_TEXT;
        tci.pszText = text;
        tci.cchTextMax = 95;
        if (::SendMessageW(hwnd, TCM_GETITEMW, static_cast<WPARAM>(i),
                           reinterpret_cast<LPARAM>(&tci)) == FALSE) {
            continue;
        }
        const int pad = ScaleDip(4, p.dpi);
        RECT label = item;
        label.left += pad;
        label.right -= pad;
        p.Text(text, label, i == active ? t.text_primary : t.text_dim,
               DT_SINGLELINE | DT_CENTER | DT_VCENTER | DT_END_ELLIPSIS | DT_NOPREFIX |
                   (rtl ? DT_RTLREADING : 0u));
    }

    if (::GetFocus() == hwnd && active >= 0 && active < count && !FocusVisualHidden(hwnd)) {
        RECT item{};
        if (::SendMessageW(hwnd, TCM_GETITEMRECT, static_cast<WPARAM>(active),
                           reinterpret_cast<LPARAM>(&item)) != FALSE) {
            item = mirror_item(item);
            ::InflateRect(&item, -1, -1);
            p.BeginDraw();
            p.StrokeRound(item, 0, t.focus_ring, ScaleDip(1, p.dpi));
            p.EndDraw();
        }
    }
    return true;
}

// ---- combo boxes -----------------------------------------------------------

inline bool PaintComboBox(HWND hwnd, HDC out) {
    ControlPaintScope scope(out);
    if (!scope.Begin(hwnd)) return false;
    ChromePaint& p = scope.paint;
    const ThemeTokens& t = *p.t;
    const LONG style = ::GetWindowLongW(hwnd, GWL_STYLE);
    const bool disabled = (style & WS_DISABLED) != 0;
    const int radius = t.chrome.hub_control_radius <= 0.0f
                           ? 0
                           : ScaleDip(DialogControlRadiusDip(t), p.dpi);

    p.FillRectRgb(p.client, p.state->plate_rgb);
    p.BeginDraw();
    RECT body = p.client;
    ::InflateRect(&body, -1, -1);
    p.FillRound(body, radius, disabled ? t.surface_pressed : t.surface_elevated);
    p.StrokeRound(body, radius, disabled ? t.text_dim : t.border_strong, 1);
    p.EndDraw();

    const int chev = ScaleDip(18, p.dpi);
    const bool editable = ((::GetWindowLongW(hwnd, GWL_STYLE) & 0x0F) == CBS_DROPDOWN);
    wchar_t text[256] = {};
    const LRESULT sel = editable ? CB_ERR : ::SendMessageW(hwnd, CB_GETCURSEL, 0, 0);
    if (sel != CB_ERR) {
        const LRESULT len = ::SendMessageW(hwnd, CB_GETLBTEXTLEN, static_cast<WPARAM>(sel), 0);
        if (len > 0 && len < static_cast<LRESULT>(sizeof(text) / sizeof(text[0]))) {
            ::SendMessageW(hwnd, CB_GETLBTEXT, static_cast<WPARAM>(sel),
                           reinterpret_cast<LPARAM>(text));
        }
    }
    const bool rtl = IsRtl(hwnd);
    if (text[0] != L'\0') {
        const int pad = ScaleDip(6, p.dpi);
        RECT box = p.client;
        if (rtl) {
            box.left += chev;
        } else {
            box.right -= chev;
        }
        box.left += pad;
        box.right -= pad;
        p.Text(text, box, disabled ? t.text_dim : t.text_primary,
               DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS | DT_NOPREFIX |
                   (rtl ? DT_RIGHT | DT_RTLREADING : DT_LEFT));
    }
    if (!disabled) {
        const int cx = rtl ? p.client.left + chev / 2 : p.client.right - chev / 2;
        const int cy = (p.client.top + p.client.bottom) / 2;
        const int dx = ScaleDip(4, p.dpi);
        const int dy = ScaleDip(3, p.dpi);
        p.BeginDraw();
        p.Line(cx - dx, cy - dy, cx, cy + dy, t.text_dim, ScaleDip(1, p.dpi));
        p.Line(cx, cy + dy, cx + dx, cy - dy, t.text_dim, ScaleDip(1, p.dpi));
        p.EndDraw();
    }
    if (!disabled && ::GetFocus() == hwnd && !FocusVisualHidden(hwnd)) {
        RECT ring = p.client;
        ::InflateRect(&ring, -1, -1);
        p.BeginDraw();
        p.StrokeRound(ring, radius, t.focus_ring, ScaleDip(1, p.dpi));
        p.EndDraw();
    }
    return true;
}

// ---- edit frame ------------------------------------------------------------

// The EDIT control paints its own paper; the kit paints only the frame on top
// (the parent dialog answers WM_CTLCOLOREDIT with the same surface, so no white
// band can survive a repaint).
inline bool PaintEditFrame(HWND hwnd, HDC out) {
    ControlPaintScope scope(out);
    if (!scope.Begin(hwnd)) return false;
    ChromePaint& p = scope.paint;
    const ThemeTokens& t = *p.t;
    const bool disabled = (::GetWindowLongW(hwnd, GWL_STYLE) & WS_DISABLED) != 0;
    const bool focused = !disabled && ::GetFocus() == hwnd;
    const int radius = t.chrome.hub_control_radius <= 0.0f
                           ? 0
                           : ScaleDip(DialogControlRadiusDip(t), p.dpi);

    ::BitBlt(p.dc, 0, 0, p.Width(), p.Height(), out, 0, 0, SRCCOPY);
    p.BeginDraw();
    p.StrokeRound(p.client, radius, disabled ? t.text_dim : t.border_strong, 1);
    if (focused) {
        if (t.id == ::ui::ThemeId::Fluent) {
            // Fluent: a 2px accent underline at the bottom edge of the field.
            const int inset = ScaleDip(2, p.dpi);
            p.Line(p.client.left + inset + radius, p.client.bottom - 1,
                   p.client.right - inset - radius, p.client.bottom - 1,
                   t.accent_primary, ScaleDip(2, p.dpi));
        } else {
            // Editorial / Monolith: a 1px focus ring around the whole frame.
            p.StrokeRound(p.client, radius, t.focus_ring, ScaleDip(1, p.dpi));
        }
    }
    p.EndDraw();
    return true;
}

} // namespace dialogchrome
} // namespace ui
} // namespace emebalachat
namespace emebalachat {
namespace ui {
namespace dialogchrome {

// ---- painter subclasses (High Contrast delegates before anything else) ------

inline constexpr UINT_PTR kSubclassDialog = 0xDC01;
inline constexpr UINT_PTR kSubclassPush = 0xDC02;
inline constexpr UINT_PTR kSubclassToggle = 0xDC03;
inline constexpr UINT_PTR kSubclassTab = 0xDC04;
inline constexpr UINT_PTR kSubclassComboRole = 0xDC05;
inline constexpr UINT_PTR kSubclassEdit = 0xDC06;

// 261227 1H-fix (W1R3 F-01/F-07/F-18): one paint body per control, selected by
// a typed function pointer instead of a shared integer role table. The old table
// reused 0/3 for combo roles, so a combo body painted as a push button and its
// editable child painted as a radio. Each painter now names its own body.
using ControlPaintFn = bool (*)(HWND, HDC);

inline bool PaintCheckboxControl(HWND hwnd, HDC dc) {
    return PaintToggle(hwnd, dc, ToggleKind::Checkbox);
}
inline bool PaintRadioControl(HWND hwnd, HDC dc) {
    return PaintToggle(hwnd, dc, ToggleKind::Radio);
}
inline bool PaintNormalPushControl(HWND hwnd, HDC dc) {
    return PaintPushButton(hwnd, dc, PushKind::Normal);
}
inline bool PaintPrimaryPushControl(HWND hwnd, HDC dc) {
    return PaintPushButton(hwnd, dc, PushKind::Primary);
}
inline bool PaintDangerPushControl(HWND hwnd, HDC dc) {
    return PaintPushButton(hwnd, dc, PushKind::Danger);
}
inline bool PaintHeartPushControl(HWND hwnd, HDC dc) {
    return PaintPushButton(hwnd, dc, PushKind::Heart);
}

inline ControlPaintFn PushPaintFnFor(PushKind kind) {
    switch (kind) {
        case PushKind::Primary: return PaintPrimaryPushControl;
        case PushKind::Danger:  return PaintDangerPushControl;
        case PushKind::Heart:   return PaintHeartPushControl;
        case PushKind::Normal:
        default:                return PaintNormalPushControl;
    }
}

// WM_ERASEBKGND / WM_PAINT / WM_PRINTCLIENT share the body, so a PrintWindow
// capture carries the pixels a shown control renders. WM_PAINT always balances
// BeginPaint/EndPaint, which is what validates the update region.
inline LRESULT RunControlPaint(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp,
                               ControlPaintFn paint) {
    if (paint == nullptr) return ::DefSubclassProc(hwnd, msg, wp, lp);
    if (msg == WM_ERASEBKGND) {
        DialogChromeState& state = EnsureState(hwnd);
        if (!state.resources.Acquire(state.tokens, state.dpi)) {
            return ::DefSubclassProc(hwnd, msg, wp, lp);
        }
        RECT rc{};
        ::GetClientRect(hwnd, &rc);
        if (HBRUSH brush = state.resources.Brush(state.plate_rgb)) {
            ::FillRect(reinterpret_cast<HDC>(wp), &rc, brush);
            return 1;
        }
        return ::DefSubclassProc(hwnd, msg, wp, lp);
    }
    if (msg == WM_PRINTCLIENT) {
        return paint(hwnd, reinterpret_cast<HDC>(wp)) ? 0
                                                      : ::DefSubclassProc(hwnd, msg, wp, lp);
    }
    if (msg == WM_PAINT) {
        PAINTSTRUCT ps{};
        HDC dc = ::BeginPaint(hwnd, &ps);
        const bool painted = paint(hwnd, dc);
        ::EndPaint(hwnd, &ps);
        return painted ? 0 : ::DefSubclassProc(hwnd, msg, wp, lp);
    }
    return ::DefSubclassProc(hwnd, msg, wp, lp);
}

inline LRESULT CALLBACK PushPainterProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp,
                                        UINT_PTR sub, DWORD_PTR ref) {
    // Cleanup is the one branch the High Contrast gate never skips,
    // otherwise a dead control would leave its bookkeeping behind.
    if (msg == WM_NCDESTROY) {
        ::RemoveWindowSubclass(hwnd, PushPainterProc, sub);
        DropFlags(hwnd);
        return ::DefSubclassProc(hwnd, msg, wp, lp);
    }
    if (chrome::ShouldUseSystemHighContrastColors()) {
        return ::DefSubclassProc(hwnd, msg, wp, lp);
    }
    const PushKind kind = static_cast<PushKind>(static_cast<int>(ref));
    switch (msg) {
        case WM_ERASEBKGND:
        case WM_PAINT:
        case WM_PRINTCLIENT:
            return RunControlPaint(hwnd, msg, wp, lp, PushPaintFnFor(kind));
        case WM_MOUSEMOVE:
            if (!HasFlag(hwnd, kFlagHover)) {
                SetFlag(hwnd, kFlagHover, true);
                TrackHover(hwnd);
                ::InvalidateRect(hwnd, nullptr, FALSE);
            }
            break;
        case WM_MOUSELEAVE:
            SetFlag(hwnd, kFlagHover, false);
            ::InvalidateRect(hwnd, nullptr, FALSE);
            break;
        case WM_LBUTTONDOWN:
            SetFlag(hwnd, kFlagDown, true);
            break;
        case WM_LBUTTONUP:
            SetFlag(hwnd, kFlagDown, false);
            break;
        case WM_CAPTURECHANGED:
        case WM_CANCELMODE:
            SetFlag(hwnd, kFlagDown, false);
            ::InvalidateRect(hwnd, nullptr, FALSE);
            break;
        case WM_SETFOCUS:
        case WM_KILLFOCUS:
        case WM_ENABLE:
            ::InvalidateRect(hwnd, nullptr, FALSE);
            break;
        default:
            break;
    }
    return ::DefSubclassProc(hwnd, msg, wp, lp);
}

inline LRESULT CALLBACK TogglePainterProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp,
                                          UINT_PTR sub, DWORD_PTR ref) {
    // Cleanup is the one branch the High Contrast gate never skips,
    // otherwise a dead control would leave its bookkeeping behind.
    if (msg == WM_NCDESTROY) {
        ::RemoveWindowSubclass(hwnd, TogglePainterProc, sub);
        DropFlags(hwnd);
        return ::DefSubclassProc(hwnd, msg, wp, lp);
    }
    if (chrome::ShouldUseSystemHighContrastColors()) {
        return ::DefSubclassProc(hwnd, msg, wp, lp);
    }
    const ControlPaintFn paint = ref != 0 ? PaintRadioControl : PaintCheckboxControl;
    switch (msg) {
        case WM_ERASEBKGND:
        case WM_PAINT:
        case WM_PRINTCLIENT:
            return RunControlPaint(hwnd, msg, wp, lp, paint);
        case WM_SETFOCUS:
        case WM_KILLFOCUS:
        case WM_ENABLE:
            ::InvalidateRect(hwnd, nullptr, FALSE);
            break;
        default:
            break;
    }
    return ::DefSubclassProc(hwnd, msg, wp, lp);
}

// 261227 5A: a mirrored RTL tab strip paints tab i at the horizontal mirror of
// the native TCM_GETITEMRECT rect, while the native TabControl still
// hit-tests and drags in its own (unmirrored) coordinate space. Pointer
// messages are mirrored before they reach it, so a click on a painted item
// selects the same index. In LTR the helper returns the message untouched.
inline LPARAM TabMirrorPointerX(HWND hwnd, LPARAM lp) {
    if (!IsUiRtl()) return lp;
    RECT rc{};
    if (::GetClientRect(hwnd, &rc) == FALSE) return lp;
    const int x = static_cast<int>(static_cast<short>(LOWORD(lp)));
    const int y = static_cast<int>(static_cast<short>(HIWORD(lp)));
    return MAKELPARAM(rc.left + rc.right - 1 - x, y);
}

inline LRESULT CALLBACK TabStripPainterProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp,
                                            UINT_PTR sub, DWORD_PTR /*ref*/) {
    // Cleanup is the one branch the High Contrast gate never skips,
    // otherwise a dead control would leave its bookkeeping behind.
    if (msg == WM_NCDESTROY) {
        ::RemoveWindowSubclass(hwnd, TabStripPainterProc, sub);
        DropFlags(hwnd);
        return ::DefSubclassProc(hwnd, msg, wp, lp);
    }
    if (chrome::ShouldUseSystemHighContrastColors()) {
        return ::DefSubclassProc(hwnd, msg, wp, lp);
    }
    switch (msg) {
        case WM_ERASEBKGND:
        case WM_PAINT:
        case WM_PRINTCLIENT:
            return RunControlPaint(hwnd, msg, wp, lp, PaintTabStrip);
        case WM_MOUSEMOVE:
        case WM_LBUTTONDOWN:
        case WM_LBUTTONUP:
        case WM_LBUTTONDBLCLK:
            lp = TabMirrorPointerX(hwnd, lp);
            break;
        case WM_SETFOCUS:
        case WM_KILLFOCUS:
            ::InvalidateRect(hwnd, nullptr, FALSE);
            break;
        default:
            break;
    }
    return ::DefSubclassProc(hwnd, msg, wp, lp);
}

// 261227 1H-fix (W1R3 F-01): the combo owns a private three-value role enum.
// Body paints the rounded face, chevron and caption through PaintComboBox; the
// display child validates its update region and paints nothing; the editable
// child keeps the native text and caret paint (its paper comes from the themed
// WM_CTLCOLOREDIT answer on the combo body).
enum class ComboRef : DWORD_PTR {
    Body = 0,
    DisplayChild = 1,
    EditableChild = 2,
};

inline LRESULT CALLBACK ComboPainterProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp,
                                         UINT_PTR sub, DWORD_PTR ref) {
    // Cleanup is the one branch the High Contrast gate never skips,
    // otherwise a dead control would leave its bookkeeping behind.
    if (msg == WM_NCDESTROY) {
        ::RemoveWindowSubclass(hwnd, ComboPainterProc, sub);
        DropFlags(hwnd);
        return ::DefSubclassProc(hwnd, msg, wp, lp);
    }
    if (chrome::ShouldUseSystemHighContrastColors()) {
        return ::DefSubclassProc(hwnd, msg, wp, lp);
    }
    const ComboRef role = static_cast<ComboRef>(ref);
    if (role == ComboRef::Body) {
        switch (msg) {
            case WM_ERASEBKGND:
            case WM_PAINT:
            case WM_PRINTCLIENT:
                return RunControlPaint(hwnd, msg, wp, lp, PaintComboBox);
            case WM_CTLCOLOREDIT:
            case WM_CTLCOLORLISTBOX: {
                // The editable child's parent is this combo, so the edit's
                // control-color query lands here before the combo forwards it.
                DialogChromeState& state = EnsureState(hwnd);
                if (!state.resources.Acquire(state.tokens, state.dpi)) break;
                HDC dc = reinterpret_cast<HDC>(wp);
                ::SetTextColor(dc, ::ui::GdiOf(state.tokens.text_primary));
                ::SetBkColor(dc, ::ui::GdiOf(state.tokens.surface_elevated));
                if (HBRUSH brush = state.resources.Brush(state.tokens.surface_elevated)) {
                    return reinterpret_cast<LRESULT>(brush);
                }
                break;
            }
            case WM_SETFOCUS:
            case WM_KILLFOCUS:
            case WM_ENABLE:
                ::InvalidateRect(hwnd, nullptr, FALSE);
                break;
            default:
                break;
        }
        return ::DefSubclassProc(hwnd, msg, wp, lp);
    }
    if (role == ComboRef::DisplayChild) {
        // 261227 1H-fix (W1R3 F-07): still validate the update region; a WM_PAINT
        // that returns without BeginPaint spins forever.
        if (msg == WM_PAINT) {
            PAINTSTRUCT ps{};
            ::BeginPaint(hwnd, &ps);
            ::EndPaint(hwnd, &ps);
            return 0;
        }
        if (msg == WM_ERASEBKGND) return 1;
        if (msg == WM_PRINTCLIENT) return 0;
        return ::DefSubclassProc(hwnd, msg, wp, lp);
    }
    // EditableChild: native paint, dark paper underneath.
    switch (msg) {
        case WM_ERASEBKGND: {
            DialogChromeState& state = EnsureState(hwnd);
            if (!state.resources.Acquire(state.tokens, state.dpi)) break;
            RECT rc{};
            ::GetClientRect(hwnd, &rc);
            if (HBRUSH brush = state.resources.Brush(state.tokens.surface_elevated)) {
                ::FillRect(reinterpret_cast<HDC>(wp), &rc, brush);
                return 1;
            }
            break;
        }
        case WM_SETFOCUS:
        case WM_KILLFOCUS:
            ::InvalidateRect(hwnd, nullptr, FALSE);
            break;
        default:
            break;
    }
    return ::DefSubclassProc(hwnd, msg, wp, lp);
}

inline LRESULT CALLBACK EditFramePainterProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp,
                                             UINT_PTR sub, DWORD_PTR /*ref*/) {
    // Cleanup is the one branch the High Contrast gate never skips,
    // otherwise a dead control would leave its bookkeeping behind.
    if (msg == WM_NCDESTROY) {
        ::RemoveWindowSubclass(hwnd, EditFramePainterProc, sub);
        DropFlags(hwnd);
        return ::DefSubclassProc(hwnd, msg, wp, lp);
    }
    if (chrome::ShouldUseSystemHighContrastColors()) {
        return ::DefSubclassProc(hwnd, msg, wp, lp);
    }
    switch (msg) {
        case WM_PAINT: {
            const LRESULT native = ::DefSubclassProc(hwnd, msg, wp, lp);
            HDC dc = ::GetDC(hwnd);
            if (dc == nullptr) return native;
            PaintEditFrame(hwnd, dc);
            ::ReleaseDC(hwnd, dc);
            return native;
        }
        case WM_PRINTCLIENT: {
            // 261227 1H-fix (W1R3 F-16): the capture path drew no frame at all.
            const LRESULT native = ::DefSubclassProc(hwnd, msg, wp, lp);
            PaintEditFrame(hwnd, reinterpret_cast<HDC>(wp));
            return native;
        }
        case WM_ERASEBKGND: {
            DialogChromeState& state = EnsureState(hwnd);
            if (!state.resources.Acquire(state.tokens, state.dpi)) break;
            RECT rc{};
            ::GetClientRect(hwnd, &rc);
            if (HBRUSH brush = state.resources.Brush(state.tokens.surface_elevated)) {
                ::FillRect(reinterpret_cast<HDC>(wp), &rc, brush);
                return 1;
            }
            break;
        }
        case WM_SETFOCUS:
        case WM_KILLFOCUS:
        case WM_ENABLE:
            ::InvalidateRect(hwnd, nullptr, FALSE);
            break;
        default:
            break;
    }
    return ::DefSubclassProc(hwnd, msg, wp, lp);
}

// ---- install / remove ------------------------------------------------------

inline bool InstallPainter(HWND ctl, SUBCLASSPROC proc, UINT_PTR sub, DWORD_PTR ref) {
    if (ctl == nullptr || ::IsWindow(ctl) == FALSE) return false;
    return ::SetWindowSubclass(ctl, proc, sub, ref) == TRUE;
}

inline bool SubclassPushButton(HWND hwnd, PushKind kind) {
    return InstallPainter(hwnd, PushPainterProc, kSubclassPush,
                          static_cast<DWORD_PTR>(static_cast<int>(kind)));
}

inline bool SubclassToggle(HWND hwnd, ToggleKind kind) {
    return InstallPainter(hwnd, TogglePainterProc, kSubclassToggle,
                          kind == ToggleKind::Radio ? 1u : 0u);
}

inline bool SubclassTabStrip(HWND hwnd) {
    return InstallPainter(hwnd, TabStripPainterProc, kSubclassTab, 0);
}

// Combo boxes: the body takes the rounded face, the dropdown display child is
// suppressed (the body owns those pixels) and an editable child keeps its
// caret. Both dropdownlist and editable styles are covered, so no white combo
// survives in any secondary dialog.
inline bool SubclassComboBox(HWND hwnd) {
    if (hwnd == nullptr || ::IsWindow(hwnd) == FALSE) return false;
    bool installed = InstallPainter(hwnd, ComboPainterProc, kSubclassComboRole,
                                    static_cast<DWORD_PTR>(ComboRef::Body));
    if (HWND child = ::GetWindow(hwnd, GW_CHILD)) {
        wchar_t cls[32] = {};
        ::GetClassNameW(child, cls, 31);
        const ComboRef role = ::lstrcmpiW(cls, L"EDIT") == 0 ? ComboRef::EditableChild
                                                             : ComboRef::DisplayChild;
        ::SetWindowSubclass(child, ComboPainterProc, kSubclassComboRole,
                            static_cast<DWORD_PTR>(role));
    }
    return installed;
}

// The modern field frame: 6 DIP text margins and the themed border painted
// around the edit's own paper.
inline bool SubclassEditFrame(HWND hwnd) {
    if (hwnd == nullptr || ::IsWindow(hwnd) == FALSE) return false;
    // 261227 1H-fix (W1R3 F-12): the audit asks for the sunken Win95 edge to be
    // gone, and the kit paints its own frame; clear both edge styles here so no
    // consumer has to remember.
    const LONG ex = ::GetWindowLongW(hwnd, GWL_EXSTYLE);
    if ((ex & WS_EX_CLIENTEDGE) != 0) {
        ::SetWindowLongW(hwnd, GWL_EXSTYLE, ex & ~static_cast<LONG>(WS_EX_CLIENTEDGE));
    }
    const LONG style = ::GetWindowLongW(hwnd, GWL_STYLE);
    if ((style & WS_BORDER) != 0) {
        ::SetWindowLongW(hwnd, GWL_STYLE, style & ~static_cast<LONG>(WS_BORDER));
    }
    const int margin = ScaleDip(6, DpiOfWindow(hwnd));
    ::SendMessageW(hwnd, EM_SETMARGINS, EC_LEFTMARGIN | EC_RIGHTMARGIN,
                   MAKELONG(margin, margin));
    return InstallPainter(hwnd, EditFramePainterProc, kSubclassEdit, 0);
}

inline bool RemovePainter(HWND ctl) {
    if (ctl == nullptr || ::IsWindow(ctl) == FALSE) return false;
    bool removed = false;
    wchar_t cls[32] = {};
    if (::GetClassNameW(ctl, cls, 31) <= 0) return false;
    if (::lstrcmpiW(cls, WC_TABCONTROLW) == 0) {
        removed = ::RemoveWindowSubclass(ctl, TabStripPainterProc, kSubclassTab) == TRUE;
    } else if (::lstrcmpiW(cls, L"Button") == 0) {
        const LONG type = ::GetWindowLongW(ctl, GWL_STYLE) & 0x0F;
        if (type == BS_PUSHBUTTON || type == BS_DEFPUSHBUTTON ||
            type == BS_AUTOCHECKBOX || type == BS_CHECKBOX ||
            type == BS_AUTORADIOBUTTON || type == BS_RADIOBUTTON) {
            removed = ::RemoveWindowSubclass(ctl, PushPainterProc, kSubclassPush) == TRUE;
            removed = ::RemoveWindowSubclass(ctl, TogglePainterProc, kSubclassToggle) == TRUE ||
                      removed;
        }
    } else if (::lstrcmpiW(cls, L"ComboBox") == 0) {
        if (HWND child = ::GetWindow(ctl, GW_CHILD)) {
            ::RemoveWindowSubclass(child, ComboPainterProc, kSubclassComboRole);
        }
        removed = ::RemoveWindowSubclass(ctl, ComboPainterProc, kSubclassComboRole) == TRUE;
    } else if (::lstrcmpiW(cls, L"Edit") == 0) {
        removed = ::RemoveWindowSubclass(ctl, EditFramePainterProc, kSubclassEdit) == TRUE;
    }
    DropFlags(ctl);
    return removed;
}

} // namespace dialogchrome
} // namespace ui
} // namespace emebalachat
namespace emebalachat {
namespace ui {
namespace dialogchrome {

// ---- dynamically resolved chrome helpers (no extra import libraries) -------

using SetWindowThemeFn = HRESULT(WINAPI*)(HWND, LPCWSTR, LPCWSTR);
using DwmSetWindowAttributeFn = HRESULT(WINAPI*)(HWND, DWORD, LPCVOID, DWORD);

inline SetWindowThemeFn ThemeSetter() noexcept {
    static const SetWindowThemeFn fn = []() -> SetWindowThemeFn {
        HMODULE module = ::GetModuleHandleW(L"uxtheme.dll");
        if (module == nullptr) {
            module = ::LoadLibraryExW(L"uxtheme.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        }
        return module != nullptr ? reinterpret_cast<SetWindowThemeFn>(
                                       ::GetProcAddress(module, "SetWindowTheme"))
                                 : nullptr;
    }();
    return fn;
}

inline DwmSetWindowAttributeFn DwmSetter() noexcept {
    static const DwmSetWindowAttributeFn fn = []() -> DwmSetWindowAttributeFn {
        HMODULE module = ::GetModuleHandleW(L"dwmapi.dll");
        if (module == nullptr) {
            module = ::LoadLibraryExW(L"dwmapi.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        }
        return module != nullptr ? reinterpret_cast<DwmSetWindowAttributeFn>(
                                       ::GetProcAddress(module, "DwmSetWindowAttribute"))
                                 : nullptr;
    }();
    return fn;
}

// 261230: the kit resolves DwmExtendFrameIntoClientArea and the OS build the
// same dynamic way (this header names no DWM import library and no sibling
// chrome header). The frame-extension struct is declared numerically so the
// kit keeps its dwmapi-free include set: MARGINS is four ints
// (cxLeftWidth/cxRightWidth/cyTopHeight/cyBottomHeight) and this call only
// ever passes {0,0,0,0}.
using DwmExtendFrameIntoClientAreaFn = HRESULT(WINAPI*)(HWND, const void*);

inline DwmExtendFrameIntoClientAreaFn DwmFrameExtender() noexcept {
    static const DwmExtendFrameIntoClientAreaFn fn =
        []() -> DwmExtendFrameIntoClientAreaFn {
        HMODULE module = ::GetModuleHandleW(L"dwmapi.dll");
        if (module == nullptr) {
            module = ::LoadLibraryExW(L"dwmapi.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        }
        return module != nullptr ? reinterpret_cast<DwmExtendFrameIntoClientAreaFn>(
                                       ::GetProcAddress(module,
                                                        "DwmExtendFrameIntoClientArea"))
                                 : nullptr;
    }();
    return fn;
}

// Attr 38 (DWMWA_SYSTEMBACKDROP_TYPE) value 1 = DWMSBT_NONE; the build gate
// (22523+) mirrors the shared chrome header's SupportsSystemBackdrop so Win10
// stays fail-soft: a pre-22523 build omits the attr-38 call entirely.
inline constexpr DWORD kDwmAttrSystemBackdropType = 38;
inline constexpr int kDwmBackdropNone = 1;
inline constexpr DWORD kDwmBackdropBuild = 22523;

inline DWORD WindowsBuildNumberForKit() noexcept {
    using RtlGetVersionFn = LONG(WINAPI*)(LPOSVERSIONINFOW);
    HMODULE ntdll = ::GetModuleHandleW(L"ntdll.dll");
    const RtlGetVersionFn get_version =
        ntdll != nullptr ? reinterpret_cast<RtlGetVersionFn>(
                               ::GetProcAddress(ntdll, "RtlGetVersion"))
                         : nullptr;
    if (get_version == nullptr) return 0;
    OSVERSIONINFOW info{};
    info.dwOSVersionInfoSize = sizeof(info);
    if (get_version(&info) != 0) return 0;
    return info.dwBuildNumber;
}

// 261230: explicitly opaque. Same treatment as the settings hub
// (ApplyHubMicaBackdrop): without the declaration, GDI-painted client
// pixels composite with row banding on some desktops; headless captures
// bypass DWM so only a live screen shows it. Fail-soft end to end: a missing
// dwmapi export skips the frame call, and the attr-38 call keeps the same
// build >= 22523 gate as the shared chrome helpers.
inline void ApplyOpaqueSystemBackdrop(HWND dlg) noexcept {
    if (dlg == nullptr || ::IsWindow(dlg) == FALSE) return;
    if (DwmExtendFrameIntoClientAreaFn extend = DwmFrameExtender()) {
        const int none[4] = {0, 0, 0, 0};
        extend(dlg, none);
    }
    if (WindowsBuildNumberForKit() < kDwmBackdropBuild) return;
    if (DwmSetWindowAttributeFn setter = DwmSetter()) {
        const int backdrop = kDwmBackdropNone;
        setter(dlg, kDwmAttrSystemBackdropType, &backdrop, sizeof(backdrop));
    }
}

// Explorer themes by class. Only the classes the audit names, plus the scrollbar
// that appears inside two of them; every other control keeps its native theme so
// nothing is stripped of visual styles. The returned sub-app id is also what the
// revert walk needs, so apply and revert can never drift apart.
inline const wchar_t* ExplorerSubThemeFor(const wchar_t* cls) noexcept {
    if (::lstrcmpiW(cls, L"Edit") == 0) return L"DarkMode_CFD";
    if (::lstrcmpiW(cls, L"ListBox") == 0) return L"DarkMode_Explorer";
    if (::lstrcmpiW(cls, WC_TREEVIEWW) == 0) return L"DarkMode_Explorer";
    if (::lstrcmpiW(cls, L"Static") == 0) return L"DarkMode_Explorer";
    if (::lstrcmpiW(cls, L"ScrollBar") == 0) return L"DarkMode_Explorer";
    return nullptr;
}

inline bool ApplyExplorerThemeToChild(HWND child) noexcept {
    wchar_t cls[32] = {};
    if (::GetClassNameW(child, cls, 31) <= 0) return false;
    const wchar_t* sub = ExplorerSubThemeFor(cls);
    if (sub == nullptr) return false;
    SetWindowThemeFn setter = ThemeSetter();
    if (setter == nullptr) return false;
    return SUCCEEDED(setter(child, sub, nullptr));
}

// 261227 1H-fix (W1R3 F-03): the inverse walk, the same treatment the hub's C5
// item uses. A High Contrast desktop gets the system theme back, not our dark one.
inline bool RevertExplorerThemeOnChild(HWND child) noexcept {
    wchar_t cls[32] = {};
    if (::GetClassNameW(child, cls, 31) <= 0) return false;
    if (ExplorerSubThemeFor(cls) == nullptr) return false;
    SetWindowThemeFn setter = ThemeSetter();
    if (setter == nullptr) return false;
    return SUCCEEDED(setter(child, L"", L""));
}

inline BOOL CALLBACK ApplyThemeToChildProc(HWND child, LPARAM /*lparam*/) {
    ApplyExplorerThemeToChild(child);
    return TRUE;
}

inline BOOL CALLBACK RevertThemeChildProc(HWND child, LPARAM /*lparam*/) {
    RevertExplorerThemeOnChild(child);
    return TRUE;
}

inline void ApplyDialogThemes(HWND dlg) noexcept {
    if (SetWindowThemeFn setter = ThemeSetter()) {
        setter(dlg, L"DarkMode_Explorer", nullptr);
    }
    ::EnumChildWindows(dlg, ApplyThemeToChildProc, 0);
}

inline void RevertDialogThemes(HWND dlg) noexcept {
    if (SetWindowThemeFn setter = ThemeSetter()) {
        setter(dlg, L"", L"");
    }
    ::EnumChildWindows(dlg, RevertThemeChildProc, 0);
}

// The single decision point: High Contrast reverts to the system theme, every
// other desktop gets the explorer pair.
inline void ApplyDialogThemesForCurrentAccessibility(HWND dlg) noexcept {
    if (chrome::ShouldUseSystemHighContrastColors()) {
        RevertDialogThemes(dlg);
    } else {
        ApplyDialogThemes(dlg);
    }
}

inline void ApplyCornerPreference(HWND dlg, int pref) noexcept {
    if (pref <= 0) return;
    DwmSetWindowAttributeFn setter = DwmSetter();
    if (setter == nullptr) return;
    const int value = pref;
    setter(dlg, kDwmAttrWindowCornerPreference, &value, sizeof(value));
}

// RAII re-entrancy guard: a theme broadcast must not re-enter its own handler
// (the classic 0xC00000FD stack overflow).
struct ThemeApplyGuard {
    DialogChromeState* state = nullptr;
    explicit ThemeApplyGuard(DialogChromeState& target) : state(&target) {
        state->theme_apply_active = true;
    }
    ~ThemeApplyGuard() { state->theme_apply_active = false; }
    ThemeApplyGuard(const ThemeApplyGuard&) = delete;
    ThemeApplyGuard& operator=(const ThemeApplyGuard&) = delete;
};

// Optional per-dialog re-layout hook: the dialog hands the kit a function that
// repositions its controls for a new DPI (Wave 4 dialogs already carry such a
// layout function; the kit only calls it at the right moment).
using DialogRelayoutFn = void (*)(HWND dlg, int cx, int cy, UINT dpi);

inline std::unordered_map<HWND, DialogRelayoutFn>& RelayoutMap() {
    static std::unordered_map<HWND, DialogRelayoutFn> hooks;
    return hooks;
}

inline void SetDialogRelayoutHook(HWND dlg, DialogRelayoutFn fn) {
    if (dlg == nullptr) return;
    if (fn == nullptr) {
        RelayoutMap().erase(dlg);
    } else {
        RelayoutMap()[dlg] = fn;
    }
}

inline void RunRelayoutHook(HWND dlg, int cx, int cy, UINT dpi) {
    const auto it = RelayoutMap().find(dlg);
    if (it != RelayoutMap().end() && it->second != nullptr) {
        it->second(dlg, cx, cy, dpi);
    }
}

// ---- the dialog-level subclass ---------------------------------------------

inline LRESULT PaintDialogFace(HWND dlg, HDC dc, bool& painted) {
    DialogChromeState& state = EnsureState(dlg);
    painted = false;
    if (!state.resources.Acquire(state.tokens, state.dpi)) return 0;
    RECT rc{};
    ::GetClientRect(dlg, &rc);
    if (HBRUSH brush = state.resources.Brush(state.plate_rgb)) {
        ::FillRect(dc, &rc, brush);
        painted = true;
    }
    return 0;
}

inline LRESULT HandleCtlColor(HWND dlg, WPARAM wp, UINT msg) {
    DialogChromeState& state = EnsureState(dlg);
    if (!state.resources.Acquire(state.tokens, state.dpi)) return 0;
    HDC dc = reinterpret_cast<HDC>(wp);
    UINT32 face = state.tokens.surface_elevated;
    UINT32 ink = state.tokens.text_primary;
    if (msg == WM_CTLCOLORSTATIC) {
        face = state.plate_rgb;
        ink = state.tokens.text_secondary;
    } else if (msg == WM_CTLCOLORBTN) {
        face = state.plate_rgb;
    } else if (msg == WM_CTLCOLORLISTBOX) {
        face = state.tokens.surface_card;
    }
    ::SetTextColor(dc, ::ui::GdiOf(ink));
    ::SetBkColor(dc, ::ui::GdiOf(face));
    if (HBRUSH brush = state.resources.Brush(face)) return reinterpret_cast<LRESULT>(brush);
    return 0;
}

struct SettingChangeForward {
    WPARAM wp;
    LPARAM lp;
};

// 261227 1H-fix (W1R3 F-10): WM_SETTINGCHANGE reaches top-level windows only, so
// the dialog relays the accessibility broadcasts to its child tree (the smooth
// progress control stops its timer on SPI_SETCLIENTAREAANIMATION this way).
inline BOOL CALLBACK ForwardSettingChangeProc(HWND child, LPARAM param) {
    const SettingChangeForward* forward = reinterpret_cast<const SettingChangeForward*>(param);
    if (child != nullptr && forward != nullptr) {
        ::SendMessageW(child, WM_SETTINGCHANGE, forward->wp, forward->lp);
    }
    return TRUE;
}

inline LRESULT CALLBACK DialogChromeProc(HWND dlg, UINT msg, WPARAM wp, LPARAM lp,
                                         UINT_PTR sub, DWORD_PTR /*ref*/) {
    if (msg == WM_NCDESTROY) {
        ::RemoveWindowSubclass(dlg, DialogChromeProc, sub);
        RelayoutMap().erase(dlg);
        ReleaseState(dlg);
        return ::DefSubclassProc(dlg, msg, wp, lp);
    }
    // 261227 FR-W5 (5C P2-1): the accessibility setting-change handling MUST
    // run before the High Contrast gate below. A live HC flip arrives as
    // WM_SETTINGCHANGE(SPI_SETHIGHCONTRAST) AFTER the system setting already
    // changed, so the gate short-circuited on the HC-on transition and skipped
    // the revert walk + child forward, leaving the themed tree stale. The
    // cleanup-bearing WM_NCDESTROY return stays above; every other message
    // keeps the HC delegation below.
    if (msg == WM_SETTINGCHANGE) {
        if (wp == SPI_SETHIGHCONTRAST) {
            // The High Contrast flip must change window state, not just pixels.
            ApplyDialogThemesForCurrentAccessibility(dlg);
            ::InvalidateRect(dlg, nullptr, TRUE);
            ::RedrawWindow(dlg, nullptr, nullptr,
                           RDW_INVALIDATE | RDW_ALLCHILDREN | RDW_ERASE);
        }
        if (wp == SPI_SETCLIENTAREAANIMATION || wp == SPI_SETHIGHCONTRAST) {
            SettingChangeForward forward{wp, lp};
            ::EnumChildWindows(dlg, ForwardSettingChangeProc,
                               reinterpret_cast<LPARAM>(&forward));
        }
        return ::DefSubclassProc(dlg, msg, wp, lp);
    }
    if (chrome::ShouldUseSystemHighContrastColors()) {
        return ::DefSubclassProc(dlg, msg, wp, lp);
    }
    switch (msg) {
        case WM_ERASEBKGND: {
            bool painted = false;
            PaintDialogFace(dlg, reinterpret_cast<HDC>(wp), painted);
            if (painted) return 1;
            break;
        }
        case WM_PRINTCLIENT: {
            bool painted = false;
            PaintDialogFace(dlg, reinterpret_cast<HDC>(wp), painted);
            if (painted) return 0;
            break;
        }
        case WM_CTLCOLORSTATIC:
        case WM_CTLCOLOREDIT:
        case WM_CTLCOLORLISTBOX:
        case WM_CTLCOLORBTN: {
            // 261227 1H-fix (W1R3 F-09): offer the message to the dialog's own
            // procedure first. Dialogs carry per-control semantics (the model
            // download's hash-error ink is the known one); a non-zero answer is
            // theirs and the kit only fills the unhandled case.
            const LRESULT native = ::DefSubclassProc(dlg, msg, wp, lp);
            if (native != 0) return native;
            const LRESULT brush = HandleCtlColor(dlg, wp, msg);
            return brush != 0 ? brush : native;
        }
        case WM_THEMECHANGED: {
            DialogChromeState& state = EnsureState(dlg);
            if (!state.theme_apply_active) {
                ThemeApplyGuard guard(state);
                state.resources.Release();
                // 261227 1H-fix (W1R3 F-03): High Contrast reverts the themed tree.
                ApplyDialogThemesForCurrentAccessibility(dlg);
                ApplyCornerPreference(dlg, state.corner_pref);
                ::InvalidateRect(dlg, nullptr, TRUE);
            }
            break;
        }
        case WM_SYSCOLORCHANGE:
            ::RedrawWindow(dlg, nullptr, nullptr, RDW_INVALIDATE | RDW_ALLCHILDREN);
            break;
        case WM_DPICHANGED: {
            DialogChromeState& state = EnsureState(dlg);
            state.dpi = HIWORD(wp) >= 96 ? HIWORD(wp) : DpiOfWindow(dlg);
            state.resources.Release(); // fonts and target are DPI-keyed
            if (const RECT* suggested = reinterpret_cast<const RECT*>(lp)) {
                const int width = suggested->right - suggested->left;
                const int height = suggested->bottom - suggested->top;
                ::SetWindowPos(dlg, nullptr, suggested->left, suggested->top, width, height,
                               SWP_NOZORDER | SWP_NOACTIVATE);
                // 261227 1H-fix (W1R3 F-14): keep the whole frame on the monitor
                // the window landed on.
                MONITORINFO mi{};
                mi.cbSize = sizeof(mi);
                const HMONITOR monitor =
                    ::MonitorFromWindow(dlg, MONITOR_DEFAULTTONEAREST);
                if (monitor != nullptr && ::GetMonitorInfoW(monitor, &mi) != FALSE) {
                    const POINT clamped = ClampOriginToWorkArea(suggested->left,
                                                                suggested->top, width,
                                                                height, 0, mi.rcWork);
                    if (clamped.x != suggested->left || clamped.y != suggested->top) {
                        ::SetWindowPos(dlg, nullptr, clamped.x, clamped.y, 0, 0,
                                       SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOSIZE);
                    }
                }
            }
            RECT rc{};
            ::GetClientRect(dlg, &rc);
            RunRelayoutHook(dlg, static_cast<int>(rc.right), static_cast<int>(rc.bottom),
                            state.dpi);
            ::RedrawWindow(dlg, nullptr, nullptr, RDW_INVALIDATE | RDW_ALLCHILDREN);
            break;
        }
        default:
            break;
    }
    return ::DefSubclassProc(dlg, msg, wp, lp);
}

// One call per dialog. Paints the dialog background from the theme tokens,
// dark-themes the native child controls the audit names, applies the per-theme
// DWM corner preference, and installs the WM_DPICHANGED / WM_THEMECHANGED /
// WM_SETTINGCHANGE handling. Returns false (and leaves no state behind) when
// the subclass cannot be installed.
inline bool ApplyDialogChrome(HWND dlg, const ThemeTokens& t, int corner_pref) {
    if (dlg == nullptr || ::IsWindow(dlg) == FALSE) return false;
    const bool state_existed = StateMap().find(dlg) != StateMap().end();
    DialogChromeState& state = EnsureState(dlg);
    state.tokens = t;
    state.dpi = DpiOfWindow(dlg);
    state.plate_rgb = t.surface_canvas;
    state.corner_pref = corner_pref;
    state.resources.Release();
    if (!state.resources.Acquire(state.tokens, state.dpi)) {
        if (!state_existed) ReleaseState(dlg);
        return false;
    }
    if (::SetWindowSubclass(dlg, DialogChromeProc, kSubclassDialog, 0) != TRUE) {
        if (!state_existed) ReleaseState(dlg);
        return false;
    }
    state.installed = true;
    // 261227 1H-fix (W1R3 F-03): never theme a High Contrast desktop.
    ApplyDialogThemesForCurrentAccessibility(dlg);
    ApplyCornerPreference(dlg, corner_pref);
    // 261230: explicitly opaque (zero frame margins + DWMSBT_NONE) on every
    // dialog the kit themes.
    ApplyOpaqueSystemBackdrop(dlg);
    ::InvalidateRect(dlg, nullptr, TRUE);
    ::RedrawWindow(dlg, nullptr, nullptr, RDW_INVALIDATE | RDW_ALLCHILDREN | RDW_ERASE);
    return true;
}

} // namespace dialogchrome
} // namespace ui
} // namespace emebalachat
namespace emebalachat {
namespace ui {
namespace dialogchrome {

// ---- semantic status pills -------------------------------------------------

inline ChromeKitResources& PillResources(const ThemeTokens& t, HDC dc, UINT dpi_hint) {
    static ChromeKitResources resources;
    UINT dpi = dpi_hint;
    if (dpi == 0 && dc != nullptr) {
        const int queried = ::GetDeviceCaps(dc, LOGPIXELSY);
        if (queried >= 96) dpi = static_cast<UINT>(queried);
    }
    if (dpi == 0) dpi = 96;
    resources.Acquire(t, dpi);
    return resources;
}

// A capsule callout: semantic fill, semantic ink, 1px stroke where the palette
// carries one. High Contrast falls back to the system face/text colors.
inline void DrawStatusPill(HDC dc, const RECT& rc, StatusPillKind kind,
                           const wchar_t* text, const ThemeTokens& t, UINT dpi = 0) {
    if (dc == nullptr || (rc.right - rc.left) <= 0 || (rc.bottom - rc.top) <= 0) return;
    const UINT effective_dpi = dpi != 0 ? dpi : 96;
    if (chrome::ShouldUseSystemHighContrastColors()) {
        HBRUSH face = ::GetSysColorBrush(COLOR_BTNFACE);
        HGDIOBJ old_brush = ::SelectObject(dc, face);
        HGDIOBJ old_pen = ::SelectObject(dc, ::GetStockObject(NULL_PEN));
        ::RoundRect(dc, rc.left, rc.top, rc.right, rc.bottom,
                    rc.bottom - rc.top, rc.bottom - rc.top);
        ::SelectObject(dc, old_pen);
        ::SelectObject(dc, old_brush);
        if (text != nullptr && text[0] != L'\0') {
            const COLORREF old = ::SetTextColor(dc, ::GetSysColor(COLOR_BTNTEXT));
            const int old_mode = ::SetBkMode(dc, TRANSPARENT);
            RECT box = rc;
            box.left += ScaleDip(8, effective_dpi);
            box.right -= ScaleDip(8, effective_dpi);
            ::DrawTextW(dc, text, -1, &box,
                        DT_SINGLELINE | DT_VCENTER | DT_CENTER | DT_END_ELLIPSIS |
                            DT_NOPREFIX | (IsUiRtl() ? DT_RTLREADING : 0u));
            ::SetBkMode(dc, old_mode);
            ::SetTextColor(dc, old);
        }
        return;
    }
    ChromeKitResources& res = PillResources(t, dc, dpi);
    const StatusPillColors colors = StatusPillPalette(kind, t);
    const int radius = (rc.bottom - rc.top) / 2;
    if (HBRUSH fill = res.Brush(colors.fill)) {
        HGDIOBJ old_brush = ::SelectObject(dc, fill);
        HGDIOBJ old_pen = ::SelectObject(dc, ::GetStockObject(NULL_PEN));
        ::RoundRect(dc, rc.left, rc.top, rc.right, rc.bottom, radius * 2, radius * 2);
        ::SelectObject(dc, old_pen);
        ::SelectObject(dc, old_brush);
    }
    if (HPEN stroke = res.Pen(colors.stroke, 1)) {
        HGDIOBJ old_pen = ::SelectObject(dc, stroke);
        HGDIOBJ old_brush = ::SelectObject(dc, ::GetStockObject(NULL_BRUSH));
        ::RoundRect(dc, rc.left, rc.top, rc.right, rc.bottom, radius * 2, radius * 2);
        ::SelectObject(dc, old_brush);
        ::SelectObject(dc, old_pen);
    }
    if (text != nullptr && text[0] != L'\0') {
        const int pad = ScaleDip(8, effective_dpi);
        HGDIOBJ old_font = ::SelectObject(dc, res.ui_font());
        const COLORREF old = ::SetTextColor(dc, ::ui::GdiOf(colors.ink));
        const int old_mode = ::SetBkMode(dc, TRANSPARENT);
        RECT box = rc;
        box.left += pad;
        box.right -= pad;
        ::DrawTextW(dc, text, -1, &box,
                    DT_SINGLELINE | DT_VCENTER | DT_CENTER | DT_END_ELLIPSIS | DT_NOPREFIX |
                        (IsUiRtl() ? DT_RTLREADING : 0u));
        ::SetBkMode(dc, old_mode);
        ::SetTextColor(dc, old);
        if (old_font != nullptr) ::SelectObject(dc, old_font);
    }
}

// ---- smooth progress control ----------------------------------------------

inline constexpr UINT_PTR kSmoothProgressTimer = 0xDC10;
inline constexpr UINT kSmoothProgressIntervalMs = 16;

inline bool ClientAreaAnimationEnabled() {
    BOOL enabled = TRUE;
    if (::SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &enabled, 0) == FALSE) {
        return true;
    }
    return enabled != FALSE;
}

// 90 ms EMA toward the reported fraction: the bar never jumps on a coarse
// parse-progress report.
inline float StepProgressEma(float shown, float target, float dt_seconds) {
    const float dt = dt_seconds < 0.0f ? 0.0f : (dt_seconds > 0.05f ? 0.05f : dt_seconds);
    const float alpha = 1.0f - std::exp(-dt / 0.09f);
    float next = shown + (target - shown) * alpha;
    if (std::fabs(target - next) < 0.002f) next = target;
    return next;
}

struct SmoothProgressState {
    float target = 0.0f;
    float shown = 0.0f;
    float phase = 0.0f; // 0..1 shimmer travel
    bool indeterminate = false;
    bool reduced_motion = false;
    ULONGLONG last_tick = 0;
    unsigned ticks = 0; // F-10: reduced-motion recheck cadence
    bool timer_running = false;
};

inline std::unordered_map<HWND, SmoothProgressState>& ProgressMap() {
    static std::unordered_map<HWND, SmoothProgressState> states;
    return states;
}

inline void ArmProgressTimer(HWND hwnd, SmoothProgressState& state) {
    if (state.reduced_motion || state.timer_running) return;
    // 261228 FINAL-P1-11: High Contrast paints the static system bar from
    // `shown` and its gate in SmoothProgressProc intercepts WM_TIMER, so an
    // armed 16 ms timer there is a pure 60 Hz spin with no visible motion.
    if (chrome::ShouldUseSystemHighContrastColors()) return;
    if (::SetTimer(hwnd, kSmoothProgressTimer, kSmoothProgressIntervalMs, nullptr) != 0) {
        state.timer_running = true;
        state.last_tick = ::GetTickCount64();
    }
}

inline void DisarmProgressTimer(HWND hwnd, SmoothProgressState& state) {
    if (!state.timer_running) return;
    ::KillTimer(hwnd, kSmoothProgressTimer);
    state.timer_running = false;
}

// 261228 FINAL-P1-11: under High Contrast the control shows the fraction
// directly, so `shown` snaps onto the reported target and the smooth timer
// stays disarmed (one rule for the setters and the live HC broadcasts).
inline void SnapSmoothProgressForHighContrast(HWND hwnd, SmoothProgressState& state) {
    state.shown = state.target;
    DisarmProgressTimer(hwnd, state);
}

inline void PaintSmoothProgress(HWND hwnd, HDC out) {
    auto it = ProgressMap().find(hwnd);
    if (it == ProgressMap().end()) return;
    SmoothProgressState& state = it->second;
    ControlPaintScope scope(out);
    if (!scope.Begin(hwnd)) return;
    ChromePaint& p = scope.paint;
    const ThemeTokens& t = *p.t;
    const int height = p.Height();

    p.FillRectRgb(p.client, p.state->plate_rgb);
    if (height < 3 || p.Width() < 4) return;
    const int radius = height / 2;
    RECT track = p.client;
    ::InflateRect(&track, -1, -1);
    const int track_w = static_cast<int>(track.right - track.left);
    RECT fill = track;
    if (state.indeterminate) {
        const int band = (std::max)(track_w / 4, ScaleDip(24, p.dpi));
        const int travel = track_w + band;
        const int offset = static_cast<int>(state.phase * static_cast<float>(travel));
        fill.left = track.left + (std::max)(0, offset - band);
        fill.right = (std::min)(fill.left + band, p.client.right - 1);
    } else {
        fill.right = track.left + static_cast<int>(state.shown * static_cast<float>(track_w));
    }
    const int step = ScaleDip(14, p.dpi);
    const int shimmer_offset = static_cast<int>(state.phase * static_cast<float>(step));
    const UINT32 shimmer = LightenRgb(t.accent_primary, 22);
    // 261227 1H-fix (W1R3 F-02/F-18): the shimmer is part of the SAME batch and
    // clipped with the target's own axis-aligned clip. The old code drew it after
    // EndDraw (D2D silently dropped it) under a GDI clip the target never saw.
    const bool shimmer_on = !state.reduced_motion &&
                            (fill.right - fill.left) >= ScaleDip(6, p.dpi);

    p.BeginDraw();
    p.FillRound(track, radius, t.surface_pressed);
    if (fill.right > fill.left) {
        p.FillRound(fill, radius, t.accent_primary);
        if (shimmer_on && p.rt != nullptr) {
            const D2D1_RECT_F clip = D2D1::RectF(
                static_cast<float>(fill.left), static_cast<float>(fill.top),
                static_cast<float>(fill.right), static_cast<float>(fill.bottom));
            p.rt->PushAxisAlignedClip(clip, D2D1_ANTIALIAS_MODE_ALIASED);
            for (int x = fill.left - height + shimmer_offset - step;
                 x < fill.right + step; x += step) {
                p.Line(x, fill.bottom, x + height, fill.top, shimmer, ScaleDip(1, p.dpi));
            }
            p.rt->PopAxisAlignedClip();
        }
    }
    p.EndDraw();

    // GDI leg: the same 45-degree shimmer, drawn after the (absent) batch under a
    // real clip region. On the D2D leg it already ran inside the batch.
    if (shimmer_on && p.rt == nullptr && fill.right > fill.left) {
        const int saved = ::SaveDC(p.dc);
        ::IntersectClipRect(p.dc, fill.left, fill.top, fill.right, fill.bottom);
        for (int x = fill.left - height + shimmer_offset - step; x < fill.right + step;
             x += step) {
            p.Line(x, fill.bottom, x + height, fill.top, shimmer, ScaleDip(1, p.dpi));
        }
        ::RestoreDC(p.dc, saved);
    }
}

// 261227 1H-fix (W1R3 F-04): under High Contrast the control reports the system
// palette instead of staying unpainted (the class has no background brush).
inline void PaintSystemProgress(HWND hwnd, HDC dc) {
    RECT rc{};
    ::GetClientRect(hwnd, &rc);
    if (rc.right - rc.left < 4 || rc.bottom - rc.top < 3) return;
    const auto it = ProgressMap().find(hwnd);
    const float fraction = it == ProgressMap().end() ? 0.0f : it->second.shown;
    HBRUSH face = ::GetSysColorBrush(COLOR_BTNFACE);
    HBRUSH accent = ::GetSysColorBrush(COLOR_HIGHLIGHT);
    ::FillRect(dc, &rc, face);
    RECT track = rc;
    ::InflateRect(&track, -1, -1);
    RECT fill = track;
    fill.right = fill.left + static_cast<LONG>(fraction *
                                               static_cast<float>(track.right - track.left));
    if (fill.right > fill.left) ::FillRect(dc, &fill, accent);
    HGDIOBJ old_pen = ::SelectObject(dc, ::GetStockObject(BLACK_PEN));
    HGDIOBJ old_brush = ::SelectObject(dc, ::GetStockObject(NULL_BRUSH));
    ::Rectangle(dc, rc.left, rc.top, rc.right, rc.bottom);
    ::SelectObject(dc, old_brush);
    ::SelectObject(dc, old_pen);
}

inline LRESULT CALLBACK SmoothProgressProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    // 261227 1H-fix (W1R3 F-04): cleanup runs before the High Contrast gate, the
    // same order the control painters use; otherwise the map entry and the timer
    // survive the window.
    if (msg == WM_NCDESTROY) {
        auto it = ProgressMap().find(hwnd);
        if (it != ProgressMap().end()) {
            DisarmProgressTimer(hwnd, it->second);
            ProgressMap().erase(it);
        }
        return ::DefWindowProcW(hwnd, msg, wp, lp);
    }
    // 261227 FR-W5: same ordering rule as DialogChromeProc - the
    // SPI_SETCLIENTAREAANIMATION broadcast must stop/re-arm the timer even
    // while High Contrast owns the paint path (the gate below would skip it).
    // 261228 FINAL-P1-11: DialogChromeProc relays SPI_SETHIGHCONTRAST down the
    // child tree too, so the HC snap/disarm rule re-evaluates live: entering
    // HC snaps `shown` and kills the timer, leaving HC resumes the smooth path
    // when client-area animation is allowed.
    if (msg == WM_SETTINGCHANGE) {
        if (wp == SPI_SETCLIENTAREAANIMATION || wp == SPI_SETHIGHCONTRAST) {
            auto it = ProgressMap().find(hwnd);
            if (it != ProgressMap().end()) {
                SmoothProgressState& state = it->second;
                if (wp == SPI_SETCLIENTAREAANIMATION) {
                    state.reduced_motion = !ClientAreaAnimationEnabled();
                }
                if (chrome::ShouldUseSystemHighContrastColors()) {
                    SnapSmoothProgressForHighContrast(hwnd, state);
                } else if (wp == SPI_SETCLIENTAREAANIMATION) {
                    if (state.reduced_motion) {
                        SnapSmoothProgressForHighContrast(hwnd, state);
                    } else {
                        ArmProgressTimer(hwnd, state);
                    }
                } else if (!state.reduced_motion && state.indeterminate) {
                    // Leaving High Contrast: determinate fractions were snapped
                    // live, so only the indeterminate shimmer needs the timer.
                    ArmProgressTimer(hwnd, state);
                }
                ::InvalidateRect(hwnd, nullptr, FALSE);
            }
        }
        return ::DefWindowProcW(hwnd, msg, wp, lp);
    }
    if (chrome::ShouldUseSystemHighContrastColors()) {
        if (msg == WM_PAINT) {
            PAINTSTRUCT ps{};
            HDC dc = ::BeginPaint(hwnd, &ps);
            PaintSystemProgress(hwnd, dc);
            ::EndPaint(hwnd, &ps);
            return 0;
        }
        if (msg == WM_PRINTCLIENT) {
            PaintSystemProgress(hwnd, reinterpret_cast<HDC>(wp));
            return 0;
        }
        if (msg == WM_ERASEBKGND) {
            RECT rc{};
            ::GetClientRect(hwnd, &rc);
            ::FillRect(reinterpret_cast<HDC>(wp), &rc,
                       ::GetSysColorBrush(COLOR_BTNFACE));
            return 1;
        }
        // 261228 FINAL-P1-11: the HC gate intercepts WM_TIMER, so a tick that
        // still arrives (HC flip whose broadcast never reached this child)
        // snaps the fraction and stops the 16 ms loop instead of spinning it
        // forever with `shown` frozen at 0%.
        if (msg == WM_TIMER && wp == kSmoothProgressTimer) {
            auto it = ProgressMap().find(hwnd);
            if (it != ProgressMap().end()) {
                SnapSmoothProgressForHighContrast(hwnd, it->second);
                ::InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;
        }
        return ::DefWindowProcW(hwnd, msg, wp, lp);
    }
    switch (msg) {
        case WM_ERASEBKGND: {
            HDC dc = reinterpret_cast<HDC>(wp);
            DialogChromeState& state = EnsureState(hwnd);
            if (state.resources.Acquire(state.tokens, state.dpi)) {
                RECT rc{};
                ::GetClientRect(hwnd, &rc);
                if (HBRUSH brush = state.resources.Brush(state.plate_rgb)) {
                    ::FillRect(dc, &rc, brush);
                    return 1;
                }
            }
            break;
        }
        case WM_PAINT: {
            PAINTSTRUCT ps{};
            HDC dc = ::BeginPaint(hwnd, &ps);
            PaintSmoothProgress(hwnd, dc);
            ::EndPaint(hwnd, &ps);
            return 0;
        }
        case WM_PRINTCLIENT:
            PaintSmoothProgress(hwnd, reinterpret_cast<HDC>(wp));
            return 0;
        case WM_TIMER: {
            if (wp != kSmoothProgressTimer) break;
            auto it = ProgressMap().find(hwnd);
            if (it == ProgressMap().end()) return 0;
            SmoothProgressState& state = it->second;
            // 261227 1H-fix (W1R3 F-10): a child window never receives the OS
            // broadcast, so the timer re-reads the motion preference about once
            // per half second and stops itself when animations are switched off.
            state.ticks = state.ticks + 1u;
            if ((state.ticks % 30u) == 0u) {
                const bool reduced = !ClientAreaAnimationEnabled();
                if (reduced != state.reduced_motion) {
                    state.reduced_motion = reduced;
                    if (reduced) {
                        state.shown = state.target;
                        state.phase = state.target;
                        DisarmProgressTimer(hwnd, state);
                    } else {
                        ArmProgressTimer(hwnd, state);
                    }
                }
            }
            const ULONGLONG now = ::GetTickCount64();
            const float dt = static_cast<float>(now - state.last_tick) / 1000.0f;
            state.last_tick = now;
            state.shown = StepProgressEma(state.shown, state.target, dt);
            state.phase += dt / 1.6f;
            if (state.phase >= 1.0f) state.phase -= 1.0f;
            ::InvalidateRect(hwnd, nullptr, FALSE);
            if (!state.indeterminate && state.shown == state.target) {
                DisarmProgressTimer(hwnd, state);
            }
            return 0;
        }
        default:
            break;
    }
    return ::DefWindowProcW(hwnd, msg, wp, lp);
}

inline const wchar_t* SmoothProgressClassName() noexcept {
    return L"EmebalaChromeSmoothProgress";
}

inline ATOM EnsureSmoothProgressClass() {
    static const ATOM atom = []() -> ATOM {
        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(wc);
        wc.style = CS_HREDRAW | CS_VREDRAW;
        wc.lpfnWndProc = SmoothProgressProc;
        wc.hInstance = ::GetModuleHandleW(nullptr);
        // 261227 4-kitfix: this project builds WITHOUT UNICODE (explicit-W API
        // idiom), so IDC_ARROW is an LPSTR here — use MAKEINTRESOURCEW like
        // badge.cpp/main.cpp instead of passing IDC_ARROW to LoadCursorW.
        wc.hCursor = ::LoadCursorW(nullptr, MAKEINTRESOURCEW(32512)); // IDC_ARROW
        wc.lpszClassName = SmoothProgressClassName();
        return ::RegisterClassExW(&wc);
    }();
    return atom;
}

inline HWND SmoothProgressControl(HWND parent, const RECT& rect, const ThemeTokens& t) {
    if (parent == nullptr || ::IsWindow(parent) == FALSE) return nullptr;
    if (EnsureSmoothProgressClass() == 0) return nullptr;
    DialogChromeState& dialog_state = EnsureState(parent);
    dialog_state.tokens = t;
    dialog_state.resources.Acquire(dialog_state.tokens, dialog_state.dpi);
    HWND progress = ::CreateWindowExW(
        0, SmoothProgressClassName(), L"", WS_CHILD | WS_VISIBLE | WS_CLIPSIBLINGS,
        rect.left, rect.top, rect.right - rect.left, rect.bottom - rect.top, parent,
        nullptr, ::GetModuleHandleW(nullptr), nullptr);
    if (progress == nullptr) return nullptr;
    SmoothProgressState& state = ProgressMap()[progress];
    state.reduced_motion = !ClientAreaAnimationEnabled();
    ::InvalidateRect(progress, nullptr, FALSE);
    return progress;
}

inline void SetSmoothProgressFraction(HWND hwnd, float fraction) {
    auto it = ProgressMap().find(hwnd);
    if (it == ProgressMap().end()) return;
    const float clamped = fraction < 0.0f ? 0.0f : (fraction > 1.0f ? 1.0f : fraction);
    it->second.target = clamped;
    // 261228 FINAL-P1-11: under High Contrast the painted bar reads `shown`
    // and the timer tick never runs, so the target must land directly and the
    // timer must not arm.
    if (chrome::ShouldUseSystemHighContrastColors()) {
        SnapSmoothProgressForHighContrast(hwnd, it->second);
        ::InvalidateRect(hwnd, nullptr, FALSE);
        return;
    }
    if (it->second.reduced_motion) {
        it->second.shown = clamped;
        it->second.phase = clamped;
        ::InvalidateRect(hwnd, nullptr, FALSE);
        return;
    }
    ArmProgressTimer(hwnd, it->second);
    ::InvalidateRect(hwnd, nullptr, FALSE);
}

inline void SetSmoothProgressIndeterminate(HWND hwnd, bool indeterminate) {
    auto it = ProgressMap().find(hwnd);
    if (it == ProgressMap().end()) return;
    it->second.indeterminate = indeterminate;
    if (indeterminate) {
        if (!it->second.reduced_motion) ArmProgressTimer(hwnd, it->second);
    } else if (it->second.shown == it->second.target) {
        DisarmProgressTimer(hwnd, it->second);
    }
    ::InvalidateRect(hwnd, nullptr, FALSE);
}

inline float SmoothProgressFraction(HWND hwnd) {
    const auto it = ProgressMap().find(hwnd);
    return it == ProgressMap().end() ? 0.0f : it->second.shown;
}

inline void DestroySmoothProgressControl(HWND hwnd) {
    if (hwnd != nullptr && ::IsWindow(hwnd) != FALSE) ::DestroyWindow(hwnd);
}

} // namespace dialogchrome
} // namespace ui
} // namespace emebalachat
