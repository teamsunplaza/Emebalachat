// ---------------------------------------------------------------------------
// 270101_download_tests.inc — 270101 W1R-F-04 / F-08 / F-09 / F-10 / SEC-10
// Download/update transport remediation suite:
//   * SEC-10: randomized update installer leaf (per-user staging dir, 16-hex
//     nonce, nonce rotation), WinHTTP TLS floor + response-header cap pins;
//   * F-10: DownloadAbortSlot latch semantics (AbortCurrent latches even when
//     idle, Publish refuses after the latch, ResetAborted scopes it);
//   * F-04: terminal post helper (real posted-message round trip) + progress
//     coalescing source pins;
//   * F-08: the unchecked GetTempPathW(MAX_PATH, ...) staging call is gone;
//   * F-09: bounded sharing/lock retry around the verified model move.
// Headless: no network, no real download, no visible window.
// ---------------------------------------------------------------------------

#include "../src/update_checker.hpp"

#include <cwchar>
#include <filesystem>
#include <fstream>
#include <string>

namespace download_tests {

std::string LoadDownloadSource(const wchar_t* relative_path) {
    std::string source;
    if (!ReadRepoSrc(relative_path, source)) return std::string{};
    return source;
}

std::size_t CountOfDownload(const std::string& haystack, const std::string& needle) {
    std::size_t n = 0;
    for (std::size_t at = haystack.find(needle); at != std::string::npos;
         at = haystack.find(needle, at + needle.size())) {
        ++n;
    }
    return n;
}

void TestDownloadUpdateInstallerPathBuilder() {
    std::cout << "[RUN] Testing 270101 randomized update installer leaf builder..."
              << std::endl;
    const int failures_before = g_failed_count;
    const std::string nonce = "0123456789abcdef";

    TEST_CHECK(updatelogic::IsLowerHex16(nonce),
               "270101 W1R-SEC10: a 16-char lowercase hex nonce is accepted");
    TEST_CHECK(!updatelogic::IsLowerHex16("0123456789ABCDEF"),
               "270101 W1R-SEC10: an uppercase nonce is rejected");
    TEST_CHECK(!updatelogic::IsLowerHex16("0123456789abcde"),
               "270101 W1R-SEC10: a 15-char nonce is rejected");
    TEST_CHECK(!updatelogic::IsLowerHex16("0123456789abcdef0"),
               "270101 W1R-SEC10: a 17-char nonce is rejected");
    TEST_CHECK(!updatelogic::IsLowerHex16("0123456789abcdez"),
               "270101 W1R-SEC10: a non-hex character is rejected");
    TEST_CHECK(!updatelogic::IsLowerHex16(""),
               "270101 W1R-SEC10: an empty nonce is rejected");

    const std::wstring dir = L"C:\\Users\\u\\AppData\\Local\\Emebalachat\\updates";
    const std::wstring expected =
        std::wstring(dir) + L"\\Emebalachat_Update_0.11.0_0123456789abcdef.exe";
    TEST_CHECK(updatelogic::BuildUpdateInstallerPath(dir, "v0.11.0", nonce) == expected,
               "270101 W1R-SEC10: the leaf lands under the staging dir with tag + nonce");

    TEST_CHECK(updatelogic::BuildUpdateInstallerPath(std::wstring(dir) + L"\\", "0.11.0",
                                                     nonce) == expected,
               "270101 W1R-SEC10: a trailing backslash is not doubled");

    const std::wstring hostile =
        updatelogic::BuildUpdateInstallerPath(dir, "..\\..\\evil", nonce);
    TEST_CHECK(hostile.find(L"..\\") == std::wstring::npos &&
                   hostile.find(L"/") == std::wstring::npos,
               "270101 W1R-SEC10: path separators and parent segments are stripped");
    TEST_CHECK(hostile.rfind(dir + L"\\Emebalachat_Update_", 0) == 0 &&
                   hostile.find(L"0123456789abcdef.exe") != std::wstring::npos,
               "270101 W1R-SEC10: a hostile tag can never escape the staging dir");

    TEST_CHECK(updatelogic::BuildUpdateInstallerPath(dir, "@@@", nonce).find(
                   L"Emebalachat_Update_update_0123456789abcdef.exe") !=
                   std::wstring::npos,
               "270101 W1R-SEC10: a fully-sanitized tag falls back to 'update'");

    TEST_CHECK(updatelogic::BuildUpdateInstallerPath(dir, "0.11.0", "not-a-nonce").empty(),
               "270101 W1R-SEC10: a malformed nonce fails closed (empty path)");
    TEST_CHECK(updatelogic::BuildUpdateInstallerPath(L"", "0.11.0", nonce).empty(),
               "270101 W1R-SEC10: an empty staging dir fails closed");

    // SEC-10: the new leaf is not the old predictable %TEMP% name.
    const std::wstring legacy = updatelogic::BuildDownloadTargetPath(L"C:\\Temp", "0.11.0");
    TEST_CHECK(updatelogic::BuildUpdateInstallerPath(L"C:\\Temp", "0.11.0", nonce) != legacy,
               "270101 W1R-SEC10: the installer leaf is no longer the predictable legacy name");

    // 64 bits of CSPRNG entropy per call.
    const std::string n1 = updatelogic::GenerateUpdateLeafNonce();
    const std::string n2 = updatelogic::GenerateUpdateLeafNonce();
    TEST_CHECK(updatelogic::IsLowerHex16(n1) && updatelogic::IsLowerHex16(n2),
               "270101 W1R-SEC10: the CSPRNG leaf nonce is 16 lowercase hex chars");
    TEST_CHECK(n1 != n2,
               "270101 W1R-SEC10: two consecutive leaf nonces differ");

    // Nonce rotation for the CREATE_NEW collision retry.
    const std::wstring base =
        updatelogic::BuildUpdateInstallerPath(L"C:\\stage", "0.11.0", "aaaaaaaaaaaaaaaa");
    const std::wstring rotated =
        updatelogic::RotateUpdateInstallerNonce(base, "bbbbbbbbbbbbbbbb");
    TEST_CHECK(rotated ==
                   updatelogic::BuildUpdateInstallerPath(L"C:\\stage", "0.11.0",
                                                         "bbbbbbbbbbbbbbbb"),
               "270101 W1R-SEC10: rotation swaps the 16-hex leaf suffix in place");
    TEST_CHECK(!rotated.empty() && rotated != base,
               "270101 W1R-SEC10: the rotated leaf differs from the collided one");
    TEST_CHECK(updatelogic::RotateUpdateInstallerNonce(base, "BBBBBBBBBBBBBBBB").empty(),
               "270101 W1R-SEC10: rotation refuses a malformed replacement nonce");
    TEST_CHECK(updatelogic::RotateUpdateInstallerNonce(L"C:\\stage\\plain.exe", nonce).empty(),
               "270101 W1R-SEC10: rotation refuses a name without the random suffix shape");
    TEST_CHECK(updatelogic::RotateUpdateInstallerNonce(
                   L"C:\\stage\\Emebalachat_Update_0.11.0_AAAAAAAAAAAAAAAA.exe", nonce)
                   .empty(),
               "270101 W1R-SEC10: rotation refuses an uppercase (foreign) suffix");
    TEST_CHECK(updatelogic::RotateUpdateInstallerNonce(
                   L"C:\\stage\\Emebalachat_Update_0.11.0_0000000000000000.bin", nonce)
                   .empty(),
               "270101 W1R-SEC10: rotation requires the .exe leaf extension");

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] 270101 randomized update installer leaf builder completed."
                  << std::endl;
    } else {
        std::cout << "[FAIL] 270101 randomized update installer leaf builder: "
                  << (g_failed_count - failures_before) << " check(s) failed." << std::endl;
    }
}

void TestDownloadAbortSlotLatch() {
    std::cout << "[RUN] Testing 270101 abort-slot latch across redirect hops..."
              << std::endl;
    const int failures_before = g_failed_count;

    HINTERNET h = ::WinHttpOpen(L"EmebalaChat/1.0 (270101 unit test)",
                                WINHTTP_ACCESS_TYPE_NO_PROXY, WINHTTP_NO_PROXY_NAME,
                                WINHTTP_NO_PROXY_BYPASS, 0);
    TEST_CHECK(h != nullptr,
               "270101 W1R-F10: WinHttpOpen session handle available for the latch harness");
    if (h != nullptr) {
        updatelogic::DownloadAbortSlot slot;
        TEST_CHECK(!slot.WasAborted(),
                   "270101 W1R-F10: a fresh slot is not aborted");
        // The between-hop abort: nothing is published, yet the latch lands.
        TEST_CHECK(!slot.AbortCurrent(),
                   "270101 W1R-F10: an idle AbortCurrent closes nothing (returns false)");
        TEST_CHECK(slot.WasAborted(),
                   "270101 W1R-F10: AbortCurrent latches aborted_ even with no handles");
        TEST_CHECK(!slot.Publish(updatelogic::DownloadAbortSlot::Kind::Connect, h),
                   "270101 W1R-F10: Publish refuses a new connect handle after the latch");
        TEST_CHECK(!slot.Publish(updatelogic::DownloadAbortSlot::Kind::Request, h),
                   "270101 W1R-F10: Publish refuses a new request handle after the latch");

        // ResetAborted scopes the latch to one transfer (the next DownloadUpdate).
        slot.ResetAborted();
        TEST_CHECK(!slot.WasAborted(),
                   "270101 W1R-F10: ResetAborted clears the latch for the next transfer");
        TEST_CHECK(slot.Publish(updatelogic::DownloadAbortSlot::Kind::Connect, h),
                   "270101 W1R-F10: Publish succeeds again after ResetAborted");
        TEST_CHECK(slot.AbortCurrent(),
                   "270101 W1R-F10: AbortCurrent takes and closes the published handle");
        TEST_CHECK(slot.WasAborted(), "270101 W1R-F10: the abort keeps the sticky latch");
        TEST_CHECK(!slot.AbortCurrent(),
                   "270101 W1R-F10: a second AbortCurrent closes nothing (idempotent)");
        TEST_CHECK(!slot.ClearAndClose(updatelogic::DownloadAbortSlot::Kind::Connect, h),
                   "270101 W1R-F10: the worker's ClearAndClose stays silent (exactly-once close)");
    }

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] 270101 abort-slot latch completed." << std::endl;
    } else {
        std::cout << "[FAIL] 270101 abort-slot latch: "
                  << (g_failed_count - failures_before) << " check(s) failed." << std::endl;
    }
}

void TestDownloadTerminalPostHelper() {
    std::cout << "[RUN] Testing 270101 terminal post retry helper..." << std::endl;
    const int failures_before = g_failed_count;

    // A message-only window on the test thread: the helper's success path is a
    // real PostMessageW round trip (never touches the user's desktop).
    HWND w = ::CreateWindowExW(0, L"STATIC", L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr,
                               ::GetModuleHandleW(nullptr), nullptr);
    TEST_CHECK(w != nullptr,
               "270101 W1R-F04: message-only window available for the post harness");
    if (w != nullptr) {
        const UINT kProbeMsg = WM_APP + 0x3A1;
        const bool posted = update_detail::PostTerminalMessageWithRetry(w, kProbeMsg, 7, 9);
        TEST_CHECK(posted,
                   "270101 W1R-F04: the terminal post helper posts to a live window");
        MSG msg{};
        bool got = false;
        while (::PeekMessageW(&msg, w, 0, 0, PM_REMOVE)) {
            if (msg.message == kProbeMsg && msg.wParam == 7 && msg.lParam == 9) got = true;
        }
        TEST_CHECK(got,
                   "270101 W1R-F04: the posted terminal message reaches the queue intact");
        TEST_CHECK(!update_detail::PostTerminalMessageWithRetry(
                       reinterpret_cast<HWND>(static_cast<INT_PTR>(0x1234)), kProbeMsg, 0, 0),
                   "270101 W1R-F04: a dead window fails fast (non-quota error is not retried)");
        ::DestroyWindow(w);
    }

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] 270101 terminal post retry helper completed." << std::endl;
    } else {
        std::cout << "[FAIL] 270101 terminal post retry helper: "
                  << (g_failed_count - failures_before) << " check(s) failed." << std::endl;
    }
}

void TestDownloadOwnStagingLeafName() {
    std::cout << "[RUN] Testing 270101 staging leaf classification..." << std::endl;
    const int failures_before = g_failed_count;

    TEST_CHECK(updatelogic::IsOwnUpdateStagingLeafName(
                   L"Emebalachat_Update_0.11.0_0123456789abcdef.exe"),
               "270101 W1R-R05: a builder-shaped leaf name is an own sweep target");
    TEST_CHECK(updatelogic::IsOwnUpdateStagingLeafName(
                   L"Emebalachat_Update_update_aaaaaaaaaaaaaaaa.exe"),
               "270101 W1R-R05: the fallback-tag leaf is an own sweep target");
    TEST_CHECK(!updatelogic::IsOwnUpdateStagingLeafName(L"notes.txt"),
               "270101 W1R-R05: an unrelated file is never a sweep target");
    TEST_CHECK(!updatelogic::IsOwnUpdateStagingLeafName(L"Emebalachat_Update_0.11.0.exe"),
               "270101 W1R-R05: the legacy nonce-less leaf name is not a sweep target");
    TEST_CHECK(!updatelogic::IsOwnUpdateStagingLeafName(L"Emebalachat_Update_notes.txt"),
               "270101 W1R-R05: a prefixed non-exe file is never a sweep target");
    TEST_CHECK(!updatelogic::IsOwnUpdateStagingLeafName(
                   L"Emebalachat_Update_0.11.0_0123456789ABCDEF.exe"),
               "270101 W1R-R05: an uppercase suffix is rejected");
    TEST_CHECK(!updatelogic::IsOwnUpdateStagingLeafName(
                   L"emebalachat_update_0.11.0_0123456789abcdef.exe"),
               "270101 W1R-R05: the prefix match is exact (case-sensitive)");
    TEST_CHECK(!updatelogic::IsOwnUpdateStagingLeafName(
                   L"C:\\stage\\Emebalachat_Update_0.11.0_0123456789abcdef.exe"),
               "270101 W1R-R05: only a bare file name classifies, never a full path");
    TEST_CHECK(!updatelogic::IsOwnUpdateStagingLeafName(L""),
               "270101 W1R-R05: an empty name is rejected");

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] 270101 staging leaf classification completed." << std::endl;
    } else {
        std::cout << "[FAIL] 270101 staging leaf classification: "
                  << (g_failed_count - failures_before) << " check(s) failed." << std::endl;
    }
}

void TestDownloadStagingSweep() {
    std::cout << "[RUN] Testing 270101 bounded staging sweep..." << std::endl;
    const int failures_before = g_failed_count;
    namespace fs = std::filesystem;

    std::error_code ec;
    const fs::path base = fs::temp_directory_path(ec);
    if (ec || base.empty()) {
        std::cout << "[SKIP] 270101 staging sweep: temp dir unavailable." << std::endl;
        return;
    }
    const fs::path dir = base / L"emebala_270101_sweep_probe";
    const fs::path cap_dir = base / L"emebala_270101_sweep_cap_probe";
    std::error_code rm_ec;
    fs::remove_all(dir, rm_ec);
    fs::remove_all(cap_dir, rm_ec);
    ec.clear();
    fs::create_directories(dir, ec);
    TEST_CHECK(!ec, "270101 W1R-R05: sweep fixture dir created");
    if (ec) return;

    const auto touch = [](const fs::path& path) {
        std::ofstream out(path, std::ios::binary | std::ios::trunc);
        out << "x";
    };
    const std::wstring stale1 = L"Emebalachat_Update_0.11.0_aaaaaaaaaaaaaaaa.exe";
    const std::wstring stale2 = L"Emebalachat_Update_0.12.0_bbbbbbbbbbbbbbbb.exe";
    const std::wstring keep = L"Emebalachat_Update_0.13.0_cccccccccccccccc.exe";
    const std::wstring foreign = L"notes.txt";
    const std::wstring prefixed_foreign = L"Emebalachat_Update_notes.txt";
    const std::wstring own_dir = L"Emebalachat_Update_0.11.0_dddddddddddddddd.exe";
    touch(dir / stale1);
    touch(dir / stale2);
    touch(dir / keep);
    touch(dir / foreign);
    touch(dir / prefixed_foreign);
    fs::create_directories(dir / own_dir, ec);
    ec.clear();

    update_detail::SweepStaleUpdateLeaves((dir / keep).wstring());

    const auto exists_now = [&dir](const std::wstring& name) {
        std::error_code e;
        return fs::exists(dir / name, e) && !e;
    };
    const auto is_dir_now = [&dir](const std::wstring& name) {
        std::error_code e;
        return fs::is_directory(dir / name, e) && !e;
    };
    TEST_CHECK(!exists_now(stale1) && !exists_now(stale2),
               "270101 W1R-R05: stale own leaves are deleted");
    TEST_CHECK(exists_now(keep),
               "270101 W1R-R05: the leaf this transfer is about to create is never deleted");
    TEST_CHECK(exists_now(foreign) && exists_now(prefixed_foreign),
               "270101 W1R-R05: non-leaf files (even prefixed ones) are never deleted");
    TEST_CHECK(is_dir_now(own_dir),
               "270101 W1R-R05: a directory is never deleted even when its name matches");

    // Cap: 40 own stale leaves, at most 32 entries inspected per sweep.
    ec.clear();
    fs::create_directories(cap_dir, ec);
    TEST_CHECK(!ec, "270101 W1R-R05: cap fixture dir created");
    constexpr int kTotal = 40;
    for (int i = 0; i < kTotal; ++i) {
        wchar_t name[96] = {};
        std::swprintf(name, 96, L"Emebalachat_Update_0.11.0_%016x.exe",
                      static_cast<unsigned int>(i));
        touch(cap_dir / name);
    }
    const fs::path cap_keep = cap_dir / L"Emebalachat_Update_9.9.9_ffffffffffffffff.exe";
    update_detail::SweepStaleUpdateLeaves(cap_keep.wstring());
    int remaining = 0;
    for (fs::directory_iterator it(cap_dir, ec), end; !ec && it != end; it.increment(ec)) {
        ++remaining;
    }
    TEST_CHECK(remaining == kTotal - update_detail::kUpdateStagingSweepMaxEntries,
               "270101 W1R-R05: one sweep inspects at most 32 entries (32 of 40 removed)");
    for (int pass = 0; pass < 4; ++pass) {
        update_detail::SweepStaleUpdateLeaves(cap_keep.wstring());
    }
    int after = 0;
    for (fs::directory_iterator it(cap_dir, ec), end; !ec && it != end; it.increment(ec)) {
        ++after;
    }
    TEST_CHECK(after == 0,
               "270101 W1R-R05: repeated sweeps converge to an empty staging dir");

    // Fail-silent on a missing directory and on an empty path.
    bool threw = false;
    try {
        update_detail::SweepStaleUpdateLeaves(
            (base / L"emebala_270101_absent_dir" / L"x.exe").wstring());
        update_detail::SweepStaleUpdateLeaves(L"");
    } catch (...) {
        threw = true;
    }
    TEST_CHECK(!threw,
               "270101 W1R-R05: the sweep is fail-silent on missing/invalid paths");

    fs::remove_all(dir, rm_ec);
    fs::remove_all(cap_dir, rm_ec);

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] 270101 bounded staging sweep completed." << std::endl;
    } else {
        std::cout << "[FAIL] 270101 bounded staging sweep: "
                  << (g_failed_count - failures_before) << " check(s) failed." << std::endl;
    }
}

void TestDownloadSourcePins() {
    std::cout << "[RUN] Testing 270101 download/update source pins..." << std::endl;
    const int failures_before = g_failed_count;

    const std::string uc = LoadDownloadSource(L"src\\update_checker.hpp");
    const std::string mdl = LoadDownloadSource(L"src\\model_downloader.cpp");
    const std::string dlg = LoadDownloadSource(L"src\\ui\\model_download_dialog.cpp");
    const std::string abt = LoadDownloadSource(L"src\\ui\\about_window.cpp");
    const std::string mgr = LoadDownloadSource(L"src\\ui\\gguf_model_manager_window.cpp");
    TEST_CHECK(!uc.empty() && !mdl.empty() && !dlg.empty() && !abt.empty() && !mgr.empty(),
               "270101 W1R-SEC10: the five download/update sources resolve for the pins");

    if (!uc.empty()) {
        // SEC-10: TLS 1.2|1.3 floor + 64 KiB response-header cap on EVERY
        // WinHttpOpen session this header creates (check + download).
        TEST_CHECK(uc.find("WINHTTP_OPTION_SECURE_PROTOCOLS") != std::string::npos &&
                       uc.find("WINHTTP_OPTION_MAX_RESPONSE_HEADER_SIZE") !=
                           std::string::npos &&
                       uc.find("WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_2") != std::string::npos &&
                       uc.find("WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_3") != std::string::npos,
                   "270101 W1R-SEC10: update_checker applies the TLS floor + header cap");
        TEST_CHECK(CountOfDownload(uc, "HardenWinHttpSession(hSession") == 2,
                   "270101 W1R-SEC10: every WinHttpOpen session in update_checker is hardened");
        TEST_CHECK(CountOfDownload(uc, "::WinHttpOpen(") == 2,
                   "270101 W1R-SEC10: update_checker opens exactly two sessions (both hardened)");

        // SEC-10: randomized staging leaf + bounded CREATE_NEW rotation.
        TEST_CHECK(uc.find("DownloadCreateMode::ExclusiveRandomLeaf") != std::string::npos &&
                       uc.find("RotateUpdateInstallerNonce(dest_path, rotated_nonce)") !=
                           std::string::npos &&
                       uc.find("CreateFileW(rotated.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW,") !=
                           std::string::npos,
                   "270101 W1R-SEC10: a CREATE_NEW collision rotates the leaf suffix and retries");
        TEST_CHECK(uc.find("if (options.effective_path_out != nullptr) *options.effective_path_out = out.path;") !=
                       std::string::npos,
                   "270101 W1R-SEC10: the leaf actually created is reported to the caller");

        // F-10: the abort latch refuses later Publish calls and the worker
        // fails closed on the refused publish.
        TEST_CHECK(uc.find("if (aborted_) return false;") != std::string::npos &&
                       uc.find("!connect_guard.published &&") != std::string::npos &&
                       uc.find("!request_guard.published &&") != std::string::npos,
                   "270101 W1R-F10: Publish refuses after the latch and the hop fails closed");

        // F-04: the terminal-post retry helper only retries the queue-quota error.
        TEST_CHECK(uc.find("ERROR_NOT_ENOUGH_QUOTA") != std::string::npos &&
                       uc.find("inline bool PostTerminalMessageWithRetry(") != std::string::npos &&
                       uc.find("constexpr int kMaxRetries = 20;") != std::string::npos &&
                       uc.find("inline constexpr ULONGLONG kProgressPostMinIntervalMs = 50;") !=
                           std::string::npos,
                   "270101 W1R-F04: terminal posts retry the quota error (20 x 50 ms) and "
                   "progress is coalesced at 50 ms");

        // R-05: bounded own-leaf sweep at DownloadUpdate entry + the corrected
        // cleanup comment (no phantom "caller's own-prefix pass").
        TEST_CHECK(uc.find("update_detail::SweepStaleUpdateLeaves(dest_path);") !=
                           std::string::npos &&
                       uc.find("inline constexpr int kUpdateStagingSweepMaxEntries = 32;") !=
                           std::string::npos &&
                       uc.find("IsOwnUpdateStagingLeafName(name)") != std::string::npos &&
                       uc.find("entry.symlink_status(status_ec)") != std::string::npos &&
                       uc.find("entry.path() != keep") != std::string::npos,
                   "270101 W1R-R05: DownloadUpdate sweeps only own plain leaves, keeps the new "
                   "leaf and caps the sweep at 32 entries");
        TEST_CHECK(uc.find("no other cleanup pass") != std::string::npos &&
                       uc.find("swept by the caller's own-prefix pass") == std::string::npos,
                   "270101 W1R-R05: the cleanup comment names the real sweep, no phantom pass");
    }

    if (!mdl.empty()) {
        // F-09: bounded sharing/lock backoff around the verified model move.
        const size_t loop = mdl.find("for (int move_attempt = 0; move_attempt < 6; ++move_attempt)");
        const size_t move = mdl.find("::MoveFileExW(temp_path.c_str(), final_path.c_str(),");
        TEST_CHECK(loop != std::string::npos && move != std::string::npos && loop < move,
                   "270101 W1R-F09: MoveFileExW sits inside a bounded retry loop");
        TEST_CHECK(mdl.find("ERROR_SHARING_VIOLATION") != std::string::npos &&
                       mdl.find("ERROR_LOCK_VIOLATION") != std::string::npos &&
                       mdl.find("ERROR_ACCESS_DENIED") != std::string::npos &&
                       mdl.find("::Sleep(static_cast<DWORD>(150 * (move_attempt + 1)))") !=
                           std::string::npos,
                   "270101 W1R-F09: transient sharing/lock errors retry with growing backoff");
        // F-10: the cancel watcher's slot close carries the latch hunk.
        TEST_CHECK(mdl.find("abort_slot.AbortCurrent();") != std::string::npos &&
                       mdl.find("270101 W1R-F10") != std::string::npos,
                   "270101 W1R-F10: the model cancel watcher bridges to the latching abort");
    }

    if (!dlg.empty()) {
        // F-04: coalesced progress + retried terminal done post.
        const size_t worker = dlg.find("st->worker = std::thread([st, dlg_copy]() {");
        const size_t throttle =
            dlg.find("update_detail::kProgressPostMinIntervalMs", worker);
        const size_t done =
            dlg.find("update_detail::PostTerminalMessageWithRetry(", worker);
        TEST_CHECK(worker != std::string::npos && throttle != std::string::npos &&
                       done != std::string::npos && worker < throttle && throttle < done,
                   "270101 W1R-F04: the dialog worker throttles progress and retries kMdMsgDone");
        TEST_CHECK(dlg.find("::PostMessageW(dlg_copy, kMdMsgDone") == std::string::npos,
                   "270101 W1R-F04: no unchecked kMdMsgDone post survives");
        // F-18: the worker thread construction is wrapped, fail-soft to the
        // existing ModelDlFailed Result surface.
        TEST_CHECK(dlg.find("catch (const std::exception& e)") != std::string::npos &&
                       dlg.find("UI/MdDownload/001") != std::string::npos &&
                       dlg.find("270101 W1R-F-18") != std::string::npos &&
                       dlg.find("st->outcome = modeldownloader::FetchOutcome::Failed;") !=
                           std::string::npos,
                   "270101 W1R-F-18: the dialog worker spawn is wrapped and fails soft");
    }

    if (!abt.empty()) {
        // F-08 / SEC-10: the unchecked MAX_PATH %TEMP% buffer is gone; the
        // staging dir comes from the dynamically allocated known-folder API.
        TEST_CHECK(abt.find("::GetTempPathW(") == std::string::npos,
                   "270101 W1R-F08: the unchecked GetTempPathW(MAX_PATH, temp) staging call is gone");
        TEST_CHECK(abt.find("SHGetKnownFolderPath(FOLDERID_LocalAppData") != std::string::npos &&
                       abt.find("DownloadCreateMode::ExclusiveRandomLeaf") != std::string::npos &&
                       abt.find("opts.effective_path_out = &job->download_path;") !=
                           std::string::npos,
                   "270101 W1R-SEC10: the About updater stages under %LOCALAPPDATA% with a "
                   "randomized exclusive leaf");
        // F-04: coalesced progress + retried terminal done post.
        const size_t start = abt.find("void AboutWindow::StartDownload() {");
        const size_t throttle =
            abt.find("update_detail::kProgressPostMinIntervalMs", start);
        const size_t done = abt.find("update_detail::PostTerminalMessageWithRetry(", start);
        TEST_CHECK(start != std::string::npos && throttle != std::string::npos &&
                       done != std::string::npos && start < throttle && throttle < done,
                   "270101 W1R-F04: StartDownload throttles progress and retries the done wake-up");
        TEST_CHECK(abt.find("::PostMessageW(hwnd, AboutWindow::kUpdateDownloadDoneMessage") ==
                       std::string::npos,
                   "270101 W1R-F04: no unchecked kUpdateDownloadDoneMessage post survives");
        // F-18: both About thread constructions are wrapped, fail-soft to the
        // quiet offline retry state.
        TEST_CHECK(CountOfDownload(abt, "catch (const std::exception& e)") >= 2 &&
                       abt.find("ABOUT/UpdateCheck/002") != std::string::npos &&
                       abt.find("ABOUT/StartDownload/001") != std::string::npos &&
                       abt.find("270101 W1R-F-18") != std::string::npos,
                   "270101 W1R-F-18: both About thread spawns are wrapped and fail soft");
    }

    if (!mgr.empty()) {
        // SEC-10: the HuggingFace downloader session carries the same floor/cap.
        const size_t worker = mgr.find("void HfDownloadWorker(HWND dlg, HfAddDialogState* st) {");
        const size_t tls = mgr.find("WINHTTP_OPTION_SECURE_PROTOCOLS", worker);
        const size_t cap = mgr.find("WINHTTP_OPTION_MAX_RESPONSE_HEADER_SIZE", worker);
        TEST_CHECK(worker != std::string::npos && tls != std::string::npos &&
                       cap != std::string::npos && worker < tls && worker < cap,
                   "270101 W1R-SEC10: the GGUF downloader sets the TLS floor and header cap");
        TEST_CHECK(mgr.find("WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_2") != std::string::npos &&
                       mgr.find("WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_3") != std::string::npos &&
                       mgr.find("64u * 1024u") != std::string::npos &&
                       mgr.find("UI/HfAdd/027") != std::string::npos,
                   "270101 W1R-SEC10: the GGUF downloader applies TLS 1.2|1.3 (1.2 fallback) "
                   "and the 64 KiB header cap, failing closed");
    }

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] 270101 download/update source pins completed." << std::endl;
    } else {
        std::cout << "[FAIL] 270101 download/update source pins: "
                  << (g_failed_count - failures_before) << " check(s) failed." << std::endl;
    }
}

void RunDownloadSuite() {
    TestDownloadUpdateInstallerPathBuilder();
    TestDownloadOwnStagingLeafName();
    TestDownloadStagingSweep();
    TestDownloadAbortSlotLatch();
    TestDownloadTerminalPostHelper();
    TestDownloadSourcePins();
}

} // namespace download_tests
