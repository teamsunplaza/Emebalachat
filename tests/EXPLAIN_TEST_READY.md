# Explain SPEC-BLIND Test Readiness

## Scope and status

- Suite: `tests/explain_spec_tests.inc`
- Feature: Emebalachat v0.10.14 Wave 2, Drag **Explain**
- Authoring status: **SUCCESS**
- Runtime status: **BLOCKED** until the implementation symbols below exist and the suite is wired into `tests/run_tests.cpp`.
- This suite was authored without reading any file under `src/`. It exercises pure contracts only: no windows, network, files, or wall-clock-dependent translation behavior.
- The only existing files read for conventions were `tests/261226_unit_c_polish_tests.inc` and `tests/261226_f9_active_desync_tests.inc`.

## Required implementation symbols

All symbols must be visible in namespace `emebalachat` in the translation unit that includes this suite. The implementer may place the declarations in any production header already included by `tests/run_tests.cpp`.

```cpp
namespace emebalachat {

inline constexpr float kSize = 32.0f;
inline constexpr float kShadowPadDip = 8.0f;
inline constexpr float kDividerWidthDip = 1.0f;
inline constexpr float kBarButtonWidthDip = 32.0f;

enum class DragBarAction { None = 0, Translate = 1, Explain = 2 };

struct ExplainRectDip {
    float left_dip;
    float top_dip;
    float right_dip;
    float bottom_dip;
};

struct DragBarLayout {
    bool dual;
    float window_width_dip;
    float window_height_dip;
    ExplainRectDip bar_rect_dip;
    ExplainRectDip translate_rect_dip;
    ExplainRectDip divider_rect_dip;
    ExplainRectDip explain_rect_dip;
};

constexpr DragBarLayout PlanDragBarLayout(bool translate_enabled,
                                          bool explain_enabled);
constexpr DragBarAction HitTestDragBar(const DragBarLayout& layout,
                                       float win_x_dip, float win_y_dip);

bool ShouldExplain(std::wstring_view text);

enum class ExplainEngine { Auto, Local, Google, OpenAi, UserGguf };

struct ExplainRouteInput {
    ExplainEngine engine;
    bool explain_v1_supported;
    bool has_openai_profile;
    bool fallback_enabled;
    bool cloud_consent;
};

enum class ExplainRoute {
    OpenAi,
    LocalUserGguf,
    PromptFallbackToOpenAi,
    SetupRequired,
};

ExplainRoute ResolveExplainRoute(const ExplainRouteInput& input);

std::wstring CapExplainCloudInput(std::wstring_view text);

bool ContainsSecretShape(std::wstring_view text);

struct ExplainMarkdownSpan {
    std::size_t text_begin;
    std::size_t text_end;
    bool bold;
    bool heading;
    int bullet_indent_level;
};

std::vector<ExplainMarkdownSpan> PlanRestrictedMarkdown(std::wstring_view text);

struct ExplainPopoverLayout {
    float width_dip;
    float height_dip;
    ExplainRectDip header_rect_dip;
    ExplainRectDip quoted_rect_dip;
    ExplainRectDip mode_pill_rect_dip;
    ExplainRectDip body_rect_dip;
    ExplainRectDip footer_rect_dip;
    int quoted_max_lines;
};

ExplainPopoverLayout PlanExplainPopoverLayout(float desired_width_dip,
                                              float desired_height_dip,
                                              float work_area_width_dip,
                                              float work_area_height_dip);

} // namespace emebalachat
```

### Fixed black-box choices

These choices fill details that the supplied specification left open:

1. `PlanDragBarLayout(false, false)` returns `dual == false`, a `0 x 0` window, and four zeroed rects.
2. Rect ranges are half-open: left/top are included and right/bottom are excluded.
3. `ExplainMarkdownSpan::text_begin` and `text_end` are UTF-16 code-unit offsets into the input. Markdown marker characters are excluded from `text_range`. Non-bullet spans use `bullet_indent_level == -1`; a top-level bullet uses `0`.
4. The popover mode-pill band is 32 DIP high, immediately below the fixed quoted panel. Its default rect is `[0, width) x [72, 104)`, followed by the flex body and the 36 DIP footer.
5. Popover size clamps first to `340 x 240`, then to `min(720, 70% work-area width)` and `min(desired/default height, 70% work-area height)`. If a tiny work area makes both limits impossible, the work-area maximum wins.
6. `CapExplainCloudInput` is a head-cut only. Existing lone surrogates are preserved when they lie inside the retained prefix; the function never manufactures or splits surrogate pairs.

## Layer intent and expected checks

`TEST_CHECK` call sites and executed checks differ because the eligibility, hit-test, and secret suites use fixed-size loops.

| Test function | Layer and intent | Executed `TEST_CHECK` count |
| --- | --- | ---: |
| `TestExplainDragBarLayoutAndConstants` | Pins the four DIP constants, hidden-layout semantics, single-button layouts, dual layout, all rect coordinates, and stable enum values. | 14 |
| `TestExplainDragBarHitTesting` | Exercises inclusive/exclusive boundaries, divider and halo rejection, single-button modes, hidden mode, and a deterministic 15,552-point grid against a half-open rect oracle. | 36 |
| `TestExplainEligibility` | Accepts same-language prose, single words, and mixed-script technical text; rejects blank, numeric, emoji, punctuation, URL, and SIGINT guard inputs. | 17 |
| `TestExplainRouteResolution` | Covers direct OpenAI, explain_v1 user GGUF, setup-required cases, consented fallback, and prompt-required fallback. | 14 |
| `TestExplainCloudInputCap` | Covers 3,999/4,000/4,001-unit inputs, pairs that fit or cross the cap, leading pairs, existing lone surrogates, and empty input. | 10 |
| `TestExplainSecretShapeDetection` | Covers every required positive and negative shape, invalid Luhn input, a 100,000-character negative, 10,000 repeated loops of every case, and a 10-second bound. | 22 |
| `TestExplainRestrictedMarkdownPlan` | Covers heading, bold, bullet ranges and flags, literal RTF-shaped input, unterminated bold, and plain text. | 9 |
| `TestExplainPopoverLayout` | Covers default, minimum, width cap, height cap, tiny-work-area precedence, fixed bands, flex body, footer, three-line quote limit, and rect ordering. | 9 |
| **Total** | Eight deterministic test functions. | **131** |

There are **63 textual `TEST_CHECK(` call sites**. Fixed loop expansions produce the **131 executed checks** listed above.

## Exact wiring snippet

After the implementation symbols compile and link, add the include alongside the other `.inc` test includes in `tests/run_tests.cpp`:

```cpp
#include "explain_spec_tests.inc"
```

Then call all eight functions from the existing test-main sequence, after the harness globals and `TEST_CHECK` are available:

```cpp
TestExplainDragBarLayoutAndConstants();
TestExplainDragBarHitTesting();
TestExplainEligibility();
TestExplainRouteResolution();
TestExplainCloudInputCap();
TestExplainSecretShapeDetection();
TestExplainRestrictedMarkdownPlan();
TestExplainPopoverLayout();
```

No change to `tests/run_tests.cpp` was made by this authoring unit.

## Acceptance command

Once wired, run the project-standard core test command from the repository root:

```powershell
.\build\run_tests.exe
```

Acceptance requires `Failures: 0` and `>>> ALL CORE TESTS PASSED SUCCESSFULLY! <<<`. The suite-specific output lines must report `[PASS]` for all eight functions.


## Changelog

### 2026-12-26 — bullet span contract amendment (261226_0001 6-seat remediation, item 5)

- `TestExplainRestrictedMarkdownPlan` line for the bullet span: expected `[19, 25)` -> `[21, 27)` for the input `"# heading\n**bold**\n- bullet"`.
- Reason: the original pin kept the `"- "` marker inside the span (`text_begin = line_start`) and trimmed two units off the END (`line_start + line_len - 2`), contradicting the same check's description ("bullet span excludes the marker"). A renderer applying both the span text and a paragraph bullet would show `- - bullet` and lose the last two characters.
- Authoritative semantic (implemented in `PlanRestrictedMarkdown`): the marker is excluded from the text span, exactly like the heading (`# `) and bold (`**`) markers: `text_begin = first content character after "- "`, `text_end = end of line (CR excluded)`. `bullet_indent_level` stays `leading blanks / 2` (`0` for a top-level bullet).
