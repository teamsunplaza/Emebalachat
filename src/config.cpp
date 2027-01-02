#include "config.hpp"
#include "config_internal.hpp"

#include "diag_logger.hpp" // R1-13: shape-only line when a malformed config is preserved
#include "i18n.hpp"
#include "unicode_utils.hpp"
// 261116_0003 P9a (plan §3 D5): stage 1 of the user-language code ladder is the
// generated alias matrix's exact-match search (SearchLanguages/FoldLanguageAliasText).
#include "language_alias.hpp"
// 261116_0003 P9a (plan §3 D5/D6): the script vocabulary (kScriptMask* +
// ScriptMaskOfText/ScriptMaskForLanguageCode) is REUSED here rather than copied
// a third time. win32_input.hpp is STL+windows.h+smart_bypass only (no config
// dependency, no link dependency: smart_bypass/unicode_utils are already in
// Emebalachat_core), and its masks are the app's single script-bit definition
// that the ws2 suite pins against engine_core.
#include "win32_input.hpp"
// 261205_0002: the served built-in identity is shared with engine.cpp; this
// header is the existing Chat-side re-export and adds no llama dependency.
#include "engine_host_protocol.hpp"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cmath>
#include <cstdio> // 261116_0003 P9b-3: std::snprintf for the probe's ISO-8601 UTC stamp
#include <cstdlib> // 261205_0002 R3-06: std::abort for the closed-enum unreachable arm
#include <deque>  // 261116_0003 P9c-1a: the append-only filtered-view cache
#include <mutex>
#include <windows.h>

namespace emebalachat {

using config_detail::CapOpenAiConfigField;
using config_detail::CapUserLanguageField;
using config_detail::ClampOpenAiTemperature;
using config_detail::CleanUserLanguageField;
using config_detail::kOpenAiMigrationNameTemplate;
using config_detail::MakeSystemPromptScopeState;
using config_detail::SanitizeUserLanguageField;
using config_detail::TrimAsciiSpaceView;
using config_detail::UnboundAppConfigFallback;


namespace {

// REF-3.1 (session 260910_0006 T2): the former file-local EqualsIgnoreCase
// (std::tolower(static_cast<unsigned char>(c)) idiom) is replaced at every
// call site below by the shared EqualsIgnoreCaseAscii<char> template in
// unicode_utils.hpp. Equivalent under this project's default "C" CRT locale
// (no setlocale call exists in src/): tolower mapped only 'A'-'Z' there,
// exactly the template's +32 fold; high bytes (>= 0x80) pass through both
// unchanged and compare byte-for-byte. 270102 E4-B: the 108-row registry and
// its lookups moved to the engine repo's src/language_core.cpp, which carries
// the same note; the remaining call sites here are the view/canonicalization
// filters.

// 261205_0002: Hy-MT2's official 38-target table, in the pre-U7a registry order
// (261116_0003 P2/P3). This is a model capability, not a second menu filter:
// both GetLanguagesForEngine and LocalPairReliable ask the same predicate.
constexpr std::string_view kHyMt2OfficialCodes[] = {
    "EN", "KO", "VI", "ZH-CN", "ZH-TW", "JA", "ES", "FR", "DE", "RU",
    "TH", "AR", "PT", "IT", "ID", "MS", "FIL", "KM", "HI", "BN", "TR",
    "PL", "NL", "UK", "FA", "UR", "HE", "CS", "MY", "GU", "TE", "MR",
    "TA", "BO", "KK", "MN", "UG", "YUE"
};
static_assert(std::size(kHyMt2OfficialCodes) == 38);

// ---- 261116_0003 P9c-1a: the OpenAI declared-language VIEW FILTER ----------
//
// One piece of process state, published by exactly two callers in the config TUs (the
// load path and AppConfig::SetOpenAiDeclaredLanguages) through
// PublishOpenAiDeclaredLanguages, and read by ONE authority:
// GetLanguagesForEngine. Every menu surface reaches the filter through that
// function (the tray's four language menus and the tooltip's two dropdowns
// through BuildLanguageMenuView, the search picker's pool directly, and the
// Ctrl+F9 cycle set through CycleTargetLanguage), so no surface can re-filter
// and the six surfaces plus the picker cannot drift.
//
// Threading: `mutex` guards the whole state. The FILTERED VIEWS are cached
// append-only in a deque and keyed by (generation, include_auto); a deque never
// invalidates references to its elements on push_back, so a caller that already
// holds a view reference (a menu built before a declaration change) keeps a
// valid row list for the process lifetime. Old generations are never freed on
// purpose: the alternative (replacing the cached vectors in place) would free a
// list some other thread may still be reading.
struct OpenAiDeclaredLanguageState {
    struct CachedView {
        std::uint64_t generation = 0;
        bool include_auto = false;
        std::vector<const LanguageInfo*> rows;
    };
    std::mutex mutex;
    std::uint64_t generation = 0;
    std::vector<std::string> codes; // canonical, registry order (publish sanitizes)
    std::deque<CachedView> views;   // append-only; see the threading note above
};

OpenAiDeclaredLanguageState& OpenAiDeclaredLanguageSnapshot() {
    static OpenAiDeclaredLanguageState state;
    return state;
}

bool IsOpenAiLanguageDeclaredLocked(const OpenAiDeclaredLanguageState& state,
                                    std::string_view code) {
    for (const std::string& declared : state.codes) {
        if (EqualsIgnoreCaseAscii<char>(declared, code)) {
            return true;
        }
    }
    return false;
}

// The single filter point. An EMPTY declaration returns `base` itself, so the
// pre-P9c behavior is not merely equivalent but pointer-identical. AUTO is
// always kept: it is a source-only marker, not a language the endpoint can be
// asked to serve, so a declaration never takes auto-detect out of a source menu.
const std::vector<const LanguageInfo*>& FilterOpenAiViewForDeclaration(
    const std::vector<const LanguageInfo*>& base, bool include_auto) {
    OpenAiDeclaredLanguageState& state = OpenAiDeclaredLanguageSnapshot();
    std::lock_guard<std::mutex> lock(state.mutex);
    if (state.codes.empty()) {
        return base; // NOT DECLARED: the full generous set, unchanged
    }
    for (auto it = state.views.rbegin(); it != state.views.rend(); ++it) {
        if (it->generation == state.generation && it->include_auto == include_auto) {
            return it->rows;
        }
    }
    OpenAiDeclaredLanguageState::CachedView view;
    view.generation = state.generation;
    view.include_auto = include_auto;
    view.rows.reserve(base.size());
    for (const LanguageInfo* row : base) {
        if (row == nullptr) {
            continue;
        }
        if (row->code == "AUTO" || IsOpenAiLanguageDeclaredLocked(state, row->code)) {
            view.rows.push_back(row);
        }
    }
    state.views.push_back(std::move(view));
    return state.views.back().rows;
}

// ---- 261205_0002: served built-in model language snapshot ------------------
//
// engine.cpp publishes the language capability derived from the shared
// ChooseServedBuiltinModel result and the typed built-in identity whenever it
// refreshes the active engine. Readers here never inspect model files, so
// menus/pickers stay cheap after publication. Unknown or Legacy selects the
// narrow 38-target view; every other combination selects the full 102-target
// view, so FamilyOnly follows its independently resolved choice and genuine
// Absent is not the only 102-target case.
struct BuiltinLanguageState {
    std::mutex mutex;
    BuiltinLanguageModel model = BuiltinLanguageModel::Mt3;
};

BuiltinLanguageState& BuiltinLanguageSnapshot() {
    static BuiltinLanguageState state;
    return state;
}

bool IsHyMt2OfficialCode(std::string_view code) {
    for (const std::string_view official : kHyMt2OfficialCodes) {
        if (EqualsIgnoreCaseAscii<char>(official, code)) return true;
    }
    return false;
}

} // namespace

void PublishBuiltinLanguageModel(BuiltinLanguageModel model) {
    BuiltinLanguageState& state = BuiltinLanguageSnapshot();
    std::lock_guard<std::mutex> lock(state.mutex);
    state.model = model;
}

BuiltinLanguageModel BuiltinLanguageModelSnapshot() {
    BuiltinLanguageState& state = BuiltinLanguageSnapshot();
    std::lock_guard<std::mutex> lock(state.mutex);
    return state.model;
}


// ---- 261203_0001 SP-1 (exported pure helpers + the shared pair parser) -----

SystemPromptMode SystemPromptModeFromToken(std::string_view token) {
    if (EqualsIgnoreCaseAscii<char>(token, "custom")) {
        return SystemPromptMode::Custom;
    }
    if (EqualsIgnoreCaseAscii<char>(token, "builtin")) {
        return SystemPromptMode::Builtin;
    }
    return SystemPromptMode::Inherit;
}

std::string SystemPromptModeToken(SystemPromptMode mode) {
    switch (mode) {
        case SystemPromptMode::Custom:
        case SystemPromptMode::Empty:
            // Empty is custom + "" on the wire: the override token alone
            // cannot express it, the payload does.
            return "custom";
        case SystemPromptMode::Builtin:
            return "builtin";
        case SystemPromptMode::Inherit:
        case SystemPromptMode::Invalid:
            break; // the key is omitted entirely; Invalid refuses saves
    }
    return {};
}


SystemPromptScopeState ResolveOpenAiSystemPrompt(const SystemPromptScopeState& profile,
                                                 const SystemPromptScopeState& global,
                                                 const SystemPromptScopeState& common) {
    // Active-profile pair -> openai global pair -> common pair -> Inherit
    // (the caller then uses the engine's built-in prompt). The first non-
    // inherit scope wins verbatim; resolution is TOTAL — an all-inherit
    // chain returns Inherit, never a guess, so a malformed load cannot
    // fabricate a prompt.
    // Invalid is a real scope state, not absence: preserve it so callers refuse
    // the request instead of falling through to another scope's prompt.
    if (profile.mode != SystemPromptMode::Inherit) {
        return profile;
    }
    if (global.mode != SystemPromptMode::Inherit) {
        return global;
    }
    if (common.mode != SystemPromptMode::Inherit) {
        return common;
    }
    return {};
}

SystemPromptScopeState ResolveLocalSystemPrompt(const SystemPromptScopeState& scope,
                                                const SystemPromptScopeState& common) {
    // Local (built-in Hy-MT) and user-GGUF routes share one chain shape:
    // the route's own pair -> the common pair -> Inherit (no system message).
    if (scope.mode != SystemPromptMode::Inherit) {
        return scope;
    }
    if (common.mode != SystemPromptMode::Inherit) {
        return common;
    }
    return {};
}

// 261116_0003 P2 (plan §4): engine-filtered registry views. The eight base
// views (4 engines x with/without AUTO) are built ONCE from the immutable global
// registry and hold POINTERS at its rows (stable for the process lifetime —
// kAllLanguages is const after init, so no view can dangle). LanguageEngine::
// Auto resolves to the HyMt2 view: auto prefers local (plan §4 "Routing").
// 261205_0002: Legacy adds one append-only cached 38-target local view.
const std::vector<const LanguageInfo*>& GetLanguagesForEngine(LanguageEngine engine,
                                                              bool include_auto) {
    auto build = [](std::uint32_t bit, bool with_auto) {
        std::vector<const LanguageInfo*> out;
        out.reserve(kAllLanguages.size());
        for (const LanguageInfo& lang : kAllLanguages) {
            if ((lang.engine_mask & bit) == 0) {
                continue;
            }
            if (!with_auto && lang.code == "AUTO") {
                continue;
            }
            out.push_back(&lang);
        }
        return out;
    };
    static const std::vector<const LanguageInfo*> kHyMt2Auto = build(kLangHyMt2, true);
    static const std::vector<const LanguageInfo*> kHyMt2Targets = build(kLangHyMt2, false);
    static const std::vector<const LanguageInfo*> kHyMt2LegacyTargets = [] {
        std::vector<const LanguageInfo*> out;
        out.reserve(std::size(kHyMt2OfficialCodes));
        for (const LanguageInfo& lang : kAllLanguages) {
            if (IsHyMt2OfficialCode(lang.code)) out.push_back(&lang);
        }
        return out;
    }();
    static const std::vector<const LanguageInfo*> kGoogleAuto = build(kLangGoogle, true);
    static const std::vector<const LanguageInfo*> kGoogleTargets = build(kLangGoogle, false);
    static const std::vector<const LanguageInfo*> kOpenAiAuto = build(kLangOpenAi, true);
    static const std::vector<const LanguageInfo*> kOpenAiTargets = build(kLangOpenAi, false);
    static const std::vector<const LanguageInfo*> kUserGgufAuto = build(kLangUserGguf, true);
    static const std::vector<const LanguageInfo*> kUserGgufTargets = build(kLangUserGguf, false);
    switch (engine) {
        case LanguageEngine::HyMt2:
        case LanguageEngine::Auto: {
            if (emebalachat::BuiltinLanguageModelSnapshot() == BuiltinLanguageModel::Mt2) {
                if (!include_auto) return kHyMt2LegacyTargets;
                static const std::vector<const LanguageInfo*> kHyMt2LegacyAuto = [] {
                    std::vector<const LanguageInfo*> out;
                    out.reserve(kHyMt2LegacyTargets.size() + 1);
                    out.push_back(&kAllLanguages.front());
                    out.insert(out.end(), kHyMt2LegacyTargets.begin(), kHyMt2LegacyTargets.end());
                    return out;
                }();
                return kHyMt2LegacyAuto;
            }
            return include_auto ? kHyMt2Auto : kHyMt2Targets;
        }
        case LanguageEngine::Google:
            return include_auto ? kGoogleAuto : kGoogleTargets;
        case LanguageEngine::OpenAi:
            // 261116_0003 P9c-1a: the ONE place the declared-language set
            // filters a registry view. Every menu surface, the search picker's
            // pool and the Ctrl+F9 cycle set reach this function, so the
            // declaration is honoured once and cannot drift per surface. An
            // empty (absent) declaration returns the static base view itself,
            // i.e. the pre-P9c byte-for-byte behavior.
            return FilterOpenAiViewForDeclaration(include_auto ? kOpenAiAuto : kOpenAiTargets,
                                                  include_auto);
        case LanguageEngine::UserGguf:
            return include_auto ? kUserGgufAuto : kUserGgufTargets;
    }
    std::abort(); // unreachable: the enum is closed
}

std::optional<std::string> ResolveEffectiveTarget(std::string_view detected_src,
                                                   std::string_view current_tgt,
                                                   bool user_explicit_target) {
    const std::string src_code = NormalizeLanguageCode(detected_src);
    const std::string tgt_code = NormalizeLanguageCode(current_tgt);
    if (tgt_code != src_code) {
        return std::nullopt;
    }
    // F2 (session 260908_0003, verify 220310 option (b)): a USER-EXPLICIT
    // target bypasses the pivot entirely. The ADR-A1-7 rank ladder exists to
    // stop stale AUTO defaults from producing a meaningless same-language
    // request (V6 KO->KO corruption); it must never overwrite a value the
    // user deliberately chose. Returning nullopt here means "keep the
    // original target" - the caller then runs the engine with src==tgt
    // (Google passthrough / local empty result), the exact semantics the
    // ADR-A1-7 rank-3 skip already established for EN-OS hosts.
    if (user_explicit_target) {
        return std::nullopt;
    }
    // ADR-A1-7 (session 260908_0002): language-neutral pivot. The former
    // `src_code == "EN" ? "Korean" : "English"` hardcoding privileged the
    // KO<->EN pair for every collision (a Vietnamese user dragging Vietnamese
    // text was always pivoted to English regardless of their OS language).
    // The neutral rule: (1) OS UI language when supported AND != src,
    // (2) English when src != EN, (3) no pivot (nullopt -> caller keeps the
    // original target). KO<->EN hosts keep their historical outcomes (KO OS +
    // KO src: step 1 skipped by sys==src, step 2 -> English == old behavior;
    // KO OS + EN src: step 1 -> Korean == old behavior). See ADR-A1-7
    // compatibility table; the only intended change is R7 (EN OS + EN src==tgt
    // now skips instead of pivoting to Korean).
    const std::string sys_code =
        NormalizeLanguageCode(I18n::GetSystemLanguageCode());
    if (!sys_code.empty() && sys_code != "AUTO" && sys_code != src_code) {
        if (const LanguageInfo* info = FindLanguageByCode(sys_code)) {
            return std::string(info->name_en); // 1st: OS language (!= src)
        }
    }
    if (src_code != "EN") {
        return std::string("English"); // 2nd: EN fallback (reliable pair side)
    }
    return std::nullopt; // 3rd: no meaningful alternative -> keep original tgt
}

// F3 (session 260908_0002, ADR-A1-2): single source-decision rule for the
// drag-family entry points. See config.hpp for the contract.
// NormalizeLanguageCode maps "Auto Detect"/"AUTO"/any unresolvable token to
// "AUTO", so a blank or garbage persisted value safely degrades to the
// caller's fallback instead of feeding the engine a meaningless source string.
std::string ResolveEffectiveSource(std::string_view persisted_src,
                                   std::string_view detected_or_fallback) {
    if (NormalizeLanguageCode(persisted_src) != "AUTO") {
        return std::string(persisted_src); // user-pinned: detection is ignored
    }
    return std::string(detected_or_fallback); // AUTO: explicit detected source
}

// 261108_0002 (WS3, v0.10.6): back-translation source ladder. See config.hpp
// for the contract; the four tiers are the same precedence the rest of the
// language surface uses (pinned source -> detection -> OS language -> the
// ADR-A1-7 neutral pivot), each one skipping the forward target so the card
// never asks for a src==tgt round trip.
std::string ResolveBackTranslationTarget(std::string_view type_source_language,
                                         std::string_view detected_source_language,
                                         std::string_view forward_target_language,
                                         std::string_view system_language_code) {
    const std::string fwd_tgt = NormalizeLanguageCode(forward_target_language);

    // Returns the name_en of `candidate` when it is a CONCRETE language that
    // differs from the forward target, else an empty string (tier skipped).
    // NormalizeLanguageCode maps "", "Auto Detect", "AUTO" and every
    // unresolvable token to "AUTO", so one test covers both the concrete-ness
    // and the case-insensitivity requirements.
    const auto concrete_other = [&fwd_tgt](std::string_view candidate) -> std::string {
        const std::string code = NormalizeLanguageCode(candidate);
        if (code == "AUTO" || code == fwd_tgt) {
            return {};
        }
        const LanguageInfo* info = FindLanguageByCode(code);
        return info ? info->name_en : std::string();
    };

    // 1. The user's PINNED typing source is ground truth (F3/ADR-A1-2).
    if (std::string tier = concrete_other(type_source_language); !tier.empty()) {
        return tier;
    }
    // 2. Per-request detection, while the pinned source is AUTO.
    if (std::string tier = concrete_other(detected_source_language); !tier.empty()) {
        return tier;
    }
    // 3. OS UI language (the ADR-A1-7 rank-1 pivot input).
    if (std::string tier = concrete_other(system_language_code); !tier.empty()) {
        return tier;
    }
    // 4. Everything AUTO: the ADR-A1-7 neutral pivot, the fallback the spec
    //    names. ResolveEffectiveTarget("Auto Detect", fwd, false) canonicalizes
    //    the source to AUTO, so tier 3 already consumed its rank-1 outcome
    //    (the OS language, when concrete and != fwd). What remains is its
    //    rank-2/3 tail, replayed here so the ladder has a defined last rung:
    //      * rank 2 - English, when the forward target is not English
    //        (the ADR-A1-7 neutral pivot VALUE is unchanged; the routing
    //        behind it is mask-driven since 261116_0003 P2: EN carries
    //        kLangHyMt2, so an official source still pivots to a locally
    //        servable language, while a cloud-only source is routed by
    //        LocalPairReliable's D7 engine_mask);
    //      * rank 3 - nullopt (forward target IS English and the OS language
    //        is English/unknown). The user already reads that language, so the
    //        forward target itself is the honest answer: the card then shows
    //        the same text, an explicit "nothing to verify" signal instead of
    //        a wrong-language card. Returning nullopt's meaning here is why
    //        this branch answers with the forward target rather than "".
    if (fwd_tgt != "EN") {
        return std::string("English");
    }
    if (const LanguageInfo* info = FindLanguageByCode(fwd_tgt)) {
        return info->name_en;
    }
    return std::string("English"); // unreachable for a registered target
}

// Phase 3 (REQ-007, plan §1.4/§2.6): drag-context default target. Queries the
// OS system language, canonicalizes it, and maps:
//   * unsupported/unknown OS language (NormalizeLanguageCode -> "AUTO") =>
//     "English" (plan §2.6: reasonable default when "system language" is
//     impossible);
//   * any supported OS language => its canonical name_en, 1:1 with NO
//     EN->KO pivot (the 2026-09-08 decisions.md APPROVED OVERRIDE superseded
//     the REQ-007 §2.6 pivot; translation-time src==tgt handling is the
//     ADR-A1-7 / ResolveEffectiveTarget layer, NOT this default).
// Pure: no config mutation, no Win32 message traffic, safe from any thread.
// 261123_0001 (Bug B): the OS language comes from I18n::DetectSystemLocale()
// + I18n::LocaleToString(), which query Win32 directly and do NOT depend on
// I18n::Initialize state. The former source I18n::GetSystemLanguageCode() ==
// GetLocaleCode() reads the APP UI LOCALE, whose static default is English
// (i18n.cpp s_current_locale); and wWinMain calls config.LoadFromFile()
// BEFORE I18n::Initialize, so every fresh-create seeding read the English
// placeholder and persisted "English" on every OS. DetectSystemLocale never
// returns UiLocale::Auto (its own explicit fallback is English), so
// LocaleToString's output domain equals GetLocaleCode's and the downstream
// mapping is byte-identical.
std::string ResolveDragDefaultTarget() {
    const std::string sys_code =
        NormalizeLanguageCode(I18n::LocaleToString(I18n::DetectSystemLocale()));
    const LanguageInfo* info = FindLanguageByCode(sys_code);
    if (!info || info->code == "AUTO") {
        return "English"; // unsupported/unknown OS language
    }
    return info->name_en;
}

// Phase 4 (REQ-020, plan §1.4): the four system-default language values, as a
// pure function of the OS locale. Reuses ResolveDragDefaultTarget (Phase 3
// §2.1: the drag default lives in exactly one place) plus the fixed defaults
// of REQ-006/015/016. The About-window reset coordinator (main.cpp, Batch 3)
// rewrites the config fields with this result; the reset NEVER deletes keys
// (Phase 3 §2.3 contract: ToJsonStringLocked always writes the four keys, so
// a reset must be a re-record, not an erase).
SystemDefaultLanguages ComputeSystemDefaultLanguages() {
    SystemDefaultLanguages defs;
    defs.drag_source = "Auto Detect";            // REQ-006
    defs.drag_target = ResolveDragDefaultTarget(); // REQ-007 (OS lang)
    defs.type_source = "Auto Detect";            // REQ-015
    defs.type_target = "English";                // REQ-016
    return defs;
}

namespace {
// 261116_0003 P2: the shared Ctrl+F9 cycle step over an arbitrary registry
// view (pointer-stable rows). Matching precedence and the not-found restart
// are exactly the historical single-argument semantics.
std::string CycleTargetInView(std::string_view current_code_or_name,
                              const std::vector<const LanguageInfo*>& view) {
    if (view.empty()) {
        return {}; // unreachable for every live view (>= 38 targets)
    }
    size_t current_idx = 0;
    bool found = false;

    for (size_t i = 0; i < view.size(); ++i) {
        if (EqualsIgnoreCaseAscii<char>(view[i]->code, current_code_or_name) ||
            EqualsIgnoreCaseAscii<char>(view[i]->name_en, current_code_or_name) ||
            EqualsIgnoreCaseAscii<char>(view[i]->name_native, current_code_or_name)) {
            current_idx = i;
            found = true;
            break;
        }
    }

    size_t next_idx = found ? ((current_idx + 1) % view.size()) : 0;
    // Prefer returning English name for configuration and display consistency
    return view[next_idx]->name_en;
}

// 261116_0003 P2: the full-registry target view (kAllLanguages minus AUTO),
// in table order — the single-argument cycle form keeps cycling THIS list.
const std::vector<const LanguageInfo*>& AllTargetView() {
    static const std::vector<const LanguageInfo*> kAllTargets = [] {
        std::vector<const LanguageInfo*> out;
        out.reserve(kAllLanguages.size() - 1);
        for (size_t i = 1; i < kAllLanguages.size(); ++i) {
            out.push_back(&kAllLanguages[i]);
        }
        return out;
    }();
    return kAllTargets;
}
} // namespace

std::string CycleTargetLanguage(std::string_view current_code_or_name) {
    return CycleTargetInView(current_code_or_name, AllTargetView());
}

// 261116_0003 P2 (plan §4 "Routing"): engine-filtered cycle — the cycle set
// is the given engine's registry view (same matching/wrapping semantics as
// the single-argument form).
// 261116_0003 P2 fix round 2 (PR2-02 item 12, k3d1agent P3-1): DEFERRED to P6.
// 261116_0003 P8b: the deferral is CLOSED. Both Ctrl+F9 call sites now use
// this 2-arg overload: src/main.cpp's ApplyLanguageChange cycle_target branch
// and src/hook.cpp's KeyboardHook::CycleTargetLanguage unwired fallback, each
// deriving the active engine with the tray-menu idiom
// TrayLanguageEngineFor(TrayPreferredEngineIndex(snap.engine_type)) recorded
// on the config.hpp declaration. The hotkey therefore cycles exactly the view
// the language menus render. Pinned headlessly by TestP8bCtrlF9CycleWiring.
std::string CycleTargetLanguage(std::string_view current_code_or_name,
                                LanguageEngine engine) {
    return CycleTargetInView(current_code_or_name,
                             GetLanguagesForEngine(engine, false));
}

// ---- R6 Phase 1 (B3): pure language-sync planner (architect plan §2.4/§2.5) ----
namespace {
// Resolve a language token exactly the way the config layer already does for
// CycleTargetLanguage: canonical code first (case-insensitive), then English
// or native name. nullptr when the token matches nothing.
const LanguageInfo* ResolveLanguageInfo(std::string_view token) {
    if (const auto* by_code = FindLanguageByCode(token)) {
        return by_code;
    }
    return FindLanguageByName(token);
}
} // namespace

// Phase 3 (plan §2.4/§3-Batch1): the context overload resolves a PAIR and is
// deliberately context-AGNOSTIC - the planner output drives whichever pair the
// coordinator persists, and surface_updates filtering per context happens in
// src/main.cpp ApplyLanguageSync coordinator (Batch 2). The pre-Phase-3
// 4-argument form is an inline wrapper in config.hpp delegating to Type, so
// existing callers (main.cpp, TestB3LanguageSync) keep identical behavior.
//
// 261116_0003 P9a: the planner body moved into the anonymous-namespace Impl so
// the registry-only overloads (nullptr) and the user-language-aware overload
// share ONE rule set. nullptr means "no user languages", which is exactly the
// pre-P9a behavior - the allowance cannot leak into an existing caller.
namespace {

// One planner token -> its canonical stored form, or an empty string when the
// token resolves to nothing this config may persist. Registry first (so AUTO
// and every registry spelling keep their meaning), then the registered user
// languages (P9a allowance, scoped to the passed vector).
std::string CanonicalPlannerToken(std::string_view token,
                                  const std::vector<UserLanguage>* user_languages) {
    if (const LanguageInfo* info = ResolveLanguageInfo(token)) {
        return info->name_en;
    }
    if (user_languages != nullptr) {
        if (const UserLanguage* user = FindUserLanguage(*user_languages, token)) {
            return UserLanguageStoredName(*user);
        }
    }
    return {};
}

LanguageSyncPlan PlanLanguageSyncImpl(LanguageContext /*ctx*/,
                                      std::string_view cur_source,
                                      std::string_view cur_target,
                                      std::string_view new_source,
                                      std::string_view new_target,
                                      const std::vector<UserLanguage>* user_languages) {
    LanguageSyncPlan plan; // valid=false, changed=false, no surfaces

    // Canonicalize the CURRENT pair. An unresolvable persisted value (e.g. a
    // hand-edited garbage config) is carried through RAW instead of poisoning
    // the whole mutation - the surfaces normalize for display via
    // NormalizeLanguageCode() anyway, and a later valid write self-heals it.
    // P9a: a persisted USER-language pin canonicalizes through the same lookup,
    // so a no-op mutation on it reports changed=false and never churns disk.
    const std::string canonical_src = CanonicalPlannerToken(cur_source, user_languages);
    const std::string canonical_tgt = CanonicalPlannerToken(cur_target, user_languages);
    std::string canon_src = canonical_src.empty() ? std::string(cur_source) : canonical_src;
    std::string canon_tgt = canonical_tgt.empty() ? std::string(cur_target) : canonical_tgt;

    // Empty request = keep the (canonicalized) current value. A non-empty
    // request MUST resolve: all-or-nothing, so a half-applied swap or a typo'd
    // menu name can never leave config and views disagreeing (INV-1 guard).
    // On refusal the CURRENT pair is echoed back untouched (valid=false tells
    // the coordinator to persist nothing and refresh nothing).
    if (!new_source.empty()) {
        const std::string requested = CanonicalPlannerToken(new_source, user_languages);
        if (requested.empty()) {
            plan.source_language = std::string(cur_source);
            plan.target_language = std::string(cur_target);
            return plan; // invalid: persist nothing, refresh nothing
        }
        canon_src = requested; // source accepts AUTO ("Auto Detect")
    }
    if (!new_target.empty()) {
        const std::string requested = CanonicalPlannerToken(new_target, user_languages);
        if (requested.empty() || requested == "Auto Detect") {
            // AUTO is never a translation TARGET (the tooltip/tray menus only
            // offer GetTargetLanguages()); refuse instead of storing a no-op.
            // The registry lookup runs FIRST, so a user entry spelled like the
            // AUTO row cannot smuggle a target through.
            plan.source_language = std::string(cur_source);
            plan.target_language = std::string(cur_target);
            return plan;
        }
        canon_tgt = requested;
    }

    plan.source_language = std::move(canon_src);
    plan.target_language = std::move(canon_tgt);
    plan.valid = true;
    // changed compares the canonical result against the RAW persisted strings,
    // so a persisted "EN"/"korean"-style value is rewritten into the canonical
    // name_en form the rest of the app stores (CycleTargetLanguage precedent).
    plan.changed = (plan.source_language != std::string(cur_source) ||
                    plan.target_language != std::string(cur_target));
    // Every valid mutation refreshes all three views (plan §2.4): the tooltip
    // seam itself no-ops when hidden, so listing it unconditionally is safe
    // and keeps the sync path single (no caller-side branching to drift).
    plan.surface_updates = { LanguageSurface::Badge, LanguageSurface::Tray,
                             LanguageSurface::Tooltip };
    return plan;
}

} // namespace

LanguageSyncPlan PlanLanguageSync(LanguageContext ctx,
                                  std::string_view cur_source,
                                  std::string_view cur_target,
                                  std::string_view new_source,
                                  std::string_view new_target) {
    return PlanLanguageSyncImpl(ctx, cur_source, cur_target, new_source, new_target, nullptr);
}

LanguageSyncPlan PlanLanguageSync(LanguageContext ctx,
                                  std::string_view cur_source,
                                  std::string_view cur_target,
                                  std::string_view new_source,
                                  std::string_view new_target,
                                  const std::vector<UserLanguage>& user_languages) {
    return PlanLanguageSyncImpl(ctx, cur_source, cur_target, new_source, new_target,
                                &user_languages);
}

// 261209_0001 U5: F2 pinning follows actual planned target changes, not the
// mere presence of a target request. Startup/reset paths use SetDragLanguages
// and SetDragTargetPinned directly, so they do not pass through this predicate.
bool ShouldPinDragTarget(bool is_drag, bool plan_valid, bool target_requested,
                         std::string_view current_target,
                         std::string_view planned_target) {
    return is_drag && plan_valid && target_requested && planned_target != current_target;
}

// 261231_P2 FIX-038 (test seam): the single-pass placeholder scan with the
// two replacement VALUES injected directly, so the suite can pin the
// adversarial case (a replacement value whose text contains "{target}" or
// "{source}") that no registry language name can express. Both tokens are
// exactly 8 bytes; a recognised one emits its value and advances 8, any other
// byte is copied verbatim and advances 1, so emitted bytes are never
// re-examined.
std::string RenderSystemPromptPlaceholdersWithValues(std::string_view text,
                                                     std::string_view source_value,
                                                     std::string_view target_value) {
    std::string out;
    out.reserve(text.size() + source_value.size() + target_value.size());
    std::size_t i = 0;
    while (i < text.size()) {
        if (text.compare(i, 8, "{source}") == 0) {
            out.append(source_value);
            i += 8;
        } else if (text.compare(i, 8, "{target}") == 0) {
            out.append(target_value);
            i += 8;
        } else {
            out += text[i];
            ++i;
        }
    }
    return out;
}

std::string RenderSystemPromptPlaceholders(std::string_view text,
                                           std::string_view source_lang,
                                           std::string_view target_lang) {
    // Language names through the SAME ladder as BuildOpenAiSystemPrompt
    // (openai_compatible_client.cpp name_of): NormalizeLanguageCode ->
    // FindLanguageByCode -> name_en; anything unresolvable normalizes to
    // AUTO, which resolves to the AUTO registry row, so a rendered custom
    // prompt can never disagree with the built-in prompt's language names.
    const auto name_of = [](std::string_view code_or_name) -> std::string {
        const std::string norm = NormalizeLanguageCode(code_or_name);
        if (const LanguageInfo* info = FindLanguageByCode(norm)) {
            return info->name_en;
        }
        return std::string(code_or_name);
    };
    // 261231_P2 FIX-038: SINGLE-PASS placeholder substitution. The former
    // two sequential replace_all passes re-scanned the text each pass inserted,
    // so a language name containing "{target}" (or "{source}") was rewritten a
    // second time by the sibling pass and the output disagreed with the input
    // tokens. A language name can legitimately contain braces (a user-typed
    // name reaches name_of through the raw fallback), so the substitution must
    // never re-examine emitted bytes. Scan left to right: on a recognised eight
    // byte token emit its value and advance 8; on any other byte emit it
    // verbatim and advance 1. Both tokens are exactly 8 bytes.
    const std::string source_value = name_of(source_lang);
    const std::string target_value = name_of(target_lang);
    return RenderSystemPromptPlaceholdersWithValues(text, source_value, target_value);
}

// R6 Phase 4 (B2, architect plan §4.1 item 3): supported-pair policy for the
// LOCAL Hy-MT2 engine (see config.hpp doc).
//
// F1 companion fix (session 260908_0003, verify 220010 §5 item 4): an AUTO
// SOURCE is reliable to every OFFICIAL target. Under src=Auto the local Hy-MT2
// model decides the source language with its own built-in language ID - the
// exact mechanism the Latin-script AUTO pass-through feeds it (DetectLanguage
// returns "Auto Detect" for Latin instead of a forced language). Without this
// clause, Latin Auto -> non-EN targets (e.g. Portuguese -> Korean) would
// normalize AUTO, fail the EN-side gate, and be flagged "outside the reliable
// set": the 041 branch would ship the text to Google (privacy regression +
// wrong "VI -> KO" pair churn).
//
// 261116_0003 P2 (plan §4 "Routing", decision D7): REVIVED capability gate.
// The F5 blanket-true made this function dead weight (research-report §8
// item 13: "true for every real target -> the auto->cloud branch is dead
// code") — harmless while the registry equaled the local model's set, wrong
// The rule now reads the SAME served-model language authority the menus filter
// by (single source of truth, no second model-name predicate):
//
//   target carries kLangHyMt2 (the built-in local maximum 102-target set) AND
//   belongs to the served model's official set (Unknown or Legacy: 38;
//   otherwise, including genuine Absent: 102)
//   AND (source is AUTO - the F1 guard, now a SOURCE-side relaxation only: the
//    model's built-in language ID decides for auto-detected text, so
//    AUTO -> an official target stays local - OR the source ALSO carries
//    kLangHyMt2 AND belongs to that served set).
//
// 261116_0003 P2 fix round 2 (PR2-04, SEC-P2-03): the target check runs FIRST.
// The F1 clause used to short-circuit ahead of it, so the DEFAULT source kept
// the degraded local route for the 8 cloud-only rows - plan §4's formula was
// simply not implemented for the most common source value. The order is now
// the formula's order (AND is commutative; the short-circuit is not).
//
// Effect on PlanTranslationRouting (src/engine.cpp:379-399), the seam the
// R6P4 suite pins headlessly:
//   * engine_type=auto + non-official pair (e.g. KO->HU or AUTO->HU): the pair
//     is unreliable -> the auto->cloud branch (engine.cpp:390-393) routes it to
//     Google — choosing auto IS the consent, so no cloud_fallback gate.
//   * explicit local pin + non-official pair: stays on-device unless the
//     user granted cloud consent (the H2 strict-local semantics win).
//   * AUTO source + OFFICIAL target: never flagged unreliable (F1) — no
//     privacy regression for auto-detected text, and no false "VI -> KO"
//     style pair churn. AUTO source + cloud-only target stays unreliable,
//     because the target side is not the language ID's decision to make.
//
// The F5 history this supersedes (kept for the audit trail): the EN-side
// conservative gate pushed pinned non-EN pairs (VI->KO, JA->ZH-CN, ...) onto
// the 041 cloud-leak / 042 degraded route, the user SCOPE DIRECTIVE demanded
// 100% of all Hy-MT2 pairs, and F5 generalized every pinned real pair to
// reliable — including identity pairs (on-device echo). Identity pairs among
// Hy-MT2-official rows stay reliable under the revived rule (both sides
// carry the bit); identity pairs on cloud-only rows (HU->HU) are no longer
// "reliable", but the typing path never reaches routing for them
// (ShouldTranslate bypasses identity first), so the F5 privacy note is
// preserved by the bypass, not by this gate.
//
// Excluded verdicts (unchanged): empty/AUTO TARGET is never reliable
// (auto-detect is never a translation target), and unresolvable source
// tokens normalize to AUTO via NormalizeLanguageCode, keeping the F1 guard.
bool LocalPairReliable(std::string_view src_code, std::string_view tgt_code) {
    const std::string src = NormalizeLanguageCode(src_code);
    const std::string tgt = NormalizeLanguageCode(tgt_code);
    if (tgt.empty() || tgt == "AUTO") {
        return false; // auto-detect is never a translation target
    }
    // 261116_0003 P2 (D7): the pair must live inside Hy-MT2's official set —
    // both sides carry kLangHyMt2 in the registry's engine_mask column.
    // 261116_0003 P2 fix round 2 (PR2-04, SEC-P2-03): the TARGET check comes
    // FIRST so the verdict matches plan §4's formula. The F1 AUTO-source guard
    // below is a SOURCE-side relaxation only: the model's built-in language ID
    // decides the SOURCE, it cannot make an out-of-set TARGET servable. Before
    // the reorder the AUTO early return ran first, so the DEFAULT source kept
    // the degraded local route for the 8 cloud-only rows instead of D7's
    // cloud route.
    const bool legacy = emebalachat::BuiltinLanguageModelSnapshot() == BuiltinLanguageModel::Mt2;
    auto official = [legacy](std::string_view code) {
        return !legacy || IsHyMt2OfficialCode(code);
    };
    const LanguageInfo* tgt_info = FindLanguageByCode(tgt);
    if (tgt_info == nullptr || (tgt_info->engine_mask & kLangHyMt2) == 0 ||
        !official(tgt)) {
        return false; // target outside the served model's official set
    }
    if (src == "AUTO") {
        return true; // model's built-in language ID handles the SOURCE (F1)
    }
    const LanguageInfo* src_info = FindLanguageByCode(src);
    if (src_info == nullptr || (src_info->engine_mask & kLangHyMt2) == 0 ||
        !official(src)) {
        return false; // pinned source outside the served model's official set
    }
    return true; // official pair (identity included, on-device echo): reliable
}

// ===========================================================================
// 261116_0003 P9a (plan §3 D5/D6, §5 P9): user-defined languages
//
// Three pure-ish layers, all headless-testable:
//   1. code resolution  - alias matrix (exact) -> installed locale names -> ""
//   2. script inference - from the user-typed native name (fail-open)
//   3. probe evaluation - the three D6 checks over ONE engine call, whose
//                         transport the caller owns (no network in this file)
// plus the config schema parser/serializer (AppConfig, in config_storage.cpp) and the
// D5/D7 menu-view merge (data only).
// ===========================================================================
namespace {




// The script vocabulary: mask bit <-> config token. Order = ascending bit,
// which is also the composite-token ("han+kana") emission order. The BITS come
// from win32_input.hpp and are pinned against engine_core's ScriptClass
// ordinals by tests/ws2_capture_tests.inc, so this table only names them; it
// never renumbers them.
struct ScriptTokenEntry {
    std::uint32_t bit;
    const char* token;
};
constexpr ScriptTokenEntry kScriptTokens[] = {
    {kScriptMaskLatin, "latin"},
    {kScriptMaskHangul, "hangul"},
    {kScriptMaskHan, "han"},
    {kScriptMaskKana, "kana"},
    {kScriptMaskCyrillic, "cyrillic"},
    {kScriptMaskThai, "thai"},
    {kScriptMaskArabic, "arabic"},
    {kScriptMaskDevanagari, "devanagari"},
    {kScriptMaskBengali, "bengali"},
    {kScriptMaskKhmer, "khmer"},
    {kScriptMaskLao, "lao"},
    {kScriptMaskHebrew, "hebrew"},
    {kScriptMaskGreek, "greek"},
    {kScriptMaskMyanmar, "myanmar"},
    {kScriptMaskTamil, "tamil"},
    {kScriptMaskTelugu, "telugu"},
    {kScriptMaskGujarati, "gujarati"},
    {kScriptMaskTibetan, "tibetan"},
    {kScriptMaskArmenian, "armenian"},
    {kScriptMaskGeorgian, "georgian"},
    {kScriptMaskSinhala, "sinhala"},
    {kScriptMaskMalayalam, "malayalam"},
    {kScriptMaskKannada, "kannada"},
    {kScriptMaskGurmukhi, "gurmukhi"},
    {kScriptMaskOdia, "odia"},
    {kScriptMaskEthiopic, "ethiopic"},
    // 261203_0001 U2e: the 27th bit (MN-MONG). Same inference mapping as every
    // other row - the token names the win32_input.hpp bit that
    // InferUserLanguageScript computes through ScriptMaskOfText.
    {kScriptMaskMongolian, "mongolian"},
};




// D5 stage 2 helper: the registry code implied by a locale name's primary
// language subtag ("ko-KR" -> "KO"). Region/script variants whose primary
// subtag has no row ("zh-Hans-CN" -> "zh") return "", but those names are
// already reachable through the alias matrix (stage 1), so the ladder never
// loses them.
std::string RegistryCodeFromLocaleName(std::string_view locale) {
    std::string primary;
    primary.reserve(locale.size());
    for (char c : locale) {
        if (c == '-' || c == '_') {
            break;
        }
        primary.push_back(static_cast<char>(std::toupper(static_cast<unsigned char>(c))));
    }
    if (primary.empty()) {
        return {};
    }
    const LanguageInfo* row = FindLanguageByCode(primary);
    if (row == nullptr || row->code == "AUTO") {
        return {};
    }
    return row->code;
}

// GetLocaleInfoEx into UTF-8. Returns "" when the query fails or yields an
// empty name (a locale Windows cannot name is simply not a name-matching
// candidate).
std::string LocaleInfoName(const wchar_t* locale_name, LCTYPE info_type) {
    const int needed = ::GetLocaleInfoEx(locale_name, info_type, nullptr, 0);
    if (needed <= 1) {
        return {};
    }
    std::wstring buffer(static_cast<std::size_t>(needed), L'\0');
    const int written = ::GetLocaleInfoEx(locale_name, info_type, buffer.data(), needed);
    if (written <= 0) {
        return {};
    }
    buffer.resize(static_cast<std::size_t>(written - 1)); // the reported size includes the NUL
    return ToUtf8(buffer);
}

inline constexpr std::size_t kMaxEnumeratedLocales = 2048;

BOOL CALLBACK CollectLocaleLanguageName(LPWSTR locale_name, DWORD /*flags*/, LPARAM lparam) {
    auto* entries = reinterpret_cast<std::vector<LocaleLanguageName>*>(lparam);
    if (entries == nullptr || locale_name == nullptr) {
        return FALSE; // stop: nothing sane to collect into
    }
    if (entries->size() >= kMaxEnumeratedLocales) {
        return FALSE; // bound reached (defensive: a real install has ~200 locales)
    }
    LocaleLanguageName entry;
    entry.locale = ToUtf8(std::wstring_view(locale_name));
    entry.english = LocaleInfoName(locale_name, LOCALE_SENGLISHLANGUAGENAME);
    entry.native = LocaleInfoName(locale_name, LOCALE_SNATIVELANGUAGENAME);
    entries->push_back(std::move(entry));
    return TRUE;
}

// The probe-cache slot for (engine, model), created on demand. nullptr when the
// entry is already at kMaxUserLanguageProbes and the key is new.
// 261116_0003 P9b-3 PR10-07: the runtime write seam caps its own key fields
// (the load path caps at parse; nothing capped a live call). The cap runs
// BEFORE the comparison, so an over-long model hits its own truncated slot
// instead of splitting one logical key across two entries.
UserLanguageProbe* UpsertProbe(UserLanguage& language,
                               std::string_view engine,
                               std::string_view model) {
    const UserLanguageProbeKey key = MakeUserLanguageProbeKey(engine, model);
    if (key.engine.empty()) {
        return nullptr; // the engine id IS the cache key
    }
    for (UserLanguageProbe& probe : language.probes) {
        if (probe.engine == key.engine && probe.model == key.model) {
            return &probe;
        }
    }
    if (language.probes.size() >= kMaxUserLanguageProbes) {
        return nullptr;
    }
    UserLanguageProbe probe;
    probe.engine = key.engine;
    probe.model = key.model;
    language.probes.push_back(std::move(probe));
    return &language.probes.back();
}


} // namespace

std::string UserLanguageStoredName(const UserLanguage& language) {
    return language.english_name.empty() ? language.native_name : language.english_name;
}

const UserLanguage* FindUserLanguage(const std::vector<UserLanguage>& languages,
                                     std::string_view token) {
    const std::string_view trimmed = TrimAsciiSpaceView(token);
    if (trimmed.empty()) {
        return nullptr;
    }
    for (const UserLanguage& language : languages) {
        if (language.native_name.empty()) {
            continue;
        }
        if (EqualsIgnoreCaseAscii<char>(UserLanguageStoredName(language), trimmed) ||
            EqualsIgnoreCaseAscii<char>(language.native_name, trimmed) ||
            EqualsIgnoreCaseAscii<char>(language.english_name, trimmed) ||
            (!language.code.empty() && EqualsIgnoreCaseAscii<char>(language.code, trimmed))) {
            return &language;
        }
    }
    return nullptr;
}

std::string UserLanguageEngineId(LanguageEngine engine) {
    switch (engine) {
        case LanguageEngine::Google: return "google";
        case LanguageEngine::OpenAi: return "openai";
        case LanguageEngine::UserGguf: return "user_gguf";
        case LanguageEngine::HyMt2:
        case LanguageEngine::Auto:
            return {}; // D7: the local built-in engine has no custom row and no probe
    }
    return {};
}

std::string UserLanguageScriptToken(std::uint32_t script_mask) {
    std::string token;
    for (const ScriptTokenEntry& entry : kScriptTokens) {
        if ((script_mask & entry.bit) == 0) {
            continue;
        }
        if (!token.empty()) {
            token.push_back('+');
        }
        token += entry.token;
    }
    return token;
}

std::uint32_t UserLanguageScriptMaskFromToken(std::string_view token) {
    std::uint32_t mask = 0;
    std::string_view rest = TrimAsciiSpaceView(token);
    while (!rest.empty()) {
        const std::size_t plus = rest.find('+');
        const std::string_view part = TrimAsciiSpaceView(rest.substr(0, plus));
        for (const ScriptTokenEntry& entry : kScriptTokens) {
            if (EqualsIgnoreCaseAscii<char>(part, entry.token)) {
                mask |= entry.bit;
                break;
            }
        }
        if (plus == std::string_view::npos) {
            break;
        }
        rest = TrimAsciiSpaceView(rest.substr(plus + 1));
    }
    return mask;
}

std::uint32_t InferUserLanguageScript(std::string_view native_name) {
    const std::string_view trimmed = TrimAsciiSpaceView(native_name);
    if (trimmed.empty()) {
        return 0; // fail-open: nothing to classify
    }
    // Reuses the app's single script classifier (smart_bypass predicates via
    // win32_input.hpp's mask), so a name is classified exactly like captured
    // text. Mixed names OR their classes instead of guessing one; a name with
    // no script character at all (digits/punctuation) yields 0.
    return ScriptMaskOfText(ToUtf16(trimmed));
}

std::vector<LocaleLanguageName> EnumerateSystemLocaleLanguages() {
    std::vector<LocaleLanguageName> entries;
    entries.reserve(256);
    ::EnumSystemLocalesEx(&CollectLocaleLanguageName, LOCALE_ALL,
                          reinterpret_cast<LPARAM>(&entries), nullptr);
    return entries;
}

std::string ResolveCodeFromLocaleLanguages(std::string_view native_name,
                                           std::string_view english_name,
                                           const std::vector<LocaleLanguageName>& entries) {
    const std::string_view native_trimmed = TrimAsciiSpaceView(native_name);
    const std::string_view english_trimmed = TrimAsciiSpaceView(english_name);
    if (native_trimmed.empty() && english_trimmed.empty()) {
        return {}; // blank never matches a blank/unnamed locale entry
    }
    for (const LocaleLanguageName& entry : entries) {
        const std::string_view entry_english = TrimAsciiSpaceView(entry.english);
        const std::string_view entry_native = TrimAsciiSpaceView(entry.native);
        const bool matches =
            (!native_trimmed.empty() &&
             (EqualsIgnoreCaseAscii<char>(entry_native, native_trimmed) ||
              EqualsIgnoreCaseAscii<char>(entry_english, native_trimmed))) ||
            (!english_trimmed.empty() &&
             (EqualsIgnoreCaseAscii<char>(entry_native, english_trimmed) ||
              EqualsIgnoreCaseAscii<char>(entry_english, english_trimmed)));
        if (!matches) {
            continue;
        }
        const std::string code = RegistryCodeFromLocaleName(entry.locale);
        if (!code.empty()) {
            return code; // a name-matched locale whose primary subtag is a registry row
        }
    }
    return {};
}

UserLanguageResolution ResolveUserLanguageCode(std::string_view native_name,
                                              std::string_view english_name,
                                              LocaleLanguageSource locale_source) {
    UserLanguageResolution resolution;
    // Stage 1 (D5): the alias matrix, EXACT matches only. Prefix/substring are
    // the picker's search affordance; resolving a typo to a language the user
    // did not name would be worse than leaving the entry free-form.
    const std::string_view candidates[] = {TrimAsciiSpaceView(native_name),
                                           TrimAsciiSpaceView(english_name)};
    const std::vector<const LanguageInfo*>& pool = AllTargetView();
    for (const std::string_view candidate : candidates) {
        if (candidate.empty()) {
            continue;
        }
        const std::vector<LanguageSearchHit> hits = SearchLanguages(candidate, pool);
        for (const LanguageSearchHit& hit : hits) {
            // 261116_0003 P9a fix PR9-02: AliasTier::None is the empty-query
            // "unfiltered pool" row, not a match. A candidate that FOLDS to
            // empty (ZWSP-only U+200B, NBSP-only U+00A0) lands in that branch
            // and would otherwise resolve to the first pool row; the picker's
            // no-filter affordance stays untouched (SearchLanguages itself is
            // not changed).
            if (hit.match != AliasMatchKind::Exact || hit.tier == AliasTier::None ||
                hit.language == nullptr) {
                continue;
            }
            resolution.code = hit.language->code;
            resolution.english_name = hit.language->name_en;
            resolution.from_alias = true;
            return resolution;
        }
    }
    // Stage 2 (D5): the installed system locale names.
    if (locale_source != nullptr) {
        const std::string code = ResolveCodeFromLocaleLanguages(native_name, english_name,
                                                                locale_source());
        if (!code.empty()) {
            const LanguageInfo* row = FindLanguageByCode(code);
            resolution.code = code;
            resolution.english_name = row != nullptr ? row->name_en : std::string();
            resolution.from_locale = true;
            return resolution;
        }
    }
    // Stage 3: no code. Legal D5 outcome: the free-form engines can still serve
    // the language, Google cannot (BuildLanguageMenuView enforces that).
    return resolution;
}

UserLanguageResolution ResolveUserLanguageCode(std::string_view native_name,
                                              std::string_view english_name) {
    return ResolveUserLanguageCode(native_name, english_name, &EnumerateSystemLocaleLanguages);
}

// 261116_0003 P9a fix2 PR10-05: the D5 ladder's locale stage is injectable (the
// same seam ResolveUserLanguageCode already exposes), so the PR9-07 English
// back-fill pin resolves a stage-2-only name deterministically instead of
// depending on which locales this machine happens to have installed.
UserLanguage MakeUserLanguage(std::string_view native_name, std::string_view english_name) {
    return MakeUserLanguage(native_name, english_name, &EnumerateSystemLocaleLanguages);
}

UserLanguage MakeUserLanguage(std::string_view native_name,
                              std::string_view english_name,
                              LocaleLanguageSource locale_source) {
    UserLanguage language;
    // 261116_0003 P9a fix PR9-03: the typed fields are sanitized + capped at
    // the build choke point, exactly like the parse path (both paths feed the
    // stored form the prompt injects).
    language.native_name =
        CleanUserLanguageField(TrimAsciiSpaceView(native_name), kMaxUserLanguageNameBytes);
    language.english_name =
        CleanUserLanguageField(TrimAsciiSpaceView(english_name), kMaxUserLanguageNameBytes);
    if (language.native_name.empty()) {
        return language; // callers reject it (no required field)
    }
    const UserLanguageResolution resolution =
        ResolveUserLanguageCode(language.native_name, language.english_name, locale_source);
    language.code = resolution.code;
    if (!language.code.empty() && language.english_name.empty() &&
        !resolution.english_name.empty()) {
        // The stored form is what the prompt injects; the English template must
        // receive an English name (Task 1: native-script names caused
        // code-switching in the small local model). Filling the resolved
        // registry name keeps that guarantee without asking the user for it.
        // 261116_0003 P9a fix PR9-07: the back-fill covers the locale-fallback
        // stage too, not only the alias matrix (a native-script name that
        // resolves via a system locale kept its native stored name before).
        language.english_name = resolution.english_name;
    }
    language.script_mask = InferUserLanguageScript(language.native_name);
    if (language.script_mask == 0 && !language.code.empty()) {
        language.script_mask = ScriptMaskForLanguageCode(language.code);
    }
    return language;
}

namespace {

// 261116_0003 P9b-3 PR9-11: the spellings the app itself uses for its AUTO row
// are reserved. Creation refuses them because such an entry is offered by the
// free-form menus but refused by the planner (offers=1 / valid=0 - a dead menu
// row). The table is the AUTO registry row's two names plus its code word, so a
// rename of that row must be mirrored here; the P9b-3 suite pins the equality
// against kAllLanguages.
constexpr const char* kReservedUserLanguageNames[] = {
    "Auto Detect",  // LanguageInfo::name_en of the AUTO row
    "AUTO",         // LanguageInfo::code of the AUTO row
    "자동 감지",     // LanguageInfo::name_native of the AUTO row
};

bool IsReservedUserLanguageName(std::string_view candidate) {
    const std::string_view trimmed = TrimAsciiSpaceView(candidate);
    if (trimmed.empty()) {
        return false;
    }
    for (const char* reserved : kReservedUserLanguageNames) {
        if (EqualsIgnoreCaseAscii<char>(trimmed, reserved)) {
            return true;
        }
    }
    return false;
}

// 261116_0003 P9b-3: the write seam's own cleaning, identical to what
// MakeUserLanguage applies to the two typed fields (sanitize + trim + byte
// cap). Applied by every locked mutator, so a hand-built UserLanguage cannot
// bypass the storage-side strip/cap the dialog path already inherits.
void CleanUserLanguageNamesAtWrite(UserLanguage& language) {
    language.native_name =
        CleanUserLanguageField(TrimAsciiSpaceView(language.native_name),
                               kMaxUserLanguageNameBytes);
    language.english_name =
        CleanUserLanguageField(TrimAsciiSpaceView(language.english_name),
                               kMaxUserLanguageNameBytes);
}

} // namespace

// 261116_0003 P9b-3 PR9-11 (creation-time refusal; contract in config.hpp):
// reserved AUTO spellings first, then registry/user duplicates. The order is
// load-bearing - "AUTO" is also the AUTO registry row's code, so a duplicate
// check first would report the reserved spelling as an ordinary duplicate and
// the dialog would render the wrong reason.
UserLanguageNameVerdict ValidateUserLanguageName(std::string_view native_name,
                                                 std::string_view english_name,
                                                 const std::vector<UserLanguage>& existing,
                                                 std::size_t ignore_index) {
    // The same folding the sanitizer/storage path applies, so a name that only
    // becomes a reserved spelling after the invisible/control strip (or after
    // trimming) is refused too.
    UserLanguage candidate;
    candidate.native_name = CleanUserLanguageField(TrimAsciiSpaceView(native_name),
                                                  kMaxUserLanguageNameBytes);
    candidate.english_name = CleanUserLanguageField(TrimAsciiSpaceView(english_name),
                                                    kMaxUserLanguageNameBytes);
    const std::string_view spellings[] = {candidate.native_name, candidate.english_name};

    for (const std::string_view spelling : spellings) {
        if (IsReservedUserLanguageName(spelling)) {
            return UserLanguageNameVerdict::Reserved;
        }
    }
    for (const std::string_view spelling : spellings) {
        if (spelling.empty()) {
            continue;
        }
        // User side: the same four-spelling lookup the menus dispatch with. A
        // hit that IS the entry being updated is that entry's own current name
        // (a no-op rename), not a duplicate; the FIRST hit wins otherwise,
        // exactly like every other user-language lookup in the app.
        const UserLanguage* hit = FindUserLanguage(existing, spelling);
        if (hit != nullptr &&
            (ignore_index >= existing.size() || hit != &existing[ignore_index])) {
            return UserLanguageNameVerdict::Duplicate;
        }
        // Registry side: the stored (English) name, the native name and the
        // code row - the three spellings BuildLanguageMenuView resolves a user
        // entry against. An unmatched name is NOT an AUTO fallback here
        // (NormalizeLanguageCode would map it to AUTO and refuse everything),
        // hence the two specific lookups.
        if (FindLanguageByName(spelling) != nullptr ||
            FindLanguageByCode(spelling) != nullptr) {
            return UserLanguageNameVerdict::Duplicate;
        }
    }
    return UserLanguageNameVerdict::Accepted;
}

ProbeEvaluation EvaluateProbeResult(std::string_view input_sentence,
                                   std::string_view output_text,
                                   std::uint32_t expected_script_mask) {
    ProbeEvaluation evaluation;
    const std::string_view input_trimmed = TrimAsciiSpaceView(input_sentence);
    const std::string_view output_trimmed = TrimAsciiSpaceView(output_text);

    evaluation.non_empty = !output_trimmed.empty();
    evaluation.differs = !input_trimmed.empty() && output_trimmed != input_trimmed;
    if (evaluation.non_empty) {
        evaluation.detected_mask = ScriptMaskOfText(ToUtf16(output_trimmed));
    }
    // Check 3 fails OPEN when the expected script is unknown (inference is
    // best-effort by D5): the two content checks still decide, and the evidence
    // records "script=na" so the UI can say the check was unavailable.
    evaluation.script_ok =
        (expected_script_mask == 0) || ((evaluation.detected_mask & expected_script_mask) != 0);

    // Shape-only evidence: check bits plus script NAMES, never the probe text or
    // the model output (no user content, no PII, no prompt echo in the log line
    // P9b may surface).
    std::string evidence = "nonempty=";
    evidence += evaluation.non_empty ? "1" : "0";
    evidence += " differs=";
    evidence += evaluation.differs ? "1" : "0";
    evidence += " script=";
    if (expected_script_mask == 0) {
        evidence += "na";
    } else {
        evidence += evaluation.script_ok ? "1" : "0";
    }
    const std::string expected_token = UserLanguageScriptToken(expected_script_mask);
    const std::string detected_token = UserLanguageScriptToken(evaluation.detected_mask);
    evidence += " expected=";
    evidence += expected_token.empty() ? "-" : expected_token;
    evidence += " detected=";
    evidence += detected_token.empty() ? "-" : detected_token;

    if (input_trimmed.empty()) {
        // Internal-invariant breach (the probe sentence is a constant): report
        // it instead of pretending the output differed from "nothing".
        evaluation.status = UserLanguageProbeStatus::Unsupported;
        evidence += " reason=noinput";
    } else if (!evaluation.non_empty) {
        evaluation.status = UserLanguageProbeStatus::Unsupported;
        evidence += " reason=empty";
    } else if (!evaluation.differs) {
        evaluation.status = UserLanguageProbeStatus::Unsupported;
        evidence += " reason=echo";
    } else if (!evaluation.script_ok) {
        evaluation.status = UserLanguageProbeStatus::Unsupported;
        evidence += " reason=script";
    } else {
        evaluation.status = UserLanguageProbeStatus::Supported;
    }
    evaluation.evidence = std::move(evidence);
    return evaluation;
}

// 261116_0003 P9b-3 PR10-07: the single canonicalisation point for a probe
// cache key. Both fields are cleaned exactly like the load path
// (CapUserLanguageField; the engine id is also trimmed, as on load), so the
// free record verbs, the AppConfig write verbs and the parser all agree on the
// same slot for the same logical key.
UserLanguageProbeKey MakeUserLanguageProbeKey(std::string_view engine,
                                              std::string_view model) {
    UserLanguageProbeKey key;
    key.engine =
        CapUserLanguageField(TrimAsciiSpaceView(engine), kMaxUserLanguageProbeEngineBytes);
    key.model = CapUserLanguageField(model, kMaxUserLanguageProbeModelBytes);
    return key;
}

// 261116_0003 P9b-3 F-1 (R15-10): the READ seam canonicalises too. PR10-07 made
// every WRITE address the capped slot, but this reader still compared the RAW
// arguments, and the model half reaches every caller uncapped (openai.model at
// config.cpp:665 and the user-.gguf registry id at :3437 parse without a cap).
// An over-cap model therefore recorded its verdict in a slot no lookup could
// find: the first-use probe re-fired on every pick (one engine call per pick
// against the user's quota) and no badge/manager row could show the verdict.
// Reading through the SAME key builder as the writers closes that split. This is
// the single accessor behind all three read surfaces (tray badge, manager
// dialog, runner trigger) and behind the write verbs' own capacity checks, so no
// caller needs to know the cap.
const UserLanguageProbe* FindUserLanguageProbe(const UserLanguage& language,
                                               std::string_view engine,
                                               std::string_view model) {
    // Idempotent by construction: CapUserLanguageField returns an in-cap string
    // unchanged and TrimAsciiSpaceView trims to a fixed point, so the write
    // verbs' already-canonical calls (config.cpp:3236/3268 -> :3241/:3273) still
    // address the very slot they just canonicalised.
    const UserLanguageProbeKey key = MakeUserLanguageProbeKey(engine, model);
    for (const UserLanguageProbe& probe : language.probes) {
        if (probe.engine == key.engine && probe.model == key.model) {
            return &probe;
        }
    }
    return nullptr;
}

UserLanguageProbeStatus EffectiveUserLanguageProbeStatus(const UserLanguageProbe& probe) {
    if (probe.override_status == UserLanguageProbeStatus::Supported ||
        probe.override_status == UserLanguageProbeStatus::Unsupported) {
        return probe.override_status; // D6: the user is the final authority
    }
    return probe.status;
}

UserLanguageProbeStatus DisplayUserLanguageProbeStatus(const UserLanguageProbe& probe) {
    if (probe.override_status == UserLanguageProbeStatus::Supported ||
        probe.override_status == UserLanguageProbeStatus::Unsupported) {
        return UserLanguageProbeStatus::UserOverridden;
    }
    if (probe.status == UserLanguageProbeStatus::Checking) {
        return UserLanguageProbeStatus::Checking;
    }
    return probe.status;
}

void RecordUserLanguageProbeResult(UserLanguage& language,
                                   std::string_view engine,
                                   std::string_view model,
                                   const ProbeEvaluation& evaluation,
                                   std::string_view checked_at) {
    UserLanguageProbe* probe = UpsertProbe(language, engine, model);
    if (probe == nullptr) {
        return;
    }
    probe->status = (evaluation.status == UserLanguageProbeStatus::Supported)
                        ? UserLanguageProbeStatus::Supported
                        : UserLanguageProbeStatus::Unsupported;
    // 261116_0003 P9b-3 PR10-07: the runtime record seam caps what it stores.
    // The load path already caps at parse (PR9-05); nothing capped a live call,
    // so a caller-supplied evidence string or stamp could grow the block past
    // the field budget the schema documents.
    probe->evidence =
        CapUserLanguageField(evaluation.evidence, kMaxUserLanguageProbeEvidenceBytes);
    probe->checked_at = CapUserLanguageField(TrimAsciiSpaceView(checked_at),
                                             kMaxUserLanguageProbeCheckedAtBytes);
    // 261116_0003 P9a fix PR9-06: a probe run never retires the user's answer.
    // The override is the final authority (D6); the automatic first-use pass
    // fires only when no verdict AND no override exists, so reaching this
    // point with an override set is an explicit re-test whose verdict the
    // user may still overrule. Only a stale non-override entry takes the
    // fresh verdict's implicit retirement (already Unknown -> no-op here).
    if (probe->override_status != UserLanguageProbeStatus::Supported &&
        probe->override_status != UserLanguageProbeStatus::Unsupported) {
        probe->override_status = UserLanguageProbeStatus::Unknown;
    }
}

void RecordUserLanguageProbeOverride(UserLanguage& language,
                                     std::string_view engine,
                                     std::string_view model,
                                     UserLanguageProbeStatus status,
                                     std::string_view checked_at) {
    if (status != UserLanguageProbeStatus::Supported &&
        status != UserLanguageProbeStatus::Unsupported) {
        return; // an override is an ANSWER, not a state
    }
    UserLanguageProbe* probe = UpsertProbe(language, engine, model);
    if (probe == nullptr) {
        return;
    }
    probe->override_status = status;
    // 261116_0003 P9b-3 PR10-07: same write-seam cap as the result verb.
    probe->checked_at = CapUserLanguageField(TrimAsciiSpaceView(checked_at),
                                             kMaxUserLanguageProbeCheckedAtBytes);
}

void ClearUserLanguageProbeOverride(UserLanguage& language,
                                    std::string_view engine,
                                    std::string_view model) {
    for (UserLanguageProbe& probe : language.probes) {
        if (probe.engine == engine && probe.model == model) {
            probe.override_status = UserLanguageProbeStatus::Unknown;
            return;
        }
    }
}

// 261116_0003 P9b-3: ISO-8601 UTC in the documented wire form
// ("YYYY-MM-DDTHH:MM:SSZ"). GetSystemTime is already UTC, so no timezone or
// DST conversion is involved; the buffer is fixed and the result is 20 bytes,
// inside kMaxUserLanguageProbeCheckedAtBytes by construction.
std::string UserLanguageProbeTimestampNowUtc() {
    SYSTEMTIME st = {};
    ::GetSystemTime(&st);
    char buffer[24] = {};
    std::snprintf(buffer, sizeof(buffer), "%04u-%02u-%02uT%02u:%02u:%02uZ",
                  static_cast<unsigned>(st.wYear), static_cast<unsigned>(st.wMonth),
                  static_cast<unsigned>(st.wDay), static_cast<unsigned>(st.wHour),
                  static_cast<unsigned>(st.wMinute), static_cast<unsigned>(st.wSecond));
    return std::string(buffer);
}

// ---- 261116_0003 P9c-1a: declared-language canonical form + the publish seam ----
// (contract at the declaration block above GetLanguagesForEngine in config.hpp)

std::string CanonicalOpenAiDeclaredLanguage(std::string_view token) {
    // The INPUT token is a human spelling (a code, an English name such as
    // "Chinese Traditional" or a native name), so it is bounded generously -
    // just enough that a hand-edited multi-megabyte string never reaches the
    // name matcher. The PERSISTED form is a registry code and is separately
    // held to kMaxOpenAiDeclaredLanguageCodeBytes below.
    constexpr std::size_t kMaxDeclarationTokenBytes = 64;
    const std::string_view trimmed = TrimAsciiSpaceView(token);
    if (trimmed.empty() || trimmed.size() > kMaxDeclarationTokenBytes) {
        return std::string();
    }
    const LanguageInfo* row = FindLanguageByCode(trimmed);
    if (row == nullptr) {
        row = FindLanguageByName(trimmed);
    }
    if (row == nullptr || row->code == "AUTO") {
        return std::string(); // unknown, or the source-only marker: not declarable
    }
    if (row->code.size() > kMaxOpenAiDeclaredLanguageCodeBytes) {
        return std::string(); // defensive: no registry code is that long
    }
    return row->code;
}

std::vector<std::string> SanitizeOpenAiDeclaredLanguages(
    const std::vector<std::string>& declared) {
    std::vector<std::string> wanted; // canonical, declaration order, first-wins
    wanted.reserve(declared.size());
    for (const std::string& token : declared) {
        std::string code = CanonicalOpenAiDeclaredLanguage(token);
        if (code.empty()) {
            continue; // unknown / AUTO / over-long: dropped, never an error
        }
        if (std::find(wanted.begin(), wanted.end(), code) == wanted.end()) {
            wanted.push_back(std::move(code));
        }
    }
    // REGISTRY order, not declaration order: the persisted bytes and the menus
    // are a function of the SET alone, so a hand-reordered config.json or a
    // re-saved untouched declaration produces identical output. AUTO is skipped
    // by the loop below (the view filter keeps it separately).
    std::vector<std::string> canonical;
    canonical.reserve(wanted.size());
    for (const LanguageInfo& row : kAllLanguages) {
        if (row.code == "AUTO") {
            continue;
        }
        if (std::find(wanted.begin(), wanted.end(), row.code) != wanted.end()) {
            if (canonical.size() >= kMaxOpenAiDeclaredLanguages) {
                break; // defensive cap; the registry itself is the real bound
            }
            canonical.push_back(row.code);
        }
    }
    return canonical;
}

std::vector<std::string> PublishOpenAiDeclaredLanguages(
    const std::vector<std::string>& declared) {
    std::vector<std::string> canonical = SanitizeOpenAiDeclaredLanguages(declared);
    OpenAiDeclaredLanguageState& state = OpenAiDeclaredLanguageSnapshot();
    std::lock_guard<std::mutex> lock(state.mutex);
    if (canonical == state.codes) {
        return canonical; // same set: the cached views are already correct
    }
    state.codes = canonical;
    ++state.generation;
    return canonical;
}

bool OpenAiLanguagesDeclared() {
    OpenAiDeclaredLanguageState& state = OpenAiDeclaredLanguageSnapshot();
    std::lock_guard<std::mutex> lock(state.mutex);
    return !state.codes.empty();
}

bool OpenAiLanguageDeclared(std::string_view code) {
    OpenAiDeclaredLanguageState& state = OpenAiDeclaredLanguageSnapshot();
    std::lock_guard<std::mutex> lock(state.mutex);
    return IsOpenAiLanguageDeclaredLocked(state, code);
}

// ---- 261122_0001 B-U1: the pure profile helpers (design-pick §7) -----------
// i18n-independent by contract: the dialog unit derives the name template from
// StringId::OpenAiProfileNameTemplate at SAVE time, while the LOAD path's
// migration synthesis uses the fixed kOpenAiMigrationNameTemplate below. These
// helpers take base_url / model as DATA: control/bidi stripping is the
// dialog's sanitize-before-save duty, not done here.

namespace {

// ASCII fold for the DNS-label abbreviation (hostnames are case-insensitive).
// IP literals and punycode carry no uppercase by construction and pass
// through; a non-ASCII byte passes through untouched (UTF-8 continuation
// bytes are >= 0x80, outside the 'A'-'Z' range).
std::string AsciiLowerOpenAiLabel(std::string_view label) {
    std::string out(label);
    for (char& c : out) {
        if (c >= 'A' && c <= 'Z') {
            c = static_cast<char>(c - 'A' + 'a');
        }
    }
    return out;
}

bool IsAllAsciiDigits(std::string_view text) {
    if (text.empty()) {
        return false;
    }
    for (const char c : text) {
        if (c < '0' || c > '9') {
            return false;
        }
    }
    return true;
}

// IPv4 heuristic: only digits and dots with at least one of each. The exact
// quad validator is unnecessary — a number-and-dots hostname is displayed
// whole either way, which is the IP branch's whole purpose (the second-to-
// last label of "192.168.0.10" would be the meaningless "0").
bool LooksLikeIPv4OpenAiHost(std::string_view host) {
    bool has_digit = false;
    for (const char c : host) {
        if (c >= '0' && c <= '9') {
            has_digit = true;
        } else if (c != '.') {
            return false;
        }
    }
    return has_digit && host.find('.') != std::string_view::npos;
}

} // namespace

std::string OpenAiHostAbbrev(std::string_view base_url) {
    // 1. Authority extraction: scheme://[userinfo@]host[:port][/path][?query].
    std::string_view rest = base_url;
    const std::size_t scheme = rest.find("://");
    if (scheme != std::string_view::npos) {
        rest.remove_prefix(scheme + 3);
    }
    // A relative reference ("/v1/...", "?x=1", empty) carries no host at all.
    if (rest.empty() || rest.front() == '/' || rest.front() == '?') {
        return {};
    }
    const std::size_t delim = rest.find_first_of("/?");
    std::string_view authority = rest.substr(0, delim);
    const std::size_t at = authority.rfind('@');
    if (at != std::string_view::npos) {
        authority.remove_prefix(at + 1);
    }
    if (authority.empty()) {
        return {};
    }
    // 2. Host extraction: an [v6] literal keeps its brackets (the design-pick
    // table pins "[::1]"); a single colon followed by all digits is a port;
    // multiple colons are an unbracketed v6 tail that cannot be split
    // reliably, so the whole thing is kept.
    std::string host;
    if (authority.front() == '[') {
        const std::size_t close = authority.find(']');
        if (close == std::string_view::npos) {
            return {}; // malformed literal: no host
        }
        host = std::string(authority.substr(0, close + 1));
    } else {
        std::string_view candidate = authority;
        const std::size_t colon = candidate.rfind(':');
        if (colon != std::string_view::npos && candidate.find(':') == colon &&
            IsAllAsciiDigits(candidate.substr(colon + 1))) {
            candidate = candidate.substr(0, colon);
        }
        host = std::string(candidate);
    }
    if (host.empty()) {
        return {};
    }
    if (host.size() > 1 && host.back() == '.') {
        host.pop_back(); // one trailing root dot is trivia, not a label
    }
    // 3. Abbreviation: a multi-label DNS hostname yields its SECOND-TO-LAST
    // label (the design-pick host token: api.openai.com -> "openai"); a
    // single label or an IP literal yields the whole host.
    std::string abbrev;
    const std::size_t last_dot = host.rfind('.');
    if (last_dot != std::string::npos && last_dot > 0 &&
        !LooksLikeIPv4OpenAiHost(host)) {
        const std::size_t prev_dot = host.rfind('.', last_dot - 1);
        const std::size_t label_start = (prev_dot == std::string::npos) ? 0 : prev_dot + 1;
        abbrev = AsciiLowerOpenAiLabel(host.substr(label_start, last_dot - label_start));
    } else {
        abbrev = AsciiLowerOpenAiLabel(host);
    }
    // 4. Cap: 24 UTF-8 bytes on a code-point boundary; the "…" suffix counts
    // toward the cap, so a truncated form is at most 24 bytes total.
    constexpr std::size_t kMaxOpenAiHostAbbrevBytes = 24;
    if (abbrev.size() <= kMaxOpenAiHostAbbrevBytes) {
        return abbrev;
    }
    constexpr std::string_view kEllipsis = "\xE2\x80\xA6"; // U+2026
    return CapUserLanguageField(abbrev, kMaxOpenAiHostAbbrevBytes - kEllipsis.size()) +
           std::string(kEllipsis);
}

std::string MakeOpenAiProfileName(std::string_view host_abbrev,
                                  std::string_view model,
                                  std::string_view name_template) {
    // The empty-side rules collapse the template entirely (design-pick §7):
    // no connector fragment (" / ") may survive a missing side.
    if (host_abbrev.empty() && model.empty()) {
        return {};
    }
    std::string out;
    if (host_abbrev.empty()) {
        out.assign(model);
    } else if (model.empty()) {
        out.assign(host_abbrev);
    } else {
        out.reserve(name_template.size() + host_abbrev.size() + model.size());
        for (std::size_t i = 0; i < name_template.size();) {
            if (name_template.compare(i, 3, "{h}") == 0) {
                out.append(host_abbrev);
                i += 3;
            } else if (name_template.compare(i, 3, "{m}") == 0) {
                out.append(model);
                i += 3;
            } else {
                out.push_back(name_template[i]);
                ++i;
            }
        }
    }
    return CapUserLanguageField(out, kMaxOpenAiProfileNameBytes);
}

std::string MakeUniqueOpenAiProfileName(const std::vector<OpenAiProfile>& existing,
                                        std::string_view base_name) {
    const auto name_taken = [&existing](std::string_view name) {
        for (const OpenAiProfile& profile : existing) {
            if (profile.name == name) {
                return true;
            }
        }
        return false;
    };
    // The capped base itself is the first candidate (a base within the cap
    // returns unchanged when free).
    std::string candidate = CapUserLanguageField(base_name, kMaxOpenAiProfileNameBytes);
    if (!name_taken(candidate)) {
        return candidate;
    }
    // " (2)", " (3)" … : the suffix is always kept whole — the base is
    // truncated to cap-minus-suffix on a code-point boundary first, so the
    // result can never exceed kMaxOpenAiProfileNameBytes.
    for (int n = 2;; ++n) {
        const std::string suffix = " (" + std::to_string(n) + ")";
        candidate = CapUserLanguageField(base_name, kMaxOpenAiProfileNameBytes - suffix.size());
        candidate.append(suffix);
        if (!name_taken(candidate)) {
            return candidate;
        }
    }
}

std::size_t PlanOpenAiProfileUpsert(const std::vector<OpenAiProfile>& existing,
                                    const OpenAiConfig& candidate_identity) {
    // Storage identity (design-pick item 3): base_url ASCII case-INSENSITIVE
    // (hosts are case-insensitive; the scheme/host case of a hand-typed URL
    // must not fork one logical endpoint into two profiles), model case-
    // SENSITIVE (model ids are opaque tokens — "GPT" and "gpt" are different
    // models to a server).
    for (std::size_t i = 0; i < existing.size(); ++i) {
        if (EqualsIgnoreCaseAscii<char>(existing[i].cfg.base_url,
                                        candidate_identity.base_url) &&
            existing[i].cfg.model == candidate_identity.model) {
            return i;
        }
    }
    return existing.size(); // no match: the caller appends
}

LanguageMenuView BuildLanguageMenuView(LanguageEngine engine,
                                      bool include_auto,
                                      const std::vector<UserLanguage>& user_languages) {
    LanguageMenuView view;
    // D5 "내 언어 group atop CLOUD menus": under engine_type=auto the menus
    // render the Google list (P8b tray idiom: TrayLanguageEngineFor maps the
    // auto row to Google), so the MENU view resolves auto to Google.
    // Deliberately different from GetLanguagesForEngine(Auto) == HyMt2, which
    // is the ROUTING view: menus and routing are two views with two purposes.
    const LanguageEngine menu_engine =
        (engine == LanguageEngine::Auto) ? LanguageEngine::Google : engine;
    const std::vector<const LanguageInfo*>& base = GetLanguagesForEngine(menu_engine, include_auto);
    view.registry.assign(base.begin(), base.end());
    if (menu_engine == LanguageEngine::HyMt2) {
        return view; // D7: official set only - no custom row, no probe
    }
    std::uint32_t required_bit = kLangUserGguf;
    if (menu_engine == LanguageEngine::Google) {
        required_bit = kLangGoogle;
    } else if (menu_engine == LanguageEngine::OpenAi) {
        required_bit = kLangOpenAi;
    }
    for (const UserLanguage& language : user_languages) {
        if (view.user_group.size() >= kMaxUserLanguages) {
            break;
        }
        const std::string stored_name = UserLanguageStoredName(language);
        const std::string_view stored_trimmed = TrimAsciiSpaceView(stored_name);
        if (stored_trimmed.empty()) {
            continue; // unnamed entry: nothing to render
        }
        // 261116_0003 P9a fix PR9-01: the user group dedupes by resolved CODE
        // (the asserted contract: "first occurrence of a code wins"); a
        // code-less (free-form) entry falls back to name-level dedupe. The old
        // stored-name comparison let two same-code entries with different
        // names both render.
        const bool has_code = !language.code.empty();
        bool duplicate = false;
        for (const LanguageMenuRow& existing : view.user_group) {
            if (existing.user == nullptr) {
                continue;
            }
            if (has_code) {
                if (!existing.user->code.empty() &&
                    EqualsIgnoreCaseAscii<char>(existing.user->code, language.code)) {
                    duplicate = true;
                    break;
                }
            } else if (existing.user->code.empty() &&
                       EqualsIgnoreCaseAscii<char>(
                           TrimAsciiSpaceView(UserLanguageStoredName(*existing.user)),
                           stored_trimmed)) {
                duplicate = true;
                break;
            }
        }
        if (duplicate) {
            continue; // first occurrence of a language wins (config order)
        }
        const LanguageInfo* row =
            language.code.empty() ? nullptr : FindLanguageByCode(language.code);
        if (row != nullptr && row->code == "AUTO") {
            row = nullptr; // auto-detect is never a target language
        }
        if (menu_engine == LanguageEngine::Google &&
            (row == nullptr || (row->engine_mask & required_bit) == 0)) {
            // D5/D6: Google serves only publisher-declared languages. A
            // free-form entry (no code) or a row without the Google bit cannot
            // be offered there - it stays in the free-form engines' menus.
            continue;
        }
        LanguageMenuRow menu_row;
        menu_row.registry = row;
        menu_row.user = &language;
        menu_row.group = LanguageMenuGroup::UserLanguage;
        if (row != nullptr) {
            // A language appears once per menu: the claimed registry row leaves
            // the registry section and moves into "내 언어".
            for (auto it = view.registry.begin(); it != view.registry.end(); ++it) {
                if (*it == row) {
                    view.registry.erase(it);
                    break;
                }
            }
        }
        view.user_group.push_back(menu_row);
    }
    return view;
}

// REQ-208/SEC-1 (session 260911_0002 T3, design 144800 §2.6 option (i)): the
// first-run privacy gate is exactly the negation of the persisted ack record.
// main.cpp fires the blocking MessageBoxW when this returns true and only then
// constructs the TranslationManager / starts worker+hook threads, so translation
// serving is gated on the notice by construction (light-gate 165600 Q4:
// "disclosure BEFORE any translation"). The predicate lives here, decoupled
// from the MessageBox, so TestReq208PrivacyNoticeGate pins it headlessly.
bool PrivacyNoticeOutstanding(bool privacy_notice_shown) {
    return !privacy_notice_shown;
}


namespace {

// 261229 W5: process-wide binding for GetAppConfig() (contract in config.hpp).
// wWinMain owns the ONE live AppConfig and binds it once after LoadFromFile();
// GUI helpers that never receive an AppConfig& (src/ui/text_zoom.cpp) read and
// write through this pointer. GUI-thread use only, like those helpers.
std::atomic<AppConfig*> g_app_config_instance{nullptr};

} // namespace

namespace config_detail {

// Unbound GetAppConfig() answer: a memory-only instance (unit tests, tools).
// It never loaded the user's file, so SaveToFile() refuses for it (see the
// guard below) - a test press of the zoom button must never rewrite the
// user's real config.json with compile-time defaults.
AppConfig& UnboundAppConfigFallback() {
    static AppConfig fallback;
    return fallback;
}

} // namespace config_detail

void SetAppConfigInstance(AppConfig* instance) noexcept {
    g_app_config_instance.store(instance, std::memory_order_release);
}

AppConfig& GetAppConfig() {
    AppConfig* bound = g_app_config_instance.load(std::memory_order_acquire);
    return bound ? *bound : UnboundAppConfigFallback();
}


// I4: thread-safe snapshot of the fields shared across UI/hook/worker threads.
AppConfig::Snapshot AppConfig::GetSnapshot() const {
    std::lock_guard<std::mutex> lock(mutex_);
    Snapshot s;
    s.engine_type = engine_type;
    s.source_language = source_language;
    s.target_language = target_language;
    s.drag_source_language = drag_source_language; // Phase 3 (I4: same lock)
    s.drag_target_language = drag_target_language;
    s.drag_target_pinned = drag_target_pinned;     // F2: provenance
    s.type_source_language = type_source_language;
    s.type_target_language = type_target_language;
    s.type_target_revision = type_target_revision_; // 261209_0001 U5
    s.drag_target_revision = drag_target_revision_;
    s.ui_language = ui_language; // R6 Phase 6: selector read-back
    s.ui_theme = ui_theme;
    s.auto_send = auto_send.load(std::memory_order_relaxed);
    s.sound_enabled = sound_enabled.load(std::memory_order_relaxed);
    s.back_translation_enabled = back_translation_enabled.load(std::memory_order_relaxed);
    s.drag_to_translate = drag_to_translate;
    s.explain_on_drag = explain_on_drag; // 261226_0001 Wave 2 Unit E
    s.explain_allow_openai_fallback = explain_allow_openai_fallback;
    s.explain_cloud_consent = explain_cloud_consent;
    s.explain_cloud_consent_origin = explain_cloud_consent_origin; // 261229
    s.explain_openai_model = explain_openai_model; // 261226_0001 F8
    // 261229_0002 Wave 5: the Explain leg's own effort + temperature pair.
    s.explain_reasoning_effort = openai.explain_reasoning_effort;
    s.explain_send_temperature = explain_send_temperature;
    s.explain_temperature = explain_temperature;
    s.openai_vision_trusted_models = openai_vision_trusted_models; // 261230
    s.explain_image_consent_once = explain_image_consent_once;      // 261231 FIX 2
    s.explain_image_consent_origin = explain_image_consent_origin;  // 261231 FIX 5
    s.explain_system_prompt = explain_system_prompt;
    s.account_auth_enabled = account_auth_enabled; // 261226_0001 Wave 3 Unit F
    s.telemetry_consent = telemetry_consent; // 261226_0001 Wave 4a Unit G
    s.telemetry_schema_version = telemetry_schema_version;
    s.telemetry_last_sent_utc_date = telemetry_last_sent_utc_date;
    s.telemetry_consent_at_utc = telemetry_consent_at_utc;
    s.telemetry_policy_version = telemetry_policy_version;
    s.telemetry_schema_hash = telemetry_schema_hash;
    s.telemetry_prompt_shown = telemetry_prompt_shown; // Wave 4a remediation P1-1
    s.telemetry_last_attempt_utc_date = telemetry_last_attempt_utc_date;
    s.smart_bypass_pulse = smart_bypass_pulse; // 261226_0001 Wave 0.2 Unit C
    s.badge_visible = badge_visible; // 261226_0001 Wave 1 follow-up Unit D2
    s.sandbox_shown = sandbox_shown; // 261226_0001 Wave 0.2 Unit C review remediation
    s.tutorial_shown = tutorial_shown; // 261226_0001 F6: first-run interactive tutorial
    // 261226_0001 Wave 0.2 Unit C review remediation (P2-8/P2-9): the OpenAI
    // provenance / strip identity reads happen on worker threads; copy the
    // active block's model and its matched profile name under the SAME mutex_
    // the locked OpenAI write verbs (SetOpenAiConfig / SetOpenAiProfiles) hold.
    s.openai_model = openai.model;
    s.openai_base_url = openai.base_url; // 261226_0001 reconciliation (item 2)
    {
        const std::size_t profile_index =
            PlanOpenAiProfileUpsert(openai_profiles, openai);
        if (profile_index < openai_profiles.size()) {
            s.openai_profile = openai_profiles[profile_index].name;
        }
    }
    s.user_model_id = user_model_id; // 261123_0001: Bug A worker-thread routing
    s.local_context_enabled = local_context_enabled; // 261123_0001 ctx-pilot
    s.custom_prompt_to_engine_enabled = custom_prompt_to_engine_enabled; // 261231 A4
    return s;
}

// I4: locked mutators for shared strings.
void AppConfig::SetEngineTypeName(std::string value) {
    std::lock_guard<std::mutex> lock(mutex_);
    engine_type = std::move(value);
}

// R6 Phase 6: ui_language is runtime-mutable via the tray selector; same I4
// locking discipline as the engine/language setters above.
void AppConfig::SetUiLanguage(std::string value) {
    std::lock_guard<std::mutex> lock(mutex_);
    ui_language = std::move(value);
}

std::string AppConfig::NormalizeUiTheme(std::string_view value) {
    while (!value.empty() && std::isspace(static_cast<unsigned char>(value.front()))) {
        value.remove_prefix(1);
    }
    while (!value.empty() && std::isspace(static_cast<unsigned char>(value.back()))) {
        value.remove_suffix(1);
    }
    if (EqualsIgnoreCaseAscii<char>(value, "editorial") || EqualsIgnoreCaseAscii<char>(value, "b")) {
        return "editorial";
    }
    if (EqualsIgnoreCaseAscii<char>(value, "monolith") || EqualsIgnoreCaseAscii<char>(value, "c")) {
        return "monolith";
    }
    return "fluent";
}

void AppConfig::SetUiTheme(std::string value) {
    std::lock_guard<std::mutex> lock(mutex_);
    ui_theme = NormalizeUiTheme(value);

}

// REQ-045 P4-5 (item 3a-2): locked write of the third-party .gguf registry id
// (same I4 discipline as SetUiLanguage; the field is serialized by
// ToJsonStringLocked under the same mutex).
void AppConfig::SetUserModelId(std::string value) {
    std::lock_guard<std::mutex> lock(mutex_);
    user_model_id = std::move(value);
}

// 261116_0003 P9c-1a: locked write of the OpenAI declared-language set (the
// member contract next to `openai`). Sanitization + publication happen INSIDE
// the lock, so the stored member and the engine-view snapshot can never hold
// different sets, and a concurrent SaveToFile() serialising the config cannot
// observe a half-applied edit. Lock order is mutex_ -> the snapshot mutex, the
// same order the load path uses; no path takes them the other way round.
std::vector<std::string> AppConfig::SetOpenAiDeclaredLanguages(
    std::vector<std::string> declared) {
    std::lock_guard<std::mutex> lock(mutex_);
    openai_declared_languages = PublishOpenAiDeclaredLanguages(declared);
    return openai_declared_languages;
}

// 261226_0001 F8: the model-id history normalizer (the ONE rule the load path,
// this verb and the settings dialog share). Trim, drop empty, dedupe exactly
// (model ids are case-sensitive), keep the first occurrence, stop at the cap.
std::vector<std::string> NormalizeOpenAiModelHistory(std::vector<std::string> models) {
    std::vector<std::string> out;
    out.reserve(models.size() < kOpenAiModelHistoryCap ? models.size()
                                                        : kOpenAiModelHistoryCap);
    for (std::string& raw : models) {
        if (out.size() >= kOpenAiModelHistoryCap) break;
        std::size_t begin = 0;
        std::size_t end = raw.size();
        while (begin < end &&
               (raw[begin] == ' ' || raw[begin] == '\t' || raw[begin] == '\r' ||
                raw[begin] == '\n')) {
            ++begin;
        }
        while (end > begin &&
               (raw[end - 1] == ' ' || raw[end - 1] == '\t' || raw[end - 1] == '\r' ||
                raw[end - 1] == '\n')) {
            --end;
        }
        if (begin == end) continue;
        std::string token = raw.substr(begin, end - begin);
        if (std::find(out.begin(), out.end(), token) != out.end()) continue;
        out.push_back(std::move(token));
    }
    return out;
}

// 261226_0001 F8: the locked write surface for the model-id history (same
// discipline as SetOpenAiDeclaredLanguages: mutex_ is the SAME lock the
// serialiser holds while it iterates the vector).
void AppConfig::SetOpenAiModelHistory(std::vector<std::string> models) {
    std::lock_guard<std::mutex> lock(mutex_);
    openai_model_history = NormalizeOpenAiModelHistory(std::move(models));
}

// 261230 (vision trust): the ONE encoding of a trust entry. Binds the canonical
// origin AND the model id in a single "origin|model" string. An empty origin,
// an empty model, or a '|' inside either part yields "" (an unusable key is
// never stored and never matches), so the separator can never be forged to
// cross a provider or model boundary.
std::string MakeOpenAiVisionTrustKey(std::string_view origin, std::string_view model) {
    if (origin.empty() || model.empty()) return {};
    if (origin.find('|') != std::string_view::npos ||
        model.find('|') != std::string_view::npos) {
        return {};
    }
    if (origin.size() + 1 + model.size() > kOpenAiVisionTrustEntryMaxBytes) return {};
    std::string key;
    key.reserve(origin.size() + 1 + model.size());
    key.append(origin);
    key.push_back('|');
    key.append(model);
    return key;
}

// 261230: the trust-list normalizer (the ONE rule the load path and the locked
// verb share). Trim surrounding ASCII whitespace, drop empty entries, drop
// entries without both an origin and a model part (and over-cap entries),
// dedupe exactly, keep the first occurrence, stop at the cap.
std::vector<std::string> NormalizeOpenAiVisionTrustedModels(std::vector<std::string> entries) {
    std::vector<std::string> out;
    out.reserve(entries.size() < kOpenAiVisionTrustedModelsCap
                    ? entries.size()
                    : kOpenAiVisionTrustedModelsCap);
    for (std::string& raw : entries) {
        if (out.size() >= kOpenAiVisionTrustedModelsCap) break;
        std::size_t begin = 0;
        std::size_t end = raw.size();
        while (begin < end &&
               (raw[begin] == ' ' || raw[begin] == '\t' || raw[begin] == '\r' ||
                raw[begin] == '\n')) {
            ++begin;
        }
        while (end > begin &&
               (raw[end - 1] == ' ' || raw[end - 1] == '\t' || raw[end - 1] == '\r' ||
                raw[end - 1] == '\n')) {
            --end;
        }
        if (begin == end) continue;
        std::string token = raw.substr(begin, end - begin);
        if (token.size() > kOpenAiVisionTrustEntryMaxBytes) continue;
        const std::size_t bar = token.find('|');
        if (bar == std::string::npos || bar == 0 || bar + 1 >= token.size()) continue;
        if (token.find('|', bar + 1) != std::string::npos) continue;
        if (std::find(out.begin(), out.end(), token) != out.end()) continue;
        out.push_back(std::move(token));
    }
    return out;
}

// 261230: does `trusted` hold the exact "origin|model" entry? Both parts must
// match: a trust entry never applies across providers or across models.
bool IsOpenAiVisionTrusted(const std::vector<std::string>& trusted, std::string_view origin,
                           std::string_view model) {
    const std::string key = MakeOpenAiVisionTrustKey(origin, model);
    if (key.empty()) return false;
    return std::find(trusted.begin(), trusted.end(), key) != trusted.end();
}

// 261230 (vision trust): the locked write surface for the trust list (same
// discipline as SetOpenAiModelHistory: mutex_ is the SAME lock the serialiser
// holds while it iterates the vector). One entry per confirm click; the
// normalizer dedupes a repeat grant.
std::vector<std::string> AppConfig::AddOpenAiVisionTrustedModel(const std::string& origin,
                                                                const std::string& model) {
    const std::string key = MakeOpenAiVisionTrustKey(origin, model);
    std::lock_guard<std::mutex> lock(mutex_);
    if (!key.empty()) {
        openai_vision_trusted_models.push_back(key);
        openai_vision_trusted_models =
            NormalizeOpenAiVisionTrustedModels(openai_vision_trusted_models);
    }
    return openai_vision_trusted_models;
}

// 261231 FIX 2: the locked write surface for the one-time image-send consent
// record (same discipline as AddOpenAiVisionTrustedModel: mutex_ is the lock
// ToJsonStringLocked()/SaveToFile() hold while they serialise the block). The
// in-memory value flips immediately, so the rest of this session skips the
// consent card even when the caller's SaveToFile() fails.
void AppConfig::SetExplainImageConsentOnce(bool value, const std::string& origin) {
    std::lock_guard<std::mutex> lock(mutex_);
    explain_image_consent_once = value;
    if (value) {
        explain_image_consent_origin = origin;
    } else {
        explain_image_consent_origin.clear();
    }
}

// ---- 261122_0001 fix-A1 R1-02 BEGIN openai_profiles write surface ---------
// The locked write surface for the profile library (member contract next to
// the member). The lock is the SAME mutex_ ToJsonStringLocked()/SaveToFile()
// hold while they iterate the vector, so a GUI-thread fold edit can no longer
// interleave with an off-thread save (the R1-02 race: GUI-thread move-assign
// vs SaveToFile() iteration). openai_profiles_set is marked on EVERY call,
// including an empty fold: "the user deleted every profile" must survive the
// next save (the writer emits an explicit []) and the reload after it (R1-12).
// The B-U5 write-surface pin in tests/openai_profile_tests.inc scans this
// region; the FromJsonString load path (already under mutex_) is the one
// documented writer outside it.
void AppConfig::SetOpenAiProfiles(std::vector<OpenAiProfile> profiles) {
    std::lock_guard<std::mutex> lock(mutex_);
    openai_profiles = std::move(profiles);
    openai_profiles_set = true;
}
// ---- 261122_0001 fix-A1 R1-02 END openai_profiles write surface -----------

// ---- 261122_0001 fix-E R2-N2 BEGIN openai block write surface -------------
// The locked write surface for the active "openai" block (member contract
// next to the member). The lock is the SAME mutex_ ToJsonStringLocked()/
// SaveToFile() hold while they serialise the block, so the GUI-thread
// settings-dialog write can no longer interleave with an off-thread save
// (the round-2 N2 race: a direct member assignment vs SaveToFile()
// iteration — the same PR9-12 class fix-A1 closed for openai_profiles, on
// this older REQ-045/047/051-era member). The fix-E write-surface pin in
// tests/openai_profile_tests.inc scans this region; the FromJsonString load
// path (ParseOpenAiBlock -> ApplyOpenAiConfigPair, already under mutex_)
// is the one documented writer outside it.
void AppConfig::SetOpenAiConfig(OpenAiConfig block) {
    std::lock_guard<std::mutex> lock(mutex_);
    openai = std::move(block);
}
// ---- 261122_0001 fix-E R2-N2 END openai block write surface ---------------

// ---- V10F-R1 F-17 BEGIN http consent origin write surface ------------------
// The locked write/read surface for the persisted openai-block
// "http_consent_origin" scope (member contract next to the member). Same
// mutex_ ToJsonStringLocked()/SaveToFile() hold while they serialise the
// openai block, so a GUI-thread consent write can never interleave with an
// off-thread save iteration (the fix-E R2-N2 / BUG-08 class). The
// FromJsonString load path is the one documented writer outside this verb
// (under mutex_).
void AppConfig::SetHttpConsentOrigin(std::string origin) {
    std::lock_guard<std::mutex> lock(mutex_);
    openai_http_consent_origin = std::move(origin);
}

std::string AppConfig::GetHttpConsentOrigin() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return openai_http_consent_origin;
}
// ---- V10F-R1 F-17 END http consent origin write surface --------------------

// ---- 261128_0001 (v0.10.11) openai temperature write surface ---------------
// The locked write/read surface for the persisted openai-block "send_
// temperature" / "temperature" pair (member contract next to the members).
// Same mutex_ ToJsonStringLocked()/SaveToFile() hold while they serialise the
// openai block, so a GUI-thread settings write can never interleave with an
// off-thread save iteration (the fix-E R2-N2 / BUG-08 class). The
// FromJsonString load path is the one documented writer outside these verbs
// (under mutex_, through ParseOpenAiTemperatureControls). SetOpenAiTemperature
// applies ClampOpenAiTemperature — byte-identical to the load choke — so a
// verb-written value survives save/load unchanged (the SetSamplingParams
// contract).
void AppConfig::SetOpenAiSendTemperature(bool enabled) {
    std::lock_guard<std::mutex> lock(mutex_);
    openai_send_temperature = enabled;
}

void AppConfig::SetOpenAiTemperature(float value) {
    std::lock_guard<std::mutex> lock(mutex_);
    openai_temperature = ClampOpenAiTemperature(value);
}

bool AppConfig::GetOpenAiSendTemperature() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return openai_send_temperature;
}

float AppConfig::GetOpenAiTemperature() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return openai_temperature;
}
// ---- 261128_0001 openai temperature write surface END ----------------------

namespace {
bool SystemPromptScopeInvalid(const SystemPromptScopeState& state) {
    return state.mode == SystemPromptMode::Invalid;
}
} // namespace

bool AppConfig::HasInvalidSystemPromptsLocked() const {
    if (system_prompt_presets_invalid) return true;
    for (const auto& preset : system_prompt_presets) {
        if (preset.invalid) return true;
    }
    if (SystemPromptScopeInvalid(common_system_prompt) ||
        SystemPromptScopeInvalid(openai_prompt) ||
        SystemPromptScopeInvalid(local_prompt) ||
        SystemPromptScopeInvalid(user_gguf_prompt)) {
        return true;
    }
    for (const auto& profile : openai_profiles) {
        if (SystemPromptScopeInvalid(profile.prompt)) return true;
    }
    return false;
}

bool AppConfig::HasInvalidSystemPrompts() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return HasInvalidSystemPromptsLocked();
}

bool AppConfig::HasInvalidSystemPromptPresets() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return system_prompt_presets_invalid ||
           std::any_of(system_prompt_presets.begin(), system_prompt_presets.end(),
                       [](const SystemPromptPresetEntry& entry) { return entry.invalid; });
}

bool AppConfig::SetSystemPromptPreset(std::size_t slot,
                                      SystemPromptPresetEntry entry) {
    if (slot >= kSystemPromptPresetSlots) return false;
    entry.occupied = true;
    if (!entry.invalid &&
        (entry.name.size() > kMaxSystemPromptPresetNameBytes ||
         entry.text.size() > kMaxSystemPromptConfigBytes)) {
        return false;
    }
    std::lock_guard<std::mutex> lock(mutex_);
    // 261205_0002 fix round 1 (R1-02/R1-12): every accepted slot Set is an
    // explicit bank edit and clears a malformed-container flag. Other slots
    // remain untouched, so their individual Invalid entries still block save.
    // Fix round 2 (R2-03): the true->false container-flag transition is
    // DIAG_F-logged (shape only) so a repair is distinguishable from a wash.
    if (system_prompt_presets_invalid) {
        DIAG_F("CFG/SPreset/001: preset-bank invalid flag true->false "
               "verb=SetSystemPromptPreset slot=%d\n", static_cast<int>(slot));
    }
    system_prompt_presets_set = true;
    system_prompt_presets_invalid = false;
    system_prompt_presets[slot] = std::move(entry);
    return true;
}

std::optional<SystemPromptPresetSnapshot> AppConfig::SnapshotSystemPromptPreset(
    std::size_t slot) const {
    if (slot >= kSystemPromptPresetSlots) return std::nullopt;
    std::lock_guard<std::mutex> lock(mutex_);
    SystemPromptPresetSnapshot snapshot;
    snapshot.slot = slot;
    snapshot.entry = system_prompt_presets[slot];
    snapshot.bank_was_touched = system_prompt_presets_set;
    // 261205_0002 R3-01: capture the container flag, not the aggregate predicate.
    snapshot.bank_was_invalid = system_prompt_presets_invalid;
    return snapshot;
}

bool AppConfig::RollbackSystemPromptPreset(SystemPromptPresetSnapshot snapshot) {
    const std::size_t slot = snapshot.slot;
    if (slot >= kSystemPromptPresetSlots) return false;
    std::lock_guard<std::mutex> lock(mutex_);
    // 261205_0002 R3-03/R4-02: the reachable rollback transitions are logged
    // (shape only) and the flags are restored to the exact pre-mutation pair.
    // The touched false->true case is unreachable in production (no mutation
    // verb clears the flag after a snapshot taken while it was set), so it
    // carries no branch; only the invalid false->true (004) and the touched
    // true->false (005) transitions can occur here.
    if (!system_prompt_presets_invalid && snapshot.bank_was_invalid) {
        DIAG_F("CFG/SPreset/004: preset-bank invalid flag false->true "
               "verb=RollbackSystemPromptPreset slot=%d\n", static_cast<int>(slot));
    }
    if (system_prompt_presets_set && !snapshot.bank_was_touched) {
        DIAG_F("CFG/SPreset/005: preset-bank touched flag true->false "
               "verb=RollbackSystemPromptPreset slot=%d\n", static_cast<int>(slot));
    }
    system_prompt_presets[slot] = std::move(snapshot.entry);
    system_prompt_presets_set = snapshot.bank_was_touched;
    system_prompt_presets_invalid = snapshot.bank_was_invalid;
    return true;
}

bool AppConfig::ClearSystemPromptPreset(std::size_t slot) {
    if (slot >= kSystemPromptPresetSlots) return false;
    std::lock_guard<std::mutex> lock(mutex_);
    // 261205_0002 fix round 2 (R2-03): explicit slot Clear is a repair verb —
    // it clears the container flag by design (R1-02) and logs the transition.
    if (system_prompt_presets_invalid) {
        DIAG_F("CFG/SPreset/002: preset-bank invalid flag true->false "
               "verb=ClearSystemPromptPreset slot=%d\n", static_cast<int>(slot));
    }
    system_prompt_presets[slot] = {};
    system_prompt_presets_set = true;
    // 261205_0002 fix round 1 (R1-02): an explicit slot Clear is the same
    // container repair as Set; unrelated invalid slots still fail closed.
    system_prompt_presets_invalid = false;
    return true;
}

// ---- 261203_0001 SP-1 BEGIN system-prompt scope write surface --------------
// The locked write surface for the four persisted system-prompt scopes
// (member contract next to the members — the same mutex_ ToJsonStringLocked()
// / SaveToFile() hold while they serialise these scopes, the fix-E R2-N2
// class). Each verb applies the 16 KiB code-point-boundary WRITE cap, so a
// verb-written value survives save/load unchanged. A default/Inherit state is
// the per-scope Reset: the fold clears
// and the keys disappear on the next save. The FromJsonString load path is
// the one documented writer outside these verbs.
void AppConfig::SetCommonSystemPrompt(SystemPromptScopeState state) {
    std::lock_guard<std::mutex> lock(mutex_);
    state.text = CapOpenAiConfigField(state.text, kMaxSystemPromptConfigBytes);
    common_system_prompt = std::move(state);
}

void AppConfig::SetOpenAiSystemPrompt(SystemPromptScopeState state) {
    std::lock_guard<std::mutex> lock(mutex_);
    state.text = CapOpenAiConfigField(state.text, kMaxSystemPromptConfigBytes);
    openai_prompt = std::move(state);
}

void AppConfig::SetLocalSystemPrompt(SystemPromptScopeState state) {
    std::lock_guard<std::mutex> lock(mutex_);
    state.text = CapOpenAiConfigField(state.text, kMaxSystemPromptConfigBytes);
    local_prompt = std::move(state);
}

void AppConfig::SetUserGgufSystemPrompt(SystemPromptScopeState state) {
    std::lock_guard<std::mutex> lock(mutex_);
    state.text = CapOpenAiConfigField(state.text, kMaxSystemPromptConfigBytes);
    user_gguf_prompt = std::move(state);
}
// ---- 261203_0001 SP-1 END system-prompt scope write surface ----------------

// ---- V10F (BUG-08, 261122_0002 P1-U4) engine_host block write surface -----
// The locked write surface for the persisted "engine_host" block (member
// contract next to the member). Same mutex_ the whole-config serialiser
// holds, so the GUI-thread settings write can no longer interleave with an
// off-thread SaveToFile() iteration (the fix-E R2-N2 class on this older
// REQ-043-era member). The FromJsonString load path is the one documented
// writer outside this verb (field-by-field under mutex_).
void AppConfig::SetEngineHostConfig(EngineHostConfig block) {
    std::lock_guard<std::mutex> lock(mutex_);
    engine_host = std::move(block);
}

EngineHostConfig AppConfig::GetEngineHostConfig() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return engine_host;
}
// ---- V10F BUG-08 END engine_host block write surface ----------------------

// ---- V10F-R1 F-02 BEGIN hub-applied field write surface -------------------
// The locked write surface for the settings-hub-applied hotkey_*/sampling/
// diag_log_* fields and the 261123_0001 ctx-pilot local-context switch. Same
// mutex_ ToJsonStringLocked()/SaveToFile() hold while
// they serialise these fields, so the GUI-thread hub writes can never
// interleave with an off-thread save iteration (the BUG-08 / fix-E class the
// R4 call sites now route through). The FromJsonString load path remains the
// documented writer outside these verbs.
void AppConfig::SetHotkeyToggle(std::string value) {
    // Verbatim storage, exactly like the load branch: the pure ParseHotkey
    // seam in hook Start() owns validation and falls back to the default
    // spec, so a junk stored value can never disable the flow.
    std::lock_guard<std::mutex> lock(mutex_);
    hotkey_toggle = std::move(value);
}

void AppConfig::SetHotkeyLang(std::string value) {
    std::lock_guard<std::mutex> lock(mutex_);
    hotkey_lang = std::move(value);
}

void AppConfig::SetHotkeyMode(std::string value) {
    std::lock_guard<std::mutex> lock(mutex_);
    hotkey_mode = std::move(value);
}

void AppConfig::SetHotkeySelectionTranslate(std::string value) {
    std::lock_guard<std::mutex> lock(mutex_);
    hotkey_selection_translate = std::move(value);
}

// 261226_0001 Wave 2 Unit E: the Explain locked verbs (F-02/I4 discipline).
void AppConfig::SetExplainOnDrag(bool enabled) {
    std::lock_guard<std::mutex> lock(mutex_);
    explain_on_drag = enabled;
}

void AppConfig::SetExplainAllowOpenAiFallback(bool enabled) {
    std::lock_guard<std::mutex> lock(mutex_);
    explain_allow_openai_fallback = enabled;
}

void AppConfig::SetExplainCloudConsent(bool consent) {
    std::lock_guard<std::mutex> lock(mutex_);
    explain_cloud_consent = consent;
}

// 261229: the origin companion of the dedicated consent (same F-02/I4
// discipline). A plain canonical-origin string; no validation beyond the
// JSON escaping the writer applies — a mismatched value must fail CLOSED at
// the egress gate, never be "repaired" here.
void AppConfig::SetExplainCloudConsentOrigin(std::string origin) {
    std::lock_guard<std::mutex> lock(mutex_);
    explain_cloud_consent_origin = std::move(origin);
}

// 261226_0001 F8: the Explain model override (member contract next to the
// member). A plain single-token model id: no validation beyond the JSON
// escaping the writer applies — a custom deployment name must survive verbatim.
void AppConfig::SetExplainOpenAiModel(std::string model) {
    std::lock_guard<std::mutex> lock(mutex_);
    explain_openai_model = std::move(model);
}

std::string AppConfig::GetExplainOpenAiModel() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return explain_openai_model;
}

// 261229_0002 Wave 5: the Explain leg's own effort + temperature pair. The
// effort is a free string (no whitelist — a gateway may advertise efforts this
// client does not know); 261229_0002 R1: the verb clamps at the SAME 64-char
// cap as the load choke (ParseOpenAiBlock), so a verb-written over-cap value
// cannot survive save/load in a different shape.
// The pair's temperature clamps through the SAME ClampOpenAiTemperature choke
// as the translate pair (verb clamp == load clamp), so a verb-written value
// survives save/load unchanged.
void AppConfig::SetExplainReasoningEffort(std::string effort) {
    constexpr std::size_t kMaxExplainReasoningEffortChars = 64;
    if (effort.size() > kMaxExplainReasoningEffortChars) {
        effort.resize(kMaxExplainReasoningEffortChars);
    }
    std::lock_guard<std::mutex> lock(mutex_);
    openai.explain_reasoning_effort = std::move(effort);
}

std::string AppConfig::GetExplainReasoningEffort() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return openai.explain_reasoning_effort;
}

void AppConfig::SetExplainSendTemperature(bool enabled) {
    std::lock_guard<std::mutex> lock(mutex_);
    explain_send_temperature = enabled;
}

bool AppConfig::GetExplainSendTemperature() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return explain_send_temperature;
}

void AppConfig::SetExplainTemperature(float value) {
    std::lock_guard<std::mutex> lock(mutex_);
    explain_temperature = ClampOpenAiTemperature(value);
}

float AppConfig::GetExplainTemperature() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return explain_temperature;
}

void AppConfig::SetExplainSystemPrompt(std::string text) {
    std::lock_guard<std::mutex> lock(mutex_);
    explain_system_prompt = CapOpenAiConfigField(text, kMaxSystemPromptConfigBytes);
}

std::string AppConfig::GetExplainSystemPrompt() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return explain_system_prompt;
}

void AppConfig::SetAccountAuthEnabled(bool enabled) {
    std::lock_guard<std::mutex> lock(mutex_);
    account_auth_enabled = enabled;
}

// 270101 W1R-3C: SetAccountNewsOptin removed with the dead account_news_optin
// key (zero production callers; the Hub toggle never landed).

// 261226_0001 Wave 4a Unit G (T4a telemetry): locked verbs for the six additive
// telemetry keys (same F-02/I4 discipline as the account verbs above).
void AppConfig::SetTelemetryConsent(std::string consent) {
    std::lock_guard<std::mutex> lock(mutex_);
    telemetry_consent = std::move(consent);
}

void AppConfig::SetTelemetrySchemaVersion(int version) {
    std::lock_guard<std::mutex> lock(mutex_);
    telemetry_schema_version = version;
}

void AppConfig::SetTelemetryLastSentUtcDate(std::string date) {
    std::lock_guard<std::mutex> lock(mutex_);
    telemetry_last_sent_utc_date = std::move(date);
}

void AppConfig::SetTelemetryConsentAtUtc(std::string at_utc) {
    std::lock_guard<std::mutex> lock(mutex_);
    telemetry_consent_at_utc = std::move(at_utc);
}

void AppConfig::SetTelemetryPolicyVersion(std::string policy_version) {
    std::lock_guard<std::mutex> lock(mutex_);
    telemetry_policy_version = std::move(policy_version);
}

void AppConfig::SetTelemetrySchemaHash(std::string schema_hash) {
    std::lock_guard<std::mutex> lock(mutex_);
    telemetry_schema_hash = std::move(schema_hash);
}

void AppConfig::SetTelemetryPromptShown(bool shown) {
    std::lock_guard<std::mutex> lock(mutex_);
    telemetry_prompt_shown = shown;
}

void AppConfig::SetTelemetryLastAttemptUtcDate(std::string date) {
    std::lock_guard<std::mutex> lock(mutex_);
    telemetry_last_attempt_utc_date = std::move(date);
}

void AppConfig::SetTelemetryConsentRecord(std::string consent, int schema_version,
                                          std::string consent_at_utc,
                                          std::string policy_version,
                                          std::string schema_hash) {
    std::lock_guard<std::mutex> lock(mutex_);
    telemetry_consent = std::move(consent);
    telemetry_schema_version = schema_version;
    telemetry_consent_at_utc = std::move(consent_at_utc);
    telemetry_policy_version = std::move(policy_version);
    telemetry_schema_hash = std::move(schema_hash);
}

void AppConfig::SetHotkeyExplainSelection(std::string value) {
    std::lock_guard<std::mutex> lock(mutex_);
    hotkey_explain_selection = std::move(value);
}

// 261226_0001 Wave 2 Unit E: the locked OpenAI block READ for the off-GUI
// Explain worker (same mutex_ the serialiser and SetOpenAiConfig hold).
OpenAiConfig AppConfig::GetOpenAiConfig() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return openai;
}

void AppConfig::SetSamplingParams(float temperature_in, float top_p_in, int top_k_in,
                                  float repetition_penalty_in) {
    std::lock_guard<std::mutex> lock(mutex_);
    // The load-branch clamps verbatim (the FromJsonString sampling choke
    // point): applying them here keeps a verb-written value identical after
    // the save/load round trip. (The parameters carry an _in suffix: plain
    // names shadow the same-named members, /W4 C4458.)
    this->temperature = (std::isfinite(temperature_in) && temperature_in >= 0.0f)
                            ? (temperature_in > 2.0f ? 2.0f : temperature_in)
                            : 0.0f;
    this->top_p = (std::isfinite(top_p_in) && top_p_in > 0.0f && top_p_in <= 1.0f) ? top_p_in : 0.6f;
    this->top_k = (top_k_in >= 0 && top_k_in <= 1000) ? top_k_in : 20;
    this->repetition_penalty =
        (std::isfinite(repetition_penalty_in) && repetition_penalty_in >= 1.0f &&
         repetition_penalty_in <= 2.0f)
            ? repetition_penalty_in
            : 1.0f;
}

void AppConfig::SetDiagLogEnabled(bool enabled) {
    std::lock_guard<std::mutex> lock(mutex_);
    diag_log_enabled = enabled;
}

void AppConfig::SetDiagLogContent(bool content) {
    std::lock_guard<std::mutex> lock(mutex_);
    diag_log_content = content;
}

// 261123_0001 ctx-pilot: locked write of the local translate-context switch
// (the F-02 surface above: same mutex_ the whole-config serialiser holds, so
// the settings-hub checkbox write can never interleave with an off-thread
// save iteration).
void AppConfig::SetLocalContextEnabled(bool enabled) {
    std::lock_guard<std::mutex> lock(mutex_);
    local_context_enabled = enabled;
}

// 261231 A4: locked write of the local custom-prompt kill switch (same F-02
// discipline as SetLocalContextEnabled above).
void AppConfig::SetCustomPromptToEngineEnabled(bool enabled) {
    std::lock_guard<std::mutex> lock(mutex_);
    custom_prompt_to_engine_enabled = enabled;
}

// 261226_0001 Wave 0.2 Unit C: locked write of the Smart-Bypass pulse switch
// (the same F-02 discipline as SetLocalContextEnabled above: the same mutex_
// the whole-config serialiser holds, so a runtime toggle can never interleave
// with an off-thread save iteration).
void AppConfig::SetSmartBypassPulse(bool enabled) {
    std::lock_guard<std::mutex> lock(mutex_);
    smart_bypass_pulse = enabled;
}

// 261226_0001 Wave 1 follow-up Unit D2: same locked-verb discipline as
// SetSmartBypassPulse, shared by the hub, tray and direct double-click paths.
void AppConfig::SetBadgeVisible(bool visible) {
    std::lock_guard<std::mutex> lock(mutex_);
    badge_visible = visible;
}

// 261226_0001 Wave 0.2 Unit C review remediation (P1-2): locked write of the
// first-run sandbox record (the same F-02/I4 discipline as SetSmartBypassPulse
// above). wWinMain calls this ONLY after the card window was created.
void AppConfig::SetSandboxShown(bool shown) {
    std::lock_guard<std::mutex> lock(mutex_);
    sandbox_shown = shown;
}

// 261226_0001 F6: locked write of the first-run interactive tutorial record
// (same locked-verb discipline as SetSandboxShown above). wWinMain calls this
// ONLY at completion or skip — never before the tutorial has been shown.
void AppConfig::SetTutorialShown(bool shown) {
    std::lock_guard<std::mutex> lock(mutex_);
    tutorial_shown = shown;
}
// ---- V10F-R1 F-02 END hub-applied field write surface ---------------------

void AppConfig::SetSourceLanguage(std::string value) {
    std::lock_guard<std::mutex> lock(mutex_);
    source_language = std::move(value);
}

void AppConfig::SetTargetLanguage(std::string value) {
    std::lock_guard<std::mutex> lock(mutex_);
    target_language = std::move(value);
}

void AppConfig::SetLanguages(std::string source, std::string target) {
    std::lock_guard<std::mutex> lock(mutex_);
    source_language = std::move(source);
    target_language = std::move(target);
}

// Phase 3 (plan §2.3): locked pair mutators - both fields of one context
// update atomically under mutex_ so a snapshot never sees a half-applied pair.
// 261209_0001 U5: compare before either move, then advance only the target's
// own revision. Unsigned wrap makes a wrapped ledger identity fail closed.
void AppConfig::SetDragLanguages(std::string source, std::string target) {
    std::lock_guard<std::mutex> lock(mutex_);
    const bool target_changed = drag_target_language != target;
    drag_source_language = std::move(source);
    drag_target_language = std::move(target);
    if (target_changed) {
        ++drag_target_revision_;
    }
}

void AppConfig::SetTypeLanguages(std::string source, std::string target) {
    std::lock_guard<std::mutex> lock(mutex_);
    const bool target_changed = type_target_language != target;
    type_source_language = std::move(source);
    type_target_language = std::move(target);
    if (target_changed) {
        ++type_target_revision_;
    }
}

// F2 (session 260908_0003): plain bool under mutex_ (not std::atomic) - the
// same I4 discipline as the drag/type string fields it accompanies.
// 261209_0001 U5: provenance is independent of the target revision. Pin-only
// writes never advance drag_target_revision_.
void AppConfig::SetDragTargetPinned(bool pinned) {
    std::lock_guard<std::mutex> lock(mutex_);
    drag_target_pinned = pinned;
}

// ---- 261116_0003 P9b-3 PR9-12 BEGIN user_languages write surface --------
// The ONLY place this file mutates the user-language registry outside the load
// path (FromJsonString, which already holds mutex_). Every verb below takes the
// same mutex_ the whole-config serialiser takes, so a GUI edit can no longer
// interleave with a hook-thread / fx-worker SaveToFile() iteration. The P9b-3
// suite scans this region (markers included) to prove no other writer exists.
// Order of checks is deliberate: carrier (the edit would be discarded on save),
// then the entry exists, then the PR9-11 name verdict, then capacity.
bool AppConfig::HasUserLanguagesForwardCompatCarrierLocked() const {
    return !user_languages_forward_compat_json_.empty();
}

bool AppConfig::HasUserLanguagesForwardCompatCarrier() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return HasUserLanguagesForwardCompatCarrierLocked();
}

UserLanguageWriteResult AppConfig::AddUserLanguage(UserLanguage language) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (HasUserLanguagesForwardCompatCarrierLocked()) {
        return UserLanguageWriteResult::RefusedForwardCompatCarrier;
    }
    CleanUserLanguageNamesAtWrite(language);
    if (language.native_name.empty()) {
        return UserLanguageWriteResult::RejectedEmptyName; // the one required field
    }
    switch (ValidateUserLanguageName(language.native_name, language.english_name,
                                     user_languages)) {
        case UserLanguageNameVerdict::Reserved:
            return UserLanguageWriteResult::RejectedReservedName;
        case UserLanguageNameVerdict::Duplicate:
            return UserLanguageWriteResult::RejectedDuplicateName;
        case UserLanguageNameVerdict::Accepted:
            break;
    }
    if (user_languages.size() >= kMaxUserLanguages) {
        return UserLanguageWriteResult::RejectedCapacity;
    }
    user_languages.push_back(std::move(language));
    return UserLanguageWriteResult::Applied;
}

UserLanguageWriteResult AppConfig::UpdateUserLanguage(std::size_t index,
                                                      UserLanguage language) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (HasUserLanguagesForwardCompatCarrierLocked()) {
        return UserLanguageWriteResult::RefusedForwardCompatCarrier;
    }
    if (index >= user_languages.size()) {
        return UserLanguageWriteResult::RejectedNotFound;
    }
    CleanUserLanguageNamesAtWrite(language);
    if (language.native_name.empty()) {
        return UserLanguageWriteResult::RejectedEmptyName;
    }
    switch (ValidateUserLanguageName(language.native_name, language.english_name,
                                     user_languages, index)) {
        case UserLanguageNameVerdict::Reserved:
            return UserLanguageWriteResult::RejectedReservedName;
        case UserLanguageNameVerdict::Duplicate:
            return UserLanguageWriteResult::RejectedDuplicateName;
        case UserLanguageNameVerdict::Accepted:
            break;
    }
    user_languages[index] = std::move(language);
    return UserLanguageWriteResult::Applied;
}

UserLanguageWriteResult AppConfig::RemoveUserLanguage(std::size_t index) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (HasUserLanguagesForwardCompatCarrierLocked()) {
        return UserLanguageWriteResult::RefusedForwardCompatCarrier;
    }
    if (index >= user_languages.size()) {
        return UserLanguageWriteResult::RejectedNotFound;
    }
    user_languages.erase(user_languages.begin() + static_cast<std::ptrdiff_t>(index));
    return UserLanguageWriteResult::Applied;
}

// The stored-name address form (UserLanguageStoredName = the menu dispatch
// payload). FindUserLanguage is the app's single lookup; the offset back to a
// mutable entry keeps the const-correct public signature untouched.
namespace {

UserLanguage* FindMutableUserLanguage(std::vector<UserLanguage>& languages,
                                      std::string_view stored_name) {
    const UserLanguage* found = FindUserLanguage(languages, stored_name);
    if (found == nullptr) {
        return nullptr;
    }
    return &languages[static_cast<std::size_t>(found - languages.data())];
}

} // namespace

UserLanguageWriteResult AppConfig::RecordUserLanguageProbeResultFor(
    std::string_view stored_name,
    std::string_view engine,
    std::string_view model,
    const ProbeEvaluation& evaluation,
    std::string_view checked_at) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (HasUserLanguagesForwardCompatCarrierLocked()) {
        return UserLanguageWriteResult::RefusedForwardCompatCarrier;
    }
    UserLanguage* target = FindMutableUserLanguage(user_languages, stored_name);
    if (target == nullptr) {
        return UserLanguageWriteResult::RejectedNotFound;
    }
    const UserLanguageProbeKey key = MakeUserLanguageProbeKey(engine, model);
    if (key.engine.empty()) {
        return UserLanguageWriteResult::RejectedMissingProbeKey;
    }
    if (target->probes.size() >= kMaxUserLanguageProbes &&
        FindUserLanguageProbe(*target, key.engine, key.model) == nullptr) {
        // UpsertProbe would silently drop the new key at the cap; report it so
        // a re-test on a full cache is visible instead of a no-op.
        return UserLanguageWriteResult::RejectedCapacity;
    }
    RecordUserLanguageProbeResult(*target, key.engine, key.model, evaluation, checked_at);
    return UserLanguageWriteResult::Applied;
}

UserLanguageWriteResult AppConfig::RecordUserLanguageProbeOverrideFor(
    std::string_view stored_name,
    std::string_view engine,
    std::string_view model,
    UserLanguageProbeStatus status,
    std::string_view checked_at) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (HasUserLanguagesForwardCompatCarrierLocked()) {
        return UserLanguageWriteResult::RefusedForwardCompatCarrier;
    }
    if (status != UserLanguageProbeStatus::Supported &&
        status != UserLanguageProbeStatus::Unsupported) {
        return UserLanguageWriteResult::RejectedInvalidStatus; // an answer, not a state
    }
    UserLanguage* target = FindMutableUserLanguage(user_languages, stored_name);
    if (target == nullptr) {
        return UserLanguageWriteResult::RejectedNotFound;
    }
    const UserLanguageProbeKey key = MakeUserLanguageProbeKey(engine, model);
    if (key.engine.empty()) {
        return UserLanguageWriteResult::RejectedMissingProbeKey;
    }
    if (target->probes.size() >= kMaxUserLanguageProbes &&
        FindUserLanguageProbe(*target, key.engine, key.model) == nullptr) {
        return UserLanguageWriteResult::RejectedCapacity;
    }
    RecordUserLanguageProbeOverride(*target, key.engine, key.model, status, checked_at);
    return UserLanguageWriteResult::Applied;
}

UserLanguageWriteResult AppConfig::ClearUserLanguageProbeOverrideFor(
    std::string_view stored_name,
    std::string_view engine,
    std::string_view model) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (HasUserLanguagesForwardCompatCarrierLocked()) {
        return UserLanguageWriteResult::RefusedForwardCompatCarrier;
    }
    UserLanguage* target = FindMutableUserLanguage(user_languages, stored_name);
    if (target == nullptr) {
        return UserLanguageWriteResult::RejectedNotFound;
    }
    // Idempotent by design: clearing an override that is not set is the
    // requested end state, not an error.
    const UserLanguageProbeKey key = MakeUserLanguageProbeKey(engine, model);
    ClearUserLanguageProbeOverride(*target, key.engine, key.model);
    return UserLanguageWriteResult::Applied;
}

// ---- 261116_0003 P9b-3 PR9-12 END user_languages write surface ---------


void AppConfig::SetBadgePosition(int x, int y) {
    std::lock_guard<std::mutex> lock(mutex_); // I4: read by badge Create on other paths
    badge_x = x;
    badge_y = y;
}

std::string AppConfig::CycleLanguage() {
    std::string next;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        next = CycleTargetLanguage(target_language);
        target_language = next;
    }
    SaveToFile(); // SaveToFile takes the lock itself; do not hold it across (non-recursive mutex)
    return next;
}

namespace config_detail {

// ---- 261203_0001 SP-1 / SP1-05/06: the system-prompt scope parse choke ----
//
// Absent keys inherit. A lone payload keeps the legacy Custom/Empty reading.
// A PRESENT override must be "custom" or "builtin" (ASCII case-insensitive);
// empty, unknown, mistyped and over-cap inputs are Invalid. Invalid stops the
// inheritance chain and SaveToFile refuses, so a malformed revocation cannot
// become Custom and an oversized prompt cannot be silently shortened on disk.
SystemPromptScopeState MakeSystemPromptScopeState(std::string_view override_token,
                                                  std::string_view text,
                                                  bool override_key_present,
                                                  bool text_key_present) {
    SystemPromptScopeState state;
    state.touched = override_key_present || text_key_present;
    if (override_key_present) {
        if (EqualsIgnoreCaseAscii<char>(override_token, "custom")) {
            state.mode = text.empty() ? SystemPromptMode::Empty : SystemPromptMode::Custom;
            state.text = std::string(text);
        } else if (EqualsIgnoreCaseAscii<char>(override_token, "builtin")) {
            state.mode = SystemPromptMode::Builtin;
        } else {
            state.mode = SystemPromptMode::Invalid;
        }
    } else if (text_key_present) {
        state.mode = text.empty() ? SystemPromptMode::Inherit : SystemPromptMode::Custom;
        if (state.mode == SystemPromptMode::Custom) state.text = std::string(text);
    }
    if (((text_key_present || override_key_present) &&
         text.size() > kMaxSystemPromptConfigBytes) ||
        (override_key_present && override_token.size() > kMaxSystemPromptConfigBytes)) {
        state.mode = SystemPromptMode::Invalid;
        state.text.clear();
    }
    return state;
}

// Byte cap that never splits a UTF-8 code point (CapUserLanguageField's rule
// restated beside this choke point so this anonymous namespace stays
// independent of the P9a one defined further below).
std::string CapOpenAiConfigField(std::string_view text, std::size_t max_bytes) {
    if (text.size() <= max_bytes) {
        return std::string(text);
    }
    std::size_t pos = 0;
    std::size_t last_boundary = 0;
    while (pos < text.size()) {
        std::size_t consumed = 1;
        language_alias_detail::DecodeUtf8CodePoint(text, pos, consumed);
        pos += consumed;
        if (pos > max_bytes) {
            break;
        }
        last_boundary = pos;
    }
    return std::string(text.substr(0, last_boundary));
}

// Clamp contract, mirrored by SetOpenAiTemperature — the SetSamplingParams
// "verb clamp == load clamp" rule, so a verb-written value survives save/load
// unchanged: a FINITE value clamps into [0,2] (negative -> 0.0, above 2 ->
// 2.0); a NON-FINITE value (std::stof accepts quoted "nan"/"inf") and an
// unparseable token fall back to the compile-time default 0.2f. 0 stays
// meaningful (the endpoint's own greedy floor).
float ClampOpenAiTemperature(float value) {
    if (!std::isfinite(value)) {
        return 0.2f;
    }
    if (value < 0.0f) {
        return 0.0f;
    }
    if (value > 2.0f) {
        return 2.0f;
    }
    return value;
}

// ASCII whitespace trim: the probe checks and the stored user fields are
// trimmed so padding ("  안녕하세요 ") or a stray trailing space cannot flip a
// verdict, and a hand-edited config's " Twi " still resolves.
std::string_view TrimAsciiSpaceView(std::string_view text) {
    while (!text.empty() && std::isspace(static_cast<unsigned char>(text.front()))) {
        text.remove_prefix(1);
    }
    while (!text.empty() && std::isspace(static_cast<unsigned char>(text.back()))) {
        text.remove_suffix(1);
    }
    return text;
}

// 261116_0003 P9a fix PR9-03: strips the characters that must never reach a
// stored user-language field: C0/C1 controls + DEL (interior newlines, device
// controls) and the bidi override/isolate marks (U+202A-202E direction
// overrides, U+2066-2069 isolates, U+200E/200F embedding marks) that could
// reorder a menu row or a raw prompt token invisibly. The shared non-validating
// UTF-8 decoder passes malformed bytes through as single raw bytes, so a broken
// sequence (< 0x80, inside the C0 range only when it IS a control) still lands
// in the strip set; valid text passes through unchanged.
// 261116_0003 P9a fix2 PR10-08: the strip set also covers the invisible
// separators a stored name must never carry: U+061C (Arabic letter mark),
// U+200B-U+200D (zero-width space/non-joiner/joiner), U+2028/U+2029 (line and
// paragraph separators), U+FEFF (zero-width no-break space / BOM) and U+00AD
// (soft hyphen). Defense in depth: the enumerated injection set was already
// closed, these are the remaining invisible characters.
std::string SanitizeUserLanguageField(std::string_view text) {
    std::string out;
    out.reserve(text.size());
    std::size_t pos = 0;
    while (pos < text.size()) {
        const std::size_t start = pos;
        std::size_t consumed = 1;
        const char32_t cp = language_alias_detail::DecodeUtf8CodePoint(text, pos, consumed);
        pos += consumed;
        const bool strip = cp < 0x20u || (cp >= 0x7Fu && cp <= 0x9Fu) ||
                           (cp >= 0x202Au && cp <= 0x202Eu) ||
                           (cp >= 0x2066u && cp <= 0x2069u) ||
                           cp == 0x200Eu || cp == 0x200Fu ||
                           cp == 0x061Cu ||
                           (cp >= 0x200Bu && cp <= 0x200Du) ||
                           cp == 0x2028u || cp == 0x2029u ||
                           cp == 0xFEFFu || cp == 0x00ADu;
        if (!strip) {
            out.append(text.substr(start, consumed));
        }
    }
    return out;
}

// 261116_0003 P9a fix PR9-03: byte cap that never splits a UTF-8 code point (a
// truncated trailing sequence would be invalid text). Walks code points and
// keeps the longest complete prefix within the cap.
std::string CapUserLanguageField(std::string_view text, std::size_t max_bytes) {
    if (text.size() <= max_bytes) {
        return std::string(text);
    }
    std::size_t pos = 0;
    std::size_t last_boundary = 0;
    while (pos < text.size()) {
        std::size_t consumed = 1;
        language_alias_detail::DecodeUtf8CodePoint(text, pos, consumed);
        pos += consumed;
        if (pos > max_bytes) {
            break;
        }
        last_boundary = pos;
    }
    return std::string(text.substr(0, last_boundary));
}

// Sanitize-then-cap, the single choke-point cleaning both entry paths
// (ParseUserLanguagesBlock and MakeUserLanguage) apply to a stored field.
std::string CleanUserLanguageField(std::string_view text, std::size_t max_bytes) {
    return CapUserLanguageField(SanitizeUserLanguageField(text), max_bytes);
}


} // namespace config_detail

} // namespace emebalachat
