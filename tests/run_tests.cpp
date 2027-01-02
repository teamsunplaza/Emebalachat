// ===========================================================================
// Wave-C (270101): tests/run_tests.cpp is now the FULL runner (CTest CoreTests)
// assembled from modular pieces:
//   * tests/test_harness.hpp/.cpp  - shared preamble, runner state, TEST_CHECK,
//     [tag] filter + RUN_SUITE registry, capture/repo helpers, hidden-desktop
//     wrapper, cross-domain helpers moved out of .inc files;
//   * the 175 tests/*.inc includes below - UNCHANGED ORDER (source pins read
//     this file, e.g. r2_policy_openai_tests' include-order pin);
//   * tests/domain_*_body.inc - the legacy inline suite bodies sliced per
//     domain (also compiled by tests_domain_{core,engine,ui,net}.cpp);
//   * tests/tests_runner_meta.inc - the runner meta pins;
//   * main() - the complete RUN_SUITE registration list + prologue/epilogue.
// ===========================================================================
#include "test_harness.hpp"

// ---- the complete .inc include cluster (unchanged order) -------------------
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
#include "req045_openai_tests.inc"
#include "req045_gguf_tests.inc"
#include "req047_tests.inc"
#include "req048_boot_tests.inc"
#include "req048_template_tests.inc"
#include "req048_cloud_tests.inc"
#include "req048_r2_tests.inc"
#include "req050_hf_tests.inc"
#include "req051_capture_retry_tests.inc"
#include "req051_engine_retry_tests.inc"
#include "req051_openai_tests.inc"
#include "f8_openai_window_tests.inc"
#include "req051_json_loader_tests.inc"
#include "req051_decode_budget_tests.inc"
#include "req052_ui_fixes_tests.inc"
#include "req053_ui_audit_tests.inc"
#include "req054_toggle_stem_tests.inc"
#include "req055_live_pin_tests.inc"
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
#include "m7_registry_merge_uninstall_tests.inc"
#include "m7_setup_gate_mutex_tests.inc"
#include "registry_lock_tests.inc"
#include "m1_03_refresh_tests.inc"
#include "m1r2_08_consent_filter_tests.inc"
#include "translate_pool_identity_pin_tests.inc"
#include "test_isolation_pin_test.inc"
#include "bt8_installer_model_pin_tests.inc"
#include "update_checker_tests.inc"
#include "model_download_tests.inc"
#include "ws1_singleword_tests.inc"
#include "ws1_gates_tests.inc"
#include "mt3_final_fix_tests.inc"
#include "261209_context_tail_tests.inc"
#include "261209_long_repetition_tests.inc"
#include "hub_language_pair_tests.inc"
#include "owned_picker_input_guard_tests.inc"
#include "palette_user_language_tests.inc"
#include "paste_ledger_target_revision_tests.inc"
#include "target_revision_tests.inc"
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
#include "261231_phase1_pipeline_tests.inc" // 261231_P1: pipeline/clipboard Phase-1 fixes (FIX-001..FIX-005)
#include "261231_phase1_capture_tests.inc"  // 261231_P1: explain-capture privacy + hotkey restore (FIX-010/011)
#include "261231_phase2_engine_tests.inc"   // 261231_P2: engine pipe cancel-window races, spawn convoy, manifest charset (FIX-020..027)
#include "261231_phase2_routing_tests.inc"  // 261231_P2: Google capability gate, probe verdicts, rate-limit, consent cache (FIX-030/031/034/035)
#include "261231_phase2_transport_tests.inc" // 261231_P2: updater pinned map, http loopback consent, retry backoff (FIX-032/033/036/037/039/040)
#include "261231_phase2_config_tests.inc"   // 261231_P2: prompt render, unknown-key carrier, autostart, logging, RTL (FIX-038/050..055/060)
#include "261231_phase2_ui_tests.inc"       // 261231_P2: chrome buffer hardening, overlay pixel gates, loopback transport (FIX-041/061/062/063)
#include "261231_phase2_transport_seam_tests.inc" // 261231_P2: production transport seam, real WinHTTP loopback pins (FIX-041 deep)
#include "261231_custom_prompt_engine_tests.inc"
#include "account_auth_tests.inc" // 261226_0001 Wave 3 Unit F: T3-Auth suite
#include "261230_account_gate_tests.inc" // 261230: account differentiation (feature gate + portal)
#include "261226_fix1_tests.inc"   // 261226_0001 FIX-1: F1 supporter trial + F2 explain consent + F5 privacy rewrite
#include "telemetry_client_tests.inc" // 261226_0001 Wave 4a Unit G: T4a telemetry suite
#include "261227_motion_tests.inc"
#include "261227_wave2_tests.inc"
#include "261227_wave3_tests.inc"
#include "261227_wave5b_tests.inc"
#include "ws2_capture_tests.inc"
#include "ws3_config_i18n_tests.inc"
#include "ws3_tooltip_tests.inc"
#include "v107_drag_tooltip_tests.inc"
#include "v107_lang_detect_tests.inc"
#include "v107_user_model_tests.inc"
#include "v107_linebreak_tests.inc"
#include "translation_chunker_tests.inc" // v0.10.9 U-A (C1/C3): chunker + budget suite
#include "translation_progress_tests.inc"
#include "a2_local_cancel_seam_tests.inc"
#include "bt9_installer_upgrade_tests.inc"
#include "261205_display_gate_determinism_tests.inc"
#include "p5_language_picker_tests.inc"
#include "p6_ui_language_picker_tests.inc"
#include "p9a_user_languages_tests.inc"
#include "p9b2_user_language_menu_tests.inc"
#include "p9b3_user_language_dialog_tests.inc"
#include "openai_profile_tests.inc"
#include "system_prompt_tests.inc"
#include "system_prompt_editor_core_tests.inc"
#include "sp4_wire_tests.inc"
#include "sp4_render_tests.inc"
#include "sp4_app_tests.inc"
#include "system_prompt_ui_tests.inc"
#include "261229_0002_wave5_tests.inc"
#include "261226_unit_f4_tests.inc"
#include "261226_fix6_tutorial_tests.inc"
#include "261226_fix5b_tutorial_rewatch_tests.inc"
#include "261205_0002_heart_links_tests.inc"
#include "p1_u3_tests.inc"
#include "mutex_family_pin_tests.inc"
#include "p1_u5_tests.inc"
#include "p1_u1_tests.inc"
#include "p1_u2_tests.inc"
#include "p1_u4_tests.inc"
#include "p2_a_tests.inc"
#include "p2_b_tests.inc"
#include "p2_c_tests.inc"
#include "p2_d_tests.inc"
#include "r3_fix_tests.inc"
#include "p2_e_tests.inc"
#include "p2_f_tests.inc"
#include "p2_g_tests.inc"
#include "p3_c1_tests.inc"
#include "p3_c2_tests.inc"
#include "p3_c3_tests.inc"
#include "p3_c4_tests.inc"
#include "p3_c6_tests.inc"
#include "r4_fix_tests.inc"
#include "261123_followup_tests.inc"
#include "policy_sync_writer_tests.inc"
#include "policy_sync_hardening_tests.inc"
#include "r2_policy_openai_tests.inc"
#include "270101_netsec_tests.inc"
#include "270101_account_telemetry_tests.inc"
#include "270101_download_tests.inc"
#include "270101_os_input_tests.inc"
#include "270101_services_tests.inc"
#include "270101_ui_tests.inc"
#include "270101b_uia_tests.inc"
#include "gguf_profile_sampling_tests.inc"
#include "openai_temperature_config_tests.inc"
#include "openai_temperature_client_tests.inc"
#include "openai_gguf_followup_tests.inc"
#include "261128_fix_r1_remaining_tests.inc"
#include "261128_fix_r1_engine_identity_tests.inc"
#include "theme_contrast_tests.inc"
#include "sampling_i18n_tests.inc"
#include "openai_ui_router_tests.inc"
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

// ---- Wave-C domain body slices + runner meta pins ---------------------------
#include "domain_core_body.inc"
#include "domain_engine_body.inc"
// 270102 Wave E4-B (E-4.6): canonical source ownership + the engine/chat
// header-boundary scan (engine domain).
#include "270102_e4b_boundary_tests.inc"
#include "domain_ui_body.inc"
#include "domain_net_body.inc"
#include "tests_runner_meta.inc"

int main() {
    // 261203_0001 M1-09 (A-1): the cross-process probe's helper mode. When this
    // binary is re-spawned as `run_tests.exe --m109-append <dir> <prefix>
    // <count>` it appends <count> entries through the REAL registry transaction
    // and exits with the transaction status. Handled FIRST: a helper run must
    // not touch DPI, COM, the host-client path sentinels, or the sound worker.
    {
        int argc = 0;
        LPWSTR* argv = ::CommandLineToArgvW(::GetCommandLineW(), &argc);
        if (argv) {
            const std::filesystem::path repo =
                ResolveRepoFile(L"CMakeLists.txt").parent_path();
            if (!repo.empty()) {
                std::error_code chdir_ec;
                std::filesystem::current_path(repo, chdir_ec);
                if (chdir_ec) {
                    std::cout << "[WARN] repository CWD unavailable: "
                              << chdir_ec.message() << std::endl;
                }
            }
            bool helper = false;
            if (argc >= 5 &&
                std::wstring(argv[1]) == m1_09_registry_lock_tests::kHelperSwitch) {
                helper = true;
                const std::filesystem::path dir(argv[2]);
                const std::string prefix = emebalachat::ToUtf8(std::wstring(argv[3]));
                const int count = _wtoi(argv[4]);
                ::LocalFree(argv);
                return m1_09_registry_lock_tests::M109RunAppendHelper(dir, prefix, count);
            }
            (void)helper;
            ::LocalFree(argv);
        }
    }

    // 270101 FIX-075 (Finding 2): CTest [tag] filter parse. Runs BEFORE the
    // hidden-desktop re-exec so an unknown tag fails immediately (stderr +
    // exit 4) instead of spawning a desktop child that would then fail. No
    // [tag] token -> g_runner_filters stays empty -> every suite runs, the
    // historical full-run behavior of the CoreTests CTest entry.
    {
        int tag_argc = 0;
        LPWSTR* tag_argv = ::CommandLineToArgvW(::GetCommandLineW(), &tag_argc);
        if (tag_argv) {
            for (int i = 1; i < tag_argc; ++i) {
                const std::wstring arg(tag_argv[i]);
                std::wstring tag;
                bool known = false;
                if (!ParseRunnerFilterArg(arg, &tag, &known)) continue;
                if (!known) {
                    std::cerr << "ERROR: unknown test tag \"" << emebalachat::ToUtf8(arg)
                              << "\" (expected [translate-pool], [vram-gate] or "
                                 "[installer])"
                              << std::endl;
                    ::LocalFree(tag_argv);
                    return 4;
                }
                g_runner_filters.push_back(tag);
            }
            ::LocalFree(tag_argv);
        }
    }

    // 261226_0001 (v0.10.14): hidden-desktop wrapper (AGENTS.md §10 zero
    // screen intrusion; see namespace emebala_hidden_desktop above). Runs
    // after the --m109-append helper early-exit (that helper child inherits
    // our desktop and must never spin up a second hidden desktop) and BEFORE
    // the watchdog, DPI, COM, hooks or any window: the re-exec'd child is
    // born on the hidden "emebala-tests" desktop, so the whole suite process
    // - every thread, window, tray icon - lives there and can never flash on
    // the user's screen. EMEBALA_TEST_HEADLESS=0 skips it; wrapper failures
    // WARN and run inline.
    {
        int hidden_exit_code = 0;
        if (emebala_hidden_desktop::MaybeReexecOnHiddenDesktop(&hidden_exit_code)) {
            return hidden_exit_code;
        }
    }

    // 270101 FIX-075: announce the active tag filter once, in the process
    // that actually runs the suites (the hidden-desktop re-exec copies the
    // argv, so the parent parsed the filter but only the child reaches here).
    if (!g_runner_filters.empty()) {
        std::cout << "[NOTE] tag filter active:";
        for (const std::wstring& f : g_runner_filters) {
            std::cout << " [" << emebalachat::ToUtf8(f) << "]";
        }
        std::cout << std::endl;
    }

    // 261209_0001 (v0.10.13 T5 hang fix): OPT-IN outer watchdog. When
    // EMEBALA_TEST_WATCHDOG_SEC is a positive integer, a detached thread
    // aborts the whole runner (TerminateProcess, exit 3) after that many
    // seconds, converting any future environment-coupled suite stall into a
    // loud, bounded failure instead of a hung gate. Default (env unset): no
    // thread is created and behavior is byte-identical to the pre-fix
    // runner. Intended for CI/verification invocations of the stock suite.
    {
        std::size_t wd_len = 0;
        if (_wgetenv_s(&wd_len, nullptr, 0, L"EMEBALA_TEST_WATCHDOG_SEC") == 0 && wd_len > 1) {
            std::wstring wd_val(wd_len, L'\0');
            _wgetenv_s(&wd_len, &wd_val[0], wd_len, L"EMEBALA_TEST_WATCHDOG_SEC");
            while (!wd_val.empty() && wd_val.back() == L'\0') wd_val.pop_back();
            const long wd_sec = std::wcstol(wd_val.c_str(), nullptr, 10);
            if (wd_sec > 0) {
                std::thread([wd_sec] {
                    std::this_thread::sleep_for(std::chrono::seconds(wd_sec));
                    std::fprintf(stderr,
                                 "WATCHDOG: %ld s budget exhausted - aborting the runner "
                                 "(exit 3)\n",
                                 wd_sec);
                    std::fflush(stderr);
                    ::TerminateProcess(::GetCurrentProcess(), 3);
                }).detach();
                std::cout << "[NOTE] runner watchdog armed: " << wd_sec << " s" << std::endl;
            }
        }
    }

    // REQ-R15: mirror wWinMain's first step - declare Per-Monitor-V2 DPI
    // awareness BEFORE any window or DC is created in this process. The
    // runtime scaling assertions in TestDpiMixedScaling (physical window
    // sizes via GetWindowRect) are only meaningful under a DPI-aware
    // process; created-while-unaware windows also get DWM-bitmap-stretched
    // in the suite exactly like the shipped app did before this batch.
    emebalachat::ui::EnsurePerMonitorV2ProcessDpiAwareness();

    ::CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);

    // REQ-043: pin the host-client deployment probes to guaranteed-absent
    // sentinel paths for the whole suite, so TranslationManager availability
    // and model-path-migration behavior stay deterministic no matter what a
    // dev machine has installed (this one really has the host binary and the
    // common model under %LOCALAPPDATA%). Individual tests opt into a fake
    // deployment via SetPathsForTesting/SetCommonModelPathForTesting. The sole
    // live exception is TestEngineModule's EMEBALA_261209_LIVE=1 model block,
    // which restores production paths only for that block and reinstalls these
    // exact sentinels immediately afterward (F4-01, 261209_0001).
    emebalachat::engine_host::SetPathsForTesting(
        nullptr, nullptr, L"\\\\?\\NONEXISTENT_EME_HOST\\engine.exe");
    emebalachat::engine_host::SetCommonModelPathForTesting(
        L"\\\\?\\NONEXISTENT_EME_HOST\\model.gguf");
    // 261205_0002: the registry/file identity resolver is independent of the
    // client path sentinels above. Pin the pre-routing language suites to MT3;
    // hermetic manager tests below publish MT2 and restore this default.
    PublishBuiltinLanguageModel(BuiltinLanguageModel::Mt3);

    std::cout << "========================================" << std::endl;
    std::cout << "  Emebalachat C++20 Core Test Suite     " << std::endl;
    std::cout << "========================================" << std::endl;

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
    RUN_SUITE("TestGoogleTranslateModule") { TestGoogleTranslateModule(); }
    RUN_SUITE("TestGoogleHttpProfile") { TestGoogleHttpProfile(); }
    RUN_SUITE("TestRef34MapLanguageCodePins") { TestRef34MapLanguageCodePins(); }  // REF-3.4: differential pins written before the if-chain collapse
    RUN_SUITE("TestRef35JsonEscapePins") { TestRef35JsonEscapePins(); }  // REF-3.5: shared \u-escape decoder differential pins (group 3 RED before the google_translate fix)
    RUN_SUITE("TestRef36LayeredRendererPins") { TestRef36LayeredRendererPins(); }  // REF-3.6: shared renderer ownership + null-degradation + GDI-leak pins
    RUN_SUITE("TestW5C1C2BrushMeasurePins") { TestW5C1C2BrushMeasurePins(); }  // W5/C1+C2: tooltip/about scratch-brush + measured-layout cache structure pins
    RUN_SUITE("TestW6C3TrayIconFrameSelection") { TestW6C3TrayIconFrameSelection(); }  // W6/C3: tray DP-1 largest-frame selection (functional) + decoder-ownership structure pins
    RUN_SUITE("TestEngineModule") { TestEngineModule(); }
    RUN_SUITE("TestModelPathValidation") { TestModelPathValidation(); }
    RUN_SUITE("TestModelSha256Verification") { TestModelSha256Verification(); }  // F3: runtime SHA-256 pin + marker cache
    RUN_SUITE("TestModelPathNormalization") { TestModelPathNormalization(); }
    RUN_SUITE("TestConfigSnapshotThreadSafety") { TestConfigSnapshotThreadSafety(); }
    RUN_SUITE("TestTokenTruncation") { TestTokenTruncation(); }
    RUN_SUITE("TestSelectionReleaseMatrix") { TestSelectionReleaseMatrix(); }
    RUN_SUITE("TestMultiLineBlockFix") { TestMultiLineBlockFix(); }
    RUN_SUITE("TestBadgeDynamicSizing") { TestBadgeDynamicSizing(); }
    RUN_SUITE("TestTransientDragPairBadgeGuard") { TestTransientDragPairBadgeGuard(); }
    RUN_SUITE("TestI18nModule") { TestI18nModule(); }
    RUN_SUITE("TestDragToTranslateComponents") { TestDragToTranslateComponents(); }
    RUN_SUITE("TestDragIconClickShowsTooltip") { TestDragIconClickShowsTooltip(); }
    RUN_SUITE("TestDragIconClickClipboardEarlyReturn") { TestDragIconClickClipboardEarlyReturn(); }
    RUN_SUITE("TestTtsVoiceSelectionModule") { TestTtsVoiceSelectionModule(); }
    RUN_SUITE("TestHotkeyParsing") { TestHotkeyParsing(); }
    RUN_SUITE("TestPhase6HotkeyWiring") { TestPhase6HotkeyWiring(); }
    RUN_SUITE("TestBoundHotkeyDispatchOrder") { TestBoundHotkeyDispatchOrder(); }
    RUN_SUITE("TestKeyboardHookStateSyncAndDispatch") { TestKeyboardHookStateSyncAndDispatch(); }
    RUN_SUITE("TestMouseHookDebounce") { TestMouseHookDebounce(); }
    RUN_SUITE("TestUIMarshaling") { TestUIMarshaling(); }
    RUN_SUITE("TestDpiMixedScaling") { TestDpiMixedScaling(); }
    // 261128_0001 fix round 1 (R1-04/R1-05): the non-vacuous halo geometry
    // pins, registered next to the mixed-DPI window-extent suite they extend.
    RUN_SUITE("TestBadgeHaloGeometryPins") { TestBadgeHaloGeometryPins(); }
    RUN_SUITE("TestOffscreenShowConventionPin") { TestOffscreenShowConventionPin(); }
    RUN_SUITE("TestHiddenDesktopWrapperPins") { TestHiddenDesktopWrapperPins(); }  // 261226_0001: hidden-desktop wrapper pins + marker-child probe
    RUN_SUITE("TestRunnerTagFilterPins") { TestRunnerTagFilterPins(); }  // 270101 FIX-075: CTest [tag] filter pins + bogus-tag exit-4 probe
    // R1-21 (v0.10.4 sweep, 261029_0001): monitor-topology re-clamp for the
    // floating badge (undock/unplug no longer strands it off-screen). Registered
    // right after the REQ-R15 DPI suite whose clamp policy it composes with.
    RUN_SUITE("TestR121BadgeDisplayChangeReclamp") { TestR121BadgeDisplayChangeReclamp(); }
    RUN_SUITE("TestHookLifecyclePolicy") { TestHookLifecyclePolicy(); }
    // R1-14/R1-15b (v0.10.4 sweep, 261029_0001): bounded hook install handshake
    // (no unbounded join / leaked late hook) + the periodic self-heal cadence —
    // pure stepper + structural pins, registered right after the REQ-R14 suite
    // it extends, per the end-of-file pattern.
    RUN_SUITE("TestHookSelfHealResilience") { TestHookSelfHealResilience(); }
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
    RUN_SUITE("Test261231Phase1Pipeline") { Test261231Phase1Pipeline(); }
    RUN_SUITE("Test261231Phase1Capture") { Test261231Phase1Capture(); }
    RUN_SUITE("Test261231Phase2Engine") { Test261231Phase2Engine(); }
    RUN_SUITE("Test261231Phase2Routing") { Test261231Phase2Routing(); }
    RUN_SUITE("Test261231Phase2Transport") { Test261231Phase2Transport(); }
    RUN_SUITE("Test261231Phase2Config") { Test261231Phase2Config(); }
    RUN_SUITE("Test261231Phase2Ui") { Test261231Phase2Ui(); }
    RUN_SUITE("Test261231Phase2TransportSeam") { Test261231Phase2TransportSeam(); }
    // 261230 (vision trust): the three-way vision probe outcome and the
    // Unknown trust confirm (never a hard refusal on an unconfirmed catalog).
    RUN_SUITE("Test261230VisionTrust") { Test261230VisionTrust(); }
    // 261226_0001 F3b: designer Explain-popover redesign plans + narrow
    // footer-fit proof + headless frame capture (test_out PNGs).
    RUN_SUITE("TestExplainPopoverRedesignPlan") { TestExplainPopoverRedesignPlan(); }
    RUN_SUITE("TestExplainPopoverNarrowFooterFit") { TestExplainPopoverNarrowFooterFit(); }
    RUN_SUITE("TestExplainPopoverFrameCapture") { TestExplainPopoverFrameCapture(); }
    RUN_SUITE("TestUnitF4ExplainPrompt") { TestUnitF4ExplainPrompt(); }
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
    RUN_SUITE("TestImeCompositionGate") { TestImeCompositionGate(); }
    RUN_SUITE("TestShiftEnterGate") { TestShiftEnterGate(); }
    RUN_SUITE("TestLanguageSwitchingMatrix") { TestLanguageSwitchingMatrix(); }
    RUN_SUITE("TestEngineShutdownCancellation") { TestEngineShutdownCancellation(); }
    RUN_SUITE("TestEngineFallbackExeDirAnchoring") { TestEngineFallbackExeDirAnchoring(); }
    RUN_SUITE("TestBatch2VersionScrollAbout") { TestBatch2VersionScrollAbout(); }
    RUN_SUITE("TestB3LanguageSync") { TestB3LanguageSync(); }
    RUN_SUITE("TestResolveEffectiveTarget") { TestResolveEffectiveTarget(); }
    RUN_SUITE("TestResolveEffectiveSource") { TestResolveEffectiveSource(); }
    RUN_SUITE("TestPhase3LanguageContexts") { TestPhase3LanguageContexts(); }
    RUN_SUITE("TestPhase4SystemDefaults") { TestPhase4SystemDefaults(); }
    RUN_SUITE("TestB1TooltipStaleness") { TestB1TooltipStaleness(); }
    RUN_SUITE("TestR6P3MemoryLifecycle") { TestR6P3MemoryLifecycle(); }
    PublishBuiltinLanguageModel(BuiltinLanguageModel::Mt3);
    RUN_SUITE("TestR6P4LanguageRouting") { TestR6P4LanguageRouting(); }
    RUN_SUITE("TestP2EngineViews") { TestP2EngineViews(); }  // 261116_0003 P2: per-engine registry views + revived D7 routing pins
    RUN_SUITE("TestP8bCtrlF9CycleWiring") { TestP8bCtrlF9CycleWiring(); }  // 261116_0003 P8b: engine-filtered Ctrl+F9 wired at both call sites
    RUN_SUITE("TestLanguageAliasCoverage") { TestLanguageAliasCoverage(); }  // 261116_0003 P4: CLDR alias matrix + folding search matcher
    PublishBuiltinLanguageModel(BuiltinLanguageModel::Mt3);
    RUN_SUITE("TestP5LanguagePicker") { TestP5LanguagePicker(); }  // 261116_0003 P5: searchable picker pure logic (+ no-window proof)
    RUN_SUITE("TestP6UiLanguagePicker") { TestP6UiLanguagePicker(); }  // 261119_0001 P6-U1..U5: UI-locale picker (pool + mode + window + tray + dispatch)
    RUN_SUITE("TestP9aUserLanguages") { TestP9aUserLanguages(); }  // 261116_0003 P9a: user languages + capability probe (core)
    RUN_SUITE("TestP6aMenuSearchLangsStrings") { TestP6aMenuSearchLangsStrings(); }  // 261116_0003 P6a fix round (PR6-02c): MenuSearchLangs per-locale pins
    RUN_SUITE("TestP7LanguageSearchCountStrings") { TestP7LanguageSearchCountStrings(); }  // 261116_0003 P7: the picker engine-chip count phrase, 37 locales
    RUN_SUITE("TestP9b1UserLanguageStrings") { TestP9b1UserLanguageStrings(); }  // 261116_0003 P9b-1: user-language surface strings, 37 locales + ordering pin
    RUN_SUITE("TestP9b3AutoChipStrings") { TestP9b3AutoChipStrings(); }  // 261116_0003 P9b-3 U5: picker AUTO chip label, 37 locales + palette source pins
    RUN_SUITE("TestP9b2UserLanguageMenu") { TestP9b2UserLanguageMenu(); }  // 261116_0003 P9b-2: the "내 언어" group on the six menu surfaces
    RUN_SUITE("TestP9b3UserLanguageWriteSurface") { TestP9b3UserLanguageWriteSurface(); }  // 261116_0003 P9b-3 U1: user-language config write surface
    RUN_SUITE("TestP9b3UserLanguageDialog") { TestP9b3UserLanguageDialog(); }  // 261116_0003 P9b-3 U2: add-language dialog (template/refusal/derivation/bidi/fold)
    RUN_SUITE("TestFrW4cDialogDpiAndStatusPins") { TestFrW4cDialogDpiAndStatusPins(); }  // 261227 FR-W4-3: GGUF toast + three-dialog DPI font/dedupe/HC clamp
    RUN_SUITE("TestP9b3UserLanguageProbeRunner") { TestP9b3UserLanguageProbeRunner(); }  // 261116_0003 P9b-3 U3: capability-probe runner + first-use trigger (fake seam, no network)
    RUN_SUITE("TestP9b3UserLanguageManagerDialog") { TestP9b3UserLanguageManagerDialog(); }  // 261116_0003 P9b-3 U4b: manager dialog (row/rows/verb/outcome folds + template byte-walk, no window)
    RUN_SUITE("TestP9b3UserLanguageBadgeRows") { TestP9b3UserLanguageBadgeRows(); }  // 261116_0003 P9b-3 U4a: probe badge on the six menu surfaces + the two tray dialog rows (fold + structural pins)
    RUN_SUITE("TestP6bGhostSuppressionTruthTable") { TestP6bGhostSuppressionTruthTable(); }  // 261116_0003 P6b fix round 2 (PR6-33/PR6-37): behavioural ghost truth table
    RUN_SUITE("TestP6cLanguagePaletteWiring") { TestP6cLanguagePaletteWiring(); }  // 261116_0003 P6c (PR6-32/PR6-35): picker consumer + per-surface latch + tooltip resolver
    // REQ-043 (M6 T5): TestReqF4aPreloadGate / TestReq004EngineSwitchPreloadGate
    // are DELETED with the preload seams (no resident model to warm up).
#ifdef HAVE_LLAMA_CPP
    RUN_SUITE("TestP7F2GpuOffloadParams") { TestP7F2GpuOffloadParams(); }  // P7-F2: CUDA+Vulkan layer-split prevention seam
#endif
    RUN_SUITE("TestRtCMtGpuVramGate") { TestRtCMtGpuVramGate(); }  // RT-C (260926_0003): MT worker VRAM auto-gate pure decision matrix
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
    RUN_SUITE("TestReq038B5AboutRtl") { TestReq038B5AboutRtl(); }
    RUN_SUITE("TestReq040SystemDefaults37") { TestReq040SystemDefaults37(); }
    RUN_SUITE("TestReq003PiiGating") { TestReq003PiiGating(); }  // REQ-003: diag_log_content PII logging gate
    RUN_SUITE("TestReq201LogOptIn") { TestReq201LogOptIn(); }  // REQ-201: diag_log_enabled master switch
    RUN_SUITE("TestReq208PrivacyNoticeGate") { TestReq208PrivacyNoticeGate(); }  // REQ-208/T3: privacy_notice_shown flag + blocking gate seam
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
    RUN_SUITE("TestUiRemediationSourcePins") { TestUiRemediationSourcePins(); }  // 261207_0001: UI remediation refresh/raw-stem/U7/disclosure pins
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
    // REQ-044 P4-5: i18n field-order structural defense (X-macro + Korean
    // designated-initializer pilot) — registered after the P4-4 verbatim suite.
    RUN_SUITE("TestReq044I18nFieldOrder") { TestReq044I18nFieldOrder(); }
    // v0.10.5 3-theme UI (session 261104_0001): per-locale theme coverage pin
    // (36 tables carry the 4 designators, English keeps the struct defaults).
    RUN_SUITE("TestThemeI18nCoverage") { TestThemeI18nCoverage(); }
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
    // REQ-045 P4-8 (item 1): engine-unavailable modal — structural pins
    // proving the helper, the CheckComponents call site, and the SEC-ADJ
    // (0,0) marshal exist in main.cpp. Registered after the P4-5 suites.
    RUN_SUITE("TestReq045EngineUnavailableModal") { TestReq045EngineUnavailableModal(); }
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
    RUN_SUITE("TestReq046TrayMenuStructure") { TestReq046TrayMenuStructure(); }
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
    // REQ-051 (session 260921, symptoms A+B): the capture retry policy (drag
    // 3-attempt cycle through the shared CopyChordWithSettledRetry driver +
    // the Enter dropped-chord streak surfacing) and the local transient
    // engine retry policy (one identical-input retry inside the 30 s budget,
    // never a newly-cloud send). Registered after the REQ-050 cluster, per
    // the end-of-file pattern.
    RUN_SUITE("TestReq051CaptureRetryPolicy") { TestReq051CaptureRetryPolicy(); }
    RUN_SUITE("TestReq051EngineRetryPolicy") { TestReq051EngineRetryPolicy(); }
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
    // M7 A-2/A-3: the registry merge writer + uninstall protection (atomic
    // write round-trips on a temp stage, origin preservation, fail-closed
    // damage handling, installer-side structural pins). Registered right
    // after the A-1 suite, per the end-of-file pattern.
    RUN_SUITE("TestM7RegistryMergeUninstall") { TestM7RegistryMergeUninstall(); }
    // M7 A-7/A-8: the family setup-gate mutex + naming contract structural
    // pins (setup.iss source-text anchors; runtime gate behavior is the
    // physical-install domain). Registered after the A-2/A-3 suite.
    RUN_SUITE("TestM7SetupGateMutex") { TestM7SetupGateMutex(); }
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
    // Plan-B (REQ-B007) B-T7: the Chat-side test-isolation scan pin — the
    // tests/ tree (this binary's own sources) must reference the Listener app
    // image / spawn it nowhere (tools/e2e is excluded by design §7.2 as
    // documented opt-in harnesses). End-of-file registration (the suite lives
    // in an end-of-file .inc after ResolveRepoFile), per the end-of-file
    // pattern.
    RUN_SUITE("TestChatTestIsolationPin") { TestChatTestIsolationPin(); }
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
    // 261128_0001 (T15): the per-model SamplingProfile activation suite —
    // registered right after the policy-sync writer it sits ABOVE in the
    // precedence chain (profile > chat client policy > compiled defaults).
    RUN_SUITE("TestGgufProfileSampling") { TestGgufProfileSampling(); }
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
    // 261128_0001 (sampling-i18n): the 18 new StringIds' tables/counts/tokens
    // + no-missing-locale record — registered with the 261128_0001 cluster.
    RUN_SUITE("TestSamplingI18n") { TestSamplingI18n(); }
    // 261128_0001 (T14 openai-ui-router): request semantics + router-snapshot
    // source pins + profile roundtrip/refill — registered with its cluster.
    RUN_SUITE("TestOpenAiUiRouter") { TestOpenAiUiRouter(); }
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
    // B3 fix (session 260928_0001): the per-family single-instance mutex pins —
    // registered at the end of main() (the suite lives in an end-of-file .inc
    // after ResolveRepoFile), per the end-of-file pattern.
    RUN_SUITE("mf_pin::TestMutexNameForFamily") { mf_pin::TestMutexNameForFamily(); }
    RUN_SUITE("mf_pin::TestSpawnRequestFamilyPropagation") { mf_pin::TestSpawnRequestFamilyPropagation(); }
    RUN_SUITE("mf_pin::TestLaunchWorkerProcessMutexArgPin") { mf_pin::TestLaunchWorkerProcessMutexArgPin(); }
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
    // R1-11 (session 261029_0001, v0.10.4 sweep): the engine state-lock split
    // (request-spanning translate mutex vs short-held state lock) — structural
    // pins, the in-flight non-blocking tray seams against a live fake host, and
    // the request-time consent snapshot. Registered at the end of main(): it
    // consumes the fake-host helpers (FakeHost / T5FinishHost) defined above,
    // per the end-of-file pattern.
    RUN_SUITE("TestR111EngineStateLockDiscipline") { TestR111EngineStateLockDiscipline(); }
    // U-H3 (session 261029_0001, v0.10.4 sweep): the data-preservation gates —
    // R1-12 (damaged registry.json is never clobbered by a model download, with
    // its truth table + sequence + fresh-machine schema fix), R1-13 (malformed
    // config preserved as config.json.bak once), R1-24 (comment truth, empty-
    // store-dir offer gate, prompt cancel entry). Registered at the end of
    // main(): the source pins need ResolveRepoFile, per the end-of-file pattern.
    RUN_SUITE("TestR112R113DataPreservation") { TestR112R113DataPreservation(); }
    // U-J (R1-22, session 261029_0001, v0.10.4 sweep): Wave A convenience
    // quick wins — W1 tray tip / status-row composition + szTip budget, W2 the
    // shared swap planner, W3 the cycle-confirmation wiring pins, W5 the
    // hotkey display formatter. Registered at the end of main(): the
    // structural pins read tray.cpp/main.cpp from the test CWD, per the
    // end-of-file pattern.
    RUN_SUITE("TestUJQuickWins") { TestUJQuickWins(); }
    // v0.10.5 (261104_0001): Backend P2-1 numeric VersionNewer semantics and
    // the worker abort session round-trip (handoff §5). Registered at the end
    // of main(), per the end-of-file pattern.
    RUN_SUITE("TestV0105VersionNewerPins") { TestV0105VersionNewerPins(); }
    RUN_SUITE("TestV0105WorkerAbortSessionPins") { TestV0105WorkerAbortSessionPins(); }
    // 261108_0002 (v0.10.6) WS1: the single-word prompt/detection root causes —
    // the ASCII English fallback, the clean AUTO-source prompt form, and the
    // config.cpp / smart_bypass.cpp source pins. Registered at the end of
    // main() (the source-pin leg needs ResolveRepoFile), per the end-of-file
    // pattern.
    RUN_SUITE("TestWs1SingleWordDetection") { TestWs1SingleWordDetection(); }
    RUN_SUITE("TestWs1SingleWordPrompts") { TestWs1SingleWordPrompts(); }
    RUN_SUITE("TestWs1SingleWordSourcePins") { TestWs1SingleWordSourcePins(); }
    // 261108_0002 (v0.10.6) WS1-gates: the decode-side root causes of the same
    // report (role-header strip, meta-leakage needles, amplification floors,
    // the structural single-word gate). Registered with the WS1 cluster it
    // complements (same translation_common.hpp surface).
    RUN_SUITE("TestWs1Gates") { TestWs1Gates(); }
    // 261205_0001 MT3 F1/F2 (blind-qa-final report): the amplification
    // single_token_source exemption and the structural chunk-scaffold strip.
    // Registered with the WS1-gates cluster (same pure translation_common
    // surface, and the F1 pins sit directly on the amplification floors that
    // cluster pins, so a regression in either shows up adjacently).
    RUN_SUITE("TestMt3FinalFix") { TestMt3FinalFix(); }
    // 261209_0001 (v0.10.13 blocker): the trailing orphan context closer, i.e.
    // the CEO's "</context>" keyboard-typing residue. Registered with the same
    // cluster because it drives the same pure translation_common.hpp surface and
    // its section 12 re-pins the MT3/WS1 statements the new sibling must not
    // disturb, so a drift in either shows up adjacently.
    RUN_SUITE("Test261209ContextTail") { Test261209ContextTail(); }
    // 261209_0001 (v0.10.13 long-input blocker): the bounded repetition mirror
    // (N=2/3/13/261, period-2, unique-source loop, amplification, CRLF/LF).
    RUN_SUITE("TestS261209LongRepetitionFix") { TestS261209LongRepetitionFix(); }
    RUN_SUITE("hub_language_pair_tests::TestControlsAndRoles") { hub_language_pair_tests::TestControlsAndRoles(); }
    RUN_SUITE("hub_language_pair_tests::TestEnginePreviewAndDraftFold") { hub_language_pair_tests::TestEnginePreviewAndDraftFold(); }
    RUN_SUITE("hub_language_pair_tests::TestLanguageRefreshPreservesDrafts") { hub_language_pair_tests::TestLanguageRefreshPreservesDrafts(); }
    RUN_SUITE("hub_language_pair_tests::TestLocaleRelocalization") { hub_language_pair_tests::TestLocaleRelocalization(); }
    RUN_SUITE("TestOwnedPickerInputGuard") { TestOwnedPickerInputGuard(); }
    RUN_SUITE("TestPaletteUserLanguageRows") { TestPaletteUserLanguageRows(); }
    RUN_SUITE("target_revision_tests::RegisterTests") { target_revision_tests::RegisterTests(); }
    RUN_SUITE("paste_ledger_target_revision_tests::RegisterTests") { paste_ledger_target_revision_tests::RegisterTests(); }
    RUN_SUITE("TestTooltipLocaleRepaint") { TestTooltipLocaleRepaint(); }
    RUN_SUITE("tray_command_identity_tests::RegisterTests") { tray_command_identity_tests::RegisterTests(); }
    RUN_SUITE("tray_display_snapshot_tests::RegisterTests") { tray_display_snapshot_tests::RegisterTests(); }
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
    RUN_SUITE("TestWs3Tooltip") { TestWs3Tooltip(); }
    // 261111_0001 (v0.10.7) U1: the drag/tooltip dead-zone suite (live
    // Dismiss semantics + generation seam + main.cpp structural pins).
    // Registered after the WS3 cluster it complements; passing the harness
    // global directly is the documented no-double-count wiring.
    RUN_SUITE("RunV107DragTooltipTests") { RunV107DragTooltipTests(g_failed_count); }
    // 261111_0001 (v0.10.7) U2: dominant-script language detection (see the
    // include comment above). Registered after the WS cluster it complements.
    int v107_lang_detect_failures = 0;
    RUN_SUITE("RunV107LangDetectTests") { RunV107LangDetectTests(v107_lang_detect_failures); }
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

    // V10F P1-U5: tray/palette/integrator guards.
    RUN_SUITE("TestP1U5TrayPaletteGuards") { TestP1U5TrayPaletteGuards(); }

    // 261122_0002 P1-U1: FUP-01 console Enter exclusion + FUP-07 epoch-guarded
    // K + D3 terminal classes.
    RUN_SUITE("TestP1U1V10FHotfixes") { TestP1U1V10FHotfixes(); }

    // V10F P1-U2: BUG-01 badge single-click timer arm + D2 double-click DPI.
    RUN_SUITE("TestP1U2BadgeSingleClickTimerArm") { TestP1U2BadgeSingleClickTimerArm(); }
    RUN_SUITE("TestP1U2MouseDoubleClickDpiTolerance") { TestP1U2MouseDoubleClickDpiTolerance(); }

    // 261122_0002 P1-U4: BUG-07/08 + E1 + E3 + BUG-09 backend fixes.
    RUN_SUITE("TestP1U4BackendFixes") { TestP1U4BackendFixes(); }

    // 261122_0002 P2-A: abortable cloud/download transport + SSE streaming.
    RUN_SUITE("p2_a_tests::P2ARegisterTests") { p2_a_tests::P2ARegisterTests(); }

    // 261122_0002 P2-B: chunk coordinator + cancel bridge.
    RUN_SUITE("TestP2BCoordinatorAndCancelBridge") { TestP2BCoordinatorAndCancelBridge(); }

    // V10F P2-C: tooltip surface (width tiers / pin / preview / RTL / LCID).
    RUN_SUITE("TestP2CTooltipSurface") { TestP2CTooltipSurface(); }

    // 261122_0002 P2-D: worker/input pipeline fixes.
    RUN_SUITE("TestP2DV10FWorkerPipeline") { TestP2DV10FWorkerPipeline(); }

    // 261122_0002 round-1 FIX-UNIT R3: worker/hook/config fix pins.
    RUN_SUITE("r3_fix_tests::R3RegisterTests") { r3_fix_tests::R3RegisterTests(); }

    // 261122_0002 P2-E: download dialog + About updater cancel.
    RUN_SUITE("p2_e_tests::P2ERegisterTests") { p2_e_tests::P2ERegisterTests(); }

    // V10F P2-F: unified cancel / ctx / history / L4.
    RUN_SUITE("TestP2FV10FMainReadingUnification") { TestP2FV10FMainReadingUnification(); }

    // 261122_0002 P2-G: L2-B history ring + editor window plan + RISK-04 poll
    // refresh.
    RUN_SUITE("p2_g_tests::P2GRegisterTests") { p2_g_tests::P2GRegisterTests(); }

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

    // 261124_0001 (model-load-failed error message): the wire interop runtime
    // pins, the strict-local mapping pins, the i18n wiring, and the engine/
    // consumer source pins. Self-contained (locale save/restore, read-only
    // source scans), so it rides after the ctx-pilot block.
    RUN_SUITE("Test261124ModelLoadFailed") { Test261124ModelLoadFailed(); }

    // 261129_0001 (urgent v0.10.11 replacement): the [모델 설정] activation
    // button equivalence + residency-toggle retirement pins. Self-contained
    // (locale save/restore, read-only source scans, its own temp dir), so it
    // rides last with the other source-pin blocks.
    RUN_SUITE("urgent_261129_tests::RegisterTests") { urgent_261129_tests::RegisterTests(); }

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

    // 261203_0001 SP-1: the Option 2 system-prompt config/inheritance core.
    // Self-contained (in-memory AppConfig fixtures only, no shared state, no
    // child processes), so it rides after the M1 suites and before the
    // process-spawning M1-09 suite that stays registered last.
    RUN_SUITE("system_prompt_tests::TestSystemPromptPresetConfigCore") { system_prompt_tests::TestSystemPromptPresetConfigCore(); }
    RUN_SUITE("system_prompt_tests::TestSystemPromptConfigCore") { system_prompt_tests::TestSystemPromptConfigCore(); }
    RUN_SUITE("system_prompt_editor_core_tests::TestSystemPromptEditorCore") { system_prompt_editor_core_tests::TestSystemPromptEditorCore(); }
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

    // 261203_0001 SP-4a/SP-4b/SP-4c: wire, render, and app bridge suites.
    // Pure helpers plus read-only source pins; no network, UI, or child processes.
    RUN_SUITE("sp4_wire_tests::TestSp4Wire") { sp4_wire_tests::TestSp4Wire(); }
    RUN_SUITE("sp4_render_tests::TestSp4Render") { sp4_render_tests::TestSp4Render(); }
    RUN_SUITE("sp4_app_tests::TestSp4App") { sp4_app_tests::TestSp4App(); }

    // 261230_0001 A5/A6: custom prompt engine close-out suite (pure helpers +
    // source pins + one private-name fake host; no network, no user config).
    RUN_SUITE("custom_prompt_engine_tests::Test261231CustomPromptEngine") { custom_prompt_engine_tests::Test261231CustomPromptEngine(); }

    // 261226_0001 Wave 4a Unit G (T4a telemetry): payload builder + hard-ban
    // allowlist, consent state machine, counting transport seam, config keys,
    // i18n, consent dialog and Hub Tab 4 pins. Self-contained (temp dirs +
    // hidden windows), registered before the process-spawning M1-09 suite.
    RUN_SUITE("telemetry_tests::RunTelemetrySuite") { telemetry_tests::RunTelemetrySuite(); }

    // 261227 1T: Wave 1 test owner (Unit 1T) — motion primitives + scheduler +
    // Wave 1 foundation pins. Self-contained (restores the reduced-motion env
    // hook, owns its offscreen HWND), registered before the process-spawning
    // M1-09 suite that stays last.
    RUN_SUITE("motion_scheduler_tests::RegisterTests") { motion_scheduler_tests::RegisterTests(); }

    // 261227 2T: Wave 2 source-order and light behavior contracts for 2A..2H.
    RUN_SUITE("wave2_tests::RegisterTests") { wave2_tests::RegisterTests(); }

    // 261227 3C: Wave 3 source pins for 3A chrome and 3B hub.
    RUN_SUITE("wave3_tests::RegisterTests") { wave3_tests::RegisterTests(); }

    // 261227 5B: Wave 5 i18n StringId pins (3 remaining hardcoded labels).
    RUN_SUITE("wave5b_tests::RegisterTests") { wave5b_tests::RegisterTests(); }

    // 270101 W1R: wave-1-report remediation suites (registered before the
    // process-spawning M1-09 suite that stays last).
    RUN_SUITE("netsec_tests::RunNetSecSuite") { netsec_tests::RunNetSecSuite(); }
    RUN_SUITE("account_telemetry_tests::RunAccountTelemetrySuite") { account_telemetry_tests::RunAccountTelemetrySuite(); }
    RUN_SUITE("download_tests::RunDownloadSuite") { download_tests::RunDownloadSuite(); }
    RUN_SUITE("os_input_tests::RunOsInputSuite") { os_input_tests::RunOsInputSuite(); }
    RUN_SUITE("services_tests::RunServicesSuite") { services_tests::RunServicesSuite(); }
    RUN_SUITE("ui_270101::Test270101UiDefects") { ui_270101::Test270101UiDefects(); }
    RUN_SUITE("uia_tests::RunUiaSuite") { uia_tests::RunUiaSuite(); }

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

    std::cout << "========================================" << std::endl;
    std::cout << "Total Checks: " << g_test_count << std::endl;
    std::cout << "Failures:     " << g_failed_count << std::endl;
    if (!g_runner_filters.empty()) {
        std::cout << "Tag filter:   " << g_runner_ran_suites << " suite(s) ran, "
                  << g_runner_skipped_suites << " skipped" << std::endl;
    }
    std::cout << "========================================" << std::endl;

    ::CoUninitialize();

    // 260922_0001 P5-fix: A8 turned sound playback into a resident worker
    // thread; TestSoundModule() starts it via PlaySoundAsync(), but the test
    // binary previously exited without joining it (only main.cpp's shutdown
    // path called ShutdownSound()), so process teardown raced the live worker
    // and terminated with fail-fast 0xC0000409. Join here before EITHER return
    // path (pass or fail). Idempotent-safe when no worker was ever created.
    emebalachat::ShutdownSound();

    // 270101 FIX-075 (Finding 2): a [tag] filter that matches zero suites is a
    // loud failure (exit 5), never a green zero-check run. The CoreTests entry
    // (no filter) is unaffected.
    if (!g_runner_filters.empty() && g_runner_ran_suites == 0) {
        std::cerr << "ERROR: tag filter matched no suites (" << g_runner_skipped_suites
                  << " skipped) - check kRunnerSuiteTags" << std::endl;
        return 5;
    }

    if (g_failed_count == 0) {
        std::cout << ">>> ALL CORE TESTS PASSED SUCCESSFULLY! <<<" << std::endl;
        return 0;
    } else {
        std::cerr << ">>> TEST FAILURES DETECTED! <<<" << std::endl;
        return 1;
    }
}
