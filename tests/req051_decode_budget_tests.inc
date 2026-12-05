// ---------------------------------------------------------------------------
// REQ-051 U-1 FIX 1 + FIX 2 (session 260922, live bug U-1 — user-model serving
// intermittency): the decode wall-clock budget, the input-scaled generation
// cap, and the load/decode cancellation split. Staged as an .inc next to this
// runner; registered near the end of main() after TestReq051EngineRetryPolicy.
//
// Root cause pinned by evidence: a user GGUF looping on the fixed Hy-MT2
// prompt burned the ENTIRE 2048-token generation reserve under VRAM
// contention (~14 ms/token -> ~28.5 s), colliding with the frozen 30 s client
// budget; a per-job abort mid-load discarded the multi-minute load so the
// next request repaid it (never-converging spiral).
//
// Coverage:
//   (a) ScaledMaxGenTokens: the pure cap min(kLlamaGenReserve, max(512,
//       6n+256)) over a size matrix (0/1/small/large inputs, the 512 floor,
//       the 2048 ceiling at the 299-token crossover, overflow-proof huge
//       inputs) plus a full-sweep equivalence proof against the reference
//       formula. kLlamaGenReserve stays the named 2048 ceiling constant.
//       v0.10.9 (261121_0001 U-D, report 2B-4): the ramp widened from
//       4n+128/floor 256 - the old curve under-budgeted a legitimate
//       translation on a slow 4B user model.
//   (b) Constants: the 30000 ms wall-clock budget pin (v0.10.12 261203_0001
//       issue 3: was 20000; v0.10.9 U-D raised 12000 -> 20000; each old floor
//       discarded legitimate long translations on a slow user GGUF).
//   (c) Runtime engine semantics: decode_wall_clock_exhausted() default-false
//       on a fresh engine; the load_cancel_flag split — NULL aliases
//       cancel_flag (legacy byte-identical), a wired flag overrides it, and
//       re-NULLing restores the alias.
//   (d) Structural pins (ResolveRepoFile + raw-byte read, the
//       TestReq048CloudFailureSignaling precedent; every needle ASCII-only):
//       translation_common.cpp clears the latch at BOTH Translate() entries
//       (llama + no-llama stub parity), sets it only on wall-clock expiry,
//       builds the deadline from kDecodeWallClockBudgetMs, wires the scaled
//       cap at the token loop, and routes EnsureLoaded's cancel checks +
//       progress callback through the LOAD flag; ggml_translate_worker.cpp
//       answers the EXISTING "timeout" code for an exhausted decode (the
//       abort arm unchanged) and pins the engine's load_cancel_flag to the
//       never-set atomic.
// ---------------------------------------------------------------------------

#include "engine_core/translation_common.hpp" // REQ-051 U-1: LocalInferenceEngine + ScaledMaxGenTokens (mid-TU include, pragma-once safe; engine repo since 261111_0001 U7 — resolved via the engine libs' PUBLIC include dirs)

// Compile-time pins (the header constants are inline constexpr — a drifted
// value fails the BUILD here instead of silently shipping).
static_assert(emebalachat::kDecodeWallClockBudgetMs == 30000,
              "REQ-051 U-1 FIX 1 / v0.10.12 261203_0001 issue 3: the decode wall-clock budget is 30 s");
static_assert(emebalachat::ScaledMaxGenTokens(0) == emebalachat::kScaledGenFloorTokens,
              "REQ-051 U-1 FIX 1: a zero-token input gets the 512-token floor");
static_assert(emebalachat::ScaledMaxGenTokens(42) == emebalachat::kScaledGenFloorTokens,
              "REQ-051 U-1 FIX 1 / v0.10.9: 6*42+256 == 508 still floors at 512");
static_assert(emebalachat::ScaledMaxGenTokens(43) > emebalachat::kScaledGenFloorTokens,
              "REQ-051 U-1 FIX 1 / v0.10.9: 43 tokens is the first ramp value above the floor");
static_assert(emebalachat::ScaledMaxGenTokens(299) == emebalachat::kLlamaGenReserve,
              "REQ-051 U-1 FIX 1 / v0.10.9: the ceiling crossover (6n+256 > 2048 at n=299) lands on kLlamaGenReserve");

void TestReq051ScaledGenCap() {
    std::cout << "[RUN] Testing REQ-051 U-1 input-scaled generation cap..." << std::endl;
    const int failures_before = g_failed_count;
    using emebalachat::kLlamaGenReserve;
    using emebalachat::kScaledGenFloorTokens;
    using emebalachat::ScaledMaxGenTokens;

    // ---- the size matrix ---------------------------------------------------
    // v0.10.9 (261121_0001 U-D, report 2B-4): max(512, 6n+256), ceiling 2048.
    TEST_CHECK(ScaledMaxGenTokens(0) == 512,
               "REQ-051 U-1: 0 input tokens -> the 512 floor");
    TEST_CHECK(ScaledMaxGenTokens(1) == 512,
               "REQ-051 U-1: 1 input token (6+256=262) -> the 512 floor");
    TEST_CHECK(ScaledMaxGenTokens(-7) == 512,
               "REQ-051 U-1: a negative count is degenerate -> the 512 floor");
    TEST_CHECK(ScaledMaxGenTokens(41) == 512,
               "REQ-051 U-1: 41 tokens (6n+256=502) still floors at 512");
    TEST_CHECK(ScaledMaxGenTokens(42) == 512,
               "REQ-051 U-1: 42 tokens (6n+256=508) is the last floored value");
    TEST_CHECK(ScaledMaxGenTokens(43) == 514,
               "REQ-051 U-1: 43 tokens (6n+256=514) is the first ramp value");
    TEST_CHECK(ScaledMaxGenTokens(100) == 856,
               "REQ-051 U-1: 100 tokens scales to 856");
    TEST_CHECK(ScaledMaxGenTokens(298) == 2044,
               "REQ-051 U-1: 298 tokens scales to 2044 (just under the ceiling)");
    TEST_CHECK(ScaledMaxGenTokens(299) == kLlamaGenReserve,
               "REQ-051 U-1: the 299-token crossover clamps at kLlamaGenReserve (2048)");
    TEST_CHECK(ScaledMaxGenTokens(300) == kLlamaGenReserve,
               "REQ-051 U-1: past the crossover the cap stays 2048");
    TEST_CHECK(ScaledMaxGenTokens(100000) == kLlamaGenReserve,
               "REQ-051 U-1: a huge input clamps at 2048 (no overflow)");
    TEST_CHECK(ScaledMaxGenTokens(2147483647) == kLlamaGenReserve,
               "REQ-051 U-1: INT_MAX input clamps at 2048 (multiply short-circuited)");
    volatile int ceiling = kLlamaGenReserve;
    TEST_CHECK(ceiling == 2048,
               "REQ-051 U-1: kLlamaGenReserve stays the named 2048 ceiling constant");

    // ---- full-sweep equivalence with the reference formula -----------------
    // min(2048, max(512, 6n+256)) computed in 64-bit; the sweep covers the
    // floor ramp, the crossover, and past it. v0.10.9 (U-D): the reference is
    // the widened curve, so a drift in any of the three constants, or a
    // floored-instead-of-ceiled crossover, fails here.
    int mismatches = 0;
    for (long long n = -64; n <= 600; ++n) {
        const long long scaled = 6 * n + 256;
        const long long floored = scaled < 512 ? 512 : scaled;
        const int ref = static_cast<int>(floored > 2048 ? 2048 : floored);
        if (ScaledMaxGenTokens(static_cast<int>(n)) != ref) {
            ++mismatches;
        }
    }
    TEST_CHECK(mismatches == 0,
               "REQ-051 U-1: ScaledMaxGenTokens matches min(2048, max(512, 6n+256)) across the whole sweep");

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] REQ-051 U-1 scaled generation cap passed." << std::endl;
    } else {
        std::cout << "[FAIL] REQ-051 U-1 scaled generation cap: "
                  << (g_failed_count - failures_before) << " check(s) failed." << std::endl;
    }
}

void TestReq051DecodeWallClockSemantics() {
    std::cout << "[RUN] Testing REQ-051 U-1 decode budget + load-cancel semantics..." << std::endl;
    const int failures_before = g_failed_count;
    using emebalachat::kDecodeWallClockBudgetMs;
    using emebalachat::LocalInferenceEngine;

    // ---- (b) the wall-clock constant ---------------------------------------
    // v0.10.12 (261203_0001 issue 3, report §3.1 F1): 30000 ms (was 20000;
    // the 20 s floor was the binding cutoff on ~20.5-21.1 s plamo-3-2b user
    // GGUF translations, and the >15 s first attempt already suppressed the
    // one-shot retry). The 45 s ceiling, 20 ms/token rate, 15 s retry
    // ceiling, and 60 s client minimum are unchanged.
    volatile int budget = kDecodeWallClockBudgetMs;
    TEST_CHECK(budget == 30000,
               "REQ-051 U-1 FIX 1 / v0.10.12 261203_0001: the decode wall-clock budget is 30000 ms");

    // ---- (b2) the input-scaled budget clamp matrix (REQ-059 perf) ----------
    // clamp(max_gen_tokens * 20 ms, 30000 floor, 45000 ceiling). The matrix
    // covers: the floored head (0/100/1500), the first unclamped ramp value
    // (1600 -> 32000), and the capped 2048-token generation ceiling
    // (2048 * 20 = 40960, under the 45000 wall). v0.10.12: the floor moved to
    // 30000, so 1500 tokens * 20 = 30000 lands exactly on the floor.
    using emebalachat::kDecodeWallClockBudgetMaxMs;
    using emebalachat::ScaledDecodeWallClockBudgetMs;
    static_assert(emebalachat::ScaledDecodeWallClockBudgetMs(0) == 30000 &&
                      emebalachat::ScaledDecodeWallClockBudgetMs(100) == 30000 &&
                      emebalachat::ScaledDecodeWallClockBudgetMs(1500) == 30000 &&
                      emebalachat::ScaledDecodeWallClockBudgetMs(1600) == 32000 &&
                      emebalachat::ScaledDecodeWallClockBudgetMs(2048) == 40960,
                  "REQ-059 / v0.10.12: the decode budget clamps to 30000/30000/30000/32000/40960 "
                  "over the 0/100/1500/1600/2048-token matrix");
    static_assert(kDecodeWallClockBudgetMaxMs == 45000 && emebalachat::kDecodeMsPerAssumedToken == 20,
                  "REQ-059 / v0.10.12: the 45 s ceiling and the 20 ms/token rate are unchanged");
    volatile int m0 = ScaledDecodeWallClockBudgetMs(0);
    volatile int m100 = ScaledDecodeWallClockBudgetMs(100);
    volatile int m1500 = ScaledDecodeWallClockBudgetMs(1500);
    volatile int m1600 = ScaledDecodeWallClockBudgetMs(1600);
    volatile int m2048 = ScaledDecodeWallClockBudgetMs(2048);
    TEST_CHECK(m0 == 30000 && m100 == 30000 && m1500 == 30000,
               "REQ-059 / v0.10.12: 0/100/1500 generation tokens all floor at the 30 s budget");
    TEST_CHECK(m1600 == 32000,
               "REQ-059 / v0.10.12: 1600 tokens is the first ramp value above the 30 s floor (32000 ms)");
    TEST_CHECK(m2048 == 40960,
               "REQ-059 / v0.10.12: the 2048-token generation cap needs 40960 ms, under the 45 s ceiling");

    // ---- (b3) the engine budget stays under the client minimum (C3) --------
    // Contract C3 (engine_host_budget.hpp): the client pipe timeout is
    // V107ClientTimeoutMs = chunked deadline + 30 s margin, floored at
    // kV107ClientTimeoutMinMs = 60000. The client formula's 30 s margin adds
    // to the WORKER chunk deadline, never to the engine decode budget, so the
    // engine-side requirement is: the worst decode budget (the 45 s ceiling;
    // the 2048-token scaled value 40960) plus the one-shot retry backoff
    // margin (kEngineHostTransientRetryBackoffMs) stays within the 60 s
    // client minimum, leaving >= ~14.6 s of pipe headroom — the engine budget
    // is always the tighter side of the pipe timeout.
    static_assert(kDecodeWallClockBudgetMaxMs + kEngineHostTransientRetryBackoffMs <=
                      emebalachat::kV107ClientTimeoutMinMs,
                  "REQ-051 U-1 / C3: engine ceiling + retry backoff margin stays within the 60 s client minimum");
    static_assert(emebalachat::ScaledDecodeWallClockBudgetMs(2048) + kEngineHostTransientRetryBackoffMs <=
                      emebalachat::kV107ClientTimeoutMinMs,
                  "REQ-059 / C3: the scaled 2048-token budget + retry backoff margin stays within the 60 s client minimum");

    // ---- (b4) fix round 2 (R1-03): ONE single-shot request deadline --------
    // The single-shot path used to pass std::nullopt, so each rung and each
    // bounded sampler retry inside ONE Translate() call drew a FRESH scaled
    // budget: 3 x 30 s (the sampler-retry chain) or 2 x 30 s (the minimal
    // two-rung path) against a 60 s client pipe minimum. It now passes
    // now + V107ChunkedDeadlineMs(src_w.size()), the same helper the chunked
    // path uses, so the whole call is clamped to ONE deadline.
    //
    // Single-shot sizes are bounded by the micro-chunk threshold (a longer
    // prompt takes the chunked arm). Whatever the size, the engine's
    // whole-request deadline and the client's pipe timeout come from the SAME
    // helper pair, so the client always owns exactly the 30 s margin on top of
    // the deadline the worker is clamping to - the worker can never out-wait
    // the client on this path.
    {
        using emebalachat::kV107ChunkedDeadlineMinMs;
        using emebalachat::kV107ClientTimeoutMarginMs;
        using emebalachat::kV107ClientTimeoutMinMs;
        using emebalachat::V107ChunkedDeadlineMs;
        using emebalachat::V107ClientTimeoutMs;
        // At the clamp floor the margin term IS the whole client floor: the
        // worker gets 30 s and the client waits 60 s.
        static_assert(kV107ChunkedDeadlineMinMs + kV107ClientTimeoutMarginMs ==
                          kV107ClientTimeoutMinMs,
                      "R1-03 / C3: the deadline floor + the client margin IS the client floor");
        // The typical F1 population (210-306 UTF-16 units) gets 32.5-33.7 s, so
        // the 30 s generation floor is still covered by the F1 remedy.
        volatile int ss_210 = V107ChunkedDeadlineMs(210);
        volatile int ss_306 = V107ChunkedDeadlineMs(306);
        volatile int ss_zero = V107ChunkedDeadlineMs(0);
        TEST_CHECK(ss_210 == 32520 && ss_306 == 33672,
                   "R1-03: the single-shot deadline for the F1 210-306-unit population is 32.5-33.7 s");
        TEST_CHECK(ss_zero == 30000,
                   "R1-03: a zero-unit source still gets the 30 s deadline floor");
        // R2-05 accepted clip: at zero units the overall deadline equals the
        // nominal generation floor, so any prompt-processing overhang leaves
        // less than 30 s to generate. Extending the floor would eat C3 margin.
        volatile int nominal_floor = emebalachat::kDecodeWallClockBudgetMs;
        TEST_CHECK(ss_zero == nominal_floor,
                   "R2-05: the small-source deadline leaves no extra margin above the nominal floor");
        // Over the whole single-shot size range the client timeout keeps the
        // FULL margin above the engine deadline - the ordering that a stacked
        // per-rung budget used to break.
        int margin_violations = 0;
        for (std::size_t units = 0; units <= 1200; ++units) {
            const int deadline = V107ChunkedDeadlineMs(units);
            const int client = V107ClientTimeoutMs(units);
            if (client - deadline < kV107ClientTimeoutMarginMs) {
                ++margin_violations;
            }
        }
        TEST_CHECK(margin_violations == 0,
                   "R1-03 / C3: the client owns the full 30 s margin above the engine deadline "
                   "across the single-shot size range");
        // The deadline is a WHOLE-REQUEST bound, so it must be smaller than the
        // pre-fix per-attempt stacking it replaces: two 30 s floors no longer fit.
        volatile int two_rung_old = 2 * emebalachat::kDecodeWallClockBudgetMs;
        TEST_CHECK(ss_zero < two_rung_old,
                   "R1-03: one shared deadline is strictly tighter than the two fresh budgets it replaces");
    }

    // ---- (c) runtime engine semantics --------------------------------------
    // A fresh engine: the exhaustion latch starts clear (default-false).
    LocalInferenceEngine engine;
    TEST_CHECK(!engine.decode_wall_clock_exhausted(),
               "REQ-051 U-1 FIX 1: decode_wall_clock_exhausted() is false on a fresh engine");

    // REQ-051 U-1 FIX 2 split: NULL load_cancel_flag ALIASES cancel_flag (the
    // legacy byte-identical behavior); a wired flag overrides the alias; a
    // re-NULL restores it.
    std::atomic<bool> cancel_true{true};
    std::atomic<bool> never_set{false};
    engine.cancel_flag = &cancel_true;
    engine.load_cancel_flag = nullptr;
    TEST_CHECK(engine.CancelRequested() && engine.LoadCancelRequested(),
               "REQ-051 U-1 FIX 2: with no load flag wired, the load leg reads cancel_flag (alias)");
    TEST_CHECK(engine.EffectiveLoadCancelFlag() == &cancel_true,
               "REQ-051 U-1 FIX 2: the effective load flag aliases cancel_flag by default");
    engine.load_cancel_flag = &never_set;
    TEST_CHECK(!engine.LoadCancelRequested(),
               "REQ-051 U-1 FIX 2: a wired never-set load flag overrides a set cancel_flag");
    TEST_CHECK(engine.CancelRequested(),
               "REQ-051 U-1 FIX 2: the decode leg still sees cancel_flag while the load leg is split");
    TEST_CHECK(engine.EffectiveLoadCancelFlag() == &never_set,
               "REQ-051 U-1 FIX 2: the effective load flag follows the wired pointer");
    engine.load_cancel_flag = nullptr;
    TEST_CHECK(engine.LoadCancelRequested(),
               "REQ-051 U-1 FIX 2: clearing the load flag restores the cancel_flag alias");
    engine.cancel_flag = nullptr;
    TEST_CHECK(!engine.LoadCancelRequested(),
               "REQ-051 U-1 FIX 2: no flag at all -> no load cancellation (legacy isolation)");

    // ---- (d) structural pins: translation_common.cpp ------------------------
    const std::filesystem::path tc_path =
        ResolveRepoFile(L"src\\engine_core\\translation_common.cpp");
    TEST_CHECK(!tc_path.empty(),
               "REQ-051 U-1: src/engine_core/translation_common.cpp located via ResolveRepoFile");
    if (!tc_path.empty()) {
        std::ifstream tc_in(tc_path, std::ios::binary);
        TEST_CHECK(static_cast<bool>(tc_in),
                   "REQ-051 U-1: translation_common.cpp opened for reading");
        if (tc_in) {
            const std::string tc_src((std::istreambuf_iterator<char>(tc_in)),
                                     std::istreambuf_iterator<char>());
            TEST_CHECK(!tc_src.empty(), "REQ-051 U-1: translation_common.cpp non-empty after read");

            // The latch is cleared at EVERY Translate() entry: the llama leg
            // AND the no-llama stub (parity across build configs).
            std::size_t clears = 0;
            for (std::size_t pos = 0;
                 (pos = tc_src.find("decode_wall_clock_exhausted_ = false;", pos)) !=
                 std::string::npos;
                 pos += 37) {
                ++clears;
            }
            TEST_CHECK(clears == 2,
                       "REQ-051 U-1 pin: the latch is cleared at both Translate() entries (llama + stub)");

            // Set only by the shared wall-clock expiry path: the attempt-entry
            // check and the between-token check return through one label.
            std::size_t sets = 0;
            for (std::size_t pos = 0;
                 (pos = tc_src.find("decode_wall_clock_exhausted_ = true;", pos)) !=
                 std::string::npos;
                 pos += 36) {
                ++sets;
            }
            TEST_CHECK(sets == 1,
                       "REQ-051 U-1 pin: one shared latch set serves both wall-clock expiry checks");

            // The deadline is built from the input-scaled budget
            // (REQ-059 perf: floor = the pinned kDecodeWallClockBudgetMs
            // constant, ceiling kDecodeWallClockBudgetMaxMs) ...
            TEST_CHECK(tc_src.find(
                           "decode_deadline = decode_start +\n"
                           "        std::chrono::milliseconds(ScaledDecodeWallClockBudgetMs(max_gen_tokens));") !=
                           std::string::npos,
                       "REQ-051 U-1 pin: the decode deadline derives from "
                       "ScaledDecodeWallClockBudgetMs (v0.10.12 261203_0001: 30 s kDecodeWallClockBudgetMs floor)");
            // ... the cap is wired at the token loop ...
            TEST_CHECK(tc_src.find("const int max_gen_tokens = ScaledMaxGenTokens(n_prompt_tokens);") !=
                           std::string::npos,
                       "REQ-051 U-1 pin: the token loop uses the input-scaled cap");
            // ... the expiry answers empty through the timeout-shaped arm
            // (shape-only diagnostic, no content) ...
            TEST_CHECK(tc_src.find("ENGINE/Translate/033") != std::string::npos,
                       "REQ-051 U-1 pin: the expiry logs the shape-only ENGINE/Translate/033 line");

            // R1-03 (261203_0001 fix round 2): the SINGLE-SHOT call site passes
            // a computed whole-request deadline instead of std::nullopt, so both
            // paths share one budget shape. The `translate_once(src_w,
            // std::nullopt)` form must be GONE from the file (it is the defect).
            TEST_CHECK(tc_src.find("translate_once(src_w, std::nullopt)") == std::string::npos,
                       "R1-03 pin: no production call site passes std::nullopt as the whole-request deadline");
            TEST_CHECK(tc_src.find(
                           "std::chrono::milliseconds(V107ChunkedDeadlineMs(src_w.size()));") !=
                           std::string::npos,
                       "R1-03 pin: the single-shot deadline derives from V107ChunkedDeadlineMs "
                       "(the same C3 helper the chunked path uses)");
            // Positional: the single-shot deadline is computed inside the
            // single-shot arm and handed to THAT arm's translate_once call, so
            // the deadline actually bounds the call rather than sitting unused.
            {
                const size_t ss_arm =
                    tc_src.find("if (!V107ShouldMicroChunk(n_full_prompt)) {");
                const size_t ss_deadline =
                    ss_arm == std::string::npos
                        ? std::string::npos
                        : tc_src.find("single_shot_deadline", ss_arm);
                const size_t ss_call =
                    ss_deadline == std::string::npos
                        ? std::string::npos
                        : tc_src.find("translate_once(src_w, single_shot_deadline)", ss_deadline);
                const size_t chunk_arm =
                    ss_call == std::string::npos
                        ? std::string::npos
                        : tc_src.find("const int chunked_deadline_ms", ss_call);
                TEST_CHECK(ss_arm != std::string::npos && ss_deadline != std::string::npos &&
                               ss_call != std::string::npos && chunk_arm != std::string::npos,
                           "R1-03 pin: the computed deadline is the one the single-shot arm passes "
                           "(before the chunked arm, i.e. it bounds rung 2 and the retries)");
            }
            // The clamp inside translate_once still consumes the deadline, so the
            // passed value is not decorative.
            TEST_CHECK(tc_src.find(
                           "if (whole_request_deadline.has_value() && *whole_request_deadline < "
                           "decode_deadline) {") != std::string::npos,
                       "R1-03 pin: translate_once clamps its per-attempt budget to the passed deadline");
            // ... and the stale comment that documented the nullopt shape is gone.
            TEST_CHECK(tc_src.find("keeps the historical shape") == std::string::npos,
                       "R1-03 pin: the stale \"std::nullopt keeps the historical shape\" comment is gone");

            // R2-03: first translate_once entry and the late-retry label must
            // reject before every prompt/sampler operation. The retry's flag
            // reset stays adjacent to its label (the v107 source-pin window).
            const size_t lambda_entry = tc_src.find(
                "whole_request_deadline) -> std::optional<std::string> {");
            const size_t first_entry_check = lambda_entry == std::string::npos
                ? std::string::npos
                : tc_src.find("if (whole_request_deadline.has_value() &&\n"
                              "        std::chrono::steady_clock::now() >= *whole_request_deadline) {\n"
                              "        return decode_wall_clock_timeout();\n"
                              "    }", lambda_entry);
            const size_t first_prompt = first_entry_check == std::string::npos
                ? std::string::npos
                : tc_src.find("prompt = build_final_prompt(cur, completion_form", first_entry_check);
            const size_t retry_label = tc_src.find("retry_same_rung:");
            const size_t early_deadline = retry_label == std::string::npos
                ? std::string::npos
                : tc_src.find("rung1_aborted_echo = false;\n"
                              "    // R2-03 (261203_0001 fix round 2): reject a late retry before prompt\n"
                              "    // build/tokenize/decode or sampler work. Reuse the existing timeout-shaped\n"
                              "    // nullopt + exhaustion latch; no new wire or cancellation semantics.\n"
                              "    if (whole_request_deadline.has_value() &&\n"
                              "        std::chrono::steady_clock::now() >= *whole_request_deadline) {\n"
                              "        return decode_wall_clock_timeout();\n"
                              "    }", retry_label);
            const size_t attempt_prompt = early_deadline == std::string::npos
                ? std::string::npos
                : tc_src.find("prompt = build_final_prompt(cur, completion_form", early_deadline);
            TEST_CHECK(lambda_entry != std::string::npos && first_entry_check != std::string::npos &&
                           first_prompt != std::string::npos && first_entry_check < first_prompt &&
                           retry_label != std::string::npos && early_deadline != std::string::npos &&
                           attempt_prompt != std::string::npos && early_deadline < attempt_prompt,
                       "R2-03 pin: first entry and late retries both enter the shared timeout return before prompt processing");

            // The shared timeout path sets the exhaustion latch and returns
            // the same nullopt shape as the between-token expiry arm.
            TEST_CHECK(tc_src.find("decode_wall_clock_exhausted_ = true;\n        return std::nullopt;") !=
                           std::string::npos,
                       "R2-03 pin: the shared timeout path sets the exhaustion latch and returns nullopt");

            // R2-04: /063 keeps the existing prefix and adds only the removed
            // byte count computed from the actual pre/post-strip sizes.
            TEST_CHECK(tc_src.find("const size_t pre_context_strip_size = trimmed_u8.size();") !=
                           std::string::npos &&
                       tc_src.find("const size_t stripped_bytes = pre_context_strip_size - trimmed_u8.size();") !=
                           std::string::npos &&
                       tc_src.find("(shape-only) removed_bytes=%zu\\n") != std::string::npos &&
                       tc_src.find("stripped_bytes);") != std::string::npos,
                       "R2-04 pin: /063 reports the actual removed-byte count as shape-only output");

            // FIX 2: the load leg reads the LOAD flag — EnsureLoaded's two
            // cancel checks and the progress-callback user_data both route
            // through it, while the decode loop keeps the REQ-R16 cancel_flag.
            std::size_t load_checks = 0;
            for (std::size_t pos = 0;
                 (pos = tc_src.find("LoadCancelRequested()", pos)) != std::string::npos;
                 pos += 21) {
                ++load_checks;
            }
            TEST_CHECK(load_checks >= 2,
                       "REQ-051 U-1 pin: EnsureLoaded consults the load flag (pre-load + post-failure)");
            TEST_CHECK(tc_src.find("static_cast<const void*>(EffectiveLoadCancelFlag())") !=
                           std::string::npos,
                       "REQ-051 U-1 pin: the load-progress callback is wired to the effective load flag");
            TEST_CHECK(tc_src.find("ENGINE/Translate/032") != std::string::npos,
                       "REQ-051 U-1 pin: the decode loop still honors the REQ-R16 cancel flag");
        }
    }

    // ---- (d) structural pins: ggml_translate_worker.cpp ---------------------
    const std::filesystem::path worker_path = ResolveRepoFile(L"src\\ggml_translate_worker.cpp");
    TEST_CHECK(!worker_path.empty(),
               "REQ-051 U-1: src/ggml_translate_worker.cpp located via ResolveRepoFile");
    if (!worker_path.empty()) {
        std::ifstream w_in(worker_path, std::ios::binary);
        TEST_CHECK(static_cast<bool>(w_in),
                   "REQ-051 U-1: ggml_translate_worker.cpp opened for reading");
        if (w_in) {
            const std::string w_src((std::istreambuf_iterator<char>(w_in)),
                                    std::istreambuf_iterator<char>());
            TEST_CHECK(!w_src.empty(), "REQ-051 U-1: ggml_translate_worker.cpp non-empty after read");

            // The abort path is byte-stable ...
            TEST_CHECK(w_src.find("const bool aborted = g_cancel.load(std::memory_order_acquire);") !=
                           std::string::npos,
                       "REQ-051 U-1 pin: the abort arm still reads g_cancel (unchanged)");
            // ... the wall-clock latch is consumed next to it ...
            TEST_CHECK(w_src.find("engine->decode_wall_clock_exhausted()") != std::string::npos,
                       "REQ-051 U-1 pin: the worker reads the engine's wall-clock latch");
            const size_t route_pos = w_src.find("aborted || decode_wall_clock_exhausted");
            TEST_CHECK(route_pos != std::string::npos,
                       "REQ-051 U-1 pin: the exhausted decode joins the abort arm");
            // ... and the shared arm answers the EXISTING wire code "timeout"
            // (no new frame shape; the frozen client classifies it transient).
            if (route_pos != std::string::npos) {
                const size_t arm_end = w_src.find("model_missing", route_pos);
                const std::string arm = w_src.substr(
                    route_pos, arm_end == std::string::npos ? std::string::npos : arm_end - route_pos);
                TEST_CHECK(arm.find("ev.code = \"timeout\";") != std::string::npos,
                           "REQ-051 U-1 pin: the joined arm answers the existing \"timeout\" code");
            }

            // FIX 2: the worker pins the engine's load flag to the never-set
            // atomic so a started load always finishes.
            TEST_CHECK(w_src.find("std::atomic<bool> g_never_cancel_load{false};") !=
                           std::string::npos,
                       "REQ-051 U-1 pin: the never-set load atomic exists");
            TEST_CHECK(w_src.find("engine->load_cancel_flag = &g_never_cancel_load;") !=
                           std::string::npos,
                       "REQ-051 U-1 pin: the worker wires load_cancel_flag to the never-set atomic");
        }
    }

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] REQ-051 U-1 decode budget + load-cancel semantics passed." << std::endl;
    } else {
        std::cout << "[FAIL] REQ-051 U-1 decode budget + load-cancel semantics: "
                  << (g_failed_count - failures_before) << " check(s) failed." << std::endl;
    }
}
