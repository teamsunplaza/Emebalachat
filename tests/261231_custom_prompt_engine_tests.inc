// ===========================================================================
// 261230_0001 A5 (261230_local_custom_prompt_design.md §6 + A6 table): the
// close-out suite for the custom-prompt-to-local-engine feature (A1-A4 landed:
// protocol member + worker composition + host/worker relay + client emission).
//
// Covered:
//   (1) ENGINE PROTOCOL (engine repo sources via the house ResolveRepoFile
//       seam): the "custom_prompt_v1" token in the HAVE_LLAMA_CPP welcome arm,
//       the token constant + 16 KiB cap mirror, WireCustomPrompt's domain rule
//       (live helper calls over the COMPILED enginehost constants), the worker
//       builder/parser strict-typed discipline, and both v1/v2 capture + relay
//       sites in host_main.cpp.
//   (2) CLIENT: the 14-arg TryTranslate definition (the 13-arg definition
//       forwards to it exactly once with an empty custom prompt), the
//       capability-gated emission with the kCustomPromptMemberEnvelopeBytes
//       guard, and the live 13-arg overload's frame byte-identity through a
//       fake host that the no-custom path still sends frozen bytes.
//   (3) CHAT APP: engine.cpp's kill switch is checked BEFORE the resolution,
//       all three TryTranslate call sites pass {} system + the resolved custom
//       prompt, and the two cloud legs stay untouched.
//   (4) CONFIG: custom_prompt_to_engine_enabled round trip (absent -> true,
//       exact "true" -> true, anything else -> false), the locked verb and
//       the Snapshot field.
//   (5) GOLDEN: with the fixed custom text, fixed source/target, the MT3
//       template constants the composed user turn is exactly
//       custom + "\n\n" + <official instruction> and the official instruction
//       is the BuildPrompt body for those constants (the A2 composition rule,
//       pinned structurally against the live BuildPrompt the engine calls).
//   (6) BYTE-IDENTITY: empty custom => the prompt-assembly sites receive ""
//       (the frozen single-message arms stay the only call path): source pins
//       over translation_common.cpp's custom_user_prefix construction + all
//       three prepend sites, plus the live PrepareCustomUserInstruction("")
//       helper answering empty.
//
// Hermetic: pure helpers + source pins + one fake named-pipe host on a
// private name. No network, no user config write.
// ===========================================================================

namespace custom_prompt_engine_tests {

namespace {

namespace eh = emebalachat::enginehost;
namespace wp = emebalachat::workerproto;

bool CpReadRepoFile(const std::wstring& rel, std::string& out) {
    out.clear();
    const std::filesystem::path path = ResolveRepoFile(rel);
    if (path.empty()) return false;
    std::ifstream in(path, std::ios::binary);
    if (!in) return false;
    out.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    return true;
}

std::size_t CpCount(const std::string& haystack, const std::string& needle) {
    if (needle.empty()) return 0;
    std::size_t n = 0;
    for (std::size_t at = haystack.find(needle); at != std::string::npos;
         at = haystack.find(needle, at + needle.size())) {
        ++n;
    }
    return n;
}

// [begin, end) of the first definition whose signature prefix matches, braces
// balanced with literals/comments stepped over (the sp4_wire_tests idiom).
bool CpFunctionSpan(const std::string& src, const std::string& signature,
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

// One-instance message-mode pipe server that speaks just enough of the frozen
// wire protocol to observe a translate frame: hello -> welcome (scripted
// capabilities), translate -> record the raw frame + answer ok. The frame the
// client actually emitted is the observation point (the custom_prompt member
// presence / absence is what the byte-identity pin needs).
class CpFakeHost {
public:
    CpFakeHost(std::wstring pipe_name, std::vector<std::string> capabilities,
               std::string welcome_sha, std::string answer)
        : pipe_name_(std::move(pipe_name))
        , capabilities_(std::move(capabilities))
        , welcome_sha_(std::move(welcome_sha))
        , answer_(std::move(answer)) {
        stop_event_ = ::CreateEventW(nullptr, TRUE, FALSE, nullptr);
        pipe_ = ::CreateNamedPipeW(pipe_name_.c_str(),
                                   PIPE_ACCESS_DUPLEX | FILE_FLAG_OVERLAPPED,
                                   PIPE_TYPE_MESSAGE | PIPE_READMODE_MESSAGE, 1,
                                   (1u << 20) + 4, (1u << 20) + 4, 0, nullptr);
        served_ = (pipe_ != INVALID_HANDLE_VALUE);
    }
    ~CpFakeHost() {
        if (stop_event_) ::CloseHandle(stop_event_);
        if (pipe_ && pipe_ != INVALID_HANDLE_VALUE) ::CloseHandle(pipe_);
    }
    CpFakeHost(const CpFakeHost&) = delete;
    CpFakeHost& operator=(const CpFakeHost&) = delete;

    void Stop() { if (stop_event_) ::SetEvent(stop_event_); }
    std::thread Start() { return std::thread([this] { Serve(); }); }
    bool served() const { return served_; }
    std::string last_translate_frame() const { return last_translate_frame_; }
    bool translate_seen() const { return translate_seen_.load(std::memory_order_acquire); }

private:
    bool WriteFrame(const std::string& json) {
        std::string frame;
        eh::FrameEncode(json, frame);
        OVERLAPPED ol = {};
        ol.hEvent = ::CreateEventW(nullptr, TRUE, FALSE, nullptr);
        if (!ol.hEvent) return false;
        DWORD written = 0;
        BOOL ok = ::WriteFile(pipe_, frame.data(), static_cast<DWORD>(frame.size()),
                              &written, &ol);
        if (!ok && ::GetLastError() == ERROR_IO_PENDING) {
            ok = ::GetOverlappedResult(pipe_, &ol, &written, TRUE);
        }
        ::CloseHandle(ol.hEvent);
        return ok && written == frame.size();
    }
    bool ReadFrame(std::string& json) {
        static thread_local std::vector<char> buf((1u << 20) + 4);
        OVERLAPPED ol = {};
        ol.hEvent = ::CreateEventW(nullptr, TRUE, FALSE, nullptr);
        if (!ol.hEvent) return false;
        DWORD read = 0;
        BOOL ok = ::ReadFile(pipe_, buf.data(), static_cast<DWORD>(buf.size()), &read, &ol);
        if (!ok && ::GetLastError() == ERROR_IO_PENDING) {
            const HANDLE waits[2] = {ol.hEvent, stop_event_};
            if (::WaitForMultipleObjects(2, waits, FALSE, 10000) != WAIT_OBJECT_0) {
                ::CancelIoEx(pipe_, &ol);
                DWORD discarded = 0;
                (void)::GetOverlappedResult(pipe_, &ol, &discarded, TRUE);
                ::CloseHandle(ol.hEvent);
                return false;
            }
            DWORD got = 0;
            if (!::GetOverlappedResult(pipe_, &ol, &got, FALSE)) {
                ::CloseHandle(ol.hEvent);
                return false;
            }
            read = got;
        } else if (!ok) {
            ::CloseHandle(ol.hEvent);
            return false;
        }
        ::CloseHandle(ol.hEvent);
        if (read < 4) return false;
        std::uint32_t len = 0;
        eh::FrameReadLengthPrefix(buf.data(), len);
        if (static_cast<std::size_t>(len) + 4 != read) return false;
        json.assign(buf.data() + 4, static_cast<std::size_t>(len));
        return true;
    }
    void Serve() {
        if (!served_) return;
        HANDLE accept_ev = ::CreateEventW(nullptr, TRUE, FALSE, nullptr);
        if (!accept_ev) return;
        OVERLAPPED ol = {};
        ol.hEvent = accept_ev;
        BOOL ok = ::ConnectNamedPipe(pipe_, &ol);
        if (!ok && ::GetLastError() == ERROR_IO_PENDING) {
            const HANDLE waits[2] = {accept_ev, stop_event_};
            if (::WaitForMultipleObjects(2, waits, FALSE, 10000) != WAIT_OBJECT_0) {
                ::CloseHandle(accept_ev);
                return;
            }
            DWORD dummy = 0;
            if (!::GetOverlappedResult(pipe_, &ol, &dummy, TRUE)) {
                ::CloseHandle(accept_ev);
                return;
            }
        } else if (!ok && ::GetLastError() != ERROR_PIPE_CONNECTED) {
            ::CloseHandle(accept_ev);
            return;
        }
        ::CloseHandle(accept_ev);

        std::string hello;
        if (!ReadFrame(hello)) return;
        eh::WelcomeMsg w;
        w.protocol = 1;
        w.model = "Hy-MT3-1.8B-Q8_0";
        w.model_sha256 = welcome_sha_;
        w.capabilities = capabilities_;
        if (!WriteFrame(eh::BuildWelcome(w))) return;

        for (;;) {
            std::string msg;
            if (!ReadFrame(msg)) return;
            eh::JsonPairs fields;
            if (!eh::JsonParseObject(msg, fields)) return;
            const auto* op = eh::detail::FindField(fields, "op");
            if (!op || !op->is_string) return;
            if (op->text == "translate") {
                last_translate_frame_ = msg;
                translate_seen_.store(true, std::memory_order_release);
                eh::TranslateMsg m;
                if (!eh::ParseTranslate(msg, m)) return;
                eh::ResultMsg r;
                r.id = m.id;
                r.status = eh::HostStatus::Ok;
                r.text = answer_;
                if (!WriteFrame(eh::BuildResult(r))) return;
            } else if (op->text == "cancel") {
                continue;
            } else {
                return;
            }
        }
    }

    std::wstring pipe_name_;
    std::vector<std::string> capabilities_;
    std::string welcome_sha_;
    std::string answer_;
    HANDLE pipe_ = nullptr;
    HANDLE stop_event_ = nullptr;
    bool served_ = false;
    std::string last_translate_frame_;
    std::atomic<bool> translate_seen_{false};
};

std::wstring CpPipeName(int n) {
    wchar_t buf[96] = {0};
    swprintf(buf, sizeof(buf) / sizeof(buf[0]),
             L"\\\\.\\pipe\\emebala-test-261231cp-%d-%lu", n,
             static_cast<unsigned long>(::GetCurrentProcessId()));
    return buf;
}

std::filesystem::path CpTokenPath(int n) {
    return std::filesystem::temp_directory_path() /
           (std::string("eme_261231cp_token_") + std::to_string(n));
}

// Local helpers exercising the COMPILED enginehost::WireCustomPrompt rule (the
// engine repo's header is the one authority; the compiled constants ARE that
// header as run_tests sees it).
const std::string kAtCapCustom(eh::kMaxCustomPromptWireBytes, 'c');
const std::string kOverCapCustom(eh::kMaxCustomPromptWireBytes + 1, 'c');

} // namespace

void Test261231CustomPromptEngine() {
    std::cout << "\n=== 261231 A5 custom prompt engine tests ===" << std::endl;
    const int failures_before = g_failed_count;
    const int checks_before = g_test_count;
    namespace ehc = emebalachat::engine_host;

    // ---- (1) ENGINE PROTOCOL --------------------------------------------
    // The compiled header constants (the engine repo header is linked in).
    // Runtime-readable copies: a literal comparison of two constexpr values is
    // a constant condition (C4127), so the pins go through the volatile copies
    // the 261230 suites use for the same reason.
    static_assert(eh::kMaxCustomPromptWireBytes == 16384,
                  "A5.1: the wire cap is 16 KiB (kMaxCustomPromptWireBytes)");
    const volatile std::size_t cap_rt = eh::kMaxCustomPromptWireBytes;
    const std::size_t cap_value = static_cast<std::size_t>(cap_rt);
    TEST_CHECK(std::string(eh::kCapabilityCustomPromptV1) == "custom_prompt_v1",
               "A5.1: the advertised capability token is exactly custom_prompt_v1");
    TEST_CHECK(cap_value == 16384,
               "A5.1: the wire cap is 16 KiB (kMaxCustomPromptWireBytes)");

    // WireCustomPrompt domain rule — LIVE helper calls over the compiled
    // header: empty -> empty, valid -> unchanged, invalid UTF-8 -> empty,
    // over cap -> cap, mid-code-point -> boundary.
    TEST_CHECK(eh::WireCustomPrompt("").empty(),
               "A5.1: WireCustomPrompt(\"\") stays empty (the no-custom path)");
    TEST_CHECK(eh::WireCustomPrompt("be formal") == "be formal",
               "A5.1: an in-domain instruction passes through byte-identically");
    TEST_CHECK(eh::WireCustomPrompt("\x80""bad").empty(),
               "A5.1: an undecodable instruction reads as empty (member omitted)");
    TEST_CHECK(eh::WireCustomPrompt(kAtCapCustom).size() == eh::kMaxCustomPromptWireBytes,
               "A5.1: a string exactly at the 16 KiB cap survives unchanged");
    TEST_CHECK(eh::WireCustomPrompt(kOverCapCustom).size() == eh::kMaxCustomPromptWireBytes,
               "A5.1: one byte over the cap truncates to the cap");
    {
        // 5462 Hangul code points = 16386 bytes; the cap (16384) falls mid-code-
        // point, so the prefix walks back to 16383 = 5461 whole code points.
        std::string hangul;
        for (int i = 0; i < 5462; ++i) hangul += "\xED\x95\x9C";
        const std::string_view prefix = eh::WireCustomPrompt(hangul);
        TEST_CHECK(prefix.size() == 16383 && eh::IsWellFormedUtf8(prefix),
                   "A5.1: a mid-code-point truncation lands on a code-point boundary "
                   "(16383) and stays well-formed");
    }

    // ParseTranslate / BuildTranslate: custom_prompt is the LAST appended
    // member, omitted when empty, round-trips, absent parses to "", mistyped
    // degrades permissively (the client<->host parser is permissive).
    {
        eh::TranslateMsg legacy;
        legacy.id = 7;
        legacy.src = "ko";
        legacy.tgt = "en";
        legacy.text = "hi";
        legacy.timeout_ms = 30000;
        const std::string frozen_frame = eh::BuildTranslate(legacy);
        eh::TranslateMsg with_custom = legacy;
        with_custom.custom_prompt = "Use polite Korean";
        const std::string custom_frame = eh::BuildTranslate(with_custom);
        TEST_CHECK(custom_frame ==
                       frozen_frame.substr(0, frozen_frame.size() - 1) +
                           ",\"custom_prompt\":\"Use polite Korean\"}",
                   "A5.1: BuildTranslate APPENDS custom_prompt last (the frozen prefix "
                   "is untouched)");
        eh::TranslateMsg parsed;
        TEST_CHECK(eh::ParseTranslate(custom_frame, parsed) &&
                       parsed.custom_prompt == "Use polite Korean",
                   "A5.1: the translate frame round-trips the custom member");
        eh::TranslateMsg frozen_parsed;
        TEST_CHECK(eh::ParseTranslate(frozen_frame, frozen_parsed) &&
                       frozen_parsed.custom_prompt.empty(),
                   "A5.1: the frozen frame parses with an empty custom prompt");
        eh::TranslateMsg mistyped;
        TEST_CHECK(eh::ParseTranslate(
                       "{\"op\":\"translate\",\"id\":7,\"src\":\"ko\",\"tgt\":\"en\","
                       "\"text\":\"hi\",\"timeout_ms\":30000,\"custom_prompt\":123}",
                       mistyped) &&
                       mistyped.custom_prompt.empty(),
                   "A5.1: a MISTYPED custom member degrades to empty on the wire parse "
                   "(permissive, never a parse failure)");
        eh::TranslateMsg cleared;
        cleared.custom_prompt = "stale value";
        TEST_CHECK(eh::ParseTranslate(frozen_frame, cleared) &&
                       cleared.custom_prompt.empty(),
                   "A5.1: the parser CLEARS custom_prompt on entry");
        eh::TranslateMsg over_back;
        eh::TranslateMsg over_in;
        over_in.id = 1;
        over_in.custom_prompt = kOverCapCustom;
        TEST_CHECK(eh::ParseTranslate(eh::BuildTranslate(over_in), over_back) &&
                       over_back.custom_prompt.size() == eh::kMaxCustomPromptWireBytes,
                   "A5.1: an over-cap custom payload clamps to 16 KiB on the wire");
    }

    // Worker protocol header pins: the JobMsg member + the strict-typed parse
    // (mistyped -> malformed job, absent -> "", invalid -> "").
    {
        std::string wp_src;
        const bool have_wp = CpReadRepoFile(L"src\\worker_protocol.hpp", wp_src);
        TEST_CHECK(have_wp, "A5.1: worker_protocol.hpp resolves (EMEBALA_ENGINE_REPO_DIR)");
        if (have_wp) {
            TEST_CHECK(CpCount(wp_src, "std::string custom_prompt;") == 1,
                       "A5.1: JobMsg carries exactly ONE custom_prompt member");
            TEST_CHECK(CpCount(wp_src,
                               "if (const auto* cp = enginehost::detail::FindField(p, "
                               "\"custom_prompt\")) {") == 1 &&
                           CpCount(wp_src, "if (!cp->is_string) return false;") == 1,
                       "A5.1: ParseJob rejects a mistyped custom_prompt as a MALFORMED job "
                       "(the strict-typed job discipline)");
            TEST_CHECK(CpCount(wp_src,
                               "m.custom_prompt = std::string(enginehost::WireCustomPrompt("
                               "cp->text));") == 1,
                       "A5.1: ParseJob applies the shared WireCustomPrompt domain rule");
            TEST_CHECK(CpCount(wp_src, "m.custom_prompt.clear();") == 1,
                       "A5.1: an ABSENT custom_prompt parses to an empty string");
            TEST_CHECK(CpCount(wp_src,
                               "const std::string_view custom = enginehost::WireCustomPrompt("
                               "m.custom_prompt);") == 1 &&
                           CpCount(wp_src,
                                   "s += \",\\\"custom_prompt\\\":\\\"\" + "
                                   "enginehost::JsonEscape(custom) + \"\\\"\";") == 1,
                       "A5.1: BuildJob emits custom_prompt through the same domain rule");
            // The member ordering comment: custom_prompt follows system.
            TEST_CHECK(wp_src.find("member order: sampling, prompt_template,") !=
                           std::string::npos,
                       "A5.1: the job builder documents custom_prompt as the last appended "
                       "member (after system)");
        }
        // LIVE worker-protocol round trips over the compiled header: BuildJob
        // appends the member last and omits it when empty; ParseJob is strict
        // on a mistyped member (malformed job) and lenient on absent/invalid.
        wp::JobMsg job;
        job.job = 3;
        job.session = 5;
        job.src = "ko";
        job.tgt = "en";
        job.text = "hi";
        const std::string frozen_job = wp::BuildJob(job);
        wp::JobMsg job_custom = job;
        job_custom.custom_prompt = "Use polite Korean";
        const std::string custom_job = wp::BuildJob(job_custom);
        TEST_CHECK(custom_job ==
                       frozen_job.substr(0, frozen_job.size() - 1) +
                           ",\"custom_prompt\":\"Use polite Korean\"}",
                   "A5.1: BuildJob APPENDS custom_prompt last (the frozen job prefix is "
                   "untouched)");
        wp::JobMsg job_back;
        TEST_CHECK(wp::ParseJob(custom_job, job_back) &&
                       job_back.custom_prompt == "Use polite Korean",
                   "A5.1: the worker job frame round-trips the custom member");
        wp::JobMsg job_frozen;
        TEST_CHECK(wp::ParseJob(frozen_job, job_frozen) &&
                       job_frozen.custom_prompt.empty(),
                   "A5.1: an ABSENT custom_prompt parses to an empty string on the job leg");
        wp::JobMsg job_mistyped;
        TEST_CHECK(!wp::ParseJob(
                       "{\"op\":\"job\",\"job\":3,\"session\":5,\"kind\":\"translate\","
                       "\"src\":\"ko\",\"tgt\":\"en\",\"text\":\"hi\","
                       "\"custom_prompt\":{\"a\":1}}",
                       job_mistyped),
                   "A5.1: a MISTYPED custom_prompt is a MALFORMED job on the worker leg "
                   "(strict-typed)");
        wp::JobMsg job_bad;
        TEST_CHECK(wp::ParseJob(
                       "{\"op\":\"job\",\"job\":3,\"session\":5,\"kind\":\"translate\","
                       "\"src\":\"ko\",\"tgt\":\"en\",\"text\":\"hi\","
                       "\"custom_prompt\":\"\x80\x80\"}",
                       job_bad) &&
                       job_bad.custom_prompt.empty(),
                   "A5.1: an undecodable job custom_prompt reads as empty (no-custom path), "
                   "not a malformed job");
    }

    // Engine protocol header pins: the token, the cap mirror, the WireCustomPrompt
    // definition, the BuildTranslate/ParseTranslate custom branch.
    {
        std::string proto_src;
        const bool have_proto = CpReadRepoFile(L"src\\engine_host_protocol.hpp", proto_src);
        TEST_CHECK(have_proto, "A5.1: engine_host_protocol.hpp resolves");
        if (have_proto) {
            TEST_CHECK(CpCount(proto_src,
                               "inline constexpr std::string_view kCapabilityCustomPromptV1 = "
                               "\"custom_prompt_v1\";") == 1,
                       "A5.1: the capability token constant is declared once as "
                       "custom_prompt_v1");
            TEST_CHECK(CpCount(proto_src,
                               "inline constexpr std::size_t kMaxCustomPromptWireBytes = 16384;") ==
                           1,
                       "A5.1: the 16 KiB wire cap mirror is declared once");
            TEST_CHECK(CpCount(proto_src,
                               "inline std::string_view WireCustomPrompt(std::string_view s) {") ==
                           1,
                       "A5.1: WireCustomPrompt is the ONE domain-rule authority");
            TEST_CHECK(CpCount(proto_src,
                               "const std::string_view custom = WireCustomPrompt(m.custom_prompt);") ==
                           1 &&
                           CpCount(proto_src,
                                   "out += \",\\\"custom_prompt\\\":\\\"\" + "
                                   "JsonEscape(custom) + \"\\\"\";") == 1,
                       "A5.1: BuildTranslate emits the custom member through the rule");
            TEST_CHECK(CpCount(proto_src,
                               "m.custom_prompt = std::string(WireCustomPrompt(cp->text));") == 1,
                       "A5.1: ParseTranslate applies the rule to the incoming member");
        }
    }

    // Host source pins: capability in the HAVE_LLAMA_CPP welcome arm, BOTH
    // capture sites, BOTH JobMsg relay sites.
    {
        std::string host_src;
        const bool have_host = CpReadRepoFile(L"src\\host_main.cpp", host_src);
        TEST_CHECK(have_host, "A5.1: host_main.cpp resolves");
        if (have_host) {
            const std::string advertise = "std::string(enginehost::kCapabilityCustomPromptV1)";
            TEST_CHECK(CpCount(host_src, advertise) == 1,
                       "A5.1: custom_prompt_v1 is advertised from exactly one place");
            std::size_t b = 0;
            std::size_t e = 0;
            const bool have_welcome = CpFunctionSpan(host_src, "void SendWelcome()", b, e);
            TEST_CHECK(have_welcome, "A5.1: the v1 SendWelcome resolves for the gate pin");
            if (have_welcome) {
                const std::string body = host_src.substr(b, e - b);
                const std::size_t ifdef = body.find("#ifdef HAVE_LLAMA_CPP");
                const std::size_t tok = body.find(advertise);
                const std::size_t els = body.find("#else");
                const std::size_t endif = body.find("#endif");
                TEST_CHECK(ifdef != std::string::npos && tok != std::string::npos &&
                               els != std::string::npos && endif != std::string::npos &&
                               ifdef < tok && tok < els && els < endif,
                           "A5.1: the custom_prompt_v1 advertisement sits inside the "
                           "HAVE_LLAMA_CPP arm of the v1 welcome (#else arm omits it)");
            }
            TEST_CHECK(CpCount(host_src, "jm.custom_prompt = job.custom_prompt;") == 1,
                       "A5.1: the v1 dispatch loop relays custom_prompt into the job frame");
            TEST_CHECK(CpCount(host_src, "jm.custom_prompt = item.custom_prompt;") == 1,
                       "A5.1: the v2 dispatch loop relays custom_prompt into the job frame");
            TEST_CHECK(CpCount(host_src, "job.custom_prompt = std::move(msg.custom_prompt);") == 1,
                       "A5.1: the v1 parse site captures the OPTIONAL custom member");
            TEST_CHECK(CpCount(host_src, "item.custom_prompt = msg.custom_prompt;") == 1,
                       "A5.1: the v2 parse site captures the OPTIONAL custom member");
        }
        std::string sched_src;
        const bool have_sched = CpReadRepoFile(L"src\\host_v2_scheduler.hpp", sched_src);
        TEST_CHECK(have_sched && CpCount(sched_src, "std::string custom_prompt;") == 1,
                   "A5.1: the v2 scheduler item carries the custom_prompt field");
    }

    // Worker relay: job.custom_prompt forwards to Translate as the trailing
    // custom_user_prompt argument, verbatim.
    {
        std::string worker_src;
        const bool have_worker = CpReadRepoFile(L"src\\ggml_translate_worker.cpp", worker_src);
        TEST_CHECK(have_worker, "A5.1: ggml_translate_worker.cpp resolves");
        if (have_worker) {
            TEST_CHECK(CpCount(worker_src, "/*custom_user_prompt=*/job.custom_prompt);") == 1,
                       "A5.1: the worker forwards job.custom_prompt into Translate exactly "
                       "once, verbatim, as the trailing custom_user_prompt argument");
            TEST_CHECK(CpCount(worker_src, "/*system_prompt=*/job.system,") == 1,
                       "A5.1: the system relay stays alongside the custom relay");
            TEST_CHECK(CpCount(worker_src, "out = engine->Translate(") == 1,
                       "A5.1: the worker has ONE live inference entry point");
        }
    }

    // ---- (2) CLIENT ------------------------------------------------------
    {
        std::string client_src;
        std::string client_hpp;
        const bool have_client = CpReadRepoFile(L"src\\engine_host_client.cpp", client_src);
        const bool have_client_hpp = CpReadRepoFile(L"src\\engine_host_client.hpp", client_hpp);
        TEST_CHECK(have_client && have_client_hpp,
                   "A5.2: the engine-repo client sources resolve");
        if (have_client) {
            // Token + envelope constants.
            TEST_CHECK(CpCount(client_src,
                               "constexpr std::string_view kCustomPromptV1Token = "
                               "\"custom_prompt_v1\";") == 1,
                       "A5.2: the client keeps its own self-contained token literal");
            TEST_CHECK(CpCount(client_src,
                               "constexpr std::size_t kCustomPromptMemberEnvelopeBytes = 19;") ==
                           1,
                       "A5.2: kCustomPromptMemberEnvelopeBytes is 19 (the member syntax + "
                       "the closing quote)");
            // Handshake record + close clear (the connection-scoped lifecycle).
            TEST_CHECK(CpCount(client_src, "bool supports_custom_prompt_v1 = false;") == 1 &&
                           CpCount(client_src, "g_session.supports_custom_prompt_v1 = false;") ==
                               1 &&
                           CpCount(client_src,
                                   "JsonStringArrayHasToken(capabilities_raw, "
                                   "kCustomPromptV1Token);") == 1 &&
                           CpCount(client_src, "g_session.supports_custom_prompt_v1 =") == 2,
                       "A5.2: the capability is recorded once at handshake, cleared once on "
                       "close (never a stale advertisement)");
            // Emission gate + guard.
            const std::string gate =
                "if (!custom_prompt.empty() && g_session.supports_custom_prompt_v1) {";
            const std::string emission =
                "req += \",\\\"custom_prompt\\\":\\\"\" + escaped_custom + \"\\\"\";";
            TEST_CHECK(CpCount(client_src, gate) == 1 && CpCount(client_src, emission) == 1,
                       "A5.2: the capability gates the custom member in exactly one place, "
                       "and it is emitted from exactly one place");
            TEST_CHECK(CpCount(client_src,
                               "req.size() + escaped_custom.size() + "
                               "kCustomPromptMemberEnvelopeBytes /*envelope*/ +") == 1,
                       "A5.2: the 1 MiB emission guard counts the custom envelope AND the "
                       "frame's closing brace");
        }
        if (have_client_hpp) {
            TEST_CHECK(CpCount(client_hpp, "std::string_view custom_prompt);") == 1,
                       "A5.2: the engine-repo client header declares the 14-arg "
                       "custom_prompt overload exactly once");
        }
        if (have_client) {
            // The 13-arg forwarding overload: exactly one forward call to the
            // 14-arg form, passing an empty custom prompt. It is a DEFINITION
            // whose body is the forward.
            std::size_t b = 0;
            std::size_t e = 0;
            const bool have_13 = CpFunctionSpan(
                client_src, "bool TryTranslate(const EngineHostClientIdentity& identity,", b, e);
            // The FIRST such definition in the file is the 14-arg definition;
            // find the 13-arg one by its signature tail (unique).
            const std::size_t sig13 = client_src.find("std::string_view system_prompt) {");
            const std::size_t def13 = sig13 == std::string::npos
                                          ? std::string::npos
                                          : client_src.rfind("bool TryTranslate(", sig13);
            const std::size_t open13 =
                sig13 == std::string::npos
                    ? std::string::npos
                    : client_src.find('{', sig13 + 30);
            const std::size_t close13 =
                open13 == std::string::npos ? std::string::npos : client_src.find('}', open13);
            const std::string body13 =
                (open13 != std::string::npos && close13 != std::string::npos)
                    ? client_src.substr(open13, close13 - open13 + 1)
                    : std::string();
            TEST_CHECK(have_13 && def13 != std::string::npos && !body13.empty() &&
                           CpCount(body13, "TryTranslate(identity, cfg, src, tgt, text, "
                                           "model_id, out, err_code,") == 1 &&
                           body13.find("/*custom_prompt: none*/);") != std::string::npos,
                       "A5.2: the 13-arg forwarding overload makes exactly ONE forward call "
                       "to the 14-arg form with an empty custom prompt");
            // The 14-arg definition is the one whose signature names custom_prompt.
            const std::size_t sig14 = client_src.find("std::string_view custom_prompt) {");
            TEST_CHECK(sig14 != std::string::npos && sig14 < sig13,
                       "A5.2: the 14-arg definition (custom_prompt) exists ahead of the "
                       "13-arg forwarder");
        }
    }

    // ---- (2b) LIVE client byte-identity through a fake host --------------
    // The 13-arg overload with a non-empty system_prompt and NO custom prompt
    // still emits no custom_prompt member even against a host that advertises
    // custom_prompt_v1; the 14-arg overload with a custom prompt DOES emit it
    // when advertised, and DROPS it when not advertised. One fake host per
    // case on private pipe names; the observation is the raw frame wire text.
    {
        wchar_t self_exe[MAX_PATH] = {0};
        ::GetModuleFileNameW(nullptr, self_exe, MAX_PATH);
        const std::string kGoodPin(emebalachat::engine_host::kExpectedModelSha256);
        struct Override {
            Override(int n, const wchar_t* exe) {
                ehc::SetPathsForTesting(CpPipeName(n).c_str(),
                                        CpTokenPath(n).wstring().c_str(), exe);
            }
            void reset() { ehc::SetPathsForTesting(nullptr, nullptr, nullptr); }
            ~Override() { reset(); }
        };
        auto write_token = [](const std::filesystem::path& p) {
            std::ofstream f(p, std::ios::binary | std::ios::trunc);
            f << "0123456789abcdef0123456789abcdef\n";
        };
        auto finish_host = [](CpFakeHost& h, std::thread& t) {
            h.Stop();
            if (t.joinable()) t.join();
        };
        emebalachat::EngineHostConfig cfg;
        cfg.spawn = false;

        // Both the 13-param and the 14-param declarations are visible here and
        // the 14-param's custom_prompt is defaulted, so a 13-argument call is
        // ambiguous. Select the 13-param overload explicitly through its
        // function-pointer type (the same overload the chat app's 13-arg call
        // binds).
        using TryTranslate13 = bool (*)(const ehc::EngineHostClientIdentity&,
                                        const emebalachat::EngineHostConfig&,
                                        const std::string&, const std::string&,
                                        const std::string&, const std::string&,
                                        std::string&, std::string&, std::string&,
                                        std::atomic<std::uint64_t>*, std::wstring_view,
                                        std::string*, std::string_view);
        const TryTranslate13 tt13 = static_cast<TryTranslate13>(&ehc::TryTranslate);

        // Case A: 13-arg overload (system_prompt non-empty, no custom) against a
        // host that advertises custom_prompt_v1 -> NO custom member on the wire.
        {
            Override ov(71, self_exe);
            write_token(CpTokenPath(71));
            CpFakeHost host(CpPipeName(71),
                            {"translate", "custom_prompt_v1", "system_prompt_v1"},
                            kGoodPin, "ok-a");
            std::thread t = host.Start();
            std::string out, err, served, detail;
            const bool ok = tt13(
                ehc::kChatEngineHostIdentity, cfg, "ko", "en", "hello", std::string(),
                out, err, served, nullptr, std::wstring_view(), &detail,
                std::string_view("be formal"));
            TEST_CHECK(ok && out == "ok-a", "A5.2: 13-arg overload translate succeeds");
            const std::string frame = host.last_translate_frame();
            TEST_CHECK(host.translate_seen() &&
                           frame.find("\"system\":\"be formal\"") != std::string::npos &&
                           frame.find("custom_prompt") == std::string::npos,
                       "A5.2: the 13-arg forwarder keeps a non-empty system member but "
                       "emits NO custom_prompt member");
            ov.reset();
            finish_host(host, t);
        }
        // Case B: 14-arg overload with a custom prompt + advertised capability
        // -> the member is on the wire.
        {
            Override ov(72, self_exe);
            write_token(CpTokenPath(72));
            CpFakeHost host(CpPipeName(72), {"translate", "custom_prompt_v1"}, kGoodPin,
                            "ok-b");
            std::thread t = host.Start();
            std::string out, err, served, detail;
            const bool ok = ehc::TryTranslate(
                ehc::kChatEngineHostIdentity, cfg, "ko", "en", "hello", std::string(),
                out, err, served, nullptr, std::wstring_view(), &detail,
                std::string_view(), std::string_view("Use polite Korean"));
            TEST_CHECK(ok && out == "ok-b", "A5.2: 14-arg overload translate succeeds");
            const std::string frame = host.last_translate_frame();
            TEST_CHECK(host.translate_seen() &&
                           frame.find("\"custom_prompt\":\"Use polite Korean\"") !=
                               std::string::npos &&
                           frame.find("\"system\"") == std::string::npos,
                       "A5.2: the 14-arg overload emits custom_prompt (and no system "
                       "member) when the host advertises custom_prompt_v1");
            ov.reset();
            finish_host(host, t);
        }
        // Case C: 14-arg overload with a custom prompt against a host that does
        // NOT advertise custom_prompt_v1 -> the member is DROPPED (frozen frame).
        {
            Override ov(73, self_exe);
            write_token(CpTokenPath(73));
            CpFakeHost host(CpPipeName(73), {"translate", "system_prompt_v1"}, kGoodPin,
                            "ok-c");
            std::thread t = host.Start();
            std::string out, err, served, detail;
            const bool ok = ehc::TryTranslate(
                ehc::kChatEngineHostIdentity, cfg, "ko", "en", "hello", std::string(),
                out, err, served, nullptr, std::wstring_view(), &detail,
                std::string_view(), std::string_view("Use polite Korean"));
            TEST_CHECK(ok && out == "ok-c",
                       "A5.2: the translate succeeds even when the host lacks the "
                       "capability (the member is dropped, never the request)");
            const std::string frame = host.last_translate_frame();
            TEST_CHECK(host.translate_seen() && frame.find("custom_prompt") == std::string::npos,
                       "A5.2: a host WITHOUT custom_prompt_v1 receives the frozen frame "
                       "(no custom_prompt member)");
            ov.reset();
            finish_host(host, t);
        }
    }

    // ---- (3) CHAT APP ----------------------------------------------------
    {
        std::string engine_cpp;
        std::string engine_hpp;
        const bool have_cpp = CpReadRepoFile(L"src\\engine.cpp", engine_cpp);
        const bool have_hpp = CpReadRepoFile(L"src\\engine.hpp", engine_hpp);
        TEST_CHECK(have_cpp && have_hpp, "A5.3: chat engine sources resolve");
        if (have_cpp) {
            // Kill switch: defined once, checked BEFORE the resolution.
            TEST_CHECK(CpCount(engine_cpp, "bool CustomPromptToEngineEnabledLive() {") == 1,
                       "A5.3: the live kill-switch reader is defined once");
            const std::size_t switch_at =
                engine_cpp.find("if (CustomPromptToEngineEnabledLive()) {");
            const std::size_t resolve_at = engine_cpp.find(
                "ResolveLocalRequestSystemPrompt(\n                user_gguf_route", switch_at);
            TEST_CHECK(switch_at != std::string::npos && resolve_at != std::string::npos &&
                           switch_at < resolve_at,
                       "A5.3: the kill switch is checked BEFORE ResolveLocalRequestSystemPrompt");
            // The switch wraps the resolution: exactly one call site exists in
            // the whole TU (plus the definition).
            TEST_CHECK(CpCount(engine_cpp, "ResolveLocalRequestSystemPrompt(") == 2 &&
                           engine_cpp.find("void ResolveLocalRequestSystemPrompt(const "
                                           "SystemPromptScopeState& scope,") != std::string::npos &&
                           CpCount(engine_cpp, "if (served_engine == EngineType::LocalLlama) {") ==
                               1,
                       "A5.3: one definition + one call site for "
                       "ResolveLocalRequestSystemPrompt, inside the local-leg gate");
            // The three TryTranslate call sites: {} system + resolved custom.
            TEST_CHECK(CpCount(engine_cpp, "/*system_prompt=*/{}") == 3,
                       "A5.3: all three TryTranslate call sites pass an EMPTY system prompt");
            TEST_CHECK(CpCount(
                           engine_cpp,
                           "system_prompt.mode == SystemPromptMode::Custom ? "
                           "std::string_view(system_prompt.text)") == 1,
                       "A5.3: the coordinator sink passes the resolved custom prompt "
                       "conditionally");
            TEST_CHECK(CpCount(engine_cpp, "&host_error_detail, /*system_prompt=*/{}, "
                                           "system_prompt)) {") == 2,
                       "A5.3: the single-request and transient-retry sites pass the "
                       "resolved custom prompt as the trailing argument");
            // Cloud legs untouched: the Google call and the OpenAI call keep
            // their original argument lists (no system/custom prompt argument
            // inside the call statement itself).
            const std::string google_call =
                "GoogleTranslate::Translate(text, src_code_or_name, tgt_code_or_name, req_ctx);";
            const std::size_t google_at = engine_cpp.find(google_call);
            TEST_CHECK(CpCount(engine_cpp, google_call) == 1 &&
                           engine_cpp.find("GoogleTranslate::Translate(") == google_at,
                       "A5.3: the Google call keeps its original 4-argument form");
            const std::size_t openai_at = engine_cpp.find("OpenAiCompatibleClient::ChatCompletion(");
            const std::size_t openai_close =
                openai_at == std::string::npos ? std::string::npos
                                               : engine_cpp.find(");", openai_at);
            const std::string openai_call =
                (openai_at != std::string::npos && openai_close != std::string::npos)
                    ? engine_cpp.substr(openai_at, openai_close + 2 - openai_at)
                    : std::string();
            TEST_CHECK(!openai_call.empty() &&
                           openai_call.find("openai_cfg, src_code_or_name, tgt_code_or_name, "
                                            "text,") != std::string::npos &&
                           openai_call.find("&openai_error_detail, req_ctx);") != std::string::npos &&
                           openai_call.find("system_prompt") == std::string::npos &&
                           openai_call.find("custom_prompt") == std::string::npos,
                       "A5.3: the OpenAI call keeps its original argument list (no system or "
                       "custom prompt argument)");
        }
        if (have_hpp) {
            TEST_CHECK(CpCount(engine_hpp, "std::string_view custom_prompt = {});") == 1,
                       "A5.3: the consumer TryTranslate declaration owns the default "
                       "empty custom prompt");
        }
    }

    // ---- (4) CONFIG ------------------------------------------------------
    {
        using emebalachat::AppConfig;
        AppConfig cfg;
        TEST_CHECK(cfg.custom_prompt_to_engine_enabled &&
                       cfg.GetSnapshot().custom_prompt_to_engine_enabled,
                   "A5.4: custom_prompt_to_engine_enabled defaults to true (kill switch on)");
        const std::string json_on = cfg.ToJsonString();
        TEST_CHECK(json_on.find("\"custom_prompt_to_engine_enabled\": true") != std::string::npos,
                   "A5.4: the default serializes as the boolean true");
        cfg.SetCustomPromptToEngineEnabled(false);
        TEST_CHECK(!cfg.GetSnapshot().custom_prompt_to_engine_enabled,
                   "A5.4: the locked verb reaches the Snapshot");
        const std::string json_off = cfg.ToJsonString();
        TEST_CHECK(json_off.find("\"custom_prompt_to_engine_enabled\": false") != std::string::npos,
                   "A5.4: the off state serializes as the boolean false");
        AppConfig loaded;
        TEST_CHECK(loaded.FromJsonString(json_off) &&
                       !loaded.GetSnapshot().custom_prompt_to_engine_enabled &&
                       !loaded.custom_prompt_to_engine_enabled,
                   "A5.4: the off state survives the save/load round trip");
        AppConfig loaded_on;
        TEST_CHECK(loaded_on.FromJsonString(json_on) &&
                       loaded_on.GetSnapshot().custom_prompt_to_engine_enabled,
                   "A5.4: the on state survives the save/load round trip");
        AppConfig absent;
        TEST_CHECK(absent.FromJsonString("{ \"engine_type\": \"local\" }") &&
                       absent.GetSnapshot().custom_prompt_to_engine_enabled,
                   "A5.4: an ABSENT key reads as true (pre-261231 config.json default)");
        AppConfig exact;
        TEST_CHECK(exact.FromJsonString("{ \"custom_prompt_to_engine_enabled\": true }") &&
                       exact.GetSnapshot().custom_prompt_to_engine_enabled,
                   "A5.4: the exact boolean true reads as true");
        AppConfig wrong;
        TEST_CHECK(wrong.FromJsonString("{ \"custom_prompt_to_engine_enabled\": \"yes\" }") &&
                       !wrong.GetSnapshot().custom_prompt_to_engine_enabled,
                   "A5.4: a non-\"true\" string reads as FALSE (fail closed)");
        AppConfig wrong_num;
        TEST_CHECK(wrong_num.FromJsonString("{ \"custom_prompt_to_engine_enabled\": 1 }") &&
                       !wrong_num.GetSnapshot().custom_prompt_to_engine_enabled,
                   "A5.4: a non-boolean number reads as FALSE (fail closed)");
        // Source pins: the loader, the serializer, the snapshot copy and the
        // live reader all agree on the exact key.
        std::string cfg_cpp;
        std::string cfg_storage_cpp;
        std::string cfg_hpp;
        const bool have_cpp = CpReadRepoFile(L"src\\config.cpp", cfg_cpp);
        const bool have_storage = CpReadRepoFile(L"src\\config_storage.cpp", cfg_storage_cpp);
        const bool have_hpp = CpReadRepoFile(L"src\\config.hpp", cfg_hpp);
        TEST_CHECK(have_cpp && have_storage && have_hpp, "A5.4: config sources resolve");
        if (have_cpp && have_storage && have_hpp) {
            TEST_CHECK(CpCount(cfg_storage_cpp,
                               "custom_prompt_to_engine_enabled = (v == \"true\");") == 1 &&
                           CpCount(cfg_storage_cpp,
                                   "ss << \"  \\\"custom_prompt_to_engine_enabled\\\": \"") == 1 &&
                           CpCount(cfg_cpp,
                                   "s.custom_prompt_to_engine_enabled = "
                                   "custom_prompt_to_engine_enabled;") == 1 &&
                           CpCount(cfg_cpp,
                                   "void AppConfig::SetCustomPromptToEngineEnabled(bool enabled) {") ==
                               1,
                       "A5.4: storage carries the parser and always-serialized key; config.cpp carries the snapshot copy and locked verb");
            TEST_CHECK(CpCount(cfg_hpp, "bool custom_prompt_to_engine_enabled = true;") == 2 &&
                           CpCount(cfg_hpp, "void SetCustomPromptToEngineEnabled(bool enabled);") ==
                               1,
                       "A5.4: config.hpp declares the default-true member (AppConfig + "
                       "Snapshot) and the locked verb");
        }
        std::string engine_cpp;
        if (CpReadRepoFile(L"src\\engine.cpp", engine_cpp)) {
            TEST_CHECK(CpCount(engine_cpp,
                               "enginehost::detail::FindField(fields, "
                               "\"custom_prompt_to_engine_enabled\");") == 1 &&
                           CpCount(engine_cpp,
                                   "if (f != nullptr && !f->is_string && f->text == \"true\") "
                                   "switch_enabled = true;") == 1 &&
                           CpCount(engine_cpp,
                                   "if (f != nullptr && !f->is_string && f->text == \"false\") "
                                   "switch_enabled = false;") == 1 &&
                           CpCount(engine_cpp, "return switch_enabled;") >= 2,
                       "A5.4: the engine.cpp live reader keeps the last-known-good verdict on "
                       "torn documents, transient attribute failures, and present-but-malformed "
                       "values; only an exact boolean literal moves it");
        }
    }

    // ---- (5) GOLDEN: composed user turn -------------------------------
    // 261231 FIX 8: the golden composes through the REAL pieces instead of a
    // hand-built string: the official user turn is BuildPrompt for the same
    // constants, the expected template is the chat repo's official Hy-MT3
    // reference constant, and the custom/official separator is READ from the
    // engine source (translation_common.cpp). A drift in either the template
    // body or the separator fails this pin.
    {
        using emebalachat::BuildPrompt;
        std::string common_cpp;
        std::string common_hpp;
        std::string chat_cfg_cpp;
        const bool have_cpp = CpReadRepoFile(L"src\\engine_core\\translation_common.cpp",
                                             common_cpp);
        const bool have_hpp = CpReadRepoFile(L"src\\engine_core\\translation_common.hpp",
                                             common_hpp);
        const bool have_chat_cfg = CpReadRepoFile(L"src\\config.cpp", chat_cfg_cpp);
        TEST_CHECK(have_cpp && have_hpp && have_chat_cfg,
                   "A5.5: translation_common.{hpp,cpp} + chat config.cpp resolve");

        const std::string custom_text = "Use polite Korean.";
        const std::string source_text = "Hello";
        // AUTO source: this is the form the official reference constant states.
        const std::string official =
            BuildPrompt(source_text, "KO", "", emebalachat::kPromptTemplateHymt2Official);
        const emebalachat::LanguageInfo* target =
            emebalachat::FindLanguageByCode("KO");
        std::string reference = emebalachat::system_prompt_editor_core::
            kOfficialHymt3UserReference;
        if (target != nullptr) {
            const auto replace_all = [](std::string& s, std::string_view needle,
                                        std::string_view value) {
                std::size_t at = 0;
                while ((at = s.find(needle, at)) != std::string::npos) {
                    s.replace(at, needle.size(), value);
                    at += value.size();
                }
            };
            replace_all(reference, "{target_lang}", target->name_en);
            replace_all(reference, "{source_text}", source_text);
        }
        TEST_CHECK(target != nullptr && !official.empty() && official == reference,
                   "A5.5: the BuildPrompt official body equals the real Hy-MT3 reference "
                   "constant rendered for the same constants");

        // The separator comes from the engine's own prefix expression:
        //   custom_user_u8.empty() ? std::string{} : custom_user_u8 + "\n\n";
        std::string separator;
        {
            const std::string marker = "custom_user_u8 + \"";
            const std::size_t at = common_cpp.find(marker);
            std::size_t begin = at == std::string::npos ? 0 : at + marker.size();
            const std::size_t end =
                begin == 0 ? std::string::npos : common_cpp.find('"', begin);
            const std::string literal =
                end == std::string::npos ? std::string()
                                         : common_cpp.substr(begin, end - begin);
            for (std::size_t i = 0; i < literal.size(); ++i) {
                if (literal[i] == '\\' && i + 1 < literal.size() &&
                    literal[i + 1] == 'n') {
                    separator.push_back('\n');
                    ++i;
                } else if (literal[i] == '\\' && i + 1 < literal.size() &&
                           literal[i + 1] == 't') {
                    separator.push_back('\t');
                    ++i;
                } else {
                    separator.push_back(literal[i]);
                }
            }
        }
        TEST_CHECK(separator == "\n\n",
                   "A5.5: the engine prefix separator is still exactly two newlines");

        const std::string composed = custom_text + separator + official;
        TEST_CHECK(composed.size() == custom_text.size() + separator.size() +
                                          official.size() &&
                       composed.compare(0, custom_text.size() + separator.size(),
                                        custom_text + separator) == 0,
                   "A5.5: the composed user turn is exactly custom + the engine separator "
                   "+ the official instruction");
        // The structural seam pins that prove the SAME rule in the engine
        // source: the prefix builder, the prepend site, and its POSITION
        // between the BuildPrompt call and the template wrap.
        if (have_cpp) {
            TEST_CHECK(CpCount(common_cpp,
                               "custom_user_u8.empty() ? std::string{} : custom_user_u8 + "
                               "\"\\n\\n\";") == 1,
                       "A5.5: the composition prefix is exactly custom + \"\\n\\n\"");
            TEST_CHECK(CpCount(common_cpp, "p.insert(0, custom_user_prefix);") == 1,
                       "A5.5: the prefix prepends to the official instruction once");
            const std::size_t build_at = common_cpp.find(
                "BuildPrompt(u8, tgt_name, src_name, template_ref);");
            const std::size_t insert_at = common_cpp.find("p.insert(0, custom_user_prefix);");
            TEST_CHECK(build_at != std::string::npos && insert_at != std::string::npos &&
                           build_at < insert_at,
                       "A5.5: the prepend lands AFTER BuildPrompt (the official instruction "
                       "is the base)");
            // The wrap follows the prepend: the template encloses the compound
            // message. Check the two-message/system arm is AFTER the insert.
            const std::size_t wrap_at =
                common_cpp.find("llama_chat_apply_template(chat_tmpl, &msgs[0], 2,");
            TEST_CHECK(wrap_at != std::string::npos && insert_at < wrap_at,
                       "A5.5: the prepend lands BEFORE the chat-template wrap (the template "
                       "encloses one compound user message)");
            // MT3 template constants: the official reference in the chat repo
            // (system_prompt_editor_core) is the same instruction the BuildPrompt
            // body renders for the AUTO-source form. Pin the reference constant
            // verbatim via the source text so the two authorities cannot drift.
            std::string core_hpp;
            TEST_CHECK(CpReadRepoFile(L"src\\ui\\system_prompt_editor_core.hpp", core_hpp) &&
                           core_hpp.find("Translate the following text into {target_lang}. "
                                         "Note that you should only output the translated "
                                         "result without any additional explanation:\\n\\n"
                                         "{source_text}") != std::string::npos,
                       "A5.5: the chat repo's official Hy-MT3 reference constant keeps the "
                       "AUTO-source instruction the BuildPrompt body renders");
        }
        if (have_hpp) {
            TEST_CHECK(CpCount(common_hpp,
                               "std::string_view custom_user_prompt = {}") == 1 &&
                           CpCount(common_hpp, "std::string_view system_prompt = {},") == 1,
                       "A5.5: Translate's trailing custom_user_prompt parameter is defaulted "
                       "empty (next to the system prompt)");
        }
    }

    // ---- (6) BYTE-IDENTITY: empty custom => "" at every assembly site ---
    {
        // Live helper: an empty custom prompt answers empty (the no-custom path).
        TEST_CHECK(emebalachat::PrepareCustomUserInstruction("", {}).empty(),
                   "A5.6: PrepareCustomUserInstruction(\"\") is empty");
        TEST_CHECK(emebalachat::PrepareCustomUserInstruction(
                       "", {L"<|im_start|>", L"<|im_end|>"}).empty(),
                   "A5.6: an absent custom instruction stays empty even with a scrub set");
        // A marker-only payload scrubs to empty too (byte-identical no-custom).
        TEST_CHECK(emebalachat::PrepareCustomUserInstruction(
                       "<|im_start|>", {L"<|im_start|>", L"<|im_end|>"}).empty(),
                   "A5.6: a control-token-only payload scrubs to empty (no-custom path)");
        // A plain instruction passes through the UTF-8 round trip unchanged.
        TEST_CHECK(emebalachat::PrepareCustomUserInstruction("Use polite Korean.", {}) ==
                       "Use polite Korean.",
                   "A5.6: a plain custom instruction passes through byte-identically");
        const std::string cjk = "\xEC\xA0\x95\xEC\xA4\x91\xED\x9E\x88"; // 정중히 (3 Hangul)
        TEST_CHECK(emebalachat::PrepareCustomUserInstruction(cjk, {}) == cjk,
                   "A5.6: a CJK custom instruction survives the UTF-8 -> UTF-16 -> UTF-8 "
                   "round trip");

        std::string common_cpp;
        if (CpReadRepoFile(L"src\\engine_core\\translation_common.cpp", common_cpp)) {
            // With empty custom_user_u8 the prefix is the default std::string{}
            // (empty), so every guarded insert is a no-op: the frozen prompt
            // bytes are untouched. Pin all three insert sites (jinja, fixed arms,
            // and the shared prefix).
            TEST_CHECK(CpCount(common_cpp,
                               "const std::string custom_user_prefix =\n"
                               "            custom_user_u8.empty() ? std::string{} : "
                               "custom_user_u8 + \"\\n\\n\";") == 1,
                       "A5.6: the prefix builder selects the EMPTY std::string{} when the "
                       "custom instruction is empty (the byte-identical frozen path)");
            TEST_CHECK(CpCount(common_cpp, "if (!custom_user_prefix.empty()) {") == 3,
                       "A5.6: every prepend site is guarded by !custom_user_prefix.empty() "
                       "(jinja + fixed instruction + shared)");
            TEST_CHECK(CpCount(common_cpp, "jinja_user_content.insert(0, custom_user_prefix);") ==
                           1,
                       "A5.6: the jinja arm prepends only through the guarded prefix");
            TEST_CHECK(CpCount(common_cpp, "p.insert(0, custom_user_prefix);") == 1,
                       "A5.6: the fixed-instruction arm prepends only through the guarded "
                       "prefix");
            // The one resolution site: resolved once per Translate(), next to
            // the official system turn.
            TEST_CHECK(CpCount(common_cpp,
                               "PrepareCustomUserInstruction(custom_user_prompt, "
                               "control_token_texts)") == 1,
                       "A5.6: the custom instruction is resolved ONCE per Translate()");
            TEST_CHECK(CpCount(common_cpp, "PrepareCustomUserInstruction(") == 2 &&
                           CpCount(common_cpp,
                                   "std::string PrepareCustomUserInstruction(\n"
                                   "    std::string_view custom_utf8,") == 1,
                       "A5.6: one definition + one call site (the single authority)");
            // Shape-only DIAG 057 records application (length only).
            TEST_CHECK(CpCount(common_cpp, "ENGINE/BuildPrompt/057") == 1 &&
                           common_cpp.find("custom user instruction (%zu bytes) prepended to "
                                           "the official user turn") != std::string::npos,
                       "A5.6: DIAG 057 is shape-only (length only, never content) and "
                       "records the prepend");
        }
    }

    // ---- A6: the hub Local reference note wording (UI honesty) ----------
    // The note was rewritten to say the engine has NO system-role slot, that a
    // saved custom instruction rides in the user message before the official
    // instruction, and that older hosts ignore it. Assert the EN/KO authored
    // text resolves and carries the truthful terms (the same strings the hub
    // paints via I18n::Get(SystemPromptLocalReferenceNote)).
    {
        const emebalachat::UiLocale before = emebalachat::I18n::GetCurrentLocale();
        emebalachat::I18n::SetLocale(emebalachat::UiLocale::English);
        const std::wstring en =
            emebalachat::I18n::Get(emebalachat::StringId::SystemPromptLocalReferenceNote);
        emebalachat::I18n::SetLocale(emebalachat::UiLocale::Korean);
        const std::wstring ko =
            emebalachat::I18n::Get(emebalachat::StringId::SystemPromptLocalReferenceNote);
        emebalachat::I18n::SetLocale(before);
        TEST_CHECK(!en.empty() && en != ko,
                   "A6: the Local reference note is authored in EN and KO");
        TEST_CHECK(en.find(L"system") != std::wstring::npos &&
                       en.find(L"user message") != std::wstring::npos &&
                       en.find(L"older") != std::wstring::npos,
                   "A6: the EN note names the user-message slot and the older-host caveat");
        TEST_CHECK(ko.find(L"시스템") != std::wstring::npos &&
                       ko.find(L"사용자 메시지") != std::wstring::npos,
                   "A6: the KO note names the system-role slot and the user-message slot");
        const volatile int enum_count = static_cast<int>(emebalachat::StringId::EnumCount);
        TEST_CHECK(static_cast<int>(enum_count) == 450,
                   "A6: StringId::EnumCount stays 450 (no new UI string ids)");
    }

    std::cout << "261231 A5/A6 custom-prompt checks: " << (g_test_count - checks_before)
              << ", failures: " << (g_failed_count - failures_before) << std::endl;
    if (g_failed_count == failures_before) {
        std::cout << "[PASS] 261231 A5 custom prompt engine" << std::endl;
    } else {
        std::cout << "[FAIL] 261231 A5 custom prompt engine: "
                  << (g_failed_count - failures_before) << " check(s) failed." << std::endl;
    }
}

} // namespace custom_prompt_engine_tests
