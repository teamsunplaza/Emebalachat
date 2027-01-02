#pragma once

// ---------------------------------------------------------------------------
// 261129_0200 (Proposal B unit 3, architect-report §3.3): the settings-hub
// chrome subclass stack. The hub's tab strip, push buttons, check/radio
// toggles and closed combo boxes take pixel ownership through SetWindowSubclass
// (WM_PAINT + WM_PRINTCLIENT + WM_ERASEBKGND, zero template/draw-style changes):
//   * HubTabStripSubclass    - the tab strip, per-theme shapes (Fluent pill /
//                              Editorial underline + hairline / Monolith top
//                              cap + separators), drawn as the deliberate
//                              surface_card navigation plate (S4: the light
//                              TABP_PANE band is gone; 261229 One Surface).
//   * ChromePushButtonSubclass - push face (elevated/hover/pressed/disabled),
//                              the BS_DEFPUSHBUTTON (= [확인]/IDOK) variant in
//                              accent_primary + accent_ink, the danger variant
//                              (kIdResetDefaults) in danger_* , a 2px
//                              focus_ring ring (WM_QUERYUISTATE aware; 261229:
//                              painted for keyboard focus only, never for a
//                              plain mouse click). Plain pressed feedback is a
//                              subtle accent tint over the face (261229).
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
//     theme key or DPI moves, Reset() on WM_NCDESTROY / WM_DPICHANGED / theme
//     change. Paint-time creation is forbidden - the T2 leak gate counts
//     GetGuiResources across 20 cycles. Geometry prefers the shared D2D DC
//     target; the cached-GDI path stays available when DC binding fails.
//   * One root-owned AnimationScheduler drives hover/press/focus/check tweens,
//     the 180 ms active-tab slide, the 1.2 s hotkey-capture pulse and the 220 ms
//     sampling-refusal glow. Reduced motion snaps and arms no timer.
//   * WM_PAINT / WM_PRINTCLIENT / WM_PRINT share ONE paint body per control,
//     so a headless WM_PRINT capture carries the exact pixels a shown window
//     renders (capture parity, the 261129_0200 unit-2 precedent).
//   * Input stays native: BN_CLICKED / BM_GETSTATE / keyboard activation /
//     IsDialogMessage routing are never intercepted - the subclasses only
//     track visual hover/press/focus state around the native input path.
//   * 261229 (CEO design feedback): every content fill in this header is an
//     opaque theme color (alpha 1.0 - the D2D DC target is ALPHA_MODE_IGNORE
//     and every cached GDI brush is a solid COLORREF), so text never sits on
//     a translucent layer over the desktop or a Mica backdrop. Hover keeps its
//     gentle dim; press/click feedback is a subtle 14% accent tint over the
//     surface instead of a strong accent block; the focus ring is keyboard-
//     only (pointer focus is tracked per control).
//   * 261229 (One Surface design): the page face is surface_canvas. The erase
//     face, the unchecked toggle box and the verdict/callout ink answers all
//     read that one token, so a control can never paint a label-sized strip of
//     a second tone over the page (the CEO's "밑줄" defect). surface_card stays
//     ONLY on the deliberate tab-strip plate (and the card-frame hairline
//     blend); surface_elevated only on field faces (combo/push).
// ---------------------------------------------------------------------------

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>
#include <unordered_map>

#include <windows.h>
#include <windowsx.h>
#include <commctrl.h>

#include "../bidi_utils.hpp"        // 261227 5A: IsRtlLocale (UI-direction seam)
#include "anim_scheduler.hpp"
#include "d2d_context.hpp"
#include "dpi.hpp"                 // WindowDpi, ScaleDipsToPixels
#include "motion.hpp"
#include "settings_hub_window.hpp" // the hub control ids (kIdTab, kHubPageControlIds)
#include "theme.hpp"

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

// 261227 5A (audit §2.3 P2-12): the UI-direction seam every mirrored surface
// already drives (bidi_utils IsRtlLocale over I18n::GetCurrentLocale, the same
// predicate about_window.cpp and explain_popover_window.cpp use). True for the
// 7 RTL UI locales ar/fa/ur/he/ug/ps/sd. Every painter below gates its
// mirrored geometry on this predicate, so LTR output stays byte-identical.
inline bool HubChromeUiRtl() {
    return emebalachat::IsRtlLocale(emebalachat::I18n::GetCurrentLocale());
}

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
    // 261229 One Surface: the base stays surface_card because the only
    // hairline in this header lives on the tab-strip plate.
    UINT32 border_subtle_blended = 0;
    float card_radius = 0.0f;
    float control_radius = 0.0f;
    float tab_radius = 0.0f;
    int tab_indicator = 0;  // 0 pill / 1 underline / 2 top cap + separators
    bool section_hairline = false;
    char theme_key[12] = {}; // "fluent" / "editorial" / "monolith"
    // 261229 One Surface (k31pro-max §3.5.5): the page face token, appended so
    // the existing field layout stays unchanged. The erase face, the unchecked
    // toggle box and the verdict/callout ink answers read this ONE token.
    UINT32 surface_canvas = 0;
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
    return p.border_strong; // >= 3:1 on the page canvas (T0 pinned)
}
// 261229 One Surface: the unchecked box is the page face (surface_canvas) so
// it stays seamless on the one surface; the border_strong outline is the glyph.
constexpr UINT32 HubToggleBoxFill(const HubChromePalette& p, bool checked) {
    return checked ? p.accent_primary : p.surface_canvas;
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

// 261229 (CEO design feedback): press/click feedback is a SUBTLE accent tint
// over the resting surface (accent_primary at 14% over the surface token)
// instead of a strong accent fill. Every value derives from the active
// theme's tokens in all 3 themes.
inline constexpr float kHubPressTintAlpha = 0.14f;
constexpr UINT32 HubChromePressTint(const HubChromePalette& p,
                                    UINT32 surface) {
    return BlendOver(p.accent_primary, kHubPressTintAlpha, surface);
}

// 261227 3A: semantic banner pairs. 261229 One Surface: the banner fills are
// composited over the PAGE FACE (surface_canvas), not the old card fill - this
// stays the single banner-fill authority. Verdict/callout rows are ink-only;
// HubBannerFill(kDanger) is the base the Advanced danger zone blends at 55%.
enum class HubBannerKind : int {
    kNone = 0,
    kDanger,
    kWarning,
    kReady,
};

inline UINT32 HubBannerFill(const HubChromePalette& p, HubBannerKind kind) {
    const ThemeTokens& t = GetActiveTheme();
    switch (kind) {
        case HubBannerKind::kDanger: return p.danger_fill;
        case HubBannerKind::kWarning: return t.warning_fill;
        case HubBannerKind::kReady:
            return BlendOver(t.state_ready, 0.18f, p.surface_canvas);
        case HubBannerKind::kNone:
        default: return p.surface_canvas;
    }
}

// 261229 One Surface (k31pro-max §3.4): verdict captions are colored INK on the
// page surface - state_ready for success, warning_ink / danger_ink otherwise -
// so the ready verdict keeps a green ink instead of the old green-tint strip.
inline UINT32 HubBannerInk(const HubChromePalette& p, HubBannerKind kind) {
    const ThemeTokens& t = GetActiveTheme();
    switch (kind) {
        case HubBannerKind::kDanger: return p.danger_ink;
        case HubBannerKind::kWarning: return t.warning_ink;
        case HubBannerKind::kReady: return t.state_ready;
        case HubBannerKind::kNone:
        default: return p.text_secondary;
    }
}

inline UINT32 HubBannerStroke(const HubChromePalette& p, HubBannerKind kind) {
    const ThemeTokens& t = GetActiveTheme();
    switch (kind) {
        case HubBannerKind::kDanger: return p.danger_stroke;
        case HubBannerKind::kWarning: return t.warning_stroke;
        case HubBannerKind::kReady: return t.state_ready;
        case HubBannerKind::kNone:
        default: return p.border_subtle_blended;
    }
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
        // 261226_0001 T1-IA review remediation: the four ids the blueprint
        // §6.3 defect list named as missing. All four are plain push buttons
        // (the support button is footer chrome outside the page table).
        case sh::kIdTypingTargetChange:
        case sh::kIdDragTargetChange:
        case sh::kIdSystemPromptEditor:
        case sh::kIdSupportEmebala:
        case sh::kIdUserLangAdd:
        case sh::kIdUserLangManage:
        case sh::kIdOpenConfigFolder:
        case sh::kIdCheckUpdates:
        case sh::kIdResetDefaults:
        case sh::kIdAccountSignIn:
        case sh::kIdAccountSignOut:
        case sh::kIdTelemetryPreview:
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
        // 6-seat remediation (W2.5 deferred item, per t25-hub-explain-report):
        // the two Explain checkboxes join the check-toggle chrome group so
        // they paint like every other hub checkbox instead of kHubChromeNone.
        case sh::kIdExplainOnDrag:
        case sh::kIdExplainAllowOpenAiFallback:
            return kHubChromeCheckToggle;
        case sh::kIdThemeFluent:
        case sh::kIdThemeEditorial:
        case sh::kIdThemeMonolith:
        case sh::kIdPresetAccurate:
        case sh::kIdPresetNatural:
        case sh::kIdPresetBalanced:
        case sh::kIdPresetCustom:
        case sh::kIdTelemetryShare:
        case sh::kIdTelemetryDontShare:
            return kHubChromeRadioToggle;
        case sh::kIdWarmupCombo:
        case sh::kIdActiveEngineCombo:
            return kHubChromeClosedCombo;
        default:
            return kHubChromeNone;
    }
}

// ---- the GDI resource holder (function-static, explicit Reset lifetime, the
// HubDarkBrushes pattern: HubDialogState is copy-assigned at open time, so no
// raw handle may live in it). Acquire() recreates the set ONLY when the theme
// key or DPI moves, so a 20-cycle theme loop holds a CONSTANT object count. ----

class HubChromeResourceSet {
public:
    HubChromeResourceSet() = default;
    HubChromeResourceSet(const HubChromeResourceSet&) = delete;
    HubChromeResourceSet& operator=(const HubChromeResourceSet&) = delete;
    ~HubChromeResourceSet() { Reset(); }

    bool Acquire(const HubChromePalette& p, UINT dpi = 96) {
        if (dpi == 0) dpi = 96;
        const std::string key = std::to_string(dpi) + ":" + p.theme_key;
        if (key == key_ && ready_) {
            if (d2d_target_ == nullptr && !d2d_attempted_) {
                d2d_attempted_ = true;
                CreateD2DTarget();
            }
            return true;
        }
        Reset();
        const ThemeTokens& t = GetActiveTheme();
        card_ = ::CreateSolidBrush(HubChromeGdi(p.surface_card));      // tab-strip plate
        canvas_ = ::CreateSolidBrush(HubChromeGdi(p.surface_canvas));  // page face
        elevated_ = ::CreateSolidBrush(HubChromeGdi(p.surface_elevated));
        hover_ = ::CreateSolidBrush(HubChromeGdi(p.surface_hover));
        pressed_ = ::CreateSolidBrush(HubChromeGdi(p.surface_pressed));
        accent_ = ::CreateSolidBrush(HubChromeGdi(p.accent_primary));
        accent_subtle_ = ::CreateSolidBrush(HubChromeGdi(p.accent_subtle));
        danger_fill_ = ::CreateSolidBrush(HubChromeGdi(p.danger_fill));
        danger_hover_ = ::CreateSolidBrush(HubChromeGdi(p.danger_hover));
        warning_fill_ = ::CreateSolidBrush(HubChromeGdi(t.warning_fill));
        ready_fill_ = ::CreateSolidBrush(HubChromeGdi(
            HubBannerFill(p, HubBannerKind::kReady)));
        // 261229 R3-F02: GDI-fallback parity for the softened press feedback —
        // the same 14% accent tint the D2D path paints (the cached dark
        // pressed() block must only appear where the design still wants it).
        press_tint_ = ::CreateSolidBrush(HubChromeGdi(
            HubChromePressTint(p, p.surface_elevated)));
        danger_stroke_brush_ =
            ::CreateSolidBrush(HubChromeGdi(p.danger_stroke));
        accent_ink_brush_ = ::CreateSolidBrush(HubChromeGdi(p.accent_ink));
        border_pen_ = ::CreatePen(PS_SOLID, ui::ScaleDipsToPixels(1, dpi),
                                  HubChromeGdi(p.border_strong));
        focus_pen_ = ::CreatePen(PS_SOLID, ui::ScaleDipsToPixels(2, dpi),
                                 HubChromeGdi(p.focus_ring));
        danger_pen_ = ::CreatePen(PS_SOLID, ui::ScaleDipsToPixels(1, dpi),
                                  HubChromeGdi(p.danger_stroke));
        hairline_pen_ = ::CreatePen(PS_SOLID, ui::ScaleDipsToPixels(1, dpi),
                                    HubChromeGdi(p.border_subtle_blended));
        accent_pen_ = ::CreatePen(PS_SOLID, ui::ScaleDipsToPixels(2, dpi),
                                  HubChromeGdi(p.accent_primary));
        text_dim_pen_ = ::CreatePen(PS_SOLID, ui::ScaleDipsToPixels(1, dpi),
                                    HubChromeGdi(p.text_dim));
        toggle_mark_pen_ = ::CreatePen(
            PS_SOLID, ui::ScaleDipsToPixels(2, dpi), HubChromeGdi(p.accent_ink));
        warning_pen_ = ::CreatePen(PS_SOLID, ui::ScaleDipsToPixels(1, dpi),
                                   HubChromeGdi(t.warning_stroke));
        ready_pen_ = ::CreatePen(PS_SOLID, ui::ScaleDipsToPixels(1, dpi),
                                 HubChromeGdi(t.state_ready));
        // 261229 One Surface: the capture pulse ring sits around an EDIT on the
        // page face, so its low/mid accent blends rebase onto surface_canvas.
        pulse_pen_low_ = ::CreatePen(
            PS_SOLID, ui::ScaleDipsToPixels(2, dpi),
            HubChromeGdi(BlendOver(p.accent_primary, 0.25f, p.surface_canvas)));
        pulse_pen_mid_ = ::CreatePen(
            PS_SOLID, ui::ScaleDipsToPixels(2, dpi),
            HubChromeGdi(BlendOver(p.accent_primary, 0.55f, p.surface_canvas)));
        pulse_pen_high_ = ::CreatePen(
            PS_SOLID, ui::ScaleDipsToPixels(2, dpi), HubChromeGdi(p.accent_primary));
        key_ = key;
        dpi_ = dpi;
        ready_ = ok();
        if (ready_) CreateD2DTarget();
        return ready_;
    }

    void Reset() {
        d2d_brush_.Reset();
        round_stroke_.Reset();
        d2d_target_.Reset();
        HBRUSH* brushes[] = {
            &card_, &canvas_, &elevated_, &hover_, &pressed_, &accent_,
            &accent_subtle_, &danger_fill_, &danger_hover_, &warning_fill_,
            &ready_fill_, &press_tint_, &danger_stroke_brush_,
            &accent_ink_brush_};
        for (HBRUSH* brush : brushes) {
            if (*brush != nullptr) ::DeleteObject(*brush);
            *brush = nullptr;
        }
        HPEN* pens[] = {
            &border_pen_, &focus_pen_, &danger_pen_, &hairline_pen_, &accent_pen_,
            &text_dim_pen_, &toggle_mark_pen_, &warning_pen_, &ready_pen_,
            &pulse_pen_low_, &pulse_pen_mid_, &pulse_pen_high_};
        for (HPEN* pen : pens) {
            if (*pen != nullptr) ::DeleteObject(*pen);
            *pen = nullptr;
        }
        key_.clear();
        dpi_ = 0;
        ready_ = false;
        d2d_attempted_ = false;
        // 270101 W1R-FLICKER: the frame buffer is rebuilt on the next paint
        // (a theme/DPI change can change the control's pixel size).
        if (old_bitmap_ != nullptr && mem_dc_ != nullptr) {
            ::SelectObject(mem_dc_, old_bitmap_);
            old_bitmap_ = nullptr;
        }
        if (dib_ != nullptr) {
            ::DeleteObject(dib_);
            dib_ = nullptr;
        }
        if (mem_dc_ != nullptr) {
            ::DeleteDC(mem_dc_);
            mem_dc_ = nullptr;
        }
        buf_w_ = 0;
        buf_h_ = 0;
    }

    void DropD2DTarget() noexcept {
        d2d_brush_.Reset();
        round_stroke_.Reset();
        d2d_target_.Reset();
        d2d_attempted_ = false;
    }

    bool ok() const {
        return card_ != nullptr && canvas_ != nullptr &&
               elevated_ != nullptr && hover_ != nullptr &&
               pressed_ != nullptr && accent_ != nullptr &&
               accent_subtle_ != nullptr && danger_fill_ != nullptr &&
               danger_hover_ != nullptr && warning_fill_ != nullptr &&
               ready_fill_ != nullptr && press_tint_ != nullptr &&
               danger_stroke_brush_ != nullptr &&
               accent_ink_brush_ != nullptr && border_pen_ != nullptr && focus_pen_ != nullptr &&
               danger_pen_ != nullptr && hairline_pen_ != nullptr &&
               accent_pen_ != nullptr && text_dim_pen_ != nullptr &&
               toggle_mark_pen_ != nullptr && warning_pen_ != nullptr &&
               ready_pen_ != nullptr && pulse_pen_low_ != nullptr &&
               pulse_pen_mid_ != nullptr && pulse_pen_high_ != nullptr;
    }

    HBRUSH card() const { return card_; }
    HBRUSH canvas() const { return canvas_; }
    HBRUSH elevated() const { return elevated_; }
    HBRUSH hover() const { return hover_; }
    HBRUSH pressed() const { return pressed_; }
    HBRUSH accent() const { return accent_; }
    HBRUSH accent_subtle() const { return accent_subtle_; }
    HBRUSH danger_fill() const { return danger_fill_; }
    HBRUSH danger_hover() const { return danger_hover_; }
    HBRUSH warning_fill() const { return warning_fill_; }
    HBRUSH ready_fill() const { return ready_fill_; }
    HBRUSH press_tint() const { return press_tint_; }
    HBRUSH danger_stroke_brush() const { return danger_stroke_brush_; }
    HBRUSH accent_ink_brush() const { return accent_ink_brush_; }
    HPEN border_pen() const { return border_pen_; }
    HPEN focus_pen() const { return focus_pen_; }
    HPEN danger_pen() const { return danger_pen_; }
    HPEN hairline_pen() const { return hairline_pen_; }
    HPEN accent_pen() const { return accent_pen_; }
    HPEN text_dim_pen() const { return text_dim_pen_; }
    HPEN toggle_mark_pen() const { return toggle_mark_pen_; }
    HPEN warning_pen() const { return warning_pen_; }
    HPEN ready_pen() const { return ready_pen_; }
    HPEN pulse_pen_low() const { return pulse_pen_low_; }
    HPEN pulse_pen_mid() const { return pulse_pen_mid_; }
    HPEN pulse_pen_high() const { return pulse_pen_high_; }

    bool BeginD2D(HDC dc, const RECT& rc) noexcept {
        if (dc == nullptr || d2d_target_ == nullptr) return false;
        const RECT bind_rc = rc.right > rc.left && rc.bottom > rc.top
                                 ? rc : RECT{0, 0, 1, 1};
        if (FAILED(d2d_target_->BindDC(dc, &bind_rc))) return false;
        d2d_target_->BeginDraw();
        d2d_active_ = true;
        return true;
    }

    HRESULT EndD2D() noexcept {
        if (!d2d_active_) return S_FALSE;
        d2d_active_ = false;
        const HRESULT hr = d2d_target_->EndDraw();
        if (FAILED(hr)) DropD2DTarget();
        return hr;
    }

    bool D2DActive() const noexcept { return d2d_active_; }
    ID2D1RenderTarget* D2DTarget() const noexcept { return d2d_target_.Get(); }
    ID2D1SolidColorBrush* D2DBrush(UINT32 rgb, float alpha = 1.0f) noexcept {
        if (d2d_target_ == nullptr) return nullptr;
        if (d2d_brush_ == nullptr &&
            FAILED(d2d_target_->CreateSolidColorBrush(D2D1::ColorF(0, 0, 0, 1),
                                                      &d2d_brush_))) {
            return nullptr;
        }
        if (d2d_brush_ == nullptr) return nullptr;
        d2d_brush_->SetColor(ColorFromHex(rgb, alpha));
        return d2d_brush_.Get();
    }
    ID2D1StrokeStyle* RoundStroke() noexcept { return round_stroke_.Get(); }

    // 270101 W1R-FLICKER: the offscreen frame buffer. Mirrors the secondary-
    // dialog kit's BeginBuffer/EndBuffer (dialog_chrome_kit.hpp): one 32-bit
    // top-down DIB, grown on demand and reused. Every chrome body paints into
    // it and the caller blits ONE frame to the screen DC, so the four live-DC
    // passes (GDI fill -> D2D shapes -> GDI captions -> focus ring) can never
    // be seen half-drawn - the erase/fill/text wipe that made the tab strip
    // flash while the pointer crossed it.
    HDC BeginBuffer(int width, int height) {
        if (width <= 0 || height <= 0) return nullptr;
        if (mem_dc_ == nullptr) mem_dc_ = ::CreateCompatibleDC(nullptr);
        if (mem_dc_ == nullptr) return nullptr;
        // An unbalanced painter must never delete a still-selected DIB.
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
            bi.bmiHeader.biHeight = -height; // top-down: DC y == client y
            bi.bmiHeader.biPlanes = 1;
            bi.bmiHeader.biBitCount = 32;
            bi.bmiHeader.biCompression = BI_RGB;
            dib_ = ::CreateDIBSection(mem_dc_, &bi, DIB_RGB_COLORS, nullptr,
                                      nullptr, 0);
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
    void CreateD2DTarget() noexcept {
        d2d_attempted_ = true;
        ID2D1Factory* factory = GraphicsContext::Get().D2D();
        if (factory == nullptr) {
            d2d_attempted_ = false;
            return;
        }
        const D2D1_RENDER_TARGET_PROPERTIES props = D2D1::RenderTargetProperties(
            D2D1_RENDER_TARGET_TYPE_DEFAULT,
            D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_IGNORE),
            96.0f, 96.0f,
            D2D1_RENDER_TARGET_USAGE_NONE, D2D1_FEATURE_LEVEL_DEFAULT);
        if (FAILED(factory->CreateDCRenderTarget(&props, &d2d_target_)) ||
            d2d_target_ == nullptr) {
            d2d_target_.Reset();
            return;
        }
        d2d_target_->SetDpi(96.0f, 96.0f);
        d2d_target_->CreateSolidColorBrush(D2D1::ColorF(0, 0, 0, 1), &d2d_brush_);
        D2D1_STROKE_STYLE_PROPERTIES style{};
        style.startCap = D2D1_CAP_STYLE_ROUND;
        style.endCap = D2D1_CAP_STYLE_ROUND;
        style.dashCap = D2D1_CAP_STYLE_ROUND;
        style.lineJoin = D2D1_LINE_JOIN_ROUND;
        style.miterLimit = 10.0f;
        style.dashStyle = D2D1_DASH_STYLE_SOLID;
        style.dashOffset = 0.0f;
        factory->CreateStrokeStyle(style, nullptr, 0, &round_stroke_);
    }

    HBRUSH card_ = nullptr;
    HBRUSH canvas_ = nullptr;  // 261229: the page face (surface_canvas)
    HBRUSH elevated_ = nullptr;
    HBRUSH hover_ = nullptr;
    HBRUSH pressed_ = nullptr;
    HBRUSH accent_ = nullptr;
    HBRUSH accent_subtle_ = nullptr;
    HBRUSH danger_fill_ = nullptr;
    HBRUSH danger_hover_ = nullptr;
    HBRUSH warning_fill_ = nullptr;
    HBRUSH ready_fill_ = nullptr;
    HBRUSH press_tint_ = nullptr;  // 261229 R3-F02: GDI-fallback press parity
    HBRUSH danger_stroke_brush_ = nullptr;
    HBRUSH accent_ink_brush_ = nullptr;
    HPEN border_pen_ = nullptr;
    HPEN focus_pen_ = nullptr;
    HPEN danger_pen_ = nullptr;
    HPEN hairline_pen_ = nullptr;
    HPEN accent_pen_ = nullptr;
    HPEN text_dim_pen_ = nullptr;
    HPEN toggle_mark_pen_ = nullptr;
    HPEN warning_pen_ = nullptr;
    HPEN ready_pen_ = nullptr;
    HPEN pulse_pen_low_ = nullptr;
    HPEN pulse_pen_mid_ = nullptr;
    HPEN pulse_pen_high_ = nullptr;
    Microsoft::WRL::ComPtr<ID2D1DCRenderTarget> d2d_target_;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> d2d_brush_;
    Microsoft::WRL::ComPtr<ID2D1StrokeStyle> round_stroke_;
    std::string key_;
    UINT dpi_ = 0;
    bool ready_ = false;
    bool d2d_active_ = false;
    bool d2d_attempted_ = false;
    // 270101 W1R-FLICKER: the offscreen frame (BeginBuffer/EndBuffer above).
    HDC mem_dc_ = nullptr;
    HBITMAP dib_ = nullptr;
    HGDIOBJ old_bitmap_ = nullptr;
    int buf_w_ = 0;
    int buf_h_ = 0;
};

inline HubChromeResourceSet& HubChromeResources() {
    // Intentionally process-lifetime: the COM members must be released by
    // Reset() while COM is alive, never by a static destructor after
    // CoUninitialize (the shared GraphicsContext lifetime contract).
    static HubChromeResourceSet* set = new HubChromeResourceSet;
    return *set;
}

inline int HubChromeStrokeWidthPx(float width_dip, UINT dpi) {
    const float scale = dpi > 0 ? static_cast<float>(dpi) / 96.0f : 1.0f;
    const float snapped = SnapStrokeHalfDip(width_dip, static_cast<float>(dpi)) *
                          2.0f * scale;
    return (std::max)(1, static_cast<int>(std::round(snapped)));
}

inline void HubChromeFrame(HDC dc, const RECT& rc, int radius, HBRUSH fill,
                           HPEN border);

// 261227 3A: one geometry pass. D2D gives interpolated colors antialiased
// rounded edges; every GDI fallback object is borrowed from the cached set.
class HubChromeCanvas {
public:
    HubChromeCanvas(HDC dc, const RECT& rc, UINT dpi) : dc_(dc), dpi_(dpi) {
        if (dc_ != nullptr) d2d_ = HubChromeResources().BeginD2D(dc_, rc);
    }
    ~HubChromeCanvas() {
        if (d2d_) HubChromeResources().EndD2D();
    }
    HubChromeCanvas(const HubChromeCanvas&) = delete;
    HubChromeCanvas& operator=(const HubChromeCanvas&) = delete;

    void Fill(const RECT& rc, HBRUSH brush) {
        if (dc_ == nullptr || brush == nullptr) return;
        ::FillRect(dc_, &rc, brush);
    }

    // 261229: surface fills are ALWAYS opaque (alpha 1.0) - the cached D2D DC
    // target is ALPHA_MODE_IGNORE and the GDI fallback brushes are solid, so a
    // filled face/card/banner never blends over the desktop or Mica behind it.
    void FillRound(const RECT& rc, int radius, UINT32 rgb, HBRUSH fallback) {
        if (dc_ == nullptr) return;
        if (d2d_) {
            if (ID2D1SolidColorBrush* brush =
                    HubChromeResources().D2DBrush(rgb, 1.0f)) {
                ID2D1RenderTarget* rt = HubChromeResources().D2DTarget();
                rt->FillRoundedRectangle(
                    D2D1::RoundedRect(ToRect(rc), static_cast<float>(radius),
                                      static_cast<float>(radius)),
                    brush);
                return;
            }
        }
        HubChromeFrame(dc_, rc, radius, fallback, nullptr);
    }

    void StrokeRound(const RECT& rc, int radius, int width_px, UINT32 rgb,
                     HPEN fallback, float alpha = 1.0f) {
        if (dc_ == nullptr || width_px <= 0) return;
        if (d2d_) {
            if (ID2D1SolidColorBrush* brush =
                    HubChromeResources().D2DBrush(rgb, alpha)) {
                ID2D1RenderTarget* rt = HubChromeResources().D2DTarget();
                rt->DrawRoundedRectangle(
                    D2D1::RoundedRect(ToRect(rc), static_cast<float>(radius),
                                      static_cast<float>(radius)),
                    brush, static_cast<float>(width_px),
                    HubChromeResources().RoundStroke());
                return;
            }
        }
        if (fallback == nullptr || alpha < 0.15f) return;
        HGDIOBJ old_pen = ::SelectObject(dc_, fallback);
        HGDIOBJ old_brush = ::SelectObject(dc_, ::GetStockObject(NULL_BRUSH));
        if (radius > 0)
            ::RoundRect(dc_, rc.left, rc.top, rc.right, rc.bottom, radius * 2,
                        radius * 2);
        else
            ::Rectangle(dc_, rc.left, rc.top, rc.right, rc.bottom);
        ::SelectObject(dc_, old_brush);
        ::SelectObject(dc_, old_pen);
    }

    void FillEllipse(const RECT& rc, UINT32 rgb, HBRUSH fallback,
                     float alpha = 1.0f) {
        if (dc_ == nullptr) return;
        if (d2d_) {
            if (ID2D1SolidColorBrush* brush =
                    HubChromeResources().D2DBrush(rgb, alpha)) {
                HubChromeResources().D2DTarget()->FillEllipse(
                    ToEllipse(rc), brush);
                return;
            }
        }
        if (alpha < 0.15f) return;
        HGDIOBJ old_brush = ::SelectObject(dc_, fallback);
        HGDIOBJ old_pen = ::SelectObject(dc_, ::GetStockObject(NULL_PEN));
        ::Ellipse(dc_, rc.left, rc.top, rc.right, rc.bottom);
        ::SelectObject(dc_, old_pen);
        ::SelectObject(dc_, old_brush);
    }

    void StrokeEllipse(const RECT& rc, int width_px, UINT32 rgb, HPEN fallback) {
        if (dc_ == nullptr) return;
        if (d2d_) {
            if (ID2D1SolidColorBrush* brush =
                    HubChromeResources().D2DBrush(rgb)) {
                HubChromeResources().D2DTarget()->DrawEllipse(
                    ToEllipse(rc), brush,
                    static_cast<float>(width_px),
                    HubChromeResources().RoundStroke());
                return;
            }
        }
        HGDIOBJ old_pen = ::SelectObject(dc_, fallback);
        HGDIOBJ old_brush = ::SelectObject(dc_, ::GetStockObject(NULL_BRUSH));
        ::Ellipse(dc_, rc.left, rc.top, rc.right, rc.bottom);
        ::SelectObject(dc_, old_brush);
        ::SelectObject(dc_, old_pen);
    }

    void Line(int x1, int y1, int x2, int y2, int width_px, UINT32 rgb,
              HPEN fallback) {
        if (dc_ == nullptr) return;
        if (d2d_) {
            if (ID2D1SolidColorBrush* brush =
                    HubChromeResources().D2DBrush(rgb)) {
                ID2D1RenderTarget* rt = HubChromeResources().D2DTarget();
                rt->DrawLine(D2D1::Point2F(static_cast<float>(x1),
                                          static_cast<float>(y1)),
                             D2D1::Point2F(static_cast<float>(x2),
                                          static_cast<float>(y2)),
                             brush, static_cast<float>(width_px),
                             HubChromeResources().RoundStroke());
                return;
            }
        }
        HGDIOBJ old_pen = ::SelectObject(dc_, fallback);
        ::MoveToEx(dc_, x1, y1, nullptr);
        ::LineTo(dc_, x2, y2);
        ::SelectObject(dc_, old_pen);
    }

    void Polyline(const POINT* points, int count, int width_px, UINT32 rgb,
                  HPEN fallback, float alpha = 1.0f) {
        if (dc_ == nullptr || points == nullptr || count < 2) return;
        if (d2d_) {
            if (ID2D1SolidColorBrush* brush =
                    HubChromeResources().D2DBrush(rgb, alpha)) {
                ID2D1RenderTarget* rt = HubChromeResources().D2DTarget();
                for (int i = 1; i < count; ++i) {
                    rt->DrawLine(
                        D2D1::Point2F(static_cast<float>(points[i - 1].x),
                                      static_cast<float>(points[i - 1].y)),
                        D2D1::Point2F(static_cast<float>(points[i].x),
                                      static_cast<float>(points[i].y)),
                        brush, static_cast<float>(width_px),
                        HubChromeResources().RoundStroke());
                }
                return;
            }
        }
        if (fallback == nullptr || alpha < 0.15f) return;
        HGDIOBJ old_pen = ::SelectObject(dc_, fallback);
        ::Polyline(dc_, points, count);
        ::SelectObject(dc_, old_pen);
    }

    bool UsesD2D() const noexcept { return d2d_; }

private:
    static D2D1_RECT_F ToRect(const RECT& rc) noexcept {
        return D2D1::RectF(static_cast<float>(rc.left),
                           static_cast<float>(rc.top),
                           static_cast<float>(rc.right),
                           static_cast<float>(rc.bottom));
    }
    static D2D1_ELLIPSE ToEllipse(const RECT& rc) noexcept {
        const float cx = (static_cast<float>(rc.left) + rc.right) * 0.5f;
        const float cy = (static_cast<float>(rc.top) + rc.bottom) * 0.5f;
        return D2D1::Ellipse(
            D2D1::Point2F(cx, cy),
            (static_cast<float>(rc.right) - rc.left) * 0.5f,
            (static_cast<float>(rc.bottom) - rc.top) * 0.5f);
    }

    HDC dc_ = nullptr;
    UINT dpi_ = 96;
    bool d2d_ = false;
};

// ---- the transient hover/pressed tracking (GUI-thread-only, one map) ------

inline std::unordered_map<HWND, unsigned>& HubChromeCtlState() {
    static std::unordered_map<HWND, unsigned> state;
    return state;
}
inline constexpr unsigned kHubChromeHover = 1u;
inline constexpr unsigned kHubChromeMouseDown = 2u;
// 261229: focus arrived through a pointer press (mouse click). The focus ring
// stays a keyboard affordance and is never painted for plain mouse clicks.
inline constexpr unsigned kHubChromePointerFocus = 4u;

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

// 261229: pointer focus (mouse click) hides the focus ring; keyboard input on
// the control promotes the ring back on so keyboard users still see focus.
inline void HubChromeMarkPointerFocus(HWND hwnd) {
    if (HubChromeFlag(hwnd, kHubChromePointerFocus)) return;
    HubChromeSetFlag(hwnd, kHubChromePointerFocus, true);
    ::InvalidateRect(hwnd, nullptr, FALSE);
}
inline void HubChromeClearPointerFocus(HWND hwnd) {
    if (!HubChromeFlag(hwnd, kHubChromePointerFocus)) return;
    HubChromeSetFlag(hwnd, kHubChromePointerFocus, false);
    ::InvalidateRect(hwnd, nullptr, FALSE);
}

// ---- 261227 3A: one coalesced motion controller for the whole hub ----------

struct HubChromeMotionState {
    motion::Tween hover;
    motion::Tween press;
    motion::Tween focus;
    motion::Tween check;
    motion::Tween indicator_x;
    motion::Tween indicator_w;
    bool hover_target = false;
    bool press_target = false;
    bool focus_target = false;
    int check_target = -1;
    // 270101 W1R-FLICKER: the tab strip tracks WHICH tab is under the pointer
    // (the old single per-HWND hover_target could only pulse the ACTIVE tab, so
    // hovering a neighbour dimmed the tab the user was not pointing at). -1 =
    // no tab under the pointer.
    int hovered_tab = -1;
    // True between the WM_MOUSEMOVE that first entered a tab and the
    // WM_MOUSELEAVE that ends it, so TrackMouseEvent is armed once per enter
    // instead of on every mouse pixel.
    bool leave_armed = false;
    bool indicator_ready = false;
    int indicator_active = -1;
    float indicator_target_x = 0.0f;
    float indicator_target_w = 0.0f;
    float indicator_top = 0.0f;
    float indicator_bottom = 0.0f;
    std::string indicator_theme;
    UINT indicator_dpi = 0;
};

inline std::unordered_map<HWND, HubChromeMotionState>& HubChromeMotionStates() {
    static std::unordered_map<HWND, HubChromeMotionState> states;
    return states;
}

inline HubChromeMotionState& HubChromeMotionStateFor(HWND hwnd) {
    return HubChromeMotionStates()[hwnd];
}

inline LRESULT CALLBACK HubRootChromeSubclass(HWND hwnd, UINT msg, WPARAM wp,
                                               LPARAM lp, UINT_PTR subclass_id,
                                               DWORD_PTR ref);
inline void HubChromeTickMotion(float dt_seconds);

struct HubChromeMotionController {
    HWND root = nullptr;
    AnimationScheduler scheduler;
    int animation_id = AnimationScheduler::kInvalidId;
    HWND capture_edit = nullptr;
    HWND capture_candidate = nullptr;
    std::wstring capture_candidate_original;
    float capture_phase = 0.0f;
    bool refusal_active = false;
    float refusal_elapsed = 0.0f;
    HubBannerKind sampling_kind = HubBannerKind::kNone;
};

inline HubChromeMotionController& HubChromeMotion() {
    static HubChromeMotionController controller;
    return controller;
}

inline HWND HubChromeRootFor(HWND hwnd) {
    return hwnd != nullptr ? ::GetAncestor(hwnd, GA_ROOT) : nullptr;
}

inline void HubChromeInvalidateOverlayHost(HWND root) {
    if (root == nullptr || !::IsWindow(root)) return;
    namespace sh = emebalachat::settings_hub;
    HWND tab = ::GetDlgItem(root, sh::kIdTab);
    int active = tab != nullptr
                     ? static_cast<int>(::SendMessageW(tab, TCM_GETCURSEL, 0, 0))
                     : 0;
    if (active < 0 || active >= static_cast<int>(sh::kHubPageHostCount)) {
        active = 0;
    }
    if (HWND host = ::GetDlgItem(root, sh::kHubPageHostIds[active])) {
        ::InvalidateRect(host, nullptr, FALSE);
    }
}

inline void HubChromeAttachRoot(HWND hwnd) {
    HWND root = HubChromeRootFor(hwnd);
    if (root == nullptr || !::IsWindow(root)) return;
    HubChromeMotionController& motion = HubChromeMotion();
    if (motion.root == root && ::IsWindow(root)) return;
    motion.scheduler.Detach();
    motion.animation_id = AnimationScheduler::kInvalidId;
    motion.root = root;
    ::SetWindowSubclass(root, HubRootChromeSubclass, 0x3AC1, 0);
    motion.scheduler.Attach(root);
}

inline void HubChromeStartTween(motion::Tween& tween, float from, float to,
                                float duration_seconds) {
    if (motion::ReducedMotionEnabled()) {
        tween.Start(to, to, 0.0f, motion::Easing::kOutCubic);
        return;
    }
    tween.Start(from, to, duration_seconds, motion::Easing::kOutCubic);
}

inline void HubChromeArmMotion(HWND hwnd) {
    if (motion::ReducedMotionEnabled()) return;
    HubChromeAttachRoot(hwnd);
    HubChromeMotionController& motion = HubChromeMotion();
    if (motion.root == nullptr ||
        motion.animation_id != AnimationScheduler::kInvalidId) {
        return;
    }
    motion.animation_id = motion.scheduler.Register(
        [](float dt_seconds) { HubChromeTickMotion(dt_seconds); });
}

inline void HubChromeSetHover(HWND hwnd, bool on) {
    HubChromeMotionState& state = HubChromeMotionStateFor(hwnd);
    if (state.hover_target == on) return;
    state.hover_target = on;
    HubChromeStartTween(state.hover, state.hover.Value(), on ? 1.0f : 0.0f,
                        0.120f);
    HubChromeArmMotion(hwnd);
    ::InvalidateRect(hwnd, nullptr, FALSE);
}

inline void HubChromeSetPressed(HWND hwnd, bool on) {
    HubChromeMotionState& state = HubChromeMotionStateFor(hwnd);
    if (state.press_target == on) return;
    state.press_target = on;
    HubChromeStartTween(state.press, state.press.Value(), on ? 1.0f : 0.0f,
                        0.120f);
    HubChromeArmMotion(hwnd);
    ::InvalidateRect(hwnd, nullptr, FALSE);
}

inline void HubChromeSetFocus(HWND hwnd, bool on) {
    HubChromeMotionState& state = HubChromeMotionStateFor(hwnd);
    if (state.focus_target == on) return;
    state.focus_target = on;
    HubChromeStartTween(state.focus, state.focus.Value(), on ? 1.0f : 0.0f,
                        on ? 0.180f : 0.120f);
    HubChromeArmMotion(hwnd);
    ::InvalidateRect(hwnd, nullptr, FALSE);
}

inline void HubChromeDropMotionState(HWND hwnd) {
    HubChromeMotionStates().erase(hwnd);
    HubChromeMotionController& motion = HubChromeMotion();
    if (motion.capture_edit == hwnd) {
        motion.capture_edit = nullptr;
        motion.capture_phase = 0.0f;
    }
    if (motion.capture_candidate == hwnd) {
        motion.capture_candidate = nullptr;
        motion.capture_candidate_original.clear();
    }
}

inline bool HubChromeIsHotkeyEditId(WORD id) {
    namespace sh = emebalachat::settings_hub;
    return id == sh::kIdHotkeyToggle || id == sh::kIdHotkeyLang ||
           id == sh::kIdHotkeyMode || id == sh::kIdHotkeySelection ||
           id == sh::kIdHotkeyExplain;
}

inline bool HubChromeTextEquals(HWND hwnd, const std::wstring& expected) {
    wchar_t text[512] = {};
    const int length = ::GetWindowTextW(hwnd, text,
        static_cast<int>(sizeof(text) / sizeof(text[0])) - 1);
    return length > 0 && expected == text;
}

inline std::wstring HubChromeWindowText(HWND hwnd) {
    wchar_t text[512] = {};
    const int length = ::GetWindowTextW(hwnd, text,
        static_cast<int>(sizeof(text) / sizeof(text[0])) - 1);
    return length > 0 ? std::wstring(text) : std::wstring();
}

inline void HubChromeConfirmCaptureCandidate() {
    HubChromeMotionController& motion = HubChromeMotion();
    if (motion.capture_candidate == nullptr) return;
    if (::IsWindow(motion.capture_candidate)) {
        const std::wstring current = HubChromeWindowText(motion.capture_candidate);
        if (current == I18n::Get(StringId::SettingsHotkeyCapturePrompt) ||
            current != motion.capture_candidate_original) {
            motion.capture_edit = motion.capture_candidate;
            motion.capture_phase = 0.0f;
        }
    }
    motion.capture_candidate = nullptr;
    motion.capture_candidate_original.clear();
}

inline HubBannerKind HubChromeBannerKind(HWND hwnd) {
    namespace sh = emebalachat::settings_hub;
    const WORD id = static_cast<WORD>(::GetDlgCtrlID(hwnd));
    if (id == sh::kIdExplainPrivacyNotice)
        return HubBannerKind::kWarning;
    if (id == sh::kIdDiagContentWarning) {
        HWND dlg = ::GetParent(hwnd);
        HWND content = dlg != nullptr ? ::GetDlgItem(dlg, sh::kIdDiagLogContent)
                                      : nullptr;
        const bool checked =
            content != nullptr &&
            (::SendMessageW(content, BM_GETCHECK, 0, 0) & BST_CHECKED) != 0;
        return checked ? HubBannerKind::kDanger : HubBannerKind::kWarning;
    }
    if (id == sh::kIdHotkeyToggleMsg || id == sh::kIdHotkeyLangMsg ||
        id == sh::kIdHotkeyModeMsg || id == sh::kIdHotkeySelectionMsg ||
        id == sh::kIdHotkeyExplainMsg) {
        if (HubChromeTextEquals(hwnd, I18n::Get(StringId::SettingsHotkeyCaptureInvalid)))
            return HubBannerKind::kDanger;
        if (HubChromeTextEquals(hwnd, I18n::Get(StringId::SettingsHotkeyCaptureSuccess)))
            return HubBannerKind::kReady;
        return HubBannerKind::kNone;
    }
    if (id == sh::kIdSamplingStatus) {
        if (HubChromeTextEquals(hwnd, I18n::Get(StringId::SettingsSaveFailed)) ||
            HubChromeTextEquals(hwnd, I18n::Get(StringId::SettingsSamplingSyncFailed)))
            return HubBannerKind::kDanger;
        if (HubChromeTextEquals(hwnd, I18n::Get(StringId::SettingsSamplingAppliesLocalGguf)))
            return HubBannerKind::kReady;
        if (HubChromeTextEquals(hwnd, I18n::Get(StringId::SettingsSamplingGreedyIgnored)))
            return HubBannerKind::kWarning;
        return HubBannerKind::kNone;
    }
    return HubBannerKind::kNone;
}

// 261227 3A: the cached banner-fill brush provider (HubBannerFill per kind).
// 261229 One Surface: verdict/callout rows answer the page canvas brush with
// ink only, so nothing paints these brushes on a caption any more - they stay
// the single brush authority for semantic banner fills (the Advanced danger
// zone blends HubBannerFill(kDanger) over the page canvas).
inline HBRUSH HubChromeBannerBrush(HubBannerKind kind) {
    switch (kind) {
        case HubBannerKind::kDanger: return HubChromeResources().danger_fill();
        case HubBannerKind::kWarning: return HubChromeResources().warning_fill();
        case HubBannerKind::kReady: return HubChromeResources().ready_fill();
        case HubBannerKind::kNone:
        default: return nullptr;
    }
}

inline void HubChromeObserveSamplingBanner(HWND root, HWND status) {
    HubChromeMotionController& motion = HubChromeMotion();
    const HubBannerKind kind = HubChromeBannerKind(status);
    if (kind == motion.sampling_kind) return;
    const bool old_danger = motion.sampling_kind == HubBannerKind::kDanger;
    motion.sampling_kind = kind;
    if (kind == HubBannerKind::kDanger && !old_danger) {
        motion.refusal_active = true;
        motion.refusal_elapsed = 0.0f;
        HubChromeArmMotion(root);
        if (::IsWindow(status)) ::InvalidateRect(status, nullptr, TRUE);
        HubChromeInvalidateOverlayHost(root);
    } else if (kind != HubBannerKind::kDanger) {
        motion.refusal_active = false;
        motion.refusal_elapsed = 0.0f;
    }
}

inline float HubChromeCapturePulse() {
    HubChromeConfirmCaptureCandidate();
    HubChromeMotionController& motion = HubChromeMotion();
    if (motion.capture_edit == nullptr) return 0.0f;
    if (motion::ReducedMotionEnabled()) return 0.85f;
    const float wave = 0.5f + 0.5f * std::sin(
        motion.capture_phase * 6.28318530718f / 1.2f);
    return 0.30f + 0.70f * wave;
}

inline float HubChromeRefusalPulse() {
    HubChromeMotionController& motion = HubChromeMotion();
    if (!motion.refusal_active) return 0.0f;
    if (motion::ReducedMotionEnabled()) return 0.85f;
    const float t = motion::Clamp01(motion.refusal_elapsed / 0.220f);
    return std::sin(t * 3.14159265359f);
}

inline HPEN HubChromePulsePen(float intensity) {
    if (intensity < 0.40f) return HubChromeResources().pulse_pen_low();
    if (intensity < 0.72f) return HubChromeResources().pulse_pen_mid();
    return HubChromeResources().pulse_pen_high();
}

inline RECT HubChromeRectInRoot(HWND root, HWND child) {
    RECT rc{};
    if (root == nullptr || child == nullptr) return rc;
    ::GetWindowRect(child, &rc);
    ::MapWindowPoints(HWND_DESKTOP, root, reinterpret_cast<POINT*>(&rc), 2);
    return rc;
}

// 261228: called from HubPageHostSubclass after its opaque face and
// decorations, inside the host's valid paint region.
inline void HubChromePaintRootOverlays(HWND root, HDC dc) {
    if (root == nullptr || dc == nullptr) return;
    HubChromeMotionController& motion = HubChromeMotion();
    const float capture = HubChromeCapturePulse();
    const float refusal = HubChromeRefusalPulse();
    if (capture <= 0.0f && refusal <= 0.0f) return;
    const HubChromePalette pal = AcquireHubChromePalette();
    const UINT dpi = ui::WindowDpi(root);
    if (!HubChromeResources().Acquire(pal, dpi)) return;
    RECT client{};
    ::GetClientRect(root, &client);
    HubChromeCanvas canvas(dc, client, dpi);
    const int width = HubChromeStrokeWidthPx(2.0f, dpi);
    if (capture > 0.0f && ::IsWindowVisible(motion.capture_edit)) {
        RECT rc = HubChromeRectInRoot(root, motion.capture_edit);
        ::InflateRect(&rc, 2, 2);
        canvas.StrokeRound(rc, HubChromeRadius(pal.control_radius, dpi), width,
                           pal.accent_primary, HubChromePulsePen(capture),
                           capture);
    }
    if (refusal > 0.0f) {
        namespace sh = emebalachat::settings_hub;
        if (HWND status = ::GetDlgItem(root, sh::kIdSamplingStatus)) {
            if (::IsWindowVisible(status)) {
                RECT rc = HubChromeRectInRoot(root, status);
                for (int i = 0; i < 3; ++i) {
                    RECT glow = rc;
                    ::InflateRect(&glow, 2 + i * 2, 2 + i * 2);
                    canvas.StrokeRound(
                        glow, 0, width, pal.danger_stroke,
                        i == 0 && refusal >= 0.15f ? HubChromeResources().danger_pen()
                                                   : nullptr,
                        refusal * (1.0f - i * 0.25f));
                }
            }
        }
    }
}

inline bool HubChromeMotionActive() {
    for (const auto& [hwnd, state] : HubChromeMotionStates()) {
        (void)hwnd;
        if (!state.hover.Settled() || !state.press.Settled() ||
            !state.focus.Settled() || !state.check.Settled() ||
            !state.indicator_x.Settled() || !state.indicator_w.Settled())
            return true;
    }
    HubChromeMotionController& motion = HubChromeMotion();
    return motion.capture_edit != nullptr || motion.refusal_active;
}

inline void HubChromeTickMotion(float dt_seconds) {
    HubChromeConfirmCaptureCandidate();
    bool invalidate_overlay_host = false;
    for (auto& [hwnd, state] : HubChromeMotionStates()) {
        if (!::IsWindow(hwnd)) continue;
        bool changed = false;
        if (!state.hover.Settled()) {
            state.hover.Update(dt_seconds);
            changed = true;
        }
        if (!state.press.Settled()) {
            state.press.Update(dt_seconds);
            changed = true;
        }
        if (!state.focus.Settled()) {
            state.focus.Update(dt_seconds);
            changed = true;
        }
        if (!state.check.Settled()) {
            state.check.Update(dt_seconds);
            changed = true;
        }
        if (!state.indicator_x.Settled()) {
            state.indicator_x.Update(dt_seconds);
            changed = true;
        }
        if (!state.indicator_w.Settled()) {
            state.indicator_w.Update(dt_seconds);
            changed = true;
        }
        if (changed) ::InvalidateRect(hwnd, nullptr, FALSE);
    }
    HubChromeMotionController& motion = HubChromeMotion();
    if (motion.capture_edit != nullptr && ::IsWindow(motion.capture_edit)) {
        motion.capture_phase += dt_seconds;
        invalidate_overlay_host = true;
    } else if (motion.capture_edit != nullptr) {
        motion.capture_edit = nullptr;
    }
    if (motion.refusal_active) {
        motion.refusal_elapsed += dt_seconds;
        invalidate_overlay_host = true;
        if (motion.refusal_elapsed >= 0.220f) motion.refusal_active = false;
    }
    if (invalidate_overlay_host) HubChromeInvalidateOverlayHost(motion.root);
    if (!HubChromeMotionActive() &&
        motion.animation_id != AnimationScheduler::kInvalidId) {
        motion.scheduler.Unregister(motion.animation_id);
        motion.animation_id = AnimationScheduler::kInvalidId;
    }
}

inline void HubChromeUpdateIndicator(HWND hwnd, HubChromeMotionState& state,
                                     int active, const RECT& target,
                                     const HubChromePalette& pal, UINT dpi) {
    const std::string theme(pal.theme_key);
    const float x = static_cast<float>(target.left);
    const float w = static_cast<float>(target.right - target.left);
    if (!state.indicator_ready || state.indicator_theme != theme ||
        state.indicator_dpi != dpi) {
        state.indicator_ready = true;
        state.indicator_theme = theme;
        state.indicator_dpi = dpi;
        state.indicator_active = active;
        state.indicator_target_x = x;
        state.indicator_target_w = w;
        state.indicator_top = static_cast<float>(target.top);
        state.indicator_bottom = static_cast<float>(target.bottom);
        HubChromeStartTween(state.indicator_x, x, x, 0.0f);
        HubChromeStartTween(state.indicator_w, w, w, 0.0f);
        return;
    }
    if (state.indicator_active == active &&
        state.indicator_target_x == x && state.indicator_target_w == w) {
        return;
    }
    state.indicator_active = active;
    state.indicator_target_x = x;
    state.indicator_target_w = w;
    state.indicator_top = static_cast<float>(target.top);
    state.indicator_bottom = static_cast<float>(target.bottom);
    HubChromeStartTween(state.indicator_x, state.indicator_x.Value(), x, 0.180f);
    HubChromeStartTween(state.indicator_w, state.indicator_w.Value(), w, 0.180f);
    HubChromeArmMotion(hwnd);
}

// ---- shared paint bodies (WM_PAINT / WM_PRINTCLIENT / WM_PRINT all land
// here, so the capture pixels are the shown pixels) -------------------------

inline bool HubChromeIsHidden(HWND hwnd) {
    return (::GetWindowLongW(hwnd, GWL_STYLE) & WS_VISIBLE) == 0;
}
inline bool HubChromeFocusHidden(HWND hwnd) {
    // 261229: a focus ring is a keyboard affordance only - pointer-driven
    // focus (a plain mouse click) never paints the blue ring.
    if (HubChromeFlag(hwnd, kHubChromePointerFocus)) return true;
    return (LOWORD(::SendMessageW(hwnd, WM_QUERYUISTATE, 0, 0)) &
            UISF_HIDEFOCUS) != 0;
}

// WM_ERASEBKGND: fill the PAGE face. 261229 One Surface: the dialog face, the
// page hosts, every label and this erase face all read surface_canvas, so a
// control's rect can never show a second tone around its glyph (the tab strip
// paints its own deliberate surface_card plate on top).
inline bool HubChromeEraseFace(HWND hwnd, HDC dc) {
    const HubChromePalette pal = AcquireHubChromePalette();
    if (!HubChromeResources().Acquire(pal, ui::WindowDpi(hwnd))) return false;
    RECT rc{};
    ::GetClientRect(hwnd, &rc);
    ::FillRect(dc, &rc, HubChromeResources().canvas());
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
    const UINT dpi = ui::WindowDpi(hwnd);
    if (!HubChromeResources().Acquire(pal, dpi)) return false;
    HubChromeMotionState& motion_state = HubChromeMotionStateFor(hwnd);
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
    const UINT32 normal_fill = HubPushFill(pal, kHubPushNormal, accent, danger);
    UINT32 hover_fill = HubPushFill(pal, kHubPushHover, accent, danger);
    UINT32 pressed_fill = HubPushFill(pal, kHubPushPressed, accent, danger);
    if (!disabled && accent) {
        hover_fill = BlendOver(0xFFFFFF, 0.08f, hover_fill);
        pressed_fill = BlendOver(0x000000, 0.12f, pressed_fill);
    } else if (!disabled && danger) {
        pressed_fill = BlendOver(0x000000, 0.08f, pressed_fill);
    } else if (!disabled) {
        // 261229: plain press feedback is a subtle accent tint over the
        // resting face instead of the old dark surface_pressed block.
        pressed_fill = HubChromePressTint(pal, normal_fill);
    }
    const UINT32 hovered = BlendOver(hover_fill, motion_state.hover.Value(),
                                     normal_fill);
    const UINT32 fill_rgb = disabled
                                ? normal_fill
                                : BlendOver(pressed_fill,
                                            motion_state.press.Value(), hovered);
    const UINT32 border_rgb = HubPushBorder(pal, state, accent, danger);
    const HPEN border = border_rgb == 0
                            ? nullptr
                            : (danger ? HubChromeResources().danger_pen()
                                      : HubChromeResources().border_pen());
    const HBRUSH fallback_fill =
        danger ? (state == kHubPushPressed || state == kHubPushHover
                      ? HubChromeResources().danger_hover()
                      : HubChromeResources().danger_fill())
               : (accent ? HubChromeResources().accent()
                         : state == kHubPushPressed
                               ? HubChromeResources().press_tint()
                               : state == kHubPushHover
                                     ? HubChromeResources().hover()
                                     : HubChromeResources().elevated());
    {
        HubChromeCanvas canvas(dc, rc, dpi);
        canvas.FillRound(rc, radius, fill_rgb, fallback_fill);
        if (border != nullptr) {
            canvas.StrokeRound(rc, radius, HubChromeStrokeWidthPx(1.0f, dpi),
                               border_rgb, border);
        }
    }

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
        const bool rtl = HubChromeUiRtl(); // 261227 5A: mirrored leading edge
        if (heart) {
            icon_slot = (rc.bottom - rc.top) > 0 ? (rc.bottom - rc.top) : 0;
            const int slot_left = rtl ? rc.right - icon_slot : rc.left;
            const int hl = slot_left + (icon_slot / 6);
            const int ht = rc.top + (icon_slot / 6);
            const int hr = slot_left + icon_slot - (icon_slot / 6);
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
                HGDIOBJ old_brush =
                    ::SelectObject(dc, HubChromeResources().danger_stroke_brush());
                ::BeginPath(dc);
                ::MoveToEx(dc, hl + hw * 50 / 100, hb, nullptr);
                ::PolyBezierTo(dc, reinterpret_cast<const POINT*>(hx), 6);
                ::PolyBezierTo(dc, reinterpret_cast<const POINT*>(hx2), 6);
                ::EndPath(dc);
                ::FillPath(dc);
                ::SelectObject(dc, old_brush);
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
        if (rtl) {
            content_rc.right -= icon_slot;
        } else {
            content_rc.left += icon_slot;
        }
        const HubPushCaptionBox box =
            HubPushCaptionBoxFor(content_rc, caption_cx, text_pad);
        RECT trc = box.rc;
        ::DrawTextW(dc, text, -1, &trc,
                    DT_SINGLELINE | DT_VCENTER | DT_CENTER |
                        (box.needs_ellipsis ? DT_END_ELLIPSIS : 0u) |
                        (rtl ? DT_RTLREADING : 0u));
        ::SelectObject(dc, old_font);
    }

    // The 2px focus ring reveals over 180 ms and fades over 120 ms on kill
    // focus (WM_QUERYUISTATE still suppresses keyboard-hidden focus visuals).
    const float focus = motion_state.focus.Value();
    if (!disabled && focus > 0.001f && !HubChromeFocusHidden(hwnd)) {
        RECT frc = rc;
        ::InflateRect(&frc, -1, -1);
        HubChromeCanvas canvas(dc, rc, dpi);
        canvas.StrokeRound(frc, radius, HubChromeStrokeWidthPx(2.0f, dpi),
                           pal.focus_ring, HubChromeResources().focus_pen(),
                           0.35f + 0.65f * focus);
    }
    return true;
}

// The check/radio body. `radio` rides the install-time subclass ref.
inline bool PaintHubChromeToggle(HWND hwnd, HDC dc, bool radio) {
    const HubChromePalette pal = AcquireHubChromePalette();
    const UINT dpi = ui::WindowDpi(hwnd);
    if (!HubChromeResources().Acquire(pal, dpi)) return false;
    HubChromeMotionState& motion_state = HubChromeMotionStateFor(hwnd);
    const LONG style = ::GetWindowLongW(hwnd, GWL_STYLE);
    const bool disabled = (style & WS_DISABLED) != 0;
    const bool checked =
        (::SendMessageW(hwnd, BM_GETCHECK, 0, 0) & BST_CHECKED) != 0;
    const int check_target = checked ? 1 : 0;
    if (motion_state.check_target != check_target) {
        motion_state.check_target = check_target;
        HubChromeStartTween(motion_state.check, motion_state.check.Value(),
                            static_cast<float>(check_target), 0.140f);
        HubChromeArmMotion(hwnd);
        ::InvalidateRect(hwnd, nullptr, FALSE);
    }
    const float reveal = motion::Clamp01(motion_state.check.Value());

    RECT rc{};
    ::GetClientRect(hwnd, &rc);
    if (rc.right - rc.left < 8 || rc.bottom - rc.top < 4) return true;

    const int box = HubToggleBoxSize(dpi);
    // 261227 5A (audit §2.3 P2-12): under an RTL UI locale the box moves to
    // the leading (right) edge and the label right-aligns in the remaining
    // width to its left; the check mark / radio dot ride the box rect.
    const bool rtl = HubChromeUiRtl();
    const int box_left = rtl ? rc.right - box : rc.left;
    RECT brc{box_left, rc.top + ((rc.bottom - rc.top) - box) / 2, box_left + box,
             rc.top + ((rc.bottom - rc.top) + box) / 2};
    // 261229: hover keeps a soft border tint (0.25, was 0.55 - hover turned
    // the row border blue).
    const UINT32 border_rgb = disabled
        ? HubToggleBoxBorder(pal, checked, true)
        : BlendOver(pal.focus_ring, motion_state.hover.Value() * 0.25f,
                    HubToggleBoxBorder(pal, checked, false));
    const UINT32 fill_rgb = BlendOver(pal.accent_primary, reveal,
                                      pal.surface_canvas);
    const HPEN border_pen = disabled ? HubChromeResources().text_dim_pen()
                                     : HubChromeResources().border_pen();
    {
        HubChromeCanvas canvas(dc, rc, dpi);
        if (radio) {
            canvas.FillEllipse(brc, fill_rgb,
                               reveal >= 0.5f ? HubChromeResources().accent()
                                              : HubChromeResources().canvas());
            canvas.StrokeEllipse(brc, HubChromeStrokeWidthPx(1.0f, dpi),
                                 border_rgb, border_pen);
        } else {
            const int radius = HubChromeRadius(pal.control_radius > 3.0f ? 3.0f
                                                                         : pal.control_radius,
                                               dpi);
            canvas.FillRound(brc, radius, fill_rgb,
                             reveal >= 0.5f ? HubChromeResources().accent()
                                            : HubChromeResources().canvas());
            canvas.StrokeRound(brc, radius, HubChromeStrokeWidthPx(1.0f, dpi),
                               border_rgb, border_pen);
        }
    }

    // The checked mark reveals with the fill over 140 ms.
    if (reveal > 0.001f) {
        HubChromeCanvas canvas(dc, rc, dpi);
        if (radio) {
            int dot = box / 2 - ui::ScaleDipsToPixels(3, dpi) / 2;
            dot = static_cast<int>(dot * (0.35f + 0.65f * reveal));
            const int cxm = (brc.left + brc.right) / 2;
            const int cym = (brc.top + brc.bottom) / 2;
            const RECT dot_rc{cxm - dot, cym - dot, cxm + dot, cym + dot};
            canvas.FillEllipse(dot_rc, pal.accent_ink,
                               HubChromeResources().accent_ink_brush(), reveal);
        } else {
            const int ix = ui::ScaleDipsToPixels(3, dpi);
            const int iy = ui::ScaleDipsToPixels(3, dpi);
            POINT pts[3] = {
                {brc.left + ix, (brc.top + brc.bottom) / 2},
                {(brc.left + brc.right) / 2 - 1, brc.bottom - iy},
                {brc.right - ix, brc.top + iy}};
            canvas.Polyline(pts, 3, HubChromeStrokeWidthPx(2.0f, dpi),
                            pal.accent_ink, HubChromeResources().toggle_mark_pen(),
                            reveal);
        }
    }

    // The label, themed ink, single line.
    wchar_t text[256] = {};
    ::GetWindowTextW(hwnd, text, 255);
    if (text[0] != L'\0') {
        const int gap = ui::ScaleDipsToPixels(5, dpi);
        RECT trc = rtl ? RECT{rc.left, rc.top, brc.left - gap, rc.bottom}
                       : RECT{rc.left + box + gap, rc.top, rc.right, rc.bottom};
        HGDIOBJ old_font =
            ::SelectObject(
                dc, reinterpret_cast<HGDIOBJ>(::SendMessageW(hwnd, WM_GETFONT, 0, 0)));
        ::SetBkMode(dc, TRANSPARENT);
        ::SetTextColor(dc,
                       HubChromeGdi(HubToggleLabelInk(pal, checked, disabled)));
        ::DrawTextW(dc, text, -1, &trc,
                    DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS |
                        (rtl ? DT_RIGHT | DT_RTLREADING : DT_LEFT));
        ::SelectObject(dc, old_font);
    }

    const float focus = motion_state.focus.Value();
    if (!disabled && focus > 0.001f && !HubChromeFocusHidden(hwnd)) {
        RECT frc = rc;
        ::InflateRect(&frc, -1, -1);
        HubChromeCanvas canvas(dc, rc, dpi);
        canvas.StrokeRound(frc, 0, HubChromeStrokeWidthPx(2.0f, dpi),
                           pal.focus_ring, HubChromeResources().focus_pen(),
                           0.35f + 0.65f * focus);
    }
    return true;
}

// The closed combo body (the popped list is NOT ours - it keeps the
// explorer-dark theme).
inline bool PaintHubChromeCombo(HWND hwnd, HDC dc) {
    const HubChromePalette pal = AcquireHubChromePalette();
    const UINT dpi = ui::WindowDpi(hwnd);
    if (!HubChromeResources().Acquire(pal, dpi)) return false;
    HubChromeMotionState& motion_state = HubChromeMotionStateFor(hwnd);
    const LONG style = ::GetWindowLongW(hwnd, GWL_STYLE);
    const bool disabled = (style & WS_DISABLED) != 0;

    RECT rc{};
    ::GetClientRect(hwnd, &rc);
    const int radius = HubChromeRadius(pal.control_radius, dpi);
    const UINT32 face = HubComboFace(pal, disabled);
    const UINT32 hovered = disabled
        ? face : BlendOver(pal.surface_hover, motion_state.hover.Value(), face);
    // 261229: press feedback is a subtle accent tint over the face instead of
    // the old dark surface_pressed fill; the hover border tint softens 0.55 ->
    // 0.25 so hovering does not turn the row blue.
    const UINT32 fill_rgb = disabled
        ? face
        : BlendOver(HubChromePressTint(pal, face),
                    motion_state.press.Value(), hovered);
    const UINT32 border_rgb = disabled
        ? HubComboBorder(pal, true)
        : BlendOver(pal.focus_ring, motion_state.hover.Value() * 0.25f,
                    HubComboBorder(pal, false));
    const HBRUSH fallback = disabled || motion_state.press.Value() >= 0.5f
        ? HubChromeResources().press_tint()  // 261229 R3-F02: softened-press parity
        : motion_state.hover.Value() >= 0.5f ? HubChromeResources().hover()
                                             : HubChromeResources().elevated();
    {
        HubChromeCanvas canvas(dc, rc, dpi);
        canvas.FillRound(rc, radius, fill_rgb, fallback);
        canvas.StrokeRound(rc, radius, HubChromeStrokeWidthPx(1.0f, dpi),
                           border_rgb,
                           disabled ? HubChromeResources().text_dim_pen()
                                    : HubChromeResources().border_pen());
    }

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
    // 261227 5A (audit §2.3 P2-12): RTL mirrors the caption to the right edge
    // and moves the chevron arrow zone to the left side of the field.
    const bool rtl = HubChromeUiRtl();
    if (text[0] != L'\0') {
        const int pad = ui::ScaleDipsToPixels(6, dpi);
        RECT trc = rtl ? RECT{rc.left + chev, rc.top, rc.right - pad, rc.bottom}
                       : RECT{rc.left + pad, rc.top, rc.right - chev, rc.bottom};
        HGDIOBJ old_font =
            ::SelectObject(
                dc, reinterpret_cast<HGDIOBJ>(::SendMessageW(hwnd, WM_GETFONT, 0, 0)));
        ::SetBkMode(dc, TRANSPARENT);
        ::SetTextColor(dc, HubChromeGdi(HubComboInk(pal, disabled)));
        ::DrawTextW(dc, text, -1, &trc,
                    DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS |
                        (rtl ? DT_RIGHT | DT_RTLREADING : DT_LEFT));
        ::SelectObject(dc, old_font);
    }

    // The chevron: a small ink-down V in the arrow zone.
    if (!disabled) {
        const int cx = rtl ? rc.left + chev / 2 : rc.right - chev / 2;
        const int cy = (rc.top + rc.bottom) / 2;
        const int w = ui::ScaleDipsToPixels(4, dpi);
        const int h = ui::ScaleDipsToPixels(3, dpi);
        POINT pts[3] = {{cx - w, cy - h}, {cx, cy + h}, {cx + w, cy - h}};
        HubChromeCanvas canvas(dc, rc, dpi);
        canvas.Polyline(pts, 3, HubChromeStrokeWidthPx(1.0f, dpi), pal.text_dim,
                        HubChromeResources().text_dim_pen());
    }

    const float focus = motion_state.focus.Value();
    if (!disabled && focus > 0.001f && !HubChromeFocusHidden(hwnd)) {
        RECT frc = rc;
        ::InflateRect(&frc, -1, -1);
        HubChromeCanvas canvas(dc, rc, dpi);
        canvas.StrokeRound(frc, radius, HubChromeStrokeWidthPx(2.0f, dpi),
                           pal.focus_ring, HubChromeResources().focus_pen(),
                           0.35f + 0.65f * focus);
    }
    return true;
}

// The tab-strip body. The strip is the deliberate surface_card navigation
// plate above the canvas page (261229 One Surface - the light TABP_PANE band
// stays gone, S4); the per-theme shapes key off tab_indicator.
inline bool PaintHubChromeTabStrip(HWND hwnd, HDC dc) {
    const HubChromePalette pal = AcquireHubChromePalette();
    const UINT dpi = ui::WindowDpi(hwnd);
    if (!HubChromeResources().Acquire(pal, dpi)) return false;
    HubChromeMotionState& motion_state = HubChromeMotionStateFor(hwnd);
    RECT rc{};
    ::GetClientRect(hwnd, &rc);
    ::FillRect(dc, &rc, HubChromeResources().card());
    // 261227 5A (audit §2.3 P2-12): under an RTL UI locale every painted tab
    // item rect mirrors horizontally inside the strip client, so the captions,
    // the sliding per-theme indicator, the separators and the focus ring all
    // flip together. The native TabControl keeps its LTR item rects for
    // selection indices; HubChromeMirrorStripPointer mirrors pointer x so a
    // click on a painted item still selects the same index.
    const bool rtl = HubChromeUiRtl();
    const auto mirror_rect = [&](RECT r) -> RECT {
        if (!rtl) return r;
        return RECT{rc.left + rc.right - r.right, r.top,
                    rc.left + rc.right - r.left, r.bottom};
    };

    const int count = static_cast<int>(::SendMessageW(hwnd, TCM_GETITEMCOUNT, 0, 0));
    if (count <= 0) return true;
    int active = static_cast<int>(::SendMessageW(hwnd, TCM_GETCURSEL, 0, 0));
    if (active < 0 || active >= count) active = 0;

    int row_bottom = 0;
    RECT active_rc{};
    // 270101 W1R-FLICKER: the item rects are measured ONCE per frame and
    // reused by the hover pill and the active indicator.
    constexpr int kMaxPaintedTabs = 32;
    RECT item_rcs[kMaxPaintedTabs]{};
    bool item_have[kMaxPaintedTabs]{};
    for (int i = 0; i < count; ++i) {
        RECT trc{};
        if (::SendMessageW(hwnd, TCM_GETITEMRECT, static_cast<WPARAM>(i),
                           reinterpret_cast<LPARAM>(&trc)) != FALSE) {
            trc = mirror_rect(trc);
            row_bottom = trc.bottom > row_bottom ? trc.bottom : row_bottom;
            if (i == active) active_rc = trc;
            if (i < kMaxPaintedTabs) {
                item_rcs[i] = trc;
                item_have[i] = true;
            }
        }
    }
    HubChromeUpdateIndicator(hwnd, motion_state, active, active_rc, pal, dpi);

    const int radius = HubChromeRadius(pal.tab_radius, dpi);
    // 270101 W1R-FLICKER: the hover emphasis belongs to the tab UNDER THE
    // POINTER. The old single-flag model pulsed the ACTIVE tab whenever the
    // pointer was anywhere on the strip, so pointing at a neighbour dimmed the
    // tab the user was looking at.
    const int hovered = motion_state.hovered_tab;
    const float active_hover =
        hovered == active ? motion_state.hover.Value() : 0.0f;
    const float emphasis =
        motion::Clamp01(active_hover + motion_state.press.Value());
    {
        HubChromeCanvas canvas(dc, rc, dpi);
        if (pal.tab_indicator == 1 && pal.section_hairline && row_bottom > 0) {
            RECT line{rc.left, row_bottom - 1, rc.right, row_bottom};
            ::FillRect(dc, &line, HubChromeResources().card());
            canvas.Line(rc.left, row_bottom - 1, rc.right, row_bottom - 1,
                        HubChromeStrokeWidthPx(1.0f, dpi),
                        pal.border_subtle_blended,
                        HubChromeResources().hairline_pen());
        }
        if (pal.tab_indicator == 2) {
            for (int i = 0; i < count; ++i) {
                if (i == active) continue;
                RECT trc{};
                if (::SendMessageW(hwnd, TCM_GETITEMRECT, static_cast<WPARAM>(i),
                                   reinterpret_cast<LPARAM>(&trc)) == FALSE)
                    continue;
                trc = mirror_rect(trc);
                canvas.Line(trc.right - 1, trc.top + 3, trc.right - 1,
                            trc.bottom - 3, HubChromeStrokeWidthPx(1.0f, dpi),
                            pal.border_subtle_blended,
                            HubChromeResources().hairline_pen());
            }
        }
        // 270101 W1R-FLICKER: a subtle hover pill under an INACTIVE tab; the
        // ACTIVE tab keeps its own steady indicator and never pulses for a
        // neighbour's hover.
        if (hovered >= 0 && hovered < count && hovered < kMaxPaintedTabs &&
            hovered != active && item_have[hovered]) {
            RECT pill = item_rcs[hovered];
            ::InflateRect(&pill, -2, -2);
            const UINT32 fill = BlendOver(pal.surface_hover,
                                          motion_state.hover.Value(),
                                          pal.surface_card);
            canvas.FillRound(pill, radius, fill, HubChromeResources().hover());
        }
        const int x = static_cast<int>(std::lround(motion_state.indicator_x.Value()));
        const int w = static_cast<int>(std::lround(motion_state.indicator_w.Value()));
        const int top = static_cast<int>(std::lround(motion_state.indicator_top));
        const int bottom = static_cast<int>(std::lround(motion_state.indicator_bottom));
        if (w > 0 && bottom > top) {
            if (pal.tab_indicator == 0) {
                RECT pill{x + 2, top + 2, x + w - 2, bottom - 2};
                // 261229: the active pill keeps its resting accent tint; hover
                // dims it gently and a press adds a subtle 14% accent tint over
                // the card - the old hover/press jump to a full accent_subtle
                // blue block is gone.
                const UINT32 rest_fill = BlendOver(
                    pal.accent_primary, 0.22f, pal.surface_card);
                const UINT32 hovered_fill = BlendOver(pal.surface_hover,
                                                      active_hover, rest_fill);
                const UINT32 fill = BlendOver(
                    HubChromePressTint(pal, pal.surface_card),
                    motion_state.press.Value(), hovered_fill);
                canvas.FillRound(pill, radius, fill,
                                 HubChromeResources().accent_subtle());
            } else if (pal.tab_indicator == 1) {
                const UINT32 ink = BlendOver(0xFFFFFF, emphasis * 0.18f,
                                             pal.accent_primary);
                canvas.Line(x + 4, bottom - 2, x + w - 4, bottom - 2,
                            HubChromeStrokeWidthPx(2.0f, dpi), ink,
                            HubChromeResources().accent_pen());
            } else {
                const UINT32 ink = BlendOver(0xFFFFFF, emphasis * 0.18f,
                                             pal.accent_primary);
                canvas.Line(x + 2, top + 1, x + w - 2, top + 1,
                            HubChromeStrokeWidthPx(2.0f, dpi), ink,
                            HubChromeResources().accent_pen());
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
        trc = mirror_rect(trc);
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
                    DT_SINGLELINE | DT_CENTER | DT_VCENTER | DT_END_ELLIPSIS |
                        (rtl ? DT_RTLREADING : 0u));
    }
    ::SelectObject(dc, old_font);

    const float focus = motion_state.focus.Value();
    if (focus > 0.001f && !HubChromeFocusHidden(hwnd)) {
        RECT frc = active_rc;
        ::InflateRect(&frc, -1, -1);
        HubChromeCanvas canvas(dc, rc, dpi);
        canvas.StrokeRound(frc, radius, HubChromeStrokeWidthPx(2.0f, dpi),
                           pal.focus_ring, HubChromeResources().focus_pen(),
                           0.35f + 0.65f * focus);
    }
    return true;
}

// ---- the subclasses --------------------------------------------------------

inline void HubChromeTrackLeave(HWND hwnd) {
    TRACKMOUSEEVENT tme{};
    tme.cbSize = sizeof(tme);
    tme.dwFlags = TME_LEAVE;
    tme.hwndTrack = hwnd;
    ::TrackMouseEvent(&tme);
}

inline bool HubChromeTabPointerOnItem(HWND hwnd, LPARAM lp) {
    TCHITTESTINFO info{};
    info.pt.x = GET_X_LPARAM(lp);
    info.pt.y = GET_Y_LPARAM(lp);
    // 261227 5A: an RTL strip paints its items mirrored inside the client, so
    // the hit test asks the native control about the mirrored point.
    if (HubChromeUiRtl()) {
        RECT rc{};
        if (::GetClientRect(hwnd, &rc) != FALSE)
            info.pt.x = rc.left + rc.right - 1 - info.pt.x;
    }
    const LRESULT hit = ::SendMessageW(hwnd, TCM_HITTEST, 0,
                                       reinterpret_cast<LPARAM>(&info));
    return hit >= 0 && (info.flags & TCHT_ONITEM) != 0;
}

// 270101 W1R-FLICKER: the same hit test answered as an INDEX (-1 = the pointer
// is not on a tab). TCHT_ONITEM excludes the inter-tab borders, so moving
// between two tabs through the 1-pixel gap no longer toggles "hovered" off and
// back on, which is what repeatedly restarted the 120 ms hover tween.
inline int HubChromeTabHitIndex(HWND hwnd, LPARAM lp) {
    TCHITTESTINFO info{};
    info.pt.x = GET_X_LPARAM(lp);
    info.pt.y = GET_Y_LPARAM(lp);
    if (HubChromeUiRtl()) {
        RECT rc{};
        if (::GetClientRect(hwnd, &rc) != FALSE)
            info.pt.x = rc.left + rc.right - 1 - info.pt.x;
    }
    const LRESULT hit = ::SendMessageW(hwnd, TCM_HITTEST, 0,
                                       reinterpret_cast<LPARAM>(&info));
    return hit >= 0 && (info.flags & TCHT_ONITEM) != 0 ? static_cast<int>(hit)
                                                      : -1;
}

// 270101 W1R-FLICKER: per-tab hover. Only a CHANGE of the hovered tab costs a
// repaint (the old code invalidated on every mouse pixel and let SysTabControl32
// invalidate again with bErase), and the hover tween runs only while a tab is
// actually under the pointer.
inline void HubChromeSetHoveredTab(HWND hwnd, int index) {
    HubChromeMotionState& state = HubChromeMotionStateFor(hwnd);
    if (state.hovered_tab == index) return;
    state.hovered_tab = index;
    HubChromeSetFlag(hwnd, kHubChromeHover, index >= 0);
    HubChromeSetHover(hwnd, index >= 0);
    ::InvalidateRect(hwnd, nullptr, FALSE);
}

// 261227 5A: a mirrored RTL strip paints tab i at the horizontal mirror of the
// native TCM_GETITEMRECT rect, while the native TabControl still hit-tests and
// drags in its own (unmirrored) coordinate space. Pointer messages are
// mirrored before they reach it, so a click on a painted item selects the same
// index. In LTR the helper returns the message untouched.
inline LPARAM HubChromeMirrorStripPointer(HWND hwnd, LPARAM lp) {
    if (!HubChromeUiRtl()) return lp;
    RECT rc{};
    if (::GetClientRect(hwnd, &rc) == FALSE) return lp;
    const int x = rc.left + rc.right - 1 - GET_X_LPARAM(lp);
    return MAKELPARAM(x, GET_Y_LPARAM(lp));
}

inline void HubChromeRootDestroyed(HWND root) {
    HubChromeMotionController& motion = HubChromeMotion();
    motion.scheduler.Detach();
    motion.animation_id = AnimationScheduler::kInvalidId;
    motion.root = nullptr;
    motion.capture_edit = nullptr;
    motion.capture_candidate = nullptr;
    motion.capture_candidate_original.clear();
    motion.capture_phase = 0.0f;
    motion.refusal_active = false;
    motion.refusal_elapsed = 0.0f;
    motion.sampling_kind = HubBannerKind::kNone;
    HubChromeMotionStates().clear();
    HubChromeCtlState().clear();
    HubChromeResources().Reset();
    ::RemoveWindowSubclass(root, HubRootChromeSubclass, 0x3AC1);
}

// 261227 3A: the root subclass owns the one scheduler timer and the semantic
// banner answers (261229 One Surface: verdict ink on the canvas page face, no
// fill chip); 261228: the active page host owns capture/refusal overlay pixels.
inline LRESULT CALLBACK HubRootChromeSubclass(HWND hwnd, UINT msg, WPARAM wp,
                                               LPARAM lp, UINT_PTR subclass_id,
                                               DWORD_PTR ref) {
    if (emebalachat::ui::chrome::ShouldUseSystemHighContrastColors()) {
        if (msg == WM_NCDESTROY) {
            HubChromeRootDestroyed(hwnd);
        } else if (msg == WM_DPICHANGED || msg == WM_THEMECHANGED ||
                   msg == WM_SYSCOLORCHANGE || msg == WM_SETTINGCHANGE) {
            HubChromeResources().Reset();
        }
        return ::DefSubclassProc(hwnd, msg, wp, lp);
    }
    (void)subclass_id;
    (void)ref;
    if (msg == WM_NCDESTROY) {
        HubChromeRootDestroyed(hwnd);
        return ::DefSubclassProc(hwnd, msg, wp, lp);
    }
    if (msg == WM_TIMER &&
        HubChromeMotion().scheduler.HandleMessage(hwnd, msg, wp, lp)) {
        return 0;
    }
    if (msg == WM_DPICHANGED) {
        HubChromeResources().Reset();
        for (auto& [state_hwnd, state] : HubChromeMotionStates()) {
            (void)state_hwnd;
            state.indicator_dpi = 0;
        }
        return ::DefSubclassProc(hwnd, msg, wp, lp);
    }
    if (msg == WM_THEMECHANGED || msg == WM_SYSCOLORCHANGE ||
        msg == WM_SETTINGCHANGE) {
        if (msg == WM_SETTINGCHANGE && wp == SPI_SETCLIENTAREAANIMATION) {
            motion::InvalidateReducedMotionCache();
            if (motion::ReducedMotionEnabled()) {
                HubChromeMotion().scheduler.Detach();
                HubChromeMotion().animation_id = AnimationScheduler::kInvalidId;
                HubChromeMotion().scheduler.Attach(hwnd);
                for (auto& [state_hwnd, state] : HubChromeMotionStates()) {
                    (void)state_hwnd;
                    state.hover.Update(1.0f);
                    state.press.Update(1.0f);
                    state.focus.Update(1.0f);
                    state.check.Update(1.0f);
                    state.indicator_x.Update(1.0f);
                    state.indicator_w.Update(1.0f);
                }
            } else if (HubChromeMotionActive()) {
                HubChromeArmMotion(hwnd);
            }
        } else {
            HubChromeResources().Reset();
        }
        return ::DefSubclassProc(hwnd, msg, wp, lp);
    }
    if (msg == WM_COMMAND) {
        const WORD id = LOWORD(wp);
        const WORD notification = HIWORD(wp);
        if (HubChromeIsHotkeyEditId(id) && notification == EN_SETFOCUS) {
            HWND edit = ::GetDlgItem(hwnd, id);
            HubChromeMotion().capture_candidate = edit;
            HubChromeMotion().capture_candidate_original =
                HubChromeWindowText(edit);
            HubChromeMotion().capture_phase = 0.0f;
            HubChromeArmMotion(hwnd);
        } else if (HubChromeIsHotkeyEditId(id) && notification == EN_KILLFOCUS) {
            if (HubChromeMotion().capture_edit == ::GetDlgItem(hwnd, id))
                HubChromeMotion().capture_edit = nullptr;
            if (HubChromeMotion().capture_candidate == ::GetDlgItem(hwnd, id)) {
                HubChromeMotion().capture_candidate = nullptr;
                HubChromeMotion().capture_candidate_original.clear();
            }
        }
        if (notification == BN_CLICKED &&
            (id == emebalachat::settings_hub::kIdThemeFluent ||
             id == emebalachat::settings_hub::kIdThemeEditorial ||
             id == emebalachat::settings_hub::kIdThemeMonolith)) {
            HubChromeResources().Reset();
        }
        return ::DefSubclassProc(hwnd, msg, wp, lp);
    }
    if (msg == WM_CTLCOLORSTATIC && lp != 0) {
        HWND ctl = reinterpret_cast<HWND>(lp);
        const HubBannerKind kind = HubChromeBannerKind(ctl);
        if (::GetDlgCtrlID(ctl) == emebalachat::settings_hub::kIdSamplingStatus)
            HubChromeObserveSamplingBanner(hwnd, ctl);
        if (kind == HubBannerKind::kNone)
            return ::DefSubclassProc(hwnd, msg, wp, lp);
        const HubChromePalette pal = AcquireHubChromePalette();
        if (!HubChromeResources().Acquire(pal, ui::WindowDpi(hwnd)))
            return ::DefSubclassProc(hwnd, msg, wp, lp);
        HDC dc = reinterpret_cast<HDC>(wp);
        // 261229 One Surface: verdict/callout rows are colored INK on the page
        // face (no tinted chip behind the caption). The brush answered is the
        // page canvas brush, so the label rect is indistinguishable from the
        // surface it sits on; HubBannerFill stays the single banner-fill
        // authority (the danger zone blends it).
        ::SetTextColor(dc, HubChromeGdi(HubBannerInk(pal, kind)));
        ::SetBkColor(dc, HubChromeGdi(pal.surface_canvas));
        return reinterpret_cast<LRESULT>(HubChromeResources().canvas());
    }
    if (msg == WM_PAINT) {
        // 261228: overlays paint in the active page host's valid BeginPaint
        // region; the root keeps the native paint path only.
        return ::DefSubclassProc(hwnd, msg, wp, lp);
    }
    return ::DefSubclassProc(hwnd, msg, wp, lp);
}

// 270101 W1R-FLICKER: ONE body dispatch for every role, so the three paint
// messages can never drift apart again.
inline bool PaintHubChromeBody(HWND hwnd, HDC dc, int role, bool danger,
                               bool heart) {
    if (role == 0) return PaintHubChromeTabStrip(hwnd, dc);
    if (role == 1) return PaintHubChromePush(hwnd, dc, danger, heart);
    if (role == 2) return true; // display child: nothing to paint
    if (role == 3) return PaintHubChromeToggle(hwnd, dc, false);
    if (role == 4) return PaintHubChromeToggle(hwnd, dc, true);
    return PaintHubChromeCombo(hwnd, dc);
}

// 270101 W1R-FLICKER: render one whole frame offscreen, then blit it once.
// The body paints an opaque frame (the canvas base fill below every rounded
// corner), so the caller's erase pass is a no-op and the screen only ever
// shows a complete frame. A failed buffer falls back to the live DC (the
// pre-fix path), never to a blank control.
inline bool PaintHubChromeBuffered(HWND hwnd, HDC dc, int role, bool danger,
                                   bool heart) {
    if (dc == nullptr) return false;
    RECT rc{};
    ::GetClientRect(hwnd, &rc);
    const int w = rc.right - rc.left;
    const int h = rc.bottom - rc.top;
    HDC mem = HubChromeResources().BeginBuffer(w, h);
    if (mem == nullptr) return PaintHubChromeBody(hwnd, dc, role, danger, heart);
    ::FillRect(mem, &rc, HubChromeResources().canvas());
    const bool painted = PaintHubChromeBody(hwnd, mem, role, danger, heart);
    HubChromeResources().EndBuffer(dc, w, h);
    return painted;
}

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
        // 270101 W1R-FLICKER: EVERY body below now paints a complete opaque
        // frame into the offscreen buffer, so erasing here would only paint
        // surface_canvas onto the live screen right before the (different)
        // surface_card frame lands - the guaranteed dark flash this class of
        // window cannot hide. Claim the message without touching a pixel; the
        // legacy fill stays as the fallback for a failed resource acquire.
        if (!HubChromeResources().Acquire(AcquireHubChromePalette(),
                                          ui::WindowDpi(hwnd))) {
            return HubChromeEraseFace(hwnd, reinterpret_cast<HDC>(wp));
        }
        return true;
    }
    if (HubChromeIsHidden(hwnd)) return false;
    if (msg == WM_PAINT) {
        // Resource pre-check BEFORE BeginPaint: on failure the proc falls
        // through to the native class paint (a declined body must never leave
        // an invalidated region stranded).
        if (role != 2 &&
            !HubChromeResources().Acquire(AcquireHubChromePalette(),
                                          ui::WindowDpi(hwnd))) {
            return false;
        }
        PAINTSTRUCT ps{};
        HDC dc = ::BeginPaint(hwnd, &ps);
        bool painted = true;
        if (role == 2) {
            painted = true; // display child: nothing to paint
        } else {
            painted = PaintHubChromeBuffered(hwnd, dc, role, danger, heart);
        }
        ::EndPaint(hwnd, &ps);
        return painted;
    }
    if (msg == WM_PRINTCLIENT) {
        // 261129_0200 fix-r2 (review R2-2): the role-5 combo body had no arm
        // here, so a combo receiving WM_PRINTCLIENT fell through the ternary
        // to the TOGGLE body and rendered an unchecked checkbox glyph plus
        // caption - falsifying the one-body contract this function's comment
        // asserts and corrupting PrintWindow/external captures. The arm now
        // runs the SAME buffered body as WM_PAINT (role 2 stays a no-op: the
        // display child owns no pixels).
        return role == 2 ? true // display child: nothing to paint
                         : PaintHubChromeBuffered(
                               hwnd, reinterpret_cast<HDC>(wp), role, danger,
                               heart);
    }
    if (msg == WM_PRINT) {
        const DWORD flags = static_cast<DWORD>(lp);
        HDC dc = reinterpret_cast<HDC>(wp);
        if ((flags & PRF_ERASEBKGND) != 0) {
            if (role != 2) HubChromeEraseFace(hwnd, dc);
        }
        if ((flags & PRF_CLIENT) != 0) {
            // 270101 W1R-FLICKER: the capture path renders through the same
            // buffered body, so PrintWindow evidence and live pixels stay one
            // implementation (role 2 deliberately paints nothing).
            PaintHubChromeBuffered(hwnd, dc, role, danger, heart);
        }
        return true;
    }
    return false;
}

inline LRESULT CALLBACK HubTabStripSubclass(HWND hwnd, UINT msg, WPARAM wp,
                                            LPARAM lp, UINT_PTR /*subclass_id*/,
                                            DWORD_PTR /*ref*/) {
    if (emebalachat::ui::chrome::ShouldUseSystemHighContrastColors()) {
        if (msg == WM_NCDESTROY) {
            HubChromeDropMotionState(hwnd);
            HubChromeDropState(hwnd);
        } else if (msg == WM_DPICHANGED) {
            HubChromeResources().Reset();
        }
        return ::DefSubclassProc(hwnd, msg, wp, lp);
    }
    if (msg == WM_NCDESTROY) {
        HubChromeDropMotionState(hwnd);
        HubChromeDropState(hwnd);
        ::RemoveWindowSubclass(hwnd, HubTabStripSubclass, 0);
        return ::DefSubclassProc(hwnd, msg, wp, lp);
    }
    if (msg == WM_DPICHANGED) {
        HubChromeResources().Reset();
        HubChromeMotionStateFor(hwnd).indicator_dpi = 0;
        return ::DefSubclassProc(hwnd, msg, wp, lp);
    }
    if (msg == WM_ERASEBKGND || msg == WM_PAINT || msg == WM_PRINTCLIENT ||
        msg == WM_PRINT) {
        if (HubChromePaintDispatch(hwnd, msg, wp, lp, 0, false)) {
            return msg == WM_ERASEBKGND ? TRUE : 0;
        }
        return ::DefSubclassProc(hwnd, msg, wp, lp);
    }
    if (msg == WM_MOUSEMOVE) {
        // 270101 W1R-FLICKER: the native SysTabControl32 hot-tracker answers
        // WM_MOUSEMOVE with InvalidateRect(rcItem, TRUE) on every tab crossing,
        // which re-erases (the surface_canvas flash) and re-paints the whole
        // strip. The strip paints its own per-tab hover pill, so the message is
        // consumed here and NEVER forwarded: selection rides the button
        // messages below, keyboard navigation the key messages, and neither
        // needs the pointer path. TrackMouseEvent is armed once per enter.
        HubChromeMotionState& state = HubChromeMotionStateFor(hwnd);
        HubChromeSetHoveredTab(hwnd, HubChromeTabHitIndex(hwnd, lp));
        if (!state.leave_armed) {
            state.leave_armed = true;
            HubChromeTrackLeave(hwnd);
        }
        return 0;
    }
    if (msg == WM_MOUSELEAVE) {
        HubChromeMotionStateFor(hwnd).leave_armed = false;
        HubChromeSetFlag(hwnd, kHubChromeHover, false);
        HubChromeSetHoveredTab(hwnd, -1);
        return 0;
    }
    if (msg == WM_LBUTTONDOWN) {
        HubChromeMarkPointerFocus(hwnd);
        HubChromeSetFlag(hwnd, kHubChromeMouseDown, true);
        HubChromeSetPressed(hwnd, true);
        return ::DefSubclassProc(hwnd, msg, wp,
                                 HubChromeMirrorStripPointer(hwnd, lp));
    }
    if (msg == WM_LBUTTONUP) {
        HubChromeSetFlag(hwnd, kHubChromeMouseDown, false);
        HubChromeSetPressed(hwnd, false);
        return ::DefSubclassProc(hwnd, msg, wp,
                                 HubChromeMirrorStripPointer(hwnd, lp));
    }
    if (msg == WM_LBUTTONDBLCLK) {
        HubChromeMarkPointerFocus(hwnd);
        return ::DefSubclassProc(hwnd, msg, wp,
                                 HubChromeMirrorStripPointer(hwnd, lp));
    }
    if (msg == WM_CAPTURECHANGED || msg == WM_CANCELMODE) {
        HubChromeSetFlag(hwnd, kHubChromeMouseDown, false);
        HubChromeSetPressed(hwnd, false);
        return ::DefSubclassProc(hwnd, msg, wp, lp);
    }
    if (msg == WM_SETFOCUS || msg == WM_KILLFOCUS) {
        if (msg == WM_KILLFOCUS)
            HubChromeSetFlag(hwnd, kHubChromePointerFocus, false);
        HubChromeSetFocus(hwnd, msg == WM_SETFOCUS);
        return ::DefSubclassProc(hwnd, msg, wp, lp);
    }
    if (msg == WM_KEYDOWN || msg == WM_SYSKEYDOWN) {
        // 261229: keyboard input re-enables the focus ring for this control.
        HubChromeClearPointerFocus(hwnd);
        return ::DefSubclassProc(hwnd, msg, wp, lp);
    }
    return ::DefSubclassProc(hwnd, msg, wp, lp);
}

inline LRESULT CALLBACK ChromePushButtonSubclass(HWND hwnd, UINT msg, WPARAM wp,
                                                 LPARAM lp,
                                                 UINT_PTR /*subclass_id*/,
                                                 DWORD_PTR ref) {
    if (emebalachat::ui::chrome::ShouldUseSystemHighContrastColors()) {
        if (msg == WM_NCDESTROY) {
            HubChromeDropMotionState(hwnd);
            HubChromeDropState(hwnd);
        } else if (msg == WM_DPICHANGED) {
            HubChromeResources().Reset();
        }
        return ::DefSubclassProc(hwnd, msg, wp, lp);
    }
    // 261205_0002: the dwRefData is a 2-bit role (see InstallHubChromeControl):
    // bit 1 = the danger variant, bit 2 = the heart/support variant.
    const bool danger = (ref & 1) != 0;
    const bool heart = (ref & 2) != 0;
    if (msg == WM_NCDESTROY) {
        HubChromeDropMotionState(hwnd);
        HubChromeDropState(hwnd);
        ::RemoveWindowSubclass(hwnd, ChromePushButtonSubclass, 0);
        return ::DefSubclassProc(hwnd, msg, wp, lp);
    }
    if (msg == WM_DPICHANGED) {
        HubChromeResources().Reset();
        return ::DefSubclassProc(hwnd, msg, wp, lp);
    }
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
            HubChromeSetHover(hwnd, true);
            HubChromeTrackLeave(hwnd);
        }
        return ::DefSubclassProc(hwnd, msg, wp, lp);
    }
    if (msg == WM_MOUSELEAVE) {
        HubChromeSetFlag(hwnd, kHubChromeHover, false);
        HubChromeSetHover(hwnd, false);
        return ::DefSubclassProc(hwnd, msg, wp, lp);
    }
    if (msg == WM_LBUTTONDOWN) {
        HubChromeMarkPointerFocus(hwnd);
        HubChromeSetFlag(hwnd, kHubChromeMouseDown, true);
        HubChromeSetPressed(hwnd, true);
        return ::DefSubclassProc(hwnd, msg, wp, lp);
    }
    if (msg == WM_LBUTTONUP) {
        HubChromeSetFlag(hwnd, kHubChromeMouseDown, false);
        HubChromeSetPressed(hwnd, false);
        return ::DefSubclassProc(hwnd, msg, wp, lp);
    }
    if (msg == WM_CAPTURECHANGED || msg == WM_CANCELMODE) {
        HubChromeSetFlag(hwnd, kHubChromeMouseDown, false);
        HubChromeSetPressed(hwnd, false);
        return ::DefSubclassProc(hwnd, msg, wp, lp);
    }
    if (msg == WM_SETFOCUS || msg == WM_KILLFOCUS) {
        if (msg == WM_KILLFOCUS)
            HubChromeSetFlag(hwnd, kHubChromePointerFocus, false);
        HubChromeSetFocus(hwnd, msg == WM_SETFOCUS);
        return ::DefSubclassProc(hwnd, msg, wp, lp);
    }
    if (msg == WM_KEYDOWN || msg == WM_SYSKEYDOWN) {
        // 261229: keyboard input re-enables the focus ring for this control.
        HubChromeClearPointerFocus(hwnd);
        return ::DefSubclassProc(hwnd, msg, wp, lp);
    }
    return ::DefSubclassProc(hwnd, msg, wp, lp);
}

inline LRESULT CALLBACK ChromeToggleSubclass(HWND hwnd, UINT msg, WPARAM wp,
                                             LPARAM lp,
                                             UINT_PTR /*subclass_id*/,
                                             DWORD_PTR ref) {
    if (emebalachat::ui::chrome::ShouldUseSystemHighContrastColors()) {
        if (msg == WM_NCDESTROY) {
            HubChromeDropMotionState(hwnd);
            HubChromeDropState(hwnd);
        } else if (msg == WM_DPICHANGED) {
            HubChromeResources().Reset();
        }
        return ::DefSubclassProc(hwnd, msg, wp, lp);
    }
    const bool radio = ref != 0;
    if (msg == WM_NCDESTROY) {
        HubChromeDropMotionState(hwnd);
        HubChromeDropState(hwnd);
        ::RemoveWindowSubclass(hwnd, ChromeToggleSubclass, 0);
        return ::DefSubclassProc(hwnd, msg, wp, lp);
    }
    if (msg == WM_DPICHANGED) {
        HubChromeResources().Reset();
        return ::DefSubclassProc(hwnd, msg, wp, lp);
    }
    if (msg == WM_ERASEBKGND || msg == WM_PAINT || msg == WM_PRINTCLIENT ||
        msg == WM_PRINT) {
        if (HubChromePaintDispatch(hwnd, msg, wp, lp, radio ? 4 : 3, false)) {
            return msg == WM_ERASEBKGND ? TRUE : 0;
        }
        return ::DefSubclassProc(hwnd, msg, wp, lp);
    }
    if (msg == WM_MOUSEMOVE) {
        if (!HubChromeFlag(hwnd, kHubChromeHover)) {
            HubChromeSetFlag(hwnd, kHubChromeHover, true);
            HubChromeSetHover(hwnd, true);
            HubChromeTrackLeave(hwnd);
        }
        return ::DefSubclassProc(hwnd, msg, wp, lp);
    }
    if (msg == WM_MOUSELEAVE) {
        HubChromeSetFlag(hwnd, kHubChromeHover, false);
        HubChromeSetHover(hwnd, false);
        return ::DefSubclassProc(hwnd, msg, wp, lp);
    }
    if (msg == WM_LBUTTONDOWN) {
        HubChromeMarkPointerFocus(hwnd);
        HubChromeSetFlag(hwnd, kHubChromeMouseDown, true);
        HubChromeSetPressed(hwnd, true);
        return ::DefSubclassProc(hwnd, msg, wp, lp);
    }
    if (msg == WM_LBUTTONUP) {
        HubChromeSetFlag(hwnd, kHubChromeMouseDown, false);
        HubChromeSetPressed(hwnd, false);
        return ::DefSubclassProc(hwnd, msg, wp, lp);
    }
    if (msg == WM_CAPTURECHANGED || msg == WM_CANCELMODE) {
        HubChromeSetFlag(hwnd, kHubChromeMouseDown, false);
        HubChromeSetPressed(hwnd, false);
        return ::DefSubclassProc(hwnd, msg, wp, lp);
    }
    if (msg == WM_SETFOCUS || msg == WM_KILLFOCUS) {
        if (msg == WM_KILLFOCUS)
            HubChromeSetFlag(hwnd, kHubChromePointerFocus, false);
        HubChromeSetFocus(hwnd, msg == WM_SETFOCUS);
        return ::DefSubclassProc(hwnd, msg, wp, lp);
    }
    if (msg == WM_KEYDOWN || msg == WM_SYSKEYDOWN) {
        // 261229: keyboard input re-enables the focus ring for this control.
        HubChromeClearPointerFocus(hwnd);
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
    if (emebalachat::ui::chrome::ShouldUseSystemHighContrastColors()) {
        if (msg == WM_NCDESTROY) {
            HubChromeDropMotionState(hwnd);
            HubChromeDropState(hwnd);
        } else if (msg == WM_DPICHANGED) {
            HubChromeResources().Reset();
        }
        return ::DefSubclassProc(hwnd, msg, wp, lp);
    }
    const int role = ref == 2 ? 2 : 5;
    if (msg == WM_NCDESTROY) {
        HubChromeDropMotionState(hwnd);
        HubChromeDropState(hwnd);
        ::RemoveWindowSubclass(hwnd, ChromeComboSubclass, 0);
        return ::DefSubclassProc(hwnd, msg, wp, lp);
    }
    if (msg == WM_DPICHANGED) {
        HubChromeResources().Reset();
        return ::DefSubclassProc(hwnd, msg, wp, lp);
    }
    if (msg == WM_ERASEBKGND || msg == WM_PAINT || msg == WM_PRINTCLIENT ||
        msg == WM_PRINT) {
        if (HubChromePaintDispatch(hwnd, msg, wp, lp, role, false)) {
            return msg == WM_ERASEBKGND ? TRUE : 0;
        }
        return ::DefSubclassProc(hwnd, msg, wp, lp);
    }
    if (role == 2) return ::DefSubclassProc(hwnd, msg, wp, lp);
    if (msg == WM_MOUSEMOVE) {
        if (!HubChromeFlag(hwnd, kHubChromeHover)) {
            HubChromeSetFlag(hwnd, kHubChromeHover, true);
            HubChromeSetHover(hwnd, true);
            HubChromeTrackLeave(hwnd);
        }
        return ::DefSubclassProc(hwnd, msg, wp, lp);
    }
    if (msg == WM_MOUSELEAVE) {
        HubChromeSetFlag(hwnd, kHubChromeHover, false);
        HubChromeSetHover(hwnd, false);
        return ::DefSubclassProc(hwnd, msg, wp, lp);
    }
    if (msg == WM_LBUTTONDOWN) {
        HubChromeMarkPointerFocus(hwnd);
        HubChromeSetFlag(hwnd, kHubChromeMouseDown, true);
        HubChromeSetPressed(hwnd, true);
        return ::DefSubclassProc(hwnd, msg, wp, lp);
    }
    if (msg == WM_LBUTTONUP) {
        HubChromeSetFlag(hwnd, kHubChromeMouseDown, false);
        HubChromeSetPressed(hwnd, false);
        return ::DefSubclassProc(hwnd, msg, wp, lp);
    }
    if (msg == WM_CAPTURECHANGED || msg == WM_CANCELMODE) {
        HubChromeSetFlag(hwnd, kHubChromeMouseDown, false);
        HubChromeSetPressed(hwnd, false);
        return ::DefSubclassProc(hwnd, msg, wp, lp);
    }
    if (msg == WM_SETFOCUS || msg == WM_KILLFOCUS) {
        if (msg == WM_KILLFOCUS)
            HubChromeSetFlag(hwnd, kHubChromePointerFocus, false);
        HubChromeSetFocus(hwnd, msg == WM_SETFOCUS);
        return ::DefSubclassProc(hwnd, msg, wp, lp);
    }
    if (msg == WM_KEYDOWN || msg == WM_SYSKEYDOWN) {
        // 261229: keyboard input re-enables the focus ring for this control.
        HubChromeClearPointerFocus(hwnd);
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
    HubChromeAttachRoot(ctl);
    const auto finish_install = [&](bool installed, bool toggle) {
        if (installed) {
            HubChromeMotionState& state = HubChromeMotionStateFor(ctl);
            if (toggle) {
                const bool checked =
                    (::SendMessageW(ctl, BM_GETCHECK, 0, 0) & BST_CHECKED) != 0;
                state.check_target = checked ? 1 : 0;
                HubChromeStartTween(state.check, state.check.Value(),
                                    static_cast<float>(state.check_target), 0.0f);
            }
            if (::GetFocus() == ctl) HubChromeSetFocus(ctl, true);
        }
        return installed;
    };
    if (::lstrcmpiW(cls, WC_TABCONTROLW) == 0) {
        HubChromeSizeTabStrip(ctl);
        return finish_install(
            ::SetWindowSubclass(ctl, HubTabStripSubclass, 0, 0) == TRUE, false);
    }
    if (::lstrcmpiW(cls, L"Button") == 0) {
        const LONG type = style & 0x0F;
        if (type == BS_PUSHBUTTON || type == BS_DEFPUSHBUTTON) {
            const DWORD_PTR ref =
                (id == danger_push_id) ? 1
                : (heart_push_id != 0 && id == heart_push_id) ? 2
                                                              : 0;
            return finish_install(
                ::SetWindowSubclass(ctl, ChromePushButtonSubclass, 0, ref) ==
                    TRUE,
                false);
        }
        if (type == BS_AUTOCHECKBOX)
            return finish_install(
                ::SetWindowSubclass(ctl, ChromeToggleSubclass, 0, 0) == TRUE,
                true);
        if (type == BS_AUTORADIOBUTTON)
            return finish_install(
                ::SetWindowSubclass(ctl, ChromeToggleSubclass, 0, 1) == TRUE,
                true);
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
        return finish_install(true, false);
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
    HubChromeDropMotionState(ctl);
    HubChromeDropState(ctl);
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
            HubChromeDropMotionState(child);
            HubChromeDropState(child);
            ::RemoveWindowSubclass(child, ChromeComboSubclass, 0);
        }
        return ::RemoveWindowSubclass(ctl, ChromeComboSubclass, 0) == TRUE;
    }
    return false;
}

} // namespace hubchrome
} // namespace ui
} // namespace emebalachat
