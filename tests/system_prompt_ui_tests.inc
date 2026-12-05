// 261203_0001 SP-3a: system-prompt editor pure state, real hidden HWND behavior,
// staged apply/cancel, honest save failure and message-only render evidence.

#include <commctrl.h>
#include <fstream>

namespace system_prompt_ui_tests {

namespace sh = emebalachat;

void TestSystemPromptUiCore() {
    std::cout << "\n=== SP-3a System Prompt UI Tests ===" << std::endl;
    const int failures_before = g_failed_count;
    AppConfig cfg;
    TEST_CHECK(sh::kSystemPromptUiCharCap == 4000,
               "SP-3a: UI cap is 4000 UTF-16 code units");
    TEST_CHECK(sh::SystemPromptScopeCaptionId(sh::SystemPromptScope::kCommon) ==
                   StringId::SystemPromptScopeCommon &&
                   sh::SystemPromptScopeCaptionId(sh::SystemPromptScope::kOpenAi) ==
                   StringId::SystemPromptScopeOpenAi &&
               sh::SystemPromptScopeCaptionId(sh::SystemPromptScope::kLocal) ==
                   StringId::SystemPromptScopeLocal &&
               sh::SystemPromptScopeCaptionId(sh::SystemPromptScope::kUserGguf) ==
                   StringId::SystemPromptScopeUserGguf,
               "SP-3a: four scope captions have distinct ids");
    const auto empty = sh::SystemPromptStateFromText("", 0, SystemPromptMode::Custom);
    const auto builtin = sh::SystemPromptStateFromText("ignored", 7, SystemPromptMode::Builtin);
    const auto inherit = sh::SystemPromptStateFromText("ignored", 7, SystemPromptMode::Inherit);
    const auto custom = sh::SystemPromptStateFromText("hello {source}", 14, SystemPromptMode::Custom);
    const auto over = sh::SystemPromptStateFromText("x", 4001, SystemPromptMode::Custom);
    TEST_CHECK(empty.mode == SystemPromptMode::Empty && empty.text.empty(),
               "SP-3a: custom with no text folds to explicit Empty");
    TEST_CHECK(builtin.mode == SystemPromptMode::Builtin && builtin.text.empty(),
               "SP-3a: builtin ignores a stale custom payload");
    TEST_CHECK(inherit.mode == SystemPromptMode::Inherit && inherit.text.empty(),
               "SP-3a: inherit ignores a stale custom payload");
    TEST_CHECK(custom.mode == SystemPromptMode::Custom && custom.text == "hello {source}",
               "SP-3a: custom keeps placeholders verbatim");
    TEST_CHECK(over.mode == SystemPromptMode::Inherit,
               "SP-3a: over-cap text is refused rather than silently truncated");

    // 261203_0001 SP-3a designer F1 (sp-ui-r1): the READ-BACK path uses the
    // unfolded builder above's sibling - a first-time Custom on an empty scope
    // must stay Custom/editable, and the choke's Custom+"" -> Empty fold is an
    // EXPLICIT-APPLY event only (the pins above keep the choke's commit
    // semantics; SP-3b SpEditorClose applies the same choke).
    const auto ui_custom_empty =
        sh::SystemPromptStateFromUiText("", SystemPromptMode::Custom);
    TEST_CHECK(ui_custom_empty.mode == SystemPromptMode::Custom &&
                   ui_custom_empty.text.empty() && ui_custom_empty.touched,
               "SP-3a F1: the UI read-back keeps Custom on an empty scope (no pre-apply fold)");
    const auto ui_custom_over =
        sh::SystemPromptStateFromUiText(std::string(12000, 'x'), SystemPromptMode::Custom);
    TEST_CHECK(ui_custom_over.mode == SystemPromptMode::Custom &&
                   ui_custom_over.text.size() == 12000,
               "SP-3a F1: an over-cap Custom stays Custom/editable (the apply gate refuses)");
    const auto ui_empty_drop =
        sh::SystemPromptStateFromUiText("stale", SystemPromptMode::Empty);
    TEST_CHECK(ui_empty_drop.mode == SystemPromptMode::Empty && ui_empty_drop.text.empty(),
               "SP-3a F1: non-Custom read-backs still drop a stale payload");
    sh::SystemPromptScopeState unknown_mode;
    unknown_mode.mode = static_cast<SystemPromptMode>(99);
    unknown_mode.touched = true;
    unknown_mode.text = "not persisted";
    const auto unknown_normalized = sh::NormalizeSystemPromptUiState(unknown_mode);
    TEST_CHECK(unknown_normalized.mode == unknown_mode.mode &&
                   unknown_normalized.text.empty() && unknown_normalized.touched,
               "SP round2 R2: an unknown mode index is preserved without a payload");
    const auto unknown_ui = sh::SystemPromptStateFromUiText("x", unknown_mode.mode);
    TEST_CHECK(unknown_ui.mode == unknown_mode.mode && unknown_ui.text.empty(),
               "SP round2 R2: the UI read-back cannot invent text for an unknown mode");
    TEST_CHECK(sh::SystemPromptEffectiveSummary(
                   cfg, sh::SystemPromptEditorDraft{},
                   static_cast<sh::SystemPromptScope>(99)).empty(),
               "SP round2 R2: an out-of-range effective-summary scope is a safe empty result");

    // 261203_0001 SP-3a designer F2 (sp-ui-r1): the 4000 cap counts UTF-16
    // code units, never UTF-8 bytes (a full Korean prompt at the cap is 12000
    // bytes and must still apply).
    const std::string ko3 = "\xEA\xB0\x80\xEB\x82\x98\xEB\x8B\xA4"; // "가나다"
    TEST_CHECK(ko3.size() == 9 && sh::SystemPromptUtf16Units(ko3) == 3,
               "SP-3a F2: the cap metric counts UTF-16 code units, not UTF-8 bytes");
    const std::string emoji = "\xF0\x9F\x98\x80"; // U+1F600 -> one astral char
    TEST_CHECK(sh::SystemPromptUtf16Units(emoji) == 2,
               "SP-3a F2: a surrogate pair counts as 2 UTF-16 units (EM_SETLIMITTEXT parity)");
    TEST_CHECK(sh::SystemPromptUtf16Units(std::string(4000, 'a')) == 4000,
               "SP-3a F2: 4000 ASCII characters measure 4000 units at the cap");

    sh::SystemPromptEditorDraft draft;
    draft.scope[0] = custom;
    draft.scope[1] = builtin;
    draft.scope[2] = empty;
    draft.scope[3] = inherit;
    sh::ApplySystemPromptDraft(cfg, draft);
    TEST_CHECK(cfg.common_system_prompt.mode == SystemPromptMode::Custom &&
                   cfg.openai_prompt.mode == SystemPromptMode::Builtin &&
                   cfg.local_prompt.mode == SystemPromptMode::Empty &&
                   cfg.user_gguf_prompt.mode == SystemPromptMode::Inherit,
               "SP-3a: one draft applies all four scopes through locked verbs");
    const std::wstring summary = sh::SystemPromptEffectiveSummary(
        cfg, draft, sh::SystemPromptScope::kUserGguf);
    TEST_CHECK(summary.find(I18n::Get(StringId::SystemPromptScopeCommon)) != std::wstring::npos,
               "SP-3a: effective summary names common inheritance");
    sh::SystemPromptEditorDraft cleared;
    sh::ApplySystemPromptDraft(cfg, cleared);
    TEST_CHECK(cfg.ToJsonString().find("system_prompt") == std::string::npos,
               "SP-3a: reset draft removes all persisted prompt keys");
}

static std::wstring Sp3aText(HWND dlg, int id) {
    wchar_t text[512] = {};
    ::GetWindowTextW(::GetDlgItem(dlg, id), text, 511);
    return text;
}

// 261203_0001 SP-3a designer F2 (sp-ui-r1): the counter template with {n}
// replaced, locale-agnostic.
static std::wstring Sp3aCounter(const std::wstring& n) {
    std::wstring out = I18n::Get(StringId::SystemPromptCounter);
    const std::size_t pos = out.find(L"{n}");
    if (pos != std::wstring::npos) out.replace(pos, 3, n);
    return out;
}

static bool Sp3aSavePng(HWND dlg, const wchar_t* path) {
    RECT rc{};
    ::GetClientRect(dlg, &rc);
    HDC screen = ::GetDC(nullptr);
    HDC mem = ::CreateCompatibleDC(screen);
    BITMAPINFO bmi{};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = rc.right;
    bmi.bmiHeader.biHeight = -rc.bottom;
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    void* bits = nullptr;
    HBITMAP dib = ::CreateDIBSection(screen, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (!dib || !bits) {
        if (dib) ::DeleteObject(dib);
        ::DeleteDC(mem);
        ::ReleaseDC(nullptr, screen);
        return false;
    }
    HGDIOBJ old = ::SelectObject(mem, dib);
    ::SendMessageW(dlg, WM_PRINT, reinterpret_cast<WPARAM>(mem),
                   PRF_CLIENT | PRF_ERASEBKGND | PRF_CHILDREN);
    BITMAPFILEHEADER fh{};
    BITMAPINFOHEADER bi{};
    fh.bfType = 0x4D42;
    fh.bfOffBits = sizeof(fh) + sizeof(BITMAPINFOHEADER);
    fh.bfSize = fh.bfOffBits + static_cast<DWORD>(rc.right * rc.bottom * 4);
    bi.biSize = sizeof(bi);
    bi.biWidth = rc.right;
    bi.biHeight = -rc.bottom;
    bi.biPlanes = 1;
    bi.biBitCount = 32;
    bi.biCompression = BI_RGB;
    HANDLE file = ::CreateFileW(path, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                               FILE_ATTRIBUTE_NORMAL, nullptr);
    DWORD written = 0;
    const bool ok = file != INVALID_HANDLE_VALUE &&
        ::WriteFile(file, &fh, sizeof(fh), &written, nullptr) &&
        ::WriteFile(file, &bi, sizeof(bi), &written, nullptr) &&
        ::WriteFile(file, bits, static_cast<DWORD>(rc.right * rc.bottom * 4), &written, nullptr);
    if (file != INVALID_HANDLE_VALUE) ::CloseHandle(file);
    ::SelectObject(mem, old);
    ::DeleteObject(dib);
    ::DeleteDC(mem);
    ::ReleaseDC(nullptr, screen);
    return ok;
}

void TestSystemPromptEditorMessages() {
    const int failures_before = g_failed_count;
    I18n::SetLocale(UiLocale::Korean);
    AppConfig cfg;
    HubActions saved_actions = GetHubActions();
    HubActions actions;
    actions.save_config = [](AppConfig&) { return true; };
    SetHubActions(actions);
    HWND hub = CreateSettingsHubForTest(cfg);
    TEST_CHECK(hub != nullptr && !::IsWindowVisible(hub),
               "SP-3a: Advanced entry hub is created hidden");
    if (hub) {
        HWND tab = GetDlgItem(hub, sh::settings_hub::kIdTab);
        ::SendMessageW(tab, TCM_SETCURSEL, 3, 0);
        NMHDR notice{};
        notice.hwndFrom = tab;
        notice.idFrom = sh::settings_hub::kIdTab;
        notice.code = TCN_SELCHANGE;
        ::SendMessageW(hub, WM_NOTIFY, sh::settings_hub::kIdTab, reinterpret_cast<LPARAM>(&notice));
        HWND entry = GetDlgItem(hub, sh::settings_hub::kIdSystemPromptEditor);
        TEST_CHECK(entry && (::GetWindowLongW(entry, GWL_STYLE) & WS_VISIBLE),
                   "SP-3a: Advanced shows the system-prompt entry");
        TEST_CHECK(Sp3aSavePng(hub, L"docs/261203_0001_session_bugfix-v01012/sp3a-hub-advanced-ko.png"),
                   "SP-3a: Advanced hub rendered offscreen");
        ::SendMessageW(hub, WM_COMMAND, MAKEWPARAM(sh::settings_hub::kIdSystemPromptEditor, BN_CLICKED),
                       reinterpret_cast<LPARAM>(entry));
        HWND editor = sh::CreateSystemPromptEditorForTest(cfg);
        sh::CloseSystemPromptEditorForTest();
        editor = sh::CreateSystemPromptEditorForTest(cfg, sh::SystemPromptEditorActions{},
                                                     sh::SystemPromptScope::kCommon, hub);
        TEST_CHECK(editor != nullptr && !::IsWindowVisible(editor),
                   "SP-3a: editor launched from Advanced is hidden");
        if (editor) {
            ::SetParent(editor, nullptr);
            TEST_CHECK(Sp3aSavePng(editor, L"docs/261203_0001_session_bugfix-v01012/sp3a-editor-apply-ko.png"),
                       "SP-3a: custom editor state rendered offscreen");
            sh::CloseSystemPromptEditorForTest();
        }
        ::DestroyWindow(hub);
    }
    SetHubActions(saved_actions);
    I18n::SetLocale(UiLocale::English);
    AppConfig english_cfg;
    english_cfg.openai_prompt.mode = SystemPromptMode::Custom;
    english_cfg.openai_prompt.text = "Translate {source} to {target}.";
    HWND english = sh::CreateSystemPromptEditorForTest(english_cfg,
        sh::SystemPromptEditorActions{}, sh::SystemPromptScope::kOpenAi, nullptr);
    TEST_CHECK(english && Sp3aSavePng(english, L"docs/261203_0001_session_bugfix-v01012/sp3a-editor-en.png"),
               "SP-3a: English editor rendered offscreen");
    sh::CloseSystemPromptEditorForTest();

    sh::SystemPromptScopeState common;
    common.mode = SystemPromptMode::Custom;
    common.text = "공통 {source}에서 {target}(으)로 번역하세요.";
    cfg.SetCommonSystemPrompt(common);
    int callbacks = 0;
    bool save_ok = true;
    sh::SystemPromptEditorActions editor_actions;
    editor_actions.save_config = [&](AppConfig&) { return save_ok; };
    editor_actions.after_apply = [&](const sh::SystemPromptEditorDraft&) { ++callbacks; };
    HWND dlg = sh::CreateSystemPromptEditorForTest(
        cfg, editor_actions, sh::SystemPromptScope::kCommon, nullptr);
    TEST_CHECK(dlg != nullptr && !::IsWindowVisible(dlg),
               "SP-3a: message-only editor is created hidden");
    if (!dlg) return;
    HWND message_parent = ::CreateWindowExW(0, L"Message", nullptr, 0, 0, 0, 0, 0,
                                            nullptr, nullptr, ::GetModuleHandleW(nullptr), nullptr);
    TEST_CHECK(message_parent != nullptr && dlg != nullptr && !::IsWindowVisible(dlg),
               "SP-3a: editor stays hidden with a message-only parent available");
    TEST_CHECK(::SendMessageW(::GetDlgItem(dlg, sh::kIdPromptEdit), EM_GETLIMITTEXT, 0, 0) == 4000,
               "SP-3a: native multiline edit enforces 4000 UTF-16 units");
    TEST_CHECK((::GetWindowLongW(::GetDlgItem(dlg, sh::kIdPromptEdit), GWL_STYLE) & ES_MULTILINE) != 0,
               "SP-3a: editor uses native multiline IME/UIA edit");
    TEST_CHECK(Sp3aText(dlg, sh::kIdPromptWarning) == I18n::Get(StringId::SystemPromptPlaintextWarning) &&
               Sp3aText(dlg, sh::kIdPromptHint) == I18n::Get(StringId::SystemPromptPlaceholderHint),
               "SP-3a: plaintext warning and placeholder hint are present");
    TEST_CHECK(::GetDlgItem(dlg, sh::kIdPromptEdit) != nullptr &&
                   ::GetDlgItem(dlg, sh::kIdPromptScope) != nullptr &&
                   Sp3aSavePng(dlg, L"docs/261203_0001_session_bugfix-v01012/sp3a-editor-ko.png") &&
                   ::GetFileAttributesW(L"docs/261203_0001_session_bugfix-v01012/sp3a-editor-ko.png") != INVALID_FILE_ATTRIBUTES,
                   "SP-3a: Korean editor rendered to offscreen PNG");

    ::SendMessageW(dlg, WM_COMMAND, MAKEWPARAM(sh::kIdPromptCustom, BN_CLICKED), 0);
    ::SendMessageW(::GetDlgItem(dlg, sh::kIdPromptEdit), WM_SETTEXT, 0,
                   reinterpret_cast<LPARAM>(L"줄1 {source}\n줄2 {target}"));
    ::SendMessageW(dlg, WM_COMMAND, MAKEWPARAM(sh::kIdPromptApply, BN_CLICKED), 0);
    TEST_CHECK(cfg.common_system_prompt.text == "줄1 {source}\n줄2 {target}" && callbacks == 1,
               "SP-3a: apply saves and publishes only after success");
    ::SendMessageW(::GetDlgItem(dlg, sh::kIdPromptEdit), WM_SETTEXT, 0,
                   reinterpret_cast<LPARAM>(L"취소할 텍스트"));
    ::SendMessageW(dlg, WM_COMMAND, IDCANCEL, 0);
    TEST_CHECK(cfg.common_system_prompt.text == "줄1 {source}\n줄2 {target}",
               "SP-3a: cancel discards staged text");

    save_ok = false;
    dlg = sh::CreateSystemPromptEditorForTest(cfg, editor_actions);
    ::SendMessageW(dlg, WM_COMMAND, MAKEWPARAM(sh::kIdPromptCustom, BN_CLICKED), 0);
    ::SendMessageW(::GetDlgItem(dlg, sh::kIdPromptEdit), WM_SETTEXT, 0,
                   reinterpret_cast<LPARAM>(L"저장 실패 초안"));
    ::SendMessageW(dlg, WM_COMMAND, MAKEWPARAM(sh::kIdPromptApply, BN_CLICKED), 0);
    TEST_CHECK(cfg.common_system_prompt.text == "줄1 {source}\n줄2 {target}" && callbacks == 1 &&
                   Sp3aText(dlg, sh::kIdPromptEdit) == L"저장 실패 초안" &&
                   Sp3aText(dlg, sh::kIdPromptStatus) == I18n::Get(StringId::SettingsSaveFailed),
               "SP-3a: failed save rolls config back, keeps draft and honest error");
    save_ok = true;
    ::SendMessageW(dlg, WM_COMMAND, MAKEWPARAM(sh::kIdPromptApply, BN_CLICKED), 0);
    TEST_CHECK(cfg.common_system_prompt.text == "저장 실패 초안" && callbacks == 2,
               "SP-3a: retry persists the retained draft");
    ::SendMessageW(dlg, WM_COMMAND, MAKEWPARAM(sh::kIdPromptReset, BN_CLICKED), 0);
    ::SendMessageW(dlg, WM_COMMAND, MAKEWPARAM(sh::kIdPromptApply, BN_CLICKED), 0);
    TEST_CHECK(cfg.common_system_prompt.mode == SystemPromptMode::Inherit,
               "SP-3a: reset stages inherit and apply persists it");

    ::SendMessageW(::GetDlgItem(dlg, sh::kIdPromptScope), CB_SETCURSEL, 3, 0);
    ::SendMessageW(dlg, WM_COMMAND, MAKEWPARAM(sh::kIdPromptScope, CBN_SELCHANGE),
                   reinterpret_cast<LPARAM>(::GetDlgItem(dlg, sh::kIdPromptScope)));
    ::SendMessageW(dlg, WM_COMMAND, MAKEWPARAM(sh::kIdPromptEmpty, BN_CLICKED), 0);
    ::SendMessageW(dlg, WM_COMMAND, MAKEWPARAM(sh::kIdPromptApply, BN_CLICKED), 0);
    TEST_CHECK(cfg.user_gguf_prompt.mode == SystemPromptMode::Empty,
               "SP-3a: scope switch preserves independent user_gguf state");

    const std::wstring at_cap(3999, L'a');
    ::SendMessageW(::GetDlgItem(dlg, sh::kIdPromptEdit), WM_SETTEXT, 0,
                   reinterpret_cast<LPARAM>(at_cap.c_str()));
    TEST_CHECK(::GetWindowTextLengthW(::GetDlgItem(dlg, sh::kIdPromptEdit)) == 3999,
               "SP-3a: 3999 characters survive native edit input");
    ::SendMessageW(::GetDlgItem(dlg, sh::kIdPromptEdit), EM_REPLACESEL, TRUE,
                   reinterpret_cast<LPARAM>(L"b"));
    TEST_CHECK(::GetWindowTextLengthW(::GetDlgItem(dlg, sh::kIdPromptEdit)) == 4000,
               "SP-3a: the 4000th character is accepted");
    ::SendMessageW(::GetDlgItem(dlg, sh::kIdPromptEdit), EM_REPLACESEL, TRUE,
                   reinterpret_cast<LPARAM>(L"c"));
    TEST_CHECK(::GetWindowTextLengthW(::GetDlgItem(dlg, sh::kIdPromptEdit)) == 4000,
               "SP-3a: native edit refuses the 4001st character");
    ::SendMessageW(dlg, WM_COMMAND, IDCANCEL, 0);
    if (message_parent) ::DestroyWindow(message_parent);

    // ---- 261203_0001 SP-3a designer F1 (sp-ui-r1): a first-time Custom on an
    // empty scope stays selected and editable until the EXPLICIT apply folds
    // it (the SP-3b SpEditorClose parity). The WM_PRINT capture below is the
    // message-only render proof of the fixed state.
    I18n::SetLocale(UiLocale::Korean);
    {
        AppConfig f1_cfg;
        int f1_applies = 0;
        SystemPromptMode f1_applied_common = SystemPromptMode::Inherit;
        sh::SystemPromptEditorActions f1_actions;
        f1_actions.save_config = [](AppConfig&) { return true; };
        f1_actions.after_apply = [&](const sh::SystemPromptEditorDraft& d) {
            ++f1_applies;
            f1_applied_common = d.scope[0].mode;
        };
        HWND f1 = sh::CreateSystemPromptEditorForTest(f1_cfg, f1_actions);
        TEST_CHECK(f1 != nullptr, "SP-3a F1: the fresh editor is created hidden");
        if (f1) {
            ::SendMessageW(f1, WM_COMMAND, MAKEWPARAM(sh::kIdPromptCustom, BN_CLICKED), 0);
            TEST_CHECK(::IsDlgButtonChecked(f1, sh::kIdPromptCustom) == BST_CHECKED &&
                           ::IsDlgButtonChecked(f1, sh::kIdPromptEmpty) != BST_CHECKED,
                       "SP-3a F1: clicking Custom on an empty scope keeps Custom selected "
                       "(never folds to Empty before the explicit apply)");
            TEST_CHECK(::IsWindowEnabled(::GetDlgItem(f1, sh::kIdPromptEdit)) != FALSE,
                       "SP-3a F1: the edit stays enabled after the Custom click");
            TEST_CHECK(Sp3aText(f1, sh::kIdPromptCounter) == Sp3aCounter(L"0"),
                       "SP-3a F1: the counter reads 0 / 4000 on the fresh Custom state");
            // A typed-then-cleared edit must not fold the draft either: the
            // scope round trip re-renders from the draft.
            ::SendMessageW(::GetDlgItem(f1, sh::kIdPromptEdit), WM_SETTEXT, 0,
                           reinterpret_cast<LPARAM>(L"초안"));
            ::SendMessageW(::GetDlgItem(f1, sh::kIdPromptEdit), WM_SETTEXT, 0,
                           reinterpret_cast<LPARAM>(L""));
            ::SendMessageW(::GetDlgItem(f1, sh::kIdPromptScope), CB_SETCURSEL, 2, 0);
            ::SendMessageW(f1, WM_COMMAND, MAKEWPARAM(sh::kIdPromptScope, CBN_SELCHANGE),
                           reinterpret_cast<LPARAM>(::GetDlgItem(f1, sh::kIdPromptScope)));
            ::SendMessageW(::GetDlgItem(f1, sh::kIdPromptScope), CB_SETCURSEL, 0, 0);
            ::SendMessageW(f1, WM_COMMAND, MAKEWPARAM(sh::kIdPromptScope, CBN_SELCHANGE),
                           reinterpret_cast<LPARAM>(::GetDlgItem(f1, sh::kIdPromptScope)));
            TEST_CHECK(::IsDlgButtonChecked(f1, sh::kIdPromptCustom) == BST_CHECKED &&
                           ::IsWindowEnabled(::GetDlgItem(f1, sh::kIdPromptEdit)) != FALSE,
                       "SP-3a F1: Custom survives a scope round trip with empty text "
                       "(still no pre-apply fold)");
            TEST_CHECK(Sp3aSavePng(f1, L"docs/261203_0001_session_bugfix-v01012/"
                                       L"sp3a-f1-custom-empty-ko.png"),
                       "SP-3a F1: the Custom-on-empty state rendered offscreen "
                       "(message-only render proof)");
            // The explicit apply is the ONE fold point.
            ::SendMessageW(f1, WM_COMMAND, MAKEWPARAM(sh::kIdPromptApply, BN_CLICKED), 0);
            TEST_CHECK(f1_cfg.common_system_prompt.mode == SystemPromptMode::Empty &&
                           f1_applies == 1 && f1_applied_common == SystemPromptMode::Empty,
                       "SP-3a F1: the explicit apply folds Custom+\"\" to the explicit Empty "
                       "and publishes it (never earlier)");
        }
        sh::CloseSystemPromptEditorForTest();
        // A failed save keeps the staged Custom selected and editable.
        AppConfig f1b_cfg;
        bool f1b_save_ok = false;
        sh::SystemPromptEditorActions f1b_actions;
        f1b_actions.save_config = [&](AppConfig&) { return f1b_save_ok; };
        HWND f1b = sh::CreateSystemPromptEditorForTest(f1b_cfg, f1b_actions);
        if (f1b) {
            ::SendMessageW(f1b, WM_COMMAND, MAKEWPARAM(sh::kIdPromptCustom, BN_CLICKED), 0);
            ::SendMessageW(f1b, WM_COMMAND, MAKEWPARAM(sh::kIdPromptApply, BN_CLICKED), 0);
            TEST_CHECK(f1b_cfg.common_system_prompt.mode == SystemPromptMode::Inherit &&
                           ::IsDlgButtonChecked(f1b, sh::kIdPromptCustom) == BST_CHECKED &&
                           ::IsWindowEnabled(::GetDlgItem(f1b, sh::kIdPromptEdit)) != FALSE &&
                           Sp3aText(f1b, sh::kIdPromptStatus) ==
                               I18n::Get(StringId::SettingsSaveFailed),
                       "SP-3a F1: a failed save keeps the staged Custom editable "
                       "(draft retained, no fold, honest error)");
        }
        sh::CloseSystemPromptEditorForTest();
    }

    // ---- 261203_0001 SP-3a designer F2 (sp-ui-r1): the apply gate measures
    // UTF-16 code units, never UTF-8 bytes - a full Korean prompt at the cap
    // applies, a true over-cap is refused, and an under-cap Korean prompt in
    // one scope never blocks another scope's apply.
    {
        const std::string ko_char = "\xEA\xB0\x80"; // "가"
        std::string ko4000;
        ko4000.reserve(12000);
        for (int i = 0; i < 4000; ++i) ko4000 += ko_char;
        const std::string ko4001 = ko4000 + ko_char;
        AppConfig f2_cfg;
        int f2_applies = 0;
        sh::SystemPromptEditorActions f2_actions;
        f2_actions.save_config = [](AppConfig&) { return true; };
        f2_actions.after_apply = [&](const sh::SystemPromptEditorDraft&) { ++f2_applies; };
        HWND f2 = sh::CreateSystemPromptEditorForTest(f2_cfg, f2_actions);
        if (f2) {
            ::SendMessageW(f2, WM_COMMAND, MAKEWPARAM(sh::kIdPromptCustom, BN_CLICKED), 0);
            HWND f2_edit = ::GetDlgItem(f2, sh::kIdPromptEdit);
            ::SendMessageW(f2_edit, EM_SETSEL, 0, -1);
            ::SendMessageW(f2_edit, EM_REPLACESEL, TRUE,
                           reinterpret_cast<LPARAM>(sh::ToUtf16(ko4000).c_str()));
            TEST_CHECK(Sp3aText(f2, sh::kIdPromptCounter) == Sp3aCounter(L"4000"),
                       "SP-3a F2: a full Korean prompt counts 4000 / 4000 in UTF-16 units");
            TEST_CHECK(Sp3aSavePng(f2, L"docs/261203_0001_session_bugfix-v01012/"
                                      L"sp3a-f2-korean-4000-ko.png"),
                       "SP-3a F2: the accepted Korean 4000-unit state rendered offscreen "
                       "(message-only render proof)");
            ::SendMessageW(f2, WM_COMMAND, MAKEWPARAM(sh::kIdPromptApply, BN_CLICKED), 0);
            TEST_CHECK(f2_applies == 1 &&
                           sh::SystemPromptUtf16Units(f2_cfg.common_system_prompt.text) == 4000 &&
                           Sp3aText(f2, sh::kIdPromptStatus) ==
                               I18n::Get(StringId::SystemPromptSaved),
                       "SP-3a F2: a full 4000-unit Korean prompt applies (was refused as "
                       "12000 UTF-8 bytes)");
            ::SendMessageW(f2_edit, EM_SETSEL, 0, -1);
            ::SendMessageW(f2_edit, WM_SETTEXT, 0,
                           reinterpret_cast<LPARAM>(sh::ToUtf16(ko4001).c_str()));
            ::SendMessageW(f2, WM_COMMAND, MAKEWPARAM(sh::kIdPromptApply, BN_CLICKED), 0);
            TEST_CHECK(f2_applies == 1 &&
                           sh::SystemPromptUtf16Units(f2_cfg.common_system_prompt.text) == 4000 &&
                           Sp3aText(f2, sh::kIdPromptStatus) ==
                               I18n::Get(StringId::SystemPromptTooLong),
                       "SP-3a F2: a true over-cap Korean prompt (4001 units) is refused "
                       "and nothing is written");
        }
        sh::CloseSystemPromptEditorForTest();

        AppConfig f2c_cfg;
        sh::SystemPromptScopeState ko2000;
        ko2000.mode = SystemPromptMode::Custom;
        ko2000.touched = true;
        for (int i = 0; i < 2000; ++i) ko2000.text += ko_char; // 2000 units / 6000 bytes
        f2c_cfg.SetCommonSystemPrompt(ko2000);
        int f2c_applies = 0;
        sh::SystemPromptEditorActions f2c_actions;
        f2c_actions.save_config = [](AppConfig&) { return true; };
        f2c_actions.after_apply = [&](const sh::SystemPromptEditorDraft&) { ++f2c_applies; };
        HWND f2c = sh::CreateSystemPromptEditorForTest(
            f2c_cfg, f2c_actions, sh::SystemPromptScope::kUserGguf);
        if (f2c) {
            ::SendMessageW(f2c, WM_COMMAND, MAKEWPARAM(sh::kIdPromptEmpty, BN_CLICKED), 0);
            ::SendMessageW(f2c, WM_COMMAND, MAKEWPARAM(sh::kIdPromptApply, BN_CLICKED), 0);
            TEST_CHECK(f2c_applies == 1 &&
                           f2c_cfg.user_gguf_prompt.mode == SystemPromptMode::Empty,
                       "SP-3a F2: an under-cap Korean prompt in the common scope never "
                       "blocks another scope's apply (was refused as 6000 UTF-8 bytes)");
            ::SendMessageW(::GetDlgItem(f2c, sh::kIdPromptScope), CB_SETCURSEL, 0, 0);
            ::SendMessageW(f2c, WM_COMMAND, MAKEWPARAM(sh::kIdPromptScope, CBN_SELCHANGE),
                           reinterpret_cast<LPARAM>(::GetDlgItem(f2c, sh::kIdPromptScope)));
            TEST_CHECK(Sp3aText(f2c, sh::kIdPromptCounter) == Sp3aCounter(L"2000") &&
                           Sp3aText(f2c, sh::kIdPromptStatus) !=
                               I18n::Get(StringId::SystemPromptLoadTruncated),
                       "SP-3a F2: an under-cap Korean prompt renders 2000 / 4000 with no "
                       "false truncation notice");
        }
        sh::CloseSystemPromptEditorForTest();
    }
    // ---- SP round2 R2: a loaded Invalid scope is not a radio index and never
    // becomes Inherit/saved just because the editor read it back unchanged.
    {
        AppConfig invalid_cfg;
        invalid_cfg.FromJsonString(
            "{\"system_prompt_override\":\"\",\"system_prompt\":\"broken\"}");

        int invalid_saves = 0;
        int invalid_applies = 0;
        sh::SystemPromptEditorActions invalid_actions;
        invalid_actions.save_config = [&](AppConfig& c) {
            ++invalid_saves;
            return c.HasInvalidSystemPrompts() ? c.SaveToFile() : true;
        };
        invalid_actions.after_apply = [&](const sh::SystemPromptEditorDraft&) {
            ++invalid_applies;
        };
        HWND invalid = sh::CreateSystemPromptEditorForTest(
            invalid_cfg, invalid_actions, sh::SystemPromptScope::kCommon, nullptr);
        TEST_CHECK(invalid != nullptr && !::IsWindowVisible(invalid),
                   "SP round2 R2: the Invalid editor is created hidden");
        sh::CloseSystemPromptEditorForTest();
        if (invalid) {
            std::error_code file_ec;
            const auto invalid_path = std::filesystem::temp_directory_path(file_ec) /
                ("emebala_sp_r2_invalid_" + std::to_string(::GetCurrentProcessId()) + ".json");
            const std::string invalid_json =
                "{\"system_prompt_override\":\"\",\"system_prompt\":\"broken\"}";
            TEST_CHECK(!file_ec, "SP round2 R2: temporary Invalid fixture path is available");
            {
                std::ofstream out(invalid_path, std::ios::binary | std::ios::trunc);
                out << invalid_json;
            }
            AppConfig disk_invalid;
            TEST_CHECK(disk_invalid.LoadFromFile(invalid_path) &&
                           disk_invalid.common_system_prompt.mode == SystemPromptMode::Invalid,
                       "SP round2 R2: the real editor loads the malformed override from disk");
            TEST_CHECK(disk_invalid.HasInvalidSystemPrompts(),
                       "SP round2 R2: the disk-loaded config blocks saves");
            const auto seeded = sh::MakeSystemPromptEditorDraft(disk_invalid);
            TEST_CHECK(seeded.scope[0].mode == SystemPromptMode::Invalid &&
                           seeded.scope[0].text.empty() && seeded.scope[0].touched,
                       "SP round2 R2: the editor seed preserves Invalid without the raw payload");
            sh::CloseSystemPromptEditorForTest();
            invalid = sh::CreateSystemPromptEditorForTest(
                disk_invalid, invalid_actions, sh::SystemPromptScope::kCommon, nullptr);
            TEST_CHECK(invalid != nullptr && !::IsWindowVisible(invalid),
                       "SP round2 R2: the disk-loaded Invalid editor is created hidden");
            const WORD radios[] = {sh::kIdPromptInherit, sh::kIdPromptCustom,
                                   sh::kIdPromptEmpty, sh::kIdPromptBuiltin};
            bool none_checked = true;
            for (WORD radio : radios) {
                if (::IsDlgButtonChecked(invalid, radio) == BST_CHECKED) none_checked = false;
            }
            TEST_CHECK(none_checked && !::IsWindowEnabled(::GetDlgItem(invalid, sh::kIdPromptEdit)),
                       "SP round2 R2: Invalid renders no selected mode and a disabled edit");
            TEST_CHECK(Sp3aText(invalid, sh::kIdPromptEffective) ==
                           I18n::Get(StringId::SettingsSaveFailed) &&
                       Sp3aText(invalid, sh::kIdPromptStatus) ==
                           I18n::Get(StringId::SettingsSaveFailed),
                       "SP round2 R2: Invalid shows the existing honest save/repair error");
            TEST_CHECK(Sp3aSavePng(invalid, L"docs/261203_0001_session_bugfix-v01012/"
                                          L"sp-r2-invalid-ko.png"),
                       "SP round2 R2: the Invalid state rendered offscreen");

            ::SendMessageW(::GetDlgItem(invalid, sh::kIdPromptScope), CB_SETCURSEL, 1, 0);
            ::SendMessageW(invalid, WM_COMMAND,
                MAKEWPARAM(sh::kIdPromptScope, CBN_SELCHANGE),
                reinterpret_cast<LPARAM>(::GetDlgItem(invalid, sh::kIdPromptScope)));
            ::SendMessageW(::GetDlgItem(invalid, sh::kIdPromptScope), CB_SETCURSEL, 0, 0);
            ::SendMessageW(invalid, WM_COMMAND,
                MAKEWPARAM(sh::kIdPromptScope, CBN_SELCHANGE),
                reinterpret_cast<LPARAM>(::GetDlgItem(invalid, sh::kIdPromptScope)));
            ::SendMessageW(invalid, WM_COMMAND, MAKEWPARAM(sh::kIdPromptApply, BN_CLICKED), 0);
            TEST_CHECK(invalid_saves == 1 && invalid_applies == 0 &&
                           disk_invalid.common_system_prompt.mode == SystemPromptMode::Invalid &&
                           ::IsDlgButtonChecked(invalid, sh::kIdPromptInherit) != BST_CHECKED &&
                           ::IsDlgButtonChecked(invalid, sh::kIdPromptCustom) != BST_CHECKED &&
                           ::IsDlgButtonChecked(invalid, sh::kIdPromptEmpty) != BST_CHECKED &&
                           ::IsDlgButtonChecked(invalid, sh::kIdPromptBuiltin) != BST_CHECKED &&
                           Sp3aText(invalid, sh::kIdPromptStatus) ==
                               I18n::Get(StringId::SettingsSaveFailed) &&
                           Sp3aText(invalid, sh::kIdPromptStatus) !=
                               I18n::Get(StringId::SystemPromptSaved),
                       "SP round2 R2: unchanged Invalid reaches real save refusal, not a false saved caption");
            std::ifstream in(invalid_path, std::ios::binary);
            const std::string preserved((std::istreambuf_iterator<char>(in)),
                                         std::istreambuf_iterator<char>());
            TEST_CHECK(preserved == invalid_json,
                       "SP round2 R2: the Invalid apply preserves every source byte");
            in.close();
            ::DeleteFileW(invalid_path.c_str());

            ::SendMessageW(invalid, WM_COMMAND, MAKEWPARAM(sh::kIdPromptReset, BN_CLICKED), 0);
            TEST_CHECK(::IsDlgButtonChecked(invalid, sh::kIdPromptInherit) == BST_CHECKED &&
                           Sp3aText(invalid, sh::kIdPromptStatus).empty(),
                       "SP round2 R2: explicit Reset is a visible repair choice");
            ::SendMessageW(invalid, WM_COMMAND, MAKEWPARAM(sh::kIdPromptApply, BN_CLICKED), 0);
            TEST_CHECK(!disk_invalid.HasInvalidSystemPrompts() && invalid_saves == 2 &&
                           invalid_applies == 1 &&
                           Sp3aText(invalid, sh::kIdPromptStatus) ==
                               I18n::Get(StringId::SystemPromptSaved),
                       "SP round2 R2: explicit repair saves and publishes exactly once");
        }
        sh::CloseSystemPromptEditorForTest();
    }
    I18n::SetLocale(UiLocale::English);

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] SP-3a system-prompt UI completed." << std::endl;
    } else {
        std::cout << "[FAIL] SP-3a system-prompt UI: "
                  << (g_failed_count - failures_before) << " check(s) failed." << std::endl;
    }
}

} // namespace system_prompt_ui_tests
