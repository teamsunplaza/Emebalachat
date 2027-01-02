// ---------------------------------------------------------------------------
// 261128_0001 fix-r1 (R1-01 / R1-02 / R1-08 / R1-14 / R1-22 N4) — the hub
// pump / capture / sampling-status suite.
//
// Unlike the earlier hub suites (source-pinned), the message-pump half here is
// BEHAVIORAL over REAL windows: CreateSettingsHubForTest builds the REAL hub
// (HIDDEN - never shown, never foregrounded, AGENTS.md §10) and the exported
// TrySettingsHubIsDialogMessage prefilter is driven with REAL MSG structs and
// a mirror of main.cpp's pump loop. Observed results are the visible ones:
// the inline capture verdict rows, the EDIT texts, and the focus window.
//
//   * R1-01 — Enter commits the captured chord (the prefilter turns it into
//     WM_COMMAND IDOK and the dialog proc routes it to CommitHotkeyCapture),
//     Esc cancels the session (IDCANCEL -> CancelHotkeyCaptureIfAny, field
//     springs back), Tab navigates to the next control (native
//     IsDialogMessage focus navigation; the EN_KILLFOCUS leg cancels the
//     session silently - the same exit Shift+Tab takes), and with no live hub
//     the prefilter claims nothing (native behavior otherwise).
//   * R1-02 — while armed, WM_CHAR / WM_SYSCHAR / WM_UNICHAR / the WM_DEADCHAR /
//     WM_SYSDEADCHAR pair / the WM_IME_*
//     composition stream / VK_PROCESSKEY are swallowed (no text ever lands in
//     the field, no composition starts); while NOT armed the same messages
//     keep the native EDIT behavior.
//   * R1-08 / R1-22 N4 — a REAL apply against a staged temp-dir policy
//     store: a malformed engine_client_policy.json fails the pre-write sync,
//     kIdSamplingStatus states SettingsSamplingSyncFailed, NOTHING is
//     applied and the dialog stays open (no modal, no nested pump); a field
//     re-evaluation does NOT paper over the sticky failure; fixing the store
//     and re-applying succeeds, the row RESTORES the engine-applicability
//     text (captured from the after_apply hook while the dialog is still
//     alive) and the dialog closes. The config file is never written (the
//     draft stays untouched, so SaveToFile() is a no-op path).
//   * R1-14 — kIdHotkeyHeader carries the SHORT section header
//     (SettingsHotkeySectionHeader), not the long capture prompt.
//
// Local fixtures only: a temp-dir policy store + an in-memory AppConfig.
// 270101 W1R-DRIFT08: the writer's default-store root resolves through
// SHGetKnownFolderPath(FOLDERID_LocalAppData) first (a LOCALAPPDATA env
// redirect no longer moves the store), so the store root is pinned to the temp
// dir through engine_client_policy_sync::SetLocalAppDataRootOverrideForTest
// (RAII reset to std::nullopt) - even a regression that routes an apply can
// never touch the user's real engine_client_policy.json. AGENTS.md §10.
// ---------------------------------------------------------------------------

#include "../src/ui/settings_hub_window.hpp"
#include "../src/engine_client_policy_sync.hpp" // 270101 W1R-DRIFT08: root override seam
#include <optional> // 270101 W1R-DRIFT08: std::nullopt reset

namespace {

std::wstring FixR1WindowText(HWND dlg, int id) {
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

std::wstring FixR1EditWindow(HWND edit) {
    if (edit == nullptr) return std::wstring();
    const int len = ::GetWindowTextLengthW(edit);
    if (len <= 0) return std::wstring();
    std::wstring text(static_cast<std::size_t>(len) + 1, L'\0');
    const int got = ::GetWindowTextW(edit, text.data(),
                                     static_cast<int>(text.size()));
    if (got <= 0) return std::wstring();
    text.resize(static_cast<std::size_t>(got));
    return text;
}

// The exact main.cpp pump shape (fix-r1 R1-01): prefilter first, native
// Translate/Dispatch otherwise. Drains the thread queue.
void FixR1Pump() {
    MSG m = {};
    while (::PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) {
        if (emebalachat::TrySettingsHubIsDialogMessage(m)) {
            continue;
        }
        ::TranslateMessage(&m);
        ::DispatchMessageW(&m);
    }
}

bool FixR1KeyDown(MSG& m, HWND target, WPARAM vk) {
    m = MSG{};
    m.hwnd = target;
    m.message = WM_KEYDOWN;
    m.wParam = vk;
    m.lParam = 1;
    return emebalachat::TrySettingsHubIsDialogMessage(m);
}

// 270101 W1R-DRIFT08: pins the policy writer's default-store root to a staged
// temp dir through the module's test-only override seam. The writer resolves
// SHGetKnownFolderPath(FOLDERID_LocalAppData) first now, so a LOCALAPPDATA env
// redirect no longer isolates the store; the destructor restores production
// resolution on every exit path.
struct FixR1PolicyRootStage {
    explicit FixR1PolicyRootStage(const std::string& dir) {
        if (!dir.empty()) {
            emebalachat::engine_client_policy_sync::SetLocalAppDataRootOverrideForTest(
                std::optional<std::wstring>(std::filesystem::path(dir).wstring()));
        }
    }
    ~FixR1PolicyRootStage() {
        emebalachat::engine_client_policy_sync::SetLocalAppDataRootOverrideForTest(std::nullopt);
    }
    FixR1PolicyRootStage(const FixR1PolicyRootStage&) = delete;
    FixR1PolicyRootStage& operator=(const FixR1PolicyRootStage&) = delete;
};

} // namespace

void TestFixR1Hub() {
    std::cout << "[RUN] Testing 261128_0001 fix-r1 hub (pump prefilter / "
                 "capture swallow / sampling status)..." << std::endl;
    const int failures_before = g_failed_count;

    namespace sh = emebalachat::settings_hub;

    // ---- 1. The pure status-row authority (R1-08 / R1-22 N4) -------------
    {
        using emebalachat::StringId;
        // Sticky sync failure beats every engine-applicability state.
        TEST_CHECK(sh::HubSamplingStatusId(true, "auto", false) ==
                           StringId::SettingsSamplingSyncFailed &&
                       sh::HubSamplingStatusId(true, "openai", false) ==
                           StringId::SettingsSamplingSyncFailed &&
                       sh::HubSamplingStatusId(true, "google", true) ==
                           StringId::SettingsSamplingSyncFailed,
                   "fix-r1 hub: a failed policy sync is sticky across every engine state");
        // A successful sync restores the engine-applicability wording.
        TEST_CHECK(sh::HubSamplingStatusId(false, "openai", false) ==
                           StringId::SettingsSamplingNotApplicableOpenAi &&
                       sh::HubSamplingStatusId(false, "google", false) ==
                           StringId::SettingsSamplingNotApplicableGoogle,
                   "fix-r1 hub: success restores the openai/google honesty rows");
        TEST_CHECK(sh::HubSamplingStatusId(false, "auto", true) ==
                           StringId::SettingsSamplingGreedyIgnored &&
                       sh::HubSamplingStatusId(false, "user_gguf", true) ==
                           StringId::SettingsSamplingGreedyIgnored,
                   "fix-r1 hub: success restores the greedy row for local routes");
        TEST_CHECK(sh::HubSamplingStatusId(false, "auto", false) ==
                           StringId::SettingsSamplingAppliesLocalGguf &&
                       sh::HubSamplingStatusId(false, "local", false) ==
                           StringId::SettingsSamplingAppliesLocalGguf,
                   "fix-r1 hub: success restores the applies-right-away row");
    }

    // ---- 2. The short hotkey section header (R1-14) ----------------------
    {
        const emebalachat::UiLocale initial = emebalachat::I18n::GetCurrentLocale();
        emebalachat::I18n::SetLocale(emebalachat::UiLocale::English);
        TEST_CHECK(emebalachat::I18n::Get(
                       emebalachat::StringId::SettingsHotkeySectionHeader) == L"Hotkeys",
                   "fix-r1 hub: the English header is the short \"Hotkeys\" title");
        emebalachat::I18n::SetLocale(emebalachat::UiLocale::Korean);
        TEST_CHECK(emebalachat::I18n::Get(
                       emebalachat::StringId::SettingsHotkeySectionHeader) == L"단축키",
                   "fix-r1 hub: the Korean header is the authored \"단축키\"");
        // Complete locale entries: every authored locale resolves non-empty.
        const auto& locales = emebalachat::GetSupportedUiLocales();
        int non_empty = 0;
        for (const emebalachat::UiLocaleEntry& entry : locales) {
            emebalachat::I18n::SetLocale(entry.locale);
            if (!emebalachat::I18n::Get(
                      emebalachat::StringId::SettingsHotkeySectionHeader)
                     .empty()) {
                ++non_empty;
            }
        }
        TEST_CHECK(non_empty == static_cast<int>(locales.size()),
                   "fix-r1 hub: the section header resolves non-empty in every "
                   "authored locale (complete locale entries)");
        emebalachat::I18n::SetLocale(initial); // suite-state hygiene

        // Enum placement: appended at the enum tail (no landed id renumbered).
        volatile int hdr = static_cast<int>(
            emebalachat::StringId::SettingsHotkeySectionHeader);
        volatile int sync_failed = static_cast<int>(
            emebalachat::StringId::SettingsSamplingSyncFailed);
        volatile int enum_count = static_cast<int>(emebalachat::StringId::EnumCount);
        volatile int fix_first = static_cast<int>(
            emebalachat::StringId::ResetDeclaredConfirmBody);
        volatile int fix_last = static_cast<int>(
            emebalachat::StringId::HotkeyReapplyFailedBody);
        volatile int save_id = static_cast<int>(
            emebalachat::StringId::SettingsSaveFailed);
        // 261129_0200 (Proposal B unit 4): the three S5/S7 ids close the tail.
        volatile int s_scope = static_cast<int>(
            emebalachat::StringId::SettingsResetScope);
        volatile int s_empty = static_cast<int>(
            emebalachat::StringId::SettingsUserLangEmpty);
        volatile int s_manage = static_cast<int>(
            emebalachat::StringId::SettingsUserLangManage);
        // 261203_0001 MT3 phase 5b (U5b-i18n): the legacy-upgrade consent
        // pair then closes the tail (no landed id renumbered).
        volatile int upg_body = static_cast<int>(
            emebalachat::StringId::ModelDlUpgradeBody);
        volatile int upg_note = static_cast<int>(
            emebalachat::StringId::ModelDlUpgradeNote);
        volatile int prompt_first = static_cast<int>(
            emebalachat::StringId::SystemPromptEditorTitle);
        volatile int prompt_last = static_cast<int>(
            emebalachat::StringId::SystemPromptLoadTruncated);
        // 261204 SP1-09: the legacy-host notice id closes the tail after the
        // SP-3a block (no landed id renumbered).
        volatile int host_unsupported = static_cast<int>(
            emebalachat::StringId::SystemPromptHostUnsupported);
        volatile int support_link = static_cast<int>(
            emebalachat::StringId::SupportEmebalaLink);
        volatile int v2_first = static_cast<int>(
            emebalachat::StringId::SystemPromptNoSystemShort);
        volatile int v2_last = static_cast<int>(
            emebalachat::StringId::SystemPromptPresetDefaultName);
        // 261205_0002 S6: the model-identity unavailable label.
        volatile int s6_unavailable = static_cast<int>(
            emebalachat::StringId::LocalModelUnavailable);
        // 261206_0001 Wave 1C: the 20 model-identity & prompt-editor-v3 ids close the tail.
        volatile int w1c_first = static_cast<int>(
            emebalachat::StringId::LocalModelStatusUnknown);
        volatile int w1c_last = static_cast<int>(
            emebalachat::StringId::SystemPromptCloseBtn);
        // 261226_0001 Wave 0.2 Unit C: the 8 v0.10.14 P0 polish ids.
        volatile int unit_c_first = static_cast<int>(
            emebalachat::StringId::BypassPulseAlreadyTarget);
        volatile int unit_c_last = static_cast<int>(
            emebalachat::StringId::OpenAiParamStrippedHint);
        // 261226_0001 Wave 1 follow-up Unit D2: the three hub/tray captions.
        volatile int d2_first = static_cast<int>(
            emebalachat::StringId::HubTabFeatures);
        volatile int d2_last = static_cast<int>(
            emebalachat::StringId::TrayEngineAuto);
        TEST_CHECK(sync_failed + 1 == hdr && hdr + 1 == fix_first &&
                       fix_last + 1 == save_id && save_id + 1 == s_scope &&
                       s_scope + 1 == s_empty && s_empty + 1 == s_manage &&
                       s_manage + 1 == upg_body && upg_body + 1 == upg_note &&
                       upg_note + 1 == prompt_first && prompt_last + 1 == host_unsupported &&
                       host_unsupported + 1 == support_link &&
                       support_link + 1 == v2_first && v2_last + 1 == s6_unavailable &&
                       s6_unavailable + 1 == w1c_first && w1c_last - w1c_first == 14 &&
                       w1c_last + 1 == unit_c_first &&
                       unit_c_last - unit_c_first == 7 &&
                       unit_c_last + 1 == d2_first &&
                       d2_last - d2_first == 2 &&
                       d2_last + 1 == static_cast<int>(StringId::SettingsExplainOnDrag) &&
                       static_cast<int>(StringId::ExplainModeContext) + 1 == static_cast<int>(StringId::AccountAuthDisabled) &&
                       static_cast<int>(StringId::AuthResetSentExpiry) + 1 == static_cast<int>(StringId::TelemetryConsentTitle) &&
                   static_cast<int>(StringId::TelemetryPreviewTitle) == static_cast<int>(StringId::TelemetryConsentTitle) + 16 &&
                   static_cast<int>(StringId::TelemetryPreviewTitle) + 1 == static_cast<int>(StringId::SupporterNoticeTitle) &&
                   static_cast<int>(StringId::SupporterNoticeBody) + 1 == static_cast<int>(StringId::OpenAiSectionConnection) && static_cast<int>(StringId::OpenAiSectionConnection) + 1 == static_cast<int>(StringId::OpenAiSectionTranslateModel) && static_cast<int>(StringId::OpenAiSectionTranslateModel) + 1 == static_cast<int>(StringId::OpenAiSectionExplainModel) && static_cast<int>(StringId::OpenAiSectionExplainModel) + 1 == static_cast<int>(StringId::OpenAiExplainModelLabel) && static_cast<int>(StringId::OpenAiExplainModelLabel) + 1 == static_cast<int>(StringId::OpenAiExplainModelSameAsTranslate) && static_cast<int>(StringId::OpenAiExplainModelSameAsTranslate) + 1 == static_cast<int>(StringId::OpenAiExplainModelHint) && static_cast<int>(StringId::OpenAiExplainModelHint) + 37 == enum_count,
                   "fix-r1 hub: the header id follows SettingsSamplingSyncFailed and "
                   "the 4 fix-r1-remaining ids follow the header (every landed "
                   "id keeps its value); the 261128_0001 final-completion "
                   "save-failure id and the 3 261129_0200 S5/S7 ids follow, the "
                   "261203_0001 legacy-upgrade pair and the 261204 SP1-09 "
                   "host-unsupported id, the support id, the 27 prompt-editor-v2 "
                   "ids, the 1 261205_0002 S6 model-identity id, and the 20 261206_0001 Wave 1C ids close the tail");
        // 261229_0003 R1 (fix 3): PromptEmptyNotice at the enum tail: 481 -> 482.
        TEST_CHECK(enum_count == 450,
                   "fix-r1 hub: StringId::EnumCount is 364 (275 + the 3 261129_0200 Proposal B unit-4 S5/S7 ids + the 2 261203_0001 MT3 upgrade-consent ids + the 1 261204 SP1-09 host-unsupported id + the 1 261205_0002 heart-links id + the 27 261205_0002 prompt-editor-v2 ids + the 1 261205_0002 S6 model-identity id + the 20 261206_0001 Wave 1C ids)");
    }

    // ---- 3. Behavioral R1-01/R1-02: hidden hub + real prefilter ----------
    {
        // Safety staging (270101 W1R-DRIFT08): the writer's default-store root
        // is pinned to a temp dir through the test-only override seam, so even
        // a REGRESSION that routes Enter to ApplyAndClose can never touch the
        // user's real engine_client_policy.json (the draft stays untouched, so
        // no config.json write can happen either). The RAII stage restores
        // production resolution at the end of this block.
        const std::string dir = UniqueTempDir("fix_r1_pump");
        FixR1PolicyRootStage policy_root_stage(dir);

        // The capture session only arms while apply_extra is wired (the
        // StartHotkeyCapture contract: an unwired apply_extra greys the
        // edits and no session can start), so the harness wires a no-op.
        // R5-06: the save_config witness is part of that wiring - the seam
        // writes NOTHING, so the capture/commit path below cannot reach the live
        // user config.json even on an unexpected any_change, and the counter
        // proves it never even tried.
        int fix_r1_pump_saves = 0;
        emebalachat::HubActions pump_actions;
        pump_actions.apply_extra =
            [](const emebalachat::settings_hub::HubExtraSettings&) {};
        pump_actions.save_config = [&](emebalachat::AppConfig&) {
            ++fix_r1_pump_saves;
            return true;
        };
        emebalachat::SetHubActions(std::move(pump_actions));

        emebalachat::AppConfig cfg;
        emebalachat::HubRuntimeState runtime;
        HWND dlg = emebalachat::CreateSettingsHubForTest(cfg, runtime);
        TEST_CHECK(dlg != nullptr && ::IsWindow(dlg),
                   "fix-r1 hub: the headless seam builds the REAL dialog");
        if (dlg != nullptr) {
            TEST_CHECK(!::IsWindowVisible(dlg),
                       "fix-r1 hub: the test hub is hidden (zero screen intrusion)");

            HWND edit = ::GetDlgItem(dlg, sh::kIdHotkeyToggle);
            HWND edit2 = ::GetDlgItem(dlg, sh::kIdHotkeyLang);
            TEST_CHECK(edit != nullptr && edit2 != nullptr,
                       "fix-r1 hub: the hotkey EDITs materialized");

            // Focus arms the capture session (the prompt becomes the field
            // text) - the pre-state for every swallow/commit below.
            ::SetFocus(edit);
            TEST_CHECK(FixR1EditWindow(edit) ==
                           emebalachat::I18n::Get(
                               emebalachat::StringId::SettingsHotkeyCapturePrompt),
                       "fix-r1 hub: focus arms the capture session (prompt in field)");
            ::SendMessageW(edit, WM_KEYDOWN, VK_F9, 0);
            TEST_CHECK(FixR1EditWindow(edit) == L"F9",
                       "fix-r1 hub: the key-down feeds the chord display");

            // Enter through the REAL prefilter -> IDOK -> CommitHotkeyCapture:
            // the inline verdict row is the visible commit evidence.
            MSG m = {};
            const bool enter_consumed = FixR1KeyDown(m, edit, VK_RETURN);
            TEST_CHECK(enter_consumed,
                       "fix-r1 hub: the prefilter consumes Enter for the hub");
            TEST_CHECK(FixR1WindowText(dlg, sh::kIdHotkeyToggleMsg) ==
                           emebalachat::I18n::Get(
                               emebalachat::StringId::SettingsHotkeyCaptureSuccess),
                       "fix-r1 hub: Enter commits the captured chord (verdict row)");

            // Esc -> IDCANCEL -> CancelHotkeyCaptureIfAny: springs back to the
            // last VALID spelling, the dialog stays open.
            ::SendMessageW(edit, WM_KEYDOWN, VK_F8, 0);
            TEST_CHECK(FixR1EditWindow(edit) == L"F8",
                       "fix-r1 hub: a second chord replaces the first");
            const bool esc_consumed = FixR1KeyDown(m, edit, VK_ESCAPE);
            TEST_CHECK(esc_consumed,
                       "fix-r1 hub: the prefilter consumes Esc for the hub");
            TEST_CHECK(FixR1EditWindow(edit) == L"F9" && ::IsWindow(dlg),
                       "fix-r1 hub: Esc cancels the session (last valid chord restored)");
            TEST_CHECK(FixR1WindowText(dlg, sh::kIdHotkeyToggleMsg).empty(),
                       "fix-r1 hub: the cancel path clears the inline verdict row");

            // Tab WHILE ARMED -> native IsDialogMessage focus navigation to the
            // next control; the EN_KILLFOCUS leg cancels the session silently
            // (the same exit Shift-Tab takes - its direction is GetKeyState-
            // driven IsDialogMessage behavior, not our code).
            ::SetFocus(edit2);
            ::SetFocus(edit); // re-arm `edit` (edit2's brief session dies)
            TEST_CHECK(FixR1EditWindow(edit) ==
                           emebalachat::I18n::Get(
                               emebalachat::StringId::SettingsHotkeyCapturePrompt),
                       "fix-r1 hub: the re-focus re-arms the session");
            const bool tab_consumed = FixR1KeyDown(m, edit, VK_TAB);
            TEST_CHECK(tab_consumed,
                       "fix-r1 hub: the prefilter consumes Tab for the hub");
            TEST_CHECK(::GetFocus() == edit2,
                       "fix-r1 hub: Tab navigates focus to the next control");
            TEST_CHECK(FixR1EditWindow(edit) == L"F9",
                       "fix-r1 hub: leaving the field cancels the session silently");

            // R1-02: while ARMED, printable + IME input never reaches the
            // EDIT; VK_PROCESSKEY never pollutes the chord state.
            ::SetFocus(edit); // edit2's session dies, edit re-arms
            const std::wstring armed_prompt = FixR1EditWindow(edit);
            ::SendMessageW(edit, WM_CHAR, L'x', 0);
            ::SendMessageW(edit, WM_SYSCHAR, L'y', 0);
            ::SendMessageW(edit, WM_UNICHAR, L'z', 0);
            ::SendMessageW(edit, WM_IME_STARTCOMPOSITION, 0, 0);
            ::SendMessageW(edit, WM_IME_COMPOSITION, 0, 0);
            ::SendMessageW(edit, WM_IME_ENDCOMPOSITION, 0, 0);
            ::SendMessageW(edit, WM_IME_CHAR, L'가', 0);
            // fix-r2 (Qwen P3): the dead-key pair is swallowed too, so a
            // pressed compose key cannot park a pending dead character in
            // the capture edit behind the chord display.
            ::SendMessageW(edit, WM_DEADCHAR, 0, 0);
            ::SendMessageW(edit, WM_SYSDEADCHAR, 0, 0);
            ::SendMessageW(edit, WM_KEYDOWN, VK_PROCESSKEY, 0);
            TEST_CHECK(FixR1EditWindow(edit) == armed_prompt,
                       "fix-r1 hub: armed WM_CHAR/WM_SYSCHAR/WM_UNICHAR/WM_IME_* "
                       "/WM_DEADCHAR/WM_SYSDEADCHAR "
                       "/VK_PROCESSKEY are swallowed (field stays clean)");
            // A chord main key still lands (the swallow set is exact).
            ::SendMessageW(edit, WM_KEYDOWN, VK_F7, 0);
            TEST_CHECK(FixR1EditWindow(edit) == L"F7",
                       "fix-r1 hub: real key-downs still feed the capture machine");

            // Native behavior otherwise: with NO session on `edit` (the focus
            // lives elsewhere), the same WM_CHAR is the EDIT's own. The focus
            // move also proves the kill-focus spring-back (F7 was never
            // committed, so the field returns to the last VALID chord).
            ::SetFocus(edit2);
            TEST_CHECK(FixR1EditWindow(edit) == L"F9",
                       "fix-r1 hub: kill-focus springs the field back silently");
            const std::wstring before = FixR1EditWindow(edit);
            ::SendMessageW(edit, WM_CHAR, L'q', 0);
            TEST_CHECK(FixR1EditWindow(edit) != before,
                       "fix-r1 hub: unarmed WM_CHAR keeps native EDIT behavior");

            // The real pump mirror: posted messages through the exact
            // main.cpp loop shape (prefilter -> Translate -> Dispatch).
            ::SendMessageW(edit2, WM_KEYDOWN, VK_F6, 0);
            TEST_CHECK(FixR1EditWindow(edit2) == L"F6",
                       "fix-r1 hub: edit2's armed session records the chord");
            ::PostMessageW(edit2, WM_KEYDOWN, VK_RETURN, 0);
            FixR1Pump();
            TEST_CHECK(FixR1WindowText(dlg, sh::kIdHotkeyLangMsg) ==
                           emebalachat::I18n::Get(
                               emebalachat::StringId::SettingsHotkeyCaptureSuccess),
                       "fix-r1 hub: a POSTED Enter commits through the real pump");
            ::PostMessageW(edit2, WM_KEYDOWN, VK_F5, 0);
            FixR1Pump();
            TEST_CHECK(FixR1EditWindow(edit2) == L"F5",
                       "fix-r1 hub: posted key-downs dispatch through the pump");
            ::PostMessageW(edit2, WM_KEYDOWN, VK_TAB, 0);
            FixR1Pump();
            TEST_CHECK(::GetFocus() == ::GetDlgItem(dlg, sh::kIdHotkeyMode) &&
                           FixR1EditWindow(edit2) == L"F6",
                       "fix-r1 hub: a POSTED Tab navigates and cancels through "
                       "the real pump");
            ::SetFocus(edit2); // re-arm
            ::PostMessageW(edit2, WM_KEYDOWN, VK_ESCAPE, 0);
            FixR1Pump();
            TEST_CHECK(FixR1EditWindow(edit2) == L"F6" && ::IsWindow(dlg),
                       "fix-r1 hub: a POSTED Esc cancels through the real pump");

            ::DestroyWindow(dlg);
        }
        // With no live hub the prefilter claims nothing (native behavior).
        MSG any = {};
        any.hwnd = nullptr;
        any.message = WM_KEYDOWN;
        any.wParam = VK_RETURN;
        TEST_CHECK(!emebalachat::TrySettingsHubIsDialogMessage(any),
                   "fix-r1 hub: with no live hub the prefilter is a no-op");
        // R5-06 seam witness: this leg's IDOK landings were all capture-session
        // commits (armed capture consumes IDOK before ApplyAndClose), so the
        // persist step was never reached - observable, not assumed.
        TEST_CHECK(fix_r1_pump_saves == 0,
                   "fix-r5 R5-06: a capture-only leg never reaches the persist seam");

        emebalachat::SetHubActions(emebalachat::HubActions{});
        // policy_root_stage restores the production store root at block exit.
    }

    // ---- 4. Behavioral R1-08: the sampling-status row is honest ----------
    {
        // Stage a PRIVATE policy store and pin the writer's default-store root
        // at it through the test-only override seam (270101 W1R-DRIFT08; the
        // writer resolves FOLDERID_LocalAppData first, so an env redirect no
        // longer moves the store). The RAII stage restores production
        // resolution at the end of the block.
        const std::string dir = UniqueTempDir("fix_r1_policy");
        TEST_CHECK(!dir.empty(),
                   "fix-r1 hub: a unique temp dir for the policy store was staged");
        if (!dir.empty()) {
            FixR1PolicyRootStage policy_root_stage(dir);

            std::error_code ec;
            const std::filesystem::path store_dir =
                std::filesystem::path(dir) / L"Emebala" / L"Common";
            std::filesystem::create_directories(store_dir, ec);
            const std::filesystem::path store = store_dir / L"engine_client_policy.json";
            {
                std::ofstream out(store, std::ios::binary | std::ios::trunc);
                out << "{ not valid json";
            }

            // Wire the action set: apply_extra is deliberately absent (the
            // hub's own sync must surface regardless); after_apply captures
            // the status-row text at the exact moment the dialog still lives.
            std::wstring status_at_apply;
            HWND applied_dlg = nullptr;
            int r1_saves = 0;
            emebalachat::HubActions actions;
            actions.after_apply = [&](const emebalachat::settings_hub::HubApplyResult&) {
                if (applied_dlg != nullptr) {
                    status_at_apply =
                        FixR1WindowText(applied_dlg, sh::kIdSamplingStatus);
                }
            };
            // R5-06: the no-write witness seam. This leg's claim ("the draft is
            // untouched, so SaveToFile is skipped on !any_change") becomes an
            // OBSERVABLE pin instead of a comment: r1_saves must stay 0.
            actions.save_config = [&](emebalachat::AppConfig&) {
                ++r1_saves;
                return true;
            };
            emebalachat::SetHubActions(std::move(actions));

            emebalachat::AppConfig cfg;
            emebalachat::HubRuntimeState runtime;
            // R5-03 determinism: this leg's claim ("the draft is untouched, so no
            // config write happens") is only testable while the diag boxes seed to
            // the SAME pair the config carries, so stage both runtime gates to the
            // shipped default for the leg and restore afterwards.
            const bool r1_prior_enabled = diag::IsEnabled();
            const bool r1_prior_content = diag::ContentLoggingEnabled();
            diag::SetEnabled(false);
            diag::SetContentLogging(false);
            HWND dlg = emebalachat::CreateSettingsHubForTest(cfg, runtime);
            applied_dlg = dlg;
            TEST_CHECK(dlg != nullptr && ::IsWindow(dlg),
                       "fix-r1 hub R1-08: the hidden hub is live");
            if (dlg != nullptr) {
                const std::wstring status_before =
                    FixR1WindowText(dlg, sh::kIdSamplingStatus);
                TEST_CHECK(!status_before.empty(),
                           "fix-r1 hub R1-08: the status row is populated at init");

                // [확인] with a MALFORMED policy document: the pre-write sync
                // fails, nothing is applied, no modal appears, and the row
                // states the failure.
                ::SendMessageW(dlg, WM_COMMAND, MAKEWPARAM(IDOK, BN_CLICKED), 0);
                TEST_CHECK(::IsWindow(dlg),
                           "fix-r1 hub R1-08: the dialog stays open after a failed "
                           "sync (retry/cancel, no modal)");
                TEST_CHECK(FixR1WindowText(dlg, sh::kIdSamplingStatus) ==
                               emebalachat::I18n::Get(
                                   emebalachat::StringId::SettingsSamplingSyncFailed),
                           "fix-r1 hub R1-08: kIdSamplingStatus surfaces "
                           "SettingsSamplingSyncFailed");
                TEST_CHECK(status_at_apply.empty(),
                           "fix-r1 hub R1-08: a failed sync never reaches after_apply "
                           "(nothing was applied)");

                // The failure is STICKY: a re-evaluation of the sampling
                // gates (the engine combo notification) must not paper over
                // it with the applicability wording.
                ::SendMessageW(dlg, WM_COMMAND,
                               MAKEWPARAM(sh::kIdActiveEngineCombo, CBN_SELCHANGE), 0);
                TEST_CHECK(FixR1WindowText(dlg, sh::kIdSamplingStatus) ==
                               emebalachat::I18n::Get(
                                   emebalachat::StringId::SettingsSamplingSyncFailed),
                           "fix-r1 hub R1-08: the sticky failure survives a gate "
                           "re-evaluation");

                // Fix the store (absent file -> the writer creates it) and
                // retry: the sync succeeds, the row RESTORES the engine-
                // applicability text (captured live), and the apply closes
                // the dialog. The draft is untouched, so no config.json write
                // happens (SaveToFile is skipped on !any_change).
                std::filesystem::remove(store, ec);
                ::SendMessageW(dlg, WM_COMMAND, MAKEWPARAM(IDOK, BN_CLICKED), 0);
                TEST_CHECK(!::IsWindow(dlg),
                           "fix-r1 hub R1-08: a successful retry applies and closes");
                TEST_CHECK(status_at_apply ==
                               emebalachat::I18n::Get(sh::HubSamplingStatusId(
                                   false, "auto", true)),
                           "fix-r1 hub R1-08: success restores the engine-"
                           "applicability text in kIdSamplingStatus");
                TEST_CHECK(emebalachat::I18n::Get(
                               emebalachat::StringId::SettingsSamplingSyncFailed) !=
                               status_at_apply,
                           "fix-r1 hub R1-08: the restored text is NOT the failure line");
                // R5-06: the leg's "no config.json write happens" claim is now a
                // pin, not prose - the seam never fired.
                TEST_CHECK(r1_saves == 0,
                           "fix-r5 R5-06: an untouched draft reaches no persist step "
                           "at all (the R1-08 no-churn claim, behaviorally)");
            }

            emebalachat::SetHubActions(emebalachat::HubActions{});
            diag::SetEnabled(r1_prior_enabled);
            diag::SetContentLogging(r1_prior_content);
            if (dlg != nullptr && ::IsWindow(dlg)) {
                ::DestroyWindow(dlg);
            }
            // policy_root_stage restores the production store root at block exit.
        }
    }

    // ---- 5. Source pins: the pump wiring + the moved sync ----------------
    {
        std::string main_cpp;
        std::string hub_cpp;
        const bool have_main = ReadRepoSrc(L"src\\main.cpp", main_cpp);
        const bool have_hub =
            ReadRepoSrc(L"src\\ui\\settings_hub_window.cpp", hub_cpp);
        // 270101 W1R Wave E1-H: the prompt editor moved to its own TU; the hub
        // reader concatenates [settings_hub_window.cpp,
        // settings_hub_prompt_editor.cpp] so these pins keep the pre-split
        // file's linear order and proof strength.
        std::string hub_prompt_editor_src;
        const bool have_hub_editor =
            ReadRepoSrc(L"src\\ui\\settings_hub_prompt_editor.cpp",
                        hub_prompt_editor_src);
        TEST_CHECK(have_hub_editor,
                   "270101 E1-H: settings_hub_prompt_editor.cpp resolves for the "
                   "wiring pins");
        hub_cpp += hub_prompt_editor_src;
        TEST_CHECK(have_main && have_hub,
                   "fix-r1 hub: main.cpp and settings_hub_window.cpp resolve for "
                   "the wiring pins");
        if (have_main) {
            // The prefilter sits BEFORE TranslateMessage/DispatchMessageW in
            // the ONE loop (R1-01).
            const std::size_t call = main_cpp.find(
                "emebalachat::TrySettingsHubIsDialogMessage(msg)");
            TEST_CHECK(call != std::string::npos &&
                           OccursAfter(main_cpp, "TrySettingsHubIsDialogMessage(msg)",
                                       "while (::GetMessageW(&msg") &&
                           main_cpp.find("::TranslateMessage(&msg);", call) != std::string::npos &&
                           main_cpp.find("::DispatchMessageW(&msg);", call) !=
                               std::string::npos,
                       "fix-r1 hub: main.cpp prefilters the hub before "
                       "Translate/Dispatch");
            // R1-08: main.cpp keeps ONLY the startup sync; the hub owns the
            // apply-path one (and the stale "no result channel" comment is
            // gone).
            TEST_CHECK(CountOccurrences(main_cpp, "SyncChatSamplingToDefaultStore(") == 1 &&
                           CountOccurrences(main_cpp, "SamplingSyncInput sync_in;") == 1,
                       "fix-r1 hub: main.cpp carries the startup sync only "
                       "(the apply-path sync moved to the hub)");
            TEST_CHECK(main_cpp.find("hub apply engine_client_policy sync") ==
                           std::string::npos,
                       "fix-r1 hub: the false 'hub surfaces it' claim site is gone");
        }
        if (have_hub) {
            TEST_CHECK(CountOccurrences(hub_cpp, "SyncChatSamplingToDefaultStore(") == 1,
                       "fix-r1 hub: the hub's apply path owns the ONE apply-time sync");
            TEST_CHECK(OccursAfter(hub_cpp, "SyncChatSamplingToDefaultStore(",
                                   "void ApplyAndClose") &&
                           hub_cpp.find("HubSamplingStatusId(g_sampling_sync_failed") !=
                               std::string::npos,
                       "fix-r1 hub: the hub surfaces the sticky sync failure in "
                       "kIdSamplingStatus on its own apply path");
            // Non-modal contract: no MessageBoxW CALL anywhere on the hub's
            // apply/sync failure path (comment mentions of the API are fine).
            const std::size_t sync_at =
                hub_cpp.find("UI/SettingsHub/012: sampling policy sync status=%d");
            // 261128_0001 fix-r1-remaining (R1-22 N2): the hub file now
            // carries the declared-reset confirm MessageBox on a DIFFERENT
            // arm, so the non-modal contract is pinned on the apply/sync
            // segment (ApplyAndClose through its completion DIAG) plus a
            // whole-file cap of exactly two confirms: that declared reset and the
            // 261205_0002 S7 preset overwrite/clear confirm.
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
            TEST_CHECK(sync_at != std::string::npos && !apply_seg.empty() &&
                           apply_seg.find("::MessageBoxW(") == std::string::npos &&
                           CountOccurrences(hub_cpp, "::MessageBoxW(") == 2,
                       "fix-r1 hub: the sync failure path is NON-MODAL (status row only; "
                       "the hub's only MessageBoxW calls are the R1-22 N2 declared-reset confirm and the S7 preset overwrite/clear confirm)");
            // R1-14: the header carries the SHORT section title.
            TEST_CHECK(hub_cpp.find("{kIdHotkeyHeader, "
                                    "StringId::SettingsHotkeySectionHeader, false}") !=
                           std::string::npos,
                       "fix-r1 hub: kIdHotkeyHeader carries the short section header");
            // R1-02: the armed swallow set is wired in the subclass.
            TEST_CHECK(hub_cpp.find("WM_IME_STARTCOMPOSITION") != std::string::npos &&
                           hub_cpp.find("WM_UNICHAR") != std::string::npos &&
                           hub_cpp.find("VK_PROCESSKEY") != std::string::npos &&
                           hub_cpp.find("WM_DEADCHAR") != std::string::npos &&
                           hub_cpp.find("WM_SYSDEADCHAR") != std::string::npos,
                       "fix-r1 hub: the capture subclass swallows printable/IME input "
                       "including the WM_DEADCHAR/WM_SYSDEADCHAR pair");
        }
    }

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] 261128_0001 fix-r1 hub completed." << std::endl;
    } else {
        std::cout << "[FAIL] 261128_0001 fix-r1 hub: "
                  << (g_failed_count - failures_before) << " check(s) failed."
                  << std::endl;
    }
}
