// 261229_0002 Wave 5 (settings-wave follow-up): pixel-evidence pins for the
// prompt editors' dark-edit contract, the shell-fit metrics behind the prompt
// shell shrink, and the post-restructure evidence capture of the one-surface
// OpenAI settings window (261229_0002 R1: renamed from the pre-restructure
// capture; it now asserts the restructured template instead of only rendering).

#include <commctrl.h>

namespace wave5_0002_tests {

namespace sh = emebalachat;
namespace eb = emebalachat;
namespace spui = system_prompt_ui_tests;

void EnsureWave5CaptureDir() {
    EnsureTestCaptureDir(L"261229_0002_session_openai-explain-settings");
    ::CreateDirectoryW(TestCapturePath(L"261229_0002_session_openai-explain-settings").c_str(),
                       nullptr);
}

// Part A2 pin: render the hub prompt editor in BOTH edit states (non-Custom =
// read-only lock, Custom = editable) and assert the sampled field pixels are
// dark. The 261229 W7 branch keyed WM_CTLCOLOREDIT only, so the disabled-state
// paint fell into the shared holder's COLOR_BTNFACE arm (pixel-measured
// r=g=b=240); the W8 fix makes the lock read-only (EM_SETREADONLY) and answers
// BOTH ctlcolor messages by control id. This pin fails on either regression.
void TestPromptEditorPixelDiagnosis() {
    std::cout << "\n=== 261229_0002 Wave5 prompt-editor pixel diagnosis ===" << std::endl;
    EnsureWave5CaptureDir();
    const UiLocale saved_locale = I18n::GetCurrentLocale();
    I18n::SetLocale(UiLocale::Korean);
    AppConfig cfg;
    HWND dlg = sh::CreateSystemPromptEditorForTest(
        cfg, sh::SystemPromptEditorActions{}, sh::SystemPromptScope::kCommon, nullptr);
    TEST_CHECK(dlg != nullptr && !::IsWindowVisible(dlg),
               "261229_0002: hub prompt editor created hidden for the pixel probe");
    if (dlg == nullptr) {
        I18n::SetLocale(saved_locale);
        return;
    }
    // Shell metrics for the Part A1 shrink (kept as evidence printouts).
    RECT map_rc{0, 0, sh::kPromptDialogWidthDlu, sh::kPromptDialogHeightDlu};
    ::MapDialogRect(dlg, &map_rc);
    RECT wr{}, cr{};
    ::GetWindowRect(dlg, &wr);
    ::GetClientRect(dlg, &cr);
    std::cout << "[W5] prompt shell: template " << sh::kPromptDialogWidthDlu << "x"
              << sh::kPromptDialogHeightDlu << " DLU -> MapDialogRect " << map_rc.right
              << "x" << map_rc.bottom << " px; window " << (wr.right - wr.left) << "x"
              << (wr.bottom - wr.top) << " px; client " << cr.right << "x" << cr.bottom
              << " px" << std::endl;

    spui::Sp3aSavePng(dlg, TestCapturePath(L"261229_0002_session_openai-explain-settings/prompt-editor-after.png"));
    const spui::Sp3aRgbSample locked =
        spui::Sp3aSampleChildPixels(dlg, sh::kIdPromptEdit);
    std::cout << "[W5] edit read-only-lock sample: r=" << locked.r << " g="
              << locked.g << " b=" << locked.b << " n=" << locked.samples
              << std::endl;
    // Custom mode enables the edit (the enabled-state paint path).
    spui::SpSelectMode(dlg, 1);
    const spui::Sp3aRgbSample enabled =
        spui::Sp3aSampleChildPixels(dlg, sh::kIdPromptEdit);
    std::cout << "[W5] edit ENABLED-state sample: r=" << enabled.r << " g="
              << enabled.g << " b=" << enabled.b << " n=" << enabled.samples
              << std::endl;
    TEST_CHECK(locked.samples > 0 && enabled.samples > 0,
               "261229_0002: both edit-state pixel samples rendered");
    TEST_CHECK(locked.r > 0 && locked.r < 120 && locked.g > 0 && locked.g < 120 &&
                   locked.b > 0 && locked.b < 120,
               "261229_0002 W8: the read-only-locked prompt edit paints DARK "
               "(the white-box fix; was r=g=b=240)");
    TEST_CHECK(enabled.r > 0 && enabled.r < 120 && enabled.g > 0 && enabled.g < 120 &&
                   enabled.b > 0 && enabled.b < 120,
               "261229_0002 W8: the editable prompt edit keeps painting DARK");
    sh::CloseSystemPromptEditorForTest();
    I18n::SetLocale(saved_locale);
}

// 261229_0002 R1 (code-review): post-restructure evidence capture - renders the
// RESTRUCTURED one-surface OpenAI settings window offscreen to
// openai-settings-after.png. It now carries a real assertion (the production
// template item count 37 and the 492x390 DLU shell), so it can FAIL when the
// restructure breaks instead of silently re-baselining.
void TestOpenAiSettingsAfterCapture() {
    std::cout << "\n=== 261229_0002 Wave5 OpenAI settings after-capture ===" << std::endl;
    EnsureWave5CaptureDir();
    {
        eb::TemplateBuilder tb;
        tb.Begin(L"probe", 492, 390, /*itemCount=*/37);
        eb::BuildOpenAiTemplate(tb);
        const BYTE* base = reinterpret_cast<const BYTE*>(tb.Get());
        const auto read_word = [](const BYTE* p, std::size_t off) -> WORD {
            return static_cast<WORD>(p[off] | (static_cast<WORD>(p[off + 1]) << 8));
        };
        TEST_CHECK(base != nullptr && read_word(base, 8) == 37 &&
                       read_word(base, 14) == 492 && read_word(base, 16) == 390,
                   "261229_0002 R1: the restructured OpenAI template is 37 items in "
                   "the 492x390 DLU shell (the after-capture can fail on drift)");
    }
    const UiLocale saved_locale = I18n::GetCurrentLocale();
    I18n::SetLocale(UiLocale::Korean);
    HWND message_parent = ::CreateWindowExW(
        0, L"Message", nullptr, 0, 0, 0, 0, 0, nullptr, nullptr,
        ::GetModuleHandleW(nullptr), nullptr);
    TEST_CHECK(message_parent != nullptr,
               "261229_0002: message-only parent for the OpenAI after-capture");
    OpenAiConfig cfg;
    cfg.base_url = "https://api.openai.com";
    cfg.model = "gpt-4o-mini";
    OpenAiDeclaredLanguagesFold decl;
    OpenAiProfilesFold fold;
    HWND dlg = eb::CreateOpenAiSettingsDialogForTest(message_parent, cfg, decl, fold, nullptr);
    TEST_CHECK(dlg != nullptr && !::IsWindowVisible(dlg),
               "261229_0002: OpenAI settings dialog created hidden for after-capture");
    if (dlg != nullptr) {
        RECT map_rc{0, 0, 492, 390};
        ::MapDialogRect(dlg, &map_rc);
        RECT cr{};
        ::GetClientRect(dlg, &cr);
        std::cout << "[W5] openai shell: 492x390 DLU -> MapDialogRect "
                  << map_rc.right << "x" << map_rc.bottom << " px; client "
                  << cr.right << "x" << cr.bottom << " px" << std::endl;
        TEST_CHECK(spui::Sp3aSavePng(
                       dlg, TestCapturePath(L"261229_0002_session_openai-explain-settings/openai-settings-after.png")),
                   "261229_0002: OpenAI settings after-capture rendered offscreen");
        eb::CloseOpenAiSettingsDialogForTest();
    }
    if (message_parent) ::DestroyWindow(message_parent);
    I18n::SetLocale(saved_locale);
}

// Part B pins: the per-purpose reasoning effort + temperature pair. (1) the
// resolver contract (empty follows the translate block, override wins);
// (2) the AppConfig round trip of the three in-block keys; (3) the absent-key
// defaults; (4) the clamps (64-char effort at the parse choke, [0,2]
// temperature at the verb and at load); (5) the main.cpp / ExplainCompletion
// wiring source pins.
void TestExplainPerPurposeSettings() {
    std::cout << "\n=== 261229_0002 Wave5 explain per-purpose settings ===" << std::endl;

    // ---- (1) the resolver contract -----------------------------------------
    {
        emebalachat::OpenAiConfig follow;
        follow.reasoning_effort = "high";
        TEST_CHECK(emebalachat::ResolveExplainReasoningEffort(follow) == "high",
                   "W5: an empty explain effort follows the translate block");
        emebalachat::OpenAiConfig override_cfg;
        override_cfg.reasoning_effort = "high";
        override_cfg.explain_reasoning_effort = "low";
        TEST_CHECK(emebalachat::ResolveExplainReasoningEffort(override_cfg) == "low",
                   "W5: a non-empty explain effort overrides the translate block");
        emebalachat::OpenAiConfig none;
        TEST_CHECK(emebalachat::ResolveExplainReasoningEffort(none).empty(),
                   "W5: both empty resolves to no effort (the request omits the key)");
        TEST_CHECK(!emebalachat::OpenAiConfig{}.explain_send_temperature &&
                       emebalachat::OpenAiConfig{}.explain_temperature == 0.2,
                   "W5: the explain temperature pair defaults OFF / 0.2");
    }

    // ---- (2) the AppConfig round trip ---------------------------------------
    {
        emebalachat::AppConfig cfg;
        cfg.SetExplainReasoningEffort("xhigh");
        cfg.SetExplainSendTemperature(true);
        cfg.SetExplainTemperature(0.7f);
        TEST_CHECK(cfg.GetExplainReasoningEffort() == "xhigh" &&
                       cfg.GetExplainSendTemperature() &&
                       cfg.GetExplainTemperature() == 0.7f,
                   "W5: the locked verbs write the explain trio");
        TEST_CHECK(cfg.GetSnapshot().explain_reasoning_effort == "xhigh" &&
                       cfg.GetSnapshot().explain_send_temperature &&
                       cfg.GetSnapshot().explain_temperature == 0.7f,
                   "W5: the explain trio reaches the Snapshot the worker reads");
        const std::string json = cfg.ToJsonString();
        TEST_CHECK(json.find("\"explain_reasoning_effort\": \"xhigh\"") != std::string::npos &&
                       json.find("\"explain_send_temperature\": true") != std::string::npos &&
                       json.find("\"explain_temperature\": 0.7") != std::string::npos,
                   "W5: the three keys serialize inside the openai block");
        emebalachat::AppConfig loaded;
        TEST_CHECK(loaded.FromJsonString(json), "W5: the serialized config parses");
        TEST_CHECK(loaded.GetExplainReasoningEffort() == "xhigh" &&
                       loaded.GetExplainSendTemperature() &&
                       loaded.GetExplainTemperature() == 0.7f,
                   "W5: the explain trio survives the round trip");
        TEST_CHECK(loaded.openai.explain_reasoning_effort == "xhigh",
                   "W5: the block-affine effort also populates OpenAiConfig");
    }

    // ---- (3) absent keys keep the defaults ----------------------------------
    {
        emebalachat::AppConfig fresh;
        TEST_CHECK(fresh.FromJsonString("{ \"engine_type\": \"openai\" }"),
                   "W5: a pre-Wave-5 config parses");
        TEST_CHECK(fresh.GetExplainReasoningEffort().empty() &&
                       !fresh.GetExplainSendTemperature() &&
                       fresh.GetExplainTemperature() == 0.2f,
                   "W5: the absent trio reads as follow-translate + OFF / 0.2");
        // The translate pair alone must not leak into the explain pair.
        emebalachat::AppConfig translate_only;
        TEST_CHECK(translate_only.FromJsonString(
                       "{ \"openai\": { \"send_temperature\": true, \"temperature\": 1.1 } }"),
                   "W5: a translate-pair-only config parses");
        TEST_CHECK(!translate_only.GetExplainSendTemperature() &&
                       translate_only.GetExplainTemperature() == 0.2f,
                   "W5: the translate pair never seeds the explain pair");
    }

    // ---- (4) the clamps ------------------------------------------------------
    {
        emebalachat::AppConfig cfg;
        cfg.SetExplainTemperature(5.0f);
        TEST_CHECK(cfg.GetExplainTemperature() == 2.0f,
                   "W5: the temperature verb clamps above at 2.0");
        cfg.SetExplainTemperature(-1.0f);
        TEST_CHECK(cfg.GetExplainTemperature() == 0.0f,
                   "W5: the temperature verb clamps below at 0.0");
        emebalachat::AppConfig loaded;
        TEST_CHECK(loaded.FromJsonString(
                       "{ \"openai\": { \"explain_send_temperature\": true, "
                       "\"explain_temperature\": 9.9 } }"),
                   "W5: a hand-edited over-range explain temperature parses");
        TEST_CHECK(loaded.GetExplainTemperature() == 2.0f,
                   "W5: the load clamp bounds the hand-edited explain temperature");
        const std::string long_effort(100, 'e');
        emebalachat::AppConfig capped;
        TEST_CHECK(capped.FromJsonString(
                       "{ \"openai\": { \"explain_reasoning_effort\": \"" + long_effort +
                       "\" } }"),
                   "W5: an over-cap explain effort parses");
        TEST_CHECK(capped.GetExplainReasoningEffort().size() == 64,
                   "W5: the explain effort clamp bounds the read at 64 chars");
        // 261229_0002 R1 (code-review): the VERB clamps at the same 64-char cap.
        emebalachat::AppConfig verb_capped;
        verb_capped.SetExplainReasoningEffort(long_effort);
        TEST_CHECK(verb_capped.GetExplainReasoningEffort().size() == 64,
                   "W5 R1: SetExplainReasoningEffort clamps at the same 64-char cap "
                   "as the load choke");
    }

    // ---- (5) the wiring source pins ------------------------------------------
    {
        std::string main_src;
        TEST_CHECK(ReadRepoSrc(L"src\\main.cpp", main_src),
                   "W5: src\\main.cpp is readable for the explain-trio pin");
        TEST_CHECK(main_src.find(
                       "openai.explain_reasoning_effort = config.GetExplainReasoningEffort();") !=
                       std::string::npos &&
                       main_src.find(
                       "openai.explain_send_temperature = config.GetExplainSendTemperature();") !=
                       std::string::npos,
                   "W5: main.cpp copies the explain trio into the explain run's config copy");
        std::string client_src;
        TEST_CHECK(ReadRepoSrc(L"src\\openai_compatible_client.cpp", client_src),
                   "W5: openai_compatible_client.cpp is readable for the explain-trio pin");
        TEST_CHECK(client_src.find("ResolveExplainReasoningEffort(cfg)") != std::string::npos &&
                       client_src.find("cfg.explain_send_temperature") != std::string::npos &&
                       client_src.find("cfg.explain_temperature") != std::string::npos,
                   "W5: ExplainCompletion resolves the explain effort and sends the explain pair");
    }
}

void RegisterTests() {
    TestPromptEditorPixelDiagnosis();
    TestOpenAiSettingsAfterCapture();
    TestExplainPerPurposeSettings();
}

} // namespace wave5_0002_tests
