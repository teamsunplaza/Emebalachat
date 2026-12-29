// ---------------------------------------------------------------------------
// M7 A-2 + A-3 (session 260922_0001): registry.json multi-writer merge rules
// & origin:"user" uninstall protection (TestM7RegistryMergeUninstall).
//
// A-2 (plan §V2-5.1 "작성: 설치기(번들)와 앱(사용자 모델)"): the shared store
// registry is written by BOTH the apps and every family installer. This suite
// pins the completion criteria:
//   (a) app-side existing-item-preserving merge: a registry document that
//       already carries the installer's bundled item survives an app
//       append+rewrite UNTOUCHED in content (parse -> append user entry ->
//       WriteRegistryAtomically -> re-load: both items, origins intact);
//   (b) origin:"user" preservation across a rewrite (the same round trip
//       asserts the user entry's origin field lands back as "user");
//   (c) writer FAIL-CLOSURE on a damaged pre-existing file: a rejected
//       serialization (non-bare filename) or refusal leaves the previous
//       registry.json BYTE-IDENTICAL — the atomic writer never truncates;
//   (d) atomic write hygiene: complete-document landing (no torn read
//       window), no .tmp residue after success, overwriting an existing
//       target;
//   (e) the exact canonical bundled item the A-2 installer merge emits must
//       be parseable by the frozen-shape C++ parser (schema UNCHANGED —
//       §V2-5.2/§V2-12-2), and the compact JsonBuildRegistryDoc envelope
//       shape must parse too;
//   (f) installer-side structural pins (ResolveRepoFile source-text, the
//       A-1/TestReq044VerbatimSync precedent): WriteRegistryFile merged
//       (not create-if-missing), atomic tmp+rename writer, user-origin
//       override kept; CurUninstallStepChanged dropped DelTree(CommonDir)
//       for CleanupSharedEngineStore; the cleanup is bundled-only with a
//       fail-closed preserve path and the IsSafeBareName tampering guard;
//       the app writers moved off the raw truncate-in-place ofstream.
// Staging uses a temp directory (never %LOCALAPPDATA%\Emebala); cleaned on
// exit. The uninstall-contract gate (tools/check_uninstall_contract.py
// CHECK 2/8/9) re-derives the same installer invariants independently.
// ---------------------------------------------------------------------------

// The EXACT canonical bundled item the A-2 installer merge writes into
// models[] (setup.iss REGISTRY_BUNDLED_ITEM_PREFIX + MODEL_FILENAME +
// REGISTRY_BUNDLED_ITEM_SUFFIX + EXPECTED_MODEL_SHA256 +
// REGISTRY_BUNDLED_ITEM_SUFFIX_TAIL, single-line compact shape). Pin
// (e-functional) parses it; pin (f-structural) requires setup.iss to contain
// the two endpoint fragments AND reassembles the item from the setup.iss
// literals, so the two sides can never drift silently.
// 261203_0001 (issue 4 / F2): the item now carries the CONTRACT-C10 identity
// pair - bare-integer "size_bytes" (a quoted or fractional value REFUSES the
// whole item, engine_host_registry.cpp ParseModelItem) and quoted 64-hex
// "sha256" - so installer-written stores stop emitting
// ENGINEHOST/Registry/101. The digest literal is NOT duplicated in the
// setup.iss suffix: EXPECTED_MODEL_SHA256 is spliced at the WriteRegistryFile
// assembly. The stale "rep_pen": 1.05 fixture drift is aligned to the
// installer's actual 1.0 here (TEST-ONLY; no production sampling change).
static const std::uint64_t kM7A2BundledSizeBytes = 1908528448ull;
static const char* kM7A2BundledItem =
    "{\"id\": \"hy-mt3-1.8b-q8\", \"family\": \"ggml-translate\", "
    "\"files\": [\"Hy-MT3-1.8B-Q8_0.gguf\"], \"capabilities\": "
    "[\"translate\"], \"origin\": \"bundled\", \"size_bytes\": 1908528448, "
    "\"sha256\": "
    "\"03e246991a57d31fe01ac203331e032eabd327ffd0098e570411b811f6119af8\", "
    "\"resource\": {\"vram_mb\": 2400, \"ctx\": 4096, \"max_sessions\": 1, "
    "\"residency\": \"ondemand\", \"eviction\": \"evict\", \"priority\": 9}, "
    "\"profiles\": {\"default\": {\"temperature\": 0.0, \"top_p\": 0.6, "
    "\"top_k\": 20, \"rep_pen\": 1.0, "
    "\"prompt_template_ref\": \"hymt2-official\"}}, "
    "\"lang_pairs\": [\"*\"]}";

void TestM7RegistryMergeUninstall() {
    std::cout << "[RUN] Testing M7 A-2/A-3 registry merge & user-model protection..."
              << std::endl;
    const int failures_before = g_failed_count;
    namespace ehr = emebalachat::engine_host_registry;

    // ---- (e1) the installer's canonical bundled item parses (Ok, origin) ---
    {
        const std::string doc =
            std::string("{\"schema_version\": 1, \"models\": [") +
            kM7A2BundledItem + "]}";
        const auto r = ehr::ParseRegistryJson(doc);
        TEST_CHECK(r.status == ehr::LoadStatus::Ok,
                   "A-2 (e): compact installer-merged envelope parses Ok");
        TEST_CHECK(r.registry.models.size() == 1,
                   "A-2 (e): one bundled item in the merged document");
        if (r.status == ehr::LoadStatus::Ok && !r.registry.models.empty()) {
            const ehr::ModelEntry& m = r.registry.models[0];
            TEST_CHECK(m.id == "hy-mt3-1.8b-q8" && m.origin == "bundled",
                       "A-2 (e): bundled id/origin intact after the shape swap");
            TEST_CHECK(m.resource.priority == 9 && m.resource.residency == "ondemand" &&
                           m.resource.eviction == "evict",
                       "A-2 (e): resource block round-trips (emitted values are the clamped ones)");
            TEST_CHECK(m.profiles.count("default") == 1 &&
                           m.profiles.at("default").prompt_template_ref == "hymt2-official",
                       "A-2 (e): default sampling profile survives the compact shape");
            // 261203_0001 (issue 4 / F2): identity fields land EXACT.
            TEST_CHECK(m.size_bytes == kM7A2BundledSizeBytes,
                       "A-2 (e): size_bytes parses to the exact byte size (bare integer)");
            TEST_CHECK(m.sha256 ==
                           std::string(emebalachat::engine_host::kExpectedModelSha256),
                       "A-2 (e): sha256 is the exact lowercase digest and mirrors "
                       "engine_host::kExpectedModelSha256 (261203_0001 MT3 installer "
                       "migration: the fixture is the rotated canonical MT3 item)");
            TEST_CHECK(m.profiles.count("default") == 1 &&
                           m.profiles.at("default").rep_pen == 1.0,
                       "A-2 (e): rep_pen fixture aligned to the installer's 1.0 (261203_0001)");
        }
        // BOM-prefixed variant (defensive: LoadRegistryDocument strips one,
        // but the writer tolerance must stay regardless — REQ-048 R2).
        const auto rb = ehr::ParseRegistryJson(std::string("\xEF\xBB\xBF") + doc);
        TEST_CHECK(rb.status == ehr::LoadStatus::Ok,
                   "A-2 (e): BOM-prefixed compact document still parses (R2 tolerance)");
    }

    // ---- (e2, 261203_0001): fail-closed identity shapes ----------------------
    {
        // A QUOTED size_bytes refuses the whole item (ParseModelItem:
        // is_string -> false -> the item is skipped; the document stays Ok
        // with zero models).
        const std::string good_size = "\"size_bytes\": 1908528448";
        std::string quoted = kM7A2BundledItem;
        const auto qpos = quoted.find(good_size);
        TEST_CHECK(qpos != std::string::npos,
                   "A-2 (e2): fixture carries the bare size field");
        if (qpos != std::string::npos) {
            quoted.replace(qpos, good_size.size(), "\"size_bytes\": \"1908528448\"");
            const auto rq = ehr::ParseRegistryJson(
                std::string("{\"schema_version\": 1, \"models\": [") + quoted + "]}");
            TEST_CHECK(rq.status == ehr::LoadStatus::Ok && rq.registry.models.empty(),
                       "A-2 (e2): quoted size_bytes REFUSES the item (parser fail-closed)");
        }
        // A short sha256 refuses the item too (exactly 64 hex required).
        const std::string good_sha(emebalachat::engine_host::kExpectedModelSha256);
        std::string shortsha = kM7A2BundledItem;
        const auto spos = shortsha.find(good_sha);
        TEST_CHECK(spos != std::string::npos, "A-2 (e2): fixture carries the exact digest");
        if (spos != std::string::npos) {
            shortsha.replace(spos, good_sha.size(), good_sha.substr(0, 63));
            const auto rs = ehr::ParseRegistryJson(
                std::string("{\"schema_version\": 1, \"models\": [") + shortsha + "]}");
            TEST_CHECK(rs.status == ehr::LoadStatus::Ok && rs.registry.models.empty(),
                       "A-2 (e2): 63-hex sha256 REFUSES the item (parser fail-closed)");
        }
    }

    // ---- (e3, 261203_0001): serialize -> reparse identity round-trip ----------
    {
        const std::string doc =
            std::string("{\"schema_version\": 1, \"models\": [") + kM7A2BundledItem + "]}";
        const auto loaded = ehr::ParseRegistryJson(doc);
        TEST_CHECK(loaded.status == ehr::LoadStatus::Ok, "A-2 (e3): base doc loads");
        const std::string ser = ehr::SerializeRegistry(loaded.registry);
        TEST_CHECK(ser.find("\"size_bytes\": 1908528448") != std::string::npos &&
                       ser.find("\"sha256\": \"" +
                                std::string(emebalachat::engine_host::kExpectedModelSha256) +
                                "\"") != std::string::npos,
                   "A-2 (e3): serializer emits bare-integer size_bytes + quoted sha256");
        const auto rr = ehr::ParseRegistryJson(ser);
        TEST_CHECK(rr.status == ehr::LoadStatus::Ok && rr.registry.models.size() == 1 &&
                       rr.registry.models[0].size_bytes == kM7A2BundledSizeBytes &&
                       rr.registry.models[0].sha256 ==
                           std::string(emebalachat::engine_host::kExpectedModelSha256),
                   "A-2 (e3): identity survives a serialize -> reparse round-trip");
    }

    // Shared staging area under the temp dir — the real store is never touched.
    const std::filesystem::path stage =
        std::filesystem::temp_directory_path() / "emebala_m7_registry_merge_test";
    std::error_code sec;
    std::filesystem::remove_all(stage, sec);
    std::filesystem::create_directories(stage, sec);
    TEST_CHECK(!sec && std::filesystem::exists(stage), "stage: temp store created");

    const auto read_file = [](const std::filesystem::path& p) {
        std::ifstream in(p, std::ios::binary);
        return std::string((std::istreambuf_iterator<char>(in)),
                           std::istreambuf_iterator<char>());
    };

    // ---- (a)+(b) app-side merge preserving existing items & origins -------
    {
        // Start from the installer-shaped document (bundled item only)...
        const std::string installer_doc =
            std::string("{\"schema_version\": 1, \"models\": [") +
            kM7A2BundledItem + "]}";
        auto loaded = ehr::ParseRegistryJson(installer_doc);
        TEST_CHECK(loaded.status == ehr::LoadStatus::Ok, "A-2 (a): base doc loads");
        // ...append a user model exactly like RegisterUserGgufModel does...
        ehr::ModelEntry user;
        user.id = "user-mymodel";
        user.family = "ggml-translate";
        user.files = {"MyModel.gguf"};
        user.origin = "user";
        loaded.registry.models.push_back(user);
        // ...and persist through the atomic writer (the app's merge path).
        const auto w1 = ehr::WriteRegistryAtomically(loaded.registry, stage);
        TEST_CHECK(w1 == ehr::WriteOutcome::Ok, "A-2 (a): atomic merge write lands Ok");
        // Re-read from disk: the pre-existing bundled item survived the app
        // rewrite with origin "bundled", the user entry landed with "user".
        const auto re = ehr::ParseRegistryJson(read_file(stage / L"registry.json"));
        TEST_CHECK(re.status == ehr::LoadStatus::Ok && re.registry.models.size() == 2,
                   "A-2 (a): both items present after the app rewrite");
        if (re.status == ehr::LoadStatus::Ok && re.registry.models.size() == 2) {
            const ehr::ModelEntry* b = re.registry.FindModel("hy-mt3-1.8b-q8");
            const ehr::ModelEntry* u = re.registry.FindModel("user-mymodel");
            TEST_CHECK(b && b->origin == "bundled",
                       "A-2 (a): bundled item content preserved verbatim by the merge");
            TEST_CHECK(u && u->origin == "user",
                       "A-2 (b): origin:\"user\" survives the rewrite");
            // 261203_0001: the identity pair survives an app-side
            // read-modify-write (parse -> append -> serialize -> reparse).
            TEST_CHECK(b && b->size_bytes == kM7A2BundledSizeBytes &&
                           b->sha256 ==
                               std::string(emebalachat::engine_host::kExpectedModelSha256),
                       "A-2 (a): size_bytes/sha256 survive the app rewrite (261203_0001)");
        }
        // No torn residue: the .tmp sibling must be gone after success.
        TEST_CHECK(!std::filesystem::exists(stage / L"registry.json.tmp", sec),
                   "A-2 (d): no .tmp residue after a successful atomic write");
        // Overwrite an existing target (rename-replace path, not just create).
        const auto w2 = ehr::WriteRegistryAtomically(loaded.registry, stage);
        TEST_CHECK(w2 == ehr::WriteOutcome::Ok,
                   "A-2 (d): atomic write replaces an existing registry.json (Ok)");
        TEST_CHECK(read_file(stage / L"registry.json") ==
                       ehr::SerializeRegistry(loaded.registry),
                   "A-2 (d): landed bytes equal the serialized document exactly");
    }

    // ---- (c) writer fail-closure on a damaged pre-existing file -----------
    {
        // A damaged registry on disk must survive a REFUSED write untouched:
        // the atomic writer only ever replaces the target via rename, and a
        // rejected serialization never reaches the filesystem at all.
        const std::string damaged = "{\"schema_version\": 1, \"models\": [ {\"id\":";
        {
            std::ofstream f(stage / L"registry.json", std::ios::binary | std::ios::trunc);
            f << damaged;
        }
        ehr::Registry bad;
        bad.schema_version = ehr::kRegistrySchemaVersion;
        ehr::ModelEntry escape;
        escape.id = "x";
        escape.family = "f";
        escape.files = {"..\\evil.gguf"}; // parser-and-writer-rejected shape
        escape.origin = "user";
        bad.models.push_back(escape);
        const auto refused = ehr::WriteRegistryAtomically(bad, stage);
        TEST_CHECK(refused == ehr::WriteOutcome::SerializeRefused,
                   "A-2 (c): non-bare filename refuses with SerializeRefused");
        TEST_CHECK(read_file(stage / L"registry.json") == damaged,
                   "A-2 (c): refused write leaves the previous document BYTE-INTACT");
        TEST_CHECK(!std::filesystem::exists(stage / L"registry.json.tmp", sec),
                   "A-2 (c): refused write leaves no .tmp behind");
    }

    std::filesystem::remove_all(stage, sec);

    // ---- (f) structural pins: installer merge + A-3 cleanup wiring ---------
    {
        const auto read_src = [](const wchar_t* rel, std::string& out) {
            const std::filesystem::path p = ResolveRepoFile(rel);
            if (p.empty()) return false;
            std::ifstream in(p, std::ios::binary);
            if (!in) return false;
            std::ostringstream ss;
            ss << in.rdbuf();
            out = ss.str();
            return true;
        };

        std::string iss_src;
        TEST_CHECK(read_src(L"installer\\setup.iss", iss_src), "pin: setup.iss readable");
        // A-2: the merge exists and no longer carries the create-if-missing
        // early-exit or the raw line-array writer.
        TEST_CHECK(iss_src.find("REGISTRY_BUNDLED_ITEM_PREFIX = '{\"id\": \"hy-mt3-1.8b-q8\"") !=
                       std::string::npos,
                   "pin: A-2 canonical bundled item constant present (prefix fragment)");
        TEST_CHECK(iss_src.find("lang_pairs\": [\"*\"]}'") != std::string::npos,
                   "pin: A-2 canonical bundled item constant present (suffix fragment)");
        // 261203_0001 (issue 4 / F2): identity-field producer pins. The suffix
        // carries the bare-integer size and the OPENED quoted sha; the digest
        // literal itself is spliced from EXPECTED_MODEL_SHA256 (single source
        // of truth - no pasted copy inside the suffix).
        TEST_CHECK(iss_src.find("\"size_bytes\": 1908528448, \"sha256\": \"") !=
                       std::string::npos,
                   "pin: bundled item carries bare-integer size_bytes + quoted sha256 opener");
        TEST_CHECK(iss_src.find("REGISTRY_BUNDLED_ITEM_SUFFIX + EXPECTED_MODEL_SHA256 +") !=
                       std::string::npos,
                   "pin: WriteRegistryFile splices EXPECTED_MODEL_SHA256 into the item "
                   "(digest literal not duplicated in the suffix)");
        // Reassemble the canonical item from the setup.iss literals and compare
        // byte-for-byte with kM7A2BundledItem (the "EXACT canonical" claim).
        {
            const auto pascal_lit = [&iss_src](const char* decl, std::string& out) {
                const std::string key = std::string(decl) + " = '";
                const auto a = iss_src.find(key);
                if (a == std::string::npos) return false;
                const auto s = a + key.size();
                const auto e = iss_src.find('\'', s);
                if (e == std::string::npos) return false;
                out = iss_src.substr(s, e - s);
                return true;
            };
            std::string pfx, sfx, tail, fname, sha;
            const bool got = pascal_lit("REGISTRY_BUNDLED_ITEM_PREFIX", pfx) &&
                             pascal_lit("REGISTRY_BUNDLED_ITEM_SUFFIX", sfx) &&
                             pascal_lit("REGISTRY_BUNDLED_ITEM_SUFFIX_TAIL", tail) &&
                             pascal_lit("MODEL_FILENAME", fname) &&
                             pascal_lit("EXPECTED_MODEL_SHA256", sha);
            TEST_CHECK(got,
                       "pin: the five item-assembly literals extract cleanly from setup.iss");
            if (got) {
                TEST_CHECK(pfx + fname + sfx + sha + tail == kM7A2BundledItem,
                           "pin: PREFIX+MODEL_FILENAME+SUFFIX+EXPECTED_MODEL_SHA256+SUFFIX_TAIL "
                           "reassembles EXACTLY the canonical fixture (261203_0001)");
                TEST_CHECK(sha == std::string(emebalachat::engine_host::kExpectedModelSha256),
                           "pin: setup.iss EXPECTED_MODEL_SHA256 mirrors the CANONICAL MT3 "
                           "digest (261203_0001 installer migration; the engine client pin)");
            }
        }
        // The app-side size/digest mirrors stay in sync with the installer.
        {
            std::string md_hdr;
            TEST_CHECK(read_src(L"src\\model_downloader.hpp", md_hdr),
                       "pin: model_downloader.hpp readable");
            TEST_CHECK(md_hdr.find("kModelExpectedBytes = 1908528448ull") !=
                           std::string::npos,
                       "pin: model_downloader.hpp kModelExpectedBytes is the canonical MT3 size "
                       "(261203_0001 MT3 phase 2 + installer migration: downloader, engine and "
                       "installer literals all agree)");
            TEST_CHECK(md_hdr.find(
                           std::string(emebalachat::engine_host::kLegacyModelSha256)) !=
                           std::string::npos,
                       "pin: model_downloader.hpp kModelSha256Pin preserves the LEGACY MT2 "
                       "digest exactly (decline-path contract; 261203_0001)");
        }
        TEST_CHECK(iss_src.find("M7 A-2: registry.json merged") != std::string::npos,
                   "pin: A-2 merge result is logged by WriteRegistryFile");
        TEST_CHECK(iss_src.find("user registration preserved") != std::string::npos,
                   "pin: A-2 origin:\"user\" override of the bundled id is the documented rule");
        // 261203_0001 MT3 installer migration: the legacy bundled id is the
        // SAME owned slot, outcome-gated (migrated in place ONLY on a
        // completed MT3 download/verify/place; every other outcome stays
        // byte-verbatim - never two active bundled translate rows, never a
        // silently deleted legacy file).
        TEST_CHECK(iss_src.find("REGISTRY_LEGACY_BUNDLED_ID = 'hy-mt2-1.8b-q8'") !=
                       std::string::npos,
                   "pin (261203_0001): the legacy bundled id is preserved exactly as the "
                   "second owned-slot identity");
        TEST_CHECK(iss_src.find("(Id = REGISTRY_BUNDLED_ID) or (Id = REGISTRY_LEGACY_BUNDLED_ID)") !=
                       std::string::npos,
                   "pin (261203_0001): WriteRegistryFile treats BOTH bundled ids as the ONE "
                   "owned ggml-translate slot");
        TEST_CHECK(iss_src.find("(Origin = 'bundled') and ModelUpgradeMigrated") !=
                       std::string::npos,
                   "pin (261203_0001): the legacy row migrates ONLY on the completed-download "
                   "latch (outcome-gated single bundled slot)");
        TEST_CHECK(iss_src.find("preserved byte-verbatim (upgrade declined / failed / skipped") !=
                       std::string::npos,
                   "pin (261203_0001): decline/failure/skip leaves the legacy row byte-verbatim");
        TEST_CHECK(iss_src.find("already exists - leaving it untouched (idempotent") ==
                       std::string::npos,
                   "pin: the pre-A-2 create-if-missing early-exit is gone");
        TEST_CHECK(iss_src.find("function WriteTextFileAtomic") != std::string::npos,
                   "pin: the installer shares the atomic tmp+rename write strategy");
        TEST_CHECK(iss_src.find("'bundled' then") != std::string::npos,
                   "pin: the merge compares the existing item's origin before refreshing");
        // A-3: blanket DelTree of the shared store is replaced by the
        // registry-aware, bundled-only cleanup (fail-closed on damage).
        TEST_CHECK(iss_src.find("DelTree(CommonDir, True, True, True)") == std::string::npos,
                   "pin: A-3 blanket DelTree(CommonDir) removed");
        TEST_CHECK(iss_src.find("CleanupSharedEngineStore(CommonDir)") != std::string::npos,
                   "pin: A-3 CurUninstallStepChanged calls the registry-aware cleanup");
        TEST_CHECK(iss_src.find("procedure CleanupSharedEngineStore") != std::string::npos,
                   "pin: A-3 cleanup procedure defined");
        TEST_CHECK(iss_src.find("ENTIRE shared store is preserved (destructive fallback forbidden)") !=
                       std::string::npos,
                   "pin: A-3 damaged-registry fail-closed preserve path present");
        TEST_CHECK(iss_src.find("not a safe bare name") != std::string::npos,
                   "pin: A-3 IsSafeBareName tampering guard wired into the deletion path");
        TEST_CHECK(iss_src.find("user item(s) preserved verbatim") != std::string::npos,
                   "pin: A-3 rewrite keeps user items and logs the preservation");

        // D1 regression pin (260922 P5 audit): LoadRegistryDocument must assign
        // Result := True on its SUCCESS path. Before the fix the body fell off
        // `end;` with Result still False, so every existing-file read returned
        // False: the A-2 merge and the A-3 registry-aware cleanup were
        // permanently fail-closed (silently unreachable, never exercised at
        // runtime). The pin extracts the function body and asserts (i) the
        // fail-closed read-guard is unchanged, (ii) a bare `Result := True;`
        // assignment exists, (iii) it sits AFTER the guard (success path only)
        // and after the default `Result := False;` initialisation.
        {
            const std::string fn_hdr =
                "function LoadRegistryDocument(const Path: String; out Doc: String): Boolean;";
            const auto h = iss_src.find(fn_hdr);
            TEST_CHECK(h != std::string::npos, "pin D1: LoadRegistryDocument header present");
            if (h != std::string::npos) {
                const auto body_end = iss_src.find("\nend;", h);
                TEST_CHECK(body_end != std::string::npos, "pin D1: LoadRegistryDocument body closes");
                if (body_end != std::string::npos) {
                    const std::string body = iss_src.substr(h, body_end - h);
                    const auto init = body.find("Result := False;");
                    const auto guard = body.find("if not LoadStringFromFile(Path, Raw) then");
                    // Match only a real assignment line: the fix's comment text
                    // contains "Result := True," (comma) and cannot alias here.
                    const auto tru = body.find("Result := True;");
                    TEST_CHECK(init != std::string::npos,
                               "pin D1: default return stays False before any read");
                    TEST_CHECK(guard != std::string::npos,
                               "pin D1: unreadable-file fail-closed Exit guard unchanged");
                    TEST_CHECK(tru != std::string::npos,
                               "pin D1: success path assigns Result := True (D1 fix)");
                    TEST_CHECK(init != std::string::npos && guard != std::string::npos &&
                                   tru != std::string::npos && init < guard && guard < tru,
                               "pin D1: Result := True ordered AFTER the fail-closed guard");
                }
            }
        }

        // 261203_0001 M1-09 A-7: the app writers persist through the shared
        // cross-process transaction, not a stale snapshot's direct write.
        std::string main_src;
        TEST_CHECK(read_src(L"src\\main.cpp", main_src), "pin: main.cpp readable");
        // 261227 FX-2: P1-03 moved the post-copy write half of the registration
        // VERBATIM into CompleteUserGgufRegistration (defined ABOVE
        // RegisterUserGgufModel; drained on the GUI thread from kMsgGgufCopyDone
        // after the worker reports Completed). The M1-09 (A-4) gated transaction
        // — and the chain below — now lives in that function.
        const auto main_registration = main_src.find(
            "void CompleteUserGgufRegistration(AppConfig& config, TranslationManager& engine,");
        const auto main_txn = main_src.find(
            "engine_host_registry::UpdateRegistryTransaction(", main_registration);
        const auto main_fresh_reuse = main_src.find(
            "for (const auto& m : fresh.models)", main_txn);
        const auto main_missing_schema = main_src.find(
            "fresh.schema_version = engine_host_registry::kRegistrySchemaVersion;",
            main_txn);
        const auto main_append = main_src.find(
            "emebalachat::modeldownloader::BuildUserGgufModelEntry(final_model_id,",
            main_txn);
        const auto main_outcome = main_src.find("if (merge_outcome ==", main_txn);
        TEST_CHECK(main_registration != std::string::npos &&
                       main_txn != std::string::npos &&
                       main_fresh_reuse != std::string::npos &&
                       main_missing_schema != std::string::npos &&
                       main_append != std::string::npos &&
                       main_outcome != std::string::npos &&
                       main_registration < main_txn && main_txn < main_fresh_reuse &&
                       main_fresh_reuse < main_missing_schema &&
                       main_missing_schema < main_append && main_append < main_outcome,
                   "M1-09 A-7: main registration reuses the fresh in-gate document, "
                   "seeds Missing schema, appends through the shared entry authority, "
                   "then handles the transaction outcome");
        TEST_CHECK(main_src.find("WriteRegistryAtomically(registry, models_dir)") ==
                       std::string::npos,
                   "M1-09 A-7: main never publishes its pre-copy registry snapshot");

        std::string mgr_src;
        TEST_CHECK(read_src(L"src\\ui\\gguf_model_manager_window.cpp", mgr_src),
                    "pin: gguf manager readable");
        const auto mgr_rename = mgr_src.find(
            "engine_host_registry::UpdateRegistryTransaction(", mgr_src.find(
                "bool RunRenameFlow("));
        const auto mgr_rename_fresh = mgr_src.find(
            "RenameUserModelEntry(fresh, old_id, new_id)", mgr_rename);
        const auto mgr_rename_write = mgr_src.find(
            "return MV::Write;", mgr_rename_fresh);
        const auto mgr_rename_guard = mgr_src.find(
            "if (!ReportRegistryWriteFailure(dlg, outcome))", mgr_rename_write);
        const auto mgr_rename_persisted = mgr_src.find(
            "st->registry = std::move(persisted);", mgr_rename_guard);
        const auto mgr_rename_refresh = mgr_src.find(
            "RebuildManagerList(dlg, st);", mgr_src.find(
                "if (RunRenameFlow(dlg, st, old_id, &applied_new_id))"));
        TEST_CHECK(mgr_rename != std::string::npos && mgr_rename_fresh != std::string::npos &&
                       mgr_rename_write != std::string::npos &&
                       mgr_rename_guard != std::string::npos &&
                       mgr_rename_persisted != std::string::npos &&
                       mgr_rename_refresh != std::string::npos &&
                       mgr_rename < mgr_rename_fresh &&
                       mgr_rename_fresh < mgr_rename_write &&
                       mgr_rename_write < mgr_rename_guard &&
                       mgr_rename_guard < mgr_rename_persisted &&
                       mgr_rename_persisted < mgr_rename_refresh,
                   "M1-09 A-7: manager rename mutates only the fresh transaction document; "
                   "a failed/aborted write cannot refresh dialog state from a stale snapshot");
        const auto mgr_delete = mgr_src.find(
            "engine_host_registry::UpdateRegistryTransaction(", mgr_src.find(
                "case IDC_MGR_DELETE: {"));
        const auto mgr_delete_remove = mgr_src.find(
            "RemoveUserModelEntry(fresh, old_id)", mgr_delete);
        const auto mgr_delete_write = mgr_src.find("return MV::Write;", mgr_delete_remove);
        const auto mgr_delete_guard = mgr_src.find(
            "if (!ReportRegistryWriteFailure(dlg, outcome))", mgr_delete_write);
        const auto mgr_delete_persisted = mgr_src.find(
            "st->registry = std::move(persisted);", mgr_delete_guard);
        const auto mgr_delete_refresh = mgr_src.find(
            "RefreshManagerView(dlg, st);", mgr_delete_persisted);
        TEST_CHECK(mgr_delete != std::string::npos && mgr_delete_remove != std::string::npos &&
                       mgr_delete_write != std::string::npos &&
                       mgr_delete_guard != std::string::npos &&
                       mgr_delete_persisted != std::string::npos &&
                       mgr_delete_refresh != std::string::npos &&
                       mgr_delete < mgr_delete_remove &&
                       mgr_delete_remove < mgr_delete_write &&
                       mgr_delete_write < mgr_delete_guard &&
                       mgr_delete_guard < mgr_delete_persisted &&
                       mgr_delete_persisted < mgr_delete_refresh,
                   "M1-09 A-7: manager delete removes only from the fresh in-gate document "
                   "and publishes dialog state only after the transaction succeeds");
        const auto mgr_hf_register = mgr_src.find(
            "bool HfRegisterDownloaded(HWND dlg, HfAddDialogState* st) {");
        const auto mgr_hf_scan = mgr_src.find(
            "engine_host_registry::UpdateRegistryTransaction(", mgr_hf_register);
        const auto mgr_hf_fresh_reuse = mgr_src.find(
            "HfScanFreshForFile(fresh, st->worker_filename)", mgr_hf_scan);
        const auto mgr_hf_move = mgr_src.find(
            "std::filesystem::rename(st->worker_tmp, final_path, ec_move)",
            mgr_hf_fresh_reuse);
        const auto mgr_hf_append_txn = mgr_src.find(
            "engine_host_registry::UpdateRegistryTransaction(", mgr_hf_move);
        const auto mgr_hf_recheck = mgr_src.find(
            "HfScanFreshForFile(fresh, st->worker_filename)", mgr_hf_append_txn);
        const auto mgr_hf_append = mgr_src.find(
            "emebalachat::modeldownloader::BuildUserGgufModelEntry(ident.model_id,",
            mgr_hf_recheck);
        const auto mgr_hf_guard = mgr_src.find(
            "if (!ReportRegistryWriteFailure(dlg, outcome))", mgr_hf_append);
        TEST_CHECK(mgr_hf_register != std::string::npos &&
                       mgr_hf_scan != std::string::npos &&
                       mgr_hf_fresh_reuse != std::string::npos &&
                       mgr_hf_move != std::string::npos &&
                       mgr_hf_append_txn != std::string::npos &&
                       mgr_hf_recheck != std::string::npos &&
                       mgr_hf_append != std::string::npos &&
                       mgr_hf_guard != std::string::npos &&
                       mgr_hf_register < mgr_hf_scan &&
                       mgr_hf_scan < mgr_hf_fresh_reuse &&
                       mgr_hf_fresh_reuse < mgr_hf_move &&
                       mgr_hf_move < mgr_hf_append_txn &&
                       mgr_hf_append_txn < mgr_hf_recheck &&
                       mgr_hf_recheck < mgr_hf_append && mgr_hf_append < mgr_hf_guard,
                   "M1-09 A-7: HF add scans fresh state before move, rechecks fresh state "
                   "after move, appends with the shared entry authority, and gates "
                   "engine/config activation on a successful transaction");
        TEST_CHECK(mgr_src.find("WriteRegistryAtomically(registry, models_dir)") ==
                       std::string::npos &&
                       mgr_src.find("UI/GgufManager/022: activated registered model ") !=
                           std::string::npos,
                   "M1-09 A-7: manager uses the transaction rather than a direct atomic "
                   "snapshot write and keeps the shape-only activation log");

        // 261203_0001 M1-09 A-6: installer create/merge is inside the same
        // exclusive gate as the C++ transaction. Unique-temp publication and
        // own-temp failure cleanup replace the retired fixed-tmp site names.
        const auto iss_write = iss_src.find("procedure WriteRegistryFile();");
        const auto iss_acquire = iss_src.find("RegistryGateAcquire(GateDir)", iss_write);
        const auto iss_create_decision = iss_src.find("if not FileExists(RegistryPath) then",
                                                      iss_acquire);
        const auto iss_load = iss_src.find("LoadRegistryDocument(RegistryPath, Doc)",
                                           iss_create_decision);
        const auto iss_merge_guard = iss_src.find(
            "StoreWriteRefused('WriteRegistryFile/merge-pre-write',", iss_load);
        const auto iss_publish = iss_src.find(
            "WriteTextFileAtomic(RegistryPath, JsonBuildRegistryDoc(Merged))", iss_merge_guard);
        const auto iss_release = iss_src.find("RegistryGateRelease();", iss_publish);
        TEST_CHECK(iss_write != std::string::npos && iss_acquire != std::string::npos &&
                       iss_create_decision != std::string::npos && iss_load != std::string::npos &&
                       iss_merge_guard != std::string::npos && iss_publish != std::string::npos &&
                       iss_release != std::string::npos && iss_write < iss_acquire &&
                       iss_acquire < iss_create_decision && iss_create_decision < iss_load &&
                       iss_load < iss_merge_guard && iss_merge_guard < iss_publish &&
                       iss_publish < iss_release,
                   "M1-09 A-6/A-7: installer acquires the gate before create/load, merges "
                   "the fresh document, publishes atomically, then releases in finally");
        const auto iss_atomic = iss_src.find("function WriteTextFileAtomic(");
        const auto iss_temp = iss_src.find("Tmp := RegistryTempPath(Path);", iss_atomic);
        const auto iss_create_new = iss_src.find("CREATE_NEW", iss_temp);
        const auto iss_reparse = iss_src.find("if RegistryFileHandleReparse(H) then",
                                              iss_create_new);
        const auto iss_flush = iss_src.find("if not FlushFileBuffers(H) then", iss_reparse);
        const auto iss_replace = iss_src.find(
            "MoveFileExW(Tmp, Path, MOVEFILE_REPLACE_EXISTING or MOVEFILE_WRITE_THROUGH)",
            iss_flush);
        TEST_CHECK(iss_atomic != std::string::npos && iss_temp != std::string::npos &&
                       iss_create_new != std::string::npos && iss_reparse != std::string::npos &&
                       iss_flush != std::string::npos && iss_replace != std::string::npos &&
                       iss_atomic < iss_temp && iss_temp < iss_create_new &&
                       iss_create_new < iss_reparse && iss_reparse < iss_flush &&
                       iss_flush < iss_replace,
                   "M1-09 A-6/A-7: installer uses a unique CREATE_NEW temp, rejects "
                   "reparse handles, flushes, then atomically replaces the target");
        TEST_CHECK(iss_src.find("Tmp := Path + '.tmp';") == std::string::npos &&
                       iss_src.find("DeleteFile(Path);") == std::string::npos &&
                       iss_src.find("DeleteFileW(Tmp);") != std::string::npos,
                   "M1-09 A-6/A-7: installer has no fixed-temp or delete-target fallback "
                   "and cleans up only its own temp on failure");

        // ---- REQ-CP T7 (session 260928_0001, design §11 T7): the installer
        // seeds the family-shared per-client engine policy file
        // %LOCALAPPDATA%\Emebala\Common\engine_client_policy.json CREATE-IF-
        // ABSENT ONLY. The payload ships in setup.exe via a [Files] entry
        // whose source is the repo asset; Inno's copy semantics skip an
        // existing destination without overwrite, so a reinstall of one
        // family NEVER touches an existing file (section-preserving
        // semantics = first installer wins). The Common store must SURVIVE
        // this family's uninstall (family-ownership rule, same contract as
        // the registry.json entry above), so the entry must carry
        // uninsneveruninstall and no [UninstallDelete]/cleanup path may
        // target the policy file.
        TEST_CHECK(iss_src.find(
                       "Source: \"assets\\engine_client_policy.seed.json\"; DestDir: \"{localappdata}\\Emebala\\Common\"; "
                       "DestName: \"engine_client_policy.json\"; Flags: onlyifdoesntexist uninsneveruninstall") !=
                        std::string::npos,
                    "pin: T7 [Files] entry seeds engine_client_policy.json create-if-absent "
                    "with uninsneveruninstall (Common store survives uninstall)");
        // F2/P0 (code-reviewer 054228): default Inno replace-rule 4 overwrites an
        // existing UNVERSIONED dest file, and ignoreversion replaces regardless of
        // version — so create-if-absent REQUIRES the onlyifdoesntexist flag. Pin
        // the semantic flag explicitly so a future drop silently reintroduces the
        // overwrite-the-hand-authored-file defect (F2 data loss) instead of going
        // green over it.
        TEST_CHECK(iss_src.find(
                       "DestName: \"engine_client_policy.json\"; Flags: onlyifdoesntexist") !=
                        std::string::npos,
                    "pin: T7 seed entry carries onlyifdoesntexist (Inno create-if-absent; "
                    "default/ignoreversion would overwrite a hand-authored policy)");
        // F3/P2 MANUAL QA STEP (NON-AUTOMATABLE): Inno runtime [Files] semantics
        // cannot be exercised from this in-repo structural pin. Before each
        // installer release, verify reinstall-preservation by hand:
        //   install -> hand-edit engine_client_policy.json (change model_id /
        //   sampling, add an unknown top-level section) -> reinstall the SAME
        //   family -> confirm the file is byte-unchanged (hand-authored edits and
        //   the unknown section survive). Design §11 T7: "reinstall preserves".
        // A structural pin cannot prove this; the manual matrix step is the only
        // true evidence.
        {
            // Scan SETUP.ISS ONLY (not this .inc) so the pin's own failure-message
            // string — which names the policy file — cannot self-match (the same
            // self-reference class the B-T7 isolation pin documents; B-T8
            // REQ-B006/A1 surfaced it once the installer legitimately referenced
            // the policy again). Every remaining line naming the policy file must
            // be an ALLOWED form; anything else (a DeleteFile/[UninstallDelete]/
            // overwrite target) fails:
            //   (1) the seed [Files] entry (its Source names the seed asset; its
            //       DestName carries the DEPLOYED filename — both legitimate), or
            //       any reference to the seed ASSET,
            //   (2) a ';' comment,
            //   (3) the Plan-B REQ-B006 / gate A1 (B-T8) original-user seeding:
            //       WritePolicySeedIfAbsent() writes the seed into the original-user
            //       store and the A1 uninstall cleanup removes it on last-app-empty-
            //       store — by DESIGN, since the [Files] entry's constant DestDir
            //       cannot reach the original-user store. The A1 code assembles the
            //       deployed filename at RUNTIME from split pieces so it does NOT
            //       match the scan token; the matching lines are the procedure
            //       header/call site (naming the procedure, not the file) and the
            //       seed-asset reads — all legitimate.
            const std::string kPolicyToken = std::string("engine_") + "client_" + "policy";
            const std::string kSeedAssetSuffix =
                std::string("engine_") + "client_" + "policy" + ".seed.json";
            std::istringstream stream(iss_src);   // setup.iss only
            std::string line;
            bool only_allowed_refs = true;
            while (std::getline(stream, line)) {
                if (line.find(kPolicyToken) == std::string::npos) continue;
                const bool is_seed_asset_ref =
                    line.find(kSeedAssetSuffix) != std::string::npos;
                // ';' (section) OR '//' ([Code]) comment — comments name the file
                // for documentation and are never executable delete/overwrite
                // targets, so both are allowed (B-T8 REQ-B006/A1 surfaced that
                // the A1 seeding comments are // style).
                const bool is_comment = (!line.empty() && line[0] == ';') ||
                                        (line.size() >= 2 && line[0] == '/' && line[1] == '/');
                // A1 original-user seeding procedure header / call site (names the
                // procedure, not the deployed file — that is runtime-assembled).
                const bool is_a1_seeding =
                    line.find("WritePolicySeedIfAbsent") != std::string::npos;
                if (!is_seed_asset_ref && !is_comment && !is_a1_seeding)
                    only_allowed_refs = false;
            }
            TEST_CHECK(only_allowed_refs,
                        std::string("pin: T7 every ") + kPolicyToken +
                        " reference is the seed entry/asset, a comment, or the A1 "
                        "original-user seeding (no DeleteFile/UninstallDelete targets it)");
        }
        const auto read_seed = [](const wchar_t* rel, std::string& out) {
            const std::filesystem::path p = ResolveRepoFile(rel);
            if (p.empty()) return false;
            std::ifstream in(p, std::ios::binary);
            if (!in) return false;
            std::ostringstream ss;
            ss << in.rdbuf();
            out = ss.str();
            return true;
        };
        std::string seed_src;
        TEST_CHECK(read_seed(L"installer\\assets\\engine_client_policy.seed.json", seed_src),
                    "pin: T7 seed asset readable");
        if (!seed_src.empty()) {
            TEST_CHECK(seed_src.find("\"schema_version\": 1") != std::string::npos,
                        "pin: T7 seed schema_version is 1");
            TEST_CHECK(seed_src.find("\"emebala-chat\"") != std::string::npos &&
                           seed_src.find("\"emebala-listner\"") != std::string::npos &&
                           seed_src.find("\"emebala-reader\"") != std::string::npos,
                        "pin: T7 seed carries the three canonical client sections "
                        "(emebala-listner typo-preserved)");
            TEST_CHECK(seed_src.find("\"prompt_template_ref\": \"hymt2-official\"") !=
                           std::string::npos &&
                           seed_src.find("\"prompt_template_ref\": \"subtitle-realtime-v1\"") !=
                           std::string::npos &&
                           seed_src.find("\"prompt_template_ref\": \"literary-flow-v1\"") !=
                           std::string::npos,
                        "pin: T7 seed ships distinct prompt_template_refs per app (D2: "
                        "effective out of the box)");
            TEST_CHECK(seed_src.find("\"model_id\": \"\"") != std::string::npos,
                        "pin: T7 seed model_id empty (pinned bundled default, "
                        "zero-divergence stance)");
            TEST_CHECK(seed_src.find("\"temperature\": 0.0") != std::string::npos &&
                           seed_src.find("\"top_p\": 0.6") != std::string::npos &&
                           seed_src.find("\"top_k\": 20") != std::string::npos &&
                           seed_src.find("\"rep_pen\": 1.05") != std::string::npos,
                        "pin: T7 seed sampling defaults 0.0/0.6/20/1.05 present");
        }
    }

    std::cout << "  m7 registry merge/uninstall: "
              << (g_failed_count - failures_before) << " new failures" << std::endl;
}
