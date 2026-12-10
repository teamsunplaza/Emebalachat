// ---------------------------------------------------------------------------
// 261209_0001 v0.10.13 long-input release blocker - pure regression pins.
//
// The installed .r22 worker answered engine_failed on a 24,012-unit document
// made of 261 copies of ONE 88-unit paragraph. The decode is correct; the
// output-side repetition gates rejected the faithful repeated translation.
//
// This suite pins the BOUNDED REPETITION MIRROR (261209 fix):
//   * Rule A/Rule C accept a repeated output only when the SOURCE carries a
//     repetition at least as large (same line period; repeat count not
//     amplified). A unique source and an amplified output still reject.
//   * Rule B keeps its span floor and source guard; the guard is bounded by
//     the source's own run length (an output run longer than the source's is
//     amplification, not content).
//   * IsAmplifiedTinySourceOutput's laughter ceiling applies only to a
//     genuinely tiny repetition unit (period <= 4 code points or source <= 15
//     code points), never to a repeated paragraph.
//
// Self-contained: no main(); pure translation_common.hpp surface plus
// TEST_CHECK/g_failed_count from the runner. Wired as one call:
//     TestS261209LongRepetitionFix();
// ---------------------------------------------------------------------------

#include <filesystem>
#include <fstream>
#include <sstream>

namespace {

// The exact 88 UTF-16-unit Korean paragraph of the REQ-R01 fixture (the
// trailing ASCII space included). Kept as escapes so the file stays ASCII.
const wchar_t* const kS261209Para =
    L"\xC548\xB155\xD558\xC138\xC694, \xB9CC\xB098\xC11C \xBC18\xAC11\xC2B5\xB2C8\xB2E4. "
    L"\xC624\xB298 \xB0A0\xC528\xAC00 \xC544\xC8FC \xC88B\xC2B5\xB2C8\xB2E4. "
    L"\xBC88\xC5ED \xD14C\xC2A4\xD2B8\xB97C \xC704\xD55C \xAE34 \xBB38\xC7A5\xC744 "
    L"\xBC18\xBCF5\xD574\xC11C \xCC44\xC6C1\xB2C8\xB2E4. "
    L"\xAE30\xACC4 \xBC88\xC5ED \xD488\xC9C8 \xD655\xC778\xC744 \xC704\xD55C "
    L"\xBB38\xB2E8 \xAD6C\xC131\xC785\xB2C8\xB2E4. ";

// The shipped model's faithful one-paragraph answer (measured live).
const wchar_t* const kS261209Line =
    L"Hello, it's nice to meet you. The weather today is very good. We fill in long "
    L"sentences for translation testing by repeating them. This is paragraph structure "
    L"for verifying machine translation quality.";

std::wstring S261209Repeat(const std::wstring& unit, const std::wstring& sep, int n) {
    std::wstring out;
    for (int i = 0; i < n; ++i) {
        out += unit;
        out += sep;
    }
    return out;
}

} // namespace

void TestS261209LongRepetitionFix() {
    std::cout << "[RUN] Testing 261209 long-repetition bounded mirror..." << std::endl;
    const int failures_before = g_failed_count;
    const std::wstring para(kS261209Para);
    const std::wstring line(kS261209Line);

    // ---- N=2: below the repetition threshold; must stay accepted. ----
    {
        const std::wstring src2 = S261209Repeat(para, L"\r\n\r\n", 2);
        const std::wstring out2 = S261209Repeat(line, L"\r\n\r\n", 2);
        TEST_CHECK(!OutputHasRepetition(out2, src2),
                   "261209 N=2: two identical paragraphs are below the gate");
        TEST_CHECK(ClassifyTranslationOutput(out2, src2, "EN") == OutputRejectReason::None,
                   "261209 N=2: classifier accepts the faithful answer");
    }

    // ---- N=3 CRLF: the minimal failing boundary (276 units). ----
    const std::wstring src3 = S261209Repeat(para, L"\r\n\r\n", 3);
    const std::wstring out3 = S261209Repeat(line, L"\r\n\r\n", 3);
    std::cout << "  [S261209 N=3] outrep=" << (OutputHasRepetition(out3, src3) ? 1 : 0)
              << " amplify=" << (IsAmplifiedTinySourceOutput(out3, src3) ? 1 : 0)
              << " classify="
              << OutputRejectReasonName(ClassifyTranslationOutput(out3, src3, "EN"))
              << std::endl;
    TEST_CHECK(!OutputHasRepetition(out3, src3),
               "261209 N=3 CRLF: faithful repeated lines are source-mirrored content");
    TEST_CHECK(!IsAmplifiedTinySourceOutput(out3, src3),
               "261209 N=3 CRLF: a repeated paragraph is not a tiny laughter source");
    TEST_CHECK(ClassifyTranslationOutput(out3, src3, "EN") == OutputRejectReason::None,
               "261209 N=3 CRLF: classifier accepts the faithful answer");

    // ---- N=3 LF: CRLF/LF must behave identically. ----
    {
        const std::wstring src3_lf = S261209Repeat(para, L"\n\n", 3);
        const std::wstring out3_lf = S261209Repeat(line, L"\n\n", 3);
        TEST_CHECK(!OutputHasRepetition(out3_lf, src3_lf),
                   "261209 N=3 LF: same mirror applies with LF separators");
        TEST_CHECK(ClassifyTranslationOutput(out3_lf, src3_lf, "EN") ==
                       OutputRejectReason::None,
                   "261209 N=3 LF: classifier accepts the faithful answer");
    }

    // ---- N=13 (one full 1,196-unit chunk) and N=261 (the full fixture). ----
    {
        const std::wstring src13 = S261209Repeat(para, L"\r\n\r\n", 13);
        const std::wstring out13 = S261209Repeat(line, L"\r\n\r\n", 13);
        TEST_CHECK(!OutputHasRepetition(out13, src13),
                   "261209 N=13: a full chunk of repeated paragraphs is mirrored");
        TEST_CHECK(ClassifyTranslationOutput(out13, src13, "EN") == OutputRejectReason::None,
                   "261209 N=13: classifier accepts the faithful answer");
    }
    {
        // The shipped model adds ONE identical trailing line for a repeated
        // 13-paragraph chunk (measured 14/13); one line is a formatting
        // artifact, two are amplification.
        const std::wstring src13 = S261209Repeat(para, L"\r\n\r\n", 13);
        const std::wstring out14 = S261209Repeat(line, L"\r\n\r\n", 14);
        const std::wstring out15 = S261209Repeat(line, L"\r\n\r\n", 15);
        TEST_CHECK(!OutputHasRepetition(out14, src13),
                   "261209 N=13: one extra formatting line is not a loop");
        TEST_CHECK(OutputHasRepetition(out15, src13),
                   "261209 N=13: two extra lines are amplification and reject");
    }
    {
        // Qwen P1: the per-chunk +1 allowances must COMPOSE at the stitched
        // whole. 261 source paragraphs -> 21 chunks -> 21 formatting lines are
        // allowed; 282 is the exact boundary, 283 is amplification.
        const std::wstring src261 = S261209Repeat(para, L"\r\n\r\n", 261);
        const std::wstring out281 = S261209Repeat(line, L"\r\n\r\n", 281);
        const std::wstring out282 = S261209Repeat(line, L"\r\n\r\n", 282);
        const std::wstring out283 = S261209Repeat(line, L"\r\n\r\n", 283);
        TEST_CHECK(!OutputHasRepetitionStitched(out281, src261, 21),
                   "261209 Qwen P1: 281 lines for 261 paragraphs = 20 chunk lines, accepted");
        TEST_CHECK(!OutputHasRepetitionStitched(out282, src261, 21),
                   "261209 Qwen P1: 282 = source + 21 chunks, boundary accepted");
        TEST_CHECK(OutputHasRepetitionStitched(out283, src261, 21),
                   "261209 Qwen P1: 283 = +1 beyond the chunk allowance, rejected");
        // F6-03 both directions: the allowance is the EXECUTED count, not a
        // source-derived plan. 20 is one less than the executed 21; 1 is the
        // single-shot/per-chunk value.
        TEST_CHECK(!OutputHasRepetitionStitched(out281, src261, 20),
                   "261209 F6-03: 281 = source + 20, the lower boundary is accepted");
        TEST_CHECK(OutputHasRepetitionStitched(out282, src261, 20),
                   "261209 F6-03: 282 exceeds source + 20 and rejects");
        TEST_CHECK(OutputHasRepetitionStitched(out281, src261, 1),
                   "261209 F6-03: the single-shot allowance (1) rejects 281 for 261");
    }
    {
        // F6-01 cross-axis: a large source LINE-RUN must not license a
        // TOKEN-SUFFIX repetition. The source lines each have >64 tokens, so
        // the token-suffix shape sees no source repetition; the output's
        // 4-token period repeated 3x is therefore not mirrored and rejects.
        std::wstring cross_line;
        for (int i = 0; i < 70; ++i) {
            cross_line += L"w" + std::to_wstring(i) + L" ";
        }
        const std::wstring src_cross = S261209Repeat(cross_line, L"\n", 261);
        const std::wstring out_cross = L"A B C D A B C D A B C D";
        TEST_CHECK(OutputHasRepetition(out_cross, src_cross),
                   "261209 F6-01: line-run budget does not license a token-suffix repetition");
    }
    {
        // F6-03: the executed chunk count is the POST-FOLD vector size. A
        // foldable empty chunk makes the executed count 2, not the plan's 3.
        std::vector<TranslationChunk> plan = {
            {std::string("line A"), std::string("\n")},
            {std::string(""), std::string("\n\n")},
            {std::string("line B"), std::string()},
        };
        std::vector<std::wstring> texts;
        std::vector<std::wstring> delimiters;
        std::wstring leading;
        TEST_CHECK(V109BuildChunkSlices(plan, texts, delimiters, leading),
                   "261209 F6-03: foldable plan converts");
        TEST_CHECK(texts.size() == 2,
                   "261209 F6-03: the empty chunk folds, executed count is 2");
        const std::wstring src2 = S261209Repeat(para, L"\r\n\r\n", 2);
        const std::wstring out4 = S261209Repeat(line, L"\r\n\r\n", 4);
        TEST_CHECK(!OutputHasRepetitionStitched(out4, src2, texts.size()),
                   "261209 F6-03: executed count 2 allows the 2+2 boundary");
        TEST_CHECK(OutputHasRepetitionStitched(out4, src2, texts.size() - 1),
                   "261209 F6-03: one less than the executed count rejects 2+2");
    }
    {
        // F6-03/F6-08: a >1,200-unit SINGLE-SHOT source gets allowance 1, not
        // a re-derived 2. 4 lines = 3+1 accepts; 5 lines rejects.
        std::wstring long_line;
        for (int i = 0; i < 130; ++i) {
            long_line += L"s" + std::to_wstring(i) + L" ";
        }
        const std::wstring src_long = long_line + L"\n" + long_line + L"\n" + long_line;
        const std::wstring out4 = src_long + L"\n" + long_line;
        const std::wstring out5 = out4 + L"\n" + long_line;
        TEST_CHECK(!OutputHasRepetition(out4, src_long),
                   "261209 F6-03: long single-shot 3+1 accepts");
        TEST_CHECK(OutputHasRepetition(out5, src_long),
                   "261209 F6-03: long single-shot 3+2 rejects (allowance is 1)");
    }
    {
        // F6-04 both-sides over-window: 300 period-2 lines vs 600. The p>=2
        // window clamps both repeat counts to 128; the line-count ratio guard
        // must still reject the 2x expansion.
        std::wstring line_a, line_b;
        for (int i = 0; i < 70; ++i) {
            line_a += L"a" + std::to_wstring(i) + L" ";
            line_b += L"b" + std::to_wstring(i) + L" ";
        }
        std::wstring src_p2, out_p2;
        for (int i = 0; i < 150; ++i) {
            src_p2 += line_a + L"\n" + line_b + L"\n";
        }
        for (int i = 0; i < 300; ++i) {
            out_p2 += line_a + L"\n" + line_b + L"\n";
        }
        TEST_CHECK(!OutputHasRepetition(src_p2, src_p2),
                   "261209 F6-04: a 300-line period-2 source mirrors itself");
        TEST_CHECK(OutputHasRepetition(out_p2, src_p2),
                   "261209 F6-04: a 2x over-window period-2 output rejects");
    }
    {
        // F7-01 token-axis twin of F6-04: a >4,096-token intra-line period-2
        // structure clamps both token-suffix repeat counts to the 4,096 window.
        // The 1.5x TOKEN-count ratio guard must still reject 2x, while the
        // same shape and the 1.08x expansion stay accepted.
        std::wstring tok_pair = L"A B ";
        std::wstring src_tok;
        std::wstring out_tok_2x;
        std::wstring out_tok_108;
        for (int i = 0; i < 2500; ++i) src_tok += tok_pair;     // 5,000 tokens
        for (int i = 0; i < 5000; ++i) out_tok_2x += tok_pair;  // 10,000 tokens
        for (int i = 0; i < 2700; ++i) out_tok_108 += tok_pair; // 5,400 tokens
        TEST_CHECK(!OutputHasRepetition(src_tok, src_tok),
                   "261209 F7-01: same-shape token window accepts");
        TEST_CHECK(!OutputHasRepetition(out_tok_108, src_tok),
                   "261209 F7-01: 1.08x token window accepts");
        TEST_CHECK(OutputHasRepetition(out_tok_2x, src_tok),
                   "261209 F7-01: 2x token-window amplification rejects");
    }
    {
        // F7-03: nested guard save/restore proof. The outer allowance (2) and
        // shape must survive the inner guard's destruction.
        TEST_CHECK(RepetitionShapeGuardNestingProofForTesting(
                       L"outer source one", 2, L"inner source two", 5),
                   "261209 F7-03: nested guard restores the outer cache entry");
    }
    {
        // F8-01: mixed 3 mirrored lines + a distinct trailing period-5 token
        // loop x20. The line axis accepts (3 <= 3+1), but the token suffix is
        // NOT a line byproduct (20 > line_run 3), so the axis bound rejects.
        const std::wstring src_mixed = S261209Repeat(para, L"\r\n\r\n", 3);
        std::wstring out_mixed = S261209Repeat(line, L"\r\n\r\n", 3);
        out_mixed += L"\r\n\r\n";
        for (int i = 0; i < 20; ++i) {
            out_mixed += L"L1 L2 L3 L4 L5 ";
        }
        TEST_CHECK(OutputHasRepetition(out_mixed, src_mixed),
                   "261209 F8-01: mixed 3 mirrored lines + x20 token loop rejects");
    }
    {
        // F9-01: the byproduct skip is exact, not magnitude-only. Source =
        // 5 identical paragraphs + a unique tail; output = 5 mirrored lines +
        // a distinct period-5 loop x5. The trailing line run is 1 while the
        // token suffix repeats 5, so it is NOT the identical-line suffix.
        const std::wstring src_5_tail =
            S261209Repeat(para, L"\r\n\r\n", 5) + L"unique tail line";
        std::wstring out_5_loop = S261209Repeat(line, L"\r\n\r\n", 5);
        out_5_loop += L"\r\n\r\n";
        for (int i = 0; i < 5; ++i) {
            out_5_loop += L"L1 L2 L3 L4 L5 ";
        }
        TEST_CHECK(OutputHasRepetition(out_5_loop, src_5_tail),
                   "261209 F9-01: 5 mirrored lines + distinct period-5 x5 tail rejects");
        const std::wstring out_5_mirror =
            S261209Repeat(line, L"\r\n\r\n", 5) + L"unique tail line";
        TEST_CHECK(!OutputHasRepetition(out_5_mirror, src_5_tail),
                   "261209 F9-01: genuine 5-line mirror + unique tail accepts");
        const std::wstring out_5_lines = S261209Repeat(line, L"\r\n\r\n", 5);
        TEST_CHECK(!OutputHasRepetition(out_5_lines, src_5_tail),
                   "261209 F9-01: exact identical-line 5-line byproduct accepts");
    }
    {
        // F8-02: a source-only window-bound flag plus a faithful, nonrepetitive
        // per-line reflow must be accepted even at >1.5x line count. The
        // both-sides 300/600 period-2 case above still rejects.
        std::wstring line_a, line_b;
        for (int i = 0; i < 70; ++i) {
            line_a += L"a" + std::to_wstring(i) + L" ";
            line_b += L"b" + std::to_wstring(i) + L" ";
        }
        std::wstring src_reflow;
        for (int i = 0; i < 150; ++i) {
            src_reflow += line_a + L"\n" + line_b + L"\n"; // 300 period-2 lines
        }
        std::wstring out_reflow; // 600 distinct nonrepetitive lines (2 per source)
        for (int i = 0; i < 300; ++i) {
            out_reflow += L"r" + std::to_wstring(i) + L"_a\n";
            out_reflow += L"r" + std::to_wstring(i) + L"_b\n";
        }
        TEST_CHECK(!OutputHasRepetition(out_reflow, src_reflow),
                   "261209 F8-02: source-window-bound + nonrepetitive reflow accepts");
    }
    {
        // F8-03: the stitched executed-chunk extra is conditional on a matching
        // source repetition. A long unique source + four-line non-tail run must
        // reject at executed 3 and 21; a source-carrying-run mirror accepts.
        const std::wstring a(450, L'a');
        const std::wstring b(450, L'b');
        const std::wstring c(450, L'c');
        const std::wstring src_unique_long = a + L"\n" + b + L"\n" + c;
        const std::wstring out_four_non_tail =
            a + L"\n" + b + L"\n" + c + L"\n" +
            L"same\nsame\nsame\nsame\n" + L"tail";
        TEST_CHECK(OutputHasRepetitionStitched(out_four_non_tail, src_unique_long, 3),
                   "261209 F8-03: unique source + 4-line non-tail rejects at executed 3");
        TEST_CHECK(OutputHasRepetitionStitched(out_four_non_tail, src_unique_long, 21),
                   "261209 F8-03: unique source + 4-line non-tail rejects at executed 21");
        TEST_CHECK(OutputHasRepetition(out_four_non_tail, src_unique_long),
                   "261209 F8-03: base single-shot 4-line non-tail rejects");
        const std::wstring src_repeated_long =
            a + L"\n" + b + L"\n" + c + L"\n" +
            L"same\nsame\nsame\nsame";
        TEST_CHECK(!OutputHasRepetitionStitched(out_four_non_tail, src_repeated_long, 3),
                   "261209 F8-03: source-carrying-run mirror accepts at executed 3");
        TEST_CHECK(!OutputHasRepetitionStitched(out_four_non_tail, src_repeated_long, 21),
                   "261209 F8-03: source-carrying-run mirror accepts at executed 21");
    }
    {
        // F6-08: a long unique source and a NON-TAIL repeated run. The old
        // source-size allowance (2) accepted 3 identical lines; the executed/
        // single-shot allowance (1) rejects 3 > 1+1.
        const std::wstring a(450, L'a');
        const std::wstring b(450, L'b');
        const std::wstring c(450, L'c');
        const std::wstring src_unique_long = a + L"\n" + b + L"\n" + c;
        const std::wstring out_non_tail =
            a + L"\n" + b + L"\n" + c + L"\n" +
            L"same\nsame\nsame\n" + L"tail";
        TEST_CHECK(OutputHasRepetition(out_non_tail, src_unique_long),
                   "261209 F6-08: long unique source + non-tail repeated run rejects");
    }
    {
        const std::wstring src261 = S261209Repeat(para, L"\r\n\r\n", 261);
        const std::wstring out261 = S261209Repeat(line, L"\r\n\r\n", 261);
        std::string src261_u8;
        for (int i = 0; i < 261; ++i) {
            src261_u8 += ToUtf8(para);
            src261_u8 += "\r\n\r\n";
        }
        const auto chunks = SplitTextIntoTranslationChunks(src261_u8, 1200);
        std::cout << "  [S261209 N=261] src_units=" << src261.size()
                  << " para_utf8=" << ToUtf8(para).size()
                  << " chunks=" << chunks.size() << std::endl;
        TEST_CHECK(chunks.size() == 21,
                   "261209 N=261: the REQ-R01 fixture still plans 21 chunks");
        std::cout << "  [S261209 N=261] outrep="
                  << (OutputHasRepetition(out261, src261) ? 1 : 0)
                  << " classify="
                  << OutputRejectReasonName(
                         ClassifyTranslationOutput(out261, src261, "EN"))
                  << std::endl;
        TEST_CHECK(!OutputHasRepetition(out261, src261),
                   "261209 N=261: the stitched whole is source-mirrored content");
        TEST_CHECK(ClassifyTranslationOutput(out261, src261, "EN") ==
                       OutputRejectReason::None,
                   "261209 N=261: classifier accepts the full faithful answer");
    }

    // ---- Period-2 content: source and output repeat a 2-line block 3x. ----
    {
        const std::wstring p2a = L"Alpha beta gamma delta.";
        const std::wstring p2b = L"Epsilon zeta eta theta.";
        const std::wstring o2a = L"One two three four.";
        const std::wstring o2b = L"Five six seven eight.";
        std::wstring src_p2;
        std::wstring out_p2;
        for (int i = 0; i < 3; ++i) {
            src_p2 += p2a + L"\n" + p2b + L"\n";
            out_p2 += o2a + L"\n" + o2b + L"\n";
        }
        std::cout << "  [S261209 period-2] outrep="
                  << (OutputHasRepetition(out_p2, src_p2) ? 1 : 0) << std::endl;
        TEST_CHECK(!OutputHasRepetition(out_p2, src_p2),
                   "261209 period-2: a source-mirrored period-2 suffix is content");
        TEST_CHECK(ClassifyTranslationOutput(out_p2, src_p2, "EN") ==
                       OutputRejectReason::None,
                   "261209 period-2: classifier accepts the faithful answer");
    }

    // ---- Unique source: the SAME repeated answer must still reject. ----
    {
        const std::wstring src_unique = para + L"\r\n\r\n" + L"The weather is nice today." +
                                        L"\r\n\r\n" + L"Thank you very much.";
        TEST_CHECK(OutputHasRepetition(out3, src_unique),
                   "261209 unique source: three identical output lines are still a loop");
    }

    // ---- Amplification beyond the source's run/period must reject. ----
    {
        const std::wstring out10 = S261209Repeat(line, L"\r\n\r\n", 10);
        TEST_CHECK(OutputHasRepetition(out10, src3),
                   "261209 amplification: 10 identical lines for a 3-line source reject");

        const std::wstring p2a = L"Alpha beta gamma delta.";
        const std::wstring p2b = L"Epsilon zeta eta theta.";
        const std::wstring o2a = L"One two three four.";
        const std::wstring o2b = L"Five six seven eight.";
        std::wstring src_p2;
        std::wstring out_p2_5;
        for (int i = 0; i < 3; ++i) {
            src_p2 += p2a + L"\n" + p2b + L"\n";
        }
        for (int i = 0; i < 5; ++i) {
            out_p2_5 += o2a + L"\n" + o2b + L"\n";
        }
        TEST_CHECK(OutputHasRepetition(out_p2_5, src_p2),
                   "261209 amplification: 5 period-2 repeats for a 3-repeat source reject");

        std::wstring token_amp;
        for (int i = 0; i < 6; ++i) token_amp += L"no ";
        TEST_CHECK(OutputHasRepetition(token_amp, L"no no no"),
                   "261209 amplification: a token run longer than the source's rejects");
    }

    // ---- Rule B / Rule C loop detection preserved. ----
    {
        TEST_CHECK(HasRepeatedLineOrTokenRun(L"npi\nnpi\nnpi"),
                   "261209 preserved: text-only Rule A still detects a line loop");
        std::wstring loop64;
        for (int i = 0; i < 64; ++i) loop64 += L"npi ";
        TEST_CHECK(OutputHasRepetition(loop64, L"np"),
                   "261209 preserved: a one-token loop against a unique source rejects");
        TEST_CHECK(!OutputHasRepetition(L"assistant assistant assistant",
                                        L"\xB3C4\xC6B0\xBBF8 \xB3C4\xC6B0\xBBF8 \xB3C4\xC6B0\xBBF8"),
                   "261209 preserved: Rule B's source reduplication guard still accepts");
        TEST_CHECK(!OutputHasRepetition(L"no no no", L"no no no"),
                   "261209 Rule B: 3-vs-3 source reduplication accepted");
        TEST_CHECK(OutputHasRepetition(L"no no no no", L"no no no"),
                   "261209 Rule B: 4-vs-3 amplification rejected");
        std::wstring sentence_loop;
        for (int i = 0; i < 3; ++i) sentence_loop += L"Please contact us for further assistance. ";
        TEST_CHECK(HasSuffixRepetition(sentence_loop),
                   "261209 preserved: text-only Rule C still detects a sentence loop");
    }

    // ---- Laughter ceiling retained for genuinely tiny repetition. ----
    {
        const std::wstring essay(980, L'a');
        TEST_CHECK(IsAmplifiedTinySourceOutput(essay, L"\x314B\x314B\x314B\x314B"),
                   "261209 laughter: a 980-cp essay for ㅋㅋㅋㅋ still rejects");
        TEST_CHECK(!IsAmplifiedTinySourceOutput(std::wstring(100, L'a'), L"no no no"),
                   "261209 laughter: the 100-cp answer to 'no no no' stays accepted");
        const std::wstring laugh16(16, L'\x314B');
        TEST_CHECK(IsAmplifiedTinySourceOutput(std::wstring(200, L'a'), laugh16),
                   "261209 laughter: a 16-cp period-1 repetition keeps the ceiling");
    }

    // ---- C: scaffold suppression, behavioural helper coverage + wiring. ----
    {
        // F6-02: consume the SAME two pure helpers production uses. This is
        // the production decision, not a copy of it.
        auto would_inject = [](std::wstring_view prev, std::wstring_view current) {
            return !ShouldSuppressPrevChunkContext(prev, current) &&
                   V107ChunkScaffoldDelimiterSafe(prev, current);
        };
        TEST_CHECK(!would_inject(L"prev paragraph", L"prev paragraph"),
                   "261209 C: prev==current suppresses injection");
        TEST_CHECK(!would_inject(L"same line\nsame line\nsame line", L"next paragraph"),
                   "261209 C: pure-repetition prev suppresses injection");
        TEST_CHECK(would_inject(L"prev paragraph", L"current paragraph"),
                   "261209 C: ordinary safe prev still injects the prefix");
        TEST_CHECK(!would_inject(L"code: a <<< b", L"current paragraph"),
                   "261209 C: delimiter-unsafe prev suppresses injection");
        TEST_CHECK(!would_inject(L"prev paragraph", L"Note: <<<DRAFT>>> please keep"),
                   "261209 C: delimiter-unsafe current suppresses injection");
        TEST_CHECK(!would_inject(L"", L"current paragraph"),
                   "261209 C: empty prev injects nothing");
        // Secondary wiring pins: the production call site still consumes the
        // helper and keeps the delimiter arm exactly once.
        const std::filesystem::path tc =
            ResolveRepoFile(L"src\\engine_core\\translation_common.cpp");
        TEST_CHECK(!tc.empty(),
                   "261209 C: translation_common.cpp resolvable for the scaffold pins");
        if (!tc.empty()) {
            std::ifstream in(tc, std::ios::binary);
            std::stringstream ss;
            ss << in.rdbuf();
            const std::string src = ss.str();
            auto count_occurrences = [](const std::string& hay, const std::string& needle) {
                size_t count = 0;
                size_t pos = 0;
                while ((pos = hay.find(needle, pos)) != std::string::npos) {
                    ++count;
                    pos += needle.size();
                }
                return count;
            };
            TEST_CHECK(src.find("ShouldSuppressPrevChunkContext(chunks[k - 1], chunks[k])") !=
                           std::string::npos,
                       "261209 C: production consumes the pure suppression helper");
            TEST_CHECK(count_occurrences(
                           src,
                           "!V107ChunkScaffoldDelimiterSafe(chunks[k - 1], chunks[k])") == 1,
                       "261209 C: delimiter-safety suppression remains exactly once");
            TEST_CHECK(src.find("prev_chunk_source == current_chunk_source") !=
                               std::string::npos &&
                           src.find("IsPureRepetitionSource(prev_chunk_source)") !=
                               std::string::npos,
                       "261209 C: helper carries both suppression arms");
        }
    }
    // ---- D: CR relocation + byte-identical stitch (versioned). ----
    {
        std::vector<TranslationChunk> hand = {
            {std::string("paragraph\r"), std::string("\n")},
            {std::string("next"), std::string()},
        };
        std::vector<std::wstring> texts;
        std::vector<std::wstring> delimiters;
        std::wstring leading;
        TEST_CHECK(V109BuildChunkSlices(hand, texts, delimiters, leading),
                   "261209 D: hand-built CR chunk converts");
        TEST_CHECK(texts.size() == 2 && texts[0] == L"paragraph" && texts[1] == L"next",
                   "261209 D: a dangling CR is not left in the chunk text");
        TEST_CHECK(delimiters.size() == 2 && delimiters[0] == L"\r\n" &&
                       delimiters[1].empty(),
                   "261209 D: the CR is moved into the trailing delimiter");
        std::wstring joined = leading;
        for (size_t i = 0; i < texts.size(); ++i) {
            joined += texts[i];
            if (i < delimiters.size()) {
                joined += delimiters[i];
            }
        }
        TEST_CHECK(joined == L"paragraph\r\nnext",
                   "261209 D: the stitched text is byte-identical");
    }
    {
        std::vector<TranslationChunk> hand = {
            {std::string("a"), std::string()},
            {std::string("\r"), std::string("\n")},
        };
        std::vector<std::wstring> texts;
        std::vector<std::wstring> delimiters;
        std::wstring leading;
        TEST_CHECK(V109BuildChunkSlices(hand, texts, delimiters, leading),
                   "261209 D: CR-only chunk converts");
        TEST_CHECK(texts.size() == 1 && texts[0] == L"a",
                   "261209 D: a CR-only chunk never reaches the decode ladder");
        TEST_CHECK(delimiters.size() == 1 && delimiters[0] == L"\r\n",
                   "261209 D: the CR-only chunk folds its CRLF into the neighbour");
        TEST_CHECK(leading + texts[0] + delimiters[0] == L"a\r\n",
                   "261209 D: the folded stitch is byte-identical");
    }

    // ---- Ordinary short translation control. ----
    TEST_CHECK(ClassifyTranslationOutput(line, para, "EN") == OutputRejectReason::None,
               "261209 ordinary: a normal one-paragraph translation is untouched");

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] 261209 long-repetition bounded mirror passed." << std::endl;
    } else {
        std::cout << "[FAIL] 261209 long-repetition bounded mirror: "
                  << (g_failed_count - failures_before) << " check(s) failed." << std::endl;
    }
}
