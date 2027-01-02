#pragma once

// ---------------------------------------------------------------------------
// V10F UX-2 (261122_0002 P3-C3, v0.10.10 phased fixes): the SETTINGS HUB.
// ONE modeless Win32 window with a six-tab strip
// (General / Languages / Engines / Features & Prompts / Account & Privacy /
// Advanced) that consolidates the settings surfaces:
//
//   General   - the runtime toggles (auto-send, previous-sentence context,
//               floating back-translation, sound, floating badge,
//               start-with-Windows, drag-to-translate), the
//               UI-language row ([검색…] opens the shared picker through an
//               injected callback), the three UI themes, and the five hotkey
//               combos (the optional Explain combo is empty/disabled by default).
//   Engines   - the ACTIVE ENGINE selector (auto / local / google / openai /
//               user_gguf, the same tokens the tray submenu and engine.cpp
//               read), the cloud-fallback switch MOVED here from General
//               (261128_0001 v0.10.11 P3-04 IA correction: the switch is an
//               engine-routing decision, not a general one), the local load
//               policy (engine_host.warmup) ABSORBED into a combo
//               here (the REQ-060 dialog stays as its own entry, unchanged) plus
//               the four engine-management actions (OpenAI settings / GGUF model
//               manager / bundled-model download / reset the OpenAI declared-
//               language selection) through injected callbacks.
//   Languages - explicit Source and Target rows for both typing and drag
//               pairs (language picks commit immediately), and the user-language
//               CRUD entries ([내 언어 추가…] / [내 언어 관리…]).
//   Advanced  - the two diagnostic-log switches (with the content-logging
//               warning), the SAMPLING section (one of four presets - accurate
//               / natural / balanced / custom - driving the four sampling
//               parameters, plus an engine-aware applicability status row), the
//               [config.json 폴더 열기]
//               (ShellExecuteW on %LOCALAPPDATA%\Emebalachat), and the
//               [업데이트 확인…] / [기본값 리셋…] / [단축키 안내…] actions.
//
// HOUSE CONTRACT (the openai / engine-host / user-language dialog pattern):
//   * TemplateBuilder builds the in-memory DLGTEMPLATE, CreateDialogIndirectParamW
//     runs it (MODELESS - the hub is a settings surface the user keeps open
//     while it launches the modal dialogs above; single instance: a second
//     OpenSettingsHub just re-focuses the live window, the
//     translation_editor_window precedent).
//   * System-class controls only in the template (STATIC / BUTTON / EDIT /
//     COMBOBOX atoms). The SysTabControl32 has NO predefined dialog-template
//     atom, so the tab strip is created at runtime in WM_INITDIALOG into a
//     MapDialogRect-mapped DLU rect (the HfAdd progress-bar precedent).
//   * Page switching is ShowWindow over the flat control set (every page
//     control is declared in kHubPageControlIds, and HubControlTab is the ONE
//     id->page mapping, so a control can never end up on two pages or on none).
//   * [확인] applies; [취소] / Esc / the caption ✕ discard the PENDING DRAFT
//     (R5-05 narrowing, 261128_0001 final close: side effects an apply already
//     pushed - theme, policy file, registry Run key, runtime atomics, and the
//     kept-on-failure diag pair - stay live after a refused save; the
//     SettingsSaveFailed caption is what tells the user so). Edits reach
//     AppConfig ONLY through its LOCKED verbs (SetUiTheme / SetEngineHostConfig
//     / SetOpenAiDeclaredLanguages / SetLocalContextEnabled) or through the
//     atomic toggles the app has always flipped from the GUI thread (auto_send /
//     back_translation_enabled / sound_enabled, the tray on_toggle_sound
//     precedent). The fields that have NO locked verb (drag_to_translate,
//     cloud_fallback_enabled) are handed to the caller's apply_extra callback
//     instead of being written here: a plain std::string / float write racing an
//     off-thread SaveToFile() is exactly the class of bug V10F BUG-08 / PR9-12
//     closed for the openai / engine_host / user-language blocks. The hotkey_* /
//     sampling / diag_log_* fields got their locked verbs in the V10F-R1 F-02
//     round and now write through them; 261123_0001 ctx-pilot added
//     local_context_enabled behind its own locked verb (a mutex-backed bool,
//     deliberately not one of the atomics above).
//     See the cross-unit contract in the unit report.
//   * DPI: the template is authored in DLU (the dialog manager maps it through
//     the dialog font / per-monitor DPI); everything created at runtime goes
//     through MapDialogRect first.
//
// The pure halves live in SECTION A below so the unit suite drives the whole
// save plan headlessly (zero windows, the p9b3 / p2_c split).
// ---------------------------------------------------------------------------

#include <array>
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

#include <windows.h>

#include "../config.hpp"              // AppConfig, UserLanguage
#include "../i18n.hpp"                // StringId (the tab captions)
#include "builtin_model_identity.hpp" // BuiltinModelIdentity (Wave 2B)
#include "engine_host_client.hpp"     // EngineHostConfig (warmup, REQ-060)
#include "openai_settings_window.hpp" // TemplateBuilder (the DLGTEMPLATE contract)

namespace emebalachat {

// ---------------------------------------------------------------------------
// Route-specific served-model display state the hub cannot derive from a
// config snapshot. main.cpp resolves it at open time.
// ---------------------------------------------------------------------------
struct HubRuntimeState {
    // R1-05: route-specific served-model lines. OpenAI carries provider/
    // profile identity. The local route reads ONLY the typed identity field
    // below (261207_0001 R3-DS-F01: the write-only raw-display mirror is
    // removed; display strings derive at the render sites from the typed
    // value, so the typed identity stays the sole source).
    std::string user_gguf_model_display;
    std::string openai_model_display;
    emebalachat::BuiltinModelIdentity local_model_identity;
};

// 261205_0002 fix round 2 R2-02: the one OpenAI provider/profile display
// formatter shared by main.cpp's hub runtime and the hub editor's fallback.
std::string ResolveOpenAiModelDisplay(const AppConfig& config);

namespace settings_hub {

// ---- SECTION A: the pure plan --------------------------------------------

// The SIX tabs, in strip order (261226_0001 T1-IA, blueprint §6.3). The caption
// of tab N is HubTabCaptionId(N) / HubTabCaptionText(N); the pinned witness is
// HubTabCaptionId(0) == SettingsTabGeneral and
// HubTabCaptionId(kHubTabCount - 1) == SettingsTabAdvanced.
enum class HubTab : int {
    kGeneral = 0,
    kLanguages = 1,
    kEngines = 2,
    kFeatures = 3,
    kAccount = 4,
    kAdvanced = 5,
    kCount = 6,
};
inline constexpr int kHubTabCount = static_cast<int>(HubTab::kCount);

// Pure (constexpr): tab index -> the localized caption id. Out-of-range reads
// the FIRST tab's caption, so a bad index can never render a blank tab.
constexpr StringId HubTabCaptionId(int tab) {
    return tab == static_cast<int>(HubTab::kLanguages) ? StringId::SettingsTabLanguages
           : tab == static_cast<int>(HubTab::kEngines) ? StringId::SettingsTabEngines
           : tab == static_cast<int>(HubTab::kFeatures) ? StringId::HubTabFeatures
           : tab == static_cast<int>(HubTab::kAccount) ? StringId::HubTabAccount
           : tab == static_cast<int>(HubTab::kAdvanced)
               ? StringId::SettingsTabAdvanced
               : StringId::SettingsTabGeneral;
}

// Pure: tab index -> the caption the strip renders.
std::wstring HubTabCaptionText(int tab);

// ---- dialog geometry + control ids (template-local; the 4800 band is free:
// manager 4700s, add-language 4600s, engine-host 4400s, HF-add 4300s, gguf
// manager 4100s, palette 4001-4005, openai 100s) ----
enum : WORD {
    kIdTab = 4800, // runtime-created tab strip (never in the template)

    // General page (4801-4824)
    kIdAutoSend = 4801,
    kIdBackTranslation,
    kIdSound,
    kIdBadge,
    kIdStartWithWindows,
    kIdDragToTranslate,
    // 261128_0001 (v0.10.11): 4807 stays RETIRED - it was the General-band
    // kIdCloudFallback, whose checkbox MOVED to the Engines tab
    // (kIdCloudFallbackEngines below). The explicit anchor keeps every landed
    // General id at its original numeric value (kIdUiLanguageLabel 4808 ..
    // kIdLocalContext 4824), so pre-existing numeric pins stay green and the
    // retired slot can never be re-pointed at a page-0 control by accident.
    kIdUiLanguageLabel = 4808,
    kIdUiLanguageValue,
    kIdUiLanguageSearch,
    kIdUiThemeLabel,
    kIdThemeFluent,
    kIdThemeEditorial,
    kIdThemeMonolith,
    kIdHotkeyHeader,
    kIdHotkeyToggleLabel,
    kIdHotkeyToggle,
    kIdHotkeyLangLabel,
    kIdHotkeyLang,
    kIdHotkeyModeLabel,
    kIdHotkeyMode,
    kIdHotkeySelectionLabel,
    kIdHotkeySelection,
    // 261123_0001 ctx-pilot: appended at the TAIL of the General band so the
    // landed ids above keep their numeric values (kIdAutoSend 4801 ..
    // kIdHotkeySelection 4823). It renders on the SECOND row, directly below
    // auto-send, so id order is not template order here. The band ceiling in
    // HubControlTab is kIdLocalContext, not kIdHotkeySelection.
    kIdLocalContext, // 4824

    // 261128_0001 (v0.10.11): the Engines-page additions occupy the FREE
    // 4825..4827 gap between the General tail (4824) and the landed warmup
    // row (4830), so no landed id moves and the Languages band keeps its
    // 4840 anchor (appending at the Engines tail instead would have collided
    // kIdCloudFallbackEngines with kIdTypingPairLabel = 4840). The combo
    // carries the SAME persisted engine_type tokens the tray submenu writes
    // and engine.cpp reads ("auto" / "local" / "google" / "openai" /
    // "user_gguf"), so the hub is a second view over one authority.
    kIdActiveEngineLabel,    // 4825
    kIdActiveEngineCombo,    // 4826
    kIdCloudFallbackEngines, // 4827 (the switch MOVED here from General)

    // Engines page (4830-4837)
    kIdWarmupLabel = 4830,
    kIdWarmupCombo,
    kIdWarmupDesc,
    kIdOpenAi,
    kIdGgufManager,
    kIdModelDownload,
    kIdResetDeclared,
    kIdDeclaredSummary, // 4837

    // Languages page (4840-4849). 261209_0001: the original pair value/change
    // controls are the Source row; the four Target controls append at 4885..4888.
    kIdTypingPairLabel = 4840,
    kIdTypingPairValue,
    kIdTypingPairChange,
    kIdDragPairLabel,
    kIdDragPairValue,
    kIdDragPairChange,
    kIdUserLangHeader,
    kIdUserLangSummary,
    kIdUserLangAdd,
    kIdUserLangManage,
    kIdTypingTargetValue = 4885,
    kIdTypingTargetChange,
    kIdDragTargetValue,
    kIdDragTargetChange,

    // Advanced page (4852-4866)
    kIdDiagLogEnabled = 4852,
    kIdDiagLogContent,
    kIdDiagContentWarning,
    kIdTemperatureLabel,
    kIdTemperature,
    kIdTopPLabel,
    kIdTopP,
    kIdTopKLabel,
    kIdTopK,
    kIdRepPenaltyLabel,
    kIdRepPenalty,
    kIdOpenConfigFolder,
    kIdCheckUpdates,
    kIdResetDefaults,
    kIdCheatSheet,
    // 261128_0001 (v0.10.11): the sampling section appended at the Advanced
    // band TAIL so every landed id above keeps its numeric value
    // (kIdDiagLogEnabled 4852 .. kIdCheatSheet 4866; the new ids continue
    // 4867..4872). A preset radio drives the four sampling edits; the status
    // row states, honestly, which engines the values reach
    // (SettingsSamplingAppliesLocalGguf / SettingsSamplingGreedyIgnored /
    // SettingsSamplingNotApplicableOpenAi / SettingsSamplingNotApplicableGoogle).
    kIdSamplingSection,
    kIdPresetAccurate,
    kIdPresetNatural,
    kIdPresetBalanced,
    kIdPresetCustom,
    kIdSamplingStatus,
    // 261128_0001 (v0.10.11, hub-interaction): appended at the Advanced band
    // TAIL so every landed id keeps its numeric value. Four per-row inline
    // STATICs carry the key-capture verdict (prompt/invalid/success) beside
    // each hotkey EDIT - the beep + spring-back feedback is replaced by
    // visible text, so a deaf user and a hearing user get the same answer.
    // kIdResetScopeLabel states, permanently, what [기본값 리셋…] covers (the
    // destructive-action honesty row above the danger-zone button).
    kIdHotkeyToggleMsg,    // 4873
    kIdHotkeyLangMsg,      // 4874
    kIdHotkeyModeMsg,      // 4875
    kIdHotkeySelectionMsg, // 4876
    kIdResetScopeLabel,    // 4877
    // 261129_0200 (Proposal B unit 2, ADR-2): the four RUNTIME page backdrop
    // hosts, one per tab. They are created in WM_INITDIALOG (never in the
    // template) and deliberately NOT in kHubPageControlIds, so the 76-control
    // table pin and the p3_c3 cdit == 79 item pin stay current. 4878..4881 are
    // the free band right after kIdResetScopeLabel. A host is an opaque card
    // surface behind its page's controls: no reparenting (IsDialogMessageW
    // tab order walks DIRECT children only, and GetDlgItem pins resolve
    // template children), just z-order + visibility.
    kIdPageHostGeneral,   // 4878
    kIdPageHostEngines,   // 4879
    kIdPageHostLanguages, // 4880
    kIdPageHostAdvanced,  // 4881

    // 261203_0001 SP-3a: appended entry, no landed id or host moves.
    kIdSystemPromptEditor, // 4882
    kIdSystemPromptStatus, // 4883
    // 261205_0002 (designer heart-links): the footer heart/support button,
    // immediately LEFT of [확인]/IDOK. Chrome like the two footer buttons
    // (always visible, HubControlTab -1, never in kHubPageControlIds).
    kIdSupportEmebala, // 4884

    // 261226_0001 T1-IA (blueprint §6.3 allocation rule): every v0.10.14 hub
    // control and page host takes 4889+; 4885..4888 (Languages Target rows) and
    // 4882..4884 stay untouched, and 4889 is reserved for Wave 2's
    // kIdExplainOnDrag, so the two NEW runtime page backdrop hosts start at
    // 4890. Like the four 261129_0200 hosts they are created in WM_INITDIALOG,
    // never in the template, and stay out of kHubPageControlIds.
    kIdPageHostFeatures = 4890,
    kIdPageHostAccount = 4891,

    // 261226_0001 Wave 2.5: 4890 is the Features page host, so the first
    // Explain control is 4889 and its companions continue at 4892.
    kIdExplainOnDrag = 4889,
    kIdExplainAllowOpenAiFallback = 4892,
    kIdExplainPrivacyNotice,
    kIdHotkeyExplainLabel,
    kIdHotkeyExplain,
    kIdHotkeyExplainMsg,
    kIdExplainSection = 4897,

    // 261226_0001 Wave 3 Unit F (T3-Auth, blueprint §3.4.7): the Tab 4
    // Account section controls. 4889 stays reserved for Wave 2's
    // kIdExplainOnDrag, 4890/4891 stay the page hosts, so the account block
    // starts at 4900 (4892..4899 remain a deliberate gap).
    // 270101 W1R-DRIFT14: the telemetry and news controls are defined in this
    // same block, immediately below the account group.
    kIdAccountSection = 4900,
    kIdAccountStatus,
    kIdAccountSignIn,
    kIdAccountSignOut,
    // 270101 W1R-DEADCTL: the 4904 Reader-notice row is GONE - the 261230
    // portal button replaced it and the row was hidden unconditionally ever
    // since (dead control, Wave-1 architecture §4.2.1).

    // 261226_0001 Wave 4a Unit G (T4a telemetry, blueprint §4.5): the Tab 4
    // anonymous usage-stats section. Appended at the free band tail after the
    // account block: section group, the tri-state share / don't-share radios,
    // description, Preview Exact JSON button, and the last-sent UTC row.
    kIdTelemetrySection = 4905,
    kIdTelemetryShare,
    kIdTelemetryDontShare,
    kIdTelemetryDescription,
    kIdTelemetryPreview,
    kIdTelemetryLastSent,

    // 261230 (account differentiation): the Tab 4 account additions. The
    // 4900..4910 band is fully taken (account 4900..4904 + telemetry
    // 4905..4910), so these append at the band tail — NEVER renumber the
    // existing ids. kIdAccountPortalBtn opens the account management page
    // (replaces the permanently hidden Reader notice); kIdAccountGuestHint
    // is the flag-ON signed-out guidance line.
    kIdAccountPortalBtn, // 4911
    kIdAccountGuestHint, // 4912
};

// DLU geometry (261226_0001 T1-IA, blueprint §6.3): the strip is a header band
// only (y 6..30): the page controls are DLGTEMPLATE children BELOW it (y >= 36),
// never children of the tab, so no tab repaint can ever erase a page control.
// [확인]/[취소] sit at y 296 of the 460 x 320 surface.
inline constexpr short kHubWidthDlu = 460;
inline constexpr short kHubHeightDlu = 320;
// {left, top, right, bottom} in DLU: x 8..452, y 6..30.
inline constexpr RECT kHubTabStripDlu{8, 6, 452, 30};
// The page content band every page lays its rows into (x 8..452, y 36..292).
inline constexpr RECT kHubPageBandDlu{8, 36, 452, 292};
// Current: 95 page controls plus [확인] + [취소] + the support button.
// 261128_0001 hub-functional: General lost the cloud-fallback row (-1), Engines
// gained the active-engine pair + the moved switch (+3), Advanced gained the
// sampling section (+6): 57 -> 65. 261128_0001 hub-interaction: General gained
// the four hotkey inline-message rows + the cheat-sheet button MOVED up from
// Advanced (28), Advanced gained the reset scope label (+1): 65 -> 70 page
// controls, 67 -> 72 template items. SP-3a added the prompt editor/status (+2)
// and 261205_0002 added the support button (+1): 74 -> 75 template items.
// 261209_0001: explicit Source/Target values and buttons for both pairs add
// four page controls: 72 -> 76 page controls, 75 -> 79 template items.
// 261226_0001 T1-IA adds NO control: the six-tab re-layout MOVES the prompts
// to tab 3, the diagnostics block to tab 4 and keeps every other id, so both
// counts stay 76 / 79 - the 460 x 320 width buys the moved pages their room.
// 261226_0001 Wave 3 Unit F adds FIVE Tab 4 account rows (section group +
// status line + sign-in + sign-out + Reader notice): 76 -> 81 page controls,
// 79 -> 84 template items (the count pins in p3_c3 / hub-functional /
// hub-interaction / hub_language_pair move with them).
// 261226_0001 Wave 2.5 adds four Explain rows (section, two switches, privacy)
// and three General hotkey controls (label/edit/inline verdict): 81 -> 88 page
// controls, 84 -> 91 template items.
// 261226_0001 Wave 4a Unit G adds SIX Tab 4 telemetry rows (section group,
// share radio, don't-share radio, description, preview button, last-sent row):
// 88 -> 94 page controls, 91 -> 97 template items.
// 261230 (account differentiation) adds TWO Tab 4 account rows (the portal
// button + the signed-out hint): 94 -> 96 page controls, 97 -> 99 template
// items (the item == page controls + OK + Cancel + heart invariant holds).
// 270101 W1R-DEADCTL removes the permanently hidden Reader-notice row (the
// portal button took its place): 96 -> 95 page controls, 99 -> 98 template
// items.
inline constexpr WORD kHubItemCount = 98;

// Every page control (261226_0001 T1-IA: grouped in the SIX-tab strip order).
// The ShowPage loop walks THIS table, so a control added to the template but
// forgotten here stays hidden (and the count pin in tests/p3_c3_tests.inc fails
// loudly).
inline constexpr WORD kHubPageControlIds[] = {
    // Tab 0 General (31): five hotkey rows, each with an inline verdict.
    kIdAutoSend, kIdBackTranslation, kIdLocalContext, kIdSound, kIdBadge,
    kIdStartWithWindows, kIdDragToTranslate,
    kIdUiLanguageLabel, kIdUiLanguageValue, kIdUiLanguageSearch, kIdUiThemeLabel,
    kIdThemeFluent, kIdThemeEditorial, kIdThemeMonolith, kIdHotkeyHeader,
    kIdHotkeyToggleLabel, kIdHotkeyToggle, kIdHotkeyToggleMsg,
    kIdHotkeyLangLabel, kIdHotkeyLang, kIdHotkeyLangMsg,
    kIdHotkeyModeLabel, kIdHotkeyMode, kIdHotkeyModeMsg,
    kIdHotkeySelectionLabel, kIdHotkeySelection, kIdHotkeySelectionMsg,
    kIdHotkeyExplainLabel, kIdHotkeyExplain, kIdHotkeyExplainMsg,
    kIdCheatSheet,
    // Tab 1 Languages (14): Source and Target value/button rows for both pairs,
    // then the user-language CRUD entries.
    kIdTypingPairLabel, kIdTypingPairValue, kIdTypingPairChange,
    kIdTypingTargetValue, kIdTypingTargetChange, kIdDragPairLabel,
    kIdDragPairValue, kIdDragPairChange, kIdDragTargetValue, kIdDragTargetChange,
    kIdUserLangHeader, kIdUserLangSummary, kIdUserLangAdd, kIdUserLangManage,
    // Tab 2 Engines & Models (11): the active-engine selector, the cloud
    // fallback switch, the load policy and the four engine-management actions.
    kIdActiveEngineLabel, kIdActiveEngineCombo, kIdCloudFallbackEngines,
    kIdWarmupLabel, kIdWarmupCombo, kIdWarmupDesc, kIdOpenAi, kIdGgufManager,
    kIdModelDownload, kIdResetDeclared, kIdDeclaredSummary,
    // Tab 3 Features & Prompts (6): Explain section, two switches and the
    // wrapped privacy notice, followed by the existing prompt editor/status.
    kIdExplainSection, kIdExplainOnDrag, kIdExplainAllowOpenAiFallback,
    kIdExplainPrivacyNotice, kIdSystemPromptEditor, kIdSystemPromptStatus,
    // Tab 4 Account & Privacy (9): the two diagnostic-log gates + the content
    // warning, then the Wave 3 Unit F account section (section group, status
    // line, sign-in / sign-out entries) plus the 261230 portal button +
    // signed-out hint. The telemetry rows follow in their own group below.
    kIdDiagLogEnabled, kIdDiagLogContent, kIdDiagContentWarning,
    kIdAccountSection, kIdAccountStatus, kIdAccountSignIn, kIdAccountSignOut,
    kIdAccountPortalBtn, kIdAccountGuestHint,
    // Tab 4 telemetry (6, 261226_0001 Wave 4a Unit G): section group, the two
    // consent radios, description, preview button, and the last-sent row.
    kIdTelemetrySection, kIdTelemetryShare, kIdTelemetryDontShare,
    kIdTelemetryDescription, kIdTelemetryPreview, kIdTelemetryLastSent,
    // Tab 5 Advanced (18): the sampling section, the maintenance actions and
    // the danger zone (scope label + reset button, zero overlap by
    // construction).
    kIdSamplingSection, kIdPresetAccurate, kIdPresetNatural, kIdPresetBalanced,
    kIdPresetCustom, kIdTemperatureLabel, kIdTemperature, kIdTopPLabel, kIdTopP,
    kIdTopKLabel, kIdTopK, kIdRepPenaltyLabel, kIdRepPenalty, kIdSamplingStatus,
    kIdOpenConfigFolder, kIdCheckUpdates, kIdResetScopeLabel, kIdResetDefaults,
};
inline constexpr std::size_t kHubPageControlCount =
    sizeof(kHubPageControlIds) / sizeof(kHubPageControlIds[0]);

// Pure (constexpr): control id -> owning tab (0..5), or -1 for chrome the page
// switch never touches (the tab strip itself, [확인], [취소], the support
// button). The General ceiling is kIdLocalContext (4824, the 261123_0001
// ctx-pilot id appended at the band tail), NOT kIdHotkeySelection: 4807 is the
// retired cloud-fallback slot and 4828-4829 stay unassigned. The 261128_0001
// Engines additions live in the free 4825..4827 gap, so tab 2 has TWO ranges.
// hub-interaction: the four hotkey inline-message ids (4873..4876) ride tab 0
// next to their edits; kIdCheatSheet (4866) is special-cased there. The 261226
// T1-IA moves are what the last four arms encode: prompts -> tab 3, the diag
// block (4852..4854) -> tab 4, the sampling quad / maintenance / danger zone
// (4855..4877) -> tab 5.
constexpr int HubControlTab(WORD id) {
    return (id >= kIdAutoSend && id <= kIdLocalContext)       ? 0
           : (id >= kIdHotkeyToggleMsg && id <= kIdHotkeySelectionMsg) ? 0
           : id == kIdCheatSheet                                 ? 0
           : (id >= kIdTypingPairLabel && id <= kIdUserLangManage) ? 1
           : (id >= kIdTypingTargetValue && id <= kIdDragTargetChange) ? 1
           : (id >= kIdActiveEngineLabel && id <= kIdCloudFallbackEngines) ? 2
           : (id >= kIdWarmupLabel && id <= kIdDeclaredSummary)  ? 2
           : (id == kIdExplainSection || id == kIdExplainOnDrag ||
               id == kIdExplainAllowOpenAiFallback || id == kIdExplainPrivacyNotice ||
               id == kIdSystemPromptEditor || id == kIdSystemPromptStatus) ? 3
           : (id >= kIdHotkeyExplainLabel && id <= kIdHotkeyExplainMsg) ? 0
           : (id >= kIdDiagLogEnabled && id <= kIdDiagContentWarning) ? 4
           : (id >= kIdAccountSection && id <= kIdAccountSignOut) ? 4
           : (id >= kIdTelemetrySection && id <= kIdTelemetryLastSent) ? 4
           // 261230: the account portal button + signed-out hint ride Tab 4
           // too (appended after the telemetry band; see the id comment).
           : (id >= kIdAccountPortalBtn && id <= kIdAccountGuestHint) ? 4
           // kIdTemperatureLabel (4855) .. kIdSamplingStatus (4872) covers the
           // whole Advanced band INCLUDING kIdOpenConfigFolder (4862),
           // kIdCheckUpdates (4863), kIdResetDefaults (4865) and
           // kIdResetScopeLabel (4877 is past it, see the next arm). The three
           // per-id arms the first T1-IA cut added here were therefore
           // unreachable; they are dropped rather than left as dead code
           // (261226_0001 review remediation).
           : (id >= kIdTemperatureLabel && id <= kIdSamplingStatus) ? 5
           : id == kIdResetScopeLabel                            ? 5
                                                                 : -1;
}

// pure (constexpr): a hotkey EDIT control -> its slot in HubDraft (0 toggle,
// 1 language cycle, 2 auto-send toggle, 3 selection translate, 4 Explain), -1 otherwise.
// hub-interaction: the slot now also keys the capture session, the inline
// message row and the last-valid snapshot.
constexpr int HubHotkeySlot(WORD id) {
    return id == kIdHotkeyToggle ? 0
           : id == kIdHotkeyLang ? 1
           : id == kIdHotkeyMode ? 2
           : id == kIdHotkeySelection ? 3
           : id == kIdHotkeyExplain   ? 4
                                      : -1;
}

// REQ-060's combo mapping, carried here so the hub and the retired
// engine_host_settings_window shim (261226_0001 T1-IA; its single surviving
// control is the hub's kIdWarmupCombo) cannot disagree: index 0 = "load when
// used" (warmup false, the engine default), index 1 = preload.
constexpr int HubWarmupComboIndex(bool warmup) { return warmup ? 1 : 0; }
constexpr bool HubComboIndexWarmup(int index) { return index == 1; }

// Sampling ranges the Advanced page accepts. A parseable number is CLAMPED into
// its range (the field is the user's intent, never an out-of-range engine
// config); unparsable text is REFUSED (errors.*), which keeps [확인] open with
// the focus on the offending edit instead of persisting a zeroed parameter.
inline constexpr float kHubTemperatureMin = 0.0f;
inline constexpr float kHubTemperatureMax = 2.0f;
inline constexpr float kHubTopPMin = 0.01f;
inline constexpr float kHubTopPMax = 1.0f;
inline constexpr int kHubTopKMin = 0; // 0 = top-k disabled (llama.cpp)
inline constexpr int kHubTopKMax = 1000;
// 261128_0001 (F1): the floor is 1.0, aligned with AppConfig::SetSamplingParams
// and the JSON loader (both clamp repetition_penalty to [1.0, 2.0]). The old
// 0.5 floor let 0.5..0.99 through here only for the locked verb to snap them
// back silently - an invisible rollback the preset/quad UI must not offer.
inline constexpr float kHubRepPenaltyMin = 1.0f;
inline constexpr float kHubRepPenaltyMax = 2.0f;

// ---- 261128_0001 (v0.10.11): sampling presets + the active-engine tokens ----

// The four preset radio slots (the enum ids kIdPresetAccurate .. kIdPresetCustom
// are bound to these values in the dialog). Values are the SHIPPED behavior:
//   0 accurate - the config defaults (0 / 0.6 / 20 / 1.0), REQ-059 determinism
//   1 natural  - Tencent Hy-MT2's official README recommendation (0.7 / 0.6 / 20 / 1.05)
//   2 balanced - the user-GGUF seed quad (0.3 / 0.85 / 40 / 1.05)
//   3 custom   - whatever the four edits hold (never filled by the table)
inline constexpr int kHubPresetAccurate = 0;
inline constexpr int kHubPresetNatural = 1;
inline constexpr int kHubPresetBalanced = 2;
inline constexpr int kHubPresetCustom = 3;
inline constexpr int kHubPresetCount = 4;

struct HubSamplingPresetValues {
    float temperature;
    float top_p;
    int top_k;
    float repetition_penalty;
};

// Pure (constexpr): the named preset's quad. Out-of-range indexes answer the
// custom slot's defaults (the fold validates the range before trusting it).
constexpr HubSamplingPresetValues HubSamplingPresetAt(int index) {
    return index == kHubPresetNatural    ? HubSamplingPresetValues{0.7f, 0.6f, 20, 1.05f}
           : index == kHubPresetBalanced ? HubSamplingPresetValues{0.3f, 0.85f, 40, 1.05f}
           : index == kHubPresetCustom
               ? HubSamplingPresetValues{0.0f, 0.6f, 20, 1.0f}
               : HubSamplingPresetValues{0.0f, 0.6f, 20, 1.0f}; // accurate
}

// Pure: does this quad equal the named preset? 1e-3 absorbs the float text
// round trip ("0.85" / "1.05") without ever matching a neighbouring preset.
constexpr bool HubSamplingValuesMatchPreset(float temperature, float top_p,
                                            int top_k, float repetition_penalty,
                                            int preset) {
    const HubSamplingPresetValues want = HubSamplingPresetAt(preset);
    // Named CloseEnough, not `near`: windows.h still defines near/far as
    // macros and the hub header includes <windows.h>.
    const auto CloseEnough = [](float a, float b) {
        return (a > b ? a - b : b - a) < 0.001f;
    };
    return CloseEnough(temperature, want.temperature) &&
           CloseEnough(top_p, want.top_p) && top_k == want.top_k &&
           CloseEnough(repetition_penalty, want.repetition_penalty);
}

// 261128_0001 fix-r1 (R1-08 / R1-22 N4): the ONE kIdSamplingStatus authority.
// A failed sampling-policy sync is STICKY (it states that the user's values
// did not reach the engine policy file, and a later edit must not paper over
// that); a successful sync restores the engine-applicability wording below.
// `temperature_zero` is "the temperature edit parsed and is exactly 0".
// 261128_0001 final-completion (R2-15 caption): `save_failed` is the apply's
// config SaveToFile verdict - the last stage the apply reached, so it wins the
// row with the dedicated SettingsSaveFailed caption. The two sticky flags are
// mutually exclusive by construction (the save arm only runs after a sync
// success cleared the sync flag, and the sync arm clears the save flag), and
// the default argument keeps every pre-existing three-argument call site valid.
constexpr StringId HubSamplingStatusId(bool sync_failed,
                                       std::string_view engine_token,
                                       bool temperature_zero,
                                       bool save_failed = false) {
    return save_failed      ? StringId::SettingsSaveFailed
           : sync_failed    ? StringId::SettingsSamplingSyncFailed
           : engine_token == "openai"
               ? StringId::SettingsSamplingNotApplicableOpenAi
           : engine_token == "google"
               ? StringId::SettingsSamplingNotApplicableGoogle
           : temperature_zero ? StringId::SettingsSamplingGreedyIgnored
                              : StringId::SettingsSamplingAppliesLocalGguf;
}

// 261128_0001 fix round 2 (R2-01): WHERE a refusal is READABLE. Every error
// surface the apply path uses (the per-field edits the fold focuses, and the
// kIdSamplingStatus row a failed sampling-policy sync writes) lives on ONE page,
// so surfacing text alone while the strip shows another page changes an
// invisible window: the dialog "just sits there with no visible reason". This is
// the ONE rule that turns an error control into the page to reveal: the owning
// tab of `id` (HubControlTab is the existing page authority, so menu and router
// cannot drift from the reveal), or -1 when nothing must switch (the control is
// already on the showing page, or it is chrome that ShowPage never touches).
// An unknown `current_tab` (a missing strip answering -1) counts as "not
// showing that page" and reveals it - a user who cannot see the page cannot see
// the reason.
constexpr int HubRevealTabForError(WORD id, int current_tab) {
    const int owner = HubControlTab(id);
    return (owner >= 0 && owner != current_tab) ? owner : -1;
}

// 261128_0001 fix round 2 (R2-05): the diagnostic gates a hub apply pushes
// into the RUNTIME logger (diag::SetContentLogging / diag::SetEnabled), with
// the SAME raw values the draft persists. The rule this pins:
//   * WITHDRAWAL is immediate and unconditional. An unchecked
//     diag_log_content clears the user-content gate on the spot (the runtime
//     atomic is exactly what every content-bearing call site branches on), and
//     an unchecked diag_log_enabled silences the FILE sink on the spot. A
//     revoked consent must never survive until the next restart.
//   * ENABLING respects the existing gates rather than bypassing them: the
//     content gate stays subordinate to the master switch by the logger's own
//     design (content=true with enabled=false still writes NOTHING - design
//     144800 §2.1 truth table), and the file only ever opens lazily through
//     SetEnabled's own transition (200MB cap included). This mirrors the startup
//     application point (main.cpp pushes both raw config values) so an
//     in-session apply and a restart agree.
// Pure so the headless suite pins the ladder; the apply path calls
// diag::SetContentLogging(content) then diag::SetEnabled(enabled) with these.
struct HubDiagRuntimeGates {
    bool file_sink = false;       // -> diag::SetEnabled
    bool content_logging = false; // -> diag::SetContentLogging
};

constexpr HubDiagRuntimeGates HubDiagGatesAfterApply(bool draft_enabled,
                                                    bool draft_content) {
    return HubDiagRuntimeGates{draft_enabled, draft_content};
}

// 261128_0001 fix round 3 (R2-15) revised by R2-16 (privacy close): the pair
// the RUNTIME holds when the apply's single SaveToFile FAILS after the R2-05
// push. The hazard R2-15 closed: the push makes a draft (typically a REVOKED
// content-logging consent) live in-session, but a failed persist leaves the
// on-disk config carrying the OLD pair, and main.cpp re-pushes that stale pair
// at the next startup. The hazard R2-16 closes on top of it: restoring the
// pre-push pair into the runtime would flip content logging back ON while the
// dialog visibly shows the content checkbox UNCHECKED (the draft is kept so a
// retry cannot fold to any_change == false). Consent must fail CLOSED, never
// reopen against a visible withdrawal. The rule:
//   * Only a FAILED save changes anything; a successful one keeps the push
//     and never rolls back (restore_runtime stays false on a landed save, so
//     the caller cannot accidentally undo a persisted consent).
//   * On a FAILED save the runtime is NEVER rolled back: restore_runtime is
//     unconditionally false. The pushed pair is exactly what the visible
//     checkboxes show, so keeping it keeps the effective state coherent with
//     the UI; a withdrawn consent stays CLOSED in-session, and a draft that
//     ENABLED a gate stays live but unpersisted (the safe direction either
//     way). restore_to then carries the pushed pair, so even a caller that
//     unconditionally re-pushes restore_to performs a harmless no-op re-push
//     and can NEVER re-open a gate the draft switched off.
//   * The config MEMORY fields (not the runtime) are what the apply path
//     reverts on failure, through the locked verbs, to the pre-apply pair that
//     still matches the surviving on-disk document, so a restart re-applies
//     exactly the file. What [취소] after the refusal discards is the PENDING
//     DRAFT only (R5-05): the refusal's already-pushed side effects (theme,
//     policy file, registry Run key, runtime atomics) and the kept diag pair
//     stay live - which is what the narrowed SettingsSaveFailed caption states.
//     A hub reopened after such a refusal re-seeds the two checkboxes from the
//     RUNTIME gates (R5-03, MakeHubDraft), so the dialog never shows a pair the
//     logger is not actually running.
// Pure so the headless suite pins the ladder; the apply path may call
// diag::SetContentLogging / diag::SetEnabled with restore_to when
// restore_runtime is set (it never is today, and the restore_to guarantee
// above keeps an accidental re-push from reopening consent).
struct HubDiagRollback {
    bool restore_runtime = false;         // re-push restore_to into the logger
    HubDiagRuntimeGates restore_to{};     // the pair an honored restore would push
};

constexpr HubDiagRollback HubDiagGatesAfterSaveFailure(
    const HubDiagRuntimeGates& before, const HubDiagRuntimeGates& pushed,
    bool save_failed) {
    // R2-16: on failure keep the pushed (visible-draft) pair; never restore
    // the runtime. On success restore_to is the before pair for symmetry, but
    // restore_runtime stays false so nothing is ever un-applied.
    return HubDiagRollback{false, save_failed ? pushed : before};
}


// Pure: which preset do these values represent? Exact match -> that slot,
// anything else -> custom (the radio a hand-edited quad must land on).
constexpr int HubDetectSamplingPreset(float temperature, float top_p, int top_k,
                                      float repetition_penalty) {
    return HubSamplingValuesMatchPreset(temperature, top_p, top_k,
                                        repetition_penalty, kHubPresetAccurate)
               ? kHubPresetAccurate
               : HubSamplingValuesMatchPreset(temperature, top_p, top_k,
                                              repetition_penalty, kHubPresetNatural)
                     ? kHubPresetNatural
               : HubSamplingValuesMatchPreset(temperature, top_p, top_k,
                                              repetition_penalty, kHubPresetBalanced)
                     ? kHubPresetBalanced
                     : kHubPresetCustom;
}

// The five persisted engine_type tokens the tray writes and engine.cpp reads,
// in combo order (the task's canonical listing). The hub never invents a
// sixth: an unknown config token keeps its raw value in the draft and the
// fold REFUSES it, so [확인] cannot persist a token the router would ignore.
inline constexpr int kHubEngineTokenCount = 5;
constexpr int HubEngineTokenIndex(std::string_view token) {
    return token == "auto"      ? 0
           : token == "local"   ? 1
           : token == "google"  ? 2
           : token == "openai"  ? 3
           : token == "user_gguf" ? 4
                                : -1;
}
constexpr std::string_view HubEngineTokenAt(int index) {
    switch (index) {
    case 0: return "auto";
    case 1: return "local";
    case 2: return "google";
    case 3: return "openai";
    case 4: return "user_gguf";
    default: return "";
    }
}
constexpr bool IsHubEngineToken(std::string_view token) {
    return HubEngineTokenIndex(token) >= 0;
}

// Trimmed decimal ("0.6", "1", " 1.05 ") -> clamped float. false for empty /
// non-numeric / partially numeric text ("1x", "0.6.1"). The C locale is the
// process default (the app never calls setlocale), so '.' is the separator.
bool ParseHubFloat(std::string_view text, float min_value, float max_value,
                   float& out);
// Trimmed integer -> clamped int, same refusal rules.
bool ParseHubInt(std::string_view text, int min_value, int max_value, int& out);
// "0.6" / "1" / "1.05" - three decimals, trailing zeros and a trailing '.'
// stripped, so a value the user typed survives the round trip byte-exactly
// whenever it has <= 3 decimals.
std::wstring FormatHubFloat(float value);

// One hotkey row. `raw` is exactly what the user typed; `canonical` is the
// KeyboardHook::ParseHotkey-normalized display form ("Ctrl+F9", modifier order
// Ctrl+Shift+Alt+Win - HotkeySpecToDisplayString), and `valid` is the parser's
// verdict. The dialog only ever persists `canonical`, so the config can never
// carry a spelling the hook would refuse.
struct HubHotkeyField {
    std::string raw;
    std::string canonical;
    bool valid = false;
};

// Parses one typed combo through the EXISTING parser (KeyboardHook::ParseHotkey
// / HotkeySpecToDisplayString in hook.hpp) - no second vocabulary.
HubHotkeyField MakeHubHotkeyField(std::string_view raw);

// ---- 261128_0001 (hub-interaction): the key-capture state machine ----------

// One hotkey EDIT's capture session, pure data so the suite drives every
// transition headlessly. The window arms it when the EDIT takes focus
// (Tab/click/the refused-apply focus move all land here), feeds key-downs
// with the modifier snapshot from GetKeyState at message time, and swallows
// exactly what this machine consumed - the native EDIT never inserts text
// and IME never starts a composition while a session is active.
struct HubHotkeyCaptureState {
    bool active = false;       // capture mode (the EDIT shows the prompt)
    bool saw_key = false;      // any key-down arrived (Enter on empty = no-op)
    bool has_main_key = false; // a non-modifier key has arrived
    UINT main_key = 0;
    bool ctrl = false;
    bool shift = false;
    bool alt = false;
    bool win = false;
};

// Modifier vks the machine absorbs as modifiers; they can never become the
// main key (a Ctrl-only "combo" is exactly the invalid case the inline
// explanation exists for).
constexpr bool HubHotkeyIsModifierVk(UINT vk) {
    return vk == VK_CONTROL || vk == VK_LCONTROL || vk == VK_RCONTROL ||
           vk == VK_SHIFT || vk == VK_LSHIFT || vk == VK_RSHIFT ||
           vk == VK_MENU || vk == VK_LMENU || vk == VK_RMENU ||
           vk == VK_LWIN || vk == VK_RWIN;
}

// Feeds one key-down (called only while a session is active). The modifier
// snapshot arrives with the event; a modifier key updates its own flag, any
// other key becomes the main key - a later key REPLACES it, so a mis-press
// is corrected by simply pressing the intended key. Returns true when the
// capture consumed the key (the caller swallows it so the EDIT stays clean).
bool HubHotkeyCaptureKey(HubHotkeyCaptureState& st, UINT vk, bool ctrl,
                         bool shift, bool alt, bool win);

// The accumulated chord in the PARSER'S OWN vocabulary
// (HotkeySpecToDisplayString over MakePressSpec), so the display the user
// watches while capturing is byte-identical to what [확인] would persist.
// Empty while no main key has arrived (modifiers only).
std::string HubHotkeyCaptureChord(const HubHotkeyCaptureState& st);

struct HubHotkeyCaptureCommit {
    bool ok = false;
    std::string canonical; // the spelling the field persists (parser-normalized)
};

// Enter: resolves the accumulated chord through the same MakeHubHotkeyField
// parser authority. ok=false is the modifier-only / not-expressible case -
// the caller shows the inline explanation STATIC and stays in capture (no
// beep, no spring-back); the user presses the intended key or Esc.
HubHotkeyCaptureCommit HubHotkeyCaptureFinish(const HubHotkeyCaptureState& st);

// ---- 261128_0001 (hub-interaction): the live theme preview session ---------

// The preview/cancel bookkeeping behind the General page's three theme
// radios. Pure data: the window applies the returned token at runtime
// (ui::SetActiveTheme, the about-window precedent) and NEVER writes config
// from this path - [확인] persists only through the locked SetUiTheme verb
// after the fold, so the "no record before OK" contract cannot be violated
// by a preview.
struct HubThemePreviewState {
    std::string seed;    // normalized token the dialog opened with
    std::string preview; // the live-previewed token ("" = no preview active)
};

// A theme radio click: arms (or re-arms) the preview. Returns the normalized
// token to APPLY at runtime right now (always one of the three live themes).
std::string HubThemePreviewBegin(HubThemePreviewState& st, std::string_view chosen);
// [취소] / Esc / the caption X with a preview live: returns the token to
// RESTORE (the seed), or "" when nothing was previewed (nothing to undo).
std::string HubThemePreviewCancel(HubThemePreviewState& st);
// [확인] with a preview live: the preview settles into the persisted draft
// (the locked verb writes it) - nothing to restore. Returns "" always, so
// the caller has ONE "restore-or-nothing" contract at every exit path.
std::string HubThemePreviewCommit(HubThemePreviewState& st);

inline bool HubThemePreviewActive(const HubThemePreviewState& st) {
    return !st.preview.empty();
}

// The hub's editable state: control values as plain data, seeded from the live
// AppConfig so [취소] has nothing to undo.
struct HubDraft {
    // Runtime toggles.
    bool auto_send = false;
    // 261123_0001 ctx-pilot: seed for the "previous-sentence context" checkbox
    // (AppConfig::Snapshot::local_context_enabled).
    bool local_context = false;
    bool back_translation = false;
    bool sound = true;
    bool badge_visible = true;
    bool start_with_windows = false;
    bool drag_to_translate = true;
    bool cloud_fallback = false;
    bool explain_on_drag = true;
    bool explain_allow_openai_fallback = false;
    // Display-only: the persisted UI-language token (the picker callback is the
    // only writer, so the hub never persists it itself).
    std::string ui_language = "auto";
    // 261209_0001: display/picker-seed mirrors only. The picker commits through
    // ApplyLanguageChange; FoldHubDraft and HubApplyPlan never carry these.
    std::string type_source_language;
    std::string type_target_language;
    std::string drag_source_language;
    std::string drag_target_language;
    // Raw persisted theme token; folded through AppConfig::NormalizeUiTheme.
    std::string ui_theme = "fluent";
    // Five hotkey rows, in HubHotkeySlot order. Empty Explain means disabled.
    HubHotkeyField hotkey[5];
    // REQ-060 load policy (combo index).
    int warmup_combo_index = 0;
    // 261128_0001 (v0.10.11): the ACTIVE ENGINE token (raw config.engine_type;
    // validated against the five live tokens at fold time, so a hand-corrupted
    // value refuses [확인] instead of silently normalizing) and the sampling
    // preset radio (kHubPresetAccurate .. kHubPresetCustom, seeded by matching
    // the quad against the preset tables).
    std::string active_engine = "auto";
    int sampling_preset = 0;
    // Advanced page. R5-03 (261128_0001 final close): the TWO diag fields are the
    // EFFECTIVE RUNTIME pair - exactly what the logger is doing right now, which
    // is what the checkboxes must show. R2-16 keeps that pair live after a failed
    // persist (consent fails CLOSED: a withdrawn content gate is never re-pushed
    // ON, an unpersisted grant stays live), so seeding from the config FIELDS
    // instead would reopen the hub showing OFF over a runtime that records, or
    // ON over one that does not. The *_persisted mirror carries what the config
    // document actually holds: the fold diffs the visible pair against THAT
    // baseline, so an unedited reopen whose checkbox differs from the file still
    // persists the visible intent instead of silently leaving the two apart.
    bool diag_log_enabled = false;             // display == runtime master gate
    bool diag_log_content = false;             // display == runtime content gate
    bool diag_log_enabled_persisted = false;   // config.json's diag_log_enabled
    bool diag_log_content_persisted = false;   // config.json's diag_log_content
    // 261226_0001 Wave 4a Unit G (T4a telemetry): the tri-state consent radios
    // ("unset" | "granted" | "declined"). The VISIBLE value seeds from the
    // RUNTIME gate (same R2-16 / R5-03 fail-closed parity as the diag pair: a
    // withdrawal never flips back on, an unpersisted grant stays live). The
    // persisted mirror is config.json's raw telemetry_consent token so the fold
    // diffs the visible intent against the document.
    std::string telemetry_consent = "unset";
    std::string telemetry_consent_persisted = "unset";
    std::string temperature = "0";
    std::string top_p = "0.6";
    std::string top_k = "20";
    std::string repetition_penalty = "1";
};

// Seeds the draft from the live config through its locked snapshot. The two
// diagnostic checkboxes are the exception: they seed from the diag:: runtime
// gates, not from the config fields (R5-03 above), so the dialog can never
// contradict what the logger is actually recording.
HubDraft MakeHubDraft(const AppConfig& config, const HubRuntimeState& runtime);

// The values the hub itself does NOT write: drag_to_translate and
// cloud_fallback_enabled have no locked AppConfig verb (see the file header's
// house contract). The hotkey_* / sampling fields ALSO travel in this struct
// (the fold is the parsed plan), but the caller applies them through the
// locked config verbs (V10F-R1 F-02), never by direct assignment.
struct HubExtraSettings {
    std::string hotkey_toggle;
    std::string hotkey_lang;
    std::string hotkey_mode;
    std::string hotkey_selection_translate;
    std::string hotkey_explain_selection;
    bool explain_on_drag = true;
    bool explain_allow_openai_fallback = false;
    float temperature = 0.0f;
    float top_p = 0.6f;
    int top_k = 20;
    float repetition_penalty = 1.0f;
    bool drag_to_translate = true;
    bool cloud_fallback_enabled = false;
    // 261128_0001 (v0.10.11): the active-engine token (one of the five live
    // tokens; the CALLER persists it through config.SetEngineTypeName and
    // re-points the runtime engine - the hub itself never writes engine_type,
    // the cross-unit contract in coder-report-main-runtime.md) and the
    // effective preset slot (kHubPreset*; display/round-trip only - the four
    // values above are what actually persists).
    std::string active_engine;
    int sampling_preset = 0;
};

// Per-field refusal map. `any()` gates [확인].
struct HubFieldErrors {
    bool hotkey_toggle = false;
    bool hotkey_lang = false;
    bool hotkey_mode = false;
    bool hotkey_selection = false;
    bool hotkey_explain = false;
    bool temperature = false;
    bool top_p = false;
    bool top_k = false;
    bool repetition_penalty = false;
    // 261128_0001: the engine token outside the five live tokens, or a preset
    // index outside 0..3 (only reachable from a hand-built draft - the radio
    // UI cannot emit one - but the fold refuses it all the same).
    bool active_engine = false;
    bool sampling_preset = false;

    bool any() const {
        return hotkey_toggle || hotkey_lang || hotkey_mode || hotkey_selection ||
               hotkey_explain || temperature || top_p || top_k || repetition_penalty ||
               active_engine || sampling_preset;
    }
};

// What [확인] will write. `ok == false` means at least one edit is unparsable:
// nothing is applied, the dialog stays open with the focus on the first bad
// field. `any_change` is the pure difference against the seed, so an untouched
// hub never writes the file.
struct HubApplyPlan {
    bool ok = false;
    bool any_change = false;
    std::string ui_theme; // normalized token
    bool auto_send = false;
    // 261123_0001 ctx-pilot: persisted through SetLocalContextEnabled, the
    // flag's locked verb (not an atomic store).
    bool local_context = false;
    bool back_translation = false;
    bool sound = true;
    bool badge_visible = true;
    bool diag_log_enabled = false;
    bool diag_log_content = false;
    // 261226_0001 Wave 4a Unit G (T4a telemetry): the folded tri-state token
    // ("unset" | "granted" | "declined"); persisted through the locked
    // SetTelemetryConsentRecord verb + the runtime gate push.
    std::string telemetry_consent = "unset";
    bool warmup = false;
    HubExtraSettings extra;
    HubFieldErrors errors;
};

// The save plan fold: parse + clamp + normalize + diff against `seed`.
HubApplyPlan FoldHubDraft(const HubDraft& edited, const HubDraft& seed);

// What actually changed, handed to the caller's after_apply callback AFTER the
// hub persisted, so main.cpp re-pushes exactly the surfaces that moved (theme ->
// ui::SetActiveTheme + tray/tooltip/about repaint; engine_host -> the runtime
// engine warmup re-evaluation).
struct HubApplyResult {
    bool any_change = false;
    bool theme_changed = false;
    bool engine_host_changed = false;
    bool ui_language_changed = false; // reserved: the picker persists itself
    // 261226_0001 Wave 4a Unit G: the telemetry consent moved in this apply
    // and/or the user just granted it (after_apply in main.cpp starts the
    // background ping when telemetry_granted_by_apply is true — the consent
    // and the last-sent date are ALREADY persisted at this point).
    bool telemetry_consent_changed = false;
    bool telemetry_granted_by_apply = false;
    // 261226_0001 Wave 4a remediation P1-2: the ONE captured UTC date the
    // hub's rate-cap decision/persisted attempt date used; after_apply passes
    // the SAME date into the payload build and the sender.
    std::string telemetry_send_utc_date;
};

// ---- pure display composition (no Win32; the suite pins the wording) ----

// "SRC → TGT". Both halves are the persisted stored names; I18n::
// GetLanguageDisplayName resolves registry codes and passes unknown tokens
// through verbatim, so a user-language stored name renders as typed.
std::wstring ComposePairSummary(std::string_view source, std::string_view target);

// The registered user languages as one line: the first four stored names joined
// by ", ", then " …" when more remain. Empty registry -> empty string (the hub
// then shows the add hint instead).
std::wstring ComposeUserLanguageSummary(const std::vector<UserLanguage>& entries);

// The OpenAI declared-language count line, or "" when nothing is declared
// (empty = the full generous set, so there is nothing to say).
std::wstring ComposeDeclaredLanguagesSummary(
    const std::vector<std::string>& declared);

// The UI-language VALUE cell: "auto" (any case) -> MenuUiLanguageAuto, else the
// canonical code uppercased ("ko" -> "KO"). The picker persists canonical
// lowercase codes (PlanUiLocaleChange), so this is display-only.
std::wstring DescribeUiLanguageValue(std::string_view persisted);

// Pure: the Explain hotkey caption used by the control and the locale/DPI
// layout gate. 261227 FR-2 P3-2: one authority prevents gate/source drift.
// 261227 5B (audit §2.3 P2-12): resolves StringId::HubExplainHotkeyCaption.
std::wstring HubExplainHotkeyCaption();

// ---- the user-language CRUD guard shared with the manager dialog ----------

// The manager's [삭제] guard (and the hub's, if it ever grows one): resolves the
// selected row to the index AppConfig::RemoveUserLanguage takes, and refuses
// while the forward-compat carrier is armed (PR9-12: every write verb refuses,
// so an offered delete would silently do nothing) or when the name is gone.
struct UserLanguageRemovalPlan {
    bool enabled = false;
    std::size_t index = 0;
    bool carrier_blocks = false;
    bool not_found = false;
};
UserLanguageRemovalPlan PlanUserLanguageRemoval(
    const std::vector<UserLanguage>& entries,
    std::string_view selected_stored_name,
    bool writes_allowed);

// ---- 261129_0200 (Proposal B unit 2): page hosts + measured layout engine ----

// The SIX page backdrop hosts, in page order (General, Languages, Engines,
// Features, Account, Advanced). A SEPARATE table on purpose:
// kHubPageControlIds stays at exactly 96 entries (the p3_c3 pin), and the
// ShowPage loop walks both tables so a host can never be orphaned. 261226_0001
// T1-IA appended the two reserved W3/W4 surfaces (4890 features, 4891 account)
// at their STRIP positions, so index == page still holds.
inline constexpr WORD kHubPageHostIds[] = {
    kIdPageHostGeneral,   kIdPageHostLanguages, kIdPageHostEngines,
    kIdPageHostFeatures,  kIdPageHostAccount,   kIdPageHostAdvanced,
};
inline constexpr std::size_t kHubPageHostCount =
    sizeof(kHubPageHostIds) / sizeof(kHubPageHostIds[0]);

// Pure (constexpr): a page-host id -> its page (0..5), or -1 for everything
// else. Hosts are chrome to HubControlTab (it answers -1) - their page
// ownership lives here.
constexpr int HubPageHostIndex(WORD id) {
    return id == kIdPageHostGeneral     ? 0
           : id == kIdPageHostLanguages ? 1
           : id == kIdPageHostEngines   ? 2
           : id == kIdPageHostFeatures  ? 3
           : id == kIdPageHostAccount   ? 4
           : id == kIdPageHostAdvanced  ? 5
                                        : -1;
}

// Pure (constexpr): the WS_VISIBLE truth of one DIRECT child of the hub
// dialog when the strip shows `tab` (ShowPage already clamps tab to 0..5).
// Chrome (the tab strip, [확인], [취소], and the 261205_0002 footer
// heart/support button) is always visible; a page host and a page control
// are visible exactly while their page shows. Any other id has no business
// being a direct child and reads as hidden - the visibility sweep counts
// such ids as mismatches. NOTE this is the OWN WS_VISIBLE bit (the same
// GWL_STYLE bit the sweep reads), not IsWindowVisible: the headless suites
// drive a hidden hub (AGENTS.md §10), where the ancestor-chain answer is
// always false.
constexpr bool HubChildVisibleOnTab(WORD id, int tab) {
    return (id == kIdTab || id == IDOK || id == IDCANCEL ||
            id == kIdSupportEmebala)
               ? true
               : (HubPageHostIndex(id) >= 0 ? HubPageHostIndex(id) == tab
                    : (HubControlTab(id) >= 0 && HubControlTab(id) == tab));
}

// ---- measured layout planners -------------------------------------------
// Pure (constexpr) rect planning. Inputs are MEASURED text extents
// (GetTextExtentPoint32W / DT_CALCRECT on the real dialog font, at the
// window's current DPI) plus padding/anchor values the caller derives from
// dpi.hpp / MapDialogRect. No Win32 in here, so the 89-locale x 96/144-DPI
// sweep drives the exact production math headlessly (T1 #4).

// One control rect in dialog-client pixels.
struct HubRect {
    int x = 0;
    int y = 0;
    int w = 0;
    int h = 0;
};

// S3: the theme swatch rail - three measured caption cells (radio glyph +
// caption + gutter chip), laid left to right and WRAPPED to a second row
// when the running width would exceed `avail_w`. `fits` is false only when a
// single cell cannot fit even a whole row (the caption clips - the 89-locale
// gate counts that as an overflow) or when a later cell must be clamped.
struct HubRailCell {
    int x = 0;
    int y = 0;
    int w = 0;
    int row = 0;
};
struct HubThemeRailLayout {
    HubRailCell cells[3];
    int rows = 1;
    int row_h = 0;
    bool fits = true;
};

constexpr HubThemeRailLayout HubThemeRailLayoutFor(const int caption_cx[3],
                                                   int glyph_w, int chip_w,
                                                   int gap, int avail_w,
                                                   int row_h) {
    HubThemeRailLayout out;
    out.row_h = row_h > 0 ? row_h : 0;
    const int g = gap > 0 ? gap : 0;
    int x = 0;
    int row = 0;
    for (int i = 0; i < 3; ++i) {
        const int need = (glyph_w > 0 ? glyph_w : 0) +
                         (caption_cx[i] > 0 ? caption_cx[i] : 0) + g +
                         (chip_w > 0 ? chip_w : 0);
        int w = need;
        if (avail_w > 0 && need > avail_w) {
            out.fits = false;
            w = avail_w;
        }
        if (avail_w > 0 && x > 0 && x + w > avail_w) {
            ++row; // wrap; a cell that still overflows on its own row clamps
            x = 0;
            if (w > avail_w) {
                w = avail_w;
                out.fits = false;
            }
        }
        out.cells[i].x = x;
        out.cells[i].y = row * out.row_h;
        out.cells[i].w = w;
        out.cells[i].row = row;
        x += w + g;
    }
    out.rows = row + 1;
    return out;
}

// 261129_0200 fix-r2 (review R2-4): one rail cell reserves glyph + caption +
// gap + chip, but the CHIP is painted by the PARENT while the radio is its own
// HWND - a chip drawn inside the radio rect is erased by any radio
// self-repaint (focus rect, BM_SETCHECK, the subclass's card fill) with
// nothing invalidating the parent. The apply therefore narrows each applied
// radio by the gutter and the painter draws the chip in the freed strip, so
// no chip pixel ever sits under a child rect. This is the ONE formula the
// apply, the painter's bound and the layout gate all read.
constexpr int HubThemeRailChipGutter(int chip_w, int gap) {
    return (chip_w > 0 ? chip_w : 0) + (gap > 0 ? gap : 0);
}
constexpr HubRect HubThemeRailRadioRect(const HubRect& cell, int chip_w,
                                        int gap) {
    HubRect out = cell;
    const int gutter = HubThemeRailChipGutter(chip_w, gap);
    if (out.w > gutter) out.w -= gutter; // too narrow: the caption keeps it all
    return out;
}
// The chip rect for one APPLIED radio rect: `gap` clear of its right edge, one
// chip wide (the freed gutter).
constexpr HubRect HubThemeRailChipRect(const HubRect& radio, int chip_w,
                                       int chip_h, int gap) {
    HubRect out;
    if (radio.w <= 0 || radio.h <= 0 || chip_w <= 0 || chip_h <= 0) return out;
    out.x = radio.x + radio.w + (gap > 0 ? gap : 0);
    out.y = radio.y + (radio.h - chip_h) / 2;
    out.w = chip_w;
    out.h = chip_h;
    return out;
}

// S8: one measured row of one or two captioned cells (checkbox pairs, action
// button pairs). The authored two-column shape survives while BOTH captions
// fit their own column; otherwise the pair STACKS full-width (the runtime
// regroup rule - the template rows never change). `fits` is false when even
// the stacked full width cannot hold a caption.
struct HubRowPairLayout {
    int y0 = 0;
    int y1 = 0;
    int x0 = 0;
    int x1 = 0;
    int w0 = 0;
    int w1 = 0;
    bool two_col = true;
    int bottom = 0;
    bool fits = true;
};

constexpr HubRowPairLayout HubRowPairLayoutFor(int top_y, int left_cx,
                                               int right_cx, int glyph_pad,
                                               int left_x, int right_x,
                                               int right_edge_x, int row_h,
                                               int row_gap) {
    HubRowPairLayout out;
    const int full_w = right_edge_x - left_x;
    const int left_col_w = right_x - left_x;
    const int right_col_w = right_edge_x - right_x;
    const int need_left = (left_cx > 0 ? left_cx : 0) +
                          (glyph_pad > 0 ? glyph_pad : 0);
    const int need_right = (right_cx > 0 ? right_cx : 0) +
                           (glyph_pad > 0 ? glyph_pad : 0);
    out.y0 = top_y;
    out.x0 = left_x;
    out.two_col = need_left <= left_col_w && need_right <= right_col_w;
    if (out.two_col) {
        out.w0 = left_col_w;
        out.x1 = right_x;
        out.w1 = right_col_w;
        out.y1 = top_y;
    } else {
        out.w0 = full_w;
        out.x1 = left_x;
        out.w1 = full_w;
        out.y1 = top_y + row_h + (row_gap > 0 ? row_gap : 0);
        if (need_left > full_w || need_right > full_w) {
            out.fits = false;
        }
    }
    out.bottom = out.two_col ? top_y + row_h
                             : out.y1 + row_h;
    return out;
}

// S8: the seven General toggles regrouped into the three logical bands
// (behavior: auto-send / back-translation / local-context; display: sound /
// badge; system: start-with-Windows / drag-to-translate). Rows keep their
// authored pairs (0,1) (2) (3,4) (5,6) while the measured captions fit the
// columns; a too-wide pair stacks. `group_gap` is the EXTRA air between
// bands, so the grouping is visible without touching the template.
struct HubToggleBandLayout {
    int y[7] = {0, 0, 0, 0, 0, 0, 0};
    int x[7] = {0, 0, 0, 0, 0, 0, 0};
    int w[7] = {0, 0, 0, 0, 0, 0, 0};
    int bottom = 0;
    bool fits = true;
};

constexpr HubToggleBandLayout HubToggleBandLayoutFor(
    const int caption_cx[7], int glyph_pad, int left_x, int right_x,
    int right_edge_x, int top_y, int row_h, int row_gap, int group_gap,
    int max_bottom) {
    HubToggleBandLayout out;
    // The four authored rows and the band each belongs to.
    const int row_idx[4][2] = {{0, 1}, {2, -1}, {3, 4}, {5, 6}};
    const int row_group[4] = {0, 0, 1, 2};
    int y = top_y;
    for (int r = 0; r < 4; ++r) {
        const int a = row_idx[r][0];
        const int b = row_idx[r][1];
        if (b < 0) {
            // The full-width row (local-context): always one cell.
            const int need = (caption_cx[a] > 0 ? caption_cx[a] : 0) +
                             (glyph_pad > 0 ? glyph_pad : 0);
            out.x[a] = left_x;
            out.w[a] = right_edge_x - left_x;
            out.y[a] = y;
            if (need > out.w[a]) out.fits = false;
            y += row_h;
        } else {
            const HubRowPairLayout pair = HubRowPairLayoutFor(
                y, caption_cx[a], caption_cx[b], glyph_pad, left_x, right_x,
                right_edge_x, row_h, row_gap);
            out.y[a] = pair.y0;
            out.x[a] = pair.x0;
            out.w[a] = pair.w0;
            out.y[b] = pair.y1;
            out.x[b] = pair.x1;
            out.w[b] = pair.w1;
            if (!pair.fits) out.fits = false;
            y = pair.bottom;
        }
        if (r + 1 < 4) {
            y += (row_gap > 0 ? row_gap : 0);
            if (row_group[r] != row_group[r + 1]) {
                y += (group_gap > 0 ? group_gap : 0);
            }
        }
    }
    out.bottom = y;
    if (max_bottom > 0 && out.bottom > max_bottom) out.fits = false;
    return out;
}

// S8: the UI-language row adjacency - the measured value cell hugs the
// label's right edge and the measured [검색…] button hugs the value, all on
// one vertical center (the old template parked the button 4 DLU above the
// value and 4 DLU away from it). The value cell yields width first when the
// row is over budget: the action button must stay clickable at full caption
// width, the value cell is display-only and can compress.
struct HubLanguageRowLayout {
    int value_x = 0;
    int value_w = 0;
    int button_x = 0;
    int button_w = 0;
    bool fits = true;
};

constexpr HubLanguageRowLayout HubLanguageRowLayoutFor(
    int label_x, int label_cx, int value_cx, int button_cx, int gap,
    int button_pad, int right_edge_x) {
    HubLanguageRowLayout out;
    const int g = gap > 0 ? gap : 0;
    out.value_x = label_x + (label_cx > 0 ? label_cx : 0) + g;
    out.value_w = value_cx > 0 ? value_cx : 0;
    out.button_w = (button_cx > 0 ? button_cx : 0) +
                   2 * (button_pad > 0 ? button_pad : 0);
    out.button_x = out.value_x + out.value_w + g;
    if (right_edge_x > 0 && out.button_x + out.button_w > right_edge_x) {
        const int overflow = out.button_x + out.button_w - right_edge_x;
        out.value_w -= overflow;
        out.button_x = out.value_x + out.value_w + g;
    }
    out.fits = out.value_w >= 0 &&
               (right_edge_x <= 0 ||
                out.button_x + out.button_w <= right_edge_x);
    return out;
}

// S10: the hotkey row's measured columns - the inline-verdict column claims
// the right side up to the measured verdict width (capped so the EDIT keeps
// `edit_min_w`), so a long verdict wraps into the reserved second line
// instead of clipping on one 9-DLU line.
struct HubHotkeyRowColumns {
    int edit_x = 0;
    int edit_w = 0;
    int msg_x = 0;
    int msg_w = 0;
    bool fits = true;
};

constexpr HubHotkeyRowColumns HubHotkeyRowColumnsFor(int edit_x,
                                                     int edit_min_w,
                                                     int verdict_cx,
                                                     int text_pad, int gap,
                                                     int right_edge_x) {
    HubHotkeyRowColumns out;
    out.edit_x = edit_x;
    const int g = gap > 0 ? gap : 0;
    const int pad = text_pad > 0 ? text_pad : 0;
    const int floor_w = edit_min_w > 0 ? edit_min_w : 0;
    const int span = right_edge_x - edit_x;
    int msg_w = (verdict_cx > 0 ? verdict_cx : 0) + 2 * pad;
    const int min_msg_w = 2 * pad + 1;
    if (msg_w < min_msg_w) msg_w = min_msg_w;
    int edit_w = span - g - msg_w;
    if (edit_w < floor_w) {
        edit_w = floor_w;
        msg_w = span - g - edit_w;
    }
    out.edit_w = edit_w;
    out.msg_x = edit_x + edit_w + g;
    out.msg_w = msg_w;
    out.fits = edit_w >= floor_w && msg_w >= min_msg_w;
    return out;
}

// S10: the hotkey block rows. Every inline-verdict STATIC reserves TWO text
// lines (the S10 clip fix: the verdict rows were one 9-DLU line in all 89
// locales), and the rows re-space to the measured heights. `fits` is false
// when the block runs past `max_bottom`.
struct HubHotkeyRowLayout {
    int label_y = 0;
    int edit_y = 0;
    int msg_y = 0;
    int msg_h = 0;
};
struct HubHotkeyBlockLayout {
    // 261227 P0-02: five rows - the General flow lays the Explain row (slot 4)
    // too; the old rows[4] made that read run past the array into bottom/fits.
    HubHotkeyRowLayout rows[5];
    int bottom = 0;
    bool fits = true;
};

constexpr HubHotkeyBlockLayout HubHotkeyBlockLayoutFor(int top_y, int edit_h,
                                                       int label_h,
                                                       int msg_line_h,
                                                       int row_gap,
                                                       int max_bottom,
                                                       int row_count = 4) {
    HubHotkeyBlockLayout out;
    const int msg_h = 2 * (msg_line_h > 0 ? msg_line_h : 0);
    int row_h = msg_h;
    if (edit_h > row_h) row_h = edit_h;
    if (label_h > row_h) row_h = label_h;
    // 261227 P0-02: the default stays 4 (the landed S10 pin); the General flow
    // passes 5. Out-of-range counts clamp into the array instead of reading
    // past it.
    const int rows = row_count < 1 ? 1 : (row_count > 5 ? 5 : row_count);
    int y = top_y;
    for (int i = 0; i < rows; ++i) {
        out.rows[i].msg_h = msg_h;
        out.rows[i].label_y = y + (row_h - label_h) / 2;
        out.rows[i].edit_y = y + (row_h - edit_h) / 2;
        out.rows[i].msg_y = y + (row_h - msg_h) / 2;
        y += row_h + (row_gap > 0 ? row_gap : 0);
    }
    out.bottom = y - (row_gap > 0 ? row_gap : 0);
    out.fits = max_bottom <= 0 || out.bottom <= max_bottom;
    return out;
}

// S6/S10: one captioned control's measured width (caption + symmetric text
// padding), clamped to [min_w, avail_w]. The cheat-sheet button, the pair
// change buttons and the two combos size through this, which is what removes
// the S10 measured clipping (17 / 11 / 7 locales).
constexpr int HubFitWidthFor(int caption_cx, int text_pad, int min_w,
                             int avail_w) {
    int w = (caption_cx > 0 ? caption_cx : 0) +
            2 * (text_pad > 0 ? text_pad : 0);
    if (min_w > 0 && w < min_w) w = min_w;
    if (avail_w > 0 && w > avail_w) w = avail_w;
    return w;
}

// 261203_0001 fix round 4 (R4-01): the danger zone's own chrome footprint
// ABOVE its button. DrawCaptureAndDangerChrome inflates the button rect by
// kHubDangerFrameInflate for the red frame and drops the separator line
// kHubDangerSeparatorDrop rows above that frame's top edge, so the decoration
// reaches (inflate + drop) px over the button. These two numbers are the ONE
// authority the painter and the measured layout share.
inline constexpr int kHubDangerFrameInflate = 2;
inline constexpr int kHubDangerSeparatorDrop = 3;

// The air the flow must leave between the scope sentence's rect and the danger
// button so the separator row lands BELOW the sentence instead of inside it.
//
// The defect this exists for: the Advanced flow reserved only `m.gap` (4 DIP)
// under the 2-line scope label, while the separator rides 5 px above the
// button. The label is a STATIC above the page host in z-order and its
// WM_CTLCOLORSTATIC brush is opaque, so at every full repaint it filled that
// last row with surface_card and erased the hairline (measured: 337 separator
// px in the parent-only capture, 2 in the full composite - the two left of the
// label's rect). The clearance is 1 px more than the decoration's own reach, so
// the line has a row of its own on every theme and DPI; a caller that already
// spaced the row wider keeps its own value.
constexpr int HubDangerZoneClearancePx(int flow_gap) {
    constexpr int kChromeAbove = kHubDangerFrameInflate + kHubDangerSeparatorDrop;
    const int need = kChromeAbove + 1;
    return flow_gap > need ? flow_gap : need;
}

// 261129_0200 fix-r2 (review R2-1): the Languages page's pair-summary row -
// label | value | change button, left to right on one vertical center. The
// value cell is the label-right -> button-left span the design specifies; the
// button keeps its measured width against the page's right edge. The 89-locale
// x 96/144-DPI gate sweeps THIS function, so the applied rects and the gate
// cannot describe different math (the round-1 defect: the caller handed the
// planner the button's LEFT edge as its budget, so the clamp subtracted a full
// button width from the value cell on every row in every locale).
struct HubPairSummaryLayout {
    HubRect label;
    HubRect value;
    HubRect button;
    bool fits = true;
};
constexpr HubPairSummaryLayout HubPairSummaryLayoutFor(
    int page_left, int page_right, int label_cx, int text_pad, int gap,
    int button_w, int top_y, int row_h, int line_h) {
    HubPairSummaryLayout out;
    const int pad = text_pad > 0 ? text_pad : 0;
    const int g = gap > 0 ? gap : 0;
    const int bw = button_w > 0 ? button_w : 0;
    const int value_y = top_y + (row_h - line_h) / 2;
    out.label = HubRect{page_left, top_y, (label_cx > 0 ? label_cx : 0) + pad,
                        row_h};
    out.button = HubRect{page_right - bw, top_y, bw, row_h};
    const int value_x = page_left + out.label.w + g;
    const int value_span = out.button.x - g - value_x;
    out.value = HubRect{value_x, value_y, value_span > 0 ? value_span : 0,
                        line_h};
    // `fits` is false only when the authored span cannot hold the cell at all
    // (a locale whose label + button leave nothing): the gate counts it as an
    // overflow instead of letting it hide the configured pair.
    out.fits = value_span > 0 && out.label.w > 0 && bw > 0;
    return out;
}

// 261209_0001: the Languages page's four explicit role rows and user-language
// block. One measured flow is shared by production and the locale/DPI gate.
struct HubLanguagePairPageLayout {
    HubPairSummaryLayout rows[4];
    HubRect user_header;
    HubRect user_summary;
    HubRowPairLayout user_actions;
    int bottom = 0;
    bool fits = true;
};

constexpr HubLanguagePairPageLayout HubLanguagePairPageLayoutFor(
    int page_left, int page_right, int page_bottom, int top_y,
    const int label_cx[4], const int button_cx[4],
    const int user_button_cx[2], int text_pad, int gap,
    int row_h, int line_h, int header_line_h, int section_gap) {
    HubLanguagePairPageLayout out;
    int y = top_y;
    for (int i = 0; i < 4; ++i) {
        const int button_w = HubFitWidthFor(
            button_cx[i], text_pad, 0, page_right - page_left);
        out.rows[i] = HubPairSummaryLayoutFor(
            page_left, page_right, label_cx[i], text_pad, gap, button_w,
            y, row_h, line_h);
        if ((i % 2) != 0) {
            // Target rows have no separate STATIC role label, so the value
            // starts at the page's left edge rather than after a label cell.
            out.rows[i].value.x = page_left;
            out.rows[i].value.w = out.rows[i].button.x - gap - page_left;
            out.rows[i].value.y = y;
            out.rows[i].value.h = row_h;
            out.rows[i].fits = out.rows[i].value.w > 0 &&
                               out.rows[i].button.w > 0;
        }
        if (!out.rows[i].fits) out.fits = false;
        y += row_h;
    }
    y += section_gap;
    out.user_header = HubRect{page_left, y, page_right - page_left,
                              header_line_h};
    y += header_line_h + gap;
    out.user_summary = HubRect{page_left, y, page_right - page_left,
                               2 * line_h};
    y += 2 * line_h + gap;
    const int half = (page_right - page_left) / 2;
    out.user_actions = HubRowPairLayoutFor(
        y, user_button_cx[0], user_button_cx[1], 2 * text_pad, page_left,
        page_left + half, page_right, row_h, 0);
    out.bottom = out.user_actions.bottom;
    if (out.bottom > page_bottom) out.fits = false;
    return out;
}

// 261129_0200 fix-r2 (review R2-8): the section-header character height from
// the authored point size at the window DPI. CreateFontW's negative height is
// the CHARACTER height (leading-exclusive), so the conversion goes through the
// point definition (1pt = dpi/72 px) - not through the dialog font's
// leading-inclusive tmHeight, which inflated every header by one leading
// factor. The 1/16 fixed point keeps the 9.5 / 8.5 half-point sizes exact.
// 0 or negative = fail-soft no-op for the caller.
constexpr int HubHeaderHeightPx(float point_size, int dpi) {
    if (point_size <= 0.0f || dpi <= 0) return 0;
    const int height_16 =
        MulDiv(static_cast<int>(point_size * 16.0f), dpi, 72 * 16);
    return height_16 > 0 ? height_16 : 0;
}

// The General page's whole measured flow in one pure plan: the toggle bands,
// the UI-language adjacency row, the theme label + wrapping swatch rail, the
// hotkey header + five two-line-verdict rows (261227 P0-02: the Explain row
// included), and the cheat-sheet button.
// Production applies the rects; the 89-locale sweep feeds the SAME function
// measured extents and asserts `fits` (plus bottom inside the page) at 96
// and 144 DPI - planner and gate can never drift apart.
// 261229_0003 B U2: the General page's single row pitch. 34 DIP at 96 DPI
// leaves room for one locale-driven wrap inside the existing 460x320 shell.
inline constexpr int kHubGeneralRowPitchDip = 34;

struct HubGeneralMetrics {
    // Anchors (dialog-client px): the page column geometry.
    int top = 0;
    int page_left = 0;
    int col_x = 0;       // the second toggle/button column's left edge
    int page_right = 0;
    int page_bottom = 0;
    int rail_x = 0;      // the theme radios' left edge (the rail origin)
    int hotkey_edit_x = 0;
    // Measured text (px at one DPI).
    int line_h = 0;      // one text line (tmHeight + tmExternalLeading)
    int row_pitch = 0;   // 261229_0003 B U2: one General-row rhythm
    int edit_h = 0;      // the hotkey EDIT row height
    int toggle_cx[7] = {0, 0, 0, 0, 0, 0, 0};
    int lang_label_cx = 0;
    int lang_value_cx = 0;
    int lang_button_cx = 0;
    int theme_label_cx = 0;
    int theme_cx[3] = {0, 0, 0};
    int hotkey_label_cx[5] = {0, 0, 0, 0, 0};
    int verdict_cx = 0;  // widest inline-verdict string
    int cheat_cx = 0;
    // Paddings (px), usually ScaleDipsToPixels of the DLU paddings.
    int glyph_pad = 0;
    int text_pad = 0;
    int gap = 0;
    int row_gap = 0;
    int group_gap = 0;
    int section_gap = 0;
    int chip_w = 0;      // the swatch chip width the parent paint uses
    int rail_glyph_w = 0;
    int hotkey_edit_min_w = 0;
};

struct HubGeneralPageLayout {
    int toggle_y[7] = {0, 0, 0, 0, 0, 0, 0};
    HubRect lang_label;
    HubRect lang_value;
    HubRect lang_button;
    HubRect theme_label;
    HubRect theme_radios[3];
    int rail_rows = 1;
    HubRect hotkey_header;
    HubRect hotkey_labels[5];
    HubRect hotkey_edits[5];
    HubRect hotkey_msgs[5];
    HubRect cheat_button;
    int bottom = 0;
    bool fits = true;
};

constexpr HubGeneralPageLayout HubGeneralPageLayoutFor(
    const HubGeneralMetrics& m) {
    HubGeneralPageLayout out;
    const int row_h = m.line_h > 0 ? m.line_h : 0;
    const int button_h = m.row_pitch > 0
        ? m.row_pitch
        : (std::max)({row_h + 2 * (m.text_pad > 0 ? m.text_pad : 0),
                      2 * row_h + 4, m.edit_h + 8});

    // 261229_0003 B U2: spacing alone separates rows. The old per-group gaps
    // made the same setting row change pitch from section to section.
    const HubToggleBandLayout toggles = HubToggleBandLayoutFor(
        m.toggle_cx, m.glyph_pad, m.page_left, m.col_x, m.page_right, m.top,
        button_h, 0, 0, 0);
    for (int i = 0; i < 7; ++i) out.toggle_y[i] = toggles.y[i];
    if (!toggles.fits) out.fits = false;
    int y = toggles.bottom;

    // 2) the UI-language row, centered in the same pitch as every toggle.
    {
        out.lang_label.x = m.page_left;
        out.lang_label.w =
            (m.lang_label_cx > 0 ? m.lang_label_cx : 0) + m.text_pad;
        out.lang_label.h = button_h;
        out.lang_label.y = y;
        const HubLanguageRowLayout lang = HubLanguageRowLayoutFor(
            out.lang_label.x, out.lang_label.w, m.lang_value_cx,
            m.lang_button_cx, m.gap, m.text_pad, m.page_right);
        out.lang_value.x = lang.value_x;
        out.lang_value.w = lang.value_w;
        out.lang_value.h = button_h;
        out.lang_value.y = y;
        out.lang_button.x = lang.button_x;
        out.lang_button.w = lang.button_w;
        out.lang_button.h = button_h;
        out.lang_button.y = y;
        if (!lang.fits) out.fits = false;
    }
    y += button_h;

    // 3) the theme label + wrapping swatch rail. A verbose locale may wrap
    // the rail, but each wrapped row keeps the identical pitch.
    out.theme_label.x = m.page_left;
    const int label_need_w =
        (m.theme_label_cx > 0 ? m.theme_label_cx : 0) + m.text_pad;
    const int label_col_w = m.rail_x - m.page_left - m.gap;
    const bool label_wraps_row = label_need_w > label_col_w;
    out.theme_label.w = label_wraps_row ? (m.page_right - m.page_left)
                                        : label_need_w;
    out.theme_label.h = button_h;
    out.theme_label.y = y;
    {
        const int rail_y =
            label_wraps_row ? y + button_h : y;
        const HubThemeRailLayout rail = HubThemeRailLayoutFor(
            m.theme_cx, m.rail_glyph_w, m.chip_w, m.gap,
            m.page_right - m.rail_x, button_h);
        out.rail_rows = rail.rows;
        for (int i = 0; i < 3; ++i) {
            const HubRect cell{m.rail_x + rail.cells[i].x, rail_y + rail.cells[i].y,
                               rail.cells[i].w, button_h};
            out.theme_radios[i] =
                HubThemeRailRadioRect(cell, m.chip_w, m.gap);
        }
        if (!rail.fits) out.fits = false;
        y += (label_wraps_row ? button_h : 0) + rail.rows * button_h;
    }

    // 4) the hotkey header + five rows. Labels, edits and verdicts share the
    // same row box; the verdict keeps its two-line capacity inside that box.
    out.hotkey_header.x = m.page_left;
    out.hotkey_header.w = m.page_right - m.page_left;
    out.hotkey_header.h = button_h;
    out.hotkey_header.y = y;
    y += button_h;
    {
        const HubHotkeyRowColumns cols = HubHotkeyRowColumnsFor(
            m.hotkey_edit_x, m.hotkey_edit_min_w, m.verdict_cx, m.text_pad,
            m.gap, m.page_right);
        if (!cols.fits) out.fits = false;
        const int msg_h = 2 * row_h;
        for (int i = 0; i < 5; ++i) {
            out.hotkey_labels[i].x = m.page_left;
            out.hotkey_labels[i].y = y + (button_h - row_h) / 2;
            out.hotkey_labels[i].w =
                (m.hotkey_label_cx[i] > 0 ? m.hotkey_label_cx[i] : 0) +
                m.text_pad;
            out.hotkey_labels[i].h = row_h;
            out.hotkey_edits[i].x = cols.edit_x;
            out.hotkey_edits[i].y = y;
            out.hotkey_edits[i].w = cols.edit_w;
            out.hotkey_edits[i].h = button_h;
            out.hotkey_msgs[i].x = cols.msg_x;
            out.hotkey_msgs[i].y = y + (button_h - msg_h) / 2;
            out.hotkey_msgs[i].w = cols.msg_w;
            out.hotkey_msgs[i].h = msg_h;
            y += button_h;
        }
    }

    // 5) the cheat-sheet button closes the same rhythm.
    out.cheat_button.x = m.hotkey_edit_x;
    out.cheat_button.y = y;
    out.cheat_button.w = HubFitWidthFor(m.cheat_cx, m.text_pad,
                                        m.hotkey_edit_min_w,
                                        m.page_right - m.hotkey_edit_x);
    out.cheat_button.h = button_h;
    out.bottom = y + button_h;
    if (m.page_bottom > 0 && out.bottom > m.page_bottom) out.fits = false;
    return out;
}

// ---- 261227 3B (audit §4.4): section cards + Mica Alt opt-in gate ----------

// The painted section-card map is fixed: 16 cards across the six tabs
// (General 3 / Languages 2 / Engines 3 / Features 2 / Account 3 / Advanced 3).
// Cards are painted INSIDE HubPageHostSubclass - zero new HWNDs, zero new page
// controls - so the kHubItemCount / kHubPageControlCount pins are untouched.
constexpr int HubSectionCardsForTab(int tab) {
    return tab == 0   ? 3
           : tab == 1 ? 2
           : tab == 2 ? 3
           : tab == 3 ? 2
           : tab == 4 ? 3
           : tab == 5 ? 3
                      : 0;
}
inline constexpr int kHubSectionCardCount = 16;

// 261230: the Mica Alt opt-in gate is gone with the backdrop itself (see
// ApplyHubMicaBackdrop in the .cpp). The hub is an opaque window on every
// desktop; no build/High Contrast/composition/transparency input can turn a
// translucent backdrop back on.

} // namespace settings_hub

// ---------------------------------------------------------------------------
// The actions main.cpp injects (the g_open_* global callback pattern, one slot
// per surface). EVERY callback is optional: an unwired callback disables the
// control it serves, so a half-wired build shows a greyed row instead of a
// button that silently does nothing.
// ---------------------------------------------------------------------------
struct HubActions {
    // The eight briefed surfaces.
    std::function<void()> open_openai;
    std::function<void()> open_gguf_manager;
    std::function<void()> open_model_download;
    std::function<void()> open_user_language;
    std::function<void()> open_user_language_manager;
    std::function<void()> open_cheat_sheet;
    std::function<void()> check_updates;
    std::function<void()> reset_defaults;
    // 261226_0001 Wave 3 Unit F (T3-Auth): the Tab 4 sign-in entry point.
    // main.cpp wires it to the WM_APP+0x507 deferred open (the ONE
    // flag-gated handler for the auth dialog); unset = the button logs
    // UI/SettingsHub/007 and does nothing.
    std::function<void()> open_account_auth;
    // Additive (UX-2 wiring contract): the shared UI-language picker, the two
    // language-pair coordinators, the no-locked-verb-field apply (drag / cloud
    // fallback; the hotkey / sampling fields ride the struct but are applied
    // through the locked config verbs, V10F-R1 F-02), and the post-save surface
    // re-push. Badge visibility persists through AppConfig::SetBadgeVisible.
    std::function<void()> open_ui_language_picker;
    std::function<void()> change_typing_pair;  // Source
    std::function<void()> change_drag_pair;    // Source
    std::function<void()> change_typing_target;
    std::function<void()> change_drag_target;
    std::function<void(const settings_hub::HubExtraSettings&)> apply_extra;
    std::function<void(const settings_hub::HubApplyResult&)> after_apply;
    // R5-06 (261128_0001 final close): the persist step itself, injectable. The
    // recorded residual of coder-report-security-close.md was that the hub's
    // save-FAILURE arm could only be pinned STRUCTURALLY, because the default
    // path (AppConfig::SaveToFile()) resolves GetDefaultConfigPath() through the
    // FOLDERID_LocalAppData known folder, which no test can redirect without
    // overwriting the live user config.json (measured, decisions.md 2026-11-29).
    // With this seam set, the headless suite drives the REAL failure and success
    // arms against a private temp file; unset (production), the apply persists
    // through st->config->SaveToFile() exactly as before. Same contract: true =
    // the document landed.
    std::function<bool(AppConfig&)> save_config;
};

// Installs the action set. GUI thread, before OpenSettingsHub (the
// g_open_gguf_model_manager contract: set once at startup, read-only after).
// The hub deep-copies the set, so a caller may let its local copy die.
void SetHubActions(HubActions actions);

// 261129_0001 R1-13 (test-only seam): read-back of the injected action set so
// a test suite can capture/restore the process-global around a hub creation
// (the hub deep-copies the set at open time, so a suite that installs a
// no-op seam would otherwise leave the global swapped for later tests).
// Production code never calls this; the returned reference aliases the live
// global and must not outlive the next SetHubActions.
const HubActions& GetHubActions();

// ---- 261203_0001 SP-3a: system-prompt editor -------------------------------

inline constexpr std::size_t kSystemPromptUiCharCap = 4000;

enum class SystemPromptScope : int {
    kCommon = 0,
    kOpenAi = 1,
    kLocal = 2,
    kUserGguf = 3,
    kCount = 4,
};

constexpr SystemPromptScope DefaultSystemPromptScopeForEngine(
    std::string_view engine_token) {
    return engine_token == "local"     ? SystemPromptScope::kLocal
           : engine_token == "user_gguf" ? SystemPromptScope::kUserGguf
           : engine_token == "openai"    ? SystemPromptScope::kOpenAi
                                         : SystemPromptScope::kCommon;
}

struct SystemPromptEditorDraft {
    std::array<SystemPromptScopeState, static_cast<std::size_t>(SystemPromptScope::kCount)> scope;
};

SystemPromptEditorDraft MakeSystemPromptEditorDraft(const AppConfig& config);
std::wstring SystemPromptScopeLabel(SystemPromptScope scope);
StringId SystemPromptScopeCaptionId(SystemPromptScope scope);
SystemPromptScopeState NormalizeSystemPromptUiState(const SystemPromptScopeState& input);
// Invalid and future unknown modes are not radio indexes. The mode is preserved
// so read-back cannot silently turn it into Inherit, while its raw text is never
// exposed as an editable or effective prompt.
SystemPromptScopeState SystemPromptStateFromText(std::string_view text,
                                                std::size_t utf16_length,
                                                SystemPromptMode mode);
// 261203_0001 SP-3a designer F1 (sp-ui-r1): the READ-BACK builder used by the
// hub editor's typing/radio path. It never folds: the explicit mode the user
// chose is preserved verbatim (Custom on an empty scope stays Custom and
// editable; an over-cap payload stays visible for the apply gate to refuse).
// The SystemPromptStateFromText choke (Custom+"" -> Empty, over-cap -> Inherit)
// runs ONLY at the explicit apply (PromptApply / SP-3b SpEditorClose), so both
// surfaces still commit identical states.
SystemPromptScopeState SystemPromptStateFromUiText(std::string_view text,
                                                   SystemPromptMode mode);
// 261203_0001 SP-3a designer F2 (sp-ui-r1): the ONE 4000-cap metric - UTF-16
// code units (EM_SETLIMITTEXT / counter parity), never UTF-8 bytes. A full
// Korean prompt at the cap applies; only true over-cap is refused.
std::size_t SystemPromptUtf16Units(std::string_view utf8);
bool SystemPromptStatesEqual(const SystemPromptScopeState& a,
                             const SystemPromptScopeState& b);
bool SystemPromptDraftsEqual(const SystemPromptEditorDraft& a,
                             const SystemPromptEditorDraft& b);
void ApplySystemPromptDraft(AppConfig& config, const SystemPromptEditorDraft& draft);
std::wstring SystemPromptLoadTruncationText(const AppConfig& config,
                                            const SystemPromptEditorDraft& draft);
// 261205_0002 S4 (G2): the shared effective-prompt view built on
// system_prompt_editor_core::BuildView — winner scope/profile, mode, rendered
// 261205_0002 S4 (G3): the always-populated Advanced-tab one-liner for the
// SAVED state, e.g. "Custom instructions: Profile "X" / local none" (261231).
std::wstring SystemPromptSavedStatusLine(const AppConfig& config);
std::wstring SystemPromptCompactSummaryLine(
    const AppConfig& config, SystemPromptScope scope,
    std::string_view active_engine_token = {});
// 261205_0002 S7: preset provenance of the CURRENT scope draft vs the shared
// three-slot bank (first match, slot order 1->3): loaded / modified / none.
// `load_origin_slot` is the dialog's remembered Load origin for the scope
// (0-based, -1 = none), so the modified arm stays honest after edits.
std::wstring SystemPromptPresetProvenanceText(const AppConfig& config,
                                              const SystemPromptEditorDraft& draft,
                                              SystemPromptScope scope,
                                              int load_origin_slot = -1);
SystemPromptScopeState GetSystemPromptScope(const AppConfig& config,
                                            SystemPromptScope scope);

struct SystemPromptEditorActions {
    std::function<bool(AppConfig&)> save_config;
    std::function<void(const SystemPromptEditorDraft&)> after_apply;
    std::string openai_model_display;
    std::string user_gguf_model_display;
    // 261205_0002 S7: the preset-overwrite confirm seam. Returns true to
    // overwrite slot `slot` (0-based) with the current editor text. Production
    // leaves this empty and the editor shows a MB_YESNO confirm; tests inject
    // a lambda so no dialog blocks the headless run.
    std::function<bool(int slot)> confirm_overwrite;
    BuiltinModelIdentity local_model_identity;
    bool has_local_model_identity = false;
};

// ---- SECTION B: the window ----------------------------------------------

// Production item-set emission, split out of OpenSettingsHub so the unit suite
// byte-walks the exact bytes (BuildOpenAiTemplate precedent). Begin() must
// already have been called with kHubItemCount and the kHubWidthDlu x
// kHubHeightDlu geometry.
void OpenSystemPromptEditorForTest(HWND hub);

void BuildSettingsHubTemplate(TemplateBuilder& tb);

// Opens (or re-focuses) the single settings-hub window. `config` is read to
// seed the draft and written ONLY through its locked verbs / atomic toggles on
// [확인] (then SaveToFile). `runtime` supplies the two values AppConfig does not
// carry. `parent` is the owner HWND (may be null). Returns nothing: the hub is
// modeless, and every persisted edit reaches the caller's after_apply callback.
void OpenSettingsHub(AppConfig& config,
                     const HubRuntimeState& runtime = HubRuntimeState{},
                     HWND parent = nullptr);

// 261226_0001 Wave 3 Unit F: open (or re-focus) the hub ON a specific tab.
// Used by the About "Free account" retarget (Tab 4, Account & Privacy).
// `tab` is clamped to [0, kHubTabCount); an already-live hub switches its
// strip + page instead of stacking a twin (same single-instance rule as
// OpenSettingsHub).
void OpenSettingsHubAtTab(AppConfig& config, int tab,
                          const HubRuntimeState& runtime = HubRuntimeState{},
                          HWND parent = nullptr);

// 261226_0001 Wave 3 Unit F: re-seed the Tab 4 account section from
// config.GetSnapshot().account_auth_enabled + the live AccountSnapshot.
// Called from WM_INITDIALOG and from main.cpp's kMsgAccountStateChanged
// handler; a dead/absent hub is a no-op.
void RefreshLiveAccountSection();

// 261226_0001 Wave 4a Unit G (T4a telemetry): re-seed the Tab 4 telemetry
// section from the runtime consent gate + config (last-sent row + radios).
// Called from WM_INITDIALOG; a dead/absent hub is a no-op.
void RefreshLiveTelemetrySection();

// 261227 CONTRACT (W0-F1 consumer): app-exit teardown. Destroys the live hub
// and both system-prompt editors, clears the injected action set and the
// single hub's state so no pointer/std::function into wWinMain's dead stack
// survives. GUI thread, idempotent (a closed/absent surface is a no-op). Call
// before the controller window is destroyed at shutdown.
void ShutdownSettingsHub();

void RefreshLiveSettingsHubModelIdentity(const emebalachat::BuiltinModelIdentity& id);

// 261209_0001 review fix L-01: picker-view preview from the live hub resolved
// through g_live. The `hub` HWND parameter is intentionally ignored because
// callers may hold the controller HWND, not the single live hub. Invalid or
// absent selections fall back to the persisted token; this never saves.
std::string HubLanguagePickerEngineToken(HWND hub, const AppConfig& config);

// 261209_0001: language picks commit immediately outside the hub draft. Refresh
// only their four values and seed mirrors, preserving every unsaved other field.
void RefreshLiveSettingsHubAfterLanguageCommit();

// 261209_0001: in-place relocalization after a UI-locale commit. Preserve control
// values and focus, cancel hotkey capture safely, and recalculate dynamic rows.
void RefreshLiveSettingsHubForLocaleChange();

// 261128_0001 fix-r1 (R1-01): the modeless pump prefilter. The app's ONE
// message loop calls this BEFORE TranslateMessage/DispatchMessageW; when the
// message belongs to the live hub it is processed with dialog semantics
// (Enter -> WM_COMMAND IDOK, Esc -> IDCANCEL, Tab/Shift-Tab -> native focus
// navigation) and the call answers true (the message is consumed - do NOT
// translate/dispatch it again). Every other case answers false and the
// message keeps its native behavior, so a live hub is no longer a keyboard
// trap (the P0) and closed/no-hub runs are byte-identical to before.
bool TrySettingsHubIsDialogMessage(MSG& msg);

// 261128_0001 fix-r1 (R1-01): the headless test seam. Creates (or returns)
// the single hub window WITHOUT ShowWindow/SetForegroundWindow, so the unit
// suite can drive a REAL hidden hub through the REAL prefilter and dialog
// proc without ever touching the visible desktop (AGENTS.md §10). Same
// single-instance / deep-copy / seeded-draft contract as OpenSettingsHub.
HWND CreateSettingsHubForTest(AppConfig& config,
                              const HubRuntimeState& runtime = HubRuntimeState{},
                              HWND parent = nullptr);

enum : WORD {
    kIdPromptScope = 5000,
    kIdPromptScopeLabel = 5001,
    kIdPromptModeLabel = 5002,
    // 5003..5006 retired (former 4 mode radios replaced by kIdPromptModeCombo).
    kIdPromptTextLabel = 5007,
    kIdPromptEdit = 5008,
    kIdPromptCounter = 5009,
    kIdPromptHint = 5010,
    kIdPromptWarning = 5011,
    kIdPromptEffective = 5012, // 261229 W3 retired: Tab-1 effective preview
    kIdPromptReset = 5013, // retired
    kIdPromptStatus = 5014,
    kIdPromptApply = 5015,
    kIdPromptCancel = 5016,
    kIdPromptModelLine = 5017,
    kIdPromptBuiltinLabel = 5018, // 261229 W3 retired: Tab-1 built-in panel label
    kIdPromptBuiltinPanel = 5019, // 261229 W3 retired: Tab-1 built-in panel
    kIdPromptEffectiveLabel = 5020, // 261229 W3 retired: Tab-1 effective panel label
    kIdPromptDraftMarker = 5021,
    kIdPromptInheritHint = 5022, // 261229 W3 retired: Tab-1 inheritance paragraph
    // 5023 retired (former kIdPromptGoogleHint merged into summary & Tab 1).
    kIdPromptPresetLabel = 5024,
    // 5025..5036 retired (former 12 per-slot preset controls replaced by
    // kIdPromptPresetCombo + 3 shared buttons).
    kIdPromptPresetInspect = 5037, // 261229 W3 retired: Tab-1 preset inspection
    kIdPromptPresetProvenance = 5038,
    // 261206_0001 Wave 2B: hub prompt editor controls.
    kIdPromptTab = 5040, // 261229 W3 retired: no tab strip (single surface)
    kIdPromptSummary = 5041,
    kIdPromptModeCombo = 5042,
    kIdPromptModeHint = 5043,
    kIdPromptPresetCombo = 5044,
    kIdPromptPresetLoad = 5045,
    kIdPromptPresetSave = 5046,
    kIdPromptPresetClear = 5047,
    kIdPromptPresetActionHint = 5048,
    kIdPromptPresetInspectLabel = 5049, // 261229 W3 retired: Tab-1 inspect label
    kIdPromptFamily = 5060,
    kIdPromptFamilyLabel = 5061,
    kIdPromptScopeBar = 5062,
    kIdPromptModeBar = 5063,
    kIdPromptPurpose = 5064,
    kIdPromptLadder = 5065,
    kIdPromptContext = 5066,
    kIdPromptStateChip = 5067,
    kIdPromptPreview = 5068, // 261229 W3 retired: Tab-1 schematic preview card
    kIdPromptInspectToggle = 5069, // 261229 W3 retired: opened the Tab-1 region
    kIdPromptScroll = 5070,
    // 261229 W3 (CEO decision: ONE surface, mirroring the profile editor): the
    // hub editor's second tab ("Active status & defaults") and the three
    // read-only truth panels left the template. [Load default] fills the
    // CURRENT scope's built-in default prompt into the edit as Custom text.
    kIdPromptLoadDefault = 5071,
    // 261229_0003 B U3/U4: applied-first provenance and Custom unlock.
    kIdPromptProvenance = 5072,
    kIdPromptRouteLine = 5073,
    kIdPromptEditAsCustom = 5074,
    kIdPromptTemplateItemCount = 31,
};
// 261229_0002 W8: the compact single-surface shell. The 261229 W7 layout pass
// renders 586 DIP of content above the 56 DIP fixed footer (content bottom =
// client - 64 DIP), so the pre-W8 610x740 DLU shell carried ~560 px of dead
// canvas at 96 DPI (the "huge empty window" report). Measured on the hidden
// test desktop: 1 vertical DLU = 15/8 px, 1 horizontal DLU = 7/4 px, and the
// unclamped client lands EXACTLY at the mapped template height (844 px for
// 450 DLU; the old 740-DLU shell only looked smaller because the monitor-fit
// clamp squeezed it). 463x410 DLU -> an 810x769 DIP client: the scroll
// viewport shows all 586 DIP with ~13 px of slack and the footer band keeps
// its fixed contract. PromptLayout reads the client rect at runtime, so
// nothing else assumes the old size; the monitor-fit clamp in WM_INITDIALOG
// keeps small screens scrollable.
inline constexpr short kPromptDialogWidthDlu = 463;
inline constexpr short kPromptDialogHeightDlu = 410;

// 261229_0003 B U3/U4: the full-width hub page. The former left ladder,
// purpose and transmission-context rail are retired; provenance, route and
// the Custom unlock action sit above the edit. The retired tab strip and
// Tab-1 truth panels remain absent so stale callers cannot resurrect them.
inline constexpr WORD kPromptPageControlIds[] = {
    kIdPromptScopeLabel, kIdPromptScope, kIdPromptModelLine,
    kIdPromptSummary, kIdPromptDraftMarker,
    kIdPromptModeCombo, kIdPromptModeHint,
    kIdPromptPresetLabel, kIdPromptPresetCombo, kIdPromptLoadDefault,
    kIdPromptPresetLoad, kIdPromptPresetSave, kIdPromptPresetClear,
    kIdPromptPresetActionHint, kIdPromptPresetProvenance,
    kIdPromptProvenance, kIdPromptRouteLine, kIdPromptEditAsCustom,
    kIdPromptTextLabel, kIdPromptCounter, kIdPromptHint,
    kIdPromptEdit, kIdPromptWarning,
    kIdPromptFamily, kIdPromptFamilyLabel, kIdPromptScopeBar, kIdPromptModeBar,
    kIdPromptScroll,
};
inline constexpr std::size_t kPromptPageControlCount =
    sizeof(kPromptPageControlIds) / sizeof(kPromptPageControlIds[0]);

// 261229 W3: the single-surface visibility truth. Every id the hub page owns
// is shown (PromptLayout reveals them); the retired two-tab ids answer false
// for every query, so a stale caller can never resurrect a Tab-1 panel.
constexpr bool PromptChildVisible(WORD id) {
    switch (id) {
    case kIdPromptScopeLabel:
    case kIdPromptScope:
    case kIdPromptModelLine:
    case kIdPromptSummary:
    case kIdPromptDraftMarker:
    case kIdPromptModeCombo:
    case kIdPromptModeHint:
    case kIdPromptPresetLabel:
    case kIdPromptPresetCombo:
    case kIdPromptLoadDefault:
    case kIdPromptPresetLoad:
    case kIdPromptPresetSave:
    case kIdPromptPresetClear:
    case kIdPromptPresetActionHint:
    case kIdPromptPresetProvenance:
    case kIdPromptProvenance:
    case kIdPromptRouteLine:
    case kIdPromptEditAsCustom:
    case kIdPromptTextLabel:
    case kIdPromptCounter:
    case kIdPromptHint:
    case kIdPromptEdit:
    case kIdPromptWarning:
    case kIdPromptFamily:
    case kIdPromptFamilyLabel:
    case kIdPromptScopeBar:
    case kIdPromptModeBar:
    case kIdPromptScroll:
    case kIdPromptStatus:
    case kIdPromptApply:
    case kIdPromptCancel:
        return true;
    default:
        return false;
    }
}

void BuildSystemPromptEditorTemplate(TemplateBuilder& tb);

// Message-only modeless editor used by tests: hidden immediately, no owner
// activation, no ShowWindow/SetForegroundWindow call in the creation seam.
HWND CreateSystemPromptEditorForTest(
    AppConfig& config, const SystemPromptEditorActions& actions = {},
    SystemPromptScope initial_scope = SystemPromptScope::kCommon,
    HWND parent = nullptr, std::string_view model_display = {});
void ShowSystemPromptEditor(
    AppConfig& config, const SystemPromptEditorActions& actions = {},
    SystemPromptScope initial_scope = SystemPromptScope::kCommon,
    HWND parent = nullptr, std::string_view model_display = {});
bool TrySystemPromptEditorIsDialogMessage(MSG& msg);
void CloseSystemPromptEditorForTest();

// ---- 261226_0001 D3 (blueprint §6 Tier-3 defect 4): ONE system-prompt editor --
// The unified editor (SystemPromptDialogProc, settings_hub_prompt_editor.cpp) renders
// the hub's four AppConfig scopes OR one injected per-profile scope. This
// request is the profile surface's input; the OpenAI settings window's
// SP-3b entry points build it from OpenAiProfilePromptContext and keep their
// exact public signatures. `modeless` selects the hidden CreateDialog path
// (headless seams) vs the production nested DialogBox loop.
struct SystemPromptProfileEditorRequest {
    HWND parent = nullptr;
    std::wstring title;
    SystemPromptScopeState seed;
    SystemPromptScopeState* out_state = nullptr;
    bool* out_applied = nullptr;
    bool modeless = true;
    AppConfig* config = nullptr;
    std::function<bool(AppConfig&)> save_config;
    std::function<bool(int)> confirm_overwrite;
    std::string profile_name;
    std::function<std::string()> resolve_profile_name;
    std::function<void(bool)> fold_notice_sink;
};
HWND OpenSystemPromptProfileEditor(const SystemPromptProfileEditorRequest& request);
void CloseSystemPromptProfileEditorForTest();
void InvokeSystemPromptProfilePresetSlotForTest(HWND dlg, int verb, int slot);

} // namespace emebalachat
