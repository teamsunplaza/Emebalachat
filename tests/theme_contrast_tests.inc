// ---------------------------------------------------------------------------
// 261128_0001 fix-list round 1, row R1-11 (P2): the 3-theme x 4-surface x
// 3-text WCAG contrast gate, as a PURE check over src/ui/theme.hpp tokens.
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
//   * the rungs and the three surfaces are required to be pairwise distinct,
//     so a copy-paste that made every ThemeTokens identical cannot pass.
//
// The matrix gates exactly 3 text classes (`text_primary`, `text_secondary`,
// `text_dim`) across 3 themes x 4 surfaces = 36 AA cells. The 4th class,
// `text_muted`, is MEASURED AND REPORTED ONLY (never gated), because
// `theme.hpp` restricts muted to decorative/large/disabled uses.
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

// Alpha-composite an opaque-token surface over a solid desktop colour — the
// way surface_canvas (alpha < 1.0 in every theme) actually reaches the eye.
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
};

constexpr double kAA = 4.5;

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

    static constexpr ThemeCase kThemes[3] = {
        {::ui::ThemeId::Fluent, "fluent", 0x52565E},
        {::ui::ThemeId::Editorial, "editorial", 0x52504B},
        {::ui::ThemeId::Monolith, "monolith", 0x4B505B},
    };

    double min_aa = 1000.0;    // the tightest AA cell seen (reported)
    double min_large = 1000.0;
    int aa_cells = 0;
    for (const auto& tc : kThemes) {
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
        // The four surfaces: the three ladder rungs as authored, plus the
        // canvas COMPOSITED OVER WHITE — surface_canvas carries alpha < 1 in
        // every theme, and a light-on-dark UI over a white desktop is the
        // brightest, strictest real case for light text.
        const Surface surfaces[4] = {
            {CompositeOver(t.surface_canvas, t.surface_canvas_alpha, 0x000000u), "canvas(over black)"},
            {CompositeOver(t.surface_canvas, t.surface_canvas_alpha, 0xFFFFFFu), "canvas(over white)"},
            {t.surface_card, "card"},
            {t.surface_elevated, "elevated"},
        };
        TEST_CHECK(t.surface_canvas_alpha > 0.5f && t.surface_canvas_alpha <= 1.0f,
                   "contrast: canvas alpha is in the range the blend assumes");

        const UINT32 texts[3] = {t.text_primary, t.text_secondary, t.text_dim};
        const char* text_names[3] = {"text_primary", "text_secondary", "text_dim"};
        for (int si = 0; si < 4; ++si) {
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

        // text_muted is NOT gated here, and that is deliberate: the mandate
        // for this row is primary / secondary / dim on canvas / card /
        // elevated at AA 4.5. theme.hpp's ladder restricts muted to
        // decorative glyphs, large text and disabled-state icons; measuring
        // it is still useful, so the ratios are REPORTED (a finding the
        // design seat owns, not a check this seat may assert a value for).
        // The numbers below are the honest worst case per theme.
        double worst_muted = 1000.0;
        const char* worst_muted_surface = "";
        for (int si = 0; si < 4; ++si) {
            const double r = ContrastRatio(t.text_muted, surfaces[si].rgb);
            if (r < worst_muted) {
                worst_muted = r;
                worst_muted_surface = surfaces[si].what;
            }
        }
        if (worst_muted < min_large) min_large = worst_muted;
        std::cout << "    [note] " << tc.name << " text_muted worst " << worst_muted
                  << " on " << worst_muted_surface << " - the ladder allows it only for"
                  << " decorative glyphs / large text / disabled icons, so it is REPORTED,"
                  << " not gated, by this suite" << std::endl;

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
    TEST_CHECK(aa_cells == 36, "contrast: the full 3-theme x 4-surface x 3-text matrix ran");
    TEST_CHECK(min_aa >= kAA, "contrast: the reported worst AA cell clears 4.5");

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] theme contrast surface ladder passed." << std::endl;
    } else {
        std::cout << "[FAIL] theme contrast surface ladder: "
                  << (g_failed_count - failures_before) << " check(s) failed." << std::endl;
    }
}

} // namespace theme_contrast_tests
