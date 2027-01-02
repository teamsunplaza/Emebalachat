#pragma once
// ===========================================================================
// Wave-C (270101) modular test harness.
//
// Shared by tests/run_tests.cpp (the full CoreTests runner) and the four
// per-domain executables (tests_domain_core / _engine / _ui / _net).
// Everything the monolith runner's preamble and its cross-file helpers
// provided lives here exactly once:
//   * the shared project header preamble (same include order as the old
//     tests/run_tests.cpp top block, plus its mid-TU headers);
//   * runner state (g_test_count / g_failed_count), TEST_CHECK;
//   * the CTest [tag] filter registry (kRunnerSuiteTags / RUN_SUITE /
//     RunnerShouldRunSuite) - kept working per executable;
//   * capture scratch paths (TestCapturePath / EnsureTestCaptureDir);
//   * repo/source readers (ResolveRepoFile / ReadRepoSrc);
//   * helpers moved out of .inc files that other domains use
//     (UniqueTempDir / CountOccurrences / OccursAfter, LoadSource,
//     req048_detail readers, emebalachat prompt-plan declarations);
//   * FakeHost / TestPipeName / TestTokenPath / WriteTestToken,
//     WaitUntilMs / PumpThreadMessagesOnce, RunClipboardLiveCheck,
//     ScopedLocalAppData (with the engine override bridge);
//   * the hidden-desktop wrapper (namespaces emebala_hidden_desktop,
//     MaybeReexecOnHiddenDesktop) and the domain runner prologue/epilogue.
// ===========================================================================

// ---- shared include preamble (moved verbatim from tests/run_tests.cpp) ----
#include "../src/config.hpp"
#include "../src/ui/system_prompt_editor_core.hpp" // 261231 FIX 8: golden pin renders the real official reference
#include "diag_logger.hpp"  // 270102 E4-A: canonical Emebala_common header
#include "unicode_utils.hpp"  // 270102 E4-A: canonical Emebala_common header
#include "../src/bidi_utils.hpp"
#include "../src/smart_bypass.hpp"
// 261116_0003 P4 (language-menu redesign): the CLDR-derived alias matrix
// (generated language_alias.cpp) + the header-inline folding matcher that the
// P5 search palette consumes.
#include "../src/language_alias.hpp"
#include "../src/sound.hpp"
#include "../src/win32_input.hpp"
#include "../src/google_translate.hpp"
#include "../src/openai_compatible_client.hpp" // REQ-045 P4-3: OpenAI Compatible engine
#include "../src/engine.hpp"
#include "../src/i18n.hpp"
#include "../src/ui/badge.hpp"
#include "../src/ui/badge_transient.hpp" // REQ-013: transient drag-pair badge guard
#include "../src/ui/drag_icon.hpp"
#include "../src/ui/dpi.hpp"
#include "../src/ui/tooltip.hpp"
#include "../src/explain_coordinator.hpp" // 261226_0001 Wave 2 Unit E: Explain policy core
#include "../src/ui/explain_popover_window.hpp" // 261226_0001 Wave 2 Unit E: Explain popover
#include "../src/ui/about_window.hpp"
#include "../src/ui/tutorial_window.hpp" // 261226_0001 F6: first-run interactive tutorial
// 261116_0003 P5 (language-menu redesign): the shared searchable language
// picker. SECTION A (the pure logic the P5 suite drives) is header-inline; the
// window half of the module is never entered by this runner.
#include "../src/ui/language_search_palette.hpp"
#include "../src/ui/tray.hpp" // 261116_0003 P6a fix round (PR6-02a): TrayLanguageEngineFor four-arm pin
#include "../src/ui/asset_loader.hpp"
#include "../src/ui/layered_renderer.hpp" // REF-3.6: shared renderer ownership pins
#include "../src/version.hpp"
#include "../src/mouse_hook.hpp"
#include "../src/hook.hpp"
#include "../src/worker.hpp"
#include "vulkan_guard.hpp"  // 270102 E4-A: canonical Emebala_common header // P5-F1: delay-load SEH guard probe/stub seam
#include "single_slot_worker.hpp" // D2 (session 260910_0007): shared worker template (engine repo since U7)
// 261111_0001 U7 (v0.10.7 engine split): the engine headers below live in the
// shared engine repo (EMEBALA_ENGINE_DIR); they resolve through the engine
// libraries' PUBLIC include dirs (Emebala_engine_host / Emebalachat_engine_core
// / Emebalachat_host_v2 linked by this runner) — hence the bare-name form.
#include "engine_host_protocol.hpp" // REQ-043: frozen shared-host wire protocol helpers
#include "worker_protocol.hpp"      // REQ-043 (M6 T3): second frozen contract (orchestrator<->worker)
#include "host_v2_worker_manager.hpp" // REQ-043 (M6 T3): worker lifecycle manager (seam-injectable)
#include "engine_host_client.hpp"   // REQ-043: reference client (+ test seam)
// 261119 E1-B2a fix R19-01: Chat's explicit hello identity (kChatEngineHostIdentity)
// lives next to the REQ-060 seam declarations in the app's engine.hpp.
#include "../src/engine.hpp"
#include "engine_host_registry.hpp"   // REQ-043 (M6 T2): registry.json parser
#include "engine_host_manifest.hpp"   // REQ-043 (M6 T2): manifest.json parser + verifiers
#include "engine_host_components.hpp" // REQ-043 (M6 T2): components.json parser + rule A
#include "engine_host_bootstrap_client.hpp" // REQ-005 (M6 T6): repair bootstrapper
#include "engine_host_paths.hpp" // M7 A-1: per-family worker-manifest naming scheme helpers
#include "engine_host_config_reader.hpp" // REQ-046 P4-2: host boot config reader (C1 gate, linkable)
#include "engine_host_client_policy.hpp" // REQ-CP (T1): per-client engine policy resolver (pure core)
// 261119 E1-B2b fix R19-15c: the hello-id canonicalizer's home header. The
// lockstep-parity suite below is the standing control the two canonicalizer
// comments cite, so this include is load-bearing (not a transitive accident).
#include "engine_host_client_identity.hpp"
#include "translation_chunker.hpp"  // v0.10.9 (261121_0001 U-A, C1): shared 4-tier translation chunker (engine repo)
#include "engine_host_budget.hpp"   // v0.10.9 (261121_0001 U-A, C3): chunked-request IPC budget formulas (engine repo)
// 261116_0003 P3 fix round 3 (PR3-03): the engine script table moved to this
// top include block so the B1 RTL suite (which runs BEFORE the WS2 .inc is
// included) can read TargetScriptClasses for its data-driven Arabic-script
// pin. It was a mid-TU include inside ws2_capture_tests.inc; pragma-once, so
// nothing about the WS2 drift pins changes.
#include "engine_core/translation_common.hpp"
#include "../src/ui/openai_settings_window.hpp" // REQ-046 P4-3: TemplateBuilder (Tech Gate 필수-5)

#include <algorithm> // R6 B1: uniqueness check on concurrent generations
#include <atomic>
#include <cctype>
#include <chrono>
#include <condition_variable> // D2: SingleSlotWorker harness gate
#include <cstdint> // W6/C3: uint8_t/uint32_t ICO fixture builder
#include <cstdio> // REQ-043: swprintf (fake-host pipe names)
#include <cstdlib> // REQ-046 P4-3: _dupenv_s (secure getenv for the mock port)
#include <filesystem>
#include <fstream>
#include <functional> // 261122_0001 B-U6fix: the dropped-width plan's measurer type
#include <future> // D2: promise/future seam for the re-entrant Submit deadlock test
#include <iostream>
#include <io.h> // 261226_0001 R09 hardening: fd-level stderr capture for the arm DIAG
#include <iomanip> // REQ-005 (M6 T6): std::setw/std::setfill in the bootstrap mock hash
#include <map>     // REQ-005 (M6 T6): MockHash digest map
#include <random>  // 260926_0009: pinned-seed shuffle for the open-wait race simulation
#include <regex>   // 261205_0001 FP1 test-close: Pascal comment stripping (bt8 external scanner)
#include <sstream> // P5-F1: diag log proof (TestVulkanGuard 3b) reads a log stream
#include <string>
#include <thread>
#include <type_traits> // R6 B3: static_assert pins on accessor signatures
#include <vector>

// Mid-TU headers of the old monolith runner, lifted here so every domain TU
// compiles its .inc subset against the same declarations.
#include "host_v2_session.hpp"
#include "host_v2_scheduler.hpp"
#include "host_v2_health.hpp"
#include "host_v2_asr_relay.hpp" // P2-1 stabilization: pure asr relay claim
#include "host_v2_translate_pool.hpp"
#include "engine_core/engine_core_helpers.hpp"
#include "engine_host_vram_gate.hpp"
#include "engine_core/jinja_chat_render.hpp"
#include "repair_consent_filter.hpp"
#include "../src/update_checker.hpp"
#include "../src/model_downloader.hpp"
#include "../src/ui/dwrite_helpers.hpp" // delta re-review D-02: IsPointInRect empty-rect pin
#include "../src/ui/settings_hub_window.hpp"

using namespace emebalachat;

// ---- runner state ----------------------------------------------------------
extern int g_test_count;
extern int g_failed_count;

#define TEST_CHECK(expr, msg) \
    do { \
        g_test_count++; \
        if (!(expr)) { \
            std::cerr << "[FAIL] Line " << __LINE__ << ": " << (msg) << " (" #expr ")" << std::endl; \
            g_failed_count++; \
        } \
    } while (0)

// ---- CTest [tag] filter (270101 FIX-075) -----------------------------------
struct RunnerSuiteTag {
    const char* suite;  // bare suite function name called from main()
    const char* tag;    // tag that selects it
};
inline constexpr RunnerSuiteTag kRunnerSuiteTags[] = {
    // [translate-pool] — Plan-B B-T1 pool machinery + B-T5 fast-path + B-T5
    // client-visible-identity structural pin (all translate-pool suites).
    {"TestTranslatePool", "translate-pool"},
    {"TestTranslatePoolFastPathReqB010", "translate-pool"},
    {"TestTranslatePoolClientVisibleIdentity", "translate-pool"},
    // [vram-gate] — Plan-B B-T2 host-side per-spawn VRAM gate + RT-C MT
    // worker VRAM auto-gate pure decision matrix.
    {"TestVramGate", "vram-gate"},
    {"TestRtCMtGpuVramGate", "vram-gate"},
    // [installer] — the Chat installer pins (B-T8 model bundling, B-T9 upgrade
    // safety, M7 A-2/A-3 registry merge + uninstall protection, M7 A-7/A-8
    // setup-gate mutex + naming, R3-03 display-gate determinism).
    {"TestBt8InstallerModelBundling", "installer"},
    {"TestBt9InstallerUpgradeSafety", "installer"},
    {"TestM7RegistryMergeUninstall", "installer"},
    {"TestM7SetupGateMutex", "installer"},
    {"TestDisplayGateDeterminismPins", "installer"},
};
inline std::vector<std::wstring> g_runner_filters;
inline int g_runner_skipped_suites = 0;
inline int g_runner_ran_suites = 0;

std::string NormalizeRunnerTagText(const std::string& in);
const char* RunnerTagForCall(const std::string& call_name);
bool ParseRunnerFilterArg(const std::wstring& arg, std::wstring* tag_out,
                          bool* known_out);
bool RunnerShouldRunSuite(const char* call_name);

// The RUN_SUITE macro: main() registers each suite through it. "Name" is the
// suite's function name, used to look up its tag via RunnerTagForCall. With no
// active filter the body always executes; with filters, only suites whose
// registered tag matches run, and the skip count is reported at run end.
// A plain `if` over the call-site compound statement: no loop, no extra control
// flow, and the original suite call statement is unchanged.
#define RUN_SUITE(call_name) \
    if (RunnerShouldRunSuite(call_name))

// ---- capture scratch helpers (270101 FIX-075 Finding 3) --------------------
std::wstring TestCapturePath(const wchar_t* rel);
std::filesystem::path TestCaptureDirOf(const wchar_t* rel);
void EnsureTestCaptureDir(const wchar_t* rel);
int AuthoredUiLocaleCount();

// ---- repo/source readers (L1 portability) ----------------------------------
std::filesystem::path ResolveRepoFile(const std::wstring& rel);
bool ReadRepoSrc(const wchar_t* rel, std::string& out);

// 270101 WAVE-D Phase 3: the controller-window TU. ControllerWndProc, its
// handler band and the GUI-thread helpers it calls moved out of main.cpp, so
// pins that slice between handler anchors read this TU instead. The handler
// ORDER inside the procedure is unchanged, so order pins survive the switch.
inline bool ReadAppControllerSrc(std::string& out) {
    return ReadRepoSrc(L"src\\app_controller.cpp", out);
}

// The "GUI entry" unit as one text: main.cpp plus the controller TU it
// registers (and that TU's header, which carries the WM_APP id band). Presence
// pins use this when the statement they police may live in either TU; ORDER
// pins must stay on the single file that holds both of their anchors.
inline std::string ReadGuiEntryText() {
    std::string main_src, controller_src, controller_hpp;
    ReadRepoSrc(L"src\\main.cpp", main_src);
    ReadRepoSrc(L"src\\app_controller.cpp", controller_src);
    ReadRepoSrc(L"src\\app_controller.hpp", controller_hpp);
    return main_src + "\n" + controller_src + "\n" + controller_hpp;
}

// ---- shared live-clipboard check helper (moved from run_tests.cpp) ---------
template <typename Body>
void RunClipboardLiveCheck(const char* label, Body&& body,
                           const char* const* skip_reason = nullptr) {
    for (int attempt = 0; attempt < 2; ++attempt) {
        if (body()) {
            return;
        }
        if (attempt == 0) {
            std::cout << "[NOTE] " << label
                      << ": a foreign clipboard write moved the sequence; retrying once from a "
                         "fresh baseline." << std::endl;
            ::Sleep(150);
        }
    }
    const char* reason = (skip_reason != nullptr && *skip_reason != nullptr)
                             ? *skip_reason
                             : "external clipboard contention (a foreign sequence drift was "
                               "observed on both attempts)";
    std::cout << "[SKIP] " << label << ": " << reason
              << "; the assertion was not evaluated." << std::endl;
}

// ---- helpers shared across domains (moved from run_tests.cpp/.inc) --------
namespace emebala_test_helpers {

// Moved from the monolith runner's anonymous namespace (hook/UI suites).
// Waits (bounded) until pred() is true. Returns true if it became true.
template <typename Pred>
bool WaitUntilMs(Pred pred, uint32_t timeout_ms) {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeout_ms);
    while (std::chrono::steady_clock::now() < deadline) {
        if (pred()) {
            return true;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    return pred();
}

// Pump every currently-queued message of THIS thread exactly once (the test
// main thread owns the message windows used for the marshal tests).
inline void PumpThreadMessagesOnce() {
    MSG m = {};
    while (::PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) {
        ::TranslateMessage(&m);
        ::DispatchMessageW(&m);
    }
}

// Moved from 261128_main_runtime_tests.inc (anonymous namespace) - the hub
// suites call these unqualified.
inline int CountOccurrences(const std::string& haystack, const std::string& needle) {
    int n = 0;
    for (std::size_t at = haystack.find(needle); at != std::string::npos;
         at = haystack.find(needle, at + needle.size())) {
        ++n;
    }
    return n;
}

// True when `needle` occurs in `haystack` AFTER `after` (both must be found).
inline bool OccursAfter(const std::string& haystack, const std::string& needle,
                         const std::string& after) {
    const std::size_t after_at = haystack.find(after);
    if (after_at == std::string::npos) {
        return false;
    }
    return haystack.find(needle, after_at) != std::string::npos;
}

inline std::string UniqueTempDir(const char* tag) {
    std::error_code ec;
    const auto base = std::filesystem::temp_directory_path(ec);
    if (ec) {
        return {};
    }
    for (int attempt = 0; attempt < 64; ++attempt) {
        const auto candidate =
            base / ("emebala_main_runtime_" + std::string(tag) + "_" +
                    std::to_string(::GetCurrentProcessId()) + "_" +
                    std::to_string(attempt));
        if (std::filesystem::create_directories(candidate, ec)) {
            return candidate.string();
        }
    }
    return {};
}

// Moved from the monolith runner's anonymous namespace: the in-process
// scripted engine-host fake + its pipe/token helpers (REQ-043 M6).
// REQ-043 in-process fake host: one named-pipe connection scripted per §5.4
// fallback-matrix scenario. It speaks the frozen wire protocol through the
// same enginehost helpers the real host uses, proving client interop
// headlessly. Overlapped accept + stop event so tests that never connect can
// still shut the server thread down (a plain blocking ConnectNamedPipe would
// deadlock the join).
class FakeHost {
public:
    // hello_mode: 0 = welcome (welcome_sha), 1 = error (hello_error_code).
    // R1-11 (session 261029_0001, v0.10.4 sweep): translate_delay_ms holds the
    // result frame back for N ms, giving an in-flight window a test can observe
    // deterministically (translate_seen() tells it the request already arrived).
    // Default 0 keeps every pre-existing call site byte-identical.
    FakeHost(std::wstring pipe_name,
             int hello_mode,
             std::string welcome_sha,
             std::string hello_error_code,
             std::string translate_status,
             std::string translate_text,
             bool close_after_hello,
             int translate_delay_ms = 0)
        : pipe_name_(std::move(pipe_name))
        , hello_mode_(hello_mode)
        , welcome_sha_(std::move(welcome_sha))
        , hello_error_code_(std::move(hello_error_code))
        , translate_status_(std::move(translate_status))
        , translate_text_(std::move(translate_text))
        , close_after_hello_(close_after_hello)
        , translate_delay_ms_(translate_delay_ms) {
        stop_event_ = ::CreateEventW(nullptr, TRUE, FALSE, nullptr);
        accept_event_ = ::CreateEventW(nullptr, TRUE, FALSE, nullptr);
        // Create the pipe SYNCHRONOUSLY on the constructing thread: the
        // instance must exist before Start() returns so the client can never
        // outrun the server thread's CreateNamedPipe (an early race showed
        // intermittent ERROR_FILE_NOT_FOUND across the retry window).
        pipe_ = ::CreateNamedPipeW(
            pipe_name_.c_str(), PIPE_ACCESS_DUPLEX | FILE_FLAG_OVERLAPPED,
            PIPE_TYPE_MESSAGE | PIPE_READMODE_MESSAGE,
            1, (1u << 20) + 4, (1u << 20) + 4, 0, nullptr);
        served_ = (pipe_ != INVALID_HANDLE_VALUE);
    }
    ~FakeHost() {
        if (stop_event_) ::CloseHandle(stop_event_);
        if (accept_event_) ::CloseHandle(accept_event_);
        if (pipe_ && pipe_ != INVALID_HANDLE_VALUE) ::CloseHandle(pipe_);
    }
    FakeHost(const FakeHost&) = delete;
    FakeHost& operator=(const FakeHost&) = delete;

    void Stop() { if (stop_event_) ::SetEvent(stop_event_); }

    std::thread Start() { return std::thread([this] { Serve(); }); }

    bool served() const { return served_; }
    bool hello_seen() const { return hello_seen_; }
    int results_sent() const { return results_sent_; }
    // R1-11: true once a translate frame has been parsed (the client is then
    // blocked awaiting the result until translate_delay_ms elapses) — the
    // deterministic "request is in flight" observation point.
    bool translate_seen() const { return translate_seen_.load(std::memory_order_acquire); }
    // REQ-060: the model_id member of the LAST translate frame the host
    // parsed ("" when the client omitted the member) — the wire-level
    // observation point for the optional request pin.
    std::string last_translate_model_id() const { return last_translate_model_id_; }
    // 261119 E1-B2a fix R19-01: the hello frame this fake host received.
    std::string last_hello() const { return last_hello_; }

private:
    bool ReadFrame(std::string& json) {
        static thread_local std::vector<char> buf((1u << 20) + 4);
        OVERLAPPED ol = {};
        ol.hEvent = ::CreateEventW(nullptr, TRUE, FALSE, nullptr);
        if (!ol.hEvent) return false;
        DWORD read = 0;
        BOOL ok = ::ReadFile(pipe_, buf.data(), static_cast<DWORD>(buf.size()), &read, &ol);
        if (!ok && ::GetLastError() == ERROR_IO_PENDING) {
            ok = ::GetOverlappedResult(pipe_, &ol, &read, TRUE);
        }
        ::CloseHandle(ol.hEvent);
        if (!ok) return false;
        if (read < 4) return false;
        uint32_t len = 0;
        emebalachat::enginehost::FrameReadLengthPrefix(buf.data(), len);
        if (static_cast<size_t>(len) + 4 != read) return false;
        json.assign(buf.data() + 4, static_cast<size_t>(len));
        return true;
    }
    bool WriteFrame(const std::string& json) {
        std::string frame;
        emebalachat::enginehost::FrameEncode(json, frame);
        OVERLAPPED ol = {};
        ol.hEvent = ::CreateEventW(nullptr, TRUE, FALSE, nullptr);
        if (!ol.hEvent) return false;
        DWORD written = 0;
        BOOL ok = ::WriteFile(pipe_, frame.data(), static_cast<DWORD>(frame.size()), &written, &ol);
        if (!ok && ::GetLastError() == ERROR_IO_PENDING) {
            ok = ::GetOverlappedResult(pipe_, &ol, &written, TRUE);
        }
        ::CloseHandle(ol.hEvent);
        return ok && written == frame.size();
    }

    void Serve() {
        if (!served_) return; // ctor-time CreateNamedPipe failed

        OVERLAPPED ol = {};
        ol.hEvent = accept_event_;
        BOOL ok = ::ConnectNamedPipe(pipe_, &ol);
        if (!ok && ::GetLastError() == ERROR_IO_PENDING) {
            const HANDLE waits[2] = {accept_event_, stop_event_};
            if (::WaitForMultipleObjects(2, waits, FALSE, INFINITE) != WAIT_OBJECT_0) {
                return; // stopped before any client arrived
            }
            DWORD dummy = 0;
            if (!::GetOverlappedResult(pipe_, &ol, &dummy, TRUE)) return;
        } else if (!ok && ::GetLastError() != ERROR_PIPE_CONNECTED) {
            return;
        }
        hello_seen_ = true;

        std::string frame;
        if (!ReadFrame(frame)) return;
        // 261119 E1-B2a fix R19-01: the hello bytes are the observation point
        // for the app's explicit identity (no compiled-in default remains).
        last_hello_ = frame;
        if (hello_mode_ == 1) {
            WriteFrame(emebalachat::enginehost::BuildError(hello_error_code_));
            return; // close the "connection" with the handle
        }
        emebalachat::enginehost::WelcomeMsg w;
        w.protocol = 1;
        w.model = "Hy-MT2-1.8B-Q8_0";
        w.model_sha256 = welcome_sha_;
        w.capabilities = {"translate"};
        if (!WriteFrame(emebalachat::enginehost::BuildWelcome(w))) return;
        if (close_after_hello_) return; // host-down-mid-request scenario

        for (;;) {
            if (!ReadFrame(frame)) return;
            emebalachat::enginehost::JsonPairs fields;
            if (!emebalachat::enginehost::JsonParseObject(frame, fields)) return;
            const auto* op = emebalachat::enginehost::detail::FindField(fields, "op");
            if (!op) return;
            if (op->text == "translate") {
                emebalachat::enginehost::TranslateMsg m;
                if (!emebalachat::enginehost::ParseTranslate(frame, m)) return;
                last_translate_model_id_ = m.model_id; // REQ-060: wire observation
                emebalachat::enginehost::HostStatus st =
                    emebalachat::enginehost::HostStatus::EngineFailed;
                if (!emebalachat::enginehost::StatusFromString(translate_status_, st)) return;
                // R1-11: publish "a request is here" BEFORE the optional delay
                // so the test's in-flight window is deterministic rather than
                // a sleep-and-hope.
                translate_seen_.store(true, std::memory_order_release);
                if (translate_delay_ms_ > 0) {
                    ::Sleep(static_cast<DWORD>(translate_delay_ms_));
                }
                emebalachat::enginehost::ResultMsg r;
                r.id = m.id;
                r.status = st;
                r.text = translate_text_;
                if (!WriteFrame(emebalachat::enginehost::BuildResult(r))) return;
                ++results_sent_;
            } else if (op->text == "cancel") {
                continue; // §4.4: ignored for non-in-flight ids
            } else {
                return;
            }
        }
    }

    std::wstring pipe_name_;
    int hello_mode_;
    std::string welcome_sha_;
    std::string hello_error_code_;
    std::string translate_status_;
    std::string translate_text_;
    bool close_after_hello_;
    int translate_delay_ms_ = 0; // R1-11: result-frame hold-back (in-flight window)
    HANDLE pipe_ = nullptr;
    HANDLE stop_event_ = nullptr;
    HANDLE accept_event_ = nullptr;
    bool served_ = false;
    bool hello_seen_ = false;
    std::string last_hello_; // 261119 E1-B2a: verbatim hello frame (wire pin)
    int results_sent_ = 0;
    std::atomic<bool> translate_seen_{false}; // R1-11: a translate frame arrived
    std::string last_translate_model_id_; // REQ-060: last parsed translate model_id
};

inline std::wstring TestPipeName(int n) {
    wchar_t buf[96] = {0};
    swprintf(buf, sizeof(buf) / sizeof(buf[0]),
             L"\\\\.\\pipe\\emebala-test-req043-%d-%lu", n,
             static_cast<unsigned long>(::GetCurrentProcessId()));
    return buf;
}

inline std::filesystem::path TestTokenPath(int n) {
    return std::filesystem::temp_directory_path() /
           (std::string("eme_req043_token_") + std::to_string(n));
}

inline void WriteTestToken(const std::filesystem::path& p) {
    std::ofstream f(p, std::ios::binary | std::ios::trunc);
    f << "0123456789abcdef0123456789abcdef\n";
}

} // namespace emebala_test_helpers
using namespace emebala_test_helpers;

// ---- ScopedLocalAppData (with the engine-repo override bridge) ------------
class ScopedLocalAppData {
public:
    explicit ScopedLocalAppData(const std::filesystem::path& path) {
        size_t size = 0;
        _wgetenv_s(&size, nullptr, 0, L"LOCALAPPDATA");
        had_previous_ = size > 1;
        if (had_previous_) {
            previous_.resize(size);
            _wgetenv_s(&size, previous_.data(), size, L"LOCALAPPDATA");
            while (!previous_.empty() && previous_.back() == L'\0') previous_.pop_back();
        }
        _wputenv_s(L"LOCALAPPDATA", path.c_str());
        // 270101 W1R-DRIFT-08 bridge: the engine-repo store readers
        // (registry/components/manifest) resolve the KNOWN FOLDER first and
        // never see the env redirect above, so every fixture staged through
        // this guard was invisible to them. Drive the engine-repo test
        // override with the same root (production resolution is untouched).
        emebalachat::enginehost::SetLocalAppDataRootOverrideForTest(path.c_str());
    }
    ~ScopedLocalAppData() {
        emebalachat::enginehost::SetLocalAppDataRootOverrideForTest(nullptr);
        _wputenv_s(L"LOCALAPPDATA", had_previous_ ? previous_.c_str() : L"");
    }
    ScopedLocalAppData(const ScopedLocalAppData&) = delete;
    ScopedLocalAppData& operator=(const ScopedLocalAppData&) = delete;
private:
    bool had_previous_;
    std::wstring previous_;
};

// ---- hidden-desktop wrapper (261226_0001, AGENTS.md hidden-desktop) --------
namespace emebala_hidden_desktop {

// Wave-C (270101) parallel-ctest isolation: the hidden desktop is UNIQUE per
// parent process (L"emebala-tests-" + decimal GetCurrentProcessId()), so two
// concurrently running test executables never share one desktop.
inline constexpr wchar_t kDesktopNamePrefix[] = L"emebala-tests-";
inline constexpr wchar_t kMarkerSwitch[] = L"--on-emebala-test-desktop";
inline constexpr wchar_t kKillSwitchEnv[] = L"EMEBALA_TEST_HEADLESS";
inline constexpr wchar_t kProbeSwitch[] = L"--emebala-desktop-probe";
// DESKTOP_READOBJECTS | DESKTOP_CREATEWINDOW | DESKTOP_ENUMERATE |
// DESKTOP_WRITEOBJECTS. No DESKTOP_SWITCHDESKTOP: the desktop is never made
// the input desktop.
inline constexpr DWORD kDesktopAccess = 0x0001 | 0x0002 | 0x0040 | 0x0080;

// Full per-process desktop name: kDesktopNamePrefix + decimal pid.
std::wstring DesktopNameForProcess(DWORD pid);
std::wstring QueryDesktopName(HDESK desktop = nullptr);
std::wstring QuoteArg(const std::wstring& arg);
std::wstring SelfExePath();
int SpawnSelfAndWait(const wchar_t* desktop, const std::vector<std::wstring>& args,
                     std::wstring* detail);
bool MaybeReexecOnHiddenDesktop(int* exit_code);

} // namespace emebala_hidden_desktop

// ---- helpers moved out of .inc files (shared across domains) ----------------
namespace account_auth_test_detail {

inline std::string LoadSource(const wchar_t* rel) {
    std::string out;
    if (!ReadRepoSrc(rel, out)) return std::string{};
    return out;
}

} // namespace account_auth_test_detail
// The suite functions live at global scope; pull the shared helper up.
using account_auth_test_detail::LoadSource;

namespace req048_detail {

// Moved from req048_template_tests.inc (used across domains).
inline constexpr WORD kComboCls  = 0x0085;

// Little-endian WORD/DWORD readers over the raw template buffer.
inline WORD ReadWord(const BYTE* p, size_t off) {
    return static_cast<WORD>(p[off] | (static_cast<WORD>(p[off + 1]) << 8));
}
inline DWORD ReadDword(const BYTE* p, size_t off) {
    return static_cast<DWORD>(ReadWord(p, off)) |
           (static_cast<DWORD>(ReadWord(p, off + 2)) << 16);
}
// Advances *off past a null-terminated wide string; returns the string.
inline std::wstring ReadString(const BYTE* p, size_t* off) {
    std::wstring s;
    for (;;) {
        const wchar_t ch = static_cast<wchar_t>(ReadWord(p, *off));
        *off += 2;
        if (ch == L'\0') break;
        s += ch;
    }
    return s;
}

} // namespace req048_detail

// Moved from req048_template_tests.inc: pure declaration-fold helpers and the
// reasoning-effort combo plan, defined at namespace scope in
// src/ui/openai_settings_window.cpp (Emebalachat_core).
namespace emebalachat {
std::vector<std::string> OpenAiDeclarationRowCodes();
std::vector<int> OpenAiDeclarationSelection(const std::vector<std::string>& declared,
                                            const std::vector<std::string>& rows);
std::vector<std::string> OpenAiDeclarationFromSelection(
    const std::vector<int>& selected, const std::vector<std::string>& rows);
std::vector<std::string> PlanReasoningEffortItems(
    const std::vector<std::string>& advertised_efforts);
} // namespace emebalachat

// ---- domain runner prologue / epilogue -------------------------------------
namespace emebala_test {

// Prints the console banner (title centred by leading spaces).
void PrintTestBanner(const char* title);
// Runs the shared runner prologue for a domain executable: repo CWD,
// optional process-helper switch, [tag] filter parse (exit 4 on unknown tag),
// hidden-desktop re-exec, watchdog, DPI/COM init, host-client sentinels,
// built-in model pin and banner. Returns false when *exit_code is final.
bool RunnerPrologue(const char* banner_title, bool (*early_helper)(int*),
                    int* exit_code);
// Prints the summary, uninitialises COM, joins the sound worker, applies
// the zero-suite tag-filter guard (exit 5) and returns the process code.
int RunnerEpilogue();

} // namespace emebala_test

// 261226_0001 (v0.10.14): the offscreen-show convention for tests that must
// present a real window (AGENTS.md Testing Strategy). Declared before the
// first .inc include so every suite body can call it.
#include "show_offscreen_helper.hpp"
