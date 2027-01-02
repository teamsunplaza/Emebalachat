#include "explain_popover_window.hpp"
#include "accessibility_bridge.hpp" // 270101 WAVE-B: overlay UIA text element

#include "../bidi_utils.hpp"
#include "diag_logger.hpp"  // 270102 E4-A: canonical Emebala_common header
#include "../explain_coordinator.hpp" // ExplainScrubWString (6-seat remediation item 16)
#include "../win32_input.hpp"
#include "dpi.hpp"
#include "asset_loader.hpp"
#include "icons.hpp"  // 261227 2E: baked round-cap vector icons
#include "motion.hpp" // 261227 2E: reduced-motion gate + QPC clock
#include "text_zoom.hpp" // 261229 CEO item 5: shared -/+ text-zoom scale
#include "theme.hpp"
#include "window_chrome.hpp"

#include <richedit.h>

#include <algorithm>
#include <cmath>
#include <cwchar>
#include <unordered_map>
#include <wrl/client.h>

namespace emebalachat {

// ===========================================================================
// Pure layout contract (blueprint §2.5 + F3b redesign spec §1-§2)
// ===========================================================================
namespace {

// 261227 P2-01: load the RichEdit module from System32 once and keep the
// module handle for the process lifetime, matching dpi.cpp's cached loader.
HMODULE CachedMsfteditModule() {
    static const HMODULE module =
        ::LoadLibraryExW(L"msftedit.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    return module;
}

void ClampPopoverSize(float desired_width_dip, float desired_height_dip,
                      float work_area_width_dip, float work_area_height_dip,
                      float& width, float& height) {
    // Clamp ladder: minimum first, then the work-area maximum. When a tiny
    // work area makes the minimum impossible the work-area maximum wins.
    width = (std::max)(desired_width_dip, kExplainPopoverMinWidthDip);
    height = (std::max)(desired_height_dip, kExplainPopoverMinHeightDip);
    const float work_w_cap = (work_area_width_dip > 0.0f)
                                 ? work_area_width_dip * kExplainPopoverWorkAreaHeightRatio
                                 : kExplainPopoverMaxWidthDip;
    const float work_h_cap = (work_area_height_dip > 0.0f)
                                 ? work_area_height_dip * kExplainPopoverWorkAreaHeightRatio
                                 : 756.0f;
    const float max_w = (std::min)(kExplainPopoverMaxWidthDip, work_w_cap);
    width = (std::min)(width, max_w);
    height = (std::min)(height, work_h_cap);
}

// 261227 2E (audit §2.2 P1-10): Windows 11's DWM draws the native frame,
// rounded corners and drop shadow for a popup, so the 6 DIP software shadow
// moat is redundant opaque pixels there. Version-gated on the same build number
// the chrome helpers use (>= 22000); an unknown build keeps the Windows 10
// software moat (no regression). 261227 FR-W2-C F-2: the same gate also decides
// the WS_THICKFRAME flag in Create (Win11 = content-sized, no resize border).
bool ExplainPopoverNativeFrameActive() {
    return ui::chrome::SupportsWin11WindowChrome(ui::chrome::QueryWindowsBuildNumber());
}

// 261227 2E (audit §4.3 item 3): icons.hpp geometries baked once per D2D
// factory (fixed slot table, GUI thread only, same contract as
// icons::RoundStrokeStyle) and drawn inside `box` on the 16 DIP grid with the
// shared round caps + round joins. Replaces the notched line-by-line
// pseudo-icons that used to be drawn in this file.
ID2D1PathGeometry* CachedIconGeometry(ID2D1Factory* factory, ui::icons::IconKind kind) {
    if (!factory) return nullptr;
    struct Slot {
        ID2D1Factory* factory;
        ui::icons::IconKind kind;
        ID2D1PathGeometry* geometry;
    };
    constexpr std::size_t kSlots = 32;
    static Slot slots[kSlots] = {};
    static std::size_t next_evict = 0;
    for (std::size_t i = 0; i < kSlots; ++i) {
        if (slots[i].geometry && slots[i].factory == factory && slots[i].kind == kind) {
            return slots[i].geometry;
        }
    }
    ID2D1PathGeometry* geometry = nullptr;
    if (FAILED(ui::icons::BakeIcon(factory, kind, &geometry)) || !geometry) return nullptr;
    for (std::size_t i = 0; i < kSlots; ++i) {
        if (!slots[i].geometry) {
            slots[i].factory = factory;
            slots[i].kind = kind;
            slots[i].geometry = geometry;
            return geometry;
        }
    }
    const std::size_t slot = next_evict % kSlots;
    next_evict = slot + 1;
    if (slots[slot].geometry) slots[slot].geometry->Release();
    slots[slot].factory = factory;
    slots[slot].kind = kind;
    slots[slot].geometry = geometry;
    return geometry;
}

void DrawVectorIcon(ID2D1RenderTarget* rt, ID2D1Brush* brush, ui::icons::IconKind kind,
                    const D2D1_RECT_F& box, float stroke_dip) {
    if (!rt || !brush) return;
    const float w = box.right - box.left;
    const float h = box.bottom - box.top;
    if (w <= 0.0f || h <= 0.0f) return;
    Microsoft::WRL::ComPtr<ID2D1Factory> factory;
    rt->GetFactory(&factory);
    if (!factory) return;
    ID2D1PathGeometry* geometry = CachedIconGeometry(factory.Get(), kind);
    if (!geometry) return;
    const float scale = w / ui::icons::kGridDip;
    const float stroke = (stroke_dip > 0.0f) ? stroke_dip : ui::icons::kStrokeDip;
    // The geometry lives on the 16 DIP grid; the stroke width is scaled back
    // into grid units so the rendered stroke stays `stroke_dip` DIP.
    const float grid_stroke = stroke / ((scale > 0.0f) ? scale : 1.0f);
    D2D1_MATRIX_3X2_F saved = {};
    rt->GetTransform(&saved);
    rt->SetTransform(ui::icons::GridMatrix(box) * saved);
    rt->DrawGeometry(geometry, brush, grid_stroke, ui::icons::RoundStrokeStyle(factory.Get()));
    rt->SetTransform(saved);
}

} // namespace

ExplainPopoverLayout PlanExplainPopoverLayoutForQuote(float desired_width_dip,
                                                      float desired_height_dip,
                                                      float work_area_width_dip,
                                                      float work_area_height_dip,
                                                      int quote_lines,
                                                      bool has_strip) {
    float width = 0.0f;
    float height = 0.0f;
    ClampPopoverSize(desired_width_dip, desired_height_dip, work_area_width_dip,
                     work_area_height_dip, width, height);

    const int max_lines = ExplainPopoverMaxQuotedLinesForHeight(height);
    int lines = quote_lines < 1 ? 1 : quote_lines;
    if (lines > max_lines) lines = max_lines;
    const float quoted_h = ExplainPopoverQuotedHeightDip(lines, has_strip);

    ExplainPopoverLayout layout{};
    layout.width_dip = width;
    layout.height_dip = height;
    layout.quoted_max_lines = max_lines;
    layout.quoted_lines = lines;
    layout.quoted_strip = has_strip;

    const float header_bottom = kExplainPopoverHeaderHeightDip;               // 40
    const float quoted_top = header_bottom + kExplainPopoverQuotedGapDip;     // 48
    const float quoted_bottom = quoted_top + quoted_h;
    const float mode_top = quoted_bottom + kExplainPopoverModeGapDip;         // +10
    const float mode_bottom = mode_top + kExplainPopoverModeBarHeightDip;     // +30
    const float footer_top = height - kExplainPopoverFooterHeightDip;         // -44

    // 261226_0001 remediation (code seat 3 P3, item 6, re-baselined for the
    // F3b bands): a degenerate height below the band minimum collapses the
    // upper bands PROPORTIONALLY into the space above the footer, so every
    // rect stays ordered and non-overlapping instead of colliding.
    constexpr float kBandsAboveFooter = kExplainPopoverHeaderHeightDip +
                                        kExplainPopoverQuotedGapDip +
                                        kExplainPopoverQuotedHeightDip +
                                        kExplainPopoverModeGapDip +
                                        kExplainPopoverModeBarHeightDip +
                                        kExplainPopoverBodyGapDip; // 129
    if (height < kBandsAboveFooter + kExplainPopoverFooterHeightDip) {
        const float avail = (footer_top > 0.0f) ? footer_top : 0.0f;
        const float h_header = avail * (kExplainPopoverHeaderHeightDip / kBandsAboveFooter);
        const float h_gap1 = avail * (kExplainPopoverQuotedGapDip / kBandsAboveFooter);
        const float h_quoted = avail * (kExplainPopoverQuotedHeightDip / kBandsAboveFooter);
        const float h_gap2 = avail * (kExplainPopoverModeGapDip / kBandsAboveFooter);
        const float h_mode = avail * (kExplainPopoverModeBarHeightDip / kBandsAboveFooter);
        const float h_gap3 = avail * (kExplainPopoverBodyGapDip / kBandsAboveFooter);
        const float q_top = h_header + h_gap1;
        const float m_top = q_top + h_quoted + h_gap2;
        const float b_top = m_top + h_mode + h_gap3;
        const float side = (std::min)(kExplainPopoverSidePaddingDip, width * 0.5f);
        const float mode_right = (std::min)(side + kExplainPopoverModeContainerWidthDip, width - side);
        layout.header_rect_dip = ExplainRectDip{0.0f, 0.0f, width, h_header};
        layout.quoted_rect_dip = ExplainRectDip{side, q_top, width - side, q_top + h_quoted};
        layout.mode_pill_rect_dip = ExplainRectDip{side, m_top, mode_right, m_top + h_mode};
        layout.body_rect_dip = ExplainRectDip{side, b_top, width - side, b_top};
        layout.footer_rect_dip = ExplainRectDip{0.0f, footer_top, width, height};
        return layout;
    }

    const float body_top = mode_bottom + kExplainPopoverBodyGapDip;
    float body_bottom = footer_top - kExplainPopoverBodyBottomInsetDip;
    if (body_bottom < body_top) body_bottom = body_top;

    layout.header_rect_dip = ExplainRectDip{0.0f, 0.0f, width, header_bottom};
    layout.quoted_rect_dip = ExplainRectDip{kExplainPopoverSidePaddingDip, quoted_top,
                                            width - kExplainPopoverSidePaddingDip, quoted_bottom};
    // A work area below the 340 DIP minimum can clamp the card under the mode
    // container's natural 214 DIP; clamp its right edge like the degenerate
    // branch so the rect never leaves the card (F4).
    const float mode_right = (std::min)(kExplainPopoverSidePaddingDip +
                                            kExplainPopoverModeContainerWidthDip,
                                        width - kExplainPopoverSidePaddingDip);
    layout.mode_pill_rect_dip = ExplainRectDip{kExplainPopoverSidePaddingDip, mode_top,
                                               mode_right, mode_bottom};
    layout.body_rect_dip = ExplainRectDip{kExplainPopoverSidePaddingDip, body_top,
                                          width - kExplainPopoverSidePaddingDip, body_bottom};
    layout.footer_rect_dip = ExplainRectDip{0.0f, footer_top, width, height};
    return layout;
}

ExplainPopoverLayout PlanExplainPopoverLayout(float desired_width_dip,
                                              float desired_height_dip,
                                              float work_area_width_dip,
                                              float work_area_height_dip) {
    float width = 0.0f;
    float height = 0.0f;
    ClampPopoverSize(desired_width_dip, desired_height_dip, work_area_width_dip,
                     work_area_height_dip, width, height);
    return PlanExplainPopoverLayoutForQuote(desired_width_dip, desired_height_dip,
                                            work_area_width_dip, work_area_height_dip,
                                            ExplainPopoverMaxQuotedLinesForHeight(height),
                                            false);
}

ExplainPopoverHeaderPlan PlanExplainPopoverHeader(float width_dip, float title_width_dip,
                                                  float chip_label_width_dip, bool has_chip,
                                                  float pin_label_width_dip) {
    ExplainPopoverHeaderPlan plan{};
    plan.close_rect_dip = ExplainRectDip{width_dip - 40.0f, 7.0f, width_dip - 14.0f, 33.0f};
    // pin pill: pad 10 + icon 12 + gap 5 + label + pad 10 (spec §2).
    const float pin_label = (pin_label_width_dip > 0.0f) ? pin_label_width_dip : 0.0f;
    const float pin_w = 10.0f + 12.0f + 5.0f + pin_label + 10.0f;
    const float pin_right = width_dip - 46.0f; // 6 DIP gap before close
    plan.pin_rect_dip = ExplainRectDip{pin_right - pin_w, 7.0f, pin_right, 33.0f};
    plan.icon_rect_dip = ExplainRectDip{14.0f, 12.0f, 30.0f, 28.0f};
    const float title_w = (title_width_dip > 0.0f) ? title_width_dip : 0.0f;
    const float title_right = 36.0f + title_w;
    plan.title_rect_dip = ExplainRectDip{36.0f, 0.0f, title_right, kExplainPopoverHeaderHeightDip};
    plan.has_chip = false;
    plan.chip_rect_dip = ExplainRectDip{0.0f, 0.0f, 0.0f, 0.0f};
    if (has_chip) {
        // chip: pad 8 + dot 4 + gap 5 + label + pad 8; starts 8 DIP after the title.
        const float chip_left = title_right + 8.0f;
        const float chip_max_right = plan.pin_rect_dip.left_dip - 8.0f;
        const float label = (chip_label_width_dip > 0.0f) ? chip_label_width_dip : 0.0f;
        float chip_w = 8.0f + 4.0f + 5.0f + label + 8.0f;
        if (chip_left + 17.0f <= chip_max_right) {
            if (chip_left + chip_w > chip_max_right) chip_w = chip_max_right - chip_left;
            plan.chip_rect_dip = ExplainRectDip{chip_left, 10.0f, chip_left + chip_w, 30.0f};
            plan.has_chip = true;
        }
    }
    return plan;
}

ExplainPopoverModePlan PlanExplainPopoverModePills(float left_dip, float top_dip,
                                                   float right_dip, bool image_translate,
                                                   float image_segment_label_width_dip) {
    ExplainPopoverModePlan plan{};
    // 261231 (CEO F5): 3 segments (214 DIP) normally, 4 (284 DIP) when the
    // gated ImageTranslate pill is offered. Container width is derived from the
    // per-segment widths so the two states stay consistent.
    plan.segment_count = image_translate ? 4 : 3;
    float widths[4] = {kExplainPopoverModeSegmentWidthDip, kExplainPopoverModeSegmentWidthDip,
                       kExplainPopoverModeSegmentWidthDip, kExplainPopoverModeSegmentWidthDip};
    if (plan.segment_count == 4) {
        // 261231 FIX 3 (label fit): the 4th label (EN "Image translate") does
        // not fit 68 DIP; widen ONLY that segment to its measured width plus
        // the text insets. The 3-segment geometry is untouched.
        const float needed =
            image_segment_label_width_dip + 2.0f * kExplainPopoverModeSegmentTextInsetDip;
        if (needed > widths[3]) widths[3] = needed;
    }
    float container_width = 2.0f * kExplainPopoverModeInsetDip +
                            static_cast<float>(plan.segment_count - 1) *
                                kExplainPopoverModeSegmentGapDip;
    for (int i = 0; i < plan.segment_count; ++i) container_width += widths[i];
    const float natural_right = left_dip + container_width;
    const float container_right = (right_dip > left_dip && right_dip < natural_right)
                                      ? right_dip
                                      : natural_right;
    plan.container_rect_dip = ExplainRectDip{left_dip, top_dip, container_right,
                                             top_dip + kExplainPopoverModeBarHeightDip};
    float x = left_dip + kExplainPopoverModeInsetDip;
    for (int i = 0; i < plan.segment_count; ++i) {
        const float y = top_dip + kExplainPopoverModeInsetDip;
        plan.segment_rects_dip[i] = ExplainRectDip{x, y, x + widths[i],
                                                   y + kExplainPopoverModeSegmentHeightDip};
        x += widths[i] + kExplainPopoverModeSegmentGapDip;
    }
    return plan;
}

namespace {

// F3b footer widths: the designer's pinned widths are the natural width; a
// button grows only when its measured label would not fit (other locales, the
// copied feedback label). `MinWidth` is the hard floor the label needs: the
// pinned widths are NEVER below it for the shipped Korean labels, which is the
// zero-clipping proof the narrow-state layout test pins.
float FooterMinWidth(ExplainFooterAction action, float label) {
    switch (action) {
        case ExplainFooterAction::Copy:
            // icon at +10, 12 wide, gap 5 -> text at +27, 6 DIP right slack
            return 27.0f + label + 6.0f;
        case ExplainFooterAction::Simpler:
        case ExplainFooterAction::Detailed:
        case ExplainFooterAction::Cancel:
            return label + 8.0f;
        case ExplainFooterAction::ViewTranslation:
            // swap icon 12 + gap 5 + label + 2 DIP each side
            return 17.0f + label + 4.0f;
        case ExplainFooterAction::Configure:
        case ExplainFooterAction::UseOnce:
        case ExplainFooterAction::ConfigureExplainModel:
            return label + 24.0f;
        case ExplainFooterAction::ImageConfirm:
            // 261229_0003 B U7: the image-consent confirm is the accent CTA
            // (same 24 DIP label budget as the other padded actions).
            return label + 24.0f;
        case ExplainFooterAction::VisionTrustConfirm:
            // 261230 (vision trust): the trust confirm is the accent CTA too.
            return label + 24.0f;
    }
    return 0.0f;
}

float FooterNaturalWidth(ExplainFooterAction action, float label) {
    float natural = FooterMinWidth(action, label);
    switch (action) {
        case ExplainFooterAction::Copy:
            natural = (std::max)(58.0f, natural);
            break;
        case ExplainFooterAction::Simpler:
            natural = (std::max)(56.0f, natural);
            break;
        case ExplainFooterAction::Detailed:
            natural = (std::max)(54.0f, natural);
            break;
        case ExplainFooterAction::ViewTranslation:
            natural = (std::max)(104.0f, natural);
            break;
        case ExplainFooterAction::Cancel:
            natural = (std::max)(52.0f, natural);
            break;
        case ExplainFooterAction::Configure:
        case ExplainFooterAction::UseOnce:
        case ExplainFooterAction::ConfigureExplainModel:
        case ExplainFooterAction::ImageConfirm:
        case ExplainFooterAction::VisionTrustConfirm:
            break;
    }
    return natural;
}

float FooterLabelFor(ExplainFooterAction action, const ExplainFooterLabelWidthsDip& lw) {
    switch (action) {
        case ExplainFooterAction::Copy: return lw.copy;
        case ExplainFooterAction::Simpler: return lw.simpler;
        case ExplainFooterAction::Detailed: return lw.detailed;
        case ExplainFooterAction::ViewTranslation: return lw.view_translation;
        case ExplainFooterAction::Cancel: return lw.cancel;
        case ExplainFooterAction::Configure: return lw.configure;
        case ExplainFooterAction::UseOnce: return lw.use_once;
        case ExplainFooterAction::ImageConfirm: return lw.image_confirm;
        case ExplainFooterAction::ConfigureExplainModel: return lw.configure_explain_model;
        case ExplainFooterAction::VisionTrustConfirm: return lw.vision_trust_confirm;
    }
    return 0.0f;
}

} // namespace

ExplainFooterPlan PlanExplainPopoverFooter(float width_dip, float footer_top_dip,
                                           ExplainPopoverState state,
                                           const ExplainFooterLabelWidthsDip& lw) {
    ExplainFooterPlan plan{};
    plan.button_count = 0;
    plan.show_status = false;
    plan.spinner_rect_dip = ExplainRectDip{0.0f, 0.0f, 0.0f, 0.0f};
    plan.status_rect_dip = ExplainRectDip{0.0f, 0.0f, 0.0f, 0.0f};

    const float pad = kExplainPopoverSidePaddingDip;
    const float y0 = footer_top_dip + kExplainPopoverFooterButtonTopDip;
    const float y1 = y0 + kExplainPopoverFooterButtonHeightDip;
    const float gap = kExplainPopoverFooterButtonGapDip;

    bool has_left = false;
    ExplainFooterAction left_action = ExplainFooterAction::Copy;
    ExplainFooterAction right_actions[3] = {ExplainFooterAction::Copy, ExplainFooterAction::Copy,
                                            ExplainFooterAction::Copy};
    int right_count = 0;

    switch (state) {
        case ExplainPopoverState::Complete:
            has_left = true;
            left_action = ExplainFooterAction::Copy;
            right_actions[0] = ExplainFooterAction::Simpler;
            right_actions[1] = ExplainFooterAction::Detailed;
            right_actions[2] = ExplainFooterAction::ViewTranslation;
            right_count = 3;
            break;
        case ExplainPopoverState::Streaming:
            has_left = true;
            left_action = ExplainFooterAction::Cancel;
            plan.show_status = true;
            break;
        case ExplainPopoverState::SetupRequired:
            right_actions[0] = ExplainFooterAction::Configure;
            right_actions[1] = ExplainFooterAction::ViewTranslation;
            right_count = 2;
            break;
        case ExplainPopoverState::PromptFallback:
            right_actions[0] = ExplainFooterAction::UseOnce;
            right_actions[1] = ExplainFooterAction::ViewTranslation;
            right_count = 2;
            break;
        case ExplainPopoverState::SecretWarning:
            has_left = true;
            left_action = ExplainFooterAction::Cancel;
            right_actions[0] = ExplainFooterAction::UseOnce;
            right_actions[1] = ExplainFooterAction::ViewTranslation;
            right_count = 2;
            break;
        case ExplainPopoverState::ImageConsent:
            // 261229_0003 B U7: [취소] default/dismiss + the accent confirm.
            // No ViewTranslation for an image run (nothing to translate). The
            // status cluster carries the image-explain secondary label/icon.
            has_left = true;
            left_action = ExplainFooterAction::Cancel;
            right_actions[0] = ExplainFooterAction::ImageConfirm;
            right_count = 1;
            plan.show_status = true;
            break;
        case ExplainPopoverState::VisionRequired:
            // 261229_0003 B U7: one jump action to the OpenAI settings, labeled
            // ExplainNeedsVisionAction.
            right_actions[0] = ExplainFooterAction::ConfigureExplainModel;
            right_count = 1;
            break;
        case ExplainPopoverState::VisionTrust:
            // 261230 (vision trust): [취소] default (decline -> honest refusal
            // card, zero egress) + the accent trust confirm.
            has_left = true;
            left_action = ExplainFooterAction::Cancel;
            right_actions[0] = ExplainFooterAction::VisionTrustConfirm;
            right_count = 1;
            break;
        case ExplainPopoverState::Error:
        default:
            break;
    }

    const float left_label = has_left ? FooterLabelFor(left_action, lw) : 0.0f;
    float left_w = has_left ? FooterNaturalWidth(left_action, left_label) : 0.0f;
    float right_w[3] = {0.0f, 0.0f, 0.0f};
    float right_labels[3] = {0.0f, 0.0f, 0.0f};
    for (int i = 0; i < right_count; ++i) {
        right_labels[i] = FooterLabelFor(right_actions[i], lw);
        right_w[i] = FooterNaturalWidth(right_actions[i], right_labels[i]);
    }

    // 261231 FIX 1: the footer status cluster shares the button row, so it
    // claims its width BEFORE the right cluster is placed. The old planner
    // right-aligned the cluster at width - pad (the exact span of the accent
    // ImageConfirm CTA), so the dim explain label/icon painted over the
    // button; the cluster now sits min_center DIP left of the right buttons.
    const bool image_cluster = state == ExplainPopoverState::ImageConsent;
    const float status_label_w =
        (image_cluster && lw.image_explain > 0.0f) ? lw.image_explain : lw.status;
    // The image cluster's icon is 16 DIP wide + 6 DIP gap before the label;
    // the loading cluster is 14 + 8 (both prefixes are 22 DIP).
    const float cluster_prefix = image_cluster ? (16.0f + 6.0f) : (14.0f + 8.0f);
    const float status_natural_w =
        plan.show_status ? (cluster_prefix + (std::max)(0.0f, status_label_w)) : 0.0f;

    const float available = (std::max)(0.0f, width_dip - 2.0f * pad);
    const float min_center = 8.0f;
    auto right_total_now = [&]() {
        float total = 0.0f;
        for (int i = 0; i < right_count; ++i) {
            if (i > 0) total += gap;
            total += right_w[i];
        }
        return total;
    };
    float total = (has_left ? left_w : 0.0f) +
                  ((has_left && right_count > 0) ? min_center : 0.0f) + right_total_now();
    if (plan.show_status) {
        total += status_natural_w + (right_count > 0 ? min_center : 0.0f);
    }
    if (total > available) {
        // Shrink the padded widths toward the width each label actually needs;
        // a label is never clipped (the minimum is the label's own extent).
        float capacity = 0.0f;
        if (has_left) {
            capacity += (std::max)(0.0f, left_w - FooterMinWidth(left_action, left_label));
        }
        for (int i = 0; i < right_count; ++i) {
            capacity += (std::max)(0.0f, right_w[i] - FooterMinWidth(right_actions[i], right_labels[i]));
        }
        if (capacity > 0.0f) {
            const float f = (std::min)(1.0f, (total - available) / capacity);
            if (has_left) {
                left_w -= (left_w - FooterMinWidth(left_action, left_label)) * f;
            }
            for (int i = 0; i < right_count; ++i) {
                right_w[i] -= (right_w[i] - FooterMinWidth(right_actions[i], right_labels[i])) * f;
            }
        }
    }

    if (has_left) {
        ExplainFooterButtonPlan& b = plan.buttons[plan.button_count++];
        b.action = left_action;
        b.rect_dip = ExplainRectDip{pad, y0, pad + left_w, y1};
        b.primary = false;
        b.icon = left_action == ExplainFooterAction::Copy;
    }
    float right_buttons_left = width_dip - pad;
    if (right_count > 0) {
        float x = width_dip - pad;
        ExplainFooterButtonPlan tmp[3];
        for (int i = right_count - 1; i >= 0; --i) {
            x -= right_w[i];
            tmp[i].action = right_actions[i];
            tmp[i].rect_dip = ExplainRectDip{x, y0, x + right_w[i], y1};
            // 261229_0003 B U7: the image-consent confirm is the accent CTA too.
            // 261230 (vision trust): the trust confirm is the accent CTA too.
            tmp[i].primary = right_actions[i] == ExplainFooterAction::ViewTranslation ||
                             right_actions[i] == ExplainFooterAction::ImageConfirm ||
                             right_actions[i] == ExplainFooterAction::VisionTrustConfirm;
            tmp[i].icon = right_actions[i] == ExplainFooterAction::ViewTranslation;
            x -= gap;
        }
        right_buttons_left = x + gap;
        for (int i = 0; i < right_count; ++i) {
            plan.buttons[plan.button_count++] = tmp[i];
        }
    }

    if (plan.show_status) {
        // 261231 FIX 1: seat the cluster left of the right button cluster,
        // never under it (the ImageConsent regression painted the dim label
        // and Explain icon over the accent confirm button).
        const float right_edge = (std::min)(
            width_dip - pad,
            right_count > 0 ? (right_buttons_left - min_center) : (width_dip - pad));
        const float left_edge = has_left ? (pad + left_w) : pad;
        float text_w = (status_label_w > 0.0f) ? status_label_w : 0.0f;
        // Keep clear of the left button (Cancel) by at least min_center DIP.
        float max_text = right_edge - left_edge - min_center - cluster_prefix;
        if (max_text < 0.0f) max_text = 0.0f;
        if (text_w > max_text) text_w = max_text;
        const float text_left = right_edge - text_w;
        plan.status_rect_dip = ExplainRectDip{text_left, y0, right_edge, y1};
        if (image_cluster) {
            const float icon_top = y0 + (kExplainPopoverFooterButtonHeightDip - 16.0f) * 0.5f;
            const float icon_left = text_left - 6.0f - 16.0f;
            plan.spinner_rect_dip = ExplainRectDip{icon_left, icon_top, icon_left + 16.0f,
                                                   icon_top + 16.0f};
        } else {
            const float spinner_top =
                y0 + (kExplainPopoverFooterButtonHeightDip - 14.0f) * 0.5f;
            const float spinner_left = text_left - 8.0f - 14.0f;
            plan.spinner_rect_dip = ExplainRectDip{spinner_left, spinner_top,
                                                   spinner_left + 14.0f, spinner_top + 14.0f};
        }
    }
    return plan;
}

// 261226_0001 F3b: shared DirectWrite label measurement (DIP). The popover's
// own layout and the narrow-state footer-fit test measure with this exact
// idiom, so "label fits its button" is asserted against the real metrics.
float MeasureExplainLabelWidthDip(IDWriteFactory* factory, const std::wstring& text,
                                  float size_pt, int weight, float line_height_dip) {
    if (!factory || text.empty()) return 0.0f;
    IDWriteTextFormat* fmt = nullptr;
    const float size_dip = size_pt * 96.0f / 72.0f;
    if (FAILED(factory->CreateTextFormat(
            L"Segoe UI", nullptr, static_cast<DWRITE_FONT_WEIGHT>(weight),
            DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, size_dip, L"", &fmt)) ||
        !fmt) {
        return 0.0f;
    }
    fmt->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
    if (line_height_dip > 0.0f) {
        fmt->SetLineSpacing(DWRITE_LINE_SPACING_METHOD_UNIFORM, line_height_dip,
                            line_height_dip * 0.8f);
    }
    IDWriteTextLayout* layout = nullptr;
    float width = 0.0f;
    if (SUCCEEDED(factory->CreateTextLayout(text.c_str(), static_cast<UINT32>(text.size()),
                                            fmt, 8192.0f, 256.0f, &layout)) &&
        layout) {
        DWRITE_TEXT_METRICS metrics = {};
        if (SUCCEEDED(layout->GetMetrics(&metrics)) && metrics.width > 0.0f) {
            width = metrics.width;
        }
        layout->Release();
    }
    fmt->Release();
    return width;
}

// 261226_0001 remediation (code seat 1 P0, item 1): anchor near the cursor and
// clamp inside the monitor work rect with a 4 DIP margin (scaled at the caller
// - the margin is passed in pixels here as kPlacementMarginPx).
ExplainPopoverPlacement PlanExplainPopoverPlacement(int anchor_x_px, int anchor_y_px,
                                                    int width_px, int height_px,
                                                    const RECT& work_px) {
    constexpr int kPlacementMarginPx = 4;
    int x = anchor_x_px + 12;
    int y = anchor_y_px + 12;
    const int max_x = work_px.right - width_px - kPlacementMarginPx;
    const int max_y = work_px.bottom - height_px - kPlacementMarginPx;
    const int min_x = work_px.left + kPlacementMarginPx;
    const int min_y = work_px.top + kPlacementMarginPx;
    if (x > max_x) x = max_x;
    if (y > max_y) y = max_y;
    if (x < min_x) x = min_x;
    if (y < min_y) y = min_y;
    if (width_px > work_px.right - work_px.left) x = work_px.left;
    if (height_px > work_px.bottom - work_px.top) y = work_px.top;
    return ExplainPopoverPlacement{x, y};
}

// ===========================================================================
// Pure restricted-markdown contract (blueprint §2.5)
// ===========================================================================
std::vector<ExplainMarkdownSpan> PlanRestrictedMarkdown(std::wstring_view text) {
    std::vector<ExplainMarkdownSpan> spans;
    if (text.empty()) return spans;

    const std::size_t kNone = std::wstring_view::npos;
    std::size_t pos = 0;
    while (pos <= text.size()) {
        std::size_t line_end = text.find(L'\n', pos);
        if (line_end == kNone) line_end = text.size();
        std::size_t content_end = line_end;
        if (content_end > pos && text[content_end - 1] == L'\r') --content_end;

        if (content_end == pos) {
            if (line_end == text.size()) break;
            pos = line_end + 1;
            continue;
        }

        // Leading blanks (indentation).
        std::size_t first = pos;
        while (first < content_end && (text[first] == L' ' || text[first] == L'\t')) ++first;

        // Heading: one or more '#' at the first non-blank, then a blank.
        bool is_heading = false;
        std::size_t heading_begin = first;
        if (first < content_end && text[first] == L'#') {
            std::size_t j = first;
            while (j < content_end && text[j] == L'#') ++j;
            if (j < content_end && (text[j] == L' ' || text[j] == L'\t')) {
                while (j < content_end && (text[j] == L' ' || text[j] == L'\t')) ++j;
                is_heading = true;
                heading_begin = j;
            }
        }

        // Bullet: a marker at the first non-blank followed by a blank.
        const bool is_bullet =
            !is_heading && first + 1 < content_end &&
            (text[first] == L'-' || text[first] == L'*' ||
             text[first] == static_cast<wchar_t>(0x2022)) &&
            (text[first + 1] == L' ' || text[first + 1] == L'\t');

        if (is_heading) {
            if (heading_begin < content_end) {
                spans.push_back(ExplainMarkdownSpan{heading_begin, content_end, false, true, -1});
            }
        } else if (is_bullet) {
            // 261226_0001 remediation (6-seat review, code seat 3 P1 / item 5):
            // the bullet TEXT span EXCLUDES the marker, exactly like the heading
            // ("# ") and bold ("**") spans exclude theirs: begin = the first
            // content character after the marker + blank, end = end of line (CR
            // excluded). The old [line_start, line_start + line_len - 2) range
            // kept "- " in the text AND a PFN_BULLET paragraph bullet (double
            // marker) and dropped the last two characters. The spec-blind pin
            // was amended to match (tests/EXPLAIN_TEST_READY.md changelog).
            const int level = static_cast<int>((first - pos) / 2);
            std::size_t begin = first + 2; // past the marker and its blank
            if (begin > content_end) begin = content_end;
            spans.push_back(ExplainMarkdownSpan{begin, content_end, false, false, level});
        } else {
            // Inline **bold** pairs. An unterminated pair is literal text.
            std::size_t cursor = pos;
            bool emitted = false;
            while (cursor < content_end) {
                std::size_t open = text.find(L"**", cursor);
                if (open == kNone || open + 2 > content_end) break;
                std::size_t close = text.find(L"**", open + 2);
                if (close == kNone || close + 2 > content_end) break; // unterminated
                if (open > cursor) {
                    spans.push_back(ExplainMarkdownSpan{cursor, open, false, false, -1});
                    emitted = true;
                }
                if (close > open + 2) {
                    spans.push_back(ExplainMarkdownSpan{open + 2, close, true, false, -1});
                    emitted = true;
                }
                cursor = close + 2;
            }
            if (cursor < content_end) {
                spans.push_back(ExplainMarkdownSpan{cursor, content_end, false, false, -1});
                emitted = true;
            }
            if (!emitted) {
                spans.push_back(ExplainMarkdownSpan{pos, content_end, false, false, -1});
            }
        }

        if (line_end == text.size()) break;
        pos = line_end + 1;
    }
    return spans;
}

// ===========================================================================
// The shared D2D explain glyph (crisp stroke, no emoji font dependency)
// ===========================================================================
namespace ui {

// 261227 2E (audit §4.3 item 3): the notched 18-unit line-by-line bubble is
// replaced by icons.hpp's closed round-cap Explain path, scaled into `rect`
// (16 DIP grid; a 16x16 box draws at 1:1, larger boxes scale the stroke too).
void DrawExplainIcon(ID2D1RenderTarget* rt, const D2D1_RECT_F& rect,
                     const D2D1_COLOR_F& color, float stroke_dip) {
    if (!rt) return;
    ID2D1SolidColorBrush* brush = nullptr;
    if (FAILED(rt->CreateSolidColorBrush(color, &brush)) || !brush) return;
    DrawVectorIcon(rt, brush, icons::IconKind::Explain, rect, stroke_dip);
    brush->Release();
}

} // namespace ui

// ===========================================================================
// Window implementation
// ===========================================================================
namespace {

const wchar_t kExplainClassName[] = L"Emebalachat_ExplainPopoverClass";
const wchar_t kExplainCaretClassName[] = L"Emebalachat_ExplainCaretClass";
ExplainPopoverWindow* g_active_popover = nullptr;

// 261231_P1 (FIX-010 F1, security re-review): "a show is queued" bookkeeping.
// ExplainPopoverDismissForCapture runs on the pipeline worker: PostShow only
// enqueues the payload and posts a wake-up, so between those and the GUI
// thread's DrainShow the window is still hidden but WILL present. A dismiss
// that trusted IsWindowVisible() alone would miss exactly that window and the
// unchecked card would enter the BitBlt. PostShow marks the HWND, DrainShow
// (GUI thread, after it swaps the queue) clears it. Keyed by HWND so the
// suite's transient instances never see each other's pending state.
std::mutex g_queued_show_mu;
std::unordered_map<HWND, unsigned> g_queued_shows;

void MarkShowQueued(HWND hwnd) {
    if (!hwnd) return;
    std::lock_guard<std::mutex> lk(g_queued_show_mu);
    ++g_queued_shows[hwnd];
}

void ClearQueuedShows(HWND hwnd) {
    if (!hwnd) return;
    std::lock_guard<std::mutex> lk(g_queued_show_mu);
    g_queued_shows.erase(hwnd);
}

bool HasQueuedShow(HWND hwnd) {
    if (!hwnd) return false;
    std::lock_guard<std::mutex> lk(g_queued_show_mu);
    const auto it = g_queued_shows.find(hwnd);
    return it != g_queued_shows.end() && it->second != 0;
}

// 261227 2E (audit §2.2 P1-10): the private 33 ms WM_TIMER is gone. Every
// beat is driven by the shared ui::AnimationScheduler (15 ms, reduced motion =
// one synchronous terminal tick and zero timers). The copied-feedback revert
// stays a one-shot WM_TIMER so it expires in both motion modes without a
// sustained repaint tick.
constexpr UINT_PTR kTimerCopiedId = 2;
constexpr float kHoverFadeSeconds = 0.12f;   // 120 ms hover alpha lerp
constexpr int kCaretBlinkMs = 530;           // 530 ms caret on/off phase
constexpr float kSpinnerPeriodSeconds = 0.9f; // 0.9 s per revolution
constexpr DWORD kCopiedFeedbackMs = 1500;    // copied label hold
constexpr double kCopiedPopPulseSeconds = 1.2; // §3.3-D 1.2 s emerald pulse
constexpr double kCopiedPopSeconds = 0.16;     // §3.3-B copy check micro-pop

// 261230: the body's AT_LEAST PARAFORMAT line heights (dyLineSpacing 300 /
// 360 twips -> 20 / 24 DIP at 96 DPI, at zoom 1.0). The content sizing in
// LayoutChildren measures the LAST laid-out line against these, so the card
// grows to the real text height instead of a fixed underestimate. LayoutChildren
// multiplies them by ui::TextZoomScale() (final-review P2: unscaled constants
// clipped the last line at zoom > 1 while dyLineSpacing is scaled).
constexpr float kBodyLineHeightDip = 20.0f;
constexpr float kBodyHeadingLineHeightDip = 24.0f;
// 261229 (CEO item 5): the ui::TextZoomScale() the GDI body font was last
// built for. The popover is a single instance (g_active_popover), so one
// file-local slot carries the cache key the header contract does not expose.
float g_body_font_zoom = -1.0f;
// Re-entrancy guard for the content sizing below: SetWindowPos sends WM_SIZE
// synchronously, which re-enters LayoutChildren on the new client rect.
bool g_size_sync_active = false;

// Strip LEADING emoji/symbol pseudo-icons and separator runs so the Copy label
// pairs cleanly with the vector copy icon (same contract as tooltip.cpp).
std::wstring StripCopyGlyphPrefix(std::wstring s) {
    while (!s.empty()) {
        if (s.size() >= 2 && s[0] >= 0xD800 && s[0] <= 0xDBFF &&
            s[1] >= 0xDC00 && s[1] <= 0xDFFF) {
            s.erase(0, 2);
        } else if (s[0] == L'\x2713' || s[0] == L'\x2714' ||
                   s[0] == L'\xFE0F' || s[0] == L' ') {
            s.erase(0, 1);
        } else {
            break;
        }
    }
    return s;
}

// 261230 F-01 (code review, glm): the LF -> CRLF body normalization that sat
// here was REVERTED. An empirical probe (RICHEDIT50W/20W) proved that
// pre-normalizing body_text_ to CRLF MISaligns PlanRestrictedMarkdown span
// offsets against the RichEdit character-position space (RichEdit counts its
// own paragraph breaks), so the plain string passes through again and every
// span / paragraph-selection offset stays in the caller's coordinates.
bool UseHighContrast() { return ui::chrome::ShouldUseSystemHighContrastColors(); }

COLORREF ThemeColor(UINT32 hex) { return ui::GdiOf(hex); }

D2D1_COLOR_F SysColorF(int index, float alpha) {
    const COLORREF c = ::GetSysColor(index);
    return D2D1::ColorF(GetRValue(c) / 255.0f, GetGValue(c) / 255.0f,
                        GetBValue(c) / 255.0f, alpha);
}

D2D1_COLOR_F MixColor(const D2D1_COLOR_F& a, const D2D1_COLOR_F& b, float t) {
    const float k = t < 0.0f ? 0.0f : (t > 1.0f ? 1.0f : t);
    return D2D1::ColorF(a.r + (b.r - a.r) * k, a.g + (b.g - a.g) * k,
                        a.b + (b.b - a.b) * k, a.a + (b.a - a.a) * k);
}

D2D1_COLOR_F DarkenColor(const D2D1_COLOR_F& c, float factor) {
    return D2D1::ColorF(c.r * factor, c.g * factor, c.b * factor, c.a);
}

D2D1_RECT_F MirrorRectIn(const D2D1_RECT_F& rect, const D2D1_RECT_F& bounds) {
    return D2D1::RectF(bounds.left + bounds.right - rect.right, rect.top,
                       bounds.left + bounds.right - rect.left, rect.bottom);
}

void SetFormatDirection(IDWriteTextFormat* fmt, bool rtl, DWRITE_TEXT_ALIGNMENT align) {
    if (!fmt) return;
    fmt->SetReadingDirection(rtl ? DWRITE_READING_DIRECTION_RIGHT_TO_LEFT
                                 : DWRITE_READING_DIRECTION_LEFT_TO_RIGHT);
    fmt->SetTextAlignment(align);
}

// pin — 18-unit grid: M6.5 2.5 H11.5 M7.5 2.5 V6.5 L5.5 9.5 H12.5 L10.5 6.5
// V2.5 M9 9.5 V15 (head bar, flare, needle).
void DrawPinGlyph(ID2D1RenderTarget* rt, ID2D1Brush* brush, const D2D1_RECT_F& box,
                  float stroke, ID2D1StrokeStyle* style) {
    const float sx = (box.right - box.left) / 18.0f;
    const float sy = (box.bottom - box.top) / 18.0f;
    auto P = [&](float x, float y) {
        return D2D1::Point2F(box.left + x * sx, box.top + y * sy);
    };
    rt->DrawLine(P(6.5f, 2.5f), P(11.5f, 2.5f), brush, stroke, style);
    rt->DrawLine(P(7.5f, 2.5f), P(7.5f, 6.5f), brush, stroke, style);
    rt->DrawLine(P(7.5f, 6.5f), P(5.5f, 9.5f), brush, stroke, style);
    rt->DrawLine(P(5.5f, 9.5f), P(12.5f, 9.5f), brush, stroke, style);
    rt->DrawLine(P(12.5f, 9.5f), P(10.5f, 6.5f), brush, stroke, style);
    rt->DrawLine(P(10.5f, 6.5f), P(10.5f, 2.5f), brush, stroke, style);
    rt->DrawLine(P(9.0f, 9.5f), P(9.0f, 15.0f), brush, stroke, style);
}

// spinner — 270-degree arc, r 6 in a 14 box, stroke 1.8, round cap, rotated.
void DrawSpinnerGlyph(ID2D1RenderTarget* rt, ID2D1Brush* brush, const D2D1_RECT_F& box,
                      float angle_deg, float stroke, ID2D1StrokeStyle* style) {
    if (box.right <= box.left || box.bottom <= box.top) return;
    Microsoft::WRL::ComPtr<ID2D1Factory> factory;
    rt->GetFactory(&factory);
    if (!factory) return;
    Microsoft::WRL::ComPtr<ID2D1PathGeometry> path;
    if (FAILED(factory->CreatePathGeometry(&path)) || !path) return;
    Microsoft::WRL::ComPtr<ID2D1GeometrySink> sink;
    if (FAILED(path->Open(&sink)) || !sink) return;
    const float cx = (box.left + box.right) * 0.5f;
    const float cy = (box.top + box.bottom) * 0.5f;
    const float r = 6.0f;
    constexpr float kPi = 3.14159265f;
    const float a0 = (angle_deg - 90.0f) * kPi / 180.0f;
    const float a1 = (angle_deg - 90.0f + 270.0f) * kPi / 180.0f;
    const D2D1_POINT_2F p0 = D2D1::Point2F(cx + r * std::cos(a0), cy + r * std::sin(a0));
    const D2D1_POINT_2F p1 = D2D1::Point2F(cx + r * std::cos(a1), cy + r * std::sin(a1));
    sink->BeginFigure(p0, D2D1_FIGURE_BEGIN_HOLLOW);
    sink->AddArc(D2D1::ArcSegment(p1, D2D1::SizeF(r, r), 0.0f,
                                  D2D1_SWEEP_DIRECTION_CLOCKWISE, D2D1_ARC_SIZE_LARGE));
    sink->EndFigure(D2D1_FIGURE_END_OPEN);
    if (FAILED(sink->Close())) return;
    rt->DrawGeometry(path.Get(), brush, stroke, style);
}

} // namespace

ExplainPopoverWindow::~ExplainPopoverWindow() {
    Destroy();
}

void ExplainPopoverWindow::ApplyChrome() {
    if (!hwnd_) return;
    if (UseHighContrast()) {
        ui::chrome::ApplyDarkCaption(hwnd_, false);
        // 261227 2E: the theme caption/border color attrs are per-window DWM
        // state (ResetWin11WindowChromeColors comment); hand them back to the
        // system under High Contrast so the user's palette wins.
        ui::chrome::ResetWin11WindowChromeColors(hwnd_);
        return;
    }
    const auto& theme = ui::GetActiveTheme();
    ui::chrome::ApplyDarkCaption(hwnd_, true);
    ui::chrome::ApplyWin11WindowChrome(hwnd_, ThemeColor(theme.surface_canvas),
                                       ThemeColor(theme.border_outer));
}

void ExplainPopoverWindow::EnsureBodyFont() {
    if (!body_edit_) return;
    const auto& theme = ui::GetActiveTheme();
    const std::wstring face = (theme.font_ui != nullptr) ? theme.font_ui : L"";
    // 261229 (CEO item 5): the shared text-zoom scale multiplies the 10 pt body
    // font; it is part of the cache key, so a live -/+ press rebuilds the font
    // at the new scale through the same relayout path as a DPI/face change.
    const float zoom = ui::TextZoomScale();
    if (body_font_ && body_font_dpi_ == dpi_ && body_font_face_ == face &&
        g_body_font_zoom == zoom) {
        ::SendMessageW(body_edit_, WM_SETFONT, reinterpret_cast<WPARAM>(body_font_), FALSE);
        return;
    }
    // 261227 2E (audit §2.2 P1-10): WM_DPICHANGED and a face-changing theme
    // both rebuild the GDI body font at the current dpi_ so the RichEdit child
    // stays crisp at the new scale, matching its CLEARTYPE_QUALITY request.
    // 261229: 10 pt * zoom in hundredths of a point (1000 * zoom) so MulDiv
    // keeps the exact pre-zoom pixel result at zoom == 1 for every DPI.
    const int height_px = -::MulDiv(static_cast<int>(std::lround(1000.0f * zoom)),
                                    static_cast<int>(dpi_), 7200);
    HFONT font = ::CreateFontW(height_px, 0, 0, 0,
                               FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                               OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                               CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS,
                               face.c_str());
    if (!font) return;
    ::SendMessageW(body_edit_, WM_SETFONT, reinterpret_cast<WPARAM>(font), FALSE);
    if (body_font_) ::DeleteObject(body_font_);
    body_font_ = font;
    body_font_dpi_ = dpi_;
    body_font_face_ = face;
    g_body_font_zoom = zoom;
}

// 261227 2E (W1R4-05): one private path shared by Create / WM_DPICHANGED /
// RefreshTheme - re-resolves the locale-driven RTL flag, rebuilds the body
// font for the current dpi_ + theme face, then re-measures every label width
// and re-plans the card (ReplanLayout does both).
void ExplainPopoverWindow::RelayoutForLocaleAndDpi() {
    if (!hwnd_) return;
    ui_rtl_ = IsRtlLocale(I18n::GetCurrentLocale());
    EnsureBodyFont();
    ReplanLayout();
}

void ExplainPopoverWindow::RefreshTheme() {
    if (!hwnd_) return;
    EnsureChildControls();
    ApplyChrome();

    // 261227 1I: shared initial/live theme path. Keep dpi_ authoritative so a
    // theme broadcast never changes the popover's physical sizing.
    const auto& theme = ui::GetActiveTheme();
    const COLORREF body_bg = UseHighContrast() ? ::GetSysColor(COLOR_WINDOW)
                                               : ThemeColor(theme.surface_canvas);
    if (!body_brush_ || body_bg_ != body_bg) {
        if (body_brush_) ::DeleteObject(body_brush_);
        body_brush_ = ::CreateSolidBrush(body_bg);
        body_bg_ = body_bg;
    }
    // 261227 2E (W1R4-05): a locale or DPI change arrives through the same
    // refresh as a colour change, so re-resolve ui_rtl_, re-measure
    // label_widths_ and rebuild the body font before re-applying the body
    // formatting. Without this a pinned popover kept the previous locale's
    // button widths and mirroring.
    RelayoutForLocaleAndDpi();
    ApplyBodyFormatting();
    // 261229 (CEO items 4+5): the theme/HC/DPI/zoom refresh re-runs the
    // content sizing too - a zoomed body font changes the laid-out height, so
    // the card must re-size with it (RelayoutForLocaleAndDpi only re-plans).
    LayoutChildren();
    if (body_edit_) ::InvalidateRect(body_edit_, nullptr, TRUE);
    if (caret_) ::InvalidateRect(caret_, nullptr, TRUE);
    ::InvalidateRect(hwnd_, nullptr, FALSE);
}

bool ExplainPopoverWindow::Create(HINSTANCE hInstance) {
    hInstance_ = hInstance;
    if (hwnd_) return true;

    WNDCLASSEXW cwc = {};
    cwc.cbSize = sizeof(WNDCLASSEXW);
    cwc.lpfnWndProc = ExplainPopoverWindow::CaretWndProc;
    cwc.hInstance = hInstance_;
    cwc.hCursor = ::LoadCursorW(nullptr, MAKEINTRESOURCEW(32512));
    cwc.lpszClassName = kExplainCaretClassName;
    ::RegisterClassExW(&cwc);

    WNDCLASSEXW wc = {};
    wc.cbSize = sizeof(WNDCLASSEXW);
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = ExplainPopoverWindow::WndProc;
    wc.hInstance = hInstance_;
    wc.hCursor = ::LoadCursorW(nullptr, MAKEINTRESOURCEW(32512));
    wc.lpszClassName = kExplainClassName;
    ::RegisterClassExW(&wc);

    const int px_w = static_cast<int>(kExplainPopoverDefaultWidthDip);
    const int px_h = static_cast<int>(kExplainPopoverDefaultHeightDip);
    // 261227 FR-W2-C F-2: the popover is content-sized, never user-resized.
    // Windows 10 keeps WS_THICKFRAME because the 6 DIP shadow halo maps to real
    // resize borders; on Windows 11 the halo is 0 (DWM native frame), so a thick
    // frame would leave only unreachable borders and every client point
    // HTCLIENT. WS_MAXIMIZEBOX is not part of the style on either path.
    const bool native_frame = ExplainPopoverNativeFrameActive();
    const DWORD popup_style =
        WS_POPUP | WS_CLIPCHILDREN |
        (native_frame ? 0u : static_cast<DWORD>(WS_THICKFRAME));
    hwnd_ = ::CreateWindowExW(
        WS_EX_TOPMOST | WS_EX_TOOLWINDOW,
        kExplainClassName,
        L"Emebala Explain",
        popup_style,
        0, 0, px_w, px_h,
        nullptr, nullptr, hInstance_, this);
    if (!hwnd_) return false;

    // 270101 WAVE-B: expose the explanation/notice body to UIA.
    ui::a11y::InstallTextElement(hwnd_, [this]() -> std::wstring {
        return body_text_;
    });

    dpi_ = ui::WindowDpi(hwnd_);
    // 261227 2E (audit §2.2 P1-10): the window is the card PLUS the 2 x 6 DIP
    // software shadow halo on Windows 10 (spec §6); on Windows 11 the DWM
    // native frame owns the elevation, so the halo collapses to 0 and the
    // card fills the window.
    shadow_pad_dip_ = native_frame ? 0.0f : kExplainPopoverShadowPadDip;
    const int halo = ui::ScaleDipsToPixels(static_cast<int>(shadow_pad_dip_), dpi_) * 2;
    const int win_w = ui::ScaleDipsToPixels(static_cast<int>(kExplainPopoverDefaultWidthDip), dpi_) + halo;
    const int win_h = ui::ScaleDipsToPixels(static_cast<int>(kExplainPopoverDefaultHeightDip), dpi_) + halo;
    ::SetWindowPos(hwnd_, nullptr, 0, 0, win_w, win_h,
                   SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
    anim_.Attach(hwnd_);
    CreateD2DResources();
    // 261226_0001: the child controls (RichEdit body + caret overlay) are
    // created once up front so the popover is ready before its first Show.
    EnsureChildControls();
    // 261227 FR-W2-C F-4: RefreshTheme already runs the shared
    // RelayoutForLocaleAndDpi path, so it is the single relayout per entry.
    RefreshTheme();
    g_active_popover = this;
    return true;
}

void ExplainPopoverWindow::Destroy() {
    DisarmAnim();
    anim_.Detach();
    if (copied_timer_active_ && hwnd_) {
        ::KillTimer(hwnd_, kTimerCopiedId);
        copied_timer_active_ = false;
    }
    {
        std::lock_guard<std::mutex> lk(queue_mu_);
        ExplainScrubWString(pending_delta_.text);
        for (auto& e : show_q_) ExplainScrubWString(e.source_text);
        for (auto& e : done_q_) ExplainScrubWString(e.content);
        for (auto& e : error_q_) ExplainScrubWString(e.detail);
        show_q_.clear();
        done_q_.clear();
        error_q_.clear();
        dismiss_q_.clear();
    }
    // 261231_P1 (FIX-010 F1): the HWND is going away; drop its queued-show
    // mark so a later instance that reuses the handle value never inherits it.
    ClearQueuedShows(hwnd_);
    ExplainScrubWString(source_text_);
    ExplainScrubWString(body_text_);
    ExplainScrubWString(consented_origin_);
    DestroyChildControls();
    DestroyD2DResources();
    if (body_font_) { ::DeleteObject(body_font_); body_font_ = nullptr; }
    body_font_dpi_ = 0;
    body_font_face_.clear();
    if (body_brush_) { ::DeleteObject(body_brush_); body_brush_ = nullptr; }
    if (hwnd_) {
        ::SetWindowLongPtrW(hwnd_, GWLP_USERDATA, 0);
        ::DestroyWindow(hwnd_);
        hwnd_ = nullptr;
    }
    if (g_active_popover == this) {
        g_active_popover = nullptr;
    }
}

void ExplainPopoverWindow::ShutdownDestroy() {
    if (g_active_popover) {
        g_active_popover->Destroy();
    }
}

void ExplainPopoverWindow::SetCallbacks(ExplainPopoverCallbacks callbacks) {
    callbacks_ = std::move(callbacks);
}

// ---- child controls --------------------------------------------------------

void ExplainPopoverWindow::DestroyChildControls() {
    if (body_edit_) {
        if (body_old_proc_) {
            ::SetWindowLongPtrW(body_edit_, GWLP_WNDPROC,
                                reinterpret_cast<LONG_PTR>(body_old_proc_));
            body_old_proc_ = nullptr;
        }
        ::DestroyWindow(body_edit_);
        body_edit_ = nullptr;
    }
    if (caret_) {
        ::DestroyWindow(caret_);
        caret_ = nullptr;
    }
}

void ExplainPopoverWindow::EnsureChildControls() {
    if (!hwnd_ || body_edit_) return;

    // RichEdit50W when msftedit.dll loads; a plain multiline EDIT otherwise
    // (blueprint §2.5 body contract).
    HMODULE richedit_mod = CachedMsfteditModule();
    const wchar_t* edit_class = L"EDIT";
    if (richedit_mod) {
        edit_class = MSFTEDIT_CLASS; // L"RICHEDIT50W"
        rich_edit_loaded_ = true;
    }
    body_edit_ = ::CreateWindowExW(
        0, edit_class, L"",
        WS_CHILD | WS_VISIBLE | ES_MULTILINE | ES_READONLY | WS_VSCROLL | ES_AUTOVSCROLL,
        0, 0, 10, 10, hwnd_, reinterpret_cast<HMENU>(static_cast<INT_PTR>(1000)),
        hInstance_, nullptr);
    if (body_edit_) {
        body_old_proc_ = reinterpret_cast<WNDPROC>(::SetWindowLongPtrW(
            body_edit_, GWLP_WNDPROC,
            reinterpret_cast<LONG_PTR>(&ExplainPopoverWindow::BodySubclassProc)));
    }
    // Streaming caret overlay: a tiny child filled with the accent colour; the
    // body itself stays a plain read-only RichEdit.
    caret_ = ::CreateWindowExW(
        0, kExplainCaretClassName, L"", WS_CHILD,
        0, 0, 2, 14, hwnd_, reinterpret_cast<HMENU>(static_cast<INT_PTR>(1001)),
        hInstance_, nullptr);
    if (caret_) {
        ::SetWindowLongPtrW(caret_, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(this));
        ::ShowWindow(caret_, SW_HIDE);
    }
}

// ---- layout ----------------------------------------------------------------

// 261226_0001 remediation (code seat 3 P1, item 6): the planner's work-area
// arguments are the MONITOR WORK AREA in DIPs - feeding the window its own size
// made the 0.70 clamp shrink every layout (footer landed ~138 DIP short).
void ExplainPopoverWindow::GetWorkAreaDips(int& width_dip, int& height_dip) const {
    width_dip = static_cast<int>(kExplainPopoverMaxWidthDip / kExplainPopoverWorkAreaHeightRatio);
    height_dip = 1080;
    if (!hwnd_) return;
    HMONITOR mon = ::MonitorFromWindow(hwnd_, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi = {};
    mi.cbSize = sizeof(MONITORINFO);
    if (mon && ::GetMonitorInfoW(mon, &mi)) {
        const int w = ui::ScalePixelsToDips(mi.rcWork.right - mi.rcWork.left, dpi_);
        const int h = ui::ScalePixelsToDips(mi.rcWork.bottom - mi.rcWork.top, dpi_);
        if (w > 0) width_dip = w;
        if (h > 0) height_dip = h;
    }
}

std::wstring ExplainPopoverWindow::PinLabel() const {
    return I18n::Get(pinned_ ? StringId::UnpinTooltipCard : StringId::PinTooltipCard);
}

std::wstring ExplainPopoverWindow::UseOnceLabel() const {
    std::wstring label = I18n::Get(StringId::ExplainUseOpenAiOnce);
    const std::wstring placeholder = L"{p}";
    const std::size_t at = label.find(placeholder);
    if (at != std::wstring::npos) {
        label.replace(at, placeholder.size(), provider_label_.empty() ? std::wstring()
                                                                       : provider_label_);
    }
    return label;
}

// 261229_0003 B U7: the consent card names what it is offering ("이 이미지를
// 설명할까요?"); every other state keeps the explain title.
std::wstring ExplainPopoverWindow::TitleLabel() const {
    if (state_ == ExplainPopoverState::ImageConsent) {
        // 261230: screen-region pixels get their own title; the id's first
        // line IS that title (the rest is the body line).
        if (screen_capture_) {
            return ExplainScreenOfferTitle(
                I18n::Get(StringId::ExplainScreenImageOffer));
        }
        return I18n::Get(StringId::ExplainImageOfferTitle);
    }
    if (state_ == ExplainPopoverState::VisionTrust) {
        // 261230 (vision trust): the unknown-vision trust card names its own
        // question (never the generic explain title).
        return I18n::Get(StringId::ExplainVisionUnknownTitle);
    }
    return I18n::Get(StringId::ExplainTitle);
}

std::wstring ExplainPopoverWindow::ActionLabel(ExplainFooterAction action) const {
    switch (action) {
        case ExplainFooterAction::Copy:
            return copied_feedback_ ? copied_label_ : copy_label_;
        case ExplainFooterAction::Simpler:
            return I18n::Get(StringId::ExplainSimpler);
        case ExplainFooterAction::Detailed:
            return I18n::Get(StringId::ExplainDetailed);
        case ExplainFooterAction::ViewTranslation:
            return I18n::Get(StringId::ExplainViewTranslation);
        case ExplainFooterAction::Cancel:
            return I18n::Get(StringId::ExplainCancel);
        case ExplainFooterAction::Configure:
            return I18n::Get(StringId::ExplainConfigureOpenAi);
        case ExplainFooterAction::UseOnce:
            return UseOnceLabel();
        case ExplainFooterAction::ImageConfirm:
            // 261229_0003 B U7: the image-consent confirm label.
            return I18n::Get(StringId::ExplainImageConfirm);
        case ExplainFooterAction::ConfigureExplainModel:
            // 261229_0003 B U7: the vision-required jump action label.
            return I18n::Get(StringId::ExplainNeedsVisionAction);
        case ExplainFooterAction::VisionTrustConfirm:
            // 261230 (vision trust): the unknown-vision trust confirm label.
            return I18n::Get(StringId::ExplainVisionUnknownTrust);
    }
    return std::wstring();
}

void ExplainPopoverWindow::RefreshLabelWidths() {
    copy_label_ = StripCopyGlyphPrefix(I18n::Get(StringId::TooltipButtonCopy));
    copied_label_ = StripCopyGlyphPrefix(I18n::Get(StringId::TooltipCopied));
    label_widths_ = {};
    if (!dwrite_factory_) return;
    auto m = [&](const std::wstring& s, float pt, int weight) {
        return MeasureExplainLabelWidthDip(dwrite_factory_, s, pt, weight);
    };
    label_widths_.copy = m(ActionLabel(ExplainFooterAction::Copy), 9.0f, 400);
    label_widths_.simpler = m(ActionLabel(ExplainFooterAction::Simpler), 9.0f, 400);
    label_widths_.detailed = m(ActionLabel(ExplainFooterAction::Detailed), 9.0f, 400);
    label_widths_.view_translation = m(ActionLabel(ExplainFooterAction::ViewTranslation), 9.0f, 600);
    label_widths_.cancel = m(ActionLabel(ExplainFooterAction::Cancel), 9.0f, 400);
    label_widths_.configure = m(ActionLabel(ExplainFooterAction::Configure), 9.0f, 400);
    label_widths_.use_once = m(ActionLabel(ExplainFooterAction::UseOnce), 9.0f, 400);
    label_widths_.status = m(I18n::Get(StringId::ExplainLoading), 9.0f, 400);
    // 261229_0003 B U7: the image-consent confirm label width.
    label_widths_.image_confirm =
        m(ActionLabel(ExplainFooterAction::ImageConfirm), 9.0f, 600);
    label_widths_.image_explain =
        m(I18n::Get(StringId::DragModeImageExplain), 9.0f, 400);
    label_widths_.configure_explain_model =
        m(ActionLabel(ExplainFooterAction::ConfigureExplainModel), 9.0f, 400);
    // 261230 (vision trust): the trust confirm label width (accent weight).
    label_widths_.vision_trust_confirm =
        m(ActionLabel(ExplainFooterAction::VisionTrustConfirm), 9.0f, 600);
}

int ExplainPopoverWindow::MeasureQuoteLineCount(float text_width_dip) const {
    if (!dwrite_factory_ || !quote_fmt_) return 1;
    const wchar_t* p = source_text_.empty() ? L"\u2026" : source_text_.c_str();
    const UINT32 len = source_text_.empty() ? 1u : static_cast<UINT32>(source_text_.size());
    IDWriteTextLayout* layout = nullptr;
    int lines = 1;
    if (SUCCEEDED(dwrite_factory_->CreateTextLayout(
            p, len, quote_fmt_, (std::max)(10.0f, text_width_dip), 2048.0f, &layout)) &&
        layout) {
        DWRITE_TEXT_METRICS metrics = {};
        if (SUCCEEDED(layout->GetMetrics(&metrics)) && metrics.lineCount > 0) {
            lines = static_cast<int>(metrics.lineCount);
        }
        layout->Release();
    }
    return lines;
}

void ExplainPopoverWindow::LayoutChildren() {
    // 261229 (CEO item 5): a live text-zoom change rebuilds the GDI body font
    // and re-applies the CHARFORMAT geometry before the bands are planned, so
    // the content sizing below measures the text at its NEW scale. The zoom is
    // part of the font cache key, so this fires exactly once per -/+ press.
    if (body_edit_ && g_body_font_zoom != ui::TextZoomScale()) {
        EnsureBodyFont();
        ApplyBodyFormatting();
        ::InvalidateRect(body_edit_, nullptr, TRUE);
    }
    ReplanLayout();

    // 261229 (CEO item 4): content-sized card height. The band stack gives the
    // body a FIXED viewport (footer 44 DIP + 8 DIP bottom inset below it), so a
    // long answer was cut off at the bottom. Re-derive the card height from the
    // body's LAID-OUT text metrics (the RichEdit line origins, not a fixed
    // underestimate), then resize the window through the same pure clamp
    // ladder (240 DIP floor, 70% of the work area). The mode-pill row is part
    // of the sum through body_top, the footer through kExplainPopoverFooter.
    if (!hwnd_ || !body_edit_ || headless_for_test_ || g_size_sync_active) return;
    g_size_sync_active = true;
    for (int pass = 0; pass < 3; ++pass) {
        // Laid-out content height = distance from the document origin to the
        // LAST character's line + that line's own height. Both positions come
        // back in client space, so the difference is scroll-invariant.
        float need_body_dip = 0.0f;
        const LONG len = ::GetWindowTextLengthW(body_edit_);
        if (len > 0) {
            const float line_zoom = emebalachat::ui::TextZoomScale();
            float tail_dip = kBodyLineHeightDip * line_zoom;
            // The control length is authoritative; clamp the markdown lookup
            // to the stored source text if a control normalizes differently.
            const std::size_t last = body_text_.empty() ? 0 : body_text_.size() - 1;
            for (const auto& span : PlanRestrictedMarkdown(body_text_)) {
                if (span.heading && last >= span.text_begin && last < span.text_end) {
                    tail_dip = kBodyHeadingLineHeightDip * line_zoom;
                    break;
                }
            }
            const LRESULT line_count = ::SendMessageW(body_edit_, EM_GETLINECOUNT, 0, 0);
            const LRESULT last_line = ::SendMessageW(body_edit_, EM_LINEFROMCHAR,
                                                    static_cast<WPARAM>(len - 1), 0);
            const bool trailing_newline = !body_text_.empty() &&
                (body_text_.back() == L'\n' || body_text_.back() == L'\r');
            if (trailing_newline &&
                (last_line < 0 || line_count <= 0 || last_line + 1 < line_count)) {
                tail_dip += kBodyLineHeightDip * line_zoom;
            }
            const float to_dip = 96.0f / static_cast<float>(dpi_);
            POINTL p0 = {-1, -1};
            POINTL pl = {-1, -1};
            const LRESULT r0 = ::SendMessageW(body_edit_, EM_POSFROMCHAR, 0,
                                              reinterpret_cast<LPARAM>(&p0));
            const LRESULT rl = ::SendMessageW(body_edit_, EM_POSFROMCHAR,
                                              static_cast<WPARAM>(len - 1),
                                              reinterpret_cast<LPARAM>(&pl));
            const bool ok0 = r0 != -1 && !(p0.x < 0 && p0.y < 0);
            const bool okl = rl != -1 && !(pl.x < 0 && pl.y < 0);
            if (ok0 && okl && pl.y >= p0.y) {
                need_body_dip = static_cast<float>(pl.y - p0.y) * to_dip + tail_dip;
            }
            // 261230: EM_POSFROMCHAR can fail for a just-formatted/hidden
            // control. The control's own wrapped line count is the authoritative
            // lower bound, including the blank consent line and any final LF.
            if (line_count > 0) {
                float counted_dip = static_cast<float>(line_count) *
                                    kBodyLineHeightDip * line_zoom;
                for (const auto& span : PlanRestrictedMarkdown(body_text_)) {
                    if (span.heading) {
                        counted_dip += (kBodyHeadingLineHeightDip - kBodyLineHeightDip) *
                                       line_zoom;
                    }
                }
                need_body_dip = (std::max)(need_body_dip, counted_dip);
            }
        }
        const float body_top = card_layout_.body_rect_dip.top_dip;
        const float needed_card_h =
            body_top + need_body_dip + kExplainPopoverBodyBottomInsetDip +
            kExplainPopoverFooterHeightDip;
        // Never shrink below the designed default, never exceed the clamp
        // ladder (the pure planner owns both bounds).
        const float target_h = (std::max)(kExplainPopoverDefaultHeightDip, needed_card_h);
        int work_w = 0;
        int work_h = 0;
        GetWorkAreaDips(work_w, work_h);
        const ExplainPopoverLayout probe = PlanExplainPopoverLayout(
            card_layout_.width_dip, target_h, static_cast<float>(work_w),
            static_cast<float>(work_h));
        const float goal_h = probe.height_dip;
        if (std::fabs(goal_h - card_layout_.height_dip) < 0.51f) break;
        // A VISIBLE card never shrinks: a mode/detail re-show arrives with the
        // short loading text and would otherwise flap (shrink to 380, grow
        // again with the answer). A hidden card is sized exactly to its
        // content on the next open, and growth is always allowed.
        if (goal_h < card_layout_.height_dip && ::IsWindowVisible(hwnd_) != FALSE) break;
        const float pad = shadow_pad_dip_;
        const int want_h = ui::ScaleDipsToPixels(
            static_cast<int>(std::lround(goal_h + 2.0f * pad)), dpi_);
        RECT wr = {};
        ::GetWindowRect(hwnd_, &wr);
        if ((wr.bottom - wr.top) == want_h) break;
        int x = wr.left;
        int y = wr.top;
        if (::IsWindowVisible(hwnd_) != FALSE) {
            // A grown card keeps its top-left corner but must stay inside the
            // monitor work rect (a delta can arrive while the card is pinned
            // near the screen bottom).
            HMONITOR mon = ::MonitorFromWindow(hwnd_, MONITOR_DEFAULTTONEAREST);
            MONITORINFO mi = {};
            mi.cbSize = sizeof(MONITORINFO);
            if (mon && ::GetMonitorInfoW(mon, &mi)) {
                const int w_px = wr.right - wr.left;
                if (y + want_h > mi.rcWork.bottom - 4) y = mi.rcWork.bottom - want_h - 4;
                if (y < mi.rcWork.top + 4) y = mi.rcWork.top + 4;
                if (x + w_px > mi.rcWork.right - 4) x = mi.rcWork.right - w_px - 4;
                if (x < mi.rcWork.left + 4) x = mi.rcWork.left + 4;
            }
        }
        // WM_SIZE is sent synchronously and re-enters LayoutChildren; the
        // guard above makes that inner call plan only, and this loop runs one
        // more pass in case the taller card grew the quoted panel (3-line
        // clamp), which moves body_top down again.
        ::SetWindowPos(hwnd_, nullptr, x, y, wr.right - wr.left, want_h,
                       SWP_NOZORDER | SWP_NOACTIVATE);
        if (::IsWindowVisible(hwnd_) != FALSE) {
            ::GetWindowRect(hwnd_, &presented_rect_);
        }
    }
    g_size_sync_active = false;
}

void ExplainPopoverWindow::ReplanLayout() {
    if (!hwnd_) return;
    RECT client = {};
    ::GetClientRect(hwnd_, &client);
    const float scale = static_cast<float>(dpi_) / 96.0f;
    const float cw_dip = static_cast<float>(client.right - client.left) / scale;
    const float ch_dip = static_cast<float>(client.bottom - client.top) / scale;
    client_w_dip_ = static_cast<int>(cw_dip + 0.5f);
    client_h_dip_ = static_cast<int>(ch_dip + 0.5f);
    const float pad = shadow_pad_dip_;
    const float card_w = (std::max)(1.0f, cw_dip - 2.0f * pad);
    const float card_h = (std::max)(1.0f, ch_dip - 2.0f * pad);

    int work_w = 0;
    int work_h = 0;
    GetWorkAreaDips(work_w, work_h);

    const bool has_strip = truncated_ || user_gguf_caveat_;
    const ExplainPopoverLayout max_layout = PlanExplainPopoverLayout(
        card_w, card_h, static_cast<float>(work_w), static_cast<float>(work_h));
    const int allowed_lines = ExplainPopoverMaxQuotedLinesForHeight(max_layout.height_dip);
    int quote_lines = 1;
    {
        const float text_w = (std::max)(
            10.0f, max_layout.width_dip - (2.0f * kExplainPopoverSidePaddingDip + 10.0f + 13.0f));
        quote_lines = MeasureQuoteLineCount(text_w);
        if (quote_lines < 1) quote_lines = 1;
        if (quote_lines > allowed_lines) quote_lines = allowed_lines;
    }
    card_layout_ = PlanExplainPopoverLayoutForQuote(
        card_w, card_h, static_cast<float>(work_w), static_cast<float>(work_h),
        quote_lines, has_strip);

    ui_rtl_ = IsRtlLocale(I18n::GetCurrentLocale());
    RefreshLabelWidths();

    const std::wstring title = TitleLabel();
    const float title_w = MeasureExplainLabelWidthDip(dwrite_factory_, title, 11.0f, 600);
    const float chip_label_w = MeasureExplainLabelWidthDip(dwrite_factory_, engine_label_, 8.5f, 600);
    const float pin_label_w = MeasureExplainLabelWidthDip(dwrite_factory_, PinLabel(), 9.0f, 400);
    header_plan_ = PlanExplainPopoverHeader(card_layout_.width_dip, title_w, chip_label_w,
                                            !engine_label_.empty(), pin_label_w);
    // 261231 FIX 3 (F5 pill label fit): measure the 4th label with the pill
    // font (600 = the active weight, the wider of the two states) so the
    // planner can widen only that segment instead of hard-clipping it.
    const float image_pill_label_w = MeasureExplainLabelWidthDip(
        dwrite_factory_, I18n::Get(StringId::ExplainImageTranslate), 9.5f, 600);
    mode_plan_ = PlanExplainPopoverModePills(
        card_layout_.mode_pill_rect_dip.left_dip, card_layout_.mode_pill_rect_dip.top_dip,
        // 261231 (CEO F5): the gated 4th pill widens the container to 284 DIP, so
        // the right clamp must open to the card's full inner width (the layout's
        // mode_pill_rect_dip keeps its pinned 214 DIP band for the 3-pill state;
        // this only relaxes the clamp when the 4th pill is offered).
        image_translate_allowed_ ? (card_layout_.width_dip - kExplainPopoverSidePaddingDip)
                                 : card_layout_.mode_pill_rect_dip.right_dip,
        image_translate_allowed_, image_pill_label_w);
    footer_plan_ = PlanExplainPopoverFooter(card_layout_.width_dip,
                                            card_layout_.footer_rect_dip.top_dip, state_,
                                            label_widths_);
    RebuildFocusOrder();
    PlaceBodyChild();
    PositionCaret();
    ::InvalidateRect(hwnd_, nullptr, FALSE);
}

void ExplainPopoverWindow::PlaceBodyChild() {
    if (!hwnd_ || !body_edit_) return;
    const float pad = shadow_pad_dip_;
    const ExplainRectDip& b = card_layout_.body_rect_dip;
    const float left = b.left_dip + pad;
    const float top = b.top_dip + pad;
    const float right = b.right_dip + pad;
    const float bottom = b.bottom_dip + pad;
    const int x = ui::ScaleDipsToPixels(static_cast<int>(std::lround(left)), dpi_);
    const int y = ui::ScaleDipsToPixels(static_cast<int>(std::lround(top)), dpi_);
    const int w_px = (std::max)(0, ui::ScaleDipsToPixels(
                                      static_cast<int>(std::lround((std::max)(0.0f, right - left))),
                                      dpi_));
    const int h_px = (std::max)(0, ui::ScaleDipsToPixels(
                                      static_cast<int>(std::lround((std::max)(0.0f, bottom - top))),
                                      dpi_));
    ::MoveWindow(body_edit_, x, y, w_px, h_px, TRUE);
}

// ---- D2D / DWrite resources ------------------------------------------------

bool ExplainPopoverWindow::EnsureRenderTarget() {
    if (dc_target_ && brush_) return true;
    if (!d2d_factory_) return false;
    if (!dc_target_) {
        // 261227 2E (audit §4.3 item 2): the popover window is fully opaque
        // (the full-client DIB is SRCCOPY-blitted, no layered alpha), so the
        // DCRenderTarget uses ALPHA_MODE_IGNORE. That unlocks ClearType text
        // (D2D only enables it on opaque targets), matching the crisp child
        // RichEdit50W; alpha values still blend against the opaque buffer.
        const D2D1_RENDER_TARGET_PROPERTIES props = D2D1::RenderTargetProperties(
            D2D1_RENDER_TARGET_TYPE_DEFAULT,
            D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_IGNORE));
        if (FAILED(d2d_factory_->CreateDCRenderTarget(&props, &dc_target_)) || !dc_target_) {
            dc_target_ = nullptr;
            return false;
        }
        // Explicit ClearType (the opaque target's default, pinned here so a
        // future target change cannot silently drop back to grayscale).
        dc_target_->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_CLEARTYPE);
    }
    if (!brush_) {
        if (FAILED(dc_target_->CreateSolidColorBrush(D2D1::ColorF(D2D1::ColorF::White), &brush_)) ||
            !brush_) {
            brush_ = nullptr;
            return false;
        }
    }
    if (!round_stroke_) {
        const D2D1_STROKE_STYLE_PROPERTIES sp = D2D1::StrokeStyleProperties(
            D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND,
            D2D1_LINE_JOIN_ROUND, 10.0f, D2D1_DASH_STYLE_SOLID, 0.0f);
        d2d_factory_->CreateStrokeStyle(&sp, nullptr, 0, &round_stroke_);
    }
    return true;
}

void ExplainPopoverWindow::ReleaseRenderTarget() {
    if (dc_target_) {
        dc_target_->Release();
        dc_target_ = nullptr;
    }
    if (brush_) {
        brush_->Release();
        brush_ = nullptr;
    }
}

bool ExplainPopoverWindow::EnsureRenderBuffer(int width_px, int height_px) {
    if (width_px <= 0 || height_px <= 0) return false;
    if (mem_dc_ && dib_ && buf_w_px_ == width_px && buf_h_px_ == height_px) return true;
    FreeRenderBuffer();
    const HDC screen = ::GetDC(nullptr);
    mem_dc_ = ::CreateCompatibleDC(screen);
    BITMAPINFO bmi = {};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = width_px;
    bmi.bmiHeader.biHeight = -height_px; // top-down DIB
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;
    dib_ = ::CreateDIBSection(mem_dc_ ? mem_dc_ : screen, &bmi, DIB_RGB_COLORS, &dib_bits_,
                              nullptr, 0);
    ::ReleaseDC(nullptr, screen);
    if (!mem_dc_ || !dib_) {
        FreeRenderBuffer();
        return false;
    }
    old_dib_ = static_cast<HBITMAP>(::SelectObject(mem_dc_, dib_));
    // 261227 FR-W2-C F-7: a failed select must not leave the buffer marked
    // usable (fail soft: release both handles and let the next frame retry).
    if (!old_dib_ || old_dib_ == HGDI_ERROR) {
        old_dib_ = nullptr;
        FreeRenderBuffer();
        return false;
    }
    buf_w_px_ = width_px;
    buf_h_px_ = height_px;
    return true;
}

void ExplainPopoverWindow::FreeRenderBuffer() {
    if (mem_dc_) {
        if (old_dib_) {
            ::SelectObject(mem_dc_, old_dib_);
            old_dib_ = nullptr;
        }
        if (dib_) {
            ::DeleteObject(dib_);
            dib_ = nullptr;
        }
        ::DeleteDC(mem_dc_);
        mem_dc_ = nullptr;
    }
    dib_bits_ = nullptr;
    buf_w_px_ = 0;
    buf_h_px_ = 0;
}

bool ExplainPopoverWindow::EnsureTextFormats() {
    if (title_fmt_) return true;
    if (!dwrite_factory_) return false;
    auto make = [&](float pt, int weight, DWRITE_TEXT_ALIGNMENT align,
                    DWRITE_PARAGRAPH_ALIGNMENT palign, float line_dip, bool wrap,
                    bool ellipsis) -> IDWriteTextFormat* {
        IDWriteTextFormat* f = nullptr;
        const float size_dip = pt * 96.0f / 72.0f;
        if (FAILED(dwrite_factory_->CreateTextFormat(
                L"Segoe UI", nullptr, static_cast<DWRITE_FONT_WEIGHT>(weight),
                DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, size_dip, L"", &f)) ||
            !f) {
            return nullptr;
        }
        f->SetTextAlignment(align);
        f->SetParagraphAlignment(palign);
        f->SetWordWrapping(wrap ? DWRITE_WORD_WRAPPING_WRAP : DWRITE_WORD_WRAPPING_NO_WRAP);
        if (line_dip > 0.0f) {
            f->SetLineSpacing(DWRITE_LINE_SPACING_METHOD_UNIFORM, line_dip, line_dip * 0.8f);
        }
        if (ellipsis) {
            IDWriteInlineObject* sign = nullptr;
            if (SUCCEEDED(dwrite_factory_->CreateEllipsisTrimmingSign(f, &sign)) && sign) {
                DWRITE_TRIMMING trimming = {DWRITE_TRIMMING_GRANULARITY_CHARACTER, 0, 0};
                f->SetTrimming(&trimming, sign);
                sign->Release();
            }
        }
        return f;
    };
    title_fmt_ = make(11.0f, 600, DWRITE_TEXT_ALIGNMENT_LEADING,
                      DWRITE_PARAGRAPH_ALIGNMENT_CENTER, 0.0f, false, true);
    chip_fmt_ = make(8.5f, 600, DWRITE_TEXT_ALIGNMENT_LEADING,
                     DWRITE_PARAGRAPH_ALIGNMENT_CENTER, 0.0f, false, true);
    quote_fmt_ = make(9.5f, 400, DWRITE_TEXT_ALIGNMENT_LEADING,
                      DWRITE_PARAGRAPH_ALIGNMENT_NEAR,
                      kExplainPopoverQuotedLineHeightDip, true, false);
    pill_fmt_ = make(9.5f, 400, DWRITE_TEXT_ALIGNMENT_CENTER,
                     DWRITE_PARAGRAPH_ALIGNMENT_CENTER, 0.0f, false, true);
    pill_active_fmt_ = make(9.5f, 600, DWRITE_TEXT_ALIGNMENT_CENTER,
                            DWRITE_PARAGRAPH_ALIGNMENT_CENTER, 0.0f, false, true);
    button_fmt_ = make(9.0f, 400, DWRITE_TEXT_ALIGNMENT_CENTER,
                       DWRITE_PARAGRAPH_ALIGNMENT_CENTER, 0.0f, false, true);
    button_primary_fmt_ = make(9.0f, 600, DWRITE_TEXT_ALIGNMENT_CENTER,
                               DWRITE_PARAGRAPH_ALIGNMENT_CENTER, 0.0f, false, true);
    small_fmt_ = make(8.5f, 400, DWRITE_TEXT_ALIGNMENT_LEADING,
                      DWRITE_PARAGRAPH_ALIGNMENT_CENTER, 0.0f, false, true);
    status_fmt_ = make(9.0f, 400, DWRITE_TEXT_ALIGNMENT_LEADING,
                       DWRITE_PARAGRAPH_ALIGNMENT_CENTER, 0.0f, false, true);
    pin_fmt_ = make(9.0f, 400, DWRITE_TEXT_ALIGNMENT_LEADING,
                    DWRITE_PARAGRAPH_ALIGNMENT_CENTER, 0.0f, false, true);
    return title_fmt_ != nullptr;
}

void ExplainPopoverWindow::ReleaseTextFormats() {
    for (IDWriteTextFormat** f : {&title_fmt_, &chip_fmt_, &quote_fmt_, &pill_fmt_,
                                  &pill_active_fmt_, &button_fmt_, &button_primary_fmt_,
                                  &small_fmt_, &status_fmt_, &pin_fmt_}) {
        if (*f) {
            (*f)->Release();
            *f = nullptr;
        }
    }
}

bool ExplainPopoverWindow::CreateD2DResources() {
    if (!d2d_factory_) {
        if (FAILED(::D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED,
                                       __uuidof(ID2D1Factory), nullptr,
                                       reinterpret_cast<void**>(&d2d_factory_))) ||
            !d2d_factory_) {
            return false;
        }
    }
    if (!dwrite_factory_) {
        if (FAILED(::DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
                                         reinterpret_cast<IUnknown**>(&dwrite_factory_))) ||
            !dwrite_factory_) {
            return false;
        }
    }
    if (!EnsureTextFormats()) return false;
    return EnsureRenderTarget();
}

void ExplainPopoverWindow::DestroyD2DResources() {
    ReleaseRenderTarget();
    if (round_stroke_) {
        round_stroke_->Release();
        round_stroke_ = nullptr;
    }
    ReleaseTextFormats();
    FreeRenderBuffer();
    if (dwrite_factory_) {
        dwrite_factory_->Release();
        dwrite_factory_ = nullptr;
    }
    if (d2d_factory_) {
        d2d_factory_->Release();
        d2d_factory_ = nullptr;
    }
}

// ---- body formatting -------------------------------------------------------

void ExplainPopoverWindow::SetBodyRichText(const std::wstring& text) {
    // 261230 F-01 (reverted): the plain string passes through - see the
    // UseHighContrast comment; pre-normalizing to CRLF misaligns the
    // PlanRestrictedMarkdown span offsets in the RichEdit position space.
    body_text_ = text;
    if (!body_edit_) return;
    ::SendMessageW(body_edit_, WM_SETTEXT, 0, reinterpret_cast<LPARAM>(body_text_.c_str()));
    ApplyBodyFormatting();
    if (state_ == ExplainPopoverState::Streaming) {
        PositionCaret();
    }
    ui::a11y::NotifyTextChanged(hwnd_);
}

// Restricted markdown applied through explicit CHARFORMAT2W spans over the
// PLAIN Unicode body text: never RTF stream-in, never HTML, never an
// embedded browser control.
void ExplainPopoverWindow::ApplyBodyFormatting() {
    if (!body_edit_) return;
    const auto& theme = ui::GetActiveTheme();
    const bool hc = UseHighContrast();
    const COLORREF text_color = hc ? ::GetSysColor(COLOR_WINDOWTEXT)
                                   : ThemeColor(theme.text_primary);
    const COLORREF accent = hc ? ::GetSysColor(COLOR_WINDOWTEXT)
                               : ThemeColor(theme.accent_primary);
    const COLORREF body_bg = hc ? ::GetSysColor(COLOR_WINDOW)
                                : ThemeColor(theme.surface_canvas);

    // RichEdit paints its client from its OWN background color; the
    // WM_CTLCOLOREDIT brush alone leaves the body white (and the WM_PRINTCLIENT
    // capture path never sends that message at all). F4.
    if (rich_edit_loaded_) {
        ::SendMessageW(body_edit_, EM_SETBKGNDCOLOR, 0, static_cast<LPARAM>(body_bg));
    }

    // Reset the whole body to the plain body format first.
    CHARFORMAT2W base = {};
    base.cbSize = sizeof(CHARFORMAT2W);
    base.dwMask = CFM_BOLD | CFM_SIZE | CFM_COLOR | CFM_FACE;
    base.dwEffects = 0;
    // 261230: the CHARFORMAT geometry follows the shared zoom. AT_LEAST keeps
    // Korean/Japanese glyph ascent and descent inside the line box instead of
    // clipping them to an exact 16/20 DIP grid (yHeight 200 twips = 10 pt,
    // dyLineSpacing 300 = 20 DIP at scale 1.0).
    const float body_zoom = ui::TextZoomScale();
    base.yHeight = static_cast<WORD>(std::lround(200.0f * body_zoom));
    base.crTextColor = text_color;
    wcscpy_s(base.szFaceName, theme.font_ui);
    ::SendMessageW(body_edit_, EM_SETCHARFORMAT, SCF_ALL, reinterpret_cast<LPARAM>(&base));

    // Base paragraph geometry: at least 20 DIP line height (300 twips), no
    // numbering/indent (per-span bullets re-apply their own).
    {
        CHARRANGE all = {0, ::GetWindowTextLengthW(body_edit_)};
        ::SendMessageW(body_edit_, EM_EXSETSEL, 0, reinterpret_cast<LPARAM>(&all));
        PARAFORMAT2 pf = {};
        pf.cbSize = sizeof(PARAFORMAT2);
        pf.dwMask = PFM_LINESPACING | PFM_NUMBERING | PFM_OFFSET | PFM_STARTINDENT;
        pf.bLineSpacingRule = 3; // at least
        pf.dyLineSpacing = static_cast<LONG>(std::lround(300.0f * body_zoom)); // 20 DIP
        pf.wNumbering = 0;
        pf.dxOffset = 0;
        pf.dxStartIndent = 0;
        ::SendMessageW(body_edit_, EM_SETPARAFORMAT, 0, reinterpret_cast<LPARAM>(&pf));
    }

    if (rich_edit_loaded_) {
        const std::vector<ExplainMarkdownSpan> spans = PlanRestrictedMarkdown(body_text_);
        for (const auto& span : spans) {
            CHARRANGE range = {};
            range.cpMin = static_cast<LONG>(span.text_begin);
            range.cpMax = static_cast<LONG>(span.text_end);
            ::SendMessageW(body_edit_, EM_EXSETSEL, 0, reinterpret_cast<LPARAM>(&range));
            CHARFORMAT2W cf = base;
            if (span.bold) cf.dwEffects |= CFE_BOLD;
            if (span.heading) {
                cf.dwEffects |= CFE_BOLD;
                // 12 pt (F3b redesign; was 15 pt), scaled with the shared zoom.
                cf.yHeight = static_cast<WORD>(std::lround(240.0f * body_zoom));
                cf.crTextColor = accent;
            }
            ::SendMessageW(body_edit_, EM_SETCHARFORMAT, SCF_SELECTION,
                           reinterpret_cast<LPARAM>(&cf));
            if (span.bullet_indent_level >= 0) {
                PARAFORMAT2 pf = {};
                pf.cbSize = sizeof(PARAFORMAT2);
                pf.dwMask = PFM_NUMBERING | PFM_OFFSET | PFM_STARTINDENT;
                pf.wNumbering = PFN_BULLET;
                pf.dxOffset = 240; // 12 DIP bullet indent
                pf.dxStartIndent = 240 * (span.bullet_indent_level + 1);
                ::SendMessageW(body_edit_, EM_SETPARAFORMAT, 0, reinterpret_cast<LPARAM>(&pf));
            } else if (span.heading) {
                PARAFORMAT2 pf = {};
                pf.cbSize = sizeof(PARAFORMAT2);
                pf.dwMask = PFM_LINESPACING;
                pf.bLineSpacingRule = 3; // at least
                pf.dyLineSpacing = static_cast<LONG>(std::lround(360.0f * body_zoom)); // 24 DIP
                ::SendMessageW(body_edit_, EM_SETPARAFORMAT, 0,
                               reinterpret_cast<LPARAM>(&pf));
            }
        }
    }

    // Source-text direction is content-driven (bidi_utils): RTL content gets
    // ES_RIGHT on the read-only RichEdit (spec §9; never WS_EX_LAYOUTRTL).
    {
        const bool content_rtl = GuessBaseDirection(body_text_) == TextDirection::RTL;
        const LONG_PTR style = ::GetWindowLongPtrW(body_edit_, GWL_STYLE);
        const LONG_PTR want = content_rtl ? (style | ES_RIGHT) : (style & ~ES_RIGHT);
        if (want != style) {
            ::SetWindowLongPtrW(body_edit_, GWL_STYLE, want);
        }
    }

    // Leave the caret at the top, read-only.
    CHARRANGE top = {0, 0};
    ::SendMessageW(body_edit_, EM_EXSETSEL, 0, reinterpret_cast<LPARAM>(&top));
}

// ---- streaming caret -------------------------------------------------------

void ExplainPopoverWindow::RefreshCaretVisibility() {
    if (!caret_) return;
    if (state_ != ExplainPopoverState::Streaming) {
        ::ShowWindow(caret_, SW_HIDE);
        return;
    }
    ::ShowWindow(caret_, caret_on_ ? SW_SHOWNOACTIVATE : SW_HIDE);
}

void ExplainPopoverWindow::PositionCaret() {
    if (!caret_ || !body_edit_ || !hwnd_) return;
    if (state_ != ExplainPopoverState::Streaming) {
        ::ShowWindow(caret_, SW_HIDE);
        return;
    }
    const LONG len = static_cast<LONG>(body_text_.size());
    POINTL pos = {-1, -1};
    bool ok = false;
    auto query = [&](LONG index, POINTL& out) -> bool {
        POINTL p = {-1, -1};
        const LRESULT r = ::SendMessageW(body_edit_, EM_POSFROMCHAR,
                                         static_cast<WPARAM>(index),
                                         reinterpret_cast<LPARAM>(&p));
        if (r == -1) return false;
        if (p.x < 0 && p.y < 0) return false;
        out = p;
        return true;
    };
    ok = query(len, pos);
    if (!ok && len > 0) {
        ok = query(len - 1, pos);
        if (ok) {
            // Advance past the last character's advance width.
            const wchar_t last_ch[2] = {body_text_.back(), 0};
            HDC dc = ::GetDC(body_edit_);
            if (dc) {
                HGDIOBJ old = ::SelectObject(dc, body_font_);
                SIZE sz = {};
                if (::GetTextExtentPoint32W(dc, last_ch, 1, &sz)) pos.x += sz.cx;
                ::SelectObject(dc, old);
                ::ReleaseDC(body_edit_, dc);
            }
        }
    }
    if (!ok) {
        ::ShowWindow(caret_, SW_HIDE);
        return;
    }
    // RichEdit client px -> popover client px, with the CSS 2 DIP gap.
    const int gap_px = ui::ScaleDipsToPixels(2, dpi_);
    POINT pt = {pos.x + gap_px, pos.y + ui::ScaleDipsToPixels(1, dpi_)};
    ::MapWindowPoints(body_edit_, hwnd_, &pt, 1);
    RECT br = {};
    ::GetClientRect(body_edit_, &br);
    const int caret_w_px = (std::max)(1, ui::ScaleDipsToPixels(2, dpi_));
    // 261229 (CEO item 5): the caret tracks the zoomed body line height.
    const int caret_h_px = (std::max)(
        1, ui::ScaleDipsToPixels(
               static_cast<int>(std::lround(14.0f * ui::TextZoomScale())), dpi_));
    if (pos.y < 0 || pos.y + caret_h_px > br.bottom + ui::ScaleDipsToPixels(2, dpi_)) {
        ::ShowWindow(caret_, SW_HIDE);
        return;
    }
    ::MoveWindow(caret_, pt.x, pt.y, caret_w_px, caret_h_px, TRUE);
    RefreshCaretVisibility();
}

// ---- render-to-HDC (WM_PAINT / WM_PRINTCLIENT / frame capture) -------------

void ExplainPopoverWindow::RenderToHdc(HDC hdc, int width_px, int height_px, bool include_child) {
    if (!hwnd_ || !hdc || width_px <= 0 || height_px <= 0) return;
    if (!CreateD2DResources()) return;
    RECT client = {};
    ::GetClientRect(hwnd_, &client);
    const float scale = static_cast<float>(dpi_) / 96.0f;
    const float card_w_now = static_cast<float>(client.right - client.left) / scale -
                             2.0f * shadow_pad_dip_;
    const float card_h_now = static_cast<float>(client.bottom - client.top) / scale -
                             2.0f * shadow_pad_dip_;
    // 261229 (CEO items 1+5): the drift gate covers HEIGHT as well as width
    // (a content-driven resize must re-plan the hit rects, not just the paint)
    // and a live text-zoom change (the font is rebuilt and the card re-sized
    // inside LayoutChildren before this frame is drawn).
    const bool zoom_changed = body_edit_ != nullptr && g_body_font_zoom != ui::TextZoomScale();
    if (zoom_changed || std::fabs(card_layout_.width_dip - card_w_now) > 0.6f ||
        std::fabs(card_layout_.height_dip - card_h_now) > 0.6f) {
        LayoutChildren();
    }

    // 261227 P1-07: one bounded device-lost retry. Never BitBlt a DIB whose
    // EndDraw failed, including the second consecutive failure.
    bool rendered = false;
    for (int attempt = 0; attempt < 2; ++attempt) {
        if (!EnsureRenderTarget()) return;
        if (!EnsureRenderBuffer(width_px, height_px)) return;
        if (!dc_target_ || !mem_dc_ || !dib_) return;
        const RECT bind = {0, 0, width_px, height_px};
        const HRESULT bind_hr = dc_target_->BindDC(mem_dc_, &bind);
        if (FAILED(bind_hr)) {
            if (IsRecoverableDeviceLost(bind_hr)) {
                ReleaseRenderTarget();
                continue;
            }
            return;
        }
        dc_target_->SetDpi(static_cast<float>(dpi_), static_cast<float>(dpi_));
        dc_target_->BeginDraw();
        RenderCard(dc_target_);
        const HRESULT hr = dc_target_->EndDraw();
        if (IsRecoverableDeviceLost(hr)) {
            ReleaseRenderTarget();
            continue;
        }
        if (FAILED(hr)) return;
        rendered = true;
        break;
    }
    if (!rendered || !mem_dc_ || !dib_) return;
    ::BitBlt(hdc, 0, 0, width_px, height_px, mem_dc_, 0, 0, SRCCOPY);

    if (include_child && body_edit_) {
        RECT br = {};
        ::GetWindowRect(body_edit_, &br);
        POINT tl = {br.left, br.top};
        ::ScreenToClient(hwnd_, &tl);
        // The body is a RICHEDIT50W child; RichEdit empties its client on
        // WM_PRINTCLIENT instead of printing text, so the capture paints the
        // card's body background and leaves the control out (live WM_PAINT is
        // unaffected). F4.
        RECT body_client = {};
        ::GetClientRect(body_edit_, &body_client);
        const auto& theme = ui::GetActiveTheme();
        const bool hc = UseHighContrast();
        const COLORREF body_bg = hc ? ::GetSysColor(COLOR_WINDOW)
                                    : ThemeColor(theme.surface_canvas);
        const RECT fill = {tl.x, tl.y, tl.x + body_client.right, tl.y + body_client.bottom};
        HBRUSH bg_brush = ::CreateSolidBrush(body_bg); // 261227 FR-W2-C F-7: fail soft
        if (bg_brush) {
            ::FillRect(hdc, &fill, bg_brush);
            ::DeleteObject(bg_brush);
        }
        // GDI batches; the caller reads the DIB bits straight after this call.
        ::GdiFlush();
    }
}

bool ExplainPopoverWindow::RenderClientToHdcForTest(HDC hdc, int width_px, int height_px) {
    if (!hwnd_ || !hdc) return false;
    RenderToHdc(hdc, width_px, height_px, true);
    return true;
}

// ---- card renderer (D2D, card coordinate space translated by the halo) ----

ExplainPopoverWindow::HitTarget ExplainPopoverWindow::TargetForAction(ExplainFooterAction action) {
    switch (action) {
        case ExplainFooterAction::Copy: return HitTarget::Copy;
        case ExplainFooterAction::Simpler: return HitTarget::Simpler;
        case ExplainFooterAction::Detailed: return HitTarget::Detailed;
        case ExplainFooterAction::ViewTranslation: return HitTarget::ViewTranslation;
        case ExplainFooterAction::Cancel: return HitTarget::Cancel;
        case ExplainFooterAction::Configure: return HitTarget::Configure;
        case ExplainFooterAction::UseOnce: return HitTarget::UseOnce;
        case ExplainFooterAction::ImageConfirm: return HitTarget::ImageConfirm;
        case ExplainFooterAction::ConfigureExplainModel: return HitTarget::Configure;
        case ExplainFooterAction::VisionTrustConfirm: return HitTarget::VisionTrustConfirm;
    }
    return HitTarget::None;
}

void ExplainPopoverWindow::RenderCard(ID2D1RenderTarget* rt) {
    if (!rt || !brush_) return;
    const auto& theme = ui::GetActiveTheme();
    const bool hc = UseHighContrast();
    const bool rtl = ui_rtl_;
    const ExplainPopoverLayout& layout = card_layout_;
    const float w = layout.width_dip;
    const float h = layout.height_dip;
    const float pad = shadow_pad_dip_;

    const D2D1_COLOR_F c_canvas = hc ? SysColorF(COLOR_WINDOW, 1.0f)
                                     : ui::ColorFromHex(theme.surface_canvas, 1.0f);
    const D2D1_COLOR_F c_elevated = hc ? SysColorF(COLOR_BTNFACE, 1.0f)
                                       : ui::ColorFromHex(theme.surface_elevated, 1.0f);
    const D2D1_COLOR_F c_card = hc ? SysColorF(COLOR_BTNFACE, 1.0f)
                                   : ui::ColorFromHex(theme.surface_card, 1.0f);
    const D2D1_COLOR_F c_text = hc ? SysColorF(COLOR_WINDOWTEXT, 1.0f)
                                   : ui::ColorFromHex(theme.text_primary, 1.0f);
    const D2D1_COLOR_F c_text2 = hc ? SysColorF(COLOR_WINDOWTEXT, 1.0f)
                                    : ui::ColorFromHex(theme.text_secondary, 1.0f);
    const D2D1_COLOR_F c_text_dim = hc ? SysColorF(COLOR_WINDOWTEXT, 1.0f)
                                       : ui::ColorFromHex(theme.text_dim, 1.0f);
    const D2D1_COLOR_F c_accent = hc ? SysColorF(COLOR_HIGHLIGHT, 1.0f)
                                     : ui::ColorFromHex(theme.accent_primary, 1.0f);
    const D2D1_COLOR_F c_accent_text = hc ? SysColorF(COLOR_HIGHLIGHTTEXT, 1.0f)
                                          : ui::ColorFromHex(theme.accent_primary, 1.0f);
    const D2D1_COLOR_F c_accent_subtle = hc ? SysColorF(COLOR_HIGHLIGHT, 1.0f)
                                            : ui::ColorFromHex(theme.accent_subtle, 1.0f);
    const D2D1_COLOR_F c_focus = hc ? SysColorF(COLOR_WINDOWTEXT, 1.0f)
                                    : ui::ColorFromHex(theme.focus_ring, 1.0f);
    const D2D1_COLOR_F c_ready = ui::ColorFromHex(theme.state_ready, 1.0f);
    const D2D1_COLOR_F c_border_subtle = hc
        ? SysColorF(COLOR_WINDOWTEXT, 1.0f)
        : ui::ColorFromHex(theme.border_subtle, theme.border_subtle_alpha);
    const D2D1_COLOR_F c_border_hover = hc
        ? SysColorF(COLOR_HIGHLIGHT, 1.0f)
        : ui::ColorFromHex(theme.border_hover, theme.border_hover_alpha);
    const D2D1_COLOR_F c_border_outer = hc
        ? SysColorF(COLOR_WINDOWTEXT, 1.0f)
        : ui::ColorFromHex(theme.border_outer, theme.border_outer_alpha);

    rt->SetTransform(D2D1::Matrix3x2F::Identity());
    rt->Clear(c_canvas);
    rt->SetTransform(D2D1::Matrix3x2F::Translation(pad, pad));

    // Elevated card: shadow pad 6 on Windows 10 (spec §6); on Windows 11 the
    // moat is gone (pad = 0) and the DWM native frame owns the elevation.
    // High contrast keeps a flat COLOR_WINDOW card with a 1 px
    // COLOR_WINDOWTEXT border (no shadow).
    const D2D1_RECT_F card = D2D1::RectF(0.5f, 0.5f, w - 0.5f, h - 0.5f);
    if (hc) {
        brush_->SetColor(c_canvas);
        rt->FillRectangle(D2D1::RectF(0.0f, 0.0f, w, h), brush_);
        brush_->SetColor(c_border_outer);
        rt->DrawRectangle(card, brush_, 1.0f);
    } else {
        ui::DrawElevatedCard(rt, card, theme.card_radius, 1.0f, theme, 1.0f, pad);
        if (!(pad > 0.0f)) {
            // 261227 2E (audit §2.2 P1-10): Windows 11's DWM native frame owns
            // the drop shadow, so the redundant software moat is removed and a
            // pixel-snapped 1 DIP specular rim on the outer card edge takes its
            // place as the lit edge of the card. It sits on the outer border
            // ring, never on the inset bezel DrawElevatedCard already
            // highlights, so the bezel's top stroke is not double-blended.
            const float rim_half = ui::SnapStrokeHalfDip(
                kExplainPopoverWin11RimDip, static_cast<float>(dpi_));
            const float rim_r = (std::max)(0.0f, theme.card_radius - rim_half);
            brush_->SetColor(ui::ColorFromHex(
                theme.border_inner, (std::min)(1.0f, theme.border_inner_alpha + 0.02f)));
            rt->DrawRoundedRectangle(D2D1::RoundedRect(card, rim_r, rim_r), brush_,
                                     rim_half * 2.0f);
        }
    }

    auto rect = [&](const ExplainRectDip& r) -> D2D1_RECT_F {
        const ExplainRectDip m = rtl ? ExplainMirrorRectX(r, w) : r;
        return D2D1::RectF(m.left_dip, m.top_dip, m.right_dip, m.bottom_dip);
    };
    auto hv = [&](HitTarget t) -> float { return hover_t_[static_cast<int>(t)]; };
    auto focus_ring = [&](const D2D1_RECT_F& r, float radius) {
        const D2D1_RECT_F fr = D2D1::RectF(r.left - 2.0f, r.top - 2.0f, r.right + 2.0f,
                                           r.bottom + 2.0f);
        brush_->SetColor(c_focus);
        rt->DrawRoundedRectangle(D2D1::RoundedRect(fr, radius + 2.0f, radius + 2.0f), brush_,
                                 2.0f);
    };

    // ---- header band (40 DIP) ---------------------------------------------
    {
        const D2D1_RECT_F icon = rect(header_plan_.icon_rect_dip);
        ui::DrawExplainIcon(rt, icon, hc ? c_text : c_accent, 1.5f);
        if (title_fmt_) {
            SetFormatDirection(title_fmt_, rtl, DWRITE_TEXT_ALIGNMENT_LEADING);
            brush_->SetColor(c_text);
            const std::wstring title = TitleLabel();
            rt->DrawText(title.c_str(), static_cast<UINT32>(title.size()), title_fmt_,
                         rect(header_plan_.title_rect_dip), brush_, D2D1_DRAW_TEXT_OPTIONS_CLIP);
        }
        if (header_plan_.has_chip) {
            const D2D1_RECT_F chip = rect(header_plan_.chip_rect_dip);
            const float cr = theme.badge_radius;
            brush_->SetColor(c_accent_subtle);
            rt->FillRoundedRectangle(D2D1::RoundedRect(chip, cr, cr), brush_);
            brush_->SetColor(c_accent_text);
            const float cy = (chip.top + chip.bottom) * 0.5f;
            rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(chip.left + 10.0f, cy), 2.0f, 2.0f),
                            brush_);
            if (chip_fmt_) {
                SetFormatDirection(chip_fmt_, rtl, DWRITE_TEXT_ALIGNMENT_LEADING);
                const D2D1_RECT_F cr_text = D2D1::RectF(chip.left + 17.0f, chip.top,
                                                        chip.right - 8.0f, chip.bottom);
                rt->DrawText(engine_label_.c_str(), static_cast<UINT32>(engine_label_.size()),
                             chip_fmt_, cr_text, brush_, D2D1_DRAW_TEXT_OPTIONS_CLIP);
            }
        }
    }

    // ---- pin pill ---------------------------------------------------------
    {
        const D2D1_RECT_F pr = rect(header_plan_.pin_rect_dip);
        const float r = theme.control_radius;
        const HitTarget t = HitTarget::Pin;
        const float v = hv(t);
        const bool pressed = pressed_ == t;
        const bool active = pinned_;
        D2D1_COLOR_F fg;
        if (hc) {
            if (active || pressed || v > 0.0f) {
                brush_->SetColor(SysColorF(COLOR_HIGHLIGHT, 1.0f));
                rt->FillRoundedRectangle(D2D1::RoundedRect(pr, r, r), brush_);
                brush_->SetColor(SysColorF(COLOR_WINDOWTEXT, 1.0f));
                rt->DrawRoundedRectangle(D2D1::RoundedRect(pr, r, r), brush_, 1.0f);
                fg = SysColorF(COLOR_HIGHLIGHTTEXT, 1.0f);
            } else {
                brush_->SetColor(SysColorF(COLOR_WINDOWTEXT, 1.0f));
                rt->DrawRoundedRectangle(D2D1::RoundedRect(pr, r, r), brush_, 1.0f);
                fg = c_text;
            }
        } else if (active) {
            brush_->SetColor(ui::ColorFromHex(theme.accent_subtle, 1.0f));
            rt->FillRoundedRectangle(D2D1::RoundedRect(pr, r, r), brush_);
            brush_->SetColor(ui::ColorFromHex(theme.accent_primary, 0.55f));
            rt->DrawRoundedRectangle(D2D1::RoundedRect(pr, r, r), brush_, 1.0f);
            fg = ui::ColorFromHex(theme.accent_primary, 1.0f);
        } else if (pressed) {
            brush_->SetColor(ui::ColorFromHex(theme.surface_pressed, 1.0f));
            rt->FillRoundedRectangle(D2D1::RoundedRect(pr, r, r), brush_);
            brush_->SetColor(ui::ColorFromHex(theme.border_subtle, theme.border_subtle_alpha));
            rt->DrawRoundedRectangle(D2D1::RoundedRect(pr, r, r), brush_, 1.0f);
            fg = ui::ColorFromHex(theme.text_primary, 1.0f);
        } else if (v > 0.0f) {
            brush_->SetColor(MixColor(ui::ColorFromHex(theme.surface_canvas, 1.0f),
                                      ui::ColorFromHex(theme.surface_hover, 1.0f), v));
            rt->FillRoundedRectangle(D2D1::RoundedRect(pr, r, r), brush_);
            brush_->SetColor(MixColor(c_border_subtle, c_border_hover, v));
            rt->DrawRoundedRectangle(D2D1::RoundedRect(pr, r, r), brush_, 1.0f);
            fg = MixColor(ui::ColorFromHex(theme.text_secondary, 1.0f),
                          ui::ColorFromHex(theme.text_primary, 1.0f), v);
        } else {
            brush_->SetColor(c_border_subtle);
            rt->DrawRoundedRectangle(D2D1::RoundedRect(pr, r, r), brush_, 1.0f);
            fg = ui::ColorFromHex(theme.text_secondary, 1.0f);
        }
        brush_->SetColor(fg);
        const float cy = (pr.top + pr.bottom) * 0.5f;
        const D2D1_RECT_F picon = rtl
            ? D2D1::RectF(pr.right - 22.0f, cy - 6.0f, pr.right - 10.0f, cy + 6.0f)
            : D2D1::RectF(pr.left + 10.0f, cy - 6.0f, pr.left + 22.0f, cy + 6.0f);
        DrawPinGlyph(rt, brush_, picon, 1.5f, round_stroke_);
        if (pin_fmt_) {
            SetFormatDirection(pin_fmt_, rtl, DWRITE_TEXT_ALIGNMENT_LEADING);
            const D2D1_RECT_F lr = rtl
                ? D2D1::RectF(pr.left + 6.0f, pr.top, pr.right - 27.0f, pr.bottom)
                : D2D1::RectF(pr.left + 27.0f, pr.top, pr.right - 6.0f, pr.bottom);
            const std::wstring label = PinLabel();
            rt->DrawText(label.c_str(), static_cast<UINT32>(label.size()), pin_fmt_, lr, brush_,
                         D2D1_DRAW_TEXT_OPTIONS_CLIP);
        }
        if (focus_ == t) focus_ring(pr, r);
    }

    // ---- close button -----------------------------------------------------
    {
        const D2D1_RECT_F cr = rect(header_plan_.close_rect_dip);
        const float r = theme.control_radius;
        const HitTarget t = HitTarget::Close;
        const float v = hv(t);
        const bool pressed = pressed_ == t;
        D2D1_COLOR_F fg;
        if (hc) {
            if (pressed || v > 0.0f) {
                brush_->SetColor(SysColorF(COLOR_HIGHLIGHT, 1.0f));
                rt->FillRoundedRectangle(D2D1::RoundedRect(cr, r, r), brush_);
                fg = SysColorF(COLOR_HIGHLIGHTTEXT, 1.0f);
            } else {
                fg = c_text;
            }
        } else {
            if (pressed) {
                brush_->SetColor(ui::ColorFromHex(theme.surface_pressed, 1.0f));
                rt->FillRoundedRectangle(D2D1::RoundedRect(cr, r, r), brush_);
            } else if (v > 0.0f) {
                brush_->SetColor(MixColor(ui::ColorFromHex(theme.surface_canvas, 1.0f),
                                          ui::ColorFromHex(theme.surface_hover, 1.0f), v));
                rt->FillRoundedRectangle(D2D1::RoundedRect(cr, r, r), brush_);
            }
            fg = MixColor(ui::ColorFromHex(theme.text_secondary, 1.0f),
                          ui::ColorFromHex(theme.text_primary, 1.0f), v);
        }
        brush_->SetColor(fg);
        const float cx = (cr.left + cr.right) * 0.5f;
        const float cy = (cr.top + cr.bottom) * 0.5f;
        // 261227 2E: icons.hpp ClearX (round caps/joins) replaces the notched
        // two-line DrawCloseGlyph; same 12x12 box and 1.6 DIP stroke.
        DrawVectorIcon(rt, brush_, ui::icons::IconKind::ClearX,
                       D2D1::RectF(cx - 6.0f, cy - 6.0f, cx + 6.0f, cy + 6.0f), 1.6f);
        if (focus_ == t) focus_ring(cr, r);
    }

    // ---- quoted source panel + accent rail + optional strip ---------------
    {
        const D2D1_RECT_F qp = rect(layout.quoted_rect_dip);
        const float qr = theme.badge_radius;
        brush_->SetColor(c_card);
        rt->FillRoundedRectangle(D2D1::RoundedRect(qp, qr, qr), brush_);
        brush_->SetColor(c_border_subtle);
        rt->DrawRoundedRectangle(D2D1::RoundedRect(qp, qr, qr), brush_, 1.0f);

        // 3-DIP accent source rail, 6 DIP from the panel top/bottom, rounded
        // on the outer edge (radius 2) - mirrored to the right edge in RTL.
        const ExplainRectDip rail_ltr{layout.quoted_rect_dip.left_dip,
                                      layout.quoted_rect_dip.top_dip + 6.0f,
                                      layout.quoted_rect_dip.left_dip + 3.0f,
                                      layout.quoted_rect_dip.bottom_dip - 6.0f};
        const ExplainRectDip rail_dip = rtl ? ExplainMirrorRectX(rail_ltr, w) : rail_ltr;
        const D2D1_RECT_F rail = D2D1::RectF(rail_dip.left_dip, rail_dip.top_dip,
                                             rail_dip.right_dip, rail_dip.bottom_dip);
        if (rail.bottom > rail.top && rail.right > rail.left) {
            rt->PushAxisAlignedClip(rail, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
            const D2D1_RECT_F rail_fill = rtl
                ? D2D1::RectF(rail.left - 2.0f, rail.top, rail.right, rail.bottom)
                : D2D1::RectF(rail.left, rail.top, rail.right + 2.0f, rail.bottom);
            brush_->SetColor(hc ? SysColorF(COLOR_HIGHLIGHT, 1.0f)
                                : ui::ColorFromHex(theme.accent_primary, 0.9f));
            rt->FillRoundedRectangle(D2D1::RoundedRect(rail_fill, 2.0f, 2.0f), brush_);
            rt->PopAxisAlignedClip();
        }

        // Quote text: the clamped box owns NO bottom padding - the panel pads
        // (line N+1 can never bleed into the strip).
        const int lines = (std::max)(1, layout.quoted_lines);
        if (quote_fmt_) {
            const float text_top = layout.quoted_rect_dip.top_dip + 8.0f;
            const ExplainRectDip t_ltr{layout.quoted_rect_dip.left_dip + 13.0f, text_top,
                                       layout.quoted_rect_dip.right_dip - 10.0f,
                                       text_top + kExplainPopoverQuotedLineHeightDip *
                                                      static_cast<float>(lines)};
            const ExplainRectDip t_dip = rtl ? ExplainMirrorRectX(t_ltr, w) : t_ltr;
            const D2D1_RECT_F tr = D2D1::RectF(t_dip.left_dip, t_dip.top_dip, t_dip.right_dip,
                                               t_dip.bottom_dip);
            const bool content_rtl = GuessBaseDirection(source_text_) == TextDirection::RTL;
            quote_fmt_->SetReadingDirection(content_rtl
                                                ? DWRITE_READING_DIRECTION_RIGHT_TO_LEFT
                                                : DWRITE_READING_DIRECTION_LEFT_TO_RIGHT);
            quote_fmt_->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);
            brush_->SetColor(c_text2);
            if (source_text_.empty()) {
                constexpr wchar_t kEllipsis[] = L"\u2026";
                rt->DrawText(kEllipsis, 1, quote_fmt_, tr, brush_, D2D1_DRAW_TEXT_OPTIONS_CLIP);
            } else {
                rt->DrawText(source_text_.c_str(), static_cast<UINT32>(source_text_.size()),
                             quote_fmt_, tr, brush_, D2D1_DRAW_TEXT_OPTIONS_CLIP);
            }
        }

        if (layout.quoted_strip && small_fmt_) {
            const ExplainRectDip s_ltr{layout.quoted_rect_dip.left_dip + 13.0f,
                                       layout.quoted_rect_dip.bottom_dip - 16.0f,
                                       layout.quoted_rect_dip.right_dip - 10.0f,
                                       layout.quoted_rect_dip.bottom_dip - 4.0f};
            const ExplainRectDip s_dip = rtl ? ExplainMirrorRectX(s_ltr, w) : s_ltr;
            const D2D1_RECT_F sr = D2D1::RectF(s_dip.left_dip, s_dip.top_dip, s_dip.right_dip,
                                               s_dip.bottom_dip);
            SetFormatDirection(small_fmt_, rtl, DWRITE_TEXT_ALIGNMENT_LEADING);
            brush_->SetColor(hc ? SysColorF(COLOR_WINDOWTEXT, 1.0f)
                                : ui::ColorFromHex(theme.accent_primary, 1.0f));
            const std::wstring strip = I18n::Get(truncated_ ? StringId::ExplainInputTruncated
                                                            : StringId::ExplainUserGgufCaveat);
            rt->DrawText(strip.c_str(), static_cast<UINT32>(strip.size()), small_fmt_, sr,
                         brush_, D2D1_DRAW_TEXT_OPTIONS_CLIP);
        }
    }

    // ---- mode pills (segmented control, 30 DIP band) ----------------------
    {
        const D2D1_RECT_F container = rect(mode_plan_.container_rect_dip);
        const float cr = theme.control_radius + kExplainPopoverModeInsetDip;
        brush_->SetColor(c_card);
        rt->FillRoundedRectangle(D2D1::RoundedRect(container, cr, cr), brush_);
        brush_->SetColor(c_border_subtle);
        rt->DrawRoundedRectangle(D2D1::RoundedRect(container, cr, cr), brush_, 1.0f);
        constexpr StringId kModeIds[4] = {StringId::ExplainModePlain, StringId::ExplainModeSummary,
                                          StringId::ExplainModeContext,
                                          StringId::ExplainImageTranslate}; // 261231 (CEO F5)
        const int mode_segment_count = mode_plan_.segment_count;
        for (int i = 0; i < mode_segment_count; ++i) {
            const HitTarget t = i == 0 ? HitTarget::Mode0
                                       : (i == 1 ? HitTarget::Mode1
                                                 : (i == 2 ? HitTarget::Mode2
                                                           : HitTarget::Mode3));
            const bool shown = IsTargetShown(t);
            const D2D1_RECT_F sr = rect(mode_plan_.segment_rects_dip[i]);
            const float sr_radius = theme.control_radius;
            const bool active = static_cast<int>(mode_) == i;
            const bool pressed = pressed_ == t && shown;
            const float v = shown ? hv(t) : 0.0f;
            if (shown) {
                if (active) {
                    brush_->SetColor(c_accent_subtle);
                    rt->FillRoundedRectangle(D2D1::RoundedRect(sr, sr_radius, sr_radius), brush_);
                    brush_->SetColor(hc ? SysColorF(COLOR_WINDOWTEXT, 1.0f)
                                        : ui::ColorFromHex(theme.accent_primary, 0.35f));
                    rt->DrawRoundedRectangle(D2D1::RoundedRect(sr, sr_radius, sr_radius), brush_, 1.0f);
                } else if (hc && (pressed || v > 0.0f)) {
                    brush_->SetColor(SysColorF(COLOR_HIGHLIGHT, 1.0f));
                    rt->FillRoundedRectangle(D2D1::RoundedRect(sr, sr_radius, sr_radius), brush_);
                } else if (pressed) {
                    brush_->SetColor(ui::ColorFromHex(theme.surface_pressed, 1.0f));
                    rt->FillRoundedRectangle(D2D1::RoundedRect(sr, sr_radius, sr_radius), brush_);
                } else if (v > 0.0f) {
                    brush_->SetColor(MixColor(ui::ColorFromHex(theme.surface_card, 1.0f),
                                              ui::ColorFromHex(theme.surface_hover, 1.0f), v));
                    rt->FillRoundedRectangle(D2D1::RoundedRect(sr, sr_radius, sr_radius), brush_);
                }
            }
            D2D1_COLOR_F fg;
            if (hc) {
                if (active) fg = SysColorF(COLOR_HIGHLIGHTTEXT, 1.0f);
                else if ((pressed || v > 0.0f) && shown) fg = SysColorF(COLOR_HIGHLIGHTTEXT, 1.0f);
                else fg = c_text;
            } else if (active) {
                fg = ui::ColorFromHex(theme.accent_primary, 1.0f);
            } else {
                fg = MixColor(ui::ColorFromHex(theme.text_secondary, 1.0f),
                              ui::ColorFromHex(theme.text_primary, 1.0f), v);
            }
            brush_->SetColor(fg);
            IDWriteTextFormat* fmt = active ? pill_active_fmt_ : pill_fmt_;
            if (fmt) {
                SetFormatDirection(fmt, rtl, DWRITE_TEXT_ALIGNMENT_CENTER);
                const std::wstring label = I18n::Get(kModeIds[i]);
                rt->DrawText(label.c_str(), static_cast<UINT32>(label.size()), fmt, sr, brush_,
                             D2D1_DRAW_TEXT_OPTIONS_CLIP);
            }
            if (shown && focus_ == t) focus_ring(sr, sr_radius);
        }
    }

    // ---- footer band (44 DIP) ---------------------------------------------
    const float footer_top = layout.footer_rect_dip.top_dip;
    {
        // Fill clipped to the band so only the card's bottom rounded corners
        // apply (the rounded rect's top corners stay above the clip).
        rt->PushAxisAlignedClip(D2D1::RectF(0.0f, footer_top, w, h),
                                D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
        const float card_r = hc ? 0.0f : theme.card_radius;
        brush_->SetColor(c_elevated);
        rt->FillRoundedRectangle(
            D2D1::RoundedRect(D2D1::RectF(0.5f, footer_top - card_r, w - 0.5f, h - 0.5f),
                              card_r, card_r),
            brush_);
        rt->PopAxisAlignedClip();
        // Top hairline (border_subtle, full width).
        brush_->SetColor(c_border_subtle);
        rt->DrawLine(D2D1::Point2F(0.5f, footer_top), D2D1::Point2F(w - 0.5f, footer_top),
                     brush_, 1.0f);
    }

    for (int i = 0; i < footer_plan_.button_count; ++i) {
        const ExplainFooterButtonPlan& b = footer_plan_.buttons[i];
        const D2D1_RECT_F br = rect(b.rect_dip);
        const float r = theme.control_radius;
        const HitTarget t = TargetForAction(b.action);
        const float v = hv(t);
        const bool pressed = pressed_ == t;
        const bool copied = b.action == ExplainFooterAction::Copy && copied_feedback_;
        D2D1_COLOR_F fg;
        if (b.primary) {
            if (hc) {
                brush_->SetColor(SysColorF(COLOR_HIGHLIGHT, 1.0f));
                rt->FillRoundedRectangle(D2D1::RoundedRect(br, r, r), brush_);
                fg = SysColorF(COLOR_HIGHLIGHTTEXT, 1.0f);
            } else {
                const D2D1_COLOR_F base = ui::ColorFromHex(theme.accent_primary, 1.0f);
                D2D1_COLOR_F fill = MixColor(base, ui::ColorFromHex(theme.focus_ring, 1.0f), v);
                if (pressed) fill = DarkenColor(base, 0.90f);
                brush_->SetColor(fill);
                rt->FillRoundedRectangle(D2D1::RoundedRect(br, r, r), brush_);
                fg = ui::ColorFromHex(theme.accent_ink, 1.0f);
            }
        } else if (copied) {
            if (hc) {
                brush_->SetColor(SysColorF(COLOR_HIGHLIGHT, 1.0f));
                rt->FillRoundedRectangle(D2D1::RoundedRect(br, r, r), brush_);
                fg = SysColorF(COLOR_HIGHLIGHTTEXT, 1.0f);
            } else {
                // 261227 2E (§3.3-D copy feedback beat on the existing copied
                // state): a 1.2 s emerald pulse of the ready fill/outline
                // (sin 0 -> 1 -> 0); reduced motion holds the rest alphas.
                float pulse = 0.0f;
                if (MotionEnabled()) {
                    const double elapsed =
                        ui::motion::MotionNowSeconds() - copied_pop_start_seconds_;
                    if (elapsed > 0.0 && elapsed < kCopiedPopPulseSeconds) {
                        constexpr float kPi = 3.14159265f;
                        const float phase =
                            static_cast<float>(elapsed / kCopiedPopPulseSeconds);
                        pulse = static_cast<float>(std::sin(kPi * phase));
                        if (!(pulse > 0.0f)) pulse = 0.0f;
                    }
                }
                brush_->SetColor(ui::ColorFromHex(theme.state_ready, 0.15f + 0.09f * pulse));
                rt->FillRoundedRectangle(D2D1::RoundedRect(br, r, r), brush_);
                brush_->SetColor(ui::ColorFromHex(theme.state_ready, 0.65f + 0.25f * pulse));
                rt->DrawRoundedRectangle(D2D1::RoundedRect(br, r, r), brush_, 1.0f);
                fg = c_ready;
            }
        } else if (hc) {
            if (pressed || v > 0.0f) {
                brush_->SetColor(SysColorF(COLOR_HIGHLIGHT, 1.0f));
                rt->FillRoundedRectangle(D2D1::RoundedRect(br, r, r), brush_);
                brush_->SetColor(SysColorF(COLOR_WINDOWTEXT, 1.0f));
                rt->DrawRoundedRectangle(D2D1::RoundedRect(br, r, r), brush_, 1.0f);
                fg = SysColorF(COLOR_HIGHLIGHTTEXT, 1.0f);
            } else {
                brush_->SetColor(SysColorF(COLOR_BTNFACE, 1.0f));
                rt->FillRoundedRectangle(D2D1::RoundedRect(br, r, r), brush_);
                brush_->SetColor(SysColorF(COLOR_WINDOWTEXT, 1.0f));
                rt->DrawRoundedRectangle(D2D1::RoundedRect(br, r, r), brush_, 1.0f);
                fg = c_text;
            }
        } else {
            D2D1_COLOR_F fill = ui::ColorFromHex(theme.surface_card, 1.0f);
            D2D1_COLOR_F stroke = c_border_subtle;
            fg = ui::ColorFromHex(theme.text_secondary, 1.0f);
            if (pressed) {
                fill = ui::ColorFromHex(theme.surface_pressed, 1.0f);
            } else if (v > 0.0f) {
                fill = MixColor(fill, ui::ColorFromHex(theme.surface_hover, 1.0f), v);
                stroke = MixColor(stroke, c_border_hover, v);
                fg = MixColor(fg, ui::ColorFromHex(theme.text_primary, 1.0f), v);
            }
            brush_->SetColor(fill);
            rt->FillRoundedRectangle(D2D1::RoundedRect(br, r, r), brush_);
            brush_->SetColor(stroke);
            rt->DrawRoundedRectangle(D2D1::RoundedRect(br, r, r), brush_, 1.0f);
        }
        brush_->SetColor(fg);
        const float cy = (br.top + br.bottom) * 0.5f;
        if (b.action == ExplainFooterAction::Copy) {
            const D2D1_RECT_F ic = rtl
                ? D2D1::RectF(br.right - 22.0f, cy - 6.0f, br.right - 10.0f, cy + 6.0f)
                : D2D1::RectF(br.left + 10.0f, cy - 6.0f, br.left + 22.0f, cy + 6.0f);
            if (copied) {
                // 261227 2E (§3.3-B copy pop, existing copied-feedback state):
                // a 160 ms EaseOutBack micro-pop (0.6 -> 1.0) on the check
                // glyph; reduced motion draws it at 1:1 (static check).
                float pop = 1.0f;
                if (MotionEnabled()) {
                    const double elapsed =
                        ui::motion::MotionNowSeconds() - copied_pop_start_seconds_;
                    if (elapsed >= 0.0 && elapsed < kCopiedPopSeconds) {
                        const float progress =
                            static_cast<float>(elapsed / kCopiedPopSeconds);
                        pop = 0.6f + 0.4f * ui::motion::EaseOutBack(progress);
                    }
                }
                if (pop != 1.0f) {
                    const D2D1_POINT_2F c = D2D1::Point2F((ic.left + ic.right) * 0.5f, cy);
                    D2D1_MATRIX_3X2_F saved;
                    rt->GetTransform(&saved);
                    rt->SetTransform(D2D1::Matrix3x2F::Scale(pop, pop, c) * saved);
                    DrawVectorIcon(rt, brush_, ui::icons::IconKind::Check, ic, 1.5f);
                    rt->SetTransform(saved);
                } else {
                    DrawVectorIcon(rt, brush_, ui::icons::IconKind::Check, ic, 1.5f);
                }
            } else {
                DrawVectorIcon(rt, brush_, ui::icons::IconKind::Copy, ic, 1.4f);
            }
            if (button_fmt_) {
                SetFormatDirection(button_fmt_, rtl, DWRITE_TEXT_ALIGNMENT_LEADING);
                const D2D1_RECT_F tr = rtl
                    ? D2D1::RectF(br.left + 6.0f, br.top, br.right - 27.0f, br.bottom)
                    : D2D1::RectF(br.left + 27.0f, br.top, br.right - 6.0f, br.bottom);
                const std::wstring label = ActionLabel(ExplainFooterAction::Copy);
                rt->DrawText(label.c_str(), static_cast<UINT32>(label.size()), button_fmt_, tr,
                             brush_, D2D1_DRAW_TEXT_OPTIONS_CLIP);
            }
        } else if (b.action == ExplainFooterAction::ViewTranslation) {
            const float content = 17.0f + label_widths_.view_translation;
            const float start = br.left + (std::max)(0.0f, ((br.right - br.left) - content) * 0.5f);
            D2D1_RECT_F ic = D2D1::RectF(start, cy - 6.0f, start + 12.0f, cy + 6.0f);
            D2D1_RECT_F tr = D2D1::RectF(start + 17.0f, br.top, br.right - 2.0f, br.bottom);
            if (rtl) {
                ic = MirrorRectIn(ic, br);
                tr = MirrorRectIn(tr, br);
                D2D1_MATRIX_3X2_F saved;
                rt->GetTransform(&saved);
                const D2D1_POINT_2F c = D2D1::Point2F((ic.left + ic.right) * 0.5f, cy);
                rt->SetTransform(D2D1::Matrix3x2F::Scale(-1.0f, 1.0f, c) * saved);
                DrawVectorIcon(rt, brush_, ui::icons::IconKind::Swap, ic, 1.5f);
                rt->SetTransform(saved);
            } else {
                DrawVectorIcon(rt, brush_, ui::icons::IconKind::Swap, ic, 1.5f);
            }
            if (button_primary_fmt_) {
                SetFormatDirection(button_primary_fmt_, rtl, DWRITE_TEXT_ALIGNMENT_LEADING);
                const std::wstring label = ActionLabel(ExplainFooterAction::ViewTranslation);
                rt->DrawText(label.c_str(), static_cast<UINT32>(label.size()),
                             button_primary_fmt_, tr, brush_, D2D1_DRAW_TEXT_OPTIONS_CLIP);
            }
        } else {
            IDWriteTextFormat* fmt = b.primary ? button_primary_fmt_ : button_fmt_;
            if (fmt) {
                SetFormatDirection(fmt, rtl, DWRITE_TEXT_ALIGNMENT_CENTER);
                const std::wstring label = ActionLabel(b.action);
                rt->DrawText(label.c_str(), static_cast<UINT32>(label.size()), fmt, br, brush_,
                             D2D1_DRAW_TEXT_OPTIONS_CLIP);
            }
        }
        if (focus_ == t) focus_ring(br, r);
    }

    // ---- streaming status cluster (spinner + status text) -----------------
    if (footer_plan_.show_status) {
        const D2D1_RECT_F sp = rect(footer_plan_.spinner_rect_dip);
        const D2D1_RECT_F st = rect(footer_plan_.status_rect_dip);
        if (state_ == ExplainPopoverState::ImageConsent) {
            // 261229_0003 B U7: the image-consent card's secondary label +
            // icon affordance — a still Explain icon in the planner's icon
            // slot + "이미지 설명" (DragModeImageExplain), never the spinner.
            const D2D1_RECT_F ic = sp.right > sp.left
                ? sp
                : (rtl ? D2D1::RectF(st.right - 16.0f, st.top + 5.0f, st.right, st.bottom - 5.0f)
                       : D2D1::RectF(st.left, st.top + 5.0f, st.left + 16.0f, st.bottom - 5.0f));
            brush_->SetColor(c_text_dim);
            DrawVectorIcon(rt, brush_, ui::icons::IconKind::Explain, ic, 1.5f);
            if (status_fmt_) {
                SetFormatDirection(status_fmt_, rtl, DWRITE_TEXT_ALIGNMENT_LEADING);
                brush_->SetColor(c_text_dim);
                const std::wstring label = I18n::Get(StringId::DragModeImageExplain);
                const D2D1_RECT_F tr = rtl
                    ? D2D1::RectF(st.left, st.top, ic.left - 6.0f, st.bottom)
                    : D2D1::RectF(ic.right + 6.0f, st.top, st.right, st.bottom);
                rt->DrawText(label.c_str(), static_cast<UINT32>(label.size()),
                             status_fmt_, tr, brush_, D2D1_DRAW_TEXT_OPTIONS_CLIP);
            }
        } else {
        if (status_fmt_) {
            SetFormatDirection(status_fmt_, rtl, DWRITE_TEXT_ALIGNMENT_LEADING);
            brush_->SetColor(c_text_dim);
            const std::wstring label = I18n::Get(StringId::ExplainLoading);
            rt->DrawText(label.c_str(), static_cast<UINT32>(label.size()), status_fmt_, st,
                         brush_, D2D1_DRAW_TEXT_OPTIONS_CLIP);
        }
        if (sp.right > sp.left) {
            // 261227 2E: reduced motion = static spinner (no ticks, fixed
            // angle); motion rotates on the QPC phase from the show start.
            float angle = 0.0f;
            if (MotionEnabled()) {
                const double elapsed = ui::motion::MotionNowSeconds() - anim_start_seconds_;
                const double period = static_cast<double>(kSpinnerPeriodSeconds);
                double phase = elapsed - period * std::floor(elapsed / period);
                if (!(phase > 0.0)) phase = 0.0;
                angle = static_cast<float>(phase / period) * 360.0f;
            }
            brush_->SetColor(hc ? SysColorF(COLOR_WINDOWTEXT, 1.0f) : c_accent);
            DrawSpinnerGlyph(rt, brush_, sp, angle, 1.8f, round_stroke_);
        }
        }
    }
}

// ---- hit testing & focus ----------------------------------------------------

bool ExplainPopoverWindow::IsTargetShown(HitTarget target) const {
    // 261229 (CEO item 1): the mode pills are painted in EVERY state (the
    // container + the three labels are drawn unconditionally in RenderCard),
    // so they are hittable in every state. Before this, only Complete and
    // Streaming returned true here while the labels still painted - in the
    // PromptFallback / SetupRequired / SecretWarning / Error cards every click
    // on a pill hit-tested to None and died in the WM_LBUTTONDOWN fall-through.
    if (target == HitTarget::Mode0 || target == HitTarget::Mode1 ||
        target == HitTarget::Mode2) {
        return true;
    }
    // 261231 (CEO F5): the ImageTranslate pill is hittable ONLY when the run is
    // an image on the OpenAI route; every other run never renders or hits it.
    if (target == HitTarget::Mode3) {
        return image_translate_allowed_;
    }
    switch (state_) {
        case ExplainPopoverState::Complete:
            return target == HitTarget::Pin || target == HitTarget::Close ||
                   target == HitTarget::Body ||
                   target == HitTarget::Copy || target == HitTarget::Simpler ||
                   target == HitTarget::Detailed || target == HitTarget::ViewTranslation;
        case ExplainPopoverState::Streaming:
            return target == HitTarget::Pin || target == HitTarget::Close ||
                   target == HitTarget::Body || target == HitTarget::Cancel;
        case ExplainPopoverState::SetupRequired:
            return target == HitTarget::Pin || target == HitTarget::Close ||
                   target == HitTarget::Body || target == HitTarget::Configure ||
                   target == HitTarget::ViewTranslation;
        case ExplainPopoverState::PromptFallback:
            return target == HitTarget::Pin || target == HitTarget::Close ||
                   target == HitTarget::Body || target == HitTarget::UseOnce ||
                   target == HitTarget::ViewTranslation;
        case ExplainPopoverState::SecretWarning:
            return target == HitTarget::Pin || target == HitTarget::Close ||
                   target == HitTarget::Body || target == HitTarget::Cancel ||
                   target == HitTarget::UseOnce || target == HitTarget::ViewTranslation;
        case ExplainPopoverState::ImageConsent:
            // 261229_0003 B U7: [취소] (default dismiss) + the confirm CTA.
            return target == HitTarget::Pin || target == HitTarget::Close ||
                   target == HitTarget::Body || target == HitTarget::Cancel ||
                   target == HitTarget::ImageConfirm;
        case ExplainPopoverState::VisionRequired:
            // 261229_0003 B U7: the jump-to-settings action only.
            return target == HitTarget::Pin || target == HitTarget::Close ||
                   target == HitTarget::Body || target == HitTarget::Configure;
        case ExplainPopoverState::VisionTrust:
            // 261230 (vision trust): [취소] (default decline) + the trust CTA.
            return target == HitTarget::Pin || target == HitTarget::Close ||
                   target == HitTarget::Body || target == HitTarget::Cancel ||
                   target == HitTarget::VisionTrustConfirm;
        case ExplainPopoverState::Error:
            return target == HitTarget::Pin || target == HitTarget::Close ||
                   target == HitTarget::Body;
    }
    return false;
}

ExplainPopoverWindow::HitTarget ExplainPopoverWindow::HitTestDip(float x_dip, float y_dip) const {
    auto in = [&](const ExplainRectDip& r) -> bool {
        const ExplainRectDip m =
            ui_rtl_ ? ExplainMirrorRectX(r, card_layout_.width_dip) : r;
        return x_dip >= m.left_dip && x_dip < m.right_dip &&
               y_dip >= m.top_dip && y_dip < m.bottom_dip;
    };
    if (IsTargetShown(HitTarget::Pin) && in(header_plan_.pin_rect_dip)) return HitTarget::Pin;
    if (IsTargetShown(HitTarget::Close) && in(header_plan_.close_rect_dip)) return HitTarget::Close;
    // 261229 (CEO item 1): the hit region is the whole PAINTED 214x30
    // container, not just the three 68x24 segment rects. The 3 DIP inset ring
    // and the 2 DIP segment gaps used to fall through to None (a dead strip
    // inside a control that looks continuous); a point in the band now snaps
    // to the segment under it, or to the nearest segment centre.
    if (IsTargetShown(HitTarget::Mode0) && in(mode_plan_.container_rect_dip)) {
        const float xr = ui_rtl_ ? (card_layout_.width_dip - x_dip) : x_dip;
        int best = 0;
        float best_d = 0.0f;
        const int seg_count = mode_plan_.segment_count;
        for (int i = 0; i < seg_count; ++i) {
            const ExplainRectDip& s = mode_plan_.segment_rects_dip[i];
            if (xr >= s.left_dip && xr < s.right_dip) {
                best = i;
                best_d = 0.0f;
                break;
            }
            const float d = std::fabs(xr - (s.left_dip + s.right_dip) * 0.5f);
            if (i == 0 || d < best_d) {
                best = i;
                best_d = d;
            }
        }
        return best == 0 ? HitTarget::Mode0
                         : (best == 1 ? HitTarget::Mode1
                                      : (best == 2 ? HitTarget::Mode2 : HitTarget::Mode3));
    }
    for (int i = 0; i < footer_plan_.button_count; ++i) {
        const ExplainFooterButtonPlan& b = footer_plan_.buttons[i];
        if (in(b.rect_dip)) return TargetForAction(b.action);
    }
    if (in(card_layout_.body_rect_dip)) return HitTarget::Body;
    return HitTarget::None;
}

void ExplainPopoverWindow::RebuildFocusOrder() {
    focus_count_ = 0;
    auto add = [&](HitTarget t) {
        if (focus_count_ < 16) focus_order_[focus_count_++] = t;
    };
    add(HitTarget::Pin);
    add(HitTarget::Close);
    for (HitTarget t : {HitTarget::Mode0, HitTarget::Mode1, HitTarget::Mode2,
                        HitTarget::Mode3}) {
        if (IsTargetShown(t)) add(t);
    }
    if (IsTargetShown(HitTarget::Body)) add(HitTarget::Body);
    for (int i = 0; i < footer_plan_.button_count; ++i) {
        add(TargetForAction(footer_plan_.buttons[i].action));
    }
    bool found = false;
    for (int i = 0; i < focus_count_; ++i) {
        if (focus_order_[i] == focus_) found = true;
    }
    if (!found) focus_ = HitTarget::None;
}

void ExplainPopoverWindow::CycleFocus(bool backward) {
    if (focus_count_ <= 0) {
        focus_ = HitTarget::None;
        return;
    }
    int idx = -1;
    for (int i = 0; i < focus_count_; ++i) {
        if (focus_order_[i] == focus_) idx = i;
    }
    int next = 0;
    if (idx < 0) {
        next = backward ? focus_count_ - 1 : 0;
    } else if (backward) {
        next = (idx - 1 + focus_count_) % focus_count_;
    } else {
        next = (idx + 1) % focus_count_;
    }
    focus_ = focus_order_[next];
    if (focus_ == HitTarget::Body) {
        if (body_edit_) ::SetFocus(body_edit_);
    } else {
        ::SetFocus(hwnd_);
    }
    ::InvalidateRect(hwnd_, nullptr, FALSE);
}

void ExplainPopoverWindow::ActivateTarget(HitTarget target) {
    const uint64_t gen = active_gen_;
    switch (target) {
        case HitTarget::Pin:
            pinned_ = !pinned_;
            LayoutChildren();
            ::InvalidateRect(hwnd_, nullptr, FALSE);
            return;
        case HitTarget::Close:
            DoDismiss();
            return;
        case HitTarget::Mode0:
        case HitTarget::Mode1:
        case HitTarget::Mode2:
        case HitTarget::Mode3: { // 261231 (CEO F5): the gated ImageTranslate pill
            const ExplainPromptMode mode =
                target == HitTarget::Mode0
                    ? ExplainPromptMode::Plain
                    : (target == HitTarget::Mode1
                           ? ExplainPromptMode::Summary
                           : (target == HitTarget::Mode2 ? ExplainPromptMode::Context
                                                         : ExplainPromptMode::ImageTranslate));
            mode_ = mode;
            // 261229 (CEO items 1+3): paint the active pill SYNCHRONOUSLY so
            // the visible style switches before the fresh request is submitted
            // (UpdateWindow flushes the invalidation now instead of waiting for
            // the pump to go idle). on_request re-plans in the owner, so the
            // consent/host gates apply unchanged to the new mode.
            ::InvalidateRect(hwnd_, nullptr, FALSE);
            ::UpdateWindow(hwnd_);
            if (callbacks_.on_request) {
                callbacks_.on_request(gen, mode_, detail_);
            }
            return;
        }
        case HitTarget::Cancel:
            if (state_ == ExplainPopoverState::SecretWarning ||
                state_ == ExplainPopoverState::ImageConsent) {
                // SEC-04: the warning card's default action is Cancel.
                // 261229_0003 B U7: the image-consent card's default is
                // cancel too — dismiss drops the staged attachment (the
                // on_dismissed callback runs DropExplainImageMirror in main).
                DoDismiss();
            } else if (state_ == ExplainPopoverState::VisionTrust) {
                // 261230 (vision trust): declining the trust gate is the honest
                // refusal — the owner drops the staged attachment (zero egress)
                // and shows the vision-requirement card.
                if (callbacks_.on_decline_vision_trust) {
                    callbacks_.on_decline_vision_trust(gen);
                } else {
                    DoDismiss();
                }
            } else if (callbacks_.on_cancel) {
                callbacks_.on_cancel(gen);
            }
            return;
        case HitTarget::Copy:
            SetClipboardTextAsUserCopy(body_text_);
            copied_feedback_ = true;
            copied_pop_start_seconds_ = ui::motion::MotionNowSeconds();
            // 261227 2E: the copied label holds for 1.5 s on a ONE-SHOT timer so
            // it reverts in both motion modes without a sustained repaint tick.
            if (hwnd_ && !copied_timer_active_) {
                copied_timer_active_ =
                    ::SetTimer(hwnd_, kTimerCopiedId, kCopiedFeedbackMs, nullptr) != 0;
            }
            LayoutChildren(); // the copied label may be wider than Copy
            UpdateAnimArming(); // 1.2 s emerald pulse + 160 ms check micro-pop
            ::InvalidateRect(hwnd_, nullptr, FALSE);
            return;
        case HitTarget::Simpler:
        case HitTarget::Detailed:
            detail_ = target == HitTarget::Simpler ? ExplainPromptDetail::Simpler
                                                   : ExplainPromptDetail::Detailed;
            if (callbacks_.on_request) {
                callbacks_.on_request(gen, mode_, detail_);
            }
            return;
        case HitTarget::ViewTranslation:
            if (callbacks_.on_view_translation) {
                callbacks_.on_view_translation(gen);
            }
            return;
        case HitTarget::Configure:
            if (callbacks_.on_configure_openai) callbacks_.on_configure_openai();
            return;
        case HitTarget::UseOnce:
            if (callbacks_.on_use_openai_once) {
                // 261226_0001 remediation (item 4): the one-shot consent
                // honors the user's CURRENT mode/detail selection.
                callbacks_.on_use_openai_once(gen, mode_, detail_, consented_origin_);
            }
            return;
        case HitTarget::ImageConfirm:
            // 261229_0003 B U7: confirm proceeds with the existing explain run
            // using the staged clipboard image (owner reads the mirror for gen).
            if (callbacks_.on_confirm_image) {
                callbacks_.on_confirm_image(gen, mode_, detail_);
            }
            return;
        case HitTarget::VisionTrustConfirm:
            // 261230 (vision trust): confirm persists the (origin, model) trust
            // decision and re-submits the staged image under the existing image
            // consent rules (owner reads the mirror for gen).
            if (callbacks_.on_confirm_vision_trust) {
                callbacks_.on_confirm_vision_trust(gen, mode_, detail_);
            }
            return;
        default:
            return;
    }
}

// ---- animation ---------------------------------------------------------------

// 261227 2E (audit §2.2 P1-10): the reduced-motion gate is the shared cached
// motion::ReducedMotionEnabled() (SPI_GETCLIENTAREAANIMATION, invalidated on
// WM_SETTINGCHANGE), never a per-tick SPI query.
bool ExplainPopoverWindow::MotionEnabled() const {
    return !ui::motion::ReducedMotionEnabled();
}

// 261227 2E (audit §3.2): one shared AnimationScheduler entry drives every
// beat (15 ms cadence in motion). Under reduced motion Register() dispatches a
// single synchronous terminal tick and arms no timer, giving the one-shot
// scene update; the entry is then dropped so zero timers stay armed.
void ExplainPopoverWindow::ArmAnim() {
    if (!hwnd_ || anim_id_ != ui::AnimationScheduler::kInvalidId) return;
    const int id = anim_.Register([this](float dt) { OnAnimTick(dt); });
    if (id == ui::AnimationScheduler::kInvalidId) return;
    anim_id_ = id;
    if (ui::motion::ReducedMotionEnabled()) {
        DisarmAnim();
    }
}

void ExplainPopoverWindow::DisarmAnim() {
    if (anim_id_ == ui::AnimationScheduler::kInvalidId) return;
    const int id = anim_id_;
    anim_id_ = ui::AnimationScheduler::kInvalidId;
    anim_.Unregister(id);
}

// True while a beat still needs ticks in motion mode: the streaming spinner +
// caret blink, an in-flight hover fade, or the copied-feedback pop/pulse.
// Reduced motion never needs a sustained timer.
bool ExplainPopoverWindow::AnimNeedsTicks() const {
    if (!hwnd_ || ui::motion::ReducedMotionEnabled()) return false;
    if (state_ == ExplainPopoverState::Streaming) return true;
    for (int i = 1; i < static_cast<int>(HitTarget::Count); ++i) {
        const float target = (hover_ == static_cast<HitTarget>(i)) ? 1.0f : 0.0f;
        if (hover_t_[i] != target) return true;
    }
    if (copied_feedback_) {
        const double elapsed = ui::motion::MotionNowSeconds() - copied_pop_start_seconds_;
        if (elapsed < kCopiedPopPulseSeconds) return true;
    }
    return false;
}

void ExplainPopoverWindow::UpdateAnimArming() {
    if (!hwnd_) return;
    if (AnimNeedsTicks()) ArmAnim();
    else DisarmAnim();
}

// 261227 2E: a hover target change fades on the scheduler (120 ms alpha lerp)
// or snaps in place under reduced motion (zero timers).
void ExplainPopoverWindow::KickHoverAnim() {
    if (ui::motion::ReducedMotionEnabled()) {
        for (int i = 1; i < static_cast<int>(HitTarget::Count); ++i) {
            hover_t_[i] = (hover_ == static_cast<HitTarget>(i)) ? 1.0f : 0.0f;
        }
        return;
    }
    ArmAnim();
}

void ExplainPopoverWindow::OnAnimTick(float dt_seconds) {
    const bool motion = MotionEnabled();
    const float dt = (dt_seconds > 0.0f)
                         ? (std::min)(dt_seconds, ui::motion::kMaxStepSeconds)
                         : 0.0f;
    bool motion_active = false;
    bool caret_changed = false;
    for (int i = 1; i < static_cast<int>(HitTarget::Count); ++i) {
        const float target = (hover_ == static_cast<HitTarget>(i)) ? 1.0f : 0.0f;
        float& cur = hover_t_[i];
        if (cur == target) continue;
        if (motion) {
            const float step = dt / kHoverFadeSeconds;
            cur = target > cur ? (std::min)(target, cur + step) : (std::max)(target, cur - step);
        } else {
            cur = target; // reduced motion: snap to the target
        }
        motion_active = true;
    }
    if (state_ == ExplainPopoverState::Streaming) {
        bool on = true; // reduced motion: steady caret
        if (motion) {
            const double elapsed = ui::motion::MotionNowSeconds() - anim_start_seconds_;
            const long long phase_ms = static_cast<long long>(elapsed * 1000.0);
            on = phase_ms >= 0 && ((phase_ms / kCaretBlinkMs) % 2) == 0;
        }
        if (on != caret_on_) {
            caret_on_ = on;
            RefreshCaretVisibility();
            caret_changed = true;
        }
        if (motion) motion_active = true; // rotating spinner repaints (motion only)
    }
    if (motion && copied_feedback_) {
        // 261227 2E: the copied-feedback beat (160 ms check pop + 1.2 s emerald
        // pulse) repaints only while it is actually running.
        const double elapsed = ui::motion::MotionNowSeconds() - copied_pop_start_seconds_;
        if (elapsed >= 0.0 && elapsed < kCopiedPopPulseSeconds) motion_active = true;
    }
    // 261227 2E (audit §2.2 P1-10): the dirty flag is raised only when a
    // motion beat moved or the caret toggled - a reduced-motion tick repaints
    // nothing.
    if (motion_active || caret_changed) {
        ::InvalidateRect(hwnd_, nullptr, FALSE);
    }
    if (!AnimNeedsTicks()) DisarmAnim();
}

void ExplainPopoverWindow::UpdateHoverFromPoint(POINT pt_px) {
    const float scale = static_cast<float>(dpi_) / 96.0f;
    const float x_dip = static_cast<float>(pt_px.x) / scale - shadow_pad_dip_;
    const float y_dip = static_cast<float>(pt_px.y) / scale - shadow_pad_dip_;
    HitTarget t = HitTestDip(x_dip, y_dip);
    if (t == HitTarget::Body) t = HitTarget::None; // the RichEdit child owns its own hover
    if (t != hover_) {
        hover_ = t;
        KickHoverAnim();
        ::InvalidateRect(hwnd_, nullptr, FALSE);
    }
    if (!tracking_mouse_) {
        TRACKMOUSEEVENT tme = {};
        tme.cbSize = sizeof(tme);
        tme.dwFlags = TME_LEAVE;
        tme.hwndTrack = hwnd_;
        ::TrackMouseEvent(&tme);
        tracking_mouse_ = true;
    }
}

// ---- thread-safe drainage ----------------------------------------------------

void ExplainPopoverWindow::PostShow(ExplainShowPayload payload) {
    if (!hwnd_) return;
    {
        std::lock_guard<std::mutex> lk(queue_mu_);
        show_q_.push_back(std::move(payload));
    }
    // 261231_P1 (FIX-010 F1): mark BEFORE the wake-up post so a worker's
    // capture preamble that observes the post also observes "queued".
    MarkShowQueued(hwnd_);
    ::PostMessageW(hwnd_, kMsgExplainShow, 0, 0);
}

void ExplainPopoverWindow::PostDelta(uint64_t gen, std::wstring cumulative) {
    if (!hwnd_) return;
    // 261226_0001 remediation (security seat 1 HIGH, item 8): LATEST-ONLY. A
    // newer cumulative delta overwrites the pending slot; a wake-up is posted
    // only when none is already queued, so the queue depth is bounded by 1 and
    // the message queue can never grow with the stream length.
    bool post_wakeup = false;
    {
        std::lock_guard<std::mutex> lk(queue_mu_);
        ExplainScrubWString(pending_delta_.text);
        pending_delta_.gen = gen;
        pending_delta_.text = std::move(cumulative);
        if (!delta_posted_) {
            delta_posted_ = true;
            post_wakeup = true;
        }
    }
    if (post_wakeup) {
        ::PostMessageW(hwnd_, kMsgExplainDelta, 0, 0);
    }
}

void ExplainPopoverWindow::PostDone(uint64_t gen, std::wstring content) {
    if (!hwnd_) return;
    {
        std::lock_guard<std::mutex> lk(queue_mu_);
        done_q_.push_back(DoneEvent{gen, std::move(content)});
    }
    ::PostMessageW(hwnd_, kMsgExplainDone, 0, 0);
}

void ExplainPopoverWindow::PostError(uint64_t gen, std::wstring detail) {
    if (!hwnd_) return;
    {
        std::lock_guard<std::mutex> lk(queue_mu_);
        error_q_.push_back(ErrorEvent{gen, std::move(detail)});
    }
    ::PostMessageW(hwnd_, kMsgExplainError, 0, 0);
}

void ExplainPopoverWindow::PostDismiss() {
    if (!hwnd_) return;
    {
        std::lock_guard<std::mutex> lk(queue_mu_);
        dismiss_q_.push_back(1);
    }
    ::PostMessageW(hwnd_, kMsgExplainDismiss, 0, 0);
}

void ExplainPopoverWindow::DrainShow() {
    std::deque<ExplainShowPayload> local;
    {
        std::lock_guard<std::mutex> lk(queue_mu_);
        local.swap(show_q_);
    }
    // 261231_P1 (FIX-010 F1): the GUI thread has taken every queued show, so
    // nothing is left that could present later; a superseded (stale-gen)
    // payload is also gone. A re-show from here on is a NEW post and marks
    // itself again.
    ClearQueuedShows(hwnd_);
    for (auto& payload : local) {
        if (payload.gen < latest_gen_) {
            continue; // a newer show superseded this one (monotonic gen guard)
        }
        latest_gen_ = payload.gen;
        active_gen_ = payload.gen;
        ApplyShow(payload);
    }
}

void ExplainPopoverWindow::DrainDelta() {
    DeltaEvent ev{0, std::wstring()};
    {
        std::lock_guard<std::mutex> lk(queue_mu_);
        ev.gen = pending_delta_.gen;
        ev.text.swap(pending_delta_.text);
        delta_posted_ = false;
    }
    if (ev.gen == 0) return;
    if (ev.gen != active_gen_) { // stale delta drop (monotonic gen guard)
        ExplainScrubWString(ev.text);
        return;
    }
    ApplyDelta(ev.text);
}

void ExplainPopoverWindow::DrainDone() {
    std::deque<DoneEvent> local;
    {
        std::lock_guard<std::mutex> lk(queue_mu_);
        local.swap(done_q_);
    }
    for (auto& ev : local) {
        if (ev.gen != active_gen_) continue;
        ApplyDone(ev.content);
    }
}

void ExplainPopoverWindow::DrainError() {
    std::deque<ErrorEvent> local;
    {
        std::lock_guard<std::mutex> lk(queue_mu_);
        local.swap(error_q_);
    }
    for (auto& ev : local) {
        if (ev.gen != active_gen_) continue;
        ApplyError(ev.detail);
    }
}

void ExplainPopoverWindow::DrainDismiss() {
    std::deque<int> local;
    {
        std::lock_guard<std::mutex> lk(queue_mu_);
        local.swap(dismiss_q_);
    }
    if (!local.empty()) {
        DoDismiss();
    }
}

// ---- state application -------------------------------------------------------

void ExplainPopoverWindow::ApplyShow(const ExplainShowPayload& payload) {
    EnsureChildControls();
    // 261229 (CEO item 2): a FRESH open (hidden -> shown) always starts from
    // the default Plain mode. A re-show while the card is already visible
    // keeps the user's pick, so a mode/detail switch never snaps back when its
    // own Streaming show drains.
    if (!hwnd_ || ::IsWindowVisible(hwnd_) == FALSE) {
        mode_ = ExplainPromptMode::Plain;
        detail_ = ExplainPromptDetail::Standard;
    }
    state_ = payload.state;
    screen_capture_ = payload.screen_capture; // 261230
    image_translate_allowed_ = payload.image_translate_allowed; // 261231 (CEO F5)
    // 261231 FIX 4: a re-show while the card is already visible keeps the
    // user's pill pick, but a stale ImageTranslate mode must not survive a
    // run that can no longer offer image translation (it would leave an
    // active pill and dispatch a TEXT run in image mode). Clamp to Plain.
    if (!image_translate_allowed_ && mode_ == ExplainPromptMode::ImageTranslate) {
        mode_ = ExplainPromptMode::Plain;
    }
    capture_w_ = payload.capture_w;           // 261230 review: consent dims
    capture_h_ = payload.capture_h;
    source_text_ = payload.source_text;
    engine_label_ = payload.engine_label;
    provider_label_ = payload.provider_label;
    ExplainScrubWString(consented_origin_);
    consented_origin_ = payload.consented_origin;
    truncated_ = payload.truncated;
    user_gguf_caveat_ = payload.user_gguf_caveat;
    hover_ = HitTarget::None;
    pressed_ = HitTarget::None;
    focus_ = HitTarget::None;
    if (copied_timer_active_ && hwnd_) {
        ::KillTimer(hwnd_, kTimerCopiedId);
        copied_timer_active_ = false;
    }
    copied_feedback_ = false;
    if (state_ == ExplainPopoverState::SetupRequired) {
        std::wstring body = I18n::Get(StringId::ExplainNotSupportedEngine);
        if (!payload.initial_body.empty()) {
            body += L"\n\n";
            body += payload.initial_body;
        }
        SetBodyRichText(body);
    } else if (state_ == ExplainPopoverState::PromptFallback) {
        std::wstring prompt = I18n::Get(StringId::ExplainCloudConsentPrompt);
        if (!provider_label_.empty()) {
            const std::wstring placeholder = L"{p}";
            const std::size_t at = prompt.find(placeholder);
            if (at != std::wstring::npos) {
                prompt.replace(at, placeholder.size(), provider_label_);
            }
        }
        std::wstring body = prompt;
        body += L"\n\n";
        body += I18n::Get(StringId::ExplainPrivacyCloudNotice);
        SetBodyRichText(body);
    } else if (state_ == ExplainPopoverState::SecretWarning) {
        std::wstring body = I18n::Get(StringId::ExplainSecretWarning);
        body += L"\n\n";
        body += I18n::Get(StringId::ExplainPrivacyCloudNotice);
        SetBodyRichText(body);
    } else if (state_ == ExplainPopoverState::ImageConsent) {
        // 261229_0003 B U7: the image consent offer names the destination host
        // and the explain model, followed by the privacy line. The image is
        // attached only on confirm (never on capture).
        std::wstring body;
        if (!provider_label_.empty()) body = provider_label_;
        if (!engine_label_.empty()) {
            if (!body.empty()) body += L" \u00B7 ";
            body += engine_label_;
        }
        // 261230 review (consent card honesty): the offered image's pixel
        // size joins the provider line ("host:443 · kestrel-1 · 1280 × 720")
        // so an element-expanded capture visibly differs from a drag sliver.
        // Locale-neutral: %d digits + U+00D7, no new StringId.
        if (capture_w_ > 0 && capture_h_ > 0) {
            if (!body.empty()) body += L" \u00B7 ";
            body += FormatExplainCaptureDims(capture_w_, capture_h_);
        }
        if (!body.empty()) body += L"\n\n";
        // 261230: screen-region pixels use the dedicated wording so the card
        // never claims the image came from the clipboard.
        body += screen_capture_
                    ? ExplainScreenOfferBody(
                          I18n::Get(StringId::ExplainScreenImageOffer))
                    : I18n::Get(StringId::ExplainImageOfferPrivacy);
        SetBodyRichText(body);
    } else if (state_ == ExplainPopoverState::VisionRequired) {
        // 261229_0003 B U7: the vision-requirement notice; the footer action
        // opens the OpenAI settings (on_configure_openai).
        SetBodyRichText(I18n::Get(StringId::ExplainNeedsVisionModel));
    } else if (state_ == ExplainPopoverState::VisionTrust) {
        // 261230 (vision trust): the unknown-vision trust confirm names the
        // destination host + explain model, then asks the trust question. The
        // wording never claims the model lacks vision.
        std::wstring body;
        if (!provider_label_.empty()) body = provider_label_;
        if (!engine_label_.empty()) {
            if (!body.empty()) body += L" \u00B7 ";
            body += engine_label_;
        }
        if (!body.empty()) body += L"\n\n";
        body += I18n::Get(StringId::ExplainVisionUnknownBody);
        SetBodyRichText(body);
    } else if (state_ == ExplainPopoverState::Error) {
        SetBodyRichText(payload.initial_body);
    } else {
        SetBodyRichText(payload.initial_body);
    }
    // 261227 2E: reset the spinner phase + caret blink origin; reduced motion
    // snaps any in-flight hover fade so the fresh card needs no tick at all.
    anim_start_seconds_ = ui::motion::MotionNowSeconds();
    caret_on_ = true;
    if (ui::motion::ReducedMotionEnabled()) {
        for (float& h : hover_t_) h = 0.0f;
    }
    LayoutChildren();
    UpdateAnimArming();
    RefreshCaretVisibility();
    // 261226_0001 remediation (code seat 1 P0, item 1): PRESENT. The window was
    // created hidden at (0,0) and nothing ever showed it; every card rendered
    // into an invisible HWND. DrainShow/ApplyShow now places it at a computed
    // screen position and shows it non-activating (blueprint 2.5).
    PresentWindow();
}

// 261226_0001 remediation (item 1): place at the cursor (falling back to the
// monitor work-area origin) and present with SWP_NOACTIVATE | SWP_SHOWWINDOW.
void ExplainPopoverWindow::PresentWindow() {
    if (!hwnd_ || headless_for_test_) return;
    // 261226_0001 final security remediation (item 6 P3): only a HIDDEN -> SHOWN
    // transition repositions the window. A mode/detail/error re-show while the
    // card is already visible must not jump it to cursor+12 (the user may have
    // moved it or be reading it).
    if (::IsWindowVisible(hwnd_) != FALSE) {
        return;
    }
    const float halo = 2.0f * shadow_pad_dip_;
    POINT anchor = {};
    if (!::GetCursorPos(&anchor)) {
        anchor.x = 0;
        anchor.y = 0;
    }
    ExplainPopoverPlacement place = {};
    // 261227 P2-07: clamping can land on a different monitor. Re-check the
    // landed DPI and replan once before the final window placement.
    for (int pass = 0; pass < 2; ++pass) {
        const int w_px = ui::ScaleDipsToPixels(
            static_cast<int>(std::lround(card_layout_.width_dip + halo)), dpi_);
        const int h_px = ui::ScaleDipsToPixels(
            static_cast<int>(std::lround(card_layout_.height_dip + halo)), dpi_);
        HMONITOR mon = ::MonitorFromPoint(anchor, MONITOR_DEFAULTTONEAREST);
        RECT work = {0, 0, 1920, 1080};
        MONITORINFO mi = {};
        mi.cbSize = sizeof(MONITORINFO);
        if (mon && ::GetMonitorInfoW(mon, &mi)) {
            work = mi.rcWork;
        }
        place = PlanExplainPopoverPlacement(anchor.x, anchor.y, w_px, h_px, work);
        // 261227 FR-3 F-01: probe the landed monitor at the PLACED origin
        // without overwriting the cursor anchor. Re-seating `anchor` here
        // made the final plan offset from the placed rect a second time
        // (cursor + 24 DIP instead of the specified cursor + 12).
        const POINT landed = POINT{place.x_px, place.y_px};
        const UINT landed_dpi = ui::MonitorDpiAtPoint(landed);
        if (landed_dpi == dpi_) break;
        dpi_ = landed_dpi;
        PlaceBodyChild();
        PositionCaret();
    }
    const int final_w = ui::ScaleDipsToPixels(
        static_cast<int>(std::lround(card_layout_.width_dip + halo)), dpi_);
    const int final_h = ui::ScaleDipsToPixels(
        static_cast<int>(std::lround(card_layout_.height_dip + halo)), dpi_);
    HMONITOR final_mon = ::MonitorFromPoint(anchor, MONITOR_DEFAULTTONEAREST);
    RECT final_work = {0, 0, 1920, 1080};
    MONITORINFO final_mi = {};
    final_mi.cbSize = sizeof(MONITORINFO);
    if (final_mon && ::GetMonitorInfoW(final_mon, &final_mi)) {
        final_work = final_mi.rcWork;
    }
    place = PlanExplainPopoverPlacement(anchor.x, anchor.y, final_w, final_h, final_work);
    // 261227 2E (W1R3 F-03): render BEFORE the window is shown. The old order
    // showed the HWND first (SWP_SHOWWINDOW) and let the first WM_PAINT paint
    // it, exposing a frame of stale/blank pixels. Now the card is rendered
    // into the window's client DC at its final rect with SWP_NOREDRAW, then
    // the window is shown in place (the same show order the P1-06 fix uses
    // for the layered overlays).
    ::SetWindowPos(hwnd_, HWND_TOPMOST, place.x_px, place.y_px, final_w, final_h,
                   SWP_NOACTIVATE | SWP_NOREDRAW);
    if (HDC dc = ::GetDC(hwnd_)) {
        RenderToHdc(dc, final_w, final_h, false);
        ::ReleaseDC(hwnd_, dc);
    }
    ::SetWindowPos(hwnd_, nullptr, 0, 0, 0, 0,
                   SWP_NOACTIVATE | SWP_SHOWWINDOW | SWP_NOMOVE | SWP_NOSIZE);
    ::GetWindowRect(hwnd_, &presented_rect_);
    DIAG_LOG("UI", "explain_popover_presented x=%d y=%d w=%d h=%d",
             place.x_px, place.y_px, final_w, final_h);
}

void ExplainPopoverWindow::ApplyDelta(const std::wstring& cumulative) {
    if (state_ != ExplainPopoverState::Streaming) return;
    SetBodyRichText(cumulative);
    // 261229 (CEO item 4): every cumulative frame re-measures the laid-out
    // text and grows the card with it, so the streaming tail is never cut off.
    LayoutChildren();
    PositionCaret();
    ::InvalidateRect(hwnd_, nullptr, FALSE);
}

void ExplainPopoverWindow::ApplyDone(const std::wstring& content) {
    state_ = ExplainPopoverState::Complete;
    SetBodyRichText(content);
    LayoutChildren();
    RefreshCaretVisibility();
    UpdateAnimArming();
    ::InvalidateRect(hwnd_, nullptr, FALSE);
}

void ExplainPopoverWindow::ApplyError(const std::wstring& detail) {
    state_ = ExplainPopoverState::Error;
    std::wstring body = I18n::Get(StringId::ExplainFailed);
    if (!detail.empty()) {
        body += L"\n";
        body += detail;
    }
    SetBodyRichText(body);
    LayoutChildren();
    RefreshCaretVisibility();
    UpdateAnimArming();
    ::InvalidateRect(hwnd_, nullptr, FALSE);
}

void ExplainPopoverWindow::DoDismiss() {
    if (!hwnd_) return;
    if (::GetCapture() == hwnd_) ::ReleaseCapture();
    DisarmAnim();
    if (copied_timer_active_) {
        ::KillTimer(hwnd_, kTimerCopiedId);
        copied_timer_active_ = false;
    }
    pinned_ = false;
    state_ = ExplainPopoverState::Complete;
    hover_ = HitTarget::None;
    pressed_ = HitTarget::None;
    focus_ = HitTarget::None;
    copied_feedback_ = false;
    for (float& h : hover_t_) h = 0.0f;
    if (caret_) ::ShowWindow(caret_, SW_HIDE);
    // 261226_0001 remediation (item 16): capacity-scrub the quoted source + the
    // body before release (user content, in memory only).
    ExplainScrubWString(source_text_);
    ExplainScrubWString(body_text_);
    ExplainScrubWString(consented_origin_);
    SetBodyRichText(L"");
    active_gen_ = 0;
    ::ShowWindow(hwnd_, SW_HIDE);
    if (callbacks_.on_dismissed) {
        callbacks_.on_dismissed();
    }
}

void ExplainPopoverWindow::CloseSelf() {
    if (pinned_) return; // a pinned popover ignores closes
    DoDismiss();
}

// ---------------------------------------------------------------------------
// 261231_P1 (FIX-010, privacy): capture-preamble dismissal.
//
// ApplyExplainJob hides the translation tooltip and the drag bar before its
// BitBlt, but the Explain popover was never in that list. The popover is
// WS_EX_TOPMOST, and a pinned card refuses every user route out (CloseSelf,
// Esc and the outside-click arm all bail on pinned_), so a sticky card
// overlapping the drag rect used to leak the previous explanation (user
// content) into the vision payload.
//
// These two entry points are the free-function form of the spec's
// ExplainPopover::DismissForCapture()/WaitForHidden() pair (the pair's natural
// home, explain_popover_window.hpp, is owned by another unit): main.cpp
// declares them at global ::emebalachat scope. The dismiss rides the EXISTING
// PostDismiss() -> DrainDismiss() -> DoDismiss() route - the one path that
// RELEASES a pin (DoDismiss clears pinned_ unconditionally, while CloseSelf
// keeps its pin gate for the user's close/Esc route). It also counts a
// QUEUED-but-undrained show as visible (HasQueuedShow) so a show posted from
// another thread cannot present after the dismiss was skipped. The wait mirrors
// TooltipWindow::WaitForCardHidden: bounded, 10 ms poll, visibility-based.
// ---------------------------------------------------------------------------
void ExplainPopoverDismissForCapture(ExplainPopoverWindow& popover) {
    const HWND hwnd = popover.GetHwnd();
    if (hwnd == nullptr) return;
    // 261231_P1 (FIX-010 F1): a queued-but-undrained show is invisible THIS
    // instant but WILL present, so it counts as visible here and gets the same
    // dismiss. Skipping the post on an idle hidden card still keeps the
    // on_dismissed callback out of an idle popover.
    if (!popover.IsVisible() && !HasQueuedShow(hwnd)) return;
    popover.PostDismiss();
}

bool ExplainPopoverWaitForHidden(const ExplainPopoverWindow& popover,
                                 unsigned timeout_ms) {
    const HWND hwnd = popover.GetHwnd();
    if (hwnd == nullptr) return true;
    constexpr unsigned kPollStepMs = 10;
    for (unsigned waited = 0;; waited += kPollStepMs) {
        if (!::IsWindowVisible(hwnd)) return true;
        if (waited >= timeout_ms) return false;
        ::Sleep(kPollStepMs);
    }
}

// ---- window proc -------------------------------------------------------------

bool ExplainPopoverWindow::OwnsPoint(POINT pt) {
    ExplainPopoverWindow* self = g_active_popover;
    if (!self || !self->hwnd_) return false;
    HWND under = ::WindowFromPoint(pt);
    if (!under) return false;
    HWND root = ::GetAncestor(under, GA_ROOT);
    if (!root) root = under;
    return root == self->hwnd_;
}

LRESULT CALLBACK ExplainPopoverWindow::CaretWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    (void)wParam;
    (void)lParam;
    if (msg == WM_PAINT) {
        PAINTSTRUCT ps = {};
        HDC hdc = ::BeginPaint(hwnd, &ps);
        if (hdc) {
            RECT rc = {};
            ::GetClientRect(hwnd, &rc);
            const COLORREF c = UseHighContrast()
                                   ? ::GetSysColor(COLOR_WINDOWTEXT)
                                   : ThemeColor(ui::GetActiveTheme().accent_primary);
            HBRUSH br = ::CreateSolidBrush(c);
            if (br) {
                ::FillRect(hdc, &rc, br);
                ::DeleteObject(br);
            }
        }
        ::EndPaint(hwnd, &ps);
        return 0;
    }
    if (msg == WM_ERASEBKGND) return 1;
    return ::DefWindowProcW(hwnd, msg, wParam, lParam);
}

LRESULT CALLBACK ExplainPopoverWindow::BodySubclassProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    const HWND parent = ::GetParent(hwnd);
    auto* self = parent
                     ? reinterpret_cast<ExplainPopoverWindow*>(::GetWindowLongPtrW(parent, GWLP_USERDATA))
                     : nullptr;
    if (self) {
        if (msg == WM_KEYDOWN) {
            if (wParam == VK_TAB) {
                self->CycleFocus((::GetKeyState(VK_SHIFT) & 0x8000) != 0);
                return 0;
            }
            if (wParam == VK_ESCAPE) {
                ::PostMessageW(self->hwnd_, WM_KEYDOWN, VK_ESCAPE, 0);
                return 0;
            }
        } else if (msg == WM_SETFOCUS) {
            self->focus_ = HitTarget::Body;
            ::InvalidateRect(self->hwnd_, nullptr, FALSE);
        } else if (msg == WM_KILLFOCUS) {
            if (self->focus_ == HitTarget::Body) {
                self->focus_ = HitTarget::None;
                ::InvalidateRect(self->hwnd_, nullptr, FALSE);
            }
        }
        if (self->body_old_proc_) {
            return ::CallWindowProcW(self->body_old_proc_, hwnd, msg, wParam, lParam);
        }
    }
    return ::DefWindowProcW(hwnd, msg, wParam, lParam);
}

LRESULT CALLBACK ExplainPopoverWindow::WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    auto* pThis = reinterpret_cast<ExplainPopoverWindow*>(::GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
        pThis = static_cast<ExplainPopoverWindow*>(cs->lpCreateParams);
        ::SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(pThis));
        return ::DefWindowProcW(hwnd, msg, wParam, lParam);
    }
    if (!pThis) {
        if (msg == WM_NCDESTROY) ui::a11y::Remove(hwnd);
        return ::DefWindowProcW(hwnd, msg, wParam, lParam);
    }

    switch (msg) {
        case WM_GETOBJECT:
            return ui::a11y::OnGetObject(hwnd, wParam, lParam);

        case kMsgExplainShow:
            pThis->DrainShow();
            return 0;
        case kMsgExplainDelta:
            pThis->DrainDelta();
            return 0;
        case kMsgExplainDone:
            pThis->DrainDone();
            return 0;
        case kMsgExplainError:
            pThis->DrainError();
            return 0;
        case kMsgExplainDismiss:
            pThis->DrainDismiss();
            return 0;

        case WM_CREATE:
            return 0;

        case WM_NCCALCSIZE:
            // The card renderer owns the full window: client == window rect.
            if (wParam) return 0;
            break;

        case WM_NCHITTEST: {
            // On Windows 10 the 6 DIP shadow halo maps to resize borders
            // (WS_THICKFRAME resizing survives the full-client NCCALCSIZE).
            // 261227 FR-W2-C F-2: on Windows 11 the halo is 0 AND the window has
            // no WS_THICKFRAME (content-sized card), so every client point is
            // HTCLIENT; the header drag below still moves the window.
            POINT pt = {static_cast<short>(LOWORD(lParam)), static_cast<short>(HIWORD(lParam))};
            ::ScreenToClient(hwnd, &pt);
            RECT rc = {};
            ::GetClientRect(hwnd, &rc);
            const int pad_px =
                ui::ScaleDipsToPixels(static_cast<int>(pThis->shadow_pad_dip_), pThis->dpi_);
            if (pad_px <= 0) return HTCLIENT;
            const bool left = pt.x < pad_px;
            const bool right = pt.x >= rc.right - pad_px;
            const bool top = pt.y < pad_px;
            const bool bottom = pt.y >= rc.bottom - pad_px;
            if (top && left) return HTTOPLEFT;
            if (top && right) return HTTOPRIGHT;
            if (bottom && left) return HTBOTTOMLEFT;
            if (bottom && right) return HTBOTTOMRIGHT;
            if (left) return HTLEFT;
            if (right) return HTRIGHT;
            if (top) return HTTOP;
            if (bottom) return HTBOTTOM;
            return HTCLIENT;
        }

        case WM_GETMINMAXINFO: {
            auto* mmi = reinterpret_cast<MINMAXINFO*>(lParam);
            const int halo =
                ui::ScaleDipsToPixels(static_cast<int>(pThis->shadow_pad_dip_), pThis->dpi_) * 2;
            const int min_w = ui::ScaleDipsToPixels(static_cast<int>(kExplainPopoverMinWidthDip), pThis->dpi_) + halo;
            const int min_h = ui::ScaleDipsToPixels(static_cast<int>(kExplainPopoverMinHeightDip), pThis->dpi_) + halo;
            mmi->ptMinTrackSize.x = min_w;
            mmi->ptMinTrackSize.y = min_h;
            int work_w = 0;
            int work_h = 0;
            pThis->GetWorkAreaDips(work_w, work_h);
            const int max_w = ui::ScaleDipsToPixels(static_cast<int>((std::min)(
                kExplainPopoverMaxWidthDip, static_cast<float>(work_w) * kExplainPopoverWorkAreaHeightRatio)), pThis->dpi_) + halo;
            const int max_h = ui::ScaleDipsToPixels(static_cast<int>(
                static_cast<float>(work_h) * kExplainPopoverWorkAreaHeightRatio), pThis->dpi_) + halo;
            mmi->ptMaxTrackSize.x = max_w > min_w ? max_w : min_w;
            mmi->ptMaxTrackSize.y = max_h > min_h ? max_h : min_h;
            return 0;
        }

        case WM_SIZE:
            pThis->LayoutChildren();
            return 0;

        case WM_DPICHANGED: {
            const RECT* suggested = reinterpret_cast<const RECT*>(lParam);
            pThis->dpi_ = ui::WindowDpi(hwnd);
            // 261227 FR-3 F-04 (P3-03): lParam is nullable on a synthetic /
            // malformed message - skip the suggested-rect move instead of
            // dereferencing it.
            if (suggested) {
                ::SetWindowPos(hwnd, nullptr, suggested->left, suggested->top,
                               suggested->right - suggested->left,
                               suggested->bottom - suggested->top,
                               SWP_NOZORDER | SWP_NOACTIVATE);
            }
            pThis->FreeRenderBuffer();
            // 261227 2E: the shared locale/DPI relayout rebuilds body_font_
            // at the new dpi_ (audit §2.2 P1-10), re-resolves ui_rtl_,
            // re-measures the label widths and re-plans the card; RefreshTheme
            // then re-applies chrome / colors / body formatting.
            // 261227 FR-W2-C F-4: RefreshTheme is the only relayout entry here
            // (it runs RelayoutForLocaleAndDpi itself); the explicit duplicate
            // is gone.
            pThis->RefreshTheme();
            return 0;
        }

        case WM_ERASEBKGND:
            return 1;

        case WM_PAINT: {
            PAINTSTRUCT ps = {};
            HDC hdc = ::BeginPaint(hwnd, &ps);
            if (hdc) {
                RECT client = {};
                ::GetClientRect(hwnd, &client);
                pThis->RenderToHdc(hdc, client.right, client.bottom, false);
            }
            ::EndPaint(hwnd, &ps);
            return 0;
        }

        case WM_PRINTCLIENT: {
            HDC hdc = reinterpret_cast<HDC>(wParam);
            if (hdc) {
                RECT client = {};
                ::GetClientRect(hwnd, &client);
                pThis->RenderToHdc(hdc, client.right, client.bottom, true);
            }
            return 0;
        }

        case WM_CTLCOLOREDIT:
        case WM_CTLCOLORSTATIC: {
            HDC hdc = reinterpret_cast<HDC>(wParam);
            HWND control = reinterpret_cast<HWND>(lParam);
            if (control == pThis->body_edit_) {
                const auto& theme = ui::GetActiveTheme();
                const bool hc = UseHighContrast();
                const COLORREF bg = hc ? ::GetSysColor(COLOR_WINDOW)
                                       : ThemeColor(theme.surface_canvas);
                const COLORREF fg = hc ? ::GetSysColor(COLOR_WINDOWTEXT)
                                       : ThemeColor(theme.text_primary);
                ::SetBkColor(hdc, bg);
                ::SetTextColor(hdc, fg);
                if (!pThis->body_brush_ || pThis->body_bg_ != bg) {
                    if (pThis->body_brush_) ::DeleteObject(pThis->body_brush_);
                    pThis->body_brush_ = ::CreateSolidBrush(bg);
                    pThis->body_bg_ = bg;
                }
                return reinterpret_cast<LRESULT>(pThis->body_brush_);
            }
            break;
        }

        case WM_MOUSEMOVE: {
            POINT pt = {static_cast<short>(LOWORD(lParam)), static_cast<short>(HIWORD(lParam))};
            pThis->UpdateHoverFromPoint(pt);
            return 0;
        }

        case WM_MOUSELEAVE:
            pThis->tracking_mouse_ = false;
            if (pThis->hover_ != HitTarget::None) {
                pThis->hover_ = HitTarget::None;
                pThis->KickHoverAnim();
                ::InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;

        case WM_LBUTTONDOWN: {
            const float scale = static_cast<float>(pThis->dpi_) / 96.0f;
            const float x_dip = static_cast<float>(static_cast<short>(LOWORD(lParam))) / scale -
                                pThis->shadow_pad_dip_;
            const float y_dip = static_cast<float>(static_cast<short>(HIWORD(lParam))) / scale -
                                pThis->shadow_pad_dip_;
            const HitTarget t = pThis->HitTestDip(x_dip, y_dip);
            if (t == HitTarget::None) {
                // Header drag moves the window (40 DIP drag region, spec §1).
                if (y_dip >= 0.0f && y_dip < kExplainPopoverHeaderHeightDip) {
                    ::ReleaseCapture();
                    ::SendMessageW(hwnd, WM_NCLBUTTONDOWN, HTCAPTION, 0);
                }
                return 0;
            }
            if (t == HitTarget::Body) return 0;
            pThis->pressed_ = t;
            pThis->hover_ = t;
            ::SetCapture(hwnd);
            ::SetFocus(hwnd);
            ::InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        }

        case WM_LBUTTONUP: {
            if (pThis->pressed_ != HitTarget::None) {
                const HitTarget pressed = pThis->pressed_;
                pThis->pressed_ = HitTarget::None;
                if (::GetCapture() == hwnd) ::ReleaseCapture();
                const float scale = static_cast<float>(pThis->dpi_) / 96.0f;
                const float x_dip = static_cast<float>(static_cast<short>(LOWORD(lParam))) / scale -
                                    pThis->shadow_pad_dip_;
                const float y_dip = static_cast<float>(static_cast<short>(HIWORD(lParam))) / scale -
                                    pThis->shadow_pad_dip_;
                if (pThis->HitTestDip(x_dip, y_dip) == pressed) {
                    pThis->ActivateTarget(pressed);
                }
                ::InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;
        }

        case WM_CAPTURECHANGED:
            if (pThis->pressed_ != HitTarget::None) {
                pThis->pressed_ = HitTarget::None;
                ::InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;

        case WM_SETCURSOR:
            if (LOWORD(lParam) == HTCLIENT) {
                POINT pt = {};
                ::GetCursorPos(&pt);
                ::ScreenToClient(hwnd, &pt);
                const float scale = static_cast<float>(pThis->dpi_) / 96.0f;
                const HitTarget t = pThis->HitTestDip(
                    static_cast<float>(pt.x) / scale - pThis->shadow_pad_dip_,
                    static_cast<float>(pt.y) / scale - pThis->shadow_pad_dip_);
                if (t != HitTarget::None && t != HitTarget::Body) {
                    ::SetCursor(::LoadCursorW(nullptr, MAKEINTRESOURCEW(32649))); // IDC_HAND
                    return TRUE;
                }
            }
            break;

        case WM_KEYDOWN:
            if (wParam == VK_ESCAPE) {
                pThis->CloseSelf();
                return 0;
            }
            if (wParam == VK_TAB) {
                pThis->CycleFocus((::GetKeyState(VK_SHIFT) & 0x8000) != 0);
                return 0;
            }
            if (wParam == VK_RETURN || wParam == VK_SPACE) {
                if (pThis->focus_ != HitTarget::None && pThis->focus_ != HitTarget::Body) {
                    pThis->ActivateTarget(pThis->focus_);
                    return 0;
                }
            }
            break;

        case WM_TIMER:
            // 261227 2E: the shared AnimationScheduler owns its WM_TIMER; the
            // copied-feedback revert is the only remaining one-shot timer.
            if (pThis->anim_.HandleMessage(hwnd, msg, wParam, lParam)) {
                return 0;
            }
            if (wParam == kTimerCopiedId) {
                ::KillTimer(hwnd, kTimerCopiedId);
                pThis->copied_timer_active_ = false;
                if (pThis->copied_feedback_) {
                    pThis->copied_feedback_ = false;
                    pThis->LayoutChildren();
                    pThis->UpdateAnimArming();
                    ::InvalidateRect(hwnd, nullptr, FALSE);
                }
                return 0;
            }
            break;

        case WM_SETTINGCHANGE:
            // 261227 2E: reduced motion (SPI_SETCLIENTAREAANIMATION) is the
            // only setting owned here; the shared cache is invalidated so the
            // next MotionEnabled() re-reads the OS preference and the timer
            // arming follows immediately (no theme refresh here: the central
            // router owns that single entry point).
            if (wParam == SPI_SETCLIENTAREAANIMATION) {
                ui::motion::InvalidateReducedMotionCache();
                pThis->KickHoverAnim();    // snap under reduced motion / arm in motion
                pThis->UpdateAnimArming(); // start or stop the scheduler for the new mode
                ::InvalidateRect(hwnd, nullptr, FALSE);
            }
            break;

        case WM_CLOSE:
            pThis->CloseSelf();
            return 0;

        case WM_NCDESTROY:
            ui::a11y::Remove(hwnd);
            return ::DefWindowProcW(hwnd, msg, wParam, lParam);

        default:
            break;
    }
    return ::DefWindowProcW(hwnd, msg, wParam, lParam);
}

} // namespace emebalachat
