// ---------------------------------------------------------------------------
// 261128_0001 (v0.10.11 sampling-i18n): the settings-hub sampling / hotkey-
// capture / active-engine + OpenAI temperature-control StringId suite.
// Included directly by tests/run_tests.cpp after the harness macros exist.
// Covers the 18 ids appended at the ENUM TAIL before EnumCount (251 -> 269):
//   (a) enum adjacency + count: ModelLoadFailedBody + 1 ==
//       SettingsSamplingSection, SettingsSamplingSyncFailed + 2 == EnumCount
//       (the fix-r1 hotkey section-header id closes the tail), and
//       the P5 sentinel moved EnumCount - 39 -> EnumCount - 57 (on to - 58
//       after that fix-r1 id, to - 62 after the 4 fix-r1-remaining ids, and to
//       - 63 after the 261128_0001 final-completion save-failure id);
//   (b) every id resolves non-empty in all 89 authored locales (the explicit
//       "no missing locale entries" record for THIS batch);
//   (c) the Korean table carries the AUTHORED KO copy for all 18 (never the
//       English draft) and the English table matches the authored English;
//   (d) source wiring: one Get() switch case per id, 88 designators per new
//       field (the positional English table excepted), and the English
//       positional table carries all 18 literals with the AUTO chip still its
//       LAST initializer (the P9b-3 U5 tail pin);
//   (e) placeholder-token parity: the {..} token set of every id equals the
//       English set in every locale (all empty today — the check proves no
//       locale grew a stray brace).
// Per-locale fill policy (documented 261119 baseline): Korean authored,
// English authored, the other 87 designated tables carry the English draft
// verbatim. All fixtures are in-memory strings — no disk, no network, no
// windows (AGENTS.md §10).
// ---------------------------------------------------------------------------

void TestSamplingI18n() {
    std::cout << "[RUN] Testing 261128_0001 sampling-i18n StringIds (18 ids)..."
              << std::endl;
    const int failures_before = g_failed_count;

    // ---- (a) enum count + tail adjacency + P5 sentinel --------------------
    volatile int enum_count = static_cast<int>(StringId::EnumCount);
    TEST_CHECK(enum_count == 353,
               "sampling-i18n: StringId::EnumCount is 353 (275 + the 3 "
               "261129_0200 Proposal B unit-4 S5/S7 ids + the 2 261203_0001 MT3 "
               "upgrade-consent ids + the 1 261204 SP1-09 host-unsupported id + the 1 261205_0002 heart-links id + the 27 261205_0002 prompt-editor-v2 ids + the 1 261205_0002 S6 model-identity id + the 20 261206_0001 Wave 1C ids)");
    volatile int ml_body = static_cast<int>(StringId::ModelLoadFailedBody);
    volatile int first_new = static_cast<int>(StringId::SettingsSamplingSection);
    volatile int last_new = static_cast<int>(StringId::SettingsSamplingSyncFailed);
    volatile int hdr_new = static_cast<int>(StringId::SettingsHotkeySectionHeader);
    volatile int fix_first = static_cast<int>(StringId::ResetDeclaredConfirmBody);
    volatile int fix_last = static_cast<int>(StringId::HotkeyReapplyFailedBody);
    volatile int save_new = static_cast<int>(StringId::SettingsSaveFailed);
    volatile int s_scope = static_cast<int>(StringId::SettingsResetScope);
    volatile int s_empty = static_cast<int>(StringId::SettingsUserLangEmpty);
    volatile int s_manage = static_cast<int>(StringId::SettingsUserLangManage);
    // 261203_0001 MT3 phase 5b (U5b-i18n): the legacy-upgrade consent pair
    // then closes the tail (no landed id renumbered).
    volatile int upg_body = static_cast<int>(StringId::ModelDlUpgradeBody);
    volatile int upg_note = static_cast<int>(StringId::ModelDlUpgradeNote);
    volatile int prompt_first = static_cast<int>(StringId::SystemPromptEditorTitle);
    volatile int prompt_last = static_cast<int>(StringId::SystemPromptLoadTruncated);
    // 261204 SP1-09: the legacy-host notice id closes the tail after the
    // SP-3a block (no landed id renumbered).
    volatile int host_unsupported = static_cast<int>(StringId::SystemPromptHostUnsupported);
    // 261205_0002 designer heart-links: the support id closes the tail.
    volatile int support_link = static_cast<int>(StringId::SupportEmebalaLink);
    // 261205_0002 prompt-editor-v2: the 27 truth-panel / preset bank ids
    // close the tail after the support id.
    volatile int v2_first = static_cast<int>(StringId::SystemPromptBuiltinPanelLabel);
    volatile int v2_last = static_cast<int>(StringId::SystemPromptPresetDefaultName);
    // 261205_0002 S6: the model-identity unavailable label.
    volatile int s6_unavailable = static_cast<int>(StringId::LocalModelUnavailable);
    // 261206_0001 Wave 1C: the 20 model-identity & prompt-editor-v3 ids close the tail.
    volatile int w1c_first = static_cast<int>(StringId::LocalModelStatusUnknown);
    volatile int w1c_last = static_cast<int>(StringId::SystemPromptCloseBtn);
    volatile int no_match = static_cast<int>(StringId::LanguageSearchNoMatch);
    TEST_CHECK(ml_body + 1 == first_new && last_new + 1 == hdr_new &&
                   hdr_new + 1 == fix_first && fix_last + 1 == save_new &&
                   save_new + 1 == s_scope && s_scope + 1 == s_empty &&
                   s_empty + 1 == s_manage && s_manage + 1 == upg_body &&
                   upg_body + 1 == upg_note && upg_note + 1 == prompt_first &&
                   prompt_last + 1 == host_unsupported &&
                   host_unsupported + 1 == support_link &&
                   support_link + 1 == v2_first &&
                   v2_last + 1 == s6_unavailable &&
                   s6_unavailable + 1 == w1c_first &&
                   w1c_last - w1c_first == 19 &&
                   w1c_last + 1 == enum_count &&
                   enum_count - 141 == no_match,
               "sampling-i18n: the 18 ids close the enum tail after "
               "ModelLoadFailedBody (the fix-r1 hotkey section-header id follows "
               "them, then the 4 fix-r1-remaining ids, then the 261128_0001 "
               "final-completion save-failure id, then the 3 261129_0200 S5/S7 ids, "
               "then the 2 261203_0001 MT3 upgrade-consent ids, then the 261204 "
               "SP1-09 host-unsupported id, then the 1 261205_0002 support id, then the 27 261205_0002 prompt-editor-v2 "
               "ids, the 1 261205_0002 S6 model-identity id, and the 20 261206_0001 Wave 1C ids close the tail) "
               "and the P5 sentinel reads "
               "EnumCount - 141 == LanguageSearchNoMatch");

    // ---- the inventory: enum id / struct field / en / ko -------------------
    static const StringId kIds[] = {
        StringId::SettingsSamplingSection,
        StringId::SettingsPresetAccurate,
        StringId::SettingsPresetNatural,
        StringId::SettingsPresetCustom,
        StringId::SettingsPresetBalanced,
        StringId::SettingsSamplingAppliesLocalGguf,
        StringId::SettingsSamplingNotApplicableOpenAi,
        StringId::SettingsSamplingNotApplicableGoogle,
        StringId::SettingsSamplingGreedyIgnored,
        StringId::OpenAiSendTemperature,
        StringId::OpenAiTemperatureAuto,
        StringId::OpenAiTemperatureReasoningWarning,
        StringId::SettingsHotkeyCapturePrompt,
        StringId::SettingsHotkeyCaptureSuccess,
        StringId::SettingsHotkeyCaptureInvalid,
        StringId::SettingsActiveEngine,
        StringId::SettingsResetConfirmBody,
        StringId::SettingsSamplingSyncFailed,
    };
    static const char* kNames[] = {
        "SettingsSamplingSection",
        "SettingsPresetAccurate",
        "SettingsPresetNatural",
        "SettingsPresetCustom",
        "SettingsPresetBalanced",
        "SettingsSamplingAppliesLocalGguf",
        "SettingsSamplingNotApplicableOpenAi",
        "SettingsSamplingNotApplicableGoogle",
        "SettingsSamplingGreedyIgnored",
        "OpenAiSendTemperature",
        "OpenAiTemperatureAuto",
        "OpenAiTemperatureReasoningWarning",
        "SettingsHotkeyCapturePrompt",
        "SettingsHotkeyCaptureSuccess",
        "SettingsHotkeyCaptureInvalid",
        "SettingsActiveEngine",
        "SettingsResetConfirmBody",
        "SettingsSamplingSyncFailed",
    };
    static const char* kFields[] = {
        "settings_sampling_section",
        "settings_preset_accurate",
        "settings_preset_natural",
        "settings_preset_custom",
        "settings_preset_balanced",
        "settings_sampling_applies_local_gguf",
        "settings_sampling_not_applicable_openai",
        "settings_sampling_not_applicable_google",
        "settings_sampling_greedy_ignored",
        "openai_send_temperature",
        "openai_temperature_auto",
        "openai_temperature_reasoning_warning",
        "settings_hotkey_capture_prompt",
        "settings_hotkey_capture_success",
        "settings_hotkey_capture_invalid",
        "settings_active_engine",
        "settings_reset_confirm_body",
        "settings_sampling_sync_failed",
    };
    static const wchar_t* kEn[] = {
        L"Sampling",
        L"Accurate (default)",
        L"Natural (Hy-MT)",
        L"Custom",
        L"Balanced (user GGUF)",
        L"Applied to local/GGUF engines when you choose OK",
        L"Not applied on the OpenAI engine (set temperature in OpenAI settings)",
        L"Not applied on the Google engine (server default is used)",
        L"Temperature 0: top_p/top_k are ignored",
        L"Send temperature",
        L"Auto (server default)",
        L"Reasoning models (o1, gpt-5, …) may reject a temperature request",
        L"Press a key combination, then Enter · Esc cancels",
        L"Hotkey saved",
        L"A main key is required after the modifiers",
        L"Active engine",
        L"UI language, translation pairs, drag pins, and theme will reset to defaults. Continue?",
        L"Could not save the sampling settings to the engine policy file",
    };
    static const wchar_t* kKo[] = {
        L"샘플링",
        L"정확·일관 (기본값)",
        L"자연 (Hy-MT 권장)",
        L"사용자 지정",
        L"균형 (사용자 GGUF)",
        L"확인을 누르면 로컬/GGUF 엔진에 적용됩니다",
        L"OpenAI 엔진에는 적용되지 않습니다 (temperature는 OpenAI 설정에서 지정)",
        L"Google 엔진에는 적용되지 않습니다 (서버 기본값 사용)",
        L"온도 0: top_p/top_k는 무시됩니다",
        L"온도 전송",
        L"자동 (서버 기본값)",
        L"추론 모델(o1, gpt-5 등)은 온도 요청을 거부할 수 있습니다",
        L"키 조합을 누른뒤 Enter · Esc 취소",
        L"단축키가 저장되었습니다",
        L"수식어 뒤에 메인 키가 필요합니다",
        L"현재 엔진",
        L"UI 언어, 번역 언어쌍, 드래그 고정, 테마가 기본값으로 재설정됩니다. 계속할까요?",
        L"샘플링 설정을 엔진 정책 파일에 저장하지 못했습니다",
    };
    static_assert(std::size(kIds) == 18, "sampling-i18n: exactly 18 new ids");
    static_assert(std::size(kNames) == 18 && std::size(kFields) == 18 &&
                      std::size(kEn) == 18 && std::size(kKo) == 18,
                  "sampling-i18n: the four parallel inventories agree");

    const UiLocale initial = I18n::GetCurrentLocale();
    const auto& locales = GetSupportedUiLocales();
    TEST_CHECK(static_cast<int>(locales.size()) == AuthoredUiLocaleCount(),
               "sampling-i18n: the selector holds exactly the authored mapping rows");

    // ---- (c-English) the English table matches the authored English --------
    I18n::SetLocale(UiLocale::English);
    int en_mismatch = 0;
    for (std::size_t i = 0; i < std::size(kIds); ++i) {
        if (I18n::Get(kIds[i]) != kEn[i]) ++en_mismatch;
    }
    TEST_CHECK(en_mismatch == 0,
               "sampling-i18n: the English table matches the authored English "
               "for all 18 ids");

    // ---- (b) + (c-Korean) + (e): per-locale sweep --------------------------
    const auto tokens_of = [](const std::wstring& s) {
        std::vector<std::wstring> out;
        for (std::size_t p = s.find(L'{'); p != std::wstring::npos;
             p = s.find(L'{', p + 1)) {
            const std::size_t q = s.find(L'}', p);
            if (q == std::wstring::npos) break;
            out.push_back(s.substr(p, q - p + 1));
        }
        return out;
    };
    int non_empty = 0;
    int token_mismatch = 0;
    const std::size_t total = locales.size() * std::size(kIds);
    for (const UiLocaleEntry& entry : locales) {
        I18n::SetLocale(entry.locale);
        for (std::size_t i = 0; i < std::size(kIds); ++i) {
            const std::wstring value = I18n::Get(kIds[i]);
            if (!value.empty()) ++non_empty;
            if (tokens_of(value) != tokens_of(kEn[i])) ++token_mismatch;
        }
    }
    TEST_CHECK(non_empty == static_cast<int>(total),
               "sampling-i18n: all 18 ids resolve non-empty in every authored "
               "locale (no missing locale entries)");
    TEST_CHECK(token_mismatch == 0,
               "sampling-i18n: every locale keeps the English {..} token set "
               "for all 18 ids (no stray braces)");

    I18n::SetLocale(UiLocale::Korean);
    int ko_mismatch = 0;
    for (std::size_t i = 0; i < std::size(kIds); ++i) {
        if (I18n::Get(kIds[i]) != kKo[i]) ++ko_mismatch;
    }
    TEST_CHECK(ko_mismatch == 0,
               "sampling-i18n: the Korean table carries the authored KO copy "
               "for all 18 ids (never the English draft)");
    I18n::SetLocale(initial); // suite-state hygiene

    // ---- (d) source wiring -------------------------------------------------
    std::string src;
    if (!ReadRepoSrc(L"src\\i18n.cpp", src)) {
        TEST_CHECK(false, "sampling-i18n: src\\i18n.cpp must be readable");
    } else {
        // One Get() switch case per id, mapping to the struct member.
        int case_ok = 0;
        for (std::size_t i = 0; i < std::size(kIds); ++i) {
            const std::string head = "case StringId::" + std::string(kNames[i]) + ":";
            const std::size_t at = src.find(head);
            if (at != std::string::npos &&
                src.find("return s." + std::string(kFields[i]) + ";", at) <
                    src.find('\n', at)) {
                ++case_ok;
            }
        }
        TEST_CHECK(case_ok == static_cast<int>(std::size(kIds)),
                   "sampling-i18n: the Get() switch carries one member-mapping "
                   "case per new id");

        // 88 designators per new field (the positional English table excepted).
        const std::size_t expected_designators =
            static_cast<std::size_t>(AuthoredUiLocaleCount() - 1);
        int designator_ok = 0;
        for (std::size_t i = 0; i < std::size(kFields); ++i) {
            const std::string needle = "    ." + std::string(kFields[i]) + " = ";
            std::size_t count = 0;
            for (std::size_t at = src.find(needle); at != std::string::npos;
                 at = src.find(needle, at + 1)) {
                ++count;
            }
            if (count == expected_designators) ++designator_ok;
        }
        TEST_CHECK(designator_ok == static_cast<int>(std::size(kFields)),
                   "sampling-i18n: every new field is designated in all 88 "
                   "designated tables (no locale inherits the default)");

        // The English positional table ends with: my last literal, then the
        // 4 fix-r1-remaining literals (inserted ahead of the AUTO chip by
        // that unit), then the AUTO chip literal, then "};" — proving all
        // 18 literals landed AND the AUTO chip stayed this table's LAST
        // initializer (P9b-3 U5).
        const std::string en_tail =
            "    L\"Could not save the sampling settings to the engine policy "
            "file\",\n"
            "    // 261128_0001 fix-r1-remaining (R1-22 N2/N3 + R1-13): slots 269-272 -\n"
            "    // the two destructive confirm bodies + the hotkey re-apply failure pair\n"
            "    // (positional, same MSVC C7556 rule as every other tail block; the AUTO\n"
            "    // chip stays this table's LAST initializer per the P9b-3 U5 tail pin).\n"
            "    L\"The declared supported-language list will be reset, and all languages will be shown as supported. Continue?\",\n"
            "    L\"The selected language will be removed from My languages. Its support-check result is deleted with it and cannot be undone. Continue?\",\n"
            "    L\"The hotkey change could not be applied immediately, so the previous hotkeys stay active. The new hotkeys apply after a restart (the periodic self-heal may apply them sooner).\",\n"
            "    L\"The global hotkeys could not be reinstalled and are currently unavailable. Restart the app to apply the new hotkeys (the periodic self-heal may restore them sooner).\",\n"
            "    // 261128_0001 final-completion (R2-15 caption; R2-17 narrowed\n"
            "    // the wording, same slot): the config save-failure\n"
            "    // caption (positional, same MSVC C7556 rule as every other tail block; the\n"
            "    // AUTO chip stays this table's LAST initializer per the P9b-3 U5 tail pin).\n"
            "    L\"Some settings were not saved, and some changes may already be active in the current run\",\n"
            "    // 261129_0200 (Proposal B unit 4): S5 non-question reset scope, S7 empty\n"
            "    // user-language hint + distinct manage caption (positional, same MSVC C7556\n"
            "    // rule as every other tail block; the AUTO chip stays this table's LAST\n"
            "    // initializer per the P9b-3 U5 tail pin).\n"
            "    L\"Resets the UI language, translation pairs, drag pins, and theme to their defaults\",\n"
            "    L\"No languages added yet. Use \\\"Add my language…\\\" to add one\",\n"
            "    L\"Manage my languages…\",\n"
            "    // 261203_0001 MT3 phase 5b (U5b-i18n): the legacy-upgrade consent pair\n"
            "    // (positional, same MSVC C7556 rule as every other tail block; the AUTO\n"
            "    // chip stays this table's LAST initializer per the P9b-3 U5 tail pin).\n"
            "    L\"Replace the installed built-in model {o} with {n}? (about {s} network download)\",\n"
            "    L\"Downloading connects to huggingface.co. Hy-MT3 is provided under the Apache-2.0 license.\",\n"
            "    // 261203_0001 SP-3a: slots 302..323, before the AUTO chip closer.\n"
            "    L\"System prompt\",\n"
            "    L\"System prompt…\",\n"
            "    L\"Scope\",\n"
            "    L\"Common default\",\n"
            "    L\"OpenAI\",\n"
            "    L\"Local (Hy-MT)\",\n"
            "    L\"User .gguf\",\n"
            "    L\"Mode\",\n"
            "    L\"Inherit\",\n"
            "    L\"Custom\",\n"
            "    L\"Empty (send none)\",\n"
            "    L\"Built-in default\",\n"
            "    L\"Custom prompt\",\n"
            "    L\"Use {source} and {target} for the language names.\",\n"
            "    L\"This text and preset text are stored in plain text in config.json and, once applied, are sent to the selected engine/provider with every request. Do not enter passwords, API keys, or other secrets.\",\n"
            "    L\"{n} / 4000\",\n"
            "    L\"Reset to inherit\",\n"
            "    L\"Apply\",\n"
            "    L\"Effective source: {s}\",\n"
            "    L\"The prompt exceeds 4000 characters. Shorten it before applying.\",\n"
            "    L\"System prompts saved.\",\n"
            "    L\"System prompts could not be saved. No prompt changes were kept. Check the config file and try again.\",\n"
            "    L\"The saved prompt exceeds 4000 characters. This editor shows the full length; only up to 4000 characters can be edited or applied.\",\n"
            "    // 261204 SP1-09: the legacy/no-capability host notice body (positional,\n"
            "    // same MSVC C7556 rule as every other tail block; the AUTO chip stays\n"
            "    // this table's LAST initializer per the P9b-3 U5 tail pin).\n"
            "    L\"The connected engine host may not support custom system prompts (engine 0.10.12 or later is required), so this prompt may not be applied.\",\n"
            "    // 261205_0002 (designer heart-links): the heart button's support-link\n"
            "    // caption/tooltip (positional, same MSVC C7556 rule as every other tail\n"
            "    // block; the AUTO chip stays this table's LAST initializer per the\n"
            "    // P9b-3 U5 tail pin). Fix round 2 R2-04 discloses Gumroad at the affordance.\n"
            "    L\"Support on Gumroad\",\n"
            "    // 261205_0002 (Option A S4/S7 hub system-prompt editor v2): slots\n"
            "    // 305..331, before the AUTO chip closer (positional, same MSVC C7556 rule\n"
            "    // as every other tail block; the AUTO chip stays this table's LAST\n"
            "    // initializer per the P9b-3 U5 tail pin).\n"
            "    L\"Built-in default (read-only)\",\n"
            "    L\"Currently effective (saved)\",\n"
            "    L\"No additional system prompt - the translation instruction is part of the user message:\",\n"
            "    L\"No system prompt\",\n"
            "    L\"Profile \\\"{n}\\\"\",\n"
            "    L\"* Unsaved draft - press Apply to save\",\n"
            "    L\"This setting does not apply to Google Translate.\",\n"
            "    L\"Built-in default (no system prompt)\",\n"
            "    L\"Inherit: this scope uses the next prompt in order - OpenAI: profile -> OpenAI -> common -> built-in / Local & user GGUF: this scope -> common -> none. To repair a broken saved value, pick this mode and press Apply.\",\n"
            "    L\"The saved system-prompt value in the config file is invalid. Choose a mode to repair it.\",\n"
            "    L\"Config error\",\n"
            "    L\"An empty prompt was saved as 'Empty (send none)'.\",\n"
            "    L\"Presets (shared by all scopes)\",\n"
            "    L\"Load {n}\",\n"
            "    L\"Save {n}\",\n"
            "    L\"Clear {n}\",\n"
            "    L\"[empty]\",\n"
            "    L\"Preset {i} - name: {n}\",\n"
            "    L\"Loaded from preset {n}\",\n"
            "    L\"Modified from preset {n}\",\n"
            "    L\"No preset used\",\n"
            "    L\"Overwrite preset {n} with the current editor text?\",\n"
            "    L\"Could not save preset {n}. The previous contents were restored.\",\n"
            "    L\"Saved to preset {n}.\",\n"
            "    L\"Cleared preset {n}.\",\n"
            "    L\"System prompts: {s}\",\n"
            "    L\"Preset {n}\",\n"
            "    // 261205_0002 S6 (Option A model identity): the served-model line's\n"
            "    // unavailable label (positional, same MSVC C7556 rule as every other tail\n"
            "    // block; the AUTO chip stays this table's LAST initializer per the\n"
            "    // P9b-3 U5 tail pin).\n"
            "    L\"Local model unavailable\",\n"
            "    // 261206_0001 (Wave 1C, local model version & system-prompt UI v3): slots\n"
            "    // 333..352, before the AUTO chip closer (positional, same MSVC C7556 rule\n"
            "    // as every other tail block; the AUTO chip stays this table's LAST\n"
            "    // initializer per the P9b-3 U5 tail pin).\n"
            "    L\"Local model status unknown\",\n"
            "    L\"Built-in translate model (version unknown)\",\n"
            "    L\"Edit\",\n"
            "    L\"Active status & defaults\",\n"
            "    L\"Preset:\",\n"
            "    L\"Load\",\n"
            "    L\"Save\",\n"
            "    L\"Clear\",\n"
            "    L\"(Unnamed)\",\n"
            "    L\"Save/Clear writes immediately; Load stages a Custom draft until Apply.\",\n"
            "    L\"Follows the parent scope or built-in default.\",\n"
            "    L\"Sends your custom instruction on every request ({source}/{target} language names expand).\",\n"
            "    L\"Sends no system prompt, overriding any parent scope.\",\n"
            "    L\"Uses the built-in default for this engine.\",\n"
            "    L\"Saved override is invalid. Choose a valid mode above to repair before saving.\",\n"
            "    L\"Built-in schematic, official reference & rules\",\n"
            "    L\"[Explanatory schematic - not a stored custom prompt or literal wire text]\",\n"
            "    L\"Official Hy-MT3 reference (user-message instruction, not a default system prompt):\",\n"
            "    L\"User GGUF follows each model's chat template or raw completion format (no universal Hy-MT default). Models without a system role or in raw completion mode may ignore a custom system prompt even on a current host.\",\n"
            "    L\"Close\",\n"
            "    L\"Auto - local for supported languages, cloud for the rest\",\n"
            "};";
        TEST_CHECK(src.find(en_tail) != std::string::npos,
                   "sampling-i18n: the English positional table carries the 18 "
                   "new literals with the AUTO chip still its last initializer "
                   "(the final-completion save-failure literal sits between the "
                   "fix-r1-remaining run and the AUTO chip, and the 261203_0001 "
                   "upgrade-consent literals land between Manage my languages "
                   "and the AUTO chip)");
    }

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] 261128_0001 sampling-i18n StringIds completed."
                  << std::endl;
    } else {
        std::cout << "[FAIL] 261128_0001 sampling-i18n StringIds: "
                  << (g_failed_count - failures_before) << " check(s) failed."
                  << std::endl;
    }
}
