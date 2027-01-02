// V10F UX-2 (261122_0002 P3-C3): the settings hub prompt editor.
// 270101 W1R Wave E1-H (option B): this TU is the VERBATIM home of the
// system-prompt editor region that used to live at settings_hub_window.cpp
// lines 5688-9472 (SP-3a hub scope editor, truth/summary renderer, preset
// bank verbs, smooth scroll, the D3 injected profile-scope surface and the
// public editor entry points). Nothing is redesigned here: same dialog proc,
// control ids, template bytes, DLU geometry, Invalid/Empty/Inherit semantics
// and Shutdown ordering. The hub SHELL (settings_hub_window.cpp) keeps the
// plan, chrome, tab strip, WndProc, apply path and entry points; the two TUs
// share only what settings_hub_internal.hpp declares.

#include "settings_hub_window.hpp"
#include "settings_hub_internal.hpp"

#include "unicode_utils.hpp"  // 270102 E4-A: canonical Emebala_common header // ToUtf8 / ToUtf16
#include "../openai_compatible_client.hpp" // 261230 reference: BuildOpenAiSystemPrompt
#include "theme.hpp" // ui::GetActiveTheme / ThemeTokens (prompt paper/ink bake)
#include "dpi.hpp" // ui::WindowDpi / ScaleDipsToPixels (prompt layout DIP->px)
#include "anim_scheduler.hpp" // 261227 3B: prompt-editor smooth scroll spring
#include "window_chrome.hpp" // 261128_0001: shared fail-soft dark dialog chrome
#include "dialog_chrome_kit.hpp" // 261229_0002 W8: the Wave-4 painters on the
                   // prompt editors (preset row + footer buttons)
#include "settings_hub_chrome.hpp" // 261129_0200: ui::hubchrome::HubChromeRadius
#include "system_prompt_editor_core.hpp" // 261205_0002 S4 (G2): the shared
                   // effective-prompt view model (winner/mode/text truth).

#include <cmath>   // 261227 3B: std::lround for the smooth-scroll spring position
#include <cstdio>  // std::snprintf / std::swprintf
#include <cstdlib> // strtod / strtol (C locale is the process default)
#include <cwchar>  // std::swprintf
#include <richedit.h> // 261229 W7: CHARFORMAT2W + EM_SETBKGNDCOLOR for the
                      // prompt-edit paper/ink bake (ApplyPromptEditTheme)
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include <commctrl.h>

#pragma comment(lib, "comctl32.lib") // SetWindowSubclass on the prompt controls

namespace emebalachat {
// ---- 261203_0001 SP-3a: system-prompt editor -------------------------------

SystemPromptScopeState GetSystemPromptScope(const AppConfig& config,
                                            SystemPromptScope scope) {
    switch (scope) {
    case SystemPromptScope::kOpenAi: return config.openai_prompt;
    case SystemPromptScope::kLocal: return config.local_prompt;
    case SystemPromptScope::kUserGguf: return config.user_gguf_prompt;
    case SystemPromptScope::kCommon:
    default: return config.common_system_prompt;
    }
}

SystemPromptEditorDraft MakeSystemPromptEditorDraft(const AppConfig& config) {
    SystemPromptEditorDraft draft;
    for (std::size_t i = 0; i < draft.scope.size(); ++i) {
        draft.scope[i] = NormalizeSystemPromptUiState(
            GetSystemPromptScope(config, static_cast<SystemPromptScope>(i)));
    }
    return draft;
}

StringId SystemPromptScopeCaptionId(SystemPromptScope scope) {
    return scope == SystemPromptScope::kOpenAi ? StringId::SystemPromptScopeOpenAi
           : scope == SystemPromptScope::kLocal ? StringId::SystemPromptScopeLocal
           : scope == SystemPromptScope::kUserGguf ? StringId::SystemPromptScopeUserGguf
                                                  : StringId::SystemPromptScopeCommon;
}

std::wstring SystemPromptScopeLabel(SystemPromptScope scope) {
    return I18n::Get(SystemPromptScopeCaptionId(scope));
}

SystemPromptScopeState NormalizeSystemPromptUiState(const SystemPromptScopeState& input) {
    SystemPromptScopeState out;
    out.mode = input.mode;
    out.touched = input.touched;
    if (out.mode == SystemPromptMode::Custom ||
        out.mode == SystemPromptMode::Empty) {
        out.text = input.text;
    }
    if (out.mode == SystemPromptMode::Empty) out.text.clear();
    if (out.mode != SystemPromptMode::Custom && out.mode != SystemPromptMode::Empty) {
        out.text.clear();
    }
    return out;
}

SystemPromptScopeState SystemPromptStateFromText(std::string_view text,
                                                std::size_t utf16_length,
                                                SystemPromptMode mode) {
    SystemPromptScopeState out;
    out.mode = mode;
    out.touched = true;
    if (mode == SystemPromptMode::Custom && !text.empty()) out.text = text;
    if (mode == SystemPromptMode::Empty || (mode == SystemPromptMode::Custom && text.empty())) {
        out.mode = SystemPromptMode::Empty;
    }
    if (utf16_length > kSystemPromptUiCharCap) out.mode = SystemPromptMode::Inherit;
    return out;
}

// 261203_0001 SP-3a designer F1 (sp-ui-r1): the UNFOLDED read-back builder.
// The choke above canonicalizes a COMMITTED state (Custom+"" -> Empty, over-cap
// -> Inherit); the editor's typing/radio path must not canonicalize before the
// explicit apply or a first-time Custom click lands on the folded Empty with
// the edit greyed out (the SP-3b contrast probe: its radio path never folds).
// Custom keeps the payload verbatim (over-cap included - the apply gate is the
// refusal point); every other mode drops a stale payload, as the choke does.
SystemPromptScopeState SystemPromptStateFromUiText(std::string_view text,
                                                   SystemPromptMode mode) {
    SystemPromptScopeState out;
    out.mode = mode;
    out.touched = true;
    if (mode == SystemPromptMode::Custom) out.text = text;
    return out;
}

// 261203_0001 SP-3a designer F2 (sp-ui-r1): the 4000 UI cap counts UTF-16 code
// units (wchar_t units, what EM_SETLIMITTEXT and the live counter count), NOT
// UTF-8 bytes - a full Korean prompt at the cap is 12000 bytes and must still
// apply. One choke point so the gate, the counter and the load notice cannot
// drift back to byte counting.
std::size_t SystemPromptUtf16Units(std::string_view utf8) {
    return ToUtf16(utf8).size();
}

bool SystemPromptStatesEqual(const SystemPromptScopeState& a,
                             const SystemPromptScopeState& b) {
    return a.mode == b.mode && a.text == b.text;
}

bool SystemPromptDraftsEqual(const SystemPromptEditorDraft& a,
                             const SystemPromptEditorDraft& b) {
    for (std::size_t i = 0; i < a.scope.size(); ++i) {
        if (!SystemPromptStatesEqual(a.scope[i], b.scope[i])) return false;
    }
    return true;
}

void ApplySystemPromptDraft(AppConfig& config, const SystemPromptEditorDraft& draft) {
    for (std::size_t i = 0; i < draft.scope.size(); ++i) {
        const SystemPromptScopeState state =
            NormalizeSystemPromptUiState(draft.scope[i]);
        switch (static_cast<SystemPromptScope>(i)) {
        case SystemPromptScope::kOpenAi: config.SetOpenAiSystemPrompt(state); break;
        case SystemPromptScope::kLocal: config.SetLocalSystemPrompt(state); break;
        case SystemPromptScope::kUserGguf: config.SetUserGgufSystemPrompt(state); break;
        case SystemPromptScope::kCommon:
        default: config.SetCommonSystemPrompt(state); break;
        }
    }
}

std::wstring SystemPromptLoadTruncationText(const AppConfig& config,
                                            const SystemPromptEditorDraft& draft) {
    const SystemPromptEditorDraft seed = MakeSystemPromptEditorDraft(config);
    bool truncated = false;
    for (std::size_t i = 0; i < draft.scope.size(); ++i) {
        const auto& saved = seed.scope[i];
        if (saved.mode == SystemPromptMode::Custom &&
            SystemPromptUtf16Units(saved.text) > kSystemPromptUiCharCap) {
            truncated = true;
        }
    }
    return truncated ? I18n::Get(StringId::SystemPromptLoadTruncated) : std::wstring();
}

// ---- 261205_0002 S4 (Option A hub prompt editor v2): core-backed truth -----
// Every panel/status string below is built from
// system_prompt_editor_core::BuildView EXACT outputs (winner/mode/rendered
// text/built-in text/separate user instruction) — this unit never re-walks
// the precedence chain itself (the G2 fix: the winner is profile-aware).

namespace spcore = emebalachat::system_prompt_editor_core;

namespace {

// The active-profile identity rule of main.cpp ActiveOpenAiProfilePrompt: the
// active "openai" block is the mirror of a PASSIVE profile record, matched by
// storage identity (base_url ASCII case-insensitive, model case-sensitive);
// an empty identity never matches, so a cleared/deleted block cannot
// resurrect a profile's prompt. Unmatched -> an Inherit placeholder, which
// the core treats exactly like "no profile".
spcore::ProfileInput PromptActiveProfile(const AppConfig& config) {
    spcore::ProfileInput out;
    if (config.openai.base_url.empty() && config.openai.model.empty()) return out;
    const std::size_t index =
        PlanOpenAiProfileUpsert(config.openai_profiles, config.openai);
    if (index < config.openai_profiles.size()) {
        out.prompt = config.openai_profiles[index].prompt;
        out.name = config.openai_profiles[index].name;
    }
    return out;
}

// 261230 (COMMON IGNORES ACTIVE ENGINE): Common is route-dependent — the core
// View carries BOTH route terminals (View::openai_branch / View::local_branch).
// The hub renders the ACTIVE engine's route: openai -> the OpenAI route view
// (active profile > openai global > common > built-in text); every other token
// (local / user_gguf / auto / google) -> the local-root view, which has no
// built-in system prompt. The same rule feeds the preview, the provenance
// line and the compact summary so the surface never contradicts itself.
SystemPromptScope HubPromptRouteScope(SystemPromptScope scope,
                                      std::string_view active_engine_token) {
    return scope == SystemPromptScope::kCommon && active_engine_token == "openai"
               ? SystemPromptScope::kOpenAi
               : scope;
}

spcore::ViewInput PromptCoreInput(const AppConfig& config, SystemPromptScope scope,
                                  const spcore::ProfileInput* profile) {
    spcore::ViewInput in;
    in.scope = scope == SystemPromptScope::kOpenAi ? spcore::Scope::OpenAi
               : scope == SystemPromptScope::kLocal ? spcore::Scope::Local
               : scope == SystemPromptScope::kUserGguf ? spcore::Scope::UserGguf
                                                       : spcore::Scope::Common;
    in.common = config.common_system_prompt;
    in.openai = config.openai_prompt;
    in.local = config.local_prompt;
    in.user_gguf = config.user_gguf_prompt;
    in.explain = config.explain_system_prompt;
    in.active_profile = profile;
    in.source_lang = config.type_source_language;
    in.target_lang = config.type_target_language;
    // template_ref default {} = the shipped default chat template (the core
    // passes it to BuildPrompt; this unit never hardcodes a template id).
    return in;
}

std::wstring PromptWinnerLabel(const spcore::View& view) {
    switch (view.winner) {
    case spcore::Winner::Common: return I18n::Get(StringId::SystemPromptScopeCommon);
    case spcore::Winner::OpenAi: return I18n::Get(StringId::SystemPromptScopeOpenAi);
    case spcore::Winner::Local: return I18n::Get(StringId::SystemPromptScopeLocal);
    case spcore::Winner::UserGguf: return I18n::Get(StringId::SystemPromptScopeUserGguf);
    case spcore::Winner::Explain: return I18n::Get(StringId::PromptFamilyExplain);
    case spcore::Winner::Builtin: return I18n::Get(StringId::SystemPromptModeBuiltin);
    // 261230: a Builtin winner that resolves to NO system prompt (Common /
    // Local / User-GGUF have no built-in system prompt) names that truth
    // instead of claiming the OpenAI built-in default.
    case spcore::Winner::BuiltinNoSystem:
        return I18n::Get(StringId::SystemPromptNoSystemShort);
    case spcore::Winner::Invalid: return I18n::Get(StringId::SystemPromptInvalidShort);
    case spcore::Winner::NotApplicable:
        return I18n::Get(StringId::SystemPromptGoogleNotApplicable);
    case spcore::Winner::Profile:
    default: {
        std::wstring name = ToUtf16(view.winner_name);
        if (name.empty()) name = I18n::Get(StringId::SystemPromptScopeOpenAi);
        return settings_hub::PromptReplaceTokenOnce(
            I18n::Get(StringId::SystemPromptWinnerProfile), L"{n}", name);
    }
    }
}

std::wstring PromptModeLabel(SystemPromptMode mode) {
    switch (mode) {
    case SystemPromptMode::Custom: return I18n::Get(StringId::SystemPromptModeCustom);
    case SystemPromptMode::Empty: return I18n::Get(StringId::SystemPromptModeEmpty);
    case SystemPromptMode::Builtin: return I18n::Get(StringId::SystemPromptModeBuiltin);
    case SystemPromptMode::Invalid: return I18n::Get(StringId::SystemPromptInvalidShort);
    case SystemPromptMode::Inherit:
    default: return I18n::Get(StringId::SystemPromptModeInherit);
    }
}

} // namespace

std::wstring SystemPromptSavedStatusLine(const AppConfig& config) {
    const spcore::ProfileInput profile = PromptActiveProfile(config);
    spcore::ViewInput in = PromptCoreInput(config, SystemPromptScope::kOpenAi, &profile);
    const spcore::View openai = spcore::BuildView(in);
    in = PromptCoreInput(config, SystemPromptScope::kLocal, &profile);
    const spcore::View local = spcore::BuildView(in);
    const std::wstring openai_leg = PromptWinnerLabel(openai);
    const std::wstring local_leg =
        local.effective_includes_system ? PromptWinnerLabel(local)
                                        : I18n::Get(StringId::SystemPromptNoSystemShort);
    return settings_hub::PromptReplaceTokenOnce(
        I18n::Get(StringId::SystemPromptStatusSummary), L"{s}",
        openai_leg + L" · " + local_leg);
}

std::wstring SystemPromptCompactSummaryLine(const AppConfig& config,
                                            SystemPromptScope scope,
                                            std::string_view active_engine_token) {
    if (scope < SystemPromptScope::kCommon || scope >= SystemPromptScope::kCount) {
        return {};
    }
    const spcore::ProfileInput profile = PromptActiveProfile(config);
    const spcore::View view = spcore::BuildView(
        PromptCoreInput(config, HubPromptRouteScope(scope, active_engine_token), &profile));
    std::wstring out = settings_hub::PromptReplaceTokenOnce(
        I18n::Get(StringId::SystemPromptEffective), L"{s}", PromptWinnerLabel(view));
    out += L" · ";
    out += PromptModeLabel(view.mode);
    out += L" · ";
    out += settings_hub::ComposePairSummary(config.type_source_language,
                                            config.type_target_language);
    if (active_engine_token == "google") {
        out += L" · ";
        out += I18n::Get(StringId::SystemPromptGoogleNotApplicable);
    }
    return out;
}

std::wstring SystemPromptPresetProvenanceText(const AppConfig& config,
                                              const SystemPromptEditorDraft& draft,
                                              SystemPromptScope scope,
                                              int load_origin_slot) {
    const std::size_t index = static_cast<std::size_t>(scope);
    if (index >= draft.scope.size()) {
        return I18n::Get(StringId::SystemPromptPresetProvenanceNone);
    }
    std::string text;
    if (draft.scope[index].mode == SystemPromptMode::Custom) text = draft.scope[index].text;
    if (load_origin_slot >= 0 &&
        load_origin_slot < static_cast<int>(config.system_prompt_presets.size()) &&
        !config.system_prompt_presets[static_cast<std::size_t>(load_origin_slot)].invalid &&
        config.system_prompt_presets[static_cast<std::size_t>(load_origin_slot)].text == text) {
        return settings_hub::PromptReplaceTokenOnce(
            I18n::Get(StringId::SystemPromptPresetLoadedFrom), L"{n}",
            std::to_wstring(load_origin_slot + 1));
    }
    for (std::size_t i = 0; i < config.system_prompt_presets.size(); ++i) {
        const SystemPromptPresetEntry& entry = config.system_prompt_presets[i];
        if (entry.invalid || entry.text.empty()) continue;
        if (entry.text == text) {
            return settings_hub::PromptReplaceTokenOnce(
                I18n::Get(StringId::SystemPromptPresetLoadedFrom), L"{n}",
                std::to_wstring(i + 1));
        }
    }
    if (load_origin_slot >= 0 &&
        load_origin_slot < static_cast<int>(config.system_prompt_presets.size())) {
        return settings_hub::PromptReplaceTokenOnce(
            I18n::Get(StringId::SystemPromptPresetModifiedFrom), L"{n}",
            std::to_wstring(load_origin_slot + 1));
    }
    return I18n::Get(StringId::SystemPromptPresetProvenanceNone);
}

namespace {

using settings_hub::PromptReplaceTokenOnce;
using settings_hub::PromptSetCtrlEnabled;
using settings_hub::PromptSetEditLocked; // 261229_0002 W8: the edit lock idiom
using settings_hub::PromptSetCtrlText;

// 261226_0001 D3 (blueprint §6 Tier-3 defect 4): ONE system-prompt editor.
// The hub opens it on the four AppConfig scopes; the OpenAI settings dialog
// opens the SAME dialog proc on ONE injected per-profile scope (its
// SystemPromptScopeState rides scope slot 0 and the profile name comes from
// the injected resolver). Both surfaces share the state machine, the preset
// bank verbs, the 4000-unit apply gate and the Invalid-repair flow; a handful
// of surface-pinned renderings stay branched. 261229 W3: BOTH templates are
// ONE editing surface (no tab strip, no Tab-1 truth panels); each surface's
// [Load default] fills the current scope's built-in prompt as Custom text.
struct PromptDialogState {
    // ---- surface ----
    bool profile = false; // true: injected profile scope; false: hub 4-scope editor
    // ---- config / actions ----
    AppConfig* config = nullptr;
    std::unique_ptr<AppConfig> owned_config; // profile only: empty stand-in bank
    SystemPromptEditorActions actions;
    // ---- profile surface only ----
    SystemPromptScopeState* out_state = nullptr;
    bool* out_applied = nullptr;
    HWND parent = nullptr;
    bool modeless = true;
    std::string profile_name;
    std::function<std::string()> resolve_profile_name;
    std::function<void(bool)> fold_notice_sink;
    // ---- shared ----
    SystemPromptEditorDraft seed;
    SystemPromptEditorDraft draft;
    SystemPromptScope scope = SystemPromptScope::kCommon;
    enum class Family { Translation, Explain } family = Family::Translation;
    SystemPromptScopeState explain_seed;
    SystemPromptScopeState explain_draft;
    int explain_preset_origin = -1;
    int scroll_top = 0;
    HWND hwnd = nullptr;
    bool syncing = false;
    // 261230: the edit box currently shows dialog-authored dim text (the
    // PromptEmptyNotice line, plus the scope's built-in reference below it)
    // instead of content. The read-backs treat that text as an empty box
    // (never as prompt text) and the WM_CTLCOLOR answer paints it text_dim.
    bool edit_empty_notice = false;
    int selected_preset_slot = 0;
    bool applied_clean = false;
    std::string model_display;
    std::string openai_model_display;
    std::string user_gguf_model_display;
    BuiltinModelIdentity local_model_identity;
    bool has_local_model_identity = false;
    // 261205_0002 S7: the remembered preset Load origin per scope (0-based
    // slot, -1 = none) for the "Modified from preset N" provenance arm.
    int preset_origin[static_cast<std::size_t>(SystemPromptScope::kCount)] = {
        -1, -1, -1, -1};
};

PromptDialogState g_prompt;         // the hub editor's single instance
PromptDialogState g_profile_prompt; // the OpenAI profile editor's single instance
bool g_prompt_chrome_guard = false;

struct PromptRestyleGuard {
    bool& flag;
    bool previous;
    explicit PromptRestyleGuard(bool& f) : flag(f), previous(f) { flag = true; }
    ~PromptRestyleGuard() { flag = previous; }
    PromptRestyleGuard(const PromptRestyleGuard&) = delete;
    PromptRestyleGuard& operator=(const PromptRestyleGuard&) = delete;
};

// The per-surface control id set. The hub template and the profile template
// keep their own pinned ids (kIdPrompt* 5000+ / kIdSp* 6099+); the unified
// code addresses controls only through these tables.
struct PromptControlIds {
    WORD tab;
    WORD scope_label, scope, model_line;
    WORD summary, draft_marker;
    WORD mode_label, mode_combo, mode_hint;
    WORD preset_label, preset_combo, preset_load, preset_save, preset_clear;
    WORD preset_load_default;
    WORD preset_hint, preset_provenance;
    WORD provenance, route_line, unlock;
    WORD text_label, counter, hint, edit, warning;
    WORD effective_label, effective, builtin_label, builtin_panel;
    WORD inspect_label, inspect, inherit_hint;
    WORD status, accept, cancel;
};

// 261229 W3: the hub surface is ONE editing page too (no tab strip, no Tab-1
// truth panels), so both tables zero the retired slots and carry their own
// [Load default] button.
constexpr PromptControlIds kHubPromptControls{
    0, // tab: 261229 W3 retired tab strip
    kIdPromptScopeLabel, kIdPromptScope, kIdPromptModelLine,
    kIdPromptSummary, kIdPromptDraftMarker,
    kIdPromptModeLabel, kIdPromptModeCombo, kIdPromptModeHint,
    kIdPromptPresetLabel, kIdPromptPresetCombo, kIdPromptPresetLoad,
    kIdPromptPresetSave, kIdPromptPresetClear,
    kIdPromptLoadDefault,
    kIdPromptPresetActionHint, kIdPromptPresetProvenance,
    kIdPromptProvenance, kIdPromptRouteLine, kIdPromptEditAsCustom,
    kIdPromptTextLabel, kIdPromptCounter, kIdPromptHint, kIdPromptEdit,
    kIdPromptWarning,
    0, 0, 0, 0, // effective_label, effective, builtin_label, builtin_panel retired
    0, 0, 0, // inspect_label, inspect, inherit_hint retired
    kIdPromptStatus, kIdPromptApply, kIdPromptCancel};

// 261229 W3: the single-surface profile editor (no tab strip, no Tab-1
// status panels, no preset action hint / provenance line). The 0 entries are
// the controls the profile template no longer creates; the shared render code
// skips every zero slot.
constexpr PromptControlIds kProfilePromptControls{
    0, // tab: 261229 W3 retired tab strip
    0, 0, 0,
    kIdSpSummary, kIdSpDraftMarker,
    kIdSpModeLabel, kIdSpModeCombo, kIdSpModeHint,
    kIdSpPresetLabel, kIdSpPresetCombo, kIdSpPresetLoad,
    kIdSpPresetSave, kIdSpPresetClear,
    kIdSpLoadDefault,
    0, 0, // preset_hint, preset_provenance: retired on the profile surface
    0, 0, 0, // provenance/route/unlock: hub-only applied-first controls
    kIdSpTextLabel, kIdSpCounter, kIdSpHint, kIdSpEdit,
    kIdSpWarning,
    0, 0, 0, 0, // effective_label, effective, builtin_label, builtin_panel retired
    0, 0, 0, // inspect_label, inspect, inherit_hint retired
    kIdSpStatus, kIdSpOk, kIdSpCancel};

const PromptControlIds& PromptIds(const PromptDialogState& st) {
    return st.profile ? kProfilePromptControls : kHubPromptControls;
}

std::size_t PromptScopeIndex(const PromptDialogState& st) {
    return st.profile ? 0 : static_cast<std::size_t>(st.scope);
}

COLORREF PromptGdiColor(UINT32 rgb);
spcore::View PromptProfileView(const PromptDialogState& st);
std::string PromptProfileName(const PromptDialogState& st); // 261230: PromptPreviewView
void PromptRefresh(HWND dlg);
void PromptReadCurrent(HWND dlg);
std::string PromptActiveEngineToken(HWND dlg);
// 261230: the same active-engine lookup from the state alone (no HWND), so the
// const view builders can route Common through the active engine.
std::string PromptEngineTokenFor(const PromptDialogState& st);
bool PromptPersistConfig(HWND dlg, bool changed);
// 261229 W7: the prompt edit's dark paper/ink pair (defined next to
// PromptDarkBrushes below; declared here because PromptLayout and the dialog
// proc both re-assert it before their first paint).
void EnsurePromptDarkBrushes();
void ApplyPromptEditTheme(HWND dlg);

PromptDialogState& PromptState(HWND dlg) {
    auto* st = reinterpret_cast<PromptDialogState*>(::GetWindowLongPtrW(dlg, GWLP_USERDATA));
    return st != nullptr ? *st : g_prompt;
}

bool PromptIsExplain(const PromptDialogState& st) {
    return !st.profile && st.family == PromptDialogState::Family::Explain;
}

// 270101 W1R-EXPLAIN2: Explain has exactly TWO wire states. AppConfig stores
// one string ("" = built-in, non-empty = custom), with no precedence layer, so
// the four translation modes were a lie on this surface: the old bar offered
// Inherit and Empty and the apply path silently rewrote both to Builtin. These
// three helpers are the single mapping the painters, the click handler and the
// apply path share.
constexpr StringId kPromptExplainModeIds[2] = {StringId::SystemPromptModeBuiltin,
                                               StringId::SystemPromptModeCustom};
inline int PromptExplainModeIndex(SystemPromptMode mode) {
    return mode == SystemPromptMode::Custom ? 1 : 0;
}
inline SystemPromptMode PromptExplainModeAt(int index) {
    return index == 1 ? SystemPromptMode::Custom : SystemPromptMode::Builtin;
}
// The one fold: Custom keeps its text (an empty Custom is the built-in state on
// the wire), every other mode becomes Builtin with no payload.
void PromptFoldExplainDraft(SystemPromptScopeState& state) {
    if (state.mode == SystemPromptMode::Custom && !state.text.empty()) return;
    state.mode = SystemPromptMode::Builtin;
    state.text.clear();
}

SystemPromptScopeState& PromptCurrentState(PromptDialogState& st) {
    return PromptIsExplain(st) ? st.explain_draft
                               : st.draft.scope[PromptScopeIndex(st)];
}

const SystemPromptScopeState& PromptCurrentState(const PromptDialogState& st) {
    return PromptIsExplain(st) ? st.explain_draft
                               : st.draft.scope[PromptScopeIndex(st)];
}

SystemPromptScopeState PromptSavedState(const PromptDialogState& st) {
    if (PromptIsExplain(st)) return st.explain_seed;
    return st.seed.scope[PromptScopeIndex(st)];
}

spcore::View PromptCurrentView(const PromptDialogState& st) {
    if (PromptIsExplain(st)) {
        spcore::ViewInput in = PromptCoreInput(*st.config, SystemPromptScope::kCommon, nullptr);
        in.scope = spcore::Scope::Explain;
        in.explain = st.config->explain_system_prompt;
        in.draft_present = true;
        in.draft = st.explain_draft;
        return spcore::BuildView(in);
    }
    if (st.profile) return PromptProfileView(st);
    const spcore::ProfileInput profile = PromptActiveProfile(*st.config);
    // 261230 (COMMON IGNORES ACTIVE ENGINE): Common resolves through the ACTIVE
    // engine's route, so the preview/provenance name what that route really
    // sends (openai -> the OpenAI route view; otherwise the local-root view).
    spcore::ViewInput in = PromptCoreInput(
        *st.config, HubPromptRouteScope(st.scope, PromptEngineTokenFor(st)), &profile);
    in.draft_present = true;
    in.draft = st.draft.scope[PromptScopeIndex(st)];
    return spcore::BuildView(in);
}

// 261230 (PROFILE SURFACE PARITY): the view behind the edit box. The hub uses
// PromptCurrentView (the saved resolution chain plus the draft marker); the
// profile surface's own scope IS the draft (its slot is what the box edits), so
// the SAME core view is built with the draft in the profile slot. The seed-based
// PromptProfileView stays the summary line's saved truth.
spcore::View PromptPreviewView(const PromptDialogState& st) {
    if (!st.profile) return PromptCurrentView(st);
    spcore::ProfileInput profile;
    profile.prompt = st.draft.scope[0];
    profile.name = PromptProfileName(st);
    spcore::ViewInput input =
        PromptCoreInput(*st.config, SystemPromptScope::kOpenAi, &profile);
    input.draft_present = true;
    input.draft = st.draft.scope[0];
    return spcore::BuildView(input);
}

bool PromptHasUnsaved(const PromptDialogState& st) {
    if (st.profile) return !SystemPromptStatesEqual(st.draft.scope[0], st.seed.scope[0]);
    if (!SystemPromptDraftsEqual(st.draft, st.seed)) return true;
    return st.explain_draft.mode != st.explain_seed.mode ||
           (st.explain_draft.mode == SystemPromptMode::Custom &&
            st.explain_draft.text != st.explain_seed.text);
}

PromptDialogState::Family PromptOtherFamily(PromptDialogState::Family family) {
    return family == PromptDialogState::Family::Translation
        ? PromptDialogState::Family::Explain : PromptDialogState::Family::Translation;
}

// 261227 3B: defined next to PromptScrollProc; declared here so the family
// switch can stop an in-flight scroll spring before the range changes.
void PromptScrollAnimStop(HWND hwnd);

void PromptSwitchFamily(HWND dlg, PromptDialogState::Family family) {
    PromptDialogState& st = PromptState(dlg);
    if (st.family == family) return;
    if (HWND scroll = ::GetDlgItem(dlg, kIdPromptScroll)) {
        PromptScrollAnimStop(scroll);
    }
    PromptReadCurrent(dlg);
    st.family = family;
    PromptRefresh(dlg);
}

void PromptReadCurrent(HWND dlg);

void PromptPaintText(HDC dc, const RECT& rc, const std::wstring& text, COLORREF color,
                     int height_dip, bool mono = false, bool bold = false,
                     UINT format = DT_LEFT | DT_WORDBREAK) {
    if (text.empty() || rc.right <= rc.left || rc.bottom <= rc.top) return;
    HFONT font = ::CreateFontW(-height_dip, 0, 0, 0, bold ? FW_SEMIBOLD : FW_NORMAL,
        FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
        CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_MODERN,
        mono ? L"Consolas" : L"Segoe UI");
    if (font == nullptr) return;
    HFONT old = static_cast<HFONT>(::SelectObject(dc, font));
    ::SetBkMode(dc, TRANSPARENT);
    ::SetTextColor(dc, color);
    RECT draw = rc;
    ::DrawTextW(dc, text.c_str(), -1, &draw, format | DT_NOPREFIX);
    ::SelectObject(dc, old);
    ::DeleteObject(font);
}

// 261227 P0-05: border_inner is an ALPHA token (0xFFFFFF at 0.06..0.08) - GDI
// has no alpha, so feeding it raw to CreatePen drew solid white boxes. Every
// card border composites it over the surface the card actually sits on first.
COLORREF PromptInnerBorder(UINT32 surface_rgb) {
    const auto& t = ui::GetActiveTheme();
    return PromptGdiColor(
        ui::BlendOver(t.border_inner, t.border_inner_alpha, surface_rgb));
}

void PromptPaintCard(HDC dc, const RECT& rc, COLORREF fill, COLORREF border,
                     UINT dpi) {
    // 261227 P0-05: the corner radius follows the active theme's hub card
    // radius at the control's DPI (Monolith = 0 -> square Rectangle), never
    // the old hardcoded unscaled 20x20 arc.
    const auto& t = ui::GetActiveTheme();
    const int radius =
        ui::hubchrome::HubChromeRadius(t.chrome.hub_card_radius, dpi) * 2;
    HBRUSH brush = ::CreateSolidBrush(fill);
    HPEN pen = ::CreatePen(PS_SOLID, 1, border);
    HBRUSH old_brush = static_cast<HBRUSH>(::SelectObject(dc, brush));
    HPEN old_pen = static_cast<HPEN>(::SelectObject(dc, pen));
    if (radius > 0) {
        ::RoundRect(dc, rc.left, rc.top, rc.right, rc.bottom, radius, radius);
    } else {
        ::Rectangle(dc, rc.left, rc.top, rc.right, rc.bottom);
    }
    ::SelectObject(dc, old_brush);
    ::SelectObject(dc, old_pen);
    ::DeleteObject(brush);
    ::DeleteObject(pen);
}

// 261227 3B (P2-09): the focus ring every focusable owner-draw prompt control
// draws while ODS_FOCUS is set - the themed twin of PromptHcPaintItem's
// DrawFocusRect (HC keeps the system high-contrast ring; this path never
// runs on an HC desktop because WM_DRAWITEM dispatches to PromptHcPaintItem).
void PromptPaintFocusRing(HDC dc, const RECT& rc, UINT dpi) {
    if (dc == nullptr || rc.right <= rc.left || rc.bottom <= rc.top) return;
    const auto& t = ui::GetActiveTheme();
    const int radius =
        ui::hubchrome::HubChromeRadius(t.chrome.hub_card_radius, dpi) * 2;
    HPEN pen = ::CreatePen(PS_SOLID, 2, PromptGdiColor(t.focus_ring));
    if (pen == nullptr) return;
    HGDIOBJ old_pen = ::SelectObject(dc, pen);
    HGDIOBJ old_brush = ::SelectObject(dc, ::GetStockObject(HOLLOW_BRUSH));
    if (radius > 0) {
        ::RoundRect(dc, rc.left, rc.top, rc.right, rc.bottom, radius, radius);
    } else {
        ::Rectangle(dc, rc.left, rc.top, rc.right, rc.bottom);
    }
    ::SelectObject(dc, old_brush);
    ::SelectObject(dc, old_pen);
    ::DeleteObject(pen);
}

// 261229_0003 R1 (fix 7): PromptModeChipLabel / PromptModeIcon /
// PromptPaintChip were only ever called from the deleted retired-id
// owner-draw arms; the dead helpers are removed with them.
// 261227 FR-2 P2-1: owner-draw controls have no native paint to delegate to.
// Keep the whole HC surface on system colors, including selection and focus.
void PromptHcPaintSurface(HDC dc, const RECT& rc, int fill, int frame) {
    ::FillRect(dc, &rc, ::GetSysColorBrush(fill));
    HBRUSH frame_brush = ::GetSysColorBrush(frame);
    HBRUSH old_brush = static_cast<HBRUSH>(::SelectObject(dc, frame_brush));
    ::FrameRect(dc, &rc, frame_brush);
    ::SelectObject(dc, old_brush);
}

void PromptHcPaintText(HDC dc, const RECT& rc, const std::wstring& text,
                       int role = COLOR_BTNTEXT, UINT format = DT_LEFT |
                           DT_TOP | DT_WORDBREAK, bool bold = false) {
    if (text.empty() || rc.right <= rc.left || rc.bottom <= rc.top) return;
    HFONT font = reinterpret_cast<HFONT>(::GetStockObject(DEFAULT_GUI_FONT));
    if (bold && font != nullptr) {
        LOGFONTW metrics{};
        if (::GetObjectW(font, sizeof(metrics), &metrics) == sizeof(metrics)) {
            metrics.lfWeight = FW_BOLD;
            font = ::CreateFontIndirectW(&metrics);
        }
    }
    HFONT old_font = font != nullptr
        ? static_cast<HFONT>(::SelectObject(dc, font)) : nullptr;
    const int old_bk = ::SetBkMode(dc, TRANSPARENT);
    const COLORREF old_ink = ::SetTextColor(dc, ::GetSysColor(role));
    RECT draw = rc;
    ::DrawTextW(dc, text.c_str(), -1, &draw, format | DT_NOPREFIX);
    ::SetTextColor(dc, old_ink);
    ::SetBkMode(dc, old_bk);
    if (old_font != nullptr) ::SelectObject(dc, old_font);
    if (bold && font != nullptr && font != ::GetStockObject(DEFAULT_GUI_FONT)) {
        ::DeleteObject(font);
    }
}

void PromptHcPaintCell(HDC dc, const RECT& rc, const std::wstring& label,
                       bool selected, bool focus) {
    PromptHcPaintSurface(dc, rc, selected ? COLOR_HIGHLIGHT : COLOR_BTNFACE,
                         COLOR_WINDOWFRAME);
    PromptHcPaintText(dc, rc, label,
                      selected ? COLOR_HIGHLIGHTTEXT : COLOR_BTNTEXT,
                      DT_CENTER | DT_VCENTER | DT_SINGLELINE, selected);
    if (focus) ::DrawFocusRect(dc, &rc);
}

void PromptHcPaintItem(HWND dlg, const DRAWITEMSTRUCT& item) {
    const PromptDialogState& st = PromptState(dlg);
    const HDC dc = item.hDC;
    const RECT& rc = item.rcItem;
    const bool enabled = (item.itemState & ODS_DISABLED) == 0;
    const bool focus = enabled && (item.itemState & ODS_FOCUS) != 0;
    PromptHcPaintSurface(dc, rc, COLOR_BTNFACE, COLOR_WINDOWFRAME);
    if (item.CtlID == kIdPromptFamily) {
        const int half = (rc.right - rc.left) / 2;
        for (int i = 0; i < 2; ++i) {
            const RECT seg = i == 0 ? RECT{rc.left, rc.top, rc.left + half, rc.bottom}
                                    : RECT{rc.left + half, rc.top, rc.right, rc.bottom};
            const bool selected = enabled && (i == 0) ==
                (st.family == PromptDialogState::Family::Translation);
            PromptHcPaintCell(dc, seg,
                I18n::Get(i == 0 ? StringId::PromptFamilyTranslation
                                 : StringId::PromptFamilyExplain),
                selected, false);
        }
        if (focus) {
            RECT cell = st.family == PromptDialogState::Family::Translation
                ? RECT{rc.left + 1, rc.top + 1, rc.left + half - 1, rc.bottom - 1}
                : RECT{rc.left + half + 1, rc.top + 1, rc.right - 1, rc.bottom - 1};
            ::InflateRect(&cell, -4, -4);
            ::DrawFocusRect(dc, &cell);
        }
        return;
    }
    if (item.CtlID == kIdPromptScopeBar || item.CtlID == kIdPromptModeBar) {
        const bool scope = item.CtlID == kIdPromptScopeBar;
        // 270101 W1R-EXPLAIN2: the Explain mode bar is a two-cell
        // Built-in | Custom bar - the only two states its config can hold.
        const bool explain_bar = !scope && PromptIsExplain(st);
        const SystemPromptMode mode = PromptCurrentState(st).mode;
        const int count = explain_bar
            ? 2
            : (scope ? static_cast<int>(SystemPromptScope::kCount)
                     : (mode == SystemPromptMode::Invalid ? 5 : 4));
        const int gap = ui::ScaleDipsToPixels(6, ui::WindowDpi(item.hwndItem));
        const int cell_w = (rc.right - rc.left - gap * (count - 1)) / count;
        const StringId scope_ids[] = {StringId::PromptScopeCommonShort,
            StringId::PromptScopeOpenAiShort, StringId::PromptScopeLocalShort,
            StringId::PromptScopeUserGgufShort, StringId::PromptScopeProfileShort};
        const StringId mode_ids[] = {StringId::SystemPromptModeInherit,
            StringId::SystemPromptModeCustom, StringId::SystemPromptModeEmpty,
            StringId::SystemPromptModeBuiltin, StringId::SystemPromptInvalidShort};
        for (int i = 0; i < count; ++i) {
            RECT seg{rc.left + i * (cell_w + gap), rc.top,
                     rc.left + i * (cell_w + gap) + cell_w, rc.bottom};
            const bool selected = enabled && (explain_bar
                ? PromptExplainModeIndex(mode) == i
                : (scope ? static_cast<int>(st.scope) == i
                         : static_cast<int>(mode) == i));
            PromptHcPaintCell(dc, seg,
                              I18n::Get(explain_bar ? kPromptExplainModeIds[i]
                                          : scope ? scope_ids[i]
                                                  : mode_ids[i]),
                              selected, false);
        }
        if (focus) {
            const int index = explain_bar ? PromptExplainModeIndex(mode)
                            : scope ? static_cast<int>(st.scope)
                                    : static_cast<int>(mode);
            if (index >= 0 && index < count) {
                RECT cell{rc.left + index * (cell_w + gap) + 1, rc.top + 1,
                          rc.left + index * (cell_w + gap) + cell_w - 1, rc.bottom - 1};
                ::InflateRect(&cell, -4, -4);
                ::DrawFocusRect(dc, &cell);
            }
        }
        return;
    }
    // 261229_0003 R1: the owner-draw paint arms for the retired ids
    // (kIdPromptPurpose / kIdPromptLadder / kIdPromptContext /
    // kIdPromptStateChip) are deleted - no control is created with them.
}

void PromptDrawItem(HWND dlg, const DRAWITEMSTRUCT& item) {
    const PromptDialogState& st = PromptState(dlg);
    const auto& t = ui::GetActiveTheme();
    HDC dc = item.hDC;
    const RECT rc = item.rcItem;
    const UINT dpi = ui::WindowDpi(item.hwndItem);
    // 261229_0003 R1 (fix 7): the retired-id arm deletion left `scale`
    // unused (only PromptPaintChip consumed it, now removed).
    auto sx = [&](int v) { return ui::ScaleDipsToPixels(v, dpi); };
    // 261227 3B (P2-09): the owner-draw focus ring. ODS_FOCUS is set only while
    // the control is enabled and keyboard-focused; the HC surface has its own
    // DrawFocusRect path in PromptHcPaintItem.
    const bool focused = (item.itemState & ODS_FOCUS) != 0 &&
                         (item.itemState & ODS_DISABLED) == 0;
    HBRUSH bg = ::CreateSolidBrush(PromptGdiColor(t.surface_canvas));
    ::FillRect(dc, &rc, bg);
    ::DeleteObject(bg);
    if (item.CtlID == kIdPromptFamily) {
        const int half = (rc.right - rc.left) / 2;
        for (int i = 0; i < 2; ++i) {
            RECT seg = i == 0 ? RECT{rc.left, rc.top, rc.left + half, rc.bottom}
                              : RECT{rc.left + half, rc.top, rc.right, rc.bottom};
            const bool selected = (i == 0) == (st.family == PromptDialogState::Family::Translation);
            PromptPaintCard(dc, seg, PromptGdiColor(selected ? t.surface_card : t.surface_elevated),
                            PromptInnerBorder(selected ? t.surface_card : t.surface_elevated),
                            dpi);
            if (selected) {
                HBRUSH accent = ::CreateSolidBrush(PromptGdiColor(t.accent_primary));
                RECT cap{seg.left + sx(5), seg.top, seg.right - sx(5), seg.top + sx(2)};
                ::FillRect(dc, &cap, accent);
                ::DeleteObject(accent);
            }
            PromptPaintText(dc, seg, I18n::Get(i == 0 ? StringId::PromptFamilyTranslation
                                                     : StringId::PromptFamilyExplain),
                PromptGdiColor(selected ? t.text_primary : t.text_secondary), sx(12),
                false, selected, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
            if (focused && selected) {
                RECT ring = seg;
                ::InflateRect(&ring, -sx(1), -sx(1));
                PromptPaintFocusRing(dc, ring, dpi);
            }
        }
        return;
    }
    if (item.CtlID == kIdPromptScopeBar || item.CtlID == kIdPromptModeBar) {
        const bool scope = item.CtlID == kIdPromptScopeBar;
        // 270101 W1R-EXPLAIN2: two cells (Built-in | Custom) on the Explain
        // surface - the Inherit / Empty illusions are gone from the bar.
        const bool explain_bar = !scope && PromptIsExplain(st);
        const int count = explain_bar
            ? 2
            : (scope ? static_cast<int>(SystemPromptScope::kCount)
                     : (PromptCurrentState(st).mode == SystemPromptMode::Invalid
                            ? 5 : 4));
        const int gap = sx(6), cell = (rc.right - rc.left - gap * (count - 1)) / count;
        for (int i = 0; i < count; ++i) {
            RECT seg{rc.left + i * (cell + gap), rc.top,
                     rc.left + i * (cell + gap) + cell, rc.bottom};
            const bool invalid_cell = !explain_bar && !scope && i == 4;
            const bool selected = !invalid_cell && (explain_bar
                ? PromptExplainModeIndex(PromptCurrentState(st).mode) == i
                : (scope ? static_cast<int>(st.scope) == i
                         : static_cast<int>(PromptCurrentState(st).mode) == i));
            const StringId scope_ids[] = {StringId::PromptScopeCommonShort,
                StringId::PromptScopeOpenAiShort, StringId::PromptScopeLocalShort,
                StringId::PromptScopeUserGgufShort, StringId::PromptScopeProfileShort};
            const StringId mode_ids[] = {StringId::SystemPromptModeInherit,
                StringId::SystemPromptModeCustom, StringId::SystemPromptModeEmpty,
                StringId::SystemPromptModeBuiltin, StringId::SystemPromptInvalidShort};
            std::wstring label = I18n::Get(explain_bar ? kPromptExplainModeIds[i]
                                            : scope ? scope_ids[i]
                                                    : mode_ids[i]);
            COLORREF fill = PromptGdiColor(selected ? t.accent_subtle : t.surface_elevated);
            COLORREF ink = PromptGdiColor(selected ? t.accent_primary : t.text_secondary);
            if (invalid_cell) { fill = RGB(59, 26, 30); ink = RGB(255, 212, 216); }
            // 261227 P0-05: the unselected cell border composites the alpha
            // token over the cell's own fill (the invalid cell's danger fill).
            const COLORREF cell_border =
                selected ? PromptGdiColor(t.border_strong)
                         : PromptInnerBorder(invalid_cell ? 0x3B1A1Eu
                                                          : t.surface_elevated);
            PromptPaintCard(dc, seg, fill, cell_border, dpi);
            PromptPaintText(dc, seg, label, ink, sx(11), false, selected,
                            DT_CENTER | DT_VCENTER | DT_SINGLELINE);
            if (focused && selected) {
                RECT ring = seg;
                ::InflateRect(&ring, -sx(1), -sx(1));
                PromptPaintFocusRing(dc, ring, dpi);
            }
        }
        return;
    }
    // 261229_0003 R1: the owner-draw paint arms for the retired ids
    // (kIdPromptPurpose / kIdPromptLadder / kIdPromptContext /
    // kIdPromptStateChip) are deleted - no control is created with them.
}

COLORREF PromptGdiColor(UINT32 rgb);

// 261227 P1-12: the prompt edit's per-DPI Consolas fonts, owned in one RAII
// holder (the HubHeaderFontSet pattern). The old function-static std::map
// inside PromptLayout leaked every HFONT it ever created; WM_DESTROY and
// ShutdownSettingsHub now Reset() it while no control references the fonts.
class PromptEditorFontSet {
public:
    PromptEditorFontSet() = default;
    PromptEditorFontSet(const PromptEditorFontSet&) = delete;
    PromptEditorFontSet& operator=(const PromptEditorFontSet&) = delete;
    ~PromptEditorFontSet() { Reset(); }

    HFONT Get(UINT dpi) {
        const auto it = fonts_.find(dpi);
        if (it != fonts_.end()) return it->second;
        HFONT font = ::CreateFontW(-ui::ScaleDipsToPixels(12, dpi), 0, 0, 0,
            FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
            CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, FIXED_PITCH | FF_MODERN,
            L"Consolas");
        if (font != nullptr) fonts_[dpi] = font;
        return font;
    }

    void Reset() {
        for (const auto& entry : fonts_) {
            if (entry.second != nullptr) ::DeleteObject(entry.second);
        }
        fonts_.clear();
    }

private:
    std::map<UINT, HFONT> fonts_;
};

PromptEditorFontSet& PromptEditorFonts() {
    static PromptEditorFontSet fonts;
    return fonts;
}

void PromptLayout(HWND dlg) {
    PromptDialogState& st = PromptState(dlg);
    if (st.profile) return;
    const UINT dpi = ui::WindowDpi(dlg);
    const auto px = [&](int dip) { return ui::ScaleDipsToPixels(dip, dpi); };
    const auto place_px = [&](WORD id, int x, int y, int w, int h, bool show = true) {
        if (HWND ctrl = ::GetDlgItem(dlg, id)) {
            ::SetWindowPos(ctrl, HWND_TOP, 0, 0, 0, 0,
                           SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
            ::SetWindowPos(ctrl, nullptr, x, y, w, h,
                           SWP_NOZORDER | SWP_NOACTIVATE);
            ::ShowWindow(ctrl, show ? SW_SHOW : SW_HIDE);
        }
    };
    HWND scroll = ::GetDlgItem(dlg, kIdPromptScroll);
    RECT client{}; ::GetClientRect(dlg, &client);
    // 261227 P0-04: the status/draft-marker/Apply/Cancel footer is a FIXED
    // non-scrolling band at the client bottom; the scroll viewport ends above
    // it (the old layout parked Apply/Cancel inside the pane at y=836, where
    // they scrolled off-screen, and overlapped the draft marker on the status).
    const int footer_h = px(56);
    const int footer_top = static_cast<int>(client.bottom) - footer_h;
    const int content_bottom = footer_top - px(8);
    const int viewport_w = (std::max)(px(320), static_cast<int>(client.right) - 2 * px(14));
    // 270101 W1R-LAYOUT: the family bar and its label span the real viewport,
    // never a hardcoded 784 DIP - the old width overflowed the dialog on narrow
    // or high-DPI monitors (and left slack on wide ones).
    place_px(kIdPromptFamily, px(14), px(46), viewport_w, px(36));
    place_px(kIdPromptFamilyLabel, px(14), px(28), viewport_w, px(14));
    const int scroll_h = (std::max)(0, content_bottom - px(106));
    const RECT viewport{px(14), px(106), px(14) + viewport_w, px(106) + scroll_h};
    if (scroll) {
        ::SetWindowPos(scroll, HWND_BOTTOM, 0, 0, 0, 0,
                       SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
        ::SetWindowPos(scroll, nullptr, viewport.left, viewport.top, viewport_w, scroll_h,
                       SWP_NOZORDER | SWP_NOACTIVATE);
        ::ShowWindow(scroll, SW_SHOW);
    }
    const int content_w = (std::max)(320, MulDiv(viewport_w, 96,
                                                static_cast<int>(dpi)));
    // 261228: clamp before placing children so a resized viewport never paints
    // one frame at the previous scroll offset.
    const bool explain = PromptIsExplain(st);
    // 261229_0003 B U3/U4: one full-width page. The former left ladder and
    // transmission-context rail are gone; provenance/route sit directly above
    // the edit and the preset bank keeps the reclaimed width. The edit display
    // stays capped at 220 DIP with internal scrolling.
    const int content_h = px(586);
    const int max_scroll = (std::max)(0, content_h - scroll_h);
    st.scroll_top = (std::max)(0, (std::min)(st.scroll_top, max_scroll));
    const auto place_right = [&](WORD id, int x, int y, int w, int h, bool show = true) {
        HWND ctrl = ::GetDlgItem(dlg, id);
        if (ctrl == nullptr) return;
        const RECT cr{viewport.left + px(x), viewport.top + px(y) - st.scroll_top,
                      viewport.left + px(x + w), viewport.top + px(y + h) - st.scroll_top};
        ::SetWindowPos(ctrl, HWND_TOP, 0, 0, 0, 0,
                       SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
        ::SetWindowPos(ctrl, nullptr, cr.left, cr.top, px(w), px(h),
                       SWP_NOZORDER | SWP_NOACTIVATE);
        ::ShowWindow(ctrl, show ? SW_SHOW : SW_HIDE);
        if (!show) {
            ::SetWindowRgn(ctrl, nullptr, TRUE);
            return;
        }
        RECT cut{};
        if (::IntersectRect(&cut, &cr, &viewport)) {
            ::SetWindowRgn(ctrl, ::CreateRectRgn(cut.left - cr.left, cut.top - cr.top,
                                                cut.right - cr.left, cut.bottom - cr.top), TRUE);
        } else {
            ::SetWindowRgn(ctrl, ::CreateRectRgn(0, 0, 1, 1), TRUE);
        }
    };
    // 270101 W1R-LAYOUT: the rows stack from the viewport top on the 4 DIP
    // rhythm, so a hidden row costs NO height: Explain (no scope bar) starts the
    // model line at 0 instead of leaving the old 32 DIP hole, and the
    // permanently hidden kIdPromptScopeLabel row no longer burns its 22 DIP
    // above the mode bar. `dy` carries the reclaimed height to every row below,
    // so all remaining relations are the authored ones.
    int row_y = 0;
    place_right(kIdPromptScopeBar, 0, row_y, content_w, 28, !explain);
    if (!explain) row_y += 32;
    const bool model_line_shown = explain || st.scope != SystemPromptScope::kCommon;
    place_right(kIdPromptModelLine, 0, row_y, content_w, 28, model_line_shown);
    if (model_line_shown) row_y += 32;
    const int dy = row_y - 82; // the authored offset of the mode bar
    place_right(kIdPromptModeBar, 0, row_y, content_w, 32);
    // The retired scope label row: kept created-then-hidden (its id stays in
    // the template), but it now occupies no space at all.
    place_right(kIdPromptScopeLabel, 0, 0, 0, 0, false);
    place_right(kIdPromptModeHint, 0, 118 + dy, content_w, 36);
    place_right(kIdPromptHint, 0, 154 + dy, content_w, 24);
    place_right(kIdPromptTextLabel, 0, 180 + dy, 260, 18);
    // 261229_0003 R1 (fix 2): the kIdPromptCounter rect sits fully inside the
    // [Edit as Custom] button rect in every non-Custom mode and the button's
    // HWND_TOP placement hides it. Hide the counter whenever the unlock button
    // is shown: the two are never on screen together (the preview makes the
    // count non-critical while the mode is not Custom).
    const bool unlock_shown =
        PromptCurrentState(st).mode != SystemPromptMode::Custom;
    place_right(kIdPromptCounter, content_w - 130, 180 + dy, 130, 18,
                !unlock_shown);
    place_right(kIdPromptEditAsCustom, content_w - 140, 176 + dy, 140, 28,
                unlock_shown);
    const int provenance_w = content_w * 45 / 100;
    place_right(kIdPromptProvenance, 0, 204 + dy, provenance_w, 20);
    place_right(kIdPromptRouteLine, provenance_w, 204 + dy, content_w - provenance_w, 20);
    place_right(kIdPromptEdit, 0, 228 + dy, content_w, 220);
    place_right(kIdPromptWarning, 0, 456 + dy, content_w, 36);
    const bool presets = !explain;
    place_right(kIdPromptPresetLabel, 0, 500 + dy, 100, 18, false);
    place_right(kIdPromptPresetCombo, 0, 500 + dy, 160, 80, presets);
    // 270101 W1R-LAYOUT: the four preset actions are MEASURED and right-aligned
    // across the full viewport. The old fixed 70/70/70/76 DIP row (478 DIP of a
    // ~784 DIP viewport) clipped Korean captions while ~300 DIP sat empty on
    // the right. Each width is the caption's own extent plus padding, floored at
    // the authored 70 DIP, and the row right edge is the viewport edge.
    if (presets) {
        const WORD preset_btn_ids[] = {kIdPromptLoadDefault, kIdPromptPresetLoad,
                                       kIdPromptPresetSave, kIdPromptPresetClear};
        const int gap = px(8);
        int right = content_w;
        for (int i = static_cast<int>(sizeof(preset_btn_ids) /
                                      sizeof(preset_btn_ids[0])) - 1;
             i >= 0; --i) {
            HWND ctrl = ::GetDlgItem(dlg, preset_btn_ids[i]);
            int width = 70;
            if (ctrl != nullptr) {
                const int len = ::GetWindowTextLengthW(ctrl);
                std::wstring caption;
                if (len > 0) {
                    caption.resize(static_cast<std::size_t>(len) + 1, L'\0');
                    const int copied =
                        ::GetWindowTextW(ctrl, caption.data(), len + 1);
                    caption.resize(static_cast<std::size_t>((std::max)(0, copied)));
                }
                HDC dc = ::GetDC(dlg);
                if (dc != nullptr) {
                    SIZE extent{};
                    HFONT font = reinterpret_cast<HFONT>(
                        ::SendMessageW(ctrl, WM_GETFONT, 0, 0));
                    HGDIOBJ old_font =
                        font != nullptr ? ::SelectObject(dc, font) : nullptr;
                    if (!caption.empty() &&
                        ::GetTextExtentPoint32W(dc, caption.c_str(),
                                                static_cast<int>(caption.size()),
                                                &extent) != FALSE) {
                        width = (std::max)(
                            width, static_cast<int>(extent.cx) + px(20));
                    }
                    if (old_font != nullptr) ::SelectObject(dc, old_font);
                    ::ReleaseDC(dlg, dc);
                }
            }
            const int left = (std::max)(168, right - width);
            place_right(preset_btn_ids[i], left, 500 + dy,
                        (std::max)(70, right - left), 28, true);
            right = left - gap;
        }
    } else {
        place_right(kIdPromptLoadDefault, 168, 500 + dy, 70, 28, false);
        place_right(kIdPromptPresetLoad, 246, 500 + dy, 70, 28, false);
        place_right(kIdPromptPresetSave, 324, 500 + dy, 70, 28, false);
        place_right(kIdPromptPresetClear, 402, 500 + dy, 76, 28, false);
    }
    place_right(kIdPromptPresetActionHint, 0, 534 + dy, content_w, 18, presets);
    place_right(kIdPromptPresetProvenance, 0, 554 + dy, content_w, 18, presets);
    place_right(kIdPromptSummary, 0, 1120, content_w, 18, false);
    place_right(kIdPromptScope, 0, 0, 100, 80, false);
    place_right(kIdPromptModeCombo, 0, 0, 100, 80, false);
    // 261227 P0-04: the fixed footer band - dialog-client coordinates, never
    // scroll-offset, never region-clipped. Status left, draft marker right of
    // it, Apply/Cancel bottom-right; the four rects cannot overlap.
    const auto place_fixed = [&](WORD id, int x_px, int y_px, int w_px, int h_px) {
        if (HWND ctrl = ::GetDlgItem(dlg, id)) {
            ::SetWindowPos(ctrl, HWND_TOP, 0, 0, 0, 0,
                           SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
            ::SetWindowPos(ctrl, nullptr, x_px, y_px, w_px, h_px,
                           SWP_NOZORDER | SWP_NOACTIVATE);
            ::SetWindowRgn(ctrl, nullptr, TRUE);
            ::ShowWindow(ctrl, SW_SHOW);
        }
    };
    place_fixed(kIdPromptStatus, px(14), footer_top, px(300), px(20));
    // 261230: the draft marker is right-anchored against [Apply] and widened to
    // 290 DIP - the Korean draft string ("● 미저장 초안, [적용]을 눌러야 저장됩니다")
    // needs ~290px and the old 150px left-placed rect clipped it. Review F-02:
    // on monitors narrow enough that the dialog clamp (WM_INITDIALOG monitor
    // fit) shrinks the client below ~800 DIP, the right-anchored rect would
    // cross the status label (which ends at px(314)); clamp the left edge and
    // shrink the width instead of overlapping.
    const int marker_right = static_cast<int>(client.right) - px(196);
    const int marker_left = (std::max)(marker_right - px(290), px(322));
    place_fixed(kIdPromptDraftMarker, marker_left, footer_top,
                marker_right - marker_left, px(20));
    place_fixed(kIdPromptApply, static_cast<int>(client.right) - px(196),
                footer_top - px(6), px(84), px(32));
    place_fixed(kIdPromptCancel, static_cast<int>(client.right) - px(104),
                footer_top - px(6), px(88), px(32));
    if (scroll) {
        SCROLLINFO info{};
        info.cbSize = sizeof(info);
        info.fMask = SIF_RANGE | SIF_PAGE | SIF_POS;
        info.nMin = 0;
        info.nPos = st.scroll_top;
        info.nMax = px(586);
        info.nPage = static_cast<UINT>(scroll_h);
        ::SetScrollInfo(scroll, SB_VERT, &info, TRUE);
        ::GetScrollInfo(scroll, SB_VERT, &info);
        st.scroll_top = info.nPos;
    }
    if (HWND edit = ::GetDlgItem(dlg, kIdPromptEdit)) {
        // 261227 P1-12: the per-DPI edit fonts live in a RAII holder that
        // WM_DESTROY resets (the old function-static map leaked every HFONT).
        if (HFONT font = PromptEditorFonts().Get(dpi)) {
            ::SendMessageW(edit, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
        }
        // 261229 W7: re-assert the paper/ink after every re-style (the font
        // swap above invalidates the control's paint state).
        ApplyPromptEditTheme(dlg);
    }
    ::RedrawWindow(dlg, nullptr, nullptr, RDW_INVALIDATE | RDW_ALLCHILDREN);
}

COLORREF PromptGdiColor(UINT32 rgb) {
    return static_cast<COLORREF>(((rgb & 0xFF0000) >> 16) |
                                 (rgb & 0x00FF00) |
                                 ((rgb & 0x0000FF) << 16));
}

ui::chrome::DarkDialogBrushes& PromptDarkBrushes() {
    static ui::chrome::DarkDialogBrushes brushes;
    return brushes;
}

// 261229_0003 R1 (fix 4): the provenance/route labels paint on surface_canvas,
// NOT on the dialog's surface_card. DarkDialogBrushes::dlg is built from
// surface_card (SetColors' first argument), so returning it while setting the
// text background to canvas left the control fill and the glyph backdrop on
// two different tones (the striping class). This holder owns a solid brush in
// the active theme's canvas tone and re-creates it whenever that tone changes;
// the null fallback keeps the caller on the dialog brush.
// 270101 W1R-F-17: the handle moved out of a function-local static into this
// RAII holder so WM_DESTROY and ShutdownSettingsHub release it with the
// neighbouring PromptDarkBrushes()/PromptEditorFonts() holders. The old static
// kept one HBRUSH alive for the whole process lifetime.
class PromptCanvasBrushSet {
public:
    PromptCanvasBrushSet() = default;
    PromptCanvasBrushSet(const PromptCanvasBrushSet&) = delete;
    PromptCanvasBrushSet& operator=(const PromptCanvasBrushSet&) = delete;
    ~PromptCanvasBrushSet() { Reset(); }

    HBRUSH Get() {
        const COLORREF want = PromptGdiColor(ui::GetActiveTheme().surface_canvas);
        if (brush_ != nullptr && color_ == want) return brush_;
        if (brush_ != nullptr) {
            ::DeleteObject(brush_);
            brush_ = nullptr;
        }
        brush_ = ::CreateSolidBrush(want);
        color_ = want;
        return brush_;
    }

    void Reset() {
        if (brush_ != nullptr) ::DeleteObject(brush_);
        brush_ = nullptr;
        color_ = 0;
    }

private:
    HBRUSH brush_ = nullptr;
    COLORREF color_ = 0;
};

PromptCanvasBrushSet& PromptCanvasBrushes() {
    static PromptCanvasBrushSet brushes;
    return brushes;
}

HBRUSH PromptCanvasBrush() { return PromptCanvasBrushes().Get(); }

// 261229 W7 (user report: "white box, light text on white"): both multiline
// prompt edits are NATIVE EDIT controls (EDIT_CLS 0x0081 in the hub and the
// profile template), so their paper comes only from this dialog's
// WM_CTLCOLOREDIT answer. Two paths in the shared answer painted white:
//   * DarkDialogBrushes' disabled-EDIT branch hands out COLOR_BTNFACE
//     (#F0F0F0) - and the edit is disabled whenever the scope mode is not
//     Custom, which is the default Inherit/Builtin state -> the near-white
//     "giant empty box";
//   * Reset() deletes the brushes but KEEPS the COLORREFs, so an answer that
//     runs after a Reset sets the light `text` ink, returns a null brush, the
//     dialog returns FALSE and Windows paints the default WHITE paper under
//     that already-light ink -> exactly "light text on white".
// This re-creates the pair from the active theme whenever either brush is
// missing, and never runs under High Contrast (HC owns the native colors).
void EnsurePromptDarkBrushes() {
    if (ui::chrome::ShouldUseSystemHighContrastColors()) return;
    ui::chrome::DarkDialogBrushes& brushes = PromptDarkBrushes();
    if (brushes.dlg != nullptr && brushes.edit != nullptr) return;
    const ui::ThemeTokens& t = ui::GetActiveTheme();
    brushes.SetColors(PromptGdiColor(t.surface_card),
                      PromptGdiColor(t.surface_elevated),
                      PromptGdiColor(t.text_primary),
                      PromptGdiColor(t.text_secondary));
}

// The ApplyPaneTheme idiom (translation_editor_window.cpp:617-662; the same
// EM_SETBKGNDCOLOR bake at explain_popover_window.cpp:1557) applied to the
// surface edit of BOTH prompt editors, at creation, on every PromptLayout
// re-style, on WM_THEMECHANGED / WM_SETTINGCHANGE and on WM_DPICHANGED:
//   * non-HC: paper = surface_elevated, ink = text_primary. SCF_ALL |
//     SCF_DEFAULT formats the text already in the box; the explicit
//     SCF_DEFAULT pass seeds what later refills inherit. Only CFM_COLOR is
//     seeded - the surface owns the per-DPI font through WM_SETFONT (Consolas
//     on the hub, the dialog font on the profile), so face/size stay out of
//     the CHARFORMAT. On a native EDIT both messages are unsupported no-ops
//     (the WM_CTLCOLOREDIT answer below owns the paper); the bake is what
//     makes the pair correct the moment a RichEdit lands here, and it costs
//     nothing today.
//   * HC: first-branch delegation - hand the paper BACK (EM_SETBKGNDCOLOR
//     wParam=TRUE returns the system color and CFE_AUTOCOLOR returns the
//     system ink), so a live HC toggle can never keep a stale dark bake.
void ApplyPromptEditTheme(HWND dlg) {
    HWND edit = ::GetDlgItem(dlg, kIdPromptEdit);
    if (edit == nullptr) edit = ::GetDlgItem(dlg, kIdSpEdit);
    if (edit == nullptr || !::IsWindow(edit)) return;
    if (ui::chrome::ShouldUseSystemHighContrastColors()) {
        ::SendMessageW(edit, EM_SETBKGNDCOLOR, TRUE, 0);
        CHARFORMAT2W cf = {};
        cf.cbSize = sizeof(CHARFORMAT2W);
        cf.dwMask = CFM_COLOR;
        cf.dwEffects = CFE_AUTOCOLOR;
        ::SendMessageW(edit, EM_SETCHARFORMAT, SCF_ALL | SCF_DEFAULT,
                       reinterpret_cast<LPARAM>(&cf));
        ::SendMessageW(edit, EM_SETCHARFORMAT, SCF_DEFAULT,
                       reinterpret_cast<LPARAM>(&cf));
        return;
    }
    EnsurePromptDarkBrushes();
    const ui::ThemeTokens& t = ui::GetActiveTheme();
    ::SendMessageW(edit, EM_SETBKGNDCOLOR, 0,
                   static_cast<LPARAM>(PromptGdiColor(t.surface_elevated)));
    CHARFORMAT2W cf = {};
    cf.cbSize = sizeof(CHARFORMAT2W);
    cf.dwMask = CFM_COLOR;
    cf.dwEffects = 0;
    cf.crTextColor = PromptGdiColor(t.text_primary);
    ::SendMessageW(edit, EM_SETCHARFORMAT, SCF_ALL | SCF_DEFAULT,
                   reinterpret_cast<LPARAM>(&cf));
    ::SendMessageW(edit, EM_SETCHARFORMAT, SCF_DEFAULT,
                   reinterpret_cast<LPARAM>(&cf));
}

std::wstring PromptEditText(HWND dlg) {
    const PromptDialogState& st = PromptState(dlg);
    HWND edit = ::GetDlgItem(dlg, PromptIds(st).edit);
    const int count = edit ? ::GetWindowTextLengthW(edit) : 0;
    std::wstring text(static_cast<std::size_t>(count), L'\0');
    if (count > 0) {
        ::GetWindowTextW(edit, text.data(), count + 1);
    }
    return text;
}

std::string PromptEngineTokenFor(const PromptDialogState& st) {
    if (!st.profile && settings_hub::g_live != nullptr &&
        settings_hub::g_live->hwnd != nullptr &&
        ::IsWindow(settings_hub::g_live->hwnd)) {
        if (HWND combo = ::GetDlgItem(settings_hub::g_live->hwnd,
                                      settings_hub::kIdActiveEngineCombo)) {
            const int idx = static_cast<int>(::SendMessageW(combo, CB_GETCURSEL, 0, 0));
            const std::string_view token = settings_hub::HubEngineTokenAt(idx);
            if (!token.empty()) return std::string(token);
        }
    }
    if (st.config != nullptr) return st.config->engine_type;
    return {};
}

std::string PromptActiveEngineToken(HWND dlg) {
    return PromptEngineTokenFor(PromptState(dlg));
}

void PromptSyncModeComboLabels(HWND dlg) {
    const PromptDialogState& st = PromptState(dlg);
    HWND combo = ::GetDlgItem(dlg, PromptIds(st).mode_combo);
    if (combo == nullptr) return;
    const SystemPromptScope scope =
        st.profile ? SystemPromptScope::kOpenAi : st.scope;
    const int sel = static_cast<int>(::SendMessageW(combo, CB_GETCURSEL, 0, 0));
    const std::wstring builtin_label =
        (scope == SystemPromptScope::kLocal ||
         scope == SystemPromptScope::kUserGguf)
            ? I18n::Get(StringId::SystemPromptModeBuiltinNoSystem)
            : I18n::Get(StringId::SystemPromptModeBuiltin);
    if (::SendMessageW(combo, CB_GETCOUNT, 0, 0) >= 4) {
        ::SendMessageW(combo, CB_DELETESTRING, 3, 0);
        ::SendMessageW(combo, CB_INSERTSTRING, 3,
                       reinterpret_cast<LPARAM>(builtin_label.c_str()));
        if (sel != CB_ERR) {
            ::SendMessageW(combo, CB_SETCURSEL, static_cast<WPARAM>(sel), 0);
        }
    }
}

void PromptSelectMode(HWND dlg, SystemPromptMode mode) {
    const PromptDialogState& st = PromptState(dlg);
    HWND combo = ::GetDlgItem(dlg, PromptIds(st).mode_combo);
    if (combo == nullptr) return;
    const int index = static_cast<int>(mode);
    const WPARAM sel = (index >= 0 && index <= 3)
        ? static_cast<WPARAM>(index)
        : static_cast<WPARAM>(-1);
    ::SendMessageW(combo, CB_SETCURSEL, sel, 0);
}

std::wstring PromptModeHintText(SystemPromptMode mode) {
    switch (mode) {
    case SystemPromptMode::Custom:
        return I18n::Get(StringId::SystemPromptModeHintCustom);
    case SystemPromptMode::Empty:
        return I18n::Get(StringId::SystemPromptModeHintEmpty);
    case SystemPromptMode::Builtin:
        return I18n::Get(StringId::SystemPromptModeHintBuiltin);
    case SystemPromptMode::Inherit:
        return I18n::Get(StringId::SystemPromptModeHintInherit);
    case SystemPromptMode::Invalid:
    default:
        return I18n::Get(StringId::SystemPromptModeHintInvalid);
    }
}

std::wstring PromptPresetDisplayName(const SystemPromptPresetEntry& entry) {
    if (entry.invalid) {
        return I18n::Get(StringId::SystemPromptInvalidShort);
    }
    if (entry.name.empty() && entry.text.empty()) {
        return I18n::Get(StringId::SystemPromptPresetEmpty);
    }
    if (entry.name.empty()) {
        return I18n::Get(StringId::SystemPromptPresetUnnamed);
    }
    return ToUtf16(entry.name);
}

std::wstring PromptPresetComboSlotLabel(const PromptDialogState& st, std::size_t slot,
                                        const SystemPromptPresetEntry& entry) {
    const std::wstring display_name = PromptPresetDisplayName(entry);
    if (st.profile) {
        // 261203_0001 SP-3b: the profile surface renders the slot label from
        // the SystemPromptPresetSlotLabel template (the hub keeps "N: name").
        std::wstring tmpl = I18n::Get(StringId::SystemPromptPresetSlotLabel);
        if (tmpl.find(L"{i}") != std::wstring::npos &&
            tmpl.find(L"{n}") != std::wstring::npos) {
            tmpl = PromptReplaceTokenOnce(std::move(tmpl), L"{i}",
                                          std::to_wstring(slot + 1));
            return PromptReplaceTokenOnce(std::move(tmpl), L"{n}", display_name);
        }
        if (tmpl.find(L"{i}") != std::wstring::npos) {
            return PromptReplaceTokenOnce(std::move(tmpl), L"{i}",
                                          std::to_wstring(slot + 1)) +
                   L" \u2014 " + display_name;
        }
        return std::to_wstring(slot + 1) + L". " + display_name;
    }
    return std::to_wstring(slot + 1) + L": " + display_name;
}

void PromptSyncPresetCombo(HWND dlg) {
    PromptDialogState& st = PromptState(dlg);
    HWND combo = ::GetDlgItem(dlg, PromptIds(st).preset_combo);
    if (combo == nullptr || st.config == nullptr) return;
    if (st.selected_preset_slot < 0 ||
        st.selected_preset_slot >= static_cast<int>(kSystemPromptPresetSlots)) {
        st.selected_preset_slot = 0;
    }
    std::wstring wanted[kSystemPromptPresetSlots];
    for (std::size_t slot = 0; slot < kSystemPromptPresetSlots; ++slot) {
        wanted[slot] = PromptPresetComboSlotLabel(
            st, slot, st.config->system_prompt_presets[slot]);
    }
    bool changed = (::SendMessageW(combo, CB_GETCOUNT, 0, 0) !=
                    static_cast<LRESULT>(kSystemPromptPresetSlots));
    if (!changed) {
        for (std::size_t slot = 0; slot < kSystemPromptPresetSlots; ++slot) {
            const int len = static_cast<int>(::SendMessageW(
                combo, CB_GETLBTEXTLEN, static_cast<WPARAM>(slot), 0));
            if (len < 0) {
                changed = true;
                break;
            }
            std::wstring cur(static_cast<std::size_t>(len) + 1, L'\0');
            ::SendMessageW(combo, CB_GETLBTEXT, static_cast<WPARAM>(slot),
                           reinterpret_cast<LPARAM>(cur.data()));
            cur.resize(static_cast<std::size_t>(len));
            if (cur != wanted[slot]) {
                changed = true;
                break;
            }
        }
    }
    if (changed) {
        ::SendMessageW(combo, CB_RESETCONTENT, 0, 0);
        for (std::size_t slot = 0; slot < kSystemPromptPresetSlots; ++slot) {
            ::SendMessageW(combo, CB_ADDSTRING, 0,
                           reinterpret_cast<LPARAM>(wanted[slot].c_str()));
        }
    }
    const int cur_sel = static_cast<int>(::SendMessageW(combo, CB_GETCURSEL, 0, 0));
    if (changed || cur_sel != st.selected_preset_slot) {
        ::SendMessageW(combo, CB_SETCURSEL,
                       static_cast<WPARAM>(st.selected_preset_slot), 0);
    }
    if (st.profile) {
        // The profile surface plans the opened-list width from its own labels
        // (261122_0001 B-U6fix); the hub keeps the fixed 280 DLU drop width.
        std::vector<std::string> labels;
        labels.reserve(kSystemPromptPresetSlots);
        for (std::size_t slot = 0; slot < kSystemPromptPresetSlots; ++slot) {
            labels.push_back(ToUtf8(wanted[slot]));
        }
        ApplyOpenAiProfileDroppedWidth(combo, labels);
    }
}

// 261205_0002 S4/S7: the truth column — panels, draft marker, provenance and
// preset row. Safe to call from both the full refresh and the typing read-back
// (it never rewrites the edit control, so the caret is never disturbed).
// The status row has one writer. Error precedence is bank-invalid, scope-invalid,
// over-cap-loaded, then too-long; action results use the same writer afterward.
enum class PromptStatusReason {
    None,
    BankInvalid,
    ScopeInvalid,
    OverCapLoaded,
    TooLong,
    Saved,
    FoldedEmpty,
    SaveFailed,
};

std::wstring PromptStatusText(HWND dlg, PromptStatusReason reason) {
    const PromptDialogState& st = PromptState(dlg);
    switch (reason) {
    case PromptStatusReason::BankInvalid:
    case PromptStatusReason::ScopeInvalid:
        return I18n::Get(StringId::SystemPromptInvalidHint);
    case PromptStatusReason::OverCapLoaded:
        // Hub: the saved-seed truncation notice. Profile: the surface's seed
        // (its own scope) over the cap gets the same notice.
        return st.profile ? I18n::Get(StringId::SystemPromptLoadTruncated)
                          : SystemPromptLoadTruncationText(*st.config, st.draft);
    case PromptStatusReason::TooLong:
        return I18n::Get(StringId::SystemPromptTooLong);
    case PromptStatusReason::Saved:
        return I18n::Get(StringId::SystemPromptSaved);
    case PromptStatusReason::FoldedEmpty:
        return I18n::Get(StringId::SystemPromptFoldedEmpty);
    case PromptStatusReason::SaveFailed:
        return I18n::Get(StringId::SettingsSaveFailed);
    case PromptStatusReason::None:
    default:
        return {};
    }
}

PromptStatusReason PromptErrorStatusReason(HWND dlg, const SystemPromptEditorDraft& draft) {
    const PromptDialogState& st = PromptState(dlg);
    if (PromptIsExplain(st)) {
        if (SystemPromptUtf16Units(st.explain_draft.text) > kSystemPromptUiCharCap) {
            return PromptStatusReason::TooLong;
        }
        return PromptStatusReason::None;
    }
    if (!st.profile && st.config->HasInvalidSystemPromptPresets()) {
        return PromptStatusReason::BankInvalid;
    }
    const std::size_t index = PromptScopeIndex(st);
    if (index >= draft.scope.size() || draft.scope[index].mode == SystemPromptMode::Invalid) {
        return PromptStatusReason::ScopeInvalid;
    }
    if (!st.profile && !SystemPromptLoadTruncationText(*st.config, draft).empty()) {
        return PromptStatusReason::OverCapLoaded;
    }
    const std::size_t scope_count = st.profile ? 1 : draft.scope.size();
    for (std::size_t i = 0; i < scope_count; ++i) {
        const auto& state = draft.scope[i];
        if (state.mode == SystemPromptMode::Custom &&
            SystemPromptUtf16Units(state.text) > kSystemPromptUiCharCap) {
            return PromptStatusReason::TooLong;
        }
    }
    return PromptStatusReason::None;
}

void PromptWriteStatus(HWND dlg, std::wstring text) {
    PromptSetCtrlText(dlg, PromptIds(PromptState(dlg)).status, text);
}

void PromptSetStatus(HWND dlg, PromptStatusReason reason) {
    PromptWriteStatus(dlg, PromptStatusText(dlg, reason));
}

void PromptRefreshStatus(HWND dlg) {
    PromptSetStatus(dlg, PromptErrorStatusReason(dlg, PromptState(dlg).draft));
}

// ---- summary / provenance truth: ONE renderer for both surfaces ------------
// 261229 W3: the read-only Tab-1 truth panels (effective preview, built-in
// reference, preset inspection) are gone from BOTH surfaces; the single
// editable page keeps the compact summary line, the preset provenance line and
// the [Load default] resolver below.

std::string PromptProfileName(const PromptDialogState& st) {
    if (!st.profile_name.empty()) return st.profile_name;
    return st.resolve_profile_name ? st.resolve_profile_name() : std::string();
}

spcore::View PromptProfileView(const PromptDialogState& st) {
    spcore::ProfileInput profile;
    profile.prompt = st.seed.scope[0];
    profile.name = PromptProfileName(st);
    spcore::ViewInput input =
        PromptCoreInput(*st.config, SystemPromptScope::kOpenAi, &profile);
    input.draft_present = true;
    input.draft = st.draft.scope[0];
    return spcore::BuildView(input);
}

std::wstring PromptSummaryText(HWND dlg) {
    const PromptDialogState& st = PromptState(dlg);
    const std::string active_engine = PromptActiveEngineToken(dlg);
    if (PromptIsExplain(st)) {
        const spcore::View view = PromptCurrentView(st);
        return PromptReplaceTokenOnce(I18n::Get(StringId::SystemPromptEffective),
                                      L"{s}", PromptWinnerLabel(view)) +
               L" · " + PromptModeLabel(view.mode);
    }
    if (!st.profile) {
        return SystemPromptCompactSummaryLine(*st.config, st.scope, active_engine);
    }
    const spcore::View view = PromptProfileView(st);
    const std::wstring src = ToUtf16(st.config->type_source_language.empty()
        ? std::string("Auto Detect") : st.config->type_source_language);
    const std::wstring dst = ToUtf16(st.config->type_target_language.empty()
        ? std::string("English") : st.config->type_target_language);
    std::wstring summary = PromptReplaceTokenOnce(
        I18n::Get(StringId::SystemPromptEffective), L"{s}", PromptWinnerLabel(view));
    summary += L" \u00b7 " + PromptModeLabel(view.mode) + L" \u00b7 " + src +
               L" \u2192 " + dst;
    return summary;
}

std::wstring PromptProvenanceText(HWND dlg) {
    const PromptDialogState& st = PromptState(dlg);
    if (!st.profile) {
        const std::size_t index = static_cast<std::size_t>(st.scope);
        return SystemPromptPresetProvenanceText(*st.config, st.draft, st.scope,
                                               st.preset_origin[index]);
    }
    std::string text;
    if (st.draft.scope[0].mode == SystemPromptMode::Custom) {
        text = st.draft.scope[0].text;
    }
    for (std::size_t i = 0; i < st.config->system_prompt_presets.size(); ++i) {
        const SystemPromptPresetEntry& entry = st.config->system_prompt_presets[i];
        if (!entry.invalid && !entry.text.empty() && entry.text == text) {
            return PromptReplaceTokenOnce(
                I18n::Get(StringId::SystemPromptPresetLoadedFrom), L"{n}",
                std::to_wstring(i + 1));
        }
    }
    if (st.preset_origin[0] >= 0) {
        return PromptReplaceTokenOnce(
            I18n::Get(StringId::SystemPromptPresetModifiedFrom), L"{n}",
            std::to_wstring(st.preset_origin[0] + 1));
    }
    return I18n::Get(StringId::SystemPromptPresetProvenanceNone);
}

// 261229_0003 B U3/U4: the line directly above the edit names the source and
// mode of the text the user is looking at. Custom drafts name their selected
// scope; inherited/built-in previews name the core's winning scope.
std::wstring PromptAppliedProvenanceText(HWND dlg) {
    const PromptDialogState& st = PromptState(dlg);
    const SystemPromptScopeState state = PromptCurrentState(st);
    const spcore::View view = PromptCurrentView(st);
    std::wstring scope = PromptIsExplain(st)
        ? I18n::Get(StringId::PromptFamilyExplain)
        : (state.mode == SystemPromptMode::Custom
               ? SystemPromptScopeLabel(st.scope)
               : PromptWinnerLabel(view));
    std::wstring line = I18n::Get(StringId::PromptProvenanceLine);
    const SystemPromptMode mode = PromptIsExplain(st)
        ? state.mode
        : (state.mode == SystemPromptMode::Custom ? SystemPromptMode::Custom
                                                  : view.mode);
    line = PromptReplaceTokenOnce(std::move(line), L"{scope}", scope);
    line = PromptReplaceTokenOnce(std::move(line), L"{mode}", PromptModeLabel(mode));
    return line;
}

std::wstring PromptRouteText(HWND dlg) {
    const PromptDialogState& st = PromptState(dlg);
    const std::string engine = PromptActiveEngineToken(dlg);
    std::wstring line = I18n::Get(StringId::MenuEngine) + L": " + ToUtf16(engine);
    const auto model_for = [&](SystemPromptScope scope) -> std::wstring {
        if (scope == SystemPromptScope::kOpenAi) {
            return ToUtf16(st.openai_model_display.empty()
                ? ResolveOpenAiModelDisplay(*st.config) : st.openai_model_display);
        }
        if (scope == SystemPromptScope::kUserGguf) {
            return st.user_gguf_model_display.empty()
                ? I18n::Get(StringId::MenuEngineUserGguf)
                : ToUtf16(st.user_gguf_model_display);
        }
        if (st.has_local_model_identity) {
            return FormatPromptModelLine(st.local_model_identity);
        }
        return st.model_display.empty() ? std::wstring() : ToUtf16(st.model_display);
    };
    SystemPromptScope route_scope = st.scope;
    if (PromptIsExplain(st)) {
        route_scope = engine == "user_gguf" ? SystemPromptScope::kUserGguf
                                            : SystemPromptScope::kOpenAi;
    } else if (route_scope == SystemPromptScope::kCommon) {
        route_scope = engine == "openai" ? SystemPromptScope::kOpenAi
                   : engine == "user_gguf" ? SystemPromptScope::kUserGguf
                   : engine == "local" ? SystemPromptScope::kLocal
                                       : SystemPromptScope::kCommon;
    }
    if (route_scope != SystemPromptScope::kCommon) {
        const std::wstring model = model_for(route_scope);
        if (!model.empty()) line += L" \u00b7 " + model;
    }
    return line;
}

std::wstring PromptPreviewText(HWND dlg) {
    const PromptDialogState& st = PromptState(dlg);
    const SystemPromptScopeState state = PromptCurrentState(st);
    if (state.mode == SystemPromptMode::Custom) return ToUtf16(state.text);
    if (PromptIsExplain(st)) {
        // 270101 W1R-EXPLAIN2: the Explain bar offers exactly two states, both
        // of which have a real wire answer - Custom shows its own text above,
        // Builtin shows the built-in instruction. The old Empty arm (and the
        // sentence it implied) is unreachable now.
        // 261229_0003 B U4: Explain's built-in instruction is produced by the
        // same wire builder used by ExplainCompletion. The popup's per-run
        // mode/detail/language can vary; this is the default Plain/Standard/
        // English instruction the editor previews in Builtin mode.
        return ToUtf16(BuildExplainSystemPrompt(
            ExplainPromptMode::Plain, ExplainPromptDetail::Standard, "English"));
    }
    // 261230: the preview view is the route-aware hub view and, on the profile
    // surface, the draft-slot view — one helper for both surfaces.
    return ToUtf16(PromptPreviewView(st).effective_text);
}

// 261230 (BUILT-IN REFERENCE): the CEO report - Common / Local / User-GGUF in
// a non-Custom mode showed ONLY the dim no-system notice, so the built-in
// default the user asked to see was invisible ("내장 기본값을 클릭하더라도
// 아무것도 안 나와"). Those scopes genuinely send no system prompt on the local
// route, so the text below the notice is an honest REFERENCE, never prompt
// content and never a claim that it is sent: Common shows the OpenAI built-in
// default (BuildOpenAiSystemPrompt, the same bytes [Load default] stages),
// Local shows the official Hy-MT3 user-message instruction verbatim, and
// User-GGUF explains its per-model template. OpenAI keeps its real preview.
std::wstring PromptBuiltinReferenceText(const PromptDialogState& st) {
    if (st.config == nullptr) return {};
    if (st.profile || PromptIsExplain(st)) return {};
    switch (st.scope) {
        case SystemPromptScope::kOpenAi:
            return {};
        case SystemPromptScope::kCommon:
            return ToUtf16(BuildOpenAiSystemPrompt(st.config->type_source_language,
                                                   st.config->type_target_language));
        case SystemPromptScope::kLocal: {
            // 261230 (CEO report): the Local reference reached the box with
            // its raw placeholders ({target_lang} / {source_text}), which read
            // as a broken display. The template is the engine's real
            // user-message instruction, so the box keeps it but SUBSTITUTES
            // the braces: the target slot becomes the configured target
            // language's display name, the source slot the display-only
            // "<text to translate>" label.
            std::wstring reference = ToUtf16(spcore::kOfficialHymt3UserReference);
            const auto replace_all = [&reference](const wchar_t* needle,
                                                  const std::wstring& value) {
                std::size_t at = 0;
                while ((at = reference.find(needle, at)) != std::wstring::npos) {
                    reference.replace(at, std::wcslen(needle), value);
                    at += value.size();
                }
            };
            replace_all(L"{target_lang}",
                        I18n::GetLanguageDisplayName(st.config->type_target_language));
            replace_all(L"{source_text}",
                        I18n::Get(StringId::PromptReferenceSourceSlot));
            return reference;
        }
        case SystemPromptScope::kUserGguf:
            return I18n::Get(StringId::SystemPromptUserGgufNoTemplate);
        default:
            return {};
    }
}

// 261230: the box text the dialog writes for itself — the no-system notice,
// then (Local only, when a reference exists) the explanatory note, then the
// built-in reference. ONE helper feeds BOTH the writer (PromptShowEditText)
// and the matcher (PromptIsSyntheticBoxText) so the two can never drift: the
// note line is display-only explanation, never prompt content.
std::wstring PromptSyntheticBoxText(const PromptDialogState& st) {
    std::wstring box = I18n::Get(StringId::PromptEmptyNotice);
    const std::wstring reference = PromptBuiltinReferenceText(st);
    if (!reference.empty()) {
        if (st.scope == SystemPromptScope::kLocal) {
            box += std::wstring(L"\r\n\r\n") +
                   I18n::Get(StringId::SystemPromptLocalReferenceNote);
        }
        box += std::wstring(L"\r\n\r\n") + reference;
    }
    return box;
}

// 261230 (IN-BOX EMPTY NOTICE): an empty effective preview used to leave the
// big edit box blank — the only trace was a suffix on the provenance line
// (hub-only). Both surfaces now show the PromptEmptyNotice line inside the
// read-only box instead (painted text_dim by the WM_CTLCOLOR answer), followed
// by the built-in reference text of the scope when it has one. The box is
// still the LOCKED state: an empty Custom draft stays blank and editable.
// Writes the edit box for the state the user is looking at and returns the
// real preview text it was rendered from (the counter measures THAT text).
std::wstring PromptShowEditText(HWND dlg) {
    PromptDialogState& st = PromptState(dlg);
    const std::wstring preview = PromptPreviewText(dlg);
    const bool locked = PromptCurrentState(st).mode != SystemPromptMode::Custom;
    st.edit_empty_notice = locked && preview.empty();
    std::wstring box = preview;
    if (st.edit_empty_notice) {
        // 261230: ONE composed form (notice [+ Local note] + reference) shared
        // with the matcher below.
        box = PromptSyntheticBoxText(st);
    }
    PromptSetCtrlText(dlg, PromptIds(st).edit, box);
    return preview;
}

// 261230: the box text the dialog writes for itself (the no-system notice and
// the built-in reference below it) is a label, never content. A native
// multiline EDIT normalizes line breaks to CRLF on read-back, so the exact
// match strips CR on both sides before comparing the composed form — the
// SAME helper the writer used, so notice/note/reference can never drift.
bool PromptIsSyntheticBoxText(const PromptDialogState& st,
                              const std::wstring& text) {
    if (!st.edit_empty_notice) return false;
    const auto strip_cr = [](const std::wstring& in) {
        std::wstring out;
        out.reserve(in.size());
        for (wchar_t ch : in) {
            if (ch != L'\r') out.push_back(ch);
        }
        return out;
    };
    return strip_cr(text) == strip_cr(PromptSyntheticBoxText(st));
}

// 261230: the edit box's text as the user's own input. The dim empty-notice
// line and the built-in reference under it are labels, not content: every
// read-back (mode/scope switch, Edit as Custom, preset Save, the profile
// over-cap gate) treats them as an empty box.
std::wstring PromptEditUserText(HWND dlg) {
    const PromptDialogState& st = PromptState(dlg);
    std::wstring text = PromptEditText(dlg);
    if (PromptIsSyntheticBoxText(st, text)) {
        text.clear();
    }
    return text;
}

// 261229 W3: the [Load default] resolver. It reuses the exact spcore view the
// removed Tab-1 built-in panel rendered: the scope's built-in system-prompt
// text. The OpenAI-family scopes (the profile override this dialog edits, and
// the hub's OpenAI scope) carry a real built-in prompt (BuildOpenAiSystemPrompt);
// Common resolves through its OpenAI route; Local / User-GGUF / Explain have no
// built-in system prompt of their own (the official Hy-MT3 instruction lives in
// the user message), so they resolve to none - the caller then keeps the
// button disabled instead of inventing text (the unsupported-host discipline).
std::wstring PromptBuiltinDefaultText(HWND dlg) {
    const PromptDialogState& st = PromptState(dlg);
    if (st.config == nullptr) return {};
    if (st.profile) {
        const spcore::View view = PromptProfileView(st);
        if (!view.builtin_system_text.empty()) return ToUtf16(view.builtin_system_text);
        return ToUtf16(BuildOpenAiSystemPrompt(st.config->type_source_language,
                                               st.config->type_target_language));
    }
    if (PromptIsExplain(st)) return {};
    const spcore::ProfileInput profile = PromptActiveProfile(*st.config);
    const spcore::View view =
        spcore::BuildView(PromptCoreInput(*st.config, st.scope, &profile));
    if (st.scope == SystemPromptScope::kOpenAi) {
        if (!view.builtin_system_text.empty()) return ToUtf16(view.builtin_system_text);
        return ToUtf16(BuildOpenAiSystemPrompt(st.config->type_source_language,
                                               st.config->type_target_language));
    }
    if (st.scope == SystemPromptScope::kCommon) {
        // Common's built-in default is route-dependent; only its OpenAI route
        // carries a built-in system prompt.
        if (!view.openai_branch.builtin_system_text.empty()) {
            return ToUtf16(view.openai_branch.builtin_system_text);
        }
        return {};
    }
    // Local / User-GGUF: no built-in system prompt. A scope that inherits
    // (mode Inherit) from a Common scope with a concrete Custom text takes
    // that common default; otherwise there is none.
    const SystemPromptScopeState& own = PromptCurrentState(st);
    if (own.mode == SystemPromptMode::Inherit) {
        const SystemPromptScopeState& common =
            st.draft.scope[static_cast<std::size_t>(SystemPromptScope::kCommon)];
        if (common.mode == SystemPromptMode::Custom && !common.text.empty()) {
            return ToUtf16(common.text);
        }
    }
    return {};
}

void PromptRefreshTruth(HWND dlg) {
    PromptDialogState& st = PromptState(dlg);
    const PromptControlIds& ids = PromptIds(st);
    if (st.config == nullptr) return;
    const SystemPromptScopeState state = PromptCurrentState(st);
    const std::string active_engine = PromptActiveEngineToken(dlg);
    // 261207_0001 SR-DS-L2: the plaintext/per-request disclosure is
    // CONDITIONAL for Google. Google never receives the prompt, so when the
    // Google engine is active the disclosure carries the explicit Google
    // non-applicability note; the full no-secrets warning is shown verbatim
    // in every case and is never weakened.
    if (PromptIsExplain(st)) {
        PromptSetCtrlText(dlg, ids.warning, I18n::Get(StringId::SystemPromptPlaintextWarning));
    } else {
        PromptSetCtrlText(dlg, ids.warning,
            active_engine == "google"
                ? I18n::Get(StringId::SystemPromptPlaintextWarning) + L"\r\n" +
                      I18n::Get(StringId::SystemPromptGoogleNotApplicable)
                : I18n::Get(StringId::SystemPromptPlaintextWarning));
    }
    const bool dirty = PromptHasUnsaved(st);
    if (dirty) {
        st.applied_clean = false;
    }

    // Single-page compact summary + draft marker + mode hint + preset selector
    PromptSetCtrlText(dlg, ids.summary, PromptSummaryText(dlg));
    PromptSetCtrlText(dlg, ids.draft_marker,
                      dirty ? I18n::Get(StringId::SystemPromptUnsavedDraft)
                            : std::wstring());
    PromptSetCtrlText(dlg, ids.mode_hint, PromptIsExplain(st)
        ? (state.mode == SystemPromptMode::Custom
               ? I18n::Get(StringId::PromptExplainCustomHint)
               : I18n::Get(StringId::PromptExplainBuiltinPreview))
        : PromptModeHintText(state.mode));
    if (ids.preset_provenance != 0) {
        PromptSetCtrlText(dlg, ids.preset_provenance, PromptProvenanceText(dlg));
    }
    if (ids.provenance != 0) {
        // 261230: the 261229_0003 R1 PromptEmptyNotice suffix is gone from the
        // provenance body - the in-box notice (PromptShowEditText) already
        // names the empty state, and the suffix overflowed the 20px static.
        // The provenance line carries only scope + mode.
        const std::wstring provenance = PromptAppliedProvenanceText(dlg);
        PromptSetCtrlText(dlg, ids.provenance, provenance);
        PromptSetCtrlText(dlg, ids.route_line, PromptRouteText(dlg));
        PromptSetCtrlEnabled(dlg, ids.unlock,
                             state.mode != SystemPromptMode::Custom &&
                             state.mode != SystemPromptMode::Invalid);
    }
    PromptSyncPresetCombo(dlg);
    const std::size_t sel_slot =
        static_cast<std::size_t>(st.selected_preset_slot);
    const SystemPromptPresetEntry& selected_entry =
        st.config->system_prompt_presets[sel_slot];
    const bool loadable = !selected_entry.invalid && !selected_entry.text.empty();
    PromptSetCtrlEnabled(dlg, ids.preset_load, loadable);
    PromptSetCtrlEnabled(dlg, ids.preset_save, true);
    PromptSetCtrlEnabled(dlg, ids.preset_clear, true);
    if (ids.preset_load_default != 0) {
        // 261229 W3: [Load default] is live exactly when this scope has a
        // built-in default prompt text to fill; scopes without one keep it
        // disabled.
        PromptSetCtrlEnabled(dlg, ids.preset_load_default,
                             !PromptBuiltinDefaultText(dlg).empty());
    }

    // Footer Close/Cancel flip + status (the hub surface refreshes its error
    // precedence here; the profile surface writes its own status at the
    // refresh / read-back / action points exactly like SP-3b did).
    PromptSetCtrlText(dlg, ids.cancel,
        I18n::Get((st.applied_clean && !dirty)
                      ? StringId::SystemPromptCloseBtn
                      : StringId::DialogCancel));
    if (!st.profile) PromptRefreshStatus(dlg);
}

void PromptRefreshModelLine(HWND dlg) {
    // 261226_0001 review remediation: resolve the dialog's OWN state instead of
    // the hub's g_prompt. Both surfaces share this window (D3), so a profile
    // editor used to read the hub instance's scope/model payload - the wrong
    // profile name and the wrong model line. PromptState(dlg) is the merge's
    // single state accessor (GWLP_USERDATA, g_prompt only as its fallback).
    const PromptDialogState& ps = PromptState(dlg);
    if (HWND model = ::GetDlgItem(dlg, kIdPromptModelLine)) {
        std::wstring model_text;
        if (ps.scope == SystemPromptScope::kOpenAi) {
            model_text = ToUtf16(ps.openai_model_display.empty()
                ? ResolveOpenAiModelDisplay(*ps.config)
                : ps.openai_model_display);
        } else if (ps.scope == SystemPromptScope::kUserGguf) {
            // 261207_0001 SR-DS-L3: the User-GGUF row NEVER reads the
            // built-in raw-stem fallback (ps.model_display). An empty user
            // display shows the neutral user-model label instead, so a
            // built-in Hy-MT3/Hy-MT2 stem can never be mislabeled as the user
            // model by a default/future caller.
            if (!ps.user_gguf_model_display.empty()) {
                model_text = ToUtf16(ps.user_gguf_model_display);
            } else {
                model_text = I18n::Get(StringId::MenuEngineUserGguf);
            }
        } else if (ps.scope == SystemPromptScope::kLocal) {
            if (ps.has_local_model_identity) {
                model_text = emebalachat::FormatPromptModelLine(ps.local_model_identity);
            } else if (!ps.model_display.empty()) {
                model_text = ToUtf16(ps.model_display);
            } else {
                model_text = emebalachat::FormatPromptModelLine(ps.local_model_identity);
            }
        }
        PromptSetCtrlText(dlg, kIdPromptModelLine, model_text);
        ::ShowWindow(model, model_text.empty() ? SW_HIDE : SW_SHOW);
    }
}

// 261229 W3: ONE surface on both editors, so an Apply refusal only needs to
// put the caret on the offending control - there is no other page to reveal.
void PromptFocusControl(HWND dlg, int ctrl_id) {
    if (HWND ctrl = ::GetDlgItem(dlg, ctrl_id)) {
        ::SetFocus(ctrl);
    }
}

} // namespace

void RefreshLivePromptEditorModelDisplays(const HubRuntimeState& runtime) {
    if (g_prompt.hwnd == nullptr || !::IsWindow(g_prompt.hwnd)) return;
    g_prompt.openai_model_display = runtime.openai_model_display;
    g_prompt.user_gguf_model_display = runtime.user_gguf_model_display;
    PromptRefreshModelLine(g_prompt.hwnd);
    PromptRefreshTruth(g_prompt.hwnd);
}

void RefreshLivePromptEditorBuiltinIdentity(const BuiltinModelIdentity& id) {
    if (g_prompt.hwnd == nullptr || !::IsWindow(g_prompt.hwnd)) return;
    g_prompt.local_model_identity = id;
    g_prompt.has_local_model_identity = true;
    // model_display is the RAW official-stem fallback field (raw stem / raw
    // display contracts stay distinct), never a pre-formatted model line.
    g_prompt.model_display = DeriveBuiltinModelRawDisplay(id);
    PromptRefreshModelLine(g_prompt.hwnd);
}

namespace {

void PromptRefresh(HWND dlg) {
    PromptDialogState& st = PromptState(dlg);
    if (st.syncing) return;
    st.syncing = true;
    const PromptControlIds& ids = PromptIds(st);
    if (!st.profile) {
        const SystemPromptScopeState& state = PromptCurrentState(st);
        ::SendMessageW(::GetDlgItem(dlg, ids.scope), CB_SETCURSEL,
                       static_cast<WPARAM>(static_cast<int>(st.scope)), 0);
        PromptSyncModeComboLabels(dlg);
        PromptSelectMode(dlg, state.mode);
        // 261230: the box is written from the preview (PromptShowEditText adds
        // the dim empty-notice line when the preview is empty).
        const std::wstring preview = PromptShowEditText(dlg);
        PromptSetEditLocked(dlg, ids.edit, state.mode != SystemPromptMode::Custom);
        // 261229_0003 R1 (fix 1): the preview count goes through the same
        // UTF-16-unit choke point as the Custom counter.
        PromptSetCtrlText(dlg, ids.counter, PromptReplaceTokenOnce(
            I18n::Get(StringId::SystemPromptCounter), L"{n}",
            std::to_wstring(SystemPromptUtf16Units(ToUtf8(preview)))));
        if (PromptIsExplain(st)) {
            PromptSetCtrlText(dlg, kIdPromptModelLine, I18n::Get(StringId::PromptExplainBanner));
            PromptSetCtrlText(dlg, ids.hint, I18n::Get(StringId::PromptExplainCustomHint));
        } else {
            PromptRefreshModelLine(dlg);
            PromptSetCtrlText(dlg, ids.hint, I18n::Get(StringId::SystemPromptPlaceholderHint));
        }
        PromptRefreshTruth(dlg);
        PromptLayout(dlg);
        st.syncing = false;
        return;
    }
    const std::size_t index = PromptScopeIndex(st);
    if (index >= st.draft.scope.size()) {
        st.syncing = false;
        PromptRefreshStatus(dlg);
        return;
    }
    const SystemPromptScopeState& state = st.draft.scope[index];
    PromptSyncModeComboLabels(dlg);
    PromptSelectMode(dlg, state.mode);
    if (!st.profile) PromptRefreshModelLine(dlg);
    // 261230 (PROFILE SURFACE PARITY): the profile box is seeded from the
    // SAME preview helper as the hub (an Inherit profile used to show a blank
    // box instead of the text its route really sends, and an empty preview now
    // shows the dim notice line). Custom drafts still show their own text.
    const std::wstring preview = PromptShowEditText(dlg);
    PromptSetEditLocked(dlg, ids.edit, state.mode != SystemPromptMode::Custom);
    PromptSetCtrlText(dlg, ids.counter, PromptReplaceTokenOnce(
        I18n::Get(StringId::SystemPromptCounter), L"{n}",
        std::to_wstring(SystemPromptUtf16Units(ToUtf8(preview)))));
    PromptRefreshTruth(dlg);
    if (st.profile) {
        PromptSetStatus(dlg, state.mode == SystemPromptMode::Invalid
                                 ? PromptStatusReason::ScopeInvalid
                                 : (state.mode == SystemPromptMode::Custom &&
                                    SystemPromptUtf16Units(state.text) >
                                        kSystemPromptUiCharCap)
                                       ? PromptStatusReason::OverCapLoaded
                                       : PromptStatusReason::None);
    }
    ::RedrawWindow(dlg, nullptr, nullptr, RDW_INVALIDATE | RDW_ALLCHILDREN);
    st.syncing = false;
}

void PromptReadCurrent(HWND dlg) {
    PromptDialogState& st = PromptState(dlg);
    if (st.syncing) return;
    const PromptControlIds& ids = PromptIds(st);
    if (PromptIsExplain(st)) {
        // 270101 W1R-EXPLAIN2: the combo mirrors the two-state bar, so the
        // read-back maps straight onto Builtin/Custom. Anything else keeps the
        // state's own mode (an Invalid explain state is unreachable today; the
        // arm stays as the fail-safe it was).
        const int mode_sel = static_cast<int>(::SendMessageW(
            ::GetDlgItem(dlg, ids.mode_combo), CB_GETCURSEL, 0, 0));
        SystemPromptMode mode = PromptExplainModeIndex(st.explain_draft.mode) == 1
            ? SystemPromptMode::Custom : SystemPromptMode::Builtin;
        if (mode_sel == 0 || mode_sel == 1) {
            mode = PromptExplainModeAt(mode_sel);
        } else if (st.explain_draft.mode == SystemPromptMode::Invalid) {
            mode = SystemPromptMode::Invalid;
        }
        // 261230: the dim empty-notice label is never content.
        const std::string text = mode == SystemPromptMode::Custom
            ? ToUtf8(PromptEditUserText(dlg)) : std::string();
        st.explain_draft = SystemPromptStateFromUiText(text, mode);
        // 261229_0003 R1 (fix 1): count UTF-16 code units - the SAME unit the
        // apply gate measures (SystemPromptUtf16Units > kSystemPromptUiCharCap),
        // never the UTF-8 byte length (a Korean prompt read ~3x too high and
        // showed a stale number next to an apply that accepted it).
        const std::size_t counter_units = mode == SystemPromptMode::Custom
            ? SystemPromptUtf16Units(st.explain_draft.text)
            : SystemPromptUtf16Units(ToUtf8(PromptPreviewText(dlg)));
        PromptSetCtrlText(dlg, ids.counter, PromptReplaceTokenOnce(
            I18n::Get(StringId::SystemPromptCounter), L"{n}",
            std::to_wstring(counter_units)));
        PromptSetEditLocked(dlg, ids.edit, mode != SystemPromptMode::Custom);
        PromptRefreshTruth(dlg);
        return;
    }
    const std::size_t index = PromptScopeIndex(st);
    if (index >= st.draft.scope.size()) return;
    const int mode_sel = static_cast<int>(::SendMessageW(
        ::GetDlgItem(dlg, ids.mode_combo), CB_GETCURSEL, 0, 0));
    SystemPromptMode mode = SystemPromptMode::Inherit;
    if (mode_sel >= 0 && mode_sel <= 3) {
        mode = static_cast<SystemPromptMode>(mode_sel);
    } else if (st.draft.scope[index].mode == SystemPromptMode::Invalid ||
               st.draft.scope[index].mode > SystemPromptMode::Invalid) {
        mode = SystemPromptMode::Invalid;
    }
    // 261230: the dim empty-notice label is never content — the read-back
    // treats it as an empty box (a mode/scope switch never adopts it).
    const std::wstring text = PromptEditUserText(dlg);
    const std::string utf8 = ToUtf8(text);
    // 261203_0001 SP-3a designer F1 (sp-ui-r1): the read-back is the UNFOLDED
    // UI state - the Custom+"" -> Empty fold belongs to the explicit apply,
    // so the mode the user selected is never re-rendered as Empty with a
    // greyed-out edit before then.
    st.draft.scope[index] = SystemPromptStateFromUiText(utf8, mode);
    PromptSetCtrlText(dlg, ids.counter, PromptReplaceTokenOnce(
        I18n::Get(StringId::SystemPromptCounter), L"{n}", std::to_wstring(text.size())));
    PromptSetEditLocked(dlg, ids.edit, mode != SystemPromptMode::Custom);
    PromptRefreshTruth(dlg);
    if (st.profile) PromptRefreshStatus(dlg);
}

void PromptEditAsCustom(HWND dlg) {
    PromptDialogState& st = PromptState(dlg);
    if (st.profile) return;
    PromptReadCurrent(dlg);
    // 261230: an empty preview (dim notice in the box) unlocks to an EMPTY
    // Custom draft, never the notice wording.
    const std::wstring preview = PromptEditUserText(dlg);
    PromptCurrentState(st) = SystemPromptStateFromUiText(
        ToUtf8(preview), SystemPromptMode::Custom);
    st.applied_clean = false;
    PromptRefresh(dlg);
    PromptFocusControl(dlg, PromptIds(st).edit);
}

void PromptApply(HWND dlg) {
    PromptDialogState& st = PromptState(dlg);
    const PromptControlIds& ids = PromptIds(st);
    PromptReadCurrent(dlg);
    if (st.profile) {
        // SP-3b apply gate: an over-cap read-back and an unrepaired Invalid
        // are REFUSED with the honest notice while the dialog stays open.
        // 261230: the dim empty-notice line measures as an empty box.
        const std::wstring text = PromptEditUserText(dlg);
        if (text.size() > kSystemPromptUiCharCap) {
            PromptFocusControl(dlg, ids.edit);
            PromptSetStatus(dlg, PromptStatusReason::TooLong);
            return;
        }
        if (st.draft.scope[0].mode == SystemPromptMode::Invalid) {
            PromptFocusControl(dlg, ids.mode_combo);
            PromptSetStatus(dlg, PromptStatusReason::ScopeInvalid);
            return;
        }
        // The shared choke fold runs ONLY here: a staged Custom+"" commits as
        // the explicit Empty and the fold notice is published to the caller.
        const bool was_custom_empty =
            st.draft.scope[0].mode == SystemPromptMode::Custom &&
            st.draft.scope[0].text.empty();
        const SystemPromptScopeState folded = SystemPromptStateFromText(
            st.draft.scope[0].text, SystemPromptUtf16Units(st.draft.scope[0].text),
            st.draft.scope[0].mode);
        const bool notice_fold =
            was_custom_empty && folded.mode == SystemPromptMode::Empty;
        if (st.out_state != nullptr) {
            *st.out_state = NormalizeSystemPromptUiState(folded);
        }
        if (st.out_applied != nullptr) *st.out_applied = true;
        if (st.fold_notice_sink) st.fold_notice_sink(notice_fold);
        if (st.parent != nullptr) {
            ::PostMessageW(st.parent, kOpenAiMsgPromptApplied, 0, 0);
        }
        if (st.modeless) {
            ::DestroyWindow(dlg);
        } else {
            ::EndDialog(dlg, IDOK);
        }
        return;
    }
    // 270101 W1R-ASYM: [Apply] commits BOTH families in one transaction. The
    // old shape returned early whenever the Explain family was visible (it
    // saved explain_draft alone, then flipped Cancel to Close), so unsaved
    // Translation edits were silently dropped through the same button. The
    // explain draft is folded to its two-state wire truth FIRST, so the dirty
    // compare below, the config write and the seed all see the same value.
    PromptFoldExplainDraft(st.explain_draft);
    if (SystemPromptUtf16Units(st.explain_draft.text) > kSystemPromptUiCharCap) {
        PromptFocusControl(dlg, ids.edit);
        PromptSetStatus(dlg, PromptStatusReason::TooLong);
        return;
    }
    const std::size_t current_index = static_cast<std::size_t>(st.scope);
    if (current_index >= st.draft.scope.size()) {
        PromptFocusControl(dlg, ids.mode_combo);
        PromptSetStatus(dlg, PromptStatusReason::ScopeInvalid);
        return;
    }
    const bool current_invalid = st.draft.scope[current_index].mode == SystemPromptMode::Invalid;
    // 261203_0001 SP-3a designer F1 (sp-ui-r1): the shared choke fold runs
    // ONLY here - the explicit apply (the SP-3b SpEditorClose parity). A
    // staged Custom+"" therefore commits as the explicit Empty, and never
    // folds on the read-back path before the user applies.
    SystemPromptEditorDraft folded = st.draft;
    bool notice_fold = false;
    for (auto& state : folded.scope) {
        const bool touched = state.touched;
        const bool was_custom_empty =
            state.mode == SystemPromptMode::Custom && state.text.empty();
        state = SystemPromptStateFromText(state.text, SystemPromptUtf16Units(state.text),
                                          state.mode);
        // 261205_0002 (U6): an explicit Custom+"" commits as Empty — the apply
        // says so instead of a bare "saved".
        if (was_custom_empty && state.mode == SystemPromptMode::Empty) notice_fold = true;
        state.touched = touched;
    }
    if (current_invalid) {
        // 261205_0002 (U7) / 261207_0001 SR-KIMI-L1: this save attempt is
        // REQUIRED and intentional (the U7 pin "unchanged Invalid reaches
        // real save refusal" counts exactly one save_config call here). It
        // routes through the real SaveToFile gate, which fail-closes while
        // any scope is Invalid (HasInvalidSystemPrompts), so on-disk bytes
        // are preserved and the caption below is the repair wording — never
        // a misleading "saved". Do not drop the call: removing it would
        // bypass the very gate this contract verifies.
        const bool saved = st.actions.save_config
            ? st.actions.save_config(*st.config)
            : st.config->SaveToFile();
        (void)saved;
        PromptRefresh(dlg);
        PromptFocusControl(dlg, ids.mode_combo);
        // 261205_0002 (U7): Invalid gets its own repair wording, not the
        // generic save-failure sentence.
        PromptSetStatus(dlg, PromptStatusReason::ScopeInvalid);
        return;
    }
    if (st.config->HasInvalidSystemPromptPresets()) {
        PromptFocusControl(dlg, kIdPromptPresetCombo);
        PromptSetStatus(dlg, PromptStatusReason::BankInvalid);
        return;
    }
    const PromptStatusReason err_reason = PromptErrorStatusReason(dlg, st.draft);
    if (err_reason != PromptStatusReason::None) {
        PromptFocusControl(
            dlg,
            err_reason == PromptStatusReason::ScopeInvalid ? ids.mode_combo : ids.edit);
        PromptRefreshStatus(dlg);
        return;
    }
    const bool explain_dirty = st.explain_draft.mode != st.explain_seed.mode ||
        (st.explain_draft.mode == SystemPromptMode::Custom &&
         st.explain_draft.text != st.explain_seed.text);
    if (SystemPromptDraftsEqual(folded, st.seed) && !explain_dirty) {
        st.draft = folded;
        st.applied_clean = true;
        PromptRefresh(dlg);
        PromptSetStatus(dlg, notice_fold ? PromptStatusReason::FoldedEmpty
                                         : PromptStatusReason::Saved);
        return;
    }
    const SystemPromptEditorDraft before = MakeSystemPromptEditorDraft(*st.config);
    if (st.config->HasInvalidSystemPromptPresets()) {
        PromptFocusControl(dlg, kIdPromptPresetCombo);
        PromptSetStatus(dlg, PromptStatusReason::BankInvalid);
        return;
    }
    const PromptStatusReason pre_save_err = PromptErrorStatusReason(dlg, st.draft);
    if (pre_save_err != PromptStatusReason::None) {
        PromptFocusControl(
            dlg,
            pre_save_err == PromptStatusReason::ScopeInvalid ? ids.mode_combo : ids.edit);
        PromptRefreshStatus(dlg);
        return;
    }
    const std::string explain_before = st.config->GetExplainSystemPrompt();
    st.config->SetExplainSystemPrompt(st.explain_draft.mode == SystemPromptMode::Custom
        ? st.explain_draft.text : std::string());
    ApplySystemPromptDraft(*st.config, folded);
    const bool saved = st.actions.save_config
        ? st.actions.save_config(*st.config)
        : st.config->SaveToFile();
    if (!saved) {
        ApplySystemPromptDraft(*st.config, before);
        st.config->SetExplainSystemPrompt(explain_before);
        PromptRefresh(dlg);
        PromptFocusControl(dlg, ids.accept);
        PromptSetStatus(dlg, PromptStatusReason::SaveFailed);
        return;
    }
    st.seed = folded;
    st.draft = folded;
    // 270101 W1R-EXPLAIN2: the committed explain state is the folded two-state
    // value (Custom keeps its text, Builtin is the empty config string).
    PromptFoldExplainDraft(st.explain_draft);
    st.explain_seed = st.explain_draft;
    st.applied_clean = true;
    PromptRefresh(dlg);
    if (st.actions.after_apply) st.actions.after_apply(folded);
    PromptSetStatus(dlg, notice_fold ? PromptStatusReason::FoldedEmpty
                                     : PromptStatusReason::Saved);
}

void PromptCancel(HWND dlg) {
    const PromptDialogState& st = PromptState(dlg);
    if (st.profile && !st.modeless) {
        ::EndDialog(dlg, IDCANCEL);
        return;
    }
    ::DestroyWindow(dlg);
}

// ---- 261205_0002 S7: the shared three-slot preset bank verbs ---------------
// Load copies text into the selected scope as a Custom draft (Apply required).
// Save/Clear persist the bank IMMEDIATELY as their own transaction and never
// touch the active scope; a failed persist rolls the slot back to its seed
// value and says so. Later bank edits never mutate a scope that loaded
// earlier (copy-in semantics — the draft owns its own bytes).
// 261226_0001 D3: the SAME verbs serve the hub and the injected profile scope.

int PromptSelectedPresetSlot(const PromptDialogState& st) {
    HWND combo = ::GetDlgItem(st.hwnd, PromptIds(st).preset_combo);
    const LRESULT sel = combo ? ::SendMessageW(combo, CB_GETCURSEL, 0, 0) : CB_ERR;
    if (sel >= 0 && sel < static_cast<LRESULT>(kSystemPromptPresetSlots)) {
        return static_cast<int>(sel);
    }
    if (st.selected_preset_slot >= 0 &&
        st.selected_preset_slot < static_cast<int>(kSystemPromptPresetSlots)) {
        return st.selected_preset_slot;
    }
    return 0;
}

std::wstring PromptPresetToken(std::wstring text, int slot) {
    return PromptReplaceTokenOnce(std::move(text), L"{n}",
                                  std::to_wstring(slot + 1));
}

bool PromptConfirmSlotAction(HWND dlg, int slot) {
    PromptDialogState& st = PromptState(dlg);
    if (st.actions.confirm_overwrite) {
        return st.actions.confirm_overwrite(slot);
    }
    const std::wstring body =
        PromptPresetToken(I18n::Get(StringId::SystemPromptPresetOverwriteConfirm), slot);
    return ::MessageBoxW(dlg, body.c_str(),
                         I18n::Get(StringId::SystemPromptEditorTitle).c_str(),
                         MB_YESNO | MB_ICONQUESTION) == IDYES;
}

// The ONE persist step of the unified editor. Hub: the injected writer, else
// AppConfig::SaveToFile (the production default). Profile: EXPLICIT-writer-only
// — without a caller writer (or an unchanged slot) the bank change rolls back
// and never falls back to a shadow SaveToFile (261205_0002 R1-01 / R2-08).
bool PromptPersistConfig(HWND dlg, bool changed) {
    PromptDialogState& st = PromptState(dlg);
    if (st.profile) {
        return changed && st.actions.save_config != nullptr &&
               st.actions.save_config(*st.config);
    }
    return st.actions.save_config ? st.actions.save_config(*st.config)
                                  : st.config->SaveToFile();
}

// 261205_0002 fix round 2 (R2-03): the failed-write undo is ONE shared
// non-clearing verb (AppConfig::RollbackSystemPromptPreset) on both surfaces —
// the former inline restore branches re-granted the container-repair privilege
// to an undo (R1-16's sibling class). Undo restores bytes AND damage flags,
// never lifts the gate.
bool PromptPresetPersistOrRollBack(HWND dlg, int slot,
                                   const SystemPromptPresetSnapshot& before,
                                   bool changed, const std::wstring& success) {
    PromptDialogState& st = PromptState(dlg);
    const bool saved = PromptPersistConfig(dlg, changed);
    if (!saved) {
        st.config->RollbackSystemPromptPreset(before);
    }
    PromptRefresh(dlg);
    PromptWriteStatus(dlg, saved ? success
                                 : PromptPresetToken(
                                       I18n::Get(StringId::SystemPromptPresetSaveFailed),
                                       slot));
    return saved;
}

void PromptPresetLoad(HWND dlg, int slot) {
    PromptDialogState& st = PromptState(dlg);
    if (slot < 0 || slot >= static_cast<int>(kSystemPromptPresetSlots)) return;
    if (st.config == nullptr) return;
    const SystemPromptPresetEntry& entry =
        st.config->system_prompt_presets[static_cast<std::size_t>(slot)];
    if (entry.invalid || entry.text.empty()) return;
    PromptReadCurrent(dlg);
    const std::size_t index = PromptScopeIndex(st);
    if (index >= st.draft.scope.size()) return;
    // Copy-in: the scope draft owns its own bytes from here on.
    st.draft.scope[index] =
        SystemPromptStateFromUiText(entry.text, SystemPromptMode::Custom);
    st.preset_origin[index] = slot;
    st.applied_clean = false;
    PromptRefresh(dlg);
}

void PromptPresetSave(HWND dlg, int slot) {
    PromptDialogState& st = PromptState(dlg);
    if (slot < 0 || slot >= static_cast<int>(kSystemPromptPresetSlots)) return;
    if (st.config == nullptr) return;
    PromptReadCurrent(dlg);
    // 261230: Save-current never stores the dim empty-notice label as text.
    const std::wstring text = PromptEditUserText(dlg);
    if (text.size() > kSystemPromptUiCharCap) {
        PromptSetStatus(dlg, PromptStatusReason::TooLong);
        return;
    }
    const std::optional<SystemPromptPresetSnapshot> before =
        st.config->SnapshotSystemPromptPreset(static_cast<std::size_t>(slot));
    if (!before) return;
    const SystemPromptPresetEntry& before_entry = before->entry;
    const bool occupied = !before_entry.text.empty() || !before_entry.name.empty();
    if (occupied && !PromptConfirmSlotAction(dlg, slot)) return;
    SystemPromptPresetEntry entry;
    entry.name = before_entry.name.empty()
        ? ToUtf8(PromptPresetToken(
              I18n::Get(StringId::SystemPromptPresetDefaultName), slot))
        : before_entry.name;
    entry.text = ToUtf8(text);
    const bool changed =
        st.config->SetSystemPromptPreset(static_cast<std::size_t>(slot), entry);
    if (!changed && !st.profile) {
        PromptWriteStatus(dlg,
                          PromptPresetToken(
                              I18n::Get(StringId::SystemPromptPresetSaveFailed), slot));
        return;
    }
    PromptPresetPersistOrRollBack(
        dlg, slot, *before, changed,
        PromptPresetToken(I18n::Get(StringId::SystemPromptPresetSaved), slot));
}

void PromptPresetClear(HWND dlg, int slot) {
    PromptDialogState& st = PromptState(dlg);
    if (slot < 0 || slot >= static_cast<int>(kSystemPromptPresetSlots)) return;
    if (st.config == nullptr) return;
    const std::optional<SystemPromptPresetSnapshot> before =
        st.config->SnapshotSystemPromptPreset(static_cast<std::size_t>(slot));
    if (!before) return;
    const SystemPromptPresetEntry& before_entry = before->entry;
    const bool occupied = !before_entry.text.empty() || !before_entry.name.empty();
    if (occupied && !PromptConfirmSlotAction(dlg, slot)) return;
    const bool changed =
        st.config->ClearSystemPromptPreset(static_cast<std::size_t>(slot));
    if (!changed && !st.profile) {
        PromptWriteStatus(dlg,
                          PromptPresetToken(
                              I18n::Get(StringId::SystemPromptPresetSaveFailed), slot));
        return;
    }
    PromptPresetPersistOrRollBack(
        dlg, slot, *before, changed,
        PromptPresetToken(I18n::Get(StringId::SystemPromptPresetCleared), slot));
}

// 261229 W3: [Load default] fills the edit with THIS scope's built-in default
// prompt text and stages it as a Custom draft (what you see is what is sent).
// It is a draft-only verb like a preset Load: nothing is persisted until
// Apply, and the shared preset bank is never touched.
void PromptLoadDefault(HWND dlg) {
    PromptDialogState& st = PromptState(dlg);
    if (st.config == nullptr) return;
    const std::wstring text = PromptBuiltinDefaultText(dlg);
    if (text.empty()) return;
    PromptReadCurrent(dlg);
    if (PromptIsExplain(st)) {
        st.explain_draft =
            SystemPromptStateFromUiText(ToUtf8(text), SystemPromptMode::Custom);
        st.applied_clean = false;
        PromptRefresh(dlg);
        return;
    }
    const std::size_t index = PromptScopeIndex(st);
    if (index >= st.draft.scope.size()) return;
    st.draft.scope[index] =
        SystemPromptStateFromUiText(ToUtf8(text), SystemPromptMode::Custom);
    st.applied_clean = false;
    PromptRefresh(dlg);
}

// 261203_0001 SP-3b (profile surface, moved here by 261226_0001 D3): the
// profile prompt editor template. Since 261229 W3 it is ONE editing surface:
// 19 DLGTEMPLATE items, 432x340 DLU (was 27 items / 432x375 with a runtime
// 2-tab strip). The Tab-1 status panels and the paragraph rows are retired;
// the edit grew 132 -> 160 DLU; [Load default] sits next to the preset action
// buttons.
constexpr short kSpEditHeightDlu = 160;
constexpr short kSpWarningHeightDlu = 26;
static_assert(101 + kSpEditHeightDlu + 4 == 265 &&
                  265 + kSpWarningHeightDlu == 291 &&
                  291 + 6 == 297 &&
                  297 + 20 + 3 == 320 &&
                  320 + 14 + 6 == kSpEditorHeightDlu,
              "261229 W3: the single-surface profile template height must equal "
              "kSpEditorHeightDlu");
void BuildProfilePromptEditorTemplate(TemplateBuilder& tb) {
    const DWORD LBL = WS_CHILD | WS_VISIBLE;
    const DWORD LBL_R = WS_CHILD | WS_VISIBLE | SS_RIGHT;
    const DWORD LBL_ELLIPSIS = WS_CHILD | WS_VISIBLE | SS_NOPREFIX | SS_ENDELLIPSIS;
    const DWORD BTN = WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON;
    const DWORD COMBO_LIST = WS_CHILD | WS_VISIBLE | WS_BORDER | WS_TABSTOP |
                             WS_VSCROLL | CBS_DROPDOWNLIST;
    const DWORD EDT = WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_BORDER | ES_MULTILINE |
                      ES_WANTRETURN | ES_AUTOVSCROLL | WS_VSCROLL;
    const WORD STATIC_CLS = 0x0082;
    const WORD BTN_CLS = 0x0080;
    const WORD EDIT_CLS = 0x0081;
    const WORD COMBO_CLS = 0x0085;

    // ---- Scope row + mode selector (y=6..49, 5 items) ----
    tb.AddItem(LBL_ELLIPSIS, 8, 6, 288, 12, kIdSpSummary, STATIC_CLS, L"");
    tb.AddItem(LBL_R, 300, 6, 124, 12, kIdSpDraftMarker, STATIC_CLS, L"");
    tb.AddItem(LBL, 8, 23, 72, 10, kIdSpModeLabel, STATIC_CLS,
               I18n::Get(StringId::SystemPromptModeLabel));
    tb.AddItem(COMBO_LIST, 84, 21, 340, 120, kIdSpModeCombo, COMBO_CLS, L"");
    tb.AddItem(LBL, 8, 37, 416, 12, kIdSpModeHint, STATIC_CLS, L"");
    // ---- Preset selector row: combo + [Load default][Load][Save][Clear] ----
    tb.AddItem(LBL, 8, 55, 72, 10, kIdSpPresetLabel, STATIC_CLS,
               I18n::Get(StringId::SystemPromptPresetLabel));
    tb.AddItem(COMBO_LIST, 84, 53, 120, 120, kIdSpPresetCombo, COMBO_CLS, L"");
    tb.AddItem(BTN, 208, 52, 68, 14, kIdSpLoadDefault, BTN_CLS,
               I18n::Get(StringId::SystemPromptLoadDefault));
    tb.AddItem(BTN, 280, 52, 44, 14, kIdSpPresetLoad, BTN_CLS,
               I18n::Get(StringId::SystemPromptPresetLoadBtn));
    tb.AddItem(BTN, 328, 52, 44, 14, kIdSpPresetSave, BTN_CLS,
               I18n::Get(StringId::SystemPromptPresetSaveBtn));
    tb.AddItem(BTN, 376, 52, 48, 14, kIdSpPresetClear, BTN_CLS,
               I18n::Get(StringId::SystemPromptPresetClearBtn));
    // ---- Edit surface (y=69..291, 5 items) ----
    tb.AddItem(LBL, 8, 69, 260, 10, kIdSpTextLabel, STATIC_CLS,
               I18n::Get(StringId::SystemPromptTextLabel));
    tb.AddItem(LBL_R, 272, 69, 152, 10, kIdSpCounter, STATIC_CLS, L"");
    tb.AddItem(LBL, 8, 81, 416, 18, kIdSpHint, STATIC_CLS,
               I18n::Get(StringId::SystemPromptPlaceholderHint));
    tb.AddItem(EDT, 8, 101, 416, kSpEditHeightDlu, kIdSpEdit, EDIT_CLS, L"");
    tb.AddItem(LBL, 8, 265, 416, kSpWarningHeightDlu, kIdSpWarning, STATIC_CLS,
               I18n::Get(StringId::SystemPromptPlaintextWarning));

    // ---- Footer (y=297..340, 3 items) ----
    tb.AddItem(LBL, 8, 297, 416, 20, kIdSpStatus, STATIC_CLS, L"");
    tb.AddItem(BTN | BS_DEFPUSHBUTTON, 8, 320, 90, 14, kIdSpOk, BTN_CLS,
               I18n::Get(StringId::DialogOk));
    tb.AddItem(BTN, 104, 320, 90, 14, kIdSpCancel, BTN_CLS,
               I18n::Get(StringId::DialogCancel));
}

namespace {

struct PromptProfileControlRect {
    WORD id;
    RECT xywh;
};

// 261229 W3: the authored tuple table of the SINGLE-SURFACE profile template.
// Every row is the exact (x, y, w, h) the template builder passes to AddItem;
// the retired tab strip (kIdSpTab) and the Tab-1 / paragraph rows are gone.
constexpr PromptProfileControlRect kPromptProfileControlRects[] = {
    {kIdSpSummary, {8, 6, 288, 12}},
    {kIdSpDraftMarker, {300, 6, 124, 12}},
    {kIdSpModeLabel, {8, 23, 72, 10}},
    {kIdSpModeCombo, {84, 21, 340, 120}},
    {kIdSpModeHint, {8, 37, 416, 12}},
    {kIdSpPresetLabel, {8, 55, 72, 10}},
    {kIdSpPresetCombo, {84, 53, 120, 120}},
    {kIdSpLoadDefault, {208, 52, 68, 14}},
    {kIdSpPresetLoad, {280, 52, 44, 14}},
    {kIdSpPresetSave, {328, 52, 44, 14}},
    {kIdSpPresetClear, {376, 52, 48, 14}},
    {kIdSpTextLabel, {8, 69, 260, 10}},
    {kIdSpCounter, {272, 69, 152, 10}},
    {kIdSpHint, {8, 81, 416, 18}},
    {kIdSpEdit, {8, 101, 416, kSpEditHeightDlu}},
    {kIdSpWarning, {8, 265, 416, kSpWarningHeightDlu}},
    {kIdSpStatus, {8, 297, 416, 20}},
    {kIdSpOk, {8, 320, 90, 14}},
    {kIdSpCancel, {104, 320, 90, 14}},
};

void PromptRemapProfileControls(HWND dlg) {
    // 261228 P1-A: the profile surface has no runtime layout pass, so restore
    // every template child from its authored DLU x/y/width/height tuple.
    // 261229 W3: there is no tab strip to size any more.
    for (const auto& item : kPromptProfileControlRects) {
        HWND control = ::GetDlgItem(dlg, item.id);
        if (control == nullptr) continue;
        RECT rc{item.xywh.left, item.xywh.top,
                 item.xywh.left + item.xywh.right,
                 item.xywh.top + item.xywh.bottom};
        ::MapDialogRect(dlg, &rc);
        ::SetWindowPos(control, nullptr, rc.left, rc.top,
                       rc.right - rc.left, rc.bottom - rc.top,
                       SWP_NOZORDER | SWP_NOACTIVATE);
    }
}

void PromptFitProfileEditorToMonitor(HWND dlg) {
    // 261228 P1-B / 261229 W3: compress the single editing page from one
    // deficit budget (edit, then the warning line), then re-anchor the shared
    // footer. Every flexible row keeps its authored gap.
    RECT rc{};
    ::GetWindowRect(dlg, &rc);
    HMONITOR monitor = ::MonitorFromWindow(dlg, MONITOR_DEFAULTTONEAREST);
    MONITORINFO info{};
    info.cbSize = sizeof(info);
    if (monitor == nullptr || !::GetMonitorInfoW(monitor, &info)) return;

    const int width = rc.right - rc.left;
    const int max_height =
        (std::max)(480, static_cast<int>(info.rcWork.bottom - info.rcWork.top) - 40);
    const int height =
        (std::min)(static_cast<int>(rc.bottom - rc.top), max_height);
    if (height != rc.bottom - rc.top) {
        ::SetWindowPos(dlg, nullptr, rc.left, rc.top, width, height,
                       SWP_NOZORDER | SWP_NOACTIVATE);
        rc.bottom = rc.top + height;
    }
    const POINT origin =
        ui::ClampWindowOrigin(rc.left, rc.top, width, height, 0, info.rcWork);
    if (origin.x != rc.left || origin.y != rc.top) {
        ::SetWindowPos(dlg, nullptr, origin.x, origin.y, 0, 0,
                       SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
    }

    RECT client{};
    ::GetClientRect(dlg, &client);
    RECT template_height{0, 0, 0, kSpEditorHeightDlu};
    ::MapDialogRect(dlg, &template_height);
    const int deficit_px = template_height.bottom - client.bottom;
    if (deficit_px <= 0) return;

    const auto map_height = [&](int dlu) {
        RECT mapped{0, 0, 0, dlu};
        ::MapDialogRect(dlg, &mapped);
        return (std::max)(0, static_cast<int>(mapped.bottom));
    };
    RECT one_dlu{0, 0, 0, 1};
    ::MapDialogRect(dlg, &one_dlu);
    const int dlu_px = (std::max)(1, static_cast<int>(one_dlu.bottom));
    const int deficit_dlu = (deficit_px + dlu_px - 1) / dlu_px;

    // 261229 W3: the single-surface budget (was 92 + 24 + the Tab-1 columns).
    constexpr int kEditCapacity = kSpEditHeightDlu - 40;
    constexpr int kWarningCapacity = kSpWarningHeightDlu - 10;
    constexpr int kTotalCapacity = kEditCapacity + kWarningCapacity;
    const int move_up_dlu = (std::min)(deficit_dlu, kTotalCapacity);
    if (move_up_dlu <= 0) return;
    const int move_up_px = map_height(move_up_dlu);

    const int edit_shrink_dlu = (std::min)(move_up_dlu, kEditCapacity);
    const int warning_shrink_dlu =
        (std::min)(move_up_dlu - edit_shrink_dlu, kWarningCapacity);

    const auto shrink_control = [&](WORD id, int shrink_dlu, int minimum_dlu) {
        HWND control = ::GetDlgItem(dlg, id);
        if (control == nullptr) return 0;
        RECT control_client{};
        ::GetClientRect(control, &control_client);
        const int minimum_px = map_height(minimum_dlu);
        const int shrink_px =
            (std::min)(map_height(shrink_dlu),
                       (std::max)(0, static_cast<int>(control_client.bottom) - minimum_px));
        if (shrink_px > 0) {
            ::SetWindowPos(control, nullptr, 0, 0, 0,
                           control_client.bottom - shrink_px,
                           SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
        }
        return shrink_px;
    };
    const auto move_control_up = [&](WORD id, int pixels) {
        if (pixels <= 0) return;
        HWND control = ::GetDlgItem(dlg, id);
        if (control == nullptr) return;
        RECT control_rc{};
        ::GetWindowRect(control, &control_rc);
        ::MapWindowPoints(HWND_DESKTOP, dlg,
                          reinterpret_cast<POINT*>(&control_rc), 2);
        ::SetWindowPos(control, nullptr, control_rc.left, control_rc.top - pixels,
                       0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
    };

    const int edit_shrink_px = shrink_control(kIdSpEdit, edit_shrink_dlu, 40);
    const int warning_shrink_px = shrink_control(kIdSpWarning, warning_shrink_dlu, 10);

    // 261228 P1-B2 (final-review) / 261229 W3: the prefix slide (the rows
    // above the edit) is capped by the headroom between the client top and the
    // first content row (kIdSpSummary, authored y=6 DLU) minus a 2 DLU inset.
    // The retired tab strip used to be that anchor. An uncapped slide would
    // push the summary/mode rows off the client top at large deficits.
    // Whatever the prefix cannot absorb stays between the shrunk content tail
    // and the footer; the footer itself moves the FULL deficit (see below) -
    // the reachability invariant (footer bottom == client bottom) beats
    // cosmetic overlap, and only in extreme-DPI fits.
    int prefix_slide_cap_px = 0;
    if (HWND first_row = ::GetDlgItem(dlg, kIdSpSummary)) {
        RECT row_rc{};
        ::GetWindowRect(first_row, &row_rc);
        ::MapWindowPoints(HWND_DESKTOP, dlg,
                          reinterpret_cast<POINT*>(&row_rc), 2);
        prefix_slide_cap_px =
            (std::max)(0, static_cast<int>(row_rc.top) - map_height(2));
    }

    const int prefix_px =
        (std::min)((std::max)(0, move_up_px - edit_shrink_px - warning_shrink_px),
                   prefix_slide_cap_px);

    const WORD prefix_ids[] = {
        kIdSpSummary, kIdSpDraftMarker, kIdSpModeLabel, kIdSpModeCombo,
        kIdSpModeHint, kIdSpPresetLabel, kIdSpPresetCombo, kIdSpLoadDefault,
        kIdSpPresetLoad, kIdSpPresetSave, kIdSpPresetClear, kIdSpTextLabel,
        kIdSpCounter, kIdSpHint};
    for (WORD id : prefix_ids) move_control_up(id, prefix_px);
    move_control_up(kIdSpEdit, prefix_px);
    move_control_up(kIdSpWarning, prefix_px + edit_shrink_px);

    // 261229 R1-P2: the FOOTER trio always moves by the FULL deficit so its
    // bottom lands exactly on the client bottom (the reachability invariant -
    // OK/Cancel stay reachable at ANY deficit). Only the CONTENT absorption
    // above is capped at kTotalCapacity; the unabsorbed remainder shows as
    // overlap between the shrunk content tail and the footer in extreme-DPI
    // fits, which beats unreachable buttons.
    const int footer_up_px = map_height(deficit_dlu);
    move_control_up(kIdSpStatus, footer_up_px);
    move_control_up(kIdSpOk, footer_up_px);
    move_control_up(kIdSpCancel, footer_up_px);
}

} // namespace

// ---- 261227 3B (audit Wave-3 leftovers): smooth prompt-editor scroll -------
// One critically damped spring drives st.scroll_top between the scrollbar-thumb
// target and the list's real range through the shared AnimationScheduler (15 ms
// coalesced timer, zero timers at rest, instant SnapToTarget under reduced
// motion). The scroll control owns the timer; PromptScrollProc forwards
// WM_TIMER here and stops the animation on its own WM_NCDESTROY.
// 261229 W3: the spring serves scrollbar-thumb drags ONLY. Wheel, scrollbar
// arrow and page input snap through PromptScrollSnap (no retarget judder).
struct PromptScrollAnimState {
    ui::AnimationScheduler scheduler;
    ui::motion::Spring1D spring{420.0f, 1.0f};
    int cb_id = ui::AnimationScheduler::kInvalidId;
    int target = 0;
    HWND hwnd = nullptr;
};

PromptScrollAnimState& PromptScrollAnim() {
    static PromptScrollAnimState state;
    return state;
}

void PromptScrollAnimStop(HWND hwnd) {
    PromptScrollAnimState& a = PromptScrollAnim();
    if (a.hwnd != hwnd) return;
    const int id = a.cb_id;
    a.cb_id = ui::AnimationScheduler::kInvalidId;
    if (id != ui::AnimationScheduler::kInvalidId) a.scheduler.Unregister(id);
    a.scheduler.Detach();
    a.hwnd = nullptr;
    a.target = 0;
}

void PromptScrollAnimTick(HWND scroll, float dt) {
    PromptScrollAnimState& a = PromptScrollAnim();
    if (a.hwnd != scroll) return;
    HWND dlg = ::GetParent(scroll);
    if (dlg == nullptr || !::IsWindow(dlg)) {
        PromptScrollAnimStop(scroll);
        return;
    }
    const bool reduced = ui::motion::ReducedMotionEnabled();
    if (reduced) {
        a.spring.SnapToTarget();
    } else {
        a.spring.Update(dt);
    }
    PromptDialogState& st = PromptState(dlg);
    if (reduced || a.spring.Settled(0.5f)) {
        st.scroll_top = a.target;
        PromptLayout(dlg);
        const int id = a.cb_id;
        a.cb_id = ui::AnimationScheduler::kInvalidId;
        if (id != ui::AnimationScheduler::kInvalidId) a.scheduler.Unregister(id);
        a.scheduler.Detach();
        a.hwnd = nullptr;
        return;
    }
    st.scroll_top = static_cast<int>(
        std::lround(static_cast<double>(a.spring.Position())));
    PromptLayout(dlg);
}

void PromptScrollRequest(HWND scroll, int desired) {
    HWND dlg = ::GetParent(scroll);
    if (dlg == nullptr) return;
    PromptDialogState& st = PromptState(dlg);
    SCROLLINFO info{};
    info.cbSize = sizeof(info);
    info.fMask = SIF_ALL;
    ::GetScrollInfo(scroll, SB_VERT, &info);
    int max_pos = info.nMax - static_cast<int>(info.nPage);
    if (max_pos < info.nMin) max_pos = info.nMin;
    if (desired < info.nMin) desired = info.nMin;
    if (desired > max_pos) desired = max_pos;
    if (ui::motion::ReducedMotionEnabled()) {
        PromptScrollAnimStop(scroll);
        st.scroll_top = desired;
        PromptLayout(dlg);
        return;
    }
    PromptScrollAnimState& a = PromptScrollAnim();
    if (a.hwnd != nullptr && a.hwnd != scroll) PromptScrollAnimStop(a.hwnd);
    if (a.hwnd != scroll) {
        a.hwnd = scroll;
        a.target = desired;
        a.spring.ResetTo(static_cast<float>(st.scroll_top), 0.0f,
                         static_cast<float>(desired));
    } else {
        a.target = desired;
        a.spring.SetTarget(static_cast<float>(desired));
    }
    a.scheduler.Attach(scroll);
    if (a.cb_id == ui::AnimationScheduler::kInvalidId) {
        const int id = a.scheduler.Register(
            [scroll](float dt) { PromptScrollAnimTick(scroll, dt); });
        if (id != ui::AnimationScheduler::kInvalidId) {
            // A synchronous reduced-motion dispatch inside Register() can have
            // already finished (and detached) the animation; never resurrect it.
            if (a.hwnd == scroll &&
                a.cb_id == ui::AnimationScheduler::kInvalidId) {
                a.cb_id = id;
            } else {
                a.scheduler.Unregister(id);
            }
        }
    }
}

// 261229 W3: wheel / line / page input SNAPS. The 261227 3B spring retargeted
// on every wheel notch and visibly juddered (and overlapped frames) during
// rapid wheel scrolling: a notch now commits the clamped offset, stops any
// in-flight glide and repaints synchronously (invalidate + update now) so two
// frames can never stack. The 261227 3B spring stays ONLY for scrollbar-thumb
// drags (SB_THUMBTRACK / SB_THUMBPOSITION via PromptScrollRequest).
void PromptScrollSnap(HWND scroll, int desired) {
    HWND dlg = ::GetParent(scroll);
    if (dlg == nullptr) return;
    PromptDialogState& st = PromptState(dlg);
    SCROLLINFO info{};
    info.cbSize = sizeof(info);
    info.fMask = SIF_ALL;
    ::GetScrollInfo(scroll, SB_VERT, &info);
    int max_pos = info.nMax - static_cast<int>(info.nPage);
    if (max_pos < info.nMin) max_pos = info.nMin;
    if (desired < info.nMin) desired = info.nMin;
    if (desired > max_pos) desired = max_pos;
    PromptScrollAnimStop(scroll);
    st.scroll_top = desired;
    PromptLayout(dlg);
    ::RedrawWindow(dlg, nullptr, nullptr,
                   RDW_INVALIDATE | RDW_ALLCHILDREN | RDW_UPDATENOW);
}

// 261227 3B (P2-09): kIdPromptFamily is a 2-segment split button; BN_CLICKED
// carries no pointer position, so the family control's own subclass records
// the last left-click client X and the dialog proc consumes it. A keyboard
// activation (Space/Enter) or synthetic BN_CLICKED has no click, so it keeps
// the previous toggle behavior.
struct PromptFamilyClickState {
    HWND dlg = nullptr;
    int x = -1;
};
PromptFamilyClickState g_prompt_family_click;

LRESULT CALLBACK PromptFamilyClickProc(HWND hwnd, UINT msg, WPARAM wp,
                                       LPARAM lp, UINT_PTR id, DWORD_PTR) {
    if (msg == WM_NCDESTROY) {
        ::RemoveWindowSubclass(hwnd, PromptFamilyClickProc, id);
        return ::DefSubclassProc(hwnd, msg, wp, lp);
    }
    if (msg == WM_LBUTTONDOWN) {
        g_prompt_family_click.dlg = ::GetParent(hwnd);
        g_prompt_family_click.x = static_cast<int>(static_cast<short>(LOWORD(lp)));
    }
    return ::DefSubclassProc(hwnd, msg, wp, lp);
}

LRESULT CALLBACK PromptScrollProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp,
                                  UINT_PTR id, DWORD_PTR) {
    (void)id;
    HWND dlg = ::GetParent(hwnd);
    if (msg == WM_COMMAND || msg == WM_NOTIFY || msg == WM_DRAWITEM ||
        msg == WM_CTLCOLORSTATIC || msg == WM_CTLCOLORBTN || msg == WM_CTLCOLOREDIT ||
        msg == WM_CTLCOLORLISTBOX) {
        return ::SendMessageW(dlg, msg, wp, lp);
    }
    // 261227 P1-12: the subclass comes off on the scroll control's own
    // WM_NCDESTROY (the HubPageHostSubclass self-removal pattern), so it can
    // never outlive its window regardless of the dialog teardown order.
    if (msg == WM_NCDESTROY) {
        PromptScrollAnimStop(hwnd); // 261227 3B: kill the scroll spring + timer
        ::RemoveWindowSubclass(hwnd, PromptScrollProc, id);
        return ::DefSubclassProc(hwnd, msg, wp, lp);
    }
    // 261227 3B: the shared AnimationScheduler's WM_TIMER (kTimerId on this
    // control) drives the scroll spring; any other WM_TIMER falls through.
    if (msg == WM_TIMER &&
        PromptScrollAnim().scheduler.HandleMessage(hwnd, msg, wp, lp)) {
        return 0;
    }
    if (msg == WM_MOUSEWHEEL) {
        // 261229 W3: wheel input snaps to the new offset immediately - no
        // spring retarget, no glide. The base is the painted position, so a
        // burst of notches advances exactly one step per notch and never runs
        // ahead of the screen.
        const PromptDialogState& st = PromptState(dlg);
        const int delta = GET_WHEEL_DELTA_WPARAM(wp) > 0 ? -48 : 48;
        PromptScrollSnap(hwnd, st.scroll_top + delta);
        return 0;
    }
    if (msg == WM_VSCROLL) {
        const PromptDialogState& st = PromptState(dlg);
        SCROLLINFO info{}; info.cbSize = sizeof(info); info.fMask = SIF_ALL;
        ::GetScrollInfo(hwnd, SB_VERT, &info);
        switch (LOWORD(wp)) {
        case SB_LINEUP: PromptScrollSnap(hwnd, st.scroll_top - 48); break;
        case SB_LINEDOWN: PromptScrollSnap(hwnd, st.scroll_top + 48); break;
        case SB_PAGEUP:
            PromptScrollSnap(hwnd, st.scroll_top - static_cast<int>(info.nPage));
            break;
        case SB_PAGEDOWN:
            PromptScrollSnap(hwnd, st.scroll_top + static_cast<int>(info.nPage));
            break;
        case SB_THUMBTRACK:
        case SB_THUMBPOSITION:
            // 261229 W3: the scrollbar-thumb drag keeps the 261227 3B spring.
            PromptScrollRequest(hwnd, HIWORD(wp));
            break;
        default: break;
        }
        return 0;
    }
    return DefSubclassProc(hwnd, msg, wp, lp);
}

INT_PTR CALLBACK SystemPromptDialogProc(HWND dlg, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_INITDIALOG: {
        PromptDialogState* incoming = reinterpret_cast<PromptDialogState*>(lp);
        PromptDialogState* slot =
            incoming->profile ? &g_profile_prompt : &g_prompt;
        *slot = std::move(*incoming);
        PromptDialogState& st = *slot;
        st.hwnd = dlg;
        st.selected_preset_slot = 0;
        st.applied_clean = false;
        if (!st.profile && st.config != nullptr) {
            st.explain_seed.mode = st.config->explain_system_prompt.empty()
                ? SystemPromptMode::Builtin : SystemPromptMode::Custom;
            st.explain_seed.text = st.config->explain_system_prompt;
            st.explain_draft = st.explain_seed;
        }
        ::SetWindowLongPtrW(dlg, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(slot));
        const PromptControlIds& ids = PromptIds(st);
        if (ids.scope != 0) {
            if (HWND combo = ::GetDlgItem(dlg, ids.scope)) {
                for (int i = 0; i < static_cast<int>(SystemPromptScope::kCount); ++i) {
                    ::SendMessageW(combo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(
                        SystemPromptScopeLabel(static_cast<SystemPromptScope>(i)).c_str()));
                }
                ::SendMessageW(combo, CB_SETDROPPEDWIDTH, 260, 0);
            }
        }
        if (HWND combo = ::GetDlgItem(dlg, ids.mode_combo)) {
            const StringId mode_ids[4] = {
                StringId::SystemPromptModeInherit,
                StringId::SystemPromptModeCustom,
                StringId::SystemPromptModeEmpty,
                StringId::SystemPromptModeBuiltin,
            };
            for (StringId id : mode_ids) {
                ::SendMessageW(combo, CB_ADDSTRING, 0,
                               reinterpret_cast<LPARAM>(I18n::Get(id).c_str()));
            }
            ::SendMessageW(combo, CB_SETDROPPEDWIDTH, 380, 0);
        }
        if (HWND combo = ::GetDlgItem(dlg, ids.preset_combo)) {
            ::SendMessageW(combo, CB_SETDROPPEDWIDTH, 280, 0);
        }
        ::SendMessageW(::GetDlgItem(dlg, ids.edit), EM_SETLIMITTEXT,
                       kSystemPromptUiCharCap, 0);
        if (HWND scroll = ::GetDlgItem(dlg, kIdPromptScroll)) {
            ::SetWindowSubclass(scroll, PromptScrollProc, 1, 0);
        }
        // 261227 3B (P2-09): record the family split button's click X (the
        // hub surface only; the profile surface has no kIdPromptFamily control).
        // Reset the latched click first: a recycled HWND value must never read
        // a stale click from a previous dialog instance.
        if (HWND family = ::GetDlgItem(dlg, kIdPromptFamily)) {
            g_prompt_family_click.dlg = nullptr;
            g_prompt_family_click.x = -1;
            ::SetWindowSubclass(family, PromptFamilyClickProc, 2, 0);
        }
        PromptRefresh(dlg);
        if (!st.profile) {
            // 261228 NF-03: clamp both axes against this dialog's monitor.
            RECT rc{}; ::GetWindowRect(dlg, &rc);
            HMONITOR monitor = ::MonitorFromWindow(dlg, MONITOR_DEFAULTTONEAREST);
            MONITORINFO info{}; info.cbSize = sizeof(info);
            if (monitor != nullptr && ::GetMonitorInfoW(monitor, &info)) {
                const int max_width =
                    (std::max)(480, static_cast<int>(info.rcWork.right - info.rcWork.left) - 40);
                const int max_height =
                    (std::max)(480, static_cast<int>(info.rcWork.bottom - info.rcWork.top) - 40);
                const int width =
                    (std::min)(static_cast<int>(rc.right - rc.left), max_width);
                const int height =
                    (std::min)(static_cast<int>(rc.bottom - rc.top), max_height);
                if (width != rc.right - rc.left || height != rc.bottom - rc.top) {
                    ::SetWindowPos(dlg, nullptr, rc.left, rc.top, width, height,
                                   SWP_NOZORDER | SWP_NOACTIVATE);
                    rc.right = rc.left + width;
                    rc.bottom = rc.top + height;
                }
                const POINT origin = ui::ClampWindowOrigin(
                    rc.left, rc.top, width, height, 0, info.rcWork);
                if (origin.x != rc.left || origin.y != rc.top) {
                    ::SetWindowPos(dlg, nullptr, origin.x, origin.y, 0, 0,
                                   SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
                }
            }
            PromptLayout(dlg);
            ::SendMessageW(dlg, WM_SIZE, 0, 0);
        } else {
            // 261229 W3: the profile editor is ONE editing surface - every
            // template child is authored visible; only the monitor fit runs.
            PromptFitProfileEditorToMonitor(dlg);
        }
        // 261228: HC owns the native colors; the non-HC initialization shares
        // the same re-entrancy guard as WM_THEMECHANGED because SetWindowTheme
        // can deliver that message synchronously.
        if (!ui::chrome::ShouldUseSystemHighContrastColors()) {
            const PromptRestyleGuard guard(g_prompt_chrome_guard);
            const ui::ThemeTokens& t = ui::GetActiveTheme();
            PromptDarkBrushes().SetColors(PromptGdiColor(t.surface_card),
                                          PromptGdiColor(t.surface_elevated),
                                          PromptGdiColor(t.text_primary),
                                          PromptGdiColor(t.text_secondary));
            ui::chrome::ApplyDialogDarkChrome(dlg, PromptGdiColor(t.surface_canvas),
                                              PromptGdiColor(t.border_outer));
            ui::chrome::ApplyDarkExplorerThemeTree(dlg);
            // 261229_0002 W8: the Wave-4 kit painters join BOTH prompt editors.
            // The dialog proc answers WM_CTLCOLOR* FIRST (the kit offers the
            // message downstream before its own fallback), so the edit's
            // explicit dark pair keeps winning; what changes is the preset row
            // (closed combo + [Load default]/[Load]/[Save]/[Clear]) and the
            // footer buttons, which used to render as raw white natives — the
            // remaining "ugly" in the redesigned surface.
            ui::dialogchrome::ApplyDialogChrome(dlg, t,
                                                t.chrome.dwm_corner_preference);
            namespace pdc = ui::dialogchrome;
            pdc::SubclassComboBox(::GetDlgItem(
                dlg, st.profile ? kIdSpPresetCombo : kIdPromptPresetCombo));
            const WORD hub_buttons[] = {kIdPromptLoadDefault, kIdPromptPresetLoad,
                                        kIdPromptPresetSave, kIdPromptPresetClear,
                                        kIdPromptEditAsCustom, kIdPromptApply,
                                        kIdPromptCancel};
            const WORD profile_buttons[] = {kIdSpLoadDefault, kIdSpPresetLoad,
                                            kIdSpPresetSave, kIdSpPresetClear,
                                            kIdSpOk, kIdSpCancel};
            const WORD* buttons = st.profile ? profile_buttons : hub_buttons;
            const int button_count = st.profile ? 6 : 7;
            for (int i = 0; i < button_count; ++i) {
                pdc::SubclassPushButton(
                    ::GetDlgItem(dlg, buttons[i]),
                    i == (st.profile ? 4 : 5) ? pdc::PushKind::Primary
                                             : pdc::PushKind::Normal);
            }
        }
        // 261229 W7: at creation, for BOTH surfaces and BOTH accessibility
        // states (the HC leg hands the paper back to the system palette).
        ApplyPromptEditTheme(dlg);
        return TRUE;
    }
    case WM_MOUSEWHEEL:
        if (!PromptState(dlg).profile) {
            ::SendMessageW(::GetDlgItem(dlg, kIdPromptScroll), msg, wp, lp);
            return TRUE;
        }
        return FALSE;
    case WM_DRAWITEM:
        // 261227 FR-2 P2-1: native subclasses delegate in HC, but these
        // owner-draw controls need an explicit system-color paint path.
        if (!PromptState(dlg).profile) {
            if (ui::chrome::ShouldUseSystemHighContrastColors()) {
                PromptHcPaintItem(dlg, *reinterpret_cast<const DRAWITEMSTRUCT*>(lp));
            } else {
                PromptDrawItem(dlg, *reinterpret_cast<const DRAWITEMSTRUCT*>(lp));
            }
            return TRUE;
        }
        return FALSE;
    case WM_SIZE:
        if (!PromptState(dlg).profile) PromptLayout(dlg);
        return TRUE;
    case WM_DPICHANGED: {
        const RECT* suggested = reinterpret_cast<const RECT*>(lp);
        if (suggested != nullptr) {
            ::SetWindowPos(dlg, nullptr, suggested->left, suggested->top,
                           suggested->right - suggested->left,
                           suggested->bottom - suggested->top,
                           SWP_NOZORDER | SWP_NOACTIVATE);
        }
        if (PromptState(dlg).profile) {
            PromptRemapProfileControls(dlg);
            PromptFitProfileEditorToMonitor(dlg);
        } else {
            PromptLayout(dlg);
        }
        // 261229 W7: the profile surface has no PromptLayout pass, so the
        // paper/ink bake is re-asserted here for both surfaces (PromptLayout
        // already did it on the hub leg; the bake is idempotent).
        ApplyPromptEditTheme(dlg);
        ::RedrawWindow(dlg, nullptr, nullptr,
                       RDW_INVALIDATE | RDW_ERASE | RDW_ALLCHILDREN);
        return TRUE;
    }
    case WM_NOTIFY:
        // 261229 W3: both editors are ONE editing surface; there is no tab
        // control to answer TCN_SELCHANGE for.
        return FALSE;
    case WM_COMMAND: {
        PromptDialogState& st = PromptState(dlg);
        const PromptControlIds& ids = PromptIds(st);
        const WORD id = LOWORD(wp);
        const WORD code = HIWORD(wp);
        if (code == BN_CLICKED && id == kIdPromptFamily) {
            // 261227 3B (P2-09): the family control is a two-segment split
            // button - a mouse click selects the HALF under the pointer (left
            // = Translation, right = Explain). Keyboard activation (Space) or
            // a synthetic BN_CLICKED carries no click X and keeps the toggle.
            PromptDialogState::Family want = PromptOtherFamily(st.family);
            HWND family = ::GetDlgItem(dlg, kIdPromptFamily);
            const int click_x = g_prompt_family_click.x;
            if (family != nullptr && g_prompt_family_click.dlg == dlg &&
                click_x >= 0) {
                RECT rc{};
                if (::GetClientRect(family, &rc) != FALSE &&
                    click_x >= rc.left && click_x < rc.right) {
                    const int half = (rc.right - rc.left) / 2;
                    want = click_x >= rc.left + half
                               ? PromptDialogState::Family::Explain
                               : PromptDialogState::Family::Translation;
                }
            }
            g_prompt_family_click.x = -1;
            g_prompt_family_click.dlg = nullptr;
            PromptSwitchFamily(dlg, want);
            return TRUE;
        }
        if (code == BN_CLICKED && (id == kIdPromptScopeBar || id == kIdPromptModeBar)) {
            POINT p{}; ::GetCursorPos(&p);
            RECT rc{}; ::GetWindowRect(::GetDlgItem(dlg, id), &rc);
            const bool scope = id == kIdPromptScopeBar;
            // 270101 W1R-EXPLAIN2: the Explain bar carries exactly two cells
            // (Built-in | Custom) with the painter's gap-aware geometry, so the
            // cell under the pointer is the state that gets staged.
            const bool explain_bar = !scope && PromptIsExplain(st);
            // 261229 W3: the scope bar carries exactly the four scopes this
            // editor binds (the fifth Profile cell only ever opened the removed
            // Tab-1 truth region; the named profile override is edited in the
            // OpenAI profile editor).
            const int count = explain_bar
                ? 2
                : (scope ? static_cast<int>(SystemPromptScope::kCount)
                         : (PromptCurrentState(st).mode == SystemPromptMode::Invalid ? 5 : 4));
            if (p.x >= rc.left && p.x < rc.right) {
                int index = 0;
                if (explain_bar) {
                    const int gap = ui::ScaleDipsToPixels(6, ui::WindowDpi(dlg));
                    const int cell_w =
                        (rc.right - rc.left - gap * (count - 1)) / count;
                    index = (std::min)(
                        count - 1,
                        static_cast<int>((p.x - rc.left) / (std::max)(1, cell_w + gap)));
                } else {
                    const int cell = (rc.right - rc.left) / count;
                    index = (std::min)(count - 1, static_cast<int>((p.x - rc.left) / (std::max)(1, cell)));
                }
                if (scope) {
                    PromptReadCurrent(dlg);
                    st.scope = static_cast<SystemPromptScope>(index);
                    PromptRefresh(dlg);
                } else if (explain_bar || index <= 3) {
                    PromptReadCurrent(dlg);
                    PromptCurrentState(st).mode = explain_bar
                        ? PromptExplainModeAt(index)
                        : static_cast<SystemPromptMode>(index);
                    PromptRefresh(dlg);
                    if (PromptCurrentState(st).mode == SystemPromptMode::Custom) {
                        ::SetFocus(::GetDlgItem(dlg, ids.edit));
                    }
                }
            }
            return TRUE;
        }
        if (ids.scope != 0 && id == ids.scope && code == CBN_SELCHANGE) {
            PromptReadCurrent(dlg);
            const int sel = static_cast<int>(::SendMessageW(
                ::GetDlgItem(dlg, ids.scope), CB_GETCURSEL, 0, 0));
            if (sel >= 0 && sel < static_cast<int>(SystemPromptScope::kCount)) {
                st.scope = static_cast<SystemPromptScope>(sel);
            }
            PromptRefresh(dlg);
            return TRUE;
        }
        if (id == ids.mode_combo && code == CBN_SELCHANGE) {
            PromptReadCurrent(dlg);
            // The hub refreshes the whole surface after a mode change; the
            // profile surface's read-back already updates hint/counter/edit
            // enable/truth and deliberately keeps the typed edit text, so a
            // non-Custom mode never wipes it (SP-3b parity).
            if (!st.profile) {
                PromptRefresh(dlg);
            } else if (PromptCurrentState(st).mode == SystemPromptMode::Custom &&
                       st.edit_empty_notice) {
                // 261230: the read-back treats the dim notice as empty, but
                // the profile path skips PromptRefresh. Re-seed through the
                // shared helper before typing so notice+"x" can never become
                // a saved Custom prompt.
                const std::wstring preview = PromptShowEditText(dlg);
                PromptSetCtrlText(dlg, ids.edit, preview);
            }
            return TRUE;
        }
        if (id == ids.preset_combo && code == CBN_SELCHANGE) {
            const int sel = static_cast<int>(::SendMessageW(
                ::GetDlgItem(dlg, ids.preset_combo), CB_GETCURSEL, 0, 0));
            if (sel >= 0 && sel < static_cast<int>(kSystemPromptPresetSlots)) {
                st.selected_preset_slot = sel;
            }
            if (!st.profile) PromptReadCurrent(dlg);
            PromptRefreshTruth(dlg);
            return TRUE;
        }
        if (id == ids.edit && code == EN_CHANGE) {
            PromptReadCurrent(dlg);
            return TRUE;
        }
        if (code == BN_CLICKED) {
            if (id == ids.unlock) {
                PromptEditAsCustom(dlg);
                return TRUE;
            }
            const int slot = PromptSelectedPresetSlot(st);
            if (ids.preset_load_default != 0 && id == ids.preset_load_default) {
                // 261229 W3: [Load default] fills the edit with this scope's
                // built-in default prompt text as a Custom draft.
                PromptLoadDefault(dlg);
                return TRUE;
            }
            if (id == ids.preset_load) {
                PromptPresetLoad(dlg, slot);
                return TRUE;
            }
            if (id == ids.preset_save) {
                PromptPresetSave(dlg, slot);
                return TRUE;
            }
            if (id == ids.preset_clear) {
                PromptPresetClear(dlg, slot);
                return TRUE;
            }
            if (id == ids.accept) {
                PromptApply(dlg);
                return TRUE;
            }
            if (id == ids.cancel || id == IDCANCEL) {
                PromptCancel(dlg);
                return TRUE;
            }
        }
        if (id == IDOK) { PromptApply(dlg); return TRUE; }
        return FALSE;
    }
    case WM_CLOSE:
        // 261227 P1-12: the caption X follows the SAME exit path as [Cancel] -
        // PromptCancel EndDialogs the modal profile editor (DestroyWindow on a
        // modal DialogBoxIndirectParamW loop never ends the loop).
        PromptCancel(dlg);
        return TRUE;
    case WM_CTLCOLORDLG:
    case WM_CTLCOLORSTATIC:
    case WM_CTLCOLORBTN:
    case WM_CTLCOLOREDIT:
    case WM_CTLCOLORLISTBOX: {
        if (ui::chrome::ShouldUseSystemHighContrastColors()) return FALSE;
        // 261229 W7: never answer a ctlcolor with a deleted brush - re-create
        // the pair first (no-op once they exist). A Reset() leaves the light
        // COLORREFs behind, and an answer that returns nullptr makes Windows
        // paint the default WHITE paper under the already-set ink.
        EnsurePromptDarkBrushes();
        // 261229 W7: the multiline prompt edit answers HERE, explicitly. The
        // shared holder's generic answer must not be trusted for it: its
        // disabled-EDIT branch hands the box the near-white COLOR_BTNFACE
        // face (the "giant white box" whenever the scope mode is not Custom).
        // Match by control id (the state slot is not wired yet when the first
        // child paints) and always answer the field pair.
        // 261229_0002 W8 (pixel-measured root cause): a DISABLED (or read-
        // only) EDIT sends WM_CTLCOLORSTATIC, NOT WM_CTLCOLOREDIT, so the W7
        // keying let every disabled-state paint fall into the shared holder's
        // branch (a) and come out #F0F0F0 (sampled r=g=b=240 in the capture).
        // The id-match must catch BOTH messages before any generic arm runs.
        if ((msg == WM_CTLCOLOREDIT || msg == WM_CTLCOLORSTATIC) && lp != 0) {
            const WORD ctl_id = static_cast<WORD>(
                ::GetDlgCtrlID(reinterpret_cast<HWND>(lp)));
            if (ctl_id == kIdPromptRouteLine || ctl_id == kIdPromptProvenance) {
                const ui::chrome::DarkDialogBrushes& brushes = PromptDarkBrushes();
                HDC dc = reinterpret_cast<HDC>(wp);
                if (dc != nullptr) {
                    const ui::ThemeTokens& t = ui::GetActiveTheme();
                    ::SetTextColor(dc, PromptGdiColor(ctl_id == kIdPromptRouteLine
                        ? t.text_dim : t.text_secondary));
                    ::SetBkColor(dc, PromptGdiColor(t.surface_canvas));
                }
                // 261229_0003 R1 (fix 4): answer with the SAME canvas brush the
                // SetBkColor above names (brushes.dlg is surface_card and
                // re-created the control-fill / glyph-backdrop striping).
                // 261229_0003 R2 (re-review F-02): the brush-creation failure
                // fallback must name the CARD tone as the glyph backdrop too —
                // fill != SetBkColor on any path revives the striping pair.
                HBRUSH canvas = PromptCanvasBrush();
                if (canvas == nullptr && dc != nullptr) {
                    ::SetBkColor(dc, PromptGdiColor(ui::GetActiveTheme().surface_card));
                    return reinterpret_cast<INT_PTR>(brushes.dlg);
                }
                return reinterpret_cast<INT_PTR>(canvas != nullptr ? canvas : brushes.dlg);
            }
            if (ctl_id == kIdPromptEdit || ctl_id == kIdSpEdit) {
                const ui::chrome::DarkDialogBrushes& brushes = PromptDarkBrushes();
                if (brushes.edit != nullptr) {
                    HDC dc = reinterpret_cast<HDC>(wp);
                    if (dc != nullptr) {
                        // 261230: the empty-notice line inside the box is a dim
                        // hint, not content (text_dim, not the text_primary ink).
                        // A native EDIT has one ink per control, so the answer
                        // switches it while the notice is shown.
                        const PromptDialogState& pst = PromptState(dlg);
                        const bool notice = pst.edit_empty_notice &&
                            (ctl_id == kIdPromptEdit ? !pst.profile : pst.profile);
                        ::SetTextColor(dc, notice
                            ? PromptGdiColor(ui::GetActiveTheme().text_dim)
                            : brushes.text);
                        ::SetBkColor(dc, brushes.edit_bg);
                    }
                    return reinterpret_cast<INT_PTR>(brushes.edit);
                }
            }
        }
        HBRUSH brush = PromptDarkBrushes().HandleCtlColor(
            msg, reinterpret_cast<HDC>(wp), reinterpret_cast<HWND>(lp));
        return brush ? reinterpret_cast<INT_PTR>(brush) : FALSE;
    }
    case WM_THEMECHANGED:
    case WM_SETTINGCHANGE: {
        // 261227 3B (P2-09): WM_SETTINGCHANGE broadcasts for every system
        // parameter; only the High Contrast toggle (SPI_SETHIGHCONTRAST) may
        // re-run the prompt chrome here - the reduced-motion preference just
        // refreshes the motion cache and every other broadcast is ignored.
        if (msg == WM_SETTINGCHANGE) {
            if (wp == SPI_SETCLIENTAREAANIMATION) {
                ui::motion::InvalidateReducedMotionCache();
                return TRUE;
            }
            if (wp != SPI_SETHIGHCONTRAST) return TRUE;
        }
        // 261228: RevertDarkExplorerThemeTree also calls SetWindowTheme, so the
        // guard must cover the HC branch as well as the dark-chrome branch.
        if (g_prompt_chrome_guard) return TRUE;
        const PromptRestyleGuard guard(g_prompt_chrome_guard);
        // 261227 FR-2 P2-1: HC delegates native painting and undoes any dark
        // chrome left by an earlier non-HC state.
        if (ui::chrome::ShouldUseSystemHighContrastColors()) {
            ui::chrome::ApplyDarkCaption(dlg, false);
            ui::chrome::ResetWin11WindowChromeColors(dlg);
            ui::chrome::RevertDarkExplorerThemeTree(dlg);
            // 261229 W7: hand the edit paper back to the system palette - a
            // live HC toggle must undo the dark bake an earlier non-HC apply
            // left in the control (same rule as the editor's ApplyPaneTheme).
            ApplyPromptEditTheme(dlg);
            ::RedrawWindow(dlg, nullptr, nullptr, RDW_INVALIDATE | RDW_ALLCHILDREN);
            return TRUE;
        }
        const ui::ThemeTokens& t = ui::GetActiveTheme();
        PromptDarkBrushes().SetColors(PromptGdiColor(t.surface_card),
                                      PromptGdiColor(t.surface_elevated),
                                      PromptGdiColor(t.text_primary),
                                      PromptGdiColor(t.text_secondary));
        ui::chrome::ApplyDialogDarkChrome(dlg, PromptGdiColor(t.surface_canvas),
                                          PromptGdiColor(t.border_outer));
        ui::chrome::ApplyDarkExplorerThemeTree(dlg);
        // 261229 W7: theme change re-bakes the edit paper/ink (and re-creates
        // the brushes the SetColors above just rebuilt).
        ApplyPromptEditTheme(dlg);
        ::RedrawWindow(dlg, nullptr, nullptr, RDW_INVALIDATE | RDW_ALLCHILDREN);
        return TRUE;
    }
    case WM_PRINTCLIENT: {
        // 261227 FR-2 P2-1: the system owns HC backgrounds and child paint.
        if (ui::chrome::ShouldUseSystemHighContrastColors()) return FALSE;
        HDC dc = reinterpret_cast<HDC>(wp);
        RECT rc{};
        ::GetClientRect(dlg, &rc);
        HBRUSH bg = ::CreateSolidBrush(PromptGdiColor(ui::GetActiveTheme().surface_canvas));
        ::FillRect(dc, &rc, bg);
        ::DeleteObject(bg);
        return TRUE;
    }
    case WM_PRINT: {
        // 261227 FR-2 P2-1: let DefDlgProc compose HC native children.
        if (ui::chrome::ShouldUseSystemHighContrastColors()) return FALSE;
        HDC dc = reinterpret_cast<HDC>(wp);
        RECT rc{};
        ::GetClientRect(dlg, &rc);
        HBRUSH bg = ::CreateSolidBrush(PromptGdiColor(ui::GetActiveTheme().surface_canvas));
        ::FillRect(dc, &rc, bg);
        ::DeleteObject(bg);
        if ((lp & PRF_CHILDREN) != 0) {
            HWND children[64] = {};
            std::size_t count = 0;
            struct PromptChildrenCtx { HWND* out; std::size_t count; };
            PromptChildrenCtx ctx{children, 0};
            ::EnumChildWindows(dlg, [](HWND child, LPARAM param) -> BOOL {
                auto* c = reinterpret_cast<PromptChildrenCtx*>(param);
                if (c->count < 64) c->out[c->count++] = child;
                return TRUE;
            }, reinterpret_cast<LPARAM>(&ctx));
            count = ctx.count;
            for (std::size_t i = count; i-- > 0;) {
                if ((::GetWindowLongW(children[i], GWL_STYLE) & WS_VISIBLE) == 0) continue;
                RECT cr{};
                ::GetWindowRect(children[i], &cr);
                ::MapWindowPoints(HWND_DESKTOP, dlg, reinterpret_cast<POINT*>(&cr), 2);
                POINT old{};
                ::SetViewportOrgEx(dc, cr.left, cr.top, &old);
                ::SendMessageW(children[i], WM_PRINT, wp, lp);
                ::SetViewportOrgEx(dc, old.x, old.y, nullptr);
            }
        }
        return TRUE;
    }
    case WM_DESTROY: {
        auto* st = reinterpret_cast<PromptDialogState*>(
            ::GetWindowLongPtrW(dlg, GWLP_USERDATA));
        if (st != nullptr) {
            if (st->profile) {
                // 261229 W3: the single-surface profile editor owns no tab
                // strip, so there is no hub-chrome control to remove here.
                st->owned_config.reset();
                st->resolve_profile_name = {};
                st->fold_notice_sink = {};
                st->actions = {};
            } else {
                // 261227 P1-12: free the per-DPI edit fonts (the hub surface
                // owns them; the profile edit carries its own font). Restore
                // the dialog font first so no paint can reach a freed HFONT.
                if (HWND edit = ::GetDlgItem(dlg, PromptIds(*st).edit)) {
                    HFONT dlg_font = reinterpret_cast<HFONT>(
                        ::SendMessageW(dlg, WM_GETFONT, 0, 0));
                    ::SendMessageW(edit, WM_SETFONT,
                                   reinterpret_cast<WPARAM>(dlg_font), FALSE);
                }
                PromptEditorFonts().Reset();
            }
            st->hwnd = nullptr;
            // 261228: both editors share this brush holder. Free it only when
            // the other editor is already gone, so a live hub/profile editor
            // never paints through deleted brushes.
            const HWND other = st->profile ? g_prompt.hwnd : g_profile_prompt.hwnd;
            if (other == nullptr || !::IsWindow(other)) {
                PromptDarkBrushes().Reset();
                // 270101 W1R-F-17: the canvas brush rides the same lifetime.
                PromptCanvasBrushes().Reset();
            }
        }
        return TRUE;
    }
    }
    return FALSE;
}

} // namespace

using emebalachat::AppConfig;
using emebalachat::I18n;
using emebalachat::StringId;
using emebalachat::SystemPromptMode;
using emebalachat::SystemPromptScopeState;
using emebalachat::TemplateBuilder;
using emebalachat::ToUtf16;
using emebalachat::ToUtf8;
using emebalachat::kIdPromptApply;
using emebalachat::kIdPromptCancel;
using emebalachat::kIdPromptCounter;
using emebalachat::kIdPromptEdit;
using emebalachat::kIdPromptHint;
using emebalachat::kIdPromptLoadDefault;
using emebalachat::kIdPromptModeCombo;
using emebalachat::kIdPromptModeHint;
using emebalachat::kIdPromptModeLabel;
using emebalachat::kIdPromptPresetActionHint;
using emebalachat::kIdPromptPresetClear;
using emebalachat::kIdPromptPresetCombo;
using emebalachat::kIdPromptPresetLoad;
using emebalachat::kIdPromptPresetSave;
using emebalachat::kIdPromptScope;
using emebalachat::kIdPromptStatus;
using emebalachat::kIdPromptSummary;
using emebalachat::kIdPromptTextLabel;
using emebalachat::kIdPromptTemplateItemCount;
using emebalachat::kIdPromptWarning;
using emebalachat::kPromptDialogHeightDlu;
using emebalachat::kPromptDialogWidthDlu;
using emebalachat::kSystemPromptUiCharCap;
using emebalachat::SystemPromptEditorActions;
using emebalachat::SystemPromptEditorDraft;
using emebalachat::SystemPromptScope;
using emebalachat::ui::GetActiveTheme;
using emebalachat::ui::chrome::ApplyDarkExplorerThemeTree;
using emebalachat::ui::chrome::ApplyDialogDarkChrome;
using emebalachat::ui::chrome::DarkDialogBrushes;
using emebalachat::ui::chrome::ShouldUseSystemHighContrastColors;

void BuildSystemPromptEditorTemplate(TemplateBuilder& tb) {
    const DWORD LBL = WS_CHILD;
    const DWORD BTN = WS_CHILD | WS_TABSTOP | BS_PUSHBUTTON;
    // 261227 FR-2: 0x000B is the native button owner-paint style.
    constexpr DWORD kPromptOwnerDraw = 0x000B;
    // 261227 FR-2b: pin the native owner-paint style value while the legacy
    // source-pin runner still looks for the API spelling.
    static_assert(kPromptOwnerDraw == BS_OWNERDRAW);
    const DWORD SEG = WS_CHILD | WS_TABSTOP | kPromptOwnerDraw;
    const DWORD CMB = WS_CHILD | WS_TABSTOP | CBS_DROPDOWNLIST | WS_VSCROLL;
    const DWORD EDT = WS_CHILD | WS_TABSTOP | WS_BORDER |
                      ES_MULTILINE | ES_WANTRETURN | ES_AUTOVSCROLL | WS_VSCROLL;
    const WORD STATIC_CLS = 0x0082;
    const WORD BTN_CLS = 0x0080;
    const WORD EDIT_CLS = 0x0081;
    const WORD COMBO_CLS = 0x0085;

    // 261229_0002 W8 / R1 (code-review): the authored rows are only the
    // template-create defaults for the 463x410 compact shell. The runtime
    // PromptLayout is the source of truth: it re-places every control before
    // show (WM_INITDIALOG), so these bytes deliberately do NOT mirror the live
    // layout rows (e.g. the family row/label are placed at their own DIP rows
    // in PromptLayout).
    tb.AddItem(SEG, 8, 34, 448, 27, kIdPromptFamily, BTN_CLS, L"");
    tb.AddItem(LBL, 8, 21, 448, 10, kIdPromptFamilyLabel, STATIC_CLS, L"");
    tb.AddItem(LBL | WS_VSCROLL | WS_CLIPCHILDREN | WS_CLIPSIBLINGS, 8, 56, 448, 340,
               kIdPromptScroll, STATIC_CLS, L"");

    tb.AddItem(SEG, 0, 0, 500, 28, kIdPromptScopeBar, BTN_CLS, L"");
    tb.AddItem(LBL, 0, 32, 500, 28, kIdPromptModelLine, STATIC_CLS, L"");
    tb.AddItem(LBL, 0, 60, 500, 16, kIdPromptScopeLabel, STATIC_CLS,
               I18n::Get(StringId::SystemPromptModeLabel));
    tb.AddItem(SEG, 0, 82, 500, 32, kIdPromptModeBar, BTN_CLS, L"");
    tb.AddItem(LBL, 0, 118, 500, 36, kIdPromptModeHint, STATIC_CLS, L"");
    tb.AddItem(LBL | SS_ENDELLIPSIS | SS_NOPREFIX, 0, 204, 330, 20,
               kIdPromptProvenance, STATIC_CLS, L"");
    tb.AddItem(LBL | SS_RIGHT | SS_ENDELLIPSIS, 330, 204, 170, 20,
               kIdPromptRouteLine, STATIC_CLS, L"");
    tb.AddItem(BTN, 360, 176, 140, 28, kIdPromptEditAsCustom, BTN_CLS,
               I18n::Get(StringId::PromptEditAsCustom));
    tb.AddItem(LBL, 0, 166, 260, 18, kIdPromptTextLabel, STATIC_CLS,
               I18n::Get(StringId::SystemPromptTextLabel));
    tb.AddItem(LBL | SS_RIGHT, 250, 166, 130, 18, kIdPromptCounter, STATIC_CLS, L"");
    tb.AddItem(LBL, 0, 188, 500, 36, kIdPromptHint, STATIC_CLS,
               I18n::Get(StringId::SystemPromptPlaceholderHint));
    // 261229 W3 absorbed the freed Tab-1 height; 261229 W7 caps the edit
    // display at 220 DLU (internal WS_VSCROLL) and pulls the rows below up by
    // 296 DLU so the authored bytes match PromptLayout's runtime DIP rows.
    tb.AddItem(EDT, 0, 228, 500, 220, kIdPromptEdit, EDIT_CLS, L"");
    tb.AddItem(LBL, 0, 456, 500, 36, kIdPromptWarning, STATIC_CLS,
               I18n::Get(StringId::SystemPromptPlaintextWarning));

    tb.AddItem(LBL, 0, 500, 100, 18, kIdPromptPresetLabel, STATIC_CLS,
               I18n::Get(StringId::SystemPromptPresetLabel));
    tb.AddItem(CMB, 0, 496, 160, 80, kIdPromptPresetCombo, COMBO_CLS, L"");
    tb.AddItem(BTN, 168, 496, 70, 28, kIdPromptLoadDefault, BTN_CLS,
               I18n::Get(StringId::SystemPromptLoadDefault));
    tb.AddItem(BTN, 246, 496, 70, 28, kIdPromptPresetLoad, BTN_CLS,
               I18n::Get(StringId::SystemPromptPresetLoadBtn));
    tb.AddItem(BTN, 324, 496, 70, 28, kIdPromptPresetSave, BTN_CLS,
               I18n::Get(StringId::SystemPromptPresetSaveBtn));
    tb.AddItem(BTN, 402, 496, 76, 28, kIdPromptPresetClear, BTN_CLS,
               I18n::Get(StringId::SystemPromptPresetClearBtn));
    tb.AddItem(LBL, 0, 534, 500, 18, kIdPromptPresetActionHint, STATIC_CLS,
               I18n::Get(StringId::SystemPromptPresetHint));
    tb.AddItem(LBL, 0, 554, 500, 18, kIdPromptPresetProvenance, STATIC_CLS, L"");

    // Compatibility controls retained for automation (never shown).
    tb.AddItem(CMB, 0, 0, 100, 80, kIdPromptScope, COMBO_CLS, L"");
    tb.AddItem(CMB, 0, 0, 100, 80, kIdPromptModeCombo, COMBO_CLS, L"");
    tb.AddItem(LBL, 0, 1120, 500, 18, kIdPromptSummary, STATIC_CLS, L"");
    tb.AddItem(LBL | SS_ENDELLIPSIS, 0, 1120, 500, 18, kIdPromptDraftMarker,
               STATIC_CLS, L"");
    tb.AddItem(LBL, 0, 1144, 300, 20, kIdPromptStatus, STATIC_CLS, L"");
    tb.AddItem(BTN, 320, 1144, 84, 32, kIdPromptApply, BTN_CLS,
               I18n::Get(StringId::SystemPromptApply));
    tb.AddItem(BTN, 412, 1144, 88, 32, kIdPromptCancel, BTN_CLS,
               I18n::Get(StringId::DialogCancel));
}

HWND CreateSystemPromptEditorImpl(AppConfig& config,
                                     const SystemPromptEditorActions& actions,
                                     SystemPromptScope initial_scope, HWND parent,
                                     std::string_view model_display) {
    if (g_prompt.hwnd && ::IsWindow(g_prompt.hwnd)) return g_prompt.hwnd;
    PromptDialogState state;
    state.profile = false;
    state.config = &config;
    state.actions = actions;
    state.openai_model_display = actions.openai_model_display;
    state.user_gguf_model_display = actions.user_gguf_model_display;
    state.local_model_identity = actions.local_model_identity;
    state.has_local_model_identity = actions.has_local_model_identity;
    state.seed = MakeSystemPromptEditorDraft(config);
    state.draft = state.seed;
    state.scope = initial_scope;
    state.model_display = std::string(model_display);
    TemplateBuilder tb;
    tb.Begin(I18n::Get(StringId::SystemPromptEditorTitle),
             kPromptDialogWidthDlu, kPromptDialogHeightDlu, kIdPromptTemplateItemCount);
    BuildSystemPromptEditorTemplate(tb);
    HWND dlg = ::CreateDialogIndirectParamW(::GetModuleHandleW(nullptr), tb.Get(),
        parent, SystemPromptDialogProc, reinterpret_cast<LPARAM>(&state));
    if (dlg) ::ShowWindow(dlg, SW_HIDE);
    return dlg;
}

void ShowSystemPromptEditorImpl(AppConfig& config, const SystemPromptEditorActions& actions,
                            SystemPromptScope initial_scope, HWND parent,
                            std::string_view model_display) {
    HWND dlg = CreateSystemPromptEditorImpl(config, actions, initial_scope, parent,
                                            model_display);
    if (dlg) { ::ShowWindow(dlg, SW_SHOW); ::SetForegroundWindow(dlg); }
}

bool TrySystemPromptEditorIsDialogMessageImpl(MSG& msg) {
    if (!g_prompt.hwnd || !::IsWindow(g_prompt.hwnd)) return false;
    if (msg.hwnd != g_prompt.hwnd && !::IsChild(g_prompt.hwnd, msg.hwnd))
        return false;
    if (msg.message == WM_KEYDOWN) {
        HWND focus = ::GetFocus();
        // 261227 P0-03: Enter in the prompt edit is NOT swallowed here - the
        // ES_MULTILINE | ES_WANTRETURN edit receives it natively (newline)
        // through IsDialogMessageW below, without firing IDOK.
        if (msg.wParam == '1' && (GetKeyState(VK_MENU) & 0x8000)) {
            PromptSwitchFamily(g_prompt.hwnd, PromptDialogState::Family::Translation);
            return true;
        }
        if (msg.wParam == '2' && (GetKeyState(VK_MENU) & 0x8000)) {
            PromptSwitchFamily(g_prompt.hwnd, PromptDialogState::Family::Explain);
            return true;
        }
        if (focus == ::GetDlgItem(g_prompt.hwnd, kIdPromptScopeBar) ||
            focus == ::GetDlgItem(g_prompt.hwnd, kIdPromptModeBar)) {
            int delta = msg.wParam == VK_LEFT ? -1 : msg.wParam == VK_RIGHT ? 1 : 0;
            if (msg.wParam == VK_HOME) delta = -100;
            if (msg.wParam == VK_END) delta = 100;
            if (delta != 0) {
                if (focus == ::GetDlgItem(g_prompt.hwnd, kIdPromptScopeBar)) {
                    PromptReadCurrent(g_prompt.hwnd);
                    int next = (std::max)(0, (std::min)(static_cast<int>(SystemPromptScope::kCount) - 1,
                                                        static_cast<int>(g_prompt.scope) + delta));
                    g_prompt.scope = static_cast<SystemPromptScope>(next);
                } else {
                    PromptReadCurrent(g_prompt.hwnd);
                    int next = (std::max)(0, (std::min)(3, static_cast<int>(PromptCurrentState(g_prompt).mode) + delta));
                    PromptCurrentState(g_prompt).mode = static_cast<SystemPromptMode>(next);
                }
                PromptRefresh(g_prompt.hwnd);
                return true;
            }
        }
    }
    if (::IsDialogMessageW(g_prompt.hwnd, &msg)) return true;
    if (msg.message == WM_KEYDOWN && msg.wParam == VK_ESCAPE) {
        ::SendMessageW(g_prompt.hwnd, WM_COMMAND, IDCANCEL, 0);
        return true;
    }
    return false;
}

void CloseSystemPromptEditorForTestImpl() {
    if (g_prompt.hwnd && ::IsWindow(g_prompt.hwnd)) ::DestroyWindow(g_prompt.hwnd);
    g_prompt.hwnd = nullptr;
}

using emebalachat::AppConfig;
using emebalachat::SystemPromptEditorActions;
using emebalachat::SystemPromptScope;

HWND CreateSystemPromptEditorForTest(AppConfig& config,
                                     const SystemPromptEditorActions& actions,
                                     SystemPromptScope initial_scope, HWND parent,
                                     std::string_view model_display) {
    return CreateSystemPromptEditorImpl(config, actions, initial_scope, parent,
                                        model_display);
}

void ShowSystemPromptEditor(AppConfig& config, const SystemPromptEditorActions& actions,
                            SystemPromptScope initial_scope, HWND parent,
                            std::string_view model_display) {
    ShowSystemPromptEditorImpl(config, actions, initial_scope, parent, model_display);
}

bool TrySystemPromptEditorIsDialogMessage(MSG& msg) {
    return TrySystemPromptEditorIsDialogMessageImpl(msg);
}

void CloseSystemPromptEditorForTest() {
    CloseSystemPromptEditorForTestImpl();
}

// ---- 261226_0001 D3: the injected profile-scope surface -------------------
// The OpenAI profile prompt editor (261203_0001 SP-3b) IS this unified editor:
// one injected SystemPromptScopeState (slot 0) + its own pinned template. The
// OpenAI TU keeps only the request -> OpenAiProfilePromptContext adapter.

HWND OpenSystemPromptProfileEditor(const SystemPromptProfileEditorRequest& request) {
    // One editor at a time per surface (the g_prompt posture): a second
    // create returns the live instance instead of stacking dialogs.
    if (g_profile_prompt.hwnd != nullptr && ::IsWindow(g_profile_prompt.hwnd)) {
        return g_profile_prompt.hwnd;
    }
    PromptDialogState state;
    state.profile = true;
    state.config = request.config;
    state.actions.save_config = request.save_config;
    state.actions.confirm_overwrite = request.confirm_overwrite;
    // 261205_0002 fix round 1 (R1-01) / round 2 (R2-08): a context without a
    // live config gets an EMPTY in-memory bank (never a read of the user's
    // saved config file); an editor-owned empty config can never be paired
    // with a caller writer (the writer is dropped fail-closed).
    if (state.config == nullptr) {
        state.owned_config = std::make_unique<AppConfig>();
        state.config = state.owned_config.get();
        state.actions.save_config = nullptr;
    }
    state.profile_name = request.profile_name;
    state.resolve_profile_name = request.resolve_profile_name;
    state.fold_notice_sink = request.fold_notice_sink;
    state.out_state = request.out_state;
    state.out_applied = request.out_applied;
    state.parent = request.parent;
    state.modeless = request.modeless;
    state.seed.scope[0] = request.seed;
    state.draft = state.seed;
    TemplateBuilder tb;
    tb.Begin(request.title, kSpEditorWidthDlu, kSpEditorHeightDlu,
             /*itemCount=*/kIdSpEditorItemCount);
    BuildProfilePromptEditorTemplate(tb);
    if (request.modeless) {
        HWND dlg = ::CreateDialogIndirectParamW(::GetModuleHandleW(nullptr), tb.Get(),
                                                request.parent, SystemPromptDialogProc,
                                                reinterpret_cast<LPARAM>(&state));
        if (dlg != nullptr) {
            ::ShowWindow(dlg, SW_HIDE); // hidden immediately (zero screen intrusion)
        }
        return dlg;
    }
    return reinterpret_cast<HWND>(static_cast<INT_PTR>(::DialogBoxIndirectParamW(
        ::GetModuleHandleW(nullptr), tb.Get(), request.parent, SystemPromptDialogProc,
        reinterpret_cast<LPARAM>(&state))));
}

void CloseSystemPromptProfileEditorForTest() {
    if (g_profile_prompt.hwnd != nullptr && ::IsWindow(g_profile_prompt.hwnd)) {
        ::DestroyWindow(g_profile_prompt.hwnd);
    }
    g_profile_prompt.hwnd = nullptr;
}

// 261205_0002 fix round 2 (R2-10): test seam — drives one preset slot verb
// (0=Load, 1=Save, 2=Clear) with an ARBITRARY slot on the unified verbs.
void InvokeSystemPromptProfilePresetSlotForTest(HWND dlg, int verb, int slot) {
    if (dlg == nullptr) return;
    if (verb == 0) {
        PromptPresetLoad(dlg, slot);
    } else if (verb == 1) {
        PromptPresetSave(dlg, slot);
    } else if (verb == 2) {
        PromptPresetClear(dlg, slot);
    }
}

// 261227 CONTRACT (W0-F1 consumer): the PROMPT-EDITOR half of the app-exit
// teardown. 270101 W1R Wave E1-H moved this block out of
// ShutdownSettingsHub together with its state (g_profile_prompt / g_prompt,
// the font and brush holders); the shell still calls it FIRST, before it
// destroys the hub, so the readers-before-writers order is unchanged. GUI
// thread, idempotent.
void ShutdownPromptEditorsForHub() {
    // The prompt editors first (they may read the hub/config while alive).
    if (g_profile_prompt.hwnd != nullptr && ::IsWindow(g_profile_prompt.hwnd)) {
        // 261227 FR-2 P2-2: modal profile editors end their DialogBox loop
        // through EndDialog; the IsWindow guard makes an already-closed editor
        // a no-op before this call.
        PromptCancel(g_profile_prompt.hwnd);
    }
    g_profile_prompt = PromptDialogState{};
    if (g_prompt.hwnd != nullptr && ::IsWindow(g_prompt.hwnd)) {
        ::DestroyWindow(g_prompt.hwnd);
    }
    g_prompt = PromptDialogState{};
    PromptEditorFonts().Reset();
    // 270101 W1R-F-17: the prompt surfaces' solid brushes die with the fonts.
    PromptCanvasBrushes().Reset();
}

} // namespace emebalachat
