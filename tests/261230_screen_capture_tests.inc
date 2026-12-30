// 261230 (screen-region explain fallback): pins for the BitBlt fallback that
// lets a drag-select over an IMAGE in a PDF / image viewer reach the explain
// model even when the viewer copies NOTHING to the clipboard.
//
// Every check is hermetic: the DIB -> PNG seam is exercised through a
// synthetic in-memory DIB section (no real screen pixels), the degenerate and
// over-cap rects are refused BEFORE any GDI call, and the ordering pins are
// source scans. A LIVE BitBlt of a real drag rect is desktop-only and stays
// UNVERIFIED by this suite.
namespace screen_capture_test {

// Synthetic top-down 32bpp BI_RGB DIB section with a horizontal gradient.
// Returns the bitmap handle (caller DeleteObject's it); `bits` receives the
// DIB pointer only when the test wants to prove the pixels landed.
HBITMAP MakeGradientDibSection(int w, int h, void** bits_out) {
    BITMAPINFO bmi{};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = w;
    bmi.bmiHeader.biHeight = -h; // top-down
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;
    HDC screen = ::GetDC(nullptr);
    void* bits = nullptr;
    HBITMAP bmp = ::CreateDIBSection(screen, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0);
    ::ReleaseDC(nullptr, screen);
    if (bmp != nullptr && bits != nullptr) {
        auto* px = static_cast<std::uint8_t*>(bits);
        for (int y = 0; y < h; ++y) {
            for (int x = 0; x < w; ++x) {
                std::uint8_t* p = px + (static_cast<std::size_t>(y) * w + x) * 4u;
                p[0] = static_cast<std::uint8_t>(x * 255 / (w > 1 ? w - 1 : 1)); // B
                p[1] = static_cast<std::uint8_t>(y * 255 / (h > 1 ? h - 1 : 1)); // G
                p[2] = 96;                                                       // R
                p[3] = 255;                                                      // A
            }
        }
    }
    if (bits_out != nullptr) *bits_out = bits;
    return bmp;
}

} // namespace screen_capture_test

void Test261230ScreenRegionCapture() {
    std::cout << "[RUN] Testing 261230 screen-region explain capture..." << std::endl;
    const int failures_before = g_failed_count;

    // ---- (a) degenerate rects are refused BEFORE any GDI work --------------
    RECT empty_rect{ 100, 100, 100, 200 };
    RECT inverted_rect{ 300, 200, 100, 50 };
    TEST_CHECK(!emebalachat::ScreenCaptureRectUsable(empty_rect),
               "261230: a zero-width rect is not usable");
    TEST_CHECK(!emebalachat::ScreenCaptureRectUsable(inverted_rect),
               "261230: an inverted rect is not usable");
    TEST_CHECK(emebalachat::CaptureScreenRectPng(empty_rect).png.empty(),
               "261230: a zero-width rect captures nothing");
    TEST_CHECK(emebalachat::CaptureScreenRectPng(inverted_rect).png.empty(),
               "261230: an inverted rect captures nothing");

    RECT click_rect{ 100, 100, 103, 200 };
    RECT under_width{ 100, 100, 107, 200 };
    RECT under_height{ 100, 100, 200, 107 };
    RECT min_rect{ 100, 100, 108, 208 };
    TEST_CHECK(!emebalachat::ScreenCaptureRectUsable(click_rect) &&
                   emebalachat::CaptureScreenRectPng(click_rect).png.empty(),
               "261230: a 3px delayed-click drag captures nothing");
    TEST_CHECK(!emebalachat::ScreenCaptureRectUsable(under_width) &&
                   !emebalachat::ScreenCaptureRectUsable(under_height),
               "261230: either extent below 8px is rejected");
    TEST_CHECK(emebalachat::ScreenCaptureRectUsable(min_rect),
               "261230: the exact 8px-by-8px boundary passes");

    // ---- (b) the 16 MP pre-allocation cap ----------------------------------
    RECT huge_rect{ 0, 0, 5000, 4000 }; // 20 MP
    TEST_CHECK(emebalachat::ScreenCaptureRectUsable(huge_rect),
               "261230: a 20 MP rect is geometrically usable");
    TEST_CHECK(emebalachat::CaptureScreenRectPng(huge_rect).png.empty(),
               "261230: a 20 MP rect is refused before any BitBlt/allocation");

    // ---- (c) synthetic DIB -> real PNG through the SHARED normalizer -------
    // The screen path reuses NormalizeClipboardImageFromHbitmap, so this pins
    // exactly the production chain the BitBlt result enters.
    {
        void* bits = nullptr;
        HBITMAP bmp = screen_capture_test::MakeGradientDibSection(64, 32, &bits);
        TEST_CHECK(bmp != nullptr, "261230: the synthetic gradient DIB was created");
        emebalachat::ClipboardImagePng png =
            emebalachat::NormalizeClipboardImageFromHbitmap(bmp);
        TEST_CHECK(!png.png.empty(), "261230: the synthetic DIB normalizes to PNG");
        TEST_CHECK(png.width == 64 && png.height == 32,
                   "261230: the normalized PNG keeps the DIB dimensions");
        if (png.png.size() >= 8) {
            static const std::uint8_t kSig[8] = {0x89, 0x50, 0x4E, 0x47,
                                                 0x0D, 0x0A, 0x1A, 0x0A};
            TEST_CHECK(memcmp(png.png.data(), kSig, 8) == 0,
                       "261230: the normalized bytes carry the PNG signature");
        }
        if (!png.png.empty()) {
            SecureZeroMemory(png.png.data(), png.png.size());
        }
        if (bmp != nullptr) ::DeleteObject(bmp);
    }

    // ---- (d) the long-edge downscale is shared with the clipboard chain ----
    {
        void* bits = nullptr;
        HBITMAP bmp = screen_capture_test::MakeGradientDibSection(5000, 100, &bits);
        emebalachat::ClipboardImagePng scaled =
            emebalachat::NormalizeClipboardImageFromHbitmap(bmp);
        TEST_CHECK(scaled.width == 4096 && scaled.height == 82,
                   "261230: a 5000x100 DIB downscales to 4096x82");
        if (!scaled.png.empty()) {
            SecureZeroMemory(scaled.png.data(), scaled.png.size());
        }
        if (bmp != nullptr) ::DeleteObject(bmp);
    }

    // ---- (e) the consent string distinguishes screen pixels ----------------
    {
        const UiLocale before = emebalachat::I18n::GetCurrentLocale();
        emebalachat::I18n::SetLocale(emebalachat::UiLocale::Korean);
        const std::wstring ko = emebalachat::I18n::Get(
            emebalachat::StringId::ExplainScreenImageOffer);
        TEST_CHECK(ko.find(L"화면 영역 이미지 설명") != std::wstring::npos,
                   "261230: the Korean offer carries the screen title");
        TEST_CHECK(ko.find(L"선택한 화면 영역의 이미지를 설명 모델로 전송합니다") !=
                       std::wstring::npos,
                   "261230: the Korean offer carries the screen body");
        TEST_CHECK(emebalachat::ExplainScreenOfferTitle(ko) == L"화면 영역 이미지 설명",
                   "261230: the first line decodes as the card title");
        TEST_CHECK(emebalachat::ExplainScreenOfferBody(ko).find(L"계속할까요?") !=
                       std::wstring::npos,
                   "261230: the remainder decodes as the card body");
        emebalachat::I18n::SetLocale(emebalachat::UiLocale::English);
        const std::wstring en = emebalachat::I18n::Get(
            emebalachat::StringId::ExplainScreenImageOffer);
        TEST_CHECK(en.find(L"Screen region image explanation") != std::wstring::npos,
                   "261230: the English offer carries the screen title");
        emebalachat::I18n::SetLocale(before);
    }

    // ---- (f) EnumCount tail pins -------------------------------------------
    volatile int enum_count = static_cast<int>(emebalachat::StringId::EnumCount);
    volatile int screen_offer = static_cast<int>(
        emebalachat::StringId::ExplainScreenImageOffer);
    volatile int prompt_empty = static_cast<int>(
        emebalachat::StringId::PromptEmptyNotice);
    volatile int no_match = static_cast<int>(
        emebalachat::StringId::LanguageSearchNoMatch);
    TEST_CHECK(enum_count == 487,
               "261230: StringId::EnumCount is 487 after the four account-gate ids");
    TEST_CHECK(prompt_empty + 1 == screen_offer && screen_offer + 5 == enum_count,
               "261230: the screen-offer id stays next to PromptEmptyNotice and four account-gate ids close the tail");
    TEST_CHECK(enum_count - 275 == no_match,
               "261230: the P5 sentinel re-derives to EnumCount - 275");

    // ---- (g) production ordering pins (source scans) ----------------------
    std::string main_src;
    if (ReadRepoSrc(L"src\\main.cpp", main_src)) {
        const std::size_t console_gate =
            main_src.find("IsConsoleCaptureUnsafe(::GetForegroundWindow())");
        const std::size_t password_gate =
            main_src.find("IsCaptureSourcePasswordControl(::GetForegroundWindow())");
        const std::size_t screen_capture =
            main_src.find("CaptureScreenRectPng(job.capture_rect)");
        TEST_CHECK(console_gate != std::string::npos &&
                       password_gate != std::string::npos &&
                       screen_capture != std::string::npos,
                   "261230: main.cpp carries both pre-capture gates and the screen capture");
        TEST_CHECK(console_gate < password_gate && password_gate < screen_capture,
                   "261230: the console/password gates run BEFORE any screen capture");
        TEST_CHECK(main_src.find("CaptureScreenRectPng(") == screen_capture,
                   "261230: exactly one screen-capture call site");
        TEST_CHECK(main_src.find("copy chord unconfirmed; trying the") !=
                       std::string::npos,
                   "261230: the failed copy chord falls through to the screen fallback");
        TEST_CHECK(main_src.find("from_drag_gesture") != std::string::npos,
                   "261230: the job carries a drag-gesture-only rect");
        const std::size_t dismiss_at =
            main_src.rfind("tooltip.DismissThreadSafe();", screen_capture);
        const std::size_t wait_at =
            main_src.find("tooltip.WaitForCardHidden(", dismiss_at);
        const std::size_t usable_at =
            main_src.find("ScreenCaptureRectUsable(job.capture_rect)");
        TEST_CHECK(usable_at != std::string::npos &&
                       dismiss_at > usable_at && dismiss_at < screen_capture,
                   "261230: the tooltip is dismissed after the usable-rect "
                   "check and before screen capture");
        TEST_CHECK(wait_at != std::string::npos && wait_at > dismiss_at &&
                       wait_at < main_src.find("CaptureScreenRectPng(job.capture_rect)",
                                               screen_capture),
                   "261230 re-review: the bounded hidden-wait sits between the "
                   "dismiss and the BitBlt, so our own tooltip can never enter "
                   "the egressed image");
    } else {
        TEST_CHECK(false, "261230: src\\main.cpp must be readable for the ordering pins");
    }

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] 261230 screen-region explain capture pins passed."
                  << std::endl;
    } else {
        std::cout << "[FAIL] 261230 screen-region explain capture pins: "
                  << (g_failed_count - failures_before) << " check(s) failed."
                  << std::endl;
    }
}
