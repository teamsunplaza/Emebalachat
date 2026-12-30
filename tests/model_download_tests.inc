// ---------------------------------------------------------------------------
// REQ-MD (session 260930_0004, decisions.md D9): on-demand bundled-model
// download — headless pins for the pure logic (HF allowlist, cap math with
// the 4 GiB model cap, offer-plan transitions, missing-only predicate,
// registry merge shape, .sha256ok marker round-trip, the SHA-256 pin sync).
// Staged as an .inc next to this runner; registered at the end of main(),
// per the end-of-file pattern.
// ---------------------------------------------------------------------------

void TestModelDownloadLogic() {
    std::cout << "[RUN] Testing REQ-MD model download logic..." << std::endl;
    const int failures_before = g_failed_count;

    namespace md = emebalachat::modeldownloader;
    using updatelogic::CheckDownloadCapCapped;
    using updatelogic::DownloadCapStatus;

    // ---- HF host allowlist (the generalized download seam) -----------------
    TEST_CHECK(md::IsAllowedModelHost("huggingface.co"), "MD: huggingface.co allowed");
    TEST_CHECK(md::IsAllowedModelHost("cdn-lfs.huggingface.co"), "MD: *.huggingface.co allowed");
    TEST_CHECK(md::IsAllowedModelHost("cdn-lfs-us-1.huggingface.co"), "MD: regional CDN allowed");
    TEST_CHECK(md::IsAllowedModelHost("cas-bridge.xethub.hf.co"), "MD: *.hf.co allowed");
    TEST_CHECK(!md::IsAllowedModelHost("huggingface.co.evil.com"), "MD: look-alike refused");
    TEST_CHECK(!md::IsAllowedModelHost("hf.co"), "MD: bare hf.co refused (no dot-label)");
    TEST_CHECK(!md::IsAllowedModelHost("github.com"), "MD: non-HF hosts refused");
    TEST_CHECK(!md::IsAllowedModelHost("api.github.com"), "MD: GitHub API NOT in the model allowlist");
    TEST_CHECK(!md::IsAllowedModelHost(""), "MD: empty host refused");
    // And the update path's allowlist is untouched by the generalization.
    TEST_CHECK(updatelogic::IsAllowedUpdateHost("github.com") &&
                   !updatelogic::IsAllowedUpdateHost("huggingface.co"),
               "MD: the update allowlist stays GitHub-only (default options pin)");

    // ---- cap math with the model's 4 GiB absolute cap ----------------------
    const std::uint64_t kGiB = 1024ull * 1024 * 1024;
    const std::uint64_t kModelCap = 4 * kGiB;
    TEST_CHECK(CheckDownloadCapCapped(0, md::kModelExpectedBytes, md::kModelExpectedBytes,
                                      kModelCap, updatelogic::kDownloadAdvertisedSlack) ==
                   DownloadCapStatus::WithinCap,
               "MD: the 1.91 GB model fits the 4 GiB cap");
    TEST_CHECK(CheckDownloadCapCapped(0, 3 * kGiB, 0, kModelCap, 64ull * 1024 * 1024) ==
                   DownloadCapStatus::WithinCap,
               "MD: a 3 GiB Content-Length still fits the 4 GiB cap");
    TEST_CHECK(CheckDownloadCapCapped(0, 5 * kGiB, 0, kModelCap, 64ull * 1024 * 1024) ==
                   DownloadCapStatus::OverAbsoluteCap,
               "MD: 5 GiB dies at the 4 GiB cap");
    // Advertised cross-check: bound = expected*2 + 64 MiB.
    const std::uint64_t bound = md::kModelExpectedBytes * 2 + 64ull * 1024 * 1024;
    TEST_CHECK(CheckDownloadCapCapped(0, bound + 1, md::kModelExpectedBytes,
                                      kModelCap, 64ull * 1024 * 1024) ==
                   DownloadCapStatus::OverAdvertisedCap,
               "MD: a lying Content-Length beyond 2x+slack fails fast");
    // The update path's own cap is unchanged (2 GiB).
    TEST_CHECK(CheckDownloadCapCapped(0, 3 * kGiB, 0, updatelogic::kMaxDownloadBytes,
                                      updatelogic::kDownloadAdvertisedSlack) ==
                   DownloadCapStatus::OverAbsoluteCap,
               "MD: update-path cap unchanged at 2 GiB");

    // ---- missing-only predicate (models/ prefix gate) ----------------------
    TEST_CHECK(!md::MissingIsModelOnly({}), "MD: empty missing list -> no offer");
    TEST_CHECK(md::MissingIsModelOnly({"models/Hy-MT3-1.8B-Q8_0.gguf"}),
               "MD: model-only missing set qualifies");
    TEST_CHECK(md::MissingIsModelOnly({"models/Hy-MT3-1.8B-Q8_0.gguf", "models/registry.json"}),
               "MD: model + registry missing still qualifies (both fixable)");
    TEST_CHECK(!md::MissingIsModelOnly({"engine/Emebala.Engine.exe"}),
               "MD: engine-binary missing -> the download cannot help");
    TEST_CHECK(!md::MissingIsModelOnly({"models/Hy-MT3-1.8B-Q8_0.gguf", "engine/worker.exe"}),
               "MD: mixed missing set -> old notice path");

    // ---- offer plan transitions --------------------------------------------
    const std::uint64_t kEnough = md::kModelExpectedBytes + md::kDiskReserveBytes;
    TEST_CHECK(md::PlanOffer(true, false, kEnough) == md::OfferPlan::Offer,
               "MD: engine ok + model absent + space -> Offer");
    TEST_CHECK(md::PlanOffer(true, true, kEnough) == md::OfferPlan::Nothing,
               "MD: model already present -> Nothing");
    TEST_CHECK(md::PlanOffer(false, false, kEnough) == md::OfferPlan::Nothing,
               "MD: engine binaries missing -> Nothing (download cannot help)");
    TEST_CHECK(md::PlanOffer(true, false, kEnough - 1) == md::OfferPlan::NoDiskSpace,
               "MD: short free space -> NoDiskSpace");
    TEST_CHECK(md::PlanOffer(true, false, 0) == md::OfferPlan::NoDiskSpace,
               "MD: unknown free space (0) -> NoDiskSpace (fail-closed)");

    // ---- SHA-256 pin sync (the 4th mirror vs the pinned 3-way gate) ---------
    TEST_CHECK(md::kModelSha256Pin == emebalachat::engine_host::kExpectedModelSha256,
               "MD/261203_0001: app-side pin mirrors engine_host::kExpectedModelSha256 (both MT3)");
    TEST_CHECK(md::kModelSha256Pin.size() == 64,
               "MD: pin is exactly 64 lowercase hex chars");
    bool pin_lower_hex = true;
    for (const char c : md::kModelSha256Pin) {
        const bool ok = (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f');
        if (!ok) pin_lower_hex = false;
    }
    TEST_CHECK(pin_lower_hex, "MD: pin is lowercase hex only");
    // run_tests links engine_core: pin the runtime copy too (the 3-way gate
    // files cannot be seen from C++; this closes the loop on the 4th mirror).
    TEST_CHECK(md::kModelSha256Pin == std::string_view(emebalachat::kExpectedModelSha256),
               "MD: pin mirrors engine_core kExpectedModelSha256 (runtime verify pin)");

    // ---- 261203_0001 MT3 phase 2: canonical MT3 + preserved legacy identity -
    static_assert(md::kModelExpectedBytes == 1908528448ull,
                  "MD/261203_0001: canonical MT3 byte size drifted");
    static_assert(md::kModelSha256Pin ==
                      "03e246991a57d31fe01ac203331e032eabd327ffd0098e570411b811f6119af8",
                  "MD/261203_0001: canonical MT3 SHA drifted");
    static_assert(md::kLegacyModelExpectedBytes == 1908528192ull,
                  "MD/261203_0001: legacy MT2 byte size must stay preserved exactly");
    static_assert(md::kLegacyModelSha256 ==
                      "5c3fe0b1408a5ceb0143184ef247b11b579c525f4b02b060e6c851bb76fef1a4",
                  "MD/261203_0001: legacy MT2 SHA must stay preserved exactly");
    TEST_CHECK(md::kModelFilename == "Hy-MT3-1.8B-Q8_0.gguf" &&
                   md::kBundledRegistryId == "hy-mt3-1.8b-q8",
               "MD/261203_0001: canonical MT3 filename + registry id");
    TEST_CHECK(md::kModelDownloadUrl ==
                   "https://huggingface.co/tencent/Hy-MT3-1.8B-GGUF/resolve/"
                   "02969629feae5b30a9c084179517a5de188f8862/Hy-MT3-1.8B-Q8_0.gguf",
               "MD/261203_0001: canonical MT3 URL pins the attested revision");
    TEST_CHECK(md::kModelDownloadUrl.find("/resolve/main/") == std::string_view::npos,
               "MD/261203_0001: the canonical URL never uses the floating main ref");
    TEST_CHECK(md::kLegacyModelFilename == "Hy-MT2-1.8B-Q8_0.gguf" &&
                   md::kLegacyBundledRegistryId == "hy-mt2-1.8b-q8" &&
                   md::kLegacyModelDownloadUrl ==
                       "https://huggingface.co/tencent/Hy-MT2-1.8B-GGUF/resolve/main/"
                       "Hy-MT2-1.8B-Q8_0.gguf",
               "MD/261203_0001: legacy MT2 filename/id/URL preserved exactly (decline state)");
    // The downloader mirrors must equal the engine's fixed known-model table:
    // row 0 canonical, row 1 legacy (compile-time, both directions).
    static_assert(emebalachat::kModelIdentities[0].size_bytes == md::kModelExpectedBytes,
                  "MD/261203_0001: downloader size pin == engine identity row 0");
    static_assert(emebalachat::kModelIdentities[1].size_bytes == md::kLegacyModelExpectedBytes,
                  "MD/261203_0001: downloader legacy size == engine identity row 1");
    TEST_CHECK(emebalachat::kModelIdentities[0].sha256 == md::kModelSha256Pin &&
                   emebalachat::kModelIdentities[1].sha256 == md::kLegacyModelSha256 &&
                   emebalachat::kModelIdentities[0].filename == md::kModelFilename &&
                   emebalachat::kModelIdentities[1].filename == md::kLegacyModelFilename &&
                   emebalachat::kModelIdentities[0].model_id == md::kBundledRegistryId &&
                   emebalachat::kModelIdentities[1].model_id == md::kLegacyBundledRegistryId,
               "MD/261203_0001: downloader mirrors == engine known-model identity pair");

    // ---- registry merge shape (round-trip through the real writer) ---------
    {
        using namespace emebalachat::engine_host_registry;
        Registry reg;
        reg.schema_version = 1;
        md::MergeBundledEntry(reg);
        TEST_CHECK(reg.models.size() == 1 && reg.models[0].id == md::kBundledRegistryId,
                   "MD: merge appends the pinned bundled id (canonical MT3)");
        TEST_CHECK(reg.models[0].origin == "bundled" && reg.models[0].files.size() == 1 &&
                       reg.models[0].files[0] == md::kModelFilename,
                   "MD: bundled entry carries the pinned MT3 filename");
        TEST_CHECK(reg.models[0].resource.vram_mb == 2400 && reg.models[0].resource.priority == 9 &&
                       reg.models[0].resource.residency == "ondemand" &&
                       reg.models[0].resource.eviction == "evict",
                   "MD: resource block mirrors the installer shape");
        TEST_CHECK(reg.models[0].profiles.count("default") == 1 &&
                       reg.models[0].profiles.at("default").prompt_template_ref == "hymt2-official",
                   "MD: default profile pins hymt2-official");
        TEST_CHECK(reg.models[0].lang_pairs.size() == 1 && reg.models[0].lang_pairs[0] == "*",
                   "MD: lang_pairs ['*']");
        // 261203_0001: exact identity parity with the engine table. These pins
        // are compile-time equality checks against the engine's row 0.
        TEST_CHECK(reg.models[0].size_bytes == 1908528448ull &&
                       reg.models[0].sha256 ==
                           "03e246991a57d31fe01ac203331e032eabd327ffd0098e570411b811f6119af8",
                   "MD/261203_0001: BuildBundledEntry carries the canonical MT3 "
                   "size_bytes/sha256 identity");
        TEST_CHECK(md::BuildBundledEntry().size_bytes == md::kModelExpectedBytes &&
                       md::BuildBundledEntry().sha256 == std::string(md::kModelSha256Pin),
                   "MD/261203_0001: BuildBundledEntry reuses the authoritative pins");
        TEST_CHECK(reg.models[0].profiles.count("default") == 1 &&
                       reg.models[0].profiles.at("default").temperature == 0.0 &&
                       reg.models[0].profiles.at("default").top_p == 0.6 &&
                       reg.models[0].profiles.at("default").top_k == 20 &&
                       reg.models[0].profiles.at("default").rep_pen == 1.0,
                   "MD/261203_0001: bundled sampling profile stays 0.0/0.6/20/1.0");
        // Idempotence: a second merge never duplicates the slot.
        md::MergeBundledEntry(reg);
        TEST_CHECK(reg.models.size() == 1, "MD: merge is idempotent (no duplicate bundled entry)");
        // Serialize -> parse round-trip (the writer refuses non-bare names;
        // the parser must read back the identical shape).
        const std::string doc = SerializeRegistry(reg);
        const LoadResult back = ParseRegistryJson(doc);
        TEST_CHECK(back.status == LoadStatus::Ok && back.registry.models.size() == 1 &&
                       back.registry.models[0].id == md::kBundledRegistryId,
                   "MD: bundled entry round-trips through Serialize/Parse");

        // 261203_0001 MT3 phase 2 (U3-downloader) + MT3 installer migration
        // (U4-installer, this rotation): the installer mirror now carries the
        // CANONICAL MT3 identity, so the downloader==installer single-item
        // parity is REINSTATED: the installer literals must equal the md::
        // canonical constants (fresh-install registry row == downloader
        // BuildBundledEntry output), and the downloader's serialized item
        // must equal the canonical MT3 assembly built from md:: constants.
        // The legacy MT2 identity lives on in md::kLegacy* + the engine
        // kModelIdentities[1] row (decline-path contract; pinned in bt8).
        // Canonicalization removes only insignificant whitespace and equivalent
        // number spellings (0 versus 0.0); keys, order and values stay exact.
        const auto canonical_json = [](std::string_view text) {
            std::string out;
            bool quoted = false;
            bool escaped = false;
            for (std::size_t i = 0; i < text.size(); ++i) {
                const char c = text[i];
                if (quoted) {
                    out += c;
                    if (escaped) escaped = false;
                    else if (c == '\\') escaped = true;
                    else if (c == '"') quoted = false;
                } else if (c == '"') {
                    quoted = true;
                    out += c;
                } else if (c == '-' || (c >= '0' && c <= '9')) {
                    const std::size_t begin = i;
                    while (i + 1 < text.size()) {
                        const char next = text[i + 1];
                        if ((next >= '0' && next <= '9') || next == '.' || next == 'e' ||
                            next == 'E' || next == '+' || next == '-') {
                            ++i;
                        } else {
                            break;
                        }
                    }
                    const std::string token(text.substr(begin, i - begin + 1));
                    char* end = nullptr;
                    const double value = std::strtod(token.c_str(), &end);
                    if (end && end == token.c_str() + token.size()) {
                        char number[64]{};
                        std::snprintf(number, sizeof(number), "%.17g", value);
                        out += number;
                    } else {
                        out += token;
                    }
                } else if (c != ' ' && c != '\t' && c != '\r' && c != '\n') {
                    out += c;
                }
            }
            return out;
        };
        const std::string compact_doc = canonical_json(doc);
        const std::string model_prefix = canonical_json("{\"schema_version\": 1, \"models\": [");
        const auto item_begin = compact_doc.find(model_prefix);
        const bool item_shape = item_begin != std::string::npos &&
                                compact_doc.size() >= model_prefix.size() + 2 &&
                                compact_doc.substr(compact_doc.size() - 2) == "]}";
        TEST_CHECK(item_shape,
                   "MD/261203_0001: serialized downloader document has the expected envelope");
        if (item_shape) {
            const std::string downloader_item = compact_doc.substr(
                item_begin + model_prefix.size(),
                compact_doc.size() - 2 - item_begin - model_prefix.size());
            const std::string canonical_item = canonical_json(
                std::string("{\"id\": \"") + std::string(md::kBundledRegistryId) +
                "\", \"family\": \"ggml-translate\", \"files\": [\"" +
                std::string(md::kModelFilename) +
                "\"], \"capabilities\": [\"translate\"], \"origin\": \"bundled\", "
                "\"size_bytes\": " + std::to_string(md::kModelExpectedBytes) +
                ", \"sha256\": \"" + std::string(md::kModelSha256Pin) +
                "\", \"resource\": {\"vram_mb\": 2400, \"ctx\": 4096, "
                "\"max_sessions\": 1, \"residency\": \"ondemand\", "
                "\"eviction\": \"evict\", \"priority\": 9}, \"profiles\": "
                "{\"default\": {\"temperature\": 0, "
                "\"top_p\": 0.6, \"top_k\": 20, \"rep_pen\": 1, "
                "\"prompt_template_ref\": \"hymt2-official\"}}, "
                "\"lang_pairs\": [\"*\"]}");
            TEST_CHECK(downloader_item == canonical_item,
                       "MD/261203_0001: downloader SerializeRegistry item is byte-exact with "
                       "the canonical MT3 assembly (identity + sampling + tail)");
            const auto iss_path = ResolveRepoFile(L"installer\\setup.iss");
            TEST_CHECK(!iss_path.empty(),
                       "MD/261203_0001: setup.iss resolvable for the mid-rotation pin");
            if (!iss_path.empty()) {
                std::ifstream iss_in(iss_path, std::ios::binary);
                const std::string iss_src((std::istreambuf_iterator<char>(iss_in)),
                                          std::istreambuf_iterator<char>());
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
                std::string fname, sha;
                const bool got = pascal_lit("MODEL_FILENAME", fname) &&
                                 pascal_lit("EXPECTED_MODEL_SHA256", sha);
                TEST_CHECK(got,
                           "MD/261203_0001: installer identity literals extract cleanly");
                if (got) {
                    TEST_CHECK(fname == std::string(md::kModelFilename) &&
                                   sha == std::string(md::kModelSha256Pin),
                               "MD/261203_0001: installer mirror carries the CANONICAL MT3 "
                               "identity exactly (downloader==installer parity reinstated by "
                               "the installer migration unit)");
                }

                const auto malformed_refused = [&compact_doc](const std::string& before,
                                                              const std::string& after) {
                    std::string bad = compact_doc;
                    const auto at = bad.find(before);
                    if (at == std::string::npos) return false;
                    bad.replace(at, before.size(), after);
                    const auto parsed = ParseRegistryJson(bad);
                    return parsed.status == LoadStatus::Ok && parsed.registry.models.empty();
                };
                const std::string size = "\"size_bytes\":1908528448";
                const std::string sha64(md::kModelSha256Pin);
                TEST_CHECK(malformed_refused(size, "\"size_bytes\": \"1908528448\""),
                           "MD/261203_0001: quoted size_bytes refuses the downloader item");
                TEST_CHECK(malformed_refused(size, "\"size_bytes\": 1908528448.0"),
                           "MD/261203_0001: fractional size_bytes refuses the downloader item");
                TEST_CHECK(malformed_refused(sha64, sha64.substr(0, 63)),
                           "MD/261203_0001: 63-hex sha256 refuses the downloader item");
            }
        }
    }

    // ---- 261203_0001 MT3 phase 2: outcome-gated single bundled slot ---------
    {
        using namespace emebalachat::engine_host_registry;
        // The legacy MT2 bundled row EXACTLY as the pre-rotation installer/
        // downloader produced it (declined-install state).
        auto legacy_bundled = [] {
            ModelEntry e;
            e.id = std::string(md::kLegacyBundledRegistryId);
            e.family = "ggml-translate";
            e.files.push_back(std::string(md::kLegacyModelFilename));
            e.capabilities.push_back("translate");
            e.origin = "bundled";
            e.size_bytes = md::kLegacyModelExpectedBytes;
            e.sha256 = std::string(md::kLegacyModelSha256);
            e.resource.vram_mb = 2400;
            e.resource.ctx = 4096;
            e.resource.max_sessions = 1;
            e.resource.residency = "ondemand";
            e.resource.eviction = "evict";
            e.resource.priority = 9;
            SamplingProfile def;
            def.name = "default";
            def.temperature = 0.0;
            def.top_p = 0.6;
            def.top_k = 20;
            def.rep_pen = 1.0;
            def.prompt_template_ref = "hymt2-official";
            e.profiles.emplace("default", def);
            e.lang_pairs.emplace_back("*");
            return e;
        };
        auto user_entry = [] {
            ModelEntry e;
            e.id = "user-demo";
            e.family = "ggml-translate";
            e.files = {"demo.gguf"};
            e.origin = "user";
            return e;
        };

        // Identity predicates: exact canonical / legacy recognition; user
        // entries are neither (decline semantics at helper level — a user
        // row can never satisfy or be consumed by the bundled-slot merge).
        TEST_CHECK(md::IsCanonicalBundledEntry(md::BuildBundledEntry()),
                   "MD/261203_0001: the canonical MT3 entry is recognized");
        TEST_CHECK(md::IsLegacyBundledEntry(legacy_bundled()),
                   "MD/261203_0001: the exact legacy MT2 row is recognized (decline state)");
        TEST_CHECK(!md::IsCanonicalBundledEntry(legacy_bundled()) &&
                       !md::IsLegacyBundledEntry(md::BuildBundledEntry()),
                   "MD/261203_0001: canonical and legacy rows are mutually exclusive");
        TEST_CHECK(!md::IsLegacyBundledEntry(user_entry()) &&
                       !md::IsCanonicalBundledEntry(user_entry()),
                   "MD/261203_0001: a user entry is neither bundled identity");
        {
            ModelEntry look = legacy_bundled();
            look.files = {"Hy-MT3-1.8B-Q8_0.gguf"}; // legacy id, MT3 file
            TEST_CHECK(!md::IsLegacyBundledEntry(look) && !md::IsCanonicalBundledEntry(look),
                       "MD/261203_0001: a mixed-id/file row is neither identity (no partial match)");
        }

        // legacy -> MT3 migration: the completed-download merge replaces the
        // legacy bundled row with ONE canonical MT3 row and preserves every
        // non-owned entry verbatim. (The legacy FILE on disk is never touched
        // by this document-only merge.)
        {
            Registry reg;
            reg.schema_version = kRegistrySchemaVersion;
            reg.models.push_back(legacy_bundled());
            reg.models.push_back(user_entry());
            const md::BundledMergeResult merged = md::MergeBundledEntry(reg);
            TEST_CHECK(reg.models.size() == 2,
                       "MD/261203_0001: migration keeps exactly one bundled row next to the user row");
            TEST_CHECK(merged.legacy_migrated && !merged.conflict,
                       "MD/261203_0001: the migration reports the owned legacy row as migrated");
            int bundled_count = 0;
            const ModelEntry* bundled = nullptr;
            bool kept_user = false;
            for (const auto& m : reg.models) {
                if (m.origin == "bundled") { ++bundled_count; bundled = &m; }
                if (m.id == "user-demo") kept_user = true;
            }
            TEST_CHECK(bundled_count == 1 && bundled != nullptr,
                       "MD/261203_0001: never two active bundled rows after migration");
            TEST_CHECK(bundled != nullptr && bundled->id == md::kBundledRegistryId &&
                           bundled->files[0] == md::kModelFilename &&
                           bundled->size_bytes == 1908528448ull &&
                           bundled->sha256 == std::string(md::kModelSha256Pin),
                       "MD/261203_0001: the migrated row is the canonical MT3 identity");
            TEST_CHECK(kept_user,
                       "MD/261203_0001: the user entry survives the migration verbatim");
        }

        // M1-01 (bugfix round 1): a FOREIGN bundled row is another product's
        // property. The Listener's ggml-asr row carries origin "bundled" and a
        // non-Chat id; the pre-fix merge adopted every origin=="bundled" row
        // and then dropped the ones it did not recognize, so the first Chat
        // model download deleted the ASR registration.
        {
            auto foreign_bundled = [] {
                ModelEntry e;
                e.id = "ggml-asr-whisper-large-v3-turbo";
                e.family = "ggml-asr";
                e.files = {"ggml-asr-large-v3-turbo-q5_0.bin"};
                e.capabilities = {"transcribe"};
                e.origin = "bundled";
                e.size_bytes = 574000000ull;
                e.sha256 = std::string(64, 'b');
                e.resource.vram_mb = 1800;
                e.resource.ctx = 2048;
                e.resource.max_sessions = 2;
                e.resource.residency = "ondemand";
                e.resource.eviction = "evict";
                e.resource.priority = 5;
                SamplingProfile p;
                p.name = "default";
                p.temperature = 0.1;
                p.top_p = 0.9;
                p.top_k = 30;
                p.rep_pen = 1.1;
                p.prompt_template_ref = "whisper-official";
                e.profiles.emplace("default", p);
                e.lang_pairs.emplace_back("*");
                return e;
            };
            // Preserve EVERY field, so a future refactor that rebuilds foreign
            // rows from a literal is caught even when the id survives.
            auto same_entry = [](const ModelEntry& a, const ModelEntry& b) {
                return a.id == b.id && a.family == b.family && a.files == b.files &&
                       a.capabilities == b.capabilities && a.origin == b.origin &&
                       a.size_bytes == b.size_bytes && a.sha256 == b.sha256 &&
                       a.resource.vram_mb == b.resource.vram_mb &&
                       a.resource.ctx == b.resource.ctx &&
                       a.resource.max_sessions == b.resource.max_sessions &&
                       a.resource.residency == b.resource.residency &&
                       a.resource.eviction == b.resource.eviction &&
                       a.resource.priority == b.resource.priority &&
                       a.profiles.size() == b.profiles.size() &&
                       a.profiles.count("default") == b.profiles.count("default") &&
                       a.profiles.at("default").temperature ==
                           b.profiles.at("default").temperature &&
                       a.profiles.at("default").top_p == b.profiles.at("default").top_p &&
                       a.profiles.at("default").top_k == b.profiles.at("default").top_k &&
                       a.profiles.at("default").rep_pen == b.profiles.at("default").rep_pen &&
                       a.profiles.at("default").prompt_template_ref ==
                           b.profiles.at("default").prompt_template_ref &&
                       a.lang_pairs == b.lang_pairs;
            };

            // (a) Foreign bundled row alone: the merge appends the canonical
            // Chat row and keeps the ASR row unchanged.
            {
                Registry reg;
                reg.schema_version = kRegistrySchemaVersion;
                const ModelEntry asr = foreign_bundled();
                reg.models.push_back(asr);
                const md::BundledMergeResult merged = md::MergeBundledEntry(reg);
                TEST_CHECK(!merged.conflict && merged.canonical_appended,
                           "M1-01: a foreign bundled row does not block or absorb the Chat slot");
                TEST_CHECK(reg.models.size() == 2, "M1-01: the foreign row AND the Chat row coexist");
                TEST_CHECK(same_entry(reg.models[0], asr),
                           "M1-01: the foreign bundled row survives byte-for-byte (id/family/"
                           "files/capabilities/origin/identity/resource/profiles/lang_pairs)");
                TEST_CHECK(reg.models[1].id == md::kBundledRegistryId &&
                               reg.models[1].origin == "bundled",
                           "M1-01: the Chat canonical row is the one appended");
                // Serialize -> parse: the foreign row must also survive the
                // real writer/parser pair, not just the in-memory vector.
                const LoadResult back = ParseRegistryJson(SerializeRegistry(reg));
                TEST_CHECK(back.status == LoadStatus::Ok && back.registry.models.size() == 2 &&
                               back.registry.models[0].id == asr.id &&
                               back.registry.models[0].family == "ggml-asr",
                           "M1-01: the foreign row round-trips through Serialize/Parse intact");
            }

            // (b) The full real-world mix: owned legacy + foreign bundled +
            // user GGUF. Migration must replace only the owned legacy row.
            {
                Registry reg;
                reg.schema_version = kRegistrySchemaVersion;
                reg.models.push_back(legacy_bundled());
                const ModelEntry asr = foreign_bundled();
                reg.models.push_back(asr);
                reg.models.push_back(user_entry());
                const md::BundledMergeResult merged = md::MergeBundledEntry(reg);
                TEST_CHECK(reg.models.size() == 3 && !merged.conflict,
                           "M1-01: legacy + foreign + user -> three rows after migration");
                TEST_CHECK(merged.legacy_migrated && merged.preserved == 2,
                           "M1-01: exactly one owned row migrated, two non-owned preserved");
                bool chat_seen = false, asr_seen = false, user_seen = false;
                for (const auto& m : reg.models) {
                    if (m.id == md::kBundledRegistryId) chat_seen = true;
                    if (m.id == asr.id) asr_seen = same_entry(m, asr);
                    if (m.id == "user-demo") user_seen = true;
                }
                TEST_CHECK(chat_seen && asr_seen && user_seen,
                           "M1-01: canonical + foreign ASR + user rows all present and intact");
                int bundled_goff = 0;
                for (const auto& m : reg.models) {
                    if (m.id == md::kLegacyBundledRegistryId) ++bundled_goff;
                }
                TEST_CHECK(bundled_goff == 0,
                           "M1-01: the owned legacy row was the only one removed");
            }

            // (c) Idempotence with a foreign row present: a second merge is a
            // no-op for both the Chat row and the foreign row.
            {
                Registry reg;
                reg.schema_version = kRegistrySchemaVersion;
                reg.models.push_back(foreign_bundled());
                md::MergeBundledEntry(reg);
                const std::string first = SerializeRegistry(reg);
                const md::BundledMergeResult again = md::MergeBundledEntry(reg);
                TEST_CHECK(again.canonical_kept_verbatim && !again.conflict &&
                               SerializeRegistry(reg) == first,
                           "M1-01: re-merging over a foreign row + canonical row writes the "
                           "identical document");
            }
        }

        // M1-06 (bugfix round 1): a NON-bundled row reserving the canonical id
        // is not ours to delete and not ours to duplicate. The pre-fix merge
        // preserved it AND appended the canonical row, so FindModel (first
        // match) served the user's file under the bundled identity.
        {
            auto user_reserving = [] {
                ModelEntry e;
                e.id = std::string(md::kBundledRegistryId);
                e.family = "ggml-translate";
                e.files = {"my-own-export.gguf"};
                e.origin = "user";
                return e;
            };
            {
                Registry reg;
                reg.schema_version = kRegistrySchemaVersion;
                reg.models.push_back(user_reserving());
                const std::string before = SerializeRegistry(reg);
                TEST_CHECK(md::HasBundledIdConflict(reg),
                           "M1-06: a user-origin row reserving the canonical id is a conflict");
                const md::BundledMergeResult merged = md::MergeBundledEntry(reg);
                TEST_CHECK(merged.conflict && !merged.canonical_appended &&
                               !merged.legacy_migrated && !merged.canonical_kept_verbatim,
                           "M1-06: the merge refuses and claims no activation");
                TEST_CHECK(reg.models.size() == 1 &&
                               reg.models[0].origin == "user" &&
                               reg.models[0].files[0] == "my-own-export.gguf",
                           "M1-06: the user row is preserved, no duplicate id appended");
                TEST_CHECK(SerializeRegistry(reg) == before,
                           "M1-06: the document is unchanged by the refused merge");
                // The invariant that matters: resolution must not hand back the
                // user file as the bundled identity.
                const ModelEntry* found = reg.FindModel(std::string(md::kBundledRegistryId));
                TEST_CHECK(found != nullptr && found->origin == "user",
                           "M1-06: FindModel still resolves the USER row (no shadowing append)");
            }
            // A conflict must also veto an otherwise-valid migration.
            {
                Registry reg;
                reg.schema_version = kRegistrySchemaVersion;
                reg.models.push_back(legacy_bundled());
                reg.models.push_back(user_reserving());
                const md::BundledMergeResult merged = md::MergeBundledEntry(reg);
                TEST_CHECK(merged.conflict && reg.models.size() == 2,
                           "M1-06: a conflict blocks the legacy migration too (no partial write)");
            }
            // And the non-conflict control: a user row on the LEGACY id is not
            // a canonical conflict — the merge still installs the Chat slot
            // next to it, matching the installer's WriteRegistryFile branch.
            {
                Registry reg;
                reg.schema_version = kRegistrySchemaVersion;
                ModelEntry legacy_user;
                legacy_user.id = std::string(md::kLegacyBundledRegistryId);
                legacy_user.family = "ggml-translate";
                legacy_user.files = {"legacy-mine.gguf"};
                legacy_user.origin = "user";
                reg.models.push_back(legacy_user);
                TEST_CHECK(!md::HasBundledIdConflict(reg),
                           "M1-06: a user row on the LEGACY id is not a canonical conflict");
                const md::BundledMergeResult merged = md::MergeBundledEntry(reg);
                TEST_CHECK(!merged.conflict && merged.canonical_appended &&
                               reg.models.size() == 2,
                           "M1-06: the canonical row is still appended beside it");
                TEST_CHECK(reg.models[0].id == md::kLegacyBundledRegistryId &&
                               reg.models[0].origin == "user" &&
                               reg.models[0].files[0] == "legacy-mine.gguf",
                           "M1-06: the legacy-id user row is preserved untouched");
            }
            // Role table pins: one assertion per class so a future re-keying
            // cannot silently reclassify a row.
            {
                using md::BundledRowRole;
                TEST_CHECK(md::ClassifyBundledRow(md::BuildBundledEntry()) ==
                               BundledRowRole::CanonicalOwned,
                           "M1-01: origin:bundled + canonical id -> owned");
                TEST_CHECK(md::ClassifyBundledRow(legacy_bundled()) == BundledRowRole::LegacyOwned,
                           "M1-01: origin:bundled + legacy id -> owned");
                ModelEntry asr;
                asr.id = "ggml-asr-x";
                asr.family = "ggml-asr";
                asr.files = {"x.bin"};
                asr.origin = "bundled";
                TEST_CHECK(md::ClassifyBundledRow(asr) == BundledRowRole::Foreign,
                           "M1-01: an unrelated bundled id -> foreign (never adopted)");
                TEST_CHECK(md::ClassifyBundledRow(user_reserving()) ==
                               BundledRowRole::CanonicalReservedByUser,
                           "M1-06: user origin + canonical id -> reserved-by-user");
                ModelEntry legacy_user2;
                legacy_user2.id = std::string(md::kLegacyBundledRegistryId);
                legacy_user2.family = "ggml-translate";
                legacy_user2.files = {"y.gguf"};
                legacy_user2.origin = "user";
                TEST_CHECK(md::ClassifyBundledRow(legacy_user2) ==
                               BundledRowRole::LegacyReservedByUser,
                           "M1-06: user origin + legacy id -> legacy reserved-by-user");
            }
        }

        // valid-MT3 no-op: an existing canonical row is kept verbatim (a
        // second merge adds nothing and rewrites nothing about it).
        {
            Registry reg;
            reg.schema_version = kRegistrySchemaVersion;
            ModelEntry canonical = md::BuildBundledEntry();
            // A field the canonical builder does not own — must survive.
            canonical.resource.priority = 7;
            reg.models.push_back(canonical);
            const md::BundledMergeResult merged = md::MergeBundledEntry(reg);
            TEST_CHECK(merged.canonical_kept_verbatim && !merged.conflict,
                       "MD/261203_0001: an existing canonical row is reported as kept verbatim");
            TEST_CHECK(reg.models.size() == 1 && reg.models[0].resource.priority == 7,
                       "MD/261203_0001: an existing canonical MT3 row is kept verbatim (no-op)");
            md::MergeBundledEntry(reg);
            TEST_CHECK(reg.models.size() == 1,
                       "MD/261203_0001: merging twice over a canonical row stays a no-op");
        }

        // Dual bundled rows collapse to one canonical row (never two active
        // bundled translate rows, whichever order they appear in).
        {
            Registry reg;
            reg.schema_version = kRegistrySchemaVersion;
            reg.models.push_back(legacy_bundled());
            reg.models.push_back(md::BuildBundledEntry());
            const md::BundledMergeResult merged = md::MergeBundledEntry(reg);
            TEST_CHECK(reg.models.size() == 1 && reg.models[0].id == md::kBundledRegistryId,
                       "MD/261203_0001: legacy + canonical bundled rows collapse to one MT3 row");
            TEST_CHECK(merged.canonical_kept_verbatim && !merged.legacy_migrated,
                       "MD/261203_0001: the canonical row wins; the legacy duplicate is dropped");
        }
    }

    // ---- 261203_0001 MT3 phase 2: bundled Apache-2.0 license ----------------
    {
        // The embedded text IS the verified upstream copy (LF, trailing
        // newline): the SHA-256 pin closes the loop, and the installed file
        // must be byte-exact with the embedded text.
        const std::string_view text = md::BundledLicenseText();
        TEST_CHECK(text.size() == 9673 && text.find("Tencent Hy-MT3") != std::string_view::npos &&
                       text.find("Apache-2.0") != std::string_view::npos,
                   "MD/261203_0001: the bundled license is the upstream Hy-MT3 Apache-2.0 text");
        std::error_code ec;
        const std::filesystem::path dir =
            std::filesystem::temp_directory_path(ec) / L"emebala_md_license_test";
        std::filesystem::create_directories(dir, ec);
        const std::filesystem::path model = dir / L"Hy-MT3-1.8B-Q8_0.gguf";
        {
            std::ofstream out(model, std::ios::binary | std::ios::trunc);
            out << "fake-gguf";
        }
        TEST_CHECK(md::InstallBundledModelLicense(model),
                   "MD/261203_0001: the license installs beside the model");
        const std::filesystem::path lic = dir / emebalachat::ToUtf16(md::kBundledLicenseFilename);
        TEST_CHECK(std::filesystem::exists(lic, ec) && !ec,
                   "MD/261203_0001: the license lands under the pinned filename");
        std::string lic_bytes;
        {
            std::ifstream in(lic, std::ios::binary);
            lic_bytes.assign((std::istreambuf_iterator<char>(in)),
                             std::istreambuf_iterator<char>());
        }
        TEST_CHECK(!lic_bytes.empty() && lic_bytes == std::string(text),
                   "MD/261203_0001: the installed license is byte-exact with the embedded text");
        std::string lic_hex;
        TEST_CHECK(ComputeFileSha256(lic, lic_hex) &&
                       lic_hex == "974b62424d5627567283a4808181293e3ea53894cea7e75341d8e9f5f1b874cc",
                   "MD/261203_0001: the bundled license SHA-256 pins the verified upstream copy");
        // Failure behavior: an unwritable destination reports false (the
        // pipeline logs and continues; the fetch outcome is unaffected).
        TEST_CHECK(!md::InstallBundledModelLicense(dir / L"no_such_dir" / L"model.gguf"),
                   "MD/261203_0001: a license write failure reports false (non-fatal in the pipeline)");
        std::filesystem::remove_all(dir, ec);
    }

    // ---- .sha256ok marker round-trip (engine_core semantics) ---------------
    {
        std::error_code ec;
        const std::filesystem::path dir =
            std::filesystem::temp_directory_path(ec) / L"emebala_md_marker_test";
        std::filesystem::create_directories(dir, ec);
        const std::filesystem::path file = dir / emebalachat::ToUtf16(md::kModelFilename);
        {
            std::ofstream out(file, std::ios::binary | std::ios::trunc);
            out << "fake-gguf";
        }
        TEST_CHECK(md::WriteSha256OkMarker(file), "MD: marker writes");
        // R1-19 (U-H4b): the marker is the 4-line form - hex, mtime, size, then
        // the content sample computed by the SAME llama-free helper the engine
        // verifier calls (src/model_verify_sample.hpp). The 3-line prefix is
        // unchanged, so cross-workspace readers keep working.
        const std::filesystem::path marker =
            dir / (emebalachat::ToUtf16(md::kModelFilename) + L".sha256ok");
        std::ifstream in(marker, std::ios::binary);
        std::string hex;
        long long epoch = -1;
        unsigned long long size = 0;
        std::string sample;
        TEST_CHECK(static_cast<bool>(in >> hex >> epoch >> size >> sample),
                   "MD: marker carries the 4-line shape (3-line prefix + content sample)");
        TEST_CHECK(hex == md::kModelSha256Pin, "MD: marker hex is the pinned hash");
        TEST_CHECK(size == 9, "MD: marker size matches the file");
        const auto mtime = std::filesystem::last_write_time(file, ec);
        TEST_CHECK(!ec && epoch == static_cast<long long>(mtime.time_since_epoch().count()),
                   "MD: marker mtime stamp matches the file");
        // A file smaller than two 1 MiB windows degenerates to "hash the whole
        // file", which makes the 9-byte fixture's expected sample computable
        // right here (independent of the shared helper's window plan).
        std::string whole_file_hex;
        TEST_CHECK(sample.size() == 64 && ComputeFileSha256(file, whole_file_hex) &&
                       sample == whole_file_hex,
                   "MD: the content sample of a sub-window file equals its whole-file SHA-256");
        // The proof that matters: the ENGINE's verifier accepts this marker as a
        // cache HIT. A miss on the pinned filename would re-hash and fail closed
        // (006 -> false), so `true` here can only mean the downloader's line 4
        // matched the verifier's own recomputation byte for byte.
        TEST_CHECK(VerifyModelSha256(file, dir),
                   "MD: engine_core VerifyModelSha256 HITS the marker the downloader wrote "
                   "(no re-hash on the first load after a download)");
        std::filesystem::remove_all(dir, ec);
    }

    // ---- 261203_0001 bugfix round 1 (M1-05): existing-bytes verification ----
    // The self-heal path used to continue on filename existence alone and then
    // stamp a publisher-hash marker. These legs pin the deciding function, so a
    // regression to an existence-only gate fails a check instead of silently
    // activating corrupt bytes.
    {
        std::error_code ec;
        const std::filesystem::path dir =
            std::filesystem::temp_directory_path(ec) / L"emebala_md_selfheal_test";
        std::filesystem::create_directories(dir, ec);
        const std::filesystem::path file = dir / emebalachat::ToUtf16(md::kModelFilename);

        // (a) Absent: no regular file -> the ordinary download case.
        TEST_CHECK(md::VerifyExistingModelFile(file, md::kModelSha256Pin,
                                               md::kModelExpectedBytes) ==
                       md::ExistingModelVerdict::Absent,
                   "M1-05: a missing canonical file reports Absent (transfer path)");

        // (b) Present but WRONG SIZE: the truncated/garbage case. The verdict
        // must be Mismatch even though the filename is exactly the pinned one.
        {
            std::ofstream out(file, std::ios::binary | std::ios::trunc);
            out << "1 MB of garbage under the canonical name";
        }
        TEST_CHECK(md::VerifyExistingModelFile(file, md::kModelSha256Pin,
                                               md::kModelExpectedBytes) ==
                       md::ExistingModelVerdict::Mismatch,
                   "M1-05: a random file under the pinned name is a Mismatch (not Verified)");

        // (c) Present, right SIZE, wrong CONTENT: a same-size swap must still
        // fail. This is the shape existence+size checks cannot catch.
        {
            const std::vector<char> filler(64, 'Q');
            std::ofstream out(file, std::ios::binary | std::ios::trunc);
            out.write(filler.data(), static_cast<std::streamsize>(filler.size()));
        }
        std::string fixture_hex;
        TEST_CHECK(md::VerifyExistingModelFile(file, md::kModelSha256Pin, 64) ==
                       md::ExistingModelVerdict::Mismatch,
                   "M1-05: right size + wrong content is a Mismatch (size alone is not proof)");

        // (d) The exact bytes of THIS fixture against their own hash: Verified,
        // and it reports Verified for the matching size too. This proves the
        // function is a real content gate, not an unconditional refusal.
        TEST_CHECK(ComputeFileSha256(file, fixture_hex) &&
                       md::VerifyExistingModelFile(file, fixture_hex, 64) ==
                           md::ExistingModelVerdict::Verified,
                   "M1-05: matching size + matching SHA-256 is Verified");
        TEST_CHECK(md::VerifyExistingModelFile(file, std::string(64, 'a'), 64) ==
                       md::ExistingModelVerdict::Mismatch,
                   "M1-05: a different 64-hex pin over the same bytes is a Mismatch");

        // (e) The marker must NOT be able to launder the verdict. Stamp a
        // marker over these (wrong) bytes the way the pre-fix path did, then
        // ask again: the answer stays Mismatch, because the function hashes
        // the bytes instead of reading the cache.
        TEST_CHECK(md::WriteSha256OkMarker(file),
                   "M1-05: fixture marker writes (the marker the pre-fix path forged)");
        const std::filesystem::path marker =
            dir / (emebalachat::ToUtf16(md::kModelFilename) + L".sha256ok");
        TEST_CHECK(std::filesystem::exists(marker, ec) && !ec,
                   "M1-05: the forged marker exists on disk");
        TEST_CHECK(md::VerifyExistingModelFile(file, md::kModelSha256Pin, 64) ==
                       md::ExistingModelVerdict::Mismatch,
                   "M1-05: a forged .sha256ok marker does NOT make the bytes Verified "
                   "(the gate hashes the file, never the cache)");

        std::filesystem::remove_all(dir, ec);
    }

    // ---- 261203_0001 bugfix round 1 (M1-13): both sidecars on any verified
    // store state, including one that was NOT downloaded by this call --------
    {
        std::error_code ec;
        const std::filesystem::path dir =
            std::filesystem::temp_directory_path(ec) / L"emebala_md_artifacts_test";
        std::filesystem::create_directories(dir, ec);
        const std::filesystem::path file = dir / emebalachat::ToUtf16(md::kModelFilename);
        {
            std::ofstream out(file, std::ios::binary | std::ios::trunc);
            out << "pre-placed-verified-bytes";
        }
        const md::BundledArtifacts artifacts = md::InstallBundledArtifacts(file);
        TEST_CHECK(artifacts.marker_written,
                   "M1-13: the marker lands for a pre-placed (self-healed) model");
        TEST_CHECK(artifacts.license_written,
                   "M1-13: the Apache-2.0 sidecar lands for a pre-placed (self-healed) model, "
                   "not only for downloaded ones");
        const std::filesystem::path license =
            dir / emebalachat::ToUtf16(md::kBundledLicenseFilename);
        const std::filesystem::path marker =
            dir / (emebalachat::ToUtf16(md::kModelFilename) + L".sha256ok");
        TEST_CHECK(std::filesystem::exists(license, ec) && !ec,
                   "M1-13: LICENSE_Hy-MT3.txt exists beside the healed model");
        TEST_CHECK(std::filesystem::exists(marker, ec) && !ec,
                   "M1-13: the .sha256ok marker exists beside the healed model");
        std::string license_hex;
        TEST_CHECK(ComputeFileSha256(license, license_hex) &&
                       license_hex == "974b62424d5627567283a4808181293e3ea53894cea7e75341d8e9f5f1b874cc",
                   "M1-13: the sidecar is the exact verified Apache-2.0 copy");
        // Failure observability: an unwritable store reports the license as not
        // written while the marker result stays independent. Neither flag may
        // claim success it did not achieve.
        {
            const auto absent_dir = md::InstallBundledArtifacts(
                dir / L"no_such_dir" / L"model.gguf");
            TEST_CHECK(!absent_dir.marker_written && !absent_dir.license_written,
                       "M1-13: an unwritable destination reports both artifacts as NOT written "
                       "(no fabricated success)");
        }
        std::filesystem::remove_all(dir, ec);
    }

    // ---- M1-05 / M1-06 / M1-13 structural wiring pins -----------------------
    // The behavioural legs above pin the helpers; these pin that the PIPELINE
    // actually routes through them, so a future refactor cannot reintroduce
    // the pre-fix shape while the helpers keep passing.
    {
        std::string md_src;
        const char* prefixes[] = {"", "../", "../../"};
        for (const char* pre : prefixes) {
            std::ifstream in((std::string(pre) + "src/model_downloader.cpp").c_str(),
                             std::ios::binary);
            if (in) {
                md_src.assign((std::istreambuf_iterator<char>(in)),
                              std::istreambuf_iterator<char>());
                break;
            }
        }
        TEST_CHECK(!md_src.empty(), "M1: src/model_downloader.cpp resolvable for the wiring pins");
        if (!md_src.empty()) {
            // M1-05: the in-place branch must go through the verdict function
            // and the `verified_in_place` flag must gate the merge/stamp.
            TEST_CHECK(md_src.find("VerifyExistingModelFile(final_path, kModelSha256Pin, "
                                   "kModelExpectedBytes)") != std::string::npos,
                       "M1-05: the self-heal path verifies existing bytes against the pin "
                       "before any registry write or marker");
            // The pre-fix shape: the transfer decision keyed on existence
            // ALONE. Now the existence probe only selects the verify branch,
            // and the transfer is gated on the verdict below it.
            const std::size_t exist_probe = md_src.find("is_regular_file(final_path, ec)");
            const std::size_t verdict_at = md_src.find("VerifyExistingModelFile(final_path, "
                                                       "kModelSha256Pin, kModelExpectedBytes)");
            const std::size_t transfer_gate = md_src.find("if (!verified_in_place) {");
            TEST_CHECK(exist_probe != std::string::npos && verdict_at != std::string::npos &&
                           transfer_gate != std::string::npos && exist_probe < verdict_at &&
                           verdict_at < transfer_gate,
                       "M1-05: existence only routes into verification; the TRANSFER is gated "
                       "on the verdict, so corrupt bytes fall through to a real re-download");
            // M1-06: the pipeline refuses on the pre-transfer snapshot AND on
            // the post-transfer merge result.
            TEST_CHECK(md_src.find("if (HasBundledIdConflict(preflight.registry))") !=
                               std::string::npos &&
                           md_src.find("return FetchOutcome::BundledIdConflict;") !=
                               std::string::npos,
                       "M1-06: the fetch refuses with BundledIdConflict instead of appending");
            TEST_CHECK(md_src.find("if (merged.conflict)") != std::string::npos,
                       "M1-06: a conflict appearing during the transfer is re-checked before "
                       "the registry write");
            // M1-13: the artifacts call sits OUTSIDE any placed-here gate.
            const std::size_t artifacts_at = md_src.find("InstallBundledArtifacts(final_path)");
            TEST_CHECK(artifacts_at != std::string::npos,
                       "M1-13: the pipeline installs marker + license via one call");
            if (artifacts_at != std::string::npos) {
                TEST_CHECK(md_src.find("if (placed_here)") == std::string::npos,
                           "M1-13: no placed_here gate remains around the sidecar writes");
            }
            // M1-01: ownership is keyed on ids, not on the origin alone.
            TEST_CHECK(md_src.find("BundledRowRole ClassifyBundledRow") != std::string::npos &&
                           md_src.find("const bool owned = role == BundledRowRole::CanonicalOwned ||") !=
                               std::string::npos,
                       "M1-01: the merge keys ownership on the classified role (ids), so a "
                       "Foreign row is never adopted");
        }
    }

    // ---- M1-06 installer-handoff expectation --------------------------------
    // The installer's WriteRegistryFile is the SECOND writer of this document.
    // It must reach the same conclusion as the app: a non-bundled row holding a
    // bundled id is the user's registration, never a duplicate to append over.
    // Pinned structurally because the Pascal merge cannot be executed headless
    // from this runner; the app-side behavioural legs above cover the shared
    // rule, and this pins that the two writers still agree.
    {
        const auto iss_path = ResolveRepoFile(L"installer\\setup.iss");
        TEST_CHECK(!iss_path.empty(), "M1-06: setup.iss resolvable for the writer pin");
        if (!iss_path.empty()) {
            std::ifstream iss_in(iss_path, std::ios::binary);
            const std::string iss_src((std::istreambuf_iterator<char>(iss_in)),
                                      std::istreambuf_iterator<char>());
            TEST_CHECK(iss_src.find("if (Id = REGISTRY_BUNDLED_ID) or "
                                    "(Id = REGISTRY_LEGACY_BUNDLED_ID) then") !=
                           std::string::npos,
                       "M1-06: the installer owns the bundled slot by ID, not by origin");
            TEST_CHECK(iss_src.find("the existing registration WINS over this bundle") !=
                           std::string::npos,
                       "M1-06: the installer keeps a non-bundled row that claims a bundled id "
                       "(user registration wins)");
            TEST_CHECK(iss_src.find("user registration preserved (bundle slot not overwritten)") !=
                           std::string::npos,
                       "M1-06: the installer logs the preserved user registration");
            // The app-side outcome must never claim activation on a conflict;
            // the installer's mirror is that it does not overwrite. Both sides
            // are now id-keyed, so neither can produce a duplicate bundled id.
            const std::size_t non_bundled_branch =
                iss_src.find("the existing registration WINS over this bundle");
            const std::size_t have_bundled_after =
                iss_src.find("HaveBundled := True;", non_bundled_branch);
            TEST_CHECK(non_bundled_branch != std::string::npos &&
                           have_bundled_after != std::string::npos &&
                           have_bundled_after > non_bundled_branch,
                       "M1-06: the preserved user row still marks the slot as taken, so no "
                       "canonical row is appended beside it");
        }
    }

    // ---- R1-19 (U-H4b): the downloader marker survives the real geometry ----
    // 4 MiB fixture under the PINNED filename: the sample is now a windowed
    // digest over [0,1MiB) + [2MiB,3MiB) + [3MiB,4MiB), not the whole-file hash,
    // so this leg exercises the geometry the 1.9 GB model actually uses.
    {
        std::error_code ec;
        constexpr size_t kBigBytes = 4u * 1024u * 1024u;
        const std::filesystem::path dir =
            std::filesystem::temp_directory_path(ec) / L"emebala_md_marker_big";
        std::filesystem::create_directories(dir, ec);
        const std::filesystem::path file = dir / emebalachat::ToUtf16(md::kModelFilename);
        {
            const std::vector<char> bytes(kBigBytes, 'A');
            std::ofstream out(file, std::ios::binary | std::ios::trunc);
            out.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
        }
        TEST_CHECK(md::WriteSha256OkMarker(file), "MD/R1-19: marker writes for a 4 MiB model");
        const std::filesystem::path marker =
            dir / (emebalachat::ToUtf16(md::kModelFilename) + L".sha256ok");
        auto read_marker = [&marker](std::string& hex, std::string& sample) {
            std::ifstream in(marker, std::ios::binary);
            long long epoch = 0;
            unsigned long long size = 0;
            return static_cast<bool>(in >> hex >> epoch >> size >> sample);
        };
        std::string hex_before;
        std::string sample_before;
        TEST_CHECK(read_marker(hex_before, sample_before) && hex_before == md::kModelSha256Pin &&
                       sample_before.size() == 64,
                   "MD/R1-19: the 4 MiB marker carries the pin and a 64-hex sample");
        std::string full_hex;
        TEST_CHECK(ComputeFileSha256(file, full_hex) && sample_before != full_hex,
                   "MD/R1-19: the sample is a windowed digest, NOT the whole-file hash");
        TEST_CHECK(VerifyModelSha256(file, dir),
                   "MD/R1-19: the engine verifier HITS the downloader's marker for a >2-window "
                   "file (writer and verifier share one geometry)");
        std::string hex_after;
        std::string sample_after;
        TEST_CHECK(read_marker(hex_after, sample_after) && hex_after == hex_before &&
                       sample_after == sample_before,
                   "MD/R1-19: the hit path did not rewrite the marker");
        // Same-size, same-mtime swap that changes ONLY the middle window: the
        // content gate (not the mtime check) must reject it, and the pinned name
        // then fails closed.
        const auto big_mtime = std::filesystem::last_write_time(file, ec);
        {
            std::fstream io(file, std::ios::binary | std::ios::in | std::ios::out);
            io.seekp(static_cast<std::streamoff>(kBigBytes / 2 + 4096));
            io.put('Z');
        }
        std::filesystem::last_write_time(file, big_mtime, ec);
        TEST_CHECK(!ec, "MD/R1-19: the swapped file's mtime was restored (size+mtime identical)");
        TEST_CHECK(!VerifyModelSha256(file, dir),
                   "MD/R1-19: a mutation inside the middle window re-hashes and fails closed on "
                   "the pinned name (the marker cannot launder a same-size swap)");
        std::filesystem::remove_all(dir, ec);
    }

    // ---- new StringIds: non-empty + placeholders in all 37 locales ----------
    {
        const UiLocale initial = I18n::GetCurrentLocale();
        int ok = 0;
        for (const auto& entry : GetSupportedUiLocales()) {
            I18n::SetLocale(entry.locale);
            bool all = true;
            for (int id = static_cast<int>(StringId::ModelDlCaption);
                 id <= static_cast<int>(StringId::ModelDlDiskSpace); ++id) {
                if (I18n::Get(static_cast<StringId>(id)).empty()) all = false;
            }
            if (I18n::Get(StringId::ModelDlConsentBody).find(L"{s}") == std::wstring::npos) all = false;
            if (I18n::Get(StringId::ModelDlDiskSpace).find(L"{s}") == std::wstring::npos) all = false;
            if (all) ++ok;
        }
        TEST_CHECK(ok == static_cast<int>(GetSupportedUiLocales().size()),
                   "MD: all 9 model-download strings non-empty (+tokens) in every locale the selector exposes (count derived from GetSupportedUiLocales)");
        I18n::SetLocale(UiLocale::English);
        TEST_CHECK(I18n::Get(StringId::ModelDlConsentBody).find(L"{s}") != std::wstring::npos,
                   "MD: en consent body keeps the {s} size token");
        I18n::SetLocale(initial);
    }

    // ---- 261203_0001 MT3 phase 5b (U5b-i18n): MT3 display identity + the
    // legacy-upgrade consent pair (DoD 1/2/3) --------------------------------
    {
        const UiLocale initial = I18n::GetCurrentLocale();
        const auto& locales = GetSupportedUiLocales();
        TEST_CHECK(static_cast<int>(locales.size()) == AuthoredUiLocaleCount(),
                   "U5b-i18n: every authored UI locale joins the coverage walk");

        // (a) the two new ids across all 89 tables: non-empty + placeholder and
        //     license contract.
        int body_ok = 0, note_ok = 0;
        for (const UiLocaleEntry& entry : locales) {
            I18n::SetLocale(entry.locale);
            const std::wstring body = I18n::Get(StringId::ModelDlUpgradeBody);
            const std::wstring note = I18n::Get(StringId::ModelDlUpgradeNote);
            if (!body.empty() && body.find(L"{o}") != std::wstring::npos &&
                body.find(L"{n}") != std::wstring::npos &&
                body.find(L"{s}") != std::wstring::npos) {
                ++body_ok;
            }
            if (!note.empty() && note.find(L"Apache-2.0") != std::wstring::npos &&
                note.find(L"huggingface.co") != std::wstring::npos) {
                ++note_ok;
            }
        }
        TEST_CHECK(body_ok == static_cast<int>(locales.size()),
                   "U5b-i18n: ModelDlUpgradeBody resolves with {o}/{n}/{s} in all 89 tables");
        TEST_CHECK(note_ok == static_cast<int>(locales.size()),
                   "U5b-i18n: ModelDlUpgradeNote carries the Apache-2.0 + network note in all 89 tables");

        // (b) the authored Korean and English copies verbatim, and the
        //     no-model consent wording retained (DoD 2).
        I18n::SetLocale(UiLocale::English);
        TEST_CHECK(I18n::Get(StringId::ModelDlUpgradeBody) ==
                       L"Replace the installed built-in model {o} with {n}? (about {s} network download)",
                   "U5b-i18n: the English upgrade body is the authored copy");
        TEST_CHECK(I18n::Get(StringId::ModelDlUpgradeNote) ==
                       L"Downloading connects to huggingface.co. Hy-MT3 is provided "
                       L"under the Apache-2.0 license.",
                   "U5b-i18n: the English upgrade note is the authored copy");
        TEST_CHECK(I18n::Get(StringId::ModelDlConsentBody) ==
                       L"The built-in translation model is not installed. Download it "
                       L"now? (about {s})",
                   "U5b-i18n: the no-model consent body is retained verbatim");
        TEST_CHECK(I18n::Get(StringId::ModelDlPrivacy) ==
                       L"Downloading connects to huggingface.co.",
                   "U5b-i18n: the no-model privacy line is retained verbatim");
        I18n::SetLocale(UiLocale::Korean);
        TEST_CHECK(I18n::Get(StringId::ModelDlUpgradeBody) ==
                       L"설치된 내장 모델 {o}을(를) {n}(으)로 교체하시겠습니까? "
                       L"(네트워크 다운로드 약 {s})",
                   "U5b-i18n: the Korean upgrade body is the authored copy");
        TEST_CHECK(I18n::Get(StringId::ModelDlUpgradeNote) ==
                       L"다운로드 시 huggingface.co에 연결됩니다. Hy-MT3는 Apache-2.0 "
                       L"라이선스로 제공됩니다.",
                   "U5b-i18n: the Korean upgrade note is the authored copy");

        // (c) DoD 1 (M1-10 re-pin): the built-in menu names the FAMILY-generic
        //     stem "Hy-MT 1.8B" in all 89 tables - never a Hy-MT2/Hy-MT3
        //     version claim - so the label stays truthful when the legacy
        //     built-in serves; the user_gguf quality copy names the Hy-MT
        //     family, never MT2.
        int menu_ok = 0, ug_ok = 0;
        for (const UiLocaleEntry& entry : locales) {
            I18n::SetLocale(entry.locale);
            const std::wstring menu = I18n::Get(StringId::MenuEngineLocal);
            const std::wstring ug = I18n::Get(StringId::UserGgufQualityBody);
            if (menu.find(L"Hy-MT 1.8B") != std::wstring::npos &&
                menu.find(L"Hy-MT2") == std::wstring::npos &&
                menu.find(L"Hy-MT3") == std::wstring::npos) {
                ++menu_ok;
            }
            if (ug.find(L"Hy-MT") != std::wstring::npos &&
                ug.find(L"Hy-MT2") == std::wstring::npos) {
                ++ug_ok;
            }
        }
        TEST_CHECK(menu_ok == static_cast<int>(locales.size()),
                   "M1-10: menu_engine_local names the Hy-MT 1.8B family stem (never Hy-MT2/Hy-MT3) in all 89 tables");
        TEST_CHECK(ug_ok == static_cast<int>(locales.size()),
                   "U5b-i18n: user_gguf_quality_body refers to the Hy-MT family (never MT2) in all 89 tables");
        I18n::SetLocale(initial); // suite-state hygiene

        // (d) source wiring: 88 designators per new field, one Get() case each,
        //     and the English positional tail order (the AUTO chip still closes).
        const char* prefixes[] = {"", "../", "../../"};
        auto read_src = [&](const char* rel) {
            std::string out;
            for (const char* pre : prefixes) {
                std::ifstream in((std::string(pre) + rel).c_str(), std::ios::binary);
                if (in) {
                    out.assign((std::istreambuf_iterator<char>(in)),
                               std::istreambuf_iterator<char>());
                    break;
                }
            }
            return out;
        };
        auto count_sub = [](const std::string& hay, const std::string& needle) {
            std::size_t n = 0;
            for (std::size_t at = hay.find(needle); at != std::string::npos;
                 at = hay.find(needle, at + 1)) {
                ++n;
            }
            return n;
        };
        const std::string i18n_src = read_src("src/i18n.cpp");
        TEST_CHECK(!i18n_src.empty(), "U5b-i18n: src/i18n.cpp resolves for the wiring pins");
        if (!i18n_src.empty()) {
            TEST_CHECK(count_sub(i18n_src, "    .model_dl_upgrade_body = ") == 88 &&
                           count_sub(i18n_src, "    .model_dl_upgrade_note = ") == 88,
                       "U5b-i18n: both new fields are designated in all 88 designated tables "
                       "(the positional English one excepted)");
            TEST_CHECK(count_sub(i18n_src, "case StringId::ModelDlUpgradeBody:") == 1 &&
                           count_sub(i18n_src, "case StringId::ModelDlUpgradeNote:") == 1,
                       "U5b-i18n: the Get() switch carries exactly one case per new id");
            const std::string en_tail =
                "    L\"Replace the installed built-in model {o} with {n}? (about {s} network download)\",\n"
                "    L\"Downloading connects to huggingface.co. Hy-MT3 is provided under the Apache-2.0 license.\",\n"
                "    // 261203_0001 SP-3a: slots 302..323, before the AUTO chip closer.\n"
                "    L\"Custom instructions\",\n"
                "    L\"Custom instructions…\",\n"
                "    L\"Scope\",\n"
                "    L\"Common default\",\n"
                "    L\"OpenAI\",\n"
                "    L\"Local (Hy-MT)\",\n"
                "    L\"User .gguf\",\n"
                "    L\"Mode\",\n"
                "    L\"Apply\",\n"
                "    L\"Custom\",\n"
                "    L\"Empty (send none)\",\n"
                "    L\"Built-in default\",\n"
                "    L\"Load default\",\n"
                "    L\"Custom prompt\",\n"
                "    L\"Use {source} and {target} for the language names.\",\n"
                "    L\"This text and preset text are stored in plain text in config.json and, once applied, are sent to the selected engine/provider with every request. Do not enter passwords, API keys, or other secrets.\",\n"
                "    L\"{n} / 4000\",\n"
                "    L\"Reset to auto-apply\",\n"
                "    L\"Apply\",\n"
                "    L\"Effective source: {s}\",\n"
                "    L\"The prompt exceeds 4000 characters. Shorten it before applying.\",\n"
                "    L\"Custom instructions saved.\",\n"
                "    L\"Custom instructions could not be saved. No prompt changes were kept. Check the config file and try again.\",\n"
                "    L\"The saved prompt exceeds 4000 characters. This editor shows the full length; only up to 4000 characters can be edited or applied.\",\n"
                "    // 261204 SP1-09: the legacy/no-capability host notice body (positional,\n"
                "    // same MSVC C7556 rule as every other tail block; the AUTO chip stays\n"
                "    // this table's LAST initializer per the P9b-3 U5 tail pin).\n"
                "    L\"The connected engine host may not support custom system prompts (engine 0.10.14 or later is required), so this prompt may not be applied.\",\n"
                "    // 261205_0002 (designer heart-links): the heart button's support-link\n"
                "    // caption/tooltip (positional, same MSVC C7556 rule as every other tail\n"
                "    // block; the AUTO chip stays this table's LAST initializer per the\n"
                "    // P9b-3 U5 tail pin). Fix round 2 R2-04 discloses Gumroad at the affordance.\n"
                "    L\"Support on Gumroad\",\n"
                "    // 261205_0002 (Option A S4/S7 hub system-prompt editor v2): slots\n"
                "    // 305..331, before the AUTO chip closer (positional, same MSVC C7556 rule\n"
                "    // as every other tail block; the AUTO chip stays this table's LAST\n"
                "    // initializer per the P9b-3 U5 tail pin).\n"
                "    L\"Built-in default (read-only)\",\n"
                "    L\"Currently effective (saved)\",\n"
                "    L\"No additional system prompt - the translation instruction is part of the user message:\",\n"
                "    L\"No system prompt\",\n"
                "    L\"Profile \\\"{n}\\\"\",\n"
                "    L\"* Unsaved draft - press Apply to save\",\n"
                "    L\"This setting does not apply to Google Translate.\",\n"
                "    L\"Built-in default (no system prompt)\",\n"
                "    L\"Apply: leave this field blank to use the prompt order shown here (OpenAI: profile → OpenAI → common → built-in / Local & GGUF: this scope → common → none).\",\n"
                "    L\"The saved custom instructions value in the config file is invalid. Choose a mode to repair it.\",\n"
                "    L\"Config error\",\n"
                "    L\"An empty prompt was saved as 'Empty (send none)'.\",\n"
                "    L\"Presets (shared by all scopes)\",\n"
                "    L\"Load {n}\",\n"
                "    L\"Save {n}\",\n"
                "    L\"Clear {n}\",\n"
                "    L\"[empty]\",\n"
                "    L\"Preset {i} - name: {n}\",\n"
                "    L\"Loaded from preset {n}\",\n"
                "    L\"Modified from preset {n}\",\n"
                "    L\"No preset used\",\n"
                "    L\"Overwrite preset {n} with the current editor text?\",\n"
                "    L\"Could not save preset {n}. The previous contents were restored.\",\n"
                "    L\"Saved to preset {n}.\",\n"
                "    L\"Cleared preset {n}.\",\n"
                "    L\"Custom instructions: {s}\",\n"
                "    L\"Preset {n}\",\n"
                "    // 261205_0002 S6 (Option A model identity): the served-model line's\n"
                "    // unavailable label (positional, same MSVC C7556 rule as every other tail\n"
                "    // block; the AUTO chip stays this table's LAST initializer per the\n"
                "    // P9b-3 U5 tail pin).\n"
                "    L\"Local model unavailable\",\n"
                "    // 261206_0001 (Wave 1C, local model version & system-prompt UI v3): slots\n"
                "    // 333..352, before the AUTO chip closer (positional, same MSVC C7556 rule\n"
                "    // as every other tail block; the AUTO chip stays this table's LAST\n"
                "    // initializer per the P9b-3 U5 tail pin).\n"
                "    L\"Local model status unknown\",\n"
                "    L\"Built-in translate model (version unknown)\",\n"
                "    L\"Edit\",\n"
                "    L\"Active status & defaults\",\n"
                "    L\"Preset:\",\n"
                "    L\"Load\",\n"
                "    L\"Save\",\n"
                "    L\"Clear\",\n"
                "    L\"(Unnamed)\",\n"
                "    L\"Save/Clear writes immediately; Load stages a Custom draft until Apply.\",\n"
                "    L\"Apply: uses the next prompt in the scope order.\",\n"
                "    L\"Sends your custom instruction on every request, with {source}/{target} expanded.\",\n"
                "    L\"Sends no system prompt and overrides parent scopes.\",\n"
                "    L\"Uses this engine's built-in default.\",\n"
                "    L\"Saved override is invalid. Choose a valid mode above to repair before saving.\",\n"
                "    L\"Built-in schematic, official reference & rules\",\n"
                "    L\"[Explanatory schematic - not a stored custom prompt or literal wire text]\",\n"
                "    L\"Official Hy-MT3 reference (user-message instruction, not a default system prompt):\",\n"
                "    L\"User GGUF follows each model's chat template or raw completion format (no universal Hy-MT default). Models without a system role or in raw completion mode may ignore a custom system prompt even on a current host.\",\n"
                "    L\"Close\",\n"
                "    // 261226_0001 Wave 0.2 Unit C: slots 353..360, before the AUTO chip closer\n"
                "    // (positional, same MSVC C7556 rule as every other tail block; the AUTO\n"
                "    // chip stays this table's LAST initializer per the P9b-3 U5 tail pin).\n"
                "    L\"Already in the target language\",\n"
                "    L\"Link or number skipped\",\n"
                "    L\"Script mismatch\",\n"
                "    L\"Local\",\n"
                "    L\"Shift+click: copy original + translation\",\n"
                "    L\"Try it here\",\n"
                "    L\"Type Korean here and press Enter\",\n"
                "    L\"Some parameters were excluded for this model\",\n"
                "    L\"Features & Prompts\",\n"
                "    L\"Account & Privacy\",\n"
                "    L\"Auto (local first, cloud fallback)\",\n"
                       "    // 261226_0001 Wave 2 Unit E: slots 364..387, before the AUTO chip closer\n"
                       "    // (positional, same MSVC C7556 rule as every other tail block; the AUTO\n"
                       "    // chip stays this table's LAST initializer per the P9b-3 U5 tail pin).\n"
                       "    L\"Show the Explain button on the drag bar\",\n"
                       "    L\"Translate\",\n"
                       "    L\"Explain\",\n"
                       "    L\"Explain\",\n"
                       "    L\"Selected text\",\n"
                       "    L\"Generating an explanation...\",\n"
                       "    L\"Simpler\",\n"
                       "    L\"Detailed\",\n"
                       "    L\"View translation\",\n"
                       "    L\"Cancel\",\n"
                       "    L\"Explanation cancelled.\",\n"
                       "    L\"Could not create an explanation.\",\n"
                       "    L\"The current engine cannot explain text.\",\n"
                       "    L\"OpenAI-compatible settings...\",\n"
                       "    L\"Explain with {p}\",\n"
                       "    L\"This explanation depends on the host's explain_v1 support.\",\n"
                       "    L\"The input was trimmed to 4,000 characters.\",\n"
                       "    L\"There is nothing to explain.\",\n"
                       "    L\"The selected text will be sent to the configured OpenAI-compatible endpoint.\",\n"
                       "    L\"Explain sends the selected text to {p}. Continue?\",\n"
                       "    L\"The selected text may contain a secret, key, or password.\",\n"
                       "    L\"Plain\",\n"
                       "    L\"Summary\",\n"
                       "    L\"Context\",\n"
                "    // 261226_0001 Wave 3 Unit F (T3-Auth): slots 389..417, before the AUTO\n"
                "    // chip closer (positional, same MSVC C7556 rule as every other tail\n"
                "    // block; the AUTO chip stays this table's LAST initializer).\n"
                "    L\"Account sign-in is not available yet.\",\n"
                "    L\"Signed in as {e}\",\n"
                "    L\"Sign in / Create account…\",\n"
                "    L\"Sign out\",\n"
                "    L\"Edit profile or delete your account in Emebala Reader.\",\n"
                "    L\"Emebala Account\",\n"
                "    L\"Sign in\",\n"
                "    L\"Create account\",\n"
                "    L\"Forgot password?\",\n"
                "    L\"Waiting for Google…\",\n"
                "    L\"Email\",\n"
                "    L\"Password\",\n"
                "    L\"Show password\",\n"
                "    L\"{n}/256\",\n"
                "    L\"I am 16 or older\",\n"
                "    L\"I accept the Terms of Service\",\n"
                "    L\"I accept the Privacy Policy\",\n"
                "    L\"15–256 characters (up to 1024 bytes)\",\n"
                "    L\"Continue with Google\",\n"
                "    L\"Continue\",\n"
                "    L\"If the address is valid, we sent an email. Check your inbox.\",\n"
                "    L\"Email or password is incorrect.\",\n"
                "    L\"That email is already registered.\",\n"
                "    L\"Too many attempts. Wait a moment and try again.\",\n"
                "    L\"Could not reach the account service. Check your connection and try again.\",\n"
                "    L\"Your consent is required to create the account. Please try again.\",\n"
                "    L\"An unverified account already exists for this email. Sign in with email to verify it.\",\n"
                "    L\"This account has been locked.\",\n"
                "    L\"Something went wrong. Please try again.\",\n"
                "    L\"If the address is valid, we sent a reset link. It is valid for 30 minutes.\",\n"
                "    // 261226_0001 Wave 4a Unit G (T4a telemetry): slots 418..434, before the\n"
                "    // AUTO chip closer (positional, same MSVC C7556 rule as every other tail\n"
                "    // block; the AUTO chip stays this table's LAST initializer).\n"
                "    L\"Optional anonymous usage statistics\",\n"
                "    L\"This app can optionally send one anonymous usage summary once per UTC day. It is off by default, and nothing is sent unless you enable it.\\n\"\n"
                "    L\"\\n\"\n"
                "    L\"The summary contains only app version, OS family (Win10/11), engine mode, provider class, official model or GGUF size tier, GPU mode, and UTC date. It never includes translation text or personal information.\\n\"\n"
                "    L\"\\n\"\n"
                "    L\"Why this data is collected:\\n\"\n"
                "    L\"- We prioritize fixes and prompt tuning for the engines and model families people actually use.\\n\"\n"
                "    L\"- We improve GPU/CPU acceleration heuristics for real-world hardware.\\n\"\n"
                "    L\"\\n\"\n"
                "    L\"What is never collected or stored:\\n\"\n"
                "    L\"- Typed or translated text, clipboard content, window titles, prompts, or presets\\n\"\n"
                "    L\"- API keys, personal .gguf filenames/paths, private server URLs, or custom model names\\n\"\n"
                "    L\"- Name, email, Emebala account ID, device ID, or language pairs\\n\"\n"
                "    L\"- Your IP address is never logged, hashed, or stored (used transiently by Cloudflare only for HTTPS delivery and rate limiting)\\n\"\n"
                "    L\"\\n\"\n"
                "    L\"Saying no changes nothing - every feature stays 100% identical and free forever. We will not ask again unless the data schema changes, and you can inspect the exact JSON or change this anytime under Settings -> Account & Privacy.\",\n"
                "    L\"Preview exact JSON packet\\u2026\",\n"
                "    L\"Inspect source on GitHub\",\n"
                "    L\"Privacy Policy\",\n"
                "    L\"Share Anonymous Stats\",\n"
                "    L\"Don't Share\",\n"
                "    L\"Processor & transfer: Cloudflare, Inc. (US/global edge) \\u00B7 Timing/method: max 1 HTTPS POST per UTC day after opt-in \\u00B7 Retention: Workers Analytics Engine records an event timestamp, automatically purged after 3 months (no IP, User-Agent, or identifier stored) \\u00B7 Withdraw: choose Don't share anytime under Settings -> Account & Privacy \\u00B7 Contact: teamsunplaza@gmail.com\",\n"
                "    L\"Sent at most once per UTC day to a separate unauthenticated endpoint - never linked to any Emebala account.\",\n"
                "    L\"Anonymous usage stats\",\n"
                "    L\"Share anonymous usage stats (optional \\u00B7 off by default)\",\n"
                "    L\"Don't share\",\n"
                "    L\"Sends only app version, OS family (Win10/11), engine mode, provider class, official model/GGUF size tier, GPU mode, and UTC date once per day; never text, keys, filenames, account IDs, or stored IPs. Processor & cross-border transfer: Cloudflare, Inc. (US/global edge). Retention: Workers Analytics Engine records an event timestamp, automatically purged after 3 months. Contact: teamsunplaza@gmail.com. Withdraw: choose Don't share anytime here; turning it off cancels an in-flight request immediately.\",\n"
                "    L\"Preview Exact JSON\\u2026\",\n"
                "    L\"Last sent: Never\",\n"
                "    L\"Last sent: {d} (UTC)\",\n"
                "    L\"Exact JSON to be sent\",\n"
                "    // 261226_0001 FIX-1 F1 (v0.10.14): slots 435..436, before the AUTO chip\n"
                "    // closer (positional, same MSVC C7556 rule as every other tail block; the\n"
                "    // AUTO chip stays this table's LAST initializer).\n"
                "    L\"Try every feature without signing up\",\n"
                "    L\"ID: {id}\\nPW: {pw}\",\n"
                "    // 261226_0001 F8 (v0.10.14): slots 437..443, before the AUTO chip closer\n"
                "    // (positional, same MSVC C7556 rule as every other tail block; the AUTO\n"
                "    // chip stays this table's LAST initializer).\n"
                "    L\"Connection\",\n"
                "    L\"Translate model\",\n"
                "    L\"Explain model\",\n"
                "    L\"Explain model\",\n"
                "    L\"Same as the translate model\",\n"
                "    L\"Leave empty to use the translate model. Explain only runs on this OpenAI endpoint.\",\n"
                "    L\"Parameters\",\n"
                "    L\"Translation prompts\",\n"
                "    L\"Explain prompts\",\n"
                "    L\"Choose the instruction that wins for translation. The preview shows what the active request sends.\",\n"
                "    L\"One instruction for every drag Explain request. It replaces the built-in mode prompt when nonempty.\",\n"
                "    L\"Resolution ladder\",\n"
                "    L\"Sent from: {s}\",\n"
                "    L\"Explain feature, single scope · sent with drag Explain\",\n"
                "    L\"Sends this instruction with every Explain request.\",\n"
                "    L\"Use the built-in mode instruction\",\n"
                "    L\"Plain text replaces the built-in instruction entirely. {source} and {target} stay literal.\",\n"
                "    L\"Inspect all presets\",\n"
                "    L\"Common\",\n"
                "    L\"OpenAI\",\n"
                "    L\"Local\",\n"
                "    L\"User GGUF\",\n"
                "    L\"Profile\",\n"
                "    L\"Common — the base instruction for every engine\",\n"
                "    L\"OpenAI — custom instructions for OpenAI requests\",\n"
                "    L\"Local — used for Hy-MT local translation\",\n"
                "    L\"User GGUF — carried in the model chat template\",\n"
                "    L\"Profile — takes priority for this OpenAI profile\",\n"
                "    // 261226_0001 fix5b: slots for the About tutorial-rewatch row label +\n"
                "    // hover hint (positional, ahead of the AUTO chip so it stays this\n"
                "    // table's LAST initializer — the P9b-3 U5 tail pin).\n"
                "    L\"Replay the interactive tutorial\",\n"
                "    L\"A 36-second, wordless animated tour\",\n"
                "    // 261227 5B: the About account-row caption + the hub Explain hotkey and\n"
                "    // fallback captions (positional, ahead of the AUTO chip so it stays this\n"
                "    // table's LAST initializer).\n"
                "    L\"Free account · Sync\",\n"
                "    L\"Allow OpenAI fallback\",\n"
                "    L\"Explain selection\",\n"
                "    // 261229_0003 B U8: the prompt provenance line, edit-as-custom, the clear\n"
                "    // Inherit label, the image-explain set, the vision line + action and the\n"
                "    // drag image mode (positional, ahead of the AUTO chip so it stays this\n"
                "    // table's LAST initializer).\n"
                "    L\"Currently sent text · source: {scope} ({mode})\",\n"
                "    L\"Edit as Custom\",\n"
                "    L\"Inherit (default)\",\n"
                "    L\"Explain this image?\",\n"
                "    L\"The image is sent only on confirm and is never logged; later images to the same provider are sent without asking again.\",\n"
                "    L\"Explain image\",\n"
                "    L\"(image)\",\n"
                "    L\"Image explanations need a vision-capable model\",\n"
                "    L\"Open explain model settings\",\n"
                "    L\"Image explain\",\n"
                "    L\"No system prompt is sent\",\n"
                "    L\"Screen region image explanation\\n\"\n"
                "    L\"Send the selected screen region image to the explain model. Continue?\",\n"
                "    L\"Manage account page…\",\n"
                "    L\"Could not open the account page. Please try again in a moment.\",\n"
                "    L\"Sign in to use this feature.\",\n"
                "    L\"To use every feature without an account, type the shared support account (ID/PW) shown in the sign-in window.\",\n"
                "    L\"Could not verify vision support\",\n"
                "    L\"Could not confirm whether this model supports vision (images). \"\n"
                "    L\"Trust this model as a vision model and send the image?\",\n"
                "    L\"Trust as vision model\",\n"
                "    L\"This engine has no system-role slot. A saved custom instruction is sent as part of the user message, before the official instruction below; hosts older than the custom_prompt_v1 capability ignore it.\",\n"
                "    L\"<text to translate>\",\n"
                "    L\"Image translate\",\n"
                "    L\"Auto - local for supported languages, cloud for the rest\",\n};";
            TEST_CHECK(i18n_src.find(en_tail) != std::string::npos,
                       "U5b-i18n: the English positional table carries the pair ahead of the "
                       "AUTO chip closer (a dropped tail would still compile via the default)");
        }

        // (e) behavior pins for the three dialog branches (DoD 2): the
        //     upgrade-eligible state (legacy MT2 present + canonical MT3
        //     absent) asks the replacement question; the no-model and the
        //     already-installed states keep the historical consent.
        const std::string dlg_src = read_src("src/ui/model_download_dialog.cpp");
        TEST_CHECK(!dlg_src.empty(),
                   "U5b-i18n: model_download_dialog.cpp resolves for the branch pins");
        if (!dlg_src.empty()) {
            TEST_CHECK(dlg_src.find("MdLegacyModelFilePresent() && "
                                    "!modeldownloader::ModelFilePresent()") !=
                           std::string::npos,
                       "U5b-i18n: the upgrade branch is gated on legacy-present AND "
                       "canonical-absent (decline keeps MT2 because no file is touched)");
            const std::size_t upg_at = dlg_src.find("StringId::ModelDlUpgradeBody");
            const std::size_t cons_at = dlg_src.find("StringId::ModelDlConsentBody");
            TEST_CHECK(upg_at != std::string::npos && cons_at != std::string::npos &&
                           upg_at < cons_at,
                       "U5b-i18n: the replacement arm precedes the retained no-model consent arm");
            TEST_CHECK(dlg_src.find("StringId::ModelDlUpgradeNote") != std::string::npos &&
                           dlg_src.find("StringId::ModelDlPrivacy") != std::string::npos,
                       "U5b-i18n: the note arm pairs ModelDlUpgradeNote with the retained "
                       "ModelDlPrivacy (no-model/valid-MT3 wording untouched)");
            TEST_CHECK(dlg_src.find("MdReplace(body, L\"{o}\"") != std::string::npos &&
                           dlg_src.find("MdReplace(body, L\"{n}\"") != std::string::npos &&
                           dlg_src.find("MdReplace(body, L\"{s}\"") != std::string::npos,
                       "U5b-i18n: the upgrade body substitutes {o} old stem, {n} new stem "
                       "and {s} size (the ~1.91 GB / 1820 MB payload)");
            TEST_CHECK(dlg_src.find("MdLegacyModelFilePresent") != std::string::npos &&
                           dlg_src.find("kLegacyModelFilename") != std::string::npos &&
                           dlg_src.find("MdModelStem") != std::string::npos,
                       "U5b-i18n: the old/new names come from the pinned downloader "
                       "filenames, never a second literal");
        }
    }

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] REQ-MD model download logic passed." << std::endl;
    } else {
        std::cout << "[FAIL] REQ-MD model download logic: "
                  << (g_failed_count - failures_before) << " check(s) failed." << std::endl;
    }
}

// ---------------------------------------------------------------------------
// Delta re-review fixes (session 260930_0004 second pass): D-01/N1 (retry
// std::terminate), D-02 (dead zone retry + empty-rect hit test), D-03/D-04
// (stale count/comment pins). Structural pins read the production sources;
// the IsPointInRect empty-rect rule is a functional pin (linked helper).
// ---------------------------------------------------------------------------

void TestDeltaRereviewFixes() {
    std::cout << "[RUN] Testing delta re-review D-01/D-02 fixes..." << std::endl;
    const int failures_before = g_failed_count;

    // ---- D-02 functional: empty rects never hit (shared hit-test helper) ---
    {
        using emebalachat::IsPointInRect;
        const D2D1_RECT_F empty_rect = D2D1::RectF(0.0f, 0.0f, 0.0f, 0.0f);
        TEST_CHECK(!IsPointInRect(empty_rect, 0.0f, 0.0f),
                   "D-02: the (0,0) degenerate corner of an EMPTY rect is not a hit");
        const D2D1_RECT_F real = D2D1::RectF(10.0f, 10.0f, 50.0f, 40.0f);
        TEST_CHECK(IsPointInRect(real, 10.0f, 10.0f) && IsPointInRect(real, 50.0f, 40.0f),
                   "D-02: real rects keep the inclusive boundary contract");
        TEST_CHECK(!IsPointInRect(real, 9.9f, 25.0f) && !IsPointInRect(real, 25.0f, 41.0f),
                   "D-02: outside stays outside");
    }

    // ---- D-01 structural: join BEFORE re-creating the worker ----------------
    {
        std::string dlg;
        const char* prefixes[] = {"", "../", "../../"};
        for (const char* pre : prefixes) {
            std::ifstream in((std::string(pre) + "src/ui/model_download_dialog.cpp").c_str(),
                             std::ios::binary);
            if (in) {
                dlg.assign((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
                break;
            }
        }
        TEST_CHECK(!dlg.empty(), "D-01: model_download_dialog.cpp resolvable for the pin");
        if (!dlg.empty()) {
            const size_t join_pos = dlg.find("if (st->worker.joinable())");
            const size_t spawn_pos = dlg.find("st->worker = std::thread(");
            TEST_CHECK(join_pos != std::string::npos && spawn_pos != std::string::npos &&
                           join_pos < spawn_pos,
                       "D-01/N1: the Retry/download path joins the prior worker BEFORE assigning a new std::thread (no terminate)");
            TEST_CHECK(dlg.find("worker.detach()") == std::string::npos,
                       "D-01: no detach anywhere — one owner discipline (join only)");
            // The single-dialog-exit join still exists (OfferModelDownload).
            const size_t exit_join = dlg.find("st.worker.join()");
            TEST_CHECK(exit_join != std::string::npos,
                       "D-01: the dialog-exit join remains (retry join + exit join, no detach)");
        }
    }

    // ---- D-02 structural: the footer owns update_check_rect_ only in Idle ---
    {
        std::string abt;
        const char* prefixes[] = {"", "../", "../../"};
        for (const char* pre : prefixes) {
            std::ifstream in((std::string(pre) + "src/ui/about_window.cpp").c_str(),
                             std::ios::binary);
            if (in) {
                abt.assign((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
                break;
            }
        }
        TEST_CHECK(!abt.empty(), "D-02: about_window.cpp resolvable for the pin");
        if (!abt.empty()) {
            TEST_CHECK(abt.find("if (upd_w > 0.0f) {\n            update_check_rect_ =") !=
                           std::string::npos,
                       "D-02: the footer assigns update_check_rect_ only when it owns the affordance (Idle pill)");
            // The zone retry states still set the rect (Snoozed block anchor).
            TEST_CHECK(abt.find("update_check_rect_ = plan_button(check_label, cx, top + 38.0f);") !=
                           std::string::npos,
                       "D-02: the zone retry states still compute their live hit rect");
        }
    }

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] Delta re-review D-01/D-02 fixes passed." << std::endl;
    } else {
        std::cout << "[FAIL] Delta re-review fixes: "
                  << (g_failed_count - failures_before) << " check(s) failed." << std::endl;
    }
}
