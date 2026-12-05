// ---------------------------------------------------------------------------
// 261203_0001 M1-03: the RUNTIME REGISTRY REFRESH after an accepted app-side
// MT3 migration — host snapshot, stale-pin alias, translate-worker retire.
//
// Review finding (code-reviewer-mt3-verify M1-03, CONFIRMED): the app's
// downloader commits the accepted migration through its OWN M1-09 transaction
// (model_downloader.cpp), so a long-running host kept its boot g_registry
// snapshot — the next translation, the welcome and the served-model echo
// stayed on MT2 until a host restart, and a stale explicit bundled pin would
// have derived a SECOND worker family (TranslatePoolEnsure's bundled-id
// normalization only recognizes the CURRENT bundled row).
//
// The fix lives entirely in the engine repo's host_main.cpp (no frozen-wire
// change): a mtime/size-gated live re-read publishes the changed document
// under the existing C18 swap; a changed bundled translate identity arms the
// EXISTING GracefulStop single-flight retire (unload_model's pattern) so the
// next job respawns the SAME family on a fresh registry; and a narrow alias
// maps a stale built-in bundled pin whose row no longer exists onto the row
// the slot serves now. This suite pins the decision contract:
//
//   1  Behavioral — the bundled identity triple flips on an accepted
//      migration (Legacy/MT2 -> Canonical/MT3), which is exactly the change
//      the host retire keys on.
//   2  Behavioral — the stale app pin's row is GONE after the downloader's
//      in-place replacement (alias warranted), while a hand-built registry
//      carrying BOTH rows keeps the legacy row resolvable (alias must stay
//      off — verbatim serving).
//   3  Behavioral — the accepted-migration document the downloader's merge
//      produces parses to the new identity (M1-09 output feeds the M1-03
//      refresh input), and every non-bundled row survives untouched.
//   4  Structural — host_main.cpp carries the refresh machinery, stamps the
//      document signature at the boot/register/remove publishes, calls the
//      refresh from both dispatcher loops and the welcome/status/list_models
//      read surfaces, retires through TrySetBusy + GracefulStop +
//      WarmupConnectionCount + ResetTranslatePoolAccounting (all EXISTING
//      capability), keeps every blocking worker call OUT of the g_registry_mu
//      lock scope (R1-01), and adds NO wire op (15 `op ==` comparisons, the
//      pre-M1-03 count).
//   5  Structural — the stale-pin alias is applied to the policy and explicit
//      tiers of ResolveTranslatePin while the pinned
//      `return RelayPinForClient(client);` line (REQ-060 F-09 consumer pins)
//      survives verbatim.
//
// The real end-to-end probe (live host + accepted migration + next welcome /
// translate) is documented in
// docs/261203_0001_session_bugfix-v01012/coder-report-m1-03.md.
// ---------------------------------------------------------------------------

#include <fstream>
#include <iterator>
#include <string>

namespace m1_03_refresh_tests {

struct BundledIdentity {
    emebalachat::engine_host_registry::BundledTranslateFile file;
    std::string id;
    bool refused;
};

BundledIdentity IdentityOf(const emebalachat::engine_host_registry::Registry& reg) {
    const auto sel = emebalachat::engine_host_registry::SelectBundledTranslateFile(reg);
    return {sel.file, sel.id, sel.identity_refused};
}

void TestM103Refresh() {
    std::cout << "[TEST] M1-03 runtime registry refresh (accepted-MT3 migration)..."
              << std::endl;
    const int failures_before = g_failed_count;
    namespace reg = emebalachat::engine_host_registry;

    // ---- 1-3: the behavioral decision contract --------------------------
    {
        // Pre-migration document: the owned legacy MT2 bundled row.
        const std::string legacy_doc =
            "{\"schema_version\":1,\"models\":["
            "{\"id\":\"hy-mt2-1.8b-q8\",\"family\":\"ggml-translate\","
            "\"files\":[\"Hy-MT2-1.8B-Q8_0.gguf\"],\"capabilities\":[\"translate\"],"
            "\"origin\":\"bundled\"}]}";
        // Post-migration document: the downloader's MergeBundledEntry replaces
        // the owned legacy row IN PLACE with the one canonical row (M1-01/06)
        // and preserves every other row field-for-field.
        const std::string migrated_doc =
            "{\"schema_version\":1,\"models\":["
            "{\"id\":\"whisper-large-v3-turbo-q8-0-v1\",\"family\":\"ggml-asr\","
            "\"files\":[\"ggml-whisper-large-v3-turbo-q8_0.bin\"],"
            "\"capabilities\":[\"asr\"],\"origin\":\"bundled\"},"
            "{\"id\":\"hy-mt3-1.8b-q8\",\"family\":\"ggml-translate\","
            "\"files\":[\"Hy-MT3-1.8B-Q8_0.gguf\"],\"capabilities\":[\"translate\"],"
            "\"origin\":\"bundled\"},"
            "{\"id\":\"my-model\",\"family\":\"ggml-translate\","
            "\"files\":[\"my-model.gguf\"],\"capabilities\":[\"translate\"],"
            "\"origin\":\"user\"}]}";
        const auto legacy = reg::ParseRegistryJson(legacy_doc);
        const auto migrated = reg::ParseRegistryJson(migrated_doc);
        TEST_CHECK(legacy.status == reg::LoadStatus::Ok &&
                       migrated.status == reg::LoadStatus::Ok,
                   "M1-03: both the pre- and post-migration documents parse Ok");

        const BundledIdentity before = IdentityOf(legacy.registry);
        const BundledIdentity after = IdentityOf(migrated.registry);
        TEST_CHECK(before.file == reg::BundledTranslateFile::Legacy &&
                       before.id == "hy-mt2-1.8b-q8" && !before.refused,
                   "M1-03: pre-migration identity is the Legacy MT2 row");
        TEST_CHECK(after.file == reg::BundledTranslateFile::Canonical &&
                       after.id == "hy-mt3-1.8b-q8" && !after.refused,
                   "M1-03: post-migration identity is the Canonical MT3 row");
        TEST_CHECK(!(before.file == after.file && before.id == after.id &&
                     before.refused == after.refused),
                   "M1-03: the identity triple FLIPS on an accepted migration — "
                   "the change the host's translate-worker retire keys on");

        // The stale app pin's row is GONE after the in-place replacement, so
        // the host alias has a healthy slot to map it onto ...
        TEST_CHECK(legacy.registry.FindModel("hy-mt2-1.8b-q8") != nullptr &&
                       migrated.registry.FindModel("hy-mt2-1.8b-q8") == nullptr,
                   "M1-03: the migrated document no longer resolves the legacy "
                   "bundled id (stale-pin alias warranted)");
        TEST_CHECK(migrated.registry.FindModel("hy-mt3-1.8b-q8") != nullptr,
                   "M1-03: the migrated document resolves the canonical bundled id");
        // ... while a registry that still CARRIES the legacy row must keep
        // serving it verbatim (the alias only fires for a vanished row).
        const std::string both_doc =
            "{\"schema_version\":1,\"models\":["
            "{\"id\":\"hy-mt2-1.8b-q8\",\"family\":\"ggml-translate\","
            "\"files\":[\"Hy-MT2-1.8B-Q8_0.gguf\"],\"capabilities\":[\"translate\"],"
            "\"origin\":\"bundled\"},"
            "{\"id\":\"hy-mt3-1.8b-q8\",\"family\":\"ggml-translate\","
            "\"files\":[\"Hy-MT3-1.8B-Q8_0.gguf\"],\"capabilities\":[\"translate\"],"
            "\"origin\":\"bundled\"}]}";
        const auto both = reg::ParseRegistryJson(both_doc);
        TEST_CHECK(both.status == reg::LoadStatus::Ok &&
                       both.registry.FindModel("hy-mt2-1.8b-q8") != nullptr,
                   "M1-03: a registry carrying BOTH built-in rows keeps the "
                   "legacy row resolvable — a legacy pin stays verbatim there");

        // M1-01/06 preservation inside the same document: the foreign ASR row
        // and the user row survive the migration document untouched.
        TEST_CHECK(migrated.registry.FindModel("whisper-large-v3-turbo-q8-0-v1") !=
                       nullptr &&
                       migrated.registry.FindModel("my-model") != nullptr,
                   "M1-03: foreign bundled rows and user rows survive the "
                   "migration document");
        const auto* user_entry = migrated.registry.FindModel("my-model");
        TEST_CHECK(user_entry && user_entry->origin == "user" &&
                       user_entry->files.size() == 1 &&
                       user_entry->files[0] == "my-model.gguf",
                   "M1-03: the user row's identity is untouched");

        // Round-trip: the migrated document re-serializes to a document that
        // parses back to the SAME identity (the refresh's re-read cannot drift).
        const std::string reparsed =
            reg::SerializeRegistry(migrated.registry);
        const auto again = reg::ParseRegistryJson(reparsed);
        TEST_CHECK(again.status == reg::LoadStatus::Ok &&
                       IdentityOf(again.registry).id == "hy-mt3-1.8b-q8" &&
                       IdentityOf(again.registry).file ==
                           reg::BundledTranslateFile::Canonical,
                   "M1-03: the migration document survives a write->parse cycle "
                   "with the same bundled identity");
    }

    // ---- 4-5: structural pins on the host implementation -----------------
    {
        const std::filesystem::path host_main = ResolveRepoFile(L"src\\host_main.cpp");
        if (host_main.empty()) {
            std::cout << "[SKIP] src/host_main.cpp not resolvable; M1-03 structural "
                         "pins skipped." << std::endl;
        } else {
            std::ifstream in(host_main, std::ios::binary);
            const std::string raw((std::istreambuf_iterator<char>(in)),
                                  std::istreambuf_iterator<char>());
            // The engine sources are CRLF in the working tree; normalize so
            // the "\n}\n" body-extraction pins below are line-ending exact.
            std::string src;
            src.reserve(raw.size());
            for (size_t i = 0; i < raw.size(); ++i) {
                if (raw[i] == '\r' && i + 1 < raw.size() && raw[i + 1] == '\n') continue;
                src.push_back(raw[i]);
            }

            // The refresh machinery exists and rides the mtime/size probe.
            TEST_CHECK(src.find("struct RegistryFileSig") != std::string::npos &&
                           src.find("RegistryFileSig StatRegistryFileSig()") !=
                               std::string::npos &&
                           src.find("GetFileAttributesExW") != std::string::npos,
                       "M1-03: the host carries the document-signature probe");
            TEST_CHECK(src.find("void RefreshRegistrySnapshotForMigration(") !=
                           std::string::npos,
                       "M1-03: the runtime refresh entry point exists");

            // The snapshot publishes stamp the signature: boot + the two
            // registration ops (3 sites), so a self-write is not re-read.
            int stamp_sites = 0;
            for (size_t pos = src.find("g_registry_file_sig = StatRegistryFileSig()");
                 pos != std::string::npos;
                 pos = src.find("g_registry_file_sig = StatRegistryFileSig()", pos + 1)) {
                ++stamp_sites;
            }
            TEST_CHECK(stamp_sites == 3,
                       "M1-03: exactly the boot/register/remove publishes stamp "
                       "the document signature");

            // Call sites: both dispatcher loops (with the manager) and the
            // welcome/status/list_models read surfaces (without).
            const size_t v1_pos = src.find("void DispatcherLoop(host_v2::WorkerManager& wmgr)");
            const size_t v2_pos = src.find("void DispatcherV2Loop(host_v2::WorkerManager& wmgr)");
            TEST_CHECK(v1_pos != std::string::npos && v2_pos != std::string::npos,
                       "M1-03: both dispatcher loops located");
            if (v1_pos != std::string::npos && v2_pos != std::string::npos) {
                const std::string v1_region = src.substr(v1_pos, v2_pos - v1_pos);
                TEST_CHECK(v1_region.find("RefreshRegistrySnapshotForMigration(&wmgr)") !=
                               std::string::npos,
                           "M1-03: the v1 dispatcher refreshes per job");
            }
            if (v2_pos != std::string::npos) {
                TEST_CHECK(src.find("RefreshRegistrySnapshotForMigration(&wmgr)", v2_pos) !=
                               std::string::npos,
                           "M1-03: the v2 dispatcher refreshes per job");
            }
            TEST_CHECK(src.find("void SendWelcome()") != std::string::npos &&
                           src.find("void SendWelcomeV2()") != std::string::npos,
                       "M1-03: both welcome builders located");
            const size_t w1_pos = src.find("void SendWelcome()");
            const size_t w2_pos = src.find("void SendWelcomeV2()");
            if (w1_pos != std::string::npos && w2_pos != std::string::npos) {
                TEST_CHECK(src.find("RefreshRegistrySnapshotForMigration(nullptr)",
                                    w1_pos) < w2_pos,
                           "M1-03: the v1 welcome refreshes before it reports identity");
            }
            if (w2_pos != std::string::npos) {
                TEST_CHECK(src.find("RefreshRegistrySnapshotForMigration(nullptr)",
                                    w2_pos) != std::string::npos,
                           "M1-03: the v2 welcome refreshes before it enumerates");
            }
            TEST_CHECK(src.find("} else if (op == \"list_models\")") != std::string::npos &&
                           src.find("} else if (op == \"status\")") != std::string::npos,
                       "M1-03: the list_models/status read surfaces are present");

            // The retire reuses ONLY existing worker-manager capability.
            TEST_CHECK(src.find("AttemptPendingTranslateWorkerRetire") != std::string::npos,
                       "M1-03: the pending-retire seam exists");
            TEST_CHECK(src.find("GracefulStop(*w)") != std::string::npos &&
                           src.find("TrySetBusy(kWorkerFamilyTranslate)") !=
                               std::string::npos &&
                           src.find("WarmupConnectionCount(kWorkerFamilyTranslate)") !=
                               std::string::npos &&
                           src.find("ResetTranslatePoolAccounting") != std::string::npos,
                       "M1-03: the retire rides the existing single-flight stop "
                       "pattern (unload_model parity), honors warmup holds and "
                       "resets the pool accounting");

            // R1-01 discipline: the refresh's unique-lock scope must not
            // contain the blocking worker calls (they run after it releases).
            const size_t refresh_pos = src.find("void RefreshRegistrySnapshotForMigration(");
            if (refresh_pos != std::string::npos) {
                const size_t refresh_end = src.find("\n}\n", refresh_pos);
                const std::string body =
                    src.substr(refresh_pos, refresh_end == std::string::npos
                                                ? std::string::npos
                                                : refresh_end - refresh_pos);
                const size_t last_lock = body.rfind("std::lock_guard<std::shared_mutex> reg_lk");
                TEST_CHECK(last_lock != std::string::npos,
                           "M1-03: the refresh publishes under the registry lock");
                if (last_lock != std::string::npos) {
                    const std::string after_locks = body.substr(last_lock);
                    TEST_CHECK(after_locks.find("GracefulStop") == std::string::npos &&
                                   after_locks.find("TrySetBusy") == std::string::npos &&
                                   after_locks.find("WarmupConnectionCount") ==
                                       std::string::npos,
                               "M1-03: no blocking worker-manager call sits at or "
                               "after the refresh's final lock acquisition "
                               "(R1-01: the retire always runs lock-free)");
                }
            }

            // Wire freeze: the op dispatch gained NOTHING (15 comparisons, the
            // pre-M1-03 count) and no reload/refresh op name exists.
            int op_comparisons = 0;
            for (size_t pos = src.find("op == \"");
                 pos != std::string::npos;
                 pos = src.find("op == \"", pos + 1)) {
                ++op_comparisons;
            }
            TEST_CHECK(op_comparisons == 15,
                       "M1-03: the frozen op dispatch is unchanged (no new wire op)");
            TEST_CHECK(src.find("reload_registry") == std::string::npos &&
                           src.find("refresh_registry") == std::string::npos,
                       "M1-03: no reload/refresh wire op was introduced");

            // The stale-pin alias: applied on the policy + explicit tiers, the
            // REQ-060-pinned fallback return survives verbatim.
            TEST_CHECK(src.find("NormalizeStaleBundledPin") != std::string::npos,
                       "M1-03: the stale bundled-pin alias exists");
            const size_t alias_pos = src.find("inline std::string NormalizeStaleBundledPin(");
            const size_t resolver_pos = src.find("inline std::string ResolveTranslatePin(");
            if (alias_pos != std::string::npos && resolver_pos != std::string::npos &&
                alias_pos < resolver_pos) {
                const size_t resolver_end = src.find("\n}\n", resolver_pos);
                const std::string resolver_body =
                    src.substr(resolver_pos, resolver_end == std::string::npos
                                                 ? std::string::npos
                                                 : resolver_end - resolver_pos);
                TEST_CHECK(resolver_body.find("NormalizeStaleBundledPin(policy.model_id)") !=
                               std::string::npos &&
                               resolver_body.find(
                                   "NormalizeStaleBundledPin(explicit_model_id)") !=
                                   std::string::npos,
                           "M1-03: policy and explicit pins ride the stale-pin alias");
                TEST_CHECK(resolver_body.find("return RelayPinForClient(client);") !=
                               std::string::npos,
                           "M1-03: the REQ-060 F-09 pinned fallback return is verbatim");
            }
            // The alias is narrow: only the two FIXED built-in ids are
            // candidates, and only when their row no longer exists.
            if (alias_pos != std::string::npos) {
                const size_t alias_end = src.find("\n}\n", alias_pos);
                const std::string alias_body =
                    src.substr(alias_pos, alias_end == std::string::npos
                                              ? std::string::npos
                                              : alias_end - alias_pos);
                TEST_CHECK(alias_body.find("hy-mt2-1.8b-q8") != std::string::npos &&
                               alias_body.find("hy-mt3-1.8b-q8") != std::string::npos &&
                               alias_body.find("FindModel(pin)") != std::string::npos &&
                               alias_body.find("identity_refused") != std::string::npos,
                           "M1-03: the alias fires only for a vanished built-in "
                           "bundled row and refuses a poisoned slot");
            }
        }
    }

    std::cout << (g_failed_count == failures_before ? "[OK] M1-03 refresh pins passed"
                                                    : "[FAIL] M1-03 refresh pins FAILED")
              << std::endl;
}

// ---------------------------------------------------------------------------
// 261203_0001 M1-03 round-3 closeout (security-reviewer-m1-r3-verify F1,
// CONFIRMED): the refresh's post-load publication predicate
// `g_registry_loaded && g_registry_file_sig != sig` was unsatisfiable on the
// publish path — the early equal-signature return already proved
// sig != g_registry_file_sig, so on a boot-loaded host every normal external
// changed-signature refresh was refused after a successful load and the
// publish block + retire arming were unreachable (the freshness control was
// inert; the 6/6 acceptance probe asserted the stale state as expected).
// Fix (this delta): the predicate is DELETED; the M1R2-04 TOCTOU re-stat under
// the swap lock and the whole-body g_registry_write_mu serialization (M1R2-06)
// are RETAINED — no in-process publisher can move the stamp between the early
// check and the swap, and cross-process writers are caught by the re-stat.
// These pins cover, against the REAL engine body:
//   A  POSITIVE publish contract (behavioral, linked pure functions): the
//      changed migration document parses Ok, round-trips, and its bundled
//      identity differs from the snapshot's — the publish the fixed rule
//      performs and the retire-arm condition it computes.
//   B  POSITIVE publish reachability (structural, on the extracted real
//      body): no `return` sits between the re-stat guard and the swap, and
//      the publish statements run in order (swap -> loaded -> stamp).
//   C  RETIRE ARM: the pending-flag store + Registry/019 stay on the
//      post-publish path (the flip in A is the arm condition).
//   D  NEGATIVE structural control + biting proof: the predicate text is
//      absent from the whole TU; the unchanged short-circuit and the non-Ok
//      conditional stamp are intact; and re-inserting the predicate into the
//      extracted body makes the reachability check FAIL (the pin is not
//      vacuous).
// Live end-to-end evidence (host binaries rebuilt from the fixed sources):
// docs/261203_0001_session_bugfix-v01012/m1_03_runtime_results.json
// (control shows the stale-MT2 bug, fixed shows MT3 published — A/B
// CONTRAST PASS).
// ---------------------------------------------------------------------------
void TestM103RefreshPublishContract() {
    std::cout << "[TEST] M1-03 refresh publish contract (r3 F1 closeout)..."
              << std::endl;
    const int failures_before = g_failed_count;
    namespace reg = emebalachat::engine_host_registry;

    // ---- A: the changed document is publishable (behavioral) --------------
    {
        const std::string legacy_doc =
            "{\"schema_version\":1,\"models\":["
            "{\"id\":\"hy-mt2-1.8b-q8\",\"family\":\"ggml-translate\","
            "\"files\":[\"Hy-MT2-1.8B-Q8_0.gguf\"],\"capabilities\":[\"translate\"],"
            "\"origin\":\"bundled\"}]}";
        const std::string migrated_doc =
            "{\"schema_version\":1,\"models\":["
            "{\"id\":\"whisper-large-v3-turbo-q8-0-v1\",\"family\":\"ggml-asr\","
            "\"files\":[\"ggml-whisper-large-v3-turbo-q8_0.bin\"],"
            "\"capabilities\":[\"asr\"],\"origin\":\"bundled\"},"
            "{\"id\":\"hy-mt3-1.8b-q8\",\"family\":\"ggml-translate\","
            "\"files\":[\"Hy-MT3-1.8B-Q8_0.gguf\"],\"capabilities\":[\"translate\"],"
            "\"origin\":\"bundled\"},"
            "{\"id\":\"my-model\",\"family\":\"ggml-translate\","
            "\"files\":[\"my-model.gguf\"],\"capabilities\":[\"translate\"],"
            "\"origin\":\"user\"}]}";
        const auto before = reg::ParseRegistryJson(legacy_doc);
        const auto after = reg::ParseRegistryJson(migrated_doc);
        TEST_CHECK(before.status == reg::LoadStatus::Ok &&
                       after.status == reg::LoadStatus::Ok,
                   "M1-03-r3: pre/post-migration documents both parse Ok — the "
                   "changed document is a publishable candidate");
        const auto reparsed = reg::ParseRegistryJson(reg::SerializeRegistry(after.registry));
        TEST_CHECK(reparsed.status == reg::LoadStatus::Ok,
                   "M1-03-r3: the changed document round-trips through "
                   "serialize->parse (the refresh's re-read cannot drift)");
        const auto b_id = reg::SelectBundledTranslateFile(before.registry);
        const auto a_id = reg::SelectBundledTranslateFile(after.registry);
        TEST_CHECK(b_id.file == reg::BundledTranslateFile::Legacy &&
                       a_id.file == reg::BundledTranslateFile::Canonical,
                   "M1-03-r3: the bundled translate FILE flips Legacy->Canonical "
                   "on the changed document — the publish the fixed rule must "
                   "allow and the retire-arm condition it computes");
    }

    // ---- B/C/D: pins on the real refresh body -----------------------------
    {
        const std::filesystem::path host_main = ResolveRepoFile(L"src\\host_main.cpp");
        if (host_main.empty()) {
            std::cout << "[SKIP] src/host_main.cpp not resolvable; M1-03-r3 "
                         "publish-contract pins skipped." << std::endl;
        } else {
            std::ifstream in(host_main, std::ios::binary);
            const std::string raw((std::istreambuf_iterator<char>(in)),
                                  std::istreambuf_iterator<char>());
            std::string src;
            src.reserve(raw.size());
            for (size_t i = 0; i < raw.size(); ++i) {
                if (raw[i] == '\r' && i + 1 < raw.size() && raw[i + 1] == '\n') continue;
                src.push_back(raw[i]);
            }

            // D (negative control): the unsatisfiable predicate is gone from
            // the WHOLE translation unit (its only site was the publish path).
            TEST_CHECK(src.find("g_registry_loaded && g_registry_file_sig != sig") ==
                           std::string::npos,
                       "M1-03-r3: the unsatisfiable publication predicate is absent "
                       "from the TU — changed-signature refreshes are never refused "
                       "by it");

            const size_t refresh_pos = src.find("void RefreshRegistrySnapshotForMigration(");
            TEST_CHECK(refresh_pos != std::string::npos,
                       "M1-03-r3: the refresh entry point is locatable");
            const size_t refresh_end = src.find("\n}\n", refresh_pos);
            const std::string body =
                src.substr(refresh_pos, refresh_end == std::string::npos
                                            ? std::string::npos
                                            : refresh_end - refresh_pos);

            // D: the M1R2-04 TOCTOU re-stat survives, exactly once.
            const std::string restat_guard = "if (StatRegistryFileSig() != sig) return;";
            int restat_count = 0;
            for (size_t pos = body.find(restat_guard); pos != std::string::npos;
                 pos = body.find(restat_guard, pos + 1)) {
                ++restat_count;
            }
            TEST_CHECK(restat_count == 1,
                       "M1-03-r3: the TOCTOU re-stat under the swap lock is the "
                       "single publish guard (M1R2-04 preserved)");

            // B (positive reachability): from the re-stat guard to the swap
            // there is NO refusing return, and the publish runs in order.
            const size_t restat_pos = body.find(restat_guard);
            const size_t swap_pos = body.find("g_registry = lr.registry;");
            TEST_CHECK(restat_pos != std::string::npos && swap_pos != std::string::npos &&
                           restat_pos < swap_pos,
                       "M1-03-r3: the re-stat guard precedes the publish swap");
            if (restat_pos != std::string::npos && swap_pos != std::string::npos &&
                restat_pos < swap_pos) {
                // The segment UNDER TEST starts AFTER the re-stat guard line
                // itself (the guard's own `return` is the preserved M1R2-04
                // refusal, not a publish guard).
                const size_t after_guard = restat_pos + restat_guard.size();
                const std::string guard_to_swap = body.substr(after_guard, swap_pos - after_guard);
                TEST_CHECK(guard_to_swap.find("return") == std::string::npos,
                           "M1-03-r3: a changed+loaded+re-stat-matching document "
                           "reaches the swap unconditionally (positive publish)");
                // Biting control: re-introduce the deleted predicate into the
                // EXTRACTED body — the reachability pin must then FAIL, proving
                // it guards the defect class rather than passing vacuously.
                const std::string mutant = body.substr(0, swap_pos) +
                    "if (g_registry_loaded && g_registry_file_sig != sig) return;\n        " +
                    body.substr(swap_pos);
                const size_t m_restat = mutant.find(restat_guard);
                const size_t m_swap = mutant.find("g_registry = lr.registry;");
                const std::string m_seg =
                    mutant.substr(m_restat + restat_guard.size(), m_swap - m_restat - restat_guard.size());
                TEST_CHECK(m_seg.find("return") != std::string::npos,
                           "M1-03-r3: control — the reachability pin BITES on the "
                           "mutant (the re-introduced predicate re-introduces a "
                           "refusing return before the swap)");
            }
            const size_t loaded_pos = body.find("g_registry_loaded = true;");
            const size_t stamp_pos =
                swap_pos == std::string::npos
                    ? std::string::npos
                    : body.find("g_registry_file_sig = sig;", swap_pos);
            TEST_CHECK(swap_pos != std::string::npos && loaded_pos != std::string::npos &&
                           stamp_pos != std::string::npos &&
                           swap_pos < loaded_pos && loaded_pos < stamp_pos,
                       "M1-03-r3: the publish block is ordered swap -> loaded -> "
                       "stamp (the boot-without-registry first-accept is subsumed: "
                       "loaded=true still runs)");

            // C: the retire arm stays on the post-publish path.
            const size_t arm_pos = body.find("g_translate_worker_retire_pending.store(true");
            TEST_CHECK(arm_pos != std::string::npos && stamp_pos != std::string::npos &&
                           arm_pos > stamp_pos,
                       "M1-03-r3: the identity-change retire arm follows the stamp "
                       "(the A-section flip is the arm condition)");
            TEST_CHECK(body.find("Registry/019") != std::string::npos,
                       "M1-03-r3: the Registry/019 identity-change audit line is "
                       "reachable on the publish path");
            TEST_CHECK(body.find("AttemptPendingTranslateWorkerRetire(*wmgr)") !=
                           std::string::npos,
                       "M1-03-r3: the retire execution still runs after the lock "
                       "scope (R1-01 discipline)");

            // D: the sibling branches are intact.
            TEST_CHECK(body.find("if (unchanged)") != std::string::npos,
                       "M1-03-r3: the unchanged early short-circuit survives");
            TEST_CHECK(body.find("if (StatRegistryFileSig() == sig) g_registry_file_sig = sig;") !=
                           std::string::npos,
                       "M1-03-r3: the non-Ok path still stamps only on a matching "
                       "re-stat");
        }
    }

    std::cout << (g_failed_count == failures_before
                      ? "[OK] M1-03 publish contract pins passed"
                      : "[FAIL] M1-03 publish contract pins FAILED")
              << std::endl;
}

} // namespace m1_03_refresh_tests
