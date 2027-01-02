#ifndef EMEBALACHAT_UI_BADGE_TRANSIENT_HPP
#define EMEBALACHAT_UI_BADGE_TRANSIENT_HPP

#include "badge.hpp"
#include "../config.hpp"
#include "diag_logger.hpp"  // 270102 E4-A: canonical Emebala_common header
#include "../i18n.hpp"
#include "../smart_bypass.hpp"
#include "unicode_utils.hpp"  // 270102 E4-A: canonical Emebala_common header

#include <cwctype>
#include <string>
#include <string_view>
#include <utility>

namespace emebalachat {

// ---- REQ-013 (session 260913_0002, user ruling 22:02): transient badge
// language-pair flip during drag-translate ----
//
// User-approved semantics: while a DRAG-context translation runs, the floating
// badge label briefly shows the DRAG pair; when the translation flow ends
// (success, failure, early return, cancellation - ALL exit paths), the label
// restores to the TYPE (typing) pair the badge normally displays.
//
// Contract (display-only):
//  * NO config value is written. The translation engine keeps receiving the
//    pair its caller resolved (persisted drag pair + per-request pivot) - this
//    guard only touches the badge surface.
//  * Restore reads the LIVE type pair (config.GetSnapshot()) at DESTRUCTION
//    time, not a snapshot taken at construction. That is the re-entrancy
//    decision: if the user cycles the type pair (Ctrl+F9) while a drag
//    translation is in flight, the restore lands on the NEW typing pair, and
//    a second drag starting before the first restores is naturally idempotent
//    (its restore also re-reads live state). A stale-snapshot restore would
//    re-display an outdated pair here.
//
// Exit-funnel discipline: callers construct the guard AFTER all early-return
// gates, so the remaining function body has a single return and the destructor
// is the only restore site - no duplicated restore per return.

class TransientDragPairBadge {
public:
    // Flips the badge label to (drag_src -> drag_tgt). Safe to call from any
    // thread: FloatingBadge::SetLanguages marshals the repaint off the GUI
    // thread (REQ-R10 seam) and AppConfig::GetSnapshot takes its mutex (I4
    // discipline for worker-thread reads). `badge` may be a null-window badge
    // (headless / not yet Create()d) - SetLanguages no-ops there.
    TransientDragPairBadge(AppConfig& config, FloatingBadge& badge,
                           std::wstring_view drag_src, std::wstring_view drag_tgt)
        : config_(config), badge_(badge) {
        badge_.SetLanguages(drag_src, drag_tgt);
        DIAG_LOG("UI", "badge_transient show drag pair");
    }

    // Non-copyable, movable (scope-guard idiom).
    TransientDragPairBadge(const TransientDragPairBadge&) = delete;
    TransientDragPairBadge& operator=(const TransientDragPairBadge&) = delete;

    TransientDragPairBadge(TransientDragPairBadge&& other) noexcept
        : config_(other.config_), badge_(other.badge_),
          armed_(std::exchange(other.armed_, false)) {}

    TransientDragPairBadge& operator=(TransientDragPairBadge&&) = delete;

    ~TransientDragPairBadge() {
        if (!armed_) return;
        armed_ = false;
        // LIVE type-pair read (see class comment): the restored label is
        // whatever the user's typing pair is RIGHT NOW - a Ctrl+F9 cycle
        // during the translation is honored at restore time.
        const AppConfig::Snapshot snap = config_.GetSnapshot();
        badge_.SetLanguages(ToUtf16(snap.type_source_language),
                            ToUtf16(snap.type_target_language));
        DIAG_LOG("UI", "badge_transient restore type pair");
    }

private:
    AppConfig& config_;
    FloatingBadge& badge_;
    bool armed_ = true;
};

// ---- 261226_0001 Wave 0.2 Unit C (v0.10.14 §7.1-2): Smart-Bypass Pulse ----
//
// "Why didn't it translate?" was the #1 confusion: the Smart Bypass filter
// (already-target text, URLs/numbers/emoji-only text, and any other refusal
// ShouldTranslate returns false for) dropped a drag / double-Ctrl+C gesture
// silently or with a generic "no selection" notice. The pulse replaces that
// with a quiet ~1.2 s micro-reason bubble naming the actual skip cause,
// gated by the additive AppConfig flag `smart_bypass_pulse` (default true;
// absent-key-safe on pre-261226 config.json files).
//
// The reason classification lives here as PURE functions so the trigger map
// is unit-testable headlessly (tests/261226_unit_c_polish_tests.inc); the
// caller (main.cpp) only maps reason -> StringId -> the existing
// TooltipWindow::ShowMessageThreadSafe seam with the dedicated autohide
// budget below.
//
// Reuses the badge_transient.hpp module: this is the same "transient,
// display-only, no config write" family as TransientDragPairBadge above.
enum class SmartBypassPulseReason {
    None = 0,        // not a bypass / blank input: no pulse (real work continues)
    AlreadyTarget,   // text already in the target language (ShouldTranslate step 5/7)
    LinkOrNumber,    // URL, digits, punctuation or emoji only (no linguistic content)
    ScriptMismatch,  // any other smart-bypass refusal (pinned source == target, etc.)
};

// The pulse auto-hide budget: one short beat - long enough to read the reason,
// short enough to stay "quiet" and never compete with the translation card.
inline constexpr DWORD kSmartBypassPulseAutohideMs = 1200;

// The facts ClassifySmartBypassPulse decides from. All fields are computed by
// ClassifySmartBypassPulseForText from the SAME ShouldTranslate facts (never a
// second bypass implementation), and exposed as a struct so the trigger map can
// be pinned without a live engine/clipboard.
struct SmartBypassPulseFacts {
    bool bypassed = false;               // ShouldTranslate returned false
    bool blank = false;                  // trimmed input is empty
    bool url = false;                    // IsUrl(trimmed)
    bool has_linguistic_content = true;  // HasLinguisticContent(trimmed)
    bool already_target = false;         // detection matches the target (unpinned)
    bool same_pinned_pair = false;       // pinned source == target (step 7)
};

// The trigger map. First match wins and every arm is total:
//   not bypassed / blank            -> None (no bubble; the real flow continues)
//   URL or no linguistic content    -> LinkOrNumber
//   already target / pinned pair    -> AlreadyTarget
//   anything else bypassed          -> ScriptMismatch
constexpr SmartBypassPulseReason ClassifySmartBypassPulse(
    const SmartBypassPulseFacts& facts) noexcept {
    if (!facts.bypassed || facts.blank) {
        return SmartBypassPulseReason::None;
    }
    if (facts.url || !facts.has_linguistic_content) {
        return SmartBypassPulseReason::LinkOrNumber;
    }
    if (facts.already_target || facts.same_pinned_pair) {
        return SmartBypassPulseReason::AlreadyTarget;
    }
    return SmartBypassPulseReason::ScriptMismatch;
}

// TRUE when the pulse should be shown at all: the user's switch is on and the
// classifier attributed the skip to one of the named reasons.
inline constexpr bool SmartBypassPulseEnabled(bool config_flag,
                                              SmartBypassPulseReason reason) noexcept {
    return config_flag && reason != SmartBypassPulseReason::None;
}

// Reason -> localized StringId. None falls back to the pre-v0.10.14 generic
// notice (StringId::TooltipNoSelection) so a disabled pulse keeps the shipped
// "nothing to translate" feedback instead of going silent.
inline constexpr StringId SmartBypassPulseStringId(SmartBypassPulseReason reason) noexcept {
    switch (reason) {
        case SmartBypassPulseReason::AlreadyTarget:
            return StringId::BypassPulseAlreadyTarget;
        case SmartBypassPulseReason::LinkOrNumber:
            return StringId::BypassPulseLinkNumber;
        case SmartBypassPulseReason::ScriptMismatch:
            return StringId::BypassPulseScriptMismatch;
        case SmartBypassPulseReason::None:
        default:
            return StringId::TooltipNoSelection;
    }
}

// Runtime classifier: derives SmartBypassPulseFacts from the SAME shared
// predicates ShouldTranslate uses (smart_bypass.hpp) and runs the pure map.
// Called AFTER ShouldTranslate returned false at the caller, so the bypass
// itself stays single-sourced; this only names it. Never logs, never writes
// config, never touches the clipboard.
inline SmartBypassPulseReason ClassifySmartBypassPulseForText(
    std::wstring_view text,
    std::string_view target_code_or_name,
    std::string_view source_code_or_name) {
    SmartBypassPulseFacts facts;
    facts.bypassed = !ShouldTranslate(text, target_code_or_name, source_code_or_name);

    std::size_t begin = 0;
    std::size_t end = text.size();
    while (begin < end && std::iswspace(text[begin])) ++begin;
    while (end > begin && std::iswspace(text[end - 1])) --end;
    facts.blank = begin >= end;
    const std::wstring_view trimmed = text.substr(begin, end - begin);
    facts.url = !trimmed.empty() && IsUrl(trimmed);
    facts.has_linguistic_content = !trimmed.empty() && HasLinguisticContent(trimmed);

    const std::string target_code = NormalizeLanguageCode(target_code_or_name);
    const LanguageInfo* target_info = FindLanguageByCode(target_code);
    const std::string target_name =
        target_info ? target_info->name_en : std::string(target_code_or_name);
    const std::string source_norm = NormalizeLanguageCode(source_code_or_name);
    const bool src_pinned =
        source_norm != "AUTO" && !source_code_or_name.empty() &&
        !EqualsIgnoreCaseAscii(source_code_or_name, std::string_view{"Auto Detect"});
    const std::string detected = trimmed.empty() ? std::string("Unknown")
                                                 : DetectLanguage(trimmed);
    facts.already_target =
        !src_pinned && !trimmed.empty() && detected != "Unknown" &&
        detected != "Auto Detect" &&
        (EqualsIgnoreCaseAscii(std::string_view{detected}, std::string_view{target_name}) ||
         EqualsIgnoreCaseAscii(std::string_view{NormalizeLanguageCode(detected)},
                               std::string_view{target_code}));
    facts.same_pinned_pair = src_pinned && source_norm == target_code;
    return ClassifySmartBypassPulse(facts);
}

} // namespace emebalachat

#endif // EMEBALACHAT_UI_BADGE_TRANSIENT_HPP
