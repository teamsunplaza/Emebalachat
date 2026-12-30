#include "hook.hpp"
#include "account_manager.hpp" // 261230: FeaturesGateOpen for the bound hotkeys
#include "diag_logger.hpp"
#include "hook_thread.hpp"
#include "sound.hpp"
#include "unicode_utils.hpp"
#include "win32_input.hpp"
// 261209_0001 U2 (owned picker keyboard authority): LanguagePickerShowing /
// LanguagePickerOwnsForegroundWindow / LanguagePickerSessionGeneration + the
// pure DecideOwnedPickerKeyAction decision table.
#include "ui/language_search_palette.hpp"

#include <cctype>
#include <chrono>
#include <cstdio>
#include <new>        // 261108_0002 (FIX-R2): std::bad_alloc for the shape-only exception class
#include <stdexcept>  // 261108_0002 (FIX-R2): length_error/logic_error/runtime_error classification

namespace emebalachat {

namespace {

// ---- 260905 diagnostics: foreground-window info cache (hook-thread safe) ----
// GetWindowTextW on ANOTHER process's window does NOT send WM_GETTEXT: per
// documented Win32 behavior (MS Learn / Raymond Chen) it reads the kernel-side
// cached caption and cannot block on a hung target thread (WM_GETTEXT is only
// sent for same-process windows). 261227 P0-01: that same-process WM_GETTEXT
// send is exactly the AB-BA deadlock hazard when the foreground window is an
// Emebala dialog, so RefreshForegroundWindowInfo now skips the title read
// entirely for own-process windows (and whenever content logging is off, see
// there). The lookup is cheap but not free, so an
// uncached call per keystroke at typing speed remains wasteful on the hook
// thread. Cache keyed by HWND with a ~200 ms TTL per the VP directive;
// GetClassNameW is local (no cross-thread send). The cache is
// only ever touched from the hook thread (LowLevelKeyboardProc), which is a
// single-threaded context for WH_KEYBOARD_LL delivery.
struct ForegroundWindowCache {
    HWND hwnd = nullptr;
    // Full 64-bit GetTickCount64() value (audit Blocker 3, CWE-197: this was
    // DWORD, so the store truncated the tick to its low-32 bits and the TTL
    // check went permanently-stale after ~49.7 days of system uptime).
    ULONGLONG next_refresh_ms = 0;
    wchar_t title[120] = L"";
    wchar_t cls[120] = L"";
};
ForegroundWindowCache g_fg_cache;
// 261227 P2-04: private message + window class for the in-place hook cycle
// (see ReinstallHookOnly). Registered once per process; RegisterWindowMessageW
// returns the same id to every caller, so tests and extra hook instances see
// one message.
constexpr wchar_t kReinstallWindowClassName[] = L"EmebalaChatHookReinstallMsgWindow";
UINT ReinstallCycleMessage() {
    static const UINT msg = ::RegisterWindowMessageW(L"EmebalaChat.HookReinstallCycle");
    return msg;
}

// UTF-8 copies of the cached title/class for the current foreground window,
// refreshed at most every kFgCacheTtlMs while the HWND stays the same (an HWND
// change refreshes immediately: the window switch itself is the interesting
// diagnostic event and costs one lookup).
inline constexpr DWORD kFgCacheTtlMs = 200;
HWND RefreshForegroundWindowInfo(std::string& out_title_utf8, std::string& out_cls_utf8) {
    HWND hwnd = ::GetForegroundWindow();
    const ULONGLONG now = ::GetTickCount64();
    bool stale = true;
    if (hwnd == g_fg_cache.hwnd && hwnd != nullptr) {
        stale = (now >= g_fg_cache.next_refresh_ms);
    }
    if (stale && hwnd) {
        g_fg_cache.hwnd = hwnd;
        // 64-bit store: no truncating cast (the old static_cast<DWORD> here
        // defeated the TTL permanently on machines with >2^32 ms uptime).
        g_fg_cache.next_refresh_ms = now + kFgCacheTtlMs;
        // 261227 P0-01: ::GetWindowTextW on a SAME-PROCESS window sends a
        // synchronous WM_GETTEXT (SendMessage-class) to that window's thread
        // (the kernel-side cached-caption shortcut exists only for
        // cross-process reads). Inside an Emebala dialog this can AB-BA
        // deadlock against the GUI thread joining the hook thread, and it
        // violates the LL-hook isolation rule (zero SendMessage). Skip the
        // title read entirely for own-process windows AND whenever content
        // logging is off (the title is PII and is only consumed by the
        // content-enabled log line, so there is no reader left to serve).
        DWORD fg_pid = 0;
        ::GetWindowThreadProcessId(hwnd, &fg_pid);
        if (fg_pid != ::GetCurrentProcessId() && diag::ContentLoggingEnabled()) {
            ::GetWindowTextW(hwnd, g_fg_cache.title, 120);
        } else {
            g_fg_cache.title[0] = L'\0';
        }
        ::GetClassNameW(hwnd, g_fg_cache.cls, 120);
    }
    out_title_utf8 = emebalachat::ToUtf8(g_fg_cache.title);
    out_cls_utf8 = emebalachat::ToUtf8(g_fg_cache.cls);
    return hwnd;
}

// Resulting character for a keydown, per the VP directive (ToUnicode with a
// MapVirtualKey fallback). ToUnicodeEx consults the FOREGROUND window's
// layout; Microsoft documents an internal SendMessageTimeout for dead-key
// resolution, a residual REQ-R06 latency vector - accepted deliberately for
// this user-authorized diagnostic build (the bugs under investigation include
// stalls the user cannot otherwise see) and noted in the r7 report. VK_-level
// non-printable keys (arrows, F-keys) skip ToUnicode entirely: they have no
// char and MapVirtualKey yields none. IME-composing keys arrive as
// VK_PROCESSKEY and are marked ime=1 with char='?' instead (no meaningful
// per-key char exists for them).
// Input P1-3 (v0.10.5): the call passes wFlags=0x4, so the dead-key state
// machine is only READ, never advanced - the diagnostic char lookup can no
// longer corrupt composed characters in the foreground app.
char KeyChar(UINT vk, UINT scan, bool ctrl, bool shift, bool alt) {
    // ToUnicodeEx is only interesting for character-producing vks; every other
    // key would return 0/-1 anyway and the negative return touches the
    // dead-key state machine, so the allowlist IS the correctness filter.
    // Letters/digits have vk == ASCII code. The 0xBA..0xC0 / 0xDB..0xDE / 0xE2
    // literals are the OEM punctuation keys (VK_OEM_* names are gated by SDK
    // WINVER settings and cannot be relied on here - VK_MUTE already proved
    // that). Numpad digits/operators are included (NumLock state feeds the
    // synthesized key state below).
    const bool char_candidate =
        vk == VK_SPACE ||
        (vk >= '0' && vk <= '9') ||
        (vk >= 'A' && vk <= 'Z') ||
        (vk >= VK_NUMPAD0 && vk <= VK_NUMPAD9) ||
        vk == VK_ADD || vk == VK_SUBTRACT || vk == VK_MULTIPLY ||
        vk == VK_DIVIDE || vk == VK_DECIMAL || vk == VK_SEPARATOR ||
        (vk >= 0xBA && vk <= 0xC0) ||
        (vk >= 0xDB && vk <= 0xDE) ||
        vk == 0xE2;
    if (char_candidate && !ctrl && !alt) {
        // Build the key state from ASYNC reads: the hook thread pumps no
        // keyboard messages, so its GetKeyboardState thread state is stale —
        // GetAsyncKeyState reflects the real global state per modifier.
        BYTE ks[256] = {};
        if (shift) ks[VK_SHIFT] = 0x80;
        if (ctrl) ks[VK_CONTROL] = 0x80;
        if (alt) ks[VK_MENU] = 0x80;
        if ((::GetAsyncKeyState(VK_CAPITAL) & 1) != 0) ks[VK_CAPITAL] = 1;
        wchar_t buf[4] = {};
        // Input P1-3 (v0.10.5): wFlags 0x4 (Windows 10 1607+) - ToUnicodeEx
        // resolves the character WITHOUT touching the kernel dead-key state
        // machine. The old wFlags=0 consumed the dead-key (^, `, ~) buffer
        // before the keystroke reached the foreground app, breaking composed
        // characters on international layouts whenever content logging was on.
        const int n = ::ToUnicodeEx(vk, scan, ks, buf, 3, 4u, nullptr);
        if (n >= 1 && buf[0] >= 0x20 && buf[0] < 0x7F) {
            return static_cast<char>(buf[0]);
        }
        if (n >= 1 && buf[0] >= 0x7F) {
            return static_cast<char>(0x7F); // non-ASCII char present (Hangul
                                            // jamo direct output etc.): mark
                                            // with a sentinel the KEY line
                                            // renders as '<uni>'
        }
        // n <= 0 (no mapping or dead key): fall through to MapVirtualKey.
    }
    UINT c = ::MapVirtualKeyW(vk, MAPVK_VK_TO_CHAR);
    c &= 0x7FFFu; // bit 15 marks dead keys; treat as no char
    if (c == 0) {
        return 0;
    }
    if (c >= L'A' && c <= L'Z' && !shift) {
        c += (L'a' - L'A');
    }
    return (c < 0x7F) ? static_cast<char>(c) : 0x7F;
}

// Printable token for the mapped char: literal char, '_' for space,
// '<uni>' for a non-ASCII result, '?' when the key has no char mapping.
const char* KeyCharToken(char c, char (&buf)[8]) {
    if (c == 0) {
        buf[0] = '?'; buf[1] = 0;
    } else if (c == ' ') {
        buf[0] = '_'; buf[1] = 0;
    } else if (c == 0x7F) {
        buf[0] = '<'; buf[1] = 'u'; buf[2] = 'n'; buf[3] = 'i'; buf[4] = '>'; buf[5] = 0;
    } else {
        buf[0] = c; buf[1] = 0;
    }
    return buf;
}

// Input P1-2 (v0.10.5) + F-09 (fix-list round 1): dummy Ctrl mask injected
// while the Win key is still physically down, so the shell reads the Win
// release as a consumed Win+Ctrl combo instead of a bare Win tap - Explorer
// keeps the Start menu closed. Every event carries EXTRA_INFO_MARKER, so this
// process's own hooks bypass it at the top of their procs. SendInput is a
// fast non-blocking syscall; this stays inside the LL-hook latency budget.
// F-09: the mask is a Ctrl KEYDOWN ONLY while Ctrl is physically held (the
// shipped Win combos are Ctrl-bearing, e.g. Ctrl+Win+Space): an injected
// keyUP would logically release the physically held Ctrl until the user
// re-presses it. When Ctrl is NOT physically held (a Win-only custom combo
// is bound), the synthetic down is balanced with an immediate up so the
// modifier state stays consistent with the physical hold in both cases. The
// hold probe MUST run BEFORE the injection: after SendInput the async key
// state table already reflects the synthetic down.
void InjectDummyCtrl() {
    const bool ctrl_physically_held = (::GetAsyncKeyState(VK_CONTROL) & 0x8000) != 0;
    INPUT inputs[2] = {};
    inputs[0].type = INPUT_KEYBOARD;
    inputs[0].ki.wVk = VK_CONTROL;
    inputs[0].ki.wScan = static_cast<WORD>(::MapVirtualKeyW(VK_CONTROL, MAPVK_VK_TO_VSC));
    inputs[0].ki.dwExtraInfo = EXTRA_INFO_MARKER;
    inputs[1] = inputs[0];
    inputs[1].ki.dwFlags = KEYEVENTF_KEYUP;
    // Down always (that is what masks the Start menu); the up only when it
    // cannot clobber a physically held Ctrl (F-09). A lone down with no
    // physical hold would leave the modifier stuck for every later keystroke.
    ::SendInput(ctrl_physically_held ? 1u : 2u, inputs, sizeof(INPUT));
}

// 261108_0002 (FIX-R2, R1-05 class): the unconditional DIAG channel is
// SHAPE-ONLY, so raw exception text (e.what()) must never reach it - a
// std::filesystem_error prints a path, a std::length_error a size. Classify the
// failure instead, typeid-free, against the standard bases an effect/callback
// can realistically throw. Same treatment as the back-translate catch in
// src/worker.cpp (261108_0002 FIX-R1, R1-05).
const char* ExceptionClassToken(const std::exception& e) {
    if (dynamic_cast<const std::bad_alloc*>(&e) != nullptr) {
        return "bad_alloc";
    }
    if (dynamic_cast<const std::length_error*>(&e) != nullptr) {
        return "length_error";
    }
    if (dynamic_cast<const std::logic_error*>(&e) != nullptr) {
        return "logic_error";
    }
    if (dynamic_cast<const std::runtime_error*>(&e) != nullptr) {
        return "runtime_error";
    }
    return "std_exception";
}

} // namespace

KeyboardHook* KeyboardHook::s_instance = nullptr;

KeyboardHook::KeyboardHook(AppConfig& config, PipelineWorker& worker, FloatingBadge& badge, SystemTray& tray)
    : config_(config), worker_(worker), badge_(badge), tray_(tray),
      owner_thread_id_(std::this_thread::get_id()) {
    s_instance = this;
    hReadyEvent_ = ::CreateEventW(nullptr, TRUE, FALSE, nullptr);
}

KeyboardHook::~KeyboardHook() {
    Stop();
    if (s_instance == this) {
        s_instance = nullptr;
    }
    if (hReadyEvent_) {
        ::CloseHandle(hReadyEvent_);
        hReadyEvent_ = nullptr;
    }
}

void KeyboardHook::SetDoubleCtrlCCallback(std::function<void()> cb) {
    // Contract: callbacks are registered at startup BEFORE Start(), identical to
    // SetEscCallback's existing contract. The worker thread reads
    // double_ctrl_c_cb_ only while running (i.e. after Start()), so no lock is
    // needed; runtime re-registration is not a supported use anywhere in the app.
    double_ctrl_c_cb_ = std::move(cb);
}

// ---- REQ-R06 (audit §2.5): double-Ctrl+C async dispatch worker ----
//
// The LowLevelKeyboardProc must never execute the user callback (clipboard read,
// engine.Translate, tooltip show): local LLM inference runs 1-2 s and exceeding
// the OS LowLevelHooksTimeout makes Windows SILENTLY unhook WH_KEYBOARD_LL.
// The callback is handed to this persistent worker thread instead. The worker is
// owned for the whole KeyboardHook lifetime: spawned in Start(), then
// request_stop()+joined deterministically in Stop() (and therefore ~KeyboardHook)
// on the main thread, so it can never outlive the hook object (same
// deterministic-lifetime rule the MouseHook delayed jobs follow - no detach).

void KeyboardHook::StartAsyncWorker() {
    bool expected = false;
    if (!double_ctrl_c_worker_live_.compare_exchange_strong(expected, true)) {
        return; // already live
    }
    double_ctrl_c_worker_ = std::jthread([this](std::stop_token st) {
        DoubleCtrlCWorkerLoop(st);
    });
    // Input P0-1 (v0.10.5): the hotkey side-effects worker spawns (and joins)
    // under the same lifecycle as the REQ-R06 worker above.
    bool fx_expected = false;
    if (hotkey_fx_worker_live_.compare_exchange_strong(fx_expected, true)) {
        hotkey_fx_worker_ = std::jthread([this](std::stop_token st) {
            HotkeyFxWorkerLoop(st);
        });
    }
}

void KeyboardHook::StopAsyncWorker() {
    // Idempotent. Main-thread only (Start failure path, Stop(), destructor).
    if (double_ctrl_c_worker_.joinable()) {
        double_ctrl_c_pending_.store(false, std::memory_order_release); // drop queued event
        // Move-assignment from an empty jthread performs request_stop() + join()
        // on the current thread (std::jthread has no join()). This is the ONLY
        // join of the worker, and it runs on the main thread, never in a hook.
        // The join waits at most the worker loop's 50 ms cv backstop.
        double_ctrl_c_worker_ = std::jthread{};
    }
    double_ctrl_c_worker_live_.store(false, std::memory_order_release);
    // Input P0-1: drop every pending side effect and join the fx worker. The
    // worker waits with the C++20 stop-token overload
    // (hotkey_fx_cv_.wait(lk, st, pred)), whose stop callback NOTIFYs on
    // request_stop(), so the jthread move-assign join below always wakes the
    // worker and returns; the notify_all here is the belt-and-braces twin of
    // that guarantee (the queue is drained under the same mutex either way).
    {
        std::lock_guard<std::mutex> lk(hotkey_fx_mutex_);
        if (!hotkey_fx_queue_.empty()) {
            tray_sync_dirty_.store(true, std::memory_order_release);
        }
        hotkey_fx_queue_.clear();
        hotkey_fx_cv_.notify_all();
    }
    if (hotkey_fx_worker_.joinable()) {
        hotkey_fx_worker_ = std::jthread{};
    }
    hotkey_fx_worker_live_.store(false, std::memory_order_release);
}

// ---- Input P0-1 (v0.10.5): hotkey side-effects worker ----------------------
//
// SetActive()/ToggleAutoSend() used to run config_.SaveToFile() (synchronous
// disk I/O: CreateFileW + WriteFile + FlushFileBuffers + MoveFileExW) and
// tray_.UpdateStatus() (before 261209_0001 it made a synchronous
// Shell_NotifyIconW RPC into explorer.exe)
// directly inside LowLevelKeyboardProc. Either can stall for hundreds of
// milliseconds under antivirus scanning or a busy shell, and Windows silently
// unhooks any WH_KEYBOARD_LL callback that outlives LowLevelHooksTimeout
// (~300 ms). The bodies below queue on this persistent worker; the hook
// callback only flips the in-memory atomic state (is_active_ /
// config_.auto_send) and returns in microseconds. Dispatch discipline is the
// REQ-R06 one: the hook thread never takes a lock the worker holds across a
// body, never sleeps, never joins.

void KeyboardHook::HotkeyFxWorkerLoop(std::stop_token st) {
    std::unique_lock<std::mutex> lk(hotkey_fx_mutex_);
    while (true) {
        // Input P0-1 round 2 (v0.10.5): the C++20 stop-token wait overload
        // registers a stop callback that NOTIFYs this cv on request_stop(), so
        // the StopAsyncWorker() jthread move-assign join always wakes the
        // worker. The plain predicate overload used before NEVER observes the
        // token (the predicate is only re-evaluated after a notify, and only
        // DispatchHotkeyFx notifies), so an idle worker parked here deadlocked
        // the join and hung KeyboardHook::Stop() forever.
        hotkey_fx_cv_.wait(lk, st, [&] {
            return !hotkey_fx_queue_.empty();
        });
        if (st.stop_requested()) {
            break; // StopAsyncWorker() already cleared the queue: drop and exit
        }
        // Pop the whole batch and run it with the mutex UNLOCKED: a body can
        // take the config lock, call Shell_NotifyIconW, and play a sound -
        // none of that may hold this queue mutex against a hook-thread push.
        std::deque<std::function<void()>> batch;
        batch.swap(hotkey_fx_queue_);
        lk.unlock();
        for (auto& body : batch) {
            try {
                body();
            } catch (const std::exception& e) {
                DIAG_F("HOOK/HotkeyFxWorkerLoop/001: effect threw class=%s\n",
                       ExceptionClassToken(e));
            } catch (...) {
                DIAG_F("HOOK/HotkeyFxWorkerLoop/002: effect threw unknown exception\n");
            }
        }
        lk.lock();
    }
}

void KeyboardHook::DispatchHotkeyFx(std::function<void()> body) {
    if (!hotkey_fx_worker_live_.load(std::memory_order_acquire)) {
        if (running_.load(std::memory_order_acquire)) {
            DIAG_F("HOOK/DispatchHotkeyFx/001: fx worker not live while hook running; effect dropped\n");
        }
        return;
    }
    // F-10 (fix-list round 1): there is deliberately NO inline fallback. The
    // old code claimed a spawn-failure fallback that ran the effect on the
    // caller; that state is unreachable - StartAsyncWorker() CASes
    // hotkey_fx_worker_live_ true BEFORE the jthread spawn, and every
    // dispatching caller (hook thread, GUI thread) only exists after Start()
    // returned, so "worker not live while running" can never be observed. A
    // genuine spawn failure (jthread ctor throw) unwinds Start() instead,
    // after which dispatches queue into a worker that will never run -
    // catastrophic-resource-exhaustion semantics, with the process already
    // going down together with Start's caller. While the hook is not running
    // (pre-Start / post-Stop) effects are DROPPED, with the diag line below
    // if the impossible running-but-not-live state is ever seen. Nothing is
    // ever executed inline: that is the P0-1 rule (no SaveToFile disk I/O,
    // no Shell_NotifyIconW on the hook thread).
    // Non-blocking: one short mutex section (the worker never holds it
    // across a body) + notify_one. The deque is unbounded in theory; in
    // practice a human hotkey press rate can queue only a handful of
    // one-shot effects between worker pops.
    {
        std::lock_guard<std::mutex> lk(hotkey_fx_mutex_);
        hotkey_fx_queue_.push_back(std::move(body));
    }
    hotkey_fx_cv_.notify_one();
}

void KeyboardHook::DispatchActiveObserver(std::function<void()> body) {
    if (hotkey_fx_worker_live_.load(std::memory_order_acquire)) {
        DispatchHotkeyFx(std::move(body));
        return;
    }
    if (std::this_thread::get_id() == owner_thread_id_) {
        body();
    }
}

void KeyboardHook::SyncTrayStatus() {
    const AppConfig::Snapshot snap = config_.GetSnapshot();
    tray_.UpdateStatus(
        EffectiveActive(),
        {},
        snap.type_source_language,
        snap.type_target_language,
        snap.drag_source_language,
        snap.drag_target_language,
        snap.auto_send,
        snap.sound_enabled,
        badge_.IsVisible()
    );
}

void KeyboardHook::PublishEffectiveState() {
    badge_.SetEffectiveActive(EffectiveActive());
    SyncTrayStatus();
}

void KeyboardHook::DoubleCtrlCWorkerLoop(std::stop_token st) {
    std::unique_lock<std::mutex> lk(double_ctrl_c_mutex_);
    while (true) {
        // wait_for (not wait): DispatchDoubleCtrlC() posts its event and calls
        // notify_one() WITHOUT holding double_ctrl_c_mutex_ - the hook thread
        // must never take a lock that the worker could be holding across a
        // multi-second translation. Lock-free notifies can theoretically be
        // lost between the worker's predicate check and its registration to
        // sleep, so the 50 ms timeout is the backstop that bounds the worst
        // case. A 50 ms extra delay before an LLM translation the user already
        // waits 1-2 s for is imperceptible; blocking the hook thread instead
        // would get WH_KEYBOARD_LL removed by the OS.
        double_ctrl_c_cv_.wait_for(lk, std::chrono::milliseconds(50), [this, &st]() {
            return double_ctrl_c_pending_.load(std::memory_order_acquire) || st.stop_requested();
        });
        if (st.stop_requested()) {
            break;
        }
        // exchange() consumes the slot; `continue` on a spurious wake keeps the
        // worker idle without ever clearing a busy flag a dispatch just set.
        if (!double_ctrl_c_pending_.exchange(false, std::memory_order_acq_rel)) {
            continue;
        }
        lk.unlock(); // mutex NEVER held across the callback (hook stays free)
        RunDoubleCtrlCBody();
        lk.lock();
        // Re-arm check BEFORE clearing busy: a double-Ctrl+C that arrived while
        // this body ran set pending again (accepted, because pending was false
        // for the whole body) - busy must stay true across the queued re-run.
        if (!double_ctrl_c_pending_.load(std::memory_order_acquire)) {
            double_ctrl_c_busy_.store(false, std::memory_order_release);
        }
    }
    // Exit path: a stop requested while pending/running must still clear the
    // busy flag so IsDoubleCtrlCBusy() reports honestly after Stop() joins.
    double_ctrl_c_busy_.store(false, std::memory_order_release);
}

void KeyboardHook::DispatchDoubleCtrlC() {
    KeyboardHook* self = s_instance;
    if (!self) {
        return;
    }
    if (!self->double_ctrl_c_worker_live_.load(std::memory_order_acquire)) {
        DIAG_F("HOOK/DispatchDoubleCtrlC/002: worker not live (Start() failed?), event dropped\n");
        return;
    }
    DIAG_LOG("PIPELINE", "double_ctrl_c detected -> dispatched to async worker");
    // REQ-R06 non-blocking handoff, ZERO locks on the hook thread:
    //   - one acquire load (worker live)
    //   - one acq_rel exchange on the single-slot pending flag (~20 ns; if an
    //     event is already queued the new one coalesces into it - a double
    //     Ctrl+C pressed twice while a translation runs must not queue a second)
    //   - one release store (busy) + notify_one() WITHOUT the mutex (see the
    //     worker loop: the 50 ms cv backstop bounds a theoretically lost notify)
    // No Sleep, no join, no blocking lock, no allocation.
    const bool already_queued = self->double_ctrl_c_pending_.exchange(true, std::memory_order_acq_rel);
    self->double_ctrl_c_busy_.store(true, std::memory_order_release);
    if (!already_queued) {
        self->double_ctrl_c_cv_.notify_one();
    }
}

void KeyboardHook::RunDoubleCtrlCBody() {
    // Runs on double_ctrl_c_worker_ ONLY (see SetDoubleCtrlCCallback contract).
    if (!double_ctrl_c_cb_) {
        return;
    }
    try {
        double_ctrl_c_cb_();
    } catch (const std::exception& e) {
        DIAG_F("HOOK/RunDoubleCtrlCBody/001: callback threw class=%s\n",
               ExceptionClassToken(e));
    } catch (...) {
        DIAG_F("HOOK/RunDoubleCtrlCBody/002: callback threw unknown exception\n");
    }
}

bool KeyboardHook::Start() {
    const bool cold_start = !desired_running_.exchange(true, std::memory_order_release);
    if (cold_start) toggle_repeat_filter_.Reset();
    max_callback_us_.store(0, std::memory_order_relaxed);
    if (running_.exchange(true)) {
        PublishEffectiveState();
        return true;
    }

    // Compile the toggle hotkey once, before the hook proc can run (config
    // fields are startup-written/read-only after, see config.hpp I4 notes).
    toggle_spec_ = ResolvedToggleHotkey();
    // REQ-022 (Phase 6): same one-time compile for the language-cycle and
    // auto-send-toggle combos; read-only inside LowLevelKeyboardProc after this.
    lang_spec_ = ResolvedLangHotkey();
    mode_spec_ = ResolvedModeHotkey();
    // V10F (L4-C, session 261122_0002 P2-D): same one-time compile for the
    // explicit selection-translate combo (read-only in the hook proc after
    // this; the pure resolver falls back to kDefaultSelectionHotkey).
    selection_spec_ = ResolveSelectionFromConfig(config_.hotkey_selection_translate);

    // REQ-022: drag_hotkey is a gesture-pattern selector, not a ParseHotkey combo
    // (plan §2.3). Only "double_ctrl_c" is supported; anything else falls back to
    // the historical double-Ctrl+C behavior with a one-time DIAG warning. The
    // detection state machine itself is intentionally untouched (C1/F-07).
    {
        std::string v = config_.drag_hotkey;
        for (char& c : v) {
            c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        }
        if (v != "double_ctrl_c") {
            DIAG_F("HOOK/Config/001: unsupported drag_hotkey '%s' -> using double_ctrl_c\n",
                   config_.drag_hotkey.c_str());
        }
    }

    // REQ-R06: the async worker must exist before the hook proc can dispatch.
    StartAsyncWorker();

    if (hReadyEvent_) {
        ::ResetEvent(hReadyEvent_);
    }
    // R1-14 (code review mimoflash F-05): clear the late-install quit request
    // (left set by a previous timed-out Start) and the published handle, so the
    // handshake below observes THIS attempt only.
    quit_requested_.store(false, std::memory_order_release);
    hHook_.store(nullptr, std::memory_order_release);

    // 261227 P2-04: the in-place cycle ack event must exist BEFORE the pump
    // thread spawns (the pump's ReinstallWndProc SetEvents it); created once
    // per object lifetime, closed in StopForReinstall().
    if (!reinstall_ack_event_.load(std::memory_order_acquire)) {
        reinstall_ack_event_.store(
            ::CreateEventW(nullptr, /*manual*/ TRUE, /*nonsignaled*/ FALSE, nullptr),
            std::memory_order_release);
    }

    thread_ = std::thread(&KeyboardHook::HookThreadProc, this);

    // R1-14: bounded install handshake. It joins the pump on every non-installed
    // outcome and takes a late install down via quit_requested_ + WM_QUIT, so
    // there is no unbounded join and no leaked hook.
    const HookInstallOutcome install =
        FinishLowLevelHookStart(hReadyEvent_, hHook_, hook_thread_id_, quit_requested_, thread_);
    if (install == HookInstallOutcome::kInstalled) {
        badge_.SetEffectiveActive(EffectiveActive());
        if (tray_sync_dirty_.exchange(false, std::memory_order_acq_rel)) {
            DispatchHotkeyFx([this] { SyncTrayStatus(); });
        } else {
            SyncTrayStatus();
        }
        return true;
    }

    if (install == HookInstallOutcome::kReadyTimeout) {
        DIAG_F("HOOK/Start/001: hook install exceeded the %lu ms ready window; pump stood down "
               "(R1-14: startup continues, no leaked hook)\n",
               static_cast<unsigned long>(kHookReadyWaitMs));
    }
    // Tear the async worker back down so the object stays in a clean,
    // restartable state (the handshake already joined the pump).
    StopAsyncWorker();
    running_.store(false);
    PublishEffectiveState();
    return false;
}

void KeyboardHook::StopForReinstall() {
    // 261227 P2-04: close the in-place cycle ack event on every teardown exit
    // (Start() recreates it before the next spawn). Kept with the worker
    // teardown so Reinstall() = StopForReinstall()+Start() can never strand it.
    auto close_ack_event = [this]() {
        if (HANDLE ack = reinstall_ack_event_.exchange(nullptr, std::memory_order_acq_rel)) {
            ::CloseHandle(ack);
        }
    };
    if (!running_.exchange(false)) {
        StopAsyncWorker();
        close_ack_event();
        return;
    }

    const DWORD hook_tid = hook_thread_id_.load(std::memory_order_acquire);
    if (hook_tid != 0) {
        ::PostThreadMessageW(hook_tid, WM_QUIT, 0, 0);
    }

    if (thread_.joinable()) {
        thread_.join();
    }

    StopAsyncWorker();
    close_ack_event();
}

// 261227 P2-04 (audit P2-04, implementation half): see the declaration in
// hook.hpp for the full contract. Post + bounded ack wait only; every failure
// path is fail-soft and reports the current health state.
bool KeyboardHook::ReinstallHookOnly() {
    if (!desired_running_.load(std::memory_order_acquire) ||
        !running_.load(std::memory_order_acquire)) {
        return IsHealthy(); // stopped hook: nothing to cycle, report as-is
    }
    const HWND hwnd = reinstall_hwnd_.load(std::memory_order_acquire);
    HANDLE ack = reinstall_ack_event_.load(std::memory_order_acquire);
    if (!hwnd || !::IsWindow(hwnd)) {
        return IsHealthy(); // pump mid-start/mid-stop
    }
    if (ack) {
        ::ResetEvent(ack);
    }
    // Scalar (0,0) post - SEC-ADJ/SEC-B5: no raw pointers cross in WPARAM/LPARAM.
    if (!::PostMessageW(hwnd, ReinstallCycleMessage(), 0, 0)) {
        return IsHealthy(); // pump gone between the IsWindow check and the post
    }
    if (ack) {
        // Bounded: the cycle is two hook API calls on the pump thread; a
        // timeout means a starved/dying pump, and the next watchdog tick
        // retries. Never an unbounded wait on the GUI thread.
        // 261228 P2 #2: a failed wait is reported as unhealthy instead of
        // being discarded.
        const DWORD wr = ::WaitForSingleObject(ack, kHookReinstallCycleAckWaitMs);
        if (wr != WAIT_OBJECT_0) {
            DIAG_F("HOOK/ReinstallOnly/002: in-place cycle ack wait failed (wr=%lu)\n",
                   static_cast<unsigned long>(wr));
            return false;
        }
    }
    return IsHealthy(); // the new health state after the in-place cycle
}

void KeyboardHook::Stop() {
    desired_running_.store(false, std::memory_order_release);
    StopForReinstall();
    PublishEffectiveState();
}

// ---- REQ-R08 (audit §3.2): pure, unit-testable hotkey parsing ----

namespace {

// Trim ASCII whitespace and lowercase one in-place token.
void NormalizeToken(std::string& s) {
    size_t b = 0;
    size_t e = s.size();
    while (b < e && std::isspace(static_cast<unsigned char>(s[b]))) ++b;
    while (e > b && std::isspace(static_cast<unsigned char>(s[e - 1]))) --e;
    s = s.substr(b, e - b);
    for (char& c : s) {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
}

// Maps a normalized key token to a virtual key code, 0 when unknown.
UINT VkFromKeyToken(const std::string& tok) {
    if (tok.empty()) return 0;

    // f1..f24: token starts with 'f' followed by only digits.
    if (tok[0] == 'f' && tok.size() >= 2) {
        int n = 0;
        for (size_t i = 1; i < tok.size(); ++i) {
            if (!std::isdigit(static_cast<unsigned char>(tok[i]))) return 0;
            n = n * 10 + (tok[i] - '0');
        }
        if (n >= 1 && n <= 24) return VK_F1 + static_cast<UINT>(n - 1);
        return 0; // f0, f25+ are not function keys
    }

    if (tok == "enter" || tok == "return") return VK_RETURN;
    if (tok == "esc" || tok == "escape") return VK_ESCAPE;
    if (tok == "tab") return VK_TAB;
    if (tok == "space") return VK_SPACE;
    if (tok == "insert" || tok == "ins") return VK_INSERT;
    if (tok == "delete" || tok == "del") return VK_DELETE;
    if (tok == "home") return VK_HOME;
    if (tok == "end") return VK_END;
    if (tok == "pgup" || tok == "prior") return VK_PRIOR;
    if (tok == "pgdn" || tok == "next") return VK_NEXT;
    if (tok == "up") return VK_UP;
    if (tok == "down") return VK_DOWN;
    if (tok == "left") return VK_LEFT;
    if (tok == "right") return VK_RIGHT;

    if (tok.size() == 1) {
        const char c = tok[0];
        if (c >= 'a' && c <= 'z') return static_cast<UINT>('A' + (c - 'a'));
        if (c >= '0' && c <= '9') return static_cast<UINT>(c);
    }
    return 0;
}

// Reverse of VkFromKeyToken: the canonical token ParseHotkey accepts for a
// virtual key, "" when the key is outside the config vocabulary (in which case
// no valid spec could ever have been parsed from a config string).
std::wstring KeyTokenFromVk(UINT vk) {
    if (vk >= VK_F1 && vk <= VK_F24) {
        return L"F" + std::to_wstring(vk - VK_F1 + 1);
    }
    switch (vk) {
        case VK_RETURN: return L"Enter";
        case VK_ESCAPE: return L"Esc";
        case VK_TAB: return L"Tab";
        case VK_SPACE: return L"Space";
        case VK_INSERT: return L"Insert";
        case VK_DELETE: return L"Delete";
        case VK_HOME: return L"Home";
        case VK_END: return L"End";
        case VK_PRIOR: return L"PgUp";
        case VK_NEXT: return L"PgDn";
        case VK_UP: return L"Up";
        case VK_DOWN: return L"Down";
        case VK_LEFT: return L"Left";
        case VK_RIGHT: return L"Right";
        default: break;
    }
    if ((vk >= 'A' && vk <= 'Z') || (vk >= '0' && vk <= '9')) {
        return std::wstring(1, static_cast<wchar_t>(vk));
    }
    return std::wstring();
}

} // namespace

// W5 (R1-22): display form of a compiled combo. One definition shared by the
// cursor bubble (main.cpp) and the unit tests, so the label can never drift
// from the combo the hook actually swallows.
std::wstring KeyboardHook::HotkeySpecToDisplayString(const HotkeySpec& spec) {
    if (!spec.valid || spec.vk == 0) {
        return std::wstring();
    }
    const std::wstring key = KeyTokenFromVk(spec.vk);
    if (key.empty()) {
        return std::wstring(); // not expressible in the config vocabulary
    }
    std::wstring out;
    if (spec.ctrl) out += L"Ctrl+";
    if (spec.shift) out += L"Shift+";
    if (spec.alt) out += L"Alt+";
    if (spec.win) out += L"Win+";
    out += key;
    return out;
}

KeyboardHook::HotkeySpec KeyboardHook::ParseHotkey(std::string_view spec) {
    HotkeySpec out;
    bool vk_seen = false;

    size_t start = 0;
    while (start <= spec.size()) {
        const size_t plus = spec.find('+', start);
        std::string tok(spec.substr(start, plus == std::string_view::npos ? std::string_view::npos : plus - start));
        NormalizeToken(tok);

        if (tok.empty()) {
            // Empty token ("Win+", "Ctrl++", trailing '+'): invalid syntax.
            return HotkeySpec{};
        }

        if (tok == "ctrl" || tok == "control") {
            out.ctrl = true;
        } else if (tok == "shift") {
            out.shift = true;
        } else if (tok == "alt" || tok == "menu" || tok == "option") {
            out.alt = true;
        } else if (tok == "win" || tok == "windows" || tok == "super") {
            out.win = true;
        } else {
            const UINT vk = VkFromKeyToken(tok);
            if (vk == 0 || vk_seen) {
                // Unknown key token, or a second main key ("Ctrl+Alt+F9+Enter").
                return HotkeySpec{};
            }
            out.vk = vk;
            vk_seen = true;
        }

        if (plus == std::string_view::npos) {
            break;
        }
        start = plus + 1;
    }

    out.valid = vk_seen;
    return out;
}

KeyboardHook::HotkeySpec KeyboardHook::ResolvedToggleHotkey() const {
    // Delegates to the shared pure seam (hook.hpp) so Start() and the unit
    // tests assert on ONE definition of the legacy-"F9"->Win+F9 migration.
    return ResolveToggleFromConfig(config_.hotkey_toggle);
}

KeyboardHook::HotkeySpec KeyboardHook::ResolvedLangHotkey() const {
    // REQ-022: same shared pure seam as the toggle (C1/C3 fallback pinned there).
    return ResolveLangFromConfig(config_.hotkey_lang);
}

KeyboardHook::HotkeySpec KeyboardHook::ResolvedModeHotkey() const {
    // REQ-022: same shared pure seam as the toggle (C1/C3 fallback pinned there).
    return ResolveModeFromConfig(config_.hotkey_mode);
}

void KeyboardHook::SetActive(bool active) {
    if (is_active_.exchange(active) != active) {
        DIAG_LOG("STATE", "active %d -> %d (badge/tray/sound/observers refresh)",
                 active ? 0 : 1, active ? 1 : 0);
        badge_.SetEffectiveActive(EffectiveActive());
        // Input P0-1 (v0.10.5): the config snapshot (mutex), the tray refresh
        // (synchronous Shell_NotifyIconW RPC into explorer.exe) and the toggle
        // chime move to the hotkey-effects worker - none of them may run inside
        // LowLevelKeyboardProc, or a busy shell / slow flush past
        // LowLevelHooksTimeout silently removes WH_KEYBOARD_LL. The in-memory
        // state (is_active_ above, config_.auto_send in ToggleAutoSend) flips
        // synchronously, so every reader sees the new value immediately; the
        // observers callback stays synchronous too (main.cpp drives
        // mouse_hook.SetEnabled from it, and the R07 contract requires the
        // sync edge to land before SetActive returns).
        DispatchHotkeyFx([this, active] {
            const bool latest_active = EffectiveActive();
            // I4: this runs on the fx worker; read shared fields via a locked
            // snapshot instead of touching std::string members unsynchronized.
            // Phase 3 Batch 2 (plan §2.4): the tray tip displays the TYPE pair.
            // REQ-025: drag pair passed through (drives the 번역툴팁 submenu
            // check marks only; the tip keeps the type pair).
            const AppConfig::Snapshot snap = config_.GetSnapshot();
            // REQ-056: the hook paths refresh only RUNTIME state — the Engine
            // submenu's config-derived check index + user-model stem are derived
            // at open by main.cpp's resolver (single authority), not pushed here.
            // R2-5 (FIX-B2): same rule for the tip's ENGINE segment. The persisted
            // engine_type token ("auto"/"local"/"user_gguf") cannot name the model
            // actually serving, so an empty view preserves the GUI-resolved stem
            // refresh_tray() pushed from engine.GetActiveEngineName().
            tray_.UpdateStatus(
                latest_active,
                std::string_view{},
                snap.type_source_language,
                snap.type_target_language,
                snap.drag_source_language,
                snap.drag_target_language,
                snap.auto_send,
                snap.sound_enabled,
                badge_.IsVisible()
                // REQ-054/REQ-056 history: this call used to carry an explicit
                // empty user-model stem (wiping the tray's cached entry until
                // REQ-054 made it optional) and then a TrayPreferredEngineIndex
                // check index (wrong formula until REQ-054's helper); REQ-056
                // removed both from UpdateStatus entirely — the menu derives at
                // open, so no hook-thread push can go stale.
            );
            // REQ-R08 visual feedback: the floating badge above IS the visual
            // state indicator (green=active/gray=disabled, and it renders even
            // when the tray tooltip is not hovered), plus the audible chime below.
            if (active) {
                PlayToggleOn();
            } else {
                PlayToggleOff();
            }
        });
        // REQ-R07: single choke point for external state observers. Fires on
        // EVERY real change, including the F9/Win+F9 path inside the hook, so
        // main.cpp keeps mouse_hook.SetEnabled() 1:1 in sync with is_active_.
        if (active_change_cb_) {
            active_change_cb_(active);
        }
    }
}

void KeyboardHook::ToggleActive() {
    SetActive(!is_active_.load());
}

void KeyboardHook::CycleTargetLanguage() {
    DIAG_LOG("HOTKEY", "Ctrl+F9 language cycle requested");
    // R6 Phase 1 (B3, plan §2.3): when main.cpp wired the coordinator seam,
    // the ENTIRE cycle (next-target computation + locked persist + badge/tray/
    // tooltip refresh) runs on the GUI thread through the single
    // ApplyLanguageChange authority, like every other surface. This hook-
    // thread path only posts a non-blocking request. The inline implementation
    // below stays as the standalone/unit-test fallback when unwired.
    if (lang_cycle_cb_) {
        lang_cycle_cb_();
        return;
    }
    // Phase 3 Batch 2 (plan §3-Batch2-3, §5 item 4; Batch 1 handoff): the
    // unwired fallback must cycle the TYPE pair, not the legacy
    // target_language (AppConfig::CycleLanguage stays legacy-only for
    // backward compat). Implemented on the SetTypeLanguages seam (the plan's
    // sanctioned alternative to adding CycleTypeLanguage to config -
    // config.cpp is a Batch 1 file, off-limits in this batch): compute the
    // next target with the SAME pure helper the coordinator uses, then commit
    // the pair atomically under mutex_ and persist (CycleLanguage's locked-
    // mutator + SaveToFile pattern).
    const AppConfig::Snapshot snap_pre = config_.GetSnapshot(); // I4: hook-thread read
    // Namespace-qualified: inside this member, unqualified lookup would find
    // KeyboardHook::CycleTargetLanguage() (this very method) and hide the pure
    // free function emebalachat::CycleTargetLanguage.
    // 261116_0003 P8b: same ACTIVE-engine cycle as the GUI coordinator
    // (main.cpp ApplyLanguageChange), derived with the tray-menu idiom
    // (tray.hpp, visible through hook.hpp): under "auto" that is the Google
    // view. The standalone fallback must cycle the same view the menus render,
    // not the full 89-target registry. Pinned by TestP8bCtrlF9CycleWiring.
    const emebalachat::LanguageEngine cycle_engine =
        emebalachat::TrayLanguageEngineFor(
            emebalachat::TrayPreferredEngineIndex(snap_pre.engine_type));
    const std::string next_tgt =
        emebalachat::CycleTargetLanguage(snap_pre.type_target_language,
                                         cycle_engine);
    // Shape-only: the engine enum value, never the target string.
    DIAG_LOG("HOTKEY", "Ctrl+F9 cycle engine=%u (unwired fallback)",
             static_cast<unsigned>(cycle_engine));
    config_.SetTypeLanguages(snap_pre.type_source_language, next_tgt); // I4: single locked write
    config_.SaveToFile(); // save takes the lock itself; never held across (non-recursive)
    const AppConfig::Snapshot snap = config_.GetSnapshot(); // authoritative post-write state
    // Badge and tray display the TYPE pair (plan §2.4). REQ-025: drag pair
    // mirrors the snapshot for the 번역툴팁 submenu check marks.
    badge_.SetLanguages(ToUtf16(snap.type_source_language), ToUtf16(snap.type_target_language));
    // REQ-056: runtime-state refresh only — the Engine submenu derives its
    // check index + user-model stem at open (main.cpp's resolver).
    // R2-5 (FIX-B2): empty engine view = keep the GUI-resolved display stem.
    tray_.UpdateStatus(
        EffectiveActive(),
        std::string_view{},
        snap.type_source_language,
        snap.type_target_language,
        snap.drag_source_language,
        snap.drag_target_language,
        snap.auto_send,
        snap.sound_enabled,
        badge_.IsVisible()
        // REQ-054/REQ-056: same contract as SetActive — engine-menu values
        // are derive-at-open now, nothing pushed from the hook thread.
    );
    PlayLangChange();
}

void KeyboardHook::ToggleAutoSend() {
    // I4: auto_send is std::atomic; this read-modify-write happens on the hook
    // thread while the worker thread reads it per task. Input P0-1 (v0.10.5):
    // ONLY the in-memory flip stays synchronous - the disk persist
    // (config_.SaveToFile: CreateFileW + FlushFileBuffers + MoveFileExW) and
    // the tray refresh (synchronous Shell_NotifyIconW) move to the fx worker,
    // so LowLevelKeyboardProc returns in microseconds.
    const bool next = !config_.auto_send.load(std::memory_order_relaxed);
    DIAG_LOG("STATE", "auto_send %d -> %d (Ctrl+Shift+Enter / toggle path)",
             !next ? 1 : 0, next ? 1 : 0);
    config_.auto_send.store(next, std::memory_order_relaxed);
    DispatchHotkeyFx([this, next] {
        config_.SaveToFile();
        const AppConfig::Snapshot snap = config_.GetSnapshot(); // I4: locked read
        // Phase 3 Batch 2 (plan §2.4): the tray tip displays the TYPE pair.
        // REQ-025: drag pair mirrors the snapshot for the 번역툴팁 submenu checks.
        // REQ-056: runtime-state refresh only — the Engine submenu derives its
        // check index + user-model stem at open (main.cpp's resolver).
        // R2-5 (FIX-B2): empty engine view = keep the GUI-resolved display stem.
        tray_.UpdateStatus(
            EffectiveActive(),
            std::string_view{},
            snap.type_source_language,
            snap.type_target_language,
            snap.drag_source_language,
            snap.drag_target_language,
            next,
            snap.sound_enabled,
            badge_.IsVisible()
            // REQ-054/REQ-056: same contract as SetActive — engine-menu values
            // are derive-at-open now, nothing pushed from the hook thread.
        );
        PlayModeChange();
    });
}

void KeyboardHook::HookThreadProc() {
    // C4 (session 260910_0007): body extracted verbatim to the shared
    // RunLowLevelHookPump (src/hook_thread.hpp) after a line-by-line
    // byte-comparison with MouseHook::HookThreadProc proved the two pumps
    // identical modulo hook id + callback. SetEvent-before-fail-check and the
    // WM_QUIT-terminated loop are documented invariants there. R1-15 (priority
    // boost) and R1-14 (late-install takeover) live in the shared pump, so both
    // hook threads inherit them from this one site.
    //
    // 261227 P2-04: wrap the shared pump with a message-only window (this
    // thread owns it). The pump loop hands every non-NULL-hwnd message to
    // DispatchMessageW, so a ReinstallHookOnly request posted to this window
    // runs the in-place HHOOK cycle on THIS thread - the thread the hook was
    // installed on, which is the only thread whose SetWindowsHookExW keeps the
    // callback's delivery context. Window is published before the pump starts
    // (requests posted early queue up and dispatch once the pump enters its
    // loop) and torn down after the pump returns.
    HINSTANCE hInst = ::GetModuleHandleW(nullptr);
    WNDCLASSW wc = {};
    wc.lpfnWndProc = &KeyboardHook::ReinstallWndProc;
    wc.hInstance = hInst;
    wc.lpszClassName = kReinstallWindowClassName;
    // A later pump thread reusing the still-registered class gets
    // ERROR_CLASS_ALREADY_EXISTS - that is the expected path, not a failure.
    ::RegisterClassW(&wc);
    const HWND reinstall_hwnd =
        ::CreateWindowExW(0, kReinstallWindowClassName, nullptr, 0,
                          0, 0, 0, 0, HWND_MESSAGE, nullptr, hInst, nullptr);
    reinstall_hwnd_.store(reinstall_hwnd, std::memory_order_release);
    RunLowLevelHookPump(WH_KEYBOARD_LL, KeyboardHook::LowLevelKeyboardProc,
                        hReadyEvent_, running_, hHook_, hook_thread_id_, quit_requested_);
    reinstall_hwnd_.store(nullptr, std::memory_order_release);
    if (reinstall_hwnd && ::IsWindow(reinstall_hwnd)) {
        ::DestroyWindow(reinstall_hwnd);
    }
}

// 261227 P2-04: pump-thread body of the in-place cycle. The exchange pattern
// mirrors the shared pump's exit unhook: whichever path takes a handle out of
// hHook_ owns its UnhookWindowsHookEx, so the two can never double-unhook even
// if WM_QUIT (StopForReinstall) lands in the same queue window.
void KeyboardHook::CycleHookHandleInPlace() {
    // 261227 FR-1 (R1 P3): publish the cycle span so IsHealthy() keeps the
    // pre-cycle answer while hHook_ is transiently null (two hook API calls).
    // Cleared only AFTER the fresh store, so a snapshot can never land between
    // the null handle and a cleared flag. Pump thread only - the scope is
    // bounded by the two calls below.
    cycle_in_flight_.store(true, std::memory_order_release);
    if (HHOOK old = hHook_.exchange(nullptr, std::memory_order_acq_rel)) {
        ::UnhookWindowsHookEx(old);
    }
    HHOOK fresh = ::SetWindowsHookExW(WH_KEYBOARD_LL, &KeyboardHook::LowLevelKeyboardProc,
                                      ::GetModuleHandleW(nullptr), 0);
    hHook_.store(fresh, std::memory_order_release);
    cycle_in_flight_.store(false, std::memory_order_release);
    if (!fresh) {
        // Rare (the original install succeeded in this process). Reported, not
        // retried here: hHook_ stays null so IsHealthy() is false and the next
        // watchdog tick's Reinstall() (full teardown+Start) heals it.
        DIAG_F("HOOK/ReinstallOnly/001: in-place SetWindowsHookExW failed (gle=%lu); "
               "hHook_ left null for the watchdog to heal\n",
               static_cast<unsigned long>(::GetLastError()));
    }
}

LRESULT CALLBACK KeyboardHook::ReinstallWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    // 261227 P2-04: runs on the hook pump thread via the shared pump's
    // DispatchMessageW. No hook-callback context, no SendMessage, no I/O: two
    // hook API calls plus the ack. Everything else falls through untouched.
    if (msg == ReinstallCycleMessage() && s_instance) {
        s_instance->CycleHookHandleInPlace();
        if (HANDLE ack = s_instance->reinstall_ack_event_.load(std::memory_order_acquire)) {
            ::SetEvent(ack);
        }
        return 0;
    }
    return ::DefWindowProcW(hwnd, msg, wParam, lParam);
}

LRESULT CALLBACK KeyboardHook::LowLevelKeyboardProc(int nCode, WPARAM wParam, LPARAM lParam) {
    if (nCode != HC_ACTION || !s_instance) {
        return ::CallNextHookEx(nullptr, nCode, wParam, lParam);
    }

    const auto* kbd = reinterpret_cast<const KBDLLHOOKSTRUCT*>(lParam);

    struct CallbackTimer {
        LARGE_INTEGER start{};
        std::atomic<uint64_t>& maximum;
        CallbackTimer(std::atomic<uint64_t>& max) : maximum(max) {
            ::QueryPerformanceCounter(&start);
        }
        ~CallbackTimer() {
            LARGE_INTEGER end{};
            ::QueryPerformanceCounter(&end);
            static const ULONGLONG frequency = [] {
                LARGE_INTEGER value{};
                ::QueryPerformanceFrequency(&value);
                return static_cast<ULONGLONG>(value.QuadPart);
            }();
            if (frequency == 0 || end.QuadPart < start.QuadPart) return;
            const uint64_t elapsed =
                static_cast<uint64_t>(end.QuadPart - start.QuadPart) * 1000000ULL / frequency;
            uint64_t observed = maximum.load(std::memory_order_relaxed);
            while (elapsed > observed &&
                   !maximum.compare_exchange_weak(observed, elapsed,
                       std::memory_order_relaxed)) {
            }
        }
    } callback_timer(s_instance->max_callback_us_);

    // Completely bypass all synthetic inputs generated by Emebalachat
    if (kbd->dwExtraInfo == EXTRA_INFO_MARKER) {
        return ::CallNextHookEx(nullptr, nCode, wParam, lParam);
    }

    // REQ-R08: after a Win+<combo> swallow, Explorer would otherwise open the
    // Start menu on the Win key release (the shell saw the Win press without
    // its normal key-up pair). Consume exactly one Win key-up after each
    // consumed Win combo. Input P1-2 (v0.10.5): the Win WM_KEYUP itself is
    // NEVER swallowed with return 1 anymore - the old swallow left the Win
    // modifier logically held down OS-wide (typing e/d/l triggered Explorer /
    // minimize-all / lock). The consumed flag now only arms the dummy Ctrl tap
    // that masks the Start menu; the physical key-up ALWAYS reaches the OS via
    // CallNextHookEx below, so win32k clears the Win pressed state.
    if (wParam == WM_KEYUP || wParam == WM_SYSKEYUP) {
        s_instance->toggle_repeat_filter_.OnKeyUp(kbd->vkCode, s_instance->toggle_spec_.vk);
        if (IsWinKey(kbd->vkCode)) {
            bool expected = true;
            if (s_instance->suppress_win_keyup_.compare_exchange_strong(
                    expected, false, std::memory_order_relaxed)) {
                InjectDummyCtrl();
            }
        }
        return ::CallNextHookEx(nullptr, nCode, wParam, lParam);
    }

    if (wParam == WM_KEYDOWN || wParam == WM_SYSKEYDOWN) {
        // ---- 261209_0001 U2 (owned picker keyboard authority, architect U2) ----
        // This block sits at keydown/syskeydown entry, BEFORE every translation
        // side effect: the IME mirror, the line-break/K tracking, the bound
        // hotkeys, the selection-replace path, the Ctrl+C/V gestures and BOTH
        // Enter branches. Two independent effects, one pure decision table
        // (language_palette::DecideOwnedPickerKeyAction):
        //
        // (1) Session generation. LanguagePickerSessionGeneration() moves on
        //     every picker open/close (including a mouse-only open/close that
        //     typed nothing). When it moved since the last keydown, retire the
        //     stale hook context — the IME composing mirror, the K/epoch/
        //     line-break block-slice state, the K anchor HWND and the
        //     double-Ctrl-C timer — so picker interaction can never pollute
        //     the translation state of the editor/console input that follows.
        //     Nothing else is reset: suppress_win_keyup_, the worker's
        //     pending/busy state, and the settings-hub/About Enter paths are
        //     untouched (they are not picker-owned).
        // (2) Owned-picker passthrough. Only while a picker is showing AND the
        //     foreground GA_ROOT window is THIS process's palette window does
        //     the key go to CallNextHookEx unchanged — Enter/IME/VK_PROCESSKEY/
        //     F9/Esc/Tab all reach the picker instead of changing translation
        //     state. A showing picker that is NOT foreground (another app, or
        //     our settings hub/console) keeps the ordinary translation path,
        //     so the exclusion never widens to "all input while any picker is
        //     open" or "all same-process windows".
        //
        // Thread contract: s_last_picker_generation is hook-thread-only (the
        // s_last_mirror_fg discipline); the generation itself is atomic; the
        // ownership probe reads window properties only (no SendMessage, no GUI
        // callback, no HWND-list lock, no content logging, no waits). When a
        // window cannot be identified the probe returns false and the normal
        // translation path runs (documented fail-open; see
        // language_search_palette.hpp).
        static uint64_t s_last_picker_generation = 0;
        const uint64_t picker_generation = LanguagePickerSessionGeneration();
        const bool picker_generation_changed =
            (picker_generation != s_last_picker_generation);
        if (picker_generation_changed) {
            s_last_picker_generation = picker_generation;
        }
        // Short-circuit: the Win32 ownership probe runs only while a picker is
        // actually showing, so a normal keystroke costs one atomic load.
        const bool picker_showing = LanguagePickerShowing();
        const bool owned_picker_foreground =
            picker_showing && LanguagePickerOwnsForegroundWindow();
        const language_palette::OwnedPickerKeyAction picker_action =
            language_palette::DecideOwnedPickerKeyAction(
                picker_generation_changed, picker_showing,
                owned_picker_foreground);
        if (picker_action.reset_translation_state) {
            s_instance->ime_composing_.store(false, std::memory_order_relaxed);
            // V10F FUP-07: epoch-bumped reset (see ResetShiftEnterKEpoched).
            ResetShiftEnterKEpoched(s_instance->shift_enter_k_,
                                    s_instance->k_epoch_,
                                    s_instance->line_break_);
            s_instance->k_anchor_hwnd_ = nullptr;
            s_instance->last_ctrl_c_time_ = 0;
            s_instance->toggle_repeat_filter_.Reset();
            DIAG_LOG("HOOK", "picker_session_reset generation=%llu",
                     static_cast<unsigned long long>(picker_generation));
        }
        if (picker_action.pass_through_to_picker) {
            return ::CallNextHookEx(nullptr, nCode, wParam, lParam);
        }

        // Input P1-6 (v0.10.5): a foreground HWND change retires the hook-local
        // IME composition mirror BEFORE the ImeMirrorNext update below can
        // re-arm it with this very key's vk (the new window's first jamo
        // arrives as VK_PROCESSKEY and must keep the mirror true for its own
        // session). A focus switch cancels or commits an open composition
        // without the keyboard hook ever seeing a composition-finalising key,
        // which used to leave the mirror stuck true and silently gate out the
        // next bare Enter in the new window. The hook thread is the only
        // writer/reader of this static (same single-thread discipline as
        // g_fg_cache).
        static HWND s_last_mirror_fg = nullptr;
        const HWND mirror_fg = ::GetForegroundWindow();
        if (mirror_fg != s_last_mirror_fg) {
            s_last_mirror_fg = mirror_fg;
            s_instance->ime_composing_.store(false, std::memory_order_relaxed);
            // V10F FUP-07: a window switch retires the K context too - bump
            // the epoch so a paste-count lambda still queued for the PREVIOUS
            // window drops its adjustment instead of leaking K across the
            // window boundary (the Ctrl+V / bare-Enter gates re-anchor the
            // counter itself; this is the invalidation half).
            s_instance->k_epoch_.fetch_add(1, std::memory_order_acq_rel);
        }

        // REQ-R17 (audit §5 latent item 5): O(1) hook-local IME mirror update
        // (pure ImeMirrorNext, no cross-thread calls). Must run BEFORE the
        // Enter branch reads the flag; VK_RETURN keeps the state so an Enter
        // pressed mid-composition sees the composing=true set by the jamo
        // keys that preceded it.
        s_instance->ime_composing_.store(
            ImeMirrorNext(s_instance->ime_composing_.load(std::memory_order_relaxed),
                          kbd->vkCode),
            std::memory_order_relaxed);

        bool ctrl = (::GetAsyncKeyState(VK_CONTROL) & 0x8000) != 0;
        bool shift = (::GetAsyncKeyState(VK_SHIFT) & 0x8000) != 0;
        bool alt = (::GetAsyncKeyState(VK_MENU) & 0x8000) != 0;
        bool win = ((::GetAsyncKeyState(VK_LWIN) & 0x8000) != 0) || ((::GetAsyncKeyState(VK_RWIN) & 0x8000) != 0);

        // ---- v0.10.7 E1/E2 (session 261111_0001): line-break accounting ----
        // (1) Re-sync the tracker's K with the shared atomic: the Ctrl+V fx
        //     worker may have added the pasted block's newline count since
        //     the last keystroke, and the tracker must not clobber it.
        // (2) Account THIS keydown for the per-current-line input counter
        //     (text keys only; the Enter arms reset it through the tracker's
        //     own methods below). O(1), allocation-free, hook-thread-only.
        s_instance->line_break_.k =
            s_instance->shift_enter_k_.load(std::memory_order_relaxed);
        if (IsTextProducingKey(kbd->vkCode, ctrl, alt, win)) {
            s_instance->line_break_.OnTextInput();
        }

        // ---- 260905 diagnostics; REQ-003 gating (session 260909) ----
        // EVERY real (non-synthetic) keydown is recorded: vk, scan, modifier
        // states, the IME-composing flag, and the target foreground window
        // class + handle (cached ~200 ms, see RefreshForegroundWindowInfo).
        // Enqueue-only: this whole block formats a string and hands it to the
        // diag queue; file I/O happens on the logger's own thread.
        // vk==VK_PROCESSKEY (IME-intercepted key) is marked ime=1 and carries
        // char '?'. The typed CHARACTER and the window TITLE are user content
        // (Gmail/Discord tab titles proved PII in real user logs) and are
        // recorded ONLY when diag_log_content is enabled (default off; see
        // diag::ContentLoggingEnabled). With the gate off the line keeps its
        // shape-only fields and the KeyChar ToUnicodeEx call is skipped
        // entirely (also removes that residual hook-latency vector).
        // ---- 261227 P0-01: the whole per-keystroke diagnostic block runs only
        // while the diagnostic logger is enabled. Pre-fix it executed on EVERY
        // real keydown system-wide: two heap-allocated UTF-8 std::strings plus
        // the foreground-window cache refresh per keystroke, even with
        // diagnostics off (the audit's per-keystroke allocation cost), and the
        // refresh path could reach ::GetWindowTextW. DIAG_LOG/DIAG_F are
        // already runtime-gated internally, so wrapping changes nothing while
        // enabled; while disabled the hook callback now does zero diagnostic
        // work at all.
        if (diag::IsEnabled()) {
            std::string fg_title;
            std::string fg_cls;
            const HWND fg = RefreshForegroundWindowInfo(fg_title, fg_cls);
            const bool ime_key = (kbd->vkCode == VK_PROCESSKEY);
            const bool composing = s_instance->ime_composing_.load(std::memory_order_relaxed);
            if (diag::ContentLoggingEnabled()) {
                const char ch = ime_key ? 0 : KeyChar(kbd->vkCode, kbd->scanCode, ctrl, shift, alt);
                char chtok[8];
                KeyCharToken(ch, chtok);
                DIAG_LOG("KEY", "vk=0x%02X scan=0x%02X %s%s%s%s char=%s ime=%d composing=%d fg=%p class=%s title=%s",
                         kbd->vkCode, kbd->scanCode,
                         shift ? "S" : "-", ctrl ? "C" : "-", alt ? "A" : "-", win ? "W" : "-",
                         chtok, ime_key ? 1 : 0, composing ? 1 : 0,
                         reinterpret_cast<void*>(fg), fg_cls.c_str(), fg_title.c_str());
            } else {
                DIAG_LOG("KEY", "vk=0x%02X scan=0x%02X %s%s%s%s ime=%d composing=%d fg=%p class=%s",
                         kbd->vkCode, kbd->scanCode,
                         shift ? "S" : "-", ctrl ? "C" : "-", alt ? "A" : "-", win ? "W" : "-",
                         ime_key ? 1 : 0, composing ? 1 : 0,
                         reinterpret_cast<void*>(fg), fg_cls.c_str());
            }
        }

        // B5 (session 260910_0007): the three bound combos - REQ-R08 toggle
        // (default F9), REQ-022 language-cycle (default Ctrl+F9) and
        // auto-send-toggle (default Ctrl+Shift+Enter), all compiled ONCE in
        // Start() - are matched here as ONE ordered table before the blanket
        // Alt/Win passthrough below, so Alt/Win-bearing combos can still fire
        // (plan §2.4). Row order IS the intentional conflict priority
        // toggle > lang > mode: a keydown matching several rows is consumed by
        // the EARLIER row only (first-match-wins == the old three-if
        // short-circuit chain, pinned headlessly by
        // TestBoundHotkeyDispatchOrder). Every row still swallows ONLY when the
        // FULL modifier set matches its spec exactly (HotkeyMatches, REQ-R08),
        // so bare F9 stays a passthrough for VS/Excel (audit §3.2), the lang
        // default reproduces the historical VK_F9 + ctrl && !shift branch 1:1
        // (C1), and the mode default the old `ctrl && shift` VK_RETURN branch
        // (C1). Non-Enter mode combos (e.g. Ctrl+F10) keep firing
        // independently of the VK_RETURN branch below (plan §2.4).
        const HotkeySpec* const bound_hotkeys[] = {
            &s_instance->toggle_spec_, // row 0: -> ToggleActive()
            &s_instance->lang_spec_,   // row 1: -> CycleTargetLanguage()
            &s_instance->mode_spec_,   // row 2: -> ToggleAutoSend()
        };
        static_assert(sizeof(bound_hotkeys) / sizeof(bound_hotkeys[0]) == 3,
                      "B5 dispatch table = toggle, lang, mode rows in priority order");
        const HotkeyAction resolved_action = ResolveBoundHotkeyAction(
            bound_hotkeys, 3, kbd->vkCode, ctrl, shift, alt, win);
        // 261230 (account differentiation): a CLOSED feature gate (flag ON +
        // guest) must not consume a bound combo — the keydown falls through
        // exactly as if no row matched, so F9/Ctrl+F9/Ctrl+Shift+Enter keep
        // their normal meaning in other apps and no action runs. The gate
        // read is skipped entirely when no row matched (no mutex on the
        // ordinary keystroke path).
        const HotkeyAction hotkey_action =
            (resolved_action != HotkeyAction::None &&
             !emebalachat::account::AccountManager::Instance()
                  .FeaturesGateOpen())
                ? HotkeyAction::None
                : resolved_action;
        const bool toggle_edge = s_instance->toggle_repeat_filter_.OnKeyDown(
            hotkey_action == HotkeyAction::Toggle);
        if (hotkey_action == HotkeyAction::Toggle && !toggle_edge) {
            if (win) {
                s_instance->suppress_win_keyup_.store(true, std::memory_order_relaxed);
            }
            return 1;
        }
        if (hotkey_action != HotkeyAction::None) {
            switch (hotkey_action) {
                case HotkeyAction::Toggle:
                    DIAG_LOG("HOTKEY", "toggle combo matched (vk=0x%02X modifiers=%s%s%s%s) -> ToggleActive",
                             kbd->vkCode, ctrl ? "C" : "-", shift ? "S" : "-", alt ? "A" : "-", win ? "W" : "-");
                    s_instance->ToggleActive();
                    break;
                case HotkeyAction::CycleLanguage:
                    DIAG_LOG("HOTKEY", "lang combo matched (vk=0x%02X modifiers=%s%s%s%s) -> CycleTargetLanguage",
                             kbd->vkCode, ctrl ? "C" : "-", shift ? "S" : "-", alt ? "A" : "-", win ? "W" : "-");
                    s_instance->CycleTargetLanguage();
                    break;
                case HotkeyAction::ToggleAutoSend:
                    DIAG_LOG("HOTKEY", "mode combo matched (vk=0x%02X modifiers=%s%s%s%s) -> ToggleAutoSend",
                             kbd->vkCode, ctrl ? "C" : "-", shift ? "S" : "-", alt ? "A" : "-", win ? "W" : "-");
                    s_instance->ToggleAutoSend();
                    break;
                case HotkeyAction::None:
                default:
                    break; // unreachable: guarded by the != None above
            }
            if (win) {
                s_instance->suppress_win_keyup_.store(true, std::memory_order_relaxed);
            }
            return 1; // Consumed (toggle: state change with audio+visual feedback in SetActive)
        }

        // V10F (L4-C, session 261122_0002 P2-D): the explicit selection-replace
        // combo (config.hotkey_selection_translate, default Ctrl+Alt+T since
        // V10F-R1 F-05).
        // Placement: AFTER the three REQ-022/B5 bound rows (their priority is
        // pinned headlessly by TestBoundHotkeyDispatchOrder and must not
        // change) and BEFORE the blanket Alt/Win passthrough below, so a
        // user-configured Alt/Win-bearing combo can still fire - the same
        // position rule the B5 rows follow.
        // V10F-R1 F-05: gated on IsActive() FIRST - an INACTIVE hook must
        // swallow nothing, so the combo keeps its normal app meaning while
        // translation is off (the toggle row above is the only surface that
        // may fire in the inactive state). Gated on the registered callback:
        // with no callback the combo is NOT swallowed either (the keydown
        // keeps its normal meaning - no dead key while Phase-2 wave B has not
        // wired the flow yet). 261230 (account differentiation): the feature
        // gate joins the same AND chain — a closed gate passes the combo
        // through to other apps, never consuming it. The user callback runs
        // on the hotkey-fx worker (Input P0-1 discipline): it captures a
        // selection, runs inference and pastes - never on the hook thread.
        if (s_instance->IsActive() &&
            emebalachat::account::AccountManager::Instance()
                .FeaturesGateOpen() &&
            s_instance->selection_replace_cb_ &&
            HotkeyMatches(s_instance->selection_spec_, kbd->vkCode, ctrl, shift, alt, win)) {
            DIAG_LOG("HOTKEY", "selection-translate combo matched (vk=0x%02X modifiers=%s%s%s%s) -> dispatched",
                     kbd->vkCode, ctrl ? "C" : "-", shift ? "S" : "-", alt ? "A" : "-", win ? "W" : "-");
            KeyboardHook* self = s_instance;
            // Foreground captured on the hook thread (cheap user32 call) so the
            // replaced window is the one the user was looking at when pressing
            // the combo; the fx worker may already be behind another effect.
            const HWND selection_target = ::GetForegroundWindow();
            self->DispatchHotkeyFx([self, selection_target] {
                if (self->selection_replace_cb_) {
                    self->selection_replace_cb_(selection_target);
                }
            });
            if (win) {
                s_instance->suppress_win_keyup_.store(true, std::memory_order_relaxed);
            }
            return 1; // Consumed: the selection flow owns the key
        }

        // Always let Alt or Win key combinations pass through immediately
        // (preserves Excel newline Alt+Enter, game fullscreen Alt+Enter, Win shortcuts, etc.)
        if (alt || win) {
            // F3: an Alt/Win+Enter passthrough may insert a terminator the
            // pipeline never captures (Excel in-cell newline). Same
            // conservative reset as Ctrl+Enter: under-slicing (miss) is safe,
            // an over-counted K could reach BACK into already-translated
            // lines on the next capture (the destruction direction). Only
            // VK_RETURN matters; other Alt/Win combos keep K untouched.
            if (kbd->vkCode == VK_RETURN) {
                // V10F FUP-07: epoch-bumped reset (see ResetShiftEnterKEpoched).
                ResetShiftEnterKEpoched(s_instance->shift_enter_k_, s_instance->k_epoch_,
                                        s_instance->line_break_);
                s_instance->k_anchor_hwnd_ = ::GetForegroundWindow();
            }
            return ::CallNextHookEx(nullptr, nCode, wParam, lParam);
        }

        // ESC hotkey dismissal
        if (kbd->vkCode == VK_ESCAPE) {
            if (s_instance->esc_cb_ && s_instance->esc_cb_()) {
                return 1; // Consumed: dismissed overlay UI
            }
        }

        // F3 (session 260908_0003) + Input P1-5 (v0.10.5): a user Ctrl+V
        // deposits an UNKNOWN number of logical newlines that no Shift+Enter
        // keystroke ever announced, so the K counter would under-count
        // separators and slice a pasted multi-line block down to its last
        // line (the typed-block contract cannot know paste geometry). The
        // pre-fix answer saturated K to the guard ceiling
        // (kMaxEnterTranslateNewlines) UNCONDITIONALLY, which backfired on a
        // SINGLE-LINE paste: the next bare Enter's whole-capture slice then
        // reached back up to the guard's newline ceiling and re-wrote
        // already-translated history (the audit P1-5 report). The fix counts
        // the REAL newline sequences in the clipboard text and ADDS that
        // (clamped to the guard ceiling) to K: a single-line paste adds 0 and
        // the counter keeps its exact typed-block semantics. The clipboard
        // read rides the fx worker - it may block on OpenClipboard and must
        // NEVER run on the hook thread (F-10: a not-live worker drops the body
        // instead); an Enter landing before the count applies merely
        // under-slices - the documented safe direction. Synthetic pastes (our
        // own PasteAndRestore, drag path) carry EXTRA_INFO_MARKER and return at
        // the top of this proc - they never reach here.
        if (kbd->vkCode == 'V' && ctrl && !shift && !alt && !win) {
            const HWND v_fg = ::GetForegroundWindow();
            // V10F FUP-07: a Ctrl+V landing in a DIFFERENT window than the K
            // anchor used to re-anchor k_anchor_hwnd_ WITHOUT resetting the
            // counter, leaking window A's separator count into window B. Reset
            // for the new window context (epoch-bumped, so a paste-count
            // lambda still queued for the old window drops its adjustment
            // instead of landing it here).
            if (v_fg != s_instance->k_anchor_hwnd_) {
                ResetShiftEnterKEpoched(s_instance->shift_enter_k_, s_instance->k_epoch_,
                                        s_instance->line_break_);
            }
            s_instance->k_anchor_hwnd_ = v_fg;
            // v0.10.7 E2: the paste deposits (an unknown amount of) text on
            // the CURRENT line, so the line is non-empty from here on and a
            // following Backspace must decrement the LINE counter, never K.
            // The pasted block's newline count arrives asynchronously via
            // the fx worker below (the shift_enter_k_ atomic) and is picked
            // up by the next keystroke's tracker re-sync.
            s_instance->line_break_.OnTextInput();
            KeyboardHook* self = s_instance;
            // V10F FUP-07: capture the epoch AT DISPATCH (after the reset
            // above) so the fx worker can tell a live apply from a stale one.
            const uint64_t dispatch_epoch =
                self->k_epoch_.load(std::memory_order_relaxed);
            // NOTE (F-10): nothing here can ever run inline - a not-live
            // worker drops this body (see DispatchHotkeyFx), which is exactly
            // right: this read may block on OpenClipboard and must never run
            // on the hook thread.
            self->DispatchHotkeyFx([self, dispatch_epoch] {
                const std::wstring clip = GetClipboardText();
                const int pasted_nl =
                    static_cast<int>(EditCaretTracker_CountNewlineSequences(clip));
                if (pasted_nl <= 0) {
                    return; // single-line paste (or empty clipboard): no K change
                }
                const int cap = static_cast<int>(kMaxEnterTranslateNewlines);
                const int add = pasted_nl > cap ? cap : pasted_nl;
                // V10F FUP-07: epoch-guarded CAS apply replaces the old
                // non-atomic load+add+store: an Enter/reset/window-switch
                // since dispatch made the captured epoch stale, so the
                // adjustment DROPS instead of resurrecting K after the reset.
                const int k = ApplyPasteNewlineCount(self->shift_enter_k_, self->k_epoch_,
                                                     dispatch_epoch, add, cap);
                if (k >= 0) {
                    DIAG_LOG("ENTER_GATE", "ctrl_v pasted_newlines=%d K=%d", add, k);
                } else {
                    DIAG_LOG("ENTER_GATE",
                             "ctrl_v pasted_newlines=%d dropped (stale epoch: "
                             "reset/window-switch won)", add);
                }
            });
            return ::CallNextHookEx(nullptr, nCode, wParam, lParam);
        }

        // v0.10.7 E2 (session 261111_0001): Backspace/Delete now go through
        // the LineBreakTracker instead of decrementing K unconditionally.
        // The old code dropped one separator per press, so fixing a typo on
        // line 3 of a 3-line message erased a Shift+Enter count and the F3
        // block slice translated only part of the message. New semantics:
        // a NON-EMPTY line only consumes the line's own input counter (K
        // untouched); K moves ONLY when the current line is already empty,
        // i.e. the user is merging that empty line with the previous one.
        // Ctrl+A / Ctrl+X / Ctrl+Z restructure the whole block, so the
        // counted K is void: reset it (and re-anchor) the same way the
        // Ctrl+Enter / Alt+Win+Enter exits do.
        if (kbd->vkCode == VK_BACK || kbd->vkCode == VK_DELETE) {
            const int k_before = s_instance->line_break_.k;
            s_instance->line_break_.OnBackspace();
            if (s_instance->line_break_.k != k_before) {
                s_instance->shift_enter_k_.store(s_instance->line_break_.k,
                                                 std::memory_order_relaxed);
                DIAG_LOG("ENTER_GATE",
                         "outcome=line_break_merge reason=backspace_on_empty_line "
                         "K=%d->%d line_input=%d",
                         k_before, s_instance->line_break_.k,
                         s_instance->line_break_.line_input);
            }
        }
        if (ctrl && !alt && !win &&
            (kbd->vkCode == 'A' || kbd->vkCode == 'X' || kbd->vkCode == 'Z')) {
            // V10F FUP-07: epoch-bumped reset (see ResetShiftEnterKEpoched).
            ResetShiftEnterKEpoched(s_instance->shift_enter_k_, s_instance->k_epoch_,
                                    s_instance->line_break_);
            s_instance->k_anchor_hwnd_ = ::GetForegroundWindow();
        }

        // Double Ctrl+C hotkey detection (< 400ms)
        if (kbd->vkCode == 'C' && ctrl && !shift && !alt && !win) {
            DWORD now = ::GetTickCount();
            if (s_instance->last_ctrl_c_time_ != 0 && (now - s_instance->last_ctrl_c_time_ <= 400) && (now - s_instance->last_ctrl_c_time_ >= 20)) {
                s_instance->last_ctrl_c_time_ = 0;
                // REQ-R06 (audit §2.5): hand the whole job to the async worker
                // and return. The callback (clipboard settle + engine.Translate,
                // up to seconds) must NEVER run on this thread: exceeding
                // LowLevelHooksTimeout makes Windows silently remove
                // WH_KEYBOARD_LL. DispatchDoubleCtrlC() is a non-blocking
                // atomic exchange + flag store + notify_one (no sleep, no join,
                // no lock, no allocation).
                KeyboardHook::DispatchDoubleCtrlC();
            } else {
                s_instance->last_ctrl_c_time_ = now;
            }
            return ::CallNextHookEx(nullptr, nCode, wParam, lParam);
        }

        // Enter keystroke interception. (REQ-022: the former hardcoded
        // Ctrl+F9 branch here is replaced by the lang_spec_ match above the
        // Alt/Win passthrough; the double-Ctrl+C gesture block above is the
        // drag_hotkey pattern selector and stays intentionally unchanged.)
        //
        // REQ-R17 (audit §5 latent item 5): TWO gates, zero hook-thread
        // cross-thread calls. (1) Keys consumed by the IME arrive as
        // VK_PROCESSKEY (0xE5) and never reach this branch at all. (2) The
        // Korean IME lets Enter through as VK_RETURN mid-composition (chat
        // apps rely on "commit + send"); the hook-local ImeMirrorNext flag
        // (updated above from the intercepted jamo keys) refuses the hijack
        // while a composition is open. That pass-through Enter IS the IME's
        // commit keystroke, so the mirror is cleared here: the composition
        // this flag described is over the moment the app receives the Enter
        // (a NEW composition re-sets it via its own VK_PROCESSKEY keys, so
        // the flag can never go stale-true and silently kill the NEXT
        // translation - the stuck-flag failure mode this ordering prevents).
        // The hijack path below runs only when the flag is already false, so
        // it needs no clear of its own. A race-window backstop remains
        // worker-side (ExecuteTask re-probes GCS_COMPSTR via IMM before
        // touching the clipboard).
        // ---- 260905 diagnostics: Enter-path decision trace. EVERY gate
        // evaluation in this branch is logged with its input values and the
        // outcome + reason, so a later bug report reads as a complete
        // decision record of "what happened when Enter was pressed and why".
        // Enter/Shift+Enter get the explicit KEY-line form the VP requested;
        // the per-branch ENTER_GATE lines carry the pipeline gate snapshot. ----
        if (kbd->vkCode == VK_RETURN) {
            DIAG_LOG("KEY", "Enter (shift=%d) - pipeline candidate", shift ? 1 : 0);
            const bool dbg_composing =
                s_instance->ime_composing_.load(std::memory_order_relaxed);
            // REQ-022 (Phase 6): the former `ctrl && shift` auto-send-toggle
            // block lived here; the mode_spec_ match above the Alt/Win
            // passthrough replaces it (identical firing condition for the
            // default Ctrl+Shift+Enter combo, C1). Only Ctrl+Enter,
            // Shift+Enter (S2 newline), and the IME/bare-Enter gates follow.
            if (ctrl) {
                // F3: Ctrl+Enter passes through and is app-dependent (chat
                // send / editor newline). Either way it TERMINATES the block
                // being typed if the app inserts a newline, so K resets
                // (conservative direction: an uncounted separator can only
                // UNDER-slice the block - safe - never over-slice it).
                // V10F FUP-07: epoch-bumped reset (see ResetShiftEnterKEpoched).
                ResetShiftEnterKEpoched(s_instance->shift_enter_k_, s_instance->k_epoch_,
                                        s_instance->line_break_);
                s_instance->k_anchor_hwnd_ = ::GetForegroundWindow();
                DIAG_LOG("ENTER_GATE",
                         "outcome=pass_through reason=ctrl_enter active=%d busy=%d "
                         "ime_composing=%d shift=%d (K reset)",
                         s_instance->IsActive() ? 1 : 0, s_instance->worker_.IsBusy() ? 1 : 0,
                         dbg_composing ? 1 : 0, shift ? 1 : 0);
                // Ctrl+Enter is normal pass-through
                return ::CallNextHookEx(nullptr, nCode, wParam, lParam);
            }

            // S2 fix (Shift+Enter newline): Shift+Enter must pass through
            // UNTOUCHED so the target app inserts a newline (universal chat-app
            // convention). The R3-era code never tested the Shift modifier here,
            // so with the hook active ANY Enter (bare or Shift-held) was
            // swallowed into the send-and-replace pipeline and Shift+Enter could
            // never produce a newline. Gate it BEFORE the interception below:
            // only a BARE Enter may be hijacked. (261230: for guests the
            // feature gate demotes the auto-send combo before this branch, so
            // Ctrl+Shift+Enter reaches the Shift+Enter pass-through above.)
            // The IME mirror intentionally KEEPS its state
            // for a VK_RETURN (ImeMirrorNext), and we are returning without
            // touching the pipeline, so no mirror clear is needed here either.
            if (shift) {
                // F3 (session 260908_0003) + v0.10.7 E1 (session 261111_0001):
                // K tracking for the block-slice engine. Shift+Enter passes
                // through UNTOUCHED (the app inserts the newline); the hook
                // only COUNTS it. E1 removed the ime_composing freeze: a
                // Shift+Enter delivers a real newline whatever the IME is
                // doing, and the Korean IME keeps the mirror true across the
                // whole sentence (jamo/space/period = VK_PROCESSKEY), so the
                // frozen count starved the F3 block slice (K=0 -> only the
                // last logical line translated). Clamped at the capture
                // guard's newline ceiling, lazily re-anchored to 0 when the
                // foreground window changes (ledger-coherent: the worker
                // ledger's own context ends with the hwnd, V5/F6).
                {
                    const HWND k_fg = ::GetForegroundWindow();
                    if (k_fg != s_instance->k_anchor_hwnd_) {
                        // V10F FUP-07: the foreground moved since the last
                        // Shift+Enter - the old window's separator count must
                        // not leak into the new window's block, and the epoch
                        // bump retires any paste-count lambda still queued for
                        // the old window (epoch-bumped reset, see
                        // ResetShiftEnterKEpoched).
                        ResetShiftEnterKEpoched(s_instance->shift_enter_k_,
                                                s_instance->k_epoch_,
                                                s_instance->line_break_);
                        s_instance->k_anchor_hwnd_ = k_fg;
                    }
                    s_instance->line_break_.OnShiftEnter();
                    s_instance->shift_enter_k_.store(s_instance->line_break_.k,
                                                     std::memory_order_relaxed);
                    DIAG_LOG("ENTER_GATE",
                             "outcome=pass_through reason=shift_enter_newline active=%d busy=%d "
                             "ime_composing=%d shift=1 K=%d",
                             s_instance->IsActive() ? 1 : 0, s_instance->worker_.IsBusy() ? 1 : 0,
                             dbg_composing ? 1 : 0,
                             s_instance->line_break_.k);
                }
                return ::CallNextHookEx(nullptr, nCode, wParam, lParam);
            }

            // Composition open: this Enter is the IME's commit keystroke.
            //
            // F2 (REQ-F2, session 260908_0002, V2 verify §3d): commit-then-
            // translate. Pre-F2 this branch always handed the Enter through,
            // so on IMM32-class IMEs (Korean jamo routed via VK_PROCESSKEY ->
            // mirror true) the app committed AND SENT the untranslated
            // sentence in chat apps (KakaoTalk/Discord/Slack) or merely
            // line-broke in editors - the "1회 Enter로 번역" rule never fired.
            // F2 promotes the composing Enter into the SAME pipeline the
            // bare-Enter path uses, but ONLY when it can serve it
            // (ImeCommitEnterPromoted = hook active + worker idle; Shift/Ctrl
            // have already returned above, so the candidate is always bare).
            // The commit half is the worker's existing ExecuteTask start
            // (FlushIme + ForegroundImeComposing re-probe, worker.cpp): it
            // finalises the still-open composition BEFORE any capture, so a
            // live GCS_COMPSTR is never copied (the "마지막 글자 중복 복사"
            // corruption); if the flush cannot commit, the worker backstop
            // hands a synthetic Enter to the app and the user sees the
            // pre-F2 behavior (graceful degradation).
            //
            // Single-promotion guarantee: the mirror is retired here on EVERY
            // composing-Enter exit (promoted or passed), so the NEXT Enter is
            // never composing and flows through the ordinary gates below
            // (busy -> pass-through; last-paste ledger ExactMatch ->
            // send-of-output). Only the ONE Enter that finalises a composition
            // can be promoted; a consecutive second composing Enter requires a
            // fresh VK_PROCESSKEY (a new sentence), which SHOULD translate.
            if (dbg_composing) {
                const bool ime_active = s_instance->IsActive();
                const bool ime_busy = s_instance->worker_.IsBusy();
                // F4 (A2, REQ-011 reversal): editor/IDE exclusion on the
                // composing-Enter path. kEditorApps (VS Code family + AI CLI
                // editors) never enter the ENTER translate pipeline even when
                // an IME composition is open: the composing Enter falls through
                // to the shared pass-through below (mirror cleared, unchanged
                // semantics) so the app commits + inserts its native newline -
                // no task is posted, no whole-document capture. Design option
                // (1) "hook-level exclusion", the safety axis of the A2 hybrid;
                // CopySelectedText's empty-return backstop (A2 결정 2) covers
                // any task already queued before this gate.
                // V10F FUP-01: consoles/terminals are excluded here too (via
                // IsEnterTranslateExcludedApp -> IsConsoleCaptureUnsafe): the
                // composition commit Enter must reach the shell untouched and
                // the capture's synthetic Ctrl+C chords would read as SIGINT.
                const HWND composing_hwnd = ::GetForegroundWindow();
                const bool editor_excluded =
                    ime_active && IsEnterTranslateExcludedApp(composing_hwnd);
                if (editor_excluded) {
                    DIAG_F("HOOK/Enter/005: editor/IDE/terminal app composing Enter pass-through "
                           "(no translate; hwnd=%p)\n",
                           reinterpret_cast<void*>(composing_hwnd));
                } else if (ImeCommitEnterPromoted(ime_active, ime_busy)) {
                    // F3: this composing Enter CONSUMES the block - capture
                    // the K observed so far for it (v0.10.7 E1: Shift+Enters
                    // now count THROUGH the composition, so a Korean multi-
                    // line sentence carries its real separator count) and
                    // reset the counter: the next block starts a fresh K,
                    // aligned with the capture completion the ledger anchors
                    // on. The count is valid only for its anchor window: a
                    // foreground switch since the last Shift+Enter means the
                    // current block belongs to a different context -> K=0
                    // (whole capture).
                    const int k_composing =
                        (s_instance->k_anchor_hwnd_ == composing_hwnd)
                            ? s_instance->shift_enter_k_.load(std::memory_order_relaxed)
                            : 0;
                    if (s_instance->worker_.PostTask(/*is_shift_enter*/ false,
                                                     composing_hwnd, k_composing)) {
                        // V10F FUP-07: epoch-bumped reset (see
                        // ResetShiftEnterKEpoched).
                        ResetShiftEnterKEpoched(s_instance->shift_enter_k_,
                                                s_instance->k_epoch_,
                                                s_instance->line_break_);
                        s_instance->k_anchor_hwnd_ = composing_hwnd;
                        DIAG_F("HOOK/Enter/003: composing Enter promoted -> pipeline task "
                               "posted (commit-then-translate, hwnd=%p K=%d)\n",
                               reinterpret_cast<void*>(composing_hwnd), k_composing);
                        s_instance->ime_composing_.store(false, std::memory_order_relaxed);
                        DIAG_LOG("ENTER_GATE",
                                 "outcome=task_posted reason=ime_composing_commit_promoted "
                                 "active=%d busy=%d ime_composing=1 shift=0 K=%d "
                                 "(mirror cleared, commit deferred to worker FlushIme)",
                                 ime_active ? 1 : 0, ime_busy ? 1 : 0, k_composing);
                        return 1; // Intercepted: worker flushes the composition then captures
                    }
                    // PostTask refused (busy flipped in the race window between
                    // IsBusy() and the exchange): fall through to the pre-F2
                    // pass-through below; the app's IME commits + sends as
                    // usual and the mirror is still retired.
                }
                s_instance->ime_composing_.store(false, std::memory_order_relaxed);
                // F3: this Enter reaches the app (chat send / editor newline)
                // and terminates the block, so the counted K is consumed
                // WITHOUT being carried to a capture (nothing was posted).
                // V10F FUP-07: epoch-bumped reset (see ResetShiftEnterKEpoched).
                ResetShiftEnterKEpoched(s_instance->shift_enter_k_, s_instance->k_epoch_,
                                        s_instance->line_break_);
                DIAG_LOG("ENTER_GATE",
                         "outcome=pass_through reason=ime_composing_commit active=%d busy=%d "
                         "ime_composing=1 shift=0 (mirror cleared, K consumed by passthrough)",
                         ime_active ? 1 : 0, ime_busy ? 1 : 0);
                return ::CallNextHookEx(nullptr, nCode, wParam, lParam);
            }

            // Only a BARE Enter reaches here (Shift and Ctrl already returned
            // above, and the composing branch handled composing=true). The
            // shared S2 predicate decides interception (composing input is
            // false by here; shift is false by now). One definition pinned by
            // the unit tests.
            // R5 observability: log the gate inputs so a silent "Enter sent
            // untranslated" can be attributed to the exact failing gate.
            const bool gate_active = s_instance->IsActive();
            const bool gate_busy = s_instance->worker_.IsBusy();
            const bool gate_allowed = EnterSendReplaceAllowed(
                /*vk_is_return*/ true,
                gate_active,
                gate_busy,
                /*ime_composing*/ false,
                /*shift*/ shift);
            // F3: EVERY bare-Enter exit below terminates the current block
            // one way or another (interception posts a task whose worker
            // consumes the capture; pass-throughs let the app insert its
            // newline or send). The counted K is therefore consumed HERE for
            // all arms, and only the intercepted arm carries it to the
            // worker. A foreground-window switch since the last Shift+Enter
            // re-anchors the count: K=0 for a block that did not accumulate
            // in this window (whole-capture semantics, legacy safe).
            HWND target_hwnd = ::GetForegroundWindow();
            const int k_bare =
                (s_instance->k_anchor_hwnd_ == target_hwnd)
                    ? s_instance->shift_enter_k_.load(std::memory_order_relaxed)
                    : 0;
            // V10F FUP-07: epoch-bumped reset (see ResetShiftEnterKEpoched):
            // every bare-Enter exit consumes the block, and the bump retires
            // any paste-count lambda dispatched before this Enter.
            ResetShiftEnterKEpoched(s_instance->shift_enter_k_, s_instance->k_epoch_,
                                    s_instance->line_break_);
            s_instance->k_anchor_hwnd_ = target_hwnd;
            // Full decision record EVERY time (file sink; the stderr sites
            // below keep their historical spam discipline unchanged):
            // active, busy, ime_composing (just cleared -> 0 by here), shift,
            // and the predicate verdict with the reason it produced.
            DIAG_LOG("ENTER_GATE",
                     "bare_enter evaluated active=%d worker_busy=%d ime_composing=0 shift=%d "
                     "verdict=%s reason=%s K=%d",
                     gate_active ? 1 : 0, gate_busy ? 1 : 0, shift ? 1 : 0,
                     gate_allowed ? "INTERCEPT" : "PASS_THROUGH",
                     gate_allowed ? "all_gates_open"
                                  : (gate_busy ? "worker_busy" : (gate_active ? "gate_denied_unspecified" : "hook_inactive")),
                     k_bare);
            if (gate_allowed) {
                // (target_hwnd + k_bare captured above at interception time
                // for process-aware selection and the F3 block slice)

                // F4 (A2, REQ-011 reversal): editor/IDE exclusion on the
                // bare-Enter path. kEditorApps (VS Code family + AI CLI
                // editors) never enter the ENTER translate pipeline: their
                // bare Enter passes through UNTOUCHED so the app inserts its
                // native newline - no SelectAll / SelectMessageBlock
                // whole-document capture, no worker swallow (the R5
                // empty-capture notice would otherwise spam every bare Enter
                // in an editor). Design option (1) "hook-level exclusion" -
                // the safety axis of the A2 hybrid (옵션 1의 안전성) -
                // evaluated only where interception is about to happen
                // (active + idle + bare Enter), so the process-image query
                // never runs on ordinary typing keys. CopySelectedText's
                // empty-return backstop (A2 결정 2) covers any task already
                // queued before this gate.
                // V10F FUP-01: consoles/terminals are excluded here too (via
                // IsEnterTranslateExcludedApp -> IsConsoleCaptureUnsafe): the
                // Enter must reach the shell untouched and the capture's
                // synthetic Ctrl+C chords would read as SIGINT (up to 3
                // interrupts per Enter on the retry cycle).
                if (IsEnterTranslateExcludedApp(target_hwnd)) {
                    DIAG_F("HOOK/Enter/004: editor/IDE/terminal app bare Enter pass-through "
                           "(no translate; hwnd=%p)\n",
                           reinterpret_cast<void*>(target_hwnd));
                    DIAG_LOG("ENTER_GATE",
                             "outcome=pass_through reason=editor_app_excluded hwnd=%p",
                             reinterpret_cast<void*>(target_hwnd));
                    return ::CallNextHookEx(nullptr, nCode, wParam, lParam);
                }

                // Post task to worker and intercept Enter from reaching target
                // control. F3: k_bare (consumed at the gate evaluation above)
                // rides the task as the block-slice depth K; the counter and
                // anchor were already reset there, so every bare-Enter exit
                // (posted or refused) starts the next block from K=0.
                if (s_instance->worker_.PostTask(shift, target_hwnd, k_bare)) {
                    DIAG_F("HOOK/Enter/001: bare Enter intercepted -> pipeline task posted (hwnd=%p K=%d)\n",
                           reinterpret_cast<void*>(target_hwnd), k_bare);
                    DIAG_LOG("ENTER_GATE", "outcome=task_posted hwnd=%p K=%d",
                             reinterpret_cast<void*>(target_hwnd), k_bare);
                    return 1; // Intercepted immediately (< 1ms)!
                }
                DIAG_LOG("ENTER_GATE",
                         "outcome=pass_through reason=posttask_refused_race (gate allowed but "
                         "worker accepted no task: busy flipped between IsBusy() and PostTask) "
                         "hwnd=%p",
                         reinterpret_cast<void*>(target_hwnd));
            } else if (gate_active && !gate_busy) {
                // Log only the meaningfully-gated case. When !active or busy
                // the user has the feature off / a task in flight: passing
                // through is expected, not a failure, and logging EVERY
                // such Enter would spam stderr at typing speed (and the log
                // would carry no diagnostic information beyond what
                // HOOK/Enter/001's absence already proves).
                DIAG_F("HOOK/Enter/002: bare Enter PASSED THROUGH untranslated while active=!1 busy=0 "
                       "(ime mirror race or unspecified gate; see HOOK/Enter/001 absence)\n");
            }

            // REQ-003 (Issue C, session 260910_0003): busy same-window
            // bare-Enter guard. Evaluated against the LIVE worker state
            // (never the stale gate_busy snapshot) so exactly one decision
            // covers both denial arms: (a) the gate denied because the
            // worker was already busy at gate evaluation, and (b) the
            // posttask_refused race arm above (busy flipped between
            // IsBusy() and the PostTask exchange). A bare Enter passing
            // through to the SAME window the in-flight task owns corrupts
            // the pending paste-back - the app inserts its newline / sends
            // the half-state message and shifts the selection geometry the
            // worker's PasteSelection Ctrl+V still assumes (capture-time
            // SelectAll / EM_SETSEL range / F5 paste-end offset). So DROP
            // the keystroke here (return 1, no CallNextHookEx): the user's
            // send intent is already owned by the in-flight pipeline,
            // whose own send gate hands Enter to the app AFTER the
            // paste-back lands. Scoping: hook must be ACTIVE (an inactive
            // hook keeps byte-identical native pass-through), the worker
            // LIVE-busy, and the in-flight task's target (BusyTargetHwnd)
            // equal to this keypress's foreground window. A DIFFERENT
            // window's Enter passes through untouched (logged as
            // other_window: the in-flight task neither owns nor pastes
            // into it). Shared pure predicate BusyEnterSameWindowSuppressed
            // (hook.hpp) - ONE definition with the unit tests. F3 note: K
            // was consumed above unconditionally, consistent with the
            // "every bare-Enter exit terminates the block" contract; the
            // worker's own send-gate Enter provides the newline/send this
            // suppressed key stood for.
            if (gate_active && s_instance->worker_.IsBusy()) {
                const HWND busy_target = s_instance->worker_.BusyTargetHwnd();
                const bool same_window =
                    (busy_target != nullptr && busy_target == target_hwnd);
                if (BusyEnterSameWindowSuppressed(/*worker_busy*/ true, same_window)) {
                    DIAG_F("HOOK/Enter/006: bare Enter SUPPRESSED while worker busy on the "
                           "SAME window (hwnd=%p; pending paste-back protected; the task's own "
                           "send gate delivers Enter after the paste)\n",
                           reinterpret_cast<void*>(target_hwnd));
                    DIAG_LOG("ENTER_GATE",
                             "outcome=suppressed reason=busy_same_window busy_hwnd=%p "
                             "foreground_hwnd=%p",
                             reinterpret_cast<void*>(busy_target),
                             reinterpret_cast<void*>(target_hwnd));
                    return 1; // Dropped, not passed through
                }
                // Busy on a DIFFERENT window: the in-flight task does not
                // own this window - keep the historical pass-through
                // (full ENTER_GATE record, not the stderr-spamming kind).
                DIAG_LOG("ENTER_GATE",
                         "outcome=pass_through reason=worker_busy_other_window busy_hwnd=%p "
                         "foreground_hwnd=%p",
                         reinterpret_cast<void*>(busy_target),
                         reinterpret_cast<void*>(target_hwnd));
            }
        }
    }

    return ::CallNextHookEx(nullptr, nCode, wParam, lParam);
}

} // namespace emebalachat
