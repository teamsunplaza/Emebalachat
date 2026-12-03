// ---------------------------------------------------------------------------
// OpenAI user system prompt suite.
// Included directly by tests/run_tests.cpp after the harness macros exist.
// Covers:
//   (a) BuildOpenAiSystemPrompt with a user template: a blank template keeps
//       the built-in prompt, "{source}" / "{target}" are replaced with the
//       English language names, an AUTO source reads "the detected language",
//       and every other byte of the template is kept verbatim;
//   (b) config persistence: the "system_prompt" key in the openai block and
//       in every openai_profiles entry round-trips (line breaks and quotes
//       included), the one-shot profile migration inherits it, and the load
//       path caps an oversized value;
//   (c) the request path reads the template from the request config.
// ---------------------------------------------------------------------------

void TestOpenAiSystemPrompt() {
    std::cout << "[RUN] Testing OpenAI user system prompt..." << std::endl;
    const int failures_before = g_failed_count;

    // ---- (a) template expansion --------------------------------------------
    {
        TEST_CHECK(BuildOpenAiSystemPrompt("KO", "EN", "") ==
                           BuildOpenAiSystemPrompt("KO", "EN") &&
                       BuildOpenAiSystemPrompt("", "EN", " \r\n\t ") ==
                           BuildOpenAiSystemPrompt("", "EN"),
                   "system prompt: an empty or whitespace-only template keeps the "
                   "built-in prompt");

        TEST_CHECK(BuildOpenAiSystemPrompt("KO", "EN",
                                           "Translate {source} into {target}. Reply in {target} only.") ==
                       "Translate Korean into English. Reply in English only.",
                   "system prompt: {source} and {target} become the English language "
                   "names, every occurrence");

        TEST_CHECK(BuildOpenAiSystemPrompt("", "JA", "From {source} to {target}.") ==
                           "From the detected language to Japanese." &&
                       BuildOpenAiSystemPrompt("AUTO", "JA", "From {source} to {target}.") ==
                           "From the detected language to Japanese.",
                   "system prompt: an AUTO/empty source reads \"the detected language\"");

        const std::string verbatim =
            "Keep {src}, {Target}, {source and braces {} as typed.\nLine 2: \"quoted\" \xEA\xB0\x80";
        TEST_CHECK(BuildOpenAiSystemPrompt("KO", "EN", verbatim) == verbatim,
                   "system prompt: text other than the two exact placeholders is sent "
                   "verbatim (line breaks, quotes and UTF-8 included)");
    }

    // ---- (b) config persistence --------------------------------------------
    {
        AppConfig fresh;
        TEST_CHECK(fresh.openai.system_prompt.empty() &&
                       fresh.ToJsonString().find("\"system_prompt\": \"\"") != std::string::npos,
                   "system prompt: the default is empty and the key is always written");

        AppConfig cfg;
        cfg.openai.base_url = "https://api.openai.com";
        cfg.openai.model = "gpt-4o-mini";
        cfg.openai.system_prompt = "Translate {source} to {target}.\nKeep \"tone\" \\ style.";
        OpenAiProfile profile;
        profile.name = "work";
        profile.cfg.base_url = "https://example.com/v1";
        profile.cfg.model = "m";
        profile.cfg.system_prompt = "Profile prompt for {target}";
        cfg.openai_profiles.push_back(profile);

        AppConfig reloaded;
        TEST_CHECK(reloaded.FromJsonString(cfg.ToJsonString()),
                   "system prompt: a config carrying templates parses back");
        TEST_CHECK(reloaded.openai.system_prompt == cfg.openai.system_prompt,
                   "system prompt: the active block's template round-trips byte-exact");
        TEST_CHECK(reloaded.openai_profiles.size() == 1 &&
                       reloaded.openai_profiles[0].cfg.system_prompt ==
                           "Profile prompt for {target}",
                   "system prompt: each profile entry keeps its own template");
        TEST_CHECK(reloaded.ToJsonString() == cfg.ToJsonString(),
                   "system prompt: the emission is idempotent (second save byte-identical)");

        AppConfig migrated;
        TEST_CHECK(migrated.FromJsonString(
                       "{\"openai\": {\"base_url\": \"https://api.openai.com\", "
                       "\"model\": \"gpt-4o-mini\", \"system_prompt\": \"Legacy {target}\"}}") &&
                       migrated.openai.system_prompt == "Legacy {target}" &&
                       migrated.openai_profiles.size() == 1 &&
                       migrated.openai_profiles[0].cfg.system_prompt == "Legacy {target}",
                   "system prompt: the one-shot profile migration inherits the active "
                   "block's template");

        const std::string oversized(20000, 'a');
        AppConfig capped;
        TEST_CHECK(capped.FromJsonString("{\"openai\": {\"system_prompt\": \"" + oversized +
                                         "\"}}") &&
                       capped.openai.system_prompt.size() == 16384,
                   "system prompt: the load path caps the template at 16 KiB");
    }

    // ---- (c) the request path reads the request config's template ----------
    {
        std::string client_src;
        TEST_CHECK(ReadRepoSrc(L"src\\openai_compatible_client.cpp", client_src),
                   "system prompt: src\\openai_compatible_client.cpp is readable");
        if (!client_src.empty()) {
            TEST_CHECK(client_src.find("BuildOpenAiSystemPrompt(source_lang, target_lang, "
                                       "cfg.system_prompt);") != std::string::npos,
                       "system prompt: ChatCompletion builds the system message from "
                       "cfg.system_prompt");
        }
        std::string dlg_src;
        TEST_CHECK(ReadRepoSrc(L"src\\ui\\openai_settings_window.cpp", dlg_src),
                   "system prompt: src\\ui\\openai_settings_window.cpp is readable");
        if (!dlg_src.empty()) {
            TEST_CHECK(dlg_src.find("out.system_prompt = ReadSystemPromptText(dlg);") !=
                               std::string::npos &&
                           dlg_src.find("candidate.system_prompt = ReadSystemPromptText(dlg);") !=
                               std::string::npos &&
                           dlg_src.find("SetSystemPromptText(dlg, profile.cfg.system_prompt);") !=
                               std::string::npos &&
                           dlg_src.find("cfg.system_prompt.clear();") != std::string::npos,
                       "system prompt: OK, profile save, profile activation and "
                       "settings delete all carry the template");
        }
    }

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] OpenAI user system prompt completed." << std::endl;
    } else {
        std::cout << "[FAIL] OpenAI user system prompt: "
                  << (g_failed_count - failures_before) << " check(s) failed." << std::endl;
    }
}
