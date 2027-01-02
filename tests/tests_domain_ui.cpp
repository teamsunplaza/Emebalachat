// ===========================================================================
// Wave-C (270101): tests_domain_ui - ui domain executable.
// Owns the ui .inc set (every tests/*.inc is included by exactly one
// domain executable) plus the ui slice of the legacy inline runner code.
// tests/run_tests.cpp stays the full runner and keeps the complete list.
// ===========================================================================
#include "test_harness.hpp"

#include "req052_ui_fixes_tests.inc"
#include "req053_ui_audit_tests.inc"
#include "hub_language_pair_tests.inc"
#include "owned_picker_input_guard_tests.inc"
#include "palette_user_language_tests.inc"
#include "tooltip_locale_repaint_tests.inc"
#include "tray_command_identity_tests.inc"
#include "tray_display_snapshot_tests.inc"
#include "261226_f9_active_desync_tests.inc"
#include "261226_unit_c_polish_tests.inc" // 261226_0001 Wave 0.2 Unit C: v0.10.14 P0 polish suite
#include "261226_unit_d2_tests.inc" // 261226_0001 Wave 1 follow-up Unit D2
#include "explain_spec_tests.inc" // 261226_0001 Wave 2 Unit E: SPEC-BLIND Explain contracts
#include "explain_feature_tests.inc" // 261226_0001 Wave 2 Unit E: Explain feature suite
#include "261229_w6_vision_explain_tests.inc" // 261229 W6: vision explain (image drag on a vision model)
#include "261229_b_image_capture_tests.inc" // 261229_0003 B (U6): clipboard-image capture leg for vision explain
#include "261230_screen_capture_tests.inc" // 261230: screen-region pixel capture fallback for Explain
#include "261226_fix4_popover_tests.inc" // 261226_0001 F3b: Explain popover redesign tests
#include "261229_b_u7_image_consent_tests.inc" // 261229_0003 B (U7/U5): image-consent popover + vision taxonomy + OpenAI chrome pins
#include "261231_image_flow_fixes_tests.inc" // 261231: footer CTA overlap, one-time image consent, Group element gate
#include "261231_phase1_capture_tests.inc"  // 261231_P1: explain-capture privacy + hotkey restore (FIX-010/011)
#include "261231_phase2_ui_tests.inc"       // 261231_P2: chrome buffer hardening, overlay pixel gates, loopback transport (FIX-041/061/062/063)
#include "261227_motion_tests.inc"
#include "261227_wave2_tests.inc"
#include "261227_wave3_tests.inc"
#include "ws3_tooltip_tests.inc"
#include "v107_drag_tooltip_tests.inc"
#include "p5_language_picker_tests.inc"
#include "p6_ui_language_picker_tests.inc"
#include "p9a_user_languages_tests.inc"
#include "p9b2_user_language_menu_tests.inc"
#include "p9b3_user_language_dialog_tests.inc"
#include "system_prompt_ui_tests.inc"
#include "261229_0002_wave5_tests.inc"
#include "261226_unit_f4_tests.inc"
#include "261226_fix6_tutorial_tests.inc"
#include "261226_fix5b_tutorial_rewatch_tests.inc"
#include "261205_0002_heart_links_tests.inc"
#include "p1_u5_tests.inc"
#include "p1_u2_tests.inc"
#include "p2_c_tests.inc"
#include "p2_e_tests.inc"
#include "p3_c1_tests.inc"
#include "p3_c2_tests.inc"
#include "p3_c3_tests.inc"
#include "p3_c4_tests.inc"
#include "p3_c6_tests.inc"
#include "r4_fix_tests.inc"
#include "270101_ui_tests.inc"
#include "270101b_uia_tests.inc"
#include "261128_fix_r1_remaining_tests.inc"
#include "261128_fix_r1_engine_identity_tests.inc"
#include "theme_contrast_tests.inc"
#include "261128_main_runtime_tests.inc"
#include "261128_hub_functional_tests.inc"
#include "261128_hub_interaction_tests.inc"
#include "261128_fix_r1_hub_tests.inc"
#include "261128_fix_r2_ui_privacy_tests.inc"
#include "261128_chrome_foundation_tests.inc"
#include "261128_settings_tray_chrome_tests.inc"
#include "261128_core_dialog_chrome_tests.inc"
#include "261128_remaining_dialog_chrome_tests.inc"
#include "261129_native_color_fix_tests.inc"
#include "settings_hub_visibility_tests.inc"
#include "settings_hub_layout_i18n_tests.inc"
#include "settings_hub_theme_safety_tests.inc"
#include "261129_gguf_activation_tests.inc"

// Legacy inline runner code for this domain.
#include "domain_ui_body.inc"

int main() {
    int prologue_rc = 0;
    if (!emebala_test::RunnerPrologue("Emebalachat C++20 Core Test Suite - tests_domain_ui (Wave-C)", nullptr, &prologue_rc)) {
        return prologue_rc;
    }

    RUN_SUITE("TestRef36LayeredRendererPins") { TestRef36LayeredRendererPins(); }  // REF-3.6: shared renderer ownership + null-degradation + GDI-leak pins
    RUN_SUITE("TestW5C1C2BrushMeasurePins") { TestW5C1C2BrushMeasurePins(); }  // W5/C1+C2: tooltip/about scratch-brush + measured-layout cache structure pins
    RUN_SUITE("TestW6C3TrayIconFrameSelection") { TestW6C3TrayIconFrameSelection(); }  // W6/C3: tray DP-1 largest-frame selection (functional) + decoder-ownership structure pins
    RUN_SUITE("TestBadgeDynamicSizing") { TestBadgeDynamicSizing(); }
    RUN_SUITE("TestTransientDragPairBadgeGuard") { TestTransientDragPairBadgeGuard(); }
    RUN_SUITE("TestDragToTranslateComponents") { TestDragToTranslateComponents(); }
    RUN_SUITE("TestDragIconClickShowsTooltip") { TestDragIconClickShowsTooltip(); }
    RUN_SUITE("TestDragIconClickClipboardEarlyReturn") { TestDragIconClickClipboardEarlyReturn(); }
    RUN_SUITE("TestUIMarshaling") { TestUIMarshaling(); }
    RUN_SUITE("TestDpiMixedScaling") { TestDpiMixedScaling(); }
    // 261128_0001 fix round 1 (R1-04/R1-05): the non-vacuous halo geometry
    // pins, registered next to the mixed-DPI window-extent suite they extend.
    RUN_SUITE("TestBadgeHaloGeometryPins") { TestBadgeHaloGeometryPins(); }
    // R1-21 (v0.10.4 sweep, 261029_0001): monitor-topology re-clamp for the
    // floating badge (undock/unplug no longer strands it off-screen). Registered
    // right after the REQ-R15 DPI suite whose clamp policy it composes with.
    RUN_SUITE("TestR121BadgeDisplayChangeReclamp") { TestR121BadgeDisplayChangeReclamp(); }
    // 261226_0001 Wave 0 Unit A: F9 effective-active desync (RC-1..RC-5).
    RUN_SUITE("TestEffectiveBadgeStatusTruthTable") { TestEffectiveBadgeStatusTruthTable(); }
    RUN_SUITE("TestBadgeStatusReorderingAndOverlap") { TestBadgeStatusReorderingAndOverlap(); }
    RUN_SUITE("TestTrayFxLatestActiveState") { TestTrayFxLatestActiveState(); }
    RUN_SUITE("TestKeyboardHookReinstallRecoveryFromFailedStart") { TestKeyboardHookReinstallRecoveryFromFailedStart(); }
    RUN_SUITE("TestToggleRepeatFilter") { TestToggleRepeatFilter(); }
    RUN_SUITE("TestStartupHookFailureUiState") { TestStartupHookFailureUiState(); }
    // 261226_0001 Wave 0.2 Unit C: v0.10.14 P0 flagship polish (pulse, chip,
    // sandbox, OpenAI 400 strip state, i18n sentinel pins).
    RUN_SUITE("TestSmartBypassPulseTriggerMap") { TestSmartBypassPulseTriggerMap(); }
    RUN_SUITE("TestTooltipProvenanceChipAndBilingualCopy") { TestTooltipProvenanceChipAndBilingualCopy(); }
    RUN_SUITE("TestFirstRunSandboxOneShot") { TestFirstRunSandboxOneShot(); }
    RUN_SUITE("TestOpenAiParamStripState") { TestOpenAiParamStripState(); }
    RUN_SUITE("TestUnitCPolishI18nSentinelPins") { TestUnitCPolishI18nSentinelPins(); }
    RUN_SUITE("TestUnitCWireBypassPulseAndStripEvent") { TestUnitCWireBypassPulseAndStripEvent(); }  // 261226_0001 Wave 0.2 follow-up: typing-pulse + 400-strip event wire
    RUN_SUITE("TestUnitCRemediationPins") { TestUnitCRemediationPins(); }  // 261226_0001 Wave 0.2 review remediation (3-seat): wrappers + hardening pins
    RUN_SUITE("unit_d2_tests::TestBadgeVisiblePersistence") { unit_d2_tests::TestBadgeVisiblePersistence(); }
    RUN_SUITE("unit_d2_tests::TestUnitD2I18n") { unit_d2_tests::TestUnitD2I18n(); }
    // 261226_0001 Wave 2 Unit E (T2-Explain): the spec-blind pure contracts
    // and the Explain feature suite.
    RUN_SUITE("TestExplainDragBarLayoutAndConstants") { TestExplainDragBarLayoutAndConstants(); }
    RUN_SUITE("TestExplainDragBarHitTesting") { TestExplainDragBarHitTesting(); }
    RUN_SUITE("TestExplainEligibility") { TestExplainEligibility(); }
    RUN_SUITE("TestExplainRouteResolution") { TestExplainRouteResolution(); }
    RUN_SUITE("TestExplainCloudInputCap") { TestExplainCloudInputCap(); }
    RUN_SUITE("TestExplainSecretShapeDetection") { TestExplainSecretShapeDetection(); }
    RUN_SUITE("TestExplainRestrictedMarkdownPlan") { TestExplainRestrictedMarkdownPlan(); }
    RUN_SUITE("TestExplainPopoverLayout") { TestExplainPopoverLayout(); }
    RUN_SUITE("TestExplainFeatureSuite") { TestExplainFeatureSuite(); }
    // 261229 W6: vision explain — a dropped image rides the explain consent
    // gates when the configured explain model advertises vision.
    RUN_SUITE("Test261229W6VisionExplainSuite") { Test261229W6VisionExplainSuite(); }
    // 261229_0003 B (U6): the clipboard-image capture leg — normalize a
    // CF_PNG/DIB/BITMAP capture to PNG in memory and stage it on the same
    // attach channel (consent ordering untouched).
    RUN_SUITE("Test261229BImageCaptureSuite") { Test261229BImageCaptureSuite(); }
    // 261229_0003 B (U7/U5): the clipboard-image consent popover, vision
    // taxonomy, mirror StringId swap and the OpenAI-window theme/capture pins.
    RUN_SUITE("Test261229BU7ImageConsentSuite") { Test261229BU7ImageConsentSuite(); }
    // 261231: the ImageConsent footer CTA overdraw fix, the persisted
    // one-time image consent, and the UIA Group element gate.
    RUN_SUITE("Test261231ImageFlowFixes") { Test261231ImageFlowFixes(); }
    RUN_SUITE("Test261230ScreenRegionCapture") { Test261230ScreenRegionCapture(); }
    RUN_SUITE("Test261231Phase1Capture") { Test261231Phase1Capture(); }
    RUN_SUITE("Test261231Phase2Ui") { Test261231Phase2Ui(); }
    // 261230 (vision trust): the three-way vision probe outcome and the
    // Unknown trust confirm (never a hard refusal on an unconfirmed catalog).
    RUN_SUITE("Test261230VisionTrust") { Test261230VisionTrust(); }
    // 261226_0001 F3b: designer Explain-popover redesign plans + narrow
    // footer-fit proof + headless frame capture (test_out PNGs).
    RUN_SUITE("TestExplainPopoverRedesignPlan") { TestExplainPopoverRedesignPlan(); }
    RUN_SUITE("TestExplainPopoverNarrowFooterFit") { TestExplainPopoverNarrowFooterFit(); }
    RUN_SUITE("TestExplainPopoverFrameCapture") { TestExplainPopoverFrameCapture(); }
    RUN_SUITE("TestUnitF4ExplainPrompt") { TestUnitF4ExplainPrompt(); }
    RUN_SUITE("TestBatch2VersionScrollAbout") { TestBatch2VersionScrollAbout(); }
    RUN_SUITE("TestB1TooltipStaleness") { TestB1TooltipStaleness(); }
    PublishBuiltinLanguageModel(BuiltinLanguageModel::Mt3);
    RUN_SUITE("TestP5LanguagePicker") { TestP5LanguagePicker(); }  // 261116_0003 P5: searchable picker pure logic (+ no-window proof)
    RUN_SUITE("TestP6UiLanguagePicker") { TestP6UiLanguagePicker(); }  // 261119_0001 P6-U1..U5: UI-locale picker (pool + mode + window + tray + dispatch)
    RUN_SUITE("TestP9aUserLanguages") { TestP9aUserLanguages(); }  // 261116_0003 P9a: user languages + capability probe (core)
    RUN_SUITE("TestP9b2UserLanguageMenu") { TestP9b2UserLanguageMenu(); }  // 261116_0003 P9b-2: the "내 언어" group on the six menu surfaces
    RUN_SUITE("TestP9b3UserLanguageWriteSurface") { TestP9b3UserLanguageWriteSurface(); }  // 261116_0003 P9b-3 U1: user-language config write surface
    RUN_SUITE("TestP9b3UserLanguageDialog") { TestP9b3UserLanguageDialog(); }  // 261116_0003 P9b-3 U2: add-language dialog (template/refusal/derivation/bidi/fold)
    RUN_SUITE("TestFrW4cDialogDpiAndStatusPins") { TestFrW4cDialogDpiAndStatusPins(); }  // 261227 FR-W4-3: GGUF toast + three-dialog DPI font/dedupe/HC clamp
    RUN_SUITE("TestP9b3UserLanguageProbeRunner") { TestP9b3UserLanguageProbeRunner(); }  // 261116_0003 P9b-3 U3: capability-probe runner + first-use trigger (fake seam, no network)
    RUN_SUITE("TestP9b3UserLanguageManagerDialog") { TestP9b3UserLanguageManagerDialog(); }  // 261116_0003 P9b-3 U4b: manager dialog (row/rows/verb/outcome folds + template byte-walk, no window)
    RUN_SUITE("TestP9b3UserLanguageBadgeRows") { TestP9b3UserLanguageBadgeRows(); }  // 261116_0003 P9b-3 U4a: probe badge on the six menu surfaces + the two tray dialog rows (fold + structural pins)
    RUN_SUITE("TestP6cLanguagePaletteWiring") { TestP6cLanguagePaletteWiring(); }  // 261116_0003 P6c (PR6-32/PR6-35): picker consumer + per-surface latch + tooltip resolver
    RUN_SUITE("TestReq038B5AboutRtl") { TestReq038B5AboutRtl(); }
    RUN_SUITE("TestUiRemediationSourcePins") { TestUiRemediationSourcePins(); }  // 261207_0001: UI remediation refresh/raw-stem/U7/disclosure pins
    // v0.10.5 3-theme UI (session 261104_0001): per-locale theme coverage pin
    // (36 tables carry the 4 designators, English keeps the struct defaults).
    RUN_SUITE("TestThemeI18nCoverage") { TestThemeI18nCoverage(); }
    // REQ-045 P4-8 (item 1): engine-unavailable modal — structural pins
    // proving the helper, the CheckComponents call site, and the SEC-ADJ
    // (0,0) marshal exist in main.cpp. Registered after the P4-5 suites.
    RUN_SUITE("TestReq045EngineUnavailableModal") { TestReq045EngineUnavailableModal(); }
    RUN_SUITE("TestReq046TrayMenuStructure") { TestReq046TrayMenuStructure(); }
    // REQ-052 (UI defect bundle): the pure header planner, the tooltip/badge/
    // about structural pins, and the pen/touch injection filter. Registered
    // after the U-1 suites, per the end-of-file pattern.
    RUN_SUITE("TestReq052HeaderTargetButtonPlan") { TestReq052HeaderTargetButtonPlan(); }
    RUN_SUITE("TestReq052TooltipHeaderPins") { TestReq052TooltipHeaderPins(); }
    RUN_SUITE("TestReq052BadgeDpiDragReRender") { TestReq052BadgeDpiDragReRender(); }
    RUN_SUITE("TestReq052BadgeDragThresholdFallback") { TestReq052BadgeDragThresholdFallback(); }
    RUN_SUITE("TestReq052BadgeSingleClickUsesDoubleClickTime") { TestReq052BadgeSingleClickUsesDoubleClickTime(); }
    RUN_SUITE("TestReq052AboutWindowFixes") { TestReq052AboutWindowFixes(); }
    RUN_SUITE("TestReq052TouchFilterPredicate") { TestReq052TouchFilterPredicate(); }
    // REQ-053 (UI audit fix bundle A1-A8): the tray debounce state machine,
    // the About feature-block planner, the badge DPI/device-lost pins, the
    // tooltip focus restore, the OpenAI/GGUF button pins, and the sound queue
    // policy. Registered after the REQ-052 cluster, per the end-of-file
    // pattern.
    RUN_SUITE("TestReq053TrayToggleDebounce") { TestReq053TrayToggleDebounce(); }
    RUN_SUITE("TestReq053AboutFeatureLayout") { TestReq053AboutFeatureLayout(); }
    RUN_SUITE("TestReq053BadgeDpiChangedPins") { TestReq053BadgeDpiChangedPins(); }
    RUN_SUITE("TestReq053DeviceLostRecovery") { TestReq053DeviceLostRecovery(); }
    RUN_SUITE("TestReq053TooltipFocusRestorePins") { TestReq053TooltipFocusRestorePins(); }
    RUN_SUITE("TestReq053OpenAiButtonDisablePins") { TestReq053OpenAiButtonDisablePins(); }
    RUN_SUITE("TestReq053GgufButtonSyncPins") { TestReq053GgufButtonSyncPins(); }
    RUN_SUITE("TestReq053SoundQueuePolicy") { TestReq053SoundQueuePolicy(); }
    // 261128_0001 fix round 1 REMAINING rows (R1-09 authorities / R1-13 /
    // R1-22 N2-N3 / R1-23): the cross-surface wiring suite.
    RUN_SUITE("fix_r1_remaining_tests::TestFixR1Remaining") { fix_r1_remaining_tests::TestFixR1Remaining(); }
    // 261128_0001 fix round 1 (R1-19): the exact canonical chat-client
    // identity gate (engine_host_registry::IsChatClientId + host_main
    // delegation) — registered with the fix-round-1 cluster.
    RUN_SUITE("fix_r1_engine_identity_tests::TestFixR1EngineIdentity") { fix_r1_engine_identity_tests::TestFixR1EngineIdentity(); }
    // 261128_0001 fix round 1 (R1-11): the theme-token contrast gate.
    RUN_SUITE("theme_contrast_tests::TestThemeContrastFormulaSelfPin") { theme_contrast_tests::TestThemeContrastFormulaSelfPin(); }
    RUN_SUITE("theme_contrast_tests::TestThemeContrastSurfaceLadder") { theme_contrast_tests::TestThemeContrastSurfaceLadder(); }
    // 261129_0200 Proposal B unit 1 (T0): the v3 extended tokens + the
    // hub-only ThemeChromeStyle differentiation gates.
    RUN_SUITE("theme_contrast_tests::TestThemeContrastExtendedTokens") { theme_contrast_tests::TestThemeContrastExtendedTokens(); }
    RUN_SUITE("theme_contrast_tests::TestThemeChromeStyleDifferentiation") { theme_contrast_tests::TestThemeChromeStyleDifferentiation(); }
    // 261128_0001 (main-runtime): the src/main.cpp wiring suite — bridges A/B,
    // policy sync, hotkey reapply, reset gate. Registered last in the
    // 261128_0001 cluster (it source-pins the runtime wiring the cluster's
    // authorities feed).
    RUN_SUITE("TestMainRuntimeWiring") { TestMainRuntimeWiring(); }
    // 261128_0001 (hub-functional): the settings-hub suite — preset/engine
    // fold behavior + window/template pins. Follows the main-runtime call so
    // the shared helpers its .inc reuses are already declared.
    RUN_SUITE("TestHubFunctional") { TestHubFunctional(); }
    // 261128_0001 (hub-interaction): key capture / theme preview / interaction
    // pins. Follows the hub-functional call so the shared helpers its .inc
    // reuses are already declared.
    RUN_SUITE("TestHubInteraction") { TestHubInteraction(); }
    // 261128_0001 fix-r1 (R1-01/R1-02/R1-08/R1-14/R1-22 N4): the hub pump
    // prefilter / capture-swallow / sampling-status behavioral suite (REAL
    // hidden hub + the exported prefilter; LOCALAPPDATA staged for the policy
    // store). Follows the hub-interaction call so the shared helpers its .inc
    // reuses are already declared.
    RUN_SUITE("TestFixR1Hub") { TestFixR1Hub(); }
    // 261128_0001 fix round 2 (R2-01/R2-05): the refusal is now REVEALED on the
    // page that owns kIdSamplingStatus (tab strip switched + error text focused,
    // no modal, nothing applied) and the apply path pushes diag::
    // SetContentLogging/SetEnabled from the saved draft before any write, so a
    // withdrawn content consent takes effect in-session. Behavioral over the
    // REAL hidden hub + the pure ladder; registered right after the fix-r1 hub
    // suite it extends (same .inc-cluster ordering rule).
    RUN_SUITE("TestFixR2UiPrivacy") { TestFixR2UiPrivacy(); }
    // 261128_0001 (chrome-foundation): manifest/RC/link pins + window_chrome
    // gate helpers. Registered right after the 261128_0001 cluster (self-
    // contained: repository reads + constexpr gates + process-local uxtheme
    // ordinal smokes; creates no window).
    RUN_SUITE("TestChromeFoundation") { TestChromeFoundation(); }
    // 261128_0001 (settings-tray chrome): right after the foundation call so
    // the window_chrome helpers its .inc reuses are already declared.
    RUN_SUITE("TestSettingsTrayChrome") { TestSettingsTrayChrome(); }
    // 261128_0001 (core-dialog chrome): palette + OpenAI settings + GGUF
    // manager wiring pins, right after the settings-tray chrome call so the
    // window_chrome helpers its .inc reuses are already declared.
    RUN_SUITE("TestCoreDialogChrome") { TestCoreDialogChrome(); }
    // 261128_0001 (remaining-dialog chrome): engine-host settings + add-user-
    // language + user-language manager + model-download + translation editor
    // wiring pins, right after the core-dialog chrome call so the window_chrome
    // helpers its .inc reuses are already declared.
    RUN_SUITE("TestRemainingDialogChrome") { TestRemainingDialogChrome(); }
    // 261129_0001 (native-color fix): right after the chrome cluster — the
    // child-aware HandleCtlColor + classic BUTTON/COMBOBOX carve-out
    // behavior, negative contrast baselines and the real hidden-hub render
    // regression (3 themes).
    RUN_SUITE("TestNativeColorFix") { TestNativeColorFix(); }
    // 261129_0200 (Proposal B unit 2): the settings-hub page-host /
    // visibility suite (T1 #1-#3) and the measured-layout + 89-locale gate
    // (T1 #4) — right after the hub render regression so the real-hub seams
    // (CreateSettingsHubForTest + action guard) stay grouped.
    RUN_SUITE("TestSettingsHubVisibility") { TestSettingsHubVisibility(); }
    RUN_SUITE("TestSettingsHubLayoutI18n") { TestSettingsHubLayoutI18n(); }
    RUN_SUITE("TestSettingsHubThemeSafety") { TestSettingsHubThemeSafety(); }
    // U-J (R1-22, session 261029_0001, v0.10.4 sweep): Wave A convenience
    // quick wins — W1 tray tip / status-row composition + szTip budget, W2 the
    // shared swap planner, W3 the cycle-confirmation wiring pins, W5 the
    // hotkey display formatter. Registered at the end of main(): the
    // structural pins read tray.cpp/main.cpp from the test CWD, per the
    // end-of-file pattern.
    RUN_SUITE("TestUJQuickWins") { TestUJQuickWins(); }
    RUN_SUITE("hub_language_pair_tests::TestControlsAndRoles") { hub_language_pair_tests::TestControlsAndRoles(); }
    RUN_SUITE("hub_language_pair_tests::TestEnginePreviewAndDraftFold") { hub_language_pair_tests::TestEnginePreviewAndDraftFold(); }
    RUN_SUITE("hub_language_pair_tests::TestLanguageRefreshPreservesDrafts") { hub_language_pair_tests::TestLanguageRefreshPreservesDrafts(); }
    RUN_SUITE("hub_language_pair_tests::TestLocaleRelocalization") { hub_language_pair_tests::TestLocaleRelocalization(); }
    RUN_SUITE("TestOwnedPickerInputGuard") { TestOwnedPickerInputGuard(); }
    RUN_SUITE("TestPaletteUserLanguageRows") { TestPaletteUserLanguageRows(); }
    RUN_SUITE("TestTooltipLocaleRepaint") { TestTooltipLocaleRepaint(); }
    RUN_SUITE("tray_command_identity_tests::RegisterTests") { tray_command_identity_tests::RegisterTests(); }
    RUN_SUITE("tray_display_snapshot_tests::RegisterTests") { tray_display_snapshot_tests::RegisterTests(); }
    RUN_SUITE("TestWs3Tooltip") { TestWs3Tooltip(); }
    // 261111_0001 (v0.10.7) U1: the drag/tooltip dead-zone suite (live
    // Dismiss semantics + generation seam + main.cpp structural pins).
    // Registered after the WS3 cluster it complements; passing the harness
    // global directly is the documented no-double-count wiring.
    RUN_SUITE("RunV107DragTooltipTests") { RunV107DragTooltipTests(g_failed_count); }

    // V10F P1-U5: tray/palette/integrator guards.
    RUN_SUITE("TestP1U5TrayPaletteGuards") { TestP1U5TrayPaletteGuards(); }

    // V10F P1-U2: BUG-01 badge single-click timer arm + D2 double-click DPI.
    RUN_SUITE("TestP1U2BadgeSingleClickTimerArm") { TestP1U2BadgeSingleClickTimerArm(); }
    RUN_SUITE("TestP1U2MouseDoubleClickDpiTolerance") { TestP1U2MouseDoubleClickDpiTolerance(); }

    // V10F P2-C: tooltip surface (width tiers / pin / preview / RTL / LCID).
    RUN_SUITE("TestP2CTooltipSurface") { TestP2CTooltipSurface(); }

    // 261122_0002 P2-E: download dialog + About updater cancel.
    RUN_SUITE("p2_e_tests::P2ERegisterTests") { p2_e_tests::P2ERegisterTests(); }

    // 261122_0002 P3-C1: tray slim menu + recent-language MRU pins.
    RUN_SUITE("p3_c1_tests::P3C1RegisterTests") { p3_c1_tests::P3C1RegisterTests(); }

    // 261122_0002 P3-C2: badge 3-zone planner/dispatch/chip pins.
    RUN_SUITE("p3_c2_tests::P3C2RegisterTests") { p3_c2_tests::P3C2RegisterTests(); }

    // 261122_0002 P3-C3: settings-hub folds + manager CRUD pins.
    RUN_SUITE("p3_c3_tests::P3C3RegisterTests") { p3_c3_tests::P3C3RegisterTests(); }

    // 261122_0002 P3-C4: gguf-manager fixes + E2 mapping + FUP-09 pins.
    RUN_SUITE("p3_c4_tests::P3C4RegisterTests") { p3_c4_tests::P3C4RegisterTests(); }

    // 261122_0002 P3-C6: About ABT-U* pure decisions + updater hash gate pins.
    RUN_SUITE("p3_c6_tests::P3C6RegisterTests") { p3_c6_tests::P3C6RegisterTests(); }

    // 261122_0002 round-1 FIX-UNIT R4: app-surface fix pins. Registered LAST:
    // the suite leaves the shared translation-history ring EMPTY, so no later
    // suite sees residue.
    RUN_SUITE("r4_fix_tests::R4RegisterTests") { r4_fix_tests::R4RegisterTests(); }

    // 261129_0001 (urgent v0.10.11 replacement): the [모델 설정] activation
    // button equivalence + residency-toggle retirement pins. Self-contained
    // (locale save/restore, read-only source scans, its own temp dir), so it
    // rides last with the other source-pin blocks.
    RUN_SUITE("urgent_261129_tests::RegisterTests") { urgent_261129_tests::RegisterTests(); }
    RUN_SUITE("system_prompt_ui_tests::TestSystemPromptUiCore") { system_prompt_ui_tests::TestSystemPromptUiCore(); }
    RUN_SUITE("system_prompt_ui_tests::TestSystemPromptEditorMessages") { system_prompt_ui_tests::TestSystemPromptEditorMessages(); }
    // 261229_0002 Wave 5: prompt-editor dark-edit pixel pins + shell metrics,
    // and the OpenAI settings window before-capture for the one-surface
    // restructure. Self-contained (hidden windows + offscreen captures).
    RUN_SUITE("wave5_0002_tests::RegisterTests") { wave5_0002_tests::RegisterTests(); }
    RUN_SUITE("TestUnitF4PromptUi") { TestUnitF4PromptUi(); }
    // 261226_0001 F6 (v0.10.14): first-run interactive tutorial — timeline /
    // placement contracts, the additive `tutorial_shown` config key, the
    // main.cpp trigger/supersede pins, and the headless offscreen frame capture
    // (test_out/tutorial_frames/*.png). Self-contained (header-inline pure
    // contracts + an offscreen D2D target, no window is shown).
    RUN_SUITE("TestUnitF6TutorialContracts") { TestUnitF6TutorialContracts(); }
    RUN_SUITE("TestUnitF6TutorialConfigAndWiring") { TestUnitF6TutorialConfigAndWiring(); }
    RUN_SUITE("TestUnitF6TutorialWindowLifecycle") { TestUnitF6TutorialWindowLifecycle(); }
    RUN_SUITE("TestUnitF6TutorialFrameCapture") { TestUnitF6TutorialFrameCapture(); }
    RUN_SUITE("TestUnitF6TutorialLivePathBounds") { TestUnitF6TutorialLivePathBounds(); }
    RUN_SUITE("TestFix5bTutorialRewatchRow") { TestFix5bTutorialRewatchRow(); }
    RUN_SUITE("heartlinks_tests::TestHeartLinksI18nAndWording") { heartlinks_tests::TestHeartLinksI18nAndWording(); }
    RUN_SUITE("heartlinks_tests::TestHeartLinksHubSurface") { heartlinks_tests::TestHeartLinksHubSurface(); }
    RUN_SUITE("heartlinks_tests::TestHeartLinksAboutSurface") { heartlinks_tests::TestHeartLinksAboutSurface(); }
    RUN_SUITE("heartlinks_tests::TestHeartLinksFixR1Truth") { heartlinks_tests::TestHeartLinksFixR1Truth(); }  // fix round 1: R1-07/R1-18/R1-20

    // 261227 1T: Wave 1 test owner (Unit 1T) — motion primitives + scheduler +
    // Wave 1 foundation pins. Self-contained (restores the reduced-motion env
    // hook, owns its offscreen HWND), registered before the process-spawning
    // M1-09 suite that stays last.
    RUN_SUITE("motion_scheduler_tests::RegisterTests") { motion_scheduler_tests::RegisterTests(); }

    // 261227 2T: Wave 2 source-order and light behavior contracts for 2A..2H.
    RUN_SUITE("wave2_tests::RegisterTests") { wave2_tests::RegisterTests(); }

    // 261227 3C: Wave 3 source pins for 3A chrome and 3B hub.
    RUN_SUITE("wave3_tests::RegisterTests") { wave3_tests::RegisterTests(); }
    RUN_SUITE("ui_270101::Test270101UiDefects") { ui_270101::Test270101UiDefects(); }
    RUN_SUITE("uia_tests::RunUiaSuite") { uia_tests::RunUiaSuite(); }

    return emebala_test::RunnerEpilogue();
}
