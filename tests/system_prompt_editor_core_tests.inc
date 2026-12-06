// 261205_0002 S3: shared effective-prompt truth table. Pure, no windows/network.

#include "../src/ui/system_prompt_editor_core.hpp"

namespace system_prompt_editor_core_tests {
namespace core = emebalachat::system_prompt_editor_core;

SystemPromptScopeState State(SystemPromptMode mode, std::string text = {}) {
    SystemPromptScopeState out;
    out.mode = mode;
    out.text = std::move(text);
    return out;
}

void TestSystemPromptEditorCore() {
    std::cout << "\n=== SP-CORE System Prompt Editor Core Tests ===" << std::endl;
    const int failures_before = g_failed_count;
    core::ViewInput in;
    in.source_lang = "KO";
    in.target_lang = "EN";
    in.preview_source_text = "sample";
    in.prompt_template = kPromptTemplateHymt2Official;

    const core::Scope scopes[] = {core::Scope::Common, core::Scope::OpenAi,
                                  core::Scope::Local, core::Scope::UserGguf};
    const SystemPromptMode modes[] = {
        SystemPromptMode::Inherit, SystemPromptMode::Custom,
        SystemPromptMode::Empty, SystemPromptMode::Builtin,
        SystemPromptMode::Invalid};
    for (core::Scope scope : scopes) {
        for (SystemPromptMode mode : modes) {
            core::ViewInput one = in;
            one.scope = scope;
            const SystemPromptScopeState state = State(mode, "route {source} to {target}");
            switch (scope) {
            case core::Scope::Common: one.common = state; break;
            case core::Scope::OpenAi: one.openai = state; break;
            case core::Scope::Local: one.local = state; break;
            case core::Scope::UserGguf: one.user_gguf = state; break;
            default: break;
            }
            const core::View view = core::BuildView(one);
            TEST_CHECK(core::ModeToken(view.mode) == core::ModeToken(mode),
                       "SP-CORE: direct scope mode is preserved");
            if (mode == SystemPromptMode::Invalid) {
                TEST_CHECK(view.invalid && view.winner == core::Winner::Invalid &&
                               view.effective_text.empty(),
                           "SP-CORE: Invalid never guesses or renders an effective prompt");
            } else if (mode == SystemPromptMode::Custom) {
                TEST_CHECK(view.effective_includes_system &&
                               view.effective_text == "route Korean to English",
                           "SP-CORE: Custom is rendered through the shared placeholder renderer");
            } else if (mode == SystemPromptMode::Empty) {
                TEST_CHECK(!view.effective_includes_system && view.effective_text.empty(),
                           "SP-CORE: Empty sends no system prompt");
            } else if (scope == core::Scope::OpenAi) {
                TEST_CHECK(view.effective_includes_system &&
                               view.effective_text == BuildOpenAiSystemPrompt("KO", "EN"),
                           "SP-CORE: OpenAI Inherit/Builtin uses the exact production builder");
            } else if (scope == core::Scope::Common) {
                TEST_CHECK(!view.effective_includes_system && view.effective_text.empty() &&
                               view.route_dependent &&
                               view.openai_branch.effective_includes_system &&
                               view.openai_branch.effective_text ==
                                   BuildOpenAiSystemPrompt("KO", "EN") &&
                               !view.local_branch.effective_includes_system &&
                               view.local_branch.effective_text.empty(),
                           "SP-CORE R1-03: Common carries both actual route terminals");
            } else {
                TEST_CHECK(!view.effective_includes_system && view.effective_text.empty(),
                           "SP-CORE: local/User-GGUF Builtin/Inherit sends no system prompt");
            }
            TEST_CHECK(view.applicability == core::Applicability::Applies,
                       "SP-CORE: editable scopes are applicable");
        }
    }

    core::ProfileInput profile;
    profile.name = "DeepSeek";
    core::ViewInput openai = in;
    openai.scope = core::Scope::OpenAi;
    openai.active_profile = &profile;
    openai.common = State(SystemPromptMode::Custom, "common");
    openai.openai = State(SystemPromptMode::Custom, "global");
    profile.prompt = State(SystemPromptMode::Custom, "profile");
    core::View view = core::BuildView(openai);
    TEST_CHECK(view.winner == core::Winner::Profile && view.winner_name == "DeepSeek" &&
                   view.effective_text == "profile",
               "SP-CORE: active profile wins and its name is carried");
    profile.prompt = State(SystemPromptMode::Inherit);
    view = core::BuildView(openai);
    TEST_CHECK(view.winner == core::Winner::OpenAi && view.winner_name.empty() &&
                   view.effective_text == "global",
               "SP-CORE: profile Inherit falls through to OpenAI global");
    openai.openai = State(SystemPromptMode::Inherit);
    view = core::BuildView(openai);
    TEST_CHECK(view.winner == core::Winner::Common && view.effective_text == "common",
               "SP-CORE: OpenAI and profile Inherit fall through to Common");
    openai.common = State(SystemPromptMode::Inherit);
    view = core::BuildView(openai);
    TEST_CHECK(view.winner == core::Winner::Builtin && view.mode == SystemPromptMode::Inherit,
               "SP-CORE: all Inherit reaches Builtin without guessing a source");
    profile.prompt = State(SystemPromptMode::Invalid, "damaged");
    openai.common = State(SystemPromptMode::Custom, "must not resurrect");
    view = core::BuildView(openai);
    TEST_CHECK(view.invalid && view.winner == core::Winner::Invalid &&
                   view.winner_name.empty() && view.effective_text.empty(),
               "SP-CORE: profile Invalid stops inheritance");

    for (core::Scope scope : {core::Scope::Local, core::Scope::UserGguf}) {
        core::ViewInput local = in;
        local.scope = scope;
        local.common = State(SystemPromptMode::Custom, "common");
        local.local = State(SystemPromptMode::Inherit);
        view = core::BuildView(local);
        TEST_CHECK(view.winner == core::Winner::Common && view.effective_text == "common",
                   "SP-CORE: route Inherit uses Common");
        if (scope == core::Scope::Local) local.local = State(SystemPromptMode::Builtin);
        else local.user_gguf = State(SystemPromptMode::Builtin);
        view = core::BuildView(local);
        TEST_CHECK(view.winner == (scope == core::Scope::Local ? core::Winner::Local
                                                              : core::Winner::UserGguf) &&
                       !view.effective_includes_system,
                   "SP-CORE: route Builtin stops Common inheritance and sends no system");
        local.common = State(SystemPromptMode::Invalid);
        local.local = State(SystemPromptMode::Inherit);
        local.user_gguf = State(SystemPromptMode::Inherit);
        view = core::BuildView(local);
        TEST_CHECK(view.invalid && view.effective_text.empty(),
                   "SP-CORE: inherited Invalid remains fail-closed");
    }

    core::ViewInput builtin = in;
    builtin.scope = core::Scope::Local;
    view = core::BuildView(builtin);
    TEST_CHECK(!view.builtin_includes_system && view.builtin_system_text.empty() &&
                   view.builtin_user_instruction == BuildPrompt("sample", "EN", "KO",
                                                                kPromptTemplateHymt2Official),
               "SP-CORE: local Builtin preview is the separate exact user instruction");
    builtin.scope = core::Scope::UserGguf;
    view = core::BuildView(builtin);
    TEST_CHECK(view.builtin_user_instruction == BuildPrompt("sample", "EN", "KO",
                                                            kPromptTemplateHymt2Official),
               "SP-CORE: User-GGUF Builtin preview is the exact user instruction");
    builtin.target_lang = "ZH-CN";
    builtin.prompt_template = kPromptTemplateLiteraryFlow;
    view = core::BuildView(builtin);
    TEST_CHECK(view.builtin_user_instruction == BuildPrompt("sample", "ZH-CN", "KO",
                                                            kPromptTemplateLiteraryFlow),
               "SP-CORE: local Builtin preview preserves Chinese/template branches");
    builtin.scope = core::Scope::OpenAi;
    builtin.source_lang = "";
    view = core::BuildView(builtin);
    TEST_CHECK(view.builtin_includes_system &&
                   view.builtin_system_text == BuildOpenAiSystemPrompt("", "ZH-CN") &&
                   view.builtin_user_instruction.empty(),
               "SP-CORE: OpenAI Builtin preview is exact and excludes the user instruction");

    core::ViewInput common = in;
    common.scope = core::Scope::Common;
    common.active_profile = &profile;
    common.common = State(SystemPromptMode::Inherit);
    common.openai = State(SystemPromptMode::Inherit);
    profile.prompt = State(SystemPromptMode::Inherit);
    view = core::BuildView(common);
    TEST_CHECK(view.route_dependent && view.openai_branch.effective_includes_system &&
                   view.openai_branch.builtin_system_text ==
                       BuildOpenAiSystemPrompt("KO", "EN") &&
                   !view.local_branch.effective_includes_system &&
                   view.local_branch.builtin_system_text.empty(),
               "SP-CORE R1-03: Common first-open truth distinguishes both built-in routes");
    common.openai = State(SystemPromptMode::Custom, "global");
    profile.prompt = State(SystemPromptMode::Custom, "profile");
    view = core::BuildView(common);
    TEST_CHECK(view.openai_branch.effective_text == "profile" &&
                   view.local_branch.effective_text.empty(),
               "SP-CORE R1-03: Common OpenAI branch follows profile/global, local branch does not");

    core::ViewInput google = in;
    google.scope = core::Scope::Google;
    google.common = State(SystemPromptMode::Invalid);
    view = core::BuildView(google);
    TEST_CHECK(view.applicability == core::Applicability::NotApplicable &&
                   view.winner == core::Winner::NotApplicable && !view.invalid &&
                   view.builtin_system_text.empty() && view.builtin_user_instruction.empty() &&
                   view.effective_text.empty(),
               "SP-CORE: Google explicitly reports that prompts do not apply");

    core::ViewInput draft = in;
    draft.scope = core::Scope::Local;
    draft.local = State(SystemPromptMode::Custom, "saved");
    draft.draft_present = true;
    draft.draft = State(SystemPromptMode::Custom, "draft");
    view = core::BuildView(draft);
    TEST_CHECK(view.has_draft && view.draft_changed && view.draft_text == "draft" &&
                   view.effective_text == "saved",
               "SP-CORE: dirty draft never replaces saved effective text");
    draft.draft = State(SystemPromptMode::Custom, "saved");
    view = core::BuildView(draft);
    TEST_CHECK(view.has_draft && !view.draft_changed && view.draft_text == "saved",
               "SP-CORE: unchanged draft is marked saved-equivalent");
    draft.draft = State(SystemPromptMode::Empty, "stale");
    view = core::BuildView(draft);
    TEST_CHECK(view.draft_mode == SystemPromptMode::Empty && view.draft_text.empty() &&
                   view.draft_changed && view.effective_text == "saved",
               "SP-CORE: Empty draft drops stale text and stays distinct from saved");
    draft.local = State(SystemPromptMode::Invalid);
    draft.draft = State(SystemPromptMode::Custom, "repair");
    view = core::BuildView(draft);
    TEST_CHECK(view.invalid && view.effective_text.empty() && view.draft_changed,
               "SP-CORE: a repair draft cannot be labelled saved effective while Invalid remains");

    TEST_CHECK(core::ScopeToken(core::Scope::UserGguf) == std::string("user_gguf") &&
                   core::WinnerToken(core::Winner::NotApplicable) == std::string("not_applicable") &&
                   core::ModeToken(SystemPromptMode::Empty) == std::string("empty"),
               "SP-CORE: stable view-model tokens are exported");
    if (g_failed_count == failures_before) {
        std::cout << "[PASS] SP-CORE effective-prompt truth table" << std::endl;
    }
}

} // namespace system_prompt_editor_core_tests
