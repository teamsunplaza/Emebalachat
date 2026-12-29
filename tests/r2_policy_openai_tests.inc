// ---------------------------------------------------------------------------
// 261128_0001 fix round 2 (rows R2-06 / R2-08 / R2-09) — policy + OpenAI
// follow-up suite (src/engine_client_policy_sync.*, src/openai_compatible_client.*).
// Included directly by tests/run_tests.cpp after the harness macros exist.
//
// Proven here:
//   R2-08  REQUEST-scoped temperature suppression (the pre-fix flag was
//          declared per chunk, so every later chunk re-burned one 400):
//          * one OpenAiRequestRetryState across a simulated multi-chunk run —
//            chunk 0's 400 suppresses the key for chunks 1..N through the
//            SAME pure helpers ChatCompletion calls;
//          * the reasoning-name guard, the switch-off arm and the two attempt
//            budgets (3 with the opt-in, 2 without) via OpenAiChatMaxAttempts;
//          * effort/temperature rejections are independent;
//          * source pins: the state is declared ONCE before the chunk loop
//            (request scope) and the old per-chunk `bool temperature_rejected`
//            declaration is gone.
//   R2-09  the 1 MiB policy document read cap (bounded reader, fail-closed):
//          * a document just over the cap fails closed as DocumentTooLarge
//            with the bytes untouched and no temp residue;
//          * a document of EXACTLY the cap still merges and post-verifies;
//          * the VerifySamplingPersisted re-read reports an over-cap document
//            as Unverifiable (no claim without observation).
//   R2-11  the SAME cap on the MERGED OUTPUT, before the atomic write
//          (fix round 3): the read bound is inclusive and the canonical
//          re-emission grows the text, so a rewriting merge of a near-cap
//          document used to land OVER the cap and wedge every later sync:
//          * the growth the re-emission causes is MEASURED (not assumed) on a
//            small fixture with the identical structure;
//          * an exactly-cap fixture of that structure fails closed as
//            DocumentTooLarge with the bytes untouched and no temp residue;
//          * the refused store stays OPERABLE afterwards (the still-readable
//            document no-ops / merges normally), i.e. no self-lockout;
//          * a within-cap rewrite with headroom still lands and verifies;
//          * source pin: the output gate precedes WriteFileAtomic.
//   R2-14  the suite's own registration is pinned against the live runner
//          (include site + the five main() calls + no stale
//          "UNREGISTERED" wording left in this file).
//   R2-06  post-write verification of the managed sampling keys (the family/
//          cross-session writers do not share chat's Local\ gate):
//          * a fresh sync's write verifies Persisted end to end;
//          * NO FALSE POSITIVES: a gate-less sibling update that preserves
//            the managed values (and an equivalent value spelling) verifies
//            Persisted;
//          * positive clobber verdicts only on provable loss: a divergent
//            managed value, a missing managed key, a duplicated managed key,
//            an unparseable re-read, a vanished document;
//          * a re-read that cannot be observed (open failure) is Unverifiable,
//            never a clobber;
//          * wiring pin: SyncChatSampling calls the verifier exactly once,
//            after WriteFileAtomic.
//
// Process/environment hygiene: every fixture lives in a unique pid+tick-tagged
// temp dir removed at case end; no windows, no network, no child processes.
//
// REGISTRATION: REGISTERED (final integration, 261128_0001; the stale caveat
// round 3's R2-14 row removed). Included at
// tests/run_tests.cpp `#include "r2_policy_openai_tests.inc"` (261128_0001
// .inc cluster, right after policy_sync_hardening_tests.inc) and called from
// main() right after TestPolicySyncHardening(); the exact anchor lines are
// pinned by TestR2SuiteRegistration below, so this block cannot go stale
// again. The round-2 deferral (the UI-privacy seat owned run_tests.cpp while
// this suite landed) is closed.
// ---------------------------------------------------------------------------

#include <cstddef>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <string>
#include <string_view>

#include <windows.h>

#include "../src/engine_client_policy_sync.hpp"
#include "../src/openai_compatible_client.hpp"

namespace r2_policy_openai_tests {

inline std::string ReadBytes(const std::filesystem::path& p) {
    std::ifstream f(p, std::ios::binary);
    return std::string((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
}

inline std::filesystem::path FreshStageDir(const wchar_t* tag) {
    auto dir = std::filesystem::temp_directory_path() /
               (L"emebala_r2_poa_" + std::to_wstring(::GetCurrentProcessId()) + L"_" + tag +
                L"_" + std::to_wstring(::GetTickCount64()));
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
    std::filesystem::create_directories(dir);
    return dir;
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

inline int CountOccurrences(const std::string& hay, const std::string& needle) {
    int n = 0;
    std::size_t pos = 0;
    while ((pos = hay.find(needle, pos)) != std::string::npos) {
        ++n;
        pos += needle.size();
    }
    return n;
}

// A v1 document whose ONLY variable is the trailing unknown-key padding, so a
// fixture can be sized to an exact byte count (the R2-09 boundary legs).
// `quad` is the sampling body to embed.
inline std::string MakePaddedDocWithQuad(std::size_t total, const char* quad) {
    std::string head =
        "{\"schema_version\": 1, \"clients\": {\"emebala-chat\": {\"sampling\": ";
    head += quad;
    head += "}}, \"pad\": \"";
    const std::string tail = "\"}";
    if (total < head.size() + tail.size()) return std::string();
    head.append(total - head.size() - tail.size(), 'x');
    head += tail;
    return head;
}

// The quad values are the NOT-requested ones (top_k 20 vs the caller's 40),
// so a merge always rewrites and the post-write verification has something
// to confirm.
inline std::string MakePaddedDoc(std::size_t total) {
    return MakePaddedDocWithQuad(total,
                                 "{\"temperature\": 0.3, \"top_p\": 0.6, \"top_k\": 20, "
                                 "\"rep_pen\": 1}");
}

// ---- R2-09: the 1 MiB read cap --------------------------------------------

void TestR2PolicyReadCap() {
    std::cout << "[RUN] Testing R2-09 policy document read cap..." << std::endl;
    const int failures_before = g_failed_count;
    using namespace emebalachat::engine_client_policy_sync;
    const SamplingSyncInput in{0.3f, 0.9f, 40, 1.15f};

    // (a) one byte over the cap fails closed; the bytes stay untouched.
    {
        const std::filesystem::path dir = FreshStageDir(L"capover");
        const std::filesystem::path path = dir / L"engine_client_policy.json";
        const std::string big = MakePaddedDoc(kPolicyMaxDocumentBytes + 1);
        TEST_CHECK(big.size() == kPolicyMaxDocumentBytes + 1,
                   "R2-09: the over-cap fixture is exactly cap + 1 byte");
        TEST_CHECK(WriteFileAtomic(path, big), "R2-09: over-cap fixture staged");
        const std::string before = ReadBytes(path);
        const SyncResult r = SyncChatSampling(path, in);
        TEST_CHECK(r.status == SyncStatus::DocumentTooLarge,
                   "R2-09: a document over the cap fails closed as DocumentTooLarge");
        TEST_CHECK(!r.unchanged && !r.post_write_verified,
                   "R2-09: the over-cap arm writes nothing and verifies nothing");
        TEST_CHECK(ReadBytes(path) == before,
                   "R2-09: the over-cap arm leaves the user's bytes untouched");
        TEST_CHECK(!HasTmpLeftover(dir), "R2-09: the over-cap arm leaves no temp residue");
        std::filesystem::remove_all(dir);
    }

    // (b) the cap is INCLUSIVE on the read path, in both directions:
    //     (b1) a document of EXACTLY the cap carrying the REQUESTED quad is a
    //          value-equality no-op: it parses at cap size, nothing is
    //          rewritten, and the exactly-cap re-read verifies Persisted.
    //     (b2) a REWRITING merge whose RESULT stays within the cap rewrites
    //          and post-verifies. (A rewrite whose OUTPUT crosses the cap is
    //          the R2-11 arm, covered by TestR2MergedOutputCap: since round 3
    //          it fails closed BEFORE the write instead of landing an
    //          Unverifiable over-cap document.)
    {
        const std::filesystem::path dir = FreshStageDir(L"capat");
        const std::filesystem::path path = dir / L"engine_client_policy.json";
        const std::string doc = MakePaddedDocWithQuad(
            kPolicyMaxDocumentBytes,
            "{\"temperature\": 0.3, \"top_p\": 0.9, \"top_k\": 40, \"rep_pen\": 1.15}");
        TEST_CHECK(doc.size() == kPolicyMaxDocumentBytes,
                   "R2-09: the boundary fixture is exactly the cap");
        TEST_CHECK(WriteFileAtomic(path, doc), "R2-09: boundary fixture staged");
        const std::string before = ReadBytes(path);
        const SyncResult r = SyncChatSampling(path, in);
        TEST_CHECK(r.status == SyncStatus::Ok,
                   "R2-09: a document at exactly the cap reads (the cap is inclusive)");
        TEST_CHECK(r.unchanged && ReadBytes(path) == before,
                   "R2-09: the exactly-cap no-op leaves the user's bytes untouched");
        TEST_CHECK(VerifySamplingPersisted(path, in) == PostWriteVerify::Persisted,
                   "R2-09: the exactly-cap re-read verifies (the cap is inclusive)");
        TEST_CHECK(!HasTmpLeftover(dir), "R2-09: the boundary case leaves no temp residue");
        std::filesystem::remove_all(dir);
    }
    {
        const std::filesystem::path dir = FreshStageDir(L"caprewrite");
        const std::filesystem::path path = dir / L"engine_client_policy.json";
        // Sized so the rewritten document stays comfortably under the cap: the
        // canonical re-emission widens the floats (to_chars shortest form of
        // the widened double, e.g. 0.3 -> "0.30000001192092896"), regains the
        // brace padding and grows the rep_pen spelling - well under 512 bytes
        // of headroom.
        const std::string doc = MakePaddedDoc(kPolicyMaxDocumentBytes - 512);
        TEST_CHECK(WriteFileAtomic(path, doc), "R2-09: within-cap rewrite fixture staged");
        const SyncResult r = SyncChatSampling(path, in);
        TEST_CHECK(r.status == SyncStatus::Ok,
                   "R2-09: a within-cap document merges normally");
        TEST_CHECK(!r.unchanged && r.post_write_verified,
                   "R2-09: the within-cap rewrite rewrites and post-verifies");
        const std::string after = ReadBytes(path);
        TEST_CHECK(after.find("\"top_k\": 40") != std::string::npos,
                   "R2-09: the boundary merge stores the requested values");
        TEST_CHECK(after.find("\"pad\"") != std::string::npos,
                   "R2-09: the boundary merge preserves the unknown root key");
        TEST_CHECK(!HasTmpLeftover(dir), "R2-09: the boundary case leaves no temp residue");
        std::filesystem::remove_all(dir);
    }

    // (c) the verification re-read treats an over-cap document as
    //     UNVERIFIABLE (no clobber claim without an observation).
    {
        const std::filesystem::path dir = FreshStageDir(L"capver");
        const std::filesystem::path path = dir / L"engine_client_policy.json";
        TEST_CHECK(WriteFileAtomic(path, MakePaddedDoc(kPolicyMaxDocumentBytes + 1)),
                   "R2-09: over-cap verify fixture staged");
        TEST_CHECK(VerifySamplingPersisted(path, in) == PostWriteVerify::Unverifiable,
                   "R2-09: an over-cap re-read is Unverifiable, never a clobber");
        std::filesystem::remove_all(dir);
    }

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] R2-09 policy read cap passed." << std::endl;
    } else {
        std::cout << "[FAIL] R2-09 policy read cap: " << (g_failed_count - failures_before)
                  << " check(s) failed." << std::endl;
    }
}

// ---- R2-06: post-write verification ---------------------------------------

void TestR2PostWriteVerify() {
    std::cout << "[RUN] Testing R2-06 post-write verification..." << std::endl;
    const int failures_before = g_failed_count;
    using namespace emebalachat::engine_client_policy_sync;
    const SamplingSyncInput in{0.3f, 0.9f, 40, 1.15f};

    // The base document the writer itself would emit for `in` (canonical
    // spelling, one chat section) plus optional foreign decoration.
    const std::string base_doc =
        "{\"schema_version\": 1, \"clients\": {\"emebala-chat\": {\"sampling\": "
        "{\"temperature\": 0.3, \"top_p\": 0.9, \"top_k\": 40, \"rep_pen\": 1.15}}}}";

    // (a) end to end: a fresh sync's write verifies Persisted.
    {
        const std::filesystem::path dir = FreshStageDir(L"verify_e2e");
        const std::filesystem::path path = dir / L"engine_client_policy.json";
        const SyncResult r = SyncChatSampling(path, in);
        TEST_CHECK(r.status == SyncStatus::Created, "R2-06: absent file created");
        TEST_CHECK(r.post_write_verified,
                   "R2-06: the created document post-verifies persisted");
        TEST_CHECK(VerifySamplingPersisted(path, in) == PostWriteVerify::Persisted,
                   "R2-06: the verifier agrees the managed values are in place");
        std::filesystem::remove_all(dir);
    }

    // (b) NO FALSE POSITIVE: a gate-less sibling update that PRESERVES the
    //     managed values is not a clobber (foreign sibling section + unknown
    //     keys ride along).
    {
        const std::filesystem::path dir = FreshStageDir(L"verify_benign");
        const std::filesystem::path path = dir / L"engine_client_policy.json";
        const std::string sibling_doc =
            "{\"schema_version\": 1, \"note\": \"gate-less sibling write\", "
            "\"clients\": {\"emebala-listner\": {\"model_id\": \"x\"}, "
            "\"emebala-chat\": {\"model_id\": \"m\", \"sampling\": "
            "{\"temperature\": 0.3, \"top_p\": 0.9, \"top_k\": 40, \"rep_pen\": 1.15, "
            "\"min_p\": 0.05}}}}";
        TEST_CHECK(WriteFileAtomic(path, sibling_doc), "R2-06: benign sibling fixture staged");
        TEST_CHECK(VerifySamplingPersisted(path, in) == PostWriteVerify::Persisted,
                   "R2-06: a sibling update that preserves the managed values is NOT a clobber");
        std::filesystem::remove_all(dir);
    }

    // (c) NO FALSE POSITIVE: an equivalent value spelling verifies too
    //     (comparison is value-level, engine-resolver style, not byte-level).
    {
        const std::filesystem::path dir = FreshStageDir(L"verify_spell");
        const std::filesystem::path path = dir / L"engine_client_policy.json";
        const std::string spelled =
            "{\"schema_version\": 1, \"clients\": {\"emebala-chat\": {\"sampling\": "
            "{\"temperature\": 0.30, \"top_p\": 0.90, \"top_k\": 40, \"rep_pen\": 1.150}}}}";
        TEST_CHECK(WriteFileAtomic(path, spelled), "R2-06: equivalent-spelling fixture staged");
        TEST_CHECK(VerifySamplingPersisted(path, in) == PostWriteVerify::Persisted,
                   "R2-06: an equivalent value spelling is NOT a clobber");
        std::filesystem::remove_all(dir);
    }

    // (d) positive clobber: a divergent managed value.
    {
        const std::filesystem::path dir = FreshStageDir(L"verify_diverge");
        const std::filesystem::path path = dir / L"engine_client_policy.json";
        const std::string clobbered =
            "{\"schema_version\": 1, \"clients\": {\"emebala-chat\": {\"sampling\": "
            "{\"temperature\": 0.3, \"top_p\": 0.6, \"top_k\": 99, \"rep_pen\": 1.15}}}}";
        TEST_CHECK(WriteFileAtomic(path, clobbered), "R2-06: divergent fixture staged");
        TEST_CHECK(VerifySamplingPersisted(path, in) == PostWriteVerify::Clobbered,
                   "R2-06: a stale-snapshot rewrite with a divergent value is a clobber");
        std::filesystem::remove_all(dir);
    }

    // (e) positive clobber: a managed key went missing.
    {
        const std::filesystem::path dir = FreshStageDir(L"verify_missing");
        const std::filesystem::path path = dir / L"engine_client_policy.json";
        const std::string missing =
            "{\"schema_version\": 1, \"clients\": {\"emebala-chat\": {\"sampling\": "
            "{\"temperature\": 0.3, \"top_p\": 0.6, \"top_k\": 40}}}}";
        TEST_CHECK(WriteFileAtomic(path, missing), "R2-06: missing-key fixture staged");
        TEST_CHECK(VerifySamplingPersisted(path, in) == PostWriteVerify::Clobbered,
                   "R2-06: a vanished managed key is a clobber");
        std::filesystem::remove_all(dir);
    }

    // (f) positive clobber: a duplicated managed key.
    {
        const std::filesystem::path dir = FreshStageDir(L"verify_dup");
        const std::filesystem::path path = dir / L"engine_client_policy.json";
        const std::string dup =
            "{\"schema_version\": 1, \"clients\": {\"emebala-chat\": {\"sampling\": "
            "{\"temperature\": 0.3, \"top_p\": 0.6, \"top_k\": 40, \"rep_pen\": 1.15, "
            "\"temperature\": 0.9}}}}";
        TEST_CHECK(WriteFileAtomic(path, dup), "R2-06: duplicated-key fixture staged");
        TEST_CHECK(VerifySamplingPersisted(path, in) == PostWriteVerify::Clobbered,
                   "R2-06: a duplicated managed key is a clobber");
        std::filesystem::remove_all(dir);
    }

    // (g) positive clobber: readable but unparseable bytes (provably not the
    //     document just written).
    {
        const std::filesystem::path dir = FreshStageDir(L"verify_garbage");
        const std::filesystem::path path = dir / L"engine_client_policy.json";
        TEST_CHECK(WriteFileAtomic(path, "not json at all"),
                   "R2-06: garbage fixture staged");
        TEST_CHECK(VerifySamplingPersisted(path, in) == PostWriteVerify::Clobbered,
                   "R2-06: an unparseable re-read is a proven clobber");
        std::filesystem::remove_all(dir);
    }

    // (h) positive clobber: the document vanished after the write.
    {
        const std::filesystem::path dir = FreshStageDir(L"verify_gone");
        const std::filesystem::path path = dir / L"engine_client_policy.json";
        TEST_CHECK(WriteFileAtomic(path, base_doc), "R2-06: vanish fixture staged");
        std::error_code ec;
        std::filesystem::remove(path, ec);
        TEST_CHECK(!ec, "R2-06: vanish fixture removed");
        TEST_CHECK(VerifySamplingPersisted(path, in) == PostWriteVerify::Clobbered,
                   "R2-06: a vanished document is positive evidence of a clobber");
        std::filesystem::remove_all(dir);
    }

    // (i) no claim without evidence: an unreadable re-read (a directory at
    //     the path) is Unverifiable, never a clobber.
    {
        const std::filesystem::path dir = FreshStageDir(L"verify_unread");
        const std::filesystem::path path = dir / L"engine_client_policy.json";
        std::filesystem::create_directories(path);
        TEST_CHECK(VerifySamplingPersisted(path, in) == PostWriteVerify::Unverifiable,
                   "R2-06: an unreadable re-read is Unverifiable (no false positive)");
        std::filesystem::remove_all(dir);
    }

    // (j) wiring pin: the sync calls the verifier exactly once, after the
    //     atomic write (the end-to-end clobber interleave needs a gate-less
    //     racing writer and is covered by the verdict legs above).
    {
        std::string src;
        const std::filesystem::path cpp =
            ResolveRepoFile(L"src\\engine_client_policy_sync.cpp");
        if (!cpp.empty()) {
            std::ifstream in_file(cpp, std::ios::binary);
            src.assign((std::istreambuf_iterator<char>(in_file)),
                       std::istreambuf_iterator<char>());
        }
        TEST_CHECK(!src.empty(),
                   "R2-06: src/engine_client_policy_sync.cpp resolves for the wiring pin");
        if (!src.empty()) {
            const std::size_t verify_at = src.find("VerifySamplingPersisted(policy_path, input)");
            const std::size_t write_at = src.find("WriteFileAtomic(policy_path, new_doc)");
            TEST_CHECK(CountOccurrences(src, "VerifySamplingPersisted(policy_path, input)") == 1,
                       "R2-06: the sync calls the post-write verifier exactly once");
            TEST_CHECK(verify_at != std::string::npos && write_at != std::string::npos &&
                           write_at < verify_at,
                       "R2-06: the verification runs after the atomic write");
        }
    }

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] R2-06 post-write verification passed." << std::endl;
    } else {
        std::cout << "[FAIL] R2-06 post-write verification: "
                  << (g_failed_count - failures_before) << " check(s) failed." << std::endl;
    }
}

// ---- R2-08: request-scoped 400 suppression --------------------------------

void TestR2OpenAiRetryScope() {
    std::cout << "[RUN] Testing R2-08 request-scoped temperature suppression..." << std::endl;
    const int failures_before = g_failed_count;

    // The multi-chunk leg: ONE state for the whole request drives the SAME
    // pure helpers ChatCompletion calls per chunk. The pre-R2-08 code declared
    // the flag INSIDE the chunk loop, so each chunk re-sent the doomed key and
    // burned its own 400; with the request-scoped state, chunk 0's 400
    // suppresses the key for every later chunk.
    {
        OpenAiConfig cfg;
        cfg.model = "gpt-4o-mini";
        cfg.send_temperature = true;
        cfg.temperature = 0.2f;
        OpenAiRequestRetryState st;

        TEST_CHECK(ShouldSendOpenAiTemperature(st, cfg),
                   "R2-08: chunk 0 sends the opt-in temperature");
        // The server answers 400; the retry arm records the rejection once.
        st.temperature_rejected = true;
        for (int chunk = 1; chunk <= 4; ++chunk) {
            TEST_CHECK(!ShouldSendOpenAiTemperature(st, cfg),
                       "R2-08: every later chunk skips the doomed key (no per-chunk 400)");
        }
        // The suppression is request-scoped, not permanent-world: a fresh
        // request (fresh state) sends the key again.
        OpenAiRequestRetryState fresh;
        TEST_CHECK(ShouldSendOpenAiTemperature(fresh, cfg),
                   "R2-08: a fresh request is unaffected by the old state");
    }

    // The name guard and the switch-off arm ride the same seam.
    {
        OpenAiConfig cfg;
        cfg.send_temperature = true;
        cfg.temperature = 0.2f;
        OpenAiRequestRetryState st;
        cfg.model = "o4-mini";
        TEST_CHECK(!ShouldSendOpenAiTemperature(st, cfg),
                   "R2-08: a known reasoning-model name omits the key (R1-07 guard)");
        cfg.model = "gpt-4o-mini";
        cfg.send_temperature = false;
        TEST_CHECK(!ShouldSendOpenAiTemperature(st, cfg),
                   "R2-08: the disabled switch never emits the key");
    }

    // Attempt budgets: unchanged from the R1-07 contract (qwen R2: keep the
    // existing attempt-budget pins).
    {
        OpenAiConfig cfg;
        cfg.send_temperature = true;
        TEST_CHECK(OpenAiChatMaxAttempts(cfg) == 3,
                   "R2-08: the opt-in keeps the 3-attempt budget (one temperature retry)");
        cfg.send_temperature = false;
        TEST_CHECK(OpenAiChatMaxAttempts(cfg) == 2,
                   "R2-08: the default keeps the pre-R1-07 budget of 2");
    }

    // The effort half stays request-scoped and independent of the temperature
    // half (both flags live in the same state).
    {
        OpenAiConfig cfg;
        cfg.model = "gpt-4o-mini";
        cfg.reasoning_effort = "high";
        OpenAiRequestRetryState st;
        TEST_CHECK(ShouldSendOpenAiReasoningEffort(st, cfg),
                   "R2-08: a non-empty spec sends reasoning_effort");
        st.effort_rejected = true;
        TEST_CHECK(!ShouldSendOpenAiReasoningEffort(st, cfg),
                   "R2-08: one effort 400 suppresses the spec for later chunks");
        st.effort_rejected = false;
        st.temperature_rejected = true;
        TEST_CHECK(ShouldSendOpenAiReasoningEffort(st, cfg),
                   "R2-08: a temperature rejection does not suppress the effort spec");
        cfg.reasoning_effort.clear();
        TEST_CHECK(!ShouldSendOpenAiReasoningEffort(st, cfg),
                   "R2-08: an empty spec is never sent");
    }

    // Source pins: the state is request-scoped (declared once BEFORE the chunk
    // loop) and the old per-chunk declaration is gone.
    {
        std::string src;
        const std::filesystem::path cpp =
            ResolveRepoFile(L"src\\openai_compatible_client.cpp");
        if (!cpp.empty()) {
            std::ifstream in_file(cpp, std::ios::binary);
            src.assign((std::istreambuf_iterator<char>(in_file)),
                       std::istreambuf_iterator<char>());
        }
        TEST_CHECK(!src.empty(),
                   "R2-08: src/openai_compatible_client.cpp resolves for the scope pins");
        if (!src.empty()) {
            const std::size_t decl = src.find("OpenAiRequestRetryState retry_state;");
            // Search AFTER the declaration: an unrelated chunk loop earlier in
            // the same TU (the request assembler) must not satisfy the pin.
            const std::size_t loop =
                src.find("for (size_t i = 0; i < chunks.size(); ++i) {", decl);
            // 261226_0001 Wave 2 Unit E: the Explain leg (ExplainCompletion) is
            // a SECOND request body with its own request-scoped retry state; the
            // Chat chunk loop still holds exactly one (the first occurrence the
            // decl/loop ordering check below reads).
            TEST_CHECK(CountOccurrences(src, "OpenAiRequestRetryState retry_state;") == 2,
                       "R2-08: exactly one retry state per request leg (Chat + Explain)");
            TEST_CHECK(decl != std::string::npos && loop != std::string::npos &&
                           decl < loop,
                       "R2-08: the retry state is declared before the chunk loop (request scope)");
            TEST_CHECK(src.find("bool temperature_rejected = false;") == std::string::npos,
                       "R2-08: the per-chunk temperature_rejected declaration is gone");
        }
    }

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] R2-08 request-scoped temperature suppression passed." << std::endl;
    } else {
        std::cout << "[FAIL] R2-08 request-scoped temperature suppression: "
                  << (g_failed_count - failures_before) << " check(s) failed." << std::endl;
    }
}

// ---- R2-11: the merged-output cap (fix round 3) ----------------------------

void TestR2MergedOutputCap() {
    std::cout << "[RUN] Testing R2-11 merged-output cap..." << std::endl;
    const int failures_before = g_failed_count;
    using namespace emebalachat::engine_client_policy_sync;
    const SamplingSyncInput in{0.3f, 0.9f, 40, 1.15f};

    // (a) MEASURE the growth the canonical re-emission causes on this fixture
    //     structure (widened float spellings + object padding), instead of
    //     assuming a bound. The pad is plain ASCII re-emitted verbatim, so the
    //     delta is constant across fixture sizes.
    std::size_t growth = 0;
    {
        const std::filesystem::path dir = FreshStageDir(L"growthprobe");
        const std::filesystem::path path = dir / L"engine_client_policy.json";
        const std::string doc = MakePaddedDoc(1024);
        TEST_CHECK(WriteFileAtomic(path, doc), "R2-11: the growth-probe fixture staged");
        const SyncResult r = SyncChatSampling(path, in);
        TEST_CHECK(r.status == SyncStatus::Ok && !r.unchanged && r.post_write_verified,
                   "R2-11: the small probe merges, writes and post-verifies");
        const std::size_t out = ReadBytes(path).size();
        TEST_CHECK(out > doc.size(),
                   "R2-11: the canonical re-emission GROWS the document (the wedge premise)");
        growth = out - doc.size();
        TEST_CHECK(growth > 0 && growth < 256,
                   "R2-11: the growth is tiny on an id/number manifest");
        TEST_CHECK(out <= kPolicyMaxDocumentBytes,
                   "R2-11: a within-budget rewrite lands within the cap");
        std::filesystem::remove_all(dir);
    }
    TEST_CHECK(growth > 0, "R2-11: the growth probe produced a usable delta");

    // (b) the regression itself: an EXACTLY-cap readable document whose merge
    //     REWRITES (the foreign quad differs from the request) would emit
    //     cap + growth bytes. Pre-R2-11 that landed, the verifier's own
    //     re-read became Unverifiable (over-cap), and every later sync fail-
    //     closed DocumentTooLarge — a self-inflicted wedge. Now the output
    //     gate refuses: status DocumentTooLarge, bytes untouched, no temp.
    {
        const std::filesystem::path dir = FreshStageDir(L"outcap");
        const std::filesystem::path path = dir / L"engine_client_policy.json";
        const std::string doc = MakePaddedDoc(kPolicyMaxDocumentBytes);
        TEST_CHECK(doc.size() == kPolicyMaxDocumentBytes,
                   "R2-11: the exactly-cap rewrite fixture is exactly the cap");
        TEST_CHECK(WriteFileAtomic(path, doc), "R2-11: exactly-cap fixture staged");
        const std::string before = ReadBytes(path);
        const SyncResult r = SyncChatSampling(path, in);
        TEST_CHECK(r.status == SyncStatus::DocumentTooLarge,
                   "R2-11: a merged output over the cap fails closed before the write");
        TEST_CHECK(!r.unchanged && !r.post_write_verified,
                   "R2-11: the over-cap-output arm writes nothing and verifies nothing");
        TEST_CHECK(ReadBytes(path) == before,
                   "R2-11: the over-cap-output arm leaves the user's bytes untouched");
        TEST_CHECK(!HasTmpLeftover(dir), "R2-11: the over-cap-output arm leaves no temp residue");

        // (c) NOT a lockout: the refused store is still the readable exactly-cap
        //     document, so a request matching its own values no-ops normally
        //     (the pre-fix state would have been overwritten over cap and every
        //     later sync refused regardless of values).
        const SamplingSyncInput on_disk{0.3f, 0.6f, 20, 1.0f}; // MakePaddedDoc's quad
        const SyncResult n = SyncChatSampling(path, on_disk);
        TEST_CHECK(n.status == SyncStatus::Ok && n.unchanged,
                   "R2-11: after the refusal the store stays operable (value-equality no-op)");
        TEST_CHECK(ReadBytes(path) == before,
                   "R2-11: the no-op after the refusal still touches no bytes");
        std::filesystem::remove_all(dir);
    }

    // (d) the gate is not over-aggressive: a document sized so the rewritten
    //     OUTPUT stays within the cap (headroom above the MEASURED growth)
    //     merges, lands within the cap and post-verifies.
    if (growth > 0) {
        const std::filesystem::path dir = FreshStageDir(L"outhead");
        const std::filesystem::path path = dir / L"engine_client_policy.json";
        const std::string doc =
            MakePaddedDoc(kPolicyMaxDocumentBytes - growth - 8);
        TEST_CHECK(doc.size() + growth <= kPolicyMaxDocumentBytes,
                   "R2-11: the headroom fixture's output fits the cap");
        TEST_CHECK(WriteFileAtomic(path, doc), "R2-11: headroom fixture staged");
        const SyncResult r = SyncChatSampling(path, in);
        TEST_CHECK(r.status == SyncStatus::Ok && !r.unchanged,
                   "R2-11: a near-cap rewrite with headroom is NOT refused");
        const std::string after = ReadBytes(path);
        TEST_CHECK(after.size() == doc.size() + growth,
                   "R2-11: the emitted size tracks the measured growth exactly");
        TEST_CHECK(after.size() <= kPolicyMaxDocumentBytes,
                   "R2-11: what the writer lands is always within the cap it reads");
        TEST_CHECK(r.post_write_verified,
                   "R2-11: the landed near-cap document is re-readable and verifies");
        TEST_CHECK(!HasTmpLeftover(dir), "R2-11: the headroom case leaves no temp residue");
        std::filesystem::remove_all(dir);
    }

    // (e) source pin: the output gate exists exactly once and precedes the
    //     atomic write (the order the whole row depends on).
    {
        std::string src;
        const std::filesystem::path cpp =
            ResolveRepoFile(L"src\\engine_client_policy_sync.cpp");
        if (!cpp.empty()) {
            std::ifstream in_file(cpp, std::ios::binary);
            src.assign((std::istreambuf_iterator<char>(in_file)),
                       std::istreambuf_iterator<char>());
        }
        TEST_CHECK(!src.empty(),
                   "R2-11: src/engine_client_policy_sync.cpp resolves for the pin");
        if (!src.empty()) {
            const std::string gate = "if (new_doc.size() > kPolicyMaxDocumentBytes) {";
            const std::size_t gate_at = src.find(gate);
            const std::size_t write_at = src.find("WriteFileAtomic(policy_path, new_doc)");
            TEST_CHECK(CountOccurrences(src, gate) == 1 && gate_at != std::string::npos,
                       "R2-11: the merged-output gate exists exactly once");
            TEST_CHECK(gate_at != std::string::npos && write_at != std::string::npos &&
                           gate_at < write_at,
                       "R2-11: the gate precedes the atomic write");
            TEST_CHECK(src.find("CLIENTPOLICYSYNC/027") != std::string::npos,
                       "R2-11: the refusal carries its own DIAG code");
        }
    }

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] R2-11 merged-output cap passed." << std::endl;
    } else {
        std::cout << "[FAIL] R2-11 merged-output cap: " << (g_failed_count - failures_before)
                  << " check(s) failed." << std::endl;
    }
}

// ---- R2-14: the registration is real, not prose ----------------------------

void TestR2SuiteRegistration() {
    std::cout << "[RUN] Testing R2-14 suite registration..." << std::endl;
    const int failures_before = g_failed_count;

    std::string runner;
    const std::filesystem::path runner_path = ResolveRepoFile(L"tests\\run_tests.cpp");
    if (!runner_path.empty()) {
        std::ifstream in_file(runner_path, std::ios::binary);
        runner.assign((std::istreambuf_iterator<char>(in_file)),
                      std::istreambuf_iterator<char>());
    }
    TEST_CHECK(!runner.empty(), "R2-14: tests/run_tests.cpp resolves for the registration pin");
    if (!runner.empty()) {
        // The include sits in the 261128_0001 .inc cluster, right after the
        // hardening suite this one extends.
        const std::size_t hardening_inc =
            runner.find("#include \"policy_sync_hardening_tests.inc\"");
        const std::size_t r2_inc = runner.find("#include \"r2_policy_openai_tests.inc\"");
        TEST_CHECK(hardening_inc != std::string::npos && r2_inc != std::string::npos &&
                       hardening_inc < r2_inc,
                   "R2-14: the suite is included right after policy_sync_hardening_tests.inc");
        // The five call sites sit in main(), right after TestPolicySyncHardening().
        const std::size_t hardening_call = runner.find("TestPolicySyncHardening();");
        const std::size_t retry_call =
            runner.find("r2_policy_openai_tests::TestR2OpenAiRetryScope();");
        const std::size_t cap_call = runner.find("r2_policy_openai_tests::TestR2PolicyReadCap();");
        const std::size_t verify_call =
            runner.find("r2_policy_openai_tests::TestR2PostWriteVerify();");
        const std::size_t outcap_call =
            runner.find("r2_policy_openai_tests::TestR2MergedOutputCap();");
        const std::size_t reg_call =
            runner.find("r2_policy_openai_tests::TestR2SuiteRegistration();");
        TEST_CHECK(CountOccurrences(runner, "r2_policy_openai_tests::TestR2OpenAiRetryScope();") == 1 &&
                       CountOccurrences(runner, "r2_policy_openai_tests::TestR2PolicyReadCap();") == 1 &&
                       CountOccurrences(
                           runner, "r2_policy_openai_tests::TestR2PostWriteVerify();") == 1 &&
                       CountOccurrences(
                           runner, "r2_policy_openai_tests::TestR2MergedOutputCap();") == 1 &&
                       CountOccurrences(
                           runner, "r2_policy_openai_tests::TestR2SuiteRegistration();") == 1,
                   "R2-14: each of the five suite calls is registered exactly once");
        TEST_CHECK(hardening_call != std::string::npos &&
                       retry_call != std::string::npos && cap_call != std::string::npos &&
                       verify_call != std::string::npos && outcap_call != std::string::npos &&
                       reg_call != std::string::npos &&
                       hardening_call < retry_call && retry_call < cap_call &&
                       cap_call < verify_call && verify_call < outcap_call &&
                       outcap_call < reg_call,
                   "R2-14: the calls run right after TestPolicySyncHardening() in order");
    }

    // The stale self-description must be gone from this file (the class of
    // drift R2-03/R2-14 exists to close). The needles are BUILT at runtime:
    // spelled literally here they would match this very line and the pin would
    // assert on itself.
    const std::string stale_claim = std::string("stag") + "ed UNREGIS" + "TERED";
    const std::string stale_steps = std::string("Deferred integra") + "tion steps";
    const std::string registered_header =
        std::string("REGISTRAT") + "ION: REGISTE" + "RED";
    std::string self;
    const std::filesystem::path self_path = ResolveRepoFile(L"tests\\r2_policy_openai_tests.inc");
    if (!self_path.empty()) {
        std::ifstream in_file(self_path, std::ios::binary);
        self.assign((std::istreambuf_iterator<char>(in_file)),
                    std::istreambuf_iterator<char>());
    }
    TEST_CHECK(!self.empty(), "R2-14: this suite file resolves for the wording pin");
    if (!self.empty()) {
        TEST_CHECK(CountOccurrences(self, stale_claim) == 0 &&
                       CountOccurrences(self, stale_steps) == 0,
                   "R2-14: no stale unregistered / deferred-steps claim remains in this "
                   "suite's text");
        TEST_CHECK(CountOccurrences(self, registered_header) >= 1,
                   "R2-14: the header states the true registered status");
    }

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] R2-14 suite registration passed." << std::endl;
    } else {
        std::cout << "[FAIL] R2-14 suite registration: " << (g_failed_count - failures_before)
                  << " check(s) failed." << std::endl;
    }
}

} // namespace r2_policy_openai_tests

// ---------------------------------------------------------------------------
// REGISTRATION (261128_0001 fix round 2 "r2-policy-openai", landed in the
// final integration pass; the wording corrected by R2-14 in fix round 3):
// REGISTERED at the live anchors —
//   1. tests/run_tests.cpp, in the 261128_0001 .inc cluster right after
//      `#include "policy_sync_hardening_tests.inc"`:
//        #include "r2_policy_openai_tests.inc"
//   2. tests/run_tests.cpp main(), right after `TestPolicySyncHardening();`:
//        r2_policy_openai_tests::TestR2OpenAiRetryScope();
//        r2_policy_openai_tests::TestR2PolicyReadCap();
//        r2_policy_openai_tests::TestR2PostWriteVerify();
//        r2_policy_openai_tests::TestR2MergedOutputCap();   // R2-11 (round 3)
//   3. the pinned check counts (README / AGENTS.md / CHANGELOG.txt) track the
//      retained final-tree log.
// TestR2SuiteRegistration pins both anchors against the live file so this
// block can never go stale again. The modules are linked through
// Emebalachat_core; no CMake change is needed.
// ---------------------------------------------------------------------------
