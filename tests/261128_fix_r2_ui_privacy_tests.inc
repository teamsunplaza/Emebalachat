// ---------------------------------------------------------------------------
// 261128_0001 fix round 2 (R2-01 / R2-05) + fix round 3 (R2-15) — the refusal-
// visibility and in-session-privacy-consent suite.
//
// R2-15 (P3 stability, qwen seat): the R2-05 push lands BEFORE the apply's
// single SaveToFile, whose verdict used to be ignored. A failed persist left
// the runtime carrying the DRAFT consent pair while the on-disk config kept the
// PRE-apply pair, so the next restart (main.cpp pushes both values from the
// loaded file) silently reversed the user's decision — in the unsafe direction
// when the edit was a content-logging withdrawal. The apply captures the
// pre-push runtime pair and the pre-write config fields and, on a failed save,
// reveals + focuses the page whose save failed and stays open (no modal, no
// beep) so [확인] retries. R2-16 (privacy close, section 7) revised the rule: the
// RUNTIME is never rolled back — it keeps the pair the checkboxes visibly show,
// so a withdrawn consent fails CLOSED — and only the config memory pair reverts.
// Sections 7-9 pin the ladder, the caption and the config-writer failure paths;
// section 10 (fix-r5) drives the whole save-failure arm BEHAVIORALLY through the
// injectable HubActions::save_config seam, which also closes the historical note
// that the arm could not be exercised headlessly without overwriting the live
// user config.json (the known-folder limitation, decisions.md 2026-11-29 01:20,
// is now sidestepped rather than worked around).
//
// R2-01 (P2, deepseek seat): "Applying from General with a bad policy store
// leaves the dialog open with no visible reason." The sticky failure text lives
// in kIdSamplingStatus, an ADVANCED-page control, so before this row the apply
// path wrote the row and returned while the user sat on another tab: the dialog
// refused, and the refusal was unreadable. Now ONE helper (RevealAndFocus, rule
// in the pure HubRevealTabForError over the existing HubControlTab page
// authority) switches the strip to the page that owns the error surface and
// focuses it, with NO modal and NO apply. The same helper now serves the
// fold-refusal focus path, so an unparsable sampling field is revealed on its
// own page instead of focusing a hidden edit.
//
// R2-05 (MEDIUM, qwen seat): withdrawn content-logging consent must apply
// immediately through diag::SetContentLogging / SetEnabled on the apply path.
// Before this row the hub only PERSISTED diag_log_enabled / diag_log_content
// and the site's own comment claimed "no runtime reader exists", so a user who
// unchecked "Log user content" kept recording typed text and window titles
// until the next restart. The push now sits right after the pre-write policy
// sync gate and BEFORE every locked write, caller callback and log line of the
// apply, so:
//   * revocation takes effect in the same session;
//   * the pushed pair is exactly the saved draft (HubDiagGatesAfterApply is the
//     pure ladder; enabling still runs through SetEnabled's own lazy-open gate
//     and content stays subordinate to the master switch, so no existing gate is
//     bypassed);
//   * a REFUSED apply pushes nothing, so [취소] still means discard.
//
// Layers, per the house convention:
//   1. pure: HubRevealTabForError + HubDiagGatesAfterApply truth tables;
//   2. behavioral over the REAL hidden hub (never shown, AGENTS.md §10): the
//      page actually revealed (the strip's selection + the child WS_VISIBLE
//      flags ShowPage drives), the focus landing on the error text, and the
//      diag runtime gates read from INSIDE the apply_extra / after_apply hooks,
//      which is what proves the order;
//   3. source pins on the wiring no headless run can reach.
//
// Safety (AGENTS.md §10, no user-state or process interference):
//   * the DIAG fixtures drive the two checkboxes with BM_SETCHECK (the real
//     control write) and every behavioral hub leg installs HubActions::save_config
//     (R5-06), so the persist step is a witness that writes NOTHING: the fold
//     cannot reach the live %LOCALAPPDATA%\Emebalachat\config.json even on an
//     unexpected any_change (the config path resolves through the
//     FOLDERID_LocalAppData known folder, which no env redirect can move);
//     270101 W1R-DRIFT08: the policy writer resolves the same known folder
//     now, so every policy store this suite stages is pinned inside a temp
//     dir through SetLocalAppDataRootOverrideForTest (RAII reset);
//   * R5-03 changed the seed shape: the two checkboxes now show the diag::
//     runtime pair while the *_persisted mirror shows the file's, so the fold's
//     diag diff runs against the MIRROR. The fixtures therefore leave the
//     draft/mirror pair equal (no persisted change) unless the leg's own point is
//     a real persist, which then lands on the witness seam;
//   * the logger is only enabled while this suite owns it, Init'ed on its own
//     temp dir, and it is Shutdown + the temp trees removed on exit.
// ---------------------------------------------------------------------------

#include "../src/ui/settings_hub_window.hpp"
#include "../src/engine_client_policy_sync.hpp" // 270101 W1R-DRIFT08: root override seam

#include <commctrl.h> // TCM_GETCURSEL (the reveal witness on the live strip)
#include <optional> // 270101 W1R-DRIFT08: std::nullopt reset

namespace emebalachat {
// 270101 W1R-SEC14: config temp-name nonce test seam (defined in src/config.cpp
// at ::emebalachat scope; the header is not in this unit's write set).
void SetConfigTempNonceHexForTest(const wchar_t* hex16);
} // namespace emebalachat

namespace {

std::wstring R2WindowText(HWND dlg, int id) {
    HWND c = ::GetDlgItem(dlg, id);
    if (c == nullptr) return std::wstring();
    const int len = ::GetWindowTextLengthW(c);
    if (len <= 0) return std::wstring();
    std::wstring text(static_cast<std::size_t>(len) + 1, L'\0');
    const int got = ::GetWindowTextW(c, text.data(),
                                     static_cast<int>(text.size()));
    if (got <= 0) return std::wstring();
    text.resize(static_cast<std::size_t>(got));
    return text;
}

// Page-visibility witness: ShowPage drives ::ShowWindow(child, SW_SHOW /
// SW_HIDE) per HubControlTab, so WS_VISIBLE on the child IS the observable
// "this page is the selected one" flag even while the dialog itself stays
// hidden (verified against a live hidden window: the style flips while
// IsWindowVisible stays false because the parent is hidden).
bool R2ControlShown(HWND dlg, WORD id) {
    HWND c = ::GetDlgItem(dlg, id);
    if (c == nullptr) return false;
    return (::GetWindowLongPtrW(c, GWL_STYLE) & WS_VISIBLE) != 0;
}

int R2TabSel(HWND dlg) {
    HWND tab = ::GetDlgItem(dlg, settings_hub::kIdTab);
    if (tab == nullptr) return -999; // the strip is created in WM_INITDIALOG
    return static_cast<int>(::SendMessageW(tab, TCM_GETCURSEL, 0, 0));
}

// 270101 W1R-DRIFT08: pins the policy writer's default-store root to a staged
// temp dir through the module's test-only override seam (the writer resolves
// SHGetKnownFolderPath(FOLDERID_LocalAppData) first now, so a LOCALAPPDATA env
// redirect no longer moves the store — the env route would hit the REAL user
// store). The RAII stage restores production resolution on every exit path,
// the same pattern tests/policy_sync_hardening_tests.inc section 8 uses.
struct R2PolicyRootStage {
    explicit R2PolicyRootStage(const std::string& dir) {
        if (!dir.empty()) {
            emebalachat::engine_client_policy_sync::SetLocalAppDataRootOverrideForTest(
                std::optional<std::wstring>(std::filesystem::path(dir).wstring()));
        }
    }
    ~R2PolicyRootStage() {
        emebalachat::engine_client_policy_sync::SetLocalAppDataRootOverrideForTest(std::nullopt);
    }
    R2PolicyRootStage(const R2PolicyRootStage&) = delete;
    R2PolicyRootStage& operator=(const R2PolicyRootStage&) = delete;
};

void R2StageMalformedStore(const std::string& dir) {
    std::error_code ec;
    const std::filesystem::path store_dir =
        std::filesystem::path(dir) / L"Emebala" / L"Common";
    std::filesystem::create_directories(store_dir, ec);
    std::ofstream out(store_dir / L"engine_client_policy.json",
                      std::ios::binary | std::ios::trunc);
    out << "{ not valid json"; // -> the pre-write sync fails closed
}

int R2LogFileCount(const std::string& dir) {
    std::error_code ec;
    int n = 0;
    for (const auto& e : std::filesystem::directory_iterator(
             dir, std::filesystem::directory_options::skip_permission_denied, ec)) {
        if (ec) break;
        const std::string name = e.path().filename().string();
        if (name.rfind("emebalachat_", 0) == 0 && name.size() > 4 &&
            name.compare(name.size() - 4, 4, ".log") == 0) {
            ++n;
        }
    }
    return ec ? -1 : n;
}

} // namespace

void TestFixR2UiPrivacy() {
    std::cout << "[RUN] Testing 261128_0001 fix-r2 (refusal visibility / in-session "
                 "diag consent)..." << std::endl;
    const int failures_before = g_failed_count;

    namespace sh = emebalachat::settings_hub;

    // ---- 1. Pure: the reveal rule (R2-01) ---------------------------------
    {
        // The failure row is Advanced-owned: from any other page the reveal is
        // tab 3; from Advanced itself nothing needs to switch (-1).
        TEST_CHECK(sh::HubRevealTabForError(sh::kIdSamplingStatus, 0) == 5 &&
                       sh::HubRevealTabForError(sh::kIdSamplingStatus, 1) == 5 &&
                       sh::HubRevealTabForError(sh::kIdSamplingStatus, 2) == 5,
                   "fix-r2: a policy-sync failure from General/Engines/Languages "
                   "reveals the Advanced tab");
        TEST_CHECK(sh::HubRevealTabForError(sh::kIdSamplingStatus, 5) == -1,
                   "fix-r2: already on Advanced -> no page switch is needed");
        // A strip that answers -1 (or is missing) still reveals: an invisible
        // page cannot state the reason.
        TEST_CHECK(sh::HubRevealTabForError(sh::kIdSamplingStatus, -1) == 5,
                   "fix-r2: an unknown current tab reveals Advanced rather than "
                   "leaving the failure unread");
        // The same rule drives the fold-refusal focus: the quad and preset
        // radios are Advanced, the engine combo Engines, the hotkey edits
        // General.
        TEST_CHECK(sh::HubRevealTabForError(sh::kIdTemperature, 0) == 5 &&
                       sh::HubRevealTabForError(sh::kIdRepPenalty, 2) == 5 &&
                       sh::HubRevealTabForError(sh::kIdPresetCustom, 1) == 5 &&
                       sh::HubRevealTabForError(sh::kIdActiveEngineCombo, 0) == 2 &&
                       sh::HubRevealTabForError(sh::kIdHotkeyToggle, 1) == 0,
                   "fix-r2: every refused field reveals its own owning page");
        TEST_CHECK(sh::HubRevealTabForError(sh::kIdHotkeyToggle, 0) == -1 &&
                       sh::HubRevealTabForError(sh::kIdActiveEngineCombo, 2) == -1,
                   "fix-r2: a field already on the showing page needs no switch");
        TEST_CHECK(sh::HubRevealTabForError(IDOK, 0) == -1 &&
                       sh::HubRevealTabForError(sh::kIdTab, 0) == -1,
                   "fix-r2: chrome (footer buttons, the strip itself) never "
                   "drags the page switch");
    }

    // ---- 2. Pure: the diag gate ladder (R2-05) ---------------------------
    {
        const sh::HubDiagRuntimeGates off = sh::HubDiagGatesAfterApply(false, false);
        const sh::HubDiagRuntimeGates content_only =
            sh::HubDiagGatesAfterApply(false, true);
        const sh::HubDiagRuntimeGates enabled_only =
            sh::HubDiagGatesAfterApply(true, false);
        const sh::HubDiagRuntimeGates both = sh::HubDiagGatesAfterApply(true, true);
        // Withdrawal is unconditional: both off reaches the logger as both off.
        TEST_CHECK(!off.file_sink && !off.content_logging,
                   "fix-r2: a draft with both switches off silences both runtime gates");
        // The draft values reach the logger verbatim (the master switch is the
        // logger's OWN subordinate gate: content=true with the sink closed
        // still writes NOTHING, design 144800 §2.1), so this push cannot bypass
        // an existing gate in either direction.
        TEST_CHECK(!content_only.file_sink && content_only.content_logging,
                   "fix-r2: a content-only draft keeps the file sink closed");
        TEST_CHECK(enabled_only.file_sink && !enabled_only.content_logging,
                   "fix-r2: an enabled-only draft opens the sink shape-only");
        TEST_CHECK(both.file_sink && both.content_logging,
                   "fix-r2: the both-on draft is the full opt-in pair");
    }

    // ---- 3. Behavioral R2-01: the sync failure is VISIBLE -----------------
    {
        const std::string dir = UniqueTempDir("fix_r2_reveal");
        if (!dir.empty()) {
            R2PolicyRootStage policy_root_stage(dir);
            R2StageMalformedStore(dir);

            bool after_apply_called = false;
            int save_calls = 0;
            emebalachat::HubActions actions;
            actions.apply_extra = [](const sh::HubExtraSettings&) {};
            actions.after_apply =
                [&](const sh::HubApplyResult&) { after_apply_called = true; };
            // R5-06: the persist step is replaced by a witness that writes
            // NOTHING. No behavioral leg of this suite can reach the live user
            // config.json even if the fold unexpectedly reports a change (the
            // seam is also what makes the save-failure arm testable at all:
            // SaveToFile()'s default path resolves through the known folder,
            // which no redirect can move - decisions.md 2026-11-29 01:20).
            actions.save_config = [&](emebalachat::AppConfig&) {
                ++save_calls;
                return true;
            };
            emebalachat::SetHubActions(std::move(actions));

            emebalachat::AppConfig cfg; // untouched draft -> any_change false
            emebalachat::HubRuntimeState runtime;
            HWND dlg = emebalachat::CreateSettingsHubForTest(cfg, runtime);
            TEST_CHECK(dlg != nullptr && ::IsWindow(dlg),
                       "fix-r2 R2-01: the hidden hub is live");
            if (dlg != nullptr) {
                TEST_CHECK(!::IsWindowVisible(dlg),
                           "fix-r2 R2-01: the test hub stays hidden (AGENTS.md §10)");
                TEST_CHECK(R2TabSel(dlg) == 0 &&
                               R2ControlShown(dlg, sh::kIdAutoSend) &&
                               !R2ControlShown(dlg, sh::kIdSamplingStatus),
                           "fix-r2 R2-01: pre-state is General (its control shown, "
                           "the Advanced status row hidden)");
                // The consent state this apply must NOT touch (R2-05 half b).
                diag::SetContentLogging(true);
                const bool content_before = diag::ContentLoggingEnabled();

                ::SendMessageW(dlg, WM_COMMAND, MAKEWPARAM(IDOK, BN_CLICKED), 0);

                TEST_CHECK(::IsWindow(dlg),
                           "fix-r2 R2-01: the dialog stays open (retry / cancel)");
                TEST_CHECK(!after_apply_called,
                           "fix-r2 R2-01: a failed sync applies nothing (no after_apply)");
                // R5-06 seam witness: the refusal precedes the persist step, so
                // a refused apply never even reaches the save (no write attempt
                // of any kind - the R1-08 ordering, now behaviorally observable).
                TEST_CHECK(save_calls == 0,
                           "fix-r5 R5-06: a sync-refused apply reaches NO persist step");
                TEST_CHECK(emebalachat::I18n::Get(
                               emebalachat::StringId::SettingsSamplingSyncFailed) ==
                               R2WindowText(dlg, sh::kIdSamplingStatus),
                           "fix-r2 R2-01: the failure text is the one written");
                // THE row's fix: the owning page is switched to, not just the text.
                TEST_CHECK(R2TabSel(dlg) == static_cast<int>(sh::HubTab::kAdvanced),
                           "fix-r2 R2-01: the tab strip moves to Advanced on failure");
                TEST_CHECK(R2ControlShown(dlg, sh::kIdSamplingStatus),
                           "fix-r2 R2-01: kIdSamplingStatus is a VISIBLE page control "
                           "after the refusal (the reason the user can actually see)");
                TEST_CHECK(!R2ControlShown(dlg, sh::kIdAutoSend),
                           "fix-r2 R2-01: the General page really switched away "
                           "(its control is hidden again)");
                TEST_CHECK(::GetFocus() == ::GetDlgItem(dlg, sh::kIdSamplingStatus),
                           "fix-r2 R2-01: the focus lands on the error text "
                           "(screen-reader / keyboard reach)");
                TEST_CHECK(diag::ContentLoggingEnabled() == content_before,
                           "fix-r2 R2-05: a REFUSED apply pushes no consent change");

                // The failure stays visible through a gate re-evaluation.
                ::SendMessageW(dlg, WM_COMMAND,
                               MAKEWPARAM(sh::kIdActiveEngineCombo, CBN_SELCHANGE), 0);
                TEST_CHECK(R2ControlShown(dlg, sh::kIdSamplingStatus) &&
                               emebalachat::I18n::Get(emebalachat::StringId::
                                                          SettingsSamplingSyncFailed) ==
                                   R2WindowText(dlg, sh::kIdSamplingStatus),
                           "fix-r2 R2-01: the revealed failure row survives a "
                           "gate re-evaluation");
                // Suite-state hygiene: the staged consent was the point of the
                // check, not something to leave running for other suites.
                diag::SetContentLogging(false);
                ::DestroyWindow(dlg);
            }
            emebalachat::SetHubActions(emebalachat::HubActions{});
            // policy_root_stage restores the production store root at block exit.
            std::error_code ec;
            std::filesystem::remove_all(dir, ec);
        }
    }

    // ---- 4. Behavioral R2-01: the reveal follows the SELECTED page -------
    // Applied from the ENGINES tab instead of General: the same fix must reveal
    // from a second starting page, and the tab-strip notification path shows
    // that the WS_VISIBLE witness tracks the live selection (a click here is a
    // posted TCN_SELCHANGE through the dialog proc, exactly the WM_NOTIFY arm
    // the user's arrow keys drive — the fold-refusal beep path is deliberately
    // not exercised headlessly, and its reveal is pinned by the pure rule in
    // section 1 plus the source pins in section 6).
    {
        const std::string dir = UniqueTempDir("fix_r2_fold");
        if (!dir.empty()) {
            R2PolicyRootStage policy_root_stage(dir);
            R2StageMalformedStore(dir);
            emebalachat::HubActions actions;
            actions.apply_extra = [](const sh::HubExtraSettings&) {};
            // R5-06: the witness seam, so no leg of this suite can reach the
            // live user config.json even on an unexpected any_change.
            actions.save_config = [](emebalachat::AppConfig&) { return true; };
            emebalachat::SetHubActions(std::move(actions));

            emebalachat::AppConfig cfg;
            emebalachat::HubRuntimeState runtime;
            HWND dlg = emebalachat::CreateSettingsHubForTest(cfg, runtime);
            TEST_CHECK(dlg != nullptr && ::IsWindow(dlg),
                       "fix-r2 R2-01: the hidden hub is live for the Engines-tab apply");
            if (dlg != nullptr) {
                // Drive the real WM_NOTIFY arm: move the strip, then notify.
                HWND tab = ::GetDlgItem(dlg, sh::kIdTab);
                TEST_CHECK(tab != nullptr,
                           "fix-r2 R2-01: the runtime tab strip materialized");
                if (tab != nullptr) {
                    ::SendMessageW(tab, TCM_SETCURSEL, 2, 0); // 261226 t1-ia: Engines
                    NMHDR hdr = {};
                    hdr.hwndFrom = tab;
                    hdr.idFrom = sh::kIdTab;
                    hdr.code = TCN_SELCHANGE;
                    ::SendMessageW(dlg, WM_NOTIFY, static_cast<WPARAM>(sh::kIdTab),
                                   reinterpret_cast<LPARAM>(&hdr));
                    TEST_CHECK(R2TabSel(dlg) == 2 &&
                                   R2ControlShown(dlg, sh::kIdActiveEngineCombo) &&
                                   !R2ControlShown(dlg, sh::kIdAutoSend) &&
                                   !R2ControlShown(dlg, sh::kIdSamplingStatus),
                               "fix-r2 R2-01: pre-state is Engines (its control shown, "
                               "General + Advanced hidden)");

                    ::SendMessageW(dlg, WM_COMMAND, MAKEWPARAM(IDOK, BN_CLICKED), 0);
                    TEST_CHECK(::IsWindow(dlg) &&
                                   R2TabSel(dlg) ==
                                       static_cast<int>(sh::HubTab::kAdvanced) &&
                                   R2ControlShown(dlg, sh::kIdSamplingStatus) &&
                                   !R2ControlShown(dlg, sh::kIdActiveEngineCombo) &&
                                   ::GetFocus() ==
                                       ::GetDlgItem(dlg, sh::kIdSamplingStatus),
                               "fix-r2 R2-01: applied from Engines, the failure still "
                               "reveals Advanced (strip moved, row visible, row focused)");
                }
                ::DestroyWindow(dlg);
            }
            emebalachat::SetHubActions(emebalachat::HubActions{});
            // policy_root_stage restores the production store root at block exit.
            std::error_code ec;
            std::filesystem::remove_all(dir, ec);
        }
    }

    // ---- 5. Behavioral R2-05: consent applies IN SESSION, in order -------
    {
        const std::string log_dir = UniqueTempDir("fix_r2_diag");
        const std::string pol_dir = UniqueTempDir("fix_r2_diag_pol");
        const bool prior_enabled = diag::IsEnabled();
        const bool prior_content = diag::ContentLoggingEnabled();
        // The file-sink half is only driven while this suite owns the logger
        // (deterministic here: the diag suites before it Shutdown), so a stray
        // enable can never touch another run's log directory.
        const bool we_own_logger = !diag::IsInitialized();
        if (!log_dir.empty() && !pol_dir.empty()) {
            if (we_own_logger) {
                TEST_CHECK(diag::Init(log_dir),
                           "fix-r2 R2-05: the logger is Init'ed on a private temp dir");
            }
            // 270101 W1R-DRIFT08: pin the policy store root to the staged temp
            // dir for this leg (RAII reset to std::nullopt at block exit).
            R2PolicyRootStage policy_root_stage(pol_dir);

            // (a) REVOCATION, read from the middle of the apply. R5-03 changed
            // the fixture's SHAPE but not its target: the boxes now seed from the
            // runtime gates, so staging "the file is OFF, the logger is ON"
            // renders the pair CHECKED, and revoking means what it means for a
            // user - UNCHECKING the two boxes (the real control write, which also
            // keeps the draft-vs-persisted fold empty: an OFF draft over an OFF
            // file is not a persisted change, so no save runs at all).
            diag::SetContentLogging(true);
            diag::SetEnabled(true);
            TEST_CHECK(diag::ContentLoggingEnabled() && diag::IsEnabled(),
                       "fix-r2 R2-05: the staged pre-apply runtime gates are on");

            bool content_at_extra = true;
            bool enabled_at_extra = true;
            bool content_at_after = true;
            bool enabled_at_after = true;
            emebalachat::HubActions actions;
            actions.apply_extra = [&](const sh::HubExtraSettings&) {
                content_at_extra = diag::ContentLoggingEnabled();
                enabled_at_extra = diag::IsEnabled();
            };
            actions.after_apply = [&](const sh::HubApplyResult&) {
                content_at_after = diag::ContentLoggingEnabled();
                enabled_at_after = diag::IsEnabled();
            };
            // R5-06: no-write witness seam (this leg's fold is diag-neutral:
            // un-checking both boxes over an OFF file is no persisted change,
            // so the seam never fires - it is here so it CAN never fire).
            actions.save_config = [](emebalachat::AppConfig&) { return true; };
            emebalachat::SetHubActions(std::move(actions));

            emebalachat::AppConfig cfg; // diag_log_* default false (the file pair)
            emebalachat::HubRuntimeState runtime;
            HWND dlg = emebalachat::CreateSettingsHubForTest(cfg, runtime);
            TEST_CHECK(dlg != nullptr && ::IsWindow(dlg),
                       "fix-r2 R2-05: the hidden hub is live for the revocation apply");
            if (dlg != nullptr) {
                // R5-03: the boxes now mirror the runtime pair, so the staged
                // ON state renders CHECKED - the divergence the user sees.
                TEST_CHECK(::SendMessageW(::GetDlgItem(dlg, sh::kIdDiagLogEnabled),
                                          BM_GETCHECK, 0, 0) == BST_CHECKED &&
                               ::SendMessageW(::GetDlgItem(dlg, sh::kIdDiagLogContent),
                                              BM_GETCHECK, 0, 0) == BST_CHECKED,
                           "fix-r5 R5-03: a hub reopened after an unpersisted runtime "
                           "pair seeds BOTH checkboxes from the runtime, not the file");
                // The withdrawal, as the user performs it: un-check both boxes.
                ::SendMessageW(::GetDlgItem(dlg, sh::kIdDiagLogEnabled), BM_SETCHECK,
                               BST_UNCHECKED, 0);
                ::SendMessageW(::GetDlgItem(dlg, sh::kIdDiagLogContent), BM_SETCHECK,
                               BST_UNCHECKED, 0);
                ::SendMessageW(dlg, WM_COMMAND, MAKEWPARAM(IDOK, BN_CLICKED), 0);
                TEST_CHECK(!::IsWindow(dlg),
                           "fix-r2 R2-05: a clean apply still closes the hub");
                TEST_CHECK(!content_at_extra && !enabled_at_extra,
                           "fix-r2 R2-05: the withdrawn content consent is ALREADY in "
                           "force when apply_extra runs (the push precedes the callbacks)");
                TEST_CHECK(!content_at_after && !enabled_at_after,
                           "fix-r2 R2-05: the runtime gates stay withdrawn through after_apply");
                TEST_CHECK(!diag::ContentLoggingEnabled() && !diag::IsEnabled(),
                           "fix-r2 R2-05: revocation lands in-session, not at restart");
            }

            // (b) ENABLING in the same session, and the ORDER witness: the
            // apply's own completion line can only reach the file if the sink
            // was pushed open BEFORE that log call. R5-03 shape: the file pair is
            // ON, the runtime is staged OFF (the post-withdrawal-failed-save
            // mirror image), so the boxes reopen UNCHECKED while the mirror says
            // ON; ticking them lands the display on the mirror -> the diag diff
            // stays empty and no save runs (the witness is the push ORDER, not a
            // persist).
            diag::SetContentLogging(false);
            diag::SetEnabled(false);
            emebalachat::AppConfig on_cfg;
            on_cfg.diag_log_enabled = true;
            on_cfg.diag_log_content = true;
            bool content_at_extra_on = false;
            bool enabled_at_extra_on = false;
            emebalachat::HubActions on_actions;
            on_actions.apply_extra = [&](const sh::HubExtraSettings&) {
                content_at_extra_on = diag::ContentLoggingEnabled();
                enabled_at_extra_on = diag::IsEnabled();
            };
            // R5-06: the no-write witness seam (belt and braces: an unexpected
            // any_change must never reach the live user config.json).
            on_actions.save_config = [](emebalachat::AppConfig&) { return true; };
            emebalachat::SetHubActions(std::move(on_actions));
            HWND dlg2 = emebalachat::CreateSettingsHubForTest(on_cfg, runtime);
            TEST_CHECK(dlg2 != nullptr && ::IsWindow(dlg2),
                       "fix-r2 R2-05: the hidden hub is live for the opt-in apply");
            if (dlg2 != nullptr) {
                TEST_CHECK(::SendMessageW(::GetDlgItem(dlg2, sh::kIdDiagLogEnabled),
                                          BM_GETCHECK, 0, 0) == BST_UNCHECKED &&
                               ::SendMessageW(::GetDlgItem(dlg2, sh::kIdDiagLogContent),
                                              BM_GETCHECK, 0, 0) == BST_UNCHECKED,
                           "fix-r5 R5-03: the reopen shows the runtime pair (OFF), "
                           "not the file's stale ON grant");
                ::SendMessageW(::GetDlgItem(dlg2, sh::kIdDiagLogEnabled), BM_SETCHECK,
                               BST_CHECKED, 0);
                ::SendMessageW(::GetDlgItem(dlg2, sh::kIdDiagLogContent), BM_SETCHECK,
                               BST_CHECKED, 0);
                ::SendMessageW(dlg2, WM_COMMAND, MAKEWPARAM(IDOK, BN_CLICKED), 0);
                TEST_CHECK(!::IsWindow(dlg2),
                           "fix-r2 R2-05: the opt-in apply closes the hub");
                TEST_CHECK(content_at_extra_on && enabled_at_extra_on,
                           "fix-r2 R2-05: enabling applies in-session too (both gates "
                           "live before the caller's callbacks run)");
                if (we_own_logger) {
                    diag::Flush();
                    const std::wstring path = diag::CurrentLogPath();
                    TEST_CHECK(!path.empty(),
                               "fix-r2 R2-05: SetEnabled's own lazy transition opened "
                               "the file (no gate bypassed)");
                    std::string text;
                    if (!path.empty()) {
                        std::ifstream in(std::filesystem::path(path), std::ios::binary);
                        text.assign((std::istreambuf_iterator<char>(in)),
                                    std::istreambuf_iterator<char>());
                    }
                    // DIAG_F splits the MODULE/site/NNN token into the TAG, so
                    // the on-disk line reads "UI/SettingsHub/006/applied change=".
                    TEST_CHECK(text.find("UI/SettingsHub/006/applied change=") !=
                                   std::string::npos,
                               "fix-r2 R2-05: the post-push apply log line physically "
                               "reached the file (ordering proof)");
                    TEST_CHECK(R2LogFileCount(log_dir) == 1,
                               "fix-r2 R2-05: exactly one log file, inside this suite's "
                               "temp dir (no user-dir side effect)");
                }
            }

            // (c) The sync gate precedes the diag push: a refused apply leaves
            // the consent exactly as it was (proven in section 3 as well).
            {
                R2StageMalformedStore(pol_dir);
                diag::SetContentLogging(false);
                diag::SetEnabled(false);
                emebalachat::AppConfig granted;
                granted.diag_log_enabled = true;
                granted.diag_log_content = true;
                bool pushed = false;
                emebalachat::HubActions refused;
                refused.apply_extra =
                    [&](const sh::HubExtraSettings&) { pushed = true; };
                // R5-06: the refusal leg must not be able to persist even if a
                // divergence slipped past the malformed-store gate.
                refused.save_config = [](emebalachat::AppConfig&) { return true; };
                emebalachat::SetHubActions(std::move(refused));
                HWND dlg3 = emebalachat::CreateSettingsHubForTest(granted, runtime);
                if (dlg3 != nullptr) {
                    ::SendMessageW(dlg3, WM_COMMAND, MAKEWPARAM(IDOK, BN_CLICKED), 0);
                    TEST_CHECK(::IsWindow(dlg3) && !pushed && !diag::IsEnabled() &&
                                   !diag::ContentLoggingEnabled(),
                               "fix-r2 R2-05: a refused apply pushes no consent "
                               "(nothing applied, dialog open for retry/cancel)");
                    ::DestroyWindow(dlg3);
                }
            }

            emebalachat::SetHubActions(emebalachat::HubActions{});
            // policy_root_stage restores the production store root at block exit.
            if (we_own_logger) {
                diag::Shutdown(); // leaves the runtime flags off (the shipped default)
            } else {
                diag::SetEnabled(prior_enabled);
                diag::SetContentLogging(prior_content);
            }
            std::error_code ec;
            std::filesystem::remove_all(log_dir, ec);
            std::filesystem::remove_all(pol_dir, ec);
        }
    }

    // ---- 6. Source pins: the wiring the headless layers cannot see -------
    {
        std::string hub_cpp;
        std::string hub_hpp;
        const bool have_cpp = ReadRepoSrc(L"src\\ui\\settings_hub_window.cpp", hub_cpp);
        const bool have_hpp = ReadRepoSrc(L"src\\ui\\settings_hub_window.hpp", hub_hpp);
        // 270101 W1R Wave E1-H integration: the ::MessageBoxW( count pin below
        // spans both hub TUs (the prompt editor moved to its own file), so the
        // reader concatenates [settings_hub_window.cpp,
        // settings_hub_prompt_editor.cpp] in the canonical order.
        std::string hub_prompt_editor_src;
        const bool have_hub_editor =
            ReadRepoSrc(L"src\\ui\\settings_hub_prompt_editor.cpp",
                        hub_prompt_editor_src);
        TEST_CHECK(have_hub_editor,
                   "270101 E1-H: settings_hub_prompt_editor.cpp resolves for the "
                   "wiring pins");
        hub_cpp += hub_prompt_editor_src;
        TEST_CHECK(have_cpp && have_hpp,
                   "fix-r2: the hub sources resolve for the wiring pins");
        if (have_cpp) {
            // (R2-01) the failure path reveals + focuses the row, THEN diagnoses
            // and returns (no apply, no modal).
            TEST_CHECK(OccursAfter(hub_cpp, "RevealAndFocus(dlg, kIdSamplingStatus);",
                                   "g_sampling_sync_failed = true;") &&
                           OccursAfter(
                               hub_cpp,
                               "UI/SettingsHub/012: sampling policy sync status=%d",
                               "RevealAndFocus(dlg, kIdSamplingStatus);"),
                       "fix-r2 R2-01: the failure path reveals and focuses the row, then "
                       "diagnoses and returns");
            // (R2-01) the fold-refusal path is on the same helper: 10 fields +
            // the status row, and no bare hidden-field focus survives. R2-15
            // (fix round 3) added the config-save-failure arm on the same
            // helper, so the count is 12 (10 fields + the status row twice:
            // the sampling-sync arm and the config-save arm since the
            // final-completion caption).
            TEST_CHECK(CountOccurrences(hub_cpp, "RevealAndFocus(dlg, kId") == 13 &&
                           hub_cpp.find("::SetFocus(::GetDlgItem(dlg, kIdTemperature))") ==
                               std::string::npos &&
                           hub_cpp.find(
                               "::SetFocus(::GetDlgItem(dlg, kIdActiveEngineCombo))") ==
                               std::string::npos,
                       "fix-r2 R2-01: every refused field routes through "
                       "RevealAndFocus (page switch + focus), none bare-focuses");
            // The reveal drives ShowPage explicitly (TCM_SETCURSEL is silent).
            TEST_CHECK(OccursAfter(hub_cpp, "SendMessageW(tab, TCM_SETCURSEL",
                                   "void RevealAndFocus") &&
                           OccursAfter(hub_cpp, "ShowPage(dlg, reveal);",
                                       "void RevealAndFocus") &&
                           OccursAfter(hub_cpp, "::SetFocus(control);",
                                       "ShowPage(dlg, reveal);"),
                       "fix-r2 R2-01: the reveal sets the strip selection, drives "
                       "ShowPage (the notification does not fire programmatically) "
                       "and then focuses the control");
            // (R2-05) both runtime pushes exist, content first, and precede every
            // write, callback and log line of the apply.
            const std::size_t push_content =
                hub_cpp.find("diag::SetContentLogging(gates.content_logging);");
            const std::size_t push_enabled =
                hub_cpp.find("diag::SetEnabled(gates.file_sink);");
            TEST_CHECK(push_content != std::string::npos &&
                           push_enabled != std::string::npos &&
                           push_content < push_enabled,
                       "fix-r2 R2-05: the apply pushes content then the master gate");
            TEST_CHECK(push_enabled != std::string::npos &&
                           push_enabled <
                               hub_cpp.find("st->config->SetEngineHostConfig(engine_host);") &&
                           push_enabled <
                               hub_cpp.find("st->config->SetDiagLogEnabled(plan.diag_log_enabled);") &&
                           push_enabled < hub_cpp.find("st->actions.apply_extra(plan.extra);") &&
                           push_enabled < hub_cpp.find("st->config->SaveToFile();") &&
                           push_enabled <
                               hub_cpp.find("UI/SettingsHub/006: applied change"),
                       "fix-r2 R2-05: the runtime push precedes the first locked write, "
                       "the persisted diag verbs, the caller callbacks, the save and the "
                       "apply's own log line");
            TEST_CHECK(hub_cpp.find("HubDiagGatesAfterApply(") != std::string::npos &&
                           hub_cpp.find("plan.diag_log_enabled, plan.diag_log_content") !=
                               std::string::npos,
                       "fix-r2 R2-05: the pushed pair comes from the saved draft through "
                       "the pure ladder");
            // Both refusals stay non-modal (the one MessageBox is the declared
            // reset confirm, pinned by the fix-r1 suite too).
            const std::size_t sync_at =
                hub_cpp.find("UI/SettingsHub/012: sampling policy sync status=%d");
            const std::size_t seg_start =
                sync_at == std::string::npos
                    ? std::string::npos
                    : hub_cpp.rfind("void ApplyAndClose", sync_at);
            const std::size_t seg_end =
                sync_at == std::string::npos
                    ? std::string::npos
                    : hub_cpp.find("UI/SettingsHub/006: applied change", sync_at);
            const std::string apply_seg =
                (seg_start != std::string::npos && seg_end != std::string::npos &&
                 seg_start < seg_end)
                    ? hub_cpp.substr(seg_start, seg_end - seg_start)
                    : std::string();
            TEST_CHECK(!apply_seg.empty() &&
                           apply_seg.find("::MessageBoxW(") == std::string::npos &&
                           CountOccurrences(hub_cpp, "::MessageBoxW(") == 2,
                       "fix-r2 R2-01: the apply path stays NON-MODAL (reveal + status "
                       "row only; the file's two MessageBoxW calls are the declared-reset "
                       "and preset overwrite/clear confirms, neither on the apply path)");
            // The stale restart-only claims are gone (R2-05 made them false).
            TEST_CHECK(hub_cpp.find("no runtime reader exists") == std::string::npos &&
                           hub_cpp.find("takes effect on restart") == std::string::npos,
                       "fix-r2 R2-05: the hub no longer claims the diag switches are "
                       "restart-only");
        }
        if (have_hpp) {
            TEST_CHECK(
                hub_hpp.find(
                    "constexpr int HubRevealTabForError(WORD id, int current_tab)") !=
                    std::string::npos &&
                    hub_hpp.find("HubControlTab(id)") != std::string::npos,
                "fix-r2 R2-01: the reveal rule is pure and keyed on the ONE page "
                "authority (HubControlTab)");
            TEST_CHECK(hub_hpp.find("struct HubDiagRuntimeGates") != std::string::npos &&
                           hub_hpp.find("constexpr HubDiagRuntimeGates HubDiagGatesAfterApply") !=
                               std::string::npos,
                       "fix-r2 R2-05: the runtime gate ladder is a pure authority in "
                       "the header");
        }
    }

    // ---- 7. R2-15: the save verdict is honored for the consent pair -------
    // Pure ladder legs first (the rule the apply path uses), then the wiring
    // pins. The behavioral save-failure arm is ALSO driven now (section 10, via
    // the R5-06 HubActions::save_config seam); what remains structural here is
    // the wiring shape itself - the single save site, the ladder call, the
    // config-field reverts through the locked verbs - which no observable
    // surface distinguishes from the outside. (Historical note: before R5-06 the
    // arm could not be driven at all, because the hub's SaveToFile() has no path
    // argument and AppConfig::GetDefaultConfigPath() resolves through the
    // FOLDERID_LocalAppData known folder, which ignores a LOCALAPPDATA redirect
    // - measured, decisions.md 2026-11-29 01:20 - so a real any_change apply
    // in-process would overwrite the live user config.json.)
    {
        const sh::HubDiagRuntimeGates off{false, false};
        const sh::HubDiagRuntimeGates both{true, true};
        const sh::HubDiagRuntimeGates shape_only{true, false};

        // A save that landed keeps the pushed pair (no restore is requested).
        TEST_CHECK(!sh::HubDiagGatesAfterSaveFailure(both, off, false).restore_runtime &&
                       !sh::HubDiagGatesAfterSaveFailure(off, both, false).restore_runtime,
                   "fix-r3 R2-15/R2-16: a successful save rolls nothing back");
        // R2-16 (privacy close): a FAILED save NEVER restores the runtime —
        // restore_runtime is unconditionally false, in BOTH directions. The
        // pushed pair is exactly what the visible checkboxes show, so keeping
        // it keeps the effective state coherent with the UI.
        // (a) the UNSAFE direction (the R2-16 hazard): the draft WITHDREW a
        //     live content consent, the persist failed — the runtime must NOT
        //     flip content logging back ON against the visibly unchecked box.
        const sh::HubDiagRollback withdraw =
            sh::HubDiagGatesAfterSaveFailure(both, off, true);
        TEST_CHECK(!withdraw.restore_runtime,
                   "fix-r4 R2-16: a failed save never requests a runtime restore");
        TEST_CHECK(!withdraw.restore_to.content_logging && !withdraw.restore_to.file_sink,
                   "fix-r4 R2-16: consent fails CLOSED — restore_to can never "
                   "re-open a gate the draft switched off");
        // (b) the mirror leg: an ENABLED draft on a persisted-off store also
        //     keeps the pushed pair (live but unpersisted is the safe
        //     direction), never a silent un-apply of the visible checkbox.
        const sh::HubDiagRollback grant =
            sh::HubDiagGatesAfterSaveFailure(off, both, true);
        TEST_CHECK(!grant.restore_runtime && grant.restore_to.content_logging &&
                       grant.restore_to.file_sink,
                   "fix-r4 R2-16: restore_to carries the pushed (visible) pair");
        // An untouched draft never moved the gates: no restore either way.
        const sh::HubDiagRollback untouched =
            sh::HubDiagGatesAfterSaveFailure(shape_only, shape_only, true);
        TEST_CHECK(!untouched.restore_runtime,
                   "fix-r3 R2-15/R2-16: a push that changed nothing needs no restore");
        // The restore target (when a future ladder honors it) is the pushed
        // pair ONLY on failure and the before pair on success — and the mixed
        // leg keeps the no-reopen guarantee per gate.
        const sh::HubDiagRollback mixed =
            sh::HubDiagGatesAfterSaveFailure(shape_only, both, true);
        TEST_CHECK(!mixed.restore_runtime && mixed.restore_to.file_sink &&
                       mixed.restore_to.content_logging,
                   "fix-r4 R2-16: on failure restore_to is exactly the pushed pair");
        // Only the pair equality decides, not object identity: a one-gate
        // draft still leaves restore_to holding both pushed gates.
        const sh::HubDiagRollback partial =
            sh::HubDiagGatesAfterSaveFailure(off, shape_only, true);
        TEST_CHECK(!partial.restore_runtime && partial.restore_to.file_sink &&
                       !partial.restore_to.content_logging,
                   "fix-r4 R2-16: a one-gate draft keeps both pushed gates");
        // R2-16 no-reopen pins across every direction: restore_to must never
        // contain a gate ON that the draft switched OFF.
        TEST_CHECK(!sh::HubDiagGatesAfterSaveFailure(both, off, true)
                        .restore_to.content_logging &&
                       !sh::HubDiagGatesAfterSaveFailure(both, shape_only, true)
                            .restore_to.content_logging,
                   "fix-r4 R2-16: content logging is never restored ON against "
                   "a visible withdrawal, in either off direction");
    }
    {
        std::string hub_cpp;
        ReadRepoSrc(L"src\\ui\\settings_hub_window.cpp", hub_cpp);
        // 270101 W1R Wave E1-H integration: the ::MessageBoxW( count pin below
        // spans both hub TUs; concatenate in the canonical order so the count
        // and every slice/order pin in this block keep their pre-split meaning.
        std::string hub_prompt_editor_src;
        const bool have_hub_editor =
            ReadRepoSrc(L"src\\ui\\settings_hub_prompt_editor.cpp",
                        hub_prompt_editor_src);
        TEST_CHECK(have_hub_editor,
                   "270101 E1-H: settings_hub_prompt_editor.cpp resolves for the "
                   "wiring pins");
        hub_cpp += hub_prompt_editor_src;
        TEST_CHECK(!hub_cpp.empty(),
                   "fix-r3 R2-15: settings_hub_window.cpp resolves for the wiring pins");
        if (!hub_cpp.empty()) {
            // (a) the save's verdict is read, and the rollback runs on failure.
            // fix-r5 R5-06: the verdict line now routes through the injectable
            // save seam with the production default behind it (one occurrence of
            // each), so the pin tracks the new shape instead of the old literal.
            TEST_CHECK(CountOccurrences(hub_cpp, "save_failed = st->actions.save_config") == 1 &&
                           CountOccurrences(hub_cpp, ": !st->config->SaveToFile();") == 1,
                       "fix-r5 R5-06: the single save verdict is captured, through "
                       "the seam when installed and SaveToFile() otherwise");
            TEST_CHECK(hub_cpp.find("st->config->SaveToFile();") != std::string::npos &&
                           hub_cpp.find("if (save_failed) {") != std::string::npos,
                       "fix-r3 R2-15: the failure branch exists on the apply path");
            // (b) R2-16: the runtime re-push stays LADDER-GATED
            //     (rollback.restore_runtime is never true on a failed save, so
            //     consent can never reopen), and the config fields revert
            //     through their locked verbs.
            const std::size_t fail_at = hub_cpp.find("if (save_failed) {");
            TEST_CHECK(fail_at != std::string::npos &&
                           OccursAfter(hub_cpp, "diag::SetContentLogging(rollback.restore_to.content_logging);",
                                       "if (save_failed) {") &&
                           OccursAfter(hub_cpp, "diag::SetEnabled(rollback.restore_to.file_sink);",
                                       "if (save_failed) {"),
                       "fix-r4 R2-16: the runtime re-push stays ladder-gated and can "
                       "never reopen consent against a visible withdrawal");
            TEST_CHECK(fail_at != std::string::npos &&
                           OccursAfter(hub_cpp, "st->config->SetDiagLogEnabled(cfg_diag_enabled_before);",
                                       "if (save_failed) {") &&
                           OccursAfter(hub_cpp, "st->config->SetDiagLogContent(cfg_diag_content_before);",
                                       "if (save_failed) {"),
                       "fix-r3 R2-15: the failure branch restores the config fields through "
                       "the locked verbs");
            // (c) the snapshot is captured BEFORE the push (otherwise the
            //     rollback has nothing to restore to), and the ladder drives it.
            const std::size_t capture = hub_cpp.find("const HubDiagRuntimeGates gates_before_push{");
            const std::size_t push = hub_cpp.find("diag::SetContentLogging(gates.content_logging);");
            TEST_CHECK(capture != std::string::npos && push != std::string::npos &&
                           capture < push,
                       "fix-r3 R2-15: the pre-push pair is captured before the R2-05 push runs");
            TEST_CHECK(hub_cpp.find("HubDiagGatesAfterSaveFailure(") != std::string::npos &&
                           hub_cpp.find("gates_before_push,") != std::string::npos,
                       "fix-r3 R2-15: the rollback goes through the pure ladder");
            // (d) the refusal is revealed/focused and the apply stays non-modal:
            //     still exactly one MessageBox in the file (the declared-reset
            //     confirm) and still exactly one beep (the fold refusal).
            // final-completion (R2-15 caption): the surface is the
            // kIdSamplingStatus row carrying the SettingsSaveFailed caption,
            // shown AND focused (the R2-01 idiom).
            TEST_CHECK(OccursAfter(hub_cpp, "RevealAndFocus(dlg, kIdSamplingStatus);",
                                   "if (save_failed) {"),
                       "fix-r3 R2-15: the save failure reveals and focuses the "
                       "save-failure caption's page");
            const std::size_t fail_seg_end = hub_cpp.find("UI/SettingsHub/014", fail_at);
            const std::string fail_seg =
                (fail_at != std::string::npos && fail_seg_end != std::string::npos)
                    ? hub_cpp.substr(fail_at, fail_seg_end - fail_at)
                    : std::string();
            TEST_CHECK(!fail_seg.empty() &&
                           fail_seg.find("::MessageBoxW(") == std::string::npos &&
                           fail_seg.find("::MessageBeep") == std::string::npos &&
                           CountOccurrences(hub_cpp, "::MessageBoxW(") == 2 &&
                           CountOccurrences(hub_cpp, "::MessageBeep") == 1,
                       "fix-r3 R2-15: the save-failure surface stays non-modal and adds "
                       "no new beep");
            // (e) the refusal returns BEFORE the apply's own completion line,
            //     so "applied change" is never logged over an un-persisted apply.
            TEST_CHECK(fail_at != std::string::npos &&
                           hub_cpp.find("UI/SettingsHub/006: applied change") > fail_at &&
                           hub_cpp.find("return; // stays open", fail_at) <
                               hub_cpp.find("UI/SettingsHub/006: applied change"),
                       "fix-r3 R2-15: a failed save returns before the apply's completion "
                       "log line (nothing is reported as applied)");
            // (f) the sticky sampling-failure WORDING is not reused for a save
            //     failure (it would state a false reason); the dedicated
            //     SettingsSaveFailed caption is surfaced instead (the
            //     final-completion owner decision from
            //     coder-report-r3-residuals.md §6).
            TEST_CHECK(fail_seg.find("g_sampling_sync_failed = true;") == std::string::npos &&
                           fail_seg.find("StringId::SettingsSamplingSyncFailed") ==
                               std::string::npos,
                       "fix-r3 R2-15: a config-save failure does not claim a policy-sync "
                       "failure");
            TEST_CHECK(fail_seg.find("g_config_save_failed = true;") != std::string::npos &&
                           OccursAfter(hub_cpp,
                                       "SyncSamplingStatus(dlg); // the row states the save failure",
                                       "if (save_failed) {"),
                       "fix-r3 R2-15 caption: the save arm sets the sticky save-failure "
                       "flag and repaints the status row with the caption");
        }
        std::string hub_hpp;
        ReadRepoSrc(L"src\\ui\\settings_hub_window.hpp", hub_hpp);
        TEST_CHECK(hub_hpp.find("struct HubDiagRollback") != std::string::npos &&
                       hub_hpp.find("constexpr HubDiagRollback HubDiagGatesAfterSaveFailure(") !=
                           std::string::npos,
                   "fix-r3 R2-15: the rollback ladder is a pure authority in the header");
    }

    // ---- 8. R2-15 caption (final completion): the honest save-failure string
    // The owner decision recorded in coder-report-r3-residuals.md §6 landed:
    // one dedicated StringId (SettingsSaveFailed) across the 89 locale tables,
    // shown and focused on config save failure so the dialog never refuses
    // without a textual reason and never borrows the sampling-sync wording.
    {
        // (a) pure ladder: the save verdict wins the row; the defaulted
        //     parameter keeps every pre-existing three-argument leg valid.
        TEST_CHECK(sh::HubSamplingStatusId(false, "auto", false, true) ==
                       emebalachat::StringId::SettingsSaveFailed,
                   "fix-r3 R2-15 caption: the pure authority answers the save-failure "
                   "caption for a failed save");
        TEST_CHECK(sh::HubSamplingStatusId(true, "openai", true, true) ==
                       emebalachat::StringId::SettingsSaveFailed &&
                       sh::HubSamplingStatusId(true, "openai", true) ==
                           emebalachat::StringId::SettingsSamplingSyncFailed,
                   "fix-r3 R2-15 caption: the save verdict wins the row and the default "
                   "argument leaves the three-argument ladder unchanged");

        // (b) the i18n id: KO/EN authored copies, completeness across the
        //     authored locales, and the source wiring (one Get() case, 88
        //     designators, the English positional literal before the AUTO chip).
        const emebalachat::UiLocale initial = emebalachat::I18n::GetCurrentLocale();
        emebalachat::I18n::SetLocale(emebalachat::UiLocale::English);
        TEST_CHECK(emebalachat::I18n::Get(
                       emebalachat::StringId::SettingsSaveFailed) ==
                       L"Some settings were not saved, and some changes may "
                       L"already be active in the current run",
                   "fix-r4 R2-17: the English table carries the narrowed copy "
                   "(some changes may remain active)");
        emebalachat::I18n::SetLocale(emebalachat::UiLocale::Korean);
        TEST_CHECK(emebalachat::I18n::Get(
                       emebalachat::StringId::SettingsSaveFailed) ==
                       L"일부 설정은 저장되지 않았으며, 일부 변경은 현재 실행에 "
                       L"적용되어 있을 수 있습니다",
                   "fix-r4 R2-17: the Korean table carries the narrowed copy");
        const auto& locales = emebalachat::GetSupportedUiLocales();
        int non_empty = 0;
        for (const emebalachat::UiLocaleEntry& entry : locales) {
            emebalachat::I18n::SetLocale(entry.locale);
            if (!emebalachat::I18n::Get(emebalachat::StringId::SettingsSaveFailed)
                     .empty()) {
                ++non_empty;
            }
        }
        TEST_CHECK(non_empty == static_cast<int>(locales.size()),
                   "fix-r3 R2-15 caption: the caption resolves non-empty in every "
                   "authored locale (no missing locale entries)");
        emebalachat::I18n::SetLocale(initial); // suite-state hygiene

        std::string i18n_src;
        ReadRepoSrc(L"src\\i18n_tables.cpp", i18n_src);
        TEST_CHECK(!i18n_src.empty(),
                   "fix-r3 R2-15 caption: src\\i18n_tables.cpp resolves for the wiring pins");
        if (!i18n_src.empty()) {
            const std::string case_head = "case StringId::SettingsSaveFailed:";
            const std::size_t case_at = i18n_src.find(case_head);
            std::size_t case_count = 0;
            for (std::size_t at = case_at; at != std::string::npos;
                 at = i18n_src.find(case_head, at + 1)) {
                ++case_count;
            }
            const std::size_t line_end = i18n_src.find('\n', case_at);
            TEST_CHECK(case_at != std::string::npos && case_count == 1 &&
                           i18n_src.find("return s.settings_save_failed;", case_at) < line_end,
                       "fix-r3 R2-15 caption: the Get() switch maps the id to the "
                       "settings_save_failed member exactly once");
            const std::string designator = "    .settings_save_failed = ";
            std::size_t designators = 0;
            for (std::size_t at = i18n_src.find(designator); at != std::string::npos;
                 at = i18n_src.find(designator, at + 1)) {
                ++designators;
            }
            TEST_CHECK(designators == 88,
                       "fix-r3 R2-15 caption: the field is designated in all 88 "
                       "designated tables (the positional English one excepted) - "
                       "no locale inherits the default");
            TEST_CHECK(i18n_src.find("\n    L\"Some settings were not saved, and some changes may "
                                     "already be active in the current run\",") !=
                           std::string::npos,
                       "fix-r4 R2-17: the English positional table carries the "
                       "narrowed literal (before the AUTO chip, which stays its "
                       "last initializer)");
        }

        // (c) wiring: the row resolves through the ONE authority with the save
        //     verdict, and the sticky flag is per-hub-open state.
        std::string hub_cpp;
        ReadRepoSrc(L"src\\ui\\settings_hub_window.cpp", hub_cpp);
        TEST_CHECK(hub_cpp.find("HubSamplingStatusId(g_sampling_sync_failed, token") !=
                           std::string::npos &&
                       hub_cpp.find("temperature_zero,") != std::string::npos &&
                       hub_cpp.find("g_config_save_failed)));") != std::string::npos,
                   "fix-r3 R2-15 caption: the status row resolves through "
                   "HubSamplingStatusId with the save verdict");
        TEST_CHECK(hub_cpp.find("g_config_save_failed = true;") != std::string::npos &&
                       hub_cpp.find("g_config_save_failed = false;") != std::string::npos,
                   "fix-r3 R2-15 caption: the sticky save-failure flag is set on the "
                   "save arm and cleared (newer refusal / hub reopen)");
    }

    // ---- 9. R2-18: config-writer failure paths (temp dir only, no live data)
    // SaveToFileLocked itself takes an explicit path, so its success and failure
    // paths are exercised against a private %TEMP% subtree: the target save
    // lands, an unwritable target fails closed, a target occupied by a
    // DIRECTORY fails closed AFTER the temp was created and written (the leg the
    // guard actually exists for - R5-07), and the directory keeps zero ".tmp."
    // orphans. Nothing touches the live user config.json.
    {
        wchar_t temp_dir[MAX_PATH] = {0};
        const UINT temp_len = ::GetTempPathW(MAX_PATH, temp_dir);
        TEST_CHECK(temp_len > 0 && temp_len < MAX_PATH,
                   "fix-r4 R2-18: the temp dir resolves for the writer probes");
        if (temp_len > 0 && temp_len < MAX_PATH) {
            const std::filesystem::path dir =
                std::filesystem::path(temp_dir) / L"emebala_r218_writer_test";
            std::error_code ec;
            std::filesystem::remove_all(dir, ec); // best-effort pre-clean
            std::filesystem::create_directories(dir, ec);
            TEST_CHECK(!ec && std::filesystem::is_directory(dir),
                       "fix-r4 R2-18: the private writer-test dir exists");

            AppConfig cfg;
            const std::filesystem::path good = dir / L"config.json";
            TEST_CHECK(cfg.SaveToFile(good) && std::filesystem::exists(good),
                       "fix-r4 R2-18: a save to a temp path lands the target");

            // Failure path A: make the "directory" an existing FILE, so
            // create_directories(parent) throws before the temp name is even
            // built. This leg fails EARLY: no temp exists, so it cannot witness
            // the guard (the round-4 close review F-01 finding).
            const std::filesystem::path blocker = dir / L"blocker_as_file";
            {
                std::ofstream f(blocker, std::ios::binary);
                f << "x";
            }
            const std::filesystem::path bad = blocker / L"config.json";
            TEST_CHECK(!cfg.SaveToFile(bad),
                       "fix-r4 R2-18: an unwritable target fails closed");

            // Failure path B (fix-r5 R5-07, closes review F-01): the TARGET PATH
            // itself is an existing DIRECTORY, so the parent stays writable and
            // every stage up to the swap succeeds - create_directories(parent),
            // the CREATE_NEW temp open in that same parent, write_all and
            // FlushFileBuffers. Only the swap loses (measured with
            // tools_tmp_261129_consistency/probe_move_failure.py: MoveFileExW
            // answers ERROR_ACCESS_DENIED 5 against a directory target, and the
            // std::filesystem::rename fallback fails on the same shape). The save
            // must therefore fail AFTER the temp was created and written, which is
            // the path SaveTempGuard's destructor exists for: a regressed (no-op)
            // guard would leave a "<target>.tmp.<pid>.<n>" residue behind here and
            // fail the sweep below, so unlike the early-failure leg above, this
            // pin is not vacuous.
            const std::filesystem::path occupied = dir / L"occupied_as_dir";
            std::filesystem::create_directories(occupied, ec);
            TEST_CHECK(!ec && std::filesystem::is_directory(occupied),
                       "fix-r5 R5-07: the directory-target blocker exists");
            TEST_CHECK(!cfg.SaveToFile(occupied),
                       "fix-r5 R5-07: a target that IS a directory fails closed after "
                       "the temp was created, written and flushed");
            TEST_CHECK(std::filesystem::is_directory(occupied) &&
                           std::filesystem::is_empty(occupied),
                       "fix-r5 R5-07: the blocked swap left the target directory "
                       "untouched (no partial swap, no bytes moved in)");

            int orphans = 0;
            for (const auto& entry : std::filesystem::directory_iterator(dir)) {
                if (entry.path().filename().wstring().find(L".tmp.") !=
                    std::wstring::npos) {
                    ++orphans;
                }
            }
            TEST_CHECK(orphans == 0,
                       "fix-r5 R5-07: the RAII temp guard removed the mid-flight temp "
                       "on the move-failure path (no .tmp. orphan); pre-fix this sweep "
                       "ran only on a leg that never creates a temp");
            std::filesystem::remove_all(dir, ec);
        }
    }

    // ---- 9b. fix-r5 source pins: the writer legs a headless file fixture
    // cannot stage (the reparse rejection is unreachable without a pre-planted
    // reparse point - CREATE_NEW refuses ANY existing object first, measured in
    // the security-close round), so the guard, the progress bound and the
    // reparse refusal are pinned where they live: inside SaveToFileLocked.
    {
        std::string config_src;
        const bool have_cfg = ReadRepoSrc(L"src\\config_storage.cpp", config_src);
        TEST_CHECK(have_cfg, "fix-r5 R5-07: src/config_storage.cpp resolves for the writer pins");
        if (have_cfg) {
            const std::size_t locked_at =
                config_src.find("bool AppConfig::SaveToFileLocked(");
            const std::size_t body_end =
                locked_at == std::string::npos
                    ? std::string::npos
                    : config_src.find("\nstd::string AppConfig::ToJsonString()",
                                      locked_at);
            const std::string body =
                (locked_at != std::string::npos && body_end != std::string::npos)
                    ? config_src.substr(locked_at, body_end - locked_at)
                    : std::string();
            TEST_CHECK(!body.empty(),
                       "fix-r5 R5-07: the SaveToFileLocked body is locatable");
            TEST_CHECK(body.find("FILE_FLAG_OPEN_REPARSE_POINT") != std::string::npos &&
                           body.find("(info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0") !=
                               std::string::npos,
                       "fix-r5 R2-18/R5-07: the reopen-reparse refusal is INSIDE the "
                       "writer (the leg no unprivileged file fixture can stage)");
            // R5-02: the write loop must not be able to spin without progress
            // while mutex_ is held.
            TEST_CHECK(OccursAfter(body, "if (written == 0) {", "while (written_total < size)"),
                       "fix-r5 R5-02: write_all fails closed on a zero-progress "
                       "WriteFile success instead of spinning inside mutex_");
            // R5-01: the two create-stage refusals are distinguishable in the
            // shape-only log (codes only, no path, no bytes).
            TEST_CHECK(body.find("CFG/Save/002: config temp create refused") !=
                           std::string::npos,
                       "fix-r5 R5-01: the create-stage refusal gets a shape-only line");
            TEST_CHECK(body.find("CFG/Save/003: config temp reparse rejected") !=
                           std::string::npos,
                       "fix-r5 R5-01: the reparse rejection gets a shape-only line");
            TEST_CHECK(OccursAfter(body, "CFG/Save/001: config temp cleanup failed",
                                   "~SaveTempGuard()"),
                       "fix-r5 R5-04: a temp the guard could not remove is logged "
                       "(shape-only) instead of silently accumulating");
            // The DIAG lines are shape-only by construction: no path or content
            // argument reaches them from the writer.
            TEST_CHECK(body.find("tmp_path.c_str(), static_cast") == std::string::npos &&
                           body.find("CFG/Save/001: config temp cleanup failed (%s)") ==
                               std::string::npos &&
                           body.find("CFG/Save/002: config temp create refused (%s)") ==
                               std::string::npos,
                       "fix-r5 R5-01/R5-04: no temp path or config byte is logged "
                       "from the writer's failure arms");
            // The guard still releases only after a landed swap (2 release
            // points: MoveFileExW and the rename fallback).
            TEST_CHECK(CountOccurrences(body, "temp_guard.Release();") == 2,
                       "fix-r5 R5-07: the guard releases exactly on the two landed-swap "
                       "paths and nowhere else");
            // fix-r6 R6-01 (261128_0001 last micro): the guard arms only AFTER
            // the CREATE_NEW open succeeds, so a collision at the unique name
            // keeps its pre-existing object (no delete, no false CFG/Save/001).
            TEST_CHECK(OccursAfter(body, "temp_guard.Arm(tmp_path);",
                                   "CFG/Save/002: config temp create refused"),
                       "fix-r6 R6-01: SaveTempGuard is armed only after CreateFileW "
                       "succeeds - a CREATE_NEW collision path reaches the return "
                       "with the guard still unarmed");
            TEST_CHECK(body.find("if (armed_ && !released_)") != std::string::npos,
                       "fix-r6 R6-01: the guard destructor is armed-gated (an "
                       "unarmed guard removes nothing)");
            // fix-r6 R6-02: the reparse DIAG code is captured only when
            // GetFileInformationByHandle fails.
            TEST_CHECK(body.find("info_ok ? DWORD{0} : ::GetLastError()") !=
                               std::string::npos &&
                           OccursAfter(body, "reparse_err", "GetFileInformationByHandle"),
                       "fix-r6 R6-02: reparse_err is set only when "
                       "GetFileInformationByHandle fails (a pure reparse rejection "
                       "logs err=0, never a stale GetLastError code)");
        }
    }

    // ---- 9c. fix-r6 R6-01 (261128_0001 last micro): a CREATE_NEW collision
    // preserves the pre-existing object -------------------------------------
    // The unique temp name is "<target>.tmp.<pid>.<seq>.<nonce>" (270101
    // W1R-SEC14 added the 16-hex CSPRNG nonce), so an object planted at the
    // name the next save will use collides the CREATE_NEW open. The
    // SaveTempGuard must still be UNARMED at that point: the pre-existing
    // object is not ours to delete (and a remove attempt on it would also be a
    // false CFG/Save/001 cleanup). The R5-07 shape (target IS an existing
    // directory) fails the save AFTER the temp is created, and the move-retry
    // backoff (Sleep 100/200 ms) keeps the temp on disk long enough for the
    // watcher thread to read the exact name. The nonce is random now, so the
    // collision leg pins it through the SetConfigTempNonceHexForTest seam.
    {
        wchar_t temp_dir[MAX_PATH] = {0};
        const UINT temp_len = ::GetTempPathW(MAX_PATH, temp_dir);
        TEST_CHECK(temp_len > 0 && temp_len < MAX_PATH,
                   "fix-r6 R6-01: the temp dir resolves for the collision probe");
        if (temp_len > 0 && temp_len < MAX_PATH) {
            const std::filesystem::path dir =
                std::filesystem::path(temp_dir) / L"emebala_r601_collision_test";
            std::error_code ec;
            std::filesystem::remove_all(dir, ec); // best-effort pre-clean
            std::filesystem::create_directories(dir, ec);
            TEST_CHECK(!ec && std::filesystem::is_directory(dir),
                       "fix-r6 R6-01: the private collision-test dir exists");

            AppConfig cfg;

            // Leg 1: learn the EXACT live counter value from the probe's temp
            // name. The probe target IS a directory (R5-07), so only the swap
            // loses and the temp lives through the move-retry sleeps.
            const std::filesystem::path probe_target = dir / L"probe_as_dir";
            std::filesystem::create_directories(probe_target, ec);
            std::wstring seen;
            std::atomic<bool> watching{true};
            std::thread watcher([&] {
                while (watching.load(std::memory_order_relaxed) && seen.empty()) {
                    std::error_code dec;
                    for (std::filesystem::directory_iterator it(dir, dec), end;
                         !dec && it != end; it.increment(dec)) {
                        const std::wstring name = it->path().filename().wstring();
                        if (name.find(L".tmp.") != std::wstring::npos) {
                            seen = name;
                            break;
                        }
                    }
                    ::Sleep(1);
                }
            });
            const bool probe_failed = !cfg.SaveToFile(probe_target);
            watching.store(false, std::memory_order_relaxed);
            watcher.join();
            TEST_CHECK(probe_failed,
                       "fix-r6 R6-01: the directory-target probe fails closed after "
                       "its temp was created (the R5-07 shape)");
            // 270101 W1R-SEC14: the temp name gained a 64-bit CSPRNG hex nonce
            // after the pid+seq pair (<target>.tmp.<pid>.<seq>.<16 hex>), so the
            // pre-SEC14 exact-name pin is updated to the new shape: the watcher
            // reads the suffix and checks the trailing 16-char hex nonce, then
            // pins the seq-collision semantics with the test nonce seam (the
            // nonce is random, so a planted name can no longer be predicted).
            const std::wstring suffix =
                L".tmp." + std::to_wstring(::GetCurrentProcessId()) + L".";
            const std::wstring prefix = L"probe_as_dir" + suffix;
            const bool name_ok = seen.size() > prefix.size() &&
                                 seen.compare(0, prefix.size(), prefix) == 0;
            TEST_CHECK(!seen.empty() && name_ok,
                       "fix-r6 R6-01: the watcher read the exact temp name "
                       "(<target>.tmp.<pid>.<seq>.<nonce>) off the probe leg");
            // Parse "<seq>.<nonce>": the tail after the last '.' is the 16-char
            // lowercase-hex CSPRNG nonce (W1R-SEC14).
            const std::wstring tail = name_ok ? seen.substr(prefix.size()) : std::wstring();
            const std::size_t dot = tail.find(L'.');
            const std::wstring seq_part = dot == std::wstring::npos ? std::wstring() : tail.substr(0, dot);
            const std::wstring nonce_part = dot == std::wstring::npos ? std::wstring() : tail.substr(dot + 1);
            bool nonce_hex = nonce_part.size() == 16;
            for (const wchar_t c : nonce_part) {
                const bool digit = c >= L'0' && c <= L'9';
                const bool lower = c >= L'a' && c <= L'f';
                if (!digit && !lower) nonce_hex = false;
            }
            TEST_CHECK(name_ok && !seq_part.empty() && nonce_hex,
                       "270101 W1R-SEC14: the config temp name carries the "
                       "pid.<seq>.<16 lowercase hex nonce> shape");
            unsigned long long seq = 0;
            if (name_ok) {
                seq = std::wcstoull(seq_part.c_str(), nullptr, 10);
            }

            // Leg 2: with the W1R-SEC14 nonce pinned to a known 16-hex value via
            // the test seam, the NEXT save builds the same-fixed name
            // (seq+1 + that nonce); planting it forces the CREATE_NEW collision.
            // Every planted object must survive byte-untouched. The seam is
            // cleared right after so the production CSPRNG resumes.
            const std::filesystem::path target = dir / L"collision_target.json";
            const wchar_t* const kPinnedNonce = L"0123456789abcdef";
            emebalachat::SetConfigTempNonceHexForTest(kPinnedNonce);
            std::filesystem::path plants[3];
            for (int k = 0; k < 3; ++k) {
                plants[k] = std::filesystem::path(
                    target.native() + suffix + std::to_wstring(seq + 1 + k) + L"." +
                    kPinnedNonce);
                std::ofstream pf(plants[k], std::ios::binary);
                pf << "PLANTED";
            }
            const bool collided_save = cfg.SaveToFile(target);
            emebalachat::SetConfigTempNonceHexForTest(nullptr);
            TEST_CHECK(!collided_save,
                       "fix-r6 R6-01: a CREATE_NEW collision fails the save closed");
            for (const auto& plant : plants) {
                std::ifstream pf(plant, std::ios::in | std::ios::binary);
                std::stringstream buf;
                buf << pf.rdbuf();
                TEST_CHECK(std::filesystem::exists(plant) && buf.str() == "PLANTED",
                           "fix-r6 R6-01: the pre-existing object at the collision "
                           "name survives byte-untouched (never deleted and never "
                           "rewritten by an armed guard)");
            }
            TEST_CHECK(!std::filesystem::exists(target),
                       "fix-r6 R6-01: the collided save wrote no target");
            std::filesystem::remove_all(dir, ec);
        }
    }

    // ---- 10. fix-r5 R5-03/R5-06: the save-failure arm, BEHAVIORALLY -------
    // The recorded residual of the security-close unit was that this arm could
    // only be pinned STRUCTURALLY, because the hub's own SaveToFile() resolves
    // GetDefaultConfigPath() through the FOLDERID_LocalAppData known folder,
    // which no redirect can move without overwriting the live user config.json.
    // HubActions::save_config (R5-06) replaces ONLY the persist step, so the
    // failure arm, the reopen seeding (R5-03) and the kept-live runtime pair now
    // run against a REAL hidden hub with zero user-state side effect: the seam
    // writes nothing and the policy store lives in a temp dir.
    {
        const std::string log_dir = UniqueTempDir("fix_r5_seed");
        const std::string pol_dir = UniqueTempDir("fix_r5_seed_pol");
        const bool prior_enabled = diag::IsEnabled();
        const bool prior_content = diag::ContentLoggingEnabled();
        const bool we_own_logger = !diag::IsInitialized();
        if (!log_dir.empty() && !pol_dir.empty()) {
            if (we_own_logger) {
                TEST_CHECK(diag::Init(log_dir),
                           "fix-r5 R5-06: the logger is Init'ed on a private temp dir");
            }
            // 270101 W1R-DRIFT08: pin the policy store root to the staged temp
            // dir (RAII reset at block exit); the policy sync must SUCCEED (an
            // absent store is Created, not refused).
            R2PolicyRootStage policy_root_stage(pol_dir);
            int save_calls = 0;
            bool save_verdict = false; // what the seam answers
            emebalachat::HubActions seam;
            seam.apply_extra = [](const sh::HubExtraSettings&) {};
            seam.save_config = [&](emebalachat::AppConfig&) {
                ++save_calls;
                return save_verdict;
            };
            emebalachat::AppConfig cfg;
            emebalachat::HubRuntimeState runtime;

            // (a) ENABLE direction, persist FAILED: the runtime keeps the pair
            // the boxes show (both ON), the config MEMORY pair reverts to the
            // file's (both OFF), and a REOPENED hub re-seeds both boxes ON from
            // the runtime instead of OFF from the reverted file - the
            // UI-vs-runtime contradiction this round closes.
            diag::SetContentLogging(false);
            diag::SetEnabled(false);
            save_verdict = false;
            save_calls = 0;
            emebalachat::SetHubActions(seam);
            HWND dlg = emebalachat::CreateSettingsHubForTest(cfg, runtime);
            TEST_CHECK(dlg != nullptr && ::IsWindow(dlg),
                       "fix-r5 R5-06: the hidden hub is live for the failed-save leg");
            if (dlg != nullptr) {
                TEST_CHECK(::SendMessageW(::GetDlgItem(dlg, sh::kIdDiagLogEnabled),
                                          BM_GETCHECK, 0, 0) == BST_UNCHECKED,
                           "fix-r5 R5-03: a clean session seeds the box from the OFF "
                           "runtime pair (no phantom grant)");
                ::SendMessageW(::GetDlgItem(dlg, sh::kIdDiagLogEnabled), BM_SETCHECK,
                               BST_CHECKED, 0);
                ::SendMessageW(::GetDlgItem(dlg, sh::kIdDiagLogContent), BM_SETCHECK,
                               BST_CHECKED, 0);
                ::SendMessageW(dlg, WM_COMMAND, MAKEWPARAM(IDOK, BN_CLICKED), 0);
                TEST_CHECK(save_calls == 1 && ::IsWindow(dlg),
                           "fix-r5 R5-06: the seam ran once and the refusal keeps the "
                           "dialog open for retry");
                TEST_CHECK(diag::IsEnabled() && diag::ContentLoggingEnabled(),
                           "fix-r4 R2-16: the failed save keeps the pushed pair live - "
                           "the runtime equals the visible draft (behavioral)");
                TEST_CHECK(!cfg.diag_log_enabled && !cfg.diag_log_content,
                           "fix-r3 R2-15: only the config MEMORY pair reverts to the "
                           "surviving file (disk/memory agree)");
                TEST_CHECK(R2WindowText(dlg, sh::kIdSamplingStatus) ==
                               emebalachat::I18n::Get(
                                   emebalachat::StringId::SettingsSaveFailed),
                           "fix-r3 R2-15 caption: the row states the save failure");
                // [취소] closes the dialog WITHOUT re-pushing anything (R5-05:
                // cancel discards the draft, not the stores an apply touched).
                ::SendMessageW(dlg, WM_COMMAND, MAKEWPARAM(IDCANCEL, BN_CLICKED), 0);
                TEST_CHECK(!::IsWindow(dlg),
                           "fix-r5 R5-05: [취소] after the refusal closes the hub");
                TEST_CHECK(diag::IsEnabled() && diag::ContentLoggingEnabled(),
                           "fix-r5 R5-05: cancel leaves the kept-live pair alone "
                           "(no hidden un-apply on the cancel path)");

                // REOPEN: the boxes must show the live pair (both ON), so the
                // dialog never contradicts the logger.
                HWND dlg_re = emebalachat::CreateSettingsHubForTest(cfg, runtime);
                TEST_CHECK(dlg_re != nullptr && ::IsWindow(dlg_re),
                           "fix-r5 R5-03: the hub reopens (fresh seed) after the refusal");
                if (dlg_re != nullptr) {
                    TEST_CHECK(::SendMessageW(::GetDlgItem(dlg_re, sh::kIdDiagLogEnabled),
                                              BM_GETCHECK, 0, 0) == BST_CHECKED &&
                                   ::SendMessageW(::GetDlgItem(dlg_re, sh::kIdDiagLogContent),
                                                  BM_GETCHECK, 0, 0) == BST_CHECKED,
                               "fix-r5 R5-03: a reopened hub seeds BOTH boxes from the "
                               "effective runtime gates, not the reverted config");
                    // The visible intent now lands: an UNEDITED [확인] with a
                    // working persist writes exactly the pair on screen (the fold
                    // diffs against the persisted mirror, so the divergence is a
                    // real pending change instead of a silent no-op).
                    save_calls = 0;
                    save_verdict = true;
                    ::SendMessageW(dlg_re, WM_COMMAND, MAKEWPARAM(IDOK, BN_CLICKED), 0);
                    TEST_CHECK(!::IsWindow(dlg_re) && save_calls == 1,
                               "fix-r5 R5-03: an unedited retry persists the visible "
                               "pair instead of folding to no change");
                    TEST_CHECK(cfg.diag_log_enabled && cfg.diag_log_content,
                               "fix-r5 R5-03: the config pair now matches the runtime "
                               "(the unpersisted grant is closed, disk catches up)");
                }
            }

            // (b) WITHDRAWAL direction, persist FAILED: consent still fails
            // CLOSED. The runtime keeps the OFF draft, the memory pair reverts to
            // the file's ON grant, and a reopened hub shows UNCHECKED boxes over
            // an ON file, so a user who withdrew consent is never shown a grant
            // the logger is not honouring - and the retry lands the withdrawal.
            diag::SetContentLogging(true);
            diag::SetEnabled(true);
            emebalachat::AppConfig granted;
            granted.diag_log_enabled = true;
            granted.diag_log_content = true;
            save_verdict = false;
            save_calls = 0;
            emebalachat::SetHubActions(seam);
            HWND dlg_w = emebalachat::CreateSettingsHubForTest(granted, runtime);
            if (dlg_w != nullptr) {
                ::SendMessageW(::GetDlgItem(dlg_w, sh::kIdDiagLogEnabled), BM_SETCHECK,
                               BST_UNCHECKED, 0);
                ::SendMessageW(::GetDlgItem(dlg_w, sh::kIdDiagLogContent), BM_SETCHECK,
                               BST_UNCHECKED, 0);
                ::SendMessageW(dlg_w, WM_COMMAND, MAKEWPARAM(IDOK, BN_CLICKED), 0);
                TEST_CHECK(save_calls == 1 && ::IsWindow(dlg_w),
                           "fix-r5 R5-06: the withdrawal apply reached the failing seam");
                TEST_CHECK(!diag::IsEnabled() && !diag::ContentLoggingEnabled(),
                           "fix-r4 R2-16: a WITHDRAWN consent stays CLOSED after a "
                           "failed save (behavioral, not only ladder-pure)");
                TEST_CHECK(granted.diag_log_enabled && granted.diag_log_content,
                           "fix-r5 R2-16: the memory pair reverted to the file's ON "
                           "grant while the runtime stays OFF (the fail-closed asymmetry)");
                // [취소] first: CreateSettingsHubForTest re-uses a LIVE hub
                // (the single-instance contract), so a fresh seed needs the
                // refused window gone.
                ::DestroyWindow(dlg_w);
                HWND dlg_w2 = emebalachat::CreateSettingsHubForTest(granted, runtime);
                if (dlg_w2 != nullptr) {
                    TEST_CHECK(::SendMessageW(::GetDlgItem(dlg_w2, sh::kIdDiagLogEnabled),
                                              BM_GETCHECK, 0, 0) == BST_UNCHECKED &&
                                   ::SendMessageW(::GetDlgItem(dlg_w2, sh::kIdDiagLogContent),
                                                  BM_GETCHECK, 0, 0) == BST_UNCHECKED,
                               "fix-r5 R5-03: the reopen of a withdrawn consent shows "
                               "UNCHECKED boxes over a file that still says ON");
                    save_verdict = true;
                    save_calls = 0;
                    ::SendMessageW(dlg_w2, WM_COMMAND, MAKEWPARAM(IDOK, BN_CLICKED), 0);
                    TEST_CHECK(!::IsWindow(dlg_w2) && save_calls == 1 &&
                                   !granted.diag_log_enabled && !granted.diag_log_content,
                               "fix-r5 R5-03: the retry lands the withdrawal into the "
                               "config pair (runtime and disk agree again)");
                }
            }

            emebalachat::SetHubActions(emebalachat::HubActions{});
            // policy_root_stage restores the production store root at block exit.
            diag::SetEnabled(prior_enabled);
            diag::SetContentLogging(prior_content);
            if (we_own_logger) {
                diag::Shutdown();
            }
            std::error_code ec;
            std::filesystem::remove_all(log_dir, ec);
            std::filesystem::remove_all(pol_dir, ec);
        }
    }

    // ---- 11. fix-r5 R5-05/R5-08: the narrowed claims stay narrowed ---------
    // The close-round reviews filed the over-claim class twice (the security
    // seat's findings 1/2: a rollback promise that contradicts the fail-CLOSED
    // rule, and a "[취소] discards completely" promise the ladder no longer
    // makes). The shipped text now says what the code does; these pins stop the
    // superseded wording from regrowing in the files a maintainer reads.
    {
        const wchar_t* prose_sources[] = {L"README.md", L"AGENTS.md",
                                          L"src\\ui\\settings_hub_window.cpp",
                                          L"src\\ui\\settings_hub_window.hpp"};
        const char* stale_needles[] = {
            "out-run the file",         // R2-15's (reversed) promise
            "fails open instead",       // same claim, README wording
            "discards completely",      // R5-05: only the PERSISTED half discards
            "Could not save the settings",        // pre-R2-17 caption
            "\xec\x84\x9c\xec\x9e\x85\xec\x9d\x84 \xec\xa0\x80\xec\x9e\xa5\xed\x95\x98"
            "\xec\xa7\x80 \xeb\xaa\xbb\xed\x96\x88\xec\x8a\xb5\xeb\x8b\x88"  // KO same
        };
        for (const wchar_t* rel : prose_sources) {
            std::string src;
            if (!ReadRepoSrc(rel, src)) {
                TEST_CHECK(false, "fix-r5 R5-08: the prose source resolves for the pin");
                continue;
            }
            bool clean = true;
            for (const char* needle : stale_needles) {
                if (src.find(needle) != std::string::npos) clean = false;
            }
            TEST_CHECK(clean,
                       "fix-r5 R5-05/R5-08: no superseded rollback / complete-discard / "
                       "old-caption wording survives in the shipped prose");
        }
        // The live rule IS stated, in both public documents (absence of the old
        // claim alone would not prove the new one is documented).
        std::string readme;
        std::string agents;
        if (ReadRepoSrc(L"README.md", readme) && ReadRepoSrc(L"AGENTS.md", agents)) {
            TEST_CHECK(readme.find("consent fails CLOSED") != std::string::npos &&
                           agents.find("consent fails CLOSED") != std::string::npos,
                       "fix-r5 R5-08: README and AGENTS both state the fail-CLOSED rule");
            TEST_CHECK(readme.find("R5-03") != std::string::npos &&
                           agents.find("R5-03") != std::string::npos,
                       "fix-r5 R5-08: both documents also name the reopen-seeding rule "
                       "the same close unit added");
        }
        // The KO/EN caption itself is pinned behaviorally in section 8; here the
        // CHANGELOG bullet that quotes it must not drift back either.
        std::string changelog;
        if (ReadRepoSrc(L"CHANGELOG.txt", changelog)) {
            TEST_CHECK(changelog.find("some changes may already be active in the current run") !=
                           std::string::npos,
                       "fix-r5 R5-08: the CHANGELOG quotes the narrowed caption");
        }
    }

    // ---- 261226_0001 review remediation (F-04): the badge checkbox is a
    // DRAFT, and the flag has other writers while the hub is open (a tray
    // double-click persists it). The apply used to write the stale seed back,
    // silently reverting the newer action.
    {
        const emebalachat::HubActions saved = emebalachat::GetHubActions();
        {
            emebalachat::HubActions actions;
            actions.apply_extra = [](const sh::HubExtraSettings&) {};
            actions.after_apply = [](const sh::HubApplyResult&) {};
            actions.save_config = [](emebalachat::AppConfig&) { return true; };
            emebalachat::SetHubActions(std::move(actions));
        }

        // (a) UNTOUCHED checkbox adopts the LIVE value.
        {
            emebalachat::AppConfig cfg; // badge seed = true
            emebalachat::HubRuntimeState runtime;
            HWND dlg = emebalachat::CreateSettingsHubForTest(cfg, runtime);
            TEST_CHECK(dlg != nullptr && ::IsWindow(dlg),
                       "F-04: the hidden hub opens with the seeded badge state");
            if (dlg != nullptr) {
                cfg.SetBadgeVisible(false); // the tray double-click meanwhile
                ::SendMessageW(dlg, WM_COMMAND, MAKEWPARAM(IDOK, BN_CLICKED), 0);
                TEST_CHECK(cfg.GetSnapshot().badge_visible == false,
                           "F-04: an UNTOUCHED badge checkbox never reverts the "
                           "outside flip on [OK]");
            }
        }

        // (b) A TOUCHED checkbox keeps the user's intent (no over-correction).
        {
            emebalachat::AppConfig cfg;
            cfg.SetBadgeVisible(false); // seed the dialog with false
            emebalachat::HubRuntimeState runtime;
            HWND dlg = emebalachat::CreateSettingsHubForTest(cfg, runtime);
            if (dlg != nullptr) {
                if (HWND box = ::GetDlgItem(dlg, sh::kIdBadge)) {
                    ::SendMessageW(box, BM_CLICK, 0, 0); // user checks it
                }
                ::SendMessageW(dlg, WM_COMMAND, MAKEWPARAM(IDOK, BN_CLICKED), 0);
                TEST_CHECK(cfg.GetSnapshot().badge_visible == true,
                           "F-04: a TOUCHED badge checkbox still writes the user's "
                           "choice");
            }
        }

        emebalachat::SetHubActions(saved);
    }

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] 261128_0001 fix-r2 ui/privacy completed." << std::endl;
    } else {
        std::cout << "[FAIL] 261128_0001 fix-r2 ui/privacy: "
                  << (g_failed_count - failures_before) << " check(s) failed."
                  << std::endl;
    }
}
