// ============================================================================
// REQ-043 (M6 T5, plan §V2-8.6): embedded-engine removal suites. Staged as a
// session .inc file (same staging contract as the T2/T3/T4 suites) — included
// by tests/run_tests.cpp AFTER the pre-existing test bodies (they see the
// TEST_CHECK harness, the `using namespace emebalachat` alias and every
// project include; IntelliSense standalone analysis of this file alone shows
// false "undefined identifier" noise, exactly like the T2-T4 .inc files).
// Defines TestEngineHostOnlyRouting + TestEngineCloudConsentRegression.
//
// Scope discipline (design §5 (4)): the pipe-level fallback matrix
// (busy/timeout/model_missing/io convergence INSIDE the client) stays covered
// by the pre-existing TestEngineHostClient FakeHost suites — these suites pin
// only the T5 MANAGER-level contract:
//   * the local source is EXCLUSIVELY the shared inference host —
//     IsLocalModelAvailable == HostCouldServeLocked (no embedded model file);
//   * the §V2-8.6 failure-UX convergence (repair streak + consented cloud +
//     honest disabled-guidance failure);
//   * the cloud-consent gates (H2 / Auto contract) are UNCHANGED;
//   * the REQ-R16 shutdown latch survives the embedded-engine removal.
// The live fake-host legs reuse the SAME helpers (TestPipeName/TestTokenPath/
// WriteTestToken/FakeHost) declared in run_tests.cpp's anonymous namespace
// BEFORE this include — internal-linkage names stay visible to the rest of
// the translation unit, so this file links against them directly.
// ============================================================================

// 261209_0001 (v0.10.13 T5 hang fix): PROCESSENTRY32W/Process32FirstW for
// the arm-phase no-spawn marker (child enumeration). Self-contained header;
// the runner TU already has windows.h.
#include <tlhelp32.h>

// 261209_0001 (v0.10.13 T5 hang fix) + R-09: enumerate this process's LIVE child
// processes whose image path ends with `image_tail` (the PID-tagged arm
// fixture name), terminate them (they are by construction processes THIS
// TEST spawned - with the client's spawn path pinned off none may exist),
// and report them. Snapshot and enumeration outcomes are PROPAGATED
// (261209_0001 R-09/F2-04): failures are NOT the same as "no children", so the
// caller emits an explicit documented SKIP instead of a vacuous empty PASS.
// When both checks succeed, the marker asserts `pids.empty()`, so a regression
// that re-launches the arm exe fails loudly instead of leaking a stray process.
// Only ERROR_NO_MORE_FILES from Process32First/Next is normal enumeration end.
struct T5ArmReapResult {
    bool snapshot_ok = false;
    DWORD snapshot_error = 0;
    bool enumeration_ok = false;
    DWORD enumeration_error = 0;
    std::vector<DWORD> pids;
};

using T5Process32Callback = BOOL (WINAPI*)(HANDLE, LPPROCESSENTRY32W);

static T5ArmReapResult T5ArmReapSpawnedChildren(
    const std::wstring& image_tail,
    T5Process32Callback process_first = ::Process32FirstW,
    T5Process32Callback process_next = ::Process32NextW) {
    auto ascii_lower = [](std::wstring s) {
        for (wchar_t& c : s) c = (c >= L'A' && c <= L'Z') ? static_cast<wchar_t>(c + 32) : c;
        return s;
    };
    const std::wstring tail = ascii_lower(image_tail);
    const DWORD self = ::GetCurrentProcessId();
    T5ArmReapResult result;
    HANDLE snap = ::CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) {
        result.snapshot_error = ::GetLastError();
        return result;
    }
    result.snapshot_ok = true;
    PROCESSENTRY32W pe{};
    pe.dwSize = sizeof(pe);
    BOOL ok = process_first(snap, &pe);
    while (ok) {
        if (pe.th32ProcessID == self || pe.th32ParentProcessID != self) {
            ok = process_next(snap, &pe);
            continue;
        }
        const std::wstring img = ascii_lower(pe.szExeFile);
        if (img.size() < tail.size() ||
            img.compare(img.size() - tail.size(), tail.size(), tail) != 0) {
            ok = process_next(snap, &pe);
            continue;
        }
        result.pids.push_back(pe.th32ProcessID);
        HANDLE h = ::OpenProcess(PROCESS_TERMINATE | SYNCHRONIZE, FALSE, pe.th32ProcessID);
        if (h) {
            ::TerminateProcess(h, 9);
            ::WaitForSingleObject(h, 2000);
            ::CloseHandle(h);
        }
        ok = process_next(snap, &pe);
    }
    const DWORD enumeration_error = ::GetLastError();
    ::CloseHandle(snap);
    if (enumeration_error != ERROR_NO_MORE_FILES) {
        result.enumeration_error = enumeration_error;
        return result;
    }
    result.enumeration_ok = true;
    return result;
}

static BOOL WINAPI T5ProcessFirstNoMoreFiles(HANDLE, LPPROCESSENTRY32W) {
    ::SetLastError(ERROR_NO_MORE_FILES);
    return FALSE;
}

static BOOL WINAPI T5ProcessFirstAccessDenied(HANDLE, LPPROCESSENTRY32W) {
    ::SetLastError(ERROR_ACCESS_DENIED);
    return FALSE;
}

static BOOL WINAPI T5ProcessNextAccessDenied(HANDLE, LPPROCESSENTRY32W) {
    ::SetLastError(ERROR_ACCESS_DENIED);
    return FALSE;
}

static BOOL WINAPI T5ProcessFirstOtherProcess(HANDLE, LPPROCESSENTRY32W pe) {
    pe->th32ProcessID = 1;
    pe->th32ParentProcessID = 2;
    pe->szExeFile[0] = L'\0';
    return TRUE;
}

void TestT5ArmEnumerationFailureShapes() {
    std::cout << "[RUN] Testing T5 process enumeration failure shapes (261209 F2-04)..."
              << std::endl;
    const int failures_before = g_failed_count;

    const T5ArmReapResult ended = T5ArmReapSpawnedChildren(
        L"eme_t5_arm_host_failure_shape.exe", T5ProcessFirstNoMoreFiles,
        T5ProcessNextAccessDenied);
    TEST_CHECK(ended.snapshot_ok && ended.enumeration_ok && ended.pids.empty(),
               "T5 F2-04: Process32First ERROR_NO_MORE_FILES is a successful empty enumeration");

    const T5ArmReapResult first_failed = T5ArmReapSpawnedChildren(
        L"eme_t5_arm_host_failure_shape.exe", T5ProcessFirstAccessDenied,
        T5ProcessNextAccessDenied);
    TEST_CHECK(first_failed.snapshot_ok && !first_failed.enumeration_ok &&
                   first_failed.enumeration_error == ERROR_ACCESS_DENIED &&
                   first_failed.pids.empty(),
               "T5 F2-04: Process32First failure propagates its distinct non-empty "
               "error metadata (enumeration_error set, pids empty)");

    const T5ArmReapResult next_failed = T5ArmReapSpawnedChildren(
        L"eme_t5_arm_host_failure_shape.exe", T5ProcessFirstOtherProcess,
        T5ProcessNextAccessDenied);
    TEST_CHECK(next_failed.snapshot_ok && !next_failed.enumeration_ok &&
                   next_failed.enumeration_error == ERROR_ACCESS_DENIED &&
                   next_failed.pids.empty(),
               "T5 F2-04: Process32Next failure propagates even after a valid process row");

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] T5 process enumeration failure shapes passed." << std::endl;
    }
}

// Joins a fake server even when the client never connected (same pattern as
// TestEngineHostClient's local `finish` lambda; a plain join would deadlock
// on the pending overlapped ConnectNamedPipe).
static void T5FinishHost(FakeHost& h, std::thread& t) {
    // REQ-043 (M6 T5 debug): close the engine-host client session BEFORE
    // joining the fake-host thread. The client holds a cached pipe handle
    // (g_session.pipe) after Translate(); without closing it, the FakeHost
    // serve thread blocks forever in its next ReadFile, and join() deadlocks
    // (the exact hang the T5 suite exhibited). This mirrors the
    // OverrideGuard::reset() + finish() ordering in TestEngineHostClient.
    emebalachat::engine_host::SetPathsForTesting(nullptr, nullptr, nullptr);
    h.Stop();
    if (t.joinable()) t.join();
}

// Chat routing = host-only. Exercises TranslationManager availability and the
// §V2-8.6 failure-UX convergence against the engine-host client test seams.
void TestEngineHostOnlyRouting() {
    std::cout << "[RUN] Testing T5 host-only routing + failure UX (REQ-043 M6 T5)..." << std::endl;
    // 261209 F3-02: capture the parent failure baseline BEFORE the sub-suite
    // runs, so a failing F2-04 shape also fails this suite's final banner
    // (the sub-suite can no longer be masked by the parent PASS).
    const int failures_before = g_failed_count;
    TestT5ArmEnumerationFailureShapes();
    namespace ehc = emebalachat::engine_host;
    using emebalachat::EngineType;
    using emebalachat::EngineHostConfig;
    using emebalachat::TranslationManager;
    using emebalachat::TranslationStatus;
    using emebalachat::GoogleTranslate;

    // REQ-043 (M6 T5 debug): the T5 suites pin the MANAGER-level routing
    // contract (host-only local source, failure-UX convergence, consent
    // gates) — NOT the live cloud network. The live Google Translate path
    // is already covered end-to-end by TestGoogleTranslateModule and
    // TestEngineModule; the T5 suites must be hermetic so they never hang
    // on a WinHTTP stall. Engage the test-only cloud-block hook for the
    // whole suite: every manager->cloud_call() seam now returns the honest
    // EngineFailed outcome deterministically (the exact same shape the
    // original network-dependent assertions accepted as their failure arm).
    GoogleTranslate::SetCloudBlockedForTesting(true);

    // 261209_0001 (v0.10.13 T5 hang fix): source-span contract pin — leg 3d
    // must pin spawn=false exactly like legs 3a-3c. The behavioral no-spawn
    // marker at the arm leg is the primary evidence; this pin catches a
    // bare-default revert even on machines where a spawned child could exit
    // before the enumeration observes it.
    {
        const std::filesystem::path self_inc =
            ResolveRepoFile(L"tests\\m6_engine_host_embedded_removal_tests.inc");
        if (self_inc.empty()) {
            std::cout << "[SKIP] m6_engine_host_embedded_removal_tests.inc not resolvable; "
                         "261209 no-spawn pin skipped." << std::endl;
        } else {
            std::ifstream in(self_inc, std::ios::binary);
            const std::string src((std::istreambuf_iterator<char>(in)),
                                  std::istreambuf_iterator<char>());
            // 261209_0001: rfind (not find) — the pin's own search literals
            // occur lexically BEFORE leg 3d inside this very block; the last
            // occurrence of the start marker is the real leg-3d comment, and
            // the first end marker after it is the real T5FinishHost call.
            const size_t leg3d_pos = src.rfind("// 3d. success clears the streak");
            const size_t leg3d_end = leg3d_pos == std::string::npos
                                         ? std::string::npos
                                         : src.find("T5FinishHost(ok, to);", leg3d_pos);
            const std::string leg3d_scope =
                (leg3d_pos != std::string::npos && leg3d_end != std::string::npos)
                    ? src.substr(leg3d_pos, leg3d_end - leg3d_pos)
                    : "";
            TEST_CHECK(!leg3d_scope.empty() &&
                           leg3d_scope.find("leg3d_cfg.spawn = false") != std::string::npos,
                       "261209: leg 3d pins spawn=false (no bare EngineHostConfig{} default)");
            TEST_CHECK(leg3d_scope.find("SetEngineHostConfig(EngineHostConfig{})") ==
                           std::string::npos,
                       "261209: leg 3d passes no bare-default EngineHostConfig{} (spawn=true)");
            // 261209 F3-01: the four caller needles are searched inside
            // leg3d_scope (extracted above), NOT the whole file. The pin's
            // own literals occur lexically BEFORE leg 3d, so a src.find would
            // match the pin itself and could never catch removal of the real
            // caller branch.
            TEST_CHECK(leg3d_scope.find("} else if (!t5_arm_reap.enumeration_ok)") !=
                           std::string::npos &&
                       leg3d_scope.find(
                           "[SKIP] T5 no-spawn marker UNVERIFIED: Process32First/Next") !=
                           std::string::npos &&
                       leg3d_scope.find("TEST_CHECK(t5_arm_reap.pids.empty()") !=
                           std::string::npos &&
                       leg3d_scope.find("leg3d_cfg.spawn = false") != std::string::npos,
                       "261209 F2-04: caller SKIPs enumeration errors, asserts only complete scans, pins no-spawn");
            // 261209 F3-01 negative control: prove the caller pin is falsifiable
            // — deleting the real caller enumeration branch (simulated on a copy
            // of the extracted scope) must remove the caller needles. If a
            // future edit re-satisfies the pin from its own literals, this
            // control fails instead of passing vacuously.
            std::string caller_deleted = leg3d_scope;
            const size_t caller_branch_pos =
                caller_deleted.find("} else if (!t5_arm_reap.enumeration_ok)");
            if (caller_branch_pos != std::string::npos) {
                const size_t pids_pos =
                    caller_deleted.find("TEST_CHECK(t5_arm_reap.pids.empty()",
                                        caller_branch_pos);
                const size_t stmt_end =
                    pids_pos == std::string::npos
                        ? std::string::npos
                        : caller_deleted.find(");", pids_pos);
                if (stmt_end != std::string::npos) {
                    caller_deleted.erase(caller_branch_pos,
                                         stmt_end + 2 - caller_branch_pos);
                }
            }
            TEST_CHECK(caller_deleted.find("} else if (!t5_arm_reap.enumeration_ok)") ==
                           std::string::npos &&
                       caller_deleted.find(
                           "[SKIP] T5 no-spawn marker UNVERIFIED: Process32First/Next") ==
                           std::string::npos &&
                       caller_deleted.find("TEST_CHECK(t5_arm_reap.pids.empty()") ==
                           std::string::npos,
                       "261209 F3-01: negative control - deleting the caller branch removes the caller needles");
        }
    }

    wchar_t tmp[MAX_PATH] = {};
    GetTempPathW(MAX_PATH, tmp);
    const std::wstring pid = std::to_wstring(GetCurrentProcessId());
    const auto empty_store = std::filesystem::path(tmp) /
        ("eme_t5_empty_store_" + std::to_string(GetCurrentProcessId()));
    std::filesystem::create_directories(empty_store);
    ScopedLocalAppData empty_store_env(empty_store);

    // (1) No host deployed: strict local + no local source -> honest missing
    //     leg; Auto -> cloud (Zero-Install name). The embedded-engine API
    //     surface (PreloadLocalModel/UnloadLocalModel) no longer exists.
    ehc::SetPathsForTesting(nullptr, nullptr,
        (std::wstring(tmp) + L"eme_t5_absent_" + pid + L".exe").c_str());
    {
        TranslationManager strict(EngineType::LocalLlama, "D:\\no_such_dir\\model.gguf");
        TEST_CHECK(!strict.IsLocalModelAvailable(),
                   "T5: no host -> local availability false (semantic shift: host-serving, not a file)");
        TEST_CHECK(strict.GetActiveEngineName() ==
                       ToUtf8(I18n::Get(StringId::LocalModelUnavailable)),
                   "T5: no host -> strict local keeps the localized unavailable name");
        TEST_CHECK(strict.GetActiveEngineName().find("Google") == std::string::npos,
                   "T5: missing-leg name carries no Google substring (tray checkmark contract)");

        TranslationStatus st = TranslationStatus::Ok;
        std::wstring res = strict.Translate(L"hello", "KO", "EN", &st);
        TEST_CHECK(res.empty() && st == TranslationStatus::LocalModelMissing,
                   "T5: strict local with no host pre-blocks LocalModelMissing (no cloud masquerade)");

        TranslationManager auto_mgr(EngineType::Auto, "");
        TEST_CHECK(auto_mgr.GetActiveEngineName() == "Google Translate (Zero-Install)",
                   "T5: no host -> Auto demotes to the zero-install cloud leg");
        TEST_CHECK(auto_mgr.GetActiveEngineName().find("Shared Host") == std::string::npos,
                   "T5: no host -> Auto never claims the shared-host local leg");
        TEST_CHECK(auto_mgr.HostFailureStreak() == 0,
                   "T5: a fresh manager starts with a clean repair streak");
    }

    // (2) Host deployed (fake exe stat'ed only): IsLocalModelAvailable ==
    //     host gate; Auto/local both route local; disabling the block demotes.
    const std::wstring fake_exe = std::wstring(tmp) + L"eme_t5_host_" + pid + L".exe";
    {
        std::ofstream f(fake_exe, std::ios::binary);
        f << "MZ";
    }
    // R1-7 (session 261029_0001, v0.10.4 sweep): the live fake-host legs below
    // are served from THIS process, so the client's pipe-server identity gate
    // resolves the peer image to the test runner itself. The expected host path
    // must therefore be that same image (a temp .exe would be a squatter shape
    // and is now refused fail-closed). Section (2) keeps fake_exe: it only
    // exercises the existence gate, never a live pipe.
    wchar_t self_exe[MAX_PATH] = {0};
    ::GetModuleFileNameW(nullptr, self_exe, MAX_PATH);
    const std::wstring live_host_exe(self_exe);
    ehc::SetPathsForTesting(nullptr, nullptr, fake_exe.c_str());
    {
        EngineHostConfig off;
        off.enabled = false;
        TranslationManager strict(EngineType::LocalLlama, "");
        strict.SetEngineHostConfig(off);
        TEST_CHECK(!strict.IsLocalModelAvailable(),
                   "T5: engine_host disabled -> local availability false even with the binary present");
        TEST_CHECK(strict.GetActiveEngineName() ==
                       ToUtf8(I18n::Get(StringId::LocalModelUnavailable)),
                   "T5: engine_host disabled -> strict local keeps the localized unavailable label");

        EngineHostConfig on;  // defaults: enabled=true
        on.spawn = false;
        TranslationManager auto_mgr(EngineType::Auto, "");
        auto_mgr.SetEngineHostConfig(on);
        TEST_CHECK(auto_mgr.IsLocalModelAvailable(),
                   "T5: host enabled+present -> local availability true (no model file involved)");
        // 261205_0002 S6 (D1): the empty store is Absent - the shared-host leg
        // is still active (availability/routing unchanged) but the DISPLAY
        // must not claim MT3.
        TEST_CHECK(auto_mgr.GetActiveEngineName() ==
                       ToUtf8(I18n::Get(StringId::LocalModelUnavailable)),
                   "T5: host enabled+present + empty store -> localized unavailable name (not MT3)");
        TEST_CHECK(auto_mgr.GetActiveModelDisplay().empty(),
                   "T5: empty store -> the model display is the empty unavailable");
        TEST_CHECK(auto_mgr.GetActiveEngineName().find("Google") == std::string::npos,
                   "T5: host enabled+present -> Auto still routes the local leg (not cloud)");
        TEST_CHECK(!auto_mgr.GetModelPath().empty(),
                   "T5: model_path remains a legacy passthrough (GetModelPath non-empty default)");
        TranslationManager strict_on(EngineType::LocalLlama, "");
        strict_on.SetEngineHostConfig(on);
        TEST_CHECK(strict_on.GetActiveEngineName() ==
                       ToUtf8(I18n::Get(StringId::LocalModelUnavailable)),
                   "T5: host enabled+present + empty store -> strict local is localized unavailable too");
        TEST_CHECK(strict_on.GetActiveModelDisplay().empty(),
                   "T5: strict local empty store -> model display stays unavailable");
    }

    // (3) §V2-8.6 failure UX with LIVE in-process fake hosts (each scenario on
    //     its OWN pipe name — the same one-call-per-fake-host discipline the
    //     pre-existing client matrix uses, no cross-pipe session reuse):
    //       busy + Auto (Auto IS the cloud consent)   -> cloud Ok, streak 1
    //       busy + strict local + consent             -> cloud Ok, streak 2
    //       busy + strict local + NO consent          -> CloudConsentBlocked
    //       host ok                                   -> Ok + streak cleared
    const std::string pin(emebalachat::kExpectedModelSha256);
    {
        // 3a. busy + Auto -> cloud fallback succeeds (UX chain c).
        const int n = 20;
        ehc::SetPathsForTesting(TestPipeName(n).c_str(),
                                TestTokenPath(n).wstring().c_str(), live_host_exe.c_str());
        WriteTestToken(TestTokenPath(n));
        FakeHost host(TestPipeName(n), 0, pin, "", "busy", "", false);
        std::thread t = host.Start();
        EngineHostConfig cfg;
        cfg.spawn = false;
        TranslationManager auto_mgr(EngineType::Auto, "");
        auto_mgr.SetEngineHostConfig(cfg);
        TranslationStatus st = TranslationStatus::EngineFailed;
        std::wstring res = auto_mgr.Translate(L"annyeong", "KO", "EN", &st);
        // §V2-8.6 (b)+(c): the host failure MUST surface the repair signal even
        // when the consented cloud leg cannot complete (offline CI); only the
        // Ok outcome is network-dependent, so it is asserted conditionally.
        TEST_CHECK(auto_mgr.HostFailureStreak() == 1,
                   "T5: one host failure recorded as the client-side repair streak");
        TEST_CHECK(st == TranslationStatus::Ok || st == TranslationStatus::EngineFailed,
                   "T5: host busy + Auto converges to cloud Ok or honest EngineFailed (no silent status)");
        TEST_CHECK((st == TranslationStatus::Ok) == !res.empty(),
                   "T5: cloud fallback outcome matches its status (Ok <-> non-empty, failure <-> empty)");
        T5FinishHost(host, t);
    }
    {
        // 3b. busy + strict local + consent -> cloud Ok; streak grows per call.
        const int n = 21;
        ehc::SetPathsForTesting(TestPipeName(n).c_str(),
                                TestTokenPath(n).wstring().c_str(), live_host_exe.c_str());
        WriteTestToken(TestTokenPath(n));
        FakeHost host(TestPipeName(n), 0, pin, "", "busy", "", false);
        std::thread t = host.Start();
        EngineHostConfig cfg;
        cfg.spawn = false;
        TranslationManager strict(EngineType::LocalLlama, "");
        strict.SetEngineHostConfig(cfg);
        strict.SetCloudFallbackEnabled(true);
        TranslationStatus st = TranslationStatus::Ok;
        std::wstring res = strict.Translate(L"hello", "KO", "EN", &st);
        TEST_CHECK(strict.HostFailureStreak() == 1,
                   "T5: strict local + host fail records the repair signal before any cloud leg");
        TEST_CHECK(st == TranslationStatus::Ok || st == TranslationStatus::EngineFailed,
                   "T5: strict local + host fail + consent converges to cloud Ok or honest EngineFailed (H2 gate preserved)");
        TEST_CHECK((st == TranslationStatus::Ok) == !res.empty(),
                   "T5: consented cloud outcome matches its status");
        st = TranslationStatus::Ok;
        strict.Translate(L"hello2", "KO", "EN", &st);
        TEST_CHECK(strict.HostFailureStreak() == 2,
                   "T5: repeated host failures keep growing the repair streak");
        T5FinishHost(host, t);
    }
    {
        // 3c. busy + strict local + NO consent -> CloudConsentBlocked (chain d:
        //     the honest feature-disabled guidance; no silent failure, no crash).
        const int n = 22;
        ehc::SetPathsForTesting(TestPipeName(n).c_str(),
                                TestTokenPath(n).wstring().c_str(), live_host_exe.c_str());
        WriteTestToken(TestTokenPath(n));
        FakeHost host(TestPipeName(n), 0, pin, "", "busy", "", false);
        std::thread t = host.Start();
        EngineHostConfig cfg;
        cfg.spawn = false;
        TranslationManager strict_nc(EngineType::LocalLlama, "");
        strict_nc.SetEngineHostConfig(cfg);  // consent stays off
        TranslationStatus st = TranslationStatus::Ok;
        std::wstring res = strict_nc.Translate(L"hello", "KO", "EN", &st);
        TEST_CHECK(res.empty() && st == TranslationStatus::CloudConsentBlocked,
                   "T5: strict local + host fail + no consent -> CloudConsentBlocked (no silent failure, no crash)");
        TEST_CHECK(strict_nc.HostFailureStreak() == 1,
                   "T5: the refused-cloud failure also records the repair streak");
        T5FinishHost(host, t);
    }
    {
        // 3d. success clears the streak (the T6 bootstrapper re-arm rule).
        //     Arm the streak via connect-refused (host binary present so the
        //     manager reaches the host seam, but no listener on the pipe ->
        //     connect retries exhaust -> host failure recorded, then the
        //     strict-local pre-block returns LocalModelMissing). Then succeed
        //     against a fresh ok host.
        const int n = 23;
        // 261209_0001 (v0.10.13 T5 hang fix): pin spawn=false EXACTLY like
        // legs 3a-3c. The pre-fix code passed the bare EngineHostConfig{}
        // default (spawn=true, engine_host_client.hpp) while its own trailing
        // comment said "spawn=false"; the connect-refused arm then called
        // SpawnHost() on the arm exe - the only process creation in T5 and
        // the call sitting in the diagnosed era-A freeze window, where
        // environment-coupled security software can stall that
        // CreateProcessW indefinitely at 0 CPU (see debug-t5-report.md).
        auto* mgr = new TranslationManager(EngineType::LocalLlama, "");
        EngineHostConfig leg3d_cfg;
        leg3d_cfg.spawn = false;
        mgr->SetEngineHostConfig(leg3d_cfg);

        // 261209_0001: no-spawn REGRESSION fixture. The arm exe path must
        // EXIST for the client's existence gate, but the connect-refused arm
        // must never LAUNCH it. Stage a REAL, valid executable copy (cmd.exe;
        // the client's spawn path hides it via SW_HIDE/CREATE_NO_WINDOW): if
        // the bare default (spawn=true) ever returns, SpawnHost starts a LIVE
        // child (interactive cmd blocks on its hidden console) that the
        // post-arm enumeration detects -> the marker check below fails loudly
        // and the stray is terminated. The pre-fix 2-byte "MZ" stub could
        // never serve as a behavioral marker (CreateProcessW rejects it
        // instantly on a quiet machine), so the fixture must be spawnable.
        wchar_t sysdir[MAX_PATH] = {0};
        ::GetSystemDirectoryW(sysdir, MAX_PATH);
        const std::wstring arm_host_src = std::wstring(sysdir) + L"\\cmd.exe";
        const std::wstring arm_tail = L"eme_t5_arm_host_" + pid + L".exe";
        const std::wstring arm_host_exe = std::wstring(tmp) + arm_tail;
        const bool arm_fixture =
            !arm_host_src.empty() && std::filesystem::exists(arm_host_src) &&
            ::CopyFileW(arm_host_src.c_str(), arm_host_exe.c_str(), FALSE) != FALSE;
        TEST_CHECK(arm_fixture, "T5: arm no-spawn fixture staged (valid cmd.exe copy)");

        // No pipe listener: the exe exists so the existence gate passes, but
        // nothing is listening on this pipe name -> connect retries fail.
        // (Falls back to the stat-only fake_exe if the copy itself failed;
        // that fixture failure is already recorded above and the routing
        // assertions below still exercise the same connect-refused path.)
        ehc::SetPathsForTesting(TestPipeName(99).c_str(),
                                TestTokenPath(99).wstring().c_str(),
                                arm_fixture ? arm_host_exe.c_str() : fake_exe.c_str());

        // 261209_0001: the arm phase runs on a worker thread under an explicit
        // wall-clock bound. The diagnosed hang parked the suite inside this
        // nominally-bounded path, so the bound converts any recurrence into a
        // loud failure instead of a silent freeze. On timeout the worker is
        // DETACHED (joining a blocked thread would re-hang the suite); the
        // leg's remaining work is then skipped after the explicit failure
        // (the stalled worker may still hold the manager mutex, so *mgr and
        // the arm context are deliberately leaked on this already-failed
        // path - the opt-in runner watchdog reaps the process on CI).
        struct T5ArmCtx {
            TranslationStatus st1 = TranslationStatus::Ok;
            TranslationStatus st2 = TranslationStatus::Ok;
            std::wstring res1;
            int streak1 = -1;
            int streak2 = -1;
            std::atomic<bool> finished{false};
        };
        auto* arm = new T5ArmCtx();
        std::thread arm_worker([mgr, arm] {
            TranslationStatus st = TranslationStatus::Ok;
            arm->res1 = mgr->Translate(L"arm1", "KO", "EN", &st);
            arm->st1 = st;
            arm->streak1 = mgr->HostFailureStreak();
            st = TranslationStatus::Ok;
            mgr->Translate(L"arm2", "KO", "EN", &st);
            arm->st2 = st;
            arm->streak2 = mgr->HostFailureStreak();
            arm->finished.store(true, std::memory_order_release);
        });
        constexpr int kT5ArmDeadlineSec = 30;  // natural arm budget ~8 s
        const auto arm_deadline =
            std::chrono::steady_clock::now() + std::chrono::seconds(kT5ArmDeadlineSec);
        while (!arm->finished.load(std::memory_order_acquire) &&
               std::chrono::steady_clock::now() < arm_deadline) {
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        bool arm_stalled = false;
        if (arm->finished.load(std::memory_order_acquire)) {
            arm_worker.join();
            TEST_CHECK(arm->res1.empty() && arm->st1 == TranslationStatus::CloudConsentBlocked &&
                           arm->streak1 == 1,
                       "T5: connect-refused host failure arms the streak without a cloud leg (call 1)");
            TEST_CHECK(arm->streak2 == 2,
                       "T5: connect-refused host failure arms the streak (call 2)");
            delete arm;
        } else {
            arm_stalled = true;
            arm_worker.detach();
            TEST_CHECK(false,
                       "T5: arm phase exceeded its 30 s bound (environment-coupled stall; "
                       "see debug-t5-report.md)");
        }

        // 261209_0001: the no-spawn marker - the arm leg must have launched no
        // child process (the helper reaps and reports any stray it finds).
        // R-09/F2-04: snapshot or enumeration failures are propagated, never
        // read as "no children"; either failure makes the marker UNVERIFIED.
        const T5ArmReapResult t5_arm_reap = T5ArmReapSpawnedChildren(arm_tail);
        if (!t5_arm_reap.snapshot_ok) {
            std::cout << "[SKIP] T5 no-spawn marker UNVERIFIED: CreateToolhelp32Snapshot "
                         "failed (err="
                      << t5_arm_reap.snapshot_error
                      << "); the arm child enumeration did not run (261209_0001 R-09)."
                      << std::endl;
        } else if (!t5_arm_reap.enumeration_ok) {
            std::cout << "[SKIP] T5 no-spawn marker UNVERIFIED: Process32First/Next "
                         "failed (err="
                      << t5_arm_reap.enumeration_error
                      << "); no child-count assertion was made (261209_0001 F2-04)."
                      << std::endl;
        } else {
            TEST_CHECK(t5_arm_reap.pids.empty(),
                       "T5: no-spawn contract - the connect-refused arm launched no child process");
        }

        if (!arm_stalled) {
            ehc::SetPathsForTesting(TestPipeName(n).c_str(),
                                    TestTokenPath(n).wstring().c_str(), live_host_exe.c_str());
            WriteTestToken(TestTokenPath(n));
            FakeHost ok(TestPipeName(n), 0, pin, "", "ok", "t5-ok", false);
            std::thread to = ok.Start();
            TranslationStatus st = TranslationStatus::Ok;
            std::wstring res = mgr->Translate(L"hello", "KO", "EN", &st);
            TEST_CHECK(!res.empty() && st == TranslationStatus::Ok && res == L"t5-ok",
                       "T5: live fake host ok result routes through the manager");
            TEST_CHECK(mgr->HostFailureStreak() == 0,
                       "T5: host success clears the repair streak");
            T5FinishHost(ok, to);
            std::error_code rm_ec;
            std::filesystem::remove(TestTokenPath(n), rm_ec);
            delete mgr;
        }
        std::error_code arm_rm_ec;
        std::filesystem::remove(arm_host_exe, arm_rm_ec);
    }

    std::error_code ec;
    std::filesystem::remove(fake_exe, ec);
    // restore the process-wide absent sentinel (see main)
    ehc::SetPathsForTesting(nullptr, nullptr, L"\\\\?\\NONEXISTENT_EME_HOST\\engine.exe");
    // release the cloud-block hook so later suites (TestEngineCloudConsent-
    // Regression) can pin its contract and leave it disengaged for the rest.
    GoogleTranslate::SetCloudBlockedForTesting(false);

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] T5 host-only routing + failure UX tests completed." << std::endl;
    } else {
        std::cout << "[FAIL] T5 host-only routing tests: "
                  << (g_failed_count - failures_before) << " check(s) failed." << std::endl;
    }
}

// Cloud consent gates are UNCHANGED by the removal. Pins the H2 / Auto
// contract regressions headlessly (no host deployed): explicit google always
// allowed; Auto consented; strict local refused without consent; the REQ-R16
// shutdown latch still outranks every cloud seam.
void TestEngineCloudConsentRegression() {
    std::cout << "[RUN] Testing T5 cloud-consent gate regression (REQ-043 M6 T5)..." << std::endl;
    const int failures_before = g_failed_count;
    using emebalachat::EngineType;
    using emebalachat::TranslationManager;
    using emebalachat::TranslationStatus;
    using emebalachat::GoogleTranslate;

    // REQ-043 (M6 T5 debug): pin the cloud-block hook contract — default
    // disengaged (production behavior), engage/disengage round-trip.
    TEST_CHECK(!GoogleTranslate::IsCloudBlockedForTesting(),
               "T5: cloud-block hook defaults to disengaged (production cloud path)");
    GoogleTranslate::SetCloudBlockedForTesting(true);
    TEST_CHECK(GoogleTranslate::IsCloudBlockedForTesting(),
               "T5: cloud-block hook engages on demand");
    GoogleTranslate::SetCloudBlockedForTesting(false);
    TEST_CHECK(!GoogleTranslate::IsCloudBlockedForTesting(),
               "T5: cloud-block hook disengages cleanly");

    // The sentinel host path from main() is active (absent), so every local
    // leg declines and only the cloud seams answer.
    TEST_CHECK(!emebalachat::engine_host::IsHostBinaryPresent(),
               "T5 setup: no host binary under the sentinel path");

    // 1) Explicit google: deliberate consent -> cloud always allowed, gate off.
    {
        TranslationManager g(EngineType::GoogleTranslate, "");
        TEST_CHECK(!g.IsCloudFallbackEnabled(), "T5: google manager defaults the gate off");
        TranslationStatus st = TranslationStatus::EngineFailed;
        std::wstring res = g.Translate(L"hello", "KO", "EN", &st);
        TEST_CHECK(!res.empty() && st == TranslationStatus::Ok,
                   "T5: explicit google serves cloud regardless of the H2 gate (unchanged)");
    }

    // 2) Auto without a local source: the documented consent -> cloud Ok.
    {
        TranslationManager a(EngineType::Auto, "");
        TEST_CHECK(a.GetActiveEngineName() == "Google Translate (Zero-Install)",
                   "T5: Auto + no host names the zero-install cloud leg");
        TranslationStatus st = TranslationStatus::EngineFailed;
        std::wstring res = a.Translate(L"hello", "KO", "EN", &st);
        TEST_CHECK(!res.empty() && st == TranslationStatus::Ok,
                   "T5: Auto + no local source -> consented cloud (unchanged)");
    }

    // 3) Strict local + no host: cloud is NEVER reached, even with consent.
    //    (Pre-block guard wins — the consent gates post-serving failures
    //    only; a translation that never started cannot be resurrected.)
    {
        TranslationManager s(EngineType::LocalLlama, "");
        s.SetCloudFallbackEnabled(true);
        TEST_CHECK(!s.IsLocalModelAvailable(),
                   "T5: strict local availability reflects the absent host");
        TranslationStatus st = TranslationStatus::Ok;
        std::wstring res = s.Translate(L"hello", "KO", "EN", &st);
        TEST_CHECK(res.empty() && st == TranslationStatus::LocalModelMissing,
                   "T5: strict local + no host + consent -> LocalModelMissing, never cloud");
    }

    // 4) Shutdown latch still outranks the cloud seams (REQ-R16 preserved).
    {
        TranslationManager c(EngineType::GoogleTranslate, "");
        c.RequestCancel();
        TEST_CHECK(c.IsCancelRequested(), "T5: cancel latch works without the embedded engine");
        TranslationStatus st = TranslationStatus::Ok;
        std::wstring res = c.Translate(L"hello", "KO", "EN", &st);
        TEST_CHECK(res.empty() && st == TranslationStatus::Canceled,
                   "T5: latched manager short-circuits the pure cloud path (no WinHTTP after exit intent)");
        TEST_CHECK(c.WaitInferenceIdle(100), "T5: manager reports idle after the short-circuit");
    }

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] T5 cloud-consent regression tests completed." << std::endl;
    } else {
        std::cout << "[FAIL] T5 cloud-consent regression tests: "
                  << (g_failed_count - failures_before) << " check(s) failed." << std::endl;
    }
}
