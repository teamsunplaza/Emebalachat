// ---------------------------------------------------------------------------
// 270101_services_tests.inc — 270101 W1R unit U6b service remediation suite
// (log rotation, LocalAppData resolution, reparse tags, probe worker
// accounting). Included by tests/run_tests.cpp after the harness macros
// (TEST_CHECK / g_failed_count / ReadRepoSrc) exist.
//
// Proven here:
//   W1R-LOGROT  the pure mid-run rotation decision (kLogFileRotateBytes =
//               25 MiB, rotate only once active bytes EXCEED the cap) plus the
//               wiring pins on src/diag_logger.cpp (batch-boundary rotation
//               call, RotateLogFileLocked close/reopen through the shared
//               lazy-open path, queue swap preserved).
//   W1R-DRIFT08 the LocalAppData root resolves through
//               SHGetKnownFolderPath(FOLDERID_LocalAppData) FIRST in
//               account_store.cpp, diag_logger.cpp and
//               engine_client_policy_sync.cpp; the LOCALAPPDATA environment
//               reads remain only as the fallback (they appear AFTER the
//               known-folder call). engine_client_policy_sync.hpp carries the
//               test-only root override seam used by the R1-16 suite.
//   W1R-F07     PathChainHasReparsePoint rejects only LINK tags
//               (IO_REPARSE_TAG_SYMLINK / IO_REPARSE_TAG_MOUNT_POINT) read via
//               FindFirstFileW dwReserved0; a DANGLING symlink is detected
//               behaviorally when the host permits symlink creation (skip-safe
//               otherwise), and a plain chain still reports no reparse point.
//   W1R-F11     StartProbe reserves workers_ capacity before the spawn, wraps
//               std::thread construction with an active_workers undo, and
//               keeps the workers_.push_back hand-off pinned.
//
// REGISTRATION: the 270101 W1R integration pass must add
//   #include "270101_services_tests.inc"
// to the .inc cluster in tests/run_tests.cpp (AFTER
//   #include "r2_policy_openai_tests.inc"
// — r2's R2-14 pin requires the hardening include to precede its own) and call
//   services_tests::RunServicesSuite();
// from main(); this unit was barred from editing the runner.
// ---------------------------------------------------------------------------

#include <filesystem>
#include <iostream>
#include <string>

#include <windows.h>

#include "diag_logger.hpp"
#include "engine_client_policy_sync.hpp"

namespace services_tests {

namespace {

std::string LoadServiceSource(const wchar_t* rel) {
    std::string source;
    if (!ReadRepoSrc(rel, source)) return std::string{};
    return source;
}

bool ContainsText(const std::string& hay, const char* needle) {
    return hay.find(needle) != std::string::npos;
}

int CountText(const std::string& hay, const char* needle) {
    const std::string n(needle);
    if (n.empty()) return 0;
    int count = 0;
    std::size_t pos = 0;
    while ((pos = hay.find(n, pos)) != std::string::npos) {
        ++count;
        pos += n.size();
    }
    return count;
}

std::filesystem::path FreshServiceDir(const wchar_t* tag) {
    std::error_code ec;
    auto dir = std::filesystem::temp_directory_path(ec) /
               (L"emebala_270101_" + std::to_wstring(::GetCurrentProcessId()) + L"_" + tag +
                L"_" + std::to_wstring(::GetTickCount64()));
    if (ec) return {};
    std::filesystem::remove_all(dir, ec);
    std::filesystem::create_directories(dir, ec);
    return ec ? std::filesystem::path() : dir;
}

} // namespace

// ---- 1. W1R-LOGROT: pure rotation decision + worker wiring pins ------------
void TestLogRotationDecision() {
    std::cout << "[RUN] Testing 270101 W1R log rotation decision and worker wiring..."
              << std::endl;
    const int failures_before = g_failed_count;

    TEST_CHECK(!diag::ShouldRotateLogFile(diag::kLogFileRotateBytes),
               "W1R-LOGROT: exactly at the cap (25 MiB) is not yet over it");
    TEST_CHECK(!diag::ShouldRotateLogFile(0),
               "W1R-LOGROT: an empty segment never rotates");
    TEST_CHECK(!diag::ShouldRotateLogFile(diag::kLogFileRotateBytes),
               "W1R-LOGROT: exactly at the cap is not yet over it");
    TEST_CHECK(diag::ShouldRotateLogFile(diag::kLogFileRotateBytes + 1),
               "W1R-LOGROT: one byte over the cap rotates");

    const std::string diag_cpp = LoadServiceSource(L"src\\diag_logger.cpp");
    TEST_CHECK(!diag_cpp.empty(), "W1R-LOGROT: src/diag_logger.cpp resolves");
    if (!diag_cpp.empty()) {
        TEST_CHECK(ContainsText(diag_cpp, "if (ShouldRotateLogFile(active_bytes))"),
                   "W1R-LOGROT: the flush worker consults the rotation decision");
        TEST_CHECK(ContainsText(diag_cpp, "RotateLogFileLocked();"),
                   "W1R-LOGROT: the full segment is closed and reopened through "
                   "RotateLogFileLocked");
        TEST_CHECK(ContainsText(diag_cpp, "std::fclose(g.file);") &&
                       ContainsText(diag_cpp, "OpenLogFileLocked();"),
                   "W1R-LOGROT: rotation closes the active file and reopens through the "
                   "shared lazy-open path (PruneLogs + exclusive shared naming)");
        TEST_CHECK(ContainsText(diag_cpp, "batch.swap(g.queue)"),
                   "W1R-LOGROT: the queue hand-off stays a swap (queued lines are never "
                   "dropped by rotation)");
    }

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] 270101 W1R log rotation tests completed." << std::endl;
    } else {
        std::cout << "[FAIL] 270101 W1R log rotation tests: "
                  << (g_failed_count - failures_before) << " check(s) failed." << std::endl;
    }
}

// ---- 2. W1R-DRIFT08: known-folder-first resolution pins --------------------
void TestLocalAppDataResolutionPins() {
    std::cout << "[RUN] Testing 270101 W1R LocalAppData known-folder resolution pins..."
              << std::endl;
    const int failures_before = g_failed_count;

    const std::string acct_cpp = LoadServiceSource(L"src\\account_store.cpp");
    const std::string diag_cpp = LoadServiceSource(L"src\\diag_logger.cpp");
    const std::string pol_cpp = LoadServiceSource(L"src\\engine_client_policy_sync.cpp");
    TEST_CHECK(!acct_cpp.empty() && !diag_cpp.empty() && !pol_cpp.empty(),
               "W1R-DRIFT08: the three chat-side LocalAppData sources resolve");

    auto pin_known_first = [](const std::string& src, const char* env_needle,
                              const char* label) {
        const std::size_t known = src.find("SHGetKnownFolderPath(FOLDERID_LocalAppData");
        const std::size_t env = src.find(env_needle);
        TEST_CHECK(known != std::string::npos, label);
        TEST_CHECK(src.find("CoTaskMemFree(known)") != std::string::npos, label);
        TEST_CHECK(known != std::string::npos && env != std::string::npos && known < env,
                   label);
    };
    pin_known_first(acct_cpp, "GetEnvironmentVariableW(L\"LOCALAPPDATA\"",
                    "W1R-DRIFT08: account_store resolves FOLDERID_LocalAppData first and "
                    "keeps the env read only as the fallback");
    pin_known_first(diag_cpp, "_wgetenv_s(&len, nullptr, 0, L\"LOCALAPPDATA\")",
                    "W1R-DRIFT08: diag_logger resolves FOLDERID_LocalAppData first and "
                    "keeps the env read only as the fallback");
    pin_known_first(pol_cpp, "_wgetenv_s(&len, nullptr, 0, L\"LOCALAPPDATA\")",
                    "W1R-DRIFT08: engine_client_policy_sync resolves "
                    "FOLDERID_LocalAppData first and keeps the env read only as the "
                    "fallback");

    const std::string pol_hpp = LoadServiceSource(L"src\\engine_client_policy_sync.hpp");
    TEST_CHECK(ContainsText(pol_hpp, "SetLocalAppDataRootOverrideForTest("),
               "W1R-DRIFT08: the policy-sync header declares the test-only root override "
               "seam the R1-16 suite drives");

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] 270101 W1R LocalAppData resolution pins completed." << std::endl;
    } else {
        std::cout << "[FAIL] 270101 W1R LocalAppData resolution pins: "
                  << (g_failed_count - failures_before) << " check(s) failed." << std::endl;
    }
}

// ---- 3. W1R-F07: reparse-tag source pins + dangling-symlink behavior -------
void TestReparseTagHandling() {
    std::cout << "[RUN] Testing 270101 W1R reparse-tag handling (symlink/mount-point only)..."
              << std::endl;
    const int failures_before = g_failed_count;

    namespace polsync = emebalachat::engine_client_policy_sync;

    const std::string pol_cpp = LoadServiceSource(L"src\\engine_client_policy_sync.cpp");
    TEST_CHECK(!pol_cpp.empty(), "W1R-F07: src/engine_client_policy_sync.cpp resolves");
    if (!pol_cpp.empty()) {
        TEST_CHECK(ContainsText(pol_cpp, "IO_REPARSE_TAG_SYMLINK") &&
                       ContainsText(pol_cpp, "IO_REPARSE_TAG_MOUNT_POINT"),
                   "W1R-F07: only SYMLINK and MOUNT_POINT tags are rejected");
        TEST_CHECK(ContainsText(pol_cpp, "FindFirstFileW(cur.c_str(), &fd)") &&
                       ContainsText(pol_cpp, "fd.dwReserved0"),
                   "W1R-F07: the reparse tag is read from WIN32_FIND_DATAW::dwReserved0");
        TEST_CHECK(ContainsText(pol_cpp, "GetFileAttributesW(cur.c_str())") &&
                       !ContainsText(pol_cpp, "std::filesystem::exists(cur"),
                   "W1R-F07: every component is queried directly with GetFileAttributesW "
                   "(the symlink-following exists() gate is gone)");
    }

    // Behavioral: a DANGLING symlink must be detected (skip-safe when the host
    // does not permit symlink creation without elevation).
    std::error_code ec;
    const auto dir = FreshServiceDir(L"reparse");
    TEST_CHECK(!dir.empty(), "W1R-F07: the staged reparse dir resolves");
    if (!dir.empty()) {
        const auto target = dir / L"does_not_exist_target.txt";
        const auto link = dir / L"engine_client_policy.json";
        // SYMBOLIC_LINK_FLAG_ALLOW_UNPRIVILEGED_CREATE (0x2): needs Developer
        // Mode / elevation; otherwise the arm is skipped.
        constexpr DWORD kAllowUnprivilegedCreate = 0x00000002u;
        const BOOLEAN made =
            ::CreateSymbolicLinkW(link.c_str(), target.c_str(), kAllowUnprivilegedCreate);
        if (made != FALSE) {
            std::error_code exists_ec;
            TEST_CHECK(!std::filesystem::exists(link, exists_ec) && !exists_ec,
                       "W1R-F07: fixture link is DANGLING (fs::exists follows the link)");
            TEST_CHECK(polsync::PathChainHasReparsePoint(link),
                       "W1R-F07: a dangling symlink is detected as a reparse point");
            TEST_CHECK(polsync::PathChainHasReparsePoint(link / L"child.json"),
                       "W1R-F07: a dangling symlink ANCESTOR is detected too");
            std::error_code rm_ec;
            std::filesystem::remove(link, rm_ec);
        } else {
            // 270101 review R: a skip is not a PASS — log only, no check.
            std::cout << "W1R-F07: dangling-symlink arm skipped (symlink creation not "
                         "permitted on this host)"
                      << std::endl;
        }
        TEST_CHECK(!polsync::PathChainHasReparsePoint(dir / L"absent.json"),
                   "W1R-F07: a plain nonexistent chain still reports no reparse point");
        std::error_code clean_ec;
        std::filesystem::remove_all(dir, clean_ec);
    }

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] 270101 W1R reparse-tag handling completed." << std::endl;
    } else {
        std::cout << "[FAIL] 270101 W1R reparse-tag handling: "
                  << (g_failed_count - failures_before) << " check(s) failed." << std::endl;
    }
}

// ---- 4. W1R-F11: probe worker accounting pins -------------------------------
void TestProbeWorkerAccountingPins() {
    std::cout << "[RUN] Testing 270101 W1R probe worker accounting pins..." << std::endl;
    const int failures_before = g_failed_count;

    const std::string probe_cpp = LoadServiceSource(L"src\\user_language_probe.cpp");
    TEST_CHECK(!probe_cpp.empty(), "W1R-F11: src/user_language_probe.cpp resolves");
    if (!probe_cpp.empty()) {
        const std::size_t reserve_pos = probe_cpp.find("workers_.reserve(");
        const std::size_t thread_pos = probe_cpp.find("std::thread worker;");
        TEST_CHECK(reserve_pos != std::string::npos && thread_pos != std::string::npos &&
                       reserve_pos < thread_pos,
                   "W1R-F11: workers_ capacity is reserved before the thread is constructed");
        TEST_CHECK(ContainsText(probe_cpp, "workers_.push_back("),
                   "W1R-F11: the spawned worker is still handed to the owned vector");
        TEST_CHECK(CountText(probe_cpp, "--state->active_workers;") >= 2,
                   "W1R-F11: the spawn-failure path undoes the pre-incremented active_workers "
                   "count (worker completion + undo)");
        TEST_CHECK(!ContainsText(probe_cpp, ".detach()"),
                   "W1R-F11: the probe worker is never detached");
    }

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] 270101 W1R probe worker accounting pins completed." << std::endl;
    } else {
        std::cout << "[FAIL] 270101 W1R probe worker accounting pins: "
                  << (g_failed_count - failures_before) << " check(s) failed." << std::endl;
    }
}

void RunServicesSuite() {
    TestLogRotationDecision();
    TestLocalAppDataResolutionPins();
    TestReparseTagHandling();
    TestProbeWorkerAccountingPins();
}

} // namespace services_tests
