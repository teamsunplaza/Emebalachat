// ---------------------------------------------------------------------------
// 261209_0001 (v0.10.13 blocker, debug-specialist implementation unit) - the
// TRAILING ORPHAN CONTEXT CLOSER.
//
// CEO report: after keyboard-typing translation the answer can end in a literal
// "</context>" ("Now there are 3 days left in the token plan. Bye! Token Plan!"
// -> "... </context>"). Diagnosis (same session,
// debug-specialist-report-alibabacloudqwen38flash.md): the literal is emitted by
// the context_v1 fragment builder (src/translation_context.hpp), Hy-MT3 echoes
// it, and the ONLY defence - StripLeakedContextBlocks - is documented,
// implemented and pinned as LEADING-complete-pair-only, so a TAIL orphan closer
// passed every gate and reached the user's clipboard (that report's probe cases
// A1/A2/A4/A7 are exactly the RED baselines of sections 1-3 and 7 below).
//
// Fix: a SIBLING pure helper, StripTrailingContextClosers
// (Emebala_engine/src/engine_core/translation_common.cpp), armed ONLY where a
// request context was actually injected, wired AFTER the existing context and
// chunk-scaffold cleanup and BEFORE the colon cleanup / rung1_empty read, with
// shape-only diagnostics 068 (context arm) and 069 (chunk co-leak arm). The
// leading function's contract is NOT widened (the 261205_0001 F-03 lesson), no
// request byte changes, no new stop token, no app/clipboard sanitizer.
//
// Coverage:
//   (1)  the CEO shape                          (2)  whitespace / NBSP / U+3000
//   (3)  repeated + mixed terminal runs          (4)  embedded closers untouched
//   (5)  source-carried literal preserved        (6)  no-context byte-identity
//   (7)  marker-only -> empty (rung1_empty)      (8)  leading pairs + pipeline order
//   (9)  near-match tags preserved              (10)  idempotence + out-param
//   (11) chunk co-leak end-to-end               (12)  engine SOURCE pins (no drift)
//   (13) real clipboard round-trip (skip-safe)
//
// Self-contained: no main(); pure translation_common.hpp surface plus the
// runner's own ResolveRepoFile / TEST_CHECK / RunClipboardLiveCheck. Registered
// in main() directly after TestMt3FinalFix() (same WS1/MT3 decode-gate cluster).
// There is no command-line tag filter in this runner, so the suite prints its
// own "[RUN]/[PASS] Testing trailing orphan context closer 261209_0001" markers
// and every check message carries the "261209 CT" prefix for log extraction.
// ---------------------------------------------------------------------------

namespace ct261209 {

// Mirror of the production sequence inside the 063 arm: the leading pair
// stripper first, then the NEW tail pass, both under the injection gate. The
// behavioural cases drive this helper so they exercise exactly the order the
// ladder uses, not a re-imagined one.
inline std::string ArmPipeline(const std::string& in, std::string_view source,
                               bool context_injected) {
    std::string text = in;
    if (!context_injected) {
        return text; // the whole arm is gated: a non-injected request is untouched
    }
    StripLeakedContextBlocks(text, source);
    StripTrailingContextClosers(text, source);
    return text;
}

} // namespace ct261209

void Test261209ContextTail() {
    std::cout << "[RUN] Testing trailing orphan context closer 261209_0001..." << std::endl;
    const int failures_before = g_failed_count;
    const int checks_before = g_test_count;

    // The CEO repro verbatim (English source -> Korean target). The answer
    // string carries NO angle bracket of its own, so every closer below is
    // provably protocol residue rather than translated user markup.
    const std::string ceo_src =
        "Now there are 3 days left in the token plan. Bye! Token Plan!";
    const std::string ans =
        ToUtf8(L"토큰 계획은 3일만 남았습니다. 안녕! 토큰 플랜!");

    // =====================================================================
    // (0) fixture sanity: the answer itself has no tag-shaped byte.
    // =====================================================================
    TEST_CHECK(ans.find('<') == std::string::npos && ans.find('>') == std::string::npos &&
                   !ans.empty(),
               "261209 CT0: the pinned answer carries no angle bracket");

    // =====================================================================
    // (1) THE CEO SHAPE - RED before the fix (probe A1), GREEN after.
    // =====================================================================
    {
        TEST_CHECK(ct261209::ArmPipeline(ans + "</context>", ceo_src, true) == ans,
                   "261209 CT1: trailing </context> after a translated answer is removed");
        std::string direct = ans + "</context>";
        std::size_t removed = 0;
        const bool changed = StripTrailingContextClosers(direct, ceo_src, &removed);
        TEST_CHECK(changed && direct == ans && removed == 10,
                   "261209 CT1b: the helper reports exactly the 10-byte closer it erased");
        // The CEO case through the FULL arm, incl. the leading stripper first.
        TEST_CHECK(ct261209::ArmPipeline(ans + "</context>", ceo_src, true).size() == ans.size(),
                   "261209 CT1c: the cleaned length equals the answer length (no content lost)");
    }

    // =====================================================================
    // (2) whitespace-separated closers. Same ASCII + NBSP(U+00A0) +
    //     IDEOGRAPHIC SPACE(U+3000) set the sibling uses (261203_0001 M1-12),
    //     read from the tail: a residue must not hide behind a non-ASCII space.
    //     The separator whitespace goes WITH the closer (never "answer ").
    // =====================================================================
    {
        for (const char* ws : {" ", "  ", "\t", "\r\n", " \n ", "\n"}) {
            TEST_CHECK(ct261209::ArmPipeline(ans + ws + "</context>", ceo_src, true) == ans,
                       "261209 CT2: trailing closer after ASCII whitespace is removed with its separator");
        }
        TEST_CHECK(ct261209::ArmPipeline(ans + "\xC2\xA0</context>", ceo_src, true) == ans,
                   "261209 CT2b: an NBSP-prefixed trailing closer is removed");
        TEST_CHECK(ct261209::ArmPipeline(ans + "\xE3\x80\x80</context>", ceo_src, true) == ans,
                   "261209 CT2c: an IDEOGRAPHIC-SPACE-prefixed trailing closer is removed");
        TEST_CHECK(ct261209::ArmPipeline(ans + "</context>  \n", ceo_src, true) == ans,
                   "261209 CT2d: whitespace AFTER the closer goes with it");
        TEST_CHECK(ct261209::ArmPipeline(ans + " \xC2\xA0</context>\xE3\x80\x80 ", ceo_src, true) == ans,
                   "261209 CT2e: mixed ASCII/non-ASCII padding collapses in one pass");
    }

    // =====================================================================
    // (3) repeated and mixed terminal runs (both tags, case-insensitive,
    //     inside the bounded tail run)
    // =====================================================================
    {
        TEST_CHECK(ct261209::ArmPipeline(ans + "</context></context>", ceo_src, true) == ans,
                   "261209 CT3: a doubled trailing closer collapses (probe A4)");
        TEST_CHECK(ct261209::ArmPipeline(ans + "</context></context></context>", ceo_src, true) == ans,
                   "261209 CT3b: a triple trailing run collapses");
        TEST_CHECK(ct261209::ArmPipeline(ans + "</context>\n</context_translation>", ceo_src, true) == ans,
                   "261209 CT3c: a mixed closer/newline/closer run collapses");
        TEST_CHECK(ct261209::ArmPipeline(ans + "</context_translation>", ceo_src, true) == ans,
                   "261209 CT3d: the trailing </context_translation> orphan is removed too");
        TEST_CHECK(ct261209::ArmPipeline(ans + "</CONTEXT>", ceo_src, true) == ans,
                   "261209 CT3e: ASCII case variants match, like every other tag test in this file");
        TEST_CHECK(ct261209::ArmPipeline(ans + "</Context_Translation>", ceo_src, true) == ans,
                   "261209 CT3f: mixed-case context_translation closer is removed");
        std::string storm = ans;
        for (int i = 0; i < 12; ++i) storm += "</context>";
        TEST_CHECK(ct261209::ArmPipeline(storm, ceo_src, true) == ans,
                   "261209 CT3g: a 12-closer storm collapses (cap is above any observed echo)");
        std::string over_cap = ans;
        for (int i = 0; i < 12; ++i) over_cap += "</context";  // malformed: never a closer
        TEST_CHECK(ct261209::ArmPipeline(over_cap, ceo_src, true) == over_cap,
                   "261209 CT3h: a malformed closer run is never residue");
    }

    // =====================================================================
    // (4) embedded / mid-answer closers are NEVER touched (content privacy,
    //     the same rule the sibling pins at ws1_gates_tests.inc "mid-answer
    //     tags are unchanged").
    // =====================================================================
    {
        TEST_CHECK(ct261209::ArmPipeline("Hello </context> world", ceo_src, true) ==
                       "Hello </context> world",
                   "261209 CT4: a mid-answer closer is content and survives");
        TEST_CHECK(ct261209::ArmPipeline(ans + "</context> and then more text", ceo_src, true) ==
                       ans + "</context> and then more text",
                   "261209 CT4b: a closer followed by real text is not a tail and survives");
        TEST_CHECK(ct261209::ArmPipeline("The plan note says </context> inline.", ceo_src, true) ==
                       "The plan note says </context> inline.",
                   "261209 CT4c: an in-sentence quoted literal survives");
        TEST_CHECK(ct261209::ArmPipeline("</context>" + ans, ceo_src, true) == "</context>" + ans,
                   "261209 CT4d: a LEADING orphan closer (no pair, not a tail) is untouched - the sibling owns leading, and it only owns pairs");
    }

    // =====================================================================
    // (5) source-literal preservation (stop condition 1), per tag.
    // =====================================================================
    {
        const std::string src_with = "please translate " + ceo_src + " and keep </context>";
        TEST_CHECK(ct261209::ArmPipeline(ans + "</context>", src_with, true) == ans + "</context>",
                   "261209 CT5: a source carrying the closer literal disables the </context> strip");
        TEST_CHECK(ct261209::ArmPipeline(ans + "</context_translation>", src_with, true) == ans,
                   "261209 CT5b: the source guard is per-tag (the other closer still strips)");
        const std::string src_tr = "html fragment with </context_translation> inside";
        TEST_CHECK(ct261209::ArmPipeline(ans + "</context_translation>", src_tr, true) ==
                       ans + "</context_translation>",
                   "261209 CT5c: a source carrying the context_translation closer preserves it");
        TEST_CHECK(ct261209::ArmPipeline(ans + "</context>", "keep the </CONTEXT> token please", true) ==
                       ans + "</context>",
                   "261209 CT5d: the source guard folds case too");
    }

    // =====================================================================
    // (6) no-context requests stay byte-identical (stop condition 4). The
    //     behavioural no-op is asserted here; the CALL-SITE gate is pinned in
    //     section 12 (the arm's own text, not a guess).
    // =====================================================================
    {
        TEST_CHECK(ct261209::ArmPipeline(ans + "</context>", ceo_src, false) == ans + "</context>",
                   "261209 CT6: with no injected context the answer ships untouched (probe D1)");
        TEST_CHECK(ct261209::ArmPipeline("</context>", ceo_src, false) == "</context>",
                   "261209 CT6b: a marker-only answer also ships untouched when no context was sent");
        TEST_CHECK(ct261209::ArmPipeline("<context>a</context> Hi", ceo_src, false) ==
                       "<context>a</context> Hi",
                   "261209 CT6c: the leading stripper is equally gated (pre-existing contract)");
    }

    // =====================================================================
    // (7) marker-only output collapses to EMPTY on purpose: it then hits the
    //     existing rung1_empty read (completion-form retry -> engine_failed)
    //     instead of pasting a line of protocol noise (probe A7).
    // =====================================================================
    {
        TEST_CHECK(ct261209::ArmPipeline("</context>", ceo_src, true).empty(),
                   "261209 CT7: a marker-only answer collapses to empty (rung1_empty path)");
        TEST_CHECK(ct261209::ArmPipeline("  \n</context>  ", ceo_src, true).empty(),
                   "261209 CT7b: a whitespace-wrapped marker-only answer collapses to empty");
        TEST_CHECK(ct261209::ArmPipeline("</context_translation>", ceo_src, true).empty(),
                   "261209 CT7c: the other tag collapses the same way");
        TEST_CHECK(ct261209::ArmPipeline("</context></context>", ceo_src, true).empty(),
                   "261209 CT7d: a doubled bare-marker answer collapses to empty");
        TEST_CHECK(ct261209::ArmPipeline("", ceo_src, true).empty(),
                   "261209 CT7e: empty input is a clean no-op (the error/empty-output case)");
    }

    // =====================================================================
    // (8) the leading-pair sibling keeps its exact contract, and the arm order
    //     (leading first, tail second) resolves both shapes in one answer.
    //     Plus the deliberate safety consequence: a COMPLETE trailing pair is
    //     never half-erased.
    // =====================================================================
    {
        std::string text = "<context>a</context> <context_translation>b</context_translation> Hi";
        TEST_CHECK(StripLeakedContextBlocks(text, "world") && text == "Hi",
                   "261209 CT8: leading pair strip unchanged (sibling contract intact, incl. its separator skip)");
        TEST_CHECK(ct261209::ArmPipeline(
                       "<context>a</context> <context_translation>b</context_translation>" + ans,
                       ceo_src, true) == ans,
                   "261209 CT8b: leading pairs strip and the clean answer is kept");
        TEST_CHECK(ct261209::ArmPipeline("<context>a</context> " + ans + "</context>", ceo_src, true) == ans,
                   "261209 CT8c: a leading pair AND a trailing orphan in one answer both clear");
        TEST_CHECK(ct261209::ArmPipeline("answer <context>a</context>", ceo_src, true) ==
                       "answer <context>a</context>",
                   "261209 CT8d: a complete trailing pair is preserved, never half-erased (F-01 doctrine)");
        TEST_CHECK(ct261209::ArmPipeline("answer <context_translation>x</context>", ceo_src, true) ==
                       "answer <context_translation>x</context>",
                   "261209 CT8e: the mixed opener/closer tail is preserved (tag-agnostic orphan guard)");
        TEST_CHECK(ct261209::ArmPipeline("answer <context>", ceo_src, true) == "answer <context>",
                   "261209 CT8f: a trailing opener with no closer is untouched");
        // A LEADING opener with the closer at the tail IS a complete pair, which
        // the sibling strips (that is its documented contract); the answer then
        // collapses to empty and takes the rung1_empty degradation. Pinning it
        // here so the two functions' boundary stays exactly where it is today.
        TEST_CHECK(ct261209::ArmPipeline("<context>" + ans + "</context>", ceo_src, true).empty(),
                   "261209 CT8g: a leading opener + tail closer is a COMPLETE pair -> the sibling strips it whole (never half-erased)");
    }

    // =====================================================================
    // (9) near-match tags: exactness only. No fuzzy match, no attribute, no
    //     fullwidth, no spaced tag, no longer/shorter name.
    // =====================================================================
    {
        TEST_CHECK(ct261209::ArmPipeline("answer <contextual>a</contextual>", ceo_src, true) ==
                       "answer <contextual>a</contextual>",
                   "261209 CT9: the near-tag <contextual> pair is content");
        TEST_CHECK(ct261209::ArmPipeline("answer \xEF\xBC\x9C\xE3\x83\x84""context\xEF\xBC\x8F",
                                         ceo_src, true) ==
                       "answer \xEF\xBC\x9C\xE3\x83\x84""context\xEF\xBC\x8F",
                   "261209 CT9b: the fullwidth neutralized form (input sanitizer output) is never stripped");
        TEST_CHECK(ct261209::ArmPipeline("answer < /context >", ceo_src, true) == "answer < /context >",
                   "261209 CT9c: a spaced near-match is not an exact tag");
        TEST_CHECK(ct261209::ArmPipeline("answer </contextx>", ceo_src, true) == "answer </contextx>",
                   "261209 CT9d: a longer tag name is not a closer");
        TEST_CHECK(ct261209::ArmPipeline("answer </contex>", ceo_src, true) == "answer </contex>",
                   "261209 CT9e: a truncated closer is not a closer");
        TEST_CHECK(ct261209::ArmPipeline("answer context/>", ceo_src, true) == "answer context/>",
                   "261209 CT9f: reordered punctuation never matches");
        TEST_CHECK(ct261209::ArmPipeline("answer </context_translation", ceo_src, true) ==
                       "answer </context_translation",
                   "261209 CT9g: an unterminated closer is not a closer");
        TEST_CHECK(ct261209::ArmPipeline("answer <context id=\"x\"></context>", ceo_src, true) ==
                       "answer <context id=\"x\"></context>",
                   "261209 CT9h: an attributed pair is content (complete pair, preserved whole)");
    }

    // =====================================================================
    // (10) idempotence + the shape-only out-param.
    // =====================================================================
    {
        const std::string once = ct261209::ArmPipeline(ans + "</context>", ceo_src, true);
        const std::string twice = ct261209::ArmPipeline(once, ceo_src, true);
        TEST_CHECK(once == twice && twice == ans, "261209 CT10: the arm is idempotent");
        std::string text = ans + "</context></context>";
        std::size_t r1 = 0;
        const bool c1 = StripTrailingContextClosers(text, ceo_src, &r1);
        std::size_t r2 = 99;
        const bool c2 = StripTrailingContextClosers(text, ceo_src, &r2);
        TEST_CHECK(c1 && r1 == 20 && !c2 && r2 == 0,
                   "261209 CT10b: the out-param counts once and is zeroed on a no-op");
        const std::string untouched = "nothing to see here";
        std::string copy = untouched;
        TEST_CHECK(!StripTrailingContextClosers(copy, ceo_src) && copy == untouched,
                   "261209 CT10c: an ordinary answer is byte-identical (probe C1 shape)");
        std::string null_ok = ans + "</context>";
        TEST_CHECK(StripTrailingContextClosers(null_ok, ceo_src) && null_ok == ans,
                   "261209 CT10d: the defaulted out-param is optional");
    }

    // =====================================================================
    // (11) the chunk co-leak end-to-end. The prompt splices the request context
    //      into the user text and THEN prepends the scaffold, so the echo reads
    //      "[scaffold][context]answer</context>": the sequence helper owns the
    //      first two, the new 069 pass owns the tail.
    // =====================================================================
    {
        const std::string scaffold =
            "<<<PREVIOUS SOURCE (read-only context, do not translate again):\n"
            "prev body\n>>>\n\n";
        std::string text = scaffold + "<context>x</context>" + ans + "</context>";
        const auto outcome = V107StripChunkScaffoldThenContext(text, ceo_src, true);
        TEST_CHECK(outcome.scaffold_stripped && outcome.context_stripped &&
                       text == ans + "</context>",
                   "261209 CT11a: the sequence helper clears the scaffold and the leading pair (pre-existing)");
        std::size_t tail_removed = 0;
        const bool tail_changed = StripTrailingContextClosers(text, ceo_src, &tail_removed);
        TEST_CHECK(tail_changed && text == ans && tail_removed == 10,
                   "261209 CT11b: the closer the co-leak leaves at the TAIL clears after the sequence pass");
        std::string code = "if (a >>> b) return;";
        const auto inert = V107StripChunkScaffoldThenContext(code, ceo_src, true);
        TEST_CHECK(!inert.scaffold_stripped && code == "if (a >>> b) return;",
                   "261209 CT11c: with no leading scaffold the sequence helper is inert (control)");
    }

    // =====================================================================
    // (12) engine SOURCE pins: the byte-pinned statements still resolve, the
    //      new sites sit in the right window, and none of the prohibited shapes
    //      (widened pair table, opener-only erase, content-logging diagnostic,
    //      request-side change, sampler constraint) was introduced. This is the
    //      section that keeps the MT3/WS1 pin suites honest about what the fix
    //      did NOT do. Read-only scans of the engine repo file, the established
    //      ResolveRepoFile idiom (EMEBALA_ENGINE_REPO_DIR fallback base).
    // =====================================================================
    {
        const std::filesystem::path tc_path =
            ResolveRepoFile(L"src\\engine_core\\translation_common.cpp");
        if (tc_path.empty()) {
            std::cout << "[SKIP] translation_common.cpp not resolvable; 261209 wiring pins skipped"
                      << std::endl;
        } else {
            std::ifstream in(tc_path, std::ios::binary);
            std::stringstream ss;
            ss << in.rdbuf();
            const std::string src = ss.str();
            auto count_occurrences = [](const std::string& hay, const std::string& needle) {
                size_t count = 0, pos = 0;
                while ((pos = hay.find(needle, pos)) != std::string::npos) {
                    ++count;
                    pos += needle.size();
                }
                return count;
            };
            // --- the byte-pinned pre-existing arm is UNTOUCHED (063 + MT3 F2) ---
            TEST_CHECK(count_occurrences(src, "StripLeakedContextBlocks(") == 3 &&
                           count_occurrences(src, "StripLeakedContextBlocks(trimmed_u8, src_u8)") == 1 &&
                           count_occurrences(src, "StripLeakedContextBlocks(text, source)") == 1 &&
                           src.find("if (!request_context_w.empty() && StripLeakedContextBlocks(trimmed_u8, src_u8))") !=
                               std::string::npos,
                       "261209 CT12: the pinned context arm is byte-intact (definition + arm + co-leak re-pass)");
            // --- pair table NOT widened (the F-03 rule) ---
            const size_t tbl = src.find("static constexpr std::string_view kContextBlocks[][2] = {");
            const size_t tbl_end = tbl == std::string::npos ? std::string::npos : src.find("};", tbl);
            const std::string table =
                (tbl != std::string::npos && tbl_end != std::string::npos)
                    ? src.substr(tbl, tbl_end - tbl) : std::string("##");
            TEST_CHECK(count_occurrences(table, "{\"") == 2 &&
                           table.find("<<<") == std::string::npos && table.find(">>>") == std::string::npos,
                       "261209 CT12b: kContextBlocks still carries exactly the two XML pairs (F-03 stays closed)");
            // --- the new sibling: one definition, exactly two gated call sites ---
            TEST_CHECK(count_occurrences(src, "bool StripTrailingContextClosers(std::string& text") == 1 &&
                           count_occurrences(src, "StripTrailingContextClosers(trimmed_u8, src_u8,") == 2,
                       "261209 CT12c: the tail helper has one definition and exactly two call sites");
            const size_t role = src.find("StripLeadingRoleHeader(trimmed_u8");
            const size_t ctx_arm = src.find(
                "if (!request_context_w.empty() && StripLeakedContextBlocks(trimmed_u8, src_u8))");
            const size_t tail_068 = src.find("StripTrailingContextClosers(trimmed_u8, src_u8,", ctx_arm);
            const size_t colon = src.find("ShouldStripLeadingColon(trimmed_u8, src_u8)");
            const size_t empty_read = src.find("const bool rung1_empty = trimmed_u8.empty();");
            TEST_CHECK(role != std::string::npos && ctx_arm != std::string::npos &&
                           tail_068 != std::string::npos && colon != std::string::npos &&
                           empty_read != std::string::npos && role < ctx_arm &&
                           ctx_arm < tail_068 && tail_068 < colon && colon < empty_read,
                       "261209 CT12d: the 068 tail pass runs after the context arm, before the colon cleanup and the rung1_empty read");
            // 069 sits INSIDE the scaffold arm, after the 067 fail-closed guard,
            // under the injection gate, and still before acceptance.
            const size_t arm = src.find("if (!completion_form && !prev_chunk_context.empty()) {");
            const size_t guard = src.find("if (V107LeadingScaffoldUnclosed(trimmed_u8, src_u8)) {", arm);
            const size_t tail_069 = src.find("StripTrailingContextClosers(trimmed_u8, src_u8,", guard);
            const size_t gate_069 = tail_069 == std::string::npos
                                        ? std::string::npos
                                        : src.rfind("if (!request_context_w.empty()) {", tail_069);
            TEST_CHECK(arm != std::string::npos && guard != std::string::npos &&
                           tail_069 != std::string::npos && gate_069 != std::string::npos &&
                           gate_069 > guard && tail_069 > gate_069 && tail_069 < colon,
                       "261209 CT12e: the 069 co-leak tail pass runs after the fail-closed guard, under the injection gate, before acceptance");
            // The pre-existing scaffold-arm gate still carries NO
            // request_context_w disjunct (the F-03 property).
            const size_t seq_call = src.find("V107StripChunkScaffoldThenContext(", arm);
            TEST_CHECK(seq_call != std::string::npos &&
                           src.substr(arm, seq_call - arm).find("request_context_w") == std::string::npos,
                       "261209 CT12f: the scaffold arm keeps its prev-only gate");
            // --- no prohibited erase shape was introduced ---
            TEST_CHECK(count_occurrences(src, "text.erase(0, leading + cursor);") == 2 &&
                           src.find("trimmed_u8.erase(0, leading") == std::string::npos &&
                           src.find("erase(0, leading + open") == std::string::npos,
                       "261209 CT12g: no opener-only / leading erase exists (F-01 doctrine holds)");
            // --- diagnostics: one per id, 068/069 new, no collision ---
            TEST_CHECK(count_occurrences(src, "ENGINE/Translate/063:") == 1 &&
                           count_occurrences(src, "ENGINE/Translate/064:") == 1 &&
                           count_occurrences(src, "ENGINE/Translate/065:") == 1 &&
                           count_occurrences(src, "ENGINE/Translate/066:") == 1 &&
                           count_occurrences(src, "ENGINE/Translate/067:") == 1 &&
                           count_occurrences(src, "ENGINE/Translate/068:") == 1 &&
                           count_occurrences(src, "ENGINE/Translate/069:") == 1 &&
                           src.find("ENGINE/Translate/070:") == std::string::npos,
                       "261209 CT12h: one diagnostic per site; 068/069 are new, unique and contiguous");
            // Both new lines are SHAPE-ONLY: byte counts (+ the rung label for
            // 068), never a text or source print (%.NNs / %.*s / out="%s").
            const size_t d68 = src.find("ENGINE/Translate/068:");
            const size_t d69 = src.find("ENGINE/Translate/069:");
            const std::string line68 = src.substr(d68, src.find('\n', d68) - d68);
            const std::string line69 = src.substr(d69, src.find('\n', d69) - d69);
            TEST_CHECK(line68.find("(shape-only) removed_bytes=%zu") != std::string::npos &&
                           line69.find("(shape-only) removed_bytes=%zu") != std::string::npos &&
                           line68.find("%.") == std::string::npos &&
                           line69.find("%.") == std::string::npos &&
                           line69.find("%s") == std::string::npos,
                       "261209 CT12i: 068/069 print byte counts only (069 prints nothing variable)");
            // --- request-side invariants: NOT one prompt byte changed ---
            TEST_CHECK(src.find("u8 = ToUtf8(request_context_w) + \"\\n\" + u8;") != std::string::npos &&
                           count_occurrences(src, "request_context_w = ScrubControlTokenTexts(") == 1,
                       "261209 CT12j: the request-context splice/scrub are byte-identical (no request-signature change)");
            // 261209_0001 R-05: `!= npos`, not `> 0` - npos is SIZE_MAX, so the
            // old `> 0` clause passed even when the needle was absent.
            TEST_CHECK(src.find("grammar") == std::string::npos &&
                           src.find("llama_sampler_init_") != std::string::npos &&
                           count_occurrences(src, "llama_sampler_init_greedy()") == 2,
                       "261209 CT12k: no grammar/constraint sampler was added (no new stop mechanism at generation)");
            TEST_CHECK(count_occurrences(src, "if (llama_vocab_is_eog(vocab, token)") == 1,
                       "261209 CT12l: the decode-loop stop disjuncts are unchanged (no new stop token)");
        }
        const std::filesystem::path hpp_path =
            ResolveRepoFile(L"src\\engine_core\\translation_common.hpp");
        if (hpp_path.empty()) {
            std::cout << "[SKIP] translation_common.hpp not resolvable; 261209 contract pins skipped"
                      << std::endl;
        } else {
            std::ifstream hin(hpp_path, std::ios::binary);
            std::stringstream hss;
            hss << hin.rdbuf();
            const std::string hsrc = hss.str();
            TEST_CHECK(hsrc.find("bool StripTrailingContextClosers(std::string& text, std::string_view source,") !=
                           std::string::npos,
                       "261209 CT12m: the tail helper is declared in the contract header");
            const size_t ctx_decl = hsrc.find("bool StripLeakedContextBlocks(");
            const size_t tail_decl = hsrc.find("bool StripTrailingContextClosers(");
            // Bounded by the PRECEDING declaration's semicolon, mirroring the
            // MT3 F2-C3 pin: the region is the leading function's OWN comment
            // block, so it must not contain any declaration of its own.
            const size_t prev_decl_end =
                hsrc.find(';', hsrc.find("bool StripLeadingChunkScaffold(")) + 1;
            const std::string ctx_contract =
                (prev_decl_end > 1 && prev_decl_end < ctx_decl)
                    ? hsrc.substr(prev_decl_end, ctx_decl - prev_decl_end)
                    : std::string("##");
            TEST_CHECK(ctx_contract.find("EXACTLY those") != std::string::npos &&
                           ctx_contract.find("leading") != std::string::npos &&
                           ctx_contract.find("bool ") == std::string::npos,
                       "261209 CT12n: the leading-only contract is restated, not weakened, with no declaration smuggled in");
            TEST_CHECK(tail_decl > ctx_decl &&
                           hsrc.compare(tail_decl,
                                        std::string("bool StripTrailingContextClosers(").size(),
                                        "bool StripTrailingContextClosers(") == 0,
                       "261209 CT12o: the tail sibling is declared AFTER the leading function (own contract, own block)");
        }
    }

    // =====================================================================
    // (13) clipboard round-trip through the REAL paste seam (hops 15-17 of the
    //      traced path): the CLEANED text is what SetClipboardText writes and
    //      GetClipboardText reads back. Uses the runner's own contention-
    //      tolerant wrapper, so a foreign clipboard writer SKIPS the assertion
    //      instead of failing it (no synthetic input, no visible window).
    // =====================================================================
    {
        const std::string residue = ans + "</context></context_translation>";
        const std::string cleaned = ct261209::ArmPipeline(residue, ceo_src, true);
        TEST_CHECK(cleaned == ans, "261209 CT13pre: the mixed residue cleans before the paste seam");
        const std::wstring wide = ToUtf16(cleaned);
        const char* skip_reason = nullptr;
        RunClipboardLiveCheck(
            "261209 context-tail clipboard round-trip",
            [&]() -> bool {
                if (wide.empty()) return false;
                if (!SetClipboardText(wide)) return false;
                const DWORD own_seq = ::GetClipboardSequenceNumber();
                const std::wstring readback = GetClipboardText();
                if (::GetClipboardSequenceNumber() != own_seq) return false;
                TEST_CHECK(readback == wide,
                           "261209 CT13a: the clipboard round-trips the cleaned text exactly");
                TEST_CHECK(readback.find(L"</context>") == std::wstring::npos &&
                               readback.find(L"</context_translation>") == std::wstring::npos,
                           "261209 CT13b: no protocol closer survives the clipboard round-trip");
                TEST_CHECK(ToUtf8(readback) == ans,
                           "261209 CT13c: the round-tripped bytes are the answer bytes, unchanged");
                return true;
            },
            &skip_reason);
    }

    // =====================================================================
    // (14) OPTIONAL LIVE DECODE PROOF (261209_0001). Opt-in exactly like the
    //      runner's existing live-LLM block (EMEBALA_MODEL_PATH / repo
    //      models\\ copy): set EMEBALA_261209_LIVE=1 to load the real Hy-MT3
    //      GGUF through LocalInferenceEngine (the worker's own engine object,
    //      HAVE_LLAMA_CPP build) and issue the CEO request BOTH ways:
    //        (a) WITHOUT a context fragment  -> the frozen no-context prompt,
    //            which the fix must not touch at all (stop condition 4), and
    //        (b) WITH a real context_v1 fragment -> the injected path where the
    //            residue can appear, asserting no protocol closer reaches the
    //            caller. Headless console only: no window, no injected input,
    //            the model file is opened read-only by the engine itself.
    //      Without the env var the block prints [SKIP] and asserts nothing, so
    //      the default suite run stays deterministic and llama-light.
    // =====================================================================
    {
        char live_flag[8] = {0};
        const DWORD flag_len = ::GetEnvironmentVariableA(
            "EMEBALA_261209_LIVE", live_flag, static_cast<DWORD>(sizeof(live_flag)) - 1);
        std::string live_model;
        char env_model[4096] = {0};
        const DWORD env_len = ::GetEnvironmentVariableA(
            "EMEBALA_MODEL_PATH", env_model, static_cast<DWORD>(sizeof(env_model)) - 1);
        if (env_len > 0 && env_len < static_cast<DWORD>(sizeof(env_model)) - 1) {
            live_model = env_model;
        } else {
            live_model = ResolveRepoFile(L"models\\Hy-MT3-1.8B-Q8_0.gguf").string();
        }
        if (flag_len == 0 || std::string(live_flag) != "1" || live_model.empty() ||
            !std::filesystem::exists(live_model)) {
            std::cout << "[SKIP] 261209 live decode: set EMEBALA_261209_LIVE=1 with a reachable "
                         "Hy-MT3 GGUF (EMEBALA_MODEL_PATH) for the real-model proof."
                      << std::endl;
        } else {
            std::cout << "[RUN] 261209 live decode proof (Hy-MT3, context_v1 fragment)..."
                      << std::endl;
            emebalachat::LocalInferenceEngine engine;
            TEST_CHECK(engine.EnsureLoaded(live_model),
                       "261209 CT14: the live Hy-MT3 GGUF loads");
            const std::wstring ceo_w = ToUtf16(ceo_src);
            // (a) control: NO fragment -> the frozen prompt; nothing may change.
            const std::wstring plain =
                engine.Translate(ceo_w, "KO", "EN", live_model);
            TEST_CHECK(!plain.empty(),
                       "261209 CT14a: the no-fragment live translation is non-empty");
            TEST_CHECK(plain.find(L"</context") == std::wstring::npos,
                       "261209 CT14a2: the no-fragment live output carries no protocol closer");
            // (b) the injected path: the real fragment shape the app builds.
            const std::wstring fragment =
                L"<context>How many days are left?</context>\n"
                L"<context_translation>며칠이 남았나요?</context_translation>";
            const std::wstring with_ctx =
                engine.Translate(ceo_w, "KO", "EN", live_model, 0.0f, 0.6f, 20, 1.0f,
                                 std::string_view{}, std::wstring_view{fragment},
                                 std::string_view{});
            TEST_CHECK(!with_ctx.empty(),
                       "261209 CT14b: the injected-context live translation is non-empty");
            TEST_CHECK(with_ctx.find(L"</context") == std::wstring::npos,
                       "261209 CT14b2: NO trailing/any context closer reaches the caller on the injected path");
            TEST_CHECK(with_ctx.find(L"<context") == std::wstring::npos,
                       "261209 CT14b3: no context opener leaks to the caller either");
            std::cout << "  [261209 LIVE] no-context='" << ToUtf8(plain) << "'" << std::endl;
            std::cout << "  [261209 LIVE] with-context='" << ToUtf8(with_ctx) << "'" << std::endl;
            engine.Unload();
        }
    }

    const int failures_in_suite = g_failed_count - failures_before;
    const int checks_in_suite = g_test_count - checks_before;
    std::cout << (failures_in_suite == 0 ? "[PASS] " : "[FAIL] ")
              << "261209_0001 trailing orphan context closer suite"
              << (failures_in_suite == 0 ? " completed." : " FAILED.")
              << " checks=" << checks_in_suite
              << " failures=" << failures_in_suite << std::endl;
}
