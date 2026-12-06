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
    cfg.openai.base_url = "";
    cfg.openai.model = "gpt-4.1";
    TEST_CHECK(sh::ResolveOpenAiModelDisplay(cfg) == "OpenAI / gpt-4.1",
               "R2-02: the shared formatter reports default provider and model");
    cfg.openai.base_url = "https://provider.example/v1";
    TEST_CHECK(sh::ResolveOpenAiModelDisplay(cfg) ==
                   "https://provider.example/v1 / gpt-4.1",
               "R2-02: the shared formatter reports a custom provider and model");
    cfg.openai.model = "";
    TEST_CHECK(sh::ResolveOpenAiModelDisplay(cfg) == "https://provider.example/v1",
               "R2-02: an empty model adds no separator");
    OpenAiProfile profile;
    profile.cfg.base_url = "HTTPS://PROVIDER.EXAMPLE/V1";
    profile.cfg.model = cfg.openai.model;
    profile.name = "Active Profile";
    cfg.openai_profiles.push_back(profile);
    TEST_CHECK(sh::ResolveOpenAiModelDisplay(cfg) ==
                   "https://provider.example/v1 / Active Profile",
               "R2-02: the shared formatter preserves profile identity precedence");

    const std::filesystem::path main_cpp =
        ResolveRepoFile(L"src\\main.cpp");
    const std::filesystem::path hub_cpp =
        ResolveRepoFile(L"src\\ui\\settings_hub_window.cpp");
    const std::filesystem::path hub_hpp =
        ResolveRepoFile(L"src\\ui\\settings_hub_window.hpp");
    if (!main_cpp.empty() && !hub_cpp.empty() && !hub_hpp.empty()) {
        auto read_source = [](const std::filesystem::path& path) {
            std::ifstream in(path, std::ios::binary);
            return std::string((std::istreambuf_iterator<char>(in)),
                               std::istreambuf_iterator<char>());
        };
        auto count_definitions = [](const std::string& src) {
            const std::string needle = "std::string ResolveOpenAiModelDisplay(";
            std::size_t count = 0, pos = 0;
            while ((pos = src.find(needle, pos)) != std::string::npos) {
                ++count;
                pos += needle.size();
            }
            return count;
        };
        const std::string main_src = read_source(main_cpp);
        const std::string hub_src = read_source(hub_cpp);
        const std::string hdr_src = read_source(hub_hpp);
        TEST_CHECK(count_definitions(main_src) == 0 &&
                       count_definitions(hub_src) == 1,
                   "R2-02: ResolveOpenAiModelDisplay has exactly one definition in the hub TU");
        TEST_CHECK(main_src.find("emebalachat::ResolveOpenAiModelDisplay(config)") !=
                       std::string::npos &&
                       hub_src.find("? ResolveOpenAiModelDisplay(*g_prompt.config)") !=
                           std::string::npos,
                   "R2-02: main and the hub fallback call the shared formatter");
        TEST_CHECK(hdr_src.find("std::string ResolveOpenAiModelDisplay(const AppConfig& config);") !=
                       std::string::npos,
                   "R2-02: the shared UI header declares the formatter contract");
    } else {
        std::cout << "[SKIP] R2-02: formatter sources not resolvable." << std::endl;
    }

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
    TEST_CHECK(sh::SystemPromptEffectivePanelText(
                   cfg, nullptr,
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
    const std::wstring summary = sh::SystemPromptEffectivePanelText(
        cfg, nullptr, sh::SystemPromptScope::kUserGguf);
    TEST_CHECK(summary.find(I18n::Get(StringId::SystemPromptScopeCommon)) != std::wstring::npos,
               "SP-3a: core-backed effective summary names common inheritance");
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

// 261205_0002 S4: the truth panels hold multi-line rendered prompts, so their
// read-back needs more than Sp3aText's 512-unit buffer.
static std::wstring Sp3aBigText(HWND dlg, int id) {
    HWND ctrl = ::GetDlgItem(dlg, id);
    if (ctrl == nullptr) return {};
    const int count = ::GetWindowTextLengthW(ctrl);
    std::wstring text(static_cast<std::size_t>(count) + 1, L'\0');
    if (count > 0) ::GetWindowTextW(ctrl, text.data(), count + 1);
    text.resize(static_cast<std::size_t>(
        wcslen(text.c_str())));
    return text;
}

// 261205_0002 S4: pure layout proof at the current DPI — every visible child
// must sit inside the dialog's client rect (the DLU template grew to 470x552).
static bool Sp3aChildrenFit(HWND dlg) {
    RECT client{};
    ::GetClientRect(dlg, &client);
    bool ok = true;
    struct Ctx { RECT rc; bool* ok; } ctx{client, &ok};
    ::EnumChildWindows(dlg, [](HWND child, LPARAM param) -> BOOL {
        auto* c = reinterpret_cast<Ctx*>(param);
        if ((::GetWindowLongW(child, GWL_STYLE) & WS_VISIBLE) == 0) return TRUE;
        RECT cr{};
        ::GetWindowRect(child, &cr);
        ::MapWindowPoints(HWND_DESKTOP, ::GetParent(child),
                          reinterpret_cast<POINT*>(&cr), 2);
        if (cr.left < c->rc.left || cr.top < c->rc.top ||
            cr.right > c->rc.right || cr.bottom > c->rc.bottom) {
            *c->ok = false;
        }
        return TRUE;
    }, reinterpret_cast<LPARAM>(&ctx));
    return ok;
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
    // 261205_0002 S4: the prominent Reset-to-Inherit button is retired; the
    // Inherit radio is the same repair path (L5 pin retarget).
    ::SendMessageW(dlg, WM_COMMAND, MAKEWPARAM(sh::kIdPromptInherit, BN_CLICKED), 0);
    ::SendMessageW(dlg, WM_COMMAND, MAKEWPARAM(sh::kIdPromptApply, BN_CLICKED), 0);
    TEST_CHECK(cfg.common_system_prompt.mode == SystemPromptMode::Inherit,
               "SP-3a: the Inherit radio stages inherit and apply persists it");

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
            // 261205_0002 (U7): Invalid gets its own short/long wording — the
            // long hint in the panel and on the status line, never the generic
            // SettingsSaveFailed sentence.
            TEST_CHECK(Sp3aBigText(invalid, sh::kIdPromptEffective)
                               .find(I18n::Get(StringId::SystemPromptInvalidHint)) !=
                           std::wstring::npos &&
                       Sp3aText(invalid, sh::kIdPromptStatus) ==
                           I18n::Get(StringId::SystemPromptInvalidHint),
                       "SP round2 R2: Invalid shows the dedicated repair wording");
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
                               I18n::Get(StringId::SystemPromptInvalidHint) &&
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

            // 261205_0002 S4: the retired Reset button's repair role is the
            // Inherit radio (L5 pin retarget) — clicking it stages Inherit.
            ::SendMessageW(invalid, WM_COMMAND, MAKEWPARAM(sh::kIdPromptInherit, BN_CLICKED), 0);
            TEST_CHECK(::IsDlgButtonChecked(invalid, sh::kIdPromptInherit) == BST_CHECKED &&
                           Sp3aText(invalid, sh::kIdPromptStatus) !=
                               I18n::Get(StringId::SystemPromptInvalidHint),
                       "SP round2 R2: the Inherit radio is a visible repair choice");
            ::SendMessageW(invalid, WM_COMMAND, MAKEWPARAM(sh::kIdPromptApply, BN_CLICKED), 0);
            TEST_CHECK(!disk_invalid.HasInvalidSystemPrompts() && invalid_saves == 2 &&
                           invalid_applies == 1 &&
                           Sp3aText(invalid, sh::kIdPromptStatus) ==
                               I18n::Get(StringId::SystemPromptSaved),
                       "SP round2 R2: explicit repair saves and publishes exactly once");
        }
        sh::CloseSystemPromptEditorForTest();
    }

    // ---- 261205_0002 Option A S4/S7: hub prompt editor v2 — truth panels,
    // dynamic caption, draft marker, fold notice, preset bank lifecycle and
    // the Advanced status line (all headless, hidden HWNDs only). ----
    I18n::SetLocale(UiLocale::Korean);
    {
        auto v2_token = [](StringId id, const wchar_t* tok, const std::wstring& v) {
            std::wstring out = I18n::Get(id);
            const std::size_t pos = out.find(tok);
            if (pos != std::wstring::npos) out.replace(pos, wcslen(tok), v);
            return out;
        };
        AppConfig v2_cfg;
        SystemPromptScopeState v2_common;
        v2_common.mode = SystemPromptMode::Custom;
        v2_common.touched = true;
        v2_common.text = "공통 {source}에서 {target}(으)로 번역";
        v2_cfg.SetCommonSystemPrompt(v2_common);
        int v2_saves = 0;
        bool v2_save_ok = true;
        bool v2_confirm = true;
        sh::SystemPromptEditorActions v2_actions;
        v2_actions.save_config = [&](AppConfig&) {
            ++v2_saves;
            return v2_save_ok;
        };
        v2_actions.confirm_overwrite = [&](int) { return v2_confirm; };

        // Panels on first open: the built-in panel is the core's exact
        // built-in output and the effective panel names the saved winner.
        HWND v2 = sh::CreateSystemPromptEditorForTest(v2_cfg, v2_actions,
                                                      sh::SystemPromptScope::kLocal,
                                                      nullptr);
        TEST_CHECK(v2 != nullptr, "S4: the v2 editor is created hidden");
        if (v2) {
            TEST_CHECK(Sp3aBigText(v2, sh::kIdPromptBuiltinPanel) ==
                           sh::SystemPromptBuiltinPanelText(
                               v2_cfg, sh::SystemPromptScope::kLocal) &&
                           Sp3aBigText(v2, sh::kIdPromptBuiltinPanel)
                                   .find(I18n::Get(StringId::SystemPromptBuiltinNoSystem)) !=
                               std::wstring::npos,
                       "S4: the built-in panel is the core's exact no-system + user-instruction output");
            const std::wstring eff = Sp3aBigText(v2, sh::kIdPromptEffective);
            TEST_CHECK(eff == sh::SystemPromptEffectivePanelText(
                                  v2_cfg, nullptr, sh::SystemPromptScope::kLocal) &&
                           eff.find(I18n::Get(StringId::SystemPromptScopeCommon)) !=
                               std::wstring::npos,
                       "S4: the effective panel names the saved winner exactly as the core reports");
            // With the saved common Custom winning the local chain the panel
            // shows the RENDERED system text (never the no-system marker).
            TEST_CHECK(eff.find(L"공통") != std::wstring::npos ||
                           eff.find(I18n::Get(StringId::SystemPromptModeCustom)) !=
                               std::wstring::npos,
                       "S4: a winning custom system is shown as rendered text");
            {
                AppConfig v2_clean;
                const std::wstring eff_clean = sh::SystemPromptEffectivePanelText(
                    v2_clean, nullptr, sh::SystemPromptScope::kLocal);
                TEST_CHECK(eff_clean.find(I18n::Get(StringId::SystemPromptNoSystemShort)) !=
                               std::wstring::npos,
                           "S4: an all-inherit local chain reports the no-system truth");
            }
            TEST_CHECK(Sp3aText(v2, sh::kIdPromptBuiltin) ==
                           I18n::Get(StringId::SystemPromptModeBuiltinNoSystem),
                       "S4/G4: the Builtin caption is the no-system variant on Local");
            TEST_CHECK(Sp3aText(v2, sh::kIdPromptGoogleHint) ==
                           I18n::Get(StringId::SystemPromptGoogleNotApplicable),
                       "S4/U5: the Google non-applicability line is always visible");
            TEST_CHECK(Sp3aChildrenFit(v2),
                       "S4: every visible child fits the 470x552 DLU dialog at the "
                       "current DPI");
            TEST_CHECK(Sp3aSavePng(v2, L"docs/261205_0002_session_v01012-completion/"
                                       L"spv2-editor-ko-96.png"),
                       "S4: the Korean first-open editor rendered offscreen");
            TEST_CHECK(Sp3aText(v2, sh::kIdPromptDraftMarker).empty(),
                       "S4: the unsaved-draft marker is silent on a clean first open");
            {
                sh::CloseSystemPromptEditorForTest();
                AppConfig common_cfg;
                HWND common = sh::CreateSystemPromptEditorForTest(
                    common_cfg, sh::SystemPromptEditorActions{},
                    sh::SystemPromptScope::kCommon);
                TEST_CHECK(common != nullptr,
                           "S4 R1-03: Common first-open editor is created hidden");
                if (common) {
                    const std::wstring builtin = Sp3aBigText(common, sh::kIdPromptBuiltinPanel);
                    const std::wstring effective = Sp3aBigText(common, sh::kIdPromptEffective);
                    TEST_CHECK(builtin.find(I18n::Get(StringId::SystemPromptScopeOpenAi)) !=
                                   std::wstring::npos &&
                               builtin.find(I18n::Get(StringId::SystemPromptScopeLocal)) !=
                                   std::wstring::npos &&
                               effective.find(I18n::Get(StringId::SystemPromptScopeOpenAi)) !=
                                   std::wstring::npos &&
                               effective.find(I18n::Get(StringId::SystemPromptScopeLocal)) !=
                                   std::wstring::npos &&
                               effective.find(L"OpenAI:") != std::wstring::npos,
                           "S4 R1-03: Common first-open panels name both actual routes");
                    TEST_CHECK(builtin.find(sh::ToUtf16(BuildOpenAiSystemPrompt(
                                   common_cfg.type_source_language,
                                   common_cfg.type_target_language))) != std::wstring::npos &&
                               builtin.find(I18n::Get(StringId::SystemPromptBuiltinNoSystem)) !=
                                   std::wstring::npos,
                           "S4 R1-03: Common built-in panel contains OpenAI system and local no-system truth");
                }
                sh::CloseSystemPromptEditorForTest();
            }
            {
                sh::SystemPromptEditorActions model_actions;
                model_actions.openai_model_display = "https://provider.example / Active Profile";
                model_actions.user_gguf_model_display = "Custom-GGUF-Stem";
                HWND model_scope = sh::CreateSystemPromptEditorForTest(
                    v2_cfg, model_actions, sh::SystemPromptScope::kOpenAi);
                TEST_CHECK(model_scope && Sp3aText(model_scope, sh::kIdPromptModelLine) ==
                               L"https://provider.example / Active Profile",
                           "S6 R1-05: OpenAI scope shows active provider/profile, not the local stem");
                ::SendMessageW(::GetDlgItem(model_scope, sh::kIdPromptScope), CB_SETCURSEL, 3, 0);
                ::SendMessageW(model_scope, WM_COMMAND,
                    MAKEWPARAM(sh::kIdPromptScope, CBN_SELCHANGE),
                    reinterpret_cast<LPARAM>(::GetDlgItem(model_scope, sh::kIdPromptScope)));
                TEST_CHECK(Sp3aText(model_scope, sh::kIdPromptModelLine) == L"Custom-GGUF-Stem",
                           "S6 R1-05: User-GGUF scope shows its own model stem");
                ::SendMessageW(::GetDlgItem(model_scope, sh::kIdPromptScope), CB_SETCURSEL, 0, 0);
                ::SendMessageW(model_scope, WM_COMMAND,
                    MAKEWPARAM(sh::kIdPromptScope, CBN_SELCHANGE),
                    reinterpret_cast<LPARAM>(::GetDlgItem(model_scope, sh::kIdPromptScope)));
                TEST_CHECK(Sp3aText(model_scope, sh::kIdPromptModelLine).empty() &&
                               (::GetWindowLongW(::GetDlgItem(model_scope, sh::kIdPromptModelLine),
                                                 GWL_STYLE) & WS_VISIBLE) == 0,
                           "S6 R1-05: Common hides route-specific model lines");
                sh::CloseSystemPromptEditorForTest();
            }
            // Model line consumes the runtime field (identity unit feeds it).
            sh::CloseSystemPromptEditorForTest();
            v2 = sh::CreateSystemPromptEditorForTest(v2_cfg, v2_actions,
                                                     sh::SystemPromptScope::kLocal,
                                                     nullptr, "TEST-MODEL-STEM");
            TEST_CHECK(Sp3aText(v2, sh::kIdPromptModelLine) == L"TEST-MODEL-STEM" &&
                       (::GetWindowLongW(::GetDlgItem(v2, sh::kIdPromptModelLine),
                                         GWL_STYLE) & WS_VISIBLE) != 0,
                       "S6-prepare: the runtime model display is consumed verbatim when set");
            // 261205_0002 S6: the four identity outcomes on the real model line
            // - exact stems, the User GGUF actual stem, and the localized
            // unavailable label for Absent. Never a static family/menu label.
            sh::CloseSystemPromptEditorForTest();
            v2 = sh::CreateSystemPromptEditorForTest(v2_cfg, v2_actions,
                                                     sh::SystemPromptScope::kLocal,
                                                     nullptr, "Hy-MT3-1.8B-Q8_0");
            TEST_CHECK(Sp3aText(v2, sh::kIdPromptModelLine) == L"Hy-MT3-1.8B-Q8_0",
                       "S6: the model line shows exact Hy-MT3-1.8B-Q8_0");
            sh::CloseSystemPromptEditorForTest();
            v2 = sh::CreateSystemPromptEditorForTest(v2_cfg, v2_actions,
                                                     sh::SystemPromptScope::kLocal,
                                                     nullptr, "Hy-MT2-1.8B-Q8_0");
            TEST_CHECK(Sp3aText(v2, sh::kIdPromptModelLine) == L"Hy-MT2-1.8B-Q8_0",
                       "S6: the model line shows exact Hy-MT2-1.8B-Q8_0 for the legacy model");
            sh::CloseSystemPromptEditorForTest();
            v2 = sh::CreateSystemPromptEditorForTest(v2_cfg, v2_actions,
                                                     sh::SystemPromptScope::kUserGguf,
                                                     nullptr, "My-Custom-GGUF-Stem");
            TEST_CHECK(Sp3aText(v2, sh::kIdPromptModelLine) == L"My-Custom-GGUF-Stem",
                       "S6: the model line shows the User GGUF actual stem");
            sh::CloseSystemPromptEditorForTest();
            const std::wstring s6_unavailable =
                I18n::Get(StringId::LocalModelUnavailable);
            TEST_CHECK(!s6_unavailable.empty(),
                       "S6: the unavailable label is authored (non-empty)");
            v2 = sh::CreateSystemPromptEditorForTest(v2_cfg, v2_actions,
                                                     sh::SystemPromptScope::kLocal,
                                                     nullptr,
                                                     sh::ToUtf8(s6_unavailable));
            TEST_CHECK(Sp3aText(v2, sh::kIdPromptModelLine) == s6_unavailable &&
                           (::GetWindowLongW(::GetDlgItem(v2, sh::kIdPromptModelLine),
                                             GWL_STYLE) & WS_VISIBLE) != 0,
                       "S6: the Absent model line shows the localized unavailable label");
            TEST_CHECK(Sp3aText(v2, sh::kIdPromptModelLine) !=
                           I18n::Get(StringId::MenuEngineLocal) &&
                           Sp3aText(v2, sh::kIdPromptModelLine).find(L"Hy-MT 1.8B") ==
                               std::wstring::npos &&
                           Sp3aText(v2, sh::kIdPromptModelLine) != L"Hy-MT3-1.8B-Q8_0",
                       "S6: no static override - the line never falls back to the family "
                       "menu label and Absent never defaults to MT3");
            sh::CloseSystemPromptEditorForTest();
            v2 = sh::CreateSystemPromptEditorForTest(v2_cfg, v2_actions,
                                                     sh::SystemPromptScope::kOpenAi);
            TEST_CHECK(Sp3aText(v2, sh::kIdPromptModelLine).find(L"OpenAI") !=
                           std::wstring::npos &&
                       (::GetWindowLongW(::GetDlgItem(v2, sh::kIdPromptModelLine),
                                         GWL_STYLE) & WS_VISIBLE) != 0,
                       "S6 R1-05: OpenAI scope reports its provider instead of a local model");
            TEST_CHECK(Sp3aText(v2, sh::kIdPromptBuiltin) ==
                           I18n::Get(StringId::SystemPromptModeBuiltin),
                       "S4/G4: the Builtin caption stays the plain variant on OpenAI");
            // English capture needs an EN-seeded dialog (captions are fixed at
            // creation), then re-open under Korean for the behavioral section.
            sh::CloseSystemPromptEditorForTest();
            I18n::SetLocale(UiLocale::English);
            v2 = sh::CreateSystemPromptEditorForTest(v2_cfg, v2_actions,
                                                     sh::SystemPromptScope::kOpenAi);
            TEST_CHECK(v2 != nullptr && Sp3aChildrenFit(v2) &&
                           Sp3aSavePng(v2, L"docs/261205_0002_session_v01012-completion/"
                                           L"spv2-editor-en-96.png"),
                       "S4: the English first-open editor rendered offscreen");
            sh::CloseSystemPromptEditorForTest();
            I18n::SetLocale(UiLocale::Korean);
            v2 = sh::CreateSystemPromptEditorForTest(v2_cfg, v2_actions,
                                                     sh::SystemPromptScope::kOpenAi);
        }

        // Preset bank: empty load disabled, Save persists without touching the
        // scope, Load copies as a Custom draft that still needs Apply.
        if (v2) {
            TEST_CHECK(!::IsWindowEnabled(::GetDlgItem(v2, sh::kIdPromptPresetLoad1)),
                       "S7: Load is disabled on an empty preset slot");
            ::SendMessageW(v2, WM_COMMAND, MAKEWPARAM(sh::kIdPromptCustom, BN_CLICKED), 0);
            ::SendMessageW(::GetDlgItem(v2, sh::kIdPromptEdit), WM_SETTEXT, 0,
                           reinterpret_cast<LPARAM>(L"프리셋 본문 {target}"));
            TEST_CHECK(!Sp3aText(v2, sh::kIdPromptDraftMarker).empty(),
                       "S4: the unsaved-draft marker shows once the draft differs");
            const SystemPromptScopeState before_save = v2_cfg.openai_prompt;
            ::SendMessageW(v2, WM_COMMAND,
                           MAKEWPARAM(sh::kIdPromptPresetSave1, BN_CLICKED), 0);
            TEST_CHECK(v2_saves == 1 && v2_cfg.openai_prompt.mode == before_save.mode &&
                           v2_cfg.system_prompt_presets[0].text == "프리셋 본문 {target}" &&
                           v2_cfg.system_prompt_presets[0].name.find('1') != std::string::npos &&
                           Sp3aText(v2, sh::kIdPromptStatus) ==
                               v2_token(StringId::SystemPromptPresetSaved, L"{n}", L"1"),
                       "S7: Save-current persists the bank slot and never changes the active scope");
            TEST_CHECK(::IsWindowEnabled(::GetDlgItem(v2, sh::kIdPromptPresetLoad1)),
                       "S7: Load enables once the slot has text");
            TEST_CHECK(Sp3aSavePng(v2, L"docs/261205_0002_session_v01012-completion/"
                                       L"spv2-presets-ko-96.png"),
                       "S7: the populated preset bank rendered offscreen");
            // Provenance (pure helper on an explicit draft + the live control).
            {
                sh::SystemPromptEditorDraft prov;
                prov.scope[1] = sh::SystemPromptStateFromUiText(
                    v2_cfg.system_prompt_presets[0].text, SystemPromptMode::Custom);
                TEST_CHECK(sh::SystemPromptPresetProvenanceText(
                               v2_cfg, prov, sh::SystemPromptScope::kOpenAi) ==
                               v2_token(StringId::SystemPromptPresetLoadedFrom, L"{n}", L"1"),
                           "S7: an exact byte copy reports Loaded from preset 1");
                prov.scope[1] = sh::SystemPromptStateFromUiText(
                    "edited", SystemPromptMode::Custom);
                TEST_CHECK(sh::SystemPromptPresetProvenanceText(
                               v2_cfg, prov, sh::SystemPromptScope::kOpenAi, 0) ==
                               v2_token(StringId::SystemPromptPresetModifiedFrom, L"{n}", L"1"),
                           "S7: a drifted draft reports Modified from preset 1");
                TEST_CHECK(sh::SystemPromptPresetProvenanceText(
                               v2_cfg, prov, sh::SystemPromptScope::kOpenAi) ==
                               I18n::Get(StringId::SystemPromptPresetProvenanceNone),
                           "S7: without a load origin a drifted draft reports no preset");
                v2_cfg.system_prompt_presets[0].text = "edited";
                v2_cfg.system_prompt_presets[1].text = "edited";
                v2_cfg.system_prompt_presets[1].occupied = true;
                TEST_CHECK(sh::SystemPromptPresetProvenanceText(
                               v2_cfg, prov, sh::SystemPromptScope::kOpenAi, 1) ==
                               v2_token(StringId::SystemPromptPresetLoadedFrom, L"{n}", L"2"),
                           "S7 R1-17: remembered Load origin wins over an earlier identical slot");
                TEST_CHECK(sh::SystemPromptPresetProvenanceText(
                               v2_cfg, prov, sh::SystemPromptScope::kOpenAi) ==
                               v2_token(StringId::SystemPromptPresetLoadedFrom, L"{n}", L"1"),
                           "S7 R1-17: text-match fallback uses the first identical slot");
                v2_cfg.system_prompt_presets[0].text = "프리셋 본문 {target}";
                v2_cfg.system_prompt_presets[1] = {};
            }
            ::SendMessageW(v2, WM_COMMAND,
                           MAKEWPARAM(sh::kIdPromptPresetLoad1, BN_CLICKED), 0);
            TEST_CHECK(v2_cfg.openai_prompt.mode == before_save.mode &&
                           Sp3aBigText(v2, sh::kIdPromptEdit) == L"프리셋 본문 {target}" &&
                           ::IsDlgButtonChecked(v2, sh::kIdPromptCustom) == BST_CHECKED &&
                           Sp3aText(v2, sh::kIdPromptPresetProvenance) ==
                               v2_token(StringId::SystemPromptPresetLoadedFrom, L"{n}", L"1"),
                       "S7: Load copies the slot text as a Custom draft requiring Apply");
            // Apply the loaded draft, then rewrite slot 1 from ANOTHER scope:
            // the already-applied scope text must never move (copy-in).
            ::SendMessageW(v2, WM_COMMAND, MAKEWPARAM(sh::kIdPromptApply, BN_CLICKED), 0);
            TEST_CHECK(v2_cfg.openai_prompt.text == "프리셋 본문 {target}",
                       "S7: Apply is what persists a loaded preset draft");
            ::SendMessageW(::GetDlgItem(v2, sh::kIdPromptScope), CB_SETCURSEL, 2, 0);
            ::SendMessageW(v2, WM_COMMAND, MAKEWPARAM(sh::kIdPromptScope, CBN_SELCHANGE),
                           reinterpret_cast<LPARAM>(
                               ::GetDlgItem(v2, sh::kIdPromptScope)));
            ::SendMessageW(v2, WM_COMMAND, MAKEWPARAM(sh::kIdPromptCustom, BN_CLICKED), 0);
            ::SendMessageW(::GetDlgItem(v2, sh::kIdPromptEdit), WM_SETTEXT, 0,
                           reinterpret_cast<LPARAM>(L"두 번째 내용"));
            ::SendMessageW(v2, WM_COMMAND,
                           MAKEWPARAM(sh::kIdPromptPresetSave1, BN_CLICKED), 0);
            TEST_CHECK(v2_cfg.system_prompt_presets[0].text == "두 번째 내용" &&
                           v2_cfg.openai_prompt.text == "프리셋 본문 {target}",
                       "S7: a later bank edit never mutates a scope that loaded earlier");
            // Overwrite declined leaves the slot alone.
            v2_confirm = false;
            ::SendMessageW(::GetDlgItem(v2, sh::kIdPromptEdit), WM_SETTEXT, 0,
                           reinterpret_cast<LPARAM>(L"거부된 덮어쓰기"));
            ::SendMessageW(v2, WM_COMMAND,
                           MAKEWPARAM(sh::kIdPromptPresetSave1, BN_CLICKED), 0);
            TEST_CHECK(v2_cfg.system_prompt_presets[0].text == "두 번째 내용",
                       "S7: a declined overwrite confirm leaves the slot untouched");
            v2_confirm = true;
            // Save failure rolls the bank back honestly.
            v2_save_ok = false;
            ::SendMessageW(v2, WM_COMMAND,
                           MAKEWPARAM(sh::kIdPromptPresetSave2, BN_CLICKED), 0);
            TEST_CHECK(v2_cfg.system_prompt_presets[1].text.empty() &&
                           Sp3aText(v2, sh::kIdPromptStatus) ==
                               v2_token(StringId::SystemPromptPresetSaveFailed, L"{n}", L"2"),
                       "S7: a failed preset save rolls the slot back and says so");
            TEST_CHECK(v2_cfg.system_prompt_presets_set,
                       "S7 R1-16: rollback preserves an already-touched bank");
            TEST_CHECK(v2_cfg.ToJsonString().find("system_prompt_presets") !=
                           std::string::npos &&
                       !v2_cfg.system_prompt_presets[1].occupied,
                       "S7 R1-16: touched-bank rollback does not erase the bank key");
            v2_save_ok = true;
            // Clear empties the slot and disables Load again.
            ::SendMessageW(v2, WM_COMMAND,
                           MAKEWPARAM(sh::kIdPromptPresetClear1, BN_CLICKED), 0);
            TEST_CHECK(v2_cfg.system_prompt_presets[0].text.empty() &&
                           v2_cfg.system_prompt_presets[0].name.empty() &&
                           !::IsWindowEnabled(::GetDlgItem(v2, sh::kIdPromptPresetLoad1)) &&
                           Sp3aText(v2, sh::kIdPromptStatus) ==
                               v2_token(StringId::SystemPromptPresetCleared, L"{n}", L"1"),
                       "S7: Clear empties the slot and disables empty Load");
            // U6: an explicit Custom+"" commits as Empty with the fold notice.
            ::SendMessageW(::GetDlgItem(v2, sh::kIdPromptEdit), WM_SETTEXT, 0,
                           reinterpret_cast<LPARAM>(L""));
            ::SendMessageW(v2, WM_COMMAND, MAKEWPARAM(sh::kIdPromptApply, BN_CLICKED), 0);
            TEST_CHECK(v2_cfg.local_prompt.mode == SystemPromptMode::Empty &&
                           Sp3aText(v2, sh::kIdPromptStatus) ==
                               I18n::Get(StringId::SystemPromptFoldedEmpty),
                       "S4/U6: folding Custom+\"\" to Empty is announced on apply");
            TEST_CHECK(Sp3aText(v2, sh::kIdPromptDraftMarker).empty(),
                       "S4: the unsaved-draft marker clears after a successful apply");
        }
        sh::CloseSystemPromptEditorForTest();

        // 261205_0002 fix round 1 (R1-02): malformed CONTAINER repair through
        // the existing dialog buttons. No new UI: Save-current or Clear on an
        // explicit slot must unlock the real SaveToFile gate and retain the
        // other valid slots. A failed persist rolls back and stays blocked.
        {
            const std::string malformed =
                "{\"system_prompt_presets\":[{\"name\":\"1\",\"text\":\"a\"},"
                "{\"name\":\"2\",\"text\":\"b\"},{\"name\":\"3\",\"text\":\"c\"},"
                "{\"name\":\"4\",\"text\":\"d\"}]}";
            AppConfig malformed_cfg;
            TEST_CHECK(malformed_cfg.FromJsonString(malformed) &&
                           malformed_cfg.HasInvalidSystemPromptPresets(),
                       "S7 R1-02: the editor fixture has a malformed preset container");
            const auto malformed_file = std::filesystem::current_path() /
                "build_sp1_config_docs" /
                ("preset-container-ui-" + std::to_string(::GetCurrentProcessId()) + ".json");
            std::filesystem::create_directories(malformed_file.parent_path());
            {
                std::ofstream out(malformed_file, std::ios::binary | std::ios::trunc);
                out << malformed;
            }
            TEST_CHECK(!malformed_cfg.SaveToFile(malformed_file),
                       "S7 R1-02: the malformed container initially refuses SaveToFile");
            std::ifstream before_in(malformed_file, std::ios::binary);
            const std::string before_bytes((std::istreambuf_iterator<char>(before_in)),
                                           std::istreambuf_iterator<char>());
            TEST_CHECK(before_bytes == malformed,
                       "S7 R1-02: the refused save preserves the malformed source bytes");
            before_in.close();
            v2_saves = 0;
            v2_confirm = true;
            v2_actions.save_config = [&](AppConfig& cfg) {
                ++v2_saves;
                return v2_save_ok && cfg.SaveToFile(malformed_file);
            };
            HWND repair = sh::CreateSystemPromptEditorForTest(
                malformed_cfg, v2_actions, sh::SystemPromptScope::kLocal);
            TEST_CHECK(repair != nullptr && Sp3aText(repair, sh::kIdPromptStatus) ==
                           I18n::Get(StringId::SystemPromptInvalidHint),
                       "S7 R1-02: the malformed container is visible on the real hidden editor");
            if (repair) {
                TEST_CHECK(Sp3aChildrenFit(repair) &&
                               Sp3aSavePng(repair, L"docs/261205_0002_session_v01012-completion/"
                                                   L"sp-r1-02-malformed-container-ko.png"),
                           "S7 R1-02: the malformed preset bank rendered offscreen within the dialog");
                const WORD clear_ids[] = {
                    sh::kIdPromptPresetClear1, sh::kIdPromptPresetClear2,
                    sh::kIdPromptPresetClear3};
                const WORD save_ids[] = {
                    sh::kIdPromptPresetSave1, sh::kIdPromptPresetSave2,
                    sh::kIdPromptPresetSave3};
                bool actions_visible = true;
                bool actions_named = true;
                for (int slot = 0; slot < static_cast<int>(kSystemPromptPresetSlots); ++slot) {
                    actions_visible = actions_visible &&
                        (::GetWindowLongW(::GetDlgItem(repair, clear_ids[slot]),
                                          GWL_STYLE) & WS_VISIBLE) != 0 &&
                        ::IsWindowEnabled(::GetDlgItem(repair, clear_ids[slot])) &&
                        (::GetWindowLongW(::GetDlgItem(repair, save_ids[slot]),
                                          GWL_STYLE) & WS_VISIBLE) != 0 &&
                        ::IsWindowEnabled(::GetDlgItem(repair, save_ids[slot]));
                    actions_named = actions_named &&
                        Sp3aText(repair, clear_ids[slot]) ==
                            v2_token(StringId::SystemPromptPresetClear, L"{n}",
                                     std::to_wstring(slot + 1)) &&
                        Sp3aText(repair, save_ids[slot]) ==
                            v2_token(StringId::SystemPromptPresetSave, L"{n}",
                                     std::to_wstring(slot + 1));
                }
                TEST_CHECK(actions_visible,
                           "S7 R1-02: existing slot Save and Clear actions stay visible and enabled for repair");
                TEST_CHECK(actions_named && !I18n::Get(StringId::SystemPromptPresetClear).empty(),
                           "S7 R1-02: the repair actions are explicitly named Clear {n} and Save {n}");
                ::SendMessageW(repair, WM_COMMAND,
                               MAKEWPARAM(sh::kIdPromptCustom, BN_CLICKED), 0);
                ::SendMessageW(::GetDlgItem(repair, sh::kIdPromptEdit), WM_SETTEXT, 0,
                               reinterpret_cast<LPARAM>(L"b2"));
                v2_save_ok = false;
                ::SendMessageW(repair, WM_COMMAND,
                               MAKEWPARAM(sh::kIdPromptPresetSave2, BN_CLICKED), 0);
                // 261205_0002 fix round 2 (R2-03): the pin is extended — a
                // failed write must roll the slot back AND keep the
                // malformed-container gate closed (SaveToFile refuses and the
                // source bytes stay byte-identical).
                const bool gate_stays_closed =
                    malformed_cfg.system_prompt_presets_invalid &&
                    malformed_cfg.HasInvalidSystemPromptPresets() &&
                    !malformed_cfg.SaveToFile(malformed_file);
                std::ifstream fail_in(malformed_file, std::ios::binary);
                const std::string fail_bytes((std::istreambuf_iterator<char>(fail_in)),
                                             std::istreambuf_iterator<char>());
                fail_in.close();
                TEST_CHECK(v2_saves == 1 &&
                               malformed_cfg.system_prompt_presets[1].text == "b" &&
                               gate_stays_closed &&
                               fail_bytes == malformed &&
                               Sp3aText(repair, sh::kIdPromptStatus) ==
                                   v2_token(StringId::SystemPromptPresetSaveFailed,
                                            L"{n}", L"2"),
                           "S7 R1-02/R2-03: a failed save rolls the slot back AND keeps the "
                           "container gate and source bytes closed");
                v2_save_ok = true;
                ::SendMessageW(repair, WM_COMMAND,
                               MAKEWPARAM(sh::kIdPromptPresetSave2, BN_CLICKED), 0);
                TEST_CHECK(v2_saves == 2 && !malformed_cfg.HasInvalidSystemPromptPresets() &&
                               malformed_cfg.system_prompt_presets[0].text == "a" &&
                               malformed_cfg.system_prompt_presets[1].text == "b2" &&
                               malformed_cfg.system_prompt_presets[2].text == "c" &&
                               Sp3aText(repair, sh::kIdPromptStatus) ==
                                   v2_token(StringId::SystemPromptPresetSaved, L"{n}", L"2"),
                           "S7 R1-02: the real dialog Save-current repairs the container, preserves valid slots, and saves");
                std::ifstream after_in(malformed_file, std::ios::binary);
                const std::string after_bytes((std::istreambuf_iterator<char>(after_in)),
                                              std::istreambuf_iterator<char>());
                TEST_CHECK(after_bytes == malformed_cfg.ToJsonString() &&
                               after_bytes.find("\"name\": \"1\", \"text\": \"a\"") !=
                                   std::string::npos &&
                               after_bytes.find("\"name\": \"3\", \"text\": \"c\"") !=
                                   std::string::npos &&
                               after_bytes.find("\"name\": \"4\"") == std::string::npos,
                           "S7 R1-02: the repaired file contains the three retained slots, not the lost fourth entry");
                after_in.close();

                malformed_cfg.FromJsonString(malformed);
                ::SendMessageW(repair, WM_COMMAND,
                               MAKEWPARAM(sh::kIdPromptPresetClear1, BN_CLICKED), 0);
                TEST_CHECK(v2_saves == 3 && !malformed_cfg.HasInvalidSystemPromptPresets() &&
                               !malformed_cfg.system_prompt_presets[0].occupied &&
                               malformed_cfg.system_prompt_presets[1].text == "b" &&
                               malformed_cfg.system_prompt_presets[2].text == "c" &&
                               Sp3aText(repair, sh::kIdPromptStatus) ==
                                   v2_token(StringId::SystemPromptPresetCleared, L"{n}", L"1"),
                           "S7 R1-02: the real dialog Clear repairs the container without deleting other valid slots");
                TEST_CHECK(Sp3aSavePng(repair, L"docs/261205_0002_session_v01012-completion/"
                                           L"sp-r1-02-repaired-clear-ko.png"),
                           "S7 R1-02: the repaired Clear result rendered offscreen");
            }
            sh::CloseSystemPromptEditorForTest();
        }

        {
            AppConfig precedence_cfg;
            sh::SystemPromptEditorDraft precedence_draft;
            precedence_draft.scope[0] = sh::SystemPromptStateFromUiText(
                std::string(4001, 'x'), SystemPromptMode::Custom);
            precedence_cfg.SetCommonSystemPrompt(precedence_draft.scope[0]);
            HWND precedence = sh::CreateSystemPromptEditorForTest(
                precedence_cfg, sh::SystemPromptEditorActions{},
                sh::SystemPromptScope::kCommon);
            TEST_CHECK(precedence && Sp3aText(precedence, sh::kIdPromptStatus) ==
                           I18n::Get(StringId::SystemPromptLoadTruncated),
                       "S4 R1-09: over-cap-loaded outranks a newly typed too-long draft");
            precedence_cfg.system_prompt_presets_invalid = true;
            ::SendMessageW(::GetDlgItem(precedence, sh::kIdPromptEdit), EM_SETLIMITTEXT,
                           4002, 0);
            std::wstring bank_invalid_text(4001, L'y');
            ::SendMessageW(::GetDlgItem(precedence, sh::kIdPromptEdit), WM_SETTEXT, 0,
                           reinterpret_cast<LPARAM>(bank_invalid_text.c_str()));
            ::SendMessageW(precedence, WM_COMMAND,
                           MAKEWPARAM(sh::kIdPromptCustom, BN_CLICKED), 0);
            TEST_CHECK(Sp3aText(precedence, sh::kIdPromptStatus) ==
                           I18n::Get(StringId::SystemPromptInvalidHint),
                       "S4 R1-09: bank-invalid outranks every lower status reason");
            sh::CloseSystemPromptEditorForTest();
            AppConfig invalid_cfg;
            invalid_cfg.FromJsonString(
                "{\"system_prompt_override\":\"\",\"system_prompt\":\"broken\"}");
            sh::SystemPromptScopeState invalid_over;
            invalid_over.mode = SystemPromptMode::Custom;
            invalid_over.touched = true;
            invalid_over.text = std::string(4001, 'x');
            invalid_cfg.SetLocalSystemPrompt(invalid_over);
            HWND invalid_scope = sh::CreateSystemPromptEditorForTest(
                invalid_cfg, sh::SystemPromptEditorActions{},
                sh::SystemPromptScope::kCommon);
            TEST_CHECK(invalid_scope && Sp3aText(invalid_scope, sh::kIdPromptStatus) ==
                           I18n::Get(StringId::SystemPromptInvalidHint),
                       "S4 R1-09: scope-invalid outranks over-cap-loaded");
            sh::CloseSystemPromptEditorForTest();
            AppConfig too_long_cfg;
            HWND too_long = sh::CreateSystemPromptEditorForTest(
                too_long_cfg, sh::SystemPromptEditorActions{},
                sh::SystemPromptScope::kCommon);
            ::SendMessageW(too_long, WM_COMMAND,
                           MAKEWPARAM(sh::kIdPromptCustom, BN_CLICKED), 0);
            ::SendMessageW(::GetDlgItem(too_long, sh::kIdPromptEdit), EM_SETLIMITTEXT,
                           4002, 0);
            std::wstring too_long_text(4001, L'x');
            ::SendMessageW(::GetDlgItem(too_long, sh::kIdPromptEdit), WM_SETTEXT, 0,
                           reinterpret_cast<LPARAM>(too_long_text.c_str()));
            ::SendMessageW(too_long, WM_COMMAND,
                           MAKEWPARAM(sh::kIdPromptCustom, BN_CLICKED), 0);
            TEST_CHECK(Sp3aText(too_long, sh::kIdPromptStatus) ==
                           I18n::Get(StringId::SystemPromptTooLong),
                       "S4 R1-09: too-long is the final fallback status reason");
            sh::CloseSystemPromptEditorForTest();
        }

        {
            AppConfig first_save_cfg;
            int first_saves = 0;
            sh::SystemPromptEditorActions first_actions;
            first_actions.save_config = [&](AppConfig&) { ++first_saves; return false; };
            HWND first_save = sh::CreateSystemPromptEditorForTest(
                first_save_cfg, first_actions, sh::SystemPromptScope::kCommon);
            if (first_save) {
                TEST_CHECK(!first_save_cfg.system_prompt_presets_set,
                           "S7 R1-16: the rollback fixture starts with an absent untouched bank");
                const std::string first_save_baseline = first_save_cfg.ToJsonString();
                ::SendMessageW(first_save, WM_COMMAND,
                               MAKEWPARAM(sh::kIdPromptCustom, BN_CLICKED), 0);
                ::SendMessageW(::GetDlgItem(first_save, sh::kIdPromptEdit), WM_SETTEXT, 0,
                               reinterpret_cast<LPARAM>(L"first save"));
                ::SendMessageW(first_save, WM_COMMAND,
                               MAKEWPARAM(sh::kIdPromptPresetSave1, BN_CLICKED), 0);
                TEST_CHECK(first_saves == 1 &&
                               !first_save_cfg.system_prompt_presets_set &&
                               first_save_cfg.ToJsonString().find("system_prompt_presets") ==
                                   std::string::npos &&
                               !first_save_cfg.system_prompt_presets[0].occupied,
                           "S7 R1-16: failed first save restores originally-absent untouched bank");
                // 261205_0002 fix round 2 (R2-01): absent byte identity — the
                // rolled-back document is byte-identical to the pre-attempt
                // baseline, and the next unrelated save emits no preset key.
                TEST_CHECK(first_save_cfg.ToJsonString() == first_save_baseline,
                           "S7 R2-01: the rolled-back hub document is byte-identical to baseline");
                SystemPromptScopeState unrelated_scope;
                unrelated_scope.mode = SystemPromptMode::Custom;
                unrelated_scope.text = "unrelated {source}";
                unrelated_scope.touched = true;
                first_save_cfg.SetCommonSystemPrompt(unrelated_scope);
                const auto unrelated_file = std::filesystem::current_path() /
                    "build_sp1_config_docs" /
                    ("preset-hub-unrelated-" + std::to_string(::GetCurrentProcessId()) + ".json");
                std::filesystem::create_directories(unrelated_file.parent_path());
                TEST_CHECK(first_save_cfg.SaveToFile(unrelated_file),
                           "S7 R2-01: the next unrelated save succeeds");
                std::ifstream unrelated_in(unrelated_file, std::ios::binary);
                const std::string unrelated_bytes((std::istreambuf_iterator<char>(unrelated_in)),
                                                  std::istreambuf_iterator<char>());
                unrelated_in.close();
                TEST_CHECK(unrelated_bytes.find("system_prompt_presets") == std::string::npos,
                           "S7 R2-01: the unrelated save emits no preset key on the hub surface");
            }
            sh::CloseSystemPromptEditorForTest();
        }
        {
            AppConfig entry_bad;
            const std::string entry_json =
                "{\"system_prompt_presets\":[{\"name\":\"a\"},"
                "{\"name\":\"2\",\"text\":\"b\"},{\"name\":\"3\",\"text\":\"c\"}]}";
            TEST_CHECK(entry_bad.FromJsonString(entry_json) &&
                           !entry_bad.system_prompt_presets_invalid &&
                           entry_bad.system_prompt_presets[0].invalid,
                       "S7 R3-01: the hub entry-damage fixture starts container-clean");
            int entry_saves = 0;
            sh::SystemPromptEditorActions entry_actions;
            entry_actions.confirm_overwrite = [](int) { return true; };
            entry_actions.save_config = [&](AppConfig&) { ++entry_saves; return false; };
            HWND entry_dlg = sh::CreateSystemPromptEditorForTest(
                entry_bad, entry_actions, sh::SystemPromptScope::kCommon);
            TEST_CHECK(entry_dlg != nullptr,
                       "S7 R3-01: the hub opens on the entry-damage fixture");
            if (entry_dlg != nullptr) {
                ::SendMessageW(entry_dlg, WM_COMMAND,
                               MAKEWPARAM(sh::kIdPromptPresetSave2, BN_CLICKED), 0);
                TEST_CHECK(entry_saves == 1 &&
                               !entry_bad.system_prompt_presets_invalid &&
                               entry_bad.system_prompt_presets[0].invalid &&
                               entry_bad.system_prompt_presets[1].text == "b" &&
                               entry_bad.HasInvalidSystemPromptPresets() &&
                               Sp3aText(entry_dlg, sh::kIdPromptStatus) ==
                                   v2_token(StringId::SystemPromptPresetSaveFailed,
                                            L"{n}", L"2"),
                           "S7 R3-01: failed hub Save restores bytes without inventing container damage");
                ::SendMessageW(entry_dlg, WM_COMMAND,
                               MAKEWPARAM(sh::kIdPromptPresetClear2, BN_CLICKED), 0);
                TEST_CHECK(entry_saves == 2 &&
                               !entry_bad.system_prompt_presets_invalid &&
                               entry_bad.system_prompt_presets[1].occupied &&
                               entry_bad.system_prompt_presets[1].text == "b" &&
                               entry_bad.HasInvalidSystemPromptPresets(),
                           "S7 R3-01: failed hub Clear restores the exact container-clean snapshot");
            }
            sh::CloseSystemPromptEditorForTest();
        }
        // G3: the Advanced-tab status line is populated from the saved state.
        {
            HubActions v2_hub_actions;
            v2_hub_actions.save_config = [](AppConfig&) { return true; };
            SetHubActions(v2_hub_actions);
            HWND v2_hub = CreateSettingsHubForTest(v2_cfg);
            TEST_CHECK(v2_hub != nullptr, "S4/G3: the hub is created hidden");
            if (v2_hub) {
                TEST_CHECK(Sp3aBigText(v2_hub, sh::settings_hub::kIdSystemPromptStatus) ==
                               sh::SystemPromptSavedStatusLine(v2_cfg) &&
                           !Sp3aBigText(v2_hub, sh::settings_hub::kIdSystemPromptStatus)
                               .empty(),
                           "S4/G3: the Advanced status line carries the saved summary");
                const std::wstring before_apply =
                    Sp3aBigText(v2_hub, sh::settings_hub::kIdSystemPromptStatus);
                sh::OpenSystemPromptEditorForTest(v2_hub);
                HWND editor = sh::CreateSystemPromptEditorForTest(
                    v2_cfg, sh::SystemPromptEditorActions{},
                    sh::SystemPromptScope::kCommon);
                if (editor) {
                    ::SendMessageW(::GetDlgItem(editor, sh::kIdPromptScope), CB_SETCURSEL, 1, 0);
                    ::SendMessageW(editor, WM_COMMAND,
                        MAKEWPARAM(sh::kIdPromptScope, CBN_SELCHANGE),
                        reinterpret_cast<LPARAM>(::GetDlgItem(editor, sh::kIdPromptScope)));
                    ::SendMessageW(editor, WM_COMMAND,
                                   MAKEWPARAM(sh::kIdPromptCustom, BN_CLICKED), 0);
                    ::SendMessageW(::GetDlgItem(editor, sh::kIdPromptEdit), WM_SETTEXT, 0,
                                   reinterpret_cast<LPARAM>(L"hub refresh status"));
                    ::SendMessageW(::GetDlgItem(editor, sh::kIdPromptScope), CB_SETCURSEL, 2, 0);
                    ::SendMessageW(editor, WM_COMMAND,
                        MAKEWPARAM(sh::kIdPromptScope, CBN_SELCHANGE),
                        reinterpret_cast<LPARAM>(::GetDlgItem(editor, sh::kIdPromptScope)));
                    ::SendMessageW(editor, WM_COMMAND,
                                   MAKEWPARAM(sh::kIdPromptCustom, BN_CLICKED), 0);
                    ::SendMessageW(::GetDlgItem(editor, sh::kIdPromptEdit), WM_SETTEXT, 0,
                                   reinterpret_cast<LPARAM>(L"hub local status"));
                    ::SendMessageW(editor, WM_COMMAND,
                                   MAKEWPARAM(sh::kIdPromptApply, BN_CLICKED), 0);
                    const std::wstring after_apply =
                        Sp3aBigText(v2_hub, sh::settings_hub::kIdSystemPromptStatus);
                    TEST_CHECK(v2_cfg.openai_prompt.text == "hub refresh status" &&
                                   v2_cfg.local_prompt.text == "hub local status" &&
                                   after_apply ==
                                       sh::SystemPromptSavedStatusLine(v2_cfg) &&
                                   after_apply != before_apply,
                               "S4 R1-06: successful prompt Apply refreshes the hub Advanced status line");
                }
                sh::CloseSystemPromptEditorForTest();
                ::DestroyWindow(v2_hub);
            }
            SetHubActions(saved_actions);
        }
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
