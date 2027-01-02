#pragma once

// ---------------------------------------------------------------------------
// smart_bypass — the app-side language detection and translation decision
// layer (DetectLanguage / ShouldTranslate / ShouldExplain + URL/linguistic
// helpers).
//
// 270102 Wave E4-A (v0.10.14, wave-e-i18n-common-architecture.md option B1,
// E-4.2): the config-free script predicates moved to the canonical
// Emebala_common module in the engine repo (script_predicates.hpp/.cpp). This
// header re-exports them for every existing call site; the app keeps only the
// detection/decision logic, and the engine core includes script_predicates.hpp
// directly instead of this header. No predicate is defined twice.
// ---------------------------------------------------------------------------

#include "script_predicates.hpp"

#include <string>
#include <string_view>

namespace emebalachat {

// 261111_0001 U6 (v0.10.7, R2-02/R2-04 prompt-label governance): the ONE
// accessor every engine-prompt source label must come from. DetectLanguage
// itself carries the v0.10.7 dominant-script gate (U2's ratio model: a
// family owns the label only with an absolute majority and a clear lead;
// near-ties fall back to the historical priority chain), so a raw call is
// already dominance-gated — this wrapper adds the prompt-side contract on
// top, with NO duplicated logic:
//   * "Unknown" (empty/garbage input) resolves to the canonical AUTO
//     marker, so the engine's built-in language ID decides instead of a
//     bogus label reaching the prompt;
//   * every prompt consumer (typing path src/worker.cpp, drag path
//     src/main.cpp, and the back-translation ladder source that rides the
//     same resolved label) goes through ONE documented seam, so a future
//     label-governance rule has a single insertion point.
// Deliberately NOT folded into DetectLanguage itself: ShouldTranslate
// consumes the raw label for the already-target bypass and its own RC-6
// kanji pair gate, and DetectLanguage must stay a pure text->label fn.
//
// Detects language of given text based on script analysis.
// Returns "Korean", "Japanese", "Vietnamese", "Chinese Simplified", "Russian",
// "Thai", "Arabic", "Hebrew", "Auto Detect", or "Unknown". ("English" as a
// SENTENCE label was removed by F5; the RC-1 1-2 token path below restores it
// for single words; see below.)
// ("Hebrew" added by G-4, REQ-040 batch B-6, user-approved 2026-09-07:
// Hebrew text must never be reported as "Arabic" - the name feeds
// NormalizeLanguageCode -> registry "HE" and the already-target bypass.)
// (F1, session 260908_0003, verify 220010: diacritic-bearing LATIN text
// returns the canonical AUTO name "Auto Detect" instead of a forced language
// identity - NormalizeLanguageCode maps it to "AUTO", so the drag/typing
// chains inject NO source token and Hy-MT2's built-in language ID decides.
// F-10/RC-1 (v0.10.5) carve the narrow exception: 1-2 token inputs are
// resolved by DetectLatinLanguage before this rule is reached.)
// (F5 Phase 2, session 260908_0003, ask audit 181530 condition 1 Option B,
// VP/user adjudication: the pure-ASCII "English" label is REMOVED for general
// Latin text. ASCII Latin cannot separate English from Indonesian/Malay/
// Tagalog/Swahili (all Hy-MT2-supported), so keeping it re-opened a silent
// untranslated passthrough for Latin-script non-English users targeting
// English: SENTENCES return "Auto Detect" and the model's built-in language
// ID decides. RC-1 (v0.10.5 handoff section 2.2) restores a NARROW exception:
// 1-2 token inputs matching high-frequency English core vocabulary or
// stopwords resolve to "English" (single common words spend no engine round
// trip), and 1-2 token words with a non-English distinctive diacritic or
// stopword resolve to that language. The true EN->EN identity bypass for
// sentences survives ONLY for an explicitly pinned English source
// (ShouldTranslate step 7). Accepted cost per the audit: a multi-word English
// sentence under Auto targeting English spends one local inference and
// returns near-identical output.)
// (G-04, 261111_0001 fix-list round 2: that short-sample claim is REFUSED on
// counter-evidence - a second language's distinctive diacritic, another Latin
// language's stopword, or an English core-vocabulary word - and then falls
// back to the AUTO marker, so "hello senor" is no longer asserted Spanish.)
std::string DetectLanguage(std::wstring_view text);

// THE PROMPT-LABEL ACCESSOR (governance contract documented above):
// dominance-gated via DetectLanguage, plus the "Unknown" -> "Auto Detect"
// normalization every engine-prompt consumer must share. Inline, thin — the
// logic lives exclusively in DetectLanguage (U2); no duplication here.
inline std::string DetectLanguageForPrompt(std::wstring_view text) {
    std::string label = DetectLanguage(text);
    if (label == "Unknown") {
        return "Auto Detect";
    }
    return label;
}

// Returns true if text represents a standalone URL or web domain.
bool IsUrl(std::wstring_view text);

// Returns true if text contains any linguistic characters (letters/ideographs) as opposed to pure numbers, symbols, spaces, or emojis.
bool HasLinguisticContent(std::wstring_view text);

// Core translation decision engine.
// Evaluates whether the given text needs translation to target_code_or_name.
// Returns false if text is empty/whitespace, a URL, pure digits/symbols/emojis, or if source language matches target.
bool ShouldTranslate(
    std::wstring_view text,
    std::string_view target_code_or_name,
    std::string_view source_code_or_name = "Auto Detect"
);

// 261226_0001 Wave 2 Unit E (v0.10.14 blueprint §2.7): the Explain eligibility
// gate. Deliberately DIFFERENT from ShouldTranslate: an explanation is most
// useful for text that is ALREADY in the user's own language, so the
// already-target bypass, the 70% dominant-script pivot and the Chinese-variant
// / short-kanji disambiguations of ShouldTranslate do not apply here.
//   * Skip: empty/whitespace-only, URL-only (standalone URL), text with no
//     linguistic content (digits/punctuation/emoji only), and the console
//     SIGINT shape ("^C" or a raw ETX U+0003 inside the text - the pure half of
//     the IsConsoleCaptureUnsafe guard; the HWND-level console gate stays in
//     main.cpp).
//   * Allow: same-language prose (KO->KO, EN->EN), single words, and
//     mixed-script technical text.
bool ShouldExplain(std::wstring_view text);

} // namespace emebalachat
