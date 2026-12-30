#pragma once

// ---------------------------------------------------------------------------
// explain_popover_window — 261226_0001 Wave 2 Unit E
// (v0.10.14 blueprint §2.5): the dedicated Explain popover.
// 261226_0001 F3b (v0.10.14 fix unit): designer Explain-popover redesign
// (docs/261226_0001_session_v0.10.14-implementation/prototypes/popover/
// design-spec.md, authoritative). Layout, control states, card/shadow recipe,
// high-contrast and RTL rules follow that spec; the behavior contracts of the
// W2 security remediation (5 wake-up messages, monotonic gen guard, latest-only
// delta slot, restricted markdown spans, pin/dismiss semantics, OwnsPoint,
// ShutdownDestroy) are unchanged.
//
// A WS_POPUP | WS_CLIPCHILDREN, WS_EX_TOPMOST | WS_EX_TOOLWINDOW window (plus
// WS_THICKFRAME on Windows 10 only). Card 460x380 DIP default, 340x240 DIP
// minimum, capped at 720 DIP wide and 70% of the work area tall (the clamp
// ladder is untouched). On Windows 10 the WINDOW is the card plus a 2 x 6 DIP
// shadow halo (kExplainPopoverShadowPadDip); the card coordinate space is
// translated by 6 DIP and the halo maps to resize borders in WM_NCHITTEST. On
// Windows 11 the DWM native frame owns the elevation, so the halo collapses to
// 0 (the card fills the window) and a 1 DIP specular rim replaces the software
// shadow (261227 2E, audit §2.2 P1-10).
// 261227 FR-W2-C F-2: the popover is CONTENT-SIZED and never user-resizable, so
// the Windows 11 path (the same SupportsWin11WindowChrome gate that sets
// pad = 0) creates it without WS_THICKFRAME (and it never carried
// WS_MAXIMIZEBOX). With pad = 0 a thick frame left every client pixel HTCLIENT
// and made the resize borders unreachable; dropping the frame removes that dead
// affordance. The header drag (WM_LBUTTONDOWN -> WM_NCLBUTTONDOWN HTCAPTION)
// moves the window on both paths. Windows 10 keeps WS_THICKFRAME: there the
// 6 DIP halo is a real, hit-testable resize border.
//
// Card bands (DIP, card space):
//   header (40)        explain icon 16 @ (14,12) + title (11 pt / 600, x 36)
//                      + provenance chip (h 20, r 6) + pin pill (h 26,
//                      w - 46 - pw .. w - 46) + close 26x26 @ (w - 40, 7)
//   gap (8)
//   quoted source      x 14..w-14, adaptive height 31 / 46 / 61 (16 pad +
//                      15 x lines, clamped to 3 by card height: >=320 -> 3,
//                      >=280 -> 2, else 1), +18 with a truncation / user-GGUF
//                      strip, 3 DIP accent source rail
//   gap (10)
//   mode pills (30)    segmented container 214x30 r 8 at x 14, segments 68x24
//                      r 5, gap 2, inset 3
//   gap (10)
//   body (flex)        RichEdit50W (msftedit.dll, multiline EDIT fallback),
//                      x 14..w-14, bottom = footer top - 8; RESTRICTED markdown
//                      through explicit EM_SETCHARFORMAT spans (never RTF
//                      stream-in, HTML or a browser control); heading 12 pt
//                      (yHeight 240) accent, bullet indent 12 DIP (240 twips)
//   footer (44)        buttons h 26 at +9: Copy 58 left; right cluster
//                      Simpler 56 / Detailed 54 / View-translation 104 accent
//                      filled (8 DIP gaps); Streaming: Cancel 52 left + right
//                      spinner 14 + status. Non-pinned states use measured
//                      widths (configure / use-once) and never clip a label.
//
// Thread-safe marshal: five pure (0,0) wake-ups kMsgExplainShow..kMsgExplainError
// (WM_APP + 0x700..0x704, the reserved band) each drain their own mutex-guarded
// by-value deque with a monotonic request generation guard.
//
// Pure contract (headless-tested by tests/explain_spec_tests.inc):
//   ExplainPopoverLayout / PlanExplainPopoverLayout
//   PlanExplainPopoverLayoutForQuote
//   PlanExplainPopoverHeader / PlanExplainPopoverModePills /
//   PlanExplainPopoverFooter / MeasureExplainLabelWidthDip
//   ExplainMarkdownSpan  / PlanRestrictedMarkdown
// ---------------------------------------------------------------------------

#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

#include <windows.h>
#include <d2d1.h>
#include <dwrite.h>

#include "../i18n.hpp"
#include "../openai_compatible_client.hpp" // ExplainPromptMode / ExplainPromptDetail
#include "anim_scheduler.hpp"              // 261227 2E: shared motion scheduler
#include "drag_icon.hpp" // ExplainRectDip (the shared DIP rect contract)

namespace emebalachat {

// What the popover is showing.
enum class ExplainPopoverState {
    Streaming,       // live SSE text in the body, footer = Cancel + status
    Complete,        // finished, footer = Copy / Simpler / Detailed / View translation
    SetupRequired,   // no OpenAI profile: ExplainNotSupportedEngine + setup actions
    PromptFallback,  // OpenAI profile exists, consent/fallback off: ask first
    Error,           // a failure notice in the body
    // 261226_0001 (SEC-04 §3): the accidental-secret pre-flight paused the run.
    // Default action is Cancel (dismiss); only an explicit confirm egresses.
    SecretWarning,
    // 261229_0003 B U7: the clipboard-image consent offer. A captured picture
    // NEVER egresses on capture: this card names the destination host + explain
    // model and the privacy line; footer = Cancel (default, drops the staged
    // image) + ExplainImageConfirm (proceeds with the existing run).
    ImageConsent,
    // 261229_0003 B U7: an image payload reached the gate but the explain model
    // is empty or the vision probe resolved non-capable. Body = the vision
    // requirement; footer = the jump action that opens the OpenAI settings.
    VisionRequired,
    // 261230 (vision trust): an image payload reached the vision gate and the
    // catalog probe returned UNKNOWN (transport failure, non-2xx, unparseable
    // catalog, or the model absent from the catalog) for an untrusted
    // (origin, model) pair. Body = the trust wording (never claims the model
    // lacks vision); footer = Cancel (default, honest refusal card, zero
    // egress) + the accent trust confirm.
    VisionTrust,
};

// ---- pure layout contract (blueprint §2.5 + F3b redesign §1-§2) -----------

// A DIP rect (half-open: left/top included, right/bottom excluded).
struct ExplainPopoverLayout {
    float width_dip;
    float height_dip;
    ExplainRectDip header_rect_dip;
    ExplainRectDip quoted_rect_dip;
    ExplainRectDip mode_pill_rect_dip; // the segmented container (214 wide)
    ExplainRectDip body_rect_dip;
    ExplainRectDip footer_rect_dip;
    int quoted_max_lines;              // lines allowed by the card height
    int quoted_lines;                  // lines planned for the quote panel
    bool quoted_strip;                 // +18 DIP strip reserved in the panel
};

inline constexpr float kExplainPopoverDefaultWidthDip = 460.0f;
inline constexpr float kExplainPopoverDefaultHeightDip = 380.0f;
inline constexpr float kExplainPopoverMinWidthDip = 340.0f;
inline constexpr float kExplainPopoverMinHeightDip = 240.0f;
inline constexpr float kExplainPopoverMaxWidthDip = 720.0f;
inline constexpr float kExplainPopoverWorkAreaHeightRatio = 0.70f;

// F3b band constants (design-spec §1). The old fixed 34/2/36/32/36 stack with
// 8 DIP side padding is replaced by the designer's 40/8/adaptive/30/44 stack
// with 14 DIP side padding and a 6 DIP shadow halo.
inline constexpr float kExplainPopoverShadowPadDip = 6.0f;
// 261227 2E (audit §2.2 P1-10): on Windows 11 the DWM native frame already
// draws the popup's rounded corners, 1px border and drop shadow, so the 6 DIP
// software shadow moat is redundant opaque pixels there. Win11+ collapses the
// halo to 0 (the card fills the window) and a 1 DIP specular rim replaces the
// software halo; Windows 10 keeps the full 6 DIP moat unchanged.
inline constexpr float kExplainPopoverWin11RimDip = 1.0f;
inline constexpr float kExplainPopoverHeaderHeightDip = 40.0f;
inline constexpr float kExplainPopoverQuotedGapDip = 8.0f;
inline constexpr float kExplainPopoverQuotedHeightDip = 31.0f; // 1-line base: 16 pad + 15
inline constexpr float kExplainPopoverQuotedLineHeightDip = 15.0f;
inline constexpr float kExplainPopoverQuotedStripHeightDip = 18.0f;
inline constexpr float kExplainPopoverModeGapDip = 10.0f;      // quoted -> pills
inline constexpr float kExplainPopoverModeBarHeightDip = 30.0f;
inline constexpr float kExplainPopoverModeContainerWidthDip = 214.0f;
inline constexpr float kExplainPopoverModeSegmentWidthDip = 68.0f;
inline constexpr float kExplainPopoverModeSegmentHeightDip = 24.0f;
inline constexpr float kExplainPopoverModeSegmentGapDip = 2.0f;
inline constexpr float kExplainPopoverModeInsetDip = 3.0f;
// 261231: horizontal slack reserved on each side of a mode-pill label so a
// measured label never renders hard against the segment edge (the 4th
// "Image translate" segment widens from the 68 DIP base by this budget).
inline constexpr float kExplainPopoverModeSegmentTextInsetDip = 6.0f;
inline constexpr float kExplainPopoverBodyGapDip = 10.0f;      // pills -> body
inline constexpr float kExplainPopoverBodyBottomInsetDip = 8.0f;
inline constexpr float kExplainPopoverFooterHeightDip = 44.0f;
inline constexpr float kExplainPopoverFooterButtonTopDip = 9.0f;
inline constexpr float kExplainPopoverFooterButtonHeightDip = 26.0f;
inline constexpr float kExplainPopoverFooterButtonGapDip = 8.0f;
inline constexpr float kExplainPopoverSidePaddingDip = 14.0f;
inline constexpr int kExplainPopoverQuotedMaxLines = 3;

// Quoted line clamp by card height (spec §1): >=320 -> 3, >=280 -> 2, else 1.
inline constexpr int ExplainPopoverMaxQuotedLinesForHeight(float height_dip) noexcept {
    return height_dip >= 320.0f ? 3 : (height_dip >= 280.0f ? 2 : 1);
}

// Quoted panel height: 16 DIP pad + 15 DIP per line (1..3) + 18 DIP strip.
inline constexpr float ExplainPopoverQuotedHeightDip(int lines, bool has_strip) noexcept {
    const int clamped = lines < 1
                            ? 1
                            : (lines > kExplainPopoverQuotedMaxLines ? kExplainPopoverQuotedMaxLines
                                                                     : lines);
    return 16.0f + kExplainPopoverQuotedLineHeightDip * static_cast<float>(clamped) +
           (has_strip ? kExplainPopoverQuotedStripHeightDip : 0.0f);
}

// RTL-safe mirror of a rect inside `width_dip` (spec §9): x' = w - x - width.
inline constexpr ExplainRectDip ExplainMirrorRectX(const ExplainRectDip& r,
                                                   float width_dip) noexcept {
    return ExplainRectDip{width_dip - r.right_dip, r.top_dip,
                          width_dip - r.left_dip, r.bottom_dip};
}

// Pure popover layout. Clamp ladder (blueprint §2.5, fixed by the spec-blind
// tests): first raise the request to the 340x240 minimum, then cap it at
// min(720, 70% work-area width) and min(height, 70% work-area height). When a
// tiny work area makes both limits impossible the work-area maximum wins.
// `PlanExplainPopoverLayout` plans the MAXIMUM quote lines the clamped height
// allows; `PlanExplainPopoverLayoutForQuote` takes the measured line count and
// the strip flag the renderer actually shows.
ExplainPopoverLayout PlanExplainPopoverLayout(float desired_width_dip,
                                              float desired_height_dip,
                                              float work_area_width_dip,
                                              float work_area_height_dip);

ExplainPopoverLayout PlanExplainPopoverLayoutForQuote(float desired_width_dip,
                                                      float desired_height_dip,
                                                      float work_area_width_dip,
                                                      float work_area_height_dip,
                                                      int quote_lines,
                                                      bool has_strip);

// Header geometry (card space, LTR): explain icon 16 @ (14,12), title from x36,
// provenance chip h 20 (r 6) starting 8 DIP after the measured title (72 DIP for
// the Korean title), pin pill h 26 ending at w-46, close 26x26 @ (w-40, 7).
struct ExplainPopoverHeaderPlan {
    ExplainRectDip icon_rect_dip;
    ExplainRectDip title_rect_dip;
    ExplainRectDip chip_rect_dip;
    bool has_chip;
    ExplainRectDip pin_rect_dip;
    ExplainRectDip close_rect_dip;
};

ExplainPopoverHeaderPlan PlanExplainPopoverHeader(float width_dip, float title_width_dip,
                                                  float chip_label_width_dip, bool has_chip,
                                                  float pin_label_width_dip);

// Mode pills: band 30, container 214x30 at `left_dip`, segments 68x24 r 5,
// gap 2, inset 3 (left-anchored, never three equal full-width buttons).
// 261231 (CEO F5): an image run on the OpenAI-compatible route gains a 4th
// "Image translate" segment (container widens to 284 DIP); every other run
// keeps the 3-segment 214 DIP control (`segment_count` is 3 unless gated on).
// 261231 FIX 3: when `image_segment_label_width_dip` exceeds the 68 DIP base
// minus the text insets, ONLY the 4th segment widens (the 3-segment geometry
// is untouched), so the longer EN label is never hard-clipped.
struct ExplainPopoverModePlan {
    ExplainRectDip container_rect_dip;
    ExplainRectDip segment_rects_dip[4];
    int segment_count = 3;
};

// `right_dip` clamps the container right edge when a sub-minimum work area
// shrinks the card under the natural 214 DIP (0 = natural width).
// `image_translate` plans the gated 4th segment (261231 CEO F5); it is false
// for every non-image / non-OpenAI run, which therefore never renders the pill.
ExplainPopoverModePlan PlanExplainPopoverModePills(float left_dip, float top_dip,
                                                   float right_dip = 0.0f,
                                                   bool image_translate = false,
                                                   float image_segment_label_width_dip = 0.0f);

// Footer (F3b): buttons h 26 at footer_top + 9, side padding 14, gaps 8.
// Action ids map 1:1 onto the popover's existing behavior contracts.
enum class ExplainFooterAction {
    Copy = 1,
    Simpler,
    Detailed,
    ViewTranslation,
    Cancel,
    Configure,
    UseOnce,
    // 261229_0003 B U7: the image-consent confirm button (ExplainImageConfirm).
    ImageConfirm,
    // 261229_0003 B U7: the vision-required jump action (ExplainNeedsVisionAction)
    // — the SAME OpenAI-settings opener as Configure, with its own label.
    ConfigureExplainModel,
    // 261230 (vision trust): the unknown-vision trust confirm button
    // (ExplainVisionUnknownTrust) — an accent CTA like ImageConfirm.
    VisionTrustConfirm,
};

struct ExplainFooterButtonPlan {
    ExplainFooterAction action;
    ExplainRectDip rect_dip;
    bool primary;
    bool icon; // leading vector glyph (copy / check, swap)
};

struct ExplainFooterPlan {
    int button_count;
    ExplainFooterButtonPlan buttons[7];
    bool show_status; // Streaming: spinner 14 + status text cluster on the right
    ExplainRectDip spinner_rect_dip;
    ExplainRectDip status_rect_dip;
};

// Measured label widths (DIP) driving the footer widths. Pinned designer widths
// (58 / 56 / 54 / 104 / 52) are the natural width and grow only when a label
// (another locale, or the copied feedback) would otherwise not fit.
struct ExplainFooterLabelWidthsDip {
    float copy;
    float simpler;
    float detailed;
    float view_translation;
    float cancel;
    float configure;
    float use_once;
    float status;
    float image_confirm; // 261229_0003 B U7: the image-consent confirm label
    float image_explain; // 261229_0003 B U7: the consent card's secondary label
    float configure_explain_model; // 261229_0003 B U7: the vision-required action label
    float vision_trust_confirm; // 261230: the unknown-vision trust confirm label
};

ExplainFooterPlan PlanExplainPopoverFooter(float width_dip, float footer_top_dip,
                                           ExplainPopoverState state,
                                           const ExplainFooterLabelWidthsDip& label_widths);

// Shared DirectWrite label measurement (DIP) used by the popover layout and the
// footer-fit test: the exact idiom the renderer uses. `size_pt` is the DWrite
// point size (converted to DIP at 4/3), `weight` the DWRITE_FONT_WEIGHT value,
// `line_height_dip` 0 = default line spacing, >0 = exact line spacing.
float MeasureExplainLabelWidthDip(IDWriteFactory* factory, const std::wstring& text,
                                  float size_pt, int weight, float line_height_dip = 0.0f);

// 261226_0001 remediation (code seat 1 P0, item 1): the pure PLACEMENT of the
// popover. The window is anchored near the cursor (the selection site) in
// physical pixels and clamped inside the monitor work rect (4 DIP margin), so
// DrainShow/ApplyShow can present it at a computed screen position with
// SWP_NOACTIVATE | SWP_SHOWWINDOW instead of leaving it hidden at (0,0).
struct ExplainPopoverPlacement {
    int x_px;
    int y_px;
};

ExplainPopoverPlacement PlanExplainPopoverPlacement(int anchor_x_px, int anchor_y_px,
                                                    int width_px, int height_px,
                                                    const RECT& work_px);

// ---- pure restricted-markdown contract (§2.5) ------------------------------

// One formatting span over the UTF-16 input. text_begin/text_end are UTF-16
// code-unit offsets (half-open); markdown markers are excluded from the range.
// bullet_indent_level is -1 for non-bullet spans and 0 for a top-level bullet.
struct ExplainMarkdownSpan {
    std::size_t text_begin;
    std::size_t text_end;
    bool bold;
    bool heading;
    int bullet_indent_level;
};

// Restricted markdown ONLY: '#' headings, **bold** pairs and '- ' bullets.
// Every other byte (including RTF-shaped "{\rtf1...}" text) stays literal: the
// popover renders plain Unicode text and applies CHARFORMAT2W spans from this
// plan, so a hostile string can never become a rich-text control word.
std::vector<ExplainMarkdownSpan> PlanRestrictedMarkdown(std::wstring_view text);

// ---- shared D2D vector glyph (no emoji font dependency) --------------------

namespace ui {
void DrawExplainIcon(ID2D1RenderTarget* rt, const D2D1_RECT_F& rect,
                     const D2D1_COLOR_F& color, float stroke_dip);
} // namespace ui

// ---- thread-safe marshal messages (WM_APP + 0x700..0x704, reserved) --------

inline constexpr UINT kMsgExplainShow = WM_APP + 0x700;
inline constexpr UINT kMsgExplainDelta = WM_APP + 0x701;
inline constexpr UINT kMsgExplainDone = WM_APP + 0x702;
inline constexpr UINT kMsgExplainDismiss = WM_APP + 0x703;
inline constexpr UINT kMsgExplainError = WM_APP + 0x704;

// What the popover asks the owner (main.cpp) to do. Every action is a request;
// the owner decides the route/consent again from its own config snapshot.
struct ExplainPopoverCallbacks {
    // Start (or restart) the explanation for `gen` in (mode, detail). Fires on
    // the GUI thread; the owner submits the job to its explain worker.
    std::function<void(uint64_t gen, ExplainPromptMode mode,
                       ExplainPromptDetail detail)> on_request;
    std::function<void(uint64_t gen)> on_cancel;
    std::function<void(uint64_t gen)> on_view_translation;
    // The SetupRequired card's [OpenAI-compatible settings...] deep link and
    // the PromptFallback card's [Explain with {p}] one-shot consent grant.
    std::function<void()> on_configure_openai;
    // 261226_0001 remediation (code seat 2 P1, item 4): the one-shot consent
    // click carries the user's CURRENT mode/detail selection so a PromptFallback
    // / secret-warning confirm never silently drops Simpler/Detailed.
    // 261226_0001 final security remediation (item 1 HIGH): it also carries the
    // canonical origin the card DISPLAYED (consented_origin) so the owner can
    // reject a confirm whose live endpoint no longer matches what was shown.
    std::function<void(uint64_t gen, ExplainPromptMode mode, ExplainPromptDetail detail,
                       std::wstring consented_origin)> on_use_openai_once;
    // 261229_0003 B U7: the clipboard-image consent card's confirm. Carries the
    // current mode/detail selection like on_use_openai_once; the owner reads the
    // staged attachment mirror for `gen` and re-submits with the consent flag.
    std::function<void(uint64_t gen, ExplainPromptMode mode,
                       ExplainPromptDetail detail)> on_confirm_image;
    // 261230 (vision trust): the unknown-vision trust card's confirm. The
    // owner persists the (origin, model) trust decision and re-submits the
    // staged attachment under the EXISTING image consent rules.
    std::function<void(uint64_t gen, ExplainPromptMode mode,
                       ExplainPromptDetail detail)> on_confirm_vision_trust;
    // 261230 (vision trust): the unknown-vision trust card's decline (Cancel).
    // The owner drops the staged attachment (zero egress) and shows the honest
    // refusal card.
    std::function<void(uint64_t gen)> on_decline_vision_trust;
    std::function<void()> on_dismissed;
};

// The show payload (by value into the show deque).
struct ExplainShowPayload {
    uint64_t gen = 0;
    ExplainPopoverState state = ExplainPopoverState::Streaming;
    std::wstring source_text;    // quoted source panel (max 3 lines)
    bool truncated = false;      // ExplainInputTruncated strip
    bool user_gguf_caveat = false; // ExplainUserGgufCaveat strip
    std::wstring engine_label;   // provenance chip (model id / "Ollama")
    std::wstring provider_label; // provider name for the fallback prompt
    // 261226_0001 final security remediation (item 1 HIGH): the canonical
    // endpoint origin this card DISPLAYS (empty for cards that name no host).
    std::wstring consented_origin;
    std::wstring initial_body;   // error text / explanatory notice
    // 261230: the image consent offer came from SCREEN pixels (the viewer put
    // nothing on the clipboard), so the card uses the screen-region wording.
    bool screen_capture = false;
    // 261230 review (consent card honesty): pixel dimensions of the capture
    // the card is offering (0 = not stated). The ImageConsent card appends
    // "<w> × <h>" to its provider line when both are positive, so an expanded
    // element capture visibly differs from a sliver.
    int capture_w = 0;
    int capture_h = 0;
    // 261231 (CEO F5): true only for an IMAGE run whose dispatch route is
    // OpenAI-compatible. Gates the 4th "Image translate" mode pill; every other
    // run leaves it false so the pill never renders (no error card, no egress).
    bool image_translate_allowed = false;
};

// 261230: the screen-region consent string is ONE StringId carrying two lines
// ("title\nbody"). These pure splitters keep the title/body decoding in one
// place and headless-testable.
inline std::wstring ExplainScreenOfferTitle(std::wstring_view offer) {
    const std::size_t nl = offer.find(L'\n');
    return std::wstring(offer.substr(0, nl));
}
inline std::wstring ExplainScreenOfferBody(std::wstring_view offer) {
    const std::size_t nl = offer.find(L'\n');
    if (nl == std::wstring_view::npos) {
        return std::wstring();
    }
    std::size_t start = nl + 1;
    while (start < offer.size() &&
           (offer[start] == L'\n' || offer[start] == L'\r')) {
        ++start;
    }
    return std::wstring(offer.substr(start));
}

// 261230 review (consent card honesty): the ImageConsent provider line's
// " · W × H" suffix. Empty when either dimension is 0 (not stated). The
// digits are %d (locale-neutral ASCII) and the sign is U+00D7, so the string
// needs no translation and no new StringId (EnumCount untouched).
inline std::wstring FormatExplainCaptureDims(int width, int height) {
    if (width <= 0 || height <= 0) {
        return std::wstring();
    }
    wchar_t buf[48] = {};
    swprintf_s(buf, L"%d \u00D7 %d", width, height);
    return std::wstring(buf);
}

class ExplainPopoverWindow {
public:
    ExplainPopoverWindow() = default;
    ~ExplainPopoverWindow();

    bool Create(HINSTANCE hInstance);
    void Destroy();

    // 261226_0001 (blueprint §2.5): the shutdown-sweep entry (GUI thread).
    static void ShutdownDestroy();

    HWND GetHwnd() const { return hwnd_; }
    bool IsVisible() const { return hwnd_ != nullptr && ::IsWindowVisible(hwnd_) != FALSE; }
    bool IsPinned() const { return pinned_; }

    // 261226_0001 (blueprint §2.5 hook exemption): true when `pt` (screen
    // pixels) is inside our popover or one of its child controls. Mirrors
    // OwnLanguagePaletteWindowAtPoint.
    static bool OwnsPoint(POINT pt);

    void SetCallbacks(ExplainPopoverCallbacks callbacks);

    // 261227 1I: re-apply the active theme/HC colors and body font.
    // 261227 2E (W1R4-05): also re-resolves the locale-driven RTL flag,
    // re-measures the label widths and rebuilds the DPI-derived body font
    // (shared RelayoutForLocaleAndDpi path), so a pinned popover follows
    // theme, HC, DPI and UI-locale changes.
    void RefreshTheme();

    // Thread-safe producers. Each stores a by-value payload in its own
    // mutex-guarded deque and posts the matching pure (0,0) wake-up.
    void PostShow(ExplainShowPayload payload);
    void PostDelta(uint64_t gen, std::wstring cumulative);
    void PostDone(uint64_t gen, std::wstring content);
    void PostError(uint64_t gen, std::wstring detail);
    void PostDismiss();

    // The active generation (the last Show accepted). Exposed for the owner's
    // stale-result bookkeeping.
    uint64_t ActiveGeneration() const { return active_gen_; }

    // 261226_0001 remediation (item 1): the show-state test seam - the state
    // the last accepted Show applied (valid only while IsVisible()).
    ExplainPopoverState StateForTest() const { return state_; }
    // The last placement the window was presented at (screen pixels); exposed
    // for the show-state test that a real ApplyShow presented the HWND.
    RECT LastPresentedRectForTest() const { return presented_rect_; }

    // ---- 261226_0001 F3b test seams (frame capture + layout inspection) ----
    // Headless capture mode: ApplyShow applies state/text/layout but never
    // shows or moves the window (zero screen intrusion for the frame test).
    void SetHeadlessForTest(bool headless) { headless_for_test_ = headless; }
    ExplainPopoverLayout LayoutForTest() const { return card_layout_; }
    // 261227 2E: the effective shadow-halo pad in DIP (0 on Windows 11 where
    // the DWM frame owns the elevation, 6 on Windows 10). Test seam so frame
    // captures size the window from the live pad instead of a hardcoded 6.
    float ShadowPadDipForTest() const { return shadow_pad_dip_; }
    ExplainPopoverHeaderPlan HeaderPlanForTest() const { return header_plan_; }
    ExplainPopoverModePlan ModePlanForTest() const { return mode_plan_; }
    ExplainFooterPlan FooterPlanForTest() const { return footer_plan_; }
    // Render the full client (D2D card + RichEdit body) into `hdc` at
    // `width_px x height_px` physical pixels without needing a visible window.
    bool RenderClientToHdcForTest(HDC hdc, int width_px, int height_px);

private:
    // 261226_0001 remediation (security seat 1 HIGH, item 8): ONE latest-only
    // pending delta slot replaces the unbounded delta deque - a fast stream
    // overwrites the slot instead of queueing every cumulative frame.
    struct DeltaEvent { uint64_t gen; std::wstring text; };
    struct DoneEvent { uint64_t gen; std::wstring content; };
    struct ErrorEvent { uint64_t gen; std::wstring detail; };

    // Interactive hit regions (buttons are D2D-drawn hit regions, tooltip
    // pattern - no native BUTTON child chrome).
    enum class HitTarget : int {
        None = 0,
        Pin,
        Close,
        Mode0,
        Mode1,
        Mode2,
        Mode3, // 261231 (CEO F5): the gated "Image translate" pill
        Body,
        Copy,
        Simpler,
        Detailed,
        ViewTranslation,
        Cancel,
        Configure,
        UseOnce,
        ImageConfirm,
        VisionTrustConfirm, // 261230 (vision trust)
        Count
    };

    static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    static LRESULT CALLBACK CaretWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    static LRESULT CALLBACK BodySubclassProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    static HitTarget TargetForAction(ExplainFooterAction action);

    void DrainShow();
    void DrainDelta();
    void DrainDone();
    void DrainError();
    void DrainDismiss();

    void ApplyShow(const ExplainShowPayload& payload);
    void PresentWindow();
    void GetWorkAreaDips(int& width_dip, int& height_dip) const;
    void ApplyDelta(const std::wstring& cumulative);
    void ApplyDone(const std::wstring& content);
    void ApplyError(const std::wstring& detail);
    void DoDismiss();

    void EnsureChildControls();
    void DestroyChildControls();
    void LayoutChildren();
    void ReplanLayout();
    // 261227 2E (W1R4-05): one private path shared by Create / WM_DPICHANGED /
    // RefreshTheme - re-resolves the locale-driven ui_rtl_, rebuilds the GDI
    // body font when dpi_ or the theme face changed, and re-measures + re-plans.
    void RelayoutForLocaleAndDpi();
    void EnsureBodyFont();
    void PlaceBodyChild();
    void RefreshLabelWidths();
    void RebuildFocusOrder();
    std::wstring PinLabel() const;
    std::wstring UseOnceLabel() const;
    // 261229_0003 B U7: the header title (ImageConsent offers the image title).
    std::wstring TitleLabel() const;
    std::wstring ActionLabel(ExplainFooterAction action) const;
    void ApplyBodyFormatting();
    void SetBodyRichText(const std::wstring& text);

    void PositionCaret();
    void RefreshCaretVisibility();

    bool CreateD2DResources();
    void DestroyD2DResources();
    bool EnsureTextFormats();
    void ReleaseTextFormats();
    bool EnsureRenderTarget();
    void ReleaseRenderTarget();
    bool EnsureRenderBuffer(int width_px, int height_px);
    void FreeRenderBuffer();
    void RenderCard(ID2D1RenderTarget* rt);
    void RenderToHdc(HDC hdc, int width_px, int height_px, bool include_child);
    int MeasureQuoteLineCount(float text_width_dip) const;

    HitTarget HitTestDip(float x_dip, float y_dip) const;
    bool IsTargetShown(HitTarget target) const;
    void ActivateTarget(HitTarget target);
    void CycleFocus(bool backward);
    void UpdateHoverFromPoint(POINT pt_px);
    // 261227 2E (audit §2.2 P1-10): every beat is driven by one shared
    // AnimationScheduler entry; reduced motion runs a synchronous terminal
    // tick only (zero timers). The dirty flag is raised only when something
    // moved (motion_active) or the streaming caret toggled (caret_changed).
    void OnAnimTick(float dt_seconds);
    void ArmAnim();
    void DisarmAnim();
    bool AnimNeedsTicks() const;
    void UpdateAnimArming();
    void KickHoverAnim();
    bool MotionEnabled() const;

    void ApplyChrome();
    void CloseSelf();

    HWND hwnd_ = nullptr;
    HINSTANCE hInstance_ = nullptr;
    HWND body_edit_ = nullptr;   // RichEdit50W or multiline EDIT
    HWND caret_ = nullptr;       // 2x14 streaming caret overlay child
    WNDPROC body_old_proc_ = nullptr; // RichEdit subclass chain (Tab/Esc/focus)
    bool rich_edit_loaded_ = false;

    ExplainPopoverCallbacks callbacks_;
    ExplainPopoverState state_ = ExplainPopoverState::Streaming;
    std::wstring source_text_;
    std::wstring engine_label_;
    std::wstring provider_label_;
    std::wstring body_text_;
    std::wstring consented_origin_; // the origin the visible card named (item 1)
    bool truncated_ = false;
    bool user_gguf_caveat_ = false;
    bool pinned_ = false;
    bool headless_for_test_ = false;
    // 261230: the active show came from screen-region pixels (ImageConsent).
    bool screen_capture_ = false;
    // 261231 (CEO F5): the active show is an image run on the OpenAI route, so
    // the 4th "Image translate" mode pill is offered. Set from the payload in
    // ApplyShow and kept across ApplyDone (which only swaps state_/body), so the
    // pill stays available from Streaming through Complete.
    bool image_translate_allowed_ = false;
    // 261230 review (consent card honesty): the offered capture's pixel size
    // (0 = not stated); the ImageConsent provider line shows " · W × H".
    int capture_w_ = 0;
    int capture_h_ = 0;

    uint64_t active_gen_ = 0;   // monotonic: the generation of the shown run
    uint64_t latest_gen_ = 0;   // never decreases (stale-event guard)
    ExplainPromptMode mode_ = ExplainPromptMode::Plain;
    ExplainPromptDetail detail_ = ExplainPromptDetail::Standard;

    UINT dpi_ = 96;
    int client_w_dip_ = 472;
    int client_h_dip_ = 392;
    // 261227 2E: effective software-shadow halo in DIP: kExplainPopoverShadowPadDip
    // on Windows 10, 0 on Windows 11 (DWM native frame owns the elevation).
    float shadow_pad_dip_ = kExplainPopoverShadowPadDip;

    // --- planned layout (card space, LTR; mirrored at render time) ---------
    ExplainPopoverLayout card_layout_{};
    ExplainPopoverHeaderPlan header_plan_{};
    ExplainPopoverModePlan mode_plan_{};
    ExplainFooterPlan footer_plan_{};
    ExplainFooterLabelWidthsDip label_widths_{};
    std::wstring copy_label_;
    std::wstring copied_label_;
    bool ui_rtl_ = false;

    // --- interaction -------------------------------------------------------
    HitTarget hover_ = HitTarget::None;
    HitTarget pressed_ = HitTarget::None;
    HitTarget focus_ = HitTarget::None;
    HitTarget focus_order_[16] = {};
    int focus_count_ = 0;
    float hover_t_[static_cast<int>(HitTarget::Count)] = {};
    bool copied_feedback_ = false;
    bool tracking_mouse_ = false;

    // --- animation (261227 2E: shared AnimationScheduler, no private timer) --
    ui::AnimationScheduler anim_;
    int anim_id_ = ui::AnimationScheduler::kInvalidId;
    bool copied_timer_active_ = false; // one-shot copied-feedback revert timer
    double anim_start_seconds_ = 0.0;  // spinner phase + caret blink origin
    double copied_pop_start_seconds_ = 0.0;
    bool caret_on_ = true;

    // --- D2D / DWrite ------------------------------------------------------
    ID2D1Factory* d2d_factory_ = nullptr;
    IDWriteFactory* dwrite_factory_ = nullptr;
    ID2D1DCRenderTarget* dc_target_ = nullptr;
    ID2D1SolidColorBrush* brush_ = nullptr;
    ID2D1StrokeStyle* round_stroke_ = nullptr;
    HDC mem_dc_ = nullptr;
    HBITMAP dib_ = nullptr;
    HBITMAP old_dib_ = nullptr;
    void* dib_bits_ = nullptr;
    int buf_w_px_ = 0;
    int buf_h_px_ = 0;

    IDWriteTextFormat* title_fmt_ = nullptr;         // 11 pt / 600
    IDWriteTextFormat* chip_fmt_ = nullptr;          // 8.5 pt / 600
    IDWriteTextFormat* quote_fmt_ = nullptr;         // 9.5 pt / 400 lh 15
    IDWriteTextFormat* pill_fmt_ = nullptr;          // 9.5 pt / 400
    IDWriteTextFormat* pill_active_fmt_ = nullptr;   // 9.5 pt / 600
    IDWriteTextFormat* button_fmt_ = nullptr;        // 9 pt / 400
    IDWriteTextFormat* button_primary_fmt_ = nullptr;// 9 pt / 600
    IDWriteTextFormat* small_fmt_ = nullptr;         // 8.5 pt / 400 (strip)
    IDWriteTextFormat* status_fmt_ = nullptr;        // 9 pt / 400
    IDWriteTextFormat* pin_fmt_ = nullptr;           // 9 pt / 400

    // --- GDI (RichEdit body) ----------------------------------------------
    HFONT body_font_ = nullptr;
    UINT body_font_dpi_ = 0;
    std::wstring body_font_face_; // 261227 2E: face the cached body_font_ was built for
    HBRUSH body_brush_ = nullptr;
    COLORREF body_bg_ = RGB(28, 29, 33);

    std::mutex queue_mu_;
    std::deque<ExplainShowPayload> show_q_;
    // Latest-only pending delta (item 8): no deque, just one overwritten slot
    // plus the "a wake-up is already posted" flag.
    DeltaEvent pending_delta_{0, std::wstring()};
    bool delta_posted_ = false;
    std::deque<DoneEvent> done_q_;
    std::deque<ErrorEvent> error_q_;
    std::deque<int> dismiss_q_;
    RECT presented_rect_ = {};
};

} // namespace emebalachat
