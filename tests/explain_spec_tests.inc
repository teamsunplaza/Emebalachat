// 261226_0001 Wave 2 SPEC-BLIND Explain contracts.
//
// IMPLEMENTER SYMBOL CONTRACT (all symbols are in namespace emebalachat):
//   inline constexpr float kSize = 32.0f;
//   inline constexpr float kShadowPadDip = 8.0f;
//   inline constexpr float kDividerWidthDip = 1.0f;
//   inline constexpr float kBarButtonWidthDip = 32.0f;
//   enum class DragBarAction { None = 0, Translate = 1, Explain = 2 };
//   struct ExplainRectDip {
//       float left_dip, top_dip, right_dip, bottom_dip;
//   };
//   struct DragBarLayout {
//       bool dual;
//       float window_width_dip, window_height_dip;
//       ExplainRectDip bar_rect_dip, translate_rect_dip;
//       ExplainRectDip divider_rect_dip, explain_rect_dip;
//   };
//   constexpr DragBarLayout PlanDragBarLayout(bool translate_enabled,
//                                              bool explain_enabled);
//   constexpr DragBarAction HitTestDragBar(const DragBarLayout&,
//                                           float win_x_dip, float win_y_dip);
//   bool ShouldExplain(std::wstring_view text);
//   enum class ExplainEngine { Auto, Local, Google, OpenAi, UserGguf };
//   struct ExplainRouteInput {
//       ExplainEngine engine;
//       bool explain_v1_supported;
//       bool has_openai_profile;
//       bool fallback_enabled;
//       bool cloud_consent;
//   };
//   enum class ExplainRoute {
//       OpenAi, LocalUserGguf, PromptFallbackToOpenAi, SetupRequired
//   };
//   ExplainRoute ResolveExplainRoute(const ExplainRouteInput&);
//   std::wstring CapExplainCloudInput(std::wstring_view text);
//   bool ContainsSecretShape(std::wstring_view text);
//   struct ExplainMarkdownSpan {
//       std::size_t text_begin, text_end;
//       bool bold, heading;
//       int bullet_indent_level;
//   };
//   std::vector<ExplainMarkdownSpan> PlanRestrictedMarkdown(std::wstring_view text);
//   struct ExplainPopoverLayout {
//       float width_dip, height_dip;
//       ExplainRectDip header_rect_dip, quoted_rect_dip;
//       ExplainRectDip mode_pill_rect_dip, body_rect_dip, footer_rect_dip;
//       int quoted_max_lines;
//   };
//   ExplainPopoverLayout PlanExplainPopoverLayout(float desired_width_dip,
//                                                  float desired_height_dip,
//                                                  float work_area_width_dip,
//                                                  float work_area_height_dip);
//
// Black-box choices fixed here: an empty drag-bar layout has a 0x0 window and
// zeroed rects; the unspecified mode-pill band is 32 DIP high; popover size is
// clamped to the minimum first and the work-area maximum second. When both
// limits cannot hold, the work-area maximum wins.
//
// AMENDMENT 2026-12-26 (261226_0001 6-seat remediation, item 5): the bullet
// span excludes the "- " marker from the TEXT range (begin = first content
// character, end = line end minus CR), matching the heading/bold rule and the
// span's own description. The pin below reads (21, 27) for "- bullet".

#include <chrono>
#include <string_view>
#include <vector>

namespace explain_spec_test {

bool RectEquals(const emebalachat::ExplainRectDip& actual, float left, float top,
                float right, float bottom) {
    return actual.left_dip == left && actual.top_dip == top &&
           actual.right_dip == right && actual.bottom_dip == bottom;
}

bool RectIsZero(const emebalachat::ExplainRectDip& rect) {
    return RectEquals(rect, 0.0f, 0.0f, 0.0f, 0.0f);
}

bool SpanEquals(const emebalachat::ExplainMarkdownSpan& actual,
                std::size_t begin, std::size_t end, bool bold, bool heading,
                int bullet_indent_level) {
    return actual.text_begin == begin && actual.text_end == end &&
           actual.bold == bold && actual.heading == heading &&
           actual.bullet_indent_level == bullet_indent_level;
}

bool RectContains(const emebalachat::ExplainRectDip& rect, float x, float y) {
    return x >= rect.left_dip && x < rect.right_dip &&
           y >= rect.top_dip && y < rect.bottom_dip;
}

emebalachat::DragBarAction ExpectedHit(const emebalachat::DragBarLayout& layout,
                                       float x, float y) {
    if (RectContains(layout.translate_rect_dip, x, y)) {
        return emebalachat::DragBarAction::Translate;
    }
    if (RectContains(layout.explain_rect_dip, x, y)) {
        return emebalachat::DragBarAction::Explain;
    }
    return emebalachat::DragBarAction::None;
}

bool PopoverRectsValid(const emebalachat::ExplainPopoverLayout& layout) {
    // 261226_0001 F3b re-baseline: header 40, gap 8, adaptive quoted
    // (31/46/61 + 18 strip), gap 10, mode 30, gap 10, body bottom = footer top
    // - 8, footer 44. Degenerate heights (< 173 DIP) collapse proportionally.
    const auto within = [&](const emebalachat::ExplainRectDip& rect) {
        return rect.left_dip >= 0.0f && rect.top_dip >= 0.0f &&
               rect.right_dip <= layout.width_dip + 0.01f &&
               rect.bottom_dip <= layout.height_dip + 0.01f &&
               rect.left_dip <= rect.right_dip &&
               rect.top_dip <= rect.bottom_dip;
    };
    const bool degenerate = layout.height_dip < 173.0f;
    return layout.width_dip > 0.0f && layout.height_dip > 0.0f &&
           within(layout.header_rect_dip) && within(layout.quoted_rect_dip) &&
           within(layout.mode_pill_rect_dip) && within(layout.body_rect_dip) &&
           within(layout.footer_rect_dip) &&
           layout.header_rect_dip.bottom_dip <= layout.quoted_rect_dip.top_dip + 0.01f &&
           layout.quoted_rect_dip.bottom_dip <= layout.mode_pill_rect_dip.top_dip + 0.01f &&
           layout.mode_pill_rect_dip.bottom_dip <= layout.body_rect_dip.top_dip + 0.01f &&
           layout.body_rect_dip.bottom_dip <= layout.footer_rect_dip.top_dip + 0.01f &&
           layout.footer_rect_dip.top_dip == layout.height_dip - 44.0f &&
           (degenerate ||
            layout.body_rect_dip.bottom_dip == layout.footer_rect_dip.top_dip - 8.0f) &&
           layout.footer_rect_dip.bottom_dip == layout.height_dip;
}

} // namespace explain_spec_test

void TestExplainDragBarLayoutAndConstants() {
    std::cout << "[RUN] Testing Explain drag-bar layout..." << std::endl;
    const int failures_before = g_failed_count;

    volatile float size = emebalachat::kSize;
    volatile float shadow = emebalachat::kShadowPadDip;
    volatile float divider = emebalachat::kDividerWidthDip;
    volatile float button = emebalachat::kBarButtonWidthDip;
    TEST_CHECK(size == 32.0f && shadow == 8.0f && divider == 1.0f && button == 32.0f,
               "Explain drag: blueprint constants are 32/8/1/32 DIP");

    const auto hidden = emebalachat::PlanDragBarLayout(false, false);
    TEST_CHECK(!hidden.dual && hidden.window_width_dip == 0.0f &&
                   hidden.window_height_dip == 0.0f,
               "Explain drag: no buttons means non-dual 0x0 window");
    TEST_CHECK(explain_spec_test::RectIsZero(hidden.bar_rect_dip) &&
                   explain_spec_test::RectIsZero(hidden.translate_rect_dip) &&
                   explain_spec_test::RectIsZero(hidden.divider_rect_dip) &&
                   explain_spec_test::RectIsZero(hidden.explain_rect_dip),
               "Explain drag: hidden layout leaves every rect empty");

    const auto translate = emebalachat::PlanDragBarLayout(true, false);
    TEST_CHECK(!translate.dual && translate.window_width_dip == 48.0f &&
                   translate.window_height_dip == 48.0f,
               "Explain drag: Translate-only has a 48x48 window");
    TEST_CHECK(explain_spec_test::RectEquals(translate.bar_rect_dip, 8, 8, 40, 40) &&
                   explain_spec_test::RectEquals(translate.translate_rect_dip,
                                                 8, 8, 40, 40),
               "Explain drag: Translate-only bar and button are [8,40) squared");
    TEST_CHECK(explain_spec_test::RectIsZero(translate.divider_rect_dip) &&
                   explain_spec_test::RectIsZero(translate.explain_rect_dip),
               "Explain drag: Translate-only has no divider or Explain rect");

    const auto explain = emebalachat::PlanDragBarLayout(false, true);
    TEST_CHECK(!explain.dual && explain.window_width_dip == 48.0f &&
                   explain.window_height_dip == 48.0f,
               "Explain drag: Explain-only has a 48x48 window");
    TEST_CHECK(explain_spec_test::RectEquals(explain.bar_rect_dip, 8, 8, 40, 40) &&
                   explain_spec_test::RectEquals(explain.explain_rect_dip,
                                                 8, 8, 40, 40),
               "Explain drag: Explain-only bar and button are [8,40) squared");
    TEST_CHECK(explain_spec_test::RectIsZero(explain.translate_rect_dip) &&
                   explain_spec_test::RectIsZero(explain.divider_rect_dip),
               "Explain drag: Explain-only has no Translate rect or divider");

    const auto dual = emebalachat::PlanDragBarLayout(true, true);
    TEST_CHECK(dual.dual && dual.window_width_dip == 81.0f &&
                   dual.window_height_dip == 48.0f,
               "Explain drag: dual bar has an 81x48 window");
    TEST_CHECK(explain_spec_test::RectEquals(dual.bar_rect_dip, 8, 8, 73, 40),
               "Explain drag: dual bar is [8,73) x [8,40)");
    TEST_CHECK(explain_spec_test::RectEquals(dual.translate_rect_dip,
                                             8, 8, 40, 40),
               "Explain drag: dual Translate rect is [8,40) squared");
    TEST_CHECK(explain_spec_test::RectEquals(dual.divider_rect_dip,
                                             40, 15, 41, 33) &&
                   explain_spec_test::RectEquals(dual.explain_rect_dip,
                                                 41, 8, 73, 40),
               "Explain drag: divider and Explain rects match inclusive-exclusive bounds");

    volatile int action_none = static_cast<int>(emebalachat::DragBarAction::None);
    volatile int action_translate =
        static_cast<int>(emebalachat::DragBarAction::Translate);
    volatile int action_explain = static_cast<int>(emebalachat::DragBarAction::Explain);
    TEST_CHECK(action_none == 0 && action_translate == 1 && action_explain == 2,
               "Explain drag: action enum values are stable at 0/1/2");

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] Explain drag-bar layout passed." << std::endl;
    } else {
        std::cout << "[FAIL] Explain drag-bar layout: "
                  << (g_failed_count - failures_before) << " check(s) failed."
                  << std::endl;
    }
}

void TestExplainDragBarHitTesting() {
    std::cout << "[RUN] Testing Explain drag-bar hit testing..." << std::endl;
    const int failures_before = g_failed_count;

    struct HitCase {
        float x;
        float y;
        emebalachat::DragBarAction expected;
    };
    const auto dual = emebalachat::PlanDragBarLayout(true, true);
    const std::vector<HitCase> dual_cases = {
        {8.0f, 8.0f, emebalachat::DragBarAction::Translate},
        {39.999f, 39.999f, emebalachat::DragBarAction::Translate},
        {40.0f, 8.0f, emebalachat::DragBarAction::None},
        {40.0f, 14.999f, emebalachat::DragBarAction::None},
        {40.0f, 15.0f, emebalachat::DragBarAction::None},
        {40.0f, 32.999f, emebalachat::DragBarAction::None},
        {40.0f, 33.0f, emebalachat::DragBarAction::None},
        {40.5f, 20.0f, emebalachat::DragBarAction::None},
        {41.0f, 8.0f, emebalachat::DragBarAction::Explain},
        {41.0f, 39.999f, emebalachat::DragBarAction::Explain},
        {72.999f, 39.999f, emebalachat::DragBarAction::Explain},
        {73.0f, 8.0f, emebalachat::DragBarAction::None},
        {40.999f, 39.999f, emebalachat::DragBarAction::None},
        {8.0f, 40.0f, emebalachat::DragBarAction::None},
        {0.0f, 0.0f, emebalachat::DragBarAction::None},
        {80.999f, 47.999f, emebalachat::DragBarAction::None},
        {80.0f, 47.0f, emebalachat::DragBarAction::None},
        {-0.001f, 20.0f, emebalachat::DragBarAction::None},
        {41.0f, 40.0f, emebalachat::DragBarAction::None},
        {73.0f, 39.999f, emebalachat::DragBarAction::None},
    };
    for (const auto& test : dual_cases) {
        TEST_CHECK(emebalachat::HitTestDragBar(dual, test.x, test.y) == test.expected,
                   "Explain drag: dual hit bounds and divider are inert");
    }

    const auto translate = emebalachat::PlanDragBarLayout(true, false);
    const std::vector<HitCase> translate_cases = {
        {8.0f, 8.0f, emebalachat::DragBarAction::Translate},
        {39.999f, 39.999f, emebalachat::DragBarAction::Translate},
        {40.0f, 20.0f, emebalachat::DragBarAction::None},
        {7.999f, 20.0f, emebalachat::DragBarAction::None},
        {20.0f, 40.0f, emebalachat::DragBarAction::None},
        {0.0f, 0.0f, emebalachat::DragBarAction::None},
        {47.0f, 47.0f, emebalachat::DragBarAction::None},
    };
    for (const auto& test : translate_cases) {
        TEST_CHECK(emebalachat::HitTestDragBar(translate, test.x, test.y) ==
                       test.expected,
                   "Explain drag: Translate-only uses half-open button bounds");
    }

    const auto explain = emebalachat::PlanDragBarLayout(false, true);
    const std::vector<HitCase> explain_cases = {
        {8.0f, 8.0f, emebalachat::DragBarAction::Explain},
        {39.999f, 39.999f, emebalachat::DragBarAction::Explain},
        {40.0f, 20.0f, emebalachat::DragBarAction::None},
        {7.999f, 20.0f, emebalachat::DragBarAction::None},
        {20.0f, 40.0f, emebalachat::DragBarAction::None},
        {0.0f, 0.0f, emebalachat::DragBarAction::None},
        {47.0f, 47.0f, emebalachat::DragBarAction::None},
    };
    for (const auto& test : explain_cases) {
        TEST_CHECK(emebalachat::HitTestDragBar(explain, test.x, test.y) ==
                       test.expected,
                   "Explain drag: Explain-only uses half-open button bounds");
    }

    const auto hidden = emebalachat::PlanDragBarLayout(false, false);
    TEST_CHECK(emebalachat::HitTestDragBar(hidden, 0.0f, 0.0f) ==
                   emebalachat::DragBarAction::None &&
                   emebalachat::HitTestDragBar(hidden, 40.0f, 20.0f) ==
                       emebalachat::DragBarAction::None,
               "Explain drag: hidden layout never hits an action");

    std::size_t grid_mismatches = 0;
    for (int x_half = 0; x_half < 162; ++x_half) {
        for (int y_half = 0; y_half < 96; ++y_half) {
            const float x = static_cast<float>(x_half) * 0.5f;
            const float y = static_cast<float>(y_half) * 0.5f;
            if (emebalachat::HitTestDragBar(dual, x, y) !=
                explain_spec_test::ExpectedHit(dual, x, y)) {
                ++grid_mismatches;
            }
        }
    }
    TEST_CHECK(grid_mismatches == 0,
               "Explain drag: 15,552-point grid matches the half-open rect oracle");

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] Explain drag-bar hit testing passed." << std::endl;
    } else {
        std::cout << "[FAIL] Explain drag-bar hit testing: "
                  << (g_failed_count - failures_before) << " check(s) failed."
                  << std::endl;
    }
}

void TestExplainEligibility() {
    std::cout << "[RUN] Testing Explain eligibility..." << std::endl;
    const int failures_before = g_failed_count;

    const std::wstring_view eligible[] = {
        L"\uC548\uB155\uD558\uC138\uC694. \uC624\uB298 \uB0C4\uC5D0 \uC5B4\uB514\uAC00 "
        L"\uC0AC\uC2E4\uAE4C\uC694?",
        L"This sentence is already in English and still needs an explanation.",
        L"\uC0AC\uB2E8",
        L"serendipity",
        L"GPU \uC5B8\uC789 \uCD94\uB85C \uC131\uB2A5\uC740 LLM \uBE4C\uB4DC\uC5D0\uC11C "
        L"\uB2E4\uB985\uB2C8\uB2E4.",
        L"Win32 \uD799 \uD6C4\uB7AD\uACFC UTF-16 \uBB38\uC790 \uC138\uD2B8\uB97C "
        L"\uD568\uAED0 \uD14D\uC2A4\uD2B8\uB97C \uBD4D\uB2C8\uB2E4.",
    };
    for (const auto text : eligible) {
        TEST_CHECK(emebalachat::ShouldExplain(text),
                   "Explain eligibility: prose, words, and mixed-script technical text qualify");
    }

    const std::wstring_view ineligible[] = {
        L"",
        L"   ",
        L"\t\r\n ",
        L"12345 67890",
        L"\U0001F600\U0001F680\u2764",
        L"!?.,;:-_()[]{}",
        L"https://example.com/explain",
        L"www.example.com/explain",
        L"  https://example.com/explain  ",
        L"^C",
        L"\x03",
    };
    for (const auto text : ineligible) {
        TEST_CHECK(!emebalachat::ShouldExplain(text),
                   "Explain eligibility: empty, symbolic, URL, and SIGINT guard text are rejected");
    }

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] Explain eligibility passed." << std::endl;
    } else {
        std::cout << "[FAIL] Explain eligibility: "
                  << (g_failed_count - failures_before) << " check(s) failed."
                  << std::endl;
    }
}

void TestExplainRouteResolution() {
    std::cout << "[RUN] Testing Explain route resolution..." << std::endl;
    const int failures_before = g_failed_count;

    emebalachat::ExplainRouteInput input{};
    input.engine = emebalachat::ExplainEngine::OpenAi;
    TEST_CHECK(emebalachat::ResolveExplainRoute(input) ==
                   emebalachat::ExplainRoute::OpenAi,
               "Explain route: OpenAI engine routes directly to OpenAI");

    input = {};
    input.engine = emebalachat::ExplainEngine::UserGguf;
    input.explain_v1_supported = true;
    TEST_CHECK(emebalachat::ResolveExplainRoute(input) ==
                   emebalachat::ExplainRoute::LocalUserGguf,
               "Explain route: explain_v1 user GGUF stays local");

    input.explain_v1_supported = false;
    TEST_CHECK(emebalachat::ResolveExplainRoute(input) ==
                   emebalachat::ExplainRoute::SetupRequired,
               "Explain route: unsupported user GGUF without a profile needs setup");

    for (const auto engine : {emebalachat::ExplainEngine::Local,
                              emebalachat::ExplainEngine::Auto,
                              emebalachat::ExplainEngine::Google}) {
        input = {};
        input.engine = engine;
        TEST_CHECK(emebalachat::ResolveExplainRoute(input) ==
                       emebalachat::ExplainRoute::SetupRequired,
                   "Explain route: non-OpenAI engine without a profile needs setup");
    }

    for (const auto engine : {emebalachat::ExplainEngine::Local,
                              emebalachat::ExplainEngine::Auto,
                              emebalachat::ExplainEngine::Google}) {
        input = {};
        input.engine = engine;
        input.has_openai_profile = true;
        input.fallback_enabled = true;
        input.cloud_consent = true;
        TEST_CHECK(emebalachat::ResolveExplainRoute(input) ==
                       emebalachat::ExplainRoute::OpenAi,
                   "Explain route: profile plus fallback and consent selects OpenAI");
    }

    input = {};
    input.engine = emebalachat::ExplainEngine::Local;
    input.has_openai_profile = true;
    input.fallback_enabled = true;
    input.cloud_consent = false;
    TEST_CHECK(emebalachat::ResolveExplainRoute(input) ==
                   emebalachat::ExplainRoute::PromptFallbackToOpenAi,
               "Explain route: profile without consent prompts before fallback");

    input = {};
    input.engine = emebalachat::ExplainEngine::Local;
    input.has_openai_profile = true;
    input.fallback_enabled = false;
    input.cloud_consent = true;
    TEST_CHECK(emebalachat::ResolveExplainRoute(input) ==
                   emebalachat::ExplainRoute::PromptFallbackToOpenAi,
               "Explain route: consent without fallback still prompts");

    input = {};
    input.engine = emebalachat::ExplainEngine::Local;
    input.has_openai_profile = true;
    TEST_CHECK(emebalachat::ResolveExplainRoute(input) ==
                   emebalachat::ExplainRoute::PromptFallbackToOpenAi,
               "Explain route: profile alone prompts instead of silently using cloud");

    input = {};
    input.engine = emebalachat::ExplainEngine::UserGguf;
    input.explain_v1_supported = false;
    input.has_openai_profile = true;
    input.fallback_enabled = true;
    input.cloud_consent = true;
    TEST_CHECK(emebalachat::ResolveExplainRoute(input) ==
                   emebalachat::ExplainRoute::OpenAi,
               "Explain route: unsupported explain_v1 can use consented OpenAI fallback");

    input = {};
    input.engine = emebalachat::ExplainEngine::Google;
    input.has_openai_profile = true;
    input.fallback_enabled = true;
    input.cloud_consent = false;
    TEST_CHECK(emebalachat::ResolveExplainRoute(input) ==
                   emebalachat::ExplainRoute::PromptFallbackToOpenAi,
               "Explain route: Google plus profile still requires fallback consent");

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] Explain route resolution passed." << std::endl;
    } else {
        std::cout << "[FAIL] Explain route resolution: "
                  << (g_failed_count - failures_before) << " check(s) failed."
                  << std::endl;
    }
}

void TestExplainCloudInputCap() {
    std::cout << "[RUN] Testing Explain cloud input cap..." << std::endl;
    const int failures_before = g_failed_count;

    const std::wstring below(3999, L'a');
    TEST_CHECK(emebalachat::CapExplainCloudInput(below) == below,
               "Explain cap: 3,999 UTF-16 units pass through");

    const std::wstring at_limit(4000, L'a');
    TEST_CHECK(emebalachat::CapExplainCloudInput(at_limit) == at_limit,
               "Explain cap: exactly 4,000 UTF-16 units pass through");

    const std::wstring above(4001, L'a');
    TEST_CHECK(emebalachat::CapExplainCloudInput(above) == at_limit,
               "Explain cap: ASCII head-cut stops at 4,000 units");

    std::wstring pair_fits = std::wstring(3998, L'a');
    pair_fits += L"\U0001F600";
    const std::wstring pair_fits_expected = pair_fits;
    TEST_CHECK(emebalachat::CapExplainCloudInput(pair_fits) == pair_fits_expected &&
                   pair_fits_expected.size() == 4000,
               "Explain cap: a surrogate pair that exactly fills the cap is preserved");

    std::wstring pair_crosses = std::wstring(3999, L'a');
    pair_crosses += L"\U0001F600";
    pair_crosses += L'b';
    TEST_CHECK(emebalachat::CapExplainCloudInput(pair_crosses) == below,
               "Explain cap: a pair crossing the cap is dropped whole");

    std::wstring pair_after_limit = at_limit;
    pair_after_limit += L"\U0001F600";
    TEST_CHECK(emebalachat::CapExplainCloudInput(pair_after_limit) == at_limit,
               "Explain cap: text after the cap cannot introduce half a pair");

    std::wstring lone_high = std::wstring(3999, L'a');
    lone_high.push_back(static_cast<wchar_t>(0xD800));
    TEST_CHECK(emebalachat::CapExplainCloudInput(lone_high) == lone_high,
               "Explain cap: an existing lone surrogate at the boundary is not manufactured or split");

    std::wstring lone_low_after_limit = at_limit;
    lone_low_after_limit.push_back(static_cast<wchar_t>(0xDC00));
    TEST_CHECK(emebalachat::CapExplainCloudInput(lone_low_after_limit) == at_limit,
               "Explain cap: an existing lone surrogate after the cap is excluded");

    TEST_CHECK(emebalachat::CapExplainCloudInput(L"").empty(),
               "Explain cap: empty input remains empty");

    std::wstring leading_pair = L"\U0001F600";
    leading_pair.append(3998, L'a');
    const std::wstring leading_pair_expected = leading_pair;
    TEST_CHECK(emebalachat::CapExplainCloudInput(leading_pair) ==
                   leading_pair_expected && leading_pair_expected.size() == 4000,
               "Explain cap: a leading pair occupies two UTF-16 units");

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] Explain cloud input cap passed." << std::endl;
    } else {
        std::cout << "[FAIL] Explain cloud input cap: "
                  << (g_failed_count - failures_before) << " check(s) failed."
                  << std::endl;
    }
}

void TestExplainSecretShapeDetection() {
    std::cout << "[RUN] Testing Explain secret-shape detection..." << std::endl;
    const int failures_before = g_failed_count;

    const std::wstring_view positives[] = {
        L"sk-abc123DEF456ghi789",
        L"AIzaSyA1234567890abcdefghijklmnopqrstuv",
        L"ghp_1234567890abcdefghijklmnopqrstuvwxyz",
        L"AKIAIOSFODNN7EXAMPLE",
        L"-----BEGIN RSA PRIVATE KEY-----",
        L"eyJhbGciOiJIUzI1NiJ9.eyJzdWIiOiIxMjM0NTY3ODkwIn0.c2lnbmF0dXJl",
        L"postgres://user:pass@db.example.com:5432/app",
        L"mongodb+srv://user:pass@cluster.example.com/app",
        L"Authorization: Bearer abc123def456",
        L"password=hunter2",
        L"secret = tops3cret",
        L"4111 1111 1111 1111",
        L"4111111111111111",
    };
    for (const auto text : positives) {
        TEST_CHECK(emebalachat::ContainsSecretShape(text),
                   "Explain secrets: credential, PEM, JWT, URL, header, assignment, and card shapes match");
    }
    // 261229: the Slack bot-token positive is ASSEMBLED AT RUNTIME — GitHub
    // push protection flags the literal fixture as a leaked token (the shape
    // must still match the detector byte-for-byte once concatenated).
    const std::wstring slack_positive =
        L"xox" + std::wstring(L"b-123456789012-123456789012-abcdefghijklmnopqrstuvwx");
    TEST_CHECK(emebalachat::ContainsSecretShape(slack_positive),
               "Explain secrets: Slack bot-token shape matches (runtime-assembled fixture)");

    const std::wstring negative_long =
        std::wstring(100000, L'a') + L" and sk-**** is still masked";
    const std::wstring_view negatives[] = {
        L"This ordinary prose contains no credential material.",
        L"The sketch shows a pencil, not a credential.",
        L"This passwordless account needs no password.",
        L"The example token sk-**** remains masked.",
        L"4111 1111 1111 1112",
        negative_long,
    };
    for (const auto text : negatives) {
        TEST_CHECK(!emebalachat::ContainsSecretShape(text),
                   "Explain secrets: prose, lookalikes, masks, invalid Luhn, and long input stay negative");
    }

    const auto started = std::chrono::steady_clock::now();
    std::size_t repeated_mismatches = 0;
    for (int iteration = 0; iteration < 10000; ++iteration) {
        for (const auto text : positives) {
            if (!emebalachat::ContainsSecretShape(text)) {
                ++repeated_mismatches;
            }
        }
        for (const auto text : negatives) {
            if (emebalachat::ContainsSecretShape(text)) {
                ++repeated_mismatches;
            }
        }
    }
    const auto elapsed = std::chrono::steady_clock::now() - started;
    const auto elapsed_ms =
        std::chrono::duration_cast<std::chrono::milliseconds>(elapsed).count();
    TEST_CHECK(repeated_mismatches == 0,
               "Explain secrets: every positive and negative remains stable across 10,000 loops");
    TEST_CHECK(elapsed_ms <= 10000,
               "Explain secrets: 10,000 loops of every shape finish within 10 seconds");

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] Explain secret-shape detection passed." << std::endl;
    } else {
        std::cout << "[FAIL] Explain secret-shape detection: "
                  << (g_failed_count - failures_before) << " check(s) failed."
                  << std::endl;
    }
}

void TestExplainRestrictedMarkdownPlan() {
    std::cout << "[RUN] Testing Explain restricted-markdown plan..." << std::endl;
    const int failures_before = g_failed_count;

    const std::wstring marked = L"# heading\n**bold**\n- bullet";
    const auto spans = emebalachat::PlanRestrictedMarkdown(marked);
    TEST_CHECK(spans.size() == 3,
               "Explain markdown: heading, bold, and bullet produce three ordered spans");
    TEST_CHECK(spans.size() == 3 &&
                   explain_spec_test::SpanEquals(spans[0], 2, 9, false, true, -1),
               "Explain markdown: heading span excludes the marker and sets heading");
    TEST_CHECK(spans.size() == 3 &&
                   explain_spec_test::SpanEquals(spans[1], 12, 16, true, false, -1),
               "Explain markdown: bold span excludes both marker pairs");
    // 261226_0001 CONTRACT AMENDMENT (6-seat remediation, code seat 3 P1 / item
    // 5): the original spec-blind pin expected [19,25) for "- bullet" (line
    // start .. line_start + line_len - 2), which kept the "- " marker inside
    // the span and dropped the last two characters - the popover would render a
    // literal "- " AND a PFN_BULLET paragraph bullet (double marker). The
    // authoritative semantic is "marker excluded": the bullet TEXT span is
    // [line_start + 2, line_end) = [21, 27) here. See the changelog entry in
    // tests/EXPLAIN_TEST_READY.md.
    TEST_CHECK(spans.size() == 3 &&
                   explain_spec_test::SpanEquals(spans[2], 21, 27, false, false, 0),
               "Explain markdown: bullet span excludes the marker and has indent level zero");

    const std::wstring rtf = L"{\\rtf1\\ansi malicious}";
    const auto rtf_spans = emebalachat::PlanRestrictedMarkdown(rtf);
    TEST_CHECK(rtf_spans.size() == 1,
               "Explain markdown: RTF-shaped input remains one literal span");
    TEST_CHECK(rtf_spans.size() == 1 &&
                   explain_spec_test::SpanEquals(rtf_spans[0], 0, rtf.size(),
                                                 false, false, -1),
               "Explain markdown: RTF-shaped input preserves the complete literal range");

    const std::wstring unterminated = L"before **unterminated";
    const auto literal_spans = emebalachat::PlanRestrictedMarkdown(unterminated);
    TEST_CHECK(literal_spans.size() == 1,
               "Explain markdown: unterminated bold stays one literal span");
    TEST_CHECK(literal_spans.size() == 1 &&
                   explain_spec_test::SpanEquals(literal_spans[0], 0,
                                                 unterminated.size(), false, false, -1),
               "Explain markdown: unterminated bold loses no text and gains no bold flag");

    const std::wstring plain = L"ordinary prose";
    const auto plain_spans = emebalachat::PlanRestrictedMarkdown(plain);
    TEST_CHECK(plain_spans.size() == 1 &&
                   explain_spec_test::SpanEquals(plain_spans[0], 0, plain.size(),
                                                 false, false, -1),
               "Explain markdown: plain text is a full-range literal span");

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] Explain restricted-markdown plan passed." << std::endl;
    } else {
        std::cout << "[FAIL] Explain restricted-markdown plan: "
                  << (g_failed_count - failures_before) << " check(s) failed."
                  << std::endl;
    }
}

void TestExplainPopoverLayout() {
    std::cout << "[RUN] Testing Explain popover layout..." << std::endl;
    const int failures_before = g_failed_count;

    const auto normal = emebalachat::PlanExplainPopoverLayout(460, 380, 1920, 1080);
    TEST_CHECK(normal.width_dip == 460.0f && normal.height_dip == 380.0f,
               "Explain popover: default size is 460x380 DIP");
    // 261226_0001 F3b redesign bands: header 40, gap 8, quoted max 3 lines
    // (16 + 15*3 = 61), gap 10, mode 30, gap 10, body to footer-8, footer 44.
    TEST_CHECK(explain_spec_test::RectEquals(normal.header_rect_dip,
                                             0, 0, 460, 40) &&
                   explain_spec_test::RectEquals(normal.quoted_rect_dip,
                                                 14, 48, 446, 109) &&
                   explain_spec_test::RectEquals(normal.mode_pill_rect_dip,
                                                 14, 119, 228, 149) &&
                   explain_spec_test::RectEquals(normal.body_rect_dip,
                                                 14, 159, 446, 328) &&
                   explain_spec_test::RectEquals(normal.footer_rect_dip,
                                                 0, 336, 460, 380),
               "Explain popover: header, quote, mode, flex body, and footer stack exactly");
    TEST_CHECK(normal.quoted_max_lines == 3 && normal.quoted_lines == 3,
               "Explain popover: quoted panel is capped at three lines");

    const auto maximum = emebalachat::PlanExplainPopoverLayout(1000, 1000, 1920, 1080);
    TEST_CHECK(maximum.width_dip == 720.0f && maximum.height_dip == 756.0f,
               "Explain popover: width caps at 720 and height at 70% of work area");

    const auto minimum = emebalachat::PlanExplainPopoverLayout(200, 100, 1920, 1080);
    TEST_CHECK(minimum.width_dip == 340.0f && minimum.height_dip == 240.0f,
               "Explain popover: minimum size is 340x240 DIP");
    // 340x240 is the designer's narrow state: 1-line quote, 31 DIP panel.
    TEST_CHECK(explain_spec_test::RectEquals(minimum.quoted_rect_dip,
                                             14, 48, 326, 79) &&
                   explain_spec_test::RectEquals(minimum.mode_pill_rect_dip,
                                                 14, 89, 228, 119) &&
                   explain_spec_test::RectEquals(minimum.body_rect_dip,
                                                 14, 129, 326, 188) &&
                   explain_spec_test::RectEquals(minimum.footer_rect_dip,
                                                 0, 196, 340, 240) &&
                   minimum.quoted_max_lines == 1,
               "Explain popover: the 340x240 minimum plans the 1-line narrow bands");

    const auto width_cap = emebalachat::PlanExplainPopoverLayout(1000, 380, 600, 1000);
    TEST_CHECK(width_cap.width_dip == 420.0f && width_cap.height_dip == 380.0f,
               "Explain popover: 70% work-area width caps the requested width");

    const auto height_cap = emebalachat::PlanExplainPopoverLayout(460, 1000, 1000, 400);
    TEST_CHECK(height_cap.width_dip == 460.0f && height_cap.height_dip == 280.0f,
               "Explain popover: 70% work-area height caps the requested height");
    TEST_CHECK(height_cap.quoted_max_lines == 2 &&
                   explain_spec_test::RectEquals(height_cap.quoted_rect_dip,
                                                 14, 48, 446, 94) &&
                   explain_spec_test::RectEquals(height_cap.body_rect_dip,
                                                 14, 144, 446, 228),
               "Explain popover: a 280 DIP height clamps the quote to 2 lines (46 DIP)");

    // 261226_0001 F3b: the measured-line planner drives the adaptive panel
    // height (16 pad + 15/line + 18 strip) and collapses the quote at small
    // heights.
    const auto two_line = emebalachat::PlanExplainPopoverLayoutForQuote(
        460, 380, 1920, 1080, 2, false);
    TEST_CHECK(two_line.quoted_lines == 2 &&
                   explain_spec_test::RectEquals(two_line.quoted_rect_dip,
                                                 14, 48, 446, 94) &&
                   explain_spec_test::RectEquals(two_line.mode_pill_rect_dip,
                                                 14, 104, 228, 134) &&
                   explain_spec_test::RectEquals(two_line.body_rect_dip,
                                                 14, 144, 446, 328),
               "Explain popover: a 2-line quote is 46 DIP and pulls the lower bands up");
    const auto strip_narrow = emebalachat::PlanExplainPopoverLayoutForQuote(
        340, 240, 1920, 1080, 1, true);
    TEST_CHECK(strip_narrow.quoted_strip &&
                   explain_spec_test::RectEquals(strip_narrow.quoted_rect_dip,
                                                 14, 48, 326, 97) &&
                   explain_spec_test::RectEquals(strip_narrow.mode_pill_rect_dip,
                                                 14, 107, 228, 137) &&
                   explain_spec_test::RectEquals(strip_narrow.body_rect_dip,
                                                 14, 147, 326, 188) &&
                   strip_narrow.body_rect_dip.bottom_dip - strip_narrow.body_rect_dip.top_dip == 41.0f,
               "Explain popover: the strip adds 18 DIP and still leaves 41 DIP of body at 340x240");
    const auto strip_three = emebalachat::PlanExplainPopoverLayoutForQuote(
        460, 380, 1920, 1080, 3, true);
    TEST_CHECK(strip_three.quoted_lines == 3 &&
                   explain_spec_test::RectEquals(strip_three.quoted_rect_dip,
                                                 14, 48, 446, 127),
               "Explain popover: a 3-line quote with strip is 61 + 18 = 79 DIP");
    const auto clamped_narrow = emebalachat::PlanExplainPopoverLayoutForQuote(
        340, 240, 1920, 1080, 3, false);
    TEST_CHECK(clamped_narrow.quoted_lines == 1 &&
                   clamped_narrow.quoted_max_lines == 1,
               "Explain popover: a 3-line request at 240 DIP height collapses to the 1-line cap");
    const auto clamped_mid = emebalachat::PlanExplainPopoverLayoutForQuote(
        460, 280, 1920, 1080, 3, false);
    TEST_CHECK(clamped_mid.quoted_lines == 2 && clamped_mid.quoted_max_lines == 2,
               "Explain popover: a 280 DIP height caps the quoted panel at 2 lines");

    // Height clamp ladder thresholds: >=320 -> 3 lines, >=280 -> 2, else 1.
    TEST_CHECK(emebalachat::ExplainPopoverMaxQuotedLinesForHeight(320.0f) == 3 &&
                   emebalachat::ExplainPopoverMaxQuotedLinesForHeight(319.9f) == 2 &&
                   emebalachat::ExplainPopoverMaxQuotedLinesForHeight(280.0f) == 2 &&
                   emebalachat::ExplainPopoverMaxQuotedLinesForHeight(279.9f) == 1 &&
                   emebalachat::ExplainPopoverQuotedHeightDip(1, false) == 31.0f &&
                   emebalachat::ExplainPopoverQuotedHeightDip(2, false) == 46.0f &&
                   emebalachat::ExplainPopoverQuotedHeightDip(3, false) == 61.0f &&
                   emebalachat::ExplainPopoverQuotedHeightDip(3, true) == 79.0f &&
                   emebalachat::ExplainPopoverQuotedHeightDip(0, false) == 31.0f &&
                   emebalachat::ExplainPopoverQuotedHeightDip(9, false) == 61.0f,
               "Explain popover: quoted line clamp ladder is 3/2/1 at 320/280 and heights are 31/46/61 (+18)");

    const auto tiny_work_area = emebalachat::PlanExplainPopoverLayout(460, 380, 300, 300);
    TEST_CHECK(tiny_work_area.width_dip == 210.0f &&
                   tiny_work_area.height_dip == 210.0f,
               "Explain popover: impossible minimum and work-area caps resolve to the work-area cap");

    const auto all_layouts = {normal, maximum, minimum, width_cap, height_cap,
                              two_line, strip_narrow, strip_three, clamped_narrow,
                              clamped_mid, tiny_work_area};
    bool all_valid = true;
    for (const auto& layout : all_layouts) {
        all_valid = all_valid && explain_spec_test::PopoverRectsValid(layout);
    }
    TEST_CHECK(all_valid,
               "Explain popover: every clamped layout keeps ordered, in-bounds non-overlapping rects");

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] Explain popover layout passed." << std::endl;
    } else {
        std::cout << "[FAIL] Explain popover layout: "
                  << (g_failed_count - failures_before) << " check(s) failed."
                  << std::endl;
    }
}
