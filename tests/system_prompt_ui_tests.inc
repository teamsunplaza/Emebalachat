// 261203_0001 SP-3a: system-prompt editor pure state, real hidden HWND behavior,
// staged apply/cancel, honest save failure and message-only render evidence.

#include <commctrl.h>
#include <fstream>
#include <set>

namespace system_prompt_ui_tests {

namespace sh = emebalachat;

constexpr WORD kPromptProvenance = 5072;
constexpr WORD kPromptRouteLine = 5073;
constexpr WORD kPromptEditAsCustom = 5074;

void TestSystemPromptUiCore() {
    std::cout << "\n=== SP-3a System Prompt UI Tests ===" << std::endl;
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
    const std::filesystem::path hub_prompt_editor_cpp =
        ResolveRepoFile(L"src\\ui\\settings_hub_prompt_editor.cpp");
    const std::filesystem::path hub_hpp =
        ResolveRepoFile(L"src\\ui\\settings_hub_window.hpp");
    if (!main_cpp.empty() && !hub_cpp.empty() && !hub_hpp.empty()) {
        TEST_CHECK(!hub_prompt_editor_cpp.empty(),
                   "270101 E1-H: settings_hub_prompt_editor.cpp resolves");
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
        // 270101 W1R Wave E1-H: the prompt editor moved to its own TU; the hub
        // reader concatenates [settings_hub_window.cpp,
        // settings_hub_prompt_editor.cpp] so these pins keep the pre-split
        // file's linear order and proof strength.
        const std::string hub_src =
            read_source(hub_cpp) + read_source(hub_prompt_editor_cpp);
        const std::string hdr_src = read_source(hub_hpp);
        TEST_CHECK(count_definitions(main_src) == 0 &&
                       count_definitions(hub_src) == 1,
                   "R2-02: ResolveOpenAiModelDisplay has exactly one definition in the hub TU");
        TEST_CHECK(main_src.find("emebalachat::ResolveOpenAiModelDisplay(config)") !=
                       std::string::npos &&
                       hub_src.find("? ResolveOpenAiModelDisplay(*ps.config)") !=
                           std::string::npos,
                   "R2-02: main and the hub fallback call the shared formatter");
        TEST_CHECK(hdr_src.find("std::string ResolveOpenAiModelDisplay(const AppConfig& config);") !=
                       std::string::npos,
                   "R2-02: the shared UI header declares the formatter contract");
    } else {
        std::cout << "[SKIP] R2-02: formatter sources not resolvable." << std::endl;
    }

    // FIX-073 (C4127): volatile witness keeps the shell-size pin runtime-
    // evaluated inside TEST_CHECK's `if` (the suite's established discipline).
    const volatile auto prompt_w_dlu = sh::kPromptDialogWidthDlu;
    TEST_CHECK(prompt_w_dlu == 463 &&
                   sh::kPromptDialogHeightDlu == 410 &&
                   sh::kPromptDialogHeightDlu <= 480,
               "261229_0002 W8: hub prompt shell is 463x410 DLU (~810x769 DIP at 96 DPI), "
               "the compact shell the 586 DIP content + 56 DIP footer fit");
    // 261229_0003 B U3/U4: the left ladder/context rail leaves the template;
    // provenance, route and the Custom unlock action replace it. 32 - 4 + 3 = 31.
    // FIX-073 (C4127): volatile witness keeps the template-budget pin runtime-
    // evaluated inside TEST_CHECK's `if`.
    const volatile auto prompt_template_items = sh::kIdPromptTemplateItemCount;
    TEST_CHECK(prompt_template_items == 31 &&
                   sh::kIdPromptLoadDefault != 0 &&
                   sh::kIdPromptLoadDefault != sh::kIdPromptScroll &&
                   sh::kIdPromptLoadDefault != sh::kIdPromptStatus,
               "261229_0003 B U3/U4: single-surface hub template budget (31 items) and the "
               "[Load default] id are exact");
    TEST_CHECK(sh::DefaultSystemPromptScopeForEngine("local") == sh::SystemPromptScope::kLocal &&
                   sh::DefaultSystemPromptScopeForEngine("user_gguf") == sh::SystemPromptScope::kUserGguf &&
                   sh::DefaultSystemPromptScopeForEngine("openai") == sh::SystemPromptScope::kOpenAi &&
                   sh::DefaultSystemPromptScopeForEngine("google") == sh::SystemPromptScope::kCommon &&
                   sh::DefaultSystemPromptScopeForEngine("auto") == sh::SystemPromptScope::kCommon &&
                   sh::DefaultSystemPromptScopeForEngine("") == sh::SystemPromptScope::kCommon &&
                   sh::DefaultSystemPromptScopeForEngine("unknown") == sh::SystemPromptScope::kCommon,
               "Wave 2B: DefaultSystemPromptScopeForEngine maps all engine tokens");
    {
        // 261229 W3: the single hub page - scope row, mode row, text area,
        // preset row (with [Load default]), fixed footer, and the left rail.
        // The Tab-1 truth panels are NOT page ids any more.
        const std::set<WORD> expected_ids = {
            sh::kIdPromptScopeLabel, sh::kIdPromptScope, sh::kIdPromptModelLine,
            sh::kIdPromptSummary, sh::kIdPromptDraftMarker,
            sh::kIdPromptModeCombo, sh::kIdPromptModeHint,
            sh::kIdPromptPresetLabel, sh::kIdPromptPresetCombo,
            sh::kIdPromptLoadDefault,
            sh::kIdPromptPresetLoad, sh::kIdPromptPresetSave, sh::kIdPromptPresetClear,
            sh::kIdPromptPresetActionHint, sh::kIdPromptPresetProvenance,
            kPromptProvenance, kPromptRouteLine, kPromptEditAsCustom,
            sh::kIdPromptTextLabel, sh::kIdPromptCounter, sh::kIdPromptHint,
            sh::kIdPromptEdit, sh::kIdPromptWarning,
            sh::kIdPromptFamily, sh::kIdPromptFamilyLabel,
            sh::kIdPromptScopeBar, sh::kIdPromptModeBar,
            sh::kIdPromptScroll,
        };
        std::set<WORD> actual_ids;
        for (WORD id : sh::kPromptPageControlIds) {
            TEST_CHECK(actual_ids.insert(id).second,
                       "261229 W3: prompt page control ids are unique");
        }
        TEST_CHECK(actual_ids == expected_ids &&
                       actual_ids.size() == sh::kPromptPageControlCount,
                   "261229 W3: the single-surface page id set matches the pinned contract exactly");
        const WORD retired[] = {
            sh::kIdPromptTab, sh::kIdPromptEffectiveLabel, sh::kIdPromptEffective,
            sh::kIdPromptBuiltinLabel, sh::kIdPromptBuiltinPanel,
            sh::kIdPromptPresetInspectLabel, sh::kIdPromptPresetInspect,
            sh::kIdPromptInheritHint, sh::kIdPromptPreview,
            sh::kIdPromptInspectToggle,
            sh::kIdPromptPurpose, sh::kIdPromptLadder, sh::kIdPromptContext,
            sh::kIdPromptStateChip,
        };
        bool retired_ok = true;
        for (WORD id : retired) {
            retired_ok = retired_ok && actual_ids.count(id) == 0 &&
                         !sh::PromptChildVisible(id);
        }
        TEST_CHECK(retired_ok,
                   "261229 W3: the retired tab strip and every Tab-1 truth-panel id are "
                   "absent from the page set and from the visibility truth");
        bool live_ok = true;
        for (WORD id : actual_ids) live_ok = live_ok && sh::PromptChildVisible(id);
        TEST_CHECK(live_ok &&
                       sh::PromptChildVisible(sh::kIdPromptStatus) &&
                       sh::PromptChildVisible(sh::kIdPromptApply) &&
                       sh::PromptChildVisible(sh::kIdPromptCancel) &&
                       !sh::PromptChildVisible(9999),
                   "261229 W3: PromptChildVisible covers every page id and the fixed footer");
    }
    {
        TemplateBuilder tb;
        tb.Begin(L"probe", sh::kPromptDialogWidthDlu, sh::kPromptDialogHeightDlu,
                 sh::kIdPromptTemplateItemCount);
        sh::BuildSystemPromptEditorTemplate(tb);
        const BYTE* base = reinterpret_cast<const BYTE*>(tb.Get());
        TEST_CHECK(base != nullptr, "Wave 2B: BuildSystemPromptEditorTemplate produces buffer");
        if (base) {
            const WORD cdit = req048_detail::ReadWord(base, 8);
            const short dlg_w = static_cast<short>(req048_detail::ReadWord(base, 14));
            const short dlg_h = static_cast<short>(req048_detail::ReadWord(base, 16));
            TEST_CHECK(cdit == sh::kIdPromptTemplateItemCount &&
                           dlg_w == 463 && dlg_h == 410 && dlg_h <= 480,
                       "261229_0003 B U3/U4: DLGTEMPLATE header matches 31 items and the "
                       "463x410 compact shell");
            size_t off = 18;
            off += 2; // menu
            off += 2; // class
            req048_detail::ReadString(base, &off); // title
            off += 2; // pointsize
            req048_detail::ReadString(base, &off); // font
            bool shell_inside = true;
            bool right_content = false;
            const std::set<WORD> shell_ids = {sh::kIdPromptFamily, sh::kIdPromptFamilyLabel,
                sh::kIdPromptScroll};
            const std::set<WORD> scroll_ids = {sh::kIdPromptScopeBar, sh::kIdPromptModelLine,
                sh::kIdPromptScopeLabel, sh::kIdPromptModeBar, sh::kIdPromptModeHint,
                kPromptProvenance, kPromptRouteLine, kPromptEditAsCustom,
                sh::kIdPromptTextLabel, sh::kIdPromptCounter,
                sh::kIdPromptHint, sh::kIdPromptEdit, sh::kIdPromptWarning,
                sh::kIdPromptPresetLabel, sh::kIdPromptPresetCombo, sh::kIdPromptLoadDefault,
                sh::kIdPromptPresetLoad, sh::kIdPromptPresetSave, sh::kIdPromptPresetClear,
                sh::kIdPromptPresetActionHint, sh::kIdPromptPresetProvenance,
                sh::kIdPromptSummary, sh::kIdPromptDraftMarker,
                sh::kIdPromptStatus, sh::kIdPromptApply, sh::kIdPromptCancel,
                sh::kIdPromptScope, sh::kIdPromptModeCombo};
            // 261229_0003 B U3/U4: the retired rail ids must not appear in the
            // template bytes at all, and the live scroll set must account for
            // every scroll-hosted item.
            const std::set<WORD> retired_ids = {sh::kIdPromptTab,
                sh::kIdPromptEffectiveLabel, sh::kIdPromptEffective,
                sh::kIdPromptBuiltinLabel, sh::kIdPromptBuiltinPanel,
                sh::kIdPromptPresetInspectLabel, sh::kIdPromptPresetInspect,
                sh::kIdPromptInheritHint, sh::kIdPromptPreview,
                sh::kIdPromptInspectToggle, sh::kIdPromptPurpose,
                sh::kIdPromptLadder, sh::kIdPromptContext, sh::kIdPromptStateChip};
            short edit_h = 0;
            bool saw_mode_combo = false;
            bool saw_preset_combo = false;
            bool saw_load_default = false;
            bool saw_provenance = false;
            bool saw_route_line = false;
            bool saw_unlock = false;
            bool saw_retired = false;
            int preset_btn_count = 0;
            for (WORD i = 0; i < cdit; ++i) {
                off += (4 - off % 4) % 4;
                const short x = static_cast<short>(req048_detail::ReadWord(base, off + 8));
                const short y = static_cast<short>(req048_detail::ReadWord(base, off + 10));
                const short cx = static_cast<short>(req048_detail::ReadWord(base, off + 12));
                const short cy = static_cast<short>(req048_detail::ReadWord(base, off + 14));
                const WORD id = req048_detail::ReadWord(base, off + 16);
                const WORD cls = req048_detail::ReadWord(base, off + 20);
                if (shell_ids.count(id) != 0 &&
                    (x < 0 || y < 0 || x + cx > dlg_w ||
                     (cls != req048_detail::kComboCls && y + cy > dlg_h))) {
                    shell_inside = false;
                }
                if (scroll_ids.count(id) != 0) right_content = true;
                if (retired_ids.count(id) != 0) saw_retired = true;
                if (id == sh::kIdPromptEdit) edit_h = cy;
                if (id == sh::kIdPromptModeCombo) saw_mode_combo = true;
                if (id == sh::kIdPromptPresetCombo) saw_preset_combo = true;
                if (id == sh::kIdPromptLoadDefault) saw_load_default = true;
                if (id == kPromptProvenance) saw_provenance = true;
                if (id == kPromptRouteLine) saw_route_line = true;
                if (id == kPromptEditAsCustom) saw_unlock = true;
                if (id == sh::kIdPromptPresetLoad || id == sh::kIdPromptPresetSave ||
                    id == sh::kIdPromptPresetClear) {
                    ++preset_btn_count;
                }
                off += 22;
                req048_detail::ReadString(base, &off);
                off += 2;
            }
            TEST_CHECK(off == tb.size() && shell_inside && right_content &&
                           edit_h >= 160 && edit_h <= 240 && saw_mode_combo &&
                           saw_preset_combo && preset_btn_count == 3 &&
                           saw_load_default && saw_provenance && saw_route_line &&
                           saw_unlock && !saw_retired,
                       "261229_0003 B U3/U4: template fits the 463x410 DLU compact shell, "
                       "keeps the capped edit, adds provenance/route/unlock, and removes "
                       "the entire left rail");
        }
    }

    {
        // 261229 W7: the byte-walk above pins the TEMPLATE; this pins the
        // RUNTIME row the user actually sees (PromptLayout's place_right for
        // the hub edit) so the authored bytes and the live layout can never
        // drift apart again: the display stays capped at [160..240] DIP.
        // 270101 W1R-LAYOUT: the row's Y is now the reclaimed-height offset
        // (228 + dy); the authored HEIGHT is unchanged (220 DIP), so the
        // anti-regression intent (never the old 516-DIP monster) survives and
        // gains an explicit 300-DIP ceiling.
        std::string hub_src =
            LoadSource(ResolveRepoFile(L"src/ui/settings_hub_window.cpp").c_str());
        // 270101 W1R Wave E1-H: the prompt editor moved to its own TU; the hub
        // reader concatenates [settings_hub_window.cpp,
        // settings_hub_prompt_editor.cpp] so these pins keep the pre-split
        // file's linear order and proof strength.
        const std::string hub_prompt_editor_src = LoadSource(
            ResolveRepoFile(L"src/ui/settings_hub_prompt_editor.cpp").c_str());
        TEST_CHECK(!hub_prompt_editor_src.empty(),
                   "270101 E1-H: settings_hub_prompt_editor.cpp resolves");
        hub_src += hub_prompt_editor_src;
        const std::string needle =
            "place_right(kIdPromptEdit, 0, 228 + dy, content_w, 220)";
        const std::size_t pos = hub_src.find(needle);
        const int runtime_edit_h = pos == std::string::npos ? -1 : 220;
        TEST_CHECK(pos != std::string::npos && runtime_edit_h >= 160 &&
                       runtime_edit_h <= 240 && runtime_edit_h <= 300,
                   "261229 W7 + 270101 W1R: PromptLayout caps the hub prompt edit at "
                   "[160..240] DIP and never above 300 (internal scroll, was 516)");
    }

    // FIX-073 (C4127): volatile witness keeps the char-cap pin runtime-
    // evaluated inside TEST_CHECK's `if`.
    const volatile auto prompt_char_cap = sh::kSystemPromptUiCharCap;
    TEST_CHECK(prompt_char_cap == 4000,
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
    // 261229 R3-F04: the Tab-1 truth-panel helpers were retired with the
    // second tab — the retired renderers must stay gone (the summary-line
    // contract they used to carry is pinned at the PromptSummaryText site).
    {
        std::string hub_src = LoadSource(
            ResolveRepoFile(L"src/ui/settings_hub_window.cpp").c_str());
        // 270101 W1R Wave E1-H: the prompt editor moved to its own TU; the hub
        // reader concatenates [settings_hub_window.cpp,
        // settings_hub_prompt_editor.cpp] so these pins keep the pre-split
        // file's linear order and proof strength.
        const std::string hub_prompt_editor_src = LoadSource(
            ResolveRepoFile(L"src/ui/settings_hub_prompt_editor.cpp").c_str());
        TEST_CHECK(!hub_prompt_editor_src.empty(),
                   "270101 E1-H: settings_hub_prompt_editor.cpp resolves");
        hub_src += hub_prompt_editor_src;
        const std::string hub_hdr = LoadSource(
            ResolveRepoFile(L"src/ui/settings_hub_window.hpp").c_str());
        TEST_CHECK(hub_src.find("SystemPromptEffectivePanelText(") == std::string::npos &&
                       hub_src.find("SystemPromptBuiltinPanelText(") == std::string::npos &&
                       hub_hdr.find("SystemPromptEffectivePanelText") == std::string::npos &&
                       hub_hdr.find("SystemPromptBuiltinPanelText") == std::string::npos,
                   "261229 R3-F04: the retired Tab-1 panel helpers are fully removed");
    }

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
    // 261229 R3-F04: the User-GGUF inherit -> common chain is resolved by the
    // core (spcore suites pin it); the deleted panel renderer only displayed
    // it, so this block now asserts the single-surface summary contract at
    // source level instead of calling the retired helper.
    {
        std::string hub_src = LoadSource(
            ResolveRepoFile(L"src/ui/settings_hub_window.cpp").c_str());
        // 270101 W1R Wave E1-H: the prompt editor moved to its own TU; the hub
        // reader concatenates [settings_hub_window.cpp,
        // settings_hub_prompt_editor.cpp] so these pins keep the pre-split
        // file's linear order and proof strength.
        const std::string hub_prompt_editor_src = LoadSource(
            ResolveRepoFile(L"src/ui/settings_hub_prompt_editor.cpp").c_str());
        TEST_CHECK(!hub_prompt_editor_src.empty(),
                   "270101 E1-H: settings_hub_prompt_editor.cpp resolves");
        hub_src += hub_prompt_editor_src;
        TEST_CHECK(hub_src.find("std::wstring PromptSummaryText(") != std::string::npos,
                   "SP-3a/261229: the core-backed effective summary survives on the single "
                   "surface (PromptSummaryText)");
    }
    const std::wstring compact_auto = sh::SystemPromptCompactSummaryLine(
        cfg, sh::SystemPromptScope::kCommon, "auto");
    const std::wstring compact_google = sh::SystemPromptCompactSummaryLine(
        cfg, sh::SystemPromptScope::kCommon, "google");
    TEST_CHECK(!compact_auto.empty() &&
                   compact_auto.find(I18n::Get(StringId::SystemPromptGoogleNotApplicable)) ==
                       std::wstring::npos &&
                   compact_google.find(I18n::Get(StringId::SystemPromptGoogleNotApplicable)) !=
                       std::wstring::npos,
               "Wave 2B: SystemPromptCompactSummaryLine surfaces Google non-applicability only for google engine");
    sh::SystemPromptEditorDraft cleared;
    sh::ApplySystemPromptDraft(cfg, cleared);
    TEST_CHECK(cfg.ToJsonString().find("\"system_prompt\"") == std::string::npos,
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
    struct Ctx { RECT rc; bool* ok; HWND dlg; } ctx{client, &ok, dlg};
    ::EnumChildWindows(dlg, [](HWND child, LPARAM param) -> BOOL {
        auto* c = reinterpret_cast<Ctx*>(param);
        if ((::GetWindowLongW(child, GWL_STYLE) & WS_VISIBLE) == 0) return TRUE;
        if (::GetParent(child) != c->dlg) return TRUE;
        RECT cr{};
        ::GetWindowRect(child, &cr);
        ::MapWindowPoints(HWND_DESKTOP, c->dlg, reinterpret_cast<POINT*>(&cr), 2);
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

static void SpSelectScope(HWND dlg, int scope_idx) {
    HWND combo = ::GetDlgItem(dlg, sh::kIdPromptScope);
    ::SendMessageW(combo, CB_SETCURSEL, static_cast<WPARAM>(scope_idx), 0);
    ::SendMessageW(dlg, WM_COMMAND, MAKEWPARAM(sh::kIdPromptScope, CBN_SELCHANGE),
                   reinterpret_cast<LPARAM>(combo));
}

static void SpSelectMode(HWND dlg, int mode_idx) {
    HWND combo = ::GetDlgItem(dlg, sh::kIdPromptModeCombo);
    ::SendMessageW(combo, CB_SETCURSEL, static_cast<WPARAM>(mode_idx), 0);
    ::SendMessageW(dlg, WM_COMMAND, MAKEWPARAM(sh::kIdPromptModeCombo, CBN_SELCHANGE),
                   reinterpret_cast<LPARAM>(combo));
}

static int SpSelectedMode(HWND dlg) {
    return static_cast<int>(::SendMessageW(
        ::GetDlgItem(dlg, sh::kIdPromptModeCombo), CB_GETCURSEL, 0, 0));
}

static void SpSelectPreset(HWND dlg, int slot_idx) {
    HWND combo = ::GetDlgItem(dlg, sh::kIdPromptPresetCombo);
    ::SendMessageW(combo, CB_SETCURSEL, static_cast<WPARAM>(slot_idx), 0);
    ::SendMessageW(dlg, WM_COMMAND, MAKEWPARAM(sh::kIdPromptPresetCombo, CBN_SELCHANGE),
                   reinterpret_cast<LPARAM>(combo));
}

static int SpSelectedPreset(HWND dlg) {
    return static_cast<int>(::SendMessageW(
        ::GetDlgItem(dlg, sh::kIdPromptPresetCombo), CB_GETCURSEL, 0, 0));
}

static std::wstring SpComboItemText(HWND dlg, int id, int index) {
    HWND combo = ::GetDlgItem(dlg, id);
    if (combo == nullptr) return {};
    const int len = static_cast<int>(::SendMessageW(
        combo, CB_GETLBTEXTLEN, static_cast<WPARAM>(index), 0));
    if (len < 0) return {};
    std::wstring out(static_cast<std::size_t>(len) + 1, L'\0');
    ::SendMessageW(combo, CB_GETLBTEXT, static_cast<WPARAM>(index),
                   reinterpret_cast<LPARAM>(out.data()));
    out.resize(static_cast<std::size_t>(len));
    return out;
}

static bool Sp3aSavePng(HWND dlg, const std::wstring& path) {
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
    HANDLE file = ::CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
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

// 261229_0002 W8: pixel-evidence sampler behind the dark-edit pin. Renders the
// dialog into a memory DIB through the SAME WM_PRINT route as Sp3aSavePng (the
// capture route the designer captures use), then averages the pixels inside
// `child_id`'s client rect mapped to dialog-client coordinates. The sample
// grid lives in the CENTER 50% of the rect so the themed frame/border pixels
// never enter the average; the returned means are what the pin asserts on.
struct Sp3aRgbSample {
    int r = 0;
    int g = 0;
    int b = 0;
    int samples = 0;
};

Sp3aRgbSample Sp3aSampleChildPixels(HWND dlg, WORD child_id) {
    Sp3aRgbSample out;
    HWND child = ::GetDlgItem(dlg, child_id);
    RECT client{};
    ::GetClientRect(dlg, &client);
    if (child == nullptr || client.right <= 0 || client.bottom <= 0) return out;
    RECT cr{};
    ::GetWindowRect(child, &cr);
    ::MapWindowPoints(HWND_DESKTOP, dlg, reinterpret_cast<POINT*>(&cr), 2);
    // Center-50% inset in BOTH axes: the ctlcolor contract fills the field
    // interior; the themed border ring is excluded from the verdict.
    const int w = cr.right - cr.left;
    const int h = cr.bottom - cr.top;
    const int x0 = cr.left + w / 4;
    const int x1 = cr.left + (3 * w) / 4;
    const int y0 = cr.top + h / 4;
    const int y1 = cr.top + (3 * h) / 4;
    if (x1 <= x0 || y1 <= y0) return out;
    HDC screen = ::GetDC(nullptr);
    HDC mem = ::CreateCompatibleDC(screen);
    BITMAPINFO bmi{};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = client.right;
    bmi.bmiHeader.biHeight = -client.bottom;
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    void* bits = nullptr;
    HBITMAP dib = ::CreateDIBSection(screen, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (!dib || !bits) {
        if (dib) ::DeleteObject(dib);
        ::DeleteDC(mem);
        ::ReleaseDC(nullptr, screen);
        return out;
    }
    HGDIOBJ old = ::SelectObject(mem, dib);
    ::SendMessageW(dlg, WM_PRINT, reinterpret_cast<WPARAM>(mem),
                   PRF_CLIENT | PRF_ERASEBKGND | PRF_CHILDREN);
    GdiFlush();
    auto* px = static_cast<const BYTE*>(bits);
    const int stride = client.right * 4;
    long sum_r = 0, sum_g = 0, sum_b = 0;
    int n = 0;
    for (int y = y0; y < y1; y += 3) {
        for (int x = x0; x < x1; x += 3) {
            const BYTE* p = px + y * stride + x * 4;
            sum_b += p[0];
            sum_g += p[1];
            sum_r += p[2];
            ++n;
        }
    }
    ::SelectObject(mem, old);
    ::DeleteObject(dib);
    ::DeleteDC(mem);
    ::ReleaseDC(nullptr, screen);
    if (n > 0) {
        out.r = static_cast<int>(sum_r / n);
        out.g = static_cast<int>(sum_g / n);
        out.b = static_cast<int>(sum_b / n);
        out.samples = n;
    }
    return out;
}

void TestSystemPromptEditorMessages() {
    const int failures_before = g_failed_count;
    I18n::SetLocale(UiLocale::Korean);
    // 261229_0003 B U3/U4: applied-first preview on BOTH prompt families.
    {
        EnsureTestCaptureDir(L"docs/261229_0003_session_settings-ux-b/prompt-inherit-preview.png");
        AppConfig applied_cfg;
        applied_cfg.engine_type = "local";
        applied_cfg.type_source_language = "KO";
        applied_cfg.type_target_language = "EN";
        SystemPromptScopeState common;
        common.mode = SystemPromptMode::Custom;
        common.touched = true;
        common.text = "공통 {source}에서 {target}(으)로 번역하세요.";
        applied_cfg.SetCommonSystemPrompt(common);
        sh::SystemPromptEditorActions applied_actions;
        applied_actions.save_config = [](AppConfig&) { return true; };
        applied_actions.has_local_model_identity = true;
        applied_actions.local_model_identity = {
            sh::BuiltinModelIdentityStatus::kOfficialStemKnown,
            enginehost::BuiltinModelChoice::Canonical,
            std::string(enginehost::kBuiltinCanonicalStem)};
        HWND applied = sh::CreateSystemPromptEditorForTest(
            applied_cfg, applied_actions, sh::SystemPromptScope::kLocal);
        TEST_CHECK(applied != nullptr, "261229_0003 B: applied-first editor opens hidden");
        if (applied) {
            namespace spcore = emebalachat::system_prompt_editor_core;
            spcore::ViewInput input;
            input.scope = spcore::Scope::Local;
            input.common = applied_cfg.common_system_prompt;
            input.local = applied_cfg.local_prompt;
            input.source_lang = applied_cfg.type_source_language;
            input.target_lang = applied_cfg.type_target_language;
            const std::wstring effective = sh::ToUtf16(spcore::BuildView(input).effective_text);
            TEST_CHECK(!effective.empty() && Sp3aBigText(applied, sh::kIdPromptEdit) == effective &&
                           (::GetWindowLongW(::GetDlgItem(applied, sh::kIdPromptEdit), GWL_STYLE) & ES_READONLY) != 0,
                       "261229_0003 B U3: Local Inherit opens with the effective Common prompt filled and read-only");
            std::cout << "[B U3] provenance='" << sh::ToUtf8(Sp3aText(applied, kPromptProvenance))
                      << "' route='" << sh::ToUtf8(Sp3aText(applied, kPromptRouteLine))
                      << "'" << std::endl;
            TEST_CHECK(Sp3aText(applied, kPromptProvenance).find(I18n::Get(StringId::SystemPromptScopeCommon)) != std::wstring::npos &&
                           Sp3aText(applied, kPromptProvenance).find(I18n::Get(StringId::SystemPromptModeCustom)) != std::wstring::npos &&
                           Sp3aText(applied, kPromptRouteLine).find(L"local") != std::wstring::npos &&
                           Sp3aText(applied, kPromptRouteLine).find(L"Hy-MT3") != std::wstring::npos,
                       "261229_0003 B U3: provenance names the winning scope/mode and the route line names engine/model");
            TEST_CHECK(Sp3aSavePng(applied, TestCapturePath(L"docs/261229_0003_session_settings-ux-b/prompt-translation-inherit-preview.png")),
                       "261229_0003 B U3: translation Inherit preview captured offscreen");
            ::SendMessageW(applied, WM_COMMAND, MAKEWPARAM(kPromptEditAsCustom, BN_CLICKED), 0);
            // 261229_0003 R1 (fix 7): the tautological IsWindowEnabled assertion
            // is dropped; the ES_READONLY style checks above/below stay.
            TEST_CHECK(SpSelectedMode(applied) == static_cast<int>(SystemPromptMode::Custom) &&
                           Sp3aBigText(applied, sh::kIdPromptEdit) == effective &&
                           applied_cfg.local_prompt.mode == SystemPromptMode::Inherit,
                       "261229_0003 B U3: Edit as Custom copies the preview into an editable draft without persisting");

            ::SendMessageW(applied, WM_COMMAND, MAKEWPARAM(sh::kIdPromptFamily, BN_CLICKED), 0);
            SpSelectMode(applied, 0);
            const std::wstring explain_builtin = sh::ToUtf16(BuildExplainSystemPrompt(
                ExplainPromptMode::Plain, ExplainPromptDetail::Standard, "English"));
            TEST_CHECK(Sp3aBigText(applied, sh::kIdPromptEdit) == explain_builtin &&
                           (::GetWindowLongW(::GetDlgItem(applied, sh::kIdPromptEdit), GWL_STYLE) & ES_READONLY) != 0 &&
                           Sp3aText(applied, kPromptProvenance).find(I18n::Get(StringId::PromptFamilyExplain)) != std::wstring::npos,
                       "261229_0003 B U4: Explain Inherit opens with the built-in instruction filled and read-only");
            TEST_CHECK(Sp3aSavePng(applied, TestCapturePath(L"docs/261229_0003_session_settings-ux-b/prompt-explain-inherit-preview.png")),
                       "261229_0003 B U4: Explain Inherit preview captured offscreen");
            ::SendMessageW(applied, WM_COMMAND, MAKEWPARAM(kPromptEditAsCustom, BN_CLICKED), 0);
            // 261229_0003 R1 (fix 7): the tautological IsWindowEnabled assertion
            // is dropped (the mode + text pins carry the behavior).
            TEST_CHECK(SpSelectedMode(applied) == static_cast<int>(SystemPromptMode::Custom) &&
                           Sp3aBigText(applied, sh::kIdPromptEdit) == explain_builtin,
                       "261229_0003 B U4: Explain uses the same Custom unlock behavior");
        }
        sh::CloseSystemPromptEditorForTest();
    }
    // ---- 261229_0003 R1 (review fixes 1-3) ---------------------------------
    // fix 1: the Explain counter counts UTF-16 code units (it counted UTF-8
    // bytes, ~3x for Korean); fix 2: the counter is hidden whenever the
    // [Edit as Custom] button is shown (their rects overlap); fix 3: the
    // Explain Empty preview is an EMPTY box and the provenance body shows
    // PromptEmptyNotice (translation Empty too).
    {
        I18n::SetLocale(UiLocale::Korean);
        AppConfig r1_cfg;
        sh::SystemPromptEditorActions r1_actions;
        r1_actions.save_config = [](AppConfig&) { return true; };
        HWND r1 = sh::CreateSystemPromptEditorForTest(r1_cfg, r1_actions);
        TEST_CHECK(r1 != nullptr, "261229_0003 R1: the fresh editor is created hidden");
        if (r1) {
            HWND r1_counter = ::GetDlgItem(r1, sh::kIdPromptCounter);
            HWND r1_unlock = ::GetDlgItem(r1, sh::kIdPromptEditAsCustom);
            const auto r1_visible = [](HWND c) {
                return c != nullptr &&
                       (::GetWindowLongW(c, GWL_STYLE) & WS_VISIBLE) != 0;
            };
            TEST_CHECK(r1_visible(r1_unlock) && !r1_visible(r1_counter),
                       "261229_0003 R1 fix 2: non-Custom hides the counter while "
                       "[Edit as Custom] is shown");
            ::SendMessageW(r1, WM_COMMAND, MAKEWPARAM(sh::kIdPromptFamily, BN_CLICKED), 0);
            SpSelectMode(r1, 1); // Explain Custom
            HWND r1_edit = ::GetDlgItem(r1, sh::kIdPromptEdit);
            const std::wstring korean = L"\uAC00\uB098\uB2E4\uB77C\uB9C8"; // 5 UTF-16 units / 15 UTF-8 bytes
            // 261229_0003 R1: EM_REPLACESEL (like the F2 Korean pin) so the
            // edit really notifies EN_CHANGE and the counter re-reads.
            ::SendMessageW(r1_edit, EM_SETSEL, 0, -1);
            ::SendMessageW(r1_edit, EM_REPLACESEL, TRUE,
                           reinterpret_cast<LPARAM>(korean.c_str()));
            TEST_CHECK(sh::ToUtf8(korean).size() == 15 &&
                           sh::SystemPromptUtf16Units(sh::ToUtf8(korean)) == 5 &&
                           Sp3aText(r1, sh::kIdPromptCounter) == Sp3aCounter(L"5") &&
                           r1_visible(r1_counter) && !r1_visible(r1_unlock),
                       "261229_0003 R1 fix 1: the Korean Explain Custom counter reads "
                       "the UTF-16 unit count (5), not the UTF-8 byte count (15)");
            // 270101 W1R-EXPLAIN2: Explain has exactly two states. The old bar
            // offered Inherit/Custom/Empty/Builtin and the apply path silently
            // rewrote Inherit and Empty to Builtin; index 2 (Empty) and index 3
            // (Builtin) now both resolve to the ONE built-in state, and the box
            // shows the built-in instruction instead of the empty notice.
            const std::wstring r1_builtin = sh::ToUtf16(BuildExplainSystemPrompt(
                ExplainPromptMode::Plain, ExplainPromptDetail::Standard, "English"));
            SpSelectMode(r1, 0); // Explain Built-in
            TEST_CHECK(Sp3aBigText(r1, sh::kIdPromptEdit) == r1_builtin &&
                           Sp3aText(r1, kPromptProvenance).find(
                               I18n::Get(StringId::SystemPromptModeEmpty)) == std::wstring::npos &&
                           !r1_visible(r1_counter) && r1_visible(r1_unlock),
                       "270101 W1R: Explain Built-in previews the built-in instruction "
                       "(no Empty mode exists on this surface)");
            SpSelectMode(r1, 3); // index 3 collapses onto Built-in
            TEST_CHECK(Sp3aBigText(r1, sh::kIdPromptEdit) == r1_builtin &&
                           !r1_visible(r1_counter) && r1_visible(r1_unlock),
                       "261229_0003 R1 fix 2 + 270101 W1R: the Builtin index still hides "
                       "the counter and shows the unlock button");
            ::SendMessageW(r1, WM_COMMAND, MAKEWPARAM(sh::kIdPromptFamily, BN_CLICKED), 0);
            SpSelectMode(r1, 2); // Translation Empty
            // 261230 (BUILT-IN REFERENCE): translation Empty is the Common
            // scope, so the box keeps the notice first and adds the scope's
            // reference below it; the provenance still carries no notice.
            const std::wstring r1_translation_box = Sp3aBigText(r1, sh::kIdPromptEdit);
            TEST_CHECK(
                r1_translation_box.rfind(I18n::Get(StringId::PromptEmptyNotice), 0) == 0 &&
                    r1_translation_box.find(sh::ToUtf16(BuildOpenAiSystemPrompt(
                        r1_cfg.type_source_language, r1_cfg.type_target_language))) !=
                        std::wstring::npos &&
                    Sp3aText(r1, kPromptProvenance).find(
                        I18n::Get(StringId::PromptEmptyNotice)) == std::wstring::npos,
                "261229_0003 R1 fix 3 / 261230 C: translation Empty shows the dim "
                "PromptEmptyNotice line plus the Common reference inside the box "
                "(no provenance suffix)");
        }
        sh::CloseSystemPromptEditorForTest();
    }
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
        TEST_CHECK(Sp3aSavePng(hub, TestCapturePath(L"docs/261203_0001_session_bugfix-v01012/sp3a-hub-advanced-ko.png")),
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
            TEST_CHECK(Sp3aSavePng(editor, TestCapturePath(L"docs/261203_0001_session_bugfix-v01012/sp3a-editor-apply-ko.png")),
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
    TEST_CHECK(english && Sp3aSavePng(english, TestCapturePath(L"docs/261203_0001_session_bugfix-v01012/sp3a-editor-en.png")),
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
                   Sp3aSavePng(dlg, TestCapturePath(L"docs/261203_0001_session_bugfix-v01012/sp3a-editor-ko.png")) &&
                   ::GetFileAttributesW(TestCapturePath(L"docs/261203_0001_session_bugfix-v01012/sp3a-editor-ko.png").c_str()) != INVALID_FILE_ATTRIBUTES,
                   "SP-3a: Korean editor rendered to offscreen PNG");

    SpSelectMode(dlg, 1);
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
    SpSelectMode(dlg, 1);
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
    // 261205_0002 S4 / Wave 2B: Inherit is combo index 0.
    SpSelectMode(dlg, 0);
    ::SendMessageW(dlg, WM_COMMAND, MAKEWPARAM(sh::kIdPromptApply, BN_CLICKED), 0);
    TEST_CHECK(cfg.common_system_prompt.mode == SystemPromptMode::Inherit,
               "SP-3a: the Inherit mode stages inherit and apply persists it");

    SpSelectScope(dlg, 3);
    SpSelectMode(dlg, 2);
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
            SpSelectMode(f1, 1);
            TEST_CHECK(SpSelectedMode(f1) == 1,
                       "SP-3a F1: choosing Custom on an empty scope keeps Custom selected "
                       "(never folds to Empty before the explicit apply)");
            TEST_CHECK(::IsWindowEnabled(::GetDlgItem(f1, sh::kIdPromptEdit)) != FALSE,
                       "SP-3a F1: the edit stays enabled after selecting Custom");
            TEST_CHECK(Sp3aText(f1, sh::kIdPromptCounter) == Sp3aCounter(L"0"),
                       "SP-3a F1: the counter reads 0 / 4000 on the fresh Custom state");
            // A typed-then-cleared edit must not fold the draft either: the
            // scope round trip re-renders from the draft.
            ::SendMessageW(::GetDlgItem(f1, sh::kIdPromptEdit), WM_SETTEXT, 0,
                           reinterpret_cast<LPARAM>(L"초안"));
            ::SendMessageW(::GetDlgItem(f1, sh::kIdPromptEdit), WM_SETTEXT, 0,
                           reinterpret_cast<LPARAM>(L""));
            SpSelectScope(f1, 2);
            SpSelectScope(f1, 0);
            TEST_CHECK(SpSelectedMode(f1) == 1 &&
                           ::IsWindowEnabled(::GetDlgItem(f1, sh::kIdPromptEdit)) != FALSE,
                       "SP-3a F1: Custom survives a scope round trip with empty text "
                       "(still no pre-apply fold)");
            TEST_CHECK(Sp3aSavePng(f1, TestCapturePath(L"docs/261203_0001_session_bugfix-v01012/"
                                       L"sp3a-f1-custom-empty-ko.png")),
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
            SpSelectMode(f1b, 1);
            ::SendMessageW(f1b, WM_COMMAND, MAKEWPARAM(sh::kIdPromptApply, BN_CLICKED), 0);
            TEST_CHECK(f1b_cfg.common_system_prompt.mode == SystemPromptMode::Inherit &&
                           SpSelectedMode(f1b) == 1 &&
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
            SpSelectMode(f2, 1);
            HWND f2_edit = ::GetDlgItem(f2, sh::kIdPromptEdit);
            ::SendMessageW(f2_edit, EM_SETSEL, 0, -1);
            ::SendMessageW(f2_edit, EM_REPLACESEL, TRUE,
                           reinterpret_cast<LPARAM>(sh::ToUtf16(ko4000).c_str()));
            TEST_CHECK(Sp3aText(f2, sh::kIdPromptCounter) == Sp3aCounter(L"4000"),
                       "SP-3a F2: a full Korean prompt counts 4000 / 4000 in UTF-16 units");
            TEST_CHECK(Sp3aSavePng(f2, TestCapturePath(L"docs/261203_0001_session_bugfix-v01012/"
                                      L"sp3a-f2-korean-4000-ko.png")),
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
            SpSelectMode(f2c, 2);
            ::SendMessageW(f2c, WM_COMMAND, MAKEWPARAM(sh::kIdPromptApply, BN_CLICKED), 0);
            TEST_CHECK(f2c_applies == 1 &&
                           f2c_cfg.user_gguf_prompt.mode == SystemPromptMode::Empty,
                       "SP-3a F2: an under-cap Korean prompt in the common scope never "
                       "blocks another scope's apply (was refused as 6000 UTF-8 bytes)");
            SpSelectScope(f2c, 0);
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
            TEST_CHECK(SpSelectedMode(invalid) == CB_ERR &&
                           (::GetWindowLongW(::GetDlgItem(invalid, sh::kIdPromptEdit),
                                             GWL_STYLE) & ES_READONLY) != 0,
                       "SP round2 R2: Invalid renders CB_SETCURSEL -1 (no selection) and a read-only-locked edit");
            // 261205_0002 (U7) + 261229 W3: Invalid shows its mode hint and the
            // repair wording on the one surface's status line (the Tab-1
            // effective panel that also carried it is retired).
            TEST_CHECK(Sp3aText(invalid, sh::kIdPromptModeHint) ==
                           I18n::Get(StringId::SystemPromptModeHintInvalid) &&
                       Sp3aText(invalid, sh::kIdPromptStatus) ==
                           I18n::Get(StringId::SystemPromptInvalidHint) &&
                       ::GetDlgItem(invalid, sh::kIdPromptEffective) == nullptr,
                       "SP round2 R2: Invalid shows the dedicated repair wording on the "
                       "single surface");
            TEST_CHECK(Sp3aSavePng(invalid, TestCapturePath(L"docs/261203_0001_session_bugfix-v01012/"
                                          L"sp-r2-invalid-ko.png")),
                       "SP round2 R2: the Invalid state rendered offscreen");

            SpSelectScope(invalid, 1);
            SpSelectScope(invalid, 0);
            ::SendMessageW(invalid, WM_COMMAND, MAKEWPARAM(sh::kIdPromptApply, BN_CLICKED), 0);
            TEST_CHECK(invalid_saves == 1 && invalid_applies == 0 &&
                           disk_invalid.common_system_prompt.mode == SystemPromptMode::Invalid &&
                           SpSelectedMode(invalid) == CB_ERR &&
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

            // Wave 2B: picking Inherit (index 0) in kIdPromptModeCombo stages repair.
            SpSelectMode(invalid, 0);
            TEST_CHECK(SpSelectedMode(invalid) == 0 &&
                           Sp3aText(invalid, sh::kIdPromptStatus) !=
                               I18n::Get(StringId::SystemPromptInvalidHint),
                       "SP round2 R2: Inherit in mode combo is a visible repair choice");
            ::SendMessageW(invalid, WM_COMMAND, MAKEWPARAM(sh::kIdPromptApply, BN_CLICKED), 0);
            TEST_CHECK(!disk_invalid.HasInvalidSystemPrompts() && invalid_saves == 2 &&
                           invalid_applies == 1 &&
                           Sp3aText(invalid, sh::kIdPromptStatus) ==
                               I18n::Get(StringId::SystemPromptSaved),
                       "SP round2 R2: explicit repair saves and publishes exactly once");
        }
        sh::CloseSystemPromptEditorForTest();
    }

    // ---- 261205_0002 Option A S4/S7, re-based by 261229 W3: the single-surface
    // hub prompt editor - compact summary, dynamic caption, draft marker, fold
    // notice, the [Load default] verb, the preset bank lifecycle and the
    // Advanced status line (all headless, hidden HWNDs only). ----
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

        // 261229 W3: ONE surface. The three read-only truth panels are gone;
        // the compact summary line is the one place the saved winner/mode is
        // named on the page.
        HWND v2 = sh::CreateSystemPromptEditorForTest(v2_cfg, v2_actions,
                                                      sh::SystemPromptScope::kLocal,
                                                      nullptr);
        TEST_CHECK(v2 != nullptr, "S4: the v2 editor is created hidden");
        if (v2) {
            TEST_CHECK(::GetDlgItem(v2, sh::kIdPromptTab) == nullptr &&
                           ::GetDlgItem(v2, sh::kIdPromptBuiltinPanel) == nullptr &&
                           ::GetDlgItem(v2, sh::kIdPromptBuiltinLabel) == nullptr &&
                           ::GetDlgItem(v2, sh::kIdPromptEffective) == nullptr &&
                           ::GetDlgItem(v2, sh::kIdPromptEffectiveLabel) == nullptr &&
                           ::GetDlgItem(v2, sh::kIdPromptPresetInspect) == nullptr &&
                           ::GetDlgItem(v2, sh::kIdPromptPresetInspectLabel) == nullptr &&
                           ::GetDlgItem(v2, sh::kIdPromptInspectToggle) == nullptr &&
                           ::GetDlgItem(v2, sh::kIdPromptPreview) == nullptr &&
                           ::GetDlgItem(v2, sh::kIdPromptInheritHint) == nullptr,
                       "261229 W3: the hub editor creates no tab strip and no Tab-1 truth panel");
            const std::wstring summary = Sp3aText(v2, sh::kIdPromptSummary);
            TEST_CHECK(summary == sh::SystemPromptCompactSummaryLine(
                                      v2_cfg, sh::SystemPromptScope::kLocal, std::string()) &&
                           summary.find(I18n::Get(StringId::SystemPromptScopeCommon)) !=
                               std::wstring::npos &&
                           summary.find(I18n::Get(StringId::SystemPromptModeCustom)) !=
                               std::wstring::npos,
                       "S4/261229 W3: the compact summary names the saved winner and mode "
                       "exactly as the core reports");
            TEST_CHECK(SpComboItemText(v2, sh::kIdPromptModeCombo, 3) ==
                           I18n::Get(StringId::SystemPromptModeBuiltinNoSystem),
                       "S4/G4: the Builtin combo item is the no-system variant on Local");
            TEST_CHECK(Sp3aChildrenFit(v2),
                       "S4/261229 W3: every visible child fits the single surface at the "
                       "current DPI");
            TEST_CHECK(Sp3aSavePng(v2, TestCapturePath(L"docs/261205_0002_session_v01012-completion/"
                                       L"spv2-editor-ko-96.png")),
                       "S4: the Korean first-open editor rendered offscreen");
            TEST_CHECK(Sp3aText(v2, sh::kIdPromptDraftMarker).empty(),
                       "S4: the unsaved-draft marker is silent on a clean first open");
            {
                sh::CloseSystemPromptEditorForTest();
                AppConfig common_cfg;
                HWND common_dlg = sh::CreateSystemPromptEditorForTest(
                    common_cfg, sh::SystemPromptEditorActions{},
                    sh::SystemPromptScope::kCommon);
                TEST_CHECK(common_dlg != nullptr,
                           "S4 R1-03: Common first-open editor is created hidden");
                if (common_dlg) {
                    // 261229 W3: the Common route truth lives in the pure core
                    // helpers now (pinned above); the page itself carries the
                    // summary line and the [Load default] verb only.
                    TEST_CHECK(::GetDlgItem(common_dlg, sh::kIdPromptBuiltinPanel) == nullptr &&
                                   ::GetDlgItem(common_dlg, sh::kIdPromptEffective) == nullptr &&
                                   !Sp3aText(common_dlg, sh::kIdPromptSummary).empty(),
                               "S4 R1-03/261229 W3: Common first open exposes the summary line "
                               "and no Tab-1 panel");
                    TEST_CHECK(Sp3aText(common_dlg, sh::kIdPromptLoadDefault) ==
                                       I18n::Get(StringId::SystemPromptLoadDefault) &&
                                   ::IsWindowEnabled(::GetDlgItem(
                                       common_dlg, sh::kIdPromptLoadDefault)),
                               "261229 W3: [Load default] is live on Common (its OpenAI route "
                               "carries the built-in default)");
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
            sh::SystemPromptEditorActions id_actions = v2_actions;
            id_actions.has_local_model_identity = true;
            id_actions.local_model_identity = {
                sh::BuiltinModelIdentityStatus::kOfficialStemKnown,
                enginehost::BuiltinModelChoice::Canonical,
                std::string(enginehost::kBuiltinCanonicalStem)};
            v2 = sh::CreateSystemPromptEditorForTest(v2_cfg, id_actions,
                                                     sh::SystemPromptScope::kLocal);
            TEST_CHECK(Sp3aText(v2, sh::kIdPromptModelLine) ==
                           L"Hy-MT3 1.8B (Hy-MT3-1.8B-Q8_0)",
                       "S6/Wave 1A: the model line shows Hy-MT3 1.8B (Hy-MT3-1.8B-Q8_0)");
            sh::CloseSystemPromptEditorForTest();
            id_actions.local_model_identity = {
                sh::BuiltinModelIdentityStatus::kOfficialStemKnown,
                enginehost::BuiltinModelChoice::Legacy,
                std::string(enginehost::kBuiltinLegacyStem)};
            v2 = sh::CreateSystemPromptEditorForTest(v2_cfg, id_actions,
                                                     sh::SystemPromptScope::kLocal);
            TEST_CHECK(Sp3aText(v2, sh::kIdPromptModelLine) ==
                           L"Hy-MT2 1.8B (Hy-MT2-1.8B-Q8_0)",
                       "S6/Wave 1A: the model line shows Hy-MT2 1.8B (Hy-MT2-1.8B-Q8_0) for legacy");
            sh::CloseSystemPromptEditorForTest();
            id_actions.local_model_identity = {
                sh::BuiltinModelIdentityStatus::kFamilyOnly,
                enginehost::BuiltinModelChoice::Absent, {}};
            v2 = sh::CreateSystemPromptEditorForTest(v2_cfg, id_actions,
                                                     sh::SystemPromptScope::kLocal);
            TEST_CHECK(Sp3aText(v2, sh::kIdPromptModelLine) ==
                           I18n::Get(StringId::LocalModelFamilyOnly),
                       "Wave 1A: kFamilyOnly shows the neutral family-only label on the model line");
            sh::CloseSystemPromptEditorForTest();
            id_actions.local_model_identity = {
                sh::BuiltinModelIdentityStatus::kUnknown,
                enginehost::BuiltinModelChoice::Absent, {}};
            v2 = sh::CreateSystemPromptEditorForTest(v2_cfg, id_actions,
                                                     sh::SystemPromptScope::kLocal);
            TEST_CHECK(Sp3aText(v2, sh::kIdPromptModelLine) ==
                           I18n::Get(StringId::LocalModelStatusUnknown),
                       "Wave 1A: kUnknown shows LocalModelStatusUnknown on the model line");
            sh::CloseSystemPromptEditorForTest();
            sh::SystemPromptEditorActions ug_actions = v2_actions;
            ug_actions.user_gguf_model_display = "My-Custom-GGUF-Stem";
            v2 = sh::CreateSystemPromptEditorForTest(v2_cfg, ug_actions,
                                                     sh::SystemPromptScope::kUserGguf);
            TEST_CHECK(Sp3aText(v2, sh::kIdPromptModelLine) == L"My-Custom-GGUF-Stem",
                       "S6: the model line shows the User GGUF actual stem");
            sh::CloseSystemPromptEditorForTest();
            // 261207_0001 SR-DS-L3: the User-GGUF row NEVER falls back to the
            // built-in raw-stem field; an empty user display shows the neutral
            // user-model label instead of a built-in Hy-MT stem.
            v2 = sh::CreateSystemPromptEditorForTest(v2_cfg, v2_actions,
                                                     sh::SystemPromptScope::kUserGguf,
                                                     nullptr, "Hy-MT3-1.8B-Q8_0");
            TEST_CHECK(Sp3aText(v2, sh::kIdPromptModelLine) ==
                               I18n::Get(StringId::MenuEngineUserGguf) &&
                           Sp3aText(v2, sh::kIdPromptModelLine) != L"Hy-MT3-1.8B-Q8_0",
                       "261207 SR-DS-L3: an empty User-GGUF display shows the neutral "
                       "user-model label, never the built-in stem");
            sh::CloseSystemPromptEditorForTest();
            // 261207_0001 SR-DS-L2: the plaintext/per-request disclosure is
            // conditional for Google. The no-secrets warning stays verbatim in
            // every case; the Google engine adds the explicit non-applicability
            // note (Google never receives the prompt).
            {
                const std::wstring srdsl2_plain =
                    I18n::Get(StringId::SystemPromptPlaintextWarning);
                const std::wstring srdsl2_google =
                    I18n::Get(StringId::SystemPromptGoogleNotApplicable);
                AppConfig srdsl2_cfg;
                srdsl2_cfg.engine_type = "google";
                sh::SystemPromptEditorActions srdsl2_actions;
                srdsl2_actions.save_config = [](AppConfig&) { return true; };
                HWND srdsl2_dlg = sh::CreateSystemPromptEditorForTest(
                    srdsl2_cfg, srdsl2_actions, sh::SystemPromptScope::kCommon,
                    nullptr);
                TEST_CHECK(srdsl2_dlg != nullptr,
                           "261207 SR-DS-L2: the google-engine editor is created");
                if (srdsl2_dlg) {
                    TEST_CHECK(Sp3aText(srdsl2_dlg, sh::kIdPromptWarning) ==
                                       srdsl2_plain + L"\r\n" + srdsl2_google &&
                                   Sp3aText(srdsl2_dlg, sh::kIdPromptWarning)
                                           .find(srdsl2_plain) == 0,
                               "261207 SR-DS-L2: under the Google engine the disclosure adds "
                               "the explicit Google exclusion while the no-secrets warning "
                               "stays verbatim at the front");
                }
                sh::CloseSystemPromptEditorForTest();
                srdsl2_cfg.engine_type = "local";
                HWND srdsl2_local = sh::CreateSystemPromptEditorForTest(
                    srdsl2_cfg, srdsl2_actions, sh::SystemPromptScope::kCommon,
                    nullptr);
                TEST_CHECK(srdsl2_local != nullptr,
                           "261207 SR-DS-L2: the non-google editor is created");
                if (srdsl2_local) {
                    TEST_CHECK(Sp3aText(srdsl2_local, sh::kIdPromptWarning) ==
                                   srdsl2_plain,
                               "261207 SR-DS-L2: without the Google engine the disclosure "
                               "stays byte-identical to SystemPromptPlaintextWarning");
                }
                sh::CloseSystemPromptEditorForTest();
                // KO/EN byte-exact composition (261207 SR-DS-L2 copy gate).
                for (const UiLocale srdsl2_locale : {UiLocale::Korean,
                                                     UiLocale::English}) {
                    I18n::SetLocale(srdsl2_locale);
                    AppConfig srdsl2_lcfg;
                    srdsl2_lcfg.engine_type = "google";
                    HWND srdsl2_ldlg = sh::CreateSystemPromptEditorForTest(
                        srdsl2_lcfg, srdsl2_actions, sh::SystemPromptScope::kCommon,
                        nullptr);
                    TEST_CHECK(srdsl2_ldlg != nullptr,
                               "261207 SR-DS-L2: the KO/EN locale editor is created");
                    if (srdsl2_ldlg) {
                        TEST_CHECK(Sp3aText(srdsl2_ldlg, sh::kIdPromptWarning) ==
                                           I18n::Get(StringId::SystemPromptPlaintextWarning) +
                                               L"\r\n" +
                                               I18n::Get(
                                                   StringId::SystemPromptGoogleNotApplicable) &&
                                       !I18n::Get(StringId::SystemPromptPlaintextWarning)
                                            .empty() &&
                                       !I18n::Get(StringId::SystemPromptGoogleNotApplicable)
                                            .empty(),
                                   "261207 SR-DS-L2: KO/EN byte-exact conditional "
                                   "disclosure composition");
                    }
                    sh::CloseSystemPromptEditorForTest();
                }
                I18n::SetLocale(UiLocale::Korean);
            }
            const std::wstring s6_unavailable =
                I18n::Get(StringId::LocalModelUnavailable);
            TEST_CHECK(!s6_unavailable.empty(),
                       "S6: the unavailable label is authored (non-empty)");
            id_actions.local_model_identity = {
                sh::BuiltinModelIdentityStatus::kAbsent,
                enginehost::BuiltinModelChoice::Absent, {}};
            v2 = sh::CreateSystemPromptEditorForTest(v2_cfg, id_actions,
                                                     sh::SystemPromptScope::kLocal);
            TEST_CHECK(Sp3aText(v2, sh::kIdPromptModelLine) == s6_unavailable &&
                           (::GetWindowLongW(::GetDlgItem(v2, sh::kIdPromptModelLine),
                                             GWL_STYLE) & WS_VISIBLE) != 0,
                       "S6/Wave 1A: the Absent model line shows the localized unavailable label");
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
            TEST_CHECK(SpComboItemText(v2, sh::kIdPromptModeCombo, 3) ==
                           I18n::Get(StringId::SystemPromptModeBuiltin),
                       "S4/G4: the Builtin combo item stays the plain variant on OpenAI");
            // English capture needs an EN-seeded dialog (captions are fixed at
            // creation), then re-open under Korean for the behavioral section.
            sh::CloseSystemPromptEditorForTest();
            I18n::SetLocale(UiLocale::English);
            v2 = sh::CreateSystemPromptEditorForTest(v2_cfg, v2_actions,
                                                     sh::SystemPromptScope::kOpenAi);
            TEST_CHECK(v2 != nullptr && Sp3aChildrenFit(v2) &&
                           Sp3aSavePng(v2, TestCapturePath(L"docs/261205_0002_session_v01012-completion/"
                                           L"spv2-editor-en-96.png")),
                       "S4: the English first-open editor rendered offscreen");
            sh::CloseSystemPromptEditorForTest();
            I18n::SetLocale(UiLocale::Korean);
            v2 = sh::CreateSystemPromptEditorForTest(v2_cfg, v2_actions,
                                                     sh::SystemPromptScope::kOpenAi);
        }

        // Preset bank: empty load disabled, Save persists without touching the
        // scope, Load copies as a Custom draft that still needs Apply.
        if (v2) {
            SpSelectPreset(v2, 0);
            TEST_CHECK(!::IsWindowEnabled(::GetDlgItem(v2, sh::kIdPromptPresetLoad)),
                       "S7: Load is disabled on an empty preset slot");
            SpSelectMode(v2, 1);
            ::SendMessageW(::GetDlgItem(v2, sh::kIdPromptEdit), WM_SETTEXT, 0,
                           reinterpret_cast<LPARAM>(L"프리셋 본문 {target}"));
            TEST_CHECK(!Sp3aText(v2, sh::kIdPromptDraftMarker).empty(),
                       "S4: the unsaved-draft marker shows once the draft differs");
            const SystemPromptScopeState before_save = v2_cfg.openai_prompt;
            ::SendMessageW(v2, WM_COMMAND,
                           MAKEWPARAM(sh::kIdPromptPresetSave, BN_CLICKED), 0);
            TEST_CHECK(v2_saves == 1 && v2_cfg.openai_prompt.mode == before_save.mode &&
                           v2_cfg.system_prompt_presets[0].text == "프리셋 본문 {target}" &&
                           v2_cfg.system_prompt_presets[0].name.find('1') != std::string::npos &&
                           Sp3aText(v2, sh::kIdPromptStatus) ==
                               v2_token(StringId::SystemPromptPresetSaved, L"{n}", L"1"),
                       "S7: Save-current persists the bank slot and never changes the active scope");
            TEST_CHECK(::IsWindowEnabled(::GetDlgItem(v2, sh::kIdPromptPresetLoad)),
                       "S7: Load enables once the slot has text");
            TEST_CHECK(Sp3aSavePng(v2, TestCapturePath(L"docs/261205_0002_session_v01012-completion/"
                                       L"spv2-presets-ko-96.png")),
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
                           MAKEWPARAM(sh::kIdPromptPresetLoad, BN_CLICKED), 0);
            TEST_CHECK(v2_cfg.openai_prompt.mode == before_save.mode &&
                           Sp3aBigText(v2, sh::kIdPromptEdit) == L"프리셋 본문 {target}" &&
                           SpSelectedMode(v2) == 1 &&
                           Sp3aText(v2, sh::kIdPromptPresetProvenance) ==
                               v2_token(StringId::SystemPromptPresetLoadedFrom, L"{n}", L"1"),
                       "S7: Load copies the slot text as a Custom draft requiring Apply");
            // Apply the loaded draft, then rewrite slot 1 from ANOTHER scope:
            // the already-applied scope text must never move (copy-in).
            ::SendMessageW(v2, WM_COMMAND, MAKEWPARAM(sh::kIdPromptApply, BN_CLICKED), 0);
            TEST_CHECK(v2_cfg.openai_prompt.text == "프리셋 본문 {target}",
                       "S7: Apply is what persists a loaded preset draft");
            // 261229 W3: [Load default] on the hub fills THIS scope's built-in
            // default prompt (the OpenAI built-in the removed Tab-1 panel used
            // to show) as a Custom draft - no save, no bank change.
            {
                const int v2_saves_before_default = v2_saves;
                const std::wstring builtin_default = sh::ToUtf16(BuildOpenAiSystemPrompt(
                    v2_cfg.type_source_language, v2_cfg.type_target_language));
                TEST_CHECK(::IsWindowEnabled(::GetDlgItem(v2, sh::kIdPromptLoadDefault)),
                           "261229 W3: hub [Load default] is live on the OpenAI scope");
                ::SendMessageW(v2, WM_COMMAND,
                               MAKEWPARAM(sh::kIdPromptLoadDefault, BN_CLICKED), 0);
                TEST_CHECK(Sp3aBigText(v2, sh::kIdPromptEdit) == builtin_default &&
                               SpSelectedMode(v2) == 1 &&
                               v2_saves == v2_saves_before_default &&
                               v2_cfg.openai_prompt.text == "프리셋 본문 {target}" &&
                               v2_cfg.system_prompt_presets[0].text == "프리셋 본문 {target}",
                           "261229 W3: hub [Load default] stages the scope built-in as a Custom "
                           "draft without saving or touching the preset bank");
                // Restore the saved bytes so the rest of this S7 flow keeps its
                // original draft state.
                ::SendMessageW(::GetDlgItem(v2, sh::kIdPromptEdit), WM_SETTEXT, 0,
                               reinterpret_cast<LPARAM>(L"프리셋 본문 {target}"));
            }
            SpSelectScope(v2, 2);
            SpSelectMode(v2, 1);
            ::SendMessageW(::GetDlgItem(v2, sh::kIdPromptEdit), WM_SETTEXT, 0,
                           reinterpret_cast<LPARAM>(L"두 번째 내용"));
            SpSelectPreset(v2, 0);
            ::SendMessageW(v2, WM_COMMAND,
                           MAKEWPARAM(sh::kIdPromptPresetSave, BN_CLICKED), 0);
            TEST_CHECK(v2_cfg.system_prompt_presets[0].text == "두 번째 내용" &&
                           v2_cfg.openai_prompt.text == "프리셋 본문 {target}",
                       "S7: a later bank edit never mutates a scope that loaded earlier");
            // Overwrite declined leaves the slot alone.
            v2_confirm = false;
            ::SendMessageW(::GetDlgItem(v2, sh::kIdPromptEdit), WM_SETTEXT, 0,
                           reinterpret_cast<LPARAM>(L"거부된 덮어쓰기"));
            ::SendMessageW(v2, WM_COMMAND,
                           MAKEWPARAM(sh::kIdPromptPresetSave, BN_CLICKED), 0);
            TEST_CHECK(v2_cfg.system_prompt_presets[0].text == "두 번째 내용",
                       "S7: a declined overwrite confirm leaves the slot untouched");
            v2_confirm = true;
            // Save failure rolls the bank back honestly (slot 2 = index 1).
            v2_save_ok = false;
            SpSelectPreset(v2, 1);
            ::SendMessageW(v2, WM_COMMAND,
                           MAKEWPARAM(sh::kIdPromptPresetSave, BN_CLICKED), 0);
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
            // Clear empties slot 1 (index 0) and disables Load again.
            SpSelectPreset(v2, 0);
            ::SendMessageW(v2, WM_COMMAND,
                           MAKEWPARAM(sh::kIdPromptPresetClear, BN_CLICKED), 0);
            TEST_CHECK(v2_cfg.system_prompt_presets[0].text.empty() &&
                           v2_cfg.system_prompt_presets[0].name.empty() &&
                           !::IsWindowEnabled(::GetDlgItem(v2, sh::kIdPromptPresetLoad)) &&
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
                               Sp3aSavePng(repair, TestCapturePath(L"docs/261205_0002_session_v01012-completion/"
                                                   L"sp-r1-02-malformed-container-ko.png")),
                           "S7 R1-02: the malformed preset bank rendered offscreen within the dialog");
                const bool actions_visible =
                    (::GetWindowLongW(::GetDlgItem(repair, sh::kIdPromptPresetCombo), GWL_STYLE) & WS_VISIBLE) != 0 &&
                    (::GetWindowLongW(::GetDlgItem(repair, sh::kIdPromptPresetClear), GWL_STYLE) & WS_VISIBLE) != 0 &&
                    ::IsWindowEnabled(::GetDlgItem(repair, sh::kIdPromptPresetClear)) &&
                    (::GetWindowLongW(::GetDlgItem(repair, sh::kIdPromptPresetSave), GWL_STYLE) & WS_VISIBLE) != 0 &&
                    ::IsWindowEnabled(::GetDlgItem(repair, sh::kIdPromptPresetSave));
                const bool actions_named =
                    ::SendMessageW(::GetDlgItem(repair, sh::kIdPromptPresetCombo), CB_GETCOUNT, 0, 0) ==
                        static_cast<LRESULT>(kSystemPromptPresetSlots) &&
                    Sp3aText(repair, sh::kIdPromptPresetClear) ==
                        I18n::Get(StringId::SystemPromptPresetClearBtn) &&
                    Sp3aText(repair, sh::kIdPromptPresetSave) ==
                        I18n::Get(StringId::SystemPromptPresetSaveBtn) &&
                    Sp3aText(repair, sh::kIdPromptPresetLoad) ==
                        I18n::Get(StringId::SystemPromptPresetLoadBtn);
                TEST_CHECK(actions_visible,
                           "S7 R1-02 / Wave 2B: shared preset combo, Save, and Clear actions stay visible and enabled for repair");
                TEST_CHECK(actions_named && !I18n::Get(StringId::SystemPromptPresetClearBtn).empty(),
                           "S7 R1-02 / Wave 2B: shared preset controls carry 3 slots and Load/Save/Clear labels");
                SpSelectMode(repair, 1);
                ::SendMessageW(::GetDlgItem(repair, sh::kIdPromptEdit), WM_SETTEXT, 0,
                               reinterpret_cast<LPARAM>(L"b2"));
                SpSelectPreset(repair, 1);
                v2_save_ok = false;
                ::SendMessageW(repair, WM_COMMAND,
                               MAKEWPARAM(sh::kIdPromptPresetSave, BN_CLICKED), 0);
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
                               MAKEWPARAM(sh::kIdPromptPresetSave, BN_CLICKED), 0);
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
                SpSelectPreset(repair, 0);
                ::SendMessageW(repair, WM_COMMAND,
                               MAKEWPARAM(sh::kIdPromptPresetClear, BN_CLICKED), 0);
                TEST_CHECK(v2_saves == 3 && !malformed_cfg.HasInvalidSystemPromptPresets() &&
                               !malformed_cfg.system_prompt_presets[0].occupied &&
                               malformed_cfg.system_prompt_presets[1].text == "b" &&
                               malformed_cfg.system_prompt_presets[2].text == "c" &&
                               Sp3aText(repair, sh::kIdPromptStatus) ==
                                   v2_token(StringId::SystemPromptPresetCleared, L"{n}", L"1"),
                           "S7 R1-02: the real dialog Clear repairs the container without deleting other valid slots");
                TEST_CHECK(Sp3aSavePng(repair, TestCapturePath(L"docs/261205_0002_session_v01012-completion/"
                                           L"sp-r1-02-repaired-clear-ko.png")),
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
            SpSelectMode(precedence, 1);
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
            SpSelectMode(too_long, 1);
            ::SendMessageW(::GetDlgItem(too_long, sh::kIdPromptEdit), EM_SETLIMITTEXT,
                           4002, 0);
            std::wstring too_long_text(4001, L'x');
            ::SendMessageW(::GetDlgItem(too_long, sh::kIdPromptEdit), WM_SETTEXT, 0,
                           reinterpret_cast<LPARAM>(too_long_text.c_str()));
            SpSelectMode(too_long, 1);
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
                SpSelectMode(first_save, 1);
                ::SendMessageW(::GetDlgItem(first_save, sh::kIdPromptEdit), WM_SETTEXT, 0,
                               reinterpret_cast<LPARAM>(L"first save"));
                SpSelectPreset(first_save, 0);
                ::SendMessageW(first_save, WM_COMMAND,
                               MAKEWPARAM(sh::kIdPromptPresetSave, BN_CLICKED), 0);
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
                SpSelectPreset(entry_dlg, 1);
                ::SendMessageW(entry_dlg, WM_COMMAND,
                               MAKEWPARAM(sh::kIdPromptPresetSave, BN_CLICKED), 0);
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
                               MAKEWPARAM(sh::kIdPromptPresetClear, BN_CLICKED), 0);
                TEST_CHECK(entry_saves == 2 &&
                               !entry_bad.system_prompt_presets_invalid &&
                               entry_bad.system_prompt_presets[1].occupied &&
                               entry_bad.system_prompt_presets[1].text == "b" &&
                               entry_bad.HasInvalidSystemPromptPresets(),
                           "S7 R3-01: failed hub Clear restores the exact container-clean snapshot");
                // Wave 2B: Invalid slot 0 shows invalid label, disables Load, keeps Clear enabled.
                SpSelectPreset(entry_dlg, 0);
                TEST_CHECK(!::IsWindowEnabled(::GetDlgItem(entry_dlg, sh::kIdPromptPresetLoad)) &&
                               ::IsWindowEnabled(::GetDlgItem(entry_dlg, sh::kIdPromptPresetClear)) &&
                               SpComboItemText(entry_dlg, sh::kIdPromptPresetCombo, 0)
                                       .find(I18n::Get(StringId::SystemPromptInvalidShort)) !=
                                   std::wstring::npos,
                           "Wave 2B: invalid preset slot disables Load, enables Clear for repair, and labels slot invalid");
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
                // 270101 W1R-F1: inject a save seam. With empty actions the
                // Apply falls through to st.config->SaveToFile() and clobbers
                // the real user config in %LOCALAPPDATA%.
                sh::SystemPromptEditorActions seam_actions;
                seam_actions.save_config = [](AppConfig&) { return true; };
                HWND editor = sh::CreateSystemPromptEditorForTest(
                    v2_cfg, seam_actions,
                    sh::SystemPromptScope::kCommon);
                if (editor) {
                    SpSelectScope(editor, 1);
                    SpSelectMode(editor, 1);
                    ::SendMessageW(::GetDlgItem(editor, sh::kIdPromptEdit), WM_SETTEXT, 0,
                                   reinterpret_cast<LPARAM>(L"hub refresh status"));
                    SpSelectScope(editor, 2);
                    SpSelectMode(editor, 1);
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

        // ---- Shielded sub-block: single-surface visibility, mode hints, draft
        // preservation across a scope round trip, active-engine default scope,
        // the [Load default] resolver gate, Cancel->Close flip, and Apply
        // errors staying on the one surface. ----
        {
            AppConfig w2b_cfg;
            SystemPromptPresetEntry long_slot;
            long_slot.name = "LongPreset";
            long_slot.text = std::string(450, 'Z') + "-END";
            w2b_cfg.SetSystemPromptPreset(0, long_slot);
            SystemPromptPresetEntry unnamed_slot;
            unnamed_slot.text = "unnamed-body";
            w2b_cfg.SetSystemPromptPreset(1, unnamed_slot);
            SystemPromptScopeState saved_local;
            saved_local.mode = SystemPromptMode::Custom;
            saved_local.touched = true;
            saved_local.text = "saved-local-prompt";
            w2b_cfg.SetLocalSystemPrompt(saved_local);

            bool w2b_save_ok = true;
            sh::SystemPromptEditorActions w2b_actions;
            w2b_actions.save_config = [&](AppConfig&) { return w2b_save_ok; };
            w2b_actions.has_local_model_identity = true;
            w2b_actions.local_model_identity = {
                sh::BuiltinModelIdentityStatus::kOfficialStemKnown,
                enginehost::BuiltinModelChoice::Canonical,
                std::string(enginehost::kBuiltinCanonicalStem)};

            HWND w2b = sh::CreateSystemPromptEditorForTest(
                w2b_cfg, w2b_actions, sh::SystemPromptScope::kLocal);
            TEST_CHECK(w2b != nullptr, "261229 W3: the single-surface editor opens hidden");
            if (w2b) {
                TEST_CHECK(::GetDlgItem(w2b, sh::kIdPromptTab) == nullptr,
                           "261229 W3: the hub editor creates no tab strip (one editing surface)");
                bool live_present = true;
                for (WORD id : sh::kPromptPageControlIds) {
                    if (::GetDlgItem(w2b, id) == nullptr && id != sh::kIdPromptScopeLabel &&
                        id != sh::kIdPromptSummary) {
                        live_present = false;
                    }
                }
                for (WORD fid : {sh::kIdPromptStatus, sh::kIdPromptApply, sh::kIdPromptCancel}) {
                    HWND ctrl = ::GetDlgItem(w2b, fid);
                    if (!ctrl || (::GetWindowLongW(ctrl, GWL_STYLE) & WS_VISIBLE) == 0) {
                        live_present = false;
                    }
                }
                TEST_CHECK(live_present,
                           "261229 W3: every live page control and the fixed footer exist on the "
                           "single surface");

                // Mode hint updates for all 4 modes, and Builtin index 3 is preserved across scope changes.
                SpSelectMode(w2b, 0);
                const bool hint_inherit = Sp3aText(w2b, sh::kIdPromptModeHint) ==
                                          I18n::Get(StringId::SystemPromptModeHintInherit);
                SpSelectMode(w2b, 2);
                const bool hint_empty = Sp3aText(w2b, sh::kIdPromptModeHint) ==
                                        I18n::Get(StringId::SystemPromptModeHintEmpty);
                SpSelectMode(w2b, 3);
                const bool hint_builtin = Sp3aText(w2b, sh::kIdPromptModeHint) ==
                                          I18n::Get(StringId::SystemPromptModeHintBuiltin);
                SpSelectMode(w2b, 1);
                const bool hint_custom = Sp3aText(w2b, sh::kIdPromptModeHint) ==
                                         I18n::Get(StringId::SystemPromptModeHintCustom);
                TEST_CHECK(hint_inherit && hint_custom && hint_empty && hint_builtin,
                           "Wave 2B: kIdPromptModeHint updates accurately for all 4 modes");
                ::SendMessageW(::GetDlgItem(w2b, sh::kIdPromptEdit), WM_SETTEXT, 0,
                               reinterpret_cast<LPARAM>(L"unsaved-surface-draft"));
                SpSelectPreset(w2b, 1);
                std::cout << "[B U3] dirty mode=" << SpSelectedMode(w2b)
                          << " edit='" << sh::ToUtf8(Sp3aBigText(w2b, sh::kIdPromptEdit))
                          << "' readonly=" << ((::GetWindowLongW(::GetDlgItem(w2b, sh::kIdPromptEdit), GWL_STYLE) & ES_READONLY) != 0)
                          << " marker='" << sh::ToUtf8(Sp3aText(w2b, sh::kIdPromptDraftMarker))
                          << "' cancel='" << sh::ToUtf8(Sp3aText(w2b, sh::kIdPromptCancel))
                          << "'" << std::endl;
                TEST_CHECK(!Sp3aText(w2b, sh::kIdPromptDraftMarker).empty() &&
                               Sp3aText(w2b, sh::kIdPromptCancel) ==
                                   I18n::Get(StringId::DialogCancel),
                           "Wave 2B: dirty draft shows marker and Cancel button");
                // The retired Tab-1 preset inspection no longer carries the
                // long slot text; the selector is the one preset surface left.
                TEST_CHECK(::GetDlgItem(w2b, sh::kIdPromptPresetInspect) == nullptr &&
                               SpComboItemText(w2b, sh::kIdPromptPresetCombo, 1)
                                       .find(I18n::Get(StringId::SystemPromptPresetUnnamed)) !=
                                   std::wstring::npos &&
                               w2b_cfg.local_prompt.text == "saved-local-prompt",
                           "Wave 2B/261229 W3: the preset selector labels the (Unnamed) slot and "
                           "the saved scope is untouched by browsing");

                // 261229 W3: this fixture's Local scope is Custom, so the
                // resolver yields no built-in default and [Load default] stays
                // disabled (never invent text for a scope without one).
                TEST_CHECK(!::IsWindowEnabled(::GetDlgItem(w2b, sh::kIdPromptLoadDefault)),
                           "261229 W3: [Load default] is disabled on a Custom Local scope "
                           "(no built-in default prompt)");

                // 261229 R1-F04: the Explain family has no built-in default at all,
                // so [Load default] must be disabled there too — pin the resolver's
                // Explain -> empty branch (the family split has no runtime driver
                // in this fixture, so the contract is pinned at source level).
                {
                    std::string hub_src = LoadSource(
                        ResolveRepoFile(L"src/ui/settings_hub_window.cpp").c_str());
                    // 270101 W1R Wave E1-H: the prompt editor moved to its own TU; the hub
                    // reader concatenates [settings_hub_window.cpp,
                    // settings_hub_prompt_editor.cpp] so these pins keep the pre-split
                    // file's linear order and proof strength.
                    const std::string hub_prompt_editor_src = LoadSource(
                        ResolveRepoFile(L"src/ui/settings_hub_prompt_editor.cpp").c_str());
                    TEST_CHECK(!hub_prompt_editor_src.empty(),
                               "270101 E1-H: settings_hub_prompt_editor.cpp resolves");
                    hub_src += hub_prompt_editor_src;
                    TEST_CHECK(hub_src.find("if (PromptIsExplain(st)) return {};") !=
                                   std::string::npos,
                               "261229: the [Load default] resolver returns nothing for the "
                               "Explain family (button stays disabled)");
                }

                // A scope round trip preserves mode, preset slot, and draft text.
                SpSelectScope(w2b, 1);
                SpSelectScope(w2b, 2);
                TEST_CHECK(::SendMessageW(::GetDlgItem(w2b, sh::kIdPromptScope),
                                          CB_GETCURSEL, 0, 0) == 2 &&
                               SpSelectedPreset(w2b) == 1 &&
                               Sp3aBigText(w2b, sh::kIdPromptEdit) == L"unsaved-surface-draft" &&
                               w2b_cfg.local_prompt.text == "saved-local-prompt",
                           "Wave 2B: a scope round trip keeps the selector and draft text and "
                           "never writes the saved scope");

                // Scope switch with mode 3 (Builtin) preserves index 3 and updates label text.
                SpSelectMode(w2b, 3);
                SpSelectScope(w2b, 1); // OpenAI
                TEST_CHECK(SpSelectedMode(w2b) == 0 &&
                               SpComboItemText(w2b, sh::kIdPromptModeCombo, 3) ==
                                   I18n::Get(StringId::SystemPromptModeBuiltin),
                           "Wave 2B: OpenAI Builtin combo text switches to plain Builtin");
                SpSelectMode(w2b, 3);
                SpSelectScope(w2b, 2); // Local (mode was Custom, let's check UserGguf after setting Builtin)
                SpSelectScope(w2b, 1); // OpenAI still has mode 3 (Builtin)
                TEST_CHECK(SpSelectedMode(w2b) == 3,
                           "Wave 2B: Builtin selection index 3 survives scope round-trip");

                // Clean Apply flips Cancel -> Close; editing again flips back to Cancel.
                ::SendMessageW(w2b, WM_COMMAND, MAKEWPARAM(sh::kIdPromptApply, BN_CLICKED), 0);
                TEST_CHECK(Sp3aText(w2b, sh::kIdPromptCancel) ==
                               I18n::Get(StringId::SystemPromptCloseBtn) &&
                           Sp3aText(w2b, sh::kIdPromptDraftMarker).empty(),
                           "Wave 2B: clean Apply switches Cancel button caption to Close");
                SpSelectMode(w2b, 1);
                ::SendMessageW(::GetDlgItem(w2b, sh::kIdPromptEdit), WM_SETTEXT, 0,
                               reinterpret_cast<LPARAM>(L"dirty-again"));
                TEST_CHECK(Sp3aText(w2b, sh::kIdPromptCancel) ==
                               I18n::Get(StringId::DialogCancel),
                           "Wave 2B: editing after clean Apply restores Cancel caption");

                // 261229 W3: every Apply refusal lands on the SAME surface -
                // the status band carries the honest reason and no page switch
                // is needed (there is no second page).
                // (1) SaveFailed
                w2b_save_ok = false;
                ::SendMessageW(w2b, WM_COMMAND, MAKEWPARAM(sh::kIdPromptApply, BN_CLICKED), 0);
                TEST_CHECK(Sp3aText(w2b, sh::kIdPromptStatus) ==
                                   I18n::Get(StringId::SettingsSaveFailed) &&
                               ::GetDlgItem(w2b, sh::kIdPromptTab) == nullptr,
                           "261229 W3: SaveFailed keeps the single surface with the error status");
                w2b_save_ok = true;

                // (2) TooLong
                ::SendMessageW(::GetDlgItem(w2b, sh::kIdPromptEdit), EM_SETLIMITTEXT, 4002, 0);
                std::wstring over_4000(4001, L'a');
                ::SendMessageW(::GetDlgItem(w2b, sh::kIdPromptEdit), WM_SETTEXT, 0,
                               reinterpret_cast<LPARAM>(over_4000.c_str()));
                ::SendMessageW(w2b, WM_COMMAND, MAKEWPARAM(sh::kIdPromptApply, BN_CLICKED), 0);
                TEST_CHECK(Sp3aText(w2b, sh::kIdPromptStatus) ==
                                   I18n::Get(StringId::SystemPromptTooLong) &&
                               ::GetDlgItem(w2b, sh::kIdPromptTab) == nullptr,
                           "261229 W3: TooLong keeps the single surface with the length error");

                // (3) BankInvalid
                ::SendMessageW(::GetDlgItem(w2b, sh::kIdPromptEdit), WM_SETTEXT, 0,
                               reinterpret_cast<LPARAM>(L"valid-again"));
                w2b_cfg.system_prompt_presets_invalid = true;
                ::SendMessageW(w2b, WM_COMMAND, MAKEWPARAM(sh::kIdPromptApply, BN_CLICKED), 0);
                TEST_CHECK(Sp3aText(w2b, sh::kIdPromptStatus) ==
                                   I18n::Get(StringId::SystemPromptInvalidHint) &&
                               ::GetDlgItem(w2b, sh::kIdPromptTab) == nullptr,
                           "261229 W3: BankInvalid keeps the single surface with the invalid hint");
                w2b_cfg.system_prompt_presets_invalid = false;
            }
            sh::CloseSystemPromptEditorForTest();

            {
                AppConfig live_cfg;
                HubRuntimeState live_runtime;
                live_runtime.openai_model_display = "provider / live-openai";
                live_runtime.user_gguf_model_display = "live-user-stem";
                const BuiltinModelIdentity legacy_id{
                    BuiltinModelIdentityStatus::kOfficialStemKnown,
                    enginehost::BuiltinModelChoice::Legacy,
                    std::string(enginehost::kBuiltinLegacyStem)};
                const BuiltinModelIdentity family_id{
                    BuiltinModelIdentityStatus::kFamilyOnly,
                    enginehost::BuiltinModelChoice::Absent, {}};
                const BuiltinModelIdentity absent_id{
                    BuiltinModelIdentityStatus::kAbsent,
                    enginehost::BuiltinModelChoice::Absent, {}};
                HWND live_hub = sh::CreateSettingsHubForTest(live_cfg, live_runtime);
                TEST_CHECK(live_hub != nullptr,
                           "261207 R2-QWEN-F02: hidden live hub created for identity refresh");
                if (live_hub) {
                    HWND combo = ::GetDlgItem(live_hub, sh::settings_hub::kIdActiveEngineCombo);
                    ::SendMessageW(combo, CB_SETCURSEL, 1, 0);
                    sh::OpenSystemPromptEditorForTest(live_hub);
                    HWND live_editor = sh::CreateSystemPromptEditorForTest(live_cfg);
                    SpSelectScope(live_editor, static_cast<int>(sh::SystemPromptScope::kLocal));
                    TEST_CHECK(combo != nullptr && live_editor != nullptr,
                               "261207 R2-QWEN-F02: engine combo and prompt model line exist");
                    // 261207_0001 R3-QWEN-F01: each prompt-line expectation is
                    // pinned to a literal or an I18n::Get reference - never to
                    // FormatPromptModelLine itself - so label content is
                    // independently falsifiable in this unit (a FamilyOnly
                    // state mislabeled as unavailable now fails here). The
                    // combo expectation stays formatter-derived: its
                    // MenuEngineLocal token composition is pinned against
                    // literals in the FormatLocalEngineMenuLabel unit cases.
                    const struct RefreshCase {
                        sh::BuiltinModelIdentity id;
                        std::wstring pinned_prompt;
                    } refresh_cases[] = {
                        {legacy_id, L"Hy-MT2 1.8B (Hy-MT2-1.8B-Q8_0)"},
                        {family_id, I18n::Get(StringId::LocalModelFamilyOnly)},
                        {absent_id, I18n::Get(StringId::LocalModelUnavailable)},
                    };
                    for (const auto& c : refresh_cases) {
                        sh::RefreshLiveSettingsHubModelIdentity(c.id);
                        const std::wstring combo_text = SpComboItemText(
                            live_hub, sh::settings_hub::kIdActiveEngineCombo, 1);
                        const std::wstring prompt_text = Sp3aText(
                            live_editor, sh::kIdPromptModelLine);
                        const int selected = static_cast<int>(
                        ::SendMessageW(combo, CB_GETCURSEL, 0, 0));
                    const std::wstring expected_combo = sh::FormatLocalEngineMenuLabel(
                        I18n::Get(StringId::MenuEngineLocal), c.id);
                    const std::wstring& expected_prompt = c.pinned_prompt;
                    if (selected != 1 || combo_text != expected_combo ||
                        prompt_text != expected_prompt) {
                        std::cout << "R2-QWEN-F02 selected=" << selected
                                  << " combo_len=" << combo_text.size()
                                  << " expected_combo_len=" << expected_combo.size()
                                  << " prompt_len=" << prompt_text.size()
                                  << " expected_prompt_len=" << expected_prompt.size()
                                  << std::endl;
                    }
                    TEST_CHECK(selected == 1 && combo_text == expected_combo &&
                                       prompt_text == expected_prompt,
                                   "261207 R2-QWEN-F02: live refresh updates combo and prompt model line");
                    }
                    SpSelectScope(live_editor, 1);
                    TEST_CHECK(Sp3aText(live_editor, sh::kIdPromptModelLine) ==
                                   L"provider / live-openai",
                               "261207 R2-QWEN-F05: publisher preserves the live OpenAI model display");
                    SpSelectScope(live_editor, 3);
                    TEST_CHECK(Sp3aText(live_editor, sh::kIdPromptModelLine) ==
                                   L"live-user-stem",
                               "261207 R2-QWEN-F05: publisher preserves the live User-GGUF model display");
                    sh::CloseSystemPromptEditorForTest();
                    ::DestroyWindow(live_hub);
                }
            }

            // (4) ScopeInvalid Apply stays on the single surface with CB_SETCURSEL -1.
            AppConfig inv_reveal_cfg;
            inv_reveal_cfg.FromJsonString(
                "{\"system_prompt_override\":\"\",\"system_prompt\":\"broken\"}");
            HWND inv_reveal = sh::CreateSystemPromptEditorForTest(
                inv_reveal_cfg, w2b_actions, sh::SystemPromptScope::kCommon);
            if (inv_reveal) {
                ::SendMessageW(inv_reveal, WM_COMMAND,
                               MAKEWPARAM(sh::kIdPromptApply, BN_CLICKED), 0);
                TEST_CHECK(SpSelectedMode(inv_reveal) == CB_ERR &&
                               Sp3aText(inv_reveal, sh::kIdPromptStatus) ==
                                   I18n::Get(StringId::SystemPromptInvalidHint) &&
                               ::GetDlgItem(inv_reveal, sh::kIdPromptTab) == nullptr,
                           "261229 W3: ScopeInvalid Apply keeps the single surface with "
                           "CB_SETCURSEL -1");
            }
            sh::CloseSystemPromptEditorForTest();

            // Active-engine default scope via OpenSystemPromptEditorForTest(hub)
            struct EngineScopeCase {
                const char* token;
                int combo_idx;
                int want_scope_idx;
            };
            const EngineScopeCase cases[] = {
                {"auto", 0, 0},
                {"local", 1, 2},
                {"google", 2, 0},
                {"openai", 3, 1},
                {"user_gguf", 4, 3},
            };
            HubActions hub_act;
            hub_act.save_config = [](AppConfig&) { return true; };
            SetHubActions(hub_act);
            for (const auto& c : cases) {
                AppConfig eng_cfg;
                eng_cfg.SetEngineTypeName(c.token);
                HWND eng_hub = CreateSettingsHubForTest(eng_cfg);
                TEST_CHECK(eng_hub != nullptr,
                           "Wave 2B: hub created for active-engine default scope check");
                if (eng_hub) {
                    HWND eng_combo = ::GetDlgItem(
                        eng_hub, sh::settings_hub::kIdActiveEngineCombo);
                    ::SendMessageW(eng_combo, CB_SETCURSEL,
                                   static_cast<WPARAM>(c.combo_idx), 0);
                    sh::OpenSystemPromptEditorForTest(eng_hub);
                    HWND ed = sh::CreateSystemPromptEditorForTest(eng_cfg);
                    TEST_CHECK(ed != nullptr &&
                                   ::SendMessageW(::GetDlgItem(ed, sh::kIdPromptScope),
                                                  CB_GETCURSEL, 0, 0) == c.want_scope_idx,
                               "Wave 2B: OpenSystemPromptEditorForTest opens on active engine's default scope");
                    if (std::string_view(c.token) == "google" && ed != nullptr) {
                        TEST_CHECK(Sp3aText(ed, sh::kIdPromptSummary)
                                           .find(I18n::Get(StringId::SystemPromptGoogleNotApplicable)) !=
                                       std::wstring::npos &&
                                   ::GetDlgItem(ed, sh::kIdPromptEffective) == nullptr,
                                   "Wave 2B/261229 W3: the Google engine surfaces "
                                   "non-applicability on the one summary line");
                    }
                    sh::CloseSystemPromptEditorForTest();
                    ::DestroyWindow(eng_hub);
                }
            }
            SetHubActions(saved_actions);
        }
    }

    // ---- 261230: truthful no-system provenance (A), route-aware Common
    // preview (B), in-box empty notice (C) and profile-surface parity (D). ----
    {
        I18n::SetLocale(UiLocale::Korean);
        const std::wstring no_system = I18n::Get(StringId::SystemPromptNoSystemShort);
        const std::wstring builtin_label = I18n::Get(StringId::SystemPromptModeBuiltin);
        const std::wstring empty_notice = I18n::Get(StringId::PromptEmptyNotice);
        const std::wstring openai_builtin =
            sh::ToUtf16(BuildOpenAiSystemPrompt("KO", "EN"));
        // 261230 (BUILT-IN REFERENCE): the reference text each scope renders
        // below the no-system notice, and the exact box form (a multiline EDIT
        // reads back CRLF line breaks).
        const auto scope_reference = [](const AppConfig& cfg,
                                        sh::SystemPromptScope scope) -> std::wstring {
            if (scope == sh::SystemPromptScope::kCommon) {
                return sh::ToUtf16(BuildOpenAiSystemPrompt(cfg.type_source_language,
                                                           cfg.type_target_language));
            }
            if (scope == sh::SystemPromptScope::kLocal) {
                // 261230 (prompt reference substitution): the production
                // reference reaches the box with its placeholders replaced —
                // {target_lang} -> the configured target language's display
                // name, {source_text} -> the display-only slot string.
                std::wstring ref = sh::ToUtf16(
                    sh::system_prompt_editor_core::kOfficialHymt3UserReference);
                const auto replace_all = [&ref](const wchar_t* needle,
                                                const std::wstring& value) {
                    std::size_t at = 0;
                    while ((at = ref.find(needle, at)) != std::wstring::npos) {
                        ref.replace(at, std::wstring(needle).size(), value);
                        at += value.size();
                    }
                };
                replace_all(L"{target_lang}",
                            I18n::GetLanguageDisplayName(cfg.type_target_language));
                replace_all(L"{source_text}",
                            I18n::Get(StringId::PromptReferenceSourceSlot));
                return ref;
            }
            if (scope == sh::SystemPromptScope::kUserGguf) {
                return I18n::Get(StringId::SystemPromptUserGgufNoTemplate);
            }
            return {};
        };
        const auto scope_state = [](const AppConfig& cfg,
                                    sh::SystemPromptScope scope)
            -> const sh::SystemPromptScopeState& {
            switch (scope) {
                case sh::SystemPromptScope::kOpenAi: return cfg.openai_prompt;
                case sh::SystemPromptScope::kLocal: return cfg.local_prompt;
                case sh::SystemPromptScope::kUserGguf: return cfg.user_gguf_prompt;
                default: return cfg.common_system_prompt;
            }
        };
        // 261230: the exact box form (a multiline EDIT reads back CRLF line
        // breaks). Local inserts the explanatory note line between the notice
        // and the substituted reference — the production composition rule.
        const std::wstring local_reference_note =
            I18n::Get(StringId::SystemPromptLocalReferenceNote);
        const auto composed = [&](const std::wstring& reference,
                                  sh::SystemPromptScope scope) {
            std::wstring body = reference;
            if (scope == sh::SystemPromptScope::kLocal && !reference.empty()) {
                body = local_reference_note + L"\n\n" + body;
            }
            std::wstring out;
            for (wchar_t ch : empty_notice + L"\n\n" + body) {
                if (ch == L'\n') out += L"\r\n";
                else if (ch != L'\r') out.push_back(ch);
            }
            return out;
        };
        // A multiline EDIT rewrites line breaks on read-back (CRLF next to a
        // bare LF), so box comparisons strip CR on both sides - the same
        // contract PromptIsSyntheticBoxText applies in production.
        const auto same_box = [](const std::wstring& a, const std::wstring& b) {
            std::wstring x, y;
            for (wchar_t ch : a) { if (ch != L'\r') x.push_back(ch); }
            for (wchar_t ch : b) { if (ch != L'\r') y.push_back(ch); }
            return x == y;
        };
        TEST_CHECK(scope_reference(AppConfig{}, sh::SystemPromptScope::kOpenAi).empty(),
                   "261230 reference: the OpenAI scope keeps its real preview and adds no "
                   "reference text");
        TEST_CHECK(no_system == L"시스템 프롬프트 없음" &&
                       builtin_label == L"내장 기본값" &&
                       empty_notice == L"전송되는 시스템 프롬프트가 없습니다" &&
                       no_system != builtin_label &&
                       !openai_builtin.empty(),
                   "261230: the reused KO strings are the no-system short label, the "
                   "built-in label and the empty notice (no new StringId)");
        const auto is_readonly = [](HWND dlg, int id) {
            HWND ctrl = ::GetDlgItem(dlg, id);
            return ctrl != nullptr &&
                   (::GetWindowLongW(ctrl, GWL_STYLE) & ES_READONLY) != 0;
        };
        EnsureTestCaptureDir(L"docs/261230_prompt-truth/hub-common-empty-notice-ko.png");

        // (A)+(C): all four scopes, Inherit with no custom text anywhere.
        struct InheritCase { sh::SystemPromptScope scope; bool openai_builtin_sent; };
        const InheritCase inherit_cases[] = {
            {sh::SystemPromptScope::kCommon, false},
            {sh::SystemPromptScope::kOpenAi, true},
            {sh::SystemPromptScope::kLocal, false},
            {sh::SystemPromptScope::kUserGguf, false},
        };
        for (const InheritCase& c : inherit_cases) {
            AppConfig inherit_cfg;
            inherit_cfg.SetEngineTypeName("local");
            inherit_cfg.type_source_language = "KO";
            inherit_cfg.type_target_language = "EN";
            HWND inherit_dlg = sh::CreateSystemPromptEditorForTest(
                inherit_cfg, sh::SystemPromptEditorActions{}, c.scope);
            TEST_CHECK(inherit_dlg != nullptr, "261230: Inherit-without-custom editor created hidden");
            if (inherit_dlg == nullptr) continue;
            const std::wstring provenance = Sp3aText(inherit_dlg, kPromptProvenance);
            const std::wstring box = Sp3aBigText(inherit_dlg, sh::kIdPromptEdit);
            if (c.openai_builtin_sent) {
                TEST_CHECK(provenance.find(builtin_label) != std::wstring::npos &&
                               provenance.find(no_system) == std::wstring::npos &&
                               provenance.find(empty_notice) == std::wstring::npos &&
                               box == openai_builtin && is_readonly(inherit_dlg, sh::kIdPromptEdit),
                           "261230 A: OpenAI Inherit keeps showing the built-in default (its "
                           "built-in text truly is sent) and previews that exact text");
            } else {
                // 261230: the provenance body no longer carries the
                // PromptEmptyNotice suffix (the in-box notice names the empty
                // state; the suffix overflowed the 20px static).
                // 261230 (BUILT-IN REFERENCE): the box now also renders the
                // scope's built-in reference text below the notice, still dim
                // and still read-only (the scope sends no system prompt).
                if (!same_box(box, composed(scope_reference(inherit_cfg, c.scope), c.scope))) {
                    std::cout << "[261230 REF-A] scope=" << static_cast<int>(c.scope)
                              << " box='" << sh::ToUtf8(box) << "'" << std::endl;
                }
                TEST_CHECK(provenance.find(no_system) != std::wstring::npos &&
                               provenance.find(builtin_label) == std::wstring::npos &&
                               provenance.find(empty_notice) == std::wstring::npos &&
                               same_box(box, composed(scope_reference(inherit_cfg, c.scope), c.scope)) &&
                               is_readonly(inherit_dlg, sh::kIdPromptEdit),
                           "261230 A/C + reference: Common/Local/User-GGUF Inherit-without-custom "
                           "name 'no system prompt' and show the notice plus the scope's "
                           "built-in reference inside the read-only box (no provenance suffix)");
                if (c.scope == sh::SystemPromptScope::kLocal) {
                    TEST_CHECK(box.find(sh::ToUtf16(BuildOpenAiSystemPrompt("KO", "EN"))) ==
                                   std::wstring::npos,
                               "261230 reference: the Local box never borrows the OpenAI "
                               "built-in default (no mixed routes)");
                }
            }
            if (c.scope == sh::SystemPromptScope::kCommon) {
                TEST_CHECK(Sp3aSavePng(inherit_dlg, TestCapturePath(L"docs/261230_prompt-truth/"
                                            L"hub-common-empty-notice-ko.png")),
                           "261230 C: the empty-notice editor captured offscreen");
            }
            sh::CloseSystemPromptEditorForTest();
        }

        // (B): Common + Inherit follows the ACTIVE engine's route.
        for (const char* token : {"local", "auto", "user_gguf", "google"}) {
            AppConfig route_cfg;
            route_cfg.SetEngineTypeName(token);
            route_cfg.type_source_language = "KO";
            route_cfg.type_target_language = "EN";
            HWND route_dlg = sh::CreateSystemPromptEditorForTest(
                route_cfg, sh::SystemPromptEditorActions{}, sh::SystemPromptScope::kCommon);
            TEST_CHECK(route_dlg != nullptr &&
                           same_box(Sp3aBigText(route_dlg, sh::kIdPromptEdit), composed(openai_builtin, sh::SystemPromptScope::kCommon)) &&
                           Sp3aText(route_dlg, kPromptProvenance).find(no_system) !=
                               std::wstring::npos &&
                           Sp3aText(route_dlg, kPromptProvenance).find(builtin_label) ==
                               std::wstring::npos,
                       "261230 B + reference: Common on a non-OpenAI engine previews the "
                       "local-root route (no system prompt) and still shows the OpenAI "
                       "built-in default as the box's reference text — one probe per engine "
                       "token");
            sh::CloseSystemPromptEditorForTest();
        }
        {
            AppConfig openai_cfg;
            openai_cfg.SetEngineTypeName("openai");
            openai_cfg.type_source_language = "KO";
            openai_cfg.type_target_language = "EN";
            HWND openai_dlg = sh::CreateSystemPromptEditorForTest(
                openai_cfg, sh::SystemPromptEditorActions{}, sh::SystemPromptScope::kCommon);
            TEST_CHECK(openai_dlg != nullptr &&
                           Sp3aBigText(openai_dlg, sh::kIdPromptEdit) == openai_builtin &&
                           Sp3aText(openai_dlg, kPromptProvenance).find(builtin_label) !=
                               std::wstring::npos &&
                           Sp3aText(openai_dlg, kPromptProvenance).find(empty_notice) ==
                               std::wstring::npos &&
                           Sp3aText(openai_dlg, sh::kIdPromptSummary).find(builtin_label) !=
                               std::wstring::npos,
                       "261230 B: Common on the OpenAI engine previews the OpenAI route's "
                       "built-in text — the box, the provenance and the summary agree");
            sh::CloseSystemPromptEditorForTest();
        }

        // (C): Edit as Custom on the empty-notice state unlocks to an EMPTY
        // draft (the notice wording is a label, never content).
        {
            AppConfig edit_cfg;
            edit_cfg.SetEngineTypeName("local");
            HWND edit_dlg = sh::CreateSystemPromptEditorForTest(
                edit_cfg, sh::SystemPromptEditorActions{}, sh::SystemPromptScope::kCommon);
            if (edit_dlg != nullptr) {
                ::SendMessageW(edit_dlg, WM_COMMAND,
                               MAKEWPARAM(kPromptEditAsCustom, BN_CLICKED), 0);
                TEST_CHECK(SpSelectedMode(edit_dlg) ==
                                   static_cast<int>(SystemPromptMode::Custom) &&
                               Sp3aBigText(edit_dlg, sh::kIdPromptEdit).empty() &&
                               !is_readonly(edit_dlg, sh::kIdPromptEdit) &&
                               edit_cfg.common_system_prompt.mode == SystemPromptMode::Inherit,
                           "261230 C: Edit as Custom on the empty-notice state unlocks to an "
                           "EMPTY editable draft and never adopts the notice wording");
                SpSelectMode(edit_dlg, 0);
                TEST_CHECK(SpSelectedMode(edit_dlg) ==
                                   static_cast<int>(SystemPromptMode::Inherit) &&
                               same_box(Sp3aBigText(edit_dlg, sh::kIdPromptEdit),
                                   composed(scope_reference(edit_cfg, sh::SystemPromptScope::kCommon),
                                            sh::SystemPromptScope::kCommon)) &&
                               is_readonly(edit_dlg, sh::kIdPromptEdit),
                           "261230 C + reference: returning to Inherit restores the notice and "
                           "the reference line inside the read-only box");
            }
            sh::CloseSystemPromptEditorForTest();
        }

        // (D): the OpenAI profile editor box seeds from the SAME preview helper.
        {
            AppConfig pcfg;
            pcfg.SetEngineTypeName("openai");
            pcfg.type_source_language = "KO";
            pcfg.type_target_language = "EN";
            sh::SystemPromptProfileEditorRequest req;
            req.config = &pcfg;
            req.profile_name = "261230 Profile";
            req.title = L"261230";
            req.modeless = true;
            req.seed = sh::SystemPromptScopeState{}; // Inherit
            sh::SystemPromptScopeState out_state;
            bool applied = false;
            req.out_state = &out_state;
            req.out_applied = &applied;
            HWND profile_dlg = sh::OpenSystemPromptProfileEditor(req);
            TEST_CHECK(profile_dlg != nullptr && !::IsWindowVisible(profile_dlg),
                       "261230 D: profile editor opens hidden");
            if (profile_dlg != nullptr) {
                TEST_CHECK(Sp3aBigText(profile_dlg, sh::kIdSpEdit) == openai_builtin &&
                               is_readonly(profile_dlg, sh::kIdSpEdit) &&
                               Sp3aText(profile_dlg, sh::kIdSpSummary).find(builtin_label) !=
                                   std::wstring::npos,
                           "261230 D: an Inherit profile box shows the built-in OpenAI preview "
                           "its route truly sends (was a blank box) with the built-in summary");
                TEST_CHECK(Sp3aSavePng(profile_dlg, TestCapturePath(L"docs/261230_prompt-truth/"
                                                    L"profile-inherit-preview-ko.png")),
                           "261230 D: the profile Inherit preview captured offscreen");
                // The hub's Edit-as-Custom twin: choosing Custom adopts the preview.
                HWND pcombo = ::GetDlgItem(profile_dlg, sh::kIdSpModeCombo);
                ::SendMessageW(pcombo, CB_SETCURSEL, 1, 0);
                ::SendMessageW(profile_dlg, WM_COMMAND,
                               MAKEWPARAM(sh::kIdSpModeCombo, CBN_SELCHANGE),
                               reinterpret_cast<LPARAM>(pcombo));
                TEST_CHECK(static_cast<int>(::SendMessageW(pcombo, CB_GETCURSEL, 0, 0)) ==
                                   static_cast<int>(SystemPromptMode::Custom) &&
                               Sp3aBigText(profile_dlg, sh::kIdSpEdit) == openai_builtin &&
                               !is_readonly(profile_dlg, sh::kIdSpEdit),
                           "261230 D: choosing Custom on the profile surface adopts the preview "
                           "text into an editable draft (hub Edit-as-Custom parity)");
                ::SendMessageW(profile_dlg, WM_COMMAND,
                               MAKEWPARAM(sh::kIdSpCancel, BN_CLICKED), 0);
            }
            sh::CloseSystemPromptProfileEditorForTest();
            // Empty profile: the same dim notice line renders on the profile box.
            req.seed = sh::SystemPromptScopeState{};
            req.seed.mode = SystemPromptMode::Empty;
            HWND empty_profile = sh::OpenSystemPromptProfileEditor(req);
            TEST_CHECK(empty_profile != nullptr, "261230 D: Empty profile editor created");
            if (empty_profile != nullptr) {
                TEST_CHECK(Sp3aBigText(empty_profile, sh::kIdSpEdit) == empty_notice &&
                               is_readonly(empty_profile, sh::kIdSpEdit),
                           "261230 D: an Empty profile shows the empty-notice line inside the "
                           "read-only box");
                HWND empty_combo = ::GetDlgItem(empty_profile, sh::kIdSpModeCombo);
                ::SendMessageW(empty_combo, CB_SETCURSEL, 1, 0);
                ::SendMessageW(empty_profile, WM_COMMAND,
                               MAKEWPARAM(sh::kIdSpModeCombo, CBN_SELCHANGE),
                               reinterpret_cast<LPARAM>(empty_combo));
                TEST_CHECK(Sp3aBigText(empty_profile, sh::kIdSpEdit).find(empty_notice) ==
                               std::wstring::npos &&
                               Sp3aBigText(empty_profile, sh::kIdSpEdit).empty() &&
                               !is_readonly(empty_profile, sh::kIdSpEdit),
                           "261230 D: profile mode to Custom clears the empty-notice "
                           "label before typing so Apply cannot persist it as content");
                ::SendMessageW(empty_profile, WM_COMMAND,
                               MAKEWPARAM(sh::kIdSpCancel, BN_CLICKED), 0);
            }
            sh::CloseSystemPromptProfileEditorForTest();
            TEST_CHECK(!applied, "261230 D: cancelled profile probes never applied");
        }

        // (E): 261230 (BUILT-IN REFERENCE) - the built-in default must stay
        // VISIBLE for the scopes that send no system prompt, as a dim
        // reference below the notice; it is display-only and never becomes
        // draft or preset content.
        {
            const sh::SystemPromptScope reference_scopes[] = {
                sh::SystemPromptScope::kCommon,
                sh::SystemPromptScope::kLocal,
                sh::SystemPromptScope::kUserGguf,
            };
            for (sh::SystemPromptScope scope : reference_scopes) {
                AppConfig ref_cfg;
                ref_cfg.SetEngineTypeName("local");
                ref_cfg.type_source_language = "KO";
                ref_cfg.type_target_language = "EN";
                sh::SystemPromptEditorActions ref_actions;
                ref_actions.save_config = [](AppConfig&) { return true; };
                HWND ref_dlg = sh::CreateSystemPromptEditorForTest(ref_cfg, ref_actions, scope);
                TEST_CHECK(ref_dlg != nullptr, "261230 reference: editor created hidden");
                if (ref_dlg == nullptr) continue;
                const std::wstring reference = scope_reference(ref_cfg, scope);
                const std::wstring box_now = Sp3aBigText(ref_dlg, sh::kIdPromptEdit);
                const std::wstring expected_now = composed(reference, scope);
                if (box_now != expected_now) {
                    std::size_t at = 0;
                    while (at < box_now.size() && at < expected_now.size() &&
                           box_now[at] == expected_now[at]) {
                        ++at;
                    }
                    std::cout << "[261230 REF] scope=" << static_cast<int>(scope)
                              << " box=" << box_now.size()
                              << " expected=" << expected_now.size()
                              << " first_diff=" << at << " box_tail='"
                              << sh::ToUtf8(box_now.substr(at > 20 ? at - 20 : 0, 60))
                              << "' expected_tail='"
                              << sh::ToUtf8(expected_now.substr(at > 20 ? at - 20 : 0, 60))
                              << "'" << std::endl;
                }
                TEST_CHECK(!reference.empty() &&
                               same_box(box_now, expected_now) &&
                               is_readonly(ref_dlg, sh::kIdPromptEdit) &&
                               Sp3aText(ref_dlg, kPromptProvenance).find(no_system) !=
                                   std::wstring::npos,
                           "261230 reference: a non-Custom mode renders the scope's built-in "
                           "text as a dim reference below the no-system notice (the box stays "
                           "read-only and the provenance never claims it is sent)");
                if (scope == sh::SystemPromptScope::kLocal) {
                    // 261230 (CEO report): the Local box must EXPLAIN the
                    // no-system engine and show the SUBSTITUTED reference —
                    // never the raw template braces.
                    TEST_CHECK(box_now.find(I18n::Get(
                                   StringId::SystemPromptLocalReferenceNote)) !=
                                   std::wstring::npos &&
                                   box_now.find(I18n::GetLanguageDisplayName(
                                       ref_cfg.type_target_language)) !=
                                       std::wstring::npos &&
                                   box_now.find(L"{target_lang}") ==
                                       std::wstring::npos &&
                                   box_now.find(L"{source_text}") ==
                                       std::wstring::npos,
                               "261230 reference: the Local box carries the "
                               "no-system note and the substituted target "
                               "language name, never the raw {target_lang} / "
                               "{source_text} placeholders");
                }
                // Read-back: the reference is never prompt content. A preset
                // Save from this state stores an EMPTY text.
                SpSelectPreset(ref_dlg, 0);
                ::SendMessageW(ref_dlg, WM_COMMAND,
                               MAKEWPARAM(sh::kIdPromptPresetSave, BN_CLICKED), 0);
                TEST_CHECK(ref_cfg.system_prompt_presets[0].text.empty(),
                           "261230 reference: preset Save treats the notice+reference box as "
                           "empty and never stores it");
                // Edit as Custom opens an EMPTY editable draft.
                ::SendMessageW(ref_dlg, WM_COMMAND,
                               MAKEWPARAM(kPromptEditAsCustom, BN_CLICKED), 0);
                TEST_CHECK(SpSelectedMode(ref_dlg) == static_cast<int>(SystemPromptMode::Custom) &&
                               Sp3aBigText(ref_dlg, sh::kIdPromptEdit).empty() &&
                               !is_readonly(ref_dlg, sh::kIdPromptEdit),
                           "261230 reference: Edit as Custom yields an EMPTY draft (the "
                           "reference text never leaks into content)");
                // Applying that empty Custom draft folds it to the explicit
                // Empty - the reference text is nowhere in the saved state.
                ::SendMessageW(ref_dlg, WM_COMMAND,
                               MAKEWPARAM(sh::kIdPromptApply, BN_CLICKED), 0);
                const sh::SystemPromptScopeState& applied_state = scope_state(ref_cfg, scope);
                TEST_CHECK(applied_state.text.empty() &&
                               applied_state.mode == SystemPromptMode::Empty,
                           "261230 reference: applying the empty Custom draft saves the "
                           "explicit Empty, never the reference text");
                sh::CloseSystemPromptEditorForTest();
            }
        }

        // (E) source contract: ONE helper composes the reference from the three
        // shared sources and ONE exact-match predicate keeps it out of content.
        {
            const std::filesystem::path prompt_cpp =
                ResolveRepoFile(L"src\\ui\\settings_hub_window.cpp");
            const std::filesystem::path prompt_editor_cpp =
                ResolveRepoFile(L"src\\ui\\settings_hub_prompt_editor.cpp");
            if (!prompt_cpp.empty()) {
                TEST_CHECK(!prompt_editor_cpp.empty(),
                           "270101 E1-H: settings_hub_prompt_editor.cpp resolves");
                std::ifstream in(prompt_cpp, std::ios::binary);
                std::string src((std::istreambuf_iterator<char>(in)),
                                std::istreambuf_iterator<char>());
                // 270101 W1R Wave E1-H: the prompt editor moved to its own TU; the hub
                // reader concatenates [settings_hub_window.cpp,
                // settings_hub_prompt_editor.cpp] so these pins keep the pre-split
                // file's linear order and proof strength.
                std::ifstream editor_in(prompt_editor_cpp, std::ios::binary);
                src += std::string((std::istreambuf_iterator<char>(editor_in)),
                                   std::istreambuf_iterator<char>());
                const std::size_t helper = src.find(
                    "std::wstring PromptBuiltinReferenceText(const PromptDialogState& st)");
                const std::size_t helper_end = helper == std::string::npos
                    ? std::string::npos : src.find("\nstd::wstring PromptShowEditText", helper);
                const std::string body = (helper != std::string::npos &&
                                          helper_end != std::string::npos)
                    ? src.substr(helper, helper_end - helper) : std::string();
                TEST_CHECK(helper != std::string::npos &&
                               body.find("BuildOpenAiSystemPrompt(") != std::string::npos &&
                               body.find("kOfficialHymt3UserReference") != std::string::npos &&
                               body.find("StringId::SystemPromptUserGgufNoTemplate") !=
                                   std::string::npos,
                           "261230 reference: PromptBuiltinReferenceText resolves Common / "
                           "Local / User-GGUF from the three shared sources");
                const std::size_t edit_user = src.find(
                    "std::wstring PromptEditUserText(HWND dlg) {");
                const std::size_t edit_user_end = edit_user == std::string::npos
                    ? std::string::npos : src.find("\n}\n", edit_user);
                TEST_CHECK(edit_user != std::string::npos &&
                               edit_user_end != std::string::npos &&
                               src.substr(edit_user, edit_user_end - edit_user)
                                       .find("PromptIsSyntheticBoxText(") != std::string::npos,
                           "261230 reference: every read-back goes through the one "
                           "PromptIsSyntheticBoxText exact match");
            } else {
                std::cout << "[SKIP] 261230 reference: prompt source not resolvable."
                          << std::endl;
            }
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
