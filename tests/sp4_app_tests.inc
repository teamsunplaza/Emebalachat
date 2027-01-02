// ===========================================================================
// 261203_0001 SP-4c: the app-side local/user_gguf system-prompt bridge.
//
// Covered:
//   (1) ResolveLocalRequestSystemPrompt: scope -> common -> builtin/no-system,
//       Custom per-request {source}/{target} rendering, Empty/Builtin/Inherit
//       omission, and the Custom-nonempty signal used by the client gate.
//   (2) TranslationManager state publication and the short-lock request
//       snapshot: all three scopes move together and never block a request.
//   (3) all three TryTranslate sites carry the same request-rendered prompt,
//       including the coordinator sink and the transient retry.
//   (4) Google's call is unchanged and the prompt is resolved only after the
//       route selects the local serving leg.
//   (5) the current SP-4a client remains the sole peer-capability authority:
//       nonempty + system_prompt_v1 -> optional member, otherwise no member;
//       absent/empty keeps the frozen frame bytes.
//
// No network, UI, or child processes: pure behavior + source pins through the
// house ResolveRepoFile seam.
// ===========================================================================

namespace sp4_app_tests {

namespace {

bool Sp4cReadRepoFile(const std::wstring& rel, std::string& out) {
    out.clear();
    const std::filesystem::path path = ResolveRepoFile(rel);
    if (path.empty()) return false;
    std::ifstream in(path, std::ios::binary);
    if (!in) return false;
    out.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    return true;
}

std::size_t Sp4cCount(const std::string& haystack, const std::string& needle) {
    if (needle.empty()) return 0;
    std::size_t count = 0;
    for (std::size_t at = haystack.find(needle); at != std::string::npos;
         at = haystack.find(needle, at + needle.size())) {
        ++count;
    }
    return count;
}

bool Sp4cFunctionSpan(const std::string& src, const std::string& signature,
                      std::size_t& begin, std::size_t& end) {
    const std::size_t sig = src.find(signature);
    if (sig == std::string::npos) return false;
    const std::size_t open = src.find('{', sig + signature.size());
    if (open == std::string::npos) return false;
    int depth = 0;
    for (std::size_t i = open; i < src.size(); ++i) {
        const char c = src[i];
        if (c == '/' && i + 1 < src.size() && src[i + 1] == '/') {
            const std::size_t nl = src.find('\n', i);
            if (nl == std::string::npos) return false;
            i = nl;
            continue;
        }
        if (c == '/' && i + 1 < src.size() && src[i + 1] == '*') {
            const std::size_t close = src.find("*/", i + 2);
            if (close == std::string::npos) return false;
            i = close + 1;
            continue;
        }
        if (c == '"' || c == '\'') {
            const char quote = c;
            ++i;
            while (i < src.size() && src[i] != quote) {
                if (src[i] == '\\') ++i;
                ++i;
            }
            if (i >= src.size()) return false;
            continue;
        }
        if (c == '{') {
            ++depth;
        } else if (c == '}') {
            --depth;
            if (depth == 0) {
                begin = open;
                end = i + 1;
                return true;
            }
        }
    }
    return false;
}

SystemPromptScopeState Sp4cState(SystemPromptMode mode, std::string text = {}) {
    SystemPromptScopeState state;
    state.mode = mode;
    state.text = std::move(text);
    state.touched = mode != SystemPromptMode::Inherit;
    return state;
}

} // namespace

void TestSp4App() {
    std::cout << "\n=== SP-4c App System Prompt Bridge Tests ===" << std::endl;
    const int failures_before = g_failed_count;
    const int checks_before = g_test_count;

    // ---- (1) resolution and per-request rendering -------------------------
    {
        SystemPromptScopeState resolved;
        bool custom_nonempty = true;
        ResolveLocalRequestSystemPrompt({}, {}, "ko", "en", resolved, custom_nonempty);
        TEST_CHECK(resolved.mode == SystemPromptMode::Inherit && resolved.text.empty() &&
                       !custom_nonempty,
                   "SP-4c: all-inherit resolves to no system prompt");

        ResolveLocalRequestSystemPrompt(
            Sp4cState(SystemPromptMode::Custom, "scope {source} -> {target}"), {},
            "ko", "en", resolved, custom_nonempty);
        TEST_CHECK(resolved.mode == SystemPromptMode::Custom && custom_nonempty &&
                       resolved.text == "scope Korean -> English",
                   "SP-4c: route scope wins and placeholders render for this request");

        ResolveLocalRequestSystemPrompt(
            {}, Sp4cState(SystemPromptMode::Custom, "common {source}/{target}"),
            "auto", "ja", resolved, custom_nonempty);
        TEST_CHECK(resolved.text == "common Auto Detect/Japanese" && custom_nonempty,
                   "SP-4c: inherited common prompt renders AUTO source through the registry");

        ResolveLocalRequestSystemPrompt(
            Sp4cState(SystemPromptMode::Custom, "scope"),
            Sp4cState(SystemPromptMode::Custom, "common"), "ko", "en", resolved,
            custom_nonempty);
        TEST_CHECK(resolved.text == "scope" && custom_nonempty,
                   "SP-4c: route scope takes precedence over common");

        ResolveLocalRequestSystemPrompt(
            Sp4cState(SystemPromptMode::Empty),
            Sp4cState(SystemPromptMode::Custom, "must not leak"), "ko", "en", resolved,
            custom_nonempty);
        TEST_CHECK(resolved.mode == SystemPromptMode::Inherit && resolved.text.empty() &&
                       !custom_nonempty,
                   "SP-4c: explicit Empty blocks the inherited common prompt");

        ResolveLocalRequestSystemPrompt(
            Sp4cState(SystemPromptMode::Builtin),
            Sp4cState(SystemPromptMode::Custom, "must not leak"), "ko", "en", resolved,
            custom_nonempty);
        TEST_CHECK(resolved.mode == SystemPromptMode::Inherit && resolved.text.empty() &&
                       !custom_nonempty,
                   "SP-4c: explicit Builtin blocks common and selects no system message");

        ResolveLocalRequestSystemPrompt(
            Sp4cState(SystemPromptMode::Custom, "same {target}"),
            Sp4cState(SystemPromptMode::Custom, "same {target}"), "ko", "en", resolved,
            custom_nonempty);
        TEST_CHECK(resolved.text == "same English",
                   "SP-4c: the stored template is not mutated by a request render");

        ResolveLocalRequestSystemPrompt(
            Sp4cState(SystemPromptMode::Custom, "line1\n\"literal\" {source}"), {},
            "unknown-language", "en", resolved, custom_nonempty);
        TEST_CHECK(custom_nonempty && resolved.text == "line1\n\"literal\" Auto Detect",
                   "SP-4c: unknown source normalizes to AUTO and literal characters survive rendering");

        const SystemPromptScopeState custom = Sp4cState(SystemPromptMode::Custom, "x");
        const SystemPromptScopeState custom_copy = custom;
        ResolveLocalRequestSystemPrompt(custom, {}, "ko", "en", resolved, custom_nonempty);
        TEST_CHECK(custom_copy.text == "x" && custom_copy.mode == SystemPromptMode::Custom,
                   "SP-4c: resolution copies the scope instead of mutating stored state");
    }

    std::string engine_hpp;
    std::string engine_cpp;
    std::string main_cpp;
    std::string client_cpp;
    const bool have_sources = Sp4cReadRepoFile(L"src\\engine.hpp", engine_hpp) &&
                              Sp4cReadRepoFile(L"src\\engine.cpp", engine_cpp) &&
                              Sp4cReadRepoFile(L"src\\main.cpp", main_cpp) &&
                              Sp4cReadRepoFile(L"src\\engine_host_client.cpp", client_cpp);
    TEST_CHECK(have_sources, "SP-4c: app and engine-client sources resolve");

    if (have_sources) {
        // ---- (2) atomic state publication and request snapshot -----------
        std::size_t begin = 0;
        std::size_t end = 0;
        const bool have_setter = Sp4cFunctionSpan(
            engine_cpp, "void TranslationManager::SetLocalSystemPrompts(", begin, end);
        const std::string setter = have_setter ? engine_cpp.substr(begin, end - begin) : "";
        TEST_CHECK(have_setter && Sp4cCount(setter, "std::lock_guard<std::mutex> lock(mutex_);") == 1 &&
                       Sp4cCount(setter, "common_system_prompt_ = common;") == 1 &&
                       Sp4cCount(setter, "local_system_prompt_ = local;") == 1 &&
                       Sp4cCount(setter, "user_gguf_system_prompt_ = user_gguf;") == 1,
                   "SP-4c: one locked setter publishes all three prompt scopes");

        std::string translate;
        {
            const std::size_t translate_begin = engine_cpp.find("std::wstring TranslationManager::Translate(\n");
            const std::size_t body_begin = translate_begin == std::string::npos
                                               ? std::string::npos
                                               : engine_cpp.find("auto set_status =", translate_begin);
            const std::size_t body_open = body_begin == std::string::npos
                                              ? std::string::npos
                                              : engine_cpp.find('{', engine_cpp.find('(', body_begin) + 1);
            const std::size_t body_close = body_open == std::string::npos
                                               ? std::string::npos
                                               : engine_cpp.find("\n    };\n", body_open);
            if (body_close != std::string::npos) {
                translate = engine_cpp.substr(body_close, engine_cpp.size() - body_close);
            }
        }
        const bool have_translate = !translate.empty();
        TEST_CHECK(have_translate &&
                       translate.find("common_system_prompt = common_system_prompt_;") <
                           translate.find("legacy_model_path = model_path_;") &&
                       translate.find("local_system_prompt = local_system_prompt_;") <
                           translate.find("legacy_model_path = model_path_;") &&
                       translate.find("user_gguf_system_prompt = user_gguf_system_prompt_;") <
                           translate.find("legacy_model_path = model_path_;") &&
                       Sp4cCount(translate, "std::lock_guard<std::mutex> lock(mutex_);") == 1,
                   "SP-4c: the request snapshot copies all three scopes under the state lock");
        TEST_CHECK(have_translate && Sp4cCount(translate, "if (served_engine == EngineType::LocalLlama)") == 1 &&
                       translate.find("if (served_engine == EngineType::LocalLlama)") <
                           translate.find("ResolveLocalRequestSystemPrompt(") &&
                       translate.find("user_gguf_route ? user_gguf_system_prompt : local_system_prompt") !=
                           std::string::npos,
                   "SP-4c: only the routed local leg selects and renders a prompt");
        TEST_CHECK(have_translate &&
                       translate.find("GoogleTranslate::Translate(text, src_code_or_name, tgt_code_or_name, req_ctx);") !=
                           std::string::npos &&
                       Sp4cCount(translate, "GoogleTranslate::Translate(") == 1,
                   "SP-4c: Google keeps its original call and the prompt stays in the local leg");

        // ---- (3) all three pipe sites carry the same rendered text -------
        // 261231 A4: the resolved prompt now rides the TryTranslate
        // custom_prompt argument (14th), and the system argument is passed
        // empty — the chat app emits only TranslateMsg.custom_prompt.
        const std::string single_attempt =
            "&host_error_detail, /*system_prompt=*/{}, system_prompt)) {";
        const std::string frame_attempt =
            "system_prompt.mode == SystemPromptMode::Custom ? std::string_view(system_prompt.text)";
        TEST_CHECK(Sp4cCount(engine_cpp, "engine_host::TryTranslate(") == 3 &&
                       Sp4cCount(engine_cpp, single_attempt) == 2 &&
                       Sp4cCount(engine_cpp, frame_attempt) == 1,
                   "SP-4c: single request, retry, and coordinator sink all pass the rendered prompt");
        TEST_CHECK(Sp4cCount(engine_cpp,
                             "preferred, req_ctx, context_fragment, request_system_prompt);") == 1,
                   "SP-4c: the coordinator receives the request's resolved prompt");
        TEST_CHECK(Sp4cCount(engine_cpp,
                             "RenderSystemPromptPlaceholders(out_system.text, src_code_or_name, tgt_code_or_name)") == 1,
                   "SP-4c: placeholders render once per request, not per frame or retry");

        // ---- (4) startup and live-apply bridges --------------------------
        const std::string bridge =
            "void ApplyLocalSystemPromptBridge(AppConfig& config,";
        TEST_CHECK(Sp4cCount(main_cpp, bridge) == 1 &&
                       Sp4cCount(main_cpp, "ApplyLocalSystemPromptBridge(config, engine);") == 4 &&
                       Sp4cCount(main_cpp,
                                 "engine.SetLocalSystemPrompts(config.common_system_prompt, config.local_prompt,") == 1,
                   "SP-4c: startup, hub apply, and SP1-02 reset publish the three persisted scopes");
        TEST_CHECK(Sp4cCount(engine_hpp,
                             "std::string_view system_prompt = {});") == 1,
                   "SP-4c: the consumer TryTranslate declaration owns the default empty prompt");

        // ---- (5) current SP-4a capability/byte-identity authority ---------
        const std::string gate =
            "if (!system_prompt.empty() && g_session.supports_system_prompt_v1) {";
        const std::string emission =
            "req += \",\\\"system\\\":\\\"\" + escaped_system + \"\\\"\";";
        TEST_CHECK(Sp4cCount(client_cpp, gate) == 1 && Sp4cCount(client_cpp, emission) == 1,
                   "SP-4c: the current client emits system only for nonempty + advertised capability");
        const bool have_client_translate = Sp4cFunctionSpan(
            client_cpp, "bool TryTranslate(const EngineHostClientIdentity& identity,", begin, end);
        const std::string client_translate =
            have_client_translate ? client_cpp.substr(begin, end - begin) : "";
        TEST_CHECK(have_client_translate &&
                       client_translate.find(gate) < client_translate.find(emission) &&
                       client_translate.find("req += \"}\";") > client_translate.find(emission),
                   "SP-4c: unsupported custom prompts keep the frozen frame and absent/empty add no bytes");

        // ---- (6) SP1-07: rendered-prompt bound — honest refusal, no truncation
        //
        // The overflow is REAL: {source}/{target} expansion happens after the
        // 16 KiB store cap, so a template the config accepted can render past
        // the wire bound the receiving parsers would otherwise silently
        // truncate. The gate REFUSES instead — behavior below pins the premise,
        // the source pins prove both seams refuse with the same honest tokens.
        {
            std::string template_text;
            while (template_text.size() < kMaxSystemPromptConfigBytes - 64) {
                template_text += "{source} ";
            }
            SystemPromptScopeState resolved;
            bool custom_nonempty = false;
            ResolveLocalRequestSystemPrompt(
                Sp4cState(SystemPromptMode::Custom, template_text), {}, "zh-TW", "en",
                resolved, custom_nonempty);
            TEST_CHECK(custom_nonempty &&
                           resolved.text.size() > kMaxSystemPromptConfigBytes,
                       "SP1-07: placeholder expansion can exceed the 16 KiB rendered bound "
                       "(the request-construction gate's premise)");
            TEST_CHECK(enginehost::IsWellFormedUtf8(resolved.text),
                       "SP1-07: the rendered overflow is still well-formed UTF-8 (the "
                       "refusal is about the bound, never about silent corruption)");
            TEST_CHECK(!enginehost::IsWellFormedUtf8(std::string("a\xC0\x80", 3)),
                       "SP1-07: the wire well-formedness authority rejects an "
                       "overlong/undecodable render (the gate's second condition)");
        }
        TEST_CHECK(Sp4cCount(engine_cpp,
                             "system_prompt_over_cap (shorten the system prompt in Settings)") == 1 &&
                       Sp4cCount(engine_cpp, "system_prompt_invalid_utf8 (the system prompt is "
                                             "not valid UTF-8 text)") == 1 &&
                       Sp4cCount(engine_cpp, "kMaxSystemPromptConfigBytes") == 2 &&
                       Sp4cCount(engine_cpp, "enginehost::IsWellFormedUtf8(system_prompt)") == 1,
                   "SP1-07: the local request seam refuses over-cap/malformed renders with the "
                   "honest tokens (bound + wire well-formedness, one authority each)");
        TEST_CHECK(translate.find("rendered system prompt refused") != std::string::npos &&
                       translate.find("rendered system prompt refused") <
                           translate.find("engine_host::TryTranslate(") &&
                       translate.find("rendered system prompt refused") <
                           translate.find("GoogleTranslate::Translate(") &&
                       Sp4cCount(translate, "set_status(TranslationStatus::EngineFailed);") >= 1,
                   "SP1-07: the local refusal is a pre-flight gate — before the pipe request "
                   "and before every cloud seam — and reports the honest EngineFailed status");
        TEST_CHECK(engine_cpp.find("rendered system prompt refused") != std::string::npos &&
                       engine_cpp.find("BoundedUtf8Prefix(") == std::string::npos &&
                       engine_cpp.find("CapOpenAiConfigField(") == std::string::npos &&
                       engine_cpp.find("WireSystemPrompt(") == std::string::npos,
                   "SP1-07: the local leg never truncates a rendered prompt (no cap/prefix "
                   "helper is reachable from the refusal path)");
        {
            std::string openai_cpp;
            TEST_CHECK(Sp4cReadRepoFile(L"src\\openai_compatible_client.cpp", openai_cpp),
                       "SP1-07: the OpenAI client source resolves");
            TEST_CHECK(Sp4cCount(openai_cpp,
                                 "system_prompt_over_cap (shorten the system prompt in Settings)") == 1 &&
                           Sp4cCount(openai_cpp, "system_prompt_invalid_utf8 (the system prompt is "
                                                 "not valid UTF-8 text)") == 1 &&
                           Sp4cCount(openai_cpp, "kMaxSystemPromptConfigBytes") == 2 &&
                           Sp4cCount(openai_cpp, "enginehost::IsWellFormedUtf8(system)") == 1,
                       "SP1-07: the OpenAI request-construction seam refuses with the SAME honest "
                       "tokens as the local leg (one wording per condition across both routes)");
            const std::size_t resolve_at =
                openai_cpp.find("ResolveOpenAiRequestSystemPrompt(");
            const std::size_t gate_at = openai_cpp.find("rendered system prompt refused");
            const std::string before_gate =
                (resolve_at != std::string::npos && gate_at != std::string::npos && gate_at > resolve_at)
                    ? openai_cpp.substr(resolve_at, gate_at - resolve_at)
                    : std::string();
            TEST_CHECK(!before_gate.empty() &&
                           before_gate.find("WinHttpOpenRequest(") == std::string::npos &&
                           before_gate.find("SplitTextIntoTranslationChunks(") == std::string::npos,
                       "SP1-07: the OpenAI refusal fires at request construction — after the "
                       "render and before chunking or any WinHTTP request");
            TEST_CHECK(openai_cpp.find("rendered system prompt refused") != std::string::npos &&
                           openai_cpp.find("BoundedUtf8Prefix(") == std::string::npos &&
                           openai_cpp.find("CapOpenAiConfigField(") == std::string::npos,
                       "SP1-07: the OpenAI leg never truncates a rendered prompt either");
        }
        {
            // Real local-path call through TranslationManager: the refusal is a
            // PRE-FLIGHT gate, so a strict-local request with an over-cap render
            // reports EngineFailed + the honest cause WITHOUT touching the pipe.
            // The engine-host test seam pins the "host present" precondition on
            // every machine (the exe override points at this test binary) and
            // disables spawn, so a hypothetical gate miss would fail the request
            // instead of launching a real host; the paths are restored on exit.
            wchar_t self_exe[MAX_PATH] = {0};
            ::GetModuleFileNameW(nullptr, self_exe, MAX_PATH);
            engine_host::SetPathsForTesting(
                L"\\\\.\\pipe\\emebala-engine-sp1rc-unused", L"", self_exe);
            EngineHostConfig host_cfg;
            host_cfg.spawn = false;
            TranslationManager mgr(EngineType::LocalLlama, "");
            mgr.SetEngineHostConfig(host_cfg);
            // Over the cap WITHOUT placeholders: the render cannot shrink it
            // back under the bound for any language pair (the {source}/{target}
            // expansion premise is pinned separately above).
            SystemPromptScopeState local = Sp4cState(
                SystemPromptMode::Custom,
                std::string(kMaxSystemPromptConfigBytes + 1, 'x'));
            mgr.SetLocalSystemPrompts({}, local, {});
            TranslationStatus st = TranslationStatus::Ok;
            std::string detail;
            TranslationTaskContext ctx;
            ctx.out_error_detail = &detail;
            const std::wstring res = mgr.Translate(L"hello", "KO", "EN", &st, ctx);
            TEST_CHECK(res.empty() && st == TranslationStatus::EngineFailed &&
                           detail.find("system_prompt_over_cap") != std::string::npos,
                       "SP1-07: a real strict-local Translate REFUSES the over-cap rendered "
                       "prompt with the honest status and cause, before any pipe I/O");
            // The malformed half, under the cap, through the same live seam.
            SystemPromptScopeState bad = Sp4cState(SystemPromptMode::Custom,
                                                   std::string("bad\xC0\x80", 5));
            mgr.SetLocalSystemPrompts({}, bad, {});
            st = TranslationStatus::Ok;
            detail.clear();
            const std::wstring res_bad = mgr.Translate(L"hello", "KO", "EN", &st, ctx);
            TEST_CHECK(res_bad.empty() && st == TranslationStatus::EngineFailed &&
                           detail.find("system_prompt_invalid_utf8") != std::string::npos,
                       "SP1-07: an undecodable rendered prompt is refused too — no "
                       "malformed UTF-8 ever reaches the wire");
            engine_host::SetPathsForTesting(nullptr, nullptr, nullptr);
        }

        // ---- (7) SP1-09: legacy/no-capability host disclosure --------------
        //
        // The SP-4a client stays the sole emission authority (section (5)):
        // this is the user-visible honest notice that the prompt will not be
        // applied, keyed on the deployed orchestrator record.
        // 270101 W1R-DRIFT-03: the probe no longer decides on a bare version
        // floor. RecordedEngineHasCustomPromptV1 proves the capability from the
        // record's OWN custom_prompt_v1 advertisement, or the .r23+ stamped
        // revision, or a base version strictly newer than 0.10.14; a bare
        // 0.10.14.r22 stays in the not-confirmed arm.
        TEST_CHECK(Sp4cCount(main_cpp, "EngineVersionAtLeast(out.recorded, 0, 10, 14)") == 0 &&
                       Sp4cCount(main_cpp, "bool RecordedEngineHasCustomPromptV1(") == 1 &&
                       Sp4cCount(main_cpp,
                                 "bool OrchestratorRecordAdvertisesCustomPromptV1(") == 1 &&
                       Sp4cCount(main_cpp,
                                 "out.supports = RecordedEngineHasCustomPromptV1("
                                 "out.recorded, *entry);") == 1 &&
                       Sp4cCount(main_cpp,
                                 "engine_host_components::LoadDefaultComponents()") == 1 &&
                       Sp4cCount(main_cpp, "Find(\"orchestrator\")") == 1,
                   "SP1-09: the deployed orchestrator record feeds the custom_prompt_v1 "
                   "capability resolver (no version-floor-only probe remains)");
        {
            std::size_t b = 0;
            std::size_t e = 0;
            const bool have_cap = Sp4cFunctionSpan(
                main_cpp, "bool RecordedEngineHasCustomPromptV1(", b, e);
            const std::string cap = have_cap ? main_cpp.substr(b, e - b) : "";
            TEST_CHECK(have_cap && cap.find("recorded.rfind(\".r\")") != std::string::npos &&
                           cap.find("revision >= 23 || "
                                    "OrchestratorRecordAdvertisesCustomPromptV1(entry)") !=
                               std::string::npos,
                       "SP1-09: the 0.10.14 floor is confirmed ONLY by the .r23+ revision "
                       "or the record's custom_prompt_v1 token (the version alone never "
                       "decides)");
        }
        TEST_CHECK(Sp4cCount(main_cpp,
                             "if (recorded[i] < '0' || recorded[i] > '9') break;") == 2 &&
                       Sp4cCount(main_cpp, "if (have != want[k]) return have > want[k];") == 1,
                   "SP1-09: the version probes compare NUMERIC segments and stop at a "
                   "non-numeric one (0.10.9 < 0.10.12, and \"0.10.12.r21\" is 0.10.12; "
                   "the W1R-DRIFT-03 revision parser reuses the same digit-run idiom, "
                   "hence the count of 2)");
        {
            std::size_t b = 0;
            std::size_t e = 0;
            const bool have_bridge = Sp4cFunctionSpan(
                main_cpp, "void ApplyLocalSystemPromptBridge(AppConfig& config,", b, e);
            const std::string bridge_body = have_bridge ? main_cpp.substr(b, e - b) : "";
            TEST_CHECK(have_bridge &&
                           bridge_body.find("MaybeWarnLocalSystemPromptUnsupported(config);") !=
                               std::string::npos,
                       "SP1-09: every bridge publish (startup load, hub apply/save, reset) "
                       "runs the disclosure — no silent success");
            const bool have_warn = Sp4cFunctionSpan(
                main_cpp, "void MaybeWarnLocalSystemPromptUnsupported(const AppConfig& config)",
                b, e);
            const std::string warn = have_warn ? main_cpp.substr(b, e - b) : "";
            TEST_CHECK(have_warn &&
                           warn.find("StringId::SystemPromptHostUnsupported") != std::string::npos &&
                           warn.find("ShowMessageThreadSafe(") != std::string::npos &&
                           warn.find("notice_shown") != std::string::npos,
                       "SP1-09: a once-per-session tooltip notice on the existing hint seam, "
                       "worded by the i18n string");
            TEST_CHECK(have_warn &&
                           warn.find("engine_type != \"local\" && engine_type != \"user_gguf\"") !=
                               std::string::npos &&
                           warn.find("SystemPromptMode::Custom") != std::string::npos &&
                           warn.find("if (probe.supports) return;") != std::string::npos,
                       "SP1-09: only local-capable routes with a non-empty Custom prompt warn, "
                       "and a confirmed-capable host stays silent");
            TEST_CHECK(have_warn && warn.find("recorded_len=") != std::string::npos &&
                           warn.find("supports=") != std::string::npos &&
                           Sp4cCount(warn, "DIAG_F(") == 2,
                       "SP1-09: the DIAG is shape-only (version length + verdict on two fixed "
                       "lines, never prompt content)");
        }
        {
            const UiLocale initial = I18n::GetCurrentLocale();
            I18n::SetLocale(UiLocale::English);
            const std::wstring en = I18n::Get(StringId::SystemPromptHostUnsupported);
            I18n::SetLocale(UiLocale::Korean);
            const std::wstring ko = I18n::Get(StringId::SystemPromptHostUnsupported);
            I18n::SetLocale(initial);
            TEST_CHECK(!en.empty() && en.find(L"0.10.14") != std::wstring::npos &&
                           !ko.empty() && ko.find(L"0.10.14") != std::wstring::npos,
                       "SP1-09: the notice body is authored in EN/KO and names the 0.10.14 "
                       "requirement (the disclosure is honest in both authored locales)");
        }
    }

    std::cout << "SP-4c checks: " << (g_test_count - checks_before)
              << ", failures: " << (g_failed_count - failures_before) << std::endl;
}

} // namespace sp4_app_tests
