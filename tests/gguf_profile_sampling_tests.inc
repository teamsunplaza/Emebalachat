// 261128_0001 (T15, sampling-ui-ux v0.10.11): per-model SamplingProfile
// activation tests for the engine host's job-sampling resolution
// (engine_host_registry.hpp ResolveProfileSampling + the two host_main.cpp
// stamp sites). Included directly by tests/run_tests.cpp after the harness
// macros exist. All documents are in-memory fixtures — no machine state is
// touched. Proves the three contract rows:
//   (a) a valid profile on the SELECTED user model actually resolves
//       (chat job, origin=="user");
//   (b) the built-in Hy-MT2 stays on the client policy even though the
//       catalog ships it a full "default" profile;
//   (c) missing / invalid profiles and sibling clients fall back to the
//       client policy (nullopt = the caller's policy stamp stands).

void TestGgufProfileSampling() {
    std::cout << "[RUN] Testing GGUF per-model SamplingProfile activation "
                 "(261128_0001 T15)..."
              << std::endl;
    const int failures_before = g_failed_count;
    namespace ehr = emebalachat::engine_host_registry;

    // ---- 1. user model + full usable profile + chat -> profile wins ----
    {
        const char* doc =
            "{\"schema_version\":1,\"models\":["
            "{\"id\":\"user-plamo\",\"family\":\"ggml-translate\",\"files\":[\"plamo.gguf\"],"
            " \"origin\":\"user\","
            " \"profiles\":{\"default\":{\"temperature\":0.7,\"top_p\":0.85,"
            "\"top_k\":40,\"rep_pen\":1.05}},\"lang_pairs\":[]},"
            "{\"id\":\"hy-mt2-1.8b-q8\",\"family\":\"ggml-translate\","
            "\"files\":[\"Hy-MT2-1.8B-Q8_0.gguf\"],\"capabilities\":[\"translate\"],"
            " \"origin\":\"bundled\","
            " \"profiles\":{\"default\":{\"temperature\":0.0,\"top_p\":0.6,"
            "\"top_k\":20,\"rep_pen\":1.0}},\"lang_pairs\":[\"*\"]}"
            "]}";
        const auto r = ehr::ParseRegistryJson(doc);
        TEST_CHECK(r.status == ehr::LoadStatus::Ok, "T15: fixture registry parses");
        const ehr::ModelEntry* user = r.registry.FindModel("user-plamo");
        const ehr::ModelEntry* bundled = r.registry.FindModel("hy-mt2-1.8b-q8");
        TEST_CHECK(user != nullptr && bundled != nullptr, "T15: both fixture models resolve");

        // (a) the selected USER model's profile overrides the chat policy.
        const auto prof = ehr::ResolveProfileSampling(user, true);
        TEST_CHECK(prof.has_value(), "T15: user model + chat engages the profile");
        if (prof) {
            TEST_CHECK(prof->temperature == 0.7f, "T15: profile temperature wins");
            TEST_CHECK(prof->top_p == 0.85f, "T15: profile top_p wins");
            TEST_CHECK(prof->top_k == 40, "T15: profile top_k wins");
            TEST_CHECK(prof->rep_pen == 1.05f, "T15: profile rep_pen wins");
        }
        // (b) bundled Hy-MT2 stays on client policy even though the catalog
        // ships it a full "default" profile (the built-in single-knob rule).
        TEST_CHECK(!ehr::ResolveProfileSampling(bundled, true).has_value(),
                   "T15: bundled Hy-MT2 never leaves the client-policy plane");
        // (c) sibling clients (Listener/Reader) never get the profile.
        TEST_CHECK(!ehr::ResolveProfileSampling(user, false).has_value(),
                   "T15: a non-chat client keeps its own client policy");
        // (c) model absent from the registry -> no override.
        TEST_CHECK(!ehr::ResolveProfileSampling(nullptr, true).has_value(),
                   "T15: an unknown model falls back to client policy");
    }

    // ---- 2. missing profiles (the real current catalog shape) ----
    {
        // Exactly what user entries carry on this machine today: "profiles": {}.
        const char* empty_profiles =
            "{\"schema_version\":1,\"models\":["
            "{\"id\":\"user-milm\",\"family\":\"ggml-translate\",\"files\":[\"m.gguf\"],"
            " \"origin\":\"user\",\"profiles\":{},\"lang_pairs\":[]}]}";
        // And an entry that omits the profiles key entirely (parser clears it).
        const char* no_profiles_key =
            "{\"schema_version\":1,\"models\":["
            "{\"id\":\"user-milm\",\"family\":\"ggml-translate\",\"files\":[\"m.gguf\"],"
            " \"origin\":\"user\",\"lang_pairs\":[]}]}";
        for (const char* doc : {empty_profiles, no_profiles_key}) {
            const auto r = ehr::ParseRegistryJson(doc);
            TEST_CHECK(r.status == ehr::LoadStatus::Ok, "T15: no-profile fixture parses");
            const ehr::ModelEntry* m = r.registry.FindModel("user-milm");
            TEST_CHECK(m != nullptr, "T15: no-profile fixture model resolves");
            TEST_CHECK(!ehr::ResolveProfileSampling(m, true).has_value(),
                       "T15: a profile-less user model falls back to client policy");
        }
    }

    // ---- 3. invalid profiles -> fallback (never a partial apply) ----
    {
        // One document, one user model per out-of-range field. The parser
        // stores sampling values verbatim (no range check); the resolver is
        // the single validation point.
        const char* doc =
            "{\"schema_version\":1,\"models\":["
            "{\"id\":\"u-temp-hi\",\"family\":\"f\",\"files\":[\"a.gguf\"],\"origin\":\"user\","
            " \"profiles\":{\"default\":{\"temperature\":2.5}}},"
            "{\"id\":\"u-temp-lo\",\"family\":\"f\",\"files\":[\"b.gguf\"],\"origin\":\"user\","
            " \"profiles\":{\"default\":{\"temperature\":-0.1}}},"
            "{\"id\":\"u-topp-hi\",\"family\":\"f\",\"files\":[\"c.gguf\"],\"origin\":\"user\","
            " \"profiles\":{\"default\":{\"top_p\":1.5}}},"
            "{\"id\":\"u-topp-zero\",\"family\":\"f\",\"files\":[\"d.gguf\"],\"origin\":\"user\","
            " \"profiles\":{\"default\":{\"top_p\":0.0}}},"
            "{\"id\":\"u-topk-lo\",\"family\":\"f\",\"files\":[\"e.gguf\"],\"origin\":\"user\","
            " \"profiles\":{\"default\":{\"top_k\":-1}}},"
            "{\"id\":\"u-topk-hi\",\"family\":\"f\",\"files\":[\"f.gguf\"],\"origin\":\"user\","
            " \"profiles\":{\"default\":{\"top_k\":1001}}},"
            "{\"id\":\"u-reppen-lo\",\"family\":\"f\",\"files\":[\"g.gguf\"],\"origin\":\"user\","
            " \"profiles\":{\"default\":{\"rep_pen\":0.9}}},"
            "{\"id\":\"u-reppen-hi\",\"family\":\"f\",\"files\":[\"h.gguf\"],\"origin\":\"user\","
            " \"profiles\":{\"default\":{\"rep_pen\":2.1}}}"
            "]}";
        const auto r = ehr::ParseRegistryJson(doc);
        TEST_CHECK(r.status == ehr::LoadStatus::Ok, "T15: invalid-profile fixture parses");
        TEST_CHECK(r.registry.models.size() == 8, "T15: all 8 invalid fixtures kept");
        for (const auto& m : r.registry.models) {
            TEST_CHECK(!ehr::ResolveProfileSampling(&m, true).has_value(),
                       ("T15: out-of-range profile on " + m.id +
                        " falls back to client policy")
                           .c_str());
        }
    }

    // ---- 4. IsUsableProfileSampling: boundaries + non-finite ----
    {
        ehr::SamplingProfile p; // parser struct defaults: 0.0 / 1.0 / 0 / 1.0
        TEST_CHECK(ehr::IsUsableProfileSampling(p),
                   "T15: parser struct defaults are usable");
        p.temperature = 0.0;
        TEST_CHECK(ehr::IsUsableProfileSampling(p), "T15: temperature lower bound 0.0 ok");
        p.temperature = 2.0;
        TEST_CHECK(ehr::IsUsableProfileSampling(p), "T15: temperature upper bound 2.0 ok");
        p.temperature = std::nan("");
        TEST_CHECK(!ehr::IsUsableProfileSampling(p), "T15: NaN temperature rejected");
        p.temperature = -std::nan(""); // non-finite in the other direction
        TEST_CHECK(!ehr::IsUsableProfileSampling(p), "T15: -NaN temperature rejected");
        p.temperature = 0.5;
        p.top_p = 1.0;
        TEST_CHECK(ehr::IsUsableProfileSampling(p), "T15: top_p upper bound 1.0 ok");
        p.top_p = 0.0001;
        TEST_CHECK(ehr::IsUsableProfileSampling(p), "T15: small positive top_p ok");
        p.top_p = 0.0;
        TEST_CHECK(!ehr::IsUsableProfileSampling(p), "T15: top_p 0.0 rejected (exclusive)");
        p.top_p = 0.9;
        p.top_k = 0;
        TEST_CHECK(ehr::IsUsableProfileSampling(p), "T15: top_k lower bound 0 ok");
        p.top_k = 1000;
        TEST_CHECK(ehr::IsUsableProfileSampling(p), "T15: top_k upper bound 1000 ok");
        p.top_k = 1001;
        TEST_CHECK(!ehr::IsUsableProfileSampling(p), "T15: top_k 1001 rejected");
        p.top_k = 20;
        p.rep_pen = 1.0;
        TEST_CHECK(ehr::IsUsableProfileSampling(p), "T15: rep_pen lower bound 1.0 ok");
        p.rep_pen = 2.0;
        TEST_CHECK(ehr::IsUsableProfileSampling(p), "T15: rep_pen upper bound 2.0 ok");
        p.rep_pen = 0.999;
        TEST_CHECK(!ehr::IsUsableProfileSampling(p), "T15: rep_pen below 1.0 rejected");
    }

    // ---- 5. profile selection: "default" first, else lexicographic first ----
    {
        const char* doc =
            "{\"schema_version\":1,\"models\":["
            "{\"id\":\"u-pref\",\"family\":\"f\",\"files\":[\"a.gguf\"],\"origin\":\"user\","
            " \"profiles\":{\"aaa\":{\"temperature\":0.1},"
            "\"default\":{\"temperature\":0.2}}},"
            "{\"id\":\"u-only\",\"family\":\"f\",\"files\":[\"b.gguf\"],\"origin\":\"user\","
            " \"profiles\":{\"zebra\":{\"temperature\":0.3}}},"
            "{\"id\":\"u-lex\",\"family\":\"f\",\"files\":[\"c.gguf\"],\"origin\":\"user\","
            " \"profiles\":{\"beta\":{\"temperature\":0.4},\"alpha\":{\"temperature\":0.5}}}"
            "]}";
        const auto r = ehr::ParseRegistryJson(doc);
        TEST_CHECK(r.status == ehr::LoadStatus::Ok, "T15: selection fixture parses");
        const ehr::ModelEntry* pref = r.registry.FindModel("u-pref");
        const ehr::ModelEntry* only = r.registry.FindModel("u-only");
        const ehr::ModelEntry* lex = r.registry.FindModel("u-lex");
        TEST_CHECK(pref && only && lex, "T15: selection fixture models resolve");
        // "default" beats the lexicographically-earlier "aaa".
        const auto sp = ehr::ResolveProfileSampling(pref, true);
        TEST_CHECK(sp.has_value() && sp->temperature == 0.2f,
                   "T15: the 'default' profile wins over other names");
        // No "default": the lexicographically first key (std::map order).
        const auto so = ehr::ResolveProfileSampling(only, true);
        TEST_CHECK(so.has_value() && so->temperature == 0.3f,
                   "T15: a single non-default profile still resolves");
        const auto sl = ehr::ResolveProfileSampling(lex, true);
        TEST_CHECK(sl.has_value() && sl->temperature == 0.5f,
                   "T15: without 'default' the lexicographically first key wins");
        // Selection is visible through the pure picker too.
        TEST_CHECK(pref && ehr::SelectModelSamplingProfile(*pref) != nullptr &&
                       ehr::SelectModelSamplingProfile(*pref)->name == "default",
                   "T15: SelectModelSamplingProfile picks 'default'");
    }

    // ---- 6. sparse profile -> whole-object semantics (documented) ----
    {
        // The REQ-043 parser contract: absent keys keep the struct defaults
        // (0.0/1.0/0/1.0), so a sparse profile replaces ALL four numerics —
        // never a key-level merge with the client policy.
        const char* doc =
            "{\"schema_version\":1,\"models\":["
            "{\"id\":\"u-sparse\",\"family\":\"f\",\"files\":[\"a.gguf\"],\"origin\":\"user\","
            " \"profiles\":{\"default\":{\"temperature\":0.5}}}"
            "]}";
        const auto r = ehr::ParseRegistryJson(doc);
        TEST_CHECK(r.status == ehr::LoadStatus::Ok, "T15: sparse fixture parses");
        const auto sp = ehr::ResolveProfileSampling(r.registry.FindModel("u-sparse"), true);
        TEST_CHECK(sp.has_value(), "T15: a sparse profile still engages");
        if (sp) {
            TEST_CHECK(sp->temperature == 0.5f, "T15: sparse profile keeps its stated key");
            TEST_CHECK(sp->top_p == 1.0f && sp->top_k == 0 && sp->rep_pen == 1.0f,
                       "T15: absent keys carry the parser struct defaults (whole-object rule)");
        }
    }

    // ---- 7. the host stamp chain: policy first, profile overwrites ----
    {
        // Mirrors the host_main.cpp stamp order exactly: the REQ-CP T3
        // client-policy stamp lands first; ResolveProfileSampling's engaged
        // value overwrites it; nullopt leaves the policy stamp untouched.
        const char* doc =
            "{\"schema_version\":1,\"models\":["
            "{\"id\":\"user-plamo\",\"family\":\"ggml-translate\",\"files\":[\"p.gguf\"],"
            " \"origin\":\"user\","
            " \"profiles\":{\"default\":{\"temperature\":0.7,\"top_p\":0.85,"
            "\"top_k\":40,\"rep_pen\":1.05}}},"
            "{\"id\":\"hy-mt2-1.8b-q8\",\"family\":\"ggml-translate\","
            "\"files\":[\"h.gguf\"],\"origin\":\"bundled\","
            " \"profiles\":{\"default\":{\"temperature\":0.9,\"top_p\":0.99,"
            "\"top_k\":999,\"rep_pen\":1.9}}},"
            "{\"id\":\"u-bad\",\"family\":\"f\",\"files\":[\"b.gguf\"],\"origin\":\"user\","
            " \"profiles\":{\"default\":{\"temperature\":9.9}}}"
            "]}";
        const auto r = ehr::ParseRegistryJson(doc);
        TEST_CHECK(r.status == ehr::LoadStatus::Ok, "T15: chain fixture parses");

        // The policy tier (any resolved client policy — shape shown with the
        // shipped defaults; the source pins prove host_main stamps the real
        // job_policy/item_policy first).
        const ehr::ProfileSampling policy = {0.1f, 0.6f, 20, 1.0f};

        // Engaged: user model + chat -> profile values.
        ehr::ProfileSampling stamped = policy;
        if (const auto o = ehr::ResolveProfileSampling(r.registry.FindModel("user-plamo"), true)) {
            stamped = *o;
        }
        TEST_CHECK(stamped.temperature == 0.7f && stamped.top_p == 0.85f &&
                       stamped.top_k == 40 && stamped.rep_pen == 1.05f,
                   "T15: engaged chain stamps the profile over the policy");

        // Bundled: policy stamp stands (its catalog profile is never read).
        stamped = policy;
        if (const auto o =
                ehr::ResolveProfileSampling(r.registry.FindModel("hy-mt2-1.8b-q8"), true)) {
            stamped = *o;
        }
        TEST_CHECK(stamped.temperature == 0.1f && stamped.top_p == 0.6f &&
                       stamped.top_k == 20 && stamped.rep_pen == 1.0f,
                   "T15: bundled chain keeps the client-policy stamp");

        // Invalid profile: policy stamp stands.
        stamped = policy;
        if (const auto o = ehr::ResolveProfileSampling(r.registry.FindModel("u-bad"), true)) {
            stamped = *o;
        }
        TEST_CHECK(stamped.temperature == 0.1f && stamped.top_k == 20,
                   "T15: invalid-profile chain keeps the client-policy stamp");

        // Sibling client on the valid user model: policy stamp stands.
        stamped = policy;
        if (const auto o = ehr::ResolveProfileSampling(r.registry.FindModel("user-plamo"), false)) {
            stamped = *o;
        }
        TEST_CHECK(stamped.temperature == 0.1f && stamped.rep_pen == 1.0f,
                   "T15: sibling-client chain keeps the client-policy stamp");
    }

    // ---- 8. source pins: host_main.cpp wires the override at BOTH sites ----
    {
        const std::filesystem::path host_main = ResolveRepoFile(L"src\\host_main.cpp");
        TEST_CHECK(!host_main.empty(), "T15: host_main.cpp resolvable from the test CWD");
        if (!host_main.empty()) {
            std::ifstream in(host_main, std::ios::binary);
            const std::string src((std::istreambuf_iterator<char>(in)),
                                  std::istreambuf_iterator<char>());
            TEST_CHECK(!src.empty(), "T15: host_main.cpp readable");

            // The chat gate exists once and is shared with the legacy pin
            // fallback (RelayPinForClient) — routing and sampling cannot drift.
            TEST_CHECK(src.find("inline bool IsChatClient(") != std::string::npos,
                       "T15: host_main defines the shared chat-client gate");
            const size_t relay_pos = src.find("inline std::string RelayPinForClient");
            const size_t resolve_pos = src.find("inline std::string ResolveTranslatePin");
            TEST_CHECK(relay_pos != std::string::npos && resolve_pos > relay_pos,
                       "T15: RelayPinForClient precedes ResolveTranslatePin");
            if (relay_pos != std::string::npos && resolve_pos > relay_pos) {
                TEST_CHECK(src.substr(relay_pos, resolve_pos - relay_pos)
                                   .find("IsChatClient(client)") != std::string::npos,
                           "T15: RelayPinForClient rides the shared chat gate");
            }

            const size_t v1_pos = src.find("void DispatcherLoop(");
            const size_t v2_pos = src.find("void DispatcherV2Loop(");
            TEST_CHECK(v1_pos != std::string::npos && v2_pos != std::string::npos &&
                           v2_pos > v1_pos,
                       "T15: both dispatcher loop definitions present and ordered");
            const std::string v1 = src.substr(v1_pos, v2_pos - v1_pos);
            const std::string v2 = src.substr(v2_pos);

            // v1: the REQ-CP T3 policy stamp is RETAINED (precedence tier 2),
            // then the profile override engages on the resolved pin with the
            // shared chat gate, then the four numerics are overwritten.
            TEST_CHECK(v1.find("jm.sampling.temperature = job_policy.sampling.temperature") !=
                           std::string::npos,
                       "T15: v1 still stamps the client-policy temperature first");
            TEST_CHECK(v1.find("g_registry.FindModel(pin), IsChatClient(job.client)") !=
                           std::string::npos,
                       "T15: v1 resolves the profile for the pinned model, chat-gated");
            TEST_CHECK(v1.find("jm.sampling.temperature = profile_sampling->temperature") !=
                           std::string::npos,
                       "T15: v1 overwrites the stamp when the profile engages");
            TEST_CHECK(v1.find("jm.prompt_template = job_policy.prompt_template_ref") !=
                           std::string::npos,
                       "T15: v1 prompt template stays on the T5 policy plane");

            // v2: the same chain on the resolved model_id.
            TEST_CHECK(v2.find("jm.sampling.temperature = item_policy.sampling.temperature") !=
                           std::string::npos,
                       "T15: v2 still stamps the client-policy temperature first");
            TEST_CHECK(v2.find("g_registry.FindModel(model_id), IsChatClient(item.client)") !=
                           std::string::npos,
                       "T15: v2 resolves the profile for the selected model, chat-gated");
            TEST_CHECK(v2.find("jm.sampling.temperature = profile_sampling->temperature") !=
                           std::string::npos,
                       "T15: v2 overwrites the stamp when the profile engages");
            TEST_CHECK(v2.find("jm.prompt_template = item_policy.prompt_template_ref") !=
                           std::string::npos,
                       "T15: v2 prompt template stays on the T5 policy plane");

            // Both loops carry the override; the frozen wire members are not
            // touched (sampling_present semantics unchanged — REQ-CP T3 pins
            // in req057b cover the stamp itself).
            size_t occurrences = 0;
            for (size_t p = src.find("ResolveProfileSampling"); p != std::string::npos;
                 p = src.find("ResolveProfileSampling", p + 1)) {
                ++occurrences;
            }
            TEST_CHECK(occurrences >= 2,
                       "T15: ResolveProfileSampling is called from both dispatcher loops");
            TEST_CHECK(src.find("sampling_present = true") != std::string::npos,
                       "T15: sampling_present semantics untouched");
        }
    }

    // ---- 9. source pins: the header seam + no default catalog value change --
    {
        const std::filesystem::path hdr = ResolveRepoFile(L"src\\engine_host_registry.hpp");
        TEST_CHECK(!hdr.empty(), "T15: engine_host_registry.hpp resolvable");
        if (!hdr.empty()) {
            std::ifstream in(hdr, std::ios::binary);
            const std::string src((std::istreambuf_iterator<char>(in)),
                                  std::istreambuf_iterator<char>());
            TEST_CHECK(src.find("inline std::optional<ProfileSampling> ResolveProfileSampling") !=
                           std::string::npos,
                       "T15: the header exposes the activation seam");
            TEST_CHECK(src.find("IsUsableProfileSampling") != std::string::npos,
                       "T15: the header exposes the validity rule");
            TEST_CHECK(src.find("selected->origin != \"user\"") != std::string::npos,
                       "T15: the header enforces the origin==\"user\" (user_gguf) gate");
        }

        // The seeded catalog defaults are byte-untouched by this session.
        const std::filesystem::path dl = ResolveRepoFile(L"src\\model_downloader.cpp");
        TEST_CHECK(!dl.empty(), "T15: model_downloader.cpp resolvable");
        if (!dl.empty()) {
            std::ifstream in(dl, std::ios::binary);
            const std::string src((std::istreambuf_iterator<char>(in)),
                                  std::istreambuf_iterator<char>());
            TEST_CHECK(src.find("def.temperature = 0.0;") != std::string::npos &&
                           src.find("def.top_p = 0.6;") != std::string::npos &&
                           src.find("def.top_k = 20;") != std::string::npos &&
                           src.find("def.rep_pen = 1.0;") != std::string::npos,
                       "T15: BuildBundledEntry default profile unchanged (0.0/0.6/20/1.0)");
        }
        const std::filesystem::path iss = ResolveRepoFile(L"installer\\setup.iss");
        TEST_CHECK(!iss.empty(), "T15: installer setup.iss resolvable");
        if (!iss.empty()) {
            std::ifstream in(iss, std::ios::binary);
            const std::string src((std::istreambuf_iterator<char>(in)),
                                  std::istreambuf_iterator<char>());
            TEST_CHECK(src.find("\"temperature\": 0.0, \"top_p\": 0.6, \"top_k\": 20, "
                                "\"rep_pen\": 1.0") != std::string::npos,
                       "T15: the installer's bundled profile seed unchanged");
        }
    }

    const int new_failures = g_failed_count - failures_before;
    std::cout << "[DONE] GGUF SamplingProfile activation: " << new_failures << " failure(s)"
              << std::endl;
}
