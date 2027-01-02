// 270101 WAVE-D: the AppContext registry.
//
// Readiness audit 261231 (Dimension 1, MAJOR): src/main.cpp carried 35+ file-
// scope globals (raw window/service pointers, std::function seams, queues and
// atomics) with no named owner. Every one of them now lives as a member of ONE
// process-lifetime aggregate declared here, so ownership, lifetime and the
// shutdown contract have a single declaration site to review.
//
// The move is name-preserving: main.cpp defines `AppContext g_ctx;` and binds
// internal-linkage reference aliases under the historical `g_*` names
// (`auto& g_pTray = g_ctx.p_tray;`). Call sites did not change, so the many
// source pins in tests/ that name these globals keep pinning the same text.
// Members are grouped by subsystem, not by teardown order: the runtime's
// explicit shutdown sequence retires each seam before the surface it captures,
// so no member's destructor carries a lifetime contract.
//
// Threading is unchanged: each member carries its own documented access rule
// (atomics for cross-thread publication, mutex-guarded deques for transport,
// GUI-thread-only state otherwise) exactly as at its old definition site.

#pragma once

#include <windows.h>
#include <dbghelp.h> // MINIDUMP_* for the crash-handler state block below

#include "config.hpp"
#include "openai_compatible_client.hpp" // OpenAiConfig / OpenAiProfile
#include "ui/tooltip.hpp"               // OpenAiParamStripState / FirstRunSandboxState
#include "ui/openai_settings_window.hpp" // OpenAiProfilePromptContext

#include <atomic>
#include <cstdint>
#include <deque>
#include <functional>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

namespace emebalachat {

class SystemTray;
class KeyboardHook;
class FloatingBadge;
class MouseHook;
class TooltipWindow;
class DragIconWindow;

namespace appcontext {

// ---- SEC-B5: the language-sync transport payload -------------------------
// Phase 3 Batch 2 (plan §2.4): the request carries WHICH language pair
// (LanguageContext) the mutation applies to. Travels BY VALUE through the
// mutex-guarded deque below (the old contract shipped a heap pointer in
// LPARAM; see the SEC-B5 note at the producer in main.cpp).
struct LanguageSyncRequest {
    LanguageContext context = LanguageContext::Type;
    std::string source;      // empty = keep current
    std::string target;      // empty = keep current
    bool cycle = false;
    bool play_chime = false;
};

// ---- REQ-045 P4-8: engine-unavailable modal payload ----------------------
struct EngineUnavailableModalRequest {
    std::wstring title;
    std::wstring body;
    // REQ-MD (260930_0004 D9): offer the on-demand model download from this
    // notice (set only when the missing-component set is models/-only).
    bool offer_model_download = false;
};

// ---- 261226_0001 Wave 0.2 Unit C (§7.1-5): OpenAI 400 strip payload ------
struct PendingOpenAiParamStripEvent {
    std::string model;
    std::string profile;
    bool effort = false;
    bool temperature = false;
};

// ---- 261227 P1-03: user-.gguf registration copy transport ----------------
enum class GgufCopyPhase : int {
    None = 0,         // slot not finished (defensive default)
    Completed = 1,    // dest file fully copied
    CopyFailed = 2,   // CopyFileExW returned FALSE (win32_error set)
    InvalidModel = 3, // the registration-time GGUF header gate rejected the source
    Cancelled = 4,    // shutdown aborted the copy; the partial file was removed
};
// GUI-thread inputs: written under the slot mutex BEFORE the worker starts,
// immutable while it runs.
struct GgufCopyJob {
    std::wstring src_path;
    std::wstring dest_path;
    std::string stem;
    std::string dest_bare;
    std::string model_id;
};
// Worker-thread output: written under the slot mutex right before the
// kMsgGgufCopyDone wake-up posts.
struct GgufCopyResult {
    GgufCopyPhase phase = GgufCopyPhase::None;
    unsigned long win32_error = 0;
};

} // namespace appcontext

struct AppContext {
    AppContext();

    // ---- controller window / process shutdown latch ----------------------
    // 261227 P1-04: std::atomic (was a plain HWND — a data race / UB: three
    // detached bootstrap threads read it concurrently with the Section 12
    // shutdown store). Existing read/write sites keep their text and load
    // (operator T()) / store (operator=) with seq_cst.
    std::atomic<HWND> controller_wnd{nullptr};
    // Read by the detached bootstrap threads BEFORE any diag:: touch or
    // controller post. Set at the very top of the shutdown sequence; never
    // cleared.
    std::atomic<bool> shutting_down{false};

    // ---- 261227 P1-03: async user-.gguf registration copy ----------------
    std::thread gguf_copy_thread;
    std::atomic<bool> gguf_copy_cancel{false};
    // Single-flight latch: a second [파일에서 추가…] click while a copy runs is
    // a silent no-op.
    std::atomic<bool> gguf_copy_busy{false};
    // Whole-percent progress throttle (at most 101 posts per copy).
    std::atomic<int> gguf_copy_last_percent{-1};
    // The completion seam (captures config/engine/refresh_tray; retired at
    // shutdown with the other seams), invoked by the kMsgGgufCopyDone drain on
    // the GUI thread with the drained by-value result.
    std::function<void(const appcontext::GgufCopyJob&,
                       const appcontext::GgufCopyResult&)>
        gguf_copy_complete;

    // ---- REQ-047 D3: deferred OpenAI dialog GUI-thread store -------------
    // GUI thread only: both producers/consumers run there, so a plain bool +
    // optional slot is race-free without a mutex. The latch coalesces one
    // deferred open; the optionals carry the snapshots the dialog edits.
    bool openai_dialog_pending = false;
    std::optional<OpenAiConfig> pending_openai_cfg;
    std::optional<std::vector<OpenAiProfile>> pending_openai_profiles;

    // ---- SEC-B5: value-queue transport ----------------------------------
    std::mutex lang_sync_mu;
    std::deque<appcontext::LanguageSyncRequest> lang_sync_queue;

    // ---- 261226_0001 fix5b: screen-owning modal latch --------------------
    std::atomic<int> screen_modal_depth{0};

    // ---- REQ-045 P4-8: SEC-ADJ modal-request marshal ---------------------
    std::mutex engine_modal_mu;
    std::deque<appcontext::EngineUnavailableModalRequest> engine_modal_queue;
    // REQ-047 D1: streak latch (GUI thread only).
    bool engine_modal_latched = false;

    // ---- account / explain / theme seams --------------------------------
    std::function<bool()> account_auth_flag;
    std::function<void()> request_explain_hotkey;
    std::function<void()> apply_system_theme_refresh;
    // 270101 W1R-F-15: the OS session-end seam (captures config + tray).
    std::function<void()> on_session_end;

    // ---- the long-lived runtime surfaces ---------------------------------
    HWND power_wnd = nullptr; // REQ-R14 top-level sink for WM_POWERBROADCAST
    SystemTray* p_tray = nullptr;
    KeyboardHook* p_hook = nullptr;
    FloatingBadge* p_badge = nullptr;
    MouseHook* p_mouse_hook = nullptr; // REQ-R14 resume/unlock re-registration
    TooltipWindow* p_tooltip = nullptr;
    DragIconWindow* p_drag_icon = nullptr; // 261230: live account-gated bar

    // ---- REQ-048 R2-D: one-shot manager offers ---------------------------
    std::atomic<bool> gguf_manager_offer_posted{false};
    std::atomic<bool> gguf_manager_load_failure_shown{false};

    // ---- tray single-click debounce + hook/theme watchdogs ---------------
    bool tray_toggle_pending = false;
    ULONGLONG tray_toggle_landed_tick = 0;
    bool tray_toggle_sequence_dblclk = false;
    bool system_theme_refresh_in_progress = false;
    unsigned hook_health_ticks = 0;

    // ---- 261226_0001 Wave 0.2 Unit C: first-run "Try it here" sandbox ---
    HBRUSH first_run_sandbox_bg_brush = nullptr;
    HBRUSH first_run_sandbox_edit_brush = nullptr;
    HFONT first_run_sandbox_font = nullptr;
    bool first_run_sandbox_refresh_active = false;
    // GUI-thread authoritative state (never read from another thread).
    FirstRunSandboxState first_run_sandbox;
    HWND first_run_sandbox_hwnd = nullptr;
    // Cross-thread publication: hook/mouse/worker threads read ONLY these.
    std::atomic<HWND> first_run_sandbox_hwnd_atomic{nullptr};
    std::atomic<bool> first_run_sandbox_visible{false};
    // Worker-thread Ok handoff: the worker stores its BusyTargetHwnd() here.
    std::atomic<HWND> first_run_sandbox_success_target{nullptr};

    // ---- 261226_0001 Wave 0.2 Unit C (§7.1-5): 400-strip indicator -------
    OpenAiParamStripState openai_param_strip;
    std::mutex pending_openai_param_strip_mu;
    std::deque<appcontext::PendingOpenAiParamStripEvent>
        pending_openai_param_strip_events;

    // ---- 261231_P2 FIX-076: crash minidump handler state -----------------
    struct CrashDump {
        wchar_t dir[1024] = {};
        BOOL(WINAPI* write)(HANDLE, DWORD, HANDLE, MINIDUMP_TYPE,
                            PMINIDUMP_EXCEPTION_INFORMATION,
                            PMINIDUMP_USER_STREAM_INFORMATION,
                            PMINIDUMP_CALLBACK_INFORMATION) = nullptr;
        LPTOP_LEVEL_EXCEPTION_FILTER prev = nullptr;
        volatile LONG entered = 0;
    } crashdump;

    // ---- cross-thread coordinator seams ---------------------------------
    // Published by wWinMain, invoked on the GUI thread from ControllerWndProc
    // (the WndProc cannot name wWinMain's locals). Each retires to nullptr at
    // shutdown so a late posted message can never call destroyed state.
    std::function<bool(LanguageContext, std::string_view, std::string_view,
                       bool, bool)>
        apply_language_change;
    std::function<void(std::string_view)> apply_ui_language;
    std::function<void()> drain_user_language_probes;
    std::function<bool(const OpenAiConfig&, bool saved,
                       const std::vector<std::string>* declared,
                       OpenAiProfilesFold* profiles)>
        apply_openai_settings;
    std::function<void(const std::string&)> apply_openai_consent_origin;
    std::function<OpenAiProfilePromptContext()> openai_prompt_context;
    std::function<void(const OpenAiConfig&)> apply_openai_deleted;
    std::function<void()> open_gguf_model_manager;
    std::function<void()> open_user_lang_add;
    std::function<void()> open_user_lang_manager;
    std::function<void()> refresh_builtin_model_state;
};

// 270101 WAVE-D Phase 3: the ONE instance is defined in main.cpp; the
// controller TU (app_controller.cpp) binds its own aliases through this
// accessor, so both TUs address the same objects.
AppContext& GAppContext();

} // namespace emebalachat
