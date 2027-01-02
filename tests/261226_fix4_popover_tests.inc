// 261226_0001 F3b (v0.10.14 fix unit): designer Explain-popover redesign.
//
// Covers the F3b half the spec-blind + feature suites do not:
//   * PlanExplainPopoverHeader / PlanExplainPopoverModePills geometry;
//   * the 340x240 narrow-state footer-fit proof: every footer label's real
//     DirectWrite width (measured with the same MeasureExplainLabelWidthDip
//     idiom the popover layout uses) fits inside its button rect, with the
//     24 DIP slack of the designer's minimum-size table;
//   * every state's footer plan stays inside the 14 DIP side padding and never
//     overlaps at 340 DIP;
//   * the headless frame capture: Complete / Streaming / narrow cards rendered
//     through the real D2D + RichEdit path to test_out\*.png.
//
// Hermetic except for one hidden WS_POPUP window (SetHeadlessForTest suppresses
// PresentWindow, so nothing is shown on screen).

#include <wincodec.h>

namespace fix4_popover_tests {

bool RectEq(const emebalachat::ExplainRectDip& r, float l, float t, float rr, float b) {
    return std::fabs(r.left_dip - l) <= 0.01f && std::fabs(r.top_dip - t) <= 0.01f &&
           std::fabs(r.right_dip - rr) <= 0.01f && std::fabs(r.bottom_dip - b) <= 0.01f;
}

std::wstring StripCopyGlyph(std::wstring s) {
    while (!s.empty()) {
        if (s.size() >= 2 && s[0] >= 0xD800 && s[0] <= 0xDBFF &&
            s[1] >= 0xDC00 && s[1] <= 0xDFFF) {
            s.erase(0, 2);
        } else if (s[0] == L'\x2713' || s[0] == L'\x2714' || s[0] == L'\xFE0F' ||
                   s[0] == L' ') {
            s.erase(0, 1);
        } else {
            break;
        }
    }
    return s;
}

bool SavePng(const wchar_t* path, const void* bgra, int w, int h) {
    HRESULT hr_ini = ::CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    IWICImagingFactory* factory = nullptr;
    IWICStream* stream = nullptr;
    IWICBitmapEncoder* encoder = nullptr;
    IWICBitmapFrameEncode* frame = nullptr;
    bool ok = false;
    if (SUCCEEDED(::CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                                     IID_PPV_ARGS(&factory))) &&
        factory) {
        if (SUCCEEDED(factory->CreateStream(&stream)) && stream &&
            SUCCEEDED(stream->InitializeFromFilename(path, GENERIC_WRITE)) &&
            SUCCEEDED(factory->CreateEncoder(GUID_ContainerFormatPng, nullptr, &encoder)) &&
            encoder && SUCCEEDED(encoder->Initialize(stream, WICBitmapEncoderNoCache)) &&
            SUCCEEDED(encoder->CreateNewFrame(&frame, nullptr)) && frame &&
            SUCCEEDED(frame->Initialize(nullptr))) {
            if (SUCCEEDED(frame->SetSize(static_cast<UINT>(w), static_cast<UINT>(h)))) {
                WICPixelFormatGUID fmt = GUID_WICPixelFormat32bppBGRA;
                if (SUCCEEDED(frame->SetPixelFormat(&fmt)) &&
                    IsEqualGUID(fmt, GUID_WICPixelFormat32bppBGRA)) {
                    // The capture DIB is plain BGRA and GDI-painted pixels carry
                    // alpha 0; forcing opaque keeps the evidence PNG equal to the
                    // window instead of transparent-over-white (F4).
                    if (bgra && w > 0 && h > 0) {
                        BYTE* px = const_cast<BYTE*>(static_cast<const BYTE*>(bgra));
                        const size_t count = static_cast<size_t>(w) * static_cast<size_t>(h);
                        for (size_t i = 0; i < count; ++i) px[i * 4 + 3] = 0xFF;
                    }
                    ok = SUCCEEDED(frame->WritePixels(static_cast<UINT>(h),
                                                      static_cast<UINT>(w * 4),
                                                      static_cast<UINT>(w * h * 4),
                                                      const_cast<BYTE*>(
                                                          static_cast<const BYTE*>(bgra)))) &&
                         SUCCEEDED(frame->Commit()) && SUCCEEDED(encoder->Commit());
                }
            }
        }
    }
    if (frame) frame->Release();
    if (encoder) encoder->Release();
    if (stream) stream->Release();
    if (factory) factory->Release();
    if (SUCCEEDED(hr_ini)) ::CoUninitialize();
    return ok;
}

struct LabelSet {
    emebalachat::ExplainFooterLabelWidthsDip widths{};
    std::wstring copy, copied, simpler, detailed, view, cancel, configure, use_once, status;
};

LabelSet MeasureKoreanLabels(IDWriteFactory* fw) {
    LabelSet set;
    set.copy = StripCopyGlyph(emebalachat::I18n::Get(emebalachat::StringId::TooltipButtonCopy));
    set.copied = StripCopyGlyph(emebalachat::I18n::Get(emebalachat::StringId::TooltipCopied));
    set.simpler = emebalachat::I18n::Get(emebalachat::StringId::ExplainSimpler);
    set.detailed = emebalachat::I18n::Get(emebalachat::StringId::ExplainDetailed);
    set.view = emebalachat::I18n::Get(emebalachat::StringId::ExplainViewTranslation);
    set.cancel = emebalachat::I18n::Get(emebalachat::StringId::ExplainCancel);
    set.configure = emebalachat::I18n::Get(emebalachat::StringId::ExplainConfigureOpenAi);
    set.status = emebalachat::I18n::Get(emebalachat::StringId::ExplainLoading);
    auto m = [&](const std::wstring& s, float pt, int weight) {
        return emebalachat::MeasureExplainLabelWidthDip(fw, s, pt, weight);
    };
    set.widths.copy = m(set.copy, 9.0f, 400);
    set.widths.simpler = m(set.simpler, 9.0f, 400);
    set.widths.detailed = m(set.detailed, 9.0f, 400);
    set.widths.view_translation = m(set.view, 9.0f, 600);
    set.widths.cancel = m(set.cancel, 9.0f, 400);
    set.widths.configure = m(set.configure, 9.0f, 400);
    set.widths.use_once = m(L"OpenAI(\xC73C)\xB85C \xC124\xBA85", 9.0f, 400);
    set.widths.status = m(set.status, 9.0f, 400);
    return set;
}

} // namespace fix4_popover_tests

void TestExplainPopoverRedesignPlan() {
    std::cout << "[RUN] Testing Explain popover redesigned header/pill/footer plans..." << std::endl;
    const int failures_before = g_failed_count;

    // Mode pills: container 214x30 at x14, segments 68x24 gap 2 inset 3.
    const auto modes = emebalachat::PlanExplainPopoverModePills(14.0f, 104.0f);
    TEST_CHECK(fix4_popover_tests::RectEq(modes.container_rect_dip, 14, 104, 228, 134),
               "F3b mode pills: container is (14,104)-(228,134)");
    TEST_CHECK(fix4_popover_tests::RectEq(modes.segment_rects_dip[0], 17, 107, 85, 131) &&
                   fix4_popover_tests::RectEq(modes.segment_rects_dip[1], 87, 107, 155, 131) &&
                   fix4_popover_tests::RectEq(modes.segment_rects_dip[2], 157, 107, 225, 131),
               "F3b mode pills: three 68x24 segments with 2 DIP gaps and 3 DIP inset");

    // 261231 (CEO F5): the gated "Image translate" pill. A non-image /
    // non-OpenAI run keeps the 3-segment 214 DIP control; an image run on the
    // OpenAI route plans a 4th segment and a 284 DIP container.
    TEST_CHECK(modes.segment_count == 3,
               "261231 F5: a non-image run keeps 3 mode segments (no Image translate pill)");
    const auto img_modes = emebalachat::PlanExplainPopoverModePills(14.0f, 104.0f, 0.0f, true);
    TEST_CHECK(img_modes.segment_count == 4 &&
                   fix4_popover_tests::RectEq(img_modes.container_rect_dip, 14, 104, 298, 134) &&
                   fix4_popover_tests::RectEq(img_modes.segment_rects_dip[0], 17, 107, 85, 131) &&
                   fix4_popover_tests::RectEq(img_modes.segment_rects_dip[3], 227, 107, 295, 131),
               "261231 F5: an image run plans the 4th Image translate segment (284 DIP container)");

    // Header at 460: measured Korean widths (title 29.33, chip 68.36, pin 24).
    const auto h460 = emebalachat::PlanExplainPopoverHeader(460.0f, 29.33f, 68.36f, true, 24.0f);
    TEST_CHECK(fix4_popover_tests::RectEq(h460.close_rect_dip, 420, 7, 446, 33),
               "F3b header: close is 26x26 at (w-40, 7)");
    TEST_CHECK(h460.pin_rect_dip.right_dip == 414.0f && h460.pin_rect_dip.top_dip == 7.0f &&
                   h460.pin_rect_dip.bottom_dip == 33.0f &&
                   std::fabs((h460.pin_rect_dip.right_dip - h460.pin_rect_dip.left_dip) - 61.0f) <= 0.01f,
               "F3b header: pin is 37 + label wide (61 for the Korean label), ending at w-46");
    TEST_CHECK(fix4_popover_tests::RectEq(h460.icon_rect_dip, 14, 12, 30, 28),
               "F3b header: explain icon 16x16 at (14,12)");
    TEST_CHECK(h460.title_rect_dip.left_dip == 36.0f && h460.title_rect_dip.top_dip == 0.0f &&
                   h460.title_rect_dip.bottom_dip == 40.0f,
               "F3b header: title sits at x36 in the 40 DIP header band");
    TEST_CHECK(h460.has_chip && std::fabs(h460.chip_rect_dip.left_dip - 73.33f) <= 0.02f &&
                   h460.chip_rect_dip.top_dip == 10.0f && h460.chip_rect_dip.bottom_dip == 30.0f &&
                   h460.chip_rect_dip.right_dip <= h460.pin_rect_dip.left_dip - 8.0f,
               "F3b header: chip h20 starts 8 DIP after the title, capped at pin.left - 8");
    // Unpinned Korean label (24) is 61 wide; the English 'Unpin' label grows
    // the pin with it (37 + label) and the chip yields.
    const auto h340 = emebalachat::PlanExplainPopoverHeader(340.0f, 29.33f, 68.36f, true, 24.0f);
    TEST_CHECK(fix4_popover_tests::RectEq(h340.close_rect_dip, 300, 7, 326, 33) &&
                   h340.pin_rect_dip.left_dip == 340.0f - 46.0f - 61.0f &&
                   h340.pin_rect_dip.right_dip == 294.0f,
               "F3b header: at 340 the pin is (w-46-pw,7)-(w-46,33) and close is (300,7)-(326,33)");
    TEST_CHECK(h340.has_chip && h340.chip_rect_dip.right_dip <= 294.0f - 8.0f,
               "F3b header: the chip stays clear of the pin at 340");
    const auto long_pin = emebalachat::PlanExplainPopoverHeader(340.0f, 29.33f, 68.36f, true, 51.29f);
    TEST_CHECK(std::fabs((long_pin.pin_rect_dip.right_dip - long_pin.pin_rect_dip.left_dip) -
                         (37.0f + 51.29f)) <= 0.01f &&
                   long_pin.pin_rect_dip.left_dip < h340.pin_rect_dip.left_dip,
               "F3b header: the pinned label (고정 해제) widens the pin pill");
    const auto no_room = emebalachat::PlanExplainPopoverHeader(180.0f, 80.0f, 68.36f, true, 24.0f);
    TEST_CHECK(!no_room.has_chip,
               "F3b header: the chip collapses (never overlaps) when no room is left");
    const auto no_chip = emebalachat::PlanExplainPopoverHeader(460.0f, 29.33f, 0.0f, false, 24.0f);
    TEST_CHECK(!no_chip.has_chip && no_chip.chip_rect_dip.right_dip == 0.0f,
               "F3b header: no engine label means no chip rect");

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] Explain popover redesigned header/pill/footer plans passed." << std::endl;
    } else {
        std::cout << "[FAIL] Explain popover redesigned header/pill/footer plans: "
                  << (g_failed_count - failures_before) << " check(s) failed." << std::endl;
    }
}

void TestExplainPopoverNarrowFooterFit() {
    std::cout << "[RUN] Testing Explain popover 340x240 narrow footer fit..." << std::endl;
    const int failures_before = g_failed_count;
    const UiLocale saved_locale = I18n::GetCurrentLocale();
    I18n::SetLocale(UiLocale::Korean);

    IDWriteFactory* fw = nullptr;
    const HRESULT hr = ::DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED,
                                             __uuidof(IDWriteFactory),
                                             reinterpret_cast<IUnknown**>(&fw));
    TEST_CHECK(SUCCEEDED(hr) && fw != nullptr,
               "F3b narrow fit: DirectWrite factory is available for label measurement");
    if (!fw) {
        I18n::SetLocale(saved_locale);
        return;
    }

    const fix4_popover_tests::LabelSet labels = fix4_popover_tests::MeasureKoreanLabels(fw);

    // 261231 FIX 3 (F5 pill label fit): the 4th "Image translate" label is
    // measured with the pill font and ONLY that segment widens when 68 DIP
    // cannot hold it (EN ~93 DIP, KO ~73). The 3-pill geometry is untouched.
    {
        const UiLocale saved_pill_locale = I18n::GetCurrentLocale();
        I18n::SetLocale(UiLocale::English);
        const std::wstring en_pill =
            I18n::Get(StringId::ExplainImageTranslate);
        const float en_pill_w =
            emebalachat::MeasureExplainLabelWidthDip(fw, en_pill, 9.5f, 600);
        I18n::SetLocale(UiLocale::Korean);
        const std::wstring ko_pill =
            I18n::Get(StringId::ExplainImageTranslate);
        const float ko_pill_w =
            emebalachat::MeasureExplainLabelWidthDip(fw, ko_pill, 9.5f, 600);
        I18n::SetLocale(saved_pill_locale);
        const auto en_plan = emebalachat::PlanExplainPopoverModePills(14.0f, 104.0f, 0.0f,
                                                                      true, en_pill_w);
        const auto ko_plan = emebalachat::PlanExplainPopoverModePills(14.0f, 104.0f, 0.0f,
                                                                      true, ko_pill_w);
        const float en_seg_w =
            en_plan.segment_rects_dip[3].right_dip - en_plan.segment_rects_dip[3].left_dip;
        const float ko_seg_w =
            ko_plan.segment_rects_dip[3].right_dip - ko_plan.segment_rects_dip[3].left_dip;
        TEST_CHECK(en_pill_w > 68.0f && en_pill_w <= en_seg_w && ko_pill_w <= ko_seg_w &&
                       en_plan.container_rect_dip.right_dip <= 446.0f &&
                       emebalachat::PlanExplainPopoverModePills(14.0f, 104.0f)
                               .segment_count == 3,
                   "261231 F5 fit: the measured Image translate label fits its segment in "
                   "EN and KO, and the 3-pill geometry is unchanged");
    }

    // ---- Complete at 340x240: the designer's dedicated minimum-size table ---
    const auto layout340 = emebalachat::PlanExplainPopoverLayout(340.0f, 240.0f, 1920.0f, 1080.0f);
    TEST_CHECK(layout340.width_dip == 340.0f && layout340.height_dip == 240.0f &&
                   layout340.footer_rect_dip.top_dip == 196.0f,
               "F3b narrow fit: the 340x240 layout puts the footer at y 196");
    const auto complete = emebalachat::PlanExplainPopoverFooter(
        340.0f, 196.0f, ExplainPopoverState::Complete, labels.widths);
    TEST_CHECK(complete.button_count == 4 && !complete.show_status,
               "F3b narrow fit: Complete footer has four buttons (Copy left, three right)");
    if (complete.button_count == 4) {
        const auto& copy = complete.buttons[0];
        const auto& simpler = complete.buttons[1];
        const auto& detailed = complete.buttons[2];
        const auto& view = complete.buttons[3];
        TEST_CHECK(copy.action == ExplainFooterAction::Copy &&
                       fix4_popover_tests::RectEq(copy.rect_dip, 14, 205, 72, 231),
                   "F3b narrow fit: Copy is (14,205)-(72,231) - 58x26");
        TEST_CHECK(simpler.action == ExplainFooterAction::Simpler &&
                       fix4_popover_tests::RectEq(simpler.rect_dip, 96, 205, 152, 231),
                   "F3b narrow fit: Simpler is (96,205)-(152,231) - 56x26");
        TEST_CHECK(detailed.action == ExplainFooterAction::Detailed &&
                       fix4_popover_tests::RectEq(detailed.rect_dip, 160, 205, 214, 231),
                   "F3b narrow fit: Detailed is (160,205)-(214,231) - 54x26");
        TEST_CHECK(view.action == ExplainFooterAction::ViewTranslation && view.primary &&
                       fix4_popover_tests::RectEq(view.rect_dip, 222, 205, 326, 231),
                   "F3b narrow fit: View translation is (222,205)-(326,231) - 104x26 accent CTA");
        TEST_CHECK(std::fabs((simpler.rect_dip.left_dip - copy.rect_dip.right_dip) - 24.0f) <= 0.01f,
                   "F3b narrow fit: 24 DIP slack remains between Copy and the escalation cluster at 340");
        // Every label's real DirectWrite width fits inside its button rect,
        // with the padding budget (icon buttons: icon + gap + label).
        const float copy_label_w =
            emebalachat::MeasureExplainLabelWidthDip(fw, labels.copy, 9.0f, 400);
        const float simpler_w =
            emebalachat::MeasureExplainLabelWidthDip(fw, labels.simpler, 9.0f, 400);
        const float detailed_w =
            emebalachat::MeasureExplainLabelWidthDip(fw, labels.detailed, 9.0f, 400);
        const float view_w =
            emebalachat::MeasureExplainLabelWidthDip(fw, labels.view, 9.0f, 600);
        const float copy_w = copy.rect_dip.right_dip - copy.rect_dip.left_dip;
        const float simpler_bw = simpler.rect_dip.right_dip - simpler.rect_dip.left_dip;
        const float detailed_bw = detailed.rect_dip.right_dip - detailed.rect_dip.left_dip;
        const float view_bw = view.rect_dip.right_dip - view.rect_dip.left_dip;
        TEST_CHECK(copy_label_w <= copy_w && copy_label_w <= copy_w - 6.0f &&
                       27.0f + copy_label_w + 6.0f <= copy_w + 0.01f,
                   "F3b narrow fit: the Copy label fits (icon 12 @+10, text @+27, 6 DIP right)");
        TEST_CHECK(simpler_w <= simpler_bw && simpler_w <= simpler_bw - 8.0f,
                   "F3b narrow fit: the Simpler label fits with 8 DIP clearance");
        TEST_CHECK(detailed_w <= detailed_bw && detailed_w <= detailed_bw - 8.0f,
                   "F3b narrow fit: the Detailed label fits with 8 DIP clearance");
        TEST_CHECK(view_w <= view_bw && 17.0f + view_w + 4.0f <= view_bw + 0.01f,
                   "F3b narrow fit: the View-translation label fits with its swap icon");
        // The copied-feedback label widens Copy instead of clipping.
        auto copied_widths = labels.widths;
        copied_widths.copy =
            emebalachat::MeasureExplainLabelWidthDip(fw, labels.copied, 9.0f, 400);
        const auto copied_plan = emebalachat::PlanExplainPopoverFooter(
            340.0f, 196.0f, ExplainPopoverState::Complete, copied_widths);
        const float copied_copy_w = copied_plan.buttons[0].rect_dip.right_dip -
                                    copied_plan.buttons[0].rect_dip.left_dip;
        TEST_CHECK(copied_plan.button_count == 4 &&
                       copied_widths.copy <= copied_copy_w - 6.0f &&
                       copied_copy_w >= 27.0f + copied_widths.copy + 6.0f - 0.01f &&
                       copied_plan.buttons[3].rect_dip.right_dip == 326.0f,
                   "F3b narrow fit: the copied feedback label widens the Copy button instead of clipping");
    }

    // ---- Streaming at 340: Cancel left, spinner + status right -------------
    const auto streaming = emebalachat::PlanExplainPopoverFooter(
        340.0f, 196.0f, ExplainPopoverState::Streaming, labels.widths);
    TEST_CHECK(streaming.button_count == 1 && streaming.show_status &&
                   streaming.buttons[0].action == ExplainFooterAction::Cancel &&
                   fix4_popover_tests::RectEq(streaming.buttons[0].rect_dip, 14, 205, 66, 231),
               "F3b narrow fit: Streaming shows Cancel (14,205)-(66,231) and the status cluster");
    TEST_CHECK(streaming.status_rect_dip.right_dip == 326.0f &&
                   streaming.spinner_rect_dip.right_dip <= streaming.status_rect_dip.left_dip - 8.0f + 0.01f &&
                   streaming.spinner_rect_dip.left_dip >= 66.0f + 8.0f &&
                   labels.widths.status <=
                       (streaming.status_rect_dip.right_dip - streaming.status_rect_dip.left_dip) + 0.01f,
               "F3b narrow fit: spinner 14 + gap 8 + status fit right-aligned, clear of Cancel at 340");

    // ---- Setup / Prompt / Secret online at 340: inside padding, no overlap --
    const ExplainPopoverState other_states[] = {ExplainPopoverState::SetupRequired,
                                                ExplainPopoverState::PromptFallback,
                                                ExplainPopoverState::SecretWarning,
                                                ExplainPopoverState::Error};
    int overflow_state = 0;
    int overlap_state = 0;
    for (const auto st : other_states) {
        const auto plan = emebalachat::PlanExplainPopoverFooter(340.0f, 196.0f, st, labels.widths);
        float prev_right = -1.0f;
        for (int i = 0; i < plan.button_count; ++i) {
            const auto& b = plan.buttons[i];
            if (b.rect_dip.left_dip < 14.0f - 0.01f || b.rect_dip.right_dip > 326.0f + 0.01f ||
                b.rect_dip.top_dip != 205.0f || b.rect_dip.bottom_dip != 231.0f) {
                ++overflow_state;
            }
            if (prev_right >= 0.0f && b.rect_dip.left_dip < prev_right + 7.9f) {
                ++overlap_state;
            }
            prev_right = b.rect_dip.right_dip;
            // Each label fits its button (measured with the same idiom).
            float label_w = 0.0f;
            if (b.action == ExplainFooterAction::Configure) label_w = labels.widths.configure;
            else if (b.action == ExplainFooterAction::UseOnce) label_w = labels.widths.use_once;
            else if (b.action == ExplainFooterAction::ViewTranslation) label_w = labels.widths.view_translation;
            else if (b.action == ExplainFooterAction::Cancel) label_w = labels.widths.cancel;
            if (label_w > (b.rect_dip.right_dip - b.rect_dip.left_dip) + 0.01f) ++overflow_state;
        }
    }
    TEST_CHECK(overflow_state == 0,
               "F3b narrow fit: every state's footer buttons stay inside the 14 DIP padding at 340");
    TEST_CHECK(overlap_state == 0,
               "F3b narrow fit: every state's footer buttons keep an 8 DIP gap (no overlap)");

    // ---- Complete at 460x380: the designer's pinned rects -------------------
    const auto complete460 = emebalachat::PlanExplainPopoverFooter(
        460.0f, 336.0f, ExplainPopoverState::Complete, labels.widths);
    TEST_CHECK(complete460.button_count == 4 &&
                   fix4_popover_tests::RectEq(complete460.buttons[0].rect_dip, 14, 345, 72, 371) &&
                   fix4_popover_tests::RectEq(complete460.buttons[1].rect_dip, 216, 345, 272, 371) &&
                   fix4_popover_tests::RectEq(complete460.buttons[2].rect_dip, 280, 345, 334, 371) &&
                   fix4_popover_tests::RectEq(complete460.buttons[3].rect_dip, 342, 345, 446, 371),
               "F3b footer: the 460x380 Korean footer matches the pinned rects exactly");

    fw->Release();
    I18n::SetLocale(saved_locale);

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] Explain popover 340x240 narrow footer fit passed." << std::endl;
    } else {
        std::cout << "[FAIL] Explain popover 340x240 narrow footer fit: "
                  << (g_failed_count - failures_before) << " check(s) failed." << std::endl;
    }
}

void TestExplainPopoverFrameCapture() {
    std::cout << "[RUN] Testing Explain popover frame capture (test_out PNGs)..." << std::endl;
    const int failures_before = g_failed_count;
    EnsureTestCaptureDir(L"test_out/f3b_popover");
    const UiLocale saved_locale = I18n::GetCurrentLocale();
    I18n::SetLocale(UiLocale::Korean);

    const HINSTANCE hInst = ::GetModuleHandleW(nullptr);
    ExplainPopoverWindow popover;
    const bool created = popover.Create(hInst);
    TEST_CHECK(created, "F3b frame: popover Create succeeds");
    if (created) {
        popover.SetHeadlessForTest(true);
        HWND hwnd = popover.GetHwnd();
        const UINT dpi = emebalachat::ui::WindowDpi(hwnd);
        // 261227 2T: keep the card + 2*pad capture contract on Win10 and Win11.
        const int halo_px = emebalachat::ui::ScaleDipsToPixels(
            static_cast<int>(popover.ShadowPadDipForTest()), dpi) * 2;

        auto capture = [&](ExplainShowPayload payload, int card_w_dip, int card_h_dip,
                           const std::wstring& path) -> bool {
            const unsigned req = static_cast<unsigned>(payload.state);
            (void)req;
            popover.PostShow(std::move(payload));
            for (int i = 0; i < 30; ++i) {
                PumpThreadMessagesOnce();
                ::Sleep(1);
            }
            const int w_px = emebalachat::ui::ScaleDipsToPixels(card_w_dip, dpi) + halo_px;
            const int h_px = emebalachat::ui::ScaleDipsToPixels(card_h_dip, dpi) + halo_px;
            ::SetWindowPos(hwnd, nullptr, 0, 0, w_px, h_px,
                           SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
            for (int i = 0; i < 10; ++i) {
                PumpThreadMessagesOnce();
                ::Sleep(1);
            }
            HDC screen = ::GetDC(nullptr);
            HDC mem = ::CreateCompatibleDC(screen);
            BITMAPINFO bmi = {};
            bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
            bmi.bmiHeader.biWidth = w_px;
            bmi.bmiHeader.biHeight = -h_px;
            bmi.bmiHeader.biPlanes = 1;
            bmi.bmiHeader.biBitCount = 32;
            bmi.bmiHeader.biCompression = BI_RGB;
            void* bits = nullptr;
            HBITMAP dib = ::CreateDIBSection(mem, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0);
            ::ReleaseDC(nullptr, screen);
            if (!dib || !bits) {
                if (dib) ::DeleteObject(dib);
                ::DeleteDC(mem);
                return false;
            }
            HGDIOBJ old = ::SelectObject(mem, dib);
            // Fill with a neutral desktop color so any unpainted pixel shows.
            RECT all = {0, 0, w_px, h_px};
            HBRUSH desk = ::CreateSolidBrush(RGB(11, 12, 15));
            ::FillRect(mem, &all, desk);
            ::DeleteObject(desk);
            popover.RenderClientToHdcForTest(mem, w_px, h_px);
            // The streaming caret is a separate child window; composite it
            // into the capture when visible (it is not drawn by the card).
            HWND caret = ::FindWindowExW(hwnd, nullptr, L"Emebalachat_ExplainCaretClass", nullptr);
            if (caret && ::IsWindowVisible(caret)) {
                RECT cr = {};
                ::GetWindowRect(caret, &cr);
                POINT tl = {cr.left, cr.top};
                ::ScreenToClient(hwnd, &tl);
                RECT fill = {tl.x, tl.y, tl.x + (cr.right - cr.left), tl.y + (cr.bottom - cr.top)};
                HBRUSH cb = ::CreateSolidBrush(RGB(0x60, 0xCD, 0xFF));
                ::FillRect(mem, &fill, cb);
                ::DeleteObject(cb);
            }
            const bool ok = fix4_popover_tests::SavePng(path.c_str(), bits, w_px, h_px);
            ::SelectObject(mem, old);
            ::DeleteObject(dib);
            ::DeleteDC(mem);
            return ok;
        };

        // ---- Complete, 460x380 card, 2-line quote --------------------------
        // Kept in a local: the payload below is MOVE-consumed by capture(), so
        // reusing its members afterwards would copy an empty string (F4).
        const std::wstring latency_source =
            L"Latency is the time it takes for a request to reach the "
            L"server and for the first byte of the response to come back.";
        ExplainShowPayload complete;
        complete.gen = 7101;
        complete.state = ExplainPopoverState::Complete;
        complete.source_text = latency_source;
        complete.engine_label = L"Hy-MT3 1.8B";
        complete.initial_body =
            L"# \xC9C0\xC5F0 \xC2DC\xAC04(latency)\xC774\xB780\n"
            L"\xC694\xCCAD\xC774 \xC11C\xBC84\xC5D0 \xB3C4\xCC29\xD558\xACE0 **\xCCAB \xC751\xB2F5 "
            L"\xBC14\xC774\xD2B8**\xAC00 \xB3CC\xC544\xC624\xAE30\xAE4C\xC9C0 \xAC78\xB9AC\xB294 "
            L"\xC2DC\xAC04\xC785\xB2C8\xB2E4. \xC655\xBCF5 \xC2DC\xAC04(RTT)\xACFC \xC11C\xBC84 "
            L"\xCC98\xB9AC \xC2DC\xAC04\xC774 \xD568\xAED8 \xD3EC\xD568\xB429\xB2C8\xB2E4.\n"
            L"- \xB124\xD2B8\xC6CC\xD06C \xAC70\xB9AC - \xBB3C\xB9AC\xC801\xC73C\xB85C "
            L"\xBBA8\xC218\xB85D \xC655\xBCF5 \xC2DC\xAC04\xC774 \xB298\xC5B4\xB0A9\xB2C8\xB2E4.\n"
            L"- \xC11C\xBC84 \xCC98\xB9AC - \xD07C \xB300\xAE30\xC640 \xC5F0\xC0C0 \xC2DC\xAC04\xC774 "
            L"\xCCAB \xBC14\xC774\xD2B8\xB97C \xB298\xCDA5\xB2C8\xB2E4.\n"
            L"- CDN\xC2B7\xCE90\xC2DC - \xAC00\xAE4C\xC6B4 \xC5E3\xC9C0 \xC11C\xBC84\xAC00 "
            L"\xC9C0\xC5F0\xC744 \xD06C\xAC8C \xC904\xC5EC \xC90D\xB2C8\xB2E4.";
        const bool saved_complete = capture(std::move(complete), 460, 380,
                                            TestCapturePath(L"test_out/f3b_popover_complete.png"));
        TEST_CHECK(saved_complete, "F3b frame: complete frame saved to test_out\\f3b_popover_complete.png");
        const ExplainPopoverLayout complete_layout = popover.LayoutForTest();
        TEST_CHECK(complete_layout.width_dip == 460.0f && complete_layout.height_dip == 380.0f &&
                       complete_layout.quoted_lines >= 1 && complete_layout.quoted_lines <= 3,
                   "F3b frame: the live complete popover plans inside the 460x380 card");
        TEST_CHECK(popover.FooterPlanForTest().button_count == 4 &&
                       popover.ModePlanForTest().container_rect_dip.left_dip == 14.0f,
                   "F3b frame: the live complete popover shows the 4-button footer + mode pills");

        // ---- Streaming, 460x380, partial text + caret ----------------------
        ExplainShowPayload streaming;
        streaming.gen = 7102;
        streaming.state = ExplainPopoverState::Streaming;
        streaming.source_text = latency_source;
        streaming.engine_label = L"Hy-MT3 1.8B";
        streaming.initial_body =
            L"# \xC9C0\xC5F0 \xC2DC\xAC04(latency)\xC774\xB780\n"
            L"\xC694\xCCAD\xC774 \xC11C\xBC84\xC5D0 \xB3C4\xCC29\xD558\xACE0 **\xCCAB \xC751\xB2F5 "
            L"\xBC14\xC774\xD2B8**\xAC00 \xB3CC\xC544\xC624\xAE30\xAE4C\xC9C0 \xAC78\xB9AC\xB294 "
            L"\xC2DC\xAC04\xC785\xB2C8\xB2E4. \xC655\xBCF5 \xC2DC\xAC04(RTT)\xACFC \xC11C\xBC84 "
            L"\xCC98\xB9AC \xC2DC\xAC04\xC774 \xD568\xAED8 \xD3EC\xD568";
        const bool saved_streaming = capture(std::move(streaming), 460, 380,
                                             TestCapturePath(L"test_out/f3b_popover_streaming.png"));
        TEST_CHECK(saved_streaming, "F3b frame: streaming frame saved to test_out\\f3b_popover_streaming.png");
        TEST_CHECK(popover.StateForTest() == ExplainPopoverState::Streaming &&
                       popover.FooterPlanForTest().show_status &&
                       popover.FooterPlanForTest().button_count == 1,
                   "F3b frame: the streaming popover shows Cancel + the status cluster");

        // ---- Narrow, 340x240 (minimum size, 1-line quote) ------------------
        ExplainShowPayload narrow;
        narrow.gen = 7103;
        narrow.state = ExplainPopoverState::Complete;
        narrow.source_text = L"Latency is the time before the first byte arrives.";
        narrow.engine_label = L"Hy-MT3 1.8B";
        narrow.initial_body =
            L"# \xC9C0\xC5F0 \xC2DC\xAC04(latency)\n"
            L"\xC694\xCCAD\xC774 \xC11C\xBC84\xC5D0 \xB2FF\xACE0 **\xCCAB \xBC14\xC774\xD2B8**\xAC00 "
            L"\xB3CC\xC544\xC624\xAE30\xAE4C\xC9C0\xC758 \xC2DC\xAC04\xC785\xB2C8\xB2E4.";
        const bool saved_narrow = capture(std::move(narrow), 340, 240,
                                          TestCapturePath(L"test_out/f3b_popover_narrow.png"));
        TEST_CHECK(saved_narrow, "F3b frame: narrow frame saved to test_out\\f3b_popover_narrow.png");
        const ExplainPopoverLayout narrow_layout = popover.LayoutForTest();
        TEST_CHECK(narrow_layout.width_dip == 340.0f && narrow_layout.height_dip == 240.0f &&
                       narrow_layout.quoted_lines == 1 && narrow_layout.quoted_max_lines == 1,
                   "F3b frame: the live narrow popover plans the 340x240 1-line quote");
        const auto& narrow_footer = popover.FooterPlanForTest();
        TEST_CHECK(narrow_footer.button_count == 4 &&
                       fix4_popover_tests::RectEq(narrow_footer.buttons[0].rect_dip, 14, 205, 72, 231) &&
                       fix4_popover_tests::RectEq(narrow_footer.buttons[3].rect_dip, 222, 205, 326, 231),
                   "F3b frame: the live narrow footer matches the 340 DIP minimum-size rects");

        // ---- Streaming narrow + strip (truncated) --------------------------
        ExplainShowPayload narrow_stream;
        narrow_stream.gen = 7104;
        narrow_stream.state = ExplainPopoverState::Streaming;
        narrow_stream.source_text = L"Latency is the time before the first byte arrives.";
        narrow_stream.truncated = true;
        narrow_stream.engine_label = L"Hy-MT3 1.8B";
        narrow_stream.initial_body = L"\xC9C0\xC5F0 \xC2DC\xAC04\xC774\xB780";
        const bool saved_narrow_stream = capture(std::move(narrow_stream), 340, 240,
                                                 TestCapturePath(L"test_out/f3b_popover_narrow_streaming.png"));
        TEST_CHECK(saved_narrow_stream,
                   "F3b frame: narrow streaming + strip frame saved to test_out\\f3b_popover_narrow_streaming.png");
        const ExplainPopoverLayout ns_layout = popover.LayoutForTest();
        TEST_CHECK(ns_layout.quoted_strip &&
                       std::fabs((ns_layout.quoted_rect_dip.bottom_dip -
                                  ns_layout.quoted_rect_dip.top_dip) - 49.0f) <= 0.01f &&
                       ns_layout.body_rect_dip.bottom_dip - ns_layout.body_rect_dip.top_dip == 41.0f,
                   "F3b frame: the live narrow streaming + strip quote is 49 DIP and the body keeps 41 DIP");

        // File existence + non-trivial size.
        const std::wstring files[] = {
            TestCapturePath(L"test_out/f3b_popover_complete.png"), TestCapturePath(L"test_out/f3b_popover_streaming.png"),
            TestCapturePath(L"test_out/f3b_popover_narrow.png"), TestCapturePath(L"test_out/f3b_popover_narrow_streaming.png")};
        for (const std::wstring& file : files) {
            WIN32_FILE_ATTRIBUTE_DATA fad = {};
            const bool exists = ::GetFileAttributesExW(file.c_str(), GetFileExInfoStandard, &fad) != FALSE;
            TEST_CHECK(exists && fad.nFileSizeLow > 2000,
                       "F3b frame: the captured PNG exists and is non-trivial");
        }

        popover.PostDismiss();
        for (int i = 0; i < 10; ++i) {
            PumpThreadMessagesOnce();
            ::Sleep(1);
        }
        popover.Destroy();
    }
    I18n::SetLocale(saved_locale);

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] Explain popover frame capture passed." << std::endl;
    } else {
        std::cout << "[FAIL] Explain popover frame capture: "
                  << (g_failed_count - failures_before) << " check(s) failed." << std::endl;
    }
}
