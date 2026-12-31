// 261231_P1 (Phase 1, group 1): pins for the five input-pipeline / clipboard
// fixes of the 261231 audit (FIX_SPEC.md 그룹 1).
//
//   FIX-001 (crash): ReadClipboardUnicodeText had no upper bound on the
//   owner-controlled GlobalSize before out.assign(ptr, len) (bad_alloc /
//   length_error on the worker thread) and the worker loop had no exception
//   boundary around ExecuteTask (std::terminate). The fix adds a 64 MiB
//   pre-assign cap (one pure predicate shared with these tests) and a
//   catch-all task boundary (RunWorkerTaskGuarded) that logs shape-only,
//   releases the busy publication and keeps the loop alive.
//
//   FIX-002 (deadlock): BackupClipboard called GetClipboardData under the open
//   clipboard on the worker thread; a hung delayed-render owner blocked it for
//   the OS's 30 s render timeout. The fix runs the unchanged snapshot capture
//   on a helper thread and bounds the caller's wait (production default
//   2000 ms, injectable seam); on timeout the backup fails with the empty
//   snapshot and the helper is abandoned until the OS timeout releases it.
//   The hung-owner behavioural pin below builds a real offscreen delayed-render
//   owner whose WM_RENDERFORMAT blocks, and proves BackupClipboard returns
//   inside the bounded wait.
//
//   FIX-003 (silent paste failure): PasteAndRestore discarded PasteSelection's
//   result. The fix propagates the failed chord ONLY AFTER its internal
//   restore path ran; the caller's no-paste contract (no ledger write, restorer
//   stays armed, REQ-R03 release required) is pinned as source + pure
//   predicates, and the propagation itself is exercised through the
//   SetPasteSelectionHookForTest seam (no synthetic clipboard chords).
//
//   FIX-004 (dead repair counter): consecutive_engine_failures_ was reset on
//   every non-empty capture, so the REQ-051 B-2 threshold of 3 was never
//   reachable. The capture reset is removed; the streak resets only at the
//   engine-success convergence and on a legitimate smart-bypass pass-through.
//
//   FIX-005 (foreign-window send-through): the nine early send-through arms
//   injected VK_RIGHT + Enter without a foreground check. All nine flow
//   through SendThroughWithNewlineTracking, whose new gate consumes the shared
//   pure predicate SendThroughForegroundGateOpen (mirrors the H1 final legs).
//
// Nothing here shows a window on the user's desktop (the one window fixture
// is an offscreen WS_POPUP that is never shown) and nothing injects synthetic
// input. The clipboard is backed up before and restored after each section.
#include <new>
#include <stdexcept>

namespace emebalachat {
// 261231_P1 seams defined in src/win32_input.cpp / src/worker.cpp at
// ::emebalachat scope (the headers are not owned by this unit).
bool ClipboardTextSizeWithinReadCap(SIZE_T byte_size);
void SetClipboardBackupRenderTimeoutMsForTest(DWORD timeout_ms);
DWORD ClipboardBackupRenderTimeoutMsForTest();
int ClipboardBackupStuckHelperCountForTest();
UINT ClipboardBackupLastTimeoutFormatForTest(); // 261231_P1 FIX-002 follow-up
void SetPasteSelectionHookForTest(bool (*hook)());
bool SendThroughForegroundGateOpen(HWND target_hwnd, HWND foreground_hwnd);
int SendThroughGateSkipProbeForTest(HWND target_hwnd); // 261231_P1 FIX-005 follow-up
bool RunWorkerTaskGuarded(const std::function<void()>& body, const char* stage_tag);
} // namespace emebalachat

namespace phase1_pipeline_test {

bool ReadSourceFile(const std::wstring& rel, std::string& out) {
    out.clear();
    const std::filesystem::path p = ResolveRepoFile(rel);
    if (p.empty()) return false;
    std::ifstream in(p, std::ios::binary);
    if (!in) return false;
    out.assign((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    return !out.empty();
}

std::size_t CountOcc(const std::string& hay, const std::string& needle) {
    std::size_t n = 0;
    std::size_t pos = 0;
    while ((pos = hay.find(needle, pos)) != std::string::npos) {
        ++n;
        pos += needle.size();
    }
    return n;
}

/// Substring between `begin_marker` (first occurrence) and `end_marker` (first
/// occurrence at/after the begin marker). Empty when either marker is missing.
std::string SliceBetween(const std::string& src, const std::string& begin_marker,
                         const std::string& end_marker) {
    const std::size_t begin = src.find(begin_marker);
    if (begin == std::string::npos) return std::string();
    const std::size_t end = src.find(end_marker, begin + begin_marker.size());
    if (end == std::string::npos || end <= begin) return std::string();
    return src.substr(begin, end - begin);
}

// ---- FIX-003 paste-chord seam hooks ---------------------------------------
bool g_paste_hook_result = false;
int g_paste_hook_calls = 0;
bool PasteHookFail() {
    ++g_paste_hook_calls;
    return false;
}
bool PasteHookSucceed() {
    ++g_paste_hook_calls;
    return true;
}

// ---- FIX-002 synthetic hung delayed-render clipboard owner ------------------
// A real window on its own thread that publishes a delayed-render
// CF_UNICODETEXT (SetClipboardData(fmt, nullptr)) and whose WM_RENDERFORMAT
// handler BLOCKS (like a hung owner UI thread) until the test releases it.
// The window is an offscreen WS_POPUP that is never shown.
struct HungDelayedRenderOwner {
    HWND hwnd = nullptr;
    DWORD tid = 0;
    std::thread thread;
    HANDLE release_render = nullptr;
    HANDLE ready = nullptr;
    std::atomic<int> render_requests{0};

    static LRESULT CALLBACK WndProc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
        if (msg == WM_NCCREATE) {
            const auto* cs = reinterpret_cast<const CREATESTRUCTW*>(lp);
            ::SetWindowLongPtrW(h, GWLP_USERDATA,
                                static_cast<LONG_PTR>(reinterpret_cast<intptr_t>(cs->lpCreateParams)));
            return TRUE;
        }
        if (msg == WM_RENDERFORMAT) {
            auto* self = reinterpret_cast<HungDelayedRenderOwner*>(
                reinterpret_cast<void*>(::GetWindowLongPtrW(h, GWLP_USERDATA)));
            if (self) {
                self->render_requests.fetch_add(1, std::memory_order_relaxed);
                if (self->release_render) {
                    // Hung owner: never renders while blocked. The 8 s ceiling
                    // is only a safety net; the test releases it explicitly.
                    ::WaitForSingleObject(self->release_render, 8000);
                }
            }
            return 0; // returns WITHOUT SetClipboardData -> render fails
        }
        return ::DefWindowProcW(h, msg, wp, lp);
    }

    void ThreadMain() {
        tid = ::GetCurrentThreadId();
        const HWND h = ::CreateWindowExW(0, L"Emebalachat_261231P1_HungRenderOwner", L"",
                                         WS_POPUP, -600, -600, 10, 10, nullptr, nullptr,
                                         ::GetModuleHandleW(nullptr), this);
        hwnd = h;
        if (h) {
            bool opened = false;
            for (int i = 0; i < 50 && !(opened = (::OpenClipboard(h) != FALSE)); ++i) {
                ::Sleep(10);
            }
            if (opened) {
                ::EmptyClipboard();
                ::SetClipboardData(CF_UNICODETEXT, nullptr); // delayed render
                ::CloseClipboard();
            }
        }
        ::SetEvent(ready);
        MSG msg{};
        while (::GetMessageW(&msg, nullptr, 0, 0) > 0) {
            ::TranslateMessage(&msg);
            ::DispatchMessageW(&msg);
        }
        if (h) {
            ::DestroyWindow(h);
        }
    }

    bool Start() {
        release_render = ::CreateEventW(nullptr, TRUE, FALSE, nullptr);
        ready = ::CreateEventW(nullptr, TRUE, FALSE, nullptr);
        if (!release_render || !ready) return false;
        WNDCLASSW wc{};
        wc.lpfnWndProc = &HungDelayedRenderOwner::WndProc;
        wc.hInstance = ::GetModuleHandleW(nullptr);
        wc.lpszClassName = L"Emebalachat_261231P1_HungRenderOwner";
        ::RegisterClassW(&wc); // repeat registration fails harmlessly
        thread = std::thread([this] { ThreadMain(); });
        if (::WaitForSingleObject(ready, 3000) != WAIT_OBJECT_0) return false;
        return hwnd != nullptr;
    }

    void Stop() {
        if (release_render) ::SetEvent(release_render);
        if (tid != 0) ::PostThreadMessageW(tid, WM_QUIT, 0, 0);
        if (thread.joinable()) thread.join();
        if (release_render) {
            ::CloseHandle(release_render);
            release_render = nullptr;
        }
        if (ready) {
            ::CloseHandle(ready);
            ready = nullptr;
        }
        hwnd = nullptr;
    }
};

// ---- FIX-001: clipboard text read cap (pure seam + source pin) -------------
void TestFix001CapGuard(const std::string& wi_src) {
    const SIZE_T cap = static_cast<SIZE_T>(64) * 1024 * 1024; // 64 MiB (FIX-001)
    TEST_CHECK(!emebalachat::ClipboardTextSizeWithinReadCap(0),
               "FIX-001: a zero-size clipboard block is refused (unchanged zero-size failure contract)");
    TEST_CHECK(emebalachat::ClipboardTextSizeWithinReadCap(1),
               "FIX-001: 1 byte is inside the cap");
    TEST_CHECK(emebalachat::ClipboardTextSizeWithinReadCap(cap - 1),
               "FIX-001: cap - 1 bytes is inside the cap (boundary)");
    TEST_CHECK(emebalachat::ClipboardTextSizeWithinReadCap(cap),
               "FIX-001: exactly cap bytes is inside the cap (boundary inclusive)");
    TEST_CHECK(!emebalachat::ClipboardTextSizeWithinReadCap(cap + 1),
               "FIX-001: cap + 1 bytes is refused (boundary)");
    TEST_CHECK(!emebalachat::ClipboardTextSizeWithinReadCap(cap * 2),
               "FIX-001: cap * 2 bytes is refused");
    TEST_CHECK(!emebalachat::ClipboardTextSizeWithinReadCap(static_cast<SIZE_T>(-1)),
               "FIX-001: a pathological SIZE_T-max block size is refused (no wrap)");

    if (wi_src.empty()) {
        TEST_CHECK(false, "FIX-001: src/win32_input.cpp must be readable for the cap-guard source pins");
        return;
    }
    const std::string reader = SliceBetween(
        wi_src, "bool ReadClipboardUnicodeText(std::wstring& out) {",
        "// W1/A2 (session 260910_0007): allocate a GMEM_MOVEABLE");
    TEST_CHECK(!reader.empty(), "FIX-001: ReadClipboardUnicodeText body is locatable");
    const std::size_t guard = reader.find("if (!ClipboardTextSizeWithinReadCap(sz)) {");
    const std::size_t lock = reader.find("::GlobalLock(hData)");
    const std::size_t assign = reader.find("out.assign(ptr, len);");
    TEST_CHECK(guard != std::string::npos && lock != std::string::npos &&
                   assign != std::string::npos && guard < lock && guard < assign,
               "FIX-001: the cap guard runs BEFORE GlobalLock and BEFORE out.assign(ptr, len)");
    TEST_CHECK(reader.find("kClipboardTextReadCapBytes") != std::string::npos,
               "FIX-001: the over-cap path logs the cap (shape-only DIAG) and returns false");
    TEST_CHECK(reader.find("out.clear()") == std::string::npos &&
                   reader.find("out.assign(") != std::string::npos,
               "FIX-001: the reader's untouched-out failure contract is preserved");
    // GetClipboardText delegates to the same guarded reader (same class).
    const std::string getter =
        SliceBetween(wi_src, "std::wstring GetClipboardText(DWORD timeout_ms) {",
                     "std::wstring GetClipboardDroppedFile");
    TEST_CHECK(getter.find("ReadClipboardUnicodeText(result)") != std::string::npos,
               "FIX-001: GetClipboardText inherits the guard through the shared reader");
}

// ---- FIX-001: worker task exception boundary (behaviour + source pins) -----
void TestFix001ExceptionBoundary(const std::string& worker_src) {
    bool ran_after = false;
    const bool threw_std = emebalachat::RunWorkerTaskGuarded(
        []() { throw std::runtime_error("test"); }, "phase1_test_runtime");
    TEST_CHECK(!threw_std, "FIX-001: a std::runtime_error inside a task is caught (task marked failed, nothing propagates)");
    const bool threw_bad_alloc = emebalachat::RunWorkerTaskGuarded(
        []() { throw std::bad_alloc(); }, "phase1_test_bad_alloc");
    TEST_CHECK(!threw_bad_alloc, "FIX-001: a std::bad_alloc inside a task is caught (the clipboard-allocation crash class)");
    const bool threw_non_std = emebalachat::RunWorkerTaskGuarded(
        []() { throw 42; }, "phase1_test_nonstd");
    TEST_CHECK(!threw_non_std, "FIX-001: a non-std exception inside a task is caught (catch-all arm)");
    const bool ok_run = emebalachat::RunWorkerTaskGuarded(
        [&ran_after]() { ran_after = true; }, "phase1_test_ok");
    TEST_CHECK(ok_run && ran_after,
               "FIX-001: the runner survives a throwing task and keeps executing later tasks (loop continues)");

    if (worker_src.empty()) {
        TEST_CHECK(false, "FIX-001: src/worker.cpp must be readable for the exception-boundary source pins");
        return;
    }
    const std::string guard_fn =
        SliceBetween(worker_src, "bool RunWorkerTaskGuarded(const std::function<void()>& body, const char* stage_tag) {",
                     "// S2 (session 260914_0001, design spec 222500");
    TEST_CHECK(!guard_fn.empty(), "FIX-001: RunWorkerTaskGuarded body is locatable");
    TEST_CHECK(guard_fn.find("catch (const std::exception& e)") != std::string::npos &&
                   guard_fn.find("catch (...)") != std::string::npos,
               "FIX-001: the boundary has both catch arms");
    TEST_CHECK(guard_fn.find("dynamic_cast<const std::bad_alloc*>(&e)") != std::string::npos &&
                   guard_fn.find("DIAG_F(\"WORKER/task exception: stage=%s class=%s") != std::string::npos,
               "FIX-001: the boundary logs shape-only (exception class + stage, via DIAG_F)");
    TEST_CHECK(worker_src.find("RunWorkerTaskGuarded([this, &task]() { ExecuteTask(task); }, \"ExecuteTask\")") !=
                   std::string::npos,
               "FIX-001: WorkerLoop runs ExecuteTask behind the boundary");
    TEST_CHECK(CountOcc(worker_src, "ExecuteTask(task);") == 1,
               "FIX-001: exactly ONE ExecuteTask invocation remains (inside the guarded lambda)");
    const std::size_t loop_pos = worker_src.find("void PipelineWorker::WorkerLoop(");
    const std::size_t loop_guard = worker_src.find("RunWorkerTaskGuarded(", loop_pos);
    const std::size_t loop_busy =
        worker_src.find("is_busy_.store(false, std::memory_order_release);", loop_pos);
    const std::size_t loop_hwnd =
        worker_src.find("busy_target_hwnd_.store(nullptr, std::memory_order_relaxed);", loop_pos);
    const std::size_t loop_log = worker_src.find("stage=task_end exception=1 busy_released=1", loop_pos);
    TEST_CHECK(loop_pos != std::string::npos && loop_guard != std::string::npos && loop_busy != std::string::npos &&
                   loop_hwnd != std::string::npos && loop_log != std::string::npos && loop_guard < loop_busy &&
                   loop_busy < loop_log,
               "FIX-001: the failure branch releases busy + busy target and logs the shape-only task_end");
}

// ---- FIX-004: repair streak reset moved to the success convergence ---------
void TestFix004FailureStreak(const std::string& worker_src) {
    // Sequence simulation against the ONE shared predicate: fail,fail,fail
    // reaches the threshold; fail,success,fail,fail resets and stays below.
    int streak = 0;
    auto on_fail = [&streak]() {
        ++streak;
        return EnterEngineFailureSurfacesModal(/*strict_local_status=*/false,
                                               /*local_leg_preferred=*/true, streak);
    };
    auto on_success = [&streak]() { streak = 0; };

    TEST_CHECK(!on_fail(), "FIX-004: failure 1 stays below the modal threshold");
    TEST_CHECK(!on_fail(), "FIX-004: failure 2 stays below the modal threshold");
    TEST_CHECK(on_fail(), "FIX-004: failure 3 reaches the REQ-051 B-2 modal threshold (reachable after the fix)");
    // Non-const local: rust the shared constexpr constant through a runtime
    // variable so the TEST_CHECK condition is not a compile-time constant
    // (keeps the test TU's warning budget at the baseline).
    int threshold = kEnterEngineFailureStreakThreshold;
    TEST_CHECK(threshold == 3, "FIX-004: the B-2 threshold constant stays 3");

    on_success();
    TEST_CHECK(streak == 0, "FIX-004: an engine success resets the streak");
    TEST_CHECK(!on_fail(), "FIX-004: after the reset failure 1 is below threshold again");
    TEST_CHECK(!on_fail(), "FIX-004: after the reset failure 2 is below threshold again");
    TEST_CHECK(on_fail(), "FIX-004: after the reset a fresh third consecutive failure surfaces");

    // fail, ok, fail, fail  ==  never reaches the threshold.
    int interleaved = 0;
    auto step = [&interleaved](bool success) {
        if (success) {
            interleaved = 0;
            return false;
        }
        ++interleaved;
        return EnterEngineFailureSurfacesModal(false, true, interleaved);
    };
    TEST_CHECK(!step(false), "FIX-004 seq: fail #1 below");
    TEST_CHECK(!step(true), "FIX-004 seq: ok resets");
    TEST_CHECK(!step(false), "FIX-004 seq: fail after ok is streak 1");
    TEST_CHECK(!step(false), "FIX-004 seq: second fail after ok is streak 2 (still below threshold)");
    TEST_CHECK(interleaved == 2, "FIX-004 seq: interleaved streak ends at 2, not 4");

    if (worker_src.empty()) {
        TEST_CHECK(false, "FIX-004: src/worker.cpp must be readable for the streak source pins");
        return;
    }
    // The capture-time reset is gone; the non-empty capture resets ONLY the
    // dropped-chord streak.
    const std::size_t drop_reset = worker_src.find("dropped_chord_streak_ = 0;");
    TEST_CHECK(drop_reset != std::string::npos, "FIX-004: the dropped-chord reset is still present");
    if (drop_reset != std::string::npos) {
        const std::string after = worker_src.substr(drop_reset, 220);
        TEST_CHECK(after.find("consecutive_engine_failures_ = 0") == std::string::npos,
                   "FIX-004: the capture-success arm no longer resets the engine-failure streak");
        const std::size_t capture_if = worker_src.rfind("if (!line.empty()) {", drop_reset);
        TEST_CHECK(capture_if != std::string::npos && drop_reset - capture_if < 40,
                   "FIX-004: dropped_chord_streak_ still resets in the non-empty capture arm");
    }
    TEST_CHECK(CountOcc(worker_src, "consecutive_engine_failures_ = 0;") == 2,
               "FIX-004: exactly TWO streak resets exist (engine-success convergence + smart-bypass pass-through)");
    // Engine-success convergence: the pre-existing :1475-1479 reset is kept
    // (not duplicated) next to the Ok callback signal.
    const std::size_t ok_signal = worker_src.find("engine_unavailable_cb_(TranslationStatus::Ok);");
    TEST_CHECK(ok_signal != std::string::npos, "FIX-004: the engine-success Ok signal is locatable");
    if (ok_signal != std::string::npos && ok_signal > 260) {
        const std::string before_ok = worker_src.substr(ok_signal - 260, 260);
        TEST_CHECK(before_ok.find("else if (!translated.empty()) {") != std::string::npos &&
                       before_ok.find("consecutive_engine_failures_ = 0;") != std::string::npos,
                   "FIX-004: the engine-success convergence keeps the non-empty-result streak reset");
    }
    // Smart-bypass pass-through reset.
    const std::size_t bypass_gate = worker_src.find("if (translate_decision_bypassed) {");
    TEST_CHECK(bypass_gate != std::string::npos, "FIX-004: the smart-bypass reset gate is present");
    if (bypass_gate != std::string::npos) {
        const std::string gate_body = worker_src.substr(bypass_gate, 140);
        TEST_CHECK(gate_body.find("consecutive_engine_failures_ = 0;") != std::string::npos,
                   "FIX-004: a legitimate smart-bypass pass-through resets the streak");
    }
    // The increment literal kept its shape for the existing REQ-051 pins.
    TEST_CHECK(CountOcc(worker_src, "++consecutive_engine_failures_") == 2,
               "FIX-004: both failure increments (strict local + EngineFailed) are unchanged");
}

// ---- FIX-005: foreground gate for the early send-through arms --------------
void TestFix005SendThroughForegroundGate(const std::string& worker_src) {
    const HWND fake_a = reinterpret_cast<HWND>(static_cast<intptr_t>(0x1000));
    const HWND fake_b = reinterpret_cast<HWND>(static_cast<intptr_t>(0x2000));
    TEST_CHECK(emebalachat::SendThroughForegroundGateOpen(nullptr, nullptr),
               "FIX-005: a null target keeps the helper's legacy allow-always contract");
    TEST_CHECK(emebalachat::SendThroughForegroundGateOpen(nullptr, fake_a),
               "FIX-005: a null target ignores the foreground (untargeted callers/tests unchanged)");
    TEST_CHECK(!emebalachat::SendThroughForegroundGateOpen(fake_a, nullptr),
               "FIX-005: a captured target with no foreground window skips the injection");
    TEST_CHECK(emebalachat::SendThroughForegroundGateOpen(fake_a, fake_a),
               "FIX-005: the target still being foreground allows the injection");
    TEST_CHECK(!emebalachat::SendThroughForegroundGateOpen(fake_a, fake_b),
               "FIX-005: a foreign foreground window (fast Alt-Tab) skips the injection");

    // Real hidden windows: identity, foreign window, and the same-root-owner
    // child tolerance (the same contract as IsSameWindowForInjection).
    HWND win_a = ::CreateWindowExW(0, L"STATIC", L"", WS_POPUP, -800, -800, 10, 10, nullptr, nullptr,
                                   ::GetModuleHandleW(nullptr), nullptr);
    HWND win_b = ::CreateWindowExW(0, L"STATIC", L"", WS_POPUP, -800, -800, 10, 10, nullptr, nullptr,
                                   ::GetModuleHandleW(nullptr), nullptr);
    TEST_CHECK(win_a != nullptr && win_b != nullptr,
               "FIX-005 fixture: two offscreen hidden windows created");
    if (win_a && win_b) {
        HWND child = ::CreateWindowExW(0, L"STATIC", L"", WS_CHILD, 0, 0, 5, 5, win_a, nullptr,
                                       ::GetModuleHandleW(nullptr), nullptr);
        TEST_CHECK(emebalachat::SendThroughForegroundGateOpen(win_a, win_a),
                   "FIX-005: real window identity allows");
        TEST_CHECK(!emebalachat::SendThroughForegroundGateOpen(win_a, win_b),
                   "FIX-005: a different real foreground window refuses");
        TEST_CHECK(child != nullptr &&
                       emebalachat::SendThroughForegroundGateOpen(win_a, child),
                   "FIX-005: a focused child of the same root owner still allows (root-owner tolerance)");
        if (child) ::DestroyWindow(child);
        // 261231_P1 (FIX-005 follow-up): a hidden window that is NOT the
        // foreground drives the helper's real gate-skip path (no synthetic
        // input is generated - the gate refuses before ReleaseSelectionOnce)
        // and the helper must report "not injected" to the ledger owners.
        const int skip_probe = emebalachat::SendThroughGateSkipProbeForTest(win_a);
        TEST_CHECK(skip_probe == 1,
                   "FIX-005 follow-up: a gate-skipped send-through reports NOT injected (1 = skip reported, 0 = falsely reported injected, -1 = target was foreground)");
    }
    if (win_a) ::DestroyWindow(win_a);
    if (win_b) ::DestroyWindow(win_b);

    if (worker_src.empty()) {
        TEST_CHECK(false, "FIX-005: src/worker.cpp must be readable for the gate source pins");
        return;
    }
    const std::string helper = SliceBetween(
        worker_src, "void SendThroughWithNewlineTracking(HWND target_hwnd, bool is_shift_enter,",
        "// 261121_0002 (T5) cancel-token scope guard");
    TEST_CHECK(!helper.empty(), "FIX-005: SendThroughWithNewlineTracking body is locatable");
    const std::size_t gate = helper.find("if (!SendThroughForegroundGateOpen(target_hwnd, ::GetForegroundWindow())) {");
    const std::size_t sample = helper.find("EditCaretTracker_SampleCaret(target_hwnd);");
    const std::size_t release = helper.find("ReleaseSelectionOnce();");
    const std::size_t send_enter = helper.find("SendEnterKey(is_shift_enter);");
    const std::size_t notify = helper.find("NotifySentNewline(target_hwnd, pre_caret);");
    TEST_CHECK(gate != std::string::npos && sample != std::string::npos && release != std::string::npos &&
                   send_enter != std::string::npos && notify != std::string::npos && gate < sample &&
                   sample < release && release < send_enter && send_enter < notify,
               "FIX-005: the single foreground gate precedes SampleCaret -> Release -> SendEnter -> Notify");
    TEST_CHECK(helper.find("WORKER/SendThroughWithNewlineTracking/001") != std::string::npos,
               "FIX-005: the skip is logged shape-only (target/fg pointers)");

    // All NINE early arms flow through the ONE helper (nothing else injects the
    // early VK_RIGHT + Enter): the inventory pins unchanged.
    TEST_CHECK(CountOcc(worker_src, "SendThroughWithNewlineTracking(task.target_hwnd") == 9,
               "FIX-005: all nine early send-through arms still call the helper");
    TEST_CHECK(CountOcc(worker_src, "SendThroughWithNewlineTracking(task.target_hwnd, task.is_shift_enter)") == 8,
               "FIX-005: eight two-arg arms plus the pre-sampled /039 promote arm");
    TEST_CHECK(CountOcc(worker_src, "SendThroughWithNewlineTracking(task.target_hwnd, task.is_shift_enter, now_caret)") == 1,
               "FIX-005: the ninth arm (/039 promote) keeps its pre-sampled caret form");
    TEST_CHECK(CountOcc(worker_src, "void SendThroughWithNewlineTracking(") == 1,
               "FIX-005: ONE helper definition gates every early arm");
    TEST_CHECK(CountOcc(worker_src, "SendThroughForegroundGateOpen(") == 4,
               "FIX-005: predicate definition + helper gate + bypass pre-gate + gate-skip test seam (4)");

    // 261231_P1 (FIX-005 follow-up): the helper reports whether it actually
    // injected, and the ledger mutations that assume a send are gated on it.
    {
        const std::size_t reset = helper.find("g_send_through_injected = false;");
        const std::size_t injected_true = helper.find("g_send_through_injected = true;");
        TEST_CHECK(reset != std::string::npos && injected_true != std::string::npos &&
                       reset < gate && notify < injected_true,
                   "FIX-005 follow-up: the helper resets the injection report before the gate and sets it only after NotifySentNewline");
        TEST_CHECK(worker_src.find("thread_local bool g_send_through_injected = false;") != std::string::npos &&
                       worker_src.find("bool SendThroughInjectedLastCall()") != std::string::npos,
                   "FIX-005 follow-up: the worker-thread-local injection report + accessor exist");

        // /039 promote arm: the ledger clear runs ONLY when the helper injected.
        const std::size_t promote_call =
            worker_src.find("SendThroughWithNewlineTracking(task.target_hwnd, task.is_shift_enter, now_caret);");
        const std::size_t promote_ret = worker_src.find("return;", promote_call);
        TEST_CHECK(promote_call != std::string::npos && promote_ret != std::string::npos &&
                       promote_ret > promote_call,
                   "FIX-005 follow-up: the /039 promote arm is locatable");
        if (promote_call != std::string::npos && promote_ret != std::string::npos &&
            promote_ret > promote_call) {
            const std::string promote_body = worker_src.substr(promote_call, promote_ret - promote_call);
            const std::size_t promote_gate = promote_body.find("if (SendThroughInjectedLastCall()) {");
            const std::size_t promote_else = promote_body.find("} else {", promote_gate == std::string::npos ? 0 : promote_gate);
            const std::size_t clear_target = promote_body.find("last_paste_target_ = nullptr;");
            const std::size_t clear_text = promote_body.find("last_paste_text_.clear();");
            const std::size_t clear_canonical = promote_body.find("last_paste_canonical_.clear();");
            const std::size_t clear_revision = promote_body.find("last_paste_type_target_revision_ = 0;");
            const std::size_t clear_offset = promote_body.find("last_paste_end_offset_ = kEditCaretUnknown;");
            TEST_CHECK(promote_gate != std::string::npos && promote_else != std::string::npos &&
                           promote_gate < promote_else && clear_target != std::string::npos &&
                           clear_text != std::string::npos && clear_canonical != std::string::npos &&
                           clear_revision != std::string::npos && clear_offset != std::string::npos &&
                           promote_gate < clear_target && clear_offset < promote_else,
                       "FIX-005 follow-up: the /039 ledger clear is gated on SendThroughInjectedLastCall (ledger preserved on a gate skip)");
            TEST_CHECK(promote_body.find("WORKER/ExecuteTask/067") != std::string::npos &&
                           promote_else != std::string::npos &&
                           promote_body.find("WORKER/ExecuteTask/067") > promote_else,
                       "FIX-005 follow-up: the skipped /039 clear logs shape-only in the else arm");
        }

        // Bypass arm: the re-anchor is pre-gated and rolled back when the
        // helper reports the injection was skipped.
        const std::size_t bypass_arm = worker_src.find("if (line.empty() || !should_translate) {");
        const std::size_t bypass_end = worker_src.find("// Indicate translating state on UI pill", bypass_arm);
        TEST_CHECK(bypass_arm != std::string::npos && bypass_end != std::string::npos &&
                       bypass_end > bypass_arm,
                   "FIX-005 follow-up: the smart-bypass arm is locatable");
        if (bypass_arm != std::string::npos && bypass_end != std::string::npos && bypass_end > bypass_arm) {
            const std::string bypass_body = worker_src.substr(bypass_arm, bypass_end - bypass_arm);
            const std::size_t pre_gate =
                bypass_body.find("if (SendThroughForegroundGateOpen(task.target_hwnd, ::GetForegroundWindow()) &&");
            const std::size_t reanchor = bypass_body.find("stage=ledger_maint decision=reanchor");
            const std::size_t helper_call =
                bypass_body.find("SendThroughWithNewlineTracking(task.target_hwnd, task.is_shift_enter);");
            const std::size_t applied = bypass_body.find("reanchor_applied = true;");
            const std::size_t rollback = bypass_body.find("if (reanchor_applied && !SendThroughInjectedLastCall()) {");
            const std::size_t text_store = bypass_body.find("last_paste_text_ = line;");
            const std::size_t canon_store = bypass_body.find("last_paste_canonical_ = line_canonical_reanchor;");
            const std::size_t rollback_text = bypass_body.find("last_paste_text_.assign(");
            const std::size_t rollback_canonical = bypass_body.find("last_paste_canonical_.assign(");
            TEST_CHECK(pre_gate != std::string::npos && reanchor != std::string::npos &&
                           pre_gate < reanchor && reanchor < text_store && text_store < canon_store &&
                           canon_store < applied && applied < helper_call,
                       "FIX-005 follow-up: the smart-bypass re-anchor is pre-gated by the foreground gate (no mutation on a known mismatch)");
            TEST_CHECK(helper_call != std::string::npos && rollback != std::string::npos &&
                           helper_call < rollback && rollback < rollback_text &&
                           rollback_text < rollback_canonical &&
                           bypass_body.find("WORKER/ExecuteTask/068") != std::string::npos &&
                           rollback_canonical < bypass_body.find("WORKER/ExecuteTask/068"),
                       "FIX-005 follow-up: a post-call gate skip rolls the re-anchor back (race path, .assign rollback)");
            // WS2 pin-compatible layout: the re-anchor log still precedes the
            // helper call (arm < reanchor < helper) and the two stores remain
            // adjacent (< 200 chars apart).
            TEST_CHECK(reanchor < helper_call && canon_store - text_store < 200,
                       "FIX-005 follow-up: the WS2 arm < reanchor < helper ordering and store adjacency stay intact");
        }
        // Existing ledger inventory pins stay green: three stores, two clears,
        // two revision resets (the rollback uses .assign and adds no store).
        TEST_CHECK(CountOcc(worker_src, "last_paste_text_ = ") == 3,
                   "FIX-005 follow-up: the S0 G6-4 three last_paste_text_ stores are unchanged");
        TEST_CHECK(CountOcc(worker_src, "last_paste_text_.clear()") == 2,
                   "FIX-005 follow-up: the two last_paste_text_.clear() sites are unchanged");
        TEST_CHECK(CountOcc(worker_src, "last_paste_type_target_revision_ = 0;") == 2,
                   "FIX-005 follow-up: the two revision resets are unchanged");
    }

    // The named arms: at least the nine call sites sit on the lines the audit
    // enumerated (independent of line numbers: the call sites precede their
    // return/ledger updates and the image-only R5-bypass arm is present).
    const std::size_t r5_fastpath = worker_src.find("stage=empty_capture decision=has_text0_fastpath");
    const std::size_t r5_helper = worker_src.find("SendThroughWithNewlineTracking(task.target_hwnd", r5_fastpath);
    TEST_CHECK(r5_fastpath != std::string::npos && r5_helper != std::string::npos &&
                   r5_helper - r5_fastpath < 1500,
               "FIX-005: the image-only R5-bypass arm (has_text=0 fastpath) routes through the gated helper");
}

// ---- FIX-003: PasteAndRestore failure propagation (behaviour + pins) --------
void TestFix003PasteFailurePropagation(const std::string& wi_src, const std::string& worker_src) {
    // Pure caller-contract pins: a failed paste keeps the restorer armed, keeps
    // the REQ-R03 release required, and preserves a same-window ledger.
    // (Runtime variables keep the shared constexpr predicates out of a
    // compile-time-constant `if` - the test TU has a warning budget.)
    const bool paste_failed = false;
    const bool restore_confirmed = true;
    const bool paste_attempted = true;
    const bool same_target = true;
    const bool ledger_has_text = true;
    TEST_CHECK(ClipboardRestorerStaysArmed(paste_failed, restore_confirmed),
               "FIX-003: pasted==false keeps the scope-exit restorer armed");
    TEST_CHECK(SelectionReleaseRequired(paste_failed),
               "FIX-003: pasted==false still requires the REQ-R03 selection release");
    TEST_CHECK(LedgerSurvivesNoPaste(paste_attempted, same_target, ledger_has_text),
               "FIX-003: a same-window paste attempt that injected nothing keeps the ledger");

    // Behavioural: inject the chord result through the seam (no real chords).
    ClipboardBackup ambient;
    const bool ambient_ok = BackupClipboard(ambient);
    const std::wstring original_text = L"261231_P1 original clipboard text";
    const std::wstring translated_text = L"261231_P1 translated text";
    TEST_CHECK(SetClipboardText(original_text), "FIX-003 fixture: original clipboard text written");
    ClipboardBackup original_backup;
    TEST_CHECK(BackupClipboard(original_backup) && original_backup.text.has_value() &&
                   *original_backup.text == original_text,
               "FIX-003 fixture: original clipboard backed up");

    g_paste_hook_calls = 0;
    emebalachat::SetPasteSelectionHookForTest(&PasteHookFail);
    bool restored_fail = false;
    const bool fail_result = PasteAndRestore(translated_text, original_backup, nullptr, &restored_fail);
    emebalachat::SetPasteSelectionHookForTest(nullptr);
    TEST_CHECK(!fail_result, "FIX-003: a failed PasteSelection makes PasteAndRestore return false (failure surfaced)");
    TEST_CHECK(g_paste_hook_calls == 1, "FIX-003: the seam was consulted exactly once (chord attempted once)");
    TEST_CHECK(restored_fail && GetClipboardText() == original_text,
               "FIX-003: the in-function restore path ran even though the chord failed (original clipboard back)");

    g_paste_hook_calls = 0;
    emebalachat::SetPasteSelectionHookForTest(&PasteHookSucceed);
    bool restored_ok = false;
    const bool ok_result = PasteAndRestore(translated_text, original_backup, nullptr, &restored_ok);
    emebalachat::SetPasteSelectionHookForTest(nullptr);
    TEST_CHECK(ok_result && restored_ok && GetClipboardText() == original_text,
               "FIX-003: a successful chord keeps the success path byte-identical (true + restore confirmed)");
    TEST_CHECK(g_paste_hook_calls == 1, "FIX-003: the success run consulted the seam once");

    if (ambient_ok) {
        // The fixture writes were raw Win32 calls: declare the live write as
        // ours so the cleanup restore is allowed to replay the ambient state.
        NoteOwnClipboardWrite();
        RestoreClipboard(ambient);
    } else {
        SetClipboardText(L"");
    }

    if (wi_src.empty() || worker_src.empty()) {
        TEST_CHECK(false, "FIX-003: win32_input.cpp / worker.cpp must be readable for the propagation pins");
        return;
    }
    const std::string body = SliceBetween(
        wi_src, "bool PasteAndRestore(std::wstring_view text, const ClipboardBackup& backup, HWND expected_target,",
        "void SendEnterKey(bool release_shift)");
    TEST_CHECK(!body.empty(), "FIX-003: PasteAndRestore body is locatable");
    const std::size_t chord = body.find("pasted = PasteSelection();");
    const std::size_t restore1 = body.find("RestoreClipboard(*restore_target)");
    const std::size_t fail_gate = body.find("if (ok && !pasted) {");
    const std::size_t fail_ret = body.find("return false;", fail_gate == std::string::npos ? 0 : fail_gate);
    const std::size_t final_ret = body.rfind("return ok;");
    TEST_CHECK(chord != std::string::npos && restore1 != std::string::npos && fail_gate != std::string::npos &&
                   chord < restore1 && restore1 < fail_gate && fail_ret != std::string::npos &&
                   final_ret != std::string::npos && fail_ret < final_ret,
               "FIX-003: chord result captured -> restore path runs unconditionally -> failure propagated after restore");
    TEST_CHECK(body.find("\n        PasteSelection();") == std::string::npos,
               "FIX-003: the discarded-result PasteSelection() call is gone");
    // The hook is the seam; the production chord fallback stays.
    TEST_CHECK(wi_src.find("return SendModifiedKey(VK_CONTROL, 'V');") != std::string::npos,
               "FIX-003: production PasteSelection still falls back to the real Ctrl+V chord");
    // Worker caller: the paste-success bookkeeping (restorer disarm + ledger
    // stamp) lives only inside `if (pasted) { ... }` - a false result skips it.
    const std::size_t paste_call =
        worker_src.find("pasted = PasteAndRestore(translated, backup, task.target_hwnd, &restore_ok);");
    const std::size_t if_pasted = worker_src.find("if (pasted) {", paste_call);
    const std::size_t pending = worker_src.find("pending_notify = pasted;", if_pasted);
    const std::size_t disarm =
        worker_src.find("restorer.active = ClipboardRestorerStaysArmed(pasted, restore_ok);", if_pasted);
    const std::size_t ledger = worker_src.find("last_paste_target_ = task.target_hwnd;", if_pasted);
    TEST_CHECK(paste_call != std::string::npos && if_pasted != std::string::npos && pending != std::string::npos &&
                   disarm != std::string::npos && ledger != std::string::npos &&
                   paste_call < if_pasted && disarm > if_pasted && disarm < pending && ledger > if_pasted &&
                   ledger < pending,
               "FIX-003: worker skips restorer disarm + ledger write on a false paste (all inside if (pasted))");
}

// ---- FIX-002: bounded delayed-render backup (behaviour + pins) -------------
void TestFix002BoundedBackup(const std::string& wi_src) {
    // Production default seam = 2000 ms (fresh process value before any seam).
    TEST_CHECK(emebalachat::ClipboardBackupRenderTimeoutMsForTest() == 2000,
               "FIX-002: production default render timeout is 2000 ms");

    ClipboardBackup ambient;
    const bool ambient_ok = BackupClipboard(ambient);

    HungDelayedRenderOwner owner;
    const bool owner_started = owner.Start();
    TEST_CHECK(owner_started, "FIX-002 fixture: synthetic delayed-render owner window + clipboard published");
    if (owner_started) {
        // Raw fixture write: declare it ours so the ambient restore at the end
        // is allowed to replay (same pattern as the existing W1/A2 tests).
        NoteOwnClipboardWrite();

        emebalachat::SetClipboardBackupRenderTimeoutMsForTest(300);
        TEST_CHECK(emebalachat::ClipboardBackupRenderTimeoutMsForTest() == 300,
                   "FIX-002: the test seam injects the wait budget");

        const ULONGLONG t0 = ::GetTickCount64();
        ClipboardBackup stuck_backup;
        const bool stuck_ok = BackupClipboard(stuck_backup);
        const ULONGLONG elapsed = ::GetTickCount64() - t0;
        TEST_CHECK(!stuck_ok,
                   "FIX-002: a hung delayed-render owner makes BackupClipboard fail (bounded failure, no snapshot)");
        TEST_CHECK(!stuck_backup.text.has_value() && stuck_backup.formats.empty() &&
                       stuck_backup.seq_at_backup == 0 && !stuck_backup.partial &&
                       !stuck_backup.was_originally_empty,
                   "FIX-002: the timed-out backup leaves the empty snapshot (R1-6 restorer-not-armed contract)");
        TEST_CHECK(elapsed >= 200 && elapsed < 3000,
                   "FIX-002: BackupClipboard returns inside the bounded wait (not the 30 s OS clipboard timeout)");
        TEST_CHECK(!ClipboardRestoreArmable(stuck_ok, stuck_backup),
                   "FIX-002: the caller's RAII restorer is NOT armed for the bounded-failure snapshot");
        TEST_CHECK(owner.render_requests.load(std::memory_order_relaxed) >= 1,
                   "FIX-002: the hung owner really received WM_RENDERFORMAT (the block was genuine)");
        TEST_CHECK(emebalachat::ClipboardBackupStuckHelperCountForTest() == 1,
                   "FIX-002: the abandoned helper is accounted for while the owner stays hung");
        // 261231_P1 (FIX-002 follow-up): the hung fetch here is the
        // CF_UNICODETEXT read; the shape-only timeout log must name it (13)
        // instead of the enumeration-loop default 0.
        TEST_CHECK(emebalachat::ClipboardBackupLastTimeoutFormatForTest() ==
                       static_cast<UINT>(CF_UNICODETEXT),
                   "FIX-002 follow-up: the timeout report names CF_UNICODETEXT (the format blocked before the enumeration loop)");

        // Fail-fast while the previous fetch is still stuck: no stacked thread
        // and no second 300 ms wait.
        const ULONGLONG t1 = ::GetTickCount64();
        ClipboardBackup second;
        const bool second_ok = BackupClipboard(second);
        const ULONGLONG elapsed2 = ::GetTickCount64() - t1;
        TEST_CHECK(!second_ok && elapsed2 < 100,
                   "FIX-002: a second backup while the helper is stuck fails fast");

        // Release the hung owner: the abandoned helper's GetClipboardData
        // returns, it closes its clipboard and the stuck count falls to 0.
        ::SetEvent(owner.release_render);
        for (int i = 0; i < 80 && emebalachat::ClipboardBackupStuckHelperCountForTest() != 0; ++i) {
            ::Sleep(50);
        }
        TEST_CHECK(emebalachat::ClipboardBackupStuckHelperCountForTest() == 0,
                   "FIX-002: the abandoned helper self-releases once the owner answers (count returns to 0)");

        emebalachat::SetClipboardBackupRenderTimeoutMsForTest(0); // back to the production default
        TEST_CHECK(emebalachat::ClipboardBackupRenderTimeoutMsForTest() == 2000,
                   "FIX-002: clearing the seam restores the production default");
        ClipboardBackup resumed;
        const bool resumed_ok = BackupClipboard(resumed);
        TEST_CHECK(resumed_ok,
                   "FIX-002: backups resume normally after the stuck helper released the clipboard");
    }
    owner.Stop();
    if (ambient_ok) {
        // The fixture's raw EmptyClipboard / the released render changed the
        // sequence under our stamp: declare the live write as ours so the
        // cleanup restore replays the ambient state (existing test pattern).
        NoteOwnClipboardWrite();
        RestoreClipboard(ambient);
    } else {
        SetClipboardText(L"");
    }

    if (wi_src.empty()) {
        TEST_CHECK(false, "FIX-002: src/win32_input.cpp must be readable for the bounded-backup pins");
        return;
    }
    TEST_CHECK(wi_src.find("kClipboardBackupRenderTimeoutDefaultMs = 2000;") != std::string::npos,
               "FIX-002: the production default constant is 2000 ms");
    const std::string capture = SliceBetween(
        wi_src, "bool CaptureClipboardSnapshot(ClipboardBackup& out, DWORD timeout_ms,",
        "void RunClipboardBackupHelper(");
    TEST_CHECK(!capture.empty(), "FIX-002: CaptureClipboardSnapshot body is locatable");
    const std::size_t open = capture.find("ScopedClipboard clip(nullptr, timeout_ms);");
    const std::size_t seq = capture.find("out.seq_at_backup = ::GetClipboardSequenceNumber();");
    const std::size_t enumerate = capture.find("::EnumClipboardFormats(fmt)");
    TEST_CHECK(open != std::string::npos && seq != std::string::npos && enumerate != std::string::npos &&
                   open < seq && seq < enumerate,
               "FIX-002: the seq-under-lock atomicity contract is intact (open -> sample -> enumerate in one open window)");
    // 261231_P1 (FIX-002 follow-up): the CF_UNICODETEXT format id is recorded
    // BEFORE the text read so a hang there names format 13 in the timeout log.
    const std::size_t text_format_mark = capture.find("current_format.store(CF_UNICODETEXT");
    const std::size_t text_read = capture.find("ReadClipboardUnicodeText(clip_text)");
    TEST_CHECK(text_format_mark != std::string::npos && text_read != std::string::npos &&
                   enumerate != std::string::npos && seq < text_format_mark &&
                   text_format_mark < text_read && text_read < enumerate,
               "FIX-002 follow-up: current_format records CF_UNICODETEXT before the text read (seq -> text-format mark -> text read -> enumeration)");
    TEST_CHECK(wi_src.find("g_clipboard_backup_last_timeout_format.store(blocked_format") != std::string::npos &&
                   wi_src.find("UINT ClipboardBackupLastTimeoutFormatForTest()") != std::string::npos,
               "FIX-002 follow-up: the timeout branch records the blocked format for the shape-only log and its seam");
    TEST_CHECK(capture.find("kClipboardBackupFormatCap") != std::string::npos,
               "FIX-002: the existing per-format cap skip (failed formats skipped) is preserved");
    const std::string backup_fn =
        SliceBetween(wi_src, "bool BackupClipboard(ClipboardBackup& out, DWORD timeout_ms) {",
                     "// 261231_P1 (FIX-002): test seams for the bounded backup.");
    TEST_CHECK(!backup_fn.empty(), "FIX-002: BackupClipboard body is locatable");
    TEST_CHECK(backup_fn.find("shared->cv.wait_for(lock, std::chrono::milliseconds(render_timeout_ms)") !=
                       std::string::npos &&
                   backup_fn.find("shared->abandoned = true;") != std::string::npos &&
                   backup_fn.find("helper.detach();") != std::string::npos &&
                   backup_fn.find("g_clipboard_backup_stuck_helpers") != std::string::npos,
               "FIX-002: the caller waits a bounded time, abandons the helper and fails fast while stuck");
    TEST_CHECK(backup_fn.find("return false;", backup_fn.find("if (!finished) {")) != std::string::npos,
               "FIX-002: the timeout branch returns false (failed backup contract)");
}

} // namespace phase1_pipeline_test

void Test261231Phase1Pipeline() {
    std::cout << "[TEST] 261231_P1 pipeline/clipboard Phase-1 fixes (FIX-001..FIX-005)" << std::endl;
    const int failures_before = g_failed_count;

    std::string worker_src;
    std::string wi_src;
    const bool worker_ok = phase1_pipeline_test::ReadSourceFile(L"src\\worker.cpp", worker_src);
    const bool wi_ok = phase1_pipeline_test::ReadSourceFile(L"src\\win32_input.cpp", wi_src);
    TEST_CHECK(worker_ok, "261231_P1: src/worker.cpp readable for the source pins");
    TEST_CHECK(wi_ok, "261231_P1: src/win32_input.cpp readable for the source pins");

    phase1_pipeline_test::TestFix001CapGuard(wi_src);
    phase1_pipeline_test::TestFix001ExceptionBoundary(worker_src);
    phase1_pipeline_test::TestFix004FailureStreak(worker_src);
    phase1_pipeline_test::TestFix005SendThroughForegroundGate(worker_src);
    phase1_pipeline_test::TestFix003PasteFailurePropagation(wi_src, worker_src);
    phase1_pipeline_test::TestFix002BoundedBackup(wi_src);

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] 261231_P1 pipeline/clipboard Phase-1 fixes passed." << std::endl;
    } else {
        std::cout << "[FAIL] 261231_P1 pipeline/clipboard Phase-1 fixes: "
                  << (g_failed_count - failures_before) << " check(s) failed." << std::endl;
    }
}
