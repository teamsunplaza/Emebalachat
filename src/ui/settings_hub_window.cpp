// V10F UX-2 (261122_0002 P3-C3): the settings hub. See settings_hub_window.hpp
// for the contract; this TU holds the pure plan (SECTION A, headless-tested by
// tests/p3_c3_tests.inc) and the only window-creating code (SECTION B, linked
// but never entered by the suite).

#include "settings_hub_window.hpp"
// 270101 W1R Wave E1-H: the hub TUs' shared seam (shell + prompt editor).
#include "settings_hub_internal.hpp"

#include "diag_logger.hpp"  // 270102 E4-A: canonical Emebala_common header
#include "../engine_client_policy_sync.hpp" // 261128_0001 fix-r1 (R1-08): the apply-path
                                          // sampling-policy sync (status surfaced in
                                          // kIdSamplingStatus)
#include "../hook.hpp"          // KeyboardHook::ParseHotkey / HotkeySpecToDisplayString
#include "../openai_compatible_client.hpp" // 261229_0003 B U4: Explain built-in preview
#include "unicode_utils.hpp"  // 270102 E4-A: canonical Emebala_common header // ToUtf8 / ToUtf16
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
#include "theme.hpp" // ui::SetActiveTheme / GetActiveTheme (theme preview + CTLCOLOR)
// 270101 W1R Wave E2-H: dpi.hpp moved with the measured layout engine to
// settings_hub_paint.cpp.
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

#include <cstdio>  // std::snprintf (the chrome palette theme key)
#include <cstdlib> // strtod / strtol (C locale is the process default)
#include <cwchar>  // std::swprintf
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
} // namespace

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

namespace {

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

} // namespace

// 270101 W1R Wave E2-H: promoted out of the shell's anonymous namespace so
// the paint TU shares the hotkey edit table (DrawCaptureAndDangerChrome and
// ApplyHubMeasuredLayout); settings_hub_internal.hpp carries the extern, the
// definition stays here.
const WORD kHotkeyEditIds[5] = {kIdHotkeyToggle, kIdHotkeyLang, kIdHotkeyMode,
                                kIdHotkeySelection, kIdHotkeyExplain};

// The process-wide injection slot + the live window (GUI-thread-only:
// SetHubActions at startup, the rest inside the dialog proc). No lock.
namespace {
HubActions g_actions;
} // namespace

// 270101 W1R Wave E1-H: promoted out of the shell's anonymous
// namespace so the prompt-editor TU can read the live hub;
// settings_hub_internal.hpp carries the extern, the definition
// stays here (GUI-thread-only, unchanged).
HubDialogState* g_live = nullptr;

namespace {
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
} // namespace

// 270101 W1R Wave E1-H: shared with the prompt-editor TU
// (settings_hub_internal.hpp declares them; the definitions stay here).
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
namespace {

void SetCtrlText(HWND dlg, int id, std::wstring_view text) {
    PromptSetCtrlText(dlg, id, text);
}

void SetCtrlEnabled(HWND dlg, int id, bool enabled) {
    PromptSetCtrlEnabled(dlg, id, enabled);
}

bool IsChecked(HWND dlg, int id) {
    return ::IsDlgButtonChecked(dlg, id) == BST_CHECKED;
}

} // namespace

// 270101 W1R Wave E2-H: promoted out of the shell's anonymous namespace so
// the paint TU reuses the same control-read idiom (PaintHubSamplingLockBadge);
// settings_hub_internal.hpp carries the declarations, the definitions stay here.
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

namespace {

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

} // namespace

// The selected preset radio, from the LIVE control state (not the draft): the
// runtime lock must follow what the user actually sees, exactly like the
// status row follows the live combo and the live temperature field.
// 270101 W1R Wave E2-H: promoted out of the shell's anonymous namespace for
// the paint TU (PaintHubSamplingLockBadge); settings_hub_internal.hpp carries
// the declarations.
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

namespace {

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

} // namespace

// Reads every editable control back into the draft (the seed supplies the
// fields that have no control: ui_language and the model/registry values the
// hub applies outside AppConfig).
// 270101 W1R Wave E2-H: promoted out of the shell's anonymous namespace for
// the paint TU (DrawHubFooterDirtyDot's unsaved-changes fold);
// settings_hub_internal.hpp carries the declaration.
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

namespace {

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

// 270101 W1R Wave E2-H: InvalidateHubDecorationHost moved to
// settings_hub_paint.cpp; settings_hub_internal.hpp declares it for the
// ShowPage and hotkey-capture call sites below.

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
        // 270101 W1R-FLICKER: WS_CLIPSIBLINGS keeps this strip's paints inside
        // its own rectangle so a sibling control's repaint can never bleed over
        // the tab captions (the clip half of the tab-hover flicker).
        WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_CLIPSIBLINGS, rc.left, rc.top,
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

// 270101 W1R Wave E2-H: the page-host paint subclass id, its prototype and
// CreatePageHosts moved to settings_hub_paint.cpp (the paint TU).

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

} // namespace

// The inline-verdict STATIC beside each hotkey EDIT (HubHotkeySlot order).
// 270101 W1R Wave E2-H: promoted out of the shell's anonymous namespace for
// ApplyHubMeasuredLayout; settings_hub_internal.hpp carries the extern, the
// definition stays here.
const WORD kHotkeyMsgIds[5] = {kIdHotkeyToggleMsg, kIdHotkeyLangMsg,
                               kIdHotkeyModeMsg, kIdHotkeySelectionMsg,
                               kIdHotkeyExplainMsg};

namespace {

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
// 270101 W1R Wave E2-H: ApplyHubChrome, RestyleHub and ApplyHubMeasuredLayout
// moved to settings_hub_paint.cpp; settings_hub_internal.hpp carries their
// declarations (PreviewHubTheme below calls RestyleHub through the header).

} // namespace

// 261129_0200 (Proposal B unit 5): set while RestyleHub is applying a re-style.
// SetWindowTheme makes Windows deliver WM_THEMECHANGED synchronously back to
// the same window (measured, see the RestyleHub comment), so without this flag
// the theme-change handler would re-enter the re-style from inside itself.
// GUI-thread-only, like every other static in this file. 270101 W1R Wave E2-H:
// promoted out of the shell's anonymous namespace (RestyleHub and its RAII
// guard live in settings_hub_paint.cpp; settings_hub_internal.hpp carries the
// extern, the definition stays here).
bool g_restyling_hub = false;

namespace {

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
        ResetHubHeaderFonts(dlg);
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
        ResetHubCardResources();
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
    // the line below it (shown only while flag ON + guest). 270101 W1R-DEADCTL:
    // the Reader notice the portal button replaced is removed outright (it was
    // kept in the template for id/count stability and hidden unconditionally).
    tb.AddItem(BTN, 8, 156, 218, 15, kIdAccountPortalBtn, BTN_CLS,
               caption(kIdAccountPortalBtn));
    tb.AddItem(LBL, 8, 173, 444, 11, kIdAccountGuestHint, STATIC_CLS,
               caption(kIdAccountGuestHint));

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
    // The prompt editors first (they may read the hub/config while alive) -
    // 270101 W1R Wave E1-H: that block moved with its state to
    // settings_hub_prompt_editor.cpp (ShutdownPromptEditorsForHub); the
    // order here is unchanged (editors before the hub).
    ShutdownPromptEditorsForHub();
    if (g_live != nullptr && g_live->hwnd != nullptr &&
        ::IsWindow(g_live->hwnd)) {
        ::DestroyWindow(g_live->hwnd);
    }
    g_live = nullptr;
    g_hub_state = HubDialogState{};
    g_actions = HubActions{};
}

} // namespace emebalachat
