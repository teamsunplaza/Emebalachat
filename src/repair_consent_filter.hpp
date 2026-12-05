// ---------------------------------------------------------------------------
// M1-11 (261203_0001 fix round 1, app repair-consent half) + M1R2-08 test
// closure: the served-builtin repair consent filter.
//
// A known bundled built-in model (canonical Hy-MT3 OR legacy Hy-MT2) already
// on disk counts as SERVING, so the silent background repair must not fetch
// its sibling. A declined MT3 upgrade keeps the valid legacy file; the
// component check may then name the canonical file "missing", and an
// unfiltered repair would download ~1.9 GB of MT3 with no upgrade consent,
// overriding the decline. Presence bar = the same existence probe
// CheckComponents uses (no content read). Placing a NEW built-in model while
// a known one serves stays on the consent path (upgrade offer / tray pick /
// installer), never this seam.
//
// M1R2-08 (261203_0001 fix round 2 test closure): the filter lived as
// file-local functions in main.cpp (not linked into run_tests), so it had
// zero automated pins. The PURE leaf-filter core and the serves-gated wrapper
// now live in this header — one definition, two consumers (the app boot
// repair in main.cpp and the consumer unit suite) — with the
// KnownBuiltinModelServes() filesystem probe injected as a bool so the whole
// decision is unit-testable without touching the real store.
// ---------------------------------------------------------------------------
#ifndef EMEBALACHAT_REPAIR_CONSENT_FILTER_HPP
#define EMEBALACHAT_REPAIR_CONSENT_FILTER_HPP

#include <string>
#include <string_view>
#include <vector>

#include <filesystem>
#include <system_error>

#include "engine_host_protocol.hpp"  // kBuiltin{Canonical,Legacy}Filename, BuiltinNameEquals
#include "engine_host_registry.hpp"  // DefaultModelsDir

namespace emebalachat {
namespace repair_consent {

// A "missing" entry's LEAF matches a built-in model filename (ASCII-only case
// folding — the same comparison the model verifier and the registry use).
inline bool IsBuiltinModelLeaf(std::string_view leaf) {
    return enginehost::BuiltinNameEquals(leaf, enginehost::kBuiltinCanonicalFilename) ||
           enginehost::BuiltinNameEquals(leaf, enginehost::kBuiltinLegacyFilename);
}

// M1-11: strip built-in MODEL file entries from a bootstrap "missing" set.
// Non-model entries (engine binaries, registry.json, the worker manifest) are
// kept verbatim, so a genuine binary gap is still repaired. An emptied set
// means "nothing left to repair" — the local source is already serveable on
// the file that is present (the caller maps empty to a success-with-log, NOT
// a failure).
inline std::vector<std::string> DropBuiltinModelLeaves(
    const std::vector<std::string>& missing) {
    std::vector<std::string> kept;
    kept.reserve(missing.size());
    for (const std::string& entry : missing) {
        const std::size_t slash = entry.find_last_of('/');
        const std::string_view leaf =
            (slash == std::string::npos) ? std::string_view(entry)
                                         : std::string_view(entry).substr(slash + 1);
        if (IsBuiltinModelLeaf(leaf)) {
            continue; // served sibling: never silently fetched
        }
        kept.push_back(entry);
    }
    return kept;
}

// M1-11 decision rule, serves probe injected: without a serving known
// built-in the set is returned verbatim (fresh install / unknown store —
// every gap is repaired, including a built-in model).
inline std::vector<std::string> RepairMissingExcludingServedBuiltinModel(
    std::vector<std::string> missing, bool known_builtin_serves) {
    if (!known_builtin_serves) {
        return missing;
    }
    return DropBuiltinModelLeaves(missing);
}

// Filesystem presence probe (no content read). Main.cpp passes the result
// into the wrapper above; kept here so the app call site stays one line.
inline bool KnownBuiltinModelServes() {
    const std::filesystem::path models_dir = engine_host_registry::DefaultModelsDir();
    if (models_dir.empty()) {
        return false;
    }
    std::error_code ec;
    if (std::filesystem::is_regular_file(
            models_dir / enginehost::kBuiltinCanonicalFilename, ec)) {
        return true;
    }
    ec.clear();
    if (std::filesystem::is_regular_file(
            models_dir / enginehost::kBuiltinLegacyFilename, ec)) {
        return true;
    }
    return false;
}

} // namespace repair_consent
} // namespace emebalachat

#endif // EMEBALACHAT_REPAIR_CONSENT_FILTER_HPP
