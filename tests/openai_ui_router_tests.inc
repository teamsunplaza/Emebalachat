// ---------------------------------------------------------------------------
// 261128_0001 (T14 openai-ui-router): the OpenAI temperature router suite.
// Included directly by tests/run_tests.cpp after the harness macros exist.
// Proves the three stated T14 properties:
//   (1) ENABLED vs DEFAULT request semantics — a fresh OpenAiConfig carries
//       send_temperature=false / temperature=0.2, and the exact argument
//       shape ChatCompletion now passes into the additive 8-arg BuildChatBody
//       reproduces the shipped legacy body byte-for-byte when disabled and
//       emits exactly ,"temperature":<clamped n> when enabled; top_p / top_k
//       / repetition_penalty never appear on any path;
//   (2) ROUTER SNAPSHOT wiring — source pins over engine.cpp (the R1-11
//       whole-struct snapshot + the ChatCompletion call + the shape-only
//       045d DIAG) and over the client call site (cfg pair -> BuildChatBody),
//       plus the dialog's template/IDOK/save/refill/init wiring;
//   (3) PROFILE ROUNDTRIP / REFILL — the pure TemperatureForm* bridges:
//       profile <-> form and config <-> form roundtrip with the [0,2] clamp
//       (the same ClampOpenAiClientTemperature choke BuildChatBody uses on
//       the emit side), plus the edit parse/format helpers.
// All fixtures are in-memory strings — no disk, no network, no WinHTTP, no
// windows (AGENTS.md §10).
// ---------------------------------------------------------------------------

void TestOpenAiUiRouter() {
    std::cout << "[RUN] Testing 261128_0001 openai-ui-router (T14)..."
              << std::endl;
    const int failures_before = g_failed_count;
    const auto approx = [](float a, float b) { return std::fabs(a - b) < 1e-6f; };

    // ---- (1) defaults + enabled vs default request semantics ---------------
    {
        OpenAiConfig cfg;
        TEST_CHECK(!cfg.send_temperature,
                   "T14: a fresh OpenAiConfig defaults to send_temperature=false "
                   "(opt-in OFF, shipped request unchanged)");
        TEST_CHECK(approx(cfg.temperature, 0.2f),
                   "T14: a fresh OpenAiConfig defaults to temperature=0.2");

        // The EXACT argument shape the ChatCompletion call site now passes.
        const std::string kLegacyBody =
            "{\"model\":\"test-model\",\"messages\":[{\"role\":\"system\",\"content\":\"sys\"},"
            "{\"role\":\"user\",\"content\":\"hello\"}]}";

        // Default (disabled): byte-identical to the pre-261128_0001 body.
        const std::string body_default =
            BuildChatBody("test-model", "sys", "hello", "", false, false,
                          cfg.send_temperature, cfg.temperature);
        TEST_CHECK(body_default == kLegacyBody,
                   "T14: default cfg through the cfg-arg path reproduces the "
                   "shipped body byte-for-byte (no temperature key)");
        TEST_CHECK(body_default.find("temperature") == std::string::npos &&
                       body_default.find("top_p") == std::string::npos &&
                       body_default.find("top_k") == std::string::npos &&
                       body_default.find("repetition_penalty") == std::string::npos,
                   "T14: the disabled body carries no temperature/top_p/top_k/"
                   "repetition_penalty");

        // Enabled: exactly one clamped temperature key, still no top_p/top_k.
        OpenAiConfig on = cfg;
        on.send_temperature = true;
        on.temperature = 0.7f;
        const std::string body_on =
            BuildChatBody("test-model", "sys", "hello", "", false, false,
                          on.send_temperature, on.temperature);
        TEST_CHECK(body_on.find(",\"temperature\":0.7}") != std::string::npos,
                   "T14: enabled cfg serializes ,\"temperature\":0.7} through "
                   "the same BuildChatBody path ChatCompletion uses");
        TEST_CHECK(body_on.find("top_p") == std::string::npos &&
                       body_on.find("top_k") == std::string::npos &&
                       body_on.find("repetition_penalty") == std::string::npos,
                   "T14: the enabled body still never serializes top_p/top_k/"
                   "repetition_penalty");
        TEST_CHECK(body_on.find("\"messages\"") < body_on.find("temperature"),
                   "T14: the temperature key stays after the messages array "
                   "(the T16 emission point)");

        // Out-of-range values clamp on the emit side (T16 choke).
        on.temperature = 99.0f;
        const std::string body_clamped =
            BuildChatBody("test-model", "sys", "hello", "", false, false,
                          on.send_temperature, on.temperature);
        TEST_CHECK(body_clamped.find(",\"temperature\":2}") != std::string::npos,
                   "T14: an out-of-range value clamps to the 2 boundary");
    }

    // ---- (2) router snapshot + call-site source pins -----------------------
    {
        std::string client_src;
        TEST_CHECK(ReadRepoSrc(L"src\\openai_compatible_client.cpp", client_src),
                   "T14: src\\openai_compatible_client.cpp is readable");
        if (!client_src.empty()) {
            // 261128_0001 fix-r1-remaining pin update (R1-07 intended
            // behavior, reasoning guard): the call site passes the
            // guard-clamped local (reasoning-name guard + the one-shot 400
            // retry flag), never the raw cfg pair — the old literal pin froze
            // the pre-R1-07 call shape.
            TEST_CHECK(client_src.find("send_temp, cfg.temperature);") !=
                           std::string::npos,
                       "T14: ChatCompletion passes the guard-clamped local into the "
                       "additive 8-arg BuildChatBody (the T16 handoff)");
            TEST_CHECK(client_src.find("cfg.send_temperature, cfg.temperature);") ==
                           std::string::npos,
                       "T14: the raw cfg pair is gone from the call site (no unguarded emission)");
            TEST_CHECK(client_src.find("!IsReasoningModelName(cfg.model)") !=
                           std::string::npos,
                       "T14: the clamp suppresses the temperature for known reasoning-model "
                       "names (R1-07)");
        }
        std::string engine_src;
        TEST_CHECK(ReadRepoSrc(L"src\\engine.cpp", engine_src),
                   "T14: src\\engine.cpp is readable");
        if (!engine_src.empty()) {
            TEST_CHECK(engine_src.find("openai_cfg = openai_config_;") !=
                           std::string::npos,
                       "T14: the R1-11 snapshot copies OpenAiConfig whole, so "
                       "the pair rides it to the ChatCompletion call");
            TEST_CHECK(engine_src.find("OpenAiCompatibleClient::ChatCompletion(") !=
                           std::string::npos,
                       "T14: the OpenAI leg calls ChatCompletion with the "
                       "snapshotted cfg");
            TEST_CHECK(engine_src.find(
                           "ENGINE/Translate/045d: openai temperature send=%d") !=
                           std::string::npos,
                       "T14: the openai leg logs the shape-only temperature "
                       "send flag (flag only, never content)");
        }
        std::string dlg_src;
        TEST_CHECK(ReadRepoSrc(L"src\\ui\\openai_settings_window.cpp", dlg_src),
                   "T14: src\\ui\\openai_settings_window.cpp is readable");
        if (!dlg_src.empty()) {
            TEST_CHECK(dlg_src.find(
                           "tb.AddItem(COMBO_LIST, 130, 148, 160, 64, IDC_TEMP_MODE, "
                           "COMBO_CLS, L\"\");") != std::string::npos,
                       "T14: the template carries the Auto/Custom mode combo");
            TEST_CHECK(dlg_src.find(
                           "tb.Begin(title, 492, kOpenAiDesignHeightDlu, /*itemCount=*/37);") !=
                           std::string::npos,
                       "T14/W8: the shell is 492 wide with 37 items (the section map "
                       "grew for the explain rows)");
            TEST_CHECK(dlg_src.find("ApplyTemperatureFormToConfig(out, ReadTemperatureForm(dlg));") !=
                           std::string::npos,
                       "T14: IDOK writes the form pair into the returned cfg");
            TEST_CHECK(dlg_src.find("ApplyTemperatureFormToProfile(updated_library[saved_index],") !=
                           std::string::npos,
                       "T14: [저장] writes the form pair into the staged profile");
            TEST_CHECK(dlg_src.find("SyncTemperatureControls(dlg, TemperatureFormFromProfile(profile));") !=
                           std::string::npos,
                       "T14: activation refill carries the profile pair into "
                       "the form");
            TEST_CHECK(dlg_src.find("SyncTemperatureControls(dlg, TemperatureFormFromConfig(*st->cfg));") !=
                           std::string::npos,
                       "T14: WM_INITDIALOG seeds the row from the active cfg");
        }
    }

    // ---- (3) profile/config roundtrip + parse/format -----------------------
    {
        // profile -> form -> profile roundtrip (the activation-refill seam).
        OpenAiProfile profile;
        profile.send_temperature = true;
        profile.temperature = 1.4f;
        const OpenAiTemperatureForm form = TemperatureFormFromProfile(profile);
        TEST_CHECK(form.send && approx(form.value, 1.4f),
                   "T14: TemperatureFormFromProfile carries the pair");
        OpenAiProfile back;
        ApplyTemperatureFormToProfile(back, form);
        TEST_CHECK(back.send_temperature && approx(back.temperature, 1.4f),
                   "T14: ApplyTemperatureFormToProfile roundtrips the pair");

        // The apply clamps with the shared choke (a stored 5 becomes 2).
        ApplyTemperatureFormToProfile(back, OpenAiTemperatureForm{true, 5.0f});
        TEST_CHECK(approx(back.temperature, 2.0f),
                   "T14: ApplyTemperatureFormToProfile clamps into [0,2]");
        ApplyTemperatureFormToProfile(back, OpenAiTemperatureForm{false, -1.0f});
        TEST_CHECK(!back.send_temperature && approx(back.temperature, 0.0f),
                   "T14: a negative value clamps to the 0 floor");

        // config <-> form (the WM_INITDIALOG / IDOK seam).
        OpenAiConfig cfg;
        cfg.send_temperature = true;
        cfg.temperature = 1.1f;
        const OpenAiTemperatureForm from_cfg = TemperatureFormFromConfig(cfg);
        TEST_CHECK(from_cfg.send && approx(from_cfg.value, 1.1f),
                   "T14: TemperatureFormFromConfig carries the pair");
        OpenAiConfig out;
        ApplyTemperatureFormToConfig(out, from_cfg);
        TEST_CHECK(out.send_temperature && approx(out.temperature, 1.1f),
                   "T14: ApplyTemperatureFormToConfig roundtrips the pair");

        // Edit parse/format: junk -> the 0.2 default, range clamps, and the
        // formatted text parses back to the same value.
        TEST_CHECK(approx(ParseOpenAiTemperatureField(L"1.5"), 1.5f),
                   "T14: the edit parses a plain decimal");
        TEST_CHECK(approx(ParseOpenAiTemperatureField(L"9"), 2.0f),
                   "T14: the edit clamps above the 2 boundary");
        TEST_CHECK(approx(ParseOpenAiTemperatureField(L"-3"), 0.0f),
                   "T14: the edit clamps below the 0 floor");
        TEST_CHECK(approx(ParseOpenAiTemperatureField(L""), 0.2f) &&
                       approx(ParseOpenAiTemperatureField(L"junk"), 0.2f),
                   "T14: empty/junk edit text falls back to the 0.2 default");
        const std::wstring formatted = FormatOpenAiTemperatureField(0.7f);
        TEST_CHECK(!formatted.empty() &&
                       approx(ParseOpenAiTemperatureField(formatted), 0.7f),
                   "T14: FormatOpenAiTemperatureField roundtrips through the "
                   "parser");
    }

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] 261128_0001 openai-ui-router (T14) completed."
                  << std::endl;
    } else {
        std::cout << "[FAIL] 261128_0001 openai-ui-router (T14): "
                  << (g_failed_count - failures_before) << " check(s) failed."
                  << std::endl;
    }
}
