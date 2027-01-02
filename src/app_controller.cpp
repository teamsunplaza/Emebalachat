// 270101 WAVE-D Phase 3: the controller-window TU.
//
// Moved out of src/main.cpp verbatim: ControllerWndProc, its transitively
// called GUI-thread helpers, and the slot accessor it drains. Behaviour is
// unchanged: the same AppContext members, the same handler order, the same
// strings and the same message ids (app_controller.hpp).

#include "config.hpp"
#include "app_context.hpp" // 270101 WAVE-D: the named owner of this TU's global state
#include "diag_logger.hpp"
#include "engine.hpp"
#include "gguf_validator.hpp" // 261111_0001 U6: registration-time GGUF header gate
#include "openai_compatible_client.hpp" // REQ-045 P4-3: OpenAI Compatible config block
#include "engine_host_bootstrap_client.hpp" // REQ-005 (M6 T6): startup repair bootstrapper
#include "engine_host_components.hpp" // 261204 SP1-09: deployed orchestrator version probe (components.json)
// M1-11 / M1R2-08 (261203_0001): the served-builtin repair consent filter —
// pure leaf filter + serves-gated wrapper (unit-tested in the consumer suite);
// the KnownBuiltinModelServes probe stays injectable as a bool.
#include "repair_consent_filter.hpp"
#include "vulkan_guard.hpp" // P5-F1: driverless-machine Vulkan pre-probe + stub guard
#include "hook.hpp"
#include "i18n.hpp"
#include "version.hpp"
#include "bidi_utils.hpp" // P4 Batch B-5: DirectionForLocale (cheat-sheet RTL)
#include "mouse_hook.hpp"
#include "single_slot_worker.hpp" // D2 (session 260910_0007): shared single-slot worker loops
#include "smart_bypass.hpp"
#include "translation_history.hpp" // V10F L2 (261122_0002 P2-G): 10-entry in-memory translation ring
#include "tray_toggle_debounce.hpp" // 260922_0001 A1: pure tray single-click debounce
#include "sound.hpp"
#include "unicode_utils.hpp"
#include "user_language_probe.hpp" // 261116_0003 P9b-3 U3: first-use capability-probe runner
#include "win32_input.hpp"
#include "ui/about_window.hpp"
#include "ui/tutorial_window.hpp" // 261226_0001 F6: first-run interactive tutorial (language-free)
#include "ui/builtin_model_identity.hpp"
#include "ui/openai_settings_window.hpp" // REQ-045 P4-3: OpenAI settings dialog
#include "ui/settings_hub_window.hpp" // V10F UX-2 (261122_0002 P3-C3): the 4-tab settings hub (SetHubActions/OpenSettingsHub)
// 261226_0001 Wave 3 Unit F (T3-Auth): the Family ID account manager
// (WM_APP+0x507/0x508 band, session store, flag-gated lifecycle).
#include "account_manager.hpp"
#include "ui/account_auth_dialog.hpp" // deferred auth dialog (flag-gated open)
// 261226_0001 Wave 4a Unit G (T4a telemetry): the one-time neutral consent
// modal + the isolated anonymous daily-ping client. Excluded entirely in
// EMEBALA_TELEMETRY=OFF builds (EMEBALA_DISABLE_TELEMETRY).
#ifndef EMEBALA_DISABLE_TELEMETRY
#include "telemetry_client.hpp"
#include "telemetry_payload.hpp"
#include "ui/telemetry_consent_dialog.hpp"
#endif
#include "ui/gguf_model_manager_window.hpp" // REQ-048 R2-D: user .gguf model manager
#include "ui/model_download_dialog.hpp" // REQ-MD (260930_0004 D9): on-demand model download
#include "ui/user_language_dialog.hpp" // 261116_0003 P9b-3 U4a: the "내 언어 추가…" deferred dialog (U2)
#include "ui/user_language_manager_dialog.hpp" // 261116_0003 P9b-3 U4a: the "내 언어…" deferred dialog (U4b; the tray row is UserLangsGroup + "…")
#include "model_downloader.hpp"         // REQ-MD: missing-only predicate + plan
#include "ui/badge.hpp"
#include "ui/badge_transient.hpp" // REQ-013: transient drag-pair badge label flip
#include "ui/drag_icon.hpp"
#include "ui/dpi.hpp"
#include "ui/language_search_palette.hpp" // 261116_0003 P6c: kMsgOpenLanguagePalette consumer + picker open
#include "ui/theme.hpp"
#include "ui/d2d_context.hpp" // 261227 FR-W1-2: shared D2D/DWrite/WIC factory owner (wWinMain Init/Shutdown)
#include "ui/tooltip.hpp"
#include "ui/explain_popover_window.hpp" // 261226_0001 Wave 2 Unit E
#include "explain_coordinator.hpp"        // 261226_0001 Wave 2 Unit E
#include "ui/window_chrome.hpp" // 261226_0001 Wave 0.2 Unit C: dark chrome on the first-run sandbox card
#include "ui/translation_editor_window.hpp" // V10F L2 (261122_0002 P2-G): translation editor window contract
#include "ui/tray.hpp"
#include "worker.hpp"
#include "engine_host_registry.hpp" // REQ-045 P4-5: registry writer for user .gguf registration
#include "engine_client_policy_sync.hpp" // 261128_0001 (v0.10.11): the merge-only writer for the
#include "app_controller.hpp"


namespace emebalachat {
namespace {

using appcontext::EngineUnavailableModalRequest;
using appcontext::GgufCopyJob;
using appcontext::GgufCopyPhase;
using appcontext::GgufCopyResult;
using appcontext::LanguageSyncRequest;
using appcontext::PendingOpenAiParamStripEvent;

// 270101 WAVE-D Phase 3: these are the same objects main.cpp binds its own
// aliases to (AppContext owns the storage); the names are unchanged so the
// moved bodies below are byte-identical to their main.cpp originals.
auto& g_account_auth_flag = GAppContext().account_auth_flag;
auto& g_apply_language_change = GAppContext().apply_language_change;
auto& g_apply_openai_consent_origin = GAppContext().apply_openai_consent_origin;
auto& g_apply_openai_deleted = GAppContext().apply_openai_deleted;
auto& g_apply_openai_settings = GAppContext().apply_openai_settings;
auto& g_apply_system_theme_refresh = GAppContext().apply_system_theme_refresh;
auto& g_apply_ui_language = GAppContext().apply_ui_language;
auto& g_drain_user_language_probes = GAppContext().drain_user_language_probes;
auto& g_engine_modal_latched = GAppContext().engine_modal_latched;
auto& g_engine_modal_mu = GAppContext().engine_modal_mu;
auto& g_engine_modal_queue = GAppContext().engine_modal_queue;
auto& g_first_run_sandbox = GAppContext().first_run_sandbox;
auto& g_first_run_sandbox_hwnd = GAppContext().first_run_sandbox_hwnd;
auto& g_first_run_sandbox_success_target = GAppContext().first_run_sandbox_success_target;
auto& g_gguf_copy_busy = GAppContext().gguf_copy_busy;
auto& g_gguf_copy_complete = GAppContext().gguf_copy_complete;
auto& g_gguf_copy_thread = GAppContext().gguf_copy_thread;
auto& g_gguf_manager_load_failure_shown = GAppContext().gguf_manager_load_failure_shown;
auto& g_gguf_manager_offer_posted = GAppContext().gguf_manager_offer_posted;
auto& g_hControllerWnd = GAppContext().controller_wnd;
auto& g_hPowerWnd = GAppContext().power_wnd;
auto& g_hook_health_ticks = GAppContext().hook_health_ticks;
auto& g_lang_sync_mu = GAppContext().lang_sync_mu;
auto& g_lang_sync_queue = GAppContext().lang_sync_queue;
auto& g_on_session_end = GAppContext().on_session_end;
auto& g_open_gguf_model_manager = GAppContext().open_gguf_model_manager;
auto& g_open_user_lang_add = GAppContext().open_user_lang_add;
auto& g_open_user_lang_manager = GAppContext().open_user_lang_manager;
auto& g_openai_param_strip = GAppContext().openai_param_strip;
auto& g_openai_prompt_context = GAppContext().openai_prompt_context;
auto& g_pDragIcon = GAppContext().p_drag_icon;
auto& g_pHook = GAppContext().p_hook;
auto& g_pMouseHook = GAppContext().p_mouse_hook;
auto& g_pTooltip = GAppContext().p_tooltip;
auto& g_pTray = GAppContext().p_tray;
auto& g_pending_openai_param_strip_events = GAppContext().pending_openai_param_strip_events;
auto& g_pending_openai_param_strip_mu = GAppContext().pending_openai_param_strip_mu;
auto& g_refresh_builtin_model_state = GAppContext().refresh_builtin_model_state;
auto& g_request_explain_hotkey = GAppContext().request_explain_hotkey;
auto& g_system_theme_refresh_in_progress = GAppContext().system_theme_refresh_in_progress;
auto& g_tray_toggle_landed_tick = GAppContext().tray_toggle_landed_tick;
auto& g_tray_toggle_pending = GAppContext().tray_toggle_pending;
auto& g_tray_toggle_sequence_dblclk = GAppContext().tray_toggle_sequence_dblclk;
auto& g_screen_modal_depth = GAppContext().screen_modal_depth;
auto& s_openai_dialog_pending = GAppContext().openai_dialog_pending;
auto& s_pending_openai_cfg = GAppContext().pending_openai_cfg;
auto& s_pending_openai_profiles = GAppContext().pending_openai_profiles;

} // namespace (anon)

// 261227 FR-1 (R1 P3): process-lifetime slot, never destroyed (contract on
// GgufCopySlotState).
GgufCopySlotState& GgufCopySlot() {
    static GgufCopySlotState* const state = new GgufCopySlotState();
    return *state;
}

void ShowLocalEngineUnavailableModal(std::wstring_view title, std::wstring_view body,
                                     bool offer_model_download) {
    // 261226_0001 fix5b: both legs (the model-download consent dialog and the
    // dead-end notice) are screen-owning modals — hold the latch for the
    // whole call so the About rewatch row defers while either is up.
    const ScreenModalGuard modal_guard;
    // R1-24 (docs mining N3): an unresolvable store directory (DefaultModelsDir()
    // empty, i.e. LOCALAPPDATA absent) makes every transfer fail on
    // FetchAndInstallModel's first gate, and the dialog's own disk-space probe
    // is skipped when the directory is empty, so its consent page would offer a
    // [Download] button that cannot possibly succeed. Keep the historical
    // notice in that state instead of a dead-end offer.
    const bool store_dir_resolvable =
        !emebalachat::engine_host_registry::DefaultModelsDir().empty();
    if (offer_model_download && !emebalachat::modeldownloader::ModelFilePresent() &&
        store_dir_resolvable) {
        if (emebalachat::OfferModelDownload(nullptr)) {
            if (emebalachat::g_refresh_builtin_model_state) {
                emebalachat::g_refresh_builtin_model_state();
            }
            return; // installed (or already present) — no notice warranted
        }
        // Declined (or the dialog's own failure state was dismissed): no
        // dead-end notice for this beat.
        return;
    }
    UINT type = MB_OK | MB_ICONINFORMATION | MB_TOPMOST;
    if (DirectionForLocale(I18n::GetCurrentLocale()) == TextDirection::RTL) {
        type |= MB_RTLREADING; // mirror the REQ-208 privacy-notice RTL policy
    }
    ::MessageBoxW(nullptr, std::wstring(body).c_str(), std::wstring(title).c_str(), type);
}

void ReinstallHooksAfterLifecycleEvent(const char* reason, HWND debounce_wnd) {
    // KeyboardHook::Stop() joins the REQ-R06 async worker; if a double-Ctrl+C
    // translation is mid-flight (seconds), re-installing right now would
    // stall the GUI thread for its remainder. Defer: re-arm the debounce
    // timer once and retry after the body completes (bounded by the
    // inference itself - the worker is never stuck indefinitely).
    if (g_pHook && KeyboardHook::IsDoubleCtrlCBusy()) {
        ::SetTimer(debounce_wnd, kTimerHookReinstall, kHookReinstallDebounceMs, nullptr);
        return;
    }
    if (g_pHook) {
        if (!g_pHook->Reinstall()) {
            DIAG_F("MAIN/HookLifecycle/001: keyboard hook re-install failed after %s\n", reason);
        }
    }
    if (g_pMouseHook) {
        if (!g_pMouseHook->Reinstall()) {
            DIAG_F("MAIN/HookLifecycle/002: mouse hook re-install failed after %s\n", reason);
        }
    }
}

void DrainOpenAiParamStripOnGuiThread();
void HandleFirstRunSandboxCloseOnGuiThread();
void HandleFirstRunSandboxSuccessOnGuiThread();

LRESULT CALLBACK ControllerWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    // ---- REQ-R14: Sleep/Resume + Win+L session lifecycle ----
    if (ShouldReinstallHooksOnEvent(msg, wParam)) {
        // Coalesce bursts (RESUMEAUTOMATIC+RESUMESUSPEND, power+manual unlock):
        // one pending timer per window, refreshed by each event, fires ONE
        // reinstall. The debounce window is registered against the window that
        // saw the event so the reinstall (which also re-arms via that window on
        // a busy-worker deferral) uses the same timer owner.
        ::SetTimer(hwnd, kTimerHookReinstall, kHookReinstallDebounceMs, nullptr);
        return ::DefWindowProcW(hwnd, msg, wParam, lParam);
    }

    // ---- 270101 W1R-F-15: OS logoff/shutdown (WM_QUERYENDSESSION / WM_ENDSESSION) ----
    // The hidden top-level power sink is the controller surface that receives
    // the session-end pair (WM_QUERYENDSESSION goes to top-level windows; the
    // message-only controller never sees it). WM_QUERYENDSESSION answers TRUE:
    // this app never vetoes a logoff/shutdown (the DefWindowProcW default,
    // kept explicit so the contract is visible). WM_ENDSESSION with
    // wParam == TRUE (the session really is ending) runs the clean-shutdown
    // essentials through the wWinMain-published seam — config persist, tray
    // icon removal, diag_logger drain — so an OS logoff no longer bypasses
    // Section 12. Fail-soft: the OS terminates the process either way, so an
    // exception must never escape this WndProc. wParam == FALSE (session end
    // cancelled) and the message-only controller identity are no-ops.
    if (msg == WM_QUERYENDSESSION) {
        return TRUE;
    }
    if (msg == WM_ENDSESSION) {
        if (wParam != FALSE && hwnd == static_cast<HWND>(emebalachat::g_hPowerWnd)) {
            try {
                if (emebalachat::g_on_session_end) {
                    emebalachat::g_on_session_end();
                }
            } catch (const std::exception& e) {
                DIAG_F("MAIN/SessionEnd/001: session-end clean shutdown failed (%s)\n",
                       e.what());
            } catch (...) {
                DIAG_F("MAIN/SessionEnd/002: session-end clean shutdown failed (unknown)\n");
            }
        }
        return 0;
    }

    // ---- 261227 P2-05: central live theme/display broadcast router ----------
    // WM_SETTINGCHANGE (incl. the "ImmersiveColorSet" dark-mode toggle),
    // WM_THEMECHANGED, WM_SYSCOLORCHANGE and WM_DISPLAYCHANGE are delivered to
    // every TOP-LEVEL window: the message-only controller never sees them, the
    // hidden power sink (this SAME WndProc) does — so the sink is the one
    // central place to react (gated on hwnd == g_hPowerWnd; the message-only
    // controller cannot reach this arm).
    //   * badge: handles WM_DISPLAYCHANGE natively in its own WndProc.
    //   * settings hub / dialogs: native WM_THEMECHANGED + WM_SETTINGCHANGE
    //     arms in their own procs (settings_hub_window.cpp).
    //   * explain_popover: refreshed beside badge/about by the coordinator;
    //     WM_DPICHANGED is handled natively in its own WndProc.
    // Central action: re-apply the PERSISTED theme WITHOUT a second
    // config.json save (the hub's own OK path uses the same persist=false
    // route), so a system dark/light toggle or palette change lands on the
    // badge/tray/tooltip/about/drag-icon/explain-popover right after the
    // coalescing window below (261227 FR-W1-2).
    if ((msg == WM_SETTINGCHANGE || msg == WM_THEMECHANGED ||
         msg == WM_SYSCOLORCHANGE || msg == WM_DISPLAYCHANGE) &&
        hwnd == static_cast<HWND>(emebalachat::g_hPowerWnd)) {
        // 261227 FR-1 (R1 P3): EVERY WM_SETTINGCHANGE counts, and its lParam
        // is never dereferenced. lParam is untrusted broadcast payload - any
        // local process can post this message with an arbitrary pointer, and
        // the old lstrcmpW(lParam, L"ImmersiveColorSet") would fault on it
        // (the same SEC-ADJ contract every other band handler in this file
        // documents: external WPARAM/LPARAM are ignored entirely). The extra
        // refreshes for non-theme setting changes (locale/timezone) cost one
        // persisted-state re-apply and are harmless.
        // 261227 FR-W1-2 (W1R4-03): the old `theme_broadcast` flag was a
        // tautology (every message reaching this arm is one of the four) and
        // every message ran a full surface pass, so one logical toggle
        // (WM_THEMECHANGED + WM_SETTINGCHANGE + WM_SYSCOLORCHANGE) ran three.
        // Coalesce instead: SetTimer on the existing hwnd/id restarts the
        // pending timer, and the WM_TIMER arm fires ONE deferred pass
        // (persist=false seam, unchanged).
        // Re-entrancy guard: a running pass can synchronously deliver
        // WM_THEMECHANGED to re-styled windows; this arm must neither re-arm
        // the timer nor chase its own broadcasts while that pass is live.
        if (!g_system_theme_refresh_in_progress &&
            emebalachat::g_apply_system_theme_refresh) {
            ::SetTimer(hwnd, kTimerSystemThemeRefresh, kSystemThemeRefreshDebounceMs,
                       nullptr);
        }
        return ::DefWindowProcW(hwnd, msg, wParam, lParam);
    }

    if (msg == kMsgApplyLanguageSync) {
        // R6 Phase 1 (B3, plan §2.3): hook/worker-thread language mutations
        // marshal here so they run on the GUI thread through the same
        // ApplyLanguageChange coordinator as every other surface.
        // SEC-B5 (CWE-822 shatter fix): wParam/LPARAM are IGNORED entirely -
        // the message carries no payload anymore (always 0/0; any value an
        // external process posts is untrusted by design). Requests travel by
        // value through g_lang_sync_queue; this handler pops every pending
        // entry (per-item lock, so entries enqueued while an earlier one is
        // being applied are still consumed by this same wake-up) and applies
        // it on the GUI thread. With the coordinator retired (late message
        // after shutdown reset), entries are discarded — matching the old
        // free-without-apply semantics.
        for (;;) {
            LanguageSyncRequest req;
            {
                std::lock_guard<std::mutex> lk(g_lang_sync_mu);
                if (g_lang_sync_queue.empty()) {
                    break;
                }
                req = std::move(g_lang_sync_queue.front());
                g_lang_sync_queue.pop_front();
            }
            if (g_apply_language_change) {
                g_apply_language_change(
                    req.context, std::string_view{ req.source },
                    std::string_view{ req.target }, req.cycle, req.play_chime);
            }
        }
        return 0;
    }

    if (msg == emebalachat::kMsgUserLanguageProbeDone) {
        // 261116_0003 P9b-3 U3: a probe worker finished; drain the by-value
        // completion queue on the GUI thread (pure fold + the locked record
        // verb). SEC-B5 shape: wParam/LPARAM are IGNORED entirely (the payloads
        // travel through the service's own mutex-guarded deque); with the drain
        // retired (late message after shutdown), the handler is a no-op.
        if (emebalachat::g_drain_user_language_probes) {
            emebalachat::g_drain_user_language_probes();
        }
        return 0;
    }

    if (msg == kMsgEngineUnavailableModal) {
        // REQ-045 P4-8 (item 1, design §B + Tech Gate Item 6): the detached
        // bootstrap repair thread (and any other non-GUI producer) marshals the
        // "local engine unavailable" modal here so MessageBoxW runs on the GUI
        // thread. SEC-ADJ: wParam/LPARAM are IGNORED entirely (the wake-up
        // carries no payload — always 0/0; any value an external process posts
        // is untrusted by design). Requests travel by value through
        // g_engine_modal_queue; this handler pops every pending entry (per-item
        // lock, so entries enqueued while an earlier one is being applied are
        // still consumed by this same wake-up).
        //
        // REQ-047 D1 (design §A.4, Tech Gate §D1 #2) + P5-F1 (technical review
        // 175600 finding #1): the streak latch judgment lives HERE — the only
        // GUI-thread drain site — so producer threads (worker, drag icon,
        // tooltip re-translation, double Ctrl+C) never touch it. Producers
        // enqueue unconditionally; the drain applies the policy:
        //   * success sentinel (empty title+body)  -> clear the latch
        //     (a later recurrence re-arms the modal)
        //   * strict-failure request + latch clear -> show + latch
        //   * strict-failure request + latch set   -> drop (suppressed re-arm)
        // every-trigger WITH streak-latch, per design §A.4.
        for (;;) {
            EngineUnavailableModalRequest req;
            {
                std::lock_guard<std::mutex> lk(g_engine_modal_mu);
                if (g_engine_modal_queue.empty()) {
                    break;
                }
                req = std::move(g_engine_modal_queue.front());
                g_engine_modal_queue.pop_front();
            }
            if (req.title.empty() && req.body.empty()) {
                // Success sentinel: the translation path recovered (a non-empty
                // result arrived after a streak of strict local failures).
                // Clear the latch so a LATER recurrence re-arms the modal.
                emebalachat::g_engine_modal_latched = false;
                DIAG_F("MAIN/EngineModal/010: translation recovered; streak latch cleared\n");
                continue;
            }
            if (emebalachat::g_engine_modal_latched) {
                if (!req.offer_model_download) {
                    // REQ-047 P5-F1: the failure this modal describes is still
                    // unresolved — suppress the re-arm (design §A.4 every-trigger
                    // + streak-latch). Judged HERE, on the GUI thread; producers
                    // enqueue unconditionally.
                    DIAG_F("MAIN/EngineModal/030: strict failure while latched; modal suppressed\n");
                    continue;
                }
                // 260930_0004 D9 (fix): a model-download OFFER bypasses the
                // streak latch. The latch predates the offer (REQ-047 D1) and
                // cannot clear while the pinned model is absent — the success
                // sentinel needs a successful translation, which is impossible
                // in exactly the state the offer targets — so without this
                // exemption the user's explicit Built-in-LocalLLM pick (and the
                // post-grace boot offer) would be dropped silently forever.
                // The latch is STILL set below: it keeps streak-suppressing
                // interleaved STRICT failures only — it does NOT coalesce
                // offers (live-verified: two queued offers each delivered a
                // consent). Every explicit pick re-shows the consent dialog.
            }
            emebalachat::g_engine_modal_latched = true; // modal about to show
            ShowLocalEngineUnavailableModal(req.title, req.body,
                                            req.offer_model_download);
        }
        return 0;
    }

    if (msg == kMsgOpenOpenAiSettings) {
        // REQ-047 D3 (design §C.2 안 C-1, Tech Gate §D3 #4): open the OpenAI
        // settings dialog AFTER the TrackPopupMenuEx modality has fully torn
        // down. wParam/LPARAM are IGNORED entirely (pure (0,0) wake-up, same
        // SEC-ADJ contract as kMsgEngineUnavailableModal — any value an
        // external process posts is untrusted by design); the pending config
        // snapshot travels in the GUI-thread store s_pending_openai_cfg.
        // return 0 is MANDATORY (Tech Gate 반영사항 #4) — falling through to
        // DefWindowProc would break the modal-open contract.
        emebalachat::s_openai_dialog_pending = false;   // release the latch FIRST so a
                                                        // re-post during the dialog is legal
        OpenAiConfig edited = emebalachat::s_pending_openai_cfg.value_or(OpenAiConfig{});
        emebalachat::s_pending_openai_cfg.reset();
        // 261122_0001 B-U5 (design-pick item 4): consume the profile library
        // snapshot the tray dispatch seeded next to the openai block. The move
        // gives the fold its own deep copy: the pending slot is single-use and
        // the tray site already copied the vector out of the AppConfig, so no
        // alias to the live library survives. The dialog then takes its own
        // working copy from this fold input.
        emebalachat::OpenAiProfilesFold profiles_fold;
        if (emebalachat::s_pending_openai_profiles.has_value()) {
            profiles_fold.profiles = std::move(*emebalachat::s_pending_openai_profiles);
        }
        emebalachat::s_pending_openai_profiles.reset();
        // REQ-051 (Symptom D): the tri-state dialog — kCancelled/kSaved keep
        // the pre-REQ-051 wrapper's byte-identical behavior (the bool wrapper
        // still maps kDeleted -> false for any remaining caller); kDeleted is
        // dispatched to its own reconcile seam below.
        // 261116_0003 P9c-1c: the declaration-aware entry also hands the
        // checklist fold out (declaration); it is adopted on the owning config
        // by g_apply_openai_settings, never persisted here — this handler
        // cannot name the app's AppConfig.
        // 261122_0001 B-U5: the library-aware entry also hands the profile
        // fold out (profiles_fold); the identical single-writer contract — the
        // staged library is adopted on the owning config by
        // g_apply_openai_settings BEFORE its save, never persisted here.
        emebalachat::OpenAiDeclaredLanguagesFold declaration;
        // V10F-R1 F-17: the http-consent origin channel (in/out). IN: the
        // persisted scope seeds the dialog's consent record at
        // WM_INITDIALOG (the handler cannot name wWinMain's AppConfig, so the
        // seed value travels in this buffer; empty = the dialog falls back to
        // reading the persisted file itself). OUT: on kSaved it holds the
        // scope the dialog recorded, which g_apply_openai_settings persists
        // through the locked verb; on kDeleted it is ignored (that seam
        // clears the origin itself).
        std::string consent_origin_scope;
        // 261205_0002 fix round 1 (R1-01): thread the LIVE AppConfig and its
        // single save callback into the dialog's prompt context (the seam
        // supplies both — this handler cannot name wWinMain's config), so the
        // shared preset bank's Save-current/Clear use the caller's writer
        // instead of a shadow file I/O pair inside the dialog.
        emebalachat::OpenAiProfilePromptContext prompt_context;
        if (g_openai_prompt_context) {
            prompt_context = g_openai_prompt_context();
        }
        const emebalachat::OpenAiSettingsOutcome openai_outcome =
            emebalachat::ShowOpenAiSettingsDialogEx(
                /*parent=*/emebalachat::g_hControllerWnd, edited, declaration, profiles_fold,
                &consent_origin_scope, prompt_context);
        if (openai_outcome == emebalachat::OpenAiSettingsOutcome::kCancelled) {
            // Cancel: engine untouched, refresh the tray check mark back.
            // No declaration is adopted (declaration.edited is false): the
            // user's live declaration must survive a cancelled dialog.
            // 261122_0001 B-U5: no profile library is adopted either — the
            // seam receives nullptr for the fold (double-guard: the dialog
            // also reported it unedited), so the stored library survives a
            // cancelled dialog untouched. V10F-R1 F-17: the consent origin is
            // adopted on the saved path only, so a cancelled grant attempt
            // leaves the stored scope untouched too.
            DIAG_F("MAIN/on_select_engine/003: openai settings cancelled; engine unchanged\n");
            if (g_apply_openai_settings) {
                g_apply_openai_settings(edited, /*saved=*/false, nullptr, nullptr);
            }
            return 0;
        }
        if (openai_outcome == emebalachat::OpenAiSettingsOutcome::kSaved) {
            // V10F-R1 F-17: persist the consent origin FIRST (the locked verb,
            // no save of its own) so the g_apply_openai_settings save below is
            // the single persist that carries it.
            if (g_apply_openai_consent_origin) {
                g_apply_openai_consent_origin(consent_origin_scope);
            }
            if (g_apply_openai_settings) {
                // P9c-1c: pass the folded declaration (possibly EMPTY = the
                // user cleared the declaration, which must remove the key
                // from the file) so the owning config applies it before it
                // saves. `edited` guards the "nothing was folded" contract.
                // 261122_0001 B-U5: pass the profile fold the same way — the
                // owning config adopts the staged library (only when the
                // dialog actually staged one) before the SAME single save.
                g_apply_openai_settings(
                    edited, /*saved=*/true,
                    declaration.edited ? &declaration.declared_languages : nullptr,
                    &profiles_fold);
            }
            return 0;
        }
        // kDeleted: the dialog already cleared + persisted the five openai
        // fields through its own read-modify-write (engine_type untouched by
        // construction). Reconcile the SAME cleared block into the in-memory
        // config + runtime engine so the unconditional exit save cannot
        // resurrect the deleted settings; NO engine switch (the frozen
        // user scope: settings only, engine selection unchanged).
        // 261122_0001 B-U5 (design-pick item 4): the staged profile fold is
        // deliberately NOT applied on this branch — REQ-051 [설정 삭제]
        // preserves the stored profile library (the dialog reports the fold
        // unedited here, and this branch never names it). 261122_0001 fix-A2
        // (R1-01) carve-out, applied inside the seam: entries that MIRROR the
        // deleted block (same key pair, or the synthesizer's base_url/model
        // identity when the block is keyless) are retired with it, so the
        // credential cannot be re-adopted from the library.
        DIAG_F("MAIN/on_select_engine/004: openai settings deleted; engine selection unchanged\n");
        if (g_apply_openai_deleted) {
            g_apply_openai_deleted(edited);
        }
        return 0;
    }

    if (msg == kMsgOpenGgufManager) {
        // REQ-048 R2-D: open the user-.gguf model manager AFTER the
        // TrackPopupMenuEx modality has fully torn down. wParam/LPARAM are
        // IGNORED entirely (pure (0,0) wake-up, same SEC-ADJ contract as
        // kMsgOpenOpenAiSettings). No coalescing latch is needed for the tray
        // producer: the only producer is the tray dispatch on this GUI
        // thread, and a modal dialog blocks that thread's message handling,
        // so a second open cannot be posted while one is up. The open + tray
        // refresh travels through g_open_gguf_model_manager (the wWinMain
        // lambda), so this handler never names config/engine/refresh_tray.
        // V10F E2 (261122_0002 P3-C4 wave B): a SECOND producer now exists:
        // the worker-thread LocalModelMissing offer helper
        // (RequestModelMissingOfferOrModal) posts through the same wake-up,
        // coalesced by its own producer-side atomic. That latch is released
        // HERE, AFTER the modal lambda returns: while the dialog runs the
        // worker can only coalesce. 261123_0001 (Bug A): the SESSION-scoped
        // load-failure latch (g_gguf_manager_load_failure_shown) is NEVER
        // released here — a later file-missing failure re-opens the manager,
        // while a later load-failure failure degrades to the tooltip hint.
        // The during-modal coalescing contract is unchanged.
        // return 0 is MANDATORY by the same contract as the OpenAI handler —
        // falling through to DefWindowProc would break the modal-open flow.
        if (g_open_gguf_model_manager) {
            g_open_gguf_model_manager();
        }
        g_gguf_manager_offer_posted.store(false, std::memory_order_release);
        return 0;
    }

    if (msg == kMsgOpenUserLangAdd) {
        // 261116_0003 P9b-3 U4a: open the add-language dialog (U2) AFTER the
        // TrackPopupMenuEx modality has fully torn down. wParam/LPARAM are
        // IGNORED entirely (pure (0,0) wake-up, same SEC-ADJ contract as
        // kMsgOpenGgufManager — any value an external process posts is
        // untrusted by design). No coalescing latch is needed (the identical
        // reasoning as the manager handler): the only producer is the tray
        // dispatch on this GUI thread, and the modal dialog blocks that
        // thread's message handling, so a second open cannot be posted while
        // one is up. The dialog open + the persist-on-kAdded + the tray
        // refresh travel through g_open_user_lang_add (the wWinMain lambda),
        // so this handler never names config/probe_service/refresh_tray.
        // return 0 is MANDATORY by the same contract as the manager handler —
        // falling through to DefWindowProc would break the modal-open flow.
        if (g_open_user_lang_add) {
            g_open_user_lang_add();
        }
        return 0;
    }

    if (msg == account::kMsgOpenAccountDialog) {
        // 261226_0001 Wave 3 Unit F (T3-Auth, blueprint §3.4.7): THE single
        // flag-gated open for the auth dialog. Produced by the Hub Tab 4
        // sign-in entry (and only there in v0.10.14); wParam/LPARAM are
        // IGNORED (pure (0,0) wake-up, same SEC-ADJ contract as the dialog
        // arms above — any value an external process posts is untrusted).
        // With config.account_auth_enabled false this handler does NOTHING:
        // no dialog, no loopback listener, no network (zero surface).
        // return 0 is MANDATORY (never fall through to DefWindowProc).
        if (g_account_auth_flag && g_account_auth_flag()) {
            // 261226_0001 fix5b: the auth dialog runs a nested modal pump on
            // this thread; hold the screen-modal latch while it owns the
            // screen (the About rewatch row defers).
            const ScreenModalGuard modal_guard;
            emebalachat::ShowAccountAuthDialog(emebalachat::g_hControllerWnd);
        } else {
            DIAG_F("MAIN/Account/001: auth dialog request dropped (flag OFF)\n");
        }
        return 0;
    }

    if (msg == account::kMsgAccountStateChanged) {
        // 261226_0001 Wave 3 Unit F: the manager's completion broadcast.
        // Re-seed the Hub Tab 4 account section (if the hub is live) and
        // forward to the auth dialog (if it is up). Both are no-ops when the
        // surface is absent. Pure (0,0) wake-up contract as above.
        emebalachat::RefreshLiveAccountSection();
        emebalachat::NotifyAccountAuthDialogOfStateChange();
        // 261230: sign-in/out also updates every non-hub gated surface on
        // the GUI thread; the configured Explain mode remains stored.
        if (emebalachat::g_pDragIcon) {
            emebalachat::g_pDragIcon->SetExplainAllowed(
                account::AccountManager::Instance().FeaturesGateOpen());
        }
        if (emebalachat::g_pTooltip) {
            emebalachat::g_pTooltip->SetExplainEnabled(
                account::AccountManager::Instance().FeaturesGateOpen());
        }
        if (emebalachat::g_pTray) {
            emebalachat::g_pTray->SetBackTranslationAllowed(
                account::AccountManager::Instance().FeaturesGateOpen());
        }
        return 0;
    }

    if (msg == kMsgTelemetryStateChanged) {
        // 261226_0001 Wave 4a remediation P1-3: the telemetry sender finished
        // an attempt (posted from the background thread; a confirmed 2xx has
        // already updated + persisted the last-sent date). Refresh the live
        // Hub Tab 4 last-sent row on the GUI thread. Pure (0,0) wake-up; a
        // no-op when the hub is not open.
        emebalachat::RefreshLiveTelemetrySection();
        return 0;
    }

    if (msg == kMsgOpenUserLangManager) {
        // 261116_0003 P9b-3 U4a: open the user-language manager dialog (U4b)
        // AFTER the TrackPopupMenuEx modality has fully torn down — the
        // identical contract as the add handler above (pure (0,0) wake-up, no
        // latch, the wWinMain lambda owns the open + the persist-on-kChanged +
        // the tray refresh). return 0 is MANDATORY on every path.
        if (g_open_user_lang_manager) {
            g_open_user_lang_manager();
        }
        return 0;
    }

    if (msg == kMsgOpenLanguagePalette) {
        // 261116_0003 P6c: the CONSUMER for the tray's two picker surfaces
        // (PR6-32). The tray's four "검색…" rows post this deferred open after
        // the TrackPopupMenuEx dispatch (tray.cpp ID_TRAY_SEARCH_* arms); until
        // this arm landed, the wake-up had no handler, the latch stranded on
        // the first click of a process, and every later click coalesced — the
        // picker never opened on ANY surface. wParam/LPARAM are IGNORED
        // entirely (pure (0,0) wake-up, same SEC-ADJ contract as the three
        // dialog arms above — any value an external process posts is untrusted
        // by design); the pending request travels in the picker module's
        // per-surface GUI-thread latch. return 0 is MANDATORY on every path.
        //
        // PR5-04(a): the arm is fail-closed on the GUI-thread guard — it
        // compares the controller window's owning thread id against the
        // current thread and drops with one diagnostic line on a mismatch.
        // The guard is defence-in-depth: dispatch into this WndProc is
        // expected to run on the controller's own thread (the producers post,
        // never send), so the compare is expected to HOLD — the P6c-3 pin
        // kills the guard's REMOVAL, not an attainable foreign-thread
        // delivery. No re-post on this path either: bouncing the message back
        // to ourselves could loop on a poisoned queue.
        const DWORD gui_tid = ::GetWindowThreadProcessId(hwnd, nullptr);
        if (gui_tid != ::GetCurrentThreadId()) {
            DIAG_LOG("UI", "lang_palette_controller_wake result=foreign_thread tid=%lu",
                     static_cast<unsigned long>(::GetCurrentThreadId()));
            return 0;
        }
        // 261116_0003 P6c fix round (PR6-42, adjudicated fix (a)): a wake-up
        // delivered while a picker is ALREADY open arrives NESTED — the open
        // picker's own hand-rolled modal loop pumps every message on this
        // thread (GetMessageW(nullptr)), so a second "검색…" post that lands
        // during the loop is dispatched HERE. Taking the latch before showing
        // would consume a request the picker module's single-instance guard
        // then refuses to show (lang_palette_open result=already_open): the
        // PR6-42 silent drop. The nested delivery therefore LEAVES ITS
        // REQUEST LATCHED (nothing taken, nothing lost) and exits; the arm
        // whose show() owns the running loop drains the latch after its popup
        // closes and serves the deferred request then (the loop below).
        // The ACTUAL guarantee, stated without overstatement: a request
        // posted while a picker is open is served by the draining arm right
        // after that picker closes — not while the first picker is still up
        // (a modal picker is never nested), and not by waiting for a future
        // unrelated delivery (a same-surface post while one is latched
        // coalesces WITHOUT a new wake-up, so only the drain makes the
        // deferred request deterministic). The latched request survives a
        // cancel of the first picker: it was never shown, so it is still
        // owed. Residual (accepted): if the OPEN picker belongs to the other
        // consumer (the tooltip's pill arm), this arm's drain still runs but
        // the other arm owns the loop — the request stays latched until the
        // next controller delivery; reaching that state requires posting a
        // tray request while the tooltip's picker is up, which the
        // click-outside dismissal ordering makes unreachable in practice.
        if (LanguagePickerShowing()) {
            DIAG_LOG("UI", "lang_palette_controller_wake result=deferred_while_open");
            return 0;
        }
        // PR6-32: the latch is per-surface and the wake-up carries no payload,
        // so all three tray-owned slots are polled (TrayTyping first,
        // TrayTooltip second, TrayUiLanguage third; a take on an empty slot
        // consumes nothing). The loop IS the
        // PR6-42 drain: pass 1 serves this delivery's own request, and each
        // later pass re-takes whatever a nested delivery left latched while
        // the previous pass's picker was open.
        bool first_pass = true;
        for (;;) {
            std::optional<language_palette::PickerInit> init =
                TakeDeferredLanguagePaletteOpen(language_palette::PickerSurface::TrayTyping);
            if (!init.has_value()) {
                init = TakeDeferredLanguagePaletteOpen(
                    language_palette::PickerSurface::TrayTooltip);
            }
            // 261119_0001 P6-U5: the third tray-owned slot — the UI-language
            // picker's latched request (tray.cpp ID_TRAY_UILANG_SEARCH arm).
            if (!init.has_value()) {
                init = TakeDeferredLanguagePaletteOpen(
                    language_palette::PickerSurface::TrayUiLanguage);
            }
            if (!init.has_value()) {
                if (first_pass) {
                    // Empty latch on a real delivery: an orphan wake-up (a
                    // previous consumer already took the request, or a
                    // foreign process posted the id). Exactly one diagnostic
                    // line; no picker, no dispatch. A LATER pass exits
                    // silently — an empty latch after a served request is the
                    // normal drain end, not an orphan.
                    DIAG_LOG("UI", "lang_palette_controller_wake result=orphan_wakeup");
                }
                break;
            }
            first_pass = false;
            // PR6-32 defence-in-depth: the per-surface slots already make a
            // foreign request impossible by construction (a TooltipPill post
            // lands in the pill slot, which this handler never takes — the
            // tooltip's own arm consumes it). The ownership check below stays
            // anyway as the belt-and-braces twin of the tooltip arm's PR6-29
            // check: if either consumer's take is ever regressed to a
            // cross-surface take, the wrong-pair dispatch is still refused
            // here. One diagnostic line, drop.
            // 261119_0001 P6-U5: the ownership guard widens to the third
            // tray-owned surface — a latched TrayUiLanguage request is owned by
            // this arm exactly like the two translation surfaces.
            if (init->surface != language_palette::PickerSurface::TrayTyping &&
                init->surface != language_palette::PickerSurface::TrayTooltip &&
                init->surface != language_palette::PickerSurface::TrayUiLanguage) {
                DIAG_LOG("UI", "lang_palette_controller_wake result=surface_mismatch surface=%d",
                         static_cast<int>(init->surface));
                return 0;
            }
            // PR5-03: the focus choreography the tooltip's picker arm runs —
            // back up the foreground owner BEFORE the modal picker, restore
            // it after, guarded by the same liveness check (the hidden
            // controller window is never a foreground candidate, so nothing
            // is set foreground here). Re-captured per drain pass: each
            // served request opens its own modal picker.
            HWND hwndPrev = ::GetForegroundWindow();
            // No anchor is latched on the tray path: the tray's TrackPopupMenuEx
            // lives at the cursor and leaves no persistent rect behind, so the
            // picker anchors at the current cursor position — the nullptr-anchor
            // contract, the same screen geometry the just-dismissed menu used.
            const LanguagePickerResult picked =
                ShowLanguageSearchPalette(emebalachat::g_hControllerWnd, *init, nullptr);
            if (hwndPrev && hwndPrev != hwnd && ::IsWindow(hwndPrev)) {
                ::SetForegroundWindow(hwndPrev);
            }
            // 261119_0001 P6-U5: the UI-language surface (PickerSurface::
            // TrayUiLanguage) commits a REGISTRY code, not a name_en. The code
            // is dispatched VERBATIM (261119_0001 FIX-R1 R1-07): the planner
            // owns validation AND canonicalization, matching authored codes
            // case-insensitively ("KO" -> "ko", "ZH-CN" -> "zh-CN") and
            // "AUTO" through its own auto branch, while an unknown code is
            // refused fail-closed. Coercing here through StringToLocale would
            // re-introduce its English fallback and hand the planner "en" for
            // any unknown code, bypassing that refusal.
            // g_apply_ui_language is published from wWinMain's
            // on_select_ui_language body (one planner, one persist, one
            // refresh). A cancel / click-outside dismissal (committed == false)
            // dispatches NOTHING here.
            if (picked.committed &&
                picked.surface == language_palette::PickerSurface::TrayUiLanguage) {
                if (g_apply_ui_language) {
                    g_apply_ui_language(picked.code);
                }
            }
            // The translation dispatch below owns every OTHER committed
            // surface; the UI-language surface is excluded above so a single
            // commit can never double-dispatch through both paths.
            if (picked.committed &&
                picked.surface != language_palette::PickerSurface::TrayUiLanguage) {
                // (surface, role) -> the existing tray callback routing, verbatim:
                //   TrayTyping  -> LanguageContext::Type  (the typing pair)
                //   TrayTooltip -> LanguageContext::Drag   (the drag pair)
                //   Source role -> ApplyLanguageChange(ctx, name_en, {})
                //   Target role -> ApplyLanguageChange(ctx, {}, name_en)
                // The surface/role are the picker's COMMIT-TIME echoes (a Tab flip
                // before committing moves the pick to the flipped role), and the
                // payload is the registry row's name_en — byte-identical to the
                // same pick made in the flat menu (PickerState::PayloadOf's
                // contract), so no second dispatch path exists. A cancel /
                // click-outside dismissal (committed == false) dispatches NOTHING.
                const bool typing =
                    (picked.surface == language_palette::PickerSurface::TrayTyping);
                const LanguageContext ctx =
                    typing ? LanguageContext::Type : LanguageContext::Drag;
                if (picked.role == language_palette::PickerRole::Source) {
                    if (g_apply_language_change) {
                        g_apply_language_change(ctx, picked.name_en, std::string_view{},
                                                false, false);
                    }
                } else {
                    if (g_apply_language_change) {
                        g_apply_language_change(ctx, std::string_view{}, picked.name_en,
                                                false, false);
                    }
                }
            }
        }
        return 0;
    }

    if (msg == WM_TIMER) {
        if (wParam == kTimerTrayToggle) {
            // 260922_0001 A1: the debounce window elapsed with no double-click
            // following -> this was a genuine single click, toggle the engine.
            const TrayToggleDecision decision = TrayToggleDebounceStateMachine(
                TrayToggleEvent::kTimerExpired, g_tray_toggle_pending,
                g_tray_toggle_sequence_dblclk);
            g_tray_toggle_pending = decision.timer_pending;
            g_tray_toggle_sequence_dblclk = decision.sequence_dblclk;
            ::KillTimer(hwnd, kTimerTrayToggle);
            if (decision.action == TrayToggleAction::kToggleNow && g_pHook) {
                g_pHook->ToggleActive();
                g_tray_toggle_landed_tick = ::GetTickCount64();
            }
            return 0;
        }
        if (wParam == kTimerSystemThemeRefresh) {
            // 261227 FR-W1-2 (W1R4-03): the coalesced theme/display broadcast
            // burst went quiet — ONE surface pass per user action. persist=false
            // is preserved (the published seam re-applies the persisted theme
            // without saving). The re-entrancy guard (shared with the arming
            // arm) keeps a pass's own broadcasts from re-entering.
            ::KillTimer(hwnd, kTimerSystemThemeRefresh);
            if (!g_system_theme_refresh_in_progress &&
                emebalachat::g_apply_system_theme_refresh) {
                SystemThemeRefreshGuard theme_refresh_guard;
                emebalachat::g_apply_system_theme_refresh();
            }
            return 0;
        }
        if (wParam == kTimerHookReinstall) {
            ::KillTimer(hwnd, kTimerHookReinstall);
            ReinstallHooksAfterLifecycleEvent("resume/unlock", hwnd);
            return 0;
        }
        if (wParam == kTimerHookHealth) {
            // Watchdog: thread-death detection (a dead hook thread leaves
            // IsHealthy false; a live-but-silently-removed hook cannot be
            // detected from user mode, hence the event-driven full reinstall).
            const bool periodic_due = PeriodicHookReinstallTick(g_hook_health_ticks);
            const bool callback_spike = g_pHook && g_pHook->IsDesiredRunning() &&
                                        g_pHook->ConsumeCallbackSpike();
            const bool keyboard_reinstall = g_pHook && ShouldHookWatchdogReinstall(
                g_pHook->IsDesiredRunning(),
                g_pHook->IsRunning(),
                g_pHook->IsHealthy(),
                periodic_due,
                callback_spike);
            const bool mouse_reinstall = g_pMouseHook && ShouldHookWatchdogReinstall(
                g_pMouseHook->IsDesiredRunning(),
                g_pMouseHook->IsRunning(),
                g_pMouseHook->IsHealthy(),
                periodic_due,
                false);
            if (callback_spike) {
                DIAG_F("MAIN/HookLifecycle/005: keyboard callback spike >200ms; reinstalling\n");
                ReinstallHooksAfterLifecycleEvent("callback spike", hwnd);
            } else if (keyboard_reinstall || mouse_reinstall) {
                const bool unhealthy =
                    (g_pHook && g_pHook->IsDesiredRunning() &&
                     (!g_pHook->IsRunning() || !g_pHook->IsHealthy())) ||
                    (g_pMouseHook && g_pMouseHook->IsDesiredRunning() &&
                     (!g_pMouseHook->IsRunning() || !g_pMouseHook->IsHealthy()));
                if (unhealthy) {
                    DIAG_F("MAIN/HookLifecycle/003: health watchdog detected dead hook thread; reinstalling\n");
                    ReinstallHooksAfterLifecycleEvent("health check", hwnd);
                } else {
                    // 261227 P2-04 (audit §2.3): the ROUTINE periodic refresh
                    // (healthy hooks, 5-min cadence) now reinstalls IN PLACE via
                    // ReinstallHookOnly() — unit W0-A posts WM_APP+1 to the
                    // existing hook pump thread so only the HHOOK handle cycles,
                    // without tearing down the 4 hook threads or joining
                    // hotkey_fx_worker_ (the stall was 20ms..2000ms+ on the GUI
                    // thread). The full stop/start
                    // ReinstallHooksAfterLifecycleEvent("periodic self-heal", hwnd)
                    // path is RETIRED for the healthy case and kept ONLY for the
                    // !IsHealthy() branch above. (The retired literal stays in
                    // this comment: tests/run_tests.cpp pins it, R1-15b.)
                    DIAG_F("MAIN/HookLifecycle/004: periodic hook self-heal reinstall "
                           "(every %lu min)\n",
                           static_cast<unsigned long>(kHookPeriodicReinstallMs / 60000u));
                    // The healthy periodic refresh cycles BOTH hooks. The
                    // keyboard half posts its in-place message to the existing
                    // keyboard pump; the mouse half uses the mirrored
                    // MouseHook::ReinstallHookOnly (261227 FR-1, R1 P2) - the
                    // pre-FR-1 code computed mouse_reinstall and dropped it, so
                    // a silently removed WH_MOUSE_LL had lost its only
                    // recovery path (R1-15b applies to both hook ids). Either
                    // call alone covers its own hook, so a mouse-only due tick
                    // still heals the mouse hook. Both are guarded because one
                    // hook may be legitimately absent in this configuration.
                    if (g_pHook) {
                        g_pHook->ReinstallHookOnly();
                    }
                    if (g_pMouseHook) {
                        g_pMouseHook->ReinstallHookOnly();
                    }
                }
            }
            return 0;
        }
    }

    if (msg == WM_HOTKEY) {
        // 261226_0001 Wave 2 Unit E: the selection-explain hotkey. Unset =>
        // the hotkey was never registered, so this arm is unreachable.
        if (static_cast<int>(wParam) == kExplainHotkeyId && g_request_explain_hotkey) {
            // 261230 (account differentiation): a closed feature gate ignores
            // the hotkey message entirely — no explain request is submitted
            // (the key is a registered hotkey, so there is nothing to pass
            // through; silent drop is the correct gated behavior).
            if (!account::AccountManager::Instance().FeaturesGateOpen()) {
                return 0;
            }
            g_request_explain_hotkey();
            return 0;
        }
    }

    if (msg == SystemTray::WM_TRAY_APPLY_STATUS) {
        // 261209_0001 U8: the hook/fx-thread UpdateStatus stores an immutable
        // TrayDisplaySnapshot in the tray's own mutex-guarded pending slot and
        // posts this pure (0,0) wake-up; the shell icon, hover tip and HICON
        // are touched ONLY here, on the GUI thread (SystemTray::ApplyPending-
        // Status is the single nid_/HICON/Shell_NotifyIcon owner). wParam/
        // LPARAM are IGNORED entirely (SEC-ADJ contract: any value an external
        // process posts is untrusted by design; the payload travels by value
        // through the tray). A late wake-up after shutdown is a harmless no-op
        // (Destroy dropped the pending slot; g_pTray is cleared at teardown).
        // return 0 is MANDATORY on every path.
        if (g_pTray) {
            g_pTray->ApplyPendingStatus();
        }
        return 0;
    }

    if (msg == SystemTray::WM_TRAYICON) {
        if (lParam == WM_RBUTTONUP) {
            if (g_pTray) {
                g_pTray->ShowContextMenu();
            }
            return 0;
        } else if (lParam == WM_LBUTTONUP) {
            // V10F BUG-02: route the single click through the debounce state
            // machine (the 260922_0001 A1 contract) instead of toggling
            // immediately — the immediate toggle made EVERY double-click also
            // flip the engine before the badge-visibility arm could cancel it.
            // The arm is kTimerTrayToggle for GetDoubleClickTime(); the
            // WM_TIMER handler above performs ToggleActive() only when the
            // dblclk arm has not cancelled the pending arm first.
            const TrayToggleDecision decision = TrayToggleDebounceStateMachine(
                TrayToggleEvent::kLeftButtonUp, g_tray_toggle_pending,
                g_tray_toggle_sequence_dblclk);
            g_tray_toggle_pending = decision.timer_pending;
            g_tray_toggle_sequence_dblclk = decision.sequence_dblclk;
            if (decision.action == TrayToggleAction::kArmTimer) {
                // 261226_0001 T1-IA (locked D6): the arm is capped at 300ms.
                ::SetTimer(hwnd, kTimerTrayToggle,
                           TrayToggleArmMs(::GetDoubleClickTime()), nullptr);
            }
            return 0;
        } else if (lParam == WM_LBUTTONDBLCLK) {
            // 260922_0001 A1: cancel the pending engine toggle, then keep the
            // original badge-visibility behavior.
            const TrayToggleDecision decision = TrayToggleDebounceStateMachine(
                TrayToggleEvent::kLeftButtonDblClk, g_tray_toggle_pending,
                g_tray_toggle_sequence_dblclk);
            g_tray_toggle_pending = decision.timer_pending;
            g_tray_toggle_sequence_dblclk = decision.sequence_dblclk;
            ::KillTimer(hwnd, kTimerTrayToggle);
            // F-01: the pair commits exactly ONE action. If the capped arm
            // already toggled inside the OS window, this second click adds
            // nothing (the old code ran the badge flip on top of it).
            const ULONGLONG now = ::GetTickCount64();
            const bool adds = TrayDoubleClickAddsAction(
                g_tray_toggle_landed_tick != 0,
                g_tray_toggle_landed_tick == 0
                    ? 0
                    : static_cast<unsigned long long>(now -
                                                      g_tray_toggle_landed_tick),
                static_cast<unsigned long long>(::GetDoubleClickTime()));
            g_tray_toggle_landed_tick = 0;
            if (adds && g_pTray) {
                g_pTray->ToggleBadgeVisibility();
            }
            return 0;
        }
    }

    // ---- 261226_0001 Wave 0.2 Unit C review remediation (P2-6/P2-9) --------
    // GUI-thread drains for the foreign-thread requests of the v0.10.14 P0
    // polish surfaces. SEC-ADJ shape: wParam/LPARAM are IGNORED entirely (the
    // wake-ups carry no payload; any value an external process posts is
    // untrusted by design) — the actual data travels by value through
    // mutex-guarded queues / atomics and is validated HERE, on the GUI thread,
    // where the authoritative HWND/state live.
    if (msg == kMsgOpenAiParamStrip) {
        // P2-9: the OpenAI client's observer (worker thread) queued a
        // parameter-strip event; ObserveStrip + the hint surface run here.
        DrainOpenAiParamStripOnGuiThread();
        return 0;
    }
    if (msg == kMsgFirstRunSandboxClose) {
        // P2-6: hook Esc / mouse outside-click asked to close the first-run
        // sandbox card; validate the live HWND on the GUI thread.
        HandleFirstRunSandboxCloseOnGuiThread();
        return 0;
    }
    if (msg == kMsgFirstRunSandboxSuccess) {
        // P2-6: the worker Ok callback stored its BusyTargetHwnd() and posted
        // this wake-up; HandleFirstRunSandboxSuccessOnGuiThread validates it
        // against the sandbox window and posts the sandbox-private message.
        HandleFirstRunSandboxSuccessOnGuiThread();
        return 0;
    }
    if (msg == kMsgGgufCopyProgress) {
        // 261227 P1-03: value-only progress scalar from the registration
        // copy worker (SEC-ADJ — the whole percent rides the low WORD of
        // wParam; no pointer crosses PostMessageW). The GGUF manager
        // window's progress-bar / status consumption is its own unit's
        // Wave-1 work; until then this stays a shape-only diagnostic line.
        DIAG_F("MAIN/GgufCopy/020: registration copy progress %u%%\n",
               static_cast<unsigned>(LOWORD(wParam)));
        return 0;
    }
    if (msg == kMsgGgufCopyDone) {
        // 261227 P1-03: the registration copy worker finished — drain the
        // by-value result (SEC-ADJ: pure (0,0) wake-up; the payload lives in
        // the mutex-guarded slot), release the single-flight latch, join the
        // FINISHED worker (it already posted, so the join cannot block),
        // then run the registry transaction + completion notice on the GUI
        // thread through the wWinMain-published seam. With the seam retired
        // (late message after shutdown) the drain is a no-op.
        // 261228 FINAL-SEC-01 (P1, spoof/replay/modal re-entrancy):
        // (1) ready gate FIRST — a spoofed or replayed wake-up with no
        //     published result is inert: no latch release, no join, no modal.
        {
            std::lock_guard<std::mutex> lk(GgufCopySlot().mu);
            if (!GgufCopySlot().result_ready) {
                return 0;
            }
        }
        // (2) consumed path only: keep g_gguf_copy_busy latched via RAII until
        //     AFTER g_gguf_copy_complete returns, so a nested spoofed wake-up
        //     or re-click during the completion's modal cannot start a copy.
        struct GgufCopyBusyGuard {
            ~GgufCopyBusyGuard() {
                g_gguf_copy_busy.store(false, std::memory_order_release);
            }
        } copy_busy_guard;
        // (3) atomically move + clear the slot under the lock: no stale
        //     payload survives for a replay.
        GgufCopyJob job;
        GgufCopyResult result;
        {
            std::lock_guard<std::mutex> lk(GgufCopySlot().mu);
            job = std::move(GgufCopySlot().job);
            result = std::move(GgufCopySlot().result);
            GgufCopySlot().result_ready = false;
            GgufCopySlot().job = GgufCopyJob{};
            GgufCopySlot().result = GgufCopyResult{};
        }
        if (g_gguf_copy_thread.joinable()) {
            g_gguf_copy_thread.join();
        }
        if (emebalachat::g_gguf_copy_complete) {
            emebalachat::g_gguf_copy_complete(job, result);
        }
        return 0;
    }

    if (msg == WM_DESTROY) {
        ::KillTimer(hwnd, kTimerHookReinstall);
        ::KillTimer(hwnd, kTimerHookHealth);
        ::KillTimer(hwnd, kTimerTrayToggle); // 260922_0001 A1: no dangling timer at teardown
        ::KillTimer(hwnd, kTimerSystemThemeRefresh); // 261227 FR-W1-2: no pending theme pass after teardown
        // 261227 P3-04 (audit §2.4): ControllerWndProc is SHARED by the
        // message-only controller AND the top-level power sink (kPowerSinkClassName
        // registers the same lpfnWndProc), so WM_DESTROY arrives here for BOTH
        // HWNDs during shutdown (the power sink is destroyed right after the
        // controller). Posting WM_QUIT from the power-sink destroy would
        // terminate the app early — gate the quit on the controller identity.
        if (hwnd == static_cast<HWND>(emebalachat::g_hControllerWnd)) {
            ::PostQuitMessage(0);
        }
        return 0;
    }

    return ::DefWindowProcW(hwnd, msg, wParam, lParam);
}

void HandleFirstRunSandboxCloseOnGuiThread() {
    if (g_first_run_sandbox.visible && g_first_run_sandbox_hwnd &&
        ::IsWindow(g_first_run_sandbox_hwnd)) {
        ::PostMessageW(g_first_run_sandbox_hwnd, WM_CLOSE, 0, 0);
    }
}

void HandleFirstRunSandboxSuccessOnGuiThread() {
    const HWND target =
        g_first_run_sandbox_success_target.exchange(nullptr, std::memory_order_acq_rel);
    if (target && g_first_run_sandbox.visible && g_first_run_sandbox_hwnd &&
        ::IsWindow(g_first_run_sandbox_hwnd) && target == g_first_run_sandbox_hwnd) {
        ::PostMessageW(g_first_run_sandbox_hwnd, kFirstRunSandboxSuccessMsg, 0, 0);
    }
}

void DrainOpenAiParamStripOnGuiThread() {
    for (;;) {
        PendingOpenAiParamStripEvent ev;
        {
            std::lock_guard<std::mutex> lk(g_pending_openai_param_strip_mu);
            if (g_pending_openai_param_strip_events.empty()) {
                break;
            }
            ev = std::move(g_pending_openai_param_strip_events.front());
            g_pending_openai_param_strip_events.pop_front();
        }
        const bool surface =
            g_openai_param_strip.ObserveStrip(ev.model, ev.profile, ev.effort, ev.temperature);
        DIAG_LOG("UI", "openai_param_strip event effort=%d temperature=%d surface=%d",
                 ev.effort ? 1 : 0, ev.temperature ? 1 : 0, surface ? 1 : 0);
        if (surface && g_pTooltip != nullptr) {
            POINT pt{};
            if (!::GetCursorPos(&pt)) {
                pt = { 0, 0 };
            }
            g_pTooltip->NotifyOpenAiParamStrippedThreadSafe(pt.x, pt.y,
                                                            TooltipWindow::kGenNone);
        }
    }
}

} // namespace emebalachat
