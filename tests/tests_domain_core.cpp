// ===========================================================================
// Wave-C (270101): tests_domain_core - core domain executable.
// Owns the core .inc set (every tests/*.inc is included by exactly one
// domain executable) plus the core slice of the legacy inline runner code.
// tests/run_tests.cpp stays the full runner and keeps the complete list.
// ===========================================================================
#include "test_harness.hpp"

#include "req051_capture_retry_tests.inc"
#include "req054_toggle_stem_tests.inc"
#include "test_isolation_pin_test.inc"
#include "ws1_singleword_tests.inc"
#include "paste_ledger_target_revision_tests.inc"
#include "target_revision_tests.inc"
#include "261231_phase1_pipeline_tests.inc" // 261231_P1: pipeline/clipboard Phase-1 fixes (FIX-001..FIX-005)
#include "261231_phase2_config_tests.inc"   // 261231_P2: prompt render, unknown-key carrier, autostart, logging, RTL (FIX-038/050..055/060)
#include "261227_wave5b_tests.inc"
#include "ws2_capture_tests.inc"
#include "ws3_config_i18n_tests.inc"
#include "v107_lang_detect_tests.inc"
#include "v107_linebreak_tests.inc"
#include "system_prompt_tests.inc"
#include "system_prompt_editor_core_tests.inc"
#include "sp4_render_tests.inc"
#include "sp4_app_tests.inc"
#include "p1_u1_tests.inc"
#include "p2_d_tests.inc"
#include "r3_fix_tests.inc"
#include "p2_f_tests.inc"
#include "p2_g_tests.inc"
#include "261123_followup_tests.inc"
#include "270101_os_input_tests.inc"
#include "270101_services_tests.inc"
#include "sampling_i18n_tests.inc"

// Runner meta pins (offscreen-show convention, hidden-desktop wrapper,
// CTest [tag] filter) moved out of tests/run_tests.cpp.
#include "tests_runner_meta.inc"

// Legacy inline runner code for this domain.
#include "domain_core_body.inc"

int main() {
    int prologue_rc = 0;
    if (!emebala_test::RunnerPrologue("Emebalachat C++20 Core Test Suite - tests_domain_core (Wave-C)", nullptr, &prologue_rc)) {
        return prologue_rc;
    }

    RUN_SUITE("TestConfigModule") { TestConfigModule(); }
    RUN_SUITE("TestUnicodeModule") { TestUnicodeModule(); }
    RUN_SUITE("TestUnicodeSharedHelpers") { TestUnicodeSharedHelpers(); }
    RUN_SUITE("TestRef31MigrationPins") { TestRef31MigrationPins(); }
    RUN_SUITE("TestSmartBypassModule") { TestSmartBypassModule(); }
    RUN_SUITE("TestSelfLanguageBypass") { TestSelfLanguageBypass(); }
    RUN_SUITE("TestSoundModule") { TestSoundModule(); }
    RUN_SUITE("TestWin32InputModule") { TestWin32InputModule(); }
    RUN_SUITE("TestWin32InputW1Helpers") { TestWin32InputW1Helpers(); }
    RUN_SUITE("TestR106ClipboardRestoreGuard") { TestR106ClipboardRestoreGuard(); }  // R1-6/R1-20: restore decision ladder + real-clipboard keep-away pins
    RUN_SUITE("TestWorkerB1SendThroughPins") { TestWorkerB1SendThroughPins(); }
    RUN_SUITE("TestClipboardSequencePolling") { TestClipboardSequencePolling(); }
    RUN_SUITE("TestConfigSnapshotThreadSafety") { TestConfigSnapshotThreadSafety(); }
    RUN_SUITE("TestTokenTruncation") { TestTokenTruncation(); }
    RUN_SUITE("TestSelectionReleaseMatrix") { TestSelectionReleaseMatrix(); }
    RUN_SUITE("TestMultiLineBlockFix") { TestMultiLineBlockFix(); }
    RUN_SUITE("TestI18nModule") { TestI18nModule(); }
    RUN_SUITE("TestTtsVoiceSelectionModule") { TestTtsVoiceSelectionModule(); }
    RUN_SUITE("TestHotkeyParsing") { TestHotkeyParsing(); }
    RUN_SUITE("TestPhase6HotkeyWiring") { TestPhase6HotkeyWiring(); }
    RUN_SUITE("TestBoundHotkeyDispatchOrder") { TestBoundHotkeyDispatchOrder(); }
    RUN_SUITE("TestKeyboardHookStateSyncAndDispatch") { TestKeyboardHookStateSyncAndDispatch(); }
    RUN_SUITE("TestMouseHookDebounce") { TestMouseHookDebounce(); }
    RUN_SUITE("TestOffscreenShowConventionPin") { TestOffscreenShowConventionPin(); }
    RUN_SUITE("TestHiddenDesktopWrapperPins") { TestHiddenDesktopWrapperPins(); }  // 261226_0001: hidden-desktop wrapper pins + marker-child probe
    RUN_SUITE("TestRunnerTagFilterPins") { TestRunnerTagFilterPins(); }  // 270101 FIX-075: CTest [tag] filter pins + bogus-tag exit-4 probe
    RUN_SUITE("TestHookLifecyclePolicy") { TestHookLifecyclePolicy(); }
    // R1-14/R1-15b (v0.10.4 sweep, 261029_0001): bounded hook install handshake
    // (no unbounded join / leaked late hook) + the periodic self-heal cadence —
    // pure stepper + structural pins, registered right after the REQ-R14 suite
    // it extends, per the end-of-file pattern.
    RUN_SUITE("TestHookSelfHealResilience") { TestHookSelfHealResilience(); }
    RUN_SUITE("Test261231Phase1Pipeline") { Test261231Phase1Pipeline(); }
    RUN_SUITE("Test261231Phase2Config") { Test261231Phase2Config(); }
    RUN_SUITE("TestImeCompositionGate") { TestImeCompositionGate(); }
    RUN_SUITE("TestShiftEnterGate") { TestShiftEnterGate(); }
    RUN_SUITE("TestLanguageSwitchingMatrix") { TestLanguageSwitchingMatrix(); }
    RUN_SUITE("TestB3LanguageSync") { TestB3LanguageSync(); }
    RUN_SUITE("TestResolveEffectiveTarget") { TestResolveEffectiveTarget(); }
    RUN_SUITE("TestResolveEffectiveSource") { TestResolveEffectiveSource(); }
    RUN_SUITE("TestPhase3LanguageContexts") { TestPhase3LanguageContexts(); }
    RUN_SUITE("TestPhase4SystemDefaults") { TestPhase4SystemDefaults(); }
    RUN_SUITE("TestR6P3MemoryLifecycle") { TestR6P3MemoryLifecycle(); }
    PublishBuiltinLanguageModel(BuiltinLanguageModel::Mt3);
    RUN_SUITE("TestR6P4LanguageRouting") { TestR6P4LanguageRouting(); }
    RUN_SUITE("TestP8bCtrlF9CycleWiring") { TestP8bCtrlF9CycleWiring(); }  // 261116_0003 P8b: engine-filtered Ctrl+F9 wired at both call sites
    RUN_SUITE("TestLanguageAliasCoverage") { TestLanguageAliasCoverage(); }  // 261116_0003 P4: CLDR alias matrix + folding search matcher
    RUN_SUITE("TestP6aMenuSearchLangsStrings") { TestP6aMenuSearchLangsStrings(); }  // 261116_0003 P6a fix round (PR6-02c): MenuSearchLangs per-locale pins
    RUN_SUITE("TestP7LanguageSearchCountStrings") { TestP7LanguageSearchCountStrings(); }  // 261116_0003 P7: the picker engine-chip count phrase, 37 locales
    RUN_SUITE("TestP9b1UserLanguageStrings") { TestP9b1UserLanguageStrings(); }  // 261116_0003 P9b-1: user-language surface strings, 37 locales + ordering pin
    RUN_SUITE("TestP9b3AutoChipStrings") { TestP9b3AutoChipStrings(); }  // 261116_0003 P9b-3 U5: picker AUTO chip label, 37 locales + palette source pins
    RUN_SUITE("TestP6bGhostSuppressionTruthTable") { TestP6bGhostSuppressionTruthTable(); }  // 261116_0003 P6b fix round 2 (PR6-33/PR6-37): behavioural ghost truth table
    RUN_SUITE("TestR6P5P6I18n") { TestR6P5P6I18n(); }
    RUN_SUITE("TestDiagLogger") { TestDiagLogger(); }
    RUN_SUITE("TestReq203LogPrune") { TestReq203LogPrune(); }  // REQ-203: 200MB logs-directory prune engine
    RUN_SUITE("TestPhase5AppClassifier") { TestPhase5AppClassifier(); }
    RUN_SUITE("TestPhase8ConsoleGate") { TestPhase8ConsoleGate(); }
    RUN_SUITE("TestReq027CaretTracker") { TestReq027CaretTracker(); }
    RUN_SUITE("TestReq027OffsetAfterNewline") { TestReq027OffsetAfterNewline(); }
    RUN_SUITE("TestReq027CapabilityProbe") { TestReq027CapabilityProbe(); }
    RUN_SUITE("TestReq034ManualNewlineRecovery") { TestReq034ManualNewlineRecovery(); }
    RUN_SUITE("TestReq034NoLeadingCrlfNormalProgress") { TestReq034NoLeadingCrlfNormalProgress(); }
    RUN_SUITE("TestReq034PasteWindowSuppress") { TestReq034PasteWindowSuppress(); }
    RUN_SUITE("TestReq036MultiBlockNoRetranslation") { TestReq036MultiBlockNoRetranslation(); }
    RUN_SUITE("TestReqF1FirstCharResidue") { TestReqF1FirstCharResidue(); }
    RUN_SUITE("TestReqF2Category0Accumulation") { TestReqF2Category0Accumulation(); }
    RUN_SUITE("TestReqF5EmptyCaptureEnterPromotion") { TestReqF5EmptyCaptureEnterPromotion(); }
    RUN_SUITE("TestReqF6LedgerH1AbortPreserve") { TestReqF6LedgerH1AbortPreserve(); }
    RUN_SUITE("TestReqF3BlockSliceCurrentBlockOnly") { TestReqF3BlockSliceCurrentBlockOnly(); }
    RUN_SUITE("TestCaptureSliceBeforeGuard") { TestCaptureSliceBeforeGuard(); }  // session 260913_0001 (slice-before-guard seam)
    RUN_SUITE("TestSelectAllRescueGate") { TestSelectAllRescueGate(); }  // session 260913_0002 (BUG-002 SelectAll rescue gate)
    RUN_SUITE("TestRescueSaturatedKReanchor") { TestRescueSaturatedKReanchor(); }  // session 260913_0002 (BUG-003 rescue saturated-K re-anchor)
    RUN_SUITE("TestReq041DeadLedgerKCap") { TestReq041DeadLedgerKCap(); }  // session 260917 (REQ-041: dead-ledger NoMatch K-cap, Reddit 재번역 차단)
    RUN_SUITE("TestReq042TailUnchangedShortCircuit") { TestReq042TailUnchangedShortCircuit(); }  // session 260917_0002 (REQ-042: tail-unchanged short-circuit + under-slice notice)
    RUN_SUITE("TestBug004PostPasteCollapseGate") { TestBug004PostPasteCollapseGate(); }  // session 260913_0002 (BUG-004 F2 post-paste collapse gate)
    RUN_SUITE("TestBug005RescueSendThroughConsumeGate") { TestBug005RescueSendThroughConsumeGate(); }  // session 260914_0001 (BUG-005 send-through selection-consume gate)
    RUN_SUITE("TestBug005S0GoldenDecisionTables") { TestBug005S0GoldenDecisionTables(); }  // session 260914_0001 (S0 golden freeze: capture->slice->paste->release decision tables)
    RUN_SUITE("TestLedgerCanonicalForm") { TestLedgerCanonicalForm(); }  // session 260914_0001 (S2 ledger canonical form: ProseMirror normalization hostile matrix)
    RUN_SUITE("TestReqF7ClipboardRestore") { TestReqF7ClipboardRestore(); }
    RUN_SUITE("TestReq039ChatWindowEnterCapture") { TestReq039ChatWindowEnterCapture(); }
    RUN_SUITE("TestBidiUtils") { TestBidiUtils(); }
    RUN_SUITE("TestReq038B2RegistryBcp47") { TestReq038B2RegistryBcp47(); }
    RUN_SUITE("TestReq037LocaleMapping") { TestReq037LocaleMapping(); }
    RUN_SUITE("TestReq040SystemDefaults37") { TestReq040SystemDefaults37(); }
    RUN_SUITE("TestReq003PiiGating") { TestReq003PiiGating(); }  // REQ-003: diag_log_content PII logging gate
    RUN_SUITE("TestReq201LogOptIn") { TestReq201LogOptIn(); }  // REQ-201: diag_log_enabled master switch
    RUN_SUITE("TestReq208PrivacyNoticeGate") { TestReq208PrivacyNoticeGate(); }  // REQ-208/T3: privacy_notice_shown flag + blocking gate seam
    // REQ-044 P4-5: i18n field-order structural defense (X-macro + Korean
    // designated-initializer pilot) — registered after the P4-4 verbatim suite.
    RUN_SUITE("TestReq044I18nFieldOrder") { TestReq044I18nFieldOrder(); }
    // REQ-051 (session 260921, symptoms A+B): the capture retry policy (drag
    // 3-attempt cycle through the shared CopyChordWithSettledRetry driver +
    // the Enter dropped-chord streak surfacing) and the local transient
    // engine retry policy (one identical-input retry inside the 30 s budget,
    // never a newly-cloud send). Registered after the REQ-050 cluster, per
    // the end-of-file pattern.
    RUN_SUITE("TestReq051CaptureRetryPolicy") { TestReq051CaptureRetryPolicy(); }
    // 261111_0001 (v0.10.7) U3: E1/E2/E9 + ISSUE-013 - the Shift+Enter
    // LineBreakTracker contract, the 262144/16384 ceiling matrix
    // (261121_0001 U-E raise), and the
    // system-metric drag threshold. Registered with the REQ-052/053 cluster
    // (same win32_input/mouse_hook surface). The entry feeds the shared
    // TEST_CHECK counters itself; the local only receives the suite delta
    // (adding it to g_failed_count would double-count).
    int v107_linebreak_failures = 0;
    RUN_SUITE("RunV107LineBreakTests") { RunV107LineBreakTests(v107_linebreak_failures); }
    // REQ-054: the tray user-model stem preservation contract (optional stem
    // argument; hook hotkey paths omit it, refresh_tray passes it engaged).
    // Registered after the REQ-053 cluster, per the end-of-file pattern.
    RUN_SUITE("TestReq054ToggleStemPreserve") { TestReq054ToggleStemPreserve(); }
    // Plan-B (REQ-B007) B-T7: the Chat-side test-isolation scan pin — the
    // tests/ tree (this binary's own sources) must reference the Listener app
    // image / spawn it nowhere (tools/e2e is excluded by design §7.2 as
    // documented opt-in harnesses). End-of-file registration (the suite lives
    // in an end-of-file .inc after ResolveRepoFile), per the end-of-file
    // pattern.
    RUN_SUITE("TestChatTestIsolationPin") { TestChatTestIsolationPin(); }
    // 261128_0001 (sampling-i18n): the 18 new StringIds' tables/counts/tokens
    // + no-missing-locale record — registered with the 261128_0001 cluster.
    RUN_SUITE("TestSamplingI18n") { TestSamplingI18n(); }
    // 261108_0002 (v0.10.6) WS1: the single-word prompt/detection root causes —
    // the ASCII English fallback, the clean AUTO-source prompt form, and the
    // config.cpp / smart_bypass.cpp source pins. Registered at the end of
    // main() (the source-pin leg needs ResolveRepoFile), per the end-of-file
    // pattern.
    RUN_SUITE("TestWs1SingleWordDetection") { TestWs1SingleWordDetection(); }
    RUN_SUITE("TestWs1SingleWordPrompts") { TestWs1SingleWordPrompts(); }
    RUN_SUITE("TestWs1SingleWordSourcePins") { TestWs1SingleWordSourcePins(); }
    RUN_SUITE("target_revision_tests::RegisterTests") { target_revision_tests::RegisterTests(); }
    RUN_SUITE("paste_ledger_target_revision_tests::RegisterTests") { paste_ledger_target_revision_tests::RegisterTests(); }
    // 261108_0002 (v0.10.6) WS2: the "appended sentences stay untranslated"
    // bundle — the same-line splitter, the script-mask drift pins, the
    // tail-level bypass composition, and the worker.cpp wiring pins.
    // Registered after the WS1 cluster (both read the worker/capture surface).
    RUN_SUITE("TestWs2SameLinePrefixSplitter") { TestWs2SameLinePrefixSplitter(); }
    RUN_SUITE("TestWs2ScriptMaskParity") { TestWs2ScriptMaskParity(); }
    RUN_SUITE("TestWs2TailTrimAndBypassComposition") { TestWs2TailTrimAndBypassComposition(); }
    RUN_SUITE("TestWs2LedgerReanchorPrefixEdge") { TestWs2LedgerReanchorPrefixEdge(); }
    RUN_SUITE("TestWs2WorkerWiringPins") { TestWs2WorkerWiringPins(); }
    // 261108_0002 (v0.10.6) WS3: the floating back-translation verification UI
    // — the config field + source-language ladder + the four new StringIds +
    // the tray toggle, then the card itself (size/timer/placement/labels/
    // marshal seam/structural pins). Registered after the WS2 cluster.
    RUN_SUITE("TestWs3ConfigI18n") { TestWs3ConfigI18n(); }
    // 261111_0001 (v0.10.7) U2: dominant-script language detection (see the
    // include comment above). Registered after the WS cluster it complements.
    int v107_lang_detect_failures = 0;
    RUN_SUITE("RunV107LangDetectTests") { RunV107LangDetectTests(v107_lang_detect_failures); }

    // 261122_0002 P1-U1: FUP-01 console Enter exclusion + FUP-07 epoch-guarded
    // K + D3 terminal classes.
    RUN_SUITE("TestP1U1V10FHotfixes") { TestP1U1V10FHotfixes(); }

    // 261122_0002 P2-D: worker/input pipeline fixes.
    RUN_SUITE("TestP2DV10FWorkerPipeline") { TestP2DV10FWorkerPipeline(); }

    // 261122_0002 round-1 FIX-UNIT R3: worker/hook/config fix pins.
    RUN_SUITE("r3_fix_tests::R3RegisterTests") { r3_fix_tests::R3RegisterTests(); }

    // V10F P2-F: unified cancel / ctx / history / L4.
    RUN_SUITE("TestP2FV10FMainReadingUnification") { TestP2FV10FMainReadingUnification(); }

    // 261122_0002 P2-G: L2-B history ring + editor window plan + RISK-04 poll
    // refresh.
    RUN_SUITE("p2_g_tests::P2GRegisterTests") { p2_g_tests::P2GRegisterTests(); }

    // 261123_0001 (v0.10.10 rebuild-2 follow-ups): the Bug A route decision
    // table, the Bug B fresh-create OS-seed temp-dir pins, and the Bug C i18n
    // wiring pins. Registered after R4: the suite is self-contained (its own
    // temp dir, locale save/restore) and touches no shared translation state.
    RUN_SUITE("Test261123UserGgufMissingRoute") { Test261123UserGgufMissingRoute(); }
    RUN_SUITE("Test261123FreshCreateOsSeed") { Test261123FreshCreateOsSeed(); }
    RUN_SUITE("Test261123I18nWiringPins") { Test261123I18nWiringPins(); }
    // 261123_0001 R2 (fix F-06): the Bug A two-latch WIRING pin (source scan of
    // src/main.cpp: one arm site, in the file-present arm, after the post; the
    // drain handler never clears it). Read-only, so registration order is free.
    RUN_SUITE("Test261123BugATwoLatchSourcePins") { Test261123BugATwoLatchSourcePins(); }

    // 261123_0001 ctx-pilot (Unit-Tests wave): the translation-context builder
    // behavior, the local_context_enabled round trip, the SettingsLocalContext
    // i18n wiring, and the hub row pins. Registered LAST: the builder suite
    // drives the shared translation-history ring and clears it on entry AND
    // exit (the same residue discipline that put R4 last), and the other three
    // suites are self-contained.
    RUN_SUITE("Test261123LocalContextBuilder") { Test261123LocalContextBuilder(); }
    RUN_SUITE("Test261123LocalContextConfigRoundtrip") { Test261123LocalContextConfigRoundtrip(); }
    RUN_SUITE("Test261123LocalContextI18nWiring") { Test261123LocalContextI18nWiring(); }
    RUN_SUITE("Test261123HubLocalContextRowPins") { Test261123HubLocalContextRowPins(); }

    // 261203_0001 SP-1: the Option 2 system-prompt config/inheritance core.
    // Self-contained (in-memory AppConfig fixtures only, no shared state, no
    // child processes), so it rides after the M1 suites and before the
    // process-spawning M1-09 suite that stays registered last.
    RUN_SUITE("system_prompt_tests::TestSystemPromptPresetConfigCore") { system_prompt_tests::TestSystemPromptPresetConfigCore(); }
    RUN_SUITE("system_prompt_tests::TestSystemPromptConfigCore") { system_prompt_tests::TestSystemPromptConfigCore(); }
    RUN_SUITE("system_prompt_editor_core_tests::TestSystemPromptEditorCore") { system_prompt_editor_core_tests::TestSystemPromptEditorCore(); }
    RUN_SUITE("sp4_render_tests::TestSp4Render") { sp4_render_tests::TestSp4Render(); }
    RUN_SUITE("sp4_app_tests::TestSp4App") { sp4_app_tests::TestSp4App(); }

    // 261227 5B: Wave 5 i18n StringId pins (3 remaining hardcoded labels).
    RUN_SUITE("wave5b_tests::RegisterTests") { wave5b_tests::RegisterTests(); }
    RUN_SUITE("os_input_tests::RunOsInputSuite") { os_input_tests::RunOsInputSuite(); }
    RUN_SUITE("services_tests::RunServicesSuite") { services_tests::RunServicesSuite(); }

    return emebala_test::RunnerEpilogue();
}
