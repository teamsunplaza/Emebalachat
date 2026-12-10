// 261209_0001: settings-hub explicit Source/Target rows, draft-engine preview,
// immediate-language live refresh, and in-place UI-locale relocalization.
// Hidden windows only; no visible desktop, config file, or shared runner edits.

#include <commctrl.h>

#include "../src/ui/settings_hub_window.hpp"
#include "../src/ui/dpi.hpp"
#include "../src/ui/theme.hpp"

namespace hub_language_pair_tests {

namespace sh = emebalachat::settings_hub;
namespace ui = emebalachat::ui;

std::wstring TextOf(HWND dlg, int id) {
    HWND control = ::GetDlgItem(dlg, id);
    if (control == nullptr) return std::wstring();
    const int length = ::GetWindowTextLengthW(control);
    std::wstring text(static_cast<std::size_t>(length) + 1, L'\0');
    const int got = ::GetWindowTextW(control, text.data(),
                                     static_cast<int>(text.size()));
    if (got <= 0) return std::wstring();
    text.resize(static_cast<std::size_t>(got));
    return text;
}

std::wstring ComboTextOf(HWND dlg, int id) {
    HWND combo = ::GetDlgItem(dlg, id);
    if (combo == nullptr) return std::wstring();
    const int selected = static_cast<int>(::SendMessageW(combo, CB_GETCURSEL, 0, 0));
    if (selected < 0) return std::wstring();
    const int length = static_cast<int>(::SendMessageW(combo, CB_GETLBTEXTLEN,
                                                       static_cast<WPARAM>(selected), 0));
    std::wstring text(static_cast<std::size_t>(length) + 1, L'\0');
    const int got = static_cast<int>(::SendMessageW(
        combo, CB_GETLBTEXT, static_cast<WPARAM>(selected),
        reinterpret_cast<LPARAM>(text.data())));
    if (got <= 0) return std::wstring();
    text.resize(static_cast<std::size_t>(got));
    return text;
}

std::wstring TabTextOf(HWND dlg, int index) {
    HWND tabs = ::GetDlgItem(dlg, sh::kIdTab);
    if (tabs == nullptr) return std::wstring();
    wchar_t text[256] = {};
    TCITEMW item = {};
    item.mask = TCIF_TEXT;
    item.cchTextMax = static_cast<int>(sizeof(text) / sizeof(text[0]));
    item.pszText = text;
    if (::SendMessageW(tabs, TCM_GETITEMW, static_cast<WPARAM>(index),
                       reinterpret_cast<LPARAM>(&item)) == FALSE) {
        return std::wstring();
    }
    return text;
}

struct HubGuard {
    const emebalachat::HubActions actions = emebalachat::GetHubActions();
    const emebalachat::UiLocale locale = emebalachat::I18n::GetCurrentLocale();
    const ui::ThemeId theme = ui::GetActiveThemeId();
    HWND hwnd = nullptr;
    HWND controller = nullptr;

    ~HubGuard() {
        if (hwnd != nullptr && ::IsWindow(hwnd)) ::DestroyWindow(hwnd);
        if (controller != nullptr && ::IsWindow(controller)) ::DestroyWindow(controller);
        emebalachat::SetHubActions(actions);
        emebalachat::I18n::SetLocale(locale);
        ui::SetActiveTheme(theme);
    }
};

emebalachat::HubActions WiredActions() {
    emebalachat::HubActions actions;
    actions.save_config = [](emebalachat::AppConfig&) { return true; };
    actions.apply_extra = [](const sh::HubExtraSettings&) {};
    actions.after_apply = [](const sh::HubApplyResult&) {};
    actions.set_badge_visible = [](bool) {};
    return actions;
}

void TestControlsAndRoles() {
    std::cout << "[RUN] 261209_0001 hub Source/Target controls and callbacks..."
              << std::endl;
    static_assert(sh::kIdTypingTargetValue == 4885 &&
                  sh::kIdTypingTargetChange == 4886 &&
                  sh::kIdDragTargetValue == 4887 &&
                  sh::kIdDragTargetChange == 4888);
    const bool expected_control_counts = sh::kHubPageControlCount == 76 && sh::kHubItemCount == 79;
    TEST_CHECK(expected_control_counts,
               "261209_0001: 76 page controls and 79 template items");
    const WORD target_ids[4] = {sh::kIdTypingTargetValue,
                                sh::kIdTypingTargetChange,
                                sh::kIdDragTargetValue,
                                sh::kIdDragTargetChange};
    bool mapped = true;
    for (WORD id : target_ids) {
        mapped = mapped && sh::HubControlTab(id) == 2 &&
                 sh::HubChildVisibleOnTab(id, 2) &&
                 !sh::HubChildVisibleOnTab(id, 1);
    }
    TEST_CHECK(mapped, "261209_0001: all Target controls belong to Languages");

    HubGuard guard;
    emebalachat::SetHubActions(WiredActions());
    emebalachat::AppConfig config;
    config.SetTypeLanguages("ko", "en");
    config.SetDragLanguages("ja", "de");
    guard.hwnd = emebalachat::CreateSettingsHubForTest(
        config, emebalachat::HubRuntimeState{}, HWND_MESSAGE);
    TEST_CHECK(guard.hwnd != nullptr && ::IsWindow(guard.hwnd),
               "261209_0001: hidden hub creates");
    if (guard.hwnd == nullptr) return;
    TEST_CHECK(TextOf(guard.hwnd, sh::kIdTypingPairValue) ==
                   emebalachat::I18n::GetLanguageDisplayName("ko") &&
               TextOf(guard.hwnd, sh::kIdTypingTargetValue) ==
                   emebalachat::I18n::GetLanguageDisplayName("en") &&
               TextOf(guard.hwnd, sh::kIdDragPairValue) ==
                   emebalachat::I18n::GetLanguageDisplayName("ja") &&
               TextOf(guard.hwnd, sh::kIdDragTargetValue) ==
                   emebalachat::I18n::GetLanguageDisplayName("de"),
               "261209_0001: both pairs show separate Source and Target values");
    const std::wstring source_caption =
        emebalachat::I18n::Get(emebalachat::StringId::MenuSourceLang) + L"\u2026";
    const std::wstring target_caption =
        emebalachat::I18n::Get(emebalachat::StringId::MenuTargetLang) + L"\u2026";
    TEST_CHECK(TextOf(guard.hwnd, sh::kIdTypingPairChange) == source_caption &&
               TextOf(guard.hwnd, sh::kIdDragPairChange) == source_caption &&
               TextOf(guard.hwnd, sh::kIdTypingTargetChange) == target_caption &&
               TextOf(guard.hwnd, sh::kIdDragTargetChange) == target_caption,
               "261209_0001: four buttons reuse the landed role captions");

    ::DestroyWindow(guard.hwnd);
    guard.hwnd = nullptr;
    int calls[4] = {};
    emebalachat::HubActions actions = WiredActions();
    actions.change_typing_pair = [&] { ++calls[0]; };
    actions.change_typing_target = [&] { ++calls[1]; };
    actions.change_drag_pair = [&] { ++calls[2]; };
    actions.change_drag_target = [&] { ++calls[3]; };
    emebalachat::SetHubActions(actions);
    guard.hwnd = emebalachat::CreateSettingsHubForTest(
        config, emebalachat::HubRuntimeState{}, HWND_MESSAGE);
    TEST_CHECK(guard.hwnd != nullptr, "261209_0001: callback hub creates");
    if (guard.hwnd == nullptr) return;
    const WORD buttons[4] = {sh::kIdTypingPairChange, sh::kIdTypingTargetChange,
                             sh::kIdDragPairChange, sh::kIdDragTargetChange};
    for (WORD id : buttons) {
        TEST_CHECK(::IsWindowEnabled(::GetDlgItem(guard.hwnd, id)),
                   "261209_0001: wired role button is enabled");
        ::SendMessageW(::GetDlgItem(guard.hwnd, id), BM_CLICK, 0, 0);
    }
    TEST_CHECK(calls[0] == 1 && calls[1] == 1 && calls[2] == 1 && calls[3] == 1,
               "261209_0001: Source and Target callbacks never cross roles");

    ::DestroyWindow(guard.hwnd);
    guard.hwnd = nullptr;
    emebalachat::HubActions source_only = WiredActions();
    source_only.change_typing_pair = [] {};
    source_only.change_drag_pair = [] {};
    emebalachat::SetHubActions(source_only);
    guard.hwnd = emebalachat::CreateSettingsHubForTest(
        config, emebalachat::HubRuntimeState{}, HWND_MESSAGE);
    TEST_CHECK(guard.hwnd != nullptr &&
                   ::IsWindowEnabled(::GetDlgItem(guard.hwnd, sh::kIdTypingPairChange)) &&
                   !::IsWindowEnabled(::GetDlgItem(guard.hwnd, sh::kIdTypingTargetChange)) &&
                   ::IsWindowEnabled(::GetDlgItem(guard.hwnd, sh::kIdDragPairChange)) &&
                   !::IsWindowEnabled(::GetDlgItem(guard.hwnd, sh::kIdDragTargetChange)),
               "261209_0001: an unwired Target callback leaves only Target disabled");

    ::DestroyWindow(guard.hwnd);
    guard.hwnd = nullptr;
    emebalachat::HubActions target_only = WiredActions();
    target_only.change_typing_target = [] {};
    target_only.change_drag_target = [] {};
    emebalachat::SetHubActions(target_only);
    guard.hwnd = emebalachat::CreateSettingsHubForTest(
        config, emebalachat::HubRuntimeState{}, HWND_MESSAGE);
    TEST_CHECK(guard.hwnd != nullptr &&
                   !::IsWindowEnabled(::GetDlgItem(guard.hwnd, sh::kIdTypingPairChange)) &&
                   ::IsWindowEnabled(::GetDlgItem(guard.hwnd, sh::kIdTypingTargetChange)) &&
                   !::IsWindowEnabled(::GetDlgItem(guard.hwnd, sh::kIdDragPairChange)) &&
                   ::IsWindowEnabled(::GetDlgItem(guard.hwnd, sh::kIdDragTargetChange)),
               "261209_0001: target-only wiring enables Target and disables Source");
}

void TestEnginePreviewAndDraftFold() {
    std::cout << "[RUN] 261209_0001 hub engine preview and language mirrors..."
              << std::endl;
    HubGuard guard;
    emebalachat::SetHubActions(WiredActions());
    emebalachat::AppConfig config;
    config.engine_type = "google";
    config.SetTypeLanguages("ko", "en");
    config.SetDragLanguages("ja", "de");
    TEST_CHECK(emebalachat::HubLanguagePickerEngineToken(nullptr, config) == "google",
               "261209_0001: no live hub falls back to persisted engine");
    guard.controller = ::CreateWindowExW(0, L"STATIC", L"", 0, 0, 0, 0, 0,
                                         nullptr, nullptr, nullptr, nullptr);
    TEST_CHECK(guard.controller != nullptr, "261209_0001 L-01: controller creates");
    guard.hwnd = emebalachat::CreateSettingsHubForTest(
        config, emebalachat::HubRuntimeState{}, guard.controller);
    TEST_CHECK(guard.hwnd != nullptr, "261209_0001: preview hub creates");
    if (guard.hwnd == nullptr) return;
    ::SendMessageW(::GetDlgItem(guard.hwnd, sh::kIdActiveEngineCombo),
                   CB_SETCURSEL, 3, 0);
    TEST_CHECK(emebalachat::HubLanguagePickerEngineToken(guard.controller, config) == "openai" &&
                   config.engine_type == "google",
               "261209_0001 L-01: controller HWND reads the live hub draft without saving");
    TEST_CHECK(::GetDlgItem(guard.controller, sh::kIdActiveEngineCombo) == nullptr &&
                   ::GetWindow(guard.hwnd, GW_OWNER) == guard.controller &&
                   emebalachat::HubLanguagePickerEngineToken(guard.controller, config) == "openai",
               "261209_0001 L-01: controller has no engine child; g_live resolves its owned hub draft");
    ::SendMessageW(::GetDlgItem(guard.hwnd, sh::kIdActiveEngineCombo),
                   CB_SETCURSEL, static_cast<WPARAM>(-1), 0);
    TEST_CHECK(emebalachat::HubLanguagePickerEngineToken(guard.hwnd, config) == "google",
               "261209_0001: invalid draft selection falls back to persisted engine");

    sh::HubDraft seed = sh::MakeHubDraft(config, emebalachat::HubRuntimeState{});
    seed.diag_log_enabled = seed.diag_log_enabled_persisted;
    seed.diag_log_content = seed.diag_log_content_persisted;
    TEST_CHECK(seed.type_source_language == "ko" &&
                   seed.type_target_language == "en" &&
                   seed.drag_source_language == "ja" &&
                   seed.drag_target_language == "de",
               "261209_0001: MakeHubDraft seeds four language mirrors");
    sh::HubDraft edited = seed;
    edited.type_source_language = "fr";
    edited.type_target_language = "it";
    edited.drag_source_language = "es";
    edited.drag_target_language = "pt";
    TEST_CHECK(sh::FoldHubDraft(edited, seed).ok &&
                   !sh::FoldHubDraft(edited, seed).any_change,
               "261209_0001: language mirrors never enter the apply plan");
}

void TestLanguageRefreshPreservesDrafts() {
    std::cout << "[RUN] 261209_0001 hub language refresh preserves drafts..."
              << std::endl;
    emebalachat::RefreshLiveSettingsHubAfterLanguageCommit();
    emebalachat::RefreshLiveSettingsHubForLocaleChange();
    HubGuard guard;
    emebalachat::SetHubActions(WiredActions());
    emebalachat::AppConfig config;
    guard.hwnd = emebalachat::CreateSettingsHubForTest(
        config, emebalachat::HubRuntimeState{}, HWND_MESSAGE);
    TEST_CHECK(guard.hwnd != nullptr, "261209_0001: refresh hub creates");
    if (guard.hwnd == nullptr) return;
    ::SetWindowTextW(::GetDlgItem(guard.hwnd, sh::kIdHotkeyToggle), L"Ctrl+F8");
    ::SetWindowTextW(::GetDlgItem(guard.hwnd, sh::kIdTemperature), L"1.25");
    ::CheckDlgButton(guard.hwnd, sh::kIdAutoSend, BST_CHECKED);
    ::SendMessageW(::GetDlgItem(guard.hwnd, sh::kIdActiveEngineCombo),
                   CB_SETCURSEL, 3, 0);
    config.SetTypeLanguages("fr", "FutureStoredTarget");
    config.SetDragLanguages("FutureStoredSource", "it");
    emebalachat::RefreshLiveSettingsHubAfterLanguageCommit();
    TEST_CHECK(TextOf(guard.hwnd, sh::kIdTypingPairValue) ==
                   emebalachat::I18n::GetLanguageDisplayName("fr") &&
               TextOf(guard.hwnd, sh::kIdTypingTargetValue) == L"FutureStoredTarget" &&
               TextOf(guard.hwnd, sh::kIdDragPairValue) == L"FutureStoredSource" &&
               TextOf(guard.hwnd, sh::kIdDragTargetValue) ==
                   emebalachat::I18n::GetLanguageDisplayName("it"),
               "261209_0001: language refresh updates all four values nondestructively");
    TEST_CHECK(TextOf(guard.hwnd, sh::kIdHotkeyToggle) == L"Ctrl+F8" &&
                   TextOf(guard.hwnd, sh::kIdTemperature) == L"1.25" &&
                   ::IsDlgButtonChecked(guard.hwnd, sh::kIdAutoSend) == BST_CHECKED &&
                   ::SendMessageW(::GetDlgItem(guard.hwnd, sh::kIdActiveEngineCombo),
                                  CB_GETCURSEL, 0, 0) == 3,
               "261209_0001: language refresh preserves hotkey/sampling/toggle/engine drafts");
    TEST_CHECK(::IsWindow(guard.hwnd) &&
                   config.type_source_language == "fr" &&
                   config.type_target_language == "FutureStoredTarget",
               "261209_0001: language commits remain immediate before hub apply");
    ::SendMessageW(guard.hwnd, WM_COMMAND, MAKEWPARAM(IDCANCEL, BN_CLICKED), 0);
    TEST_CHECK(!::IsWindow(guard.hwnd) &&
                   config.type_source_language == "fr" &&
                   config.type_target_language == "FutureStoredTarget",
               "261209_0001: Cancel does not roll back immediate language commits");
    guard.hwnd = nullptr;
}

void TestLocaleRelocalization() {
    std::cout << "[RUN] 261209_0001 hub locale relocalization preserves state..."
              << std::endl;
    HubGuard guard;
    emebalachat::I18n::SetLocale(emebalachat::UiLocale::English);
    emebalachat::SetHubActions(WiredActions());
    emebalachat::AppConfig config;
    config.SetTypeLanguages("ko", "en");
    guard.hwnd = emebalachat::CreateSettingsHubForTest(
        config, emebalachat::HubRuntimeState{}, HWND_MESSAGE);
    TEST_CHECK(guard.hwnd != nullptr, "261209_0001: locale hub creates");
    if (guard.hwnd == nullptr) return;
    ::SetWindowTextW(::GetDlgItem(guard.hwnd, sh::kIdHotkeyToggle), L"Ctrl+F8");
    ::SetWindowTextW(::GetDlgItem(guard.hwnd, sh::kIdTemperature), L"1.25");
    ::CheckDlgButton(guard.hwnd, sh::kIdAutoSend, BST_CHECKED);
    ::SendMessageW(::GetDlgItem(guard.hwnd, sh::kIdWarmupCombo), CB_SETCURSEL, 1, 0);
    ::SendMessageW(::GetDlgItem(guard.hwnd, sh::kIdActiveEngineCombo), CB_SETCURSEL, 3, 0);
    ::SetFocus(nullptr);
    const HWND focus_before_refresh = ::GetFocus();
    const bool focus_was_inside = focus_before_refresh != nullptr &&
                                  ::IsChild(guard.hwnd, focus_before_refresh);
    const std::wstring ok_before = TextOf(guard.hwnd, IDOK);
    const std::wstring source_before = TextOf(guard.hwnd, sh::kIdTypingPairChange);
    const std::wstring engine_before = ComboTextOf(guard.hwnd, sh::kIdActiveEngineCombo);
    const std::wstring warmup_before = ComboTextOf(guard.hwnd, sh::kIdWarmupCombo);
    const std::wstring tab_before = TabTextOf(guard.hwnd, 0);
    ::SetWindowTextW(::GetDlgItem(guard.hwnd, sh::kIdHotkeyToggleMsg), L"stale verdict");
    emebalachat::I18n::SetLocale(emebalachat::UiLocale::Korean);
    emebalachat::RefreshLiveSettingsHubForLocaleChange();
    TEST_CHECK(::IsWindow(guard.hwnd),
               "261209_0001: locale refresh keeps the same hidden window");
    TEST_CHECK(!focus_was_inside ||
                   ::GetFocus() == focus_before_refresh ||
                   !::IsChild(guard.hwnd, ::GetFocus()),
               "261209_0001: locale refresh never moves focus to a different hub control");
    TEST_CHECK(TextOf(guard.hwnd, IDOK) != ok_before &&
                   TextOf(guard.hwnd, sh::kIdTypingPairChange) != source_before &&
                   ComboTextOf(guard.hwnd, sh::kIdActiveEngineCombo) != engine_before &&
                   ComboTextOf(guard.hwnd, sh::kIdWarmupCombo) != warmup_before &&
                   TabTextOf(guard.hwnd, 0) != tab_before,
               "261209_0001: footer, role button, combos and tabs relocalize in place");
    TEST_CHECK(TextOf(guard.hwnd, IDOK) ==
                   emebalachat::I18n::Get(emebalachat::StringId::DialogOk) &&
               TextOf(guard.hwnd, sh::kIdDragTargetChange) ==
                   emebalachat::I18n::Get(emebalachat::StringId::MenuTargetLang) + L"\u2026",
               "261209_0001: relabeled text matches the shared locale tables");
    TEST_CHECK(TextOf(guard.hwnd, sh::kIdHotkeyToggle) == L"Ctrl+F8" &&
                   TextOf(guard.hwnd, sh::kIdTemperature) == L"1.25" &&
                   ::IsDlgButtonChecked(guard.hwnd, sh::kIdAutoSend) == BST_CHECKED &&
                   ::SendMessageW(::GetDlgItem(guard.hwnd, sh::kIdWarmupCombo),
                                  CB_GETCURSEL, 0, 0) == 1 &&
                   ::SendMessageW(::GetDlgItem(guard.hwnd, sh::kIdActiveEngineCombo),
                                  CB_GETCURSEL, 0, 0) == 3,
               "261209_0001: locale refresh preserves drafts and combo selections");
    TEST_CHECK(TextOf(guard.hwnd, sh::kIdHotkeyToggleMsg).empty(),
               "261209_0001: stale hotkey verdicts are cleared on locale change");
    TEST_CHECK(TextOf(guard.hwnd, sh::kIdWarmupDesc) ==
                   emebalachat::I18n::Get(emebalachat::StringId::LoadModeWarmupDesc),
               "261209_0001: dynamic warmup description follows the current locale");
    const HWND capture_focus = ::GetDlgItem(guard.hwnd, sh::kIdHotkeyToggle);
    ::SetFocus(capture_focus);
    const bool capture_was_focused = ::GetFocus() == capture_focus;
    emebalachat::RefreshLiveSettingsHubForLocaleChange();
    TEST_CHECK(TextOf(guard.hwnd, sh::kIdHotkeyToggle) == L"F9" &&
                   (!capture_was_focused || ::GetFocus() == capture_focus),
               "261209_0001: active hotkey capture restores last-valid safely");
}

} // namespace hub_language_pair_tests
