#pragma once

// ---------------------------------------------------------------------------
// 261129_0200 (Proposal B unit 3, architect-report §3.3): the settings-hub
// chrome subclass stack. The hub's tab strip, push buttons, check/radio
// toggles and closed combo boxes take pixel ownership through SetWindowSubclass
// (WM_PAINT + WM_PRINTCLIENT + WM_ERASEBKGND, zero template/draw-style changes):
//   * HubTabStripSubclass    - the 4-tab strip, per-theme shapes (Fluent pill /
//                              Editorial underline + hairline / Monolith top
//                              cap + separators), the light TABP_PANE band is
//                              gone (surface_card fill end to end, S4).
//   * ChromePushButtonSubclass - push face (elevated/hover/pressed/disabled),
//                              the BS_DEFPUSHBUTTON (= [확인]/IDOK) variant in
//                              accent_primary + accent_ink, the danger variant
//                              (kIdResetDefaults) in danger_* , a 2px
//                              focus_ring ring (WM_QUERYUISTATE aware).
//   * ChromeToggleSubclass   - check box / radio circle: border_strong outline
//                              (>= 3:1 on the card), accent_primary fill +
//                              accent_ink mark when checked, text_secondary
//                              label (radio mutual exclusion stays native).
//   * ChromeComboSubclass    - the CLOSED CBS_DROPDOWNLIST face (elevated face,
//                              border_strong frame, text_primary selection
//                              text, chevron); its display child is suppressed
//                              so no native pixel can double-paint. The popped
//                              dropdown list keeps the explorer-dark theme.
//
// House rules honored here (architect-report §3.3 + unit-1 finding 1):
//   * This header NEVER names the chrome helper header directly (the
//     261128_chrome_foundation suite pins its includer count by a raw text
//     scan); the two seams it needs - the High Contrast delegation gate and
//     the palette provider - are declared below. The gate is DEFINED inline
//     in that chrome helper header (namespace emebalachat::ui::chrome) and
//     only CALLED from settings_hub_window.cpp; the palette provider is
//     DEFINED in settings_hub_window.cpp, a TU that already includes it.
//   * The High Contrast gate is the FIRST branch of every proc (spec §5.1-3):
//     when a system High Contrast theme is active the whole stack delegates to
//     the system colors via DefSubclassProc.
//   * GDI handles live in the function-static HubChromeResources() holder
//     (the HubDarkBrushes pattern): Acquire() recreates the set only when the
//     theme key moves, Reset() on WM_DESTROY. Paint-time creation is
//     forbidden - the T2 leak gate counts GetGuiResources across 20 cycles.
//   * WM_PAINT / WM_PRINTCLIENT / WM_PRINT share ONE paint body per control,
//     so a headless WM_PRINT capture carries the exact pixels a shown window
//     renders (capture parity, the 261129_0200 unit-2 precedent).
//   * Input stays native: BN_CLICKED / BM_GETSTATE / keyboard activation /
//     IsDialogMessage routing are never intercepted - the subclasses paint.
// ---------------------------------------------------------------------------

#include <string>
#include <unordered_map>

#include <windows.h>
#include <commctrl.h>

#include "dpi.hpp"                 // WindowDpi, ScaleDipsToPixels
#include "settings_hub_window.hpp" // the hub control ids (kIdTab, kHubPageControlIds)

namespace emebalachat {
namespace ui {

// The High Contrast delegation gate every proc delegates to first (spec
// §5.1-3). Declared in the SAME namespace the chrome helper header defines it
// in (emebalachat::ui::chrome) so this header stays self-contained: a TU that
// includes only this header still compiles the fully-qualified calls below (a
// declaration nested in hubchrome would be an unrelated symbol that fails to
// link the moment anything uses it). The includer-count pin is a raw text
// scan, so the definition's header stays unnamed here.
namespace chrome {
bool ShouldUseSystemHighContrastColors();
}

namespace hubchrome {

// The palette provider's return type: a fresh snapshot of the ACTIVE theme
// tokens (raw 0xRRGGBB order), built in the cpp where theme.hpp is includable.
// Reading it at PAINT time is what makes a live theme preview recolor the
// controls at once.
struct HubChromePalette {
    UINT32 surface_card = 0;
    UINT32 surface_elevated = 0;
    UINT32 surface_hover = 0;
    UINT32 surface_pressed = 0;
    UINT32 text_primary = 0;
    UINT32 text_secondary = 0;
    UINT32 text_dim = 0;
    UINT32 accent_primary = 0;
    UINT32 accent_subtle = 0;
    UINT32 accent_ink = 0;
    UINT32 danger_fill = 0;
    UINT32 danger_hover = 0;
    UINT32 danger_stroke = 0;
    UINT32 danger_ink = 0;
    UINT32 border_strong = 0;
    UINT32 focus_ring = 0;
    // border_subtle already composited over the card (BlendOver) - GDI has no
    // alpha; feeding the raw alpha token to a pen is the S2 white-line bug.
    UINT32 border_subtle_blended = 0;
    float card_radius = 0.0f;
    float control_radius = 0.0f;
    float tab_radius = 0.0f;
    int tab_indicator = 0;  // 0 pill / 1 underline / 2 top cap + separators
    bool section_hairline = false;
    char theme_key[12] = {}; // "fluent" / "editorial" / "monolith"
};
HubChromePalette AcquireHubChromePalette();

// ---- pure paint-decision helpers (headless-testable, no Win32 calls) ------

// 0xRRGGBB -> 0x00BBGGRR at the GDI edge.
constexpr COLORREF HubChromeGdi(UINT32 rgb) {
    return static_cast<COLORREF>(((rgb & 0xFF0000u) >> 16) |
                                 (rgb & 0x00FF00u) |
                                 ((rgb & 0x0000FFu) << 16));
}

// Push-button visual states.
inline constexpr int kHubPushNormal = 0;
inline constexpr int kHubPushHover = 1;
inline constexpr int kHubPushPressed = 2;
inline constexpr int kHubPushDisabled = 3;

constexpr UINT32 HubPushFill(const HubChromePalette& p, int state, bool accent,
                             bool danger) {
    if (state == kHubPushDisabled) return p.surface_pressed;
    if (state == kHubPushPressed)
        return danger ? p.danger_hover : (accent ? p.accent_primary
                                                 : p.surface_pressed);
    if (state == kHubPushHover)
        return danger ? p.danger_hover : (accent ? p.accent_primary
                                                 : p.surface_hover);
    return danger ? p.danger_fill : (accent ? p.accent_primary
                                            : p.surface_elevated);
}
constexpr UINT32 HubPushInk(const HubChromePalette& p, int state, bool accent,
                            bool danger) {
    if (state == kHubPushDisabled) return p.text_dim;
    return danger ? p.danger_ink : (accent ? p.accent_ink : p.text_primary);
}
// 0 = frameless (accent fills carry no border; focus ring is separate).
constexpr UINT32 HubPushBorder(const HubChromePalette& p, int state, bool accent,
                               bool danger) {
    if (state == kHubPushDisabled || accent) return 0;
    return danger ? p.danger_stroke : p.border_strong;
}

// Toggle (check/radio) colors.
constexpr UINT32 HubToggleBoxBorder(const HubChromePalette& p, bool checked,
                                    bool disabled) {
    if (disabled) return p.text_dim;
    (void)checked;
    return p.border_strong; // >= 3:1 on the card (T0 pinned)
}
constexpr UINT32 HubToggleBoxFill(const HubChromePalette& p, bool checked) {
    return checked ? p.accent_primary : p.surface_card;
}
constexpr UINT32 HubToggleMarkInk(const HubChromePalette& p, bool checked) {
    return checked ? p.accent_ink : 0;
}
constexpr UINT32 HubToggleLabelInk(const HubChromePalette& p, bool checked,
                                   bool disabled) {
    if (disabled) return p.text_dim;
    return checked ? p.text_primary : p.text_secondary;
}

// Closed-combo colors.
constexpr UINT32 HubComboFace(const HubChromePalette& p, bool disabled) {
    return disabled ? p.surface_pressed : p.surface_elevated;
}
constexpr UINT32 HubComboInk(const HubChromePalette& p, bool disabled) {
    return disabled ? p.text_dim : p.text_primary;
}
constexpr UINT32 HubComboBorder(const HubChromePalette& p, bool disabled) {
    return disabled ? p.text_dim : p.border_strong;
}

// The toggle glyph box in physical px (13 DIP nominal).
constexpr int HubToggleBoxSize(UINT dpi) {
    return ui::ScaleDipsToPixels(13, dpi);
}

// 261203_0001 fix round 4 (R4-02): the push button's caption rect and its
// ellipsis decision, in ONE place. The PAINTER is the helper's only reader
// (PaintHubPushButton -> HubPushCaptionBoxFor at the DrawTextW call); the
// layout fit gates size the button from the same caption + text_pad terms
// (HubFitWidthFor) but never call this helper — the two stay consistent by
// sharing the formula inputs, not by sharing this function.
//
// The defect: the painter inset its text rect by radius + 2 per side while the
// measured layout sizes the button to caption + 2*text_pad (HubFitWidthFor).
// On Fluent (radius 5) that painter box was 38 px against a 44 px caption, so
// DT_END_ELLIPSIS dropped the tail glyph and the button read "Searc…"
// (measured 96 DPI; Editorial/Monolith stayed green, which is why the ellipsis
// looked theme-random). The caption rect now spends the layout's own
// `text_pad` and keeps the caption's measured width, so the ellipsis flag is
// reached ONLY when the button really is narrower than its caption.
struct HubPushCaptionBox {
    RECT rc = {};
    bool needs_ellipsis = false;
};

constexpr HubPushCaptionBox HubPushCaptionBoxFor(const RECT& client,
                                                 int caption_cx, int text_pad) {
    HubPushCaptionBox out;
    out.rc = client;
    const int cap = caption_cx > 0 ? caption_cx : 0;
    const int pad = text_pad > 0 ? text_pad : 0;
    const int spare = (client.right - client.left) - cap;
    // Spend half the spare width per side, never more than the layout's pad:
    // the rendered box is then >= the caption whenever the button can hold it.
    int margin = spare > 0 ? spare / 2 : 0;
    if (margin > pad) margin = pad;
    out.rc.left += margin;
    out.rc.right -= margin;
    out.needs_ellipsis = (out.rc.right - out.rc.left) < cap;
    return out;
}

// The text margin a push button keeps from its rounded corners, in DIP. It is
// the CAP on the caption margin above (the glyph box can never reach the arc).
// Kept next to the box formula so both read the same authoring unit.
inline constexpr int kHubPushCaptionPadDip = 4;
// The tab-strip row height from the measured caption height.
constexpr int HubTabRowHeight(int text_cy) {
    return text_cy + 2 * (text_cy / 3 + 2);
}
// A DIP radius in physical px, floored at 0 (Monolith stays square).
constexpr int HubChromeRadius(float radius_dip, UINT dpi) {
    return radius_dip <= 0.0f ? 0 : ui::ScaleDipsToPixels(
        static_cast<int>(radius_dip + 0.5f), dpi);
}

// ---- the pure install contract (the subclass-parity gate maps ids to kinds)-

enum HubChromeKind : int {
    kHubChromeNone = 0,
    kHubChromeTabStrip = 1,
    kHubChromePushButton = 2,
    kHubChromeCheckToggle = 3,
    kHubChromeRadioToggle = 4,
    kHubChromeClosedCombo = 5,
};

// Which chrome paint owns a hub control id. IDOK / IDCANCEL are push buttons;
// kIdTab is the tab strip; the page tables carry the rest. ids no chrome
// control owns (labels, edits, STATICs) read kHubChromeNone.
constexpr HubChromeKind HubChromeKindForId(WORD id) {
    namespace sh = emebalachat::settings_hub;
    if (id == sh::kIdTab) return kHubChromeTabStrip;
    if (id == IDOK || id == IDCANCEL) return kHubChromePushButton;
    switch (id) {
        case sh::kIdUiLanguageSearch:
        case sh::kIdCheatSheet:
        case sh::kIdOpenAi:
        case sh::kIdGgufManager:
        case sh::kIdModelDownload:
        case sh::kIdResetDeclared:
        case sh::kIdTypingPairChange:
        case sh::kIdDragPairChange:
        case sh::kIdUserLangAdd:
        case sh::kIdUserLangManage:
        case sh::kIdOpenConfigFolder:
        case sh::kIdCheckUpdates:
        case sh::kIdResetDefaults:
            return kHubChromePushButton;
        case sh::kIdAutoSend:
        case sh::kIdBackTranslation:
        case sh::kIdLocalContext:
        case sh::kIdSound:
        case sh::kIdBadge:
        case sh::kIdStartWithWindows:
        case sh::kIdDragToTranslate:
        case sh::kIdCloudFallbackEngines:
        case sh::kIdDiagLogEnabled:
        case sh::kIdDiagLogContent:
            return kHubChromeCheckToggle;
        case sh::kIdThemeFluent:
        case sh::kIdThemeEditorial:
        case sh::kIdThemeMonolith:
        case sh::kIdPresetAccurate:
        case sh::kIdPresetNatural:
        case sh::kIdPresetBalanced:
        case sh::kIdPresetCustom:
            return kHubChromeRadioToggle;
        case sh::kIdWarmupCombo:
        case sh::kIdActiveEngineCombo:
            return kHubChromeClosedCombo;
        default:
            return kHubChromeNone;
    }
}

// ---- the GDI resource holder (function-static RAII, the HubDarkBrushes
// pattern: HubDialogState is copy-assigned at open time, so no raw handle may
// live in it). Acquire() recreates the set ONLY when the theme key moves, so
// a 20-cycle theme loop holds a CONSTANT object count (the T2 leak gate). ----

class HubChromeResourceSet {
public:
    HubChromeResourceSet() = default;
    HubChromeResourceSet(const HubChromeResourceSet&) = delete;
    HubChromeResourceSet& operator=(const HubChromeResourceSet&) = delete;
    ~HubChromeResourceSet() { Reset(); }

    bool Acquire(const HubChromePalette& p) {
        const std::string key(p.theme_key);
        if (key == key_ && ready_) return true;
        Reset();
        card_ = ::CreateSolidBrush(HubChromeGdi(p.surface_card));
        elevated_ = ::CreateSolidBrush(HubChromeGdi(p.surface_elevated));
        hover_ = ::CreateSolidBrush(HubChromeGdi(p.surface_hover));
        pressed_ = ::CreateSolidBrush(HubChromeGdi(p.surface_pressed));
        accent_ = ::CreateSolidBrush(HubChromeGdi(p.accent_primary));
        accent_subtle_ = ::CreateSolidBrush(HubChromeGdi(p.accent_subtle));
        danger_fill_ = ::CreateSolidBrush(HubChromeGdi(p.danger_fill));
        danger_hover_ = ::CreateSolidBrush(HubChromeGdi(p.danger_hover));
        border_pen_ = ::CreatePen(PS_SOLID, 1, HubChromeGdi(p.border_strong));
        focus_pen_ = ::CreatePen(PS_SOLID, 2, HubChromeGdi(p.focus_ring));
        danger_pen_ = ::CreatePen(PS_SOLID, 1, HubChromeGdi(p.danger_stroke));
        hairline_pen_ = ::CreatePen(PS_SOLID, 1,
                                    HubChromeGdi(p.border_subtle_blended));
        key_ = key;
        ready_ = ok();
        return ready_;
    }

    void Reset() {
        HGDIOBJ* objs[] = {
            reinterpret_cast<HGDIOBJ*>(&card_),
            reinterpret_cast<HGDIOBJ*>(&elevated_),
            reinterpret_cast<HGDIOBJ*>(&hover_),
            reinterpret_cast<HGDIOBJ*>(&pressed_),
            reinterpret_cast<HGDIOBJ*>(&accent_),
            reinterpret_cast<HGDIOBJ*>(&accent_subtle_),
            reinterpret_cast<HGDIOBJ*>(&danger_fill_),
            reinterpret_cast<HGDIOBJ*>(&danger_hover_)};
        for (HGDIOBJ* o : objs) {
            if (*o != nullptr) ::DeleteObject(*o);
            *o = nullptr;
        }
        HPEN* pens[] = {&border_pen_, &focus_pen_, &danger_pen_, &hairline_pen_};
        for (HPEN* p : pens) {
            if (*p != nullptr) ::DeleteObject(*p);
            *p = nullptr;
        }
        key_.clear();
        ready_ = false;
    }

    bool ok() const {
        return card_ != nullptr && elevated_ != nullptr &&
               hover_ != nullptr && pressed_ != nullptr &&
               accent_ != nullptr && accent_subtle_ != nullptr &&
               danger_fill_ != nullptr && danger_hover_ != nullptr &&
               border_pen_ != nullptr && focus_pen_ != nullptr &&
               danger_pen_ != nullptr && hairline_pen_ != nullptr;
    }

    HBRUSH card() const { return card_; }
    HBRUSH elevated() const { return elevated_; }
    HBRUSH hover() const { return hover_; }
    HBRUSH pressed() const { return pressed_; }
    HBRUSH accent() const { return accent_; }
    HBRUSH accent_subtle() const { return accent_subtle_; }
    HBRUSH danger_fill() const { return danger_fill_; }
    HBRUSH danger_hover() const { return danger_hover_; }
    HPEN border_pen() const { return border_pen_; }
    HPEN focus_pen() const { return focus_pen_; }
    HPEN danger_pen() const { return danger_pen_; }
    HPEN hairline_pen() const { return hairline_pen_; }

private:
    HBRUSH card_ = nullptr;
    HBRUSH elevated_ = nullptr;
    HBRUSH hover_ = nullptr;
    HBRUSH pressed_ = nullptr;
    HBRUSH accent_ = nullptr;
    HBRUSH accent_subtle_ = nullptr;
    HBRUSH danger_fill_ = nullptr;
    HBRUSH danger_hover_ = nullptr;
    HPEN border_pen_ = nullptr;
    HPEN focus_pen_ = nullptr;
    HPEN danger_pen_ = nullptr;
    HPEN hairline_pen_ = nullptr;
    std::string key_;
    bool ready_ = false;
};

inline HubChromeResourceSet& HubChromeResources() {
    static HubChromeResourceSet set;
    return set;
}

// ---- the transient hover/pressed tracking (GUI-thread-only, one map) ------

inline std::unordered_map<HWND, unsigned>& HubChromeCtlState() {
    static std::unordered_map<HWND, unsigned> state;
    return state;
}
inline constexpr unsigned kHubChromeHover = 1u;
inline constexpr unsigned kHubChromeMouseDown = 2u;

inline bool HubChromeFlag(HWND hwnd, unsigned flag) {
    const auto it = HubChromeCtlState().find(hwnd);
    return it != HubChromeCtlState().end() && (it->second & flag) != 0;
}
inline void HubChromeSetFlag(HWND hwnd, unsigned flag, bool on) {
    unsigned& v = HubChromeCtlState()[hwnd];
    v = on ? (v | flag) : (v & ~flag);
    if (v == 0) HubChromeCtlState().erase(hwnd);
}
inline void HubChromeDropState(HWND hwnd) { HubChromeCtlState().erase(hwnd); }

// ---- shared paint bodies (WM_PAINT / WM_PRINTCLIENT / WM_PRINT all land
// here, so the capture pixels are the shown pixels) -------------------------

inline bool HubChromeIsHidden(HWND hwnd) {
    return (::GetWindowLongW(hwnd, GWL_STYLE) & WS_VISIBLE) == 0;
}
inline bool HubChromeFocusHidden(HWND hwnd) {
    return (LOWORD(::SendMessageW(hwnd, WM_QUERYUISTATE, 0, 0)) &
            UISF_HIDEFOCUS) != 0;
}

// WM_ERASEBKGND: fill the parent card face (the dialog face is the same
// surface_card, so the seam can never flash a light band).
inline bool HubChromeEraseFace(HWND hwnd, HDC dc) {
    const HubChromePalette pal = AcquireHubChromePalette();
    if (!HubChromeResources().Acquire(pal)) return false;
    RECT rc{};
    ::GetClientRect(hwnd, &rc);
    ::FillRect(dc, &rc, HubChromeResources().card());
    return true;
}

inline void HubChromeFrame(HDC dc, const RECT& rc, int radius, HBRUSH fill,
                           HPEN border) {
    HGDIOBJ old_brush = ::SelectObject(dc, fill);
    HGDIOBJ old_pen =
        ::SelectObject(dc, border != nullptr ? border
                                             : static_cast<HPEN>(::GetStockObject(NULL_PEN)));
    if (radius > 0) {
        ::RoundRect(dc, rc.left, rc.top, rc.right, rc.bottom, radius * 2,
                    radius * 2);
    } else {
        ::Rectangle(dc, rc.left, rc.top, rc.right, rc.bottom);
    }
    ::SelectObject(dc, old_pen);
    ::SelectObject(dc, old_brush);
}

// The push-button body. `danger` rides the install-time subclass ref.
inline bool PaintHubChromePush(HWND hwnd, HDC dc, bool danger,
                               bool heart = false) {
    const HubChromePalette pal = AcquireHubChromePalette();
    if (!HubChromeResources().Acquire(pal)) return false;
    const UINT dpi = ui::WindowDpi(hwnd);
    const LONG style = ::GetWindowLongW(hwnd, GWL_STYLE);
    const bool disabled = (style & WS_DISABLED) != 0;
    // The accent variant keys off the DIALOG's default id (DM_GETDEFID), not
    // the transient BS_DEFPUSHBUTTON style bit: the dialog manager strips and
    // restores that bit as focus moves (measured: gone while a page-0 control
    // holds focus, back after a radio click), which would flicker the accent
    // fill. Enter always rides the default id, so the paint follows it.
    const LRESULT defid = ::SendMessageW(::GetParent(hwnd), DM_GETDEFID, 0, 0);
    const bool accent =
        !danger && (HIWORD(defid) & DC_HASDEFID) != 0 &&
        static_cast<WORD>(LOWORD(defid)) ==
            static_cast<WORD>(::GetDlgCtrlID(hwnd));
    int state = kHubPushNormal;
    if (disabled) state = kHubPushDisabled;
    else if (HubChromeFlag(hwnd, kHubChromeMouseDown) ||
             (::SendMessageW(hwnd, BM_GETSTATE, 0, 0) & BST_PUSHED) != 0)
        state = kHubPushPressed;
    else if (HubChromeFlag(hwnd, kHubChromeHover))
        state = kHubPushHover;

    RECT rc{};
    ::GetClientRect(hwnd, &rc);
    const int radius = HubChromeRadius(pal.control_radius, dpi);
    HBRUSH fill = ::CreateSolidBrush(HubChromeGdi(HubPushFill(pal, state, accent, danger)));
    if (fill == nullptr) return false;
    const UINT32 border_rgb = HubPushBorder(pal, state, accent, danger);
    HPEN border = nullptr;
    if (border_rgb != 0) border = ::CreatePen(PS_SOLID, 1, HubChromeGdi(border_rgb));
    HubChromeFrame(dc, rc, radius, fill, border);
    if (border != nullptr) ::DeleteObject(border);
    ::DeleteObject(fill);

    // The label: the button's own caption in its own font, themed ink.
    wchar_t text[256] = {};
    ::GetWindowTextW(hwnd, text, 255);
    if (text[0] != L'\0') {
        HGDIOBJ old_font =
            ::SelectObject(
                dc, reinterpret_cast<HGDIOBJ>(::SendMessageW(hwnd, WM_GETFONT, 0, 0)));
        ::SetBkMode(dc, TRANSPARENT);
        ::SetTextColor(dc, HubChromeGdi(HubPushInk(pal, state, accent, danger)));
        // 261205_0002 (designer heart-links): the heart/support button
        // (kIdSupportEmebala) reserves a square icon slot at the inline-start
        // edge; the caption re-centers over the remaining width and the heart
        // vector (two Bezier lobes, the same hand-drawn idiom as the About
        // card's pill) fills the slot in the theme's danger_stroke red.
        int icon_slot = 0;
        if (heart) {
            icon_slot = (rc.bottom - rc.top) > 0 ? (rc.bottom - rc.top) : 0;
            const int hl = rc.left + (icon_slot / 6);
            const int ht = rc.top + (icon_slot / 6);
            const int hr = rc.left + icon_slot - (icon_slot / 6);
            const int hb = rc.bottom - (icon_slot / 6);
            const int hw = hr - hl;
            const int hh = hb - ht;
            if (hw > 2 && hh > 2) {
                const int hx[12] = {
                    // left lower side (up from the bottom tip)
                    hl + hw * 35 / 100, ht + hh * 85 / 100,
                    hl,                 ht + hh * 75 / 100,
                    hl,                 ht + hh * 45 / 100,
                    // left lobe into the center dip
                    hl,                 ht + hh * 20 / 100,
                    hl + hw * 20 / 100, ht,
                    hl + hw * 50 / 100, ht + hh * 25 / 100,
                };
                const int hx2[12] = {
                    // right lobe out of the dip
                    hl + hw * 80 / 100, ht,
                    hr,                 ht + hh * 20 / 100,
                    hr,                 ht + hh * 45 / 100,
                    // right lower side down to the bottom tip
                    hr,                 ht + hh * 75 / 100,
                    hl + hw * 65 / 100, ht + hh * 85 / 100,
                    hl + hw * 50 / 100, hb,
                };
                HBRUSH heart_fill =
                    ::CreateSolidBrush(HubChromeGdi(pal.danger_stroke));
                if (heart_fill != nullptr) {
                    HGDIOBJ old_brush = ::SelectObject(dc, heart_fill);
                    ::BeginPath(dc);
                    ::MoveToEx(dc, hl + hw * 50 / 100, hb, nullptr);
                    ::PolyBezierTo(dc, reinterpret_cast<const POINT*>(hx), 6);
                    ::PolyBezierTo(dc, reinterpret_cast<const POINT*>(hx2), 6);
                    ::EndPath(dc);
                    ::FillPath(dc);
                    ::SelectObject(dc, old_brush);
                    ::DeleteObject(heart_fill);
                }
            }
        }
        // 261203_0001 fix round 4 (R4-02): the text rect comes from the SHARED
        // HubPushCaptionBoxFor formula - the caption's own measured width plus
        // the layout's text_pad - instead of the old radius + 2 inset, which
        // made a 38 px box for a 44 px caption on Fluent and ellipsized it to
        // "Searc…". The ellipsis flag is applied only when the button really is
        // too narrow for its caption, so nothing clips.
        SIZE cap_sz{};
        int caption_cx = 0;
        if (::GetTextExtentPoint32W(dc, text,
                                    static_cast<int>(
                                        std::char_traits<wchar_t>::length(text)),
                                    &cap_sz) != FALSE) {
            caption_cx = static_cast<int>(cap_sz.cx);
        }
        const int text_pad = ui::ScaleDipsToPixels(kHubPushCaptionPadDip, dpi);
        // The heart variant's caption re-centers over the width left of the
        // icon slot, so the glyph box and the ellipsis decision both see the
        // same reduced client width.
        RECT content_rc = rc;
        content_rc.left += icon_slot;
        const HubPushCaptionBox box =
            HubPushCaptionBoxFor(content_rc, caption_cx, text_pad);
        RECT trc = box.rc;
        ::DrawTextW(dc, text, -1, &trc,
                    DT_SINGLELINE | DT_VCENTER | DT_CENTER |
                        (box.needs_ellipsis ? DT_END_ELLIPSIS : 0u));
        ::SelectObject(dc, old_font);
    }

    // The 2px focus ring (hidden when the dialog manager suppresses focus
    // visuals - WM_QUERYUISTATE).
    if (!disabled && ::GetFocus() == hwnd && !HubChromeFocusHidden(hwnd)) {
        RECT frc = rc;
        ::InflateRect(&frc, -1, -1);
        HGDIOBJ old_pen = ::SelectObject(dc, HubChromeResources().focus_pen());
        HGDIOBJ old_brush =
            ::SelectObject(dc, ::GetStockObject(NULL_BRUSH));
        if (radius > 0)
            ::RoundRect(dc, frc.left, frc.top, frc.right, frc.bottom,
                        radius * 2, radius * 2);
        else
            ::Rectangle(dc, frc.left, frc.top, frc.right, frc.bottom);
        ::SelectObject(dc, old_brush);
        ::SelectObject(dc, old_pen);
    }
    return true;
}

// The check/radio body. `radio` rides the install-time subclass ref.
inline bool PaintHubChromeToggle(HWND hwnd, HDC dc, bool radio) {
    const HubChromePalette pal = AcquireHubChromePalette();
    if (!HubChromeResources().Acquire(pal)) return false;
    const UINT dpi = ui::WindowDpi(hwnd);
    const LONG style = ::GetWindowLongW(hwnd, GWL_STYLE);
    const bool disabled = (style & WS_DISABLED) != 0;
    const bool checked =
        (::SendMessageW(hwnd, BM_GETCHECK, 0, 0) & BST_CHECKED) != 0;

    RECT rc{};
    ::GetClientRect(hwnd, &rc);
    if (rc.right - rc.left < 8 || rc.bottom - rc.top < 4) return true;

    const int box = HubToggleBoxSize(dpi);
    RECT brc{rc.left, rc.top + ((rc.bottom - rc.top) - box) / 2, rc.left + box,
             rc.top + ((rc.bottom - rc.top) + box) / 2};

    // The box outline (>= 3:1 on the card) + the checked accent fill.
    HPEN border_pen = ::CreatePen(
        PS_SOLID, 1, HubChromeGdi(HubToggleBoxBorder(pal, checked, disabled)));
    if (border_pen == nullptr) return false;
    HBRUSH fill = ::CreateSolidBrush(HubChromeGdi(HubToggleBoxFill(pal, checked)));
    if (fill == nullptr) {
        ::DeleteObject(border_pen);
        return false;
    }
    HGDIOBJ old_pen = ::SelectObject(dc, border_pen);
    HGDIOBJ old_brush = ::SelectObject(dc, fill);
    if (radio) ::Ellipse(dc, brc.left, brc.top, brc.right, brc.bottom);
    else {
        const int radius = HubChromeRadius(pal.control_radius > 3.0f ? 3.0f
                                                                     : pal.control_radius,
                                           dpi);
        if (radius > 0)
            ::RoundRect(dc, brc.left, brc.top, brc.right, brc.bottom,
                        radius * 2, radius * 2);
        else
            ::Rectangle(dc, brc.left, brc.top, brc.right, brc.bottom);
    }
    ::SelectObject(dc, old_brush);
    ::SelectObject(dc, old_pen);
    ::DeleteObject(fill);
    ::DeleteObject(border_pen);

    // The checked mark: an ink check polyline / dot inside the accent fill.
    if (checked) {
        HPEN mark_pen = ::CreatePen(
            PS_SOLID, ui::ScaleDipsToPixels(2, dpi),
            HubChromeGdi(HubToggleMarkInk(pal, true)));
        if (mark_pen != nullptr) {
            old_pen = ::SelectObject(dc, mark_pen);
            if (radio) {
                const int dot = box / 2 - ui::ScaleDipsToPixels(3, dpi) / 2;
                const int cxm = (brc.left + brc.right) / 2;
                const int cym = (brc.top + brc.bottom) / 2;
                HBRUSH dot_brush = ::CreateSolidBrush(
                    HubChromeGdi(HubToggleMarkInk(pal, true)));
                if (dot_brush != nullptr) {
                    old_brush = ::SelectObject(dc, dot_brush);
                    ::Ellipse(dc, cxm - dot, cym - dot, cxm + dot, cym + dot);
                    ::SelectObject(dc, old_brush);
                    ::DeleteObject(dot_brush);
                }
            } else {
                const int ix = ui::ScaleDipsToPixels(3, dpi);
                const int iy = ui::ScaleDipsToPixels(3, dpi);
                POINT pts[3] = {
                    {brc.left + ix, (brc.top + brc.bottom) / 2},
                    {(brc.left + brc.right) / 2 - 1, brc.bottom - iy},
                    {brc.right - ix, brc.top + iy}};
                ::Polyline(dc, pts, 3);
            }
            ::SelectObject(dc, old_pen);
            ::DeleteObject(mark_pen);
        }
    }

    // The label, themed ink, single line.
    wchar_t text[256] = {};
    ::GetWindowTextW(hwnd, text, 255);
    if (text[0] != L'\0') {
        const int gap = ui::ScaleDipsToPixels(5, dpi);
        RECT trc{rc.left + box + gap, rc.top, rc.right, rc.bottom};
        HGDIOBJ old_font =
            ::SelectObject(
                dc, reinterpret_cast<HGDIOBJ>(::SendMessageW(hwnd, WM_GETFONT, 0, 0)));
        ::SetBkMode(dc, TRANSPARENT);
        ::SetTextColor(dc,
                       HubChromeGdi(HubToggleLabelInk(pal, checked, disabled)));
        ::DrawTextW(dc, text, -1, &trc,
                    DT_SINGLELINE | DT_LEFT | DT_VCENTER | DT_END_ELLIPSIS);
        ::SelectObject(dc, old_font);
    }

    if (!disabled && ::GetFocus() == hwnd && !HubChromeFocusHidden(hwnd)) {
        RECT frc = rc;
        ::InflateRect(&frc, -1, -1);
        HGDIOBJ old2_pen = ::SelectObject(dc, HubChromeResources().focus_pen());
        HGDIOBJ old2_brush = ::SelectObject(dc, ::GetStockObject(NULL_BRUSH));
        ::Rectangle(dc, frc.left, frc.top, frc.right, frc.bottom);
        ::SelectObject(dc, old2_brush);
        ::SelectObject(dc, old2_pen);
    }
    return true;
}

// The closed combo body (the popped list is NOT ours - it keeps the
// explorer-dark theme).
inline bool PaintHubChromeCombo(HWND hwnd, HDC dc) {
    const HubChromePalette pal = AcquireHubChromePalette();
    if (!HubChromeResources().Acquire(pal)) return false;
    const UINT dpi = ui::WindowDpi(hwnd);
    const LONG style = ::GetWindowLongW(hwnd, GWL_STYLE);
    const bool disabled = (style & WS_DISABLED) != 0;

    RECT rc{};
    ::GetClientRect(hwnd, &rc);
    const int radius = HubChromeRadius(pal.control_radius, dpi);
    HBRUSH fill = ::CreateSolidBrush(HubChromeGdi(HubComboFace(pal, disabled)));
    if (fill == nullptr) return false;
    HPEN border = ::CreatePen(PS_SOLID, 1,
                              HubChromeGdi(HubComboBorder(pal, disabled)));
    if (border == nullptr) {
        ::DeleteObject(fill);
        return false;
    }
    HubChromeFrame(dc, rc, radius, fill, border);
    ::DeleteObject(border);
    ::DeleteObject(fill);

    // The selection text: the combo's own item list, current item caption.
    // Length-guarded before the fixed buffer fill (review fix-r1 C11): a
    // hostile or corrupt LBText answer longer than the buffer can never
    // overrun it (the item strings are app-owned today; the guard is the
    // hardening boundary).
    const int chev = ui::ScaleDipsToPixels(18, dpi);
    wchar_t text[256] = {};
    const LRESULT sel = ::SendMessageW(hwnd, CB_GETCURSEL, 0, 0);
    if (sel != CB_ERR) {
        const LRESULT len =
            ::SendMessageW(hwnd, CB_GETLBTEXTLEN, static_cast<WPARAM>(sel), 0);
        if (len > 0 && len < static_cast<LRESULT>(sizeof(text) / sizeof(text[0]))) {
            ::SendMessageW(hwnd, CB_GETLBTEXT, static_cast<WPARAM>(sel),
                           reinterpret_cast<LPARAM>(text));
        }
    }
    if (text[0] != L'\0') {
        RECT trc{rc.left + ui::ScaleDipsToPixels(6, dpi), rc.top,
                 rc.right - chev, rc.bottom};
        HGDIOBJ old_font =
            ::SelectObject(
                dc, reinterpret_cast<HGDIOBJ>(::SendMessageW(hwnd, WM_GETFONT, 0, 0)));
        ::SetBkMode(dc, TRANSPARENT);
        ::SetTextColor(dc, HubChromeGdi(HubComboInk(pal, disabled)));
        ::DrawTextW(dc, text, -1, &trc,
                    DT_SINGLELINE | DT_LEFT | DT_VCENTER | DT_END_ELLIPSIS);
        ::SelectObject(dc, old_font);
    }

    // The chevron: a small ink-down V in the arrow zone.
    if (!disabled) {
        HPEN chev_pen =
            ::CreatePen(PS_SOLID, 1, HubChromeGdi(pal.text_dim));
        if (chev_pen != nullptr) {
            const int cx = rc.right - chev / 2;
            const int cy = (rc.top + rc.bottom) / 2;
            const int w = ui::ScaleDipsToPixels(4, dpi);
            const int h = ui::ScaleDipsToPixels(3, dpi);
            POINT pts[3] = {{cx - w, cy - h}, {cx, cy + h}, {cx + w, cy - h}};
            HGDIOBJ old_pen = ::SelectObject(dc, chev_pen);
            ::Polyline(dc, pts, 3);
            ::SelectObject(dc, old_pen);
            ::DeleteObject(chev_pen);
        }
    }

    if (!disabled && ::GetFocus() == hwnd && !HubChromeFocusHidden(hwnd)) {
        RECT frc = rc;
        ::InflateRect(&frc, -1, -1);
        HGDIOBJ old_pen = ::SelectObject(dc, HubChromeResources().focus_pen());
        HGDIOBJ old_brush = ::SelectObject(dc, ::GetStockObject(NULL_BRUSH));
        if (radius > 0)
            ::RoundRect(dc, frc.left, frc.top, frc.right, frc.bottom,
                        radius * 2, radius * 2);
        else
            ::Rectangle(dc, frc.left, frc.top, frc.right, frc.bottom);
        ::SelectObject(dc, old_brush);
        ::SelectObject(dc, old_pen);
    }
    return true;
}

// The tab-strip body. The pane below the row is OUR card fill (the light
// TABP_PANE band is gone, S4); the per-theme shapes key off tab_indicator.
inline bool PaintHubChromeTabStrip(HWND hwnd, HDC dc) {
    const HubChromePalette pal = AcquireHubChromePalette();
    if (!HubChromeResources().Acquire(pal)) return false;
    RECT rc{};
    ::GetClientRect(hwnd, &rc);
    ::FillRect(dc, &rc, HubChromeResources().card());

    const int count = static_cast<int>(::SendMessageW(hwnd, TCM_GETITEMCOUNT, 0, 0));
    if (count <= 0) return true;
    const int active = static_cast<int>(::SendMessageW(hwnd, TCM_GETCURSEL, 0, 0));

    int row_bottom = 0;
    for (int i = 0; i < count; ++i) {
        RECT trc{};
        if (::SendMessageW(hwnd, TCM_GETITEMRECT, static_cast<WPARAM>(i),
                           reinterpret_cast<LPARAM>(&trc)) != FALSE)
            row_bottom = trc.bottom > row_bottom ? trc.bottom : row_bottom;
    }

    // Per-theme tab chrome.
    if (pal.tab_indicator == 1 && pal.section_hairline && row_bottom > 0) {
        RECT line{rc.left, row_bottom - 1, rc.right, row_bottom};
        ::FillRect(dc, &line, HubChromeResources().card());
        HGDIOBJ old_pen = ::SelectObject(dc, HubChromeResources().hairline_pen());
        ::MoveToEx(dc, rc.left, row_bottom - 1, nullptr);
        ::LineTo(dc, rc.right, row_bottom - 1);
        ::SelectObject(dc, old_pen);
    }
    const int radius = HubChromeRadius(pal.tab_radius, ui::WindowDpi(hwnd));
    for (int i = 0; i < count; ++i) {
        RECT trc{};
        if (::SendMessageW(hwnd, TCM_GETITEMRECT, static_cast<WPARAM>(i),
                           reinterpret_cast<LPARAM>(&trc)) == FALSE)
            continue;
        const bool is_active = i == active;
        if (pal.tab_indicator == 0) {
            // Fluent pill: an accent_subtle rounded capsule on the active tab.
            RECT prc = trc;
            ::InflateRect(&prc, -2, -2);
            if (is_active)
                HubChromeFrame(dc, prc, radius,
                               HubChromeResources().accent_subtle(), nullptr);
        } else if (pal.tab_indicator == 1) {
            // Editorial underline: a 2px accentPrimary bar at the active tab's
            // bottom edge.
            if (is_active) {
                HPEN upen = ::CreatePen(PS_SOLID, 2, HubChromeGdi(pal.accent_primary));
                if (upen != nullptr) {
                    HGDIOBJ old_pen = ::SelectObject(dc, upen);
                    ::MoveToEx(dc, trc.left + 4, trc.bottom - 2, nullptr);
                    ::LineTo(dc, trc.right - 4, trc.bottom - 2);
                    ::SelectObject(dc, old_pen);
                    ::DeleteObject(upen);
                }
            }
        } else {
            // Monolith top cap + vertical separators between tabs.
            if (is_active) {
                HPEN cpen = ::CreatePen(PS_SOLID, 2, HubChromeGdi(pal.accent_primary));
                if (cpen != nullptr) {
                    HGDIOBJ old_pen = ::SelectObject(dc, cpen);
                    ::MoveToEx(dc, trc.left + 2, trc.top + 1, nullptr);
                    ::LineTo(dc, trc.right - 2, trc.top + 1);
                    ::SelectObject(dc, old_pen);
                    ::DeleteObject(cpen);
                }
            } else {
                HGDIOBJ old_pen = ::SelectObject(dc, HubChromeResources().hairline_pen());
                ::MoveToEx(dc, trc.right - 1, trc.top + 3, nullptr);
                ::LineTo(dc, trc.right - 1, trc.bottom - 3);
                ::SelectObject(dc, old_pen);
            }
        }
    }

    // The captions (the strip's own font, per-state ink, centered in the item).
    HGDIOBJ old_font = ::SelectObject(
                dc, reinterpret_cast<HGDIOBJ>(::SendMessageW(hwnd, WM_GETFONT, 0, 0)));
    ::SetBkMode(dc, TRANSPARENT);
    for (int i = 0; i < count; ++i) {
        RECT trc{};
        if (::SendMessageW(hwnd, TCM_GETITEMRECT, static_cast<WPARAM>(i),
                           reinterpret_cast<LPARAM>(&trc)) == FALSE)
            continue;
        wchar_t text[96] = {};
        TCITEMW item{};
        item.mask = TCIF_TEXT;
        item.pszText = text;
        item.cchTextMax = 95;
        if (::SendMessageW(hwnd, TCM_GETITEMW, static_cast<WPARAM>(i),
                           reinterpret_cast<LPARAM>(&item)) == FALSE)
            continue;
        ::SetTextColor(dc, HubChromeGdi(i == active ? pal.text_primary
                                                    : pal.text_dim));
        RECT crc = trc;
        ::InflateRect(&crc, -4, 0);
        ::DrawTextW(dc, text, -1, &crc,
                    DT_SINGLELINE | DT_CENTER | DT_VCENTER | DT_END_ELLIPSIS);
    }
    ::SelectObject(dc, old_font);

    // Focus ring around the active tab when the strip holds the focus.
    if (::GetFocus() == hwnd && active >= 0 && active < count &&
        !HubChromeFocusHidden(hwnd)) {
        RECT trc{};
        if (::SendMessageW(hwnd, TCM_GETITEMRECT, static_cast<WPARAM>(active),
                           reinterpret_cast<LPARAM>(&trc)) != FALSE) {
            RECT frc = trc;
            ::InflateRect(&frc, -1, -1);
            HGDIOBJ old_pen = ::SelectObject(dc, HubChromeResources().focus_pen());
            HGDIOBJ old_brush = ::SelectObject(dc, ::GetStockObject(NULL_BRUSH));
            ::Rectangle(dc, frc.left, frc.top, frc.right, frc.bottom);
            ::SelectObject(dc, old_brush);
            ::SelectObject(dc, old_pen);
        }
    }
    return true;
}

// ---- the subclasses --------------------------------------------------------

// One paint-dispatch helper for every paint message; returns FALSE when the
// body declined (resource failure / hidden control) so the proc can hand the
// message to the native class.
// 261129_0200 fix-r1 (review C1): WM_PAINT is dispatched HERE through the SAME
// paint bodies as WM_PRINTCLIENT/WM_PRINT (BeginPaint/EndPaint around the
// shared body), so a SHOWN window renders exactly the pixels the headless
// WM_PRINT capture proves - before this arm the per-theme chrome existed only
// on the capture path and the live window kept the native classic face.
inline bool HubChromePaintDispatch(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp,
                                   int role, bool danger,
                                   bool heart = false) {
    if (msg == WM_ERASEBKGND) {
        if (HubChromeIsHidden(hwnd)) return false;
        // The combo display child leaves its background untouched (the combo
        // body painted the face underneath it).
        if (role == 2) return true;
        return HubChromeEraseFace(hwnd, reinterpret_cast<HDC>(wp));
    }
    if (HubChromeIsHidden(hwnd)) return false;
    if (msg == WM_PAINT) {
        // Resource pre-check BEFORE BeginPaint: on failure the proc falls
        // through to the native class paint (a declined body must never leave
        // an invalidated region stranded).
        if (role != 2 &&
            !HubChromeResources().Acquire(AcquireHubChromePalette())) {
            return false;
        }
        PAINTSTRUCT ps{};
        HDC dc = ::BeginPaint(hwnd, &ps);
        bool painted = true;
        if (role == 0) painted = PaintHubChromeTabStrip(hwnd, dc);
        else if (role == 1) painted = PaintHubChromePush(hwnd, dc, danger, heart);
        else if (role == 2) painted = true;  // display child: nothing to paint
        else if (role == 3) painted = PaintHubChromeToggle(hwnd, dc, false);
        else if (role == 4) painted = PaintHubChromeToggle(hwnd, dc, true);
        else painted = PaintHubChromeCombo(hwnd, dc);
        ::EndPaint(hwnd, &ps);
        return painted;
    }
    if (msg == WM_PRINTCLIENT) {
        HDC dc = reinterpret_cast<HDC>(wp);
        // 261129_0200 fix-r2 (review R2-2): the role-5 combo body had no arm
        // here, so a combo receiving WM_PRINTCLIENT fell through the ternary
        // to the TOGGLE body and rendered an unchecked checkbox glyph plus
        // caption - falsifying the one-body contract this function's comment
        // asserts and corrupting PrintWindow/external captures. The arm now
        // mirrors the WM_PRINT one exactly (role 2 stays a no-op: the display
        // child owns no pixels).
        return role == 0 ? PaintHubChromeTabStrip(hwnd, dc)
             : role == 1 ? PaintHubChromePush(hwnd, dc, danger, heart)
             : role == 2 ? true  // display child: nothing to paint
             : role == 3 ? PaintHubChromeToggle(hwnd, dc, false)
             : role == 4 ? PaintHubChromeToggle(hwnd, dc, true)
                         : PaintHubChromeCombo(hwnd, dc);
    }
    if (msg == WM_PRINT) {
        const DWORD flags = static_cast<DWORD>(lp);
        HDC dc = reinterpret_cast<HDC>(wp);
        if ((flags & PRF_ERASEBKGND) != 0) {
            if (role != 2) HubChromeEraseFace(hwnd, dc);
        }
        if ((flags & PRF_CLIENT) != 0) {
            if (role == 0) PaintHubChromeTabStrip(hwnd, dc);
            else if (role == 1) PaintHubChromePush(hwnd, dc, danger, heart);
            else if (role == 3) PaintHubChromeToggle(hwnd, dc, false);
            else if (role == 4) PaintHubChromeToggle(hwnd, dc, true);
            else if (role == 5) PaintHubChromeCombo(hwnd, dc);
            // role 2 (display child) deliberately paints nothing
        }
        return true;
    }
    return false;
}

inline LRESULT CALLBACK HubTabStripSubclass(HWND hwnd, UINT msg, WPARAM wp,
                                            LPARAM lp, UINT_PTR /*subclass_id*/,
                                            DWORD_PTR /*ref*/) {
    if (emebalachat::ui::chrome::ShouldUseSystemHighContrastColors())
        return ::DefSubclassProc(hwnd, msg, wp, lp);
    if (msg == WM_ERASEBKGND || msg == WM_PAINT || msg == WM_PRINTCLIENT ||
        msg == WM_PRINT) {
        if (HubChromePaintDispatch(hwnd, msg, wp, lp, 0, false)) {
            return msg == WM_ERASEBKGND ? TRUE : 0;
        }
        return ::DefSubclassProc(hwnd, msg, wp, lp);
    }
    if (msg == WM_NCDESTROY) {
        HubChromeDropState(hwnd);
        return ::DefSubclassProc(hwnd, msg, wp, lp);
    }
    return ::DefSubclassProc(hwnd, msg, wp, lp);
}

inline LRESULT CALLBACK ChromePushButtonSubclass(HWND hwnd, UINT msg, WPARAM wp,
                                                 LPARAM lp,
                                                 UINT_PTR /*subclass_id*/,
                                                 DWORD_PTR ref) {
    if (emebalachat::ui::chrome::ShouldUseSystemHighContrastColors())
        return ::DefSubclassProc(hwnd, msg, wp, lp);
    // 261205_0002: the dwRefData is a 2-bit role (see InstallHubChromeControl):
    // bit 1 = the danger variant, bit 2 = the heart/support variant.
    const bool danger = (ref & 1) != 0;
    const bool heart = (ref & 2) != 0;
    if (msg == WM_ERASEBKGND || msg == WM_PAINT || msg == WM_PRINTCLIENT ||
        msg == WM_PRINT) {
        if (HubChromePaintDispatch(hwnd, msg, wp, lp, 1, danger, heart)) {
            return msg == WM_ERASEBKGND ? TRUE : 0;
        }
        return ::DefSubclassProc(hwnd, msg, wp, lp);
    }
    if (msg == WM_MOUSEMOVE) {
        if (!HubChromeFlag(hwnd, kHubChromeHover)) {
            HubChromeSetFlag(hwnd, kHubChromeHover, true);
            TRACKMOUSEEVENT tme{};
            tme.cbSize = sizeof(tme);
            tme.dwFlags = TME_LEAVE;
            tme.hwndTrack = hwnd;
            ::TrackMouseEvent(&tme);
            ::InvalidateRect(hwnd, nullptr, FALSE);
        }
        return ::DefSubclassProc(hwnd, msg, wp, lp);
    }
    if (msg == WM_MOUSELEAVE) {
        HubChromeSetFlag(hwnd, kHubChromeHover, false);
        ::InvalidateRect(hwnd, nullptr, FALSE);
        return ::DefSubclassProc(hwnd, msg, wp, lp);
    }
    if (msg == WM_LBUTTONDOWN) {
        HubChromeSetFlag(hwnd, kHubChromeMouseDown, true);
        return ::DefSubclassProc(hwnd, msg, wp, lp);
    }
    if (msg == WM_LBUTTONUP) {
        HubChromeSetFlag(hwnd, kHubChromeMouseDown, false);
        return ::DefSubclassProc(hwnd, msg, wp, lp);
    }
    if (msg == WM_NCDESTROY) {
        HubChromeDropState(hwnd);
        return ::DefSubclassProc(hwnd, msg, wp, lp);
    }
    return ::DefSubclassProc(hwnd, msg, wp, lp);
}

inline LRESULT CALLBACK ChromeToggleSubclass(HWND hwnd, UINT msg, WPARAM wp,
                                             LPARAM lp,
                                             UINT_PTR /*subclass_id*/,
                                             DWORD_PTR ref) {
    if (emebalachat::ui::chrome::ShouldUseSystemHighContrastColors())
        return ::DefSubclassProc(hwnd, msg, wp, lp);
    const bool radio = ref != 0;
    if (msg == WM_ERASEBKGND || msg == WM_PAINT || msg == WM_PRINTCLIENT ||
        msg == WM_PRINT) {
        if (HubChromePaintDispatch(hwnd, msg, wp, lp, radio ? 4 : 3, false)) {
            return msg == WM_ERASEBKGND ? TRUE : 0;
        }
        return ::DefSubclassProc(hwnd, msg, wp, lp);
    }
    if (msg == WM_NCDESTROY) {
        HubChromeDropState(hwnd);
        return ::DefSubclassProc(hwnd, msg, wp, lp);
    }
    return ::DefSubclassProc(hwnd, msg, wp, lp);
}

// ref roles: 0 = the combo itself (closed face), 2 = its display child (the
// native text carrier - erased transparent, painted never, so our face and
// caption are the only pixels).
inline LRESULT CALLBACK ChromeComboSubclass(HWND hwnd, UINT msg, WPARAM wp,
                                            LPARAM lp,
                                            UINT_PTR /*subclass_id*/,
                                            DWORD_PTR ref) {
    if (emebalachat::ui::chrome::ShouldUseSystemHighContrastColors())
        return ::DefSubclassProc(hwnd, msg, wp, lp);
    const int role = ref == 2 ? 2 : 5;
    if (msg == WM_ERASEBKGND || msg == WM_PAINT || msg == WM_PRINTCLIENT ||
        msg == WM_PRINT) {
        if (HubChromePaintDispatch(hwnd, msg, wp, lp, role, false)) {
            return msg == WM_ERASEBKGND ? TRUE : 0;
        }
        return ::DefSubclassProc(hwnd, msg, wp, lp);
    }
    if (msg == WM_NCDESTROY) {
        HubChromeDropState(hwnd);
        return ::DefSubclassProc(hwnd, msg, wp, lp);
    }
    return ::DefSubclassProc(hwnd, msg, wp, lp);
}

// ---- install / remove (the cpp walks the hub tables through these) ---------

// Shrinks the strip's tab row to the measured caption height (TCM_SETITEMSIZE;
// width 0 keeps the control's own sizing). Runs once per strip at install.
inline void HubChromeSizeTabStrip(HWND tab) {
    HDC mdc = ::CreateCompatibleDC(nullptr);
    if (mdc == nullptr) return;
    HGDIOBJ old_font =
        ::SelectObject(
            mdc, reinterpret_cast<HGDIOBJ>(::SendMessageW(tab, WM_GETFONT, 0, 0)));
    int max_cy = 0;
    const int count =
        static_cast<int>(::SendMessageW(tab, TCM_GETITEMCOUNT, 0, 0));
    for (int i = 0; i < count; ++i) {
        wchar_t text[96] = {};
        TCITEMW item{};
        item.mask = TCIF_TEXT;
        item.pszText = text;
        item.cchTextMax = 95;
        if (::SendMessageW(tab, TCM_GETITEMW, static_cast<WPARAM>(i),
                           reinterpret_cast<LPARAM>(&item)) == FALSE)
            continue;
        SIZE sz{};
        if (::GetTextExtentPoint32W(mdc, text, static_cast<int>(std::char_traits<wchar_t>::length(text)), &sz) != FALSE)
            max_cy = sz.cy > max_cy ? sz.cy : max_cy;
    }
    ::SelectObject(mdc, old_font);
    ::DeleteDC(mdc);
    if (max_cy > 0) {
        ::SendMessageW(tab, TCM_SETITEMSIZE, 0,
                       static_cast<LPARAM>(MAKELPARAM(0, HubTabRowHeight(max_cy))));
    }
}

// Install the chrome paint on ONE control. `danger_push_id` marks the danger
// variant push button (kIdResetDefaults); `heart_push_id` marks the
// 261205_0002 heart/support variant (kIdSupportEmebala: the footer button
// left of [확인]/IDOK). The two ride the subclass dwRefData as a 2-bit role:
// 1 = danger, 2 = heart (the ChromePushButtonSubclass decodes them).
// Returns true when a subclass was installed (the parity gate counts these).
inline bool InstallHubChromeControl(HWND ctl, WORD danger_push_id,
                                    WORD heart_push_id = 0) {
    if (ctl == nullptr) return false;
    wchar_t cls[32] = {};
    if (::GetClassNameW(ctl, cls, 31) <= 0) return false;
    const LONG style = ::GetWindowLongW(ctl, GWL_STYLE);
    const WORD id = static_cast<WORD>(::GetDlgCtrlID(ctl));
    if (::lstrcmpiW(cls, WC_TABCONTROLW) == 0) {
        HubChromeSizeTabStrip(ctl);
        return ::SetWindowSubclass(ctl, HubTabStripSubclass, 0, 0) == TRUE;
    }
    if (::lstrcmpiW(cls, L"Button") == 0) {
        const LONG type = style & 0x0F;
        if (type == BS_PUSHBUTTON || type == BS_DEFPUSHBUTTON) {
            const DWORD_PTR ref =
                (id == danger_push_id) ? 1
                : (heart_push_id != 0 && id == heart_push_id) ? 2
                                                              : 0;
            return ::SetWindowSubclass(ctl, ChromePushButtonSubclass, 0, ref) ==
                   TRUE;
        }
        if (type == BS_AUTOCHECKBOX)
            return ::SetWindowSubclass(ctl, ChromeToggleSubclass, 0, 0) == TRUE;
        if (type == BS_AUTORADIOBUTTON)
            return ::SetWindowSubclass(ctl, ChromeToggleSubclass, 0, 1) == TRUE;
        return false;
    }
    if (::lstrcmpiW(cls, L"ComboBox") == 0 && (style & 0x0F) == CBS_DROPDOWNLIST) {
        if (::SetWindowSubclass(ctl, ChromeComboSubclass, 0, 0) != TRUE)
            return false;
        // The display child (its native text paint would double-paint over
        // our face): erase-transparent + paint-nothing, same proc, role 2.
        if (HWND child = ::GetWindow(ctl, GW_CHILD)) {
            ::SetWindowSubclass(child, ChromeComboSubclass, 0, 2);
        }
        return true;
    }
    return false;
}

// Mirror of InstallHubChromeControl. RemoveWindowSubclass matches on
// (proc, uIdSubclass) and every install above used uIdSubclass 0 - the
// danger/radio/child distinction lives in dwRefData and must NOT leak into
// the removal id (passing the ref value as the id silently failed for the
// danger push, all radios and the combo display child: review fix-r1 C4).
// 261129_0200 fix-r2 (review R2-10): the removals take no danger id at all.
// The round-1 patch kept the parameter and (void)-discarded it in the push
// branch, which left the mirror's signature advertising a distinction it no
// longer makes; dropping it makes the "id 0 for every shape" rule the only
// thing the signature can express (the install keeps its id because that is
// what picks the ref).
inline bool RemoveHubChromeControl(HWND ctl) {
    if (ctl == nullptr) return false;
    wchar_t cls[32] = {};
    if (::GetClassNameW(ctl, cls, 31) <= 0) return false;
    const LONG style = ::GetWindowLongW(ctl, GWL_STYLE);
    if (::lstrcmpiW(cls, WC_TABCONTROLW) == 0) {
        return ::RemoveWindowSubclass(ctl, HubTabStripSubclass, 0) == TRUE;
    }
    if (::lstrcmpiW(cls, L"Button") == 0) {
        const LONG type = style & 0x0F;
        if (type == BS_PUSHBUTTON || type == BS_DEFPUSHBUTTON) {
            return ::RemoveWindowSubclass(ctl, ChromePushButtonSubclass, 0) ==
                   TRUE;
        }
        if (type == BS_AUTOCHECKBOX)
            return ::RemoveWindowSubclass(ctl, ChromeToggleSubclass, 0) == TRUE;
        if (type == BS_AUTORADIOBUTTON)
            return ::RemoveWindowSubclass(ctl, ChromeToggleSubclass, 0) == TRUE;
        return false;
    }
    if (::lstrcmpiW(cls, L"ComboBox") == 0 && (style & 0x0F) == CBS_DROPDOWNLIST) {
        if (HWND child = ::GetWindow(ctl, GW_CHILD)) {
            ::RemoveWindowSubclass(child, ChromeComboSubclass, 0);
        }
        return ::RemoveWindowSubclass(ctl, ChromeComboSubclass, 0) == TRUE;
    }
    return false;
}

} // namespace hubchrome
} // namespace ui
} // namespace emebalachat
