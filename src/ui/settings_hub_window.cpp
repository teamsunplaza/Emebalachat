// V10F UX-2 (261122_0002 P3-C3): the settings hub. See settings_hub_window.hpp
// for the contract; this TU holds the pure plan (SECTION A, headless-tested by
// tests/p3_c3_tests.inc) and the only window-creating code (SECTION B, linked
// but never entered by the suite).

#include "settings_hub_window.hpp"

#include "../diag_logger.hpp"
#include "../engine_client_policy_sync.hpp" // 261128_0001 fix-r1 (R1-08): the apply-path
                                          // sampling-policy sync (status surfaced in
                                          // kIdSamplingStatus)
#include "../hook.hpp"          // KeyboardHook::ParseHotkey / HotkeySpecToDisplayString
#include "../unicode_utils.hpp" // ToUtf8 / ToUtf16
#include "theme.hpp" // ui::SetActiveTheme / GetThemeTokens (the swatch + danger paint)
#include "dpi.hpp" // 261129_0200 (Proposal B unit 2): ui::WindowDpi /
                   // ScaleDipsToPixels for the measured layout engine
#include "window_chrome.hpp" // 261128_0001: shared fail-soft dark dialog chrome
#include "settings_hub_chrome.hpp" // 261129_0200 (Proposal B unit 3): the
#include "system_prompt_editor_core.hpp" // 261205_0002 S4 (G2): the shared
#include "support_link.hpp" // fix round 1 R1-20: the ONE shared heart-support URL
// effective-prompt view model (winner/mode/text truth) consumed by the hub
// editor panels and the Advanced status line.
                                 // hub chrome subclass stack (tab strip /
                                 // push / toggle / closed-combo paint)

#include <cstdio>  // std::snprintf (the chrome palette theme key)
#include <cstdlib> // strtod / strtol (C locale is the process default)
#include <cwchar>  // std::swprintf
#include <filesystem>
#include <string>
#include <utility>
#include <vector>

#include <commctrl.h>
#include <shellapi.h>

#pragma comment(lib, "comctl32.lib") // the runtime tab strip (InitCommonControlsEx)

namespace emebalachat {
namespace settings_hub {

SystemPromptScopeState NormalizeSystemPromptUiState(const SystemPromptScopeState& input);
SystemPromptEditorDraft MakeSystemPromptEditorDraft(const AppConfig& config);

// ---- SECTION A: the pure plan -------------------------------------------

namespace {

bool IsAsciiSpace(char ch) {
    return ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n';
}

std::string_view TrimAscii(std::string_view text) {
    std::size_t begin = 0;
    while (begin < text.size() && IsAsciiSpace(text[begin])) ++begin;
    std::size_t end = text.size();
    while (end > begin && IsAsciiSpace(text[end - 1])) --end;
    return text.substr(begin, end - begin);
}

float ClampFloatValue(float value, float lo, float hi) {
    return value < lo ? lo : (value > hi ? hi : value);
}

int ClampIntValue(int value, int lo, int hi) {
    return value < lo ? lo : (value > hi ? hi : value);
}

bool EqualsAsciiNoCase(std::string_view a, std::string_view b) {
    if (a.size() != b.size()) return false;
    for (std::size_t i = 0; i < a.size(); ++i) {
        char ca = a[i];
        char cb = b[i];
        if (ca >= 'A' && ca <= 'Z') ca = static_cast<char>(ca - 'A' + 'a');
        if (cb >= 'A' && cb <= 'Z') cb = static_cast<char>(cb - 'A' + 'a');
        if (ca != cb) return false;
    }
    return true;
}

// Replaces the FIRST occurrence of `token` in `text`, once (the repo-wide
// "{n}"/"{s}" convention - there is no printf layer anywhere in i18n).
std::wstring PromptReplaceTokenOnce(std::wstring text, std::wstring_view token,
                              std::wstring_view value) {
    if (token.empty()) return text;
    const std::size_t pos = text.find(token);
    if (pos != std::wstring::npos) {
        text.replace(pos, token.size(), value);
    }
    return text;
}

std::string CanonicalHotkey(const KeyboardHook::HotkeySpec& spec) {
    return ToUtf8(KeyboardHook::HotkeySpecToDisplayString(spec));
}

} // namespace

bool ParseHubFloat(std::string_view text, float min_value, float max_value,
                   float& out) {
    const std::string_view trimmed = TrimAscii(text);
    if (trimmed.empty()) return false;
    const std::string copy(trimmed);
    char* end = nullptr;
    const double value = std::strtod(copy.c_str(), &end);
    // Reject partial parses ("1x") AND non-finite values ("nan" / "inf" parse
    // fully but would poison the config): a NaN fails both comparisons below.
    if (end == nullptr || end == copy.c_str() || *end != '\0') return false;
    if (!(value >= -1.0e18 && value <= 1.0e18)) return false;
    out = ClampFloatValue(static_cast<float>(value), min_value, max_value);
    return true;
}

bool ParseHubInt(std::string_view text, int min_value, int max_value, int& out) {
    const std::string_view trimmed = TrimAscii(text);
    if (trimmed.empty()) return false;
    const std::string copy(trimmed);
    char* end = nullptr;
    const long value = std::strtol(copy.c_str(), &end, 10);
    if (end == nullptr || end == copy.c_str() || *end != '\0') return false;
    // strtol saturates at LONG_MIN/LONG_MAX; clamp in the long domain first so
    // the int cast can never wrap.
    const long lo = static_cast<long>(min_value);
    const long hi = static_cast<long>(max_value);
    const long clamped = value < lo ? lo : (value > hi ? hi : value);
    out = static_cast<int>(clamped);
    return true;
}

std::wstring FormatHubFloat(float value) {
    wchar_t buf[64] = {};
    if (std::swprintf(buf, sizeof(buf) / sizeof(buf[0]), L"%.3f",
                      static_cast<double>(value)) < 0) {
        return std::wstring();
    }
    std::wstring text(buf);
    const std::size_t dot = text.find(L'.');
    if (dot != std::wstring::npos) {
        while (!text.empty() && text.back() == L'0') text.pop_back();
        if (!text.empty() && text.back() == L'.') text.pop_back();
    }
    return text;
}

HubHotkeyField MakeHubHotkeyField(std::string_view raw) {
    HubHotkeyField field;
    const std::string_view trimmed = TrimAscii(raw);
    field.raw.assign(trimmed.begin(), trimmed.end());
    // The ONE parser the hook itself uses: no second vocabulary, and the
    // canonical spelling it produces round-trips (hook.hpp:621-626).
    const KeyboardHook::HotkeySpec spec = KeyboardHook::ParseHotkey(field.raw);
    field.valid = spec.valid;
    if (field.valid) {
        field.canonical = ToUtf8(KeyboardHook::HotkeySpecToDisplayString(spec));
    }
    return field;
}

// ---- 261128_0001 (hub-interaction): the key-capture state machine ----------

bool HubHotkeyCaptureKey(HubHotkeyCaptureState& st, UINT vk, bool ctrl,
                         bool shift, bool alt, bool win) {
    if (!st.active) return false;
    st.saw_key = true;
    st.ctrl = ctrl;
    st.shift = shift;
    st.alt = alt;
    st.win = win;
    if (HubHotkeyIsModifierVk(vk)) {
        return true; // absorbed as a modifier; the main key is still pending
    }
    st.main_key = vk;
    st.has_main_key = true;
    return true;
}

std::string HubHotkeyCaptureChord(const HubHotkeyCaptureState& st) {
    if (!st.active || !st.has_main_key || st.main_key == 0) {
        return std::string();
    }
    // MakePressSpec + HotkeySpecToDisplayString is the parser's own inverse,
    // so the live display can never drift from the persisted spelling.
    const KeyboardHook::HotkeySpec spec = KeyboardHook::MakePressSpec(
        st.main_key, st.ctrl, st.shift, st.alt, st.win);
    return ToUtf8(KeyboardHook::HotkeySpecToDisplayString(spec));
}

HubHotkeyCaptureCommit HubHotkeyCaptureFinish(const HubHotkeyCaptureState& st) {
    HubHotkeyCaptureCommit out;
    const std::string chord = HubHotkeyCaptureChord(st);
    if (chord.empty()) {
        return out; // modifier-only (or nothing): the inline-explanation case
    }
    const HubHotkeyField field = MakeHubHotkeyField(chord);
    out.ok = field.valid;
    out.canonical = field.canonical;
    return out;
}

// ---- 261128_0001 (hub-interaction): the live theme preview session ---------

std::string HubThemePreviewBegin(HubThemePreviewState& st, std::string_view chosen) {
    st.preview = AppConfig::NormalizeUiTheme(std::string(chosen));
    return st.preview;
}

std::string HubThemePreviewCancel(HubThemePreviewState& st) {
    if (st.preview.empty()) {
        return std::string();
    }
    const std::string restore = st.seed;
    st.preview.clear();
    return restore;
}

std::string HubThemePreviewCommit(HubThemePreviewState& st) {
    st.preview.clear();
    return std::string();
}

HubDraft MakeHubDraft(const AppConfig& config, const HubRuntimeState& runtime) {
    HubDraft draft;
    // One locked snapshot for every field it carries (the tray/menu idiom).
    const AppConfig::Snapshot snap = config.GetSnapshot();
    draft.auto_send = snap.auto_send;
    // 261123_0001 ctx-pilot: rides the same locked snapshot (not a separate
    // mutex read), so the seed and the persisted value can never skew here.
    draft.local_context = snap.local_context_enabled;
    draft.back_translation = snap.back_translation_enabled;
    draft.sound = snap.sound_enabled;
    draft.drag_to_translate = snap.drag_to_translate;
    draft.ui_language = snap.ui_language;
    draft.type_source_language = snap.type_source_language;
    draft.type_target_language = snap.type_target_language;
    draft.drag_source_language = snap.drag_source_language;
    draft.drag_target_language = snap.drag_target_language;
    draft.ui_theme = AppConfig::NormalizeUiTheme(snap.ui_theme);

    // The two values AppConfig does not carry.
    draft.badge_visible = runtime.badge_visible;
    draft.start_with_windows = I18n::IsStartWithWindowsEnabled();

    // cloud_fallback_enabled has no Snapshot entry (it is read by the engine off
    // the GUI-thread critical path); the GUI-thread read is the documented one.
    draft.cloud_fallback = config.cloud_fallback_enabled;

    // The hotkey rows seed through the RESOLVE helpers, not the raw strings: a
    // pre-existing malformed config value already behaves as the default in the
    // hook, and showing its garbage spelling here would refuse [확인] forever.
    draft.hotkey[0] =
        MakeHubHotkeyField(CanonicalHotkey(KeyboardHook::ResolveToggleFromConfig(
            config.hotkey_toggle)));
    draft.hotkey[1] =
        MakeHubHotkeyField(CanonicalHotkey(KeyboardHook::ResolveLangFromConfig(
            config.hotkey_lang)));
    draft.hotkey[2] =
        MakeHubHotkeyField(CanonicalHotkey(KeyboardHook::ResolveModeFromConfig(
            config.hotkey_mode)));
    draft.hotkey[3] =
        MakeHubHotkeyField(CanonicalHotkey(KeyboardHook::ResolveSelectionFromConfig(
            config.hotkey_selection_translate)));

    draft.warmup_combo_index =
        HubWarmupComboIndex(config.GetEngineHostConfig().warmup);

    // 261128_0001 (v0.10.11): the active-engine token is the RAW persisted
    // value (the GUI-thread direct read this file already documents for
    // engine_type); the fold validates it against the five live tokens, so an
    // unknown value refuses [확인] instead of silently becoming "auto".
    draft.active_engine = config.engine_type;
    // The preset radio is DERIVED from the quad: shipped defaults light
    // "accurate", a Hy-MT2 / user-GGUF quad lights its own slot, anything
    // else lands on "custom" (the only honest answer for a hand-edited file).
    draft.sampling_preset = HubDetectSamplingPreset(
        config.temperature, config.top_p, config.top_k,
        config.repetition_penalty);

    // R5-03 (261128_0001 final close): the two diagnostic checkboxes show the
    // EFFECTIVE RUNTIME gates, not the config fields. After a failed persist the
    // runtime deliberately keeps the pushed draft pair (R2-16: consent fails
    // CLOSED, an unpersisted grant stays live), so seeding from the reverted
    // config fields would reopen the hub contradicting what the logger is
    // actually recording. The persisted mirror keeps the file's own pair so the
    // fold can still tell "checkbox differs from the document" (persist it) from
    // "checkbox equals the document, runtime diverged" (also persist it - the
    // visible intent wins) from "nothing to do" (no write).
    draft.diag_log_enabled = diag::IsEnabled();
    draft.diag_log_content = diag::ContentLoggingEnabled();
    draft.diag_log_enabled_persisted = config.diag_log_enabled;
    draft.diag_log_content_persisted = config.diag_log_content;

    draft.temperature = ToUtf8(FormatHubFloat(config.temperature));
    draft.top_p = ToUtf8(FormatHubFloat(config.top_p));
    draft.top_k = std::to_string(config.top_k);
    draft.repetition_penalty = ToUtf8(FormatHubFloat(config.repetition_penalty));
    return draft;
}

HubApplyPlan FoldHubDraft(const HubDraft& edited, const HubDraft& seed) {
    HubApplyPlan plan;
    plan.ui_theme = AppConfig::NormalizeUiTheme(edited.ui_theme);
    plan.auto_send = edited.auto_send;
    plan.local_context = edited.local_context; // 261123_0001 ctx-pilot
    plan.back_translation = edited.back_translation;
    plan.sound = edited.sound;
    plan.diag_log_enabled = edited.diag_log_enabled;
    plan.diag_log_content = edited.diag_log_content;
    plan.warmup = HubComboIndexWarmup(edited.warmup_combo_index);

    // ---- hotkeys: the canonical spelling is the only thing ever persisted ----
    std::string* hotkey_out[4] = {
        &plan.extra.hotkey_toggle,
        &plan.extra.hotkey_lang,
        &plan.extra.hotkey_mode,
        &plan.extra.hotkey_selection_translate,
    };
    bool* hotkey_err[4] = {
        &plan.errors.hotkey_toggle,
        &plan.errors.hotkey_lang,
        &plan.errors.hotkey_mode,
        &plan.errors.hotkey_selection,
    };
    for (int i = 0; i < 4; ++i) {
        if (!edited.hotkey[i].valid) {
            *hotkey_err[i] = true;
            continue;
        }
        *hotkey_out[i] = edited.hotkey[i].canonical;
    }

    // ---- sampling: parse + clamp, refuse unparsable text ----
    plan.extra.temperature = 0.0f;
    plan.extra.top_p = 0.6f;
    plan.extra.top_k = 20;
    plan.extra.repetition_penalty = 1.0f;
    if (!ParseHubFloat(edited.temperature, kHubTemperatureMin, kHubTemperatureMax,
                       plan.extra.temperature)) {
        plan.errors.temperature = true;
    }
    if (!ParseHubFloat(edited.top_p, kHubTopPMin, kHubTopPMax, plan.extra.top_p)) {
        plan.errors.top_p = true;
    }
    if (!ParseHubInt(edited.top_k, kHubTopKMin, kHubTopKMax, plan.extra.top_k)) {
        plan.errors.top_k = true;
    }
    if (!ParseHubFloat(edited.repetition_penalty, kHubRepPenaltyMin,
                       kHubRepPenaltyMax, plan.extra.repetition_penalty)) {
        plan.errors.repetition_penalty = true;
    }

    // ---- 261128_0001: the active-engine token, validated against the five
    // live tokens (auto / local / google / openai / user_gguf). Anything else
    // - a hand-edited config.json, a future sixth token this build does not
    // know - REFUSES the apply so [확인] can never persist a token the router
    // would silently ignore; the focus lands on the combo. ----
    plan.extra.active_engine = edited.active_engine;
    if (!IsHubEngineToken(edited.active_engine)) {
        plan.errors.active_engine = true;
    }

    // ---- 261128_0001: the preset radio. Range-checked first (0..3), then
    // resolved HONESTLY: a named preset is honored only while the parsed quad
    // actually equals its table - a radio that lies (hand-built draft, or a
    // manual edit the dialog did not flip) degrades to "custom" rather than
    // pretending the values were never touched. "Custom" always wins as
    // chosen. The effective slot travels in extra for display; only the four
    // values persist. ----
    plan.extra.sampling_preset = kHubPresetCustom;
    if (edited.sampling_preset < 0 || edited.sampling_preset >= kHubPresetCount) {
        plan.errors.sampling_preset = true;
    } else if (edited.sampling_preset == kHubPresetCustom) {
        plan.extra.sampling_preset = kHubPresetCustom;
    } else if (!plan.errors.temperature && !plan.errors.top_p &&
               !plan.errors.top_k && !plan.errors.repetition_penalty &&
               HubSamplingValuesMatchPreset(
                   plan.extra.temperature, plan.extra.top_p, plan.extra.top_k,
                   plan.extra.repetition_penalty, edited.sampling_preset)) {
        plan.extra.sampling_preset = edited.sampling_preset;
    }

    // ---- the two lock-free toggles ----
    plan.extra.drag_to_translate = edited.drag_to_translate;
    plan.extra.cloud_fallback_enabled = edited.cloud_fallback;

    // ---- the diff against the seed (an untouched hub never writes) ----
    plan.any_change =
        plan.ui_theme != AppConfig::NormalizeUiTheme(seed.ui_theme) ||
        plan.auto_send != seed.auto_send ||
        plan.local_context != seed.local_context ||
        plan.back_translation != seed.back_translation ||
        plan.sound != seed.sound ||
        // R5-03: the diag diff runs against the PERSISTED mirror, not the
        // displayed pair. The display seeds from the runtime gates, so an
        // unedited hub opened after a failed-save divergence (runtime ON,
        // file OFF - or the reverse after a withdrawal) still folds to a real
        // change: [확인] persists what the checkboxes visibly show instead of
        // silently leaving the two apart.
        plan.diag_log_enabled != seed.diag_log_enabled_persisted ||
        plan.diag_log_content != seed.diag_log_content_persisted ||
        plan.warmup != HubComboIndexWarmup(seed.warmup_combo_index) ||
        plan.extra.drag_to_translate != seed.drag_to_translate ||
        plan.extra.cloud_fallback_enabled != seed.cloud_fallback ||
        // 261128_0001: an engine-token move IS a persisted change (the caller
        // runs SetEngineTypeName from extra.active_engine); the preset slot is
        // deliberately NOT diffed - it is a label over the four values, whose
        // diffs already set this flag, so flipping only the radio to "custom"
        // with an untouched quad writes nothing.
        plan.extra.active_engine != seed.active_engine;
    for (int i = 0; i < 4; ++i) {
        if (edited.hotkey[i].valid && edited.hotkey[i].canonical != seed.hotkey[i].canonical) {
            plan.any_change = true;
        }
    }
    // A seed that cannot be re-parsed (impossible from MakeHubDraft, but a
    // hand-built draft in a test may be) never registers as a change.
    float seed_value = plan.extra.temperature;
    if (ParseHubFloat(seed.temperature, kHubTemperatureMin, kHubTemperatureMax,
                      seed_value) &&
        seed_value != plan.extra.temperature) {
        plan.any_change = true;
    }
    seed_value = plan.extra.top_p;
    if (ParseHubFloat(seed.top_p, kHubTopPMin, kHubTopPMax, seed_value) &&
        seed_value != plan.extra.top_p) {
        plan.any_change = true;
    }
    int seed_int = plan.extra.top_k;
    if (ParseHubInt(seed.top_k, kHubTopKMin, kHubTopKMax, seed_int) &&
        seed_int != plan.extra.top_k) {
        plan.any_change = true;
    }
    seed_value = plan.extra.repetition_penalty;
    if (ParseHubFloat(seed.repetition_penalty, kHubRepPenaltyMin,
                      kHubRepPenaltyMax, seed_value) &&
        seed_value != plan.extra.repetition_penalty) {
        plan.any_change = true;
    }

    plan.ok = !plan.errors.any();
    return plan;
}

std::wstring ComposePairSummary(std::string_view source, std::string_view target) {
    if (source.empty() && target.empty()) return std::wstring();
    return I18n::GetLanguageDisplayName(source) + L" \u2192 " +
           I18n::GetLanguageDisplayName(target);
}

std::wstring ComposeUserLanguageSummary(const std::vector<UserLanguage>& entries) {
    constexpr std::size_t kMaxShown = 4;
    std::wstring out;
    const std::size_t shown = entries.size() < kMaxShown ? entries.size() : kMaxShown;
    for (std::size_t i = 0; i < shown; ++i) {
        if (i != 0) out += L", ";
        out += ToUtf16(UserLanguageStoredName(entries[i]));
    }
    if (entries.size() > shown) out += L" \u2026";
    return out;
}

std::wstring ComposeDeclaredLanguagesSummary(
    const std::vector<std::string>& declared) {
    if (declared.empty()) return std::wstring();
    const std::wstring count = std::to_wstring(declared.size());
    return PromptReplaceTokenOnce(I18n::Get(StringId::LanguageSearchCount), L"{n}", count);
}

std::wstring DescribeUiLanguageValue(std::string_view persisted) {
    const std::string_view trimmed = TrimAscii(persisted);
    if (trimmed.empty() || EqualsAsciiNoCase(trimmed, "auto")) {
        return I18n::Get(StringId::MenuUiLanguageAuto);
    }
    std::wstring code = ToUtf16(trimmed);
    for (wchar_t& ch : code) {
        if (ch >= L'a' && ch <= L'z') {
            ch = static_cast<wchar_t>(ch - L'a' + L'A');
        }
    }
    return code;
}

UserLanguageRemovalPlan PlanUserLanguageRemoval(
    const std::vector<UserLanguage>& entries,
    std::string_view selected_stored_name,
    bool writes_allowed) {
    UserLanguageRemovalPlan plan;
    // PR9-12: while a newer-schema block is preserved verbatim every write verb
    // refuses, so an offered delete would silently do nothing.
    if (!writes_allowed) {
        plan.carrier_blocks = true;
        return plan;
    }
    if (selected_stored_name.empty()) return plan;
    for (std::size_t i = 0; i < entries.size(); ++i) {
        if (UserLanguageStoredName(entries[i]) == selected_stored_name) {
            plan.enabled = true;
            plan.index = i;
            return plan;
        }
    }
    plan.not_found = true;
    return plan;
}

} // namespace settings_hub

// ---------------------------------------------------------------------------
// SECTION B: the window
// ---------------------------------------------------------------------------
namespace settings_hub {
namespace {
const WORD kHotkeyEditIds[4] = {kIdHotkeyToggle, kIdHotkeyLang, kIdHotkeyMode,
                                kIdHotkeySelection};

// The single live dialog's mutable state. Static because a MODELESS dialog
// outlives the OpenSettingsHub stack frame (the translation_editor_window
// State idiom); every field is touched on the GUI thread only.
struct HubDialogState {
    AppConfig* config = nullptr;
    HubActions actions; // deep copy of the injection slot at open time
    SystemPromptEditorActions system_prompt_actions;
    HubRuntimeState runtime;
    HubDraft seed; // what [취소] would leave untouched
    HWND hwnd = nullptr;
    // The last VALID canonical spelling per hotkey slot (HubHotkeySlot order):
    // capture cancel/kill-focus restores it, so the field can never hold
    // something the hook would refuse.
    std::string hotkey_last_valid[4];
    // 261128_0001 (hub-interaction): the ONE live key-capture session. One
    // EDIT owns it at a time (its index, -1 = none): focus arms it, Enter
    // commits through the parser, Esc cancels, kill-focus (Tab/click away)
    // cancels silently. `capture_invalid` drives the danger ring paint.
    HubHotkeyCaptureState capture;
    int capture_slot = -1;
    bool capture_invalid = false;
    // The live theme preview session (the about-window runtime contract):
    // radio clicks preview at runtime ONLY; every discard path restores the
    // seed, [확인] settles it into the locked SetUiTheme verb.
    HubThemePreviewState theme_preview;
};

// The process-wide injection slot + the live window (GUI-thread-only:
// SetHubActions at startup, the rest inside the dialog proc). No lock.
HubActions g_actions;
HubDialogState* g_live = nullptr;

// 261209_0001: ONE caption authority for template creation and locale relabel.
// Dynamic values and hotkey verdicts are deliberately absent.
struct HubStaticCaption {
    WORD id;
    StringId text;
    bool ellipsis;
};
constexpr HubStaticCaption kHubStaticCaptions[] = {
    {kIdAutoSend, StringId::MenuAutoSend, false},
    {kIdBackTranslation, StringId::MenuBackTranslation, false},
    {kIdLocalContext, StringId::SettingsLocalContext, false},
    {kIdSound, StringId::MenuSoundFeedback, false},
    {kIdBadge, StringId::MenuShowBadge, false},
    {kIdStartWithWindows, StringId::MenuStartWithWindows, false},
    {kIdDragToTranslate, StringId::SettingsDragToTranslate, false},
    {kIdUiLanguageLabel, StringId::MenuUiLanguage, false},
    {kIdUiLanguageSearch, StringId::MenuSearchLangs, false},
    {kIdUiThemeLabel, StringId::MenuUiTheme, false},
    {kIdThemeFluent, StringId::ThemeFluent, false},
    {kIdThemeEditorial, StringId::ThemeEditorial, false},
    {kIdThemeMonolith, StringId::ThemeMonolith, false},
    {kIdHotkeyHeader, StringId::SettingsHotkeySectionHeader, false},
    {kIdHotkeyToggleLabel, StringId::SettingsHotkeyToggle, false},
    {kIdHotkeyLangLabel, StringId::SettingsHotkeyLang, false},
    {kIdHotkeyModeLabel, StringId::SettingsHotkeyMode, false},
    {kIdHotkeySelectionLabel, StringId::SettingsHotkeySelection, false},
    {kIdCheatSheet, StringId::MenuCheatSheet, false},
    {kIdWarmupLabel, StringId::EngineLoadSettingsTitle, false},
    {kIdActiveEngineLabel, StringId::SettingsActiveEngine, false},
    {kIdCloudFallbackEngines, StringId::SettingsCloudFallback, false},
    {kIdOpenAi, StringId::OpenAiSettingsAction, false},
    {kIdGgufManager, StringId::MenuManageGgufModels, false},
    {kIdModelDownload, StringId::ModelDlCaption, true},
    {kIdResetDeclared, StringId::ResetDeclaredLanguages, false},
    {kIdTypingPairLabel, StringId::MenuTypingGroup, false},
    {kIdTypingPairChange, StringId::MenuSourceLang, true},
    {kIdTypingTargetChange, StringId::MenuTargetLang, true},
    {kIdDragPairLabel, StringId::MenuTooltipGroup, false},
    {kIdDragPairChange, StringId::MenuSourceLang, true},
    {kIdDragTargetChange, StringId::MenuTargetLang, true},
    {kIdUserLangHeader, StringId::UserLangsGroup, false},
    {kIdUserLangAdd, StringId::UserLangAddTitle, true},
    {kIdUserLangManage, StringId::SettingsUserLangManage, false},
    {kIdDiagLogEnabled, StringId::SettingsDiagLogEnabled, false},
    {kIdDiagLogContent, StringId::SettingsDiagLogContent, false},
    {kIdDiagContentWarning, StringId::SettingsDiagContentWarning, false},
    {kIdSamplingSection, StringId::SettingsSamplingSection, false},
    {kIdPresetAccurate, StringId::SettingsPresetAccurate, false},
    {kIdPresetNatural, StringId::SettingsPresetNatural, false},
    {kIdPresetBalanced, StringId::SettingsPresetBalanced, false},
    {kIdPresetCustom, StringId::SettingsPresetCustom, false},
    {kIdTemperatureLabel, StringId::SettingsTemperature, false},
    {kIdTopPLabel, StringId::SettingsTopP, false},
    {kIdTopKLabel, StringId::SettingsTopK, false},
    {kIdRepPenaltyLabel, StringId::SettingsRepetitionPenalty, false},
    {kIdOpenConfigFolder, StringId::OpenConfigFolder, false},
    {kIdCheckUpdates, StringId::UpdateCheck, false},
    {kIdResetScopeLabel, StringId::SettingsResetScope, false},
    {kIdResetDefaults, StringId::AboutResetButton, false},
    {kIdSystemPromptEditor, StringId::SystemPromptEditorAction, false},
    {IDOK, StringId::DialogOk, false},
    {IDCANCEL, StringId::DialogCancel, false},
    {kIdSupportEmebala, StringId::SupportEmebalaLink, false},
};

std::wstring HubStaticCaptionText(const HubStaticCaption& caption) {
    std::wstring text = I18n::Get(caption.text);
    if (caption.ellipsis) text += L"\u2026";
    return text;
}

void PromptSetCtrlText(HWND dlg, int id, std::wstring_view text) {
    if (HWND c = ::GetDlgItem(dlg, id)) {
        const std::wstring value(text);
        ::SetWindowTextW(c, value.c_str());
    }
}

void PromptSetCtrlEnabled(HWND dlg, int id, bool enabled) {
    if (HWND c = ::GetDlgItem(dlg, id)) {
        ::EnableWindow(c, enabled ? TRUE : FALSE);
    }
}

void SetCtrlText(HWND dlg, int id, std::wstring_view text) {
    PromptSetCtrlText(dlg, id, text);
}

void SetCtrlEnabled(HWND dlg, int id, bool enabled) {
    PromptSetCtrlEnabled(dlg, id, enabled);
}

bool IsChecked(HWND dlg, int id) {
    return ::IsDlgButtonChecked(dlg, id) == BST_CHECKED;
}

std::string ReadEditUtf8(HWND dlg, int id) {
    HWND edit = ::GetDlgItem(dlg, id);
    if (edit == nullptr) return std::string();
    const int length = ::GetWindowTextLengthW(edit);
    if (length <= 0) return std::string();
    std::wstring text(static_cast<std::size_t>(length) + 1, L'\0');
    const int got = ::GetWindowTextW(edit, text.data(),
                                     static_cast<int>(text.size()));
    if (got <= 0) return std::string();
    text.resize(static_cast<std::size_t>(got));
    return ToUtf8(text);
}

int ReadComboIndex(HWND dlg, int id, int fallback) {
    HWND combo = ::GetDlgItem(dlg, id);
    if (combo == nullptr) return fallback;
    const int sel = static_cast<int>(::SendMessageW(combo, CB_GETCURSEL, 0, 0));
    return sel < 0 ? fallback : sel;
}

// The four page summaries + the UI-language and explicit Source/Target value
// cells, always re-read from the LIVE config: any callback the hub launches
// (picker / add dialog / manager / declared reset) can move them while the
// window stays open. Unknown stored language names pass through unchanged.
void RefreshDerivedLabels(HWND dlg, const AppConfig& config) {
    const AppConfig::Snapshot snap = config.GetSnapshot();
    PromptSetCtrlText(dlg, kIdUiLanguageValue,
                settings_hub::DescribeUiLanguageValue(snap.ui_language));
    PromptSetCtrlText(dlg, kIdTypingPairValue,
                I18n::GetLanguageDisplayName(snap.type_source_language));
    PromptSetCtrlText(dlg, kIdTypingTargetValue,
                I18n::GetLanguageDisplayName(snap.type_target_language));
    PromptSetCtrlText(dlg, kIdDragPairValue,
                I18n::GetLanguageDisplayName(snap.drag_source_language));
    PromptSetCtrlText(dlg, kIdDragTargetValue,
                I18n::GetLanguageDisplayName(snap.drag_target_language));
    // 261129_0200 (Proposal B unit 4, S7): an EMPTY user-language list renders
    // the empty-state hint instead of the blank row the v3 review flagged (a
    // section header with nothing under it). The decision stays in this window
    // layer on purpose: ComposeUserLanguageSummary({}) must keep returning ""
    // (the p3_c3 pure pin, tests/p3_c3_tests.inc:419) so the composer stays a
    // pure "what is registered" fold and the "what to do when nothing is"
    // copy stays a UI concern.
    {
        std::wstring user_langs =
            settings_hub::ComposeUserLanguageSummary(config.user_languages);
        if (user_langs.empty()) {
            user_langs = I18n::Get(StringId::SettingsUserLangEmpty);
        }
        PromptSetCtrlText(dlg, kIdUserLangSummary, user_langs);
    }
    PromptSetCtrlText(dlg, kIdDeclaredSummary,
                settings_hub::ComposeDeclaredLanguagesSummary(
                    config.openai_declared_languages));
    // 261205_0002 S4 (G3): the Advanced-tab system-prompt status line is
    // POPULATED from the saved state (it was created empty and never written).
    // Never blank: the helper always answers a full summary.
    PromptSetCtrlText(dlg, kIdSystemPromptStatus,
                      SystemPromptSavedStatusLine(config));
}

void SyncWarmupDesc(HWND dlg) {
    const int index = ReadComboIndex(dlg, kIdWarmupCombo, 0);
    PromptSetCtrlText(dlg, kIdWarmupDesc,
                I18n::Get(HubComboIndexWarmup(index) ? StringId::LoadModeWarmupDesc
                                                     : StringId::LoadModeOnUseDesc));
}

// 261128_0001: set while the hub itself is writing control text (init sync,
// preset fill). The quad's EN_CHANGE handler flips the preset radio to
// "custom" on ANY edit - these programmatic writes must not trip it (the
// flag is GUI-thread-only, like every other static in this file).
bool g_syncing_controls = false;

// 261128_0001 fix-r1 (R1-08 / R1-22 N4): the STICKY sampling-policy sync
// failure flag (GUI-thread-only, like every other static in this file). While
// set, kIdSamplingStatus states the truth - the sampling values did not reach
// the engine policy file - and no field edit may paper over it; the next
// successful sync clears it and the row falls back to the engine-applicability
// wording. Reset per hub open.
bool g_sampling_sync_failed = false;

// 261128_0001 final-completion (R2-15 caption): the STICKY config save-failure
// flag (GUI-thread-only, like every other static in this file). While set,
// kIdSamplingStatus carries the dedicated SettingsSaveFailed caption - this
// apply's single SaveToFile failed - and no field edit may paper over it. It is
// cleared by the sync-failure arm (the newer refusal wins the row) and reset
// per hub open; a later successful save closes the dialog, so there is no
// "cleared by success" transition to model.
bool g_config_save_failed = false;

// The honest engine-aware status row. The ONE authority is the pure
// HubSamplingStatusId (fix-r1 R1-08): a sticky config save failure states the
// save verdict first (final-completion R2-15 caption), a sticky sync failure
// beats the engine-applicability rule, which then reads
//   openai/google active -> "not applied on this engine" (the server/settings
//     own sampling there; the quad is disabled by SyncSamplingGates),
//   local/user_gguf/auto + temperature 0 -> "top_p/top_k ignored" (argmax is
//     unchanged by them, so hiding that would be a lie),
//   otherwise -> "applies to local/GGUF right away".
void SyncSamplingStatus(HWND dlg) {
    const int engine_idx = ReadComboIndex(dlg, kIdActiveEngineCombo, 0);
    const std::string_view token = HubEngineTokenAt(engine_idx);
    float temperature = -1.0f;
    const bool temperature_zero =
        ParseHubFloat(ReadEditUtf8(dlg, kIdTemperature), kHubTemperatureMin,
                      kHubTemperatureMax, temperature) &&
        temperature == 0.0f;
    PromptSetCtrlText(dlg, kIdSamplingStatus,
                I18n::Get(HubSamplingStatusId(g_sampling_sync_failed, token,
                                              temperature_zero,
                                              g_config_save_failed)));
}

// The selected preset radio, from the LIVE control state (not the draft): the
// runtime lock must follow what the user actually sees, exactly like the
// status row follows the live combo and the live temperature field.
int SelectedPreset(HWND dlg) {
    if (IsChecked(dlg, kIdPresetAccurate)) return kHubPresetAccurate;
    if (IsChecked(dlg, kIdPresetNatural)) return kHubPresetNatural;
    if (IsChecked(dlg, kIdPresetBalanced)) return kHubPresetBalanced;
    if (IsChecked(dlg, kIdPresetCustom)) return kHubPresetCustom;
    // No radio lit (a hand-built draft, or a click that landed outside the
    // WS_GROUP run): treat it as Custom so the quad stays editable - the
    // lock must never strand a user whose edits could not be expressed by a
    // named preset anyway.
    return kHubPresetCustom;
}

// 0/1 per the review's rule: every preset EXCEPT Custom pins the four values.
bool PresetIsNamedReadOnly(int preset) {
    return preset >= 0 && preset < kHubPresetCount && preset != kHubPresetCustom;
}

void SetSamplingQuadReadOnly(HWND dlg, bool read_only) {
    const int quad[] = {kIdTemperature, kIdTopP, kIdTopK, kIdRepPenalty};
    for (int id : quad) {
        if (HWND edit = ::GetDlgItem(dlg, id)) {
            ::SendMessageW(edit, EM_SETREADONLY, read_only ? TRUE : FALSE, 0);
        }
    }
}

// 261201_0001 (settings-live-paint follow-up): top_p/top_k carry an
// ADDITIONAL greedy lock (temperature == 0) on top of the named-preset lock.
// Same EM_SETREADONLY mechanism and S9 doctrine as SetSamplingQuadReadOnly -
// a lock is a read-only state, never EnableWindow (WS_DISABLED stays
// reserved for the engine-blocked case, whose graytext pair is pinned by the
// 261129 ncf A-section). Any WM_SETTEXT/EN_CHANGE on the temperature edit
// re-runs SyncSamplingGates and releases these two the moment the driver
// leaves 0, so the user is never trapped.
void SetSamplingQuadTopPkReadOnly(HWND dlg, bool read_only) {
    const int pair[] = {kIdTopP, kIdTopK};
    for (int id : pair) {
        if (HWND edit = ::GetDlgItem(dlg, id)) {
            ::SendMessageW(edit, EM_SETREADONLY, read_only ? TRUE : FALSE, 0);
        }
    }
}

// Engine + temperature gating for the sampling block. OpenAI/Google disable
// the quad AND the preset radios (native enabled state - IME/UIA untouched);
// temperature 0 locks only top_p/top_k while the field itself stays editable
// (it is the driver of the lock). Called after every event that can move one
// of the three inputs: init, quad EN_CHANGE, engine CBN_SELCHANGE, preset fill.
//
// 261129_0200 (Proposal B unit 4, S9): NAMED-SELECTION LOCK. When a named
// preset (Accurate / Natural / Balanced) is the selected radio, the four
// values ARE that preset's table, so the quad becomes READ-ONLY
// (EM_SETREADONLY) rather than merely showing numbers the user can silently
// diverge from. The Custom radio is the explicit "I am editing by hand" slot
// and releases the lock. Two independent native states, on purpose:
//   * WS_DISABLED  = the ENGINE cannot use these values at all (openai/google
//                    / no apply-extra seam), rendered by the classic
//                    graytext face (261129 A-section pins that pair).
//   * ES_READONLY  = the values are editable in principle but pinned - to the
//                    chosen preset, or (261201_0001) to the temperature
//                    driver's greedy zero - rendered card+text_dim
//                    (>= 4.5:1, T0), consistent across the whole quad.
// 261129_0200 fix-r1 (review F-09, comment correction): a read-only EDIT
// accepts NO input, so typing alone can never release the lock - the release
// paths are (a) clicking the Custom radio (the explicit "I am editing by
// hand" slot) and (b) a programmatic WM_SETTEXT, which DOES raise EN_CHANGE
// even on a read-only EDIT (the T3 witness drives exactly that), so an
// externally-driven value change still flips the selection to Custom. The
// user is never trapped. EM_SETREADONLY changes no text and no value, so the
// fail-closed apply/sync arms are untouched.
void SyncSamplingGates(HWND dlg, const HubActions& actions) {
    const bool extras = static_cast<bool>(actions.apply_extra);
    const int engine_idx = ReadComboIndex(dlg, kIdActiveEngineCombo, 0);
    const std::string_view token = HubEngineTokenAt(engine_idx);
    const bool engine_blocks = token == "openai" || token == "google";
    float temperature = -1.0f;
    const bool greedy =
        ParseHubFloat(ReadEditUtf8(dlg, kIdTemperature), kHubTemperatureMin,
                      kHubTemperatureMax, temperature) &&
        temperature == 0.0f;
    PromptSetCtrlEnabled(dlg, kIdTemperature, extras && !engine_blocks);
    PromptSetCtrlEnabled(dlg, kIdRepPenalty, extras && !engine_blocks);
    // 261201_0001 (settings-live-paint follow-up): greedy (temperature == 0)
    // LOCKS top_p/top_k through the read-only mechanism, NOT WS_DISABLED.
    // The values are the preset's own (the Accurate table ships temperature 0,
    // so the out-of-box hub hit this on every first paint): they stay shown,
    // legible (card + text_dim, the S9 static look, >= 4.5:1) and CONSISTENT
    // with the three other quad fields, and the lock releases the moment the
    // temperature driver moves off 0 (the EN_CHANGE re-gate). WS_DISABLED
    // stays reserved for the engine-blocked case (openai/google), whose
    // graytext face pair is pinned by the 261129 ncf A-section - a genuinely
    // unusable block keeps the honest classic signal.
    PromptSetCtrlEnabled(dlg, kIdTopP, extras && !engine_blocks);
    PromptSetCtrlEnabled(dlg, kIdTopK, extras && !engine_blocks);
    const bool presets = extras && !engine_blocks;
    PromptSetCtrlEnabled(dlg, kIdPresetAccurate, presets);
    PromptSetCtrlEnabled(dlg, kIdPresetNatural, presets);
    PromptSetCtrlEnabled(dlg, kIdPresetBalanced, presets);
    PromptSetCtrlEnabled(dlg, kIdPresetCustom, presets);
    // The named-preset lock. Only the radio state decides it, so a read-only
    // quad can never be mistaken for an engine-disabled one (the engine case
    // has already set WS_DISABLED above, which wins the rendered face).
    // 261201_0001: top_p/top_k carry the greedy lock (temperature 0) on top of
    // the named-preset lock - see SetSamplingQuadTopPkReadOnly.
    const bool named_lock = PresetIsNamedReadOnly(SelectedPreset(dlg));
    SetSamplingQuadReadOnly(dlg, named_lock);
    SetSamplingQuadTopPkReadOnly(dlg, named_lock || greedy);
    SyncSamplingStatus(dlg);
}

// The radio state is written explicitly (CheckDlgButton does NOT auto-uncheck
// the sibling radios - that only happens on a real click inside the WS_GROUP
// run), so every transition goes through this one function.
void SelectPresetRadio(HWND dlg, int preset) {
    ::CheckDlgButton(dlg, kIdPresetAccurate,
                     preset == kHubPresetAccurate ? BST_CHECKED : BST_UNCHECKED);
    ::CheckDlgButton(dlg, kIdPresetNatural,
                     preset == kHubPresetNatural ? BST_CHECKED : BST_UNCHECKED);
    ::CheckDlgButton(dlg, kIdPresetBalanced,
                     preset == kHubPresetBalanced ? BST_CHECKED : BST_UNCHECKED);
    ::CheckDlgButton(dlg, kIdPresetCustom,
                     preset == kHubPresetCustom ? BST_CHECKED : BST_UNCHECKED);
}

// Preset radio -> the four edits filled from the shipped table (custom keeps
// whatever the edits already hold - it is the "I am editing by hand" slot).
// The fill rides g_syncing_controls so the EN_CHANGE custom-flip ignores it.
void ApplyPresetToControls(HWND dlg, int preset) {
    if (preset == kHubPresetCustom || preset < 0 || preset >= kHubPresetCount) {
        return;
    }
    const HubSamplingPresetValues values = HubSamplingPresetAt(preset);
    g_syncing_controls = true;
    // FormatHubFloat already answers std::wstring (SetCtrlText takes a
    // wstring_view); only the integer top_k needs the UTF conversion.
    PromptSetCtrlText(dlg, kIdTemperature, FormatHubFloat(values.temperature));
    PromptSetCtrlText(dlg, kIdTopP, FormatHubFloat(values.top_p));
    PromptSetCtrlText(dlg, kIdTopK, ToUtf16(std::to_string(values.top_k)));
    PromptSetCtrlText(dlg, kIdRepPenalty, FormatHubFloat(values.repetition_penalty));
    g_syncing_controls = false;
}

// Pushes the whole draft into the controls (WM_INITDIALOG and the post-callback
// refresh after the user-language surfaces changed).
void SyncControlsFromDraft(HWND dlg, const HubDraft& draft) {
    g_syncing_controls = true; // the quad writes below must not flip the radio
    // 261123_0001 ctx-pilot: kIdLocalContext joins the General toggle row set
    // (8 entries, template order: the auto-send row, then its context row).
    // 261128_0001: the eighth slot is now kIdCloudFallbackEngines - the
    // cloud-fallback checkbox MOVED to the Engines tab, the draft field is
    // unchanged, only the id followed the control.
    const int toggle_ids[8] = {kIdAutoSend, kIdBackTranslation, kIdLocalContext,
                               kIdSound, kIdBadge, kIdStartWithWindows,
                               kIdDragToTranslate, kIdCloudFallbackEngines};
    const bool toggle_values[8] = {
        draft.auto_send,      draft.back_translation, draft.local_context,
        draft.sound,          draft.badge_visible,    draft.start_with_windows,
        draft.drag_to_translate, draft.cloud_fallback};
    for (int i = 0; i < 8; ++i) {
        ::CheckDlgButton(dlg, toggle_ids[i],
                         toggle_values[i] ? BST_CHECKED : BST_UNCHECKED);
    }

    ::CheckDlgButton(dlg, kIdThemeFluent,
                     draft.ui_theme == "fluent" ? BST_CHECKED : BST_UNCHECKED);
    ::CheckDlgButton(dlg, kIdThemeEditorial,
                     draft.ui_theme == "editorial" ? BST_CHECKED : BST_UNCHECKED);
    ::CheckDlgButton(dlg, kIdThemeMonolith,
                     draft.ui_theme == "monolith" ? BST_CHECKED : BST_UNCHECKED);

    for (int i = 0; i < 4; ++i) {
        PromptSetCtrlText(dlg, kHotkeyEditIds[i],
                    ToUtf16(draft.hotkey[i].valid ? draft.hotkey[i].canonical
                                                  : draft.hotkey[i].raw));
    }

    if (HWND combo = ::GetDlgItem(dlg, kIdWarmupCombo)) {
        ::SendMessageW(combo, CB_SETCURSEL,
                       static_cast<WPARAM>(draft.warmup_combo_index < 0
                                               ? 0
                                               : draft.warmup_combo_index),
                       0);
    }
    SyncWarmupDesc(dlg);

    // 261128_0001: the active-engine combo (five fixed tokens; an unknown
    // seed token leaves the selection empty, which the fold then refuses -
    // honest, never a silent normalization to "auto").
    if (HWND combo = ::GetDlgItem(dlg, kIdActiveEngineCombo)) {
        const int engine_idx = HubEngineTokenIndex(draft.active_engine);
        ::SendMessageW(combo, CB_SETCURSEL,
                       engine_idx >= 0 ? static_cast<WPARAM>(engine_idx)
                                       : static_cast<WPARAM>(-1),
                       0);
    }

    ::CheckDlgButton(dlg, kIdDiagLogEnabled,
                     draft.diag_log_enabled ? BST_CHECKED : BST_UNCHECKED);
    ::CheckDlgButton(dlg, kIdDiagLogContent,
                     draft.diag_log_content ? BST_CHECKED : BST_UNCHECKED);
    PromptSetCtrlText(dlg, kIdTemperature, ToUtf16(draft.temperature));
    PromptSetCtrlText(dlg, kIdTopP, ToUtf16(draft.top_p));
    PromptSetCtrlText(dlg, kIdTopK, ToUtf16(draft.top_k));
    PromptSetCtrlText(dlg, kIdRepPenalty, ToUtf16(draft.repetition_penalty));
    // The preset radio mirrors the DRAFT slot (MakeHubDraft derived it from
    // the quad); out-of-range falls to custom so a bad seed cannot render an
    // all-unchecked radio group.
    SelectPresetRadio(dlg, (draft.sampling_preset >= 0 &&
                                    draft.sampling_preset < kHubPresetCount)
                               ? draft.sampling_preset
                               : kHubPresetCustom);
    g_syncing_controls = false;
}

// Reads every editable control back into the draft (the seed supplies the
// fields that have no control: ui_language, and the badge/registry values the
// hub applies outside AppConfig).
HubDraft ReadDraftFromControls(HWND dlg, const HubDraft& seed) {
    HubDraft draft = seed;
    draft.auto_send = IsChecked(dlg, kIdAutoSend);
    draft.local_context = IsChecked(dlg, kIdLocalContext); // 261123_0001 ctx-pilot
    draft.back_translation = IsChecked(dlg, kIdBackTranslation);
    draft.sound = IsChecked(dlg, kIdSound);
    draft.badge_visible = IsChecked(dlg, kIdBadge);
    draft.start_with_windows = IsChecked(dlg, kIdStartWithWindows);
    draft.drag_to_translate = IsChecked(dlg, kIdDragToTranslate);
    draft.cloud_fallback = IsChecked(dlg, kIdCloudFallbackEngines);

    draft.ui_theme = IsChecked(dlg, kIdThemeEditorial)  ? "editorial"
                     : IsChecked(dlg, kIdThemeMonolith) ? "monolith"
                                                        : "fluent";

    for (int i = 0; i < 4; ++i) {
        draft.hotkey[i] = MakeHubHotkeyField(ReadEditUtf8(dlg, kHotkeyEditIds[i]));
    }

    draft.warmup_combo_index =
        ReadComboIndex(dlg, kIdWarmupCombo, seed.warmup_combo_index);

    // 261128_0001: the active-engine token (combo index -> the persisted
    // token; no selection keeps the SEED value so an unopened combo can never
    // invent "auto" - the fold validates whatever string lands here) and the
    // preset radio (no checked radio -> the seed slot, same rule).
    const int engine_idx = ReadComboIndex(dlg, kIdActiveEngineCombo, -1);
    draft.active_engine = (engine_idx >= 0 && engine_idx < kHubEngineTokenCount)
                              ? std::string(HubEngineTokenAt(engine_idx))
                              : seed.active_engine;
    draft.sampling_preset = IsChecked(dlg, kIdPresetAccurate)
                                ? kHubPresetAccurate
                            : IsChecked(dlg, kIdPresetNatural) ? kHubPresetNatural
                            : IsChecked(dlg, kIdPresetBalanced)
                                ? kHubPresetBalanced
                            : IsChecked(dlg, kIdPresetCustom) ? kHubPresetCustom
                                                              : seed.sampling_preset;

    draft.diag_log_enabled = IsChecked(dlg, kIdDiagLogEnabled);
    draft.diag_log_content = IsChecked(dlg, kIdDiagLogContent);
    draft.temperature = ReadEditUtf8(dlg, kIdTemperature);
    draft.top_p = ReadEditUtf8(dlg, kIdTopP);
    draft.top_k = ReadEditUtf8(dlg, kIdTopK);
    draft.repetition_penalty = ReadEditUtf8(dlg, kIdRepPenalty);
    return draft;
}

// Enables exactly the controls whose backing callback exists. A half-wired
// build shows a greyed row instead of a button that silently does nothing.
void SyncActionGates(HWND dlg, const HubActions& actions) {
    PromptSetCtrlEnabled(dlg, kIdUiLanguageSearch,
                   static_cast<bool>(actions.open_ui_language_picker));
    PromptSetCtrlEnabled(dlg, kIdTypingPairChange,
                   static_cast<bool>(actions.change_typing_pair));
    PromptSetCtrlEnabled(dlg, kIdTypingTargetChange,
                   static_cast<bool>(actions.change_typing_target));
    PromptSetCtrlEnabled(dlg, kIdDragPairChange,
                   static_cast<bool>(actions.change_drag_pair));
    PromptSetCtrlEnabled(dlg, kIdDragTargetChange,
                   static_cast<bool>(actions.change_drag_target));
    PromptSetCtrlEnabled(dlg, kIdOpenAi, static_cast<bool>(actions.open_openai));
    PromptSetCtrlEnabled(dlg, kIdGgufManager,
                   static_cast<bool>(actions.open_gguf_manager));
    PromptSetCtrlEnabled(dlg, kIdModelDownload,
                   static_cast<bool>(actions.open_model_download));
    PromptSetCtrlEnabled(dlg, kIdUserLangAdd,
                   static_cast<bool>(actions.open_user_language));
    PromptSetCtrlEnabled(dlg, kIdUserLangManage,
                   static_cast<bool>(actions.open_user_language_manager));
    PromptSetCtrlEnabled(dlg, kIdCheckUpdates, static_cast<bool>(actions.check_updates));
    PromptSetCtrlEnabled(dlg, kIdResetDefaults, static_cast<bool>(actions.reset_defaults));
    PromptSetCtrlEnabled(dlg, kIdCheatSheet, static_cast<bool>(actions.open_cheat_sheet));
    PromptSetCtrlEnabled(dlg, kIdBadge, static_cast<bool>(actions.set_badge_visible));

    // The remaining extra fields (drag / cloud fallback) have no AppConfig verb
    // and stay with the caller's apply_extra; the hotkey/sampling/diag fields
    // moved to the locked config verbs in the V10F-R1 F-02 round.
    const bool extras = static_cast<bool>(actions.apply_extra);
    for (int i = 0; i < 4; ++i) PromptSetCtrlEnabled(dlg, kHotkeyEditIds[i], extras);
    PromptSetCtrlEnabled(dlg, kIdTemperature, extras);
    PromptSetCtrlEnabled(dlg, kIdTopP, extras);
    PromptSetCtrlEnabled(dlg, kIdTopK, extras);
    PromptSetCtrlEnabled(dlg, kIdRepPenalty, extras);
    PromptSetCtrlEnabled(dlg, kIdDragToTranslate, extras);
    PromptSetCtrlEnabled(dlg, kIdCloudFallbackEngines, extras);
    // 261128_0001: the engine selection rides extra.active_engine to the
    // caller (which persists it through SetEngineTypeName), so an unwired
    // build greys the combo like every other extra-backed control. The
    // engine/temperature SAMPLING gates stack on top in SyncSamplingGates,
    // called right after this function at init and on every relevant event.
    PromptSetCtrlEnabled(dlg, kIdActiveEngineCombo, extras);
}

// 261203_0001 (hub paint persistence): the ACTIVE page host owns the
// decoration pixels now, so every path that changes them must repaint the host
// as well as the dialog. Defined next to the host paint subclass below;
// declared here because ShowPage and the hotkey-capture transitions
// (which run earlier in the file) are its callers.
void InvalidateHubDecorationHost(HWND dlg);

void ShowPage(HWND dlg, int tab) {
    const int active = (tab >= 0 && tab < kHubTabCount) ? tab : 0;
    // 261129_0200 (Proposal B unit 2, ADR-2): the page backdrop hosts come
    // first (they sit BEHIND the controls in z-order), then the flat control
    // set. The trailing InvalidateRect is the S1 acceptance rule: a tab
    // switch must repaint the whole dialog surface, so any decoration the
    // previous page owned is erased instead of ghosting over the next one.
    for (std::size_t p = 0; p < kHubPageHostCount; ++p) {
        if (HWND host = ::GetDlgItem(dlg, kHubPageHostIds[p])) {
            ::ShowWindow(host, static_cast<int>(p) == active ? SW_SHOW
                                                           : SW_HIDE);
        }
    }
    for (std::size_t i = 0; i < kHubPageControlCount; ++i) {
        const WORD id = kHubPageControlIds[i];
        if (HWND control = ::GetDlgItem(dlg, id)) {
            ::ShowWindow(control, HubControlTab(id) == active ? SW_SHOW : SW_HIDE);
        }
    }
    ::InvalidateRect(dlg, nullptr, TRUE);
    // 261203_0001: the newly shown host paints the page face AND the
    // decorations in one pass, so it needs the invalidation the parent gets -
    // SW_SHOW alone does not repaint a window USER still considers valid.
    InvalidateHubDecorationHost(dlg);
}

// The live tab of the runtime strip (-1 when the strip is missing or answers
// no selection - the reveal rule then treats every page control as hidden).
int CurrentTabIndex(HWND dlg) {
    HWND tab = ::GetDlgItem(dlg, kIdTab);
    if (tab == nullptr) return -1;
    return static_cast<int>(::SendMessageW(tab, TCM_GETCURSEL, 0, 0));
}

// 261128_0001 fix round 2 (R2-01): make a refusal READABLE before returning.
// Both error surfaces of the apply path (the kIdSamplingStatus row a failed
// sampling-policy sync writes, and the per-field edits the fold focuses) live on
// ONE page each, so writing the text or setting focus while the strip shows
// another page touches an invisible window: the dialog refuses "with no visible
// reason" (the round-2 P2 finding). The rule is the pure HubRevealTabForError;
// this is its window half: switch the strip to the owning page, drive ShowPage
// directly (TCM_SETCURSEL is SILENT - it does not fire TCN_SELCHANGE, verified
// against a live strip - so the page switch cannot ride the notification), then
// focus the error control so a screen reader announces it and a keyboard user is
// parked on the explanation. No modal, no apply, the dialog stays open for
// [확인] to retry and [취소] to discard. (On the sampling-sync arm nothing at all
// was applied, so cancel is a complete discard there; the config-save arm this
// helper also serves has already pushed its other stores - see the R2-16 / R5-05
// note in ApplyAndClose and the SettingsSaveFailed caption.)
void RevealAndFocus(HWND dlg, WORD id) {
    if (HWND control = ::GetDlgItem(dlg, id)) {
        const int reveal = HubRevealTabForError(id, CurrentTabIndex(dlg));
        if (reveal >= 0) {
            if (HWND tab = ::GetDlgItem(dlg, kIdTab)) {
                ::SendMessageW(tab, TCM_SETCURSEL, reveal, 0);
            }
            ShowPage(dlg, reveal);
        }
        ::SetFocus(control);
    }
}

// The tab strip: SysTabControl32 has NO predefined dialog-template class atom,
// so it is created here into a MapDialogRect-mapped DLU rect (the HfAdd
// progress-bar precedent). It is a HEADER BAND only (y 6..30 DLU): the page
// controls are DLGTEMPLATE children BELOW it, so a tab repaint can never erase
// one.
void CreateTabStrip(HWND dlg) {
    INITCOMMONCONTROLSEX icc = {};
    icc.dwSize = sizeof(icc);
    icc.dwICC = ICC_TAB_CLASSES;
    ::InitCommonControlsEx(&icc);

    RECT rc = kHubTabStripDlu;
    ::MapDialogRect(dlg, &rc);
    // 261128_0001 (D2): TCS_FOCUSNEVER is GONE - the strip keeps WS_TABSTOP so
    // Tab reaches it and the native arrow / Ctrl+Tab keys switch the four pages
    // (TCN_SELCHANGE already drives ShowPage). The old flag made the tabs
    // mouse-only, which the accessibility pass called out as a dead end.
    HWND tab = ::CreateWindowExW(
        0, WC_TABCONTROLW, L"",
        WS_CHILD | WS_VISIBLE | WS_TABSTOP, rc.left, rc.top,
        rc.right - rc.left, rc.bottom - rc.top, dlg,
        reinterpret_cast<HMENU>(static_cast<INT_PTR>(kIdTab)),
        ::GetModuleHandleW(nullptr), nullptr);
    if (tab == nullptr) {
        DIAG_F("UI/SettingsHub/001: tab strip creation failed (GLE %lu)\n",
               ::GetLastError());
        return;
    }
    // The tab does not inherit the dialog font (created at runtime).
    if (HFONT font = reinterpret_cast<HFONT>(
            ::SendMessageW(dlg, WM_GETFONT, 0, 0))) {
        ::SendMessageW(tab, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
    }
    for (int i = 0; i < kHubTabCount; ++i) {
        const std::wstring caption = I18n::Get(HubTabCaptionId(i));
        TCITEMW item = {};
        item.mask = TCIF_TEXT;
        item.pszText = const_cast<wchar_t*>(caption.c_str());
        ::SendMessageW(tab, TCM_INSERTITEMW, static_cast<WPARAM>(i),
                       reinterpret_cast<LPARAM>(&item));
    }
    ::SendMessageW(tab, TCM_SETCURSEL, 0, 0);
}

// 261203_0001 (hub paint persistence): the host paint subclass, defined after
// PaintHubDecorations (it borrows that pass). Declared here because
// CreatePageHosts registers it on every host it materializes. The id is the
// SetWindowSubclass/RemoveWindowSubclass match key - the ref data stays 0, so
// removal can never miss the way the chrome stack's danger/radio refs once
// did (settings_hub_chrome.hpp R2-10).
constexpr UINT_PTR kHubPageHostSubclassId = 1;
LRESULT CALLBACK HubPageHostSubclass(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp,
                                     UINT_PTR uid, DWORD_PTR ref);

// 261129_0200 (Proposal B unit 2, ADR-2): the four RUNTIME page backdrop
// hosts - one opaque card surface per page, created right after the tab
// strip (so the ApplyHubChrome tree walk below covers them) and pushed to
// the BOTTOM of the z-order, behind every template control. NO reparenting:
// the page controls stay direct children of the dialog (IsDialogMessageW tab
// order walks direct children only; GetDlgItem pins resolve template
// children; the template byte pins stay at 79 items). Visibility is ShowPage's
// alone - the hosts are created WITHOUT WS_VISIBLE. The rect is the page
// content band (x 8..412, y 36..284 DLU) through the dialog's own metric.
// 261201_0001 (settings-live-paint): WS_CLIPSIBLINGS is MANDATORY on the
// hosts. STATIC carries CS_PARENTDC, so without it each host erases onto the
// parent dialog's single client surface UNCLIPPED by the sibling controls
// above it; USER dispatches the paint cycle top-z first, so the bottom-z
// host paints LAST and its opaque surface_card fill overdraws the entire
// page band on the SHOWN window (headless WM_PRINT walks were fixed
// bottom-up in 05a263c, which is why captures were green while the live
// window was blank). Offscreen probe-verified (docs/261201_0001_session_
// settings-live-paint/debug-report.md): with the flag, USER clips the host's
// output against the controls and the band paints; without it, 0 non-card px.
void CreatePageHosts(HWND dlg) {
    RECT rc{8, 36, 412, 284};
    ::MapDialogRect(dlg, &rc);
    for (std::size_t p = 0; p < kHubPageHostCount; ++p) {
        HWND host = ::CreateWindowExW(
            0, L"STATIC", L"", SS_NOPREFIX | WS_CHILD | WS_CLIPSIBLINGS,
            rc.left, rc.top,
            rc.right - rc.left, rc.bottom - rc.top, dlg,
            reinterpret_cast<HMENU>(static_cast<INT_PTR>(kHubPageHostIds[p])),
            ::GetModuleHandleW(nullptr), nullptr);
        if (host == nullptr) {
            DIAG_F("UI/SettingsHub/015: page host %zu creation failed (GLE %lu)\n",
                   p, ::GetLastError());
            continue;
        }
        if (HFONT font = reinterpret_cast<HFONT>(
                ::SendMessageW(dlg, WM_GETFONT, 0, 0))) {
            ::SendMessageW(host, WM_SETFONT, reinterpret_cast<WPARAM>(font),
                           TRUE);
        }
        // Behind the controls: every template child was created first, so a
        // single HWND_BOTTOM pass per host parks the whole host set at the
        // bottom (mutual host order is irrelevant - only one shows at a time).
        ::SetWindowPos(host, HWND_BOTTOM, 0, 0, 0, 0,
                       SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
        // 261203_0001 (hub paint persistence): the host OWNS the card fill and
        // the decorations in ONE paint pass. The parent's own WM_PAINT route
        // (PaintHubDecorations on the dialog DC) is still walked, but the
        // opaque host paints LAST on a shown window, so the swatch chips, the
        // capture ring and the Advanced danger frame it had drawn were
        // overpainted by the host's surface_card fill (the swatches vanished
        // on first show; tab switches and theme clicks repainted them back
        // only until the next host cycle). Registration failure is fail-soft:
        // the host keeps its plain face and the parent route is unchanged.
        if (::SetWindowSubclass(host, HubPageHostSubclass,
                                kHubPageHostSubclassId, 0) != TRUE) {
            DIAG_F("UI/SettingsHub/016: page host %zu paint subclass "
                   "registration failed (GLE %lu)\n",
                   p, ::GetLastError());
        }
    }
}

// 261128_0001 fix round 2 (R2-01): every refusal lands on the page that OWNS
// the offending control (RevealAndFocus), so the user sees both the field and
// its inline verdict instead of an invisible focus move on a hidden page. The
// hotkey edits are on General (already the showing page in practice), the quad
// and preset radios on Advanced, the engine combo on Engines.
void FocusFirstInvalid(HWND dlg, const HubFieldErrors& errors) {
    if (errors.hotkey_toggle) {
        RevealAndFocus(dlg, kIdHotkeyToggle);
    } else if (errors.hotkey_lang) {
        RevealAndFocus(dlg, kIdHotkeyLang);
    } else if (errors.hotkey_mode) {
        RevealAndFocus(dlg, kIdHotkeyMode);
    } else if (errors.hotkey_selection) {
        RevealAndFocus(dlg, kIdHotkeySelection);
    } else if (errors.temperature) {
        RevealAndFocus(dlg, kIdTemperature);
    } else if (errors.top_p) {
        RevealAndFocus(dlg, kIdTopP);
    } else if (errors.top_k) {
        RevealAndFocus(dlg, kIdTopK);
    } else if (errors.repetition_penalty) {
        RevealAndFocus(dlg, kIdRepPenalty);
    } else if (errors.active_engine) {
        // 261128_0001: an unknown engine token lands on the combo, where the
        // only fix (picking one of the five live tokens) is one click away.
        RevealAndFocus(dlg, kIdActiveEngineCombo);
    } else if (errors.sampling_preset) {
        RevealAndFocus(dlg, kIdPresetCustom);
    }
}

// The inline-verdict STATIC beside each hotkey EDIT (HubHotkeySlot order).
const WORD kHotkeyMsgIds[4] = {kIdHotkeyToggleMsg, kIdHotkeyLangMsg,
                               kIdHotkeyModeMsg, kIdHotkeySelectionMsg};

// Defined below StartHotkeyCapture (it re-arms across edits).
void CancelHotkeyCaptureIfAny(HWND dlg, HubDialogState* st);

// EN_SETFOCUS arms the key-capture session (the accessible replacement for
// manual typing): the prompt string becomes the EDIT text so a screen reader
// announces the interaction, the row message clears, and every key the user
// presses from here is captured by the dialog until Enter/Esc. Arming on
// FOCUS (not on a second Enter/click) keeps one idiom for keyboard, mouse and
// assistive-tech users. An unwired apply_extra greys the edits, so no
// session can start there.
void StartHotkeyCapture(HWND dlg, HubDialogState* st, WORD id) {
    const int slot = HubHotkeySlot(id);
    if (slot < 0 || !st->actions.apply_extra) return;
    CancelHotkeyCaptureIfAny(dlg, st);
    st->capture_slot = slot;
    st->capture = HubHotkeyCaptureState{};
    st->capture.active = true;
    st->capture_invalid = false;
    PromptSetCtrlText(dlg, id, I18n::Get(StringId::SettingsHotkeyCapturePrompt));
    PromptSetCtrlText(dlg, kHotkeyMsgIds[slot], L"");
    if (HWND edit = ::GetDlgItem(dlg, id)) {
        ::SendMessageW(edit, EM_SETSEL, 0, -1); // the prompt reads as one unit
    }
    ::InvalidateRect(dlg, nullptr, TRUE); // the focus ring follows
    // 261203_0001: the ring lives on the page host's own paint pass.
    InvalidateHubDecorationHost(dlg);
}

// Silent cancel (Esc / kill-focus): the EDIT springs back to the last valid
// canonical spelling - without the old MessageBeep, the feedback is visual.
void CancelHotkeyCaptureIfAny(HWND dlg, HubDialogState* st) {
    if (st->capture_slot < 0) return;
    const int slot = st->capture_slot;
    PromptSetCtrlText(dlg, kHotkeyEditIds[slot], ToUtf16(st->hotkey_last_valid[slot]));
    PromptSetCtrlText(dlg, kHotkeyMsgIds[slot], L"");
    st->capture = HubHotkeyCaptureState{};
    st->capture_slot = -1;
    st->capture_invalid = false;
    ::InvalidateRect(dlg, nullptr, TRUE);
    InvalidateHubDecorationHost(dlg); // 261203_0001: host-owned ring
}

// Enter: resolve the accumulated chord through the parser authority. Valid
// -> the canonical spelling lands in the EDIT, the success string lands in
// the row message, and the session STAYS armed (the field remains a capture
// surface while focused; the next key starts a new chord). Invalid (modifier
// only) -> the inline explanation replaces the beep+spring-back and the user
// simply presses the intended key or Esc. Enter with NO key pressed at all
// is a silent no-op (focus alone must not raise an error).
void CommitHotkeyCapture(HWND dlg, HubDialogState* st) {
    if (st->capture_slot < 0) return;
    const int slot = st->capture_slot;
    if (!st->capture.saw_key) {
        return;
    }
    const HubHotkeyCaptureCommit commit = HubHotkeyCaptureFinish(st->capture);
    if (!commit.ok) {
        st->capture_invalid = true;
        PromptSetCtrlText(dlg, kHotkeyMsgIds[slot],
                    I18n::Get(StringId::SettingsHotkeyCaptureInvalid));
        st->capture.has_main_key = false; // the next main key is the retry
        st->capture.main_key = 0;
        ::InvalidateRect(dlg, nullptr, TRUE); // the danger ring follows
        // 261203_0001: the invalid ring lives on the page host's pass too.
        InvalidateHubDecorationHost(dlg);
        return;
    }
    st->hotkey_last_valid[slot] = commit.canonical;
    PromptSetCtrlText(dlg, kHotkeyEditIds[slot], ToUtf16(commit.canonical));
    PromptSetCtrlText(dlg, kHotkeyMsgIds[slot],
                I18n::Get(StringId::SettingsHotkeyCaptureSuccess));
    st->capture.has_main_key = false;
    st->capture.main_key = 0;
    st->capture_invalid = false;
    ::InvalidateRect(dlg, nullptr, TRUE);
    InvalidateHubDecorationHost(dlg); // 261203_0001: host-owned ring
}

// The thin EDIT subclass: only active while a capture session owns THIS
// edit. While armed it SWALLOWS what the capture machine or a native text
// insert would consume: key-downs feed the pure state machine, and
// 261128_0001 fix-r1 (R1-02) the printable/IME input (WM_CHAR, WM_SYSCHAR,
// WM_UNICHAR, fix-r2 the WM_DEADCHAR/WM_SYSDEADCHAR pair, the WM_IME_*
// composition stream) is dropped too, so typed
// characters never corrupt the prompt display and an IME never starts a
// composition window over the capture field. Enter / Esc / Tab are NOT
// handled here: the main pump's IsDialogMessage prefilter
// (TrySettingsHubIsDialogMessage) turns them into WM_COMMAND IDOK/IDCANCEL
// and native focus navigation first, which the dialog proc already routes to
// commit / cancel / move-on. Everything else (including every message while
// no session is armed) falls through to the original proc untouched -
// drawing, caret, selection, IME and UIA behavior stay the native EDIT's
// own, so this is not a custom text editor.
LRESULT CALLBACK HubHotkeyEditSubclass(HWND hwnd, UINT msg, WPARAM wp,
                                       LPARAM lparam, UINT_PTR /*uid*/,
                                       DWORD_PTR ref) {
    auto* st = reinterpret_cast<HubDialogState*>(ref);
    bool armed = false;
    if (st != nullptr) {
        const int slot =
            HubHotkeySlot(static_cast<WORD>(::GetDlgCtrlID(hwnd)));
        armed = slot >= 0 && st->capture_slot == slot && st->capture.active;
    }
    if (armed) {
        if (msg == WM_KEYDOWN || msg == WM_SYSKEYDOWN) {
            // VK_PROCESSKEY is the IME's placeholder key-down: swallowed like
            // the rest of the IME stream, never recorded as a chord key.
            if (static_cast<UINT>(wp) == VK_PROCESSKEY) return 0;
            const bool ctrl = (::GetKeyState(VK_CONTROL) & 0x8000) != 0;
            const bool shift = (::GetKeyState(VK_SHIFT) & 0x8000) != 0;
            const bool alt = (::GetKeyState(VK_MENU) & 0x8000) != 0;
            const bool win = (::GetKeyState(VK_LWIN) & 0x8000) != 0 ||
                             (::GetKeyState(VK_RWIN) & 0x8000) != 0;
            HubHotkeyCaptureKey(st->capture, static_cast<UINT>(wp), ctrl, shift,
                                alt, win);
            const std::string chord = HubHotkeyCaptureChord(st->capture);
            if (!chord.empty()) {
                ::SetWindowTextW(hwnd, ToUtf16(chord).c_str());
            }
            return 0;
        }
        if (msg == WM_CHAR || msg == WM_SYSCHAR || msg == WM_UNICHAR ||
            msg == WM_DEADCHAR || msg == WM_SYSDEADCHAR ||
            msg == WM_IME_STARTCOMPOSITION || msg == WM_IME_COMPOSITION ||
            msg == WM_IME_ENDCOMPOSITION || msg == WM_IME_CHAR ||
            msg == WM_IME_KEYDOWN || msg == WM_IME_KEYUP) {
            // fix-r1 (R1-02): no printable text and no IME composition ever
            // reaches the armed capture field. fix-r2 (Qwen P3): the dead-key
            // pair is swallowed too, so a pressed compose key (^, ~) cannot
            // inject a pending dead character into the capture edit behind
            // the chord display.
            return 0;
        }
        if (msg == WM_GETDLGCODE) {
            // Belt for the same rule: the armed field declares it wants
            // characters, so no dialog layer may treat printable input as a
            // command while a session is live (DLGC_WANTALLKEYS is
            // deliberately NOT set - Enter/Esc/Tab must keep reaching
            // IsDialogMessage for the commit/cancel/navigation routing).
            return ::DefSubclassProc(hwnd, msg, wp, lparam) | DLGC_WANTCHARS;
        }
    }
    return ::DefSubclassProc(hwnd, msg, wp, lparam);
}

// 261128_0001 (chrome wiring): the hub's dark chrome in one place, defined
// next to HubGdiColor below (forward-declared here because PreviewHubTheme
// sits earlier in the file). Paints from the ACTIVE theme tokens so a live
// preview recolors everything; every call is fail-soft, so a pre-1903 build
// keeps its current look (designer §9).
void ApplyHubChrome(HWND dlg);

// 261129_0200 (Proposal B unit 4/5): the one re-style entry point (typography
// + chrome + synchronous repaint). Defined next to the chrome helpers below;
// declared here because PreviewHubTheme sits earlier in the file.
void RestyleHub(HWND dlg, bool relayout);

// 261129_0200 (Proposal B unit 2): the measured layout engine, defined below;
// declared here because RestyleHub's relayout leg calls it.
void ApplyHubMeasuredLayout(HWND dlg);

// 261129_0200 (Proposal B unit 5): set while RestyleHub is applying a re-style.
// SetWindowTheme makes Windows deliver WM_THEMECHANGED synchronously back to
// the same window (measured, see the RestyleHub comment), so without this flag
// the theme-change handler would re-enter the re-style from inside itself.
// GUI-thread-only, like every other static in this file.
bool g_restyling_hub = false;

// A theme radio click: live-preview the theme at runtime (never persisted
// from here) and repaint so the swatch rail + danger chrome follow.
void PreviewHubTheme(HWND dlg, HubDialogState* st, std::string_view token) {
    const std::string apply = HubThemePreviewBegin(st->theme_preview, token);
    ui::SetActiveTheme(apply);
    // 261128_0001 (chrome wiring): the DWM caption/border colors and the
    // CTLCOLOR brush set ride the active tokens, so a preview recolors the
    // whole chrome at once.
    // 261129_0200 (Proposal B unit 4/5, spec §5.1-1): the header typography,
    // the chrome and the pixels all move together through RestyleHub, whose
    // final RedrawWindow(... RDW_UPDATENOW) repaints the dialog AND every child
    // synchronously. InvalidateRect only marked the dialog dirty, so the
    // recolor landed whenever the loop next dispatched WM_PAINT - and a
    // headless capture saw nothing at all.
    RestyleHub(dlg, /*relayout=*/true);
}

// Every discard path ([취소] / Esc / the caption X): restore the seed theme
// when a preview is live. No-op when the user previewed nothing. (No dlg
// param: every caller destroys the window right after, so a repaint of the
// dying surface would be wasted work.)
void RestoreHubThemePreview(HubDialogState* st) {
    const std::string restore = HubThemePreviewCancel(st->theme_preview);
    if (!restore.empty()) {
        ui::SetActiveTheme(restore);
    }
}

// ---- WM_PAINT decorations: the dialog paints, the controls stay native -----

// ThemeTokens carry 0xRRGGBB; GDI wants 0xBBGGRR.
COLORREF HubGdiColor(UINT32 rgb) {
    return static_cast<COLORREF>(((rgb & 0xFF0000) >> 16) |
                                 (rgb & 0x00FF00) |
                                 ((rgb & 0x0000FF) << 16));
}

// 261128_0001 (chrome wiring): the hub's dark chrome in one place (the
// forward declaration above PreviewHubTheme resolves here). The brush set
// lives in a function-static because HubDialogState is copy-assigned at open
// time (a raw handle member would double-delete); the single-instance hub +
// GUI-thread-only access make that safe. SetColors deletes the previous
// brushes, so a live theme preview recolors the chrome at once.
ui::chrome::DarkDialogBrushes& HubDarkBrushes() {
    static ui::chrome::DarkDialogBrushes brushes;
    return brushes;
}

// 261129_0200 (Proposal B unit 4/5, spec §3.2.6): the six SECTION headers the
// themed typography applies to - the General theme label, the General hotkey
// header, the Engines warmup + active-engine labels, the Languages "My
// languages" header, and the Advanced sampling header. Every one is a
// LBL|GRP STATIC in the template, so they are exactly the "section" rows and
// no body label is swept up by accident.
// 261209_0001: the pair group headings are body labels, not header-font rows.
const WORD kHubHeaderIds[6] = {kIdUiThemeLabel,     kIdHotkeyHeader,
                               kIdWarmupLabel,      kIdActiveEngineLabel,
                               kIdUserLangHeader,   kIdSamplingSection};

// 261129_0200 (Proposal B unit 4/5, spec §2.1): the section-header typography
// holder. The three themes differentiate their headers by size and weight
// (chrome.header_point_size / header_weight). 261129_0200 fix-r1 (review C8,
// F-04/F-05): the height is derived from the AUTHORED POINT SIZE at the
// window's DPI (points * DPI / 72), not from the dialog font's leading-
// inclusive tmHeight passed as a negative (character) height - the old math
// rendered the headers ~1 leading factor larger than the 9.5/10/8.5pt ladder
// and discarded the DPI input. The face is the theme's own font_ui (the
// token the review found referenced zero times).
//
// Lifecycle rules this holder exists to satisfy (spec §5.1-2, verbatim):
//   * The font is owned HERE, never in HubDialogState - that struct is
//     copy-assigned at open time, so a raw HFONT member would double-free.
//     Same function-static-RAII pattern as HubDarkBrushes above and
//     HubChromeResources in the chrome header.
//   * Apply() creates the NEW font, selects it onto every header control,
//     and only THEN deletes the previous one - so the font a control is
//     using is never the font being freed.
//   * Reset() first restores the DIALOG font on every header, then frees.
//   * WM_DESTROY calls Reset() while the controls still exist, before the
//     chrome subclasses come off (see the WM_DESTROY order).
class HubHeaderFontSet {
public:
    HubHeaderFontSet() = default;
    HubHeaderFontSet(const HubHeaderFontSet&) = delete;
    HubHeaderFontSet& operator=(const HubHeaderFontSet&) = delete;
    ~HubHeaderFontSet() { Release(); }

    // (Re)creates the header font for the active theme at the window's DPI and
    // selects it onto every header control. Returns the number of controls
    // that took it (0 = nothing to do or creation failed: the dialog font
    // stays, which is exactly the pre-fix rendering, so a failure is a
    // no-op rather than a broken dialog).
    int Apply(HWND dlg, const ui::ThemeTokens& t) {
        if (dlg == nullptr) return 0;
        const UINT dpi = ui::WindowDpi(dlg);
        // 261129_0200 fix-r1 (review C8, F-04): the authored point size, in
        // pixels, at the window's DPI. The conversion is the shared pure
        // helper HubHeaderHeightPx, so the 96/144-DPI + face pin in the layout
        // suite drives the exact expression this call evaluates (review R2-8:
        // the round-1 metric had no gate at all).
        const int height_16 =
            settings_hub::HubHeaderHeightPx(t.chrome.header_point_size,
                                            static_cast<int>(dpi));
        if (height_16 <= 0) return 0;
        const int weight = t.chrome.header_weight > 0 ? t.chrome.header_weight : FW_SEMIBOLD;
        HFONT next = ::CreateFontW(
            -height_16, 0, 0, 0, weight, FALSE, FALSE, FALSE,
            DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
            CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, t.font_ui);
        if (next == nullptr) return 0;
        int applied = 0;
        for (WORD id : kHubHeaderIds) {
            if (HWND header = ::GetDlgItem(dlg, id)) {
                ::SendMessageW(header, WM_SETFONT,
                               reinterpret_cast<WPARAM>(next), FALSE);
                ++applied;
            }
        }
        // Apply-then-delete: every control already points at `next`, so the old
        // handle is unreferenced before it is freed.
        if (font_ != nullptr) ::DeleteObject(font_);
        font_ = next;
        return applied;
    }

    // Restores the dialog font on every header, then frees our handle. Safe to
    // call repeatedly and safe on a half-initialized dialog.
    void Reset(HWND dlg) {
        if (dlg != nullptr && font_ != nullptr) {
            HFONT dialog_font =
                reinterpret_cast<HFONT>(::SendMessageW(dlg, WM_GETFONT, 0, 0));
            for (WORD id : kHubHeaderIds) {
                if (HWND header = ::GetDlgItem(dlg, id)) {
                    ::SendMessageW(header, WM_SETFONT,
                                   reinterpret_cast<WPARAM>(dialog_font), FALSE);
                }
            }
        }
        Release();
    }

    HFONT get() const { return font_; }

private:
    void Release() {
        if (font_ != nullptr) {
            ::DeleteObject(font_);
            font_ = nullptr;
        }
    }
    HFONT font_ = nullptr;
};

HubHeaderFontSet& HubHeaderFonts() {
    static HubHeaderFontSet fonts;
    return fonts;
}

// 261129_0200 (Proposal B unit 4/5): the ONE re-style entry point. A theme
// preview, a DPI change, a High Contrast toggle and a WM_THEMECHANGED all move
// the same three things - the header typography, the chrome palette/tree, and
// the painted pixels - so they share this function instead of each doing its
// own partial job (the review's S10 root cause was exactly that kind of drift).
// The header font is re-applied BEFORE the repaint so the paint and the
// measured layout both see the final typography.
//
// 261129_0200 (Proposal B unit 5, re-entrancy guard): `ApplyHubChrome` ->
// `ApplyDarkExplorerThemeTree` -> `SetWindowTheme` makes Windows deliver
// `WM_THEMECHANGED` back to this dialog SYNCHRONOUSLY, from inside the call
// (measured on Win11 26200: the message arrives before SetWindowTheme returns).
// The WM_THEMECHANGED branch re-enters this function, so without a guard the
// chain recurses until the stack overflows (0xC00000FD, deterministic on the
// first real hub). A nested re-style carries no new state - the outer call is
// already applying the newest tokens - so it returns immediately. The flag is
// GUI-thread-only, like every other static in this file, and is restored by an
// RAII guard so an early return can never strand it set.
namespace {
struct HubRestyleGuard {
    bool& flag;
    bool previous;
    explicit HubRestyleGuard(bool& f) : flag(f), previous(f) { flag = true; }
    ~HubRestyleGuard() { flag = previous; }
    HubRestyleGuard(const HubRestyleGuard&) = delete;
    HubRestyleGuard& operator=(const HubRestyleGuard&) = delete;
};
} // namespace

void RestyleHub(HWND dlg, bool relayout) {
    if (g_restyling_hub) {
        return; // a WM_THEMECHANGED raised by our own re-style; outer owns it
    }
    const HubRestyleGuard guard(g_restyling_hub);
    const ui::ThemeTokens& t = ui::GetActiveTheme();
    HubHeaderFonts().Apply(dlg, t);
    ApplyHubChrome(dlg);
    if (relayout) {
        // The header font changes a header's extents; anything the measured
        // layout derives from a header must re-run AFTER the font swap (the
        // unit-2 handoff note). The dialog font itself is unchanged, so this
        // only matters for header-driven rows - cheap and always correct.
        ApplyHubMeasuredLayout(dlg);
    }
    ::RedrawWindow(dlg, nullptr, nullptr,
                   RDW_INVALIDATE | RDW_ERASE | RDW_FRAME | RDW_ALLCHILDREN |
                       RDW_UPDATENOW);
}

// 261129_0200 (Proposal B unit 3): the palette provider the chrome subclass
// stack reads at PAINT time is defined at emebalachat::ui::hubchrome scope in
// SECTION B below (this anonymous namespace cannot open it); the install/
// remove helpers here are its only hub-side callers.

// Installs/removes the chrome subclass stack over every chrome control (the
// tab strip, [확인]/[취소], the page push buttons, checks, radios and the two
// closed combos). Install count MUST equal remove count (the T2 parity gate).
int InstallHubChrome(HWND dlg) {
    int installed = 0;
    if (HWND tab = ::GetDlgItem(dlg, kIdTab)) {
        installed +=
            ui::hubchrome::InstallHubChromeControl(tab, kIdResetDefaults) ? 1
                                                                          : 0;
    }
    const WORD footer[] = {IDOK, IDCANCEL, kIdSupportEmebala};
    for (WORD id : footer) {
        if (HWND c = ::GetDlgItem(dlg, id)) {
            installed +=
                ui::hubchrome::InstallHubChromeControl(c, kIdResetDefaults,
                                                       kIdSupportEmebala)
                    ? 1
                    : 0;
        }
    }
    for (std::size_t i = 0; i < kHubPageControlCount; ++i) {
        if (HWND c = ::GetDlgItem(dlg, kHubPageControlIds[i])) {
            installed +=
                ui::hubchrome::InstallHubChromeControl(c, kIdResetDefaults)
                    ? 1
                    : 0;
        }
    }
    return installed;
}
int RemoveHubChrome(HWND dlg) {
    int removed = 0;
    if (HWND tab = ::GetDlgItem(dlg, kIdTab)) {
        removed += ui::hubchrome::RemoveHubChromeControl(tab) ? 1 : 0;
    }
    const WORD footer[] = {IDOK, IDCANCEL, kIdSupportEmebala};
    for (WORD id : footer) {
        if (HWND c = ::GetDlgItem(dlg, id)) {
            removed += ui::hubchrome::RemoveHubChromeControl(c) ? 1 : 0;
        }
    }
    for (std::size_t i = 0; i < kHubPageControlCount; ++i) {
        if (HWND c = ::GetDlgItem(dlg, kHubPageControlIds[i])) {
            removed += ui::hubchrome::RemoveHubChromeControl(c) ? 1 : 0;
        }
    }
    return removed;
}

void ApplyHubChrome(HWND dlg) {
    // 261129_0200 (Proposal B unit 5, spec §5.1-3): a system High Contrast
    // desktop owns EVERY colour decision on this dialog. The chrome subclasses
    // already hand their pixels back (each proc's first branch delegates), but
    // the DWM attributes and the DarkMode_Explorer tree are process/window
    // state that no paint path can undo - so the gate has to be HERE.
    // 261129_0200 fix-r1 (review C5): a LIVE toggle (the hub open while HC
    // turns on) must also UNDO the state applied earlier in the session -
    // revert the dark caption, the explorer tree and the Win11 caption/border
    // COLOURS (both fail-soft), so the switch lands on system colors end to
    // end instead of keeping a themed caption/tree/border under the HC
    // palette.
    // 261129_0200 fix-r2 (review R2-3): attrs 34/35 are the piece that made
    // the "system colors end to end" claim false - DWM keeps them across a
    // repaint and across SetWindowTheme(L""), so the reset is explicit.
    // Fail-soft by construction: the query answering "not active" keeps the
    // themed path, so a refused SPI_GETHIGHCONTRAST never blanks the chrome.
    if (ui::chrome::ShouldUseSystemHighContrastColors()) {
        ui::chrome::ApplyDarkCaption(dlg, false);
        ui::chrome::ResetWin11WindowChromeColors(dlg);
        ui::chrome::RevertDarkExplorerThemeTree(dlg);
        return;
    }
    const ui::ThemeTokens& t = ui::GetActiveTheme();
    HubDarkBrushes().SetColors(HubGdiColor(t.surface_card),
                               HubGdiColor(t.surface_elevated),
                               HubGdiColor(t.text_primary),
                               HubGdiColor(t.text_secondary));
    ui::chrome::ApplyDialogDarkChrome(dlg, HubGdiColor(t.surface_canvas),
                                      HubGdiColor(t.border_outer));
    // 261129_0200 (Proposal B unit 3): the per-theme DWM corner rides the
    // chrome style (Fluent ROUND=2 / Editorial ROUNDSMALL=3 / Monolith
    // DONOTROUND=1); fail-soft on Win10 per the shared gate.
    ui::chrome::ApplyWin11WindowChrome(dlg, HubGdiColor(t.surface_canvas),
                                       HubGdiColor(t.border_outer),
                                       t.chrome.dwm_corner_preference);
    // DarkMode_Explorer on the root AND every hwnd child (edits, combos, the
    // runtime tab strip) — the designer's "all children" rule.
    ui::chrome::ApplyDarkExplorerThemeTree(dlg);
}

// A control's rect in dialog-client pixels (empty when the control is gone).
RECT HubControlRect(HWND dlg, int id) {
    RECT rc{};
    if (HWND c = ::GetDlgItem(dlg, id)) {
        ::GetWindowRect(c, &rc);
        ::MapWindowPoints(HWND_DESKTOP, dlg, reinterpret_cast<POINT*>(&rc), 2);
    }
    return rc;
}

// 261129_0200 (Proposal B unit 2): the OWN WS_VISIBLE bit (GWL_STYLE), not
// IsWindowVisible. The headless suites drive a HIDDEN hub (AGENTS.md §10),
// where the ancestor-chain answer is always false; the S1/S2 paint guards and
// the visibility sweep need the control's OWN page state (the same bit
// spec §5.2 #1 pins).
bool HubOwnVisible(HWND hwnd) {
    return hwnd != nullptr &&
           (::GetWindowLongW(hwnd, GWL_STYLE) & WS_VISIBLE) != 0;
}

// DLU -> dialog-client px on one axis (MapDialogRect is the dialog-font-aware
// authority; the horizontal and vertical base units differ, hence the split).
int HubDluX(HWND dlg, int v) {
    RECT rc{0, 0, v, 0};
    ::MapDialogRect(dlg, &rc);
    return rc.right;
}
int HubDluY(HWND dlg, int v) {
    RECT rc{0, 0, 0, v};
    ::MapDialogRect(dlg, &rc);
    return rc.bottom;
}

// The live theme swatch rail: one miniature chip (canvas/card/elevated bands
// + an accent stripe) per theme radio, drawn by the DIALOG in its own paint.
// The radios stay native BS_AUTORADIOBUTTON; the chips are pure decoration
// (no UIA nodes), sitting in the gutter the narrowed radios freed.
void DrawThemeSwatchRail(HWND dlg, HDC dc) {
    // S1 (261129_0200 Proposal B unit 2): the guard coexists with the WM_PAINT
    // page dispatch - the chips live in the gutters BESIDE the theme radios,
    // so they may only paint while those radios' own page shows. Reading the
    // hidden radios' coords on another tab was exactly the S1 ghost.
    if (!HubOwnVisible(::GetDlgItem(dlg, kIdThemeFluent))) {
        return;
    }
    // 261129_0200 fix-r1 (review C6): the chip stopped painting at rc.right + 4
    // (which landed on the NEXT radio's glyph) and moved into the reserved
    // gutter.
    // 261129_0200 fix-r2 (review R2-4; p3 R3-1 restates the shipped
    // geometry): the gutter is OUTSIDE this control's client rect, not inside
    // it. The chip is painted by the PARENT while the radio is a separate
    // HWND, so a chip drawn inside rc was destroyed by any radio self-repaint
    // (focus rect, BM_SETCHECK, the subclass's own WS_ERASEBKGND card fill)
    // with nothing invalidating the parent to restore it. The apply shrinks
    // each radio by chip_w + gap (HubThemeRailChipGutter) so this painter can
    // draw the chip in the freed strip: chip.left == rc.right + gap and
    // chip.right == rc.right + gap + chip_w, i.e. strictly clear of every
    // child rect (the HubThemeRailChipRect formula; the selected-theme ring
    // inflates by min(gap, 2) and stays inside the remaining slack). The
    // caption is measured here with the SAME dialog font the planner
    // measures, and the fit check keeps painter and planner from drifting
    // apart.
    if (ui::chrome::ShouldUseSystemHighContrastColors()) {
        return; // themed decoration must not fight the HC palette (C5)
    }
    const ui::ThemeTokens& active = ui::GetActiveTheme();
    static const WORD kThemeRadioIds[3] = {kIdThemeFluent, kIdThemeEditorial,
                                           kIdThemeMonolith};
    RECT chip_dlu{0, 0, 16, 10};
    ::MapDialogRect(dlg, &chip_dlu);
    const int chip_w = chip_dlu.right - chip_dlu.left;
    const int chip_h = chip_dlu.bottom - chip_dlu.top;
    const UINT dpi = ui::WindowDpi(dlg);
    // The same metrics the planner feeds HubThemeRailLayoutFor.
    const int glyph_w = ui::ScaleDipsToPixels(20, dpi);
    const int gap = ui::ScaleDipsToPixels(4, dpi);
    HDC mdc = ::GetDC(dlg);
    for (int i = 0; i < 3; ++i) {
        const RECT rc = HubControlRect(dlg, kThemeRadioIds[i]);
        if (rc.right <= rc.left || rc.bottom <= rc.top) continue;
        // The caption extent in the radio's own (dialog) font.
        int caption_cx = 0;
        if (mdc != nullptr) {
            wchar_t caption[96] = {};
            ::GetWindowTextW(::GetDlgItem(dlg, kThemeRadioIds[i]), caption, 95);
            HGDIOBJ old_font = ::SelectObject(
                mdc, reinterpret_cast<HGDIOBJ>(::SendMessageW(
                         ::GetDlgItem(dlg, kThemeRadioIds[i]), WM_GETFONT, 0,
                         0)));
            SIZE sz{};
            if (caption[0] != L'\0' &&
                ::GetTextExtentPoint32W(
                    mdc, caption,
                    static_cast<int>(std::char_traits<wchar_t>::length(
                        caption)),
                    &sz) != FALSE) {
                caption_cx = static_cast<int>(sz.cx);
            }
            ::SelectObject(mdc, old_font);
        }
        // The chip lives in the strip the apply freed on this control's right
        // edge (one chip plus `gap`), so its left edge is `gap` clear of the
        // radio's right edge - never under the control, and never on the next
        // radio's glyph.
        // Guard: the applied rect must still hold glyph + caption, otherwise
        // the rail cell was clamped and the freed strip is not really there -
        // skip the chip rather than spill it onto the neighbour.
        if (rc.right - rc.left < glyph_w + caption_cx) {
            continue; // clamped cell: keep the caption, skip the decoration
        }
        RECT chip{rc.right + gap,
                  rc.top + ((rc.bottom - rc.top) - chip_h) / 2,
                  rc.right + gap + chip_w,
                  rc.top + ((rc.bottom - rc.top) + chip_h) / 2};
        const ui::ThemeTokens& tokens =
            ui::GetThemeTokens(static_cast<ui::ThemeId>(i));
        const int band = (chip.right - chip.left + 2) / 3;
        const UINT32 fill_colors[3] = {tokens.surface_canvas, tokens.surface_card,
                                       tokens.surface_elevated};
        for (int b = 0; b < 3; ++b) {
            RECT fill{chip.left + b * band, chip.top,
                      b == 2 ? chip.right : chip.left + (b + 1) * band,
                      chip.bottom};
            HBRUSH brush = ::CreateSolidBrush(HubGdiColor(fill_colors[b]));
            ::FillRect(dc, &fill, brush);
            ::DeleteObject(brush);
        }
        RECT stripe{chip.left, chip.bottom - 2, chip.right, chip.bottom};
        HBRUSH brush = ::CreateSolidBrush(HubGdiColor(tokens.accent_primary));
        ::FillRect(dc, &stripe, brush);
        ::DeleteObject(brush);
        if (::IsDlgButtonChecked(dlg, kThemeRadioIds[i]) == BST_CHECKED) {
            // The selected-theme ring inflates the chip by `ring_pad`, which
            // must stay inside the freed gap or it would print on the radio.
            const int ring_pad = gap > 2 ? 2 : gap;
            HPEN pen = ::CreatePen(PS_SOLID, 2, HubGdiColor(active.accent_primary));
            HGDIOBJ old_pen = ::SelectObject(dc, pen);
            HGDIOBJ old_brush = ::SelectObject(dc, ::GetStockObject(HOLLOW_BRUSH));
            ::RoundRect(dc, chip.left - ring_pad, chip.top - ring_pad,
                        chip.right + ring_pad, chip.bottom + ring_pad, 3, 3);
            ::SelectObject(dc, old_brush);
            ::SelectObject(dc, old_pen);
            ::DeleteObject(pen);
        }
    }
    if (mdc != nullptr) ::ReleaseDC(dlg, mdc);
}

// Color+shape chrome the native controls cannot express without owner draw:
// the capture ring (accent while waiting, danger after an invalid commit) and
// the danger-zone frame + separator around [기본값 리셋…]. All colors come
// from the LIVE theme tokens, so a theme preview recolors the chrome at once.
void DrawCaptureAndDangerChrome(HWND dlg, HDC dc, const HubDialogState* st) {
    const ui::ThemeTokens& tokens = ui::GetActiveTheme();
    if (st != nullptr && st->capture_slot >= 0) {
        RECT rc = HubControlRect(dlg, kHotkeyEditIds[st->capture_slot]);
        // The capture ring is General-page chrome: guard on the armed EDIT's
        // own page state (S1 rule), so a capture left armed can never ring a
        // hidden edit from another tab.
        if (rc.right > rc.left &&
            HubOwnVisible(::GetDlgItem(dlg, kHotkeyEditIds[st->capture_slot]))) {
            ::InflateRect(&rc, 2, 2);
            const UINT32 ring =
                st->capture_invalid ? tokens.danger_stroke : tokens.accent_primary;
            HPEN pen = ::CreatePen(PS_SOLID, 2, HubGdiColor(ring));
            HGDIOBJ old_pen = ::SelectObject(dc, pen);
            HGDIOBJ old_brush = ::SelectObject(dc, ::GetStockObject(HOLLOW_BRUSH));
            ::RoundRect(dc, rc.left, rc.top, rc.right, rc.bottom, 4, 4);
            ::SelectObject(dc, old_brush);
            ::SelectObject(dc, old_pen);
            ::DeleteObject(pen);
        }
    }
    // S2 (261129_0200): the danger zone is Advanced-page chrome - guard on
    // the reset button's own page state so the frame + separator can never
    // ghost onto tabs 0..2.
    if (!HubOwnVisible(::GetDlgItem(dlg, kIdResetDefaults))) {
        return;
    }
    RECT dz = HubControlRect(dlg, kIdResetDefaults);
    if (dz.right > dz.left) {
        ::InflateRect(&dz, kHubDangerFrameInflate, kHubDangerFrameInflate);
        HPEN pen = ::CreatePen(PS_SOLID, 1, HubGdiColor(tokens.danger_stroke));
        HGDIOBJ old_pen = ::SelectObject(dc, pen);
        HGDIOBJ old_brush = ::SelectObject(dc, ::GetStockObject(HOLLOW_BRUSH));
        ::RoundRect(dc, dz.left, dz.top, dz.right, dz.bottom, 4, 4);
        // The separator: position+shape coding above the danger zone, so color
        // is never the only signal (the designer's D1 double defense).
        // S2 fix (261129_0200): border_subtle is an ALPHA pair - GDI ignores
        // alpha, so the raw token was a pure #FFFFFF line on Fluent. Composite
        // it over the surface it sits on first (ui::BlendOver, theme.hpp's own
        // rule for GDI consumers).
        // 261203_0001 fix round 4 (R4-01): the drop rides the shared
        // kHubDangerSeparatorDrop, and the Advanced flow above reserves that
        // same reach (+1 px) under the scope sentence - the row the line needs
        // is no longer inside an opaque STATIC, which erased it (337 px
        // parent-only vs 2 px in the full composite).
        const COLORREF sep_color = HubGdiColor(ui::BlendOver(
            tokens.border_subtle, tokens.border_subtle_alpha,
            tokens.surface_card));
        const int sep_y = dz.top - kHubDangerSeparatorDrop;
        HPEN sep_pen = ::CreatePen(PS_SOLID, 1, sep_color);
        ::SelectObject(dc, sep_pen);
        ::MoveToEx(dc, dz.left, sep_y, nullptr);
        ::LineTo(dc, dz.right, sep_y);
        ::SelectObject(dc, old_brush);
        ::SelectObject(dc, old_pen);
        ::DeleteObject(sep_pen);
        ::DeleteObject(pen);
    }
}

// 261129_0200 (Proposal B unit 2): the parent-painted decoration surface,
// shared by WM_PAINT and WM_PRINTCLIENT so a headless WM_PRINT capture paints
// exactly what a shown window paints (the T1 ghost-pixel gate needs the ACTIVE
// page's chrome and NOTHING from the other pages). The page dispatch reads the
// hosts' own visibility; the draw functions carry their own control-level
// guards (the S1/S2 "guard coexistence" rule).
void PaintHubDecorations(HWND dlg, HDC dc, const HubDialogState* st) {
    // 261129_0200 fix-r1 (review C5): under a High Contrast desktop every
    // themed decoration (capture ring, danger frame, swatch rail) must stay
    // off the surface - the system palette owns those pixels end to end.
    if (ui::chrome::ShouldUseSystemHighContrastColors()) {
        return;
    }
    const HWND host_general = ::GetDlgItem(dlg, kIdPageHostGeneral);
    const HWND host_advanced = ::GetDlgItem(dlg, kIdPageHostAdvanced);
    if (HubOwnVisible(host_general)) {
        DrawThemeSwatchRail(dlg, dc); // + its own radio guard
    }
    if (HubOwnVisible(host_general) || HubOwnVisible(host_advanced)) {
        DrawCaptureAndDangerChrome(dlg, dc, st); // + its own edit/reset guards
    }
}

// 261203_0001 (hub paint persistence): the page host's OWN paint pass.
//
// WHY THIS EXISTS: the parent paints the swatch rail, the capture ring and the
// danger frame into the DIALOG's DC, but each host is an OPAQUE STATIC at the
// BOTTOM of the z-order, and USER paints the bottom-most child last. On a
// shown window the host's surface_card fill therefore lands ON TOP of every
// decoration the parent just drew in the page band. WS_CLIPSIBLINGS clips the
// host against its siblings' RECTANGLES only - the gutter pixels between them
// (where the chips live, by design: chip.left == radio.right + gap) and the
// ring/frame strips around the controls are not covered by any sibling, so
// they were erased. Captures stayed green because the test walk composites
// bottom-up (host first, parent decorations were never overpainted there).
//
// THE FIX: the host paints the card face AND the decorations in ONE DC pass,
// so no later fill can erase them, on every route that can produce them:
// first show, tab switch, theme click (RestyleHub's RDW_ALLCHILDREN) and both
// capture walks. The parent route is kept untouched - it still owns the
// non-host surfaces and every existing pin reads it.
//
// COORDINATES (the trap, measured 261203_0001 on a private desktop):
// PaintHubDecorations draws in DIALOG-CLIENT space, while the host DC's
// viewport origin depends on the route it arrived by:
//   * real WM_PAINT: GetViewportOrgEx answers (0,0) - the host's paint DC is
//     host-local (probe: org=(0,0), rcPaint=(0,0,400,300) for a 400x300 host).
//     A client-rect FillRect therefore paints the HOST and never the dialog
//     corner, and (0 - host_pos) is the translation to dialog space.
//   * the parent's WM_PRINT child walk: the DIALOG PROC has ALREADY set the
//     origin to the host's position in dialog-client space (the PRF_CHILDREN
//     arm above; probe: org=(40,30) for a host at dialog (40,30)), so
//     (org - host_pos) is (0,0) - already dialog space.
// Both routes therefore need exactly the same RELATIVE expression, which also
// preserves any transform a caller supplied. Pixel-verified: a decoration at
// dialog (200,150) drawn through this transform lands on that pixel on BOTH
// routes. Forcing the origin to -host_pos (the naive absolute form) would put
// it at twice the offset on the print route and one host-offset away on the
// paint route.
//
// High Contrast delegates EVERY message (erase included) so the system palette
// owns the host pixels end to end, matching the chrome stack's first branch.
// 261203_0001 R1-07: the WM_NCDESTROY self-removal runs ABOVE that branch -
// RemoveWindowSubclass is palette-neutral, so the subclass must not outlive
// its host on ANY desktop palette. The DefSubclassProc tail and the
// kHubPageHostSubclassId match key are unchanged.
LRESULT CALLBACK HubPageHostSubclass(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp,
                                     UINT_PTR /*uid*/, DWORD_PTR /*ref*/) {
    // 261203_0001 R1-07: self-removal FIRST, before the High Contrast
    // delegation. RemoveWindowSubclass is palette-neutral and must run on
    // every desktop palette: the old order sent WM_NCDESTROY straight to
    // DefSubclassProc on an HC system and skipped the removal, so the
    // lifecycle contract held only on the themed path. The id match key
    // (kHubPageHostSubclassId) and the DefSubclassProc tail are unchanged.
    if (msg == WM_NCDESTROY) {
        ::RemoveWindowSubclass(hwnd, HubPageHostSubclass,
                               kHubPageHostSubclassId);
        return ::DefSubclassProc(hwnd, msg, wp, lp);
    }
    if (ui::chrome::ShouldUseSystemHighContrastColors()) {
        return ::DefSubclassProc(hwnd, msg, wp, lp);
    }
    if (msg == WM_ERASEBKGND) {
        // Themed: the paint body below fills the WHOLE client rect, so the
        // classic STATIC erase would only flash the parent brush between the
        // two passes. Suppressed ONLY when that fill can actually happen -
        // a missing brush falls through to the native erase instead of
        // leaving the host unpainted (fail-soft, never a blank band).
        if (HubDarkBrushes().dlg != nullptr) return TRUE;
        return ::DefSubclassProc(hwnd, msg, wp, lp);
    }
    const bool is_paint = msg == WM_PAINT;
    if (!is_paint && msg != WM_PRINTCLIENT && msg != WM_PRINT) {
        return ::DefSubclassProc(hwnd, msg, wp, lp);
    }
    // WM_PRINT honours the caller's flags like the chrome subclasses do: the
    // face answers PRF_ERASEBKGND/PRF_CLIENT, the decorations are content and
    // need PRF_CLIENT (WM_PAINT / WM_PRINTCLIENT always mean "paint the
    // client", so they carry it implicitly).
    DWORD flags = 0;
    if (msg == WM_PRINT) {
        flags = static_cast<DWORD>(lp);
        if ((flags & (PRF_CLIENT | PRF_ERASEBKGND)) == 0) {
            return TRUE; // neither the face nor the content was requested
        }
    }
    PAINTSTRUCT ps{};
    bool began = false;
    HDC dc = reinterpret_cast<HDC>(wp);
    if (is_paint) {
        dc = ::BeginPaint(hwnd, &ps);
        began = true;
    }
    const bool want_decor =
        msg != WM_PRINT || (flags & PRF_CLIENT) != 0;
    if (dc != nullptr) {
        RECT client{};
        if (::GetClientRect(hwnd, &client) != FALSE) {
            // The SAME brush WM_CTLCOLORSTATIC hands the dialog and its labels,
            // so the host face can never drift from the card it sits on.
            HBRUSH face = HubDarkBrushes().dlg;
            if (face != nullptr) ::FillRect(dc, &client, face);
            // Fill FIRST, then translate: the face covers the host rect in the
            // caller's own space, the decorations below are dialog-relative.
            HWND dlg = want_decor ? ::GetParent(hwnd) : nullptr;
            if (dlg != nullptr) {
                const auto* st = reinterpret_cast<const HubDialogState*>(
                    ::GetWindowLongPtrW(dlg, GWLP_USERDATA));
                RECT host_rc{};
                ::GetWindowRect(hwnd, &host_rc);
                ::MapWindowPoints(HWND_DESKTOP, dlg,
                                  reinterpret_cast<POINT*>(&host_rc), 2);
                POINT org{};
                if (::GetViewportOrgEx(dc, &org) != FALSE) {
                    // RELATIVE (measured): the paint DC answers (0,0) for a
                    // host-local surface, the parent's WM_PRINT walk answers
                    // the host's dialog position - subtracting the host
                    // position yields dialog space from EITHER starting point
                    // and preserves a caller-supplied transform.
                    ::SetViewportOrgEx(dc, org.x - host_rc.left,
                                       org.y - host_rc.top, nullptr);
                    PaintHubDecorations(dlg, dc, st);
                    ::SetViewportOrgEx(dc, org.x, org.y, nullptr);
                }
                // Origin query failure is fail-soft: the face above still
                // landed, and the parent route still draws the decorations.
            }
        }
    }
    if (began) ::EndPaint(hwnd, &ps);
    return is_paint ? 0 : 1;
}

// 261203_0001 (hub paint persistence): the ACTIVE page host owns the
// decoration pixels now, so every path that changes them must repaint the host
// as well as the dialog. The parent InvalidateRect calls stay (the parent route
// still draws the non-host surfaces and the pre-show state); this adds the
// surface the user actually reads. Never invalidates a hidden host: a hidden
// window receives no WM_PAINT at all, so only the active host's surface can go
// stale - and PaintHubDecorations gates every draw on the hosts' OWN
// visibility (HubOwnVisible), so only the shown page's chrome ever renders.
// There is no activeness check in the paint body; those two facts are what
// make the single-host invalidation correct (261203_0001 R1-05: rationale
// reworded - the old text described a paint-side page gate that no code path
// implements). Repainting the three hidden hosts per keystroke would be pure
// waste.
void InvalidateHubDecorationHost(HWND dlg) {
    HWND tab = ::GetDlgItem(dlg, kIdTab);
    int active = tab != nullptr
                     ? static_cast<int>(::SendMessageW(tab, TCM_GETCURSEL, 0, 0))
                     : 0;
    if (active < 0 || active >= static_cast<int>(kHubPageHostCount)) {
        active = 0;
    }
    if (HWND host = ::GetDlgItem(dlg, kHubPageHostIds[active])) {
        ::InvalidateRect(host, nullptr, FALSE); // the paint body fills
    }
}

// One control onto its planned rect (runtime SetWindowPos - the template rows
// stay byte-identical, ADR-3).
void HubSetRect(HWND dlg, int id, const HubRect& r) {
    if (HWND c = ::GetDlgItem(dlg, id)) {
        ::SetWindowPos(c, nullptr, r.x, r.y, r.w, r.h,
                       SWP_NOZORDER | SWP_NOACTIVATE);
    }
}

// A measured caption pair onto its row (two columns while both captions fit,
// full-width stack otherwise - rows BELOW must be laid from the returned
// bottom). Returns the y just below the row.
int HubApplyPairRow(HWND dlg, int id_a, int id_b, int left_cx, int right_cx,
                    int top_y, const HubGeneralMetrics& m) {
    const int row_h = m.line_h + 2 * m.text_pad;
    const HubRowPairLayout row = HubRowPairLayoutFor(
        top_y, left_cx, right_cx, m.glyph_pad, m.page_left, m.col_x,
        m.page_right, row_h, m.row_gap);
    const HubRect ra{row.x0, row.y0, row.w0, row_h};
    const HubRect rb{row.x1, row.y1, row.w1, row_h};
    HubSetRect(dlg, id_a, ra);
    HubSetRect(dlg, id_b, rb);
    return row.bottom;
}

// 261129_0200 (Proposal B unit 2): the measured layout engine - the runtime
// half of the pure planners in the header. Measure once with the DIALOG's own
// font (the DS_SETFONT Segoe UI 9pt the template installs; the openai combo
// precedent), fill HubGeneralMetrics from MapDialogRect anchors +
// ScaleDipsToPixels paddings at the window's CURRENT DPI, plan through the
// pure functions, then SetWindowPos every row. Called from WM_INITDIALOG and
// WM_DPICHANGED - a DPI change re-measures with the rescaled font, so the
// 89-locale x 96/144-DPI gate describes what the window actually lays out.
void ApplyHubMeasuredLayout(HWND dlg) {
    const UINT dpi = ui::WindowDpi(dlg);
    HDC dc = ::GetDC(dlg);
    if (dc == nullptr) return;
    HFONT font = reinterpret_cast<HFONT>(::SendMessageW(dlg, WM_GETFONT, 0, 0));
    HGDIOBJ old_font = font ? ::SelectObject(dc, font) : nullptr;

    const auto measure_cx = [dc](const std::wstring& text) -> int {
        if (text.empty()) return 0;
        SIZE sz{};
        if (!::GetTextExtentPoint32W(dc, text.c_str(),
                                     static_cast<int>(text.size()), &sz)) {
            return 0;
        }
        return static_cast<int>(sz.cx);
    };
    TEXTMETRICW tm = {};
    ::GetTextMetricsW(dc, &tm);
    const int line_h = tm.tmHeight + tm.tmExternalLeading;

    // 261129_0200 fix-r1 (review C8, F-05): the section headers paint in the
    // themed header font, whose extent can exceed the DIALOG font's line
    // height. Measure the header font's own line height (when RestyleHub has
    // created it) so the header controls are sized for the font they
    // actually render in - the first init pass runs before the font exists
    // and falls back to the dialog metric; RestyleHub's relayout re-run then
    // applies the real one.
    int header_line_h = line_h;
    if (HFONT header_font = HubHeaderFonts().get()) {
        HGDIOBJ old_header = ::SelectObject(dc, header_font);
        TEXTMETRICW htm{};
        if (::GetTextMetricsW(dc, &htm)) {
            const int h = htm.tmHeight + htm.tmExternalLeading;
            if (h > header_line_h) header_line_h = h;
        }
        ::SelectObject(dc, old_header);
    }

    // 261129_0200 debug-fix (blind-qa '디자인 테마' clip, LIVE bug): the
    // header STRINGS render in the header font too, so a header's WIDTH must
    // be measured with that font - the dialog-font measure under-sizes the
    // row (Korean '디자인 테마': 63px dialog font vs 75px header font in a
    // 67px row -> STATIC clips the tail on a SHOWN window). First init pass
    // runs before RestyleHub creates the header font (nullptr -> the dialog
    // font, the old behavior); RestyleHub's relayout re-run then applies the
    // real one - the same two-pass contract as header_line_h above.
    const HFONT header_font_for_width = HubHeaderFonts().get();
    const auto measure_cx_font = [dc](const std::wstring& text,
                                      HFONT f) -> int {
        if (text.empty() || f == nullptr) return 0;
        HGDIOBJ prev = ::SelectObject(dc, f);
        SIZE sz{};
        const bool ok = ::GetTextExtentPoint32W(
                            dc, text.c_str(), static_cast<int>(text.size()),
                            &sz) != 0;
        ::SelectObject(dc, prev);
        return ok ? static_cast<int>(sz.cx) : 0;
    };

    HubGeneralMetrics m;
    m.top = HubDluY(dlg, 38);
    m.page_left = HubDluX(dlg, 8);
    m.col_x = HubDluX(dlg, 212);
    m.page_right = HubDluX(dlg, 412);
    m.page_bottom = HubDluY(dlg, 284);
    m.rail_x = HubDluX(dlg, 92);
    m.hotkey_edit_x = HubDluX(dlg, 132);
    m.line_h = line_h;
    m.edit_h = HubDluY(dlg, 13);
    m.toggle_cx[0] = measure_cx(I18n::Get(StringId::MenuAutoSend));
    m.toggle_cx[1] = measure_cx(I18n::Get(StringId::MenuBackTranslation));
    m.toggle_cx[2] = measure_cx(I18n::Get(StringId::SettingsLocalContext));
    m.toggle_cx[3] = measure_cx(I18n::Get(StringId::MenuSoundFeedback));
    m.toggle_cx[4] = measure_cx(I18n::Get(StringId::MenuShowBadge));
    m.toggle_cx[5] = measure_cx(I18n::Get(StringId::MenuStartWithWindows));
    m.toggle_cx[6] = measure_cx(I18n::Get(StringId::SettingsDragToTranslate));
    m.lang_label_cx = measure_cx(I18n::Get(StringId::MenuUiLanguage));
    m.lang_value_cx = measure_cx(I18n::Get(StringId::MenuUiLanguageAuto));
    m.lang_button_cx = measure_cx(I18n::Get(StringId::MenuSearchLangs));
    m.theme_label_cx =
        measure_cx_font(I18n::Get(StringId::MenuUiTheme),
                        header_font_for_width != nullptr ? header_font_for_width
                                                         : font);
    m.theme_cx[0] = measure_cx(I18n::Get(StringId::ThemeFluent));
    m.theme_cx[1] = measure_cx(I18n::Get(StringId::ThemeEditorial));
    m.theme_cx[2] = measure_cx(I18n::Get(StringId::ThemeMonolith));
    m.hotkey_label_cx[0] = measure_cx(I18n::Get(StringId::SettingsHotkeyToggle));
    m.hotkey_label_cx[1] = measure_cx(I18n::Get(StringId::SettingsHotkeyLang));
    m.hotkey_label_cx[2] = measure_cx(I18n::Get(StringId::SettingsHotkeyMode));
    m.hotkey_label_cx[3] =
        measure_cx(I18n::Get(StringId::SettingsHotkeySelection));
    // The inline-verdict column sizes for the WIDEST verdict string (the
    // capture prompt lives in the EDIT; only verdicts render in the STATICs).
    {
        const int invalid_cx =
            measure_cx(I18n::Get(StringId::SettingsHotkeyCaptureInvalid));
        const int success_cx =
            measure_cx(I18n::Get(StringId::SettingsHotkeyCaptureSuccess));
        m.verdict_cx = invalid_cx > success_cx ? invalid_cx : success_cx;
    }
    m.cheat_cx = measure_cx(I18n::Get(StringId::MenuCheatSheet));
    m.glyph_pad = ui::ScaleDipsToPixels(20, dpi);
    m.text_pad = ui::ScaleDipsToPixels(4, dpi);
    m.gap = ui::ScaleDipsToPixels(4, dpi);
    m.row_gap = ui::ScaleDipsToPixels(2, dpi);
    m.group_gap = ui::ScaleDipsToPixels(8, dpi);
    m.section_gap = ui::ScaleDipsToPixels(8, dpi);
    m.chip_w = HubDluX(dlg, 16); // DrawThemeSwatchRail's chip metric
    m.rail_glyph_w = ui::ScaleDipsToPixels(20, dpi);
    m.hotkey_edit_min_w = HubDluX(dlg, 120);

    // ---- General page: the full measured flow (S3 / S8 / S10) -------------
    const HubGeneralPageLayout g = HubGeneralPageLayoutFor(m);
    static const WORD kToggleIds[7] = {
        kIdAutoSend, kIdBackTranslation, kIdLocalContext, kIdSound, kIdBadge,
        kIdStartWithWindows, kIdDragToTranslate};
    // 261129_0200 fix-r1 (review C3): apply the band planner's PER-CELL x/w.
    // The old loop parked every toggle at page_left at the FULL page width,
    // so in the two-column plan the later-created sibling of each pair
    // exactly covered the earlier one (one control of every pair unreachable
    // by mouse). The band layout is the same function the pure gate sweeps.
    const int toggle_button_h = m.line_h + 2 * m.text_pad;
    const HubToggleBandLayout toggle_bands = HubToggleBandLayoutFor(
        m.toggle_cx, m.glyph_pad, m.page_left, m.col_x, m.page_right, m.top,
        toggle_button_h, m.row_gap, m.group_gap, 0);
    for (int i = 0; i < 7; ++i) {
        if (HWND c = ::GetDlgItem(dlg, kToggleIds[i])) {
            ::SetWindowPos(c, nullptr, toggle_bands.x[i], toggle_bands.y[i],
                           toggle_bands.w[i], toggle_button_h,
                           SWP_NOZORDER | SWP_NOACTIVATE);
        }
    }
    HubSetRect(dlg, kIdUiLanguageLabel, g.lang_label);
    HubSetRect(dlg, kIdUiLanguageValue, g.lang_value);
    HubSetRect(dlg, kIdUiLanguageSearch, g.lang_button);
    // The section headers render in the themed header font (F-05): give them
    // the header line height even where the flow's rows stay dialog-spaced.
    {
        HubRect theme_label = g.theme_label;
        theme_label.h = header_line_h;
        HubSetRect(dlg, kIdUiThemeLabel, theme_label);
    }
    static const WORD kThemeRadioIds[3] = {kIdThemeFluent, kIdThemeEditorial,
                                           kIdThemeMonolith};
    for (int i = 0; i < 3; ++i) {
        HubSetRect(dlg, kThemeRadioIds[i], g.theme_radios[i]);
    }
    {
        HubRect hotkey_header = g.hotkey_header;
        hotkey_header.h = header_line_h;
        HubSetRect(dlg, kIdHotkeyHeader, hotkey_header);
    }
    // The headers on the other pages keep their template positions; only
    // their HEIGHT follows the header font so the enlarged type never clips.
    for (WORD header_id : {kIdWarmupLabel, kIdActiveEngineLabel,
                           kIdUserLangHeader, kIdSamplingSection}) {
        if (HWND c = ::GetDlgItem(dlg, header_id)) {
            RECT rc{};
            ::GetWindowRect(c, &rc);
            ::MapWindowPoints(HWND_DESKTOP, dlg, reinterpret_cast<POINT*>(&rc),
                              2);
            ::SetWindowPos(c, nullptr, rc.left, rc.top, rc.right - rc.left,
                           header_line_h, SWP_NOZORDER | SWP_NOACTIVATE);
        }
    }
    static const WORD kHotkeyLabelIds[4] = {kIdHotkeyToggleLabel,
                                            kIdHotkeyLangLabel,
                                            kIdHotkeyModeLabel,
                                            kIdHotkeySelectionLabel};
    for (int i = 0; i < 4; ++i) {
        HubSetRect(dlg, kHotkeyLabelIds[i], g.hotkey_labels[i]);
        HubSetRect(dlg, kHotkeyEditIds[i], g.hotkey_edits[i]);
        HubSetRect(dlg, kHotkeyMsgIds[i], g.hotkey_msgs[i]);
    }
    HubSetRect(dlg, kIdCheatSheet, g.cheat_button);

    const int row_h = m.line_h + 2 * m.text_pad;

    // ---- Engines page: measured combo widths + compacted action rows (S6/S10)
    {
        const int warmup_onuse = measure_cx(I18n::Get(StringId::LoadModeOnUse));
        const int warmup_pre = measure_cx(I18n::Get(StringId::LoadModeWarmup));
        const int warmup_cx = warmup_onuse > warmup_pre ? warmup_onuse : warmup_pre;
        const BuiltinModelIdentity local_id =
            g_live != nullptr ? g_live->runtime.local_model_identity
                              : BuiltinModelIdentity{};
        const int local_base_cx = measure_cx(I18n::Get(StringId::MenuEngineLocal));
        const int local_fmt_cx = measure_cx(emebalachat::FormatLocalEngineMenuLabel(
            I18n::Get(StringId::MenuEngineLocal), local_id));
        const int engine_labels_cx[5] = {
            measure_cx(I18n::Get(StringId::LanguageSearchAutoChip)),
            local_base_cx > local_fmt_cx ? local_base_cx : local_fmt_cx,
            measure_cx(I18n::Get(StringId::MenuEngineGoogle)),
            measure_cx(I18n::Get(StringId::MenuEngineOpenAi)),
            measure_cx(I18n::Get(StringId::MenuEngineUserGguf))};
        int engine_cx = 0;
        for (int i = 0; i < 5; ++i) {
            if (engine_labels_cx[i] > engine_cx) engine_cx = engine_labels_cx[i];
        }
        const int combo_warm = HubFitWidthFor(warmup_cx, m.glyph_pad,
                                              HubDluX(dlg, 240),
                                              m.page_right - m.page_left);
        const int combo_engine = HubFitWidthFor(engine_cx, m.glyph_pad,
                                                HubDluX(dlg, 240),
                                                m.page_right - m.page_left);
        // The two combos keep their template rows (the label/combo/desc stack
        // is already compact after the 261128 gap fix); widths are measured so
        // the S10 combo clipping is gone, and the OPENED list gets the same
        // measured width (the openai dropped-width precedent).
        if (HWND combo = ::GetDlgItem(dlg, kIdWarmupCombo)) {
            RECT rc{};
            ::GetWindowRect(combo, &rc);
            ::SetWindowPos(combo, nullptr, m.page_left, HubDluY(dlg, 52),
                           combo_warm, rc.bottom - rc.top,
                           SWP_NOZORDER | SWP_NOACTIVATE);
            ::SendMessageW(combo, CB_SETDROPPEDWIDTH,
                           static_cast<WPARAM>(combo_warm), 0);
        }
        if (HWND combo = ::GetDlgItem(dlg, kIdActiveEngineCombo)) {
            RECT rc{};
            ::GetWindowRect(combo, &rc);
            ::SetWindowPos(combo, nullptr, m.page_left, HubDluY(dlg, 110),
                           combo_engine, rc.bottom - rc.top,
                           SWP_NOZORDER | SWP_NOACTIVATE);
            ::SendMessageW(combo, CB_SETDROPPEDWIDTH,
                           static_cast<WPARAM>(combo_engine), 0);
        }
        // The four actions + the declared summary flow from the cloud switch:
        // measured pair rows (stacking pushes the rows below), then the
        // summary directly under them (the S6 dead-air reduction).
        const int openai_cx =
            measure_cx(I18n::Get(StringId::OpenAiSettingsAction));
        const int gguf_cx = measure_cx(I18n::Get(StringId::MenuManageGgufModels));
        // 261129_0200 (Proposal B unit 4): measure the caption the BUTTON renders,
        // which for these three actions carries an action ellipsis appended at
        // the template (the source strings stay unellipsized: ModelDlCaption is
        // also a dialog title, UserLangAddTitle also the add dialog's title).
        const int dl_cx = measure_cx(I18n::Get(StringId::ModelDlCaption) + L"\u2026");
        const int reset_decl_cx =
            measure_cx(I18n::Get(StringId::ResetDeclaredLanguages));
        int y = HubDluY(dlg, 176);
        y = HubApplyPairRow(dlg, kIdOpenAi, kIdGgufManager, openai_cx, gguf_cx,
                            y, m) +
            m.row_gap;
        y = HubApplyPairRow(dlg, kIdModelDownload, kIdResetDeclared, dl_cx,
                            reset_decl_cx, y, m) +
            m.section_gap;
        if (HWND summary = ::GetDlgItem(dlg, kIdDeclaredSummary)) {
            ::SetWindowPos(summary, nullptr, m.page_left, y,
                           m.page_right - m.page_left, m.line_h,
                           SWP_NOZORDER | SWP_NOACTIVATE);
        }
    }

    // ---- Languages page: explicit Source/Target rows (261209_0001) --------
    {
        // 261209_0001 review fix L-05: measure the actual rendered group text,
        // not the Source role label that shares the same row.
        const auto group_caption_cx = [&](WORD id) {
            HWND heading = ::GetDlgItem(dlg, id);
            if (heading == nullptr) return 0;
            const int length = ::GetWindowTextLengthW(heading);
            std::wstring caption(static_cast<std::size_t>(length) + 1, L'\0');
            if (length > 0) {
                ::GetWindowTextW(heading, caption.data(), length + 1);
                caption.resize(static_cast<std::size_t>(length));
            }
            return measure_cx(caption);
        };
        const int label_cx[4] = {group_caption_cx(kIdTypingPairLabel),
                                 measure_cx(I18n::Get(StringId::MenuTargetLang)),
                                 group_caption_cx(kIdDragPairLabel),
                                 measure_cx(I18n::Get(StringId::MenuTargetLang))};
        const int source_btn_cx = measure_cx(I18n::Get(StringId::MenuSourceLang) + L"\u2026");
        const int target_btn_cx = measure_cx(I18n::Get(StringId::MenuTargetLang) + L"\u2026");
        const int button_cx[4] = {source_btn_cx, target_btn_cx,
                                  source_btn_cx, target_btn_cx};
        const int add_cx = measure_cx(I18n::Get(StringId::UserLangAddTitle) + L"\u2026");
        const int manage_cx = measure_cx(I18n::Get(StringId::SettingsUserLangManage));
        const int user_button_cx[2] = {add_cx, manage_cx};
        const HubLanguagePairPageLayout plan = HubLanguagePairPageLayoutFor(
            m.page_left, m.page_right, m.page_bottom, HubDluY(dlg, 38),
            label_cx, button_cx, user_button_cx, m.text_pad, m.gap, row_h,
            m.line_h, header_line_h, m.section_gap);
        const WORD value_ids[4] = {kIdTypingPairValue, kIdTypingTargetValue,
                                   kIdDragPairValue, kIdDragTargetValue};
        const WORD button_ids[4] = {kIdTypingPairChange, kIdTypingTargetChange,
                                    kIdDragPairChange, kIdDragTargetChange};
        for (int i = 0; i < 4; ++i) {
            HubSetRect(dlg, value_ids[i], plan.rows[i].value);
            HubSetRect(dlg, button_ids[i], plan.rows[i].button);
        }
        // 261209_0001 review fix L-05: group headings use their rendered
        // caption's measured width and full row height.
        HubSetRect(dlg, kIdTypingPairLabel, plan.rows[0].label);
        HubSetRect(dlg, kIdDragPairLabel, plan.rows[2].label);
        HubSetRect(dlg, kIdUserLangHeader, plan.user_header);
        HubSetRect(dlg, kIdUserLangSummary, plan.user_summary);
        HubSetRect(dlg, kIdUserLangAdd,
                   HubRect{plan.user_actions.x0, plan.user_actions.y0,
                           plan.user_actions.w0,
                           plan.user_actions.bottom - plan.user_actions.y0});
        HubSetRect(dlg, kIdUserLangManage,
                   HubRect{plan.user_actions.x1, plan.user_actions.y1,
                           plan.user_actions.w1,
                           plan.user_actions.bottom - plan.user_actions.y1});
        if (!plan.fits) {
            DIAG_F("UI/SettingsHub/017: Languages page exceeds measured bounds\n");
        }
    }

    // ---- Advanced page: the action rows only (S6 measured widths) ----------
    {
        const int folder_cx = measure_cx(I18n::Get(StringId::OpenConfigFolder));
        const int update_cx = measure_cx(I18n::Get(StringId::UpdateCheck));
        const int reset_cx = measure_cx(I18n::Get(StringId::AboutResetButton));
        int y = HubDluY(dlg, 200);
        y = HubApplyPairRow(dlg, kIdOpenConfigFolder, kIdCheckUpdates, folder_cx,
                            update_cx, y, m) +
            m.row_gap;
        if (HWND prompt = ::GetDlgItem(dlg, kIdSystemPromptEditor)) {
            ::SetWindowPos(prompt, nullptr, m.page_left, y,
                           m.page_right - m.page_left, row_h,
                           SWP_NOZORDER | SWP_NOACTIVATE);
        }
        y += row_h + m.row_gap;
        if (HWND status = ::GetDlgItem(dlg, kIdSystemPromptStatus)) {
            ::SetWindowPos(status, nullptr, m.page_left, y,
                           m.page_right - m.page_left, m.line_h,
                           SWP_NOZORDER | SWP_NOACTIVATE);
        }
        y += m.line_h + m.row_gap;
        // The scope sentence + the danger-zone button flow under the pair
        // (stacking above must never collide with them).
        if (HWND scope = ::GetDlgItem(dlg, kIdResetScopeLabel)) {
            ::SetWindowPos(scope, nullptr, m.page_left, y,
                           m.page_right - m.page_left, 2 * m.line_h,
                           SWP_NOZORDER | SWP_NOACTIVATE);
        }
        // 261203_0001 fix round 4 (R4-01): reserve the danger chrome's own
        // reach below the sentence instead of one bare flow gap. With only
        // m.gap the separator row (button.top - 5) fell INSIDE the label rect,
        // and the opaque STATIC erased it on every full repaint (measured:
        // 337 px parent-only vs 2 px in the full composite). The clearance
        // keeps that row clear of the label on every theme and DPI.
        y += 2 * m.line_h + HubDangerZoneClearancePx(m.gap);
        if (HWND reset = ::GetDlgItem(dlg, kIdResetDefaults)) {
            const int w = HubFitWidthFor(reset_cx, m.text_pad, HubDluX(dlg, 190),
                                         (m.page_right - m.page_left) / 2);
            ::SetWindowPos(reset, nullptr, m.page_left, y, w, row_h,
                           SWP_NOZORDER | SWP_NOACTIVATE);
        }
    }

    // 261129_0200 debug-fix (blind-qa '디자인 테마' clip): the section headers
    // render in their OWN font (RestyleHub's header font); a template-width or
    // planner-width header whose own-font extent exceeds its rect clips its
    // tail on a SHOWN window (STATIC clips at the client rect). Widen any
    // header that overflows. kIdUiThemeLabel is already planner-sized from
    // the header-font measure above (this pass then agrees with it, and only
    // a font/planner drift would move it further); the template-positioned
    // headers (warmup/active-engine/user-languages/sampling) only had their
    // HEIGHT header-adjusted before this fix, so they are the real
    // beneficiaries.
    for (WORD header_id : kHubHeaderIds) {
        HWND header = ::GetDlgItem(dlg, header_id);
        if (header == nullptr) continue;
        wchar_t text[128] = {};
        ::GetWindowTextW(header, text, 127);
        if (text[0] == L'\0') continue;
        const HFONT f =
            reinterpret_cast<HFONT>(::SendMessageW(header, WM_GETFONT, 0, 0));
        const int need_cx = measure_cx_font(text, f) + m.text_pad;
        RECT rc{};
        ::GetWindowRect(header, &rc);
        ::MapWindowPoints(HWND_DESKTOP, dlg, reinterpret_cast<POINT*>(&rc), 2);
        if (need_cx > rc.right - rc.left) {
            ::SetWindowPos(header, nullptr, rc.left, rc.top, need_cx,
                           rc.bottom - rc.top, SWP_NOZORDER | SWP_NOACTIVATE);
        }
    }

    if (old_font) ::SelectObject(dc, old_font);
    ::ReleaseDC(dlg, dc);
}

void OpenConfigFolder(HWND dlg) {
    const std::filesystem::path config_path = AppConfig::GetDefaultConfigPath();
    const std::filesystem::path folder = config_path.parent_path();
    if (folder.empty()) {
        DIAG_F("UI/SettingsHub/003: config folder unresolved\n");
        return;
    }
    // "explore" is the briefed verb; older shells can refuse it on some
    // paths, so "open" is the fallback (both end in Explorer).
    HINSTANCE rc = ::ShellExecuteW(dlg, L"explore", folder.c_str(), nullptr,
                                   nullptr, SW_SHOWNORMAL);
    if (reinterpret_cast<INT_PTR>(rc) <= 32) {
        rc = ::ShellExecuteW(dlg, L"open", folder.c_str(), nullptr, nullptr,
                             SW_SHOWNORMAL);
    }
    if (reinterpret_cast<INT_PTR>(rc) <= 32) {
        DIAG_F("UI/SettingsHub/004: ShellExecuteW failed (code %lld)\n",
               static_cast<long long>(reinterpret_cast<INT_PTR>(rc)));
    }
}

// 261205_0002 (designer heart-links): the footer heart/support button
// (kIdSupportEmebala, left of [확인]/IDOK). Opens the CEO-requested support
// page through the same validated ShellExecuteW external-link primitive the
// About window links use (AboutWindow::OpenLink) — no new dependency, no
// network client. The URL is universal factual data, never translated; the
// visible caption (StringId::SupportEmebalaLink) discloses Gumroad at the
// affordance and carries no 'donation' wording.
// Fix round 1 R1-20: the URL is the SHARED ui::kSupportLinkUrl
// (support_link.hpp) — the About card's heart pill consumes the same
// constant, so a future URL change cannot drift between the two surfaces.
void OpenHubSupportLink(HWND dlg) {
    HINSTANCE rc =
        ::ShellExecuteW(dlg, L"open", ui::kSupportLinkUrl, nullptr, nullptr,
                        SW_SHOWNORMAL);
    if (reinterpret_cast<INT_PTR>(rc) <= 32) {
        DIAG_F("UI/SettingsHub/014: ShellExecuteW failed (code %lld) for %ls\n",
               static_cast<long long>(reinterpret_cast<INT_PTR>(rc)),
               ui::kSupportLinkUrl);
    }
}

// [확인]: fold, apply through the locked verbs / atomics, hand the two
// no-locked-verb fields (drag / cloud fallback) to the caller, persist,
// report. Stays open (with the focus on the first offending edit) when the
// fold refused.
void ApplyAndClose(HWND dlg, HubDialogState* st) {
    if (st->config == nullptr) {
        ::DestroyWindow(dlg);
        return;
    }
    const HubDraft edited = ReadDraftFromControls(dlg, st->seed);
    const HubApplyPlan plan = FoldHubDraft(edited, st->seed);
    if (!plan.ok) {
        DIAG_F("UI/SettingsHub/005: apply refused; unparsable field(s) remain\n");
        FocusFirstInvalid(dlg, plan.errors);
        ::MessageBeep(MB_ICONWARNING);
        return; // never destroy: the user fixes the field
    }

    // 261128_0001 fix-r1 (R1-08 / R1-22 N4): the sampling-policy sync runs
    // BEFORE any write, so a failure applies NOTHING and [취소] still means
    // discard. The failure is surfaced honestly in kIdSamplingStatus
    // (SettingsSamplingSyncFailed, sticky until a sync succeeds) with NO
    // modal - a MessageBoxW here would nest a modal pump inside the modeless
    // hub's handler (the exact trap the startup comment warns about) - and
    // the dialog stays open so [확인] can retry. A successful sync restores
    // the engine-applicability text and the apply proceeds. Shape-only DIAG
    // (status code, never values).
    // 261128_0001 fix round 2 (R2-01): the row alone is not a surface while
    // another page is showing, so RevealAndFocus switches the strip to
    // Advanced and focuses the error text before returning.
    {
        engine_client_policy_sync::SamplingSyncInput sync_in;
        sync_in.temperature = plan.extra.temperature;
        sync_in.top_p = plan.extra.top_p;
        sync_in.top_k = plan.extra.top_k;
        sync_in.rep_pen = plan.extra.repetition_penalty;
        const engine_client_policy_sync::SyncResult sync_out =
            engine_client_policy_sync::SyncChatSamplingToDefaultStore(sync_in);
        if (sync_out.status != engine_client_policy_sync::SyncStatus::Ok &&
            sync_out.status != engine_client_policy_sync::SyncStatus::Created) {
            g_sampling_sync_failed = true;
            g_config_save_failed = false; // the newer refusal wins the row
            SyncSamplingStatus(dlg);
            RevealAndFocus(dlg, kIdSamplingStatus);
            DIAG_F("UI/SettingsHub/012: sampling policy sync status=%d (nothing applied)\n",
                   static_cast<int>(sync_out.status));
            return; // stays open: [확인] retries, [취소] discards
        }
        g_sampling_sync_failed = false;
        SyncSamplingStatus(dlg); // success restores the applicability text
    }

    // 261128_0001 fix round 2 (R2-05): the two diagnostic switches become
    // RUNTIME state here, before the first log line of this apply and before
    // any callback below can translate / persist / reinstall anything. The
    // values are exactly the visible draft pair (HubDiagGatesAfterApply is the
    // pinned ladder: content stays subordinate to the master switch, enabling
    // still goes through SetEnabled's own lazy-open gate, so nothing here
    // bypasses an existing gate). A WITHDRAWN content consent therefore takes
    // effect in-session instead of at the next restart: every PII call site
    // branches on diag::ContentLoggingEnabled(), and revoking it must not keep
    // recording typed text for the rest of the run. Both writes are
    // idempotent atomic stores, so an untouched draft is a no-op.
    // R2-15 (fix round 3) / R2-16 (privacy close) / R5-03 (final close): the
    // pair captured HERE (the live pre-push values; after an R2-16 failed save
    // and a hub reopen these are also exactly what the two checkboxes were
    // SEEDED from, because MakeHubDraft reads the same runtime gates) is the
    // reference a failed save at the bottom compares against. R2-16 pins that a
    // failed save NEVER restores it into the runtime: the pushed draft pair
    // stays live because it matches the visible checkboxes and a withdrawn
    // consent must fail CLOSED; only the config-field copy is reverted (to the
    // persisted pair the file still carries), so memory and disk agree for the
    // restart while the runtime stays coherent with the UI.
    const HubDiagRuntimeGates gates_before_push{diag::IsEnabled(),
                                                diag::ContentLoggingEnabled()};
    const bool cfg_diag_enabled_before = st->config->diag_log_enabled;
    const bool cfg_diag_content_before = st->config->diag_log_content;
    {
        const HubDiagRuntimeGates gates = HubDiagGatesAfterApply(
            plan.diag_log_enabled, plan.diag_log_content);
        diag::SetContentLogging(gates.content_logging);
        diag::SetEnabled(gates.file_sink);
    }

    HubApplyResult result;
    result.any_change = plan.any_change;

    // Locked verb 1: the "engine_host" block (BUG-08 write surface).
    EngineHostConfig engine_host = st->config->GetEngineHostConfig();
    if (engine_host.warmup != plan.warmup) {
        engine_host.warmup = plan.warmup;
        st->config->SetEngineHostConfig(engine_host);
        result.engine_host_changed = true;
    }

    // Locked verb 2: the UI theme.
    const std::string seed_theme = AppConfig::NormalizeUiTheme(st->seed.ui_theme);
    if (plan.ui_theme != seed_theme) {
        st->config->SetUiTheme(plan.ui_theme);
        result.theme_changed = true;
    }

    // Atomic toggles: the tray's own GUI-thread flip idiom (on_toggle_sound /
    // on_toggle_back_translate), so hook / worker readers stay race-free.
    st->config->auto_send.store(plan.auto_send, std::memory_order_relaxed);
    st->config->back_translation_enabled.store(plan.back_translation,
                                               std::memory_order_relaxed);
    st->config->sound_enabled.store(plan.sound, std::memory_order_relaxed);

    // 261123_0001 ctx-pilot: local_context_enabled is a mutex-backed field, not
    // one of the atomics above, so it writes through its own locked verb: an
    // off-thread SaveToFile serialises it under mutex_, and a plain assignment
    // here would be the BUG-08 interleave this file's contract forbids.
    st->config->SetLocalContextEnabled(plan.local_context);

    // The diagnostics switches persist through the locked verbs (V10F-R1 F-02:
    // the BUG-08 class — an off-thread SaveToFile serialises these fields under
    // mutex_, so a plain GUI-thread write can interleave with that iteration).
    // 261128_0001 fix round 2 (R2-05): the same pair was already pushed into the
    // RUNTIME logger above the writes (diag::SetContentLogging / SetEnabled), so
    // an in-session apply takes effect immediately; the persisted values are what
    // a restart re-applies from main.cpp.
    st->config->SetDiagLogEnabled(plan.diag_log_enabled);
    st->config->SetDiagLogContent(plan.diag_log_content);

    // The remaining extra fields (drag / cloud fallback): applied by the caller
    // (see the header contract). The hotkey / sampling fields travel in the same
    // struct but the caller applies them through the locked config verbs
    // (V10F-R1 F-02).
    if (st->actions.apply_extra) {
        st->actions.apply_extra(plan.extra);
    }

    // Runtime-only surfaces.
    if (st->actions.set_badge_visible &&
        edited.badge_visible != st->seed.badge_visible) {
        st->actions.set_badge_visible(edited.badge_visible);
    }
    if (edited.start_with_windows != st->seed.start_with_windows) {
        // The registry Run key (the tray's ID_TRAY_START_WITH_WINDOWS path).
        I18n::SetStartWithWindows(edited.start_with_windows);
    }

    // 261128_0001 fix round 3 (R2-15) revised by R2-16 (privacy close): the
    // single save's verdict is HONORED for the diagnostic consent pair. A
    // failed persist left the on-disk config carrying the PRE-apply pair while
    // the R2-05 push made the DRAFT pair live. R2-16 pins the direction of the
    // in-session fix: the RUNTIME keeps the pushed draft pair, because it is
    // exactly what the two checkboxes (which deliberately keep the draft, see
    // below) visibly show — restoring the pre-push pair would flip content
    // logging back ON against a visibly UNCHECKED withdrawal box. Consent
    // fails CLOSED. Only the config MEMORY fields revert, through the locked
    // verbs, to the pre-apply pair that still matches the surviving on-disk
    // document: a restart re-applies exactly the file. What [취소] after the
    // refusal discards is the PENDING DRAFT (the checkbox values and the
    // reverted config fields) - NOT every store this apply touched: the theme,
    // engine-host, hotkey and sampling writes, the runtime atomics and the
    // registry Run key landed BEFORE the save and stay landed (R5-05: the
    // honest scope of the discard, which is precisely what the narrowed
    // SettingsSaveFailed caption tells the user).
    // The two checkboxes deliberately KEEP the user's draft. They are a pending
    // edit, not an assertion about the file: springing them back would make the
    // next [확인] fold to any_change == false whenever the diag pair was the
    // only edit, so the retry would close the dialog having persisted nothing -
    // the R1-08 silent-failure class. [취소] closes the dialog, and the reverted
    // config fields make the DISCARD OF THE PERSISTED PAIR complete; the runtime
    // half of the same apply is deliberately kept live (the fail-closed rule
    // above), and a reopened hub re-seeds the checkboxes from it (R5-03).
    // No MessageBox (the modeless hub must not nest a modal pump - the R2-01
    // trap) and no MessageBeep (the hub-interaction suite pins this file to
    // exactly ONE beep, the fold-refusal site). The sticky kIdSamplingStatus
    // row is NOT reused with the SAMPLING reason either: this apply's policy
    // sync SUCCEEDED, so SettingsSamplingSyncFailed would state a FALSE reason.
    // 261128_0001 final-completion (R2-15 caption, the owner decision recorded
    // in coder-report-r3-residuals.md §6): the row instead carries the
    // dedicated SettingsSaveFailed caption through the same
    // HubSamplingStatusId authority, sticky until the dialog closes so no field
    // edit papers over it, and RevealAndFocus switches to the Advanced page and
    // focuses the caption (the exact R2-01 idiom the sync-failure arm uses).
    // DIAG 014 carries the shape-only evidence.
    bool save_failed = false;
    if (plan.any_change) {
        // R5-06: the seam (when installed) replaces ONLY the persist step; the
        // verdict drives the same failure arm either way.
        save_failed = st->actions.save_config
                          ? !st->actions.save_config(*st->config)
                          : !st->config->SaveToFile();
    }
    if (save_failed) {
        const HubDiagRollback rollback = HubDiagGatesAfterSaveFailure(
            gates_before_push,
            HubDiagGatesAfterApply(plan.diag_log_enabled, plan.diag_log_content),
            save_failed);
        // R2-16: the ladder never requests a runtime restore on a failed save
        // (restore_to is the pushed pair, so even an unconditional re-push
        // below is a no-op that cannot reopen consent). The config fields are
        // the only store reverted.
        if (rollback.restore_runtime) {
            diag::SetContentLogging(rollback.restore_to.content_logging);
            diag::SetEnabled(rollback.restore_to.file_sink);
        }
        st->config->SetDiagLogEnabled(cfg_diag_enabled_before);
        st->config->SetDiagLogContent(cfg_diag_content_before);
        g_config_save_failed = true;
        SyncSamplingStatus(dlg); // the row states the save failure, not sampling
        RevealAndFocus(dlg, kIdSamplingStatus);
        DIAG_F("UI/SettingsHub/014: config save failed after apply; the runtime "
               "diag gates keep the visible draft (consent fails closed), the "
               "config fields reverted to the persisted pair (nothing persisted "
               "to disk; other changes may remain active in this run)\n");
        return; // stays open: [확인] retries the whole apply; [취소] closes the
                // dialog and discards the draft (kept-live half per R2-16)
    }
    DIAG_F("UI/SettingsHub/006: applied change=%d theme=%d engine_host=%d\n",
           plan.any_change ? 1 : 0, result.theme_changed ? 1 : 0,
           result.engine_host_changed ? 1 : 0);

    if (st->actions.after_apply) {
        st->actions.after_apply(result);
    }
    // hub-interaction: a live theme preview settles here - the locked verb
    // above already persisted the folded token, so nothing is restored (the
    // cancel paths are the only restorers).
    HubThemePreviewCommit(st->theme_preview);
    ::DestroyWindow(dlg);
}

SystemPromptScope HubDefaultPromptScope(HWND dlg, const AppConfig* config) {
    std::string_view token;
    if (dlg != nullptr) {
        if (HWND combo = ::GetDlgItem(dlg, kIdActiveEngineCombo)) {
            const int idx = static_cast<int>(::SendMessageW(combo, CB_GETCURSEL, 0, 0));
            token = HubEngineTokenAt(idx);
        }
    }
    if (token.empty() && config != nullptr) {
        token = config->engine_type;
    }
    return DefaultSystemPromptScopeForEngine(token);
}

// One injected action + the derived-label refresh (every surface it opens can
// move the pair / user-language / declared summaries underneath).
void RunSystemPromptEditor(HWND dlg, HubDialogState* st) {
    ShowSystemPromptEditor(*st->config, st->system_prompt_actions,
                           HubDefaultPromptScope(dlg, st->config), dlg, {});
}

void RunAction(HWND dlg, HubDialogState* st, const std::function<void()>& action) {
    if (!action) {
        DIAG_F("UI/SettingsHub/007: action not wired\n");
        return;
    }
    action();
    if (st->config != nullptr) {
        RefreshDerivedLabels(dlg, *st->config);
        // The picker persists the UI language itself; re-seed the draft half so
        // a later [확인] does not diff against a stale value.
        const AppConfig::Snapshot snap = st->config->GetSnapshot();
        st->seed.ui_language = snap.ui_language;
        st->seed.type_source_language = snap.type_source_language;
        st->seed.type_target_language = snap.type_target_language;
        st->seed.drag_source_language = snap.drag_source_language;
        st->seed.drag_target_language = snap.drag_target_language;
    }
}

INT_PTR CALLBACK SettingsHubDialogProc(HWND dlg, UINT msg, WPARAM wp, LPARAM lp) {
    auto* st = reinterpret_cast<HubDialogState*>(
        ::GetWindowLongPtrW(dlg, GWLP_USERDATA));
    switch (msg) {
    case WM_INITDIALOG: {
        st = reinterpret_cast<HubDialogState*>(lp);
        ::SetWindowLongPtrW(dlg, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(st));
        if (st == nullptr || st->config == nullptr) {
            DIAG_F("UI/SettingsHub/008: dialog init without a config\n");
            // MODELESS: DestroyWindow, never EndDialog (which only ends a modal
            // DialogBoxIndirectParamW loop).
            ::DestroyWindow(dlg);
            return FALSE;
        }
        st->hwnd = dlg;
        g_live = st;

        // Control-creation verification (the REQ-047 D3 contract): a control
        // that failed to materialize must be separable from a logic bug.
        if (!::GetDlgItem(dlg, kIdAutoSend) ||
            !::GetDlgItem(dlg, kIdLocalContext) ||
            !::GetDlgItem(dlg, kIdDiagLogEnabled) ||
            !::GetDlgItem(dlg, kIdUserLangAdd) ||
            !::GetDlgItem(dlg, kIdActiveEngineCombo) ||
            !::GetDlgItem(dlg, kIdSamplingStatus)) {
            DIAG_F("UI/SettingsHub/009: page controls missing after dialog init\n");
        }

        // Fixed combo content (CBS_DROPDOWNLIST: no free text).
        if (HWND combo = ::GetDlgItem(dlg, kIdWarmupCombo)) {
            ::SendMessageW(combo, CB_RESETCONTENT, 0, 0);
            ::SendMessageW(combo, CB_ADDSTRING, 0,
                           reinterpret_cast<LPARAM>(
                               I18n::Get(StringId::LoadModeOnUse).c_str()));
            ::SendMessageW(combo, CB_ADDSTRING, 0,
                           reinterpret_cast<LPARAM>(
                               I18n::Get(StringId::LoadModeWarmup).c_str()));
        }
        // 261128_0001: the five-token active-engine combo, in the canonical
        // auto/local/google/openai/user_gguf order (HubEngineTokenAt). Labels
        // reuse the tray's own rows so the two surfaces cannot drift; the auto
        // row reuses the palette's honest router description.
        if (HWND combo = ::GetDlgItem(dlg, kIdActiveEngineCombo)) {
            static const StringId kEngineLabels[kHubEngineTokenCount] = {
                StringId::LanguageSearchAutoChip, StringId::MenuEngineLocal,
                StringId::MenuEngineGoogle, StringId::MenuEngineOpenAi,
                StringId::MenuEngineUserGguf};
            ::SendMessageW(combo, CB_RESETCONTENT, 0, 0);
            for (int i = 0; i < kHubEngineTokenCount; ++i) {
                const std::wstring label = (i == 1)
                    ? emebalachat::FormatLocalEngineMenuLabel(
                          I18n::Get(StringId::MenuEngineLocal),
                          st->runtime.local_model_identity)
                    : I18n::Get(kEngineLabels[i]);
                ::SendMessageW(combo, CB_ADDSTRING, 0,
                               reinterpret_cast<LPARAM>(label.c_str()));
            }
        }

        CreateTabStrip(dlg);
        // 261129_0200 (Proposal B unit 2, ADR-2): the four page backdrop
        // hosts, right after the strip so the ApplyHubChrome tree walk below
        // covers them.
        CreatePageHosts(dlg);
        SyncControlsFromDraft(dlg, st->seed);
        for (int i = 0; i < 4; ++i) {
            st->hotkey_last_valid[i] = st->seed.hotkey[i].canonical;
        }
        // hub-interaction: the thin capture subclass on the four native hotkey
        // EDITs (it swallows keys ONLY while a session is armed; everything
        // else, IME included, stays the EDIT's own behavior) and the theme
        // preview session seed (MakeHubDraft already normalized the token).
        for (int i = 0; i < 4; ++i) {
            if (HWND edit = ::GetDlgItem(dlg, kHotkeyEditIds[i])) {
                ::SetWindowSubclass(edit, HubHotkeyEditSubclass, 0,
                                    reinterpret_cast<DWORD_PTR>(st));
            }
        }
        st->theme_preview.seed = st->seed.ui_theme;
        ShowPage(dlg, 0);
        // 261129_0200 (Proposal B unit 2): the measured layout engine runs
        // after the controls exist and ShowPage owns visibility - it only
        // moves/sizes rows (ADR-3, template bytes untouched).
        ApplyHubMeasuredLayout(dlg);
        SyncActionGates(dlg, st->actions);
        // 261128_0001: AFTER SyncActionGates - this stacks the engine/temperature
        // sampling gates (openai/google disable the quad, temperature 0 locks
        // top_p/top_k) on top of the extras gates and writes the honest status.
        SyncSamplingGates(dlg, st->actions);
        if (st->config != nullptr) {
            RefreshDerivedLabels(dlg, *st->config);
        }
        // 261128_0001 (chrome wiring): AFTER CreateTabStrip so the runtime
        // tab strip is inside the DarkMode_Explorer walk; fail-soft on
        // pre-1903 builds (current look preserved, designer §9).
        ApplyHubChrome(dlg);
        // 261129_0200 (Proposal B unit 4/5): the themed section-header
        // typography (chrome.header_*), applied AFTER the first measured
        // layout so the layout engine still measures the DIALOG font it was
        // written against, and its own re-run below picks up any header-driven
        // row.
        RestyleHub(dlg, /*relayout=*/true);
        // 261129_0200 (Proposal B unit 3): the chrome subclass stack takes
        // pixel ownership of the tab strip / push / toggle / closed-combo
        // controls (install count == remove count; the WM_DESTROY mirror).
        InstallHubChrome(dlg);
        return TRUE;
    }
    case WM_NOTIFY: {
        const LPNMHDR header = reinterpret_cast<LPNMHDR>(lp);
        // TCN_SELCHANGE is a NEGATIVE notification code; cast the header's
        // UINT code to int so the comparison is signed on both sides (/W4
        // C4287 would flag the unsigned/negative mix otherwise).
        if (header != nullptr && header->idFrom == kIdTab &&
            static_cast<int>(header->code) == TCN_SELCHANGE) {
            const int selected = TabCtrl_GetCurSel(header->hwndFrom);
            ShowPage(dlg, selected < 0 ? 0 : selected);
            return TRUE;
        }
        return FALSE;
    }
    case WM_COMMAND: {
        if (st == nullptr) return FALSE;
        const WORD id = LOWORD(wp);
        const WORD code = HIWORD(wp);
        switch (id) {
        case IDOK:
            // Enter lands here through IsDialogMessage in BOTH cases: inside
            // a capture session it COMMITS the accumulated chord (the dialog
            // applies only when no session is armed).
            if (st->capture_slot >= 0) {
                CommitHotkeyCapture(dlg, st);
                return TRUE;
            }
            ApplyAndClose(dlg, st);
            return TRUE;
        case IDCANCEL: // [취소], Esc and the caption X all discard
            // Esc lands here as IDCANCEL: inside a capture session it CANCELS
            // the session (the field springs back, the dialog stays open).
            if (st->capture_slot >= 0) {
                CancelHotkeyCaptureIfAny(dlg, st);
                return TRUE;
            }
            RestoreHubThemePreview(st);
            ::DestroyWindow(dlg);
            return TRUE;
        case kIdWarmupCombo:
            if (code == CBN_SELCHANGE) {
                SyncWarmupDesc(dlg);
                return TRUE;
            }
            return FALSE;
        // 261128_0001: the active-engine combo re-evaluates the sampling gates
        // (openai/google disable the quad) and rewrites the honest status row.
        case kIdActiveEngineCombo:
            if (code == CBN_SELCHANGE) {
                SyncSamplingGates(dlg, st->actions);
                return TRUE;
            }
            return FALSE;
        // 261128_0001: a preset radio fills the four edits from its shipped
        // table (custom keeps them) and re-gates - temperature may have moved
        // off (or onto) zero.
        // 261129_0200 (Proposal B unit 4, S9): the radio set is written
        // EXPLICITLY through SelectPresetRadio before the re-gate. Relying on
        // the button class to auto-uncheck its WS_GROUP siblings left the
        // previous (named) radio checked alongside Custom, so SelectedPreset
        // kept answering the named preset and the read-only lock never
        // released - the exact "stuck in a preset" trap the lock exists to
        // avoid. SelectPresetRadio is the file's documented single transition
        // point ("every transition goes through this one function"), and
        // ApplyPresetToControls returns early for Custom, so without this call
        // a Custom click changed nothing at all.
        case kIdPresetAccurate:
        case kIdPresetNatural:
        case kIdPresetBalanced:
        case kIdPresetCustom:
            if (code == BN_CLICKED) {
                const int preset = id == kIdPresetAccurate   ? kHubPresetAccurate
                                   : id == kIdPresetNatural  ? kHubPresetNatural
                                   : id == kIdPresetBalanced ? kHubPresetBalanced
                                                             : kHubPresetCustom;
                SelectPresetRadio(dlg, preset);
                ApplyPresetToControls(dlg, preset);
                SyncSamplingGates(dlg, st->actions);
                return TRUE;
            }
            return FALSE;
        // 261128_0001: any manual quad edit flips the preset radio to
        // "custom" (the designer's rule: the radio must never claim a named
        // preset the values no longer match) and re-runs the temperature lock.
        // Programmatic fills are suppressed through g_syncing_controls.
        case kIdTemperature:
        case kIdTopP:
        case kIdTopK:
        case kIdRepPenalty:
            if (code == EN_CHANGE) {
                if (!g_syncing_controls) {
                    SelectPresetRadio(dlg, kHubPresetCustom);
                }
                SyncSamplingGates(dlg, st->actions);
                return TRUE;
            }
            return FALSE;
        case kIdHotkeyToggle:
        case kIdHotkeyLang:
        case kIdHotkeyMode:
        case kIdHotkeySelection:
            if (code == EN_SETFOCUS) {
                // Focus (Tab / click / the refused-apply focus move) arms the
                // key-capture session: the prompt becomes the field text.
                StartHotkeyCapture(dlg, st, id);
                return TRUE;
            }
            if (code == EN_KILLFOCUS) {
                // Tab / click away cancels SILENTLY: the field springs back
                // to the last valid spelling (the old beep is gone) and the
                // focus moves on - tab/shift-tab order untouched.
                CancelHotkeyCaptureIfAny(dlg, st);
                return TRUE;
            }
            return FALSE;
        // hub-interaction: a theme radio click live-previews the theme at
        // runtime (never persisted from this path) and repaints the swatch
        // rail + chrome. The radio state still folds only through [확인].
        case kIdThemeFluent:
        case kIdThemeEditorial:
        case kIdThemeMonolith:
            if (code == BN_CLICKED) {
                PreviewHubTheme(dlg, st, id == kIdThemeEditorial  ? "editorial"
                                          : id == kIdThemeMonolith ? "monolith"
                                                                   : "fluent");
                return TRUE;
            }
            return FALSE;
        case kIdUiLanguageSearch:
            if (code == BN_CLICKED) {
                RunAction(dlg, st, st->actions.open_ui_language_picker);
                return TRUE;
            }
            return FALSE;
        case kIdTypingPairChange:
            if (code == BN_CLICKED) {
                RunAction(dlg, st, st->actions.change_typing_pair);
                return TRUE;
            }
            return FALSE;
        case kIdTypingTargetChange:
            if (code == BN_CLICKED) {
                RunAction(dlg, st, st->actions.change_typing_target);
                return TRUE;
            }
            return FALSE;
        case kIdDragPairChange:
            if (code == BN_CLICKED) {
                RunAction(dlg, st, st->actions.change_drag_pair);
                return TRUE;
            }
            return FALSE;
        case kIdDragTargetChange:
            if (code == BN_CLICKED) {
                RunAction(dlg, st, st->actions.change_drag_target);
                return TRUE;
            }
            return FALSE;
        case kIdOpenAi:
            if (code == BN_CLICKED) {
                RunAction(dlg, st, st->actions.open_openai);
                return TRUE;
            }
            return FALSE;
        case kIdGgufManager:
            if (code == BN_CLICKED) {
                RunAction(dlg, st, st->actions.open_gguf_manager);
                return TRUE;
            }
            return FALSE;
        case kIdModelDownload:
            if (code == BN_CLICKED) {
                RunAction(dlg, st, st->actions.open_model_download);
                return TRUE;
            }
            return FALSE;
        case kIdUserLangAdd:
            if (code == BN_CLICKED) {
                RunAction(dlg, st, st->actions.open_user_language);
                return TRUE;
            }
            return FALSE;
        case kIdUserLangManage:
            if (code == BN_CLICKED) {
                RunAction(dlg, st, st->actions.open_user_language_manager);
                return TRUE;
            }
            return FALSE;
        case kIdCheckUpdates:
            if (code == BN_CLICKED) {
                RunAction(dlg, st, st->actions.check_updates);
                return TRUE;
            }
            return FALSE;
        case kIdResetDefaults:
            if (code == BN_CLICKED) {
                RunAction(dlg, st, st->actions.reset_defaults);
                return TRUE;
            }
            return FALSE;
        case kIdCheatSheet:
            if (code == BN_CLICKED) {
                RunAction(dlg, st, st->actions.open_cheat_sheet);
                return TRUE;
            }
            return FALSE;
        case kIdResetDeclared: {
            if (code != BN_CLICKED) return FALSE;
            // 261128_0001 R1-22 N2 (fix-r1-remaining): explicit confirmation
            // before the destructive wipe — the reset-defaults confirm
            // posture (MB_YESNO | MB_ICONWARNING | MB_SETFOREGROUND, the
            // SettingsResetConfirmBody gate main.cpp's reset action uses).
            // The hub is modeless, so the box is parented to the hub's OWNER
            // (the controller window) rather than the hub itself — the same
            // rationale main.cpp records for the reset-defaults confirm (a
            // modal owned by the modeless dialog would disable it while the
            // modal spins); no owner falls back to the desktop with
            // MB_SETFOREGROUND keeping the question visible.
            const HWND confirm_owner = ::GetWindow(dlg, GW_OWNER);
            if (::MessageBoxW(confirm_owner,
                              I18n::Get(StringId::ResetDeclaredConfirmBody).c_str(),
                              I18n::Get(StringId::AppName).c_str(),
                              MB_YESNO | MB_ICONWARNING | MB_SETFOREGROUND) != IDYES) {
                DIAG_F("UI/SettingsHub/013: declared reset declined by the user\n");
                return TRUE;
            }
            const std::size_t before = st->config->openai_declared_languages.size();
            // Locked verb + immediate persist: a reset is a complete edit on its
            // own (the REQ-051 delete-path precedent), so it must not depend on
            // the user also pressing [확인].
            st->config->SetOpenAiDeclaredLanguages({});
            st->config->SaveToFile();
            DIAG_F("UI/SettingsHub/010: declared languages reset (had=%zu)\n",
                   before);
            RefreshDerivedLabels(dlg, *st->config);
            return TRUE;
        }
        case kIdSystemPromptEditor:
            if (code == BN_CLICKED) {
                RunSystemPromptEditor(dlg, st);
                return TRUE;
            }
            return FALSE;
        case kIdOpenConfigFolder:
            if (code == BN_CLICKED) {
                OpenConfigFolder(dlg);
                return TRUE;
            }
            return FALSE;
        case kIdSupportEmebala:
            // 261205_0002 (designer heart-links): the footer heart button
            // opens the support page through the validated ShellExecuteW
            // path (OpenHubSupportLink), view-side like OpenConfigFolder.
            if (code == BN_CLICKED) {
                OpenHubSupportLink(dlg);
                return TRUE;
            }
            return FALSE;
        default:
            return FALSE;
        }
    }
    case WM_CLOSE:
        RestoreHubThemePreview(st);
        ::DestroyWindow(dlg);
        return TRUE;
    case WM_CTLCOLORDLG:
    case WM_CTLCOLORSTATIC:
    case WM_CTLCOLORBTN:
    case WM_CTLCOLOREDIT:
    case WM_CTLCOLORLISTBOX: {
        // 261128_0001: the shared dark brush set (surface_card face,
        // surface_elevated fields, theme text colors) layered on
        // DarkMode_Explorer — zero owner draw, the controls stay native.
        // 261129_0200 (Proposal B unit 5, spec §5.1-3): on a High Contrast
        // desktop the themed faces would fight the user's palette, so answer
        // FALSE and let the system colors through. The subclasses already
        // delegate their own pixels; this is the un-subclassed remainder
        // (labels, edits, page hosts).
        if (ui::chrome::ShouldUseSystemHighContrastColors()) {
            return FALSE;
        }
        // 261129_0200 debug-fix (spec S9, architect-report §156): a READ-ONLY
        // EDIT (the sampling preset lock, EM_SETREADONLY) renders as the
        // spec's static look - card face + text_dim via the STATIC colors -
        // so the pinned quad is visually distinct from an editable field
        // (surface_elevated face + text_primary). text_dim on surface_card
        // is AA-gated (>=4.5:1) by the theme-contrast suite. High Contrast
        // keeps the system palette (the early return above).
        if (msg == WM_CTLCOLOREDIT && lp != 0) {
            HWND ctl = reinterpret_cast<HWND>(lp);
            wchar_t cls[16] = {};
            ::GetClassNameW(ctl, cls, 15);
            if (::lstrcmpiW(cls, L"Edit") == 0 &&
                (::GetWindowLongW(ctl, GWL_STYLE) & ES_READONLY) != 0) {
                const ui::ThemeTokens& tk = ui::GetActiveTheme();
                ::SetTextColor(reinterpret_cast<HDC>(wp),
                               HubGdiColor(tk.text_dim));
                ::SetBkColor(reinterpret_cast<HDC>(wp),
                             HubGdiColor(tk.surface_card));
                return reinterpret_cast<INT_PTR>(HubDarkBrushes().dlg);
            }
        }
        HBRUSH brush = HubDarkBrushes().HandleCtlColor(msg, reinterpret_cast<HDC>(wp), reinterpret_cast<HWND>(lp));
        if (brush == nullptr) {
            return FALSE;
        }
        return reinterpret_cast<INT_PTR>(brush);
    }
    case WM_PAINT: {
        // Parent-drawn decoration only (swatch rail, capture ring, danger
        // zone); the controls themselves stay native - zero owner draw.
        PAINTSTRUCT ps;
        HDC dc = ::BeginPaint(dlg, &ps);
        PaintHubDecorations(dlg, dc, st);
        ::EndPaint(dlg, &ps);
        return TRUE;
    }
    case WM_PRINTCLIENT: {
        // 261129_0200 (Proposal B unit 2): capture parity - a headless
        // WM_PRINT (T1 ghost-pixel gate) must see EXACTLY the parent paint a
        // shown window produces: the dialog face plus the ACTIVE page's
        // decorations. The face fill mirrors the WM_ERASEBKGND/CTLCOLOR
        // erase so the capture is deterministic with or without the erase
        // pass running first.
        HDC dc = reinterpret_cast<HDC>(wp);
        RECT rc{};
        ::GetClientRect(dlg, &rc);
        const ui::ThemeTokens& t = ui::GetActiveTheme();
        HBRUSH bg = ::CreateSolidBrush(HubGdiColor(t.surface_card));
        ::FillRect(dc, &rc, bg);
        ::DeleteObject(bg);
        PaintHubDecorations(dlg, dc, st);
        return TRUE;
    }
    case WM_PRINT: {
        // 261129_0200 (Proposal B unit 2): DefDlgProc/DefWindowProc do NOT
        // forward WM_PRINT to WM_PRINTCLIENT for a dialog (standard controls
        // paint WM_PRINT in their own class procs, which is why the 261129
        // control captures worked), so the capture parity lives HERE: the
        // face fill + the active page's decorations, then - only when asked -
        // the VISIBLE children (smoke fix F1), each at its own origin (the
        // DefWindowProc child contract).
        HDC dc = reinterpret_cast<HDC>(wp);
        const DWORD flags = static_cast<DWORD>(lp);
        RECT rc{};
        ::GetClientRect(dlg, &rc);
        const ui::ThemeTokens& t = ui::GetActiveTheme();
        HBRUSH bg = ::CreateSolidBrush(HubGdiColor(t.surface_card));
        ::FillRect(dc, &rc, bg);
        ::DeleteObject(bg);
        PaintHubDecorations(dlg, dc, st);
        if ((flags & PRF_CHILDREN) != 0) {
            // 261129_0200 debug fix (blind-qa blank-page): walk children
            // BOTTOM-UP, not top-down. The capture DC is a FLAT surface: paint
            // sequence is the compositor, so the composite must run in inverse
            // z-order (bottom-most first), exactly like USER's own
            // DefWindowProc PRF_CHILDREN walk (order_probe-verified: the
            // top-z child wins the overlap) and like z-order compositing on a
            // shown window. The top-down order sent WM_PRINT to the page
            // controls FIRST and to the HWND_BOTTOM opaque page hosts LAST,
            // so the active host's solid surface_card fill (measured 328,755
            // of 328,955 px) erased the entire 707x465 page band after every
            // control painted - every qa-final capture showed tabs + OK/
            // Cancel over a blank page.
            // Enumeration: EnumChildWindows in z-order (top-most first),
            // DIRECT children only (the chrome combos own their internals;
            // the old GW_CHILD/GW_HWNDNEXT chain was direct-only too), then
            // REVERSED. Do NOT use GetWindow(GW_HWNDLAST/GW_HWNDPREV) here:
            // for a CHILD window those are SIBLING-scoped (USER's "same type"
            // rule - the hub is a child of HWND_MESSAGE), so the walk escaped
            // into the message-only/desktop chain and never reached a dialog
            // child (probe-verified: garbage ids, chain never terminates
            // inside the parent). GW_CHILD/GW_HWNDNEXT is parent-scoped,
            // EnumChildWindows is parent-scoped; only the LAST/PREV pair
            // isn't.
            HWND direct_children[128] = {};
            size_t direct_count = 0;
            struct HubDirectChildrenCtx {
                HWND owner;
                HWND* out;
                size_t cap;
                size_t* n;
            };
            HubDirectChildrenCtx children_ctx{dlg, direct_children, 128,
                                              &direct_count};
            ::EnumChildWindows(
                dlg,
                [](HWND hwnd, LPARAM lp) -> BOOL {
                    const auto* c =
                        reinterpret_cast<const HubDirectChildrenCtx*>(lp);
                    if (::GetParent(hwnd) == c->owner && *c->n < c->cap) {
                        c->out[(*c->n)++] = hwnd;
                    }
                    return TRUE;
                },
                reinterpret_cast<LPARAM>(&children_ctx));
            for (size_t i = direct_count; i-- > 0;) {
                HWND child = direct_children[i];
                // 261129_0200 smoke fix F1 (blind-qa): skip hidden children -
                // the chrome subclasses decline hidden controls, so the raw
                // class proc would paint a classic unthemed face into the DC
                // (the 125x4 native sliver above the page-host band). Gate on
                // the child's OWN WS_VISIBLE bit: IsWindowVisible() also reads
                // the ancestors and would skip every child of the never-shown
                // test hub.
                if ((::GetWindowLongW(child, GWL_STYLE) & WS_VISIBLE) != 0) {
                    RECT crc{};
                    ::GetWindowRect(child, &crc);
                    ::MapWindowPoints(HWND_DESKTOP, dlg,
                                      reinterpret_cast<POINT*>(&crc), 2);
                    POINT old_org{};
                    ::SetViewportOrgEx(dc, crc.left, crc.top, &old_org);
                    ::SendMessageW(child, WM_PRINT, wp, lp);
                    ::SetViewportOrgEx(dc, old_org.x, old_org.y, nullptr);
                }
            }
        }
        return TRUE;
    }
    case WM_DPICHANGED: {
        // 261129_0200 (Proposal B unit 2, S10): the default per-monitor
        // scaling - take the suggested rect verbatim (no custom scale math),
        // then RE-MEASURE and re-lay every runtime row at the new DPI and
        // repaint synchronously. The dialog font rescales with the window, so
        // the re-measured extents are the 144-DPI (etc.) ones the T1 sweep
        // gates. TRUE = handled (no DefDlgProc default resize needed).
        const RECT* suggested = reinterpret_cast<const RECT*>(lp);
        if (suggested != nullptr) {
            ::SetWindowPos(dlg, nullptr, suggested->left, suggested->top,
                           suggested->right - suggested->left,
                           suggested->bottom - suggested->top,
                           SWP_NOZORDER | SWP_NOACTIVATE);
        }
        // 261129_0200 fix-r1 (review C8/F-05): the header font is DPI-sized,
        // so a DPI change recreates it BEFORE the layout pass and repaints
        // synchronously. RestyleHub(relayout=true) re-measures at the new DPI
        // after the font swap, so the header rows are sized from the NEW
        // header font (the swap must precede the layout that sizes its rows).
        RestyleHub(dlg, /*relayout=*/true);
        return TRUE;
    }
    case WM_THEMECHANGED:
    case WM_SYSCOLORCHANGE:
        // 261129_0200 (Proposal B unit 4/5, spec §5.1-3 + §3.5.4): a system-
        // colour change or a theme switch invalidates every colour decision
        // this dialog made at init time. WM_THEMECHANGED and WM_SYSCOLORCHANGE
        // carry no useful parameter at all, so both take the same full
        // re-style. The chrome subclasses do not need telling: each proc's
        // FIRST branch re-queries ShouldUseSystemHighContrastColors() at
        // paint time and delegates to DefSubclassProc when HC is on (spec
        // §5.1-3), so RestyleHub's synchronous repaint is what makes the
        // switch visible immediately instead of on the next stray paint.
        //
        // 261129_0200 fix-r1 (review C15): WM_SETTINGCHANGE moved to its own
        // case below - it broadcasts for EVERY system parameter (timers,
        // metrics, environment) and only SPI_SETHIGHCONTRAST matters here.
        //
        // 261129_0200 (Proposal B unit 5, re-entrancy): `ApplyDarkExplorerThemeTree`
        // calls `SetWindowTheme`, and Windows delivers `WM_THEMECHANGED`
        // SYNCHRONOUSLY back to the same window from inside that call (measured
        // on Win11 26200: the message arrives during SetWindowTheme, before it
        // returns). Without a guard this handler would re-enter RestyleHub from
        // its own re-style and recurse until the stack overflows (0xC00000FD).
        // The nested notification carries no new information - the outer call is
        // already applying the newest state - so it is dropped.
        if (g_restyling_hub) {
            return TRUE;
        }
        RestyleHub(dlg, /*relayout=*/false);
        return TRUE;
    case WM_SETTINGCHANGE:
        // 261129_0200 fix-r1 (review C15): only the High Contrast broadcast
        // invalidates the chrome state; every other SPI broadcast (metrics,
        // timers, environment) used to re-run the full re-style (header-font
        // recreation + chrome + a SYNCHRONOUS RedrawWindow) for nothing.
        if (wp != SPI_SETHIGHCONTRAST) {
            return TRUE; // swallowed: not ours, no re-style owed
        }
        if (g_restyling_hub) {
            return TRUE;
        }
        // A live HC toggle while the hub is open: RestyleHub -> ApplyHubChrome
        // now REVERTS the dark caption + the explorer tree (review C5) before
        // the synchronous repaint lands the switch on system colors.
        RestyleHub(dlg, /*relayout=*/false);
        return TRUE;
    case WM_DESTROY:
        // 261129_0200 (Proposal B unit 3): the chrome subclass stack comes off
        // FIRST (a subclass must never outlive its window), then the hotkey
        // capture subclasses, then the chrome GDI holder, then the dark brush
        // set (a brush must never outlive the dialog that reflected it).
        // 261129_0200 (Proposal B unit 4/5, spec §5.1-2): the header font is
        // restored onto the controls and freed BEFORE the subclasses come off,
        // so no WM_NCDESTROY paint can reach a freed HFONT.
        HubHeaderFonts().Reset(dlg);
        RemoveHubChrome(dlg);
        for (int i = 0; i < 4; ++i) {
            if (HWND edit = ::GetDlgItem(dlg, kHotkeyEditIds[i])) {
                ::RemoveWindowSubclass(edit, HubHotkeyEditSubclass, 0);
            }
        }
        // The GDI holders release LAST, in dependency order: the chrome
        // resources (pens/brushes the subclass paint bodies borrow) before the
        // dialog's own dark brush set. The sequence is
        //   header-font restore -> RemoveHubChrome -> hotkey removals ->
        //   HubChromeResources().Reset() -> HubDarkBrushes().Reset()
        // and the order pin in tests/settings_hub_theme_safety_tests.inc reads
        // it from these CALLS, not from prose.
        ui::hubchrome::HubChromeResources().Reset();
        // 261128_0001: release the dark brush set with the window (a brush
        // must never outlive the dialog that reflected it).
        HubDarkBrushes().Reset();
        if (st != nullptr) {
            st->hwnd = nullptr;
        }
        g_live = nullptr;
        return TRUE;
    }
    return FALSE;
}

} // namespace

void UpdateActiveEngineComboLocalLabel(HWND dlg, const BuiltinModelIdentity& id) {
    HWND combo = ::GetDlgItem(dlg, kIdActiveEngineCombo);
    if (combo == nullptr) return;
    const int sel = static_cast<int>(::SendMessageW(combo, CB_GETCURSEL, 0, 0));
    const std::wstring label = emebalachat::FormatLocalEngineMenuLabel(
        I18n::Get(StringId::MenuEngineLocal), id);
    ::SendMessageW(combo, CB_DELETESTRING, 1, 0);
    ::SendMessageW(combo, CB_INSERTSTRING, 1,
                   reinterpret_cast<LPARAM>(label.c_str()));
    if (sel != CB_ERR) {
        ::SendMessageW(combo, CB_SETCURSEL, static_cast<WPARAM>(sel), 0);
    }
}

SystemPromptScope ResolveHubDefaultPromptScope(HWND dlg, const AppConfig* config) {
    return HubDefaultPromptScope(dlg, config);
}

void RefreshHubComboLayout(HWND dlg) {
    ApplyHubMeasuredLayout(dlg);
}

void RefreshHubDerived(HWND dlg, const AppConfig& config) {
    RefreshDerivedLabels(dlg, config);
}

std::string HubLanguagePickerEngineToken(HWND, const AppConfig& config) {
    // 261209_0001 review fix L-01: callers may hold the controller HWND.
    // Resolve the live hub through g_live; only its child combo is authoritative.
    if (g_live != nullptr && g_live->hwnd != nullptr &&
        ::IsWindow(g_live->hwnd)) {
        const int index = ReadComboIndex(g_live->hwnd, kIdActiveEngineCombo, -1);
        if (index >= 0 && index < kHubEngineTokenCount) {
            const std::string_view token = HubEngineTokenAt(index);
            if (!token.empty()) return std::string(token);
        }
    }
    return config.engine_type;
}

void RefreshLiveSettingsHubAfterLanguageCommit() {
    // 261209_0001: never SyncControlsFromDraft here. The language picker can
    // return while hotkey, sampling, toggle or engine drafts are still unsaved.
    if (g_live == nullptr || g_live->hwnd == nullptr ||
        !::IsWindow(g_live->hwnd) || g_live->config == nullptr) {
        return;
    }
    HWND dlg = g_live->hwnd;
    const AppConfig::Snapshot snap = g_live->config->GetSnapshot();
    RefreshDerivedLabels(dlg, *g_live->config);
    g_live->seed.type_source_language = snap.type_source_language;
    g_live->seed.type_target_language = snap.type_target_language;
    g_live->seed.drag_source_language = snap.drag_source_language;
    g_live->seed.drag_target_language = snap.drag_target_language;
    SyncActionGates(dlg, g_live->actions);
    ApplyHubMeasuredLayout(dlg);
    ::InvalidateRect(dlg, nullptr, TRUE);
    ::UpdateWindow(dlg);
}

void RefreshLiveSettingsHubForLocaleChange() {
    // 261209_0001 / architect 14.5: relocalize the existing controls in place.
    if (g_live == nullptr || g_live->hwnd == nullptr ||
        !::IsWindow(g_live->hwnd) || g_live->config == nullptr) {
        return;
    }
    HWND dlg = g_live->hwnd;
    CancelHotkeyCaptureIfAny(dlg, g_live);
    const HWND focus = ::GetFocus();
    const std::wstring title = I18n::Get(StringId::SettingsHubTitle);
    ::SetWindowTextW(dlg, title.c_str());

    for (const HubStaticCaption& caption : kHubStaticCaptions) {
        HWND control = ::GetDlgItem(dlg, caption.id);
        if (control == nullptr) {
            DIAG_F("UI/SettingsHub/012: relocalize missing id %d\n", caption.id);
            continue;
        }
        const std::wstring text = HubStaticCaptionText(caption);
        ::SetWindowTextW(control, text.c_str());
    }
    if (HWND tabs = ::GetDlgItem(dlg, kIdTab)) {
        for (int i = 0; i < kHubTabCount; ++i) {
            const std::wstring caption = I18n::Get(HubTabCaptionId(i));
            TCITEMW item = {};
            item.mask = TCIF_TEXT;
            item.pszText = const_cast<wchar_t*>(caption.c_str());
            ::SendMessageW(tabs, TCM_SETITEMW, static_cast<WPARAM>(i),
                           reinterpret_cast<LPARAM>(&item));
        }
    }

    const int warmup_sel = ReadComboIndex(dlg, kIdWarmupCombo, -1);
    if (HWND combo = ::GetDlgItem(dlg, kIdWarmupCombo)) {
        ::SendMessageW(combo, CB_RESETCONTENT, 0, 0);
        ::SendMessageW(combo, CB_ADDSTRING, 0,
                       reinterpret_cast<LPARAM>(I18n::Get(StringId::LoadModeOnUse).c_str()));
        ::SendMessageW(combo, CB_ADDSTRING, 0,
                       reinterpret_cast<LPARAM>(I18n::Get(StringId::LoadModeWarmup).c_str()));
        ::SendMessageW(combo, CB_SETCURSEL, static_cast<WPARAM>(warmup_sel), 0);
    }
    const int engine_sel = ReadComboIndex(dlg, kIdActiveEngineCombo, -1);
    if (HWND combo = ::GetDlgItem(dlg, kIdActiveEngineCombo)) {
        static const StringId kEngineLabels[kHubEngineTokenCount] = {
            StringId::LanguageSearchAutoChip, StringId::MenuEngineLocal,
            StringId::MenuEngineGoogle, StringId::MenuEngineOpenAi,
            StringId::MenuEngineUserGguf};
        ::SendMessageW(combo, CB_RESETCONTENT, 0, 0);
        for (int i = 0; i < kHubEngineTokenCount; ++i) {
            const std::wstring label = (i == 1)
                ? emebalachat::FormatLocalEngineMenuLabel(
                      I18n::Get(StringId::MenuEngineLocal),
                      g_live->runtime.local_model_identity)
                : I18n::Get(kEngineLabels[i]);
            ::SendMessageW(combo, CB_ADDSTRING, 0,
                           reinterpret_cast<LPARAM>(label.c_str()));
        }
        ::SendMessageW(combo, CB_SETCURSEL, static_cast<WPARAM>(engine_sel), 0);
    }
    for (WORD id : kHotkeyMsgIds) PromptSetCtrlText(dlg, id, L"");
    SyncWarmupDesc(dlg);
    SyncSamplingGates(dlg, g_live->actions);
    RefreshDerivedLabels(dlg, *g_live->config);
    RestyleHub(dlg, /*relayout=*/false);
    ApplyHubMeasuredLayout(dlg);
    InvalidateHubDecorationHost(dlg);
    ::InvalidateRect(dlg, nullptr, TRUE);
    if (focus != nullptr && ::IsWindow(focus) && ::GetParent(focus) == dlg) {
        ::SetFocus(focus);
    }
    ::UpdateWindow(dlg);
}

} // namespace settings_hub

// 261209_0001 U3/U9 integration: the public APIs are declared in emebalachat,
// matching main.cpp and the existing model-identity refresh API. The settings-hub
// implementation helpers stay inside their own namespace.
std::string HubLanguagePickerEngineToken(HWND hub, const AppConfig& config) {
    return settings_hub::HubLanguagePickerEngineToken(hub, config);
}

void RefreshLiveSettingsHubAfterLanguageCommit() {
    settings_hub::RefreshLiveSettingsHubAfterLanguageCommit();
}

void RefreshLiveSettingsHubForLocaleChange() {
    settings_hub::RefreshLiveSettingsHubForLocaleChange();
}

std::string ResolveOpenAiModelDisplay(const AppConfig& config) {
    std::string provider = config.openai.base_url.empty()
        ? std::string("OpenAI") : config.openai.base_url;
    const std::size_t index =
        PlanOpenAiProfileUpsert(config.openai_profiles, config.openai);
    if (index < config.openai_profiles.size()) {
        return provider + " / " + config.openai_profiles[index].name;
    }
    return provider + (config.openai.model.empty()
        ? std::string() : " / " + config.openai.model);
}

std::string DeriveBuiltinModelRawDisplay(const BuiltinModelIdentity& id) {
    return (id.status == BuiltinModelIdentityStatus::kOfficialStemKnown &&
            !id.official_stem.empty())
               ? id.official_stem
               : ToUtf8(FormatBuiltinModelShortLabel(id));
}

// 261129_0200 (Proposal B unit 3): the palette provider the chrome subclass
// stack reads at PAINT time (declared in settings_hub_chrome.hpp, defined here
// where theme.hpp is includable). A fresh snapshot per paint is what makes a
// live theme preview recolor the subclasses at once; the theme key feeds the
// resource holder's recreate-on-change cache. border_subtle arrives
// PRE-BLENDED (BlendOver onto the card) - GDI has no alpha, and the raw alpha
// token is the S2 white-line bug.
namespace ui {
namespace hubchrome {

HubChromePalette AcquireHubChromePalette() {
    const ThemeTokens& t = GetActiveTheme();
    HubChromePalette p;
    p.surface_card = t.surface_card;
    p.surface_elevated = t.surface_elevated;
    p.surface_hover = t.surface_hover;
    p.surface_pressed = t.surface_pressed;
    p.text_primary = t.text_primary;
    p.text_secondary = t.text_secondary;
    p.text_dim = t.text_dim;
    p.accent_primary = t.accent_primary;
    p.accent_subtle = t.accent_subtle;
    p.accent_ink = t.accent_ink;
    p.danger_fill = t.danger_fill;
    p.danger_hover = t.danger_hover;
    p.danger_stroke = t.danger_stroke;
    p.danger_ink = t.danger_ink;
    p.border_strong = t.border_strong;
    p.focus_ring = t.focus_ring;
    p.border_subtle_blended =
        BlendOver(t.border_subtle, t.border_subtle_alpha, t.surface_card);
    p.card_radius = t.chrome.hub_card_radius;
    p.control_radius = t.chrome.hub_control_radius;
    p.tab_radius = t.chrome.hub_tab_radius;
    p.tab_indicator = t.chrome.tab_indicator;
    p.section_hairline = t.chrome.section_hairline;
    const char* key = ThemeIdToKey(GetActiveThemeId());
    if (key == nullptr) key = "";
    std::snprintf(p.theme_key, sizeof(p.theme_key), "%s", key);
    return p;
}

} // namespace hubchrome
} // namespace ui

// ---- SECTION B: the public entry points ----------------------------------

void BuildSettingsHubTemplate(TemplateBuilder& tb) {
    using namespace settings_hub;
    const DWORD LBL = WS_CHILD;
    const DWORD CHK = WS_CHILD | WS_TABSTOP | BS_AUTOCHECKBOX;
    const DWORD RDO = WS_CHILD | WS_TABSTOP | BS_AUTORADIOBUTTON;
    const DWORD BTN = WS_CHILD | WS_TABSTOP;
    const DWORD EDT = WS_CHILD | WS_TABSTOP | WS_BORDER | ES_AUTOHSCROLL;
    // CBS_DROPDOWNLIST: the fixed two-option load policy (the REQ-060 dialog's
    // combo shape; the drop height leaves both rows visible, no scrollbar).
    const DWORD COMBO = WS_CHILD | WS_TABSTOP | WS_BORDER | CBS_DROPDOWNLIST;
    const DWORD GRP = WS_GROUP;
    const WORD STATIC_CLS = 0x0082; // "STATIC"
    const WORD BTN_CLS = 0x0080;    // "BUTTON"
    const WORD EDIT_CLS = 0x0081;   // "EDIT"
    const WORD COMBO_CLS = 0x0085;  // "COMBOBOX"
    const auto caption = [](WORD id) -> std::wstring {
        for (const HubStaticCaption& entry : kHubStaticCaptions) {
            if (entry.id == id) return HubStaticCaptionText(entry);
        }
        return std::wstring();
    };

    // ---- General (tab 0) --------------------------------------------------
    tb.AddItem(CHK | GRP, 8, 38, 196, 10, kIdAutoSend, BTN_CLS,
               caption(kIdAutoSend));
    tb.AddItem(CHK, 212, 38, 200, 10, kIdBackTranslation, BTN_CLS,
               caption(kIdBackTranslation));
    // 261123_0001 ctx-pilot: the new checkbox owns the full-width slot DIRECTLY
    // 261128_0001: the cloud-fallback row that used to own y 92 moved to the
    // Engines tab. fix-r1 (R1-14) then ABSORBED that dead row: every General
    // row from the UI-language block down moved up 18 DLU (110 -> 92, ...,
    // 226 -> 208), so the page has no empty band and ends at y 202 - still 80
    // DLU clear of the y 288 footer, so kHubHeightDlu stays 312. The pinned
    // rows above keep their landed geometry byte-for-byte (the 8,52 / 8,64
    // pins in tests/261123_followup_tests.inc). No control id moved.
    tb.AddItem(CHK, 8, 52, 404, 10, kIdLocalContext, BTN_CLS,
               caption(kIdLocalContext));
    tb.AddItem(CHK, 8, 64, 196, 10, kIdSound, BTN_CLS,
               caption(kIdSound));
    tb.AddItem(CHK, 212, 64, 200, 10, kIdBadge, BTN_CLS,
               caption(kIdBadge));
    tb.AddItem(CHK, 8, 78, 196, 10, kIdStartWithWindows, BTN_CLS,
               caption(kIdStartWithWindows));
    tb.AddItem(CHK, 212, 78, 200, 10, kIdDragToTranslate, BTN_CLS,
               caption(kIdDragToTranslate));
    tb.AddItem(LBL | GRP, 8, 92, 80, 9, kIdUiLanguageLabel, STATIC_CLS,
               caption(kIdUiLanguageLabel));
    tb.AddItem(LBL, 92, 92, 120, 9, kIdUiLanguageValue, STATIC_CLS, L"");
    tb.AddItem(BTN, 216, 88, 60, 14, kIdUiLanguageSearch, BTN_CLS,
               caption(kIdUiLanguageSearch));
    tb.AddItem(LBL, 8, 108, 80, 9, kIdUiThemeLabel, STATIC_CLS,
               caption(kIdUiThemeLabel));
    // hub-interaction: the radios narrowed 100 -> 84 DLU; the freed 16-DLU
    // gutter to each cell's right carries the parent-painted swatch chip
    // (the chip needs no control and no owner draw).
    tb.AddItem(RDO | GRP, 92, 106, 84, 10, kIdThemeFluent, BTN_CLS,
               caption(kIdThemeFluent));
    tb.AddItem(RDO, 196, 106, 84, 10, kIdThemeEditorial, BTN_CLS,
               caption(kIdThemeEditorial));
    tb.AddItem(RDO, 300, 106, 84, 10, kIdThemeMonolith, BTN_CLS,
               caption(kIdThemeMonolith));
    // fix-r1 (R1-14): the hotkey section header is a SHORT section title now
    // (SettingsHotkeySectionHeader) - the long capture prompt is NOT a header;
    // it stays the hotkey EDIT's own focus text (StartHotkeyCapture) and the
    // inline message rows carry the verdicts. The cheat-sheet BUTTON stays
    // here under the rows (D8: it belongs next to the hotkeys).
    tb.AddItem(LBL | GRP, 8, 124, 404, 9, kIdHotkeyHeader, STATIC_CLS,
               caption(kIdHotkeyHeader));
    tb.AddItem(LBL, 8, 138, 120, 9, kIdHotkeyToggleLabel, STATIC_CLS,
               caption(kIdHotkeyToggleLabel));
    tb.AddItem(EDT, 132, 135, 180, 13, kIdHotkeyToggle, EDIT_CLS, L"");
    // The inline verdict row: prompt/invalid/success replaces the old
    // beep + spring-back (the same information reaches deaf and hearing
    // users alike).
    tb.AddItem(LBL, 316, 138, 96, 9, kIdHotkeyToggleMsg, STATIC_CLS, L"");
    tb.AddItem(LBL, 8, 156, 120, 9, kIdHotkeyLangLabel, STATIC_CLS,
               caption(kIdHotkeyLangLabel));
    tb.AddItem(EDT, 132, 153, 180, 13, kIdHotkeyLang, EDIT_CLS, L"");
    tb.AddItem(LBL, 316, 156, 96, 9, kIdHotkeyLangMsg, STATIC_CLS, L"");
    tb.AddItem(LBL, 8, 174, 120, 9, kIdHotkeyModeLabel, STATIC_CLS,
               caption(kIdHotkeyModeLabel));
    tb.AddItem(EDT, 132, 171, 180, 13, kIdHotkeyMode, EDIT_CLS, L"");
    tb.AddItem(LBL, 316, 174, 96, 9, kIdHotkeyModeMsg, STATIC_CLS, L"");
    tb.AddItem(LBL, 8, 192, 120, 9, kIdHotkeySelectionLabel, STATIC_CLS,
               caption(kIdHotkeySelectionLabel));
    tb.AddItem(EDT, 132, 189, 180, 13, kIdHotkeySelection, EDIT_CLS, L"");
    tb.AddItem(LBL, 316, 192, 96, 9, kIdHotkeySelectionMsg, STATIC_CLS, L"");
    tb.AddItem(BTN, 132, 208, 120, 14, kIdCheatSheet, BTN_CLS,
               caption(kIdCheatSheet));

    // ---- Engines (tab 1) --------------------------------------------------
    // 261128_0001 layout: the warmup trio keeps its landed label/combo rows,
    // the description moves y 96 -> y 70 (the designer's gap fix - the combo's
    // visible closed height ends near y 66, so the old y 96 left ~30 DLU of
    // dead air; the dropdown list pops OVER the description when opened, the
    // standard combo behavior). Below it: the active-engine selector (the
    // page's primary routing control), the cloud-fallback switch MOVED from
    // General (P3-04 IA), then the four actions and the declared summary.
    tb.AddItem(LBL | GRP, 8, 38, 240, 9, kIdWarmupLabel, STATIC_CLS,
               caption(kIdWarmupLabel));
    tb.AddItem(COMBO, 8, 52, 240, 40, kIdWarmupCombo, COMBO_CLS, L"");
    // Two lines tall so the longer locale descriptions never clip.
    tb.AddItem(LBL, 8, 70, 404, 22, kIdWarmupDesc, STATIC_CLS, L"");
    tb.AddItem(LBL | GRP, 8, 96, 240, 9, kIdActiveEngineLabel, STATIC_CLS,
               caption(kIdActiveEngineLabel));
    tb.AddItem(COMBO, 8, 110, 240, 40, kIdActiveEngineCombo, COMBO_CLS, L"");
    // Below the combo's declared rect (y 110 + 40 = 150), so the checkbox never
    // fights the dropdown's hit area; the switch itself is unchanged.
    tb.AddItem(CHK, 8, 154, 404, 10, kIdCloudFallbackEngines, BTN_CLS,
               caption(kIdCloudFallbackEngines));
    tb.AddItem(BTN, 8, 176, 190, 16, kIdOpenAi, BTN_CLS,
               caption(kIdOpenAi));
    tb.AddItem(BTN, 204, 176, 190, 16, kIdGgufManager, BTN_CLS,
               caption(kIdGgufManager));
    tb.AddItem(BTN, 8, 198, 190, 16, kIdModelDownload, BTN_CLS,
               // 261129_0200 (Proposal B unit 4, S6): an action ellipsis on the
               // HUB button only. ModelDlCaption itself stays unellipsized
               // because the model-download dialog reuses it as its WINDOW
               // TITLE (src/ui/model_download_dialog.cpp), where "..." would
               // be wrong. The append lives here, at the one surface that is a
               // command.
               caption(kIdModelDownload));
    tb.AddItem(BTN, 204, 198, 190, 16, kIdResetDeclared, BTN_CLS,
               caption(kIdResetDeclared));
    tb.AddItem(LBL, 8, 220, 404, 9, kIdDeclaredSummary, STATIC_CLS, L"");

    // ---- Languages (tab 2) ------------------------------------------------
    // 261209_0001: explicit Source/Target rows for both pairs. The measured
    // flow owns their final geometry; these template positions are fallbacks.
    tb.AddItem(LBL | GRP, 8, 38, 100, 9, kIdTypingPairLabel, STATIC_CLS,
               caption(kIdTypingPairLabel));
    tb.AddItem(LBL, 112, 38, 220, 9, kIdTypingPairValue, STATIC_CLS, L"");
    tb.AddItem(BTN, 320, 38, 92, 14, kIdTypingPairChange, BTN_CLS,
               caption(kIdTypingPairChange));
    tb.AddItem(LBL, 8, 52, 100, 9, kIdTypingTargetValue, STATIC_CLS, L"");
    tb.AddItem(BTN, 320, 52, 92, 14, kIdTypingTargetChange, BTN_CLS,
               caption(kIdTypingTargetChange));
    tb.AddItem(LBL | GRP, 8, 70, 100, 9, kIdDragPairLabel, STATIC_CLS,
               caption(kIdDragPairLabel));
    tb.AddItem(LBL, 112, 70, 220, 9, kIdDragPairValue, STATIC_CLS, L"");
    tb.AddItem(BTN, 320, 70, 92, 14, kIdDragPairChange, BTN_CLS,
               caption(kIdDragPairChange));
    tb.AddItem(LBL, 8, 84, 100, 9, kIdDragTargetValue, STATIC_CLS, L"");
    tb.AddItem(BTN, 320, 84, 92, 14, kIdDragTargetChange, BTN_CLS,
               caption(kIdDragTargetChange));
    tb.AddItem(LBL | GRP, 8, 112, 404, 9, kIdUserLangHeader, STATIC_CLS,
               caption(kIdUserLangHeader));
    tb.AddItem(LBL, 8, 126, 404, 22, kIdUserLangSummary, STATIC_CLS, L"");
    tb.AddItem(BTN, 8, 154, 190, 16, kIdUserLangAdd, BTN_CLS,
               caption(kIdUserLangAdd));
    tb.AddItem(BTN, 204, 154, 190, 16, kIdUserLangManage, BTN_CLS,
               caption(kIdUserLangManage));

    // ---- Advanced (tab 3) -------------------------------------------------
    // 261128_0001: the sampling SECTION (header + four preset radios + the
    // quad + the engine-aware status row) sits between the diagnostics block
    // and the action buttons. The quad keeps its landed two-column shape
    // (rows moved y 92/110 -> y 140/158 to make room above); the status row
    // is two lines tall so the longest locale (the OpenAI "not applied"
    // sentence) wraps instead of clipping.
    tb.AddItem(CHK | GRP, 8, 38, 300, 10, kIdDiagLogEnabled, BTN_CLS,
               caption(kIdDiagLogEnabled));
    tb.AddItem(CHK, 8, 52, 404, 10, kIdDiagLogContent, BTN_CLS,
               caption(kIdDiagLogContent));
    tb.AddItem(LBL, 8, 66, 404, 20, kIdDiagContentWarning, STATIC_CLS,
               caption(kIdDiagContentWarning));
    tb.AddItem(LBL | GRP, 8, 92, 404, 9, kIdSamplingSection, STATIC_CLS,
               caption(kIdSamplingSection));
    // The preset radios: GRP on the first starts the radio run, TemperatureLabel
    // below ends it (the theme-radio pattern), so a click auto-unchecks exactly
    // these four. Two rows of two - the full captions never fit one404-DLU line
    // across four cells without clipping in the CJK locales.
    tb.AddItem(RDO | GRP, 8, 106, 196, 10, kIdPresetAccurate, BTN_CLS,
               caption(kIdPresetAccurate));
    tb.AddItem(RDO, 212, 106, 200, 10, kIdPresetNatural, BTN_CLS,
               caption(kIdPresetNatural));
    tb.AddItem(RDO, 8, 120, 196, 10, kIdPresetBalanced, BTN_CLS,
               caption(kIdPresetBalanced));
    tb.AddItem(RDO, 212, 120, 200, 10, kIdPresetCustom, BTN_CLS,
               caption(kIdPresetCustom));
    tb.AddItem(LBL | GRP, 8, 140, 120, 9, kIdTemperatureLabel, STATIC_CLS,
               caption(kIdTemperatureLabel));
    tb.AddItem(EDT, 132, 137, 80, 13, kIdTemperature, EDIT_CLS, L"");
    tb.AddItem(LBL, 220, 140, 100, 9, kIdTopPLabel, STATIC_CLS,
               caption(kIdTopPLabel));
    tb.AddItem(EDT, 324, 137, 88, 13, kIdTopP, EDIT_CLS, L"");
    tb.AddItem(LBL, 8, 158, 120, 9, kIdTopKLabel, STATIC_CLS,
               caption(kIdTopKLabel));
    tb.AddItem(EDT, 132, 155, 80, 13, kIdTopK, EDIT_CLS, L"");
    tb.AddItem(LBL, 220, 158, 100, 9, kIdRepPenaltyLabel, STATIC_CLS,
               caption(kIdRepPenaltyLabel));
    tb.AddItem(EDT, 324, 155, 88, 13, kIdRepPenalty, EDIT_CLS, L"");
    // The honest applicability row (three states, SyncSamplingStatus).
    tb.AddItem(LBL, 8, 176, 404, 18, kIdSamplingStatus, STATIC_CLS, L"");
    tb.AddItem(BTN, 8, 200, 190, 16, kIdOpenConfigFolder, BTN_CLS,
               caption(kIdOpenConfigFolder));
    tb.AddItem(BTN, 204, 200, 190, 16, kIdCheckUpdates, BTN_CLS,
               caption(kIdCheckUpdates));
    tb.AddItem(BTN, 8, 219, 404, 16, kIdSystemPromptEditor, BTN_CLS,
               caption(kIdSystemPromptEditor));
    tb.AddItem(LBL, 8, 239, 404, 10, kIdSystemPromptStatus, STATIC_CLS, L"");
    // hub-interaction: the DESTRUCTIVE reset moved out of the 2x2 action
    // grid into its own danger zone - a permanent scope sentence above it,
    // a parent-painted danger frame + separator around it (position + label
    // + frame, never color alone). The cheat-sheet button left for General.
    // 261129_0200 (Proposal B unit 4, S5): the scope sentence carries its OWN
    // non-question copy (SettingsResetScope). It used to reuse
    // SettingsResetConfirmBody - the MODAL confirmation question - so the
    // standing label read "... 계속할까요?" with nothing to answer.
    tb.AddItem(LBL, 8, 218, 404, 20, kIdResetScopeLabel, STATIC_CLS,
               caption(kIdResetScopeLabel));
    tb.AddItem(BTN, 8, 242, 190, 16, kIdResetDefaults, BTN_CLS,
               caption(kIdResetDefaults));

    // ---- footer (always visible: HubControlTab -> -1, so the page switch
    // never touches them and they must carry WS_VISIBLE themselves) ----------
    // 261205_0002 (designer heart-links): the heart/support button sits
    // immediately LEFT of [확인]/IDOK (x 144..264, 8 DLU gutter) and opens
    // the shared support URL (ui::kSupportLinkUrl, support_link.hpp) through
    // the same validated ShellExecuteW path the About links use. The caption
    // discloses Gumroad at the affordance and carries no 'donation' wording.
    tb.AddItem(BTN | WS_VISIBLE, 144, 288, 120, 14, kIdSupportEmebala, BTN_CLS,
               caption(kIdSupportEmebala));
    tb.AddItem(BTN | WS_VISIBLE | BS_DEFPUSHBUTTON, 272, 288, 64, 14, IDOK,
               BTN_CLS, caption(IDOK));
    tb.AddItem(BTN | WS_VISIBLE, 344, 288, 64, 14, IDCANCEL, BTN_CLS,
               caption(IDCANCEL));
}

namespace {
void RefreshLivePromptEditorBuiltinIdentity(const BuiltinModelIdentity& id);
void RefreshLivePromptEditorModelDisplays(const HubRuntimeState& runtime);
} // namespace

void OpenSystemPromptEditorForTest(HWND hub) {
    if (settings_hub::g_live == nullptr || settings_hub::g_live->hwnd != hub) return;
    CreateSystemPromptEditorForTest(
        *settings_hub::g_live->config,
        settings_hub::g_live->system_prompt_actions,
        settings_hub::ResolveHubDefaultPromptScope(hub, settings_hub::g_live->config),
        hub, {});
}

void SetHubActions(HubActions actions) {
    settings_hub::g_actions = std::move(actions);
}

const HubActions& GetHubActions() {
    return settings_hub::g_actions;
}

HWND CreateSettingsHubForTest(AppConfig& config, const HubRuntimeState& runtime,
                              HWND parent) {
    using namespace settings_hub;

    // Single instance: a live hub is returned as-is (the production open
    // re-focuses it; the headless seam just needs THE window).
    if (g_live != nullptr && g_live->hwnd != nullptr &&
        ::IsWindow(g_live->hwnd)) {
        return g_live->hwnd;
    }

    static HubDialogState state; // modeless lifetime (see g_live's note)
    state = HubDialogState{};
    state.config = &config;
    state.actions = g_actions; // deep copy: a later SetHubActions cannot swap it
    state.system_prompt_actions.save_config = state.actions.save_config;
    state.system_prompt_actions.openai_model_display = runtime.openai_model_display;
    state.system_prompt_actions.user_gguf_model_display = runtime.user_gguf_model_display;
    state.system_prompt_actions.local_model_identity = runtime.local_model_identity;
    state.system_prompt_actions.has_local_model_identity = true;
    state.system_prompt_actions.after_apply = [&config](const SystemPromptEditorDraft&) {
        RefreshDerivedLabels(g_live->hwnd, config);
    };
    state.runtime = runtime;
    state.seed = MakeHubDraft(config, runtime);
    state.hwnd = nullptr;
    // fix-r1 (R1-08): a sync failure is sticky only for ONE hub lifetime.
    g_sampling_sync_failed = false;
    // final-completion (R2-15 caption): the config save-failure caption is
    // sticky for ONE hub lifetime too.
    g_config_save_failed = false;

    TemplateBuilder tb;
    tb.Begin(I18n::Get(StringId::SettingsHubTitle), kHubWidthDlu, kHubHeightDlu,
             kHubItemCount);
    BuildSettingsHubTemplate(tb);

    HWND dlg = ::CreateDialogIndirectParamW(
        ::GetModuleHandleW(nullptr), tb.Get(), parent, SettingsHubDialogProc,
        reinterpret_cast<LPARAM>(&state));
    if (dlg == nullptr) {
        DIAG_F("UI/SettingsHub/011: CreateDialogIndirectParamW failed (GLE %lu)\n",
               ::GetLastError());
        return nullptr;
    }
    // The shared TemplateBuilder carries WS_VISIBLE in the template style (the
    // modal-dialog precedent), so the seam hides the window IMMEDIATELY: a
    // headless caller must never touch the visible desktop (AGENTS.md §10).
    // OpenSettingsHub shows it right after this returns.
    ::ShowWindow(dlg, SW_HIDE);
    return dlg;
}

void OpenSettingsHub(AppConfig& config, const HubRuntimeState& runtime,
                     HWND parent) {
    using namespace settings_hub;

    // Single instance: a second open refreshes runtime identity/labels and
    // re-focuses the live window instead of stacking a twin or dropping state.
    if (g_live != nullptr && g_live->hwnd != nullptr &&
        ::IsWindow(g_live->hwnd)) {
        g_live->runtime = runtime;
        g_live->system_prompt_actions.openai_model_display = runtime.openai_model_display;
        g_live->system_prompt_actions.user_gguf_model_display = runtime.user_gguf_model_display;
        g_live->system_prompt_actions.local_model_identity = runtime.local_model_identity;
        g_live->system_prompt_actions.has_local_model_identity = true;
        RefreshLiveSettingsHubModelIdentity(runtime.local_model_identity);
        ::ShowWindow(g_live->hwnd, SW_SHOW);
        ::SetForegroundWindow(g_live->hwnd);
        return;
    }

    HWND dlg = CreateSettingsHubForTest(config, runtime, parent);
    if (dlg == nullptr) {
        return;
    }
    ::ShowWindow(dlg, SW_SHOW);
    ::SetForegroundWindow(dlg);
}

void RefreshLiveSettingsHubModelIdentity(const emebalachat::BuiltinModelIdentity& id) {
    using namespace settings_hub;
    if (g_live != nullptr && g_live->hwnd != nullptr && ::IsWindow(g_live->hwnd)) {
        g_live->runtime.local_model_identity = id;
        g_live->system_prompt_actions.local_model_identity = id;
        g_live->system_prompt_actions.has_local_model_identity = true;
        g_live->system_prompt_actions.openai_model_display =
            g_live->runtime.openai_model_display;
        g_live->system_prompt_actions.user_gguf_model_display =
            g_live->runtime.user_gguf_model_display;
        UpdateActiveEngineComboLocalLabel(g_live->hwnd, id);
        RefreshHubComboLayout(g_live->hwnd);
        if (g_live->config != nullptr) {
            RefreshHubDerived(g_live->hwnd, *g_live->config);
        }
    }
    RefreshLivePromptEditorBuiltinIdentity(id);
    if (g_live != nullptr) {
        RefreshLivePromptEditorModelDisplays(g_live->runtime);
    }
}

bool TrySettingsHubIsDialogMessage(MSG& msg) {
    using namespace settings_hub;
    if (TrySystemPromptEditorIsDialogMessage(msg)) return true;
    // fix-r1 (R1-01): the modeless prefilter. Only the LIVE hub claims
    // dialog semantics; with no hub (or a dead hwnd) the answer is false and
    // the caller's native Translate/Dispatch path is untouched.
    if (g_live == nullptr || g_live->hwnd == nullptr ||
        !::IsWindow(g_live->hwnd)) {
        return false;
    }
    return ::IsDialogMessageW(g_live->hwnd, &msg) != FALSE;
}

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
    case spcore::Winner::Builtin: return I18n::Get(StringId::SystemPromptModeBuiltin);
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

std::wstring SystemPromptBuiltinPanelText(const AppConfig& config,
                                          SystemPromptScope scope) {
    const spcore::ProfileInput profile = PromptActiveProfile(config);
    const spcore::View view = spcore::BuildView(PromptCoreInput(config, scope, &profile));
    std::wstring out;
    if (view.route_dependent) {
        out = I18n::Get(StringId::SystemPromptScopeOpenAi);
        out += L"\r\n" + I18n::Get(StringId::SystemPromptSchematicTag);
        out += L"\r\n" + ToUtf16(view.openai_branch.builtin_schematic_openai);
        out += L"\r\n\r\n" + I18n::Get(StringId::SystemPromptScopeLocal);
        out += L"\r\n" + I18n::Get(StringId::SystemPromptBuiltinNoSystem);
        out += L"\r\n" + I18n::Get(StringId::SystemPromptOfficialRefHeader);
        out += L"\r\n" + ToUtf16(view.local_branch.official_hymt3_reference);
        out += L"\r\n\r\n" + I18n::Get(StringId::SystemPromptScopeUserGguf);
        out += L"\r\n" + I18n::Get(StringId::SystemPromptUserGgufNoTemplate);
        out += L"\r\n\r\n" + I18n::Get(StringId::SystemPromptGoogleNotApplicable);
        out += L"\r\n" + I18n::Get(StringId::SystemPromptHostUnsupported);
        return out;
    }
    if (scope == SystemPromptScope::kOpenAi) {
        out = I18n::Get(StringId::SystemPromptSchematicTag);
        out += L"\r\n" + ToUtf16(view.builtin_schematic_openai);
        out += L"\r\n\r\n" + I18n::Get(StringId::SystemPromptGoogleNotApplicable);
        return out;
    }
    if (scope == SystemPromptScope::kUserGguf) {
        out = I18n::Get(StringId::SystemPromptBuiltinNoSystem);
        out += L"\r\n" + I18n::Get(StringId::SystemPromptUserGgufNoTemplate);
        out += L"\r\n\r\n" + I18n::Get(StringId::SystemPromptGoogleNotApplicable);
        out += L"\r\n" + I18n::Get(StringId::SystemPromptHostUnsupported);
        return out;
    }
    out = I18n::Get(StringId::SystemPromptBuiltinNoSystem);
    out += L"\r\n\r\n" + I18n::Get(StringId::SystemPromptOfficialRefHeader);
    out += L"\r\n" + ToUtf16(view.official_hymt3_reference);
    out += L"\r\n\r\n" + I18n::Get(StringId::SystemPromptGoogleNotApplicable);
    out += L"\r\n" + I18n::Get(StringId::SystemPromptHostUnsupported);
    return out;
}

std::wstring SystemPromptEffectivePanelText(const AppConfig& config,
                                            const SystemPromptEditorDraft* draft,
                                            SystemPromptScope scope) {
    if (scope < SystemPromptScope::kCommon ||
        scope >= SystemPromptScope::kCount) {
        return {};
    }
    const spcore::ProfileInput profile = PromptActiveProfile(config);
    spcore::ViewInput in = PromptCoreInput(config, scope, &profile);
    const std::size_t index = static_cast<std::size_t>(scope);
    if (draft != nullptr && index < draft->scope.size()) {
        in.draft_present = true;
        in.draft = draft->scope[index];
    }
    const spcore::View view = spcore::BuildView(in);
    if (view.applicability == spcore::Applicability::NotApplicable) {
        return I18n::Get(StringId::SystemPromptGoogleNotApplicable);
    }
    std::wstring out = settings_hub::PromptReplaceTokenOnce(
        I18n::Get(StringId::SystemPromptEffective), L"{s}", PromptWinnerLabel(view));
    // 261207_0001 CR-GLM-04: the `<source>` preview token is a SAMPLE
    // STAND-IN, not literal wire content. Label it with the established
    // explanatory tag so the "actual effective preview" panels cannot be
    // read as literal request bytes.
    const auto append_user_role = [&out](const std::wstring& body) {
        out += body;
        if (body == L"<source>") {
            out += L" ";
            out += I18n::Get(StringId::SystemPromptSchematicTag);
        }
    };
    out += L"\r\n";
    out += I18n::Get(StringId::SystemPromptModeLabel);
    out += L": ";
    out += PromptModeLabel(view.mode);
    out += L" · ";
    out += settings_hub::ComposePairSummary(config.type_source_language,
                                            config.type_target_language);
    out += L" · ";
    out += ToUtf16(in.preview_source_text);
    if (view.invalid) {
        out += L"\r\n\r\n";
        out += I18n::Get(StringId::SystemPromptInvalidHint);
        return out;
    }
    out += L"\r\n\r\n";
    if (view.route_dependent) {
        out += I18n::Get(StringId::SystemPromptScopeOpenAi);
        if (view.openai_branch.invalid) {
            out += L"\r\n" + I18n::Get(StringId::SystemPromptInvalidHint);
        } else {
            out += L"\r\nsystem: ";
            out += view.openai_branch.effective_includes_system
                ? ToUtf16(view.openai_branch.effective_system_role_text)
                : I18n::Get(StringId::SystemPromptNoSystemShort);
            out += L"\r\nuser: ";
            append_user_role(ToUtf16(view.openai_branch.effective_user_role_text));
        }
        out += L"\r\n\r\n" + I18n::Get(StringId::SystemPromptScopeLocal);
        out += L" / " + I18n::Get(StringId::SystemPromptScopeUserGguf);
        if (view.local_branch.invalid) {
            out += L"\r\n" + I18n::Get(StringId::SystemPromptInvalidHint);
        } else {
            out += L"\r\nsystem: ";
            out += view.local_branch.effective_includes_system
                ? ToUtf16(view.local_branch.effective_system_role_text)
                : I18n::Get(StringId::SystemPromptNoSystemShort);
            out += L"\r\nuser: ";
            out += view.local_branch.effective_user_role_text.empty()
                ? I18n::Get(StringId::SystemPromptUserGgufNoTemplate)
                : ToUtf16(view.local_branch.effective_user_role_text);
            if (view.local_branch.host_caveat) {
                out += L"\r\n\r\n" + I18n::Get(StringId::SystemPromptHostUnsupported);
            }
            out += L"\r\n\r\n" + I18n::Get(StringId::SystemPromptUserGgufNoTemplate);
        }
        return out;
    }
    out += L"system: ";
    out += view.effective_includes_system
        ? ToUtf16(view.effective_system_role_text)
        : I18n::Get(StringId::SystemPromptNoSystemShort);
    out += L"\r\nuser: ";
    if (!view.effective_user_role_text.empty()) {
        append_user_role(ToUtf16(view.effective_user_role_text));
    } else if (view.user_gguf_model_dependent) {
        out += I18n::Get(StringId::SystemPromptUserGgufNoTemplate);
    } else {
        append_user_role(ToUtf16(in.preview_source_text));
    }
    if (view.host_caveat) {
        out += L"\r\n\r\n";
        out += I18n::Get(StringId::SystemPromptHostUnsupported);
    }
    if (view.user_gguf_model_dependent && !view.effective_user_role_text.empty()) {
        out += L"\r\n\r\n";
        out += I18n::Get(StringId::SystemPromptUserGgufNoTemplate);
    }
    return out;
}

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
    const spcore::View view = spcore::BuildView(PromptCoreInput(config, scope, &profile));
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
using settings_hub::PromptSetCtrlText;

struct PromptDialogState {
    AppConfig* config = nullptr;
    SystemPromptEditorActions actions;
    SystemPromptEditorDraft seed;
    SystemPromptEditorDraft draft;
    SystemPromptScope scope = SystemPromptScope::kCommon;
    HWND hwnd = nullptr;
    bool syncing = false;
    int active_tab = kPromptTabEdit;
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

PromptDialogState g_prompt;
bool g_prompt_chrome_guard = false;

COLORREF PromptGdiColor(UINT32 rgb) {
    return static_cast<COLORREF>(((rgb & 0xFF0000) >> 16) |
                                 (rgb & 0x00FF00) |
                                 ((rgb & 0x0000FF) << 16));
}

ui::chrome::DarkDialogBrushes& PromptDarkBrushes() {
    static ui::chrome::DarkDialogBrushes brushes;
    return brushes;
}

std::wstring PromptEditText() {
    const int count = ::GetWindowTextLengthW(::GetDlgItem(g_prompt.hwnd, kIdPromptEdit));
    std::wstring text(static_cast<std::size_t>(count), L'\0');
    if (count > 0) {
        ::GetWindowTextW(::GetDlgItem(g_prompt.hwnd, kIdPromptEdit), text.data(), count + 1);
    }
    return text;
}

std::string PromptActiveEngineToken() {
    if (settings_hub::g_live != nullptr && settings_hub::g_live->hwnd != nullptr &&
        ::IsWindow(settings_hub::g_live->hwnd)) {
        if (HWND combo = ::GetDlgItem(settings_hub::g_live->hwnd, settings_hub::kIdActiveEngineCombo)) {
            const int idx = static_cast<int>(::SendMessageW(combo, CB_GETCURSEL, 0, 0));
            const std::string_view token = settings_hub::HubEngineTokenAt(idx);
            if (!token.empty()) return std::string(token);
        }
    }
    if (g_prompt.config != nullptr) return g_prompt.config->engine_type;
    return {};
}

void PromptSyncModeComboLabels(HWND dlg, SystemPromptScope scope) {
    HWND combo = ::GetDlgItem(dlg, kIdPromptModeCombo);
    if (combo == nullptr) return;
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
    HWND combo = ::GetDlgItem(dlg, kIdPromptModeCombo);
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

std::wstring PromptPresetComboSlotLabel(std::size_t slot,
                                        const SystemPromptPresetEntry& entry) {
    std::wstring label = std::to_wstring(slot + 1) + L": ";
    if (entry.invalid) {
        label += I18n::Get(StringId::SystemPromptInvalidShort);
    } else if (entry.text.empty() && entry.name.empty()) {
        label += I18n::Get(StringId::SystemPromptPresetEmpty);
    } else if (entry.name.empty()) {
        label += I18n::Get(StringId::SystemPromptPresetUnnamed);
    } else {
        label += ToUtf16(entry.name);
    }
    return label;
}

void PromptSyncPresetCombo(HWND dlg) {
    HWND combo = ::GetDlgItem(dlg, kIdPromptPresetCombo);
    if (combo == nullptr || g_prompt.config == nullptr) return;
    if (g_prompt.selected_preset_slot < 0 ||
        g_prompt.selected_preset_slot >= static_cast<int>(kSystemPromptPresetSlots)) {
        g_prompt.selected_preset_slot = 0;
    }
    std::wstring wanted[kSystemPromptPresetSlots];
    for (std::size_t slot = 0; slot < kSystemPromptPresetSlots; ++slot) {
        wanted[slot] = PromptPresetComboSlotLabel(
            slot, g_prompt.config->system_prompt_presets[slot]);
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
    if (changed || cur_sel != g_prompt.selected_preset_slot) {
        ::SendMessageW(combo, CB_SETCURSEL,
                       static_cast<WPARAM>(g_prompt.selected_preset_slot), 0);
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

std::wstring PromptStatusText(PromptStatusReason reason) {
    switch (reason) {
    case PromptStatusReason::BankInvalid:
    case PromptStatusReason::ScopeInvalid:
        return I18n::Get(StringId::SystemPromptInvalidHint);
    case PromptStatusReason::OverCapLoaded:
        return SystemPromptLoadTruncationText(*g_prompt.config, g_prompt.draft);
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

PromptStatusReason PromptErrorStatusReason(const SystemPromptEditorDraft& draft) {
    if (g_prompt.config->HasInvalidSystemPromptPresets()) {
        return PromptStatusReason::BankInvalid;
    }
    const std::size_t index = static_cast<std::size_t>(g_prompt.scope);
    if (index >= draft.scope.size() || draft.scope[index].mode == SystemPromptMode::Invalid) {
        return PromptStatusReason::ScopeInvalid;
    }
    if (!SystemPromptLoadTruncationText(*g_prompt.config, draft).empty()) {
        return PromptStatusReason::OverCapLoaded;
    }
    for (const auto& state : draft.scope) {
        if (state.mode == SystemPromptMode::Custom &&
            SystemPromptUtf16Units(state.text) > kSystemPromptUiCharCap) {
            return PromptStatusReason::TooLong;
        }
    }
    return PromptStatusReason::None;
}

void PromptWriteStatus(HWND dlg, std::wstring text) {
    PromptSetCtrlText(dlg, kIdPromptStatus, text);
}

void PromptSetStatus(HWND dlg, PromptStatusReason reason) {
    PromptWriteStatus(dlg, PromptStatusText(reason));
}

void PromptRefreshStatus(HWND dlg) {
    PromptSetStatus(dlg, PromptErrorStatusReason(g_prompt.draft));
}

void PromptRefreshTruth(HWND dlg) {
    const std::size_t index = static_cast<std::size_t>(g_prompt.scope);
    if (index >= g_prompt.draft.scope.size() || g_prompt.config == nullptr) return;
    const SystemPromptScopeState state = g_prompt.draft.scope[index];
    const std::string active_engine = PromptActiveEngineToken();
    // 261207_0001 SR-DS-L2: the plaintext/per-request disclosure is
    // CONDITIONAL for Google. Google never receives the prompt, so when the
    // Google engine is active the disclosure carries the explicit Google
    // non-applicability note; the full no-secrets warning is shown verbatim
    // in every case and is never weakened.
    PromptSetCtrlText(dlg, kIdPromptWarning,
        active_engine == "google"
            ? I18n::Get(StringId::SystemPromptPlaintextWarning) + L"\r\n" +
                  I18n::Get(StringId::SystemPromptGoogleNotApplicable)
            : I18n::Get(StringId::SystemPromptPlaintextWarning));
    const bool dirty = !SystemPromptDraftsEqual(g_prompt.draft, g_prompt.seed);
    if (dirty) {
        g_prompt.applied_clean = false;
    }

    // Tab 0 compact summary + draft marker + mode hint + preset selector
    PromptSetCtrlText(dlg, kIdPromptSummary,
        SystemPromptCompactSummaryLine(*g_prompt.config, g_prompt.scope, active_engine));
    PromptSetCtrlText(dlg, kIdPromptDraftMarker,
                      dirty ? I18n::Get(StringId::SystemPromptUnsavedDraft)
                            : std::wstring());
    PromptSetCtrlText(dlg, kIdPromptModeHint, PromptModeHintText(state.mode));
    PromptSetCtrlText(dlg, kIdPromptPresetProvenance,
        SystemPromptPresetProvenanceText(*g_prompt.config, g_prompt.draft,
                                         g_prompt.scope,
                                         g_prompt.preset_origin[index]));
    PromptSyncPresetCombo(dlg);
    const std::size_t sel_slot =
        static_cast<std::size_t>(g_prompt.selected_preset_slot);
    const SystemPromptPresetEntry& selected_entry =
        g_prompt.config->system_prompt_presets[sel_slot];
    const bool loadable = !selected_entry.invalid && !selected_entry.text.empty();
    PromptSetCtrlEnabled(dlg, kIdPromptPresetLoad, loadable);
    PromptSetCtrlEnabled(dlg, kIdPromptPresetSave, true);
    PromptSetCtrlEnabled(dlg, kIdPromptPresetClear, true);

    // Tab 1 read-only panels (always reflect SAVED effective state, never unsaved draft)
    PromptSetCtrlText(dlg, kIdPromptBuiltinPanel,
        SystemPromptBuiltinPanelText(*g_prompt.config, g_prompt.scope));
    std::wstring effective_panel =
        SystemPromptEffectivePanelText(*g_prompt.config, nullptr, g_prompt.scope);
    if (active_engine == "google") {
        effective_panel = I18n::Get(StringId::SystemPromptGoogleNotApplicable) +
                          L"\r\n\r\n" + effective_panel;
    }
    PromptSetCtrlText(dlg, kIdPromptEffective, effective_panel);

    std::wstring inspect;
    auto append_slot_inspect = [&](std::size_t slot, bool is_selected, bool first) {
        const SystemPromptPresetEntry& entry =
            g_prompt.config->system_prompt_presets[slot];
        if (!first) inspect += L"\r\n\r\n";
        if (is_selected) inspect += L"\u25B6 ";
        const std::wstring name = entry.invalid
            ? I18n::Get(StringId::SystemPromptInvalidShort)
            : (entry.text.empty() && entry.name.empty())
                ? I18n::Get(StringId::SystemPromptPresetEmpty)
                : entry.name.empty()
                    ? I18n::Get(StringId::SystemPromptPresetUnnamed)
                    : ToUtf16(entry.name);
        inspect += PromptReplaceTokenOnce(
            PromptReplaceTokenOnce(I18n::Get(StringId::SystemPromptPresetInspectHead),
                                   L"{i}", std::to_wstring(slot + 1)),
            L"{n}", name);
        inspect += L"\r\n";
        inspect += entry.invalid
            ? I18n::Get(StringId::SystemPromptInvalidHint)
            : (entry.text.empty() ? I18n::Get(StringId::SystemPromptPresetEmpty)
                                  : ToUtf16(entry.text));
    };
    append_slot_inspect(sel_slot, true, true);
    for (std::size_t slot = 0; slot < kSystemPromptPresetSlots; ++slot) {
        if (slot == sel_slot) continue;
        append_slot_inspect(slot, false, false);
    }
    PromptSetCtrlText(dlg, kIdPromptPresetInspect, inspect);

    // Footer Close/Cancel flip + status
    PromptSetCtrlText(dlg, kIdPromptCancel,
        I18n::Get((g_prompt.applied_clean && !dirty)
                      ? StringId::SystemPromptCloseBtn
                      : StringId::DialogCancel));
    PromptRefreshStatus(dlg);
}

void PromptRefreshModelLine(HWND dlg) {
    if (HWND model = ::GetDlgItem(dlg, kIdPromptModelLine)) {
        std::wstring model_text;
        if (g_prompt.scope == SystemPromptScope::kOpenAi) {
            model_text = ToUtf16(g_prompt.openai_model_display.empty()
                ? ResolveOpenAiModelDisplay(*g_prompt.config)
                : g_prompt.openai_model_display);
        } else if (g_prompt.scope == SystemPromptScope::kUserGguf) {
            // 261207_0001 SR-DS-L3: the User-GGUF row NEVER reads the
            // built-in raw-stem fallback (g_prompt.model_display). An empty
            // user display shows the neutral user-model label instead, so a
            // built-in Hy-MT3/Hy-MT2 stem can never be mislabeled as the
            // user model by a default/future caller.
            if (!g_prompt.user_gguf_model_display.empty()) {
                model_text = ToUtf16(g_prompt.user_gguf_model_display);
            } else {
                model_text = I18n::Get(StringId::MenuEngineUserGguf);
            }
        } else if (g_prompt.scope == SystemPromptScope::kLocal) {
            if (g_prompt.has_local_model_identity) {
                model_text = emebalachat::FormatPromptModelLine(g_prompt.local_model_identity);
            } else if (!g_prompt.model_display.empty()) {
                model_text = ToUtf16(g_prompt.model_display);
            } else {
                model_text = emebalachat::FormatPromptModelLine(g_prompt.local_model_identity);
            }
        }
        PromptSetCtrlText(dlg, kIdPromptModelLine, model_text);
        const bool show = (g_prompt.active_tab == kPromptTabEdit) && !model_text.empty();
        ::ShowWindow(model, show ? SW_SHOW : SW_HIDE);
    }
}

void CreatePromptTabStrip(HWND dlg) {
    INITCOMMONCONTROLSEX icc = {};
    icc.dwSize = sizeof(icc);
    icc.dwICC = ICC_TAB_CLASSES;
    ::InitCommonControlsEx(&icc);

    RECT rc = kPromptTabStripDlu;
    ::MapDialogRect(dlg, &rc);
    HWND tab = ::CreateWindowExW(
        0, WC_TABCONTROLW, L"",
        WS_CHILD | WS_VISIBLE | WS_TABSTOP, rc.left, rc.top,
        rc.right - rc.left, rc.bottom - rc.top, dlg,
        reinterpret_cast<HMENU>(static_cast<INT_PTR>(kIdPromptTab)),
        ::GetModuleHandleW(nullptr), nullptr);
    if (tab == nullptr) {
        DIAG_F("UI/SystemPrompt/001: tab strip creation failed (GLE %lu)\n",
               ::GetLastError());
        return;
    }
    if (HFONT font = reinterpret_cast<HFONT>(
            ::SendMessageW(dlg, WM_GETFONT, 0, 0))) {
        ::SendMessageW(tab, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
    }
    for (int i = 0; i < kPromptTabCount; ++i) {
        const std::wstring caption = I18n::Get(PromptTabCaptionId(i));
        TCITEMW item = {};
        item.mask = TCIF_TEXT;
        item.pszText = const_cast<wchar_t*>(caption.c_str());
        ::SendMessageW(tab, TCM_INSERTITEMW, static_cast<WPARAM>(i),
                       reinterpret_cast<LPARAM>(&item));
    }
    ::SendMessageW(tab, TCM_SETCURSEL, 0, 0);
    ::SetWindowPos(tab, HWND_TOP, 0, 0, 0, 0,
                   SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
}

void ShowPromptTab(HWND dlg, int tab) {
    const int active = (tab == kPromptTabStatus) ? kPromptTabStatus : kPromptTabEdit;
    g_prompt.active_tab = active;
    for (std::size_t i = 0; i < kPromptPageControlCount; ++i) {
        const WORD id = kPromptPageControlIds[i];
        if (id == kIdPromptModelLine) continue;
        if (HWND ctrl = ::GetDlgItem(dlg, id)) {
            ::ShowWindow(ctrl, PromptChildVisibleOnTab(id, active) ? SW_SHOW : SW_HIDE);
        }
    }
    PromptRefreshModelLine(dlg);
    if (active == kPromptTabStatus) {
        PromptRefreshTruth(dlg);
    }
    ::InvalidateRect(dlg, nullptr, TRUE);
}

void PromptRevealTab0AndFocus(HWND dlg, int ctrl_id) {
    if (g_prompt.active_tab != kPromptTabEdit) {
        if (HWND tab = ::GetDlgItem(dlg, kIdPromptTab)) {
            TabCtrl_SetCurSel(tab, kPromptTabEdit);
        }
        ShowPromptTab(dlg, kPromptTabEdit);
    }
    if (HWND ctrl = ::GetDlgItem(dlg, ctrl_id)) {
        ::SetFocus(ctrl);
    }
}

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

void PromptRefresh(HWND dlg) {
    if (g_prompt.syncing) return;
    g_prompt.syncing = true;
    const std::size_t index = static_cast<std::size_t>(g_prompt.scope);
    if (index >= g_prompt.draft.scope.size()) {
        g_prompt.syncing = false;
        PromptRefreshStatus(dlg);
        return;
    }
    const SystemPromptScopeState& state = g_prompt.draft.scope[index];
    ::SendMessageW(::GetDlgItem(dlg, kIdPromptScope), CB_SETCURSEL,
                   static_cast<WPARAM>(index), 0);
    PromptSyncModeComboLabels(dlg, g_prompt.scope);
    PromptSelectMode(dlg, state.mode);
    PromptRefreshModelLine(dlg);
    PromptSetCtrlText(dlg, kIdPromptEdit, ToUtf16(state.text));
    PromptSetCtrlEnabled(dlg, kIdPromptEdit, state.mode == SystemPromptMode::Custom);
    PromptSetCtrlText(dlg, kIdPromptCounter, PromptReplaceTokenOnce(
        I18n::Get(StringId::SystemPromptCounter), L"{n}",
        std::to_wstring(SystemPromptUtf16Units(state.text))));
    PromptRefreshTruth(dlg);
    ::RedrawWindow(dlg, nullptr, nullptr, RDW_INVALIDATE | RDW_ALLCHILDREN);
    g_prompt.syncing = false;
}

void PromptReadCurrent(HWND dlg) {
    if (g_prompt.syncing) return;
    const std::size_t index = static_cast<std::size_t>(g_prompt.scope);
    if (index >= g_prompt.draft.scope.size()) return;
    const int mode_sel = static_cast<int>(::SendMessageW(
        ::GetDlgItem(dlg, kIdPromptModeCombo), CB_GETCURSEL, 0, 0));
    SystemPromptMode mode = SystemPromptMode::Inherit;
    if (mode_sel >= 0 && mode_sel <= 3) {
        mode = static_cast<SystemPromptMode>(mode_sel);
    } else if (g_prompt.draft.scope[index].mode == SystemPromptMode::Invalid ||
               g_prompt.draft.scope[index].mode > SystemPromptMode::Invalid) {
        mode = SystemPromptMode::Invalid;
    }
    const std::wstring text = PromptEditText();
    const std::string utf8 = ToUtf8(text);
    // 261203_0001 SP-3a designer F1 (sp-ui-r1): the read-back is the UNFOLDED
    // UI state - the Custom+"" -> Empty fold belongs to the explicit apply
    // (PromptApply), so the mode the user selected is never re-rendered as
    // Empty with a greyed-out edit before then.
    g_prompt.draft.scope[index] = SystemPromptStateFromUiText(utf8, mode);
    PromptSetCtrlText(dlg, kIdPromptCounter, PromptReplaceTokenOnce(
        I18n::Get(StringId::SystemPromptCounter), L"{n}", std::to_wstring(text.size())));
    PromptSetCtrlEnabled(dlg, kIdPromptEdit, mode == SystemPromptMode::Custom);
    PromptRefreshTruth(dlg);
}

void PromptApply(HWND dlg) {
    PromptReadCurrent(dlg);
    const std::size_t current_index = static_cast<std::size_t>(g_prompt.scope);
    if (current_index >= g_prompt.draft.scope.size()) {
        PromptRevealTab0AndFocus(dlg, kIdPromptModeCombo);
        PromptSetStatus(dlg, PromptStatusReason::ScopeInvalid);
        return;
    }
    const bool current_invalid = g_prompt.draft.scope[current_index].mode == SystemPromptMode::Invalid;
    // 261203_0001 SP-3a designer F1 (sp-ui-r1): the shared choke fold runs
    // ONLY here - the explicit apply (the SP-3b SpEditorClose parity). A
    // staged Custom+"" therefore commits as the explicit Empty, and never
    // folds on the read-back path before the user applies.
    SystemPromptEditorDraft folded = g_prompt.draft;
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
        const bool saved = g_prompt.actions.save_config
            ? g_prompt.actions.save_config(*g_prompt.config)
            : g_prompt.config->SaveToFile();
        (void)saved;
        PromptRefresh(dlg);
        PromptRevealTab0AndFocus(dlg, kIdPromptModeCombo);
        // 261205_0002 (U7): Invalid gets its own repair wording, not the
        // generic save-failure sentence.
        PromptSetStatus(dlg, PromptStatusReason::ScopeInvalid);
        return;
    }
    if (g_prompt.config->HasInvalidSystemPromptPresets()) {
        PromptRevealTab0AndFocus(dlg, kIdPromptPresetCombo);
        PromptSetStatus(dlg, PromptStatusReason::BankInvalid);
        return;
    }
    const PromptStatusReason err_reason = PromptErrorStatusReason(g_prompt.draft);
    if (err_reason != PromptStatusReason::None) {
        PromptRevealTab0AndFocus(
            dlg,
            err_reason == PromptStatusReason::ScopeInvalid ? kIdPromptModeCombo : kIdPromptEdit);
        PromptRefreshStatus(dlg);
        return;
    }
    if (SystemPromptDraftsEqual(folded, g_prompt.seed)) {
        g_prompt.draft = folded;
        g_prompt.applied_clean = true;
        PromptRefresh(dlg);
        PromptSetStatus(dlg, notice_fold ? PromptStatusReason::FoldedEmpty
                                         : PromptStatusReason::Saved);
        return;
    }
    const SystemPromptEditorDraft before = MakeSystemPromptEditorDraft(*g_prompt.config);
    if (g_prompt.config->HasInvalidSystemPromptPresets()) {
        PromptRevealTab0AndFocus(dlg, kIdPromptPresetCombo);
        PromptSetStatus(dlg, PromptStatusReason::BankInvalid);
        return;
    }
    const PromptStatusReason pre_save_err = PromptErrorStatusReason(g_prompt.draft);
    if (pre_save_err != PromptStatusReason::None) {
        PromptRevealTab0AndFocus(
            dlg,
            pre_save_err == PromptStatusReason::ScopeInvalid ? kIdPromptModeCombo : kIdPromptEdit);
        PromptRefreshStatus(dlg);
        return;
    }
    ApplySystemPromptDraft(*g_prompt.config, folded);
    const bool saved = g_prompt.actions.save_config
        ? g_prompt.actions.save_config(*g_prompt.config)
        : g_prompt.config->SaveToFile();
    if (!saved) {
        ApplySystemPromptDraft(*g_prompt.config, before);
        PromptRefresh(dlg);
        PromptRevealTab0AndFocus(dlg, kIdPromptApply);
        PromptSetStatus(dlg, PromptStatusReason::SaveFailed);
        return;
    }
    g_prompt.seed = folded;
    g_prompt.draft = folded;
    g_prompt.applied_clean = true;
    PromptRefresh(dlg);
    if (g_prompt.actions.after_apply) g_prompt.actions.after_apply(folded);
    PromptSetStatus(dlg, notice_fold ? PromptStatusReason::FoldedEmpty
                                     : PromptStatusReason::Saved);
}

// ---- 261205_0002 S7: the shared three-slot preset bank verbs ---------------
// Load copies text into the selected scope as a Custom draft (Apply required).
// Save/Clear persist the bank IMMEDIATELY as their own transaction and never
// touch the active scope; a failed persist rolls the slot back to its seed
// value and says so. Later bank edits never mutate a scope that loaded
// earlier (copy-in semantics — the draft owns its own bytes).

std::wstring PromptPresetToken(std::wstring text, int slot) {
    return PromptReplaceTokenOnce(std::move(text), L"{n}",
                                  std::to_wstring(slot + 1));
}

bool PromptConfirmSlotAction(int slot) {
    if (g_prompt.actions.confirm_overwrite) {
        return g_prompt.actions.confirm_overwrite(slot);
    }
    const std::wstring body =
        PromptPresetToken(I18n::Get(StringId::SystemPromptPresetOverwriteConfirm), slot);
    return ::MessageBoxW(g_prompt.hwnd, body.c_str(),
                         I18n::Get(StringId::SystemPromptEditorTitle).c_str(),
                         MB_YESNO | MB_ICONQUESTION) == IDYES;
}

// 261205_0002 fix round 2 (R2-03): the failed-write undo is ONE shared
// non-clearing verb (AppConfig::RollbackSystemPromptPreset) on both editors —
// the former inline PromptPresetRestore branches re-granted the
// container-repair privilege to an undo (R1-16's
// sibling class). Undo restores bytes AND damage flags, never lifts the gate.
bool PromptPresetPersistOrRollBack(
    int slot, const SystemPromptPresetSnapshot& before, const std::wstring& success) {
    const bool saved = g_prompt.actions.save_config
        ? g_prompt.actions.save_config(*g_prompt.config)
        : g_prompt.config->SaveToFile();
    if (!saved) {
        g_prompt.config->RollbackSystemPromptPreset(before);
    }
    PromptRefresh(g_prompt.hwnd);
    PromptWriteStatus(g_prompt.hwnd,
                      saved ? success
                            : PromptPresetToken(
                                  I18n::Get(StringId::SystemPromptPresetSaveFailed),
                                  slot));
    return saved;
}

void PromptPresetLoad(HWND dlg, int slot) {
    if (slot < 0 || slot >= static_cast<int>(kSystemPromptPresetSlots)) return;
    if (g_prompt.config == nullptr) return;
    const SystemPromptPresetEntry& entry =
        g_prompt.config->system_prompt_presets[static_cast<std::size_t>(slot)];
    if (entry.invalid || entry.text.empty()) return;
    PromptReadCurrent(dlg);
    const std::size_t index = static_cast<std::size_t>(g_prompt.scope);
    if (index >= g_prompt.draft.scope.size()) return;
    // Copy-in: the scope draft owns its own bytes from here on.
    g_prompt.draft.scope[index] =
        SystemPromptStateFromUiText(entry.text, SystemPromptMode::Custom);
    g_prompt.preset_origin[index] = slot;
    g_prompt.applied_clean = false;
    PromptRefresh(dlg);
}

void PromptPresetSave(HWND dlg, int slot) {
    if (slot < 0 || slot >= static_cast<int>(kSystemPromptPresetSlots)) return;
    if (g_prompt.config == nullptr) return;
    PromptReadCurrent(dlg);
    const std::wstring text = PromptEditText();
    if (text.size() > kSystemPromptUiCharCap) {
        PromptSetStatus(dlg, PromptStatusReason::TooLong);
        return;
    }
    const std::optional<SystemPromptPresetSnapshot> before =
        g_prompt.config->SnapshotSystemPromptPreset(static_cast<std::size_t>(slot));
    if (!before) return;
    const SystemPromptPresetEntry& before_entry = before->entry;
    const bool occupied = !before_entry.text.empty() || !before_entry.name.empty();
    if (occupied && !PromptConfirmSlotAction(slot)) return;
    SystemPromptPresetEntry entry;
    entry.name = before_entry.name.empty()
        ? ToUtf8(PromptPresetToken(
              I18n::Get(StringId::SystemPromptPresetDefaultName), slot))
        : before_entry.name;
    entry.text = ToUtf8(text);
    if (!g_prompt.config->SetSystemPromptPreset(static_cast<std::size_t>(slot), entry)) {
        PromptWriteStatus(dlg,
                          PromptPresetToken(
                              I18n::Get(StringId::SystemPromptPresetSaveFailed), slot));
        return;
    }
    PromptPresetPersistOrRollBack(
        slot, *before,
        PromptPresetToken(I18n::Get(StringId::SystemPromptPresetSaved), slot));
}

void PromptPresetClear(HWND dlg, int slot) {
    if (slot < 0 || slot >= static_cast<int>(kSystemPromptPresetSlots)) return;
    if (g_prompt.config == nullptr) return;
    const std::optional<SystemPromptPresetSnapshot> before =
        g_prompt.config->SnapshotSystemPromptPreset(static_cast<std::size_t>(slot));
    if (!before) return;
    const SystemPromptPresetEntry& before_entry = before->entry;
    const bool occupied = !before_entry.text.empty() || !before_entry.name.empty();
    if (occupied && !PromptConfirmSlotAction(slot)) return;
    if (!g_prompt.config->ClearSystemPromptPreset(static_cast<std::size_t>(slot))) {
        PromptWriteStatus(dlg,
                          PromptPresetToken(
                              I18n::Get(StringId::SystemPromptPresetSaveFailed), slot));
        return;
    }
    PromptPresetPersistOrRollBack(
        slot, *before,
        PromptPresetToken(I18n::Get(StringId::SystemPromptPresetCleared), slot));
}

INT_PTR CALLBACK SystemPromptDialogProc(HWND dlg, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_INITDIALOG: {
        g_prompt = *reinterpret_cast<PromptDialogState*>(lp);
        g_prompt.hwnd = dlg;
        g_prompt.active_tab = kPromptTabEdit;
        g_prompt.selected_preset_slot = 0;
        g_prompt.applied_clean = false;
        ::SetWindowLongPtrW(dlg, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(&g_prompt));
        if (HWND combo = ::GetDlgItem(dlg, kIdPromptScope)) {
            for (int i = 0; i < static_cast<int>(SystemPromptScope::kCount); ++i) {
                ::SendMessageW(combo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(
                    SystemPromptScopeLabel(static_cast<SystemPromptScope>(i)).c_str()));
            }
            ::SendMessageW(combo, CB_SETDROPPEDWIDTH, 260, 0);
        }
        if (HWND combo = ::GetDlgItem(dlg, kIdPromptModeCombo)) {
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
        if (HWND combo = ::GetDlgItem(dlg, kIdPromptPresetCombo)) {
            ::SendMessageW(combo, CB_SETDROPPEDWIDTH, 280, 0);
        }
        ::SendMessageW(::GetDlgItem(dlg, kIdPromptEdit), EM_SETLIMITTEXT,
                       kSystemPromptUiCharCap, 0);
        CreatePromptTabStrip(dlg);
        PromptRefresh(dlg);
        ShowPromptTab(dlg, kPromptTabEdit);
        const ui::ThemeTokens& t = ui::GetActiveTheme();
        PromptDarkBrushes().SetColors(PromptGdiColor(t.surface_card),
                                      PromptGdiColor(t.surface_elevated),
                                      PromptGdiColor(t.text_primary),
                                      PromptGdiColor(t.text_secondary));
        ui::chrome::ApplyDialogDarkChrome(dlg, PromptGdiColor(t.surface_canvas),
                                          PromptGdiColor(t.border_outer));
        ui::chrome::ApplyDarkExplorerThemeTree(dlg);
        return TRUE;
    }
    case WM_NOTIFY: {
        const LPNMHDR header = reinterpret_cast<LPNMHDR>(lp);
        if (header != nullptr && header->idFrom == kIdPromptTab &&
            static_cast<int>(header->code) == TCN_SELCHANGE) {
            const int selected = TabCtrl_GetCurSel(header->hwndFrom);
            ShowPromptTab(dlg, selected < 0 ? kPromptTabEdit : selected);
            return TRUE;
        }
        return FALSE;
    }
    case WM_COMMAND: {
        const WORD id = LOWORD(wp);
        const WORD code = HIWORD(wp);
        if (id == kIdPromptScope && code == CBN_SELCHANGE) {
            PromptReadCurrent(dlg);
            const int sel = static_cast<int>(::SendMessageW(::GetDlgItem(dlg, kIdPromptScope), CB_GETCURSEL, 0, 0));
            if (sel >= 0 && sel < static_cast<int>(SystemPromptScope::kCount)) {
                g_prompt.scope = static_cast<SystemPromptScope>(sel);
            }
            PromptRefresh(dlg);
            return TRUE;
        }
        if (id == kIdPromptModeCombo && code == CBN_SELCHANGE) {
            PromptReadCurrent(dlg);
            PromptRefresh(dlg);
            return TRUE;
        }
        if (id == kIdPromptPresetCombo && code == CBN_SELCHANGE) {
            const int sel = static_cast<int>(::SendMessageW(
                ::GetDlgItem(dlg, kIdPromptPresetCombo), CB_GETCURSEL, 0, 0));
            if (sel >= 0 && sel < static_cast<int>(kSystemPromptPresetSlots)) {
                g_prompt.selected_preset_slot = sel;
            }
            PromptRefreshTruth(dlg);
            return TRUE;
        }
        if (id == kIdPromptEdit && code == EN_CHANGE) {
            PromptReadCurrent(dlg);
            return TRUE;
        }
        if (code == BN_CLICKED) {
            if (id == kIdPromptPresetLoad) {
                PromptPresetLoad(dlg, g_prompt.selected_preset_slot);
                return TRUE;
            }
            if (id == kIdPromptPresetSave) {
                PromptPresetSave(dlg, g_prompt.selected_preset_slot);
                return TRUE;
            }
            if (id == kIdPromptPresetClear) {
                PromptPresetClear(dlg, g_prompt.selected_preset_slot);
                return TRUE;
            }
            if (id == kIdPromptApply) {
                PromptApply(dlg);
                return TRUE;
            }
            if (id == kIdPromptCancel || id == IDCANCEL) {
                ::DestroyWindow(dlg);
                return TRUE;
            }
        }
        if (id == IDOK) { PromptApply(dlg); return TRUE; }
        return FALSE;
    }
    case WM_CLOSE:
        ::DestroyWindow(dlg);
        return TRUE;
    case WM_CTLCOLORDLG:
    case WM_CTLCOLORSTATIC:
    case WM_CTLCOLORBTN:
    case WM_CTLCOLOREDIT:
    case WM_CTLCOLORLISTBOX: {
        if (ui::chrome::ShouldUseSystemHighContrastColors()) return FALSE;
        HBRUSH brush = PromptDarkBrushes().HandleCtlColor(
            msg, reinterpret_cast<HDC>(wp), reinterpret_cast<HWND>(lp));
        return brush ? reinterpret_cast<INT_PTR>(brush) : FALSE;
    }
    case WM_THEMECHANGED:
    case WM_SETTINGCHANGE: {
        if (g_prompt_chrome_guard) return TRUE;
        g_prompt_chrome_guard = true;
        const ui::ThemeTokens& t = ui::GetActiveTheme();
        PromptDarkBrushes().SetColors(PromptGdiColor(t.surface_card),
                                      PromptGdiColor(t.surface_elevated),
                                      PromptGdiColor(t.text_primary),
                                      PromptGdiColor(t.text_secondary));
        ui::chrome::ApplyDialogDarkChrome(dlg, PromptGdiColor(t.surface_canvas),
                                          PromptGdiColor(t.border_outer));
        ui::chrome::ApplyDarkExplorerThemeTree(dlg);
        ::RedrawWindow(dlg, nullptr, nullptr, RDW_INVALIDATE | RDW_ALLCHILDREN);
        g_prompt_chrome_guard = false;
        return TRUE;
    }
    case WM_PRINTCLIENT: {
        HDC dc = reinterpret_cast<HDC>(wp);
        RECT rc{};
        ::GetClientRect(dlg, &rc);
        HBRUSH bg = ::CreateSolidBrush(PromptGdiColor(ui::GetActiveTheme().surface_canvas));
        ::FillRect(dc, &rc, bg);
        ::DeleteObject(bg);
        return TRUE;
    }
    case WM_PRINT: {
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
    case WM_DESTROY:
        g_prompt.hwnd = nullptr;
        return TRUE;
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
using emebalachat::kIdPromptEffective;
using emebalachat::kIdPromptHint;
using emebalachat::kIdPromptModeCombo;
using emebalachat::kIdPromptModeHint;
using emebalachat::kIdPromptModeLabel;
using emebalachat::kIdPromptPresetActionHint;
using emebalachat::kIdPromptPresetClear;
using emebalachat::kIdPromptPresetCombo;
using emebalachat::kIdPromptPresetInspectLabel;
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
    const DWORD CMB = WS_CHILD | WS_TABSTOP | CBS_DROPDOWNLIST | WS_VSCROLL;
    const DWORD EDT = WS_CHILD | WS_TABSTOP | WS_BORDER |
                      ES_MULTILINE | ES_WANTRETURN | ES_AUTOVSCROLL | WS_VSCROLL;
    const DWORD ROE = WS_CHILD | WS_TABSTOP | WS_BORDER |
                      ES_MULTILINE | ES_READONLY | ES_AUTOVSCROLL | WS_VSCROLL;
    const WORD STATIC_CLS = 0x0082;
    const WORD BTN_CLS = 0x0080;
    const WORD EDIT_CLS = 0x0081;
    const WORD COMBO_CLS = 0x0085;

    // ---- Tab 0 (Edit, 20 controls; runtime SysTabControl32 occupies y 4..22) ----
    // Row 1: Scope combo + runtime model line (hidden on Common)
    tb.AddItem(LBL, 8, 28, 56, 10, kIdPromptScopeLabel, STATIC_CLS,
               I18n::Get(StringId::SystemPromptScopeLabel));
    tb.AddItem(CMB, 66, 26, 148, 80, kIdPromptScope, COMBO_CLS, L"");
    tb.AddItem(LBL | SS_ENDELLIPSIS, 220, 28, 232, 12, kIdPromptModelLine, STATIC_CLS, L"");

    // Row 2: Compact 1-line saved effective summary + unsaved draft marker
    tb.AddItem(LBL | SS_ENDELLIPSIS, 8, 44, 278, 11, kIdPromptSummary, STATIC_CLS, L"");
    tb.AddItem(LBL | SS_ENDELLIPSIS, 290, 44, 162, 11, kIdPromptDraftMarker, STATIC_CLS, L"");

    // Row 3: Mode combo (Inherit / Custom / Empty / Built-in)
    tb.AddItem(LBL, 8, 60, 56, 10, kIdPromptModeLabel, STATIC_CLS,
               I18n::Get(StringId::SystemPromptModeLabel));
    tb.AddItem(CMB, 66, 58, 386, 80, kIdPromptModeCombo, COMBO_CLS, L"");

    // Row 4: Dynamic 1-line mode explanation
    tb.AddItem(LBL, 8, 74, 444, 18, kIdPromptModeHint, STATIC_CLS, L"");

    // Row 5: Shared 1-row preset selector + 3 shared action buttons
    tb.AddItem(LBL, 8, 96, 56, 10, kIdPromptPresetLabel, STATIC_CLS,
               I18n::Get(StringId::SystemPromptPresetSlotLabel));
    tb.AddItem(CMB, 66, 94, 188, 80, kIdPromptPresetCombo, COMBO_CLS, L"");
    tb.AddItem(BTN, 258, 94, 62, 14, kIdPromptPresetLoad, BTN_CLS,
               I18n::Get(StringId::SystemPromptPresetLoadBtn));
    tb.AddItem(BTN, 324, 94, 62, 14, kIdPromptPresetSave, BTN_CLS,
               I18n::Get(StringId::SystemPromptPresetSaveBtn));
    tb.AddItem(BTN, 390, 94, 62, 14, kIdPromptPresetClear, BTN_CLS,
               I18n::Get(StringId::SystemPromptPresetClearBtn));

    // Row 6: Preset action semantics hint + provenance status
    tb.AddItem(LBL, 8, 112, 304, 18, kIdPromptPresetActionHint, STATIC_CLS,
               I18n::Get(StringId::SystemPromptPresetHint));
    tb.AddItem(LBL | SS_ENDELLIPSIS, 316, 112, 136, 18, kIdPromptPresetProvenance, STATIC_CLS, L"");

    // Row 7: Prompt text label + UTF-16 counter + placeholder hint
    tb.AddItem(LBL, 8, 134, 260, 10, kIdPromptTextLabel, STATIC_CLS,
               I18n::Get(StringId::SystemPromptTextLabel));
    tb.AddItem(LBL, 272, 134, 180, 10, kIdPromptCounter, STATIC_CLS, L"");
    tb.AddItem(LBL, 8, 146, 444, 18, kIdPromptHint, STATIC_CLS,
               I18n::Get(StringId::SystemPromptPlaceholderHint));

    // Row 8: Large prompt edit box (126 DLU >= 124 DLU)
    tb.AddItem(EDT, 8, 166, 444, 126, kIdPromptEdit, EDIT_CLS, L"");

    // Row 9: Plaintext / secret warning
    tb.AddItem(LBL, 8, 296, 444, 34, kIdPromptWarning, STATIC_CLS,
               I18n::Get(StringId::SystemPromptPlaintextWarning));

    // ---- Tab 1 (Active status & defaults, 7 controls) ----
    // Panel 1: Effective preview (saved only, explicit system:/user: roles)
    tb.AddItem(LBL, 8, 26, 444, 10, kIdPromptEffectiveLabel, STATIC_CLS,
               I18n::Get(StringId::SystemPromptEffectivePanelLabel));
    tb.AddItem(ROE, 8, 38, 444, 80, kIdPromptEffective, EDIT_CLS, L"");

    // Panel 2: Built-in schematic, official Hy-MT3 reference & rules
    tb.AddItem(LBL, 8, 122, 444, 10, kIdPromptBuiltinLabel, STATIC_CLS,
               I18n::Get(StringId::SystemPromptPanelSchematicLabel));
    tb.AddItem(ROE, 8, 134, 444, 100, kIdPromptBuiltinPanel, EDIT_CLS, L"");

    // Panel 3: Full preset inspection (untruncated)
    tb.AddItem(LBL, 8, 238, 444, 10, kIdPromptPresetInspectLabel, STATIC_CLS,
               I18n::Get(StringId::SystemPromptPresetLabel));
    tb.AddItem(ROE, 8, 250, 444, 54, kIdPromptPresetInspect, EDIT_CLS, L"");

    // Inheritance rule hint (shown once in the entire dialog)
    tb.AddItem(LBL, 8, 308, 444, 32, kIdPromptInheritHint, STATIC_CLS,
               I18n::Get(StringId::SystemPromptInheritHint));

    // ---- Footer (always visible on both tabs, 3 controls) ----
    tb.AddItem(LBL | WS_VISIBLE, 8, 346, 444, 20, kIdPromptStatus, STATIC_CLS, L"");
    tb.AddItem(BTN | WS_VISIBLE | BS_DEFPUSHBUTTON, 8, 370, 90, 14,
               kIdPromptApply, BTN_CLS, I18n::Get(StringId::SystemPromptApply));
    tb.AddItem(BTN | WS_VISIBLE, 104, 370, 90, 14, kIdPromptCancel, BTN_CLS,
               I18n::Get(StringId::DialogCancel));
}

HWND CreateSystemPromptEditorImpl(AppConfig& config,
                                     const SystemPromptEditorActions& actions,
                                     SystemPromptScope initial_scope, HWND parent,
                                     std::string_view model_display) {
    if (g_prompt.hwnd && ::IsWindow(g_prompt.hwnd)) return g_prompt.hwnd;
    PromptDialogState state;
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

} // namespace emebalachat
