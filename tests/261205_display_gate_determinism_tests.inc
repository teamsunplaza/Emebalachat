// ---------------------------------------------------------------------------
// R3-03 (261205_0002_session_v01012-completion, deepseek R2 P2-2): the
// installer DISPLAY-text gate must be self-isolating across probe runs.
// The pre-fix gate selected the first TWizardForm whose TITLE matched the
// fixed probe name, treated any visible #32770 owned by the (cross-contaminated)
// tracked-pid set as an error, and killed title-matching wizards in main()'s
// finally - so a leftover/concurrent probe's "Exit Setup?" dialog failed the
// gate on byte-identical inputs, and unrelated windows could be terminated.
//
// Authority:
//   docs/261205_0002_session_v01012-completion/r2-code-review-deepseekv41flash.md
//     finding P2-2 + fix-list-3.md R3-03 ("bind runs to the launched PID/
//     unique AppId, ... handle the exit dialog, and rerun twice").
//
// PINS (pure ResolveRepoFile source pins against
// tools/check_installer_display_text.py - the same idiom as the M7/B-T8/B-T9
// installer-cluster pins; runtime behavior is exercised by running the gate,
// which needs an interactive desktop):
//   1. unique per-run AppName/AppId token (a stale probe can never share the
//      title that the secondary title check looks for);
//   2. launched-process-tree ownership (Toolhelp32 walk + creation-time guard
//      against PID reuse) as the ownership authority;
//   3. window selection and dialog scans are ownership-bound (pid in owned);
//   4. kill path re-verifies the process instance before terminating;
//   5. exit-dialog handling answers the confirm via posted button click;
//   6. the old title-only selector / title-sweep kill is GONE.
// ---------------------------------------------------------------------------

void TestDisplayGateDeterminismPins() {
    std::cout << "[RUN] Testing display-gate determinism pins (R3-03)..." << std::endl;
    const int failures_before = g_failed_count;

    const std::filesystem::path gate =
        ResolveRepoFile(L"tools\\check_installer_display_text.py");
    if (gate.empty()) {
        std::cout << "[SKIP] tools/check_installer_display_text.py not resolvable; "
                     "R3-03 gate pins skipped." << std::endl;
        return;
    }
    std::ifstream in(gate, std::ios::binary);
    const std::string src((std::istreambuf_iterator<char>(in)),
                          std::istreambuf_iterator<char>());

    // 1) unique per-run probe identity (AppId derives from AppName in Inno)
    TEST_CHECK(src.find("secrets.token_hex") != std::string::npos &&
                   src.find("InstDispGate-{os.getpid():x}-") != std::string::npos,
               "R3-03: the probe AppName carries a per-run token "
               "(pid + random hex) so stale/concurrent probes cannot share it");
    TEST_CHECK(src.find("AppName={PROBE_APP_NAME}") != std::string::npos,
               "R3-03: the probe compiles the run-unique name into AppName");

    // 2) launched-process-tree ownership + PID-reuse guard
    TEST_CHECK(src.find("CreateToolhelp32Snapshot") != std::string::npos &&
                   src.find("def collect_owned_pids(") != std::string::npos,
               "R3-03: ownership is the launched process tree (Toolhelp32 walk)");
    TEST_CHECK(src.find("def process_creation_time(") != std::string::npos &&
                   src.find("ft < not_before - FILETIME_SLACK") != std::string::npos,
               "R3-03: tree adoption rejects processes older than the launch "
               "stamp (PID-reuse guard)");
    TEST_CHECK(src.find("collect_owned_pids(proc.pid, launch_ft)") != std::string::npos,
               "R3-03: the tree is rooted at the Popen'd probe process");

    // 3) every window selection / dialog scan is ownership-bound
    TEST_CHECK(src.find("def owned_wizards(") != std::string::npos &&
                   src.find("window_pid(h) in owned") != std::string::npos,
               "R3-03: wizard selection and dialog scans require tree ownership");
    TEST_CHECK(src.find("def error_dialogs(owned: dict[int, int])") != std::string::npos,
               "R3-03: the #32770 scan is keyed by the owned pid set only");

    // 4) kill path re-verifies the process instance before terminating
    TEST_CHECK(src.find("def kill_owned(") != std::string::npos &&
                   src.find("process_creation_time(pid) != adopted_ft") != std::string::npos,
               "R3-03: termination re-verifies the creation FILETIME match "
               "(never kills a reused PID)");

    // 5) exit-dialog handling: posted button click, no foreground interaction
    TEST_CHECK(src.find("BM_CLICK") != std::string::npos &&
                   src.find("GetDlgCtrlID") != std::string::npos &&
                   src.find("def answer_exit_dialogs(") != std::string::npos,
               "R3-03: the wizard's exit confirm is answered via posted "
               "BM_CLICK on its IDYES/IDOK button");
    TEST_CHECK(src.find("SetForegroundWindow") == std::string::npos &&
                   src.find("SendInput") == std::string::npos &&
                   src.find("SetCursorPos") == std::string::npos,
               "R3-03: the gate performs no foreground activation or synthetic "
               "input (headless rule preserved)");

    // 6) the title-only selector and the title-sweep kill are gone
    TEST_CHECK(src.find("def probe_wizards(") == std::string::npos &&
                   src.find("for h, pid in probe_wizards():") == std::string::npos,
               "R3-03: the title-only wizard selector (and its cleanup sweep) "
               "is gone");
    TEST_CHECK(src.find("kill_pid(") == std::string::npos,
               "R3-03: the unverified TerminateProcess helper is gone; only "
               "kill_owned remains");
    TEST_CHECK(src.find("RUN_OWNED_REGISTRY") != std::string::npos,
               "R3-03: the main() safety net reaps only this run's adopted "
               "trees (registered ownership), never title matches");

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] R3-03 display-gate determinism pins passed." << std::endl;
    } else {
        std::cout << "[FAIL] R3-03 display-gate determinism pins: "
                  << (g_failed_count - failures_before) << " check(s) failed." << std::endl;
    }
}
