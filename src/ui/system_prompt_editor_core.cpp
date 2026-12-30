#include "system_prompt_editor_core.hpp"

#include "engine.hpp"
#include "openai_compatible_client.hpp"

namespace emebalachat::system_prompt_editor_core {
namespace {

bool SameState(const SystemPromptScopeState& a, const SystemPromptScopeState& b) {
    return a.mode == b.mode && a.text == b.text;
}

SystemPromptScopeState SavedState(const ViewInput& input, const SystemPromptScopeState& resolved) {
    if (resolved.mode == SystemPromptMode::Invalid ||
        resolved.mode > SystemPromptMode::Invalid) {
        return resolved;
    }
    switch (input.scope) {
    case Scope::OpenAi: return input.openai;
    case Scope::Local: return input.local;
    case Scope::UserGguf: return input.user_gguf;
    default: return input.common;
    }
}

} // namespace

const char* ScopeToken(Scope scope) {
    switch (scope) {
    case Scope::OpenAi: return "openai";
    case Scope::Local: return "local";
    case Scope::UserGguf: return "user_gguf";
    case Scope::Google: return "google";
    case Scope::Explain: return "explain";
    case Scope::Common:
    default: return "common";
    }
}

const char* WinnerToken(Winner winner) {
    switch (winner) {
    case Winner::Common: return "common";
    case Winner::OpenAi: return "openai";
    case Winner::Profile: return "profile";
    case Winner::Local: return "local";
    case Winner::UserGguf: return "user_gguf";
    case Winner::Explain: return "explain";
    case Winner::Invalid: return "invalid";
    case Winner::NotApplicable: return "not_applicable";
    case Winner::BuiltinNoSystem: return "builtin_no_system";
    case Winner::Builtin:
    default: return "builtin";
    }
}

const char* ModeToken(SystemPromptMode mode) {
    switch (mode) {
    case SystemPromptMode::Custom: return "custom";
    case SystemPromptMode::Empty: return "empty";
    case SystemPromptMode::Builtin: return "builtin";
    case SystemPromptMode::Invalid: return "invalid";
    case SystemPromptMode::Inherit:
    default: return "inherit";
    }
}

namespace {

View BuildScopedView(const ViewInput& input) {
    View out;
    out.scope = input.scope;
    if (input.scope == Scope::Explain) {
        out.winner = Winner::Explain;
        out.winner_name = "explain";
        out.mode = input.explain.empty() ? SystemPromptMode::Builtin
                                         : SystemPromptMode::Custom;
        out.effective_includes_system = !input.explain.empty();
        out.effective_text = input.explain;
        out.effective_system_role_text = input.explain;
        if (input.draft_present) {
            out.has_draft = true;
            out.draft_mode = input.draft.mode;
            out.draft_text = input.draft.text;
            const SystemPromptScopeState saved{
                out.mode, input.explain, false};
            out.draft_changed = input.draft.mode != saved.mode ||
                                (input.draft.mode == SystemPromptMode::Custom &&
                                 input.draft.text != saved.text);
        }
        return out;
    }
    out.user_gguf_model_dependent = (input.scope == Scope::UserGguf);
    const SystemPromptScopeState profile = input.active_profile != nullptr
        ? input.active_profile->prompt : SystemPromptScopeState{};
    SystemPromptScopeState resolved;
    const SystemPromptScopeState own = input.scope == Scope::Local
        ? input.local : input.scope == Scope::UserGguf ? input.user_gguf : input.common;
    if (input.scope == Scope::OpenAi) {
        resolved = ResolveOpenAiSystemPrompt(profile, input.openai, input.common);
        if (profile.mode != SystemPromptMode::Inherit && SameState(resolved, profile)) {
            out.winner = Winner::Profile;
        } else if (input.openai.mode != SystemPromptMode::Inherit &&
                   SameState(resolved, input.openai)) {
            out.winner = Winner::OpenAi;
        } else if (input.common.mode != SystemPromptMode::Inherit &&
                   SameState(resolved, input.common)) {
            out.winner = Winner::Common;
        }
        out.builtin_system_text = BuildOpenAiSystemPrompt(input.source_lang,
                                                           input.target_lang);
        out.builtin_includes_system = true;
        out.builtin_schematic_openai = kBuiltinSchematicOpenAi;
    } else {
        if (input.scope == Scope::Common) {
            resolved = input.common;
            if (own.mode != SystemPromptMode::Inherit) out.winner = Winner::Common;
        } else {
            resolved = ResolveLocalSystemPrompt(own, input.common);
        }
        if (input.scope != Scope::Common && own.mode != SystemPromptMode::Inherit &&
            SameState(resolved, own)) {
            out.winner = input.scope == Scope::Local ? Winner::Local : Winner::UserGguf;
        } else if (input.common.mode != SystemPromptMode::Inherit &&
                   SameState(resolved, input.common)) {
            out.winner = Winner::Common;
        }
        if (input.scope == Scope::Local) {
            out.builtin_user_instruction = BuildPrompt(input.preview_source_text,
                                                        input.target_lang,
                                                        input.source_lang,
                                                        input.prompt_template);
            out.official_hymt3_reference = kOfficialHymt3UserReference;
        }
    }

    if (resolved.mode == SystemPromptMode::Invalid ||
        resolved.mode > SystemPromptMode::Invalid) {
        out.mode = SystemPromptMode::Invalid;
        out.winner = Winner::Invalid;
        out.invalid = true;
        if (input.draft_present) {
            out.has_draft = true;
            out.draft_mode = input.draft.mode;
            if (input.draft.mode == SystemPromptMode::Custom ||
                input.draft.mode == SystemPromptMode::Empty) {
                out.draft_text = input.draft.text;
                if (input.draft.mode == SystemPromptMode::Empty) out.draft_text.clear();
            }
            out.draft_changed = true;
        }
        return out;
    }

    out.mode = resolved.mode;
    if (out.winner == Winner::Profile && input.active_profile != nullptr) {
        out.winner_name = input.active_profile->name;
    }
    if (input.scope == Scope::OpenAi) {
        OpenAiConfig cfg;
        cfg.system_prompt_mode = resolved.mode;
        cfg.system_prompt = resolved.text;
        bool include_system = false;
        out.effective_text = ResolveOpenAiRequestSystemPrompt(
            cfg, input.source_lang, input.target_lang, &include_system);
        out.effective_includes_system = include_system;
        if (include_system) {
            out.effective_system_role_text = out.effective_text;
        }
        out.effective_user_role_text = input.preview_source_text;
    } else {
        SystemPromptScopeState request_state;
        bool custom_nonempty = false;
        ResolveLocalRequestSystemPrompt(own,
                                        input.scope == Scope::Common
                                            ? SystemPromptScopeState{} : input.common,
                                        input.source_lang, input.target_lang,
                                        request_state, custom_nonempty);
        out.effective_includes_system = custom_nonempty;
        if (custom_nonempty) {
            out.effective_text = request_state.text;
            out.effective_system_role_text = out.effective_text;
            out.host_caveat = true;
        }
        if (input.scope == Scope::Local) {
            out.effective_user_role_text = out.builtin_user_instruction;
        }
    }

    // 261230 (LIAR PROVENANCE): an all-Inherit chain that resolves to nothing
    // left the default Builtin winner in place, so Common / Local / User-GGUF
    // read as the OpenAI built-in default while the box was empty and nothing
    // is sent. Those scopes have NO built-in system prompt; the truthful
    // terminal is BuiltinNoSystem. The OpenAI scope keeps Builtin because its
    // built-in text truly IS sent (effective_includes_system is true there).
    if (out.winner == Winner::Builtin && !out.effective_includes_system) {
        out.winner = Winner::BuiltinNoSystem;
    }

    if (input.draft_present) {
        out.has_draft = true;
        out.draft_mode = input.draft.mode;
        if (input.draft.mode == SystemPromptMode::Custom ||
            input.draft.mode == SystemPromptMode::Empty) {
            out.draft_text = input.draft.text;
            if (input.draft.mode == SystemPromptMode::Empty) out.draft_text.clear();
        }
        out.draft_changed = !SameState(input.draft, SavedState(input, resolved));
    }
    return out;
}

RouteView ToRouteView(const View& view) {
    RouteView out;
    out.invalid = view.invalid;
    out.effective_includes_system = view.effective_includes_system;
    out.effective_text = view.effective_text;
    out.builtin_system_text = view.builtin_system_text;
    out.builtin_user_instruction = view.builtin_user_instruction;
    out.user_gguf_model_dependent = view.user_gguf_model_dependent;
    out.host_caveat = view.host_caveat;
    out.effective_system_role_text = view.effective_system_role_text;
    out.effective_user_role_text = view.effective_user_role_text;
    out.builtin_schematic_openai = view.builtin_schematic_openai;
    out.official_hymt3_reference = view.official_hymt3_reference;
    return out;
}

} // namespace

View BuildView(const ViewInput& input) {
    if (input.scope == Scope::Google) {
        View out;
        out.scope = input.scope;
        out.applicability = Applicability::NotApplicable;
        out.winner = Winner::NotApplicable;
        return out;
    }
    if (input.scope != Scope::Common) return BuildScopedView(input);

    View out = BuildScopedView(input);
    out.route_dependent = true;
    ViewInput openai_input = input;
    openai_input.scope = Scope::OpenAi;
    openai_input.draft_present = false;
    out.openai_branch = ToRouteView(BuildScopedView(openai_input));
    ViewInput local_input = input;
    local_input.scope = Scope::Local;
    local_input.draft_present = false;
    out.local_branch = ToRouteView(BuildScopedView(local_input));
    return out;
}

} // namespace emebalachat::system_prompt_editor_core
