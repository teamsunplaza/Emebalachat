// 270101 Wave-1 remediation (unit U7): the settings-hub / OpenAI-settings
// defect pins.
//
// Every check is either a REAL hidden-dialog behavior (the repo's preferred
// evidence) or a source pin over the exact seam for contracts that need a live
// desktop to observe (paint framing, the tab strip's mouse routing). The file
// is self-contained: it defines its own local helpers instead of borrowing the
// prompt-ui suite's internal-linkage ones, so its include position inside
// run_tests.cpp does not matter.

#include "../src/ui/settings_hub_chrome.hpp" // 270101 W1R-FLICKER: motion-state seam
#include "../src/ui/settings_hub_window.hpp"

namespace ui_270101 {

namespace sh = emebalachat;
namespace hc = emebalachat::ui::hubchrome;

std::string U270101ReadSrc(const wchar_t* relative) {
    const std::filesystem::path path = ResolveRepoFile(relative);
    if (path.empty()) return {};
    std::ifstream in(path, std::ios::binary);
    return std::string((std::istreambuf_iterator<char>(in)),
                       std::istreambuf_iterator<char>());
}

std::wstring U270101Text(HWND dlg, int id) {
    HWND ctrl = ::GetDlgItem(dlg, id);
    if (ctrl == nullptr) return {};
    const int length = ::GetWindowTextLengthW(ctrl);
    std::wstring text(static_cast<std::size_t>((std::max)(0, length)) + 1, L'\0');
    if (length <= 0) return {};
    const int copied = ::GetWindowTextW(ctrl, text.data(), length + 1);
    text.resize(static_cast<std::size_t>((std::max)(0, copied)));
    return text;
}

// The hub editor's hidden mode combo is the production selector.
void U270101SelectMode(HWND dlg, int index) {
    HWND combo = ::GetDlgItem(dlg, sh::kIdPromptModeCombo);
    if (combo == nullptr) return;
    ::SendMessageW(combo, CB_SETCURSEL, static_cast<WPARAM>(index), 0);
    ::SendMessageW(dlg, WM_COMMAND,
                   MAKEWPARAM(sh::kIdPromptModeCombo, CBN_SELCHANGE),
                   reinterpret_cast<LPARAM>(combo));
}

void U270101SwitchFamily(HWND dlg) {
    ::SendMessageW(dlg, WM_COMMAND, MAKEWPARAM(sh::kIdPromptFamily, BN_CLICKED), 0);
}

// Scope picks ride the production combo in both families.
void U270101SelectScope(HWND dlg, int index) {
    HWND combo = ::GetDlgItem(dlg, sh::kIdPromptScope);
    if (combo == nullptr) return;
    ::SendMessageW(combo, CB_SETCURSEL, static_cast<WPARAM>(index), 0);
    ::SendMessageW(dlg, WM_COMMAND,
                   MAKEWPARAM(sh::kIdPromptScope, CBN_SELCHANGE),
                   reinterpret_cast<LPARAM>(combo));
}

void U270101SetEdit(HWND dlg, const std::wstring& text) {
    HWND edit = ::GetDlgItem(dlg, sh::kIdPromptEdit);
    if (edit == nullptr) return;
    ::SendMessageW(edit, WM_SETTEXT, 0, reinterpret_cast<LPARAM>(text.c_str()));
}

void U270101Apply(HWND dlg) {
    ::SendMessageW(dlg, WM_COMMAND, MAKEWPARAM(sh::kIdPromptApply, BN_CLICKED), 0);
}

// ---- 270101 W1R-P0: [확인] must never drop a staged profile prompt ---------
void Test270101OpenAiOkCommitsPromptForm() {
    std::cout << "\n=== 270101 W1R: OpenAI settings IDOK prompt commit ===" << std::endl;
    const std::string src = U270101ReadSrc(L"src\\ui\\openai_settings_window.cpp");
    if (src.empty()) {
        std::cout << "[SKIP] 270101: openai_settings_window.cpp not resolvable."
                  << std::endl;
        return;
    }
    // The [프로필 저장] upsert call lives AFTER the IDOK arm in the file, so
    // searching forward from `case IDOK:` finds the IDOK-path commit only.
    const std::size_t idok = src.find("case IDOK: {");
    const std::size_t commit =
        idok == std::string::npos
            ? std::string::npos
            : src.find("ApplySystemPromptFormToProfile(", idok);
    const std::size_t cfg_move =
        idok == std::string::npos ? std::string::npos
                                  : src.find("*st->cfg = std::move(out);", idok);
    TEST_CHECK(idok != std::string::npos && commit != std::string::npos &&
                   cfg_move != std::string::npos && commit < cfg_move,
               "270101 W1R-P0: [확인] commits st->prompt_form into the matched "
               "profile before it hands the config block out (no prompt edit is "
               "lost without [프로필 저장])");
    TEST_CHECK(src.find("const std::size_t prompt_index =\n"
                        "                    PlanOpenAiProfileUpsert(st->profiles, out);") !=
                   std::string::npos,
               "270101 W1R-P0: the IDOK commit addresses the SAME upsert identity "
               "as [프로필 저장] instead of guessing an index");
    TEST_CHECK(src.find("if (stored.mode != st->prompt_form.mode ||") !=
                   std::string::npos,
               "270101 W1R-P0: an untouched form writes nothing (the absent-key "
               "byte contract survives IDOK)");

    // ---- 270101 W1R-SEC13: the secret scrub wipes the whole allocation ----
    TEST_CHECK(src.find("SecureZeroMemory(key.data(), key.size())") ==
                   std::string::npos &&
                   src.find("SecureZeroMemory(key_edit.data(), key_edit.size())") ==
                       std::string::npos,
               "270101 W1R-SEC13: no secret scrub is limited to [0, size())");
    TEST_CHECK(src.find("void ScrubString(std::basic_string<CharT>& s) {") !=
                       std::string::npos &&
                   src.find("::SecureZeroMemory(s.data(), s.capacity() * sizeof(CharT));") !=
                       std::string::npos,
               "270101 W1R-SEC13: ScrubString wipes capacity() * sizeof(CharT)");

    // ---- 270101 W1R-FLICKER: the dialog clips its children -----------------
    TEST_CHECK(src.find("WS_VISIBLE | DS_CENTER | DS_SETFOREGROUND | WS_CLIPCHILDREN") !=
                   std::string::npos,
               "270101 W1R-FLICKER: TemplateBuilder::Begin emits WS_CLIPCHILDREN");
}

// ---- 270101 W1R-EXPLAIN2 / W1R-ASYM: the hub editor's two families --------
void Test270101PromptFamilies() {
    std::cout << "\n=== 270101 W1R: prompt family apply + Explain two states ===" << std::endl;
    using sh::AppConfig;
    using sh::SystemPromptMode;

    // (1) Symmetric apply: a staged Translation draft must survive an Apply
    // clicked while the Explain family is on screen.
    {
        AppConfig cfg;
        int saves = 0;
        sh::SystemPromptEditorActions actions;
        actions.save_config = [&](AppConfig&) { ++saves; return true; };
        HWND dlg = sh::CreateSystemPromptEditorForTest(cfg, actions);
        TEST_CHECK(dlg != nullptr && !::IsWindowVisible(dlg),
                   "270101 W1R-ASYM: the editor opens hidden");
        if (dlg != nullptr) {
            U270101SelectMode(dlg, 1); // Translation Custom
            U270101SetEdit(dlg, L"translation instruction");
            U270101SwitchFamily(dlg);  // discard into the draft, Explain now visible
            U270101SelectMode(dlg, 1); // Explain Custom
            U270101SetEdit(dlg, L"explain instruction");
            U270101Apply(dlg);
            TEST_CHECK(saves == 1 &&
                           cfg.common_system_prompt.text == "translation instruction" &&
                           cfg.common_system_prompt.mode == SystemPromptMode::Custom &&
                           cfg.explain_system_prompt == "explain instruction",
                       "270101 W1R-ASYM: [적용] on the Explain family commits BOTH "
                       "families in one save (was: Explain only, Translation dropped)");
            sh::CloseSystemPromptEditorForTest();
        }
    }

    // (2) Explain is a two-state surface: Built-in writes the empty config
    // string, Custom writes the text, and no fourth mode is reachable.
    // 270101 W1R-ASYM fallout: apply is a TRANSACTION over both families, and
    // an apply that changes nothing is a no-op (the old explain-only arm always
    // saved). The sequence below therefore stages a real change first, so each
    // assert observes a real save instead of a call count.
    {
        AppConfig cfg;
        int saves = 0;
        sh::SystemPromptEditorActions actions;
        actions.save_config = [&](AppConfig&) { ++saves; return true; };
        HWND dlg = sh::CreateSystemPromptEditorForTest(cfg, actions);
        if (dlg != nullptr) {
            U270101SwitchFamily(dlg);
            U270101SelectMode(dlg, 1); // Custom
            U270101SetEdit(dlg, L"custom explain");
            U270101Apply(dlg);
            TEST_CHECK(cfg.explain_system_prompt == "custom explain" && saves == 1,
                       "270101 W1R-EXPLAIN2: Explain Custom writes exactly the text");
            U270101SelectMode(dlg, 0); // Built-in
            const std::wstring builtin_preview = U270101Text(dlg, sh::kIdPromptEdit);
            U270101Apply(dlg);
            TEST_CHECK(cfg.explain_system_prompt.empty() && saves == 2,
                       "270101 W1R-EXPLAIN2: Explain Built-in writes the empty "
                       "built-in string (never a silent alternate mode)");
            // The Explain built-in state renders the built-in preview, never the
            // Empty notice the removed fourth cell used to imply.
            TEST_CHECK(builtin_preview ==
                           sh::ToUtf16(BuildExplainSystemPrompt(
                               ExplainPromptMode::Plain, ExplainPromptDetail::Standard,
                               "English")),
                       "270101 W1R-EXPLAIN2: Built-in previews the built-in "
                       "instruction in the box");
            sh::CloseSystemPromptEditorForTest();
        }
    }

    std::string hub_src = U270101ReadSrc(L"src\\ui\\settings_hub_window.cpp");
    // 270101 W1R Wave E1-H: the prompt editor moved to its own TU; the hub
    // reader concatenates [settings_hub_window.cpp,
    // settings_hub_prompt_editor.cpp] so these pins keep the pre-split
    // file's linear order and proof strength.
    const std::string hub_prompt_editor_src =
        U270101ReadSrc(L"src\\ui\\settings_hub_prompt_editor.cpp");
    TEST_CHECK(!hub_prompt_editor_src.empty(),
               "270101 E1-H: settings_hub_prompt_editor.cpp resolves for the hub pins");
    hub_src += hub_prompt_editor_src;
    if (!hub_src.empty()) {
        // The retired Explain-only apply arm carried the SECOND copy of this
        // write; the shared transaction keeps exactly one.
        const std::string explain_write =
            "SetExplainSystemPrompt(st.explain_draft.mode == SystemPromptMode::Custom";
        std::size_t count = 0;
        for (std::size_t at = hub_src.find(explain_write); at != std::string::npos;
             at = hub_src.find(explain_write, at + 1)) {
            ++count;
        }
        TEST_CHECK(count == 1,
                   "270101 W1R-ASYM: exactly one explain write remains (the shared "
                   "transaction), so neither family can be saved alone");
        TEST_CHECK(hub_src.find("kPromptExplainModeIds") != std::string::npos &&
                       hub_src.find("constexpr StringId kPromptExplainModeIds[2] =") !=
                           std::string::npos,
                   "270101 W1R-EXPLAIN2: the Explain bar carries exactly two cells");
        // ---- 270101 W1R-LAYOUT -------------------------------------------
        TEST_CHECK(hub_src.find(
                       "place_px(kIdPromptFamily, px(14), px(46), viewport_w, px(36));") !=
                       std::string::npos,
                   "270101 W1R-LAYOUT: the family bar spans the real viewport, never "
                   "a hardcoded 784 DIP");
        TEST_CHECK(hub_src.find("place_right(kIdPromptScopeLabel, 0, 0, 0, 0, false);") !=
                       std::string::npos,
                   "270101 W1R-LAYOUT: the retired scope-label row costs zero height");
        TEST_CHECK(hub_src.find("const int dy = row_y - 82;") != std::string::npos,
                   "270101 W1R-LAYOUT: one reclaimed-height offset carries every row "
                   "below the mode bar");
        // ---- 270101 W1R-F-17 ---------------------------------------------
        TEST_CHECK(hub_src.find("class PromptCanvasBrushSet {") != std::string::npos &&
                       hub_src.find("static HBRUSH brush = nullptr;") ==
                           std::string::npos,
                   "270101 W1R-F-17: the canvas brush is a reset-able holder, not a "
                   "leaked function-static handle");
        TEST_CHECK(hub_src.find("PromptCanvasBrushes().Reset();") != std::string::npos,
                   "270101 W1R-F-17: the holder is reset on teardown");
        TEST_CHECK(hub_src.find("WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_CLIPSIBLINGS") !=
                       std::string::npos,
                   "270101 W1R-FLICKER: the tab strip is created with WS_CLIPSIBLINGS");
        // ---- 270101 W1R-DEADCTL ------------------------------------------
        TEST_CHECK(hub_src.find("kIdAccountReaderNotice") == std::string::npos,
                   "270101 W1R-DEADCTL: the dead Reader-notice control leaves no hub "
                   "reference (id, template row, layout, caption, hide)");
    }

    // (3) Real layout evidence: Explain reclaims the scope-bar row and the dead
    // scope-label gap, so its mode bar sits above the Translation one.
    {
        AppConfig cfg;
        sh::SystemPromptEditorActions actions;
        actions.save_config = [](AppConfig&) { return true; };
        HWND dlg = sh::CreateSystemPromptEditorForTest(cfg, actions);
        if (dlg != nullptr) {
            HWND mode_bar = ::GetDlgItem(dlg, sh::kIdPromptModeBar);
            HWND family = ::GetDlgItem(dlg, sh::kIdPromptFamily);
            if (mode_bar != nullptr && family != nullptr) {
                RECT translation_rect{};
                RECT explain_rect{};
                RECT family_rect{};
                RECT client{};
                // 270101 W1R-LAYOUT fallout: the comparison scope must be one
                // that really SHOWS its model line (Local), because the Common
                // scope now folds that row too. The reclaim under test is the
                // hidden SCOPE BAR row (32 DIP), measured against that.
                U270101SelectScope(dlg, static_cast<int>(sh::SystemPromptScope::kLocal));
                ::GetWindowRect(mode_bar, &translation_rect);
                ::GetWindowRect(family, &family_rect);
                ::GetClientRect(dlg, &client);
                U270101SwitchFamily(dlg);
                ::GetWindowRect(mode_bar, &explain_rect);
                const int reclaim =
                    emebalachat::ui::ScaleDipsToPixels(32, emebalachat::ui::WindowDpi(dlg));
                const int measured = static_cast<int>(translation_rect.top -
                                                      explain_rect.top);
                TEST_CHECK(explain_rect.top < translation_rect.top &&
                               measured >= reclaim - 2 && measured <= reclaim + 2,
                           "270101 W1R-LAYOUT: Explain reclaims exactly the 32 DIP the "
                           "hidden scope bar used to keep (the dead scope-label row "
                           "adds nothing back)");
                const int family_w =
                    static_cast<int>(family_rect.right - family_rect.left);
                const int client_w = static_cast<int>(client.right);
                TEST_CHECK(family_w > client_w / 2 && family_w <= client_w,
                           "270101 W1R-LAYOUT: the family bar fits the dialog client "
                           "instead of a fixed width");
            }
            sh::CloseSystemPromptEditorForTest();
        }
    }
}

// ---- 270101 W1R-FLICKER: per-tab hover + the offscreen frame --------------
void Test270101HubChromeFlicker() {
    std::cout << "\n=== 270101 W1R: hub tab strip hover + buffered paint ===" << std::endl;
    const std::string chrome =
        U270101ReadSrc(L"src\\ui\\settings_hub_chrome.hpp");
    if (chrome.empty()) {
        std::cout << "[SKIP] 270101: settings_hub_chrome.hpp not resolvable."
                  << std::endl;
        return;
    }
    TEST_CHECK(chrome.find("HDC BeginBuffer(int width, int height)") !=
                       std::string::npos &&
                   chrome.find("::BitBlt(target, 0, 0, width, height, mem_dc_, 0, 0, SRCCOPY);") !=
                       std::string::npos &&
                   chrome.find("HDC mem_dc_ = nullptr;") != std::string::npos,
               "270101 W1R-FLICKER: the chrome resource set owns the 32-bit DIB "
               "double buffer (one BitBlt per frame)");
    const std::size_t erase_arm = chrome.find("if (msg == WM_ERASEBKGND) {");
    const std::size_t erase_end =
        erase_arm == std::string::npos
            ? std::string::npos
            : chrome.find("if (HubChromeIsHidden(hwnd)) return false;", erase_arm + 1);
    TEST_CHECK(erase_arm != std::string::npos && erase_end != std::string::npos &&
                   erase_end > erase_arm,
               "270101 W1R-FLICKER: the erase arm is locatable for its pin");
    TEST_CHECK(chrome.find("int hovered_tab = -1;") != std::string::npos &&
                   chrome.find("HubChromeSetHoveredTab") != std::string::npos &&
                   chrome.find("TCM_HITTEST, 0,") != std::string::npos,
               "270101 W1R-FLICKER: the strip tracks a per-tab hovered index");

    if (emebalachat::ui::chrome::ShouldUseSystemHighContrastColors()) {
        std::cout << "[SKIP] 270101 hover: high-contrast chrome keeps the native "
                     "control path." << std::endl;
        return;
    }
    // Real evidence: a hover over tab 2 records index 2, the inter-tab gap
    // records none, and leave clears it - the strip consumes the message
    // (return 0) instead of letting SysTabControl32 re-erase the strip.
    sh::AppConfig cfg;
    HWND hub = sh::CreateSettingsHubForTest(cfg);
    TEST_CHECK(hub != nullptr, "270101 W1R-FLICKER: the hub is created hidden");
    if (hub == nullptr) return;
    HWND tab = ::GetDlgItem(hub, sh::settings_hub::kIdTab);
    TEST_CHECK(tab != nullptr, "270101 W1R-FLICKER: the tab strip exists");
    if (tab != nullptr) {
        RECT item{};
        const LRESULT got =
            ::SendMessageW(tab, TCM_GETITEMRECT, 2, reinterpret_cast<LPARAM>(&item));
        const int cx = (item.left + item.right) / 2;
        const int cy = (item.top + item.bottom) / 2;
        const LRESULT moved = ::SendMessageW(
            tab, WM_MOUSEMOVE, 0, MAKELPARAM(static_cast<short>(cx),
                                             static_cast<short>(cy)));
        TEST_CHECK(got != FALSE &&
                       hc::HubChromeMotionStateFor(tab).hovered_tab == 2,
                   "270101 W1R-FLICKER: a hover over tab 2 records hovered_tab == 2");
        TEST_CHECK(moved == 0,
                   "270101 W1R-FLICKER: the tab strip CONSUMES WM_MOUSEMOVE (the "
                   "native hot-tracker's bErase invalidation never runs)");
        ::SendMessageW(tab, WM_MOUSELEAVE, 0, 0);
        TEST_CHECK(hc::HubChromeMotionStateFor(tab).hovered_tab == -1,
                   "270101 W1R-FLICKER: leaving clears the hovered tab");
    }
    ::DestroyWindow(hub);
}

void Test270101UiDefects() {
    std::cout << "\n=== 270101 Wave-1 UI defect pins ===" << std::endl;
    const int failures_before = g_failed_count;
    Test270101OpenAiOkCommitsPromptForm();
    Test270101PromptFamilies();
    Test270101HubChromeFlicker();
    if (g_failed_count == failures_before) {
        std::cout << "[PASS] 270101 Wave-1 UI defect pins passed." << std::endl;
    } else {
        std::cout << "[FAIL] 270101 Wave-1 UI defect pins: "
                  << (g_failed_count - failures_before) << " check(s) failed."
                  << std::endl;
    }
}

} // namespace ui_270101
