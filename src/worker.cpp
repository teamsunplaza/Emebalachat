#include "worker.hpp"
#include "diag_logger.hpp"
#include "smart_bypass.hpp"
#include "sound.hpp"
#include "translation_progress.hpp" // 261121_0002 (T5): TranslationTaskContext seam
#include "unicode_utils.hpp"
#include "win32_input.hpp"

#include <cstdio>
#include <exception>
#include <new>        // 261108_0002 (FIX-R1): std::bad_alloc for the shape-only callback failure class
#include <optional>
#include <stdexcept>  // 261108_0002 (FIX-R1): std::length_error/logic_error/runtime_error classification
#include <type_traits> // V10F (RISK-03): the error-detail carrier width adapter
#include <utility>     // V10F (L4-C): std::move for the task-kind queue push

namespace emebalachat {

// 261231_P1 (FIX-005): foreground gate for the early send-through arms. ONE
// definition (shared with the unit tests) consumed by
// SendThroughWithNewlineTracking: every one of the nine early arms (IME
// backstop, F3 empty-block, tail-unchanged short-circuit, pasted-prefix skip,
// rescue-raw consume, paste-window suppress, promote-to-send, has_text=0
// fastpath, smart-bypass/empty) injects the synthetic VK_RIGHT + Enter through
// that helper, so this single gate covers all nine at the one choke point.
// Mirrors the H1 final-leg gate (IsSameWindowForInjection(task.target_hwnd,
// ::GetForegroundWindow())): a fast Alt-Tab during the capture retry window
// used to hand the Enter to a foreign window. A null target (untargeted
// callers/tests) keeps the helper's legacy allow-always contract.
bool SendThroughForegroundGateOpen(HWND target_hwnd, HWND foreground_hwnd) {
    return IsSameWindowForInjection(target_hwnd, foreground_hwnd);
}

namespace {

// REQ-R03: the single selection-release primitive (VK_RIGHT key-down/key-up pair,
// marked synthetic via EXTRA_INFO_MARKER so our own keyboard hook ignores it).
// Every non-paste pipeline outcome routes through this exactly once.
void ReleaseSelectionOnce() {
    INPUT unsel[2] = {};
    unsel[0].type = INPUT_KEYBOARD;
    unsel[0].ki.wVk = VK_RIGHT;
    unsel[0].ki.dwExtraInfo = EXTRA_INFO_MARKER;
    unsel[1] = unsel[0];
    unsel[1].ki.dwFlags = KEYEVENTF_KEYUP;
    ::SendInput(2, unsel, sizeof(INPUT));
    ::Sleep(10);
}

// B1 (session 260910_0007, catalog verify 050211 §B1): single-sourced send-through
// sequence. Every non-paste "hand the Enter to the app" outcome executes exactly:
//   1. EditCaretTracker_SampleCaret(target)      (REQ-036 FIX-1 pre-send baseline;
//                                                 VK_RIGHT in step 2 moves the caret,
//                                                 so the sample MUST precede the release)
//   2. ReleaseSelectionOnce()                    (REQ-R03)
//   3. SendEnterKey(is_shift_enter)              (all seven legacy sites passed the
//                                                 task flag explicitly; SendEnterKey is
//                                                 void, no site ever inspected a return)
//   4. EditCaretTracker_NotifySentNewline(target, pre_caret)  (settle + store)
// No site had a branch, log, or wait BETWEEN the four steps (re-verified at HEAD
// 6c2aa30); the per-step comments at the call sites describe the branch's WHY and
// were kept in place. The paste path's SampleCaret + SendEnterKey +
// SettleNewlineVisible + NotifyReplacement sequence is a DIFFERENT contract
// (B-6a, verify 050211 §B1) and is deliberately NOT folded in here.
//
// pre_sampled_caret design choice (site 5, REQ-F5 post-window promote): that site
// sampled the caret EARLIER (before the EmptyCapturePromotesToSend gate; the value
// also feeds the gate arithmetic), so re-sampling inside the helper would move the
// /039 caret baseline. The site passes its existing sample and the helper skips
// step 1 - execution order stays provably identical at all seven sites. std::optional
// instead of a kEditCaretUnknown sentinel: kEditCaretUnknown is a legal SampleCaret
// failure value a future caller could pass, and conflating "use this value" with
// "sample now (and maybe fail)" would be ambiguous; nullopt is the only true
// "no pre-sample" witness.
// BUG-005 (session 260914_0001): identity-paste selection consume. The exact
// mechanism the 1st Enter's successful rescue translation uses (the editor's
// paste transaction REPLACES the live whole-document selection and lands a
// collapsed post-paste caret - the ProseMirror replaceSelection contract
// cited in the BUG-004 analysis §6) is re-used here as the selection
// normalizer for the send-through terminals whose capture came from the
// SelectAll rescue: the single VK_RIGHT of ReleaseSelectionOnce is a
// heuristic collapse that the structured-editor class can silently drop
// (BUG-002 class), leaving the whole-document selection LIVE when the
// handed-through Enter arrives - and Enter over a live selection REPLACES
// it (the exact "맨 마지막 줄만 빼고 다 삭제됨" data loss). The paste of the
// CAPTURED text back over its own selection is byte-safe by construction:
// the selection spans exactly [document content captured]. Reuses the
// field-proven PasteAndRestore primitive (H1 foreground guard included) so
// no new chord, no new timing constant; clipboard is restored by the same
// F7 retry discipline. `pasted` must be true for the consume to have
// completed; on an H1-abort the selection stays live and the caller KEEPS
// the legacy VK_RIGHT release (the next Enter re-runs the whole gate).
bool ConsumeRescueSelectionIdentityPaste(std::wstring_view captured_text, HWND target_hwnd,
                                          const ClipboardBackup& backup,
                                          bool& restorer_active, bool* restore_ok_out) {
    if (restore_ok_out) {
        *restore_ok_out = false;
    }
    const bool consume_ok =
        PasteAndRestore(captured_text, backup, target_hwnd, restore_ok_out);
    // F7 discipline, same as the paste-success branch: disarms the scope-exit
    // guard only when the original clipboard was CONFIRMED restored.
    restorer_active = ClipboardRestorerStaysArmed(consume_ok, restore_ok_out ? *restore_ok_out : false);
    return consume_ok;
}

// 261231_P1 (FIX-005 follow-up): did the most recent SendThroughWithNewlineTracking
// call actually inject VK_RIGHT + Enter? The helper keeps its pinned void
// signature, so the arms that own ledger state read this worker-thread-local
// result after the call: a foreground-gate skip injects nothing and must not
// clear or re-anchor the paste ledger as if the Enter had been sent.
thread_local bool g_send_through_injected = false;
bool SendThroughInjectedLastCall() {
    return g_send_through_injected;
}

void SendThroughWithNewlineTracking(HWND target_hwnd, bool is_shift_enter,
                                    std::optional<DWORD> pre_sampled_caret = std::nullopt) {
    // Reset before every early return: a gate skip always reports "not injected".
    g_send_through_injected = false;
    // 261231_P1 (FIX-005): the foreground gate for every early send-through arm.
    // The H1-gated final paste/Enter legs verified the foreground window; these
    // early arms injected VK_RIGHT + Enter without any such check, so a fast
    // Alt-Tab during the capture retry window delivered the synthetic Enter to
    // a foreign window. On mismatch the injection is skipped (the arm's
    // existing pass-through state is kept: no tone, no notice, no error).
    if (!SendThroughForegroundGateOpen(target_hwnd, ::GetForegroundWindow())) {
        DIAG_F("WORKER/SendThroughWithNewlineTracking/001: foreground window no longer matches the "
               "captured send-through target (target=%p fg=%p); synthetic VK_RIGHT+Enter skipped "
               "(pass-through state kept)\n",
               reinterpret_cast<const void*>(target_hwnd),
               reinterpret_cast<const void*>(::GetForegroundWindow()));
        return;
    }
    const DWORD pre_caret = pre_sampled_caret.has_value()
                                ? *pre_sampled_caret
                                : EditCaretTracker_SampleCaret(target_hwnd);
    ReleaseSelectionOnce();
    SendEnterKey(is_shift_enter);
    EditCaretTracker_NotifySentNewline(target_hwnd, pre_caret);
    g_send_through_injected = true;
}

// 261121_0002 (T5) cancel-token scope guard, hoisted to namespace scope in
// V10F (session 261122_0002 P2-D) so BOTH engine-bearing flows (the Enter
// pipeline and the explicit selection-replace flow) release the published
// token on every exit with ONE definition. Semantics unchanged: the explicit
// Clear() runs right after the engine leg on the normal path, the destructor
// covers an unwind out of the engine.
struct CancelTokenGuard {
    std::mutex& mutex;
    std::shared_ptr<std::atomic_bool>& slot;
    void Clear() {
        std::lock_guard<std::mutex> lock(mutex);
        slot.reset();
    }
    ~CancelTokenGuard() { Clear(); }
};

// V10F (RISK-03, session 261122_0002 P2-D): read the per-request error-detail
// carrier off the task context. The carrier lives in translation_progress.hpp
// (the L5-B coordinator unit's header); at this writing its landed shape is
// `std::string* out_error_detail` (a bounded UTF-8 cause, cleared by the
// manager at request entry). The adapter accepts a pointer-to-string OR a
// string value, and either width, so this TU does not pin the sibling unit's
// storage shape while still hard-depending on the field's existence (a missing
// field is a compile error, not a silently disabled feature).
template <typename Detail>
std::wstring ErrorDetailAsWide(const Detail& detail) {
    if constexpr (std::is_same_v<std::remove_cvref_t<Detail>, std::wstring>) {
        return detail;
    } else {
        return ToUtf16(detail);
    }
}

template <typename Ctx>
std::wstring RequestErrorDetailAsWide(const Ctx& ctx) {
    if constexpr (std::is_pointer_v<std::remove_cvref_t<decltype(ctx.out_error_detail)>>) {
        return ctx.out_error_detail ? ErrorDetailAsWide(*ctx.out_error_detail) : std::wstring();
    } else {
        return ErrorDetailAsWide(ctx.out_error_detail);
    }
}

// REQ-R03 path matrix, compile-time proven against the shared header predicate
// (src/worker.hpp) so worker.cpp and the unit tests assert on ONE definition:
//   (a) translated empty (engine failure / consent block)      -> release,
//   (b) translated == line (unchanged text)                    -> release,
//   (c) paste cancelled by the H1 guard (pasted == false)      -> release,
//   (d) successful paste (restorer.active=false, Ctrl+V ate the selection) -> no release.
static_assert(SelectionReleaseRequired(true) == false, "REQ-R03: successful paste must NOT re-release (Ctrl+V already consumed selection)");
static_assert(SelectionReleaseRequired(false) == true, "REQ-R03: every non-paste path MUST release the block selection");
// BUG-004 F2 gate matrix (compile-time proven, same ONE-definition discipline):
//   rescue paste success  -> collapse (the whole-document landing must be
//   re-normalized: caret collapse + viewport reveal, debug analysis 020300 §7);
//   non-rescue success    -> NO collapse (REQ-R03 no-release contract byte-identical);
//   any paste failure     -> NO collapse (REQ-R03's release owns the caret, exactly once).
static_assert(PostPasteCollapseRequired(true, true) == true, "BUG-004: successful rescue paste MUST collapse the whole-document selection once");
static_assert(PostPasteCollapseRequired(true, false) == false, "BUG-004: non-rescue paste success keeps the REQ-R03 no-release contract");
static_assert(PostPasteCollapseRequired(false, true) == false, "BUG-004: failed paste never collapses - REQ-R03 release owns the caret");
static_assert(PostPasteCollapseRequired(false, false) == false, "BUG-004: non-rescue failure unchanged (no collapse, no double release)");
// BUG-005 (represcription 061500 §3-E): the identity arm's 3-arg predicate form
// adds the arm scope to the SAME ONE definition - identity_outcome is false on
// path B (translated.empty: L720 requires non-empty) and path C (successful
// paste: translated != line), so the relocated pre-release gate can only fire
// on the identity send-through terminal; the default argument keeps the three
// legacy arms byte-identical.
static_assert(RescueLiveSelectionNeedsConsume(true, true, true) == true, "BUG-005: identity arm fires on the live rescue selection (pre-release gate)");
static_assert(RescueLiveSelectionNeedsConsume(true, true, false) == false, "BUG-005: Path B/C (translated empty / successful paste) never fire the identity gate");
static_assert(RescueLiveSelectionNeedsConsume(true, false, false) == false, "BUG-005: empty rescue capture never consumes regardless of arm");
static_assert(RescueLiveSelectionNeedsConsume(false, true, false) == false, "BUG-005: non-rescued capture never consumes regardless of arm");

} // namespace

// 261231_P1 (FIX-005 follow-up): test seam for the gate-skip reporting path.
// Returns 1 when the helper ran its refusal path and reported "not injected",
// 0 when a gate-skip path wrongly reported an injection (regression), -1 when
// the target was already the foreground (the seam declines so it can never
// inject synthetic input from a test).
int SendThroughGateSkipProbeForTest(HWND target_hwnd) {
    if (SendThroughForegroundGateOpen(target_hwnd, ::GetForegroundWindow())) {
        return -1;
    }
    SendThroughWithNewlineTracking(target_hwnd, /*is_shift_enter=*/false);
    return SendThroughInjectedLastCall() ? 0 : 1;
}

// 261231_P1 (FIX-001): catch-all exception boundary for one worker task.
// WorkerLoop hands the ExecuteTask call through this single seam (the unit
// tests drive the same function with a throwing body). An exception escaping
// the task body used to unwind out of the worker std::jthread -> std::terminate
// (whole-app crash). The boundary logs shape-only (exception CLASS, never
// what(): it can carry free-form paths/sizes - same discipline as the
// back-translate callback boundary) and returns false so the caller marks the
// task failed and releases the busy publication. Nothing propagates.
bool RunWorkerTaskGuarded(const std::function<void()>& body, const char* stage_tag) {
    try {
        body();
        return true;
    } catch (const std::exception& e) {
        const char* failure_class = "std_exception";
        if (dynamic_cast<const std::bad_alloc*>(&e) != nullptr) {
            failure_class = "bad_alloc";
        } else if (dynamic_cast<const std::length_error*>(&e) != nullptr) {
            failure_class = "length_error";
        } else if (dynamic_cast<const std::logic_error*>(&e) != nullptr) {
            failure_class = "logic_error";
        } else if (dynamic_cast<const std::runtime_error*>(&e) != nullptr) {
            failure_class = "runtime_error";
        }
        DIAG_F("WORKER/task exception: stage=%s class=%s\n", stage_tag, failure_class);
        return false;
    } catch (...) {
        DIAG_F("WORKER/task exception: stage=%s class=unknown\n", stage_tag);
        return false;
    }
}

// S2 (session 260914_0001, design spec 222500 §1/§6): the ledger canonical
// form. Definition of the ONE declaration in worker.hpp (shared with the
// unit tests) - defined in namespace emebalachat (NOT the anonymous one) so
// the header declaration and this definition are a single entity. The
// transformation order is the spec §1.2 contract:
//   1. CRLF -> LF  (before step 2 - the only order-sensitive pair, §1.3:
//      trailing-space removal must see final line endings or "a \r\nb"
//      would lose the "\n" entirely)
//   2. per-line trailing [ \t] removal (NBSP is Unicode White_Space and is
//      removed here too - order A of §1.3, same result as order B)
//   3. NBSP (U+00A0) -> SP (U+0020)
//   4. Unicode NFC (via unicode_utils' NormalizeNFC - same NormalizeString
//      seam the pipeline already uses; its fallback returns the input copy
//      on API failure, which IS the spec §6.3 "use the unnormalized string,
//      log a warning, never crash" path)
// Steps 1-3 are ASCII-unit transforms and cannot fail; only NFC can.
std::wstring CanonicalFormForLedger(std::wstring_view input) {
    // Step 1: CRLF -> LF. A lone '\r' is content (legacy Mac line ending
    // never produced by ProseMirror) and is deliberately left alone.
    std::wstring out;
    out.reserve(input.size());
    for (size_t i = 0; i < input.size(); ++i) {
        if (input[i] == L'\r' && i + 1 < input.size() && input[i + 1] == L'\n') {
            continue; // drop the CR; the LF is appended by the next iteration
        }
        out.push_back(input[i]);
    }

    // Step 2: remove trailing [ \t] (and trailing NBSP, see §1.3 order A)
    // before every LF and at end-of-string.
    size_t write = 0;
    for (size_t read = 0; read < out.size();) {
        if (out[read] != L'\n') {
            out[write++] = out[read++];
            continue;
        }
        // At a line break: strip the trailing whitespace run of the line
        // just written.
        while (write > 0 && (out[write - 1] == L' ' || out[write - 1] == L'\t' ||
                             out[write - 1] == L'\u00A0')) {
            --write;
        }
        out[write++] = out[read++];
    }
    // End-of-string trailing whitespace run of the last line.
    while (write > 0 && (out[write - 1] == L' ' || out[write - 1] == L'\t' ||
                         out[write - 1] == L'\u00A0')) {
        --write;
    }
    out.resize(write);

    // Step 3: NBSP -> SP. Step 2 already removed line-trailing NBSPs; this
    // converts the interior ones ProseMirror replaces with regular spaces.
    for (wchar_t& ch : out) {
        if (ch == L'\u00A0') {
            ch = L' ';
        }
    }

    // Step 4: Unicode NFC. NormalizeNFC falls back to its input copy on API
    // failure (unicode_utils.cpp) - the spec §6.3 confirmed fallback path.
    return NormalizeNFC(out);
}

PipelineWorker::PipelineWorker(AppConfig& config, TranslationManager& engine, FloatingBadge& badge)
    : config_(config), engine_(engine), badge_(badge) {}

PipelineWorker::~PipelineWorker() {
    Stop();
}

void PipelineWorker::SetBackTranslateCallback(BackTranslateCallback cb) {
    back_translate_cb_ = std::move(cb);
}

// 261121_0002 (multi-chunk PROGRESS + CANCEL UI, T5): GUI-thread cancel entry
// point (see the contract in worker.hpp). main.cpp branches on IsBusy()
// before calling this; the token check below is the second, per-task guard.
void PipelineWorker::RequestCancelTranslation() {
    // Hand-over under the mutex, then release it: holding our own shared_ptr
    // copy keeps the flag object alive even if the worker thread finishes the
    // task and resets the member while we run. Because the token is created
    // per task, a late cancel can only ever reach the task it was meant for -
    // a later task publishes a DIFFERENT token whose flag is still false.
    std::shared_ptr<std::atomic_bool> token;
    {
        std::lock_guard<std::mutex> lock(cancel_mutex_);
        token = cancel_token_;
    }
    if (!token) {
        return; // idle (or the engine leg already returned): no-op
    }
    // RELEASE: the chunk loops read the flag with ACQUIRE
    // (ChunkLoopCancelRequested), so everything this task published before the
    // cancel becomes visible to the unwinding engine code.
    token->store(true, std::memory_order_release);
    // Re-check under the lock BEFORE arming the feedback: if the task finished
    // between the hand-over above and now, the worker's task-end clear is
    // already posted, and a "Cancelling..." set posted after it would stick
    // until the next task end (the badge renders it only while Translating, so
    // a stale flag would surface on the NEXT long translation). Holding the
    // lock makes the token comparison atomic w.r.t. the worker's clear; the
    // remaining window (a preemption between this check and the PostMessage) is
    // bounded by the worker's whole paste phase and cannot outlive the next
    // task's own end clear.
    {
        std::lock_guard<std::mutex> lock(cancel_mutex_);
        if (cancel_token_.get() != token.get()) {
            return;
        }
    }
    // Immediate click feedback. The chunk loops can only honor the cancel at
    // their next boundary (an in-flight request is not abortable), so the
    // badge says "Cancelling..." until the task-end path clears it. The setter
    // is thread-safe by construction (PostMessage-marshaled), so this call
    // from the GUI thread is its same-thread fast path.
    badge_.SetCancellingThreadSafe(true);
}

// 261121_0002 (T5): the one-shot multi-chunk hint (see worker.hpp). Runs on
// the pipeline worker thread from the TranslationTaskContext on_chunk slot.
void PipelineWorker::OnFirstMultiChunkTick(std::size_t total) {
    if (!ShowChunkProgress(total)) return;
    if (first_multichunk_hint_fired_) return;
    first_multichunk_hint_fired_ = true;
    if (first_multichunk_hint_cb_) {
        first_multichunk_hint_cb_();
    }
}

void PipelineWorker::Start() {
    if (running_.exchange(true)) return;
    thread_ = std::jthread([this](std::stop_token st) {
        WorkerLoop(st);
    });
}

void PipelineWorker::Stop() {
    if (!running_.exchange(false)) return;
    {
        std::lock_guard<std::mutex> lock(queue_mutex_);
        while (!queue_.empty()) queue_.pop();
    }
    cv_.notify_all();
    if (thread_.joinable()) {
        thread_.request_stop();
        cv_.notify_all();
        thread_.join();
    }
}

bool PipelineWorker::PostTask(bool is_shift_enter, HWND target_hwnd,
                              int shift_enter_count) {
    // R1-17 (v0.10.4 sweep, 261029_0001): acq_rel, not acquire. An
    // acquire-only RMW's store half is relaxed, so a reader that acquires
    // is_busy_ gets a happens-before edge only from transitions whose store
    // side was a release (this exchange is one of the two publication points;
    // BusyGuard below is the other). On the shipped x64 build the ordering is
    // benign (TSO preserves store-store order); on a weakly ordered
    // architecture (a future ARM64 Windows build) the missing edge could hand
    // the hook thread busy=true with nothing ordered behind it and defeat the
    // REQ-003 same-window Enter suppression for one keystroke window.
    if (is_busy_.exchange(true, std::memory_order_acq_rel)) {
        return false; // Busy with existing translation task
    }
    // REQ-003 (Issue C, session 260910_0003): publish the in-flight target
    // BEFORE the queue push - the hook thread's same-window bare-Enter
    // guard (BusyEnterSameWindowSuppressed, hook.hpp) must see a non-null
    // target as soon as IsBusy() can observe true. Published only from the
    // one caller that won the exchange, so no write race exists; nullptr
    // (untargeted callers/tests) simply never matches a live window.
    // R1-17: RELEASE, not relaxed. This store is sequenced AFTER the winning
    // exchange, so the exchange's release half cannot publish it, and it is
    // the exact value the hook's same-window guard consumes. A release store
    // pairs with an acquire load of the same atomic; relaxed pairs with
    // nothing. Reader side: worker.hpp's IsBusy()/BusyTargetHwnd() now load
    // with ACQUIRE (the U-G residual half, closed in this unit), so both
    // publication points have their matching half.
    busy_target_hwnd_.store(target_hwnd, std::memory_order_release);
    {
        std::lock_guard<std::mutex> lock(queue_mutex_);
        queue_.push(PipelineTask{is_shift_enter, target_hwnd, shift_enter_count});
    }
    cv_.notify_one();
    return true;
}

void PipelineWorker::WorkerLoop(std::stop_token stop_token) {
    while (!stop_token.stop_requested() && running_.load()) {
        PipelineTask task;
        {
            std::unique_lock<std::mutex> lock(queue_mutex_);
            cv_.wait(lock, [&]() {
                return stop_token.stop_requested() || !running_.load() || !queue_.empty();
            });

            if (stop_token.stop_requested() || !running_.load()) {
                break;
            }

            if (queue_.empty()) {
                continue;
            }

            task = queue_.front();
            queue_.pop();
        }

        // 261231_P1 (FIX-001): every task runs behind the catch-all boundary.
        // An exception (e.g. std::bad_alloc from a pathological clipboard
        // block) used to escape the worker thread -> std::terminate. On
        // failure the task is marked failed (shape-only log), the busy state
        // is released and the loop continues; nothing propagates.
        const bool task_ok =
            RunWorkerTaskGuarded([this, &task]() { ExecuteTask(task); }, "ExecuteTask");
        if (!task_ok) {
            // ExecuteTask's RAII guards (RestorerGuard / BusyGuard) unwind
            // normally on a throw, but an exception raised BEFORE BusyGuard is
            // constructed (e.g. inside ClipboardTaskScope or BackupClipboard)
            // has no guard yet - release the busy publication explicitly here.
            is_busy_.store(false, std::memory_order_release);
            busy_target_hwnd_.store(nullptr, std::memory_order_relaxed);
            {
                std::lock_guard<std::mutex> lock(cancel_mutex_);
                cancel_token_.reset();
            }
            DIAG_LOG("PIPELINE", "stage=task_end exception=1 busy_released=1");
        }
    }
}

void PipelineWorker::ExecuteTask(const PipelineTask& task) {
    // ---- 260905 diagnostics: full pipeline trace (task #c). Every stage is
    // recorded with content and durations so "what happened in the backend
    // when Enter was pressed, and why" is answerable from the log alone.
    // Keystroke/translation CONTENT logging is user-authorized for this
    // diagnostic build (VP directive), overriding the old shape-only rule. ----
    const ULONGLONG t_task_start = ::GetTickCount64();
    DIAG_LOG("PIPELINE", "task_received source=enter_pipeline target_hwnd=%p shift_enter=%d",
             reinterpret_cast<const void*>(task.target_hwnd), task.is_shift_enter ? 1 : 0);

    // FIX-B1 (R2-2/R2-4, 261029_0001): per-task clipboard write ownership.
    // Installed BEFORE the first clipboard touch and outliving the RestorerGuard
    // below (declaration order = destruction order, reverse), so the guard's
    // scope-exit restore also runs with this task's stamp. Effect: every write
    // this task makes - the capture chord, the paste, a restore - is attributed
    // to this task only, and a copy the user makes in between (the tooltip's
    // copy button, a password manager) can never satisfy the restore ladder's
    // "current == our write" rule. PasteAndRestore additionally re-baselines
    // before its destructive paste write; see RebaselineClipboardBeforePaste.
    ClipboardTaskScope clipboard_scope;

    ClipboardBackup backup;
    const bool clip_backup_ok = BackupClipboard(backup);
    DIAG_LOG("PIPELINE", "clipboard_backup ok=%d has_text=%d extra_formats=%zu partial=%d seq=%lu",
             clip_backup_ok ? 1 : 0, backup.text.has_value() ? 1 : 0, backup.formats.size(),
             backup.partial ? 1 : 0, static_cast<unsigned long>(backup.seq_at_backup));

    // RAII guard ensuring the user's original clipboard is always restored
    // upon any early return, error, or unexpected exception.
    //
    // R1-6 (v0.10.4 sweep, 261029_0001): the guard is ARMED ONLY when the
    // backup actually produced a restorable snapshot (ClipboardRestoreArmable).
    // Pre-fix, `active` defaulted to true and BackupClipboard's failure was only
    // logged, so every early return (IME backstop, empty-capture hold, F3 arms,
    // capture guard abort) reached the destructor and called RestoreClipboard on
    // an EMPTY snapshot - which emptied the user's clipboard. The `backup_ok`
    // field is separate from `active` because `active` is also assigned by the
    // F7 disarm algebra (ClipboardRestorerStaysArmed) further down; a failed
    // backup must never be re-armed by that assignment.
    struct RestorerGuard {
        const ClipboardBackup& b;
        const bool backup_ok;
        bool active = true;
        ~RestorerGuard() {
            if (active && backup_ok) {
                RestoreClipboard(b);
            }
        }
    } restorer{backup, ClipboardRestoreArmable(clip_backup_ok, backup)};
    if (!restorer.backup_ok) {
        DIAG_F("WORKER/ExecuteTask/052: no restorable clipboard snapshot (backup ok=%d); scope-exit restorer NOT armed, "
               "the clipboard is left untouched\n",
               clip_backup_ok ? 1 : 0);
    }

    // RAII guard ensuring is_busy_ is released upon function exit.
    // REQ-003 (Issue C): BusyTargetHwnd is cleared AFTER is_busy_ inside
    // this same destructor (sequenced stores on one thread) so the
    // (busy, hwnd) pair the hook reads never advertises a finished task:
    // the moment busy reads false the guard is already disarmed in the
    // hook's same-window check, and a torn read of the hwnd alone is
    // harmless there (suppression requires busy==true).
    struct BusyGuard {
        std::atomic<bool>& busy;
        std::atomic<HWND>& busy_hwnd;
        ~BusyGuard() {
            busy.store(false, std::memory_order_release);
            busy_hwnd.store(nullptr, std::memory_order_relaxed);
        }
    } busy_guard{is_busy_, busy_target_hwnd_};

    // V10F (L4-C, session 261122_0002 P2-D): the explicit selection-replace
    // task takes the SAME prologue above (per-task clipboard-write scope, the
    // clipboard backup and its RAII restorer, the busy release guard) and then
    // diverges here - BEFORE the Enter-specific machinery.
    //   * The IME backstop below must NOT run for this kind: its remedy is
    //     SendThroughWithNewlineTracking, and this flow never injects an Enter
    //     (the user pressed a hotkey, not Enter). An open composition makes the
    //     flow abort instead: copying mid-composition can duplicate the
    //     composing text (the corruption the backstop comment describes), so
    //     ExecuteSelectionReplaceTask refuses with no selection primitive and
    //     no chord at all.
    //   * K, the REQ-F2 ledger comparison, the REQ-041/042 clamps, the F3
    //     block slice, the smart bypass and the Enter send gate are Enter-path
    //     contracts; handing the task to a separate body means they cannot
    //     observe it by construction (the Enter path below stays byte-identical
    //     for every non-selection task).
    if (task.selection_replace) {
        ExecuteSelectionReplaceTask(task, backup, restorer.active);
        return; // scope exit runs the BusyGuard and the armed RestorerGuard
    }

    // V10F-R1 F-03 (261122_0002 round 1): Enter-only. The selection-replace
    // kind returns ABOVE this line, so the IME flush cannot destroy its
    // capture target: FlushIme injects a synthetic VK_RIGHT (win32_input.cpp),
    // which would collapse the user's live selection before the flow's own
    // capture chord ever ran. That kind's composition authority is its own
    // probe (ExecuteSelectionReplaceTask's ForegroundImeComposing check),
    // which refuses instead of flushing.
    FlushIme();

    // REQ-R17 (audit §5 latent item 5): worker-side backstop for the race
    // window between the hook's mirror check and this point (the user can
    // open a FRESH composition while the task queues, and FlushIme's VK_RIGHT
    // only flushes what was open at flush time). Re-probing the foreground
    // window's IME context here is safe: this is the pipeline worker thread,
    // not the LL hook (ImmGetContext cross-thread SendMessage cannot cause a
    // LowLevelHooksTimeout unhook on this thread). Still composing -> take
    // the same fail-safe bypass the empty-copy path uses: release any block
    // selection and hand Enter to the app, whose IME commits + sends exactly
    // as it would have without us. Copying/pasting mid-composition is the
    // corruption the audit describes ("마지막 글자 중복 복사") and must never
    // happen against a live GCS_COMPSTR.
    //
    // GATE 2 LIMIT (Phase 7 report §2.3): this probe is IMM32-based
    // (ForegroundImeComposing), i.e. a Korean/legacy-IME-only backstop.
    // TSF-native IMEs (modern Japanese/Chinese) keep composition state in
    // ITfContext that is NOT mirrored to IMM32 - such an IME CAN PASS THIS
    // GATE (probe returns false) even while a composition is open, falling
    // through to the translate pipeline. Detection for TSF IMEs relies on
    // the hook-side VK_PROCESSKEY mirror (GATE 1, ImeMirrorNext), the only
    // language-agnostic signal (report §3.4). Logged here so a diag trace
    // of a Japanese/Chinese composition incident attributes the pass to
    // this gate's documented IMM32 scope, not to a probe malfunction.
    if (ForegroundImeComposing()) {
        DIAG_F("WORKER/ExecuteTask/033: IME composition detected at task start; "
                        "bypassing translation (Enter handed to the app's IME). "
                        "NOTE: IMM32 backstop - a TSF IME (modern Japanese/Chinese) "
                        "can pass this gate undetected\n");
        DIAG_LOG("PIPELINE", "stage=ime_backstop decision=bypass reason=foreground_composing "
                             "duration_ms=%llu",
                 ::GetTickCount64() - t_task_start);
        // REQ-036 FIX-1: this task ends by SENDING the Enter - in an editor it
        // inserts the current block's terminator. Sample the caret BEFORE the
        // selection release (VK_RIGHT moves it +1), then advance the stored
        // offset to the measured post-newline caret (no-op untracked/non-EM).
        SendThroughWithNewlineTracking(task.target_hwnd, task.is_shift_enter);
        DIAG_LOG("PIPELINE", "stage=send_enter action=synthetic(reason=ime_backstop) shift=%d",
                 task.is_shift_enter ? 1 : 0);
        return;
    }

    // I4: this runs on the pipeline worker thread while the UI/hook threads may
    // mutate the shared string fields; take one consistent locked snapshot.
    const AppConfig::Snapshot snap = config_.GetSnapshot();
    // Phase 3 Batch 2 (plan §1.3/§3-Batch2, REQ-015/016): the Enter pipeline is
    // the TYPING context and uses the type pair. The legacy
    // source_language/target_language fields are migration-only and must never
    // be read here again (plan §1.2).
    DIAG_LOG("PIPELINE", "stage=lang_pair ctx=type src=\"%s\" tgt=\"%s\" engine=%s auto_send=%d",
             snap.type_source_language.c_str(), snap.type_target_language.c_str(),
             snap.engine_type.c_str(), snap.auto_send ? 1 : 0);

    // Input P1-4 (session 261104_0001, input-pipeline-audit section 3.5):
    // record the foreground thread's focused CHILD control at capture time.
    // The REQ-R03 release gate below re-verifies it before injecting
    // VK_RIGHT: a same-root-owner child focus shift (owned dialog, address
    // bar, tab switch) during the translation window must suppress the
    // release exactly like a foreground switch, because SendInput delivers
    // the keystroke to whatever control has focus NOW, not to the control
    // that held the capture-time selection.
    GUITHREADINFO gti_at_capture{};
    gti_at_capture.cbSize = sizeof(gti_at_capture);
    const bool focus_at_capture_ok =
        ::GetGUIThreadInfo(/*idThread=*/0, &gti_at_capture) != FALSE;

    const ULONGLONG t_capture_start = ::GetTickCount64();
    // A-004 Option A: baseline the clipboard sequence BEFORE the copy chords (fast-path proof).
    const DWORD clip_seq_at_capture = ::GetClipboardSequenceNumber();
    DIAG_LOG("PIPELINE", "stage=capture begin target_hwnd=%p",
             reinterpret_cast<const void*>(task.target_hwnd));
    // Session 260913_0001 (Reddit long-post fix, debug report 022121 §7
    // Step 1): forward the hook-counted Shift+Enter depth K so the capture
    // seam's slice-before-guard can bound the non-EM whole-capture by the
    // CURRENT block instead of aborting the accumulation. capture_result
    // carries the shape-only seam verdict (Phase B, §8-1) so the end-log
    // below distinguishes empty-capture causes.
    EnterCaptureResult capture_result = EnterCaptureResult::Ok;
    RescueProvenance provenance; // S1: {rescued=false, Origin::none} by default
    // V10F FUP-04 (Option C, session 261122_0002 P2-D): the out-of-band
    // raw-payload carrier for a SelectAll-rescued capture whose slice verdict
    // collapses to empty (empty-tail / over-guard). The RETURNED capture stays
    // empty exactly as before; only a rescue fills this, and only the branch
    // after the bypass log below consumes it.
    std::wstring raw_rescue_text;
    std::wstring line = NormalizeNewlinesToCRLF(
        CopySelectedText(task.target_hwnd, task.shift_enter_count, &capture_result,
                         &provenance, &raw_rescue_text));
    // REQ-003 (session 260909): the captured body IS the user's text - recorded
    // only when diag_log_content is on (default off). Length and duration
    // metadata stay on both branches (shape-only rule, debugging preserved).
    // k= and result= are shape-only additions (integer + enum label such as
    // "guard_abort") - never user content, safe under diag_log_content=false.
    if (diag::ContentLoggingEnabled()) {
        // k=/result= stay AFTER the content= field: the req027 E2E log parser
        // matches `duration_ms=\d+ content="(.*)"` adjacently, and appending
        // new fields at the end keeps that regex (and the harness) unchanged.
        DIAG_LOG("PIPELINE", "stage=capture end len=%zu duration_ms=%llu content=\"%s\" k=%d result=%s",
                 line.size(), ::GetTickCount64() - t_capture_start,
                 ToUtf8(line).c_str(),
                 task.shift_enter_count, EnterCaptureResultName(capture_result));
    } else {
        DIAG_LOG("PIPELINE", "stage=capture end len=%zu duration_ms=%llu k=%d result=%s",
                 line.size(), ::GetTickCount64() - t_capture_start,
                 task.shift_enter_count, EnterCaptureResultName(capture_result));
    }
    // BUG-003 (session 260913_0002): the block-slice depth actually used for
    // this capture. A SelectAll-rescued whole-document capture re-anchors a
    // paste-saturated K (user Ctrl+V: "unknown paste geometry, translate the
    // whole capture once") to the document-end block so already-translated
    // upper content is never re-translated. ONE definition
    // (EffectiveBlockSliceK, win32_input.hpp) shared with the capture seam.
    // The capture-end log above keeps the RAW hook K; the block_slice log
    // below prints this effective value.
    const int k_block = EffectiveBlockSliceK(task.shift_enter_count, provenance.rescued);

    // R5 observability: log the capture/bypass decision so a silent
    // "nothing translated" can be attributed to the exact failing gate
    // (lengths/booleans only; never the captured content itself).
    const bool was_smart_bypassed =
        !line.empty() && !ShouldTranslate(line, snap.type_target_language, snap.type_source_language);

    // REQ-F2 (session 260908_0001): last paste ledger comparison. In
    // category=0 apps the fallback selection is the WHOLE input
    // [0..caret), and with auto_send=0 the send gate leaves our last pasted
    // translation sitting there. This Enter's capture may therefore be:
    //   (i)  EXACTLY the last pasted text  -> the user is pressing Enter to
    //        SEND our own output: skip re-translation entirely and hand
    //        Enter to the app (the L1297-1309 identity round trip in the
    //        user log was this case - Google churned the sentence and the
    //        "worked" appearance was a re-translation in disguise).
    //   (ii) the last pasted text PLUS a newly typed tail -> translate
    //        ONLY the tail and paste last_paste + tail_translation, so the
    //        already-translated prefix is never re-translated (each
    //        re-translation compounds the accumulation: 44 -> 112 -> 200
    //        chars in the log).
    //   (iii) neither (user edited our output, or a different window /
    //        fresh context) -> F3 block slice: the current block (the last
    //        K+1 logical lines, K = hook-counted Shift+Enters) is translated
    //        and the verbatim prefix before it is preserved by the same
    //        recomposition machinery as (ii) - the whole-capture
    //        re-translation that destroyed 예시1/2/3 (verify 220750 §2 R2)
    //        is gone. The same-hwnd ledger entry SURVIVES (C1/C3 keep);
    //        only a different-hwnd context still clears it.
    // The ledger is per (target hwnd) and both sides are already
    // CRLF-normalized (line passed through NormalizeNewlinesToCRLF above;
    // last_paste_text_ is stored from the equally normalized `translated`),
    // so the comparison is representation-stable. Edit-detection (deletion
    // warning in the delegation) falls out naturally: any change makes the
    // exact/prefix tests fail and route to (iii).
    bool pasted_prefix_skip = false;
    std::wstring pasted_prefix_text;   // (ii): the remembered verbatim prefix
    std::wstring untranslated_tail;    // (ii): the newly typed tail to translate
    // S2 (session 260914_0001, design spec 222500 §2.3/§2.7): the ledger
    // verdict runs in CANONICAL space. ProseMirror re-renders the composer
    // through CRLF->LF / trailing-space trim / NBSP->SP / NFC, which made
    // the pre-S2 byte comparison non-deterministic on the ExactMatch route
    // (BUG-005 §9-3). Canonicalizing BOTH sides keeps the comparison strict
    // byte equality (ADR-001: no fuzzy matching, ever) while making the
    // verdict editor-normalization-proof. The !last_paste_canonical_.empty()
    // guard is the spec §2.7 fast-path: when no ledger is active the block
    // is unreachable anyway, so the first-ever Enter pays no NFC cost. The
    // lifecycle contract (worker.hpp §7.1.1 comment) guarantees the canonical
    // twin is never stale w.r.t. last_paste_text_.
    // REQ-041: ledger presence/verdict as named state (was an anonymous
    // inline switch). k_eff below consumes both; the reader no longer
    // re-derives "was the ledger alive" from side effects.
    // 261209_0001 U6 (v0.10.13): presence additionally requires the SAME
    // Type target revision as at the paste (the I4 snapshot carries
    // type_target_revision; the paste-success block below records it in the
    // ledger). A target change A->B between the paste and this Enter leaves
    // the bytes matching but the identity stale: the gate below refuses, so
    // the capture routes to the normal no-ledger re-translation path (never
    // ExactMatch, never PrefixWithTail, never the REQ-F5 promote) and a
    // successful paste re-anchors the ledger at the new revision. The
    // same-revision arms (same target, source-only/theme changes, same-value
    // re-picks - none of which advance the U5 revision) keep the established
    // send-of-output contracts byte-identical.
    bool ledger_present = false;
    PasteLedgerVerdict ledger_verdict = PasteLedgerVerdict::NoMatch;
    if (!line.empty() && !last_paste_canonical_.empty() &&
        PasteLedgerTargetRevisionMatches(last_paste_target_, task.target_hwnd,
                                         last_paste_type_target_revision_,
                                         snap.type_target_revision)) {
        ledger_present = true;
        const std::wstring line_canonical = CanonicalFormForLedger(line);
        switch (AnalyzeCaptureVsLastPaste(line_canonical, last_paste_canonical_)) {
            case PasteLedgerVerdict::ExactMatch:
                ledger_verdict = PasteLedgerVerdict::ExactMatch;
                pasted_prefix_skip = PastedPrefixNeedsSkip(true, was_smart_bypassed, false);
                break;
            case PasteLedgerVerdict::PrefixWithTail:
                ledger_verdict = PasteLedgerVerdict::PrefixWithTail;
                // S2 v2 re-specified slice (spec §2.3): BOTH the verbatim
                // prefix source and the tail slice live in CANONICAL space.
                // Tail offset = last_paste_canonical_.size(): a whole-unit
                // boundary (last_paste_canonical_ is a complete stored
                // string), so the split can never land inside a surrogate
                // pair - and, unlike the pre-S2 original-space offset, it
                // cannot amputate leading characters of the user's newly
                // typed tail when CRLF/NFC shifted the lengths (spec §2.4).
                pasted_prefix_text = last_paste_canonical_;
                untranslated_tail.assign(line_canonical, last_paste_canonical_.size(),
                                         line_canonical.size() - last_paste_canonical_.size());
                break;
            case PasteLedgerVerdict::NoMatch:
                break;
        }
    } else if (!line.empty() && !last_paste_canonical_.empty() &&
               last_paste_target_ == task.target_hwnd &&
               last_paste_type_target_revision_ != snap.type_target_revision) {
        // 261209_0001 U6: same window, remembered text, but the Type target
        // changed since the paste - the ledger is ignored for THIS capture
        // (the stale ExactMatch A->B defect). Shape-only: revisions only,
        // never content. The entry itself is left in place: the successful
        // re-translation below re-anchors it, and the U5 counter never
        // returns to the old value (A->B->A increments twice), so a stale
        // entry can never alias back into validity.
        DIAG_LOG("PIPELINE", "stage=ledger_skip reason=target_revision_mismatch "
                             "ledger_rev=%llu snap_rev=%llu decision=no_ledger_retranslate",
                 static_cast<unsigned long long>(last_paste_type_target_revision_),
                 static_cast<unsigned long long>(snap.type_target_revision));
    }
    // REQ-041 (session 260917, Reddit 재번역 사용자 보고): the K the F3 slice
    // may actually use. ledger_present && NoMatch means this window received
    // a successful translation paste whose bytes now FAIL to match - proof
    // that something above the current line changed (user edit, or an editor
    // re-serialization outside S2's canonical form). At that moment the
    // keystroke accounting behind K ("one document newline == one Shift+Enter
    // the hook saw") has lost its premise, so trusting K could reach BACK
    // into already-translated lines and re-translate (then paste-back
    // overwrite) them - the exact user report. Cap K to 0 = translate the
    // last logical line only; the verbatim prefix comes from the live capture
    // bytes, so edits above survive untouched. No-ledger captures (fresh
    // composition / window switch) keep the raw K: the whole fresh block
    // still translates (verify 220750 예시1 contract). The refine branch can
    // only run on PrefixWithTail (never capped), so passing k_eff there is
    // identical to k_block by construction. See worker.hpp
    // EffectiveSliceKForVerdict for the full rationale + rejected alternatives.
    const int k_eff = EffectiveSliceKForVerdict(k_block, ledger_present, ledger_verdict);
    if (k_eff != k_block) {
        DIAG_F("WORKER/ExecuteTask/045: dead-ledger NoMatch; K %d -> %d (last logical line only; prefix held verbatim from live capture)\n",
               k_block, k_eff);
    }
    // F3 (session 260908_0003, verify 220750 §6 adopted design): block-slice
    // from whole capture. The CURRENT block is the last K+1 logical lines of
    // the capture (K = hook-counted Shift+Enters of the current composition,
    // REQ-041: capped to 0 on dead-ledger NoMatch); everything before the
    // slice point is earlier (already-translated or foreign) content and
    // joins the REQ-F2 PrefixWithTail recomposition machinery, so the Ctrl+V
    // replacement is [prefix verbatim][block translated] - earlier blocks
    // keep their text AND their language (예시1/2/3), and the ledger
    // re-anchors to the recomposed post-replace state (the successful-paste
    // store IS the design §3 re-anchor). The slice replaces the legacy
    // whole-capture translation exactly in the arms that destroyed the
    // examples (R2 NoMatch with an empty/foreign ledger, R4 after C3 clears).
    // For the ledger-protected PrefixWithTail arm the ledger end is a LOWER
    // bound of the block start (the pasted text stays verbatim), and the
    // separator run the send-through Enter deposited between ledger and new
    // typing is moved into the verbatim prefix too - the engine never sees a
    // leading bare newline (it churns or drops it: the line-merge risk the
    // ledger-keep introduced). On EM-tracked captures the slice is a
    // provable no-op: an EM selection covers exactly the current block,
    // which contains exactly K boundaries, and FindCurrentBlockStart wants
    // K+1 -> clamps to 0 (whole block, as-is).
    // REQ-042: the slice outcome is hoisted so the tail-unchanged
    // short-circuit below can consult it; the default (slice never ran)
    // keeps every pre-existing arm byte-identical.
    F3BlockSliceSplit f3{false, false, false};
    if (!line.empty() && !pasted_prefix_skip) {
        // S2 F1 (adversarial review 080100 Q4b): the F3 refine stage is the
        // ONE definition shared with the tests (win32_input.hpp
        // F3BlockSliceRefine) - the regression grid must execute the real
        // production composition, not a re-derived simulation. line_canonical
        // is non-empty exactly when the S2 ledger verdict ran above (the
        // canonical PrefixWithTail split is the refine input); the empty
        // fast-path keeps the NoMatch/no-ledger arms byte-identical.
        const std::wstring line_canonical =
            (untranslated_tail.empty() && pasted_prefix_text.empty())
                ? std::wstring()
                : CanonicalFormForLedger(line);
        f3 = F3BlockSliceRefine(
            line, k_eff, line_canonical, pasted_prefix_text, untranslated_tail);
        if (f3.empty_block) {
            // Empty current block (capture ends on a separator with nothing
            // typed after it): the prefix is earlier content and MUST NOT be
            // re-translated. Hand the Enter to the app (same send-of-output
            // mechanics as the ExactMatch skip; the line-break the user just
            // asked for lands). The ledger is KEPT (F3 chain coherence):
            // nothing was pasted or edited here beyond the newline the app
            // inserts after the remembered text, so the entry still
            // describes live text and the next capture stays a
            // PrefixWithTail (byte-comparison self-invalidation remains the
            // stale-memory guard, same reasoning as the C1 keep).
            DIAG_F("WORKER/ExecuteTask/041: block slice is empty (capture ends at a line separator, K=%d, len=%zu); prefix held verbatim, Enter handed to the app (no re-translation)\n",
                   k_eff, line.size());
            DIAG_LOG("PIPELINE", "stage=send_through decision=f3_empty_block_slice duration_ms=%llu",
                     ::GetTickCount64() - t_task_start);
            if (RescueLiveSelectionNeedsConsume(provenance.rescued, !line.empty()) &&
                ConsumeRescueSelectionIdentityPaste(line, task.target_hwnd, backup, restorer.active, nullptr)) {
                DIAG_F("WORKER/ExecuteTask/044: rescue-captured whole-document selection consumed by identity paste before send-through (empty-tail arm); the Enter cannot replace a live selected span\n");
            }
            SendThroughWithNewlineTracking(task.target_hwnd, task.is_shift_enter);
            return;
        }
        if (f3.sliced) {
            // Slice owns this capture (NoMatch / foreign / no ledger) or
            // refines the ledger-protected PrefixWithTail split down to the
            // block boundary (block_start was floored at the ledger end
            // above, so the re-derivation never SHRINKS the verbatim prefix
            // below what the ledger proved). Either way: verbatim prefix +
            // translated block tail; the recomposition covers the whole
            // captured span exactly.
            DIAG_LOG("PIPELINE", "stage=block_slice%s K=%d K_eff=%d cap=%d capture_len=%zu prefix_len=%zu block_len=%zu",
                     f3.refines_ledger ? "_ledger_refine" : "",
                     k_block, k_eff, (k_eff != k_block) ? 1 : 0, line.size(),
                     pasted_prefix_text.size(), untranslated_tail.size());
        }
    }
    // 261108_0002 (WS2) item 4: same-line target-language prefix splitter.
    // The user report: after a first translation the user keeps typing in the
    // SAME input box, so ONE logical line becomes [translated text][newly
    // typed source text]. FindCurrentBlockStart only splits on line breaks,
    // and ShouldTranslate(line) sees a mixed-script line whose dominant script
    // is the TARGET one - so the whole line was smart-bypassed and the
    // appended sentences were never translated. This seam splits the line at
    // a deterministic boundary (sentence terminator / emoji / shortcode /
    // zero-width / ellipsis), keeps the leading target-language run verbatim
    // and sends only the source-script suffix to the engine.
    //
    // Guards (all must hold; each one keeps a pre-WS2 behavior intact):
    //   - the F3 slice left NO tail (a real ledger/block tail always wins:
    //     it is a proven byte boundary, this splitter is a heuristic one);
    //   - NOT an ExactMatch ledger verdict (that capture is our own output;
    //     splitting it would translate our own translation).
    // The empty-block arm returned above, and the splitter itself refuses
    // multi-line captures and an AUTO/unknown target (fail open to the legacy
    // whole-line path), so this seam only adds a boundary F3 could not see.
    if (!line.empty() && !pasted_prefix_skip &&
        untranslated_tail.empty() && ledger_verdict != PasteLedgerVerdict::ExactMatch) {
        const std::uint32_t target_script_mask =
            ScriptMaskForLanguageCode(NormalizeLanguageCode(snap.type_target_language));
        const SameLinePrefixSplit same_line =
            SplitSameLineTargetPrefix(line, target_script_mask);
        if (same_line.split) {
            pasted_prefix_text.assign(line, 0, same_line.prefix_len);
            untranslated_tail.assign(line, same_line.prefix_len,
                                     line.size() - same_line.prefix_len);
            DIAG_LOG("PIPELINE", "stage=same_line_split capture_len=%zu prefix_len=%zu tail_len=%zu target_mask=%u",
                     line.size(), pasted_prefix_text.size(), untranslated_tail.size(),
                     static_cast<unsigned int>(target_script_mask));
        }
    }
    // 261108_0002 (WS2) item 1: the ledger/block split leaves the separator
    // space at the FRONT of the tail (CanonicalFormForLedger trims trailing
    // whitespace only, so "<ledger> :laughing: ..." splits into
    // " :laughing: ..."). The engine must not receive that leading space.
    // The ORIGINAL first character is recorded first: the recomposition below
    // (item 5) inserts the boundary space between prefix and translation based
    // on it, and trimming must not change that verdict.
    const bool tail_had_leading_ws =
        !untranslated_tail.empty() && IsSameLineBoundarySpace(untranslated_tail.front());
    const std::wstring tail_for_engine =
        untranslated_tail.empty() ? std::wstring() : TrimLeadingHorizontalSpace(untranslated_tail);
    // 261108_0002 (WS2) item 2: tail-level smart-bypass re-evaluation. The
    // whole-line flag (was_smart_bypassed, above) keeps its existing
    // semantics for every consumer that predates WS2 (ExactMatch skip, the
    // empty-capture gates, the DIAG lines, the identity-outcome predicate).
    // The TRANSLATION decision, however, must judge the text the engine will
    // actually receive: a target-dominant line whose appended tail is in the
    // source language is "already target language" as a WHOLE line, yet the
    // tail itself is exactly what the user wants translated. Computed only
    // when a tail exists; the empty-tail case keeps the whole-line verdict
    // byte-identical.
    const bool tail_smart_bypassed =
        !tail_for_engine.empty() &&
        !ShouldTranslate(tail_for_engine, snap.type_target_language, snap.type_source_language);
    const bool translate_decision_bypassed =
        untranslated_tail.empty() ? was_smart_bypassed : tail_smart_bypassed;
    // REQ-042 (session 260917_0002, 사용자 Reddit 현장 검증 후속): the
    // tail-unchanged short-circuit. On the REQ-041-capped arm (dead ledger +
    // NoMatch -> k_eff=0) the block is the capture's last logical line; when
    // that line is byte-identical (canonical space, S2 exact-match doctrine -
    // no fuzzy, ever) to the ledger's own last line, the engine would receive
    // nothing but our own previous output. Translating it again buys latency
    // at best and rephrase-churn over the whole paste-back span at worst
    // (the user's "why are you translating the entire text?" report). Skip
    // the engine AND the paste entirely: the verbatim prefix (the user's
    // edits included) already sits live in the target, so the intercepted
    // Enter is handed over with zero editor transactions.
    if (f3.sliced && DeadLedgerTailUnchanged(ledger_present, ledger_verdict, k_eff,
                                             CanonicalFormForLedger(untranslated_tail),
                                             LastLogicalLine(last_paste_canonical_))) {
        DIAG_F("WORKER/ExecuteTask/046: dead-ledger NoMatch with the last line byte-identical to the ledger's own last line (capture_len=%zu prefix_len=%zu); no engine call, no re-paste - prefix (user edits included) already live, Enter handed to the app\n",
               line.size(), pasted_prefix_text.size());
        DIAG_LOG("PIPELINE", "stage=send_through decision=tail_unchanged_shortcircuit "
                             "duration_ms=%llu",
                 ::GetTickCount64() - t_task_start);
        // REQ-042 계획-2: the one silent gap left in this arm - text the user
        // typed/inserted ABOVE the last line is preserved verbatim but never
        // reaches the engine (the REQ-041 under-slice, a deliberate safety
        // direction). When the prefix still holds translatable text, surface
        // the localized notice (main.cpp -> TooltipWindow::ShowMessageThreadSafe)
        // so the skip reads as policy, not failure. Pure notification: no
        // paste/selection/ledger state changes here.
        const bool residue_translatable =
            !pasted_prefix_text.empty() &&
            ShouldTranslate(pasted_prefix_text, snap.type_target_language,
                            snap.type_source_language);
        if (UntranslatedResidueNoticeWarranted(true, residue_translatable,
                                               ClassifyAppWindow(task.target_hwnd) ==
                                                   AppCategory::CategoryB,
                                               static_cast<bool>(untranslated_residue_cb_))) {
            DIAG_F("WORKER/ExecuteTask/047: verbatim prefix still holds translatable text; untranslated-residue notice dispatched (under-slice is policy, not failure)\n");
            untranslated_residue_cb_();
        }
        // BUG-005 contract: a SelectAll-RESCUED capture means a LIVE whole-
        // document selection in the structured editor - handing the Enter
        // through over it would REPLACE the document (the exact BUG-005 data
        // loss). Same identity-paste consume as every other send-through
        // terminal before the helper runs.
        if (RescueLiveSelectionNeedsConsume(provenance.rescued, !line.empty()) &&
            ConsumeRescueSelectionIdentityPaste(line, task.target_hwnd, backup, restorer.active, nullptr)) {
            DIAG_F("WORKER/ExecuteTask/044: rescue-captured whole-document selection consumed by identity paste before send-through (tail-unchanged arm); the Enter cannot replace a live selected span\n");
        }
        SendThroughWithNewlineTracking(task.target_hwnd, task.is_shift_enter);
        // Ledger KEPT (same discipline as the /041 arm): nothing was pasted
        // or edited below the slice point, so the entry still describes the
        // live tail and self-invalidates by byte comparison on the next task.
        return;
    }
    if (pasted_prefix_skip) {
        DIAG_F("WORKER/ExecuteTask/038: capture equals last pasted translation (len=%zu); Enter handed to the app (send-of-output, no re-translation)\n",
               line.size());
        DIAG_LOG("PIPELINE", "stage=send_through decision=pasted_prefix_skip duration_ms=%llu",
                 ::GetTickCount64() - t_task_start);
        // Same contract as the smart-bypass send-through below: release the
        // block selection (Ctrl+V of the next task must not clobber it) and
        // hand the intercepted Enter to the app.
        if (RescueLiveSelectionNeedsConsume(provenance.rescued, !line.empty()) &&
            ConsumeRescueSelectionIdentityPaste(line, task.target_hwnd, backup, restorer.active, nullptr)) {
            DIAG_F("WORKER/ExecuteTask/044: rescue-captured whole-document selection consumed by identity paste before send-through (exact-match arm); the Enter cannot replace a live selected span\n");
        }
        SendThroughWithNewlineTracking(task.target_hwnd, task.is_shift_enter);
        // F3 C1 hardening (session 260908_0003, verify 220750 §2 R1->R2 and
        // §7 예시1): the redundant-Enter (send-of-output) NO LONGER clears
        // the ledger. The pre-F3 clear was the chain-break that armed the R2
        // whole-document destruction: paragraph 2 typed after a redundant
        // Enter met an EMPTY ledger -> NoMatch -> [0..caret) whole
        // re-translate. The ledger is content-self-invalidating
        // (AnalyzeCaptureVsLastPaste byte-prefix): keeping it is SAFE in
        // every outcome -
        //  - editor (auto_send=0, text stays live): the kept entry is now
        //    the prefix of the new accumulation -> next Enter = PrefixWithTail
        //    (tail-only translation, explicit chain protection without
        //    relying on the hook's K count);
        //  - chat send (input cleared by the app): the next capture cannot
        //    byte-match the stale entry -> NoMatch -> the F3 block slice
        //    (K=0 -> whole current capture) owns the new accumulation from
        //    the document start, and the successful paste re-anchors the
        //    ledger anyway.
        // No clear here; the one-shot semantics are preserved by these two
        // self-invalidation mechanisms (verify 220750 §7 explicit guidance
        // against clearing on non-EM CategoryB ExactMatch).
        return;
    }
    // 261108_0002 (WS2) item 2: the translation decision reads the TAIL-level
    // bypass when a tail exists (see the tail_smart_bypassed computation
    // above). With an empty tail translate_decision_bypassed IS
    // was_smart_bypassed, so every pre-WS2 arm is byte-identical.
    const bool should_translate = !line.empty() && !translate_decision_bypassed;
    DIAG_F("WORKER/ExecuteTask/034: captured %zu chars, should_translate=%d\n",
            line.size(), should_translate ? 1 : 0);
    // REQ-051 (symptom A-2): a non-empty capture is the recovery signal for
    // the dropped-chord streak latch - the capture seam demonstrably reads the
    // target again, so a later dropped-chord notice may re-arm. Benign empty
    // shapes (provably-empty exemption, smart bypass) leave the streak
    // untouched.
    // 261231_P1 (FIX-004): the B-2 engine-failure streak is NO LONGER reset
    // here. A non-empty capture only proves Ctrl+C worked, not that the engine
    // answered; resetting on every capture pinned consecutive_engine_failures_
    // at 0 right before the +1 increments below, so the REQ-051 B-2 threshold
    // (EnterEngineFailureSurfacesModal: 3) was unreachable and the repair
    // modal could never fire. The streak resets only at the engine-success
    // convergence (the `else if (!translated.empty())` arm of the
    // engine_unavailable_cb_ block) and on a legitimate smart-bypass
    // pass-through (the bypass send-through arm below) - both non-failure
    // outcomes.
    if (!line.empty()) {
        dropped_chord_streak_ = 0;
    }
    // Session 260913_0001 (Phase B, debug report 022121 §8-1): an empty
    // capture is no longer one flat `capture_empty` label - the capture
    // seam's shape-only verdict (guard_abort / copy_chord_failed /
    // empty_selection / empty_tail / editor_excluded) names the cause,
    // which is exactly what made the Reddit long-post incident
    // undiagnosable from the user's description alone.
    // 261108_0002 (WS2) item 2: the trailing tail_bypass= field names the
    // gate that actually decided when a tail exists (0 = no tail, the
    // whole-line flag owns the decision; 1 = tail-level re-evaluation ran).
    // Appended AFTER reason= so every existing log parser keeps its match.
    DIAG_LOG("PIPELINE", "stage=bypass_decision smart_bypass=%d should_translate=%d reason=%s tail_bypass=%d",
             was_smart_bypassed ? 1 : 0, should_translate ? 1 : 0,
             line.empty() ? EnterCaptureResultName(capture_result)
                          : (translate_decision_bypassed ? "already_target_language" : "translate"),
             untranslated_tail.empty() ? 0 : (tail_smart_bypassed ? 1 : 0));

    // V10F FUP-04 (Option C, session 261122_0002 P2-D): the rescued-over-guard
    // shape. A SelectAll-RESCUED capture (BUG-002: the keyboard-geometry chords
    // could not confirm on a structured contenteditable target, so Ctrl+A took
    // the whole document) whose slice verdict is empty-tail or over-guard
    // returns EMPTY - and used to reach the R5 empty-capture machinery below,
    // which is wrong twice over: the "no text selected" notice is FALSE (the
    // selection held the whole document), and the REQ-034 paste-window arm can
    // hand the intercepted Enter over while that whole-document Ctrl+A
    // selection is still LIVE (Enter replaces it - the BUG-005 data-loss
    // class). The capture seam reports the raw rescued payload out of band
    // (CopySelectedText's out_raw_rescue_text) for exactly these two verdicts;
    // consume the live selection with the SAME identity-paste mechanism the
    // sub-guard empty-tail arm (/041) and every other send-through terminal use
    // (byte-safe: the selection spans exactly the pasted text back), then hand
    // the Enter over. Placement: after the bypass log so every pre-existing
    // DIAG keeps its order, before the paste-window/promote/hold gates so no
    // empty-capture arm can claim this shape. Non-rescue empties and non-empty
    // captures keep out_raw_rescue_text empty and flow through the existing
    // paths byte-identically.
    if (RescueRawPayloadNeedsConsume(provenance.rescued, line.empty(),
                                     !raw_rescue_text.empty())) {
        DIAG_F("WORKER/ExecuteTask/059: SelectAll-rescued whole-document capture reported %s (raw_len=%zu); consuming the live selection with the identity paste before send-through\n",
               EnterCaptureResultName(capture_result), raw_rescue_text.size());
        DIAG_LOG("PIPELINE", "stage=send_through decision=rescue_raw_consume reason=%s raw_len=%zu duration_ms=%llu",
                 EnterCaptureResultName(capture_result), raw_rescue_text.size(),
                 ::GetTickCount64() - t_task_start);
        if (ConsumeRescueSelectionIdentityPaste(raw_rescue_text, task.target_hwnd, backup,
                                                restorer.active, nullptr)) {
            DIAG_F("WORKER/ExecuteTask/044: rescue-captured whole-document selection consumed by identity paste before send-through (rescue-raw arm); the Enter cannot replace a live selected span\n");
        }
        SendThroughWithNewlineTracking(task.target_hwnd, task.is_shift_enter);
        // The ledger is KEPT (same discipline as /041 and /042): nothing was
        // pasted or edited below the slice point, so a same-window entry still
        // describes live text and self-invalidates by byte comparison.
        return;
    }

    // R5 (Debug-Surgical): the bare-Enter path's empty capture is no longer
    // silent. Gate-11 evidence (R5 report section 2.2): CopySelectedText
    // returned empty, so the user's original text is still sitting in the
    // target app. Passing the Enter through here would SUBMIT it untranslated
    // with no feedback - exactly the reported failure ("Enter sent my text
    // untranslated, no tooltip"). Per the R1 mandate (a tooltip must always
    // land), hold the send in this exact case and surface the existing
    // localized TooltipNoSelection notice via the thread-safe marshal path
    // (SetEmptyCaptureCallback / ShowMessageThreadSafe). The Enter keypress
    // is NOT re-sent: the user's next bare Enter retries the full pipeline.
    // A SMART BYPASS (already-in-target) is a positive product decision, not
    // a failure: it keeps the historical ReleaseSelectionOnce + send-through
    // behavior and must NOT trigger the hold (pinned by EmptyCaptureNeedsHold).
    // The hold applies ONLY when a notice can actually land (empty_capture_cb_
    // registered at startup); without the seam this degrades to the legacy
    // send-through below rather than creating a new silent-swallow path.
    //
    // REQ-034 F3-B paste-window gate (design 173700_architect §2.2.1), checked
    // BEFORE the hold branch: an empty capture within kPasteEmptySuppressMs of
    // the last SUCCESSFUL paste is the last==caret geometry (empty EM_SETSEL
    // range -> Ctrl+C changes nothing -> stale-refuse -> empty), i.e.
    // the user's re-translation retry, NOT a "no selection" mistake. Suppress
    // the notice and hand Enter to the app exactly like the legacy send-through
    // (ReleaseSelectionOnce + SendEnterKey): the retry Enter line-breaks/sends
    // normally instead of being blocked by a false TooltipNoSelection (log
    // L432/563/601 repetition). Outside the window (no paste sentinel 0, or
    // elapsed) the R5 hold below runs UNCHANGED (C-5); the
    // EmptyCaptureNeedsHold predicate itself is untouched - the window is
    // shared-worker-only state, so the gate composes the two pure predicates
    // here and the tests fold the same composition (PasteWindowSuppressesNotice).
    const bool empty_capture_hold = EmptyCaptureNeedsHold(line.empty(), was_smart_bypassed);
    const ULONGLONG t_notice_gate_now = ::GetTickCount64();
    if (empty_capture_hold &&
        PasteWindowSuppressesNotice(t_notice_gate_now,
                                    last_paste_ms_.load(std::memory_order_relaxed))) {
        DIAG_F("WORKER/ExecuteTask/036: empty capture within paste window (elapsed %llums <= %ums); silent send-through (no no-selection notice)\n",
               t_notice_gate_now - last_paste_ms_.load(std::memory_order_relaxed),
               static_cast<unsigned int>(kPasteEmptySuppressMs));
        DIAG_LOG("PIPELINE", "stage=empty_capture decision=paste_window_suppress action=send_through_no_notice "
                             "duration_ms=%llu",
                 t_notice_gate_now - t_task_start);
        // Option E (A-005 observability): state the benign-skip provenance so a
        // WIN32_INPUT-line-agnostic grep classifies this empty capture as the
        // intended post-paste newline, not a swallowed Enter.
        DIAG_LOG("PIPELINE", "stage=empty_capture provenance=benign_skip basis=paste_window_sentinel(armed_by_pipeline_paste, win32_/004 EM provably-empty is the capture-side twin) action=send_through_no_notice");
        // Never log the captured body (R5 rule): the capture IS empty anyway.
        // REQ-036 FIX-1 (session 260907, debug report): the send-through Enter
        // below inserts the current block's terminator (editor) - sample the
        // caret BEFORE the release (VK_RIGHT moves it), settle + store after.
        SendThroughWithNewlineTracking(task.target_hwnd, task.is_shift_enter);
        return;
    }
    // REQ-F5 (session 260908_0001): POST-window empty-capture promotion. The
    // 036 paste-window suppress above covers only the first 2 s. After that,
    // an empty capture whose live caret equals the remembered paste-end
    // offset is the send-of-output geometry (auto_send=0 left the translation
    // sitting there; the user's bare Enter is now a SEND): promote to the
    // ExactMatch send-through contract instead of the 035 hold. Every other
    // empty capture (moved caret, deletion, typed-then-cleared, no ledger,
    // different hwnd, unknown offset) refuses and keeps the 035 hold.
    // 261209_0001 U6: the ledger validity test is the SAME
    // PasteLedgerTargetRevisionMatches predicate as the byte-comparison gate
    // above - after a target change A->B the remembered paste is no longer
    // this target's output, so an empty capture must NOT promote A's text to
    // a send-through; it keeps the normal no-ledger empty-capture path.
    const bool last_paste_valid =
        PasteLedgerTargetRevisionMatches(last_paste_target_, task.target_hwnd,
                                         last_paste_type_target_revision_,
                                         snap.type_target_revision) &&
        (last_paste_end_offset_ != kEditCaretUnknown);
    const DWORD now_caret =
        last_paste_valid ? EditCaretTracker_SampleCaret(task.target_hwnd)
                         : kEditCaretUnknown;
    if (EmptyCapturePromotesToSend(line.empty(), was_smart_bypassed, last_paste_valid,
                                   now_caret == last_paste_end_offset_)) {
        DIAG_F(
                "WORKER/ExecuteTask/039: empty capture on bare-Enter path promoted to "
                "send-of-output (caret %lu == paste-end %lu, no edit since paste); "
                "Enter handed to the app\n",
                static_cast<unsigned long>(now_caret),
                static_cast<unsigned long>(last_paste_end_offset_));
        DIAG_LOG("PIPELINE", "stage=empty_capture decision=promote_exact_match action=send_through_no_notice "
                             "duration_ms=%llu",
                 ::GetTickCount64() - t_task_start);
        // Option E (A-005 observability): post-window twin of the /036 provenance.
        DIAG_LOG("PIPELINE", "stage=empty_capture provenance=benign_skip basis=caret_equals_paste_end(no_edit_since_paste) action=send_through_no_notice");
        // Site 5: pass the pre-sampled caret (sampled above before the promote
        // gate); the helper skips its own SampleCaret - the /039 baseline stays.
        SendThroughWithNewlineTracking(task.target_hwnd, task.is_shift_enter, now_caret);
        // 261231_P1 (FIX-005 follow-up): the one-shot clear below assumes the
        // Enter was actually handed to the app. A foreground-gate skip injected
        // nothing, so the ledger must stay intact - the next bare Enter then
        // still promotes to send-of-output instead of losing the memory (the
        // user's Enter is swallowed either way).
        if (SendThroughInjectedLastCall()) {
            // Same one-shot ledger contract as the ExactMatch skip: this output
            // has now been sent, so a fresh accumulation context starts.
            last_paste_target_ = nullptr;
            last_paste_text_.clear();
            // S2 (spec §7.1.1): the canonical twin clears ADJACENT to the
            // original - no code path may clear one without the other.
            last_paste_canonical_.clear();
            // 261209_0001 U6: the target-revision identity resets with the same
            // adjacency discipline (0 = the meaningless/no-memory value).
            last_paste_type_target_revision_ = 0;
            last_paste_end_offset_ = kEditCaretUnknown;
        } else {
            DIAG_F("WORKER/ExecuteTask/067: send-through injection skipped on the /039 promote arm (foreground mismatch); paste ledger preserved\n");
        }
        return;
    }
    // A-004 Option A (user-approved decisions.md 09-09 08:32): has_text=0
    // fast-path send-through. An image-only backup clipboard (no CF_UNICODETEXT)
    // whose sequence never moved across ALL copy chords proves the target input
    // holds no selectable text (out-of-band image paste + bare send-Enter; live
    // repro 05:35:33-40: 3 Enters swallowed by the R5 hold). Stale-read safety
    // is preserved: any committed copy moves the sequence and refuses this path.
    // Disjoint from the REQ-034 F3-B EM exemption (category=1 carries has_text=1
    // in every A-005 event), and the normal-text empty-selection hold requires
    // has_text=1, so both keep their exact existing behavior.
    if (empty_capture_hold && clip_backup_ok && !backup.text.has_value() &&
        ::GetClipboardSequenceNumber() == clip_seq_at_capture) {
        DIAG_F("WORKER/ExecuteTask/042: empty capture with image-only clipboard (has_text=0) and clipboard sequence unchanged since capture start (no chord committed a copy); R5 hold bypassed, send-Enter handed to the app\n");
        DIAG_LOG("PIPELINE", "stage=empty_capture decision=has_text0_fastpath action=send_through_no_notice duration_ms=%llu",
                 ::GetTickCount64() - t_task_start);
        SendThroughWithNewlineTracking(task.target_hwnd, task.is_shift_enter);
        return;
    }
    if (empty_capture_hold && empty_capture_cb_) {
        // REQ-051 (symptom A-2): the dropped-chord class (the capture seam
        // reports CopyChordDropped - a selection-capable geometry whose
        // synthetic Ctrl+C never committed after the full retry budget). The
        // text the user typed is still sitting in the target app, so the R5
        // hold contract applies exactly like the no-selection case; the
        // NOTICE differs - the existing TooltipCopyFailed ("couldn't copy
        // the selection, check the target app") is honest for a dropped
        // chord, while TooltipNoSelection would mislabel a selection the app
        // failed to grab. The DroppedChordFailureStreakSurfaces policy
        // surfaces it ONCE per consecutive streak (the main.cpp:748 latch
        // algebra); without a registered callback this degrades to the
        // established no-selection notice, never to a silent swallow.
        if (capture_result == EnterCaptureResult::CopyChordDropped &&
            copy_chord_failed_cb_) {
            ++dropped_chord_streak_;
            DIAG_F(
                    "WORKER/ExecuteTask/048: dropped copy chord on bare-Enter path "
                    "(streak=%d, smart_bypass=%d); holding send, copy-failed notice "
                    "policy=%s\n",
                    dropped_chord_streak_, was_smart_bypassed ? 1 : 0,
                    DroppedChordFailureStreakSurfaces(dropped_chord_streak_)
                        ? "surface" : "latched");
            DIAG_LOG("PIPELINE", "stage=empty_capture decision=hold_send reason=copy_chord_dropped "
                                 "streak=%d action=%s duration_ms=%llu",
                     dropped_chord_streak_,
                     DroppedChordFailureStreakSurfaces(dropped_chord_streak_)
                         ? "copy_failed_notice" : "notice_latched",
                     ::GetTickCount64() - t_task_start);
            ReleaseSelectionOnce();
            if (DroppedChordFailureStreakSurfaces(dropped_chord_streak_)) {
                copy_chord_failed_cb_();
            }
            return;
        }
        DIAG_F(
                "WORKER/ExecuteTask/035: empty capture on bare-Enter path; holding send, "
                "showing no-selection notice (smart_bypass=%d)\n",
                was_smart_bypassed ? 1 : 0);
        DIAG_LOG("PIPELINE", "stage=empty_capture decision=hold_send action=no_selection_notice "
                             "duration_ms=%llu",
                 ::GetTickCount64() - t_task_start);
        ReleaseSelectionOnce();
        empty_capture_cb_();
        return;
    }

    // Check if line is empty or smart bypass says no translation needed
    if (line.empty() || !should_translate) {
        DIAG_LOG("PIPELINE", "stage=send_through decision=bypass_pipeline reason=%s "
                             "duration_ms=%llu",
                 line.empty() ? "empty_capture_no_notice" : "smart_bypass",
                 ::GetTickCount64() - t_task_start);
        // 261226_0001 Wave 0.2 follow-up (Unit C wire, §7.1-2 typing path):
        // name this smart-bypass skip for the pulse seam. The WS2 tail decision
        // judges the tail the engine WOULD have received, so classify that same
        // text (the whole capture when no tail exists); the empty-capture arm
        // yields None through TypingBypassPulseReason and never fires (the R5 /
        // paste-window notices own that surface). Registered-once contract:
        // the wrapper main.cpp registers marshals to the GUI thread itself.
        {
            const std::wstring& pulse_text =
                untranslated_tail.empty() ? line : tail_for_engine;
            const SmartBypassPulseReason pulse_reason = TypingBypassPulseReason(
                line.empty(), should_translate, pulse_text,
                snap.type_target_language, snap.type_source_language);
            if (pulse_reason != SmartBypassPulseReason::None && smart_bypass_bypassed_cb_) {
                smart_bypass_bypassed_cb_(pulse_reason);
            }
        }
        // 261231_P1 (FIX-004): a legitimate smart-bypass pass-through (the
        // capture was non-empty and the translation decision said it needs no
        // engine call) is a non-failure outcome - the repair streak recovers
        // here. An empty capture is NOT a pass-through signal and leaves the
        // streak untouched (same discipline as the dropped-chord streak).
        if (translate_decision_bypassed) {
            consecutive_engine_failures_ = 0;
        }
        // 261108_0002 (WS2) item 3: ledger re-anchor on a smart-bypassed
        // Enter after a prior paste. The reported sequence: the user typed
        // ":laughing:", the editor's emoji popup opened, and the Enter that
        // ACCEPTED the popup was intercepted here (punctuation/emoji carries
        // no linguistic content, so the whole line is smart-bypassed). That
        // Enter deposited the shortcode/emoji into the input, so the live
        // text no longer matched the remembered ledger END; the next Enter
        // (after the user typed Korean) then carried the shortcode in its
        // tail and shipped it to the engine. Re-anchoring here keeps the
        // memory pointing at the text that is actually live, so the next
        // capture's tail is only the newly typed text.
        //
        // Guards: a ledger must exist for THIS window, and the capture must
        // still START with it (strict canonical byte prefix, ADR-001 - no
        // fuzzy matching). A capture that already diverged is left alone; the
        // existing self-invalidation then routes the next Enter to F3.
        // 261209_0001 U6: the guard is the SAME PasteLedgerTargetRevisionMatches
        // predicate as the presence gate - after a target change A->B the
        // stale A-paste must not be re-anchored/extended under the new target
        // (the entry stays in place but is ignored until a successful paste
        // re-anchors it at the new revision).
        // This arm RETURNS below, so the task-end ledger-maintenance block
        // (which clears on cross-window / empty-ledger shapes) never runs
        // here - the re-anchor is the only ledger action on this path.
        // 261231_P1 (FIX-005 follow-up): the re-anchor assumes the Enter is
        // actually handed to the app. The same foreground gate the helper uses
        // is checked BEFORE mutating the ledger (a known mismatch skips the
        // re-anchor entirely); the helper's actual injection report below
        // covers the race where the foreground changes between the two samples.
        std::wstring reanchor_prev_text;
        std::wstring reanchor_prev_canonical;
        bool reanchor_applied = false;
        if (SendThroughForegroundGateOpen(task.target_hwnd, ::GetForegroundWindow()) &&
            !line.empty() && !last_paste_canonical_.empty() &&
            PasteLedgerTargetRevisionMatches(last_paste_target_, task.target_hwnd,
                                             last_paste_type_target_revision_,
                                             snap.type_target_revision)) {
            const std::wstring line_canonical_reanchor = CanonicalFormForLedger(line);
            if (line_canonical_reanchor.size() >= last_paste_canonical_.size() &&
                line_canonical_reanchor.compare(0, last_paste_canonical_.size(),
                                                last_paste_canonical_) == 0) {
                DIAG_LOG("PIPELINE", "stage=ledger_maint decision=reanchor reason=smart_bypass_after_paste target=%p old_len=%zu new_len=%zu",
                         reinterpret_cast<const void*>(task.target_hwnd),
                         last_paste_canonical_.size(), line_canonical_reanchor.size());
                reanchor_prev_text = last_paste_text_;
                reanchor_prev_canonical = last_paste_canonical_;
                last_paste_text_ = line;
                last_paste_canonical_ = line_canonical_reanchor;
                reanchor_applied = true;
            }
        }
        // BUG-005: the smart-bypass arm is a send-through terminal that can be
        // reached with a live rescue-captured whole-document selection (all
        // capture scripts already in the target language). Same identity-
        // paste consume as /044 before the intercepted Enter is handed over.
        if (RescueLiveSelectionNeedsConsume(provenance.rescued, !line.empty()) &&
            ConsumeRescueSelectionIdentityPaste(line, task.target_hwnd, backup, restorer.active, nullptr)) {
            DIAG_F("WORKER/ExecuteTask/044: rescue-captured whole-document selection consumed by identity paste before send-through (bypass arm); the Enter cannot replace a live selected span\n");
        }
        // No paste will happen on this path: release the block selection before
        // Enter so the (about to be sent) text cannot be clobbered (REQ-R03).
        // REQ-036 FIX-1 (session 260907, debug report): same send-through
        // contract as the paste-window branch above - sample the caret BEFORE
        // the release, advance the stored offset past the terminator after.
        SendThroughWithNewlineTracking(task.target_hwnd, task.is_shift_enter);
        if (reanchor_applied && !SendThroughInjectedLastCall()) {
            // Foreground changed between the pre-sample and the helper's gate:
            // nothing was sent, so undo the re-anchor. .assign() (not `=`) keeps
            // the S0 G6-4 store-site inventory unchanged (three stores only).
            last_paste_text_.assign(reanchor_prev_text);
            last_paste_canonical_.assign(reanchor_prev_canonical);
            DIAG_F("WORKER/ExecuteTask/068: send-through injection skipped after smart-bypass re-anchor (foreground mismatch); ledger re-anchor rolled back\n");
        }
        return;
    }

    // Indicate translating state on UI pill
    emebalachat::FloatingBadge::BadgeTranslatingScope badge_translating(badge_);
    // REQ-F2 (ii): when the capture is last-paste + a newly typed tail, the
    // ENGINE sees only the tail (the remembered prefix is verbatim - the
    // compounding defect was the whole capture re-entering translation),
    // and the paste recomposes prefix + tail translation so the whole-input
    // selection geometry is still fully covered by the replacement.
    // 261108_0002 (WS2) item 1: the tail reaches the engine WITHOUT the
    // separator whitespace the ledger/block split left at its front
    // (tail_for_engine, computed next to the split). With an empty tail this
    // is `line` exactly as before.
    const std::wstring& engine_input = untranslated_tail.empty() ? line : tail_for_engine;
    // PIPE-1 (session 261104_0001, handoff section 2.1): the Enter pipeline
    // used to hand the engine the raw snap.type_source_language, which under
    // the default config is the "Auto Detect" marker. ShouldTranslate (above)
    // already computed a script detection internally and discarded it, so
    // the prompt lost the source language entirely. Re-detect on the ACTUAL
    // engine input (the REQ-F2 tail slice can differ from `line`) and
    // resolve it through the shared source rule (ADR-A1-2): a pinned
    // type_source_language still wins, while an unambiguous script-specific
    // detection (Korean, kana-bearing Japanese, Russian, Arabic, Thai...)
    // now reaches the engine named. Latin-script text still resolves to the
    // AUTO marker (F5), so the engine's built-in language-ID path is
    // unchanged there. (261111_0001 U6: the "Unknown" guard moved into the
    // DetectLanguageForPrompt accessor below.)
    // 261111_0001 U6 (v0.10.7, R2-02/R2-04): the prompt label comes from
    // the GATED accessor (dominant-script model + Unknown->AUTO), never a
    // raw DetectLanguage call — the same label also feeds the
    // back-translation request below, so the ladder source is governed by
    // this one seam. PIPE-1 contract otherwise unchanged: a pinned
    // type_source_language still wins, script-certain detections reach the
    // engine named, and the "Unknown" guard now lives inside the accessor.
    const std::string detected_engine_src = DetectLanguageForPrompt(engine_input);
    const std::string resolved_engine_src = ResolveEffectiveSource(
        snap.type_source_language, detected_engine_src);
    DIAG_LOG("PIPELINE", "stage=translate begin engine=%s src_len=%zu%s src=%s",
             engine_.GetActiveEngineName().c_str(), engine_input.size(),
             untranslated_tail.empty() ? "" : " (req_f2 tail_only; prefix held verbatim)",
             resolved_engine_src.c_str());

    // REQ-R02: capture the explicit engine status. An empty result is no longer
    // silent - the status below distinguishes privacy-block from engine failure.
    TranslationStatus status = TranslationStatus::Ok;
    const ULONGLONG t_translate_start = ::GetTickCount64();
    // 261121_0002 (T5, design-pick.md "Worker"): the per-task cancel token and
    // the TranslationTaskContext that carries it into this one Translate()
    // call. The token lives exactly as long as the engine leg:
    //   * created immediately before the call and published to the GUI thread
    //     through cancel_mutex_ (RequestCancelTranslation's only source),
    //   * cleared right after the call returns AND at every ExecuteTask exit
    //     through CancelTokenGuard (defensive: the explicit clear below runs
    //     on the normal path, the guard covers an unwind out of the engine),
    // so a stale token can never cancel a later task.
    // on_chunk: the engine reports (completed-tick, total) on the local plan
    // tick and on every request-bearing cloud chunk; the badge setter is
    // thread-safe by construction (it PostMessages cross-thread), and the
    // hint evaluator is worker-thread-local, so this lambda needs no further
    // marshaling.
    std::shared_ptr<std::atomic_bool> cancel_token =
        std::make_shared<std::atomic_bool>(false);
    {
        std::lock_guard<std::mutex> lock(cancel_mutex_);
        cancel_token_ = cancel_token;
    }
    // V10F (session 261122_0002 P2-D): the guard struct now lives in the
    // anonymous namespace above (one definition shared with the selection-
    // replace flow); the construction and every Clear() call are unchanged.
    CancelTokenGuard cancel_guard{cancel_mutex_, cancel_token_};
    TranslationTaskContext ctx;
    // V10F (RISK-03, session 261122_0002 P2-D): the per-request failure-cause
    // carrier. TranslationTaskContext contract: a non-null out_error_detail
    // receives THIS request's bounded, sanitized cause (the manager clears the
    // slot at request entry, so a stale cause can never be read), which is what
    // makes the typing-mode notice race-free - the process-global client slot
    // read below stays only as the fallback. The string outlives the call
    // (same scope as ctx).
    std::string request_error_detail;
    ctx.out_error_detail = &request_error_detail;
    ctx.cancel = cancel_token.get();
    // 261123_0001 ctx-pilot: the two inputs of the LOCAL context gate, both
    // taken from state this task already carries: target_hwnd is the same HWND
    // this task's paste and the history ring use (so a fragment can only hold
    // pairs from THIS window), and local_context_enabled is the user's config
    // flag read from the I4 snapshot above (never a live config re-read here).
    // Both default off, so a config without the key keeps every request on the
    // pre-pilot, context-free wire shape.
    // DEPENDENCY (ctx-pilot): AppConfig::Snapshot::local_context_enabled is
    // added by the config unit with default false.
    ctx.target_hwnd = task.target_hwnd;
    ctx.local_context_enabled = snap.local_context_enabled;
    ctx.on_chunk = [this](std::size_t index, std::size_t total) {
        badge_.SetProgress(index, total);
        OnFirstMultiChunkTick(total);
    };
    std::wstring translated =
        NormalizeNewlinesToCRLF(engine_.Translate(engine_input, resolved_engine_src, snap.type_target_language, &status, ctx));
    // 261121_0002 (T5): the engine leg is over - drop the token now so a badge
    // click landing during the paste / Enter phase is a no-op instead of
    // showing "Cancelling..." for a task that can no longer be cancelled.
    cancel_guard.Clear();
    const bool back_translate_armed = snap.back_translation_enabled && back_translate_cb_;
    std::wstring back_translate_forward_text;
    if (untranslated_tail.empty() && back_translate_armed) {
        back_translate_forward_text = translated;
    }
    if (!untranslated_tail.empty() && !translated.empty()) {
        // Recompose: [remembered verbatim prefix][tail translation]. The
        // pasted result must equal the full input span so the selection is
        // wholly consumed by Ctrl+V (same guarantee as the normal path).
        // 261108_0002 (WS2) item 5: the boundary-space verdict reads
        // tail_had_leading_ws - the ORIGINAL first character of the tail -
        // because the engine input is now trimmed (item 1). Reading the
        // trimmed string here would silently drop the separator space the
        // user typed between the two sentences.
        auto is_ws = [](wchar_t c) { return c == L' ' || c == L'\n' || c == L'\r' || c == L'\t'; };
        if (!pasted_prefix_text.empty() && !is_ws(pasted_prefix_text.back()) &&
            !translated.empty() && !is_ws(translated.front()) &&
            tail_had_leading_ws) {
            translated.insert(translated.begin(), L' ');
            DIAG_F("WORKER: Added boundary whitespace between prefix and translation\n");
        }
        // 261108_0002 (WS3): keep the translated segment only, before the
        // verbatim prefix is prepended; no copy occurs when the seam is off.
        if (back_translate_armed) {
            back_translate_forward_text = translated;
        }
        translated.insert(translated.begin(), pasted_prefix_text.begin(), pasted_prefix_text.end());
    }
    // REQ-003 (session 260909): the translation output is user content - logged
    // only when diag_log_content is on (default off). status/engine/duration/
    // out_len keep the gate-decision and failure triage observable.
    if (diag::ContentLoggingEnabled()) {
        DIAG_LOG("PIPELINE", "stage=translate end status=%d engine=%s duration_ms=%llu "
                             "out_len=%zu out=\"%s\"",
                 static_cast<int>(status), engine_.GetActiveEngineName().c_str(),
                 ::GetTickCount64() - t_translate_start, translated.size(),
                 ToUtf8(translated).c_str());
    } else {
        DIAG_LOG("PIPELINE", "stage=translate end status=%d engine=%s duration_ms=%llu "
                             "out_len=%zu",
                 static_cast<int>(status), engine_.GetActiveEngineName().c_str(),
                 ::GetTickCount64() - t_translate_start, translated.size());
    }

    // 261121_0002 (T5, design-pick.md "Worker"): a USER-INITIATED cancel is not
    // an engine failure. It must not feed the repair streak (the engine is
    // healthy - the user changed their mind), must not surface the
    // engine-unavailable modal, and must not play the failure tone (the tone
    // arm below deliberately excludes Canceled). The dedicated notice replaces
    // all three. The !translated.empty() streak-RESET arm is unaffected by
    // construction: a cancel always arrives with an empty translation. The
    // streak block immediately below cannot count a cancel either - Canceled
    // is in none of its status sets - so the repair streak stays untouched
    // without an extra condition here.
    if (status == TranslationStatus::Canceled) {
        // user cancel: no streak, no modal
        DIAG_F("WORKER/ExecuteTask/057: translation cancelled by the user; "
               "no failure streak, no modal, no error tone, Enter held\n");
        if (translation_cancelled_cb_) {
            translation_cancelled_cb_();
        }
    }
    // REQ-047 D1 (design §A-1, Tech Gate §D1): surface a strict local failure
    // (CloudConsentBlocked / LocalModelMissing) to the user through the modal
    // seam, and reset the modal streak latch on success. Both signals travel
    // through the SAME callback; main.cpp's wrapper decides per-status:
    //   * strict failure -> marshal RequestEngineUnavailableModal through the
    //     SEC-ADJ value queue (GUI thread latch applied at the drain site).
    //   * success (non-empty result) -> clear the GUI-thread latch so a later
    //     recurrence re-arms the modal. The wrapper performs the GUI hop; the
    //     worker thread never touches the latch itself (Tech Gate #2).
    // REQ-051 (session 260921, symptom B-2): the Auto-path EngineFailed (the
    // cloud waterfall also failed) is NO LONGER silent. The failure feeds the
    // consecutive_engine_failures_ streak and surfaces through this SAME seam
    // once EnterEngineFailureSurfacesModal fires (threshold crossed AND the
    // preferred engine is a local leg) - the existing GUI streak latch keeps
    // it to ONE modal per streak. An explicit Google/OpenAI pick never
    // surfaces here (its modal wording would be wrong); its established
    // error-tone-only surface is unchanged.
    if (engine_unavailable_cb_) {
        // 261124_0001: LocalModelLoadFailed joins the strict set — without it
        // the new status would reach the callback seam with NO modal arm at
        // all (a silent failure, worse than the pre-fix wording).
        if (status == TranslationStatus::CloudConsentBlocked ||
            status == TranslationStatus::LocalModelMissing ||
            status == TranslationStatus::LocalModelLoadFailed) {
            ++consecutive_engine_failures_;
            DIAG_F("WORKER/ExecuteTask/030: strict local failure status=%d; "
                   "signaling engine-unavailable modal\n",
                   static_cast<int>(status));
            engine_unavailable_cb_(status);
        } else if (status == TranslationStatus::EngineFailed) {
            ++consecutive_engine_failures_;
            const bool local_leg =
                engine_.GetEngineType() == EngineType::Auto ||
                engine_.GetEngineType() == EngineType::LocalLlama;
            if (EnterEngineFailureSurfacesModal(/*strict_local_status=*/false,
                                                local_leg,
                                                consecutive_engine_failures_)) {
                DIAG_F("WORKER/ExecuteTask/049: engine failure streak %d on a local "
                       "leg; surfacing once through the streak latch\n",
                       consecutive_engine_failures_);
                engine_unavailable_cb_(status);
            } else {
                DIAG_F("WORKER/ExecuteTask/050: engine failure streak %d below the "
                       "local-leg surfacing threshold (or a pure-cloud leg); "
                       "staying silent (error tone only)\n",
                       consecutive_engine_failures_);
            }
        } else if (!translated.empty()) {
            // Translation produced output — the streak that gated the modal is
            // over. Signal the reset through the same marshaled seam.
            consecutive_engine_failures_ = 0;
            engine_unavailable_cb_(TranslationStatus::Ok);
        }
    }

    // 261121_0002 (T5): clear the progress / cancelling display before the
    // RAII translating scope ends, so no progress count or "Cancelling..." state
    // survives into the next task. Both setters are the established thread-safe
    // forms, called from the worker thread.
    badge_.SetProgress(0, 0);
    badge_.SetCancellingThreadSafe(false);

    bool pasted = false;
    // F6 (session 260908_0002, verify 164500 §7): true when this task reached
    // the paste attempt (translation non-empty and != source). PasteAndRestore
    // then fails without injecting anything on three paths: the H1
    // foreground-guard abort (the foreground changed while the translation
    // network call was in flight), a failed clipboard write, or - 261231_P1
    // (FIX-003) - a failed Ctrl+V chord injection (the result PasteAndRestore
    // now propagates). Distinguishing any of those no-paste outcomes from the
    // other no-paste shapes (translation empty / identity) lets the C3 ledger
    // maintenance below preserve a still-valid same-window ledger entry
    // instead of wiping it (the V5 defect: the next Enter then re-translated
    // earlier blocks).
    bool paste_attempted = false;
    // B-6a: set when NotifyReplacement still owes its post-newline call (see
    // branch comment at the paste site and the injection block below).
    bool pending_notify = false;
    // REQ-039 FIX-2 (user log L3450-3760, VS Code window): identity outcome -
    // the engine returned the source unchanged, so nothing is pasted and
    // nothing would inject Enter at the send gate below (auto_send=0,
    // bare Enter). The hook already swallowed the user's Enter; ending the
    // task here is the "엔터치면 넘어가지지도 않고" defect: the caret never
    // advances and every retry re-checks the whole capture. The shared
    // predicate (worker.hpp) keeps worker.cpp and the tests on ONE
    // definition of the send-through verdict.
    const bool identity_outcome = !translated.empty() && translated == line &&
                                  EqualsSourceNeedsSendThrough(line.empty(), was_smart_bypassed);
    if (!translated.empty() && translated != line) {
        // F6: this branch is the ONLY paste attempt in ExecuteTask; a false
        // `pasted` below therefore means the paste did not land: the H1
        // foreground/focus guard aborted it, the clipboard write failed, or -
        // 261231_P1 (FIX-003) - the Ctrl+V chord injection failed (surfaced by
        // PasteAndRestore). All are no-paste outcomes: no ledger write, the
        // scope-exit restorer stays armed, and the REQ-R03 release below runs.
        paste_attempted = true;
        // H1 guard: pass the captured target HWND. PasteAndRestore re-verifies the
        // foreground window immediately before Ctrl+V and aborts on mismatch.
        //
        // F7 (session 260908_0002, log 문제2 clipboard_restored=0): PasteAndRestore
        // reports whether it actually confirmed the ORIGINAL clipboard (text +
        // extra formats) is back before returning. The DIAG field below now logs
        // that REAL outcome (1 = restored, 0 = restore not confirmed yet) instead
        // of the old inverted `pasted ? 0 : 1` shorthand, which read as "restore
        // never happens" in every successful-paste log line and drove this task.
        bool restore_ok = false;
        const ULONGLONG t_paste_start = ::GetTickCount64();
        pasted = PasteAndRestore(translated, backup, task.target_hwnd, &restore_ok);
        DIAG_LOG("PIPELINE", "stage=paste result=%d target_hwnd=%p duration_ms=%llu "
                             "clipboard_restored=%d",
                 pasted ? 1 : 0, reinterpret_cast<const void*>(task.target_hwnd),
                 ::GetTickCount64() - t_paste_start, restore_ok ? 1 : 0);
        // If !pasted (H1/focus abort, failed clipboard write, or - 261231_P1
        // FIX-003 - a failed Ctrl+V chord): nothing was inserted into the
        // target; PasteAndRestore's own restore already ran, the scope-exit
        // restorer stays armed and the ledger is not stamped. The
        // block selection is still live and is released ONLY when the
        // injection target is verifiably the captured window: the Input P1-4
        // gate below (release_injection_safe, session 261104_0001) suppresses
        // the VK_RIGHT when the foreground window or the focused child
        // control drifted during translation, because SendInput would then
        // deliver the keystroke to the foreign window/control (a video seek,
        // a slide advance, a caret move) and the backgrounded target would
        // receive nothing anyway. When the target is unchanged the release
        // stays mandatory: a live selection destroys the user's whole message
        // on their next keystroke (audit §2.2 / §5-3, REQ-R03). Enter remains
        // H1-gated below.
        if (pasted) {
            // F7: one shared definition (worker.hpp ClipboardRestorerStaysArmed)
            // decides the guard. Disarmed ONLY when PasteAndRestore confirmed it
            // restored the original clipboard before returning; a paste whose
            // internal restore failed (transient OpenClipboard contention even
            // after retry) keeps the scope-exit guard armed - its RestoreClipboard
            // at function end is the second attempt that guarantees the user's
            // clipboard data is never left permanently replaced by the
            // translation (the F7 reported defect).
            restorer.active = ClipboardRestorerStaysArmed(pasted, restore_ok);
            if (!restore_ok) {
                DIAG_F("WORKER/ExecuteTask/040: paste succeeded but clipboard restore not confirmed; scope-exit RAII restorer retained as fallback\n");
            }
            // REQ-034 F3-B: stamp the paste time that the empty-capture
            // paste-window gate reads at the NEXT task's EmptyCaptureNeedsHold
            // entry (see PasteWindowSuppressesNotice contract in worker.hpp).
            // Success-only: a failed paste (H1 abort) must not open a
            // suppression window.
            last_paste_ms_.store(::GetTickCount64(), std::memory_order_relaxed);
            // REQ-F2: remember this paste for the next capture comparison
            // (both sides CRLF-normalized). Failure of the next comparison
            // clears it; see the maintenance block at task end.
            // S2 (spec §2.3): the canonical twin is written ATOMICALLY with
            // the original (adjacent statements, same expression sequence);
            // the reader verdict + tail slice consume the twin, the original
            // stays for DIAG logging and the F2 original-representation
            // audit trail (spec §2.6). The original store is the
            // G6-4-pinned single ledger store and remains untouched.
            last_paste_target_ = task.target_hwnd;
            // 261209_0001 U6: record the Type target revision this paste was
            // produced under (from the I4 snapshot) so a later target change
            // invalidates the ledger before the byte comparison can route the
            // next Enter to the stale ExactMatch.
            last_paste_type_target_revision_ = snap.type_target_revision;
            last_paste_text_ = translated;
            last_paste_canonical_ = CanonicalFormForLedger(translated);
            // REQ-F5: remember the paste END offset (live caret right after
            // Ctrl+V consumed the selection) so a later EMPTY capture whose
            // live caret sits at exactly this offset proves "no edit since
            // the paste" and promotes to send-of-output instead of hold_send.
            last_paste_end_offset_ = EditCaretTracker_SampleCaret(task.target_hwnd);
            if (snap.back_translation_enabled && back_translate_cb_) {
                // 261108_0002 (WS3): this pipeline-thread callback must stay non-blocking; main.cpp marshals the job.
                //
                // v0.10.9 (U-B, report §4 defect 3-5b): original_text is the
                // FULL captured line, not engine_input. On a PrefixWithTail /
                // F3 block-slice capture engine_input is only the tail (or
                // block) slice, and the card then showed a fragment as "원문" -
                // the same-line continuation case the CEO reported as "원본
                // 문장 미표시". `line` is the CRLF-normalized capture the user
                // actually had in the input box before the paste replaced it,
                // which is exactly main.cpp's documented contract for this
                // field ("AAAAA - what the user actually typed"). forward_text
                // stays the translated SEGMENT by design (261108_0002 WS3:
                // the verbatim prefix is never re-translated), so only the
                // reference side widens here. compare_text carries
                // engine_input (the segment the forward translation actually
                // came from) so main.cpp's meaning verdict compares like with
                // like; empty would mean "the whole line" - U-B observation O1
                // (261121_0001, defect 3-5b follow-up).
                const BackTranslateRequest request{line, back_translate_forward_text,
                                                   snap.type_target_language, resolved_engine_src,
                                                   snap.type_source_language, task.target_hwnd,
                                                   engine_input};
                try {
                    back_translate_cb_(request);
                } catch (const std::exception& e) {
                    // 261108_0002 (FIX-R1, v0.10.6): SHAPE-ONLY. This is the
                    // unconditional stderr channel, and e.what() is free-form
                    // text (a std::filesystem_error prints a path, a
                    // std::length_error prints a size), so the message never
                    // belongs here. Log the failure CLASS instead - typeid-free,
                    // just dynamic_cast against the standard bases a callback
                    // can realistically throw. The try/catch boundary is
                    // unchanged; only the payload of the log is narrowed.
                    const char* failure_class = "std_exception";
                    if (dynamic_cast<const std::bad_alloc*>(&e) != nullptr) {
                        failure_class = "bad_alloc";
                    } else if (dynamic_cast<const std::length_error*>(&e) != nullptr) {
                        failure_class = "length_error";
                    } else if (dynamic_cast<const std::logic_error*>(&e) != nullptr) {
                        failure_class = "logic_error";
                    } else if (dynamic_cast<const std::runtime_error*>(&e) != nullptr) {
                        failure_class = "runtime_error";
                    }
                    DIAG_F("WORKER/ExecuteTask/055: back-translate callback threw class=%s\n",
                           failure_class);
                } catch (...) {
                    DIAG_F("WORKER/ExecuteTask/056: back-translate callback threw unknown exception\n");
                }
            }
            // BUG-004 F2 (debug analysis 020300 §7, user approval decisions.md
            // 23:05): after the rescue's whole-document paste-back the
            // editor/browser owns the landing - the user saw a lingering
            // whole-composer "Ctrl+A" selection with the viewport yanked to
            // the top. One guarded VK_RIGHT (the SAME ReleaseSelectionOnce
            // primitive every failure path runs - no new chord, no new timing
            // constant: its 10 ms settle is the field-proven cadence)
            // collapses any persisted selection toward its end; at the
            // document end it is a no-op (the caret cannot move past the
            // end). Strictly AFTER the paste success (an earlier collapse
            // would turn the replacement into an insertion - duplication);
            // AFTER the last_paste_end_offset_ sample above so the REQ-F5
            // paste-end baseline records the paste's own landing geometry,
            // not the post-collapse caret. The REQ-R03 release gate below is
            // skipped when pasted==true (SelectionReleaseRequired(true) ==
            // false, pinned above), so the collapse is the ONLY key event this
            // path injects. The H1 foreground guard was re-verified inside
            // PasteAndRestore immediately before its Ctrl+V, milliseconds ago;
            // a same-window identity collapse after that is the same benign
            // exposure class as the failure-path release (audit §5-3).
            if (PostPasteCollapseRequired(pasted, provenance.rescued)) {
                DIAG_F("WORKER/ExecuteTask/043: SelectAll-rescued paste-back landed; collapsing the whole-document selection (one VK_RIGHT, viewport re-reveals the caret)\n");
                ReleaseSelectionOnce();
            }
        }
        // REQ-027 B-6a (design 210000_architect §2.2 option (a)): the offset
        // saved here becomes the START of the NEXT Enter's EM_SETSEL range, so
        // WHEN a newline is injected (REQ-023 CategoryB / send gate below) the
        // save must happen AFTER SendEnterKey - the post-newline caret is the
        // next block's start. The old pre-newline save stored the caret at the
        // CRLF position, the next selection swallowed the preceding "\r\n"
        // (2 UTF-16 units) and the replacement deleted it: ISSUE-1 line-merge
        // ("엔터 치면 번역되고 줄바꿈이 안 됨"). Proven by the E2E harness
        // (054000_code-report: example1 newlines 1/6, consecutive merge;
        // e2e-run-consecutive-output.log L28/L38). No-op unless pasted==true
        // and the target is a tracked standard EDIT/RichEdit (design §2.6.A2
        // step 4). Branch flag below picks the call site; both sites pass
        // identical args, so exactly one call runs per task.
        pending_notify = pasted;
    } else {
        DIAG_LOG("PIPELINE", "stage=paste skipped reason=%s",
                 translated.empty() ? "translation_empty" : "translation_equals_source");
        if (identity_outcome) {
            DIAG_F("WORKER/ExecuteTask/037: identity translation (equals source); intercepted Enter will be handed to the app (no-paste send-through)\n");
        }
    }

    // Input P1-4 (session 261104_0001, input-pipeline-audit section 3.5):
    // the VK_RIGHT release is injected through SendInput, which ALWAYS lands
    // in the CURRENT foreground window. When the user switched applications
    // during the translation window (an H1 abort inside PasteAndRestore
    // proves the foreground no longer matches task.target_hwnd) or the focus
    // moved to a different child control of the same root owner, the release
    // must be SUPPRESSED: otherwise it injects VK_RIGHT into the foreign
    // window/control (a video seek, a slide advance, a caret move), while
    // the backgrounded capture window receives nothing anyway. The selection
    // staying live in the background window is the audit-accepted trade:
    // REQ-R03 is a same-window contract that cannot be honored cross-window.
    // A failed capture-time GetGUIThreadInfo degrades to the legacy behavior
    // (the foreground check alone gates the release).
    const bool release_fg_matches =
        IsSameWindowForInjection(task.target_hwnd, ::GetForegroundWindow());
    GUITHREADINFO gti_at_release{};
    gti_at_release.cbSize = sizeof(gti_at_release);
    const bool release_focus_matches =
        !focus_at_capture_ok ||
        (::GetGUIThreadInfo(/*idThread=*/0, &gti_at_release) != FALSE &&
         gti_at_release.hwndFocus == gti_at_capture.hwndFocus);
    const bool release_injection_safe = release_fg_matches && release_focus_matches;

    // REQ-R03: exactly-once selection release on every non-paste outcome. The
    // single call site below is the guarantee; the constexpr matrix above pins
    // it at compile time.
    if (SelectionReleaseRequired(pasted)) {
        if (release_injection_safe) {
            // BUG-005 4th gate (represcription 061500, Light Gate 060150 REJECT ->
            // paths A/B/C): placed INSIDE this !pasted-only block, BEFORE the
            // VK_RIGHT release. Equivalence proof (report 061500 §1-B): reaching
            // this block with pasted==false means this task injected ZERO editor
            // selection-changing actions (no Ctrl+V - H1 abort pre-emits nothing;
            // no Enter - the send gate is below), so the selection here is
            // IDENTICAL to the capture-exit state S0: a select_all_rescued capture
            // means a LIVE whole-document selection, provably, regardless of
            // whether the release below will be honored or silently dropped
            // (BUG-002 class - unobservable by design). Consuming it here makes
            // the identity paste a replacement over its own selection (byte-safe
            // no-op content edit that collapses the selection editor-owned), so
            // the release below and the send-through Enter can never replace a
            // live selected span. Scope: the predicate's identity_arm input
            // (3-arg form, 061500 §3-E) is identity_outcome, which is false on
            // path B (translated empty: L720 requires non-empty) and path C
            // (successful paste: translated != line); pasted==true cannot enter
            // this block at all (L102 static_assert) - the 1st-Enter mainline
            // rescue paste-back is untouched.
            if (RescueLiveSelectionNeedsConsume(provenance.rescued, !line.empty(), identity_outcome) &&
                ConsumeRescueSelectionIdentityPaste(line, task.target_hwnd, backup, restorer.active, nullptr)) {
                DIAG_F("WORKER/ExecuteTask/044: rescue-captured whole-document selection consumed by identity paste BEFORE the REQ-R03 release (identity arm, pre-release gate); arm=identity_pre_release\n");
            }
            // consume failure (H1 abort) falls through to the legacy contract:
            // the release below runs exactly once (REQ-R03 unchanged), and the
            // Enter below stays H1-gated. Pre-fix behavior byte-identical.
            ReleaseSelectionOnce();
        } else {
            DIAG_F("WORKER/ExecuteTask/054: REQ-R03 release suppressed (Input P1-4): foreground or focus shifted during translation; VK_RIGHT would land in a foreign window or control\n");
        }
    }

    // REQ-R02: failure is user-visible, not silent. When the engine produced no
    // translation (privacy-consent block or engine error), dispatch the low
    // failure tone via the existing sound facility before the (possibly) Enter
    // sends the untranslated original.
    // REQ-029-A (design 114800 §2.4-b): LocalModelMissing joins the audible set -
    // a missing local model must not be a silent no-response (B-7a precondition:
    // the enum value exists; the engine now returns it instead of the cloud
    // CloudConsentBlocked masquerade).
    // 261124_0001: LocalModelLoadFailed joins the audible set on the same rule
    // (a present-but-unloadable model must not be a silent no-response either).
    // 261121_0002 (T5): TranslationStatus::Canceled is deliberately NOT in this
    // set. A user cancel is not a failure - the dedicated cancelled notice
    // (the branch above) is the whole surface, and an error tone would blame
    // the engine for the user's own decision.
    if (!pasted && translated.empty() &&
        (status == TranslationStatus::EngineFailed ||
         status == TranslationStatus::CloudConsentBlocked ||
         status == TranslationStatus::LocalModelMissing ||
         status == TranslationStatus::LocalModelLoadFailed)) {
        DIAG_F("WORKER/ExecuteTask/031: translation produced no result (status=%d); audible failure feedback dispatched\n",
                static_cast<int>(status));
        // 261111_0001 U6 (v0.10.7, R1 P1-3): an OpenAI-leg failure records its
        // sanitized, key-masked cause; the opt-in DIAG line stays SHAPE-ONLY
        // (detail length only — a provider error body can echo user text, so it
        // never goes to the log). The user-visible surface is the drag failure
        // notice (main.cpp).
        // V10F (RISK-03, session 261122_0002 P2-D): the TYPING path is no
        // longer tone-only. The per-request carrier
        // (TranslationTaskContext::out_error_detail, owned by the L5-B
        // coordinator unit) is read FIRST: it belongs to THIS Translate() call,
        // so a concurrent drag / retranslate / probe request can neither clear
        // nor overwrite it - the process-global LastChatErrorDetail() slot race
        // the audit documents. The global slot stays as the FALLBACK for a
        // request that produced no carrier detail (and keeps the established
        // v0.10.7 pin on this seam): the widened value is UTF-16 and reaches
        // the registered SetOnTypingError callback, which main.cpp marshals to
        // the GUI thread (the worker never touches a window). An empty detail
        // keeps the old tone-only surface - no blank notice.
        if (status == TranslationStatus::EngineFailed &&
            engine_.GetEngineType() == EngineType::OpenAi) {
            std::wstring detail = RequestErrorDetailAsWide(ctx);
            if (detail.empty()) {
                detail = ToUtf16(OpenAiCompatibleClient::LastChatErrorDetail());
            }
            DIAG_F("WORKER/ExecuteTask/055: openai leg failed (detail_len=%zu)\n",
                   detail.size());
            if (!detail.empty() && typing_error_cb_) {
                DIAG_F("WORKER/ExecuteTask/058: typing-mode error detail dispatched to the transient notice seam (len=%zu)\n",
                       detail.size());
                typing_error_cb_(detail);
            }
        }
        PlaySoundAsync(SoundType::Disable);
    }

    // REQ-028 (decisions.md 2026-09-07 11:46, design 114800 §2.4-a): Category B
    // is now auto_send-gated too - OFF = replacement only (no newline) / ON =
    // replacement + automatic newline. The REQ-023 "CategoryB always injects a
    // newline" rule was retired with explicit user approval. Category A keeps the
    // legacy send gate (shift_enter || auto_send). Both still pass the H1
    // foreground guard.
    // (auto_send is std::atomic; implicit load is safe from this thread - I4)
    const AppCategory category = ClassifyAppWindow(task.target_hwnd);
    const bool h1_ok = IsSameWindowForInjection(task.target_hwnd, ::GetForegroundWindow());
    bool inject_enter = false;
    if (category == AppCategory::CategoryB) {
        // REQ-028 (decisions.md 2026-09-07 11:46): CategoryB도 auto_send 게이트.
        // OFF = 치환만(개행 없음) / ON = 치환 후 자동 개행. REQ-023 "항상 개행"은
        // 유저 승인으로 폐기. CategoryA 송신 게이트는 기존 유지.
        inject_enter = config_.auto_send.load(std::memory_order_relaxed);
    } else {
        inject_enter = task.is_shift_enter ||      // Category A: 기존 전송 게이트
                       config_.auto_send.load(std::memory_order_relaxed);
    }
    if (identity_outcome) {
        // REQ-039 FIX-2: nothing was pasted (translation == source), so the
        // intercepted Enter's whole purpose collapses to the user's intent -
        // a line-break/s movement the hook already swallowed. Hand it to the
        // app exactly like the established send-through paths (worker log
        // emebalachat_260907204046 L3450-3760: Enter dead, whole content
        // re-checked each retry). The H1 foreground guard below still vets
        // the target; the release above already restored the caret.
        inject_enter = true;
    }
    // 261121_0002 (T5, design-pick.md "Worker" §Enter suppression): a
    // user-initiated cancel HOLDS the intercepted Enter - the untranslated
    // original stays in the target input for edit/re-send and is never
    // submitted under auto_send (that would send text the user just aborted).
    // Applied AFTER the identity arm so it wins unconditionally; the H1 and
    // Category gates downstream are untouched. Cancel always arrives with an
    // empty translation, so identity_outcome is false here by construction.
    if (CancelOutcomeSuppressesEnter(status)) {
        inject_enter = false;
    }
    if (inject_enter && h1_ok) {
        // B-6a settle baseline: caret right BEFORE the newline injection (the
        // post-paste position). kEditCaretUnknown on any EM-gate failure - the
        // settle then degrades to its fixed 50 ms wait (design §2.2).
        const DWORD pre_newline_caret =
            pending_notify ? EditCaretTracker_SampleCaret(task.target_hwnd)
                           : kEditCaretUnknown;
        SendEnterKey(task.is_shift_enter);
        if (pending_notify) {
            // Wait (bounded: 50 ms fixed + max 4×25 ms visibility poll) until
            // the app has visibly processed the injected Enter, THEN save the
            // offset = post-newline caret = next block's start. REQ-023
            // alignment: CategoryB always injects the newline, so this is the
            // normal editor path the E2E example1/consecutive gates cover.
            EditCaretTracker_SettleNewlineVisible(task.target_hwnd, pre_newline_caret);
            EditCaretTracker_NotifyReplacement(task.target_hwnd, pasted, translated.size());
            pending_notify = false;
        }
        // Phase 5: Category B newline vs Category A send are distinguished in
        // the DIAG log (plan §2.3) - same SendEnterKey primitive, different app
        // semantics (editor Enter = "\n", chat Enter = "send").
        DIAG_LOG("PIPELINE", "stage=send_enter action=%s shift=%d auto_send=%d",
                 category == AppCategory::CategoryB ? "synthetic_newline" : "synthetic_send",
                 task.is_shift_enter ? 1 : 0,
                 config_.auto_send.load(std::memory_order_relaxed) ? 1 : 0);
    } else {
        // No newline was injected (CategoryA send gate or H1 foreground
        // mismatch): the caret is still at the replacement end, so save the
        // offset here - pre-injection position is correct for this branch
        // (design §2.5 row 2: two call sites, one per outcome).
        if (pending_notify) {
            EditCaretTracker_NotifyReplacement(task.target_hwnd, pasted, translated.size());
            pending_notify = false;
        }
        // 261121_0002 (T5): the cancel hold is logged as its own reason so a
        // diag trace never blames the send gate for a user-initiated cancel.
        const char* skip_reason = CancelOutcomeSuppressesEnter(status)
                                      ? "user_cancel"
                                      : (h1_ok ? "send_gate" : "h1_foreground_mismatch");
        DIAG_LOG("PIPELINE", "stage=send_enter action=SKIPPED reason=%s target=%p",
                 skip_reason, reinterpret_cast<const void*>(task.target_hwnd));
    }

    // REQ-F2 ledger maintenance. The ledger is the block-start memory of the
    // most recent paste into the CURRENT window context. It must never survive
    // a context where it could misfire:
    //   - successful paste: refreshed above - keep (this is the branch the
    //     next Enter's capture comparison reads).
    //   - H1-abort no-paste into the SAME window (F6, verify 164500 §5/§7):
    //     a paste WAS attempted (translation non-empty, != source) but
    //     PasteAndRestore's foreground guard aborted. Neither the paste nor
    //     the H1-gated Enter ran, so the target window's text is unchanged
    //     from the previous successful paste - the ledger entry for this same
    //     hwnd still describes live text. KEEP it; wiping it (the V5 defect)
    //     emptied the memory and the next Enter's fallback whole-input
    //     selection [0..caret) re-translated and overwrote earlier blocks
    //     (verify 164500 example-3 chain). 261231_P1 (FIX-003): the same keep
    //     covers every non-pasted paste attempt - a failed clipboard write or
    //     a failed Ctrl+V chord injected nothing either, so the log reason
    //     label keeps its legacy "h1_abort_same_hwnd" spelling.
    //   - translation empty / identity, SAME window (F3 C3 re-arm, session
    //     260908_0003, verify 220750 §2 R4): the engine produced nothing new
    //     and NOTHING was injected into the window either, so the live text
    //     still ends with exactly what the last successful paste deposited -
    //     the same self-evidence the F6 H1-abort keep uses. KEEP (re-arm the
    //     block start) when the ledger has text: clearing it armed the R4
    //     whole-document destruction chain. An empty/foreign ledger has
    //     nothing to keep and is cleared as before.
    //   - different target hwnd: the previous paste went to another window.
    //     Clear (a stale cross-window memory is worse than none).
    // The (ii) prefix path lands here with pasted==true and its ledger
    // already refreshed to the recomposed full text - the correct new
    // memory: if the user keeps the recomposed output and presses Enter,
    // the skip applies to the WHOLE recomposed text.
    if (!pasted || last_paste_target_ != task.target_hwnd) {
        // F6 + F3-C3: preserve the same-window ledger when its text still
        // describes live input - proven by the paste attempt itself (H1 abort:
        // nothing injected) or by the no-paste outcome (empty/identity: also
        // nothing injected) provided the entry actually HAS text.
        const bool ledger_same_target = (last_paste_target_ == task.target_hwnd);
        const bool ledger_has_text = !last_paste_text_.empty();
        if (LedgerSurvivesNoPaste(paste_attempted, ledger_same_target, ledger_has_text)) {
            DIAG_LOG("PIPELINE",
                     "stage=ledger_maint decision=keep reason=%s "
                     "target=%p ledger_len=%zu",
                     paste_attempted ? "h1_abort_same_hwnd" : "f3_no_paste_rearm_same_hwnd",
                     reinterpret_cast<const void*>(task.target_hwnd),
                     last_paste_text_.size());
        } else {
            // QA-visible wipe evidence (F6 verify protocol: a same-hwnd H1
            // abort must log decision=keep; cross-window must log decision=
            // clear with the exact reason below; F3 adds the no-ledger-text
            // same-hwnd clear, the only remaining same-hwnd wipe).
            const char* clear_reason = "unknown";
            if (pasted) {
                // Unreachable today: a successful paste refreshes the ledger
                // to task.target_hwnd, so this block is never entered with
                // pasted==true. Kept for defensive completeness.
                clear_reason = "pasted_but_cross_hwnd";
            } else if (last_paste_target_ == nullptr) {
                clear_reason = "no_ledger";
            } else if (!paste_attempted && !ledger_has_text) {
                // Same window but the ledger holds no text (defensive: the
                // paste branch only stores non-empty translations): nothing
                // to re-arm on - legacy clear (a no-op wipe).
                clear_reason = "no_paste_no_ledger_text";
            } else if (!paste_attempted) {
                // Unreachable when the ledger has text (F3 keeps it); kept
                // for defensive completeness.
                clear_reason = "no_paste_not_attempted";
            } else {
                // paste_attempted (H1 abort) but the ledger belongs to a
                // DIFFERENT hwnd than this task's target - cross-window
                // contamination hygiene (kept legacy behavior).
                clear_reason = "h1_abort_different_hwnd";
            }
            DIAG_LOG("PIPELINE",
                     "stage=ledger_maint decision=clear reason=%s target=%p",
                     clear_reason, reinterpret_cast<const void*>(task.target_hwnd));
            last_paste_target_ = nullptr;
            last_paste_text_.clear();
            // S2 (spec §7.1.1): the canonical twin clears ADJACENT to the
            // original - no code path may clear one without the other.
            last_paste_canonical_.clear();
            // 261209_0001 U6: the target-revision identity resets with the
            // same adjacency discipline (0 = the meaningless/no-memory value).
            last_paste_type_target_revision_ = 0;
            last_paste_end_offset_ = kEditCaretUnknown;
        }
    }

    DIAG_LOG("PIPELINE", "stage=task_end pasted=%d total_ms=%llu",
             pasted ? 1 : 0, ::GetTickCount64() - t_task_start);
}

// V10F (L4-C, session 261122_0002 P2-D): the explicit "translate my selection
// and replace it in place" task body (see the PostSelectionReplaceTask contract
// in worker.hpp). Runs on the pipeline worker thread, after ExecuteTask's
// shared prologue, so the clipboard backup / RAII restorer / busy guard are the
// Enter path's own; only the Enter-specific stages (K, ledger comparison,
// REQ-041/042 clamps, F3 slice, smart bypass, send gate, and - V10F-R1 F-03 -
// the FlushIme prologue, whose synthetic VK_RIGHT would collapse the live
// selection this flow exists to capture) are absent - they describe an
// intercepted Enter, and this flow never injects one.
void PipelineWorker::ExecuteSelectionReplaceTask(const PipelineTask& task,
                                                 const ClipboardBackup& backup,
                                                 bool& restorer_active) {
    const ULONGLONG t_task_start = ::GetTickCount64();
    const AppConfig::Snapshot snap = config_.GetSnapshot();
    DIAG_LOG("PIPELINE", "stage=selection_replace begin target_hwnd=%p tgt=\"%s\"",
             reinterpret_cast<const void*>(task.target_hwnd),
             snap.type_target_language.c_str());

    // Copying while a composition is open can duplicate the composing text
    // ("마지막 글자 중복 복사" - the REQ-R17 corruption class). The Enter path's
    // IME backstop remedy is a send-through, which this flow must never do, so
    // it refuses instead: no chord, no clipboard touch, the selection and the
    // composition stay exactly as the user left them.
    if (ForegroundImeComposing()) {
        DIAG_F("WORKER/ExecuteTask/060: selection-translate request dropped - an IME composition is open (copying would duplicate the composing text); no capture, no paste\n");
        DIAG_LOG("PIPELINE", "stage=selection_replace end reason=ime_composing duration_ms=%llu",
                 ::GetTickCount64() - t_task_start);
        return;
    }

    EnterCaptureResult capture_result = EnterCaptureResult::Ok;
    const std::wstring selection_raw = CopyUserSelectionText(task.target_hwnd, &capture_result);
    DIAG_LOG("PIPELINE", "stage=selection_replace capture len=%zu result=%s",
             selection_raw.size(), EnterCaptureResultName(capture_result));
    const SelectionCaptureVerdict capture_verdict = PlanSelectionCapture(capture_result);
    if (!capture_verdict.translate) {
        // The user's own selection is left LIVE and untouched: this app did not
        // create it, so a refused translate returns the exact state the user
        // had (no VK_RIGHT, no consume paste - unlike the Enter path, whose
        // synthetic selection must never survive a task).
        if (capture_verdict.notify_copy_failed && copy_chord_failed_cb_) {
            copy_chord_failed_cb_();
        } else if (capture_verdict.notify_no_selection && empty_capture_cb_) {
            empty_capture_cb_();
        }
        DIAG_F("WORKER/ExecuteTask/061: selection capture unusable (result=%s); no translation, selection untouched\n",
               EnterCaptureResultName(capture_result));
        DIAG_LOG("PIPELINE", "stage=selection_replace end reason=capture_unusable result=%s duration_ms=%llu",
                 EnterCaptureResultName(capture_result),
                 ::GetTickCount64() - t_task_start);
        return;
    }

    emebalachat::FloatingBadge::BadgeTranslatingScope badge_translating(badge_);
    // Per-task cancel token + context: the same lifecycle as the Enter path
    // (published under cancel_mutex_ for RequestCancelTranslation, cleared right
    // after the engine leg, and defensively at every exit by the guard), so a
    // badge click during a long selection translation cancels it and the
    // "Cancelling..." feedback behaves identically.
    std::shared_ptr<std::atomic_bool> cancel_token =
        std::make_shared<std::atomic_bool>(false);
    {
        std::lock_guard<std::mutex> lock(cancel_mutex_);
        cancel_token_ = cancel_token;
    }
    CancelTokenGuard cancel_guard{cancel_mutex_, cancel_token_};
    TranslationTaskContext ctx;
    ctx.cancel = cancel_token.get();
    // 261123_0001 ctx-pilot: the selection-replace flow deliberately does NOT
    // join the context pilot. Its history entries are pushed with no target
    // window (main.cpp records this path with target_hwnd = nullptr), so it
    // neither contributes pairs to the ring nor consumes a window's Enter-path
    // pairs for a deliberate selection replacement. ctx.target_hwnd and
    // ctx.local_context_enabled stay at their defaults: no fragment is built
    // and the local frame keeps the pre-pilot shape.
    ctx.on_chunk = [this](std::size_t index, std::size_t total) {
        badge_.SetProgress(index, total);
        OnFirstMultiChunkTick(total);
    };
    // Same PIPE-1 / U6 source-label ladder as the Enter path: detect on the
    // text the engine actually receives, then resolve through the shared source
    // rule (a pinned type_source_language still wins; the gated accessor keeps
    // Unknown -> AUTO).
    const std::string detected_engine_src = DetectLanguageForPrompt(selection_raw);
    const std::string resolved_engine_src = ResolveEffectiveSource(
        snap.type_source_language, detected_engine_src);
    DIAG_LOG("PIPELINE", "stage=selection_replace translate begin engine=%s src_len=%zu src=%s",
             engine_.GetActiveEngineName().c_str(), selection_raw.size(),
             resolved_engine_src.c_str());
    const ULONGLONG t_translate_start = ::GetTickCount64();
    TranslationStatus status = TranslationStatus::Ok;
    std::wstring translated = NormalizeNewlinesToCRLF(
        engine_.Translate(selection_raw, resolved_engine_src, snap.type_target_language,
                          &status, ctx));
    cancel_guard.Clear();
    DIAG_LOG("PIPELINE", "stage=selection_replace translate end status=%d engine=%s duration_ms=%llu out_len=%zu",
             static_cast<int>(status), engine_.GetActiveEngineName().c_str(),
             ::GetTickCount64() - t_translate_start, translated.size());
    badge_.SetProgress(0, 0);
    badge_.SetCancellingThreadSafe(false);

    if (status == TranslationStatus::Canceled) {
        // A user cancel is not a failure: the dedicated notice is the whole
        // surface, no tone, and the selection stays as the user left it.
        DIAG_F("WORKER/ExecuteTask/062: selection translation cancelled by the user; no paste, no failure tone, selection untouched\n");
        if (translation_cancelled_cb_) {
            translation_cancelled_cb_();
        }
        DIAG_LOG("PIPELINE", "stage=selection_replace end reason=user_cancel duration_ms=%llu",
                 ::GetTickCount64() - t_task_start);
        return;
    }
    // Canonical-space identity test (S2 doctrine: strict byte equality after the
    // documented normalization, never fuzzy). Comparing the CRLF-normalized
    // translation against the raw capture directly would report "different" for
    // a pure newline-representation shift and paste a no-op replacement over the
    // user's selection (extra undo entry / caret move); the canonical twin is
    // the representation this pipeline already uses for its ledger decisions.
    const SelectionReplaceOutcome outcome = PlanSelectionReplaceOutcome(
        /*canceled=*/false, translated.empty(),
        /*translated_equals_source=*/
        !translated.empty() &&
            CanonicalFormForLedger(translated) == CanonicalFormForLedger(selection_raw));
    if (outcome.play_error_tone) {
        DIAG_F("WORKER/ExecuteTask/063: selection translation produced no result (status=%d); audible failure feedback dispatched\n",
               static_cast<int>(status));
        PlaySoundAsync(SoundType::Disable);
    }
    if (!outcome.paste) {
        DIAG_LOG("PIPELINE", "stage=selection_replace end pasted=0 reason=%s duration_ms=%llu",
                 translated.empty() ? "translation_empty" : "translation_equals_source",
                 ::GetTickCount64() - t_task_start);
        return; // the selection is left live: nothing replaced it
    }

    // PasteAndRestore's Ctrl+V consumes the still-live user selection (the
    // capture chord does not disturb it), and the Input P1-4 focus gate + the
    // H1 foreground gate of that seam protect a multi-second translation window
    // exactly as they do for the Enter paste.
    bool restore_ok = false;
    const ULONGLONG t_paste_start = ::GetTickCount64();
    const bool replaced = PasteAndRestore(translated, backup, task.target_hwnd, &restore_ok);
    DIAG_LOG("PIPELINE", "stage=selection_replace paste result=%d target_hwnd=%p duration_ms=%llu clipboard_restored=%d",
             replaced ? 1 : 0, reinterpret_cast<const void*>(task.target_hwnd),
             ::GetTickCount64() - t_paste_start, restore_ok ? 1 : 0);
    if (!replaced) {
        // H1 abort (foreground/focus drifted) or a failed clipboard write:
        // nothing was injected, so the selection is still the user's and stays
        // live. The scope-exit RAII restorer puts the pre-capture clipboard
        // back (arm unchanged).
        DIAG_F("WORKER/ExecuteTask/064: selection paste suppressed (H1/focus guard or clipboard write failure); selection untouched, clipboard restored at scope exit\n");
        DIAG_LOG("PIPELINE", "stage=selection_replace end pasted=0 reason=paste_suppressed duration_ms=%llu",
                 ::GetTickCount64() - t_task_start);
        return;
    }
    restorer_active = ClipboardRestorerStaysArmed(replaced, restore_ok);
    if (!restore_ok) {
        DIAG_F("WORKER/ExecuteTask/065: selection paste succeeded but clipboard restore not confirmed; scope-exit RAII restorer retained as fallback\n");
    }
    // Same ledger refresh as the Enter paste-success block: the next Enter in
    // this window compares its capture against what is now LIVE text. The pair
    // (text, canonical twin) is written adjacently - the S2 §7.1.1 lifecycle
    // rule - and the paste-end offset plus the paste-time stamp feed the
    // REQ-034 / REQ-F5 gates on that next Enter. 261209_0001 U6: the Type
    // target revision is recorded with the same adjacency so a later target
    // change invalidates this ledger for the Enter path's presence gate.
    last_paste_ms_.store(::GetTickCount64(), std::memory_order_relaxed);
    last_paste_target_ = task.target_hwnd;
    last_paste_type_target_revision_ = snap.type_target_revision;
    last_paste_text_ = translated;
    last_paste_canonical_ = CanonicalFormForLedger(translated);
    last_paste_end_offset_ = EditCaretTracker_SampleCaret(task.target_hwnd);
    if (snap.back_translation_enabled && back_translate_cb_) {
        // Same request shape as the Enter paste branch (original = the captured
        // text the forward translation came from; compare_text = the same
        // segment). The callback must stay non-blocking - main.cpp marshals.
        const BackTranslateRequest request{selection_raw, translated,
                                           snap.type_target_language, resolved_engine_src,
                                           snap.type_source_language, task.target_hwnd,
                                           selection_raw};
        try {
            back_translate_cb_(request);
        } catch (...) {
            // Shape-only, class-free: the Enter path's classification lives in
            // its own arm (worker.cpp /055-/056) and is not duplicated here.
            DIAG_F("WORKER/ExecuteTask/066: selection back-translate callback threw; ignored\n");
        }
    }
    DIAG_LOG("PIPELINE", "stage=selection_replace end pasted=1 duration_ms=%llu",
             ::GetTickCount64() - t_task_start);
}

bool PipelineWorker::PostSelectionReplaceTask(HWND target_hwnd) {
    // Same single-slot acceptance + publication discipline as PostTask (see its
    // R1-17 comments): acq_rel exchange so the hook thread's acquire load of
    // is_busy_ sees the task, a release store of the target before the queue
    // push, and the task kind carried IN the task (no second queue).
    if (is_busy_.exchange(true, std::memory_order_acq_rel)) {
        return false; // Busy with an existing task (Enter or selection)
    }
    busy_target_hwnd_.store(target_hwnd, std::memory_order_release);
    {
        std::lock_guard<std::mutex> lock(queue_mutex_);
        PipelineTask selection_task;
        selection_task.target_hwnd = target_hwnd;
        selection_task.selection_replace = true;
        queue_.push(std::move(selection_task));
    }
    cv_.notify_one();
    return true;
}

} // namespace emebalachat
