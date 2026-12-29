#pragma once

// REQ-045 P4-3 (design §3b, item 3b): the OpenAI Compatible engine settings
// 261227 4G: this native Win32 settings dialog uses the shared Wave-4 chrome
// kit and opens from the tray engine submenu. Captures:
//   * Base URL   (https forced; http requires an explicit consent confirmation
//                that persists http_consent_given)
//   * API Key    (ES_PASSWORD edit; stored DPAPI-protected, never cleartext;
//                masked read-back "abcdef***" after save)
//   * Model      (editable combo — "Fetch model list" fetches the model list
//                ASYNCHRONOUSLY on a background thread (REQ-052: the
//                synchronous 10 s WinHTTP call used to freeze the whole
//                dialog on the GUI thread) and the completion handler fills
//                the combo; when the fetch fails or returns empty the user
//                types a model id directly, per the user requirement)
// Save validates, DPAPI-protects the key, writes the openai{} block through
// the AppConfig the caller passes, and persists via SaveToFile.

#include <functional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <windows.h>

#include "../config.hpp" // 261122_0001 B-U4: OpenAiProfile (the profile library fold)
#include "../openai_compatible_client.hpp"

namespace emebalachat {

// REQ-046 P4-3 (Tech Gate 필수-5): the in-memory DLGTEMPLATE builder is a
// public symbol so the unit suite can instantiate it directly and pin the
// template style bits (WS_VISIBLE/DS_CENTER/DS_SETFOREGROUND) WITHOUT entering
// the modal DialogBoxIndirectParamW loop (which would block the headless test
// runner forever). Declaration lives here; implementation stays in the .cpp.
// The buffer layout follows the Win32 dialog-template contract (4-byte
// alignment of DLGTEMPLATE + each DLGITEMTEMPLATE).
class TemplateBuilder {
public:
    void Begin(std::wstring_view title, short w, short h, WORD itemCount);
    void AddItem(DWORD style, short x, short y, short cx, short cy,
                 WORD id, WORD clsAtom, std::wstring_view text);
    const DLGTEMPLATE* Get() const;
    size_t size() const; // REQ-048 P2: whole-buffer byte count (test byte-walk)
private:
    void EmitWord(WORD w);
    void EmitDword(DWORD d);
    void EmitStr(std::wstring_view s);
    std::vector<BYTE> buf_;
    size_t dtpl_ = 0;
};

// Shows the modal settings dialog. `parent` is the owner HWND (may be null).
// `cfg` is the current persisted openai block (read to pre-fill); on OK it is
// replaced with the edited values AND the key is DPAPI-protected in-place.
// Returns true when the user saved (caller persists via AppConfig::SaveToFile).
// REQ-051 (Symptom D): a thin compatibility wrapper over
// ShowOpenAiSettingsDialogEx — it reports ONLY the kSaved outcome as true, so
// pre-REQ-051 callers (main.cpp kMsgOpenOpenAiSettings) keep their exact
// save/switch contract; the kDeleted outcome arrives as false (the delete
// path persists itself and must never trigger the caller's engine switch).
bool ShowOpenAiSettingsDialog(HWND parent, OpenAiConfig& cfg);

// REQ-051 (Symptom D): tri-state dialog outcome. kCancelled == the dialog was
// dismissed without applying anything; kSaved == IDOK (caller persists + owns
// any engine switch, REQ-047 D3 contract); kDeleted == the [삭제] button
// cleared the five OpenAI settings fields and PERSISTED that clear itself —
// the caller must NOT switch the engine and only needs to refresh any UI that
// renders the openai block (the in-memory AppConfig::openai is reconciled by
// the caller's own save path; see the REQ-051 handoff).
enum class OpenAiSettingsOutcome { kCancelled, kSaved, kDeleted };
OpenAiSettingsOutcome ShowOpenAiSettingsDialogEx(HWND parent, OpenAiConfig& cfg);

// 261116_0003 P9c-1c: the declaration checklist's fold, carried OUT of the
// dialog so the OWNING AppConfig instance applies it. The dialog owns only the
// openai block, and its caller (main.cpp ControllerWndProc) cannot name the
// app's AppConfig, so the folded set travels back through this struct instead
// of being persisted by the dialog through a second AppConfig instance (the
// P9c-1b handoff gap: that instance's save was reverted by the owning
// instance's own save one line later).
//   * edited             - IDOK folded the checklist. false on Cancel and on
//                          the [삭제] button, where no selection was read, so
//                          the caller must NOT adopt (an untouched empty set
//                          would otherwise clear a live declaration).
//   * declared_languages - the folded set in canonical registry order (the
//                          fold is the canonicalizer); empty = the user
//                          declared nothing, i.e. ADOPT AS "CLEAR".
struct OpenAiDeclaredLanguagesFold {
    bool edited = false;
    std::vector<std::string> declared_languages;
};

// 261116_0003 P9c-1c: the full entry - the same dialog, plus the declaration
// fold written into `declaration`. The dialog performs NO config file I/O for
// the declaration any more; the caller applies the set on the LIVE AppConfig
// through AppConfig::SetOpenAiDeclaredLanguages BEFORE its own save (that save
// is what emits the array, and an empty set emits no key at all). The
// two-argument overload above stays for callers that only need the outcome
// (they fold the checklist but cannot persist it).
// 261122_0001 fix-D (R1-13/e): DEPRECATED FOR PROFILES - no live caller, and
// staged profile edits ([저장]/[삭제] on the working copy) die on return; the
// library-aware overload below is the only profile-carrying entry.
OpenAiSettingsOutcome ShowOpenAiSettingsDialogEx(
    HWND parent, OpenAiConfig& cfg, OpenAiDeclaredLanguagesFold& declaration);

// 261122_0001 B-U4 (design-pick items 4 + 9): the OpenAI profile LIBRARY's
// fold, the second set of edits this dialog may stage. Same single-writer
// principle as the declaration fold above — the dialog mutates only its own
// WORKING COPY (seeded from `profiles` on entry) and never performs config file
// I/O for profiles; the caller (main.cpp, U5) persists the returned library
// through its own SaveToFile.
//   * In:  `profiles.profiles` is the library the dialog opens with, so the
//          profile picker can list it. The dialog deep-copies it; the caller's
//          vector is NOT modified on entry (a cancelled dialog must leave the
//          caller's library exactly as it was).
//   * Out: `edited == true` (IDOK only) means `profiles` now holds the library
//          the user staged with the [저장]/[삭제] buttons — adopt it wholesale.
//          `edited == false` (Cancel, [설정 삭제], a failed dialog creation)
//          means "nothing to adopt": the vector is left as it came in and the
//          caller keeps its stored library. Note the [설정 삭제] (REQ-051
//          kDeleted) path deliberately reports false: that button persists its
//          own clear immediately, and the staged profile edits die with it.
struct OpenAiProfilesFold {
    bool edited = false;
    std::vector<OpenAiProfile> profiles;
};

// The library-aware entry: everything the declaration overload does, plus the
// profile fold. The profile row ([저장]/[삭제]) acts on the working copy only;
// the active `cfg` output is still the on-screen fields (REQ-051 semantics
// unchanged).
// V10F-R1 F-17: `http_consent_origin` (may be null) is the http-consent
// ORIGIN channel, in/out:
//   * In:  the persisted "host:port" scope (the caller's stored
//          AppConfig::GetHttpConsentOrigin value) seeds the dialog's consent
//          record at WM_INITDIALOG; when null or empty, the dialog falls back
//          to reading the persisted config file itself.
//   * Out: on IDOK it receives the scope the dialog recorded for the saved
//          block (empty for an https save — https never carries http consent),
//          which the caller persists through AppConfig::SetHttpConsentOrigin
//          next to its single save. The [설정 삭제] path clears it and persists
//          the clear itself; Cancel leaves it untouched.
// 261205_0002 S5: optional owning config for the shared preset bank. Null keeps
// the preview-only behavior (an EMPTY in-memory bank — never the user's
// persisted file); production threads the live config and its existing single
// save callback from main.cpp so Save-current/Clear use the caller's writer.
// 261205_0002 fix round 1 (R1-01): the shadow LoadFromFile/SaveToFile fallback
// is gone. `save_config` is the ONLY persist path — without it a bank
// Save/Clear rolls back and reports the save-failure notice, and no code in
// this dialog reads or writes the canonical config file for the bank.
struct OpenAiProfilePromptContext {
    AppConfig* config = nullptr;
    std::string profile_name;
    std::function<bool(AppConfig&)> save_config;
    std::function<bool(int slot)> confirm_overwrite;
};
OpenAiSettingsOutcome ShowOpenAiSettingsDialogEx(
    HWND parent, OpenAiConfig& cfg, OpenAiDeclaredLanguagesFold& declaration,
    OpenAiProfilesFold& profiles, std::string* http_consent_origin = nullptr,
    const OpenAiProfilePromptContext& prompt_context = {});

// REQ-051 (Symptom C): the pick-or-insert plan for the model combo refill.
// `items` are the freshly fetched model ids with the combo indices they were
// added at (index = the CB_ADDSTRING return); `target` is the combo's current
// text — the saved model at dialog init, or whatever the user typed since.
// Exact, case-sensitive match (model ids are case-sensitive). Result:
//   * target found      -> select that index, no insert
//   * target non-empty,
//     absent            -> insert_target = true; select_index is the index the
//                          appended item WILL occupy (last index + 1, or 0)
//   * target empty      -> {-1, false}: leave the combo unselected (never
//                          fabricate a selection the user never made)
struct OpenAiComboSelection {
    int select_index;    // CB_SETCURSEL target; -1 = leave the combo unselected
    bool insert_target;  // CB_ADDSTRING(target) first, then select select_index
};
OpenAiComboSelection PlanOpenAiComboSelection(
    const std::vector<std::pair<int, std::string>>& items,
    const std::string& target);

// 261226_0001 F8 (v0.10.14 fix unit): the translate/Explain combo item source —
// the union of the saved model history and the last server fetch. History order
// first, server order second, first occurrence wins, entries trimmed, empty
// dropped, at most 256 items. Both combos are editable, so the list is only a
// convenience: a custom deployment name is still typed freely.
std::vector<std::string> BuildOpenAiModelComboItems(
    const std::vector<std::string>& history, const std::vector<std::string>& fetched);

// 261128_0001 (T14 openai-ui-router): the OpenAI temperature control's pure
// form model + the profile/config bridges. Auto (server default) is
// send=false (the request omits "temperature" entirely); Custom is send=true
// with the value clamped into [0,2] by ClampOpenAiClientTemperature on every
// apply. Headless-testable: the dialog proc only reads/writes controls
// around these helpers, so the suite roundtrips profile <-> form without a
// window (profile roundtrip/refill is a stated T14 proof).
struct OpenAiTemperatureForm {
    bool send = false;  // false = Auto (server default): no "temperature" key
    float value = 0.2f; // the Custom value; clamped [0,2] on apply
};
OpenAiTemperatureForm TemperatureFormFromProfile(const OpenAiProfile& profile);
void ApplyTemperatureFormToProfile(OpenAiProfile& profile,
                                   const OpenAiTemperatureForm& form);
OpenAiTemperatureForm TemperatureFormFromConfig(const OpenAiConfig& cfg);
void ApplyTemperatureFormToConfig(OpenAiConfig& cfg,
                                  const OpenAiTemperatureForm& form);
// Parses the value edit: empty / unparseable / non-finite -> the 0.2 default
// (the T13 load-choke posture), otherwise clamped into [0,2].
float ParseOpenAiTemperatureField(std::wstring_view text);
std::wstring FormatOpenAiTemperatureField(float value);

// REQ-051 (Symptom D): clears EXACTLY the five persisted OpenAI settings
// fields — base_url, model, api_key_dpapi, api_key_sha256 (the DPAPI/digest
// pair is wiped TOGETHER so a half-cleared pair can never reach the refuse-
// forever WithUnprotectedKey state), http_consent_given — so a later save
// persists the cleared state. OpenAiConfig carries no engine field, so the
// engine selection is untouched by construction. Pure/side-effect-free apart
// from the referenced struct; unit-tested headlessly.
void ClearOpenAiSettings(OpenAiConfig& cfg);

// 261122_0001 fix-A2 (R1-01; security-reviewer-report-verify §"Minimal correct
// fix" item 1): the credential-scoped library prune both REQ-051 [설정 삭제]
// persist sites need. Erases from `profiles` every entry that carries the
// credential of the block being deleted and returns how many were removed (0 =
// nothing matched; the caller then leaves the library — and its "fold touched"
// record — alone). Identity rule, in that order:
//   * deleted block WITH a key pair: match on the pair, DIGEST FIRST
//     (api_key_sha256 is the stable identity — a re-protect of the same
//     cleartext yields a different DPAPI blob, so a blob-only match would miss
//     the re-saved copy) and on the DPAPI blob second (a half pair whose digest
//     was wiped still identifies its entry);
//   * deleted block WITHOUT a key pair: fall back to the migration
//     synthesizer's identity — base_url ASCII case-insensitive + model
//     case-sensitive, the PlanOpenAiProfileUpsert storage identity — because
//     that is exactly the entry config.cpp synthesizes when the
//     "openai_profiles" key is absent. The fallback only matches a KEYLESS
//     entry: a keyed entry at the same endpoint is a credential the user did
//     not ask to destroy.
// A block with no identity at all (no key, no base_url, no model) matches
// nothing. Pure: no I/O, no DPAPI, no threads. main.cpp consumes the same
// helper from its kDeleted reconcile (the second persist site).
std::size_t EraseOpenAiProfileMatchingKey(std::vector<OpenAiProfile>& profiles,
                                          const OpenAiConfig& deleted);

// REQ-048 P2: emits the production OpenAI-settings item set into `tb` (Begin
// must already have been called with the matching item count). Split out of
// ShowOpenAiSettingsDialog so the unit suite can serialize the exact
// production template and byte-walk it against the Windows DLGTEMPLATE/DLG-
// ITEMTEMPLATE parser contract without entering the modal loop.
void BuildOpenAiTemplate(TemplateBuilder& tb);

// REQ-050 (corrupt-pair recovery): headless integrity check of a persisted
// OpenAiConfig key pair — unprotects the DPAPI blob, re-hashes the cleartext,
// and compares against the persisted api_key_sha256. Returns true only when
// unprotect succeeds AND the digests match; the cleartext buffer is zeroed
// before return and never logged. The dialog proc calls this at WM_INITDIALOG
// and clears both key fields on false (the pre-REQ-050 builds persisted
// SHA-256 of the protect-scrubbed zero buffer, a pair WithUnprotectedKey
// refuses forever). Side-effect free, so the unit suite can drive it directly.
bool OpenAiKeyPairIntegrityOk(const OpenAiConfig& cfg);

// V10F BUG-05 (261122_0002 P1-U3): origin-scoped cleartext-HTTP consent. The
// dialog's ResolveHttpConsent gate (the ONE consent question the Fetch /
// [저장] / IDOK paths share) scopes every YES to the exact origin it was
// granted for, so consent can never be inherited by an edit that points the
// same flag at a different endpoint.
//   * OpenAiHttpConsentScope extracts that scope from a base URL: "host:port"
//     in lowercase, the port default-filled (80 for http), IPv6 hosts kept in
//     [brackets], any userinfo stripped. https / invalid / unparseable URLs
//     scope to "": they never carry http consent, and an empty scope matches
//     no real origin, which keeps the gate on the re-ask side. Pure.
//   * OpenAiHttpConsentCarries decides whether the consent on record carries
//     to `base_url` WITHOUT a prompt: only when a YES is on record AND its
//     recorded scope equals this URL's scope. Pure.
std::string OpenAiHttpConsentScope(std::string_view base_url);
bool OpenAiHttpConsentCarries(std::string_view base_url, bool current_consent,
                              std::string_view consent_origin);

// ---- 261203_0001 SP-3b (architect-report-system-prompt.md §3.5 "OpenAI
// settings window"): the per-profile system-prompt pair (SP-1's
// OpenAiProfile::prompt) on the staged profile form ----
//
// The exact shape of the temperature pair above: a pure form model + profile
// bridges, so the suite roundtrips profile <-> form without a window and the
// dialog proc only reads/writes controls around these helpers. The pair is
// staged with the working library ([저장] upsert / [삭제] erase), never written
// to the config file by the dialog (single-writer: the caller persists the
// folded library through SetOpenAiProfiles + its own SaveToFile).
//
// Form contract (mirrors the temperature row's "the form is the source of
// truth on [저장]"):
//   * WM_INITDIALOG seeds from the entry [저장] would upsert — the identity
//     match of the on-screen block against the working library
//     (SystemPromptFormForActiveBlock); a fresh endpoint seeds Inherit.
//   * a profile pick reseeds from that entry (SystemPromptFormFromProfile).
//   * [저장] writes the form into the upserted entry
//     (ApplySystemPromptFormToProfile). A pre-SP-1 entry reads as Inherit and
//     re-saves without the pair keys, keeping the absent-key migration
//     byte-identical.
//   * 261203_0001 SP-3b round3 (F3-01/F3-02): an Invalid stored prompt (the
//     parser rejected it) is not a radio index and is preserved as a refusal
//     state — the strip NAMES it with the Advanced-tab notice, a no-radio
//     editor read-back keeps it (never folds to Inherit), OK/apply refuses
//     while it is staged, and [저장] therefore never upserts an Inherit that
//     would lift the SaveToFile refusal. Its raw payload is never exposed as
//     editable text. A radio the user clicks is the explicit repair.
SystemPromptScopeState SystemPromptFormFromProfile(const OpenAiProfile& profile);
void ApplySystemPromptFormToProfile(OpenAiProfile& profile,
                                    const SystemPromptScopeState& form);
SystemPromptScopeState SystemPromptFormForActiveBlock(
    const std::vector<OpenAiProfile>& library, const OpenAiConfig& active);

// SP-3b: the runtime strip's control ids (the template's pinned ids stay
// 100..121; these live past them on purpose). Published for the headless suite.
inline constexpr WORD kOpenAiPromptStripBtnId = 130;
inline constexpr WORD kOpenAiPromptStripModeId = 131;

// 261226_0001 D3 (blueprint §6 Tier-3 defect 4): the opened-list width plan
// applied to a live combo (the profile picker AND the unified prompt editor's
// profile-surface preset combo — its single CB_SETDROPPEDWIDTH site stays in
// this TU). Defined in openai_settings_window.cpp.
void ApplyOpenAiProfileDroppedWidth(HWND combo,
                                    const std::vector<std::string>& labels);

// SP-3b: the per-profile prompt EDITOR's dialog ids. Since 261226_0001 D3 the
// profile prompt surface IS the unified SystemPromptDialogProc
// (settings_hub_window.cpp) with an injected profile scope; these ids, the
// geometry constants and the visibility table stay the pinned contract of that
// surface (the pinned OpenAI template ids stay 100..121, the SP-3a editor's
// stay 5000+). Published so the headless suite drives the real controls by id.
//
// 261229 W3 (CEO decision: ONE window only): the profile editor is a single
// editing surface. The 2-tab strip (kIdSpTab) and the Tab-1 status panels
// (effective / built-in / preset-inspect rows and the inherit-hint paragraph)
// left the template, together with the preset action hint and the provenance
// line (the Keep set is: summary row, mode selector, text label + counter,
// placeholder hint, one mode-hint line, edit, warning line, preset selector
// row, status row, OK/Cancel). The retired ids keep their values so the
// headless suite can assert their absence; the template never creates them.
enum : WORD {
    kIdSpTab = 6099, // 261229 W3 retired: no tab strip (single editing window)
    kIdSpModeLabel = 6100,
    kIdSpModeCombo,
    kIdSpModeHint,
    kIdSpSummary,
    kIdSpTextLabel,
    kIdSpEdit,
    kIdSpCounter,
    kIdSpHint,
    kIdSpWarning,
    kIdSpStatus,
    kIdSpOk,
    kIdSpCancel,
    kIdSpBuiltinLabel, // 261229 W3 retired: Tab-1 built-in panel label
    kIdSpBuiltinPanel, // 261229 W3 retired: Tab-1 built-in panel
    kIdSpEffectiveLabel, // 261229 W3 retired: Tab-1 effective panel label
    kIdSpEffectivePanel, // 261229 W3 retired: Tab-1 effective panel
    kIdSpDraftMarker,
    kIdSpInheritHint, // 261229 W3 retired: Tab-1 inheritance chain paragraph
    kIdSpPresetLabel,
    kIdSpPresetCombo,
    kIdSpPresetLoad,
    kIdSpPresetSave,
    kIdSpPresetClear,
    kIdSpPresetActionHint, // 261229 W3 retired: second hint line
    kIdSpPresetProvenance, // 261229 W3 retired: extra status line
    kIdSpPresetInspectLabel, // 261229 W3 retired: Tab-1 preset inspect label
    kIdSpPresetInspect, // 261229 W3 retired: Tab-1 preset inspect panel
    kIdSpLoadDefault, // 261229 W3: [Load default] fills the built-in prompt (Custom)
    kIdSpEditorItemCount = 19,
};
inline constexpr short kSpEditorWidthDlu = 432;
// 261229 W3: the single-surface budget (was 375): the tab strip and the Tab-1
// rows are gone, the edit grew 132 -> 160 DLU, and the dialog is 35 DLU shorter
// (the template builder static_asserts the derivation).
inline constexpr short kSpEditorHeightDlu = 340;

// 261229 W3: the single-surface child-visibility truth. Every live template
// control is shown (the template carries WS_VISIBLE on all 19 items); the
// retired tab strip, Tab-1 panels and paragraph ids are never created, so this
// predicate is false for them.
inline constexpr bool SpEditorChildVisible(WORD id) {
    switch (id) {
    case kIdSpSummary:
    case kIdSpDraftMarker:
    case kIdSpModeLabel:
    case kIdSpModeCombo:
    case kIdSpModeHint:
    case kIdSpPresetLabel:
    case kIdSpPresetCombo:
    case kIdSpLoadDefault:
    case kIdSpPresetLoad:
    case kIdSpPresetSave:
    case kIdSpPresetClear:
    case kIdSpTextLabel:
    case kIdSpCounter:
    case kIdSpHint:
    case kIdSpEdit:
    case kIdSpWarning:
    case kIdSpStatus:
    case kIdSpOk:
    case kIdSpCancel:
        return true;
    default:
        return false;
    }
}

// SP-3b/S5: the per-profile prompt editor (native controls).
// Modal in production: [확인] writes the edited state to `out_state` and
// returns true, [취소]/close returns false and leaves `out_state` untouched.
// The 4000 UTF-16-unit cap, the four explicit modes (Inherit / Custom / Empty
// / Builtin) and the over-cap refusal semantics are the SP-3a editor's exactly
// (SystemPromptStateFromText / NormalizeSystemPromptUiState).
// 261203_0001 SP-3b round3 (F3-01): while the seeded state is Invalid and the
// user has selected no mode, [확인] REFUSES (the dialog stays open with the
// Invalid notice) exactly like the over-cap gate — one OK click can never
// launder Invalid into Inherit or lift the config's SaveToFile refusal. An
// explicit mode selection (Inherit / Custom / Empty / Builtin) repairs the
// state and then applies normally.
bool ShowOpenAiProfilePromptEditor(HWND parent, const std::wstring& title,
                                   const SystemPromptScopeState& seed,
                                   SystemPromptScopeState& out_state,
                                   const OpenAiProfilePromptContext& context = {});

// SP-3b headless seams (the CreateSystemPromptEditorForTest posture): the
// editor created modeless and hidden for message-only inspection — no owner
// activation, no ShowWindow/SetForegroundWindow. Apply writes through
// `out_state`/`out_applied` and posts kOpenAiMsgPromptApplied to `parent`
// (the main dialog refreshes its strip from it). Close destroys the window.
inline constexpr UINT kOpenAiMsgPromptApplied = WM_APP + 0x21;
HWND CreateOpenAiProfilePromptEditorForTest(const std::wstring& title,
                                            const SystemPromptScopeState& seed,
                                            SystemPromptScopeState* out_state,
                                            bool* out_applied,
                                            HWND parent = nullptr,
                                            const OpenAiProfilePromptContext& context = {});
void CloseOpenAiProfilePromptEditorForTest();

// SP-3b headless seam for the OpenAI settings dialog itself: the production
// template + dialog proc created modeless and hidden (the modal
// DialogBoxIndirectParamW loop would block a headless runner). The state lives
// until Close, so tests may drive the staged profile row ([저장]/[삭제]/pick)
// through the real message handlers. NEVER drive [설정 삭제] or anything that
// persists from tests — that button performs config file I/O by design.
HWND CreateOpenAiSettingsDialogForTest(HWND parent, OpenAiConfig& cfg,
                                       OpenAiDeclaredLanguagesFold& declaration,
                                       OpenAiProfilesFold& profiles,
                                       std::string* http_consent_origin = nullptr,
                                       const OpenAiProfilePromptContext& prompt_context = {});
void CloseOpenAiSettingsDialogForTest();

// SP-3b: the [프로필 삭제] confirmation seam (the HubActions precedent). The
// dialog proc calls through this hook so a headless run can auto-answer
// without a visible MessageBox (which would both block the runner and violate
// the zero-screen-intrusion rule). nullptr (the default) restores the
// production MB_YESNO question verbatim.
using OpenAiConfirmFn = bool (*)(HWND owner);
void SetOpenAiConfirmFnForTest(OpenAiConfirmFn fn);

} // namespace emebalachat
