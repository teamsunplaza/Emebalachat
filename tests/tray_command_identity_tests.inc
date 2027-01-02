// 261209_0001 U1: tray command identity is proven at issuance, not by pinning
// the old numeric bands. This file is self-contained for later registration
// (tray.hpp for TrayLanguageEngineFor / kTrayRecentLanguageCapacity, the model
// header for the typed table, plan and resolver).
#include "../src/ui/tray.hpp"
#include "../src/ui/tray_command_model.hpp"

#include <algorithm>
#include <initializer_list>
#include <iostream>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace tray_command_identity_tests {

using emebalachat::BuildLanguageMenuView;
using emebalachat::BuildTrayLanguageMenuPlan;
using emebalachat::BuiltinLanguageModel;
using emebalachat::kTrayDynamicCommandBase;
using emebalachat::LanguageContext;
using emebalachat::LanguageEngine;
using emebalachat::LanguageMenuView;
using emebalachat::PublishBuiltinLanguageModel;
using emebalachat::PublishOpenAiDeclaredLanguages;
using emebalachat::TrayCommand;
using emebalachat::TrayCommandTable;
using emebalachat::TrayLanguageGhost;
using emebalachat::TrayMenuPlan;
using emebalachat::UserLanguage;
using emebalachat::language_palette::PickerInit;
using emebalachat::language_palette::PickerRole;
using emebalachat::language_palette::PickerSurface;

class PublishedViewState {
public:
    PublishedViewState()
        : declaration_(CaptureDeclaration()), model_(emebalachat::BuiltinLanguageModelSnapshot()) {
        PublishOpenAiDeclaredLanguages({});
        PublishBuiltinLanguageModel(BuiltinLanguageModel::Mt3);
    }
    ~PublishedViewState() {
        PublishOpenAiDeclaredLanguages(declaration_);
        PublishBuiltinLanguageModel(model_);
    }
    PublishedViewState(const PublishedViewState&) = delete;
    PublishedViewState& operator=(const PublishedViewState&) = delete;

private:
    static std::vector<std::string> CaptureDeclaration() {
        std::vector<std::string> result;
        for (const auto& language : emebalachat::GetSupportedLanguages()) {
            if (emebalachat::OpenAiLanguageDeclared(language.code)) result.push_back(language.code);
        }
        return result;
    }
    std::vector<std::string> declaration_;
    BuiltinLanguageModel model_;
};

bool SameAction(const TrayCommand& lhs, const TrayCommand& rhs) {
    return lhs.kind == rhs.kind && lhs.context == rhs.context && lhs.role == rhs.role &&
           lhs.engine_index == rhs.engine_index && lhs.payload == rhs.payload &&
           lhs.recent_code == rhs.recent_code && lhs.picker.surface == rhs.picker.surface &&
           lhs.picker.role == rhs.picker.role && lhs.picker.engine == rhs.picker.engine &&
           lhs.picker.source_code == rhs.picker.source_code &&
           lhs.picker.target_code == rhs.picker.target_code;
}

bool CheckPlan(TrayCommandTable& commands, const TrayMenuPlan& plan, std::set<UINT>& ids) {
    for (const emebalachat::TrayMenuRow& row : plan.rows) {
        if (row.kind != emebalachat::TrayMenuRow::Kind::Action) {
            if (row.id != 0) return false;
            continue;
        }
        if (row.id == 0 || !ids.insert(row.id).second) return false;
        const TrayCommand* command = emebalachat::ResolveTrayMenuAction(commands, row.id);
        if (command == nullptr || !SameAction(*command, row.command)) return false;
    }
    return true;
}

void TestAllocationAndDuplicateFixed() {
    std::cout << "[RUN] Testing tray identity allocation and duplicate fixed ids..." << std::endl;
    const int before = g_failed_count;
    TrayCommandTable commands;
    TrayCommand first;
    first.kind = TrayCommand::Kind::ToggleActive;
    TrayCommand second = first;
    second.kind = TrayCommand::Kind::ToggleSound;
    const UINT original = commands.IssueFixed(2300, first);
    const UINT duplicate = commands.IssueFixed(2300, second);
    TEST_CHECK(original == 2300 && duplicate != original && duplicate >= kTrayDynamicCommandBase &&
                   duplicate < 0x10000,
               "tray-identity: duplicate fixed ids are reissued without changing the original");
    TEST_CHECK(commands.Find(original) != nullptr && commands.Find(duplicate) != nullptr &&
                   commands.Find(original)->kind == TrayCommand::Kind::ToggleActive &&
                   commands.Find(duplicate)->kind == TrayCommand::Kind::ToggleSound,
               "tray-identity: both duplicate-fixed actions round-trip independently");
    TrayCommand same_action = first;
    const UINT duplicate_same_action = commands.IssueFixed(2300, same_action);
    TEST_CHECK(duplicate_same_action != original &&
                   commands.Find(duplicate_same_action) != nullptr &&
                   commands.Find(duplicate_same_action)->kind == TrayCommand::Kind::ToggleActive,
               "tray-identity: duplicate fixed registration gets a new id even for the same action");
    const UINT out_of_range = commands.IssueFixed(0x10000, TrayCommand{});
    const UINT fixed_alias = commands.IssueFixed(2301, second);
    TEST_CHECK(out_of_range >= kTrayDynamicCommandBase && out_of_range < 0x10000 &&
                   out_of_range != fixed_alias &&
                   commands.Find(out_of_range)->kind == TrayCommand::Kind::None &&
                   commands.Find(fixed_alias)->kind == TrayCommand::Kind::ToggleSound,
               "tray-identity: out-of-range fixed ids and duplicate aliases get unique actions");
    TrayCommandTable exhausted;
    exhausted.SetNextDynamicForTest(0x10000);
    TEST_CHECK(exhausted.IssueDynamic(first) == 0 && exhausted.size() == 0,
               "tray-identity: 16-bit exhaustion refuses issuance instead of wrapping");
    TEST_CHECK(TrayCommandTable{}.Find(0) == nullptr &&
                   TrayCommandTable{}.Find(0xFFFF) == nullptr,
               "tray-identity: unknown ids resolve to no action");
    TrayCommandTable fixed_after_exhaustion;
    fixed_after_exhaustion.SetNextDynamicForTest(0x10000);
    TEST_CHECK(fixed_after_exhaustion.IssueFixed(2300, first) == 2300,
               "tray-identity: dynamic exhaustion does not block an unused fixed id");
    TrayCommandTable high_preferred;
    const UINT last_dynamic = high_preferred.IssueFixed(0xFFFF, second);
    TEST_CHECK(last_dynamic == kTrayDynamicCommandBase && last_dynamic < 0x10000 &&
                   high_preferred.Find(last_dynamic) != nullptr &&
                   high_preferred.Find(last_dynamic)->kind == TrayCommand::Kind::ToggleSound,
               "tray-identity: a high preferred id is reissued inside the 16-bit range");
    if (g_failed_count == before) {
        std::cout << "[PASS] Tray command allocation checks passed." << std::endl;
    }
}

PickerInit Request(PickerSurface surface, PickerRole role, LanguageEngine engine) {
    PickerInit init;
    init.surface = surface;
    init.role = role;
    init.engine = engine;
    init.source_code = "AUTO";
    init.target_code = "KO";
    return init;
}

void TestLanguageMatrix() {
    std::cout << "[RUN] Testing tray identity engine/user/role matrix..." << std::endl;
    const int before = g_failed_count;
    PublishedViewState published_state;
    const LanguageEngine engines[] = {LanguageEngine::Google, LanguageEngine::HyMt2,
                                      LanguageEngine::OpenAi, LanguageEngine::UserGguf};
    const LanguageEngine auto_engine = emebalachat::TrayLanguageEngineFor(0);
    if (auto_engine != LanguageEngine::Google) {
        TEST_CHECK(false, "tray-identity: tray index zero resolves to the Google/auto view");
    }
    const PickerSurface surfaces[] = {PickerSurface::TrayTyping, PickerSurface::TrayTooltip};
    const PickerRole roles[] = {PickerRole::Source, PickerRole::Target};
    const std::size_t user_counts[] = {0, 1, 2, 6, 7, 64};
    bool unique = true;
    bool round_trip = true;
    bool source_auto = true;
    std::size_t plans_checked = 0;
    for (LanguageEngine engine : engines) {
        for (std::size_t count : user_counts) {
            std::vector<UserLanguage> users;
            for (std::size_t i = 0; i < count; ++i) {
                UserLanguage user;
                user.native_name = "Custom" + std::to_string(i);
                user.english_name = "Custom English " + std::to_string(i);
                if (i % 4 == 0) user.code = "KO";
                if (i % 4 == 1) user.code = "BO";
                if (i % 4 == 2) user.code = "";
                if (i % 4 == 3) user.code = "EN";
                users.push_back(std::move(user));
            }
            for (bool include_auto : {false, true}) {
                const LanguageMenuView merged = BuildLanguageMenuView(engine, include_auto, users);
                for (PickerSurface surface : surfaces) {
                    for (PickerRole role : roles) {
                        const LanguageContext context = surface == PickerSurface::TrayTooltip
                            ? LanguageContext::Drag : LanguageContext::Type;
                        TrayCommandTable commands;
                        std::set<UINT> ids;
                        TrayMenuPlan plan = BuildTrayLanguageMenuPlan(
                            commands, merged, "AUTO", "Auto Detect",
                            Request(surface, role, engine), TrayLanguageGhost{});
                        if (!CheckPlan(commands, plan, ids)) {
                            unique = false;
                            round_trip = false;
                        }
                        bool found_auto = false;
                        for (const emebalachat::TrayMenuRow& row : plan.rows) {
                            const TrayCommand* command = commands.Find(row.id);
                            if (command != nullptr && command->kind == TrayCommand::Kind::SelectLanguage &&
                                command->recent_code == "AUTO") found_auto = true;
                        }
                        if (found_auto != (include_auto && role == PickerRole::Source)) source_auto = false;
                        if (include_auto) {
                            bool has_auto = false;
                            for (const auto* row : merged.registry) has_auto |= row->code == "AUTO";
                            if (!has_auto) source_auto = false;
                        }
                        TrayCommand recent;
                        recent.kind = TrayCommand::Kind::SelectLanguage;
                        recent.context = context;
                        recent.role = PickerRole::Target;
                        recent.payload = "Korean";
                        recent.recent_code = "KO";
                        const UINT recent_id = commands.IssueDynamic(recent);
                        if (!ids.insert(recent_id).second || commands.Find(recent_id) == nullptr) unique = false;
                        TrayCommand swap;
                        swap.kind = context == LanguageContext::Type ? TrayCommand::Kind::SwapType
                                                                      : TrayCommand::Kind::SwapDrag;
                        const UINT swap_id = commands.IssueFixed(context == LanguageContext::Type ? 2020 : 2600, swap);
                        if (!ids.insert(swap_id).second || !SameAction(*commands.Find(swap_id), swap)) unique = false;
                        ++plans_checked;
                    }
                }
            }
        }
    }
    TEST_CHECK(unique, "tray-identity: every plan plus user/MRU/swap id is pairwise unique");
    TEST_CHECK(round_trip, "tray-identity: every issued id resolves to its exact typed payload");
    TEST_CHECK(source_auto, "tray-identity: AUTO exists only in source-role registry views");
    TEST_CHECK(plans_checked == 4 * 6 * 2 * 2 * 2,
               "tray-identity: engine x user-count x include-auto x surface x role matrix ran");
    if (g_failed_count == before) {
        std::cout << "[PASS] Tray command identity matrix passed (" << plans_checked << " plans)." << std::endl;
    }
}

void TestSharedFourSurfaceIssuance() {
    std::cout << "[RUN] Testing one command table across all four tray language surfaces..." << std::endl;
    const int before = g_failed_count;
    PublishedViewState published_state;
    TrayCommandTable commands;
    std::set<UINT> ids;
    bool ok = true;
    for (LanguageContext context : {LanguageContext::Type, LanguageContext::Drag}) {
        TrayCommand swap;
        swap.kind = context == LanguageContext::Type ? TrayCommand::Kind::SwapType
                                                     : TrayCommand::Kind::SwapDrag;
        const UINT swap_id = commands.IssueFixed(context == LanguageContext::Type ? 2020 : 2600, swap);
        if (!ids.insert(swap_id).second || !SameAction(*commands.Find(swap_id), swap)) ok = false;
    }
    for (LanguageEngine engine : {LanguageEngine::Google, LanguageEngine::HyMt2,
                                  LanguageEngine::OpenAi, LanguageEngine::UserGguf}) {
        std::vector<UserLanguage> users;
        for (std::size_t i = 0; i < 64; ++i) {
            UserLanguage user;
            user.native_name = "SharedUser" + std::to_string(i);
            user.english_name = "Shared English " + std::to_string(i);
            user.code = i % 3 == 0 ? "" : (i % 3 == 1 ? "KO" : "BO");
            users.push_back(std::move(user));
        }
        const LanguageMenuView source = BuildLanguageMenuView(engine, true, users);
        const LanguageMenuView target = BuildLanguageMenuView(engine, false, users);
        std::size_t surface_index = 0;
        for (bool drag : {false, true}) {
            for (PickerRole role : {PickerRole::Source, PickerRole::Target}) {
                const PickerSurface surface = drag ? PickerSurface::TrayTooltip
                                                   : PickerSurface::TrayTyping;
                const LanguageMenuView& view = role == PickerRole::Source ? source : target;
                const LanguageContext context = drag ? LanguageContext::Drag : LanguageContext::Type;
                TrayLanguageGhost ghost;
                if (role == PickerRole::Target) {
                    ghost.kind = TrayLanguageGhost::Kind::Registry;
                    ghost.code = "BO";
                }
                TrayMenuPlan plan = BuildTrayLanguageMenuPlan(
                    commands, view, "AUTO", "Twi", Request(surface, role, engine), ghost);
                if (!CheckPlan(commands, plan, ids)) ok = false;
                for (const auto& row : plan.rows) {
                    if (row.kind != emebalachat::TrayMenuRow::Kind::Action) continue;
                    const TrayCommand* command = commands.Find(row.id);
                    if (command == nullptr || command->context != context ||
                        command->role != role || command->kind == TrayCommand::Kind::None) {
                        if (!(command != nullptr && command->kind == TrayCommand::Kind::Noop)) ok = false;
                    }
                }
                for (std::size_t i = 0; i < emebalachat::kTrayRecentLanguageCapacity; ++i) {
                    TrayCommand recent;
                    recent.kind = TrayCommand::Kind::SelectLanguage;
                    recent.context = context;
                    recent.role = PickerRole::Target;
                    recent.payload = "Korean";
                    recent.recent_code = "KO";
                    const UINT id = commands.IssueDynamic(recent);
                    if (!ids.insert(id).second || commands.Find(id) == nullptr) ok = false;
                }
                TrayCommand search;
                search.kind = TrayCommand::Kind::OpenPicker;
                search.context = context;
                search.role = PickerRole::Target;
                search.picker = Request(surface, PickerRole::Target, engine);
                const UINT search_id = commands.IssueDynamic(search);
                if (!ids.insert(search_id).second || !SameAction(*commands.Find(search_id), search)) ok = false;
                ++surface_index;
            }
        }
        if (surface_index != 4) ok = false;
    }
    const UINT fixed_ids[] = {2001, 2010, 2011, 2012, 2013, 2014, 2015, 2016, 2017, 2018,
                              2030, 2035, 2040, 2050, 2055, 2060, 2065, 2070, 2300,
                              2301, 2381, 2382, 2383, 2865, 2866};
    for (UINT id : fixed_ids) {
        TrayCommand fixed;
        fixed.kind = id == 2300 ? TrayCommand::Kind::SetUiLanguage
                     : id == 2301 ? TrayCommand::Kind::OpenPicker
                     : id == 2010 ? TrayCommand::Kind::SelectEngine
                     : TrayCommand::Kind::Noop;
        const UINT issued = commands.IssueFixed(id, fixed);
        if (issued != id || !ids.insert(issued).second ||
            !SameAction(*commands.Find(issued), fixed)) ok = false;
    }
    TEST_CHECK(ok, "tray-identity: fixed ids, four full language surfaces and MRU share one unique table");
    TEST_CHECK(ids.size() > 800,
               "tray-identity: maximal user rows and both recent blocks were actually issued");
    if (g_failed_count == before) {
        std::cout << "[PASS] Shared four-surface tray issuance passed (" << ids.size() << " ids)." << std::endl;
    }
}

void TestEveryTypedActionRoundTrips() {
    std::cout << "[RUN] Testing every typed tray action round-trip..." << std::endl;
    const int before = g_failed_count;
    const TrayCommand::Kind kinds[] = {
        TrayCommand::Kind::ToggleActive, TrayCommand::Kind::SelectEngine,
        TrayCommand::Kind::SelectLanguage, TrayCommand::Kind::OpenPicker,
        TrayCommand::Kind::SetUiLanguage, TrayCommand::Kind::SwapType,
        TrayCommand::Kind::SwapDrag, TrayCommand::Kind::ToggleAutoSend,
        TrayCommand::Kind::ToggleBackTranslate, TrayCommand::Kind::ToggleSound,
        TrayCommand::Kind::ToggleBadge, TrayCommand::Kind::ToggleStartWithWindows,
        TrayCommand::Kind::OpenCheatSheet, TrayCommand::Kind::OpenAbout,
        TrayCommand::Kind::Exit, TrayCommand::Kind::OpenGgufManager,
        // 270101 W1R-3C: Kind::OpenEngineLoadSettings removed (unreachable).
        TrayCommand::Kind::OpenOpenAiSettings,
        TrayCommand::Kind::OpenSettingsHub, TrayCommand::Kind::OpenUserLangAdd,
        TrayCommand::Kind::OpenUserLangManage, TrayCommand::Kind::SelectTheme,
        TrayCommand::Kind::Noop,
    };
    TrayCommandTable commands;
    std::set<UINT> ids;
    bool ok = true;
    for (std::size_t i = 0; i < sizeof(kinds) / sizeof(kinds[0]); ++i) {
        TrayCommand command;
        command.kind = kinds[i];
        command.context = i % 2 ? LanguageContext::Drag : LanguageContext::Type;
        command.role = i % 2 ? PickerRole::Target : PickerRole::Source;
        command.engine_index = static_cast<int>(i % 4);
        command.payload = "payload" + std::to_string(i);
        command.recent_code = "KO";
        command.picker = Request(i % 2 ? PickerSurface::TrayTooltip : PickerSurface::TrayTyping,
                                 command.role, LanguageEngine::OpenAi);
        const UINT id = commands.IssueDynamic(command);
        if (!ids.insert(id).second || !SameAction(*commands.Find(id), command)) ok = false;
    }
    TEST_CHECK(ok, "tray-identity: every action kind preserves its complete typed payload");
    if (g_failed_count == before) {
        std::cout << "[PASS] Every typed tray action round-trips." << std::endl;
    }
}

void TestGhostAndSpecialActions() {
    std::cout << "[RUN] Testing tray identity ghosts and special actions..." << std::endl;
    const int before = g_failed_count;
    TrayCommandTable commands;
    TrayLanguageGhost ghost;
    ghost.kind = TrayLanguageGhost::Kind::Registry;
    ghost.code = "BO";
    const LanguageMenuView empty = BuildLanguageMenuView(LanguageEngine::Google, true, {});
    TrayMenuPlan plan = BuildTrayLanguageMenuPlan(commands, empty, "BO", "BO",
        Request(PickerSurface::TrayTyping, PickerRole::Target, LanguageEngine::Google), ghost);
    bool ghost_noop = false;
    for (const auto& row : plan.rows) {
        const TrayCommand* command = commands.Find(row.id);
        if (command != nullptr && command->kind == TrayCommand::Kind::Noop &&
            (row.flags & (MF_GRAYED | MF_CHECKED)) == (MF_GRAYED | MF_CHECKED)) ghost_noop = true;
    }
    TEST_CHECK(ghost_noop, "tray-identity: a ghost row is disabled, checked and typed Noop");
    TrayLanguageGhost user_ghost;
    user_ghost.kind = TrayLanguageGhost::Kind::User;
    user_ghost.label = "Twi";
    UserLanguage twi;
    twi.native_name = "Twi";
    const std::vector<UserLanguage> twi_users{twi};
    const LanguageMenuView free_form = BuildLanguageMenuView(LanguageEngine::OpenAi, true, twi_users);
    TrayCommandTable user_commands;
    TrayMenuPlan user_plan = BuildTrayLanguageMenuPlan(user_commands, free_form, "AUTO", "Twi",
        Request(PickerSurface::TrayTyping, PickerRole::Target, LanguageEngine::OpenAi), user_ghost);
    bool user_noop = false;
    bool user_payload = false;
    for (const auto& row : user_plan.rows) {
        const TrayCommand* command = user_commands.Find(row.id);
        if (command == nullptr) continue;
        if (command->kind == TrayCommand::Kind::Noop && row.label == "Twi") user_noop = true;
        if (command->kind == TrayCommand::Kind::SelectLanguage && command->payload == "Twi" &&
            command->role == PickerRole::Target) user_payload = true;
    }
    TEST_CHECK(user_noop && user_payload,
               "tray-identity: user ghosts are Noop while selectable code-less rows keep stored-name payloads");
    TrayCommand ui_auto;
    ui_auto.kind = TrayCommand::Kind::SetUiLanguage;
    ui_auto.payload = "auto";
    TrayCommand ui_search;
    ui_search.kind = TrayCommand::Kind::OpenPicker;
    ui_search.picker.surface = PickerSurface::TrayUiLanguage;
    const UINT auto_id = commands.IssueFixed(2300, ui_auto);
    const UINT search_id = commands.IssueFixed(2301, ui_search);
    TEST_CHECK(auto_id == 2300 && search_id == 2301 &&
                   commands.Find(auto_id)->payload == "auto" &&
                   commands.Find(search_id)->picker.surface == PickerSurface::TrayUiLanguage,
               "tray-identity: UI Auto/Search preserve fixed ids and exact payloads");
    if (g_failed_count == before) {
        std::cout << "[PASS] Tray ghost and special-action checks passed." << std::endl;
    }
}

void TestOpenAiAndBuiltinVariants() {
    std::cout << "[RUN] Testing tray identity declaration/model variants..." << std::endl;
    const int before = g_failed_count;
    PublishedViewState published_state;
    const std::size_t mt3 = BuildLanguageMenuView(LanguageEngine::HyMt2, false, {}).registry.size();
    PublishBuiltinLanguageModel(BuiltinLanguageModel::Mt2);
    const std::size_t mt2 = BuildLanguageMenuView(LanguageEngine::HyMt2, false, {}).registry.size();
    PublishBuiltinLanguageModel(BuiltinLanguageModel::Mt3);
    PublishOpenAiDeclaredLanguages({});
    TEST_CHECK(mt3 > mt2 && mt2 > 0,
               "tray-identity: MT3 and legacy MT2 views are both exercised");
    std::vector<std::vector<std::string>> declarations = {
        {}, {"EN"}, {"EN", "KO", "JA"}, {"KO"}};
    std::vector<std::string> all_openai;
    for (const auto& language : emebalachat::GetSupportedLanguages()) {
        if ((language.engine_mask & emebalachat::kLangOpenAi) != 0 && language.code != "AUTO") {
            all_openai.push_back(language.code);
        }
    }
    TEST_CHECK(all_openai.size() == emebalachat::kMaxOpenAiDeclaredLanguages,
               "tray-identity: the full OpenAI declaration fixture covers 107 targets");
    declarations.push_back(all_openai);
    bool ok = true;
    for (const auto& declaration : declarations) {
        PublishOpenAiDeclaredLanguages(declaration);
        for (bool include_auto : {false, true}) {
            TrayCommandTable commands;
            const LanguageMenuView view = BuildLanguageMenuView(LanguageEngine::OpenAi, include_auto, {});
            TrayMenuPlan plan = BuildTrayLanguageMenuPlan(commands, view, "AUTO", "Auto Detect",
                Request(PickerSurface::TrayTyping, PickerRole::Source, LanguageEngine::OpenAi), {});
            std::set<UINT> ids;
            ok &= CheckPlan(commands, plan, ids);
        }
    }
    TEST_CHECK(ok, "tray-identity: OpenAI declaration 0/1/3/107 variants round-trip");
    if (g_failed_count == before) {
        std::cout << "[PASS] Tray declaration/model checks passed." << std::endl;
    }
}

PickerInit MakeTrayPickerRequest(language_palette::PickerSurface surface,
                                PickerRole role,
                                LanguageEngine engine,
                                const std::string& src,
                                const std::string& tgt,
                                const std::vector<UserLanguage>& users) {
    PickerInit init;
    init.surface = surface;
    init.role = role;
    init.engine = engine;
    // 261209_0001 fix-list-1 L-02/L-08 (integration): the producer seeds
    // through the shared language_palette::PickerSeedFromStored conditional
    // rule - registered user spellings (including code-less names) stay raw,
    // registry tokens keep their normalized seed - while menu display checks
    // use their own normalized values.
    init.source_code = language_palette::PickerSeedFromStored(users, src);
    init.target_code = language_palette::PickerSeedFromStored(users, tgt);
    init.user_languages = users;
    return init;
}

void TestRawPickerSeedsAndCodeLessCommit() {
    std::cout << "[RUN] Testing 261209_0001 tray raw picker seeds + code-less Enter..."
              << std::endl;
    const int before = g_failed_count;
    UserLanguage code_less;
    code_less.native_name = "Twi";
    code_less.english_name = "Twi Custom Language";
    const std::vector<UserLanguage> users{code_less};
    const LanguageEngine engines[] = {LanguageEngine::OpenAi, LanguageEngine::UserGguf};
    const PickerSurface surfaces[] = {PickerSurface::TrayTyping, PickerSurface::TrayTooltip};
    const PickerRole roles[] = {PickerRole::Source, PickerRole::Target};
    bool raw_seeds = true;
    bool user_selected = true;
    bool correct_commit = true;
    bool auto_not_committed = true;
    for (LanguageEngine engine : engines) {
        for (PickerSurface surface : surfaces) {
            for (PickerRole role : roles) {
                const LanguageContext context = surface == PickerSurface::TrayTooltip
                    ? LanguageContext::Drag : LanguageContext::Type;
                // The ACTIVE role's current value is what preselects, so the
                // code-less name sits in BOTH pair slots to exercise the
                // stored-name path for Source and Target roles alike (a
                // registry pin like "AUTO" in the source slot would preselect
                // the AUTO row by design - that shipped case is pinned by the
                // palette seed suite).
                const std::string src = "Twi Custom Language";
                const std::string tgt = "Twi Custom Language";
                const PickerInit seed = MakeTrayPickerRequest(surface, role, engine,
                                                              src, tgt, users);
                raw_seeds &= seed.source_code == src && seed.target_code == tgt;
                const LanguageMenuView merged = BuildLanguageMenuView(
                    engine, role == PickerRole::Source, users);
                TrayCommandTable commands;
                TrayMenuPlan plan = BuildTrayLanguageMenuPlan(
                    commands, merged, NormalizeLanguageCode(tgt), tgt,
                    seed, TrayLanguageGhost{});
                bool open_picker = false;
                for (const auto& row : plan.rows) {
                    const TrayCommand* command = commands.Find(row.id);
                    if (command == nullptr || command->kind != TrayCommand::Kind::OpenPicker) continue;
                    open_picker = command->context == context && command->role == role &&
                        command->picker.source_code == src &&
                        command->picker.target_code == tgt &&
                        command->picker.user_languages.size() == 1 &&
                        command->picker.user_languages[0].code.empty();
                }
                raw_seeds &= open_picker;
                language_palette::PickerState state(seed);
                const UserLanguage* selected_user = state.UserForRow(state.selected());
                user_selected &= selected_user != nullptr &&
                    selected_user->english_name == code_less.english_name;
                const auto resolution = state.Apply(language_palette::PickerCommand::Commit);
                correct_commit &= resolution.committed && resolution.row != nullptr &&
                    state.UserForRow(resolution.row) == selected_user &&
                    language_palette::PickerState::PayloadOf(resolution.row) == tgt &&
                    resolution.row->code.empty();
                auto_not_committed &= resolution.row == nullptr || resolution.row->code != "AUTO";
            }
        }
    }
    TEST_CHECK(raw_seeds,
               "tray L-02/L-08: all four picker requests keep the shared conditional seed "
               "(raw stored names for registered users, normalized otherwise)");
    TEST_CHECK(user_selected,
               "tray L-02: code-less stored target name preselects its user row on all surfaces");
    TEST_CHECK(correct_commit,
               "tray L-02: Enter commits the code-less user row and stored-name payload");
    TEST_CHECK(auto_not_committed,
               "tray L-02: Enter cannot commit an unintended AUTO registry row");
    if (g_failed_count == before) {
        std::cout << "[PASS] Tray raw picker seed and code-less Enter checks passed."
                  << std::endl;
    }
}

void TestPointerLifetimeContract() {
    std::cout << "[RUN] Testing 261209_0001 Find pointer-lifetime contract..." << std::endl;
    const int before = g_failed_count;
    TrayCommandTable commands;
    TrayCommand toggle;
    toggle.kind = TrayCommand::Kind::ToggleActive;
    const UINT id = commands.IssueFixed(2001, toggle);
    TEST_CHECK(commands.Find(id) != nullptr && commands.Contains(id),
               "tray T-07: Find resolves while the command table is unchanged");
    TrayCommand second;
    second.kind = TrayCommand::Kind::ToggleSound;
    commands.IssueDynamic(second);
    TEST_CHECK(commands.Find(id) != nullptr && commands.Find(id)->kind == toggle.kind,
               "tray T-07: reacquire Find after issuance instead of retaining a pointer");
    if (g_failed_count == before) {
        std::cout << "[PASS] Tray Find pointer-lifetime checks passed." << std::endl;
    }
}

void RegisterTests() {
    TestAllocationAndDuplicateFixed();
    TestRawPickerSeedsAndCodeLessCommit();
    TestPointerLifetimeContract();
    TestLanguageMatrix();
    TestSharedFourSurfaceIssuance();
    TestEveryTypedActionRoundTrips();
    TestGhostAndSpecialActions();
    TestOpenAiAndBuiltinVariants();
}

} // namespace tray_command_identity_tests
