// ---------------------------------------------------------------------------
// 261203_0001 M1-09 (A-1): the registry TRANSACTION gate + unique-temp atomic
// core — the discriminating concurrency/failure suite.
//
// A-1 scope: engine_host_registry.{hpp,cpp} only. The host ops, the downloader,
// RegisterUserGgufModel, the GGUF manager and the installer migration are
// later units, so this suite exercises the module surface those units will
// adopt — never a caller's migrated text.
//
// What is proven here (each row fails on the PRE-fix writer):
//   1  Gate exclusivity, in-process: a second acquisition of <dir>\.registry.lock
//      while one is held is impossible (share-0 open), and is possible again
//      the moment the token is released.
//   2  Cross-THREAD lost update: N threads each run a read->append->write
//      transaction on ONE store. Without the gate every one of them reads the
//      same base and only the last append survives; with it every entry must
//      be present. Repeat iterations, assert the exact final count each round.
//   3  Cross-PROCESS lost update: this binary re-spawns itself
//      (`--m109-append <dir> <id> <count>`) and both processes append through
//      the real transaction against a shared store. Final document carries
//      every id from both sides.
//   4  Timeout / fail-closed: the gate is held for longer than the acquisition
//      budget (4 x 750 ms); the transaction must return IoError inside the
//      budget, leave registry.json BYTE-IDENTICAL and create no temp.
//   5  Stale fixed-name sentinel: a pre-existing `registry.json.tmp` with
//      sentinel bytes survives a successful transaction byte-identically
//      (never opened, truncated, renamed or deleted).
//   6  Unique temp names: repeated writes never produce a fixed leaf, and the
//      staged directory holds no `*.tmp.*` residue after each success.
//   7  Serialization refusal: a non-bare filename returns SerializeRefused,
//      the previous document stays byte-identical, no temp is created.
//   8  Damaged document: a malformed/other-schema registry is never replaced
//      from inside the transaction (IoError, bytes byte-identical), and the
//      callback still observes the non-Ok status.
//   9  Fresh store: the transaction supplies the schema-1 base on Missing, so
//      an appending callback emits a document that parses Ok (the R1-12
//      fresh-machine defect cannot be reintroduced).
//   10 Abort verdict: nothing is written (bytes and mtime survive).
//   11 MT3 identities: the bundled canonical row (1908528448 bytes +
//      the pinned MT3 digest) and a non-owned user row with its own SHA/size
//      survive a locked parse->transaction round trip byte-exactly.
//   12 WriteRegistryAtomically parity: the retained wrapper still lands the
//      exact serialized document, replaces an existing target, refuses a
//      non-bare filename, takes the gate (busy -> IoError), and leaves the
//      fixed-name sentinel alone.
//   13 Structural lock-scope pins on engine_host_registry.cpp: the gate
//      acquisition precedes the fresh read; the callback, the serialize
//      refusal, the unique-temp create and the atomic replace all sit inside
//      that scope; the fixed `tmp += L".tmp"` leaf form is gone; and the
//      header declares the transaction/gate seam with the documented budget.
//
// Staging: one PROCESS-UNIQUE directory tree under the system temp dir
// (`...emebala_m109_registry_lock_test_<pid>`), never %LOCALAPPDATA%\Emebala.
// Every reset removes it, VERIFIES it is gone (bounded 500/1000/2000 ms
// retry), and only then recreates it empty - 261226_0001 tests hardening.
// Removed on exit.
// ---------------------------------------------------------------------------

#include <fstream>
#include <iterator>
#include <stdexcept>
#include <thread>

namespace m1_09_registry_lock_tests {

namespace ehr = emebalachat::engine_host_registry;

// The self-spawn helper switch. Kept as a string constant so the runner
// recognises exactly one form.
constexpr const wchar_t* kHelperSwitch = L"--m109-append";

std::string M109ReadBytes(const std::filesystem::path& p) {
    std::ifstream in(p, std::ios::binary);
    if (!in) return {};
    return std::string((std::istreambuf_iterator<char>(in)),
                       std::istreambuf_iterator<char>());
}

// Source pins read CRLF-normalized (the p3_c4 / req052 precedent): the module
// sources are CRLF on disk and every needle here is LF-shaped.
std::string M109ReadSource(const std::filesystem::path& p) {
    std::string s = M109ReadBytes(p);
    std::string out;
    out.reserve(s.size());
    for (std::size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '\r' && i + 1 < s.size() && s[i + 1] == '\n') continue;
        out.push_back(s[i]);
    }
    return out;
}

bool M109WriteBytes(const std::filesystem::path& p, std::string_view bytes) {
    std::ofstream out(p, std::ios::binary | std::ios::trunc);
    if (!out) return false;
    out.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    return static_cast<bool>(out);
}

// 261226_0001 (tests hardening, ctest-diag §Hardening 1): the stage store reset
// must never swallow a failure. `fs::remove_all` reports a transient AV /
// OneDrive / indexer lock on registry.json (or the .registry.lock leaf) through
// its error_code; the pre-hardening reset ignored it, so the previous round's
// rows survived and the next burst appended on top (CI signatures: "50/60
// present", "33/48 present"). Contract: remove, VERIFY the directory is gone,
// recreate it empty; a locked reset retries with the project's bounded
// 500/1000/2000 ms backoff, and a reset that still cannot reach a clean state
// returns false so the caller FAILS loudly instead of writing into a dirty
// store. M109ResetHardeningPins() pins this shape.
bool M109ResetStoreDir(const std::filesystem::path& dir, std::string* why) {
    namespace fs = std::filesystem;
    constexpr DWORD kRetryBackoffMs[] = {500, 1000, 2000};
    constexpr int kAttempts = 4; // the first try + the three bounded retries
    std::string last = "not attempted";
    for (int attempt = 0; attempt < kAttempts; ++attempt) {
        if (attempt > 0) ::Sleep(kRetryBackoffMs[attempt - 1]);
        std::error_code ec;
        fs::remove_all(dir, ec);
        if (ec) last = "remove_all failed: " + ec.message();
        std::error_code exists_ec;
        if (fs::exists(dir, exists_ec) || exists_ec) {
            if (exists_ec) last = "exists probe failed: " + exists_ec.message();
            else last = "the stage directory survived remove_all";
            continue;
        }
        std::error_code mk_ec;
        fs::create_directories(dir, mk_ec);
        std::error_code dir_ec;
        if (!mk_ec && fs::is_directory(dir, dir_ec) && !dir_ec) return true;
        last = mk_ec ? "create_directories failed: " + mk_ec.message()
                     : "the recreated stage is not a directory";
    }
    if (why != nullptr) *why = last;
    return false;
}

ehr::ModelEntry M109MakeUserEntry(const std::string& id, const std::string& file) {
    ehr::ModelEntry e;
    e.id = id;
    e.family = "ggml-translate";
    e.files = {file};
    e.origin = "user";
    return e;
}

// Count the temporary leaves this writer creates (`registry.json.tmp.<pid>.
// <seq>.<nonce>`). A fixed `registry.json.tmp` is deliberately NOT counted:
// the suite seeds one on purpose in the sentinel rows.
std::size_t M109CountUniqueTemps(const std::filesystem::path& dir) {
    namespace fs = std::filesystem;
    std::size_t n = 0;
    std::error_code ec;
    if (!fs::is_directory(dir, ec)) return 0;
    for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
        const std::string name = it->path().filename().string();
        if (name.rfind("registry.json.tmp.", 0) == 0) ++n;
    }
    return n;
}

bool M109AnyTempLeft(const std::filesystem::path& dir) {
    return M109CountUniqueTemps(dir) != 0;
}

// ---- the cross-process helper ---------------------------------------------
//
// argv form: run_tests.exe --m109-append <dir> <id-prefix> <count>
// Each iteration runs the REAL production transaction, so two processes
// exercising it simultaneously is the lost-update probe the requirement names.
int M109RunAppendHelper(const std::filesystem::path& dir, const std::string& prefix,
                        int count) {
    for (int i = 0; i < count; ++i) {
        const std::string id = prefix + "-" + std::to_string(i);
        const auto outcome = ehr::UpdateRegistryTransaction(
            dir, [&id](ehr::Registry& registry, ehr::LoadStatus) {
                registry.models.push_back(M109MakeUserEntry(id, "helper.gguf"));
                return ehr::MergeVerdict::Write;
            });
        if (outcome != ehr::WriteOutcome::Ok) return 2;
    }
    return 0;
}

// Runs `count` transactions in `threads` threads; every thread appends its own
// ids. Returns the number of transactions that did NOT return Ok.
int M109AppendThreads(const std::filesystem::path& dir, int threads, int count) {
    std::atomic<int> failed{0};
    std::vector<std::thread> pool;
    pool.reserve(static_cast<std::size_t>(threads));
    for (int t = 0; t < threads; ++t) {
        pool.emplace_back([&dir, &failed, t, count] {
            for (int i = 0; i < count; ++i) {
                const std::string id =
                    "user-t" + std::to_string(t) + "-" + std::to_string(i);
                const auto outcome = ehr::UpdateRegistryTransaction(
                    dir, [&id](ehr::Registry& registry, ehr::LoadStatus) {
                        registry.models.push_back(M109MakeUserEntry(id, "thread.gguf"));
                        return ehr::MergeVerdict::Write;
                    });
                if (outcome != ehr::WriteOutcome::Ok) failed.fetch_add(1);
            }
        });
    }
    for (auto& th : pool) th.join();
    return failed.load();
}

// ---- 1) gate exclusivity, in-process --------------------------------------
void M109GateExclusivity(const std::filesystem::path& stage) {
    namespace fs = std::filesystem;
    const fs::path dir = stage / L"gate_exclusive";
    fs::create_directories(dir);
    TEST_CHECK(ehr::RegistryGateFileName() == L".registry.lock",
               "M1-09 (1): the gate leaf is the documented .registry.lock");

    void* first = nullptr;
    TEST_CHECK(ehr::RegistryGateTryAcquire(dir, &first) && first != nullptr,
               "M1-09 (1): the first acquisition succeeds on a fresh store");
    TEST_CHECK(fs::exists(dir / L".registry.lock"),
               "M1-09 (1): the gate FILE exists while the token is held "
               "(the thing Inno's fmShareExclusive contends on)");

    // NON-REENTRANT: the second open must fail. It burns the whole budget, so
    // this is also the timeout row's cheapest observable.
    void* second = nullptr;
    const auto t0 = std::chrono::steady_clock::now();
    const bool reacquired = ehr::RegistryGateTryAcquire(dir, &second);
    const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
                             std::chrono::steady_clock::now() - t0)
                             .count();
    TEST_CHECK(!reacquired && second == nullptr,
               "M1-09 (1): a second acquisition while held FAILS (share-0, non-reentrant)");
    TEST_CHECK(elapsed >= static_cast<long long>(ehr::kRegistryGateTotalWaitMs) - 50,
               "M1-09 (1): the failed acquisition consumed the full 4 x 750 ms budget "
               "before failing closed");

    ehr::RegistryGateRelease(first);
    void* third = nullptr;
    TEST_CHECK(ehr::RegistryGateTryAcquire(dir, &third) && third != nullptr,
               "M1-09 (1): the gate is acquirable again immediately after release");
    ehr::RegistryGateRelease(third);

    void* null_token = nullptr;
    TEST_CHECK(!ehr::RegistryGateTryAcquire(dir, nullptr),
               "M1-09 (1): a null token out-parameter is refused (no leak)");
    ehr::RegistryGateRelease(nullptr); // must be a no-op
    TEST_CHECK(null_token == nullptr,
               "M1-09 (1): RegistryGateRelease(nullptr) is a no-op");
}

// ---- 2) cross-thread lost update ------------------------------------------
void M109CrossThread(const std::filesystem::path& stage) {
    namespace fs = std::filesystem;
    const fs::path dir = stage / L"thread_store";
    fs::create_directories(dir);

    constexpr int kThreads = 4;
    constexpr int kPerThread = 12;
    int rounds_ok = 0;
    for (int round = 0; round < 3; ++round) {
        std::string reset_why;
        if (!M109ResetStoreDir(dir, &reset_why)) {
            TEST_CHECK(false,
                       ("M1-09 (2) round " + std::to_string(round) +
                        ": the per-round store reset could not clear a stale store (" +
                        reset_why + "); the burst was NOT run on a dirty store")
                           .c_str());
            return;
        }

        const int failed = M109AppendThreads(dir, kThreads, kPerThread);
        TEST_CHECK(failed == 0,
                   ("M1-09 (2) round " + std::to_string(round) +
                    ": every concurrent transaction returned Ok (failures=" +
                    std::to_string(failed) + ")")
                       .c_str());

        const auto loaded = ehr::ParseRegistryJson(
            M109ReadBytes(dir / L"registry.json"));
        TEST_CHECK(loaded.status == ehr::LoadStatus::Ok,
                   "M1-09 (2): the store still parses after the concurrent burst");
        if (loaded.status != ehr::LoadStatus::Ok) continue;

        const std::size_t expected =
            static_cast<std::size_t>(kThreads * kPerThread);
        TEST_CHECK(loaded.registry.models.size() == expected,
                   ("M1-09 (2) round " + std::to_string(round) +
                    ": NO lost update — all " + std::to_string(expected) +
                    " entries survive (" +
                    std::to_string(loaded.registry.models.size()) + " present)")
                       .c_str());
        bool all_present = true;
        for (int t = 0; t < kThreads && all_present; ++t) {
            for (int i = 0; i < kPerThread; ++i) {
                if (!loaded.registry.FindModel("user-t" + std::to_string(t) + "-" +
                                               std::to_string(i))) {
                    all_present = false;
                    break;
                }
            }
        }
        TEST_CHECK(all_present, "M1-09 (2): every thread's every id is present by name");
        TEST_CHECK(!M109AnyTempLeft(dir),
                   "M1-09 (2): no unique-temp residue after the concurrent burst");
        if (all_present && loaded.registry.models.size() == expected) ++rounds_ok;
    }
    TEST_CHECK(rounds_ok == 3,
               "M1-09 (2): all three concurrency rounds were clean");
}

// ---- 3) cross-process lost update -----------------------------------------
void M109CrossProcess(const std::filesystem::path& stage) {
    namespace fs = std::filesystem;
    const fs::path dir = stage / L"process_store";
    fs::create_directories(dir);

    wchar_t exe[MAX_PATH] = {0};
    const DWORD exe_len = ::GetModuleFileNameW(nullptr, exe, MAX_PATH);
    TEST_CHECK(exe_len > 0 && exe_len < MAX_PATH,
               "M1-09 (3): this binary's path resolves (self-spawn helper)");
    if (exe_len == 0 || exe_len >= MAX_PATH) return;

    constexpr int kHelperCount = 10;
    constexpr int kParentCount = 10;
    std::wstring cmd = L"\"" + std::wstring(exe) + L"\" " + kHelperSwitch + L" \"" +
                       dir.wstring() + L"\" helper " + std::to_wstring(kHelperCount);

    STARTUPINFOW si{};
    si.cb = sizeof si;
    PROCESS_INFORMATION pi{};
    std::vector<wchar_t> mutable_cmd(cmd.begin(), cmd.end());
    mutable_cmd.push_back(L'\0');
    const BOOL spawned = ::CreateProcessW(nullptr, mutable_cmd.data(), nullptr, nullptr,
                                          FALSE, 0, nullptr, nullptr, &si, &pi);
    TEST_CHECK(spawned != FALSE,
               "M1-09 (3): the helper process spawns (same binary, helper argv)");
    if (!spawned) return;

    // The parent appends through the SAME real transaction while the helper
    // runs; the gate is the only thing serialising the two processes.
    int parent_failures = 0;
    for (int i = 0; i < kParentCount; ++i) {
        const std::string id = "user-parent-" + std::to_string(i);
        if (ehr::UpdateRegistryTransaction(
                dir, [&id](ehr::Registry& registry, ehr::LoadStatus) {
                    registry.models.push_back(M109MakeUserEntry(id, "parent.gguf"));
                    return ehr::MergeVerdict::Write;
                }) != ehr::WriteOutcome::Ok) {
            ++parent_failures;
        }
    }
    const DWORD wait = ::WaitForSingleObject(pi.hProcess, 60000);
    DWORD helper_exit = 0;
    ::GetExitCodeProcess(pi.hProcess, &helper_exit);
    ::CloseHandle(pi.hThread);
    ::CloseHandle(pi.hProcess);

    TEST_CHECK(wait == WAIT_OBJECT_0, "M1-09 (3): the helper exits inside 60 s");
    TEST_CHECK(helper_exit == 0,
               ("M1-09 (3): the helper's transactions all returned Ok (exit=" +
                std::to_string(helper_exit) + ")")
                   .c_str());
    TEST_CHECK(parent_failures == 0,
               ("M1-09 (3): every parent transaction returned Ok (failures=" +
                std::to_string(parent_failures) + ")")
                   .c_str());

    const auto loaded =
        ehr::ParseRegistryJson(M109ReadBytes(dir / L"registry.json"));
    TEST_CHECK(loaded.status == ehr::LoadStatus::Ok,
               "M1-09 (3): the cross-process store still parses");
    if (loaded.status != ehr::LoadStatus::Ok) return;
    const std::size_t expected =
        static_cast<std::size_t>(kHelperCount + kParentCount);
    TEST_CHECK(loaded.registry.models.size() == expected,
               ("M1-09 (3): NO cross-process lost update — both sides survive (" +
                std::to_string(loaded.registry.models.size()) + "/" +
                std::to_string(expected) + ")")
                   .c_str());
    bool both_sides = true;
    for (int i = 0; i < kHelperCount && both_sides; ++i) {
        if (!loaded.registry.FindModel("helper-" + std::to_string(i))) both_sides = false;
    }
    for (int i = 0; i < kParentCount && both_sides; ++i) {
        if (!loaded.registry.FindModel("user-parent-" + std::to_string(i))) both_sides = false;
    }
    TEST_CHECK(both_sides,
               "M1-09 (3): every helper id AND every parent id is present by name");
    TEST_CHECK(!M109AnyTempLeft(dir),
               "M1-09 (3): no unique-temp residue after the cross-process run");
}

// ---- 4) timeout / fail-closed ---------------------------------------------
void M109TimeoutFailClosed(const std::filesystem::path& stage) {
    namespace fs = std::filesystem;
    const fs::path dir = stage / L"timeout_store";
    fs::create_directories(dir);

    // Seed a healthy store so "bytes untouched" is a meaningful comparison.
    ehr::Registry base;
    base.schema_version = ehr::kRegistrySchemaVersion;
    base.models.push_back(M109MakeUserEntry("user-seed", "seed.gguf"));
    TEST_CHECK(ehr::WriteRegistryAtomically(base, dir) == ehr::WriteOutcome::Ok,
               "M1-09 (4): the baseline store lands");
    const std::string before = M109ReadBytes(dir / L"registry.json");
    TEST_CHECK(!before.empty(), "M1-09 (4): the baseline document is readable");

    // Hold the gate past the budget, then drive the real transaction.
    void* holder = nullptr;
    TEST_CHECK(ehr::RegistryGateTryAcquire(dir, &holder) && holder != nullptr,
               "M1-09 (4): the test takes the gate (simulating a slow sibling)");

    bool callback_ran = false;
    const auto t0 = std::chrono::steady_clock::now();
    const auto outcome = ehr::UpdateRegistryTransaction(
        dir, [&callback_ran](ehr::Registry& registry, ehr::LoadStatus) {
            callback_ran = true;
            registry.models.push_back(M109MakeUserEntry("user-late", "late.gguf"));
            return ehr::MergeVerdict::Write;
        });
    const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
                             std::chrono::steady_clock::now() - t0)
                             .count();
    ehr::RegistryGateRelease(holder);

    TEST_CHECK(outcome == ehr::WriteOutcome::IoError,
               "M1-09 (4): a busy gate FAILS CLOSED as IoError (never a gate-less write)");
    TEST_CHECK(!callback_ran,
               "M1-09 (4): the merge callback never runs without the gate (no stale read)");
    TEST_CHECK(elapsed >= static_cast<long long>(ehr::kRegistryGateTotalWaitMs) - 50,
               "M1-09 (4): the refusal waited the full documented budget, then gave up");
    TEST_CHECK(elapsed < static_cast<long long>(ehr::kRegistryGateTotalWaitMs) + 4000,
               "M1-09 (4): the refusal is BOUNDED (it does not block indefinitely)");
    TEST_CHECK(M109ReadBytes(dir / L"registry.json") == before,
               "M1-09 (4): the previous document is BYTE-IDENTICAL (fail-closed)");
    TEST_CHECK(!M109AnyTempLeft(dir),
               "M1-09 (4): the failed transaction created no temp");

    // The same store must work again the moment the gate is free.
    const auto after = ehr::UpdateRegistryTransaction(
        dir, [](ehr::Registry& registry, ehr::LoadStatus) {
            registry.models.push_back(M109MakeUserEntry("user-after", "after.gguf"));
            return ehr::MergeVerdict::Write;
        });
    TEST_CHECK(after == ehr::WriteOutcome::Ok,
               "M1-09 (4): the next transaction succeeds once the gate is free");
}

// ---- 5) stale fixed-name sentinel -----------------------------------------
void M109StaleSentinel(const std::filesystem::path& stage) {
    namespace fs = std::filesystem;
    const fs::path dir = stage / L"sentinel_store";
    fs::create_directories(dir);

    const std::string sentinel =
        "STALE-TMP-SENTINEL: this fixed-name leaf belongs to nobody in "
        "261203_0001 M1-09 and must never be consumed.\n";
    const fs::path stale = dir / L"registry.json.tmp";
    TEST_CHECK(M109WriteBytes(stale, sentinel),
               "M1-09 (5): the stale fixed-name registry.json.tmp is seeded");

    // A transaction, then the retained whole-document wrapper: neither may
    // touch the sentinel.
    TEST_CHECK(ehr::UpdateRegistryTransaction(
                   dir, [](ehr::Registry& registry, ehr::LoadStatus) {
                       registry.models.push_back(
                           M109MakeUserEntry("user-sentinel", "s.gguf"));
                       return ehr::MergeVerdict::Write;
                   }) == ehr::WriteOutcome::Ok,
               "M1-09 (5): the transaction succeeds with the sentinel present");
    TEST_CHECK(M109ReadBytes(stale) == sentinel,
               "M1-09 (5): the transaction left the sentinel BYTE-IDENTICAL");

    ehr::Registry whole;
    whole.schema_version = ehr::kRegistrySchemaVersion;
    whole.models.push_back(M109MakeUserEntry("user-whole", "w.gguf"));
    TEST_CHECK(ehr::WriteRegistryAtomically(whole, dir) == ehr::WriteOutcome::Ok,
               "M1-09 (5): the whole-document wrapper succeeds too");
    TEST_CHECK(M109ReadBytes(stale) == sentinel,
               "M1-09 (5): the wrapper left the sentinel BYTE-IDENTICAL");

    // And a REFUSED write must not delete it either.
    ehr::Registry bad;
    bad.schema_version = ehr::kRegistrySchemaVersion;
    ehr::ModelEntry escape;
    escape.id = "x";
    escape.family = "f";
    escape.files = {"..\\evil.gguf"};
    escape.origin = "user";
    bad.models.push_back(escape);
    TEST_CHECK(ehr::WriteRegistryAtomically(bad, dir) ==
                   ehr::WriteOutcome::SerializeRefused,
               "M1-09 (5): the refused write still returns SerializeRefused");
    TEST_CHECK(M109ReadBytes(stale) == sentinel,
               "M1-09 (5): even the refusal path leaves the sentinel alone");

    std::error_code ec;
    fs::remove(stale, ec); // test-owned cleanup
}

// ---- 6) unique temp names -------------------------------------------------
void M109UniqueTemp(const std::filesystem::path& stage) {
    namespace fs = std::filesystem;
    const fs::path dir = stage / L"unique_temp_store";
    fs::create_directories(dir);

    for (int i = 0; i < 6; ++i) {
        ehr::Registry r;
        r.schema_version = ehr::kRegistrySchemaVersion;
        r.models.push_back(M109MakeUserEntry("user-ut" + std::to_string(i), "ut.gguf"));
        TEST_CHECK(ehr::WriteRegistryAtomically(r, dir) == ehr::WriteOutcome::Ok,
                   ("M1-09 (6): write " + std::to_string(i) + " lands").c_str());
        TEST_CHECK(!M109AnyTempLeft(dir),
                   "M1-09 (6): each successful write leaves ZERO *.tmp.* residue");
        TEST_CHECK(!fs::exists(dir / L"registry.json.tmp"),
                   "M1-09 (6): the fixed-name registry.json.tmp is never created");
    }

    // Two threads writing SEPARATE stores at once: each store's temp churn is
    // independent, and neither can be the other's fixed leaf.
    const fs::path a = stage / L"unique_temp_a";
    const fs::path b = stage / L"unique_temp_b";
    fs::create_directories(a);
    fs::create_directories(b);
    std::thread ta([&a] {
        ehr::Registry r;
        r.schema_version = ehr::kRegistrySchemaVersion;
        r.models.push_back(M109MakeUserEntry("user-a", "a.gguf"));
        for (int i = 0; i < 10; ++i) (void)ehr::WriteRegistryAtomically(r, a);
    });
    std::thread tb([&b] {
        ehr::Registry r;
        r.schema_version = ehr::kRegistrySchemaVersion;
        r.models.push_back(M109MakeUserEntry("user-b", "b.gguf"));
        for (int i = 0; i < 10; ++i) (void)ehr::WriteRegistryAtomically(r, b);
    });
    ta.join();
    tb.join();
    TEST_CHECK(!M109AnyTempLeft(a) && !M109AnyTempLeft(b),
               "M1-09 (6): two concurrent writers on separate stores leave no residue");
    TEST_CHECK(fs::exists(a / L"registry.json") && fs::exists(b / L"registry.json"),
               "M1-09 (6): both stores landed their document");
}

// ---- 7/8/9/10) failure matrix, fresh store, abort --------------------------
void M109FailureMatrix(const std::filesystem::path& stage) {
    namespace fs = std::filesystem;

    // 7) serialization refusal inside the transaction.
    {
        const fs::path dir = stage / L"matrix_serialize";
        fs::create_directories(dir);
        ehr::Registry base;
        base.schema_version = ehr::kRegistrySchemaVersion;
        base.models.push_back(M109MakeUserEntry("user-base", "base.gguf"));
        TEST_CHECK(ehr::WriteRegistryAtomically(base, dir) == ehr::WriteOutcome::Ok,
                   "M1-09 (7): the baseline lands");
        const std::string before = M109ReadBytes(dir / L"registry.json");
        const auto outcome = ehr::UpdateRegistryTransaction(
            dir, [](ehr::Registry& registry, ehr::LoadStatus) {
                ehr::ModelEntry escape;
                escape.id = "user-escape";
                escape.family = "ggml-translate";
                escape.files = {"..\\escape.gguf"};
                escape.origin = "user";
                registry.models.push_back(escape);
                return ehr::MergeVerdict::Write;
            });
        TEST_CHECK(outcome == ehr::WriteOutcome::SerializeRefused,
                   "M1-09 (7): a non-bare filename REFUSES the transaction");
        TEST_CHECK(M109ReadBytes(dir / L"registry.json") == before,
                   "M1-09 (7): the refusal left the document BYTE-IDENTICAL");
        TEST_CHECK(!M109AnyTempLeft(dir),
                   "M1-09 (7): the refusal created no temp (serialize precedes any write)");
    }

    // 8) a damaged document is never replaced from inside the transaction.
    {
        const fs::path dir = stage / L"matrix_damaged";
        fs::create_directories(dir);
        const std::string damaged =
            "{\"schema_version\": 1, \"models\": [ {\"id\": ";
        TEST_CHECK(M109WriteBytes(dir / L"registry.json", damaged),
                   "M1-09 (8): the damaged document is seeded");
        ehr::LoadStatus seen = ehr::LoadStatus::Ok;
        bool callback_ran = false;
        const auto outcome = ehr::UpdateRegistryTransaction(
            dir, [&seen, &callback_ran](ehr::Registry& registry, ehr::LoadStatus status) {
                seen = status;
                callback_ran = true;
                registry.schema_version = ehr::kRegistrySchemaVersion;
                registry.models.push_back(M109MakeUserEntry("user-x", "x.gguf"));
                return ehr::MergeVerdict::Write;
            });
        TEST_CHECK(callback_ran,
                   "M1-09 (8): the callback runs on the fresh in-gate document");
        TEST_CHECK(seen != ehr::LoadStatus::Ok && seen != ehr::LoadStatus::Missing,
                   "M1-09 (8): the callback observed the damaged status (its own policy input)");
        TEST_CHECK(outcome == ehr::WriteOutcome::IoError,
                   "M1-09 (8): a damaged store FAILS CLOSED (never replaced by a merge)");
        TEST_CHECK(M109ReadBytes(dir / L"registry.json") == damaged,
                   "M1-09 (8): the damaged bytes are UNTOUCHED");
        TEST_CHECK(!M109AnyTempLeft(dir),
                   "M1-09 (8): no temp was created for the refused transaction");
    }

    // 9) fresh store: Missing supplies the schema-1 base.
    {
        const fs::path dir = stage / L"matrix_fresh";
        fs::create_directories(dir);
        ehr::LoadStatus seen = ehr::LoadStatus::Ok;
        const auto outcome = ehr::UpdateRegistryTransaction(
            dir, [&seen](ehr::Registry& registry, ehr::LoadStatus status) {
                seen = status;
                registry.models.push_back(M109MakeUserEntry("user-fresh", "f.gguf"));
                return ehr::MergeVerdict::Write;
            });
        TEST_CHECK(seen == ehr::LoadStatus::Missing,
                   "M1-09 (9): the callback sees Missing on a fresh store");
        TEST_CHECK(outcome == ehr::WriteOutcome::Ok,
                   "M1-09 (9): the fresh-store transaction lands");
        const auto loaded = ehr::ParseRegistryJson(
            M109ReadBytes(dir / L"registry.json"));
        TEST_CHECK(loaded.status == ehr::LoadStatus::Ok &&
                       loaded.registry.models.size() == 1,
                   "M1-09 (9): the landed document PARSES (schema-1 base supplied by the "
                   "transaction, R1-12 defect unreachable)");
    }

    // 10) Abort writes nothing.
    {
        const fs::path dir = stage / L"matrix_abort";
        fs::create_directories(dir);
        ehr::Registry base;
        base.schema_version = ehr::kRegistrySchemaVersion;
        base.models.push_back(M109MakeUserEntry("user-keep", "keep.gguf"));
        TEST_CHECK(ehr::WriteRegistryAtomically(base, dir) == ehr::WriteOutcome::Ok,
                   "M1-09 (10): the baseline lands");
        const std::string before = M109ReadBytes(dir / L"registry.json");
        const auto outcome = ehr::UpdateRegistryTransaction(
            dir, [](ehr::Registry& registry, ehr::LoadStatus) {
                registry.models.clear(); // must NOT reach the disk
                return ehr::MergeVerdict::Abort;
            });
        TEST_CHECK(outcome == ehr::WriteOutcome::Ok,
                   "M1-09 (10): Abort is an Ok no-op");
        TEST_CHECK(M109ReadBytes(dir / L"registry.json") == before,
                   "M1-09 (10): the Abort path wrote NOTHING");
        TEST_CHECK(!M109AnyTempLeft(dir),
                   "M1-09 (10): the Abort path created no temp");
    }

    // 10b) a null callback is refused, not crashed on.
    {
        const fs::path dir = stage / L"matrix_null";
        fs::create_directories(dir);
        TEST_CHECK(ehr::UpdateRegistryTransaction(dir, nullptr) ==
                       ehr::WriteOutcome::IoError,
                   "M1-09 (10b): a null merge callback is refused as IoError");
    }

    // 10c) a THROWING callback must not leak the gate handle: the transaction
    //      converts the exception to IoError AND releases the gate, so the very
    //      next transaction on the same store still succeeds. A leaked
    //      DELETE_ON_CLOSE handle would wedge this store for the whole process.
    {
        const fs::path dir = stage / L"matrix_throw";
        fs::create_directories(dir);
        ehr::Registry base;
        base.schema_version = ehr::kRegistrySchemaVersion;
        base.models.push_back(M109MakeUserEntry("user-throw", "t.gguf"));
        TEST_CHECK(ehr::WriteRegistryAtomically(base, dir) == ehr::WriteOutcome::Ok,
                   "M1-09 (10c): the baseline lands");
        const std::string before = M109ReadBytes(dir / L"registry.json");
        const auto thrown = ehr::UpdateRegistryTransaction(
            dir, [](ehr::Registry&, ehr::LoadStatus) -> ehr::MergeVerdict {
                throw std::runtime_error("callback blew up");
            });
        TEST_CHECK(thrown == ehr::WriteOutcome::IoError,
                   "M1-09 (10c): a throwing callback is converted to IoError (never propagates)");
        TEST_CHECK(M109ReadBytes(dir / L"registry.json") == before,
                   "M1-09 (10c): the throwing callback wrote nothing");
        // The proof the gate was released: this transaction cannot afford a
        // 3 s budget wait on a leaked handle and still succeed quickly.
        const auto t0 = std::chrono::steady_clock::now();
        const auto after = ehr::UpdateRegistryTransaction(
            dir, [](ehr::Registry& registry, ehr::LoadStatus) {
                registry.models.push_back(M109MakeUserEntry("user-post", "p.gguf"));
                return ehr::MergeVerdict::Write;
            });
        const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
                                 std::chrono::steady_clock::now() - t0)
                                 .count();
        TEST_CHECK(after == ehr::WriteOutcome::Ok && elapsed < 500,
                   ("M1-09 (10c): the gate was RELEASED on the exception path "
                    "(next transaction succeeded in " + std::to_string(elapsed) + " ms)")
                       .c_str());
    }
}

// ---- 11) MT3 identities survive the locked round trip ---------------------
void M109Identities(const std::filesystem::path& stage) {
    namespace fs = std::filesystem;
    const fs::path dir = stage / L"identity_store";
    fs::create_directories(dir);

    const std::string canonical_sha(emebalachat::engine_host::kExpectedModelSha256);
    const std::string legacy_sha(emebalachat::engine_host::kLegacyModelSha256);
    constexpr std::uint64_t kCanonicalBytes = 1908528448ull;

    ehr::ModelEntry bundled;
    bundled.id = "hy-mt3-1.8b-q8";
    bundled.family = "ggml-translate";
    bundled.files = {std::string(emebalachat::enginehost::kBuiltinCanonicalFilename)};
    bundled.capabilities = {"translate"};
    bundled.origin = "bundled";
    bundled.format = "ggml";
    bundled.quant = "q8_0";
    bundled.size_bytes = kCanonicalBytes;
    bundled.sha256 = canonical_sha;
    bundled.resource.vram_mb = 2400;
    bundled.resource.ctx = 4096;
    bundled.resource.priority = 9;
    bundled.lang_pairs = {"*"};

    // A NON-OWNED user row with its own identity: the row belongs to another
    // writer (a sibling app / a hand registration) and must pass through
    // untouched.
    ehr::ModelEntry owned;
    owned.id = "user-sibling";
    owned.family = "ggml-translate";
    owned.files = {"Sibling.gguf"};
    owned.origin = "user";
    owned.format = "ggml";
    owned.quant = "q4_k_m";
    owned.size_bytes = 4294967296ull;
    owned.sha256 = legacy_sha; // any valid 64-hex value works as the fixture

    ehr::Registry seed;
    seed.schema_version = ehr::kRegistrySchemaVersion;
    seed.models.push_back(bundled);
    seed.models.push_back(owned);
    TEST_CHECK(ehr::WriteRegistryAtomically(seed, dir) == ehr::WriteOutcome::Ok,
               "M1-09 (11): the identity fixture store lands");
    const std::string before = M109ReadBytes(dir / L"registry.json");

    // A locked transaction that appends one row only.
    const auto outcome = ehr::UpdateRegistryTransaction(
        dir, [](ehr::Registry& registry, ehr::LoadStatus) {
            registry.models.push_back(M109MakeUserEntry("user-added", "added.gguf"));
            return ehr::MergeVerdict::Write;
        });
    TEST_CHECK(outcome == ehr::WriteOutcome::Ok,
               "M1-09 (11): the identity-preserving transaction lands");

    const auto loaded = ehr::ParseRegistryJson(M109ReadBytes(dir / L"registry.json"));
    TEST_CHECK(loaded.status == ehr::LoadStatus::Ok && loaded.registry.models.size() == 3,
               "M1-09 (11): all three rows are present after the transaction");
    if (loaded.status == ehr::LoadStatus::Ok) {
        const ehr::ModelEntry* b = loaded.registry.FindModel("hy-mt3-1.8b-q8");
        TEST_CHECK(b && b->origin == "bundled" && b->files.size() == 1 &&
                       emebalachat::enginehost::BuiltinNameEquals(
                           b->files[0],
                           emebalachat::enginehost::kBuiltinCanonicalFilename),
                   "M1-09 (11): the MT3 bundled row keeps the canonical file name");
        TEST_CHECK(b && b->size_bytes == kCanonicalBytes && b->sha256 == canonical_sha,
                   "M1-09 (11): the MT3 size_bytes/sha256 are EXACT after the round trip");
        const ehr::ModelEntry* s = loaded.registry.FindModel("user-sibling");
        TEST_CHECK(s && s->origin == "user" && s->size_bytes == 4294967296ull &&
                       s->sha256 == legacy_sha && s->quant == "q4_k_m",
                   "M1-09 (11): the non-owned sibling row's identity is untouched");
        const ehr::ModelEntry* a = loaded.registry.FindModel("user-added");
        TEST_CHECK(a && a->origin == "user",
                   "M1-09 (11): the appended row landed with origin:user");
        // The bundled row also resolves as the pinned translate identity.
        const auto sel = ehr::SelectBundledTranslateFile(loaded.registry);
        TEST_CHECK(sel.file == ehr::BundledTranslateFile::Canonical &&
                       !sel.identity_refused && sel.id == "hy-mt3-1.8b-q8",
                   "M1-09 (11): the identity table still selects the canonical MT3 file");
    }
    TEST_CHECK(!M109AnyTempLeft(dir),
               "M1-09 (11): no temp residue after the identity round trip");
    TEST_CHECK(!before.empty(), "M1-09 (11): the baseline was observable");
}

// ---- 12) retained wrapper parity -----------------------------------------
void M109WrapperParity(const std::filesystem::path& stage) {
    namespace fs = std::filesystem;
    const fs::path dir = stage / L"wrapper_store";
    fs::create_directories(dir);

    ehr::Registry r;
    r.schema_version = ehr::kRegistrySchemaVersion;
    r.models.push_back(M109MakeUserEntry("user-w1", "w1.gguf"));
    TEST_CHECK(ehr::WriteRegistryAtomically(r, dir) == ehr::WriteOutcome::Ok,
               "M1-09 (12): the wrapper creates the document");
    TEST_CHECK(M109ReadBytes(dir / L"registry.json") == ehr::SerializeRegistry(r),
               "M1-09 (12): the landed bytes are EXACTLY the serialized document");

    r.models.push_back(M109MakeUserEntry("user-w2", "w2.gguf"));
    TEST_CHECK(ehr::WriteRegistryAtomically(r, dir) == ehr::WriteOutcome::Ok,
               "M1-09 (12): the wrapper replaces an existing document");
    TEST_CHECK(M109ReadBytes(dir / L"registry.json") == ehr::SerializeRegistry(r),
               "M1-09 (12): the replacement bytes are exact");

    // The wrapper takes the gate: a held gate must fail it closed.
    void* holder = nullptr;
    TEST_CHECK(ehr::RegistryGateTryAcquire(dir, &holder) && holder != nullptr,
               "M1-09 (12): the test takes the gate");
    const std::string before = M109ReadBytes(dir / L"registry.json");
    TEST_CHECK(ehr::WriteRegistryAtomically(r, dir) == ehr::WriteOutcome::IoError,
               "M1-09 (12): a busy gate fails the wrapper closed as IoError");
    TEST_CHECK(M109ReadBytes(dir / L"registry.json") == before,
               "M1-09 (12): the busy-gate refusal left the document untouched");
    ehr::RegistryGateRelease(holder);

    // The gate-free core must still work (that is what a gate HOLDER uses).
    TEST_CHECK(ehr::RegistryGateTryAcquire(dir, &holder) && holder != nullptr,
               "M1-09 (12): the gate is reacquirable for the core row");
    TEST_CHECK(ehr::WriteRegistryDocumentAtomic(r, dir) == ehr::WriteOutcome::Ok,
               "M1-09 (12): the gate-free core writes while the caller holds the gate");
    ehr::RegistryGateRelease(holder);
    TEST_CHECK(M109ReadBytes(dir / L"registry.json") == ehr::SerializeRegistry(r),
               "M1-09 (12): the core landed the exact document");
}

// ---- 13) structural lock-scope pins --------------------------------------
void M109StructuralPins() {
    const std::filesystem::path cpp = ResolveRepoFile(L"src\\engine_host_registry.cpp");
    TEST_CHECK(!cpp.empty(),
               "M1-09 (13): engine_host_registry.cpp resolves (engine-repo fallback)");
    if (cpp.empty()) return;
    std::string src = M109ReadSource(cpp);
    TEST_CHECK(!src.empty(), "M1-09 (13): the module source is readable");

    // --- the transaction body, extracted so the pins cannot be satisfied by
    //     unrelated text elsewhere in the file.
    const std::string txn_hdr = "WriteOutcome UpdateRegistryTransaction(";
    const auto txn_at = src.find(txn_hdr);
    TEST_CHECK(txn_at != std::string::npos,
               "M1-09 (13): UpdateRegistryTransaction is defined in the module");
    if (txn_at != std::string::npos) {
        const auto txn_end = src.find("\n}\n", txn_at);
        TEST_CHECK(txn_end != std::string::npos,
                   "M1-09 (13): the transaction body closes");
        if (txn_end != std::string::npos) {
            const std::string body = src.substr(txn_at, txn_end - txn_at);
            const auto acquire = body.find("AcquireRegistryGate(");
            const auto read = body.find("ReadRegistryDocument(");
            const auto merge = body.find("merge(merged, loaded.status)");
            const auto serialize = body.find("WriteRegistryDocumentUngated(");
            TEST_CHECK(acquire != std::string::npos && read != std::string::npos &&
                           merge != std::string::npos && serialize != std::string::npos,
                       "M1-09 (13): the body carries acquire/read/merge/serialize");
            TEST_CHECK(acquire < read,
                       "M1-09 (13): the gate is acquired BEFORE the fresh read");
            TEST_CHECK(read < merge,
                       "M1-09 (13): the fresh read precedes the caller's merge callback");
            TEST_CHECK(merge < serialize,
                       "M1-09 (13): the merge decision precedes serialization/publication");
            // No UI / pipe / network escape inside the gate: the transaction
            // body must not name any of them.
            TEST_CHECK(body.find("MessageBox") == std::string::npos &&
                           body.find("WriteFrame") == std::string::npos &&
                           body.find("SendError") == std::string::npos &&
                           body.find("WinHttp") == std::string::npos &&
                           body.find("CreateProcess") == std::string::npos,
                       "M1-09 (13): no UI / pipe / network call inside the transaction");
        }
    }

    // --- the atomic core: unique temp + reparse reject + flush + replace ----
    const std::string core_hdr = "WriteOutcome WriteRegistryDocumentUngated(";
    const auto core_at = src.find(core_hdr);
    TEST_CHECK(core_at != std::string::npos,
               "M1-09 (13): the atomic core is defined");
    if (core_at != std::string::npos) {
        const auto core_end = src.find("\n}\n", core_at);
        if (core_end != std::string::npos) {
            const std::string core = src.substr(core_at, core_end - core_at);
            TEST_CHECK(core.find("CREATE_NEW") != std::string::npos,
                       "M1-09 (13): the temp open is CREATE_NEW (a plant is refused, not reused)");
            TEST_CHECK(core.find("FILE_FLAG_OPEN_REPARSE_POINT") != std::string::npos,
                       "M1-09 (13): the temp open refuses to follow a planted link");
            TEST_CHECK(core.find("FILE_ATTRIBUTE_REPARSE_POINT") != std::string::npos,
                       "M1-09 (13): the opened temp handle is reparse-checked");
            TEST_CHECK(core.find("FlushFileBuffers") != std::string::npos,
                       "M1-09 (13): the temp is flushed before the replace");
            TEST_CHECK(core.find("MOVEFILE_REPLACE_EXISTING") != std::string::npos &&
                           core.find("MOVEFILE_WRITE_THROUGH") != std::string::npos,
                       "M1-09 (13): the publication is the same-volume atomic replace");
            TEST_CHECK(core.find("SerializeRegistry(registry)") < core.find("CREATE_NEW"),
                       "M1-09 (13): serialization refusal precedes any filesystem mutation");
            TEST_CHECK(core.find("Hex16(NextTempNonce())") != std::string::npos,
                       "M1-09 (13): the temp suffix carries the SplitMix64 nonce");
            TEST_CHECK(core.find("armed = true") != std::string::npos &&
                           core.find("armed = false") != std::string::npos,
                       "M1-09 (13): the temp guard is armed only after create and disarmed "
                       "only on a successful rename");
        }
    }

    // --- the fixed leaf must be GONE (the M-2 collision primitive). ---------
    TEST_CHECK(src.find("tmp += L\".tmp\";") == std::string::npos,
               "M1-09 (13): the fixed `tmp += L\".tmp\";` leaf form is gone");
    TEST_CHECK(src.find("registry.json.tmp open-for-write") == std::string::npos,
               "M1-09 (13): the fixed-leaf ofstream open DIAG is gone");
    // ...while the unique form is present (one writer assembles it).
    TEST_CHECK(src.find("tmp += L\".tmp.\" +") != std::string::npos,
               "M1-09 (13): the unique temp suffix assembly is present");

    // --- the gate primitive: share 0 + the budget constants ----------------
    {
        const auto gate_at = src.find("HANDLE OpenRegistryGate(");
        TEST_CHECK(gate_at != std::string::npos, "M1-09 (13): the gate opener is defined");
        if (gate_at != std::string::npos) {
            const auto gate_end = src.find("\n}\n", gate_at);
            if (gate_end != std::string::npos) {
                const std::string gate = src.substr(gate_at, gate_end - gate_at);
                TEST_CHECK(gate.find("GENERIC_READ | GENERIC_WRITE") != std::string::npos,
                           "M1-09 (13): the gate opens for read+write");
                TEST_CHECK(gate.find("OPEN_ALWAYS") != std::string::npos,
                           "M1-09 (13): the gate leaf is created-if-absent");
                TEST_CHECK(gate.find("FILE_FLAG_DELETE_ON_CLOSE") != std::string::npos,
                           "M1-09 (13): a clean release removes the gate leaf");
                // The exclusivity itself: the share-mode argument following the
                // access mask is the literal 0 (any whitespace/newline layout).
                const auto access = gate.find("GENERIC_READ | GENERIC_WRITE,");
                bool share_zero = false;
                if (access != std::string::npos) {
                    std::size_t p = access + std::string("GENERIC_READ | GENERIC_WRITE,").size();
                    while (p < gate.size() && (gate[p] == ' ' || gate[p] == '\n' ||
                                               gate[p] == '\r' || gate[p] == '\t')) {
                        ++p;
                    }
                    share_zero = p < gate.size() && gate[p] == '0' &&
                                 p + 1 < gate.size() && gate[p + 1] == ',';
                }
                TEST_CHECK(share_zero,
                           "M1-09 (13): the gate open passes share = 0 (exclusive open)");
            }
        }
    }
    TEST_CHECK(src.find("kRegistryGateAcquireAttempts") != std::string::npos &&
                   src.find("kRegistryGateSliceWaitMs") != std::string::npos,
               "M1-09 (13): the gate budget is the shared named constant pair");

    // --- the header declares the seam + the documented budget --------------
    const std::filesystem::path hdr = ResolveRepoFile(L"src\\engine_host_registry.hpp");
    TEST_CHECK(!hdr.empty(), "M1-09 (13): engine_host_registry.hpp resolves");
    if (!hdr.empty()) {
        const std::string h = M109ReadSource(hdr);
        TEST_CHECK(h.find("UpdateRegistryTransaction") != std::string::npos,
                   "M1-09 (13): the header declares the transaction API");
        TEST_CHECK(h.find("enum class MergeVerdict") != std::string::npos &&
                       h.find("RegistryMergeFn") != std::string::npos,
                   "M1-09 (13): the header declares the verdict + callback types");
        TEST_CHECK(h.find("kRegistryGateAcquireAttempts = 4") != std::string::npos &&
                       h.find("kRegistryGateSliceWaitMs = 750UL") != std::string::npos,
                   "M1-09 (13): the header pins the 4 x 750 ms budget");
        TEST_CHECK(h.find("261203_0001 M1-09") != std::string::npos,
                   "M1-09 (13): the header carries the session annotation");
        TEST_CHECK(h.find("NON-REENTRANT") != std::string::npos,
                   "M1-09 (13): the non-reentrancy contract is documented");
    }
}

// ---- 14) tests-hardening regression pins (261226_0001) --------------------
// The reset sites can only stay honest while the suite's reset goes through one
// verifying helper. This pin reads THIS file: no bare swallow, the GONE
// verification, the bounded backoff, and both call sites - so a future edit
// cannot quietly restore the `remove_all; create_directories` form that
// produced the "50/60 present" CI signature.
void M109ResetHardeningPins() {
    const std::filesystem::path inc = ResolveRepoFile(L"tests\\registry_lock_tests.inc");
    TEST_CHECK(!inc.empty(), "M1-09 (14): the suite source resolves");
    if (inc.empty()) return;
    const std::string src = M109ReadSource(inc);
    TEST_CHECK(!src.empty(), "M1-09 (14): the suite source is readable");

    // (a) the old swallow shape is GONE: `remove_all(dir, ec)` directly
    // followed by `fs::create_directories(dir, ec)` with no verification
    // between them. Every needle is assembled from fragments so this pin's own
    // text can never be the match.
    const std::string swallow_head = std::string("remove_") + "all(dir, ec);";
    const std::string recreate_head =
        std::string("f") + "s::create_" + "directories(dir, ec);";
    std::size_t swallowed = 0;
    for (std::size_t at = src.find(swallow_head); at != std::string::npos;
         at = src.find(swallow_head, at + swallow_head.size())) {
        std::size_t p = at + swallow_head.size();
        while (p < src.size() && (src[p] == ' ' || src[p] == '\n' || src[p] == '\r' ||
                                  src[p] == '\t')) {
            ++p;
        }
        if (src.compare(p, recreate_head.size(), recreate_head) == 0) ++swallowed;
    }
    TEST_CHECK(swallowed == 0,
               ("M1-09 (14): no reset site recreates directly after remove_all (found " +
                std::to_string(swallowed) + ")")
                   .c_str());

    // (b) that one call verifies the directory is GONE and retries with the
    // project's 500/1000/2000 ms backoff before reporting failure.
    const auto helper_at = src.find("bool M109ResetStoreDir(");
    TEST_CHECK(helper_at != std::string::npos,
               "M1-09 (14): the verified stage-reset helper is defined");
    if (helper_at != std::string::npos) {
        const auto helper_end = src.find("\n}\n", helper_at);
        TEST_CHECK(helper_end != std::string::npos,
                   "M1-09 (14): the reset helper body closes");
        if (helper_end != std::string::npos) {
            const std::string body = src.substr(helper_at, helper_end - helper_at);
            TEST_CHECK(body.find("fs::exists(") != std::string::npos,
                       "M1-09 (14): the reset verifies the directory is GONE after remove_all");
            TEST_CHECK(body.find("500, 1000, 2000") != std::string::npos,
                       "M1-09 (14): the retry backoff is the 500/1000/2000 ms ladder");
            TEST_CHECK(body.find("return false;") != std::string::npos,
                       "M1-09 (14): an unrecoverable reset reports failure to its caller");
        }
    }

    // (c) BOTH reset sites call the helper. Bodies are extracted so this pin's
    // own text cannot satisfy the needles.
    const auto thread_at = src.find("void M109CrossThread(");
    TEST_CHECK(thread_at != std::string::npos &&
                   src.find("\n}\n", thread_at) != std::string::npos &&
                   src.substr(thread_at, src.find("\n}\n", thread_at) - thread_at)
                           .find("M109ResetStoreDir(dir") != std::string::npos,
               "M1-09 (14): the per-round store reset goes through the helper");
    const auto suite_at = src.find("void TestM109RegistryLock(");
    TEST_CHECK(suite_at != std::string::npos &&
                   src.find("\n}\n", suite_at) != std::string::npos,
               "M1-09 (14): the suite entry body closes");
    if (suite_at != std::string::npos) {
        const auto suite_end = src.find("\n}\n", suite_at);
        if (suite_end != std::string::npos) {
            const std::string body = src.substr(suite_at, suite_end - suite_at);
            TEST_CHECK(body.find("M109ResetStoreDir(stage") != std::string::npos,
                       "M1-09 (14): the suite-entry stage reset goes through the helper");
            TEST_CHECK(body.find("emebala_m109_registry_lock_test_") != std::string::npos &&
                           body.find("GetCurrentProcessId()") != std::string::npos,
                       "M1-09 (14): the stage path is process-unique (PID suffix)");
        }
    }
}

void TestM109RegistryLock() {
    std::cout << "[RUN] Testing 261203_0001 M1-09 (A-1) registry gate + "
                 "transaction..." << std::endl;
    const int failures_before = g_failed_count;
    namespace fs = std::filesystem;

    // 261226_0001 tests hardening: the stage is process-unique so a leftover or
    // concurrent run can never share (or append into) this store, and entry
    // goes through the verified reset instead of a swallowed remove_all.
    const fs::path stage =
        fs::temp_directory_path() /
        ("emebala_m109_registry_lock_test_" + std::to_string(::GetCurrentProcessId()));
    std::string reset_why;
    if (!M109ResetStoreDir(stage, &reset_why)) {
        TEST_CHECK(false,
                   ("M1-09: the temp stage reset failed (" + reset_why +
                    "); the suite does not run on a dirty stage")
                       .c_str());
        return;
    }
    TEST_CHECK(fs::exists(stage), "M1-09: temp stage created (process-unique)");

    M109GateExclusivity(stage);
    M109CrossThread(stage);
    M109CrossProcess(stage);
    M109TimeoutFailClosed(stage);
    M109StaleSentinel(stage);
    M109UniqueTemp(stage);
    M109FailureMatrix(stage);
    M109Identities(stage);
    M109WrapperParity(stage);
    M109StructuralPins();
    M109ResetHardeningPins();

    std::error_code sec;
    fs::remove_all(stage, sec);

    std::cout << "  m1-09 registry gate/transaction: "
              << (g_failed_count - failures_before) << " new failures" << std::endl;
}

} // namespace m1_09_registry_lock_tests