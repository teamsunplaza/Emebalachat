// 261209_0001 U6 (v0.10.13): paste-ledger consumer of the config Type target
// revision. The U5 unit (tests/target_revision_tests.inc) pins the producer:
// AppConfig::Snapshot::type_target_revision advances ONLY on an actual Type
// target value change (source-only writes, same-value re-picks, theme/UI
// writes never advance; A->B->A increments twice; a config load resets to
// zero). This suite pins the consumer: the worker's typing-ledger presence
// test (PasteLedgerTargetRevisionMatches in src/worker.hpp) extends the
// (same HWND, has text) pair with the SAME revision, so a target change
// A->B between the paste and the next Enter disables the stale ExactMatch /
// PrefixWithTail / REQ-F5-promote arms and routes the capture to the normal
// no-ledger re-translation path. The behavioral tests below compose the REAL
// worker predicates (never re-derived simulations): presence is modelled with
// the same expression shape as worker.cpp's gate, and the verdict/slice/K
// decisions run through AnalyzeCaptureVsLastPaste /
// EffectiveSliceKForVerdict / PastedPrefixNeedsSkip / EmptyCapturePromotesToSend
// themselves. The common runner registration is intentionally deferred to the
// parent. All checks are content-free: fixture strings stand in for user text.
namespace paste_ledger_target_revision_tests {

namespace {

// Model of the worker's typing-ledger state (src/worker.hpp PipelineWorker
// members), carrying ONLY what the U6 decision path reads. store()/clear()
// mirror the worker.cpp contract: every field is written/reset adjacent at
// the two paste-success stores, the two clear sites, and the smart-bypass
// re-anchor leaves the revision untouched (the paste identity - and the
// target it was produced under - does not change when the remembered text is
// merely extended).
struct TypeLedgerModel {
    HWND hwnd = nullptr;
    std::wstring text;
    std::wstring canonical;
    DWORD end_offset = kEditCaretUnknown;
    std::uint64_t type_target_revision = 0;

    bool has_text() const { return !canonical.empty(); }

    void store(HWND h, const std::wstring& pasted, std::uint64_t snap_revision) {
        hwnd = h;
        text = pasted;
        canonical = CanonicalFormForLedger(pasted);
        end_offset = 42; // any != kEditCaretUnknown: the paste-end sample
        type_target_revision = snap_revision;
    }

    // The WS2 smart-bypass re-anchor (worker.cpp): extends the remembered
    // text to cover bytes typed after a bypassed Enter. The revision member
    // is deliberately NOT rewritten - see the header contract.
    void reanchor(const std::wstring& extended) {
        text = extended;
        canonical = CanonicalFormForLedger(extended);
    }

    void clear() {
        hwnd = nullptr;
        text.clear();
        canonical.clear();
        end_offset = kEditCaretUnknown;
        type_target_revision = 0;
    }

    // Same expression shape as the worker.cpp presence gate.
    bool present_for(HWND task_hwnd, std::uint64_t snap_revision) const {
        return has_text() &&
               PasteLedgerTargetRevisionMatches(hwnd, task_hwnd,
                                                type_target_revision,
                                                snap_revision);
    }

    // Same expression shape as the worker.cpp REQ-F5 validity test.
    bool valid_for(HWND task_hwnd, std::uint64_t snap_revision) const {
        return PasteLedgerTargetRevisionMatches(hwnd, task_hwnd,
                                                type_target_revision,
                                                snap_revision) &&
               (end_offset != kEditCaretUnknown);
    }
};

// Distinct synthetic handles (namespace-scope const with dynamic init:
// reinterpret_cast is not a constant expression, so these cannot be constexpr).
const HWND kHwndA = reinterpret_cast<HWND>(0x10000);
const HWND kHwndB = reinterpret_cast<HWND>(0x20000);

} // namespace

inline void TestPasteLedgerRevisionPredicateMatrix() {
    const int failures_before = g_failed_count;
    // A->B: same window, revision advanced -> refuse.
    TEST_CHECK(!PasteLedgerTargetRevisionMatches(kHwndA, kHwndA, 1, 2),
               "ledger revision: A->B refuses (same hwnd, different revision)");
    TEST_CHECK(!PasteLedgerTargetRevisionMatches(kHwndA, kHwndA, 2, 1),
               "ledger revision: reverse mismatch refuses");
    // A->A: unchanged revision -> match (send-of-output stays valid).
    TEST_CHECK(PasteLedgerTargetRevisionMatches(kHwndA, kHwndA, 1, 1),
               "ledger revision: same revision matches");
    // HWND isolation: revision equality cannot rescue a cross-window memory.
    TEST_CHECK(!PasteLedgerTargetRevisionMatches(kHwndA, kHwndB, 1, 1),
               "ledger revision: different hwnd refuses even at same revision");
    TEST_CHECK(!PasteLedgerTargetRevisionMatches(kHwndA, kHwndB, 1, 2),
               "ledger revision: different hwnd and revision refuses");
    // A->B->A: the config counter incremented twice (U5 pins that), so the
    // round-tripped A can never alias the pre-round-trip identity.
    TEST_CHECK(!PasteLedgerTargetRevisionMatches(kHwndA, kHwndA, 1, 3),
               "ledger revision: A->B->A refuses (two increments, no aliasing)");
    // Both-untargeted test shape: the helper itself does not gate on null;
    // the caller's has_text() gate owns the "no memory" case.
    TEST_CHECK(PasteLedgerTargetRevisionMatches(nullptr, nullptr, 0, 0),
               "ledger revision: untargeted test pair matches at zero");
    // Exhaustive 2-bit loop over (hwnd same, revision same).
    for (int mask = 0; mask < 4; ++mask) {
        const bool hwnd_same = (mask & 1) != 0;
        const bool revision_same = (mask & 2) != 0;
        const HWND ledger_hwnd = kHwndA;
        const HWND task_hwnd = hwnd_same ? kHwndA : kHwndB;
        const std::uint64_t ledger_rev = 5;
        const std::uint64_t snap_rev = revision_same ? 5 : 6;
        TEST_CHECK(PasteLedgerTargetRevisionMatches(ledger_hwnd, task_hwnd,
                                                    ledger_rev, snap_rev) ==
                       (hwnd_same && revision_same),
                   "ledger revision: full hwnd/revision truth table");
    }
    if (g_failed_count == failures_before) {
        std::cout << "[OK] paste ledger revision predicate matrix" << std::endl;
    }
}

inline void TestPasteLedgerAtoBRetranslates() {
    const int failures_before = g_failed_count;
    TypeLedgerModel ledger;
    const std::wstring pasted = L"hello world";
    ledger.store(kHwndA, pasted, /*snap_revision=*/1);

    // The user changes the Type target A->B (U5: revision 1 -> 2) and presses
    // Enter on the UNCHANGED pasted text. The bytes still match; the identity
    // must not.
    const std::uint64_t snap_rev_b = 2;
    const std::wstring capture = pasted;
    const bool present = !capture.empty() && ledger.present_for(kHwndA, snap_rev_b);
    TEST_CHECK(!present, "ledger A->B: presence gate refuses the stale ledger");

    // Worker decision shape with the gate refused: verdict stays NoMatch, the
    // skip arm never fires, K keeps its raw value (no REQ-041 cap - that cap
    // requires a PRESENT dead ledger), and no tail slice exists, so the
    // engine receives the WHOLE capture (the old A output re-translates to B).
    const PasteLedgerVerdict verdict =
        present ? AnalyzeCaptureVsLastPaste(CanonicalFormForLedger(capture),
                                            ledger.canonical)
                : PasteLedgerVerdict::NoMatch;
    const bool skip = present && verdict == PasteLedgerVerdict::ExactMatch &&
                      PastedPrefixNeedsSkip(true, /*smart_bypassed=*/false,
                                            /*captured_empty=*/false);
    const int k_block = 1;
    const int k_eff = EffectiveSliceKForVerdict(k_block, present, verdict);
    TEST_CHECK(verdict == PasteLedgerVerdict::NoMatch,
               "ledger A->B: capture routes as no-ledger (NoMatch, not ExactMatch)");
    TEST_CHECK(!skip, "ledger A->B: send-of-output skip is disabled");
    TEST_CHECK(k_eff == k_block,
               "ledger A->B: K stays raw (whole-capture/block re-translation path)");
    TEST_CHECK(!present, "ledger A->B: no PrefixWithTail tail slice exists");

    // Same-window revision-mismatch observability condition (worker.cpp logs
    // stage=ledger_skip only for this shape, never a cross-window one).
    const bool mismatch_log_shape = !capture.empty() && ledger.has_text() &&
                                    ledger.hwnd == kHwndA &&
                                    ledger.type_target_revision != snap_rev_b;
    TEST_CHECK(mismatch_log_shape,
               "ledger A->B: shape-only mismatch log condition holds");
    if (g_failed_count == failures_before) {
        std::cout << "[OK] paste ledger A->B retranslates" << std::endl;
    }
}

inline void TestPasteLedgerSameTargetSendOfOutput() {
    const int failures_before = g_failed_count;
    TypeLedgerModel ledger;
    const std::wstring pasted = L"hello world";
    ledger.store(kHwndA, pasted, /*snap_revision=*/1);

    // A->A: Enter on the unchanged pasted text under the SAME revision.
    const std::wstring capture = pasted;
    const bool present = !capture.empty() && ledger.present_for(kHwndA, 1);
    const PasteLedgerVerdict verdict =
        present ? AnalyzeCaptureVsLastPaste(CanonicalFormForLedger(capture),
                                            ledger.canonical)
                : PasteLedgerVerdict::NoMatch;
    const bool skip = present && verdict == PasteLedgerVerdict::ExactMatch &&
                      PastedPrefixNeedsSkip(true, false, false);
    TEST_CHECK(present && verdict == PasteLedgerVerdict::ExactMatch && skip,
               "ledger A->A: ExactMatch send-of-output is preserved");

    // Same-revision PrefixWithTail: pasted text + newly typed tail -> the
    // tail-only translation contract survives (the prefix is never re-sent).
    const std::wstring continued = pasted + L"\r\nnew tail";
    const std::wstring continued_canonical = CanonicalFormForLedger(continued);
    const PasteLedgerVerdict tail_verdict =
        AnalyzeCaptureVsLastPaste(continued_canonical, ledger.canonical);
    TEST_CHECK(tail_verdict == PasteLedgerVerdict::PrefixWithTail,
               "ledger A->A: PrefixWithTail verdict preserved");
    const std::wstring tail =
        continued_canonical.substr(ledger.canonical.size());
    TEST_CHECK(tail == L"\nnew tail",
               "ledger A->A: tail slice is the newly typed text only");
    const int k_eff = EffectiveSliceKForVerdict(3, true, tail_verdict);
    TEST_CHECK(k_eff == 3,
               "ledger A->A: PrefixWithTail never takes the REQ-041 K cap");
    if (g_failed_count == failures_before) {
        std::cout << "[OK] paste ledger same-target send-of-output" << std::endl;
    }
}

inline void TestPasteLedgerAtoBtoA() {
    const int failures_before = g_failed_count;
    TypeLedgerModel ledger;
    ledger.store(kHwndA, L"hello world", /*snap_revision=*/1); // pasted under A

    // U5 pins: A->B->A increments the counter twice, so the snapshot at the
    // returned-to A carries revision 3 and can never match the ledger's 1.
    const std::uint64_t snap_rev_aba = 3;
    const bool present = ledger.present_for(kHwndA, snap_rev_aba);
    TEST_CHECK(!present, "ledger A->B->A: presence refuses (no identity aliasing)");
    TEST_CHECK(!PasteLedgerTargetRevisionMatches(kHwndA, kHwndA, 1, snap_rev_aba),
               "ledger A->B->A: predicate refuses the round-tripped identity");
    // The re-translation that follows re-anchors the ledger at revision 3;
    // from then on the SAME (now A-again) output is a valid send-of-output.
    ledger.store(kHwndA, L"hello world", snap_rev_aba);
    TEST_CHECK(ledger.present_for(kHwndA, snap_rev_aba),
               "ledger A->B->A: post-retranslation ledger is valid at the new revision");
    if (g_failed_count == failures_before) {
        std::cout << "[OK] paste ledger A->B->A" << std::endl;
    }
}

inline void TestPasteLedgerSourceAndThemeChangesKeepLedger() {
    const int failures_before = g_failed_count;
    TypeLedgerModel ledger;
    const std::wstring pasted = L"hello world";
    ledger.store(kHwndA, pasted, /*snap_revision=*/1);

    // U5 pins: source-only writes, same-value target re-picks, and theme/UI
    // writes never advance type_target_revision, so the snapshot the worker
    // compares carries the SAME revision and the send-of-output contract is
    // untouched by any of those settings edits.
    const std::uint64_t snap_rev_after_edits = 1;
    const std::wstring capture = pasted;
    const bool present = !capture.empty() && ledger.present_for(kHwndA, snap_rev_after_edits);
    const PasteLedgerVerdict verdict =
        present ? AnalyzeCaptureVsLastPaste(CanonicalFormForLedger(capture),
                                            ledger.canonical)
                : PasteLedgerVerdict::NoMatch;
    TEST_CHECK(present && verdict == PasteLedgerVerdict::ExactMatch,
               "ledger: source-only/theme edits keep the ledger valid (revision unchanged)");
    TEST_CHECK(present && PastedPrefixNeedsSkip(true, false, false),
               "ledger: source-only/theme edits keep send-of-output");
    if (g_failed_count == failures_before) {
        std::cout << "[OK] paste ledger source/theme changes keep ledger" << std::endl;
    }
}

inline void TestPasteLedgerHwndIsolation() {
    const int failures_before = g_failed_count;
    TypeLedgerModel ledger;
    ledger.store(kHwndA, L"hello world", /*snap_revision=*/1);

    // The SAME text typed in a DIFFERENT window is a foreign capture: the
    // helper refuses on the HWND leg even at an equal revision.
    TEST_CHECK(!ledger.present_for(kHwndB, 1),
               "ledger HWND: cross-window capture refuses at same revision");
    TEST_CHECK(!ledger.valid_for(kHwndB, 1),
               "ledger HWND: cross-window empty capture must not promote (REQ-F5)");
    const PasteLedgerVerdict verdict = PasteLedgerVerdict::NoMatch;
    // Non-const K input: keeps the TEST_CHECK condition a runtime expression
    // (an all-constant call folds to a constant and trips MSVC C4127 under /W4).
    int k_block = 0;
    const int k_eff = EffectiveSliceKForVerdict(k_block, /*ledger_present=*/false, verdict);
    TEST_CHECK(k_eff == 0,
               "ledger HWND: foreign capture keeps the fresh-context F3 path");
    // And the revision-mismatch log shape must NOT fire for a cross-window
    // capture (it names target_revision_mismatch only).
    const bool mismatch_log_shape = ledger.has_text() && ledger.hwnd == kHwndB &&
                                    ledger.type_target_revision != 1;
    TEST_CHECK(!mismatch_log_shape,
               "ledger HWND: mismatch log shape stays false cross-window");
    if (g_failed_count == failures_before) {
        std::cout << "[OK] paste ledger HWND isolation" << std::endl;
    }
}

inline void TestPasteLedgerPrefixWithTailAndNoMatchUnderMismatch() {
    const int failures_before = g_failed_count;
    TypeLedgerModel ledger;
    const std::wstring pasted = L"hello world";
    ledger.store(kHwndA, pasted, /*snap_revision=*/1);
    const std::uint64_t snap_rev_b = 2;

    // PrefixWithTail bytes under a revision mismatch: the gate refuses, so no
    // tail slice exists and the WHOLE capture (stale A prefix included) goes
    // to the engine for re-translation to B - the stale prefix must never be
    // held verbatim under the new target.
    const std::wstring continued = pasted + L" appended";
    const bool present = ledger.present_for(kHwndA, snap_rev_b);
    TEST_CHECK(!present, "ledger mismatch: PrefixWithTail bytes still refuse");
    std::wstring tail;
    if (present) { // unreachable under mismatch; mirrors the worker's branch
        const std::wstring canonical = CanonicalFormForLedger(continued);
        if (AnalyzeCaptureVsLastPaste(canonical, ledger.canonical) ==
            PasteLedgerVerdict::PrefixWithTail) {
            tail = canonical.substr(ledger.canonical.size());
        }
    }
    TEST_CHECK(tail.empty(),
               "ledger mismatch: no tail slice - the stale prefix re-translates");

    // Contrast with the same-revision NoMatch arm (user edited the output):
    // a PRESENT dead ledger caps K to 0 (REQ-041), while the mismatched
    // ledger behaves like NO ledger and keeps the raw K.
    const std::wstring edited = L"goodbye world";
    const PasteLedgerVerdict edited_verdict =
        AnalyzeCaptureVsLastPaste(CanonicalFormForLedger(edited), ledger.canonical);
    TEST_CHECK(edited_verdict == PasteLedgerVerdict::NoMatch,
               "ledger: edited-output capture is NoMatch");
    TEST_CHECK(EffectiveSliceKForVerdict(2, /*ledger_present=*/true, edited_verdict) == 0,
               "ledger NoMatch: present dead ledger caps K to 0 (REQ-041)");
    TEST_CHECK(EffectiveSliceKForVerdict(2, /*ledger_present=*/false, edited_verdict) == 2,
               "ledger NoMatch: revision-mismatched ledger keeps raw K (no-ledger path)");
    if (g_failed_count == failures_before) {
        std::cout << "[OK] paste ledger PrefixWithTail/NoMatch under mismatch" << std::endl;
    }
}

inline void TestPasteLedgerEmptyCapturePromoteGate() {
    const int failures_before = g_failed_count;
    TypeLedgerModel ledger;
    ledger.store(kHwndA, L"hello world", /*snap_revision=*/1);

    // Same revision, live caret at the paste end, empty capture: the REQ-F5
    // promotion fires (the post-window send-of-output geometry is preserved).
    const bool valid_same = ledger.valid_for(kHwndA, 1);
    TEST_CHECK(valid_same && EmptyCapturePromotesToSend(/*captured_empty=*/true,
                                                        /*smart_bypassed=*/false,
                                                        /*last_paste_valid=*/true,
                                                        /*caret_equals_paste_end=*/true),
               "ledger F5: same-revision empty capture promotes to send-of-output");

    // Revision mismatch (A->B) with the same geometry: the validity test
    // refuses, so the promotion cannot fire and the capture keeps the normal
    // no-ledger empty-capture path (the R5 hold, never A's send-as-B).
    const bool valid_mismatch = ledger.valid_for(kHwndA, 2);
    TEST_CHECK(!valid_mismatch,
               "ledger F5: revision mismatch refuses the ledger validity");
    TEST_CHECK(!EmptyCapturePromotesToSend(true, false, valid_mismatch, true),
               "ledger F5: revision mismatch never promotes");
    TEST_CHECK(EmptyCaptureNeedsHold(/*captured_empty=*/true, /*smart_bypass=*/false),
               "ledger F5: mismatched empty capture keeps the R5 hold contract");

    // Unknown paste-end offset (a sample failure) refuses independently of
    // the revision - the pre-existing leg of the validity test is untouched.
    ledger.end_offset = kEditCaretUnknown;
    TEST_CHECK(!ledger.valid_for(kHwndA, 1),
               "ledger F5: unknown paste-end offset still refuses");
    if (g_failed_count == failures_before) {
        std::cout << "[OK] paste ledger empty-capture promote gate" << std::endl;
    }
}

inline void TestPasteLedgerLifecycleModel() {
    const int failures_before = g_failed_count;
    // Fresh state: no memory anywhere (worker default-init).
    TypeLedgerModel ledger;
    TEST_CHECK(!ledger.has_text() && ledger.hwnd == nullptr &&
                   ledger.end_offset == kEditCaretUnknown &&
                   ledger.type_target_revision == 0,
               "ledger lifecycle: fresh state is fully empty");

    // Successful paste under snapshot revision 7: every field lands adjacent.
    ledger.store(kHwndA, L"hello world", 7);
    TEST_CHECK(ledger.hwnd == kHwndA && ledger.has_text() &&
                   ledger.type_target_revision == 7 &&
                   ledger.end_offset != kEditCaretUnknown,
               "ledger lifecycle: paste stores hwnd, text, revision and offset together");

    // Smart-bypass re-anchor: the text extends, the revision identity does not.
    ledger.reanchor(L"hello world :smile:");
    TEST_CHECK(ledger.has_text() && ledger.type_target_revision == 7,
               "ledger lifecycle: re-anchor extends text without touching the revision");

    // Clear (both wipe sites in worker.cpp reset the revision adjacent to the
    // HWND/text reset): the model returns to the exact fresh state.
    ledger.clear();
    TEST_CHECK(!ledger.has_text() && ledger.hwnd == nullptr &&
                   ledger.end_offset == kEditCaretUnknown &&
                   ledger.type_target_revision == 0,
               "ledger lifecycle: clear resets every field including the revision");
    TEST_CHECK(!ledger.present_for(kHwndA, 7) && !ledger.valid_for(kHwndA, 7),
               "ledger lifecycle: cleared ledger refuses presence and validity");

    // A fresh paste re-anchors at whatever revision the current snapshot has.
    ledger.store(kHwndA, L"bonjour", 0);
    TEST_CHECK(ledger.present_for(kHwndA, 0) && ledger.type_target_revision == 0,
               "ledger lifecycle: post-clear paste re-anchors at the current revision");
    if (g_failed_count == failures_before) {
        std::cout << "[OK] paste ledger lifecycle model" << std::endl;
    }
}

// 261209_0001 R-08: real worker wiring pins for the model above. The
// TypeLedgerModel re-derives the decision shape; these source-span pins bind
// it to the REAL worker.cpp sites so the model can never drift from the code
// it claims to mirror: exactly two paste-success stores (Enter path +
// selection-replace path), exactly two clears (REQ-F5 promote terminal +
// task-end maintenance), and exactly three revision gates (presence,
// REQ-F5 validity, smart-bypass re-anchor) plus the mismatch observability
// condition. Read-only scans through the runner's ResolveRepoFile idiom;
// content-free (production source is not user text).
inline void TestPasteLedgerWorkerWiringPins() {
    const int failures_before = g_failed_count;
    const std::filesystem::path worker_cpp = ResolveRepoFile(L"src\\worker.cpp");
    if (worker_cpp.empty()) {
        std::cout << "[SKIP] paste ledger worker wiring: src/worker.cpp not resolvable."
                  << std::endl;
        return;
    }
    std::ifstream in(worker_cpp, std::ios::binary);
    const std::string src((std::istreambuf_iterator<char>(in)),
                          std::istreambuf_iterator<char>());
    auto count_occurrences = [](const std::string& hay, const std::string& needle) {
        size_t n = 0, pos = 0;
        while ((pos = hay.find(needle, pos)) != std::string::npos) {
            ++n;
            pos += needle.size();
        }
        return n;
    };
    const std::string store_lit =
        "last_paste_type_target_revision_ = snap.type_target_revision;";
    const std::string clear_lit = "last_paste_type_target_revision_ = 0;";
    const std::string gate_lit =
        "PasteLedgerTargetRevisionMatches(last_paste_target_, task.target_hwnd,";

    // ---- counts: two stores, two clears, three gates + one mismatch log ----
    TEST_CHECK(count_occurrences(src, store_lit) == 2,
               "ledger wiring: exactly two paste-success stores write the revision");
    TEST_CHECK(count_occurrences(src, clear_lit) == 2,
               "ledger wiring: exactly two clears reset the revision");
    TEST_CHECK(count_occurrences(src, gate_lit) == 3,
               "ledger wiring: exactly three PasteLedgerTargetRevisionMatches gates");
    TEST_CHECK(count_occurrences(
                   src, "last_paste_type_target_revision_ != snap.type_target_revision") == 1,
               "ledger wiring: exactly one same-window mismatch observability condition");

    // ---- store spans: the revision lands ADJACENT to hwnd/text/canonical/end
    //      at BOTH paste-success blocks (Enter path + selection-replace path).
    {
        size_t pos = 0;
        for (int i = 0; i < 2; ++i) {
            pos = src.find(store_lit, pos);
            TEST_CHECK(pos != std::string::npos, "ledger wiring: store site resolves");
            if (pos == std::string::npos) break;
            const std::string before =
                src.substr(pos > 600 ? pos - 600 : 0, pos > 600 ? 600 : pos);
            const std::string after = src.substr(pos, 900);
            TEST_CHECK(before.find("last_paste_target_ = task.target_hwnd;") !=
                           std::string::npos,
                       "ledger wiring: the store records the paste hwnd first");
            TEST_CHECK(after.find("last_paste_text_ = translated;") != std::string::npos &&
                           after.find("last_paste_canonical_ = "
                                      "CanonicalFormForLedger(translated);") != std::string::npos &&
                           after.find("last_paste_end_offset_ = "
                                      "EditCaretTracker_SampleCaret(") != std::string::npos,
                       "ledger wiring: the store writes text, canonical twin and paste-end "
                       "offset after the revision");
            pos += store_lit.size();
        }
    }

    // ---- clear spans: the revision resets ADJACENT to the rest of the wipe.
    {
        size_t pos = 0;
        for (int i = 0; i < 2; ++i) {
            pos = src.find(clear_lit, pos);
            TEST_CHECK(pos != std::string::npos, "ledger wiring: clear site resolves");
            if (pos == std::string::npos) break;
            const std::string before =
                src.substr(pos > 600 ? pos - 600 : 0, pos > 600 ? 600 : pos);
            const std::string after = src.substr(pos, 300);
            TEST_CHECK(before.find("last_paste_target_ = nullptr;") != std::string::npos &&
                           before.find("last_paste_canonical_.clear();") != std::string::npos,
                       "ledger wiring: the clear wipes hwnd and canonical twin before the revision");
            TEST_CHECK(after.find("last_paste_end_offset_ = kEditCaretUnknown;") !=
                           std::string::npos,
                       "ledger wiring: the clear resets the paste-end offset after the revision");
            pos += clear_lit.size();
        }
    }

    // ---- gate spans: each of the three gates guards its own decision. ----
    const size_t gate1 = src.find(gate_lit);
    const size_t gate2 =
        gate1 == std::string::npos ? std::string::npos
                                   : src.find(gate_lit, gate1 + gate_lit.size());
    const size_t gate3 =
        gate2 == std::string::npos ? std::string::npos
                                   : src.find(gate_lit, gate2 + gate_lit.size());
    TEST_CHECK(gate1 != std::string::npos && gate2 != std::string::npos &&
                   gate3 != std::string::npos,
               "ledger wiring: the three gate sites resolve in order");
    if (gate1 != std::string::npos && gate2 != std::string::npos &&
        gate3 != std::string::npos) {
        // Gate 1 (presence): arms the ledger verdict analysis.
        const std::string g1 = src.substr(gate1, 700);
        TEST_CHECK(g1.find("ledger_present = true;") != std::string::npos &&
                       g1.find("AnalyzeCaptureVsLastPaste(") != std::string::npos,
                   "ledger wiring: gate 1 arms the ledger verdict analysis");
        // Gate 2 (REQ-F5 validity): feeds last_paste_valid for the empty-capture
        // promote.
        const std::string g2_head =
            src.substr(gate2 > 200 ? gate2 - 200 : 0, gate2 > 200 ? 200 : gate2);
        const std::string g2 = src.substr(gate2, 800);
        TEST_CHECK(g2_head.find("const bool last_paste_valid =") != std::string::npos,
                   "ledger wiring: gate 2 is the REQ-F5 validity predicate");
        TEST_CHECK(g2.find("last_paste_end_offset_ != kEditCaretUnknown") !=
                           std::string::npos &&
                       g2.find("EmptyCapturePromotesToSend(") != std::string::npos,
                   "ledger wiring: gate 2 gates the empty-capture promote on revision + offset");
        // Gate 3 (WS2 re-anchor): extends the remembered text only - the
        // revision identity must NOT be rewritten inside the re-anchor body.
        const std::string g3 = src.substr(gate3, 1200);
        const size_t body_end = g3.find("last_paste_canonical_ = line_canonical_reanchor;");
        TEST_CHECK(body_end != std::string::npos &&
                       g3.find("line_canonical_reanchor") != std::string::npos &&
                       g3.find("last_paste_text_ = line;") != std::string::npos,
                   "ledger wiring: gate 3 guards the smart-bypass re-anchor body");
        const std::string g3_body = g3.substr(0, body_end);
        TEST_CHECK(count_occurrences(g3_body, "last_paste_type_target_revision_ =") == 0 &&
                       count_occurrences(g3_body, "last_paste_type_target_revision_") == 1,
                   "ledger wiring: the re-anchor reads the revision only (its own gate "
                   "argument) and never rewrites the revision identity");
        // Window order: presence gate, then the mismatch observability branch,
        // then the REQ-F5 gate, then the re-anchor gate.
        const size_t mismatch =
            src.find("last_paste_type_target_revision_ != snap.type_target_revision");
        TEST_CHECK(mismatch != std::string::npos && gate1 < mismatch && mismatch < gate2 &&
                       gate2 < gate3,
                   "ledger wiring: gate order presence < mismatch-log < REQ-F5 < re-anchor");
    }
    if (g_failed_count == failures_before) {
        std::cout << "[OK] paste ledger worker wiring pins" << std::endl;
    }
}

inline void RegisterTests() {
    // 261209_0001 R-03: the [RUN] banner prints BEFORE any check runs.
    std::cout << "[RUN] 261209_0001 paste ledger target revision tests" << std::endl;
    TestPasteLedgerRevisionPredicateMatrix();
    TestPasteLedgerAtoBRetranslates();
    TestPasteLedgerSameTargetSendOfOutput();
    TestPasteLedgerAtoBtoA();
    TestPasteLedgerSourceAndThemeChangesKeepLedger();
    TestPasteLedgerHwndIsolation();
    TestPasteLedgerPrefixWithTailAndNoMatchUnderMismatch();
    TestPasteLedgerEmptyCapturePromoteGate();
    TestPasteLedgerLifecycleModel();
    TestPasteLedgerWorkerWiringPins();
}

} // namespace paste_ledger_target_revision_tests
