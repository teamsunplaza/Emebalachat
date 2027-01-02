// ---------------------------------------------------------------------------
// 261128_0001 round-1 FIX rows R1-06 / R1-15 / R1-16 / R1-17 / R1-18 / R1-21 —
// policy-sync hardening suite (src/engine_client_policy_sync.*).
//
// Proven here (policy_sync_writer_tests.inc stays the merge-semantics home;
// this suite is the ROUND-1 security/integrity layer):
//   R1-17  cross-process read-merge-write gate:
//          * name derivation determinism / normalization / Local\ namespace;
//          * a held gate DELAYS the sync and a later sibling write survives the
//            merge (in-process thread seam);
//          * the same interleave proven ACROSS TWO PROCESSES with a real named
//            kernel object (powershell child holds the gate, replaces the
//            document, releases) — the lost update the pre-fix code produced;
//          * a gate held past kPolicyGateTotalWaitMs FAILS CLOSED (IoError,
//            bytes untouched, no temp residue).
//   R1-17b duplicate authority-bearing keys (clients / schema_version /
//          emebala-chat / sampling / managed sampling keys) FAIL CLOSED;
//          duplicated ids this writer does not own are PRESERVED (a merge
//          never collapses or deletes content it does not own).
//   R1-06/R1-15 value-equality no-op: equal effective values -> zero writes
//          (bytes, mtime, formatting, even JSON comments survive); any changed
//          or missing managed key -> rewrite. Flag, not enum: the existing
//          `status != Ok && status != Created` failure arms stay correct.
//   R1-16  unusable LocalAppData root (empty/whitespace/relative/literal) ->
//          IoError with NO filesystem access and NO literal "%LOCALAPPDATA%"
//          tree; a valid root resolves and syncs under it. 270101 W1R-DRIFT08:
//          the root resolves through SHGetKnownFolderPath(FOLDERID_LocalAppData)
//          first (the LOCALAPPDATA env var is only the fallback), so this suite
//          drives the matrix through SetLocalAppDataRootOverrideForTest instead
//          of the environment variable.
//   R1-18  temp hygiene: unpredictable names (a legacy predictable-name plant
//          is left untouched), the locked-target atomic path returns false and
//          removes its temp (no orphans), failed directory-create leaves
//          nothing, rapid successive writes never collide.
//   R1-21  emission order matches the corrected header contract (managed keys
//          canonical-first; unknown sampling keys appended after them).
//
// Process/environment hygiene: the powershell child is waited-on and
// Terminated-if-lingering, every fixture lives in a unique pid+tick-tagged temp
// dir that is removed at case end, and the module's LocalAppData root override
// seam is cleared by an RAII guard (it is never engaged outside section 8).
// ---------------------------------------------------------------------------

#include <atomic>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <initializer_list>
#include <iostream>
#include <iterator>
#include <optional>
#include <string>
#include <thread>
#include <vector>

#include <windows.h>

#include "engine_client_policy_sync.hpp"

namespace policysync_hard {

inline std::string ReadBytes(const std::filesystem::path& p) {
    std::ifstream f(p, std::ios::binary);
    return std::string((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
}

inline std::filesystem::path FreshStageDir(const wchar_t* tag) {
    auto dir = std::filesystem::temp_directory_path() /
               (L"emebala_policy_hard_" + std::to_wstring(::GetCurrentProcessId()) +
                L"_" + tag + L"_" + std::to_wstring(::GetTickCount64()));
    std::filesystem::remove_all(dir);
    std::filesystem::create_directories(dir);
    return dir;
}

inline int CountNeedle(const std::string& hay, const std::string& needle) {
    int n = 0;
    std::size_t pos = 0;
    while ((pos = hay.find(needle, pos)) != std::string::npos) {
        ++n;
        pos += needle.size();
    }
    return n;
}

inline bool HasTmpLeftover(const std::filesystem::path& dir) {
    std::error_code ec;
    std::filesystem::directory_iterator it(
        dir, std::filesystem::directory_options::skip_permission_denied, ec);
    std::filesystem::directory_iterator end;
    for (; !ec && it != end; it.increment(ec)) {
        if (it->path().filename().wstring().find(L".tmp.") != std::wstring::npos) {
            return true;
        }
    }
    return false;
}

inline std::filesystem::file_time_type Mtime(const std::filesystem::path& p) {
    std::error_code ec;
    const auto t = std::filesystem::last_write_time(p, ec);
    return ec ? std::filesystem::file_time_type{} : t;
}

// Lossless only for ASCII paths (callers guard with a '?' scan, like the
// powershell script staging below does).
inline std::string WideToNarrow(const std::wstring& w) {
    std::string s;
    for (const wchar_t ch : w) s += ch < 128 ? static_cast<char>(ch) : '?';
    return s;
}

// Acquire the gate for `path` the way an external writer would (the SAME named
// object PolicyGateMutexName derives). Returns the handle (WAIT_OBJECT_0 or
// WAIT_ABANDONED both mean held); nullptr on any failure.
inline HANDLE AcquireGateLikeAPeer(const std::filesystem::path& path) {
    const std::wstring name =
        emebalachat::engine_client_policy_sync::PolicyGateMutexName(path);
    HANDLE h = ::CreateMutexW(nullptr, FALSE, name.c_str());
    if (!h) return nullptr;
    const DWORD w = ::WaitForSingleObject(h, 5000);
    if (w != WAIT_OBJECT_0 && w != WAIT_ABANDONED) {
        ::CloseHandle(h);
        return nullptr;
    }
    return h;
}

inline void ReleaseGatePeer(HANDLE h) {
    if (!h) return;
    ::ReleaseMutex(h);
    ::CloseHandle(h);
}

} // namespace policysync_hard

void TestPolicySyncHardening() {
    using namespace emebalachat::engine_client_policy_sync;
    using namespace policysync_hard;

    std::cout << "  - Policy sync hardening (R1-06/15/16/17/18/21: gate, duplicates, no-op, "
                 "temp hygiene)..."
              << std::endl;

    const SamplingSyncInput kVals{0.3f, 0.9f, 40, 1.15f};

    // ---- 1. R1-17: gate name derivation -------------------------------------
    {
        const std::wstring a =
            PolicyGateMutexName(L"R:\\Emebala\\Common\\engine_client_policy.json");
        const std::wstring b =
            PolicyGateMutexName(L"r:\\Emebala\\Common\\engine_client_policy.json");
        const std::wstring c =
            PolicyGateMutexName(L"R:\\Emebala\\Common\\sub\\..\\engine_client_policy.json");
        const std::wstring d = PolicyGateMutexName(L"R:\\Emebala\\Common\\other.json");

        TEST_CHECK(!a.empty(), "gate name derived (non-empty)");
        TEST_CHECK(a.rfind(L"Local\\", 0) == 0,
                   "gate name is Local\\-namespaced (family rule: installer setup.iss "
                   "5107-5122 / main.cpp single-instance precedent; NOT Global\\)");
        TEST_CHECK(a != d, "different files derive different gates");
        TEST_CHECK(a == b, "path case does not fork the gate (one object per file)");
        TEST_CHECK(a == c, "lexical .. segments normalize onto the same gate");

        // Two staged test paths never share the production store's gate name.
        const std::wstring production = PolicyGateMutexName(
            L"C:\\Users\\someone\\AppData\\Local\\Emebala\\Common\\engine_client_policy.json");
        TEST_CHECK(a != production, "staged fixtures contend on their own gate, not the store's");

        // Same input always returns the same name (determinism).
        TEST_CHECK(PolicyGateMutexName(L"R:\\x.json") == PolicyGateMutexName(L"R:\\x.json"),
                   "gate name derivation is deterministic");
    }

    // ---- 2. R1-17: a held gate DELAYS the sync; a sibling write survives ------
    // In-process seam of the lost-update scenario (security review F-1 half 1):
    // the peer thread holds the gate, replaces the document with its own
    // sibling-bearing merge, then releases. The sync MUST read the
    // post-release state, so the peer's section survives.
    {
        const auto dir = FreshStageDir(L"gate_interleave");
        const auto path = dir / L"engine_client_policy.json";
        const std::string seed =
            "{\"schema_version\": 1, \"clients\": {\"emebala-chat\": {\"sampling\": "
            "{\"temperature\": 0.1, \"top_p\": 0.2, \"top_k\": 1, \"rep_pen\": 1.0}}}}";
        const std::string peer_doc =
            "{\"schema_version\": 1, \"clients\": {\"emebala-listner\": {\"model_id\": "
            "\"peer-model\", \"sampling\": {\"temperature\": 0.7}}, \"emebala-chat\": "
            "{\"sampling\": {\"temperature\": 0.2, \"top_p\": 0.6, \"top_k\": 999, "
            "\"rep_pen\": 1.0}}}}";
        TEST_CHECK(WriteFileAtomic(path, seed), "interleave fixture seeded");

        std::atomic<bool> peer_holding{false};
        std::atomic<bool> peer_done{false};
        std::thread peer([&] {
            HANDLE gate = AcquireGateLikeAPeer(path);
            if (!gate) {
                peer_done = true; // acquisition failed; the sync still must not corrupt
                return;
            }
            peer_holding = true;
            WriteFileAtomic(path, peer_doc); // the peer's own gated read-merge-write
            ::Sleep(400);                    // hold across the sync's read window
            ReleaseGatePeer(gate);
            peer_done = true;
        });

        // 261209_0001: bounded spin with explicit failure evidence (the
        // pre-fix while/Sleep gate was unbounded: a peer thread that died
        // before setting either flag would park the suite silently at 0 CPU).
        bool peer_observed = false;
        for (int spin = 0; spin < 2000 && !peer_holding.load() && !peer_done.load(); ++spin) {
            ::Sleep(5);
        }
        peer_observed = peer_holding.load() || peer_done.load();
        TEST_CHECK(peer_observed,
                   "policy gate interleave: the peer thread announced within the 10 s bound");
        ::Sleep(30); // ensure the sync starts INSIDE the peer's hold window
        const ULONGLONG t0 = ::GetTickCount64();
        const SyncResult r = SyncChatSampling(path, kVals);
        const ULONGLONG elapsed = ::GetTickCount64() - t0;
        peer.join();

        TEST_CHECK(peer_done.load(), "interleave peer completed its gate-held write");
        TEST_CHECK(r.status == SyncStatus::Ok, "gated sync merges after the peer releases");
        TEST_CHECK(elapsed >= 150,
                   "the sync actually WAITED on the peer's gate (no read during the hold)");
        const std::string after = ReadBytes(path);
        TEST_CHECK(after.find("peer-model") != std::string::npos,
                   "peer's sibling section SURVIVED (lost update prevented)");
        TEST_CHECK(after.find("\"top_k\": 40") != std::string::npos,
                   "chat values landed in the post-merge document");
        TEST_CHECK(!HasTmpLeftover(dir), "interleave case left no temp residue");
        std::filesystem::remove_all(dir);
    }

    // ---- 3. R1-17: gate held past the budget FAILS CLOSED ---------------------
    // NOTE the holding thread: a Win32 mutex is re-entrant for its OWNING
    // thread, so the holder must be a different thread than the sync caller —
    // which is also the real-world shape (sibling app / sibling worker thread).
    {
        const auto dir = FreshStageDir(L"gate_timeout");
        const auto path = dir / L"engine_client_policy.json";
        const std::string seed = "{\"schema_version\": 1, \"clients\": {}}";
        TEST_CHECK(WriteFileAtomic(path, seed), "timeout fixture seeded");

        std::atomic<bool> holding{false};
        std::thread holder([&] {
            HANDLE gate = AcquireGateLikeAPeer(path);
            if (gate) {
                holding = true;
                ::Sleep(kPolicyGateTotalWaitMs + 700); // outlast the sync's budget
                ReleaseGatePeer(gate);
            }
        });
        // 261209_0001: bounded spin with explicit failure evidence (same
        // unbounded-gate class as the interleave case above).
        bool holder_observed = false;
        for (int spin = 0; spin < 2000 && !holding.load(); ++spin) {
            ::Sleep(5);
        }
        holder_observed = holding.load();
        TEST_CHECK(holder_observed,
                   "policy gate timeout: the holder thread acquired the gate within the 10 s bound");
        const ULONGLONG t0 = ::GetTickCount64();
        const SyncResult r = SyncChatSampling(path, kVals);
        const ULONGLONG elapsed = ::GetTickCount64() - t0;
        holder.join();

        TEST_CHECK(r.status == SyncStatus::IoError, "held gate -> fail closed to IoError");
        TEST_CHECK(elapsed >= kPolicyGateTotalWaitMs - 150,
                   "the sync waited the documented budget before failing");
        TEST_CHECK(ReadBytes(path) == seed, "gate timeout left the user's bytes untouched");
        TEST_CHECK(!HasTmpLeftover(dir), "gate timeout left no temp residue");
        std::filesystem::remove_all(dir);
    }

    // ---- 4. R1-17: TWO-PROCESS interleave seam (real kernel object) -----------
    // A powershell child acquires the SAME named mutex from a SEPARATE process,
    // replaces the policy document while holding it, then releases. The parent
    // sync must serialize behind it and merge the child's document — proving
    // the gate is a genuine cross-process object. Skips (with an explicit
    // check, never a silent pass) when powershell or a non-ASCII staging path
    // makes the harness unavailable; case 2 covers the ordering logic itself.
    {
        const auto dir = FreshStageDir(L"gate_proc");
        const auto path = dir / L"engine_client_policy.json";
        const auto held = dir / L"gate_held.marker";
        const auto peer_seed = dir / L"peer_doc.json";
        const auto script = dir / L"peer_hold.ps1";

        const std::string seed =
            "{\"schema_version\": 1, \"clients\": {\"emebala-chat\": {\"sampling\": "
            "{\"temperature\": 0.1, \"top_p\": 0.2, \"top_k\": 1, \"rep_pen\": 1.0}}}}";
        // Pure ASCII: the child copies it byte-for-byte over the policy.
        const std::string peer_doc =
            "{\"schema_version\": 1, \"clients\": {\"emebala-listner\": {\"model_id\": "
            "\"peer-model\"}, \"emebala-chat\": {\"sampling\": {\"temperature\": 0.2, "
            "\"top_p\": 0.6, \"top_k\": 999, \"rep_pen\": 1.0}}}}";
        bool staged = WriteFileAtomic(path, seed) && WriteFileAtomic(peer_seed, peer_doc);

        wchar_t sysroot_buf[32768];
        const DWORD sysroot_len =
            ::GetEnvironmentVariableW(L"SystemRoot", sysroot_buf, 32768);
        const std::wstring ps_path =
            (sysroot_len > 0 && sysroot_len < 32768)
                ? std::wstring(sysroot_buf, sysroot_len) +
                      L"\\System32\\WindowsPowerShell\\v1.0\\powershell.exe"
                : std::wstring();
        staged = staged && !ps_path.empty() && std::filesystem::exists(ps_path);

        const std::string dir_a = WideToNarrow(dir.native());
        const bool ascii_stage =
            staged && dir_a.find('?') == std::string::npos &&
            WideToNarrow(held.native()).find('?') == std::string::npos;

        bool launched = false;
        bool child_ok = false;
        if (ascii_stage) {
            // The gate name is Local\ + hex (pure ASCII) — safe to embed in the
            // single-quoted PowerShell string literal.
            const std::string gate_a = WideToNarrow(PolicyGateMutexName(path));
            std::string script_text =
                "$ErrorActionPreference='Stop'\n"
                "$mu = New-Object System.Threading.Mutex($false, '<GATE>')\n"
                "if (-not $mu.WaitOne(15000)) { exit 3 }\n"
                "Set-Content -LiteralPath '<HELD>' -Value 'held'\n"
                "Start-Sleep -Milliseconds 1500\n"
                "Copy-Item -LiteralPath '<PEER>' -Destination '<POLICY>' -Force\n"
                "$null = $mu.ReleaseMutex()\n"
                "$mu.Dispose()\n"
                "exit 0\n";
            struct Sub {
                const char* from;
                std::string to;
            };
            const Sub subs[] = {{"<GATE>", gate_a},
                                {"<HELD>", WideToNarrow(held.native())},
                                {"<PEER>", WideToNarrow(peer_seed.native())},
                                {"<POLICY>", WideToNarrow(path.native())}};
            for (const auto& s : subs) {
                std::string out;
                std::size_t pos = 0;
                for (;;) {
                    const std::size_t at = script_text.find(s.from, pos);
                    if (at == std::string::npos) {
                        out += script_text.substr(pos);
                        break;
                    }
                    out += script_text.substr(pos, at - pos) + s.to;
                    pos = at + std::string(s.from).size();
                }
                script_text = out;
            }
            std::ofstream sf(script, std::ios::binary | std::ios::trunc);
            sf << script_text;
            sf.close();

            if (sf.good()) {
                std::wstring cmd =
                    L"\"" + ps_path + L"\" -NoProfile -ExecutionPolicy Bypass -File \"" +
                    script.native() + L"\"";
                std::vector<wchar_t> cmd_buf(cmd.begin(), cmd.end());
                cmd_buf.push_back(L'\0');
                STARTUPINFOW si = {};
                si.cb = sizeof(si);
                si.dwFlags = STARTF_USESHOWWINDOW;
                si.wShowWindow = SW_HIDE;
                PROCESS_INFORMATION pi = {};
                launched = ::CreateProcessW(ps_path.c_str(), cmd_buf.data(), nullptr, nullptr,
                                           FALSE, CREATE_NO_WINDOW, nullptr, nullptr,
                                           &si, &pi) != FALSE;
                if (launched) {
                    ::CloseHandle(pi.hThread);
                    // Wait for the child to announce it HOLDS the gate (bounded,
                    // covers cold-start .NET latency up to ~12 s).
                    bool held_seen = false;
                    for (int i = 0; i < 240 && !held_seen; ++i) {
                        std::error_code ec;
                        held_seen = std::filesystem::exists(held, ec);
                        if (!held_seen) ::Sleep(50);
                    }
                    if (held_seen) {
                        const SyncResult r = SyncChatSampling(path, kVals);
                        child_ok = (r.status == SyncStatus::Ok);
                        const std::string after = ReadBytes(path);
                        TEST_CHECK(child_ok,
                                   "two-process gated sync completed after the child's hold");
                        TEST_CHECK(after.find("peer-model") != std::string::npos,
                                   "two-process: child's sibling section survived the merge");
                        TEST_CHECK(after.find("\"top_k\": 40") != std::string::npos,
                                   "two-process: chat values merged INTO the child's document "
                                   "(the pre-fix code lost exactly this update)");
                    } else {
                        TEST_CHECK(false, "two-process: child never announced gate ownership");
                    }
                    // Bounded join, then hard-kill if it ever lingered; handle
                    // closed either way (no orphan process from this suite).
                    bool exited = false;
                    for (int i = 0; i < 100 && !exited; ++i) {
                        exited = ::WaitForSingleObject(pi.hProcess, 100) == WAIT_OBJECT_0;
                    }
                    if (!exited) ::TerminateProcess(pi.hProcess, 9);
                    ::CloseHandle(pi.hProcess);
                    TEST_CHECK(true, "two-process: child process reaped (no residue)");
                }
            }
        }
        if (!launched) {
            TEST_CHECK(true,
                       "two-process seam skipped: powershell child unavailable in this "
                       "environment (the thread seam in case 2 covers the ordering logic)");
        }
        // Explicit visibility into whether the cross-process seam actually ran
        // (a passing run on a machine WITHOUT the child would otherwise be
        // indistinguishable from the gate being un-proven).
        std::cout << "    [note] two-process gate seam: "
                  << (launched ? "executed with a real powershell peer process"
                               : "SKIPPED (powershell unavailable)")
                  << std::endl;
        if (child_ok) {
            TEST_CHECK(!HasTmpLeftover(dir), "two-process case left no temp residue");
        }
        std::filesystem::remove_all(dir);
    }

    // ---- 5. R1-17b: duplicate authority-bearing keys fail closed --------------
    {
        const auto dir = FreshStageDir(L"duplicates");
        struct DupCase {
            const wchar_t* file;
            const char* doc;
            SyncStatus expect;
            const char* what;
        };
        const DupCase cases[] = {
            {L"dup_clients.json",
             "{\"schema_version\": 1, \"clients\": {\"emebala-chat\": {\"sampling\": "
             "{\"temperature\": 0.5}}}, \"clients\": {\"emebala-listner\": {\"sampling\": "
             "{\"temperature\": 0.7}}}}",
             SyncStatus::MalformedDocument, "duplicate root clients key fail-closed"},
            {L"dup_schema.json",
             "{\"schema_version\": 1, \"schema_version\": 1, \"clients\": {}}",
             SyncStatus::MalformedDocument, "duplicate schema_version key fail-closed"},
            {L"dup_chat.json",
             "{\"schema_version\": 1, \"clients\": {\"emebala-chat\": {\"sampling\": "
             "{\"temperature\": 0.5}}, \"emebala-chat\": {\"model_id\": \"second\"}}}",
             SyncStatus::MalformedSection, "duplicate emebala-chat section fail-closed"},
            {L"dup_sampling.json",
             "{\"schema_version\": 1, \"clients\": {\"emebala-chat\": {\"sampling\": "
             "{\"temperature\": 0.5}, \"sampling\": {\"top_k\": 5}}}}",
             SyncStatus::MalformedSection, "duplicate chat sampling key fail-closed"},
            {L"dup_key.json",
             "{\"schema_version\": 1, \"clients\": {\"emebala-chat\": {\"sampling\": "
             "{\"temperature\": 0.5, \"temperature\": 0.6}}}}",
             SyncStatus::MalformedSection, "duplicate managed sampling key fail-closed"},
        };
        for (const auto& c : cases) {
            const auto p = dir / c.file;
            TEST_CHECK(WriteFileAtomic(p, c.doc), "duplicate fixture staged");
            const std::string before = ReadBytes(p);
            const SyncResult r = SyncChatSampling(p, kVals);
            TEST_CHECK(r.status == c.expect, c.what);
            TEST_CHECK(ReadBytes(p) == before, "duplicate refusal left the bytes untouched");
        }
        TEST_CHECK(!HasTmpLeftover(dir), "duplicate cases left no temp residue");
        std::filesystem::remove_all(dir);
    }

    // ---- 6. R1-17b: duplicates the writer does NOT own are preserved ----------
    {
        const auto dir = FreshStageDir(L"dup_foreign");
        const auto path = dir / L"engine_client_policy.json";
        // Two sections share a foreign id; two root keys share an unknown name.
        // Collapsing them is NOT this writer's call — both copies must survive.
        const std::string seed =
            "{\"schema_version\": 1, \"meta\": {\"a\": 1}, \"meta\": {\"b\": 2}, "
            "\"clients\": {\"emebala-listner\": {\"model_id\": \"first\"}, "
            "\"emebala-listner\": {\"model_id\": \"second\"}, \"emebala-chat\": "
            "{\"sampling\": {\"temperature\": 0.5}}}}";
        TEST_CHECK(WriteFileAtomic(path, seed), "foreign-duplicate fixture staged");
        const SyncResult r = SyncChatSampling(path, kVals);
        TEST_CHECK(r.status == SyncStatus::Ok, "foreign duplicates merge normally");
        const std::string after = ReadBytes(path);
        TEST_CHECK(CountNeedle(after, "\"emebala-listner\"") == 2,
                   "both foreign duplicate sections preserved (no silent collapse)");
        TEST_CHECK(CountNeedle(after, "\"meta\"") == 2, "duplicated unknown root key preserved");
        TEST_CHECK(after.find("first") != std::string::npos &&
                       after.find("second") != std::string::npos,
                   "duplicate-section values both survive");
        std::filesystem::remove_all(dir);
    }

    // ---- 7. R1-06/R1-15: value-equality no-op (bytes, mtime, formatting) ------
    {
        const auto dir = FreshStageDir(L"noop");
        const auto path = dir / L"engine_client_policy.json";
        // Installer-style pretty formatting WITH a JSON comment (the frozen
        // scanner is comment-aware) and a spelling variant that parses to the
        // SAME effective values as kVals (0.300000011920929 -> 0.3f): equality
        // is judged the way the engine RESOLVES, not byte-wise.
        const std::string pretty =
            "{\n"
            "  // seeded by setup.iss REQ-CP T7 - keep this shape\n"
            "  \"schema_version\": 1,\n"
            "  \"clients\": {\n"
            "    \"emebala-chat\": {\n"
            "      \"model_id\": \"hand-pinned\",\n"
            "      \"sampling\": {\n"
            "        \"top_p\": 0.9,\n"
            "        \"temperature\": 0.300000011920929,\n"
            "        \"min_p\": 0.05,\n"
            "        \"top_k\": 40,\n"
            "        \"rep_pen\": 1.15\n"
            "      }\n"
            "    }\n"
            "  }\n"
            "}\n";
        TEST_CHECK(WriteFileAtomic(path, pretty), "no-op fixture staged");

        ::Sleep(120); // keep the mtime comparison unambiguous on coarse clocks
        const auto mtime_before = Mtime(path);
        const SyncResult r = SyncChatSampling(path, kVals);
        TEST_CHECK(r.status == SyncStatus::Ok,
                   "no-op reports Ok (the call sites' failure arms need no change)");
        TEST_CHECK(r.unchanged,
                   "no-op sets the unchanged flag (redundant startup rewrite suppressed, R1-06)");
        TEST_CHECK(ReadBytes(path) == pretty,
                   "no-op wrote ZERO bytes (formatting + comment kept, R1-15)");
        TEST_CHECK(Mtime(path) == mtime_before, "no-op left the mtime untouched");

        // A changed managed value MUST rewrite (explicit UI writes stay
        // authoritative — the recorded waiver to 'absent-only seed').
        const SamplingSyncInput kNext{0.3f, 0.9f, 41, 1.15f};
        const SyncResult r2 = SyncChatSampling(path, kNext);
        TEST_CHECK(r2.status == SyncStatus::Ok && !r2.unchanged,
                   "a differing value rewrites (no-op never masks a real change)");
        const std::string after = ReadBytes(path);
        TEST_CHECK(after.find("\"top_k\": 41") != std::string::npos, "changed value stored");
        TEST_CHECK(after.find("hand-pinned") != std::string::npos,
                   "chat model_id survived the rewrite");
        TEST_CHECK(after.find("min_p") != std::string::npos,
                   "unknown sampling key survived the rewrite");
        // R1-21 pinned as BEHAVIOR matching the corrected header text: managed
        // keys emit canonical-first, unknown sampling keys follow them.
        const std::size_t at_temp = after.find("\"temperature\"");
        const std::size_t at_minp = after.find("min_p");
        TEST_CHECK(at_temp != std::string::npos && at_minp != std::string::npos &&
                       at_temp < at_minp,
                   "R1-21: managed keys lead, unknown sampling keys follow (matches the header)");

        // A MISSING managed key is not equal: rewrite adds it.
        const auto p2 = dir / L"partial.json";
        TEST_CHECK(WriteFileAtomic(p2,
                                   "{\"schema_version\": 1, \"clients\": "
                                   "{\"emebala-chat\": {\"sampling\": {\"temperature\": 0.3, "
                                   "\"top_p\": 0.9, \"top_k\": 40}}}}"),
                   "partial fixture staged");
        const SyncResult r3 = SyncChatSampling(p2, kVals);
        TEST_CHECK(r3.status == SyncStatus::Ok && !r3.unchanged,
                   "partial sampling (rep_pen missing) rewrites instead of no-op");
        TEST_CHECK(ReadBytes(p2).find("rep_pen") != std::string::npos, "missing key added");

        // Idempotence on the canonical document: the second equal sync is a
        // byte-exact no-op.
        const std::string canon_before = ReadBytes(path);
        const SyncResult r4 = SyncChatSampling(path, kNext);
        TEST_CHECK(r4.unchanged && ReadBytes(path) == canon_before,
                   "repeat sync with the stored value is a byte-exact no-op");

        // An UNKNOWN sampling key whose spelling differs but value is equal
        // never blocks the no-op (managed keys decide equality; unknown keys are
        // left byte-untouched by the skip).
        const auto p3 = dir / L"unknown_equal.json";
        TEST_CHECK(WriteFileAtomic(p3,
                                   "{\"schema_version\": 1, \"clients\": "
                                   "{\"emebala-chat\": {\"sampling\": {\"temperature\": 0.3, "
                                   "\"top_p\": 0.9, \"top_k\": 40, \"rep_pen\": 1.15, "
                                   "\"min_p\": 0.050000}}}}"),
                   "unknown-key fixture staged");
        TEST_CHECK(SyncChatSampling(p3, kVals).unchanged,
                   "unknown-key formatting survives the equality no-op");
        TEST_CHECK(!HasTmpLeftover(dir), "no-op cases left no temp residue");
        std::filesystem::remove_all(dir);
    }

    // ---- 8. R1-16: LocalAppData root resolution fails closed -----------------
    // 270101 W1R-DRIFT08: SyncChatSamplingToDefaultStore resolves its root
    // through SHGetKnownFolderPath(FOLDERID_LocalAppData) first, with the
    // LOCALAPPDATA environment variable only as the fallback when the
    // known-folder call fails — an env redirect no longer moves the store. The
    // fail-closed matrix is therefore driven through the module's test-only
    // root override seam (SetLocalAppDataRootOverrideForTest), which feeds the
    // SAME `usable` check production resolution uses.
    {
        struct RootOverrideReset {
            ~RootOverrideReset() { SetLocalAppDataRootOverrideForTest(std::nullopt); }
        } reset;

        std::filesystem::path literal_plant;
        {
            std::error_code ec;
            literal_plant = std::filesystem::current_path(ec) / L"%LOCALAPPDATA%";
            if (!ec) std::filesystem::remove_all(literal_plant);
        }

        auto expect_fail_closed = [&literal_plant](const wchar_t* root, const char* label) {
            SetLocalAppDataRootOverrideForTest(std::optional<std::wstring>(std::wstring(root)));
            const SamplingSyncInput in{0.3f, 0.9f, 40, 1.15f};
            const SyncResult r = SyncChatSamplingToDefaultStore(in);
            TEST_CHECK(r.status == SyncStatus::IoError, label);
            // The rejected value may be echoed for diagnosis, but it is NEVER
            // an absolute store path (nothing usable was resolved) and nothing
            // is written anywhere.
            TEST_CHECK(!r.path.is_absolute(),
                       "fail-closed default-store sync reports no usable absolute store");
            std::error_code ec;
            if (!literal_plant.empty()) {
                TEST_CHECK(!std::filesystem::exists(literal_plant, ec),
                           "no literal \"%LOCALAPPDATA%\" tree planted under the CWD");
            }
        };

        expect_fail_closed(L"", "empty LocalAppData root -> IoError (R1-16 fail closed)");

        expect_fail_closed(L"   ", "whitespace-only LocalAppData root -> IoError");

        expect_fail_closed(L"relative\\store",
                           "relative LocalAppData root -> IoError (never rooted under the CWD)");

        expect_fail_closed(L"%LOCALAPPDATA%",
                           "literal-expansion trap root -> IoError");

        // Positive arm: a valid override ROOT resolves the family path and the
        // sync works under it (proves the gate did not break resolution).
        const auto dir = FreshStageDir(L"store");
        const std::string la = WideToNarrow(dir.native());
        if (la.find('?') == std::string::npos) {
            SetLocalAppDataRootOverrideForTest(std::optional<std::wstring>(dir.native()));
            const SamplingSyncInput in{0.3f, 0.9f, 40, 1.15f};
            const SyncResult r = SyncChatSamplingToDefaultStore(in);
            TEST_CHECK(r.status == SyncStatus::Created,
                       "valid LocalAppData root creates the Common-store document");
            const auto expected = dir / L"Emebala" / L"Common" / L"engine_client_policy.json";
            TEST_CHECK(r.path == expected,
                       "default-store path is <LocalAppData>\\Emebala\\Common\\...");
            TEST_CHECK(std::filesystem::exists(expected),
                       "store document written under the override");
            // A repeat call with equal values is the startup no-op (R1-06).
            const SyncResult r2 = SyncChatSamplingToDefaultStore(in);
            TEST_CHECK(r2.status == SyncStatus::Ok && r2.unchanged,
                       "second startup-style sync with identical values is a no-op");
        } else {
            TEST_CHECK(true, "positive default-store arm skipped (non-ASCII temp root)");
        }
        std::filesystem::remove_all(dir);
        if (!literal_plant.empty()) std::filesystem::remove_all(literal_plant);
    }

    // ---- 9. R1-18: temp-file hygiene ------------------------------------------
    {
        const auto dir = FreshStageDir(L"tmp_hygiene");
        const auto path = dir / L"engine_client_policy.json";
        TEST_CHECK(SyncChatSampling(path, kVals).status == SyncStatus::Created,
                   "hygiene fixture created");
        TEST_CHECK(!HasTmpLeftover(dir), "success path leaves no temp");

        // (a) Legacy predictable-name plant (.tmp.<pid>.0 was the first name the
        // pre-fix code used): the writer must never reuse it — the plant stays
        // byte-untouched while the sync proceeds normally.
        const std::wstring plant = path.native() + L".tmp." +
                                   std::to_wstring(::GetCurrentProcessId()) + L".0";
        {
            std::ofstream pf(plant, std::ios::binary);
            pf << "PLANTED";
        }
        const SamplingSyncInput kNext2{0.4f, 0.9f, 40, 1.15f};
        TEST_CHECK(SyncChatSampling(path, kNext2).status == SyncStatus::Ok,
                   "sync proceeds with a legacy-name plant present");
        TEST_CHECK(ReadBytes(plant) == "PLANTED",
                   "unpredictable temp name: the planted legacy name was never opened");
        std::filesystem::remove(plant);

        // (b) Locked target (no sharing) on the DIRECT atomic seam: the
        // temp is created, the move retries and fails, and the temp is DELETED
        // (pre-fix leaked one orphan per attempt, security review F-3).
        {
            const auto locked = dir / L"locked.json";
            TEST_CHECK(WriteFileAtomic(locked, "original"), "lock fixture created");
            const std::string before = ReadBytes(locked); // read BEFORE the exclusive open
            HANDLE h = ::CreateFileW(locked.c_str(), GENERIC_READ | GENERIC_WRITE,
                                     0 /* no sharing */, nullptr, OPEN_EXISTING,
                                     FILE_ATTRIBUTE_NORMAL, nullptr);
            TEST_CHECK(h != INVALID_HANDLE_VALUE, "lock fixture opened with no sharing");
            const bool ok = WriteFileAtomic(locked, "replacement");
            ::CloseHandle(h);
            TEST_CHECK(!ok, "locked target -> WriteFileAtomic fails");
            TEST_CHECK(ReadBytes(locked) == before,
                       "locked-target failure never truncated the target");
            TEST_CHECK(!HasTmpLeftover(dir),
                       "locked-target failure removed its temp file (no orphans, F-3)");
        }

        // (c) Whole-sync path against a locked document: fail closed, target
        // bytes intact, no residue. (With an exclusive handle open the READ
        // already fails — IoError before any temp exists; same verdict, the
        // user's bytes are the contract.)
        {
            const std::string before = ReadBytes(path); // read BEFORE the exclusive open
            HANDLE h = ::CreateFileW(path.c_str(), GENERIC_READ | GENERIC_WRITE,
                                     0 /* no sharing */, nullptr, OPEN_EXISTING,
                                     FILE_ATTRIBUTE_NORMAL, nullptr);
            const SyncResult r = SyncChatSampling(path, kVals);
            ::CloseHandle(h);
            TEST_CHECK(r.status == SyncStatus::IoError, "locked document -> sync IoError");
            TEST_CHECK(ReadBytes(path) == before, "locked-document sync left bytes untouched");
            TEST_CHECK(!HasTmpLeftover(dir), "locked-document sync left no temp");
        }

        // (d) Un-creatable parent (directory under an existing FILE): false and
        // nothing left behind.
        {
            const auto doomed = path / L"nested.json";
            TEST_CHECK(!WriteFileAtomic(doomed, "x"), "write under a file-parent fails");
            TEST_CHECK(!HasTmpLeftover(dir), "failed directory-create left no temp");
        }

        // (e) Direct atomic seam: rapid successive writes (nonce/counter names
        // never collide with each other) leave zero residue.
        {
            const auto rapid = dir / L"rapid.json";
            bool all_ok = true;
            for (int i = 0; i < 50; ++i) {
                all_ok = WriteFileAtomic(rapid, "v" + std::to_string(i)) && all_ok;
            }
            TEST_CHECK(all_ok, "rapid successive atomic writes all succeed");
            TEST_CHECK(ReadBytes(rapid) == "v49", "rapid writes keep the final content");
            TEST_CHECK(!HasTmpLeftover(dir), "rapid writes left no temp residue");
        }

        // (f) Reparse guard behavior kept for a plain chain (the R1-18 residual
        // window is documented in the header, not silently closed).
        TEST_CHECK(!PathChainHasReparsePoint(path), "plain chain still reports no reparse point");
        std::filesystem::remove_all(dir);
    }

    // ---- 10. Regression floor: plain merge still lands (gate never corrupts) --
    {
        const auto dir = FreshStageDir(L"floor");
        const auto path = dir / L"engine_client_policy.json";
        const std::string seed =
            "{\"schema_version\": 1, \"clients\": {\"emebala-reader\": {\"profile_name\": "
            "\"rp\"}, \"emebala-chat\": {\"sampling\": {\"temperature\": 1.4, \"min_p\": 0.05, "
            "\"top_k\": 999}}}}";
        TEST_CHECK(WriteFileAtomic(path, seed), "floor fixture staged");
        const SyncResult r = SyncChatSampling(path, kVals);
        TEST_CHECK(r.status == SyncStatus::Ok && !r.unchanged, "floor merge wrote normally");
        const std::string after = ReadBytes(path);
        TEST_CHECK(after.find("\"rp\"") != std::string::npos, "sibling section survived");
        TEST_CHECK(after.find("min_p") != std::string::npos, "unknown sampling key survived");
        TEST_CHECK(after.find("\"top_k\": 40") != std::string::npos, "managed values updated");
        std::filesystem::remove_all(dir);
    }
}
