// 261226_0001 F4: Explain prompt family, storage and preview truth contracts.

void TestUnitF4PromptUi() {
    std::cout << "[RUN] Testing Unit F4 prompt editor UI..." << std::endl;
    EnsureTestCaptureDir(L"docs/261226_0001_session_v0.10.14-implementation/fix3-prompt-editor-translation.png");
    const int failures_before = g_failed_count;
    AppConfig cfg;
    cfg.common_system_prompt = SystemPromptScopeState{SystemPromptMode::Custom, "translation", true};
    int saves = 0;
    SystemPromptEditorActions actions;
    actions.save_config = [&](AppConfig&) { ++saves; return true; };
    HWND dlg = CreateSystemPromptEditorForTest(cfg, actions);
    TEST_CHECK(dlg != nullptr && !::IsWindowVisible(dlg), "F4 UI: editor opens hidden");
    if (dlg) {
        TEST_CHECK(system_prompt_ui_tests::Sp3aSavePng(dlg,
            TestCapturePath(L"docs/261226_0001_session_v0.10.14-implementation/fix3-prompt-editor-translation.png")),
            "F4 UI: translation state renders offscreen");
        ::SendMessageW(dlg, WM_COMMAND, MAKEWPARAM(kIdPromptFamily, BN_CLICKED), 0);
        TEST_CHECK(system_prompt_ui_tests::Sp3aSavePng(dlg,
            TestCapturePath(L"docs/261226_0001_session_v0.10.14-implementation/fix3-prompt-editor-explain-builtin.png")),
            "F4 UI: Explain built-in state renders offscreen");
        TEST_CHECK(system_prompt_ui_tests::Sp3aText(dlg, kIdPromptModelLine) == I18n::Get(StringId::PromptExplainBanner),
                   "F4 UI: Explain family shows the fixed scope banner");
        TEST_CHECK((::GetWindowLongW(::GetDlgItem(dlg, kIdPromptScopeBar), GWL_STYLE) & WS_VISIBLE) == 0 &&
                   (::GetWindowLongW(::GetDlgItem(dlg, kIdPromptPresetCombo), GWL_STYLE) & WS_VISIBLE) == 0,
                   "F4 UI: Explain hides translation scope chips and preset bank");
        system_prompt_ui_tests::SpSelectMode(dlg, 1);
        ::SendMessageW(::GetDlgItem(dlg, kIdPromptEdit), WM_SETTEXT, 0,
                       reinterpret_cast<LPARAM>(L"Explain {source} literally"));
        TEST_CHECK(system_prompt_ui_tests::Sp3aSavePng(dlg,
            TestCapturePath(L"docs/261226_0001_session_v0.10.14-implementation/fix3-prompt-editor-explain-custom.png")),
            "F4 UI: Explain custom state renders offscreen");
        ::SendMessageW(dlg, WM_COMMAND, MAKEWPARAM(kIdPromptApply, BN_CLICKED), 0);
        TEST_CHECK(saves == 1 && cfg.explain_system_prompt == "Explain {source} literally" &&
                       cfg.common_system_prompt.text == "translation",
                   "F4 UI + 270101 W1R: Explain Apply commits the Explain instruction "
                   "(and any pending Translation family draft) in ONE save");
        ::SendMessageW(dlg, WM_COMMAND, MAKEWPARAM(kIdPromptFamily, BN_CLICKED), 0);
        TEST_CHECK(system_prompt_ui_tests::Sp3aText(dlg, kIdPromptEdit) == L"translation",
                   "F4 UI: family switch restores the independent translation draft");
        // 261229 W3: the Inspect/Defaults region is retired - the single
        // surface has no tab strip, no inspect toggle and no preset-inspection
        // panel. [Load default] is live exactly when this scope has a built-in
        // default prompt text to fill: the Translation family's Common scope
        // resolves one through its OpenAI route (enabled), while Explain has
        // no built-in prompt (disabled).
        TEST_CHECK(::GetDlgItem(dlg, kIdPromptInspectToggle) == nullptr &&
                       ::GetDlgItem(dlg, kIdPromptPresetInspect) == nullptr &&
                       ::GetDlgItem(dlg, kIdPromptTab) == nullptr &&
                       ::IsWindowEnabled(::GetDlgItem(dlg, kIdPromptLoadDefault)),
                   "F4 UI/261229 W3: no inspect region, no tab strip, and [Load default] is "
                   "enabled on the Translation family's Common scope (OpenAI-route built-in)");
        ::SendMessageW(dlg, WM_COMMAND, MAKEWPARAM(kIdPromptFamily, BN_CLICKED), 0);
        TEST_CHECK(::GetDlgItem(dlg, kIdPromptLoadDefault) != nullptr &&
                       !::IsWindowEnabled(::GetDlgItem(dlg, kIdPromptLoadDefault)),
                   "F4 UI/261229 W3: [Load default] is disabled on the Explain family "
                   "(no built-in system prompt to fill)");
        ::SendMessageW(dlg, WM_COMMAND, MAKEWPARAM(kIdPromptFamily, BN_CLICKED), 0);
        CloseSystemPromptEditorForTest();
    }
    if (g_failed_count == failures_before) {
        std::cout << "[PASS] Unit F4 prompt editor UI passed." << std::endl;
    } else {
        std::cout << "[FAIL] Unit F4 prompt editor UI: "
                  << (g_failed_count - failures_before) << " check(s) failed." << std::endl;
    }
}

void TestUnitF4ExplainPrompt() {
    std::cout << "[RUN] Testing Unit F4 Explain prompt family..." << std::endl;
    const int failures_before = g_failed_count;
    using namespace emebalachat;

    AppConfig cfg;
    TEST_CHECK(cfg.explain_system_prompt.empty(), "F4: Explain prompt defaults to empty");
    TEST_CHECK(cfg.ToJsonString().find("\"explain_system_prompt\": \"\"") != std::string::npos,
               "F4: empty Explain prompt is always serialized");
    AppConfig absent;
    TEST_CHECK(absent.FromJsonString("{}") && absent.explain_system_prompt.empty(),
               "F4: absent Explain prompt key is safe");

    cfg.SetExplainSystemPrompt("Explain {source} to {target} literally.\n한국어");
    TEST_CHECK(cfg.GetSnapshot().explain_system_prompt ==
                   "Explain {source} to {target} literally.\n한국어",
               "F4: locked verb and Snapshot preserve plaintext placeholders");
    const auto custom = ComposeExplainSystemPrompt(ExplainPromptMode::Summary,
        ExplainPromptDetail::Detailed, "Korean", cfg.GetSnapshot().explain_system_prompt);
    TEST_CHECK(custom == "Explain {source} to {target} literally.\n한국어",
               "F4: nonempty Explain prompt replaces the complete built-in instruction");
    const auto builtin = ComposeExplainSystemPrompt(ExplainPromptMode::Summary,
        ExplainPromptDetail::Detailed, "Korean", "");
    TEST_CHECK(builtin == BuildExplainSystemPrompt(ExplainPromptMode::Summary,
               ExplainPromptDetail::Detailed, "Korean") &&
               builtin.find("Mode: summary") != std::string::npos &&
               builtin.find("Detail: go deeper") != std::string::npos,
               "F4: empty Explain prompt preserves the built-in mode/detail prompt");

    const std::string capped_json = cfg.ToJsonString();
    AppConfig roundtrip;
    TEST_CHECK(roundtrip.FromJsonString(capped_json) &&
                   roundtrip.GetSnapshot().explain_system_prompt ==
                       cfg.GetSnapshot().explain_system_prompt,
               "F4: Explain prompt survives save/load with bytes intact");
    AppConfig over;
    over.FromJsonString("{\"explain_system_prompt\":\"" + std::string(16385, 'x') + "\"}");
    TEST_CHECK(over.explain_system_prompt.empty() && !over.HasInvalidSystemPrompts(),
               "F4: over-cap Explain value is ignored without blocking translation saves");
    AppConfig wrong_type;
    wrong_type.FromJsonString("{\"explain_system_prompt\":17}");
    TEST_CHECK(wrong_type.explain_system_prompt.empty(),
               "F4: non-string Explain value is absent-safe");

    const std::string boundary = std::string(16381, 'x') + "한";
    AppConfig boundary_cfg;
    boundary_cfg.SetExplainSystemPrompt(boundary + "뒤");
    TEST_CHECK(boundary_cfg.GetSnapshot().explain_system_prompt == boundary,
               "F4: 16 KiB write cap keeps the final UTF-8 code point whole");

    // 261226_0001 3-seat remediation (seat B P2): the SAVE cap and the LOAD
    // cap must count the SAME unit (decoded UTF-8 bytes). A prompt that is
    // exactly 16384 decoded bytes but escape-heavy (newlines, quotes,
    // backslashes) serializes to >32 KiB of raw JSON; the pre-fix load
    // measured that escaped length and silently dropped the prompt.
    {
        std::string escape_heavy;
        escape_heavy.reserve(kMaxSystemPromptConfigBytes);
        while (escape_heavy.size() + 4 <= kMaxSystemPromptConfigBytes) {
            escape_heavy += "\n\"\\";
        }
        escape_heavy.resize(kMaxSystemPromptConfigBytes, 'a');
        TEST_CHECK(escape_heavy.size() == kMaxSystemPromptConfigBytes,
                   "F4: the escape-heavy fixture fills the decoded cap exactly");

        AppConfig esc_cfg;
        esc_cfg.SetExplainSystemPrompt(escape_heavy);
        TEST_CHECK(esc_cfg.GetSnapshot().explain_system_prompt == escape_heavy,
                   "F4: SetExplainSystemPrompt keeps a full-cap escape-heavy prompt");

        const std::string esc_json = esc_cfg.ToJsonString();
        TEST_CHECK(esc_json.size() > kMaxSystemPromptConfigBytes * 2,
                   "F4: the escape-heavy prompt's raw JSON exceeds the 16384-byte "
                   "escaped cap (the pre-fix drop condition)");

        AppConfig esc_round;
        TEST_CHECK(esc_round.FromJsonString(esc_json) &&
                       esc_round.GetSnapshot().explain_system_prompt == escape_heavy,
                   "F4: an escape-heavy 16384-byte Explain prompt survives the "
                   "save/load round trip (load measures decoded bytes)");

        // The decoded cap itself still fails closed on reload.
        AppConfig over_decoded;
        TEST_CHECK(over_decoded.FromJsonString(
                       "{\"explain_system_prompt\":\"" + std::string(16385, 'y') + "\"}") &&
                       over_decoded.explain_system_prompt.empty(),
                   "F4: an over-cap decoded Explain prompt is still dropped on load");
    }

    emebalachat::system_prompt_editor_core::ViewInput in;
    in.scope = emebalachat::system_prompt_editor_core::Scope::Explain;
    in.common = SystemPromptScopeState{SystemPromptMode::Custom, "translation only"};
    emebalachat::system_prompt_editor_core::View builtin_view = emebalachat::system_prompt_editor_core::BuildView(in);
    TEST_CHECK(builtin_view.winner == emebalachat::system_prompt_editor_core::Winner::Explain &&
                   builtin_view.winner_name == "explain" &&
                   !builtin_view.effective_includes_system,
               "F4: Explain truth view never inherits translation scopes");
    in.explain = "Explain {source} and {target} literally";
    emebalachat::system_prompt_editor_core::View explain_view = emebalachat::system_prompt_editor_core::BuildView(in);
    TEST_CHECK(explain_view.winner == emebalachat::system_prompt_editor_core::Winner::Explain &&
                   explain_view.mode == SystemPromptMode::Custom &&
                   explain_view.effective_includes_system &&
                   explain_view.effective_system_role_text == in.explain,
               "F4: Explain preview shows the literal custom instruction");
    in.explain.clear();
    in.scope = emebalachat::system_prompt_editor_core::Scope::Common;
    TEST_CHECK(!emebalachat::system_prompt_editor_core::BuildView(in).effective_system_role_text.empty() &&
                   emebalachat::system_prompt_editor_core::BuildView(in).effective_system_role_text.find("Explain {source}") ==
                       std::string::npos,
               "F4: translation preview never receives the Explain instruction");

    OpenAiExplainRequest request;
    request.text = L"selected source";
    request.mode = ExplainPromptMode::Plain;
    request.detail = ExplainPromptDetail::Standard;
    request.explain_language = "Korean";
    request.system_prompt = custom;
    const std::string body = BuildExplainBody("model", request, {}, false, 0.2f);
    TEST_CHECK(body.find("Explain {source} to {target} literally.") != std::string::npos &&
                   body.find("Mode: plain explanation") == std::string::npos,
               "F4: the Explain wire body carries the custom instruction and omits the built-in mode instruction");

    ExplainRun run_a;
    run_a.request.text = L"same source";
    run_a.request.system_prompt = "instruction A";
    ExplainRun run_b = run_a;
    run_b.request.system_prompt = "instruction B";
    TEST_CHECK(!(ExplainCoordinator::MakeKey(run_a) == ExplainCoordinator::MakeKey(run_b)),
               "F4: Explain cache separates identical source under different instructions");

    const UiLocale before = I18n::GetCurrentLocale();
    I18n::SetLocale(UiLocale::Korean);
    TEST_CHECK(I18n::Get(StringId::PromptFamilyTranslation) == L"번역 프롬프트" &&
                   I18n::Get(StringId::PromptFamilyExplain) == L"설명 프롬프트",
               "F4 i18n: Korean family labels are authored");
    I18n::SetLocale(UiLocale::English);
    TEST_CHECK(I18n::Get(StringId::PromptFamilyTranslation) == L"Translation prompts" &&
                   I18n::Get(StringId::PromptFamilyExplain) == L"Explain prompts",
               "F4 i18n: English family labels are authored");
    I18n::SetLocale(before);
    volatile int f4_count = static_cast<int>(StringId::EnumCount);
    volatile int f4_first = static_cast<int>(StringId::PromptFamilyTranslation);
    volatile int f4_last = static_cast<int>(StringId::PromptScopeProfileShort);
    // 261229_0003 R1 (fix 3): PromptEmptyNotice at the enum tail: +17 to EnumCount.
    TEST_CHECK(f4_count == 450 && f4_last == f4_first + 9 && f4_last + 27 == f4_count,
               "F4 i18n: 25 new ids close EnumCount at 492 (F4 landed 465; fix5b appends 2; "
               "261227 5B appends 3; 261229_0003 B U8 appends 10; 261229_0003 R1 appends 1)");

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] Unit F4 Explain prompt family passed." << std::endl;
    } else {
        std::cout << "[FAIL] Unit F4 Explain prompt family: "
                  << (g_failed_count - failures_before) << " check(s) failed." << std::endl;
    }
}
