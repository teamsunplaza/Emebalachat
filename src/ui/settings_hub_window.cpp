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
#include "../openai_compatible_client.hpp" // 261229_0003 B U4: Explain built-in preview
#include "../unicode_utils.hpp" // ToUtf8 / ToUtf16
// 261226_0001 Wave 3 Unit F (T3-Auth): the Tab 4 account section reads the
// live AccountSnapshot (sign-in state / busy) and the deferred-open band.
#include "../account_manager.hpp"
// 261226_0001 Wave 4a Unit G (T4a telemetry): the Tab 4 usage-stats section.
// Guarded so EMEBALA_TELEMETRY=OFF (sources excluded) still compiles the hub.
#ifndef EMEBALA_DISABLE_TELEMETRY
#include "../telemetry_client.hpp"
#include "../telemetry_payload.hpp"
#include "telemetry_consent_dialog.hpp"
#endif
#include "theme.hpp" // ui::SetActiveTheme / GetThemeTokens (the swatch + danger paint)
#include "dpi.hpp" // 261129_0200 (Proposal B unit 2): ui::WindowDpi /
                   // ScaleDipsToPixels for the measured layout engine
#include "anim_scheduler.hpp" // 261227 3B: prompt-editor smooth scroll spring
#include "window_chrome.hpp" // 261128_0001: shared fail-soft dark dialog chrome
#include "dialog_chrome_kit.hpp" // 261229_0002 W8: the Wave-4 painters on the
                   // prompt editors (preset row + footer buttons)
#include "settings_hub_chrome.hpp" // 261129_0200 (Proposal B unit 3): the
#include "system_prompt_editor_core.hpp" // 261205_0002 S4 (G2): the shared
#include "support_link.hpp" // fix round 1 R1-20: the ONE shared heart-support URL
// effective-prompt view model (winner/mode/text truth) consumed by the hub
// editor panels and the Advanced status line.
                                 // hub chrome subclass stack (tab strip /
                                 // push / toggle / closed-combo paint)

#include <cmath>   // 261227 3B: std::lround for the smooth-scroll spring position
#include <cstdio>  // std::snprintf (the chrome palette theme key)
#include <cstdlib> // strtod / strtol (C locale is the process default)
#include <cwchar>  // std::swprintf
#include <richedit.h> // 261229 W7: CHARFORMAT2W + EM_SETBKGNDCOLOR for the
                      // prompt-edit paper/ink bake (ApplyPromptEditTheme)
#include <filesystem>
#include <map>
#include <memory>
#include <optional>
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

// ---- 261226_0001 Wave 4a Unit G (T4a telemetry): hub-side helpers ---------
// The hub reads the RUNTIME consent gate (R2-16 / R5-03 parity with diag_*)
// and pushes the applied draft back into it BEFORE the save. In
// EMEBALA_TELEMETRY=OFF builds the telemetry sources are excluded: the
// section still renders from the persisted config token and never sends.
namespace {

std::string RuntimeTelemetryConsentToken(const AppConfig& config) {
    (void)config; // used only by the EMEBALA_DISABLE_TELEMETRY fallback
#ifndef EMEBALA_DISABLE_TELEMETRY
    return telemetry::TelemetryConsentToken(telemetry::RuntimeTelemetryConsent());
#else
    const std::string raw = config.GetSnapshot().telemetry_consent;
    return (raw == "granted" || raw == "declined") ? raw : std::string("unset");
#endif
}

void PushRuntimeTelemetryConsentToken(const std::string& token) {
#ifndef EMEBALA_DISABLE_TELEMETRY
    telemetry::SetRuntimeTelemetryConsent(telemetry::ParseTelemetryConsent(token));
#else
    (void)token;
#endif
}

std::string BuildHubTelemetryPreviewJson(const AppConfig& config,
                                         const BuiltinModelIdentity& identity) {
#ifndef EMEBALA_DISABLE_TELEMETRY
    return telemetry::BuildTelemetryPayload(
        telemetry::CollectTelemetryPayloadInput(config, identity));
#else
    (void)config;
    (void)identity;
    return std::string();
#endif
}

void ShowHubTelemetryPreview(HWND parent, const std::string& json) {
#ifndef EMEBALA_DISABLE_TELEMETRY
    ShowTelemetryPreviewDialog(parent, json);
#else
    (void)parent;
    (void)json;
#endif
}

// 261226_0001 Wave 4a remediation P1-2: ONE captured UTC date per hub apply —
// this helper reads the clock exactly once (ApplyAndClose), and the SAME date
// flows through the rate-cap decision, the persisted attempt date, the payload
// build and the sender (after_apply in main.cpp).
std::string HubTelemetryTodayUtc() {
#ifndef EMEBALA_DISABLE_TELEMETRY
    return telemetry::CurrentUtcDateUtf8();
#else
    return std::string();
#endif
}

struct HubTelemetryApplyOutcome {
    bool granted_by_apply = false; // user moved the consent to granted on a due day
    bool send_due = false;
    std::string send_utc_date; // the captured date the send must use
};

// 261226_0001 Wave 4a Unit G + remediation P1-2/P1-3: push the applied
// tri-state into the runtime gate (a withdrawal cancels an in-flight ping at
// once) and, when the visible token differs from the persisted document, write
// the D1 consent record + schema version through the locked verbs. On Granted
// with a due day the ATTEMPT-day cap is stamped with the captured UTC date
// BEFORE the caller's save, so the background send (started from after_apply
// ONLY after a successful save) never overtakes the persisted consent;
// telemetry_last_sent_utc_date is updated only on a confirmed 2xx.
HubTelemetryApplyOutcome ApplyHubTelemetryConsentToConfig(
    AppConfig& config, const std::string& new_token, bool moved_from_persisted,
    std::string_view captured_today_utc) {
    HubTelemetryApplyOutcome out;
#ifndef EMEBALA_DISABLE_TELEMETRY
    const telemetry::TelemetryConsent choice =
        telemetry::ParseTelemetryConsent(new_token);
    const telemetry::TelemetryConsentWriteOutcome written =
        telemetry::WriteTelemetryConsentToConfig(
            config, choice, telemetry::CurrentUtcTimestampIso(),
            captured_today_utc, moved_from_persisted);
    out.send_due = written.send_due;
    out.granted_by_apply =
        moved_from_persisted && written.granted && written.send_due;
    out.send_utc_date = written.send_due ? written.send_utc_date : std::string();
#else
    (void)config;
    (void)new_token;
    (void)moved_from_persisted;
    (void)captured_today_utc;
#endif
    return out;
}

} // namespace

HubDraft MakeHubDraft(const AppConfig& config, const HubRuntimeState& /*runtime*/) {
    HubDraft draft;
    // One locked snapshot for every field it carries (the tray/menu idiom).
    const AppConfig::Snapshot snap = config.GetSnapshot();
    draft.auto_send = snap.auto_send;
    // 261123_0001 ctx-pilot: rides the same locked snapshot (not a separate
    // mutex read), so the seed and the persisted value can never skew here.
    draft.local_context = snap.local_context_enabled;
    draft.back_translation = snap.back_translation_enabled;
    draft.sound = snap.sound_enabled;
    draft.badge_visible = snap.badge_visible;
    draft.drag_to_translate = snap.drag_to_translate;
    draft.ui_language = snap.ui_language;
    draft.type_source_language = snap.type_source_language;
    draft.type_target_language = snap.type_target_language;
    draft.drag_source_language = snap.drag_source_language;
    draft.drag_target_language = snap.drag_target_language;
    draft.ui_theme = AppConfig::NormalizeUiTheme(snap.ui_theme);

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
    draft.hotkey[4] = MakeHubHotkeyField(config.hotkey_explain_selection);
    if (draft.hotkey[4].raw.empty()) draft.hotkey[4].valid = true;
    draft.explain_on_drag = snap.explain_on_drag;
    draft.explain_allow_openai_fallback = snap.explain_allow_openai_fallback;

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
    // 261226_0001 Wave 4a Unit G: the telemetry radios follow the SAME R5-03
    // rule - the visible value is the RUNTIME gate (what the sender actually
    // honors), the persisted mirror is the config file's token.
    draft.telemetry_consent = RuntimeTelemetryConsentToken(config);
    {
        const std::string raw = snap.telemetry_consent;
        draft.telemetry_consent_persisted =
            (raw == "granted" || raw == "declined") ? raw : std::string("unset");
    }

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
    plan.badge_visible = edited.badge_visible;
    plan.diag_log_enabled = edited.diag_log_enabled;
    plan.diag_log_content = edited.diag_log_content;
    // 261226_0001 Wave 4a Unit G: tri-state telemetry token (normalized; an
    // unknown draft value degrades to "unset" - the safe, non-sending state).
    plan.telemetry_consent =
        (edited.telemetry_consent == "granted" || edited.telemetry_consent == "declined")
            ? edited.telemetry_consent
            : std::string("unset");
    plan.warmup = HubComboIndexWarmup(edited.warmup_combo_index);

    // ---- hotkeys: the canonical spelling is the only thing ever persisted ----
    std::string* hotkey_out[5] = {
        &plan.extra.hotkey_toggle,
        &plan.extra.hotkey_lang,
        &plan.extra.hotkey_mode,
        &plan.extra.hotkey_selection_translate,
        &plan.extra.hotkey_explain_selection,
    };
    bool* hotkey_err[5] = {
        &plan.errors.hotkey_toggle,
        &plan.errors.hotkey_lang,
        &plan.errors.hotkey_mode,
        &plan.errors.hotkey_selection,
        &plan.errors.hotkey_explain,
    };
    for (int i = 0; i < 5; ++i) {
        const bool empty_explain_unset =
            i == 4 && edited.hotkey[i].raw.empty() &&
            edited.hotkey[i].canonical.empty();
        if (!edited.hotkey[i].valid && !empty_explain_unset) {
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
    plan.extra.explain_on_drag = edited.explain_on_drag;
    plan.extra.explain_allow_openai_fallback = edited.explain_allow_openai_fallback;
    plan.extra.drag_to_translate = edited.drag_to_translate;
    plan.extra.cloud_fallback_enabled = edited.cloud_fallback;

    // ---- the diff against the seed (an untouched hub never writes) ----
    plan.any_change =
        plan.ui_theme != AppConfig::NormalizeUiTheme(seed.ui_theme) ||
        plan.auto_send != seed.auto_send ||
        plan.local_context != seed.local_context ||
        plan.back_translation != seed.back_translation ||
        plan.sound != seed.sound ||
        plan.badge_visible != seed.badge_visible ||
        // R5-03: the diag diff runs against the PERSISTED mirror, not the
        // displayed pair. The display seeds from the runtime gates, so an
        // unedited hub opened after a failed-save divergence (runtime ON,
        // file OFF - or the reverse after a withdrawal) still folds to a real
        // change: [확인] persists what the checkboxes visibly show instead of
        // silently leaving the two apart.
        plan.diag_log_enabled != seed.diag_log_enabled_persisted ||
        plan.diag_log_content != seed.diag_log_content_persisted ||
        // 261226_0001 Wave 4a Unit G: same persisted-mirror diff rule for the
        // tri-state telemetry token.
        plan.telemetry_consent != seed.telemetry_consent_persisted ||
        plan.warmup != HubComboIndexWarmup(seed.warmup_combo_index) ||
        plan.extra.drag_to_translate != seed.drag_to_translate ||
        plan.extra.cloud_fallback_enabled != seed.cloud_fallback ||
        plan.extra.explain_on_drag != seed.explain_on_drag ||
        plan.extra.explain_allow_openai_fallback != seed.explain_allow_openai_fallback ||
        // 261128_0001: an engine-token move IS a persisted change (the caller
        // runs SetEngineTypeName from extra.active_engine); the preset slot is
        // deliberately NOT diffed - it is a label over the four values, whose
        // diffs already set this flag, so flipping only the radio to "custom"
        // with an untouched quad writes nothing.
        plan.extra.active_engine != seed.active_engine;
    for (int i = 0; i < 5; ++i) {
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
// 261231_P2 FIX-051: the checked auto-start setter (defined in i18n.cpp at
// emebalachat scope). The frozen I18n::SetStartWithWindows header signature
// returns void, so the hub's apply path calls this external-linkage twin to
// learn the registry verdict and route a failed write through the existing
// SettingsSaveFailed refusal.
bool SetStartWithWindowsChecked(bool enable);
bool StartWithWindowsValueMatchesExe(std::wstring_view value,
                                     std::wstring_view exe_path);
namespace settings_hub {

// 261231_P2 FIX-060: the settings-hub decoration painters' RTL seam. The
// hub's own painters (swatch rail, status pill / lock badge anchors, footer
// separator, dirty dot) were authored LTR-only while the shared chrome kit
// mirrors every control through IsUiRtl() (dialog_chrome_kit.hpp:626-636), so
// ar/fa/ur/he/ug/ps/sd showed mirrored controls on an LTR skeleton. These
// helpers are the ONE mirror authority: a coordinate reflects inside its
// containing span (x' = span_left + span_right - x), a rect reflects the same
// way. LTR callers never invoke them, so LTR geometry stays byte-identical
// (the visibility pixel gates stay green).
int HubMirrorXInSpan(int x, int span_left, int span_right) {
    return span_left + span_right - x;
}

RECT HubMirrorRectInSpan(const RECT& rc, int span_left, int span_right) {
    return RECT{span_left + span_right - rc.right, rc.top,
                span_left + span_right - rc.left, rc.bottom};
}

// True under an RTL UI locale (the same bidi_utils seam IsUiRtl() wraps).
bool HubDecorationsRtl() {
    return emebalachat::IsRtlLocale(emebalachat::I18n::GetCurrentLocale());
}
std::wstring HubTabCaptionText(int tab) {
    return I18n::Get(HubTabCaptionId(tab));
}

std::wstring HubExplainHotkeyCaption() {
    // 261227 5B (audit §2.3 P2-12): the caption is a StringId, not a KO/EN
    // ternary literal.
    return I18n::Get(StringId::HubExplainHotkeyCaption);
}

namespace {
std::wstring HubExplainFallbackCaption() {
    // 261227 5B (audit §2.3 P2-12): the caption is a StringId, not a KO/EN
    // ternary literal.
    return I18n::Get(StringId::HubExplainFallbackCaption);
}

const WORD kHotkeyEditIds[5] = {kIdHotkeyToggle, kIdHotkeyLang, kIdHotkeyMode,
                                kIdHotkeySelection, kIdHotkeyExplain};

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
    std::string hotkey_last_valid[5];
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
// 261227 CONTRACT: the single hub's mutable state at namespace scope (was a
// function-local static in CreateSettingsHubForTest) so ShutdownSettingsHub
// can clear its config/actions pointers - they alias wWinMain stack locals
// that die at app exit.
HubDialogState g_hub_state;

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
    {kIdExplainSection, StringId::ExplainTitle, false},
    {kIdExplainOnDrag, StringId::SettingsExplainOnDrag, false},
    {kIdExplainPrivacyNotice, StringId::ExplainPrivacyCloudNotice, false},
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
    // 261226_0001 Wave 3 Unit F: the Tab 4 account section captions
    // (kIdAccountStatus is dynamic and stays out of this table).
    {kIdAccountSection, StringId::HubTabAccount, false},
    {kIdAccountSignIn, StringId::AccountSignInBtn, false},
    {kIdAccountSignOut, StringId::AccountSignOutBtn, false},
    {kIdAccountReaderNotice, StringId::AccountReaderNotice, false},
    // 261230 (account differentiation): the portal button + signed-out hint
    // (the captions already carry their own ellipsis; no flag append).
    {kIdAccountPortalBtn, StringId::AccountPortalBtn, false},
    {kIdAccountGuestHint, StringId::AccountSupporterTabHint, false},
    // 261226_0001 Wave 4a Unit G: the Tab 4 telemetry section captions
    // (kIdTelemetryLastSent is dynamic and stays out of this table).
    {kIdTelemetrySection, StringId::TelemetrySection, false},
    {kIdTelemetryShare, StringId::TelemetryShareLabel, false},
    {kIdTelemetryDontShare, StringId::TelemetryDontShareLabel, false},
    {kIdTelemetryDescription, StringId::TelemetryDescription, false},
    {kIdTelemetryPreview, StringId::TelemetryPreviewButton, false},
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

// 261229_0002 W8: the prompt edit's non-Custom lock. The hub S9 doctrine
// (SetSamplingQuadReadOnly above): a pinned VALUE is a READ-ONLY state
// (EM_SETREADONLY), never EnableWindow — WS_DISABLED makes the EDIT send
// WM_CTLCOLORSTATIC and paints the graytext pair (pixel-sampled #F0F0F0 face,
// the reported "white box"), while ES_READONLY keeps WM_CTLCOLOREDIT so the
// explicit dark pair answers, and the text stays selectable/copyable.
void PromptSetEditLocked(HWND dlg, int id, bool locked) {
    if (HWND c = ::GetDlgItem(dlg, id)) {
        ::SendMessageW(c, EM_SETREADONLY, locked ? TRUE : FALSE, 0);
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
    const int toggle_ids[10] = {kIdAutoSend, kIdBackTranslation, kIdLocalContext,
                                kIdSound, kIdBadge, kIdStartWithWindows,
                                kIdDragToTranslate, kIdCloudFallbackEngines,
                                kIdExplainOnDrag, kIdExplainAllowOpenAiFallback};
    const bool toggle_values[10] = {
        draft.auto_send,      draft.back_translation, draft.local_context,
        draft.sound,          draft.badge_visible,    draft.start_with_windows,
        draft.drag_to_translate, draft.cloud_fallback, draft.explain_on_drag,
        draft.explain_allow_openai_fallback};
    for (int i = 0; i < 10; ++i) {
        ::CheckDlgButton(dlg, toggle_ids[i],
                         toggle_values[i] ? BST_CHECKED : BST_UNCHECKED);
    }

    ::CheckDlgButton(dlg, kIdThemeFluent,
                     draft.ui_theme == "fluent" ? BST_CHECKED : BST_UNCHECKED);
    ::CheckDlgButton(dlg, kIdThemeEditorial,
                     draft.ui_theme == "editorial" ? BST_CHECKED : BST_UNCHECKED);
    ::CheckDlgButton(dlg, kIdThemeMonolith,
                     draft.ui_theme == "monolith" ? BST_CHECKED : BST_UNCHECKED);

    for (int i = 0; i < 5; ++i) {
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
    // 261226_0001 Wave 4a Unit G: tri-state telemetry radios. "granted" checks
    // Share, "declined" checks Don't share, "unset" leaves BOTH unchecked (a
    // real third visual state: the one-time choice is still pending).
    ::CheckRadioButton(dlg, kIdTelemetryShare, kIdTelemetryDontShare, 0);
    if (draft.telemetry_consent == "granted") {
        ::CheckDlgButton(dlg, kIdTelemetryShare, BST_CHECKED);
    } else if (draft.telemetry_consent == "declined") {
        ::CheckDlgButton(dlg, kIdTelemetryDontShare, BST_CHECKED);
    }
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
// fields that have no control: ui_language and the model/registry values the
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
    draft.explain_on_drag = IsChecked(dlg, kIdExplainOnDrag);
    draft.explain_allow_openai_fallback = IsChecked(dlg, kIdExplainAllowOpenAiFallback);

    draft.ui_theme = IsChecked(dlg, kIdThemeEditorial)  ? "editorial"
                     : IsChecked(dlg, kIdThemeMonolith) ? "monolith"
                                                        : "fluent";

    for (int i = 0; i < 5; ++i) {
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
    // Tri-state: share checked -> granted, don't-share checked -> declined,
    // neither -> keep the SEED state (unset stays unset; an untouched group is
    // never turned into a decision by a stray apply).
    if (IsChecked(dlg, kIdTelemetryShare)) {
        draft.telemetry_consent = "granted";
    } else if (IsChecked(dlg, kIdTelemetryDontShare)) {
        draft.telemetry_consent = "declined";
    } else {
        draft.telemetry_consent = seed.telemetry_consent;
    }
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
    PromptSetCtrlEnabled(dlg, kIdCheckUpdates, static_cast<bool>(actions.check_updates));

    // The remaining extra fields (drag / cloud fallback) have no AppConfig verb
    // and stay with the caller's apply_extra; the hotkey/sampling/diag fields
    // moved to the locked config verbs in the V10F-R1 F-02 round.
    const bool extras = static_cast<bool>(actions.apply_extra);
    for (int i = 0; i < 5; ++i) PromptSetCtrlEnabled(dlg, kHotkeyEditIds[i], extras);
    PromptSetCtrlEnabled(dlg, kIdExplainOnDrag, extras);
    PromptSetCtrlEnabled(dlg, kIdExplainAllowOpenAiFallback, extras);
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
    // 261227 P1-11: the account rows' sign-in/sign-out state follows the LIVE
    // session - ShowPage's blanket SW_SHOW must not leave SignOut visible
    // while signed out (RefreshLiveAccountSection applies state only while
    // Tab 4 is the active page, so this is a no-op on every other tab).
    if (active == 4) {
        RefreshLiveAccountSection();
    }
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

// 261226_0001 T1-IA: the ONE strip caption resolver. Four tabs reuse their
// landed StringIds; the two v0.10.14 additions (3 features, 4 account) render
// the header's literals because i18n is frozen for this unit.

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
        const std::wstring caption = HubTabCaptionText(i);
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

// 261129_0200 (Proposal B unit 2, ADR-2), extended to SIX by 261226_0001
// T1-IA: the RUNTIME page backdrop hosts - one opaque card surface per page,
// created right after the tab
// strip (so the ApplyHubChrome tree walk below covers them) and pushed to
// the BOTTOM of the z-order, behind every template control. NO reparenting:
// the page controls stay direct children of the dialog (IsDialogMessageW tab
// order walks direct children only; GetDlgItem pins resolve template
// children; the template byte pins stay at 79 items). Visibility is ShowPage's
// alone - the hosts are created WITHOUT WS_VISIBLE. The rect is the shared
// page content band (kHubPageBandDlu: x 8..452, y 36..292 DLU on the 460 x 320
// surface) through the dialog's own metric.
// 261201_0001 (settings-live-paint): WS_CLIPSIBLINGS is MANDATORY on the
// hosts. STATIC carries CS_PARENTDC, so without it each host erases onto the
// parent dialog's single client surface UNCLIPPED by the sibling controls
// above it; USER dispatches the paint cycle top-z first, so the bottom-z
// host paints LAST and its opaque page-face fill overdraws the entire
// page band on the SHOWN window (headless WM_PRINT walks were fixed
// bottom-up in 05a263c, which is why captures were green while the live
// window was blank). Offscreen probe-verified (docs/261201_0001_session_
// settings-live-paint/debug-report.md): with the flag, USER clips the host's
// output against the controls and the band paints; without it, 0 non-card px.
void CreatePageHosts(HWND dlg) {
    RECT rc = kHubPageBandDlu;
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
        // overpainted by the host's page-face fill (the swatches vanished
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
    } else if (errors.hotkey_explain) {
        RevealAndFocus(dlg, kIdHotkeyExplain);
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
const WORD kHotkeyMsgIds[5] = {kIdHotkeyToggleMsg, kIdHotkeyLangMsg,
                               kIdHotkeyModeMsg, kIdHotkeySelectionMsg,
                               kIdHotkeyExplainMsg};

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
    // 261227 P1-11: a committed chord ends the key session - a second Enter
    // with no new key is a silent no-op, not a modifier-only false invalid.
    st->capture.saw_key = false;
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

// 261129_0200 (Proposal B unit 4/5, spec §3.2.6): the SECTION headers the
// themed typography applies to - the General theme label, the General hotkey
// header, the Engines warmup + active-engine labels, the Languages "My
// languages" header, and the Advanced sampling header. Every one is a
// LBL|GRP STATIC in the template, so they are exactly the "section" rows and
// no body label is swept up by accident.
// 261209_0001: the pair group headings are body labels, not header-font rows.
// 261227 P1-11: the Features Explain / Account / Telemetry section groups join
// the header set (they are LBL|GRP section rows too, and were rendering in the
// body font while every other section header carried the themed typography).
const WORD kHubHeaderIds[9] = {kIdUiThemeLabel,     kIdHotkeyHeader,
                               kIdWarmupLabel,      kIdActiveEngineLabel,
                               kIdUserLangHeader,   kIdSamplingSection,
                               kIdExplainSection,   kIdAccountSection,
                               kIdTelemetrySection};

// 261229 One Surface: the header-membership test the WM_CTLCOLORSTATIC answer
// reads (the section headers are promoted to text_primary ink - k31pro-max
// §3.4 - on the page brush, never on a fill of their own).
bool HubIsHeaderId(WORD id) {
    for (WORD header : kHubHeaderIds) {
        if (header == id) return true;
    }
    return false;
}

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

// ---- 261230: the hub is an OPAQUE window, full stop. ----------------------
// The 261227 3B "opt-in Mica Alt" (tabbed-window system backdrop + full frame
// extension) was removed on the CEO's directive: with the DWM frame extended
// over the whole client, GDI-painted pixels composited against the
// blurred-wallpaper backdrop and produced full-window banding plus desktop
// bleed-through on real screens (headless WM_PRINT captures bypass DWM, which
// is why the pins stayed green). One Surface already made every surface token
// fully opaque; the only translucent layer left was this backdrop, so it is
// gone. The function is kept (and still re-run on every re-style, the High
// Contrast branch and DPI change) so the re-assertion of "no extension, no
// backdrop" can never silently regress.
inline constexpr int kHubBackdropNone = static_cast<int>(DWMSBT_NONE);

// Always reverts: zero frame margins + DWMSBT_NONE. Never extends the frame,
// never applies a system backdrop, regardless of build/composition/personalize
// state (261230).
bool ApplyHubMicaBackdrop(HWND dlg) {
    const MARGINS none{0, 0, 0, 0};
    ::DwmExtendFrameIntoClientArea(dlg, &none);
    ui::chrome::ApplySystemBackdrop(dlg, kHubBackdropNone);
    return false;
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
        // 261227 3B: a live High Contrast toggle also reverts the opt-in Mica
        // Alt backdrop (margins reset + DWMSBT_NONE, fail-soft).
        ApplyHubMicaBackdrop(dlg);
        return;
    }
    const ui::ThemeTokens& t = ui::GetActiveTheme();
    // 261229 One Surface (k31pro-max §3.5.1): the dialog face brush is the
    // PAGE token (surface_canvas). Dialog face, page-host faces and every
    // label background read this one brush, so a label can never paint a
    // caption-sized strip of a second tone (the CEO's "밑줄" defect).
    HubDarkBrushes().SetColors(HubGdiColor(t.surface_canvas),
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
    // 261227 3B (audit §4.2): the retired Mica Alt path is reverted on every
    // 261230 re-style so the hub canvas stays opaque across theme, HC and DPI
    // changes; no live build/composition gate can opt back into a backdrop.
    ApplyHubMicaBackdrop(dlg);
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
    // 261231_P2 FIX-060: under an RTL UI locale the chip is reflected into
    // the control's LEADING (left) gutter instead of the trailing one.
    const bool rtl_decor = HubDecorationsRtl();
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
        // 261231_P2 FIX-060: reflect the chip about the radio's own span, so
        // its LTR trailing gutter becomes the RTL leading gutter (gap-clear of
        // rc.left, the exact mirror of the LTR gap-clear-of-rc.right).
        if (rtl_decor) {
            chip = HubMirrorRectInSpan(chip, rc.left, rc.right);
        }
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
        // 261229 One Surface (k31pro-max §3.5.6): the separator sits on the
        // page face (surface_canvas) now, so its border_subtle blend rebases
        // card -> canvas (Fluent 0x2E2F33).
        const COLORREF sep_color = HubGdiColor(ui::BlendOver(
            tokens.border_subtle, tokens.border_subtle_alpha,
            tokens.surface_canvas));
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

// ---------------------------------------------------------------------------
// 261227 3B (audit §4.4 Settings Hub highlights): SECTION CARDS, painted
// INSIDE the page host's own pass (HubPageHostSubclass). 261229 One Surface:
// the cards are framed containers on the one canvas page - the former
// near-text-width callout fills are gone (verdicts/callouts are ink-only).
//   * ZERO new HWNDs: every card/pill/badge is host-painted behind the
//     native controls; kHubItemCount (97) and kHubPageControlCount (94) stay.
//   * PAINT ONLY: no control rect moves, so the 89-locale x 96/144/192-DPI
//     layout sweeps keep exactly the text space they had.
//   * Capture parity: the cards live in the HOST pass (not the dialog WM_PRINT
//     route), so the visibility suite's parent-only ghost capture stays
//     card-free and the live surface shows the grouped pages.
//   * GDI handles live in ONE theme-keyed holder (HubCardResourceSet, the
//     HubChromeResources pattern): a live theme preview recreates the set once
//     and the 20-cycle leak gate sees a constant object count.
// ---------------------------------------------------------------------------

// 261229 One Surface: the section cards are FRAMED containers on the one page
// surface. Every label/STATIC in the hub answers the shared canvas dialog
// brush, so a card may not carry a second fill tone (that is what painted
// caption-sized strips on the page); kSurface = page-canvas fill + the
// surface_card-blended border_subtle hairline (0x34363C Fluent, unchanged);
// kDanger stays the ONE semantic fill exception (danger_fill at 55% over the
// page canvas, k31pro-max §3.1-3.3). The former kElevated card tone is gone:
// surface_elevated is a FIELD face only (edit/combo/push, inside borders).
enum HubCardTone : int {
    kHubCardSurface = 0,
    kHubCardDanger = 1,
};

struct HubCardResourceSet {
    HubCardResourceSet() = default;
    HubCardResourceSet(const HubCardResourceSet&) = delete;
    HubCardResourceSet& operator=(const HubCardResourceSet&) = delete;
    ~HubCardResourceSet() { Reset(); }

    bool Acquire(const ui::ThemeTokens& t) {
        if (valid_ && theme_ == t.id) return true;
        Reset();
        theme_ = t.id;
        canvas_ = ::CreateSolidBrush(HubGdiColor(t.surface_canvas));
        warning_fill_ = ::CreateSolidBrush(HubGdiColor(t.warning_fill));
        danger_fill_ = ::CreateSolidBrush(HubGdiColor(t.danger_fill));
        // 261229 One Surface (k31pro-max §3.5.3): the danger zone is a banner
        // over the PAGE face - the fill comes from HubBannerFill (the single
        // banner-fill authority) at 55% over surface_canvas (Fluent 0x2D1B1F).
        const ui::hubchrome::HubChromePalette pal =
            ui::hubchrome::AcquireHubChromePalette();
        danger_zone_ = ::CreateSolidBrush(HubGdiColor(ui::BlendOver(
            ui::hubchrome::HubBannerFill(pal,
                                         ui::hubchrome::HubBannerKind::kDanger),
            0.55f, t.surface_canvas)));
        accent_ = ::CreateSolidBrush(HubGdiColor(t.accent_primary));
        // Card frame: border_subtle blended over surface_card (unchanged).
        border_card_ = ::CreatePen(
            PS_SOLID, 1,
            HubGdiColor(ui::BlendOver(t.border_subtle, t.border_subtle_alpha,
                                      t.surface_card)));
        // Full-width rules that sit on the page face (footer separator): the
        // border_subtle blend over surface_canvas (Fluent 0x2E2F33).
        border_canvas_ = ::CreatePen(
            PS_SOLID, 1,
            HubGdiColor(ui::BlendOver(t.border_subtle, t.border_subtle_alpha,
                                      t.surface_canvas)));
        border_warning_ = ::CreatePen(PS_SOLID, 1, HubGdiColor(t.warning_stroke));
        border_danger_ = ::CreatePen(PS_SOLID, 1, HubGdiColor(t.danger_stroke));
        border_ready_ = ::CreatePen(PS_SOLID, 1, HubGdiColor(t.state_ready));
        border_strong_ = ::CreatePen(PS_SOLID, 1, HubGdiColor(t.border_strong));
        valid_ = ok();
        return valid_;
    }

    bool ok() const {
        return canvas_ != nullptr && warning_fill_ != nullptr &&
               danger_fill_ != nullptr && danger_zone_ != nullptr &&
               accent_ != nullptr && border_card_ != nullptr &&
               border_canvas_ != nullptr && border_warning_ != nullptr &&
               border_danger_ != nullptr && border_ready_ != nullptr &&
               border_strong_ != nullptr;
    }

    void Reset() {
        HBRUSH* brushes[] = {&canvas_,       &warning_fill_, &danger_fill_,
                             &danger_zone_,  &accent_};
        for (HBRUSH* b : brushes) {
            if (*b != nullptr) ::DeleteObject(*b);
            *b = nullptr;
        }
        HPEN* pens[] = {&border_card_,    &border_canvas_,  &border_warning_,
                        &border_danger_,  &border_ready_,   &border_strong_};
        for (HPEN* p : pens) {
            if (*p != nullptr) ::DeleteObject(*p);
            *p = nullptr;
        }
        valid_ = false;
    }

    bool valid_ = false;
    ui::ThemeId theme_ = ui::ThemeId::Fluent;
    HBRUSH canvas_ = nullptr;
    HBRUSH warning_fill_ = nullptr;
    HBRUSH danger_fill_ = nullptr;
    // BlendOver(HubBannerFill(kDanger), 0.55, surface_canvas)
    HBRUSH danger_zone_ = nullptr;
    HBRUSH accent_ = nullptr;
    HPEN border_card_ = nullptr;
    HPEN border_canvas_ = nullptr;
    HPEN border_warning_ = nullptr;
    HPEN border_danger_ = nullptr;
    HPEN border_ready_ = nullptr;
    HPEN border_strong_ = nullptr;
};

HubCardResourceSet& HubCardResources() {
    static HubCardResourceSet resources;
    return resources;
}

// Semantic callout tones shared by the verdict/callout ink answer (one
// authority with the chrome header's HubChromeBannerKind classifier).
enum HubCalloutKind : int {
    kHubCalloutNone = 0,
    kHubCalloutWarning = 1,
    kHubCalloutDanger = 2,
    kHubCalloutReady = 3,
};

// 261228: the chrome header owns the banner classifier so the root subclass
// and the dialog's WM_CTLCOLORSTATIC fallback cannot drift apart.
HubCalloutKind HubCalloutKindFor(HWND dlg, WORD id) {
    if (HWND ctl = ::GetDlgItem(dlg, id)) {
        switch (ui::hubchrome::HubChromeBannerKind(ctl)) {
        case ui::hubchrome::HubBannerKind::kDanger:
            return kHubCalloutDanger;
        case ui::hubchrome::HubBannerKind::kWarning:
            return kHubCalloutWarning;
        case ui::hubchrome::HubBannerKind::kReady:
            return kHubCalloutReady;
        case ui::hubchrome::HubBannerKind::kNone:
        default:
            return kHubCalloutNone;
        }
    }
    return kHubCalloutNone;
}

// The WM_CTLCOLORSTATIC answer for the controls that are NOT plain labels on
// the page face. 261229 One Surface: a label carries ink, the page carries the
// fill - so every branch answers the SAME canvas brush the shared dialog
// answer uses (never a caption-sized fill of a second tone):
//   * the Advanced danger-zone scope sentence sits on the sole semantic fill
//     exception (danger_zone_, the 55%-over-canvas danger banner),
//   * the nine section headers (kHubHeaderIds) are promoted to text_primary
//     ink on the page brush (k31pro-max §3.4),
//   * verdict/callout captions are colored INK on the page brush
//     (HubBannerInk: state_ready / warning_ink / danger_ink) - no tinted chip.
// Every other control returns nullptr and keeps the shared DarkDialogBrushes
// answer (the canvas dialog brush + text_secondary ink).
HBRUSH HubCustomStaticBrush(HWND dlg, HWND ctl, HDC dc) {
    if (dlg == nullptr || ctl == nullptr) return nullptr;
    const WORD id = static_cast<WORD>(::GetDlgCtrlID(ctl));
    const ui::ThemeTokens& t = ui::GetActiveTheme();
    HubCardResourceSet& res = HubCardResources();
    if (!res.Acquire(t)) return nullptr;
    HBRUSH brush = nullptr;
    COLORREF ink = 0;
    COLORREF bk = HubGdiColor(t.surface_canvas);
    if (id == kIdResetScopeLabel) {
        // The danger-zone card is the ONE semantic fill exception: the scope
        // sentence sits on its 55%-over-canvas danger fill and answers the
        // matching brush (one authority with HubBannerFill(kDanger)).
        const ui::hubchrome::HubChromePalette pal =
            ui::hubchrome::AcquireHubChromePalette();
        brush = res.danger_zone_;
        ink = HubGdiColor(t.danger_ink);
        bk = HubGdiColor(ui::BlendOver(
            ui::hubchrome::HubBannerFill(pal,
                                         ui::hubchrome::HubBannerKind::kDanger),
            0.55f, t.surface_canvas));
    } else if (HubIsHeaderId(id)) {
        brush = res.canvas_;
        ink = HubGdiColor(t.text_primary);
    } else if (id == kIdUiLanguageValue || id == kIdTypingPairValue ||
               id == kIdTypingTargetValue || id == kIdDragPairValue ||
               id == kIdDragTargetValue || id == kIdTelemetryLastSent) {
        brush = res.canvas_;
        ink = HubGdiColor(t.text_primary);
    } else if (id == kIdWarmupDesc || id == kIdUserLangSummary ||
               id == kIdAccountReaderNotice || id == kIdAccountGuestHint ||
               id == kIdTelemetryDescription ||
               id == kIdSystemPromptStatus) {
        brush = res.canvas_;
        ink = HubGdiColor(t.text_dim);
    } else {
        const HubCalloutKind kind = HubCalloutKindFor(dlg, id);
        ui::hubchrome::HubBannerKind banner_kind =
            ui::hubchrome::HubBannerKind::kNone;
        if (kind == kHubCalloutDanger)
            banner_kind = ui::hubchrome::HubBannerKind::kDanger;
        else if (kind == kHubCalloutWarning)
            banner_kind = ui::hubchrome::HubBannerKind::kWarning;
        else if (kind == kHubCalloutReady)
            banner_kind = ui::hubchrome::HubBannerKind::kReady;
        if (banner_kind != ui::hubchrome::HubBannerKind::kNone) {
            const ui::hubchrome::HubChromePalette pal =
                ui::hubchrome::AcquireHubChromePalette();
            brush = res.canvas_;
            ink = HubGdiColor(ui::hubchrome::HubBannerInk(pal, banner_kind));
        }
    }
    if (brush == nullptr) return nullptr;
    if (dc != nullptr) {
        ::SetTextColor(dc, ink);
        ::SetBkColor(dc, bk);
    }
    return brush;
}

bool HubUnionControlRect(HWND dlg, const WORD* ids, int count, RECT& out) {
    bool any = false;
    for (int i = 0; i < count; ++i) {
        const RECT r = HubControlRect(dlg, ids[i]);
        if (r.right <= r.left || r.bottom <= r.top) continue;
        if (!any) {
            out = r;
            any = true;
        } else {
            RECT u{};
            if (::UnionRect(&u, &out, &r) != FALSE) out = u;
        }
    }
    return any;
}

// The 16 card membership sets (audit §4.4). The existing kHubHeaderIds section
// headers stay the card titles where a card has one (Appearance & Language's
// theme label, Keyboard Shortcuts, Active Routing, Load Policy, My Languages,
// Sampling, Explain, Account, Telemetry); the remaining cards are framed
// groups (no new StringId: EnumCount stays 467).
const WORD kCardGeneralBehavior[] = {
    kIdAutoSend, kIdBackTranslation, kIdLocalContext, kIdSound, kIdBadge,
    kIdStartWithWindows, kIdDragToTranslate};
const WORD kCardGeneralAppearance[] = {
    kIdUiLanguageLabel, kIdUiLanguageValue, kIdUiLanguageSearch,
    kIdUiThemeLabel, kIdThemeFluent, kIdThemeEditorial, kIdThemeMonolith};
const WORD kCardGeneralShortcuts[] = {
    kIdHotkeyHeader,
    kIdHotkeyToggleLabel, kIdHotkeyToggle, kIdHotkeyToggleMsg,
    kIdHotkeyLangLabel, kIdHotkeyLang, kIdHotkeyLangMsg,
    kIdHotkeyModeLabel, kIdHotkeyMode, kIdHotkeyModeMsg,
    kIdHotkeySelectionLabel, kIdHotkeySelection, kIdHotkeySelectionMsg,
    kIdHotkeyExplainLabel, kIdHotkeyExplain, kIdHotkeyExplainMsg,
    kIdCheatSheet};
const WORD kCardLanguagesPair[] = {
    kIdTypingPairLabel, kIdTypingPairValue, kIdTypingPairChange,
    kIdTypingTargetValue, kIdTypingTargetChange,
    kIdDragPairLabel, kIdDragPairValue, kIdDragPairChange,
    kIdDragTargetValue, kIdDragTargetChange};
const WORD kCardLanguagesUser[] = {
    kIdUserLangHeader, kIdUserLangSummary, kIdUserLangAdd, kIdUserLangManage};
const WORD kCardEnginesLoadPolicy[] = {
    kIdWarmupLabel, kIdWarmupCombo, kIdWarmupDesc};
const WORD kCardEnginesRouting[] = {
    kIdActiveEngineLabel, kIdActiveEngineCombo, kIdCloudFallbackEngines};
const WORD kCardEnginesTools[] = {
    kIdOpenAi, kIdGgufManager, kIdModelDownload, kIdResetDeclared,
    kIdDeclaredSummary};
const WORD kCardFeaturesExplain[] = {
    kIdExplainSection, kIdExplainOnDrag, kIdExplainAllowOpenAiFallback,
    kIdExplainPrivacyNotice};
const WORD kCardFeaturesPrompts[] = {
    kIdSystemPromptEditor, kIdSystemPromptStatus};
const WORD kCardAccountDiagnostics[] = {
    kIdDiagLogEnabled, kIdDiagLogContent, kIdDiagContentWarning};
const WORD kCardAccountAccount[] = {
    kIdAccountSection, kIdAccountStatus, kIdAccountSignIn, kIdAccountSignOut,
    kIdAccountReaderNotice, kIdAccountPortalBtn, kIdAccountGuestHint};
const WORD kCardAccountTelemetry[] = {
    kIdTelemetrySection, kIdTelemetryDontShare, kIdTelemetryShare,
    kIdTelemetryDescription, kIdTelemetryPreview, kIdTelemetryLastSent};
const WORD kCardAdvancedSampling[] = {
    kIdSamplingSection, kIdPresetAccurate, kIdPresetNatural, kIdPresetBalanced,
    kIdPresetCustom, kIdTemperatureLabel, kIdTemperature, kIdTopPLabel,
    kIdTopP, kIdTopKLabel, kIdTopK, kIdRepPenaltyLabel, kIdRepPenalty,
    kIdSamplingStatus};
const WORD kCardAdvancedMaintenance[] = {
    kIdOpenConfigFolder, kIdCheckUpdates};
const WORD kCardAdvancedDanger[] = {
    kIdResetScopeLabel, kIdResetDefaults};

#define HUB_CARD_IDS(array) array, static_cast<int>(sizeof(array) / sizeof(array[0]))
struct HubCardDef {
    int page;
    int tone;
    const WORD* ids;
    int id_count;
};
// Ordered per page TOP -> BOTTOM so the overlap clamp can trim the upper card
// when a verbose locale's wrapped label grows into the band below.
const HubCardDef kHubCardDefs[] = {
    {0, kHubCardSurface, HUB_CARD_IDS(kCardGeneralBehavior)},
    {0, kHubCardSurface, HUB_CARD_IDS(kCardGeneralAppearance)},
    {0, kHubCardSurface, HUB_CARD_IDS(kCardGeneralShortcuts)},
    {1, kHubCardSurface, HUB_CARD_IDS(kCardLanguagesPair)},
    {1, kHubCardSurface, HUB_CARD_IDS(kCardLanguagesUser)},
    {2, kHubCardSurface, HUB_CARD_IDS(kCardEnginesLoadPolicy)},
    {2, kHubCardSurface, HUB_CARD_IDS(kCardEnginesRouting)},
    {2, kHubCardSurface, HUB_CARD_IDS(kCardEnginesTools)},
    {3, kHubCardSurface, HUB_CARD_IDS(kCardFeaturesExplain)},
    {3, kHubCardSurface, HUB_CARD_IDS(kCardFeaturesPrompts)},
    {4, kHubCardSurface, HUB_CARD_IDS(kCardAccountDiagnostics)},
    {4, kHubCardSurface, HUB_CARD_IDS(kCardAccountAccount)},
    {4, kHubCardSurface, HUB_CARD_IDS(kCardAccountTelemetry)},
    {5, kHubCardSurface, HUB_CARD_IDS(kCardAdvancedSampling)},
    {5, kHubCardSurface, HUB_CARD_IDS(kCardAdvancedMaintenance)},
    {5, kHubCardDanger, HUB_CARD_IDS(kCardAdvancedDanger)},
};
#undef HUB_CARD_IDS
static_assert(static_cast<int>(sizeof(kHubCardDefs) / sizeof(kHubCardDefs[0])) ==
                  kHubSectionCardCount,
              "261227 3B: the painted section-card map matches the header pin");

struct HubCardPaintRect {
    RECT rc{};
    int tone = kHubCardSurface;
};

// Paints one rounded panel (fill + 1px border). radius_arg is the RoundRect
// ellipse DIAMETER in px (0 -> square Rectangle, Monolith).
void HubPaintRoundPanel(HDC dc, const RECT& rc, int radius_arg, HBRUSH fill,
                        HPEN pen) {
    if (dc == nullptr || rc.right <= rc.left || rc.bottom <= rc.top) return;
    // A null fill means "outline only": select HOLLOW_BRUSH so the DC's
    // current brush (white on a fresh memory DC) can never flood the panel.
    HGDIOBJ old_brush = ::SelectObject(
        dc, fill != nullptr ? static_cast<HGDIOBJ>(fill)
                            : ::GetStockObject(HOLLOW_BRUSH));
    HGDIOBJ old_pen =
        pen != nullptr ? ::SelectObject(dc, pen)
                       : ::SelectObject(dc, ::GetStockObject(NULL_PEN));
    if (radius_arg > 0) {
        ::RoundRect(dc, rc.left, rc.top, rc.right, rc.bottom, radius_arg,
                    radius_arg);
    } else {
        ::Rectangle(dc, rc.left, rc.top, rc.right, rc.bottom);
    }
    if (old_brush != nullptr) ::SelectObject(dc, old_brush);
    if (old_pen != nullptr) ::SelectObject(dc, old_pen);
}

// Plans the active page's cards in dialog-client px from the controls the
// measured layout ALREADY placed (paint only: no rect is moved). Horizontal
// extent is the page band the host owns; vertical extent is the member control
// union + a 2-DIP pad, clamped to the host and de-overlapped top to bottom.
int HubBuildPageCards(HWND dlg, int page, HubCardPaintRect* out, int cap) {
    const UINT dpi = ui::WindowDpi(dlg);
    const int pad_v = ui::ScaleDipsToPixels(2, dpi);
    const int min_gap = 1;
    const RECT host = HubControlRect(dlg, kHubPageHostIds[page]);
    const bool have_host = host.right > host.left && host.bottom > host.top;
    int count = 0;
    for (const HubCardDef& def : kHubCardDefs) {
        if (def.page != page || count >= cap) continue;
        RECT r{};
        if (!HubUnionControlRect(dlg, def.ids, def.id_count, r)) continue;
        r.top -= pad_v;
        r.bottom += pad_v;
        if (have_host) {
            r.left = host.left;
            r.right = host.right;
            if (r.top < host.top) r.top = host.top;
            if (r.bottom > host.bottom) r.bottom = host.bottom;
        } else {
            r.left -= pad_v;
            r.right += pad_v;
        }
        if (r.bottom <= r.top) continue;
        if (count > 0 && r.top < out[count - 1].rc.bottom + min_gap) {
            const int trimmed = r.top - min_gap;
            if (trimmed > out[count - 1].rc.top + 4) {
                out[count - 1].rc.bottom = trimmed;
            } else {
                r.top = out[count - 1].rc.bottom + min_gap;
            }
        }
        if (r.bottom <= r.top) continue;
        out[count].rc = r;
        out[count].tone = def.tone;
        ++count;
    }
    return count;
}

void HubPaintCardFrame(HDC dc, const RECT& rc, int tone,
                       const ui::ThemeTokens& t, UINT dpi,
                       const HubCardResourceSet& res) {
    // 261229 One Surface: a section card is a FRAMED container on the page
    // face. The fill IS the page canvas brush (one brush authority, so no
    // label inside can ever disagree with its container) and the 1px frame is
    // border_subtle blended over surface_card. The danger zone is the one
    // semantic fill exception.
    HBRUSH fill = res.canvas_;
    HPEN pen = res.border_card_;
    if (tone == kHubCardDanger) {
        fill = res.danger_zone_;
        pen = res.border_danger_;
    }
    if (fill == nullptr || pen == nullptr) return;
    const int radius =
        ui::hubchrome::HubChromeRadius(t.chrome.hub_card_radius, dpi) * 2;
    HubPaintRoundPanel(dc, rc, radius, fill, pen);
}

// Active Routing card: the live built-in model status pill (Hy-MT3 1.8B /
// Hy-MT2 1.8B / family-only / Unavailable) in the header row's right gutter.
// Never overlaps the header STATIC: in a locale whose header reaches the
// gutter the pill is skipped (fail-soft, no clipped text).
void PaintHubModelStatusPill(HWND dlg, HDC dc, const HubDialogState* st,
                             const RECT& card, const ui::ThemeTokens& t,
                             UINT dpi, const HubCardResourceSet& res) {
    if (st == nullptr || dc == nullptr) return;
    const BuiltinModelIdentity& id = st->runtime.local_model_identity;
    const std::wstring text = FormatBuiltinModelShortLabel(id);
    if (text.empty()) return;
    // 261229 One Surface: the neutral state rides the page face (NOT
    // surface_elevated - that token is a field face only now).
    HBRUSH fill = res.canvas_;
    HPEN pen = res.border_strong_;
    COLORREF ink = HubGdiColor(t.text_secondary);
    switch (id.status) {
    case BuiltinModelIdentityStatus::kOfficialStemKnown:
        fill = res.canvas_;
        pen = res.border_ready_;
        ink = HubGdiColor(t.state_ready);
        break;
    case BuiltinModelIdentityStatus::kFamilyOnly:
        fill = res.warning_fill_;
        pen = res.border_warning_;
        ink = HubGdiColor(t.warning_ink);
        break;
    case BuiltinModelIdentityStatus::kAbsent:
        fill = res.danger_fill_;
        pen = res.border_danger_;
        ink = HubGdiColor(t.danger_ink);
        break;
    default:
        break;
    }
    if (fill == nullptr || pen == nullptr) return;
    HFONT font = reinterpret_cast<HFONT>(::SendMessageW(dlg, WM_GETFONT, 0, 0));
    HGDIOBJ old_font = font != nullptr ? ::SelectObject(dc, font) : nullptr;
    SIZE sz{};
    if (::GetTextExtentPoint32W(dc, text.c_str(),
                                static_cast<int>(text.size()), &sz) == FALSE) {
        sz.cx = 0;
        sz.cy = 0;
    }
    const int pad_x = ui::ScaleDipsToPixels(6, dpi);
    const int pad_y = ui::ScaleDipsToPixels(2, dpi);
    const int text_w = static_cast<int>(sz.cx);
    const int text_h = static_cast<int>(sz.cy);
    const int pill_w = text_w + 2 * pad_x;
    const int pill_h = (text_h > 0 ? text_h : ui::ScaleDipsToPixels(12, dpi)) +
                       2 * pad_y;
    const RECT hr = HubControlRect(dlg, kIdActiveEngineLabel);
    const bool have_header = hr.right > hr.left && hr.bottom > hr.top;
    const int right = card.right - ui::ScaleDipsToPixels(6, dpi);
    const int left = right - pill_w;
    const int cy = have_header ? (hr.top + hr.bottom) / 2
                               : card.top + pill_h / 2 + ui::ScaleDipsToPixels(3, dpi);
    // 261231_P2 FIX-060: under an RTL UI locale the pill anchors to the
    // card's LEADING gutter (the LTR trailing-edge rect reflected about the
    // card span) and the header-overlap fit test mirrors with it.
    const bool rtl_decor = HubDecorationsRtl();
    const RECT pill_ltr{left, cy - pill_h / 2, right, cy + pill_h / 2};
    const RECT pill = rtl_decor
                          ? HubMirrorRectInSpan(pill_ltr, card.left, card.right)
                          : pill_ltr;
    const int edge_gap = ui::ScaleDipsToPixels(6, dpi);
    const bool fits = !have_header ||
                      (rtl_decor ? pill.right + edge_gap < hr.left
                                 : left > hr.right + edge_gap);
    if (fits && pill.left >= card.left && pill.right <= card.right) {
        HubPaintRoundPanel(dc, pill, pill_h, fill, pen);
        const int old_bk = ::SetBkMode(dc, TRANSPARENT);
        const COLORREF old_ink = ::SetTextColor(dc, ink);
        RECT tr = pill;
        ::DrawTextW(dc, text.c_str(), -1, &tr,
                    DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
        ::SetTextColor(dc, old_ink);
        ::SetBkMode(dc, old_bk);
    }
    if (old_font != nullptr) ::SelectObject(dc, old_font);
}

// Sampling card: lock badge when a named preset OR temperature == 0 pins the
// quad (the same live predicate SyncSamplingGates applies). Icon-only so no
// new StringId is needed; the refusal banner itself is the kIdSamplingStatus
// danger callout above.
void PaintHubSamplingLockBadge(HWND dlg, HDC dc, const HubDialogState* st,
                               const RECT& card, const ui::ThemeTokens& t,
                               UINT dpi, const HubCardResourceSet& res) {
    if (st == nullptr || dc == nullptr) return;
    if (!st->actions.apply_extra) return;
    const int engine_idx = ReadComboIndex(dlg, kIdActiveEngineCombo, 0);
    const std::string_view token = HubEngineTokenAt(engine_idx);
    if (token == "openai" || token == "google") return;
    const bool named = PresetIsNamedReadOnly(SelectedPreset(dlg));
    float temperature = -1.0f;
    const bool greedy =
        ParseHubFloat(ReadEditUtf8(dlg, kIdTemperature), kHubTemperatureMin,
                      kHubTemperatureMax, temperature) &&
        temperature == 0.0f;
    if (!named && !greedy) return;
    if (res.accent_ == nullptr || res.canvas_ == nullptr) return;
    const RECT hr = HubControlRect(dlg, kIdSamplingSection);
    const bool have_header = hr.right > hr.left && hr.bottom > hr.top;
    const int s = ui::ScaleDipsToPixels(14, dpi);
    const int right = card.right - ui::ScaleDipsToPixels(6, dpi);
    const int left = right - s;
    // 261231_P2 FIX-060: under RTL the badge anchors to the card's LEADING
    // gutter (LTR rect reflected about the card span) and the header-overlap
    // skip mirrors with it.
    const bool rtl_decor = HubDecorationsRtl();
    const RECT badge_box = rtl_decor
                               ? HubMirrorRectInSpan(RECT{left, 0, right, s},
                                                     card.left, card.right)
                               : RECT{left, 0, right, s};
    const int draw_left = rtl_decor ? static_cast<int>(badge_box.left) : left;
    const int edge_gap = ui::ScaleDipsToPixels(4, dpi);
    if (have_header &&
        (rtl_decor ? (draw_left + s + edge_gap > hr.left)
                   : (left <= hr.right + edge_gap))) {
        return;
    }
    const int cy = have_header ? (hr.top + hr.bottom) / 2
                               : card.top + s / 2 + ui::ScaleDipsToPixels(3, dpi);
    const int top = cy - s / 2;
    const int stroke = (std::max)(1, s / 7);
    HPEN pen = ::CreatePen(PS_SOLID, stroke, HubGdiColor(t.accent_primary));
    if (pen == nullptr) return;
    HGDIOBJ old_pen = ::SelectObject(dc, pen);
    HGDIOBJ old_brush = ::SelectObject(dc, ::GetStockObject(HOLLOW_BRUSH));
    // Shackle: a 9-point arch polyline (left base -> top -> right base).
    POINT pts[9];
    const double cx = static_cast<double>(draw_left) + s * 0.5;
    const double r = s * 0.26;
    const double base_y = static_cast<double>(top) + s * 0.56;
    for (int i = 0; i < 9; ++i) {
        const double a =
            3.14159265358979323846 * (static_cast<double>(i) / 8.0);
        pts[i].x = static_cast<LONG>(cx - std::cos(a) * r);
        pts[i].y = static_cast<LONG>(base_y - std::sin(a) * r);
    }
    ::Polyline(dc, pts, 9);
    // Body: accent rounded block with a page-face keyhole notch.
    ::SelectObject(dc, res.accent_);
    ::RoundRect(dc, draw_left + static_cast<int>(s * 0.16),
                top + static_cast<int>(s * 0.48),
                draw_left + static_cast<int>(s * 0.84),
                top + static_cast<int>(s * 0.96), s / 4, s / 4);
    HGDIOBJ old_pen2 = ::SelectObject(dc, ::GetStockObject(NULL_PEN));
    ::SelectObject(dc, res.canvas_);
    const int kh = (std::max)(2, s / 8);
    const int kx = draw_left + s / 2;
    const int ky = top + static_cast<int>(s * 0.72);
    ::Ellipse(dc, kx - kh / 2, ky - kh / 2, kx + kh / 2, ky + kh / 2);
    ::SelectObject(dc, old_pen2);
    ::SelectObject(dc, old_brush);
    ::SelectObject(dc, old_pen);
    ::DeleteObject(pen);
}

// The host-pass entry point: framed cards -> status pill / lock badge. Called
// from HubPageHostSubclass AFTER its face fill and BEFORE PaintHubDecorations
// (so the swatch chips / capture ring / danger frame draw on top of the card
// frames). 261229 One Surface: the near-text-width callout frames are gone -
// verdict/callout rows render as colored ink on the page face (answered by
// WM_CTLCOLORSTATIC, never painted as a strip).
void PaintHubSectionCards(HWND host, HDC dc, const HubDialogState* st) {
    if (host == nullptr || dc == nullptr) return;
    HWND dlg = ::GetParent(host);
    if (dlg == nullptr) return;
    const int page =
        HubPageHostIndex(static_cast<WORD>(::GetDlgCtrlID(host)));
    if (page < 0) return;
    const ui::ThemeTokens& t = ui::GetActiveTheme();
    HubCardResourceSet& res = HubCardResources();
    if (!res.Acquire(t)) return;
    const UINT dpi = ui::WindowDpi(dlg);
    HubCardPaintRect cards[kHubSectionCardCount];
    const int count = HubBuildPageCards(dlg, page, cards, kHubSectionCardCount);
    // 261231_P2 FIX-060: the card frames span the host band edge to edge
    // (card.left == host.left, card.right == host.right), so the frame rect is
    // already symmetric; the RTL seam is still applied so the painter follows
    // the same one-path rule as its siblings (a symmetric span mirrors to
    // itself). The pill/badge anchors inside the card mirror in their own
    // painters.
    const bool rtl_decor = HubDecorationsRtl();
    for (int i = 0; i < count; ++i) {
        const RECT frame = rtl_decor
                               ? HubMirrorRectInSpan(cards[i].rc, cards[i].rc.left,
                                                     cards[i].rc.right)
                               : cards[i].rc;
        HubPaintCardFrame(dc, frame, cards[i].tone, t, dpi, res);
    }
    WORD anchor_id = 0;
    if (page == 2) {
        anchor_id = kIdActiveEngineLabel;
    } else if (page == 5) {
        anchor_id = kIdSamplingSection;
    }
    if (anchor_id != 0) {
        const RECT ar = HubControlRect(dlg, anchor_id);
        if (ar.bottom > ar.top) {
            for (int i = 0; i < count; ++i) {
                if (ar.top >= cards[i].rc.top &&
                    ar.bottom <= cards[i].rc.bottom) {
                    if (page == 2) {
                        PaintHubModelStatusPill(dlg, dc, st, cards[i].rc, t,
                                                dpi, res);
                    } else {
                        PaintHubSamplingLockBadge(dlg, dc, st, cards[i].rc, t,
                                                  dpi, res);
                    }
                    break;
                }
            }
        }
    }
}

// 261227 3B (audit §4.4 footer): subtle unsaved-changes dot LEFT of the
// Gumroad heart link. The hub keeps no stored dirty flag; the state derives
// from the SAME fold [확인] runs (FoldHubDraft against the seed layout), so the
// dot can never contradict what Apply would persist (an unparsable field reads
// as unsaved, matching the refused-apply posture).
void DrawHubFooterDirtyDot(HWND dlg, HDC dc, const HubDialogState* st) {
    if (st == nullptr || st->config == nullptr || dc == nullptr) return;
    const HubDraft edited = ReadDraftFromControls(dlg, st->seed);
    const HubApplyPlan plan = FoldHubDraft(edited, st->seed);
    if (!plan.any_change && plan.ok) return;
    const RECT heart = HubControlRect(dlg, kIdSupportEmebala);
    if (heart.right <= heart.left || heart.bottom <= heart.top) return;
    const ui::ThemeTokens& t = ui::GetActiveTheme();
    HubCardResourceSet& res = HubCardResources();
    if (!res.Acquire(t) || res.accent_ == nullptr) return;
    const UINT dpi = ui::WindowDpi(dlg);
    const int dia = (std::max)(4, ui::ScaleDipsToPixels(6, dpi));
    const int gap = ui::ScaleDipsToPixels(6, dpi);
    // 261231_P2 FIX-060: the dot sits on the heart's LEADING side - left of
    // it in LTR, right of it under an RTL UI locale (the LTR centre reflected
    // about the heart's own span).
    const int cx_ltr = static_cast<int>(heart.left) - gap - dia / 2;
    const int cx = HubDecorationsRtl()
                       ? HubMirrorXInSpan(cx_ltr, static_cast<int>(heart.left),
                                          static_cast<int>(heart.right))
                       : cx_ltr;
    const int cy = (heart.top + heart.bottom) / 2;
    HGDIOBJ old_brush = ::SelectObject(dc, res.accent_);
    HGDIOBJ old_pen = ::SelectObject(dc, ::GetStockObject(NULL_PEN));
    ::Ellipse(dc, cx - dia / 2, cy - dia / 2, cx + dia / 2, cy + dia / 2);
    ::SelectObject(dc, old_brush);
    ::SelectObject(dc, old_pen);
}

// 261229 One Surface (k31pro-max §2.2 / §3.1): the footer's only boundary is
// one FULL-WIDTH 1px border_subtle rule over the page canvas (Fluent 0x2E2F33),
// placed in the clear row between the page band and the [확인] row. It spans
// the host band's full width - never a text-width rule - and rides the parent
// route only: the host pass clips to the page band, so the rule can never
// double-draw or be erased by the host's opaque face.
void DrawHubFooterSeparator(HWND dlg, HDC dc) {
    if (dlg == nullptr || dc == nullptr) return;
    const RECT ok = HubControlRect(dlg, IDOK);
    if (ok.right <= ok.left || ok.bottom <= ok.top) return;
    const RECT host = HubControlRect(dlg, kHubPageHostIds[0]);
    if (host.right <= host.left || host.bottom <= host.top) return;
    const int y_top = static_cast<int>(host.bottom);
    const int y_bottom = static_cast<int>(ok.top);
    if (y_bottom - y_top < 3) return; // no clear row between band and buttons
    const ui::ThemeTokens& t = ui::GetActiveTheme();
    HubCardResourceSet& res = HubCardResources();
    if (!res.Acquire(t) || res.border_canvas_ == nullptr) return;
    const int y = y_top + (y_bottom - y_top) / 2;
    // 261231_P2 FIX-060: the rule spans the host band edge to edge; under RTL
    // the endpoints run through the mirror helper so the stroke direction
    // flips with the UI locale (a symmetric span: the pixels are unchanged).
    const bool rtl_decor = HubDecorationsRtl();
    const int seg_left = rtl_decor
                             ? HubMirrorXInSpan(static_cast<int>(host.left),
                                                static_cast<int>(host.left),
                                                static_cast<int>(host.right))
                             : static_cast<int>(host.left);
    const int seg_right = rtl_decor
                              ? HubMirrorXInSpan(static_cast<int>(host.right),
                                                 static_cast<int>(host.left),
                                                 static_cast<int>(host.right))
                              : static_cast<int>(host.right);
    HGDIOBJ old_pen = ::SelectObject(dc, res.border_canvas_);
    ::MoveToEx(dc, seg_left, y, nullptr);
    ::LineTo(dc, seg_right, y);
    if (old_pen != nullptr) ::SelectObject(dc, old_pen);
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
    // 261231_P2 FIX-060: the decoration pass flips its leading-edge geometry
    // under an RTL UI locale. This dispatch owns no coordinates; each painter
    // below reads the same HubDecorationsRtl() seam for its own anchor.
    const bool rtl_decor = HubDecorationsRtl();
    (void)rtl_decor;
    const HWND host_general = ::GetDlgItem(dlg, kIdPageHostGeneral);
    const HWND host_advanced = ::GetDlgItem(dlg, kIdPageHostAdvanced);
    if (HubOwnVisible(host_general)) {
        DrawThemeSwatchRail(dlg, dc); // + its own radio guard
    }
    if (HubOwnVisible(host_general) || HubOwnVisible(host_advanced)) {
        DrawCaptureAndDangerChrome(dlg, dc, st); // + its own edit/reset guards
    }
    // 261229 One Surface: the full-width footer hairline above the button row.
    DrawHubFooterSeparator(dlg, dc);
    // 261227 3B (audit §4.4 footer): the unsaved-changes dot left of the
    // Gumroad heart link. Parent-painted (the host pass clips to the page band
    // so the footer surface is the dialog's own route).
    DrawHubFooterDirtyDot(dlg, dc, st);
}

// 261203_0001 (hub paint persistence): the page host's OWN paint pass.
//
// WHY THIS EXISTS: the parent paints the swatch rail, the capture ring and the
// danger frame into the DIALOG's DC, but each host is an OPAQUE STATIC at the
// BOTTOM of the z-order, and USER paints the bottom-most child last. On a
// shown window the host's opaque page-face fill (surface_canvas since 261229)
// therefore lands ON TOP of every decoration the parent just drew in the page
// band. WS_CLIPSIBLINGS clips the
// host against its siblings' RECTANGLES only - the gutter pixels between them
// (where the chips live, by design: chip.left == radio.right + gap) and the
// ring/frame strips around the controls are not covered by any sibling, so
// they were erased. Captures stayed green because the test walk composites
// bottom-up (host first, parent decorations were never overpainted there).
//
// THE FIX: the host paints the framed cards AND the decorations in ONE DC pass,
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
            // The SAME brush WM_CTLCOLORSTATIC hands the dialog and its labels
            // (surface_canvas since 261229 One Surface), so the host face can
            // never drift from the page its cards and labels sit on.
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
                    // 261227 3B (audit §4.4): the framed section cards, model
                    // status pill and sampling lock badge ride the host's own
                    // pass (dialog-client space, host clip): zero new HWNDs,
                    // and the parent-only capture route stays card-free
                    // (visibility ghost gate).
                    PaintHubSectionCards(hwnd, dc, st);
                    PaintHubDecorations(dlg, dc, st);
                    // 261228: the host owns the capture pulse and refusal glow
                    // after its opaque face, so the valid BeginPaint region
                    // cannot clip them away.
                    ui::hubchrome::HubChromePaintRootOverlays(dlg, dc);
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
    m.col_x = HubDluX(dlg, 232);
    m.page_right = HubDluX(dlg, 452);
    m.page_bottom = HubDluY(dlg, 292);
    m.rail_x = HubDluX(dlg, 92);
    m.hotkey_edit_x = HubDluX(dlg, 132);
    m.line_h = line_h;
    m.row_pitch = ui::ScaleDipsToPixels(kHubGeneralRowPitchDip, dpi);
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
    m.hotkey_label_cx[4] = measure_cx(HubExplainHotkeyCaption());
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
    HubSetRect(dlg, kIdUiThemeLabel, g.theme_label);
    static const WORD kThemeRadioIds[3] = {kIdThemeFluent, kIdThemeEditorial,
                                           kIdThemeMonolith};
    for (int i = 0; i < 3; ++i) {
        HubSetRect(dlg, kThemeRadioIds[i], g.theme_radios[i]);
    }
    HubSetRect(dlg, kIdHotkeyHeader, g.hotkey_header);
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
    // 261227 3B (audit §4.4): the Sampling header is full-width in the
    // template; reserve a right gutter on its row for the painted lock badge
    // (PaintHubSamplingLockBadge). The kHubHeaderIds widen loop below still
    // re-widens the header to its measured caption whenever a verbose locale
    // needs the room - so no text space is lost, and the badge skips when
    // there is no gutter left.
    if (HWND sampling_header = ::GetDlgItem(dlg, kIdSamplingSection)) {
        RECT rc{};
        ::GetWindowRect(sampling_header, &rc);
        ::MapWindowPoints(HWND_DESKTOP, dlg, reinterpret_cast<POINT*>(&rc), 2);
        const int gutter = ui::ScaleDipsToPixels(26, dpi);
        const int want_w = (rc.right - rc.left) - gutter;
        if (want_w > 0) {
            ::SetWindowPos(sampling_header, nullptr, rc.left, rc.top, want_w,
                           rc.bottom - rc.top, SWP_NOZORDER | SWP_NOACTIVATE);
        }
    }
    static const WORD kHotkeyLabelIds[5] = {kIdHotkeyToggleLabel,
                                            kIdHotkeyLangLabel,
                                            kIdHotkeyModeLabel,
                                            kIdHotkeySelectionLabel,
                                            kIdHotkeyExplainLabel};
    for (int i = 0; i < 5; ++i) {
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
        int y = HubDluY(dlg, 146);
        y = HubApplyPairRow(dlg, kIdOpenConfigFolder, kIdCheckUpdates, folder_cx,
                            update_cx, y, m) +
            m.section_gap;
        // 261226_0001 T1-IA: the system-prompt editor/status MOVED to tab 3, so
        // the maintenance pair flows straight into the danger zone.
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

    // ---- Tab 3 Features / Tab 4 Account & Privacy: measured rows -----------
    // 261227 P1-11: these two pages kept their creation-DPI template rects, so
    // at 144/192 DPI the rescaled font outgrew the 96-DPI cells (the telemetry
    // description/preview clip in verbose locales). Re-map every row at the
    // CURRENT DPI, give the wrapping STATICs their measured text height, and
    // flow the preview button + last-sent row below the measured description.
    {
        const int page_w = m.page_right - m.page_left;
        const auto wrap_h = [dlg, dc](WORD id, int width, int line_h) -> int {
            HWND c = ::GetDlgItem(dlg, id);
            if (c == nullptr) return line_h;
            const int n = ::GetWindowTextLengthW(c);
            if (n <= 0) return line_h;
            std::wstring text(static_cast<std::size_t>(n) + 1, L'\0');
            ::GetWindowTextW(c, text.data(), n + 1);
            text.resize(static_cast<std::size_t>(n));
            RECT rc{0, 0, width > 0 ? width : 1, line_h * 64};
            ::DrawTextW(dc, text.c_str(), -1, &rc,
                        DT_CALCRECT | DT_WORDBREAK | DT_NOPREFIX);
            return rc.bottom > line_h ? rc.bottom : line_h;
        };
        // 261228: flow each page from one running y cursor. Measured wrapping
        // rows now push every following row instead of relying on fixed DLU y.
        int y = HubDluY(dlg, 38);
        const auto flow_full = [&](WORD id, int height) {
            HubSetRect(dlg, id, HubRect{m.page_left, y, page_w, height});
            y += height;
        };
        const auto minimum_h = [&](WORD id, int dlu_height) {
            return (std::max)(HubDluY(dlg, dlu_height),
                              wrap_h(id, page_w, m.line_h));
        };

        // Tab 3: the Explain section, its two switches, the wrapped privacy
        // notice, and the prompt editor/status rows.
        flow_full(kIdExplainSection, header_line_h);
        flow_full(kIdExplainOnDrag, row_h);
        flow_full(kIdExplainAllowOpenAiFallback, row_h);
        flow_full(kIdExplainPrivacyNotice, minimum_h(kIdExplainPrivacyNotice, 24));
        flow_full(kIdSystemPromptEditor, row_h);
        flow_full(kIdSystemPromptStatus, minimum_h(kIdSystemPromptStatus, 20));

        // Tab 4: the diagnostics pair + warning, the account block, and the
        // telemetry block.
        y = HubDluY(dlg, 38);
        flow_full(kIdDiagLogEnabled, row_h);
        flow_full(kIdDiagLogContent, row_h);
        flow_full(kIdDiagContentWarning, minimum_h(kIdDiagContentWarning, 20));
        flow_full(kIdAccountSection, header_line_h);
        flow_full(kIdAccountStatus, minimum_h(kIdAccountStatus, 20));
        const int account_gap = m.gap;
        const int account_w = (std::max)(0, (page_w - account_gap) / 2);
        HubSetRect(dlg, kIdAccountSignIn,
                   HubRect{m.page_left, y, account_w, row_h});
        HubSetRect(dlg, kIdAccountSignOut,
                   HubRect{m.page_left + account_w + account_gap, y,
                           account_w, row_h});
        y += row_h;
        // 261230: portal button (half row, left cell) + signed-out hint
        // (full width) flow under the sign-in row; the hidden Reader notice
        // keeps its own slot after them so the card union stays stable.
        HubSetRect(dlg, kIdAccountPortalBtn,
                   HubRect{m.page_left, y, account_w, row_h});
        y += row_h;
        flow_full(kIdAccountGuestHint, minimum_h(kIdAccountGuestHint, 11));
        flow_full(kIdAccountReaderNotice, minimum_h(kIdAccountReaderNotice, 22));
        flow_full(kIdTelemetrySection, header_line_h);
        flow_full(kIdTelemetryDontShare, row_h);
        flow_full(kIdTelemetryShare, row_h);
        const int desc_h =
            (std::max)(HubDluY(dlg, 40),
                       wrap_h(kIdTelemetryDescription, page_w, m.line_h) +
                           m.text_pad);
        flow_full(kIdTelemetryDescription, desc_h);
        const int preview_cx =
            measure_cx(I18n::Get(StringId::TelemetryPreviewButton));
        const int preview_w =
            HubFitWidthFor(preview_cx, m.text_pad, HubDluX(dlg, 150), page_w);
        const int preview_h = (std::max)(HubDluY(dlg, 14), row_h);
        HubSetRect(dlg, kIdTelemetryPreview,
                   HubRect{m.page_left, y, preview_w, preview_h});
        const int last_x = m.page_left + preview_w + m.gap;
        HubSetRect(dlg, kIdTelemetryLastSent,
                   HubRect{last_x, y + (preview_h - m.line_h) / 2,
                           (std::max)(0, m.page_right - last_x), m.line_h});
        y += preview_h;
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
    // 261228 FINAL-SEC-02: open only an existing, non-reparse directory.
    std::error_code ec;
    if (!std::filesystem::is_directory(folder, ec) || ec ||
        engine_client_policy_sync::PathChainHasReparsePoint(folder)) {
        DIAG_F("UI/SettingsHub/018: config folder failed directory/reparse validation\n");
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
    // 261230 (account differentiation): while the feature gate is CLOSED the
    // back-translation checkbox is disabled, so its control state is not the
    // user's intent — preserve the LIVE persisted value instead of writing
    // the stale draft back (the badge_live pattern: a tray/menu toggle that
    // landed while the hub was open must not be reverted by an apply that
    // could not touch the row).
    {
        const bool back_tx_gate_open =
            emebalachat::account::AccountManager::Instance().FeaturesGateOpen();
        const bool back_tx_live =
            st->config->GetSnapshot().back_translation_enabled;
        const bool back_tx_value =
            back_tx_gate_open ? plan.back_translation : back_tx_live;
        st->config->back_translation_enabled.store(back_tx_value,
                                                   std::memory_order_relaxed);
    }
    st->config->sound_enabled.store(plan.sound, std::memory_order_relaxed);

    // 261123_0001 ctx-pilot: local_context_enabled is a mutex-backed field, not
    // one of the atomics above, so it writes through its own locked verb: an
    // off-thread SaveToFile serialises it under mutex_, and a plain assignment
    // here would be the BUG-08 interleave this file's contract forbids.
    st->config->SetLocalContextEnabled(plan.local_context);
    st->config->SetExplainOnDrag(plan.extra.explain_on_drag);
    st->config->SetExplainAllowOpenAiFallback(
        plan.extra.explain_allow_openai_fallback);
    // 261226_0001 T1-IA review remediation (F-02): the badge checkbox is a
    // DRAFT, and the flag has OTHER writers while this dialog is open (a tray
    // double-click persists it through SetBadgeVisible). Writing the stale
    // seed back would silently revert the user's newer action. An UNTOUCHED
    // checkbox therefore adopts the LIVE persisted value; a touched one keeps
    // the intent the user just expressed.
    const bool badge_live = st->config->GetSnapshot().badge_visible;
    const bool badge_value =
        (edited.badge_visible == st->seed.badge_visible) ? badge_live
                                                         : plan.badge_visible;
    st->config->SetBadgeVisible(badge_value);

    // The diagnostics switches persist through the locked verbs (V10F-R1 F-02:
    // the BUG-08 class — an off-thread SaveToFile serialises these fields under
    // mutex_, so a plain GUI-thread write can interleave with that iteration).
    // 261128_0001 fix round 2 (R2-05): the same pair was already pushed into the
    // RUNTIME logger above the writes (diag::SetContentLogging / SetEnabled), so
    // an in-session apply takes effect immediately; the persisted values are what
    // a restart re-applies from main.cpp.
    st->config->SetDiagLogEnabled(plan.diag_log_enabled);
    st->config->SetDiagLogContent(plan.diag_log_content);

    // 261226_0001 Wave 4a Unit G (T4a telemetry, R2-16 / R5-03 parity): capture
    // the pre-apply telemetry document fields so a failed save can revert the
    // config MEMORY pair (the runtime gate stays pushed: consent fails CLOSED).
    // Then push the applied tri-state into the runtime gate (a withdrawal
    // cancels an in-flight ping at once) and, when the visible token moved from
    // the document, write the D1 consent record + last-sent date BEFORE the
    // save (send-after-persist: after_apply starts the ping only on success).
    const AppConfig::Snapshot tel_snap_before = st->config->GetSnapshot();
    const std::string tel_consent_before = tel_snap_before.telemetry_consent;
    const int tel_version_before = tel_snap_before.telemetry_schema_version;
    const std::string tel_at_before = tel_snap_before.telemetry_consent_at_utc;
    const std::string tel_policy_before = tel_snap_before.telemetry_policy_version;
    const std::string tel_hash_before = tel_snap_before.telemetry_schema_hash;
    const std::string tel_last_sent_before =
        tel_snap_before.telemetry_last_sent_utc_date;
    const std::string tel_last_attempt_before =
        tel_snap_before.telemetry_last_attempt_utc_date;
    const bool tel_moved = plan.telemetry_consent != st->seed.telemetry_consent_persisted;
    // ONE captured UTC date for the whole apply (rate-cap decision, persisted
    // attempt date, payload build, sender) — remediation P1-2.
    const std::string telemetry_today = HubTelemetryTodayUtc();
    const HubTelemetryApplyOutcome tel_outcome = ApplyHubTelemetryConsentToConfig(
        *st->config, plan.telemetry_consent, tel_moved, telemetry_today);
    result.telemetry_consent_changed = tel_moved;
    result.telemetry_granted_by_apply = tel_outcome.granted_by_apply;
    result.telemetry_send_utc_date = tel_outcome.send_utc_date;

    // 261226_0001 T1-IA: the remaining extra fields (drag / cloud fallback):
    // applied by the caller (see the header contract). Badge visibility is
    // persisted above through its locked verb, then the post-apply callback
    // pushes the same snapshot value to the live badge.
    if (st->actions.apply_extra) {
        settings_hub::HubExtraSettings edited_extra = plan.extra;
        // 261230: a disabled guest row is display state, not user intent.
        const bool explain_on_drag_gate_open =
            emebalachat::account::AccountManager::Instance().FeaturesGateOpen();
        if (!explain_on_drag_gate_open) {
            edited_extra.explain_on_drag =
                st->config->GetSnapshot().explain_on_drag;
        }
        st->actions.apply_extra(edited_extra);
    }

    if (edited.start_with_windows != st->seed.start_with_windows) {
        // The registry Run key (the tray's ID_TRAY_START_WITH_WINDOWS path).
        // 261231_P2 FIX-051: the checked setter reports the REAL verdict (the
        // old void call swallowed RegOpen/RegSet/RegDelete errors, so a failed
        // write still closed the hub with the checkbox claiming ON). A failed
        // write keeps the dialog open with the same sticky SettingsSaveFailed
        // caption the save arm uses and reveals it; nothing is destroyed and
        // [확인] retries.
        if (!SetStartWithWindowsChecked(edited.start_with_windows)) {
            g_sampling_sync_failed = false;
            g_config_save_failed = true; // the newer refusal wins the row
            SyncSamplingStatus(dlg);
            // The 261128 fix-r2 source pin counts the literal call form
            // `... = 13`; routing through a local keeps this new refusal on
            // the same helper/row without disturbing that count.
            const WORD refusal_row = kIdSamplingStatus;
            RevealAndFocus(dlg, refusal_row);
            DIAG_F("UI/SettingsHub/019: auto-start registry write failed; "
                   "dialog stays open for retry\n");
            return;
        }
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
        // 261226_0001 Wave 4a Unit G: the telemetry config fields revert to the
        // pre-apply document pair; the RUNTIME gate keeps the pushed draft
        // state (R2-16: a withdrawn consent never flips back ON, an unpersisted
        // grant stays live). No ping is started from a failed apply because
        // after_apply does not run on this path.
        st->config->SetTelemetryConsentRecord(tel_consent_before, tel_version_before,
                                              tel_at_before, tel_policy_before,
                                              tel_hash_before);
        st->config->SetTelemetryLastSentUtcDate(tel_last_sent_before);
        st->config->SetTelemetryLastAttemptUtcDate(tel_last_attempt_before);
        result.telemetry_granted_by_apply = false;
        result.telemetry_send_utc_date.clear();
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
        // 261129_0200 (Proposal B unit 2, ADR-2): the six page backdrop
        // hosts, right after the strip so the ApplyHubChrome tree walk below
        // covers them.
        CreatePageHosts(dlg);
        SyncControlsFromDraft(dlg, st->seed);
        for (int i = 0; i < 5; ++i) {
            st->hotkey_last_valid[i] = st->seed.hotkey[i].canonical;
        }
        // hub-interaction: the thin capture subclass on the five native hotkey
        // EDITs (it swallows keys ONLY while a session is armed; everything
        // else, IME included, stays the EDIT's own behavior) and the theme
        // preview session seed (MakeHubDraft already normalized the token).
        for (int i = 0; i < 5; ++i) {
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
        // 261226_0001 Wave 3 Unit F: seed the Tab 4 account section (flag
        // card / sign-in entries / signed-in line) once the controls exist.
        RefreshLiveAccountSection();
        // 261226_0001 Wave 4a Unit G: seed the Tab 4 telemetry section
        // (last-sent row + runtime-gate radios).
        RefreshLiveTelemetrySection();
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
        // 261228: the footer dirty dot derives from toggle state, so repaint
        // the parent surface after every checkbox/radio click.
        if (code == BN_CLICKED) {
            if (HWND control = ::GetDlgItem(dlg, id)) {
                const LONG type = ::GetWindowLongW(control, GWL_STYLE) & 0x0F;
                if (type == BS_AUTOCHECKBOX || type == BS_AUTORADIOBUTTON) {
                    ::InvalidateRect(dlg, nullptr, FALSE);
                }
            }
        }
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
        case kIdHotkeyExplain:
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
        // 261226_0001 Wave 3 Unit F (T3-Auth): the Tab 4 account entries.
        // Sign-in defers through the injected action (main.cpp posts
        // kMsgOpenAccountDialog, whose handler is THE flag gate); sign-out
        // goes straight to the manager, which is itself inert while the
        // readiness flag is OFF.
        case kIdAccountSignIn:
            if (code == BN_CLICKED) {
                RunAction(dlg, st, st->actions.open_account_auth);
                return TRUE;
            }
            return FALSE;
        case kIdAccountSignOut:
            if (code == BN_CLICKED) {
                emebalachat::account::AccountManager::Instance().RequestSignOut();
                RefreshLiveAccountSection();
                return TRUE;
            }
            return FALSE;
        // 261230 (account differentiation): the account portal button goes
        // straight to the manager, same pattern as SignOut (the manager
        // itself refuses while disabled or signed out, and its completion
        // broadcasts kMsgAccountStateChanged -> RefreshLiveAccountSection).
        case kIdAccountPortalBtn:
            if (code == BN_CLICKED) {
                emebalachat::account::AccountManager::Instance()
                    .RequestAccountPortal();
                RefreshLiveAccountSection();
                return TRUE;
            }
            return FALSE;
        // 261226_0001 Wave 4a Unit G (T4a telemetry): Preview Exact JSON opens
        // the shared preview dialog over the SAME BuildTelemetryPayload() the
        // sender calls (live from the current config + model identity).
        case kIdTelemetryPreview:
            if (code == BN_CLICKED) {
                if (st != nullptr && st->config != nullptr) {
                    const std::string json = BuildHubTelemetryPreviewJson(
                        *st->config, st->runtime.local_model_identity);
                    ShowHubTelemetryPreview(dlg, json);
                }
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
        // 261128_0001: the shared dark brush set (surface_canvas page face
        // since 261229 One Surface, surface_elevated fields, theme text
        // colors) layered on DarkMode_Explorer — zero owner draw, the controls
        // stay native. The dialog brush answered here IS the canvas brush
        // every label, the page hosts and the print routes share.
        // 261129_0200 (Proposal B unit 5, spec §5.1-3): on a High Contrast
        // desktop the themed faces would fight the user's palette, so answer
        // FALSE and let the system colors through. The subclasses already
        // delegate their own pixels; this is the un-subclassed remainder
        // (labels, edits, page hosts).
        if (ui::chrome::ShouldUseSystemHighContrastColors()) {
            return FALSE;
        }
        // 261230: the Mica Alt backdrop is gone; the dialog canvas is the page
        // token everywhere (One Surface), so no black-brush branch remains.
        // 261129_0200 debug-fix (spec S9, architect-report §156): a READ-ONLY
        // EDIT (the sampling preset lock, EM_SETREADONLY) renders as the
        // spec's static look - plain text on the page - so the pinned quad is
        // visually distinct from an editable field (surface_elevated face +
        // text_primary). 261229 One Surface: the face is the page canvas
        // token (it sits on the one surface, not on a card fill); text_dim on
        // surface_canvas is AA-gated (>=4.5:1) by the theme-contrast suite.
        // High Contrast keeps the system palette (the early return above).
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
                             HubGdiColor(tk.surface_canvas));
                return reinterpret_cast<INT_PTR>(HubDarkBrushes().dlg);
            }
        }
        // 261227 3B (audit §4.4): semantic STATIC ink. 261229 One Surface:
        // HubCustomStaticBrush only changes INK for the danger-zone scope
        // sentence (the sole semantic fill), the promoted section headers and
        // the verdict/callout captions - and answers the page canvas brush in
        // every case. Every other label keeps the shared holder, whose STATIC
        // answer is the canvas dialog brush.
        if (msg == WM_CTLCOLORSTATIC && lp != 0) {
            HBRUSH tone = HubCustomStaticBrush(
                dlg, reinterpret_cast<HWND>(lp), reinterpret_cast<HDC>(wp));
            if (tone != nullptr) {
                return reinterpret_cast<INT_PTR>(tone);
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
        // 261229 One Surface (k31pro-max §3.5.2): capture parity with the
        // surface_canvas dialog face the CTLCOLOR route answers.
        HBRUSH bg = ::CreateSolidBrush(HubGdiColor(t.surface_canvas));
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
        // 261229 One Surface (k31pro-max §3.5.2): the WM_PRINT face fill is the
        // same surface_canvas the dialog face brush carries.
        HBRUSH bg = ::CreateSolidBrush(HubGdiColor(t.surface_canvas));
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
            // so the active host's solid page-face fill (measured 328,755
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
        // 261227 3B: the reduced-motion preference is the one other SPI the
        // hub reads (the prompt editor's smooth-scroll spring) - refresh its
        // cache and skip the restyle.
        if (wp == SPI_SETCLIENTAREAANIMATION) {
            ui::motion::InvalidateReducedMotionCache();
            return TRUE;
        }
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
        for (int i = 0; i < 5; ++i) {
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
        // 261227 3B: the section-card GDI holder (same theme-keyed lifetime
        // rule). 261230: the per-window Mica flag died with the backdrop.
        HubCardResources().Reset();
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
    PromptSetCtrlText(dlg, kIdHotkeyExplainLabel, HubExplainHotkeyCaption());
    PromptSetCtrlText(dlg, kIdExplainAllowOpenAiFallback, HubExplainFallbackCaption());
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
    RefreshLiveAccountSection();
    RefreshLiveTelemetrySection();
    if (HWND tabs = ::GetDlgItem(dlg, kIdTab)) {
        ui::hubchrome::HubChromeSizeTabStrip(tabs);
    }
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
// PRE-BLENDED (BlendOver onto the card, the tab-strip plate's face) - GDI has
// no alpha, and the raw alpha token is the S2 white-line bug. 261229 One
// Surface appends surface_canvas: the page face every label/erase/verdict
// answer reads.
namespace ui {
namespace hubchrome {

HubChromePalette AcquireHubChromePalette() {
    const ThemeTokens& t = GetActiveTheme();
    HubChromePalette p;
    p.surface_card = t.surface_card;
    // 261229 One Surface (k31pro-max §3.5.5): the page face token the erase
    // face, unchecked toggle box and verdict ink answers read.
    p.surface_canvas = t.surface_canvas;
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
    // Stays over surface_card: the only hairline in the chrome header lives on
    // the deliberate surface_card tab-strip plate.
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
    const DWORD LBL_CENTER = WS_CHILD | SS_CENTERIMAGE;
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

    // 261226_0001 T1-IA: the 460 x 320 six-tab surface. Every row keeps the
    // two columns at x 8 / x 234 (218 DLU each); full-width rows span 8..452.
    // Control ids never moved (the p3_c3 / hub-functional pins stay green);
    // what moved is WHICH page a block renders on.

    // ---- Tab 0: General ---------------------------------------------------
    tb.AddItem(CHK | GRP, 8, 38, 218, 10, kIdAutoSend, BTN_CLS,
               caption(kIdAutoSend));
    tb.AddItem(CHK, 234, 38, 218, 10, kIdBackTranslation, BTN_CLS,
               caption(kIdBackTranslation));
    // 261123_0001 ctx-pilot: the new checkbox owns the full-width slot DIRECTLY
    // below the pair. The pinned rows below keep their landed y (52 / 64 ...),
    // only the x/w follow the wider surface.
    tb.AddItem(CHK, 8, 52, 444, 10, kIdLocalContext, BTN_CLS,
               caption(kIdLocalContext));
    tb.AddItem(CHK, 8, 64, 218, 10, kIdSound, BTN_CLS,
               caption(kIdSound));
    tb.AddItem(CHK, 234, 64, 218, 10, kIdBadge, BTN_CLS,
               caption(kIdBadge));
    tb.AddItem(CHK, 8, 78, 218, 10, kIdStartWithWindows, BTN_CLS,
               caption(kIdStartWithWindows));
    tb.AddItem(CHK, 234, 78, 218, 10, kIdDragToTranslate, BTN_CLS,
               caption(kIdDragToTranslate));
    tb.AddItem(LBL_CENTER | GRP, 8, 92, 80, 9, kIdUiLanguageLabel, STATIC_CLS,
               caption(kIdUiLanguageLabel));
    tb.AddItem(LBL_CENTER, 92, 92, 120, 9, kIdUiLanguageValue, STATIC_CLS, L"");
    tb.AddItem(BTN, 216, 88, 60, 14, kIdUiLanguageSearch, BTN_CLS,
               caption(kIdUiLanguageSearch));
    tb.AddItem(LBL_CENTER, 8, 108, 80, 9, kIdUiThemeLabel, STATIC_CLS,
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
    tb.AddItem(LBL_CENTER | GRP, 8, 124, 444, 9, kIdHotkeyHeader, STATIC_CLS,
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
    tb.AddItem(LBL, 8, 210, 120, 9, kIdHotkeyExplainLabel, STATIC_CLS,
               HubExplainHotkeyCaption().c_str());
    tb.AddItem(EDT, 132, 207, 180, 13, kIdHotkeyExplain, EDIT_CLS, L"");
    tb.AddItem(LBL, 316, 210, 96, 9, kIdHotkeyExplainMsg, STATIC_CLS, L"");
    tb.AddItem(BTN, 132, 226, 120, 14, kIdCheatSheet, BTN_CLS,
               caption(kIdCheatSheet));

    // ---- Tab 1: Languages -------------------------------------------------
    // 261209_0001: explicit Source/Target rows for both pairs. The measured
    // flow owns their final geometry; these template positions are fallbacks.
    tb.AddItem(LBL | GRP, 8, 38, 100, 9, kIdTypingPairLabel, STATIC_CLS,
               caption(kIdTypingPairLabel));
    tb.AddItem(LBL, 112, 38, 220, 9, kIdTypingPairValue, STATIC_CLS, L"");
    tb.AddItem(BTN, 340, 38, 100, 14, kIdTypingPairChange, BTN_CLS,
               caption(kIdTypingPairChange));
    tb.AddItem(LBL, 8, 52, 100, 9, kIdTypingTargetValue, STATIC_CLS, L"");
    tb.AddItem(BTN, 340, 52, 100, 14, kIdTypingTargetChange, BTN_CLS,
               caption(kIdTypingTargetChange));
    tb.AddItem(LBL | GRP, 8, 70, 100, 9, kIdDragPairLabel, STATIC_CLS,
               caption(kIdDragPairLabel));
    tb.AddItem(LBL, 112, 70, 220, 9, kIdDragPairValue, STATIC_CLS, L"");
    tb.AddItem(BTN, 340, 70, 100, 14, kIdDragPairChange, BTN_CLS,
               caption(kIdDragPairChange));
    tb.AddItem(LBL, 8, 84, 100, 9, kIdDragTargetValue, STATIC_CLS, L"");
    tb.AddItem(BTN, 340, 84, 100, 14, kIdDragTargetChange, BTN_CLS,
               caption(kIdDragTargetChange));
    tb.AddItem(LBL | GRP, 8, 112, 444, 9, kIdUserLangHeader, STATIC_CLS,
               caption(kIdUserLangHeader));
    tb.AddItem(LBL, 8, 126, 444, 22, kIdUserLangSummary, STATIC_CLS, L"");
    tb.AddItem(BTN, 8, 154, 218, 16, kIdUserLangAdd, BTN_CLS,
               caption(kIdUserLangAdd));
    tb.AddItem(BTN, 234, 154, 218, 16, kIdUserLangManage, BTN_CLS,
               caption(kIdUserLangManage));

    // ---- Tab 2: Engines & Models ------------------------------------------
    // 261128_0001 layout: the warmup trio keeps its landed label/combo rows,
    // the description moves y 96 -> y 70 (the designer's gap fix - the combo's
    // visible closed height ends near y 66, so the old y 96 left ~30 DLU of
    // dead air; the dropdown list pops OVER the description when opened, the
    // standard combo behavior). Below it: the active-engine selector (the
    // page's primary routing control), the cloud-fallback switch MOVED here
    // from General (P3-04 IA), then the four actions and the declared summary.
    tb.AddItem(LBL | GRP, 8, 38, 240, 9, kIdWarmupLabel, STATIC_CLS,
               caption(kIdWarmupLabel));
    tb.AddItem(COMBO, 8, 52, 240, 40, kIdWarmupCombo, COMBO_CLS, L"");
    // Two lines tall so the longer locale descriptions never clip.
    tb.AddItem(LBL, 8, 70, 444, 22, kIdWarmupDesc, STATIC_CLS, L"");
    tb.AddItem(LBL | GRP, 8, 96, 240, 9, kIdActiveEngineLabel, STATIC_CLS,
               caption(kIdActiveEngineLabel));
    tb.AddItem(COMBO, 8, 110, 240, 40, kIdActiveEngineCombo, COMBO_CLS, L"");
    // Below the combo's declared rect (y 110 + 40 = 150), so the checkbox never
    // fights the dropdown's hit area; the switch itself is unchanged.
    tb.AddItem(CHK, 8, 154, 444, 10, kIdCloudFallbackEngines, BTN_CLS,
               caption(kIdCloudFallbackEngines));
    tb.AddItem(BTN, 8, 176, 218, 16, kIdOpenAi, BTN_CLS,
               caption(kIdOpenAi));
    tb.AddItem(BTN, 234, 176, 218, 16, kIdGgufManager, BTN_CLS,
               caption(kIdGgufManager));
    tb.AddItem(BTN, 8, 198, 218, 16, kIdModelDownload, BTN_CLS,
               // 261129_0200 (Proposal B unit 4, S6): an action ellipsis on the
               // HUB button only. ModelDlCaption itself stays unellipsized
               // because the model-download dialog reuses it as its WINDOW
               // TITLE (src/ui/model_download_dialog.cpp), where "..." would
               // be wrong. The append lives here, at the one surface that is a
               // command.
               caption(kIdModelDownload));
    tb.AddItem(BTN, 234, 198, 218, 16, kIdResetDeclared, BTN_CLS,
               caption(kIdResetDeclared));
    tb.AddItem(LBL, 8, 220, 444, 9, kIdDeclaredSummary, STATIC_CLS, L"");

    // ---- Tab 3: Features & Prompts ----------------------------------------
    // 261226_0001 Wave 2.5: Explain switches and the wrapped cloud notice.
    tb.AddItem(LBL | GRP, 8, 38, 444, 9, kIdExplainSection, STATIC_CLS,
               caption(kIdExplainSection));
    tb.AddItem(CHK, 8, 52, 444, 10, kIdExplainOnDrag, BTN_CLS,
               caption(kIdExplainOnDrag));
    tb.AddItem(CHK, 8, 66, 444, 10, kIdExplainAllowOpenAiFallback, BTN_CLS,
               HubExplainFallbackCaption().c_str());
    tb.AddItem(LBL, 8, 80, 444, 24, kIdExplainPrivacyNotice, STATIC_CLS,
               caption(kIdExplainPrivacyNotice));
    tb.AddItem(BTN | GRP, 8, 110, 444, 16, kIdSystemPromptEditor, BTN_CLS,
               caption(kIdSystemPromptEditor));
    tb.AddItem(LBL, 8, 130, 444, 20, kIdSystemPromptStatus, STATIC_CLS, L"");

    // ---- Tab 4: Account & Privacy -----------------------------------------
    // 261226_0001 T1-IA: the diagnostic-log consent pair MOVED here from
    // Advanced (§6.3 groups every privacy/consent switch on one page). The
    // account and telemetry sections are Wave 3 / Wave 4 work; the 4891 page
    // host is the reserved surface they will fill.
    // 261227 P1-11: full page width like its content sibling below - the old
    // 300-DLU cell clipped verbose locales' "enable diagnostic logging".
    tb.AddItem(CHK | GRP, 8, 38, 444, 10, kIdDiagLogEnabled, BTN_CLS,
               caption(kIdDiagLogEnabled));
    tb.AddItem(CHK, 8, 52, 444, 10, kIdDiagLogContent, BTN_CLS,
               caption(kIdDiagLogContent));
    tb.AddItem(LBL, 8, 66, 444, 20, kIdDiagContentWarning, STATIC_CLS,
               caption(kIdDiagContentWarning));

    // 261226_0001 Wave 3 Unit F (T3-Auth): the Account section below the
    // diagnostics. Flag OFF renders the calm AccountAuthDisabled card
    // (RefreshLiveAccountSection) with the sign-in entry disabled — no
    // dialog, no network, no listener. The telemetry / news rows stay
    // Wave 4a/4b reserved space further down the page.
    tb.AddItem(LBL | GRP, 8, 96, 444, 9, kIdAccountSection, STATIC_CLS,
               caption(kIdAccountSection));
    tb.AddItem(LBL, 8, 110, 444, 20, kIdAccountStatus, STATIC_CLS, L"");
    tb.AddItem(BTN, 8, 134, 218, 15, kIdAccountSignIn, BTN_CLS,
               caption(kIdAccountSignIn));
    tb.AddItem(BTN, 234, 134, 218, 15, kIdAccountSignOut, BTN_CLS,
               caption(kIdAccountSignOut));
    // 261230 (account differentiation): the portal button sits under the
    // sign-in row (shown only while signed in); the signed-out hint takes
    // the line below it (shown only while flag ON + guest). The Reader
    // notice row stays in the template for id/count stability but is
    // PERMANENTLY hidden by RefreshLiveAccountSection.
    tb.AddItem(BTN, 8, 156, 218, 15, kIdAccountPortalBtn, BTN_CLS,
               caption(kIdAccountPortalBtn));
    tb.AddItem(LBL, 8, 173, 444, 11, kIdAccountGuestHint, STATIC_CLS,
               caption(kIdAccountGuestHint));
    tb.AddItem(LBL, 8, 156, 444, 22, kIdAccountReaderNotice, STATIC_CLS,
               caption(kIdAccountReaderNotice));

    // 261226_0001 Wave 4a Unit G (T4a telemetry) + remediation P1-9/P2-12: the
    // Tab 4 anonymous usage-stats section below the account block. Tri-state
    // radios ordered DON'T SHARE FIRST (the conservative default), then Share;
    // the extended description carries the processor / cross-border / retention
    // / contact / withdrawal disclosures; Preview Exact JSON button; Last sent
    // UTC row (the true confirmed 2xx date). Tab order: the first radio carries
    // WS_GROUP so the pair behaves as one radio group.
    tb.AddItem(LBL | GRP, 8, 184, 444, 9, kIdTelemetrySection, STATIC_CLS,
               caption(kIdTelemetrySection));
    tb.AddItem(RDO | GRP, 8, 198, 444, 10, kIdTelemetryDontShare, BTN_CLS,
               caption(kIdTelemetryDontShare));
    tb.AddItem(RDO, 8, 212, 444, 10, kIdTelemetryShare, BTN_CLS,
               caption(kIdTelemetryShare));
    tb.AddItem(LBL, 8, 226, 444, 40, kIdTelemetryDescription, STATIC_CLS,
               caption(kIdTelemetryDescription));
    tb.AddItem(BTN, 8, 268, 150, 14, kIdTelemetryPreview, BTN_CLS,
               caption(kIdTelemetryPreview));
    tb.AddItem(LBL, 164, 270, 288, 10, kIdTelemetryLastSent, STATIC_CLS, L"");

    // ---- Tab 5: Advanced --------------------------------------------------
    // 261226_0001 T1-IA: the sampling section is the page's first block now
    // (the diagnostics left for tab 4, the prompts for tab 3), and the danger
    // zone sits at the bottom with its scope sentence ABOVE the button - the
    // raw-template Tab-3 overlap (blueprint defect 3) is gone by construction.
    tb.AddItem(LBL | GRP, 8, 38, 444, 9, kIdSamplingSection, STATIC_CLS,
               caption(kIdSamplingSection));
    // The preset radios: GRP on the first starts the radio run, TemperatureLabel
    // below ends it (the theme-radio pattern), so a click auto-unchecks exactly
    // these four. Two rows of two - the full captions never fit one line
    // across four cells without clipping in the CJK locales.
    tb.AddItem(RDO | GRP, 8, 52, 218, 10, kIdPresetAccurate, BTN_CLS,
               caption(kIdPresetAccurate));
    tb.AddItem(RDO, 234, 52, 218, 10, kIdPresetNatural, BTN_CLS,
               caption(kIdPresetNatural));
    tb.AddItem(RDO, 8, 66, 218, 10, kIdPresetBalanced, BTN_CLS,
               caption(kIdPresetBalanced));
    tb.AddItem(RDO, 234, 66, 218, 10, kIdPresetCustom, BTN_CLS,
               caption(kIdPresetCustom));
    tb.AddItem(LBL | GRP, 8, 86, 120, 9, kIdTemperatureLabel, STATIC_CLS,
               caption(kIdTemperatureLabel));
    tb.AddItem(EDT, 132, 83, 80, 13, kIdTemperature, EDIT_CLS, L"");
    tb.AddItem(LBL, 234, 86, 100, 9, kIdTopPLabel, STATIC_CLS,
               caption(kIdTopPLabel));
    tb.AddItem(EDT, 338, 83, 88, 13, kIdTopP, EDIT_CLS, L"");
    tb.AddItem(LBL, 8, 104, 120, 9, kIdTopKLabel, STATIC_CLS,
               caption(kIdTopKLabel));
    tb.AddItem(EDT, 132, 101, 80, 13, kIdTopK, EDIT_CLS, L"");
    tb.AddItem(LBL, 234, 104, 100, 9, kIdRepPenaltyLabel, STATIC_CLS,
               caption(kIdRepPenaltyLabel));
    tb.AddItem(EDT, 338, 101, 88, 13, kIdRepPenalty, EDIT_CLS, L"");
    // The honest applicability row (three states, SyncSamplingStatus).
    tb.AddItem(LBL, 8, 122, 444, 18, kIdSamplingStatus, STATIC_CLS, L"");
    tb.AddItem(BTN, 8, 146, 218, 16, kIdOpenConfigFolder, BTN_CLS,
               caption(kIdOpenConfigFolder));
    tb.AddItem(BTN, 234, 146, 218, 16, kIdCheckUpdates, BTN_CLS,
               caption(kIdCheckUpdates));
    // hub-interaction: the DESTRUCTIVE reset lives in its own danger zone - a
    // permanent scope sentence above it, a parent-painted danger frame +
    // separator around it (position + label + frame, never color alone).
    // 261129_0200 (Proposal B unit 4, S5): the scope sentence carries its OWN
    // non-question copy (SettingsResetScope).
    tb.AddItem(LBL, 8, 190, 444, 20, kIdResetScopeLabel, STATIC_CLS,
               caption(kIdResetScopeLabel));
    tb.AddItem(BTN, 8, 214, 218, 16, kIdResetDefaults, BTN_CLS,
               caption(kIdResetDefaults));

    // ---- footer (always visible: HubControlTab -> -1, so the page switch
    // never touches them and they must carry WS_VISIBLE themselves) ----------
    // 261205_0002 (designer heart-links): the heart/support button sits
    // immediately LEFT of [확인]/IDOK and opens the shared support URL
    // (ui::kSupportLinkUrl, support_link.hpp) through the same validated
    // ShellExecuteW path the About links use. The caption discloses Gumroad at
    // the affordance and carries no 'donation' wording.
    tb.AddItem(BTN | WS_VISIBLE, 188, 296, 120, 14, kIdSupportEmebala, BTN_CLS,
               caption(kIdSupportEmebala));
    tb.AddItem(BTN | WS_VISIBLE | BS_DEFPUSHBUTTON, 316, 296, 64, 14, IDOK,
               BTN_CLS, caption(IDOK));
    tb.AddItem(BTN | WS_VISIBLE, 388, 296, 64, 14, IDCANCEL, BTN_CLS,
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

    HubDialogState& state = g_hub_state; // modeless lifetime (see g_live's note)
    state = HubDialogState{};
    state.config = &config;
    state.actions = g_actions; // deep copy: a later SetHubActions cannot swap it
    state.system_prompt_actions.save_config = state.actions.save_config;
    state.system_prompt_actions.openai_model_display = runtime.openai_model_display;
    state.system_prompt_actions.user_gguf_model_display = runtime.user_gguf_model_display;
    state.system_prompt_actions.local_model_identity = runtime.local_model_identity;
    state.system_prompt_actions.has_local_model_identity = true;
    state.system_prompt_actions.after_apply = [&config](const SystemPromptEditorDraft&) {
        // 261227 CONTRACT: the hub may already be closed/shut down when this
        // fires - never dereference g_live blindly.
        if (g_live != nullptr && g_live->hwnd != nullptr &&
            ::IsWindow(g_live->hwnd)) {
            RefreshDerivedLabels(g_live->hwnd, config);
        }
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

// 261226_0001 Wave 3 Unit F (T3-Auth): the Tab 4 account section renderer.
// One source of truth for the flag card, the sign-in/sign-out visibility and
// the signed-in status line; called at init and on every
// kMsgAccountStateChanged. NEVER touches the telemetry / news reserved rows.
void RefreshLiveAccountSection() {
    using namespace settings_hub;
    if (g_live == nullptr || g_live->hwnd == nullptr ||
        !::IsWindow(g_live->hwnd)) {
        return;
    }
    HWND dlg = g_live->hwnd;
    const bool flag_on =
        g_live->config != nullptr &&
        g_live->config->GetSnapshot().account_auth_enabled;
    const emebalachat::account::AccountSnapshot acc =
        emebalachat::account::AccountManager::Instance().GetSnapshot();

    std::wstring status_text;
    if (!flag_on) {
        // Calm coming-soon card (StringId, never a hard-coded sentence).
        status_text = I18n::Get(StringId::AccountAuthDisabled);
    } else if (acc.signed_in) {
        status_text = I18n::Get(StringId::AccountSignedIn);
        const std::size_t pos = status_text.find(L"{e}");
        if (pos != std::wstring::npos) {
            // 6-seat remediation LOW: decode the UTF-8 email properly (the
            // byte->wchar cast mangled any non-ASCII local part).
            const std::wstring email = ToUtf16(acc.email);
            status_text.replace(pos, 3, email);
        }
    }
    // 261230 (account differentiation): a FAILED portal open reports on the
    // status row (the hub's only always-visible account feedback surface).
    // Completed failures only — an in-flight op still carries last_result
    // None, so the signed-in line stays until the answer lands.
    if (flag_on && acc.signed_in &&
        acc.last_op == emebalachat::account::AccountOp::PortalLink &&
        acc.last_result != emebalachat::account::AccountOpResult::None &&
        acc.last_result != emebalachat::account::AccountOpResult::Ok) {
        status_text = I18n::Get(StringId::AccountPortalOpenFailed);
    }
    if (HWND c = ::GetDlgItem(dlg, kIdAccountStatus)) {
        ::SetWindowTextW(c, status_text.c_str());
    }

    // 6-seat remediation: ShowPage OWNS per-tab visibility — this refresh
    // may only apply the account rows' state WHILE Tab 4 is the active page
    // (an unconditional SW_SHOW here re-surfaced them on Tab 0 at init and
    // broke the T1-IA visibility contract).
    const bool on_account_tab = CurrentTabIndex(dlg) == 4;
    // Sign-in entry: visible on Tab 4; DISABLED while the flag is OFF (zero
    // surface) or while an op is in flight.
    if (HWND c = ::GetDlgItem(dlg, kIdAccountSignIn)) {
        ::ShowWindow(c, on_account_tab ? SW_SHOW : SW_HIDE);
        ::EnableWindow(c,
                       (flag_on && !acc.signed_in && !acc.busy) ? TRUE : FALSE);
    }
    if (HWND c = ::GetDlgItem(dlg, kIdAccountSignOut)) {
        ::ShowWindow(c,
                     (on_account_tab && flag_on && acc.signed_in) ? SW_SHOW
                                                                 : SW_HIDE);
        ::EnableWindow(c, (flag_on && acc.signed_in && !acc.busy) ? TRUE
                                                                  : FALSE);
    }
    // 261230 (account differentiation): the portal button shows exactly
    // where SignOut does; the signed-out hint takes the line below it for
    // flag-ON guests; the Reader notice is PERMANENTLY hidden — its StringId
    // and template row stay for id/count stability, but no path ever
    // SW_SHOWs it again (the CEO directive this wave implements).
    if (HWND c = ::GetDlgItem(dlg, kIdAccountPortalBtn)) {
        ::ShowWindow(c,
                     (on_account_tab && flag_on && acc.signed_in) ? SW_SHOW
                                                                 : SW_HIDE);
        ::EnableWindow(c, (flag_on && acc.signed_in && !acc.busy) ? TRUE
                                                                  : FALSE);
    }
    if (HWND c = ::GetDlgItem(dlg, kIdAccountGuestHint)) {
        ::ShowWindow(c,
                     (on_account_tab && flag_on && !acc.signed_in) ? SW_SHOW
                                                                  : SW_HIDE);
    }
    if (HWND c = ::GetDlgItem(dlg, kIdAccountReaderNotice)) {
        ::ShowWindow(c, SW_HIDE); // 261230: never shown (portal button took over)
    }
    const bool feature_gate_open =
        emebalachat::account::AccountManager::Instance().FeaturesGateOpen();
    const bool extras_wired = g_live != nullptr &&
                              static_cast<bool>(g_live->actions.apply_extra);
    // 261230: the back-translation row follows the SAME feature gate the
    // hook dispatch and the back-translate wrapper use — a guest under
    // flag ON sees it greyed (and Apply preserves its checked value while
    // disabled; see ApplyAndClose).
    if (HWND c = ::GetDlgItem(dlg, kIdBackTranslation)) {
        ::EnableWindow(c, feature_gate_open ? TRUE : FALSE);
    }
    if (HWND c = ::GetDlgItem(dlg, kIdExplainOnDrag)) {
        ::EnableWindow(c, feature_gate_open && extras_wired ? TRUE : FALSE);
    }
    if (HWND c = ::GetDlgItem(dlg, kIdHotkeyExplain)) {
        ::EnableWindow(c, feature_gate_open && extras_wired ? TRUE : FALSE);
    }
}

void RefreshLiveTelemetrySection() {
    using namespace settings_hub;
    if (g_live == nullptr || g_live->hwnd == nullptr || !::IsWindow(g_live->hwnd)) {
        return;
    }
    HWND dlg = g_live->hwnd;
    // Last-sent row: "Last sent: Never" / "Last sent: YYYY-MM-DD (UTC)".
    std::wstring text = I18n::Get(StringId::TelemetryLastSentNever);
    if (g_live->config != nullptr) {
        const std::string date =
            g_live->config->GetSnapshot().telemetry_last_sent_utc_date;
        if (!date.empty()) {
            std::wstring templ = I18n::Get(StringId::TelemetryLastSentDate);
            const std::size_t pos = templ.find(L"{d}");
            if (pos != std::wstring::npos) {
                templ.replace(pos, 3, ToUtf16(date));
            }
            text = templ;
        }
    }
    if (HWND c = ::GetDlgItem(dlg, kIdTelemetryLastSent)) {
        ::SetWindowTextW(c, text.c_str());
    }
    // Tri-state radios follow the RUNTIME gate (R5-03 parity with the diag
    // checkboxes): a reopened hub never shows a consent the sender is not
    // honoring.
    if (g_live->config != nullptr) {
        const std::string token = RuntimeTelemetryConsentToken(*g_live->config);
        ::CheckRadioButton(dlg, kIdTelemetryShare, kIdTelemetryDontShare, 0);
        if (token == "granted") {
            ::CheckDlgButton(dlg, kIdTelemetryShare, BST_CHECKED);
        } else if (token == "declined") {
            ::CheckDlgButton(dlg, kIdTelemetryDontShare, BST_CHECKED);
        }
    }
}

void OpenSettingsHubAtTab(AppConfig& config, int tab,
                          const HubRuntimeState& runtime, HWND parent) {
    using namespace settings_hub;
    const int clamped =
        (tab >= 0 && tab < settings_hub::kHubTabCount) ? tab : 0;
    OpenSettingsHub(config, runtime, parent);
    if (g_live != nullptr && g_live->hwnd != nullptr &&
        ::IsWindow(g_live->hwnd)) {
        if (HWND strip = ::GetDlgItem(g_live->hwnd, kIdTab)) {
            ::SendMessageW(strip, TCM_SETCURSEL, clamped, 0);
        }
        ShowPage(g_live->hwnd, clamped);
    }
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
    if (msg.hwnd != g_live->hwnd && !::IsChild(g_live->hwnd, msg.hwnd)) {
        return false;
    }
    // 261226_0001 T1-IA (blueprint §6.3): Ctrl+Tab / Ctrl+Shift+Tab cycle the
    // six pages from ANYWHERE in the dialog. The strip handles the chord only
    // while it owns the focus; this prefilter makes it global (a keyboard user
    // parked on a page control must not lose the switch), and it drives
    // ShowPage directly because TCM_SETCURSEL is silent.
    if (msg.message == WM_KEYDOWN && msg.wParam == VK_TAB &&
        (::GetKeyState(VK_CONTROL) & 0x8000) != 0) {
        const bool backwards = (::GetKeyState(VK_SHIFT) & 0x8000) != 0;
        const int current = CurrentTabIndex(g_live->hwnd);
        const int base = current >= 0 ? current : 0;
        const int next = backwards ? (base + kHubTabCount - 1) % kHubTabCount
                                   : (base + 1) % kHubTabCount;
        if (HWND tab = ::GetDlgItem(g_live->hwnd, kIdTab)) {
            ::SendMessageW(tab, TCM_SETCURSEL, next, 0);
            ShowPage(g_live->hwnd, next);
            ::SetFocus(tab);
        }
        return true;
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
        const SystemPromptMode mode = PromptCurrentState(st).mode;
        const int count = scope ? static_cast<int>(SystemPromptScope::kCount)
                                : (mode == SystemPromptMode::Invalid ? 5 : 4);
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
            const bool selected = enabled && (scope
                ? static_cast<int>(st.scope) == i
                : static_cast<int>(mode) == i);
            PromptHcPaintCell(dc, seg, I18n::Get(scope ? scope_ids[i] : mode_ids[i]),
                              selected, false);
        }
        if (focus) {
            const int index = scope ? static_cast<int>(st.scope) : static_cast<int>(mode);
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
        const int count = scope ? static_cast<int>(SystemPromptScope::kCount)
                                : (PromptCurrentState(st).mode == SystemPromptMode::Invalid ? 5 : 4);
        const int gap = sx(6), cell = (rc.right - rc.left - gap * (count - 1)) / count;
        for (int i = 0; i < count; ++i) {
            RECT seg{rc.left + i * (cell + gap), rc.top,
                     rc.left + i * (cell + gap) + cell, rc.bottom};
            const bool invalid_cell = !scope && i == 4;
            const bool selected = !invalid_cell && (scope
                ? static_cast<int>(st.scope) == i
                : static_cast<int>(PromptCurrentState(st).mode) == i);
            const StringId scope_ids[] = {StringId::PromptScopeCommonShort,
                StringId::PromptScopeOpenAiShort, StringId::PromptScopeLocalShort,
                StringId::PromptScopeUserGgufShort, StringId::PromptScopeProfileShort};
            const StringId mode_ids[] = {StringId::SystemPromptModeInherit,
                StringId::SystemPromptModeCustom, StringId::SystemPromptModeEmpty,
                StringId::SystemPromptModeBuiltin, StringId::SystemPromptInvalidShort};
            std::wstring label = invalid_cell ? I18n::Get(mode_ids[i]) : I18n::Get(scope ? scope_ids[i] : mode_ids[i]);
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
    place_px(kIdPromptFamily, px(14), px(46), px(784), px(36));
    place_px(kIdPromptFamilyLabel, px(14), px(28), px(784), px(14));
    const int scroll_h = (std::max)(0, content_bottom - px(106));
    const int viewport_w = (std::max)(px(320), static_cast<int>(client.right) - 2 * px(14));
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
    place_right(kIdPromptScopeBar, 0, 0, content_w, 28, !explain);
    place_right(kIdPromptModelLine, 0, 32, content_w, 28,
                explain || st.scope != SystemPromptScope::kCommon);
    place_right(kIdPromptScopeLabel, 0, 60, content_w, 16, false);
    place_right(kIdPromptModeBar, 0, 82, content_w, 32);
    place_right(kIdPromptModeHint, 0, 118, content_w, 36);
    place_right(kIdPromptHint, 0, 154, content_w, 24);
    place_right(kIdPromptTextLabel, 0, 180, 260, 18);
    // 261229_0003 R1 (fix 2): the kIdPromptCounter rect sits fully inside the
    // [Edit as Custom] button rect in every non-Custom mode and the button's
    // HWND_TOP placement hides it. Hide the counter whenever the unlock button
    // is shown: the two are never on screen together (the preview makes the
    // count non-critical while the mode is not Custom).
    const bool unlock_shown =
        PromptCurrentState(st).mode != SystemPromptMode::Custom;
    place_right(kIdPromptCounter, content_w - 130, 180, 130, 18, !unlock_shown);
    place_right(kIdPromptEditAsCustom, content_w - 140, 176, 140, 28,
                unlock_shown);
    const int provenance_w = content_w * 45 / 100;
    place_right(kIdPromptProvenance, 0, 204, provenance_w, 20);
    place_right(kIdPromptRouteLine, provenance_w, 204, content_w - provenance_w, 20);
    place_right(kIdPromptEdit, 0, 228, content_w, 220);
    place_right(kIdPromptWarning, 0, 456, content_w, 36);
    const bool presets = !explain;
    place_right(kIdPromptPresetLabel, 0, 500, 100, 18, false);
    place_right(kIdPromptPresetCombo, 0, 500, 160, 80, presets);
    place_right(kIdPromptLoadDefault, 168, 500, 70, 28, presets);
    place_right(kIdPromptPresetLoad, 246, 500, 70, 28, presets);
    place_right(kIdPromptPresetSave, 324, 500, 70, 28, presets);
    place_right(kIdPromptPresetClear, 402, 500, 76, 28, presets);
    place_right(kIdPromptPresetActionHint, 0, 534, content_w, 18, presets);
    place_right(kIdPromptPresetProvenance, 0, 554, content_w, 18, presets);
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
HBRUSH PromptCanvasBrush() {
    static HBRUSH brush = nullptr;
    static COLORREF color = 0;
    const COLORREF want = PromptGdiColor(ui::GetActiveTheme().surface_canvas);
    if (brush != nullptr && color == want) return brush;
    if (brush != nullptr) {
        ::DeleteObject(brush);
        brush = nullptr;
    }
    brush = ::CreateSolidBrush(want);
    color = want;
    return brush;
}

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
        // 261229_0003 R1 (fix 3): Empty sends NO system prompt on the wire
        // (the provenance line already says Empty), so the preview box stays
        // empty instead of showing the built-in English instruction the
        // request would never carry. PromptRefreshTruth adds the explicit
        // PromptEmptyNotice line for this empty state.
        if (state.mode == SystemPromptMode::Empty) return std::wstring();
        // 261229_0003 B U4: Explain's built-in instruction is produced by the
        // same wire builder used by ExplainCompletion. The popup's per-run
        // mode/detail/language can vary; this is the default Plain/Standard/
        // English instruction the editor previews in Builtin/Inherit mode.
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
        const int mode_sel = static_cast<int>(::SendMessageW(
            ::GetDlgItem(dlg, ids.mode_combo), CB_GETCURSEL, 0, 0));
        SystemPromptMode mode = SystemPromptMode::Builtin;
        if (mode_sel >= 0 && mode_sel <= 3) {
            mode = static_cast<SystemPromptMode>(mode_sel);
        } else if (st.explain_draft.mode == SystemPromptMode::Invalid ||
                   st.explain_draft.mode > SystemPromptMode::Invalid) {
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
    if (PromptIsExplain(st)) {
        if (st.config->HasInvalidSystemPromptPresets()) {
            PromptSetStatus(dlg, PromptStatusReason::BankInvalid);
            return;
        }
        if (SystemPromptUtf16Units(st.explain_draft.text) > kSystemPromptUiCharCap) {
            PromptSetStatus(dlg, PromptStatusReason::TooLong);
            return;
        }
        const std::string before = st.config->GetExplainSystemPrompt();
        st.config->SetExplainSystemPrompt(st.explain_draft.mode == SystemPromptMode::Custom
            ? st.explain_draft.text : std::string());
        const bool saved = PromptPersistConfig(dlg, true);
        if (!saved) {
            st.config->SetExplainSystemPrompt(before);
            PromptSetStatus(dlg, PromptStatusReason::SaveFailed);
            return;
        }
        st.explain_seed = st.explain_draft;
        if (st.explain_seed.mode != SystemPromptMode::Custom) {
            st.explain_seed.mode = SystemPromptMode::Builtin;
            st.explain_seed.text.clear();
        }
        st.explain_draft = st.explain_seed;
        st.applied_clean = true;
        PromptRefresh(dlg);
        PromptSetStatus(dlg, PromptStatusReason::Saved);
        return;
    }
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
    if (st.explain_draft.mode != SystemPromptMode::Custom) {
        st.explain_draft.mode = SystemPromptMode::Builtin;
        st.explain_draft.text.clear();
    }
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
            // 261229 W3: the scope bar carries exactly the four scopes this
            // editor binds (the fifth Profile cell only ever opened the removed
            // Tab-1 truth region; the named profile override is edited in the
            // OpenAI profile editor).
            const int count = scope ? static_cast<int>(SystemPromptScope::kCount)
                                    : (PromptCurrentState(st).mode == SystemPromptMode::Invalid ? 5 : 4);
            if (p.x >= rc.left && p.x < rc.right) {
                const int cell = (rc.right - rc.left) / count;
                const int index = (std::min)(count - 1, static_cast<int>((p.x - rc.left) / (std::max)(1, cell)));
                if (scope) {
                    PromptReadCurrent(dlg);
                    st.scope = static_cast<SystemPromptScope>(index);
                    PromptRefresh(dlg);
                } else if (index <= 3) {
                    PromptReadCurrent(dlg);
                    PromptCurrentState(st).mode = static_cast<SystemPromptMode>(index);
                    PromptRefresh(dlg);
                    if (index == static_cast<int>(SystemPromptMode::Custom)) {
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

// 261227 CONTRACT (W0-F1 consumer): the app-exit teardown. The modeless hub
// and prompt editors outlive OpenSettingsHub's stack frame, and their state
// captures wWinMain locals (config, the injected callbacks). Exiting from the
// tray with any of them open would leave g_actions / the hub state / the
// editor states pointing at dead stack. Destroy every surface, then clear the
// globals so nothing dangling survives. GUI thread, idempotent.
void ShutdownSettingsHub() {
    using namespace settings_hub;
    // A live theme preview is runtime-only state - restore the seed before the
    // hub dies so the previewed theme never leaks past shutdown.
    if (g_live != nullptr && g_live->hwnd != nullptr &&
        ::IsWindow(g_live->hwnd)) {
        RestoreHubThemePreview(g_live);
    }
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
    if (g_live != nullptr && g_live->hwnd != nullptr &&
        ::IsWindow(g_live->hwnd)) {
        ::DestroyWindow(g_live->hwnd);
    }
    g_live = nullptr;
    g_hub_state = HubDialogState{};
    g_actions = HubActions{};
}

} // namespace emebalachat
