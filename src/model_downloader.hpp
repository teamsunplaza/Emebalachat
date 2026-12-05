#pragma once

// ---------------------------------------------------------------------------
// REQ-MD (session 260930_0004, decisions.md D9): on-demand download of the
// bundled translation model. When the user picks the built-in local engine
// (or the boot probe finds the store incomplete) and ONLY the pinned model
// file is absent, the "engine unavailable" notice becomes actionable:
// consent -> progress -> pinned SHA-256 verify -> atomic move into the shared
// store -> bundled registry.json entry -> the next translation serves.
//
// 261203_0001 MT3 phase 2 (U3-downloader): the pinned identity rotated to the
// canonical Hy-MT3 (revision-pinned URL, exact publisher bytes/SHA). The
// legacy Hy-MT2 constants are preserved EXACTLY below so a declined or failed
// MT3 install keeps the legacy bundled row and file valid (architect pick:
// single outcome-gated bundled slot; decline/failure keeps MT2, acceptance
// migrates the registry row; the MT2 file on disk is never deleted).
//
// Reuses the update checker's DownloadUpdate engine (src/update_checker.hpp)
// through the generalized DownloadOptions seam: an HF host allowlist and a
// 4 GiB absolute cap, without changing the update path's pinned behavior.
// V10F (BUG-10 transport half, 261122_0002 P2-A): the same seam now also
// carries the abort slot, so cancelling closes the live socket instead of
// waiting out the receive timeout (see AbortActiveModelDownload below).
// The SHA-256 pin MIRRORS the installer/engine constants — SYNC NOTE below.
//
// Failure contract (same as the update checker): quiet inline states in the
// dialog, fail-closed on hash mismatch (a bad file is never placed/served),
// partial temp always deleted, atomic rename into the store.
// ---------------------------------------------------------------------------

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

#include "engine_host_registry.hpp"

namespace emebalachat {
namespace modeldownloader {

// Canonical source (installer/setup.iss MODEL_URL — read-only reference).
// 261203_0001 MT3 phase 2: the URL pins the attested Hugging Face revision
// 02969629feae5b30a9c084179517a5de188f8862 per the architect pick — the
// SHA-256 is the actual integrity gate, so a legitimate future `main`
// re-upload cannot break this downloader.
inline constexpr std::string_view kModelDownloadUrl =
    "https://huggingface.co/tencent/Hy-MT3-1.8B-GGUF/resolve/"
    "02969629feae5b30a9c084179517a5de188f8862/Hy-MT3-1.8B-Q8_0.gguf";
inline constexpr std::string_view kModelFilename = "Hy-MT3-1.8B-Q8_0.gguf";

// SYNC NOTE: this pin MUST equal kExpectedModelSha256 in
// src/engine_host_client.hpp (client pin), src/engine_core/engine_core_helpers.hpp
// (runtime verify pin) and EXPECTED_MODEL_SHA256 in installer/setup.iss.
// tools/check_model_sha_sync.py is the 3-way gate for those; run_tests pins
// THIS mirror to engine_host::kExpectedModelSha256 so a rotation updates all
// copies together (release procedure: certutil -hashfile <model> SHA256).
// 261203_0001 rotation state: this mirror and both engine mirrors are MT3;
// setup.iss rotates in the installer unit.
inline constexpr std::string_view kModelSha256Pin =
    "03e246991a57d31fe01ac203331e032eabd327ffd0098e570411b811f6119af8";

// The known-good byte size of the pinned file (advertised cross-check input;
// a wildly different Content-Length/stream fails the download cap).
inline constexpr std::uint64_t kModelExpectedBytes = 1908528448ull;

// Registry: the pinned bundled id + entry shape
// (installer/setup.iss REGISTRY_BUNDLED_ID / REGISTRY_BUNDLED_ITEM_*).
inline constexpr std::string_view kBundledRegistryId = "hy-mt3-1.8b-q8";

// ---- 261203_0001 MT3 phase 2: the LEGACY Hy-MT2 identity, preserved -------
// EXACTLY (filename / id / bytes / hash / URL) so the declined-or-failed
// state keeps the legacy bundled row verbatim and the engine's fixed
// two-row known-model table (engine_core_helpers.hpp kModelIdentities[1])
// keeps verifying the legacy file. These constants are the mirror of that
// table's row 1 and are the reference the registry-migration tests pin.
inline constexpr std::string_view kLegacyModelDownloadUrl =
    "https://huggingface.co/tencent/Hy-MT2-1.8B-GGUF/resolve/main/"
    "Hy-MT2-1.8B-Q8_0.gguf";
inline constexpr std::string_view kLegacyModelFilename = "Hy-MT2-1.8B-Q8_0.gguf";
inline constexpr std::string_view kLegacyModelSha256 =
    "5c3fe0b1408a5ceb0143184ef247b11b579c525f4b02b060e6c851bb76fef1a4";
inline constexpr std::uint64_t kLegacyModelExpectedBytes = 1908528192ull;
inline constexpr std::string_view kLegacyBundledRegistryId = "hy-mt2-1.8b-q8";

// 261203_0001 MT3 phase 2 (U3-downloader): the upstream Hy-MT3 Apache-2.0
// license ships BESIDE the downloaded model under this name. The exact
// upstream text is embedded in model_downloader.cpp (single source; the
// installer/asset packaging of the same text is a later unit's handoff).
inline constexpr std::string_view kBundledLicenseFilename = "LICENSE_Hy-MT3.txt";

// Disk pre-flight: the download needs its own bytes plus a safety margin
// (the temp is a store sibling; the atomic move is a same-volume rename, so
// peak usage ~= size + margin — mirroring the installer's 3 GB pre-flight).
inline constexpr std::uint64_t kDiskReserveBytes = 512ull * 1024 * 1024;

// ---- pure helpers (headless-testable) -------------------------------------

// REQ-MD: HF host allowlist for the generalized download seam. huggingface.co
// serves the file and 302s to its CDN (*.huggingface.co / *.hf.co); anything
// else fails closed. Pure + unit-pinned.
inline bool IsAllowedModelHost(std::string_view host) {
    constexpr std::string_view kHfSuffix = ".huggingface.co";
    constexpr std::string_view kHfCoSuffix = ".hf.co";
    if (host == "huggingface.co") return true;
    const auto ends_with = [host](std::string_view suffix) {
        return host.size() > suffix.size() &&
               host.compare(host.size() - suffix.size(), suffix.size(), suffix) == 0;
    };
    return ends_with(kHfSuffix) || ends_with(kHfCoSuffix);
}

// The bootstrapped component-check "missing" list uses an "engine/" or
// "models/" prefix per entry. The download can ONLY fix missing models/-
// entries (engine binaries are not fetchable here). Pure + unit-pinned.
inline bool MissingIsModelOnly(const std::vector<std::string>& missing) {
    if (missing.empty()) return false;
    for (const std::string& entry : missing) {
        if (entry.rfind("models/", 0) != 0) return false;
    }
    return true;
}

enum class OfferPlan {
    Nothing,     // model present / engine binaries missing -> old notice path
    Offer,       // show the consent dialog
    NoDiskSpace, // show the consent dialog with the disk-space line only
};
inline OfferPlan PlanOffer(bool engine_components_ok,
                           bool model_present,
                           std::uint64_t free_bytes) {
    if (!engine_components_ok || model_present) return OfferPlan::Nothing;
    if (free_bytes < kModelExpectedBytes + kDiskReserveBytes) return OfferPlan::NoDiskSpace;
    return OfferPlan::Offer;
}

// 261203_0001 MT3 phase 2 (U3-downloader): the bundled-slot identity
// predicates behind the outcome-gated single bundled row.
// IsCanonicalBundledEntry: EXACTLY the canonical MT3 bundled row (origin +
// id + the single canonical filename) — a row already in this shape is kept
// VERBATIM by MergeBundledEntry (valid-MT3 no-op).
// IsLegacyBundledEntry: EXACTLY the legacy MT2 bundled row (origin + id +
// the single legacy filename) — the row a DECLINED or failed MT3 install
// leaves untouched; on a completed MT3 download it is the row the merge
// REPLACES with the canonical row (the legacy file on disk is never
// deleted). User/origin:"user" entries are neither. Pure + unit-pinned.
bool IsCanonicalBundledEntry(const engine_host_registry::ModelEntry& entry);
bool IsLegacyBundledEntry(const engine_host_registry::ModelEntry& entry);

// ---- 261203_0001 bugfix round 1 (M1-01 / M1-06): bundled-slot OWNERSHIP ----
// The merge used to treat the whole origin:"bundled" class as its own, which
// deleted other products' bundled rows (the Listener's ggml-asr row) and, in
// the other direction, let a user-origin row reserve a known Chat bundled id
// and shadow the canonical row through first-match resolution.
//
// Ownership is therefore keyed on the ID, not on the origin alone:
//   Foreign                 - any id that is not one of the two known Chat
//                             translate ids. NEVER touched by the merge, no
//                             matter its origin (M1-01).
//   CanonicalOwned          - origin "bundled" + kBundledRegistryId: the one
//                             owned MT3 slot.
//   LegacyOwned             - origin "bundled" + kLegacyBundledRegistryId: the
//                             owned MT2 slot the completed migration replaces.
//   CanonicalReservedByUser - a NON-bundled row claiming kBundledRegistryId.
//                             Non-owned: preserved, and the merge refuses to
//                             append a duplicate id (M1-06).
//   LegacyReservedByUser    - a NON-bundled row claiming the legacy id. Also
//                             non-owned and preserved, but it does not hold the
//                             canonical slot, so the canonical row is appended
//                             next to it — the installer's WriteRegistryFile
//                             branch does exactly the same (setup.iss
//                             "bundled id carried a non-bundled origin").
// Pure + unit-pinned.
enum class BundledRowRole {
    Foreign,
    CanonicalOwned,
    LegacyOwned,
    CanonicalReservedByUser,
    LegacyReservedByUser,
};
BundledRowRole ClassifyBundledRow(const engine_host_registry::ModelEntry& entry);

// True when `reg` carries a non-owned row that reserves the CANONICAL bundled
// id. Such a document must not be rewritten by this app: appending the pinned
// row would create a duplicate id whose first match (FindModel) is the user's
// file, i.e. the app would silently serve a non-publisher model under the
// bundled identity (M1-06). The legacy id is NOT a conflict (see the role
// table above). Pure + unit-pinned.
bool HasBundledIdConflict(const engine_host_registry::Registry& reg);

// What MergeBundledEntry did (or refused to do). `conflict` is the one field
// every caller must branch on: when true the registry document was left
// BYTE-IDENTICAL (nothing migrated, nothing appended), so the caller reports a
// no-success outcome and never writes.
struct BundledMergeResult {
    bool conflict = false;
    bool canonical_kept_verbatim = false; // an exact canonical row already existed
    bool legacy_migrated = false;        // owned legacy row -> canonical, IN PLACE
    bool canonical_healed = false;       // owned canonical id, wrong shape: rewritten
    bool canonical_appended = false;     // no owned row existed: appended at the end
    std::size_t preserved = 0;           // non-owned rows carried through untouched
};

// Append/replace the pinned bundled entry in `reg` (pure; the caller
// persists with WriteRegistryAtomically). 261203_0001 MT3 phase 2
// (U3-downloader): outcome-gated single bundled slot. Only the two known Chat
// translate ids are owned (see BundledRowRole): the canonical row is kept
// verbatim when already present, the owned legacy row is replaced IN PLACE by
// the canonical row, and EVERY other row — foreign bundled rows such as the
// Listener's ggml-asr entry (M1-01), user GGUFs, and a user row reserving a
// known bundled id (M1-06, which additionally makes the whole call a no-op) —
// is preserved field-for-field.
// This helper only rewrites the registry document — it never touches the
// model store, so the legacy MT2 file on disk always survives the merge.
// Mirrors the installer shape exactly. Unit-pinned via a parse round-trip.
BundledMergeResult MergeBundledEntry(engine_host_registry::Registry& reg);

// Build the pinned bundled ModelEntry (shape mirror of installer/setup.iss
// REGISTRY_BUNDLED_ITEM_*), including the exact size_bytes/sha256 identity
// since 261203_0001 (now the canonical MT3 values). Exposed for tests.
engine_host_registry::ModelEntry BuildBundledEntry();

// ---- 261128_0001 R1-09 (fix-list round 1): the user-GGUF BALANCED PROFILE
// seed, exported here so EVERY app registration authority builds
// origin:"user" entries through ONE helper (the deferred-integration step of
// the openai-gguf-followup seat's survey). ----
// Inserts a "default" profile (temperature 0.3 / top_p 0.85 / top_k 40 /
// rep_pen 1.05 - every value inside IsUsableProfileSampling's range, so
// tier-1 ResolveProfileSampling engages for origin=="user" chat jobs) ONLY
// when the entry carries NO profile at all: an existing "default" (or any
// other key) and every profile's raw_json passthrough are left untouched.
void EnsureBalancedDefaultProfile(engine_host_registry::ModelEntry& entry);

// The canonical new user-GGUF entry: family "ggml-translate", origin "user",
// files {dest_bare}, plus the balanced seed above. The three registration
// authorities (main.cpp RegisterUserGgufModel's file-picker path and the
// gguf model manager's two add paths) construct exactly this shape.
engine_host_registry::ModelEntry BuildUserGgufModelEntry(const std::string& model_id,
                                                         const std::string& dest_bare);

// 261203_0001 MT3 phase 2 (U3-downloader): the EXACT upstream Hy-MT3
// Apache-2.0 license text (verified copy; LF line endings, trailing newline).
// Embedded in model_downloader.cpp so the app download path ships the
// license with no installer/asset-packaging dependency; exposed for tests
// (the test pins its SHA-256 and byte-compares it against the verified
// reference copy when one is resolvable).
std::string_view BundledLicenseText();

// 261203_0001 MT3 phase 2 (U3-downloader): install the bundled license
// BESIDE a downloaded model (kBundledLicenseFilename next to `model_path`).
// Best-effort in the download pipeline (a failure is logged, never fails the
// fetch); exposed for tests. Returns false when the write cannot complete.
bool InstallBundledModelLicense(const std::filesystem::path& model_path);

// Write the engine_core-compatible <model>.sha256ok marker (4 lines: hex, raw
// file_clock epoch ticks, size, content sample - SHA-256 over three 1 MiB
// windows, R1-19) so the engine's VerifyModelSha256 marker cache is a HIT on
// the first load after a download instead of re-hashing the whole 1.9 GB once.
// The sample comes from the shared llama-free helper
// (src/model_verify_sample.hpp) that the verifier itself uses, so the two
// sides cannot drift. The mtime/size are read AFTER the atomic move (rename
// preserves both). Returns false when the sample cannot be computed; the
// engine then re-hashes once and rewrites the marker itself.
bool WriteSha256OkMarker(const std::filesystem::path& model_path);

// ---- 261203_0001 bugfix round 1 (M1-05): existing-bytes verification -------
// The verdict on a candidate already sitting at the canonical path. `Absent`
// means no regular file (the ordinary download case); the other two are only
// returned when the bytes were actually read.
enum class ExistingModelVerdict {
    Absent,   // no regular file at the path
    Verified, // size AND full SHA-256 both match the pinned identity
    Mismatch, // present, but unreadable / wrong size / wrong content
};

// Decide whether the bytes already in the store ARE the pinned model. This is
// the gate the self-heal path must pass before it registers a row or stamps a
// marker: filename existence alone is not evidence (M1-05).
//   * The check is a SIZE + FULL SHA-256 comparison against
//     (expected_size, expected_sha256), i.e. over the real bytes.
//   * The `.sha256ok` marker is deliberately NOT consulted. A marker is a
//     cache of a previous verification, and the pre-fix downloader stamped
//     publisher-hash markers over unverified bytes, so trusting one here would
//     re-open exactly the bypass this function closes. Callers compare against
//     modeldownloader::kModelExpectedBytes / kModelSha256Pin.
//   * Unreadable bytes are a Mismatch (fail closed), never a pass.
// Pure I/O, no registry/store mutation. Unit-pinned.
ExistingModelVerdict VerifyExistingModelFile(const std::filesystem::path& model_path,
                                             std::string_view expected_sha256,
                                             std::uint64_t expected_size);

// ---- 261203_0001 bugfix round 1 (M1-13): the two sidecars of a verified model
// Every store state that ends up holding a VERIFIED canonical MT3 file must
// carry the marker and the Apache-2.0 license beside it, whether this call
// downloaded the bytes or found them already in place (the pre-fix code ran
// both only for its own downloads, so healed stores shipped unlicensed).
// Failure of either write is reported separately and is never fatal: it does
// not change any verification verdict, and it stays observable in the log.
struct BundledArtifacts {
    bool marker_written = false;
    bool license_written = false;
};
BundledArtifacts InstallBundledArtifacts(const std::filesystem::path& model_path);

// ---- I/O ------------------------------------------------------------------

// Free bytes on the volume hosting `dir` (0 when unknown).
std::uint64_t FreeBytesOnVolume(const std::filesystem::path& dir);

enum class FetchPhase {
    Downloading,
    Verifying,
    Placing, // hash OK: atomic move + registry entry + marker
};
enum class FetchOutcome {
    Ok,            // downloaded, hash-verified, moved, registry + marker done
    Failed,        // network/IO (temp deleted) — quiet retry state
    HashMismatch,  // pinned-hash failure (fail-closed; temp deleted; the red state)
    Cancelled,     // user cancel (temp deleted)
    NoDiskSpace,   // pre-flight failure
    MoveFailed,    // verified temp could not be renamed into the store
    RegistryFailed, // file placed but the bundled entry could not be persisted
    // 261203_0001 bugfix round 1 (M1-06): a NON-bundled registry row claims the
    // canonical bundled id. The pinned row is deliberately NOT appended (a
    // duplicate id would make FindModel's first match the user's file, so the
    // app would report the bundled identity for bytes the user supplied), and
    // nothing was written. Reported as a no-success outcome: the dialog shows
    // its quiet failure state with [Retry]/[Later], and no "installed" claim is
    // made. Distinct from RegistryFailed because the document is HEALTHY — the
    // fix is a user/registry decision, not a retry of the same write.
    BundledIdConflict,
};

// The whole post-consent pipeline: pre-flight -> streaming download (HF
// allowlist + 4 GiB cap + pinned-hash verify inside DownloadUpdate) ->
// atomic move into %LOCALAPPDATA%\Emebala\Common\models -> registry merge ->
// .sha256ok marker + license install. When the canonical MT3 file is already
// in the store the transfer is skipped entirely and the registry merge still
// runs (self-heal of a store holding the file but missing the bundled row —
// no re-download of a valid MT3). Blocking: run on a worker thread, never
// the GUI thread.
FetchOutcome FetchAndInstallModel(
    const std::function<void(std::uint64_t received, std::uint64_t total)>& on_progress,
    const std::atomic<bool>& cancel,
    const std::function<void(FetchPhase)>& on_phase = {});

// V10F (BUG-10 transport half, 261122_0002 P2-A): close the socket of the
// transfer that is running RIGHT NOW, from any thread. FetchAndInstallModel
// publishes its live WinHTTP handles into a process-wide slot for the duration
// of the transfer (updatelogic::DownloadAbortSlot, the
// gguf_model_manager_window.cpp HfClearSlot protocol), so this call turns a
// worker blocked in WinHttpQueryDataAvailable / WinHttpReadData into a prompt
// FetchOutcome::Cancelled instead of a join() that freezes the GUI thread.
// A running transfer ALREADY bridges its own `cancel` flag to this call (a
// 20 ms watcher thread inside FetchAndInstallModel), so a caller that only sets
// cancel gets the prompt abort with no extra wiring; this entry point exists
// for callers that want to close the socket BEFORE setting the flag (or before
// their own join).
// Returns true when a handle was actually closed. A call while idle, and a call
// when no slot was ever published (an already-cancelled fetch), are no-ops —
// the caller's cancel flag covers the between-request window. Only ONE model
// transfer runs at a time (the dialog joins its worker), so one slot is exact.
bool AbortActiveModelDownload();

// True when the pinned (canonical MT3) model file already sits in the shared
// store. A legacy-only store (declined MT3) reports false here, but its
// legacy bundled row keeps the engine serving, so the offer path is not
// re-triggered — no re-download loop.
bool ModelFilePresent();

} // namespace modeldownloader
} // namespace emebalachat
