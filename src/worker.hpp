#pragma once

#include "config.hpp"
#include "engine.hpp"
#include "ui/badge.hpp"
#include "ui/badge_transient.hpp" // 261226_0001 Wave 0.2 follow-up (Unit C wire): SmartBypassPulseReason + the shared classifier for the typing-path pulse seam
#include "win32_input.hpp"

#include <atomic>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <queue>
#include <string>
#include <string_view>
#include <thread>

namespace emebalachat {

// F3 (session 260908_0003, verify 220750 §6 adopted design): K = the number
// of Shift+Enter passthroughs the hook counted for the CURRENT composition
// block (since the last bare-Enter capture / window switch). The non-EM
// fallback captures the whole [0..caret) accumulation; the worker slices the
// current block (the last K+1 logical lines) out of it and preserves
// everything before the slice point verbatim (see FindCurrentBlockStart).
// 0 for the drag path and any task posted without block context.
struct PipelineTask {
    bool is_shift_enter = false;
    HWND target_hwnd = nullptr;
    int shift_enter_count = 0;
    // V10F (L4-C, session 261122_0002 P2-D): the task KIND. false (the default,
    // and the value the 3-field aggregate in PostTask produces) is the
    // intercepted-Enter pipeline described by every predicate in this header.
    // true is the explicit "translate the user's selection and replace it in
    // place" flow posted by PostSelectionReplaceTask: ExecuteTask hands it to
    // ExecuteSelectionReplaceTask after the shared prologue, so K, the
    // REQ-041/042 ledger clamps, the smart bypass and the Enter send gate are
    // all bypassed by construction rather than by a new condition inside the
    // Enter path (which must stay byte-identical).
    bool selection_replace = false;
};

// 261108_0002 (WS3): successful-paste handoff for in-memory back-translation.
struct BackTranslateRequest {
    std::wstring original_text;
    std::wstring forward_text;
    std::string forward_target;
    std::string detected_source;
    std::string configured_source;
    HWND target_hwnd = nullptr;
    // 261121_0001 (v0.10.9, defect 3-5b follow-up): the text the meaning
    // verdict compares against - the segment the forward translation came
    // from (engine_input). EMPTY means "use original_text" (whole-line
    // captures, where the segment IS the line).
    std::wstring compare_text;
};
using BackTranslateCallback = std::function<void(const BackTranslateRequest&)>;

// REQ-R03 (Batch D1) path-matrix predicate - single source of truth, shared by
// worker.cpp (pinned there with static_assert at each call decision) and the
// unit tests. ExecuteTask attempts a paste only when the translation is
// non-empty and differs from the source; therefore every no-paste outcome -
// translated empty (engine failure / consent block), translated == source, or
// paste cancelled by the H1 foreground guard - collapses to paste_succeeded
// == false and MUST release the block selection exactly once (VK_RIGHT),
// otherwise the user's next keystroke destroys the whole highlighted message
// (audit §2.2 text evaporation). The ONLY path that skips the release is a
// successful paste, where Ctrl+V consumed the selection itself.
constexpr bool SelectionReleaseRequired(bool paste_succeeded) {
    return !paste_succeeded;
}

// BUG-004 F2 (session 260913_0002, debug analysis 020300 §7, user approval
// decisions.md 23:05): the SelectAll rescue leaves a LIVE whole-document
// selection that the paste consumes, but the editor/browser owns the landing
// state of a text-height-scale replacement (the documented WebKit paste
// scroll-to-top class) and REQ-R03 deliberately skips the release on paste
// success - so nothing re-normalized the caret/selection/scroll and the user
// saw a lingering "everything selected" state with the viewport at the top.
// This pure predicate gates the remedy as ONE definition shared by worker.cpp
// and the unit tests (same discipline as SelectionReleaseRequired): exactly
// one VK_RIGHT (the same field-proven ReleaseSelectionOnce primitive every
// failure path runs) strictly AFTER a SUCCESSFUL rescue paste-back. Both
// inputs must hold - a non-rescue paste success keeps the REQ-R03 no-release
// contract byte-identical (the selection was consumed and landed fine), and
// a failed paste keeps the REQ-R03 release (never a collapse on top of it).
constexpr bool PostPasteCollapseRequired(bool paste_succeeded, bool select_all_rescued) {
    return paste_succeeded && select_all_rescued;
}

// BUG-005 (session 260914_0001, user report 2026-09-14 03:07 KST, build r4
// 26a3fce): the SECOND-Enter data loss on the rescue path. The SelectAll
// rescue's whole-document selection stays LIVE in the editor through the
// capture (that highlight is what the user saw fire again on the second
// Enter); a send-through terminal then hands the intercepted Enter to the
// app with only the single VK_RIGHT release (10 ms settle) standing between
// the live selection and the Enter. On the structured-contenteditable class
// the documented failure mode (BUG-002, win32_input.hpp contract block) is
// that a synthetic caret-motion key can silently fail against the editor's
// reconciled selection - so the Enter lands on the still-live
// whole-document selection and REPLACES it: the entire composer except the
// trailing residue is destroyed (the user's report: only the last line
// survived). This pure predicate gates the remedy as ONE definition shared
// by worker.cpp and the unit tests (same discipline as
// SelectionReleaseRequired / PostPasteCollapseRequired): a send-through
// terminal whose capture came from the SelectAll rescue (provenance) with a
// non-empty payload (the live selection has span) MUST consume the
// selection with the identity-paste mechanism (the editor-owned replace
// the 1st Enter itself uses) before the Enter is injected. Both inputs must
// hold: a NON-rescued capture keeps the REQ-R03 VK_RIGHT release contract
// byte-identical (classic editors, the class the failure paths were
// field-proven on), and an EMPTY rescue capture left no whole-document
// span to consume (collapsed/empty payload).
//
// BUG-005 3-arg extension (represcription 061500 §3-E, Light Gate 060150
// REJECT paths B/C): `identity_arm` scopes the gate to the identity
// send-through terminal only. `identity_outcome` (worker.cpp L720:
// !translated.empty() && translated == line && EqualsSourceNeedsSendThrough)
// is FALSE on the two non-identity paths that reach the relocated pre-release
// gate site: Path B - translated.empty() (engine failure / consent block)
// fails the !translated.empty() requirement, and Path C - a successful paste
// requires translated != line (paste entry condition), which contradicts the
// identity equality. The default `= true` keeps the three legacy arms
// (empty-tail / exact-match / bypass, 2-arg call sites) byte-identical;
// only the identity arm passes the third argument. Path C is additionally
// double-blocked by placement: pasted==true can never enter the
// SelectionReleaseRequired block (worker.cpp static_assert).
constexpr bool RescueLiveSelectionNeedsConsume(bool select_all_rescued, bool capture_nonempty,
                                               bool identity_arm = true) {
    return select_all_rescued && capture_nonempty && identity_arm;
}

// R5 (Debug-Surgical): the Enter-path empty-capture verdict, as one pure
// predicate so worker.cpp and the unit tests assert on ONE definition
// (same discipline as SelectionReleaseRequired). True = the exact case the
// user reported ("Enter sent my text untranslated"): the worker intercepted a
// bare Enter, but the capture came back EMPTY - not a smart-bypass (that
// means the text already matched the target and passing through is the
// product's contract), and not a re-routed keystroke. For empty capture the
// original text is still sitting in the target app; sending Enter would
// submit it untranslated and SILENTLY - the R1 "tooltip must always land"
// complaint. So: hold the send and surface a TooltipNoSelection-style notice
// instead (wired via SetEmptyCaptureCallback, marshaled to the GUI thread
// by the already thread-safe ShowMessageThreadSafe seam).
constexpr bool EmptyCaptureNeedsHold(bool captured_empty, bool smart_bypass) {
    return captured_empty && !smart_bypass;
}

// REQ-034 F3-B (design 173700_architect §2.2.1, user rule: "엔터 치면 자동으로
// 입력되는 것을 체크할 때와 안 체크할 때의 차이가 분명히 있어야 한다"): a retry
// Enter fired right after a SUCCESSFUL paste is a re-translation intent, not
// a "no selection" mistake. The F3 log signature (emebalachat_260907171452
// L432/563/601): stored offset == caret -> EM_SETSEL(last,last) empty range
// -> Ctrl+C changes nothing -> stale-refuse -> EMPTY capture -> the R5
// hold above would surface a FALSE TooltipNoSelection notice repeatedly. This
// pure predicate is the time-window gate applied at the worker's
// EmptyCaptureNeedsHold entry: inside the window after the last successful
// paste, the notice is suppressed and Enter is silently delivered to the app
// (ReleaseSelectionOnce + SendEnterKey). Outside the window - no paste
// recorded (sentinel 0) or window elapsed - the general empty Enter keeps the
// existing hold_send + notice behavior EXACTLY (constraint C-5;
// EmptyCaptureNeedsHold itself is untouched). Same shared-definition
// discipline as SelectionReleaseRequired / EmptyCaptureNeedsHold: worker.cpp
// and the unit tests assert on ONE definition.
//
// last_paste_ms uses 0 as the never-pasted sentinel: GetTickCount64() is
// effectively never 0 after system uptime exceeds one millisecond, so 0 is
// unambiguous and keeps "no paste history" out of the window. Non-monotonic
// pairs (now < last, only possible with a clock anomaly) return false so the
// gate can never unsigned-underflow into a bogus "inside window".
constexpr uint64_t kPasteEmptySuppressMs = 2000;

constexpr bool PasteWindowSuppressesNotice(uint64_t now_ms, uint64_t last_paste_ms) {
    if (last_paste_ms == 0) return false;
    if (now_ms < last_paste_ms) return false;
    return (now_ms - last_paste_ms) <= kPasteEmptySuppressMs;
}

// REQ-039 FIX-2 (VS Code / editor whole-content re-check): a capture whose
// translation EQUALS the source (identity outcome - e.g. the engine returns
// the text unchanged, or auto-translation of an already-translated doc)
// currently ends the task WITHOUT injecting Enter and WITHOUT pasting. The
// hook already intercepted and swallowed the user's bare Enter, so the user
// experiences "Enter does nothing: the caret never advances, and the whole
// content is re-checked on every retry" (user log emebalachat_260907204046
// L3450-3760, VS Code window: identical whole-file capture each Enter).
// One pure predicate so worker.cpp and the unit tests assert on ONE
// definition (same discipline as EmptyCaptureNeedsHold /
// PasteWindowSuppressesNotice): identity translations must hand the
// intercepted Enter to the target app exactly like the established
// send-through paths - the user's intent (line-break / send) is never lost.
//
// should_translate is the worker's decision for the captured block; the
// R5 hold branch (capture_empty) is upstream and unaffected. A smart
// bypass (already-target-language) is a positive product decision whose
// send-through contract is already pinned - this predicate covers ONLY the
// newly-translated-but-unchanged outcome, keeping the two contracts
// disjoint.
constexpr bool EqualsSourceNeedsSendThrough(bool captured_empty, bool smart_bypassed) {
    return !captured_empty && !smart_bypassed;
}

// REQ-F2 (session 260908_0001, log emebalachat_260908062830 L1561/L1858/L1915):
// category=0 apps (CategoryB, non-EM focus control - EVA_Window_Dblclk) fall
// back to SelectMessageBlock's whole-input geometry [0..caret). With
// auto_send=0 the send gate skips Enter, so the pasted translation REMAINS in
// the input. The next bare Enter then re-captures that leftover verbatim
// (44 -> 112 -> 200-char accumulation in the log), and each round trip
// re-translates the previous output - compounding drift. The worker keeps a
// "last paste ledger": (target hwnd, pasted text) of the most recent
// SUCCESSFUL paste. This pure predicate decides what a capture that matches
// the remembered prefix means, as ONE definition shared by worker.cpp and the
// unit tests (same discipline as EmptyCaptureNeedsHold):
//  - capture_equals_last_paste: the input still holds EXACTLY what we pasted
//    last time. The user's bare Enter is a SEND of our own output, never a
//    re-translation request - re-running the engine would risk rephrasing
//    (or, worse, identity churn). True -> skip translation, hand Enter to
//    the app exactly like the smart-bypass send-through contract.
//  - smart_bypassed: disjoint positive decision, never overridden.
//  - captured_empty: upstream R5 hold owns the empty case; this predicate
//    never sees it in practice, but refuses it for safety.
constexpr bool PastedPrefixNeedsSkip(bool capture_equals_last_paste, bool smart_bypassed,
                                     bool captured_empty) {
    return !captured_empty && !smart_bypassed && capture_equals_last_paste;
}

// REQ-F5 (docs/260908_0001 session, verification log
// emebalachat_260908082659 L435-472/L504-520/L556-607): the bare-Enter path
// whose capture is EMPTY (len=0). The old R5 hold (EmptyCaptureNeedsHold) and
// the REQ-034 paste-window suppress decided this case by TIME alone: inside
// 2 s of the last paste -> silent send-through (036); outside -> hold_send +
// no-selection notice (035). The F5 residual is the OUTSIDE case in an EM
// tracked editor (Notepad): after a successful paste the send gate left the
// translation in the input and the stored offset is the paste END. A bare
// Enter then yields [offset..caret) = empty selection -> empty capture (the
// "refusing stale read / provably empty" signatures), which is the user's
// SEND-of-output intent - not a no-selection mistake. The geometry proof of
// "no edit since the paste" is: live caret == stored offset == paste end.
// This pure predicate is the promotion decision as ONE definition shared by
// worker.cpp and the unit tests (same discipline as EmptyCaptureNeedsHold):
//   - captured_empty:           only the empty-capture case is expanded.
//   - smart_bypassed:            disjoint positive decision, never promoted.
//   - last_paste_valid (hwnd):   the ledger has an entry for THIS window.
//   - caret_equals_paste_end:    live caret == remembered paste-end offset.
// Both offsets are UTF-16 code units from EM_GETSEL; kEditCaretUnknown means
// "sampling failed / untracked", which can never equal (a real caret >= 0) nor
// (the stored end, also >= 0) - so an Unknown on EITHER side refuses, never
// promotes on a coincidence. A moved caret (backspace deleting pasted text,
// arrow-move, or new typing past the end) breaks the equality -> refuse ->
// existing behavior. All three must hold to promote.
constexpr bool EmptyCapturePromotesToSend(bool captured_empty, bool smart_bypassed,
                                          bool last_paste_valid, bool caret_equals_paste_end) {
    return captured_empty && !smart_bypassed && last_paste_valid && caret_equals_paste_end;
}

// F3 (session 260908_0003, verify 220750 §6 "수정-Ananke" adopted design):
// block-slice-from-whole-capture lives in win32_input.hpp as
// `FindCurrentBlockStart` (session 260913_0001, debug report 022121 §7
// Step 2: RELOCATED so the capture seam's slice-before-guard and the
// worker's F3 slice share the ONE pure definition - see the full contract
// comment there). This header includes win32_input.hpp above, so the name
// stays visible to worker.cpp and run_tests.cpp exactly as before; the
// move changed no semantics.

// REQ-F2: pure decomposition of a capture against the last-paste ledger,
// shared by worker.cpp and the unit tests (ONE definition discipline). The
// verdict decides the accumulation defense in ExecuteTask:
//  - ExactMatch:    input still holds EXACTLY the pasted translation ->
//                   the Enter is a send-of-output (skip re-translation).
//  - PrefixWithTail: input holds the pasted translation followed by newly
//                   typed text -> translate ONLY the tail (offset =
//                   last_paste.size(), a whole-unit boundary: last_paste is
//                   a complete stored string, so the split can never land
//                   inside a surrogate pair).
//  - NoMatch:       anything else - user edited our output, deleted from
//                   it, typed BEFORE it, or the capture belongs to a
//                   different context. F3 (verify 220750 §2 R2/R4): the
//                   worker now slices the current block from the whole
//                   capture (FindCurrentBlockStart) in this arm, so earlier
//                   blocks keep their language and text.
// Both inputs are already CRLF-normalized by the caller.
enum class PasteLedgerVerdict { NoMatch, ExactMatch, PrefixWithTail };

// S2 (session 260914_0001, design spec 222500 §1): canonical form for the
// ledger comparison. ProseMirror re-renders pasted text through a fixed
// normalization (CRLF -> LF, trailing-whitespace trim per line, NBSP -> SP,
// Unicode NFC composition), so byte-equality against the raw paste breaks
// deterministically on re-render and makes the ExactMatch routing
// non-deterministic (BUG-005 §9-3). Canonicalizing BOTH sides of
// AnalyzeCaptureVsLastPaste through this function makes the verdict
// deterministic while preserving exact-match semantics: after the transform
// set the comparison remains strict UTF-16 byte equality. Fuzzy matching,
// similarity thresholds, and edit distance are permanently prohibited
// (docs/adr/ADR-001-ledger-canonical-form-exact-match.md).
//
// Transformation order is FIXED (spec §1.2):
//   1. CRLF -> LF               (must run first: trailing-space removal must
//                               see final line endings, spec §1.3 U7 pin)
//   2. trailing [ \t] removal   (per line; NBSP is Unicode White_Space and is
//                               removed here too - spec §1.3 order analysis)
//   3. NBSP (U+00A0) -> SP      (ProseMirror converts NBSP in text nodes)
//   4. Unicode NFC              (composes Korean jamo / accented sequences;
//                               runs last: steps 1-3 are ASCII-only)
//
// Properties (spec §1.4, pinned by TestLedgerCanonicalForm):
//   - pure: input is unmodified, returns a new string (RVO/NRVO)
//   - idempotent: canonical(canonical(x)) == canonical(x)
//   - symmetric: canonical(a) == canonical(b) is an equivalence relation
//   - never over-normalizes: ZWSP/BOM/fullwidth/ideographic space pass
//     through (negative grid N7-N10; content-self-invalidation preserved)
//
// NFC failure fallback (spec §6.3): NormalizeString failure returns the
// steps-1-3 result unnormalized. Never crashes, never blocks. One definition
// shared by worker.cpp and the unit tests (same discipline as
// AnalyzeCaptureVsLastPaste above).
std::wstring CanonicalFormForLedger(std::wstring_view input);

inline PasteLedgerVerdict AnalyzeCaptureVsLastPaste(std::wstring_view captured,
                                                    std::wstring_view last_paste) {
    if (last_paste.empty() || captured.empty() ||
        captured.size() < last_paste.size()) {
        return PasteLedgerVerdict::NoMatch;
    }
    bool prefix_equal = true;
    for (size_t i = 0; i < last_paste.size(); ++i) {
        if (captured[i] != last_paste[i]) {
            prefix_equal = false;
            break;
        }
    }
    if (!prefix_equal) {
        return PasteLedgerVerdict::NoMatch;
    }
    return captured.size() == last_paste.size() ? PasteLedgerVerdict::ExactMatch
                                                : PasteLedgerVerdict::PrefixWithTail;
}

// 261209_0001 U6 (v0.10.13, docs/261209_0001_session_language-settings-
// v01013): the typing-ledger target-revision identity. Defect: with
// auto_send=false the last successful paste's translation stays live in the
// input; the user changes the TYPE target A->B in the settings hub and presses
// Enter on that SAME unchanged text. The byte comparison still reports
// ExactMatch (the pasted bytes did not change), so the worker skipped
// re-translation and handed Enter to the app - A's translation was SENT as if
// it were B's, and B never received a translation. The config side (U5,
// 261209_0001) added AppConfig::Snapshot::type_target_revision, a
// process-local counter that advances ONLY on an actual Type target value
// change (source-only writes, same-value re-picks, and theme/UI writes never
// advance it; A->B->A increments twice, so a round trip can never alias the
// pre-round-trip identity; a config load resets it to zero, failing closed
// against any pre-load ledger). The worker records that revision from the I4
// snapshot AT the successful paste, and this pure predicate extends the
// ledger-presence test from (same HWND, has text) to (same HWND, has text,
// SAME Type target revision). On mismatch the capture takes the normal
// no-ledger path - F3 block slice + full re-translation to the new target -
// never the ExactMatch send-of-output, never the PrefixWithTail tail-only
// slice, and never the REQ-F5 empty-capture promotion (A's output must not be
// sent as B's send-of-output). The Drag revision never participates: the
// Enter ledger is the TYPING context and the drag flow retranslates by
// construction. One definition shared by worker.cpp and the unit tests (same
// pure-predicate discipline as AnalyzeCaptureVsLastPaste /
// EffectiveSliceKForVerdict).
constexpr bool PasteLedgerTargetRevisionMatches(HWND ledger_hwnd, HWND task_hwnd,
                                                std::uint64_t ledger_revision,
                                                std::uint64_t snapshot_revision) {
    return ledger_hwnd == task_hwnd && ledger_revision == snapshot_revision;
}

// REQ-041 (session 260917, Reddit 재번역 사용자 보고): dead-ledger NoMatch
// 캡처에서 K를 0으로 강제하는 순수 판정. ledger_present = 이 창에 앱이
// 붙여넣은 번역문이 아직 기억되어 있음(= 지난 Enter 어딘가에서 번역이
// 성공했다는 뜻). 이 상태에서 NoMatch = 윗쪽에 사용자 편집이나 에디터
// 재직렬화가 있었다는 증거이고, 이 순간 키스트로크 회계(K = Shift+Enter
// 횟수)는 "문서 개행 1개 = 키 1회" 전제가 이미 깨졌으므로 신뢰 근거가
// 소멸한다(경계 개행 삭제 / 에디터가 합성 Enter 삼킴 / Ctrl+V 포화 등).
// K를 0으로 강제하면 블록은 "마지막 논리줄"로 제한되고, verbatim prefix는
// 라이브 캡처 바이트에서 그대로 가져오므로(F3 raw arm 기존 동작) 이미
// 번역된 윗줄 - 사용자의 수동 수정분 포함 - 이 절대 다시 번역·덮어씌워지지
// 않는다. under-slice는 텍스트를 놓칠 뿐이고 over-claim은 이미 번역된
// 내용을 파괴한다는 BUG-003의 안전 방향 원칙(docs/260913_0002
// 004200_debug-surgical-bug003-report.md §5 scope note)을 그대로 적용.
// ledger가 없으면(초기 작성/창 전환) K를 그대로 신뢰 — 첫 작성 다중 줄
// 블록 통째 번역 계약(verify 220750 예시1) 유지, 회귀 없음.
// One definition shared by worker.cpp and the unit tests (same pure-
// predicate discipline as AnalyzeCaptureVsLastPaste above).
constexpr int EffectiveSliceKForVerdict(int k_block, bool ledger_present,
                                        PasteLedgerVerdict verdict) {
    return (ledger_present && verdict == PasteLedgerVerdict::NoMatch) ? 0 : k_block;
}

// REQ-042 (session 260917_0002, 사용자 Reddit 현장 검증 후속): dead-ledger
// NoMatch에서의 "tail-unchanged short-circuit" 순수 판정 계열. 배경: REQ-041이
// NoMatch를 마지막 논리줄 1줄로 캡(k_eff=0)한 뒤, 그 마지막 줄이 이미 우리가
// 붙여넣은 번역문 그 자리(=레저의 마지막 줄)와 바이트 동일하면 엔진에 넣을
// 신규 텍스트가 사실상 없다. 이때도 엔진을 돌리면 (a) identity여도 지연만
// 추가되고 (b) 모델이 재표현을 바꾸면 이미 받아들인 번역줄이 통째로 치환되는
// churn이 생긴다(사용자 보고 "왜 전체 텍스트를 다시 번역하나요?"의 원인).
// 해결: 엔진 호출과 붙여넣기를 생략하고 Enter만 통과시킨다.
//
// DeadLedgerTailUnchanged: 캡 경로에서 "블록(=캡처의 마지막 논리줄)이 레저의
// 마지막 논리줄과 정확히 같음"을 판정. 양쪽 입력은 호출자가 CanonicalFormFor-
// Ledger를 통과시킨 캐노니컬 표현이어야 한다(S2 계약: ProseMirror 재직렬화의
// CRLF/NBSP/NFC 변환을 흡수하면서도 여전히 정확한 바이트 비교 — ADR-001의
// no-fuzzy 원칙 유지). ledger_last_line_canonical은 LastLogicalLine()로 레저
// 캐노니컬에서 추출. 빈 꼬리/빈 레저 줄은 거짓(정상 흐름 유지).
//   - ledger_present/verdict/k_eff 조건은 EffectiveSliceKForVerdict와 동일한
//     전제를 명시적으로 재선언(호출부가 실수로 캡 없는 경로에서 발동하는 것을
//     방지).
//   - 윗줄 편집분은 verbatim prefix로 보존(REQ-041 그대로)되므로, 이 판정이
//     참이어도 사용자 편집은 절대 덮어씌워지지 않는다. under-slice 방향.
constexpr bool DeadLedgerTailUnchanged(bool ledger_present, PasteLedgerVerdict verdict,
                                       int k_eff, std::wstring_view tail_canonical,
                                       std::wstring_view ledger_last_line_canonical) {
    return ledger_present && verdict == PasteLedgerVerdict::NoMatch && k_eff == 0 &&
           !tail_canonical.empty() && !ledger_last_line_canonical.empty() &&
           tail_canonical == ledger_last_line_canonical;
}

// REQ-042: 캐노니컬 텍스트의 마지막 논리줄 추출(마지막 '\n' 이후 부분).
// '\n'이 없으면 전체가 마지막 줄. 끝이 '\n'으로 끝나면 빈 뷰(빈 줄) — 호출부
// 판정이 거짓으로 떨어지는 안전 방향. CanonicalFormForLedger 출력에 대해
// 사용한다(줄 끝 공백은 이미 트림됨).
constexpr std::wstring_view LastLogicalLine(std::wstring_view canonical_text) {
    const size_t pos = canonical_text.rfind(L'\n');
    return (pos == std::wstring_view::npos) ? canonical_text : canonical_text.substr(pos + 1);
}

// REQ-042 계획-2: under-slice 피드백 툴팁 발동 판정(순수 조합). 네 조건이
// 전부 참일 때만 발동:
//   - tail_unchanged_shortcircuit: 위 DeadLedgerTailUnchanged 판정이 참(=
//     "위에 편집이 있었고, 마지막 줄은 우리 출력 그대로"라는 정확한 상황 —
//     위양성을 최소화하는 핵심 게이트),
//   - residue_translatable: verbatim prefix에 아직 번역 대상이 되는 텍스트가
//     남아 있음(worker가 ShouldTranslate(prefix)로 계산 — 기존 스마트
//     바이패스 판정과 동일한 정의),
//   - category_b: 에디터 계열 창(CategoryA 채팅 전송 직후 팝업은 혼란만
//     주므로 제외),
//   - callback_registered: 시작 시 등록된 알림 콜백이 있음(없으면 계획-1의
//     순수 통과 동작으로 무음 저하 — 새로운 무음 삼킴 경로는 생기지 않음).
// 발동 시에도 paste/선택/레저 상태는 전혀 건드리지 않는다(순수 알림).
constexpr bool UntranslatedResidueNoticeWarranted(bool tail_unchanged_shortcircuit,
                                                  bool residue_translatable, bool category_b,
                                                  bool callback_registered) {
    return tail_unchanged_shortcircuit && residue_translatable && category_b &&
           callback_registered;
}

// F6 (session 260908_0002, verify report 164500 §5/§7, V5 ledger-on-focus-clear
// defect): the C3 ledger-maintenance `!pasted` arm is subdivided. A paste is
// ATTEMPTED only when the translation is non-empty and differs from the source
// (the worker's paste branch); PasteAndRestore then returns false on exactly
// one path - the H1 foreground-guard abort (win32_input.cpp PasteAndRestore:
// the foreground changed while the network translation was in flight). In that
// abort the target window receives NO paste and NO synthetic Enter (both are
// H1-gated), so its text state is byte-identical to what the previous
// SUCCESSFUL paste into it left behind: when the ledger entry belongs to the
// SAME target hwnd this task operated on, it still describes live text and
// must be PRESERVED. Wiping it (the pre-F6 unconditional clear) emptied the
// ledger and let the next Enter's fallback whole-input selection [0..caret)
// re-translate and overwrite earlier translated blocks (verify 164500 §1.4
// example-3 chain). A different target hwnd keeps the legacy clear
// (cross-window contamination hygiene). One pure definition shared by
// worker.cpp and the unit tests (same discipline as the other predicates).
// The ledger's own self-invalidation still applies: any later edit makes the
// next AnalyzeCaptureVsLastPaste comparison fail and route to legacy behavior.
//
// F3 C3 RE-ARM (session 260908_0003, verify 220750 §2 R4): the legacy clear
// for the no-paste-not-attempted outcomes (translation empty / identity,
// same hwnd) is replaced by KEEP when the ledger actually HAS text. Neither
// the engine failure nor the identity result modified the target window - the
// window's content still ends with exactly what the last successful paste
// deposited, so the ledger still describes live text and re-arming the block
// start on it (instead of losing it) keeps the PrefixWithTail defense one
// link alive: the next Enter's capture stays a tail-only translation and the
// F3 slice stays a pure fallback. An EMPTY ledger has nothing to keep (the
// clear is a no-op there), so the third input gates the re-arm. Renamed from
// LedgerSurvivesH1Abort to reflect the widened (F6 + F3-C3) contract.
constexpr bool LedgerSurvivesNoPaste(bool paste_attempted, bool ledger_same_target_hwnd,
                                     bool ledger_has_text) {
    return ledger_same_target_hwnd && (paste_attempted || ledger_has_text);
}

// F7 (session 260908_0002, log 문제2 clipboard_restored=0): whether the
// worker's scope-exit RAII clipboard restorer (ExecuteTask's RestorerGuard)
// must STAY ARMED after the paste attempt. It may be disarmed ONLY when the
// paste succeeded AND PasteAndRestore confirmed the ORIGINAL clipboard (text +
// extra formats) was restored before returning (win32_input.cpp out-param).
// Every other combination keeps the guard armed so the original clipboard is
// restored at ExecuteTask exit at the latest:
//   - paste aborted (H1 foreground-guard): the target never received the
//     translation, but the earlier Ctrl+C capture displaced the clipboard; the
//     scope-exit restore puts the user's pre-task content back.
//   - paste succeeded but internal restore failed (transient OpenClipboard
//     contention even after PasteAndRestore's retry): leaving the guard armed
//     gives a SECOND restore attempt at scope exit - without it the translated
//     text would remain on the user's clipboard permanently (the exact defect
//     F7 reports: backup collected, then discarded).
// One pure definition shared by worker.cpp and the unit tests (same discipline
// as LedgerSurvivesH1Abort above).
constexpr bool ClipboardRestorerStaysArmed(bool pasted, bool restore_confirmed) {
    return !(pasted && restore_confirmed);
}

// REQ-051 (session 260921, symptom A-2): the Enter-path dropped-chord
// surfacing policy, as ONE pure definition shared by worker.cpp and the unit
// tests (same discipline as the predicates above). The capture seam reports
// EnterCaptureResult::CopyChordDropped when the synthetic Ctrl+C never
// committed on a selection-capable geometry after the full retry budget -
// the user typed real text and the pipeline read nothing. The policy is the
// main.cpp:748 engine-modal streak-latch algebra applied to this failure
// class: surface the notice exactly when the consecutive-drop streak REACHES
// the threshold (entry into the failed state); while the streak persists the
// notice stays suppressed (the GUI latch equivalent - no per-Enter tooltip
// spam); the next successful capture resets the streak (recovery clears the
// latch). Warranted only OUTSIDE the REQ-034 paste window - inside it the
// established benign send-through is untouched.
inline constexpr int kDroppedChordNoticeStreakThreshold = 1;
constexpr bool DroppedChordFailureStreakSurfaces(int consecutive_drops) {
    return consecutive_drops == kDroppedChordNoticeStreakThreshold;
}

// REQ-051 (session 260921, symptom B-2): the Enter-path EngineFailed
// surfacing policy, as ONE pure definition shared by worker.cpp and the unit
// tests. The Auto-path EngineFailed (the consented local->cloud waterfall
// also failed) used to be a silent failure - the user pressed Enter and
// nothing at all happened. The policy reuses the existing GUI streak latch
// (kMsgEngineUnavailableModal drain): the strict local statuses keep their
// REQ-047 D1 threshold-1 surfacing; EngineFailed surfaces ONLY when the
// preferred engine is a local leg (Auto or explicit local/user_gguf - where
// "the local engine is unavailable" is the honest headline after the
// waterfall) AND the consecutive-failure streak reached the threshold - a
// single transient blip never pops a modal. An explicit Google/OpenAI pick
// keeps its established error-tone-only surface: showing the repair-flavored
// local modal for a pure-cloud outage would be the wrong text (no new
// i18n strings allowed). The latch itself stays GUI-thread-only (REQ-047
// P5-F1): the worker enqueues per failure once the threshold is crossed and
// the drain suppresses the re-arms.
inline constexpr int kEnterEngineFailureStreakThreshold = 3;
constexpr bool EnterEngineFailureSurfacesModal(bool strict_local_status,
                                               bool local_leg_preferred,
                                               int consecutive_engine_failures) {
    if (strict_local_status) {
        return true; // REQ-047 D1 behavior preserved (the GUI latch dedupes)
    }
    return local_leg_preferred &&
           consecutive_engine_failures >= kEnterEngineFailureStreakThreshold;
}

// 261121_0002 (T5, design-pick.md "Worker" §Enter suppression): a
// USER-INITIATED cancel HOLDS the intercepted Enter. The untranslated
// original stays in the target input for edit/re-send and is never submitted
// under auto_send - unlike the engine-failure path, which deliberately
// forwards the original (a failed engine must not swallow the user's text).
// The manager reports TranslationStatus::Canceled for a user cancel on every
// leg (local first attempt / retry / both cloud seams / the fallback block),
// so treating exactly this status keeps failure and cancel disjoint. One
// definition shared by worker.cpp and the unit tests (same pure-predicate
// discipline as SelectionReleaseRequired / EmptyCaptureNeedsHold).
constexpr bool CancelOutcomeSuppressesEnter(TranslationStatus s) {
    return s == TranslationStatus::Canceled;
}

// V10F FUP-04 (Option C, session 261122_0002 P2-D): the out-of-band
// raw-payload consume gate. FUP-04's shape is a SelectAll-RESCUED over-guard
// capture that the capture seam collapsed to EMPTY (EmptyTail / GuardAbort) -
// yet the whole-document Ctrl+A selection is still LIVE in the target app.
// RescueLiveSelectionNeedsConsume above cannot describe it: its second input is
// "the RETURNED capture is non-empty", which is false here by construction (its
// own truth table pins `RescueLiveSelectionNeedsConsume(true, false) == false`
// with the rationale "an empty rescue capture left no whole-document span to
// consume"). The span does exist, it is just reported through CopySelectedText's
// out_raw_rescue_text instead of the return value - so the rule needs its own
// third operand. ONE definition shared by worker.cpp and the unit tests (same
// pure-predicate discipline as the gates above).
//   - select_all_rescued:  the capture came from the BUG-002 SelectAll rescue,
//                          i.e. the live selection IS document-sized.
//   - returned_capture_empty: the seam returned {} (nothing for the engine) -
//                          the only shape this arm may handle; a non-empty
//                          capture keeps every existing arm byte-identical.
//   - raw_payload_present: the seam actually reported the payload; without it
//                          there is nothing byte-safe to paste back, so the
//                          legacy R5/036 handling must stay in charge.
constexpr bool RescueRawPayloadNeedsConsume(bool select_all_rescued,
                                            bool returned_capture_empty,
                                            bool raw_payload_present) {
    return select_all_rescued && returned_capture_empty && raw_payload_present;
}

// V10F (L4-C, session 261122_0002 P2-D): the explicit selection-translate
// flow's capture verdict, as ONE pure definition shared by worker.cpp and the
// unit tests. The flow captures ONLY the user's selection
// (CopyUserSelectionText: plain Ctrl+C, no selection primitive, no rescue), so
// the shape-only EnterCaptureResult reports exactly what happened:
//   - Ok / BlockSliced -> the selection is usable; translate it. (BlockSliced
//     cannot be produced by this seam - it performs no whole-capture slicing -
//     and is mapped to the usable arm defensively so a future seam reuse can
//     never fall through to a silent no-op.)
//   - EmptySelection / EmptyTail -> the user selected nothing (or the seam saw
//     an empty payload): surface the EXISTING TooltipNoSelection notice. No
//     new StringId: the Enter path's R5 surface is the right wording.
//   - CopyChordFailed / CopyChordDropped -> the chord never committed: the
//     EXISTING TooltipCopyFailed notice ("couldn't copy the selection").
//   - EditorExcluded / GuardAbort -> deliberately refused before any engine
//     call (editor/terminal class, or an over-guard document-sized selection):
//     the copy-failed notice is the honest, actionable surface (the selection
//     was not captured), and it never claims "you selected nothing".
// No arm collapses, releases or otherwise touches the user's selection: that
// selection is the USER's own (not a synthetic span this app created), so a
// refused translate must leave it exactly as the user left it.
struct SelectionCaptureVerdict {
    bool translate = false;
    bool notify_no_selection = false;
    bool notify_copy_failed = false;
};

constexpr SelectionCaptureVerdict PlanSelectionCapture(EnterCaptureResult capture) {
    switch (capture) {
        case EnterCaptureResult::Ok:
        case EnterCaptureResult::BlockSliced:
            return SelectionCaptureVerdict{true, false, false};
        case EnterCaptureResult::EmptySelection:
        case EnterCaptureResult::EmptyTail:
            return SelectionCaptureVerdict{false, true, false};
        case EnterCaptureResult::CopyChordFailed:
        case EnterCaptureResult::CopyChordDropped:
        case EnterCaptureResult::EditorExcluded:
        case EnterCaptureResult::GuardAbort:
            return SelectionCaptureVerdict{false, false, true};
    }
    return SelectionCaptureVerdict{false, false, true}; // unreachable; keeps the seam total
}

// V10F (L4-C): the post-engine paste verdict of the same flow, as ONE pure
// definition shared by worker.cpp and the unit tests.
//   - canceled: a user cancel wins outright - no paste, no tone (the engine is
//     healthy, the user changed their mind; the translation-cancelled notice is
//     the whole surface, exactly like the Enter path's Canceled branch).
//   - translated_empty: the engine produced no result (failure / consent
//     block): no paste, and the established audible failure tone (the Enter
//     path's PlaySoundAsync(SoundType::Disable) class). No modal, no streak:
//     those two are Enter-path repair surfaces (REQ-047 D1 / REQ-051 B-2)
//     whose wording and latches describe a swallowed Enter, not this command.
//   - translated_equals_source: the engine returned the selection unchanged.
//     Nothing is pasted (a replacement with identical bytes would only churn
//     the clipboard and the editor's undo stack); the user's selection is left
//     to the app's own semantics.
// Anything else pastes: the translation replaces the selection in place (the
// caller reuses PasteAndRestore, whose Ctrl+V consumes the live selection).
struct SelectionReplaceOutcome {
    bool paste = false;
    bool play_error_tone = false;
};

constexpr SelectionReplaceOutcome PlanSelectionReplaceOutcome(bool canceled,
                                                              bool translated_empty,
                                                              bool translated_equals_source) {
    if (canceled) {
        return SelectionReplaceOutcome{false, false};
    }
    if (translated_empty) {
        return SelectionReplaceOutcome{false, true};
    }
    if (translated_equals_source) {
        return SelectionReplaceOutcome{false, false};
    }
    return SelectionReplaceOutcome{true, false};
}

// 261226_0001 Wave 0.2 follow-up (Unit C wire, v0.10.14 §7.1-2 typing path):
// the Enter pipeline's smart-bypass verdict -> pulse reason, as ONE pure
// definition shared by worker.cpp's bypass send-through arm and the unit
// tests (same discipline as the predicates above). The worker already owns
// the bypass decision (was_smart_bypassed / translate_decision_bypassed ->
// should_translate); this only NAMES it through the SAME
// ClassifySmartBypassPulseForText classifier the drag and double-Ctrl+C gates
// in main.cpp use, so the three surfaces can never disagree about the reason.
//   - line_empty:   the R5 empty-capture paths own their own notices; an
//                   empty capture is not a smart bypass and must never pulse.
//   - should_translate: translation continues; there is no skip to name.
//   - otherwise:    classify `text` - the whole capture, or the WS2 tail the
//                   decision was actually made on - against (target, source).
inline SmartBypassPulseReason TypingBypassPulseReason(bool line_empty,
                                                      bool should_translate,
                                                      std::wstring_view text,
                                                      std::string_view target,
                                                      std::string_view source) {
    if (line_empty || should_translate) {
        return SmartBypassPulseReason::None;
    }
    return ClassifySmartBypassPulseForText(text, target, source);
}

class PipelineWorker {
public:
    PipelineWorker(AppConfig& config, TranslationManager& engine, FloatingBadge& badge);
    ~PipelineWorker();

    void Start();
    void Stop();

    // Enqueues a translation pipeline task if not already busy.
    // Returns true if task was accepted, false if currently busy.
    // F3 (session 260908_0003): shift_enter_count is the hook's K for the
    // current composition block (see PipelineTask::shift_enter_count); 0 for
    // callers without block context (double-Ctrl+C, tests).
    bool PostTask(bool is_shift_enter, HWND target_hwnd = nullptr,
                  int shift_enter_count = 0);

    // Returns true if the worker is actively executing a task.
    // R1-17 (v0.10.4 sweep, 261029_0001): ACQUIRE - the consumer half of the
    // release/acquire pair PostTask publishes. The relaxed load that used to
    // sit here matched nothing: an acquire is what makes the publication
    // ordered (busy true -> in-flight target -> queued task) for the hook
    // thread reading it. Benign on the shipped x64 build (TSO); on a weakly
    // ordered architecture the missing edge could hand the hook busy=true
    // with the REQ-003 same-window target not yet visible.
    bool IsBusy() const { return is_busy_.load(std::memory_order_acquire); }

    // REQ-003 (Issue C, session 260910_0003): the target_hwnd of the task
    // currently in flight, for the hook thread's same-window bare-Enter
    // guard (BusyEnterSameWindowSuppressed, hook.hpp). nullptr while idle.
    // Published under the exact discipline of is_busy_: set by PostTask
    // BEFORE the queue push (the hook may read it as soon as IsBusy() flips
    // true), cleared in ExecuteTask's BusyGuard destructor right AFTER
    // is_busy_ goes false, so the pair (busy, hwnd) never advertises a
    // finished task. R1-17: ACQUIRE, not relaxed - this load is the consumer
    // half of PostTask's `busy_target_hwnd_.store(..., release)` (sequenced
    // after the winning acq_rel exchange), so acquiring it is what guarantees
    // the in-flight target is visible to the hook once busy reads true. The
    // pre-fix comment claimed relaxed sufficed; it did not (a release store
    // pairs only with an acquire load of the same atomic).
    HWND BusyTargetHwnd() const {
        return busy_target_hwnd_.load(std::memory_order_acquire);
    }

    // R5 (Debug-Surgical): called (on the worker thread, never the hook
    // thread) exactly when the Enter path takes the new hold-and-notice
    // empty-capture branch (see EmptyCaptureNeedsHold). The registered
    // callback must marshal to the GUI thread itself - main.cpp registers a
    // wrapper over TooltipWindow::ShowMessageThreadSafe, which is already the
    // REQ-R10 thread-safe seam. Follows the existing SetXxxCallback contract:
    // registered once at startup BEFORE Start(), read-only afterwards
    // (identical discipline to KeyboardHook::SetDoubleCtrlCCallback), so the
    // worker thread reads it without a lock.
    void SetEmptyCaptureCallback(std::function<void()> cb) {
        empty_capture_cb_ = std::move(cb);
    }

    // REQ-042: called (on the worker thread) exactly when the Enter
    // path takes the tail-unchanged short-circuit AND the verbatim prefix
    // still holds translatable text (see UntranslatedResidueNoticeWarranted).
    // Same contract as SetEmptyCaptureCallback: registered once at startup
    // BEFORE Start(), read-only afterwards, so the worker thread reads it
    // without a lock. main.cpp registers a TooltipWindow::ShowMessageThreadSafe
    // wrapper (the REQ-R10 seam) that surfaces the localized
    // StringId::TooltipUntranslatedAbove notice - a pure notification; the
    // predicate guarantees paste/selection/ledger state is untouched here.
    void SetUntranslatedResidueCallback(std::function<void()> cb) {
        untranslated_residue_cb_ = std::move(cb);
    }

    // REQ-051 (session 260921, symptom A-2): called (on the worker thread)
    // exactly when the Enter path's capture seam reports
    // EnterCaptureResult::CopyChordDropped and the task took the loud
    // (outside-paste-window) hold branch - the synthetic Ctrl+C never
    // committed on a selection-capable geometry after the full retry budget.
    // Same contract as the other SetXxxCallback seams: registered once at
    // startup BEFORE Start(), read-only afterwards. main.cpp registers a
    // TooltipWindow::ShowMessageThreadSafe wrapper surfacing the EXISTING
    // StringId::TooltipCopyFailed notice; the DroppedChordFailureStreakSurfaces
    // policy gates the call to once per consecutive-streak.
    void SetCopyChordFailedCallback(std::function<void()> cb) {
        copy_chord_failed_cb_ = std::move(cb);
    }

    // 261108_0002 (WS3): registered once before Start(); the worker-thread
    // callback must marshal to the back-translate worker without blocking.
    void SetBackTranslateCallback(BackTranslateCallback cb);

    // REQ-047 D1 (design §A-1, Tech Gate §D1 #2/#3): called on the worker
    // thread exactly when ExecuteTask's Translate() surfaces a strict local
    // failure (TranslationStatus::CloudConsentBlocked,
    // TranslationStatus::LocalModelMissing or
    // TranslationStatus::LocalModelLoadFailed — the 261124_0001
    // "model cannot be loaded" status) OR a successful translation
    // (TranslationStatus::Ok with a non-empty result). Same contract as the
    // other SetXxxCallback seams: registered once at startup BEFORE Start(),
    // read-only afterwards, so the worker thread reads it without a lock.
    // main.cpp registers a wrapper that marshals the strict failure through
    // the SEC-ADJ value-queue modal seam (RequestEngineUnavailableModal) with
    // a GUI-thread streak latch; the success signal resets that latch so a
    // later recurrence re-arms the modal. The callback runs on the worker
    // thread - the registered wrapper itself performs the GUI-thread hop.
    void SetEngineUnavailableCallback(std::function<void(TranslationStatus)> cb) {
        engine_unavailable_cb_ = std::move(cb);
    }

    // 261121_0002 (multi-chunk PROGRESS + CANCEL UI, T5): GUI-thread cancel
    // request for the task currently in flight. main.cpp's badge single-click
    // branches on IsBusy() - the ONE busy contract, no second notion of
    // "in flight" is introduced - and calls this when a task is running.
    //   * In flight (the per-task token exists): set the flag with a RELEASE
    //     store (the chunk loops poll it with ACQUIRE through
    //     ChunkLoopCancelRequested) and arm the badge's "Cancelling..." label
    //     for immediate click feedback. The engine manager reports
    //     TranslationStatus::Canceled once the current chunk / pipe request
    //     returns (an in-flight request is NOT abortable - design-pick
    //     "Honest limitations"), so the feedback is bounded but not instant.
    //   * Idle: no-op. The token is created per task and cleared when the
    //     task finishes, so a click can never cancel a later task.
    // Thread-safety: callable from the GUI thread; cancel_mutex_ guards only
    // the pointer handoff (std::shared_ptr is not atomic), the flag itself is
    // the atomic the workers poll.
    void RequestCancelTranslation();

    // 261121_0002 (T5): called (on the worker thread) exactly once per
    // CANCELED task - the engine manager maps a user cancel on every leg to
    // TranslationStatus::Canceled. Same contract as the other SetXxxCallback
    // seams: registered once at startup BEFORE Start(), read-only afterwards,
    // so the worker thread reads it without a lock. main.cpp registers a
    // TooltipWindow::ShowMessageThreadSafe wrapper surfacing the localized
    // StringId::TooltipTranslationCancelled notice.
    void SetTranslationCancelledCallback(std::function<void()> cb) {
        translation_cancelled_cb_ = std::move(cb);
    }

    // 261121_0002 (T5): called (on the worker thread) at most ONCE per worker
    // lifetime: the first time a translation reports a genuine multi-chunk
    // plan (ShowChunkProgress) the process surfaces the
    // StringId::TooltipCancelHint notice, so the user learns the badge
    // single-click cancels a long run. Same registration contract as the
    // seams above; the one-shot latch is a plain bool because only the worker
    // thread reads/writes it.
    void SetFirstMultiChunkHintCallback(std::function<void()> cb) {
        first_multichunk_hint_cb_ = std::move(cb);
    }

    // 261226_0001 Wave 0.2 follow-up (Unit C wire, v0.10.14 §7.1-2): called
    // (on the worker thread) exactly when the Enter path takes the smart-bypass
    // send-through arm with a non-empty capture (worker.cpp
    // decision=bypass_pipeline reason=smart_bypass), carrying the named reason
    // from TypingBypassPulseReason. Same registration contract as the other
    // SetXxxCallback seams: registered once at startup BEFORE Start(),
    // read-only afterwards, so the worker thread reads it without a lock. The
    // registered wrapper marshals to the GUI thread itself (main.cpp mirrors
    // the show_smart_bypass_pulse lambda over
    // TooltipWindow::ShowMessageThreadSafe with kSmartBypassPulseAutohideMs);
    // the worker never touches a window. A None reason is never delivered.
    void SetSmartBypassBypassedCallback(std::function<void(SmartBypassPulseReason)> cb) {
        smart_bypass_bypassed_cb_ = std::move(cb);
    }

    // V10F (RISK-03, session 261122_0002 P2-D): the typing-mode error-detail
    // seam. Called (on the worker thread) exactly when the Enter path's
    // Translate() reports TranslationStatus::EngineFailed on an OpenAI leg AND a
    // non-empty per-request cause is available, so the user learns WHY the
    // Enter did not translate (HTTP 401 / 404 / 429 / consent, key-masked and
    // bounded by the client) instead of only hearing the error tone - the audit
    // found the typing path had no text surface at all.
    // The registered wrapper MUST marshal to the GUI thread itself (main.cpp
    // registers a TooltipWindow::ShowMessageThreadSafe wrapper with the 3 s
    // autohide timer; the worker never touches a window). Same registration
    // contract as the other SetXxxCallback seams: registered once at startup
    // BEFORE Start(), read-only afterwards, so the worker thread reads it
    // without a lock. The detail string is the per-request carrier
    // (TranslationTaskContext::out_error_detail) with the client's process-wide
    // slot as the fallback; it is UTF-16 by the time it reaches the callback.
    void SetOnTypingError(std::function<void(const std::wstring&)> cb) {
        typing_error_cb_ = std::move(cb);
    }

    // V10F (L4-C, session 261122_0002 P2-D): posts the explicit
    // "translate my selection and replace it in place" task. Same acceptance
    // contract as PostTask (true = accepted, false = a task is already in
    // flight; the single-slot worker model is unchanged): the caller decides
    // what to do when busy. The task runs on the pipeline worker thread with
    // the same clipboard backup / restorer / busy-guard prologue as the Enter
    // path, then ExecuteSelectionReplaceTask:
    //   1. CopyUserSelectionText  - plain Ctrl+C of the LIVE user selection only
    //                               (no SelectAll / SelectMessageBlock /
    //                               EM_SETSEL, no SelectAll rescue, editor and
    //                               terminal classes refused, over-guard
    //                               selections refused),
    //   2. engine_.Translate(selection, ...) with the type-pair snapshot and the
    //      same per-task cancel token / chunk-progress wiring as the Enter
    //      path (a badge click can cancel it),
    //   3. PasteAndRestore      - the Ctrl+V replaces the still-live selection,
    //   4. the ledger/last-paste bookkeeping is refreshed on success exactly like
    //      the Enter paste branch (so the next Enter sees a live ledger entry),
    //      and the user's selection is left untouched on every failure arm.
    // No Enter is ever injected by this flow (the user did not press Enter), so
    // K / the REQ-041/042 clamps / the smart bypass / the send gate are all
    // out of the picture by construction.
    bool PostSelectionReplaceTask(HWND target_hwnd);

private:
    void WorkerLoop(std::stop_token stop_token);
    void ExecuteTask(const PipelineTask& task);
    // V10F (L4-C): the selection-replace body (pipeline worker thread). Takes
    // over AFTER ExecuteTask's shared prologue (clipboard backup, RAII
    // restorer, busy guard, IME flush) - see the PostSelectionReplaceTask
    // contract above. restorer_active is the caller's scope-exit RAII guard
    // flag: the flow disarms it only when PasteAndRestore confirmed the original
    // clipboard was restored (the same F7 algebra as the Enter paste branch).
    void ExecuteSelectionReplaceTask(const PipelineTask& task, const ClipboardBackup& backup,
                                     bool& restorer_active);
    // 261121_0002 (T5): worker-thread one-shot evaluator for the multi-chunk
    // hint above (called from the TranslationTaskContext on_chunk slot; no-op
    // for single-chunk plans and after the first firing).
    void OnFirstMultiChunkTick(std::size_t total);

    AppConfig& config_;
    TranslationManager& engine_;
    FloatingBadge& badge_;

    std::atomic<bool> is_busy_{false};
    std::atomic<bool> running_{false};

    // REQ-003: in-flight task's target, published in PostTask before the
    // queue push and cleared on ExecuteTask exit (after is_busy_). Read by
    // the hook thread via BusyTargetHwnd(). See that accessor's contract.
    std::atomic<HWND> busy_target_hwnd_{nullptr};

    // R5: set once at startup via SetEmptyCaptureCallback (see contract there).
    std::function<void()> empty_capture_cb_;

    // REQ-042: set once at startup via SetUntranslatedResidueCallback (see
    // contract there). Single-worker-thread read inside ExecuteTask.
    std::function<void()> untranslated_residue_cb_;

    // REQ-047 D1: set once at startup via SetEngineUnavailableCallback (see
    // contract there). Single-worker-thread read inside ExecuteTask.
    std::function<void(TranslationStatus)> engine_unavailable_cb_;

    // REQ-051 (symptom A-2): set once at startup via SetCopyChordFailedCallback
    // (see contract there). Single-worker-thread read inside ExecuteTask.
    std::function<void()> copy_chord_failed_cb_;

    // 261108_0002 (WS3): single-worker-thread read inside ExecuteTask.
    BackTranslateCallback back_translate_cb_;

    // 261121_0002 (T5): the per-task cancel token. Created in ExecuteTask
    // immediately before the engine call and cleared on every exit (the RAII
    // guard plus the explicit clear right after the call), so a stale token
    // can never cancel a later task. cancel_mutex_ guards the POINTER handoff
    // only (RequestCancelTranslation runs on the GUI thread and std::shared_ptr
    // is not atomic); the flag itself is the atomic the chunk loops poll.
    std::mutex cancel_mutex_;
    std::shared_ptr<std::atomic_bool> cancel_token_;

    // 261121_0002 (T5): set once at startup via the two SetXxxCallback seams
    // above. Single-worker-thread reads inside ExecuteTask.
    std::function<void()> translation_cancelled_cb_;
    std::function<void()> first_multichunk_hint_cb_;

    // 261226_0001 Wave 0.2 follow-up (Unit C wire): set once at startup via
    // SetSmartBypassBypassedCallback (see contract there). Single-worker-thread
    // read inside ExecuteTask's bypass send-through arm.
    std::function<void(SmartBypassPulseReason)> smart_bypass_bypassed_cb_;

    // V10F (RISK-03): set once at startup via SetOnTypingError (see the
    // contract there). Single-worker-thread read inside ExecuteTask.
    std::function<void(const std::wstring&)> typing_error_cb_;

    // 261121_0002 (T5): the one-shot latch for the multi-chunk hint. Only the
    // pipeline worker thread touches it (the on_chunk slot), so a plain bool
    // is the whole synchronization story - same discipline as the ledger.
    bool first_multichunk_hint_fired_ = false;

    // REQ-051 (symptom A-2): consecutive dropped-chord captures on the Enter
    // path (EnterCaptureResult::CopyChordDropped verdicts that took the loud
    // hold branch). DroppedChordFailureStreakSurfaces consumes it; reset on
    // every successful (non-empty) capture - the recovery-clear half of the
    // streak latch. Benign empty captures (provably-empty exemption, smart
    // bypass) neither increment nor reset it. Single-worker-thread state,
    // same discipline as the last-paste ledger below.
    int dropped_chord_streak_ = 0;

    // REQ-051 (symptom B-2): consecutive engine-failure outcomes
    // (EngineFailed / CloudConsentBlocked / LocalModelMissing) on the Enter
    // path. EnterEngineFailureSurfacesModal consumes it; reset on every
    // successful translation. Single-worker-thread state, same discipline.
    int consecutive_engine_failures_ = 0;

    // REQ-034 F3-B: GetTickCount64() stamp of the last SUCCESSFUL paste
    // (pasted == true branch in ExecuteTask). Read by the empty-capture
    // paste-window gate at the EmptyCaptureNeedsHold entry (see
    // PasteWindowSuppressNotice contract in this header). Written and read
    // only on the pipeline worker thread - the atomic is defensive
    // (design §2.2.1), so relaxed ordering is sufficient. 0 = never pasted.
    std::atomic<uint64_t> last_paste_ms_{0};

    // REQ-F2: last paste ledger - the (target, pasted text) memory that the
    // capture stage compares against (see PastedPrefixNeedsSkip above).
    // At most one entry: only the most recent successful paste matters. All
    // reads/writes happen on the pipeline worker thread inside ExecuteTask;
    // plain members are sufficient (same single-thread discipline as
    // last_paste_ms_'s design intent). hwnd==nullptr means "no memory".
    HWND last_paste_target_ = nullptr;
    std::wstring last_paste_text_;
    // S2 (session 260914_0001, design spec 222500 §2.3/§7.1.1): canonical
    // twin of last_paste_text_, written ATOMICALLY with the original in the
    // paste-success block (one adjacent statement pair, same expression
    // sequence). The ledger verdict and the PrefixWithTail tail slice both
    // operate in THIS representation (spec §2.3 v2): length-changing
    // transforms (CRLF -k, NFC jamo -4) destroy the pre-S2 byte-prefix
    // invariant "last_paste_text_.size() == matching prefix length of line",
    // so prefix length is only well-defined in canonical space.
    //
    // Lifecycle contract (spec §7.1.1; every quiescent point MUST satisfy):
    //   last_paste_canonical_.empty() == last_paste_text_.empty()
    //   - init:            both empty (members' default init)
    //   - successful paste: written adjacent to last_paste_text_ = translated
    //   - invalidation:    cleared ADJACENT to every last_paste_text_.clear()
    //                      (both existing sites: the send-through one-shot
    //                      clear and the ledger_maint wipe) - there must be
    //                      NO code path that clears one without the other
    //                      (a stale canonical twin would make the next Enter
    //                      compare against a DIFFERENT paste's canonical
    //                      form - the cross-task contamination class BUG-005
    //                      fixed for the original ledger)
    //   - tear-down:       same worker destruction as last_paste_text_
    // Single-worker-thread discipline, same as the ledger pair above.
    std::wstring last_paste_canonical_;
    // REQ-F5: the pasted text's END offset in the tracked window, sampled
    // (EM_GETSEL) at the moment of the last successful paste - the geometry
    // proof that a later empty capture means "no edit since the paste".
    // kEditCaretUnknown (UINT32_MAX, from win32_input.hpp) = no valid memory;
    // refreshed in lockstep with last_paste_target_/last_paste_text_ and
    // cleared in the same maintenance block, so the three never diverge.
    // Single-worker-thread discipline, same as the ledger pair above.
    DWORD last_paste_end_offset_ = kEditCaretUnknown;
    // 261209_0001 U6 (v0.10.13): the Type target revision (config U5's
    // Snapshot::type_target_revision) captured from the I4 snapshot at the
    // moment of the last successful paste - the identity the next Enter's
    // ledger presence test compares against the fresh snapshot's revision
    // (see PasteLedgerTargetRevisionMatches in this header). A target change
    // A->B between paste and Enter invalidates the ExactMatch /
    // PrefixWithTail / REQ-F5-promote arms even though the pasted bytes still
    // match, routing the capture to the normal no-ledger re-translation path
    // (the successful paste then re-anchors the ledger at the new revision).
    // Lifecycle contract (same adjacent-write discipline as the S2 canonical
    // twin): written next to the last_paste_target_/text_ stores at BOTH
    // paste-success sites (the Enter path and the selection-replace flow -
    // both refresh this ledger), reset to 0 next to EVERY
    // last_paste_target_ = nullptr wipe (the /039 promote arm and the task-
    // end ledger-maintenance clear), and left untouched by the smart-bypass
    // re-anchor (the paste identity - and the target it was produced under -
    // does not change when the remembered text is merely extended). When
    // hwnd == nullptr ("no memory") the revision value is meaningless.
    // Single-worker-thread discipline, same as the ledger members above.
    std::uint64_t last_paste_type_target_revision_ = 0;

    std::mutex queue_mutex_;
    std::condition_variable cv_;
    std::queue<PipelineTask> queue_;
    std::jthread thread_;
};

} // namespace emebalachat
