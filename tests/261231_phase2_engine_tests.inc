// 261231_P2 Unit C (Phase 2, group 3): consumer-side pins for the shared
// engine repo fixes FIX-020..FIX-027 (FIX_SPEC.md 그룹 3, session 261231).
// The orchestrator registers Test261231Phase2Engine() from tests/run_tests.cpp.
//
//   FIX-020 (worker ReadFrame): the WAIT_TIMEOUT cancel window must honor a
//   completed read (completed > 0 -> normal frame) instead of consuming and
//   discarding the frame — pinned on the ggml_translate_worker.cpp branch.
//
//   FIX-021 (host Connection::WriteFrameImpl): the bounded-wait cancel
//   window must honor a completed write (written = completed, success when
//   the byte count matches) — pinned on the host_main.cpp branch.
//
//   FIX-022 (v2 session client cancel_pending): the cancel-approve lambda
//   now returns bool and ALL THREE call sites honor it (two stop sites drain
//   + dispatch instead of silently dropping, the wait-failure site skips
//   fail_io on a completion instead of misclassifying it) — pinned on
//   engine_host_client_session.cpp.
//
//   FIX-023 (SendToWorker split phase): snapshot -> lock-free bounded write
//   -> re-verify(pipe + serving state), mirroring ReadFromWorker — pinned
//   structurally on host_v2_worker_manager.cpp (the settle suite keeps
//   driving the behavior).
//
//   FIX-024 (manifest family charset): WorkerFamilyFromManifestName gates
//   the middle segment to [A-Za-z0-9._-] — PURE pins (the header is
//   compiled into this TU via run_tests.cpp's engine_host_paths.hpp include).
//
//   FIX-025 (scheduler priority clamp): a non-subtitle wire item (hello
//   identity present, not drop_eligible) is floored at the default priority
//   5 — PURE behavioral pins on SchedQueue (floor, subtitle exemption,
//   identity-less items untouched, deadline-reaper recovery under a
//   priority-0 flood) plus source pins on the clamp and the enqueue-site
//   identity capture order.
//
//   FIX-026 (warmup w->process read): the KickWarmupSpawn site documents
//   the unlocked-read contract (snapshot needs a WorkerManager accessor that
//   lives in the non-editable hpp) — comment pin.
//
//   FIX-027 (threat model): the engine README carries the negotiated
//   same-user trust-boundary / privacy-not-privilege paragraph — pinned on
//   the engine README derived from the resolved engine source path (the
//   chat repo has its own README.md, so a bare "README.md" would resolve to
//   the wrong file).
//
// PASS 2 (261231 re-review):
//   FIX-020 control flow — the wait chain must be if/else-if/else so the
//   honored-completion arm cannot fall into the IoError arm (the pass-1
//   shape returned IoError for a honored frame); these pins FAIL on that
//   broken shape.
//   FIX-023 mitigation — ClosePipeLocked runs CancelIoEx before CloseHandle.
//   FIX-078 pump — the host's idle/close loop must pump its hidden close
//   window (MsgWait + PeekMessage + DispatchMessage) and the WndProc must
//   keep flipping g_close_requested.
//
// Source pins resolve engine files through the established ResolveRepoFile
// idiom (chat root first, then EMEBALA_ENGINE_REPO_DIR); an unresolvable
// file SKIPs that section with a visible [SKIP] line instead of failing, the
// same convention as the m6 orchestrator source pins. Every needle is a
// single line so CRLF/LF checkout differences cannot flip a pin.

#include <string>

namespace phase2_engine_test {

bool ReadSource(const std::wstring& relative, std::string& out) {
    const std::filesystem::path path = ResolveRepoFile(relative);
    if (path.empty()) return false;
    std::ifstream in(path, std::ios::binary);
    if (!in) return false;
    out.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    return !out.empty();
}

// Non-overlapping occurrence count (source-pin assertions on branch shapes).
std::size_t CountOccurrences(const std::string& haystack, const std::string& needle) {
    std::size_t n = 0;
    std::size_t pos = 0;
    while (!needle.empty() && (pos = haystack.find(needle, pos)) != std::string::npos) {
        ++n;
        pos += needle.size();
    }
    return n;
}

// Text between `begin` and the NEXT `end_marker` after it. Empty when either
// marker is missing, so a reshaped function fails its pins loudly instead of
// scanning to EOF.
std::string RegionBetween(const std::string& src, const char* begin, const char* end_marker) {
    const std::size_t b = src.find(begin);
    if (b == std::string::npos) return {};
    const std::size_t e = src.find(end_marker, b + 1);
    if (e == std::string::npos) return {};
    return src.substr(b, e - b);
}

} // namespace phase2_engine_test

void Test261231Phase2Engine() {
    std::cout << "[RUN] Testing 261231 Phase-2 engine fixes (FIX-020..FIX-027)..."
              << std::endl;
    const int failures_before = g_failed_count;
    namespace paths = emebalachat::enginehost::paths;
    using namespace emebalachat::host_v2;
    namespace p2e = phase2_engine_test;

    // ---- FIX-020: worker ReadFrame honors the cancel-window completion ----
    {
        std::string src;
        if (!p2e::ReadSource(L"src\\ggml_translate_worker.cpp", src)) {
            std::cout << "[SKIP] src/ggml_translate_worker.cpp not resolvable; "
                         "FIX-020 ReadFrame pin skipped."
                      << std::endl;
        } else {
            const std::string region = p2e::RegionBetween(
                src, "ReadOutcome ReadFrame(", "// ---- process-lifetime cancel flag");
            TEST_CHECK(!region.empty(), "FIX-020: the ReadFrame region was located");
            TEST_CHECK(region.find("if (w == WAIT_TIMEOUT)") != std::string::npos,
                       "FIX-020: ReadFrame keeps its WAIT_TIMEOUT cancel branch");
            // The fixed twin's exact shape (host_v2_worker_manager.cpp
            // ReadPipeFrame): cancel-approve result consulted, a completed
            // read (>0 bytes) becomes the frame instead of a Timeout drop.
            TEST_CHECK(region.find(
                           "if (::GetOverlappedResult(pipe, &ol, &completed, TRUE) && "
                           "completed > 0)") != std::string::npos,
                       "FIX-020: the WAIT_TIMEOUT branch honors the cancel-approve completion");
            TEST_CHECK(region.find("read = completed;") != std::string::npos &&
                           region.find("ok = TRUE;") != std::string::npos,
                       "FIX-020: a completed read flows into normal frame validation");
            // The true-cancel path still exits Timeout (nothing lost).
            TEST_CHECK(region.find("return ReadOutcome::Timeout;") != std::string::npos,
                       "FIX-020: a true cancel still reports Timeout");
            // PASS-2 CONTROL-FLOW PIN (would fail on the broken pass-1
            // shape): the wait chain must be if/else-if/else, so the arm
            // that honors a completion CANNOT fall into the IoError arm
            // (pass 1 kept a standalone `if (w != WAIT_OBJECT_0)` after the
            // timeout branch — w still held WAIT_TIMEOUT, so a honored frame
            // returned IoError and killed the worker).
            const std::size_t timeout_arm = region.find("if (w == WAIT_TIMEOUT)");
            const std::size_t honor = region.find("ok = TRUE;", timeout_arm);
            const std::size_t else_if = region.find("} else if (w != WAIT_OBJECT_0)");
            TEST_CHECK(timeout_arm != std::string::npos && honor != std::string::npos &&
                           else_if != std::string::npos && timeout_arm < honor &&
                           honor < else_if,
                       "FIX-020: the wait chain is if/else-if, so a honored completion "
                       "cannot fall into the IoError arm (pass-1 regression)");
            const std::size_t ioerr_after_honor =
                region.find("return ReadOutcome::IoError", honor);
            TEST_CHECK(ioerr_after_honor != std::string::npos && ioerr_after_honor > else_if,
                       "FIX-020: no IoError return sits between the honor and the chain "
                       "close (the honored path reaches validation directly)");
        }
    }

    // ---- FIX-021: host Connection::WriteFrameImpl honors completion -------
    {
        std::string src;
        if (!p2e::ReadSource(L"src\\host_main.cpp", src)) {
            std::cout << "[SKIP] src/host_main.cpp not resolvable; "
                         "FIX-021 WriteFrameImpl pin skipped."
                      << std::endl;
        } else {
            const std::string region = p2e::RegionBetween(
                src, "bool WriteFrameImpl(std::string_view json, DWORD timeout_ms,",
                "void SendResult(uint64_t id, enginehost::HostStatus status,");
            TEST_CHECK(!region.empty(), "FIX-021: the WriteFrameImpl region was located");
            // The wmgr WritePipeFrame twin (host_v2_worker_manager.cpp:324-332):
            // a write completed inside the cancel window is honored; the
            // common tail then requires written == frame.size() for success.
            TEST_CHECK(region.find("if (::GetOverlappedResult(w, &ol, &completed, TRUE))") !=
                           std::string::npos,
                       "FIX-021: the bounded-wait cancel branch honors the cancel-approve completion");
            TEST_CHECK(region.find("written = completed;") != std::string::npos &&
                           region.find("ok = TRUE;") != std::string::npos,
                       "FIX-021: a completed write reports success, not failure");
            TEST_CHECK(region.find("ok && written == frame.size()") != std::string::npos,
                       "FIX-021: success still requires the full frame byte count");
        }
    }

    // ---- FIX-022: cancel_pending returns bool, all three sites honor it ---
    {
        std::string src;
        if (!p2e::ReadSource(L"src\\engine_host_client_session.cpp", src)) {
            std::cout << "[SKIP] src/engine_host_client_session.cpp not resolvable; "
                         "FIX-022 cancel_pending pin skipped."
                      << std::endl;
        } else {
            TEST_CHECK(src.find("const auto cancel_pending = [&]() -> bool") !=
                           std::string::npos,
                       "FIX-022: cancel_pending returns the cancel-approve completion bool");
            TEST_CHECK(src.find("return done != FALSE && completed > 0;") !=
                           std::string::npos,
                       "FIX-022: true means a completed frame is waiting to be drained");
            // Exactly three call sites, every one of them BRANCHES on the
            // result (a reverted site would call it bare or discard the bool).
            TEST_CHECK(p2e::CountOccurrences(src, "if (!cancel_pending())") == 3,
                       "FIX-022: all three cancel_pending call sites branch on the result");
            TEST_CHECK(p2e::CountOccurrences(src, "cancel_pending();") == 0,
                       "FIX-022: no call site discards the result as a bare statement");
            const std::string loop = p2e::RegionBetween(src, "void ReadLoop() {",
                                                        "bool Reconnect(std::string& err_code) {");
            TEST_CHECK(!loop.empty(), "FIX-022: the ReadLoop region was located");
            // Site 3 (wait failure): fail_io only on the FALSE branch.
            const std::size_t site3 = loop.find("if (!cancel_pending()) {");
            TEST_CHECK(site3 != std::string::npos &&
                           loop.find("fail_io();", site3) != std::string::npos &&
                           loop.find("fail_io();", site3) - site3 < 120,
                       "FIX-022: the wait-failure site skips fail_io when the frame completed");
        }
    }

    // ---- FIX-023: SendToWorker split phase (snapshot -> write -> re-verify)
    {
        std::string src;
        if (!p2e::ReadSource(L"src\\host_v2_worker_manager.cpp", src)) {
            std::cout << "[SKIP] src/host_v2_worker_manager.cpp not resolvable; "
                         "FIX-023 SendToWorker pin skipped."
                      << std::endl;
        } else {
            const std::string region = p2e::RegionBetween(
                src, "bool WorkerManager::SendToWorker(const std::wstring& family, "
                     "std::string_view json) {",
                "WorkerManager::WorkerRead WorkerManager::ReadFromWorker(");
            TEST_CHECK(!region.empty(), "FIX-023: the SendToWorker region was located");
            const std::size_t snapshot = region.find("pipe = w->pipe;");
            const std::size_t write = region.find("WritePipeFrame(pipe, json)");
            const std::size_t reverify = region.find("w->pipe != pipe");
            TEST_CHECK(snapshot != std::string::npos && write != std::string::npos &&
                           reverify != std::string::npos && snapshot < write &&
                           write < reverify,
                       "FIX-023: SendToWorker runs snapshot -> lock-free write -> re-verify");
            TEST_CHECK(region.find("WritePipeFrame(w->pipe") == std::string::npos,
                       "FIX-023: the write no longer runs on the locked handle expression");
            TEST_CHECK(p2e::CountOccurrences(region,
                                             "std::lock_guard<std::mutex> lk(impl_->mu);") == 2,
                       "FIX-023: exactly two lock scopes (phase 1 snapshot, phase 3 re-verify)");
            // Terminal transitions still under the phase-3 lock.
            TEST_CHECK(region.find("w->state = WorkerState::Crashed;") != std::string::npos,
                       "FIX-023: crash finalization still happens under the manager mutex");
            // PASS-2 mitigation: ClosePipeLocked cancels in-flight I/O (the
            // lock-free write) before closing the handle.
            const std::string close_pipe = p2e::RegionBetween(
                src, "void ClosePipeLocked(WorkerHandle& w) {",
                "void CloseProcessLocked(WorkerHandle& w) {");
            TEST_CHECK(!close_pipe.empty() &&
                           close_pipe.find("::CancelIoEx(w.pipe, nullptr);") !=
                               std::string::npos &&
                           close_pipe.find("::CancelIoEx(w.pipe, nullptr);") <
                               close_pipe.find("::CloseHandle(w.pipe);"),
                       "FIX-023: ClosePipeLocked cancels pending I/O before CloseHandle");
        }
    }

    // ---- FIX-024: manifest family charset gate (PURE) ---------------------
    {
        TEST_CHECK(paths::WorkerFamilyFromManifestName(L"worker.a b.manifest").empty(),
                   "FIX-024: a space in the family segment is rejected (spec pin)");
        TEST_CHECK(paths::WorkerFamilyFromManifestName(L"worker.a/b.manifest").empty(),
                   "FIX-024: a path separator in the family segment is rejected");
        TEST_CHECK(paths::WorkerFamilyFromManifestName(L"worker.a+b.manifest").empty(),
                   "FIX-024: an out-of-charset symbol is rejected");
        TEST_CHECK(paths::WorkerFamilyFromManifestName(L"worker.ggml asr.manifest").empty(),
                   "FIX-024: an embedded space is rejected");
        // The in-charset domain still extracts (incl. the pool's own names).
        TEST_CHECK(paths::WorkerFamilyFromManifestName(L"worker.ggml-asr.manifest") ==
                       L"ggml-asr",
                   "FIX-024: hyphenated family names still extract");
        TEST_CHECK(paths::WorkerFamilyFromManifestName(L"worker.A_1.2.manifest") ==
                       L"A_1.2",
                   "FIX-024: [A-Za-z0-9._-] names still extract");
        TEST_CHECK(paths::WorkerFamilyFromManifestName(
                       paths::WorkerManifestName(L"ggml-translate")) == L"ggml-translate",
                   "FIX-024: build-then-extract roundtrip survives the gate");
        TEST_CHECK(paths::WorkerFamilyFromManifestName(L"worker.manifest").empty(),
                   "FIX-024: the legacy bare manifest still has no family");
        // The scheme check itself is unchanged: the gate lives in the
        // extractor, so enumeration candidates still match IsWorkerManifestName.
        TEST_CHECK(paths::IsWorkerManifestName(L"worker.a b.manifest"),
                   "FIX-024: IsWorkerManifestName (scheme check) is untouched");
    }

    // ---- FIX-025: priority clamp by hello identity (PURE + source) --------
    {
        // (a) A wire item (identity present, non-subtitle class) floors at 5.
        {
            SchedQueue q;
            SchedItem evicted;
            SchedItem wire;
            wire.priority = 0;
            wire.client = "emebala-chat";
            TEST_CHECK(q.TryEnqueue(wire, 1, evicted) == EnqueueResult::Enqueued,
                       "FIX-025: the identified wire item enqueues");
            SchedItem out, expired;
            bool had = false;
            TEST_CHECK(q.Pop(out, 0, expired, had) && !had && out.priority == 5,
                       "FIX-025: a priority-0 non-subtitle wire item floors at 5");
        }
        // (b) Above the floor passes through; the subtitle class is exempt.
        {
            SchedQueue q;
            SchedItem evicted;
            SchedItem hi;
            hi.priority = 9;
            hi.client = "emebala-chat";
            SchedItem subtitle;
            subtitle.priority = 1;
            subtitle.client = "emebala-listner";
            subtitle.drop_eligible = true;
            (void)q.TryEnqueue(hi, 1, evicted);
            (void)q.TryEnqueue(subtitle, 2, evicted);
            SchedItem out, expired;
            bool had = false;
            TEST_CHECK(q.Pop(out, 0, expired, had) && !had && out.priority == 1,
                       "FIX-025: the drop_eligible subtitle class keeps sub-5 priority");
            TEST_CHECK(q.Pop(out, 0, expired, had) && !had && out.priority == 9,
                       "FIX-025: a priority above the floor passes through untouched");
        }
        // (c) Identity-less items keep the raw priority — the pure §V2-4.6
        // ordering pins in m6_engine_host_orchestrator_tests.inc stay exact.
        {
            SchedQueue q;
            SchedItem evicted;
            SchedItem raw;
            raw.priority = 1; // no client: internal/test fixture, not wire
            (void)q.TryEnqueue(raw, 1, evicted);
            SchedItem out, expired;
            bool had = false;
            TEST_CHECK(q.Pop(out, 0, expired, had) && !had && out.priority == 1,
                       "FIX-025: an identity-less item keeps its raw priority");
        }
        // (d) The clamp is visible in dispatch order: an identity-less 1
        // still beats a floored wire 0 (which became 5).
        {
            SchedQueue q;
            SchedItem evicted;
            SchedItem wire;
            wire.priority = 0;
            wire.client = "emebala-chat";
            SchedItem raw;
            raw.priority = 1;
            (void)q.TryEnqueue(wire, 1, evicted);
            (void)q.TryEnqueue(raw, 2, evicted);
            SchedItem out, expired;
            bool had = false;
            TEST_CHECK(q.Pop(out, 0, expired, had) && !had && out.enqueue_seq == 2 &&
                           out.priority == 1,
                       "FIX-025: the floored wire item dispatches after the raw priority-1 item");
        }
        // (e) The audit's regression pin: a priority-0 flood cannot starve
        // the deadline reaper — the priority-9 item's expiry is recovered.
        {
            SchedQueue q(16);
            SchedItem evicted;
            for (int i = 0; i < 12; ++i) {
                SchedItem flood;
                flood.priority = 0;
                flood.client = "emebala-chat"; // wire flood -> floored to 5
                TEST_CHECK(q.TryEnqueue(flood, static_cast<std::uint64_t>(i + 1),
                                        evicted) == EnqueueResult::Enqueued,
                           "FIX-025: the priority-0 wire flood enqueues (floored)");
            }
            SchedItem slow;
            slow.priority = 9;
            slow.client = "emebala-chat";
            slow.deadline_ms = 100;
            TEST_CHECK(q.TryEnqueue(slow, 100, evicted) == EnqueueResult::Enqueued,
                       "FIX-025: the priority-9 item enqueues behind the flood");
            std::vector<SchedItem> expired_all;
            TEST_CHECK(q.ReaperPass(200, expired_all) == 1 &&
                           expired_all[0].priority == 9,
                       "FIX-025: the deadline reaper recovers the priority-9 item "
                       "under a priority-0 flood");
            TEST_CHECK(q.Size() == 12,
                       "FIX-025: only the expired item left the flooded queue");
        }
        // (f) Source pins: the clamp lives in TryEnqueue, keyed on the hello
        // identity the host captures BEFORE the enqueue call.
        {
            std::string sched;
            if (!p2e::ReadSource(L"src\\host_v2_scheduler.cpp", sched)) {
                std::cout << "[SKIP] src/host_v2_scheduler.cpp not resolvable; "
                             "FIX-025 scheduler source pin skipped."
                          << std::endl;
            } else {
                TEST_CHECK(sched.find("priority clamp CHOSEN over aging") != std::string::npos,
                           "FIX-025: the clamp-over-aging decision is documented in the header");
                TEST_CHECK(sched.find("if (!item.client.empty() && !item.drop_eligible &&") !=
                               std::string::npos,
                           "FIX-025: TryEnqueue floors the non-subtitle wire item");
                TEST_CHECK(sched.find("item.priority < kSchedulerDefaultPriority") !=
                               std::string::npos,
                           "FIX-025: the floor is the default priority (5)");
            }
            std::string host;
            if (!p2e::ReadSource(L"src\\host_main.cpp", host)) {
                std::cout << "[SKIP] src/host_main.cpp not resolvable; "
                             "FIX-025 host capture pin skipped."
                          << std::endl;
            } else {
                const std::size_t capture = host.find("item.client = conn.client");
                const std::size_t enqueue = host.find("g_scheduler.Enqueue(item, evicted)");
                TEST_CHECK(capture != std::string::npos && enqueue != std::string::npos &&
                               capture < enqueue,
                           "FIX-025: the v2 enqueue site captures the hello identity before "
                           "g_scheduler.Enqueue");
            }
        }
    }

    // ---- FIX-026: KickWarmupSpawn documents the unlocked w->process read --
    {
        std::string src;
        if (!p2e::ReadSource(L"src\\host_main.cpp", src)) {
            std::cout << "[SKIP] src/host_main.cpp not resolvable; "
                         "FIX-026 KickWarmupSpawn pin skipped."
                      << std::endl;
        } else {
            const std::string region = p2e::RegionBetween(
                src, "void KickWarmupSpawn(host_v2::WorkerManager& wmgr, const std::wstring& family,",
                "void JoinWarmupSpawns() {");
            TEST_CHECK(!region.empty(), "FIX-026: the KickWarmupSpawn region was located");
            TEST_CHECK(region.find("FIX-026") != std::string::npos &&
                           region.find("TranslatePoolMarkRelayed(model_id, w->process)") !=
                               std::string::npos,
                       "FIX-026: the w->process read carries its documented contract comment");
            TEST_CHECK(region.find("WITHOUT the manager mutex") != std::string::npos,
                       "FIX-026: the comment states the read is outside the manager mutex");
        }
    }

    // ---- FIX-027: engine README negotiated threat model -------------------
    {
        const std::filesystem::path host_path = ResolveRepoFile(L"src\\host_main.cpp");
        if (host_path.empty()) {
            std::cout << "[SKIP] engine src/host_main.cpp not resolvable; "
                         "FIX-027 README pin skipped."
                      << std::endl;
        } else {
            // The engine root is the parent of src/ — a bare "README.md"
            // would resolve to the chat repo's own README first.
            const std::filesystem::path readme =
                host_path.parent_path().parent_path() / L"README.md";
            std::ifstream in(readme, std::ios::binary);
            if (!in) {
                std::cout << "[SKIP] engine README.md not found at "
                          << readme.string() << "; FIX-027 pin skipped." << std::endl;
            } else {
                std::string text;
                text.assign(std::istreambuf_iterator<char>(in),
                            std::istreambuf_iterator<char>());
                TEST_CHECK(text.find("## Threat model (session 261231, FIX-027)") !=
                               std::string::npos,
                           "FIX-027: the engine README carries the threat-model section");
                TEST_CHECK(text.find("Same user = same trust boundary") !=
                               std::string::npos,
                           "FIX-027: same-user trust boundary is stated");
                TEST_CHECK(text.find("privacy boundary, not a privilege boundary") !=
                               std::string::npos,
                           "FIX-027: file/pipe protection is privacy, not privilege");
                TEST_CHECK(text.find("Spoofing effect scope") != std::string::npos &&
                           text.find("elevate privileges, reach another user's data") !=
                               std::string::npos,
                           "FIX-027: the policy/registry spoofing effect scope is bounded");
            }
        }
    }

    // ---- FIX-078 (pass 2): the hidden close window has a real pump ------
    {
        std::string src;
        if (!p2e::ReadSource(L"src\\host_main.cpp", src)) {
            std::cout << "[SKIP] src/host_main.cpp not resolvable; "
                         "FIX-078 pump pin skipped."
                      << std::endl;
        } else {
            // The window's owner thread must pump its queue — without
            // MsgWait/PeekMessage/DispatchMessage the WndProc never runs
            // and taskkill without /F can never reach the shutdown path.
            const std::string loop = p2e::RegionBetween(
                src, "bool close_requested = false;",
                "if (idle_for >= idle_exit_ms) break;");
            TEST_CHECK(!loop.empty(), "FIX-078: the idle/close loop region was located");
            TEST_CHECK(
                loop.find("MsgWaitForMultipleObjects(1, &g_stop_event, FALSE, kIdlePollMs,") !=
                    std::string::npos,
                "FIX-078: the idle poll waits with MsgWaitForMultipleObjects (input-aware)");
            TEST_CHECK(loop.find("while (::PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE))") !=
                           std::string::npos,
                "FIX-078: pending messages are drained with PeekMessageW");
            TEST_CHECK(loop.find("::DispatchMessageW(&msg);") != std::string::npos,
                "FIX-078: messages are dispatched (HostCloseWndProc can run)");
            TEST_CHECK(loop.find("g_close_requested") != std::string::npos,
                "FIX-078: the pump integrates with the existing close latch");
            // The WndProc still flips the latch on the close/end-session paths.
            const std::string wnd = p2e::RegionBetween(
                src, "LRESULT CALLBACK HostCloseWndProc",
                "// ---- v2 orchestrator singletons");
            TEST_CHECK(!wnd.empty() && wnd.find("case WM_CLOSE:") != std::string::npos &&
                           wnd.find("case WM_QUERYENDSESSION:") != std::string::npos &&
                           wnd.find("g_close_requested.store") != std::string::npos,
                       "FIX-078: WM_CLOSE / WM_QUERYENDSESSION set the existing stop flag");
        }
    }

    TEST_CHECK(g_failed_count == failures_before, "phase2-engine: suite had no failures");
}
