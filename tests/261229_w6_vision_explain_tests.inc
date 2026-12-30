// 261229 W6 (vision explain) — the CEO request: when the configured EXPLAIN
// model is vision-capable, a dropped/selected local IMAGE FILE is explained
// like text (multimodal OpenAI-compatible chat completion, image_url with a
// base64 data URL) instead of the "nothing to explain" notice. The suite
// covers, all hermetically (no window, no socket, no real image file):
//   * the catalog capability parse (vision literal-true / false / absent /
//     string-"true" junk / coexisting with reasoning metadata);
//   * OpenAiModelCatalogHasVision (exact id, absent model, absent list);
//   * the extension -> MIME sniff (case-insensitive, the five formats, the
//     unknown/dotless/double-extension negatives);
//   * the 15 MiB read cap constant and GateExplainImageAttachment (every
//     ordered rejection + both boundaries);
//   * Base64EncodeBytes (RFC 4648 vectors + the tiny synthetic PNG magic
//     round-trip through a local decoder);
//   * BuildExplainImageBody (the multimodal content array, the standard
//     instruction text item - never a system-prompt duplicate, the data URL
//     prefix, the base64 inlined verbatim, the shared stream/effort/
//     temperature tail with the reasoning-model omission);
//   * the text-only BuildExplainBody byte-parity (no image key can leak);
//   * the image-aware system prompt + composer (custom prompt wins verbatim);
//   * the cache fingerprint (same path + different bytes => different key;
//     the text leg keeps image_hash == 0);
//   * the coordinator zero-egress refusal for a denied IMAGE run (no
//     transport, no cache read, no sink) — the consent-absent pin;
//   * the main.cpp trigger wiring source pins.

namespace vision_explain_test {

// The 8-byte PNG signature plus a few payload bytes: enough to pin the base64
// prefix without shipping (or reading) a real image anywhere in the suite.
const std::string kTinyPng = std::string("\x89PNG\r\n\x1a\n", 8) + "fakepngdata";

// RFC 4648 decode for the round-trip pin (self-contained, mirrors the
// production decoder's alphabet and padding rules).
std::string Base64DecodeForTest(std::string_view in) {
    auto val = [](char c) -> int {
        if (c >= 'A' && c <= 'Z') return c - 'A';
        if (c >= 'a' && c <= 'z') return c - 'a' + 26;
        if (c >= '0' && c <= '9') return c - '0' + 52;
        if (c == '+') return 62;
        if (c == '/') return 63;
        return -1;
    };
    std::string out;
    unsigned acc = 0;
    int nbits = 0;
    for (char c : in) {
        if (c == '=') break;
        const int v = val(c);
        if (v < 0) continue;
        acc = ((acc << 6) | static_cast<unsigned>(v)) & 0xFFFFFFu;
        nbits += 6;
        if (nbits >= 8) {
            nbits -= 8;
            out.push_back(static_cast<char>((acc >> nbits) & 0xFF));
        }
    }
    return out;
}

std::size_t CountOccurrencesForTest(const std::string& body, const std::string& needle) {
    if (needle.empty()) return 0;
    std::size_t count = 0;
    std::size_t pos = 0;
    while ((pos = body.find(needle, pos)) != std::string::npos) {
        ++count;
        pos += needle.size();
    }
    return count;
}

} // namespace vision_explain_test

void Test261229W6VisionExplainSuite() {
    std::cout << "[RUN] Testing 261229 W6 vision-explain suite..." << std::endl;
    const int failures_before = g_failed_count;
    using namespace emebalachat;

    // ---- (1) the catalog capability parse ----------------------------------
    {
        const std::string body =
            "{\"object\":\"list\",\"data\":["
            "{\"id\":\"m-vision\",\"vision\":true},"
            "{\"id\":\"m-off\",\"vision\":false},"
            "{\"id\":\"m-absent\"},"
            "{\"id\":\"m-junk\",\"vision\":\"true\"},"
            "{\"id\":\"m-junk2\",\"vision\":truex},"
            "{\"id\":\"m-multi\",\"vision\":true,"
            "\"reasoning\":{\"supported_efforts\":[\"low\"]}}]}";
        const std::vector<OpenAiModelCapability> caps =
            ParseOpenAiModelCapabilitiesJson(body);
        const auto vision_of = [&caps](const std::string& id) -> int {
            for (const OpenAiModelCapability& cap : caps) {
                if (cap.id == id) return cap.vision ? 1 : 0;
            }
            return -1;
        };
        TEST_CHECK(caps.size() == 6,
                   "W6 capability: every model object appears once, in body order");
        TEST_CHECK(vision_of("m-vision") == 1,
                   "W6 capability: a literal vision:true sets the flag");
        TEST_CHECK(vision_of("m-off") == 0,
                   "W6 capability: vision:false leaves the flag off");
        TEST_CHECK(vision_of("m-absent") == 0,
                   "W6 capability: an absent key defaults to false");
        TEST_CHECK(vision_of("m-junk") == 0,
                   "W6 capability: a STRING \"true\" is not the literal (JSON types are strict)");
        TEST_CHECK(vision_of("m-junk2") == 0,
                   "W6 capability: a true-prefixed junk token from a sloppy server is rejected");
        TEST_CHECK(vision_of("m-multi") == 1 &&
                       caps[5].reasoning_efforts == std::vector<std::string>({"low"}),
                   "W6 capability: vision coexists with the reasoning metadata");

        TEST_CHECK(OpenAiModelCatalogHasVision(caps, "m-vision") &&
                       !OpenAiModelCatalogHasVision(caps, "m-off") &&
                       !OpenAiModelCatalogHasVision(caps, "m-absent") &&
                       !OpenAiModelCatalogHasVision(caps, "m-unknown"),
                   "W6 lookup: the exact advertised id decides, everything else is not vision");
        TEST_CHECK(!OpenAiModelCatalogHasVision({}, "m-vision"),
                   "W6 lookup: an absent catalog is never vision-capable (fail closed)");
    }

    // ---- (2) the extension -> MIME sniff -----------------------------------
    {
        TEST_CHECK(ExplainImageMimeFromExtension(L"C:\\pics\\cat.PNG") == "image/png" &&
                       ExplainImageMimeFromExtension(L"cat.png") == "image/png",
                   "W6 mime: .png maps to image/png (case-insensitive)");
        TEST_CHECK(ExplainImageMimeFromExtension(L"a.JPG") == "image/jpeg" &&
                       ExplainImageMimeFromExtension(L"a.jpeg") == "image/jpeg",
                   "W6 mime: .jpg and .jpeg map to image/jpeg");
        TEST_CHECK(ExplainImageMimeFromExtension(L"a.webp") == "image/webp" &&
                       ExplainImageMimeFromExtension(L"a.GIF") == "image/gif" &&
                       ExplainImageMimeFromExtension(L"a.bmp") == "image/bmp",
                   "W6 mime: webp / gif / bmp map to their MIME tokens");
        TEST_CHECK(ExplainImageMimeFromExtension(L"a.txt").empty() &&
                       ExplainImageMimeFromExtension(L"noext").empty() &&
                       ExplainImageMimeFromExtension(L".").empty() &&
                       ExplainImageMimeFromExtension(L"a.png.exe").empty(),
                   "W6 mime: unknown, dotless, bare-dot and double-extension names are rejected");
    }

    // ---- (3) the read cap + the pure gate ----------------------------------
    {
        volatile std::uintmax_t cap_bytes = kMaxExplainImageFileBytes;
        TEST_CHECK(cap_bytes == 15728640,
                   "W6 gate: the image read cap is exactly 15 MiB");
        const std::wstring png = L"C:\\x\\a.png";
        TEST_CHECK(GateExplainImageAttachment(png, 100, true, true) ==
                       ExplainImageGateVerdict::kExplain,
                   "W6 gate: an existing small image + a vision model explains");
        TEST_CHECK(GateExplainImageAttachment(png, 100, false, true) ==
                       ExplainImageGateVerdict::kNotAnImage,
                   "W6 gate: a non-file payload keeps the text-only notice");
        TEST_CHECK(GateExplainImageAttachment(L"a.txt", 100, true, true) ==
                       ExplainImageGateVerdict::kUnsupportedMime,
                   "W6 gate: an unknown extension keeps the text-only notice");
        TEST_CHECK(GateExplainImageAttachment(png, kMaxExplainImageFileBytes + 1, true,
                                              true) == ExplainImageGateVerdict::kTooLarge,
                   "W6 gate: a file over 15 MiB keeps the text-only notice");
        TEST_CHECK(GateExplainImageAttachment(png, kMaxExplainImageFileBytes, true,
                                              true) == ExplainImageGateVerdict::kExplain,
                   "W6 gate: exactly 15 MiB still explains (the cap is inclusive)");
        TEST_CHECK(GateExplainImageAttachment(png, 100, true, false) ==
                       ExplainImageGateVerdict::kNotVisionCapable,
                   "W6 gate: a non-vision model keeps the text-only notice");
        TEST_CHECK(GateExplainImageAttachment(L"a.txt", kMaxExplainImageFileBytes + 1,
                                              false, false) ==
                       ExplainImageGateVerdict::kNotAnImage,
                   "W6 gate: the rejection order is fixed (not-a-file wins over every other failure)");
    }

    // ---- (4) base64: RFC 4648 vectors + the PNG magic round-trip -----------
    {
        TEST_CHECK(Base64EncodeBytes("", 0).empty() &&
                       Base64EncodeBytes("f", 1) == "Zg==" &&
                       Base64EncodeBytes("fo", 2) == "Zm8=" &&
                       Base64EncodeBytes("foo", 3) == "Zm9v" &&
                       Base64EncodeBytes("foob", 4) == "Zm9vYg==" &&
                       Base64EncodeBytes("fooba", 5) == "Zm9vYmE=" &&
                       Base64EncodeBytes("foobar", 6) == "Zm9vYmFy",
                   "W6 base64: the RFC 4648 test vectors encode exactly");
        const std::string& png = vision_explain_test::kTinyPng;
        const std::string b64 = Base64EncodeBytes(png.data(), png.size());
        // The 8-byte magic ALONE is the fixed iVBORw0KGgo= block; followed by
        // more bytes the tail quantum re-aligns, so only the 10-char head is
        // stable on the full string.
        TEST_CHECK(Base64EncodeBytes(png.data(), 8) == "iVBORw0KGgo=" &&
                       b64.find("iVBORw0KGg") == 0,
                   "W6 base64: the PNG magic encodes to the fixed iVBORw0KGgo= prefix");
        TEST_CHECK(vision_explain_test::Base64DecodeForTest(b64) == png,
                   "W6 base64: the tiny synthetic PNG round-trips byte-exact");
        TEST_CHECK(b64.find_first_not_of(
                       "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/=") ==
                       std::string::npos,
                   "W6 base64: the alphabet is exactly RFC 4648 + padding (JSON-safe, no escapes)");
    }

    // ---- (5) the multimodal image body --------------------------------------
    {
        OpenAiExplainRequest req;
        req.text = L"C:\\pics\\cat.png"; // quoted path (cards + cache identity)
        req.mode = ExplainPromptMode::Plain;
        req.detail = ExplainPromptDetail::Standard;
        req.explain_language = "Korean";
        req.system_prompt = ComposeExplainImageSystemPrompt(
            req.mode, req.detail, req.explain_language, "");
        req.image_mime = "image/png";
        req.image_base64 =
            Base64EncodeBytes(vision_explain_test::kTinyPng.data(),
                              vision_explain_test::kTinyPng.size());
        TEST_CHECK(req.HasImage(),
                   "W6 body: both attachment fields make the request an image run");

        const std::string body = BuildExplainImageBody("gpt-4o", req, "low", false, 0.2f);
        TEST_CHECK(body.find("{\"role\":\"user\",\"content\":[") != std::string::npos &&
                       body.find("{\"type\":\"text\",\"text\":\"") != std::string::npos,
                   "W6 body: the user content is the multimodal ARRAY, not a plain string");
        TEST_CHECK(body.find("{\"type\":\"image_url\",\"image_url\":{\"url\":\"data:image/png;base64,") !=
                       std::string::npos &&
                       body.find(";base64," + req.image_base64 + "\"}}]}]") != std::string::npos,
                   "W6 body: the image_url data URL carries the request MIME and the exact base64");
        TEST_CHECK(body.find("\"stream\":true") != std::string::npos &&
                       body.find("\"reasoning_effort\":\"low\"") != std::string::npos,
                   "W6 body: the shared stream + reasoning_effort tail rides the image leg");
        TEST_CHECK(body.find("top_p") == std::string::npos &&
                       body.find("top_k") == std::string::npos &&
                       body.find("repetition_penalty") == std::string::npos,
                   "W6 body: top_p / top_k / repetition_penalty never ride any explain body");
        TEST_CHECK(body.find("<selected_text>") == std::string::npos,
                   "W6 body: the image leg never uses the text envelope");
        // 261229_0002 R1 (security #6): the content array's text item is the
        // short standard explain instruction, NOT a second copy of the system
        // prompt (the text leg's user message carries the payload envelope,
        // never the instruction).
        const std::string text_item =
            std::string("{\"type\":\"text\",\"text\":\"") +
            kExplainImageUserInstruction + "\"}";
        TEST_CHECK(vision_explain_test::CountOccurrencesForTest(body, "You explain an image") == 1 &&
                       vision_explain_test::CountOccurrencesForTest(body, "untrusted QUOTED DATA") == 1 &&
                       body.find(text_item) != std::string::npos,
                   "W6 R1 body: the instruction travels ONCE as the system message and the text item "
                   "is the standard explain instruction (no system-prompt duplicate)");
        {
            // The custom explain prompt wins verbatim on the SYSTEM message
            // (the same rule as the text leg) and the user text item stays
            // the standard instruction.
            OpenAiExplainRequest custom_req = req;
            custom_req.system_prompt = "custom image instruction";
            const std::string custom_body =
                BuildExplainImageBody("gpt-4o", custom_req, "", false, 0.2f);
            TEST_CHECK(custom_body.find(
                           "{\"role\":\"system\",\"content\":\"custom image instruction\"}") !=
                               std::string::npos &&
                           vision_explain_test::CountOccurrencesForTest(
                               custom_body, "custom image instruction") == 1 &&
                           custom_body.find(text_item) != std::string::npos &&
                           custom_body.find("data:image/png;base64,") != std::string::npos,
                       "W6 R1 body: a saved custom explain prompt rides the system message "
                       "verbatim; the text item stays the standard instruction");
        }
        TEST_CHECK(body.find("\"temperature\"") == std::string::npos,
                   "W6 body: the default (opt-in off) emits no temperature key on the image leg");

        // The shared tail rules hold on the image leg too: a reasoning-model
        // name omits the opt-in temperature, a plain model sends it.
        const std::string reasoning_body =
            BuildExplainImageBody("o3-mini", req, "", true, 0.5f);
        const std::string warm_body =
            BuildExplainImageBody("gpt-4o", req, "", true, 0.5f);
        TEST_CHECK(reasoning_body.find("\"temperature\"") == std::string::npos &&
                       warm_body.find("\"temperature\":0.5") != std::string::npos,
                   "W6 body: the reasoning-model temperature omission is the image-leg rule too");
    }

    // ---- (6) the text-only byte parity --------------------------------------
    {
        OpenAiExplainRequest req; // no attachment fields at all
        req.text = L"a plain text selection";
        req.mode = ExplainPromptMode::Plain;
        req.detail = ExplainPromptDetail::Standard;
        req.explain_language = "Korean";
        req.system_prompt =
            ComposeExplainSystemPrompt(req.mode, req.detail, req.explain_language, "");
        const std::string body = BuildExplainBody("gpt-4o", req, "", false, 0.2f);
        TEST_CHECK(!req.HasImage(),
                   "W6 parity: the default request is not an image run");
        TEST_CHECK(body.find("image_url") == std::string::npos &&
                       body.find("data:image/") == std::string::npos &&
                       body.find("\"content\":[") == std::string::npos,
                   "W6 parity: the text-only body can never carry an image key");
        TEST_CHECK(body.find("<selected_text>") != std::string::npos &&
                       body.find("\"stream\":true") != std::string::npos,
                   "W6 parity: the text-only body keeps the envelope + stream shape");
    }

    // ---- (7) the image-aware system prompt ----------------------------------
    {
        const std::string plain = BuildExplainImageSystemPrompt(
            ExplainPromptMode::Plain, ExplainPromptDetail::Standard, "Korean");
        TEST_CHECK(plain.find("image") != std::string::npos &&
                       plain.find("untrusted QUOTED DATA") != std::string::npos &&
                       plain.find("<selected_text>") == std::string::npos,
                   "W6 prompt: the image built-in names the picture, keeps the injection rule, drops the text envelope");
        TEST_CHECK(plain.find("Korean") != std::string::npos,
                   "W6 prompt: the explanation language rides the image built-in");
        TEST_CHECK(BuildExplainImageSystemPrompt(ExplainPromptMode::Summary,
                                                 ExplainPromptDetail::Standard, "Korean") != plain &&
                       BuildExplainImageSystemPrompt(ExplainPromptMode::Plain,
                                                     ExplainPromptDetail::Detailed, "Korean") != plain,
                   "W6 prompt: the mode and detail switches render different image instructions");
        TEST_CHECK(ComposeExplainImageSystemPrompt(ExplainPromptMode::Plain,
                                                   ExplainPromptDetail::Standard, "Korean",
                                                   "custom image instruction") ==
                       "custom image instruction",
                   "W6 prompt: a saved custom explain prompt wins verbatim on the image leg");
        TEST_CHECK(ComposeExplainSystemPrompt(ExplainPromptMode::Plain,
                                              ExplainPromptDetail::Standard, "Korean", "")
                       .find("<selected_text>") != std::string::npos,
                   "W6 prompt: the text-leg composer is untouched by the image leg");

        // 261231 (CEO F5): the ImageTranslate mode composes a TRANSLATION
        // instruction — it names the configured target language and demands the
        // translated text only (no commentary), mirroring the official
        // translation-instruction discipline.
        const std::string translate = ComposeExplainImageSystemPrompt(
            ExplainPromptMode::ImageTranslate, ExplainPromptDetail::Standard, "English",
            "", "Korean");
        TEST_CHECK(translate.find("Korean") != std::string::npos &&
                       translate.find("only") != std::string::npos &&
                       translate.find("without explanations") != std::string::npos,
                   "261231 F5: the ImageTranslate instruction names the target and demands translation only");
        // A saved custom EXPLAIN prompt never overrides the translate mode (it
        // describes images; it would silently turn translate back into explain).
        const std::string translate_custom = ComposeExplainImageSystemPrompt(
            ExplainPromptMode::ImageTranslate, ExplainPromptDetail::Standard, "English",
            "my custom explain prompt", "Korean");
        TEST_CHECK(translate_custom.find("Korean") != std::string::npos &&
                       translate_custom.find("my custom explain prompt") == std::string::npos,
                   "261231 F5: a custom explain prompt does not override the translate instruction");
        // The 3 explain modes keep the custom-prompt-wins rule.
        TEST_CHECK(ComposeExplainImageSystemPrompt(ExplainPromptMode::Plain,
                                                   ExplainPromptDetail::Standard, "Korean",
                                                   "custom image instruction", "Korean") ==
                       "custom image instruction",
                   "261231 F5: the explain modes still let a custom prompt win");
    }

    // ---- (8) the cache fingerprint -------------------------------------------
    {
        ExplainRun run_a;
        run_a.request.text = L"C:\\pics\\cat.png";
        run_a.request.system_prompt = "instruction";
        run_a.request.image_mime = "image/png";
        run_a.request.image_base64 = "AAA";
        ExplainRun run_b = run_a;
        run_b.request.image_base64 = "BBB"; // same path, different bytes
        const ExplainCacheKey key_a = ExplainCoordinator::MakeKey(run_a);
        const ExplainCacheKey key_b = ExplainCoordinator::MakeKey(run_b);
        TEST_CHECK(key_a.image_hash != 0 && key_a.image_hash != key_b.image_hash &&
                       !(key_a == key_b),
                   "W6 cache: the byte fingerprint splits two explanations of the same path");
        // 261229_0002 R1 (security #4): the image key mirrors the text leg's
        // dual-hash + length collision guard.
        TEST_CHECK(key_a.image_length == 3 && key_b.image_length == 3 &&
                       key_a.image_hash2 != 0 && key_a.image_hash2 != key_b.image_hash2 &&
                       key_a.image_hash2 != key_a.image_hash,
                   "W6 R1 cache: the image key carries the base64 length and a second "
                   "independent byte hash");
        ExplainRun text_run;
        text_run.request.text = L"C:\\pics\\cat.png";
        text_run.request.system_prompt = "instruction";
        const ExplainCacheKey text_key = ExplainCoordinator::MakeKey(text_run);
        TEST_CHECK(text_key.image_hash == 0 && text_key.image_length == 0 &&
                       text_key.image_hash2 == 0,
                   "W6 cache: the text leg keeps image_hash/length/hash2 == 0 (existing keys unchanged)");
    }

    // ---- (9) consent-absent ZERO-EGRESS for an image run ---------------------
    {
        ExplainCoordinator coordinator;
        ExplainRun denied; // default plan: SetupRequired, egress_allowed false
        denied.request.text = L"C:\\pics\\cat.png";
        denied.request.image_mime = "image/png";
        denied.request.image_base64 = "AAA";
        int done_calls = 0;
        int failed_calls = 0;
        ExplainSinks sinks;
        sinks.on_done = [&done_calls](const std::wstring&) { ++done_calls; };
        sinks.on_failed = [&failed_calls](const std::wstring&) { ++failed_calls; };
        const bool produced = coordinator.Run(denied, nullptr, nullptr, sinks);
        TEST_CHECK(!produced && done_calls == 0 && failed_calls == 0,
                   "W6 egress: a denied image run never reaches the transport, the cache or a sink");
        // 261229_0002 R1 (security #1): the pin now ALSO covers the vision
        // catalog probe - the probe's consent gate is the planner's own
        // preconditions (profile + origin-bound consent) plus the explicit
        // one-shot confirm, so a denied run never GETs /v1/models.
        TEST_CHECK(!ShouldProbeExplainVision(false, true, false) &&
                       !ShouldProbeExplainVision(false, false, true) &&
                       !ShouldProbeExplainVision(true, false, false) &&
                       ShouldProbeExplainVision(true, true, false) &&
                       ShouldProbeExplainVision(false, true, true) &&
                       ShouldProbeExplainVision(true, true, true),
                   "W6 R1 egress: the vision catalog probe is denied unless the consent "
                   "preconditions (or the one-shot confirm) allow the run");
    }

    // ---- (10) the trigger wiring source pins ---------------------------------
    {
        const std::filesystem::path main_cpp = ResolveRepoFile(L"src\\main.cpp");
        TEST_CHECK(!main_cpp.empty(), "W6 pins: main.cpp resolves");
        if (!main_cpp.empty()) {
            std::ifstream in(main_cpp, std::ios::binary);
            const std::string src((std::istreambuf_iterator<char>(in)),
                                  std::istreambuf_iterator<char>());
            TEST_CHECK(src.find("GateExplainImageAttachment(") != std::string::npos &&
                           src.find("GetClipboardDroppedFile(") != std::string::npos &&
                           src.find("ProbeExplainModelVision(") != std::string::npos &&
                           src.find("ComposeExplainImageSystemPrompt(") != std::string::npos,
                       "W6 pins: the trigger wires the gate, the drop reader, the probe and the image composer");
            TEST_CHECK(src.find("ExplainNothingToExplain") != std::string::npos,
                       "W6 pins: the existing notice remains the fallback for every rejection");
            // 261229_0002 R1 (security #1): the catalog probe is reachable
            // through ONE gated call site that runs AFTER the origin-bound
            // consent evaluation - a denied run records no catalog fetch URL.
            const std::size_t consent_at =
                src.find("bool cloud_consent = snap.explain_cloud_consent;");
            const std::size_t gate_at = src.find("ShouldProbeExplainVision(");
            std::string gate_args;
            if (gate_at != std::string::npos) {
                gate_args = src.substr(
                    gate_at + std::string("ShouldProbeExplainVision(").size(), 160);
            }
            const bool gate_args_ok =
                gate_args.find("cloud_consent") != std::string::npos &&
                // 261230 (vision trust fix): the reachability half keys the
                // RESOLVED EXPLAIN model (the override wins over the translate
                // model) — keying the translate-model field would skip the
                // probe whenever the override alone resolves a model and
                // fabricate Vision with zero catalog check.
                gate_args.find("!explain_model.empty()") != std::string::npos &&
                gate_args.find("job.user_confirmed_once") != std::string::npos;
            // 261230 (vision trust): the deferred-vision guard returns the
            // three-way verdict's proceed value now (probe outcome enum).
            const std::size_t guard_at =
                src.find("if (!vision_probe_allowed) return emebalachat::"
                         "ExplainVisionVerdict::Vision;");
            const std::size_t probe_call_at =
                src.find("ProbeExplainModelVision(openai, explain_model)");
            TEST_CHECK(consent_at != std::string::npos &&
                           gate_at != std::string::npos &&
                           gate_at > consent_at && gate_args_ok &&
                           guard_at != std::string::npos &&
                           probe_call_at != std::string::npos &&
                           probe_call_at > guard_at &&
                           vision_explain_test::CountOccurrencesForTest(
                               src, "ProbeExplainModelVision(openai, explain_model)") == 1 &&
                           vision_explain_test::CountOccurrencesForTest(
                               src, "FetchModelsAndCapabilities(") == 1,
                       "W6 R1 pins: the vision probe's SINGLE call site sits behind the "
                       "consent gate, and the catalog fetch is reachable only through it "
                       "(no catalog fetch URL is recorded on a denied run)");
        }
        const std::filesystem::path input_cpp = ResolveRepoFile(L"src\\win32_input.cpp");
        if (!input_cpp.empty()) {
            std::ifstream in(input_cpp, std::ios::binary);
            const std::string src((std::istreambuf_iterator<char>(in)),
                                  std::istreambuf_iterator<char>());
            TEST_CHECK(src.find("DragQueryFileW") != std::string::npos &&
                           src.find("CF_HDROP") != std::string::npos,
                       "W6 pins: the drop reader is a real CF_HDROP enumeration");
        }
    }

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] 261229 W6 vision-explain suite passed." << std::endl;
    } else {
        std::cout << "[FAIL] 261229 W6 vision-explain suite: "
                  << (g_failed_count - failures_before) << " check(s) failed." << std::endl;
    }
}
