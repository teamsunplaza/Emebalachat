// ===========================================================================
// Wave-C (270101): tests_domain_engine - engine domain executable.
// Owns the engine .inc set (every tests/*.inc is included by exactly one
// domain executable) plus the engine slice of the legacy inline runner code.
// tests/run_tests.cpp stays the full runner and keeps the complete list.
// ===========================================================================
#include "test_harness.hpp"

#include "m6_engine_host_registry_tests.inc"
#include "m6_engine_host_manifest_components_tests.inc"
#include "m6_engine_host_worker_tests.inc"
#include "m6_engine_host_orchestrator_tests.inc"
#include "p2_1_asr_relay_tests.inc"
#include "translate_pool_test.inc"
#include "vram_gate_test.inc"
#include "m6_engine_host_bootstrap_tests.inc"
#include "m6_engine_host_embedded_removal_tests.inc"
#include "m6_engine_host_verbatim_sync_tests.inc"
#include "m6_engine_host_settle_tests.inc"
#include "m6_engine_host_wire_comment_tests.inc"
#include "req045_gguf_tests.inc"
#include "req051_engine_retry_tests.inc"
#include "req051_json_loader_tests.inc"
#include "req051_decode_budget_tests.inc"
#include "req055_live_pin_tests.inc"
// REQ-CP T1 suite TU (included here and by tests/run_tests.cpp).
#include "engine_host_client_policy_test.cpp"
#include "req056_client_policy_live_tests.inc"
#include "req057b_t3_dispatcher_policy_tests.inc"
#include "req058_t5_prompt_template_field_tests.inc"
#include "req_cp_t4_prompt_template_tests.inc"
#include "req059_user_model_prompt_tests.inc"
#include "req059_jinja_chat_template_tests.inc"
#include "s260930_0003_chunk_stitch_tests.inc"
#include "v107_engine_decode_tests.inc"
#include "req057_served_model_tests.inc"
#include "req_l28_pipe_candidates_tests.inc"
#include "m7_worker_manifest_naming_tests.inc"
#include "registry_lock_tests.inc"
#include "m1_03_refresh_tests.inc"
#include "m1r2_08_consent_filter_tests.inc"
#include "translate_pool_identity_pin_tests.inc"
#include "ws1_gates_tests.inc"
#include "261209_context_tail_tests.inc"
#include "261209_long_repetition_tests.inc"
#include "261231_phase2_engine_tests.inc"   // 261231_P2: engine pipe cancel-window races, spawn convoy, manifest charset (FIX-020..027)
#include "261231_custom_prompt_engine_tests.inc"
#include "v107_user_model_tests.inc"
#include "translation_chunker_tests.inc" // v0.10.9 U-A (C1/C3): chunker + budget suite
#include "translation_progress_tests.inc"
#include "a2_local_cancel_seam_tests.inc"
#include "sp4_wire_tests.inc"
#include "mutex_family_pin_tests.inc"
#include "p2_b_tests.inc"
#include "policy_sync_writer_tests.inc"
#include "policy_sync_hardening_tests.inc"
#include "gguf_profile_sampling_tests.inc"
#include "270102_e4b_boundary_tests.inc"

// Legacy inline runner code for this domain.
#include "domain_engine_body.inc"

// Wave-C: registry-lock append helper switch (tests/registry_lock_tests.inc's
// m1_09 suite spawns THIS binary with --m109-append). Mirrors the monolith
// runner's first main() block.
static bool EngineM109HelperSwitch(int* exit_code) {
    int argc = 0;
    LPWSTR* argv = ::CommandLineToArgvW(::GetCommandLineW(), &argc);
    if (!argv) return false;
    bool handled = false;
    if (argc >= 5 &&
        std::wstring(argv[1]) == m1_09_registry_lock_tests::kHelperSwitch) {
        const std::filesystem::path dir(argv[2]);
        const std::string prefix = emebalachat::ToUtf8(std::wstring(argv[3]));
        const int count = _wtoi(argv[4]);
        ::LocalFree(argv);
        *exit_code = m1_09_registry_lock_tests::M109RunAppendHelper(dir, prefix, count);
        return true;
    }
    ::LocalFree(argv);
    (void)handled;
    return false;
}

int main() {
    int prologue_rc = 0;
    if (!emebala_test::RunnerPrologue("Emebalachat C++20 Core Test Suite - tests_domain_engine (Wave-C)", &EngineM109HelperSwitch,
                              &prologue_rc)) {
        return prologue_rc;
    }

    RUN_SUITE("TestEngineModule") { TestEngineModule(); }
    RUN_SUITE("TestModelPathValidation") { TestModelPathValidation(); }
    RUN_SUITE("TestModelSha256Verification") { TestModelSha256Verification(); }  // F3: runtime SHA-256 pin + marker cache
    RUN_SUITE("TestModelPathNormalization") { TestModelPathNormalization(); }
    RUN_SUITE("Test261231Phase2Engine") { Test261231Phase2Engine(); }
    RUN_SUITE("TestEngineShutdownCancellation") { TestEngineShutdownCancellation(); }
    RUN_SUITE("TestEngineFallbackExeDirAnchoring") { TestEngineFallbackExeDirAnchoring(); }
    RUN_SUITE("TestP2EngineViews") { TestP2EngineViews(); }  // 261116_0003 P2: per-engine registry views + revived D7 routing pins
    // REQ-043 (M6 T5): TestReqF4aPreloadGate / TestReq004EngineSwitchPreloadGate
    // are DELETED with the preload seams (no resident model to warm up).
#ifdef HAVE_LLAMA_CPP
    RUN_SUITE("TestP7F2GpuOffloadParams") { TestP7F2GpuOffloadParams(); }  // P7-F2: CUDA+Vulkan layer-split prevention seam
#endif
    RUN_SUITE("TestRtCMtGpuVramGate") { TestRtCMtGpuVramGate(); }  // RT-C (260926_0003): MT worker VRAM auto-gate pure decision matrix
    RUN_SUITE("TestVulkanGuard") { TestVulkanGuard(); }  // P5-F1: driverless-machine Vulkan guard (probe+stubs+hook)
    RUN_SUITE("TestD2SingleSlotWorkerSemantics") { TestD2SingleSlotWorkerSemantics(); }  // D2: shared worker template slot/stop semantics
    RUN_SUITE("TestSecB2ControlTokenScrub") { TestSecB2ControlTokenScrub(); }  // SEC-B2: prompt control-token injection scrub (verify 233020)
    RUN_SUITE("TestEngineHostProtocol") { TestEngineHostProtocol(); }  // REQ-043: frozen wire protocol (frames/JSON/messages/status)
    RUN_SUITE("TestEngineHostConfig") { TestEngineHostConfig(); }  // REQ-043: engine_host config block (defaults/parse/roundtrip/clamps)
    // REQ-060 (engine-idle-eviction-warmup): local-seam model_id policy (pure
    // boundaries + source pins) — registered after the config suite (same
    // engine_host cluster), per the end-of-file pattern.
    RUN_SUITE("TestLocalRequestModelIdPolicy") { TestLocalRequestModelIdPolicy(); }
    RUN_SUITE("TestEngineHostClient") { TestEngineHostClient(); }  // REQ-043: reference client fallback matrix (in-process fake host)
    // R1-7 (session 261029_0001, v0.10.4 sweep): the pipe-SERVER identity gate —
    // pure path predicate, handle gate on a real pipe instance, an end-to-end
    // wrong-peer leg (zero bytes may reach it) and the structural pins that keep
    // both connect paths on the gated helper. Registered with the REQ-043 client
    // cluster it hardens.
    RUN_SUITE("TestR107PeerIdentityGate") { TestR107PeerIdentityGate(); }
    RUN_SUITE("TestEngineHostAvailabilityAndMigration") { TestEngineHostAvailabilityAndMigration(); }  // REQ-043: host-as-local-source routing gate (T5: migration removed)
    RUN_SUITE("TestBuiltinModelDisplayIdentity") { TestBuiltinModelDisplayIdentity(); }  // 261203_0001 U5 + 261205_0002: model-aware names/languages
    RUN_SUITE("TestBuiltinRegistrySnapshotRemediation") { TestBuiltinRegistrySnapshotRemediation(); }  // 261207_0001: shared cache/error/capability/log pins
    RUN_SUITE("TestBuiltinLanguageSnapshotConcurrency") { TestBuiltinLanguageSnapshotConcurrency(); }
    // REQ-043 (M6 T5): embedded-removal suites — host-only routing + failure
    // UX (repair streak) + cloud-consent regression (registered after the
    // existing REQ-043 suites, per the end-of-file pattern).
    RUN_SUITE("TestEngineHostOnlyRouting") { TestEngineHostOnlyRouting(); }
    RUN_SUITE("TestEngineCloudConsentRegression") { TestEngineCloudConsentRegression(); }
    // REQ-043 (M6 T2): deployment-data parser suites (design §3.1/§3.2/§3.3)
    // — registered after the existing tests, per the T2 session directive.
    // The test bodies are staged as .inc files next to this runner (session
    // staging contract; the parser targets live in Emebalachat_core).
    RUN_SUITE("TestEngineHostRegistry") { TestEngineHostRegistry(); }
    RUN_SUITE("TestEngineHostManifest") { TestEngineHostManifest(); }
    RUN_SUITE("TestEngineHostComponents") { TestEngineHostComponents(); }
    // REQ-043 (M6 T3): worker-contract suites (design §1.2/§3.4, plan §V2-3)
    // — registered after the T2 parser suites, per the end-of-file pattern.
    RUN_SUITE("TestWorkerProtocol") { TestWorkerProtocol(); }
    RUN_SUITE("TestWorkerManagerStateMachine") { TestWorkerManagerStateMachine(); }
    // REQ-049: job-wait frame classifier — heartbeat frames are consumed, never
    // job answers (root cause of the intermittent 'first request after idle ->
    // engine_failed'). Registered after the T3 suites, per the end-of-file
    // pattern.
    RUN_SUITE("TestJobWaitFrameClassifier") { TestJobWaitFrameClassifier(); }
    // Plan-B (REQ-B003) B-T1: per-model translate pool machinery — registered
    // after the worker-manager suites (same host_v2 machinery), per the
    // end-of-file pattern.
    RUN_SUITE("TestTranslatePool") { TestTranslatePool(); }
    // REQ-060 (session 261009_0001): worker idle eviction + warmup holds —
    // the reaper's genuine pass against Ready workers (the B-T3
    // fake-launcher handshake pattern), registered after the pool suites.
    RUN_SUITE("TestReq060WorkerIdleEviction") { TestReq060WorkerIdleEviction(); }
    // Plan-B (REQ-B010) B-T5: fast-path pins on the LIVE pool routing (design §9,
    // v2 §A2-rescoped) — registered immediately after the B-T1 pool suite (same
    // Plan-B cluster), per the end-of-file pattern. The structural client-
    // visible-identity scan pin (TestTranslatePoolClientVisibleIdentity) lives
    // in an end-of-file .inc and is registered at the end of main().
    RUN_SUITE("TestTranslatePoolFastPathReqB010") { TestTranslatePoolFastPathReqB010(); }
    // Plan-B (REQ-B009) P6 closure C-2: TranslatePoolCrashIsolationTest
    // (design §12.2 — sibling worker crash isolation) runs in its OWN process
    // via CTest (crash_iso_test_main), NOT here: the run_tests process cannot
    // create the SECOND concurrent named-pipe client (see the PLACEMENT NOTE at
    // the top of translate_pool_test.inc). This default suite is unchanged.
    // Plan-B (REQ-B004) B-T2: host-side per-spawn VRAM gate — registered after
    // the B-T1 pool suite (same Plan-B cluster), per the end-of-file pattern.
    RUN_SUITE("TestVramGate") { TestVramGate(); }
    // 260927_0003 (MT audit Q1 fix A): bounded settle at give-up — the late
    // terminal event of a given-up job can never be re-stamped into the next
    // job. Functional suite against a real pipe pair + structural pins on the
    // exe-resident dispatcher loops — registered after the REQ-049 suite,
    // per the end-of-file pattern.
    RUN_SUITE("TestWorkerSettlePipe") { TestWorkerSettlePipe(); }
    RUN_SUITE("TestHostGiveUpSettlePins") { TestHostGiveUpSettlePins(); }
    // REQ-043 (M6 T4): orchestrator-v2 suites (§V2-4.3/§V2-4.6/REQ-008) —
    // registered after the T3 suites, per the end-of-file pattern.
    RUN_SUITE("TestHostV2Scheduler") { TestHostV2Scheduler(); }
    RUN_SUITE("TestHostV2Session") { TestHostV2Session(); }
    RUN_SUITE("TestHostV2Health") { TestHostV2Health(); }
    RUN_SUITE("TestHostV2WelcomeGolden") { TestHostV2WelcomeGolden(); }
    // R1-17 (v0.10.4 sweep, 261029_0001): PostTask's busy -> hwnd -> push
    // publication-order pins (memory-model behaviour needs a structural pin).
    RUN_SUITE("TestBusyTargetPublishOrdering") { TestBusyTargetPublishOrdering(); }
    // P2-1 (session 260925_0001): family-coexistence asr suites (announce
    // gate + §7.3 W-PCM-1 pcm clause + relay mapping) — registered after the
    // T4 suites, per the end-of-file pattern.
    RUN_SUITE("TestP21AsrAnnounce") { TestP21AsrAnnounce(); }
    RUN_SUITE("TestP21AsrPcmClause") { TestP21AsrPcmClause(); }
    // P2-1 stabilization (session 260925_0001, live-test defects 1/2/3): the
    // asr relay claim lifecycle (disconnect zombie repro, worker-death
    // reopen, table-record recovery) and the cold-start spawn-wait classifier
    // — registered after the P2-1 suites, per the end-of-file pattern.
    RUN_SUITE("TestP21AsrRelayLifecycle") { TestP21AsrRelayLifecycle(); }
    RUN_SUITE("TestP21AsrColdStartWait") { TestP21AsrColdStartWait(); }
    RUN_SUITE("TestP21AsrStallRecovery") { TestP21AsrStallRecovery(); }
    // 260926_0009 (sv-live-measure): the open-wait frame classifier — the
    // stale final/eos of the previous session's close processing must be
    // consumed, never read as the model_missing answer (the answered_event
    // churn root cause, 32% of opens in the live measure).
    RUN_SUITE("TestAsrOpenFrameClassifier") { TestAsrOpenFrameClassifier(); }
    // 260930_0003 (blind-QA m6 step 8): the poisoned-connection fix — an
    // asr open reject is per-request (bad_request, connection kept), never
    // the terminal SendErrorThenClose whose client-close wait swallowed the
    // client's next frame. Pins the trigger + the healthy path; the
    // end-to-end regression is the m6 smoke probe.
    RUN_SUITE("TestAsrOpenRejectKeepsConnection") { TestAsrOpenRejectKeepsConnection(); }
    // REQ-L28/REQ-L32 부록 ② (session 260925): pipe-candidate priority
    // (primary -> v1) + REQ-L02 cancel-approve helper adoption pins —
    // registered after the P2-1 suites, per the end-of-file pattern.
    RUN_SUITE("TestReqL28PipeCandidates") { TestReqL28PipeCandidates(); }
    // REQ-005 (M6 T6): repair bootstrapper suites (plan §V2-8.3, design §9 R-3b)
    // — registered after the T4 suites, per the end-of-file pattern.
    RUN_SUITE("TestEngineHostBootstrap") { TestEngineHostBootstrap(); }
    RUN_SUITE("TestEngineHostBootstrapHashAndMove") { TestEngineHostBootstrapHashAndMove(); }
    // REQ-044 P4-4: VERBATIM copy sync differential — proves the client cpp's
    // JSON helper copy (L57-318) still matches engine_host_protocol.hpp after
    // any header edit; approach ii (runtime source-text differential).
    RUN_SUITE("TestReq044VerbatimSync") { TestReq044VerbatimSync(); }
    // 261119 E1-A (CEO decision 5.a): wire-regression corpus for the
    // comment-aware JSON scanning helpers — registered right after the
    // REQ-044 verbatim suite that pins the two engine files in lockstep.
    RUN_SUITE("TestEngineHostWireCommentValidCorpus") { TestEngineHostWireCommentValidCorpus(); }
    RUN_SUITE("TestEngineHostWireCommentInvalidCorpus") { TestEngineHostWireCommentInvalidCorpus(); }
    RUN_SUITE("TestEngineHostWireCommentDifferential") { TestEngineHostWireCommentDifferential(); }
    // REQ-CP T5: worker-protocol OPTIONAL prompt_template field (both copies +
    // the worker/host connection points + the cross-repo parity pin).
    RUN_SUITE("TestReq058T5PromptTemplateField") { TestReq058T5PromptTemplateField(); }
    // REQ-045 P4-4 (item 3a-1): third-party .gguf serving core — registered
    // after the P4-3 OpenAI suites, per the end-of-file pattern.
    RUN_SUITE("TestReq045GgufRegistryResolution") { TestReq045GgufRegistryResolution(); }
    RUN_SUITE("TestReq045GgufHostConfigIdParse") { TestReq045GgufHostConfigIdParse(); }
    RUN_SUITE("TestReq045GgufSessionOpenRoundTrip") { TestReq045GgufSessionOpenRoundTrip(); }
    // REQ-045 P4-5 (item 3a-2): registration pipeline — writer round-trip,
    // id dedup policy, config user_model_id persist. Registered after the
    // P4-4 suites, per the end-of-file pattern.
    RUN_SUITE("TestReq045GgufRegistrationIdDedup") { TestReq045GgufRegistrationIdDedup(); }
    RUN_SUITE("TestReq045GgufWriterRoundTrip") { TestReq045GgufWriterRoundTrip(); }
    RUN_SUITE("TestReq045GgufConfigUserModelIdPersist") { TestReq045GgufConfigUserModelIdPersist(); }
    // REQ-046 P4-2 (Rev2 §B-4/B-3): the C1 host config-reader gate
    // (INV-B1b~B1g, functional) + the tray 4-way menu / on_select_engine
    // reconstruction pins (structural). Registered after the P4-8 suite.
    RUN_SUITE("TestReq046HostUserModelIdGate") { TestReq046HostUserModelIdGate(); }
    // REQ-060 (session 261009_0001): the host boot read of
    // engine_host.worker_idle_ms (parse + the three clamp boundaries) —
    // registered right after the REQ-046 boot-reader suite (same fixture).
    RUN_SUITE("TestReq060HostBootWorkerIdleMs") { TestReq060HostBootWorkerIdleMs(); }
    // REQ-060 F-09 (fix round): the policy > explicit > relay pin-precedence
    // contract is host_main.cpp-internal, so it is pinned as source pins.
    RUN_SUITE("TestReq060PinPrecedence") { TestReq060PinPrecedence(); }
    RUN_SUITE("TestReq051EngineRetryPolicy") { TestReq051EngineRetryPolicy(); }
    // REQ-051 (handoff §6 bullet 2): the shared UTF-8 BOM tolerance for the
    // host-side JSON readers — helper, runtime routes, structural pins.
    RUN_SUITE("TestReq051JsonBomSkipHelper") { TestReq051JsonBomSkipHelper(); }
    RUN_SUITE("TestReq051JsonReaderBomRoutes") { TestReq051JsonReaderBomRoutes(); }
    RUN_SUITE("TestReq051JsonLoaderStructuralPins") { TestReq051JsonLoaderStructuralPins(); }
    // REQ-051 U-1 FIX 1+2: the input-scaled generation cap and the decode
    // wall-clock / load-cancel split semantics. Registered after the JSON
    // loader suites, per the end-of-file pattern.
    RUN_SUITE("TestReq051ScaledGenCap") { TestReq051ScaledGenCap(); }
    RUN_SUITE("TestReq051DecodeWallClockSemantics") { TestReq051DecodeWallClockSemantics(); }
    // REQ-055: the engine host's live user-model pin (per-job live config
    // read + empty-id reset relay + engine revision bump). Registered right
    // after the REQ-054 suite it complements.
    RUN_SUITE("TestReq055LiveUserModelPin") { TestReq055LiveUserModelPin(); }
    // REQ-059: the user-model prompt ladder (trivial-template ChatML wrap +
    // completion-form retry + colon cleanup). Registered right after the
    // REQ-055 suite, per the end-of-file pattern.
    RUN_SUITE("TestReq059UserModelPrompt") { TestReq059UserModelPrompt(); }
    // 261124_0002 (session plamo-jinja): the vendored-jinja chat-template
    // path for catalog-rejected embedded templates. Registered right after
    // the REQ-059 ladder suite it extends (same translation-core cluster).
    RUN_SUITE("TestReq059JinjaChatTemplate") { TestReq059JinjaChatTemplate(); }
    // 260930_0003 (가+다): the over-budget translation path pins (budget
    // boundary 6128, paragraph chunking + stitching, head+tail fallback
    // wiring). Registered right after the REQ-059 suite (same
    // translation-core cluster).
    RUN_SUITE("TestS260930ChunkStitch") { TestS260930ChunkStitch(); }
    // v0.10.7 (261111_0001 U4): the engine decode-fix suite (sampler shape,
    // micro-chunk threshold, length-ratio decision, shipped defaults).
    // Registered right after the chunk/stitch suite (same translation-core
    // cluster). Distinct local name: the linebreak suite below owns
    // v107_linebreak_failures.
    {
        int v107_engine_decode_failures = 0;
    RUN_SUITE("RunV107EngineDecodeTests") { RunV107EngineDecodeTests(v107_engine_decode_failures); }
    }
    // R1-1 + R1-2 (session 261029_0001, v0.10.4 sweep): the output-quality gate
    // (repetition / wrong-script / meta-leakage, both rungs) and the greedy-
    // branch sampler shape. Registered right after the chunk/stitch suite (same
    // translation-core cluster, the same translation_common.hpp surface).
    RUN_SUITE("TestS261029UaOutputGate") { TestS261029UaOutputGate(); }
    // REQ-057: the served-model id echo (worker -> orchestrator -> client ->
    // app-side served-vs-expected diagnosis). Registered right after the
    // REQ-055 suite it builds on (the live pin IS the expected-id source).
    RUN_SUITE("TestReq057ServedModelEcho") { TestReq057ServedModelEcho(); }
    // R1-3 + R1-23 (session 261029_0001, v0.10.4 sweep): the served-model
    // echo names the resolution's own id (no registry re-scan) and the offline
    // fidelity probe models the shipped 8192/6128 context. Registered with the
    // REQ-057 cluster it extends.
    RUN_SUITE("TestS261029UbServedModelEchoPins") { TestS261029UbServedModelEchoPins(); }
    // M7 A-1: the per-family worker-manifest naming scheme (path resolution,
    // store enumeration, legacy fallback, translate+asr coexistence non-
    // clobber, deployment pins). Registered after the REQ-052 cluster, per
    // the end-of-file pattern.
    RUN_SUITE("TestM7WorkerManifestNaming") { TestM7WorkerManifestNaming(); }
    // REQ-CP (session 260928_0001 T1): the ClientPolicyResolver pure core —
    // schema reject / unknown-client fail-closed / alias canonicalization /
    // per-key tolerance / partial sampling / merge precedence pins.
    // Registered after the M7 suites, per the end-of-file pattern.
    RUN_SUITE("TestEngineHostClientPolicy") { TestEngineHostClientPolicy(); }
    // 261119 E1-B2b fix R19-15c (F-01 of the E1-B2b verification): the
    // hello-id canonicalizer lockstep-parity control. identity::
    // CanonicalizeHelloClientId and clientpolicy::CanonicalizeClientId live in
    // separate TUs and share no implementation, so this suite IS the standing
    // guarantee both production comments cite. Registered right after the
    // policy suite it pins (same canonicalization surface).
    RUN_SUITE("TestEngineHelloIdentityParity") { TestEngineHelloIdentityParity(); }
    // REQ-CP T2 (session 260928_0001, design §11 T2): the live client-policy
    // reader — mtime/size cache hit/miss, delete->defaults, torn-write
    // fail-closed, absent-store no-crash, per-dir cache isolation. Registered
    // right after the T1 resolver suite it consumes, per the end-of-file
    // pattern.
    RUN_SUITE("TestReq056ClientPolicyLive") { TestReq056ClientPolicyLive(); }
    // REQ-CP T3 (session 260928_0001, design §9 rows 3-5 + §11 T3 + A1): the
    // dispatcher policy integration — resolver-driven pin (legacy C1 fallback),
    // v1 sampling stamp + client-scoped session, A1 v2 body copy. Source pins
    // (no dispatcher unit seam per tech-gate A6) + a seeded-policy behavioral
    // leg. Registered right after the T2 reader suite it consumes.
    RUN_SUITE("TestReq057bT3DispatcherPolicy") { TestReq057bT3DispatcherPolicy(); }
    // REQ-CP T4 (session 260928_0001, design §8 + §9 row 6 + tech-gate A2):
    // the worker-side prompt template registry — three compiled-in template
    // bodies selected by a BuildPrompt template_ref, fail-closed to hymt2-
    // official, threaded through Translate (rung-1 only) to the worker pass-
    // through. Registered right after the T3 dispatcher suite, per the
    // end-of-file pattern.
    RUN_SUITE("TestReqCpT4PromptTemplates") { TestReqCpT4PromptTemplates(); }
    // Plan-B (REQ-B010) B-T5 pin 4: the structural client-visible-identity scan
    // pin (both dispatcher loops obtain family ONLY from the TranslatePoolEnsure
    // result `e->family`). End-of-file registration (the suite lives in an
    // end-of-file .inc after ResolveRepoFile), per the end-of-file pattern.
    RUN_SUITE("TestTranslatePoolClientVisibleIdentity") { TestTranslatePoolClientVisibleIdentity(); }
    // 261128_0001 (v0.10.11): the merge-only policy-sync writer suite — sibling
    // byte-preservation, unknown-field survival, malformed fail-closure,
    // absent-create, validation, roundtrip, atomic seam. Registered right
    // after the installer-cluster suites (the writer is the live-app
    // complement of the installer's create-if-absent policy seed).
    RUN_SUITE("TestPolicySyncWriter") { TestPolicySyncWriter(); }
    // 261128_0001 fix round 1 (R1-06/15/16/17/18/21): the hardening layer on
    // top of the writer suite — registered right after it, per the deferred
    // integration note in coder-report-policy-hardening.md.
    RUN_SUITE("TestPolicySyncHardening") { TestPolicySyncHardening(); }
    // 261128_0001 (T15): the per-model SamplingProfile activation suite —
    // registered right after the policy-sync writer it sits ABOVE in the
    // precedence chain (profile > chat client policy > compiled defaults).
    RUN_SUITE("TestGgufProfileSampling") { TestGgufProfileSampling(); }
    // B3 fix (session 260928_0001): the per-family single-instance mutex pins —
    // registered at the end of main() (the suite lives in an end-of-file .inc
    // after ResolveRepoFile), per the end-of-file pattern.
    RUN_SUITE("mf_pin::TestMutexNameForFamily") { mf_pin::TestMutexNameForFamily(); }
    RUN_SUITE("mf_pin::TestSpawnRequestFamilyPropagation") { mf_pin::TestSpawnRequestFamilyPropagation(); }
    RUN_SUITE("mf_pin::TestLaunchWorkerProcessMutexArgPin") { mf_pin::TestLaunchWorkerProcessMutexArgPin(); }
    // R1-11 (session 261029_0001, v0.10.4 sweep): the engine state-lock split
    // (request-spanning translate mutex vs short-held state lock) — structural
    // pins, the in-flight non-blocking tray seams against a live fake host, and
    // the request-time consent snapshot. Registered at the end of main(): it
    // consumes the fake-host helpers (FakeHost / T5FinishHost) defined above,
    // per the end-of-file pattern.
    RUN_SUITE("TestR111EngineStateLockDiscipline") { TestR111EngineStateLockDiscipline(); }
    RUN_SUITE("TestV0105WorkerAbortSessionPins") { TestV0105WorkerAbortSessionPins(); }
    // 261108_0002 (v0.10.6) WS1-gates: the decode-side root causes of the same
    // report (role-header strip, meta-leakage needles, amplification floors,
    // the structural single-word gate). Registered with the WS1 cluster it
    // complements (same translation_common.hpp surface).
    RUN_SUITE("TestWs1Gates") { TestWs1Gates(); }
    // 261209_0001 (v0.10.13 blocker): the trailing orphan context closer, i.e.
    // the CEO's "</context>" keyboard-typing residue. Registered with the same
    // cluster because it drives the same pure translation_common.hpp surface and
    // its section 12 re-pins the MT3/WS1 statements the new sibling must not
    // disturb, so a drift in either shows up adjacently.
    RUN_SUITE("Test261209ContextTail") { Test261209ContextTail(); }
    // 261209_0001 (v0.10.13 long-input blocker): the bounded repetition mirror
    // (N=2/3/13/261, period-2, unique-source loop, amplification, CRLF/LF).
    RUN_SUITE("TestS261209LongRepetitionFix") { TestS261209LongRepetitionFix(); }
    // 261111_0001 (v0.10.7) U6: user-model surface — the GGUF registration
    // gate, the manager activate action, the provider failure detail, and
    // the prompt-label accessor (see the include comment below).
    int v107_user_model_failures = 0;
    RUN_SUITE("RunV107UserModelTests") { RunV107UserModelTests(v107_user_model_failures); }
    // v0.10.9 (261121_0001, U-A): the shared 4-tier translation chunker and
    // the chunked-request IPC budget formulas (contracts C1/C3; see the
    // includes above). Registered at the end of main(), per the end-of-file
    // pattern.
    int translation_chunker_failures = 0;
    RUN_SUITE("RunTranslationChunkerTests") { RunTranslationChunkerTests(translation_chunker_failures); }
    // 261121_0002 (v0.10.9 leftover, T5): the multi-chunk PROGRESS + CANCEL UI
    // worker suite — pure seam predicates, the local chunk-cap parity, and the
    // structural pins over the worker / manager / cloud-loop / badge shapes.
    // Registered last, per the end-of-file pattern.
    RUN_SUITE("TestTranslationProgressCancel") { TestTranslationProgressCancel(); }
    // 261122_0001 A2 (builder draw 3): the local-engine real-time cancel seam
    // — the wire-exact cancel frame from another thread, the manager wiring
    // (mid-flight flag -> seam with the same id -> prompt Canceled), the
    // negatives, and the source pins. Registered last, per the end-of-file
    // pattern; reuses the in-file fake-host helpers.
    RUN_SUITE("TestA2LocalCancelSeam") { TestA2LocalCancelSeam(); }

    // 261122_0002 P2-B: chunk coordinator + cancel bridge.
    RUN_SUITE("TestP2BCoordinatorAndCancelBridge") { TestP2BCoordinatorAndCancelBridge(); }

    // 261124_0001 (model-load-failed error message): the wire interop runtime
    // pins, the strict-local mapping pins, the i18n wiring, and the engine/
    // consumer source pins. Self-contained (locale save/restore, read-only
    // source scans), so it rides after the ctx-pilot block.
    RUN_SUITE("Test261124ModelLoadFailed") { Test261124ModelLoadFailed(); }

    // 261203_0001 M1-03: refresh the host registry snapshot after an accepted
    // MT3 migration. Read-only source pins plus in-memory registry fixtures;
    // register before the M1-09 process-spawning suite.
    RUN_SUITE("m1_03_refresh_tests::TestM103Refresh") { m1_03_refresh_tests::TestM103Refresh(); }

    // 261203_0001 M1-03 r3 (security-reviewer-m1-r3-verify F1 CONFIRMED): the
    // unsatisfiable publication predicate is deleted from the host refresh;
    // these pins cover the positive changed-document publish contract + the
    // retire arm + a biting negative structural control (see the .inc header).
    RUN_SUITE("m1_03_refresh_tests::TestM103RefreshPublishContract") { m1_03_refresh_tests::TestM103RefreshPublishContract(); }

    // 261203_0001 M1R2-08: consent-filter pure pins (header-extracted filter,
    // serves probe injected as a bool).
    RUN_SUITE("m1r2_08_consent_filter_tests::TestM1R2_08ConsentFilter") { m1r2_08_consent_filter_tests::TestM1R2_08ConsentFilter(); }

    // 261206_0001 Wave 1A/1B: pure typed built-in model identity, formatters,
    // and EngineMenuView::local_model_identity wiring.
    RUN_SUITE("TestWave1BuiltinModelIdentity") { TestWave1BuiltinModelIdentity(); }

    // 261203_0001 SP-4a/SP-4b/SP-4c: wire, render, and app bridge suites.
    // Pure helpers plus read-only source pins; no network, UI, or child processes.
    RUN_SUITE("sp4_wire_tests::TestSp4Wire") { sp4_wire_tests::TestSp4Wire(); }

    // 261230_0001 A5/A6: custom prompt engine close-out suite (pure helpers +
    // source pins + one private-name fake host; no network, no user config).
    RUN_SUITE("custom_prompt_engine_tests::Test261231CustomPromptEngine") { custom_prompt_engine_tests::Test261231CustomPromptEngine(); }

    // 270102 Wave E4-B (E-4.6): canonical source ownership for every module in
    // the engine repo's Emebala_common, plus the zero chat-header include scan
    // over the engine src/ tree. Read-only source scans; register before the
    // process-spawning M1-09 suite.
    RUN_SUITE("e4b_boundary_tests::TestE4bBoundary") { e4b_boundary_tests::TestE4bBoundary(); }

    // 261203_0001 M1-09 (A-1): the registry gate + transaction concurrency
    // suite. Registered LAST: it spawns child processes of THIS binary (the
    // cross-process lost-update probe) and takes seconds by construction
    // (three gate-budget waits), so nothing else should queue behind it.
    RUN_SUITE("m1_09_registry_lock_tests::TestM109RegistryLock") { m1_09_registry_lock_tests::TestM109RegistryLock(); }

    return emebala_test::RunnerEpilogue();
}
