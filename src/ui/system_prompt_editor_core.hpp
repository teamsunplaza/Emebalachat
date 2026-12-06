#pragma once

#include "config.hpp"

namespace emebalachat::system_prompt_editor_core {

enum class Scope { Common, OpenAi, Local, UserGguf, Google };
enum class Winner { Common, OpenAi, Profile, Local, UserGguf, Builtin, Invalid, NotApplicable };
enum class Applicability { Applies, NotApplicable };

struct ProfileInput {
    SystemPromptScopeState prompt;
    std::string name;
};

struct ViewInput {
    Scope scope = Scope::Common;
    SystemPromptScopeState common;
    SystemPromptScopeState openai;
    SystemPromptScopeState local;
    SystemPromptScopeState user_gguf;
    const ProfileInput* active_profile = nullptr;
    std::string source_lang;
    std::string target_lang;
    std::string prompt_template;
    std::string preview_source_text = "<source>";
    bool draft_present = false;
    SystemPromptScopeState draft;
};

struct RouteView {
    bool invalid = false;
    bool effective_includes_system = false;
    std::string effective_text;
    std::string builtin_system_text;
    std::string builtin_user_instruction;
};

struct View {
    Scope scope = Scope::Common;
    Applicability applicability = Applicability::Applies;
    Winner winner = Winner::Builtin;
    std::string winner_name;
    SystemPromptMode mode = SystemPromptMode::Inherit;
    bool invalid = false;
    bool draft_changed = false;
    bool has_draft = false;
    SystemPromptMode draft_mode = SystemPromptMode::Inherit;
    std::string draft_text;
    bool effective_includes_system = false;
    std::string effective_text;
    bool builtin_includes_system = false;
    std::string builtin_system_text;
    std::string builtin_user_instruction;
    bool route_dependent = false;
    RouteView openai_branch;
    RouteView local_branch;
};

const char* ScopeToken(Scope scope);
const char* WinnerToken(Winner winner);
const char* ModeToken(SystemPromptMode mode);
View BuildView(const ViewInput& input);

} // namespace emebalachat::system_prompt_editor_core
