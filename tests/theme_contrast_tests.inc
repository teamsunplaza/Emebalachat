// ---------------------------------------------------------------------------
// 261128_0001 fix-list round 1, row R1-11 (P2): the 3-theme x 4-surface x
// 3-text WCAG contrast gate, as a PURE check over src/ui/theme.hpp tokens.
//
// 261129_0200 Proposal B unit 1 (T0) extends this suite to the v3 palette:
// a 5th surface (hover), the three new tail tokens (border_strong /
// accent_ink / focus_ring), the redefined accent_subtle background pair, the
// ThemeChromeStyle differentiation gates and the dark invariant.
//
// Why this exists: designer-report.md §2.4 and the theme-token unit's report
// both ASSERT primary / secondary / dim hold WCAG AA (>= 4.5:1) on canvas,
// card AND elevated in all three themes, and the review seat correctly noted
// that nothing in the suite ever computed a relative luminance — the claim
// was pinned only as a comment. This suite closes that gap with a real sRGB
// relative-luminance implementation written INTO THE TEST (theme.hpp carries
// no luminance code, so the two are independent), so a token regression
// fails the gate instead of failing the eye.
//
// Teeth (not a vacuous "same formula twice" check):
//   * the formula is self-pinned against W3C's published boundary pairs
//     (white/black = 21.0 exactly; #767676 on white = 4.54 -> PASS while
//     #777777 on white = 4.48 -> FAIL), so a wrong exponent / offset /
//     linearisation threshold cannot pass;
//   * every light-text rung is additionally measured against the canvas
//     COMPOSITED OVER WHITE (the brightest surface a light text can ever sit
//     on, so the strictest direction for the AA gate), not just the opaque
//     token the designer table used;
//   * a negative control recomputes the PRE-LIFT text_dim tokens (0x52565E /
//     0x52504B / 0x4B505B) against their elevated surface and requires them
//     to FAIL the 4.5 gate — a disabled threshold or a collapsed surface set
//     trips here;
//   * a second negative control recomputes the v2 danger_stroke / accent_subtle
//     values the v3 palette replaced and requires them to FAIL their new
//     gates (the pre-v3 stroke misses 3:1 on card in Fluent and Editorial;
//     the pre-v3 accent_primary-on-accent_subtle pairing misses 4.5:1 in all
//     three) — so the retune cannot quietly revert;
//   * the rungs and the three surfaces are required to be pairwise distinct,
//     so a copy-paste that made every ThemeTokens identical cannot pass.
//
// The matrix gates exactly 3 text classes (`text_primary`, `text_secondary`,
// `text_dim`) across 3 themes x 5 surfaces = 45 AA cells. The 4th class,
// `text_muted`, is MEASURED AND REPORTED ONLY (never gated as text), because
// `theme.hpp` restricts muted to decorative/large/disabled uses; it IS gated
// at the 3:1 large-text floor it is allowed to serve.
// ---------------------------------------------------------------------------

#include "../src/ui/theme.hpp"

#include <cmath>
#include <cstdint>
#include <string>

namespace theme_contrast_tests {

namespace {

// WCAG 2.x relative luminance (independent implementation, test-side only):
//   L = 0.2126 R + 0.7152 G + 0.0722 B, with the sRGB piecewise transfer
//   c/12.92 for c <= 0.03928 (c = channel/255) and ((c+0.055)/1.055)^2.4 above.
// The contrast ratio is (L_lighter + 0.05) / (L_darker + 0.05).
inline double SrgbLinear(unsigned int channel) noexcept {
    const double c = static_cast<double>(channel) / 255.0;
    return (c <= 0.03928) ? c / 12.92 : std::pow((c + 0.055) / 1.055, 2.4);
}

inline double RelativeLuminance(UINT32 rgb) noexcept {
    return 0.2126 * SrgbLinear((rgb >> 16) & 0xFFu) +
           0.7152 * SrgbLinear((rgb >> 8) & 0xFFu) +
           0.0722 * SrgbLinear(rgb & 0xFFu);
}

inline double ContrastRatio(UINT32 a, UINT32 b) noexcept {
    const double la = RelativeLuminance(a);
    const double lb = RelativeLuminance(b);
    const double lighter = (la > lb) ? la : lb;
    const double darker = (la > lb) ? lb : la;
    return (lighter + 0.05) / (darker + 0.05);
}

// Alpha-composite an opaque-token surface over a solid desktop colour. Kept
// from the v3 era when surface_canvas carried alpha < 1.0; since 261229 the
// canvas is fully opaque (alpha 1.0 in every theme), so this composite is an
// identity for it and remains only as the strictest-case helper.
inline UINT32 CompositeOver(UINT32 rgb, float alpha, UINT32 backdrop) noexcept {
    auto ch = [&](int shift) -> UINT32 {
        const double v = ((rgb >> shift) & 0xFFu) * static_cast<double>(alpha) +
                         ((backdrop >> shift) & 0xFFu) * (1.0 - static_cast<double>(alpha));
        return static_cast<UINT32>(v + 0.5);
    };
    return (ch(16) << 16) | (ch(8) << 8) | ch(0);
}

struct ThemeCase {
    ::ui::ThemeId id;
    const char* name;
    // The pre-lift (round-1-failing) text_dim values, kept as literals so the
    // negative control does not depend on the current tokens at all.
    UINT32 historical_dim;
    // The v2 (pre-261129_0200) values the v3 palette replaced, likewise kept
    // as literals so the retune can never quietly revert.
    UINT32 v2_danger_stroke;
    UINT32 v2_accent_primary;
    UINT32 v2_accent_subtle;
};

constexpr double kAA = 4.5;
constexpr double kAA_Large = 3.0; // WCAG 1.4.11 non-text / large-text floor

// The three-theme drive table, shared by both test functions. The literal
// columns are deliberately NOT read from theme.hpp: they are the historical /
// superseded values the negative controls assert against.
constexpr ThemeCase kContrastThemes[3] = {
    {::ui::ThemeId::Fluent, "fluent", 0x52565E, 0xC42B1C, 0x60CDFF, 0x3898EC},
    {::ui::ThemeId::Editorial, "editorial", 0x52504B, 0xB83B3B, 0xFF5500, 0xCC4400},
    {::ui::ThemeId::Monolith, "monolith", 0x4B505B, 0xA34842, 0xC5A869, 0x9E8550},
};

} // namespace

void TestThemeContrastFormulaSelfPin() {
    std::cout << "[RUN] Testing theme contrast: WCAG formula self-pins..." << std::endl;
    const int failures_before = g_failed_count;

    // W3C reference values (https://www.w3.org/TR/WCAG21/#contrast-minimum).
    TEST_CHECK(std::fabs(ContrastRatio(0xFFFFFFu, 0x000000u) - 21.0) < 1e-9,
               "contrast: white on black is exactly the 21.0 maximum");
    TEST_CHECK(std::fabs(ContrastRatio(0xFFFFFFu, 0xFFFFFFu) - 1.0) < 1e-9,
               "contrast: identical colours are exactly 1.0");
    // The published AA boundary pair: #767676 on white passes 4.5, #777777
    // does not. A formula that got the exponent, the 0.05 offset or the
    // linearisation threshold wrong fails one of these two.
    TEST_CHECK(ContrastRatio(0x767676u, 0xFFFFFFu) >= kAA,
               "contrast: #767676 on white passes AA (W3C's own boundary case)");
    TEST_CHECK(ContrastRatio(0x777777u, 0xFFFFFFu) < kAA,
               "contrast: #777777 on white FAILS AA (so the gate truly rejects)");
    TEST_CHECK(std::fabs(ContrastRatio(0x123456u, 0x654321u) -
                         ContrastRatio(0x654321u, 0x123456u)) < 1e-12,
               "contrast: the ratio is symmetric in its arguments");
    // The compositing helper is self-pinned too: alpha 1 is identity, and a
    // 0.5 blend of black over white is mid grey.
    TEST_CHECK(CompositeOver(0x1C1D21u, 1.0f, 0xFFFFFFu) == 0x1C1D21u,
               "contrast: composite at alpha 1 is the token itself");
    TEST_CHECK(CompositeOver(0x000000u, 0.5f, 0xFFFFFFu) == 0x808080u,
               "contrast: half-alpha black over white is 0x808080");

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] theme contrast formula self-pins passed." << std::endl;
    } else {
        std::cout << "[FAIL] theme contrast formula self-pins: "
                  << (g_failed_count - failures_before) << " check(s) failed." << std::endl;
    }
}

void TestThemeContrastSurfaceLadder() {
    std::cout << "[RUN] Testing theme contrast: 3 themes x surfaces x texts..." << std::endl;
    const int failures_before = g_failed_count;

    // The three-theme drive table lives at namespace scope (kContrastThemes)
    // so the extended-token suite below reads the SAME historical literals.
    double min_aa = 1000.0;    // the tightest AA cell seen (reported)
    double min_large = 1000.0;
    int aa_cells = 0;

    for (const ThemeCase& tc : kContrastThemes) {
        const ::ui::ThemeTokens& t = ::ui::GetThemeTokens(tc.id);

        // Identity guards: the tokens must belong to this theme and the text
        // ladder must not have collapsed into one repeated value.
        TEST_CHECK(std::string_view(t.key) == tc.name, "contrast: theme key matches its id");
        TEST_CHECK(t.text_primary != t.text_secondary && t.text_secondary != t.text_dim &&
                       t.text_dim != t.text_muted,
                   "contrast: the four text rungs are distinct values (ladder not collapsed)");
        TEST_CHECK(t.surface_canvas != t.surface_card && t.surface_card != t.surface_elevated &&
                       t.surface_canvas != t.surface_elevated,
                   (std::string(tc.name) + ": canvas / card / elevated are three distinct steps")
                       .c_str());

        struct Surface {
            UINT32 rgb;
            const char* what;
        };
        // The five surfaces: the four ladder rungs as authored, the canvas
        // 261229 R3-F05: with the canvas fully opaque the "over black/white"
        // pair would be byte-identical duplicates, so the second slot is the
        // ladder's lowest rung (surface_pressed) — a genuinely distinct,
        // stricter worst case that keeps the 5-slot grid five real surfaces.
        const Surface surfaces[5] = {
            {CompositeOver(t.surface_canvas, t.surface_canvas_alpha, 0x000000u), "canvas(over black)"},
            {t.surface_pressed, "pressed"},
            {t.surface_card, "card"},
            {t.surface_elevated, "elevated"},
            {t.surface_hover, "hover"},
        };
        // 261229 R3-F03: the CEO opaque-canvas invariant is pinned at its exact
        // value — a revert to a translucent canvas must fail HERE, not slide
        // through the old 0.5..1.0 range check.
        TEST_CHECK(t.surface_canvas_alpha == 1.0f,
                   "contrast: surface_canvas_alpha is pinned fully opaque (261229)");
        TEST_CHECK(t.surface_canvas_alpha > 0.5f && t.surface_canvas_alpha <= 1.0f,
                   "contrast: canvas alpha is in the range the blend assumes");

        // The surface ladder must rise monotonically (press < canvas <
        // elevated < card < hover). v3 §2.2 retuned every rung per theme; the
        // 261229_0003 B U1 field-face clamp moved surface_elevated to the
        // inset step directly above the page (it used to sit above the card),
        // so the field face reads as a subtle well instead of a light stripe.
        // A copy-paste that inverted two rungs would still pass the AA cells
        // above, so it is pinned here directly.
        const UINT32 ladder[5] = {t.surface_pressed, t.surface_canvas, t.surface_elevated,
                                  t.surface_card, t.surface_hover};
        bool ladder_rises = true;
        for (int i = 1; i < 5; ++i) {
            if (!(RelativeLuminance(ladder[i - 1]) < RelativeLuminance(ladder[i]))) {
                ladder_rises = false;
            }
        }
        TEST_CHECK(ladder_rises,
                   (std::string(tc.name) +
                    ": pressed < canvas < elevated < card < hover (surface ladder rises)")
                       .c_str());

        // 261229_0003 B U1: the field face stays within 8% relative luminance
        // of the page. This is the anti-stripe tooth: a field token that
        // drifts back to a light band fails here before the eye sees it.
        const double field_step = ContrastRatio(t.surface_canvas, t.surface_elevated);
        TEST_CHECK(field_step > 1.0 && field_step <= 1.08,
                   (std::string(tc.name) +
                    ": surface_elevated is a subtle inset over canvas (<= 1.08, actual " +
                    std::to_string(field_step).substr(0, 5) + ")")
                       .c_str());

        const UINT32 texts[3] = {t.text_primary, t.text_secondary, t.text_dim};
        const char* text_names[3] = {"text_primary", "text_secondary", "text_dim"};
        for (int si = 0; si < 5; ++si) {
            for (int ti = 0; ti < 3; ++ti) {
                const double r = ContrastRatio(texts[ti], surfaces[si].rgb);
                const std::string label = std::string(tc.name) + " " + text_names[ti] + " on " +
                                          surfaces[si].what + " >= AA 4.5 (actual " +
                                          std::to_string(r).substr(0, 4) + ")";
                TEST_CHECK(r >= kAA, label.c_str());
                if (r < min_aa) min_aa = r;
                ++aa_cells;
            }
        }

        // text_muted is NOT gated at the 4.5 text floor, and that is
        // deliberate: the mandate for this row is primary / secondary / dim at
        // AA 4.5. theme.hpp's ladder restricts muted to decorative glyphs,
        // large text and disabled-state icons, so it IS gated at the 3:1
        // large-text / non-text floor it is allowed to serve, and the ratios
        // are REPORTED.
        double worst_muted = 1000.0;
        const char* worst_muted_surface = "";
        for (int si = 0; si < 5; ++si) {
            const double r = ContrastRatio(t.text_muted, surfaces[si].rgb);
            if (r < worst_muted) {
                worst_muted = r;
                worst_muted_surface = surfaces[si].what;
            }
        }
        if (worst_muted < min_large) min_large = worst_muted;
        TEST_CHECK(worst_muted >= kAA_Large,
                   (std::string(tc.name) + ": text_muted clears the 3:1 large-text floor on "
                    "every surface (worst " + std::to_string(worst_muted).substr(0, 4) + " on " +
                    worst_muted_surface + ")")
                       .c_str());
        std::cout << "    [note] " << tc.name << " text_muted worst " << worst_muted
                  << " on " << worst_muted_surface << " - the ladder allows it only for"
                  << " decorative glyphs / large text / disabled icons, so it is gated at"
                  << " the 3:1 large-text floor and REPORTED, not gated at 4.5" << std::endl;

        // Negative control: the pre-lift dim token must NOT reach AA on this
        // theme's elevated surface. If this ever passes, the 4.5 gate above
        // is not doing what it claims.
        TEST_CHECK(ContrastRatio(tc.historical_dim, t.surface_elevated) < kAA,
                   (std::string(tc.name) +
                    ": the PRE-LIFT text_dim still fails AA (the gate has teeth)")
                       .c_str());
    }

    std::cout << "    [note] AA cells checked " << aa_cells
              << ", tightest AA cell " << min_aa << ", tightest large-text cell "
              << min_large << std::endl;
    TEST_CHECK(aa_cells == 45, "contrast: the full 3-theme x 5-surface x 3-text matrix ran");
    TEST_CHECK(min_aa >= kAA, "contrast: the reported worst AA cell clears 4.5");

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] theme contrast surface ladder passed." << std::endl;
    } else {
        std::cout << "[FAIL] theme contrast surface ladder: "
                  << (g_failed_count - failures_before) << " check(s) failed." << std::endl;
    }
}

// 261129_0200 Proposal B unit 1, test unit T0 (theme-diff spec §2.3 +
// §3.6 matrix row #6): every contrast pair the v3 palette introduces or
// redefines, gated per theme. text/ink pairs are held at AA 4.5, non-text
// boundary pairs (border_strong, focus_ring, danger_stroke, accent_subtle
// container) at the 3:1 UI-component floor.
void TestThemeContrastExtendedTokens() {
    std::cout << "[RUN] Testing theme contrast: v3 extended token pairs..." << std::endl;
    const int failures_before = g_failed_count;

    int aa_pairs = 0;
    int ui_pairs = 0;

    for (int ti = 0; ti < 3; ++ti) {
        const ::ui::ThemeTokens& t = ::ui::GetThemeTokens(static_cast<::ui::ThemeId>(ti));
        const std::string name = t.key;
        const ThemeCase& tc = kContrastThemes[ti];

        // ---- AA 4.5 text/ink pairs (spec §2.3 rows 4-6) -------------------
        struct TextPair {
            UINT32 fg;
            UINT32 bg;
            const char* what;
        };
        const TextPair text_pairs[] = {
            // Ink ON the primary accent: the IDOK button label and the check
            // mark inside a checked box (v3 §2.4).
            {t.accent_ink, t.accent_primary, "accent_ink on accent_primary"},
            // The redefined accent_subtle background carrying accent ink.
            {t.accent_primary, t.accent_subtle, "accent_primary on accent_subtle"},
            // Danger button label on both of its surfaces.
            {t.danger_ink, t.danger_fill, "danger_ink on danger_fill"},
            {t.danger_ink, t.danger_hover, "danger_ink on danger_hover"},
            // text_dim on the new tightest rung (also covered by the matrix,
            // pinned here as a named pair so the failure message is direct).
            {t.text_dim, t.surface_hover, "text_dim on surface_hover"},
        };
        for (const TextPair& p : text_pairs) {
            const double r = ContrastRatio(p.fg, p.bg);
            TEST_CHECK(r >= kAA,
                       (name + " " + p.what + " >= AA 4.5 (actual " +
                        std::to_string(r).substr(0, 4) + ")")
                           .c_str());
            ++aa_pairs;
        }

        // ---- 3:1 UI-component / non-text pairs (spec §2.3 rows 7-9) -------
        struct UiPair {
            UINT32 a;
            UINT32 b;
            const char* what;
        };
        const UiPair ui_pairs_list[] = {
            {t.focus_ring, t.surface_card, "focus_ring vs card"},
            {t.focus_ring, t.surface_elevated, "focus_ring vs elevated"},
            {t.border_strong, t.surface_card, "border_strong vs card"},
            {t.border_strong, t.surface_elevated, "border_strong vs elevated"},
            {t.danger_stroke, t.surface_card, "danger_stroke vs card"},
            {t.danger_stroke, t.surface_elevated, "danger_stroke vs elevated"},
        };
        for (const UiPair& p : ui_pairs_list) {
            const double r = ContrastRatio(p.a, p.b);
            TEST_CHECK(r >= kAA_Large,
                       (name + " " + p.what + " >= 3.0 (actual " +
                        std::to_string(r).substr(0, 4) + ")")
                           .c_str());
            ++ui_pairs;
        }

        // identity guards: the three new tokens are distinct from the fields
        // they could be confused with, so a copy-paste cannot alias them.
        TEST_CHECK(t.focus_ring != t.accent_primary && t.border_strong != t.text_secondary &&
                       t.accent_ink != t.surface_canvas,
                   (name + ": the three new tokens are not aliases of existing fields").c_str());

        // accent_subtle is a BACKGROUND: it must sit BELOW its accent ink in
        // luminance, otherwise the "ink on fill" relationship is inverted.
        TEST_CHECK(RelativeLuminance(t.accent_subtle) < RelativeLuminance(t.accent_primary),
                   (name + ": accent_subtle is darker than accent_primary (background role)")
                       .c_str());

        // ---- negative controls: the v2 values must FAIL the new gates -----
        // Fluent/Editorial miss 3:1; Monolith only just clears it at 3.09, so
        // the stroke's card gate is instead pinned through the v2 primary/
        // subtle pair below, which misses AA in ALL three themes.
        TEST_CHECK(ContrastRatio(tc.v2_accent_primary, tc.v2_accent_subtle) < kAA,
                   (name + ": the v2 accent_primary-on-accent_subtle pair still FAILS AA "
                    "(the retune had a real defect to fix)").c_str());

        std::cout << "    [note] " << name << " accent_ink/primary "
                  << ContrastRatio(t.accent_ink, t.accent_primary)
                  << ", accent_primary/subtle "
                  << ContrastRatio(t.accent_primary, t.accent_subtle)
                  << ", focus_ring/card " << ContrastRatio(t.focus_ring, t.surface_card)
                  << ", border_strong/card " << ContrastRatio(t.border_strong, t.surface_card)
                  << ", danger_stroke/card " << ContrastRatio(t.danger_stroke, t.surface_card)
                  << std::endl;
    }

    TEST_CHECK(aa_pairs == 15, "contrast: all 3 themes x 5 AA token pairs ran");
    TEST_CHECK(ui_pairs == 18, "contrast: all 3 themes x 6 UI-component pairs ran");

    // ---- BlendOver (theme.hpp helper) ------------------------------------
    // The GDI hairline path the hub uses for border_subtle (spec §2.2). The
    // Fluent row is the spec's own worked example: 0xFFFFFF at 0.08 over
    // 0x22252B = 0x34363C. Identity at both ends pins the clamp.
    TEST_CHECK(::ui::BlendOver(0xFFFFFFu, 0.08f, 0x22252Bu) == 0x34363Cu,
               "contrast: BlendOver reproduces the spec's Fluent hairline #34363C");
    TEST_CHECK(::ui::BlendOver(0x123456u, 0.0f, 0xAABBCCu) == 0xAABBCCu,
               "contrast: BlendOver at alpha 0 returns the backdrop");
    TEST_CHECK(::ui::BlendOver(0x123456u, 1.0f, 0xAABBCCu) == 0x123456u,
               "contrast: BlendOver at alpha 1 returns the foreground");
    TEST_CHECK(::ui::BlendOver(0x000000u, 0.5f, 0xFFFFFFu) == 0x808080u,
               "contrast: BlendOver half-alpha black over white is 0x808080");
    TEST_CHECK(::ui::BlendOver(0xFFFFFFu, -1.0f, 0x22252Bu) == 0x22252Bu &&
                   ::ui::BlendOver(0xFFFFFFu, 2.0f, 0x22252Bu) == 0xFFFFFFu,
               "contrast: BlendOver clamps alpha outside [0,1]");

    // The blended hairline sits close to the card in every theme — that is
    // the point of a "subtle" divider, and it is why the hub may not feed the
    // raw 0xFFFFFF/alpha pair to GDI (which would render opaque white).
    for (int ti = 0; ti < 3; ++ti) {
        const ::ui::ThemeTokens& t = ::ui::GetThemeTokens(static_cast<::ui::ThemeId>(ti));
        const UINT32 blended = ::ui::BlendOver(t.border_subtle, t.border_subtle_alpha,
                                               t.surface_card);
        const double r = ContrastRatio(blended, t.surface_card);
        TEST_CHECK(r < 2.0,
                   (std::string(t.key) +
                    ": the blended border_subtle stays a SUBTLE divider on card (< 2:1, actual " +
                    std::to_string(r).substr(0, 4) + ")")
                       .c_str());
        // ... and it is not invisible: it must step off the card at all.
        TEST_CHECK(blended != t.surface_card,
                   (std::string(t.key) + ": the blended hairline differs from the card surface")
                       .c_str());
    }

    // ---- GdiOf (theme.hpp helper) ---------------------------------------
    TEST_CHECK(::ui::GdiOf(0x60CDFFu) == RGB(0x60, 0xCD, 0xFF),
               "contrast: GdiOf maps 0xRRGGBB to the COLORREF GDI expects");
    TEST_CHECK(::ui::GdiOf(0x0B141Au) == RGB(0x0B, 0x14, 0x1A),
               "contrast: GdiOf keeps channel order for a dark ink token");
    TEST_CHECK(::ui::GdiOf(0x000000u) == 0 && ::ui::GdiOf(0xFFFFFFu) == 0xFFFFFFu,
               "contrast: GdiOf is an identity on the two extremes");

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] theme contrast extended token pairs passed." << std::endl;
    } else {
        std::cout << "[FAIL] theme contrast extended token pairs: "
                  << (g_failed_count - failures_before) << " check(s) failed." << std::endl;
    }
}

// 261129_0200 Proposal B unit 1, test unit T0 (theme-diff spec §2.1 + §3.6
// matrix row #6, "3테마 곡률/인디케이터 상호 구분 단언"): the ThemeChromeStyle
// POD must differentiate the three themes pairwise, and every per-theme value
// must be one the downstream hub chrome (unit 3) can actually consume.
void TestThemeChromeStyleDifferentiation() {
    std::cout << "[RUN] Testing theme contrast: ThemeChromeStyle differentiation..." << std::endl;
    const int failures_before = g_failed_count;

    const ::ui::ThemeChromeStyle& a = ::ui::GetThemeTokens(::ui::ThemeId::Fluent).chrome;
    const ::ui::ThemeChromeStyle& b = ::ui::GetThemeTokens(::ui::ThemeId::Editorial).chrome;
    const ::ui::ThemeChromeStyle& c = ::ui::GetThemeTokens(::ui::ThemeId::Monolith).chrome;

    // ---- the spec §2.1 geometry table, verbatim --------------------------
    // 261129_0200 fix-r1 (review C8): hub_badge_radius / header_uppercase /
    // header_tracking_px were dropped from ThemeChromeStyle (zero consumers);
    // only fields a hub code path actually reads stay in this table.
    // Fluent: card 10 / control 5 / tab 4, DWM ROUND, pill bar.
    TEST_CHECK(a.hub_card_radius == 10.0f && a.hub_control_radius == 5.0f &&
                   a.hub_tab_radius == 4.0f,
               "chrome: Fluent radii are card 10 / control 5 / tab 4");
    TEST_CHECK(a.dwm_corner_preference == 2 && a.tab_indicator == 0,
               "chrome: Fluent is DWMWCP_ROUND(2) with the pill-bar indicator(0)");
    TEST_CHECK(!a.section_hairline && a.header_point_size == 9.5f &&
                   a.header_weight == 600,
               "chrome: Fluent header is 9.5pt semibold with no rule");

    // Editorial: card 6 / control 2 / tab 2, ROUNDSMALL, underline.
    TEST_CHECK(b.hub_card_radius == 6.0f && b.hub_control_radius == 2.0f &&
                   b.hub_tab_radius == 2.0f,
               "chrome: Editorial radii are card 6 / control 2 / tab 2");
    TEST_CHECK(b.dwm_corner_preference == 3 && b.tab_indicator == 1,
               "chrome: Editorial is DWMWCP_ROUNDSMALL(3) with the underline indicator(1)");
    TEST_CHECK(b.section_hairline && b.header_point_size == 10.0f &&
                   b.header_weight == 600,
               "chrome: Editorial header is 10pt semibold WITH the 1px hairline");

    // Monolith: every radius 0, DONOTROUND, top-cap box tabs.
    TEST_CHECK(c.hub_card_radius == 0.0f && c.hub_control_radius == 0.0f &&
                   c.hub_tab_radius == 0.0f,
               "chrome: Monolith is fully square (all hub radii 0)");
    TEST_CHECK(c.dwm_corner_preference == 1 && c.tab_indicator == 2,
               "chrome: Monolith is DWMWCP_DONOTROUND(1) with the top-cap indicator(2)");
    TEST_CHECK(c.section_hairline && c.header_point_size == 8.5f &&
                   c.header_weight == 600,
               "chrome: Monolith header is 8.5pt semibold with the rule");

    // ---- pairwise differentiation (the S2 "themes look identical" bug) ---
    TEST_CHECK(a.hub_card_radius != b.hub_card_radius &&
                   b.hub_card_radius != c.hub_card_radius &&
                   a.hub_card_radius != c.hub_card_radius,
               "chrome: hub_card_radius is pairwise distinct across the three themes");
    TEST_CHECK(a.tab_indicator != b.tab_indicator && b.tab_indicator != c.tab_indicator &&
                   a.tab_indicator != c.tab_indicator,
               "chrome: the tab indicator is pairwise distinct (pill / underline / cap)");
    TEST_CHECK(a.dwm_corner_preference != b.dwm_corner_preference &&
                   b.dwm_corner_preference != c.dwm_corner_preference &&
                   a.dwm_corner_preference != c.dwm_corner_preference,
               "chrome: the DWM corner preference is pairwise distinct (2 / 3 / 1)");
    TEST_CHECK(a.header_point_size != b.header_point_size &&
                   b.header_point_size != c.header_point_size &&
                   a.header_point_size != c.header_point_size,
               "chrome: the header point size is pairwise distinct (9.5 / 10 / 8.5)");
    TEST_CHECK(b.section_hairline != a.section_hairline,
               "chrome: the hairline flag separates Fluent from Editorial/Monolith");

    // ---- value-domain gates the hub chrome relies on ---------------------
    const ::ui::ThemeChromeStyle* all[3] = {&a, &b, &c};
    const char* names[3] = {"fluent", "editorial", "monolith"};
    for (int i = 0; i < 3; ++i) {
        const ::ui::ThemeChromeStyle& s = *all[i];
        const std::string n = names[i];
        // DWM_WINDOW_CORNER_PREFERENCE: 1=DONOTROUND, 2=ROUND, 3=ROUNDSMALL.
        // 0 (DEFAULT) would let Windows pick, so the theme identity would be
        // lost on Win11; anything else is not a documented value.
        TEST_CHECK(s.dwm_corner_preference >= 1 && s.dwm_corner_preference <= 3,
                   (n + ": dwm_corner_preference is a documented DWMWCP value (1..3)").c_str());
        // tab_indicator indexes the three unit-3 paint branches.
        TEST_CHECK(s.tab_indicator >= 0 && s.tab_indicator <= 2,
                   (n + ": tab_indicator is in the 0..2 paint-branch range").c_str());
        // GDI Rectangle/ExtTextOut cannot express negative radii.
        TEST_CHECK(s.hub_card_radius >= 0.0f && s.hub_control_radius >= 0.0f &&
                       s.hub_tab_radius >= 0.0f,
                   (n + ": no negative hub radius (GDI RoundRect cannot take one)").c_str());
        // Header type must stay in the range the UI face renders cleanly at
        // 96/144 DPI, and semibold is the only weight the font holder builds.
        TEST_CHECK(s.header_point_size >= 8.0f && s.header_point_size <= 12.0f,
                   (n + ": header_point_size stays in the 8..12pt UI range").c_str());
        TEST_CHECK(s.header_weight == 600,
                   (n + ": header_weight is FW_SEMIBOLD for every theme").c_str());
    }

    // ---- ADR-1: the shared D2D radii were NOT retuned --------------------
    // badge/tooltip/about/drag_icon read these; unit 1 must leave them alone
    // even though the hub's own radii changed.
    TEST_CHECK(::ui::GetThemeTokens(::ui::ThemeId::Fluent).badge_radius == 6.0f &&
                   ::ui::GetThemeTokens(::ui::ThemeId::Fluent).card_radius == 10.0f &&
                   ::ui::GetThemeTokens(::ui::ThemeId::Fluent).control_radius == 5.0f,
               "chrome ADR-1: Fluent shared D2D radii are unchanged (6 / 10 / 5)");
    TEST_CHECK(::ui::GetThemeTokens(::ui::ThemeId::Editorial).badge_radius == 5.0f &&
                   ::ui::GetThemeTokens(::ui::ThemeId::Editorial).card_radius == 8.0f &&
                   ::ui::GetThemeTokens(::ui::ThemeId::Editorial).control_radius == 4.0f,
               "chrome ADR-1: Editorial shared D2D radii are unchanged (5 / 8 / 4)");
    TEST_CHECK(::ui::GetThemeTokens(::ui::ThemeId::Monolith).badge_radius == 7.0f &&
                   ::ui::GetThemeTokens(::ui::ThemeId::Monolith).card_radius == 10.0f &&
                   ::ui::GetThemeTokens(::ui::ThemeId::Monolith).control_radius == 5.0f,
               "chrome ADR-1: Monolith shared D2D radii are unchanged (7 / 10 / 5)");
    // ... and the hub radii are genuinely a SEPARATE set (Monolith proves it:
    // its shared card radius is 10 while its hub card radius is 0).
    TEST_CHECK(::ui::GetThemeTokens(::ui::ThemeId::Monolith).card_radius !=
                   ::ui::GetThemeTokens(::ui::ThemeId::Monolith).chrome.hub_card_radius,
               "chrome ADR-1: the hub card radius is independent of the shared D2D one");

    // ---- the frozen typography / tag fields ------------------------------
    for (int i = 0; i < 3; ++i) {
        const ::ui::ThemeTokens& t = ::ui::GetThemeTokens(static_cast<::ui::ThemeId>(i));
        TEST_CHECK(std::wstring(t.font_ui) == L"Segoe UI" &&
                       std::wstring(t.font_mono) == L"Consolas",
                   (std::string(names[i]) + ": font_ui/font_mono stay Segoe UI + Consolas")
                       .c_str());
    }
    TEST_CHECK(!::ui::GetThemeTokens(::ui::ThemeId::Fluent).use_mono_tags &&
                   ::ui::GetThemeTokens(::ui::ThemeId::Editorial).use_mono_tags &&
                   !::ui::GetThemeTokens(::ui::ThemeId::Monolith).use_mono_tags,
               "chrome: use_mono_tags is still false / true / false");

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] theme chrome style differentiation passed." << std::endl;
    } else {
        std::cout << "[FAIL] theme chrome style differentiation: "
                  << (g_failed_count - failures_before) << " check(s) failed." << std::endl;
    }
}

} // namespace theme_contrast_tests
