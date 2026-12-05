// ===========================================================================
// 261203_0001 SP-4a (Option 2 system prompt, architect-report-system-prompt
// §5 SP-4, architect-pick-system-prompt.md): the OPTIONAL system-prompt WIRE
// MEMBER for the two frozen contracts, and the client seam that emits it.
//
// Scope of this unit — wire only. SP-4b completes the contract by advertising
// the capability, forwarding the member through both host dispatch legs, and
// rendering it in the worker. These pins stay at the frozen builders/parsers
// and client seam so the byte-identity and capability gate remain independent
// of the renderer's implementation.
//
// Covered:
//   (1) enginehost::IsWellFormedUtf8 / BoundedUtf8Prefix / WireSystemPrompt —
//       the ONE domain rule both directions apply (well-formed UTF-8, capped
//       at kMaxSystemPromptWireBytes = the Chat config contract's 16 KiB, on a
//       code-point boundary; anything outside the domain reads as "" = member
//       omitted, never a failed request).
//   (2) BuildTranslate golden frames: every pre-SP-4 shape is BYTE-IDENTICAL
//       (with and without model_id/context), and `system` is the LAST appended
//       member, emitted only when non-empty and in-domain.
//   (3) ParseTranslate: round trip (quotes/newlines/CJK/emoji), absent -> "",
//       mistyped (non-string) -> "" and NOT a parse failure, out-of-domain
//       UTF-8 -> "", idempotence of parse(build(parse(x))).
//   (4) BuildJob/ParseJob: the same emission discipline on the
//       orchestrator<->worker leg, with the strict-typed parse the contract
//       already applies to every non-string job member.
//   (5) the capability token + the 16 KiB mirror: kCapabilitySystemPromptV1,
//       kMaxSystemPromptWireBytes == kMaxSystemPromptConfigBytes (chat repo),
//       and the client cpp's self-contained duplicate of both.
//   (6) the client lifecycle that makes the gate honest: one handshake write,
//       one close clear, one emission site, inside TryTranslate, counting the
//       member envelope and the closing brace against the 1 MiB frame cap.
//
// Zero network, zero child processes: pure builders/parsers plus source pins
// (the house ResolveRepoFile seam reads the engine sources verbatim).
// ===========================================================================

namespace sp4_wire_tests {

namespace {

namespace eh = emebalachat::enginehost;
namespace wp = emebalachat::workerproto;

// The pre-SP-4 GOLDEN frames, captured from the builder AS IT STOOD before
// this unit (verified by the differential probe against the git HEAD header —
// see the coder report §golden). Any change here means an existing receiver's
// byte shape moved, which is exactly what this unit must not do.
constexpr const char* kGoldenTranslateFrozen =
    "{\"op\":\"translate\",\"id\":7,\"src\":\"ko\",\"tgt\":\"en\",\"text\":\"hi\","
    "\"timeout_ms\":30000}";
constexpr const char* kGoldenTranslateModelId =
    "{\"op\":\"translate\",\"id\":7,\"src\":\"ko\",\"tgt\":\"en\",\"text\":\"hi\","
    "\"timeout_ms\":30000,\"model_id\":\"user-llama3\"}";
constexpr const char* kGoldenTranslateContext =
    "{\"op\":\"translate\",\"id\":7,\"src\":\"ko\",\"tgt\":\"en\",\"text\":\"hi\","
    "\"timeout_ms\":30000,\"model_id\":\"user-llama3\",\"context\":\"ctx\"}";
constexpr const char* kGoldenJobFrozen =
    "{\"op\":\"job\",\"job\":3,\"session\":5,\"kind\":\"translate\",\"src\":\"ko\","
    "\"tgt\":\"en\",\"text\":\"hi\"}";
constexpr const char* kGoldenJobTemplateContext =
    "{\"op\":\"job\",\"job\":3,\"session\":5,\"kind\":\"translate\",\"src\":\"ko\","
    "\"tgt\":\"en\",\"text\":\"hi\",\"prompt_template\":\"hymt2-official\","
    "\"context\":\"ctx\"}";

// Read one repo-relative file through the house ResolveRepoFile seam (chat
// repo first, then EMEBALA_ENGINE_REPO_DIR — the engine sources live in the
// sibling checkout). Empty when unreadable.
bool Sp4ReadRepoFile(const std::wstring& rel, std::string& out) {
    out.clear();
    const std::filesystem::path path = ResolveRepoFile(rel);
    if (path.empty()) return false;
    std::ifstream in(path, std::ios::binary);
    if (!in) return false;
    out.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    return true;
}

// The string literal assigned to `name` in a source text, e.g.
//   constexpr std::string_view kContextV1Token = "context_v1";
// returns "context_v1". Empty when the declaration or its literal is absent.
std::string Sp4StringLiteral(const std::string& src, const std::string& name) {
    const std::size_t at = src.find(name);
    if (at == std::string::npos) return {};
    const std::size_t eq = src.find('=', at + name.size());
    if (eq == std::string::npos) return {};
    const std::size_t q1 = src.find('"', eq);
    if (q1 == std::string::npos) return {};
    const std::size_t q2 = src.find('"', q1 + 1);
    if (q2 == std::string::npos) return {};
    return src.substr(q1 + 1, q2 - q1 - 1);
}

// Occurrence count of an exact needle (a source pin must be UNIQUE, so a
// duplicated emission site fails the count rather than passing silently).
std::size_t Sp4Count(const std::string& haystack, const std::string& needle) {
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
// idiom) — so "inside this function" is a real claim, not a proximity guess.
bool Sp4FunctionSpan(const std::string& src, const std::string& signature,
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

void TestSp4Wire() {
    std::cout << "\n=== SP-4a System Prompt Wire Tests ===" << std::endl;
    const int failures_before = g_failed_count;

    // ---- (1) the one domain rule -----------------------------------------
    // Well-formed input the model can tokenize is ACCEPTED; everything else
    // reads as "" (= the member is omitted), never as a parse failure.
    TEST_CHECK(eh::IsWellFormedUtf8(""), "SP-4a: empty input is well-formed");
    TEST_CHECK(eh::IsWellFormedUtf8("plain ascii"), "SP-4a: ASCII is well-formed");
    TEST_CHECK(eh::IsWellFormedUtf8("caf\xC3\xA9"), "SP-4a: 2-byte U+00E9 is well-formed");
    TEST_CHECK(eh::IsWellFormedUtf8("\xED\x95\x9C\xEA\xB8\x80"),
               "SP-4a: 3-byte Hangul is well-formed");
    TEST_CHECK(eh::IsWellFormedUtf8("\xF0\x9F\x98\x80"), "SP-4a: 4-byte U+1F600 is well-formed");
    TEST_CHECK(!eh::IsWellFormedUtf8("\x80"), "SP-4a: a bare continuation byte is rejected");
    TEST_CHECK(!eh::IsWellFormedUtf8("\xC3"), "SP-4a: a truncated 2-byte lead is rejected");
    TEST_CHECK(!eh::IsWellFormedUtf8("\xE1\x95"), "SP-4a: a truncated 3-byte lead is rejected");
    TEST_CHECK(!eh::IsWellFormedUtf8("\xC0\x80"), "SP-4a: the overlong NUL encoding is rejected");
    TEST_CHECK(!eh::IsWellFormedUtf8("\xE0\x80\xAF"), "SP-4a: a 3-byte overlong is rejected");
    TEST_CHECK(!eh::IsWellFormedUtf8("\xED\xA0\x80"),
               "SP-4a: a lone UTF-16 surrogate (U+D800) is rejected");
    TEST_CHECK(!eh::IsWellFormedUtf8("\xF5\x80\x80\x80"),
               "SP-4a: a code point beyond U+10FFFF is rejected");
    TEST_CHECK(!eh::IsWellFormedUtf8("\xC3\x28"), "SP-4a: a bad continuation byte is rejected");

    // The boundary rule: a truncation never splits a code point.
    const std::string ascii_at_cap(eh::kMaxSystemPromptWireBytes, 'a');
    const std::string ascii_over_cap(eh::kMaxSystemPromptWireBytes + 1, 'a');
    TEST_CHECK(eh::BoundedUtf8Prefix(ascii_at_cap, eh::kMaxSystemPromptWireBytes).size() ==
                   eh::kMaxSystemPromptWireBytes,
               "SP-4a: a string exactly at the cap is returned unchanged");
    TEST_CHECK(eh::BoundedUtf8Prefix(ascii_over_cap, eh::kMaxSystemPromptWireBytes).size() ==
                   eh::kMaxSystemPromptWireBytes,
               "SP-4a: one byte over the cap truncates to the cap");
    // 5462 Hangul code points = 16386 bytes; the cap (16384) falls mid-code-
    // point, so the prefix must walk back to 16383 = 5461 whole code points.
    std::string hangul;
    for (int i = 0; i < 5462; ++i) hangul += "\xED\x95\x9C";
    const std::string_view hangul_prefix =
        eh::BoundedUtf8Prefix(hangul, eh::kMaxSystemPromptWireBytes);
    TEST_CHECK(hangul_prefix.size() == 16383 && eh::IsWellFormedUtf8(hangul_prefix),
               "SP-4a: a mid-code-point truncation lands on a code-point boundary (16383)");

    TEST_CHECK(eh::WireSystemPrompt("").empty(), "SP-4a: WireSystemPrompt(\"\") stays empty");
    TEST_CHECK(eh::WireSystemPrompt("be literal") == "be literal",
               "SP-4a: an in-domain prompt passes through byte-identically");
    TEST_CHECK(eh::WireSystemPrompt("\x80""bad").empty(),
               "SP-4a: an out-of-domain (invalid UTF-8) prompt reads as empty");
    TEST_CHECK(eh::WireSystemPrompt(ascii_over_cap).size() == eh::kMaxSystemPromptWireBytes,
               "SP-4a: WireSystemPrompt applies the 16 KiB cap");
    TEST_CHECK(eh::WireSystemPrompt(hangul).size() == 16383,
               "SP-4a: WireSystemPrompt truncates on a code-point boundary");

    // ---- (2) BuildTranslate golden frames --------------------------------
    eh::TranslateMsg legacy;
    legacy.id = 7;
    legacy.src = "ko";
    legacy.tgt = "en";
    legacy.text = "hi";
    legacy.timeout_ms = 30000;
    TEST_CHECK(eh::BuildTranslate(legacy) == kGoldenTranslateFrozen,
               "SP-4a: a translate frame with NO optional members is byte-identical to the "
               "frozen v1 golden");

    eh::TranslateMsg pinned = legacy;
    pinned.model_id = "user-llama3";
    TEST_CHECK(eh::BuildTranslate(pinned) == kGoldenTranslateModelId,
               "SP-4a: model_id only -> byte-identical to the pre-SP-4 shape");

    eh::TranslateMsg with_context = pinned;
    with_context.context = "ctx";
    TEST_CHECK(eh::BuildTranslate(with_context) == kGoldenTranslateContext,
               "SP-4a: model_id + context -> byte-identical to the pre-SP-4 shape");

    eh::TranslateMsg with_system = with_context;
    with_system.system = "be literal";
    TEST_CHECK(eh::BuildTranslate(with_system) ==
                   std::string(kGoldenTranslateContext).substr(
                       0, std::string(kGoldenTranslateContext).size() - 1) +
                       ",\"system\":\"be literal\"}",
               "SP-4a: system is APPENDED after model_id/context (the frozen prefix is "
               "untouched)");

    eh::TranslateMsg empty_system;
    empty_system.id = 7;
    empty_system.src = "ko";
    empty_system.tgt = "en";
    empty_system.text = "hi";
    empty_system.timeout_ms = 30000;
    empty_system.system = "";
    TEST_CHECK(eh::BuildTranslate(empty_system) == kGoldenTranslateFrozen,
               "SP-4a: an EXPLICIT empty system still emits no member (empty == absent)");

    eh::TranslateMsg junk_system = empty_system;
    junk_system.system = "\x80\x80";
    TEST_CHECK(eh::BuildTranslate(junk_system) == kGoldenTranslateFrozen,
               "SP-4a: an out-of-domain prompt is dropped by the BUILDER (never emitted)");

    eh::TranslateMsg huge_system = empty_system;
    huge_system.system = ascii_over_cap;
    const std::string huge_frame = eh::BuildTranslate(huge_system);
    eh::TranslateMsg huge_back;
    TEST_CHECK(eh::ParseTranslate(huge_frame, huge_back) &&
                   huge_back.system.size() == eh::kMaxSystemPromptWireBytes,
               "SP-4a: a builder-clamped 16 KiB prompt survives the round trip at the cap");

    // JSON escaping inside the member: the frame stays parseable and the
    // payload round-trips byte-for-byte.
    eh::TranslateMsg escaped = empty_system;
    escaped.system = "line1\nline2 \"q\" \\ \xED\x95\x9C\xF0\x9F\x98\x80";
    eh::TranslateMsg escaped_back;
    TEST_CHECK(eh::ParseTranslate(eh::BuildTranslate(escaped), escaped_back) &&
                   escaped_back.system == escaped.system,
               "SP-4a: newline/quote/backslash/Hangul/emoji in the prompt round-trip");

    // ---- (3) ParseTranslate: permissive, bounded, idempotent -------------
    TEST_CHECK(eh::ParseTranslate(kGoldenTranslateFrozen, legacy) && legacy.model_id.empty() &&
                   legacy.context.empty() && legacy.system.empty(),
               "SP-4a: the frozen frame parses with all optional members empty");

    eh::TranslateMsg mistyped;
    TEST_CHECK(eh::ParseTranslate(
                   "{\"op\":\"translate\",\"id\":7,\"src\":\"ko\",\"tgt\":\"en\","
                   "\"text\":\"hi\",\"timeout_ms\":30000,\"system\":123}",
                   mistyped) &&
                   mistyped.system.empty(),
               "SP-4a: a MISTYPED system member degrades to empty, never a parse failure "
               "(the context/model_id discipline)");

    eh::TranslateMsg invalid_utf8;
    TEST_CHECK(eh::ParseTranslate(
                   "{\"op\":\"translate\",\"id\":7,\"src\":\"ko\",\"tgt\":\"en\","
                   "\"text\":\"hi\",\"timeout_ms\":30000,\"system\":\"\x80\x80\"}",
                   invalid_utf8) &&
                   invalid_utf8.system.empty(),
               "SP-4a: an out-of-domain system member PARSES to empty (the receiver never "
               "sees undecodable prompt text)");

    eh::TranslateMsg reuse;
    reuse.system = "stale value";
    TEST_CHECK(eh::ParseTranslate(kGoldenTranslateFrozen, reuse) && reuse.system.empty(),
               "SP-4a: the parser CLEARS system on entry (a reused struct cannot carry a "
               "previous frame's prompt)");

    const std::string round1 = eh::BuildTranslate(with_system);
    eh::TranslateMsg parsed_once;
    TEST_CHECK(eh::ParseTranslate(round1, parsed_once) &&
                   eh::BuildTranslate(parsed_once) == round1,
               "SP-4a: parse -> build is idempotent (the member is stable on the wire)");

    // Both optional members can ride ONE frame without touching the frozen
    // prefix: this is the shape SP-4c will send.
    eh::TranslateMsg both = with_system;
    both.model_id = "user-llama3";
    eh::TranslateMsg both_back;
    TEST_CHECK(eh::ParseTranslate(eh::BuildTranslate(both), both_back) &&
                   both_back.model_id == "user-llama3" && both_back.context == "ctx" &&
                   both_back.system == "be literal",
               "SP-4a: model_id + context + system coexist on one frame");

    // ---- (4) BuildJob / ParseJob ----------------------------------------
    wp::JobMsg job;
    job.job = 3;
    job.session = 5;
    job.src = "ko";
    job.tgt = "en";
    job.text = "hi";
    TEST_CHECK(wp::BuildJob(job) == kGoldenJobFrozen,
               "SP-4a: a job frame with NO optional members is byte-identical to the frozen "
               "golden");

    wp::JobMsg job_tc = job;
    job_tc.prompt_template = "hymt2-official";
    job_tc.context = "ctx";
    TEST_CHECK(wp::BuildJob(job_tc) == kGoldenJobTemplateContext,
               "SP-4a: prompt_template + context -> byte-identical to the pre-SP-4 shape");

    wp::JobMsg job_sys = job_tc;
    job_sys.system = "be literal";
    TEST_CHECK(wp::BuildJob(job_sys) ==
                   std::string(kGoldenJobTemplateContext).substr(
                       0, std::string(kGoldenJobTemplateContext).size() - 1) +
                       ",\"system\":\"be literal\"}",
               "SP-4a: the job leg appends system LAST (after prompt_template/context)");

    wp::JobMsg job_back;
    TEST_CHECK(wp::ParseJob(wp::BuildJob(job_sys), job_back) &&
                   job_back.system == "be literal" &&
                   job_back.context == "ctx" &&
                   job_back.prompt_template == "hymt2-official",
               "SP-4a: the job frame round-trips every optional member");

    wp::JobMsg job_frozen_back;
    TEST_CHECK(wp::ParseJob(kGoldenJobFrozen, job_frozen_back) &&
                   job_frozen_back.system.empty(),
               "SP-4a: the legacy job frame parses with an empty system");

    wp::JobMsg job_mistyped;
    const std::string mistyped_job =
        "{\"op\":\"job\",\"job\":3,\"session\":5,\"kind\":\"translate\",\"src\":\"ko\","
        "\"tgt\":\"en\",\"text\":\"hi\",\"system\":{\"a\":1}}";
    TEST_CHECK(!wp::ParseJob(mistyped_job, job_mistyped),
               "SP-4a: the worker leg keeps the STRICT-typed rule (a non-string system is a "
               "malformed job, exactly like context/prompt_template)");

    wp::JobMsg job_invalid_utf8;
    TEST_CHECK(wp::ParseJob(
                   "{\"op\":\"job\",\"job\":3,\"session\":5,\"kind\":\"translate\","
                   "\"src\":\"ko\",\"tgt\":\"en\",\"text\":\"hi\",\"system\":\"\x80\x80\"}",
                   job_invalid_utf8) &&
                   job_invalid_utf8.system.empty(),
               "SP-4a: an out-of-domain job system member reads as empty (the frozen "
               "no-system prompt path), not a malformed job");

    wp::JobMsg job_huge;
    job_huge.job = 1;
    job_huge.system = ascii_over_cap;
    wp::JobMsg job_huge_back;
    TEST_CHECK(wp::ParseJob(wp::BuildJob(job_huge), job_huge_back) &&
                   job_huge_back.system.size() == eh::kMaxSystemPromptWireBytes,
               "SP-4a: the job leg caps at 16 KiB on a code-point boundary too");

    // ---- (5) capability token + the 16 KiB mirror ------------------------
    // Compile-time pins (a runtime TEST_CHECK would fold to a constant
    // condition and trip C4127 under /W4).
    static_assert(eh::kCapabilitySystemPromptV1 == "system_prompt_v1",
                  "SP-4a: the advertised capability token is exactly \"system_prompt_v1\"");
    static_assert(eh::kMaxSystemPromptWireBytes == kMaxSystemPromptConfigBytes,
                  "SP-4a: the wire cap EQUALS the Chat config contract's 16 KiB cap");
    static_assert(eh::kMaxSystemPromptWireBytes == 16384,
                  "SP-4a: the 16 KiB value itself is pinned (not just the mirror)");
    TEST_CHECK(std::string(eh::kCapabilitySystemPromptV1) == "system_prompt_v1" &&
                   eh::kMaxSystemPromptWireBytes == 16384,
               "SP-4a: the capability token and the 16 KiB wire cap read as expected at "
               "runtime too");

    std::string client_src;
    std::string protocol_src;
    const bool have_client = Sp4ReadRepoFile(L"src\\engine_host_client.cpp", client_src);
    const bool have_protocol = Sp4ReadRepoFile(L"src\\engine_host_protocol.hpp", protocol_src);
    TEST_CHECK(have_client && have_protocol,
               "SP-4a: the engine-repo client + protocol sources resolve "
               "(EMEBALA_ENGINE_REPO_DIR)");

    if (have_client && have_protocol) {
        const std::string client_token = Sp4StringLiteral(client_src, "kSystemPromptV1Token");
        const std::string header_token =
            Sp4StringLiteral(protocol_src, "kCapabilitySystemPromptV1");
        TEST_CHECK(!client_token.empty() && client_token == header_token,
                   "SP-4a: the client's self-contained token literal byte-equals the header's "
                   "kCapabilitySystemPromptV1");
        TEST_CHECK(client_token == eh::kCapabilitySystemPromptV1 &&
                       header_token == eh::kCapabilitySystemPromptV1,
                   "SP-4a: both literals equal the COMPILED enginehost::"
                   "kCapabilitySystemPromptV1");

        // ---- (6) the client lifecycle ------------------------------------
        // Newline-free needles on purpose: the engine repo's working-copy EOL
        // may flip between LF and CRLF (git autocrlf), and a pin that dies on a
        // line ending would report drift that is not there.
        const std::string handshake_callee =
            "JsonStringArrayHasToken(capabilities_raw, kSystemPromptV1Token);";
        const std::string handshake_lhs = "g_session.supports_system_prompt_v1 =";
        const std::string close_clear = "g_session.supports_system_prompt_v1 = false;";
        TEST_CHECK(Sp4Count(client_src, handshake_callee) == 1 &&
                       Sp4Count(client_src, handshake_lhs) == 2,
                   "SP-4a: the capability is recorded from the welcome in exactly one place");
        TEST_CHECK(Sp4Count(client_src, close_clear) == 1,
                   "SP-4a: the capability is cleared in exactly one place");

        std::size_t span_begin = 0;
        std::size_t span_end = 0;
        const bool have_handshake_span =
            Sp4FunctionSpan(client_src, "bool ConnectAndHandshake(", span_begin, span_end);
        TEST_CHECK(have_handshake_span &&
                       client_src.find(handshake_callee) > span_begin &&
                       client_src.find(handshake_callee) < span_end,
                   "SP-4a: the write lives in the ConnectAndHandshake body");
        const bool have_close_span =
            Sp4FunctionSpan(client_src, "void CloseSessionLocked()", span_begin, span_end);
        TEST_CHECK(have_close_span && client_src.find(close_clear) > span_begin &&
                       client_src.find(close_clear) < span_end,
                   "SP-4a: the clear lives in the CloseSessionLocked body (a host restart "
                   "cannot inherit a stale advertisement)");

        const std::string gate = "if (!system_prompt.empty() && g_session.supports_system_prompt_v1) {";
        const std::string emission = "req += \",\\\"system\\\":\\\"\" + escaped_system + \"\\\"\";";
        TEST_CHECK(Sp4Count(client_src, gate) == 1,
                   "SP-4a: the capability gates the system member in exactly one place");
        TEST_CHECK(Sp4Count(client_src, emission) == 1,
                   "SP-4a: the system member is emitted from exactly one place");
        const bool have_translate_span = Sp4FunctionSpan(
            client_src, "bool TryTranslate(const EngineHostClientIdentity& identity,", span_begin,
            span_end);
        const std::size_t gate_at = client_src.find(gate);
        const std::size_t emission_at = client_src.find(emission);
        TEST_CHECK(have_translate_span && gate_at > span_begin && gate_at < span_end &&
                       emission_at > gate_at && emission_at < span_end,
                   "SP-4a: the emission sits AFTER the capability gate inside TryTranslate "
                   "(the drop rule: no capability, no member)");

        const std::string cap_guard =
            "req.size() + escaped_system.size() + kSystemMemberEnvelopeBytes /*envelope*/ +";
        TEST_CHECK(Sp4Count(client_src, cap_guard) == 1,
                   "SP-4a: the 1 MiB emission guard counts the system envelope AND the "
                   "frame's closing brace");
        TEST_CHECK(Sp4Count(client_src, "constexpr std::size_t kSystemMemberEnvelopeBytes = 12;") ==
                       1,
                   "SP-4a: the envelope constant is 12 bytes (\",\\\"system\\\":\\\"\" + quote)");

        // The 12-parameter entry point must still exist and forward with an
        // EMPTY prompt: that is what keeps every pre-SP-4 call site and every
        // frozen frame unchanged. (Newline-free needle: the engine repo's EOL
        // may be LF or CRLF.)
        const std::string forward = "std::string_view() /*system_prompt: none*/);";
        const std::string forward_callee =
            "TryTranslate(identity, cfg, src, tgt, text, model_id, out, err_code, served_model,";
        TEST_CHECK(Sp4Count(client_src, forward) == 1 &&
                       Sp4Count(client_src, forward_callee) == 1,
                   "SP-4a: the 12-parameter overload forwards with an empty prompt (existing "
                   "call sites keep the frozen bytes)");
    }

    std::string worker_src;
    if (Sp4ReadRepoFile(L"src\\worker_protocol.hpp", worker_src)) {
        TEST_CHECK(Sp4Count(worker_src,
                            "m.system = std::string(enginehost::WireSystemPrompt(sp->text));") == 1,
                   "SP-4a: the worker parser applies the SAME domain rule (one authority, no "
                   "second truncation rule to drift)");
        TEST_CHECK(Sp4Count(worker_src,
                            "const std::string_view sys = enginehost::WireSystemPrompt(m.system);") ==
                       1,
                   "SP-4a: the worker builder applies the domain rule before emitting");
    } else {
        TEST_CHECK(false, "SP-4a: worker_protocol.hpp resolves (EMEBALA_ENGINE_REPO_DIR)");
    }

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] SP-4a system prompt wire" << std::endl;
    } else {
        std::cout << "[FAIL] SP-4a system prompt wire: " << (g_failed_count - failures_before)
                  << " check(s) failed." << std::endl;
    }
}

} // namespace sp4_wire_tests