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
    TEST_CHECK(enum_count == 492,
               "261230: StringId::EnumCount is 492 after the four account-gate ids, the "
               "three vision-trust ids and the two prompt-reference ids");
    TEST_CHECK(prompt_empty + 1 == screen_offer && screen_offer + 10 == enum_count,
               "261230: the screen-offer id stays next to PromptEmptyNotice and the four "
               "account-gate, three vision-trust and two prompt-reference ids close the tail");
    TEST_CHECK(enum_count - 280 == no_match,
               "261230: the P5 sentinel re-derives to EnumCount - 280");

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


// 261230 (vision trust): the Explain vision probe's THREE-way outcome and the
// Unknown trust gate. The pre-fix probe collapsed a failed /v1/models GET and
// a model absent from the catalog into the same NOT-vision verdict as a
// definitive catalog answer, so a vision model behind a provider without a
// catalog was refused with ExplainNeedsVisionModel. Every check is hermetic:
// the pure classifier + the pure trust-key helpers + a real config round trip
// + source-ordering pins on main.cpp and the popover.
void Test261230VisionTrust() {
    std::cout << "[RUN] Testing 261230 vision-trust taxonomy + trust gate..." << std::endl;
    const int failures_before = g_failed_count;
    using namespace emebalachat;

    // ---- (a0) security review F-C-1: the session trust set precedes persist --
    {
        std::string main_src;
        TEST_CHECK(ReadRepoSrc(L"src\\main.cpp", main_src),
                   "261230 vision: main.cpp readable for the F-C-1 pins");
        if (!main_src.empty()) {
            const std::size_t session_decl =
                main_src.find("explain_vision_trust_session;");
            const std::size_t resolve_check =
                main_src.find("explain_vision_trust_session.end()");
            const std::size_t confirm_insert =
                main_src.find("explain_vision_trust_session.push_back(key)");
            const std::size_t persist_call =
                main_src.find("config.AddOpenAiVisionTrustedModel(live_origin, live_model);");
            TEST_CHECK(session_decl != std::string::npos &&
                           resolve_check != std::string::npos,
                       "261230 vision: resolve_vision also honours the session trust set");
            TEST_CHECK(confirm_insert != std::string::npos &&
                           persist_call != std::string::npos &&
                           confirm_insert < persist_call,
                       "261230 vision: the confirm records the session trust BEFORE "
                       "persisting, so a full/failed save cannot re-loop the trust card");
            // 261230 vision trust fix: MakeOpenAiVisionTrustKey yields "" for an
            // empty part or a '|' in either side. That empty sentinel must be
            // neither stored in the session set nor matched by the resolve-side
            // lookup — storing it would let one (origin|model) pair's trust
            // silently authorize every other empty-key lookup.
            const std::size_t confirm_block =
                main_src.find("MakeOpenAiVisionTrustKey(\n                    live_origin, live_model)");
            const std::string confirm_scope =
                confirm_block != std::string::npos
                    ? main_src.substr(confirm_block, 1200)
                    : std::string();
            TEST_CHECK(!confirm_scope.empty() &&
                           confirm_scope.find("if (!key.empty())") != std::string::npos &&
                           confirm_scope.find("push_back(key)") != std::string::npos,
                       "261230 vision: the session trust set refuses the empty key");
            TEST_CHECK(main_src.find("if (key.empty()) return false;") !=
                           std::string::npos,
                       "261230 vision: the resolve-side session lookup refuses the "
                       "empty key (\"\" never matches)");
        }
    }

    // ---- (a) probe outcome taxonomy: Vision / NotVision / Unknown -----------
    {
        const std::string catalog =
            "{\"object\":\"list\",\"data\":["
            "{\"id\":\"kestrel-1\",\"vision\":true},"
            "{\"id\":\"text-only\",\"vision\":false},"
            "{\"id\":\"standard-shape\"},"
            "{\"id\":\"null-cap\",\"vision\":null},"
            "{\"id\":\"str-cap\",\"vision\":\"true\"}]}";
        const std::vector<OpenAiModelCapability> caps =
            ParseOpenAiModelCapabilitiesJson(catalog);
        TEST_CHECK(ClassifyExplainModelVision(caps, "kestrel-1") ==
                       ExplainVisionVerdict::Vision,
                   "261230 vision: a listed model with vision metadata is Vision");
        TEST_CHECK(ClassifyExplainModelVision(caps, "text-only") ==
                       ExplainVisionVerdict::NotVision,
                   "261230 vision: a listed model whose metadata says no vision is NotVision");
        TEST_CHECK(ClassifyExplainModelVision(caps, "not-listed") ==
                       ExplainVisionVerdict::Unknown,
                   "261230 vision: a model absent from the catalog is Unknown (never NotVision)");
        // 261230 vision trust fix: the standard OpenAI /v1/models shape lists a
        // model with NO capability fields at all. An absent "vision" key is the
        // catalog saying NOTHING, so it must classify Unknown (the trust confirm
        // gate asks the user) — never the definitive NotVision hard refusal that
        // permanently blocked image explain on standard-compatible providers.
        TEST_CHECK(caps.size() == 5 && caps[2].id == "standard-shape" &&
                       !caps[2].vision && !caps[2].vision_specified,
                   "261230 vision: a listed model with no vision key parses to "
                   "vision=false, vision_specified=false");
        TEST_CHECK(ClassifyExplainModelVision(caps, "standard-shape") ==
                       ExplainVisionVerdict::Unknown,
                   "261230 vision: a listed model with no vision metadata is Unknown "
                   "(standard catalog shape), never NotVision");
        // 261230 vision trust fix: ONLY a literal false is a definitive no. A
        // present non-boolean value (null, string) says nothing either — it
        // must classify Unknown (trust gate), not NotVision (permanent block).
        TEST_CHECK(ClassifyExplainModelVision(caps, "null-cap") ==
                       ExplainVisionVerdict::Unknown &&
                       ClassifyExplainModelVision(caps, "str-cap") ==
                           ExplainVisionVerdict::Unknown,
                   "261230 vision: a present non-boolean vision value (null, "
                   "string) classifies Unknown, never NotVision");
        // The false-negative root cause: a catalog that could not be parsed (or
        // an empty / absent list) parses to ZERO capabilities, so the look-up
        // misses and the verdict is Unknown - the old bool said false == "no
        // vision" and hard-refused the image explain.
        const std::vector<OpenAiModelCapability> unparseable =
            ParseOpenAiModelCapabilitiesJson("this is not a catalog");
        TEST_CHECK(unparseable.empty() &&
                       ClassifyExplainModelVision(unparseable, "kestrel-1") ==
                           ExplainVisionVerdict::Unknown,
                   "261230 vision: an unparseable catalog yields Unknown, not NotVision");
        TEST_CHECK(ClassifyExplainModelVision({}, "kestrel-1") ==
                       ExplainVisionVerdict::Unknown,
                   "261230 vision: an absent catalog yields Unknown, not NotVision");
        // A non-2xx / transport failure never reaches the classifier; the probe
        // returns Unknown directly (source pin below). The legacy bool and the
        // tri-state agree only where the catalog IS definitive.
        TEST_CHECK(OpenAiModelCatalogHasVision(caps, "kestrel-1") ==
                       (ClassifyExplainModelVision(caps, "kestrel-1") ==
                        ExplainVisionVerdict::Vision) &&
                       !OpenAiModelCatalogHasVision(caps, "not-listed") &&
                       ClassifyExplainModelVision(caps, "not-listed") !=
                           ExplainVisionVerdict::NotVision,
                   "261230 vision: the legacy bool and the tri-state agree only on "
                   "definitive catalog answers");
    }

    // ---- (b) trust key binding: origin|model, cross-provider non-match ------
    {
        const std::string origin = "https://api.neuralwatt.com";
        const std::string model = "kestrel-1";
        TEST_CHECK(MakeOpenAiVisionTrustKey(origin, model) ==
                       "https://api.neuralwatt.com|kestrel-1",
                   "261230 trust: the key binds the origin and the model with a pipe");
        TEST_CHECK(MakeOpenAiVisionTrustKey("", model).empty() &&
                       MakeOpenAiVisionTrustKey(origin, "").empty() &&
                       MakeOpenAiVisionTrustKey(origin, "bad|model").empty() &&
                       MakeOpenAiVisionTrustKey("bad|origin", model).empty(),
                   "261230 trust: an incomplete or separator-forged pair yields no key");
        const std::vector<std::string> entries = NormalizeOpenAiVisionTrustedModels(
            {"  https://api.neuralwatt.com|kestrel-1  ", "https://api.neuralwatt.com|kestrel-1",
             "no-separator", "|model-only", "origin-only|", "a|b|c", ""});
        TEST_CHECK(entries.size() == 1 &&
                       entries[0] == "https://api.neuralwatt.com|kestrel-1",
                   "261230 trust: the normalizer trims, dedupes and drops entries "
                   "without both the origin and the model part");
        TEST_CHECK(IsOpenAiVisionTrusted(entries, origin, model),
                   "261230 trust: the exact (origin, model) pair is trusted");
        TEST_CHECK(!IsOpenAiVisionTrusted(entries, "https://api.other.example", model),
                   "261230 trust: a trust entry never applies across providers");
        TEST_CHECK(!IsOpenAiVisionTrusted(entries, origin, "kestrel-2"),
                   "261230 trust: a trust entry never applies across models");
        TEST_CHECK(!IsOpenAiVisionTrusted(entries, "", model) &&
                       !IsOpenAiVisionTrusted(entries, origin, ""),
                   "261230 trust: an empty origin or model never matches");
    }

    // ---- (c) persistence roundtrip through the openai block -----------------
    {
        AppConfig cfg;
        // No trust entries: the key stays absent (byte-identical pre-261230 posture).
        const std::string untouched = cfg.ToJsonString();
        TEST_CHECK(untouched.find("vision_trusted_models") == std::string::npos,
                   "261230 trust: an empty trust list emits no vision_trusted_models key");
        const std::vector<std::string> stored = cfg.AddOpenAiVisionTrustedModel(
            "https://api.neuralwatt.com", "kestrel-1");
        TEST_CHECK(stored.size() == 1 &&
                       stored[0] == "https://api.neuralwatt.com|kestrel-1",
                   "261230 trust: the locked verb stores the origin|model entry");
        TEST_CHECK(cfg.GetSnapshot().openai_vision_trusted_models.size() == 1,
                   "261230 trust: the trust list reaches the Snapshot the explain worker reads");
        const std::string json = cfg.ToJsonString();
        const std::size_t openai_at = json.find("\"openai\": {");
        const std::size_t key_at = json.find("\"vision_trusted_models\"");
        TEST_CHECK(openai_at != std::string::npos && key_at != std::string::npos &&
                       key_at > openai_at,
                   "261230 trust: the key is serialized INSIDE the openai block");
        TEST_CHECK(json.find("\"vision_trusted_models\": "
                             "[\"https://api.neuralwatt.com|kestrel-1\"]") != std::string::npos,
                   "261230 trust: the entry serializes as the origin|model array");
        AppConfig loaded;
        TEST_CHECK(loaded.FromJsonString(json), "261230 trust: the serialized config parses");
        TEST_CHECK(loaded.GetSnapshot().openai_vision_trusted_models.size() == 1 &&
                       IsOpenAiVisionTrusted(loaded.GetSnapshot().openai_vision_trusted_models,
                                             "https://api.neuralwatt.com", "kestrel-1"),
                   "261230 trust: the entry survives the round trip");
        TEST_CHECK(!IsOpenAiVisionTrusted(loaded.GetSnapshot().openai_vision_trusted_models,
                                          "https://api.other.example", "kestrel-1"),
                   "261230 trust: after reload the entry still never matches another provider");
        AppConfig fresh;
        TEST_CHECK(fresh.FromJsonString("{ \"engine_type\": \"openai\" }") &&
                       fresh.GetSnapshot().openai_vision_trusted_models.empty(),
                   "261230 trust: an absent key reads as no trust entries");
        AppConfig hostile;
        TEST_CHECK(hostile.FromJsonString(
                       "{ \"openai\": { \"base_url\": \"https://api.neuralwatt.com/v1\", "
                       "\"model\": \"kestrel-1\", \"vision_trusted_models\": "
                       "[\"no-separator\", \"|m\", \"o|\", "
                       "\"https://api.neuralwatt.com|kestrel-1\"] } }") &&
                       hostile.GetSnapshot().openai_vision_trusted_models.size() == 1 &&
                       IsOpenAiVisionTrusted(hostile.GetSnapshot().openai_vision_trusted_models,
                                             "https://api.neuralwatt.com", "kestrel-1"),
                   "261230 trust: malformed hand-edited entries are dropped, valid ones kept");
    }

    // ---- (d) i18n: the three new StringIds at the enum tail -----------------
    {
        const UiLocale before = I18n::GetCurrentLocale();
        I18n::SetLocale(UiLocale::Korean);
        const std::wstring ko_title = I18n::Get(StringId::ExplainVisionUnknownTitle);
        const std::wstring ko_body = I18n::Get(StringId::ExplainVisionUnknownBody);
        const std::wstring ko_trust = I18n::Get(StringId::ExplainVisionUnknownTrust);
        TEST_CHECK(!ko_title.empty() && !ko_body.empty() && !ko_trust.empty(),
                   "261230 i18n: the three vision-trust ids resolve in Korean");
        TEST_CHECK(ko_body.find(L"비전(이미지) 지원 여부를 확인하지 못했습니다") !=
                       std::wstring::npos,
                   "261230 i18n: the Korean body states the vision support could not be verified");
        TEST_CHECK(ko_body.find(L"비전 모델로 신뢰하고 이미지를 전송할까요?") != std::wstring::npos,
                   "261230 i18n: the Korean body asks the trust question");
        TEST_CHECK(ko_trust == L"비전 모델로 신뢰",
                   "261230 i18n: the trust button reads 비전 모델로 신뢰");
        // The Unknown wording never claims the model LACKS vision.
        TEST_CHECK(ko_body.find(L"필요합니다") == std::wstring::npos &&
                       ko_title.find(L"필요합니다") == std::wstring::npos,
                   "261230 i18n: the unknown-vision wording never claims the model lacks vision");
        I18n::SetLocale(UiLocale::English);
        const std::wstring en_title = I18n::Get(StringId::ExplainVisionUnknownTitle);
        const std::wstring en_body = I18n::Get(StringId::ExplainVisionUnknownBody);
        const std::wstring en_trust = I18n::Get(StringId::ExplainVisionUnknownTrust);
        TEST_CHECK(!en_title.empty() && !en_body.empty() && !en_trust.empty(),
                   "261230 i18n: the three vision-trust ids resolve in English");
        TEST_CHECK(en_body.find(L"vision") != std::wstring::npos &&
                       en_body.find(L"Trust this model as a vision model") != std::wstring::npos,
                   "261230 i18n: the English body asks the trust question");
        TEST_CHECK(en_body != ko_body && en_title != ko_title && en_trust != ko_trust,
                   "261230 i18n: the English table authors its own vision-trust wording");
        I18n::SetLocale(before);

        volatile int supporter_hint = static_cast<int>(StringId::AccountSupporterTabHint);
        volatile int unknown_title = static_cast<int>(StringId::ExplainVisionUnknownTitle);
        volatile int unknown_body = static_cast<int>(StringId::ExplainVisionUnknownBody);
        volatile int unknown_trust = static_cast<int>(StringId::ExplainVisionUnknownTrust);
        // 261230 prompt-reference ids follow the vision-trust trio.
        volatile int ref_note = static_cast<int>(StringId::SystemPromptLocalReferenceNote);
        volatile int src_slot = static_cast<int>(StringId::PromptReferenceSourceSlot);
        volatile int enum_count = static_cast<int>(StringId::EnumCount);
        TEST_CHECK(supporter_hint + 1 == unknown_title && unknown_title + 1 == unknown_body &&
                       unknown_body + 1 == unknown_trust && unknown_trust + 1 == ref_note &&
                       ref_note + 1 == src_slot && src_slot + 1 == enum_count,
                   "261230 vision trust i18n: the three ids stay contiguous ahead of the "
                   "two prompt-reference ids that close the enum tail (487 -> 492)");
    }

    // ---- (e) the popover: VisionTrust state, label, hit target, footer ------
    {
        ExplainFooterLabelWidthsDip lw{};
        lw.cancel = 22.0f;
        lw.vision_trust_confirm = 92.0f;
        const ExplainFooterPlan trust = PlanExplainPopoverFooter(
            460.0f, 336.0f, ExplainPopoverState::VisionTrust, lw);
        TEST_CHECK(trust.button_count == 2 && !trust.show_status,
                   "261230 trust plan: VisionTrust shows Cancel + the trust confirm");
        if (trust.button_count == 2) {
            TEST_CHECK(trust.buttons[0].action == ExplainFooterAction::Cancel &&
                           !trust.buttons[0].primary &&
                           trust.buttons[0].rect_dip.left_dip == 14.0f,
                       "261230 trust plan: VisionTrust's left button is Cancel at the pad");
            TEST_CHECK(trust.buttons[1].action == ExplainFooterAction::VisionTrustConfirm &&
                           trust.buttons[1].primary &&
                           trust.buttons[1].rect_dip.right_dip == 446.0f,
                       "261230 trust plan: the trust confirm is the accent CTA at the right pad");
            TEST_CHECK(trust.buttons[0].rect_dip.right_dip + 7.9f <=
                           trust.buttons[1].rect_dip.left_dip,
                       "261230 trust plan: the two footer buttons never overlap");
        }
        const ExplainFooterPlan trust_narrow = PlanExplainPopoverFooter(
            340.0f, 196.0f, ExplainPopoverState::VisionTrust, lw);
        TEST_CHECK(trust_narrow.button_count == 2 &&
                       trust_narrow.buttons[0].rect_dip.left_dip == 14.0f &&
                       trust_narrow.buttons[1].rect_dip.right_dip == 326.0f &&
                       trust_narrow.buttons[0].rect_dip.right_dip + 7.9f <=
                           trust_narrow.buttons[1].rect_dip.left_dip,
                   "261230 trust plan: VisionTrust fits the 340 DIP minimum footer");

        std::string pop_hpp;
        std::string pop_cpp;
        const bool hpp_ok = ReadRepoSrc(L"src\\ui\\explain_popover_window.hpp", pop_hpp);
        const bool cpp_ok = ReadRepoSrc(L"src\\ui\\explain_popover_window.cpp", pop_cpp);
        TEST_CHECK(hpp_ok && cpp_ok, "261230 trust src: the popover sources are readable");
        if (hpp_ok) {
            TEST_CHECK(pop_hpp.find("VisionTrust,") != std::string::npos &&
                           pop_hpp.find("VisionTrustConfirm") != std::string::npos &&
                           pop_hpp.find("on_confirm_vision_trust") != std::string::npos &&
                           pop_hpp.find("on_decline_vision_trust") != std::string::npos,
                       "261230 trust src: the popover header exposes the VisionTrust state, "
                       "its confirm action and both callbacks");
        }
        if (cpp_ok) {
            TEST_CHECK(pop_cpp.find("StringId::ExplainVisionUnknownTitle") != std::string::npos &&
                           pop_cpp.find("StringId::ExplainVisionUnknownBody") != std::string::npos &&
                           pop_cpp.find("StringId::ExplainVisionUnknownTrust") != std::string::npos,
                       "261230 trust src: the popover renders the three vision-trust StringIds");
            TEST_CHECK(pop_cpp.find("callbacks_.on_confirm_vision_trust(gen, mode_, detail_)") !=
                           std::string::npos &&
                           pop_cpp.find("callbacks_.on_decline_vision_trust(gen)") !=
                               std::string::npos,
                       "261230 trust src: the confirm / decline hit targets fire their callbacks");
            TEST_CHECK(pop_cpp.find("state_ == ExplainPopoverState::VisionTrust") !=
                           std::string::npos,
                       "261230 trust src: the VisionTrust state is wired into the popover");
        }
    }

    // ---- (f) main.cpp: Unknown -> trust confirm, still consent-gated ---------
    {
        std::string src;
        if (ReadRepoSrc(L"src\\main.cpp", src)) {
            auto count_occ = [&src](const std::string& needle) -> std::size_t {
                std::size_t n = 0;
                std::size_t pos = 0;
                while ((pos = src.find(needle, pos)) != std::string::npos) {
                    ++n;
                    pos += needle.size();
                }
                return n;
            };
            // Unknown attaches at BOTH image legs (file + clipboard/screen): the
            // gate only rejects the definitive NotVision.
            TEST_CHECK(count_occ("resolve_vision() != emebalachat::ExplainVisionVerdict::NotVision") == 2,
                       "261230 trust gate: both image legs attach on Unknown and reject only "
                       "the definitive NotVision");
            TEST_CHECK(src.find("emebalachat::ClassifyExplainModelVision(caps, model)") !=
                           std::string::npos &&
                           src.find("return emebalachat::ExplainVisionVerdict::Unknown;") !=
                               std::string::npos,
                       "261230 trust gate: the probe returns Unknown for a failed catalog GET "
                       "and classifies a parsed catalog with the tri-state helper");
            // Trust turns Unknown into Vision inside the resolver only.
            TEST_CHECK(src.find("emebalachat::IsOpenAiVisionTrusted(") != std::string::npos &&
                           src.find("snap.openai_vision_trusted_models") != std::string::npos &&
                           src.find("verdict = emebalachat::ExplainVisionVerdict::Vision;") !=
                               std::string::npos,
                       "261230 trust gate: a persisted (origin|model) trust entry turns "
                       "Unknown into Vision");
            // The consent card still comes FIRST; the trust card is ADDITIONAL
            // and both sit before any coordinator egress.
            const std::size_t consent_at =
                src.find("p.state = emebalachat::ExplainPopoverState::ImageConsent;");
            const std::size_t trust_at =
                src.find("p.state = emebalachat::ExplainPopoverState::VisionTrust;");
            const std::size_t coord_at = src.find("explain_coordinator.Run(run");
            TEST_CHECK(consent_at != std::string::npos && trust_at != std::string::npos &&
                           coord_at != std::string::npos && consent_at < trust_at &&
                           trust_at < coord_at,
                       "261230 trust gate: the image consent card still precedes the trust card, "
                       "and the trust card sits before any coordinator egress");
            const std::size_t unknown_branch =
                src.find("if (carried_vision == emebalachat::ExplainVisionVerdict::Unknown)");
            TEST_CHECK(unknown_branch != std::string::npos &&
                           unknown_branch < trust_at,
                       "261230 trust gate: the Unknown verdict is the branch that posts "
                       "the trust card");
            if (trust_at != std::string::npos) {
                const std::size_t win_start = trust_at > 500 ? trust_at - 500 : 0;
                const std::string trust_window = src.substr(win_start, 1000);
                TEST_CHECK(trust_window.find("ExplainVisionUnknownBody") != std::string::npos &&
                               trust_window.find("ExplainNeedsVisionModel") == std::string::npos,
                           "261230 trust gate: the Unknown card uses the trust wording and "
                           "never the not-vision refusal string");
                TEST_CHECK(trust_window.find("ExplainNothingToExplain") == std::string::npos,
                           "261230 trust gate: the Unknown card is never the text-only notice");
            }
            // The definitive NotVision arm (after the Unknown branch) still
            // posts the VisionRequired card with ExplainNeedsVisionModel.
            const std::size_t required_at = src.find(
                "p.state = emebalachat::ExplainPopoverState::VisionRequired;",
                unknown_branch);
            TEST_CHECK(unknown_branch != std::string::npos &&
                           required_at != std::string::npos && required_at > unknown_branch &&
                           src.find("StringId::ExplainNeedsVisionModel", required_at) !=
                               std::string::npos,
                       "261230 trust gate: the definitive NotVision verdict keeps the "
                       "ExplainNeedsVisionModel card unchanged");

            // Confirm: persist + re-validate the destination + resubmit with
            // the MIRROR image-consent flags (the consent card still applies).
            const std::size_t confirm_at = src.find("cbs.on_confirm_vision_trust = [&]");
            const std::size_t decline_at = src.find("cbs.on_decline_vision_trust = [&]");
            TEST_CHECK(confirm_at != std::string::npos && decline_at != std::string::npos &&
                           confirm_at < decline_at,
                       "261230 trust cb: the confirm callback sits before the decline callback");
            if (confirm_at != std::string::npos && decline_at != std::string::npos &&
                decline_at > confirm_at) {
                const std::string confirm_body = src.substr(confirm_at, decline_at - confirm_at);
                TEST_CHECK(confirm_body.find("config.AddOpenAiVisionTrustedModel(live_origin, live_model)") !=
                               std::string::npos,
                           "261230 trust cb: confirm persists the trust bound to the LIVE "
                           "origin + model");
                const std::size_t offer_check =
                    confirm_body.find("ExplainImageOfferStillMatches(");
                const std::size_t drop_at = confirm_body.find("DropExplainImageMirror();");
                const std::size_t submit_at = confirm_body.find("submit_explain_text(");
                TEST_CHECK(offer_check != std::string::npos &&
                               offer_check < drop_at && drop_at < submit_at,
                           "261230 trust cb: confirm re-validates the destination offer BEFORE "
                           "resubmit and drops the attachment on a mismatch (zero egress)");
                TEST_CHECK(confirm_body.find("requires_consent, consent_confirmed, screen_capture);") !=
                               std::string::npos,
                           "261230 trust cb: confirm re-submits with the MIRROR image-consent "
                           "flags (the consent card still applies; trust is additional)");
                TEST_CHECK(count_occ("AddOpenAiVisionTrustedModel(") == 1,
                           "261230 trust cb: the trust list is written ONLY from the confirm "
                           "callback (decline never persists)");
            }
            // Decline: drop + honest refusal card, zero egress.
            if (decline_at != std::string::npos) {
                const std::size_t next_cb = src.find("cbs.on_dismissed = [&]()", decline_at);
                const std::string decline_body =
                    (next_cb != std::string::npos && next_cb > decline_at)
                        ? src.substr(decline_at, next_cb - decline_at)
                        : std::string();
                TEST_CHECK(!decline_body.empty() &&
                               decline_body.find("DropExplainImageMirror();") != std::string::npos &&
                               decline_body.find("ExplainPopoverState::VisionRequired") !=
                                   std::string::npos &&
                               decline_body.find("ExplainNeedsVisionModel") != std::string::npos,
                           "261230 trust cb: decline drops the attachment and shows the "
                           "existing refusal card");
                TEST_CHECK(!decline_body.empty() &&
                               decline_body.find("explain_coordinator.Run(") == std::string::npos &&
                               decline_body.find("submit_explain_text(") == std::string::npos &&
                               decline_body.find("RequestAbortCurrent") == std::string::npos,
                           "261230 trust cb: decline never resubmits or reaches the transport "
                           "(zero egress)");
            }
        } else {
            TEST_CHECK(false, "261230 trust gate: src\\main.cpp must be readable for the pins");
        }
    }

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] 261230 vision-trust taxonomy + trust gate pins passed."
                  << std::endl;
    } else {
        std::cout << "[FAIL] 261230 vision-trust taxonomy + trust gate pins: "
                  << (g_failed_count - failures_before) << " check(s) failed."
                  << std::endl;
    }
}
