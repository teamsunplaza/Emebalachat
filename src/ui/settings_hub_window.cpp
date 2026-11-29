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
#include "window_chrome.hpp" // 261128_0001: shared fail-soft dark dialog chrome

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
std::wstring ReplaceTokenOnce(std::wstring text, std::wstring_view token,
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
    return ReplaceTokenOnce(I18n::Get(StringId::LanguageSearchCount), L"{n}", count);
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

void SetCtrlText(HWND dlg, int id, std::wstring_view text) {
    if (HWND c = ::GetDlgItem(dlg, id)) {
        const std::wstring value(text);
        ::SetWindowTextW(c, value.c_str());
    }
}

void SetCtrlEnabled(HWND dlg, int id, bool enabled) {
    if (HWND c = ::GetDlgItem(dlg, id)) {
        ::EnableWindow(c, enabled ? TRUE : FALSE);
    }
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

// The four page summaries + the UI-language value cell, always re-read from the
// LIVE config: any callback the hub launches (picker / add dialog / manager /
// declared reset) can move them while the window stays open.
void RefreshDerivedLabels(HWND dlg, const AppConfig& config) {
    const AppConfig::Snapshot snap = config.GetSnapshot();
    SetCtrlText(dlg, kIdUiLanguageValue,
                settings_hub::DescribeUiLanguageValue(snap.ui_language));
    SetCtrlText(dlg, kIdTypingPairValue,
                settings_hub::ComposePairSummary(snap.type_source_language,
                                                 snap.type_target_language));
    SetCtrlText(dlg, kIdDragPairValue,
                settings_hub::ComposePairSummary(snap.drag_source_language,
                                                 snap.drag_target_language));
    SetCtrlText(dlg, kIdUserLangSummary,
                settings_hub::ComposeUserLanguageSummary(config.user_languages));
    SetCtrlText(dlg, kIdDeclaredSummary,
                settings_hub::ComposeDeclaredLanguagesSummary(
                    config.openai_declared_languages));
}

void SyncWarmupDesc(HWND dlg) {
    const int index = ReadComboIndex(dlg, kIdWarmupCombo, 0);
    SetCtrlText(dlg, kIdWarmupDesc,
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
    SetCtrlText(dlg, kIdSamplingStatus,
                I18n::Get(HubSamplingStatusId(g_sampling_sync_failed, token,
                                              temperature_zero,
                                              g_config_save_failed)));
}

// Engine + temperature gating for the sampling block. OpenAI/Google disable
// the quad AND the preset radios (native enabled state - IME/UIA untouched);
// temperature 0 locks only top_p/top_k while the field itself stays editable
// (it is the driver of the lock). Called after every event that can move one
// of the three inputs: init, quad EN_CHANGE, engine CBN_SELCHANGE, preset fill.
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
    SetCtrlEnabled(dlg, kIdTemperature, extras && !engine_blocks);
    SetCtrlEnabled(dlg, kIdRepPenalty, extras && !engine_blocks);
    SetCtrlEnabled(dlg, kIdTopP, extras && !engine_blocks && !greedy);
    SetCtrlEnabled(dlg, kIdTopK, extras && !engine_blocks && !greedy);
    const bool presets = extras && !engine_blocks;
    SetCtrlEnabled(dlg, kIdPresetAccurate, presets);
    SetCtrlEnabled(dlg, kIdPresetNatural, presets);
    SetCtrlEnabled(dlg, kIdPresetBalanced, presets);
    SetCtrlEnabled(dlg, kIdPresetCustom, presets);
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
    SetCtrlText(dlg, kIdTemperature, FormatHubFloat(values.temperature));
    SetCtrlText(dlg, kIdTopP, FormatHubFloat(values.top_p));
    SetCtrlText(dlg, kIdTopK, ToUtf16(std::to_string(values.top_k)));
    SetCtrlText(dlg, kIdRepPenalty, FormatHubFloat(values.repetition_penalty));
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
        SetCtrlText(dlg, kHotkeyEditIds[i],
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
    SetCtrlText(dlg, kIdTemperature, ToUtf16(draft.temperature));
    SetCtrlText(dlg, kIdTopP, ToUtf16(draft.top_p));
    SetCtrlText(dlg, kIdTopK, ToUtf16(draft.top_k));
    SetCtrlText(dlg, kIdRepPenalty, ToUtf16(draft.repetition_penalty));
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
    SetCtrlEnabled(dlg, kIdUiLanguageSearch,
                   static_cast<bool>(actions.open_ui_language_picker));
    SetCtrlEnabled(dlg, kIdTypingPairChange,
                   static_cast<bool>(actions.change_typing_pair));
    SetCtrlEnabled(dlg, kIdDragPairChange,
                   static_cast<bool>(actions.change_drag_pair));
    SetCtrlEnabled(dlg, kIdOpenAi, static_cast<bool>(actions.open_openai));
    SetCtrlEnabled(dlg, kIdGgufManager,
                   static_cast<bool>(actions.open_gguf_manager));
    SetCtrlEnabled(dlg, kIdModelDownload,
                   static_cast<bool>(actions.open_model_download));
    SetCtrlEnabled(dlg, kIdUserLangAdd,
                   static_cast<bool>(actions.open_user_language));
    SetCtrlEnabled(dlg, kIdUserLangManage,
                   static_cast<bool>(actions.open_user_language_manager));
    SetCtrlEnabled(dlg, kIdCheckUpdates, static_cast<bool>(actions.check_updates));
    SetCtrlEnabled(dlg, kIdResetDefaults, static_cast<bool>(actions.reset_defaults));
    SetCtrlEnabled(dlg, kIdCheatSheet, static_cast<bool>(actions.open_cheat_sheet));
    SetCtrlEnabled(dlg, kIdBadge, static_cast<bool>(actions.set_badge_visible));

    // The remaining extra fields (drag / cloud fallback) have no AppConfig verb
    // and stay with the caller's apply_extra; the hotkey/sampling/diag fields
    // moved to the locked config verbs in the V10F-R1 F-02 round.
    const bool extras = static_cast<bool>(actions.apply_extra);
    for (int i = 0; i < 4; ++i) SetCtrlEnabled(dlg, kHotkeyEditIds[i], extras);
    SetCtrlEnabled(dlg, kIdTemperature, extras);
    SetCtrlEnabled(dlg, kIdTopP, extras);
    SetCtrlEnabled(dlg, kIdTopK, extras);
    SetCtrlEnabled(dlg, kIdRepPenalty, extras);
    SetCtrlEnabled(dlg, kIdDragToTranslate, extras);
    SetCtrlEnabled(dlg, kIdCloudFallbackEngines, extras);
    // 261128_0001: the engine selection rides extra.active_engine to the
    // caller (which persists it through SetEngineTypeName), so an unwired
    // build greys the combo like every other extra-backed control. The
    // engine/temperature SAMPLING gates stack on top in SyncSamplingGates,
    // called right after this function at init and on every relevant event.
    SetCtrlEnabled(dlg, kIdActiveEngineCombo, extras);
}

void ShowPage(HWND dlg, int tab) {
    const int active = (tab >= 0 && tab < kHubTabCount) ? tab : 0;
    for (std::size_t i = 0; i < kHubPageControlCount; ++i) {
        const WORD id = kHubPageControlIds[i];
        if (HWND control = ::GetDlgItem(dlg, id)) {
            ::ShowWindow(control, HubControlTab(id) == active ? SW_SHOW : SW_HIDE);
        }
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
    SetCtrlText(dlg, id, I18n::Get(StringId::SettingsHotkeyCapturePrompt));
    SetCtrlText(dlg, kHotkeyMsgIds[slot], L"");
    if (HWND edit = ::GetDlgItem(dlg, id)) {
        ::SendMessageW(edit, EM_SETSEL, 0, -1); // the prompt reads as one unit
    }
    ::InvalidateRect(dlg, nullptr, TRUE); // the focus ring follows
}

// Silent cancel (Esc / kill-focus): the EDIT springs back to the last valid
// canonical spelling - without the old MessageBeep, the feedback is visual.
void CancelHotkeyCaptureIfAny(HWND dlg, HubDialogState* st) {
    if (st->capture_slot < 0) return;
    const int slot = st->capture_slot;
    SetCtrlText(dlg, kHotkeyEditIds[slot], ToUtf16(st->hotkey_last_valid[slot]));
    SetCtrlText(dlg, kHotkeyMsgIds[slot], L"");
    st->capture = HubHotkeyCaptureState{};
    st->capture_slot = -1;
    st->capture_invalid = false;
    ::InvalidateRect(dlg, nullptr, TRUE);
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
        SetCtrlText(dlg, kHotkeyMsgIds[slot],
                    I18n::Get(StringId::SettingsHotkeyCaptureInvalid));
        st->capture.has_main_key = false; // the next main key is the retry
        st->capture.main_key = 0;
        ::InvalidateRect(dlg, nullptr, TRUE); // the danger ring follows
        return;
    }
    st->hotkey_last_valid[slot] = commit.canonical;
    SetCtrlText(dlg, kHotkeyEditIds[slot], ToUtf16(commit.canonical));
    SetCtrlText(dlg, kHotkeyMsgIds[slot],
                I18n::Get(StringId::SettingsHotkeyCaptureSuccess));
    st->capture.has_main_key = false;
    st->capture.main_key = 0;
    st->capture_invalid = false;
    ::InvalidateRect(dlg, nullptr, TRUE);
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

// A theme radio click: live-preview the theme at runtime (never persisted
// from here) and repaint so the swatch rail + danger chrome follow.
void PreviewHubTheme(HWND dlg, HubDialogState* st, std::string_view token) {
    const std::string apply = HubThemePreviewBegin(st->theme_preview, token);
    ui::SetActiveTheme(apply);
    // 261128_0001 (chrome wiring): the DWM caption/border colors and the
    // CTLCOLOR brush set ride the active tokens, so a preview recolors the
    // whole chrome at once (InvalidateRect alone would repaint with stale
    // brushes).
    ApplyHubChrome(dlg);
    ::InvalidateRect(dlg, nullptr, TRUE);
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

void ApplyHubChrome(HWND dlg) {
    const ui::ThemeTokens& t = ui::GetActiveTheme();
    HubDarkBrushes().SetColors(HubGdiColor(t.surface_card),
                               HubGdiColor(t.surface_elevated),
                               HubGdiColor(t.text_primary),
                               HubGdiColor(t.text_secondary));
    ui::chrome::ApplyDialogDarkChrome(dlg, HubGdiColor(t.surface_canvas),
                                      HubGdiColor(t.border_outer));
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

// The live theme swatch rail: one miniature chip (canvas/card/elevated bands
// + an accent stripe) per theme radio, drawn by the DIALOG in its own paint.
// The radios stay native BS_AUTORADIOBUTTON; the chips are pure decoration
// (no UIA nodes), sitting in the gutter the narrowed radios freed.
void DrawThemeSwatchRail(HWND dlg, HDC dc) {
    const ui::ThemeTokens& active = ui::GetActiveTheme();
    static const WORD kThemeRadioIds[3] = {kIdThemeFluent, kIdThemeEditorial,
                                           kIdThemeMonolith};
    RECT chip_dlu{0, 0, 16, 10};
    ::MapDialogRect(dlg, &chip_dlu);
    const int chip_w = chip_dlu.right - chip_dlu.left;
    const int chip_h = chip_dlu.bottom - chip_dlu.top;
    for (int i = 0; i < 3; ++i) {
        const RECT rc = HubControlRect(dlg, kThemeRadioIds[i]);
        if (rc.right <= rc.left || rc.bottom <= rc.top) continue;
        const ui::ThemeTokens& tokens =
            ui::GetThemeTokens(static_cast<ui::ThemeId>(i));
        RECT chip{rc.right + 4, rc.top + ((rc.bottom - rc.top) - chip_h) / 2,
                  rc.right + 4 + chip_w,
                  rc.top + ((rc.bottom - rc.top) + chip_h) / 2};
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
            HPEN pen = ::CreatePen(PS_SOLID, 2, HubGdiColor(active.accent_primary));
            HGDIOBJ old_pen = ::SelectObject(dc, pen);
            HGDIOBJ old_brush = ::SelectObject(dc, ::GetStockObject(HOLLOW_BRUSH));
            ::RoundRect(dc, chip.left - 2, chip.top - 2, chip.right + 2,
                        chip.bottom + 2, 3, 3);
            ::SelectObject(dc, old_brush);
            ::SelectObject(dc, old_pen);
            ::DeleteObject(pen);
        }
    }
}

// Color+shape chrome the native controls cannot express without owner draw:
// the capture ring (accent while waiting, danger after an invalid commit) and
// the danger-zone frame + separator around [기본값 리셋…]. All colors come
// from the LIVE theme tokens, so a theme preview recolors the chrome at once.
void DrawCaptureAndDangerChrome(HWND dlg, HDC dc, const HubDialogState* st) {
    const ui::ThemeTokens& tokens = ui::GetActiveTheme();
    if (st != nullptr && st->capture_slot >= 0) {
        RECT rc = HubControlRect(dlg, kHotkeyEditIds[st->capture_slot]);
        if (rc.right > rc.left) {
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
    RECT dz = HubControlRect(dlg, kIdResetDefaults);
    if (dz.right > dz.left) {
        ::InflateRect(&dz, 2, 2);
        HPEN pen = ::CreatePen(PS_SOLID, 1, HubGdiColor(tokens.danger_stroke));
        HGDIOBJ old_pen = ::SelectObject(dc, pen);
        HGDIOBJ old_brush = ::SelectObject(dc, ::GetStockObject(HOLLOW_BRUSH));
        ::RoundRect(dc, dz.left, dz.top, dz.right, dz.bottom, 4, 4);
        // The separator: position+shape coding above the danger zone, so color
        // is never the only signal (the designer's D1 double defense).
        HPEN sep_pen = ::CreatePen(PS_SOLID, 1, HubGdiColor(tokens.border_subtle));
        ::SelectObject(dc, sep_pen);
        ::MoveToEx(dc, dz.left, dz.top - 3, nullptr);
        ::LineTo(dc, dz.right, dz.top - 3);
        ::SelectObject(dc, old_brush);
        ::SelectObject(dc, old_pen);
        ::DeleteObject(sep_pen);
        ::DeleteObject(pen);
    }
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

// One injected action + the derived-label refresh (every surface it opens can
// move the pair / user-language / declared summaries underneath).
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
        st->seed.ui_language = st->config->GetSnapshot().ui_language;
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
            for (int i = 0; i < kHubEngineTokenCount; ++i) {
                ::SendMessageW(combo, CB_ADDSTRING, 0,
                               reinterpret_cast<LPARAM>(
                                   I18n::Get(kEngineLabels[i]).c_str()));
            }
        }

        CreateTabStrip(dlg);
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
        case kIdPresetAccurate:
        case kIdPresetNatural:
        case kIdPresetBalanced:
        case kIdPresetCustom:
            if (code == BN_CLICKED) {
                const int preset = id == kIdPresetAccurate   ? kHubPresetAccurate
                                   : id == kIdPresetNatural  ? kHubPresetNatural
                                   : id == kIdPresetBalanced ? kHubPresetBalanced
                                                             : kHubPresetCustom;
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
        case kIdDragPairChange:
            if (code == BN_CLICKED) {
                RunAction(dlg, st, st->actions.change_drag_pair);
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
        case kIdOpenConfigFolder:
            if (code == BN_CLICKED) {
                OpenConfigFolder(dlg);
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
        DrawThemeSwatchRail(dlg, dc);
        DrawCaptureAndDangerChrome(dlg, dc, st);
        ::EndPaint(dlg, &ps);
        return TRUE;
    }
    case WM_DESTROY:
        // 261128_0001: release the dark brush set with the window (a brush
        // must never outlive the dialog that reflected it).
        HubDarkBrushes().Reset();
        for (int i = 0; i < 4; ++i) {
            if (HWND edit = ::GetDlgItem(dlg, kHotkeyEditIds[i])) {
                ::RemoveWindowSubclass(edit, HubHotkeyEditSubclass, 0);
            }
        }
        if (st != nullptr) {
            st->hwnd = nullptr;
        }
        g_live = nullptr;
        return TRUE;
    }
    return FALSE;
}

} // namespace
} // namespace settings_hub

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

    // ---- General (tab 0) --------------------------------------------------
    tb.AddItem(CHK | GRP, 8, 38, 196, 10, kIdAutoSend, BTN_CLS,
               I18n::Get(StringId::MenuAutoSend));
    tb.AddItem(CHK, 212, 38, 200, 10, kIdBackTranslation, BTN_CLS,
               I18n::Get(StringId::MenuBackTranslation));
    // 261123_0001 ctx-pilot: the new checkbox owns the full-width slot DIRECTLY
    // 261128_0001: the cloud-fallback row that used to own y 92 moved to the
    // Engines tab. fix-r1 (R1-14) then ABSORBED that dead row: every General
    // row from the UI-language block down moved up 18 DLU (110 -> 92, ...,
    // 226 -> 208), so the page has no empty band and ends at y 202 - still 80
    // DLU clear of the y 288 footer, so kHubHeightDlu stays 312. The pinned
    // rows above keep their landed geometry byte-for-byte (the 8,52 / 8,64
    // pins in tests/261123_followup_tests.inc). No control id moved.
    tb.AddItem(CHK, 8, 52, 404, 10, kIdLocalContext, BTN_CLS,
               I18n::Get(StringId::SettingsLocalContext));
    tb.AddItem(CHK, 8, 64, 196, 10, kIdSound, BTN_CLS,
               I18n::Get(StringId::MenuSoundFeedback));
    tb.AddItem(CHK, 212, 64, 200, 10, kIdBadge, BTN_CLS,
               I18n::Get(StringId::MenuShowBadge));
    tb.AddItem(CHK, 8, 78, 196, 10, kIdStartWithWindows, BTN_CLS,
               I18n::Get(StringId::MenuStartWithWindows));
    tb.AddItem(CHK, 212, 78, 200, 10, kIdDragToTranslate, BTN_CLS,
               I18n::Get(StringId::SettingsDragToTranslate));
    tb.AddItem(LBL | GRP, 8, 92, 80, 9, kIdUiLanguageLabel, STATIC_CLS,
               I18n::Get(StringId::MenuUiLanguage));
    tb.AddItem(LBL, 92, 92, 120, 9, kIdUiLanguageValue, STATIC_CLS, L"");
    tb.AddItem(BTN, 216, 88, 60, 14, kIdUiLanguageSearch, BTN_CLS,
               I18n::Get(StringId::MenuSearchLangs));
    tb.AddItem(LBL, 8, 108, 80, 9, kIdUiThemeLabel, STATIC_CLS,
               I18n::Get(StringId::MenuUiTheme));
    // hub-interaction: the radios narrowed 100 -> 84 DLU; the freed 16-DLU
    // gutter to each cell's right carries the parent-painted swatch chip
    // (the chip needs no control and no owner draw).
    tb.AddItem(RDO | GRP, 92, 106, 84, 10, kIdThemeFluent, BTN_CLS,
               I18n::Get(StringId::ThemeFluent));
    tb.AddItem(RDO, 196, 106, 84, 10, kIdThemeEditorial, BTN_CLS,
               I18n::Get(StringId::ThemeEditorial));
    tb.AddItem(RDO, 300, 106, 84, 10, kIdThemeMonolith, BTN_CLS,
               I18n::Get(StringId::ThemeMonolith));
    // fix-r1 (R1-14): the hotkey section header is a SHORT section title now
    // (SettingsHotkeySectionHeader) - the long capture prompt is NOT a header;
    // it stays the hotkey EDIT's own focus text (StartHotkeyCapture) and the
    // inline message rows carry the verdicts. The cheat-sheet BUTTON stays
    // here under the rows (D8: it belongs next to the hotkeys).
    tb.AddItem(LBL | GRP, 8, 124, 404, 9, kIdHotkeyHeader, STATIC_CLS,
               I18n::Get(StringId::SettingsHotkeySectionHeader));
    tb.AddItem(LBL, 8, 138, 120, 9, kIdHotkeyToggleLabel, STATIC_CLS,
               I18n::Get(StringId::SettingsHotkeyToggle));
    tb.AddItem(EDT, 132, 135, 180, 13, kIdHotkeyToggle, EDIT_CLS, L"");
    // The inline verdict row: prompt/invalid/success replaces the old
    // beep + spring-back (the same information reaches deaf and hearing
    // users alike).
    tb.AddItem(LBL, 316, 138, 96, 9, kIdHotkeyToggleMsg, STATIC_CLS, L"");
    tb.AddItem(LBL, 8, 156, 120, 9, kIdHotkeyLangLabel, STATIC_CLS,
               I18n::Get(StringId::SettingsHotkeyLang));
    tb.AddItem(EDT, 132, 153, 180, 13, kIdHotkeyLang, EDIT_CLS, L"");
    tb.AddItem(LBL, 316, 156, 96, 9, kIdHotkeyLangMsg, STATIC_CLS, L"");
    tb.AddItem(LBL, 8, 174, 120, 9, kIdHotkeyModeLabel, STATIC_CLS,
               I18n::Get(StringId::SettingsHotkeyMode));
    tb.AddItem(EDT, 132, 171, 180, 13, kIdHotkeyMode, EDIT_CLS, L"");
    tb.AddItem(LBL, 316, 174, 96, 9, kIdHotkeyModeMsg, STATIC_CLS, L"");
    tb.AddItem(LBL, 8, 192, 120, 9, kIdHotkeySelectionLabel, STATIC_CLS,
               I18n::Get(StringId::SettingsHotkeySelection));
    tb.AddItem(EDT, 132, 189, 180, 13, kIdHotkeySelection, EDIT_CLS, L"");
    tb.AddItem(LBL, 316, 192, 96, 9, kIdHotkeySelectionMsg, STATIC_CLS, L"");
    tb.AddItem(BTN, 132, 208, 120, 14, kIdCheatSheet, BTN_CLS,
               I18n::Get(StringId::MenuCheatSheet));

    // ---- Engines (tab 1) --------------------------------------------------
    // 261128_0001 layout: the warmup trio keeps its landed label/combo rows,
    // the description moves y 96 -> y 70 (the designer's gap fix - the combo's
    // visible closed height ends near y 66, so the old y 96 left ~30 DLU of
    // dead air; the dropdown list pops OVER the description when opened, the
    // standard combo behavior). Below it: the active-engine selector (the
    // page's primary routing control), the cloud-fallback switch MOVED from
    // General (P3-04 IA), then the four actions and the declared summary.
    tb.AddItem(LBL | GRP, 8, 38, 240, 9, kIdWarmupLabel, STATIC_CLS,
               I18n::Get(StringId::EngineLoadSettingsTitle));
    tb.AddItem(COMBO, 8, 52, 240, 40, kIdWarmupCombo, COMBO_CLS, L"");
    // Two lines tall so the longer locale descriptions never clip.
    tb.AddItem(LBL, 8, 70, 404, 22, kIdWarmupDesc, STATIC_CLS, L"");
    tb.AddItem(LBL | GRP, 8, 96, 240, 9, kIdActiveEngineLabel, STATIC_CLS,
               I18n::Get(StringId::SettingsActiveEngine));
    tb.AddItem(COMBO, 8, 110, 240, 40, kIdActiveEngineCombo, COMBO_CLS, L"");
    // Below the combo's declared rect (y 110 + 40 = 150), so the checkbox never
    // fights the dropdown's hit area; the switch itself is unchanged.
    tb.AddItem(CHK, 8, 154, 404, 10, kIdCloudFallbackEngines, BTN_CLS,
               I18n::Get(StringId::SettingsCloudFallback));
    tb.AddItem(BTN, 8, 176, 190, 16, kIdOpenAi, BTN_CLS,
               I18n::Get(StringId::OpenAiSettingsAction));
    tb.AddItem(BTN, 204, 176, 190, 16, kIdGgufManager, BTN_CLS,
               I18n::Get(StringId::MenuManageGgufModels));
    tb.AddItem(BTN, 8, 198, 190, 16, kIdModelDownload, BTN_CLS,
               I18n::Get(StringId::ModelDlCaption));
    tb.AddItem(BTN, 204, 198, 190, 16, kIdResetDeclared, BTN_CLS,
               I18n::Get(StringId::ResetDeclaredLanguages));
    tb.AddItem(LBL, 8, 220, 404, 9, kIdDeclaredSummary, STATIC_CLS, L"");

    // ---- Languages (tab 2) ------------------------------------------------
    // hub-interaction: the pair-change buttons reuse the palette's own cue
    // string (LanguageSearchCue, "언어 검색…") instead of MenuSearchLangs
    // ("검색…") - the rows open the language SEARCH, and the vaguer word
    // mislabeled them (the designer's P3-09 correction with landed strings).
    tb.AddItem(LBL | GRP, 8, 38, 100, 9, kIdTypingPairLabel, STATIC_CLS,
               I18n::Get(StringId::MenuTypingGroup));
    tb.AddItem(LBL, 112, 38, 220, 9, kIdTypingPairValue, STATIC_CLS, L"");
    tb.AddItem(BTN, 340, 34, 72, 14, kIdTypingPairChange, BTN_CLS,
               I18n::Get(StringId::LanguageSearchCue));
    tb.AddItem(LBL, 8, 58, 100, 9, kIdDragPairLabel, STATIC_CLS,
               I18n::Get(StringId::MenuTooltipGroup));
    tb.AddItem(LBL, 112, 58, 220, 9, kIdDragPairValue, STATIC_CLS, L"");
    tb.AddItem(BTN, 340, 54, 72, 14, kIdDragPairChange, BTN_CLS,
               I18n::Get(StringId::LanguageSearchCue));
    tb.AddItem(LBL, 8, 86, 404, 9, kIdUserLangHeader, STATIC_CLS,
               I18n::Get(StringId::UserLangsGroup));
    tb.AddItem(LBL, 8, 100, 404, 22, kIdUserLangSummary, STATIC_CLS, L"");
    tb.AddItem(BTN, 8, 128, 190, 16, kIdUserLangAdd, BTN_CLS,
               I18n::Get(StringId::UserLangAddTitle));
    tb.AddItem(BTN, 204, 128, 190, 16, kIdUserLangManage, BTN_CLS,
               I18n::Get(StringId::UserLangsGroup));

    // ---- Advanced (tab 3) -------------------------------------------------
    // 261128_0001: the sampling SECTION (header + four preset radios + the
    // quad + the engine-aware status row) sits between the diagnostics block
    // and the action buttons. The quad keeps its landed two-column shape
    // (rows moved y 92/110 -> y 140/158 to make room above); the status row
    // is two lines tall so the longest locale (the OpenAI "not applied"
    // sentence) wraps instead of clipping.
    tb.AddItem(CHK | GRP, 8, 38, 300, 10, kIdDiagLogEnabled, BTN_CLS,
               I18n::Get(StringId::SettingsDiagLogEnabled));
    tb.AddItem(CHK, 8, 52, 404, 10, kIdDiagLogContent, BTN_CLS,
               I18n::Get(StringId::SettingsDiagLogContent));
    tb.AddItem(LBL, 8, 66, 404, 20, kIdDiagContentWarning, STATIC_CLS,
               I18n::Get(StringId::SettingsDiagContentWarning));
    tb.AddItem(LBL | GRP, 8, 92, 404, 9, kIdSamplingSection, STATIC_CLS,
               I18n::Get(StringId::SettingsSamplingSection));
    // The preset radios: GRP on the first starts the radio run, TemperatureLabel
    // below ends it (the theme-radio pattern), so a click auto-unchecks exactly
    // these four. Two rows of two - the full captions never fit one404-DLU line
    // across four cells without clipping in the CJK locales.
    tb.AddItem(RDO | GRP, 8, 106, 196, 10, kIdPresetAccurate, BTN_CLS,
               I18n::Get(StringId::SettingsPresetAccurate));
    tb.AddItem(RDO, 212, 106, 200, 10, kIdPresetNatural, BTN_CLS,
               I18n::Get(StringId::SettingsPresetNatural));
    tb.AddItem(RDO, 8, 120, 196, 10, kIdPresetBalanced, BTN_CLS,
               I18n::Get(StringId::SettingsPresetBalanced));
    tb.AddItem(RDO, 212, 120, 200, 10, kIdPresetCustom, BTN_CLS,
               I18n::Get(StringId::SettingsPresetCustom));
    tb.AddItem(LBL | GRP, 8, 140, 120, 9, kIdTemperatureLabel, STATIC_CLS,
               I18n::Get(StringId::SettingsTemperature));
    tb.AddItem(EDT, 132, 137, 80, 13, kIdTemperature, EDIT_CLS, L"");
    tb.AddItem(LBL, 220, 140, 100, 9, kIdTopPLabel, STATIC_CLS,
               I18n::Get(StringId::SettingsTopP));
    tb.AddItem(EDT, 324, 137, 88, 13, kIdTopP, EDIT_CLS, L"");
    tb.AddItem(LBL, 8, 158, 120, 9, kIdTopKLabel, STATIC_CLS,
               I18n::Get(StringId::SettingsTopK));
    tb.AddItem(EDT, 132, 155, 80, 13, kIdTopK, EDIT_CLS, L"");
    tb.AddItem(LBL, 220, 158, 100, 9, kIdRepPenaltyLabel, STATIC_CLS,
               I18n::Get(StringId::SettingsRepetitionPenalty));
    tb.AddItem(EDT, 324, 155, 88, 13, kIdRepPenalty, EDIT_CLS, L"");
    // The honest applicability row (three states, SyncSamplingStatus).
    tb.AddItem(LBL, 8, 176, 404, 18, kIdSamplingStatus, STATIC_CLS, L"");
    tb.AddItem(BTN, 8, 200, 190, 16, kIdOpenConfigFolder, BTN_CLS,
               I18n::Get(StringId::OpenConfigFolder));
    tb.AddItem(BTN, 204, 200, 190, 16, kIdCheckUpdates, BTN_CLS,
               I18n::Get(StringId::UpdateCheck));
    // hub-interaction: the DESTRUCTIVE reset moved out of the 2x2 action
    // grid into its own danger zone - a permanent scope sentence above it,
    // a parent-painted danger frame + separator around it (position + label
    // + frame, never color alone). The cheat-sheet button left for General.
    tb.AddItem(LBL, 8, 218, 404, 20, kIdResetScopeLabel, STATIC_CLS,
               I18n::Get(StringId::SettingsResetConfirmBody));
    tb.AddItem(BTN, 8, 242, 190, 16, kIdResetDefaults, BTN_CLS,
               I18n::Get(StringId::AboutResetButton));

    // ---- footer (always visible: HubControlTab -> -1, so the page switch
    // never touches them and they must carry WS_VISIBLE themselves) ----------
    tb.AddItem(BTN | WS_VISIBLE | BS_DEFPUSHBUTTON, 272, 288, 64, 14, IDOK,
               BTN_CLS, I18n::Get(StringId::DialogOk));
    tb.AddItem(BTN | WS_VISIBLE, 344, 288, 64, 14, IDCANCEL, BTN_CLS,
               I18n::Get(StringId::DialogCancel));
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

    // Single instance: a second open re-focuses the live window (the
    // translation_editor_window contract) instead of stacking a twin.
    if (g_live != nullptr && g_live->hwnd != nullptr &&
        ::IsWindow(g_live->hwnd)) {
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

bool TrySettingsHubIsDialogMessage(MSG& msg) {
    using namespace settings_hub;
    // fix-r1 (R1-01): the modeless prefilter. Only the LIVE hub claims
    // dialog semantics; with no hub (or a dead hwnd) the answer is false and
    // the caller's native Translate/Dispatch path is untouched.
    if (g_live == nullptr || g_live->hwnd == nullptr ||
        !::IsWindow(g_live->hwnd)) {
        return false;
    }
    return ::IsDialogMessageW(g_live->hwnd, &msg) != FALSE;
}

} // namespace emebalachat
