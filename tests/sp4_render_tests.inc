// ===========================================================================
// 261203_0001 SP-4b (Option 2 system prompt, architect-report-system-prompt
// §5 SP-4): the HOST advertisement + forwarding, the WORKER relay, and the
// rung-1 OFFICIAL system-turn rendering in translation_common.
//
// Sequencing (per coder-report-sp4a-wire.md §8): SP-4a added the OPTIONAL
// `system` wire member WITHOUT a host advertisement, so every client correctly
// dropped it. This unit is the other half of that contract: the host now
// advertises kCapabilitySystemPromptV1 (gated on HAVE_LLAMA_CPP — the worker
// target exists exactly when llama does, so the capability can never be
// advertised by a host whose worker path cannot honor it), forwards
// TranslateMsg.system into EVERY wp::JobMsg creation (v1 + v2 dispatch), the
// worker relays job.system verbatim into LocalInferenceEngine::Translate, and
// Translate prepends llama_chat_message{"system", …} ahead of the user turn
// through llama_chat_apply_template on the rung-1 chat form ONLY.
//
// Covered:
//   (1) emebalachat::PrepareRung1SystemTurn — the ONE system-turn authority:
//       empty/absent -> "" (the frozen no-system prompt), the SEC-B2
//       control-token scrub (a crafted prompt can never spell a role marker),
//       scrub-to-empty -> "" (never an empty-content system block), UTF-8
//       round trip byte-identity for plain/CJK payloads.
//   (2) translation_common.hpp — the defaulted std::string_view system_prompt
//       trailing parameter (every existing caller keeps the frozen bytes).
//   (3) translation_common.cpp — exactly ONE resolution site per Translate
//       call; the two-message llama_chat_apply_template array on BOTH chat
//       arms (model template + built-in ChatML wrap); the historical
//       ONE-message arms preserved byte-for-byte; the vendored-jinja rung
//       THREADS the turn through JinjaChatTemplateRenderArgs.system_content
//       (261203_0001 SP1-03 full threading, no waiver — F-03) as the
//       messages-array {role:"system"} entry; the rung-1 completion form and
//       the rung-2 completion retry INTENTIONALLY carry no system turn (a raw
//       completion prompt has no optional system slot) with shape-only DIAG
//       records (054 / 056); the rung-2 completion retry keeps its frozen
//       shape.
//   (3b) jinja_chat_render.hpp/.cpp — the render-arg threading vehicle
//       (JinjaChatTemplateRenderArgs.system_content; empty/absent = the
//       frozen single-user-message array, byte-identical).
//   (4) ggml_translate_worker.cpp — job.system forwarded verbatim (the wire
//       already applied WireSystemPrompt; there is no second truncation rule).
//   (5) host_main.cpp — the capability advertisement exactly once, inside the
//       HAVE_LLAMA_CPP arm of the v1 welcome; jm.system relayed at BOTH
//       dispatch sites (v1 job queue + v2 scheduler item); the OPTIONAL member
//       captured at BOTH parse sites. The frozen v2 welcome capabilities
//       string stays untouched (no client sends `system` over the v2 session;
//       SP-4c rides the v1 one-shot TryTranslate).
//   (6) the byte-identity cross-check — empty/absent system at EVERY layer
//       (builder omission, host relay of "", worker forward of "", scrub of
//       "") reproduces the pre-SP-4 prompt and frame bytes.
//
// Zero network, zero child processes: pure helper + source pins (the house
// ResolveRepoFile seam reads the engine sources verbatim).
// ===========================================================================

namespace sp4_render_tests {

namespace {

namespace eh = emebalachat::enginehost;
namespace wp = emebalachat::workerproto;

bool Sp4bReadRepoFile(const std::wstring& rel, std::string& out) {
    out.clear();
    const std::filesystem::path path = ResolveRepoFile(rel);
    if (path.empty()) return false;
    std::ifstream in(path, std::ios::binary);
    if (!in) return false;
    out.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    return true;
}

std::size_t Sp4bCount(const std::string& haystack, const std::string& needle) {
    if (needle.empty()) return 0;
    std::size_t n = 0;
    for (std::size_t at = haystack.find(needle); at != std::string::npos;
         at = haystack.find(needle, at + needle.size())) {
        ++n;
    }
    return n;
}

// [begin, end) of the first definition whose signature prefix matches, braces
// balanced and literals/comments stepped over (the 261123 CtxFixFunctionSpan
// idiom reused by sp4_wire_tests) — "inside this function" as a real claim.
bool Sp4bFunctionSpan(const std::string& src, const std::string& signature,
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

} // namespace

void TestSp4Render() {
    std::cout << "\n=== SP-4b System Prompt Render Tests ===" << std::endl;
    const int failures_before = g_failed_count;

    // ---- (1) PrepareRung1SystemTurn: the ONE system-turn authority --------
    const std::vector<std::wstring> no_tokens;
    const std::vector<std::wstring> chatml_markers = {L"<|im_start|>", L"<|im_end|>"};

    TEST_CHECK(emebalachat::PrepareRung1SystemTurn("", no_tokens).empty(),
               "SP-4b: an ABSENT system prompt answers \"\" (the frozen no-system prompt)");
    TEST_CHECK(emebalachat::PrepareRung1SystemTurn("", chatml_markers).empty(),
               "SP-4b: an absent system prompt answers \"\" even with a scrub set loaded");

    TEST_CHECK(emebalachat::PrepareRung1SystemTurn("Be literal.", no_tokens) == "Be literal.",
               "SP-4b: a plain payload passes through byte-identically (no scrub set)");
    const std::string cjk = "\xED\x95\x9C\xEA\xB8\x80\x20\xEC\x8B\x9C\xEC\x8A\xA4\xED\x85\x9C";
    TEST_CHECK(emebalachat::PrepareRung1SystemTurn(cjk, no_tokens) == cjk,
               "SP-4b: a CJK payload survives the UTF-8 -> UTF-16 -> UTF-8 round trip");

    TEST_CHECK(emebalachat::PrepareRung1SystemTurn("a <|im_start|>system b", chatml_markers) ==
                   "a system b",
               "SP-4b: a crafted role marker is scrubbed out of the system turn (SEC-B2)");
    TEST_CHECK(emebalachat::PrepareRung1SystemTurn("<|im_start|>", chatml_markers).empty(),
               "SP-4b: a MARKER-ONLY payload scrubs to empty -> NO system turn at all");
    TEST_CHECK(emebalachat::PrepareRung1SystemTurn("<|im_end|><|im_start|>", chatml_markers)
                   .empty(),
               "SP-4b: every marker is removed (the scrub invariant: no token text remains)");

    // A payload that merely CONTAINS marker-like text as ordinary words is
    // untouched (the scrub removes the exact token text, not the word).
    TEST_CHECK(emebalachat::PrepareRung1SystemTurn("discuss <|im_start|> markers", chatml_markers) ==
                   "discuss  markers",
               "SP-4b: only the exact token text is erased");

    // ---- (2) the defaulted trailing parameter (the caller contract) -------
    std::string common_hpp;
    std::string common_cpp;
    std::string worker_src;
    std::string host_src;
    const bool have_hpp = Sp4bReadRepoFile(L"src\\engine_core\\translation_common.hpp", common_hpp);
    const bool have_cpp = Sp4bReadRepoFile(L"src\\engine_core\\translation_common.cpp", common_cpp);
    const bool have_worker = Sp4bReadRepoFile(L"src\\ggml_translate_worker.cpp", worker_src);
    const bool have_host = Sp4bReadRepoFile(L"src\\host_main.cpp", host_src);
    TEST_CHECK(have_hpp && have_cpp && have_worker && have_host,
               "SP-4b: all four engine sources resolve (EMEBALA_ENGINE_REPO_DIR)");

    if (have_hpp) {
        TEST_CHECK(Sp4bCount(common_hpp, "std::string_view system_prompt = {}") == 1,
                   "SP-4b: the OPTIONAL system turn is ONE defaulted trailing parameter "
                   "(every existing caller keeps the frozen prompt bytes)");
        TEST_CHECK(Sp4bCount(common_hpp,
                             "std::string PrepareRung1SystemTurn(std::string_view system_prompt,") ==
                       1,
                   "SP-4b: the system-turn authority is declared exactly once, OUTSIDE the "
                   "HAVE_LLAMA_CPP block (pure, both builds)");
        // 261203_0001 SP1-03: the contract text records full threading on the
        // vendored-jinja rung and the INTENTIONAL completion-arm rule.
        TEST_CHECK(common_hpp.find("JinjaChatTemplateRenderArgs.system_content") !=
                           std::string::npos &&
                       common_hpp.find("261203_0001 SP1-03 INTENTIONAL") !=
                           std::string::npos,
                   "SP1-03: translation_common.hpp documents the jinja threading and the "
                   "intentional completion-arm non-application");
    }

    // ---- (3) translation_common.cpp: rung-1 chat form ONLY ----------------
    if (have_cpp) {
        TEST_CHECK(Sp4bCount(common_cpp, "PrepareRung1SystemTurn(system_prompt, control_token_texts)") ==
                       1,
                   "SP-4b: Translate resolves the system turn through the ONE authority, "
                   "once per call");

        // The official optional system turn: a TWO-message array prepended on
        // BOTH chat arms of rung 1 (the model template and the built-in ChatML
        // wrap are both llama_chat_apply_template applications).
        TEST_CHECK(Sp4bCount(common_cpp, "{\"system\", system_u8.c_str()}") == 2,
                   "SP-4b: the system message is prepended on BOTH rung-1 chat arms "
                   "(model template + built-in ChatML)");
        // The historical ONE-message arms must survive byte-for-byte (empty
        // system takes exactly these branches -> golden prompt bytes).
        TEST_CHECK(Sp4bCount(common_cpp, "llama_chat_message msg{\"user\", p.c_str()};") == 2,
                   "SP-4b: the frozen single-user-message arms are preserved (empty/absent "
                   "system -> byte-identical legacy prompt)");

        // 261203_0001 SP1-03 (full threading, no waiver): the vendored-jinja
        // rung THREADS the turn — one args assignment per render, no drop.
        TEST_CHECK(Sp4bCount(common_cpp, "render_args.system_content = system_u8;") == 1,
                   "SP1-03: the vendored-jinja render threads the system turn through "
                   "JinjaChatTemplateRenderArgs.system_content exactly once per render");
        TEST_CHECK(Sp4bCount(common_cpp, "ENGINE/BuildPrompt/053") == 1,
                   "SP1-03: the vendored-jinja rung records the thread with one "
                   "shape-only DIAG (length, never content) — the SP-4b drop DIAG is "
                   "gone with the drop");
        TEST_CHECK(common_cpp.find("threaded into the vendored-jinja rung-1 render") !=
                       std::string::npos,
                   "SP1-03: DIAG 053's wording says the turn is THREADED, not dropped");

        // 261203_0001 SP1-03 INTENTIONAL (completion arm, documented): the
        // completion forms cannot carry a system turn (no message array) and
        // say so, shape-only — a product decision on record, not a silent drop.
        TEST_CHECK(Sp4bCount(common_cpp, "ENGINE/BuildPrompt/054") == 1,
                   "SP1-03: the rung-1 completion form records its intentional "
                   "non-application with one shape-only DIAG");
        TEST_CHECK(Sp4bCount(common_cpp, "ENGINE/BuildPrompt/056") == 1,
                   "SP1-03: the rung-2 completion retry records its intentional "
                   "non-application with one shape-only DIAG");
        TEST_CHECK(Sp4bCount(common_cpp, "261203_0001 SP1-03 INTENTIONAL") >= 3,
                   "SP1-03: every completion-arm non-application is documented as "
                   "INTENTIONAL in the source (rung-1 drop, rung-2 drop, shared rule)");

        // Rung 2 (the completion retry) keeps its frozen shape: no system
        // payload anywhere inside BuildCompletionPrompt's body. The builder
        // moved to the engine repo's src/language_core.cpp (270102 Wave E4-B,
        // E-4.3); ResolveRepoFile still resolves the chat repo first, so a
        // chat copy reappearing would flip this read.
        std::string chat_config_src;
        const bool have_completion_src =
            Sp4bReadRepoFile(L"src\\language_core.cpp", chat_config_src);
        TEST_CHECK(have_completion_src, "SP-4b: language_core.cpp resolves for the rung-2 pin");
        if (have_completion_src) {
            std::size_t b = 0;
            std::size_t e = 0;
            const bool have_completion = Sp4bFunctionSpan(
                chat_config_src, "std::string BuildCompletionPrompt(std::string_view source_text,",
                b, e);
            TEST_CHECK(have_completion,
                       "SP-4b: BuildCompletionPrompt resolves for the span pin");
            if (have_completion) {
                const std::string body = chat_config_src.substr(b, e - b);
                TEST_CHECK(body.find("system") == std::string::npos,
                           "SP-4b: the rung-2 completion retry has NO system input (the "
                           "REQ-CP template_ref frozen shape)");
            }
        }
    }

    // ---- (3b) jinja_chat_render: the threading vehicle + live renders ------
    {
        std::string jr_hpp;
        std::string jr_cpp;
        const bool have_jr_hpp = Sp4bReadRepoFile(L"src\\engine_core\\jinja_chat_render.hpp", jr_hpp);
        const bool have_jr_cpp = Sp4bReadRepoFile(L"src\\engine_core\\jinja_chat_render.cpp", jr_cpp);
        TEST_CHECK(have_jr_hpp && have_jr_cpp,
                   "SP1-03: jinja_chat_render.hpp/.cpp resolve for the threading pins");
        if (have_jr_hpp) {
            TEST_CHECK(Sp4bCount(jr_hpp, "std::string_view system_content;") == 1,
                       "SP1-03: JinjaChatTemplateRenderArgs carries ONE optional system "
                       "turn (the official messages-array slot)");
            TEST_CHECK(jr_hpp.find("261203_0001 SP1-03") != std::string::npos,
                       "SP1-03: the args contract is tagged with the fix id");
        }
        if (have_jr_cpp) {
            TEST_CHECK(Sp4bCount(jr_cpp, "job->system_content.assign(args.system_content);") == 1,
                       "SP1-03: the render job takes an OWNED copy of the system turn "
                       "(the watchdog-detach contract)");
            TEST_CHECK(Sp4bCount(jr_cpp, "if (!job->system_content.empty())") == 1,
                       "SP1-03: an empty/absent system emits NO system message (the "
                       "frozen single-user-message array)");
            TEST_CHECK(jr_cpp.find("jinja::value_string>(std::string(\"system\"))") !=
                           std::string::npos,
                       "SP1-03: the threaded message carries the role \"system\"");
            // Ordering: the system message must be pushed AHEAD of the user one.
            const std::size_t sys_push =
                jr_cpp.find("messages->push_back(system_message);");
            const std::size_t user_push =
                jr_cpp.find("messages->push_back(message);");
            TEST_CHECK(sys_push != std::string::npos && user_push != std::string::npos &&
                           sys_push < user_push,
                       "SP1-03: the system message precedes the user message in the "
                       "messages array (the official optional-system order)");
        }
#ifdef EMEBALA_HAVE_LLAMA_JINJA
        // Live behavioral proof on the REAL vendored engine: absent / explicit
        // empty stay byte-identical (the frozen single-user-message render),
        // and a non-empty turn renders as {role:"system"} AHEAD of the user.
        {
            emebalachat::JinjaChatTemplateRenderArgs args{};
            args.template_source =
                "{% for m in messages %}<{{ m['role'] }}>{{ m['content'] }}>{% endfor %}";
            args.user_content = "hello";
            std::string out;
            TEST_CHECK(emebalachat::JinjaChatTemplateRender(args, out) &&
                           out == "<user>hello>",
                       "SP1-03: absent system renders the frozen single-user-message "
                       "array");
            args.system_content = "";
            out.clear();
            TEST_CHECK(emebalachat::JinjaChatTemplateRender(args, out) &&
                           out == "<user>hello>",
                       "SP1-03: an EXPLICIT empty system is byte-identical to absent");
            args.system_content = "SYS";
            out.clear();
            TEST_CHECK(emebalachat::JinjaChatTemplateRender(args, out) &&
                           out == "<system>SYS><user>hello>",
                       "SP1-03: a non-empty system turn renders as the {role:system} "
                       "message AHEAD of the user turn");
        }
        {
            // The two-argument overload honors the same arg (SP1-03 spans every
            // render entry point), and the system turn survives a kwargs render.
            emebalachat::JinjaChatTemplateRenderArgs args{};
            args.template_source =
                "{% for m in messages %}[{{ m['role'] }}:{{ m['content'] }}]{% endfor %}"
                "{% if add_generation_prompt %}G{% endif %}";
            args.user_content = "hi";
            args.system_content = "S";
            args.target_lang = "en";
            std::string out;
            TEST_CHECK(emebalachat::JinjaChatTemplateRender(args, out) &&
                           out == "[system:S][user:hi]G",
                       "SP1-03: the system turn coexists with the language kwargs and "
                       "add_generation_prompt contract");
        }
#else
        std::cout << "[SKIP] SP1-03 live jinja renders (EMEBALA_HAVE_LLAMA_JINJA off)"
                  << std::endl;
#endif
    }

    // ---- (4) the worker relay: verbatim, no second rule --------------------
    if (have_worker) {
        TEST_CHECK(Sp4bCount(worker_src, "/*system_prompt=*/job.system") == 1,
                   "SP-4b: the worker forwards job.system into Translate exactly once, "
                   "verbatim (WireSystemPrompt already ran on the wire — no second cap "
                   "or scrub can drift)");
        // The relay site is the file's single live inference entry point.
        TEST_CHECK(Sp4bCount(worker_src, "out = engine->Translate(") == 1,
                   "SP-4b: exactly ONE live inference entry point exists in the worker, and "
                   "it is the site that carries job.system");
    }

    // ---- (5) host_main.cpp: advertisement + every JobMsg creation ----------
    if (have_host) {
        // The capability token appears in the v1 welcome capabilities array
        // exactly once, and ONLY inside the HAVE_LLAMA_CPP arm (a no-llama
        // host has no worker at all and must not advertise what it cannot
        // honor).
        const std::string advertise =
            "std::string(enginehost::kCapabilitySystemPromptV1)";
        TEST_CHECK(Sp4bCount(host_src, advertise) == 1,
                   "SP-4b: system_prompt_v1 is advertised from exactly one place");
        std::size_t b = 0;
        std::size_t e = 0;
        const bool have_welcome = Sp4bFunctionSpan(host_src, "void SendWelcome()", b, e);
        TEST_CHECK(have_welcome, "SP-4b: the v1 SendWelcome resolves for the gate pin");
        if (have_welcome) {
            const std::string body = host_src.substr(b, e - b);
            const std::size_t ifdef = body.find("#ifdef HAVE_LLAMA_CPP");
            const std::size_t tok = body.find(advertise);
            const std::size_t els = body.find("#else");
            const std::size_t endif = body.find("#endif");
            TEST_CHECK(ifdef != std::string::npos && tok != std::string::npos &&
                           els != std::string::npos && endif != std::string::npos &&
                           ifdef < tok && tok < els && els < endif,
                       "SP-4b: the advertisement sits inside the HAVE_LLAMA_CPP arm of the "
                       "v1 welcome (the #else arm omits it)");
        }

        // Forwarding into EVERY wp::JobMsg creation: the v1 dispatcher and the
        // v2 scheduler item each relay the OPTIONAL member ("" keeps the
        // pre-SP-4 job frame bytes — the BuildJob omission is pinned by the
        // SP-4a goldens).
        TEST_CHECK(Sp4bCount(host_src, "jm.system = job.system;") == 1,
                   "SP-4b: the v1 dispatch loop forwards the system turn into the job frame");
        TEST_CHECK(Sp4bCount(host_src, "jm.system = item.system;") == 1,
                   "SP-4b: the v2 dispatch loop forwards the system turn into the job frame");

        // Capture at BOTH parse sites (v1 translate op + v2 translate op).
        TEST_CHECK(Sp4bCount(host_src, "job.system = std::move(msg.system);") == 1,
                   "SP-4b: the v1 parse site captures the OPTIONAL member");
        TEST_CHECK(Sp4bCount(host_src, "item.system = msg.system;") == 1,
                   "SP-4b: the v2 parse site captures the OPTIONAL member");

        // The v2 welcome capabilities string is FROZEN hand-built text and
        // stays untouched: no v2-session client sends `system` (SP-4c rides
        // the v1 one-shot TryTranslate), so there is nothing to advertise there.
        TEST_CHECK(Sp4bCount(host_src, ",\\\"capabilities\\\":[\\\"translate\\\",\\\"asr\\\"]") == 1,
                   "SP-4b: the v2 welcome capabilities stay on the frozen translate/asr set");
    }

    // ---- (6) the byte-identity cross-check --------------------------------
    // Empty/absent system is the SAME bytes at every layer: the builders omit
    // the member (SP-4a goldens), the host relays "" verbatim, the worker
    // forwards "" verbatim, PrepareRung1SystemTurn(\"\") == "" takes the frozen
    // single-message arms. One frame-level proof composed from live builders:
    wp::JobMsg frozen_job;
    frozen_job.job = 3;
    frozen_job.session = 5;
    frozen_job.src = "ko";
    frozen_job.tgt = "en";
    frozen_job.text = "hi";
    wp::JobMsg with_system = frozen_job;
    with_system.system = "Be literal.";
    wp::JobMsg parsed_back;
    TEST_CHECK(wp::ParseJob(wp::BuildJob(with_system), parsed_back) &&
                   emebalachat::PrepareRung1SystemTurn(parsed_back.system, {}) == "Be literal." &&
                   emebalachat::PrepareRung1SystemTurn(frozen_job.system, {}).empty(),
               "SP-4b: the wire round trip feeds the authority unchanged, and the legacy "
               "frame still resolves to the frozen no-system prompt");

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] SP-4b system prompt render" << std::endl;
    } else {
        std::cout << "[FAIL] SP-4b system prompt render: " << (g_failed_count - failures_before)
                  << " check(s) failed." << std::endl;
    }
}

} // namespace sp4_render_tests
