// ===========================================================================
// 261203_0001 SP-1 (Option 2 system prompt, architect-report-system-prompt
// §3.1/§3.2, unit SP-1 of the architect pick): the config storage + pure
// resolution core.
//
// Covered, per the SP-1 unit contract:
//   (1) mode-token helpers: SystemPromptModeFromToken / SystemPromptModeToken
//       (custom / builtin / junk / empty / case; Empty rides "custom")
//   (2) ParseSystemPromptPair: absent -> Inherit+untouched; malformed block,
//       explicit unknown/empty override -> Invalid; lone text -> Custom;
//       custom+text -> Custom; custom+"" -> Empty; builtin -> Builtin
//   (3) the 16 KiB load boundary: 16384 survives, over-cap becomes Invalid and
//       SaveToFile refuses without replacing the original document
//   (4) full-config round trips: common top-level pair, openai-block pair,
//       local / user_gguf objects, openai_profiles entry pair — parse ->
//       emit -> re-parse equality
//   (5) fold-gated emission: a default (never-touched) config emits NONE of
//       the new keys; a pre-SP-1 file round-trips byte-identically (no new
//       keys appear); Reset-to-inherit clears the fold and the keys disappear
//   (6) the five-scope inheritance matrix through ResolveOpenAiSystemPrompt /
//       ResolveLocalSystemPrompt (profile -> global -> common -> inherit;
//       scope -> common -> inherit), Empty beats an inherited Custom
//   (7) the locked write verbs: apply + the SAME 16 KiB cap the load choke
//       applies (verb-written values survive save/load unchanged)
//   (8) profile lifecycle: the pair rides OpenAiProfile through
//       SetOpenAiProfiles save/select/delete; pre-SP-1 entries keep the
//       historical shape; the load-time migration synthesis carries the
//       openai block's pair into the synthesized profile
//   (9) RenderSystemPromptPlaceholders: {source}/{target} replace-all with
//       the BuildOpenAiSystemPrompt name ladder (codes, names, AUTO, raw
//       fallback), no-placeholder passthrough
//
// Zero network, zero UI, zero client/engine wiring: pure config-layer checks
// only (the SP-2/SP-4 units own the request bytes and the engine seam).
// ===========================================================================

namespace system_prompt_tests {

void TestSystemPromptPresetConfigCore() {
    std::cout << "\n=== SP-PRESET System Prompt Preset Bank Tests ===" << std::endl;
    const int failures_before = g_failed_count;
    const AppConfig fresh_config;
    TEST_CHECK(kSystemPromptPresetSlots == 3 &&
                   std::all_of(fresh_config.system_prompt_presets.begin(),
                               fresh_config.system_prompt_presets.end(),
                               [](const SystemPromptPresetEntry& entry) {
                                   return !entry.invalid && entry.name.empty() &&
                                          entry.text.empty() && !entry.occupied;
                               }),
               "SP-PRESET: a fresh config has exactly three empty slots");
    AppConfig absent;
    TEST_CHECK(absent.FromJsonString("{}") && !absent.system_prompt_presets_set &&
                   !absent.HasInvalidSystemPromptPresets(),
               "SP-PRESET: an absent key gives empty slots and an untouched fold");
    const std::string absent_once = absent.ToJsonString();
    AppConfig absent_twice;
    TEST_CHECK(absent_twice.FromJsonString(absent_once) &&
                   absent_twice.ToJsonString() == absent_once &&
                   absent_once.find("system_prompt_presets") == std::string::npos,
               "SP-PRESET: absent-key config round trip is byte-identical and emits no key");

    const std::string bank_json =
        "{\"system_prompt_presets\":["
        "{\"name\":\"one\",\"text\":\"first {target}\"},"
        "{\"name\":\"two\",\"text\":\"\"},"
        "{\"name\":\"three\",\"text\":\"line\\nquote\\\"\"}]}";
    AppConfig bank;
    const bool loaded_bank = bank.FromJsonString(bank_json);
    TEST_CHECK(loaded_bank && !bank.HasInvalidSystemPromptPresets(),
               "SP-PRESET: three valid entries parse without Invalid");
    TEST_CHECK(loaded_bank && bank.system_prompt_presets_set,
               "SP-PRESET: three valid entries load with the fold touched");
    TEST_CHECK(bank.system_prompt_presets[0].name == "one" &&
                   bank.system_prompt_presets[1].text.empty() &&
                   bank.system_prompt_presets[2].text == "line\nquote\"" &&
                   std::all_of(bank.system_prompt_presets.begin(),
                               bank.system_prompt_presets.end(),
                               [](const SystemPromptPresetEntry& entry) { return entry.occupied; }),
               "SP-PRESET: empty slot text and escaped text survive verbatim");
    const std::string bank_once = bank.ToJsonString();
    AppConfig bank_twice;
    TEST_CHECK(bank_twice.FromJsonString(bank_once) &&
                   bank_twice.ToJsonString() == bank_once,
               "SP-PRESET: a populated bank round-trips byte-stably");
    TEST_CHECK(bank.common_system_prompt.mode == SystemPromptMode::Inherit &&
                   bank.openai_prompt.mode == SystemPromptMode::Inherit &&
                   bank.local_prompt.mode == SystemPromptMode::Inherit &&
                   bank.user_gguf_prompt.mode == SystemPromptMode::Inherit,
               "SP-PRESET: loading a bank does not touch any request scope");
    TEST_CHECK(bank_once.find("\"system_prompt_presets\": [{\"name\": \"one\"") !=
                   std::string::npos,
               "SP-PRESET: the writer emits the shared bank with name and text");

    AppConfig verbs;
    TEST_CHECK(verbs.SetSystemPromptPreset(2, SystemPromptPresetEntry{"", "third"}),
               "SP-PRESET: a locked slot-set verb succeeds");
    TEST_CHECK(verbs.system_prompt_presets[2].text == "third" &&
                   !verbs.system_prompt_presets[0].occupied,
               "SP-PRESET: slot 3 is independent of empty slots 1 and 2");
    TEST_CHECK(!verbs.SetSystemPromptPreset(3, SystemPromptPresetEntry{"x", "y"}) &&
                   !verbs.SetSystemPromptPreset(
                       0, SystemPromptPresetEntry{std::string(kMaxSystemPromptPresetNameBytes + 1, 'n'), "x"}) &&
                   !verbs.SetSystemPromptPreset(
                       0, SystemPromptPresetEntry{"x", std::string(kMaxSystemPromptConfigBytes + 1, 't')}),
               "SP-PRESET: out-of-range and over-cap writes are refused");
    TEST_CHECK(verbs.system_prompt_presets[0].name.empty() &&
                   !verbs.system_prompt_presets[0].occupied,
               "SP-PRESET: a refused write never changes stored user text");
    TEST_CHECK(verbs.SetSystemPromptPreset(1, SystemPromptPresetEntry{"empty", ""}) &&
                   verbs.SetSystemPromptPreset(0, SystemPromptPresetEntry{"", ""}),
               "SP-PRESET: two empty fields still create an occupied entry");
    TEST_CHECK(verbs.ClearSystemPromptPreset(1) &&
                   !verbs.system_prompt_presets[1].occupied,
               "SP-PRESET: per-slot clear removes only its slot");
    TEST_CHECK(!verbs.ClearSystemPromptPreset(9),
               "SP-PRESET: an out-of-range clear is refused");
    AppConfig verbs_roundtrip;
    TEST_CHECK(verbs_roundtrip.FromJsonString(verbs.ToJsonString()) &&
                   verbs_roundtrip.system_prompt_presets[0].occupied &&
                   verbs_roundtrip.system_prompt_presets[0].text.empty() &&
                   verbs_roundtrip.system_prompt_presets[1].name.empty() &&
                   verbs_roundtrip.system_prompt_presets[1].text.empty() &&
                   verbs_roundtrip.system_prompt_presets[2].text == "third" &&
                   verbs_roundtrip.system_prompt_presets[2].name.empty(),
               "SP-PRESET: slot set/clear lifecycle survives save/load; cleared slots reload empty");
    // 261205_0002 R4-03: clear-all is expressed as the three explicit slot
    // clears (the old ClearSystemPromptPresets verb was production-orphaned).
    // Clearing every slot marks the bank touched with no occupied entries, so
    // the writer emits [] exactly as before.
    TEST_CHECK(verbs.ClearSystemPromptPreset(0) && verbs.ClearSystemPromptPreset(1) &&
                   verbs.ClearSystemPromptPreset(2),
               "SP-PRESET: the explicit slot clears cover every bank position");
    TEST_CHECK(verbs.ToJsonString().find("\"system_prompt_presets\": []") != std::string::npos &&
                   verbs.system_prompt_presets_set &&
                   !verbs.HasInvalidSystemPromptPresets(),
               "SP-PRESET: clear-all emits [] and clears all slots");
    AppConfig clear_reload;
    TEST_CHECK(clear_reload.FromJsonString(verbs.ToJsonString()) &&
                   clear_reload.ToJsonString().find("\"system_prompt_presets\": []") !=
                       std::string::npos,
               "SP-PRESET: the touched empty [] state survives reload");

    const std::string at_cap(kMaxSystemPromptConfigBytes, 'a');
    const std::string at_name_cap(kMaxSystemPromptPresetNameBytes, 'n');
    AppConfig cap;
    TEST_CHECK(cap.FromJsonString("{\"system_prompt_presets\":[{\"name\":\"" + at_name_cap +
                                     "\",\"text\":\"" + at_cap + "\"}]}") &&
                   !cap.HasInvalidSystemPromptPresets() &&
                   cap.system_prompt_presets[0].text == at_cap,
               "SP-PRESET: exact 96-byte name and 16384-byte text caps are valid");
    const std::string over(kMaxSystemPromptConfigBytes + 1, 'z');
    struct InvalidCase { const char* name; std::string json; };
    const InvalidCase invalid_cases[] = {
        {"malformed-array", "{\"system_prompt_presets\": [{\"name\":\"a\",\"text\":\"b\"},]}"},
        {"non-array-object", "{\"system_prompt_presets\":{\"name\":\"a\",\"text\":\"b\"}}"},
        {"non-array-string", "{\"system_prompt_presets\":\"oops\"}"},
        {"non-array-null", "{\"system_prompt_presets\":null}"},
        {"wrong-entry-type", "{\"system_prompt_presets\":[42]}"},
        {"missing-name", "{\"system_prompt_presets\":[{\"text\":\"b\"}]}"},
        {"missing-text", "{\"system_prompt_presets\":[{\"name\":\"a\"}]}"},
        {"non-string-name", "{\"system_prompt_presets\":[{\"name\":42,\"text\":\"b\"}]}"},
        {"non-string-text", "{\"system_prompt_presets\":[{\"name\":\"a\",\"text\":42}]}"},
        {"object-text", "{\"system_prompt_presets\":[{\"name\":\"a\",\"text\":{\"x\":1}}]}"},
        {"bool-name", "{\"system_prompt_presets\":[{\"name\":true,\"text\":\"b\"}]}"},
        {"null-text", "{\"system_prompt_presets\":[{\"name\":\"a\",\"text\":null}]}"},
        {"four-entries", "{\"system_prompt_presets\":[{\"name\":\"1\",\"text\":\"a\"},"
                         "{\"name\":\"2\",\"text\":\"b\"},{\"name\":\"3\",\"text\":\"c\"},"
                         "{\"name\":\"4\",\"text\":\"d\"}]}"},
        {"over-cap-text", "{\"system_prompt_presets\":[{\"name\":\"a\",\"text\":\"" + over + "\"}]}"},
        {"over-cap-name", "{\"system_prompt_presets\":[{\"name\":\"" +
                             std::string(kMaxSystemPromptPresetNameBytes + 1, 'n') +
                             "\",\"text\":\"b\"}]}"},
        {"malformed-entry", "{\"system_prompt_presets\":[{\"name\":\"a\",\"text\":\"b\"},42]}"},
    };
    const auto dir = std::filesystem::current_path() / "build_sp1_config_docs";
    std::filesystem::create_directories(dir);
    const auto suffix = std::to_string(::GetCurrentProcessId());
    int invalid_index = 0;
    for (const auto& item : invalid_cases) {
        AppConfig invalid;
        TEST_CHECK(invalid.FromJsonString(item.json),
                   std::string("SP-PRESET: document loads for fail-closed bank handling: ") + item.name);
        TEST_CHECK(invalid.HasInvalidSystemPrompts() &&
                       invalid.HasInvalidSystemPromptPresets(),
                   std::string("SP-PRESET: Invalid bank is recorded: ") + item.name);
        const auto path = dir / (std::string("preset-") + item.name + "-" + suffix + ".json");
        {
            std::ofstream out(path, std::ios::binary | std::ios::trunc);
            out << item.json;
        }
        AppConfig loaded;
        TEST_CHECK(loaded.LoadFromFile(path),
                   std::string("SP-PRESET: LoadFromFile handles damaged bank: ") + item.name);
        TEST_CHECK(!loaded.SaveToFile(path),
                   std::string("SP-PRESET: SaveToFile refuses damaged bank: ") + item.name);
        std::ifstream in(path, std::ios::binary);
        const std::string preserved((std::istreambuf_iterator<char>(in)),
                                    std::istreambuf_iterator<char>());
        TEST_CHECK(preserved == item.json,
                   std::string("SP-PRESET: refused save preserves original bytes: ") + item.name);
        ++invalid_index;
    }
    (void)invalid_index;

    AppConfig repaired;
    repaired.FromJsonString(invalid_cases[8].json);
    TEST_CHECK(repaired.SetSystemPromptPreset(0, SystemPromptPresetEntry{"fixed", "kept"}),
               "SP-PRESET: explicit slot repair succeeds");
    // 270101 W1R-F1: explicit temp output path. The zero-arg SaveToFile()
    // resolves the real %LOCALAPPDATA% config and clobbered the user config.
    TEST_CHECK(!repaired.HasInvalidSystemPromptPresets() &&
                   repaired.SaveToFile(dir / "sp-preset-repaired.json"),
               "SP-PRESET: repairing the invalid slot re-enables SaveToFile");
    AppConfig cleared;
    cleared.FromJsonString(invalid_cases[12].json);
    // 261205_0002 R4-03: the clear-all repair is the three explicit slot
    // clears; each clear is the same container repair the removed
    // ClearSystemPromptPresets verb performed.
    TEST_CHECK(cleared.ClearSystemPromptPreset(0) && cleared.ClearSystemPromptPreset(1) &&
                   cleared.ClearSystemPromptPreset(2),
               "SP-PRESET: the explicit slot clears repair the malformed container");
    // 270101 W1R-F1: explicit temp output path (see above).
    TEST_CHECK(!cleared.HasInvalidSystemPromptPresets() &&
                   cleared.SaveToFile(dir / "sp-preset-cleared.json") &&
                   cleared.ToJsonString().find("\"system_prompt_presets\": []") != std::string::npos,
               "SP-PRESET: clear-all repairs even a four-entry malformed bank");

    // 261205_0002 fix round 1 (R1-02): the four-entry container retains its
    // three parseable slots. Either explicit slot verb repairs the container
    // without discarding the other valid slots.
    AppConfig container_set;
    TEST_CHECK(container_set.FromJsonString(invalid_cases[12].json) &&
                   container_set.system_prompt_presets_invalid &&
                   container_set.system_prompt_presets[0].text == "a" &&
                   container_set.system_prompt_presets[2].text == "c",
               "SP-PRESET R1-02: a malformed four-entry container preserves three valid slots");
    TEST_CHECK(!container_set.SetSystemPromptPreset(
                   3, SystemPromptPresetEntry{"refused", "out of range"}) &&
                   !container_set.SetSystemPromptPreset(
                       1, SystemPromptPresetEntry{std::string(kMaxSystemPromptPresetNameBytes + 1, 'n'),
                                                  "refused"}) &&
                   !container_set.ClearSystemPromptPreset(9) &&
                   container_set.system_prompt_presets_invalid,
               "SP-PRESET R1-02: refused slot verbs leave the malformed-container flag set");
    TEST_CHECK(container_set.SetSystemPromptPreset(1, SystemPromptPresetEntry{"repaired", "b2"}),
               "SP-PRESET R1-02: an explicit valid slot Set repairs the container");
    TEST_CHECK(!container_set.system_prompt_presets_invalid &&
                   !container_set.HasInvalidSystemPromptPresets() &&
                   container_set.system_prompt_presets[0].text == "a" &&
                   container_set.system_prompt_presets[1].text == "b2" &&
                   container_set.system_prompt_presets[2].text == "c",
               "SP-PRESET R1-02: slot Set clears only the container flag and keeps other valid slots");
    const std::string container_set_json = container_set.ToJsonString();
    TEST_CHECK(container_set_json.find("\"name\": \"repaired\", \"text\": \"b2\"") !=
                   std::string::npos &&
                   container_set_json.find("\"name\": \"1\", \"text\": \"a\"") !=
                       std::string::npos &&
                   container_set_json.find("\"name\": \"3\", \"text\": \"c\"") !=
                       std::string::npos,
               "SP-PRESET R1-02: repaired slot serialization preserves slots 1 and 3");
    AppConfig container_set_path;
    const auto container_set_file =
        dir / (std::string("preset-container-set-") + suffix + ".json");
    {
        std::ofstream out(container_set_file, std::ios::binary | std::ios::trunc);
        out << invalid_cases[12].json;
    }
    TEST_CHECK(container_set_path.LoadFromFile(container_set_file) &&
                   !container_set_path.SaveToFile(container_set_file) &&
                   container_set_path.SetSystemPromptPreset(
                       1, SystemPromptPresetEntry{"repaired", "b2"}) &&
                   container_set_path.SaveToFile(container_set_file),
               "SP-PRESET R1-02: explicit slot Set unlocks SaveToFile for a malformed container");

    AppConfig container_clear;
    TEST_CHECK(container_clear.FromJsonString(invalid_cases[12].json) &&
                   container_clear.ClearSystemPromptPreset(1),
               "SP-PRESET R1-02: an explicit slot Clear repairs the container");
    TEST_CHECK(!container_clear.system_prompt_presets_invalid &&
                   !container_clear.HasInvalidSystemPromptPresets() &&
                   !container_clear.system_prompt_presets[1].occupied &&
                   container_clear.system_prompt_presets[0].text == "a" &&
                   container_clear.system_prompt_presets[2].text == "c",
               "SP-PRESET R1-02: slot Clear clears the container flag and keeps other valid slots");
    AppConfig container_clear_path;
    const auto container_clear_file =
        dir / (std::string("preset-container-clear-") + suffix + ".json");
    {
        std::ofstream out(container_clear_file, std::ios::binary | std::ios::trunc);
        out << invalid_cases[12].json;
    }
    TEST_CHECK(container_clear_path.LoadFromFile(container_clear_file) &&
                   !container_clear_path.SaveToFile(container_clear_file) &&
                   container_clear_path.ClearSystemPromptPreset(1) &&
                   container_clear_path.SaveToFile(container_clear_file),
               "SP-PRESET R1-02: explicit slot Clear unlocks SaveToFile for a malformed container");
    AppConfig container_clear_reload;
    TEST_CHECK(container_clear_reload.FromJsonString(container_clear.ToJsonString()) &&
                   container_clear_reload.system_prompt_presets[1].name.empty() &&
                   container_clear_reload.system_prompt_presets[1].text.empty() &&
                   container_clear_reload.system_prompt_presets[0].text == "a" &&
                   container_clear_reload.system_prompt_presets[2].text == "c",
               "SP-PRESET R1-02: cleared middle slot stays empty without renumbering preserved slots");
    AppConfig unrelated_invalid;
    TEST_CHECK(unrelated_invalid.FromJsonString(
                   "{\"system_prompt_presets\":[{\"name\":\"a\",\"text\":\"a\"},"
                   "{\"name\":\"b\"},{\"name\":\"c\",\"text\":\"c\"}]}") &&
                   unrelated_invalid.SetSystemPromptPreset(
                       2, SystemPromptPresetEntry{"c", "repaired"}) &&
                   unrelated_invalid.HasInvalidSystemPromptPresets() &&
                   // 270101 W1R-F1: explicit temp path; refusal is asserted
                   // before any write, so this must never reach the real config.
                   !unrelated_invalid.SaveToFile(dir / "sp-preset-unrelated.json"),
               "SP-PRESET R1-02: repairing one slot does not bypass a different invalid slot");
    AppConfig refused_absent;
    TEST_CHECK(!refused_absent.SetSystemPromptPreset(
                   3, SystemPromptPresetEntry{"refused", "out of range"}) &&
                   !refused_absent.ClearSystemPromptPreset(9) &&
                   !refused_absent.system_prompt_presets_set &&
                   refused_absent.ToJsonString().find("system_prompt_presets") ==
                       std::string::npos &&
                   refused_absent.ToJsonString() == fresh_config.ToJsonString(),
               "SP-PRESET R1-02/R1-12: refused writes keep an absent bank byte-identical");

    AppConfig scopes;
    SystemPromptScopeState common;
    common.mode = SystemPromptMode::Custom;
    common.text = "unchanged common";
    scopes.SetCommonSystemPrompt(common);
    const std::string scope_before = scopes.ToJsonString();
    TEST_CHECK(scopes.SetSystemPromptPreset(0, SystemPromptPresetEntry{"p", "preset"}) &&
                   scopes.common_system_prompt.text == "unchanged common",
               "SP-PRESET: bank writes never mutate a scope");
    TEST_CHECK(ResolveOpenAiSystemPrompt(scopes.openai_profiles.empty()
                                            ? SystemPromptScopeState{}
                                            : scopes.openai_profiles[0].prompt,
                                        scopes.openai_prompt,
                                        scopes.common_system_prompt).text ==
                   "unchanged common" &&
                   ResolveLocalSystemPrompt(scopes.local_prompt,
                                            scopes.common_system_prompt).text ==
                       "unchanged common",
               "SP-PRESET: the five-scope precedence chains ignore the bank");
    TEST_CHECK(scope_before.find("unchanged common") != std::string::npos,
               "SP-PRESET: existing scope serialization remains present");
    AppConfig unknown_fields;
    TEST_CHECK(unknown_fields.FromJsonString(
                   "{\"system_prompt_presets\":[{\"name\":\"a\",\"text\":\"b\",\"future\":42}]}") &&
                   !unknown_fields.HasInvalidSystemPromptPresets() &&
                   unknown_fields.ToJsonString().find("future") == std::string::npos,
               "SP-PRESET: unknown entry fields are tolerated and omitted on write");
    TEST_CHECK(ResolveOpenAiSystemPrompt({}, {}, {}).mode == SystemPromptMode::Inherit &&
                   ResolveLocalSystemPrompt({}, {}).mode == SystemPromptMode::Inherit,
               "SP-PRESET: all-inherit request chains remain unchanged");

    // ---- 261205_0002 fix round 2 (R2-01/R2-03/R2-10): the unified --------
    // non-clearing rollback primitive. Undo restores bytes AND flags; only the
    // explicit repair verbs (Set/Clear/Clear-all) may lift the save gate.
    {
        // R2-01/R2-03: an originally-absent bank rolls back to untouched and
        // the next unrelated save emits no preset key (byte identity).
        AppConfig absent_rollback;
        const std::string absent_baseline = absent_rollback.ToJsonString();
        const auto absent_snapshot = absent_rollback.SnapshotSystemPromptPreset(0);
        TEST_CHECK(absent_rollback.SetSystemPromptPreset(
                       0, SystemPromptPresetEntry{"", "first save"}),
                   "SP-PRESET R2-01: the tentative first save mutates the bank");
        TEST_CHECK(absent_rollback.RollbackSystemPromptPreset(*absent_snapshot),
                   "SP-PRESET R2-01: rollback of an originally-absent bank succeeds");
        TEST_CHECK(!absent_rollback.system_prompt_presets_set &&
                       !absent_rollback.system_prompt_presets[0].occupied &&
                       absent_rollback.ToJsonString() == absent_baseline,
                   "SP-PRESET R2-01: rollback restores the untouched flag and full byte identity");
        SystemPromptScopeState unrelated;
        unrelated.mode = SystemPromptMode::Custom;
        unrelated.text = "unrelated scope";
        absent_rollback.SetCommonSystemPrompt(unrelated);
        const auto unrelated_file =
            dir / (std::string("preset-rollback-unrelated-") + suffix + ".json");
        TEST_CHECK(absent_rollback.SaveToFile(unrelated_file),
                   "SP-PRESET R2-01: the next unrelated save succeeds");
        {
            std::ifstream in(unrelated_file, std::ios::binary);
            const std::string unrelated_bytes((std::istreambuf_iterator<char>(in)),
                                              std::istreambuf_iterator<char>());
            TEST_CHECK(unrelated_bytes.find("system_prompt_presets") == std::string::npos,
                       "SP-PRESET R2-01: the unrelated save emits no preset key");
        }

        // R3-01/R3-02: the snapshot keeps the CONTAINER-only Invalid flag.
        // A container-clean bank with one damaged entry must remain container-clean.
        AppConfig entry_invalid;
        TEST_CHECK(entry_invalid.FromJsonString(
                       "{\"system_prompt_presets\":[{\"name\":\"a\"},"
                       "{\"name\":\"2\",\"text\":\"b\"},{\"name\":\"3\",\"text\":\"c\"}]}") &&
                       !entry_invalid.system_prompt_presets_invalid &&
                       entry_invalid.system_prompt_presets[0].invalid &&
                       entry_invalid.HasInvalidSystemPromptPresets(),
                   "SP-PRESET R3-01: the fixture is container-clean with per-entry damage");
        const auto entry_snapshot = entry_invalid.SnapshotSystemPromptPreset(2);
        TEST_CHECK(entry_snapshot && entry_snapshot->slot == 2 &&
                       entry_snapshot->entry.text == "c" &&
                       entry_snapshot->bank_was_touched &&
                       !entry_snapshot->bank_was_invalid,
                   "SP-PRESET R3-02: one snapshot returns slot, touched and container-only Invalid");
        TEST_CHECK(entry_invalid.SetSystemPromptPreset(
                       2, SystemPromptPresetEntry{"3", "tentative"}),
                   "SP-PRESET R3-01: a write on a healthy slot lands");
        TEST_CHECK(entry_invalid.RollbackSystemPromptPreset(*entry_snapshot) &&
                       !entry_invalid.system_prompt_presets_invalid &&
                       entry_invalid.HasInvalidSystemPromptPresets() &&
                       entry_invalid.system_prompt_presets[0].invalid &&
                       entry_invalid.system_prompt_presets[2].text == "c" &&
                       !entry_invalid.SaveToFile(dir / (std::string("preset-rollback-entry-") +
                                                        suffix + ".json")),
                   "SP-PRESET R3-01: rollback preserves the clean container and fail-closed entry damage");

        // R3-01/R3-05: a damaged container restores exactly, while explicit repair
        // remains the only operation that deliberately clears its flag.
        AppConfig dirty_flags;
        TEST_CHECK(dirty_flags.FromJsonString(invalid_cases[12].json) &&
                       dirty_flags.system_prompt_presets_invalid,
                   "SP-PRESET R3-05: the four-entry fixture starts container-invalid");
        const auto container_snapshot = dirty_flags.SnapshotSystemPromptPreset(1);
        TEST_CHECK(container_snapshot && container_snapshot->bank_was_invalid,
                   "SP-PRESET R3-01: the container snapshot captures the real Invalid flag");
        TEST_CHECK(dirty_flags.SetSystemPromptPreset(
                       1, SystemPromptPresetEntry{"2", "tentative"}) &&
                       !dirty_flags.system_prompt_presets_invalid,
                   "SP-PRESET R3-03: the tentative repair creates the reachable false->true rollback transition");
        TEST_CHECK(dirty_flags.RollbackSystemPromptPreset(*container_snapshot) &&
                       dirty_flags.system_prompt_presets_invalid &&
                       dirty_flags.HasInvalidSystemPromptPresets() &&
                       dirty_flags.system_prompt_presets[1].text == "b" &&
                       dirty_flags.system_prompt_presets_set &&
                       !dirty_flags.SaveToFile(dir / (std::string("preset-rollback-dirty-") +
                                                      suffix + ".json")),
                   "SP-PRESET R3-05: rollback restores container damage, slot bytes and save refusal");
        const auto repair_file =
            dir / (std::string("preset-rollback-repair-") + suffix + ".json");
        TEST_CHECK(dirty_flags.SetSystemPromptPreset(
                       1, SystemPromptPresetEntry{"2", "b2"}) &&
                       !dirty_flags.system_prompt_presets_invalid &&
                       !dirty_flags.HasInvalidSystemPromptPresets() &&
                       dirty_flags.SaveToFile(repair_file),
                   "SP-PRESET R3-05: an explicit successful repair still clears the container gate");

        // R3-03/R4-02: only the touched true->false rollback transition is
        // reachable (no mutation verb ever clears the flag after a snapshot
        // taken while it was set), and it restores the exact pre-mutation
        // value rather than an inferred value. The false->true twin has no
        // production path, so it is not pinned and carries no log branch.
        AppConfig absent_transition;
        const auto untouched_snapshot = absent_transition.SnapshotSystemPromptPreset(1);
        TEST_CHECK(absent_transition.SetSystemPromptPreset(
                       1, SystemPromptPresetEntry{"two", "tentative"}) &&
                       absent_transition.RollbackSystemPromptPreset(*untouched_snapshot) &&
                       !absent_transition.system_prompt_presets_set,
                   "SP-PRESET R3-03: rollback restores touched true->false");

        // R3-02/R3-04: out-of-range snapshots are refused and malformed rollback
        // snapshots cannot escape their slot bounds.
        AppConfig slot_guard;
        SystemPromptPresetSnapshot guard_snapshot;
        guard_snapshot.slot = 3;
        TEST_CHECK(!slot_guard.SnapshotSystemPromptPreset(3) &&
                       !slot_guard.SnapshotSystemPromptPreset(kSystemPromptPresetSlots) &&
                       !slot_guard.RollbackSystemPromptPreset(guard_snapshot) &&
                       !slot_guard.SetSystemPromptPreset(3, SystemPromptPresetEntry{"snap", "shot"}) &&
                       !slot_guard.ClearSystemPromptPreset(9) &&
                       !slot_guard.system_prompt_presets_set &&
                       !slot_guard.HasInvalidSystemPromptPresets() &&
                       slot_guard.ToJsonString() == fresh_config.ToJsonString(),
                   "SP-PRESET R3-02: out-of-range snapshot/rollback/set/clear leave the bank byte-identical");
    }

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] SP-PRESET system prompt preset bank tests completed."
                  << std::endl;
    } else {
        std::cout << "[FAIL] SP-PRESET system prompt preset bank tests: "
                  << (g_failed_count - failures_before) << " check(s) failed." << std::endl;
    }
}

void TestSystemPromptConfigCore() {
    std::cout << "\n=== SP-1 System Prompt Config Core Tests ===" << std::endl;
    const int failures_before = g_failed_count;

    // ---- (1) mode-token helpers ------------------------------------------
    TEST_CHECK(SystemPromptModeFromToken("custom") == SystemPromptMode::Custom,
               "SP-1: \"custom\" -> Custom");
    TEST_CHECK(SystemPromptModeFromToken("builtin") == SystemPromptMode::Builtin,
               "SP-1: \"builtin\" -> Builtin");
    TEST_CHECK(SystemPromptModeFromToken("") == SystemPromptMode::Inherit,
               "SP-1: empty token -> Inherit (key omitted)");
    TEST_CHECK(SystemPromptModeFromToken("bogus") == SystemPromptMode::Inherit,
               "SP-1: unknown token -> Inherit");
    TEST_CHECK(SystemPromptModeFromToken("Custom") == SystemPromptMode::Custom,
               "SP-1: token match is ASCII case-insensitive");
    TEST_CHECK(SystemPromptModeToken(SystemPromptMode::Custom) == "custom" &&
                   SystemPromptModeToken(SystemPromptMode::Empty) == "custom" &&
                   SystemPromptModeToken(SystemPromptMode::Builtin) == "builtin" &&
                   SystemPromptModeToken(SystemPromptMode::Inherit).empty(),
               "SP-1: mode -> token round trip (Empty rides \"custom\", Inherit omits)");

    // ---- (2) ParseSystemPromptPair state machine --------------------------
    {
        const SystemPromptScopeState absent = ParseSystemPromptPair("");
        TEST_CHECK(absent.mode == SystemPromptMode::Inherit && !absent.touched &&
                       absent.text.empty(),
                   "SP-1: empty block -> Inherit+untouched");
        const SystemPromptScopeState empty_obj = ParseSystemPromptPair("{}");
        TEST_CHECK(empty_obj.mode == SystemPromptMode::Inherit && !empty_obj.touched,
                   "SP-1: empty object -> Inherit+untouched (a pre-SP-1 block is a no-op)");
        const SystemPromptScopeState malformed = ParseSystemPromptPair("{");
        TEST_CHECK(malformed.mode == SystemPromptMode::Invalid && malformed.touched,
                   "SP1-05: malformed block -> Invalid+touched, never inherited defaults");
        const SystemPromptScopeState lone_text =
            ParseSystemPromptPair("{\"system_prompt\": \"hello {source}\"}");
        TEST_CHECK(lone_text.mode == SystemPromptMode::Custom && lone_text.touched &&
                       lone_text.text == "hello {source}",
                   "SP-1: lone system_prompt text -> Custom (the PR #2 wire meaning)");
        const SystemPromptScopeState custom =
            ParseSystemPromptPair("{\"system_prompt_override\": \"custom\", "
                                  "\"system_prompt\": \"be literal\"}");
        TEST_CHECK(custom.mode == SystemPromptMode::Custom && custom.text == "be literal",
                   "SP-1: override:\"custom\" + text -> Custom");
        const SystemPromptScopeState empty =
            ParseSystemPromptPair("{\"system_prompt_override\": \"custom\", "
                                  "\"system_prompt\": \"\"}");
        TEST_CHECK(empty.mode == SystemPromptMode::Empty && empty.touched && empty.text.empty(),
                   "SP-1: override:\"custom\" + \"\" -> Empty (intentional empty, NOT Inherit)");
        const SystemPromptScopeState builtin =
            ParseSystemPromptPair("{\"system_prompt_override\": \"builtin\", "
                                  "\"system_prompt\": \"ignored\"}");
        TEST_CHECK(builtin.mode == SystemPromptMode::Builtin && builtin.text.empty(),
                   "SP-1: override:\"builtin\" -> Builtin, payload ignored");
        const SystemPromptScopeState unknown_with_text =
            ParseSystemPromptPair("{\"system_prompt_override\": \"bogus\", "
                                  "\"system_prompt\": \"kept\"}");
        TEST_CHECK(unknown_with_text.mode == SystemPromptMode::Invalid &&
                       unknown_with_text.text.empty() && unknown_with_text.touched,
                   "SP1-05: explicit unknown override + text -> Invalid, never Custom");
        const SystemPromptScopeState unknown_alone =
            ParseSystemPromptPair("{\"system_prompt_override\": \"bogus\"}");
        TEST_CHECK(unknown_alone.mode == SystemPromptMode::Invalid && unknown_alone.touched,
                   "SP1-05: explicit unknown override alone -> Invalid+touched");
        const SystemPromptScopeState explicit_empty =
            ParseSystemPromptPair("{\"system_prompt_override\": \"\", "
                                  "\"system_prompt\": \"kept\"}");
        TEST_CHECK(explicit_empty.mode == SystemPromptMode::Invalid &&
                       explicit_empty.text.empty(),
                   "SP1-05: explicit empty override -> Invalid, never absent-token Custom");
        const SystemPromptScopeState mistyped =
            ParseSystemPromptPair("{\"system_prompt_override\": 42, "
                                  "\"system_prompt\": \"kept\"}");
        TEST_CHECK(mistyped.mode == SystemPromptMode::Invalid,
                   "SP1-05: mistyped explicit override -> Invalid");
        const SystemPromptScopeState whitespace =
            ParseSystemPromptPair("{\"system_prompt_override\": \"custom \", "
                                  "\"system_prompt\": \"kept\"}");
        TEST_CHECK(whitespace.mode == SystemPromptMode::Invalid,
                   "SP1-05: whitespace-suffixed override -> Invalid, not normalized Custom");
        TEST_CHECK(ParseSystemPromptPair("{\"system_prompt\": \"\"}").mode ==
                       SystemPromptMode::Inherit,
                   "SP1-05: a lone empty payload remains the legacy Inherit reading");
        // Escape decoding rides the shared reader: a JSON-escaped payload
        // arrives decoded at the scope text.
        const SystemPromptScopeState escaped =
            ParseSystemPromptPair("{\"system_prompt\": \"line1\\nline2 \\\"q\\\"\"}");
        TEST_CHECK(escaped.text == "line1\nline2 \"q\"",
                   "SP-1: the payload is JSON-unescaped at the shared choke");
    }

    // ---- (3) the 16 KiB load boundary and fail-closed persistence ---------
    {
        const std::string ascii_cap(kMaxSystemPromptConfigBytes, 'a');
        const SystemPromptScopeState at_cap =
            ParseSystemPromptPair("{\"system_prompt\": \"" + ascii_cap + "\"}");
        TEST_CHECK(at_cap.text.size() == kMaxSystemPromptConfigBytes,
                   "SP-1: exactly 16384 bytes survive the cap");
        const std::string ascii_over(kMaxSystemPromptConfigBytes + 1, 'a');
        const SystemPromptScopeState over_cap =
            ParseSystemPromptPair("{\"system_prompt\": \"" + ascii_over + "\"}");
        TEST_CHECK(over_cap.mode == SystemPromptMode::Invalid &&
                       over_cap.text.empty() && over_cap.touched,
                   "SP1-06: 16385 bytes -> Invalid, never a truncated Custom payload");
        // 6000 x U+D55C ('한', 3 bytes each = 18000 bytes): load rejection
        // must preserve the source rather than split or shorten a code point.
        std::string multibyte;
        for (int i = 0; i < 6000; ++i) {
            multibyte += "\xED\x95\x9C";  // U+D55C in UTF-8
        }
        const SystemPromptScopeState multi_cap =
            ParseSystemPromptPair("{\"system_prompt\": \"" + multibyte + "\"}");
        TEST_CHECK(multi_cap.mode == SystemPromptMode::Invalid &&
                       multi_cap.text.empty(),
                   "SP1-06: an over-cap multibyte payload is rejected intact, not truncated");
        const SystemPromptScopeState builtin_over =
            ParseSystemPromptPair("{\"system_prompt_override\": \"builtin\", "
                                  "\"system_prompt\": \"" + ascii_over + "\"}");
        TEST_CHECK(builtin_over.mode == SystemPromptMode::Invalid,
                   "SP1-06: even a builtin scope rejects an over-cap stored payload");
    }

    // ---- (4a) every load surface fails closed and save preserves bytes ----
    {
        const std::string over(kMaxSystemPromptConfigBytes + 1, 'z');
        struct SurfaceCase {
            const char* name;
            std::string json;
        };
        const SurfaceCase surfaces[] = {
            {"common", "{\"system_prompt_override\":\"inherit\",\"system_prompt\":\"x\"}"},
            {"openai", "{\"openai\":{\"system_prompt_override\":\"inherit\",\"system_prompt\":\"x\"}}"},
            {"local", "{\"local\":{\"system_prompt_override\":\"inherit\",\"system_prompt\":\"x\"}}"},
            {"user_gguf", "{\"user_gguf\":{\"system_prompt_override\":\"inherit\",\"system_prompt\":\"x\"}}"},
            {"profile", "{\"openai_profiles\":[{\"name\":\"p\",\"system_prompt_override\":\"inherit\",\"system_prompt\":\"x\"}]}"},
            {"common-over-cap", "{\"system_prompt_override\":\"custom\",\"system_prompt\":\"" + over + "\"}"},
            {"openai-over-cap", "{\"openai\":{\"system_prompt\":\"" + over + "\"}}"},
            {"local-over-cap", "{\"local\":{\"system_prompt\":\"" + over + "\"}}"},
            {"user_gguf-over-cap", "{\"user_gguf\":{\"system_prompt\":\"" + over + "\"}}"},
            {"profile-over-cap", "{\"openai_profiles\":[{\"name\":\"p\",\"system_prompt\":\"" + over + "\"}]}"},
        };
        const auto dir = std::filesystem::current_path() / "build_sp1_config_docs";
        const auto suffix = std::to_string(::GetCurrentProcessId());
        int surface_index = 0;
        for (const auto& surface : surfaces) {
            AppConfig cfg;
            TEST_CHECK(cfg.FromJsonString(surface.json),
                       std::string("SP1-05/06: load succeeds for ") + surface.name);
            TEST_CHECK(cfg.HasInvalidSystemPrompts(),
                       std::string("SP1-05/06: invalid state recorded for ") + surface.name);
            const auto path = dir / (std::string(surface.name) + "-" + suffix + ".json");
            std::filesystem::create_directories(dir);
            {
                std::ofstream out(path, std::ios::binary | std::ios::trunc);
                out << surface.json;
            }
            AppConfig loaded;
            TEST_CHECK(loaded.LoadFromFile(path),
                       std::string("SP1-06: LoadFromFile succeeds for ") + surface.name);
            TEST_CHECK(!loaded.SaveToFile(path),
                       std::string("SP1-06: SaveToFile refuses ") + surface.name);
            std::ifstream in(path, std::ios::binary);
            const std::string preserved((std::istreambuf_iterator<char>(in)),
                                         std::istreambuf_iterator<char>());
            TEST_CHECK(preserved == surface.json,
                       std::string("SP1-06: refused save preserves every source byte for ") + surface.name);
            ++surface_index;
        }
        (void)surface_index;
        AppConfig repaired;
        TEST_CHECK(repaired.FromJsonString(surfaces[0].json) &&
                       repaired.HasInvalidSystemPrompts(),
                   "SP1-06: malformed common scope starts save-blocked");
        repaired.SetCommonSystemPrompt(SystemPromptScopeState{});
        TEST_CHECK(!repaired.HasInvalidSystemPrompts(),
                   "SP1-06: an explicit locked repair clears the invalid state");
        TEST_CHECK(repaired.ToJsonString().find("\"system_prompt\"") == std::string::npos,
                   "SP1-05: repaired invalid override is never laundered to custom");
        SystemPromptScopeState bad_profile;
        bad_profile.mode = SystemPromptMode::Invalid;
        repaired.SetOpenAiProfiles({OpenAiProfile{}});
        repaired.openai_profiles[0].prompt = bad_profile;
        // 270101 W1R-F1: explicit temp path (refusal is asserted, no write).
        TEST_CHECK(repaired.HasInvalidSystemPrompts() &&
                       !repaired.SaveToFile(dir / "sp-profile-invalid.json"),
                   "SP1-06: an invalid profile scope independently blocks saves");
        repaired.SetOpenAiProfiles({});
        TEST_CHECK(!repaired.HasInvalidSystemPrompts(),
                   "SP1-06: replacing the invalid profile library re-enables saves");
    }

    // ---- (4b) Invalid is authoritative in both resolution chains ---------
    {
        SystemPromptScopeState invalid;
        invalid.mode = SystemPromptMode::Invalid;
        invalid.touched = true;
        SystemPromptScopeState custom;
        custom.mode = SystemPromptMode::Custom;
        custom.text = "must not reappear";
        TEST_CHECK(ResolveOpenAiSystemPrompt(SystemPromptScopeState{}, invalid, custom).mode ==
                       SystemPromptMode::Invalid,
                   "SP1-05: an invalid OpenAI global scope blocks a common custom fallback");
        TEST_CHECK(ResolveOpenAiSystemPrompt(SystemPromptScopeState{}, SystemPromptScopeState{},
                                             invalid).mode == SystemPromptMode::Invalid,
                   "SP1-05: an invalid common scope does not resolve to Builtin");
        TEST_CHECK(ResolveLocalSystemPrompt(invalid, custom).mode == SystemPromptMode::Invalid,
                   "SP1-05: an invalid local scope does not resolve to common Custom");
        TEST_CHECK(ResolveLocalSystemPrompt(SystemPromptScopeState{}, invalid).mode ==
                       SystemPromptMode::Invalid,
                   "SP1-05: an invalid common scope does not resolve to local Builtin");

    }

    // ---- (5a) default config emits NOTHING new ---------------------------
    {
        AppConfig cfg;
        const std::string out = cfg.ToJsonString();
        TEST_CHECK(out.find("\"system_prompt\"") == std::string::npos,
                   "SP-1: default emission carries no system_prompt key (any scope)");
        TEST_CHECK(out.find("\"local\"") == std::string::npos,
                   "SP-1: default emission carries no local object");
        TEST_CHECK(out.find("\"user_gguf\"") == std::string::npos,
                   "SP-1: default emission carries no user_gguf object");
    }

    // ---- (5b) pre-SP-1 file round trip: byte-identity of the new surface --
    {
        const std::string pre_feature =
            "{\n"
            "  \"engine_type\": \"auto\",\n"
            "  \"cloud_fallback_enabled\": false,\n"
            "  \"engine_host\": { \"enabled\": true, \"spawn\": true, "
            "\"idle_exit_ms\": 600000, \"worker_idle_ms\": 90000, \"warmup\": false },\n"
            "  \"openai\": {\n"
            "    \"base_url\": \"https://api.openai.com\",\n"
            "    \"model\": \"gpt-4o-mini\",\n"
            "    \"reasoning_effort\": \"\",\n"
            "    \"api_key_dpapi\": \"\",\n"
            "    \"api_key_sha256\": \"\",\n"
            "    \"http_consent_given\": false,\n"
            "    \"http_consent_origin\": \"\",\n"
            "    \"send_temperature\": false,\n"
            "    \"temperature\": 0.2\n"
            "  },\n"
            "  \"openai_profiles\": [\n"
            "    {\n"
            "      \"name\": \"openai / gpt-4o-mini\",\n"
            "      \"base_url\": \"https://api.openai.com\",\n"
            "      \"model\": \"gpt-4o-mini\",\n"
            "      \"reasoning_effort\": \"\",\n"
            "      \"api_key_dpapi\": \"\",\n"
            "      \"api_key_sha256\": \"\",\n"
            "      \"http_consent_given\": false,\n"
            "      \"send_temperature\": false,\n"
            "      \"temperature\": 0.2\n"
            "    }\n"
            "  ]\n"
            "}\n";
        AppConfig cfg;
        TEST_CHECK(cfg.FromJsonString(pre_feature), "SP-1: pre-feature file parses");
        const std::string emitted = cfg.ToJsonString();
        TEST_CHECK(emitted.find("\"system_prompt\"") == std::string::npos,
                   "SP-1: pre-feature round trip emits NO new key (block, entry, top level)");
        TEST_CHECK(emitted.find("\"local\"") == std::string::npos &&
                       emitted.find("\"user_gguf\"") == std::string::npos,
                   "SP-1: pre-feature round trip emits no local/user_gguf object");
        TEST_CHECK(cfg.common_system_prompt.mode == SystemPromptMode::Inherit &&
                       cfg.openai_prompt.mode == SystemPromptMode::Inherit &&
                       cfg.local_prompt.mode == SystemPromptMode::Inherit &&
                       cfg.user_gguf_prompt.mode == SystemPromptMode::Inherit &&
                       cfg.openai_profiles.size() == 1 &&
                       cfg.openai_profiles[0].prompt.mode == SystemPromptMode::Inherit,
                   "SP-1: every scope of a pre-feature file loads Inherit+untouched");
    }

    // ---- (4) full-house round trip across all five surfaces ---------------
    {
        const std::string full_house =
            "{\n"
            "  \"system_prompt\": \"common {target} body\",\n"
            "  \"system_prompt_override\": \"custom\",\n"
            "  \"openai\": {\n"
            "    \"base_url\": \"https://api.openai.com\",\n"
            "    \"model\": \"gpt-4o-mini\",\n"
            "    \"reasoning_effort\": \"\",\n"
            "    \"api_key_dpapi\": \"\",\n"
            "    \"api_key_sha256\": \"\",\n"
            "    \"http_consent_given\": false,\n"
            "    \"http_consent_origin\": \"\",\n"
            "    \"system_prompt_override\": \"builtin\",\n"
            "    \"send_temperature\": false,\n"
            "    \"temperature\": 0.2\n"
            "  },\n"
            "  \"openai_profiles\": [\n"
            "    {\n"
            "      \"name\": \"work\",\n"
            "      \"base_url\": \"https://office.example\",\n"
            "      \"model\": \"llama-3\",\n"
            "      \"reasoning_effort\": \"\",\n"
            "      \"api_key_dpapi\": \"\",\n"
            "      \"api_key_sha256\": \"\",\n"
            "      \"http_consent_given\": false,\n"
            "      \"send_temperature\": false,\n"
            "      \"temperature\": 0.2,\n"
            "      \"system_prompt\": \"profile {source} body\",\n"
            "      \"system_prompt_override\": \"custom\"\n"
            "    }\n"
            "  ],\n"
            "  \"local\": {\n"
            "    \"system_prompt\": \"\",\n"
            "    \"system_prompt_override\": \"custom\"\n"
            "  },\n"
            "  \"user_gguf\": {\n"
            "    \"system_prompt\": \"gguf body {source}->{target}\",\n"
            "    \"system_prompt_override\": \"custom\"\n"
            "  }\n"
            "}\n";
        AppConfig cfg;
        TEST_CHECK(cfg.FromJsonString(full_house), "SP-1: full-house file parses");
        TEST_CHECK(cfg.common_system_prompt.mode == SystemPromptMode::Custom &&
                       cfg.common_system_prompt.text == "common {target} body" &&
                       cfg.common_system_prompt.touched,
                   "SP-1: common top-level pair parses as Custom");
        TEST_CHECK(cfg.openai_prompt.mode == SystemPromptMode::Builtin &&
                       cfg.openai_prompt.touched,
                   "SP-1: openai-block pair parses as Builtin");
        TEST_CHECK(cfg.local_prompt.mode == SystemPromptMode::Empty &&
                       cfg.local_prompt.text.empty(),
                   "SP-1: local object parses as Empty (intentional empty)");
        TEST_CHECK(cfg.user_gguf_prompt.mode == SystemPromptMode::Custom &&
                       cfg.user_gguf_prompt.text == "gguf body {source}->{target}",
                   "SP-1: user_gguf object parses as Custom");
        TEST_CHECK(cfg.openai_profiles.size() == 1 &&
                       cfg.openai_profiles[0].prompt.mode == SystemPromptMode::Custom &&
                       cfg.openai_profiles[0].prompt.text == "profile {source} body",
                   "SP-1: the profile entry pair parses into the entry scope");

        // emit -> re-parse equality (values AND shape stability)
        const std::string emitted = cfg.ToJsonString();
        TEST_CHECK(emitted.find("\"system_prompt\": \"common {target} body\"") !=
                       std::string::npos &&
                       emitted.find("\"system_prompt_override\": \"builtin\"") !=
                           std::string::npos &&
                       emitted.find("\"local\": {") != std::string::npos &&
                       emitted.find("\"user_gguf\": {") != std::string::npos,
                   "SP-1: emission carries all five touched scopes");
        AppConfig cfg2;
        TEST_CHECK(cfg2.FromJsonString(emitted), "SP-1: the emission re-parses");
        TEST_CHECK(cfg2.common_system_prompt.mode == cfg.common_system_prompt.mode &&
                       cfg2.common_system_prompt.text == cfg.common_system_prompt.text &&
                       cfg2.openai_prompt.mode == cfg.openai_prompt.mode &&
                       cfg2.local_prompt.mode == cfg.local_prompt.mode &&
                       cfg2.user_gguf_prompt.mode == cfg.user_gguf_prompt.mode &&
                       cfg2.user_gguf_prompt.text == cfg.user_gguf_prompt.text &&
                       cfg2.openai_profiles.size() == 1 &&
                       cfg2.openai_profiles[0].prompt.mode ==
                           cfg.openai_profiles[0].prompt.mode &&
                       cfg2.openai_profiles[0].prompt.text ==
                           cfg.openai_profiles[0].prompt.text,
                   "SP-1: parse -> emit -> re-parse is value-stable for every scope");
    }

    // ---- (5c) Reset-to-inherit clears the fold ----------------------------
    {
        AppConfig cfg;
        SystemPromptScopeState custom;
        custom.mode = SystemPromptMode::Custom;
        custom.text = "temporary";
        cfg.SetCommonSystemPrompt(custom);
        cfg.SetLocalSystemPrompt(custom);
        TEST_CHECK(cfg.ToJsonString().find("\"system_prompt\"") != std::string::npos,
                   "SP-1: touched scopes emit their pair");
        cfg.SetCommonSystemPrompt(SystemPromptScopeState{});
        cfg.SetLocalSystemPrompt(SystemPromptScopeState{});
        const std::string reset = cfg.ToJsonString();
        TEST_CHECK(reset.find("\"system_prompt\"") == std::string::npos &&
                       reset.find("\"local\"") == std::string::npos,
                   "SP-1: Reset-to-inherit clears the fold; the keys disappear on save");
    }

    // ---- (5d) SP1-02 all-five-scope reset pin -------------------------------
    {
        std::string main_src;
        TEST_CHECK(ReadRepoSrc(L"src\\main.cpp", main_src),
                   "SP1-02: src/main.cpp is readable for the reset-order pin");
        const std::size_t reset_at = main_src.find("auto apply_system_defaults = [&]() {");
        const std::size_t reset_end =
            main_src.find("emebalachat::PlayLangChange();", reset_at);
        const std::string reset = main_src.substr(
            reset_at, reset_end == std::string::npos ? std::string::npos
                                                     : reset_end - reset_at);
        struct ResetStep {
            const char* call;
            const char* label;
        };
        const ResetStep steps[] = {
            {"profile.prompt = emebalachat::SystemPromptScopeState{};",
             "SP1-02: reset clears each profile prompt before adopting the library"},
            {"config.SetOpenAiProfiles(std::move(reset_profiles));",
             "SP1-02: reset adopts the cleared profile library through the locked verb"},
            {"config.SetCommonSystemPrompt(emebalachat::SystemPromptScopeState{});",
             "SP1-02: reset clears the common scope through its locked verb"},
            {"config.SetOpenAiSystemPrompt(emebalachat::SystemPromptScopeState{});",
             "SP1-02: reset clears the OpenAI global scope through its locked verb"},
            {"config.SetLocalSystemPrompt(emebalachat::SystemPromptScopeState{});",
             "SP1-02: reset clears the local scope through its locked verb"},
            {"config.SetUserGgufSystemPrompt(emebalachat::SystemPromptScopeState{});",
             "SP1-02: reset clears the user-GGUF scope through its locked verb"},
            {"emebalachat::ApplyLocalSystemPromptBridge(config, engine);",
             "SP1-02: reset publishes the cleared local scopes before save"},
            {"emebalachat::ApplyOpenAiSystemPromptBridge(config);",
             "SP1-02: reset re-resolves the cleared OpenAI scopes before save"},
            {"engine.SetOpenAiConfig(config.openai);",
             "SP1-02: reset publishes the request snapshot before save"},
            {"config.SaveToFile();",
             "SP1-02: reset persists all cleared scopes in the one atomic save"},
        };
        std::size_t previous = 0;
        bool ordered = reset_at != std::string::npos;
        for (const auto& step : steps) {
            const std::size_t at = reset.find(step.call);
            TEST_CHECK(at != std::string::npos, step.label);
            ordered = ordered && at != std::string::npos && at > previous;
            previous = at;
        }
        TEST_CHECK(ordered,
                   "SP1-02: reset clears all five scopes, runs both bridges, then saves");

        AppConfig cfg;
        OpenAiProfile profile;
        profile.name = "reset-profile";
        profile.cfg.base_url = "https://api.example.com";
        profile.cfg.model = "m";
        profile.prompt.mode = SystemPromptMode::Custom;
        profile.prompt.text = "profile prompt";
        cfg.SetOpenAiProfiles({profile});
        SystemPromptScopeState custom;
        custom.mode = SystemPromptMode::Custom;
        custom.text = "scope prompt";
        cfg.SetCommonSystemPrompt(custom);
        cfg.SetOpenAiSystemPrompt(custom);
        cfg.SetLocalSystemPrompt(custom);
        cfg.SetUserGgufSystemPrompt(custom);
        TEST_CHECK(cfg.ToJsonString().find("profile prompt") != std::string::npos &&
                       cfg.ToJsonString().find("scope prompt") != std::string::npos,
                   "SP1-02: the reset fixture starts with every prompt scope touched");
        std::vector<OpenAiProfile> reset_profiles = cfg.openai_profiles;
        for (auto& entry : reset_profiles) {
            entry.prompt = SystemPromptScopeState{};
        }
        cfg.SetOpenAiProfiles(std::move(reset_profiles));
        cfg.SetCommonSystemPrompt(SystemPromptScopeState{});
        cfg.SetOpenAiSystemPrompt(SystemPromptScopeState{});
        cfg.SetLocalSystemPrompt(SystemPromptScopeState{});
        cfg.SetUserGgufSystemPrompt(SystemPromptScopeState{});
        TEST_CHECK(cfg.openai_profiles.size() == 1 &&
                       cfg.openai_profiles[0].prompt.mode == SystemPromptMode::Inherit &&
                       cfg.openai_profiles[0].prompt.text.empty() &&
                       cfg.common_system_prompt.mode == SystemPromptMode::Inherit &&
                       cfg.openai_prompt.mode == SystemPromptMode::Inherit &&
                       cfg.local_prompt.mode == SystemPromptMode::Inherit &&
                       cfg.user_gguf_prompt.mode == SystemPromptMode::Inherit,
                   "SP1-02: the locked reset verbs clear all five prompt scopes");
        AppConfig round_trip;
        TEST_CHECK(round_trip.FromJsonString(cfg.ToJsonString()) &&
                       round_trip.openai_profiles.size() == 1 &&
                       round_trip.openai_profiles[0].prompt.mode ==
                           SystemPromptMode::Inherit &&
                       round_trip.common_system_prompt.mode == SystemPromptMode::Inherit &&
                       round_trip.openai_prompt.mode == SystemPromptMode::Inherit &&
                       round_trip.local_prompt.mode == SystemPromptMode::Inherit &&
                       round_trip.user_gguf_prompt.mode == SystemPromptMode::Inherit &&
                       round_trip.ToJsonString().find("\"system_prompt\"") == std::string::npos,
                   "SP1-02: all five reset scopes stay Inherit after save/load");
    }

    // ---- (6) precedence chains -------------------------------------------
    {
        SystemPromptScopeState custom_a;
        custom_a.mode = SystemPromptMode::Custom;
        custom_a.text = "A";
        SystemPromptScopeState custom_b;
        custom_b.mode = SystemPromptMode::Custom;
        custom_b.text = "B";
        SystemPromptScopeState empty_scope;
        empty_scope.mode = SystemPromptMode::Empty;
        SystemPromptScopeState builtin_scope;
        builtin_scope.mode = SystemPromptMode::Builtin;

        const SystemPromptScopeState r1 =
            ResolveOpenAiSystemPrompt(custom_a, custom_b, custom_b);
        TEST_CHECK(r1.mode == SystemPromptMode::Custom && r1.text == "A",
                   "SP-1: OpenAI chain — the active profile wins over global+common");
        const SystemPromptScopeState r2 =
            ResolveOpenAiSystemPrompt(SystemPromptScopeState{}, custom_a, custom_b);
        TEST_CHECK(r2.mode == SystemPromptMode::Custom && r2.text == "A",
                   "SP-1: OpenAI chain — the global pair beats the common pair");
        const SystemPromptScopeState r3 =
            ResolveOpenAiSystemPrompt(SystemPromptScopeState{}, SystemPromptScopeState{},
                                      custom_a);
        TEST_CHECK(r3.mode == SystemPromptMode::Custom && r3.text == "A",
                   "SP-1: OpenAI chain — the common pair is the last explicit scope");
        const SystemPromptScopeState r4 = ResolveOpenAiSystemPrompt(
            SystemPromptScopeState{}, SystemPromptScopeState{}, SystemPromptScopeState{});
        TEST_CHECK(r4.mode == SystemPromptMode::Inherit,
                   "SP-1: OpenAI chain — all-inherit resolves to Inherit (built-in), never a guess");
        // An explicit Empty beats every inherited scope: "send nothing" is a
        // deliberate user state, not the absence of one.
        const SystemPromptScopeState r5 =
            ResolveOpenAiSystemPrompt(empty_scope, custom_a, custom_b);
        TEST_CHECK(r5.mode == SystemPromptMode::Empty,
                   "SP-1: OpenAI chain — intentional empty beats inherited custom");
        const SystemPromptScopeState r6 =
            ResolveOpenAiSystemPrompt(builtin_scope, custom_a, custom_b);
        TEST_CHECK(r6.mode == SystemPromptMode::Builtin,
                   "SP-1: OpenAI chain — explicit built-in beats inherited custom");

        const SystemPromptScopeState l1 = ResolveLocalSystemPrompt(custom_a, custom_b);
        TEST_CHECK(l1.mode == SystemPromptMode::Custom && l1.text == "A",
                   "SP-1: local chain — the route scope wins over common");
        const SystemPromptScopeState l2 =
            ResolveLocalSystemPrompt(SystemPromptScopeState{}, custom_b);
        TEST_CHECK(l2.mode == SystemPromptMode::Custom && l2.text == "B",
                   "SP-1: local chain — common fills an inherit route scope");
        const SystemPromptScopeState l3 =
            ResolveLocalSystemPrompt(SystemPromptScopeState{}, SystemPromptScopeState{});
        TEST_CHECK(l3.mode == SystemPromptMode::Inherit,
                   "SP-1: local chain — all-inherit means no system message (built-in)");
        const SystemPromptScopeState l4 = ResolveLocalSystemPrompt(empty_scope, custom_b);
        TEST_CHECK(l4.mode == SystemPromptMode::Empty,
                   "SP-1: user_gguf/local — intentional empty beats common custom");
    }

    // ---- (7) locked verbs apply the same cap the load choke applies -------
    {
        AppConfig cfg;
        SystemPromptScopeState over;
        over.mode = SystemPromptMode::Custom;
        over.text = std::string(kMaxSystemPromptConfigBytes + 7, 'x');
        cfg.SetUserGgufSystemPrompt(over);
        TEST_CHECK(cfg.user_gguf_prompt.text.size() == kMaxSystemPromptConfigBytes &&
                       cfg.user_gguf_prompt.mode == SystemPromptMode::Custom,
                   "SP-1: SetUserGgufSystemPrompt caps at 16 KiB like the load choke");
        // verb-written value survives the save/load cycle unchanged
        const std::string emitted = cfg.ToJsonString();
        AppConfig cfg2;
        TEST_CHECK(cfg2.FromJsonString(emitted) &&
                       cfg2.user_gguf_prompt.text == cfg.user_gguf_prompt.text &&
                       cfg2.user_gguf_prompt.mode == SystemPromptMode::Custom,
                   "SP-1: a verb-written value round-trips unchanged");
        // Empty via the verb emits BOTH keys and re-reads as Empty (not Inherit)
        AppConfig cfg3;
        SystemPromptScopeState empty_state;
        empty_state.mode = SystemPromptMode::Empty;
        cfg3.SetOpenAiSystemPrompt(empty_state);
        const std::string emitted3 = cfg3.ToJsonString();
        TEST_CHECK(emitted3.find("\"system_prompt\": \"\"") != std::string::npos &&
                       emitted3.find("\"system_prompt_override\": \"custom\"") !=
                           std::string::npos,
                   "SP-1: verb-set Empty emits custom+\"\" (the empty/inherit wire split)");
        AppConfig cfg4;
        TEST_CHECK(cfg4.FromJsonString(emitted3) &&
                       cfg4.openai_prompt.mode == SystemPromptMode::Empty,
                   "SP-1: the verb-set Empty scope re-reads as Empty, distinct from Inherit");
    }

    // ---- (8) profile lifecycle: save / select / delete / migration --------
    {
        OpenAiProfile first;
        first.name = "first";
        first.cfg.base_url = "https://one.example";
        first.cfg.model = "m1";
        first.prompt.mode = SystemPromptMode::Custom;
        first.prompt.text = "first prompt";
        OpenAiProfile second;
        second.name = "second";
        second.cfg.base_url = "https://two.example";
        second.cfg.model = "m2";
        second.prompt.mode = SystemPromptMode::Builtin;
        OpenAiProfile third;
        third.name = "third";
        third.cfg.base_url = "https://three.example";
        third.cfg.model = "m3";

        AppConfig cfg;
        cfg.SetOpenAiProfiles({first, second, third});
        const std::string emitted = cfg.ToJsonString();
        TEST_CHECK(emitted.find("\"first prompt\"") != std::string::npos &&
                       emitted.find("\"system_prompt_override\": \"builtin\"") !=
                           std::string::npos,
                   "SP-1: the library emission carries touched entry scopes");

        AppConfig loaded;
        TEST_CHECK(loaded.FromJsonString(emitted) && loaded.openai_profiles.size() == 3 &&
                       loaded.openai_profiles[0].prompt.mode == SystemPromptMode::Custom &&
                       loaded.openai_profiles[0].prompt.text == "first prompt" &&
                       loaded.openai_profiles[1].prompt.mode == SystemPromptMode::Builtin &&
                       loaded.openai_profiles[2].prompt.mode == SystemPromptMode::Inherit,
                   "SP-1: save/load round trip keeps every entry's scope (incl. inherit)");

        // select: the wholesale entry copy carries the pair into the active block
        const OpenAiProfile selected = loaded.openai_profiles[0];
        TEST_CHECK(selected.prompt.text == "first prompt",
                   "SP-1: selecting a profile carries its pair (wholesale copy)");

        // delete: removing an entry keeps the others' scopes
        std::vector<OpenAiProfile> remaining = loaded.openai_profiles;
        remaining.erase(remaining.begin());  // delete "first"
        loaded.SetOpenAiProfiles(remaining);
        AppConfig reloaded;
        TEST_CHECK(reloaded.FromJsonString(loaded.ToJsonString()) &&
                       reloaded.openai_profiles.size() == 2 &&
                       reloaded.openai_profiles[0].prompt.mode == SystemPromptMode::Builtin,
                   "SP-1: deleting a profile leaves the survivors' scopes intact");

        // pre-SP-1 entry shape: no pair keys in, none out
        const std::string legacy_entry =
            "{\n"
            "  \"openai_profiles\": [\n"
            "    {\n"
            "      \"name\": \"legacy\",\n"
            "      \"base_url\": \"https://old.example\",\n"
            "      \"model\": \"old\",\n"
            "      \"reasoning_effort\": \"\",\n"
            "      \"api_key_dpapi\": \"\",\n"
            "      \"api_key_sha256\": \"\",\n"
            "      \"http_consent_given\": false,\n"
            "      \"send_temperature\": false,\n"
            "      \"temperature\": 0.2\n"
            "    }\n"
            "  ]\n"
            "}\n";
        AppConfig legacy;
        TEST_CHECK(legacy.FromJsonString(legacy_entry) &&
                       legacy.openai_profiles.size() == 1 &&
                       legacy.openai_profiles[0].prompt.mode == SystemPromptMode::Inherit &&
                       !legacy.openai_profiles[0].prompt.touched,
                   "SP-1: a pre-SP-1 entry loads with an untouched (Inherit) scope");
        TEST_CHECK(legacy.ToJsonString().find("\"system_prompt\"") == std::string::npos,
                   "SP-1: a pre-SP-1 entry re-emits on its historical shape");

        // migration: an absent library + a configured openai block synthesizes
        // ONE profile that inherits the block's system-prompt scope
        const std::string migrating =
            "{\n"
            "  \"openai\": {\n"
            "    \"base_url\": \"https://api.openai.com\",\n"
            "    \"model\": \"gpt-4o-mini\",\n"
            "    \"reasoning_effort\": \"\",\n"
            "    \"api_key_dpapi\": \"\",\n"
            "    \"api_key_sha256\": \"\",\n"
            "    \"http_consent_given\": false,\n"
            "    \"http_consent_origin\": \"\",\n"
            "    \"system_prompt\": \"global body\",\n"
            "    \"system_prompt_override\": \"custom\",\n"
            "    \"send_temperature\": false,\n"
            "    \"temperature\": 0.2\n"
            "  }\n"
            "}\n";
        AppConfig migrated;
        TEST_CHECK(migrated.FromJsonString(migrating) &&
                       migrated.openai_profiles.size() == 1 &&
                       migrated.openai_profiles[0].prompt.mode == SystemPromptMode::Custom &&
                       migrated.openai_profiles[0].prompt.text == "global body",
                   "SP-1: migration synthesis carries the openai pair into the profile");
        // ...and a PRESENT library suppresses the synthesis (the B-U1 rule).
        AppConfig no_synth;
        TEST_CHECK(no_synth.FromJsonString(legacy_entry) &&
                       no_synth.openai_profiles.size() == 1 &&
                       no_synth.openai_profiles[0].name == "legacy",
                   "SP-1: a present openai_profiles key suppresses the migration");
    }

    // ---- (8b) SP1-04/08 example defaults and KO/EN disclosure ------------
    {
        std::string example;
        TEST_CHECK(ReadRepoSrc(L"config.example.json", example),
                   "SP1-04: config.example.json is readable");
        TEST_CHECK(example.find("\"_user_model_id_doc\"") != std::string::npos,
                   "SP1-04: the accidentally dropped user_model_id documentation key is restored");
        TEST_CHECK(example.find("\"system_prompt\"") == std::string::npos &&
                       example.find("\"system_prompt_override\"") == std::string::npos,
                   "SP1-04: example defaults omit all empty prompt pairs");
        TEST_CHECK(example.find("with every request") != std::string::npos,
                   "SP1-08: example disclosure says each request sends the prompt");
        const UiLocale saved_locale = I18n::GetCurrentLocale();
        I18n::SetLocale(UiLocale::English);
        const std::wstring en = I18n::Get(StringId::SystemPromptPlaintextWarning);
        I18n::SetLocale(UiLocale::Korean);
        const std::wstring ko = I18n::Get(StringId::SystemPromptPlaintextWarning);
        TEST_CHECK(en.find(L"with every request") != std::wstring::npos &&
                       en.find(L"selected engine/provider") != std::wstring::npos,
                   "SP1-08: English warning discloses per-request transmission");
        TEST_CHECK(ko.find(L"요청마다") != std::wstring::npos &&
                       ko.find(L"선택한 엔진") != std::wstring::npos,
                   "SP1-08: Korean warning discloses per-request transmission");
        int matching_locales = 0;
        for (const auto& entry : GetSupportedUiLocales()) {
            if (entry.locale == UiLocale::Korean || entry.locale == UiLocale::English) continue;
            I18n::SetLocale(entry.locale);
            if (I18n::Get(StringId::SystemPromptPlaintextWarning) == en) ++matching_locales;
        }
        I18n::SetLocale(saved_locale);
        TEST_CHECK(matching_locales == 87,
                   "SP1-08: the 87 English-draft locale tables inherit the updated warning");
    }

    // ---- (9) placeholder rendering ----------------------------------------
    {
        TEST_CHECK(RenderSystemPromptPlaceholders("Translate {source} into {target}.",
                                                  "ko", "en") ==
                       "Translate Korean into English.",
                   "SP-1: {source}/{target} render through the registry name ladder");
        TEST_CHECK(RenderSystemPromptPlaceholders("{target} only", "KO", "JA") ==
                       "Japanese only",
                   "SP-1: canonical codes resolve the same as lowercase ones");
        TEST_CHECK(RenderSystemPromptPlaceholders("{source}->{target}", "Korean",
                                                  "Vietnamese") == "Korean->Vietnamese",
                   "SP-1: English names resolve too");
        TEST_CHECK(RenderSystemPromptPlaceholders("{source}", "auto", "en") ==
                       "Auto Detect",
                   "SP-1: AUTO renders as the registry AUTO name (BuildOpenAiSystemPrompt ladder)");
        // Ladder verbatim from BuildOpenAiSystemPrompt: an unresolvable token
        // normalizes to AUTO, and the AUTO registry row resolves — so junk
        // renders "Auto Detect" exactly like the built-in prompt's names do
        // (the two can never disagree; that is the design's invariant).
        TEST_CHECK(RenderSystemPromptPlaceholders("{source}", "Klingon", "en") ==
                       "Auto Detect",
                   "SP-1: unresolvable tokens follow the name_of ladder (AUTO row), byte-identical to the built-in prompt");
        TEST_CHECK(RenderSystemPromptPlaceholders("no placeholders here", "ko", "en") ==
                       "no placeholders here",
                   "SP-1: text without placeholders passes through verbatim");
        TEST_CHECK(RenderSystemPromptPlaceholders("{target} and {target}", "ko",
                                                   "ZH-CN") == "Chinese Simplified and Chinese Simplified",
                   "SP-1: replace-all, CJK registry names included");
        TEST_CHECK(RenderSystemPromptPlaceholders("{sources} {targeted}", "ko", "en") ==
                       "{sources} {targeted}",
                   "SP-1: near-miss tokens are left untouched");
    }

    // ---- Empty vs Inherit distinction pin (the four-state grammar) --------
    {
        // Empty round trip: both keys persist and re-read as Empty.
        AppConfig cfg;
        SystemPromptScopeState empty_scope;
        empty_scope.mode = SystemPromptMode::Empty;
        cfg.SetLocalSystemPrompt(empty_scope);
        AppConfig cfg2;
        TEST_CHECK(cfg2.FromJsonString(cfg.ToJsonString()) &&
                       cfg2.local_prompt.mode == SystemPromptMode::Empty &&
                       cfg2.local_prompt.touched,
                   "SP-1: Empty survives the round trip as Empty (touched, not Inherit)");
        // Inherit round trip: no keys, re-read as Inherit+untouched.
        AppConfig cfg3;
        TEST_CHECK(cfg3.FromJsonString(cfg3.ToJsonString()) &&
                       cfg3.local_prompt.mode == SystemPromptMode::Inherit &&
                       !cfg3.local_prompt.touched,
                   "SP-1: Inherit survives the round trip as Inherit (untouched)");
    }

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] SP-1 system prompt config core tests completed."
                  << std::endl;
    } else {
        std::cout << "[FAIL] SP-1 system prompt config core tests: "
                  << (g_failed_count - failures_before) << " check(s) failed."
                  << std::endl;
    }
}

} // namespace system_prompt_tests
