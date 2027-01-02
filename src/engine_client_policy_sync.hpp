#pragma once

// ---------------------------------------------------------------------------
// 261128_0001 (v0.10.11) — the chat-side WRITER half of the family-shared
// per-client engine policy file %LOCALAPPDATA%\Emebala\Common\
// engine_client_policy.json (schema: engine repo REQ-CP design §5, resolved by
// engine_host_client_policy). Root cause fixed this session: the app's local/
// GGUF sampling settings (temperature / top_p / top_k / repetition_penalty)
// were dead — nothing ever propagated them into the policy document the engine
// host actually reads.
//
// This module is a MERGE-ONLY AUTHORITY, deliberately the narrowest possible
// surface (no protocol change; Listener/Reader shared policy untouched):
//   * It updates ONLY clients."emebala-chat".sampling (the four keys the
//     engine resolver consumes: temperature / top_p / top_k / rep_pen — the
//     policy file's own spelling; the chat config field "repetition_penalty"
//     maps onto file key "rep_pen").
//   * Every sibling client section (emebala-listner / emebala-reader / any
//     future id) is preserved BYTE-IDENTICALLY (object/array values keep their
//     raw balanced source text; scalar/string values keep their parsed value
//     and are re-serialized with canonical JSON escaping).
//   * Every unknown root key and every unknown key inside the chat section
//     (model_id, profile_name, prompt_template_ref, custom fields) survives.
//   * KEY ORDER (R1-21): inside the sampling object the four managed keys are
//     re-emitted in CANONICAL order (temperature, top_p, top_k, rep_pen) and
//     every unknown key of the existing sampling object is appended AFTER them.
//     A pre-existing managed key does NOT keep its source position — object
//     key order is semantically irrelevant to the engine resolver, which
//     looks keys up by name. The position of the sampling key itself inside
//     the chat section, and of every other preserved key, IS kept.
//   * VALUE-EQUALITY NO-OP (R1-06 / R1-15): when the document already carries
//     exactly the requested effective values (all four managed keys present,
//     each exactly once, each parsing to the same value the caller passes),
//     NOTHING is written — the file keeps its bytes, its mtime and its
//     formatting (an installer-seeded or hand-authored pretty layout is never
//     flattened by a redundant startup rewrite). The status is still Ok, with
//     SyncResult::unchanged set so a caller can report "nothing to do"
//     without treating it as a failure. This is the recorded VP waiver for the
//     "absent-only seed" review ask: explicit UI writes stay authoritative
//     (a differing value always rewrites), only redundant rewrites are skipped.
//   * CROSS-PROCESS GATE (R1-17, security review F-1): the whole
//     read-merge-write sequence runs under the named mutex
//     PolicyGateMutexName(). Without it, a sibling app that wrote between our
//     read and our move had its section silently reverted (lost update).
//     SCOPE OF THE GATE (R2-06, 261128_0001 fix round 2): the mutex serialises
//     only the writers that ACQUIRE it (this module, and any future adopter of
//     the same name). It is NOT a family-wide lock: the engine host's own
//     store writers, and any sibling that ignores the gate, are not serialised
//     by it, and the Local\ namespace additionally excludes another logon
//     session of the same user (console + RDP share one store but two
//     namespaces). Those writers can still land a stale-snapshot rewrite of
//     the document; the atomic move keeps the file from tearing, and the
//     POST-WRITE VERIFICATION below detects, when the store is observable,
//     a clobber of the managed sampling keys. Making the whole family adopt
//     one gate/lease is a family-wide contract change (the engine repo's C8
//     store lease is model-target-scoped and does not cover this document),
//     explicitly outside this writer's scope.
//     Namespace is Local\, NOT Global\, following the standing family
//     decision for user-scoped resources (installer/setup.iss:5107-5122 and
//     src/main.cpp:2187): the contended store is %LOCALAPPDATA% (already
//     per-user), Global\ would let any other local account pre-create and hold
//     the name to stall this feature, and Global\ creation is privilege-
//     gated.
//   * GATE FAILS CLOSED: the gate cannot be created, or is not acquired
//     within kPolicyGateTotalWaitMs, the sync returns IoError and the user's
//     bytes are untouched. A busy gate-ADOPTING sibling delays, it never
//     clobbers; a writer that ignores the gate is not delayed and is caught
//     by the post-write verification (when observable) instead.
//   * POST-WRITE VERIFICATION (R2-06): after a successful atomic write the
//     document is re-read and the four managed sampling keys are verified
//     (present exactly once each, engine-resolver-equal to the requested
//     values) WHILE STILL INSIDE THE GATE. A proven loss of the managed
//     values fails closed as SyncStatus::PostWriteClobber. Sibling writes
//     that preserve the managed values are NOT reported (no false positives),
//     and a re-read that itself fails is NOT reported either (no claim
//     without evidence) — see VerifySamplingPersisted for the exact rules.
//   * FAIL-CLOSED, never a silent clobber: a malformed document (unparseable,
//     schema_version != 1), a structurally broken chat section or sampling
//     value (not an object), a DUPLICATED authority-bearing key (root
//     "clients", the "emebala-chat" section, the chat section's "sampling"
//     key), or a reparse point in the store chain all return a distinct
//     diagnosable status and leave the user's bytes untouched. Duplicates are
//     refused because merging them means picking one copy and dropping the
//     other (security review F-1 second half); duplicated keys this writer
//     does NOT own (two sibling ids, two unknown root keys) are preserved as
//     emitted duplicates rather than silently collapsed.
//   * Absent path/file is created (schema_version 1 + the chat section only),
//     mirroring the installer's create-if-absent seeding (setup.iss REQ-CP T7,
//     first-writer-wins).
//   * DOCUMENT CAP, READ AND WRITE (R2-09, 261128_0001 fix round 2; write half
//     added by R2-11): the policy document is capped at
//     kPolicyMaxDocumentBytes (1 MiB). The reader is bounded by construction
//     (it stops one chunk over the cap and allocates at most cap + one chunk),
//     so a planted or grown oversized document FAILS CLOSED as
//     SyncStatus::DocumentTooLarge with the bytes untouched and without an OOM
//     or an unbounded read. The WRITE half (R2-11): the merged output is
//     checked against the same cap before the atomic move, because the
//     inclusive read accepts an exactly-cap document and the canonical
//     re-emission grows the text (widened float spellings, object padding), so
//     an unchecked output would land OVER the cap and wedge every later sync
//     at DocumentTooLarge while leaving this sync's own re-read unverifiable.
//     The gate keeps the invariant whole: a document this writer lands is
//     always within the cap it reads; an over-cap output fails closed here,
//     bytes untouched, no temp residue. The whole sync is exception-safe: an
//     allocation failure anywhere (std::bad_alloc) maps to IoError and never
//     propagates out of the entry points.
//   * Atomic write: unpredictable temp sibling (pid + counter + SplitMix64
//     nonce) opened CREATE_NEW | FILE_FLAG_OPEN_REPARSE_POINT so a planted
//     name or symlink is refused instead of followed, MoveFileExW
//     (MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) with the
//     transient-error backoff retry from config.cpp SaveToFileLocked
//     (Backend P2-6), rename fallback, and an RAII guard that DELETES the temp
//     on every failure path (R1-18: no orphans in the shared Common store).
//     UTF-8, no BOM added. The reparse chain is re-checked immediately before
//     the move; a plant racing between that check and MoveFileExW stays a
//     bounded same-user residual (documented, security review F-2).
//   * Input validation mirrors AppConfig::SetSamplingParams ranges exactly
//     (config.cpp): temperature [0,2], top_p (0,1], top_k [0,1000],
//     rep_pen [1,2]; non-finite rejected. No default sampling behavior change:
//     this writer stores exactly the caller-passed values.
//   * DEFAULT-STORE RESOLUTION FAILS CLOSED (R1-16): with the LocalAppData root
//     absent, empty, whitespace-only or not fully qualified,
//     SyncChatSamplingToDefaultStore returns IoError WITHOUT touching the
//     filesystem. It never falls back to a literal "%LOCALAPPDATA%\..." path,
//     which std::filesystem would happily create under the process CWD (writing
//     a policy the engine host never reads, and planting a junk tree).
//     270101 W1R-DRIFT08: the root is resolved through
//     SHGetKnownFolderPath(FOLDERID_LocalAppData) FIRST (the same known-folder
//     source config.cpp / engine.cpp use, so config.json and this store can
//     never split across two directories under an environment override); the
//     LOCALAPPDATA environment variable is read ONLY as the fallback when the
//     known-folder call itself fails.
//
// Privacy: the file carries ids/numbers only and this module never logs
// content — DIAG lines are shape-only (status/reason codes).
//
// Integration (261128_0001, final wiring): the runtime callers are live — the
// startup sync in src/main.cpp and the settings-hub apply path
// (src/ui/settings_hub_window.cpp ApplyAndClose, pre-write); a redundant
// startup rewrite is suppressed by the value-equality no-op
// (SyncResult::unchanged). Unit suites: tests/policy_sync_writer_tests.inc
// (merge contract) + tests/policy_sync_hardening_tests.inc (round-1 fix rows
// R1-06/15/16/17/18/21: gate, duplicates, no-op, temp hygiene) +
// tests/r2_policy_openai_tests.inc (round-2 rows R2-06/09/11: post-write
// verification + the 1 MiB document cap on both the read and the merged
// write).
// ---------------------------------------------------------------------------

#include <filesystem>
#include <optional>
#include <string>

namespace emebalachat {
namespace engine_client_policy_sync {

// The sampling values to stamp into the chat client section. Field names
// follow the chat config vocabulary; rep_pen is the policy-file spelling of
// config's repetition_penalty.
struct SamplingSyncInput {
    float temperature = 0.0f;
    float top_p = 0.6f;
    int top_k = 20;
    float rep_pen = 1.0f;
};

enum class SyncStatus {
    Ok,                // existing document merged + written
    Created,           // absent file created with the chat section
    InvalidInput,      // non-finite / out-of-range sampling value; nothing written
    MalformedDocument, // unparseable JSON, schema_version missing/!= 1; bytes untouched
    MalformedSection,  // chat section or its sampling value is not an object; untouched
    ReparseRefused,    // the store chain carries a reparse point; nothing written
    IoError,           // filesystem read/write failure; nothing written
    DocumentTooLarge,  // R2-09: existing document over kPolicyMaxDocumentBytes when read;
                       // R2-11: the merged output would exceed the cap. Bytes untouched
                       // either way.
    PostWriteClobber,  // R2-06: the write landed but the re-read proved the
                       // managed sampling keys were clobbered by a gate-less
                       // writer; the applied values are NOT in effect
};

// R2-06: the post-write verification verdict (see VerifySamplingPersisted).
enum class PostWriteVerify {
    Persisted,    // the managed keys carry exactly the requested values
    Clobbered,    // provable loss/alteration of the managed keys (or of the
                  // document structure the engine resolver reads)
    Unverifiable, // the re-read itself failed or exceeded the cap; NO claim
};

struct SyncResult {
    SyncStatus status = SyncStatus::IoError;
    std::filesystem::path path;
    // R1-06 / R1-15: true when status == Ok and the existing document already
    // carried exactly the requested effective values, so NOTHING was written
    // (bytes, mtime and formatting preserved). A caller that treats Ok as
    // success needs no change; a caller that wants to suppress redundant
    // "settings applied" noise can read this flag. Deliberately a flag and not
    // a new SyncStatus enumerator: an added enumerator would fall into the
    // existing `status != Ok && status != Created` failure arms of both
    // call sites and report a no-op as an error.
    bool unchanged = false;
    // R2-06: true when the post-write verification positively confirmed the
    // managed sampling values in the store after the atomic move. False on the
    // unchanged no-op path (nothing was written) and when the re-read was
    // Unverifiable (the write stands, unconfirmed). A positive Clobbered
    // verdict is reported as status PostWriteClobber, not as this flag.
    bool post_write_verified = false;
};

// Merge-only sync of clients."emebala-chat".sampling at an EXPLICIT path
// (tests stage temp dirs; production passes the Common-store path). Runs the
// whole read-merge-write (and the R2-06 post-write verification) under
// PolicyGateMutexName(path); a gate that cannot be acquired inside
// kPolicyGateTotalWaitMs fails closed to IoError. Both the read and the
// merged output are capped at kPolicyMaxDocumentBytes (R2-09 read / R2-11
// write): an over-cap input or an over-cap merged document returns
// DocumentTooLarge with the existing bytes untouched and no temp residue.
// Never throws; every failure mode is a
// distinct status (an allocation failure maps to IoError).
SyncResult SyncChatSampling(const std::filesystem::path& policy_path,
                            const SamplingSyncInput& input);

// Production entry: <LocalAppData>\Emebala\Common\engine_client_policy.json
// (same constant root the installer seeds and the engine host reads). The root
// comes from SHGetKnownFolderPath(FOLDERID_LocalAppData); the LOCALAPPDATA
// environment variable is only the fallback when that call fails
// (270101 W1R-DRIFT08). A root that is absent/empty/not-absolute fails closed
// to IoError WITHOUT any filesystem access (R1-16 — no literal
// "%LOCALAPPDATA%" tree is ever created under the CWD).
SyncResult SyncChatSamplingToDefaultStore(const SamplingSyncInput& input);

// 270101 W1R-DRIFT08: test-only override of the LocalAppData root that
// SyncChatSamplingToDefaultStore resolves through. When a value is engaged,
// it is used VERBATIM as the root (bypassing the known-folder lookup and the
// environment fallback), so the R1-16 fail-closed matrix (empty / whitespace /
// relative / literal) stays drivable headlessly after the known-folder move.
// std::nullopt restores production resolution. Never engaged in production
// code.
void SetLocalAppDataRootOverrideForTest(std::optional<std::wstring> root);

// Atomic whole-file write (unpredictable tmp sibling created with CREATE_NEW +
// FILE_FLAG_OPEN_REPARSE_POINT, MoveFileExW + backoff retry + rename fallback,
// RAII temp cleanup on EVERY failure path; the config.cpp SaveToFileLocked
// convention hardened per R1-18). Exposed so the unit suite exercises the
// atomic seam directly. Returns false on any failure; a failed write never
// truncates the target and never leaves a temp file behind.
bool WriteFileAtomic(const std::filesystem::path& target, std::string_view content);

// ---- R2-06: the post-write verification seam ------------------------------
//
// Re-reads the document and verifies the four managed sampling keys carry
// EXACTLY the requested effective values (present exactly once each, compared
// the way the engine resolver parses them). Contract: call it ONLY after a
// successful WriteFileAtomic of this writer's own document (SyncChatSampling
// does, still inside the gate). Verdict rules, drawn so that a clobber is
// claimed only with positive evidence (no false positives):
//   * Persisted    — the re-read parses and the managed keys verify. Sibling
//                    updates to other sections/keys do NOT matter (they are
//                    not clobbers of this writer's authority).
//   * Clobbered    — the re-read is readable but is provably NOT the document
//                    just written: it is missing, unparseable, structurally
//                    deviating at an authority point (clients / the chat
//                    section / sampling / schema_version), or a managed key
//                    is absent, duplicated or value-divergent.
//   * Unverifiable — the re-read itself failed or exceeded the read cap: no
//                    evidence either way, so NO clobber is claimed.
PostWriteVerify VerifySamplingPersisted(const std::filesystem::path& policy_path,
                                        const SamplingSyncInput& input);

// True when any component of `path` (the file itself or an ancestor) is a
// LINK-type reparse point: IO_REPARSE_TAG_SYMLINK or IO_REPARSE_TAG_MOUNT_POINT
// (270101 W1R-F07). The installer refuses to seed through a planted junction
// (setup.iss R2-1); the live writer applies the same rule. Every component is
// queried with GetFileAttributesW directly — a dangling or unreadable symlink
// still reports FILE_ATTRIBUTE_REPARSE_POINT, so it is detected — and the tag
// is read from WIN32_FIND_DATAW::dwReserved0: non-link tags (OneDrive /
// Cloud Files placeholders IO_REPARSE_TAG_CLOUD*, IO_REPARSE_TAG_DEDUP,
// IO_REPARSE_TAG_PROJFS, ...) are ACCEPTED so a synced profile folder is not
// refused. A reparse component whose tag cannot be read fails closed.
bool PathChainHasReparsePoint(const std::filesystem::path& path);

// ---- R1-17: the cross-process read-merge-write gate -----------------------

// Named-mutex object name serialising writers of one policy document.
// Namespace is Local\ (per-logon-session) for the documented family reason in
// the header block above, and the name carries the FNV-1a of the
// normalised/lowercased absolute path so (a) every writer that ACQUIRES this
// gate contends on the SAME object for the same file (writers that ignore the
// gate are not serialised — see the R2-06 residual in the header block) and
// (b) tests on a staged temp copy never collide with the real store's gate.
// Deterministic for a given input.
std::wstring PolicyGateMutexName(const std::filesystem::path& policy_path);

// Gate budget: kPolicyGateAcquireAttempts slices of kPolicyGateSliceWaitMs.
// A sync does a bounded read + tiny JSON rebuild + one atomic move (tens of ms
// worst case including the 100/200 ms write backoff), so a few seconds covers
// a legitimately busy sibling; beyond that the writer fails closed instead of
// blocking the startup/hub-apply thread indefinitely. Types are unsigned long
// (the DWORD spelling) so this header stays windows.h-free.
inline constexpr int kPolicyGateAcquireAttempts = 4;
inline constexpr unsigned long kPolicyGateSliceWaitMs = 750UL;
inline constexpr unsigned long kPolicyGateTotalWaitMs =
    kPolicyGateAcquireAttempts * kPolicyGateSliceWaitMs; // 3000 ms

// ---- R2-09 / R2-11: the policy document cap (read AND merged write) -------
//
// 1 MiB. The policy document is a small id/number manifest; anything larger is
// a planted or corrupted store and FAILS CLOSED (SyncStatus::DocumentTooLarge)
// instead of being read (R2-09) or written (R2-11). The reader is bounded (it
// never allocates more than the cap plus one chunk), so an oversized document
// costs one chunk of I/O, never an OOM or an unbounded parse stall. The
// merged output is measured against the SAME cap before the atomic move: the
// read bound is inclusive, and the canonical re-emission of an exactly-cap
// document grows by tens of bytes (widened float spellings such as
// 0.3 -> 0.30000001192092896, the "{ " " }" padding and the trailing newline),
// so a write-side gate is what keeps this writer from producing a document its
// own next read would refuse.
inline constexpr std::size_t kPolicyMaxDocumentBytes = 1024u * 1024u;

} // namespace engine_client_policy_sync
} // namespace emebalachat
