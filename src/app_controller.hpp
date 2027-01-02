// 270101 WAVE-D Phase 3: the controller-window TU contract.
//
// ControllerWndProc (903 lines) and the state it marshals were moved out of
// src/main.cpp into src/app_controller.cpp, so the GUI entry point no longer
// carries the window procedure or its helper cascade. The process-wide state
// stays where Phase 1 put it (AppContext); this header owns the controller's
// own vocabulary: the WM_APP wake-up ids it dispatches, the two RAII guards it
// arms, and the .gguf registration-copy slot it drains.
//
// Both TUs include this header, so every id keeps ONE declaration site.

#pragma once

#include "app_context.hpp"

#include <windows.h>

#include <mutex>

namespace emebalachat {

// ---- WM_APP / timer ids dispatched by ControllerWndProc -------------------
// Band map (verified against src/ui/*.hpp): tooltip 0x2xx, drag_icon 0x1xx,
// about 0x3xx, language-sync 0x300, engine modal 0x400, OpenAI settings 0x500,
// gguf manager 0x501, user-language 0x504/0x505, gguf copy 0x506/0x50A,
// account 0x507/0x508, telemetry 0x509, first-run sandbox 0x308..0x30B,
// OpenAI strip 0x309, probe done 0x600 (user_language_probe.hpp).
// 0x502 was freed by 270101 W1R-3C.
constexpr UINT kMsgGgufCopyProgress = WM_APP + 0x506;
constexpr UINT kMsgGgufCopyDone = WM_APP + 0x50A;
// SEC-B5: pure (0,0) wake-up; the request itself rides the mutex-guarded deque.
constexpr UINT kMsgApplyLanguageSync = WM_APP + 0x300;
// 261226_0001 Wave 4a remediation P1-3: telemetry attempt completion broadcast.
constexpr UINT kMsgTelemetryStateChanged = WM_APP + 0x509;
// REQ-045 P4-8: engine-unavailable modal request (SEC-ADJ value transport).
constexpr UINT kMsgEngineUnavailableModal = WM_APP + 0x400;
// REQ-047 D3: deferred OpenAI settings-dialog open (pure (0,0) wake-up).
constexpr UINT kMsgOpenOpenAiSettings = WM_APP + 0x500;
// REQ-048 R2-D: deferred gguf-model-manager open.
constexpr UINT kMsgOpenGgufManager = WM_APP + 0x501;
// 261116_0003 P9b-3 U4a: deferred user-language dialogs.
constexpr UINT kMsgOpenUserLangAdd = WM_APP + 0x504;
constexpr UINT kMsgOpenUserLangManager = WM_APP + 0x505;
// 261226_0001 Wave 2 Unit E: selection-explain global hotkey id.
constexpr int kExplainHotkeyId = 0xE101;
// REQ-R14 hook lifecycle timers (reinstall / health watchdog).
constexpr UINT_PTR kTimerHookReinstall = 5001;
constexpr UINT_PTR kTimerHookHealth = 5002;
constexpr UINT_PTR kTimerTrayToggle = 5003;
constexpr UINT_PTR kTimerSystemThemeRefresh = 5004;
constexpr UINT kSystemThemeRefreshDebounceMs = 80;
// 261226_0001 Wave 0.2 Unit C (§7.1-5): the OpenAI 400 strip indicator.
constexpr UINT kMsgOpenAiParamStrip = WM_APP + 0x309;
constexpr UINT kMsgFirstRunSandboxClose = WM_APP + 0x30A;
constexpr UINT kMsgFirstRunSandboxSuccess = WM_APP + 0x30B;
// Sandbox-private success message (posted GUI-side, SandboxWndProc consumes).
constexpr UINT kFirstRunSandboxSuccessMsg = WM_APP + 0x308;

// ---- 261227 P1-03: async user-.gguf registration copy --------------------
// 261227 FR-1 (R1 P3): the mutex + slots live in ONE heap allocation that is
// NEVER freed (see GgufCopySlot). A worker that outlives the bounded wait still
// locks this mutex and reads or writes these slots, so the synchronisation
// objects must not run their destructors while the process unwinds statics.
struct GgufCopySlotState {
    std::mutex mu;
    appcontext::GgufCopyJob job;
    appcontext::GgufCopyResult result;
    // 261228 FINAL-SEC-01: published under the same mutex right after result;
    // the kMsgGgufCopyDone drain early-returns unless this is set (spoof/replay).
    bool result_ready = false;
};
GgufCopySlotState& GgufCopySlot();

// ---- RAII guards armed by the message handler ----------------------------
// 261226_0001 fix5b: the screen-owning modal latch (GUI thread only).
struct ScreenModalGuard {
    ScreenModalGuard() {
        GAppContext().screen_modal_depth.fetch_add(1, std::memory_order_acq_rel);
    }
    ~ScreenModalGuard() {
        GAppContext().screen_modal_depth.fetch_sub(1, std::memory_order_acq_rel);
    }
    ScreenModalGuard(const ScreenModalGuard&) = delete;
    ScreenModalGuard& operator=(const ScreenModalGuard&) = delete;
};
// 261227 P2-05: themed-broadcast debounce latch.
struct SystemThemeRefreshGuard {
    SystemThemeRefreshGuard() { GAppContext().system_theme_refresh_in_progress = true; }
    ~SystemThemeRefreshGuard() { GAppContext().system_theme_refresh_in_progress = false; }
    SystemThemeRefreshGuard(const SystemThemeRefreshGuard&) = delete;
    SystemThemeRefreshGuard& operator=(const SystemThemeRefreshGuard&) = delete;
};

// ---- modal guidance the language coordinator also raises ------------------
// REQ-045 P4-8: MessageBox guidance for an unavailable local engine. Defined in
// app_controller.cpp; main.cpp's coordinator calls it too.
void ShowLocalEngineUnavailableModal(std::wstring_view title, std::wstring_view body,
                                     bool offer_model_download);

// ---- the hidden controller window's procedure ----------------------------
// Registered by wWinMain for both windows it creates (the message-only
// controller and the top-level power sink).
LRESULT CALLBACK ControllerWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);

} // namespace emebalachat
