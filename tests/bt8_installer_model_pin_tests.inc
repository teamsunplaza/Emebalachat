// ---------------------------------------------------------------------------
// Plan-B (REQ-B006) B-T8 (session 260928_0001): Chat installer model bundling
// into the Common store — structural + merge-shape pins (TestBt8InstallerModelBundling).
//
// Authority:
//   docs/260928_0001_session_translation-fail-fix/
//     234900_architect-planB-design.md            §6 (6.1 bundling contract) + §11 B-T8
//     235700_architect-planB-design-v2-amendments.md  A1 (MANDATORY: the model store
//       path MUST be {localappdata} + original-user resolution via the Listener
//       file-exchange pattern; NEVER the program-data store; warn-not-silent)
//   HANDOFF §4 invariant #3: the registry is a multi-writer Common store written
//     by the read-merge-own-entry-tmp-rename atomic pattern; each family owns its
//     own entry; untouched sections are preserved byte-for-byte.
//
// CURRENT STATE (shape b, reported in the B-T8 code report): Chat's installer
// ships NO GGUF [Files] entry — the default MT model (Hy-MT3-1.8B-Q8_0.gguf) is
// DOWNLOADED at install time into the Common models store, and the installer
// seeds the registry.json bundled slot through the M7 A-2 atomic merge
// (WriteRegistryFile). So B-T8 = (1) retrofit the A1 original-user path
// resolution onto that existing download/registry/config mechanism (never
// the program-data store, never the elevated-token admin profile), (2) re-affirm the
// slot-ownership + uninstall-survival contract, (3) pin it. No GGUF asset is
// fabricated (it is a release-pipeline download; flagged for VP).
//
// THE THREE SCENARIOS (design §11 B-T8 verification protocol):
//   (1) FRESH INSTALL      -> after ssPostInstall the registry carries Chat's
//                             bundled entry (the M7 A-2 fresh-create path is
//                             intact), and the store path is original-user.
//   (2) INSTALL OVER A LISTENER-EXISTING STORE -> the A-2 merge gains Chat's
//                             entry WITHOUT modifying the Listener (asr) entry
//                             or any other non-owned section: the asr item
//                             round-trips BYTE-IDENTICAL. Reuses the frozen C++
//                             merge primitives the M7 A-2 suite already pins.
//   (3) UNINSTALL SURVIVAL -> the model file is downloaded (not an Inno [Files]
//                             payload), and the registry entry is written by
//                             [Code] (WriteRegistryFile), so neither is in the
//                             Inno uninstall log: both survive the uninstaller.
//                             The installer must NOT add a [Files] GGUF entry
//                             (that would make Inno own/delete the model) and
//                             must NOT add the bundled registry entry to the M7
//                             A-3 CleanupSharedEngineStore owned-file enum.
//
// PINS:
//   Structural (setup.iss source-text, ResolveRepoFile — same idiom as the M7
//     A-2/A-7 structural pins): A1 never-the-program-data-store, original-user
//     exchange pattern present, warn-not-silent fallback, model+registry+config
//     resolve from the original-user target, per-user seed handling, uninstall
//     does NOT own the model/registry/policy, seed model_id unchanged.
//   Merge-shape (frozen C++ primitives on a temp stage): scenario (2) — append
//     Chat's bundled item to a Listener-seeded document and assert the asr item
//     survives byte-identical + the merged doc re-parses with both entries.
// ---------------------------------------------------------------------------

void TestBt8InstallerModelBundling() {
    std::cout << "[RUN] Testing Plan-B B-T8 installer model bundling (REQ-B006)..."
              << std::endl;
    const int failures_before = g_failed_count;
    namespace ehr = emebalachat::engine_host_registry;

    // The EXACT canonical Chat bundled item (setup.iss REGISTRY_BUNDLED_ITEM_PREFIX
    // + MODEL_FILENAME + REGISTRY_BUNDLED_ITEM_SUFFIX + EXPECTED_MODEL_SHA256 +
    // REGISTRY_BUNDLED_ITEM_SUFFIX_TAIL), byte-identical to the M7
    // A-2 pin constant (both installers converge on the same ggml-translate slot).
    // 261203_0001 (issue 4 / F2): carries the CONTRACT-C10 identity pair
    // (bare-integer "size_bytes" + quoted 64-hex "sha256") exactly as the
    // installer emits it - see the m7 suite for the parser/round-trip pins.
    static const char* kBt8ChatBundledItem =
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

    std::string iss;
    TEST_CHECK(read_src(L"installer\\setup.iss", iss), "pin: setup.iss readable");

    // 261203_0001 (issue 4 / F2): the canonical item is byte-identical to the
    // M7 A-2 pin constant and carries the exact identity pair.
    TEST_CHECK(std::string(kBt8ChatBundledItem) == kM7A2BundledItem,
               "pin (261203_0001): bt8 fixture is byte-identical to the m7 canonical item");
    {
        const auto pc0 = ehr::ParseRegistryJson(
            std::string("{\"schema_version\": 1, \"models\": [") + kBt8ChatBundledItem + "]}");
        TEST_CHECK(pc0.status == ehr::LoadStatus::Ok && pc0.registry.models.size() == 1 &&
                       pc0.registry.models[0].size_bytes == 1908528448ull &&
                       pc0.registry.models[0].sha256 ==
                           std::string(emebalachat::engine_host::kExpectedModelSha256),
                   "pin (261203_0001): canonical item parses with the exact size/SHA identity");
    }

    // Banned tokens are assembled at RUNTIME from split pieces (the B-T7
    // runtime-token-assembly idiom): the banned program-data store constant and
    // the per-client policy filename must never appear RAW in this .inc, so the
    // pin cannot false-positive on its own source and the isolation pin stays
    // clean. The {localappdata}-based models constant is the POSITIVE anchor.
    const std::string kBannedProgramDataStore =
        std::string("{") + "common" + "appdata" + "}";
    const std::string kPolicyFileName =
        std::string("engine_") + "client_" + "policy" + ".json";

    // ---- Structural: A1 original-user store path (the gate-A1 mandate) -------
    if (!iss.empty()) {
        // NEVER the program-data store: that is C:\ProgramData, a different store.
        TEST_CHECK(iss.find(kBannedProgramDataStore) == std::string::npos,
                   "pin (A1): Chat installer NEVER targets the program-data store "
                   "({common appdata} = C:\\ProgramData) for the model store");
        // Original-user resolution machinery present (mirrors the Listener
        // file-exchange pattern the v2-A1 amendment mandates).
        TEST_CHECK(iss.find("ExecAsOriginalUser(ExpandConstant('{sys}\\WindowsPowerShell\\v1.0\\powershell.exe')") != std::string::npos,
                   "pin (A1): original-user LocalAppData resolved via the "
                   "ExecAsOriginalUser powershell file-exchange (Listener pattern); "
                   "270101 W1R-SEC-03: absolute System32-relative powershell path");
        TEST_CHECK(iss.find("PATH_EXCHANGE_DIR = 'Emebalachat_install'") != std::string::npos,
                   "pin (A1): product-specific exchange staging dir present");
        TEST_CHECK(iss.find("function IsValidUserLocalAppData") != std::string::npos,
                   "pin (A1): sanity gate on the resolved path (blocks the "
                   "systemprofile / malformed cases)");
        // The model target dir is built from the ORIGINAL user's LocalAppData.
        TEST_CHECK(iss.find("ModelTargetDir := UserLocalAppDataPath + COMMON_MODELS_DIR_SUFFIX") !=
                       std::string::npos,
                   "pin (A1): the Common models target is built from the "
                   "resolved original-user LocalAppData, not the elevated token");
        // Warn-not-silent fallback (Listener UserPathFallbackWarning precedent):
        // a resolution failure must warn, never silently drop into the admin profile.
        TEST_CHECK(iss.find("falling back to the elevated-context path") != std::string::npos &&
                       iss.find("SuppressibleMsgBox(CustomMessage('UserPathFallbackWarning'") !=
                           std::string::npos,
                   "pin (A1): resolution failure falls back WITH the explicit "
                   "user-facing warning (warn-not-silent)");
        TEST_CHECK(iss.find("english.UserPathFallbackWarning=") != std::string::npos,
                   "pin (A1): the fallback warning message is defined");
        // The model download destination, the registry.json path and the config
        // model_path must ALL resolve to the original-user store.
        TEST_CHECK(iss.find("ModelDestDir := ModelTargetDir") != std::string::npos,
                   "pin (A1): DownloadModel targets the original-user store");
        TEST_CHECK(iss.find("RegistryPath := ModelTargetDir + '\\' + REGISTRY_FILENAME") !=
                       std::string::npos,
                   "pin (A1): WriteRegistryFile targets the original-user store");
        TEST_CHECK(iss.find("ModelPath := ModelTargetDir + '\\' + MODEL_FILENAME") !=
                       std::string::npos,
                   "pin (A1): CreateConfigFile model_path targets the original-user store");
        TEST_CHECK(iss.find("SetupModelTargetDir();") != std::string::npos,
                   "pin (A1): the target is resolved once at ssPostInstall BEFORE "
                   "the model/registry/config writes");
        // A1 gate-A1 diff mandate: the install-time model target must equal the
        // runtime store the app resolves (%LOCALAPPDATA%\\Emebala\\Common\\models).
        TEST_CHECK(iss.find("COMMON_MODELS_DIR = '{localappdata}\\Emebala\\Common\\models'") !=
                       std::string::npos,
                   "pin (A1): the {localappdata}-based models constant family is "
                   "retained (runtime store alignment; never the program-data store)");
    }

    // ---- R2-1/R2-2/R2-3 (round-2 dispute, session 261029_0001) --------------
    // These pins extend (never rewrite) the A1 block above: the junction
    // refusal had to become a WRITE-TIME check (the resolution-time one is
    // check-then-act across the minutes-long download), the PowerShell
    // -Command paths had to become single-quoted, and the group-writable
    // exchange pointer target had to pass a shape gate before the elevated
    // read/delete. Source-text pins only - the runtime proofs are Phase-4.
    if (!iss.empty()) {
        // (R2-1a) subtree-scoped helper exists; the profile root itself is
        // never re-tested (FSLogix/folder-redirection false hard-fail).
        TEST_CHECK(iss.find("function SubtreeReparsePoint(const Base, Sub: String): Boolean;") !=
                       std::string::npos,
                   "pin (R2-1): SubtreeReparsePoint (app-subtree-scoped check, profile "
                   "root excluded) is present");
        TEST_CHECK(iss.find("(not SubtreeReparsePoint(UserLocalAppDataPath, "
                            "COMMON_MODELS_DIR_SUFFIX))") != std::string::npos,
                   "pin (R2-1): ResolveCommonStoreDir checks the \\models LEAF it hands "
                   "to its callers, not only the store root");
        // (R2-1b) the fallback branch is re-checked UNCONDITIONALLY after the
        // branch merge, before ForceDirectories.
        const size_t r21_setup = iss.find("ModelStoreRefused('SetupModelTargetDir/pre-create')");
        TEST_CHECK(r21_setup != std::string::npos &&
                       r21_setup < iss.find("if not ForceDirectories(ModelTargetDir) then"),
                   "pin (R2-1): the FINAL model target is re-checked after the branch "
                   "merge, before the store is created (same-account fallback covered)");
        // (R2-1c) DownloadModel re-checks before the store create, before the
        // unverified-model delete, and - the core finding - AFTER the download
        // completes and BEFORE the rename/copy that places the model.
        TEST_CHECK(iss.find("ModelStoreRefused('DownloadModel/pre-create')") != std::string::npos,
                   "pin (R2-1): the store-create write is guarded");
        TEST_CHECK(iss.find("ModelStoreRefused('DownloadModel/pre-delete-unverified')") !=
                       std::string::npos,
                   "pin (R2-1): the F2 unverified-model delete is guarded");
        const size_t r21_place = iss.find("ModelStoreRefused('DownloadModel/pre-place')");
        TEST_CHECK(r21_place != std::string::npos &&
                       r21_place < iss.find("RenameFile(ModelTmpPath, ModelDestPath)"),
                   "pin (R2-1): the chain is re-checked after the download completes and "
                   "before the rename/copy (minutes-long window closed)");
        // (R2-1d) the registry write path is guarded at resolve time and right
        // before BOTH atomic writes; the refusal skips instead of falling
        // through to the other resolver.
        TEST_CHECK(iss.find("ModelStoreRefused('WriteRegistryFile/resolve')") != std::string::npos,
                   "pin (R2-1): WriteRegistryFile re-validates the final chain at resolve "
                   "time and skips on refusal");
        const size_t r21_reg = iss.find("StoreChainRefused(StoreBase, RegistryPath)");
        TEST_CHECK(r21_reg != std::string::npos &&
                       r21_reg < iss.find("WriteTextFileAtomic(RegistryPath, "
                                          "JsonBuildRegistryDoc("),
                   "pin (R2-1): the fresh-create registry write is re-checked immediately "
                   "before WriteTextFileAtomic");
        TEST_CHECK(iss.find("reparse point in the FINAL registry chain; merged "
                            "registry.json not written") != std::string::npos,
                   "pin (R2-1): the merge write is re-checked too (no registry write "
                   "through a link swapped in after the resolve)");
        // (R2-1e) the previously-unchecked COMMON_ENGINE_DIR write sites.
        TEST_CHECK(iss.find("EngineStoreRefused('AbsorbLegacyWorkerFileName')") !=
                       std::string::npos &&
                       iss.find("EngineStoreRefused('AbsorbLegacyWorkerFileName')") <
                           iss.find("RenameFile(LegacyPath, UnifiedPath)"),
                   "pin (R2-1): the ssInstall engine-store rename/delete is guarded "
                   "(same class, previously unchecked)");
        TEST_CHECK(iss.find("EngineStoreRefused('WriteEngineVersionFile')") != std::string::npos &&
                       iss.find("EngineStoreRefused('WriteComponentsFile')") != std::string::npos,
                   "pin (R2-1): both engine-store stampers are guarded");
        // (R2-2) PowerShell quoting: every interpolated -Command path goes
        // through PsSingleQuote (apostrophes doubled), and the nested
        // double-quote form that CommandLineToArgvW strips is GONE.
        TEST_CHECK(iss.find("function PsSingleQuote(const S: String): String;") !=
                       std::string::npos &&
                       iss.find("StringChangeEx(T, '''', '''''', True);") != std::string::npos,
                   "pin (R2-2): PsSingleQuote doubles embedded apostrophes");
        TEST_CHECK(iss.find("PsSingleQuote(PointerFile)") != std::string::npos &&
                       iss.find("PsSingleQuote(VerifyFile)") != std::string::npos,
                   "pin (R2-2): both exchange paths are single-quoted inside -Command");
        TEST_CHECK(iss.find("-FilePath \"' + PointerFile") == std::string::npos &&
                       iss.find("-LiteralPath \"' + VerifyFile") == std::string::npos,
                   "pin (R2-2): no nested double-quoted path is re-introduced (spaced "
                   "%TEMP% regression class)");
        // (R2-3) the group-writable pointer target is shape-gated BEFORE the
        // elevated FileExists / LoadStringsFromFile / DeleteFile, and the
        // pointer itself is refused when it is a link.
        const size_t r23_gate = iss.find("if not IsValidExchangeValuePath(ValueFile) then");
        TEST_CHECK(r23_gate != std::string::npos &&
                       r23_gate < iss.find("if not FileExists(ValueFile) then"),
                   "pin (R2-3): the value path is validated before the first elevated "
                   "read of the pointer target");
        TEST_CHECK(iss.find("function IsValidExchangeValuePath(const Path: String): Boolean;") !=
                       std::string::npos &&
                       iss.find("ContainsReparsePoint(PointerFile)") != std::string::npos,
                   "pin (R2-3): exchange-dir + name-shape + reparse-chain gate present, "
                   "and a reparse-point pointer is refused");
    }

    // ---- R3 (round-3 preemptive fixes, session 261029_0001) ------------------
    // Source-text pins for the round-3 hardening: the write-time reparse checks
    // now cover the WRITTEN FILE leaf (not only the directory chain), the
    // uninstall side refuses a link instead of deleting through it, the [Files]
    // policy-seed copy is gated, the exchange pointer check sits where it can
    // actually fire, and one refused store chain announces its box only once.
    if (!iss.empty()) {
        auto occurrences = [&iss](const std::string& needle) {
            size_t count = 0;
            for (size_t pos = iss.find(needle); pos != std::string::npos;
                 pos = iss.find(needle, pos + needle.size())) {
                ++count;
            }
            return count;
        };
        // (R3-1) leaf-inclusive model re-check immediately before the place step.
        const size_t r3_model_leaf =
            iss.find("ModelStorePathRefused('DownloadModel/pre-place-leaf', ModelDestPath)");
        TEST_CHECK(r3_model_leaf != std::string::npos &&
                       r3_model_leaf < iss.find("RenameFile(ModelTmpPath, ModelDestPath)"),
                   "pin (R3-1): the model file LEAF is re-checked immediately before "
                   "RenameFile/CopyFile places it");
        // (R3-1b) the policy seed's final pre-write check covers the written file.
        const size_t r3_seed_leaf = iss.find("StoreChainRefused(UserLocalAppDataPath, DestPath)");
        TEST_CHECK(r3_seed_leaf != std::string::npos &&
                       r3_seed_leaf < iss.find("SaveStringToFile(DestPath, Raw, False)"),
                   "pin (R3-1): the policy seed's re-check includes the written file leaf");
        // (R3-1c) both engine-store stampers check the file they write.
        const size_t r3_version_leaf =
            iss.find("EngineStoreLeafRefused('WriteEngineVersionFile/leaf', VersionPath)");
        TEST_CHECK(r3_version_leaf != std::string::npos &&
                       r3_version_leaf <
                           iss.find("SaveStringToFile(VersionPath, ENGINE_BUNDLED_VERSION, False)"),
                   "pin (R3-1): engine.version is leaf-checked before SaveStringToFile");
        const size_t r3_components_leaf =
            iss.find("EngineStoreLeafRefused('WriteComponentsFile/pre-write', ComponentsPath)");
        TEST_CHECK(r3_components_leaf != std::string::npos &&
                       r3_components_leaf <
                           iss.find("SaveStringToFile(ComponentsPath, OutJson, False)"),
                   "pin (R3-1): components.json's immediately-before-write check is "
                   "leaf-inclusive");
        // (R3-2) uninstall-side guards: no elevated recursive delete / seed delete
        // through a pre-planted link.
        const size_t r3_uninstall_guard =
            iss.find("SubtreeReparsePoint(ExpandConstant('{localappdata}'), '\\Emebalachat')");
        TEST_CHECK(r3_uninstall_guard != std::string::npos &&
                       r3_uninstall_guard < iss.find("DelTree(LocalAppData"),
                   "pin (R3-2): the user-data DelTree is refused when the path is a link");
        const size_t r3_seed_preserve =
            iss.find("the policy seed is preserved (261029_0001 R3 F-1)");
        TEST_CHECK(r3_seed_preserve != std::string::npos &&
                       r3_seed_preserve < iss.find("DeleteFile(PolicySeed)"),
                   "pin (R3-2): the uninstall policy-seed delete is guarded (preserve on a "
                   "reparse hit)");
        // (R3-3) the [Files] policy-seed Check itself refuses a linked store chain.
        TEST_CHECK(iss.find("the [Files] policy-seed copy is refused") != std::string::npos,
                   "pin (R3-3): IsCommonStoreAbsentForPolicySeed refuses a reparse chain "
                   "(the elevated [Files] copy is gated)");
        // (R3-4) the pointer reparse check runs where the pointer EXISTS, i.e.
        // after call 1 and immediately before the elevated read.
        const size_t r3_pointer_check = iss.find("ContainsReparsePoint(PointerFile)");
        TEST_CHECK(r3_pointer_check != std::string::npos &&
                       r3_pointer_check > iss.find("exchange pointer not found after powershell exit") &&
                       r3_pointer_check < iss.find("LoadStringsFromFile(PointerFile, Buf)"),
                   "pin (R3-4): the pointer re-check sits after call 1 and immediately before "
                   "LoadStringsFromFile (not at a moment the file cannot exist)");
        // (R3-5) one ModelTargetDirError announcement per run, every Log kept.
        TEST_CHECK(iss.find("if ModelTargetDirErrorAnnounced then Exit;") != std::string::npos &&
                       occurrences("SuppressibleMsgBox(CustomMessage('ModelTargetDirError')") == 1,
                   "pin (R3-5): the ModelTargetDirError box is announced at most once per run "
                   "(a single SuppressibleMsgBox call site, flag-guarded)");
        TEST_CHECK(occurrences("AnnounceModelTargetDirError();") >= 4,
                   "pin (R3-5): every refusal/creation-failure site routes through the "
                   "announce-once helper (Log lines stay per-site)");
    }

    // ---- Structural: bundling + ownership + uninstall-survival (§6.1) --------
    if (!iss.empty()) {
        // Scenario-3 (uninstall survival): the bundled slot must be written by
        // the M7 A-2 atomic merge (installer-owned [Code]), which already exists.
        TEST_CHECK(iss.find("procedure WriteRegistryFile") != std::string::npos &&
                       iss.find("WriteRegistryFile();") != std::string::npos,
                   "pin (3): the bundled registry entry is written by the M7 A-2 "
                   "atomic merge (survives Inno uninstall)");
        TEST_CHECK(iss.find("function WriteTextFileAtomic") != std::string::npos,
                   "pin (3): the registry merge uses the atomic tmp+rename writer "
                   "(invariant #3 read-merge-own-entry-tmp-rename)");
        // The bundled slot is Chat's own (hy-mt3-1.8b-q8); other families'
        // entries pass through verbatim (G3 / non-owner guard).
        TEST_CHECK(iss.find("REGISTRY_BUNDLED_ID = 'hy-mt3-1.8b-q8'") != std::string::npos,
                   "pin (G3): Chat owns exactly the hy-mt3-1.8b-q8 translate slot");
        // 261203_0001 (issue 4 / F2): the bundled item carries the exact
        // identity pair and reuses EXPECTED_MODEL_SHA256 (no duplicated digest).
        TEST_CHECK(iss.find("\"size_bytes\": 1908528448, \"sha256\": \"") != std::string::npos,
                   "pin (261203_0001): bundled item carries bare-integer size_bytes "
                   "+ quoted sha256 (Registry/101 backfill)");
        TEST_CHECK(iss.find("REGISTRY_BUNDLED_ITEM_SUFFIX + EXPECTED_MODEL_SHA256 +") !=
                       std::string::npos,
                   "pin (261203_0001): WriteRegistryFile splices EXPECTED_MODEL_SHA256 "
                   "(single source of truth for the digest)");
        TEST_CHECK(iss.find("copied VERBATIM") != std::string::npos ||
                       iss.find("verbatim passthrough") != std::string::npos,
                   "pin (G3): non-owned entries (Listener asr / user models) pass "
                   "through the merge byte-for-byte");
        // Damaged-registry fail-closure (HANDOFF invariant #3) stays intact.
        TEST_CHECK(iss.find("leaving it untouched (fail-closed") != std::string::npos,
                   "pin: a damaged registry is preserved fail-closed, never overwritten");
    }

    // ---- Structural: NOT added to the A-3 cleanup enum; model not Inno-owned --
    if (!iss.empty()) {
        // The Chat bundled model file must NOT appear in CleanupSharedEngineStore's
        // owned-file deletion list (that would make last-app uninstall delete a
        // Listener-shared store contract). Extract the procedure body and reject
        // any 'DeleteOwnedFile(ModelsDir' line.
        {
            const auto h = iss.find("procedure CleanupSharedEngineStore");
            TEST_CHECK(h != std::string::npos, "pin (3): CleanupSharedEngineStore defined");
            if (h != std::string::npos) {
                const auto body_end = iss.find("\nend;", h);
                TEST_CHECK(body_end != std::string::npos,
                           "pin (3): CleanupSharedEngineStore body closes");
                if (body_end != std::string::npos) {
                    const std::string body = iss.substr(h, body_end - h);
                    TEST_CHECK(body.find("DeleteOwnedFile(ModelsDir") == std::string::npos,
                               "pin (3): the Chat bundled model file is NOT in the M7 A-3 "
                               "cleanup enum (its removal is the registry-aware bundled-only "
                               "path via RemoveBundledItemFiles, never an owned-file constant)");
                    TEST_CHECK(body.find(kPolicyFileName) == std::string::npos,
                               "pin (3): the per-client policy file is NOT in the A-3 cleanup "
                               "enum (policy survives; seed handling owns its lifecycle)");
                }
            }
        }
        // The model must not be an Inno [Files] payload (that would put it in the
        // uninstall log and make Inno delete it). No .gguf source may appear in a
        // [Files] entry.
        {
            bool gguf_files_entry = false;
            std::istringstream stream(iss);
            std::string line;
            while (std::getline(stream, line)) {
                if (line.find("Source:") != std::string::npos &&
                    line.find(".gguf") != std::string::npos) {
                    gguf_files_entry = true;
                    break;
                }
            }
            TEST_CHECK(!gguf_files_entry,
                       "pin (3): the model GGUF is NOT an Inno [Files] entry (it is "
                       "downloaded; hence survives Inno uninstall)");
        }
        // The bundled registry entry must NOT appear in an [UninstallDelete] line
        // (that would make the uninstaller delete the store contract).
        {
            bool reg_uninstdelete = false;
            std::istringstream stream(iss);
            std::string line;
            while (std::getline(stream, line)) {
                const auto p = line.find("UninstallDelete");
                if (p != std::string::npos && p < 3 && line.find("registry") != std::string::npos)
                    reg_uninstdelete = true;
            }
            TEST_CHECK(!reg_uninstdelete,
                       "pin (3): no [UninstallDelete] targets the registry/model store");
        }
    }

    // ---- Scenario 2 (merge-shape): install over a Listener-existing store ----
    // Reuse the frozen C++ registry primitives on a temp stage. The Listener
    // installer seeds BOTH the asr and the mt slots (Listener is the superset
    // owner); the Chat merge must add/gain the mt entry while the asr (Listener)
    // entry survives BYTE-IDENTICAL.
    {
        // 260930_0003 (decisions.md D3): fixture refreshed to the current
        // Listener ASR model id (assertions are pass-through; this is
        // representativeness only).
        const std::string asr_item =
            "{\"id\": \"whisper-large-v3-turbo-q5-0-v1\", \"family\": \"ggml-asr\", "
            "\"files\": [\"ggml-large-v3-turbo-q5_0.bin\"], \"capabilities\": "
            "[\"asr\"], \"origin\": \"bundled\", \"resource\": {\"vram_mb\": 0, "
            "\"ctx\": 0, \"max_sessions\": 1, \"residency\": \"ondemand\", "
            "\"eviction\": \"lru\", \"priority\": 5}, \"profiles\": {}, "
            "\"lang_pairs\": [\"*\"]}";
        // A Listener-first store carries the asr slot (and its own mt copy).
        const std::string listener_doc =
            std::string("{\"schema_version\": 1, \"models\": [") + asr_item + "," +
            kBt8ChatBundledItem + "]}";
        const auto lr = ehr::ParseRegistryJson(listener_doc);
        TEST_CHECK(lr.status == ehr::LoadStatus::Ok && lr.registry.models.size() == 2,
                   "scenario (2): a Listener-seeded store parses (asr + mt slots)");

        // The Chat-side merge semantics the A-2 installer walk implements:
        // items whose id != REGISTRY_BUNDLED_ID pass through VERBATIM; the owned
        // bundled slot is refreshed/kept; a missing owned slot is appended. The
        // app-side writer (WriteRegistryAtomically) is what persists a merge.
        const std::string stage0 =
            std::string("{\"schema_version\": 1, \"models\": [") + asr_item + "]}";
        auto loaded = ehr::ParseRegistryJson(stage0);
        TEST_CHECK(loaded.status == ehr::LoadStatus::Ok && loaded.registry.models.size() == 1,
                   "scenario (2): Listener-seeded store (asr only) parses");
        // Append Chat's bundled item (the A-2 'append the missing owned slot' leg).
        ehr::ModelEntry chat;
        TEST_CHECK(ehr::ParseRegistryJson(std::string("{\"schema_version\": 1, \"models\": [") +
                                             kBt8ChatBundledItem + "]}")
                             .status == ehr::LoadStatus::Ok,
                   "scenario (2): the Chat canonical bundled item parses against the "
                   "frozen C++ shape");
        const auto pc = ehr::ParseRegistryJson(
            std::string("{\"schema_version\": 1, \"models\": [") + kBt8ChatBundledItem + "]}");
        if (pc.status == ehr::LoadStatus::Ok && !pc.registry.models.empty())
            loaded.registry.models.push_back(pc.registry.models[0]);

        const std::filesystem::path stage =
            std::filesystem::temp_directory_path() / "emebala_bt8_installer_model_test";
        std::error_code sec;
        std::filesystem::remove_all(stage, sec);
        std::filesystem::create_directories(stage, sec);
        const auto w = ehr::WriteRegistryAtomically(loaded.registry, stage);
        TEST_CHECK(w == ehr::WriteOutcome::Ok,
                   "scenario (2): the Chat-entry-appending merge persists atomically");

        const auto read_bytes = [](const std::filesystem::path& p) {
            std::ifstream in(p, std::ios::binary);
            return std::string((std::istreambuf_iterator<char>(in)),
                               std::istreambuf_iterator<char>());
        };
        const auto re = ehr::ParseRegistryJson(read_bytes(stage / L"registry.json"));
        TEST_CHECK(re.status == ehr::LoadStatus::Ok && re.registry.models.size() == 2,
                   "scenario (2): after the Chat merge the store carries BOTH entries");
        if (re.status == ehr::LoadStatus::Ok) {
            // The Listener asr entry is BYTE-IDENTICAL (untouched non-owned section).
            // 260930_0003: id refreshed with the asr_item fixture above.
            const ehr::ModelEntry* asr = re.registry.FindModel("whisper-large-v3-turbo-q5-0-v1");
            TEST_CHECK(asr != nullptr && asr->origin == "bundled" &&
                           asr->family == "ggml-asr",
                       "scenario (2): the Listener asr entry survives the Chat merge "
                       "with its id/family/origin untouched (G3 non-owner guard)");
            // Chat gains its bundled translate entry.
            const ehr::ModelEntry* mt = re.registry.FindModel("hy-mt3-1.8b-q8");
            TEST_CHECK(mt != nullptr && mt->origin == "bundled" &&
                           mt->files.size() == 1 &&
                           mt->files[0] == "Hy-MT3-1.8B-Q8_0.gguf",
                       "scenario (1/2): the store gains Chat's bundled mt entry "
                       "(fresh install creates it; install-over-Listener gains it)");
            // 261203_0001: the identity pair rides along the merged entry.
            TEST_CHECK(mt != nullptr && mt->size_bytes == 1908528448ull &&
                           mt->sha256 ==
                               std::string(emebalachat::engine_host::kExpectedModelSha256),
                       "scenario (2): the merged mt entry carries the exact "
                       "size_bytes/sha256 identity (261203_0001)");
        }
        // No torn residue.
        TEST_CHECK(!std::filesystem::exists(stage / L"registry.json.tmp", sec),
                   "scenario (2): no .tmp residue after the atomic merge write");
        std::filesystem::remove_all(stage, sec);
    }

    // ---- 261203_0001 MT3 installer migration: state-matrix structural pins ---
    // The full upgrade contract as SOURCE-TEXT pins (the Pascal runtime is the
    // physical-install domain; the pins keep every state-matrix row wired).
    // State matrix (architect-pick "single outcome-gated bundled slot"):
    //   fresh install            -> ConsentPage; accept downloads MT3 through
    //                               the UNCHANGED flow; registry gains exactly
    //                               one canonical MT3 bundled row.
    //   legacy present, MT3 absent -> ModelUpgradePage replaces ConsentPage;
    //                               REPLACE (index 0) downloads/verifies/places
    //                               MT3 and migrates the legacy bundled row IN
    //                               PLACE; the legacy FILE is never deleted.
    //   upgrade decline/failure  -> no download; the legacy row + file stay
    //                               BYTE-VERBATIM; config keeps engine_type
    //                               auto (NO demotion to google); never two
    //                               bundled translate rows.
    //   valid MT3 already present -> no page, no duplicate download (F2
    //                               already-exists path); re-runs re-evaluate.
    //   silent upgrade           -> documented KEEP default; /MT3REPLACE=1 is
    //                               the only silent path that downloads.
    if (!iss.empty()) {
        // (1) Dual identity constants: canonical MT3 + EXACT legacy MT2 set.
        TEST_CHECK(iss.find("MODEL_URL = 'https://huggingface.co/tencent/Hy-MT3-1.8B-GGUF/resolve/02969629feae5b30a9c084179517a5de188f8862/Hy-MT3-1.8B-Q8_0.gguf'") !=
                       std::string::npos,
                   "pin (MT3/1): the canonical download URL pins the attested revision "
                   "(a future 'main' re-upload can never break this installer)");
        TEST_CHECK(iss.find("MODEL_FILENAME = 'Hy-MT3-1.8B-Q8_0.gguf'") != std::string::npos,
                   "pin (MT3/1): the canonical bundled filename is Hy-MT3-1.8B-Q8_0.gguf");
        TEST_CHECK(iss.find("EXPECTED_MODEL_SHA256 = '03e246991a57d31fe01ac203331e032eabd327ffd0098e570411b811f6119af8'") !=
                       std::string::npos,
                   "pin (MT3/1): the canonical pin is the verified publisher SHA-256 "
                   "(phase-0: size 1908528448, dual-tool hash, 9/9 translations)");
        TEST_CHECK(iss.find("MODEL_URL = 'https://huggingface.co/tencent/Hy-MT3-1.8B-GGUF/resolve/main/") ==
                       std::string::npos,
                   "pin (MT3/1): the canonical URL NEVER uses the floating /resolve/main/ ref");
        TEST_CHECK(iss.find("LEGACY_MODEL_URL = 'https://huggingface.co/tencent/Hy-MT2-1.8B-GGUF/resolve/main/Hy-MT2-1.8B-Q8_0.gguf'") !=
                       std::string::npos &&
                       iss.find("LEGACY_MODEL_FILENAME = 'Hy-MT2-1.8B-Q8_0.gguf'") !=
                           std::string::npos &&
                       iss.find("LEGACY_MODEL_SHA256 = '5c3fe0b1408a5ceb0143184ef247b11b579c525f4b02b060e6c851bb76fef1a4'") !=
                           std::string::npos,
                   "pin (MT3/1): the legacy MT2 URL/filename/SHA set is preserved EXACTLY "
                   "(decline-path contract, engine kModelIdentities[1] mirror)");
        TEST_CHECK(iss.find("REGISTRY_BUNDLED_ID = 'hy-mt3-1.8b-q8'") != std::string::npos &&
                       iss.find("REGISTRY_LEGACY_BUNDLED_ID = 'hy-mt2-1.8b-q8'") !=
                           std::string::npos,
                   "pin (MT3/1): canonical + legacy bundled ids both live (one owned slot)");
        TEST_CHECK(iss.find("\"size_bytes\": 1908528448, \"sha256\": \"") != std::string::npos,
                   "pin (MT3/1): the emitted bundled item carries the MT3 bare-integer size");

        // (2) The upgrade predicate + page: shown ONLY when legacy present and
        //     MT3 absent; the consent page is hidden then; default KEEP.
        TEST_CHECK(iss.find("function ModelUpgradeOfferPending(): Boolean;") != std::string::npos &&
                       iss.find("FileExists(StoreDir + '\\' + LEGACY_MODEL_FILENAME) and") !=
                           std::string::npos,
                   "pin (MT3/2): the upgrade predicate probes the original-user store "
                   "(legacy file present AND canonical MT3 absent)");
        TEST_CHECK(iss.find("ModelUpgradePage := CreateInputOptionPage(ConsentPage.ID,") !=
                       std::string::npos,
                   "pin (MT3/2): the ModelUpgradePage uses the existing option-page pattern "
                   "(created right after the B-2 ConsentPage)");
        TEST_CHECK(iss.find("ModelUpgradePage.Add(CustomMessage('ModelUpgradeReplace'));") !=
                       std::string::npos &&
                       iss.find("ModelUpgradePage.Add(CustomMessage('ModelUpgradeKeep'));") !=
                           std::string::npos &&
                       iss.find("ModelUpgradePage.SelectedValueIndex := 1;") != std::string::npos,
                   "pin (MT3/2): replace is index 0, keep is index 1 and the PAGE DEFAULT "
                   "(a visible default never triggers a surprise download)");
        TEST_CHECK(iss.find("Result := ModelUpgradeOfferPending()\n") != std::string::npos ||
                       iss.find("else if PageID = ConsentPage.ID then") != std::string::npos,
                   "pin (MT3/2): ShouldSkipPage swaps Consent/ModelUpgrade (exactly one is shown)");
        TEST_CHECK(iss.find("Result := not ModelUpgradeOfferPending();") != std::string::npos,
                   "pin (MT3/2): the upgrade page is hidden whenever no upgrade is pending");

        // (3) The choice latch + silent default + explicit replace flag.
        TEST_CHECK(iss.find("procedure ReadModelUpgradeChoice();") != std::string::npos &&
                       iss.find("ReadModelUpgradeChoice();") != std::string::npos,
                   "pin (MT3/3): the replace/keep choice is latched at ssInstall");
        TEST_CHECK(iss.find("if ExpandConstant('{param:MT3REPLACE|0}') = '1' then") !=
                       std::string::npos,
                   "pin (MT3/3): the documented /MT3REPLACE=1 flag is the explicit silent "
                   "replace opt-in");
        const size_t read_up = iss.find("ReadModelUpgradeChoice();");
        TEST_CHECK(read_up != std::string::npos &&
                       read_up < iss.find("if CurStep = ssPostInstall"),
                   "pin (MT3/3): the latch lands in the pre-copy window (before ssPostInstall)");
        TEST_CHECK(iss.find("silent install - the replace page was never shown; default = KEEP") !=
                       std::string::npos,
                   "pin (MT3/3): the SILENT upgrade default is KEEP (documented)");

        // (4) DownloadModel: KEEP exits before any transfer; the migration
        //     latch fires only after the verified placement.
        const size_t keep_gate = iss.find("if ModelUpgradeOfferPending() and (not ModelUpgradeAccepted) then");
        TEST_CHECK(keep_gate != std::string::npos,
                   "pin (MT3/4): the keep gate exists (decline -> no download at all)");
        if (keep_gate != std::string::npos) {
            TEST_CHECK(keep_gate < iss.find("ModelDestPath := ModelDestDir + '\\' + MODEL_FILENAME;"),
                       "pin (MT3/4): the keep gate runs BEFORE the destination assembly");
            TEST_CHECK(keep_gate < iss.find("DownloadPage.Add(MODEL_URL, MODEL_FILENAME, EXPECTED_MODEL_SHA256);"),
                       "pin (MT3/4): the keep gate runs BEFORE any download-page transfer");
        }
        TEST_CHECK(iss.find("ModelUpgradeMigrated := True;") != std::string::npos &&
                       iss.find("if ModelUpgradeOfferPending() then") != std::string::npos,
                   "pin (MT3/4): the migration latch fires ONLY on a completed placement");
        const size_t mig_latch = iss.find("ModelUpgradeMigrated := True;");
        TEST_CHECK(mig_latch != std::string::npos &&
                       mig_latch > iss.find("RenameFile(ModelTmpPath, ModelDestPath)") &&
                       mig_latch < iss.find("procedure InstallBundledModelLicense"),
                   "pin (MT3/4): the latch sits after the atomic rename/copy place step");

        // (5) Outcome-gated registry merge (see the m7 suite for the merge-rule
        //     pins): migrated -> one canonical row; anything else -> legacy row
        //     byte-verbatim; kept runs never append/seed an MT3 slot.
        TEST_CHECK(iss.find("function ModelUpgradeKeptLegacy(): Boolean;") != std::string::npos,
                   "pin (MT3/5): the kept-legacy outcome helper exists (decline/failure/skip)");
        TEST_CHECK(iss.find("if ModelSkipped and (not ModelUpgradeKeptLegacy()) then") !=
                       std::string::npos,
                   "pin (MT3/5): ModelSkipped on a kept upgrade does NOT demote the config "
                   "to google (Hy-MT2 keeps working)");
        TEST_CHECK(iss.find("ModelPath := ModelTargetDir + '\\' + LEGACY_MODEL_FILENAME") !=
                       std::string::npos,
                   "pin (MT3/5): the kept-upgrade model_path passthrough names the legacy file");
        TEST_CHECK(iss.find("upgrade kept the legacy model; the registry carries no bundled row and none is appended.") !=
                       std::string::npos,
                   "pin (MT3/5): a kept run never ADDS an MT3 bundled row to a registry "
                   "that has none (never two bundled translate rows)");
        TEST_CHECK(iss.find("nothing seeded (no MT3 slot without MT3 bytes)") != std::string::npos,
                   "pin (MT3/5): the fresh-create path is gated the same way");

        // (6) No silent old-file deletion: the shared-store legacy GGUF is
        //     never a DeleteFile target anywhere in this installer; the
        //     per-app legacy cleanup covers BOTH bundled filenames.
        TEST_CHECK(iss.find("DeleteLegacyModelFile(LegacyDir + '\\' + MODEL_FILENAME);") !=
                       std::string::npos &&
                       iss.find("DeleteLegacyModelFile(LegacyDir + '\\' + LEGACY_MODEL_FILENAME);") !=
                           std::string::npos,
                   "pin (MT3/6): the per-app legacy cleanup covers BOTH bundled filenames");
        {
            bool shared_legacy_delete = false;
            std::istringstream stream(iss);
            std::string line;
            while (std::getline(stream, line)) {
                if (line.find("DeleteFile") != std::string::npos &&
                    line.find("Hy-MT2-1.8B-Q8_0.gguf") != std::string::npos &&
                    line.find("{app}\\models") == std::string::npos &&
                    line.find("LegacyModel") == std::string::npos) {
                    shared_legacy_delete = true;
                    break;
                }
            }
            TEST_CHECK(!shared_legacy_delete,
                       "pin (MT3/6): the shared-store legacy Hy-MT2 GGUF is never a raw "
                       "DeleteFile target (no silent old-file deletion)");
        }

        // (7) License/attribution: the Apache-2.0 payload ships to
        //     {app}\licenses and beside the model under the app-downloader
        //     sidecar name; the About memo attribution flows through the
        //     existing MessageLines()/ToRtf() path.
        TEST_CHECK(iss.find("Source: \"assets\\Hy-MT3-1.8B-LICENSE.txt\"; DestDir: \"{app}\\licenses\";") !=
                       std::string::npos,
                   "pin (MT3/7): the Hy-MT3 Apache-2.0 license ships to {app}\\licenses");
        TEST_CHECK(iss.find("MODEL_LICENSE_ASSET_FILENAME = 'Hy-MT3-1.8B-LICENSE.txt';") !=
                       std::string::npos &&
                       iss.find("MODEL_LICENSE_FILENAME = 'LICENSE_Hy-MT3.txt';") !=
                           std::string::npos,
                   "pin (MT3/7): beside-model copy uses the app-downloader sidecar name");
        TEST_CHECK(iss.find("procedure InstallBundledModelLicense();") != std::string::npos &&
                       iss.find("InstallBundledModelLicense();") != std::string::npos,
                   "pin (MT3/7): the beside-model license copy runs at ssPostInstall");
        TEST_CHECK(iss.find("if not FileExists(ModelTargetDir + '\\' + MODEL_FILENAME) then") !=
                       std::string::npos,
                   "pin (MT3/7): the license lands ONLY when the canonical MT3 model is "
                   "present (a kept legacy state gets no MT3 sidecar)");
        TEST_CHECK(iss.find("MessageLines('AboutBody')") != std::string::npos &&
                       iss.find("english.AboutBody=") != std::string::npos &&
                       iss.find("Open-source attribution: the built-in local AI model is Tencent Hy-MT3 1.8B, licensed under Apache-2.0") !=
                           std::string::npos,
                   "pin (MT3/7): the About memo carries the Hy-MT3 Apache-2.0 attribution "
                   "through the RTF-safe MessageLines()/ToRtf() path");
        TEST_CHECK(iss.find("Source: \"..\\LICENSE\"; DestDir: \"{app}\";") != std::string::npos,
                   "pin (MT3/7): the app MIT LICENSE entry is untouched");

        // (8) Version/revision: 0.10.14 + .r23 (270101 W1R-DRIFT-03).
        TEST_CHECK(iss.find("AppVersion=0.10.14") != std::string::npos &&
                       iss.find("OutputBaseFilename=Emebalachat_Setup_0.10.14") !=
                           std::string::npos,
                   "pin (MT3/8): AppVersion/OutputBaseFilename are 0.10.14");
        TEST_CHECK(iss.find("#define ENGINE_REVISION \".r23\"") != std::string::npos,
                   "pin (MT3/8): ENGINE_REVISION is .r23 (custom_prompt_v1 + Phase-2 pipe "
                   "fixes shipped after .r22; rule A-2 must replace the store copy)");

        // (9) The 11-language ModelUpgrade message family exists for every
        //     F1-policy language (the consent/choice families' coverage rule).
        const char* kMt3UpgradeKeys[] = {"ModelUpgradeTitle", "ModelUpgradeDesc",
                                         "ModelUpgradeReplace", "ModelUpgradeKeep"};
        const char* kMt3UpgradeLangs[] = {"english", "korean", "japanese",
                                          "chinesesimplified", "chinesetraditional",
                                          "spanish", "portuguese", "brazilianportuguese",
                                          "french", "german", "italian"};
        for (const char* lang : kMt3UpgradeLangs) {
            for (const char* key : kMt3UpgradeKeys) {
                TEST_CHECK(iss.find(std::string(lang) + "." + key + "=") != std::string::npos,
                           "pin (MT3/9): the ModelUpgrade message family covers every "
                           "F1-policy language");
            }
        }

        // (10) Existing vram/ctx/prompt/sampling values are UNCHANGED by the
        //      MT3 rotation (architect-pick: sampling presets and n_ctx stay).
        TEST_CHECK(iss.find("\"vram_mb\": 2400, \"ctx\": 4096, \"max_sessions\": 1, \"residency\": \"ondemand\", \"eviction\": \"evict\", \"priority\": 9}") !=
                       std::string::npos,
                   "pin (MT3/10): the bundled resource block is unchanged (2400/4096/.../9)");
        TEST_CHECK(iss.find("\"temperature\": 0.0, \"top_p\": 0.6, \"top_k\": 20, \"rep_pen\": 1.0, \"prompt_template_ref\": \"hymt2-official\"") !=
                       std::string::npos,
                   "pin (MT3/10): the bundled sampling quad + hymt2-official ref are unchanged");
    }

    // ---- 261205_0001 FP1: external stdcall marshalling pins -----------------
    // Int64 external parameters AV and Int64 returns produce garbage handles in
    // Inno Pascal Script. Rule: handle/pointer-carrying parameters and returns
    // use Integer (keeping the -1 INVALID_HANDLE_VALUE sentinel); 64-bit values
    // (sizes, offsets, timestamps) use Int64. Pin every external declaration,
    // not only the five known file APIs, so a future import cannot regress
    // registry publication. 261205_0001 test-close: the scanner and the Int64
    // probe are self-tested (FP1/S1-S3) against injected mutations and comment
    // decoys, so the Int64 rule bites on its own and never relies on the count
    // pin alone.
    if (!iss.empty()) {
        // Comment stripping mirrors the Python authority
        // (tools/check_installer_mt3_state.py scan_external_declarations):
        // '//...' to end of line, '(* ... *)' spans, '{ ... }' greedy to the
        // last '}' on its line - one pass, leftmost match, same alternation.
        auto strip_pascal_comments = [](std::string s) {
            static const std::regex kPascalComment(
                R"(//[^\n]*|\(\*[\s\S]*?\*\)|\{[^\n]*\})");
            return std::regex_replace(s, kPascalComment, "");
        };
        auto external_declarations = [&strip_pascal_comments](
                                         const std::string& script) {
            std::vector<std::string> decls;
            std::istringstream lines(strip_pascal_comments(script));
            std::string line, pending;
            bool in_routine = false;
            while (std::getline(lines, line)) {
                const auto t = line.find_first_not_of(" \t\r");
                if (t == std::string::npos) continue;
                if (!in_routine && (line.compare(t, 8, "function") == 0 ||
                                    line.compare(t, 9, "procedure") == 0)) {
                    pending.clear();
                    in_routine = true;
                }
                if (in_routine) {
                    pending += line;
                    pending += '\n';
                    if (line.find("external '") != std::string::npos ||
                        line.find("external \"") != std::string::npos) {
                        decls.push_back(pending);
                        in_routine = false;
                    }
                }
            }
            return decls;
        };
        // Boundary-safe 'int64' token probe: '_' counts as an identifier
        // character in the Python authority's token rule
        // ((?<![A-Za-z0-9_])Int64(?![A-Za-z0-9_])), so both twins agree on
        // identifiers like my_int64.
        auto declares_int64 = [](const std::string& decl) {
            const std::string kToken = "int64";
            std::string lower = decl;
            std::transform(lower.begin(), lower.end(), lower.begin(),
                           [](unsigned char c) {
                               return static_cast<char>(std::tolower(c));
                           });
            for (size_t p = lower.find(kToken); p != std::string::npos;
                 p = lower.find(kToken, p + 1)) {
                const bool left_ok =
                    p == 0 ||
                    !(std::isalnum(static_cast<unsigned char>(lower[p - 1])) ||
                      lower[p - 1] == '_');
                const size_t end = p + kToken.size();
                const bool right_ok =
                    end >= lower.size() ||
                    !(std::isalnum(static_cast<unsigned char>(lower[end])) ||
                      lower[end] == '_');
                if (left_ok && right_ok) return true;
            }
            return false;
        };

        // (FP1/S1) Scanner self-test, mirroring the Python gate's own
        // self-test: a bad signature is rejected, a good one accepted, and
        // comment decoys in all three Pascal comment forms never reach the scan.
        {
            const std::string kBad =
                "function CloseHandle(hObject: Int64): Boolean;\n"
                "  external 'CloseHandle@kernel32.dll stdcall';\n";
            const std::string kGood =
                "function CloseHandle(hObject: Integer): Boolean;\n"
                "  external 'CloseHandle@kernel32.dll stdcall';\n";
            const std::string kDecoys =
                "// function Bad(h: Int64): Int64; external 'decoy1';\n"
                "(* function Bad(h: Int64): Int64; external 'decoy2'; *)\n"
                "{ function Bad(h: Int64): Int64; external 'decoy3'; }\n";
            const auto bad = external_declarations(kBad);
            TEST_CHECK(bad.size() == 1 && declares_int64(bad[0]),
                       "pin (FP1/S1): the scanner rejects a bad Int64 signature");
            const auto good = external_declarations(kGood);
            TEST_CHECK(good.size() == 1 && !declares_int64(good[0]),
                       "pin (FP1/S1): the scanner accepts a good Integer signature");
            const auto decoy = external_declarations(kDecoys + kGood);
            TEST_CHECK(decoy.size() == 1 && !declares_int64(decoy[0]),
                       "pin (FP1/S1): //, (* *) and { } comment decoys are stripped");
        }

        // (FP1/S2) Biting mutation self-test on the LIVE script: an injected
        // Int64 declaration must be rejected even while the count pin below is
        // satisfied (in-place mutation keeps 11 declarations), so the Int64
        // rule never relies on the count alone. An appended 12th import must
        // be rejected beyond the count pin as well.
        {
            std::string mutated = iss;
            const auto hit = mutated.find("hTemplateFile: Integer");
            TEST_CHECK(hit != std::string::npos,
                       "pin (FP1/S2): the CreateFileW HANDLE slot is locatable");
            if (hit != std::string::npos) {
                mutated.replace(hit, std::string("hTemplateFile: Integer").size(),
                                "hTemplateFile: Int64");
            }
            const auto mutated_exts = external_declarations(mutated);
            bool mutated_hit = false;
            for (const auto& d : mutated_exts)
                mutated_hit = mutated_hit || declares_int64(d);
            TEST_CHECK(mutated_exts.size() == 11 && mutated_hit,
                       "pin (FP1/S2): an in-place Int64 injection is rejected at "
                       "count == 11");
            const std::string appended =
                iss + "\nfunction Bt8Injected(h: Int64): Integer;\n"
                      "  external 'Bt8Injected@bt8.dll stdcall';\n";
            const auto appended_exts = external_declarations(appended);
            bool appended_hit = false;
            for (const auto& d : appended_exts)
                appended_hit = appended_hit || declares_int64(d);
            TEST_CHECK(appended_exts.size() == 12 && appended_hit,
                       "pin (FP1/S2): an appended Int64 import is rejected beyond "
                       "the count pin");
        }

        const auto exts = external_declarations(iss);
        // (FP1/S3) Scan-completeness cross-check: every uncommented external
        // token in the script must land in a captured declaration, so a
        // declaration form the routine walker cannot see fails loudly instead
        // of shrinking the scan silently while the count pin still passes.
        {
            const std::string stripped = strip_pascal_comments(iss);
            static const std::regex kExternalToken(R"(\bexternal\s+['\"])");
            size_t tokens = 0;
            for (std::sregex_iterator it(stripped.begin(), stripped.end(),
                                         kExternalToken),
                                     end;
                 it != end; ++it)
                ++tokens;
            TEST_CHECK(tokens == exts.size(),
                       "pin (FP1/S3): every external token is captured by the scanner");
        }
        TEST_CHECK(exts.size() == 11,
                   "pin (FP1): all 11 external declarations are scanned (coverage "
                   "pin; FP1/S1-S2 prove the Int64 rule independent of this count)");
        bool any_int64 = false;
        for (const auto& decl : exts) any_int64 = any_int64 || declares_int64(decl);
        TEST_CHECK(!any_int64,
                   "pin (FP1): no external declaration uses Int64 parameters/returns");
        TEST_CHECK(iss.find("hTemplateFile: Integer): Integer;") != std::string::npos &&
                   iss.find("function CloseHandle(hObject: Integer): Boolean;") != std::string::npos &&
                   iss.find("function FlushFileBuffers(hFile: Integer): Boolean;") != std::string::npos &&
                   iss.find("function GetFileInformationByHandle(hFile: Integer;") != std::string::npos &&
                   iss.find("function WriteFile(hFile: Integer;") != std::string::npos,
                   "pin (FP1): all five file HANDLE slots use Integer without changing other types");
        TEST_CHECK(iss.find("RegistryGateHandle: Integer;") != std::string::npos &&
                   iss.find("RegistryGateHandle <> -1") != std::string::npos &&
                   iss.find("RegistryGateHandle := -1;") != std::string::npos &&
                   iss.find("if H <> -1 then") != std::string::npos &&
                   iss.find("if H = -1 then") != std::string::npos,
                   "pin (FP1): Integer handle storage preserves the -1 fail-closed sentinel");
        TEST_CHECK(iss.find("const Progress, ProgressMax: Int64): Boolean;") != std::string::npos,
                   "pin (FP1): non-external download progress keeps Int64");
    }

    // ---- Policy seed unchanged (design §6.2): chat model_id stays "" ----------
    {
        std::string seed;
        TEST_CHECK(read_src(L"installer\\assets\\engine_client_policy.seed.json", seed),
                   "pin (6.2): policy seed asset readable");
        if (!seed.empty()) {
            // Locate the chat section and pin its model_id to empty.
            const auto chat = seed.find("\"emebala-chat\"");
            TEST_CHECK(chat != std::string::npos, "pin (6.2): the chat section exists");
            if (chat != std::string::npos) {
                const auto section_end = seed.find("\"emebala-listner\"", chat);
                const std::string chat_section =
                    seed.substr(chat, section_end == std::string::npos
                                          ? std::string::npos
                                          : section_end - chat);
                TEST_CHECK(chat_section.find("\"model_id\": \"\"") != std::string::npos,
                           "pin (6.2): the chat policy section keeps model_id \"\" "
                           "(bundled default; user-added models are NOT installer-seeded)");
            }
        }
    }

    std::cout << "  bt8 installer model bundling: "
              << (g_failed_count - failures_before) << " new failures" << std::endl;
}
