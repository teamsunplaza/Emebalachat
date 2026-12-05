// ---------------------------------------------------------------------------
// 261205_0001 final-package (debug-specialist) - MT3 release blockers F1/F2.
//
// Source: docs/261205_0001_session_final-package/blind-qa-final-report.md.
//
// F1 (+F3, ONE cause) - MT3 zh-CN/zh-TW -> en/fr answers engine_failed.
//   The QA report blamed the English SFT template's source-language NAME
//   ("Chinese Simplified"). MEASURED FALSE: on the real MT3 GGUF all four
//   spellings (Chinese Simplified / Simplified Chinese / Chinese / no token)
//   produce byte-identical CORRECT English ("The library opens at eight in the
//   morning."). The model never fails; the GATE rejects a correct answer.
//   Real cause: IsAmplifiedTinySourceOutput's sibling predicate
//   `single_token_source` called a whitespace-free Han run a single WORD, so a
//   10-code-point Chinese sentence got the 20-at-4x word envelope and its
//   correct 42-code-point answer (42 >= 4x10) classified ScriptLeak -> WS1
//   forbade the untemplated rung-2 retry (Translate/052) -> engine_failed.
//   The repo ALREADY owns the fix for this exact shape,
//   V109IsSpacelessScriptSentence (v0.10.9 261121_0001 U-D, report 2B-4), wired
//   into IsSingleWordSource but MISSED here. The fix reuses it.
//
// F2 - multi-chunk MT3 output leaks the internal chunk scaffold to the user.
//   Two independent defects: (a) StripLeakedContextBlocks knew only the
//   <context>/<context_translation> literals, never the V107 "<<<"/">>>" pair;
//   (b) its only call site is gated on request_context_w (the OPTIONAL
//   context_v1 neighbour-paragraph member) while the CHUNK loop sets a
//   different variable, prev_chunk_context, so for a multi-chunk request with
//   no request-level context the stripper never ran at all.
//   CRITICAL: MT3 RE-TRANSLATES the English label prose inside the block
//   ("<<<이전 출처 (읽기 전용 맥락, 다시 번역하지 마세요): ... >>>") while keeping
//   the ASCII delimiters, so a VERBATIM-string strip is a guaranteed no-op
//   against the live failure. The fix is structural (the delimiter pair) and
//   these tests pin the TRANSLATED form precisely so a verbatim-only
//   implementation cannot pass them.
//
// R2 ROUND (code-reviewer-mt3-final-verify, conditions C1-C4). The first fix
// widened the SHARED kContextBlocks table and gated the arm on
// `prev_chunk_context || request_context_w`, which the verifier confirmed as:
//   F-01 (P0) the per-block content guard is an ASCII byte compare, so a
//         TRANSLATED user literal behind `<<<` can never match and was deleted
//         silently on every armed request;
//   F-02 (P1) a `>>>` inside the echoed previous chunk truncated the strip
//         mid-block, shipping residual scaffold with a "successful" DIAG 064;
//   F-03 (P1) the shared table also widened the byte-pinned 261203_0001
//         request-context arm, whose contract says "only <context>/
//         <context_translation>", and the request_context_w disjunct armed the
//         scaffold strip where no scaffold was ever injected.
// The rework is R1 (dedicated StripLeadingChunkScaffold, shared table reverted),
// R2 (closer = first `>>>` after the opener; the exact fixed tail is the
// INJECTION-side invariant, not the search key), R3 (arm gated on
// prev_chunk_context ALONE) and R4 (V107ChunkScaffoldDelimiterSafe suppresses
// the scaffold when prev carries `<<<`/`>>>` or current carries `<<<`, which
// makes a leading `<<<` in the answer PROVABLY the injected scaffold).
// Sections F2-1..F2-6 below pin exactly that, including the C1/C2 end-to-end
// survival of a translated user literal.
//
// Self-contained: no main(), only public translation_common.hpp API plus
// ResolveRepoFile/TEST_CHECK from the runner. Wired as one call:
//     TestMt3FinalFix();
// ---------------------------------------------------------------------------

void TestMt3FinalFix() {
    std::cout << "[RUN] Testing MT3 final-package F1/F2 fixes (261205_0001)..." << std::endl;
    const int failures_before = g_failed_count;

    // =====================================================================
    // (F1-1) THE live repro: a correct 42-code-point English answer to a
    //        10-code-point Chinese sentence must NOT be an amplification.
    //        RED before the fix (42 >= 20 && 42 >= 4x10). This single check is
    //        what falsifies the "language name" hypothesis: the string below
    //        is what MT3 actually returns for every spelling of the name.
    // =====================================================================
    {
        const std::wstring zh = L"图书馆早上八点开门。";   // 10 cp, Han, no spaces
        const std::wstring en = L"The library opens at eight in the morning.";  // 42 cp
        TEST_CHECK(CountCodePoints(zh) == 10 && CountCodePoints(en) == 42,
                   "MT3 F1: the pinned repro measures exactly 10 source / 42 output code points");
        TEST_CHECK(!IsAmplifiedTinySourceOutput(en, zh),
                   "MT3 F1: zh-CN->en correct 42-cp answer is NOT an amplification");
        TEST_CHECK(ClassifyTranslationOutput(en, zh, "EN") == OutputRejectReason::None,
                   "MT3 F1: ... and the full classifier accepts it (no ScriptLeak)");
        const std::wstring zht = L"圖書館早上八點開門。";  // zh-TW, 10 cp
        TEST_CHECK(!IsAmplifiedTinySourceOutput(en, zht) &&
                       ClassifyTranslationOutput(en, zht, "EN") == OutputRejectReason::None,
                   "MT3 F1: the zh-TW sentence pair is accepted for the same reason");
        // F3 (the report filed it as a separate pre-existing defect): the SAME
        // cause, French target. MT2 hits it too (45 > 40), which is exactly why
        // the report saw zh-CN->fr failing on BOTH models.
        const std::wstring fr_ok = L"La bibliothèque ouvre à huit heures du matin.";  // 45 cp
        TEST_CHECK(CountCodePoints(fr_ok) == 45,
                   "MT3 F3: the pinned French answer measures 45 code points");
        TEST_CHECK(!IsAmplifiedTinySourceOutput(fr_ok, zh) &&
                       ClassifyTranslationOutput(fr_ok, zh, "FR") == OutputRejectReason::None,
                   "MT3 F3: zh-CN->fr (45 cp) is accepted - one cause explains F1 and F3");
    }

    // =====================================================================
    // (F1-2) The SPACE-FLIP discriminator: the trigger is the whitespace-free
    //        SHAPE, not the script and not the language name. Both directions
    //        hold before and after the fix, so they pin the axis a future
    //        refactor must not silently move.
    // =====================================================================
    {
        const std::wstring spaced = L"图书馆 早上八点开门。";   // 11 cp, one ASCII space
        const std::wstring en38 = L"Library opens at eight in the morning.";  // 38 cp
        TEST_CHECK(!IsAmplifiedTinySourceOutput(en38, spaced),
                   "MT3 F1: a spaced Chinese source already took the phrase envelope (control)");
        // A Latin single word of the SAME length keeps the word envelope: the
        // exemption is space-less-script only, never a general short-source pass.
        TEST_CHECK(IsAmplifiedTinySourceOutput(L"The nature of the problem is complex.", L"nature"),
                   "MT3 F1: Latin single-word amplification (nature) is still rejected");
        TEST_CHECK(IsAmplifiedTinySourceOutput(L"Clue is a hint that helps you solve a mystery.", L"clue"),
                   "MT3 F1: Latin single-word amplification (clue) is still rejected");
    }

    // =====================================================================
    // (F1-3) NO GUARD BYPASS. The amplification rule stays fully live for a
    //        space-less-script source: it moves from the word envelope to the
    //        PHRASE envelope (64 at 6x), which is exactly what an ordinary
    //        spaced phrase of the same length gets.
    // =====================================================================
    {
        const std::wstring zh = L"图书馆早上八点开门。";   // 10 cp
        // The measured nonsense shape stays caught (977 cp >> 64 and >> 6x10).
        TEST_CHECK(IsAmplifiedTinySourceOutput(std::wstring(977, L'a'), zh),
                   "MT3 F1: a 977-cp essay for a 10-cp Han source is STILL rejected");
        TEST_CHECK(IsAmplifiedTinySourceOutput(std::wstring(200, L'a'), zh),
                   "MT3 F1: a 200-cp essay for a 10-cp Han source is STILL rejected");
        // Phrase-envelope boundaries (64 at 6x), the exact band the fix moves.
        TEST_CHECK(IsAmplifiedTinySourceOutput(std::wstring(64, L'a'), zh),
                   "MT3 F1: a 10-cp Han sentence takes the phrase floor: 64 IS rejected");
        TEST_CHECK(!IsAmplifiedTinySourceOutput(std::wstring(63, L'a'), zh),
                   "MT3 F1: ... and 63 stays under it (accepted)");
        // Tier 1 (1..4 cp) is untouched: a short Han WORD keeps max(16, 4x).
        TEST_CHECK(IsAmplifiedTinySourceOutput(std::wstring(16, L'a'), L"你好世界"),
                   "MT3 F1: a 4-cp Han source stays in Tier 1 (16 rejected)");
        TEST_CHECK(!IsAmplifiedTinySourceOutput(std::wstring(15, L'a'), L"你好世界"),
                   "MT3 F1: ... and 15 stays under the Tier 1 floor");
        // A 16+ cp space-less source is not a tiny source at all.
        TEST_CHECK(!IsAmplifiedTinySourceOutput(std::wstring(100, L'a'),
                                                L"虽然这个方法很简单但是在实际的工作中它可以帮助我们"),
                   "MT3 F1: a 24-cp Han sentence is above the tiny-source bound");
    }

    // =====================================================================
    // (F1-4) The exemption is NARROW: it requires the source to sit ENTIRELY
    //        in space-less scripts. A mixed Han+Latin run is still word-shaped
    //        and keeps the 20-at-4x envelope (the anti-loosening pin).
    // =====================================================================
    {
        const std::wstring mixed = L"图书馆A早上八点开门";   // 10 cp, Han|Latin, no spaces
        TEST_CHECK(!V109IsSpacelessScriptSentence(10, TextScriptClasses(mixed)),
                   "MT3 F1: a Han+Latin run is NOT a spaceless-script sentence");
        TEST_CHECK(IsAmplifiedTinySourceOutput(L"The library opens at eight in the morning.", mixed),
                   "MT3 F1: a mixed-script run keeps the single-word envelope (42 >= 4x10)");
        // Kana (Japanese) is in the spaceless set, so it is exempt too.
        const std::wstring ja = L"会議は九時に開始します。";   // 12 cp, Han|Kana
        TEST_CHECK(V109IsSpacelessScriptSentence(12, TextScriptClasses(ja)),
                   "MT3 F1: a Han+Kana sentence is spaceless-script shaped");
        TEST_CHECK(!IsAmplifiedTinySourceOutput(L"The meeting starts at 9 o'clock.", ja),
                   "MT3 F1: ja->en measured answer (26 cp) is not an amplification");
        // Punctuation-only / script-less runs never become "sentences" here.
        TEST_CHECK(!V109IsSpacelessScriptSentence(10, 0),
                   "MT3 F1: a mask of 0 is never a spaceless-script sentence");
    }

    // =====================================================================
    // (F2-1) R1/R2: the DEDICATED chunk-scaffold stripper on the LIVE leak
    //        shapes. These are the cases a verbatim-string strip cannot pass:
    //        MT3 re-translates the label prose inside the block and flattens
    //        the tail, and only the ASCII delimiters survive.
    // =====================================================================
    {
        auto strip = [](const char* in, const char* src) {
            std::string text(in);
            const bool changed = StripLeadingChunkScaffold(text, src);
            return std::make_pair(changed, text);
        };
        // Verbatim of the QA evidence (mt3_matrix_results.json, en->ko chunk 2):
        // Korean label prose, ASCII delimiters, flattened " >>> " tail.
        {
            const auto r = strip(
                "<<<이전 출처 (읽기 전용 맥락, 다시 번역하지 마세요): 이전 문단 >>> 실제 번역",
                "다음 문단");
            TEST_CHECK(r.first && r.second == "실제 번역",
                       "MT3 F2-R2: the TRANSLATED + FLATTENED scaffold is stripped (delimiter anchor)");
        }
        // The emitter's structured verbatim form (exact fixed tail "\n>>>\n\n").
        {
            const auto r = strip("<<<PREVIOUS SOURCE (read-only context, do not translate again):\n"
                                 "prev chunk</prev>\n>>>\n\nThe real answer.",
                                 "current chunk source");
            TEST_CHECK(r.first && r.second == "The real answer.",
                       "MT3 F2-R2: the structured verbatim scaffold strips via the same single rule");
        }
        // Empty pair completes and strips (the R1-01 opener-length lesson).
        {
            const auto r = strip("<<<>>> answer", "unrelated source");
            TEST_CHECK(r.first && r.second == "answer",
                       "MT3 F2-R2: an empty scaffold pair strips like any other pair");
        }
        // Consecutive leading blocks: all go, the real answer survives.
        {
            const auto r = strip("<<<a>>> <<<b>>>\n<<<c>>> real", "src");
            TEST_CHECK(r.first && r.second == "real",
                       "MT3 F2-R2: consecutive leading scaffold blocks are all removed");
        }
        // The exact fixed tail is the injection-side INVARIANT, not the search
        // key: an answer that legitimately contains a SECOND ">>>" after the
        // scaffold must keep it (a last-closer or tail-first search over-strips,
        // code-reviewer-mt3-final-verify section 4).
        {
            const auto r = strip("<<<scaffold>>> answer with a >>> b tail", "src");
            TEST_CHECK(r.first && r.second == "answer with a >>> b tail",
                       "MT3 F2-R2: first-closer keeps a legitimate later >>> in the ANSWER");
        }
    }

    // =====================================================================
    // (F2-2) R1/R2 guards inside the dedicated stripper: legitimate user
    //        literals survive, nothing is deleted on ambiguous input.
    // =====================================================================
    {
        auto strip = [](const char* in, const char* src) {
            std::string text(in);
            const bool changed = StripLeadingChunkScaffold(text, src);
            return std::make_pair(changed, text);
        };
        // SOURCE-PREFIX GUARD: a source that itself opens with the literal.
        {
            const auto r = strip("<<<user text>>> more", "<<<user text>>> something");
            TEST_CHECK(!r.first && r.second == "<<<user text>>> more",
                       "MT3 F2-R1: a source that opens with the scaffold literal is never stripped");
        }
        {
            const auto r = strip(" \t\r\n<<<a>>> Hello", "\t <<<inner>>> source");
            TEST_CHECK(!r.first && r.second == " \t\r\n<<<a>>> Hello",
                       "MT3 F2-R1: the prefix guard trims ASCII whitespace");
        }
        // PER-BLOCK CONTENT GUARD: the current source introduces this inner text
        // behind the same opener -> the model fronted the user's own literal.
        {
            const auto r = strip("<<<user inner>>> real answer", "please see <<< user inner >>> below");
            TEST_CHECK(!r.first && r.second == "<<<user inner>>> real answer",
                       "MT3 F2-R1: a block the current source introduces is preserved, not deleted");
        }
        // UNCLOSED leading block is preserved byte-for-byte.
        {
            const auto r = strip(" \t<<<unclosed scaffold Hello", "world");
            TEST_CHECK(!r.first && r.second == " \t<<<unclosed scaffold Hello",
                       "MT3 F2-R1: a lone unclosed scaffold block preserves every byte");
        }
        // LEADING-ONLY scan: a mid-answer scaffold is never removed.
        {
            const auto r = strip("real answer <<<inner>>> trailing", "world");
            TEST_CHECK(!r.first && r.second == "real answer <<<inner>>> trailing",
                       "MT3 F2-R1: a mid-answer scaffold block is untouched");
        }
        // DELIMITER-ONLY INPUT: a bare delimiter, no pair, no content.
        {
            const auto r = strip(">>> >>> <<<<<<", "world");
            TEST_CHECK(!r.first && r.second == ">>> >>> <<<<<<",
                       "MT3 F2-R1: delimiter soup with no closed block is left byte-identical");
        }
        // An ordinary answer is byte-identical.
        {
            const auto r = strip("I really don't understand why this happens.", "why");
            TEST_CHECK(!r.first && r.second == "I really don't understand why this happens.",
                       "MT3 F2-R1: an ordinary answer is untouched");
        }
        // Scaffold-only output empties: the caller's existing rung1_empty /
        // engine_failed path makes empty-after-strip fail CLOSED.
        {
            const auto r = strip(" \n<<<only scaffold>>> \t", "world");
            TEST_CHECK(r.first && r.second.empty(),
                       "MT3 F2-R1: scaffold-only output becomes empty (fails closed, never ships)");
        }
    }

    // =====================================================================
    // (F2-3) R1 / F-03 REGRESSION: the shared 261203_0001 stripper must NOT
    //        know the scaffold pair, and its own contract must be intact.
    //        These two checks are what a re-widening of kContextBlocks breaks.
    // =====================================================================
    {
        auto strip = [](const char* in, const char* src) {
            std::string text(in);
            const bool changed = StripLeakedContextBlocks(text, src);
            return std::make_pair(changed, text);
        };
        // THE anti-widening pin: on a plain source, a leading scaffold survives
        // the request-context stripper. HEAD deleted nothing here; the R1
        // widening did (F-03). If anyone moves "<<<" back into kContextBlocks,
        // this check fails.
        {
            const auto r = strip("<<<user note>>> the answer", "world");
            TEST_CHECK(!r.first && r.second == "<<<user note>>> the answer",
                       "MT3 F2-R1/F-03: StripLeakedContextBlocks no longer knows the scaffold pair");
        }
        // The documented <context> behaviour is unchanged.
        {
            const auto r = strip("<context>a</context> <context_translation>b</context_translation> Hello",
                                 "world");
            TEST_CHECK(r.first && r.second == "Hello",
                       "MT3 F2-F-03: the echoed request-context pair still strips");
        }
        {
            const auto r = strip("<context>user text</context>", "<context>user text</context>");
            TEST_CHECK(!r.first && r.second == "<context>user text</context>",
                       "MT3 F2-F-03: the <context> source guard is intact");
        }
        // No cross-talk the other way either: the scaffold stripper does not
        // touch <context> blocks (each arm owns exactly one shape).
        {
            std::string text("<context>a</context> Hello");
            const bool changed = StripLeadingChunkScaffold(text, "world");
            TEST_CHECK(!changed && text == "<context>a</context> Hello",
                       "MT3 F2-R1: the scaffold stripper does not reach into request-context blocks");
        }
    }

    // =====================================================================
    // (F2-4) R4: the INJECTION-side delimiter-collision predicate, pure.
    //        This is the load-bearing guard for F-01/F-02: it makes a leading
    //        "<<<" in the answer PROVABLY the injected scaffold, so no
    //        cross-language comparison is needed at all.
    // =====================================================================
    {
        // Clean on both sides -> the scaffold IS injected (feature preserved).
        TEST_CHECK(V107ChunkScaffoldDelimiterSafe(L"이전 문단 내용", L"현재 문단 내용"),
                   "MT3 F2-R4: a delimiter-free prev/current pair keeps the continuity feature");
        // F-02: prev carries the CLOSER -> the echoed inner would be ambiguous.
        TEST_CHECK(!V107ChunkScaffoldDelimiterSafe(L"code: a >>> b", L"current"),
                   "MT3 F2-R4/F-02: a prev chunk containing >>> suppresses the scaffold");
        TEST_CHECK(!V107ChunkScaffoldDelimiterSafe(L"code: a <<< b", L"current"),
                   "MT3 F2-R4/F-02: a prev chunk containing <<< suppresses the scaffold");
        // F-01: the CURRENT chunk carries the opener -> a leading "<<<" in the
        // answer could be the user's own TRANSLATED literal, which an ASCII
        // content guard cannot recognise. Suppress instead of risk deletion.
        TEST_CHECK(!V107ChunkScaffoldDelimiterSafe(L"clean prev", L"Note: <<<DRAFT>>> please keep"),
                   "MT3 F2-R4/F-01: a current chunk containing <<< suppresses the scaffold");
        // An empty prev means there is nothing to inject at all.
        TEST_CHECK(!V107ChunkScaffoldDelimiterSafe(L"", L"current"),
                   "MT3 F2-R4: an empty previous chunk injects nothing");
        // DELIBERATE ASYMMETRY: a current chunk carrying only ">>>" is safe -
        // the block's closer is still unambiguous because prev is clean and the
        // opener is absent from the source. Over-suppressing here would silently
        // cost the continuity feature, so the boundary is pinned both ways.
        TEST_CHECK(V107ChunkScaffoldDelimiterSafe(L"clean prev", L"answer: a >>> b"),
                   "MT3 F2-R4: a current-only >>> does NOT suppress (asymmetry is by design)");
        // ASCII, not just non-empty: a source that merely mentions the shape in
        // a different order is not a collision.
        TEST_CHECK(V107ChunkScaffoldDelimiterSafe(L"< >> <>", L"<> <>"),
                   "MT3 F2-R4: near-delimiters (< >>, <>) are not collisions");
    }

    // =====================================================================
    // (F2-5) R1/R3/R4 wiring pins. Single-line needles: .gitattributes pins LF
    //        only for two generated files, so a multi-line needle would be
    //        line-ending-fragile under core.autocrlf=true.
    // =====================================================================
    {
        const std::filesystem::path tc_path =
            ResolveRepoFile(L"src\\engine_core\\translation_common.cpp");
        TEST_CHECK(!tc_path.empty(),
                   "MT3 F2: translation_common.cpp resolvable for the wiring pins");
        if (tc_path.empty()) {
            std::cout << "[SKIP] translation_common.cpp not resolvable; wiring pins skipped"
                      << std::endl;
        } else {
            std::ifstream in(tc_path, std::ios::binary);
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

            // --- F1 wiring (unchanged by R1-R4) ---
            const size_t sts_pos = src.find("const bool single_token_source =");
            const size_t sts_exempt =
                src.find("!V109IsSpacelessScriptSentence(source_cp, TextScriptClasses(source));");
            TEST_CHECK(sts_pos != std::string::npos && sts_exempt != std::string::npos &&
                           sts_exempt - sts_pos < 260 &&
                           src.substr(sts_pos, sts_exempt + 70 - sts_pos)
                               .find("find_first_of(L\" \\t\\r\\n\") == std::wstring_view::npos &&")
                               != std::string::npos,
                       "MT3 F1: the spaceless-script exemption conjoins single_token_source");
            TEST_CHECK(count_occurrences(src, "V109IsSpacelessScriptSentence(") == 2,
                       "MT3 F1: both sibling predicates share the ONE exemption helper");

            // --- R1: the shared table is back to exactly the two XML pairs ---
            const size_t tbl_pos = src.find("static constexpr std::string_view kContextBlocks[][2] = {");
            const size_t tbl_end = tbl_pos == std::string::npos ? std::string::npos
                                                               : src.find("};", tbl_pos);
            const std::string table = (tbl_pos != std::string::npos && tbl_end != std::string::npos)
                ? src.substr(tbl_pos, tbl_end - tbl_pos) : std::string();
            TEST_CHECK(!table.empty() && table.find("<<<") == std::string::npos &&
                           table.find(">>>") == std::string::npos &&
                           count_occurrences(table, "{\"") == 2,
                       "MT3 F2-R1: kContextBlocks carries ONLY the two <context> pairs (F-03 closed)");

            // --- R1: dedicated function, one definition + one call, no reuse ---
            TEST_CHECK(count_occurrences(src, "bool StripLeadingChunkScaffold(") == 1 &&
                           count_occurrences(src, "StripLeadingChunkScaffold(text, source)") == 1,
                       "MT3 F2-R1: the scaffold stripper is defined once and invoked from exactly one place (the C2 sequence helper)");
            // The shared stripper is now definition + the pinned context arm +
            // the ONE co-leak re-pass inside the sequence helper. Every call is
            // still guarded; no third direct arm appeared at the call site.
            TEST_CHECK(count_occurrences(src, "StripLeakedContextBlocks(") == 3,
                       "MT3 F2-R1/C2: shared stripper = definition + pinned context arm + one co-leak re-pass");
            TEST_CHECK(count_occurrences(src, "StripLeakedContextBlocks(trimmed_u8, src_u8)") == 1,
                       "MT3 F2-R1: exactly one direct trimmed_u8 call (the byte-pinned arm)");
            TEST_CHECK(count_occurrences(src, "StripLeakedContextBlocks(text, source)") == 1,
                       "MT3 F2-C2: the co-leak re-pass runs once, inside the sequence helper");
            // The byte-pinned 261203_0001 statement is UNTOUCHED by this round.
            TEST_CHECK(src.find("if (!request_context_w.empty() && StripLeakedContextBlocks(trimmed_u8, src_u8))")
                           != std::string::npos,
                       "MT3 F2-R1: the pinned request-context statement is byte-intact");
            // No verbatim label strip anywhere (the anchor stays structural).
            TEST_CHECK(src.find("find(L\"<<<PREVIOUS") == std::string::npos &&
                           src.find("find(\"PREVIOUS") == std::string::npos &&
                           src.find("find(L\"PREVIOUS") == std::string::npos &&
                           src.find("find(\"<<<PREVIOUS") == std::string::npos,
                       "MT3 F2: no verbatim label strip exists (the anchor is structural)");
            // The dedicated stripper keeps its own source-prefix guard.
            TEST_CHECK(count_occurrences(src, "StartsWithAsciiNoCase(src_view, kOpen)") == 1,
                       "MT3 F2-R1: the dedicated stripper carries the prefix guard");

            // --- R3: the arm is gated on prev_chunk_context ONLY ---
            // NOTE: a whole-file count of "!request_context_w.empty()" is NOT a
            // valid pin here - the token legitimately appears in the prompt
            // splice, in the pinned 261203_0001 arm, and in prose. The real
            // assertion is local: the scaffold arm's own condition must not
            // carry the request_context_w disjunct (F-03).
            const size_t arm = src.find("if (!completion_form && !prev_chunk_context.empty()) {");
            const size_t arm_call = arm == std::string::npos
                ? std::string::npos
                : src.find("V107StripChunkScaffoldThenContext(", arm);
            // The GATE text between "if (" and the call must be free of
            // request_context_w (the F-03 disjunct). Passing request_context_w
            // as the helper's context_injected ARGUMENT below is a different
            // thing: it guards only the co-leak re-pass, never the scaffold pass.
            const std::string gate =
                (arm != std::string::npos && arm_call != std::string::npos)
                    ? src.substr(arm, arm_call - arm) : std::string("##");
            TEST_CHECK(arm != std::string::npos && arm_call != std::string::npos &&
                           gate.find("request_context_w") == std::string::npos,
                       "MT3 F2-R3: the scaffold arm gate carries no request_context_w disjunct");
            TEST_CHECK(src.find("trimmed_u8, src_u8, !request_context_w.empty())") !=
                           std::string::npos,
                       "MT3 F2-C2: the co-leak re-pass is handed the context_injected guard");

            // --- R4: suppression applied where prev_chunk_context is built,
            //     and the v107:455 emitter pin still resolves ---
            TEST_CHECK(count_occurrences(src,
                           "!V107ChunkScaffoldDelimiterSafe(chunks[k - 1], chunks[k])") == 1,
                       "MT3 F2-R4: the injection site consults the delimiter predicate");
            TEST_CHECK(src.find("BuildV107PrevChunkContextPrefix(chunks[k - 1])") != std::string::npos,
                       "MT3 F2-R4: the v0.10.7 U4 emitter pin (v107:455) still resolves");

            // --- Ordering: role -> context strip -> scaffold SEQUENCE -> colon
            //     -> rung1_empty read, so empty-after-strip still fails closed.
            //     The scan MUST start from context_pos: the sequence helper's
            //     definition sits far earlier in the file, and matching it would
            //     turn this into an ordering assertion about a declaration.
            const size_t role_pos = src.find("StripLeadingRoleHeader(trimmed_u8");
            const size_t context_pos =
                src.find("if (!request_context_w.empty() && StripLeakedContextBlocks(trimmed_u8, src_u8))");
            const size_t scaffold_pos =
                src.find("V107StripChunkScaffoldThenContext(", context_pos);
            const size_t colon_pos = src.find("ShouldStripLeadingColon(trimmed_u8, src_u8)");
            const size_t empty_pos = src.find("const bool rung1_empty = trimmed_u8.empty();");
            TEST_CHECK(role_pos != std::string::npos && context_pos != std::string::npos &&
                           scaffold_pos != std::string::npos && colon_pos != std::string::npos &&
                           empty_pos != std::string::npos && role_pos < context_pos &&
                           context_pos < scaffold_pos && scaffold_pos < colon_pos &&
                           colon_pos < empty_pos,
                       "MT3 F2-R3: the scaffold strip runs after role/context stripping and before "
                       "the colon cleanup and the rung1_empty acceptance read");

            // --- Diagnostics: 064 renamed to the scaffold-only wording, 063 intact ---
            TEST_CHECK(count_occurrences(src, "ENGINE/Translate/064:") == 1 &&
                           count_occurrences(src, "ENGINE/Translate/063:") == 1,
                       "MT3 F2-R1: each arm keeps exactly one shape-only diagnostic");
            TEST_CHECK(src.find("ENGINE/Translate/064: stripped a leading chunk-scaffold block "
                                "from the rung-1 output (shape-only) removed_bytes=%zu")
                           != std::string::npos,
                       "MT3 F2-R1: diagnostic 064 is scaffold-only and prints byte COUNTS");
            TEST_CHECK(src.find("ENGINE/Translate/063: stripped leaked <context>/<context_translation> "
                                "blocks from the %s output (shape-only)")
                           != std::string::npos,
                       "MT3 F2-F-03: diagnostic 063 wording is unchanged (two XML tags only)");
        }

        // The hpp contract must state the split of ownership (C3).
        const std::filesystem::path hpp_path =
            ResolveRepoFile(L"src\\engine_core\\translation_common.hpp");
        if (!hpp_path.empty()) {
            std::ifstream hin(hpp_path, std::ios::binary);
            std::stringstream hss;
            hss << hin.rdbuf();
            const std::string hsrc = hss.str();
            TEST_CHECK(hsrc.find("bool StripLeadingChunkScaffold(") != std::string::npos &&
                           hsrc.find("bool V107ChunkScaffoldDelimiterSafe(") != std::string::npos,
                       "MT3 F2-R1: both new entry points are declared in the contract header");
            const size_t ctx_decl = hsrc.find("bool StripLeakedContextBlocks(");
            // Bound the region by the PRECEDING declaration's semicolon, so the
            // assertion is about the comment block itself and never about an
            // arbitrary character budget (the restatement lengthened it).
            const size_t prev_decl_end =
                hsrc.find(';', hsrc.find("bool StripLeadingChunkScaffold(")) + 1;
            const std::string ctx_contract =
                (ctx_decl != std::string::npos && prev_decl_end > 1 && prev_decl_end < ctx_decl)
                    ? hsrc.substr(prev_decl_end, ctx_decl - prev_decl_end)
                    : std::string();
            TEST_CHECK(!ctx_contract.empty() &&
                           ctx_contract.find("EXACTLY those") != std::string::npos &&
                           ctx_contract.find("StripLeadingChunkScaffold") != std::string::npos &&
                           ctx_contract.find("//") != std::string::npos,
                       "MT3 F2-C3: the shared stripper's contract is restated as two XML tags only");
            TEST_CHECK(ctx_contract.find("bool ") == std::string::npos,
                       "MT3 F2-C3: the restated block is pure comment, no declaration smuggled in");
        }
    }

    // =====================================================================
    // (F2-6) C1/C2 arm-level end-to-end: a CURRENT-source "<<<literal>>>" must
    //        survive the whole chunk pipeline, not just the stripper. This is the
    //        property the verifier demanded as the C1 pin: R4 removes the scaffold
    //        entirely (so the stripper can never be the thing that deletes user
    //        text), with the prefix/content guards only as a second layer. Modelled
    //        headlessly from the two production expressions in
    //        translation_common.cpp (the injection gate + the output arm).
    // =====================================================================
    {
        // Composes the REAL production symbols, never a local copy of the order:
        //   gate   : prev_chunk_context = (k == 0 ||
        //              !V107ChunkScaffoldDelimiterSafe(chunks[k-1], chunks[k]))
        //              ? L"" : BuildV107PrevChunkContextPrefix(chunks[k-1])
        //   arm    : if (!completion_form && !prev_chunk_context.empty())
        //              V107StripChunkScaffoldThenContext(trimmed_u8, src_u8,
        //                                                !request_context_w.empty())
        // (G-08, 261111_0001 round-2: a test that re-implements the production
        // condition stays green when that condition is reverted.)
        auto pipeline = [](std::wstring_view prev, std::wstring_view current,
                           std::wstring model_answer,
                           bool context_injected = false)
            -> std::pair<bool, std::wstring> {
            const bool injected =
                !prev.empty() && V107ChunkScaffoldDelimiterSafe(prev, current);
            if (!injected) {
                return {false, model_answer}; // arm gate false: nothing is stripped
            }
            std::string text = ToUtf8(model_answer);
            const V107ChunkStripOutcome o = V107StripChunkScaffoldThenContext(
                text, ToUtf8(current), context_injected);
            return {o.scaffold_stripped || o.context_stripped, ToUtf16(text)};
        };


        // F-01 shape: the user's CURRENT chunk carries a <<<DRAFT>>> literal and the
        // model FRONTED its translated form. R4 sees "<<<" in the current chunk and
        // injects nothing, so the strip arm never runs and the literal ships intact.
        // Under the pre-R4 build this deleted the user's text silently.
        {
            const auto r = pipeline(L"clean previous paragraph",
                                    L"Note: <<<DRAFT>>> please keep",
                                    L"<<<초안>>> 유지");
            TEST_CHECK(!r.first && r.second == L"<<<초안>>> 유지",
                       "MT3 F2-C1: a translated user literal survives end-to-end (scaffold never injected)");
        }
        // F-02 shape: the PREVIOUS chunk carries the closer. Injecting it would make
        // the first->>> closer ambiguous, so R4 suppresses the scaffold outright:
        // no echo template enters the prompt and no residual scaffold can ship.
        {
            const auto r = pipeline(L"code: if (a >>> b) return;",
                                    L"current clean chunk",
                                    L"실제 답변");
            TEST_CHECK(!r.first && r.second == L"실제 답변",
                       "MT3 F2-C2: a prev chunk containing >>> suppresses the scaffold entirely");
        }
        // The ordinary case still strips: the fix stays effective for clean pairs.
        {
            const auto r = pipeline(L"이전 문단", L"현재 문단",
                                    L"<<<이전 출처>>> 실제 번역");
            TEST_CHECK(r.first && r.second == L"실제 번역",
                       "MT3 F2-C1: with a clean chunk pair the real leak still strips");
        }
        // Suppression is per-chunk, not global: chunk k is blocked, chunk k+1 (both
        // sides clean again) gets its continuity prefix back.
        {
            const bool k_blocked = V107ChunkScaffoldDelimiterSafe(L"has >>> inside", L"next");
            const bool k_next_ok = V107ChunkScaffoldDelimiterSafe(L"next", L"and next");
            TEST_CHECK(!k_blocked && k_next_ok,
                       "MT3 F2-R4: suppression is per-chunk and does not disable the feature globally");
        }
    }

    // =====================================================================
    // (F2-7) R3-C1 (P1): an ENGAGED-but-EMPTY chunk part is a FAILURE, so a
    //        chunk whose decode came back empty on both rungs fails the WHOLE
    //        request instead of silently vanishing from the stitch.
    //        The condition is the production helper V107ChunkPartFailed, and the
    //        loop below composes it exactly as the chunk loop does (G-08).
    // =====================================================================
    {
        // Mirrors translation_common.cpp:
        //   const std::optional<std::string> part = translate_once(chunks[k], ...);
        //   if (V107ChunkPartFailed(part)) { DIAG 066; return {}; }
        //   stitched += ToUtf16(*part); stitched += separators[k];
        auto stitch = [](const std::vector<std::wstring>& separators,
                         const std::vector<std::optional<std::string>>& parts)
            -> std::optional<std::wstring> {
            std::wstring stitched;
            for (size_t k = 0; k < parts.size(); ++k) {
                if (V107ChunkPartFailed(parts[k])) {
                    return std::optional<std::wstring>(); // honest whole-request failure
                }
                stitched += ToUtf16(*parts[k]);
                stitched += separators[k];
            }
            return stitched;
        };
        // Production appends EACH chunk's own trailing delimiter after its part
        // (stitched += ToUtf16(*part); stitched += chunk_trailing_separators[k]),
        // so for three blank-line-separated paragraphs the separators are
        // {"\n\n", "\n\n", ""} - the last chunk's delimiter is empty.
        const std::vector<std::wstring> seps = {L"\n\n", L"\n\n", L""};

        // The three-part happy path.
        {
            const auto r = stitch(seps, {std::optional<std::string>("one"),
                                         std::optional<std::string>("two"),
                                         std::optional<std::string>("three")});
            TEST_CHECK(r.has_value() && *r == L"one\n\ntwo\n\nthree",
                       "MT3 R3-C1: a full three-chunk stitch succeeds");
        }
        // THE BUG: an engaged-empty MIDDLE part. With the old `if (!part)` guard
        // this returned "one\n\n\n\nthree" (status Ok, middle chunk silently
        // dropped); it must now fail the whole request.
        {
            const auto r = stitch(seps, {std::optional<std::string>("one"),
                                         std::optional<std::string>(""),
                                         std::optional<std::string>("three")});
            TEST_CHECK(!r.has_value(),
                       "MT3 R3-C1: an engaged-empty chunk part fails the whole request (never a partial stitch)");
        }
        // An engaged-empty FIRST or LAST part fails too (position-independent).
        {
            const auto r1 = stitch(seps, {std::optional<std::string>(""),
                                          std::optional<std::string>("two"),
                                          std::optional<std::string>("three")});
            const auto r2 = stitch(seps, {std::optional<std::string>("one"),
                                          std::optional<std::string>("two"),
                                          std::optional<std::string>("")});
            TEST_CHECK(!r1.has_value() && !r2.has_value(),
                       "MT3 R3-C1: an empty leading or trailing chunk part also fails the request");
        }
        // The pre-existing nullopt behaviour is unchanged.
        {
            const auto r = stitch(seps, {std::optional<std::string>("one"),
                                         std::optional<std::string>(),
                                         std::optional<std::string>("three")});
            TEST_CHECK(!r.has_value(), "MT3 R3-C1: the nullopt arm still fails the request (unchanged)");
        }
        // Direct helper pins (the two-term condition, both directions).
        TEST_CHECK(V107ChunkPartFailed(std::optional<std::string>()),
                   "MT3 R3-C1: nullopt is a failure");
        TEST_CHECK(V107ChunkPartFailed(std::optional<std::string>("")),
                   "MT3 R3-C1: an engaged EMPTY optional is a failure");
        TEST_CHECK(!V107ChunkPartFailed(std::optional<std::string>("x")),
                   "MT3 R3-C1: a non-empty part is the only success");
        // The engaged-empty is REACHABLE, not hypothetical: the ladder's single
        // engaged return hands back its (possibly empty) trimmed buffer, and
        // ClassifyTranslationOutput documents "empty is the ladder's own
        // concern" by returning None for empty input.
        TEST_CHECK(ClassifyTranslationOutput(L"", L"anything", "EN") == OutputRejectReason::None,
                   "MT3 R3-C1: the classifier is inert on empty by design, which is WHY the loop must reject it");
        // Wiring: the loop must actually consult the helper, and the single-shot
        // path must NOT (there the empty wstring already maps to engine_failed).
        {
            const std::filesystem::path tc_path =
                ResolveRepoFile(L"src\\engine_core\\translation_common.cpp");
            if (!tc_path.empty()) {
                std::ifstream in(tc_path, std::ios::binary);
                std::stringstream ss;
                ss << in.rdbuf();
                const std::string src = ss.str();
                TEST_CHECK(src.find("if (V107ChunkPartFailed(part)) {") != std::string::npos,
                           "MT3 R3-C1: the chunk loop guards on the shared helper");
                TEST_CHECK(src.find("const std::optional<std::string> single = translate_once(") !=
                               std::string::npos &&
                               src.find("if (!single) {") != std::string::npos,
                           "MT3 R3-C1: the single-shot path keeps its nullopt-only guard (its empty result is caught by the worker)");
                TEST_CHECK(src.find("ENGINE/Translate/066:") != std::string::npos &&
                               src.find("never a partial stitch") != std::string::npos,
                           "MT3 R3-C1: the empty-chunk failure has its own shape-only diagnostic");
            }
        }
    }

    // =====================================================================
    // (F2-8) R3-C2 (P2): the scaffold-first CO-LEAK. The prompt splices the
    //        request context into the user text and THEN prepends the scaffold,
    //        so the model's reading-order echo is "[scaffold][context]answer".
    //        Both strippers are leading-only for their OWN block type, so a
    //        single ordered pass is needed; it is owned by the production
    //        sequence helper, not by a copy here.
    // =====================================================================
    {
        // The emitter's exact block, then a co-leaked <context> pair, then text.
        const std::string scaffold =
            "<<<PREVIOUS SOURCE (read-only context, do not translate again):\n"
            "prev body\n>>>\n\n";

        // C2 THE CASE: scaffold leading + context behind it.
        {
            std::string text = scaffold + "<context>x</context>real answer";
            const V107ChunkStripOutcome o =
                V107StripChunkScaffoldThenContext(text, "current chunk", true);
            TEST_CHECK(o.scaffold_stripped && o.context_stripped && text == "real answer",
                       "MT3 R3-C2: a scaffold-first co-leak strips BOTH blocks");
        }
        // Without an injected request context the re-pass must NOT run: a
        // <context> literal is then the user's own content, not an echo.
        {
            std::string text = scaffold + "<context>x</context>real answer";
            const V107ChunkStripOutcome o =
                V107StripChunkScaffoldThenContext(text, "current chunk", false);
            TEST_CHECK(o.scaffold_stripped && !o.context_stripped &&
                           text == "<context>x</context>real answer",
                       "MT3 R3-C2: with no request context injected the user's <context> literal is preserved");
        }
        // Context-first needs no re-pass (the pinned arm already handled it):
        // the helper must be a no-op, proving the re-pass is conditional on an
        // actual scaffold removal rather than a blind second sweep.
        {
            std::string text = "<context>x</context>real answer";
            const V107ChunkStripOutcome o =
                V107StripChunkScaffoldThenContext(text, "current chunk", true);
            TEST_CHECK(!o.scaffold_stripped && !o.context_stripped &&
                           text == "<context>x</context>real answer",
                       "MT3 R3-C2: a context-first output is untouched by the helper (the pinned arm owns it)");
        }
        // Both-prefix, translated scaffold prose + multiple context pairs.
        {
            std::string text =
                "<<<이전 출처 (읽기 전용 맥락, 다시 번역하지 마세요): 이전 문단 >>>"
                "<context>a</context> <context_translation>b</context_translation>실제 답변";
            const V107ChunkStripOutcome o = V107StripChunkScaffoldThenContext(
                text, "다음 문단", true);
            TEST_CHECK(o.scaffold_stripped && o.context_stripped && text == "실제 답변",
                       "MT3 R3-C2: translated scaffold + multi-pair context co-leak strips to the answer");
        }
        // Guards survive the sequence: a source opening with the scaffold literal
        // is never edited, and neither is a block the source itself introduces.
        {
            std::string text = "<<<user text>>> more";
            const V107ChunkStripOutcome o =
                V107StripChunkScaffoldThenContext(text, "<<<user text>>> something", true);
            TEST_CHECK(!o.scaffold_stripped && !o.context_stripped &&
                           text == "<<<user text>>> more",
                       "MT3 R3-C2: the source-prefix guard holds through the sequence");
        }
        {
            std::string text = "<context>user text</context> Hello";
            const V107ChunkStripOutcome o =
                V107StripChunkScaffoldThenContext(text, "<context>user text</context> x", true);
            TEST_CHECK(!o.scaffold_stripped && !o.context_stripped &&
                           text == "<context>user text</context> Hello",
                       "MT3 R3-C2: the content guard holds through the sequence");
        }
        // Byte accounting stays per-block so DIAG 064 cannot be inflated by the
        // co-leak pass (shape-only diagnostics must keep meaning one thing).
        {
            std::string text = scaffold + "<context>xyz</context>ans";
            const std::size_t total = text.size();
            const V107ChunkStripOutcome o =
                V107StripChunkScaffoldThenContext(text, "cur", true);
            TEST_CHECK(o.scaffold_bytes == scaffold.size() &&
                           o.context_bytes == std::string("<context>xyz</context>").size() &&
                           o.scaffold_bytes + o.context_bytes + text.size() == total,
                       "MT3 R3-C2: per-block removed_bytes are exact and non-overlapping");
        }
        // Empty-after-strip still fails closed (both blocks only).
        {
            std::string text = scaffold + "<context>x</context>";
            const V107ChunkStripOutcome o =
                V107StripChunkScaffoldThenContext(text, "cur", true);
            TEST_CHECK(o.scaffold_stripped && o.context_stripped && text.empty(),
                       "MT3 R3-C2: blocks-only output empties, so the rung1_empty path fails it closed");
        }
    }

    // =====================================================================
    // (F2-9) R3-C3 (optional P3 hardening): FULLWIDTH triple delimiters are an
    //        ADDITIONAL injection-suppression trigger. Adopted only in the
    //        fail-safe direction (suppress = lose continuity for that chunk,
        //        never touch content); the STRIP side stays ASCII-exact, which is
    //        what keeps R4's "a leading <<< is provably the injected scaffold"
    //        guarantee byte-exact (the verifier refuted normalization for that).
    // =====================================================================
    {
        TEST_CHECK(V107ChunkScaffoldDelimiterSafe(L"clean prev", L"clean cur"),
                   "MT3 R3-C3: a fully clean pair still injects (baseline)");
        TEST_CHECK(!V107ChunkScaffoldDelimiterSafe(L"prev has ＜＜＜ mark", L"cur"),
                   "MT3 R3-C3: prev containing fullwidth ＜＜＜ suppresses");
        TEST_CHECK(!V107ChunkScaffoldDelimiterSafe(L"prev has ＞＞＞ mark", L"cur"),
                   "MT3 R3-C3: prev containing fullwidth ＞＞＞ suppresses");
        TEST_CHECK(!V107ChunkScaffoldDelimiterSafe(L"clean prev", L"cur has ＜＜＜ lit"),
                   "MT3 R3-C3: current containing fullwidth ＜＜＜ suppresses");
        // A mixed-width run is NOT a triple: the rule keys on three identical
        // characters, so ＜<＜ (only one fullwidth) is not a collision. Pinned so
        // the hardening stays cheap and does not swallow everyday text.
        TEST_CHECK(V107ChunkScaffoldDelimiterSafe(L"prev ＜<＜ mix", L"cur"),
                   "MT3 R3-C3: a mixed-width ＜<＜ run is not a triple and does not suppress");
        // Two fullwidth opens are likewise short of a triple.
        TEST_CHECK(V107ChunkScaffoldDelimiterSafe(L"prev ＜＜ two", L"cur"),
                   "MT3 R3-C3: ＜＜ (two) is not a triple and does not suppress");
        // ASYMMETRY is preserved for the fullwidth rule too: a current chunk
        // carrying only fullwidth closers keeps its continuity prefix, exactly as
        // the ASCII rule does (pin C-ASYM's counterpart).
        TEST_CHECK(V107ChunkScaffoldDelimiterSafe(L"clean prev", L"answer: a ＞＞＞ b"),
                   "MT3 R3-C3: a current-only fullwidth >>> does NOT suppress (asymmetry by design)");
        // Strippers stay ASCII-only: normalizing them would re-open F-01, so this
        // pins that a fullwidth echo is PRESERVED, never stripped.
        {
            std::string text = "＜＜＜label＞＞＞ 실제 답변";
            const bool changed = StripLeadingChunkScaffold(text, "cur");
            TEST_CHECK(!changed && text == "＜＜＜label＞＞＞ 실제 답변",
                       "MT3 R3-C3: the strip side stays ASCII-exact - a fullwidth literal is never deleted");
        }
        {
            std::string text = "＜＜＜label＞＞＞ 실제 답변";
            const bool changed = StripLeakedContextBlocks(text, "cur");
            TEST_CHECK(!changed && text == "＜＜＜label＞＞＞ 실제 답변",
                       "MT3 R3-C3: the request-context stripper is likewise fullwidth-inert");
        }
    }
    // =====================================================================
    // (F2-10) R3a: a PROVABLY INJECTED leading opener with NO closer must fail
    //         the chunk CLOSED - never be resolved by an opener-only erase.
    //         This closes the R3 report's open item: the live co-leak run showed
    //         one unclosed scaffold echo surviving (content DUPLICATED, not
    //         deleted). Erasing from the opener would eat the rest of the answer
    //         - exactly the F-01 silent-deletion vector the R2 rework closed -
    //         so the only safe resolution is an honest whole-request failure.
    // =====================================================================
    {
        // --- the predicate itself: attribution + the no-closer condition ---
        TEST_CHECK(V107LeadingScaffoldUnclosed("<<<\xEC\x9D\xB4\xEC\xA0\x84 \xEC\xB6\x9C\xEC\xB2\x98: \xEC\x9D\xB4\xEC\xA0\x84 \xEB\xAC\xB8\xEB\x8B\xA8", "next chunk"),
                   "MT3 R3a: a leading opener with no closer is detected");
        TEST_CHECK(!V107LeadingScaffoldUnclosed("<<<label>>> real", "next chunk"),
                   "MT3 R3a: a CLOSED block is the strip's job, not a failure");
        TEST_CHECK(!V107LeadingScaffoldUnclosed("real answer <<<label", "next chunk"),
                   "MT3 R3a: a mid-answer opener is user content, never a failure");
        TEST_CHECK(!V107LeadingScaffoldUnclosed("<<<label", "<<<own literal>>> source"),
                   "MT3 R3a: a source opening with the literal is never claimed (belt, independent of R4)");
        // The predicate trims with the SAME helper the strippers use, so a
        // whitespace-prefixed unclosed echo is still the injected block and must
        // still fail closed (the sibling strip is likewise whitespace-tolerant).
        TEST_CHECK(V107LeadingScaffoldUnclosed("   \t\r\n<<<label", "next chunk"),
                   "MT3 R3a: leading whitespace is skipped with the strippers' own rule");
        TEST_CHECK(!V107LeadingScaffoldUnclosed("   \t\r\n<<<label>>> real", "next chunk"),
                   "MT3 R3a: whitespace-prefixed but CLOSED -> the strip resolves it, no failure");
        // A SOURCE that only hides its opener behind whitespace is still content.
        TEST_CHECK(!V107LeadingScaffoldUnclosed("<<<label", "  \t<<<own>>> source"),
                   "MT3 R3a: the source-side belt is whitespace-tolerant too");
        TEST_CHECK(!V107LeadingScaffoldUnclosed("no delimiters at all", "next chunk"),
                   "MT3 R3a: an ordinary answer is untouched by the predicate");
        // The predicate never modifies anything (no erase anywhere in it) and is
        // idempotent: calling it twice gives the same answer for the same input.
        {
            const std::string t = "<<<unclosed echo";
            const std::string s = "clean current chunk";
            TEST_CHECK(V107LeadingScaffoldUnclosed(t, s) && V107LeadingScaffoldUnclosed(t, s),
                       "MT3 R3a: the predicate is pure/idempotent and takes views (cannot erase)");
        }
        // Fullwidth echo: the strippers stay ASCII-exact, so a fullwidth leading
        // opener is NOT claimed as ours - it must NOT fail the request closed.
        {
            std::string wide = "＜＜＜label＞＞＞ 실제 답변";
            const bool unclosed = V107LeadingScaffoldUnclosed(wide, "cur");
            const bool changed = StripLeadingChunkScaffold(wide, "cur");
            TEST_CHECK(!unclosed && !changed && wide == "＜＜＜label＞＞＞ 실제 답변",
                       "MT3 R3a: a fullwidth leading run is not claimed - no spurious failure, no deletion");
        }
        // An opener with a SINGLE '>' tail is still unclosed (no ">>>" run).
        {
            const std::string t = "<<<label with a > and >> but no triple";
            TEST_CHECK(V107LeadingScaffoldUnclosed(t, "cur"),
                       "MT3 R3a: '>' / '>>' do not close the block (only '>>>' does)");
        }

        // --- composition: the arm's failure becomes C1's whole-request failure ---
        // Mirrors the production chain: scaffold arm -> nullopt -> the chunk
        // loop's V107ChunkPartFailed -> return {} (engine_failed), and proves the
        // text is NOT erased on the way (no opener-only erase).
        auto chunk_pipeline = [](std::wstring_view prev, std::wstring_view current,
                                 std::wstring model_answer, bool context_injected)
            -> std::pair<bool, std::wstring> {
            const bool injected =
                !prev.empty() && V107ChunkScaffoldDelimiterSafe(prev, current);
            if (!injected) {
                return {true, model_answer}; // arm never runs: answer ships intact
            }
            std::string text = ToUtf8(model_answer);
            const V107ChunkStripOutcome o = V107StripChunkScaffoldThenContext(
                text, ToUtf8(current), context_injected);
            (void)o;
            if (V107LeadingScaffoldUnclosed(text, ToUtf8(current))) {
                // production: DIAG 067 then `return std::nullopt;`. nullopt
                // hits the C1 guard in the chunk loop, so the WHOLE request
                // fails; the text is handed back unchanged to prove that
                // failing closed never erases user text.
                return {false, ToUtf16(text)};
            }
            return {true, ToUtf16(text)};
        };
        {
            // A chunk decode that OPENS by reciting the injected block and
            // never emits its closer - the live co-leak residual shape, made
            // leading so the arm can attribute it with certainty.
            const std::wstring echo =
                L"<<<이전 출처 (읽기 전용 콘텐츠, 다시 번역하지 마세요): 문단2시작 분기 보고서";
            const auto r = chunk_pipeline(L"clean prev", L"clean current", echo, true);
            TEST_CHECK(!r.first,
                       "MT3 R3a: the unclosed injected echo fails the request (status Ok + duplication is gone)");
            TEST_CHECK(r.second == echo,
                       "MT3 R3a: failing closed does NOT erase the user text - the text survives for the honest failure path");
        }
        {
            // Closed co-leak still succeeds and still strips both blocks.
            const std::wstring ok =
                L"<<<이전 출처>>> <context>x</context>실제 답변";
            const auto r = chunk_pipeline(L"clean prev", L"clean current", ok, true);
            TEST_CHECK(r.first && r.second == L"실제 답변",
                       "MT3 R3a: a closed co-leak still succeeds and strips both (no over-refusal)");
        }
        {
            // Suppressed pair (current carries the literal) -> arm never runs,
            // so the user's own unclosed literal ships intact and the request
            // SUCCEEDS: the fail-closed path cannot touch user text.
            const std::wstring user = L"Note: <<<DRAFT>>> keep this";
            const auto r = chunk_pipeline(L"clean prev", L"Note: <<<DRAFT>>> keep this", user, true);
            TEST_CHECK(r.first && r.second == user,
                       "MT3 R3a: with R4 suppression the user's own unclosed literal ships intact and succeeds");
        }

        // --- wiring pins: the decision is made, the erase is NOT ---
        {
            const std::filesystem::path tc_path =
                ResolveRepoFile(L"src\\engine_core\\translation_common.cpp");
            if (tc_path.empty()) {
                std::cout << "[SKIP] translation_common.cpp not resolvable; R3a wiring pins skipped"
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
                TEST_CHECK(count_occurrences(src, "bool V107LeadingScaffoldUnclosed(") == 1 &&
                               count_occurrences(src, "V107LeadingScaffoldUnclosed(") == 2,
                           "MT3 R3a: the predicate has one definition and exactly one call site");
                // The arm runs the strip, then fails closed on an unclosed lead.
                const size_t arm =
                    src.find("if (!completion_form && !prev_chunk_context.empty()) {");
                // Exactly ONE guard call site, and it runs AFTER the strip: a
                // pre-strip check would let a "closed-then-dangling" echo ship
                // the dangling part (the closer exists up front, so the
                // predicate sees nothing), which is the leak this closes.
                TEST_CHECK(count_occurrences(
                               src, "V107LeadingScaffoldUnclosed(trimmed_u8, src_u8)") == 1,
                           "MT3 R3a: the unclosed guard has exactly one call site");
                const size_t guard = arm == std::string::npos
                    ? std::string::npos
                    : src.find("if (V107LeadingScaffoldUnclosed(trimmed_u8, src_u8)) {", arm);
                const size_t seq_call = arm == std::string::npos
                    ? std::string::npos
                    : src.find("V107StripChunkScaffoldThenContext(", arm);
                TEST_CHECK(arm != std::string::npos && seq_call != std::string::npos &&
                               guard != std::string::npos && guard > seq_call,
                           "MT3 R3a: the guard runs after the strip, so a closed block is resolved first");
                const size_t nullopt = guard == std::string::npos
                    ? std::string::npos
                    : src.find("return std::nullopt;", guard);
                const size_t colon = src.find("ShouldStripLeadingColon(trimmed_u8, src_u8)");
                const size_t empty_read = src.find("const bool rung1_empty = trimmed_u8.empty();");
                TEST_CHECK(arm != std::string::npos && guard != std::string::npos &&
                               nullopt != std::string::npos && colon != std::string::npos &&
                               empty_read != std::string::npos && guard < nullopt &&
                               nullopt < colon && colon < empty_read,
                           "MT3 R3a: the fail-closed return sits inside the scaffold arm, before the colon cleanup and the rung1_empty read");
                // NO OPENER-ONLY ERASE was added: the two strip functions keep
                // exactly their two erase sites, and nothing erases trimmed_u8
                // from an opener offset.
                TEST_CHECK(count_occurrences(src, "text.erase(0, leading + cursor);") == 2 &&
                               src.find("erase(0, leading + open") == std::string::npos &&
                               src.find("trimmed_u8.erase(0, leading") == std::string::npos,
                           "MT3 R3a: no opener-only erase exists - the fix fails closed instead");
                // The guard's OWN body must fail closed and must not erase: this
                // is what stops a future "just drop the opener" fix from
                // re-opening F-01 while still passing every behavioural pin.
                const std::string guard_body = src.substr(guard, nullopt + 21 - guard);
                TEST_CHECK(guard_body.find("return std::nullopt;") != std::string::npos &&
                               guard_body.find(".erase(") == std::string::npos &&
                               guard_body.find("erase(") == std::string::npos,
                           "MT3 R3a: the guard body returns nullopt and erases nothing");
                TEST_CHECK(count_occurrences(src, "ENGINE/Translate/067:") == 1 &&
                               src.find("no erase, never a partial stitch") != std::string::npos,
                           "MT3 R3a: the fail-closed path has its own shape-only diagnostic (067)");
                // The R3 arm gate still carries no request_context_w DISJUNCT
                // (the guard window ends before the sequence call's argument).
                const size_t arm_call =
                    src.find("V107StripChunkScaffoldThenContext(", arm);
                TEST_CHECK(arm_call != std::string::npos &&
                               src.substr(arm, arm_call - arm).find("request_context_w") ==
                                   std::string::npos,
                           "MT3 R3a: the widened arm keeps the prev-only gate (R3 unchanged)");
            }
        }
    }
    std::cout << "[DONE] MT3 final-package F1/F2 fixes: "
              << (g_failed_count == failures_before ? "all checks passed" : "FAILURES DETECTED")
              << std::endl;
}
