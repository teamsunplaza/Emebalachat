#include <set>
#include <type_traits>

#include "../src/ui/dpi.hpp"

// ===========================================================================
// 261209_0001 U4 (v0.10.13 language-settings): typed custom-user-language rows
// in the shared translation picker, plus visible Source/Target Tab guidance.
//
// Self-contained SECTION A suite. It creates no window and never calls the
// modal picker. Later integration adds this include and calls
// TestPaletteUserLanguageRows() from tests/run_tests.cpp.
// ===========================================================================

static void TestPaletteUserRowsOpenAiAndGguf() {
    std::cout << "[RUN] Testing 261209_0001 U4 palette OpenAI/GGUF user rows..." << std::endl;
    using language_palette::PickerInit;
    using language_palette::PickerRole;
    using language_palette::PickerState;
    using language_palette::PickerSurface;

    UserLanguage first;
    first.native_name = "한국어 사용자 변형";
    first.english_name = "Custom Korean Variant";
    UserLanguage second;
    second.native_name = "Na'vi";
    second.english_name = "Navi Language";

    const LanguageMenuView full_source = BuildLanguageMenuView(LanguageEngine::OpenAi, true, {});
    const std::size_t source_registry_count = full_source.registry.size();
    const std::size_t first_user = source_registry_count;
    const std::size_t second_user = source_registry_count + 1;
    const LanguageEngine engines[] = {LanguageEngine::OpenAi, LanguageEngine::UserGguf};
    for (const LanguageEngine engine : engines) {
        PickerInit init;
        init.surface = PickerSurface::TrayTyping;
        init.role = PickerRole::Source;
        init.engine = engine;
        init.user_languages = {first, second};
        PickerState state(init);
        if (state.hits().size() <= second_user) {
            TEST_CHECK(false, "U4 OpenAI/GGUF: synthetic row fixture is present");
            continue;
        }

        TEST_CHECK(state.hits().size() == state.pool().size(),
                   "U4 OpenAI/GGUF: the empty query exposes the whole pool");
        TEST_CHECK(state.hits().size() == source_registry_count + 2,
               "U4 OpenAI/GGUF: both code-less rows join the source pool");
    TEST_CHECK(state.UserForRow(state.hits()[first_user].language) == &state.init().user_languages[0],
               "U4 OpenAI/GGUF: first user row owns its synthetic LanguageInfo");
    TEST_CHECK(state.UserForRow(state.hits()[second_user].language) == &state.init().user_languages[1],
               "U4 OpenAI/GGUF: config order is preserved after the registry rows");
    TEST_CHECK(state.IsUserRow(state.hits()[first_user].language) &&
                   !state.IsUserRow(state.hits()[0].language),
               "U4 OpenAI/GGUF: user/registry classification is pointer-based");
    TEST_CHECK(state.hits()[first_user].language->code.empty() &&
                   state.hits()[first_user].language->name_en == "Custom Korean Variant",
               "U4 OpenAI/GGUF: synthetic row keeps an empty code and stored name");

        TEST_CHECK(state.SetQuery("사용자 변형") &&
                       state.hits().size() == 1 &&
                       state.IsUserRow(state.hits()[0].language),
                   "U4 OpenAI/GGUF: native-name search finds a code-less row");
        TEST_CHECK(state.SetQuery("Custom Korean Variant") &&
                       state.hits().size() == 1 &&
                       state.IsUserRow(state.hits()[0].language),
                   "U4 OpenAI/GGUF: English/stored-name search finds a code-less row");
        TEST_CHECK(state.SetQuery("사용자") &&
                       state.hits().size() == 1 &&
                       state.IsUserRow(state.hits()[0].language),
                   "U4 OpenAI/GGUF: native-name substring search works");
        TEST_CHECK(state.SetQuery("navi language") &&
                       state.hits().size() == 1 &&
                       PickerState::PayloadOf(state.selected()) == "Navi Language",
                   "U4 OpenAI/GGUF: ASCII case folding works on custom names");

        state.ClearQuery();
        TEST_CHECK(state.SelectRow(static_cast<int>(first_user)),
                   "U4 OpenAI/GGUF: the synthetic row can be selected by its actual index");
        const auto resolution = state.Apply(language_palette::PickerCommand::Commit);
        TEST_CHECK(resolution.committed &&
                       PickerState::PayloadOf(resolution.row) == "Custom Korean Variant" &&
                       resolution.row->code.empty(),
                   "U4 OpenAI/GGUF: commit carries the stored name and an empty resolved code");
        TEST_CHECK(state.RowLabel(*resolution.row) ==
                       L"한국어 사용자 변형 (Custom Korean Variant)",
                   "U4 OpenAI/GGUF: the row label uses native and English names");
        TEST_CHECK(state.hits()[0].language->code == "AUTO",
                   "U4 OpenAI/GGUF: a registry row keeps its original resolved code");
    }
}

static void TestPaletteUserRowsCodedNamesAndGoogleCapability() {
    std::cout << "[RUN] Testing 261209_0001 U4 palette coded rows and Google filter..."
              << std::endl;
    using language_palette::PickerInit;
    using language_palette::PickerRole;
    using language_palette::PickerState;

    UserLanguage coded;
    coded.native_name = "우리말";
    coded.english_name = "Our Speech";
    coded.code = "KO";
    UserLanguage unsupported;
    unsupported.native_name = "Tibetan Custom";
    unsupported.english_name = "Custom Tibetan";
    unsupported.code = "BO";
    UserLanguage code_less;
    code_less.native_name = "Free Form Custom";
    code_less.english_name = "Freeform";
    UserLanguage duplicate;
    duplicate.native_name = "Another Korean";
    duplicate.english_name = "Another Korean";
    duplicate.code = "ko";

    PickerInit init;
    init.role = PickerRole::Target;
    init.engine = LanguageEngine::Google;
    init.target_code = "KO";
    init.user_languages = {coded, unsupported, code_less, duplicate};
    PickerState google(init);

    const auto count_rows = [](const PickerState& state, const char* code,
                               const char* stored_name) {
        int matches = 0;
        for (const LanguageSearchHit& hit : state.hits()) {
            if (hit.language->code == code &&
                PickerState::PayloadOf(hit.language) == stored_name) {
                ++matches;
            }
        }
        return matches;
    };
    TEST_CHECK(google.pool().size() ==
                   GetLanguagesForEngine(LanguageEngine::Google, false).size(),
               "U4 Google: one claimed registry row leaves one synthetic row in the pool");
    TEST_CHECK(count_rows(google, "KO", "Our Speech") == 1,
               "U4 Google: the coded custom row appears exactly once");
    TEST_CHECK(count_rows(google, "BO", "Custom Tibetan") == 0 &&
                   count_rows(google, "", "Freeform") == 0,
               "U4 Google: no-Google and code-less rows are filtered out");
    TEST_CHECK(google.selection() >= 0 &&
                   google.UserForRow(google.selected()) == &google.init().user_languages[0],
               "U4 Google: a resolved code preselects its claimed synthetic row");
    TEST_CHECK(google.SetQuery("우리말") && google.hits().size() == 1 &&
                   google.UserForRow(google.hits()[0].language) == &google.init().user_languages[0],
               "U4 Google: a coded row also searches its custom native name");
    TEST_CHECK(google.SetQuery("our speech") && google.hits().size() == 1 &&
                   PickerState::PayloadOf(google.hits()[0].language) == "Our Speech",
               "U4 Google: a coded row also searches its custom English name");

    PickerInit free_form = init;
    free_form.engine = LanguageEngine::OpenAi;
    free_form.user_languages = {coded, unsupported, code_less, duplicate};
    PickerState cloud(free_form);
    int ko_rows = 0;
    for (const LanguageSearchHit& hit : cloud.hits()) {
        if (hit.language->code == "KO") {
            ++ko_rows;
        }
    }
    const LanguageMenuView openai_view = BuildLanguageMenuView(LanguageEngine::OpenAi, false, {});
    TEST_CHECK(ko_rows == 1 &&
                   cloud.pool().size() == openai_view.registry.size() + 1,
               "U4 OpenAI: duplicate resolved codes keep only the first entry");
    TEST_CHECK(cloud.SetQuery("custom tibetan") && cloud.hits().size() == 1 &&
                   cloud.hits()[0].language->code == "BO",
               "U4 OpenAI: the row Google cannot serve remains searchable on OpenAI");
    TEST_CHECK(cloud.SetQuery("freeform") && cloud.hits().size() == 1 &&
                   cloud.hits()[0].language->code.empty(),
               "U4 OpenAI: a code-less row remains searchable on OpenAI");

    PickerInit local = init;
    local.engine = LanguageEngine::HyMt2;
    local.user_languages = {coded, code_less};
    PickerState local_state(local);
    TEST_CHECK(local_state.pool().size() == GetLanguagesForEngine(LanguageEngine::HyMt2, false).size(),
               "U4 local: the user vector never adds a custom row to the local pool");
    TEST_CHECK(!local_state.SetQuery("our speech") && local_state.hits().empty(),
               "U4 local: custom user names are not offered by the local engine");
    TEST_CHECK(local_state.selection() == -1,
               "U4 local: an empty search has no fabricated selection");
}

static void TestPaletteUserRowPreselectionAndRoleFlip() {
    std::cout << "[RUN] Testing 261209_0001 U4 palette user preselection and role flip..."
              << std::endl;
    using language_palette::PickerCommand;
    using language_palette::PickerInit;
    using language_palette::PickerRole;
    using language_palette::PickerState;
    using language_palette::PickerSurface;

    UserLanguage user;
    user.native_name = "Na'vi";
    user.english_name = "Navi Language";
    UserLanguage second;
    second.native_name = "Klingon";
    second.english_name = "Klingon Language";

    PickerInit init;
    init.surface = PickerSurface::TrayTyping;
    init.role = PickerRole::Source;
    init.engine = LanguageEngine::OpenAi;
    init.source_code = "Navi Language";
    init.target_code = "na'vi";
    init.user_languages = {user, second};
    PickerState stored(init);
    TEST_CHECK(stored.UserForRow(stored.selected()) == &stored.init().user_languages[0],
               "U4 preselection: stored English name resolves the synthetic row");
    init.source_code = "na'vi";
    PickerState native(init);
    TEST_CHECK(native.UserForRow(native.selected()) == &native.init().user_languages[0],
               "U4 preselection: native name resolves the synthetic row");
    PickerInit native_init;
    native_init.role = PickerRole::Source;
    native_init.engine = LanguageEngine::OpenAi;
    native_init.source_code = "No English";
    UserLanguage native_only_language;
    native_only_language.native_name = "No English";
    native_init.user_languages = {native_only_language};
    PickerState native_only(native_init);
    TEST_CHECK(native_only.UserForRow(native_only.selected()) ==
                   &native_only.init().user_languages[0] &&
                   native_only.RowLabel(*native_only.selected()) == L"No English",
               "U4 preselection: native-only labels do not fabricate English text");

    init.source_code = "Korean";
    PickerState flipped(init);
    const LanguageMenuView openai_source = BuildLanguageMenuView(LanguageEngine::OpenAi, true, {});
    const LanguageMenuView openai_target = BuildLanguageMenuView(LanguageEngine::OpenAi, false, {});
    const std::size_t source_size = openai_source.registry.size() + 2;
    const std::size_t target_size = openai_target.registry.size() + 2;
    TEST_CHECK(flipped.pool().size() == source_size &&
                   flipped.UserForRow(flipped.hits()[0].language) == nullptr,
               "U4 role flip: source includes the synthetic user group");
    const auto resolution = flipped.Apply(PickerCommand::FlipRole);
    TEST_CHECK(resolution.changed && flipped.role() == PickerRole::Target,
               "U4 role flip: FlipRole reports the role transition");
    const auto find_user_hit = [](const PickerState& state, const UserLanguage* user) {
        for (const auto& hit : state.hits()) {
            if (state.UserForRow(hit.language) == user) return hit.language;
        }
        return static_cast<const LanguageInfo*>(nullptr);
    };
    TEST_CHECK(flipped.pool().size() == target_size &&
                   find_user_hit(flipped, &flipped.init().user_languages[0]) != nullptr &&
                   find_user_hit(flipped, &flipped.init().user_languages[1]) != nullptr,
               "U4 role flip: target drops AUTO and keeps both stored user rows");
    if (flipped.pool().size() != target_size ||
        find_user_hit(flipped, &flipped.init().user_languages[0]) == nullptr ||
        find_user_hit(flipped, &flipped.init().user_languages[1]) == nullptr) {
        std::cout << "[NOTE] U4 target pool=" << flipped.pool().size()
                  << " expected=" << target_size << std::endl;
    }
    const bool has_registry_auto = std::any_of(flipped.pool().begin(), flipped.pool().end(),
        [](const LanguageInfo* row) { return row != nullptr && row->code == "AUTO"; });
    flipped.SetQuery("auto");
    bool target_auto_hit = false;
    for (const auto& hit : flipped.hits()) {
        if (hit.language != nullptr && hit.language->code == "AUTO") target_auto_hit = true;
    }
    TEST_CHECK(!has_registry_auto && !target_auto_hit,
               "U4 role flip: neither the target pool nor its search hits offer AUTO");
    TEST_CHECK(flipped.PinnedAbsentLanguage() == nullptr,
               "U4 role flip: a persisted AUTO target is never a registry ghost");
    flipped.Apply(PickerCommand::FlipRole);
    TEST_CHECK(flipped.pool().size() == source_size && flipped.query() == "auto" &&
                   flipped.selected() != nullptr && flipped.selected()->code == "AUTO",
               "U4 role flip: flipping back restores AUTO and keeps the query");

    PickerInit ghost_init;
    ghost_init.engine = LanguageEngine::HyMt2;
    ghost_init.role = PickerRole::Target;
    ghost_init.target_code = "Korean";
    PickerState target_ghost(ghost_init);
    TEST_CHECK(target_ghost.PinnedAbsentLanguage() == nullptr,
               "U4 role flip: a target still finds its offered registry pin through the "
               "AUTO-inclusive capability check");
    ghost_init.engine = LanguageEngine::OpenAi;
    ghost_init.target_code = "No Such Target";
    PickerState absent_cloud(ghost_init);
    TEST_CHECK(absent_cloud.PinnedAbsentLanguage() == nullptr,
               "U4 role flip: an unknown free-form target is not a registry ghost");
    ghost_init.engine = LanguageEngine::Google;
    ghost_init.target_code = "BO";
    PickerState absent_google(ghost_init);
    TEST_CHECK(absent_google.PinnedAbsentLanguage() != nullptr,
               "U4 role flip: a Google-unsupported registry pin remains an absent ghost");
}

static void TestPaletteUserRowPointerStabilityAndUiMode() {
    std::cout << "[RUN] Testing 261209_0001 U4 palette pointer stability and UI mode..."
              << std::endl;
    using language_palette::PickerInit;
    using language_palette::PickerRole;
    using language_palette::PickerState;
    using language_palette::PickerSurface;

    static_assert(!std::is_copy_constructible_v<PickerState>);
    static_assert(!std::is_copy_assignable_v<PickerState>);
    static_assert(!std::is_move_constructible_v<PickerState>);
    static_assert(!std::is_move_assignable_v<PickerState>);
    static_assert(std::is_copy_constructible_v<PickerInit>);
    static_assert(std::is_copy_assignable_v<PickerInit>);

    std::vector<UserLanguage> users;
    for (int i = 0; i < 64; ++i) {
        UserLanguage user;
        user.native_name = "Custom Language " + std::to_string(i);
        user.english_name = "Custom Language " + std::to_string(i);
        users.push_back(std::move(user));
    }
    PickerInit init;
    init.role = PickerRole::Source;
    init.engine = LanguageEngine::OpenAi;
    init.user_languages = users;
    PickerState state(init);
    TEST_CHECK(state.pool().size() == 172,
               "U4 pointer stability: all 64 user rows survive vector growth");
    std::set<const LanguageInfo*> addresses;
    bool contained = true;
    bool owners_ok = true;
    for (const LanguageInfo* row : state.pool()) {
        if (!addresses.insert(row).second) {
            contained = false;
        }
        if (state.IsUserRow(row) && state.UserForRow(row) == nullptr) {
            owners_ok = false;
        }
    }
    TEST_CHECK(contained && addresses.size() == 172,
               "U4 pointer stability: every pool address is unique and live");
    TEST_CHECK(owners_ok, "U4 pointer stability: every synthetic row has a live owner");
    TEST_CHECK(state.hits()[171].language == state.pool()[171],
               "U4 pointer stability: the last hit points to the last stored row");
    const bool last_name_hit = state.SetQuery("Custom Language 63") &&
                               state.hits().size() == 1;
    TEST_CHECK(last_name_hit &&
                   state.UserForRow(state.hits()[0].language) == &state.init().user_languages[63],
                   "U4 pointer stability: query rebuild preserves the owner mapping");
    state.ClearQuery();
    TEST_CHECK(state.hits().size() == 172 &&
                   state.UserForRow(state.hits()[171].language) == &state.init().user_languages[63],
               "U4 pointer stability: clear rebuild restores all rows and owners");

    PickerInit ui;
    ui.surface = PickerSurface::TrayUiLanguage;
    ui.role = PickerRole::Target;
    ui.engine = LanguageEngine::OpenAi;
    ui.source_code = "AUTO";
    ui.user_languages = users;
    PickerState ui_state(ui);
    const auto& authored = GetSupportedUiLocalePickerPool();
    bool identical = ui_state.pool().size() == authored.size();
    for (std::size_t i = 0; identical && i < authored.size(); ++i) {
        identical = ui_state.pool()[i] == authored[i];
    }
    TEST_CHECK(identical, "U4 UI mode: pool contents and order remain authored and unchanged");
    TEST_CHECK(!ui_state.Apply(language_palette::PickerCommand::FlipRole).changed &&
                   ui_state.role() == PickerRole::Target && identical,
               "U4 UI mode: Tab remains a no-op and leaves the pool untouched");
    const bool korean_hit = ui_state.SetQuery("Korean") && !ui_state.hits().empty() &&
                            ui_state.selected() != nullptr;
    TEST_CHECK(korean_hit && ui_state.selected()->code == "KO",
               "U4 UI mode: registry language search still works");
    const bool korean_label = korean_hit &&
                              !ui_state.RowLabel(*ui_state.selected()).empty();
    TEST_CHECK(korean_label,
               "U4 UI mode: registry labels remain available through the same renderer");
    TEST_CHECK(!ui_state.SetQuery("Custom Language 63") && ui_state.hits().empty(),
               "U4 UI mode: translation users cannot leak into the locale picker");
}

static void TestPaletteHeaderRoleGuidance() {
    std::cout << "[RUN] Testing 261209_0001 U4 palette role guidance..." << std::endl;
    using language_palette::PickerRole;
    using language_palette::PickerSurface;
    using language_palette::SelectTranslationHeaderVariant;
    using language_palette::TranslationHeaderText;
    using language_palette::TranslationHeaderVariant;

    const std::wstring source = L"Source localized";
    const std::wstring target = L"Target localized";
    const std::wstring source_header =
        TranslationHeaderText(PickerSurface::TrayTyping, PickerRole::Source, L"", source, target);
    const std::wstring target_header =
        TranslationHeaderText(PickerSurface::TrayTyping, PickerRole::Target, L"", source, target);
    TEST_CHECK(source_header.find(source) != std::wstring::npos &&
                   source_header.find(target) != std::wstring::npos,
               "U4 guidance: translation header names both roles");
    TEST_CHECK(source_header.find(L"Tab / Shift+Tab") != std::wstring::npos &&
                   target_header.find(L"Tab / Shift+Tab") != std::wstring::npos,
               "U4 guidance: both keyboard navigation directions are visible");
    TEST_CHECK(SelectTranslationHeaderVariant(PickerSurface::TrayTyping, 100, 99, 80) ==
                   TranslationHeaderVariant::Full &&
                   SelectTranslationHeaderVariant(PickerSurface::TrayTyping, 100, 100, 80) ==
                       TranslationHeaderVariant::Full &&
                   SelectTranslationHeaderVariant(PickerSurface::TrayTyping, 100, 101, 80) ==
                       TranslationHeaderVariant::ActiveAndTab &&
                   SelectTranslationHeaderVariant(PickerSurface::TrayTyping, 100, 101, 100) ==
                       TranslationHeaderVariant::ActiveAndTab &&
                   SelectTranslationHeaderVariant(PickerSurface::TrayTyping, 100, 101, 101) ==
                       TranslationHeaderVariant::ActiveOnly &&
                   SelectTranslationHeaderVariant(PickerSurface::TrayTyping, 100, 101, -1) ==
                       TranslationHeaderVariant::ActiveOnly &&
                   SelectTranslationHeaderVariant(PickerSurface::TrayTyping, 0, 0, 0) ==
                       TranslationHeaderVariant::ActiveOnly &&
                   SelectTranslationHeaderVariant(PickerSurface::TrayUiLanguage, 0, 0, 0) ==
                       TranslationHeaderVariant::ActiveOnly,
               "U4 L-04 guidance: exact-fit full, exact-fit Tab, overflow-only role, "
               "and failed-measure thresholds");
    const std::wstring tab_header = TranslationHeaderText(
        PickerSurface::TrayTyping, PickerRole::Source, L"", source, target,
        TranslationHeaderVariant::ActiveAndTab);
    const std::wstring role_header = TranslationHeaderText(
        PickerSurface::TrayTyping, PickerRole::Target, L"", source, target,
        TranslationHeaderVariant::ActiveOnly);
    TEST_CHECK(tab_header == L"  \u21C4  Source localized  (Tab)" &&
                   tab_header.find(target) == std::wstring::npos &&
                   role_header == target,
               "U4 L-04 guidance: compact forms drop the other role and then the hint");
    TEST_CHECK(source_header.find(L"\u21C4  Source localized") != std::wstring::npos &&
                   target_header.find(L"\u21C4  Target localized") != std::wstring::npos,
               "U4 guidance: the active role changes when the picker role flips");
    TEST_CHECK(TranslationHeaderText(PickerSurface::TrayTooltip, PickerRole::Source,
                                     L"Tooltip localized", source, target)
                   .find(source) != std::wstring::npos,
               "U4 guidance: the tooltip surface keeps the same role guidance");
    TEST_CHECK(TranslationHeaderText(PickerSurface::TrayUiLanguage, PickerRole::Source,
                                     L"UI locale", source, target) == L"UI locale",
               "U4 guidance: UI-language mode keeps its single surface label");
}

// ===========================================================================
// 261209_0001 L-02/L-08 (fix round 1 + integration): producer-seed contract.
// EVERY translation-pair producer (main.cpp badge zone + hub post_pair_picker,
// tooltip.cpp source/target pill, tray.cpp typing/drag requests) latches
// PickerInit through ONE shared rule, language_palette::PickerSeedFromStored:
// a registered user language's stored value is seeded RAW (the PickerInit
// contract, so the U4 stored-name path can resolve it), every other token
// keeps the normalized registry seed. Before the fix the producers normalized
// EVERYTHING, collapsing a custom/code-less stored name to "AUTO" and letting
// Enter commit "Auto Detect" (source) / "English" (target) over the pin; an
// always-raw seed would instead regress the registry-name + coded-claim
// corner (L-08), which is why the shared rule is conditional. UI-locale
// picker seeds are not translation pairs and stay out of this contract.
// ===========================================================================

// 261209_0001 L-08: exercise the public shared helper directly. Since
// integration all producers route their seeds through this same helper; the
// source pins below guard that routing and the absence of local copies.
static std::string ProducerPickerSeed(const std::vector<UserLanguage>& user_languages,
                                      const std::string& raw_stored) {
    return language_palette::PickerSeedFromStored(user_languages, raw_stored);
}

static void TestPaletteProducerSeedRawStoredNames() {
    std::cout << "[RUN] Testing 261209_0001 L-02 producer raw stored-name seeds..."
              << std::endl;
    using language_palette::PickerCommand;
    using language_palette::PickerInit;
    using language_palette::PickerRole;
    using language_palette::PickerState;
    using language_palette::PickerSurface;

    // 261209_0001 L-02: the normalizer is NOT broadened - a custom stored
    // name still collapses to AUTO there, which is exactly why the producers
    // must not run the stored value through it.
    TEST_CHECK(NormalizeLanguageCode("Navi Language") == "AUTO",
               "L-02 normalizer: NormalizeLanguageCode stays registry-only");

    UserLanguage code_less;
    code_less.native_name = "Na'vi";
    code_less.english_name = "Navi Language";
    UserLanguage coded_custom;
    coded_custom.native_name = "우리말 변형";
    coded_custom.english_name = "Korean Polite";
    coded_custom.code = "KO";
    const std::vector<UserLanguage> users = {code_less, coded_custom};

    struct ValueCase {
        const char* raw_stored;      // the raw config/card stored value
        const char* expect_payload;  // PayloadOf the row Enter must commit
        bool expect_user_row;
        bool source_only;            // "Auto Detect" is never a target pin
        bool target_only = false;    // empty/garbage target keeps the row-0 fallback
    };
    const ValueCase kValues[] = {
        // ---- L-02 defect class: custom/code-less stored names reach the
        // picker RAW and Enter commits the stored name, never AUTO/English --
        {"Navi Language", "Navi Language", true, false},
        {"Korean Polite", "Korean Polite", true, false},
        {"Na'vi", "Navi Language", true, false},
        {"ko", "Korean Polite", true, false},
        // ---- registry pins keep their shipped preselection, including the
        // claimed-row corner (a name/code pin whose registry row is claimed by
        // the coded entry resolves to the claimant row exactly as before) ----
        {"Korean", "Korean Polite", true, false},
        {"KO", "Korean Polite", true, false},
        {"English", "English", false, false},
        {"Auto Detect", "Auto Detect", false, true},
        {"AUTO", "Auto Detect", false, true},
        {"", "Auto Detect", false, false, true},
        {"not a language", "Auto Detect", false, false, true},
    };
    TEST_CHECK(language_palette::PickerSeedFromStored(users, "") == "AUTO" &&
                   language_palette::PickerSeedFromStored(users, "not a language") == "AUTO",
               "L-08 shared seed: empty/garbage keep NormalizeLanguageCode's AUTO result");
    TEST_CHECK(language_palette::PickerSeedFromStored(users, "Korean") == "KO" &&
                   language_palette::PickerSeedFromStored(users, "KO") == "KO" &&
                   language_palette::PickerSeedFromStored(users, "Auto Detect") == "AUTO" &&
                   language_palette::PickerSeedFromStored(users, "English") == "EN" &&
                   language_palette::PickerSeedFromStored(users, "Korean Polite") ==
                       "Korean Polite" &&
                   language_palette::PickerSeedFromStored(users, "Na'vi") == "Na'vi" &&
                   language_palette::PickerSeedFromStored(users, "ko") == "ko",
               "L-08 shared seed: registry name/code/AUTO/English normalize; registered "
               "stored/native/code spellings stay raw (the raw token verbatim, resolved to "
               "its user row by the picker)");
    const PickerSurface kSurfaces[] = {PickerSurface::TrayTyping,
                                       PickerSurface::TrayTooltip,
                                       PickerSurface::TooltipPill};
    for (const PickerSurface surface : kSurfaces) {
        for (const PickerRole role : {PickerRole::Source, PickerRole::Target}) {
            for (const ValueCase& c : kValues) {
                if ((c.source_only && role != PickerRole::Source) ||
                    (c.target_only && role != PickerRole::Target)) {
                    continue;
                }
                PickerInit init;
                init.surface = surface;
                init.role = role;
                init.engine = LanguageEngine::OpenAi;
                const std::string seed = ProducerPickerSeed(users, c.raw_stored);
                if (role == PickerRole::Source) {
                    init.source_code = seed;
                } else {
                    init.target_code = seed;
                }
                init.user_languages = users;
                const char* expected_payload =
                    (c.target_only && role == PickerRole::Target) ? "English" : c.expect_payload;
                PickerState state(init);
                TEST_CHECK(state.selected() != nullptr,
                           "L-02 producer seed: a row is always preselected");
                if (state.selected() == nullptr) {
                    continue;
                }
                TEST_CHECK((state.UserForRow(state.selected()) != nullptr) ==
                               c.expect_user_row,
                           "L-02 producer seed: user/registry row class preserved");
                TEST_CHECK(PickerState::PayloadOf(state.selected()) == expected_payload,
                           "L-02 producer seed: preselection shows the pinned value");
                if (c.expect_user_row) {
                    TEST_CHECK(PickerState::PayloadOf(state.selected()) != "Auto Detect" &&
                                   PickerState::PayloadOf(state.selected()) != "English",
                               "L-02 producer seed: no AUTO/English preselection for a "
                               "custom pin");
                }
                const auto resolution = state.Apply(PickerCommand::Commit);
                TEST_CHECK(resolution.committed &&
                               PickerState::PayloadOf(resolution.row) == expected_payload,
                           "L-02 producer seed: Enter commits the pinned row, not an "
                           "unintended one");
                if (c.expect_user_row) {
                    TEST_CHECK(PickerState::PayloadOf(resolution.row) != "Auto Detect" &&
                                   PickerState::PayloadOf(resolution.row) != "English",
                               "L-02 producer seed: Enter never commits AUTO/English over "
                               "a custom pin");
                }
            }
        }
    }

    // The tooltip's empty card payload (unset) keeps its shipped "AUTO" seed:
    // source lands on the Auto Detect row, target on the same row-0 fallback
    // the old normalized seed produced.
    PickerInit empty_source;
    empty_source.surface = PickerSurface::TooltipPill;
    empty_source.role = PickerRole::Source;
    empty_source.engine = LanguageEngine::OpenAi;
    empty_source.source_code = language_palette::PickerSeedFromStored(users, "");
    empty_source.user_languages = users;
    PickerState empty_source_state(empty_source);
    TEST_CHECK(empty_source_state.selected() != nullptr &&
                   empty_source_state.selected()->code == "AUTO" &&
                   !empty_source_state.IsUserRow(empty_source_state.selected()),
               "L-02 producer seed: an empty source payload still lands on Auto Detect");
    PickerInit empty_target;
    empty_target.surface = PickerSurface::TooltipPill;
    empty_target.role = PickerRole::Target;
    empty_target.engine = LanguageEngine::OpenAi;
    empty_target.target_code = language_palette::PickerSeedFromStored(users, "");
    empty_target.user_languages = users;
    PickerState empty_target_state(empty_target);
    PickerInit old_target = empty_target;
    old_target.target_code = "AUTO"; // the pre-fix normalized seed
    PickerState old_target_state(old_target);
    TEST_CHECK(empty_target_state.selected() != nullptr &&
                   !empty_target_state.IsUserRow(empty_target_state.selected()) &&
                   PickerState::PayloadOf(empty_target_state.selected()) ==
                       PickerState::PayloadOf(old_target_state.selected()),
               "L-02 producer seed: an empty target payload keeps the old row-0 fallback");

    // Contrast arm: the pre-fix producers (normalize everything) commit the
    // WRONG rows for a code-less pin - the defect this round removes.
    PickerInit old_source;
    old_source.surface = PickerSurface::TrayTyping;
    old_source.role = PickerRole::Source;
    old_source.engine = LanguageEngine::OpenAi;
    old_source.source_code = NormalizeLanguageCode("Navi Language");
    old_source.user_languages = users;
    PickerState old_source_state(old_source);
    PickerInit old_target2;
    old_target2.surface = PickerSurface::TrayTyping;
    old_target2.role = PickerRole::Target;
    old_target2.engine = LanguageEngine::OpenAi;
    old_target2.target_code = NormalizeLanguageCode("Navi Language");
    old_target2.user_languages = users;
    PickerState old_target_state2(old_target2);
    TEST_CHECK(old_source_state.selected() != nullptr &&
                   PickerState::PayloadOf(old_source_state.selected()) == "Auto Detect" &&
                   old_target_state2.selected() != nullptr &&
                   PickerState::PayloadOf(old_target_state2.selected()) == "English",
               "L-02 contrast: the old normalized seed preselects AUTO/English (the "
               "removed defect)");
    // Custom/code-less wrong-commit control: the defect's END STATE is the
    // commit, not just the preselection - Enter pushes "Auto Detect"/"English"
    // over the stored pin.
    const auto old_source_commit = old_source_state.Apply(PickerCommand::Commit);
    const auto old_target_commit = old_target_state2.Apply(PickerCommand::Commit);
    TEST_CHECK(old_source_commit.committed &&
                   PickerState::PayloadOf(old_source_commit.row) == "Auto Detect" &&
                   old_target_commit.committed &&
                   PickerState::PayloadOf(old_target_commit.row) == "English",
               "L-02 contrast: the old normalized seed lets Enter commit AUTO/English "
               "over a code-less pin (the removed wrong-commit defect)");

    // ---- 261209_0001 L-08 control: registry-name + coded-claim corner -----
    // The coded entry (code KO, stored "Korean Polite") claims and REPLACES
    // the registry KO row in the merged view. An always-raw seed of the
    // registry NAME "Korean" resolves to that removed registry row (no pointer
    // hit in the pool) and matches no user spelling, so selection falls back
    // to row 0 and Enter commits "Auto Detect"/"English" over the pin - the
    // regression an unconditional raw seed would reintroduce. The shared
    // conditional seed normalizes the registry name to "KO", which reaches the
    // claimant row through the picker's user-code fallback.
    PickerInit claimed_raw_source;
    claimed_raw_source.surface = PickerSurface::TrayTyping;
    claimed_raw_source.role = PickerRole::Source;
    claimed_raw_source.engine = LanguageEngine::OpenAi;
    claimed_raw_source.source_code = "Korean";  // always-raw seeding (the L-08 defect)
    claimed_raw_source.user_languages = users;
    PickerState claimed_raw_source_state(claimed_raw_source);
    PickerInit claimed_raw_target;
    claimed_raw_target.surface = PickerSurface::TrayTyping;
    claimed_raw_target.role = PickerRole::Target;
    claimed_raw_target.engine = LanguageEngine::OpenAi;
    claimed_raw_target.target_code = "Korean";  // always-raw seeding (the L-08 defect)
    claimed_raw_target.user_languages = users;
    PickerState claimed_raw_target_state(claimed_raw_target);
    TEST_CHECK(claimed_raw_source_state.selected() != nullptr &&
                   PickerState::PayloadOf(claimed_raw_source_state.selected()) ==
                       "Auto Detect" &&
                   claimed_raw_target_state.selected() != nullptr &&
                   PickerState::PayloadOf(claimed_raw_target_state.selected()) == "English",
               "L-08 contrast: always-raw seeding of a claimed registry name collapses to "
               "row 0 (Auto Detect / English)");
    const auto claimed_raw_source_commit =
        claimed_raw_source_state.Apply(PickerCommand::Commit);
    const auto claimed_raw_target_commit =
        claimed_raw_target_state.Apply(PickerCommand::Commit);
    TEST_CHECK(claimed_raw_source_commit.committed &&
                   PickerState::PayloadOf(claimed_raw_source_commit.row) == "Auto Detect" &&
                   claimed_raw_target_commit.committed &&
                   PickerState::PayloadOf(claimed_raw_target_commit.row) == "English",
               "L-08 contrast: always-raw seeding lets Enter commit the wrong row over a "
               "claimed registry-name pin");
    PickerInit claimed_seed_source;
    claimed_seed_source.surface = PickerSurface::TrayTyping;
    claimed_seed_source.role = PickerRole::Source;
    claimed_seed_source.engine = LanguageEngine::OpenAi;
    claimed_seed_source.source_code =
        language_palette::PickerSeedFromStored(users, "Korean");
    claimed_seed_source.user_languages = users;
    PickerState claimed_seed_source_state(claimed_seed_source);
    PickerInit claimed_seed_target;
    claimed_seed_target.surface = PickerSurface::TrayTyping;
    claimed_seed_target.role = PickerRole::Target;
    claimed_seed_target.engine = LanguageEngine::OpenAi;
    claimed_seed_target.target_code =
        language_palette::PickerSeedFromStored(users, "Korean");
    claimed_seed_target.user_languages = users;
    PickerState claimed_seed_target_state(claimed_seed_target);
    TEST_CHECK(claimed_seed_source_state.selected() != nullptr &&
                   PickerState::PayloadOf(claimed_seed_source_state.selected()) ==
                       "Korean Polite" &&
                   claimed_seed_target_state.selected() != nullptr &&
                   PickerState::PayloadOf(claimed_seed_target_state.selected()) ==
                       "Korean Polite",
               "L-08 control: the shared conditional seed keeps a claimed registry-name "
               "pin on the claimant row (pre-fix behavior preserved)");
    const auto claimed_seed_source_commit =
        claimed_seed_source_state.Apply(PickerCommand::Commit);
    const auto claimed_seed_target_commit =
        claimed_seed_target_state.Apply(PickerCommand::Commit);
    TEST_CHECK(claimed_seed_source_commit.committed &&
                   PickerState::PayloadOf(claimed_seed_source_commit.row) ==
                       "Korean Polite" &&
                   claimed_seed_target_commit.committed &&
                   PickerState::PayloadOf(claimed_seed_target_commit.row) ==
                       "Korean Polite",
               "L-08 control: Enter commits the claimant row, never Auto Detect/English");
}

// Read one repo source file (engine repo fallback through ResolveRepoFile).
static std::string PaletteProducerReadRepoText(const std::wstring& rel) {
    const std::filesystem::path p = ResolveRepoFile(rel);
    if (p.empty()) {
        return {};
    }
    std::ifstream in(p, std::ios::binary);
    return std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
}

// Whitespace-stripped view so pins survive line wrapping and reflow.
static std::string PaletteProducerStripWs(const std::string& text) {
    std::string out;
    out.reserve(text.size());
    for (const char ch : text) {
        if (static_cast<unsigned char>(ch) > static_cast<unsigned char>(' ')) {
            out.push_back(ch);
        }
    }
    return out;
}

static std::size_t PaletteProducerCount(const std::string& haystack, const std::string& needle) {
    std::size_t n = 0;
    for (std::size_t p = haystack.find(needle); p != std::string::npos;
         p = haystack.find(needle, p + needle.size())) {
        ++n;
    }
    return n;
}

static void TestPaletteProducerSeedSourcePins() {
    std::cout << "[RUN] Testing 261209_0001 L-02/L-08 producer source pins..." << std::endl;
    const std::string main_cpp =
        PaletteProducerStripWs(PaletteProducerReadRepoText(L"src\\main.cpp"));
    const std::string tooltip_cpp =
        PaletteProducerStripWs(PaletteProducerReadRepoText(L"src\\ui\\tooltip.cpp"));
    const std::string tray_cpp =
        PaletteProducerStripWs(PaletteProducerReadRepoText(L"src\\ui\\tray.cpp"));
    const std::string palette_hpp =
        PaletteProducerStripWs(PaletteProducerReadRepoText(L"src\\ui\\language_search_palette.hpp"));
    const std::string palette_cpp =
        PaletteProducerStripWs(PaletteProducerReadRepoText(L"src\\ui\\language_search_palette.cpp"));
    TEST_CHECK(!main_cpp.empty() && !tooltip_cpp.empty() && !tray_cpp.empty() &&
                   !palette_hpp.empty() && !palette_cpp.empty(),
               "L-02/L-08 source pins: producer and shared-palette sources resolve");
    if (main_cpp.empty() || tooltip_cpp.empty() || tray_cpp.empty() ||
        palette_hpp.empty() || palette_cpp.empty()) {
        return;
    }

    // ---- the shared authority: one conditional helper, defined once -------
    TEST_CHECK(PaletteProducerCount(
                   palette_hpp, "inlinestd::stringPickerSeedFromStored(") == 1 &&
                   PaletteProducerCount(
                       palette_hpp, "FindUserLanguage(user_languages,raw_stored)!=nullptr") == 1 &&
                   PaletteProducerCount(palette_hpp,
                                        "returnstd::string(raw_stored);") == 1 &&
                   PaletteProducerCount(palette_hpp,
                                        "returnNormalizeLanguageCode(raw_stored);") == 1,
               "L-08 source pins: the shared helper is raw only for registered users");

    // ---- main.cpp: badge zone + hub post_pair_picker call the shared rule --
    TEST_CHECK(PaletteProducerCount(
                   main_cpp,
                   "req.source_code=emebalachat::language_palette::PickerSeedFromStored("
                   "config.user_languages,snap.type_source_language);") == 1,
               "L-02/L-08 source pins: badge-zone source seed calls the shared helper");
    TEST_CHECK(PaletteProducerCount(
                   main_cpp,
                   "req.target_code=emebalachat::language_palette::PickerSeedFromStored("
                   "config.user_languages,snap.type_target_language);") == 1,
               "L-02/L-08 source pins: badge-zone target seed calls the shared helper");
    TEST_CHECK(PaletteProducerCount(
                   main_cpp,
                   "req.source_code=emebalachat::language_palette::PickerSeedFromStored("
                   "config.user_languages,type_ctx?snap.type_source_language:"
                   "snap.drag_source_language);") == 1,
               "L-02/L-08 source pins: hub post_pair_picker source seed calls the shared "
               "helper for type+drag contexts");
    TEST_CHECK(PaletteProducerCount(
                   main_cpp,
                   "req.target_code=emebalachat::language_palette::PickerSeedFromStored("
                   "config.user_languages,type_ctx?snap.type_target_language:"
                   "snap.drag_target_language);") == 1,
               "L-02/L-08 source pins: hub post_pair_picker target seed calls the shared "
               "helper for type+drag contexts");
    TEST_CHECK(PaletteProducerCount(main_cpp, "constautopicker_seed=") == 0 &&
                   PaletteProducerCount(main_cpp,
                                        "FindUserLanguage(config.user_languages,raw_stored)") == 0,
               "L-08 source pins: main.cpp keeps no duplicated local seed helper");
    TEST_CHECK(PaletteProducerCount(main_cpp,
                                    "req.source_code=emebalachat::NormalizeLanguageCode(") == 0 &&
                   PaletteProducerCount(
                       main_cpp, "req.target_code=emebalachat::NormalizeLanguageCode(") == 0,
               "L-02 source pins: no picker seed is built by NormalizeLanguageCode directly");

    // ---- tooltip.cpp: both pill producers call the same shared rule -------
    TEST_CHECK(PaletteProducerCount(
                   tooltip_cpp,
                   "picker_req.source_code=language_palette::PickerSeedFromStored("
                   "menu_engine.user_languages,pThis->source_lang_code_);") == 2,
               "L-02/L-08 source pins: both tooltip pills seed source through the shared "
               "helper");
    TEST_CHECK(PaletteProducerCount(
                   tooltip_cpp,
                   "picker_req.target_code=language_palette::PickerSeedFromStored("
                   "menu_engine.user_languages,pThis->target_lang_);") == 2,
               "L-02/L-08 source pins: both tooltip pills seed target through the shared "
               "helper");
    TEST_CHECK(PaletteProducerCount(tooltip_cpp, "std::stringPickerSeedFromStored(") == 0 &&
                   PaletteProducerCount(tooltip_cpp,
                                        "FindUserLanguage(user_languages,raw_stored)") == 0,
               "L-08 source pins: tooltip.cpp keeps no duplicated local seed helper");
    TEST_CHECK(PaletteProducerCount(tooltip_cpp, "picker_req.source_code=norm_src;") == 0 &&
                   PaletteProducerCount(tooltip_cpp, "picker_req.target_code=norm_tgt;") == 0,
               "L-02 source pins: no tooltip seed is built from the normalized code");
    // Registry check-mark behavior is preserved: the normalized codes stay the
    // IsRegistryMenuRowCurrent inputs at both pills.
    TEST_CHECK(PaletteProducerCount(
                   tooltip_cpp, "IsRegistryMenuRowCurrent(src_langs[i]->code,norm_src,") == 1,
               "L-02 source pins: the source pill check rule keeps the normalized code");
    TEST_CHECK(PaletteProducerCount(
                   tooltip_cpp, "IsRegistryMenuRowCurrent(target_langs[i]->code,norm_tgt,") == 1,
               "L-02 source pins: the target pill check rule keeps the normalized code");

    // ---- tray.cpp: the four typing/drag requests call the same rule; the
    // unconditional raw seed (the L-08 regression) is gone; the UI-locale
    // seed is not a translation pair and stays on its own path -------------
    TEST_CHECK(PaletteProducerCount(
                   tray_cpp,
                   "req.source_code=language_palette::PickerSeedFromStored(users,src);") == 1,
               "L-02/L-08 source pins: the tray request source seed calls the shared helper");
    TEST_CHECK(PaletteProducerCount(
                   tray_cpp,
                   "req.target_code=language_palette::PickerSeedFromStored(users,tgt);") == 1,
               "L-02/L-08 source pins: the tray request target seed calls the shared helper");
    TEST_CHECK(PaletteProducerCount(tray_cpp, "req.source_code=src;") == 0 &&
                   PaletteProducerCount(tray_cpp, "req.target_code=tgt;") == 0,
               "L-08 source pins: the tray no longer seeds unconditionally raw");
    // 261226_0001 T1-IA: the tray no longer builds a UI-locale picker request -
    // Hub > General owns that row and its seed.
    TEST_CHECK(PaletteProducerCount(tray_cpp, "ui_lang_req.source_code=I18n::LocaleToString(") == 0,
               "261226 t1-ia L-02 source pins: the retired tray seed is gone");

    TEST_CHECK(PaletteProducerCount(palette_cpp,
                                    "MeasureHeaderTextCx(w.header,compose(variant))") == 1 &&
                   PaletteProducerCount(palette_cpp,
                                        "SelectTranslationHeaderVariant(") == 1 &&
                   PaletteProducerCount(palette_cpp,
                                        "GetClientRect(w.header,&header_rect)") == 1 &&
                   PaletteProducerCount(palette_cpp,
                                        "GetTextExtentPoint32W(") == 1 &&
                   PaletteProducerCount(palette_cpp,
                                        "SendMessageW(header,WM_GETFONT,0,0)") == 1 &&
                   PaletteProducerCount(palette_cpp, "Layout(*w);UpdateHeader(*w);") == 1 &&
                   PaletteProducerCount(palette_cpp,
                                        "ApplyFont(w);Layout(w);UpdateHeader(w);") == 1 &&
                   PaletteProducerCount(palette_cpp,
                                        "if(font==nullptr){::ReleaseDC(header,dc);return-1;}") == 1 &&
                   PaletteProducerCount(palette_cpp,
                                        "if(previous==nullptr){::ReleaseDC(header,dc);return-1;}") == 1,
               "L-04 source pins: production measures the real header font/width and "
               "recomposes after DPI layout");
}

// 261209_0001 L-04: the same locale/DPI sweep as the existing hub layout gate,
// using the palette's production DIP budget and pure selector. Header text is
// measured through the shell-font GDI path; failures are explicit [FAIL] checks,
// never silently counted as fits.
static void TestPaletteHeaderLocaleSweep() {
    std::cout << "[RUN] Testing 261209_0001 L-04 palette header 89 locales x 96/144 DPI..."
              << std::endl;
    using language_palette::PickerRole;
    using language_palette::PickerSurface;
    using language_palette::SelectTranslationHeaderVariant;
    using language_palette::TranslationHeaderText;
    using language_palette::TranslationHeaderVariant;
    namespace ui = emebalachat::ui;

    const auto& locales = emebalachat::GetSupportedUiLocales();
    TEST_CHECK(locales.size() == 89, "L-04 locale sweep: all 89 authored locales resolve");
    const emebalachat::UiLocale saved_locale = emebalachat::I18n::GetCurrentLocale();
    int measured = 0;
    int overflow = 0;
    int full_count = 0;
    int tab_count = 0;
    int role_count = 0;
    for (const UINT dpi : {96u, 144u}) {
        const int pad = ui::ScaleDipsToPixels(10, dpi);
        const int available_cx = ui::ScaleDipsToPixels(372, dpi) - 2 * pad;
        TEST_CHECK(available_cx == (dpi == 96u ? 352 : 528),
                   "L-04 locale sweep: header budget matches the production DIP layout");
        HFONT font = ::CreateFontW(-MulDiv(9, static_cast<int>(dpi), 72), 0, 0, 0,
                                  FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                                  OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                                  DEFAULT_QUALITY, DEFAULT_PITCH | FF_DONTCARE,
                                  L"Segoe UI");
        HDC dc = ::CreateCompatibleDC(nullptr);
        HGDIOBJ previous = (font && dc) ? ::SelectObject(dc, font) : nullptr;
        TEST_CHECK(font != nullptr && dc != nullptr,
                   "L-04 locale sweep: shell font and measurement DC are available");
        if (font && dc && previous) {
            const auto measure_cx = [dc](const std::wstring& text) {
                SIZE extent = {};
                if (!::GetTextExtentPoint32W(dc, text.c_str(),
                                             static_cast<int>(text.size()), &extent)) {
                    return -1;
                }
                return static_cast<int>(extent.cx);
            };
            for (const auto& entry : locales) {
                emebalachat::I18n::SetLocale(entry.locale);
                const std::wstring source = emebalachat::I18n::Get(StringId::MenuSourceLang);
                const std::wstring target = emebalachat::I18n::Get(StringId::MenuTargetLang);
                for (const PickerRole role : {PickerRole::Source, PickerRole::Target}) {
                    const auto compose = [&](TranslationHeaderVariant variant) {
                        return TranslationHeaderText(PickerSurface::TrayTyping, role, L"",
                                                     source, target, variant);
                    };
                    const int full_cx = measure_cx(compose(TranslationHeaderVariant::Full));
                    const int tab_cx =
                        measure_cx(compose(TranslationHeaderVariant::ActiveAndTab));
                    const int role_cx =
                        measure_cx(compose(TranslationHeaderVariant::ActiveOnly));
                    const TranslationHeaderVariant selected = SelectTranslationHeaderVariant(
                        PickerSurface::TrayTyping, available_cx, full_cx, tab_cx);
                    const int selected_cx = measure_cx(compose(selected));
                    ++measured;
                    if (selected == TranslationHeaderVariant::Full) ++full_count;
                    if (selected == TranslationHeaderVariant::ActiveAndTab) ++tab_count;
                    if (selected == TranslationHeaderVariant::ActiveOnly) ++role_count;
                    // The selected variant must be the LONGEST form that fits:
                    // Full whenever the full form fits (it is the longest, so no
                    // shorter-fit clause applies to it), ActiveAndTab only when
                    // Full does not fit but the Tab form does, ActiveOnly only
                    // when the Tab form does not fit either.
                    if (full_cx < 0 || tab_cx < 0 || role_cx < 0 || selected_cx < 0 ||
                        selected_cx > available_cx ||
                        (selected == TranslationHeaderVariant::Full &&
                         full_cx > available_cx) ||
                        (selected == TranslationHeaderVariant::ActiveAndTab &&
                         (tab_cx > available_cx || full_cx <= available_cx)) ||
                        (selected == TranslationHeaderVariant::ActiveOnly && tab_cx >= 0 &&
                         tab_cx <= available_cx)) {
                        ++overflow;
                    }
                }
            }
            if (previous) ::SelectObject(dc, previous);
        }
        if (dc) ::DeleteDC(dc);
        if (font) ::DeleteObject(font);
    }
    emebalachat::I18n::SetLocale(saved_locale);
    TEST_CHECK(measured == 89 * 2 * 2,
               "L-04 locale sweep: every locale/role/DPI combination was measured");
    TEST_CHECK(overflow == 0,
               "L-04 locale sweep: selected headers never exceed their measured width");
    TEST_CHECK(full_count > 0 && tab_count > 0,
               "L-04 locale sweep: real locale widths exercise full and active+Tab forms; "
               "active-only is pinned by the synthetic threshold cases");
    std::cout << "[NOTE] L-04 palette headers measured=" << measured
              << " full=" << full_count << " active+Tab=" << tab_count
              << " active-only=" << role_count << " overflow=" << overflow << std::endl;
}

static void TestPaletteUserLanguageRows() {
    TestPaletteUserRowsOpenAiAndGguf();
    TestPaletteUserRowsCodedNamesAndGoogleCapability();
    TestPaletteUserRowPreselectionAndRoleFlip();
    TestPaletteUserRowPointerStabilityAndUiMode();
    TestPaletteHeaderRoleGuidance();
    TestPaletteHeaderLocaleSweep();
    TestPaletteProducerSeedRawStoredNames();
    TestPaletteProducerSeedSourcePins();
}
