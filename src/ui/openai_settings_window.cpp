#include "openai_settings_window.hpp"

#include "../config.hpp"      // REQ-051 D: AppConfig read-modify-write for the [삭제] persist
#include "../diag_logger.hpp" // REQ-047 D3 §C.4: control-creation verification logging
#include "../i18n.hpp"
#include "../unicode_utils.hpp"
#include "settings_hub_window.hpp" // 261203_0001 SP-3b: the SP-3a pure system-prompt
                                   // helpers (NormalizeSystemPromptUiState /
                                   // SystemPromptStateFromText / the 4000 UI cap)
#include "system_prompt_editor_core.hpp" // 261205_0002 S5: shared effective/built-in truth
#include "theme.hpp"          // 261128_0001 (core-dialog chrome): active theme tokens
#include "window_chrome.hpp"  // 261128_0001: shared fail-soft dark dialog chrome

#include <commctrl.h> // Wave 2C: SysTabControl32 (WC_TABCONTROLW) for 2-tab prompt editor

#include <algorithm>
#include <atomic>
#include <cctype>  // V10F BUG-05: ASCII lowercase/digit tests in the consent scope parser
#include <cmath>   // 261128_0001: std::isfinite in ParseOpenAiTemperatureField
#include <cwchar>  // 261128_0001: std::wcstod in ParseOpenAiTemperatureField
#include <sstream> // 261128_0001: std::wostringstream in FormatOpenAiTemperatureField
#include <deque>   // R1-9: by-value fetch-result queue (SEC-B5 house transport)
#include <functional> // 261122_0001 B-U6fix: the dropped-width plan's measurer
#include <memory>
#include <mutex>   // R1-9: guards the fetch-result queue
#include <string>
#include <string_view>
#include <thread>
#include <utility> // 261121_0001 U-H: std::move of the reasoning item list
#include <vector>

// REQ-050 (cue banners): EM_SETCUEBANNER (0x1501, ECM_FIRST + 1) ships in the
// Vista+ SDK headers; define it defensively so the cue-banner sends below
// survive an older/minimal windows.h. It only works under the UNICODE build
// (the project compiles /DUNICODE) — which is also why SendMessageW is used.
#ifndef EM_SETCUEBANNER
#define EM_SETCUEBANNER 0x1501
#endif

namespace emebalachat {

namespace spcore = system_prompt_editor_core;

// ---- 261116_0003 P9c-1b: the declaration checklist's pure folds -----------
// Defined BEFORE the dialog proc (which calls them). Namespace scope, like
// PlanOpenAiComboSelection below, so the unit suite drives the exact helpers
// the dialog proc calls. They stay out of the header on purpose (TU-scope
// helpers; the suite forward-declares them, which openai_settings_window.hpp
// does not).

// The checklist row set: every registry row carrying kLangOpenAi, in REGISTRY
// order, AUTO excluded (a source-only marker). THE UNFILTERED SET ON PURPOSE:
// the OpenAI engine VIEW is declaration-filtered since P9c-1a, so a checklist
// drawn from that filtered view could never show an unchecked language again
// (the P9c-1a §6 handoff hazard names the exact function never to call here).
std::vector<std::string> OpenAiDeclarationRowCodes() {
    std::vector<std::string> rows;
    for (const LanguageInfo& row : GetSupportedLanguages()) {
        if (row.code == "AUTO") continue;
        if ((row.engine_mask & kLangOpenAi) == 0) continue;
        rows.push_back(row.code);
    }
    return rows;
}

// Declaration codes -> selected row indices (the pre-select half of the
// fold). Unknown codes match no row and select nothing; duplicates in the
// declaration collapse through the per-row scan; the indices follow the ROW
// order. An empty declaration folds to an empty selection, which the OK path
// applies as "not declared" = the documented fail-open.
std::vector<int> OpenAiDeclarationSelection(const std::vector<std::string>& declared,
                                            const std::vector<std::string>& rows) {
    std::vector<int> selected;
    for (std::size_t i = 0; i < rows.size(); ++i) {
        for (const std::string& code : declared) {
            if (code == rows[i]) {
                selected.push_back(static_cast<int>(i));
                break;
            }
        }
    }
    return selected;
}

// Selected row indices -> declaration codes. Invalid and duplicate indices
// drop; the result follows the ROW order, which IS the canonical registry
// order, so the fold hands the locked verb an already-canonical set. An
// empty selection folds to an empty declaration = not declared = the
// documented fail-open (the OpenAI views return to the full set).
std::vector<std::string> OpenAiDeclarationFromSelection(
    const std::vector<int>& selected, const std::vector<std::string>& rows) {
    std::vector<std::string> declared;
    for (const int idx : selected) {
        if (idx < 0 || static_cast<std::size_t>(idx) >= rows.size()) continue;
        const std::string& code = rows[static_cast<std::size_t>(idx)];
        if (std::find(declared.begin(), declared.end(), code) == declared.end()) {
            declared.push_back(code);
        }
    }
    return declared;
}

// ---- 261121_0001 U-H (contracts C2/C4): the reasoning-effort combo plan -----
// Defined BEFORE the dialog proc (which calls it) and at NAMESPACE scope (not
// the anonymous block) so the unit suite drives the exact algorithm the dialog
// applies - the same split as the declaration folds above and
// PlanOpenAiComboSelection below. openai_settings_window.hpp is outside this
// unit's write boundary, so the suite forward-declares it.

// An advertised effort token is server-supplied text that ends up (a) in a
// combo item and (b) in the request body. Cap it and keep it to printable
// ASCII without spaces: a hostile or sloppy /v1/models body can then inject
// neither control characters nor a multi-megabyte item, and the body stays
// unambiguous. Real tokens ("none", "minimal", "low", "medium", "high",
// "xhigh") are far inside this bound.
inline constexpr std::size_t kMaxReasoningEffortTokenChars = 32;

// The reasoning combo's item list (contract C2/C4). Item i IS the persisted
// `reasoning_effort` value; the EMPTY string is the SERVER-DEFAULT item, which
// is why it always occupies index 0 (the default selection) and needs no
// separate flag: C2 defines "" as "omit the key from the request body".
//   * the selected model advertised efforts -> [""] + those efforts,
//     deduplicated in SERVER order (the server's own order is the only ranking
//     information available);
//   * nothing usable advertised -> [""] + the standard fallback list. That
//     fallback is the whole point of the contract: OpenAI and Gemini return no
//     capability metadata at all, and vLLM / llama-server / LiteLLM rarely do,
//     so without it the setting would be unusable on most endpoints.
// A list that sanitizes to nothing (all-garbage metadata) counts as "advertised
// nothing" and takes the fallback, so junk can never leave the user with a
// one-item combo. Never returns an empty vector.
std::vector<std::string> PlanReasoningEffortItems(
    const std::vector<std::string>& advertised_efforts) {
    const auto sanitize = [](std::string_view token) -> std::string {
        std::size_t begin = 0;
        std::size_t end = token.size();
        while (begin < end && (token[begin] == ' ' || token[begin] == '\t')) ++begin;
        while (end > begin && (token[end - 1] == ' ' || token[end - 1] == '\t')) --end;
        const std::string_view trimmed = token.substr(begin, end - begin);
        if (trimmed.empty() || trimmed.size() > kMaxReasoningEffortTokenChars) return {};
        for (const char c : trimmed) {
            const unsigned char u = static_cast<unsigned char>(c);
            if (u < 0x21 || u > 0x7E) return {}; // control/space/non-ASCII
        }
        return std::string(trimmed);
    };
    std::vector<std::string> items{std::string{}}; // index 0 = server default (unset)
    for (const std::string& raw : advertised_efforts) {
        std::string token = sanitize(raw);
        if (token.empty()) continue;
        if (std::find(items.begin(), items.end(), token) != items.end()) continue;
        items.push_back(std::move(token));
    }
    if (items.size() == 1) {
        // Nothing usable was advertised: the standard list in the
        // OpenAI-documented order (none < minimal < low < medium < high).
        for (const char* value : {"none", "minimal", "low", "medium", "high"}) {
            items.emplace_back(value);
        }
    }
    return items;
}

// 261121_0001 fix round 1 (F-4): ONE (re)population step of the reasoning combo,
// as a pure function so the suite drives the exact reconciliation the dialog
// runs. The bug it fixes: the dialog's FIRST population happens before any fetch
// has completed, so it can only offer the STANDARD fallback list; a saved
// server-extension value (OpenRouter's "xhigh") is not in that list, and the old
// code overwrote the state with the fallback's server-default item — silently
// losing the user's preference before the catalog that advertises it arrived.
//   * `items`     — a PlanReasoningEffortItems() result (never empty; index 0 is
//                   the server-default item whose value is "").
//   * `value`     — the value the dialog currently carries ("" = server default).
//   * `pending`   — true while `value` came from config and no list has shown it
//                   yet (only possible for a non-empty value outside the
//                   fallback list).
// Writes the index the combo must select, the value the dialog carries after the
// population, and the new pending state. Rules:
//   * a list that carries `value`            -> select it, value unchanged,
//                                              pending cleared (it is shown now);
//   * a list that does not, while pending    -> server-default item selected,
//                                              value KEPT (the user's saved
//                                              choice survives; OK persists it,
//                                              and the request-side 400 retry
//                                              covers a model that rejects it);
//   * a list that does not, otherwise        -> server-default item selected and
//                                              the value becomes "" (the
//                                              documented converge-on-default
//                                              rule for a value the current model
//                                              does not offer).
void PlanOpenAiReasoningComboPopulate(const std::vector<std::string>& items,
                                      const std::string& value,
                                      bool pending,
                                      int& out_select,
                                      std::string& out_effective,
                                      bool& out_pending) {
    if (items.empty()) {
        // Defensive only: PlanReasoningEffortItems never returns an empty list.
        out_select = 0;
        out_effective = (pending && !value.empty()) ? value : std::string();
        out_pending = pending && !value.empty();
        return;
    }
    std::size_t match = 0;
    bool shown = false;
    for (std::size_t i = 0; i < items.size(); ++i) {
        if (items[i] == value) {
            match = i;
            shown = true;
            break;
        }
    }
    // Index 0 is the server-default item: matching it is not "the list offers
    // the saved value", it is the absence of one.
    const bool offers_value = shown && match != 0;
    out_select = static_cast<int>(match);
    if (!offers_value && pending && !value.empty()) {
        out_effective = value;
        out_pending = true;
        return;
    }
    out_effective = items[match];
    out_pending = false;
}

// ---- 261122_0001 B-U4 (design-pick item 9): the profile-row behavior seams ---
// Everything in this block runs on the GUI thread inside the dialog proc, and
// every piece that can be decided without an HWND is a PURE function defined
// here at namespace scope (the same split as the declaration folds and the
// reasoning planners above) so tests/openai_profile_tests.inc drives the EXACT
// algorithm the dialog applies. The suite forward-declares these; they stay out
// of openai_settings_window.hpp on purpose (TU-scope helpers, not public API).

// REQ-045/REQ-050: the masked read-back placeholder ("abcdef***") that means
// "the saved pair is still in effect; do not treat this text as a key". Moved
// above the anonymous namespace by B-U4 so the namespace-scope save-path helper
// below shares this ONE definition with the IDOK / fetch-probe call sites (no
// second mask test can drift).
// 261122_0001 fix-D (R1-14 / SR2-03 / SR4-01 / SR5-F6): EXACT compare against
// the mask string the dialog actually rendered for its current pair — the old
// suffix heuristic (>3 chars ending "***") kept the old pair for ANY typed key
// ending in "***" (e.g. "sk-live-abc***"), silently discarding the typed key.
// The placeholder is display text, never a secret, so comparing it verbatim is
// safe.
bool IsMaskedPlaceholder(std::string_view keyUtf8, std::string_view rendered_mask) {
    return !rendered_mask.empty() && keyUtf8 == rendered_mask;
}

// The exact placeholder text the dialog rendered into the key edit for `pair`
// (what WM_INITDIALOG / the profile-pick seeding wrote): MaskOpenAiApiKey of
// the unprotected saved key. Empty when there is no usable pair — then the
// edit cannot hold rendered display text, so nothing compares as a placeholder.
// The cleartext is scrubbed before return; the DPAPI round trip mirrors the
// dialog's own seeding path (button-click frequency, never a hot path).
std::string RenderedOpenAiKeyPlaceholder(const OpenAiConfig& pair) {
    std::string key;
    std::string mask;
    if (!pair.api_key_dpapi.empty() && UnprotectOpenAiApiKey(pair.api_key_dpapi, key)) {
        mask = MaskOpenAiApiKey(key);
    }
    SecureZeroMemory(key.data(), key.size());
    return mask;
}

// The reasoning-effort re-seed rule (design item 9, risk R3). Selecting a
// profile hands the form a NEW saved value, and the dialog's think-combo state
// has three parts: the effective value, the combo's item list, and the F-4
// "pending" flag. This helper owns the value it carries and whether that value
// is still awaiting a list that can show it. The rule is exactly the F-4
// WM_INITDIALOG convention (one saved value, one pending arm) applied to a
// mid-dialog change of provenance:
//   * a non-empty saved effort is PENDING (the combo can only show the standard
//     fallback until a catalog arrives, so a server-extension value such as
//     OpenRouter's "xhigh" must survive to the save path);
//   * an empty saved effort is the server default, nothing to preserve.
// RefreshReasoningCombo then reconciles the value against the current list, so
// a standard value is selected immediately and pending clears. Out-parameter
// form (not a struct) so the unit suite can forward-declare and drive it
// without duplicating a type definition across TUs — the same shape as
// PlanOpenAiReasoningComboPopulate above.
void PlanOpenAiReasoningReseed(std::string_view saved_value, std::string& out_value,
                               bool& out_pending) {
    out_value.assign(saved_value);
    out_pending = !out_value.empty();
}

// Display sanitizer for strings that came from user data (a profile name, or
// the base_url/model a profile name is derived from). Reuses the R2-M/G-02
// precedent rather than restating its strip set: SanitizeOpenAiErrorDetail's
// pass 1 drops the invisible bidi/format characters (U+202A-202E, U+2066-2069,
// U+200E/200F, U+061C, U+2060-2064, ZWSP/SHY/CGJ/MVS, U+FEFF) WHOLE and
// collapses control/whitespace runs, which is exactly what must never reach a
// combo row (a name with an RLO could visually reorder the list) or a derived
// name (a bidi mark between two model tokens would survive into user data).
// The SECOND argument is empty on purpose: no key is involved here, and the
// mask pass is skipped by construction for an empty key (so no occurrence of a
// configured key can ever be masked out of a profile name).
std::string SanitizeOpenAiProfileDisplayText(std::string_view text) {
    return SanitizeOpenAiErrorDetail(text, std::string_view{});
}

// The profile picker's label plan (design item 9.2). One UTF-8 label per
// entry, in LIBRARY order — the combo index IS the library index, and that
// identity is what makes CBN_SELCHANGE, [저장] and [삭제] address the same
// entry. The dialog then selects an index itself (see RefillOpenAiProfileCombo:
// an index at or past the end leaves the picker unselected, which is both the
// "opened on the active block" and the "I just deleted the selected entry"
// state).
//   * `name_template` is the localization of OpenAiProfileNameTemplate (UTF-8);
//     the dialog passes the current UI locale, the suite passes a literal.
//   * `fallback_label` is the localization of OpenAiProfileLabel, used ONLY for
//     an entry that carries neither a name nor a derivable one (a hand-edited
//     or down-migrated library); a closed combo must never show a blank row.
// A stored name is user data and is shown SANITIZED, never re-derived: the name
// is fixed at save time (design item 7), so a later locale change must not
// relabel the user's library.
std::vector<std::string> PlanOpenAiProfileComboLabels(
    const std::vector<OpenAiProfile>& profiles, std::string_view name_template,
    std::string_view fallback_label) {
    std::vector<std::string> labels;
    labels.reserve(profiles.size());
    for (const OpenAiProfile& profile : profiles) {
        std::string label = SanitizeOpenAiProfileDisplayText(profile.name);
        if (label.empty()) {
            // Nameless entry: derive the name the save path would have derived,
            // from the SANITIZED endpoint fields (bidi-strip before derivation,
            // design item 7 / R2-M).
            const std::string host =
                SanitizeOpenAiProfileDisplayText(OpenAiHostAbbrev(profile.cfg.base_url));
            const std::string model = SanitizeOpenAiProfileDisplayText(profile.cfg.model);
            label = SanitizeOpenAiProfileDisplayText(
                MakeOpenAiProfileName(host, model, name_template));
        }
        if (label.empty()) {
            label.assign(fallback_label);
        }
        labels.push_back(std::move(label));
    }
    return labels;
}

// 261122_0001 B-U6fix: the opened-list width plan's bounds. The margin keeps
// the longest name off the list's right edge; the caps keep a 96-byte
// pathological name (480 px at 9 pt) from producing a list wider than the
// screen — 3x the closed box or 640 px, whichever is smaller (at the shipped
// 357-px closed box the 640-px cap wins, which is what fits the 96-byte cap
// with room to spare).
inline constexpr int kProfileDroppedWidthMarginPx = 8;
inline constexpr int kProfileDroppedWidthMaxPx = 640;
inline constexpr int kProfileDroppedWidthCapFactor = 3;

// 261122_0001 B-U6fix (design items 2 + 4b): the OPENED-list width plan for the
// profile picker. A closed CBS_DROPDOWNLIST truncates its CLOSED box by OS
// design (the contract note lives at the combo's template entry in
// BuildOpenAiTemplate), so the full name must be readable the moment the list
// opens: CB_SETDROPPEDWIDTH sets the list's minimum width in pixels, and this
// planner decides the value. Same contract the model combo relies on.
//   * `labels` — the combo's display strings (UTF-8, library order): exactly
//     what RefillOpenAiProfileCombo just added.
//   * `combo_width_px` — the closed box width. It is the FLOOR (the opened list
//     may never be narrower than the box it drops from; the control ignores a
//     smaller value anyway) and one of the two caps.
//   * `measure_utf16` — the font measurer. The dialog passes the combo's own
//     font through GetTextExtentPoint32W; the suite passes a deterministic
//     function. Keeping the measurer as a parameter is what makes the PLANNING
//     pure: no window, no DC, no GDI in here.
// The plan: longest entry + kProfileDroppedWidthMarginPx, capped at
// min(3 x closed width, kProfileDroppedWidthMaxPx) so a 96-byte pathological
// name cannot produce a list wider than the screen. An EMPTY library keeps the
// OS default (the closed width). A measure failure (a non-positive extent)
// falls back to the floor rather than guessing.
int PlanOpenAiProfileDroppedWidth(
    const std::vector<std::string>& labels, int combo_width_px,
    const std::function<int(std::wstring_view)>& measure_utf16) {
    const int floor_px = (std::max)(combo_width_px, 0);
    if (labels.empty() || !measure_utf16) {
        return floor_px; // empty library: leave the OS default list width alone
    }
    int widest_px = 0;
    for (const std::string& label : labels) {
        if (label.empty()) continue;
        const int extent_px = measure_utf16(ToUtf16(label));
        if (extent_px > widest_px) widest_px = extent_px;
    }
    if (widest_px <= 0) {
        return floor_px; // nothing measurable: never shrink below the closed box
    }
    const long long cap_px = (std::min)(
        static_cast<long long>(floor_px) * kProfileDroppedWidthCapFactor,
        static_cast<long long>(kProfileDroppedWidthMaxPx));
    const long long wanted_px =
        static_cast<long long>(widest_px) + kProfileDroppedWidthMarginPx;
    const long long bounded_px = (std::min)(
        wanted_px, (std::max)(cap_px, static_cast<long long>(floor_px)));
    return static_cast<int>((std::max)(bounded_px, static_cast<long long>(floor_px)));
}

// The [저장] planner (design item 9.4 + design-pick item 3). `candidate` is the
// form already resolved by the caller: the on-screen base_url / model /
// reasoning effort / consent, and a FINAL key pair (the masked-placeholder and
// digest-before-protect work happens in ResolveOpenAiProfileKeyPair, because it
// needs DPAPI and must scrub the cleartext edit buffer).
//   * identity match  -> that entry's cfg is overwritten WHOLESALE (every field,
//                        including the pair and the consent flag) and its NAME
//                        is kept — the name is user data fixed at creation, and
//                        an endpoint edit must not silently rename a profile;
//   * no identity     -> append one entry whose name is derived from the
//     and there is        SANITIZED endpoint (host abbreviation -> template ->
//     room in the         de-duplication), so two saves of the same endpoint/
//     library             model family never present two identical rows;
//   * no identity     -> REFUSED: returns false, `out_library` is the caller's
//     and the library     library UNCHANGED (byte-identical, the cap rule of
//     is at the cap       design item 3 / kMaxOpenAiProfiles).
// Out-parameter form (no plan struct) for the same cross-TU reason as
// PlanOpenAiReasoningReseed above. `out_index` is the saved entry's index in
// `out_library` and is meaningful only when the call returns true.
// 261128_0001 (T14 openai-ui-router): the temperature control's pure form
// model + the profile/config bridges. Auto (server default) is send=false
// (the request omits "temperature" entirely); Custom is send=true with the
// value clamped into [0,2] by ClampOpenAiClientTemperature on every apply —
// the same choke BuildChatBody uses on the emit side, so a dialog-written
// value serializes exactly like a verb-written one. Headless-testable: the
// dialog proc only reads/writes controls around these helpers.
OpenAiTemperatureForm TemperatureFormFromProfile(const OpenAiProfile& profile) {
    OpenAiTemperatureForm form;
    form.send = profile.send_temperature;
    form.value = ClampOpenAiClientTemperature(profile.temperature);
    return form;
}

void ApplyTemperatureFormToProfile(OpenAiProfile& profile,
                                   const OpenAiTemperatureForm& form) {
    profile.send_temperature = form.send;
    profile.temperature = ClampOpenAiClientTemperature(form.value);
}

OpenAiTemperatureForm TemperatureFormFromConfig(const OpenAiConfig& cfg) {
    OpenAiTemperatureForm form;
    form.send = cfg.send_temperature;
    form.value = ClampOpenAiClientTemperature(cfg.temperature);
    return form;
}

void ApplyTemperatureFormToConfig(OpenAiConfig& cfg,
                                  const OpenAiTemperatureForm& form) {
    cfg.send_temperature = form.send;
    cfg.temperature = ClampOpenAiClientTemperature(form.value);
}

// Parses the value edit: empty / unparseable / non-finite falls back to the
// 0.2 default (the T13 load-choke posture), otherwise clamps into [0,2].
float ParseOpenAiTemperatureField(std::wstring_view text) {
    const std::wstring buf(text);
    wchar_t* end = nullptr;
    const double parsed = std::wcstod(buf.c_str(), &end);
    if (end == buf.c_str() || !std::isfinite(parsed)) return 0.2f;
    return ClampOpenAiClientTemperature(static_cast<float>(parsed));
}

std::wstring FormatOpenAiTemperatureField(float value) {
    std::wostringstream os;
    os << ClampOpenAiClientTemperature(value);
    return os.str();
}

// ---- 261203_0001 SP-3b: the per-profile system-prompt form bridges --------
// The exact shape of the temperature bridges above (header contract): pure,
// side-effect-free profile <-> form conversions the dialog proc calls and the
// suite drives directly. The form IS an SP-1 SystemPromptScopeState — the four
// explicit modes (Inherit/Custom/Empty/Builtin) and the payload ride it
// unchanged — normalized through SP-3a's NormalizeSystemPromptUiState so both
// UI surfaces fold identically (Custom+"" -> Empty, payload dropped for every
// non-Custom mode).
SystemPromptScopeState SystemPromptFormFromProfile(const OpenAiProfile& profile) {
    return NormalizeSystemPromptUiState(profile.prompt);
}

void ApplySystemPromptFormToProfile(OpenAiProfile& profile,
                                    const SystemPromptScopeState& form) {
    profile.prompt = NormalizeSystemPromptUiState(form);
}

// The WM_INITDIALOG seed rule (header contract): the form always describes the
// entry [저장] will write, so seeding it from the identity match of the
// on-screen block against the working library is the only rule that cannot
// destroy a stored pair — an untouched form re-saves the entry's own state,
// and a fresh endpoint (no match) seeds Inherit, which is exactly what a new
// entry should carry. A seeded RESOLVED chain value (the request-shape fields
// main.cpp's ApplyOpenAiSystemPromptBridge derives) is deliberately NOT used:
// pinning a resolved value into the entry would convert Inherit into an
// explicit copy and break the profile -> global -> common precedence.
SystemPromptScopeState SystemPromptFormForActiveBlock(
    const std::vector<OpenAiProfile>& library, const OpenAiConfig& active) {
    const std::size_t index = PlanOpenAiProfileUpsert(library, active);
    if (index < library.size()) {
        return SystemPromptFormFromProfile(library[index]);
    }
    return SystemPromptScopeState{};
}

// SP-3b: the editor's shared create core (modal entry + headless seam). Defined
// after the settings entry function so its modal-create literal cannot hijack
// the B-U4 fold pin's first-occurrence search; declared here so the dialog
// proc can call it.
HWND CreateOpenAiProfilePromptEditorImpl(HWND parent, const std::wstring& title,
                                         const SystemPromptScopeState& seed,
                                         SystemPromptScopeState* out_state,
                                         bool* out_applied, bool modeless,
                                         const OpenAiProfilePromptContext& context);

bool PlanOpenAiProfileSave(const std::vector<OpenAiProfile>& library,
                           const OpenAiConfig& candidate, std::string_view name_template,
                           std::vector<OpenAiProfile>& out_library,
                           std::size_t& out_index) {
    out_library = library;
    out_index = PlanOpenAiProfileUpsert(library, candidate);
    if (out_index < library.size()) {
        out_library[out_index].cfg = candidate; // upsert: cfg wholesale, name kept
        return true;
    }
    if (library.size() >= kMaxOpenAiProfiles) {
        return false; // append refused: the cap; nothing was modified
    }
    // Append: host abbreviation first, then the sanitize (the 24-byte abbrev is
    // already bounded, so the display bound can never truncate a host), then the
    // model, then the localized template, then uniqueness inside the library.
    const std::string host =
        SanitizeOpenAiProfileDisplayText(OpenAiHostAbbrev(candidate.base_url));
    const std::string model = SanitizeOpenAiProfileDisplayText(candidate.model);
    OpenAiProfile added;
    added.name = MakeUniqueOpenAiProfileName(
        library, MakeOpenAiProfileName(host, model, name_template));
    added.cfg = candidate;
    out_library.push_back(std::move(added));
    out_index = out_library.size() - 1;
    return true;
}

// 261122_0001 fix-A2 (R1-01): identity-scoped REMOVAL for the REQ-051 [설정
// 삭제] control (declaration + identity rule in openai_settings_window.hpp).
// Why it exists: the delete branch's own fresh load runs config.cpp's
// absent-key migration synthesis, so on a pre-B2 config its library is a
// verbatim mirror of the very block being cleared — clear-then-save would
// persist the retired DPAPI pair and one profile-pick would re-adopt it
// (authenticated fetch included). Both persist sites (the dialog's
// read-modify-write and main.cpp's kDeleted reconcile) therefore prune the
// credential before saving, while every unrelated profile stays.
// DIGEST FIRST is the point: the digest is stable across re-protects, the blob
// is not. The keyless fallback mirrors the synthesizer field for field
// (base_url/model), restricted to keyless entries so a keyed profile for the
// same endpoint survives a delete of a keyless block.
std::size_t EraseOpenAiProfileMatchingKey(std::vector<OpenAiProfile>& profiles,
                                          const OpenAiConfig& deleted) {
    const bool keyless = deleted.api_key_dpapi.empty() && deleted.api_key_sha256.empty();
    if (keyless && deleted.base_url.empty() && deleted.model.empty()) {
        return 0; // no identity at all: never a blanket wipe
    }
    const std::size_t before = profiles.size();
    profiles.erase(
        std::remove_if(profiles.begin(), profiles.end(),
                       [&](const OpenAiProfile& profile) {
                           if (!keyless) {
                               return (!deleted.api_key_sha256.empty() &&
                                       profile.cfg.api_key_sha256 ==
                                           deleted.api_key_sha256) ||
                                      (!deleted.api_key_dpapi.empty() &&
                                       profile.cfg.api_key_dpapi == deleted.api_key_dpapi);
                           }
                           return profile.cfg.api_key_dpapi.empty() &&
                                  profile.cfg.api_key_sha256.empty() &&
                                  EqualsIgnoreCaseAscii<char>(profile.cfg.base_url,
                                                              deleted.base_url) &&
                                  profile.cfg.model == deleted.model;
                       }),
        profiles.end());
    return before - profiles.size();
}

// The cap notice's `{n}` substitution (design item 9.4). The StringId carries
// one token; the cap lives in code (kMaxOpenAiProfiles), so the number can
// never drift from the reader's own bound. Every occurrence is replaced (a
// locale may repeat it); an absent token returns the message unchanged.
std::wstring FormatOpenAiProfileLimitNotice(std::wstring_view message, std::size_t limit) {
    constexpr std::wstring_view kToken = L"{n}";
    const std::wstring value = std::to_wstring(limit);
    std::wstring out;
    out.reserve(message.size() + value.size());
    std::size_t pos = 0;
    for (;;) {
        const std::size_t hit = message.find(kToken, pos);
        if (hit == std::wstring_view::npos) {
            out.append(message.substr(pos));
            return out;
        }
        out.append(message.substr(pos, hit - pos));
        out.append(value);
        pos = hit + kToken.size();
    }
}

// V10F BUG-05 (261122_0002 P1-U3): origin-scoped cleartext-HTTP consent, the
// pure half of the shared ResolveHttpConsent gate (declaration: the header).
// OpenAiHttpConsentScope parses the EXACT origin a consent is scoped to; the
// empty string means "no http scope" and, because it can never equal a real
// origin's scope, keeps every gate decision on the re-ask side.
std::string OpenAiHttpConsentScope(std::string_view base_url) {
    // ASCII-lowercase a COPY: the scheme test and the host compare are both
    // case-insensitive, and the caller's buffer must not be touched.
    std::string lowered(base_url);
    std::transform(lowered.begin(), lowered.end(), lowered.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    constexpr std::string_view kHttpPrefix = "http://";
    if (lowered.compare(0, kHttpPrefix.size(), kHttpPrefix) != 0) return {};
    std::string_view authority(lowered);
    authority.remove_prefix(kHttpPrefix.size());
    const std::size_t end = authority.find_first_of("/?#");
    if (end != std::string_view::npos) authority = authority.substr(0, end);
    // Drop any userinfo ("user:pass@"): an origin never includes it.
    const std::size_t at = authority.rfind('@');
    if (at != std::string_view::npos) authority = authority.substr(at + 1);
    std::string host;
    std::string port = "80";
    if (!authority.empty() && authority.front() == '[') {
        const std::size_t close = authority.find(']');
        if (close == std::string_view::npos) return {};
        host.assign(authority.substr(0, close + 1));
        const std::string_view tail = authority.substr(close + 1);
        if (!tail.empty()) {
            if (tail.front() != ':') return {};
            port.assign(tail.substr(1));
        }
    } else {
        const std::size_t colon = authority.rfind(':');
        if (colon == std::string_view::npos) {
            host.assign(authority);
        } else {
            host.assign(authority.substr(0, colon));
            port.assign(authority.substr(colon + 1));
        }
    }
    if (host.empty()) return {};
    const bool port_is_digits =
        !port.empty() && std::all_of(port.begin(), port.end(), [](unsigned char c) {
            return std::isdigit(c) != 0;
        });
    if (!port_is_digits) return {};
    return host + ":" + port;
}

// V10F BUG-05: the pure consent-carry decision — see the header declaration
// for the rule. https/invalid URLs never carry http consent, so the scope
// comparison (which yields "" for them) can only match a recorded "" scope,
// and a recorded scope is never "" while a real YES is on record (the gate
// stores the parsed scope on every grant).
bool OpenAiHttpConsentCarries(std::string_view base_url, bool current_consent,
                              std::string_view consent_origin) {
    if (!current_consent || consent_origin.empty()) return false;
    return OpenAiHttpConsentScope(base_url) == consent_origin;
}

// The [저장] key-handling matrix (design item 9.4). `key_edit` is the API-key
// edit's UTF-8 text and is SCRUBBED IN PLACE on every path that touched a
// cleartext (the REQ-050/OF-01 contract: ProtectOpenAiApiKey scrubs the caller's
// buffer itself, and the explicit SecureZeroMemory covers the failure arm).
// `existing` is the pair the dialog carries in *st->cfg — the verified active
// pair at open, or the selected profile's verified pair.
//   * masked placeholder -> KEEP `existing`'s pair verbatim (the placeholder is
//                           display text, never a key);
//   * a typed key        -> digest BEFORE protect (hashing after protect would
//                           store SHA-256 of the scrubbed zero buffer and the
//                           pair would be refused forever, REQ-050 b6f98da),
//                           then DPAPI-protect in place;
//   * empty edit         -> an EMPTY pair (the user cleared the key; adopting
//                           the previous profile's pair here would silently
//                           resurrect a key the form no longer shows);
//   * protect failure    -> false with BOTH halves cleared, so a half-pair can
//                           never reach the refuse-forever state.
// No plaintext survives: the edit buffer is zeroed and the only key material in
// `out` is the opaque DPAPI blob + its digest.
bool ResolveOpenAiProfileKeyPair(std::string& key_edit, const OpenAiConfig& existing,
                                 OpenAiConfig& out) {
    if (IsMaskedPlaceholder(key_edit, RenderedOpenAiKeyPlaceholder(existing))) {
        out.api_key_dpapi = existing.api_key_dpapi;
        out.api_key_sha256 = existing.api_key_sha256;
        return true;
    }
    if (key_edit.empty()) {
        out.api_key_dpapi.clear();
        out.api_key_sha256.clear();
        return true;
    }
    OpenAiSha256Hex(key_edit, out.api_key_sha256);
    const bool protected_ok = ProtectOpenAiApiKey(key_edit, out.api_key_dpapi);
    SecureZeroMemory(key_edit.data(), key_edit.size());
    if (!protected_ok) {
        out.api_key_dpapi.clear();
        out.api_key_sha256.clear();
        return false;
    }
    return true;
}

namespace {

// Control IDs.
enum : WORD {
    IDC_STATIC_BASE = 100,
    IDC_BASE_URL,
    IDC_STATIC_KEY,
    IDC_API_KEY,
    IDC_STATIC_MODEL,
    IDC_MODEL_COMBO,
    IDC_FETCH_BTN,
    IDC_MASKED_LABEL,
    IDC_DELETE_BTN,   // REQ-051 D: [설정 삭제] push button (bottom-left row)
    // 261116_0003 P9c-1b: the "이 모델이 지원하는 언어" declaration checklist —
    // a section label, ONE multi-select LISTBOX, and the fail-open hint line.
    IDC_DECLARE_TITLE,
    IDC_DECLARE_LIST,
    IDC_DECLARE_HINT,
    // 261121_0001 U-H (contracts C2/C4): the reasoning-effort row — a label
    // and ONE closed pick list of the efforts the selected model supports
    // (server-advertised when available, the standard list otherwise).
    IDC_REASONING_LABEL,
    IDC_REASONING_COMBO,
    // 261122_0001 B-U3 (design-pick.md item 5): the profile row — a closed
    // profile picker plus the [저장]/[삭제] upsert/delete buttons that act on
    // the library copy (BEHAVIOR lands in U4; this unit owns ids + template
    // geometry only). Appended AFTER the existing ids: the REQ-048 byte pin
    // and every existing numeric id stay untouched.
    IDC_PROFILE_LABEL,
    IDC_PROFILE_COMBO,     // CBS_DROPDOWNLIST (a profile is picked, not typed)
    IDC_PROFILE_SAVE_BTN,
    IDC_PROFILE_DEL_BTN,
    // 261128_0001 (T14 openai-ui-router): the OpenAI temperature row — a
    // label, the Auto/Custom mode combo, the value edit (Custom only), and
    // the reasoning-model warning line. Appended AFTER the existing ids so
    // every pinned numeric id (REQ-048 byte pin) stays untouched.
    IDC_TEMP_LABEL,
    IDC_TEMP_MODE,
    IDC_TEMP_VALUE,
    IDC_TEMP_WARN,
    // 261203_0001 SP-3b: the per-profile system-prompt strip — a push button
    // that opens the prompt editor and a static showing the staged mode. The
    // controls are created AT RUNTIME (the REQ-048 template pin freezes the
    // 24-item template and its geometry), so their ids live past the pinned
    // 100..121 template range on purpose (the header constants).
    IDC_SP_PROMPT_BTN = kOpenAiPromptStripBtnId,
    IDC_SP_PROMPT_MODE = kOpenAiPromptStripModeId,
};

// 261121_0001 U-H (contract C4): the by-value payload of the model fetch — the
// ids the endpoint lists PLUS, per model, the reasoning efforts it advertises.
// ONE GET produces both (OpenAiCompatibleClient::FetchModelsAndCapabilities),
// so filling the reasoning combo costs no extra round trip. Declared before
// OpenAiDialogState/OpenAiFetchResult, which both carry it; every member is a
// plain value so the R1-9 "no pointer crosses PostMessageW" transport rule
// still holds unchanged.
struct OpenAiModelCatalog {
    std::vector<std::string> models;                  // empty == fetch failed / none
    std::vector<OpenAiModelCapability> capabilities;   // subset the server described
};

// V10F-R2 (fix-list round 2, F-30): the fetch generation is SESSION-GLOBAL,
// not per dialog instance. The F-18 teardown bump retires the destroyed
// session's counter, but a per-instance counter died with its instance: a
// fresh dialog restarted at 0, so a detached completion that survived every
// drain sweep carried a generation the new session's first fetch could bump
// to again — and the completion filter would accept it as current. One
// process-wide atomic (the modal dialog allows exactly one live instance, so
// the within-session single-flight semantics are unchanged) makes the
// teardown bump visible to the NEXT session for good: its completions fail
// the generation filter no matter when their wake-up lands. GUI thread only,
// exactly like the per-instance field it replaces; the worker reads a BY
// VALUE copy taken at spawn.
std::atomic<unsigned long long>& OpenAiFetchGenerationGlobal() {
    static std::atomic<unsigned long long> g{0};
    return g;
}

struct OpenAiDialogState {
    OpenAiConfig* cfg;   // in/out; key DPAPI-protected on save
    HWND hwnd = nullptr;
    bool saved = false;
    bool deleted = false; // REQ-051 D: [삭제] persisted the cleared block itself
    // 261116_0003 P9c-1c: true once IDOK folded the declaration checklist.
    // The fold result rides out through the declaration-aware entry
    // (OpenAiDeclaredLanguagesFold) so the OWNING config applies it; false on
    // Cancel and on the [삭제] button, where no selection was read and the
    // caller must not adopt anything. GUI thread only.
    bool declaration_edited = false;
    // REQ-052 (async fetch): single-flight generation — every spawn
    // increments it; a completion carrying an older generation is stale (a
    // newer fetch superseded it) and is dropped. GUI thread only.
    // V10F-R2 (F-30): a REFERENCE to the session-global counter (see
    // OpenAiFetchGenerationGlobal) bound at construction — the per-instance
    // field it replaced died with its instance, which made the F-18 teardown
    // bump inert against a later dialog session.
    std::atomic<unsigned long long>& fetch_generation = OpenAiFetchGenerationGlobal();
    // REQ-052 (async fetch): spawn origin. The call site sets it
    // immediately before spawning (both call sites are GUI-thread) and the
    // spawn copies it into the worker args: a manual completion may show
    // the failure notice, an auto completion stays silent. GUI thread only.
    bool fetch_manual = false;
    // 260922_0001 A6 (UI audit rank 6, disable-only feedback): the fetch
    // button's disabled mirror of the single-flight bid above. Set true by
    // the successful spawn in DoFetchModels (manual button AND debounced
    // auto-fetch), cleared by the completion handler on EVERY exit path
    // (current, stale-generation, empty result) so a superseded fetch can
    // never leave the button stuck gray. No i18n string accompanies it
    // (§5 A6 scope: the graying alone is the feedback). GUI thread only.
    bool fetch_button_busy = false;
    // REQ-052 (async fetch): liveness shared with every detached worker
    // (one shared_ptr copy each). WM_DESTROY flips it to false so a worker
    // finishing after the dialog is gone drops its own result value (R1-9: it
    // is never a heap object) instead of posting to a destroyed hwnd.
    std::shared_ptr<std::atomic<bool>> fetch_alive =
        std::make_shared<std::atomic<bool>>(true);
    // 261116_0003 P9c-1b: the declaration checklist's in/out. `declared_in`
    // captures the canonical set at WM_INITDIALOG (empty = not declared =
    // nothing pre-selected, the documented fail-open); `declared_out`
    // receives the folded selection at IDOK and rides out through the
    // declaration-aware entry (261116_0003 P9c-1c), where the OWNING config
    // applies it. `declare_rows` is the listbox order — the UNFILTERED
    // OpenAI-capable registry codes — that the selection folds through. GUI
    // thread only.
    std::vector<std::string> declared_in;
    std::vector<std::string> declared_out;
    std::vector<std::string> declare_rows;
    // 261121_0001 U-H (contract C4): what the LAST completed fetch learned
    // about the models — the ids plus, per model, the reasoning efforts the
    // server advertised. Stays empty until a fetch succeeds (and stays empty
    // forever on the endpoints that advertise nothing, the common case), which
    // is exactly when PlanReasoningEffortItems falls back to the standard list.
    // GUI thread only: the worker hands it over by value in OpenAiFetchResult.
    OpenAiModelCatalog catalog;
    // 261121_0001 U-H (contract C2): the combo's item VALUES as last rendered
    // (index 0 = the server-default item = ""). The combo shows localized
    // labels, not values, so this is the only lossless index -> value map when
    // IDOK reads the selection back. GUI thread only.
    std::vector<std::string> reasoning_items;
    // The reasoning value the dialog opened with (cfg->reasoning_effort).
    // Only a fallback for the very first population: once the combo holds
    // items, the combo itself is the single source of truth, so a repopulation
    // can neither lose nor invent a selection.
    std::string reasoning_effort;
    // 261121_0001 fix round 1 (F-4): true while `reasoning_effort` came from the
    // saved config and NO list has been able to show it yet. The first
    // population always runs against the fallback list (no fetch has completed),
    // which cannot carry a server-extension value such as OpenRouter's "xhigh";
    // this flag keeps that value alive until a catalog that advertises it
    // arrives, and keeps it for the OK path even if none ever does. Cleared when
    // a list shows the value and whenever the user makes an explicit pick. GUI
    // thread only.
    bool reasoning_effort_pending = false;
    // 261122_0001 B-U4 (design-pick item 9.1): the profile library's WORKING
    // COPY — the dialog's only mutable view of the library. Seeded from the
    // caller's fold on entry, mutated by [저장] (upsert) and [삭제] (erase), and
    // handed back through OpenAiProfilesFold on the IDOK path. The dialog never
    // writes it to disk (single-writer: the caller persists), and the active
    // `openai` block stays the on-screen fields (REQ-051 semantics). GUI thread
    // only.
    std::vector<OpenAiProfile> profiles;
    // True once [저장] or [삭제] changed that working copy. The dialog return
    // path reads it to decide whether the fold carries the library out — false
    // on Cancel and on the REQ-051 [설정 삭제] path, where the staged profile
    // edits are discarded and the caller keeps its stored library. GUI thread
    // only.
    bool profiles_edited = false;
    // V10F BUG-05 (261122_0002 P1-U3): the EXACT http origin (the
    // OpenAiHttpConsentScope form: "host:port" lowercase, port default-filled)
    // the consent on record was granted for. Seeded from the persisted config
    // (the F-17 channel below) at WM_INITDIALOG, re-scoped by the shared
    // ResolveHttpConsent gate on every YES, and re-derived on every profile
    // adoption. http consent is
    // origin-scoped: an edit pointing at another http origin — or at https,
    // which never carries http consent — must re-ask instead of inheriting a
    // YES given for a different endpoint. GUI thread only.
    std::string http_consent_origin;
    // V10F-R1 F-17: the caller's in/out consent-origin channel (the fifth
    // ShowOpenAiSettingsDialogEx parameter the state was constructed with; null
    // for the deprecated entries). IN value seeds http_consent_origin at
    // WM_INITDIALOG; IDOK writes the re-scoped value back; [설정 삭제] clears
    // it. GUI thread only.
    std::string* consent_origin_channel = nullptr;
    // 261203_0001 SP-3b: the staged per-profile system-prompt form — the SP-1
    // pair [저장] writes into the upserted entry (header contract). Seeded at
    // WM_INITDIALOG from the identity-matched entry, reseeded on a profile
    // pick, edited through the prompt editor, read back on [저장]. GUI thread
    // only.
    SystemPromptScopeState prompt_form;
    OpenAiProfilePromptContext prompt_context;
    // 261203_0001 SP-3b: true for the headless test instance only — the prompt
    // button then opens the editor MODELESS (hidden) instead of entering the
    // nested modal loop, which would block a headless test runner forever.
    bool test_modeless = false;
};

std::wstring GetCtrlText(HWND dlg, int id) {
    HWND c = ::GetDlgItem(dlg, id);
    if (!c) return {};
    int len = ::GetWindowTextLengthW(c);
    std::wstring s(static_cast<size_t>(len) + 1, L'\0');
    ::GetWindowTextW(c, s.data(), len + 1);
    s.resize(static_cast<size_t>(len));
    return s;
}

void SetCtrlText(HWND dlg, int id, std::wstring_view text) {
    if (HWND c = ::GetDlgItem(dlg, id)) {
        ::SetWindowTextW(c, std::wstring(text).c_str());
    }
}

// 261128_0001 (T14): the temperature row's control state. `form.send`
// selects the mode combo item (0 = Auto / 1 = Custom), seeds the value edit,
// enables it only on Custom, and shows the reasoning-model warning only on
// Custom. Used at WM_INITDIALOG, on every mode change, and by the
// profile-activation refill — one writer, three readers.
void SyncTemperatureControls(HWND dlg, const OpenAiTemperatureForm& form) {
    if (HWND mode = ::GetDlgItem(dlg, IDC_TEMP_MODE)) {
        ::SendMessageW(mode, CB_SETCURSEL, form.send ? 1 : 0, 0);
    }
    SetCtrlText(dlg, IDC_TEMP_VALUE, FormatOpenAiTemperatureField(form.value));
    if (HWND value = ::GetDlgItem(dlg, IDC_TEMP_VALUE)) {
        ::EnableWindow(value, form.send ? TRUE : FALSE);
    }
    if (HWND warn = ::GetDlgItem(dlg, IDC_TEMP_WARN)) {
        SetCtrlText(dlg, IDC_TEMP_WARN,
                    I18n::Get(StringId::OpenAiTemperatureReasoningWarning));
        ::ShowWindow(warn, form.send ? SW_SHOW : SW_HIDE);
    }
}

// Reads the row back: the combo selection IS the mode (a closed list can
// never hold a stale text); the edit text is parsed + clamped.
OpenAiTemperatureForm ReadTemperatureForm(HWND dlg) {
    OpenAiTemperatureForm form;
    if (HWND mode = ::GetDlgItem(dlg, IDC_TEMP_MODE)) {
        form.send = ::SendMessageW(mode, CB_GETCURSEL, 0, 0) == 1;
    }
    form.value = ParseOpenAiTemperatureField(GetCtrlText(dlg, IDC_TEMP_VALUE));
    return form;
}

// REQ-050 (auto-fetch): debounce timer for the model-list auto-fetch. The
// timer id lives in the Win32 timer namespace (no clash with the control IDs
// 100..121 above). Re-arming an existing id via SetTimer is a silent
// kill+restart, which is exactly the debounce semantics the EN_CHANGE
// handler wants.
constexpr UINT_PTR kFetchTimerId = 101;
constexpr UINT kFetchDebounceMs = 800;

// REQ-052 (async fetch): worker->dialog completion message. R1-9 (v0.10.4
// sweep, CWE-822 fix): the message is a PURE (0, 0) WAKE-UP and carries NO
// payload. This dialog is a top-level system-class #32770 owned by a
// medium-IL asInvoker process, and the id is a compile-time WM_APP constant,
// so ANY same-session same-IL process can post it with an arbitrary LPARAM.
// Transporting a heap pointer in lParam therefore handed a peer an
// arbitrary-free primitive (deref + delete of attacker memory). The result
// now travels BY VALUE through the mutex-guarded deque below, exactly the
// SEC-B5 / SEC-ADJ house pattern (src/main.cpp kMsgApplyLanguageSync,
// src/ui/tooltip.cpp's three marshal seams): producer enqueues then posts;
// the handler ignores wParam/lParam and drains; teardown drains. WM_APP band
// — this dialog owns its ids (the GGUF add dialog uses WM_APP+0x10/+0x11).
constexpr UINT kOpenAiMsgFetchDone = WM_APP + 0x20;

// REQ-052 (async fetch): the fetch result, delivered BY VALUE (R1-9). The
// worker builds it on its own stack, pushes a copy into the queue and forgets
// it; the GUI handler drains the queue and applies the generation filter to
// the drained VALUE (`generation` is the single-flight key: a completion older
// than the dialog's current fetch generation is stale — a newer fetch
// superseded it — and must be dropped, not refilled). No pointer ever crosses
// PostMessageW, so an externally posted message cannot name any memory.
struct OpenAiFetchResult {
    unsigned long long generation;
    bool manual; // button-originated spawn (may show the failure notice)
    // 261121_0001 U-H (contract C4): the ids AND the per-model reasoning
    // capabilities the same GET returned, so the completion handler can fill
    // the reasoning combo without touching the network.
    OpenAiModelCatalog catalog;
};

// R1-9: the lifetime-safe holder for the in-flight results. The queue is
// file-static (tooltip.cpp's solution), NOT a dialog-state member: a detached
// worker may finish after the dialog is gone and must still have a valid
// object to enqueue into. Scope note copied from the tooltip contract: this
// dialog is modal on the GUI thread, so one instance is live at a time; the
// WM_INITDIALOG drain discards anything a post-teardown worker left behind,
// so no entry is ever applied to a later instance (the session-global
// generation keeps a destroyed session's completions stale forever, and the
// drain is the deterministic guarantee). Sole consumers: the GUI-thread
// completion drain and the teardown sweeps
// (WM_INITDIALOG / WM_DESTROY / dialog-return).
std::mutex g_openai_fetch_mu;
std::deque<OpenAiFetchResult> g_openai_fetch_queue;

// R1-9: discard every result still queued, REMOVING without applying (the
// tooltip DrainMarshalQueue semantics). Called on the GUI thread only: at
// WM_INITDIALOG (never apply a pre-instance entry), at WM_DESTROY (a closing
// dialog must not keep a worker's models alive), and right after
// DialogBoxIndirectParamW returns (catches a worker that passed the liveness
// check just before the flag flipped).
size_t DrainOpenAiFetchQueue() {
    std::lock_guard<std::mutex> lk(g_openai_fetch_mu);
    const size_t drained = g_openai_fetch_queue.size();
    g_openai_fetch_queue.clear();
    return drained;
}

// REQ-052 (async fetch): the network boundary of the model-list fetch,
// split out of the old synchronous DoFetchModels(dlg, st) body. Runs ONLY
// on the detached worker thread — the caller hands over the probe composed
// on the GUI thread (by value) — because the GUI thread must never enter
// the synchronous WinHTTP call again: that was the audit P0 freeze (the
// whole dialog went '응답 없음' mid-typing while the bounded 10 s budget ran
// inline).
// 261121_0001 U-H (contract C4): the call is now
// FetchModelsAndCapabilities, so the SAME GET that lists the models also
// reports the reasoning efforts each one advertises. That is the only source
// of truth for "what may I send", and it replaces the id-only ListModels call
// outright: a second request would double the latency and could disagree with
// the first. The capabilities travel back with the ids (OpenAiModelCatalog).
OpenAiModelCatalog FetchOpenAiModelCatalog(const OpenAiConfig& probe) {
    OpenAiModelCatalog catalog;
    OpenAiCompatibleClient::FetchModelsAndCapabilities(
        probe, &catalog.models, &catalog.capabilities);
    return catalog;
}

// REQ-052 (async fetch): the detached worker body. It owns ONLY the probe
// copy it was handed and its own result VALUE — no dialog state, no config —
// so a dialog destroyed mid-fetch can never catch it touching freed memory.
// After the bounded network call it pushes the result into the shared queue
// and posts the pure (0, 0) wake-up; a dialog that already closed is caught by
// the liveness flag (drop the value locally, nothing was queued) or by the
// failed post (the entry stays queued for the next drain — the tooltip
// contract, see g_openai_fetch_queue). Detached at spawn: its whole lifetime
// is the bounded WinHTTP budget, and the generation check (not a join) is what
// keeps a late completion off the combo — joining here would reintroduce the
// very GUI-thread block this fix removes.
void OpenAiFetchWorker(std::shared_ptr<std::atomic<bool>> alive, HWND dlg,
                       unsigned long long generation, bool manual,
                       OpenAiConfig probe) {
    // R1-9: BY VALUE — no heap object, no ownership transfer over the message
    // queue. The dialog-gone check runs AFTER the fetch (the answer is only
    // interesting if someone is still listening) and the value simply dies
    // here when nobody is.
    OpenAiFetchResult result{generation, manual, FetchOpenAiModelCatalog(probe)};
    if (!alive->load(std::memory_order_acquire)) {
        return; // dialog gone: nothing to deliver, nothing leaked
    }
    {
        std::lock_guard<std::mutex> lk(g_openai_fetch_mu);
        g_openai_fetch_queue.push_back(std::move(result));
    }
    // R1-9: pure (0, 0) wake-up — the payload is already in the queue, so an
    // external post of this id can name no memory and drain nothing it did not
    // enqueue. A failed post leaves the entry queued (drain-safe): the next
    // wake-up or a teardown sweep pops it exactly once.
    if (::PostMessageW(dlg, kOpenAiMsgFetchDone, 0, 0) == FALSE) {
        DIAG_F("UI/OpenAiSettings/009: PostMessage kOpenAiMsgFetchDone failed (GLE %lu); "
               "result left queued\n",
               ::GetLastError());
    }
}

// REQ-050 (auto-fetch): a key is "available" for the debounced fetch when
// the edit holds anything (a typed key or the masked placeholder of the
// stored pair) or the stored pair itself survived the WM_INITDIALOG
// integrity check (a mismatch clears both fields, so a non-empty blob here
// is a verified pair).
bool KeyAvailableForFetch(HWND dlg, const OpenAiConfig* cfg) {
    // 261122_0001 fix-C (R1-04, adjacent-scan arm): the presence test used to
    // copy the whole edit into an unscrubbed wstring temporary
    // (`!GetCtrlText(...).empty()`), i.e. a full cleartext key copy per
    // EN_CHANGE keystroke. A length query answers the same question with no key
    // bytes in app memory; a missing control reads 0, exactly like the old
    // empty-string arm.
    if (const HWND key_edit = ::GetDlgItem(dlg, IDC_API_KEY)) {
        if (::GetWindowTextLengthW(key_edit) > 0) return true;
    }
    return !cfg->api_key_dpapi.empty();
}

// REQ-052 (async fetch): the combo refill, extracted UNCHANGED from the old
// synchronous DoFetchModels tail — this is the same post-success logic, now
// executed by the GUI completion handler instead of inline after the
// network call returned on the GUI thread.
// REQ-051 (Symptom C): the refill no longer clobbers the current model —
// it pins the combo's current text (saved model or user-typed) via
// PlanOpenAiComboSelection: exact match -> select it; absent -> append it
// and select the append; empty fetch -> the combo is left completely
// untouched so the injected current-model text stays visible.
void RefillOpenAiModelCombo(HWND dlg, const std::vector<std::string>& models) {
    if (models.empty()) {
        // REQ-051 (Symptom C): fetch failed / empty — do NOT reset the
        // combo (CB_RESETCONTENT would also wipe the edit text on this
        // CBS_DROPDOWN control, hiding the injected current-model text).
        // Leaving the list + text intact keeps the in-use model visible
        // and selectable; the manual-fetch button still surfaces the
        // failure notice, the silent auto path stays silent.
        return;
    }
    HWND combo = ::GetDlgItem(dlg, IDC_MODEL_COMBO);
    if (!combo) return;
    // REQ-051 (Symptom C): capture the current-model text BEFORE the
    // reset — after CB_RESETCONTENT the edit text is gone.
    const std::string target = ToUtf8(GetCtrlText(dlg, IDC_MODEL_COMBO));
    ::SendMessageW(combo, CB_RESETCONTENT, 0, 0);
    std::vector<std::pair<int, std::string>> items;
    items.reserve(models.size());
    for (const auto& m : models) {
        const int idx = static_cast<int>(::SendMessageW(
            combo, CB_ADDSTRING, 0,
            reinterpret_cast<LPARAM>(ToUtf16(m).c_str())));
        if (idx >= 0) items.emplace_back(idx, m);
    }
    // REQ-051 (Symptom C): select the saved/current model when the list
    // holds it; otherwise append the current text and select THAT (the
    // pre-REQ-051 code unconditionally selected index 0, clobbering the
    // saved model). Correctness of the selection beats everything else.
    const OpenAiComboSelection plan = PlanOpenAiComboSelection(items, target);
    if (plan.insert_target) {
        const int idx = static_cast<int>(::SendMessageW(
            combo, CB_ADDSTRING, 0,
            reinterpret_cast<LPARAM>(ToUtf16(target).c_str())));
        if (idx >= 0) ::SendMessageW(combo, CB_SETCURSEL, idx, 0);
    } else if (plan.select_index >= 0) {
        ::SendMessageW(combo, CB_SETCURSEL, plan.select_index, 0);
    }
}

// 261121_0001 U-H: the efforts `model` advertised in the last completed fetch,
// or nullptr when the fetch did not describe it (no fetch yet, a typed/unlisted
// id, or an endpoint that publishes no capability metadata at all — OpenAI and
// Gemini both). nullptr is not an error: the caller then takes the standard
// fallback list.
const std::vector<std::string>* FindAdvertisedReasoningEfforts(
    const OpenAiModelCatalog& catalog, const std::string& model) {
    if (model.empty()) return nullptr;
    for (const OpenAiModelCapability& cap : catalog.capabilities) {
        if (cap.id == model) return &cap.reasoning_efforts;
    }
    return nullptr;
}

// The reasoning combo's current VALUE (contract C2: "" = the server default,
// whose request omits the key). The combo SHOWS localized labels, so the
// selection is mapped back through the item values captured at the last
// population; a missing control — or a selection no population produced — falls
// back to the value the dialog opened with.
std::string ReasoningEffortSelection(HWND dlg, const OpenAiDialogState* st) {
    HWND combo = ::GetDlgItem(dlg, IDC_REASONING_COMBO);
    if (!combo) return st->reasoning_effort;
    const LRESULT sel = ::SendMessageW(combo, CB_GETCURSEL, 0, 0);
    if (sel < 0 || static_cast<std::size_t>(sel) >= st->reasoning_items.size()) {
        return st->reasoning_effort;
    }
    return st->reasoning_items[static_cast<std::size_t>(sel)];
}

// 261121_0001 U-H: (re)build the reasoning combo for the model currently in
// the model combo, keeping the current pick whenever the new list still offers
// it. Called at WM_INITDIALOG and on every model change / fetch completion, so
// the list always belongs to the model the user is looking at.
// V10F BUG-03 (261122_0002 P1-U3): `model_override` lets the CBN_SELCHANGE
// branch name the JUST-SELECTED item directly — on this CBS_DROPDOWN the edit
// text can still hold the PREVIOUS model when the notification runs, and a
// control-text read there populated the reasoning list for the wrong model.
// Every other caller (and the no-selection fallback) leaves it null and reads
// the control text, exactly as before.
void RefreshReasoningCombo(HWND dlg, OpenAiDialogState* st,
                           const std::string* model_override = nullptr) {
    HWND combo = ::GetDlgItem(dlg, IDC_REASONING_COMBO);
    if (!combo) return;
    // Capture what the dialog carries BEFORE the reset. The state value, not a
    // control read: during the pending restoration (F-4) the combo legitimately
    // shows the server-default item while the effective value is still the saved
    // one, and losing that distinction here is exactly the silent preference
    // loss this fix removes.
    const std::string previous = st->reasoning_effort;
    const std::string model =
        model_override ? *model_override : ToUtf8(GetCtrlText(dlg, IDC_MODEL_COMBO));
    const std::vector<std::string>* advertised =
        FindAdvertisedReasoningEfforts(st->catalog, model);
    const std::vector<std::string> no_efforts;
    std::vector<std::string> items =
        PlanReasoningEffortItems(advertised ? *advertised : no_efforts);
    // F-4: the selection/value/pending reconciliation is the pure planner, so
    // the suite pins the exact rules the dialog applies.
    int select = 0;
    std::string effective = previous;
    bool pending = st->reasoning_effort_pending;
    PlanOpenAiReasoningComboPopulate(items, previous, st->reasoning_effort_pending,
                                     select, effective, pending);
    ::SendMessageW(combo, CB_RESETCONTENT, 0, 0);
    for (const std::string& value : items) {
        const std::wstring label = value.empty()
            ? I18n::Get(StringId::OpenAiReasoningServerDefault)
            : ToUtf16(value);
        ::SendMessageW(combo, CB_ADDSTRING, 0,
                       reinterpret_cast<LPARAM>(label.c_str()));
    }
    ::SendMessageW(combo, CB_SETCURSEL, static_cast<WPARAM>(select), 0);
    // A value the selected model does not offer leaves the combo on the
    // server-default item: sending an effort the endpoint rejects is a hard
    // HTTP 400, so the combo converges on what it can actually show. The value
    // itself survives while pending (F-4). Shape-only log (no content, no model
    // id).
    if (select == 0 && !previous.empty()) {
        DIAG_F("UI/OpenAiSettings/011: the combo cannot show the current reasoning "
               "effort; it fell back to the server default%s\n",
               pending ? " (the saved value is kept for the save path)" : "");
    }
    st->reasoning_items = std::move(items);
    st->reasoning_effort = std::move(effective);
    st->reasoning_effort_pending = pending;
}

// 261122_0001 B-U6fix (design item 2): push the opened-list width plan onto the
// live control. Measuring happens with the combo's OWN font (WM_GETFONT — the
// DS_SETFONT dialog font the template installs), so the plan matches what the
// list will actually render; the plan itself is the pure helper above. The
// control ignores CB_SETDROPPEDWIDTH on a style that cannot drop down, so this
// is safe on every path that reaches here. Failure to obtain a DC keeps the OS
// default list width (the closed box) — never a hard error, never a shorter
// list than the box.
void ApplyOpenAiProfileDroppedWidth(HWND combo,
                                    const std::vector<std::string>& labels) {
    RECT rc{};
    if (!::GetClientRect(combo, &rc)) return;
    const int combo_width_px = rc.right - rc.left;
    HDC dc = ::GetDC(combo);
    if (!dc) return;
    HFONT font = reinterpret_cast<HFONT>(::SendMessageW(combo, WM_GETFONT, 0, 0));
    HGDIOBJ old_font = font ? ::SelectObject(dc, font) : nullptr;
    const int width_px = PlanOpenAiProfileDroppedWidth(
        labels, combo_width_px,
        [dc](std::wstring_view text) -> int {
            if (text.empty()) return 0;
            SIZE sz{};
            if (!::GetTextExtentPoint32W(dc, text.data(), static_cast<int>(text.size()),
                                         &sz)) {
                return 0; // measure failure: the plan keeps the closed-box floor
            }
            return static_cast<int>(sz.cx);
        });
    if (old_font) ::SelectObject(dc, old_font);
    ::ReleaseDC(combo, dc);
    ::SendMessageW(combo, CB_SETDROPPEDWIDTH, static_cast<WPARAM>(width_px), 0);
}

// 261122_0001 B-U4 (design item 9.2): (re)populate the profile picker from the
// WORKING library. `select_index >= profiles.size()` leaves the picker
// UNSELECTED — the state the dialog opens in (it always opens on the active
// block, never on a profile) and the state after the selected entry was just
// deleted. The label list and the index rule are the pure plan
// (PlanOpenAiProfileCombo), so the suite pins exactly what the combo shows.
// The picker is a closed CBS_DROPDOWNLIST: a refill can never fabricate a
// typed profile, and CB_SETCURSEL is programmatic (it does NOT raise
// CBN_SELCHANGE), so a refill cannot re-enter ApplyOpenAiProfileSelection.
void RefillOpenAiProfileCombo(HWND dlg, OpenAiDialogState* st, std::size_t select_index) {
    HWND combo = ::GetDlgItem(dlg, IDC_PROFILE_COMBO);
    if (!combo) return;
    const std::vector<std::string> labels = PlanOpenAiProfileComboLabels(
        st->profiles, ToUtf8(I18n::Get(StringId::OpenAiProfileNameTemplate)),
        ToUtf8(I18n::Get(StringId::OpenAiProfileLabel)));
    ::SendMessageW(combo, CB_RESETCONTENT, 0, 0);
    for (const std::string& label : labels) {
        const std::wstring wide = ToUtf16(label);
        ::SendMessageW(combo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(wide.c_str()));
    }
    // An index at or past the end leaves the picker UNSELECTED: that is the
    // "dialog opened on the active block" state and the "the selected profile
    // was just deleted" state, never a fabricated pick.
    if (select_index < st->profiles.size()) {
        ::SendMessageW(combo, CB_SETCURSEL, static_cast<WPARAM>(select_index), 0);
    }
    // 261122_0001 B-U6fix (design item 2): EVERY rebuild re-plans the opened
    // list's width, so a [저장]/[삭제] that changed the longest name is reflected
    // the next time the list drops open. The closed box may truncate a name
    // longer than the realistic derived worst (OS design, see the contract note
    // on the combo's template entry); the opened list always fits.
    ApplyOpenAiProfileDroppedWidth(combo, labels);
}

// 261203_0001 SP-3b: the strip refresh (defined with the SP-3b block below).
void SyncOpenAiPromptStrip(HWND dlg, const SystemPromptScopeState& form,
                           bool notice_fold = false);

// 261122_0001 B-U4 (design item 9.3): a profile pick refills the form from that
// profile's cfg. Order matters and is part of the contract:
//   1. the KEY PAIR is resolved first, because the masked placeholder in the
//      edit is display text and the IDOK/[저장] paths read the actual pair from
//      the dialog's in/out copy (*st->cfg). The pair is adopted ONLY when it
//      passes the REQ-050 integrity check (unprotect + digest re-hash); a pair
//      that fails is NOT adopted and the key edit is cleared, which is the
//      REQ-050 posture — the user re-enters the key once and the save path
//      stores a valid pair. An entry with no pair clears BOTH as well: keeping
//      the previous profile's placeholder visible would silently re-adopt the
//      previous profile's key on the next save.
//   2. base URL / model text. Each SetWindowTextW raises EN_CHANGE, which
//      re-arms the REQ-050 debounce timer through the existing handler, so an
//      https+key profile auto-fetches its model list exactly like a reopened
//      saved dialog (and the completion repopulates the reasoning row).
//   3. http consent, adopted from the profile so the consent gate does not
//      re-ask about an endpoint the user already accepted.
//   4. the reasoning effort is RE-SEEDED through the F-4 pending convention
//      (PlanOpenAiReasoningReseed) and the combo repopulated for the model now
//      on screen.
void ApplyOpenAiProfileSelection(HWND dlg, OpenAiDialogState* st) {
    HWND combo = ::GetDlgItem(dlg, IDC_PROFILE_COMBO);
    if (!combo) return;
    const LRESULT sel = ::SendMessageW(combo, CB_GETCURSEL, 0, 0);
    if (sel < 0 || static_cast<std::size_t>(sel) >= st->profiles.size()) {
        return; // no pick (or a stale index): nothing to refill
    }
    const OpenAiProfile& profile = st->profiles[static_cast<std::size_t>(sel)];

    std::string key;
    const bool pair_adopted = !profile.cfg.api_key_dpapi.empty() &&
                              OpenAiKeyPairIntegrityOk(profile.cfg) &&
                              UnprotectOpenAiApiKey(profile.cfg.api_key_dpapi, key);
    if (pair_adopted) {
        st->cfg->api_key_dpapi = profile.cfg.api_key_dpapi;
        st->cfg->api_key_sha256 = profile.cfg.api_key_sha256;
    } else {
        st->cfg->api_key_dpapi.clear();
        st->cfg->api_key_sha256.clear();
        SetCtrlText(dlg, IDC_API_KEY, L"");
        if (!profile.cfg.api_key_dpapi.empty()) {
            // Shape-only: the key material itself is never logged.
            DIAG_F("UI/OpenAiSettings/013: the selected profile's API-key pair failed "
                   "the integrity check; the key field was cleared for re-entry\n");
        }
    }
    // V10F BUG-04 (261122_0002 P1-U3): the model list + catalog belong to the
    // PREVIOUS endpoint/keys, so a profile switch retires them BEFORE the new
    // text lands:
    //   * CB_RESETCONTENT empties the IDC_MODEL_COMBO list (on this
    //     CBS_DROPDOWN it also wipes the edit text, which is why it must run
    //     BEFORE the model SetCtrlText below — the old list could otherwise
    //     present the previous endpoint's models against the new profile);
    //   * the catalog reset makes RefreshReasoningCombo fall back to the
    //     standard list until the new endpoint's own fetch completes;
    //   * ++fetch_generation retires any in-flight fetch: its completion is
    //     dropped as stale by the kOpenAiMsgFetchDone filter (V10F BUG-06
    //     keeps that branch from touching the button), so the fetch button is
    //     restored right here. The EN_CHANGE the base-URL SetCtrlText raises
    //     re-arms the debounced auto-fetch when the new profile qualifies; the
    //     non-https/no-key suppression paths below it stay as they are.
    if (HWND model_combo = ::GetDlgItem(dlg, IDC_MODEL_COMBO)) {
        ::SendMessageW(model_combo, CB_RESETCONTENT, 0, 0);
    }
    st->catalog = OpenAiModelCatalog{};
    ++st->fetch_generation;
    st->fetch_button_busy = false;
    ::EnableWindow(::GetDlgItem(dlg, IDC_FETCH_BTN), TRUE);
    SetCtrlText(dlg, IDC_BASE_URL, ToUtf16(profile.cfg.base_url));
    SetCtrlText(dlg, IDC_MODEL_COMBO, ToUtf16(profile.cfg.model));
    if (pair_adopted) {
        SetCtrlText(dlg, IDC_API_KEY, ToUtf16(MaskOpenAiApiKey(key)));
    }
    SecureZeroMemory(key.data(), key.size());
    st->cfg->http_consent_given = profile.cfg.http_consent_given;
    // V10F BUG-05: the adopted consent is scoped to the profile's OWN http
    // origin (https profiles adopt no scope), so a later edit to a different
    // origin re-asks instead of inheriting this YES.
    st->http_consent_origin = profile.cfg.http_consent_given
                                  ? OpenAiHttpConsentScope(profile.cfg.base_url)
                                  : std::string();
    PlanOpenAiReasoningReseed(profile.cfg.reasoning_effort, st->reasoning_effort,
                              st->reasoning_effort_pending);
    RefreshReasoningCombo(dlg, st);
    // 261128_0001 (T14): activation refill carries the profile's persisted
    // temperature pair into the form (the per-profile store T13 built).
    SyncTemperatureControls(dlg, TemperatureFormFromProfile(profile));
    // 261203_0001 SP-3b: the activation refill carries the profile's OWN
    // system-prompt pair into the staged form too (the header contract), so a
    // later [저장] writes back what this entry carries — or the user's edit.
    st->prompt_form = SystemPromptFormFromProfile(profile);
    SyncOpenAiPromptStrip(dlg, st->prompt_form);
}

// V10F BUG-05 (261122_0002 P1-U3): the ONE consent gate every path that sends
// or saves a base URL runs through (DoFetchModels / [저장] / IDOK). The audit
// finding: consent was a bare flag — [저장] copied it without asking, a fetch
// YES only reached the throwaway probe, and an https edit kept an http YES on
// record forever. Rules (OpenAiHttpConsentCarries is the pure core the suite
// pins; OpenAiHttpConsentScope parses the origin):
//   * http URL with consent on record for THIS exact origin -> proceed,
//     no prompt;
//   * any other http URL -> ask the OpenAiHttpWarning question; a YES records
//     consent scoped to that http://host:port origin, a NO aborts the caller's
//     action and changes nothing;
//   * https URL -> proceed and CLEAR the record: https never stores http
//     consent, so a later http edit can never inherit a stale YES;
//   * invalid URL -> proceed untouched (the caller's own validity gate owns
//     the refusal; a half-typed URL must not wipe a stored consent).
// Returns false ONLY when the user declines.
bool ResolveHttpConsent(HWND dlg, OpenAiDialogState* st, const std::string& base_url) {
    const OpenAiUrlSecurity sec = ClassifyOpenAiBaseUrl(base_url);
    if (sec == OpenAiUrlSecurity::Https) {
        st->cfg->http_consent_given = false;
        st->http_consent_origin.clear();
        return true;
    }
    if (sec != OpenAiUrlSecurity::Http) {
        return true; // invalid: not this gate's refusal to make
    }
    if (OpenAiHttpConsentCarries(base_url, st->cfg->http_consent_given,
                                 st->http_consent_origin)) {
        return true;
    }
    const int rc = ::MessageBoxW(dlg, I18n::Get(StringId::OpenAiHttpWarningBody).c_str(),
                                 I18n::Get(StringId::OpenAiHttpWarningTitle).c_str(),
                                 MB_YESNO | MB_ICONWARNING);
    if (rc != IDYES) return false;
    st->cfg->http_consent_given = true;
    st->http_consent_origin = OpenAiHttpConsentScope(base_url);
    return true;
}

// REQ-050 (auto-fetch) / REQ-052 (async): the model-list fetch shared by the
// manual "Fetch model list" button and the debounced auto-fetch — the
// pre-REQ-052 DoFetchModels body split at the network boundary. The GUI
// thread still reads the controls, composes the probe (digest BEFORE
// protect) and runs the http consent gate; ONLY the synchronous network
// call moved onto the detached worker. The RESULT NOTICE contract is
// unchanged: a declined fetch (http consent denied) or a failed spawn
// returns false so the manual button shows the failure box immediately
// (exactly as before); a spawned-but-empty fetch shows it from the
// completion handler; the auto path stays silent in every case.
bool DoFetchModels(HWND dlg, OpenAiDialogState* st) {
    OpenAiConfig probe;
    probe.base_url = ToUtf8(GetCtrlText(dlg, IDC_BASE_URL));
    // 261122_0001 fix-C (R1-04 / SR5 F1): the typed key used to pass through an
    // unscrubbed `ToUtf8(GetCtrlText(...))` temporary — the control text lived
    // in a UTF-16 wstring that died uncleaned at the end of the full
    // expression. Both copies are NAMED here and guarded:
    //   * `keyWide` is wiped the instant the conversion is done (ScrubNow), and
    //     the guard covers any exit before that point;
    //   * `keyUtf8` is wiped at its last use below and, at the latest, by the
    //     guard on every return arm.
    std::wstring keyWide = GetCtrlText(dlg, IDC_API_KEY);
    ScopedSecretScrub key_wide_scrub{keyWide};
    std::string keyUtf8 = ToUtf8(keyWide);
    key_wide_scrub.ScrubNow();
    ScopedSecretScrub key_utf8_scrub{keyUtf8};
    if (IsMaskedPlaceholder(keyUtf8, RenderedOpenAiKeyPlaceholder(*st->cfg))) {
        probe.api_key_dpapi = st->cfg->api_key_dpapi;
        probe.api_key_sha256 = st->cfg->api_key_sha256;
    } else if (!keyUtf8.empty()) {
        // REQ-050: digest BEFORE protect — ProtectOpenAiApiKey scrubs
        // the caller's cleartext buffer in place, so hashing after it
        // persisted SHA-256(zero buffer) and the probed key never
        // matched the saved digest.
        OpenAiSha256Hex(keyUtf8, probe.api_key_sha256);
        ProtectOpenAiApiKey(keyUtf8, probe.api_key_dpapi);
    }
    key_utf8_scrub.ScrubNow();
    // V10F BUG-05 (261122_0002 P1-U3): the SAME shared origin-scoped consent
    // gate the [저장]/IDOK paths run (ResolveHttpConsent) — the pre-fix fetch
    // asked its own copy of the question and set ONLY probe.http_consent_given,
    // so a YES here was lost for the save path. A YES now records consent (and
    // its exact http origin) on the dialog's in/out copy; a NO aborts the
    // fetch exactly as before (the manual caller's failure-notice contract is
    // untouched).
    if (!ResolveHttpConsent(dlg, st, probe.base_url)) {
        return false; // user declined: abort the fetch
    }
    probe.http_consent_given = st->cfg->http_consent_given;
    // V10F-R2 (fix-list round 2, F-28): hand the fetch the SAME origin-scoped
    // consent evidence the engine routing leg gates on. ResolveHttpConsent
    // above is authoritative for probe.base_url: a carry keeps the persisted
    // scope, a fresh YES stores this base_url's scope, so the working origin
    // is exactly the consented origin of the fetch (https bases cleared it —
    // the client's origin gate applies to http bases only).
    probe.http_consent_origin = st->http_consent_origin;
    // REQ-052: single-flight — bump the generation BEFORE the spawn so the
    // completion handler drops any older in-flight completion (a newer
    // fetch supersedes it; the stale worker only wasted its bounded
    // WinHTTP budget and its drained result value).
    ++st->fetch_generation;
    // REQ-052: the probe (base URL + DPAPI key pair + consent) crosses into
    // the worker BY VALUE — the cleartext key never leaves this thread (it
    // was scrubbed above) and the worker touches no dialog state.
    try {
        // V10F-R2 integrator note: fetch_generation is now a REFERENCE to the
        // session-global atomic (F-30); std::thread decays its arguments by
        // value and std::atomic is non-copyable, so the snapshot is taken
        // with .load() — the identical by-value generation the worker
        // received before F-30.
        std::thread(OpenAiFetchWorker, st->fetch_alive, dlg, st->fetch_generation.load(),
                    st->fetch_manual, std::move(probe))
            .detach();
    } catch (...) {
        // Thread creation failure (resource exhaustion): the fetch never
        // started — roll the supersede back so an older in-flight
        // completion is not falsely demoted to stale.
        DIAG_F("UI/OpenAiSettings/008: model-list fetch worker spawn failed\n");
        --st->fetch_generation;
        return false;
    }
    // 260922_0001 A6 (UI audit rank 6): the worker is in flight — gray the
    // fetch button so the click is visibly acknowledged (the audit finding:
    // no loading feedback at all). This single site covers BOTH spawn
    // callers: the manual IDC_FETCH_BTN below and the debounced auto-fetch
    // (WM_TIMER). The declined-consent and failed-spawn paths returned
    // above, so they keep the button enabled with their existing notice.
    st->fetch_button_busy = true;
    ::EnableWindow(::GetDlgItem(dlg, IDC_FETCH_BTN), FALSE);
    return true;
}

// ---- 261203_0001 SP-3b: the per-profile system-prompt strip + editor ------
// The strip is created AT RUNTIME below the template's action row. Geometry
// contract, stated once (261205_0002 R1-13): the REQ-048 byte pin freezes
// BuildOpenAiTemplate at 24 items / 492x236 DLU and every template row keeps
// those DLU coordinates; GrowOpenAiDialogForPromptStrip adds the strip's height
// BELOW them by growing only the outer frame. The editor is a native-control
// dialog — the SP-3a hub editor carries the identical four modes and the
// identical 4000 UTF-16-unit cap (SystemPromptStateFromText /
// kSystemPromptUiCharCap), so both surfaces fold a read-back the same way.

// Defined below (the 261128 chrome block): forward declarations so the editor
// proc can share the dialog's brush set.
COLORREF OpenAiGdiColor(UINT32 rgb);
ui::chrome::DarkDialogBrushes& OpenAiDarkBrushes();

// SP-3b: the delete-confirmation seam (header). Function-static pointer, GUI
// thread only, nullptr = the production MB_YESNO question.
OpenAiConfirmFn& OpenAiConfirmFnSlot() {
    static OpenAiConfirmFn fn = nullptr;
    return fn;
}

// 261203_0001 SP-3b: the editor title's trailing name — the picked profile's
// stored name when one is selected, otherwise the name [저장] would derive
// from the on-screen endpoint (the picker's own derivation helpers), so the
// editor always names the entry the form edits.
std::wstring OpenAiProfilePromptName(HWND dlg, const OpenAiDialogState* st) {
    HWND combo = ::GetDlgItem(dlg, IDC_PROFILE_COMBO);
    const LRESULT sel = combo ? ::SendMessageW(combo, CB_GETCURSEL, 0, 0) : CB_ERR;
    if (sel >= 0 && static_cast<std::size_t>(sel) < st->profiles.size()) {
        return ToUtf16(st->profiles[static_cast<std::size_t>(sel)].name);
    }
    const std::string host = SanitizeOpenAiProfileDisplayText(
        OpenAiHostAbbrev(ToUtf8(GetCtrlText(dlg, IDC_BASE_URL))));
    const std::string model =
        SanitizeOpenAiProfileDisplayText(ToUtf8(GetCtrlText(dlg, IDC_MODEL_COMBO)));
    const std::string name = MakeOpenAiProfileName(
        host, model, ToUtf8(I18n::Get(StringId::OpenAiProfileNameTemplate)));
    return name.empty() ? I18n::Get(StringId::OpenAiProfileLabel) : ToUtf16(name);
}

// 261205_0002 fix round 1 (R1-08): the OpenAI settings dialog's PROVENANCE TAG.
// GWLP_USERDATA of an arbitrary parent HWND is not typed memory — it may hold
// another window class's struct, a stale value, or an attacker-influenced
// pointer — so it is never reinterpreted as OpenAiDialogState. Only the state
// OpenAiSettingsProc itself published here (WM_INITDIALOG registers, and
// WM_DESTROY clears) may answer a parent-HWND lookup, and only when the HWND
// matches exactly. GUI thread only (the dialogs are modal/modeless on it).
struct OpenAiDialogOwnerTag {
    HWND hwnd = nullptr;
    OpenAiDialogState* state = nullptr;
};
OpenAiDialogOwnerTag& OpenAiDialogOwnerSlot() {
    static OpenAiDialogOwnerTag tag;
    return tag;
}
const OpenAiDialogState* OpenAiDialogStateForParent(HWND parent) {
    const OpenAiDialogOwnerTag& owner = OpenAiDialogOwnerSlot();
    return (parent != nullptr && parent == owner.hwnd && owner.state != nullptr)
               ? owner.state
               : nullptr;
}

std::string SpPromptActiveProfileName(const OpenAiDialogState* st) {
    if (st == nullptr) return {};
    HWND dlg = st->hwnd;
    if (dlg == nullptr) return {};
    HWND combo = ::GetDlgItem(dlg, IDC_PROFILE_COMBO);
    const LRESULT sel = combo ? ::SendMessageW(combo, CB_GETCURSEL, 0, 0) : CB_ERR;
    if (sel >= 0 && static_cast<std::size_t>(sel) < st->profiles.size()) {
        return st->profiles[static_cast<std::size_t>(sel)].name;
    }
    OpenAiConfig candidate;
    candidate.base_url = ToUtf8(GetCtrlText(dlg, IDC_BASE_URL));
    candidate.model = ToUtf8(GetCtrlText(dlg, IDC_MODEL_COMBO));
    const std::size_t index = PlanOpenAiProfileUpsert(st->profiles, candidate);
    return index < st->profiles.size() ? st->profiles[index].name : std::string{};
}

// The strip's DLU -> px mapper (the SP-3a PromptMapDluRect posture): fixed DLU
// coordinates are the house invariant, MapDialogRect is the only conversion.
RECT OpenAiMapDluRect(HWND dlg, short x, short y, short w, short h) {
    RECT rc{x, y, static_cast<short>(x + w), static_cast<short>(y + h)};
    ::MapDialogRect(dlg, &rc);
    return rc;
}

// The strip's exact DLU geometry (fixed coordinates; see the header contract).
constexpr short kSpStripLabelX = 8, kSpStripLabelY = 234, kSpStripLabelW = 114;
constexpr short kSpStripModeX = 130, kSpStripModeY = 234, kSpStripModeW = 180;
constexpr short kSpStripBtnX = 314, kSpStripBtnY = 232, kSpStripBtnW = 170;
constexpr short kSpStripBottomDlu = 254; // shell height WITH the strip

// Grows the shell so the runtime strip fits below the unchanged action row
// (the geometry contract is stated once at the strip section header above).
void GrowOpenAiDialogForPromptStrip(HWND dlg) {
    RECT want{0, 0, 492, kSpStripBottomDlu};
    ::MapDialogRect(dlg, &want);
    RECT wr{};
    RECT cr{};
    if (!::GetWindowRect(dlg, &wr) || !::GetClientRect(dlg, &cr)) return;
    const int frame_w = (wr.right - wr.left) - (cr.right - cr.left);
    const int frame_h = (wr.bottom - wr.top) - (cr.bottom - cr.top);
    ::SetWindowPos(dlg, nullptr, 0, 0, want.right + frame_w, want.bottom + frame_h,
                   SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
}

// The strip's mode read-out writer (WM_INITDIALOG, the profile-pick refill,
// and the editor's kOpenAiMsgPromptApplied notification).
// 261203_0001 SP-3b round3 (F3-02): an Invalid stored prompt is NAMED with the
// dedicated Invalid short label, never Inherit. Both prompt surfaces describe
// the one config state identically.
// 261205_0002 fix round 1 (R1-14): `notice_fold` surfaces the U6 fold notice
// ("Custom + empty text committed as Empty") on the PARENT strip after Apply —
// the editor writes it to its own status line one frame before it closes, which
// is never observable. The strip's read-out carries the notice for that one
// refresh; the next refill/apply restores the plain mode label.
void SyncOpenAiPromptStrip(HWND dlg, const SystemPromptScopeState& form,
                           bool notice_fold) {
    if (HWND mode = ::GetDlgItem(dlg, IDC_SP_PROMPT_MODE)) {
        if (notice_fold) {
            ::SetWindowTextW(mode, I18n::Get(StringId::SystemPromptFoldedEmpty).c_str());
            return;
        }
        StringId id = StringId::SystemPromptModeInherit;
        switch (form.mode) {
        case SystemPromptMode::Custom: id = StringId::SystemPromptModeCustom; break;
        case SystemPromptMode::Empty: id = StringId::SystemPromptModeEmpty; break;
        case SystemPromptMode::Builtin: id = StringId::SystemPromptModeBuiltin; break;
        case SystemPromptMode::Invalid: id = StringId::SystemPromptInvalidShort; break;
        case SystemPromptMode::Inherit:
        default: break;
        }
        ::SetWindowTextW(mode, I18n::Get(id).c_str());
    }
}

// Creates the two strip controls (a mode read-out + the editor button) and
// grows the shell. Runtime creation joins the DarkMode_Explorer tree walk as
// long as it runs BEFORE ApplyOpenAiChrome(dlg) in WM_INITDIALOG (the 261128
// chrome pin: chrome applies LAST). Fixed DLU coordinates, native classes —
// v6 IME/UIA and the zero-owner-draw invariant are preserved.
void CreateOpenAiPromptStrip(HWND dlg) {
    GrowOpenAiDialogForPromptStrip(dlg);
    HFONT font = reinterpret_cast<HFONT>(::SendMessageW(dlg, WM_GETFONT, 0, 0));
    const RECT label = OpenAiMapDluRect(dlg, kSpStripLabelX, kSpStripLabelY,
                                        kSpStripLabelW, 9);
    HWND title = ::CreateWindowExW(0, L"STATIC",
                                   I18n::Get(StringId::SystemPromptEditorTitle).c_str(),
                                   WS_CHILD | WS_VISIBLE, label.left, label.top,
                                   label.right - label.left, label.bottom - label.top,
                                   dlg, nullptr, ::GetModuleHandleW(nullptr), nullptr);
    const RECT mode = OpenAiMapDluRect(dlg, kSpStripModeX, kSpStripModeY,
                                       kSpStripModeW, 9);
    // The hMenu slot of a child CreateWindowEx IS the control id, so the mode
    // read-out carries IDC_SP_PROMPT_MODE (GetDlgItem finds it) and the fixed
    // row label carries none.
    HWND mode_static = ::CreateWindowExW(
        0, L"STATIC", L"", WS_CHILD | WS_VISIBLE, mode.left, mode.top,
        mode.right - mode.left, mode.bottom - mode.top, dlg,
        reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_SP_PROMPT_MODE)),
        ::GetModuleHandleW(nullptr), nullptr);
    const RECT btn = OpenAiMapDluRect(dlg, kSpStripBtnX, kSpStripBtnY,
                                      kSpStripBtnW, 13);
    HWND button = ::CreateWindowExW(0, L"BUTTON",
                                    I18n::Get(StringId::SystemPromptEditorAction).c_str(),
                                    WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
                                    btn.left, btn.top, btn.right - btn.left,
                                    btn.bottom - btn.top, dlg,
                                    reinterpret_cast<HMENU>(
                                        static_cast<INT_PTR>(IDC_SP_PROMPT_BTN)),
                                    ::GetModuleHandleW(nullptr), nullptr);
    for (HWND ctrl : {title, mode_static, button}) {
        if (ctrl != nullptr && font != nullptr) {
            ::SendMessageW(ctrl, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
        }
    }
}

// 261203_0001 SP-3b: the prompt EDITOR's dialog ids live in the header (the
// kIdPrompt* posture — the suite drives the real controls by id).

struct OpenAiPromptEditorState {
    SystemPromptScopeState seed;
    SystemPromptScopeState draft;
    SystemPromptScopeState* out_state = nullptr;
    bool* out_applied = nullptr;
    HWND parent = nullptr;
    HWND hwnd = nullptr;
    bool modeless = false;
    bool syncing = false;
    int active_tab = 0;
    int selected_preset_slot = 0;
    OpenAiProfilePromptContext context;
    std::unique_ptr<AppConfig> owned_config;
    int preset_origin = -1;
};

// One editor instance at a time (the modal parent allows exactly one, and the
// test seam closes before it creates), GUI thread only — the g_prompt posture.
OpenAiPromptEditorState g_sp_ed;

std::wstring SpEditorText() {
    HWND edit = ::GetDlgItem(g_sp_ed.hwnd, kIdSpEdit);
    const int count = edit ? ::GetWindowTextLengthW(edit) : 0;
    std::wstring text(static_cast<std::size_t>(count), L'\0');
    if (count > 0) {
        ::GetWindowTextW(edit, text.data(), count + 1);
    }
    return text;
}

std::wstring SpPromptReplaceToken(std::wstring text, std::wstring_view token,
                                  std::wstring_view value) {
    if (token.empty()) return text;
    const std::size_t pos = text.find(token);
    if (pos != std::wstring::npos) text.replace(pos, token.size(), value);
    return text;
}

std::wstring SpPromptPresetToken(std::wstring text, int slot) {
    return SpPromptReplaceToken(std::move(text), L"{n}",
                                std::to_wstring(slot + 1));
}

spcore::ProfileInput SpPromptProfileInput(const OpenAiProfilePromptContext& context) {
    spcore::ProfileInput profile;
    profile.prompt = g_sp_ed.seed;
    if (!context.profile_name.empty()) {
        profile.name = context.profile_name;
    } else {
        // 261205_0002 fix round 1 (R1-08): the name may come only from the
        // REGISTERED owner (OpenAiSettingsProc's provenance tag), never from a
        // raw reinterpret of an unknown parent's window user data. An
        // unregistered parent resolves to nullptr and yields an empty name.
        profile.name = SpPromptActiveProfileName(
            OpenAiDialogStateForParent(g_sp_ed.parent));
    }
    return profile;
}

spcore::View SpPromptBuildView() {
    const AppConfig fallback;
    const AppConfig& config = g_sp_ed.context.config != nullptr
        ? *g_sp_ed.context.config : fallback;
    spcore::ViewInput input;
    input.scope = spcore::Scope::OpenAi;
    input.common = config.common_system_prompt;
    input.openai = config.openai_prompt;
    input.source_lang = config.type_source_language;
    input.target_lang = config.type_target_language;
    const spcore::ProfileInput profile = SpPromptProfileInput(g_sp_ed.context);
    input.active_profile = &profile;
    input.draft_present = true;
    input.draft = g_sp_ed.draft;
    return spcore::BuildView(input);
}

std::wstring SpPromptWinnerLabel(const spcore::View& view) {
    switch (view.winner) {
    case spcore::Winner::Common: return I18n::Get(StringId::SystemPromptScopeCommon);
    case spcore::Winner::OpenAi: return I18n::Get(StringId::SystemPromptScopeOpenAi);
    case spcore::Winner::Profile: {
        std::wstring name = ToUtf16(view.winner_name);
        if (name.empty()) name = I18n::Get(StringId::SystemPromptScopeOpenAi);
        return SpPromptReplaceToken(I18n::Get(StringId::SystemPromptWinnerProfile),
                                    L"{n}", name);
    }
    case spcore::Winner::Builtin: return I18n::Get(StringId::SystemPromptModeBuiltin);
    case spcore::Winner::Invalid: return I18n::Get(StringId::SystemPromptInvalidShort);
    case spcore::Winner::NotApplicable:
        return I18n::Get(StringId::SystemPromptGoogleNotApplicable);
    default: return I18n::Get(StringId::SystemPromptScopeOpenAi);
    }
}

std::wstring SpPromptModeLabel(SystemPromptMode mode) {
    switch (mode) {
    case SystemPromptMode::Custom: return I18n::Get(StringId::SystemPromptModeCustom);
    case SystemPromptMode::Empty: return I18n::Get(StringId::SystemPromptModeEmpty);
    case SystemPromptMode::Builtin: return I18n::Get(StringId::SystemPromptModeBuiltin);
    case SystemPromptMode::Invalid: return I18n::Get(StringId::SystemPromptInvalidShort);
    case SystemPromptMode::Inherit:
    default: return I18n::Get(StringId::SystemPromptModeInherit);
    }
}

StringId SpEditorModeHintId(SystemPromptMode mode) {
    switch (mode) {
    case SystemPromptMode::Custom: return StringId::SystemPromptModeHintCustom;
    case SystemPromptMode::Empty: return StringId::SystemPromptModeHintEmpty;
    case SystemPromptMode::Builtin: return StringId::SystemPromptModeHintBuiltin;
    case SystemPromptMode::Invalid: return StringId::SystemPromptModeHintInvalid;
    case SystemPromptMode::Inherit:
    default: return StringId::SystemPromptModeHintInherit;
    }
}

std::wstring SpPromptSummaryText() {
    const spcore::View view = SpPromptBuildView();
    const AppConfig fallback;
    const AppConfig& config = g_sp_ed.context.config != nullptr
        ? *g_sp_ed.context.config : fallback;
    const std::wstring src = ToUtf16(
        config.type_source_language.empty() ? "Auto Detect" : config.type_source_language);
    const std::wstring dst = ToUtf16(
        config.type_target_language.empty() ? "English" : config.type_target_language);
    std::wstring summary = SpPromptReplaceToken(
        I18n::Get(StringId::SystemPromptEffective), L"{s}", SpPromptWinnerLabel(view));
    summary += L" \u00b7 " + SpPromptModeLabel(view.mode) + L" \u00b7 " + src + L" \u2192 " + dst;
    return summary;
}

std::wstring SpPromptEffectiveText() {
    const spcore::View view = SpPromptBuildView();
    const AppConfig fallback;
    const AppConfig& config = g_sp_ed.context.config != nullptr
        ? *g_sp_ed.context.config : fallback;
    const std::wstring src = ToUtf16(
        config.type_source_language.empty() ? "Auto Detect" : config.type_source_language);
    const std::wstring dst = ToUtf16(
        config.type_target_language.empty() ? "English" : config.type_target_language);
    std::wstring out = SpPromptReplaceToken(
        I18n::Get(StringId::SystemPromptEffective), L"{s}", SpPromptWinnerLabel(view));
    out += L"\r\n" + I18n::Get(StringId::SystemPromptModeLabel) + L": " +
           SpPromptModeLabel(view.mode);
    out += L"\r\n" + src + L" \u2192 " + dst;
    if (view.invalid) {
        return out + L"\r\n\r\n" + I18n::Get(StringId::SystemPromptInvalidHint);
    }
    out += L"\r\n\r\nsystem:\r\n";
    if (!view.effective_system_role_text.empty()) {
        out += ToUtf16(view.effective_system_role_text);
    } else if (view.effective_includes_system) {
        out += ToUtf16(view.effective_text);
    } else {
        out += I18n::Get(StringId::SystemPromptNoSystemShort);
    }
    out += L"\r\n\r\nuser:\r\n";
    const std::wstring user_role = !view.effective_user_role_text.empty()
        ? ToUtf16(view.effective_user_role_text)
        : L"<source>";
    out += user_role;
    // 261207_0001 CR-GLM-04: the preview `<source>` token is a SAMPLE
    // STAND-IN, not literal wire content. Label it with the established
    // explanatory tag so the "actual effective preview" panel cannot be
    // read as literal request bytes.
    if (user_role == L"<source>") {
        out += L" ";
        out += I18n::Get(StringId::SystemPromptSchematicTag);
    }
    return out;
}

std::wstring SpPromptBuiltinText() {
    const std::wstring text = ToUtf16(SpPromptBuildView().builtin_system_text);
    return text.empty() ? I18n::Get(StringId::SystemPromptModeBuiltin) : text;
}

std::wstring SpPromptBuiltinSectionText() {
    const spcore::View view = SpPromptBuildView();
    std::wstring out = I18n::Get(StringId::SystemPromptBuiltinPanelLabel) +
                       L"\r\nsystem:\r\n" + SpPromptBuiltinText();
    if (!view.builtin_user_instruction.empty()) {
        out += L"\r\n\r\nuser:\r\n" + ToUtf16(view.builtin_user_instruction);
    }
    const std::wstring schematic = !view.builtin_schematic_openai.empty()
        ? ToUtf16(view.builtin_schematic_openai)
        : ToUtf16(spcore::kBuiltinSchematicOpenAi);
    out += L"\r\n\r\n[" + I18n::Get(StringId::SystemPromptSchematicTag) + L"]\r\n" +
           schematic;
    // 261207_0001 CR-MIMO-04: the inheritance order is shown ONCE per window
    // by the localized SystemPromptInheritHint (kIdSpInheritHint, spec 4.2);
    // the former hardcoded English inheritance-chain line duplicated it and
    // broke the trailing-default i18n rule.
    out += L"\r\n\r\n" + I18n::Get(StringId::SystemPromptGoogleNotApplicable);
    return out;
}

std::wstring SpPromptProvenanceText() {
    const AppConfig fallback;
    const AppConfig& config = g_sp_ed.context.config != nullptr
        ? *g_sp_ed.context.config : fallback;
    std::string text;
    if (g_sp_ed.draft.mode == SystemPromptMode::Custom) text = g_sp_ed.draft.text;
    for (std::size_t i = 0; i < config.system_prompt_presets.size(); ++i) {
        const SystemPromptPresetEntry& entry = config.system_prompt_presets[i];
        if (!entry.invalid && !entry.text.empty() && entry.text == text) {
            return SpPromptReplaceToken(I18n::Get(StringId::SystemPromptPresetLoadedFrom),
                                        L"{n}", std::to_wstring(i + 1));
        }
    }
    if (g_sp_ed.preset_origin >= 0) {
        return SpPromptReplaceToken(I18n::Get(StringId::SystemPromptPresetModifiedFrom),
                                    L"{n}", std::to_wstring(g_sp_ed.preset_origin + 1));
    }
    return I18n::Get(StringId::SystemPromptPresetProvenanceNone);
}

std::wstring SpPromptPresetDisplayName(const SystemPromptPresetEntry& entry) {
    if (entry.invalid) {
        return I18n::Get(StringId::SystemPromptInvalidShort);
    }
    if (entry.name.empty() && entry.text.empty()) {
        return I18n::Get(StringId::SystemPromptPresetEmpty);
    }
    if (entry.name.empty()) {
        return I18n::Get(StringId::SystemPromptPresetUnnamed);
    }
    return ToUtf16(entry.name);
}

std::wstring SpPromptPresetComboLabel(const SystemPromptPresetEntry& entry, int slot) {
    const std::wstring status_name = SpPromptPresetDisplayName(entry);
    std::wstring tmpl = I18n::Get(StringId::SystemPromptPresetSlotLabel);
    if (tmpl.find(L"{i}") != std::wstring::npos &&
        tmpl.find(L"{n}") != std::wstring::npos) {
        tmpl = SpPromptReplaceToken(std::move(tmpl), L"{i}", std::to_wstring(slot + 1));
        return SpPromptReplaceToken(std::move(tmpl), L"{n}", status_name);
    }
    if (tmpl.find(L"{i}") != std::wstring::npos) {
        return SpPromptReplaceToken(std::move(tmpl), L"{i}", std::to_wstring(slot + 1)) +
               L" \u2014 " + status_name;
    }
    return std::to_wstring(slot + 1) + L". " + status_name;
}

int SpSelectedPresetSlot(HWND dlg) {
    HWND combo = ::GetDlgItem(dlg, kIdSpPresetCombo);
    const LRESULT sel = combo ? ::SendMessageW(combo, CB_GETCURSEL, 0, 0) : CB_ERR;
    if (sel >= 0 && sel < static_cast<LRESULT>(kSystemPromptPresetSlots)) {
        return static_cast<int>(sel);
    }
    if (g_sp_ed.selected_preset_slot >= 0 &&
        g_sp_ed.selected_preset_slot < static_cast<int>(kSystemPromptPresetSlots)) {
        return g_sp_ed.selected_preset_slot;
    }
    return 0;
}

void SpEditorRefreshTruth(HWND dlg, bool refill_preset_combo = true) {
    if (::GetDlgItem(dlg, kIdSpSummary) != nullptr) {
        ::SetWindowTextW(::GetDlgItem(dlg, kIdSpSummary), SpPromptSummaryText().c_str());
    }
    if (::GetDlgItem(dlg, kIdSpBuiltinPanel) != nullptr) {
        ::SetWindowTextW(::GetDlgItem(dlg, kIdSpBuiltinPanel),
                         SpPromptBuiltinSectionText().c_str());
    }
    ::SetWindowTextW(::GetDlgItem(dlg, kIdSpEffectivePanel), SpPromptEffectiveText().c_str());
    // 261207_0001 SR-DS-L2: the plaintext/per-request disclosure is
    // CONDITIONAL for Google. Google never receives the prompt, so when the
    // Google engine is active the disclosure carries the explicit Google
    // non-applicability note; the full no-secrets warning is shown verbatim
    // in every case and is never weakened.
    {
        const AppConfig* warn_cfg = g_sp_ed.context.config;
        const bool google_active =
            warn_cfg != nullptr && warn_cfg->engine_type == "google";
        ::SetWindowTextW(::GetDlgItem(dlg, kIdSpWarning),
            (google_active
                 ? I18n::Get(StringId::SystemPromptPlaintextWarning) + L"\r\n" +
                       I18n::Get(StringId::SystemPromptGoogleNotApplicable)
                 : I18n::Get(StringId::SystemPromptPlaintextWarning))
                .c_str());
    }
    const bool dirty = !SystemPromptStatesEqual(g_sp_ed.draft, g_sp_ed.seed);
    ::SetWindowTextW(::GetDlgItem(dlg, kIdSpDraftMarker),
                     dirty ? I18n::Get(StringId::SystemPromptUnsavedDraft).c_str() : L"");
    ::SetWindowTextW(::GetDlgItem(dlg, kIdSpPresetProvenance),
                     SpPromptProvenanceText().c_str());
    const AppConfig fallback;
    const AppConfig& config = g_sp_ed.context.config != nullptr
        ? *g_sp_ed.context.config : fallback;
    int selected_slot = g_sp_ed.selected_preset_slot;
    if (selected_slot < 0 || selected_slot >= static_cast<int>(kSystemPromptPresetSlots)) {
        selected_slot = 0;
        g_sp_ed.selected_preset_slot = 0;
    }
    if (refill_preset_combo) {
        if (HWND combo = ::GetDlgItem(dlg, kIdSpPresetCombo)) {
            ::SendMessageW(combo, CB_RESETCONTENT, 0, 0);
            std::vector<std::string> combo_labels;
            combo_labels.reserve(kSystemPromptPresetSlots);
            for (std::size_t slot = 0; slot < kSystemPromptPresetSlots; ++slot) {
                const std::wstring wide = SpPromptPresetComboLabel(
                    config.system_prompt_presets[slot], static_cast<int>(slot));
                ::SendMessageW(combo, CB_ADDSTRING, 0,
                               reinterpret_cast<LPARAM>(wide.c_str()));
                combo_labels.push_back(ToUtf8(wide));
            }
            ::SendMessageW(combo, CB_SETCURSEL, static_cast<WPARAM>(selected_slot), 0);
            ApplyOpenAiProfileDroppedWidth(combo, combo_labels);
        }
    }
    const SystemPromptPresetEntry& active_entry =
        config.system_prompt_presets[static_cast<std::size_t>(selected_slot)];
    ::EnableWindow(::GetDlgItem(dlg, kIdSpPresetLoad),
                   (!active_entry.invalid && !active_entry.text.empty()) ? TRUE : FALSE);
    ::EnableWindow(::GetDlgItem(dlg, kIdSpPresetSave), TRUE);
    ::EnableWindow(::GetDlgItem(dlg, kIdSpPresetClear), TRUE);
    std::wstring inspect;
    for (std::size_t slot = 0; slot < kSystemPromptPresetSlots; ++slot) {
        const SystemPromptPresetEntry& entry = config.system_prompt_presets[slot];
        if (slot > 0) inspect += L"\r\n\r\n";
        if (static_cast<int>(slot) == selected_slot) {
            inspect += L"\u25b6 ";
        }
        const std::wstring name = SpPromptPresetDisplayName(entry);
        inspect += SpPromptReplaceToken(
            SpPromptReplaceToken(I18n::Get(StringId::SystemPromptPresetInspectHead),
                                 L"{i}", std::to_wstring(slot + 1)), L"{n}", name);
        inspect += L"\r\n";
        inspect += entry.invalid ? I18n::Get(StringId::SystemPromptInvalidShort)
            : entry.text.empty() ? I18n::Get(StringId::SystemPromptPresetEmpty)
                                 : ToUtf16(entry.text);
    }
    ::SetWindowTextW(::GetDlgItem(dlg, kIdSpPresetInspect), inspect.c_str());
}

void SpEditorSelectMode(HWND dlg, SystemPromptMode mode) {
    HWND combo = ::GetDlgItem(dlg, kIdSpModeCombo);
    if (!combo) return;
    const int sel = (mode == SystemPromptMode::Invalid)
        ? -1
        : static_cast<int>(mode);
    ::SendMessageW(combo, CB_SETCURSEL, static_cast<WPARAM>(sel), 0);
}

// 261203_0001 SP-3b round3 (F3-01): the combo read-back reports WHETHER a valid
// mode is selected. An explicit Inherit pick and "no selection at all" (-1)
// are different answers — only the first one means Inherit.
SystemPromptMode SpEditorReadMode(HWND dlg, bool& has_sel) {
    HWND combo = ::GetDlgItem(dlg, kIdSpModeCombo);
    const LRESULT sel = combo ? ::SendMessageW(combo, CB_GETCURSEL, 0, 0) : CB_ERR;
    if (sel >= 0 && sel <= 3) {
        has_sel = true;
        return static_cast<SystemPromptMode>(sel);
    }
    has_sel = false;
    return SystemPromptMode::Inherit;
}

// 261203_0001 SP-3b round3 (F3-01): the staged mode rule. An unselected combo
// on an Invalid seed stays Invalid (never folded to Inherit); picking 0..3 in
// the mode combo is the explicit repair and wins.
SystemPromptMode SpEditorStagedMode(HWND dlg) {
    bool has_sel = false;
    const SystemPromptMode mode = SpEditorReadMode(dlg, has_sel);
    if (!has_sel && g_sp_ed.seed.mode == SystemPromptMode::Invalid) {
        return SystemPromptMode::Invalid;
    }
    return mode;
}

void SpEditorSetStatus(HWND dlg, std::wstring_view text) {
    ::SetWindowTextW(::GetDlgItem(dlg, kIdSpStatus), std::wstring(text).c_str());
}

void SpEditorUpdateModeHint(HWND dlg, SystemPromptMode mode) {
    if (HWND hint = ::GetDlgItem(dlg, kIdSpModeHint)) {
        ::SetWindowTextW(hint, I18n::Get(SpEditorModeHintId(mode)).c_str());
    }
}

void ShowSpTab(HWND dlg, int tab) {
    g_sp_ed.active_tab = (tab == 1) ? 1 : 0;
    if (g_sp_ed.active_tab == 1) {
        SpEditorRefreshTruth(dlg, false);
    }
    static constexpr WORD kAllEditorIds[] = {
        kIdSpTab,
        kIdSpSummary, kIdSpDraftMarker,
        kIdSpModeLabel, kIdSpModeCombo, kIdSpModeHint,
        kIdSpPresetLabel, kIdSpPresetCombo,
        kIdSpPresetLoad, kIdSpPresetSave, kIdSpPresetClear,
        kIdSpPresetActionHint, kIdSpPresetProvenance,
        kIdSpTextLabel, kIdSpCounter, kIdSpHint, kIdSpEdit, kIdSpWarning,
        kIdSpEffectiveLabel, kIdSpEffectivePanel,
        kIdSpBuiltinLabel, kIdSpBuiltinPanel,
        kIdSpPresetInspectLabel, kIdSpPresetInspect,
        kIdSpInheritHint,
        kIdSpStatus, kIdSpOk, kIdSpCancel,
    };
    for (const WORD id : kAllEditorIds) {
        HWND ctrl = ::GetDlgItem(dlg, id);
        if (ctrl != nullptr) {
            ::ShowWindow(ctrl, SpEditorChildVisibleOnTab(id, g_sp_ed.active_tab)
                                   ? SW_SHOW : SW_HIDE);
        }
    }
    ::RedrawWindow(dlg, nullptr, nullptr, RDW_INVALIDATE | RDW_ALLCHILDREN);
}

void RevealSpTab0Error(HWND dlg, WORD focus_id) {
    if (g_sp_ed.active_tab != 0) {
        if (HWND tab = ::GetDlgItem(dlg, kIdSpTab)) {
            TabCtrl_SetCurSel(tab, 0);
        }
        ShowSpTab(dlg, 0);
    }
    if (HWND target = ::GetDlgItem(dlg, focus_id)) {
        ::SetFocus(target);
    }
}

// The counter/status refresh: the read-back runs through the SHARED
// SystemPromptStateFromText choke, so the mode fold (Custom+"" -> Empty) and
// the over-cap refusal are identical to the hub editor's. Round3 (F3-01): the
// read-back uses the staged-mode rule, and an unrepaired Invalid names itself
// on the status line instead of rendering a silently blank state.
void SpEditorReadCurrent(HWND dlg) {
    if (g_sp_ed.syncing) return;
    const std::wstring text = SpEditorText();
    const SystemPromptMode mode = SpEditorStagedMode(dlg);
    g_sp_ed.draft = SystemPromptStateFromUiText(ToUtf8(text), mode);
    ::SetWindowTextW(::GetDlgItem(dlg, kIdSpCounter),
                     FormatOpenAiProfileLimitNotice(
                         I18n::Get(StringId::SystemPromptCounter), text.size())
                         .c_str());
    ::EnableWindow(::GetDlgItem(dlg, kIdSpEdit), mode == SystemPromptMode::Custom ? TRUE : FALSE);
    SpEditorUpdateModeHint(dlg, mode);
    SpEditorRefreshTruth(dlg, false);
    SpEditorSetStatus(dlg, mode == SystemPromptMode::Invalid
                               ? I18n::Get(StringId::SystemPromptInvalidHint)
                               : text.size() > kSystemPromptUiCharCap
                                     ? I18n::Get(StringId::SystemPromptTooLong)
                                     : std::wstring());
}

void SpEditorRefresh(HWND dlg, bool reset_draft = true) {
    if (g_sp_ed.syncing) return;
    g_sp_ed.syncing = true;
    // 261205_0002 fix round 1 (R1-01): no shadow persisted-file load here. The
    // create path already installed either the caller's live config or an
    // EMPTY in-memory stand-in, so a refresh never reaches the user's saved
    // config file (default tests run with zero real-user config access).
    if (reset_draft) g_sp_ed.draft = g_sp_ed.seed;
    SpEditorSelectMode(dlg, g_sp_ed.draft.mode);
    SpEditorUpdateModeHint(dlg, g_sp_ed.draft.mode);
    ::SetWindowTextW(::GetDlgItem(dlg, kIdSpEdit), ToUtf16(g_sp_ed.draft.text).c_str());
    ::EnableWindow(::GetDlgItem(dlg, kIdSpEdit),
                   g_sp_ed.draft.mode == SystemPromptMode::Custom ? TRUE : FALSE);
    ::SetWindowTextW(::GetDlgItem(dlg, kIdSpCounter),
                     FormatOpenAiProfileLimitNotice(
                         I18n::Get(StringId::SystemPromptCounter),
                         ToUtf16(g_sp_ed.draft.text).size())
                         .c_str());
    SpEditorRefreshTruth(dlg, true);
    // Stored payloads are shown verbatim. The 4000-unit limit gates editing
    // and apply, not display, and Invalid requires an explicit mode repair.
    SpEditorSetStatus(dlg, g_sp_ed.draft.mode == SystemPromptMode::Invalid
                               ? I18n::Get(StringId::SystemPromptInvalidHint)
                               : ToUtf16(g_sp_ed.draft.text).size() > kSystemPromptUiCharCap
                                     ? I18n::Get(StringId::SystemPromptLoadTruncated)
                                     : std::wstring());
    ::RedrawWindow(dlg, nullptr, nullptr, RDW_INVALIDATE | RDW_ALLCHILDREN);
    g_sp_ed.syncing = false;
}

void SpEditorClose(HWND dlg, bool applied) {
    if (applied) {
        const std::wstring text = SpEditorText();
        // Round3 (F3-01): the staged-mode rule on the way out too — an unselected
        // combo on an Invalid seed writes Invalid back (SystemPromptStateFromText
        // preserves it), never the Inherit fold.
        const SystemPromptScopeState state = SystemPromptStateFromText(
            ToUtf8(text), text.size(), SpEditorStagedMode(dlg));
        if (g_sp_ed.out_state != nullptr) {
            *g_sp_ed.out_state = NormalizeSystemPromptUiState(state);
        }
        if (g_sp_ed.out_applied != nullptr) {
            *g_sp_ed.out_applied = true;
        }
        if (g_sp_ed.parent != nullptr) {
            ::PostMessageW(g_sp_ed.parent, kOpenAiMsgPromptApplied, 0, 0);
        }
    }
    if (g_sp_ed.modeless) {
        ::DestroyWindow(dlg);
    } else {
        ::EndDialog(dlg, applied ? IDOK : IDCANCEL);
    }
}

// The editor's apply gate (SP-3a's PromptApply posture): an over-cap read-back
// is REFUSED with the honest notice and the dialog stays open — the state
// never silently truncates or resets a stored prompt.
// Round3 (F3-01): an unrepaired Invalid staged state is REFUSED the same way
// (the hub's PromptApply Invalid branch: notice + stay open), so one OK click
// can neither launder Invalid into Inherit nor lift the SaveToFile refusal.
// Selecting 0..3 in the mode combo is the explicit repair.
// 261205_0002 fix round 1 (R1-14): the U6 fold notice is published to the
// PARENT strip as well (SpPromptFoldNoticeSlot) — this dialog closes on the
// same click, so a notice written only to its own status line is never
// observable. The fold rule is the hub's exactly: a staged Custom whose text
// is empty commits as Empty.
bool& SpPromptFoldNoticeSlot() {
    static bool flag = false;
    return flag;
}

void SpEditorApply(HWND dlg) {
    const std::wstring text = SpEditorText();
    if (text.size() > kSystemPromptUiCharCap) {
        RevealSpTab0Error(dlg, kIdSpEdit);
        SpEditorSetStatus(dlg, I18n::Get(StringId::SystemPromptTooLong));
        return;
    }
    if (SpEditorStagedMode(dlg) == SystemPromptMode::Invalid) {
        RevealSpTab0Error(dlg, kIdSpModeCombo);
        SpEditorSetStatus(dlg, I18n::Get(StringId::SystemPromptInvalidHint));
        return;
    }
    // The hub's notice_fold rule exactly: a staged Custom whose text is empty
    // FOLDS to Empty when the shared apply choke runs (the read-back path
    // deliberately does not fold), and that fold is what the notice names.
    const SystemPromptMode staged = SpEditorStagedMode(dlg);
    const bool was_custom_empty = staged == SystemPromptMode::Custom && text.empty();
    const SystemPromptScopeState folded = SystemPromptStateFromText(
        ToUtf8(text), text.size(), staged);
    const bool notice_fold = was_custom_empty && folded.mode == SystemPromptMode::Empty;
    SpEditorReadCurrent(dlg);
    SpPromptFoldNoticeSlot() = notice_fold;
    if (notice_fold) {
        SpEditorSetStatus(dlg, I18n::Get(StringId::SystemPromptFoldedEmpty));
    }
    SpEditorClose(dlg, true);
}

bool SpPromptConfirmSlotAction(int slot) {
    if (g_sp_ed.context.confirm_overwrite) {
        return g_sp_ed.context.confirm_overwrite(slot);
    }
    return ::MessageBoxW(g_sp_ed.hwnd,
        SpPromptPresetToken(I18n::Get(StringId::SystemPromptPresetOverwriteConfirm), slot).c_str(),
        I18n::Get(StringId::SystemPromptEditorTitle).c_str(),
        MB_YESNO | MB_ICONQUESTION) == IDYES;
}

// 261205_0002 fix round 2 (R2-03): SpPromptPresetRestore is gone — the failed
// write now routes through the ONE shared non-clearing verb
// (AppConfig::RollbackSystemPromptPreset) the hub also uses. The old restore
// re-used the repair verbs (Set/Clear), which cleared the malformed-container
// gate and flipped the touched flag — the R1-16 sibling class on this surface.

void SpPromptPresetLoad(HWND dlg, int slot) {
    // 261205_0002 fix round 2 (R2-10): the config layer validates, the UI
    // layer must assume nothing (parity with the hub's guards).
    if (slot < 0 || slot >= static_cast<int>(kSystemPromptPresetSlots)) return;
    if (g_sp_ed.context.config == nullptr) return;
    const SystemPromptPresetEntry& entry =
        g_sp_ed.context.config->system_prompt_presets[static_cast<std::size_t>(slot)];
    if (entry.invalid || entry.text.empty()) return;
    SpEditorReadCurrent(dlg);
    g_sp_ed.draft = SystemPromptStateFromUiText(entry.text, SystemPromptMode::Custom);
    g_sp_ed.preset_origin = slot;
    SpEditorRefresh(dlg, false);
}

void SpPromptPresetPersist(HWND dlg, int slot, bool clear,
                           const std::wstring& success) {
    if (slot < 0 || slot >= static_cast<int>(kSystemPromptPresetSlots)) return;
    AppConfig* config = g_sp_ed.context.config;
    if (config == nullptr) return;
    // 261205_0002 R3-02: slot bytes, touched and container-invalid are captured
    // together under mutex_ before the tentative mutation.
    const std::optional<SystemPromptPresetSnapshot> before =
        config->SnapshotSystemPromptPreset(static_cast<std::size_t>(slot));
    if (!before) return;
    const SystemPromptPresetEntry& before_entry = before->entry;
    if ((!before_entry.text.empty() || !before_entry.name.empty()) &&
        !SpPromptConfirmSlotAction(slot)) return;
    const bool changed = clear
        ? config->ClearSystemPromptPreset(static_cast<std::size_t>(slot))
        : [&]() {
            SystemPromptPresetEntry entry;
            entry.name = before_entry.name.empty()
                ? ToUtf8(SpPromptPresetToken(
                      I18n::Get(StringId::SystemPromptPresetDefaultName), slot))
                : before_entry.name;
            entry.text = ToUtf8(SpEditorText());
            return config->SetSystemPromptPreset(static_cast<std::size_t>(slot), entry);
        }();
    // 261205_0002 fix round 1 (R1-01): persistence is EXPLICIT-writer-only —
    // the shadow direct-save fallback is gone. Without a caller writer the
    // bank change is rolled back and the save-failure notice is shown, so a
    // default context can never claim (or perform) a persist.
    const bool saved = changed && g_sp_ed.context.save_config != nullptr &&
                       g_sp_ed.context.save_config(*config);
    if (!saved) {
        config->RollbackSystemPromptPreset(*before);
        SpEditorSetStatus(dlg,
            SpPromptPresetToken(I18n::Get(StringId::SystemPromptPresetSaveFailed), slot));
    } else {
        SpEditorSetStatus(dlg, SpPromptPresetToken(success, slot));
    }
    SpEditorRefreshTruth(dlg, true);
}

void SpPromptPresetSave(HWND dlg, int slot) {
    if (slot < 0 || slot >= static_cast<int>(kSystemPromptPresetSlots)) return;
    AppConfig* config = g_sp_ed.context.config;
    if (config == nullptr) return;
    SpEditorReadCurrent(dlg);
    if (SpEditorText().size() > kSystemPromptUiCharCap) {
        SpEditorSetStatus(dlg, I18n::Get(StringId::SystemPromptTooLong));
        return;
    }
    SpPromptPresetPersist(dlg, slot, false, I18n::Get(StringId::SystemPromptPresetSaved));
}

void SpPromptPresetClear(HWND dlg, int slot) {
    if (slot < 0 || slot >= static_cast<int>(kSystemPromptPresetSlots)) return;
    AppConfig* config = g_sp_ed.context.config;
    if (config == nullptr) return;
    SpPromptPresetPersist(dlg, slot, true, I18n::Get(StringId::SystemPromptPresetCleared));
}

INT_PTR CALLBACK OpenAiProfilePromptEditorProc(HWND dlg, UINT msg, WPARAM wp,
                                               LPARAM lp) {
    // 261203_0001 SP-3b: message dispatch is an IF-chain on purpose. The
    // existing suite extracts several branches from this TU by the FIRST
    // switch label of the settings dialog's INIT / COMMAND / DESTROY handlers
    // (REQ-045 init pins, REQ-052 timer pins, R4 F-18 teardown pins, P9c-1b
    // (v)), and this second dialog must not introduce earlier copies of those
    // labels — the pins would then walk THIS proc instead of the settings
    // dialog's. The behavior is identical; only the dispatch syntax differs.
    if (msg == WM_INITDIALOG) {
        g_sp_ed = std::move(*reinterpret_cast<OpenAiPromptEditorState*>(lp));
        g_sp_ed.hwnd = dlg;
        ::SetWindowLongPtrW(dlg, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(&g_sp_ed));

        INITCOMMONCONTROLSEX icc{sizeof(icc), ICC_TAB_CLASSES};
        ::InitCommonControlsEx(&icc);
        const RECT tab_rc = OpenAiMapDluRect(dlg, 8, 4, 416, 18);
        HWND tab = ::CreateWindowExW(
            0, WC_TABCONTROLW, L"",
            WS_CHILD | WS_VISIBLE | WS_TABSTOP | TCS_TABS,
            tab_rc.left, tab_rc.top, tab_rc.right - tab_rc.left, tab_rc.bottom - tab_rc.top,
            dlg, reinterpret_cast<HMENU>(static_cast<INT_PTR>(kIdSpTab)),
            ::GetModuleHandleW(nullptr), nullptr);
        if (tab != nullptr) {
            HFONT font = reinterpret_cast<HFONT>(::SendMessageW(dlg, WM_GETFONT, 0, 0));
            if (font != nullptr) {
                ::SendMessageW(tab, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
            }
            std::wstring t0 = I18n::Get(StringId::SystemPromptTabEdit);
            std::wstring t1 = I18n::Get(StringId::SystemPromptTabStatus);
            TCITEMW item{};
            item.mask = TCIF_TEXT;
            item.pszText = t0.data();
            // Project builds without -DUNICODE: TabCtrl_InsertItem expands to
            // TCM_INSERTITEMA and misreads TCITEMW::pszText as narrow char*.
            ::SendMessageW(tab, TCM_INSERTITEMW, 0, reinterpret_cast<LPARAM>(&item));
            item.pszText = t1.data();
            ::SendMessageW(tab, TCM_INSERTITEMW, 1, reinterpret_cast<LPARAM>(&item));
            ::SendMessageW(tab, TCM_SETCURSEL, 0, 0);
        }

        if (HWND mode_combo = ::GetDlgItem(dlg, kIdSpModeCombo)) {
            const std::wstring m0 = I18n::Get(StringId::SystemPromptModeInherit);
            const std::wstring m1 = I18n::Get(StringId::SystemPromptModeCustom);
            const std::wstring m2 = I18n::Get(StringId::SystemPromptModeEmpty);
            const std::wstring m3 = I18n::Get(StringId::SystemPromptModeBuiltin);
            ::SendMessageW(mode_combo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(m0.c_str()));
            ::SendMessageW(mode_combo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(m1.c_str()));
            ::SendMessageW(mode_combo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(m2.c_str()));
            ::SendMessageW(mode_combo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(m3.c_str()));
        }

        ::SendMessageW(::GetDlgItem(dlg, kIdSpEdit), EM_SETLIMITTEXT,
                       kSystemPromptUiCharCap, 0);
        SpEditorRefresh(dlg);
        ShowSpTab(dlg, 0);
        const ui::ThemeTokens& t = ui::GetActiveTheme();
        OpenAiDarkBrushes().SetColors(OpenAiGdiColor(t.surface_card),
                                      OpenAiGdiColor(t.surface_elevated),
                                      OpenAiGdiColor(t.text_primary),
                                      OpenAiGdiColor(t.text_secondary));
        ui::chrome::ApplyDialogDarkChrome(dlg, OpenAiGdiColor(t.surface_canvas),
                                          OpenAiGdiColor(t.border_outer));
        ui::chrome::ApplyDarkExplorerThemeTree(dlg);
        if (tab != nullptr) {
            ui::chrome::ApplyDarkExplorerTheme(tab);
        }
        return TRUE;
    }
    if (msg == WM_NOTIFY) {
        const auto* nm = reinterpret_cast<const NMHDR*>(lp);
        if (nm != nullptr && nm->idFrom == kIdSpTab && nm->code == TCN_SELCHANGE) {
            const int sel = TabCtrl_GetCurSel(nm->hwndFrom);
            ShowSpTab(dlg, sel == 1 ? 1 : 0);
            return TRUE;
        }
        return FALSE;
    }
    if (msg == WM_COMMAND) {
        const WORD id = LOWORD(wp);
        const WORD code = HIWORD(wp);
        if (id == kIdSpEdit && code == EN_CHANGE) {
            SpEditorReadCurrent(dlg);
            return TRUE;
        }
        if (id == kIdSpModeCombo && code == CBN_SELCHANGE) {
            SpEditorReadCurrent(dlg);
            return TRUE;
        }
        if (id == kIdSpPresetCombo && code == CBN_SELCHANGE) {
            HWND combo = ::GetDlgItem(dlg, kIdSpPresetCombo);
            const LRESULT sel = combo ? ::SendMessageW(combo, CB_GETCURSEL, 0, 0) : CB_ERR;
            if (sel >= 0 && sel < static_cast<LRESULT>(kSystemPromptPresetSlots)) {
                g_sp_ed.selected_preset_slot = static_cast<int>(sel);
                SpEditorRefreshTruth(dlg, false);
            }
            return TRUE;
        }
        if (code == BN_CLICKED) {
            if (id == kIdSpPresetLoad) {
                SpPromptPresetLoad(dlg, SpSelectedPresetSlot(dlg));
                return TRUE;
            }
            if (id == kIdSpPresetSave) {
                SpPromptPresetSave(dlg, SpSelectedPresetSlot(dlg));
                return TRUE;
            }
            if (id == kIdSpPresetClear) {
                SpPromptPresetClear(dlg, SpSelectedPresetSlot(dlg));
                return TRUE;
            }
            if (id == kIdSpOk || id == IDOK) {
                SpEditorApply(dlg);
                return TRUE;
            }
            if (id == kIdSpCancel || id == IDCANCEL) {
                SpEditorClose(dlg, false);
                return TRUE;
            }
        }
        return FALSE;
    }
    if (msg == WM_CTLCOLORDLG || msg == WM_CTLCOLORSTATIC || msg == WM_CTLCOLORBTN ||
        msg == WM_CTLCOLOREDIT || msg == WM_CTLCOLORLISTBOX) {
        HBRUSH brush = OpenAiDarkBrushes().HandleCtlColor(
            msg, reinterpret_cast<HDC>(wp), reinterpret_cast<HWND>(lp));
        if (brush == nullptr) {
            return FALSE;
        }
        return reinterpret_cast<INT_PTR>(brush);
    }
    if (msg == WM_PRINT || msg == WM_PRINTCLIENT) {
        // Message-only render support (the SP-3a posture): fill the face, then
        // let the children paint into the same DC.
        HDC dc = reinterpret_cast<HDC>(wp);
        RECT rc{};
        ::GetClientRect(dlg, &rc);
        HBRUSH bg = ::CreateSolidBrush(OpenAiGdiColor(ui::GetActiveTheme().surface_canvas));
        ::FillRect(dc, &rc, bg);
        ::DeleteObject(bg);
        if (msg == WM_PRINT && (lp & PRF_CHILDREN) != 0) {
            HWND children[64] = {};
            struct SpChildrenCtx {
                HWND* out;
                std::size_t count;
            } ctx{children, 0};
            ::EnumChildWindows(
                dlg,
                [](HWND child, LPARAM param) -> BOOL {
                    auto* c = reinterpret_cast<SpChildrenCtx*>(param);
                    if (c->count < 64) c->out[c->count++] = child;
                    return TRUE;
                },
                reinterpret_cast<LPARAM>(&ctx));
            for (std::size_t i = ctx.count; i-- > 0;) {
                if ((::GetWindowLongW(children[i], GWL_STYLE) & WS_VISIBLE) == 0) continue;
                RECT cr{};
                ::GetWindowRect(children[i], &cr);
                ::MapWindowPoints(HWND_DESKTOP, dlg, reinterpret_cast<POINT*>(&cr), 2);
                POINT old{};
                ::SetViewportOrgEx(dc, cr.left, cr.top, &old);
                ::SendMessageW(children[i], WM_PRINT, wp, lp);
                ::SetViewportOrgEx(dc, old.x, old.y, nullptr);
            }
        }
        return TRUE;
    }
    if (msg == WM_DESTROY) {
        g_sp_ed.hwnd = nullptr;
        g_sp_ed.owned_config.reset();
        g_sp_ed.context = {};
        return TRUE;
    }
    return FALSE;
}

// 261206_0001 Wave 2C: 2-tab OpenAI profile prompt editor (Tab 0 Edit default,
// Tab 1 Applied status & defaults). 27 DLGTEMPLATE items + runtime SysTabControl32,
// 432x375 DLU.
void BuildOpenAiProfilePromptEditorTemplate(TemplateBuilder& tb) {
    const DWORD LBL = WS_CHILD | WS_VISIBLE;
    const DWORD LBL_R = WS_CHILD | WS_VISIBLE | SS_RIGHT;
    const DWORD LBL_ELLIPSIS = WS_CHILD | WS_VISIBLE | SS_NOPREFIX | SS_ENDELLIPSIS;
    const DWORD LBL_TAB1 = WS_CHILD;
    const DWORD BTN = WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON;
    const DWORD COMBO_LIST = WS_CHILD | WS_VISIBLE | WS_BORDER | WS_TABSTOP |
                             WS_VSCROLL | CBS_DROPDOWNLIST;
    const DWORD EDT = WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_BORDER | ES_MULTILINE |
                      ES_WANTRETURN | ES_AUTOVSCROLL | WS_VSCROLL;
    const DWORD ROE_TAB1 = WS_CHILD | WS_TABSTOP | WS_BORDER |
                           ES_MULTILINE | ES_READONLY | ES_AUTOVSCROLL | WS_VSCROLL;
    const WORD STATIC_CLS = 0x0082;
    const WORD BTN_CLS = 0x0080;
    const WORD EDIT_CLS = 0x0081;
    const WORD COMBO_CLS = 0x0085;

    // ---- Tab 0: Edit (y=26..328, 17 items) ----
    tb.AddItem(LBL_ELLIPSIS, 8, 26, 288, 12, kIdSpSummary, STATIC_CLS, L"");
    tb.AddItem(LBL_R, 300, 26, 124, 12, kIdSpDraftMarker, STATIC_CLS, L"");
    tb.AddItem(LBL, 8, 43, 72, 10, kIdSpModeLabel, STATIC_CLS,
               I18n::Get(StringId::SystemPromptModeLabel));
    tb.AddItem(COMBO_LIST, 84, 41, 340, 120, kIdSpModeCombo, COMBO_CLS, L"");
    tb.AddItem(LBL, 8, 57, 416, 12, kIdSpModeHint, STATIC_CLS, L"");
    tb.AddItem(LBL, 8, 75, 72, 10, kIdSpPresetLabel, STATIC_CLS,
               I18n::Get(StringId::SystemPromptPresetLabel));
    tb.AddItem(COMBO_LIST, 84, 73, 146, 120, kIdSpPresetCombo, COMBO_CLS, L"");
    tb.AddItem(BTN, 234, 72, 60, 14, kIdSpPresetLoad, BTN_CLS,
               I18n::Get(StringId::SystemPromptPresetLoadBtn));
    tb.AddItem(BTN, 298, 72, 60, 14, kIdSpPresetSave, BTN_CLS,
               I18n::Get(StringId::SystemPromptPresetSaveBtn));
    tb.AddItem(BTN, 362, 72, 62, 14, kIdSpPresetClear, BTN_CLS,
               I18n::Get(StringId::SystemPromptPresetClearBtn));
    tb.AddItem(LBL, 8, 89, 416, 18, kIdSpPresetActionHint, STATIC_CLS,
               I18n::Get(StringId::SystemPromptPresetHint));
    tb.AddItem(LBL, 8, 109, 416, 10, kIdSpPresetProvenance, STATIC_CLS, L"");
    tb.AddItem(LBL, 8, 124, 260, 10, kIdSpTextLabel, STATIC_CLS,
               I18n::Get(StringId::SystemPromptTextLabel));
    tb.AddItem(LBL_R, 272, 124, 152, 10, kIdSpCounter, STATIC_CLS, L"");
    tb.AddItem(LBL, 8, 136, 416, 18, kIdSpHint, STATIC_CLS,
               I18n::Get(StringId::SystemPromptPlaceholderHint));
    tb.AddItem(EDT, 8, 156, 416, 132, kIdSpEdit, EDIT_CLS, L"");
    tb.AddItem(LBL, 8, 292, 416, 34, kIdSpWarning, STATIC_CLS,
               I18n::Get(StringId::SystemPromptPlaintextWarning));

    // ---- Tab 1: Applied status & defaults (y=26..328, 7 items) ----
    tb.AddItem(LBL_TAB1, 8, 26, 416, 10, kIdSpEffectiveLabel, STATIC_CLS,
               I18n::Get(StringId::SystemPromptEffectivePanelLabel));
    tb.AddItem(ROE_TAB1, 8, 38, 416, 78, kIdSpEffectivePanel, EDIT_CLS, L"");
    tb.AddItem(LBL_TAB1, 8, 120, 416, 10, kIdSpBuiltinLabel, STATIC_CLS,
               I18n::Get(StringId::SystemPromptPanelSchematicLabel));
    tb.AddItem(ROE_TAB1, 8, 132, 416, 92, kIdSpBuiltinPanel, EDIT_CLS, L"");
    tb.AddItem(LBL_TAB1, 8, 228, 416, 10, kIdSpPresetInspectLabel, STATIC_CLS,
               I18n::Get(StringId::SystemPromptPresetLabel));
    tb.AddItem(ROE_TAB1, 8, 240, 416, 50, kIdSpPresetInspect, EDIT_CLS, L"");
    tb.AddItem(LBL_TAB1, 8, 294, 416, 32, kIdSpInheritHint, STATIC_CLS,
               I18n::Get(StringId::SystemPromptInheritHint));

    // ---- Footer: always visible on both tabs (y=332..369, 3 items) ----
    tb.AddItem(LBL, 8, 332, 416, 20, kIdSpStatus, STATIC_CLS, L"");
    tb.AddItem(BTN | BS_DEFPUSHBUTTON, 8, 355, 90, 14, kIdSpOk, BTN_CLS,
               I18n::Get(StringId::DialogOk));
    tb.AddItem(BTN, 104, 355, 90, 14, kIdSpCancel, BTN_CLS,
               I18n::Get(StringId::DialogCancel));
}

// The editor's shared create core lives at namespace scope AFTER the modal
// entry function (see CreateOpenAiProfilePromptEditorImpl below): its modal
// create call must not precede the settings entry's own, which the B-U4 fold
// pin locates by first occurrence.

// ---- 261128_0001 (core-dialog chrome): shared fail-soft dark dialog chrome
// (window_chrome.hpp). ThemeTokens carry 0xRRGGBB; GDI wants 0xBBGGRR.
COLORREF OpenAiGdiColor(UINT32 rgb) {
    return static_cast<COLORREF>(((rgb & 0xFF0000) >> 16) |
                                 (rgb & 0x00FF00) |
                                 ((rgb & 0x0000FF) << 16));
}

// Function-static holder (the hub's HubDarkBrushes precedent): one settings
// dialog at a time, GUI thread only. WM_DESTROY resets it.
ui::chrome::DarkDialogBrushes& OpenAiDarkBrushes() {
    static ui::chrome::DarkDialogBrushes brushes;
    return brushes;
}

// The dialog's dark chrome in one place, applied at the END of WM_INITDIALOG
// so every control (template and any runtime-created) joins the
// DarkMode_Explorer tree walk. Colors ride the ACTIVE theme; the dialog is
// modal and created fresh per open.
void ApplyOpenAiChrome(HWND dlg) {
    const ui::ThemeTokens& t = ui::GetActiveTheme();
    OpenAiDarkBrushes().SetColors(OpenAiGdiColor(t.surface_card),
                                  OpenAiGdiColor(t.surface_elevated),
                                  OpenAiGdiColor(t.text_primary),
                                  OpenAiGdiColor(t.text_secondary));
    ui::chrome::ApplyDialogDarkChrome(dlg, OpenAiGdiColor(t.surface_canvas),
                                      OpenAiGdiColor(t.border_outer));
    ui::chrome::ApplyDarkExplorerThemeTree(dlg);
}

INT_PTR CALLBACK OpenAiSettingsProc(HWND dlg, UINT msg, WPARAM wp, LPARAM lp) {
    auto* st = reinterpret_cast<OpenAiDialogState*>(
        ::GetWindowLongPtrW(dlg, GWLP_USERDATA));
    switch (msg) {
    // 261128_0001 (core-dialog chrome): the shared dark brush set
    // (surface_card face, surface_elevated fields, theme text colors) layered
    // on DarkMode_Explorer — zero owner draw, the controls stay native (v6
    // IME/UIA preserved). Placed FIRST in the switch so the R1-9
    // kOpenAiMsgFetchDone..WM_DESTROY security slice (req051 pins) stays
    // free of casts.
    case WM_CTLCOLORDLG:
    case WM_CTLCOLORSTATIC:
    case WM_CTLCOLORBTN:
    case WM_CTLCOLOREDIT:
    case WM_CTLCOLORLISTBOX: {
        HBRUSH brush = OpenAiDarkBrushes().HandleCtlColor(msg, reinterpret_cast<HDC>(wp), reinterpret_cast<HWND>(lp));
        if (brush == nullptr) {
            return FALSE;
        }
        return reinterpret_cast<INT_PTR>(brush);
    }
    case WM_INITDIALOG: {
        st = reinterpret_cast<OpenAiDialogState*>(lp);
        st->hwnd = dlg;
        ::SetWindowLongPtrW(dlg, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(st));
        // 261205_0002 fix round 1 (R1-08): publish the provenance tag — the
        // ONLY identity a parent-HWND lookup may trust (see
        // OpenAiDialogStateForParent).
        OpenAiDialogOwnerSlot() = OpenAiDialogOwnerTag{dlg, st};
        // R1-9: a fresh instance starts with an EMPTY queue. A worker from a
        // previous dialog whose post failed leaves its entry behind (the
        // tooltip "left queued" contract); it must never be applied here, so
        // the leftover is discarded rather than filtered (the session-global
        // generation keeps it stale anyway, but the drain is the deterministic
        // guarantee).
        DrainOpenAiFetchQueue();
        // REQ-047 D3 (architect §C.4 "API입력칸 미노출" verification): the
        // template itself is proven-good (24 controls incl. the 261122_0001
        // B-U3 profile row, OK/Cancel, the REQ-051 delete button, the
        // 261116_0003 P9c-1b declaration checklist section, and the
        // 261121_0001 U-H reasoning-effort row), but
        // if any edit/combo control failed to materialize the dialog would
        // look like the
        // reported "API input field missing" symptom. Surface a distinct log
        // line per missing control so a future regression separates "window
        // failed to activate" (D3 root cause) from "control failed to create".
        if (!::GetDlgItem(dlg, IDC_BASE_URL)) {
            DIAG_F("UI/OpenAiSettings/001: IDC_BASE_URL control missing after dialog init\n");
        }
        if (!::GetDlgItem(dlg, IDC_API_KEY)) {
            DIAG_F("UI/OpenAiSettings/002: IDC_API_KEY control missing after dialog init\n");
        }
        if (!::GetDlgItem(dlg, IDC_MODEL_COMBO)) {
            DIAG_F("UI/OpenAiSettings/003: IDC_MODEL_COMBO control missing after dialog init\n");
        }
        if (!::GetDlgItem(dlg, IDC_REASONING_COMBO)) {
            DIAG_F("UI/OpenAiSettings/010: IDC_REASONING_COMBO control missing after "
                   "dialog init\n");
        }
        // REQ-050 (cue banners): gray placeholder hints on both single-line
        // edits while they are empty (EM_SETCUEBANNER — see the define above;
        // works on Vista+ under the UNICODE build).
        if (HWND base_edit = ::GetDlgItem(dlg, IDC_BASE_URL)) {
            ::SendMessageW(base_edit, EM_SETCUEBANNER, TRUE,
                           reinterpret_cast<LPARAM>(
                               I18n::Get(StringId::OpenAiBaseUrlHint).c_str()));
        }
        if (HWND key_edit = ::GetDlgItem(dlg, IDC_API_KEY)) {
            ::SendMessageW(key_edit, EM_SETCUEBANNER, TRUE,
                           reinterpret_cast<LPARAM>(
                               I18n::Get(StringId::OpenAiApiKeyHint).c_str()));
        }
        SetCtrlText(dlg, IDC_BASE_URL, ToUtf16(st->cfg->base_url));
        SetCtrlText(dlg, IDC_MODEL_COMBO, ToUtf16(st->cfg->model));
        // 261121_0001 U-H (contract C2): seed the reasoning combo from the
        // saved value. No fetch has completed yet, so no model advertises any
        // effort and the standard fallback list applies; a completed fetch
        // repopulates this combo from the selected model's own list (see the
        // kOpenAiMsgFetchDone handler).
        // Fix round 1 (F-4): a saved value OUTSIDE that fallback list (e.g.
        // OpenRouter's "xhigh") is only pending at this point — it is restored
        // the moment a catalog advertises it, and it survives to the save path
        // even if none does.
        st->reasoning_effort = st->cfg->reasoning_effort;
        st->reasoning_effort_pending = !st->reasoning_effort.empty();
        RefreshReasoningCombo(dlg, st);
        // 261128_0001 (T14): populate the Auto/Custom mode list and seed the
        // temperature row from the active block's request-shape pair (the
        // shipped default is Auto = send_temperature false).
        if (HWND mode = ::GetDlgItem(dlg, IDC_TEMP_MODE)) {
            ::SendMessageW(mode, CB_RESETCONTENT, 0, 0);
            const std::wstring auto_text = I18n::Get(StringId::OpenAiTemperatureAuto);
            const std::wstring custom_text = I18n::Get(StringId::SettingsPresetCustom);
            ::SendMessageW(mode, CB_ADDSTRING, 0,
                           reinterpret_cast<LPARAM>(auto_text.c_str()));
            ::SendMessageW(mode, CB_ADDSTRING, 0,
                           reinterpret_cast<LPARAM>(custom_text.c_str()));
        }
        SyncTemperatureControls(dlg, TemperatureFormFromConfig(*st->cfg));
        // REQ-050 (corrupt-pair recovery): upgraders from the pre-REQ-050
        // build carry api_key_sha256 = SHA-256 of a ZEROED buffer (the old
        // dialog hashed after ProtectOpenAiApiKey scrubbed the cleartext), so
        // the masked-placeholder path would keep reusing a pair
        // WithUnprotectedKey refuses forever (live: OPENAI/WithUnprotectedKey/
        // 002). Verify the persisted pair headlessly at dialog open; on
        // mismatch — or an unprotect failure, which is equally unusable —
        // clear BOTH fields in this in-memory copy so the user is forced to
        // re-enter the key once and the digest-before-protect save path
        // stores a valid pair. Shape-only: no key material is logged.
        if (!st->cfg->api_key_dpapi.empty() && !OpenAiKeyPairIntegrityOk(*st->cfg)) {
            st->cfg->api_key_dpapi.clear();
            st->cfg->api_key_sha256.clear();
            DIAG_F("UI/OpenAiSettings/004: persisted API-key pair failed the integrity "
                   "check; fields cleared for re-entry\n");
        }
        if (!st->cfg->api_key_dpapi.empty()) {
            std::string key;
            if (UnprotectOpenAiApiKey(st->cfg->api_key_dpapi, key)) {
                SetCtrlText(dlg, IDC_API_KEY, ToUtf16(MaskOpenAiApiKey(key)));
                SecureZeroMemory(key.data(), key.size());
            }
        }
        ::SetDlgItemTextW(dlg, IDC_MASKED_LABEL,
                          I18n::Get(StringId::OpenAiKeyMasked).c_str());
        // 261116_0003 P9c-1b: populate the declaration checklist from the
        // UNFILTERED OpenAI-capable registry rows — NEVER the declaration-
        // filtered OpenAI engine view (P9c-1a), which would hide every
        // unchecked language from the list (the P9c-1a §6 handoff hazard).
        // The declared entries are
        // pre-selected via the published-snapshot read seam (empty set =
        // nothing selected = the documented fail-open; the hint line states
        // it). The display name reuses I18n::GetLanguageDisplayName, so the
        // checklist adds no language-name strings of its own.
        if (HWND declare_list = ::GetDlgItem(dlg, IDC_DECLARE_LIST)) {
            st->declare_rows = OpenAiDeclarationRowCodes();
            for (const std::string& code : st->declare_rows) {
                const int idx = static_cast<int>(::SendMessageW(
                    declare_list, LB_ADDSTRING, 0,
                    reinterpret_cast<LPARAM>(
                        I18n::GetLanguageDisplayName(code).c_str())));
                if (idx >= 0 && OpenAiLanguageDeclared(code)) {
                    ::SendMessageW(declare_list, LB_SETSEL, TRUE,
                                   static_cast<LPARAM>(idx));
                    st->declared_in.push_back(code);
                }
            }
        }
        // REQ-050 (auto-fetch): reopening a saved dialog repopulates the
        // model combo — both values already present (https base URL + a
        // usable key) arms the same debounce timer the EN_CHANGE handler
        // uses, so the list arrives without a button click.
        if (ClassifyOpenAiBaseUrl(ToUtf8(GetCtrlText(dlg, IDC_BASE_URL))) ==
                OpenAiUrlSecurity::Https &&
            KeyAvailableForFetch(dlg, st->cfg)) {
            ::SetTimer(dlg, kFetchTimerId, kFetchDebounceMs, nullptr);
        }
        // V10F BUG-05 (261122_0002 P1-U3) + V10F-R1 F-17: seed the consent
        // scope FROM CONFIG — the persisted "http_consent_origin" next to the
        // flag is the exact origin the YES was granted for. The caller passes
        // its stored value through the state's consent_origin_channel; a
        // null/empty handoff (or a caller that cannot name the AppConfig) falls
        // back to reading the persisted config file through a second AppConfig
        // instance (the [설정 삭제] precedent). Only when neither channel yields
        // a value AND a legacy consent flag sits on a stored http base_url is
        // the scope re-derived from that base_url — the pre-F-17 configs
        // carried no origin, and this one-time derivation keeps their saved
        // consent usable until the next save re-persists it explicitly. A
        // stored flag on an https URL seeds an empty scope, which can never
        // match a real origin, so any later http edit re-asks instead of
        // inheriting it.
        if (st->consent_origin_channel != nullptr && !st->consent_origin_channel->empty()) {
            st->http_consent_origin = *st->consent_origin_channel;
        } else {
            AppConfig persisted;
            if (persisted.LoadFromFile()) {
                st->http_consent_origin = persisted.GetHttpConsentOrigin();
            }
            if (st->http_consent_origin.empty() && st->cfg->http_consent_given) {
                st->http_consent_origin = OpenAiHttpConsentScope(st->cfg->base_url);
            }
        }
        // 261203_0001 SP-3b: the per-profile prompt strip (runtime controls,
        // created BEFORE ApplyOpenAiChrome so they join the dark tree walk)
        // and the form seed — the entry [저장] would upsert (header contract:
        // SystemPromptFormForActiveBlock). A pre-SP-1 entry reads Inherit here,
        // which is the absent-key migration state on screen.
        st->prompt_form = SystemPromptFormForActiveBlock(st->profiles, *st->cfg);
        CreateOpenAiPromptStrip(dlg);
        SyncOpenAiPromptStrip(dlg, st->prompt_form);
        // 261122_0001 B-U4 (design item 9.2): list the working library's
        // display names in the profile picker, with NO selection — the dialog
        // always opens on the active block above, never on a stored profile, so
        // an accidental [삭제] cannot claim a profile the user never picked.
        RefillOpenAiProfileCombo(dlg, st, st->profiles.size());
        // 261128_0001 (core-dialog chrome): applied LAST in WM_INITDIALOG so
        // every control is inside the DarkMode_Explorer tree walk.
        ApplyOpenAiChrome(dlg);
        return TRUE;
    }
    case WM_TIMER:
        // REQ-050 (auto-fetch) / REQ-052 (async): debounce timer expired —
        // kill it BEFORE spawning (the kill also cancels any timer an
        // in-flight keystroke batch re-armed) and start the ASYNC fetch:
        // the network call runs on a worker thread now, so the GUI thread
        // no longer blocks on the bounded budget mid-typing (the audit P0
        // '응답 없음' freeze). fetch_manual = false keeps this completion on
        // the silent auto path (never a result notice, per REQ-050).
        if (wp == kFetchTimerId) {
            ::KillTimer(dlg, kFetchTimerId);
            st->fetch_manual = false;
            // 260922_0001 A6: the auto-fetch shares the manual path's busy
            // feedback — a successful spawn grays the button and its
            // completion restores it (DoFetchModels owns both transitions).
            DoFetchModels(dlg, st);
            return TRUE;
        }
        return FALSE;
    case WM_COMMAND:
        // 261121_0001 U-H (contract C4): the reasoning list belongs to the
        // selected model, so a model change repopulates it.
        // V10F BUG-03 (261122_0002 P1-U3): the two notifications carry the
        // model differently. CBN_SELCHANGE is the pick from the fetched list —
        // read the JUST-SELECTED item straight off the listbox (CB_GETCURSEL +
        // CB_GETLBTEXT), because this CBS_DROPDOWN's edit text can still show
        // the PREVIOUS model when the notification is processed. A raised
        // CBN_SELCHANGE with no current selection (the CB_RESETCONTENT of a
        // refill does that) falls back to the control text, exactly the old
        // behavior. CBN_EDITCHANGE IS the edit-text change: it reads the
        // control text as before — a hand-typed id is by definition absent
        // from every fetched list and therefore gets the fallback list.
        if (st && LOWORD(wp) == IDC_MODEL_COMBO) {
            if (HIWORD(wp) == CBN_SELCHANGE) {
                std::wstring selected;
                if (HWND combo = ::GetDlgItem(dlg, IDC_MODEL_COMBO)) {
                    const LRESULT sel = ::SendMessageW(combo, CB_GETCURSEL, 0, 0);
                    if (sel != CB_ERR) {
                        // CB_GETLBTEXT copies len chars PLUS the terminating
                        // NUL, hence the len+1 buffer (the GetCtrlText idiom).
                        const LRESULT len = ::SendMessageW(combo, CB_GETLBTEXTLEN, sel, 0);
                        if (len != CB_ERR && len > 0) {
                            selected.assign(static_cast<size_t>(len) + 1, L'\0');
                            ::SendMessageW(combo, CB_GETLBTEXT, sel,
                                           reinterpret_cast<LPARAM>(selected.data()));
                            selected.resize(static_cast<size_t>(len));
                        }
                    }
                }
                if (!selected.empty()) {
                    const std::string model = ToUtf8(selected);
                    RefreshReasoningCombo(dlg, st, &model);
                } else {
                    RefreshReasoningCombo(dlg, st);
                }
                return TRUE;
            }
            if (HIWORD(wp) == CBN_EDITCHANGE) {
                RefreshReasoningCombo(dlg, st);
                return TRUE;
            }
        }
        // Fix round 1 (F-4): a pick in the reasoning combo is the user's explicit
        // choice, so it ends the pending restoration — including a deliberate
        // pick of the server-default item, which the old code could not
        // distinguish from a fallback.
        if (st && LOWORD(wp) == IDC_REASONING_COMBO && HIWORD(wp) == CBN_SELCHANGE) {
            st->reasoning_effort = ReasoningEffortSelection(dlg, st);
            st->reasoning_effort_pending = false;
            return TRUE;
        }
        // 261128_0001 (T14): the temperature mode combo — Auto disables the
        // value edit and hides the reasoning warning; Custom does the reverse.
        // The stored value survives mode flips (the edit keeps its text), so
        // toggling back shows the number the user typed.
        if (st && LOWORD(wp) == IDC_TEMP_MODE && HIWORD(wp) == CBN_SELCHANGE) {
            SyncTemperatureControls(dlg, ReadTemperatureForm(dlg));
            return TRUE;
        }
        // 261122_0001 B-U4 (design item 9.3): a pick in the profile picker
        // refills the form from that profile's cfg (key pair / base URL /
        // model / reasoning effort / consent — see ApplyOpenAiProfileSelection).
        // The picker is a closed list, so this is the ONLY way a profile is
        // ever chosen; a CBN_SELCHANGE with no current selection (raised by the
        // CB_RESETCONTENT of a refill) is ignored by the helper.
        if (st && LOWORD(wp) == IDC_PROFILE_COMBO && HIWORD(wp) == CBN_SELCHANGE) {
            ApplyOpenAiProfileSelection(dlg, st);
            return TRUE;
        }
        // REQ-050 (auto-fetch): debounce model-list fetches while the user
        // types. https-only — an http:// base must NEVER auto-fetch (the
        // consent question may appear only on explicit button/OK actions,
        // never as a popup mid-typing), so the timer is killed whenever the
        // base URL drops out of the https shape or no key is available.
        if (HIWORD(wp) == EN_CHANGE &&
            (LOWORD(wp) == IDC_BASE_URL || LOWORD(wp) == IDC_API_KEY)) {
            if (ClassifyOpenAiBaseUrl(ToUtf8(GetCtrlText(dlg, IDC_BASE_URL))) ==
                    OpenAiUrlSecurity::Https &&
                KeyAvailableForFetch(dlg, st->cfg)) {
                ::SetTimer(dlg, kFetchTimerId, kFetchDebounceMs, nullptr);
            } else {
                ::KillTimer(dlg, kFetchTimerId);
            }
            return TRUE;
        }
        switch (LOWORD(wp)) {
        case IDC_FETCH_BTN: {
            // REQ-050/REQ-052: the fetch (probe + consent gate + worker
            // spawn) lives in DoFetchModels(dlg, st), shared with the
            // debounced auto-fetch; fetch_manual marks this completion as
            // button-originated so the completion handler may show the
            // failure notice the silent auto path must never show. A
            // DECLINED fetch (http consent denied) or a failed spawn shows
            // the notice immediately — the exact pre-REQ-052 contract.
            // 260922_0001 A6: the successful spawn inside DoFetchModels
            // already disabled the button (busy feedback); its false return
            // (declined consent / failed spawn) leaves the button enabled
            // and shows the notice below — the pre-REQ-052 contract.
            st->fetch_manual = true;
            if (!DoFetchModels(dlg, st)) {
                ::MessageBoxW(dlg, I18n::Get(StringId::OpenAiFetchFailed).c_str(),
                              I18n::Get(StringId::OpenAiSettingsTitle).c_str(),
                              MB_OK | MB_ICONINFORMATION);
            }
            return TRUE;
        }
        case IDOK: {
            OpenAiConfig out;
            out.base_url = ToUtf8(GetCtrlText(dlg, IDC_BASE_URL));
            out.model = ToUtf8(GetCtrlText(dlg, IDC_MODEL_COMBO));
            // 261121_0001 U-H (contract C2): the reasoning combo's selected item
            // IS the persisted value; the server-default item is "", which the
            // request body renders by omitting the key entirely. Read from the
            // control here rather than from a remembered flag, so what the user
            // sees on screen is exactly what gets saved.
            out.reasoning_effort = ReasoningEffortSelection(dlg, st);
            if (st->reasoning_effort_pending) {
                // Fix round 1 (F-4): the combo shows the server-default item
                // because the current list cannot carry the saved value (e.g.
                // OpenRouter's "xhigh" against the pre-fetch fallback list). The
                // saved value is still the user's choice, so it is what this
                // dialog persists (the client's HTTP-400 retry covers a model
                // that rejects it). An explicit pick clears the flag in the
                // CBN_SELCHANGE handler above, so this arm only fires for a
                // value the user never touched.
                out.reasoning_effort = st->reasoning_effort;
            }
            // 261128_0001 (T14): the temperature pair rides the returned cfg
            // (request-shape fields) -> config.openai -> engine.SetOpenAiConfig
            // -> the R1-11 snapshot -> ChatCompletion's additive BuildChatBody.
            // Auto stores the edit's value too, so a later mode flip never
            // loses the user's number.
            ApplyTemperatureFormToConfig(out, ReadTemperatureForm(dlg));
            // 261122_0001 fix-C (R1-04 / SR5 F1): same named-pair scrub as
            // DoFetchModels — the wide control copy is wiped right after the
            // conversion, and the guard wipes the UTF-8 copy on EVERY return
            // arm below (invalid URL / consent declined / protect failure /
            // normal OK), so the three per-arm SecureZeroMemory calls it used
            // to need are gone. The last-use ScrubNow keeps the live window as
            // short as before.
            std::wstring keyWide = GetCtrlText(dlg, IDC_API_KEY);
            ScopedSecretScrub key_wide_scrub{keyWide};
            std::string keyUtf8 = ToUtf8(keyWide);
            key_wide_scrub.ScrubNow();
            ScopedSecretScrub key_utf8_scrub{keyUtf8};

            const OpenAiUrlSecurity sec = ClassifyOpenAiBaseUrl(out.base_url);
            if (sec == OpenAiUrlSecurity::Invalid) {
                ::MessageBoxW(dlg, I18n::Get(StringId::OpenAiInvalidBaseUrl).c_str(),
                              I18n::Get(StringId::OpenAiSettingsTitle).c_str(),
                              MB_OK | MB_ICONWARNING);
                return TRUE;
            }
            // V10F BUG-05 (261122_0002 P1-U3): the shared origin-scoped gate
            // (ResolveHttpConsent) — https never stores http consent (the gate
            // clears the record, so a later http edit re-asks), an http URL
            // asks unless a YES is on record for THIS exact origin, and a NO
            // keeps the dialog open with nothing saved — the pre-fix contract.
            if (!ResolveHttpConsent(dlg, st, out.base_url)) {
                return TRUE; // declined: stay open, nothing saved
            }
            out.http_consent_given = st->cfg->http_consent_given;

            if (IsMaskedPlaceholder(keyUtf8, RenderedOpenAiKeyPlaceholder(*st->cfg))) {
                out.api_key_dpapi = st->cfg->api_key_dpapi;
                out.api_key_sha256 = st->cfg->api_key_sha256;
            } else if (!keyUtf8.empty()) {
                // REQ-050: digest BEFORE protect — ProtectOpenAiApiKey scrubs
                // the caller's cleartext buffer in place (SecureZeroMemory),
                // so hashing after it persisted SHA-256(zero buffer);
                // WithUnprotectedKey re-hashes the real decrypted key, the
                // comparison never matched, and every saved key was refused
                // (live: OPENAI/WithUnprotectedKey/002). On protect failure
                // the already-computed digest is discarded with `out`.
                OpenAiSha256Hex(keyUtf8, out.api_key_sha256);
                if (!ProtectOpenAiApiKey(keyUtf8, out.api_key_dpapi)) {
                    // 261122_0001 fix-D (R1-13/d): a DPAPI-protect failure is NOT
                    // a model-fetch failure — OpenAiFetchFailed would tell the
                    // user a false story. TooltipTranslateFailed is the nearest
                    // existing generic "the operation failed, retry" notice (no
                    // new StringIds in this batch; a dedicated protect-failed
                    // string is the follow-up if this recurs in user QA).
                    ::MessageBoxW(dlg, I18n::Get(StringId::TooltipTranslateFailed).c_str(),
                                  I18n::Get(StringId::OpenAiSettingsTitle).c_str(),
                                  MB_OK | MB_ICONWARNING);
                    return TRUE;
                }
            }
            key_utf8_scrub.ScrubNow();

            // 261116_0003 P9c-1b: fold the declaration checklist selection
            // back through the SAME unfiltered row list (listbox index ==
            // row index, which is why the template list must never sort).
            // 261116_0003 P9c-1c: the dialog applies NOTHING here. The folded
            // set rides out through the declaration-aware entry and the
            // OWNING config applies it through the locked declaration verb
            // before its own save, so exactly one writer and one save path
            // exist (the P9c-1b second-instance read-modify-write was
            // reverted by that owner's later save, which still carried the
            // pre-dialog set). The fold stays canonical (registry order), so
            // the verb's canonicalizer is an identity on it.
            {
                std::vector<int> selected;
                if (HWND declare_list = ::GetDlgItem(dlg, IDC_DECLARE_LIST)) {
                    const int sel_count = static_cast<int>(
                        ::SendMessageW(declare_list, LB_GETSELCOUNT, 0, 0));
                    if (sel_count > 0) {
                        selected.resize(static_cast<std::size_t>(sel_count));
                        ::SendMessageW(
                            declare_list, LB_GETSELITEMS,
                            static_cast<WPARAM>(sel_count),
                            reinterpret_cast<LPARAM>(selected.data()));
                    }
                }
                st->declared_out =
                    OpenAiDeclarationFromSelection(selected, st->declare_rows);
                st->declaration_edited = true;
            }

            *st->cfg = std::move(out);
            // V10F-R1 F-17: hand the consent origin out with the saved block.
            // The shared gate already re-scoped it for out.base_url (a grant
            // set it, https cleared it, a carry left the seeded origin), so
            // this is exactly the scope to persist next to http_consent_given.
            // The caller applies it through the locked SetHttpConsentOrigin
            // verb before its single save.
            if (st->consent_origin_channel != nullptr) {
                *st->consent_origin_channel = st->http_consent_origin;
            }
            st->saved = true;
            ::EndDialog(dlg, IDOK);
            return TRUE;
        }
        case IDCANCEL:
            ::EndDialog(dlg, IDCANCEL);
            return TRUE;
        case IDC_DELETE_BTN: {
            // REQ-051 (Symptom D, decisions.md 260921 17:08 — user-frozen
            // scope): clear EXACTLY the saved OpenAI settings (base_url,
            // model, 261121_0001 U-H reasoning_effort, the
            // api_key_dpapi+api_key_sha256 pair TOGETHER so a
            // half-cleared pair can never reach the refuse-forever
            // WithUnprotectedKey state, http_consent_given) and persist,
            // leaving the engine selection untouched. The persist is a
            // read-modify-write of the canonical config.json through a
            // SECOND AppConfig instance: the dialog only ever receives the
            // openai block, so file-level persistence is the only save path
            // that cannot touch engine_type. On success the in/out copy is
            // cleared too and the dialog ends with a NON-IDOK code (kDeleted
            // outcome) so pre-REQ-051 callers — main.cpp
            // kMsgOpenOpenAiSettings via the bool wrapper — see plain cancel
            // semantics (refresh_tray only, NO engine switch, no persisted
            // engine_type="openai"). main.cpp's in-memory AppConfig::openai
            // is reconciled by the caller adopting ShowOpenAiSettingsDialogEx
            // (see the REQ-051 handoff); until then the file is correct and
            // any later in-memory save is the documented integration gap.
            // Fail-closed: a load/save failure keeps the dialog open with
            // every field intact — nothing is ever half-cleared.
            // 261122_0001 B-U4 (design item 9.8): the STAGED PROFILE LIBRARY
            // edits die with this button. It ends the dialog with a NON-IDOK
            // code, so the profile fold reports edited = false and the caller
            // keeps its stored library — only the ACTIVE block's settings are
            // deleted here, and a half-applied profile stage can never leak out
            // through this path.
            // 261122_0001 fix-A2 (R1-01): the STORED library is pruned instead
            // — identity-scoped, never wholesale. The load above just
            // re-synthesized this block's migration mirror (config.cpp's
            // absent-key synthesis), so clearing only the block and saving
            // would persist the very key pair this button exists to destroy,
            // one profile-pick away from re-adoption. Capture the identity
            // BEFORE the clear, then drop every entry carrying it.
            AppConfig persisted;
            if (!persisted.LoadFromFile()) {
                DIAG_F("UI/OpenAiSettings/005: delete requested but config load failed; "
                       "settings left intact\n");
                return TRUE;
            }
            const OpenAiConfig retired = persisted.openai;
            ClearOpenAiSettings(persisted.openai);
            std::vector<OpenAiProfile> kept_profiles = persisted.openai_profiles;
            const std::size_t retired_count =
                EraseOpenAiProfileMatchingKey(kept_profiles, retired);
            if (retired_count > 0) {
                // The locked verb, never a direct member write (R1-02): it also
                // marks the fold touched, so an emptied library persists as an
                // explicit [] and the migration cannot re-synthesize later.
                persisted.SetOpenAiProfiles(std::move(kept_profiles));
            }
            // V10F-R1 F-17: the cleared block carries no http consent, so its
            // persisted origin scope is revoked with it (the locked verb on
            // the same second instance, before this path's own save).
            persisted.SetHttpConsentOrigin("");
            if (!persisted.SaveToFile()) {
                DIAG_F("UI/OpenAiSettings/006: delete requested but config save failed; "
                       "settings left intact\n");
                return TRUE;
            }
            DIAG_F("UI/OpenAiSettings/007: saved OpenAI settings deleted "
                   "(base_url/model/reasoning effort/key pair/consent cleared; "
                   "%zu stored profile(s) carrying the retired key removed; engine "
                   "selection untouched)\n",
                   retired_count);
            *st->cfg = OpenAiConfig{};
            st->http_consent_origin.clear(); // V10F BUG-05: the cleared block carries no scope
            // V10F-R1 F-17: the out channel dies with the deleted settings too
            // (the caller ignores it on kDeleted; cleared for symmetry).
            if (st->consent_origin_channel != nullptr) {
                st->consent_origin_channel->clear();
            }
            st->deleted = true;
            ::EndDialog(dlg, IDC_DELETE_BTN);
            return TRUE;
        }
        case IDC_PROFILE_SAVE_BTN: {
            // 261122_0001 B-U4 (design item 9.4): [저장] upserts the CURRENT
            // form into the working library. It performs NO config file I/O
            // (single writer: the caller persists the folded library) and it
            // does NOT touch the active `openai` output — that is still IDOK's
            // on-screen fields (REQ-051 semantics unchanged).
            OpenAiConfig candidate;
            candidate.base_url = ToUtf8(GetCtrlText(dlg, IDC_BASE_URL));
            // 261122_0001 fix-D (R1-13/c): the SAME ClassifyOpenAiBaseUrl guard
            // IDOK runs — [저장] used to stage whatever the edit held, so a junk
            // endpoint entered a stored profile silently. Refuse junk with the
            // existing failure message before any key work; IDOK behavior is
            // unchanged.
            if (ClassifyOpenAiBaseUrl(candidate.base_url) == OpenAiUrlSecurity::Invalid) {
                ::MessageBoxW(dlg, I18n::Get(StringId::OpenAiInvalidBaseUrl).c_str(),
                              I18n::Get(StringId::OpenAiSettingsTitle).c_str(),
                              MB_OK | MB_ICONWARNING);
                return TRUE;
            }
            candidate.model = ToUtf8(GetCtrlText(dlg, IDC_MODEL_COMBO));
            // The same read IDOK performs: the reasoning combo's selected item
            // IS the persisted value, and the F-4 pending value wins while no
            // list can show it (the user's saved choice must survive a save).
            candidate.reasoning_effort = ReasoningEffortSelection(dlg, st);
            if (st->reasoning_effort_pending) {
                candidate.reasoning_effort = st->reasoning_effort;
            }
            // V10F BUG-05 (261122_0002 P1-U3): the shared origin-scoped consent
            // gate (ResolveHttpConsent), NOT a silent flag copy — [저장] used to
            // stage whatever consent the dialog carried, so an http profile
            // could inherit a YES the user never gave for its endpoint (or one
            // scoped to a different origin). A https profile stores no http
            // consent; a declined prompt aborts the save and stages nothing.
            if (!ResolveHttpConsent(dlg, st, candidate.base_url)) {
                return TRUE; // declined: nothing staged
            }
            candidate.http_consent_given = st->cfg->http_consent_given;
            // Key matrix (design item 9.4): a masked placeholder keeps the pair
            // the dialog carries, a typed key is digested BEFORE protect and
            // scrubbed in place, an empty edit stores no pair. No cleartext
            // leaves this block.
            // 261122_0001 fix-C (R1-04 / SR5 F1): the same named-pair scrub —
            // wide control text wiped right after the conversion, UTF-8 copy at
            // last use and (at the latest) on every return arm through the
            // guard. The matrix helper scrubs its in-place argument too.
            std::wstring keyWide = GetCtrlText(dlg, IDC_API_KEY);
            ScopedSecretScrub key_wide_scrub{keyWide};
            std::string keyUtf8 = ToUtf8(keyWide);
            key_wide_scrub.ScrubNow();
            ScopedSecretScrub key_utf8_scrub{keyUtf8};
            const bool key_ok = ResolveOpenAiProfileKeyPair(keyUtf8, *st->cfg, candidate);
            key_utf8_scrub.ScrubNow();
            if (!key_ok) {
                // ProtectOpenAiApiKey failed: nothing is staged (the plan below
                // never runs), so the working library is exactly as it was.
                // 261122_0001 fix-D (R1-13/d): the caption is the nearest
                // existing generic "the operation failed, retry" notice, NOT
                // OpenAiFetchFailed (a DPAPI-protect failure is not a fetch
                // failure); no new StringIds in this batch.
                ::MessageBoxW(dlg, I18n::Get(StringId::TooltipTranslateFailed).c_str(),
                              I18n::Get(StringId::OpenAiSettingsTitle).c_str(),
                              MB_OK | MB_ICONWARNING);
                return TRUE;
            }
            std::vector<OpenAiProfile> updated_library;
            std::size_t saved_index = 0;
            const bool saved_applied = PlanOpenAiProfileSave(
                st->profiles, candidate,
                ToUtf8(I18n::Get(StringId::OpenAiProfileNameTemplate)), updated_library,
                saved_index);
            if (!saved_applied) {
                // The ONLY refusal reason is the cap: no identity match and the
                // library already holds kMaxOpenAiProfiles. Refuse, say why (the
                // cap number substituted into the localized notice), and modify
                // NOTHING — `updated_library` was the untouched copy, so the
                // working library stays byte-identical.
                const std::wstring notice = FormatOpenAiProfileLimitNotice(
                    I18n::Get(StringId::OpenAiProfileLimit), kMaxOpenAiProfiles);
                ::MessageBoxW(dlg, notice.c_str(),
                              I18n::Get(StringId::OpenAiSettingsTitle).c_str(),
                              MB_OK | MB_ICONINFORMATION);
                return TRUE;
            }
            // 261128_0001 (T14): the named profile carries the pair (the
            // T13 profile-entry fields) — the form is the source of truth on
            // [저장], exactly like base_url/model.
            ApplyTemperatureFormToProfile(updated_library[saved_index],
                                          ReadTemperatureForm(dlg));
            // 261203_0001 SP-3b: the system-prompt pair rides the same rule —
            // the staged form is the source of truth on [저장] (header
            // contract). A form still on Inherit keeps the entry on the
            // pre-SP-1 shape (the config writer emits the pair only while
            // non-inherit), so an untouched save is absent-key byte-identical.
            ApplySystemPromptFormToProfile(updated_library[saved_index], st->prompt_form);
            st->profiles = std::move(updated_library);
            st->profiles_edited = true;
            // Keep the just-saved entry SELECTED: saved_index is the upsert match
            // or the appended entry, so the picker shows what [저장] just wrote.
            RefillOpenAiProfileCombo(dlg, st, saved_index);
            DIAG_F("UI/OpenAiSettings/012: OpenAI profile saved (index %lu, library %lu)\n",
                   static_cast<unsigned long>(saved_index),
                   static_cast<unsigned long>(st->profiles.size()));
            return TRUE;
        }
        case IDC_PROFILE_DEL_BTN: {
            // 261122_0001 B-U4 (design item 9.5): [삭제] removes the SELECTED
            // profile from the WORKING library after an explicit confirmation
            // (the prompt states that the stored key goes with it). No
            // selection = nothing to delete = a silent no-op; the dialog never
            // guesses "the first profile". The stored DPAPI pair dies with the
            // entry — this path never held cleartext, so there is nothing to
            // scrub, and the caller's stored library is untouched until it
            // adopts the fold.
            HWND profile_combo = ::GetDlgItem(dlg, IDC_PROFILE_COMBO);
            const LRESULT sel =
                profile_combo ? ::SendMessageW(profile_combo, CB_GETCURSEL, 0, 0) : CB_ERR;
            if (sel < 0 || static_cast<std::size_t>(sel) >= st->profiles.size()) {
                return TRUE;
            }
            // 261203_0001 SP-3b: the confirmation runs through the seam first
            // (a headless run auto-answers without a visible box — zero screen
            // intrusion) and falls back to the production question verbatim.
            const int confirm_answer =
                OpenAiConfirmFnSlot() != nullptr
                    ? (OpenAiConfirmFnSlot()(dlg) ? IDYES : IDNO)
                    : ::MessageBoxW(dlg, I18n::Get(StringId::OpenAiProfileDeleteConfirm).c_str(),
                              I18n::Get(StringId::OpenAiSettingsTitle).c_str(),
                              MB_YESNO | MB_ICONWARNING);
            if (confirm_answer != IDYES) {
                return TRUE;
            }
            st->profiles.erase(st->profiles.begin() + sel);
            st->profiles_edited = true;
            // Rebuild and CLEAR the selection: the row the user just deleted
            // must not stay highlighted (a follow-up [삭제] would target the
            // entry that slid into its index).
            RefillOpenAiProfileCombo(dlg, st, st->profiles.size());
            DIAG_F("UI/OpenAiSettings/014: OpenAI profile deleted (library %lu)\n",
                   static_cast<unsigned long>(st->profiles.size()));
            return TRUE;
        }
        case IDC_SP_PROMPT_BTN: {
            // 261203_0001 SP-3b: open the per-profile prompt editor on the
            // staged form (header contract). Production runs the editor MODAL
            // (the nested DialogBox loop, the MessageBox posture); the headless
            // test instance opens it MODELESS-hidden instead, because a nested
            // modal loop would block a headless runner forever. The applied
            // state writes back into st->prompt_form either way and rides the
            // [저장] upsert like the temperature pair.
            const std::wstring title = I18n::Get(StringId::SystemPromptEditorTitle) +
                                       L" — " + OpenAiProfilePromptName(dlg, st);
            OpenAiProfilePromptContext prompt_context = st->prompt_context;
            prompt_context.profile_name = SpPromptActiveProfileName(st);
            if (st->test_modeless) {
                CreateOpenAiProfilePromptEditorImpl(dlg, title, st->prompt_form,
                                                    &st->prompt_form, nullptr, true,
                                                    prompt_context);
            } else {
                SystemPromptScopeState next = st->prompt_form;
                if (ShowOpenAiProfilePromptEditor(dlg, title, st->prompt_form, next,
                                                  prompt_context)) {
                    st->prompt_form = next;
                    // 261205_0002 fix round 1 (R1-14): surface the U6 fold
                    // notice on this strip when the just-accepted draft was
                    // the Custom+"" -> Empty fold.
                    SyncOpenAiPromptStrip(dlg, st->prompt_form,
                                          SpPromptFoldNoticeSlot());
                    SpPromptFoldNoticeSlot() = false;
                } else {
                    SyncOpenAiPromptStrip(dlg, st->prompt_form);
                }
            }
            return TRUE;
        }
        }
        return FALSE;
    case kOpenAiMsgPromptApplied: {
        // 261203_0001 SP-3b: the modeless prompt editor applied its state into
        // st->prompt_form — a pure (0, 0) wake-up (the kOpenAiMsgFetchDone
        // posture: wParam/lParam carry nothing) that only refreshes the
        // strip's mode read-out.
        // 261205_0002 fix round 1 (R1-14): the U6 fold notice rides the same
        // refresh onto the parent strip, where the user can actually see it.
        if (st != nullptr) {
            SyncOpenAiPromptStrip(dlg, st->prompt_form, SpPromptFoldNoticeSlot());
            SpPromptFoldNoticeSlot() = false;
        }
        return TRUE;
    }
    case kOpenAiMsgFetchDone: {
        // REQ-052: a fetch worker finished its bounded network call.
        // R1-9 (v0.10.4, CWE-822 fix): lp is IGNORED — it is not read, not
        // cast, not dereferenced. The completion payload lives in
        // g_openai_fetch_queue BY VALUE, so a message this process did not
        // enqueue (any same-session peer can post the id) drains nothing.
        // Drain one entry at a time under the lock so a result enqueued while
        // an earlier one is being applied is consumed by this same wake-up,
        // and apply the single-flight generation filter to the DRAINED VALUE —
        // never to memory the message named.
        for (;;) {
            OpenAiFetchResult result{};
            {
                std::lock_guard<std::mutex> lk(g_openai_fetch_mu);
                if (g_openai_fetch_queue.empty()) {
                    break;
                }
                result = std::move(g_openai_fetch_queue.front());
                g_openai_fetch_queue.pop_front();
            }
            if (!st) {
                // Pre-WM_INITDIALOG window: no state to apply and no button to
                // restore (it was never disabled). The value dies here.
                continue;
            }
            if (result.generation != st->fetch_generation) {
                // V10F BUG-06 (261122_0002 P1-U3): a stale completion is
                // DISCARDED ONLY. The button state belongs to the LIVE
                // generation — its own completion performs the restore, and a
                // profile switch performs it when the generation bump retires
                // the in-flight fetch (V10F BUG-04). The old code re-enabled
                // the button here, un-graying it while the newer fetch it
                // yielded to was still running.
                continue; // stale (a newer fetch superseded it) or orphaned
            }
            const bool manual = result.manual;
            const bool fetch_empty = result.catalog.models.empty();
            // 260922_0001 A6: the in-flight fetch is done — restore the button
            // BEFORE the refill/notice below so the failure box never sits over
            // a still-gray button.
            st->fetch_button_busy = false;
            ::EnableWindow(::GetDlgItem(dlg, IDC_FETCH_BTN), TRUE);
            // Same post-success logic as before REQ-052 (RefillOpenAiModelCombo
            // is the extracted inline path): an empty fetch leaves the combo
            // untouched so the typed/current model stays visible; the manual
            // button keeps its failure notice, the silent auto path stays
            // silent.
            RefillOpenAiModelCombo(dlg, result.catalog.models);
            // 261121_0001 U-H (contract C4): adopt the capabilities the SAME GET
            // returned and re-derive the reasoning list for whatever model the
            // refill left selected. An empty result changes nothing (no
            // capabilities to learn from) — the "fetch failed, keep what the
            // dialog showed" rule above, applied to the reasoning row too.
            if (!fetch_empty) {
                st->catalog = std::move(result.catalog);
                RefreshReasoningCombo(dlg, st);
            }
            if (manual && fetch_empty) {
                ::MessageBoxW(dlg, I18n::Get(StringId::OpenAiFetchFailed).c_str(),
                              I18n::Get(StringId::OpenAiSettingsTitle).c_str(),
                              MB_OK | MB_ICONINFORMATION);
            }
        }
        return TRUE;
    }
    case WM_DESTROY:
        // 261205_0002 fix round 1 (R1-08): retire the provenance tag with the
        // window so a later lookup can never resolve a dead state pointer.
        if (OpenAiDialogOwnerSlot().hwnd == dlg) {
            OpenAiDialogOwnerSlot() = OpenAiDialogOwnerTag{};
        }
        // 261128_0001 (core-dialog chrome): release the dark brush set with
        // the window (a brush must never outlive the dialog that reflected it).
        OpenAiDarkBrushes().Reset();
        // REQ-052: a detached fetch worker may still be inside its bounded
        // network call when the dialog closes. The worker never touches
        // this state — it owns only its own result value and the hwnd value —
        // so there is nothing to join; flipping the liveness flag tells a
        // finishing worker the receiver is gone, so it drops its value instead
        // of posting to a destroyed hwnd.
        if (st && st->fetch_alive) {
            st->fetch_alive->store(false, std::memory_order_release);
        }
        // V10F-R1 F-18 + V10F-R2 (fix-list round 2, F-30): retire the fetch
        // generation at teardown. The counter is SESSION-GLOBAL (one
        // process-wide atomic every dialog instance references), so this bump
        // moves the shared counter past every value this session's workers
        // may still deliver: a detached completion that survives every drain
        // sweep fails the completion handler's generation filter in this
        // session AND in any later session, instead of the destroyed
        // instance's bump being lost with it. The bump runs BEFORE the queue
        // drain so the retired counter is in place while the drain still
        // runs.
        if (st) {
            ++st->fetch_generation;
        }
        // R1-9 teardown sweep: discard every result still queued (a superseded
        // fetch, or one whose wake-up will never be dispatched) — REMOVE
        // without applying, mirroring the tooltip DrainMarshalQueue contract.
        // Nothing heap-allocated exists on this path, so nothing can leak past
        // the dialog.
        DrainOpenAiFetchQueue();
        return TRUE;
    }
    return FALSE;
}

} // namespace

// REQ-051 (Symptom C): pick-or-insert plan for the model-combo refill. Pure
// (the combo is stateless w.r.t. this helper), so the unit suite drives the
// exact algorithm the refill applies. Model ids are case-sensitive, so the
// match is exact and case-sensitive; the first occurrence wins. An empty
// target never selects or inserts — the combo is left untouched rather than
// fabricating a selection the user never made.
OpenAiComboSelection PlanOpenAiComboSelection(
    const std::vector<std::pair<int, std::string>>& items,
    const std::string& target) {
    if (target.empty()) return {-1, false};
    for (const auto& [index, text] : items) {
        if (text == target) return {index, false};
    }
    return {items.empty() ? 0 : items.back().first + 1, true};
}

// REQ-051 (Symptom D): clears exactly the persisted OpenAI settings fields.
// The key pair (DPAPI blob + SHA-256 digest) is wiped TOGETHER: a half-cleared
// pair is what made WithUnprotectedKey refuse a valid key forever (REQ-050
// b6f98da contract). engine selection is untouched — OpenAiConfig carries no
// engine field. 261121_0001 U-H (contract C2): the reasoning effort is one of
// those settings, so a delete must clear it too — otherwise the next save would
// resurrect an effort the user just wiped along with the endpoint that
// advertised it.
void ClearOpenAiSettings(OpenAiConfig& cfg) {
    cfg.base_url.clear();
    cfg.model.clear();
    cfg.reasoning_effort.clear();
    cfg.api_key_dpapi.clear();
    cfg.api_key_sha256.clear();
    cfg.http_consent_given = false;
}

// REQ-050 (corrupt-pair recovery): headless integrity check of a persisted
// key pair — unprotects the DPAPI blob, re-hashes the cleartext, and compares
// against the persisted digest. The cleartext is zeroed before return; it is
// never logged. Returns false on ANY failure or mismatch, including an
// empty/missing digest, so a pair this app cannot vouch for never reaches the
// masked-placeholder reuse path (IDC_FETCH_BTN / IDOK). Namespace scope (not
// the anonymous block above) so the unit suite exercises the exact helper the
// dialog proc calls.
bool OpenAiKeyPairIntegrityOk(const OpenAiConfig& cfg) {
    if (cfg.api_key_dpapi.empty()) return false;
    std::string key;
    std::string digest;
    const bool ok = UnprotectOpenAiApiKey(cfg.api_key_dpapi, key) &&
                    OpenAiSha256Hex(key, digest) &&
                    digest == cfg.api_key_sha256;
    SecureZeroMemory(key.data(), key.size());
    return ok;
}

// ---- In-memory dialog template builder ----
// REQ-046 P4-3 (Tech Gate 필수-5): class declaration moved to
// openai_settings_window.hpp (public emebalachat symbol) so the unit suite can
// pin the template style bits without entering the modal loop. The method
// implementations stay here. Serializes a DLGTEMPLATE + DLGITEMTEMPLATEs into
// a byte buffer with correct 4-byte alignment (per the Win32 dialog-template
// contract).
void TemplateBuilder::Begin(std::wstring_view title, short w, short h, WORD itemCount) {
    // Pad to a 4-byte boundary before the (DWORD-aligned) DLGTEMPLATE.
    while (buf_.size() % 4 != 0) buf_.push_back(0);
    dtpl_ = buf_.size();
    // REQ-046 P4-3 (Rev2 §C, Tech Gate 권고-6): WS_VISIBLE makes the dialog
    // actually show (without it the dialog came up as a minimized/invisible
    // shell — the reported "최소화된 창" symptom); DS_CENTER centers it on the
    // owner screen; DS_SETFOREGROUND forces foreground so it does not open
    // behind other windows.
    EmitDword(WS_POPUP | WS_CAPTION | WS_SYSMENU | DS_SETFONT | DS_MODALFRAME |
              WS_VISIBLE | DS_CENTER | DS_SETFOREGROUND);
    EmitDword(0);                       // dwExtendedStyle
    // REQ-048 P2: cdit must follow dwExtendedStyle — the Win32 DLGTEMPLATE
    // contract orders the header style, dwExtendedStyle, cdit, x, y, cx, cy.
    // The pre-P2 layout emitted x,y,cx,cy first, so the loader read cx as the
    // item count and cdit as cy (an 8-DLU caption strip with zero parsed
    // items — the byte-level root cause of the device symptom "title + X
    // only, no input fields").
    EmitWord(itemCount);                // cdit
    EmitWord(0); EmitWord(0);           // x, y
    EmitWord(w); EmitWord(h);           // cx, cy
    EmitWord(0);                        // menu (none)
    EmitWord(0);                        // windowClass (none)
    EmitStr(title);
    EmitWord(9);                        // pointsize
    EmitStr(L"Segoe UI");
}

void TemplateBuilder::AddItem(DWORD style, short x, short y, short cx, short cy,
                              WORD id, WORD clsAtom, std::wstring_view text) {
    // Each DLGITEMTEMPLATE must be 4-byte aligned relative to the start
    // of the DLGTEMPLATE.
    while ((buf_.size() - dtpl_) % 4 != 0) buf_.push_back(0);
    EmitDword(style);
    EmitDword(0);                       // dwExtendedStyle
    EmitWord(x); EmitWord(y); EmitWord(cx); EmitWord(cy);
    EmitWord(id);
    // REQ-048 P2: the fixed DLGITEMTEMPLATE part ends at id (18 bytes total:
    // style 4 + exstyle 4 + x/y/cx/cy 8 + id 2); the class array follows
    // immediately. A leading 0xFFFF WORD marks the next WORD as a system-
    // class ordinal (0x0080..0x0085). The pre-P2 fake pad WORD after id and
    // the missing prefix desynced the parser walk, so every control after
    // the first was misparsed.
    EmitWord(0xFFFF);
    EmitWord(clsAtom);
    EmitStr(text);
    EmitWord(0);                        // extraData count = 0
}

const DLGTEMPLATE* TemplateBuilder::Get() const {
    return reinterpret_cast<const DLGTEMPLATE*>(buf_.data() + dtpl_);
}

// REQ-048 P2: whole-buffer byte count. For a freshly constructed builder
// dtpl_ == 0, so size() is exactly the serialized template length the test
// byte-walk consumes to.
size_t TemplateBuilder::size() const { return buf_.size(); }

void TemplateBuilder::EmitWord(WORD w) {
    buf_.push_back(static_cast<BYTE>(w & 0xFF));
    buf_.push_back(static_cast<BYTE>((w >> 8) & 0xFF));
}

void TemplateBuilder::EmitDword(DWORD d) { EmitWord(LOWORD(d)); EmitWord(HIWORD(d)); }

void TemplateBuilder::EmitStr(std::wstring_view s) {
    for (wchar_t ch : s) EmitWord(static_cast<WORD>(ch));
    EmitWord(0);
}

// REQ-048 P2: production item-set emission, split out of
// ShowOpenAiSettingsDialog so the unit suite serializes the exact bytes the
// dialog hands to DialogBoxIndirectParamW. The control IDs (IDC_*) live in
// the anonymous namespace above; a namespace-scope definition in this same
// TU can reference them. itemCount must match the AddItem calls below.
// 261122_0001 B-U3 (design-pick.md items 5 + 8a): the template is REBUILT in
// the binding B1 row order — profile row (NEW, top) -> 기본 URL -> API 키 ->
// masked 라벨 -> 모델 + [모델 목록 가져오기] -> 추론강도 -> 언어 선언 섹션
// (타이틀/리스트/힌트) -> 액션 행 ([설정 삭제]/OK/Cancel) — 16 -> 20 items
// (the 4 profile-row controls), shell 262x190 -> 396x208 DLU.
// GEOMETRY (design item 8a, OFFLINE measurement — runtime measured placement
// stays forbidden; the fixed DLU coords are the house invariant): the
// tools_tmp_261122_bu3/measure_labels utility walked ALL 89 UI-locale tables
// through the REAL I18n::Get strings under the template's dialog font (9 pt
// Segoe UI, GetTextExtentPoint32W, DLU = px*4/tmAveCharWidth) and the shell /
// columns are sized to the worst offender + margin in every locale:
//   * label column x=8 w=114 — worst label = OpenAiReasoningLabel @ ta 110
//     DLU (fits w-4);
//   * edit column x=130 w=354 — worst combo item =
//     OpenAiReasoningServerDefault @ bg 194 DLU (fits w-4) and the model combo
//     shares the row with the fetch button;
//   * fetch button w=126 — OpenAiFetchModels @ ml 118 DLU (+8 margin);
//   * profile save/delete buttons w=74/68 — OpenAiProfileSave @ ml 66 /
//     OpenAiProfileDelete @ ml 60 (+8 margin: both buttons are at their
//     measured minimum, so no width can be reclaimed from them);
//   * [설정 삭제] w=142 — OpenAiDeleteSettings @ ml 134 (+8 margin);
//   * OK w=64 (DialogOk @ ru 47 +8), Cancel w=70 (DialogCancel @ si 61 +8);
//   * masked label / declaration title / hint span x=8 w=476 (full width;
//     the hint greedily wraps to <= 2 lines — worst vi — and 2 lines fit
//     cy=18).
// 261122_0001 B-U6fix (design items 1 + 4c; the U6 89-locale hidden-window
// probe's single defect — 89 clip rows, all the closed profile picker): the
// profile picker's closed box was 108 DLU = 189 px, far below the 349 px the
// REALISTIC worst derived profile name measures at (a host at the 24-byte
// OpenAiHostAbbrev cap + " / " + the longest measured model id, 33 bytes —
// the measurement artifact's REALISTIC_WORST, re-measured in fix-D R1-10). The row's buttons
// were ALREADY at their measured minimum (74/68 = the widest locale + 8), so
// the only axis left is the shell: 396 -> 492 DLU, of which the profile combo
// takes 204 DLU. Measurement forced the growth (design item 1's escape hatch);
// every other row tracks the new content right edge (484) so no dead strip or
// floating OK/Cancel row is left behind. The combo was sized in the
// DS_SETFONT-faithful DLU base (7 px at 96 DPI, validated against the live
// dialog: 693 px client / 396 DLU in the U6 probe) rather than the legacy
// tmAveCharWidth base (6 px) the label pin uses, because the legacy base is
// 14% pessimistic and would cost 28 DLU of dialog width for no visual gain.
// The per-build GDI pin lives in tests/req048_template_tests.inc
// (TestOpenAiLabelFits), and the 89-locale hidden-window probe (U6) VERIFIED
// the same numbers against a live dialog in session 261122_0001 — PAST TENSE
// on purpose (fix-D, R1-06): the probe is untracked session scratch
// (tools_tmp_261122_bu6fix/, gitignored), not a repeatable control. The
// post-fix re-run measured a 3,560-row matrix (2 passes x 89 locales x 20
// controls) with 0 clips / 0 defects (u6fix_probe_run.log; methodology and
// the pre-fix finding in docs/261122_0001_session_openai-profiles-v01010/
// qa-report-bu6-render-probe.md). The REPEATABLE controls are the per-build
// GDI suite above plus the req048 byte/fit pins — the probe evidence is a
// session citation, never a standing gate.
void BuildOpenAiTemplate(TemplateBuilder& tb) {
    const DWORD LBL = WS_CHILD | WS_VISIBLE;
    const DWORD EDT = WS_CHILD | WS_VISIBLE | WS_BORDER | WS_TABSTOP;
    const DWORD COMBO = WS_CHILD | WS_VISIBLE | WS_BORDER | WS_TABSTOP | CBS_DROPDOWN;
    // 261121_0001 U-H: the reasoning picker is a CLOSED list (CBS_DROPDOWNLIST):
    // every item comes from PlanReasoningEffortItems, so a free-text leg could
    // only produce a value the model does not accept (a hard HTTP 400).
    // 261122_0001 B-U3: the profile picker is the same closed idiom — a
    // profile is PICKED from the library, never typed (U4 wires the list).
    // Styles: WS_CHILD|WS_VISIBLE|WS_BORDER|WS_TABSTOP = 0x50810000,
    // +CBS_DROPDOWNLIST (0x0003) = 0x50810003 (same idiom as the REQ-060 mode
    // combo).
    const DWORD COMBO_LIST = WS_CHILD | WS_VISIBLE | WS_BORDER | WS_TABSTOP |
                             CBS_DROPDOWNLIST;
    const DWORD BTN = WS_CHILD | WS_VISIBLE | WS_TABSTOP;
    // 261116_0003 P9c-1b: the declaration checklist's multi-select LISTBOX.
    // LBS_MULTIPLESEL is the standard Win32 multi-select idiom; LBS_NOTIFY +
    // LBS_HASSTRINGS accompany it. The list NEVER sorts: the listbox index IS
    // the row index of the unfiltered registry-order fold (a sorted list
    // would desync the IDOK fold), and the declaration's canonical form is
    // registry order. Styles:
    // WS_CHILD|WS_VISIBLE|WS_BORDER|WS_VSCROLL|WS_TABSTOP = 0x50A10000,
    // +LBS_HASSTRINGS(0x40) +LBS_MULTIPLESEL(0x08) +LBS_NOTIFY(0x01) =
    // 0x50A10049.
    const DWORD LIST = WS_CHILD | WS_VISIBLE | WS_BORDER | WS_VSCROLL |
                       WS_TABSTOP | LBS_HASSTRINGS | LBS_MULTIPLESEL | LBS_NOTIFY;
    const WORD STATIC_CLS = 0x0082;  // "STATIC"
    const WORD EDIT_CLS   = 0x0081;  // "EDIT"
    const WORD BTN_CLS    = 0x0080;  // "BUTTON"
    const WORD COMBO_CLS  = 0x0085;  // "COMBOBOX"
    const WORD LISTBOX_CLS = 0x0083; // "LISTBOX" (261116_0003 P9c-1b)

    // 261122_0001 B-U3 (B1 row 1): the profile row — label, closed picker,
    // [저장], [삭제]. The buttons are right-aligned to the content edge
    // (484 = shell 492 - 8) and the combo fills the gap; U4 gives the
    // buttons their behavior, the captions are i18n NOW.
    //
    // 261122_0001 B-U6fix (design item 3): the CLOSED-box display contract.
    // A CBS_DROPDOWNLIST renders the SELECTED item in its closed box and the
    // OS truncates whatever does not fit — that truncation is by design, never
    // a clip of content the user cannot reach. 261122_0001 fix-D (R1-06(b)):
    // the envelope contract, stated as IMPLEMENTED — the closed box (w=204 DLU
    // = 357 px at 96 DPI) fits every derived name UP TO THE MEASURED REALISTIC
    // WORST (a host at the 24-byte OpenAiHostAbbrev cap + " / " + the longest
    // measured model id, 349 px in this template's 9 pt Segoe UI per the
    // project's own measurement artifact; TestOpenAiLabelFits re-measures and
    // pins it on every build). LONGER names — the profile-name cap allows 96
    // bytes (480 px), and the localized ko name TEMPLATE measures 430 px —
    // truncate in the closed state BY DESIGN and are shown in full by the
    // OPENED list: RefillOpenAiProfileCombo always sizes that list to its
    // longest entry (CB_SETDROPPEDWIDTH), the same contract the model combo
    // relies on. Nothing is lost or mis-selected either way.
    tb.AddItem(LBL, 8, 6, 114, 9, IDC_PROFILE_LABEL, STATIC_CLS,
               I18n::Get(StringId::OpenAiProfileLabel));
    // h=64 is the dropdown extent (the closed box is ~12 DLU), the same
    // convention as IDC_MODEL_COMBO; the popup list is its own window, so it
    // opens upward when the dialog edge leaves no room below.
    tb.AddItem(COMBO_LIST, 130, 5, 204, 64, IDC_PROFILE_COMBO, COMBO_CLS, L"");
    tb.AddItem(BTN, 338, 5, 74, 12, IDC_PROFILE_SAVE_BTN, BTN_CLS,
               I18n::Get(StringId::OpenAiProfileSave));
    tb.AddItem(BTN, 416, 5, 68, 12, IDC_PROFILE_DEL_BTN, BTN_CLS,
               I18n::Get(StringId::OpenAiProfileDelete));

    // B1 row 2: 기본 URL.
    tb.AddItem(LBL, 8, 22, 114, 9, IDC_STATIC_BASE, STATIC_CLS,
               I18n::Get(StringId::OpenAiBaseUrlLabel));
    // REQ-050 (single-line edit limits): single-line EDITs without
    // ES_AUTOHSCROLL reject input beyond their visible width (device-confirmed
    // on the HF add dialog's URL edit, same latent hazard here) — base URLs
    // and API keys are routinely longer than the edit, so both scroll.
    tb.AddItem(EDT | ES_AUTOHSCROLL, 130, 21, 354, 12, IDC_BASE_URL, EDIT_CLS, L"");

    // B1 row 3: API 키.
    tb.AddItem(LBL, 8, 38, 114, 9, IDC_STATIC_KEY, STATIC_CLS,
               I18n::Get(StringId::OpenAiApiKeyLabel));
    tb.AddItem(EDT | ES_AUTOHSCROLL | ES_PASSWORD, 130, 37, 354, 12, IDC_API_KEY,
               EDIT_CLS, L"");

    // B1 row 4: the masked-read-back 라벨. Set at WM_INITDIALOG from
    // StringId::OpenAiKeyMasked (the key itself lands in the password edit
    // above); spans the full content width like the declaration lines below.
    tb.AddItem(LBL, 8, 54, 476, 9, IDC_MASKED_LABEL, STATIC_CLS, L"");

    // B1 row 5: 모델 + [모델 목록 가져오기]. The fetch button is right-aligned
    // (w=126 = the widest locale, ml, + 8) and the combo fills the gap; a
    // hand-typed id longer than the combo scrolls (CBS_DROPDOWN's edit leg).
    tb.AddItem(LBL, 8, 70, 114, 9, IDC_STATIC_MODEL, STATIC_CLS,
               I18n::Get(StringId::OpenAiModelLabel));
    tb.AddItem(COMBO, 130, 69, 224, 64, IDC_MODEL_COMBO, COMBO_CLS, L"");
    tb.AddItem(BTN, 358, 69, 126, 12, IDC_FETCH_BTN, BTN_CLS,
               I18n::Get(StringId::OpenAiFetchModels));

    // B1 row 6: 추론강도. The combo is a CLOSED list whose widest ITEM is the
    // localized server-default label (bg 194 DLU < 354-4), so no locale
    // clips the closed box.
    tb.AddItem(LBL, 8, 86, 114, 9, IDC_REASONING_LABEL, STATIC_CLS,
               I18n::Get(StringId::OpenAiReasoningLabel));
    tb.AddItem(COMBO_LIST, 130, 85, 354, 64, IDC_REASONING_COMBO, COMBO_CLS, L"");

    // 261128_0001 (T14): the OpenAI temperature row — Auto (server default)
    // vs Custom. The mode combo picks the state; the value edit is enabled
    // only on Custom; the warning line (reasoning-model caution) shows only
    // on Custom. Everything below shifted +28 DLU; shell 208 -> 236.
    tb.AddItem(LBL, 8, 101, 114, 9, IDC_TEMP_LABEL, STATIC_CLS,
               I18n::Get(StringId::OpenAiSendTemperature));
    tb.AddItem(COMBO_LIST, 130, 99, 160, 64, IDC_TEMP_MODE, COMBO_CLS, L"");
    tb.AddItem(EDT | ES_AUTOHSCROLL, 296, 98, 60, 12, IDC_TEMP_VALUE, EDIT_CLS, L"");
    tb.AddItem(LBL, 8, 113, 476, 9, IDC_TEMP_WARN, STATIC_CLS, L"");

    // B1 row 7: the 언어 선언 섹션 (261116_0003 P9c-1b) — the title, ONE
    // multi-select LISTBOX of every OpenAI-capable language (display name),
    // and the fail-open hint line. The hint wraps to at most two lines in
    // every locale (offline-measured; worst ta fills 616 DLU, so the grown
    // 476-DLU static holds it in two lines with room to spare) and two lines
    // fit cy=18.
    tb.AddItem(LBL, 8, 126, 476, 9, IDC_DECLARE_TITLE, STATIC_CLS,
               I18n::Get(StringId::OpenAiDeclaredTitle));
    tb.AddItem(LIST, 8, 137, 476, 52, IDC_DECLARE_LIST, LISTBOX_CLS, L"");
    tb.AddItem(LBL, 8, 192, 476, 18, IDC_DECLARE_HINT, STATIC_CLS,
               I18n::Get(StringId::OpenAiDeclaredHint));

    // B1 row 8: the 액션 행. REQ-051 (Symptom D): the [설정 삭제] button owns
    // the bottom-LEFT corner, far from OK/Cancel — a destructive action gets
    // its own corner so it cannot be hit by muscle memory aiming at OK.
    // w=142 = the widest locale (ml 134) + 8; OK/Cancel are right-aligned
    // (Cancel w=70 = si 61 + 8; OK keeps 64).
    tb.AddItem(BTN, 8, 214, 142, 13, IDC_DELETE_BTN, BTN_CLS,
               I18n::Get(StringId::OpenAiDeleteSettings));
    // REQ-050: OK/Cancel are real i18n strings (StringId::DialogOk /
    // DialogCancel), not hardcoded English — the locale tables carry the
    // conventional native button label for each locale.
    tb.AddItem(BTN | BS_DEFPUSHBUTTON, 346, 214, 64, 13, IDOK, BTN_CLS,
               I18n::Get(StringId::DialogOk));
    tb.AddItem(BTN, 414, 214, 70, 13, IDCANCEL, BTN_CLS,
               I18n::Get(StringId::DialogCancel));
}

OpenAiSettingsOutcome ShowOpenAiSettingsDialogEx(HWND parent, OpenAiConfig& cfg,
                                                 OpenAiDeclaredLanguagesFold& declaration,
                                                 OpenAiProfilesFold& profiles,
                                                 std::string* http_consent_origin,
                                                 const OpenAiProfilePromptContext& prompt_context) {
    // 261116_0003 P9c-1c: `declaration` starts cleared on every entry so a
    // caller that never reaches IDOK (Cancel, [삭제], a failed dialog creation)
    // reads edited=false and an empty set - the "nothing to adopt" contract.
    declaration.edited = false;
    declaration.declared_languages.clear();
    OpenAiDialogState st{};
    st.cfg = &cfg;
    // V10F-R1 F-17: hand the consent-origin channel to the dialog proc (the
    // proc sees only the state, never ShowOpenAiSettingsDialogEx's locals).
    st.consent_origin_channel = http_consent_origin;
    st.prompt_context = prompt_context;
    // 261122_0001 B-U4 (design-pick item 9.1): seed the dialog's WORKING library
    // copy from the fold's INPUT half. A deep copy, deliberately not a move: a
    // caller that hands its live vector over and then cancels must still have
    // its library intact. `edited` starts false and the fold's vector is left
    // alone on entry, so "not edited" always means "the caller's vector is
    // still the truth" (see OpenAiProfilesFold in the header).
    st.profiles = profiles.profiles;
    profiles.edited = false;

    const std::wstring title = I18n::Get(StringId::OpenAiSettingsTitle);
    TemplateBuilder tb;
    // REQ-051: 16 items — the REQ-051 delete button joined the 10-control
    // REQ-048 P2 template, 261116_0003 P9c-1b added the 3-control declaration
    // checklist section (shell 262x130 -> 262x174 DLU), and 261121_0001 U-H
    // added the 2-control reasoning-effort row (shell 262x174 -> 262x190 DLU).
    // 261122_0001 B-U3 (design-pick.md items 5 + 8a): the template is rebuilt
    // in the B1 row order with the 4-control profile row on top (16 -> 20
    // items), and the OFFLINE-measured 89-locale geometry (worst offender +
    // margin) grows the shell to 396x208 DLU — see BuildOpenAiTemplate.
    // 261122_0001 B-U6fix (design items 1 + 4c): the U6 hidden-window probe
    // found the one remaining defect — the closed profile picker (108 DLU) could
    // not show a realistic derived profile name (349 px = the measured worst
    // pair) in ANY of the 89 locales. The row's buttons were already at their
    // measured minimum, so the shell grows 396 -> 492 DLU and the profile
    // combo takes 204 DLU; every other row re-anchors to the new content
    // right edge (484). See BuildOpenAiTemplate for the full measurement
    // trail.
    tb.Begin(title, 492, 236, /*itemCount=*/24);
    BuildOpenAiTemplate(tb);

    const INT_PTR rc = ::DialogBoxIndirectParamW(
        ::GetModuleHandleW(nullptr), tb.Get(), parent, OpenAiSettingsProc,
        reinterpret_cast<LPARAM>(&st));
    // R1-9 teardown sweep (after the modal loop): a worker that passed the
    // liveness check just before WM_DESTROY flipped the flag may have enqueued
    // after the in-dialog drain ran, and its wake-up has no live receiver any
    // more. Discard it here so no instance leaves a payload behind; anything
    // that races THIS sweep is caught by the next instance's WM_INITDIALOG
    // drain (the accepted bounded trade-off of not joining a detached worker).
    DrainOpenAiFetchQueue();
    // 261116_0003 P9c-1c: hand the fold out. `edited` is true only when IDOK
    // read the checklist, so a Cancel/[삭제] outcome always reports "nothing
    // to adopt" and the caller can leave a live declaration alone.
    declaration.edited = st.declaration_edited;
    declaration.declared_languages = st.declared_out;
    // REQ-051 (Symptom D): the [삭제] button persisted the cleared block
    // itself and ended with a NON-IDOK code; report it distinctly so the
    // caller never routes a deletion through the save/switch (engine-flip)
    // path. Deleted wins over saved (the button ends the dialog immediately,
    // so the two can never co-occur).
    if (st.deleted) return OpenAiSettingsOutcome::kDeleted;
    const bool saved = st.saved && rc == IDOK;
    // 261122_0001 B-U4 (design items 9.6/9.7/9.8): the staged profile library
    // rides out on the IDOK path ONLY. Cancel, a failed dialog creation and the
    // REQ-051 [설정 삭제] path all leave `edited` false — the [설정 삭제] path
    // returned above, and its staged profile edits die with it (the caller keeps
    // its stored library). On IDOK the caller adopts the vector wholesale and
    // persists it through its own single SaveToFile.
    profiles.edited = saved && st.profiles_edited;
    if (profiles.edited) {
        profiles.profiles = std::move(st.profiles);
    }
    return saved ? OpenAiSettingsOutcome::kSaved : OpenAiSettingsOutcome::kCancelled;
}

OpenAiSettingsOutcome ShowOpenAiSettingsDialogEx(HWND parent, OpenAiConfig& cfg,
                                                 OpenAiDeclaredLanguagesFold& declaration) {
    // 261116_0003 P9c-1c: declaration-only callers keep their exact contract.
    // 261122_0001 B-U4: the profile row is still usable inside this dialog (it
    // edits the local working copy), but with no library to hand out the edits
    // are discarded on return — a caller that needs them persisted must use the
    // library-aware overload above.
    // 261122_0001 fix-D (R1-13/e): DEPRECATED FOR PROFILES — this overload has
    // no live caller (main.cpp uses the library-aware entry) and it can never
    // carry staged profile edits out; kept only so the outcome-only contract
    // survives. No behavior change. V10F-R1 F-17: no consent-origin channel
    // either (the dialog seeds from the persisted file itself).
    OpenAiProfilesFold profiles;
    return ShowOpenAiSettingsDialogEx(parent, cfg, declaration, profiles, nullptr);
}

OpenAiSettingsOutcome ShowOpenAiSettingsDialogEx(HWND parent, OpenAiConfig& cfg) {
    // 261116_0003 P9c-1c: outcome-only callers keep their exact contract. The
    // declaration is folded by IDOK but discarded here (there is no config to
    // apply it to), so a caller that needs the declaration persisted must use
    // the declaration-aware overload above.
    OpenAiDeclaredLanguagesFold declaration;
    return ShowOpenAiSettingsDialogEx(parent, cfg, declaration);
}

bool ShowOpenAiSettingsDialog(HWND parent, OpenAiConfig& cfg) {
    // REQ-051 (Symptom D): pre-REQ-051 callers keep their exact contract —
    // only the kSaved outcome reads as true (kDeleted arrives as false, i.e.
    // cancel semantics: engine untouched, no save/switch side effects).
    return ShowOpenAiSettingsDialogEx(parent, cfg) == OpenAiSettingsOutcome::kSaved;
}

// ---- 261203_0001 SP-3b: exported seams (header contracts) ----------------

// The editor's shared create core (declaration near the form bridges above).
// The state is COPIED into g_sp_ed at WM_INITDIALOG (the g_prompt posture), so
// both callers may pass stack addresses that live for the dialog's lifetime.
// Modal (DialogBox loop) or modeless-hidden — see the header contracts.
HWND CreateOpenAiProfilePromptEditorImpl(HWND parent, const std::wstring& title,
                                         const SystemPromptScopeState& seed,
                                         SystemPromptScopeState* out_state,
                                         bool* out_applied, bool modeless,
                                         const OpenAiProfilePromptContext& context) {
    // One editor at a time (the g_prompt posture): a second create — the
    // headless suite asking for the HWND the prompt button already opened —
    // returns the live instance instead of stacking dialogs.
    if (g_sp_ed.hwnd != nullptr && ::IsWindow(g_sp_ed.hwnd)) {
        return g_sp_ed.hwnd;
    }
    OpenAiPromptEditorState st;
    st.seed = seed;
    st.out_state = out_state;
    st.out_applied = out_applied;
    st.parent = parent;
    st.modeless = modeless;
    st.context = context;
    // 261205_0002 fix round 1 (R1-01): a context without a live config gets an
    // EMPTY in-memory bank (created here once) — never a read of the user's
    // saved config file. Bank persistence then requires the caller's explicit
    // save_config writer (see SpPromptPresetPersist).
    // 261205_0002 fix round 2 (R2-08): an editor-owned empty config can never
    // be paired with a caller writer — a writer is honored ONLY with a
    // non-null live config, and this branch fails closed by dropping it, so
    // Save/Clear can not persist defaults over the caller's document.
    if (context.config == nullptr) {
        st.owned_config = std::make_unique<AppConfig>();
        st.context.config = st.owned_config.get();
        st.context.save_config = nullptr;
    }
    st.draft = seed;
    TemplateBuilder tb;
    tb.Begin(title, kSpEditorWidthDlu, kSpEditorHeightDlu,
             /*itemCount=*/kIdSpEditorItemCount);
    BuildOpenAiProfilePromptEditorTemplate(tb);
    if (modeless) {
        HWND dlg = ::CreateDialogIndirectParamW(::GetModuleHandleW(nullptr), tb.Get(),
                                                parent, OpenAiProfilePromptEditorProc,
                                                reinterpret_cast<LPARAM>(&st));
        if (dlg != nullptr) {
            ::ShowWindow(dlg, SW_HIDE); // hidden immediately (zero screen intrusion)
        }
        return dlg;
    }
    return reinterpret_cast<HWND>(static_cast<INT_PTR>(::DialogBoxIndirectParamW(
        ::GetModuleHandleW(nullptr), tb.Get(), parent, OpenAiProfilePromptEditorProc,
        reinterpret_cast<LPARAM>(&st))));
}

bool ShowOpenAiProfilePromptEditor(HWND parent, const std::wstring& title,
                                   const SystemPromptScopeState& seed,
                                   SystemPromptScopeState& out_state,
                                   const OpenAiProfilePromptContext& context) {
    // Modal (the nested DialogBox loop). The impl writes `out_state` only on
    // [확인], so the caller's reference stays untouched on cancel.
    const INT_PTR rc = reinterpret_cast<INT_PTR>(CreateOpenAiProfilePromptEditorImpl(
        parent, title, seed, &out_state, nullptr, /*modeless=*/false, context));
    return rc == IDOK;
}

HWND CreateOpenAiProfilePromptEditorForTest(const std::wstring& title,
                                            const SystemPromptScopeState& seed,
                                            SystemPromptScopeState* out_state,
                                            bool* out_applied, HWND parent,
                                            const OpenAiProfilePromptContext& context) {
    // Modeless + hidden immediately (the CreateSystemPromptEditorForTest
    // posture: no owner activation, never shown). Pass a hidden `parent` so a
    // WS_VISIBLE template style cannot surface the window.
    return CreateOpenAiProfilePromptEditorImpl(parent, title, seed, out_state, out_applied,
                                               /*modeless=*/true, context);
}

void CloseOpenAiProfilePromptEditorForTest() {
    if (g_sp_ed.hwnd != nullptr && ::IsWindow(g_sp_ed.hwnd)) {
        ::DestroyWindow(g_sp_ed.hwnd);
    }
    g_sp_ed.hwnd = nullptr;
}

void SetOpenAiConfirmFnForTest(OpenAiConfirmFn fn) { OpenAiConfirmFnSlot() = fn; }

// 261205_0002 fix round 2 (R2-10): test seam — drives one preset slot verb
// (0=Load, 1=Save, 2=Clear) with an ARBITRARY slot. The production
// WM_COMMAND loop is bounded to 0..2 and can never pass one, so the
// negative/>2 range guard on SpPromptPresetLoad/Save/Clear is pinned through
// this seam. Forward-declared by the suite only; no public header export.
void SpPromptPresetSlotVerbForTest(HWND dlg, int verb, int slot) {
    if (dlg == nullptr) return;
    if (verb == 0) {
        SpPromptPresetLoad(dlg, slot);
    } else if (verb == 1) {
        SpPromptPresetSave(dlg, slot);
    } else if (verb == 2) {
        SpPromptPresetClear(dlg, slot);
    }
}

// The headless dialog instance's state holder (freed by Close). File-static
// pointers — one test instance at a time, GUI thread only, the modal dialog's
// single-instance rule mirrored. The fold slots keep the CALLER's fold
// addresses so Close can hand the staged state out exactly the way the modal
// return path does.
OpenAiDialogState*& OpenAiTestStateSlot() {
    static OpenAiDialogState* state = nullptr;
    return state;
}

HWND& OpenAiTestHwndSlot() {
    static HWND hwnd = nullptr;
    return hwnd;
}

OpenAiProfilesFold*& OpenAiTestProfilesFoldSlot() {
    static OpenAiProfilesFold* fold = nullptr;
    return fold;
}

OpenAiDeclaredLanguagesFold*& OpenAiTestDeclFoldSlot() {
    static OpenAiDeclaredLanguagesFold* fold = nullptr;
    return fold;
}

HWND CreateOpenAiSettingsDialogForTest(HWND parent, OpenAiConfig& cfg,
                                       OpenAiDeclaredLanguagesFold& declaration,
                                       OpenAiProfilesFold& profiles,
                                       std::string* http_consent_origin,
                                       const OpenAiProfilePromptContext& prompt_context) {
    CloseOpenAiSettingsDialogForTest();
    // The exact fold setup of ShowOpenAiSettingsDialogEx (entry contract),
    // plus the headless flag: the prompt button then opens its editor
    // MODELESS-hidden instead of entering the nested modal loop.
    declaration.edited = false;
    declaration.declared_languages.clear();
    OpenAiDialogState* st = new OpenAiDialogState{};
    st->cfg = &cfg;
    st->consent_origin_channel = http_consent_origin;
    st->prompt_context = prompt_context;
    st->profiles = profiles.profiles;
    st->test_modeless = true;
    profiles.edited = false;
    TemplateBuilder tb;
    tb.Begin(I18n::Get(StringId::OpenAiSettingsTitle), 492, 236, /*itemCount=*/24);
    BuildOpenAiTemplate(tb);
    HWND dlg = ::CreateDialogIndirectParamW(::GetModuleHandleW(nullptr), tb.Get(), parent,
                                            OpenAiSettingsProc, reinterpret_cast<LPARAM>(st));
    if (dlg == nullptr) {
        delete st;
        return nullptr;
    }
    ::ShowWindow(dlg, SW_HIDE); // hidden immediately (zero screen intrusion)
    st->hwnd = dlg;
    OpenAiTestStateSlot() = st;
    OpenAiTestHwndSlot() = dlg;
    OpenAiTestProfilesFoldSlot() = &profiles;
    OpenAiTestDeclFoldSlot() = &declaration;
    return dlg;
}

void CloseOpenAiSettingsDialogForTest() {
    if (OpenAiTestHwndSlot() != nullptr && ::IsWindow(OpenAiTestHwndSlot())) {
        ::DestroyWindow(OpenAiTestHwndSlot());
    }
    OpenAiTestHwndSlot() = nullptr;
    OpenAiDialogState* st = OpenAiTestStateSlot();
    OpenAiTestStateSlot() = nullptr;
    OpenAiProfilesFold* profiles = OpenAiTestProfilesFoldSlot();
    OpenAiTestProfilesFoldSlot() = nullptr;
    OpenAiDeclaredLanguagesFold* declaration = OpenAiTestDeclFoldSlot();
    OpenAiTestDeclFoldSlot() = nullptr;
    if (st == nullptr) return;
    // The staged-library hand-out, mirroring the modal return path: what
    // [저장]/[프로필 삭제] staged rides out through the caller's fold (the
    // IDOK-saved gate itself is the modal contract, pinned by the pure suite).
    // Tests read the folds AFTER this call.
    if (profiles != nullptr) {
        profiles->edited = st->profiles_edited;
        if (st->profiles_edited) {
            profiles->profiles = std::move(st->profiles);
        }
    }
    if (declaration != nullptr) {
        declaration->edited = st->declaration_edited;
        declaration->declared_languages = st->declared_out;
    }
    delete st;
}

} // namespace emebalachat
