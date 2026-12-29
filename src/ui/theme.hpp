#pragma once
#include <d2d1.h>
#include <dwrite.h>
#include <windows.h>
#include <wrl/client.h>
#include <algorithm>
#include <atomic>
#include <cctype>
#include <cmath>
#include <string>
#include <string_view>

namespace ui {

enum class ThemeId : int {
    Fluent = 0,     // Direction A: Windows 11 Fluent Craft
    Editorial = 1,  // Direction B: Warm Editorial Ink & Paper
    Monolith = 2    // Direction C: Refined Heritage Monolith
};

// 261129_0200 (Proposal B unit 1, theme-diff spec v3 §2.1): hub-only chrome
// style. The settings hub is the one surface that owns its radii and tab
// indicator per theme; the shared D2D radii below (card/control/badge) stay
// untouched because badge/tooltip/about/drag_icon read them (ADR-1).
// `dwm_corner_preference` mirrors DWM_WINDOW_CORNER_PREFERENCE numerically so
// this header keeps no dwmapi dependency (unit 3 passes the value through).
struct ThemeChromeStyle {
    float hub_card_radius;       // A: 10, B: 6, C: 0
    float hub_control_radius;    // A: 5,  B: 2, C: 0
    float hub_tab_radius;        // A: 4,  B: 2, C: 0
    int   dwm_corner_preference; // 2=ROUND, 3=ROUNDSMALL, 1=DONOTROUND
    int   tab_indicator;         // 0=pill bar, 1=bottom underline, 2=top cap+divider
    bool  section_hairline;      // Editorial/Monolith draw the 1px header rule
    float header_point_size;     // A: 9.5, B: 10, C: 8.5
    int   header_weight;         // FW_SEMIBOLD (600) in all three
};
// 261129_0200 fix-r1 (review C8): hub_badge_radius / header_uppercase /
// header_tracking_px were removed - nothing in src/ consumed them (the
// differentiation pins certified rendering no code implemented), GDI cannot
// express letter tracking, and the swatch-chip radius is fixed by the DLU
// chip metric. Header identity rides the point-size/weight pair, which the
// font holder applies.

struct ThemeTokens {
    ThemeId id;
    const char* key;           // "fluent", "editorial", "monolith"
    const wchar_t* display_en; // L"Fluent Craft", L"Warm Editorial", L"Refined Monolith"

    // Surfaces (261129_0200 Proposal B unit 1: v3 palette, theme-diff spec
    // §2.2; 261229_0003 B U1 retuned surface_elevated). Canvas/card/elevated/
    // hover/pressed stay a strictly rising luminance ladder in every theme
    // (press < canvas < ELEVATED < card < hover). The field face is an inset
    // one small step above the page (<= 8% relative luminance on every theme,
    // so a bordered edit/combo/push face never paints a light stripe across
    // the page); the card panel keeps the stronger step above it. The edge is
    // carried by step + border + shadow + top specular.)
    UINT32 surface_canvas;        // A: 0x1C1D21, B: 0x191614, C: 0x0D0D0E
    // 261229 (CEO design feedback): 1.0f in every theme - content surfaces
    // stay fully opaque so text never sits on a translucent layer over the
    // desktop (or a Mica backdrop) beneath.
    float  surface_canvas_alpha;  // A/B/C: 1.00f
    // 261229_0003 B U1: the field face sits within 8% relative luminance of
    // surface_canvas (a subtle inset, never a stripe). Consumers keep their
    // border_strong / border_subtle framing; a container that needs the
    // stronger raised step reads surface_card instead.
    UINT32 surface_elevated;      // A: 0x202127, B: 0x1D1A17, C: 0x101011
    UINT32 surface_card;          // A: 0x22252B, B: 0x221E1B, C: 0x151517
    UINT32 surface_hover;         // A: 0x333843, B: 0x362E29, C: 0x2A2A2E
    UINT32 surface_pressed;       // A: 0x17191D, B: 0x13110F, C: 0x080809

    // Borders & Dividers
    UINT32 border_outer;          // A: 0x0A0B0D, B: 0x080807, C: 0x05070B
    float  border_outer_alpha;    // A: 0.65f,    B: 0.75f,    C: 0.75f
    UINT32 border_inner;          // A: 0xFFFFFF, B: 0xFFFFFF, C: 0xFFFFFF
    float  border_inner_alpha;    // A: 0.08f,    B: 0.06f,    C: 0.07f
    // border_subtle stays an ALPHA token on purpose: GDI has no alpha, so any
    // GDI consumer must composite it with ui::BlendOver() first (hub separator
    // — see spec §2.2). D2D consumers blend it natively.
    UINT32 border_subtle;         // A: 0xFFFFFF, B: 0x403730, C: 0x303036
    float  border_subtle_alpha;   // A: 0.08f,    B: 1.00f,    C: 1.00f
    UINT32 border_hover;          // A: 0x60CDFF, B: 0xFF5500, C: 0xC5A869
    float  border_hover_alpha;    // A: 0.75f,    B: 0.85f,    C: 0.70f

    // Text Hierarchy — usage ladder:
    //   primary / secondary / dim: WCAG AA >= 4.5:1 on canvas (both the
    //     composited-over-black and composited-over-white cases), card,
    //     elevated AND hover (worst case = hover; the 3-theme x 5-surface x
    //     3-text matrix is gated by tests/theme_contrast_tests.inc).
    //   muted: decorative glyphs, large text (>= 18pt or 14pt bold, 3:1) and
    //     disabled-state icons ONLY. Any new muted use needs a review pass.
    UINT32 text_primary;          // A: 0xF3F5F8, B: 0xF5EFE6, C: 0xF1F0EB
    UINT32 text_secondary;        // A: 0xB6BCC7, B: 0xC8BBA9, C: 0xB3B2AC
    UINT32 text_muted;            // A: 0x7D8594, B: 0x877A6C, C: 0x787772
    UINT32 text_dim;              // A: 0x9CA4B3, B: 0xAC9E8E, C: 0x979690 (AA on hover, v3 §2.2)

    // Accents & Semantic States
    UINT32 accent_primary;        // A: 0x60CDFF, B: 0xE27D4B, C: 0xCBB074
    // accent_subtle is a BACKGROUND token (badge / info-fill containers): it
    // carries accent_primary text, gated at >= 4.5:1 against accent_primary.
    UINT32 accent_subtle;         // A: 0x16394D, B: 0x3D2114, C: 0x2C2619
    UINT32 state_ready;           // A: 0x6CCB5F, B: 0x4E9A51, C: 0x4E9F76
    UINT32 state_busy;            // A: 0xFCE100, B: 0xE09F3E, C: 0xD49B4B
    UINT32 state_off;             // A: 0x6E737D, B: 0x6E6B65, C: 0x5F6672
    UINT32 state_danger;          // A: 0xFF99A4, B: 0xD64545, C: 0xC85A53
    UINT32 danger_fill;           // A: 0x3B1A1E, B: 0x3B1A19, C: 0x361719
    UINT32 danger_hover;          // A: 0x522329, B: 0x4E2322, C: 0x4A2023
    UINT32 danger_stroke;         // A: 0xE0564A, B: 0xDC5E53, C: 0xD25C56 (>= 3:1 on card)
    UINT32 danger_ink;            // A: 0xFFD4D8, B: 0xFAD2CE, C: 0xF7D0CD

    // Geometry & Typography — shared D2D surfaces (ADR-1: values frozen; the
    // hub's own radii live in `chrome` below).
    float badge_radius;           // A: 6.0f,  B: 5.0f, C: 7.0f
    float card_radius;            // A: 10.0f, B: 8.0f, C: 10.0f
    float control_radius;         // A: 5.0f,  B: 4.0f, C: 5.0f
    const wchar_t* font_ui;       // L"Segoe UI"
    const wchar_t* font_mono;     // L"Consolas"
    bool use_mono_tags;           // A: false, B: true, C: false

    // 261129_0200 Proposal B unit 1 (theme-diff spec §2.2): tail extension —
    // appended AFTER the six frozen geometry fields above so every existing
    // positional field keeps its index and no consumer breaks.
    UINT32 border_strong;         // A: 0x747C8C, B: 0x827468, C: 0x76767E (>= 3:1 on card/elevated)
    UINT32 accent_ink;            // A: 0x0B141A, B: 0x18100B, C: 0x11100C (ink ON accent_primary)
    UINT32 focus_ring;            // A: 0x7AD7FF, B: 0xF29F70, C: 0xE2C88E (>= 3:1 on card/elevated)
    ThemeChromeStyle chrome;      // hub-only radii / indicator / header style

    // 261227_0001 T2-1G (audit §4.3 item 1): tail extension #2 — semantic
    // states, amber warning family and spacing scale, appended AFTER the
    // frozen chrome tail so every existing positional field keeps its index
    // (tests/theme_contrast_tests.inc gates the frozen prefix by name).
    // state_info / state_bypass are foreground state inks (>= 4.5:1 on card,
    // elevated AND hover in every theme); warning_fill is a container with
    // warning_ink on it (>= 4.5:1); warning_stroke is the >= 3:1 boundary.
    UINT32 state_info;            // A: 0x7FB8FF, B: 0x8CB4DE, C: 0x8FB0D4 (blue)
    UINT32 state_bypass;          // A: 0xA0A7B3, B: 0xA49D92, C: 0x96979F (neutral gray)
    UINT32 warning_fill;          // A: 0x33270F, B: 0x33250F, C: 0x2A200E (amber container)
    UINT32 warning_stroke;        // A: 0xE3A73A, B: 0xD99A35, C: 0xC99A45 (>= 3:1 on card/elevated)
    UINT32 warning_ink;           // A: 0xFFE7A0, B: 0xFBE2B4, C: 0xF4DFB2 (ink ON warning_fill)
    float spacing_xs;             // 4.0f DIP
    float spacing_sm;             // 8.0f DIP
    float spacing_md;             // 12.0f DIP
    float spacing_lg;             // 16.0f DIP
};

inline D2D1_COLOR_F ColorFromHex(UINT32 hex, float alpha = 1.0f) noexcept {
    return D2D1::ColorF(hex, alpha);
}

// 261129_0200 Proposal B unit 1 (theme-diff spec §2.2): GDI has no alpha, so
// every GDI consumer of an alpha token (border_subtle, border_inner,
// border_outer, …) must composite it against the surface it sits on first.
// This is the pure integer twin of the D2D blend: per channel
// round(fg*a + bg*(1-a)) with a clamped to [0,1]. Self-pin: alpha 0 returns
// bg, alpha 1 returns fg, and the Fluent hairline (0xFFFFFF at 0.08 over
// 0x22252B) lands on 0x34363C — the value the v3 spec table names.
inline constexpr UINT32 BlendOver(UINT32 fg_rgb, float alpha, UINT32 bg_rgb) noexcept {
    const float a = (alpha < 0.0f) ? 0.0f : ((alpha > 1.0f) ? 1.0f : alpha);
    auto blend_ch = [a](UINT32 fg, UINT32 bg, int shift) noexcept -> UINT32 {
        const float f = static_cast<float>((fg >> shift) & 0xFFu);
        const float b = static_cast<float>((bg >> shift) & 0xFFu);
        const float v = f * a + b * (1.0f - a);
        return static_cast<UINT32>(v + 0.5f) & 0xFFu;
    };
    return (blend_ch(fg_rgb, bg_rgb, 16) << 16) |
           (blend_ch(fg_rgb, bg_rgb, 8) << 8) |
           blend_ch(fg_rgb, bg_rgb, 0);
}

// 0xRRGGBB (ThemeTokens) -> 0xBBGGRR (COLORREF / GDI). New chrome code uses
// this; the per-dialog HubGdiColor/EhsGdiColor twins predate it and stay.
inline constexpr COLORREF GdiOf(UINT32 rgb) noexcept {
    return static_cast<COLORREF>(((rgb & 0xFF0000u) >> 16) |
                                 (rgb & 0x00FF00u) |
                                 ((rgb & 0x0000FFu) << 16));
}

inline ThemeId ParseThemeId(std::string_view key) noexcept {
    while (!key.empty() && (key.front() == ' ' || key.front() == '\t' || key.front() == '\r' || key.front() == '\n')) {
        key.remove_prefix(1);
    }
    while (!key.empty() && (key.back() == ' ' || key.back() == '\t' || key.back() == '\r' || key.back() == '\n')) {
        key.remove_suffix(1);
    }
    auto iequals = [](std::string_view a, std::string_view b) noexcept {
        if (a.size() != b.size()) return false;
        for (size_t i = 0; i < a.size(); ++i) {
            const char ca = (a[i] >= 'A' && a[i] <= 'Z') ? static_cast<char>(a[i] - 'A' + 'a') : a[i];
            const char cb = (b[i] >= 'A' && b[i] <= 'Z') ? static_cast<char>(b[i] - 'A' + 'a') : b[i];
            if (ca != cb) return false;
        }
        return true;
    };
    if (iequals(key, "editorial") || iequals(key, "b")) {
        return ThemeId::Editorial;
    }
    if (iequals(key, "monolith") || iequals(key, "c")) {
        return ThemeId::Monolith;
    }
    return ThemeId::Fluent;
}

inline const char* ThemeIdToKey(ThemeId id) noexcept {
    switch (id) {
        case ThemeId::Editorial: return "editorial";
        case ThemeId::Monolith:  return "monolith";
        case ThemeId::Fluent:
        default:                 return "fluent";
    }
}

inline const ThemeTokens& GetThemeTokens(ThemeId id) noexcept {
    static constexpr ThemeTokens kFluent = {
        ThemeId::Fluent,
        "fluent",
        L"Fluent Craft",
        // Surfaces (261129_0200 unit 1, v3 §2.2; 261229 opaque canvas alpha;
        // 261229_0003 B U1 field-face clamp)
        0x1C1D21, 1.00f,
        0x202127,
        0x22252B,
        0x333843,
        0x17191D,
        // Borders & Dividers
        0x0A0B0D, 0.65f,
        0xFFFFFF, 0.08f,
        0xFFFFFF, 0.08f,
        0x60CDFF, 0.75f,
        // Text Hierarchy
        0xF3F5F8,
        0xB6BCC7,
        0x7D8594,
        0x9CA4B3,
        // Accents & Semantic States
        0x60CDFF,
        0x16394D,
        0x6CCB5F,
        0xFCE100,
        0x6E737D,
        0xFF99A4,
        0x3B1A1E,
        0x522329,
        0xE0564A,
        0xFFD4D8,
        // Geometry & Typography (shared D2D radii frozen, ADR-1)
        6.0f, 10.0f, 5.0f,
        L"Segoe UI",
        L"Consolas",
        false,
        // Hub chrome tokens (v3 §2.2) + hub-only ThemeChromeStyle (v3 §2.1)
        0x747C8C,
        0x0B141A,
        0x7AD7FF,
        {10.0f, 5.0f, 4.0f, 2, 0, false, 9.5f, 600},
        // T2-1G tail: state_info, state_bypass, warning_fill/stroke/ink, spacings
        0x7FB8FF, 0xA0A7B3, 0x33270F, 0xE3A73A, 0xFFE7A0,
        4.0f, 8.0f, 12.0f, 16.0f
    };

    static constexpr ThemeTokens kEditorial = {
        ThemeId::Editorial,
        "editorial",
        L"Warm Editorial",
        // Surfaces (261129_0200 unit 1, v3 §2.2; 261229 opaque canvas alpha;
        // 261229_0003 B U1 field-face clamp)
        0x191614, 1.00f,
        0x1D1A17,
        0x221E1B,
        0x362E29,
        0x13110F,
        // Borders & Dividers
        0x080807, 0.75f,
        0xFFFFFF, 0.06f,
        0x403730, 1.00f,
        0xFF5500, 0.85f,
        // Text Hierarchy
        0xF5EFE6,
        0xC8BBA9,
        0x877A6C,
        0xAC9E8E,
        // Accents & Semantic States
        0xE27D4B,
        0x3D2114,
        0x4E9A51,
        0xE09F3E,
        0x6E6B65,
        0xD64545,
        0x3B1A19,
        0x4E2322,
        0xDC5E53,
        0xFAD2CE,
        // Geometry & Typography (shared D2D radii frozen, ADR-1)
        5.0f, 8.0f, 4.0f,
        L"Segoe UI",
        L"Consolas",
        true,
        // Hub chrome tokens (v3 §2.2) + hub-only ThemeChromeStyle (v3 §2.1)
        0x827468,
        0x18100B,
        0xF29F70,
        {6.0f, 2.0f, 2.0f, 3, 1, true, 10.0f, 600},
        // T2-1G tail: state_info, state_bypass, warning_fill/stroke/ink, spacings
        0x8CB4DE, 0xA49D92, 0x33250F, 0xD99A35, 0xFBE2B4,
        4.0f, 8.0f, 12.0f, 16.0f
    };

    static constexpr ThemeTokens kMonolith = {
        ThemeId::Monolith,
        "monolith",
        L"Refined Monolith",
        // Surfaces (261129_0200 unit 1, v3 §2.2 — the lapis navy is gone;
        // 261229 opaque canvas alpha; 261229_0003 B U1 field-face clamp)
        0x0D0D0E, 1.00f,
        0x101011,
        0x151517,
        0x2A2A2E,
        0x080809,
        // Borders & Dividers
        0x05070B, 0.75f,
        0xFFFFFF, 0.07f,
        0x303036, 1.00f,
        0xC5A869, 0.70f,
        // Text Hierarchy
        0xF1F0EB,
        0xB3B2AC,
        0x787772,
        0x979690,
        // Accents & Semantic States
        0xCBB074,
        0x2C2619,
        0x4E9F76,
        0xD49B4B,
        0x5F6672,
        0xC85A53,
        0x361719,
        0x4A2023,
        0xD25C56,
        0xF7D0CD,
        // Geometry & Typography (shared D2D radii frozen, ADR-1)
        7.0f, 10.0f, 5.0f,
        L"Segoe UI",
        L"Consolas",
        false,
        // Hub chrome tokens (v3 §2.2) + hub-only ThemeChromeStyle (v3 §2.1)
        0x76767E,
        0x11100C,
        0xE2C88E,
        {0.0f, 0.0f, 0.0f, 1, 2, true, 8.5f, 600},
        // T2-1G tail: state_info, state_bypass, warning_fill/stroke/ink, spacings
        0x8FB0D4, 0x96979F, 0x2A200E, 0xC99A45, 0xF4DFB2,
        4.0f, 8.0f, 12.0f, 16.0f
    };

    switch (id) {
        case ThemeId::Editorial: return kEditorial;
        case ThemeId::Monolith:  return kMonolith;
        case ThemeId::Fluent:
        default:                 return kFluent;
    }
}

inline const ThemeTokens& GetThemeTokens(std::string_view key) noexcept {
    return GetThemeTokens(ParseThemeId(key));
}

namespace detail {
inline std::atomic<int>& ActiveThemeIdStorage() noexcept {
    static std::atomic<int> s_id{static_cast<int>(ThemeId::Fluent)};
    return s_id;
}
} // namespace detail

inline ThemeId GetActiveThemeId() noexcept {
    const int raw = detail::ActiveThemeIdStorage().load(std::memory_order_relaxed);
    if (raw == static_cast<int>(ThemeId::Editorial)) return ThemeId::Editorial;
    if (raw == static_cast<int>(ThemeId::Monolith))  return ThemeId::Monolith;
    return ThemeId::Fluent;
}

inline const ThemeTokens& GetActiveTheme() noexcept {
    return GetThemeTokens(GetActiveThemeId());
}

inline void SetActiveTheme(ThemeId id) noexcept {
    detail::ActiveThemeIdStorage().store(static_cast<int>(id), std::memory_order_relaxed);
}

inline void SetActiveTheme(std::string_view key) noexcept {
    SetActiveTheme(ParseThemeId(key));
}

// 261227_0001 T2-1G (audit §4.3 item 1 / P2-08): snaps a stroke's half-width
// onto the physical pixel grid: offset = 0.5 * round(dip * dpi / 96) / (dpi / 96),
// where `dip` is the stroke width in DIP (1.0 for the card border) and the
// result is the snapped half-width in DIP. In device pixels the half-width is
// 0.5 * round(width_dip * dpi / 96), i.e. half of the rounded physical stroke
// width: a 1 DIP border becomes 1 / 1 / 2 / 2 / 2 px at 100 / 125 / 150 / 175 /
// 200% DPI, and with the outer edge on an integer pixel boundary the stroke
// centre lands on a pixel centre (odd width) or a pixel boundary (even width),
// so the stroke covers whole pixel rows and stays razor-sharp. A non-positive
// or NaN dpi falls back to 96 DPI; NaN dip propagates (callers reject it).
inline float SnapStrokeHalfDip(float dip, float dpi) noexcept {
    const float scale = (dpi > 0.0f) ? (dpi / 96.0f) : 1.0f;
    if (!(scale > 0.0f)) return dip;
    return 0.5f * std::round(dip * scale) / scale;
}

inline void DrawElevatedCard(ID2D1RenderTarget* rt,
                             const D2D1_RECT_F& card_rect,
                             float radius_dip,
                             float scale,
                             const ThemeTokens& t,
                             float master_alpha = 1.0f,
                             float shadow_pad_dip = 0.0f) noexcept {
    if (!rt || master_alpha <= 0.0f) return;

    const float s = (scale > 0.0f) ? scale : 1.0f;
    const float r = (std::max)(0.0f, radius_dip * s);

    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> brush;
    if (FAILED(rt->CreateSolidColorBrush(D2D1::ColorF(0, 0, 0, 1.0f), &brush)) || !brush) {
        return;
    }

    // Optional two-family outer shadow when shadow_pad_dip > 0.0f. 261227_0001
    // T2-1G (audit §4.3 item 1): the wide soft key drop shadow (expand =
    // 0.85 * pad, offset_y = 2.0 DIP) is separated from the tight ambient
    // occlusion pass (expand = 0.18 * pad, offset_y = 0.5 DIP) so the contact
    // edge reads darker than the cast shadow. `oy` stays clamped to the
    // reserved pad so the halo never clips at the layered-window edge.
    if (shadow_pad_dip > 0.0f) {
        const float max_expand = shadow_pad_dip * s;
        struct ShadowLayer {
            float expand_ratio;
            float offset_y_dip;
            float alpha;
        };
        constexpr ShadowLayer kLayers[2] = {
            { 0.85f, 2.0f, 0.10f },  // key drop shadow (soft)
            { 0.18f, 0.5f, 0.16f },  // ambient occlusion (tight)
        };
        for (const auto& layer : kLayers) {
            const float exp = max_expand * layer.expand_ratio;
            const float oy  = (std::min)(layer.offset_y_dip * s, max_expand - exp);
            const D2D1_RECT_F sr = D2D1::RectF(
                card_rect.left   - exp,
                card_rect.top    - exp + oy,
                card_rect.right  + exp,
                card_rect.bottom + exp + oy
            );
            brush->SetColor(ColorFromHex(t.border_outer, layer.alpha * master_alpha));
            rt->FillRoundedRectangle(D2D1::RoundedRect(sr, r + exp, r + exp), brush.Get());
        }
    }

    // 1. Fill card_rect with surface_canvas. 261128_0001 (designer-report.md §3):
    //    subtle vertical micro-gradient, top at +3% luminance -> base at bottom,
    //    flat-fill fallback when the gradient brush cannot be created. 261229:
    //    the base fill is opaque in every theme (surface_canvas_alpha == 1.0),
    //    so card text never blends over the desktop beneath.
    const D2D1_ROUNDED_RECT rr = D2D1::RoundedRect(card_rect, r, r);
    const D2D1_COLOR_F base_fill = ColorFromHex(t.surface_canvas, t.surface_canvas_alpha * master_alpha);
    bool filled = false;
    if (card_rect.bottom > card_rect.top) {
        const auto lift3 = [](float c) noexcept { return (std::min)(1.0f, c * 1.03f); };
        const D2D1_COLOR_F top_fill = D2D1::ColorF(lift3(base_fill.r), lift3(base_fill.g), lift3(base_fill.b), base_fill.a);
        const D2D1_GRADIENT_STOP stops[2] = {
            { 0.0f, top_fill },
            { 1.0f, base_fill },
        };
        Microsoft::WRL::ComPtr<ID2D1GradientStopCollection> stop_collection;
        Microsoft::WRL::ComPtr<ID2D1LinearGradientBrush> grad_brush;
        if (SUCCEEDED(rt->CreateGradientStopCollection(stops, 2, &stop_collection)) && stop_collection &&
            SUCCEEDED(rt->CreateLinearGradientBrush(
                D2D1::LinearGradientBrushProperties(
                    D2D1::Point2F(card_rect.left, card_rect.top),
                    D2D1::Point2F(card_rect.left, card_rect.bottom)),
                stop_collection.Get(), &grad_brush)) && grad_brush) {
            rt->FillRoundedRectangle(rr, grad_brush.Get());
            filled = true;
        }
    }
    if (!filled) {
        brush->SetColor(base_fill);
        rt->FillRoundedRectangle(rr, brush.Get());
    }

    // 2. Inset 1.0f * scale rounded bezel with border_inner (replaces flat DrawLine top rim).
    const float inset = 1.0f * s;
    if ((card_rect.right - card_rect.left) > inset * 2.0f &&
        (card_rect.bottom - card_rect.top) > inset * 2.0f) {
        const D2D1_RECT_F inner_rect = D2D1::RectF(
            card_rect.left   + inset,
            card_rect.top    + inset,
            card_rect.right  - inset,
            card_rect.bottom - inset
        );
        const float inner_r = (std::max)(0.0f, r - inset);
        brush->SetColor(ColorFromHex(t.border_inner, t.border_inner_alpha * master_alpha));
        rt->DrawRoundedRectangle(D2D1::RoundedRect(inner_rect, inner_r, inner_r), brush.Get(), inset);

        // 2b. 261227_0001 T2-1G (audit §4.3 item 1): the 261128_0001 top
        //     specular was a 1px DrawLine laid on the bezel's own top stroke
        //     (border_inner_alpha + 0.02 over border_inner_alpha -> double
        //     blend). Replaced by a soft top-centre elliptical highlight:
        //     peak border_inner_alpha + 0.02 (Fluent lands on the specced
        //     0.10) at the bezel's lower edge, fading to zero over 1.5 DIP
        //     downward and horizontally at 0.8x the straight top half-width
        //     (zero well before the corner arcs), and clipped at the bezel's
        //     lower edge so it never paints over the bezel stroke.
        const float mid_x = (card_rect.left + card_rect.right) * 0.5f;
        const float bezel_bottom = inner_rect.top + inset * 0.5f;
        const float straight_half =
            (std::max)(0.0f, (inner_rect.right - inner_rect.left) * 0.5f - inner_r);
        const float glow_rx = straight_half * 0.80f;
        const float glow_ry = inset * 1.5f;
        if (glow_rx > 0.0f && glow_ry > 0.0f) {
            const D2D1_GRADIENT_STOP glow_stops[2] = {
                { 0.0f, ColorFromHex(t.border_inner, (t.border_inner_alpha + 0.02f) * master_alpha) },
                { 1.0f, ColorFromHex(t.border_inner, 0.0f) },
            };
            Microsoft::WRL::ComPtr<ID2D1GradientStopCollection> glow_collection;
            Microsoft::WRL::ComPtr<ID2D1RadialGradientBrush> glow_brush;
            if (SUCCEEDED(rt->CreateGradientStopCollection(glow_stops, 2, &glow_collection)) &&
                glow_collection &&
                SUCCEEDED(rt->CreateRadialGradientBrush(
                    D2D1::RadialGradientBrushProperties(
                        D2D1::Point2F(mid_x, bezel_bottom),
                        D2D1::Point2F(0.0f, 0.0f),
                        glow_rx, glow_ry),
                    glow_collection.Get(), &glow_brush)) && glow_brush) {
                rt->PushAxisAlignedClip(
                    D2D1::RectF(card_rect.left, bezel_bottom, card_rect.right, card_rect.bottom),
                    D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
                rt->FillRoundedRectangle(rr, glow_brush.Get());
                rt->PopAxisAlignedClip();
            }
        }
    }

    // 3. Stroke card_rect with border_outer. 261227_0001 T2-1G (audit §4.3
    //    item 1): the borders are snapped to the physical pixel grid with
    //    SnapStrokeHalfDip (stroke width 1.0 * scale DIP -> 1 / 1 / 2 / 2 / 2
    //    px at 100 / 125 / 150 / 175 / 200% DPI), so the stroke covers whole
    //    pixel rows instead of being subpixel-blurred across two columns. The
    //    outer edge stays where the caller authored it: border_grow shifts the
    //    stroke rect by the difference between the old 0.5*scale half-width
    //    and the snapped one (0 at 96 DPI, so the 100% render is unchanged).
    float dpi_x = 96.0f;
    float dpi_y = 96.0f;
    rt->GetDpi(&dpi_x, &dpi_y);
    const float dpi = (dpi_x > 0.0f) ? dpi_x : 96.0f;
    const float px_per_dip = dpi / 96.0f;
    float border_half = SnapStrokeHalfDip(1.0f * s, dpi);
    const float hairline_half = 0.5f / px_per_dip;
    if (!(border_half >= hairline_half)) border_half = hairline_half;
    const float border_w = border_half * 2.0f;
    const float border_grow = 0.5f * s - border_half;
    const D2D1_RECT_F border_rect = D2D1::RectF(
        card_rect.left   - border_grow,
        card_rect.top    - border_grow,
        card_rect.right  + border_grow,
        card_rect.bottom + border_grow
    );
    const float border_r = (std::max)(0.0f, r + border_grow);
    brush->SetColor(ColorFromHex(t.border_outer, t.border_outer_alpha * master_alpha));
    rt->DrawRoundedRectangle(D2D1::RoundedRect(border_rect, border_r, border_r), brush.Get(), border_w);
}

inline void DrawCopyIcon(ID2D1RenderTarget* rt,
                         const D2D1_RECT_F& bounds,
                         ID2D1Brush* brush,
                         float stroke_width) noexcept {
    if (!rt || !brush) return;
    const float w = bounds.right - bounds.left;
    const float h = bounds.bottom - bounds.top;
    if (w <= 0.0f || h <= 0.0f) return;

    const float sw = (stroke_width > 0.0f) ? stroke_width : 1.5f;
    const float r  = (std::max)(1.0f, (std::min)(w, h) * 0.10f);

    // Front sheet (lower-right rounded rectangle).
    const D2D1_RECT_F front = D2D1::RectF(
        bounds.left  + w * 0.28f,
        bounds.top   + h * 0.28f,
        bounds.right - w * 0.10f,
        bounds.bottom - h * 0.10f
    );
    rt->DrawRoundedRectangle(D2D1::RoundedRect(front, r, r), brush, sw);

    // Back sheet (upper-left peek without crossing the front sheet interior).
    const float back_left   = bounds.left + w * 0.10f;
    const float back_top    = bounds.top  + h * 0.10f;
    const float back_right  = bounds.right - w * 0.28f;
    const float back_bottom = bounds.bottom - h * 0.28f;

    Microsoft::WRL::ComPtr<ID2D1Factory> factory;
    rt->GetFactory(&factory);
    Microsoft::WRL::ComPtr<ID2D1PathGeometry> path;
    if (factory && SUCCEEDED(factory->CreatePathGeometry(&path)) && path) {
        Microsoft::WRL::ComPtr<ID2D1GeometrySink> sink;
        if (SUCCEEDED(path->Open(&sink)) && sink) {
            sink->BeginFigure(D2D1::Point2F(back_left, back_bottom), D2D1_FIGURE_BEGIN_HOLLOW);
            sink->AddLine(D2D1::Point2F(back_left, back_top));
            sink->AddLine(D2D1::Point2F(back_right, back_top));
            sink->EndFigure(D2D1_FIGURE_END_OPEN);
            if (SUCCEEDED(sink->Close())) {
                rt->DrawGeometry(path.Get(), brush, sw);
                return;
            }
        }
    }

    rt->DrawLine(D2D1::Point2F(back_left, back_bottom), D2D1::Point2F(back_left, back_top), brush, sw);
    rt->DrawLine(D2D1::Point2F(back_left, back_top), D2D1::Point2F(back_right, back_top), brush, sw);
}

inline void DrawCheckIcon(ID2D1RenderTarget* rt,
                          const D2D1_RECT_F& bounds,
                          ID2D1Brush* brush,
                          float stroke_width) noexcept {
    if (!rt || !brush) return;
    const float w = bounds.right - bounds.left;
    const float h = bounds.bottom - bounds.top;
    if (w <= 0.0f || h <= 0.0f) return;

    const float sw = (stroke_width > 0.0f) ? stroke_width : 1.5f;
    const D2D1_POINT_2F p0 = D2D1::Point2F(bounds.left + w * 0.16f, bounds.top + h * 0.52f);
    const D2D1_POINT_2F p1 = D2D1::Point2F(bounds.left + w * 0.42f, bounds.top + h * 0.78f);
    const D2D1_POINT_2F p2 = D2D1::Point2F(bounds.left + w * 0.85f, bounds.top + h * 0.24f);

    Microsoft::WRL::ComPtr<ID2D1Factory> factory;
    rt->GetFactory(&factory);
    Microsoft::WRL::ComPtr<ID2D1PathGeometry> path;
    if (factory && SUCCEEDED(factory->CreatePathGeometry(&path)) && path) {
        Microsoft::WRL::ComPtr<ID2D1GeometrySink> sink;
        if (SUCCEEDED(path->Open(&sink)) && sink) {
            sink->BeginFigure(p0, D2D1_FIGURE_BEGIN_HOLLOW);
            sink->AddLine(p1);
            sink->AddLine(p2);
            sink->EndFigure(D2D1_FIGURE_END_OPEN);
            if (SUCCEEDED(sink->Close())) {
                rt->DrawGeometry(path.Get(), brush, sw);
                return;
            }
        }
    }

    rt->DrawLine(p0, p1, brush, sw);
    rt->DrawLine(p1, p2, brush, sw);
}

inline void DrawSpeakerIcon(ID2D1RenderTarget* rt,
                            const D2D1_RECT_F& bounds,
                            ID2D1Brush* brush,
                            float stroke_width,
                            bool active_waves = true) noexcept {
    if (!rt || !brush) return;
    const float w = bounds.right - bounds.left;
    const float h = bounds.bottom - bounds.top;
    if (w <= 0.0f || h <= 0.0f) return;

    const float sw = (stroke_width > 0.0f) ? stroke_width : 1.5f;

    // Speaker cone vertices.
    const D2D1_POINT_2F c0 = D2D1::Point2F(bounds.left + w * 0.12f, bounds.top + h * 0.38f);
    const D2D1_POINT_2F c1 = D2D1::Point2F(bounds.left + w * 0.28f, bounds.top + h * 0.38f);
    const D2D1_POINT_2F c2 = D2D1::Point2F(bounds.left + w * 0.50f, bounds.top + h * 0.20f);
    const D2D1_POINT_2F c3 = D2D1::Point2F(bounds.left + w * 0.50f, bounds.top + h * 0.80f);
    const D2D1_POINT_2F c4 = D2D1::Point2F(bounds.left + w * 0.28f, bounds.top + h * 0.62f);
    const D2D1_POINT_2F c5 = D2D1::Point2F(bounds.left + w * 0.12f, bounds.top + h * 0.62f);

    Microsoft::WRL::ComPtr<ID2D1Factory> factory;
    rt->GetFactory(&factory);
    Microsoft::WRL::ComPtr<ID2D1PathGeometry> path;
    if (factory && SUCCEEDED(factory->CreatePathGeometry(&path)) && path) {
        Microsoft::WRL::ComPtr<ID2D1GeometrySink> sink;
        if (SUCCEEDED(path->Open(&sink)) && sink) {
            sink->BeginFigure(c0, D2D1_FIGURE_BEGIN_HOLLOW);
            sink->AddLine(c1);
            sink->AddLine(c2);
            sink->AddLine(c3);
            sink->AddLine(c4);
            sink->AddLine(c5);
            sink->EndFigure(D2D1_FIGURE_END_CLOSED);

            // Inner acoustic wave arc.
            const D2D1_POINT_2F w1_start = D2D1::Point2F(bounds.left + w * 0.64f, bounds.top + h * 0.34f);
            const D2D1_POINT_2F w1_end   = D2D1::Point2F(bounds.left + w * 0.64f, bounds.top + h * 0.66f);
            sink->BeginFigure(w1_start, D2D1_FIGURE_BEGIN_HOLLOW);
            sink->AddArc(D2D1::ArcSegment(
                w1_end,
                D2D1::SizeF(w * 0.18f, h * 0.22f),
                0.0f,
                D2D1_SWEEP_DIRECTION_CLOCKWISE,
                D2D1_ARC_SIZE_SMALL
            ));
            sink->EndFigure(D2D1_FIGURE_END_OPEN);

            if (active_waves) {
                const D2D1_POINT_2F w2_start = D2D1::Point2F(bounds.left + w * 0.76f, bounds.top + h * 0.22f);
                const D2D1_POINT_2F w2_end   = D2D1::Point2F(bounds.left + w * 0.76f, bounds.top + h * 0.78f);
                sink->BeginFigure(w2_start, D2D1_FIGURE_BEGIN_HOLLOW);
                sink->AddArc(D2D1::ArcSegment(
                    w2_end,
                    D2D1::SizeF(w * 0.28f, h * 0.34f),
                    0.0f,
                    D2D1_SWEEP_DIRECTION_CLOCKWISE,
                    D2D1_ARC_SIZE_SMALL
                ));
                sink->EndFigure(D2D1_FIGURE_END_OPEN);
            }

            if (SUCCEEDED(sink->Close())) {
                rt->DrawGeometry(path.Get(), brush, sw);
                return;
            }
        }
    }

    rt->DrawLine(c0, c1, brush, sw);
    rt->DrawLine(c1, c2, brush, sw);
    rt->DrawLine(c2, c3, brush, sw);
    rt->DrawLine(c3, c4, brush, sw);
    rt->DrawLine(c4, c5, brush, sw);
    rt->DrawLine(c5, c0, brush, sw);
}

inline void DrawSwapIcon(ID2D1RenderTarget* rt,
                         const D2D1_RECT_F& bounds,
                         ID2D1Brush* brush,
                         float stroke_width) noexcept {
    if (!rt || !brush) return;
    const float w = bounds.right - bounds.left;
    const float h = bounds.bottom - bounds.top;
    if (w <= 0.0f || h <= 0.0f) return;

    const float sw = (stroke_width > 0.0f) ? stroke_width : 1.5f;
    const float x_left  = bounds.left  + w * 0.15f;
    const float x_right = bounds.right - w * 0.15f;
    const float y_top   = bounds.top   + h * 0.34f;
    const float y_bot   = bounds.top   + h * 0.66f;
    const float head_dx = w * 0.18f;
    const float head_dy = h * 0.16f;

    // Top arrow pointing right.
    rt->DrawLine(D2D1::Point2F(x_left, y_top), D2D1::Point2F(x_right, y_top), brush, sw);
    rt->DrawLine(D2D1::Point2F(x_right - head_dx, y_top - head_dy), D2D1::Point2F(x_right, y_top), brush, sw);
    rt->DrawLine(D2D1::Point2F(x_right - head_dx, y_top + head_dy), D2D1::Point2F(x_right, y_top), brush, sw);

    // Bottom arrow pointing left.
    rt->DrawLine(D2D1::Point2F(x_right, y_bot), D2D1::Point2F(x_left, y_bot), brush, sw);
    rt->DrawLine(D2D1::Point2F(x_left + head_dx, y_bot - head_dy), D2D1::Point2F(x_left, y_bot), brush, sw);
    rt->DrawLine(D2D1::Point2F(x_left + head_dx, y_bot + head_dy), D2D1::Point2F(x_left, y_bot), brush, sw);
}

} // namespace ui

namespace emebalachat::ui {
using ::ui::ThemeId;
using ::ui::ThemeTokens;
using ::ui::ThemeChromeStyle;
using ::ui::ColorFromHex;
using ::ui::BlendOver;
using ::ui::GdiOf;
using ::ui::ParseThemeId;
using ::ui::ThemeIdToKey;
using ::ui::GetThemeTokens;
using ::ui::GetActiveThemeId;
using ::ui::GetActiveTheme;
using ::ui::SetActiveTheme;
using ::ui::SnapStrokeHalfDip;
using ::ui::DrawElevatedCard;
using ::ui::DrawCopyIcon;
using ::ui::DrawCheckIcon;
using ::ui::DrawSpeakerIcon;
using ::ui::DrawSwapIcon;
} // namespace emebalachat::ui
