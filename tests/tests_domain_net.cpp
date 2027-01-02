// ===========================================================================
// Wave-C (270101): tests_domain_net - net domain executable.
// Owns the net .inc set (every tests/*.inc is included by exactly one
// domain executable) plus the net slice of the legacy inline runner code.
// tests/run_tests.cpp stays the full runner and keeps the complete list.
// ===========================================================================
#include "test_harness.hpp"

#include "req045_openai_tests.inc"
#include "req047_tests.inc"
#include "req048_boot_tests.inc"
#include "req048_template_tests.inc"
#include "req048_cloud_tests.inc"
#include "req048_r2_tests.inc"
#include "req050_hf_tests.inc"
#include "req051_openai_tests.inc"
#include "f8_openai_window_tests.inc"
#include "m7_registry_merge_uninstall_tests.inc"
#include "m7_setup_gate_mutex_tests.inc"
#include "bt8_installer_model_pin_tests.inc"
#include "update_checker_tests.inc"
#include "model_download_tests.inc"
#include "mt3_final_fix_tests.inc"
#include "261231_phase2_routing_tests.inc"  // 261231_P2: Google capability gate, probe verdicts, rate-limit, consent cache (FIX-030/031/034/035)
#include "261231_phase2_transport_tests.inc" // 261231_P2: updater pinned map, http loopback consent, retry backoff (FIX-032/033/036/037/039/040)
#include "261231_phase2_transport_seam_tests.inc" // 261231_P2: production transport seam, real WinHTTP loopback pins (FIX-041 deep)
#include "account_auth_tests.inc" // 261226_0001 Wave 3 Unit F: T3-Auth suite
#include "261230_account_gate_tests.inc" // 261230: account differentiation (feature gate + portal)
#include "261226_fix1_tests.inc"   // 261226_0001 FIX-1: F1 supporter trial + F2 explain consent + F5 privacy rewrite
#include "telemetry_client_tests.inc" // 261226_0001 Wave 4a Unit G: T4a telemetry suite
#include "bt9_installer_upgrade_tests.inc"
#include "261205_display_gate_determinism_tests.inc"
#include "openai_profile_tests.inc"
#include "p1_u3_tests.inc"
#include "p1_u4_tests.inc"
#include "p2_a_tests.inc"
#include "r2_policy_openai_tests.inc"
#include "270101_netsec_tests.inc"
#include "270101_account_telemetry_tests.inc"
#include "270101_download_tests.inc"
#include "openai_temperature_config_tests.inc"
#include "openai_temperature_client_tests.inc"
#include "openai_gguf_followup_tests.inc"
#include "openai_ui_router_tests.inc"

// Legacy inline runner code for this domain.
#include "domain_net_body.inc"

int main() {
    int prologue_rc = 0;
    if (!emebala_test::RunnerPrologue("Emebalachat C++20 Core Test Suite - tests_domain_net (Wave-C)", nullptr, &prologue_rc)) {
        return prologue_rc;
    }

    RUN_SUITE("TestGoogleTranslateModule") { TestGoogleTranslateModule(); }
    RUN_SUITE("TestGoogleHttpProfile") { TestGoogleHttpProfile(); }
    RUN_SUITE("TestRef34MapLanguageCodePins") { TestRef34MapLanguageCodePins(); }  // REF-3.4: differential pins written before the if-chain collapse
    RUN_SUITE("TestRef35JsonEscapePins") { TestRef35JsonEscapePins(); }  // REF-3.5: shared \u-escape decoder differential pins (group 3 RED before the google_translate fix)
    RUN_SUITE("Test261231Phase2Routing") { Test261231Phase2Routing(); }
    RUN_SUITE("Test261231Phase2Transport") { Test261231Phase2Transport(); }
    RUN_SUITE("Test261231Phase2TransportSeam") { Test261231Phase2TransportSeam(); }
    // 261226_0001 FIX-1 (v0.10.14 fix unit): F1 supporter trial login,
    // F2 explain consent dead-end fix, F5 privacy notice rewrite.
    RUN_SUITE("TestFix1SupporterTrialLogin") { TestFix1SupporterTrialLogin(); }
    RUN_SUITE("TestFix1ExplainConsentCard") { TestFix1ExplainConsentCard(); }
    RUN_SUITE("TestFix1PrivacyNoticeRewrite") { TestFix1PrivacyNoticeRewrite(); }
    // 261226_0001 Wave 3 Unit F (T3-Auth): the Family ID / Gmail login suite
    // (constants, loopback Section A, transport seam, DPAPI store, race
    // tables, logging ban, flag-off zero surface, i18n sentinels, template).
    RUN_SUITE("TestAccountConstantsContract") { TestAccountConstantsContract(); }
    RUN_SUITE("TestAccountLoopbackSectionA") { TestAccountLoopbackSectionA(); }
    RUN_SUITE("TestAccountAuthTransportSeam") { TestAccountAuthTransportSeam(); }
    RUN_SUITE("TestAccountStoreRoundTrip") { TestAccountStoreRoundTrip(); }
    RUN_SUITE("TestAccountManagerRaceProtocol") { TestAccountManagerRaceProtocol(); }
    RUN_SUITE("TestAccountLoggingBan") { TestAccountLoggingBan(); }
    RUN_SUITE("TestAccountFlagOffZeroSurface") { TestAccountFlagOffZeroSurface(); }
    RUN_SUITE("TestAccountI18nPins") { TestAccountI18nPins(); }
    RUN_SUITE("TestAccountDialogTemplate") { TestAccountDialogTemplate(); }
    // 6-seat remediation suites (config round-trip, live counter, redirect
    // constant pins, consent window, hub Tab 4 runtime visibility, and the
    // end-to-end race protocol over an injected transport — LAST because it
    // Shuts the singleton manager down).
    RUN_SUITE("TestAccountConfigRoundTrip") { TestAccountConfigRoundTrip(); }
    RUN_SUITE("TestAccountDialogCounterBehavior") { TestAccountDialogCounterBehavior(); }
    RUN_SUITE("TestAccountRedirectPolicyPins") { TestAccountRedirectPolicyPins(); }
    RUN_SUITE("TestAccountConsentWindow") { TestAccountConsentWindow(); }
    RUN_SUITE("TestAccountHubTab4Visibility") { TestAccountHubTab4Visibility(); }
    // 261230 (account differentiation): must run BEFORE
    // TestAccountManagerBehavioral — that suite ends in Shutdown(), which
    // latches stopping_ permanently and would strand every later
    // manager-driving test with a dead worker.
    RUN_SUITE("TestAccount261230FeatureGate") { TestAccount261230FeatureGate(); }
    RUN_SUITE("TestAccount261230PortalFlow") { TestAccount261230PortalFlow(); }
    RUN_SUITE("TestAccount261230HubGateUi") { TestAccount261230HubGateUi(); }
    RUN_SUITE("TestAccountManagerBehavioral") { TestAccountManagerBehavioral(); }
    // Round-2 remediation: shutdown-wakeup / scrub / count-order source
    // pins + the pure password gate, then the real-socket Section B probe.
    RUN_SUITE("TestAccountRound2Remediation") { TestAccountRound2Remediation(); }
    RUN_SUITE("TestAccountLoopbackSectionB") { TestAccountLoopbackSectionB(); }
    // REQ-045 P4-3 (design §3b, item 3b): OpenAI Compatible engine suites —
    // registered after the REQ-044 i18n suite, per the end-of-file pattern.
    RUN_SUITE("TestReq045OpenAiUrlSecurity") { TestReq045OpenAiUrlSecurity(); }
    RUN_SUITE("TestReq045OpenAiSha256") { TestReq045OpenAiSha256(); }
    RUN_SUITE("TestReq045OpenAiMasking") { TestReq045OpenAiMasking(); }
    RUN_SUITE("TestReq045OpenAiDpapi") { TestReq045OpenAiDpapi(); }
    RUN_SUITE("TestReq045OpenAiConfigRoundTrip") { TestReq045OpenAiConfigRoundTrip(); }
    RUN_SUITE("TestReq045OpenAiI18nPresent") { TestReq045OpenAiI18nPresent(); }
    // REQ-050: OpenAI endpoint-join fix (double-/v1 404), fetch-probe http
    // consent, widened dialog + i18n'd OK/Cancel — registered after the
    // P4-3 OpenAI suites, per the end-of-file pattern.
    RUN_SUITE("TestReq050OpenAiEndpointJoin") { TestReq050OpenAiEndpointJoin(); }
    // 261122_0001 fix-C (builder draw 14; fix-list round 1 row R1-04 / SR5 F1):
    // the cleartext-key transient scrub — the ScopedSecretScrub RAII guard
    // (behavioural, both string widths + capacity tail), the HttpRequest
    // Authorization-header/wide-key structure pin with all-exit coverage, the
    // three dialog key-read sites (conversion -> ScrubNow -> guard), the
    // adjacent KeyAvailableForFetch length probe, and the negative controls
    // that make the pins non-vacuous. Registered right after the REQ-050
    // OpenAI dialog suite (same TUs), per the end-of-file pattern.
    RUN_SUITE("TestReq045OpenAiKeyScrub") { TestReq045OpenAiKeyScrub(); }
    // REQ-046 P4-3 (패키지 C): OpenAI settings dialog 결함根治 — the template
    // style bits (필수-5, runtime-free), the localhost http consent gate
    // (필수-4), and the g_hControllerWnd parent pin (Rev2 C-1). Registered
    // after the P4-2 suites.
    RUN_SUITE("TestReq046OpenAiTemplateStyle") { TestReq046OpenAiTemplateStyle(); }
    RUN_SUITE("TestReq046OpenAiLocalhostConsent") { TestReq046OpenAiLocalhostConsent(); }
    RUN_SUITE("TestReq046OpenAiDialogParent") { TestReq046OpenAiDialogParent(); }
    // REQ-047 D2 (design §B.3): bundled-origin reuse-path rejection — decision
    // predicate + main.cpp structural pins + 37-locale i18n coverage.
    // Registered after the P4-3 OpenAI suites, per the end-of-file pattern.
    RUN_SUITE("TestReq047BundledReuseRejection") { TestReq047BundledReuseRejection(); }
    RUN_SUITE("TestReq047BundledDuplicateI18n") { TestReq047BundledDuplicateI18n(); }
    RUN_SUITE("TestReq047OpenAiDeferredOpen") { TestReq047OpenAiDeferredOpen(); }
    RUN_SUITE("TestReq047EngineUnavailableModal") { TestReq047EngineUnavailableModal(); }
    RUN_SUITE("TestReq047P5F1LatchDrainOwnership") { TestReq047P5F1LatchDrainOwnership(); }
    RUN_SUITE("TestReq047P5F2DragPathsStatusWiring") { TestReq047P5F2DragPathsStatusWiring(); }
    RUN_SUITE("TestReq047U1TrayGgufLabels") { TestReq047U1TrayGgufLabels(); }
    // 260930_0004 D9: the model-download offer bypasses the REQ-047 streak
    // latch, and a declined offer skips the dead-end fall-through notice.
    RUN_SUITE("TestReq047ModelOfferLatchBypass") { TestReq047ModelOfferLatchBypass(); }
    // 260930_0004 D9: both offer sites split the grace window — models/-only
    // miss -> 3 x 5 s, binaries involved -> 40 x 3 s (source pins).
    RUN_SUITE("TestReq047TwoTierGraceSplit") { TestReq047TwoTierGraceSplit(); }
    // REQ-048 P1: boot component-check grace re-check (installer download
    // window) — registered after the REQ-047 suites, per the end-of-file
    // pattern.
    RUN_SUITE("TestReq048BootGraceRecheck") { TestReq048BootGraceRecheck(); }
    // REQ-048 P2: OpenAI settings template serialization byte-walk (Windows
    // parser contract) — registered after the P1 suite.
    RUN_SUITE("TestReq048OpenAiTemplateSerialization") { TestReq048OpenAiTemplateSerialization(); }
    // 261122_0001 B-U3 (design-pick.md item 8b): the per-build GDI label-fit
    // pin — every label/button string fits its control under the dialog font
    // in all 89 UI locales, headless — registered right after the byte-walk.
    RUN_SUITE("TestOpenAiLabelFits") { TestOpenAiLabelFits(); }
    // REQ-048 P3: cloud failure must record EngineFailed, never a silent
    // identity success — registered after the P2 suite.
    RUN_SUITE("TestReq048CloudFailureSignaling") { TestReq048CloudFailureSignaling(); }
    RUN_SUITE("TestV109GoogleChunkedCloudQuery") { TestV109GoogleChunkedCloudQuery(); }  // U-G v0.10.9: chunked cloud query (supersedes SEC-M1 clamp)
    // REQ-048 R2 (user feedback round 2): worker pinned-path absolutization,
    // tray pick grace, registry BOM tolerance — registered after the P3 suite.
    RUN_SUITE("TestReq048R2ServingPath") { TestReq048R2ServingPath(); }
    // REQ-048 R2-D: registered-model rename/delete manager — registered after
    // the R2 serving-path suite.
    RUN_SUITE("TestReq048R2GgufManager") { TestReq048R2GgufManager(); }
    // REQ-048 R2-F: the recent gguf-manager strings must be real translations
    // in all 37 locales (hard gate against English passthrough).
    RUN_SUITE("TestReq048R2I18nCoverage") { TestReq048R2I18nCoverage(); }
    // REQ-050: the Hugging Face resolve-URL gate + filename derivation —
    // the headless-logic proof for the merged manager's HF add path.
    RUN_SUITE("TestReq050HfUrlGate") { TestReq050HfUrlGate(); }
    // REQ-060 (fix round): the two pure GGUF-manager helpers (duplicate-stem
    // normalization + resident-policy suffix) + the size-match source pin.
    RUN_SUITE("TestReq060ManagerHelpers") { TestReq060ManagerHelpers(); }
    // REQ-060 (security-fix round, session 261009_0001): the duplicate-cleanup
    // registered-file guard — functional whole-registry/files[] protection
    // (deepseek M-1 / mimo MEDIUM-1) + the click-time live-reload and
    // shape-only-log source pins (deepseek L-3 / L-4).
    RUN_SUITE("TestReq060RegisteredFileGuard") { TestReq060RegisteredFileGuard(); }
    // REQ-050 (user items 2-1/2-2): URL auto-conversion (page/blob/resolve)
    // + the widened 262x92 dialog layout — registered after the canonical-gate
    // suite it complements.
    RUN_SUITE("TestReq050HfAddDialog") { TestReq050HfAddDialog(); }
    // REQ-052: the HF manager/downloader defect bundle (list refresh after a
    // fresh add, 65535% decode, cancel interrupt, 64-bit Content-Length,
    // orphan re-register, localized rename captions) — registered after the
    // REQ-050 HF suites.
    RUN_SUITE("TestReq052HfUiFixes") { TestReq052HfUiFixes(); }
    // REQ-051 (symptoms C+D): the OpenAI combo pick-or-insert plan, the
    // settings-delete predicate, the 110-field i18n record + dialog structural
    // pins, and the delete-caption 37-locale coverage (the last via the req047
    // mirror suite). Registered after the capture/engine retry suites.
    RUN_SUITE("TestReq051ComboSelection") { TestReq051ComboSelection(); }
    RUN_SUITE("TestReq051ClearOpenAiSettings") { TestReq051ClearOpenAiSettings(); }
    RUN_SUITE("TestReq051I18nCountAndCoverage") { TestReq051I18nCountAndCoverage(); }
    RUN_SUITE("TestReq051OpenAiDialogStructuralPins") { TestReq051OpenAiDialogStructuralPins(); }
    // REQ-052: the OpenAI model-list fetch moved off the GUI thread (detached
    // worker + PostMessage completion) — registered after the REQ-051 dialog
    // pins it complements.
    RUN_SUITE("TestReq052OpenAiAsyncFetchPins") { TestReq052OpenAiAsyncFetchPins(); }
    // 261226_0001 F8: the unified OpenAI settings window's headless contracts.
    RUN_SUITE("TestF8OpenAiUnifiedWindow") { TestF8OpenAiUnifiedWindow(); }
    RUN_SUITE("TestReq051OpenAiDeleteI18n") { TestReq051OpenAiDeleteI18n(); }
    // M7 A-2/A-3: the registry merge writer + uninstall protection (atomic
    // write round-trips on a temp stage, origin preservation, fail-closed
    // damage handling, installer-side structural pins). Registered right
    // after the A-1 suite, per the end-of-file pattern.
    RUN_SUITE("TestM7RegistryMergeUninstall") { TestM7RegistryMergeUninstall(); }
    // M7 A-7/A-8: the family setup-gate mutex + naming contract structural
    // pins (setup.iss source-text anchors; runtime gate behavior is the
    // physical-install domain). Registered after the A-2/A-3 suite.
    RUN_SUITE("TestM7SetupGateMutex") { TestM7SetupGateMutex(); }
    // Plan-B (REQ-B006) B-T8: installer model bundling pins (A1 path retrofit +
    // ownership + uninstall survival + policy seed). Registered right after the
    // Chat isolation pin, per the end-of-file pattern.
    RUN_SUITE("TestBt8InstallerModelBundling") { TestBt8InstallerModelBundling(); }
    // 261108_0002 (v0.10.6) WS4: Chat installer upgrade-safety pins (G1/G2/
    // G3/G4/G6/G9 replacement + verification contracts). Registered right
    // after the B-T8 bundling suite it extends, per the end-of-file pattern.
    RUN_SUITE("TestBt9InstallerUpgradeSafety") { TestBt9InstallerUpgradeSafety(); }
    // R3-03 (261205_0002): the display-text gate's run-isolation pins (unique
    // probe AppId, process-tree ownership binding, own-windows-only cleanup,
    // exit-dialog answer, title-only selector removed). Registered right after
    // the B-T9 installer suite it sits beside (same gate cluster).
    RUN_SUITE("TestDisplayGateDeterminismPins") { TestDisplayGateDeterminismPins(); }
    // 261128_0001 fix round 2 (R2-06/08/09) + fix round 3 (R2-11/14): registered
    // right after the hardening suite it extends (coder-report-r2-policy-openai.md
    // "Deferred
    // integration" item 2). The inc declares namespace r2_policy_openai_tests.
    RUN_SUITE("r2_policy_openai_tests::TestR2OpenAiRetryScope") { r2_policy_openai_tests::TestR2OpenAiRetryScope(); }
    RUN_SUITE("r2_policy_openai_tests::TestR2PolicyReadCap") { r2_policy_openai_tests::TestR2PolicyReadCap(); }
    RUN_SUITE("r2_policy_openai_tests::TestR2PostWriteVerify") { r2_policy_openai_tests::TestR2PostWriteVerify(); }
    // R2-11 (round 3): the merged-output half of the 1 MiB cap.
    RUN_SUITE("r2_policy_openai_tests::TestR2MergedOutputCap") { r2_policy_openai_tests::TestR2MergedOutputCap(); }
    // R2-14 (round 3): pins this cluster's own registration above.
    RUN_SUITE("r2_policy_openai_tests::TestR2SuiteRegistration") { r2_policy_openai_tests::TestR2SuiteRegistration(); }
    // 261128_0001 (T13): the OpenAI opt-in temperature config suite —
    // registered right after the sampling-authority suites it belongs to
    // (same session; config-only, no client/UI wiring in this unit).
    RUN_SUITE("TestOpenAiTemperatureConfig") { TestOpenAiTemperatureConfig(); }
    RUN_SUITE("TestOpenAiTemperatureClient") { TestOpenAiTemperatureClient(); }
    // 261128_0001 fix round 1 (R1-07/09/10/12): the deferred openai_gguf
    // follow-up legs, registered right after the client suite they extend
    // (same .inc-cluster ordering rule as the config/client pair above).
    RUN_SUITE("openai_gguf_followup_tests::TestOpenAiGgufFollowupReasoningNames") { openai_gguf_followup_tests::TestOpenAiGgufFollowupReasoningNames(); }
    RUN_SUITE("openai_gguf_followup_tests::TestOpenAiGgufFollowupBodyEmitOmit") { openai_gguf_followup_tests::TestOpenAiGgufFollowupBodyEmitOmit(); }
    RUN_SUITE("openai_gguf_followup_tests::TestOpenAiGgufFollowupProfileSeed") { openai_gguf_followup_tests::TestOpenAiGgufFollowupProfileSeed(); }
    // 261128_0001 (T14 openai-ui-router): request semantics + router-snapshot
    // source pins + profile roundtrip/refill — registered with its cluster.
    RUN_SUITE("TestOpenAiUiRouter") { TestOpenAiUiRouter(); }
    // REQ-UC (session 260930_0004): the update checker v1 — registered at the
    // end of main() (the suites live in an end-of-file .inc), per the
    // end-of-file pattern.
    RUN_SUITE("TestUpdateCheckerVersionParse") { TestUpdateCheckerVersionParse(); }
    RUN_SUITE("TestUpdateCheckerJsonExtraction") { TestUpdateCheckerJsonExtraction(); }
    RUN_SUITE("TestUpdateCheckerHashLineParser") { TestUpdateCheckerHashLineParser(); }
    RUN_SUITE("TestUpdateCheckerDownloadTargetPath") { TestUpdateCheckerDownloadTargetPath(); }
    RUN_SUITE("TestUpdateCheckerFormattingAndUrl") { TestUpdateCheckerFormattingAndUrl(); }
    RUN_SUITE("TestUpdateCheckerFileSha256") { TestUpdateCheckerFileSha256(); }
    RUN_SUITE("TestUpdateCheckerAboutSeam") { TestUpdateCheckerAboutSeam(); }
    // REQ-UC SEC (security review 260930_0004 remediation): depth-cap fixtures,
    // redirect-host allowlist matrix, download-cap matrix, case-insensitive
    // asset pick, log sanitization. Registered right after the REQ-UC suites.
    RUN_SUITE("TestUpdateCheckerSecurityPins") { TestUpdateCheckerSecurityPins(); }
    // REQ-MD (260930_0004 D9): the on-demand model download — registered
    // right after the REQ-UC security suite, per the end-of-file pattern.
    RUN_SUITE("TestModelDownloadLogic") { TestModelDownloadLogic(); }
    // Delta re-review (second pass 260930_0004): D-01/N1 retry-terminate +
    // D-02 dead zone retry / empty-rect hit test — registered right after
    // the REQ-MD suite.
    RUN_SUITE("TestDeltaRereviewFixes") { TestDeltaRereviewFixes(); }
    // U-H3 (session 261029_0001, v0.10.4 sweep): the data-preservation gates —
    // R1-12 (damaged registry.json is never clobbered by a model download, with
    // its truth table + sequence + fresh-machine schema fix), R1-13 (malformed
    // config preserved as config.json.bak once), R1-24 (comment truth, empty-
    // store-dir offer gate, prompt cancel entry). Registered at the end of
    // main(): the source pins need ResolveRepoFile, per the end-of-file pattern.
    RUN_SUITE("TestR112R113DataPreservation") { TestR112R113DataPreservation(); }
    // v0.10.5 (261104_0001): Backend P2-1 numeric VersionNewer semantics and
    // the worker abort session round-trip (handoff §5). Registered at the end
    // of main(), per the end-of-file pattern.
    RUN_SUITE("TestV0105VersionNewerPins") { TestV0105VersionNewerPins(); }
    // 261205_0001 MT3 F1/F2 (blind-qa-final report): the amplification
    // single_token_source exemption and the structural chunk-scaffold strip.
    // Registered with the WS1-gates cluster (same pure translation_common
    // surface, and the F1 pins sit directly on the amplification floors that
    // cluster pins, so a regression in either shows up adjacently).
    RUN_SUITE("TestMt3FinalFix") { TestMt3FinalFix(); }
    // 261122_0001 B-U1 (builder draw 5): the OpenAI profile library — schema
    // round-trip / caps / migration, the pure name-derivation helpers, the
    // upsert identity planner, and the key-material emission pin. Registered
    // last, per the end-of-file pattern.
    RUN_SUITE("openai_profile_tests::TestOpenAiProfileConfigSchema") { openai_profile_tests::TestOpenAiProfileConfigSchema(); }
    // 261122_0001 B-U2 (builder draw 6): the OpenAI profile row's six StringIds
    // across all 89 authored tables - the EnumCount pin (207 -> 213), the
    // insertion-order pin, the per-locale non-empty cross-check, the
    // English-copy scan with its loanword whitelist, the token pins, and the
    // designator/positional-slot source pins. Registered last, per the
    // end-of-file pattern.
    RUN_SUITE("openai_profile_tests::TestOpenAiProfileI18nStrings") { openai_profile_tests::TestOpenAiProfileI18nStrings(); }
    // 261122_0001 B-U4 (builder draw 8): the OpenAI settings dialog's PROFILE-ROW
    // BEHAVIOR and the library fold — the pure seams the dialog proc calls (combo
    // label plan, save/upsert plan, cap refusal, {n} notice, the key-pair matrix
    // with real DPAPI, the reasoning re-seed rule) plus source-structure pins for
    // the proc wiring and the IDOK / IDCANCEL / kDeleted fold semantics.
    // Registered last, per the end-of-file pattern.
    RUN_SUITE("openai_profile_tests::TestOpenAiProfileDialogBehavior") { openai_profile_tests::TestOpenAiProfileDialogBehavior(); }
    // 261122_0001 B-U5 (builder draw 9): the main.cpp CALLER wiring for the
    // profile fold — the snapshot seed chain (tray copy -> handler move ->
    // dialog working copy), the 4-arg library-aware entry, the outcome branch
    // matrix (kSaved adopts before the single SaveToFile; kCancelled/kDeleted
    // never mutate the library), and the negative-control pins against a
    // second profiles persist site. main.cpp is not linked into run_tests.exe
    // (the SEC-B5 note), so these are source-structure pins. Registered last,
    // per the end-of-file pattern.
    RUN_SUITE("openai_profile_tests::TestOpenAiProfileCallerWiring") { openai_profile_tests::TestOpenAiProfileCallerWiring(); }
    // 261122_0001 fix-A1 (builder draw 11; fix-list-round1 rows R1-02 / R1-03 /
    // R1-12): the profile library's locked SetOpenAiProfiles verb (write-
    // surface pin over config.hpp/cpp mirroring the PR9-12 discipline), the
    // shared-choke-point field caps (base_url 2048 B / model 512 B / dpapi
    // blob 16384 B, UTF-8-boundary truncation), the fail-closed digest shape
    // check (exactly 64 lowercase hex chars or BOTH key fields clear), and the
    // R1-12 explicit-empty-array emission (delete-all survives reload +
    // re-save; never-set still omits the key). Registered last, per the
    // end-of-file pattern.
    RUN_SUITE("openai_profile_tests::TestOpenAiProfileFixA1") { openai_profile_tests::TestOpenAiProfileFixA1(); }
    // 261122_0001 fix-A2 (builder draw 12; fix-list-round1 row R1-01 — the
    // verifier-CONFIRMED credential resurrection): the identity-scoped library
    // prune both REQ-051 [설정 삭제] persist sites run before saving, the
    // re-protect-stable digest identity (with the keyless-identity fallback),
    // the pre-B2 round trip that proves no blob/digest survives the delete at
    // either site, unrelated-profile preservation, and the main.cpp pins that
    // the kDeleted seam prunes before its save and no direct member assignment
    // remains (R1-02 caller half). Registered last, per the end-of-file
    // pattern.
    RUN_SUITE("openai_profile_tests::TestOpenAiProfileFixA2") { openai_profile_tests::TestOpenAiProfileFixA2(); }
    // 261203_0001 SP-2 (Option 2 system prompt): the OpenAI request seam —
    // request-shape defaults, the Inherit/Builtin/Custom/Empty mode matrix,
    // golden before/after bodies (incl. the no-system Empty arm), the
    // profile -> global -> common -> built-in chain, persistence isolation,
    // the main.cpp load/save/delete bridge pins, the Google negative pin,
    // and profile save/select/delete/migration continuity.
    RUN_SUITE("openai_profile_tests::TestOpenAiSystemPromptSp2") { openai_profile_tests::TestOpenAiSystemPromptSp2(); }

    // 261203_0001 SP-3b: the per-profile system-prompt pair on the staged
    // profile form — seed/read-back bridges, staged save/select/delete/
    // migration, the 4000-bound four-mode editor, message-only hidden-window
    // behavior, and rendered evidence.
    RUN_SUITE("openai_profile_tests::TestOpenAiProfileSystemPromptSp3b") { openai_profile_tests::TestOpenAiProfileSystemPromptSp3b(); }
    RUN_SUITE("openai_profile_tests::TestOpenAiProfilePromptSp5") { openai_profile_tests::TestOpenAiProfilePromptSp5(); }
    // 261205_0002 fix round 1: R1-01/08/13/14 — live prompt-bank wiring, the
    // provenance-gated parent lookup, the single builtin-panel write, and the
    // parent-strip fold notice.
    RUN_SUITE("openai_profile_tests::Test261205FixR1Profile") { openai_profile_tests::Test261205FixR1Profile(); }
    // 261205_0002 fix round 2: R2-01/03/08/10 — the unified non-clearing
    // rollback on the profile surface, the owned-config/writer pairing rule,
    // and the preset slot guards.
    RUN_SUITE("openai_profile_tests::Test261205FixR2Profile") { openai_profile_tests::Test261205FixR2Profile(); }

    // 261122_0002 P1-U3: BUG-03..06 — consent scope/parse + dialog seam pins.
    RUN_SUITE("p1_u3_tests::P1U3RegisterTests") { p1_u3_tests::P1U3RegisterTests(); }

    // 261122_0002 P1-U4: BUG-07/08 + E1 + E3 + BUG-09 backend fixes.
    RUN_SUITE("TestP1U4BackendFixes") { TestP1U4BackendFixes(); }

    // 261122_0002 P2-A: abortable cloud/download transport + SSE streaming.
    RUN_SUITE("p2_a_tests::P2ARegisterTests") { p2_a_tests::P2ARegisterTests(); }

    // 261226_0001 Wave 4a Unit G (T4a telemetry): payload builder + hard-ban
    // allowlist, consent state machine, counting transport seam, config keys,
    // i18n, consent dialog and Hub Tab 4 pins. Self-contained (temp dirs +
    // hidden windows), registered before the process-spawning M1-09 suite.
    RUN_SUITE("telemetry_tests::RunTelemetrySuite") { telemetry_tests::RunTelemetrySuite(); }

    // 270101 W1R: wave-1-report remediation suites (registered before the
    // process-spawning M1-09 suite that stays last).
    RUN_SUITE("netsec_tests::RunNetSecSuite") { netsec_tests::RunNetSecSuite(); }
    RUN_SUITE("account_telemetry_tests::RunAccountTelemetrySuite") { account_telemetry_tests::RunAccountTelemetrySuite(); }
    RUN_SUITE("download_tests::RunDownloadSuite") { download_tests::RunDownloadSuite(); }

    return emebala_test::RunnerEpilogue();
}
