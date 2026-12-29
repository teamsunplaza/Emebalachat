#pragma once

#include "config.hpp"
#include "ui/badge.hpp"
#include "ui/tray.hpp"
#include "worker.hpp"

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <functional>
#include <mutex>
#include <stop_token>
#include <string>
#include <string_view>
#include <thread>
#include <windows.h>
#include <wtsapi32.h> // WM_WTSSESSION_CHANGE / WTS_SESSION_* / registration APIs

namespace emebalachat {

// ---- REQ-R17 (audit §5 latent item 5): IME composition gating ----
//
// The cross-thread IMM probe ForegroundImeComposing() lives in win32_input.hpp
// (worker-thread-only: ImmGetContext SendMessage's the target thread and must
// NEVER run inside the LL hook - that is the REQ-R06 LowLevelHooksTimeout
// hazard class). Inside the hook, composition is tracked by the pure
// ImeMirrorNext state machine below.

// Pure gate for the Enter interception: a keydown reaching the hook's Enter
// branch must be VK_RETURN (IME-processing keys already arrive as
// VK_PROCESSKEY 0xE5 and never reach the branch), the hook active, the
// pipeline worker idle, and NO composition in progress per the hook-local
// VK_PROCESSKEY mirror. Shared by LowLevelKeyboardProc and the unit tests -
// one definition.
constexpr bool EnterTranslationAllowed(bool vk_is_return, bool active, bool worker_busy,
                                       bool ime_composing) {
    return vk_is_return && active && !worker_busy && !ime_composing;
}

// ---- S2 (Shift+Enter newline) gate: bare Enter vs Shift+Enter ----
//
// Product semantics (VP directive, R4): a BARE Enter triggers send-and-replace,
// while Shift+Enter must pass through UNTOUCHED so the target app inserts a
// newline (chat-app convention). The R3-era code never checked the Shift
// modifier in the VK_RETURN branch: with the hook active, ANY Enter (bare or
// Shift-held) was swallowed into the pipeline, so Shift+Enter could never
// produce a newline. This pure predicate is the single source of truth for the
// modifier discrimination, shared by LowLevelKeyboardProc and the unit tests.
//
// Returns true only when the Enter may be intercepted for send-and-replace:
// the base EnterTranslationAllowed conditions hold AND Shift is NOT held.
// Ctrl and Alt/Win are already handled upstream in the hook (Ctrl+Shift+Enter
// toggles auto-send, Ctrl+Enter passes through, Alt/Win combos pass through),
// so this seam only needs to discriminate the Shift case on top of the base
// gate. Keeping it pure lets the full modifier matrix be pinned headlessly.
constexpr bool EnterSendReplaceAllowed(bool vk_is_return, bool active, bool worker_busy,
                                       bool ime_composing, bool shift) {
    return EnterTranslationAllowed(vk_is_return, active, worker_busy, ime_composing) && !shift;
}

// ---- REQ-003 (Issue C, session 260910_0003): busy-window bare-Enter guard ----
//
// While the pipeline worker is mid-task (capture + cloud translation, up to
// ~1.6 s), a BARE Enter passed through to the SAME window the in-flight task
// owns corrupts the pending paste-back: the capture-time selection geometry
// (SelectAll / SelectMessageBlock / EM_SETSEL range) is replaced or shifted
// by the app's own newline/send before PasteSelection's Ctrl+V can consume
// it, or the caret moves off the offset the F5/REQ-027 ledger assumes - the
// translated replacement then lands on the wrong range / the half-state
// message is sent raw. This guard DROPS (suppresses; hook returns 1 without
// calling CallNextHookEx) that keystroke instead of passing it through.
// Scoping axes, pinned here as ONE definition shared by
// LowLevelKeyboardProc and the unit tests:
//   - worker_busy: only while a task is in flight (the idle bare-Enter
//     contract is byte-identical - untouched by this guard).
//   - same_window: the foreground window IS the in-flight task's target
//     (PipelineWorker::BusyTargetHwnd). A DIFFERENT window's Enter passes
//     through untouched: the in-flight task neither owns nor pastes into it,
//     and swallowing cross-window keys would break unrelated input.
// A suppressed Enter's intent is already being served: the in-flight
// pipeline hands Enter to the app at its own send gate after the paste-back
// (worker.cpp send gate / smart-bypass send-through), so DEFER-replay is
// unnecessary state machinery that would re-open the REQ-001 duplicate-Enter
// class - the reported request explicitly allows either ("드롭하거나 보류")
// and DROP is the minimal fix. Every suppression is ENTER_GATE-logged so
// field logs can attribute swallowed keys.
constexpr bool BusyEnterSameWindowSuppressed(bool worker_busy, bool same_window) {
    return worker_busy && same_window;
}

// ---- F2 (REQ-F2, session 260908_0002, V2 verify §3d): composing-Enter
// commit-then-translate promotion ----
//
// Pre-F2, a VK_RETURN arriving while the hook-local mirror reported a live
// composition was passed through untouched ([hook.cpp] composing branch). On
// IMM32-class IMEs (Korean jamo delivered as VK_PROCESSKEY - the mirror's
// documented opening case) that Enter IS the IME's commit keystroke: in a chat
// app the app commits AND SENDS the untranslated text (KakaoTalk/Discord/
// Slack), in an editor it only line-breaks - translation never runs, breaking
// the product rule "유저가 작성한 문장 1회 Enter로 번역". F2 promotes that
// composing Enter into the SAME pipeline the bare-Enter path uses
// (commit-then-translate), but ONLY when the pipeline can actually serve it:
// hook active and worker idle. When inactive or busy the Enter passes through
// unchanged and the app's IME commits+sends exactly as it would have without
// us (byte-identical to pre-F2).
//
// The predicate intentionally carries NO composing/modifier inputs: it is only
// evaluated from the hook's composing branch, where composing==true by
// construction and Shift/Ctrl have already returned upstream (Shift+Enter
// newline, Ctrl+Enter pass-through), so the candidate is always a bare Enter.
// The SAFE commit half is performed by the worker, never by the hook:
// ExecuteTask starts with FlushIme() + a ForegroundImeComposing() re-probe
// (worker.cpp) that finalises the still-open composition BEFORE any
// clipboard/capture work - the exact mechanism the TSF path (mirror false
// negative) already relies on and the reason no capture can ever run against a
// live GCS_COMPSTR (the "마지막 글자 중복 복사" corruption). If the flush
// cannot commit, the worker backstop hands a synthetic Enter to the app
// (graceful degradation to the pre-F2 send).
//
// Single-promotion guarantee (the "연속 두 번째 Enter" gate): promotion
// retires the mirror, so the NEXT Enter is never composing and flows through
// the ordinary gates (busy -> pass-through; last-paste ledger ExactMatch ->
// send-of-output). Only the ONE Enter that finalises a composition can be
// promoted; a consecutive second composing Enter requires a fresh
// VK_PROCESSKEY (a new sentence), which SHOULD translate. EnterTranslationAllowed
// itself is intentionally UNCHANGED (composing -> never fire through the bare
// gate) - promotion is a separate decision evaluated only from the composing
// branch, so the existing predicate contracts stay intact.
constexpr bool ImeCommitEnterPromoted(bool active, bool worker_busy) {
    return active && !worker_busy;
}

// ---- F3 (session 260908_0003, verify 220750 §6 adopted design): K tracking
// for the block-slice-from-whole-capture engine ----
//
// The non-EM CategoryB fallback selection is the WHOLE [0..caret)
// accumulation. The worker slices the CURRENT block (the last K+1 logical
// lines) out of it (worker.hpp FindCurrentBlockStart). K = the number of
// Shift+Enter passthroughs observed for the current composition block, i.e.
// since the last bare-Enter capture in the same foreground window. Shift+
// Enter is a hard pass-through upstream (the app inserts the newline
// itself), so the hook never otherwise sees it - this O(1) mirror is the
// ONLY consumer, and it must stay IME-safe and ledger-coherent:
//   - v0.10.7 E1 (session 261111_0001): K advances ALWAYS, including while
//     ime_composing is true. The old freeze (verify 220750 §6-(iii) "K must
//     never fire during composition") starved Korean users: the Korean IME
//     keeps the hook-local VK_PROCESSKEY mirror true across spaces and
//     periods (each arrives as VK_PROCESSKEY), so a whole sentence's
//     Shift+Enter never incremented K, and with K=0 the F3 block slice
//     treated only the LAST logical line as new - the earlier lines were
//     assumed already-translated and the message went out half-translated.
//     A Shift+Enter pass-through delivers a REAL newline to the target app
//     whatever the IME is doing, so the separator count must advance.
//   - clamped at kMaxEnterTranslateNewlines: the capture guard would abort
//     a capture with more separators than that anyway, and the clamp keeps
//     an over-count (stale K from an un-captured region) from ever slicing
//     more than the guard allows through. One shared definition with the
//     win32_input.hpp guard constant - the slice can never ask for more
//     lines than the guard admits.
// Reset points (aligned with the last-paste ledger's): (a) a bare-Enter
// capture consumes K (posted to the worker, then zeroed), (b) a foreground
// window change re-anchors the counter to the new block context - the same
// "one window, one accumulation" world view the ledger enforces via
// last_paste_target_ (worker.cpp C3) and V5/F6 via hwnd identity.

// The ONE K advance: +1 saturated at the guard's newline ceiling (shared
// with kMaxEnterTranslateNewlines so the block slice can never ask for more
// lines than the capture guard admits).
constexpr int ShiftEnterKAdvance(int k) {
    constexpr int kCap = static_cast<int>(kMaxEnterTranslateNewlines);
    return k < kCap ? k + 1 : k;
}

// The historical entry point, signature RETAINED so every existing caller
// and the pinned contract keep compiling unchanged. v0.10.7 E1 removed the
// ime_composing freeze (see the F3 block above): the parameter is now
// ignored and marked maybe_unused, and the body is the shared
// ShiftEnterKAdvance so the two definitions can never drift. Production
// wiring goes through LineBreakTracker::OnShiftEnter below.
constexpr int ShiftEnterKNext(int k, [[maybe_unused]] bool ime_composing) {
    return ShiftEnterKAdvance(k);
}

// ---- v0.10.7 E1/E2 (session 261111_0001): the line-break accounting ------
//
// WHY: two audit defects broke multi-line translation for Korean/IME users.
//   E1 - ShiftEnterKNext froze K while ime_composing was true. The Korean
//     IME keeps the VK_PROCESSKEY mirror true across spaces and periods, so
//     a sentence's Shift+Enter never incremented K; with K=0 the F3 block
//     slice (FindCurrentBlockStart) treated only the last logical line as
//     new and the earlier lines were assumed already-translated
//     (half-translated messages).
//   E2 - the hook decremented K on EVERY Backspace. Fixing a typo on line
//     3 of a 3-line message erased a line-breaker count, so the earlier
//     lines dropped out of the translation.
//
// WHAT: this pure tracker owns the per-current-line input counter and the
// block's separator count K as plain ints - NO thread state, NO atomics, NO
// allocation, O(1) per keystroke (the LowLevelHooksTimeout budget), fully
// unit-testable headlessly. The hook mirrors its k into the shared
// shift_enter_k_ atomic (the Ctrl+V fx worker's paste-newline channel) at
// every mutation and re-syncs from that atomic at the top of every keydown,
// so the tracker and the cross-thread paste path can never drift apart.
//
// Semantics:
//   - Shift+Enter: K advances ALWAYS (a real newline is delivered to the
//     target app by the pass-through regardless of IME state); the line
//     counter resets to 0.
//   - any text-producing key (printable virtual keys, VK_PROCESSKEY IME
//     composition keys, a Ctrl+V paste - see IsTextProducingKey): the line
//     counter increments, saturating at kLineInputCap (only zero vs
//     non-zero plus a rough magnitude ever matter).
//   - Backspace/Delete: line counter > 0 -> decrement it and DO NOT touch K
//     (a typo fix inside a line must not erase a separator). Line counter
//     == 0 && K > 0 -> the user is merging the current EMPTY line with the
//     previous one, so K decrements.
//
// LIMITATION (R1-F, v0.10.7 261111_0001 fix-list round 1 - DOCUMENTED, NOT
// fixed): line_input is a KEYSTROKE proxy, not a character count.
//   - Composing ONE Korean syllable takes 2-3 jamo KEYSTROKES, but the line
//     then holds ONE syllable character and ONE Backspace deletes it: the
//     proxy counted 2-3 text-producing keys for that single character while
//     the Backspace decrements once, so line_input drifts HIGH after
//     composition (by keys minus committed syllables).
//   - A Ctrl+V paste is ONE key that can insert many characters, so
//     line_input increments by 1 for a whole pasted block (drifts low).
// The drift is harmless BY DESIGN: only zero vs non-zero (plus a rough
// magnitude) ever matters, and it is bounded by kLineInputCap below and by
// REQ-041's dead-ledger K-cap on the separator count. Making line_input
// character-accurate would require reading typed/pasted CONTENT, which this
// hook never does (privacy design - the hook is content-blind). Accepted as-is;
// the caret-tracking redesign is separate architecture work.
struct LineBreakTracker {
    // Saturating cap for the per-line counter. 255 is far above any real
    // line length and keeps every field comfortably inside an int.
    static constexpr int kLineInputCap = 255;

    int k = 0;          // Shift+Enter separators since the last bare-Enter capture (the F3 block depth)
    int line_input = 0; // saturating count of text-producing keys on the CURRENT line

    void Reset() {
        k = 0;
        line_input = 0;
    }

    void OnShiftEnter() {
        k = ShiftEnterKAdvance(k);
        line_input = 0;
    }

    void OnTextInput() {
        if (line_input < kLineInputCap) {
            ++line_input;
        }
    }

    void OnBackspace() {
        if (line_input > 0) {
            --line_input; // E2: a typo fix inside a non-empty line never touches K
        } else if (k > 0) {
            --k; // empty line: the user merges it with the previous one
        }
    }
};

// ---- FUP-07 (V10F, v0.10.10): epoch-guarded K apply -----------------------
//
// WHY: the Ctrl+V arm of LowLevelKeyboardProc hands the pasted block's
// newline count to the hotkey-fx worker (DispatchHotkeyFx), which applied it
// with a NON-ATOMIC load+add+store on shift_enter_k_ while the hook thread
// concurrently zeroes the counter on every Enter-family reset. Two defects:
//   (1) the Ctrl+V branch re-anchored k_anchor_hwnd_ WITHOUT resetting the
//       counter, so K accumulated in window A leaked into window B and the
//       block slice reached back across the window boundary.
//   (2) the load+add+store could interleave with an Enter-path reset: the
//       Enter zeroed K, then the stale worker store re-added the paste count
//       -> K resurrected after the reset, and the NEXT bare Enter over-sliced
//       the block (translating already-translated lines).
// WHAT: k_epoch_ is a monotonic generation counter bumped (before the K
// store, never after) on EVERY K reset / re-anchor: the whole Enter family
// (Ctrl+Enter, Shift+Enter window re-anchor, composing-Enter promoted and
// pass-through, bare-Enter gate), Ctrl+A/X/Z, Alt/Win+Enter, any foreground
// window switch, and the Ctrl+V cross-window reset. The fx worker captures
// the epoch AT DISPATCH TIME and applies +add via compare_exchange_weak with
// a PER-ITERATION epoch check; a stale epoch aborts the apply.
// Reset/apply interleavings (V10F-R1 F-14 corrects the original analysis):
//   * K > 0 pre-reset: the reset's zero-store lands before the worker's CAS
//     can publish a value computed from the old K, so the CAS FAILS ON THE
//     VALUE (expected=N, actual=0), the loop re-validates the epoch, sees it
//     stale and aborts - the stale add is always dropped.
//   * K == 0 pre-reset, the REAL residual race: the zero-store changes
//     nothing (0 -> 0), so the worker's CAS(expected=0, desired=0+add)
//     SUCCEEDS even when it publishes after the zero-store. The epoch check
//     and the CAS are two separate atomic steps, so the reset's epoch bump
//     landing between them cannot retract the already-validated apply. One
//     stale paste count then sits in K right after the reset and the NEXT
//     bare Enter over-slices by exactly that one paste count - bounded, never
//     a crash, and the following reset re-zeroes. (The old comment claimed
//     the K==0 CAS fails on the value; it does not.)
// Both helpers are header-inline and take real atomics (no HWNDs) so the
// full matrix is pinned headlessly.

// The matching reset: bump the epoch BEFORE zeroing K so a concurrent
// fx-worker CAS apply can never publish a stale adjustment after the reset
// (the zero-store lands last in every interleave).
inline void ResetShiftEnterKEpoched(std::atomic<int>& k, std::atomic<uint64_t>& epoch,
                                    LineBreakTracker& tracker) {
    epoch.fetch_add(1, std::memory_order_acq_rel);
    k.store(0, std::memory_order_relaxed);
    tracker.Reset();
}

// Applies +add to k (clamped at cap) via a compare_exchange_weak loop that
// re-validates the epoch on EVERY iteration. Returns the post-apply K, or -1
// when the captured epoch went stale (a reset / window-switch won the race:
// the adjustment is dropped, the under-slice direction). Resurrect direction:
// see the FUP-07 WHY block - the documented K==0 residual race (CAS 0->add
// succeeding across a reset) is NOT detectable here, by construction: the
// epoch validated and the CAS both saw the coherent 0-value state.
inline int ApplyPasteNewlineCount(std::atomic<int>& k, const std::atomic<uint64_t>& epoch,
                                  uint64_t captured_epoch, int add, int cap) {
    int current = k.load(std::memory_order_relaxed);
    for (;;) {
        if (epoch.load(std::memory_order_acquire) != captured_epoch) {
            return -1;
        }
        int desired = current + add;
        if (desired > cap) {
            desired = cap; // the capture guard admits at most this many anyway
        }
        if (k.compare_exchange_weak(current, desired,
                                    std::memory_order_relaxed,
                                    std::memory_order_relaxed)) {
            return desired;
        }
        // CAS failure: `current` now holds the live value; fall through and
        // re-validate the epoch before retrying.
    }
}

// v0.10.7 E1/E2: the text-producing-key classifier behind
// LineBreakTracker::OnTextInput. Pure (no Win32 calls) so the full key
// matrix is pinned headlessly. Modifier chords are COMMANDS, not text
// (Ctrl+A/X/Z restructure the block, Ctrl+V is counted at its own hook
// site), so Ctrl/Alt/Win disqualify; Shift does NOT (Shift+a emits 'A').
// VK_PROCESSKEY is the IME composition signal (Korean jamo, and the
// spaces/periods the IME keeps composing) and IS text. Over-counting is
// harmless - the counter only needs zero vs non-zero - and the classes
// below cover every virtual key that can deposit a character into the
// target app's edit control.
constexpr bool IsTextProducingKey(UINT vk, bool ctrl, bool alt, bool win) {
    if (ctrl || alt || win) {
        return false;
    }
    switch (vk) {
        case VK_PROCESSKEY: // IME-intercepted key (composition in progress)
        case VK_SPACE:
            return true;
        default:
            break;
    }
    if (vk >= 0x30 && vk <= 0x5A) {
        return true; // 0-9, :;<=>?@, A-Z
    }
    if (vk >= VK_NUMPAD0 && vk <= VK_DIVIDE) {
        return true; // numpad digits plus * + , - . /
    }
    if (vk >= VK_OEM_1 && vk <= VK_OEM_102) {
        return true; // OEM punctuation cluster (reserved gaps inside the range never arrive as keydowns)
    }
    return false;
}

// Hook-local IME composition mirror, updated on every REAL (non-synthetic)
// keydown with O(1) relaxed-atomic traffic and ZERO cross-thread messaging.
//
// CONTRACT (Phase 7, REQ-013/014 report §2.2/§3.4): this mirror is the
// LANGUAGE-AGNOSTIC VK_PROCESSKEY signal, not a Korean-only heuristic.
// Ground truth (documented LL-hook behavior): any key the active IME
// intercepts is delivered to LowLevelKeyboardProc with vkCode VK_PROCESSKEY
// (0xE5) - the single composition signal that crosses IME kinds (Korean
// IMM32, Japanese/Chinese TSF, legacy IMEs) because it is raised at kernel
// level BEFORE the IME's process-local TSF/IMM32 state, which this process
// can never query cross-process (ITfThreadMgr is process-local COM).
// Canonical case (Korean IME): jamo are assembled through intercepted
// VK_PROCESSKEY keys, but the IME LETS ENTER THROUGH as VK_RETURN even
// mid-composition (chat apps rely on it to "commit + send") - which is
// exactly the key our Enter branch hijacks, so the vkCode alone cannot
// detect that case. The mirror does:
//   intercepted key (VK_PROCESSKEY)      -> composition active
//   plain editing key reaching us        -> the IME is NOT intercepting it, so
//     (Esc/Tab/Back/Delete/arrows/Home/End) no composition can be alive against
//                                          it; clear the flag
//   anything else (incl. VK_RETURN)      -> keep state: the Enter branch reads
//                                          the mirror BEFORE deciding and owns
//                                          clearing it afterwards, so an
//                                          Enter that finalises a composition
//                                          is still gated on THIS press.
// KNOWN LIMIT (Phase 7 report §2.2, Microsoft-undocumented): TSF-based IMEs
// (modern Japanese/Chinese Microsoft IMEs) MAY pass SOME keys through to the
// LL hook as their real vk WITHOUT routing them via VK_PROCESSKEY - the TSF
// key path (ITfKeyEventSink) differs from IMM32 and its exact conditions are
// not documented. On such a path the mirror cannot see the composition and
// stays false (false negative). Consequence: the mirror is a frequency
// reducer, not a complete guard, for TSF IMEs; residual risk is handled
// upstream by the fail-open bias below and the worker-side GATE 2 backstop
// (ForegroundImeComposing, which is itself IMM32-only - see win32_input.cpp).
//
// Fail-open bias: a stale true costs ONE missed translation (Enter passes
// through and the app commits+sends normally); a false negative degrades to
// the audited pre-R17 behavior.
constexpr bool ImeMirrorNext(bool composing, UINT vk_code) {
    if (vk_code == VK_PROCESSKEY) {
        return true;
    }
    switch (vk_code) {
        // Composition-finalising editing keys: when one of these reaches the
        // hook as a REAL vk (not VK_PROCESSKEY), the IME demonstrably did NOT
        // consume it, so no composition can be alive against it. Clear.
        case VK_ESCAPE:
        case VK_TAB:
        case VK_BACK:
        case VK_DELETE:
        case VK_LEFT:
        case VK_RIGHT:
        case VK_HOME:
        case VK_END:
        // S2/R5 hardening: the vertical / page navigation keys. A composition
        // cannot survive these either (the IME would have intercepted them as
        // VK_PROCESSKEY if it were live). The previous "keep state" default
        // for these meant a composition that ended without a tracked clear key
        // (e.g. the user clicked away, or the app/Electron swallowed the
        // commit) could leave the mirror stuck true and silently gate out the
        // NEXT bare Enter - the exact "typed text never translates" failure.
        // Input P1-6 (v0.10.5) closes the click and focus-switch half of that
        // residual: MouseHook resets the mirror on every real click and
        // LowLevelKeyboardProc resets it on every foreground HWND change (see
        // ResetImeCompositionMirror).
        case VK_UP:
        case VK_DOWN:
        case VK_PRIOR: // Page Up
        case VK_NEXT:  // Page Down
            return false;
        default:
            return composing;
    }
}

// ---- REQ-R14 (audit §5 latent item 2): hook lifecycle events policy ----
//
// Pure classifier for the controller-window messages that mark a desktop
// lifecycle transition after which the low-level hooks must be verified and
// (cheaply, deterministically) re-registered:
//   - WM_POWERBROADCAST + PBT_APMRESUMEAUTOMATIC / PBT_APMRESUMESUSPEND:
//     system came back from Sleep/Standby.
//   - WM_WTSSESSION_CHANGE + WTS_SESSION_UNLOCK: session unlocked (Win+L,
//     Ctrl+Alt+Del). The secure-desktop (UAC consent) trip itself has no
//     message; the periodic health-check watchdog timer covers its edge cases.
// Everything else (including PBT_APMSUSPEND, SESSION_LOCK - reinstalling INTO
// a locked desktop buys nothing and the unlock event follows anyway) returns
// false and must not touch the hooks.
constexpr bool ShouldReinstallHooksOnEvent(UINT msg, WPARAM wparam) {
    if (msg == WM_POWERBROADCAST) {
        return wparam == PBT_APMRESUMEAUTOMATIC || wparam == PBT_APMRESUMESUSPEND;
    }
    if (msg == WM_WTSSESSION_CHANGE) {
        return wparam == WTS_SESSION_UNLOCK;
    }
    return false;
}

// Coalescing window for the re-registration: resume/unlock fires several
// related messages in quick succession (e.g. RESUMEAUTOMATIC then
// RESUMESUSPEND, or a power event plus a manual unlock). One pending timer
// refreshed by each trigger keeps the reinstall to ONE Stop()+Start() pair.
inline constexpr UINT kHookReinstallDebounceMs = 1200;
// Watchdog cadence: the handle-validity + thread-liveness check behind the
// event-driven path, and the tick source for the periodic self-heal reinstall
// below. Bounds the worst-case silent-unhook window (UAC secure-desktop trips
// have no unlock message when the session was never locked).
inline constexpr UINT kHookHealthWatchdogMs = 30000;

// ---- R1-15b (env research F2): periodic self-heal reinstall ----
//
// The watchdog above can only see a DEAD THREAD. A hook Windows removed for
// blowing LowLevelHooksTimeout keeps a live pump and a valid HHOOK, and there is
// no user-mode query for "am I still in the hook chain" — the two states are
// indistinguishable. The only truthful detector is a blind re-registration:
// Stop()+Start() rebuilds the OS-side hook, so a silently removed hook heals
// itself instead of waiting for the next lock/unlock (which may never come).
//
// Cadence: every 5 min of watchdog ticks (10 ticks). Cost per tick is one
// Stop()+Start() pair (a few ms; it defers through the SAME debounce timer as
// the resume/unlock path while a double-Ctrl+C body runs, see
// ReinstallHooksAfterLifecycleEvent in main.cpp), and the worst-case dead window
// drops from "until the next lock/unlock" to <= 5 min.
inline constexpr UINT kHookPeriodicReinstallMs = 300000;
inline constexpr unsigned kHookHealthTicksPerReinstall =
    (kHookPeriodicReinstallMs + kHookHealthWatchdogMs - 1) / kHookHealthWatchdogMs;
static_assert(kHookHealthTicksPerReinstall > 0,
              "R1-15b: the periodic reinstall needs at least one watchdog tick per period");

// 261227 P2-04: bounded wait for the pump thread's in-place cycle ack inside
// ReinstallHookOnly (GUI thread). The cycle itself is two hook API calls on
// the pump thread - microseconds; the window only covers a starved pump.
// 261227 FR-1 (R1 P3): 50 ms, not 1000. The consumed case is microseconds,
// so a pump that has not acked within 50 ms is not "slow", it is not
// dispatching at all - and the fail-soft IsHealthy() return already states
// that honestly, so burning a full second of the GUI thread buys nothing.
inline constexpr UINT kHookReinstallCycleAckWaitMs = 50;

// 261226_0001 Wave 0 Unit A (RC-5): one toggle per physical press. The atomic
// lets GUI lifecycle paths reset the latch while the hook thread is running.
struct ToggleRepeatFilter {
    std::atomic<bool> held{false};

    bool OnKeyDown(bool matched) noexcept {
        if (!matched) return false;
        if (held.load(std::memory_order_acquire)) return false;
        held.store(true, std::memory_order_release);
        return true;
    }
    void OnKeyUp(UINT vk, UINT toggle_vk) noexcept {
        if (vk == toggle_vk) held.store(false, std::memory_order_release);
    }
    void Reset() noexcept { held.store(false, std::memory_order_release); }
};

// 261226_0001 Wave 0 Unit A (RC-3B): desired intent, rather than the transient
// running flag, owns watchdog recovery.
constexpr bool ShouldHookWatchdogReinstall(bool desired_running,
                                           bool running,
                                           bool healthy,
                                           bool periodic_due,
                                           bool callback_spike) noexcept {
    return desired_running && (!running || !healthy || periodic_due || callback_spike);
}

// Advances the watchdog tick counter and reports whether the periodic reinstall
// is due now (exactly once per `per_period` ticks). Pure so the cadence is
// pinned headlessly: main.cpp is not linked into run_tests.exe (same seam as
// TrayToggleDebounceStateMachine).
constexpr bool PeriodicHookReinstallTick(unsigned& ticks,
                                         unsigned per_period = kHookHealthTicksPerReinstall) {
    if (per_period == 0) {
        ticks = 0;
        return false;
    }
    if (++ticks < per_period) {
        return false;
    }
    ticks = 0;
    return true;
}

class KeyboardHook {
public:
    KeyboardHook(AppConfig& config, PipelineWorker& worker, FloatingBadge& badge, SystemTray& tray);
    ~KeyboardHook();

    bool Start();
    void Stop();
    // 261226_0001 Wave 0 Unit A: reinstall teardown keeps desired intent so a
    // failed/interrupted Start can be retried by Reinstall or the watchdog.
    void StopForReinstall();

    // ---- 261227 P2-04 (audit P2-04, implementation half): in-place hook
    // cycle -------------------------------------------------
    // Reinstall() above tears down and respawns the hook pump thread (join
    // included) so the 5-minute kTimerHookHealth self-heal and the
    // resume/unlock paths can deadlock against a keydown in flight (audit
    // P0-01's AB-BA class). ReinstallHookOnly() is the cheap alternative: it
    // posts a scalar (0,0) message to a message-only window owned by the
    // EXISTING keyboard hook pump thread, which unhooks the current HHOOK and
    // installs a fresh one IN PLACE - no thread teardown/join, the async
    // workers (double-Ctrl+C and hotkey-fx) and the other three hook threads
    // keep running untouched, and the hook callback keeps its original
    // delivery thread. Safe to call from the GUI thread: it only posts,
    // then waits a bounded kHookReinstallCycleAckWaitMs on the pump's ack
    // event before reporting IsHealthy(). GUI-thread-only (same caller
    // contract as Start/Stop/Reinstall). Fail-soft: a mid-start/stop pump
    // (window not up, post failed, or ack timeout) reports the CURRENT health
    // state without side effects; the next watchdog tick retries.
    bool ReinstallHookOnly();

    // ---- REQ-R14 (audit §5 latent item 2): hook lifecycle resilience ----
    // True while the hook thread was started and has not stopped (does NOT
    // verify the OS-side hook is still alive - see IsHealthy()).
    bool IsRunning() const { return running_.load(std::memory_order_acquire); }
    bool IsDesiredRunning() const { return desired_running_.load(std::memory_order_acquire); }
    bool EffectiveActive() const {
        return is_active_.load(std::memory_order_relaxed) && IsHealthy();
    }
    bool ConsumeCallbackSpike() {
        constexpr uint64_t kSpikeUs = 200000;
        uint64_t observed = max_callback_us_.load(std::memory_order_relaxed);
        while (observed > kSpikeUs &&
               !max_callback_us_.compare_exchange_weak(observed, 0,
                   std::memory_order_relaxed)) {
        }
        return observed > kSpikeUs;
    }
    // Health check for the main-thread watchdog: true only while the hook
    // thread is running AND a hook handle was successfully installed.
    // R1-14: the handle is read with acquire on the pump's release store
    // (published before it signals the ready event), so this can never observe
    // a half-written handle while Start() is still waiting.
    // 261227 FR-1 (R1 P3): the in-place cycle publishes null for the two hook
    // API calls it spans; without cycle_in_flight_ a tray/badge refresh landing
    // in that window rendered "Disabled" for the cycle duration. The flag keeps
    // the published health TRUE across the cycle (see CycleHookHandleInPlace,
    // cleared only after the fresh handle is stored).
    bool IsHealthy() const {
        return running_.load(std::memory_order_acquire) &&
               (hHook_.load(std::memory_order_acquire) != nullptr ||
                cycle_in_flight_.load(std::memory_order_acquire));
    }
    // Verify-and-reinstall seam used after Sleep/Resume, Win+L unlock, and
    // secure-desktop transitions. LL hooks normally survive these, but the
    // OS can silently drop WH_KEYBOARD_LL (LowLevelHooksTimeout) exactly
    // around desktop switches; re-registration is a few-millisecond
    // deterministic insurance policy. Refuses to resurrect a hook the user
    // (or shutdown) stopped: returns false without side effects when desired
    // running intent is clear. A failed Start keeps that intent, so Reinstall
    // can retry even while running_ is false. MUST be called on the main thread
    // (same contract as Start/Stop - it joins the hook thread).
    // R1-15b: this is ALSO the periodic self-heal (every
    // kHookPeriodicReinstallMs of watchdog ticks, main.cpp) - a hook removed
    // for blowing LowLevelHooksTimeout is invisible to every user-mode check,
    // so only a blind re-registration restores it.
    bool Reinstall() {
        if (!desired_running_.load(std::memory_order_acquire)) {
            return false;
        }
        StopForReinstall();
        return Start();
    }

    void SetActive(bool active);
    bool IsActive() const { return is_active_.load(std::memory_order_relaxed); }
    // 261226_0001 Wave 0 Unit A: GUI callers get inline execution when the fx
    // worker is unavailable; hook-thread callers queue while it is live.
    void DispatchActiveObserver(std::function<void()> body);
    // Publishes badge + tray from the latest effective state on the GUI thread.
    void PublishEffectiveState();
    void ToggleActive();
    void CycleTargetLanguage();
    void ToggleAutoSend();

    // R6 Phase 1 (B3, plan §2.3): language-cycle marshal seam. main.cpp wires
    // this at startup to a request toward the GUI-thread ApplyLanguageChange
    // coordinator (PostMessage to the controller window), so the Ctrl+F9 cycle
    // mutates config and refreshes badge/tray/tooltip through the SAME single
    // authority as every other surface instead of hand-rolling the sync here
    // on the hook thread. When unwired (unit tests, standalone use) the
    // original inline body remains as fallback. Set once at startup BEFORE
    // Start(); read-only inside the hook thread afterwards (same contract as
    // active_change_cb_).
    void SetLanguageCycleCallback(std::function<void()> cb) { lang_cycle_cb_ = std::move(cb); }

    void SetDoubleCtrlCCallback(std::function<void()> cb);
    void SetEscCallback(std::function<bool()> cb) { esc_cb_ = std::move(cb); }

    // V10F (L4-C, session 261122_0002 P2-D): the explicit selection-replace
    // hotkey seam. When the compiled combo (config.hotkey_selection_translate,
    // default "Ctrl+Alt+T" since V10F-R1 F-05) matches a keydown while the hook
    // IS ACTIVE, the hook swallows it and hands the CURRENT FOREGROUND window
    // to this callback OFF the hook thread
    // (DispatchHotkeyFx, the Input P0-1 discipline - the body captures a
    // selection, runs inference and pastes: seconds of work that must never run
    // inside LowLevelKeyboardProc). The callback must marshal to the GUI thread
    // itself; main.cpp's Phase-2 wave B body posts the selection-replace task
    // to PipelineWorker::PostSelectionReplaceTask.
    // Registration contract (identical to SetDoubleCtrlCCallback /
    // SetEscCallback): registered once at startup BEFORE Start(), read-only
    // afterwards, so the hook thread and the fx worker read it without a lock.
    // While unregistered OR while the hook is INACTIVE the combo is NOT
    // swallowed - the keydown passes through untouched (no dead key, no
    // phantom capture; V10F-R1 F-05 added the IsActive() half).
    void SetSelectionReplaceCallback(std::function<void(HWND)> cb) {
        selection_replace_cb_ = std::move(cb);
    }

    // REQ-R07 (audit §3.1) + REQ-R08 (audit §3.2): invoked from SetActive() on
    // EVERY real active-state change (hook-thread or main-thread context).
    // main.cpp wires it to (a) mouse_hook.SetEnabled(active) for 1:1 sync - the
    // F9/Win+F9 path inside the keyboard hook used to leave MouseHook disabled
    // forever - and (b) a thread-safe tooltip bubble for the visual feedback.
    void SetActiveChangeCallback(std::function<void(bool)> cb) { active_change_cb_ = std::move(cb); }

    // ---- REQ-R08 (audit §3.2): toggle-hotkey parsing, pure + unit-testable ----
    struct HotkeySpec {
        UINT vk = 0;
        bool ctrl = false;
        bool shift = false;
        bool alt = false;
        bool win = false;
        bool valid = false;

        // Explicit memberwise equality (kept constexpr; equivalent to a
        // C++20 defaulted operator== but with zero toolchain ambiguity).
        constexpr bool operator==(const HotkeySpec& o) const {
            return vk == o.vk && ctrl == o.ctrl && shift == o.shift &&
                   alt == o.alt && win == o.win && valid == o.valid;
        }
    };

    // Parses "Win+F9" / "Ctrl+Shift+Enter"-style strings (case-insensitive,
    // whitespace-tolerant). Returns {valid=false} for empty/unknown syntax.
    static HotkeySpec ParseHotkey(std::string_view spec);

    // W5 (R1-22, session 261029_0001): the inverse display form of a compiled
    // combo, e.g. "F9" / "Ctrl+F9" / "Ctrl+Shift+Enter" / "Win+F9".
    // Modifiers render in the canonical Ctrl+Shift+Alt+Win order (whatever
    // order the config string used) and the key token comes from the same
    // vocabulary ParseHotkey accepts, so ParseHotkey(narrow(display)) round-
    // trips to the same spec. No new i18n strings: modifier names are Latin
    // tokens already accepted in config (the tray's hardcoded-F9 status
    // sentences stay untouched - 37-locale cost, deferred).
    // Invalid spec (never compiled / no key) -> empty string.
    static std::wstring HotkeySpecToDisplayString(const HotkeySpec& spec);

    // Builds the spec for a physical keypress given the async modifier states
    // sampled inside the hook callback. valid=true so it compares equal to a
    // parsed spec that names the same combo.
    static constexpr HotkeySpec MakePressSpec(UINT vk, bool ctrl, bool shift, bool alt, bool win) {
        return HotkeySpec{ vk, ctrl, shift, alt, win, true };
    }

    // The EXACT predicate LowLevelKeyboardProc applies to every keydown against
    // the compiled toggle spec (vk equality + full modifier-set equality). The
    // unit tests assert on this shared definition, so the "swallow only when
    // the combo matches" audit requirement (REQ-R08) is pinned, not re-implemented.
    static constexpr bool HotkeyMatches(const HotkeySpec& spec, UINT vk, bool ctrl, bool shift, bool alt, bool win) {
        return spec.valid && vk == spec.vk && MakePressSpec(vk, ctrl, shift, alt, win) == spec;
    }

    // True when vk is a left/right Windows key. Used by the Win+F9 path to
    // consume exactly one Win key-up after a swallowed Win combo, so Explorer
    // does not open the Start menu on release (AutoHotkey-style suppression).
    static constexpr bool IsWinKey(UINT vk) { return vk == VK_LWIN || vk == VK_RWIN; }

    // The compiled-in default toggle combo (bare F9).
    static constexpr HotkeySpec kDefaultToggleHotkey{ VK_F9, /*ctrl*/false, /*shift*/false, /*alt*/false, /*win*/false, /*valid*/true };

    // Pure resolution seam shared by Start() and the tests: valid combos are
    // honored as-is (including bare "F9"); invalid or empty raw config strings
    // fall back to kDefaultToggleHotkey.
    static HotkeySpec ResolveToggleFromConfig(std::string_view raw_toggle) {
        const HotkeySpec parsed = ParseHotkey(raw_toggle);
        if (!parsed.valid) {
            return kDefaultToggleHotkey;
        }
        return parsed;
    }

    // REQ-022 (Phase 6): compiled-in defaults for the language-cycle and
    // auto-send-toggle combos, identical to the historical hardcoded triggers.
    static constexpr HotkeySpec kDefaultLangHotkey{ VK_F9, /*ctrl*/true, /*shift*/false, /*alt*/false, /*win*/false, /*valid*/true };
    static constexpr HotkeySpec kDefaultModeHotkey{ VK_RETURN, /*ctrl*/true, /*shift*/true, /*alt*/false, /*win*/false, /*valid*/true };

    // REQ-022: invalid/empty raw config strings fall back to the historical
    // hardcoded triggers, exactly like ResolveToggleFromConfig (C1/C3).
    static HotkeySpec ResolveLangFromConfig(std::string_view raw) {
        const HotkeySpec parsed = ParseHotkey(raw);
        return parsed.valid ? parsed : kDefaultLangHotkey;
    }
    static HotkeySpec ResolveModeFromConfig(std::string_view raw) {
        const HotkeySpec parsed = ParseHotkey(raw);
        return parsed.valid ? parsed : kDefaultModeHotkey;
    }

    // V10F (L4-C, session 261122_0002 P2-D): the explicit selection-translate
    // combo (config.hotkey_selection_translate, default "Ctrl+Alt+T" since
    // V10F-R1 F-05 — the old Ctrl+Shift+T default collided with the
    // browser-new-tab chord family and was retired; stored user configs keep
    // their value) and its compiled-in default. Same pure resolve contract as
    // the rows above: a valid combo is honored as-is (any modifier mix,
    // including Alt/Win), an empty/invalid raw string falls back to
    // kDefaultSelectionHotkey, so a malformed config value never disables the
    // flow.
    static constexpr HotkeySpec kDefaultSelectionHotkey{ 'T', /*ctrl*/true, /*shift*/false, /*alt*/true, /*win*/false, /*valid*/true };
    static HotkeySpec ResolveSelectionFromConfig(std::string_view raw) {
        const HotkeySpec parsed = ParseHotkey(raw);
        return parsed.valid ? parsed : kDefaultSelectionHotkey;
    }

    // ---- B5 (session 260910_0007, catalog W4): ordered hotkey dispatch ----
    //
    // The three bound combos (toggle / language-cycle / auto-send-toggle) are
    // evaluated as ONE ordered table whose row order IS the intentional conflict
    // priority pinned by REQ-022 (toggle > lang > mode): a keydown matching
    // several rows is consumed by the EARLIER row only (first-match-wins, the
    // exact short-circuit semantics of the three hand-written if-blocks this
    // replaces). The enum values are row indices + 1 (mapping kept total);
    // None means no row matched and evaluation continues past the call site.
    enum class HotkeyAction : uint8_t {
        None = 0,
        Toggle = 1,         // row 0 (toggle_spec_) -> ToggleActive()
        CycleLanguage = 2,  // row 1 (lang_spec_)   -> CycleTargetLanguage()
        ToggleAutoSend = 3, // row 2 (mode_spec_)   -> ToggleAutoSend()
    };

    // Pure first-match-wins resolution over an ordered array of compiled specs
    // (a nullptr slot never matches; an invalid spec never matches per
    // HotkeyMatches). Shared by LowLevelKeyboardProc and the unit tests so the
    // priority order is ONE definition, pinned headlessly
    // (TestBoundHotkeyDispatchOrder).
    static constexpr HotkeyAction ResolveBoundHotkeyAction(
        const HotkeySpec* const* ordered_specs, size_t count,
        UINT vk, bool ctrl, bool shift, bool alt, bool win) {
        for (size_t i = 0; i < count; ++i) {
            const HotkeySpec* spec = ordered_specs[i];
            if (spec && HotkeyMatches(*spec, vk, ctrl, shift, alt, win)) {
                return static_cast<HotkeyAction>(i + 1);
            }
        }
        return HotkeyAction::None;
    }

    // ---- REQ-R06 (audit §2.5): async double-Ctrl+C dispatch ----
    // DispatchDoubleCtrlC() is the ONLY thing the LowLevelKeyboardProc does when
    // a double-Ctrl+C is detected. It performs a non-blocking handoff (try_lock
    // + flag flip + notify_one) to a persistent worker thread and returns in
    // microseconds - it never runs the user callback, never sleeps, never joins,
    // never blocks on a contended lock. Exposed publicly so the threading
    // contract is unit-testable without installing a real hook
    // (TestKeyboardHookAsyncDispatch()).
    static void DispatchDoubleCtrlC();
    // True while a dispatched double-Ctrl+C body is executing on the worker.
    static bool IsDoubleCtrlCBusy() {
        return s_instance ? s_instance->double_ctrl_c_busy_.load(std::memory_order_relaxed) : false;
    }

    // ---- Input P1-6 (v0.10.5): cross-hook IME mirror reset ------------------
    // MouseHook (and the foreground-window-change detection inside
    // LowLevelKeyboardProc) calls this on every real left/right click and on
    // every foreground HWND change. Rationale: a click dismisses or commits an
    // IME composition without the keyboard hook ever seeing a composition-
    // finalising key, so the hook-local VK_PROCESSKEY mirror would stay stuck
    // true and silently gate out the next bare Enter (the "typed text never
    // translates" failure). O(1) relaxed atomic store; callable from any
    // thread (the mouse hook thread).
    static void ResetImeCompositionMirror() {
        if (s_instance) {
            s_instance->ime_composing_.store(false, std::memory_order_relaxed);
        }
    }

    // Read-only accessor of the compiled toggle combo (set in Start()).
    HotkeySpec ToggleHotkey() const { return toggle_spec_; }

    // V10F (L4-C): read-only accessor of the compiled selection-translate
    // combo (set in Start()), so the cheat-sheet / tests can display the combo
    // the hook actually swallows - the established ToggleHotkey contract.
    HotkeySpec SelectionHotkey() const { return selection_spec_; }

    // REQ-R14 test seam: the OS thread id of the running hook thread (0 when
    // not started). Tests prove Reinstall() actually replaced the thread.
    DWORD HookThreadIdForTest() const { return hook_thread_id_.load(std::memory_order_acquire); }

private:
    static LRESULT CALLBACK LowLevelKeyboardProc(int nCode, WPARAM wParam, LPARAM lParam);
    void HookThreadProc();

    // 261227 P2-04: message-only window living on the hook pump thread; its
    // WndProc performs the in-place HHOOK cycle (see ReinstallHookOnly). The
    // pump's DispatchMessageW drops NULL-hwnd thread messages (verified by
    // probe), so the request rides a real window message instead.
    static LRESULT CALLBACK ReinstallWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    // The cycle body, executed on the pump thread: exchange the old HHOOK out
    // (so the pump's exit-path unhook can never double-unhook), unhook it,
    // install a fresh WH_KEYBOARD_LL, publish it. Failure leaves hHook_ null
    // (IsHealthy() false) for the next watchdog tick to heal.
    void CycleHookHandleInPlace();
    // Published by the pump thread around the pump's lifetime (nullptr while
    // the pump is not up); the GUI-thread ReinstallHookOnly posts to it.
    std::atomic<HWND> reinstall_hwnd_{nullptr};
    // Manual-reset ack event: created in Start() (before the pump spawns, so
    // the pump thread always sees a valid handle), set by ReinstallWndProc
    // after a cycle, closed in StopForReinstall(). Never a raw pointer in a
    // WPARAM/LPARAM - SEC-ADJ/SEC-B5 compliant by construction.
    // 261227 FR-1 (R1 P3): std::atomic<HANDLE>, not a plain HANDLE. The pump
    // thread reads it (ReinstallWndProc's SetEvent) while the GUI thread
    // creates/closes it; today only the thread create/join ordering makes that
    // safe, and a future reorder would SetEvent a recycled handle value.
    std::atomic<HANDLE> reinstall_ack_event_{nullptr};
    // 261227 FR-1 (R1 P3): true only while the pump thread executes the
    // in-place cycle, so IsHealthy() keeps reporting the pre-cycle state
    // instead of the transient null handle. Pump-thread writes; GUI-thread
    // reads through IsHealthy()/EffectiveActive().
    std::atomic<bool> cycle_in_flight_{false};

    // Effective toggle combo: config_.hotkey_toggle parsed via ParseHotkey,
    // migrated to kDefaultToggleHotkey when unset/invalid or legacy bare "F9".
    HotkeySpec ResolvedToggleHotkey() const;

    // REQ-022 (Phase 6): effective language-cycle / auto-send-toggle combos,
    // config_.hotkey_lang / config_.hotkey_mode parsed via the shared pure
    // resolvers (hook.hpp), falling back to the historical hardcoded triggers.
    HotkeySpec ResolvedLangHotkey() const;
    HotkeySpec ResolvedModeHotkey() const;

    // REQ-R17: hook-local IME composition mirror (see ImeMirrorNext). Owned by
    // the hook thread; relaxed atomics because no other thread reads it.
    std::atomic<bool> ime_composing_{false};

    // F3 (session 260908_0003): Shift+Enter passthrough counter K for the
    // block-slice engine (see ShiftEnterKNext). Written in LowLevelKeyboardProc
    // and consumed + reset at the bare-Enter branch; Input P1-5 (v0.10.5) made
    // it a relaxed std::atomic<int> because the Ctrl+V arm (below) additionally
    // counts the pasted clipboard's real newlines on the hotkey-effects worker
    // thread (a plain int would be a data race). k_anchor_hwnd_ stays a plain
    // member: it is only ever touched from the hook thread.
    // V10F FUP-07: k_epoch_ is the monotonic generation counter guarding that
    // cross-thread apply - every reset / window-switch bumps it BEFORE the
    // zero-store (see ResetShiftEnterKEpoched / ApplyPasteNewlineCount), so a
    // paste-count lambda dispatched before a reset can no longer resurrect K.
    std::atomic<int> shift_enter_k_{0};
    std::atomic<uint64_t> k_epoch_{0};
    HWND k_anchor_hwnd_ = nullptr;

    // v0.10.7 E1/E2 (session 261111_0001): the LineBreakTracker behind the
    // K accounting (E1: K advances on every Shift+Enter; E2: Backspace on a
    // non-empty line never touches K). Plain member - the hook thread is
    // its ONLY writer/reader; the Ctrl+V fx worker never touches it. It
    // re-syncs its k from the shift_enter_k_ atomic (the paste channel) at
    // the top of every keydown and mirrors every mutation back, so the two
    // can never drift apart.
    LineBreakTracker line_break_;

    // REQ-R06 persistent-worker lifecycle. Start() spawns the loop, Stop() (and
    // therefore ~KeyboardHook) request_stop()+joins it deterministically so the
    // worker can never outlive the hook object. Runs ONLY on the main thread.
    void StartAsyncWorker();
    void StopAsyncWorker();
    void DoubleCtrlCWorkerLoop(std::stop_token st);
    // Executes the user callback on the worker thread. Never called from the
    // hook callback. double_ctrl_c_cb_ is startup-written/read-only-after-Start
    // (same contract as esc_cb_/toggle_spec_), so no lock guards it here.
    void RunDoubleCtrlCBody();

    AppConfig& config_;
    PipelineWorker& worker_;
    FloatingBadge& badge_;
    SystemTray& tray_;

    std::atomic<bool> is_active_{true};
    std::atomic<bool> desired_running_{false};
    std::atomic<bool> running_{false};
    std::atomic<uint64_t> max_callback_us_{0};
    std::atomic<bool> tray_sync_dirty_{false};
    std::thread::id owner_thread_id_{};
    // R1-14 (code review mimoflash F-05): the pump publishes both of these
    // through atomics instead of plain members. hook_thread_id_ is read by
    // Start()/Stop() (and HookThreadIdForTest) while the pump may still be
    // starting, and hHook_ is read by Start()'s bounded install handshake and by
    // the watchdog's IsHealthy() - the pre-fix plain members were a data race
    // and the handle read could not be trusted on a timed-out wait.
    std::atomic<DWORD> hook_thread_id_{0};
    std::atomic<HHOOK> hHook_{nullptr};
    // R1-14: set by FinishLowLevelHookStart when the ready wait times out. The
    // pump checks it immediately after SetWindowsHookExW returns, so a LATE
    // successful install unwinds itself instead of entering a GetMessageW loop
    // nobody would ever quit (the pre-fix infinite startup join). Reset by
    // Start() before every spawn.
    std::atomic<bool> quit_requested_{false};
    HANDLE hReadyEvent_ = nullptr;
    std::thread thread_;

    // REQ-022: lang/mode specs follow the exact toggle_spec_ contract -
    // compiled once in Start() before the hook thread exists, read-only in
    // LowLevelKeyboardProc afterwards (no lock; config hotkey fields are
    // startup-written/read-only-after per config.hpp I4 notes).
    HotkeySpec toggle_spec_{};
    HotkeySpec lang_spec_{};
    HotkeySpec mode_spec_{};
    // V10F (L4-C, session 261122_0002 P2-D): the compiled selection-translate
    // combo (same one-time-compile / read-only-after contract as the three
    // above). Stored so LowLevelKeyboardProc can match it without re-parsing
    // the config string on every keydown.
    HotkeySpec selection_spec_{};
    std::atomic<bool> suppress_win_keyup_{false};
    ToggleRepeatFilter toggle_repeat_filter_{};

    DWORD last_ctrl_c_time_ = 0;
    std::function<void()> double_ctrl_c_cb_;
    // V10F (L4-C): set once at startup via SetSelectionReplaceCallback (see the
    // contract there). Read on the hook thread for the match gate and on the fx
    // worker for the dispatch; both only while running, i.e. after Start(), so
    // no lock is needed (the double_ctrl_c_cb_ discipline).
    std::function<void(HWND)> selection_replace_cb_;
    std::function<bool()> esc_cb_;
    std::function<void(bool)> active_change_cb_;
    std::function<void()> lang_cycle_cb_; // R6 B3: see SetLanguageCycleCallback

    // REQ-R06 worker state. double_ctrl_c_pending_ is a single-slot flag owned
    // by the worker loop; double_ctrl_c_busy_ is a relaxed atomic read by the
    // hook thread in DispatchDoubleCtrlC() and by IsDoubleCtrlCBusy(). The
    // mutex exists only to make the condition_variable wait legal; the hook
    // thread NEVER touches it (see DispatchDoubleCtrlC: pure atomics + notify).
    std::jthread double_ctrl_c_worker_;
    std::atomic<bool> double_ctrl_c_worker_live_{false};
    std::mutex double_ctrl_c_mutex_;
    std::condition_variable double_ctrl_c_cv_;
    std::atomic<bool> double_ctrl_c_pending_{false};
    std::atomic<bool> double_ctrl_c_busy_{false};

    // ---- Input P0-1 (v0.10.5): hotkey side-effects worker -------------------
    // The bound-hotkey dispatch (toggle / language-cycle / auto-send) used to
    // run config_.SaveToFile() (CreateFileW + FlushFileBuffers + MoveFileExW)
    // and tray_.UpdateStatus() (before 261209_0001 it made a synchronous
    // Shell_NotifyIconW IPC into explorer.exe) INSIDE LowLevelKeyboardProc.
    // A slow disk flush or a busy
    // shell past LowLevelHooksTimeout (~300 ms) gets WH_KEYBOARD_LL silently
    // removed. The heavy bodies are queued here and run off the hook thread;
    // only the in-memory atomic state flips stay in the callback. Same
    // persistent-jthread + deterministic-join discipline as the REQ-R06 worker
    // above (spawned in Start(), joined in Stop()/~KeyboardHook).
    // removed two one-line spawners: the fx worker lifecycle is folded into
    // StartAsyncWorker()/StopAsyncWorker() above, so the spawn and the join can
    // never drift apart between the two persistent workers.
    void HotkeyFxWorkerLoop(std::stop_token st);
    // Non-blocking handoff: lock + push + notify_one, returns in microseconds.
    // F-10 (fix-list round 1): NO inline fallback exists. While the worker is
    // not live the body is DROPPED (pre-Start / post-Stop, plus a diag line in
    // the impossible "running but not live" state) - never executed on the
    // caller, because the one thing P0-1 forbids is running these effects
    // (SaveToFile disk I/O, Shell_NotifyIconW, clipboard reads) on the hook
    // thread. The old `allow_inline_fallback` parameter claimed a spawn-
    // failure inline path, but StartAsyncWorker() CASes the live flag BEFORE
    // the jthread spawn and every dispatching caller postdates Start(), so
    // that state was unreachable; a genuine spawn failure unwinds Start()
    // instead (see the definition comment).
    void DispatchHotkeyFx(std::function<void()> body);
    void SyncTrayStatus();
    std::jthread hotkey_fx_worker_;
    std::atomic<bool> hotkey_fx_worker_live_{false};
    std::mutex hotkey_fx_mutex_;
    // Input P0-1 round 3 (v0.10.5): condition_variable_any, NOT
    // condition_variable - MSVC's STL provides the C++20 stop-token wait
    // overload wait(lock, stop_token, pred) ONLY on condition_variable_any
    // (condition_variable's layout is ABI-locked), and that overload is what
    // makes the StopAsyncWorker() join deterministic. Same <condition_variable>
    // header; works with std::unique_lock<std::mutex>; its small per-wait
    // shared-state allocation is irrelevant for a worker that parks idle
    // almost always (woken only by a hotkey effect or the stop).
    std::condition_variable_any hotkey_fx_cv_;
    std::deque<std::function<void()>> hotkey_fx_queue_;

    static KeyboardHook* s_instance;
};

} // namespace emebalachat
