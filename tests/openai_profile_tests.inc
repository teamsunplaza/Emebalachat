// ===========================================================================
// 261122_0001 B-U1 (OpenAI 설정 창 프로필 재설계, builder draw 5; design-pick
// items 1/2/3/7): the OpenAI profile LIBRARY — config schema, parse/serialize/
// caps/migration, and the pure name-derivation helpers.
//
// Covered, per the U1 unit contract:
//   (1) round trip: parse -> emit -> re-parse equality (values AND bytes)
//   (2) empty library => the "openai_profiles" key is NOT emitted while the
//       fold was never touched; fix-A1 R1-12 emits an explicit [] once a
//       present/loaded fold was emptied (see TestOpenAiProfileFixA1)
//   (3) entry-count cap (the 33rd entry is dropped)
//   (4) name byte cap at a UTF-8 code-point boundary
//   (5) malformed entry skipped; non-array value => empty library
//   (6) migration synthesis (name via the helpers, openai block byte-identical,
//       NO synthesis while the key is present, deterministic)
//   (7) downgrade posture: the "openai" active block parse/emission is
//       untouched by the library (the pre-U1 contract pins)
//   (8) OpenAiHostAbbrev table (second-to-last label / IP / relative / cap)
//   (9) MakeOpenAiProfileName template substitution + empty-side rules
//  (10) MakeUniqueOpenAiProfileName " (2)" chain, cap-respecting
//  (11) PlanOpenAiProfileUpsert identity (base_url case-insensitive, model
//       case-sensitive, no-match => append index)
//  (12) negative key-material assertion: no emitted field named "api_key"
//       (only the dpapi/sha256 pair exists)
//
// Zero network, zero UI: pure config-layer checks only.
// ===========================================================================
// ---------------------------------------------------------------------------
// 261122_0001 B-U4: the dialog TU's pure PROFILE seams, defined at namespace
// scope in src/ui/openai_settings_window.cpp. Declared here (the suite rides
// inside run_tests.cpp, which links Emebalachat_core) because these helpers stay
// out of openai_settings_window.hpp on purpose (TU-scope seams, not public API)
// — the same split the declaration folds and the reasoning planners use. They
// are declared as PLAIN functions with out-parameters, not with structs, so no
// type definition has to be duplicated across TUs.
namespace emebalachat {
// 261122_0001 fix-D (R1-14): 2-arg exact compare — the predicate now takes the
// rendered mask string the dialog produced for its current pair (see
// RenderedOpenAiKeyPlaceholder in the dialog TU).
bool IsMaskedPlaceholder(std::string_view keyUtf8, std::string_view rendered_mask);
std::string RenderedOpenAiKeyPlaceholder(const OpenAiConfig& pair);
void PlanOpenAiReasoningReseed(std::string_view saved_value, std::string& out_value,
                               bool& out_pending);
std::string SanitizeOpenAiProfileDisplayText(std::string_view text);
std::vector<std::string> PlanOpenAiProfileComboLabels(
    const std::vector<OpenAiProfile>& profiles, std::string_view name_template,
    std::string_view fallback_label);
bool PlanOpenAiProfileSave(const std::vector<OpenAiProfile>& library,
                           const OpenAiConfig& candidate, std::string_view name_template,
                           std::vector<OpenAiProfile>& out_library,
                           std::size_t& out_index);
std::wstring FormatOpenAiProfileLimitNotice(std::wstring_view message, std::size_t limit);
bool ResolveOpenAiProfileKeyPair(std::string& key_edit, const OpenAiConfig& existing,
                                 OpenAiConfig& out);
// 261122_0001 B-U6fix (design item 4b): the opened-list width plan, defined at
// namespace scope in src/ui/openai_settings_window.cpp for the same cross-TU
// reason as the planners above: the suite drives the exact planning function
// the dialog hands to CB_SETDROPPEDWIDTH, with a deterministic measurer instead
// of GDI. The measurer is a std::function so the planner itself stays pure (no
// window, no DC, no GDI inside it).
int PlanOpenAiProfileDroppedWidth(
    const std::vector<std::string>& labels, int combo_width_px,
    const std::function<int(std::wstring_view)>& measure_utf16);
// 261203_0001 SP-3b: the SP-3a read-back choke (settings_hub_window.hpp, which
// run_tests.cpp includes AFTER this suite): forward-declared here with the
// exact signature so the suite drives the same helper the prompt editor
// applies (the cross-TU declaration posture above).
SystemPromptScopeState SystemPromptStateFromText(std::string_view text,
                                                std::size_t utf16_length,
                                                SystemPromptMode mode);
// 261205_0002 fix round 2 (R2-10): the preset slot-verb seam (0=Load, 1=Save,
// 2=Clear) — drives an ARBITRARY slot so the negative/>2 range guard is
// pinned behaviorally (the production WM_COMMAND loop is bounded to 0..2).
void SpPromptPresetSlotVerbForTest(HWND dlg, int verb, int slot);
} // namespace emebalachat

namespace openai_profile_tests {

bool ProfilesEqual(const OpenAiProfile& a, const OpenAiProfile& b) {
    return a.name == b.name && a.cfg.base_url == b.cfg.base_url &&
           a.cfg.model == b.cfg.model && a.cfg.api_key_dpapi == b.cfg.api_key_dpapi &&
           a.cfg.api_key_sha256 == b.cfg.api_key_sha256 &&
           a.cfg.http_consent_given == b.cfg.http_consent_given &&
           a.cfg.reasoning_effort == b.cfg.reasoning_effort;
}

bool ProfileVectorsEqual(const std::vector<OpenAiProfile>& a,
                         const std::vector<OpenAiProfile>& b) {
    if (a.size() != b.size()) {
        return false;
    }
    for (std::size_t i = 0; i < a.size(); ++i) {
        if (!ProfilesEqual(a[i], b[i])) {
            return false;
        }
    }
    return true;
}

OpenAiProfile MakeProfile(std::string name,
                          std::string base_url,
                          std::string model,
                          std::string dpapi = "QUJDREVGRw==",
                          std::string sha256 = "0123456789abcdef0123456789abcdef"
                                               "0123456789abcdef0123456789abcdef",
                          bool consent = false,
                          std::string reasoning = "") {
    OpenAiProfile profile;
    profile.name = std::move(name);
    profile.cfg.base_url = std::move(base_url);
    profile.cfg.model = std::move(model);
    profile.cfg.api_key_dpapi = std::move(dpapi);
    profile.cfg.api_key_sha256 = std::move(sha256);
    profile.cfg.http_consent_given = consent;
    profile.cfg.reasoning_effort = std::move(reasoning);
    return profile;
}

void TestOpenAiProfileConfigSchema() {
    const int failures_before = g_failed_count;

    // ---- (8) OpenAiHostAbbrev: the design-pick table ----------------------
    struct {
        const char* input;
        const char* expected;
    } kHostAbbrev[] = {
        {"https://api.openai.com/v1", "openai"},
        {"https://api.openai.com", "openai"},
        {"https://API.OpenAI.COM", "openai"},          // ASCII case fold
        {"api.openai.com", "openai"},                  // scheme-less host
        {"openai.com", "openai"},                      // two labels: 2nd-to-last
        {"https://user:pass@api.openai.com", "openai"},// userinfo stripped
        {"localhost:8000", "localhost"},               // scheme-less host:port
        {"http://localhost:8000/v1", "localhost"},
        {"192.168.0.10", "192.168.0.10"},              // IPv4: whole host
        {"http://192.168.0.10:8080/v1", "192.168.0.10"},
        {"http://[::1]:5000", "[::1]"},                // [v6] keeps its brackets
        {"http://[2001:db8::1]/v1", "[2001:db8::1]"},
        {"https://single", "single"},                  // single label: whole
        {"", ""},                                      // empty: no host
        {"/v1/chat/completions", ""},                  // relative: no host
        {"?api.openai.com", ""},                       // query-only: no host
    };
    for (const auto& row : kHostAbbrev) {
        TEST_CHECK(OpenAiHostAbbrev(row.input) == row.expected,
                   std::string("OpenAiHostAbbrev: '") + row.input + "' -> '" +
                       row.expected + "'");
    }
    // Long second-to-last label: 26 bytes -> 21 bytes + "…" = 24 total, the
    // ellipsis counting toward the cap.
    const std::string long_abbrev =
        OpenAiHostAbbrev("https://api.my-very-long-endpoint-name.com");
    TEST_CHECK(long_abbrev == "my-very-long-endpoint\xE2\x80\xA6" &&
                   long_abbrev.size() == 24,
               "OpenAiHostAbbrev: 24-byte cap with a code-point-safe … suffix");
    // A multi-byte SECOND-TO-LAST label is cut on a code-point boundary: the
    // 가 run sits one label above .com, 10 x "가" = 30 bytes -> 7 x "가"
    // (21 bytes) + "…".
    TEST_CHECK(OpenAiHostAbbrev("https://api.가가가가가가가가가가가.com/v1") ==
                   std::string("가가가가가가가\xE2\x80\xA6"),
               "OpenAiHostAbbrev: UTF-8 boundary kept under the cap");

    // ---- (9) MakeOpenAiProfileName: template + empty-side rules ----------
    TEST_CHECK(MakeOpenAiProfileName("openai", "gpt-4o-mini", "{h} / {m}") ==
                   "openai / gpt-4o-mini",
               "profile name: {h} / {m} substitution");
    TEST_CHECK(MakeOpenAiProfileName("openai", "gpt-4o-mini", "{h}의 {m} 모델") ==
                   "openai의 gpt-4o-mini 모델",
               "profile name: the ko template substitutes the same tokens");
    TEST_CHECK(MakeOpenAiProfileName("", "gpt-4o-mini", "{h}의 {m} 모델") == "gpt-4o-mini",
               "profile name: empty host -> model alone (no connector fragment)");
    TEST_CHECK(MakeOpenAiProfileName("openai", "", "{h}의 {m} 모델") == "openai",
               "profile name: empty model -> host alone");
    TEST_CHECK(MakeOpenAiProfileName("", "", "{h} / {m}").empty(),
               "profile name: both empty -> empty (the caller handles it)");
    TEST_CHECK(MakeOpenAiProfileName("h", "m", "model {m} on {h}!") == "model m on h!",
               "profile name: token order is template-driven");
    {
        // 96-byte cap on the RESULT: 90 h's + " / " + "model" = 98 -> 96.
        const std::string capped =
            MakeOpenAiProfileName(std::string(90, 'h'), "model", "{h} / {m}");
        TEST_CHECK(capped.size() == 96 && capped.compare(0, 93, std::string(90, 'h') + " / ") == 0,
                   "profile name: 96-byte code-point cap on the result");
    }

    // ---- (10) MakeUniqueOpenAiProfileName: the " (2)" chain ---------------
    {
        std::vector<OpenAiProfile> existing = {MakeProfile("Alpha", "https://a.example.com", "m")};
        TEST_CHECK(MakeUniqueOpenAiProfileName(existing, "Beta") == "Beta",
                   "unique name: a free base returns unchanged");
        TEST_CHECK(MakeUniqueOpenAiProfileName(existing, "Alpha") == "Alpha (2)",
                   "unique name: first collision gets ' (2)'");
        existing.push_back(MakeProfile("Alpha (2)", "https://b.example.com", "m"));
        TEST_CHECK(MakeUniqueOpenAiProfileName(existing, "Alpha") == "Alpha (3)",
                   "unique name: the chain continues with ' (3)'");
        // Cap-respecting: base 96 x's already taken -> 92 x's + " (2)" = 96.
        std::vector<OpenAiProfile> taken = {MakeProfile(std::string(96, 'x'), "https://c.example.com", "m")};
        const std::string deduped = MakeUniqueOpenAiProfileName(taken, std::string(96, 'x'));
        TEST_CHECK(deduped.size() == 96 && deduped.compare(0, 92, std::string(92, 'x')) == 0 &&
                       deduped.compare(92, 4, " (2)") == 0,
                   "unique name: the suffix stays whole inside the 96-byte cap");
    }

    // ---- (11) PlanOpenAiProfileUpsert: identity ---------------------------
    {
        std::vector<OpenAiProfile> existing = {
            MakeProfile("one", "https://api.openai.com", "gpt-4o-mini"),
            MakeProfile("two", "http://LOCALHOST:8000", "Custom"),
        };
        OpenAiConfig same_identity;
        same_identity.base_url = "HTTPS://API.OPENAI.COM"; // scheme+host case differs
        same_identity.model = "gpt-4o-mini";
        TEST_CHECK(PlanOpenAiProfileUpsert(existing, same_identity) == 0,
                   "upsert plan: base_url matches ASCII case-insensitively");
        OpenAiConfig other_port;
        other_port.base_url = "http://localhost:8000";
        other_port.model = "Custom";
        TEST_CHECK(PlanOpenAiProfileUpsert(existing, other_port) == 1,
                   "upsert plan: a second identity resolves to its own index");
        OpenAiConfig model_case;
        model_case.base_url = "https://api.openai.com";
        model_case.model = "GPT-4O-MINI"; // model ids are case-SENSITIVE
        TEST_CHECK(PlanOpenAiProfileUpsert(existing, model_case) == existing.size(),
                   "upsert plan: model case difference means a NEW profile");
        OpenAiConfig no_match;
        no_match.base_url = "https://elsewhere.example.com";
        no_match.model = "other";
        TEST_CHECK(PlanOpenAiProfileUpsert(existing, no_match) == existing.size(),
                   "upsert plan: no match -> append index (existing.size())");
    }

    // ---- (1) round trip: parse -> emit -> re-parse -------------------------
    {
        AppConfig cfg;
        TEST_CHECK(cfg.FromJsonString(
                       "{\"ui_language\": \"ko\", \"openai\": {\"base_url\": "
                       "\"https://api.openai.com\", \"model\": \"gpt-4o-mini\"}, "
                       "\"openai_profiles\": ["
                       "{\"name\": \"openai / gpt-4o-mini\", \"base_url\": "
                       "\"https://api.openai.com\", \"model\": \"gpt-4o-mini\", "
                       "\"reasoning_effort\": \"low\", \"api_key_dpapi\": \"QUJD\", "
                       "\"api_key_sha256\": \"0123456789abcdef0123456789abcdef0123"
                       "456789abcdef0123456789abcdef\", \"http_consent_given\": true}, "
                       "{\"name\": \"클로\\r\\n\"}]}") ,
                   "round trip: the library parses");
        TEST_CHECK(cfg.openai_profiles.size() == 2,
                   "round trip: both entries load");
        const std::string emitted = cfg.ToJsonString();
        TEST_CHECK(emitted.find("\"openai_profiles\": [") != std::string::npos,
                   "round trip: the key is emitted for a non-empty library");
        AppConfig reloaded;
        TEST_CHECK(reloaded.FromJsonString(emitted) &&
                       ProfileVectorsEqual(reloaded.openai_profiles, cfg.openai_profiles),
                   "round trip: re-parse reproduces the library verbatim");
        TEST_CHECK(reloaded.ToJsonString() == emitted,
                   "round trip: the second save is byte-identical (stable emission)");
        // The escaped control characters of entry 2 survive the round trip.
        TEST_CHECK(reloaded.openai_profiles[1].name == "클로\r\n",
                   "round trip: a stored name keeps its escaped bytes");
    }

    // ---- (2) empty library => key NOT emitted -----------------------------
    {
        AppConfig fresh;
        TEST_CHECK(fresh.ToJsonString().find("openai_profiles") == std::string::npos,
                   "empty library: a default config emits no key");
        AppConfig emptied;
        TEST_CHECK(emptied.FromJsonString("{\"openai_profiles\": [], \"ui_language\": \"ko\"}") &&
                       emptied.openai_profiles.empty(),
                   "empty library: a present empty array reads as empty");
        // 261122_0001 fix-A1 (R1-12): a PRESENT empty array marks the fold
        // touched, so the re-save EMITS the explicit [] — the pre-fix-A1 pin
        // asserted the key was omitted here, which is exactly the R1-12
        // resurrection hole (the next load's migration would re-synthesize).
        TEST_CHECK(emptied.ToJsonString().find("\"openai_profiles\": []") != std::string::npos,
                   "empty library: re-emission emits the explicit [] (R1-12)");
    }

    // ---- (3) entry-count cap: the 33rd entry is dropped -------------------
    {
        std::string json = "{\"openai_profiles\": [";
        for (int i = 0; i < 33; ++i) {
            if (i != 0) {
                json += ", ";
            }
            json += "{\"name\": \"p" + std::to_string(i) + "\"}";
        }
        json += "], \"ui_language\": \"ko\"}";
        AppConfig capped;
        TEST_CHECK(capped.FromJsonString(json) && capped.openai_profiles.size() == 32 &&
                       capped.openai_profiles.front().name == "p0" &&
                       capped.openai_profiles.back().name == "p31",
                   "count cap: exactly kMaxOpenAiProfiles entries survive, in order");
    }

    // ---- (4) name cap at a UTF-8 code-point boundary ----------------------
    {
        const std::string long_name = std::string(95, 'x') + "한"; // 95 + 3 = 98 bytes
        AppConfig named;
        TEST_CHECK(named.FromJsonString("{\"openai_profiles\": [{\"name\": \"" + long_name +
                                        "\"}], \"ui_language\": \"ko\"}"),
                   "name cap: over-long name loads");
        TEST_CHECK(named.openai_profiles.size() == 1 &&
                       named.openai_profiles[0].name == std::string(95, 'x'),
                   "name cap: truncated at the 96-byte code-point boundary "
                   "(the 3-byte code point is not split)");
    }

    // ---- (5) malformed entry skipped / non-array => empty ------------------
    {
        AppConfig skipped;
        TEST_CHECK(skipped.FromJsonString(
                       "{\"openai_profiles\": [{\"name\": \"a\"}, garbage, 42, "
                       "{\"name\": \"b\"}], \"ui_language\": \"ko\"}") &&
                       skipped.openai_profiles.size() == 2 &&
                       skipped.openai_profiles[0].name == "a" &&
                       skipped.openai_profiles[1].name == "b",
                   "malformed: non-object elements are skipped, valid entries survive");
        for (const char* bad : {"\"oops\"", "{\"name\": \"x\"}", "42"}) {
            AppConfig non_array;
            const std::string doc = std::string("{\"openai_profiles\": ") + bad + "}";
            TEST_CHECK(non_array.FromJsonString(doc) && non_array.openai_profiles.empty(),
                       std::string("malformed: non-array value -> empty library: ") + bad);
        }
        AppConfig unterminated;
        TEST_CHECK(!unterminated.FromJsonString(
                       "{\"openai_profiles\": [{\"name\": \"a\""),
                   "malformed: an unterminated array fails the load closed (the "
                   "top-level capture rejects it, defaults retained)");
    }

    // ---- (6) migration synthesis ------------------------------------------
    {
        const std::string legacy =
            "{\"ui_language\": \"ko\", \"openai\": {\"base_url\": "
            "\"https://api.openai.com\", \"model\": \"gpt-4o-mini\", "
            "\"reasoning_effort\": \"low\", \"api_key_dpapi\": \"QUJD\", "
            "\"api_key_sha256\": \"0123456789abcdef0123456789abcdef0123456789abcdef"
            "0123456789abcdef\", \"http_consent_given\": true}}";
        AppConfig migrated;
        TEST_CHECK(migrated.FromJsonString(legacy) && migrated.openai_profiles.size() == 1,
                   "migration: absent key + non-empty openai block -> one profile");
        TEST_CHECK(migrated.openai_profiles[0].name == "openai / gpt-4o-mini",
                   "migration: the name derives via the helpers (host abbrev + template)");
        TEST_CHECK(migrated.openai_profiles[0].cfg.base_url == "https://api.openai.com" &&
                       migrated.openai_profiles[0].cfg.model == "gpt-4o-mini" &&
                       migrated.openai_profiles[0].cfg.api_key_dpapi == "QUJD" &&
                       migrated.openai_profiles[0].cfg.reasoning_effort == "low" &&
                       migrated.openai_profiles[0].cfg.http_consent_given,
                   "migration: the synthesized cfg copies the openai block");
        TEST_CHECK(migrated.openai.base_url == "https://api.openai.com" &&
                       migrated.openai.model == "gpt-4o-mini" &&
                       migrated.openai.api_key_dpapi == "QUJD" &&
                       migrated.openai.api_key_sha256.size() == 64 &&
                       migrated.openai.reasoning_effort == "low" &&
                       migrated.openai.http_consent_given,
                   "migration: the openai block itself stays byte-identical");
        // The next save persists the synthesized library (the migration lands).
        TEST_CHECK(migrated.ToJsonString().find("\"openai_profiles\": [") != std::string::npos,
                   "migration: the next save emits the synthesized library");
        // Deterministic: the same input file yields the same library.
        AppConfig migrated_again;
        TEST_CHECK(migrated_again.FromJsonString(legacy) &&
                       ProfileVectorsEqual(migrated_again.openai_profiles,
                                           migrated.openai_profiles),
                   "migration: synthesis is deterministic for the same input");
        // A localhost endpoint derives the host-only abbrev.
        AppConfig local;
        TEST_CHECK(local.FromJsonString(
                       "{\"openai\": {\"base_url\": \"http://localhost:8000\", \"model\": "
                       "\"llama-3\"}}") &&
                       local.openai_profiles.size() == 1 &&
                       local.openai_profiles[0].name == "localhost / llama-3",
                   "migration: localhost endpoint -> 'localhost / llama-3'");
        // Model-only block (no usable host): the name is the model alone.
        AppConfig model_only;
        TEST_CHECK(model_only.FromJsonString("{\"openai\": {\"model\": \"gpt-4o-mini\"}}") &&
                       model_only.openai_profiles.size() == 1 &&
                       model_only.openai_profiles[0].name == "gpt-4o-mini",
                   "migration: model without a host -> model-alone name");
        // Consent alone is NOT "configured": no synthesis.
        AppConfig consent_only;
        TEST_CHECK(consent_only.FromJsonString(
                       "{\"openai\": {\"http_consent_given\": true}}") &&
                       consent_only.openai_profiles.empty(),
                   "migration: consent alone does not synthesize a profile");
        // NO synthesis while the key is present (even empty, even with a full
        // openai block beside it).
        AppConfig key_present_empty;
        TEST_CHECK(key_present_empty.FromJsonString(legacy.substr(0, legacy.size() - 1) +
                                                    ", \"openai_profiles\": []}") &&
                       key_present_empty.openai_profiles.empty(),
                   "migration: a present (empty) key suppresses the synthesis");
        AppConfig key_present_full;
        TEST_CHECK(key_present_full.FromJsonString(
                       "{\"openai\": {\"base_url\": \"https://api.openai.com\", "
                       "\"model\": \"gpt-4o-mini\"}, \"openai_profiles\": [{\"name\": "
                       "\"existing\", \"base_url\": \"https://x.example.com\", "
                       "\"model\": \"m\"}]}") &&
                       key_present_full.openai_profiles.size() == 1 &&
                       key_present_full.openai_profiles[0].name == "existing",
                   "migration: a present library wins; nothing is synthesized");
    }

    // ---- (7) downgrade posture: the openai active block is untouched ------
    {
        AppConfig cfg;
        TEST_CHECK(cfg.FromJsonString(
                       "{\"openai\": {\"base_url\": \"https://api.openai.com\", "
                       "\"model\": \"gpt-4o-mini\", \"reasoning_effort\": \"low\"}, "
                       "\"openai_profiles\": [{\"name\": \"p\", \"base_url\": "
                       "\"https://x.example.com\", \"model\": \"m\"}], "
                       "\"ui_language\": \"ko\"}"),
                   "downgrade: a library-bearing file still loads");
        TEST_CHECK(cfg.openai.base_url == "https://api.openai.com" &&
                       cfg.openai.model == "gpt-4o-mini" &&
                       cfg.openai.reasoning_effort == "low",
                   "downgrade: the openai block parses exactly as pre-U1");
        // The active block's emission shape is byte-pinned (field order), so a
        // pre-U1 build reading a new file still finds its block intact.
        const std::string emitted = cfg.ToJsonString();
        TEST_CHECK(emitted.find(
                       "\"openai\": {\n"
                       "    \"base_url\": \"https://api.openai.com\",\n"
                       "    \"model\": \"gpt-4o-mini\",\n"
                       "    \"reasoning_effort\": \"low\",\n") != std::string::npos,
                   "downgrade: the openai block emission keeps its exact pre-U1 shape");
    }

    // ---- (12) negative key-material assertion ------------------------------
    {
        AppConfig cfg;
        cfg.FromJsonString(
            "{\"openai\": {\"base_url\": \"https://api.openai.com\", \"model\": \"m\", "
            "\"api_key_dpapi\": \"QUJD\", \"api_key_sha256\": \"0123456789abcdef\"}, "
            "\"openai_profiles\": [{\"name\": \"p\", \"base_url\": "
            "\"https://api.openai.com\", \"model\": \"m\", \"api_key_dpapi\": \"QUJD\", "
            "\"api_key_sha256\": \"0123456789abcdef\"}], \"ui_language\": \"ko\"}");
        const std::string emitted = cfg.ToJsonString();
        TEST_CHECK(emitted.find("\"api_key\"") == std::string::npos,
                   "key material: no emitted field is NAMED api_key (cleartext never exists)");
        TEST_CHECK(emitted.find("api_key_dpapi") != std::string::npos &&
                       emitted.find("api_key_sha256") != std::string::npos,
                   "key material: only the dpapi/sha256 pair fields exist");
    }

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] 261122_0001 B-U1 OpenAI profile config schema + helpers passed."
                  << std::endl;
    } else {
        std::cout << "[FAIL] 261122_0001 B-U1 OpenAI profile config schema + helpers: "
                  << (g_failed_count - failures_before) << " check(s) failed." << std::endl;
    }
}

// ---------------------------------------------------------------------------
// 261122_0001 fix-A1 (builder draw 11; fix-list-round1 rows R1-02 / R1-03 /
// R1-12): the profile library's LOCKED VERB, the parse FIELD CAPS, the
// fail-closed DIGEST check, and the EXPLICIT-EMPTY-ARRAY emission.
//
//   R1-02  SetOpenAiProfiles mirrors SetOpenAiDeclaredLanguages: mutex_ +
//          move-in, the same lock the serialiser takes. The write-surface pin
//          below scans src/config.hpp + src/config.cpp ONLY — the remaining
//          main.cpp direct caller is unit A2's migration, per the fix-A1
//          scope (the member stays public until then; config.hpp's member
//          contract documents the rule).
//   R1-03  base_url <= 2048 B, model <= 512 B, api_key_dpapi <= 16384 B,
//          truncated at a UTF-8 code-point boundary, at the shared
//          ApplyOpenAiConfigPair choke point (active block AND entries).
//          api_key_sha256 must be exactly 64 lowercase hex chars; anything
//          else clears BOTH key fields (fail-closed pair atomicity).
//   R1-12  openai_profiles_set: the verb marks it even for an empty fold, the
//          load path marks it on a PRESENT key, the writer emits [] while
//          set-and-empty, and the key stays omitted only while never set —
//          so "deleted every profile" survives reload + re-save without the
//          migration re-synthesizing (parse stays presence-gated).
//
// Zero network, zero UI: pure config-layer checks only.
// ---------------------------------------------------------------------------
void TestOpenAiProfileFixA1() {
    std::cout << "[RUN] Testing 261122_0001 fix-A1 (R1-02/R1-03/R1-12)..." << std::endl;
    const int failures_before = g_failed_count;

    auto read_src = [](const std::filesystem::path& path, std::string& out) {
        std::ifstream in(path, std::ios::binary);
        if (!in) {
            return false;
        }
        std::ostringstream ss;
        ss << in.rdbuf();
        out = ss.str();
        return true;
    };
    auto trim_ascii = [](std::string_view text) {
        while (!text.empty() &&
               std::isspace(static_cast<unsigned char>(text.front()))) {
            text.remove_prefix(1);
        }
        while (!text.empty() &&
               std::isspace(static_cast<unsigned char>(text.back()))) {
            text.remove_suffix(1);
        }
        return std::string(text);
    };
    auto count_of = [](const std::string& hay, const std::string& needle) {
        std::size_t count = 0;
        for (std::size_t pos = hay.find(needle); pos != std::string::npos;
             pos = hay.find(needle, pos + needle.size())) {
            ++count;
        }
        return count;
    };
    const std::string kValidDigest(64, 'a'); // a well-formed digest stand-in

    // ---- R1-02 (a): the write-surface pin over config.hpp/cpp --------------
    {
        const std::filesystem::path config_cpp = ResolveRepoFile(L"src\\config.cpp");
        const std::filesystem::path config_storage = ResolveRepoFile(L"src\\config_storage.cpp");
        const std::filesystem::path config_hpp = ResolveRepoFile(L"src\\config.hpp");
        std::string cpp_src;
        std::string storage_src;
        std::string hpp_src;
        const bool cpp_domain_read = !config_cpp.empty() && read_src(config_cpp, cpp_src);
        const bool cpp_storage_read =
            !config_storage.empty() && read_src(config_storage, storage_src);
        const bool cpp_read = cpp_domain_read && cpp_storage_read;
        if (cpp_read) {
            cpp_src += "\n" + storage_src;
        }
        const bool hpp_read = !config_hpp.empty() && read_src(config_hpp, hpp_src);
        // R1-07 lesson: a source pin that cannot resolve its file must HARD-FAIL,
        // never print PASS over zero assertions.
        TEST_CHECK(cpp_read && hpp_read,
                   "fix-A1 R1-02: src/config.cpp + src/config_storage.cpp + src/config.hpp resolve for the "
                   "write-surface pin");
        if (cpp_read) {
            const std::size_t begin_marker = cpp_src.find("fix-A1 R1-02 BEGIN");
            const std::size_t end_marker = cpp_src.find("fix-A1 R1-02 END");
            const bool markers_ok = begin_marker != std::string::npos &&
                                    end_marker != std::string::npos &&
                                    begin_marker < end_marker;
            TEST_CHECK(markers_ok,
                       "fix-A1 R1-02: the write-surface region markers exist and are "
                       "ordered");
            const std::string region =
                markers_ok ? cpp_src.substr(begin_marker, end_marker - begin_marker)
                           : std::string();
            // Structure pin, anchored so it cannot pass vacuously: the verb is
            // DEFINED inside the region and takes mutex_ exactly once — the
            // same shape as SetOpenAiDeclaredLanguages (guard + move-in).
            TEST_CHECK(region.find("void AppConfig::SetOpenAiProfiles(") !=
                           std::string::npos &&
                           count_of(region, "std::lock_guard<std::mutex> lock(mutex_);") == 1 &&
                           region.find("openai_profiles = std::move(profiles);") !=
                               std::string::npos &&
                           region.find("openai_profiles_set = true;") != std::string::npos,
                       "fix-A1 R1-02: SetOpenAiProfiles is the region's one locked writer "
                       "(guard + move + fold-touched mark, mirroring "
                       "SetOpenAiDeclaredLanguages)");
            // Every mutation-shaped mention of the member OUTSIDE the region
            // must be one of the two documented load-path statements in
            // FromJsonString (which already holds mutex_): the authoritative
            // replace and the synthesis clear+append.
            const char* const needles[] = {
                "openai_profiles = ",          "openai_profiles.clear()",
                "openai_profiles.push_back(",  "openai_profiles.emplace_back(",
                "openai_profiles.erase(",      "openai_profiles.insert(",
                "openai_profiles.assign(",     "openai_profiles.resize(",
                "openai_profiles.pop_back(",   "openai_profiles.swap(",
            };
            std::size_t outside = 0;
            std::string outside_detail;
            std::size_t inside = 0;
            for (const char* needle : needles) {
                const std::string text(needle);
                for (std::size_t pos = cpp_src.find(text); pos != std::string::npos;
                     pos = cpp_src.find(text, pos + text.size())) {
                    // Identifier-boundary rule (the PR9-12 pin's trick): a hit
                    // glued to a larger name ("raw_openai_profiles = v", the
                    // FromJsonString raw-capture variable) is not the member.
                    if (pos > 0) {
                        const char prev = cpp_src[pos - 1];
                        const bool ident = (prev >= 'a' && prev <= 'z') ||
                                           (prev >= 'A' && prev <= 'Z') ||
                                           (prev >= '0' && prev <= '9') ||
                                           prev == '_' || prev == '.';
                        if (ident) {
                            continue;
                        }
                    }
                    if (markers_ok && pos > begin_marker && pos < end_marker) {
                        ++inside;
                        continue;
                    }
                    // The line the mention sits on, trimmed, must be a
                    // whitelisted load-path statement and nothing else.
                    const std::size_t line_begin = cpp_src.rfind('\n', pos) + 1;
                    const std::size_t line_end = cpp_src.find('\n', pos);
                    const std::string line =
                        trim_ascii(std::string_view(cpp_src)
                                       .substr(line_begin, line_end - line_begin));
                    const bool load_path =
                        line == "openai_profiles = std::move(parsed_profiles);" ||
                        line == "openai_profiles.clear();" ||
                        line == "openai_profiles.push_back(std::move(synthesized));";
                    if (!load_path) {
                        ++outside;
                        outside_detail += line + " | ";
                    }
                }
            }
            TEST_CHECK(outside == 0,
                       "fix-A1 R1-02: no openai_profiles mutation survives outside the "
                       "locked verb and the three load-path statements");
            if (outside != 0) {
                std::cerr << "  [fix-A1-write-surface] " << outside_detail << std::endl;
            }
            TEST_CHECK(inside >= 1,
                       "fix-A1 R1-02: the marked region really carries a mutation (the pin "
                       "cannot pass vacuously)");
            TEST_CHECK(count_of(cpp_src, "openai_profiles = std::move(parsed_profiles);") == 1 &&
                           count_of(cpp_src, "openai_profiles.clear();") == 1 &&
                           count_of(cpp_src,
                                    "openai_profiles.push_back(std::move(synthesized));") == 1,
                       "fix-A1 R1-02: the whitelisted load-path statements appear exactly "
                       "once each");
            // The fold-touched flag has exactly two writers: the verb and the
            // present-key parse branch (never the writer emission, which reads).
            TEST_CHECK(count_of(cpp_src, "openai_profiles_set = true;") == 2,
                       "fix-A1 R1-12: openai_profiles_set is written in exactly two places "
                       "(the verb + the load path)");
        }
        if (hpp_read) {
            // config.hpp declares the member and the flag; it mutates neither.
            TEST_CHECK(hpp_src.find("openai_profiles = ") == std::string::npos &&
                           hpp_src.find("openai_profiles.push_back(") == std::string::npos &&
                           hpp_src.find("openai_profiles.clear()") == std::string::npos,
                       "fix-A1 R1-02: config.hpp declares the member without mutating it");
            TEST_CHECK(count_of(hpp_src, "openai_profiles_set = false;") == 1 &&
                           hpp_src.find("bool openai_profiles_set = false;") !=
                               std::string::npos,
                       "fix-A1 R1-12: the flag is declared false exactly once (never set "
                       "outside config.cpp)");
            TEST_CHECK(hpp_src.find("void SetOpenAiProfiles(std::vector<OpenAiProfile> "
                                    "profiles);") != std::string::npos,
                       "fix-A1 R1-02: the locked verb is declared on AppConfig");
        }
    }

    // ---- fix-E (R2-N2): the ACTIVE openai block's locked write surface -------
    // Round-2 closure of the same PR9-12 class on the older REQ-045/047/051
    // member: the GUI-thread settings-dialog write now goes through a locked
    // verb, so it can no longer interleave with an off-thread SaveToFile()
    // serialisation of the block under mutex_. config.cpp/config.hpp are read
    // again here (this block sits outside the R1-02(a) scope that owns
    // cpp_src/hpp_src).
    {
        const std::filesystem::path e_config_cpp = ResolveRepoFile(L"src\\config.cpp");
        const std::filesystem::path e_config_hpp = ResolveRepoFile(L"src\\config.hpp");
        std::string e_cpp_src, e_hpp_src;
        const bool e_cpp_read = !e_config_cpp.empty() &&
                                read_src(e_config_cpp, e_cpp_src);
        const bool e_hpp_read = !e_config_hpp.empty() &&
                                read_src(e_config_hpp, e_hpp_src);
        TEST_CHECK(e_cpp_read && e_hpp_read,
                   "fix-E R2-N2: src/config.cpp + src/config.hpp resolve for the "
                   "openai-block write-surface pin");
        if (e_cpp_read) {
            const std::size_t e_begin = e_cpp_src.find("fix-E R2-N2 BEGIN");
            const std::size_t e_end = e_cpp_src.find("fix-E R2-N2 END");
            const bool e_markers_ok = e_begin != std::string::npos &&
                                      e_end != std::string::npos && e_begin < e_end;
            TEST_CHECK(e_markers_ok,
                       "fix-E R2-N2: the openai-block write-surface region markers exist "
                       "and are ordered");
            const std::string e_region =
                e_markers_ok ? e_cpp_src.substr(e_begin, e_end - e_begin) : std::string();
            // Structure pin, anchored so it cannot pass vacuously: the verb is
            // DEFINED inside the region and takes mutex_ exactly once — the
            // same guard + move-in shape as SetOpenAiProfiles.
            TEST_CHECK(e_region.find("void AppConfig::SetOpenAiConfig(") != std::string::npos &&
                           count_of(e_region, "std::lock_guard<std::mutex> lock(mutex_);") == 1 &&
                           e_region.find("openai = std::move(block);") != std::string::npos,
                       "fix-E R2-N2: SetOpenAiConfig is the region's one locked writer "
                       "(guard + move-in, mirroring SetOpenAiProfiles)");
            // Zero direct whole-block writers OUTSIDE the region: the load
            // path writes field-by-field through the shared
            // ApplyOpenAiConfigPair choke point (an `out` reference parameter,
            // never the member), so exactly ONE `openai = ` may exist in the
            // whole file — the verb body's own move-in, inside the region
            // (round-3 hardening: whole-file count, not a suffix scan, so a
            // writer placed BEFORE the BEGIN marker cannot evade).
            TEST_CHECK(count_of(e_cpp_src, "openai = ") == 1 &&
                           e_cpp_src.find("openai = ") >= e_begin &&
                           e_cpp_src.find("openai = ") < e_end,
                       "fix-E R2-N2: exactly one `openai = ` whole-block writer exists in "
                       "config.cpp and it is the locked verb's move-in inside the region");
        }
        if (e_hpp_read) {
            TEST_CHECK(e_hpp_src.find("void SetOpenAiConfig(OpenAiConfig block);") !=
                           std::string::npos,
                       "fix-E R2-N2: the locked verb is declared on AppConfig");
            TEST_CHECK(e_hpp_src.find("openai = ") == std::string::npos,
                       "fix-E R2-N2: config.hpp declares the member without mutating it");
        }
    }

    // ---- fix-E (R2-N2): zero direct writers in the runtime callers ----------
    {
        const std::filesystem::path main_cpp = ResolveRepoFile(L"src\\main.cpp");
        std::string main_src;
        if (!main_cpp.empty()) {
            std::ifstream in(main_cpp, std::ios::binary);
            main_src.assign((std::istreambuf_iterator<char>(in)),
                            std::istreambuf_iterator<char>());
        }
        // R1-07 lesson: a source pin that cannot resolve its file must
        // HARD-FAIL, never print PASS over zero assertions.
        TEST_CHECK(!main_src.empty(),
                   "fix-E R2-N2: src/main.cpp resolves for the zero-direct-writers pin");
        if (!main_src.empty()) {
            TEST_CHECK(main_src.find("config.openai = ") == std::string::npos,
                       "fix-E R2-N2: no direct `config.openai = ` writer survives in "
                       "main.cpp (both dialog sites go through the locked verb)");
            TEST_CHECK(count_of(main_src, "config.SetOpenAiConfig(") == 2,
                       "fix-E R2-N2: both runtime write sites call the locked verb "
                       "(g_apply_openai_settings + g_apply_openai_deleted)");
        }
    }

    // ---- R1-02 (b): the verb's observable behavior --------------------------
    {
        AppConfig cfg;
        std::vector<OpenAiProfile> library;
        library.push_back(MakeProfile("one", "https://a.example.com", "m1"));
        library.push_back(MakeProfile("two", "https://b.example.com", "m2"));
        cfg.SetOpenAiProfiles(library);
        TEST_CHECK(cfg.openai_profiles.size() == 2 &&
                       ProfileVectorsEqual(cfg.openai_profiles, library),
                   "R1-02 verb: the library moves in and reads back verbatim");
        // A second call replaces wholesale (the fold is authoritative).
        cfg.SetOpenAiProfiles({MakeProfile("only", "https://c.example.com", "m3")});
        TEST_CHECK(cfg.openai_profiles.size() == 1 &&
                       cfg.openai_profiles[0].name == "only",
                   "R1-02 verb: a second write replaces the library");
        // An empty write is a real edit, observable through the writer (R1-12
        // couples the verb to the explicit [] emission).
        cfg.SetOpenAiProfiles({});
        TEST_CHECK(cfg.openai_profiles.empty() &&
                       cfg.ToJsonString().find("\"openai_profiles\": []") !=
                           std::string::npos,
                   "R1-02/R1-12 verb: SetOpenAiProfiles({}) empties the fold and the "
                   "writer emits the explicit []");
    }

    // ---- R1-03 (c): the field caps on the ACTIVE openai block ---------------
    {
        AppConfig ascii_cap;
        const std::string long_url(2100, 'x'); // far past the 2048-byte cap
        TEST_CHECK(ascii_cap.FromJsonString("{\"openai\": {\"base_url\": \"" + long_url +
                                            "\", \"model\": \"" + std::string(600, 'm') +
                                            "\", \"api_key_dpapi\": \"" +
                                            std::string(17000, 'k') + "\"}}"),
                   "R1-03 caps: an oversized active block still loads (lenient posture)");
        TEST_CHECK(ascii_cap.openai.base_url.size() == 2048,
                   "R1-03 caps: base_url capped at 2048 bytes");
        TEST_CHECK(ascii_cap.openai.model.size() == 512,
                   "R1-03 caps: model capped at 512 bytes");
        TEST_CHECK(ascii_cap.openai.api_key_dpapi.size() == 16384,
                   "R1-03 caps: api_key_dpapi capped at 16384 bytes");

        AppConfig utf8_cap;
        // 2047 ASCII bytes + one 3-byte code point: the cap falls INSIDE the
        // sequence, so the cut must retreat to the boundary (2047), never
        // emit a split trailing byte. Same shape for model and the blob.
        const std::string hangul = "\xed\x95\x9c"; // U+D55C 한
        TEST_CHECK(utf8_cap.FromJsonString(
                       "{\"openai\": {\"base_url\": \"" + std::string(2047, 'x') + hangul +
                       "\", \"model\": \"" + std::string(510, 'm') + hangul +
                       "\", \"api_key_dpapi\": \"" + std::string(16383, 'k') + hangul +
                       "\"}}"),
                   "R1-03 caps: a multibyte-at-the-cap block loads");
        TEST_CHECK(utf8_cap.openai.base_url.size() == 2047 &&
                       (utf8_cap.openai.base_url.back() & 0x80) == 0,
                   "R1-03 caps: base_url truncated at the UTF-8 code-point boundary "
                   "(no split sequence)");
        TEST_CHECK(utf8_cap.openai.model.size() == 510 &&
                       (utf8_cap.openai.model.back() & 0x80) == 0,
                   "R1-03 caps: model truncated at the UTF-8 code-point boundary");
        TEST_CHECK(utf8_cap.openai.api_key_dpapi.size() == 16383 &&
                       (utf8_cap.openai.api_key_dpapi.back() & 0x80) == 0,
                   "R1-03 caps: api_key_dpapi truncated at the UTF-8 code-point boundary");

        // Honest values sit far below the caps: untouched.
        AppConfig honest;
        TEST_CHECK(honest.FromJsonString(
                       "{\"openai\": {\"base_url\": \"https://api.openai.com/v1\", "
                       "\"model\": \"gpt-4o-mini\"}}") &&
                       honest.openai.base_url == "https://api.openai.com/v1" &&
                       honest.openai.model == "gpt-4o-mini",
                   "R1-03 caps: honest values pass through verbatim (no behavior change)");
    }

    // ---- R1-03 (d): the same caps on PROFILE ENTRIES (the shared choke point)
    {
        AppConfig entries;
        TEST_CHECK(entries.FromJsonString(
                       "{\"openai_profiles\": [{\"name\": \"p\", \"base_url\": \"" +
                       std::string(2100, 'x') + "\", \"model\": \"" + std::string(600, 'm') +
                       "\", \"api_key_dpapi\": \"" + std::string(17000, 'k') + "\"}], "
                       "\"ui_language\": \"ko\"}"),
                   "R1-03 caps: an oversized entry still loads");
        TEST_CHECK(entries.openai_profiles.size() == 1 &&
                       entries.openai_profiles[0].cfg.base_url.size() == 2048 &&
                       entries.openai_profiles[0].cfg.model.size() == 512 &&
                       entries.openai_profiles[0].cfg.api_key_dpapi.size() == 16384,
                   "R1-03 caps: entry base_url/model/blob capped at the same sizes");
    }

    // ---- R1-03 (e): the digest fail-closed check -----------------------------
    {
        // Malformed digest shapes (writer order: dpapi BEFORE sha256): the
        // whole key pair clears, the block's other fields are untouched.
        const std::string uppercase = [&] {
            std::string v = kValidDigest;
            for (char& c : v) {
                c = static_cast<char>(c - 'a' + 'A');
            }
            return v;
        }();
        const std::string non_hex = std::string(63, 'a') + 'g';
        const char* const malformed[] = {
            "0123456789abcdef", // wrong length
            uppercase.c_str(),  // right length, wrong case
            non_hex.c_str(),    // right length, non-hex
            "",                 // empty digest vouches for nothing
        };
        for (const char* bad : malformed) {
            const std::string doc =
                std::string("{\"openai\": {\"base_url\": \"https://api.openai.com\", ") +
                "\"model\": \"gpt-4o-mini\", \"reasoning_effort\": \"low\", "
                "\"api_key_dpapi\": \"QUJD\", \"api_key_sha256\": \"" + bad +
                "\", \"http_consent_given\": true}}";
            AppConfig block;
            TEST_CHECK(block.FromJsonString(doc) && block.openai.api_key_dpapi.empty() &&
                           block.openai.api_key_sha256.empty(),
                       std::string("R1-03 digest: malformed active-block digest clears the "
                                   "pair (fail-closed): ") +
                           (bad[0] == '\0' ? std::string("<empty>") : std::string(bad)));
            TEST_CHECK(block.openai.base_url == "https://api.openai.com" &&
                           block.openai.model == "gpt-4o-mini" &&
                           block.openai.reasoning_effort == "low" &&
                           block.openai.http_consent_given,
                       "R1-03 digest: clearing the pair leaves the rest of the block intact");
            // The same fail-closed rule runs on profile entries.
            const std::string entry_doc =
                std::string("{\"openai_profiles\": [{\"name\": \"p\", \"base_url\": "
                            "\"https://api.openai.com\", \"model\": \"gpt-4o-mini\", "
                            "\"api_key_dpapi\": \"QUJD\", \"api_key_sha256\": \"") +
                bad + "\"}], \"ui_language\": \"ko\"}";
            AppConfig entry;
            TEST_CHECK(entry.FromJsonString(entry_doc) &&
                           entry.openai_profiles.size() == 1 &&
                           entry.openai_profiles[0].cfg.api_key_dpapi.empty() &&
                           entry.openai_profiles[0].cfg.api_key_sha256.empty(),
                       "R1-03 digest: malformed entry digest clears the pair (fail-closed)");
        }
        // A malformed digest with NO blob beside it stays a clean empty pair.
        AppConfig no_blob;
        TEST_CHECK(no_blob.FromJsonString(
                       "{\"openai\": {\"api_key_sha256\": \"not-a-digest\"}}") &&
                       no_blob.openai.api_key_dpapi.empty() &&
                       no_blob.openai.api_key_sha256.empty(),
                   "R1-03 digest: a malformed digest alone reads as no key material");
        // A well-formed pair round-trips untouched, block and entry alike.
        const std::string pair_doc =
            std::string("{\"openai\": {\"base_url\": \"https://api.openai.com\", "
                        "\"model\": \"gpt-4o-mini\", \"api_key_dpapi\": \"QUJD\", "
                        "\"api_key_sha256\": \"") +
            kValidDigest +
            "\"}, \"openai_profiles\": [{\"name\": \"p\", \"api_key_dpapi\": \"QUJD\", "
            "\"api_key_sha256\": \"" +
            kValidDigest + "\"}], \"ui_language\": \"ko\"}";
        AppConfig good;
        TEST_CHECK(good.FromJsonString(pair_doc) && good.openai.api_key_dpapi == "QUJD" &&
                       good.openai.api_key_sha256 == kValidDigest &&
                       good.openai_profiles.size() == 1 &&
                       good.openai_profiles[0].cfg.api_key_dpapi == "QUJD" &&
                       good.openai_profiles[0].cfg.api_key_sha256 == kValidDigest,
                   "R1-03 digest: a well-formed pair round-trips verbatim");
    }

    // ---- R1-12 (f): the explicit empty-array emission ------------------------
    {
        // The full resurrection-closing loop: a legacy file (no key) migrates
        // to one synthesized profile; the user deletes every profile through
        // the verb; the save emits []; the reload of THAT text keeps the fold
        // empty even with the openai block still configured, and a second
        // save stays []. (Pre-fix-A1, the reload synthesized the profile back.)
        AppConfig migrated;
        TEST_CHECK(migrated.FromJsonString(
                       "{\"ui_language\": \"ko\", \"openai\": {\"base_url\": "
                       "\"https://api.openai.com\", \"model\": \"gpt-4o-mini\"}}") &&
                       migrated.openai_profiles.size() == 1,
                   "R1-12: the pre-fix migration still synthesizes one profile");
        migrated.SetOpenAiProfiles({});
        const std::string saved = migrated.ToJsonString();
        TEST_CHECK(saved.find("\"openai_profiles\": []") != std::string::npos,
                   "R1-12: deleting every profile saves an explicit []");
        AppConfig reloaded;
        TEST_CHECK(reloaded.FromJsonString(saved) && reloaded.openai_profiles.empty(),
                   "R1-12: the reload reads the empty fold (no migration despite the "
                   "configured openai block)");
        TEST_CHECK(reloaded.ToJsonString().find("\"openai_profiles\": []") !=
                       std::string::npos,
                   "R1-12: the re-save keeps the explicit [] (stable round trip)");
        // A never-touched fold keeps the key omitted entirely.
        AppConfig fresh;
        TEST_CHECK(fresh.ToJsonString().find("openai_profiles") == std::string::npos,
                   "R1-12: a never-touched fold omits the key entirely");
        // A non-empty fold load sets the flag too, so deleting down to zero
        // through the verb after any load still saves [].
        AppConfig loaded_nonempty;
        TEST_CHECK(loaded_nonempty.FromJsonString(
                       "{\"openai_profiles\": [{\"name\": \"p\"}], \"ui_language\": \"ko\"}"),
                   "R1-12: a non-empty library loads");
        loaded_nonempty.SetOpenAiProfiles({});
        TEST_CHECK(loaded_nonempty.ToJsonString().find("\"openai_profiles\": []") !=
                       std::string::npos,
                   "R1-12: delete-all after a library load saves the explicit []");
    }

    // ---- R1-03 (g): the migration synthesis inherits the caps ----------------
    {
        // The synthesized profile is BUILT from the parsed `openai` block, so
        // the capped/digest-checked values flow into it for free.
        AppConfig capped;
        TEST_CHECK(capped.FromJsonString(
                       "{\"openai\": {\"base_url\": \"https://api.openai.com\", "
                       "\"model\": \"" +
                       std::string(600, 'm') + "\"}}") &&
                       capped.openai_profiles.size() == 1 &&
                       capped.openai_profiles[0].cfg.model.size() == 512,
                   "R1-03 migration: the synthesized profile inherits the capped model");
        AppConfig bad_key;
        TEST_CHECK(bad_key.FromJsonString(
                       "{\"openai\": {\"base_url\": \"https://api.openai.com\", "
                       "\"model\": \"gpt-4o-mini\", \"api_key_dpapi\": \"QUJD\", "
                       "\"api_key_sha256\": \"not-a-digest\"}}") &&
                       bad_key.openai_profiles.size() == 1 &&
                       bad_key.openai_profiles[0].cfg.api_key_dpapi.empty() &&
                       bad_key.openai_profiles[0].cfg.api_key_sha256.empty() &&
                       bad_key.openai_profiles[0].cfg.base_url ==
                           "https://api.openai.com",
                   "R1-03 migration: the synthesized profile inherits the fail-closed "
                   "pair clearing (blob + digest empty, identity fields intact)");
    }

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] 261122_0001 fix-A1 (R1-02/R1-03/R1-12) passed."
                  << std::endl;
    } else {
        std::cout << "[FAIL] 261122_0001 fix-A1 (R1-02/R1-03/R1-12): "
                  << (g_failed_count - failures_before) << " check(s) failed." << std::endl;
    }
}

// ---------------------------------------------------------------------------
// 261122_0001 B-U2 (builder draw 6): the OpenAI profile row's six StringIds.
//
// The completeness loop in TestR6P5P6I18n already enforces non-empty for every
// StringId below EnumCount in every authored locale (and Get()'s `default:
// return L""` is what makes a missing switch case fail it), so this suite does
// NOT repeat that whole loop. It owns what the shared loop cannot see:
//   (a) the EnumCount total at this unit's boundary (207 -> 213);
//   (b) the insertion order: the six ids sit IMMEDIATELY after
//       BackTransSectionOriginal and immediately before the 261121_0002
//       progress/cancel run, so every later relative adjacency pin (the
//       P6a/P7 run, the P9c-1b run, the P5 EnumCount sentinel) still holds;
//   (c) a targeted non-empty cross-check of exactly these six ids per locale;
//   (d) the English-copy scan over ALL authored tables for the five TEXT ids
//       (the template is excluded: " / " shapes legitimately repeat). A
//       dropped designated initializer keeps the English struct default, which
//       the shared non-empty loop cannot see. An exact "Save"/"Delete"
//       loanword must be whitelisted per locale below, never blanket-allowed;
//   (e) the token pins: exactly one {h} and one {m} in every table's template
//       and exactly one {n} in every table's cap notice. 261122_0001 B-U4's
//       formatter (FormatOpenAiProfileLimitNotice) substitutes EVERY occurrence,
//       so a second token would render as a second number rather than literally
//       — the one-token rule stays the locale tables' contract either way (a
//       duplicated token is a table bug, not a rendering mode).
// ---------------------------------------------------------------------------
void TestOpenAiProfileI18nStrings() {
    std::cout << "[TEST] 261122_0001 B-U2: OpenAI profile row strings (89 locales)..."
              << std::endl;
    const int failures_before = g_failed_count;
    const UiLocale initial = I18n::GetCurrentLocale();
    const auto& locales = GetSupportedUiLocales();
    TEST_CHECK(static_cast<int>(locales.size()) == AuthoredUiLocaleCount(),
               "B-U2: the profile strings are authored for every authored UI locale (count derived)");

    const StringId kIds[] = {
        StringId::OpenAiProfileLabel,
        StringId::OpenAiProfileSave,
        StringId::OpenAiProfileDelete,
        StringId::OpenAiProfileNameTemplate,
        StringId::OpenAiProfileDeleteConfirm,
        StringId::OpenAiProfileLimit,
    };
    const wchar_t* kEn[] = {
        L"Profile",
        L"Save",
        L"Delete",
        L"{h} / {m}",
        L"Delete this profile? The stored API key will be removed too.",
        L"You can save up to {n} profiles. Delete unused profiles to add more.",
    };
    const wchar_t* kKo[] = {
        L"프로필",
        L"저장",
        L"삭제",
        L"{h}의 {m} 모델",
        L"이 프로필을 삭제할까요? 저장된 API 키도 함께 삭제됩니다.",
        L"프로필은 최대 {n}개까지 저장할 수 있습니다. 사용하지 않는 프로필을 삭제해 주세요.",
    };
    // volatile keeps the comparisons non-constant under /W4 (C4127 discipline).
    volatile std::size_t kIdCount = sizeof(kIds) / sizeof(kIds[0]);
    volatile std::size_t kEnCount = sizeof(kEn) / sizeof(kEn[0]);
    volatile std::size_t kKoCount = sizeof(kKo) / sizeof(kKo[0]);
    TEST_CHECK(kIdCount == 6 && kEnCount == kIdCount && kKoCount == kIdCount,
               "B-U2: the inventory is the six profile ids with one English and one Korean expectation each");

    // ---- (a) EnumCount: 207 -> 213 at this unit's boundary; 213 -> 221 after
    // the 261122_0002 Phase-2 i18n worker appended the 8 translation-card ids;
    // 221 -> 228 after the 261122_0002 Phase-3 i18n worker appended the 7
    // settings-window redesign ids; 228 -> 247 after the 261122_0002 Phase-3
    // micro-pass appended the 19 settings-hub / cheat-sheet ids; 247 -> 248
    // after 261123_0001 appended the 1 user-model load-failure hint id;
    // 250 -> 251 after 261124_0001 appended the 2 model-load-failed ids --
    volatile int enum_count = static_cast<int>(StringId::EnumCount);
    // 261229_0003 R1 (fix 3): PromptEmptyNotice at the enum tail: 481 -> 482.
    // 261230 prompt-reference ids: EnumCount 490 -> 492.
    TEST_CHECK(enum_count == 450,
               "B-U2: StringId::EnumCount is 364 (207 + the six OpenAI profile ids + the 8 261122_0002 Phase-2 translation-card editor ids + the 7 261122_0002 Phase-3 settings-window redesign ids + the 19 261122_0002 Phase-3 micro-pass ids + the 1 261123_0001 user-model load-failure hint id + the 1 261123_0001 Unit-C local-context checkbox id + the 2 261124_0001 model-load-failed ids + the 18 261128_0001 sampling-i18n ids + the 1 261128_0001 fix-r1 hotkey section-header id + the 4 261128_0001 fix-r1-remaining ids + the 1 261128_0001 final-completion save-failure id + the 1 261204 SP1-09 host-unsupported id + the 1 261205_0002 heart-links id + the 27 261205_0002 prompt-editor-v2 ids + the 1 261205_0002 S6 model-identity id + the 20 261206_0001 Wave 1C ids)");

    // ---- (b) insertion order ----------------------------------------------
    // BackTransSectionOriginal + 1 == the first profile id, the six ids are a
    // contiguous run, and the run ENDS where the pre-existing progress/cancel
    // run begins. The P5 sentinel witness is that every LATER id shifted by
    // the same +6 instead of drifting; since 261122_0002 it sat at
    // EnumCount - 35, at EnumCount - 36 since 261123_0001, at EnumCount
    // - 37 since 261123_0001 Unit-C, at EnumCount - 57 since 261128_0001, at
    // EnumCount - 58 since 261128_0001 fix-r1, at EnumCount - 62 since the
    // 4 fix-r1-remaining ids, at EnumCount - 92 since the 261128_0001
    // final-completion save-failure id, and at EnumCount - 93 since the
    // 261204 SP1-09 host-unsupported id (the same session's MT3 block added
    // two ids before it, so that step did not change the offset).
    // (the 8 Phase-2 + the 7 Phase-3 + the 19 Phase-3 micro-pass + the 1
    // 261123_0001 hint + the 1 261123_0001 Unit-C + the 2 261124_0001
    // model-load-failed + the 18 261128_0001 sampling-i18n ids + the 1 261128_0001 fix-r1 hotkey section-header id + the 4 261128_0001 fix-r1-remaining ids + the 1 261128_0001 final-completion save-failure id now close the
    // enum tail).
    volatile int back_original = static_cast<int>(StringId::BackTransSectionOriginal);
    volatile int profile_label = static_cast<int>(StringId::OpenAiProfileLabel);
    volatile int profile_save = static_cast<int>(StringId::OpenAiProfileSave);
    volatile int profile_delete = static_cast<int>(StringId::OpenAiProfileDelete);
    volatile int profile_template = static_cast<int>(StringId::OpenAiProfileNameTemplate);
    volatile int profile_confirm = static_cast<int>(StringId::OpenAiProfileDeleteConfirm);
    volatile int profile_limit = static_cast<int>(StringId::OpenAiProfileLimit);
    volatile int progress_after = static_cast<int>(StringId::BadgeTranslatingProgress);
    volatile int p5_sentinel = static_cast<int>(StringId::LanguageSearchNoMatch);
    TEST_CHECK(profile_label == back_original + 1 &&
                   profile_save == profile_label + 1 &&
                   profile_delete == profile_save + 1 &&
                   profile_template == profile_delete + 1 &&
                   profile_confirm == profile_template + 1 &&
                   profile_limit == profile_confirm + 1 &&
                   progress_after == profile_limit + 1 &&
                   p5_sentinel == enum_count - 249,
               "B-U2: the six profile ids are contiguous right after "
               "BackTransSectionOriginal and right before the 261121_0002 "
               "progress/cancel run, so the P5 sentinel witness (EnumCount - 281) "
               "and every relative adjacency pin still hold");

    // ---- (c) the designed English and Korean values, verbatim --------------
    I18n::SetLocale(UiLocale::English);
    int en_mismatch = 0;
    for (std::size_t i = 0; i < kIdCount; ++i) {
        if (I18n::Get(kIds[i]) != kEn[i]) {
            ++en_mismatch;
        }
    }
    TEST_CHECK(en_mismatch == 0,
               "B-U2 en: all six values are the authored English literals (the "
               "positional table landed on the six matching struct slots)");
    I18n::SetLocale(UiLocale::Korean);
    int ko_mismatch = 0;
    for (std::size_t i = 0; i < kIdCount; ++i) {
        if (I18n::Get(kIds[i]) != kKo[i]) {
            ++ko_mismatch;
        }
    }
    TEST_CHECK(ko_mismatch == 0,
               "B-U2 ko: all six Korean values match the authored literals verbatim");

    // ---- (d) English-copy scan + (e) token pins, one pass over 89 tables ---
    struct LoanwordWhitelist {
        UiLocale locale;
        StringId id;
    };
    const LoanwordWhitelist kWhitelist[] = {
        // Filipino (Taglish table: "I-download", "naka-install", "Modelo"):
        // "profile" IS the borrowed English word here, so this one exact match
        // is authored, not a missed translation. No other locale is allowed an
        // exact English copy of any text-bearing profile id.
        {UiLocale::Filipino, StringId::OpenAiProfileLabel},
    };
    const int kTextIds[] = {0, 1, 2, 4, 5};
    int non_empty = 0;
    int english_copy = 0;
    int whitelist_hits = 0;
    int token_bad = 0;
    for (const UiLocaleEntry& entry : locales) {
        I18n::SetLocale(entry.locale);
        bool all_non_empty = true;
        for (std::size_t i = 0; i < kIdCount; ++i) {
            if (I18n::Get(kIds[i]).empty()) {
                all_non_empty = false;
            }
        }
        if (all_non_empty) {
            ++non_empty;
        }
        for (int i : kTextIds) {
            const std::wstring value = I18n::Get(kIds[i]);
            if (entry.locale == UiLocale::English || value != kEn[i]) {
                continue;
            }
            bool whitelisted = false;
            for (const LoanwordWhitelist& allow : kWhitelist) {
                if (allow.locale == entry.locale && allow.id == kIds[i]) {
                    whitelisted = true;
                }
            }
            if (whitelisted) {
                ++whitelist_hits;
            } else {
                ++english_copy;
            }
        }
        const std::wstring name_template = I18n::Get(StringId::OpenAiProfileNameTemplate);
        const std::wstring cap_notice = I18n::Get(StringId::OpenAiProfileLimit);
        const auto exactly_one = [](const std::wstring& hay, const wchar_t* token) {
            const std::size_t first = hay.find(token);
            return first != std::wstring::npos &&
                   hay.find(token, first + std::wstring(token).size()) == std::wstring::npos;
        };
        if (!exactly_one(name_template, L"{h}") || !exactly_one(name_template, L"{m}") ||
            !exactly_one(cap_notice, L"{n}")) {
            ++token_bad;
        }
    }
    I18n::SetLocale(initial); // suite-state hygiene
    TEST_CHECK(non_empty == static_cast<int>(locales.size()),
               "B-U2: the six profile ids resolve non-empty in every authored locale "
               "(on top of the shared EnumCount completeness loop)");
    TEST_CHECK(english_copy == 0,
               "B-U2: no authored table falls back to the English profile text (the one "
               "whitelisted Taglish loanword excepted; a placeholder copy fails here)");
    TEST_CHECK(static_cast<int>(whitelist_hits) ==
                   static_cast<int>(sizeof(kWhitelist) / sizeof(kWhitelist[0])),
               "B-U2: every loanword whitelist entry is still a LIVE exact match (a stale "
               "entry would silently re-open the fallback hole)");
    TEST_CHECK(token_bad == 0,
               "B-U2: every table keeps exactly one {h} and one {m} in the name template "
               "and exactly one {n} in the cap notice");

    // ---- (f) designator presence + the English positional slot -------------
    std::string i18n_src;
    if (!ReadRepoSrc(L"src\\i18n_tables.cpp", i18n_src)) {
        TEST_CHECK(false, "B-U2: src/i18n_tables.cpp must be readable for the designator-presence pin");
    } else {
        const char* kFields[] = {
            "openai_profile_label",
            "openai_profile_save",
            "openai_profile_delete",
            "openai_profile_name_template",
            "openai_profile_delete_confirm",
            "openai_profile_limit",
        };
        const std::size_t kExpectedDesignators =
            static_cast<std::size_t>(AuthoredUiLocaleCount() - 1);
        int field_short = 0;
        for (const char* field : kFields) {
            const std::string designator = std::string("    .") + field + " = ";
            std::size_t count = 0;
            for (std::size_t at = i18n_src.find(designator); at != std::string::npos;
                 at = i18n_src.find(designator, at + 1)) {
                ++count;
            }
            if (count != kExpectedDesignators) {
                ++field_short;
            }
        }
        TEST_CHECK(field_short == 0,
                   "B-U2: each of the six fields is designated in exactly one table per "
                   "authored locale (the positional English one excepted) - no locale "
                   "inherits the English default (count derived from the gate)");

        const std::string table_open = "const LocalizedStrings kStringsEnglish = {";
        const std::size_t table_at = i18n_src.find(table_open);
        TEST_CHECK(table_at != std::string::npos,
                   "B-U2: the English positional table is locatable");
        if (table_at != std::string::npos) {
            const std::size_t table_end = i18n_src.find("\n};", table_at);
            const std::string body = i18n_src.substr(table_at, table_end - table_at);
            const std::size_t p_original = body.find("L\"Original text\",");
            const std::size_t p_label = body.find("L\"Profile\",");
            const std::size_t p_save = body.find("L\"Save\",");
            const std::size_t p_delete = body.find("L\"Delete\",");
            const std::size_t p_template = body.find("L\"{h} / {m}\",");
            const std::size_t p_confirm =
                body.find("L\"Delete this profile? The stored API key will be removed too.\",");
            const std::size_t p_limit = body.find(
                "L\"You can save up to {n} profiles. Delete unused profiles to add more.\",");
            const std::size_t p_progress = body.find("{c}/{t}");
            TEST_CHECK(p_original != std::string::npos && p_label != std::string::npos &&
                           p_save != std::string::npos && p_delete != std::string::npos &&
                           p_template != std::string::npos && p_confirm != std::string::npos &&
                           p_limit != std::string::npos && p_progress != std::string::npos &&
                           p_original < p_label && p_label < p_save && p_save < p_delete &&
                           p_delete < p_template && p_template < p_confirm &&
                           p_confirm < p_limit && p_limit < p_progress,
                       "B-U2 en: the six literals sit between \"Original text\" and the "
                       "progress/cancel run in the positional table (slot-for-slot with "
                       "the struct block)");
        }
    }

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] 261122_0001 B-U2 OpenAI profile i18n pins passed." << std::endl;
    } else {
        std::cout << "[FAIL] 261122_0001 B-U2 OpenAI profile i18n pins: "
                  << (g_failed_count - failures_before) << " check(s) failed." << std::endl;
    }
}

// ===========================================================================
// 261122_0001 B-U4 (builder draw 8; design-pick items 4 + 9): the OpenAI
// settings dialog's PROFILE-ROW BEHAVIOR and the fold that carries the staged
// library out of the modal loop.
//
// Boundary, stated honestly (see the unit report): the dialog proc itself needs
// a live HWND (DialogBoxIndirectParamW) and this suite has no dialog harness, so
// the checks split in two layers —
//   (A) the PURE seams the proc calls, driven directly with real values: the
//       combo label plan, the save/upsert plan (identity match / unique derived
//       name / cap refusal), the {n} limit-notice formatter, the key-pair matrix
//       (REAL DPAPI + REAL digest), and the reasoning re-seed rule (risk R3);
//   (B) SOURCE-STRUCTURE pins for the wiring that only exists inside the proc:
//       the WM_INITDIALOG seed, CBN_SELCHANGE, the two button cases, the
//       IDOK / IDCANCEL / [설정 삭제] fold semantics and the "the dialog never
//       writes the library to disk" rule.
// Layer (B) asserts the shape, not the runtime: a live-dialog smoke test of the
// picker/confirmation boxes stays a manual QA item.
// ===========================================================================
void TestOpenAiProfileDialogBehavior() {
    std::cout << "[TEST] 261122_0001 B-U4: OpenAI profile dialog behavior + fold..."
              << std::endl;
    const int failures_before = g_failed_count;
    namespace eb = emebalachat;

    // ---- (A1) the combo label plan ---------------------------------------
    {
        const std::string kTemplate = "{h} / {m}";
        const std::string kFallback = "Profile";
        const std::vector<OpenAiProfile> library{
            MakeProfile("openai / gpt-4o-mini", "https://api.openai.com", "gpt-4o-mini"),
            MakeProfile("local llama", "http://localhost:8000", "llama-3"),
        };
        const std::vector<std::string> labels =
            eb::PlanOpenAiProfileComboLabels(library, kTemplate, kFallback);
        TEST_CHECK(labels.size() == library.size(),
                   "B-U4 combo: one label per library entry (index identity)");
        TEST_CHECK(labels.size() == 2 && labels[0] == "openai / gpt-4o-mini" &&
                       labels[1] == "local llama",
                   "B-U4 combo: a stored name is shown VERBATIM (library order, never "
                   "re-derived from the endpoint)");

        // A nameless entry (hand-edited / older file) still gets a usable row:
        // the name the save path would derive, from the endpoint.
        const std::vector<OpenAiProfile> nameless{
            MakeProfile("", "https://api.openai.com", "gpt-4o-mini")};
        const std::vector<std::string> derived =
            eb::PlanOpenAiProfileComboLabels(nameless, kTemplate, kFallback);
        TEST_CHECK(derived.size() == 1 && derived[0] == "openai / gpt-4o-mini",
                   "B-U4 combo: a nameless entry falls back to the derived name");

        // ... and an entry with neither name nor endpoint falls back to the
        // localized Profile label (a closed combo never shows a blank row).
        const std::vector<OpenAiProfile> blank{MakeProfile("", "", "")};
        const std::vector<std::string> fallback =
            eb::PlanOpenAiProfileComboLabels(blank, kTemplate, kFallback);
        TEST_CHECK(fallback.size() == 1 && fallback[0] == kFallback,
                   "B-U4 combo: a fully empty entry shows the Profile fallback label");
        TEST_CHECK(eb::PlanOpenAiProfileComboLabels({}, kTemplate, kFallback).empty(),
                   "B-U4 combo: an empty library yields no labels");

        // Ordering is the library's, not sorted: the picker index must stay the
        // library index (that is what the select/save/delete paths address).
        const std::vector<OpenAiProfile> unsorted{
            MakeProfile("zeta", "https://zeta.example", "z"),
            MakeProfile("alpha", "https://alpha.example", "a"),
        };
        const std::vector<std::string> unsorted_labels =
            eb::PlanOpenAiProfileComboLabels(unsorted, kTemplate, kFallback);
        TEST_CHECK(unsorted_labels.size() == 2 && unsorted_labels[0] == "zeta" &&
                       unsorted_labels[1] == "alpha",
                   "B-U4 combo: labels keep LIBRARY order (never sorted)");
    }

    // ---- (A2) display sanitize before derivation (R2-M/G-02 precedent) ----
    {
        // The bidi override / isolate marks and the control characters that
        // must never reach a combo row or a derived name.
        const std::string kRlo = "\xE2\x80\xAE";  // U+202E RIGHT-TO-LEFT OVERRIDE
        const std::string kLri = "\xE2\x81\xA6";  // U+2066 LEFT-TO-RIGHT ISOLATE
        TEST_CHECK(eb::SanitizeOpenAiProfileDisplayText("a" + kRlo + "b") == "ab",
                   "B-U4 sanitize: U+202E is dropped whole (never reordered)");
        TEST_CHECK(eb::SanitizeOpenAiProfileDisplayText("a" + kLri + "b") == "ab",
                   "B-U4 sanitize: U+2066 is dropped whole");
        // Invisible FORMAT characters are dropped whole; control characters (C0)
        // collapse to ONE space — that is the R2-M/G-02 pass-1 contract this
        // helper reuses (a name must stay a single readable line, never carry
        // the control itself).
        TEST_CHECK(eb::SanitizeOpenAiProfileDisplayText("a\x01\x02" "b") == "a b",
                   "B-U4 sanitize: a C0 control run collapses to one space");
        TEST_CHECK(eb::SanitizeOpenAiProfileDisplayText("a\nb") == "a b",
                   "B-U4 sanitize: a newline can never reach a name/row");
        // NO key masking happens on this path: with no key argument the mask
        // pass is skipped by construction, so a key-shaped name is untouched.
        TEST_CHECK(eb::SanitizeOpenAiProfileDisplayText("sk-abcdefghijklmnop") ==
                       "sk-abcdefghijklmnop",
                   "B-U4 sanitize: the display path never masks (no key is involved)");
        TEST_CHECK(eb::SanitizeOpenAiProfileDisplayText("openai / gpt-4o") ==
                       "openai / gpt-4o",
                   "B-U4 sanitize: ordinary text passes through unchanged");

        // The sanitize runs BEFORE the name derivation, so a bidi mark in the
        // endpoint or the model cannot land in the stored name.
        const std::vector<OpenAiProfile> dirty{
            MakeProfile("", "https://api.open" + kRlo + "ai.com", "gpt" + kLri + "-4o")};
        const std::vector<std::string> labels =
            eb::PlanOpenAiProfileComboLabels(dirty, "{h} / {m}", "Profile");
        TEST_CHECK(labels.size() == 1 && labels[0] == "openai / gpt-4o",
                   "B-U4 sanitize: a derived label carries neither bidi mark");
        // No raw DPAPI digest / key stand-in is ever shown; the label is text.
        TEST_CHECK(labels.size() == 1 && labels[0].find("QUJD") == std::string::npos,
                   "B-U4 combo: the key material is never part of a label");
    }

    // ---- (A3) the save plan: upsert keeps the name -----------------------
    {
        OpenAiConfig candidate;
        candidate.base_url = "HTTPS://API.OPENAI.COM"; // case-different, same identity
        candidate.model = "gpt-4o-mini";              // model compare is case-SENSITIVE
        candidate.reasoning_effort = "high";
        candidate.api_key_dpapi = "bmV3LWJsb2I=";
        candidate.api_key_sha256 = std::string(64, 'b');
        candidate.http_consent_given = true;

        const std::vector<OpenAiProfile> library{
            MakeProfile("openai / gpt-4o-mini", "https://api.openai.com", "gpt-4o-mini"),
            MakeProfile("local llama", "http://localhost:8000", "llama-3"),
        };
        std::vector<OpenAiProfile> saved;
        std::size_t index = 999;
        TEST_CHECK(eb::PlanOpenAiProfileSave(library, candidate, "{h} / {m}", saved, index),
                   "B-U4 save: a matching identity is applied (never refused)");
        TEST_CHECK(saved.size() == library.size(),
                   "B-U4 save: an upsert does not grow the library (no combo growth)");
        TEST_CHECK(index == 0 && saved[0].name == "openai / gpt-4o-mini",
                   "B-U4 save: the matched entry KEEPS its name (identity by "
                   "base_url ASCII-case-insensitively + model exactly)");
        TEST_CHECK(saved[0].cfg.base_url == candidate.base_url &&
                       saved[0].cfg.model == candidate.model &&
                       saved[0].cfg.reasoning_effort == "high" &&
                       saved[0].cfg.api_key_dpapi == candidate.api_key_dpapi &&
                       saved[0].cfg.api_key_sha256 == candidate.api_key_sha256 &&
                       saved[0].cfg.http_consent_given,
                   "B-U4 save: the matched entry's cfg is replaced WHOLESALE (every "
                   "field, incl. the pair + consent)");
        TEST_CHECK(saved[1].name == library[1].name &&
                       saved[1].cfg.base_url == library[1].cfg.base_url,
                   "B-U4 save: the other entries are untouched");

        // A model-case difference is a DIFFERENT model: append, not upsert.
        OpenAiConfig other = candidate;
        other.model = "GPT-4O-MINI";
        std::vector<OpenAiProfile> appended;
        std::size_t appended_index = 0;
        TEST_CHECK(eb::PlanOpenAiProfileSave(library, other, "{h} / {m}", appended,
                                             appended_index),
                   "B-U4 save: a different model id is applied as an append");
        TEST_CHECK(appended.size() == library.size() + 1 &&
                       appended_index == library.size(),
                   "B-U4 save: the append lands last and reports its own index");
    }

    // ---- (A4) the save plan: the derived, de-duplicated name -------------
    {
        const std::vector<OpenAiProfile> library{
            MakeProfile("openai / gpt-4o", "https://api.openai.com", "gpt-4o")};
        OpenAiConfig candidate;
        candidate.base_url = "https://api.openai.com";
        candidate.model = "gpt-4o-mini";
        candidate.reasoning_effort = "";
        std::vector<OpenAiProfile> saved;
        std::size_t index = 0;
        TEST_CHECK(eb::PlanOpenAiProfileSave(library, candidate, "{h} / {m}", saved, index),
                   "B-U4 name: a new identity is appended");
        TEST_CHECK(index == 1 && saved.size() == 2,
                   "B-U4 name: the appended entry is the library's last one");
        // The template substitutes the host ABBREVIATION (second-to-last label)
        // and the model — the design-pick §7 derivation, template-driven so the
        // saved name follows the UI locale once.
        TEST_CHECK(saved.size() == 2 && saved[1].name == "openai / gpt-4o-mini",
                   "B-U4 name: the display name is derived from host abbrev + model via "
                   "the localized template");
        TEST_CHECK(saved.size() == 2 && saved[1].cfg.base_url == candidate.base_url &&
                       saved[1].cfg.model == candidate.model,
                   "B-U4 name: the stored cfg keeps the RAW endpoint (only the name is "
                   "derived from sanitized copies)");

        // A template from another locale (Korean style, the real StringId form)
        // is honored verbatim.
        std::vector<OpenAiProfile> ko_saved;
        std::size_t ko_index = 0;
        TEST_CHECK(eb::PlanOpenAiProfileSave(library, candidate, "{h}의 {m} 모델", ko_saved,
                                             ko_index),
                   "B-U4 name: the save applies with a non-ASCII template");
        TEST_CHECK(ko_saved.size() == 2 && ko_saved[1].name == "openai의 gpt-4o-mini 모델",
                   "B-U4 name: the localized template's own connector is used");

        // Name collision: the SAME derived base on a different identity gets
        // the " (2)" de-duplication (two rows must never read identically).
        const std::vector<OpenAiProfile> collided{
            MakeProfile("openai / gpt-4o-mini", "https://api.openai.com", "gpt-4o")};
        std::vector<OpenAiProfile> unique_saved;
        std::size_t unique_index = 0;
        TEST_CHECK(eb::PlanOpenAiProfileSave(collided, candidate, "{h} / {m}",
                                             unique_saved, unique_index),
                   "B-U4 name: a colliding name does not refuse the save");
        TEST_CHECK(unique_saved.size() == 2 && unique_saved[1].name == "openai / gpt-4o-mini (2)",
                   "B-U4 name: a name collision resolves through \" (2)\"");

        // The derived name is bidi-free even when the endpoint carries a mark.
        OpenAiConfig dirty = candidate;
        dirty.model = "gpt-4o\xE2\x80\xAE-mini";
        std::vector<OpenAiProfile> dirty_saved;
        std::size_t dirty_index = 0;
        TEST_CHECK(eb::PlanOpenAiProfileSave(library, dirty, "{h} / {m}", dirty_saved,
                                             dirty_index),
                   "B-U4 name: a bidi-marked model still saves");
        TEST_CHECK(dirty_saved.size() == 2 &&
                       dirty_saved[1].name.find("\xE2\x80\xAE") == std::string::npos &&
                       dirty_saved[1].name == "openai / gpt-4o-mini",
                   "B-U4 name: the derived name is sanitized (strip before derivation)");
    }

    // ---- (A5) the cap: refuse the append, leave the library untouched ----
    {
        std::vector<OpenAiProfile> full;
        for (std::size_t i = 0; i < kMaxOpenAiProfiles; ++i) {
            full.push_back(MakeProfile("profile " + std::to_string(i),
                                       "https://host" + std::to_string(i) + ".example",
                                       "model-" + std::to_string(i)));
        }
        TEST_CHECK(full.size() == 32 && kMaxOpenAiProfiles == 32,
                   "B-U4 cap: the pinned cap is 32 profiles");

        OpenAiConfig append_candidate;
        append_candidate.base_url = "https://new-host.example";
        append_candidate.model = "brand-new-model";
        std::vector<OpenAiProfile> refused;
        std::size_t refused_index = 999;
        const bool applied =
            eb::PlanOpenAiProfileSave(full, append_candidate, "{h} / {m}", refused,
                                      refused_index);
        TEST_CHECK(!applied,
                   "B-U4 cap: an append at the cap is REFUSED (the dialog then shows "
                   "the localized limit notice)");
        TEST_CHECK(refused.size() == full.size() && ProfileVectorsEqual(refused, full),
                   "B-U4 cap: the refused save leaves the library BYTE-IDENTICAL");

        // An UPSERT into the same full library is still allowed: the cap only
        // bounds the number of entries, not the right to edit one.
        OpenAiConfig upsert_candidate;
        upsert_candidate.base_url = "https://host7.example";
        upsert_candidate.model = "model-7";
        upsert_candidate.reasoning_effort = "low";
        std::vector<OpenAiProfile> upserted;
        std::size_t upserted_index = 999;
        TEST_CHECK(eb::PlanOpenAiProfileSave(full, upsert_candidate, "{h} / {m}", upserted,
                                             upserted_index),
                   "B-U4 cap: editing an existing entry at the cap still applies");
        TEST_CHECK(upserted.size() == full.size() && upserted_index == 7 &&
                       upserted[7].cfg.reasoning_effort == "low" &&
                       upserted[7].name == full[7].name,
                   "B-U4 cap: the in-place edit keeps the count, index and name");
    }

    // ---- (A6) the limit notice: the {n} substitution ---------------------
    {
        const std::wstring notice =
            eb::FormatOpenAiProfileLimitNotice(L"max {n} profiles", kMaxOpenAiProfiles);
        TEST_CHECK(notice == L"max 32 profiles",
                   "B-U4 notice: {n} is replaced with the cap number");
        TEST_CHECK(eb::FormatOpenAiProfileLimitNotice(L"a {n} b {n} c", 7) == L"a 7 b 7 c",
                   "B-U4 notice: every occurrence is substituted");
        TEST_CHECK(eb::FormatOpenAiProfileLimitNotice(L"no token here", 7) ==
                       L"no token here",
                   "B-U4 notice: a token-free message is returned unchanged");
        TEST_CHECK(eb::FormatOpenAiProfileLimitNotice(L"{n}", 0).empty() == false &&
                       eb::FormatOpenAiProfileLimitNotice(L"{n}", 0) == L"0",
                   "B-U4 notice: the substitution is numeric, not padded");

        // The REAL localized notice carries the token, so the production call
        // site (I18n::Get(StringId::OpenAiProfileLimit) + the cap) renders a
        // number instead of a literal "{n}".
        const UiLocale initial = I18n::GetCurrentLocale();
        I18n::SetLocale(UiLocale::English);
        const std::wstring en = I18n::Get(StringId::OpenAiProfileLimit);
        I18n::SetLocale(initial); // suite-state hygiene
        TEST_CHECK(en.find(L"{n}") != std::wstring::npos,
                   "B-U4 notice: the en OpenAiProfileLimit string carries the {n} token");
        TEST_CHECK(eb::FormatOpenAiProfileLimitNotice(en, kMaxOpenAiProfiles)
                           .find(L"{n}") == std::wstring::npos &&
                       eb::FormatOpenAiProfileLimitNotice(en, kMaxOpenAiProfiles)
                               .find(L"32") != std::wstring::npos,
                   "B-U4 notice: the en notice renders the cap (no literal token left)");
    }

    // ---- (A7) the key-pair matrix (real DPAPI, real digest) --------------
    {
        // The masked-placeholder predicate itself (shared by IDOK, the fetch
        // probe and the profile save). 261122_0001 fix-D (R1-14): EXACT
        // compare against the RENDERED mask — the old suffix heuristic kept
        // the old pair for ANY typed key ending in "***".
        TEST_CHECK(eb::IsMaskedPlaceholder("abcdef***", "abcdef***"),
                   "B-U4 key: the exact rendered mask text is recognized");
        TEST_CHECK(!eb::IsMaskedPlaceholder("abcdef***", "sk-oth***") &&
                       !eb::IsMaskedPlaceholder("abcdef***", "") &&
                       !eb::IsMaskedPlaceholder("sk-live-abc***", "abcdef***") &&
                       !eb::IsMaskedPlaceholder("", "abcdef***"),
                   "B-U4 key: any other text — a different mask, an empty rendered "
                   "mask, a typed key that merely ends in ***, an empty edit — is "
                   "NOT the placeholder");

        const std::string kPlaintext = "sk-live-0123456789abcdef";
        std::string expected_digest;
        TEST_CHECK(OpenAiSha256Hex(kPlaintext, expected_digest),
                   "B-U4 key: the reference digest is computable");
        OpenAiConfig existing;
        existing.base_url = "https://api.openai.com";
        std::string existing_edit = kPlaintext;
        TEST_CHECK(ProtectOpenAiApiKey(existing_edit, existing.api_key_dpapi),
                   "B-U4 key: the reference pair is protectable (DPAPI available)");
        OpenAiSha256Hex(kPlaintext, existing.api_key_sha256);
        TEST_CHECK(eb::OpenAiKeyPairIntegrityOk(existing),
                   "B-U4 key: the reference pair passes the REQ-050 integrity check");
        TEST_CHECK(eb::RenderedOpenAiKeyPlaceholder(existing) ==
                       MaskOpenAiApiKey(kPlaintext),
                   "B-U4 key: the rendered placeholder reproduces the dialog's seeded "
                   "mask text exactly (the exact-compare ruler)");

        // (i) masked placeholder -> the pair is KEPT verbatim.
        {
            OpenAiConfig out;
            std::string edit = MaskOpenAiApiKey(kPlaintext);
            TEST_CHECK(eb::ResolveOpenAiProfileKeyPair(edit, existing, out),
                       "B-U4 key[i]: a masked placeholder resolves without error");
            TEST_CHECK(out.api_key_dpapi == existing.api_key_dpapi &&
                           out.api_key_sha256 == existing.api_key_sha256,
                       "B-U4 key[i]: the masked placeholder KEEPS the existing pair");
            TEST_CHECK(edit == MaskOpenAiApiKey(kPlaintext),
                       "B-U4 key[i]: the placeholder (display text, not a secret) is "
                       "left as it is");
            TEST_CHECK(out.api_key_dpapi != kPlaintext &&
                           out.api_key_dpapi.find(kPlaintext) == std::string::npos,
                       "B-U4 key[i]: the stored blob is never the cleartext");
        }

        // (ii) a typed key -> digest BEFORE protect, cleartext scrubbed.
        {
            OpenAiConfig out;
            std::string edit = kPlaintext;
            TEST_CHECK(eb::ResolveOpenAiProfileKeyPair(edit, existing, out),
                       "B-U4 key[ii]: a typed key resolves without error");
            TEST_CHECK(out.api_key_sha256 == expected_digest,
                       "B-U4 key[ii]: the digest is SHA-256 of the TYPED key "
                       "(digest-before-protect)");
            TEST_CHECK(!out.api_key_dpapi.empty() &&
                           out.api_key_dpapi.find(kPlaintext) == std::string::npos &&
                           out.api_key_sha256.find(kPlaintext) == std::string::npos,
                       "B-U4 key[ii]: the pair carries no plaintext (opaque blob + "
                       "digest only)");
            TEST_CHECK(eb::OpenAiKeyPairIntegrityOk(out),
                       "B-U4 key[ii]: the produced pair verifies (the key is usable, "
                       "not refused forever)");
            bool scrubbed = true;
            for (const char c : edit) {
                if (c != '\0') scrubbed = false;
            }
            TEST_CHECK(scrubbed,
                       "B-U4 key[ii]: the edit buffer is SecureZeroMemory'd (no "
                       "plaintext survives in reachable state)");
        }

        // (iii) an empty edit -> no pair (a cleared key clears the profile's).
        {
            OpenAiConfig out = existing;
            std::string edit;
            TEST_CHECK(eb::ResolveOpenAiProfileKeyPair(edit, existing, out),
                       "B-U4 key[iii]: an empty edit resolves without error");
            TEST_CHECK(out.api_key_dpapi.empty() && out.api_key_sha256.empty(),
                       "B-U4 key[iii]: an empty edit stores NO pair (it never "
                       "resurrects the previous profile's key)");
        }

        // (iv) mask-shaped text with NO pair behind it -> typed input
        // (fix-D R1-14): with an empty `existing` the dialog rendered no
        // placeholder, so nothing can compare equal to one — the edit is
        // digested as a key either way.
        {
            OpenAiConfig none;
            OpenAiConfig out;
            std::string edit = "***";
            TEST_CHECK(!eb::IsMaskedPlaceholder(
                           edit, eb::RenderedOpenAiKeyPlaceholder(none)),
                       "B-U4 key[iv]: with no pair there is no rendered mask to equal");
            TEST_CHECK(eb::ResolveOpenAiProfileKeyPair(edit, none, out),
                       "B-U4 key[iv]: a 3-character mask is digested as typed input");
            TEST_CHECK(!out.api_key_dpapi.empty(),
                       "B-U4 key[iv]: ... so the edit is treated as a typed key");
        }
        {
            OpenAiConfig none;
            OpenAiConfig out;
            std::string edit = "abcdef***";
            std::string literal_digest;
            OpenAiSha256Hex(edit, literal_digest);
            TEST_CHECK(eb::ResolveOpenAiProfileKeyPair(edit, none, out),
                       "B-U4 key[iv]: mask-shaped text with an EMPTY existing pair "
                       "resolves as typed input");
            TEST_CHECK(!out.api_key_dpapi.empty() &&
                           out.api_key_sha256 == literal_digest,
                       "B-U4 key[iv]: ... and stores the LITERAL text's pair (nothing "
                       "to keep — there is no rendered mask without a pair)");
        }

        // No plaintext anywhere in the library the dialog would stage.
        {
            std::string edit = kPlaintext;
            OpenAiConfig candidate;
            candidate.base_url = "https://api.openai.com";
            candidate.model = "gpt-4o-mini";
            TEST_CHECK(eb::ResolveOpenAiProfileKeyPair(edit, existing, candidate) &&
                           candidate.api_key_sha256 == expected_digest,
                       "B-U4 key: the save-path candidate carries the protected pair");
            std::vector<OpenAiProfile> out_library;
            std::size_t index = 0;
            TEST_CHECK(eb::PlanOpenAiProfileSave({}, candidate, "{h} / {m}", out_library,
                                                 index),
                       "B-U4 key: the candidate saves into an empty library");
            bool leak = false;
            for (const OpenAiProfile& profile : out_library) {
                if (profile.name.find(kPlaintext) != std::string::npos ||
                    profile.cfg.base_url.find(kPlaintext) != std::string::npos ||
                    profile.cfg.model.find(kPlaintext) != std::string::npos ||
                    profile.cfg.api_key_dpapi.find(kPlaintext) != std::string::npos ||
                    profile.cfg.api_key_sha256.find(kPlaintext) != std::string::npos ||
                    profile.cfg.reasoning_effort.find(kPlaintext) != std::string::npos) {
                    leak = true;
                }
            }
            TEST_CHECK(!leak,
                       "B-U4 key: no string field of the staged library contains the "
                       "cleartext key");
        }
    }

    // ---- (A8) the reasoning re-seed rule (risk R3) -----------------------
    {
        std::string value = "stale";
        bool pending = false;
        eb::PlanOpenAiReasoningReseed("xhigh", value, pending);
        TEST_CHECK(value == "xhigh" && pending,
                   "R3: a selected profile's non-empty effort is carried as PENDING "
                   "(the F-4 convention, so a server extension survives)");
        eb::PlanOpenAiReasoningReseed("", value, pending);
        TEST_CHECK(value.empty() && !pending,
                   "R3: an empty saved effort re-seeds as the server default, not pending");

        // The end-to-end consequence, through the REAL combo planner: a
        // standard value is shown immediately; a value outside the fallback
        // ladder stays pending until a catalog advertises it, and survives to
        // the save path. (261229_0002 W5 moved xhigh/max INTO the fallback, so
        // the extension case uses a value outside the 7-rung ladder.)
        const std::vector<std::string> fallback = PlanReasoningEffortItems({});
        int select = -1;
        std::string effective;
        bool still_pending = false;
        eb::PlanOpenAiReasoningReseed("high", value, pending);
        PlanOpenAiReasoningComboPopulate(fallback, value, pending, select, effective,
                                        still_pending);
        TEST_CHECK(select > 0 && effective == "high" && !still_pending,
                   "R3: a standard effort is selected right away and leaves pending");

        eb::PlanOpenAiReasoningReseed("ultra", value, pending);
        PlanOpenAiReasoningComboPopulate(fallback, value, pending, select, effective,
                                        still_pending);
        TEST_CHECK(select == 0 && effective == "ultra" && still_pending,
                   "R3: a server-extension effort stays pending against the fallback "
                   "list (never silently lost by a profile pick)");
    }

    // ---- (A9) the B-U6fix opened-list width plan (design item 4b) ------
    // The closed profile picker truncates by OS design (see the contract note
    // in BuildOpenAiTemplate); the OPENED list must always carry the full name.
    // CB_SETDROPPEDWIDTH takes PIXELS, and the planning is pure: the suite
    // injects a deterministic measurer (5 px per UTF-16 code unit) so every rule
    // is exact — no GDI, no window, no font.
    {
        const auto measure = [](std::wstring_view text) {
            return static_cast<int>(text.size()) * 5;
        };
        constexpr int kClosedPx = 357; // the shipped 204-DLU closed box at 96 DPI

        // (i) empty library => the closed box width (the OS default stands).
        TEST_CHECK(eb::PlanOpenAiProfileDroppedWidth({}, kClosedPx, measure) == kClosedPx,
                   "B-U6fix plan (i): an empty library leaves the OS default list width "
                   "(the closed box)");

        // (ii) a name that already fits changes nothing: the list is never
        // NARROWER than the box it drops from.
        {
            const std::vector<std::string> labels = {"openai / gpt-4o-mini"};
            const int widest_px = measure(ToUtf16(labels[0]));
            TEST_CHECK(widest_px < kClosedPx,
                       "B-U6fix plan (ii): the fixture name is narrower than the box");
            TEST_CHECK(eb::PlanOpenAiProfileDroppedWidth(labels, kClosedPx, measure) ==
                           kClosedPx,
                       "B-U6fix plan (ii): a name shorter than the closed box keeps the "
                       "closed width (never a narrower list)");
        }

        // (iii) the longest entry + the 8-px margin, taken over the WHOLE
        // library (a short first entry must not mask a long second one). The
        // fixture is deliberately wider than the closed box, so the floor rule
        // cannot mask the margin rule.
        {
            const std::vector<std::string> labels = {
                "a", std::string(80, '0'), "0123456789"};
            const int widest_px = measure(ToUtf16(labels[1]));
            TEST_CHECK(widest_px > kClosedPx && widest_px + 8 < 640,
                       "B-U6fix plan (iii): the fixture is wider than the box and under "
                       "the 640-px cap");
            TEST_CHECK(eb::PlanOpenAiProfileDroppedWidth(labels, kClosedPx, measure) ==
                           widest_px + 8,
                       "B-U6fix plan (iii): the opened list is the longest entry + 8 px");
        }

        // (iv) the 96-byte pathological name (the OPENED-list target): 96 'x' at
        // 5 px each = 480 px + 8 = 488, still inside the 640-px cap and far
        // beyond the closed box — the exact contract the U6 probe re-checks.
        {
            const std::vector<std::string> labels(1, std::string(kMaxOpenAiProfileNameBytes,
                                                                 'x'));
            TEST_CHECK(labels[0].size() == 96,
                       "B-U6fix plan (iv): the pathological fixture is the 96-byte cap");
            TEST_CHECK(eb::PlanOpenAiProfileDroppedWidth(labels, kClosedPx, measure) ==
                           480 + 8,
                       "B-U6fix plan (iv): the 96-byte name gets a 488-px opened list "
                       "(the audited closed-truncation contract)");
            // FIX-073 (C4127): volatile witness keeps the width comparison
            // runtime-evaluated inside TEST_CHECK's `if`.
            const volatile int closed_px = kClosedPx;
            TEST_CHECK(488 > closed_px,
                       "B-U6fix plan (iv): the opened list is WIDER than the closed box "
                       "(the truncation is never information loss)");
        }

        // (v) the cap: min(3 x closed width, 640 px). A 1000-px name is clamped
        // to 640 on the shipped box; a narrow box clamps to 3x itself.
        {
            const std::vector<std::string> huge(1, std::string(200, 'x')); // 1000 px
            TEST_CHECK(eb::PlanOpenAiProfileDroppedWidth(huge, kClosedPx, measure) == 640,
                       "B-U6fix plan (v): the list is capped at 640 px on the shipped box "
                       "(3 x 357 exceeds it)");
            TEST_CHECK(eb::PlanOpenAiProfileDroppedWidth(huge, 100, measure) == 300,
                       "B-U6fix plan (v): a narrow box caps the list at 3x its own width");
        }

        // (vi) the floor always wins: a short name on a WIDE box keeps the box.
        {
            const std::vector<std::string> labels = {"a"};
            TEST_CHECK(eb::PlanOpenAiProfileDroppedWidth(labels, 700, measure) == 700,
                       "B-U6fix plan (vi): the closed box is the floor (a name narrower "
                       "than the box never shrinks the list)");
        }

        // (vii) a measure failure falls back to the floor instead of guessing.
        {
            const std::vector<std::string> labels = {"openai / gpt-4o-mini"};
            TEST_CHECK(eb::PlanOpenAiProfileDroppedWidth(
                           labels, kClosedPx, [](std::wstring_view) { return 0; }) ==
                           kClosedPx,
                       "B-U6fix plan (vii): a zero extent falls back to the closed width");
            TEST_CHECK(eb::PlanOpenAiProfileDroppedWidth(labels, kClosedPx,
                                                         nullptr) == kClosedPx,
                       "B-U6fix plan (vii): an absent measurer falls back to the closed "
                       "width");
        }

        // (viii) the plan measures UTF-16 UNIT COUNTS, not UTF-8 bytes: a CJK
        // name (3 code points, 9 UTF-8 bytes) must reach the measurer as 3 units
        // — measuring the UTF-8 length would over-ask by 3x.
        {
            const std::vector<std::string> labels = {"\xED\x94\x84\xEB\xA1\x9C\xED\x95\x84"};
            TEST_CHECK(labels[0].size() == 9,
                       "B-U6fix plan (viii): the fixture name is 9 UTF-8 bytes");
            TEST_CHECK(eb::PlanOpenAiProfileDroppedWidth(labels, 10, measure) == 3 * 5 + 8,
                       "B-U6fix plan (viii): the measurer receives UTF-16 code units "
                       "(9 bytes -> 3 units -> 15 px + 8)");
        }
    }

    // ---- (A10) the B-U6fix dialog wiring (source-structure) -------------
    // The plan must be APPLIED on every combo rebuild, not just at init: a
    // [저장]/[삭제] can change the longest name, and the list width is planned
    // from the names just added. The probe's live pass covers the runtime effect;
    // this pin keeps the call site from drifting out of the refill helper.
    {
        std::string osw_src;
        const char* candidates[] = {"src/ui/openai_settings_window.cpp",
                                    "../src/ui/openai_settings_window.cpp",
                                    "../../src/ui/openai_settings_window.cpp"};
        for (const char* cand : candidates) {
            std::ifstream in(cand, std::ios::binary);
            if (!in) continue;
            osw_src.assign((std::istreambuf_iterator<char>(in)),
                           std::istreambuf_iterator<char>());
            break;
        }
        TEST_CHECK(!osw_src.empty(),
                   "B-U6fix wiring: src/ui/openai_settings_window.cpp is resolvable");
        if (!osw_src.empty()) {
            const auto count_of = [](const std::string& hay, const std::string& needle) {
                std::size_t n = 0;
                for (std::size_t p = hay.find(needle); p != std::string::npos;
                     p = hay.find(needle, p + needle.size())) {
                    ++n;
                }
                return n;
            };
            TEST_CHECK(count_of(osw_src, "PlanOpenAiProfileDroppedWidth(") == 2,
                       "B-U6fix wiring: the plan is defined and called exactly once "
                       "(definition + the CB_SETDROPPEDWIDTH site)");
            TEST_CHECK(count_of(osw_src, "::SendMessageW(combo, CB_SETDROPPEDWIDTH") == 1,
                       "B-U6fix wiring: exactly one CB_SETDROPPEDWIDTH send exists (the "
                       "comments that name the message do not count)");
            const std::size_t refill_at = osw_src.find("void RefillOpenAiProfileCombo(");
            TEST_CHECK(refill_at != std::string::npos,
                       "B-U6fix wiring: the profile combo refill helper is locatable");
            if (refill_at != std::string::npos) {
                // The next definition after the refill helper bounds its body
                // (CRLF-safe: no "\n}\n" scan needed).
                const std::size_t apply_sel_at =
                    osw_src.find("void ApplyOpenAiProfileSelection(", refill_at);
                const std::string body = osw_src.substr(
                    refill_at, apply_sel_at == std::string::npos ? std::string::npos
                                                                 : apply_sel_at - refill_at);
                const std::size_t reset_at = body.find("CB_RESETCONTENT");
                const std::size_t plan_at = body.find("ApplyOpenAiProfileDroppedWidth(");
                TEST_CHECK(reset_at != std::string::npos && plan_at != std::string::npos &&
                               reset_at < plan_at,
                           "B-U6fix wiring: the width is re-planned AFTER the rebuild "
                           "(CB_RESETCONTENT -> … -> the apply call)");
                TEST_CHECK(body.find("WM_GETFONT") == std::string::npos &&
                               osw_src.find("SendMessageW(combo, WM_GETFONT") !=
                                   std::string::npos,
                           "B-U6fix wiring: the measurer runs in the apply helper with the "
                           "combo's OWN font (WM_GETFONT), not the refill");
            }
        }
    }

    // ---- (B) the proc wiring / the fold contract (source-structure) ------
    std::string osw_src;
    {
        const char* candidates[] = {"src/ui/openai_settings_window.cpp",
                                    "../src/ui/openai_settings_window.cpp",
                                    "../../src/ui/openai_settings_window.cpp"};
        for (const char* cand : candidates) {
            std::ifstream in(cand, std::ios::binary);
            if (!in) continue;
            osw_src.assign((std::istreambuf_iterator<char>(in)),
                           std::istreambuf_iterator<char>());
            std::string norm;
            norm.reserve(osw_src.size());
            for (std::size_t i = 0; i < osw_src.size(); ++i) {
                if (osw_src[i] == '\r' && i + 1 < osw_src.size() && osw_src[i + 1] == '\n') {
                    continue;
                }
                norm.push_back(osw_src[i]);
            }
            osw_src.swap(norm);
            break;
        }
    }
    if (osw_src.empty()) {
        // 261122_0001 fix-D (R1-07): a source pin NEVER passes over zero
        // assertions — the A10 block below and the fix-A2 (C) block already
        // hard-fail this way; a mis-set CWD must turn the gate red, not print
        // a vacuous PASS (the old [SKIP] did exactly that).
        TEST_CHECK(false, "B-U4: src/ui/openai_settings_window.cpp must be resolvable "
                          "from the test CWD (R1-07: the proc-wiring pins never pass "
                          "over zero assertions)");
    } else {
        const std::size_t init_at = osw_src.find("case WM_INITDIALOG");
        const std::size_t command_at = osw_src.find("case WM_COMMAND");
        const std::size_t save_at = osw_src.find("case IDC_PROFILE_SAVE_BTN");
        const std::size_t del_at = osw_src.find("case IDC_PROFILE_DEL_BTN");
        const std::size_t ok_at = osw_src.find("case IDOK");
        const std::size_t cancel_at = osw_src.find("case IDCANCEL");
        const std::size_t settings_del_at = osw_src.find("case IDC_DELETE_BTN");

        // (B1) WM_INITDIALOG lists the library with NO selection.
        TEST_CHECK(init_at != std::string::npos && command_at != std::string::npos &&
                       init_at < command_at,
                   "B-U4 init: WM_INITDIALOG precedes WM_COMMAND");
        if (init_at != std::string::npos && command_at != std::string::npos &&
            init_at < command_at) {
            const std::string init_src = osw_src.substr(init_at, command_at - init_at);
            TEST_CHECK(init_src.find("RefillOpenAiProfileCombo(dlg, st, st->profiles.size());") !=
                           std::string::npos,
                       "B-U4 init: the picker is seeded from the library with an index "
                       "past the end (NO selection)");
        }

        // (B2) CBN_SELCHANGE drives the refill, and only for the profile combo.
        TEST_CHECK(osw_src.find("LOWORD(wp) == IDC_PROFILE_COMBO && HIWORD(wp) == "
                                "CBN_SELCHANGE") != std::string::npos &&
                       osw_src.find("ApplyOpenAiProfileSelection(dlg, st);") !=
                           std::string::npos,
                   "B-U4 select: CBN_SELCHANGE on IDC_PROFILE_COMBO calls the refill helper");
        {
            const std::size_t apply_at = osw_src.find("void ApplyOpenAiProfileSelection(");
            TEST_CHECK(apply_at != std::string::npos,
                       "B-U4 select: the refill helper is defined at TU scope");
            if (apply_at != std::string::npos) {
                const std::size_t apply_end = osw_src.find("\n}\n", apply_at);
                const std::string body = osw_src.substr(
                    apply_at, apply_end == std::string::npos ? std::string::npos
                                                            : apply_end - apply_at);
                TEST_CHECK(body.find("OpenAiKeyPairIntegrityOk(profile.cfg)") !=
                                   std::string::npos &&
                               body.find("UnprotectOpenAiApiKey(") != std::string::npos,
                           "B-U4 select: the key pair is adopted ONLY through the REQ-050 "
                           "integrity check");
                TEST_CHECK(body.find("st->cfg->api_key_dpapi.clear();") != std::string::npos &&
                               body.find("st->cfg->api_key_sha256.clear();") != std::string::npos,
                           "B-U4 select: an unusable/absent pair is NOT adopted (both "
                           "halves cleared, the placeholder never lingers)");
                TEST_CHECK(body.find("SetCtrlText(dlg, IDC_BASE_URL") != std::string::npos &&
                               body.find("SetCtrlText(dlg, IDC_MODEL_COMBO") != std::string::npos &&
                               body.find("MaskOpenAiApiKey(") != std::string::npos,
                           "B-U4 select: base URL / model / masked key are refilled");
                TEST_CHECK(body.find("st->cfg->http_consent_given = profile.cfg."
                                     "http_consent_given;") != std::string::npos,
                           "B-U4 select: the profile's http consent is adopted (the gate "
                           "does not re-ask)");
                TEST_CHECK(body.find("PlanOpenAiReasoningReseed(profile.cfg.reasoning_effort") !=
                                   std::string::npos &&
                               body.find("RefreshReasoningCombo(dlg, st);") != std::string::npos,
                           "B-U4 select: the reasoning effort is re-seeded through the R3 "
                           "helper and the combo repopulated");
                // 270101 W1R-SEC13: the scrub moved to the shared ScrubString,
                // which wipes the whole allocation (capacity() bytes) instead
                // of the size()-deep prefix.
                TEST_CHECK(body.find("ScrubString(key);") != std::string::npos,
                           "B-U4 select: the unprotected cleartext is scrubbed before "
                           "return (ScrubString wipes capacity() bytes)");
            }
        }

        // (B3) [저장]: the save path composition, no file I/O.
        TEST_CHECK(save_at != std::string::npos && del_at != std::string::npos &&
                       save_at < del_at,
                   "B-U4 save: the [저장] case precedes the [삭제] case");
        if (save_at != std::string::npos && del_at != std::string::npos &&
            save_at < del_at) {
            const std::string save_src = osw_src.substr(save_at, del_at - save_at);
            TEST_CHECK(save_src.find("ResolveOpenAiProfileKeyPair(keyUtf8, *st->cfg, "
                                     "candidate)") != std::string::npos,
                       "B-U4 save: the key matrix runs through the shared helper");
            // 261122_0001 fix-D (R1-13/c): the SAME ClassifyOpenAiBaseUrl guard
            // IDOK runs refuses junk endpoints on [저장] before any key work.
            TEST_CHECK(save_src.find("ClassifyOpenAiBaseUrl(candidate.base_url)") !=
                           std::string::npos &&
                       save_src.find("StringId::OpenAiInvalidBaseUrl") != std::string::npos,
                       "B-U4 save: a junk endpoint is refused with the IDOK failure "
                       "message before any key work (R1-13/c)");
            // 261122_0001 fix-D (R1-13/d): the DPAPI-protect failure caption is
            // the generic failure notice, never the model-fetch string.
            TEST_CHECK(save_src.find("StringId::OpenAiFetchFailed") == std::string::npos,
                       "B-U4 save: the DPAPI-protect failure does NOT reuse the fetch "
                       "failure caption (R1-13/d)");
            TEST_CHECK(save_src.find("PlanOpenAiProfileSave(") != std::string::npos &&
                           save_src.find("kMaxOpenAiProfiles") != std::string::npos &&
                           save_src.find("FormatOpenAiProfileLimitNotice(") != std::string::npos &&
                           save_src.find("StringId::OpenAiProfileLimit") != std::string::npos,
                       "B-U4 save: the plan runs and the cap refusal shows the localized "
                       "limit notice");
            TEST_CHECK(save_src.find("st->profiles_edited = true;") != std::string::npos &&
                           save_src.find("RefillOpenAiProfileCombo(dlg, st, saved_index);") !=
                               std::string::npos,
                       "B-U4 save: a successful save stages the library and keeps the "
                       "saved entry selected");
            TEST_CHECK(save_src.find("SaveToFile") == std::string::npos &&
                           save_src.find("AppConfig persisted") == std::string::npos,
                       "B-U4 save: the dialog performs NO config file I/O for profiles "
                       "(single-writer principle)");
            TEST_CHECK(save_src.find("MB_ICONWARNING") != std::string::npos,
                       "B-U4 save: a protect failure surfaces the existing failure notice");
            // The reasoning read is IDOK's (combo value, pending value wins).
            TEST_CHECK(save_src.find("ReasoningEffortSelection(dlg, st)") != std::string::npos &&
                           save_src.find("st->reasoning_effort_pending") != std::string::npos,
                       "B-U4 save: the staged reasoning effort follows the F-4 pending rule");
        }

        // (B4) [삭제]: selection gate, confirmation, erase, rebuild/clear.
        if (del_at != std::string::npos) {
            const std::size_t del_end = osw_src.find("\n        }\n        }\n", del_at);
            const std::string del_src = osw_src.substr(
                del_at, del_end == std::string::npos ? 3000 : del_end - del_at);
            TEST_CHECK(del_src.find("CB_GETCURSEL") != std::string::npos &&
                           del_src.find("st->profiles.size()") != std::string::npos,
                       "B-U4 delete: the branch reads the picker's current selection");
            TEST_CHECK(del_src.find("MB_YESNO | MB_ICONWARNING") != std::string::npos &&
                           del_src.find("StringId::OpenAiProfileDeleteConfirm") !=
                               std::string::npos,
                       "B-U4 delete: the deletion is confirmed through the localized "
                       "OpenAiProfileDeleteConfirm box");
            // No selection = no action: the guard returns before the confirmation
            // and before the erase (a stray CBN_SELCHANGE from a refill lands
            // here).
            TEST_CHECK(del_src.find("if (sel < 0 || static_cast<std::size_t>(sel) >= "
                                    "st->profiles.size())") != std::string::npos,
                       "B-U4 delete: an empty selection is a silent no-op (never 'the "
                       "first profile')");
            // Only a YES answer deletes: the `!= IDYES` early return precedes the
            // erase.
            {
                const std::size_t no_at = del_src.find("!= IDYES");
                const std::size_t erase_at = del_src.find("st->profiles.erase(");
                TEST_CHECK(no_at != std::string::npos && erase_at != std::string::npos &&
                               no_at < erase_at,
                           "B-U4 delete: a NO answer returns BEFORE the erase (only the "
                           "confirmed deletion mutates the library)");
            }
            TEST_CHECK(del_src.find("st->profiles.erase(") != std::string::npos &&
                           del_src.find("st->profiles_edited = true;") != std::string::npos,
                       "B-U4 delete: a YES answer removes the entry from the working copy "
                       "and stages the library");
            TEST_CHECK(del_src.find("RefillOpenAiProfileCombo(dlg, st, st->profiles.size());") !=
                           std::string::npos,
                       "B-U4 delete: the picker is rebuilt with the selection CLEARED");
            TEST_CHECK(del_src.find("SaveToFile") == std::string::npos,
                       "B-U4 delete: removing a profile never writes the config file");
        }

        // (B5) the fold contract in the dialog entry.
        // V10F-R1 F-17: the library-aware overload gained the trailing
        // consent-origin channel parameter (defaulted at every deprecated
        // wrapper), so the needle pins the full landed signature.
        TEST_CHECK(osw_src.find("OpenAiProfilesFold& profiles,\n"
                                "                                                 std::string* "
                                "http_consent_origin,\n"
                                "                                                 const OpenAiProfilePromptContext& "
                                "prompt_context) {") != std::string::npos,
                   "B-U4 fold: the library-aware overload is defined (V10F-R1 F-17: with "
                   "the consent-origin channel)");
        TEST_CHECK(osw_src.find("st.profiles = profiles.profiles;") != std::string::npos,
                   "B-U4 fold: the working copy is seeded from the fold's INPUT half");
        {
            // The fold starts cleared so a caller that never reaches IDOK reads
            // "nothing to adopt", and the reset lands BEFORE the modal loop.
            const std::size_t entry_reset = osw_src.find("profiles.edited = false;");
            const std::size_t modal_at = osw_src.find("::DialogBoxIndirectParamW(");
            TEST_CHECK(entry_reset != std::string::npos && modal_at != std::string::npos &&
                           entry_reset < modal_at,
                       "B-U4 fold: the fold is reset to edited=false on entry, before the "
                       "modal loop (Cancel / failed creation / kDeleted report nothing to "
                       "adopt)");
        }
        TEST_CHECK(osw_src.find("profiles.edited = saved && st.profiles_edited;") !=
                       std::string::npos,
                   "B-U4 fold: the library rides out ONLY on the saved+IDOK path (Cancel "
                   "and a failed creation report edited=false)");
        TEST_CHECK(osw_src.find("profiles.profiles = std::move(st.profiles);") !=
                       std::string::npos,
                   "B-U4 fold: the adopted library is handed to the caller");
        {
            const std::size_t deleted_return =
                osw_src.find("if (st.deleted) return OpenAiSettingsOutcome::kDeleted;");
            const std::size_t fold_assign =
                osw_src.find("profiles.edited = saved && st.profiles_edited;");
            TEST_CHECK(deleted_return != std::string::npos && fold_assign != std::string::npos &&
                           deleted_return < fold_assign,
                       "B-U4 fold: the REQ-051 [설정 삭제] (kDeleted) return precedes the "
                       "profile fold, so that path can never carry the staged library");
        }
        TEST_CHECK(osw_src.find("return ShowOpenAiSettingsDialogEx(parent, cfg, declaration, "
                                "profiles, nullptr);") != std::string::npos,
                   "B-U4 fold: the declaration-only overload forwards to the library-aware "
                   "one (existing callers keep their contract; V10F-R1 F-17 passes no "
                   "consent-origin channel)");
        TEST_CHECK(osw_src.find("ShowOpenAiSettingsDialogEx(parent, cfg) == "
                                "OpenAiSettingsOutcome::kSaved") != std::string::npos,
                   "B-U4 fold: the bool wrapper still reports only kSaved");

        // (B6) REQ-051 semantics unchanged: IDOK writes the on-screen fields
        // only, and the [설정 삭제] branch stages no profile edit.
        if (ok_at != std::string::npos && cancel_at != std::string::npos &&
            ok_at < cancel_at) {
            const std::string ok_src = osw_src.substr(ok_at, cancel_at - ok_at);
            TEST_CHECK(ok_src.find("*st->cfg = std::move(out);") != std::string::npos,
                       "B-U4 IDOK: the active block output is still the on-screen fields");
            // 270101 W1R-P0: the IDOK branch intentionally commits the staged
            // prompt form now. The OLD pin ("never mutates the profile library")
            // encoded the data loss this unit removed: a prompt edited through
            // [맞춤 지시문…] was dropped by [확인]. The new contract is
            // narrower than [프로필 저장]: the commit addresses the SAME upsert
            // identity, runs through the SAME form bridge, and stays inside the
            // existing library (no append, no reorder) before the block is
            // handed out.
            const std::size_t ok_commit =
                ok_src.find("ApplySystemPromptFormToProfile(");
            const std::size_t ok_handout =
                ok_src.find("*st->cfg = std::move(out);");
            TEST_CHECK(ok_src.find("PlanOpenAiProfileUpsert(st->profiles, out)") !=
                               std::string::npos &&
                           ok_commit != std::string::npos &&
                           ok_handout != std::string::npos &&
                           ok_commit < ok_handout &&
                           ok_src.find("if (prompt_index < st->profiles.size())") !=
                               std::string::npos,
                       "B-U4 IDOK: the prompt form is committed into the identity-matched "
                       "existing entry (same upsert + same bridge as [프로필 저장], never an "
                       "append) before the active block is handed out");
        }
        if (settings_del_at != std::string::npos && save_at != std::string::npos &&
            settings_del_at < save_at) {
            const std::string settings_del_src =
                osw_src.substr(settings_del_at, save_at - settings_del_at);
            TEST_CHECK(settings_del_src.find("profiles_edited") == std::string::npos &&
                           settings_del_src.find("st->profiles") == std::string::npos,
                       "B-U4 [설정 삭제]: the REQ-051 delete-settings branch never touches "
                       "the staged profile library (its edits die with the dialog)");
            TEST_CHECK(settings_del_src.find("ClearOpenAiSettings(persisted.openai)") !=
                               std::string::npos &&
                           settings_del_src.find("::EndDialog(dlg, IDC_DELETE_BTN);") !=
                               std::string::npos,
                       "B-U4 [설정 삭제]: the immediate-persist + kDeleted semantics are "
                       "unchanged");
        }
        // The picker is refilled from the library exactly at the three intended
        // sites (open, save, delete) — no fourth, hidden rebuild.
        std::size_t refill_sites = 0;
        for (std::size_t p = osw_src.find("RefillOpenAiProfileCombo(dlg, st,");
             p != std::string::npos; p = osw_src.find("RefillOpenAiProfileCombo(dlg, st,", p + 1)) {
            ++refill_sites;
        }
        TEST_CHECK(refill_sites == 3,
                   "B-U4 wiring: the picker is rebuilt exactly at open / save / delete");
    }

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] 261122_0001 B-U4 OpenAI profile dialog behavior + fold passed."
                  << std::endl;
    } else {
        std::cout << "[FAIL] 261122_0001 B-U4 OpenAI profile dialog behavior + fold: "
                  << (g_failed_count - failures_before) << " check(s) failed." << std::endl;
    }
}

// ===========================================================================
// 261122_0001 B-U5 (builder draw 9; design-pick items 4 + 10): the main.cpp
// CALLER wiring for the profile fold — the snapshot seed chain, the 4-arg
// library-aware dialog entry, the outcome branch matrix, and the single-writer
// persist contract.
//
// Boundary, stated honestly (the SEC-B5 note in main.cpp itself): main.cpp is
// the GUI entrypoint TU and is deliberately NOT linked into run_tests.exe, so
// the wiring is pinned at SOURCE-TEXT level — the established raw-read +
// CRLF-normalize idiom this file already uses for the dialog pins (the U4
// suite above). Layer note: the dialog-side fold semantics are pinned by the
// U4 suite; this suite pins only the caller half.
// ===========================================================================
void TestOpenAiProfileCallerWiring() {
    std::cout << "[TEST] 261122_0001 B-U5: OpenAI profile caller wiring (main.cpp)..."
              << std::endl;
    const int failures_before = g_failed_count;

    // ---- (0) main.cpp resolves (raw read + CRLF normalize) ---------------
    std::string main_src;
    {
        const char* candidates[] = {"src/main.cpp", "../src/main.cpp", "../../src/main.cpp"};
        for (const char* cand : candidates) {
            std::ifstream in(cand, std::ios::binary);
            if (!in) continue;
            std::string raw((std::istreambuf_iterator<char>(in)),
                            std::istreambuf_iterator<char>());
            std::string norm;
            norm.reserve(raw.size());
            for (std::size_t i = 0; i < raw.size(); ++i) {
                if (raw[i] == '\r' && i + 1 < raw.size() && raw[i + 1] == '\n') {
                    continue;
                }
                norm.push_back(raw[i]);
            }
            main_src.swap(norm);
            break;
        }
    }
    const auto count_in = [](const std::string& hay, const std::string& needle) {
        std::size_t n = 0;
        for (std::size_t p = hay.find(needle); p != std::string::npos;
             p = hay.find(needle, p + needle.size())) {
            ++n;
        }
        return n;
    };

    if (main_src.empty()) {
        // 261122_0001 fix-D (R1-07): main.cpp is deliberately NOT linked into
        // run_tests.exe, so these source pins are its ONLY coverage — an
        // unresolvable source must FAIL, never degrade to a green PASS with
        // zero assertions (the old [SKIP]+[PASS] did exactly that).
        TEST_CHECK(false, "B-U5: src/main.cpp must be resolvable from the test CWD "
                          "(R1-07: the caller-wiring pins never pass over zero "
                          "assertions — they are the only main.cpp coverage)");
        return;
    }

    // ---- (a)+(d) the apply lambda: adoption BEFORE the single save --------
    {
        const std::size_t apply_at = main_src.find("g_apply_openai_settings = [&]");
        const std::size_t apply_end = main_src.find("g_apply_openai_deleted = [&]", apply_at);
        TEST_CHECK(apply_at != std::string::npos && apply_end != std::string::npos &&
                       apply_end > apply_at,
                   "B-U5 (a): the apply lambda is locatable");
        if (apply_at != std::string::npos && apply_end != std::string::npos &&
            apply_end > apply_at) {
            const std::string body = main_src.substr(apply_at, apply_end - apply_at);
            const std::size_t adopt_at =
                body.find("config.SetOpenAiProfiles(std::move(profiles->profiles));");
            const std::size_t save_at = body.find("config.SaveToFile();");
            TEST_CHECK(adopt_at != std::string::npos && save_at != std::string::npos &&
                           adopt_at < save_at,
                       "B-U5 (a): the staged library is adopted on the LIVE config BEFORE the "
                       "lambda's single save (P9c-1c single-writer: the emitted config.json "
                       "carries exactly the library the dialog staged) — and through the "
                       "locked verb since fix-A2 (R1-02 caller half)");
            TEST_CHECK(body.find("if (profiles && profiles->edited)") != std::string::npos,
                       "B-U5 (a): the adoption is gated on the fold pointer AND the edited "
                       "flag (a Cancel nullptr and an unedited fold both skip it)");
            TEST_CHECK(count_in(body, "config.SaveToFile();") == 1,
                       "B-U5 (d): the apply lambda holds exactly ONE persist site — a second "
                       "SaveToFile here would double-write the staged library");
            TEST_CHECK(count_in(body, "SetOpenAiProfiles(") == 1,
                       "B-U5 (d): the apply lambda names the library verb exactly once (the "
                       "adoption) — a second site would mean a second writer");
        }
    }

    // ---- (b)+(c)+(d) the deferred handler: seed, 4-arg call, branches -----
    // 270101 WAVE-D Phase 3: the handler lives in ControllerWndProc, which moved
    // to src/app_controller.cpp; the handler order inside the procedure is
    // unchanged, so the same anchors slice the same body there.
    std::string ctrl_src;
    TEST_CHECK(ReadAppControllerSrc(ctrl_src),
               "B-U5 (b): src/app_controller.cpp must be resolvable from the test CWD");
    const std::size_t handler_at = ctrl_src.find("if (msg == kMsgOpenOpenAiSettings) {");
    TEST_CHECK(handler_at != std::string::npos,
               "B-U5 (b): the deferred kMsgOpenOpenAiSettings handler is locatable");
    if (handler_at != std::string::npos) {
        const std::size_t handler_end =
            ctrl_src.find("if (msg == kMsgOpenGgufManager)", handler_at);
        const std::string handler =
            ctrl_src.substr(handler_at, handler_end == std::string::npos
                                            ? std::string::npos
                                            : handler_end - handler_at);

        // (c) the dialog opens through the library-aware entry, fed by
        // the snapshot seed chain (tray copy -> handler move -> dialog copy).
        // V10F-R1 F-17: the entry gained the trailing consent-origin channel
        // (out-param), so the needle pins the full landed call shape.
        // 261205_0002 fix round 1 (R1-01): the entry also carries the live
        // prompt-bank context (6th argument).
        TEST_CHECK(handler.find("emebalachat::ShowOpenAiSettingsDialogEx(") !=
                       std::string::npos &&
                       handler.find("/*parent=*/emebalachat::g_hControllerWnd, edited, "
                                    "declaration, profiles_fold,\n"
                                    "                &consent_origin_scope, "
                                    "prompt_context);") !=
                           std::string::npos,
                   "B-U5 (c): the dialog is invoked with the library-aware overload "
                   "(parent, edited cfg, declaration fold, profile fold, consent-origin "
                   "channel, prompt context — R1-01 live bank wiring)");
        TEST_CHECK(handler.find("profiles_fold.profiles = std::move(*emebalachat::"
                                "s_pending_openai_profiles);") != std::string::npos &&
                       handler.find("emebalachat::s_pending_openai_profiles.reset();") !=
                           std::string::npos,
                   "B-U5 (c): the handler seeds the fold input from the deferred snapshot "
                   "(a move — the fold owns its deep copy; the dialog then takes its own "
                   "working copy from the fold input)");
        TEST_CHECK(main_src.find("emebalachat::s_pending_openai_profiles = "
                                 "config.openai_profiles;") != std::string::npos,
                   "B-U5 (c): the tray dispatch snapshots the library next to the openai "
                   "block (a copy — the AppConfig vector never aliases the fold)");
        // 270101 WAVE-D: the handler site lives in the controller TU now (the
        // other two are still in main.cpp); the slot is still dropped at all
        // three consumption sites and never left armed.
        TEST_CHECK(count_in(main_src, "s_pending_openai_profiles.reset();") +
                           count_in(ctrl_src, "s_pending_openai_profiles.reset();") == 3 &&
                       count_in(ctrl_src, "s_pending_openai_profiles.reset();") == 1,
                   "B-U5 (c): the snapshot slot is dropped at ALL THREE consumption sites "
                   "(the handler + the PostMessage-failure rollback in "
                   "open_openai_settings_deferred + the REQ-047 D3-mandated inline copy in "
                   "the engine_idx==2 no-profile branch), never left armed");

        // (b) kCancelled: nothing adopted, nothing persisted.
        const std::size_t cancel_at = handler.find("OpenAiSettingsOutcome::kCancelled");
        const std::size_t saved_at = handler.find("OpenAiSettingsOutcome::kSaved");
        TEST_CHECK(cancel_at != std::string::npos && saved_at != std::string::npos &&
                       cancel_at < saved_at,
                   "B-U5 (b): the Cancel branch precedes the Save branch");
        if (cancel_at != std::string::npos && saved_at != std::string::npos &&
            cancel_at < saved_at) {
            const std::string cancel_branch = handler.substr(cancel_at, saved_at - cancel_at);
            TEST_CHECK(cancel_branch.find("openai_profiles") == std::string::npos &&
                           cancel_branch.find("SaveToFile") == std::string::npos,
                       "B-U5 (b): kCancelled mutates neither the stored library nor the "
                       "file (the dialog reported the fold unedited, and this branch "
                       "passes nullptr for it)");
            TEST_CHECK(cancel_branch.find("g_apply_openai_settings(edited, /*saved=*/false, "
                                          "nullptr, nullptr);") != std::string::npos,
                       "B-U5 (b): kCancelled passes nullptr for the fold (double-guard)");
        }

        // (b) kDeleted: the fold is deliberately NOT applied (design item 4);
        // the credential-scoped prune travels through the seam (fix-A2 R1-01).
        const std::size_t del_at = handler.find("MAIN/on_select_engine/004");
        TEST_CHECK(del_at != std::string::npos,
                   "B-U5 (b): the kDeleted reconcile branch is locatable");
        if (del_at != std::string::npos) {
            const std::string deleted_branch = handler.substr(del_at);
            TEST_CHECK(deleted_branch.find("SaveToFile") == std::string::npos &&
                           deleted_branch.find("profiles_fold") == std::string::npos,
                       "B-U5 (b): kDeleted (REQ-051 [설정 삭제]) applies NO fold and "
                       "persists nothing itself — the stored profile library is preserved "
                       "as staged (design-pick item 4) and the seed copy is never adopted");
            TEST_CHECK(deleted_branch.find("g_apply_openai_deleted(edited);") !=
                           std::string::npos,
                       "B-U5 (b): kDeleted reconciles the cleared openai block through its "
                       "own seam (engine selection untouched)");
        }

        // (d) negative control: the handler itself never persists.
        TEST_CHECK(handler.find("SaveToFile") == std::string::npos,
                   "B-U5 (d): the WndProc handler contains NO SaveToFile — a persist "
                   "added here would be a second writer racing the apply lambda's save");
        TEST_CHECK(handler.find("config.openai_profiles") == std::string::npos,
                   "B-U5 (d): the WndProc handler never names the owning library member "
                   "directly — adoption travels only through the fold and the wWinMain "
                   "apply lambda (this handler cannot name the AppConfig)");
    }

    // ---- (d) whole-file negative control (fix-A2 R1-01/R1-02): NO direct
    // assignment to the library survives in main.cpp, and every write goes
    // through the locked verb: the apply-lambda adoption, the kDeleted
    // credential prune, and SP1-02's reset-to-system-defaults adoption.
    TEST_CHECK(count_in(main_src, "config.openai_profiles =") == 0,
               "fix-A2 (b): main.cpp holds NO direct config.openai_profiles assignment — "
               "the R1-02 write rule is enforced on the owning config (the member stays "
               "public only for the load path and startup seeding)");
    TEST_CHECK(count_in(main_src, "config.SetOpenAiProfiles(") == 3,
               "fix-A2 (b): main.cpp writes the library only through the locked verb, at "
               "the apply, delete, and SP1-02 reset sites");

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] 261122_0001 B-U5 OpenAI profile caller wiring pins passed."
                  << std::endl;
    } else {
        std::cout << "[FAIL] 261122_0001 B-U5 OpenAI profile caller wiring pins: "
                  << (g_failed_count - failures_before) << " check(s) failed." << std::endl;
    }
}

// ===========================================================================
// 261122_0001 fix-A2 (builder draw 12; fix-list-round1 row R1-01, CONFIRMED
// HIGH by the verifier trace in security-reviewer-report-verify.md): the
// [설정 삭제] credential RESURRECTION kill on BOTH persist sites, plus the
// R1-02 caller-side verb migration.
//
// Why the delete leaked: the delete path's own fresh LoadFromFile runs
// config.cpp's absent-key migration synthesis, so on a pre-B2 config the
// library it is about to save is a verbatim mirror of the block being cleared
// (full DPAPI pair). Clearing only the block left the pair in
// "openai_profiles", one profile-pick away from re-adoption (the pick alone
// re-arms the authenticated model fetch). main.cpp's kDeleted reconcile then
// saved the same library a second time, so either site alone left the
// credential behind.
//
//   (A) EraseOpenAiProfileMatchingKey identity matrix (pure): digest first
//       (stable across re-protects, unlike the DPAPI blob), the blob second,
//       the synthesizer's (base_url ASCII-case-insensitive, model
//       case-sensitive) identity for a KEYLESS deleted block — and nothing at
//       all for an identity-less block.
//   (B) round trip: a pre-B2 document through the DIALOG's own statement
//       sequence, then through the kDeleted sequence on an independent
//       instance — the persisted JSON carries neither the digest nor the blob,
//       and an unrelated profile survives both.
//   (C) source pins for both sites and the "no direct member assignment" rule
//       (R1-02 caller half).
//
// Zero network, zero UI.
// ===========================================================================
void TestOpenAiProfileFixA2() {
    std::cout << "[RUN] Testing 261122_0001 fix-A2 (R1-01 delete resurrection)..." << std::endl;
    const int failures_before = g_failed_count;

    const std::string kDigestA(64, 'a');
    const std::string kDigestB(64, 'b');
    const std::string kDigestC(64, 'c');

    // ---- (A) the identity matrix -----------------------------------------
    {
        auto make_entry = [](const std::string& name, const std::string& base_url,
                             const std::string& model, const std::string& dpapi,
                             const std::string& digest) {
            OpenAiProfile entry;
            entry.name = name;
            entry.cfg.base_url = base_url;
            entry.cfg.model = model;
            entry.cfg.api_key_dpapi = dpapi;
            entry.cfg.api_key_sha256 = digest;
            return entry;
        };
        auto make_deleted = [](const std::string& base_url, const std::string& model,
                               const std::string& dpapi, const std::string& digest) {
            OpenAiConfig cfg;
            cfg.base_url = base_url;
            cfg.model = model;
            cfg.api_key_dpapi = dpapi;
            cfg.api_key_sha256 = digest;
            return cfg;
        };
        const std::vector<OpenAiProfile> kLibrary = {
            make_entry("openai / gpt-4o-mini", "https://api.openai.com", "gpt-4o-mini",
                       "blob-v1", kDigestA),
            make_entry("other / other-model", "https://api.other.example", "other-model",
                       "blob-x", kDigestB),
            make_entry("openai / gpt-4o-mini (2)", "https://api.openai.com", "gpt-4o-mini",
                       "blob-c", kDigestC),
        };

        // (A1) DIGEST FIRST: the same key re-protected yields a different blob
        // but the same digest, so the mirror must still be found.
        {
            std::vector<OpenAiProfile> library = kLibrary;
            const std::size_t removed = EraseOpenAiProfileMatchingKey(
                library, make_deleted("https://api.openai.com", "gpt-4o-mini",
                                      "blob-v2-reprotected", kDigestA));
            TEST_CHECK(removed == 1 && library.size() == 2,
                       "fix-A2 (A1): a re-protected pair (new blob, same digest) still "
                       "identifies the mirror — exactly one entry removed");
            TEST_CHECK(library.size() == 2 && library[0].name == "other / other-model" &&
                           library[1].name == "openai / gpt-4o-mini (2)",
                       "fix-A2 (A1): the unrelated entry AND the different-key entry at the "
                       "same endpoint both survive");
        }
        // (A2) digest-only deleted block (half pair, blob wiped).
        {
            std::vector<OpenAiProfile> library = kLibrary;
            TEST_CHECK(EraseOpenAiProfileMatchingKey(
                           library, make_deleted("", "", "", kDigestA)) == 1 &&
                           library.size() == 2 && library[0].name == "other / other-model",
                       "fix-A2 (A2): a digest-only deleted block (half pair) still matches");
        }
        // (A3) blob-only deleted block (digest wiped).
        {
            std::vector<OpenAiProfile> library = kLibrary;
            TEST_CHECK(EraseOpenAiProfileMatchingKey(
                           library, make_deleted("", "", "blob-x", "")) == 1 &&
                           library.size() == 2 &&
                           library[0].name == "openai / gpt-4o-mini",
                       "fix-A2 (A3): a blob-only deleted block (half pair) still matches — "
                       "the stored blob is the second identity");
        }
        // (A4) KEYLESS fallback: the synthesizer's (base_url, model) identity,
        // restricted to keyless entries so a keyed profile for the same
        // endpoint survives.
        {
            std::vector<OpenAiProfile> library = {
                make_entry("openai / gpt-4o-mini", "https://api.openai.com", "gpt-4o-mini",
                           "", ""),
                make_entry("openai / gpt-4o-mini (2)", "https://api.openai.com",
                           "gpt-4o-mini", "blob-c", kDigestC),
                make_entry("keyless / other-model", "https://api.other.example",
                           "other-model", "", ""),
            };
            const std::size_t removed = EraseOpenAiProfileMatchingKey(
                library, make_deleted("https://api.openai.com", "gpt-4o-mini", "", ""));
            TEST_CHECK(removed == 1 && library.size() == 2,
                       "fix-A2 (A4): a keyless delete removes exactly the identity-matching "
                       "keyless (synthesized) entry");
            TEST_CHECK(library.size() == 2 && library[0].name == "openai / gpt-4o-mini (2)" &&
                           library[1].name == "keyless / other-model",
                       "fix-A2 (A4): the DIFFERENT-key profile at the same endpoint and the "
                       "unrelated keyless profile both survive");
        }
        // (A5) the fallback's base_url compare is ASCII-case-insensitive (the
        // PlanOpenAiProfileUpsert storage identity), model stays exact.
        {
            std::vector<OpenAiProfile> library = {
                make_entry("openai / gpt-4o-mini", "https://api.openai.com", "gpt-4o-mini",
                           "", ""),
            };
            std::vector<OpenAiProfile> same = library;
            TEST_CHECK(EraseOpenAiProfileMatchingKey(
                           same, make_deleted("HTTPS://Api.OpenAI.com", "gpt-4o-mini", "",
                                              "")) == 1 &&
                           same.empty(),
                       "fix-A2 (A5): the keyless fallback compares base_url "
                       "case-insensitively (hosts are case-insensitive)");
            std::vector<OpenAiProfile> cased = library;
            TEST_CHECK(EraseOpenAiProfileMatchingKey(
                           cased, make_deleted("https://api.openai.com", "GPT-4o-mini", "",
                                              "")) == 0 &&
                           cased.size() == 1,
                       "fix-A2 (A5): ... and the model stays case-SENSITIVE (model ids are "
                       "opaque tokens, not hosts)");
        }
        // (A6) an identity-less deleted block matches NOTHING (no blanket wipe).
        {
            std::vector<OpenAiProfile> library = kLibrary;
            const std::size_t removed =
                EraseOpenAiProfileMatchingKey(library, OpenAiConfig{});
            TEST_CHECK(removed == 0 && library.size() == kLibrary.size(),
                       "fix-A2 (A6): a block with no key and no endpoint removes nothing");
        }
        // (A7) a KEYED delete never touches a keyless entry at the same
        // identity (the digest is the identity, the endpoint is only the
        // keyless fallback).
        {
            std::vector<OpenAiProfile> library = {
                make_entry("keyless mirror", "https://api.openai.com", "gpt-4o-mini", "", ""),
                make_entry("openai / gpt-4o-mini", "https://api.openai.com", "gpt-4o-mini",
                           "blob-v1", kDigestA),
            };
            TEST_CHECK(EraseOpenAiProfileMatchingKey(
                           library, make_deleted("https://api.openai.com", "gpt-4o-mini",
                                                 "blob-c", kDigestC)) == 0 &&
                           library.size() == 2,
                       "fix-A2 (A7): deleting a key whose digest matches no entry leaves the "
                       "keyless entry at the same endpoint untouched (digest first)");
        }
    }

    // ---- (B) round trip: the migration mirror cannot outlive the delete ----
    {
        std::string plaintext = "sk-live-fix-a2-0123456789";
        std::string digest;
        TEST_CHECK(OpenAiSha256Hex(plaintext, digest) && digest.size() == 64,
                   "fix-A2 (B): the reference digest is computable");
        std::string blob1;
        std::string edit1 = plaintext;
        TEST_CHECK(ProtectOpenAiApiKey(edit1, blob1) && !blob1.empty(),
                   "fix-A2 (B): the reference DPAPI pair is protectable");
        std::string blob2;
        std::string edit2 = plaintext;
        TEST_CHECK(ProtectOpenAiApiKey(edit2, blob2) && blob2 != blob1,
                   "fix-A2 (B): a RE-PROTECT of the same key yields a different blob — the "
                   "reason the helper matches the digest first");

        const std::filesystem::path temp_dir = std::filesystem::temp_directory_path();
        const std::filesystem::path dialog_file =
            temp_dir / "emebala_fixa2_dialog_delete.json";
        const std::filesystem::path main_file = temp_dir / "emebala_fixa2_main_delete.json";
        const std::filesystem::path unrelated_file =
            temp_dir / "emebala_fixa2_unrelated_delete.json";

        auto write_file = [](const std::filesystem::path& path, const std::string& text) {
            std::ofstream out(path, std::ios::binary | std::ios::trunc);
            if (!out) return false;
            out << text;
            return out.good();
        };
        auto read_file = [](const std::filesystem::path& path) {
            std::ifstream in(path, std::ios::binary);
            return std::string((std::istreambuf_iterator<char>(in)),
                               std::istreambuf_iterator<char>());
        };
        // The pre-B2 document the verifier's exploit scenario starts from: a
        // populated "openai" block, NO "openai_profiles" key.
        const std::string pre_b2 =
            "{\n"
            "  \"engine_type\": \"openai\",\n"
            "  \"openai\": {\n"
            "    \"base_url\": \"https://api.openai.com\",\n"
            "    \"model\": \"gpt-4o-mini\",\n"
            "    \"reasoning_effort\": \"low\",\n"
            "    \"api_key_dpapi\": \"" + blob1 + "\",\n"
            "    \"api_key_sha256\": \"" + digest + "\",\n"
            "    \"http_consent_given\": true\n"
            "  }\n"
            "}\n";
        TEST_CHECK(write_file(dialog_file, pre_b2) && write_file(main_file, pre_b2),
                   "fix-A2 (B): the pre-B2 fixtures are written (temp dir)");

        // (B1) the DIALOG's delete sequence, statement for statement.
        {
            AppConfig persisted;
            TEST_CHECK(persisted.LoadFromFile(dialog_file),
                       "fix-A2 (B1): the delete path's own fresh load succeeds");
            TEST_CHECK(persisted.openai_profiles.size() == 1 &&
                           persisted.openai_profiles[0].cfg.api_key_sha256 == digest &&
                           !persisted.openai_profiles[0].cfg.api_key_dpapi.empty(),
                       "fix-A2 (B1): that load re-synthesized the migration mirror WITH the "
                       "key pair — the leak's precondition, reproduced");
            const OpenAiConfig retired = persisted.openai;
            TEST_CHECK(retired.api_key_sha256 == digest,
                       "fix-A2 (B1): the identity is captured BEFORE the clear");
            ClearOpenAiSettings(persisted.openai);
            std::vector<OpenAiProfile> kept_profiles = persisted.openai_profiles;
            const std::size_t retired_count =
                EraseOpenAiProfileMatchingKey(kept_profiles, retired);
            TEST_CHECK(retired_count == 1 && kept_profiles.empty(),
                       "fix-A2 (B1): the mirror carrying the retired key is removed");
            if (retired_count > 0) {
                persisted.SetOpenAiProfiles(std::move(kept_profiles));
            }
            TEST_CHECK(persisted.SaveToFile(dialog_file),
                       "fix-A2 (B1): the delete's own save succeeds");

            const std::string document = read_file(dialog_file);
            TEST_CHECK(!document.empty(), "fix-A2 (B1): the persisted document is readable");
            TEST_CHECK(document.find(digest) == std::string::npos,
                       "fix-A2 (B1): no digest of the retired key anywhere in the persisted "
                       "JSON (whole-document scan)");
            TEST_CHECK(document.find(blob1) == std::string::npos,
                       "fix-A2 (B1): no DPAPI blob of the retired key anywhere in the "
                       "persisted JSON (whole-document scan)");
            TEST_CHECK(document.find("\"api_key_dpapi\": \"\"") != std::string::npos,
                       "fix-A2 (B1): the active block's pair fields persist EMPTY (the "
                       "field names stay — REQ-051 clears the values, not the schema)");
            TEST_CHECK(document.find(plaintext) == std::string::npos,
                       "fix-A2 (B1): nor the cleartext");

            // R1-12 interplay: the prune went through the verb, so an emptied
            // library persists as an explicit [] and the next load cannot
            // re-run the migration synthesis.
            TEST_CHECK(document.find("\"openai_profiles\": []") != std::string::npos,
                       "fix-A2 (B1): the emptied library persists as an explicit [] (the "
                       "fold-touched record), so the migration cannot re-synthesize");
            AppConfig reloaded;
            TEST_CHECK(reloaded.FromJsonString(document) &&
                           reloaded.openai_profiles.empty() && reloaded.openai.base_url.empty(),
                       "fix-A2 (B1): a reload of the delete's output carries no profile");
        }

        // (B2) main.cpp's kDeleted sequence on an INDEPENDENT instance: the
        // second persist site closes the leak by itself.
        {
            AppConfig owning;
            TEST_CHECK(owning.LoadFromFile(main_file),
                       "fix-A2 (B2): the owning config loads the same pre-B2 document");
            TEST_CHECK(owning.openai_profiles.size() == 1,
                       "fix-A2 (B2): the startup synthesis is the second site's precondition");
            const OpenAiConfig retired = owning.openai;
            owning.openai = OpenAiConfig{};
            std::vector<OpenAiProfile> kept_profiles = owning.openai_profiles;
            if (EraseOpenAiProfileMatchingKey(kept_profiles, retired) > 0) {
                owning.SetOpenAiProfiles(std::move(kept_profiles));
            }
            TEST_CHECK(owning.SaveToFile(main_file),
                       "fix-A2 (B2): the kDeleted reconcile save succeeds");
            const std::string document = read_file(main_file);
            TEST_CHECK(!document.empty() && document.find(digest) == std::string::npos &&
                           document.find(blob1) == std::string::npos,
                       "fix-A2 (B2): the second persist site alone also writes no trace of "
                       "the retired credential (this is the site the dialog's save cannot "
                       "cover)");
        }

        // (B3) an unrelated pre-existing profile survives both sites.
        {
            std::string unrelated_digest;
            std::string unrelated_plaintext = "sk-other-account-987654321";
            std::string unrelated_blob;
            std::string unrelated_edit = unrelated_plaintext;
            TEST_CHECK(ProtectOpenAiApiKey(unrelated_edit, unrelated_blob) &&
                           OpenAiSha256Hex(unrelated_plaintext, unrelated_digest) &&
                           unrelated_digest.size() == 64,
                       "fix-A2 (B3): the unrelated profile's pair is protectable");
            const std::string with_unrelated =
                "{\n"
                "  \"openai\": {\n"
                "    \"base_url\": \"https://api.openai.com\",\n"
                "    \"model\": \"gpt-4o-mini\",\n"
                "    \"api_key_dpapi\": \"" + blob1 + "\",\n"
                "    \"api_key_sha256\": \"" + digest + "\"\n"
                "  },\n"
                "  \"openai_profiles\": [\n"
                "    {\n"
                "      \"name\": \"openai / gpt-4o-mini\",\n"
                "      \"base_url\": \"https://api.openai.com\",\n"
                "      \"model\": \"gpt-4o-mini\",\n"
                "      \"api_key_dpapi\": \"" + blob1 + "\",\n"
                "      \"api_key_sha256\": \"" + digest + "\"\n"
                "    },\n"
                "    {\n"
                "      \"name\": \"other / other-model\",\n"
                "      \"base_url\": \"https://api.other.example\",\n"
                "      \"model\": \"other-model\",\n"
                "      \"api_key_dpapi\": \"" + unrelated_blob + "\",\n"
                "      \"api_key_sha256\": \"" + unrelated_digest + "\"\n"
                "    }\n"
                "  ]\n"
                "}\n";
            TEST_CHECK(write_file(unrelated_file, with_unrelated),
                       "fix-A2 (B3): the two-profile fixture is written");
            AppConfig persisted;
            TEST_CHECK(persisted.LoadFromFile(unrelated_file) &&
                           persisted.openai_profiles.size() == 2,
                       "fix-A2 (B3): the present-key library loads authoritatively");
            const OpenAiConfig retired = persisted.openai;
            ClearOpenAiSettings(persisted.openai);
            std::vector<OpenAiProfile> kept_profiles = persisted.openai_profiles;
            if (EraseOpenAiProfileMatchingKey(kept_profiles, retired) > 0) {
                persisted.SetOpenAiProfiles(std::move(kept_profiles));
            }
            TEST_CHECK(persisted.SaveToFile(unrelated_file),
                       "fix-A2 (B3): the delete's save succeeds");
            const std::string document = read_file(unrelated_file);
            TEST_CHECK(document.find(digest) == std::string::npos &&
                           document.find(blob1) == std::string::npos,
                       "fix-A2 (B3): the mirror's credential is gone");
            TEST_CHECK(document.find("other / other-model") != std::string::npos &&
                           document.find(unrelated_digest) != std::string::npos,
                       "fix-A2 (B3): the unrelated profile and its pair survive the delete");
            AppConfig reloaded;
            TEST_CHECK(reloaded.FromJsonString(document) &&
                           reloaded.openai_profiles.size() == 1 &&
                           reloaded.openai_profiles[0].name == "other / other-model",
                       "fix-A2 (B3): a reload shows exactly the unrelated profile");
        }

        // (B4) negative: a KEYLESS active block removes only the keyless
        // identity-matching profile; a differently-keyed profile at the same
        // endpoint stays.
        {
            const std::filesystem::path keyless_file =
                temp_dir / "emebala_fixa2_keyless_delete.json";
            const std::string keyless_doc =
                "{\n"
                "  \"openai\": {\n"
                "    \"base_url\": \"https://api.openai.com\",\n"
                "    \"model\": \"gpt-4o-mini\"\n"
                "  },\n"
                "  \"openai_profiles\": [\n"
                "    {\n"
                "      \"name\": \"openai / gpt-4o-mini\",\n"
                "      \"base_url\": \"https://api.openai.com\",\n"
                "      \"model\": \"gpt-4o-mini\"\n"
                "    },\n"
                "    {\n"
                "      \"name\": \"other key\",\n"
                "      \"base_url\": \"https://api.openai.com\",\n"
                "      \"model\": \"gpt-4o-mini\",\n"
                "      \"api_key_dpapi\": \"" + blob2 + "\",\n"
                "      \"api_key_sha256\": \"" + digest + "\"\n"
                "    }\n"
                "  ]\n"
                "}\n";
            TEST_CHECK(write_file(keyless_file, keyless_doc),
                       "fix-A2 (B4): the keyless fixture is written");
            AppConfig persisted;
            TEST_CHECK(persisted.LoadFromFile(keyless_file) &&
                           persisted.openai_profiles.size() == 2,
                       "fix-A2 (B4): the fixture's two profiles load");
            const OpenAiConfig retired = persisted.openai;
            TEST_CHECK(retired.api_key_dpapi.empty() && retired.api_key_sha256.empty(),
                       "fix-A2 (B4): the deleted block carries no key pair (the fallback "
                       "path)");
            ClearOpenAiSettings(persisted.openai);
            std::vector<OpenAiProfile> kept_profiles = persisted.openai_profiles;
            const std::size_t removed =
                EraseOpenAiProfileMatchingKey(kept_profiles, retired);
            TEST_CHECK(removed == 1 && kept_profiles.size() == 1 &&
                           kept_profiles[0].name == "other key",
                       "fix-A2 (B4): a keyless delete removes only the keyless "
                       "identity-matching profile; the same-endpoint profile with a "
                       "DIFFERENT key is left untouched");
            std::filesystem::remove(keyless_file);
        }

        std::filesystem::remove(dialog_file);
        std::filesystem::remove(main_file);
        std::filesystem::remove(unrelated_file);
    }

    // ---- (C) source pins: both persist sites + the write rule -------------
    {
        auto read_norm = [](const wchar_t* relative, std::string& out) {
            const std::filesystem::path path = ResolveRepoFile(relative);
            if (path.empty()) return false;
            std::ifstream in(path, std::ios::binary);
            if (!in) return false;
            const std::string raw((std::istreambuf_iterator<char>(in)),
                                  std::istreambuf_iterator<char>());
            std::string norm;
            norm.reserve(raw.size());
            for (std::size_t i = 0; i < raw.size(); ++i) {
                if (raw[i] == '\r' && i + 1 < raw.size() && raw[i + 1] == '\n') continue;
                norm.push_back(raw[i]);
            }
            out.swap(norm);
            return true;
        };
        std::string dialog_src;
        std::string main_src;
        const bool dialog_ok = read_norm(L"src\\ui\\openai_settings_window.cpp", dialog_src);
        const bool main_ok = read_norm(L"src\\main.cpp", main_src);
        TEST_CHECK(dialog_ok && main_ok,
                   "fix-A2 (C): both persist-site sources resolve (R1-07 lesson: a source "
                   "pin never passes over zero assertions)");

        // (C1) the dialog's delete branch order: capture -> clear -> prune -> save.
        if (dialog_ok) {
            const std::size_t del_at = dialog_src.find("case IDC_DELETE_BTN: {");
            const std::size_t next_case = dialog_src.find("case IDC_PROFILE_SAVE_BTN", del_at);
            const std::string branch =
                del_at == std::string::npos
                    ? std::string()
                    : dialog_src.substr(del_at, next_case == std::string::npos
                                                    ? std::string::npos
                                                    : next_case - del_at);
            TEST_CHECK(!branch.empty(), "fix-A2 (C1): the delete branch is locatable");
            const std::size_t capture = branch.find("const OpenAiConfig retired = persisted.openai;");
            const std::size_t clear =
                branch.find("ClearOpenAiSettings(persisted.openai)");
            const std::size_t prune = branch.find("EraseOpenAiProfileMatchingKey(");
            const std::size_t write = branch.find("persisted.SetOpenAiProfiles(");
            const std::size_t save = branch.find("persisted.SaveToFile()");
            TEST_CHECK(capture != std::string::npos && clear != std::string::npos &&
                           prune != std::string::npos && write != std::string::npos &&
                           save != std::string::npos,
                       "fix-A2 (C1): capture / clear / prune / verb / save are all present "
                       "in the delete branch");
            TEST_CHECK(capture < clear && clear < prune && prune < write && write < save,
                       "fix-A2 (C1): the identity is captured BEFORE the clear, the prune "
                       "runs before the verb and the verb before the save — the "
                       "resurrection order is closed");
        }

        // (C2) the helper matches the digest first and only then falls back to
        // (base_url, model) for a keyless block.
        if (dialog_ok) {
            const std::size_t helper_at =
                dialog_src.find("std::size_t EraseOpenAiProfileMatchingKey(");
            const std::string helper =
                helper_at == std::string::npos ? std::string() : dialog_src.substr(helper_at, 3000);
            TEST_CHECK(!helper.empty(), "fix-A2 (C2): the helper definition is locatable");
            const std::size_t digest_at = helper.find("profile.cfg.api_key_sha256 ==");
            const std::size_t blob_at = helper.find("profile.cfg.api_key_dpapi ==");
            const std::size_t fallback_at = helper.find("EqualsIgnoreCaseAscii<char>(");
            TEST_CHECK(digest_at != std::string::npos && blob_at != std::string::npos &&
                           fallback_at != std::string::npos,
                       "fix-A2 (C2): the helper names the digest, the blob and the keyless "
                       "fallback");
            TEST_CHECK(digest_at < blob_at && blob_at < fallback_at,
                       "fix-A2 (C2): DIGEST first, the blob second, the (base_url, model) "
                       "fallback last — the stable identity wins");
            TEST_CHECK(helper.find("deleted.base_url.empty() && deleted.model.empty()") !=
                               std::string::npos &&
                           helper.find("profile.cfg.api_key_dpapi.empty() &&") !=
                               std::string::npos,
                       "fix-A2 (C2): an identity-less block removes nothing, and the "
                       "fallback only matches keyless entries");
        }

        // (C3) main.cpp's kDeleted seam: capture -> prune -> verb -> save, and
        // no direct member assignment anywhere (R1-02 caller half).
        if (main_ok) {
            const std::size_t seam_at =
                main_src.find("g_apply_openai_deleted = [&](const emebalachat::OpenAiConfig& edited) {");
            const std::size_t seam_end = main_src.find("REQ-048 R2-D", seam_at);
            const std::string seam =
                seam_at == std::string::npos
                    ? std::string()
                    : main_src.substr(seam_at, seam_end == std::string::npos
                                                    ? std::string::npos
                                                    : seam_end - seam_at);
            TEST_CHECK(!seam.empty(), "fix-A2 (C3): the kDeleted seam body is locatable");
            const std::size_t capture = seam.find("const emebalachat::OpenAiConfig retired = config.openai;");
            // 261122_0001 fix-E (R2-N2): the mirror write is the LOCKED VERB
            // now (the old `config.openai = edited;` direct assignment is the
            // exact race this unit migrated).
            const std::size_t mirror = seam.find("config.SetOpenAiConfig(edited);");
            const std::size_t prune = seam.find("EraseOpenAiProfileMatchingKey(");
            const std::size_t write = seam.find("config.SetOpenAiProfiles(");
            const std::size_t save = seam.find("config.SaveToFile();");
            TEST_CHECK(capture != std::string::npos && mirror != std::string::npos &&
                           prune != std::string::npos && write != std::string::npos &&
                           save != std::string::npos,
                       "fix-A2 (C3): the kDeleted seam captures the retired identity, "
                       "prunes, writes through the verb and saves");
            TEST_CHECK(capture < mirror && mirror < prune && prune < write && write < save,
                       "fix-A2 (C3): capture precedes the clear, and the prune + verb precede "
                       "the seam's SaveToFile (the second persist site is closed)");
            TEST_CHECK(seam.find("openai_profiles =") == std::string::npos,
                       "fix-A2 (C3): the seam never assigns the library member directly");
            std::size_t direct_assigns = 0;
            for (std::size_t pos = main_src.find("config.openai_profiles =");
                 pos != std::string::npos;
                 pos = main_src.find("config.openai_profiles =", pos + 1)) {
                ++direct_assigns;
            }
            TEST_CHECK(direct_assigns == 0,
                       "fix-A2 (C3): NO direct config.openai_profiles assignment survives in "
                       "main.cpp — every write routes through SetOpenAiProfiles (R1-02)");
            TEST_CHECK(main_src.find("emebalachat::s_pending_openai_profiles = "
                                     "config.openai_profiles;") != std::string::npos,
                       "fix-A2 (C3): the deferred-open seed stays a read COPY (not a "
                       "persist site: the kDeleted branch never applies the fold)");
        }
    }

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] 261122_0001 fix-A2 delete resurrection suite passed." << std::endl;
    } else {
        std::cout << "[FAIL] 261122_0001 fix-A2 delete resurrection suite: "
                  << (g_failed_count - failures_before) << " check(s) failed." << std::endl;
    }
}

// ---------------------------------------------------------------------------
// 261203_0001 SP-2 (Option 2 system prompt): the OpenAI request seam.
//
// Covers the SP-2 unit contract:
//   (1) request-shape defaults: a fresh OpenAiConfig is Inherit with no
//       payload, so ResolveOpenAiRequestSystemPrompt returns today's
//       BuildOpenAiSystemPrompt bytes and asks for the system object;
//   (2) the mode matrix: Inherit/Builtin -> built-in, Custom -> per-request
//       {source}/{target} render, Empty -> include_system=false;
//   (3) golden request bodies: the 8-argument BuildChatBody stays
//       byte-identical to the pre-SP-2 literal, and the Empty arm
//       (BuildChatBodyWithoutSystem) differs ONLY by the removed system
//       object, including the reasoning_effort/stream/temperature tail;
//   (4) the profile -> global -> common -> built-in chain resolved through
//       the SP-1 pure helper, including active-profile identity matching
//       (base_url case-insensitive / model case-sensitive);
//   (5) persistence isolation: the request-shape fields never serialize into
//       config.json (the T13/T14 split) and an all-Inherit config emits no
//       system_prompt key at all;
//   (6) main.cpp load/save/delete/hub/reset bridge source pins (order +
//       presence), Empty/Builtin hub publication, and the negative Google
//       pin (no system-prompt code path);
//   (7) profile save/select/delete/migration continuity for the pair (the
//       SP-1 lifecycle, re-pinned at the SP-2 request seam).
// ---------------------------------------------------------------------------
void TestOpenAiSystemPromptSp2() {
    std::cout << "[RUN] Testing SP-2 OpenAI system-prompt request seam..." << std::endl;
    const int failures_before = g_failed_count;

    // The EXACT pre-SP-2 body for a simple system/user pair (2A-2 pin).
    const std::string kLegacyBody =
        "{\"model\":\"m\",\"messages\":[{\"role\":\"system\",\"content\":\"sys\"},"
        "{\"role\":\"user\",\"content\":\"u\"}]}";

    // ---- (1) request-shape defaults --------------------------------------
    {
        OpenAiConfig cfg;
        TEST_CHECK(cfg.system_prompt_mode == SystemPromptMode::Inherit &&
                       cfg.system_prompt.empty(),
                   "SP-2: a fresh OpenAiConfig is Inherit with no payload");
        bool include = false;
        const std::string text =
            ResolveOpenAiRequestSystemPrompt(cfg, "KO", "EN", &include);
        TEST_CHECK(include, "SP-2: the default path includes the system object");
        TEST_CHECK(text == BuildOpenAiSystemPrompt("KO", "EN"),
                   "SP-2: Inherit resolves to the built-in prompt bytes");
        TEST_CHECK(BuildChatBody("m", text, "u", "", false) ==
                       "{\"model\":\"m\",\"messages\":[{\"role\":\"system\","
                       "\"content\":\"" + text + "\"},"
                       "{\"role\":\"user\",\"content\":\"u\"}]}",
                   "SP-2: the default cfg path builds the legacy body shape");
    }

    // ---- (2) mode matrix --------------------------------------------------
    {
        OpenAiConfig cfg;
        bool include = false;
        cfg.system_prompt_mode = SystemPromptMode::Builtin;
        TEST_CHECK(ResolveOpenAiRequestSystemPrompt(cfg, "KO", "EN", &include) ==
                           BuildOpenAiSystemPrompt("KO", "EN") &&
                       include,
                   "SP-2: Builtin is byte-identical to Inherit at the request seam");

        cfg.system_prompt_mode = SystemPromptMode::Custom;
        cfg.system_prompt = "Translate {source} into {target}. {target} only.";
        const std::string custom =
            ResolveOpenAiRequestSystemPrompt(cfg, "ko", "en", &include);
        TEST_CHECK(include && custom == "Translate Korean into English. English only.",
                   "SP-2: Custom renders {source}/{target} replace-all per request");
        // AUTO and raw-token fallbacks use the same registry ladder.
        cfg.system_prompt = "{source}->{target}";
        TEST_CHECK(ResolveOpenAiRequestSystemPrompt(cfg, "auto", "ja", &include) ==
                       "Auto Detect->Japanese",
                   "SP-2: AUTO source renders the registry AUTO name");
        // JSON-significant custom text is escaped by the builder, not here.
        cfg.system_prompt = "line1\n\"quoted\"";
        const std::string escaped = BuildChatBody(
            "m", ResolveOpenAiRequestSystemPrompt(cfg, "KO", "EN", &include),
            "u", "", false);
        TEST_CHECK(escaped.find("line1\\n\\\"quoted\\\"") != std::string::npos,
                   "SP-2: custom text rides JsonEscape in the request body");

        cfg.system_prompt_mode = SystemPromptMode::Empty;
        cfg.system_prompt.clear();
        const std::string empty =
            ResolveOpenAiRequestSystemPrompt(cfg, "KO", "EN", &include);
        TEST_CHECK(!include && empty.empty(),
                   "SP-2: Empty asks for NO system object and no text");
        // A null out-param is legal (text-only callers).
        TEST_CHECK(ResolveOpenAiRequestSystemPrompt(cfg, "KO", "EN", nullptr).empty(),
                   "SP-2: a null include out-param is accepted");
    }

    // ---- (3) golden request bodies ---------------------------------------
    {
        TEST_CHECK(BuildChatBody("m", "sys", "u", "", false) == kLegacyBody,
                   "SP-2: the 6-arg builder is byte-identical to the pre-SP-2 golden");
        TEST_CHECK(BuildChatBody("m", "sys", "u", "", false, false, false, 0.2f) ==
                       kLegacyBody,
                   "SP-2: the 8-arg builder (default temperature) is byte-identical");
        const std::string empty =
            BuildChatBodyWithoutSystem("m", "u", "", false, false, false, 0.2f);
        TEST_CHECK(empty ==
                       "{\"model\":\"m\",\"messages\":[{\"role\":\"user\","
                       "\"content\":\"u\"}]}",
                   "SP-2: the Empty arm removes ONLY the system object");
        TEST_CHECK(empty.find("system") == std::string::npos,
                   "SP-2: no system role/object survives the Empty arm");
        const std::string empty_full = BuildChatBodyWithoutSystem(
            "m", "u", "high", false, /*stream=*/true, /*send_temperature=*/true,
            0.7f);
        TEST_CHECK(empty_full ==
                       "{\"model\":\"m\",\"messages\":[{\"role\":\"user\","
                       "\"content\":\"u\"}],\"reasoning_effort\":\"high\","
                       "\"stream\":true,\"temperature\":0.7}",
                   "SP-2: the Empty arm keeps effort/stream/temperature tail semantics");
    }

    // ---- (4) profile -> global -> common -> builtin -----------------------
    {
        SystemPromptScopeState profile;
        SystemPromptScopeState global;
        SystemPromptScopeState common;
        profile.mode = SystemPromptMode::Custom;
        profile.text = "PROFILE {target}";
        global.mode = SystemPromptMode::Custom;
        global.text = "GLOBAL";
        common.mode = SystemPromptMode::Custom;
        common.text = "COMMON";
        SystemPromptScopeState resolved =
            ResolveOpenAiSystemPrompt(profile, global, common);
        TEST_CHECK(resolved.mode == SystemPromptMode::Custom &&
                       resolved.text == "PROFILE {target}",
                   "SP-2: profile wins the chain");
        OpenAiConfig cfg;
        cfg.system_prompt_mode = resolved.mode;
        cfg.system_prompt = resolved.text;
        bool include = false;
        TEST_CHECK(ResolveOpenAiRequestSystemPrompt(cfg, "KO", "JA", &include) ==
                           "PROFILE Japanese" &&
                       include,
                   "SP-2: the resolved profile prompt renders at the request seam");

        profile.mode = SystemPromptMode::Empty;
        profile.text.clear();
        resolved = ResolveOpenAiSystemPrompt(profile, global, common);
        cfg.system_prompt_mode = resolved.mode;
        cfg.system_prompt = resolved.text;
        TEST_CHECK(ResolveOpenAiRequestSystemPrompt(cfg, "KO", "EN", &include).empty() &&
                       !include,
                   "SP-2: an explicit profile Empty beats an inherited Custom");

        profile = SystemPromptScopeState{};
        global.mode = SystemPromptMode::Builtin;
        resolved = ResolveOpenAiSystemPrompt(profile, global, common);
        TEST_CHECK(resolved.mode == SystemPromptMode::Builtin,
                   "SP-2: profile inherit falls through to the openai global Builtin");
        global = SystemPromptScopeState{};
        resolved = ResolveOpenAiSystemPrompt(profile, global, common);
        TEST_CHECK(resolved.mode == SystemPromptMode::Custom &&
                       resolved.text == "COMMON",
                   "SP-2: global inherit falls through to common");
        common = SystemPromptScopeState{};
        resolved = ResolveOpenAiSystemPrompt(profile, global, common);
        TEST_CHECK(resolved.mode == SystemPromptMode::Inherit,
                   "SP-2: all-inherit resolves to Inherit (the caller uses built-in)");

        // Active-profile identity matching: base_url ASCII case-insensitive,
        // model case-sensitive (PlanOpenAiProfileUpsert, the main.cpp bridge).
        OpenAiProfile stored;
        stored.name = "A / m";
        stored.cfg.base_url = "https://API.Example.com";
        stored.cfg.model = "Model-X";
        stored.prompt.mode = SystemPromptMode::Custom;
        stored.prompt.text = "stored profile";
        const std::vector<OpenAiProfile> library{stored};
        OpenAiConfig active;
        active.base_url = "https://api.example.COM";
        active.model = "Model-X";
        const std::size_t match = PlanOpenAiProfileUpsert(library, active);
        TEST_CHECK(match == 0,
                   "SP-2: the active profile matches by host case + exact model");
        active.model = "model-x";
        TEST_CHECK(PlanOpenAiProfileUpsert(library, active) == library.size(),
                   "SP-2: model case is significant (no false profile match)");
    }

    // ---- (5) persistence isolation ---------------------------------------
    {
        AppConfig cfg;
        cfg.openai.system_prompt_mode = SystemPromptMode::Custom;
        cfg.openai.system_prompt = "request-only payload";
        const std::string emitted = cfg.ToJsonString();
        TEST_CHECK(emitted.find("request-only payload") == std::string::npos &&
                       emitted.find("\"system_prompt\"") == std::string::npos,
                   "SP-2: request-shape fields never serialize into config.json");
        // An all-Inherit config emits no new key at all (absent-key migration).
        AppConfig fresh;
        const std::string fresh_json = fresh.ToJsonString();
        TEST_CHECK(fresh_json.find("\"system_prompt\"") == std::string::npos &&
                       fresh_json.find("\"local\"") == std::string::npos &&
                       fresh_json.find("\"user_gguf\"") == std::string::npos,
                   "SP-2: a default config is byte-shaped exactly like pre-SP-1");
        // A profile's OpenAiConfig carries the request-shape fields too (the
        // dialog stages a whole OpenAiConfig); they must not leak into the
        // entry's persisted shape either.
        OpenAiProfile profile;
        profile.name = "p";
        profile.cfg.base_url = "https://api.example.com";
        profile.cfg.model = "m";
        profile.cfg.system_prompt_mode = SystemPromptMode::Custom;
        profile.cfg.system_prompt = "request-only profile payload";
        AppConfig with_profile;
        with_profile.SetOpenAiProfiles({profile});
        const std::string profile_json = with_profile.ToJsonString();
        TEST_CHECK(profile_json.find("request-only profile payload") ==
                           std::string::npos &&
                       profile_json.find("\"system_prompt\"") == std::string::npos,
                   "SP-2: profile entries never serialize the request-shape fields");
    }

    // ---- (6) main.cpp bridge source pins + Google negative pin -----------
    {
        std::string main_src;
        TEST_CHECK(ReadRepoSrc(L"src\\main.cpp", main_src),
                   "SP-2: src/main.cpp is readable");
        if (!main_src.empty()) {
            TEST_CHECK(main_src.find("PlanOpenAiProfileUpsert(config.openai_profiles, "
                                     "config.openai)") != std::string::npos,
                       "SP-2: the bridge resolves the active profile by storage identity");
            TEST_CHECK(main_src.find("ResolveOpenAiSystemPrompt(") != std::string::npos,
                       "SP-2: the bridge resolves profile -> global -> common");
            std::size_t bridges = 0;
            for (std::size_t p = main_src.find("ApplyOpenAiSystemPromptBridge(config);");
                 p != std::string::npos;
                 p = main_src.find("ApplyOpenAiSystemPromptBridge(config);", p + 1)) {
                ++bridges;
            }
            TEST_CHECK(bridges >= 3,
                       "SP-2: load, dialog-save and delete all run the bridge");
            const std::size_t apply_at =
                main_src.find("g_apply_openai_settings = [&]");
            const std::size_t apply_end =
                main_src.find("g_apply_openai_deleted = [&]", apply_at);
            const std::string apply = main_src.substr(
                apply_at, apply_end == std::string::npos ? std::string::npos
                                                         : apply_end - apply_at);
            const std::size_t adopt = apply.find("SetOpenAiProfiles(");
            const std::size_t bridge = apply.find("ApplyOpenAiSystemPromptBridge(config);");
            const std::size_t push = apply.find("engine.SetOpenAiConfig(config.openai);");
            TEST_CHECK(adopt != std::string::npos && bridge != std::string::npos &&
                           push != std::string::npos && adopt < bridge && bridge < push,
                       "SP-2: save adopts the library, resolves, THEN pushes the engine");
            const std::size_t del_at =
                main_src.find("g_apply_openai_deleted = [&]");
            const std::string del = main_src.substr(del_at);
            const std::size_t prune = del.find("EraseOpenAiProfileMatchingKey(");
            const std::size_t del_bridge =
                del.find("ApplyOpenAiSystemPromptBridge(config);");
            const std::size_t del_push = del.find("engine.SetOpenAiConfig(config.openai);");
            TEST_CHECK(prune != std::string::npos &&
                           del_bridge != std::string::npos &&
                           del_push != std::string::npos && prune < del_bridge &&
                           del_bridge < del_push,
                       "SP-2: delete prunes, re-resolves, THEN pushes the engine");

            // SP1-01: the hub's injectable save callback is the single persist
            // seam for both the ordinary hub and the dedicated prompt editor.
            // Pin the successful-save order without linking wWinMain.
            const std::size_t hub_at = main_src.find("/*save_config=*/");
            const std::size_t hub_end = main_src.find("/*after_apply=*/", hub_at);
            const std::string hub = main_src.substr(
                hub_at, hub_end == std::string::npos ? std::string::npos
                                                     : hub_end - hub_at);
            const std::size_t save = hub.find("cfg.SaveToFile();");
            const std::size_t saved_gate = hub.find("if (saved) {");
            const std::size_t local = hub.find("ApplyLocalSystemPromptBridge(cfg, engine);");
            const std::size_t hub_bridge = hub.find("ApplyOpenAiSystemPromptBridge(cfg);");
            const std::size_t hub_push = hub.find("engine.SetOpenAiConfig(cfg.openai);");
            TEST_CHECK(save != std::string::npos && saved_gate != std::string::npos &&
                           local != std::string::npos && hub_bridge != std::string::npos &&
                           hub_push != std::string::npos && save < saved_gate &&
                           saved_gate < local && local < hub_bridge && hub_bridge < hub_push,
                       "SP1-01: hub save publishes local then resolved OpenAI AFTER save");
            const std::size_t bridge_definition =
                main_src.find("void ApplyOpenAiSystemPromptBridge(AppConfig& config) {");
            const std::size_t bridge_end = main_src.find("} // namespace (anon)",
                                                         bridge_definition);
            const std::string bridge_body = main_src.substr(
                bridge_definition,
                bridge_end == std::string::npos ? std::string::npos
                                                : bridge_end - bridge_definition);
            TEST_CHECK(bridge_body.find("SystemPromptMode::Empty") == std::string::npos &&
                           bridge_body.find("SystemPromptMode::Builtin") == std::string::npos &&
                           bridge_body.find("resolved.mode") != std::string::npos &&
                           bridge_body.find("resolved.text") != std::string::npos,
                       "SP1-01: the hub bridge copies Empty/Builtin without a mode filter");
            TEST_CHECK(hub.find("engine.SetOpenAiConfig(cfg.openai);") == hub_push &&
                           hub.find("ApplyOpenAiSystemPromptBridge(cfg);") == hub_bridge,
                       "SP1-01: hub callback has one OpenAI resolution and one push");
        }
        std::string client_src;
        TEST_CHECK(ReadRepoSrc(L"src\\openai_compatible_client.cpp", client_src),
                   "SP-2: src/openai_compatible_client.cpp is readable");
        if (!client_src.empty()) {
            TEST_CHECK(client_src.find("ResolveOpenAiRequestSystemPrompt(") !=
                           std::string::npos,
                       "SP-2: ChatCompletion resolves the request system prompt");
            TEST_CHECK(client_src.find("BuildChatBodyWithoutSystem(cfg.model") !=
                           std::string::npos,
                       "SP-2: the Empty arm is wired into the chunk request path");
            TEST_CHECK(client_src.find("OPENAI/ChatCompletion/014: system prompt") !=
                           std::string::npos &&
                           client_src.find("system.c_str()") == std::string::npos,
                       "SP-2: the new DIAG is shape-only (length, never content)");
        }
        std::string google_cpp;
        std::string google_hpp;
        TEST_CHECK(ReadRepoSrc(L"src\\google_translate.cpp", google_cpp) &&
                       ReadRepoSrc(L"src\\google_translate.hpp", google_hpp),
                   "SP-2: the Google sources are readable for the negative pin");
        TEST_CHECK(google_cpp.find("\"system_prompt\"") == std::string::npos &&
                       google_cpp.find("SystemPrompt") == std::string::npos &&
                       google_hpp.find("\"system_prompt\"") == std::string::npos &&
                       google_hpp.find("SystemPrompt") == std::string::npos,
                   "SP-2: Google has NO system-prompt code path (untouched)");
    }

    // ---- (7) profile save/select/delete/migration continuity -------------
    {
        OpenAiProfile profile;
        profile.name = "openai / gpt-4o-mini";
        profile.cfg.base_url = "https://api.openai.com";
        profile.cfg.model = "gpt-4o-mini";
        profile.prompt.mode = SystemPromptMode::Custom;
        profile.prompt.text = "profile body";
        AppConfig cfg;
        cfg.SetOpenAiProfiles({profile});
        AppConfig loaded;
        TEST_CHECK(loaded.FromJsonString(cfg.ToJsonString()) &&
                       loaded.openai_profiles.size() == 1 &&
                       loaded.openai_profiles[0].prompt.mode ==
                           SystemPromptMode::Custom &&
                       loaded.openai_profiles[0].prompt.text == "profile body",
                   "SP-2: the pair survives profile save/select (round trip)");

        std::vector<OpenAiProfile> remaining = loaded.openai_profiles;
        remaining.clear();
        loaded.SetOpenAiProfiles(remaining);
        AppConfig after_delete;
        TEST_CHECK(after_delete.FromJsonString(loaded.ToJsonString()) &&
                       after_delete.openai_profiles.empty(),
                   "SP-2: profile delete stays intact (the empty fold persists)");

        // Pre-SP-1 active block: migration synthesizes a profile whose pair
        // comes from the block (SP-1 contract), and the request seam keeps
        // the legacy body for an all-inherit file.
        const std::string legacy =
            "{\"openai\":{\"base_url\":\"https://api.openai.com\","
            "\"model\":\"gpt-4o-mini\",\"reasoning_effort\":\"\","
            "\"api_key_dpapi\":\"\",\"api_key_sha256\":\"\","
            "\"http_consent_given\":false,\"http_consent_origin\":\"\","
            "\"send_temperature\":false,\"temperature\":0.2}}";
        AppConfig migrated;
        TEST_CHECK(migrated.FromJsonString(legacy) &&
                       migrated.openai_profiles.size() == 1 &&
                       migrated.openai_profiles[0].prompt.mode ==
                           SystemPromptMode::Inherit,
                   "SP-2: migration of a pre-SP-1 block stays intact");
        bool include = false;
        OpenAiConfig legacy_cfg = migrated.openai;
        TEST_CHECK(ResolveOpenAiRequestSystemPrompt(legacy_cfg, "KO", "EN",
                                                    &include) ==
                           BuildOpenAiSystemPrompt("KO", "EN") &&
                       include,
                   "SP-2: a migrated legacy config keeps the built-in request bytes");
    }

    // ---- (8) 261204 SP1-07: the rendered-prompt bound at request construction
    //
    // Placeholder expansion can push a stored (already-capped) template past
    // the 16 KiB wire/config bound. The request seam REFUSES the request with
    // an honest cause — never truncates, never ships malformed UTF-8. The
    // premise is behaviorally pinned here; the gate itself is source-pinned
    // (ChatCompletion is the WinHTTP seam and has no offline harness).
    {
        OpenAiConfig cfg;
        cfg.system_prompt_mode = SystemPromptMode::Custom;
        std::string template_text;
        while (template_text.size() < kMaxSystemPromptConfigBytes - 64) {
            template_text += "{source} ";
        }
        cfg.system_prompt = template_text;
        bool include = true;
        const std::string rendered =
            ResolveOpenAiRequestSystemPrompt(cfg, "zh-TW", "en", &include);
        TEST_CHECK(include && rendered.size() > kMaxSystemPromptConfigBytes,
                   "SP1-07 openai: {source}/{target} expansion can exceed the 16 KiB "
                   "rendered bound (the request-construction gate's premise)");
        TEST_CHECK(emebalachat::enginehost::IsWellFormedUtf8(rendered),
                   "SP1-07 openai: the rendered overflow is well-formed UTF-8; the "
                   "refusal is about the bound, never silent corruption");

        std::string openai_cpp;
        TEST_CHECK(ReadRepoSrc(L"src\\openai_compatible_client.cpp", openai_cpp),
                   "SP1-07 openai: the OpenAI client source resolves");
        const std::string gate_marker = "rendered system prompt refused";
        const std::size_t gate_at = openai_cpp.find(gate_marker);
        const std::size_t resolve_at = openai_cpp.find("ResolveOpenAiRequestSystemPrompt(");
        TEST_CHECK(gate_at != std::string::npos && resolve_at != std::string::npos &&
                       gate_at > resolve_at &&
                       openai_cpp.find("system_prompt_over_cap (shorten the system prompt in Settings)") !=
                           std::string::npos &&
                       openai_cpp.find("system_prompt_invalid_utf8 (the system prompt is not valid UTF-8 text)") !=
                           std::string::npos,
                   "SP1-07 openai: ChatCompletion refuses over-cap/malformed renders after "
                   "resolving the prompt, with the honest cause tokens");
        TEST_CHECK(openai_cpp.find("if (include_system && !system.empty())") != std::string::npos &&
                       openai_cpp.find("enginehost::IsWellFormedUtf8(system)") != std::string::npos &&
                       openai_cpp.find("system.size() > kMaxSystemPromptConfigBytes") !=
                           std::string::npos,
                   "SP1-07 openai: the gate checks the RENDERED length against the shared "
                   "16 KiB constant and the wire well-formedness authority");
        TEST_CHECK(openai_cpp.find("BoundedUtf8Prefix") == std::string::npos &&
                       openai_cpp.find("CapOpenAiConfigField") == std::string::npos &&
                       openai_cpp.find("WireSystemPrompt(") == std::string::npos,
                   "SP1-07 openai: no truncation helper is reachable — an over-cap render is "
                   "refused, never cut on a code-point boundary");

        // Real request-construction call: the refusal is a PRE-HTTP gate, so a
        // loopback base URL is never contacted and no socket is opened. The
        // payload is over the cap WITHOUT placeholders (the placeholder-
        // expansion premise is pinned above with the zh-TW long-name render),
        // so the render cannot shrink it back under the bound for any pair.
        OpenAiConfig live;
        live.base_url = "https://127.0.0.1:9";
        live.model = "m";
        TEST_CHECK(ProtectOpenAiApiKey("sk-test-suite-token", live.api_key_dpapi),
                   "SP1-07 openai: a DPAPI test key round-trips for the live refusal probe");
        {
            std::string key_back;
            TEST_CHECK(UnprotectOpenAiApiKey(live.api_key_dpapi, key_back) &&
                           key_back == "sk-test-suite-token",
                       "SP1-07 openai: the DPAPI blob unprotected to the same token (the "
                       "WithUnprotectedKey precondition)");
        }
        live.system_prompt_mode = SystemPromptMode::Custom;
        live.system_prompt = std::string(kMaxSystemPromptConfigBytes + 1, 'x');
        std::string detail;
        const std::wstring refused = OpenAiCompatibleClient::ChatCompletion(
            live, "ko", "en", L"hello", &detail, TranslationTaskContext{});
        TEST_CHECK(refused.empty(),
                   "SP1-07 openai: the over-cap render request produced no translation "
                   "(refusal or failure, never a silent body)");
        TEST_CHECK(!detail.empty(),
                   "SP1-07 openai: the refusal carries a non-empty cause (pre-gate exits "
                   "record nothing — this check separates the two)");
        TEST_CHECK(detail.find("system_prompt_over_cap") != std::string::npos,
                   "SP1-07 openai: a real ChatCompletion call REFUSES the over-cap render "
                   "with the honest cause and no network I/O");
        // The malformed half of the contract, through the same live seam.
        live.system_prompt = std::string("bad\xC0\x80", 5);
        detail.clear();
        const std::wstring refused_utf8 = OpenAiCompatibleClient::ChatCompletion(
            live, "ko", "en", L"hello", &detail, TranslationTaskContext{});
        TEST_CHECK(refused_utf8.empty() &&
                       detail.find("system_prompt_invalid_utf8") != std::string::npos,
                   "SP1-07 openai: an undecodable render is refused too — no malformed "
                   "UTF-8 ever reaches the request body");
    }

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] SP-2 OpenAI system-prompt request seam passed." << std::endl;
    } else {
        std::cout << "[FAIL] SP-2 OpenAI system-prompt request seam: "
                  << (g_failed_count - failures_before) << " check(s) failed." << std::endl;
    }
}

// ===========================================================================
// 261203_0001 SP-3b: the per-profile system-prompt pair on the staged OpenAI
// profile form.
//
// Covered:
//   (A) the form bridges (four explicit modes, normalize folds, the shared
//       SP-3a 4000-cap refusal)
//   (B) the WM_INITDIALOG seed rule (identity match -> entry pair, else
//       Inherit) — the rule that makes an untouched [저장] loss-free
//   (C) staged save rides the pair into the entry; the pre-SP-1 migration
//       shape stays key-free until a scope is non-inherit (config writer)
//   (D) message-only hidden-window behavior: strip presence/seed, profile
//       pick reseed, editor (4000 bound, four radios, hints, apply/cancel,
//       over-cap refusal), [저장] staging, [프로필 삭제] with the confirm seam
//   (E) source pins: the dialog writes ONLY the entry pair (request-shape
//       fields stay main.cpp's bridge — global/profile precedence preserved)
//   (F) message-only rendered evidence (WM_PRINT DIB, never shown)
// Zero network. Zero synthetic input. Hidden windows only.
// ===========================================================================

static std::wstring Sp3bCtrlText(HWND dlg, int id) {
    const int count = ::GetWindowTextLengthW(::GetDlgItem(dlg, id));
    std::wstring text(static_cast<std::size_t>(count) + 1, L'\0');
    ::GetWindowTextW(::GetDlgItem(dlg, id), text.data(), count + 1);
    text.resize(static_cast<std::size_t>(count));
    return text;
}

// The SP-3a render posture, with the child-painting half made explicit:
// DefWindowProc's WM_PRINT (PRF_CHILDREN) translates children by the WINDOW
// origin (caption + frame included), so every child renders ~31 px low on a
// WS_CAPTION dialog. Paint the children ourselves with screen -> CLIENT
// translation (the SP-3a editor's WM_PRINT algorithm), then write the DIB as
// a BMP-with-.png-name evidence artifact (the SP-3a report cites the same
// format). No window is ever shown.
static bool Sp3bSavePng(HWND dlg, const std::wstring& path) {
    RECT rc{};
    ::GetClientRect(dlg, &rc);
    HDC screen = ::GetDC(nullptr);
    HDC mem = ::CreateCompatibleDC(screen);
    BITMAPINFO bmi{};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = rc.right;
    bmi.bmiHeader.biHeight = -rc.bottom;
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    void* bits = nullptr;
    HBITMAP dib = ::CreateDIBSection(screen, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (!dib || !bits) {
        if (dib) ::DeleteObject(dib);
        ::DeleteDC(mem);
        ::ReleaseDC(nullptr, screen);
        return false;
    }
    HGDIOBJ old = ::SelectObject(mem, dib);
    ::SendMessageW(dlg, WM_PRINT, reinterpret_cast<WPARAM>(mem),
                   PRF_CLIENT | PRF_ERASEBKGND);
    HWND children[64] = {};
    struct Sp3bChildrenCtx {
        HWND* out;
        std::size_t count;
    } ctx{children, 0};
    ::EnumChildWindows(
        dlg,
        [](HWND child, LPARAM param) -> BOOL {
            auto* c = reinterpret_cast<Sp3bChildrenCtx*>(param);
            if (c->count < 64) c->out[c->count++] = child;
            return TRUE;
        },
        reinterpret_cast<LPARAM>(&ctx));
    for (std::size_t i = ctx.count; i-- > 0;) {
        if ((::GetWindowLongW(children[i], GWL_STYLE) & WS_VISIBLE) == 0) continue;
        RECT cr{};
        ::GetWindowRect(children[i], &cr);
        ::MapWindowPoints(HWND_DESKTOP, dlg, reinterpret_cast<POINT*>(&cr), 2);
        POINT old_org{};
        ::SetViewportOrgEx(mem, cr.left, cr.top, &old_org);
        ::SendMessageW(children[i], WM_PRINT, reinterpret_cast<WPARAM>(mem),
                       PRF_CLIENT | PRF_ERASEBKGND | PRF_CHILDREN);
        ::SetViewportOrgEx(mem, old_org.x, old_org.y, nullptr);
    }
    BITMAPFILEHEADER fh{};
    BITMAPINFOHEADER bi{};
    fh.bfType = 0x4D42;
    fh.bfOffBits = sizeof(fh) + sizeof(BITMAPINFOHEADER);
    fh.bfSize = fh.bfOffBits + static_cast<DWORD>(rc.right * rc.bottom * 4);
    bi.biSize = sizeof(bi);
    bi.biWidth = rc.right;
    bi.biHeight = -rc.bottom;
    bi.biPlanes = 1;
    bi.biBitCount = 32;
    bi.biCompression = BI_RGB;
    HANDLE file = ::CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                               FILE_ATTRIBUTE_NORMAL, nullptr);
    DWORD written = 0;
    const bool ok = file != INVALID_HANDLE_VALUE &&
                    ::WriteFile(file, &fh, sizeof(fh), &written, nullptr) &&
                    ::WriteFile(file, &bi, sizeof(bi), &written, nullptr) &&
                    ::WriteFile(file, bits,
                                static_cast<DWORD>(rc.right * rc.bottom * 4), &written,
                                nullptr);
    if (file != INVALID_HANDLE_VALUE) ::CloseHandle(file);
    ::SelectObject(mem, old);
    ::DeleteObject(dib);
    ::DeleteDC(mem);
    ::ReleaseDC(nullptr, screen);
    return ok;
}

// Dispatches queued POSTED messages only (the kOpenAiMsgPromptApplied
// wake-up) — no synthetic input, no screen surface.
static void Sp3bPump() {
    MSG msg;
    while (::PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
        ::TranslateMessage(&msg);
        ::DispatchMessageW(&msg);
    }
}

static void Sp5SelectMode(HWND dlg, SystemPromptMode mode) {
    namespace eb = emebalachat;
    HWND combo = ::GetDlgItem(dlg, eb::kIdSpModeCombo);
    const WPARAM sel = (mode == SystemPromptMode::Invalid)
        ? static_cast<WPARAM>(-1)
        : static_cast<WPARAM>(mode);
    ::SendMessageW(combo, CB_SETCURSEL, sel, 0);
    ::SendMessageW(dlg, WM_COMMAND, MAKEWPARAM(eb::kIdSpModeCombo, CBN_SELCHANGE),
                   reinterpret_cast<LPARAM>(combo));
}

static int Sp5SelectedMode(HWND dlg) {
    namespace eb = emebalachat;
    return static_cast<int>(::SendMessageW(::GetDlgItem(dlg, eb::kIdSpModeCombo),
                                           CB_GETCURSEL, 0, 0));
}

static void Sp5SelectPresetSlot(HWND dlg, int slot) {
    namespace eb = emebalachat;
    HWND combo = ::GetDlgItem(dlg, eb::kIdSpPresetCombo);
    ::SendMessageW(combo, CB_SETCURSEL, static_cast<WPARAM>(slot), 0);
    ::SendMessageW(dlg, WM_COMMAND, MAKEWPARAM(eb::kIdSpPresetCombo, CBN_SELCHANGE),
                   reinterpret_cast<LPARAM>(combo));
}

static std::wstring Sp5PresetSlotText(HWND dlg, int slot) {
    namespace eb = emebalachat;
    HWND combo = ::GetDlgItem(dlg, eb::kIdSpPresetCombo);
    const LRESULT len = ::SendMessageW(combo, CB_GETLBTEXTLEN, static_cast<WPARAM>(slot), 0);
    if (len < 0) return {};
    std::wstring text(static_cast<std::size_t>(len), L'\0');
    ::SendMessageW(combo, CB_GETLBTEXT, static_cast<WPARAM>(slot),
                   reinterpret_cast<LPARAM>(text.data()));
    return text;
}

// 261229 W3 (CEO decision: ONE window only): the profile prompt editor is a
// single editing surface. Its retired ids - the 2-tab strip, the Tab-1 status
// panels and the preset hint / provenance paragraphs - keep their pinned
// values in openai_settings_window.hpp so the suite can assert their ABSENCE
// from every live dialog.
static constexpr WORD kSp5RetiredIds[] = {
    emebalachat::kIdSpTab,
    emebalachat::kIdSpEffectiveLabel, emebalachat::kIdSpEffectivePanel,
    emebalachat::kIdSpBuiltinLabel, emebalachat::kIdSpBuiltinPanel,
    emebalachat::kIdSpPresetInspectLabel, emebalachat::kIdSpPresetInspect,
    emebalachat::kIdSpInheritHint,
    emebalachat::kIdSpPresetActionHint, emebalachat::kIdSpPresetProvenance,
};

static bool Sp5RetiredControlsAbsent(HWND dlg) {
    if (dlg == nullptr) return false;
    for (const WORD id : kSp5RetiredIds) {
        if (::GetDlgItem(dlg, id) != nullptr) return false;
    }
    return true;
}

static bool Sp3bAutoYes(HWND) { return true; }

void TestOpenAiProfileSystemPromptSp3b() {
    std::cout << "[TEST] 261203_0001 SP-3b: per-profile system prompt staged form..."
              << std::endl;
    EnsureTestCaptureDir(L"docs/261203_0001_session_bugfix-v01012/sp3b-settings-strip-ko.png");
    EnsureTestCaptureDir(L"docs/261205_0002_session_v01012-completion/sp5-profile-ko.png");
    const int failures_before = g_failed_count;
    namespace eb = emebalachat;

    // ---- (A) the form bridges --------------------------------------------
    {
        OpenAiProfile profile = MakeProfile("p", "https://a.example.com", "m");
        TEST_CHECK(profile.prompt.mode == SystemPromptMode::Inherit && !profile.prompt.touched,
                   "SP-3b (A): a pre-SP-1 entry reads Inherit (absent-key migration state)");
        TEST_CHECK(eb::SystemPromptFormFromProfile(profile).mode == SystemPromptMode::Inherit,
                   "SP-3b (A): the form seed of a pre-SP-1 entry is Inherit");

        SystemPromptScopeState custom;
        custom.mode = SystemPromptMode::Custom;
        custom.text = "T {source} -> {target}";
        custom.touched = true;
        eb::ApplySystemPromptFormToProfile(profile, custom);
        TEST_CHECK(profile.prompt.mode == SystemPromptMode::Custom &&
                       profile.prompt.text == "T {source} -> {target}" && profile.prompt.touched,
                   "SP-3b (A): Custom rides the entry verbatim (placeholders kept)");
        TEST_CHECK(eb::SystemPromptFormFromProfile(profile).text == "T {source} -> {target}",
                   "SP-3b (A): profile -> form round trip keeps the payload");

        // Custom + empty text folds to the explicit Empty state (SP-3a choke).
        const SystemPromptScopeState folded =
            eb::SystemPromptStateFromText("", 0, SystemPromptMode::Custom);
        TEST_CHECK(folded.mode == SystemPromptMode::Empty && folded.text.empty(),
                   "SP-3b (A): Custom+\"\" folds to explicit Empty, never Inherit");
        eb::ApplySystemPromptFormToProfile(profile, folded);
        TEST_CHECK(profile.prompt.mode == SystemPromptMode::Empty && profile.prompt.text.empty(),
                   "SP-3b (A): Empty is stored explicitly and distinct from Inherit");

        // Builtin drops any stale payload (the normalize fold).
        SystemPromptScopeState builtin;
        builtin.mode = SystemPromptMode::Builtin;
        builtin.text = "stale";
        eb::ApplySystemPromptFormToProfile(profile, builtin);
        TEST_CHECK(profile.prompt.mode == SystemPromptMode::Builtin && profile.prompt.text.empty(),
                   "SP-3b (A): Builtin drops the stale payload");

        // Inherit (the reset state) drops the payload too.
        eb::ApplySystemPromptFormToProfile(profile, SystemPromptScopeState{});
        TEST_CHECK(profile.prompt.mode == SystemPromptMode::Inherit && profile.prompt.text.empty(),
                   "SP-3b (A): Inherit clears the payload");

        // The 4000 UTF-16-unit bound: the shared SP-3a choke REFUSES over-cap
        // text (no silent truncation, no silent reset).
        const SystemPromptScopeState over =
            eb::SystemPromptStateFromText("x", 4001, SystemPromptMode::Custom);
        TEST_CHECK(over.mode == SystemPromptMode::Inherit,
                   "SP-3b (A): a 4001-unit read-back is refused, not truncated");
        const SystemPromptScopeState at_cap =
            eb::SystemPromptStateFromText("x", 4000, SystemPromptMode::Custom);
        TEST_CHECK(at_cap.mode == SystemPromptMode::Custom,
                   "SP-3b (A): exactly 4000 units still applies");
    }

    // ---- (B) the seed rule -----------------------------------------------
    {
        std::vector<OpenAiProfile> library{
            MakeProfile("A", "https://a.example.com", "m1"),
            MakeProfile("B", "https://b.example.com", "m2")};
        library[1].prompt.mode = SystemPromptMode::Custom;
        library[1].prompt.text = "B prompt";
        library[1].prompt.touched = true;

        OpenAiConfig active;
        active.base_url = "https://A.EXAMPLE.COM"; // base_url: ASCII case-insensitive
        active.model = "m1";                       // model: case-sensitive
        TEST_CHECK(eb::SystemPromptFormForActiveBlock(library, active).mode ==
                       SystemPromptMode::Inherit,
                   "SP-3b (B): the identity-matched entry seeds the form (pre-SP-1 A -> Inherit)");

        active.model = "M1";
        TEST_CHECK(eb::SystemPromptFormForActiveBlock(library, active).mode ==
                       SystemPromptMode::Inherit,
                   "SP-3b (B): a case-mismatched model matches nothing (Inherit seed)");

        active.base_url = "https://b.example.com";
        active.model = "m2";
        const SystemPromptScopeState seeded = eb::SystemPromptFormForActiveBlock(library, active);
        TEST_CHECK(seeded.mode == SystemPromptMode::Custom && seeded.text == "B prompt",
                   "SP-3b (B): the matched entry's OWN pair seeds the form (never a resolved value)");

        active.base_url = "https://new.example.com";
        active.model = "m3";
        TEST_CHECK(eb::SystemPromptFormForActiveBlock(library, active).mode ==
                       SystemPromptMode::Inherit,
                   "SP-3b (B): a fresh endpoint seeds Inherit (what a new entry should carry)");
        TEST_CHECK(eb::SystemPromptFormForActiveBlock({}, active).mode == SystemPromptMode::Inherit,
                   "SP-3b (B): an empty library seeds Inherit");
    }

    // ---- (C) staged save + absent-key migration --------------------------
    {
        std::vector<OpenAiProfile> library{MakeProfile("keep", "https://a.example.com", "m1")};
        OpenAiConfig candidate;
        candidate.base_url = "https://a.example.com";
        candidate.model = "m1";
        std::vector<OpenAiProfile> out;
        std::size_t index = 0;
        TEST_CHECK(PlanOpenAiProfileSave(library, candidate, "{h} / {m}", out, index),
                   "SP-3b (C): the upsert plan accepts the candidate");
        // The untouched form (the init seed) writes Inherit back — loss-free.
        eb::ApplySystemPromptFormToProfile(out[index],
                                           eb::SystemPromptFormForActiveBlock(library, candidate));
        TEST_CHECK(out[index].prompt.mode == SystemPromptMode::Inherit,
                   "SP-3b (C): an untouched [저장] keeps the entry on Inherit");
        {
            AppConfig cfg;
            cfg.SetOpenAiProfiles(out);
            TEST_CHECK(cfg.ToJsonString().find("\"system_prompt\"") == std::string::npos,
                       "SP-3b (C): an Inherit entry emits NO prompt keys — the pre-SP-1 "
                       "entry shape round-trips byte-identically (absent-key migration)");
        }
        SystemPromptScopeState custom;
        custom.mode = SystemPromptMode::Custom;
        custom.text = "hi \"quoted\"";
        eb::ApplySystemPromptFormToProfile(out[index], custom);
        {
            AppConfig cfg;
            cfg.SetOpenAiProfiles(out);
            const std::string json = cfg.ToJsonString();
            TEST_CHECK(json.find("\"system_prompt\": \"hi \\\"quoted\\\"\"") != std::string::npos &&
                           json.find("\"system_prompt_override\": \"custom\"") !=
                               std::string::npos,
                       "SP-3b (C): a Custom entry emits the pair (payload JSON-escaped)");
        }
        eb::ApplySystemPromptFormToProfile(out[index], SystemPromptScopeState{});
        out[index].prompt.mode = SystemPromptMode::Builtin;
        {
            AppConfig cfg;
            cfg.SetOpenAiProfiles(out);
            const std::string json = cfg.ToJsonString();
            TEST_CHECK(json.find("\"system_prompt_override\": \"builtin\"") != std::string::npos &&
                           json.find("\"system_prompt\":") == std::string::npos,
                       "SP-3b (C): Builtin emits the override token alone");
        }
        // Delete: the pair rides the entry wholesale (erase drops both).
        std::vector<OpenAiProfile> doomed{MakeProfile("x", "https://x.example.com", "m")};
        doomed[0].prompt = custom;
        OpenAiConfig retired = doomed[0].cfg;
        TEST_CHECK(EraseOpenAiProfileMatchingKey(doomed, retired) == 1 && doomed.empty(),
                   "SP-3b (C): delete drops the entry WITH its prompt pair");
    }

    // ---- (E) source pins: precedence preserved ---------------------------
    {
        std::string osw_src;
        TEST_CHECK(ReadRepoSrc(L"src\\ui\\openai_settings_window.cpp", osw_src),
                   "SP-3b (E): openai_settings_window.cpp is readable");
        TEST_CHECK(osw_src.find("ApplySystemPromptFormToProfile(updated_library[saved_index], "
                                "st->prompt_form);") != std::string::npos,
                   "SP-3b (E): [저장] writes the staged form into the upserted entry");
        TEST_CHECK(osw_src.find("st->prompt_form = SystemPromptFormFromProfile(profile);") !=
                       std::string::npos,
                   "SP-3b (E): a profile pick reseeds the form from that entry");
        TEST_CHECK(osw_src.find("st->prompt_form = SystemPromptFormForActiveBlock(st->profiles, "
                                "*st->cfg);") != std::string::npos,
                   "SP-3b (E): WM_INITDIALOG seeds from the identity-matched entry");
        TEST_CHECK(osw_src.find("system_prompt_mode") == std::string::npos,
                   "SP-3b (E): the dialog never writes the request-shape fields — main.cpp's "
                   "bridge keeps the profile -> global -> common precedence");
    }

    // ---- (D)+(F) message-only hidden-window behavior + rendered evidence --
    I18n::SetLocale(UiLocale::Korean);
    {
        HWND message_parent = ::CreateWindowExW(
            0, L"Message", nullptr, 0, 0, 0, 0, 0, nullptr, nullptr,
            ::GetModuleHandleW(nullptr), nullptr);
        OpenAiConfig cfg;
        cfg.base_url = "https://api.openai.com";
        cfg.model = "gpt-4o-mini";
        OpenAiProfilesFold fold;
        OpenAiProfile legacy =
            MakeProfile("legacy profile", "https://api.openai.com", "gpt-4o-mini");
        OpenAiProfile named =
            MakeProfile("named profile", "https://api.example.com", "m2");
        named.prompt.mode = SystemPromptMode::Custom;
        named.prompt.text = "named {source}";
        named.prompt.touched = true;
        fold.profiles = {legacy, named};
        OpenAiDeclaredLanguagesFold decl;
        HWND dlg = eb::CreateOpenAiSettingsDialogForTest(message_parent, cfg, decl, fold, nullptr);
        TEST_CHECK(dlg != nullptr && !::IsWindowVisible(dlg),
                   "SP-3b (D): the dialog is created hidden (message-only)");
        if (dlg != nullptr) {
            HWND strip_btn = ::GetDlgItem(dlg, eb::kOpenAiPromptStripBtnId);
            HWND strip_mode = ::GetDlgItem(dlg, eb::kOpenAiPromptStripModeId);
            TEST_CHECK(strip_btn != nullptr && strip_mode != nullptr,
                       "SP-3b (D): the runtime strip (button + mode read-out) exists");
            {
                // The grown shell fits the strip BELOW the unchanged action
                // row without clipping (scale-independent: compared against
                // the template's [설정 삭제] button rect, not raw pixels).
                RECT btn_rc{};
                RECT action_rc{};
                RECT client_rc{};
                ::GetWindowRect(strip_btn, &btn_rc);
                ::GetWindowRect(::GetDlgItem(dlg, 108), &action_rc); // IDC_DELETE_BTN
                ::MapWindowPoints(nullptr, dlg, reinterpret_cast<POINT*>(&btn_rc), 2);
                ::MapWindowPoints(nullptr, dlg, reinterpret_cast<POINT*>(&action_rc), 2);
                ::GetClientRect(dlg, &client_rc);
                // 261226_0001 F8: the strip moved ABOVE the action row (the
                // unified window's section map owns the full height) and still
                // fits the shell without clipping.
                TEST_CHECK(btn_rc.bottom <= action_rc.top &&
                               btn_rc.bottom <= client_rc.bottom,
                           "SP-3b (D): the strip sits above the action row and fits "
                           "the shell (no clipping)");
            }
            // 261229_0003 B U5: the strip is a MODE CHIP — the bare "적용"
            // (SystemPromptModeInherit) label was retired here for the clear
            // "상속(기본)" string; the editor's own mode list keeps the old label.
            TEST_CHECK(Sp3bCtrlText(dlg, eb::kOpenAiPromptStripModeId) ==
                           I18n::Get(StringId::SystemPromptModeInheritClear),
                       "SP-3b (D)/261229_0003 B U5: init shows Inherit (default) for "
                       "the pre-SP-1 identity match");
            TEST_CHECK(Sp3bCtrlText(dlg, eb::kOpenAiPromptStripBtnId) ==
                           I18n::Get(StringId::SystemPromptEditorAction),
                       "SP-3b (D): the strip button carries the localized editor action");
            TEST_CHECK(Sp3bSavePng(dlg, TestCapturePath(L"docs/261203_0001_session_bugfix-v01012/"
                                        L"sp3b-settings-strip-ko.png")),
                       "SP-3b (F): the settings dialog + strip rendered offscreen");

            // Select: a pick refills the form from that entry's OWN pair.
            HWND combo = ::GetDlgItem(dlg, 115); // IDC_PROFILE_COMBO
            ::SendMessageW(combo, CB_SETCURSEL, 1, 0);
            ::SendMessageW(dlg, WM_COMMAND, MAKEWPARAM(115, CBN_SELCHANGE),
                           reinterpret_cast<LPARAM>(combo));
            TEST_CHECK(Sp3bCtrlText(dlg, eb::kOpenAiPromptStripModeId) ==
                           I18n::Get(StringId::SystemPromptModeCustom),
                       "SP-3b (D): a profile pick reseeds the read-out (Custom)");

            // The prompt button opens the editor (modeless-hidden in the test
            // instance; the idempotent create seam returns that same HWND).
            ::SendMessageW(dlg, WM_COMMAND,
                           MAKEWPARAM(eb::kOpenAiPromptStripBtnId, BN_CLICKED),
                           reinterpret_cast<LPARAM>(strip_btn));
            HWND editor = eb::CreateOpenAiProfilePromptEditorForTest(
                L"t", SystemPromptScopeState{}, nullptr, nullptr, dlg);
            TEST_CHECK(editor != nullptr && !::IsWindowVisible(editor),
                       "SP-3b (D): the editor opens hidden from the strip button");
            if (editor != nullptr) {
                // 261229 W3 (CEO decision: ONE editing window): the profile
                // editor is a single surface - no 2-tab strip, no Tab-1 panels.
                TEST_CHECK(::GetDlgItem(editor, eb::kIdSpTab) == nullptr &&
                               Sp5RetiredControlsAbsent(editor),
                           "SP-3b (D)/261229 W3: the editor is ONE editing surface (no tab strip)");
                TEST_CHECK(::SendMessageW(::GetDlgItem(editor, eb::kIdSpEdit), EM_GETLIMITTEXT,
                                          0, 0) == 4000,
                           "SP-3b (D): the native multiline edit enforces 4000 UTF-16 units");
                TEST_CHECK((::GetWindowLongW(::GetDlgItem(editor, eb::kIdSpEdit), GWL_STYLE) &
                            ES_MULTILINE) != 0,
                           "SP-3b (D): native multiline edit (v6 IME/UIA preserved)");
                TEST_CHECK(Sp3bCtrlText(editor, eb::kIdSpHint) ==
                                   I18n::Get(StringId::SystemPromptPlaceholderHint) &&
                               Sp3bCtrlText(editor, eb::kIdSpWarning) ==
                                   I18n::Get(StringId::SystemPromptPlaintextWarning),
                           "SP-3b (D): placeholder hint and plaintext warning present");
                TEST_CHECK(Sp5SelectedMode(editor) ==
                               static_cast<int>(SystemPromptMode::Custom),
                           "SP-3b (D): the editor opens on the seeded Custom mode");
                TEST_CHECK(Sp3bSavePng(editor, TestCapturePath(L"docs/261203_0001_session_bugfix-v01012/"
                                                L"sp3b-editor-ko.png")),
                           "SP-3b (F): the Korean editor rendered offscreen");
                // Apply: Custom text writes back into the staged form.
                ::SendMessageW(::GetDlgItem(editor, eb::kIdSpEdit), WM_SETTEXT, 0,
                               reinterpret_cast<LPARAM>(L"SP3b {source} / {target}"));
                ::SendMessageW(editor, WM_COMMAND,
                               MAKEWPARAM(eb::kIdSpOk, BN_CLICKED), 0);
                Sp3bPump();
                TEST_CHECK(!::IsWindow(editor),
                           "SP-3b (D): [확인] applies and closes the editor");
                TEST_CHECK(Sp3bCtrlText(dlg, eb::kOpenAiPromptStripModeId) ==
                               I18n::Get(StringId::SystemPromptModeCustom),
                           "SP-3b (D): the applied mode refreshes the strip read-out");
            }

            // [저장]: the staged form rides into the upserted entry.
            ::SendMessageW(dlg, WM_COMMAND,
                           MAKEWPARAM(116, BN_CLICKED), // IDC_PROFILE_SAVE_BTN
                           reinterpret_cast<LPARAM>(::GetDlgItem(dlg, 116)));
        }
        eb::CloseOpenAiSettingsDialogForTest();
        TEST_CHECK(fold.edited && fold.profiles.size() == 2,
                   "SP-3b (D): [저장] stages the library (wholesale hand-out)");
        TEST_CHECK(fold.profiles[1].prompt.mode == SystemPromptMode::Custom &&
                       fold.profiles[1].prompt.text == "SP3b {source} / {target}",
                   "SP-3b (D): the saved entry carries the edited pair");
        TEST_CHECK(fold.profiles[0].prompt.mode == SystemPromptMode::Inherit,
                   "SP-3b (D): the untouched entry keeps its Inherit pair");

        // Empty mode + cancel semantics + delete with the confirm seam.
        cfg = OpenAiConfig{};
        cfg.base_url = "https://api.example.com";
        cfg.model = "m2";
        OpenAiProfilesFold fold2;
        fold2.profiles = fold.profiles;
        HWND dlg2 = eb::CreateOpenAiSettingsDialogForTest(message_parent, cfg, decl, fold2, nullptr);
        if (dlg2 != nullptr) {
            HWND combo = ::GetDlgItem(dlg2, 115);
            ::SendMessageW(combo, CB_SETCURSEL, 1, 0);
            ::SendMessageW(dlg2, WM_COMMAND, MAKEWPARAM(115, CBN_SELCHANGE),
                           reinterpret_cast<LPARAM>(combo));
            HWND strip_btn = ::GetDlgItem(dlg2, eb::kOpenAiPromptStripBtnId);
            ::SendMessageW(dlg2, WM_COMMAND,
                           MAKEWPARAM(eb::kOpenAiPromptStripBtnId, BN_CLICKED),
                           reinterpret_cast<LPARAM>(strip_btn));
            HWND editor = eb::CreateOpenAiProfilePromptEditorForTest(
                L"t", SystemPromptScopeState{}, nullptr, nullptr, dlg2);
            TEST_CHECK(editor != nullptr, "SP-3b (D): the editor reopens for the second session");
            if (editor != nullptr) {
                // Explicit Empty beats the custom payload.
                Sp5SelectMode(editor, SystemPromptMode::Empty);
                TEST_CHECK(Sp5SelectedMode(editor) ==
                                   static_cast<int>(SystemPromptMode::Empty) &&
                               (::GetWindowLongW(::GetDlgItem(editor, eb::kIdSpEdit),
                                                 GWL_STYLE) & ES_READONLY) != 0,
                           "SP-3b (D): Empty in the mode combo selects and read-only-locks the edit");
                ::SendMessageW(editor, WM_COMMAND, MAKEWPARAM(eb::kIdSpOk, BN_CLICKED), 0);
                Sp3bPump();
                TEST_CHECK(Sp3bCtrlText(dlg2, eb::kOpenAiPromptStripModeId) ==
                               I18n::Get(StringId::SystemPromptModeEmpty),
                           "SP-3b (D): the Empty state shows on the strip");
                // Cancel discards: stage a draft, cancel, then save.
                ::SendMessageW(dlg2, WM_COMMAND,
                               MAKEWPARAM(eb::kOpenAiPromptStripBtnId, BN_CLICKED),
                               reinterpret_cast<LPARAM>(strip_btn));
                editor = eb::CreateOpenAiProfilePromptEditorForTest(
                    L"t", SystemPromptScopeState{}, nullptr, nullptr, dlg2);
                if (editor != nullptr) {
                    Sp5SelectMode(editor, SystemPromptMode::Custom);
                    ::SendMessageW(::GetDlgItem(editor, eb::kIdSpEdit), WM_SETTEXT, 0,
                                   reinterpret_cast<LPARAM>(L"discarded"));
                    ::SendMessageW(editor, WM_COMMAND, MAKEWPARAM(eb::kIdSpCancel, BN_CLICKED), 0);
                    TEST_CHECK(!::IsWindow(editor),
                               "SP-3b (D): [취소] closes without applying");
                }
                TEST_CHECK(Sp3bCtrlText(dlg2, eb::kOpenAiPromptStripModeId) ==
                               I18n::Get(StringId::SystemPromptModeEmpty),
                           "SP-3b (D): a cancelled edit leaves the staged mode untouched");
            }
            ::SendMessageW(dlg2, WM_COMMAND,
                           MAKEWPARAM(116, BN_CLICKED), // [저장]
                           reinterpret_cast<LPARAM>(::GetDlgItem(dlg2, 116)));
            // [프로필 삭제] through the confirm seam (auto-yes, no visible box).
            eb::SetOpenAiConfirmFnForTest(&Sp3bAutoYes);
            HWND combo2 = ::GetDlgItem(dlg2, 115);
            ::SendMessageW(combo2, CB_SETCURSEL, 0, 0);
            ::SendMessageW(dlg2, WM_COMMAND, MAKEWPARAM(115, CBN_SELCHANGE),
                           reinterpret_cast<LPARAM>(combo2));
            ::SendMessageW(dlg2, WM_COMMAND,
                           MAKEWPARAM(117, BN_CLICKED), // IDC_PROFILE_DEL_BTN
                           reinterpret_cast<LPARAM>(::GetDlgItem(dlg2, 117)));
            eb::SetOpenAiConfirmFnForTest(nullptr);
        }
        eb::CloseOpenAiSettingsDialogForTest();
        TEST_CHECK(fold2.edited && fold2.profiles.size() == 1 &&
                       fold2.profiles[0].name == "named profile",
                   "SP-3b (D): [프로필 삭제] drops the selected entry wholesale");
        TEST_CHECK(fold2.profiles[0].prompt.mode == SystemPromptMode::Empty,
                   "SP-3b (D): the surviving entry carries the applied Empty pair");

        // ---- the over-cap refusal + truncation notice (standalone editor) --
        SystemPromptScopeState huge;
        huge.mode = SystemPromptMode::Custom;
        huge.text.assign(4200, 'a'); // > 4000 UTF-16 units
        bool applied = false;
        SystemPromptScopeState out_state;
        HWND editor = eb::CreateOpenAiProfilePromptEditorForTest(
            L"over-cap", huge, &out_state, &applied, message_parent);
        TEST_CHECK(editor != nullptr && !applied,
                   "SP-3b (D): an over-cap seed opens without applying");
        if (editor != nullptr) {
            TEST_CHECK(Sp3bCtrlText(editor, eb::kIdSpStatus) ==
                           I18n::Get(StringId::SystemPromptLoadTruncated),
                       "SP-3b (D): an over-cap seed shows the truncation notice");
            ::SendMessageW(editor, WM_COMMAND, MAKEWPARAM(eb::kIdSpOk, BN_CLICKED), 0);
            TEST_CHECK(::IsWindow(editor) && !applied,
                       "SP-3b (D): the apply gate REFUSES over-cap text (never truncated)");
            TEST_CHECK(Sp3bCtrlText(editor, eb::kIdSpStatus) ==
                           I18n::Get(StringId::SystemPromptTooLong),
                       "SP-3b (D): the refusal names the 4000-character bound");
            ::SendMessageW(editor, WM_COMMAND, MAKEWPARAM(eb::kIdSpCancel, BN_CLICKED), 0);
        }
        eb::CloseOpenAiProfilePromptEditorForTest();
        TEST_CHECK(!applied && out_state.mode == SystemPromptMode::Inherit,
                   "SP-3b (D): a refused/over-cap session writes nothing back");

        // ---- (F) English editor render ------------------------------------
        I18n::SetLocale(UiLocale::English);
        SystemPromptScopeState en_seed;
        en_seed.mode = SystemPromptMode::Custom;
        en_seed.text = "Translate {source} to {target}.";
        bool en_applied = false;
        HWND en_editor = eb::CreateOpenAiProfilePromptEditorForTest(
            L"Custom instructions — named profile", en_seed, &out_state, &en_applied,
            message_parent);
        TEST_CHECK(en_editor != nullptr &&
                       Sp3bSavePng(en_editor, TestCapturePath(L"docs/261203_0001_session_bugfix-v01012/"
                                              L"sp3b-editor-en.png")),
                   "SP-3b (F): the English editor rendered offscreen");
        eb::CloseOpenAiProfilePromptEditorForTest();

        // ---- 261207_0001 SR-DS-L2: conditional Google disclosure ----------
        {
            AppConfig srdsl2_cfg;
            srdsl2_cfg.engine_type = "google";
            eb::OpenAiProfilePromptContext srdsl2_ctx;
            srdsl2_ctx.config = &srdsl2_cfg;
            srdsl2_ctx.save_config = [](AppConfig&) { return true; };
            SystemPromptScopeState srdsl2_seed;
            srdsl2_seed.mode = SystemPromptMode::Custom;
            srdsl2_seed.text = "Translate {source} to {target}.";
            SystemPromptScopeState srdsl2_out;
            bool srdsl2_applied = false;
            HWND srdsl2_editor = eb::CreateOpenAiProfilePromptEditorForTest(
                L"srdsl2-google", srdsl2_seed, &srdsl2_out, &srdsl2_applied,
                nullptr, srdsl2_ctx);
            TEST_CHECK(srdsl2_editor != nullptr,
                       "261207 SR-DS-L2: the google-engine profile editor is created");
            if (srdsl2_editor != nullptr) {
                TEST_CHECK(Sp3bCtrlText(srdsl2_editor, eb::kIdSpWarning) ==
                                   I18n::Get(StringId::SystemPromptPlaintextWarning) +
                                       L"\r\n" +
                                       I18n::Get(StringId::SystemPromptGoogleNotApplicable) &&
                                   Sp3bCtrlText(srdsl2_editor, eb::kIdSpWarning)
                                           .find(I18n::Get(
                                               StringId::SystemPromptPlaintextWarning)) == 0,
                           "261207 SR-DS-L2: the profile warning adds the explicit Google "
                           "exclusion when the Google engine is active, with the no-secrets "
                           "warning verbatim at the front");
            }
            eb::CloseOpenAiProfilePromptEditorForTest();
            srdsl2_cfg.engine_type = "openai";
            HWND srdsl2_openai = eb::CreateOpenAiProfilePromptEditorForTest(
                L"srdsl2-openai", srdsl2_seed, &srdsl2_out, &srdsl2_applied,
                nullptr, srdsl2_ctx);
            TEST_CHECK(srdsl2_openai != nullptr,
                       "261207 SR-DS-L2: the non-google profile editor is created");
            if (srdsl2_openai != nullptr) {
                TEST_CHECK(Sp3bCtrlText(srdsl2_openai, eb::kIdSpWarning) ==
                               I18n::Get(StringId::SystemPromptPlaintextWarning),
                           "261207 SR-DS-L2: without the Google engine the profile warning "
                           "stays byte-identical to SystemPromptPlaintextWarning");
            }
            eb::CloseOpenAiProfilePromptEditorForTest();
        }

        if (message_parent != nullptr) {
            ::DestroyWindow(message_parent);
        }
    }

    // ---- (G) SP round3 F3-01/02/03: a loaded Invalid PROFILE prompt --------
    //
    // The hub block (system_prompt_ui_tests.inc "SP round2 R2") covers the
    // Advanced-tab twin; this is the per-profile strip + editor — the surface
    // where a hand-edited openai_profiles pair is actually edited. The prior
    // re-review condition named "hub AND profile strip"; the strip half lives
    // here. Mirrored checks: seed -> strip names the state; editor -> no
    // radio + disabled edit + named notice; OK preserves Invalid (never the
    // Inherit fold) and never lifts the save refusal; [저장] never upserts
    // Inherit; the malformed source bytes survive byte-for-byte; a radio
    // click is the explicit repair. Hidden windows only (message-only).
    I18n::SetLocale(UiLocale::Korean);
    {
        // A hand-edited profile pair: a PRESENT empty override token is
        // Invalid (MakeSystemPromptScopeState), never absent-token Inherit.
        const std::string invalid_json =
            "{\"openai_profiles\":[{\"name\":\"broken profile\","
            "\"base_url\":\"https://api.example.com\",\"model\":\"m1\","
            "\"system_prompt\":\"broken\",\"system_prompt_override\":\"\"}]}";
        std::error_code file_ec;
        const auto invalid_path = std::filesystem::temp_directory_path(file_ec) /
            ("emebala_sp_r3_profile_invalid_" + std::to_string(::GetCurrentProcessId()) +
             ".json");
        TEST_CHECK(!file_ec,
                   "SP round3 F3 (G): temporary Invalid profile fixture path is available");
        {
            std::ofstream out(invalid_path, std::ios::binary | std::ios::trunc);
            out << invalid_json;
        }
        AppConfig disk_invalid;
        TEST_CHECK(disk_invalid.LoadFromFile(invalid_path) &&
                       disk_invalid.openai_profiles.size() == 1 &&
                       disk_invalid.openai_profiles[0].prompt.mode == SystemPromptMode::Invalid,
                   "SP round3 F3 (G): the real loader reads the malformed profile pair as Invalid");
        TEST_CHECK(disk_invalid.HasInvalidSystemPrompts(),
                   "SP round3 F3 (G): the malformed profile pair blocks saves");

        // The form seed preserves the refusal state without the raw payload.
        const SystemPromptScopeState seed =
            eb::SystemPromptFormFromProfile(disk_invalid.openai_profiles[0]);
        TEST_CHECK(seed.mode == SystemPromptMode::Invalid && seed.text.empty(),
                   "SP round3 F3 (G): the profile form seed preserves Invalid without the payload");

        HWND message_parent = ::CreateWindowExW(
            0, L"Message", nullptr, 0, 0, 0, 0, 0, nullptr, nullptr,
            ::GetModuleHandleW(nullptr), nullptr);

        // (G1) the strip NAMES the state (F3-02) — never "Inherit".
        OpenAiConfig cfg;
        cfg.base_url = "https://api.example.com";
        cfg.model = "m1";
        OpenAiProfilesFold fold;
        fold.profiles = disk_invalid.openai_profiles;
        OpenAiDeclaredLanguagesFold decl;
        HWND dlg = eb::CreateOpenAiSettingsDialogForTest(message_parent, cfg, decl, fold, nullptr);
        TEST_CHECK(dlg != nullptr && !::IsWindowVisible(dlg),
                   "SP round3 F3 (G1): the settings dialog is created hidden (message-only)");
        if (dlg != nullptr) {
            TEST_CHECK(Sp3bCtrlText(dlg, eb::kOpenAiPromptStripModeId) ==
                               I18n::Get(StringId::SystemPromptInvalidShort) &&
                           Sp3bCtrlText(dlg, eb::kOpenAiPromptStripModeId) !=
                               I18n::Get(StringId::SystemPromptModeInheritClear),
                       "SP round3 F3 (G1): the strip names an Invalid seed instead of Inherit");
            HWND combo = ::GetDlgItem(dlg, 115); // IDC_PROFILE_COMBO
            ::SendMessageW(combo, CB_SETCURSEL, 0, 0);
            ::SendMessageW(dlg, WM_COMMAND, MAKEWPARAM(115, CBN_SELCHANGE),
                           reinterpret_cast<LPARAM>(combo));
            TEST_CHECK(Sp3bCtrlText(dlg, eb::kOpenAiPromptStripModeId) ==
                           I18n::Get(StringId::SystemPromptInvalidShort),
                       "SP round3 F3 (G1): a profile pick keeps the named Invalid read-out");
            TEST_CHECK(Sp3bSavePng(dlg, TestCapturePath(L"docs/261203_0001_session_bugfix-v01012/"
                                        L"sp-r3-profile-invalid-strip-ko.png")),
                       "SP round3 F3 (G1): the Invalid strip rendered offscreen");
        }

        // (G2) the editor: unselected mode combo (-1), disabled edit, named notice, OK refuses.
        bool applied = false;
        SystemPromptScopeState out_state = seed; // pre-filled so a fold cannot hide
        HWND editor = eb::CreateOpenAiProfilePromptEditorForTest(
            L"t", seed, &out_state, &applied, message_parent);
        TEST_CHECK(editor != nullptr && !::IsWindowVisible(editor),
                   "SP round3 F3 (G2): the Invalid editor is created hidden (message-only)");
        if (editor != nullptr) {
            TEST_CHECK(Sp5SelectedMode(editor) == -1 &&
                           (::GetWindowLongW(::GetDlgItem(editor, eb::kIdSpEdit),
                                             GWL_STYLE) & ES_READONLY) != 0,
                       "SP round3 F3 (G2): Invalid sets mode combo selection -1 and read-only-locks the edit");
            TEST_CHECK(Sp3bCtrlText(editor, eb::kIdSpStatus) ==
                           I18n::Get(StringId::SystemPromptInvalidHint),
                       "SP round3 F3 (G2): the editor names the save/repair condition");
            TEST_CHECK(Sp3bSavePng(editor, TestCapturePath(L"docs/261203_0001_session_bugfix-v01012/"
                                            L"sp-r3-profile-invalid-editor-ko.png")),
                       "SP round3 F3 (G2): the Invalid editor rendered offscreen");
            ::SendMessageW(editor, WM_COMMAND, MAKEWPARAM(eb::kIdSpOk, BN_CLICKED), 0);
            TEST_CHECK(::IsWindow(editor) && !applied,
                       "SP round3 F3 (G2): OK REFUSES while Invalid (the dialog stays open)");
            TEST_CHECK(out_state.mode == SystemPromptMode::Invalid,
                       "SP round3 F3 (G2): the refused OK preserves Invalid, never Inherit");
            TEST_CHECK(Sp3bCtrlText(editor, eb::kIdSpStatus) ==
                               I18n::Get(StringId::SystemPromptInvalidHint) &&
                           Sp3bCtrlText(editor, eb::kIdSpStatus) !=
                               I18n::Get(StringId::SystemPromptSaved),
                       "SP round3 F3 (G2): the refusal stays named, never the saved caption");
        }

        // (G3) [저장] upsert keeps the refusal state (never a laundered Inherit).
        if (dlg != nullptr) {
            ::SendMessageW(dlg, WM_COMMAND, MAKEWPARAM(116, BN_CLICKED), // IDC_PROFILE_SAVE_BTN
                           reinterpret_cast<LPARAM>(::GetDlgItem(dlg, 116)));
        }
        eb::CloseOpenAiSettingsDialogForTest();
        TEST_CHECK(fold.edited && fold.profiles.size() == 1 &&
                           fold.profiles[0].prompt.mode == SystemPromptMode::Invalid,
                   "SP round3 F3 (G3): [저장] upserts Invalid, never a laundered Inherit");

        // (G4) the real save stays refused and the malformed source bytes are
        // preserved byte-for-byte (SP1-06's promise, through the profile twin).
        TEST_CHECK(!disk_invalid.SaveToFile(invalid_path),
                   "SP round3 F3 (G4): SaveToFile still refuses the malformed profile");
        {
            std::ifstream in(invalid_path, std::ios::binary);
            const std::string preserved((std::istreambuf_iterator<char>(in)),
                                        std::istreambuf_iterator<char>());
            in.close();
            TEST_CHECK(preserved == invalid_json,
                       "SP round3 F3 (G4): the refused save preserves every source byte");
        }

        // (G5) explicit repair: a mode combo selection is the user's visible choice.
        if (editor != nullptr) {
            Sp5SelectMode(editor, SystemPromptMode::Inherit);
            TEST_CHECK(Sp5SelectedMode(editor) ==
                           static_cast<int>(SystemPromptMode::Inherit),
                       "SP round3 F3 (G5): selecting Inherit in the mode combo is the visible repair");
            ::SendMessageW(editor, WM_COMMAND, MAKEWPARAM(eb::kIdSpOk, BN_CLICKED), 0);
            Sp3bPump();
            TEST_CHECK(!::IsWindow(editor) && applied &&
                           out_state.mode == SystemPromptMode::Inherit,
                       "SP round3 F3 (G5): the repaired apply commits exactly once");
        }
        eb::CloseOpenAiProfilePromptEditorForTest();
        if (applied) {
            OpenAiProfile repaired = disk_invalid.openai_profiles[0];
            eb::ApplySystemPromptFormToProfile(repaired, out_state);
            TEST_CHECK(repaired.prompt.mode == SystemPromptMode::Inherit,
                       "SP round3 F3 (G5): the repaired form rides into the entry");
            disk_invalid.SetOpenAiProfiles({repaired});
            TEST_CHECK(!disk_invalid.HasInvalidSystemPrompts() &&
                           disk_invalid.SaveToFile(invalid_path),
                       "SP round3 F3 (G5): an explicit repair saves once");
            AppConfig reloaded;
            TEST_CHECK(reloaded.LoadFromFile(invalid_path) &&
                           !reloaded.HasInvalidSystemPrompts() &&
                           reloaded.openai_profiles.size() == 1 &&
                           reloaded.openai_profiles[0].prompt.mode == SystemPromptMode::Inherit,
                       "SP round3 F3 (G5): the repaired file reloads clean");
        }
        ::DeleteFileW(invalid_path.c_str());
        if (message_parent != nullptr) {
            ::DestroyWindow(message_parent);
        }
    }
    I18n::SetLocale(UiLocale::English);

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] SP-3b per-profile system prompt staged form passed."
                  << std::endl;
    } else {
        std::cout << "[FAIL] SP-3b per-profile system prompt: "
                  << (g_failed_count - failures_before) << " check(s) failed." << std::endl;
    }
}

static std::wstring Sp5Token(StringId id, std::wstring_view token, std::wstring_view value) {
    std::wstring text = I18n::Get(id);
    const std::size_t pos = text.find(token);
    if (pos != std::wstring::npos) text.replace(pos, token.size(), value);
    return text;
}

static void Sp5Command(HWND dlg, WORD id) {
    ::SendMessageW(dlg, WM_COMMAND, MAKEWPARAM(id, BN_CLICKED),
                   reinterpret_cast<LPARAM>(::GetDlgItem(dlg, id)));
}

static void Sp5EditText(HWND dlg, const wchar_t* text) {
    namespace eb = emebalachat;
    HWND edit = ::GetDlgItem(dlg, eb::kIdSpEdit);
    ::SendMessageW(edit, WM_SETTEXT, 0, reinterpret_cast<LPARAM>(text));
    ::SendMessageW(dlg, WM_COMMAND, MAKEWPARAM(eb::kIdSpEdit, EN_CHANGE),
                   reinterpret_cast<LPARAM>(edit));
}

static void Sp5AssertChildrenFit(HWND dlg) {
    namespace eb = emebalachat;
    static constexpr WORD kLiveIds[] = {
        eb::kIdSpSummary, eb::kIdSpDraftMarker,
        eb::kIdSpModeLabel, eb::kIdSpModeCombo, eb::kIdSpModeHint,
        eb::kIdSpPresetLabel, eb::kIdSpPresetCombo, eb::kIdSpLoadDefault,
        eb::kIdSpPresetLoad, eb::kIdSpPresetSave, eb::kIdSpPresetClear,
        eb::kIdSpTextLabel, eb::kIdSpCounter, eb::kIdSpHint, eb::kIdSpEdit, eb::kIdSpWarning,
        eb::kIdSpStatus, eb::kIdSpOk, eb::kIdSpCancel,
    };
    int expected_visible = 0;
    int visibility_mismatches = 0;
    for (const WORD id : kLiveIds) {
        HWND ctrl = ::GetDlgItem(dlg, id);
        const bool visible = ctrl != nullptr &&
            (::GetWindowLongW(ctrl, GWL_STYLE) & WS_VISIBLE) != 0;
        const bool want_visible = eb::SpEditorChildVisible(id);
        if (want_visible) ++expected_visible;
        if (ctrl == nullptr || visible != want_visible) ++visibility_mismatches;
    }
    TEST_CHECK(eb::SpEditorChildVisible(eb::kIdSpLoadDefault) &&
                   !eb::SpEditorChildVisible(eb::kIdSpTab) &&
                   !eb::SpEditorChildVisible(eb::kIdSpEffectivePanel) &&
                   !eb::SpEditorChildVisible(eb::kIdSpPresetInspect) &&
                   !eb::SpEditorChildVisible(eb::kIdSpPresetActionHint),
               "SP S5/261229 W3: single-surface visibility table - [Load default] live, "
               "retired tab strip / Tab-1 / paragraph ids hidden");
    TEST_CHECK(visibility_mismatches == 0,
               "SP S5: every live single-surface control is visible (SpEditorChildVisible)");
    TEST_CHECK(Sp5RetiredControlsAbsent(dlg) &&
                   ::GetDlgItem(dlg, eb::kIdSpTab) == nullptr,
               "SP S5/261229 W3: retired tab strip and Tab-1 status panels are never created");

    struct ChildFitState {
        HWND dlg;
        int visible;
        int clipped;
    } state{dlg, 0, 0};
    ::EnumChildWindows(dlg, [](HWND child, LPARAM param) -> BOOL {
        auto* s = reinterpret_cast<ChildFitState*>(param);
        if (::GetParent(child) != s->dlg) return TRUE;
        if ((::GetWindowLongW(child, GWL_STYLE) & WS_VISIBLE) == 0) return TRUE;
        ++s->visible;
        RECT rc{}, parent{};
        ::GetWindowRect(child, &rc);
        ::MapWindowPoints(HWND_DESKTOP, s->dlg, reinterpret_cast<POINT*>(&rc), 2);
        ::GetClientRect(s->dlg, &parent);
        if (rc.left < parent.left || rc.top < parent.top ||
            rc.right > parent.right || rc.bottom > parent.bottom) ++s->clipped;
        return TRUE;
    }, reinterpret_cast<LPARAM>(&state));
    TEST_CHECK(state.visible == expected_visible,
               "SP S5: visible child count matches SpEditorChildVisible on the single surface");
    TEST_CHECK(state.clipped == 0, "SP S5: every visible child fits the editor client area");
}

static void TestOpenAiProfilePromptSp5() {
    std::cout << "[TEST] 261205_0002 S5: profile prompt editor parity..." << std::endl;
    const int failures_before = g_failed_count;
    namespace eb = emebalachat;
    // FIX-073 (C4127): volatile witness keeps the DLU budget pin runtime-
    // evaluated inside TEST_CHECK's `if`.
    const volatile auto sp_editor_width = eb::kSpEditorWidthDlu;
    TEST_CHECK(sp_editor_width == 432 && eb::kSpEditorHeightDlu == 340 &&
                   eb::kSpEditorHeightDlu <= 385 && eb::kIdSpEditorItemCount == 19,
               "SP S5/261229 W3: single-surface profile editor DLU budget (432x340, was 432x375) "
               "and item count (19, was 27)");
    I18n::SetLocale(UiLocale::Korean);
    HWND message_parent = ::CreateWindowExW(0, L"Message", nullptr, 0, 0, 0, 0, 0,
                                            nullptr, nullptr, ::GetModuleHandleW(nullptr), nullptr);
    const std::filesystem::path config_path = std::filesystem::temp_directory_path() /
        ("emebala_sp5_profile_" + std::to_string(::GetCurrentProcessId()) + ".json");
    AppConfig config;
    config.type_source_language = "KO";
    config.type_target_language = "EN";
    config.openai_prompt.mode = SystemPromptMode::Custom;
    config.openai_prompt.text = "OpenAI global {target}";
    config.openai_prompt.touched = true;
    config.common_system_prompt.mode = SystemPromptMode::Custom;
    config.common_system_prompt.text = "Common {target}";
    config.common_system_prompt.touched = true;
    TEST_CHECK(config.SaveToFile(config_path), "SP S5: isolated config fixture saves");
    int save_calls = 0;
    bool fail_save = false;
    bool confirm_result = true;
    eb::OpenAiProfilePromptContext context;
    context.config = &config;
    context.profile_name = "S5 Profile";
    context.save_config = [&](AppConfig& cfg) {
        ++save_calls;
        if (fail_save) return false;
        return cfg.SaveToFile(config_path);
    };
    context.confirm_overwrite = [&](int) { return confirm_result; };
    // 261205_0002 fix round 1 (R1-01): persistence is explicit-writer-only —
    // the use_persisted_bank flag is gone, save_config above is the writer.

    SystemPromptScopeState profile_seed;
    profile_seed.mode = SystemPromptMode::Custom;
    profile_seed.text = "Profile {target}";
    profile_seed.touched = true;
    SystemPromptScopeState out;
    bool applied = false;
    HWND dlg = eb::CreateOpenAiProfilePromptEditorForTest(
        L"S5", profile_seed, &out, &applied, message_parent, context);
    TEST_CHECK(dlg != nullptr && !::IsWindowVisible(dlg), "SP S5: editor opens hidden");
    if (dlg != nullptr) {
        // 261229 W3 (CEO decision): ONE editing window - the 2-tab strip
        // (Edit / "Active status & defaults") is gone and so is every Tab-1
        // status panel and paragraph row.
        TEST_CHECK(Sp5RetiredControlsAbsent(dlg) &&
                       ::GetDlgItem(dlg, eb::kIdSpTab) == nullptr,
                   "SP S5/261229 W3: the editor creates no tab strip (one editing surface)");
        TEST_CHECK(Sp3bCtrlText(dlg, eb::kIdSpLoadDefault) ==
                       I18n::Get(StringId::SystemPromptLoadDefault) &&
                       ::IsWindowEnabled(::GetDlgItem(dlg, eb::kIdSpLoadDefault)),
                   "SP S5/261229 W3: [Load default] button carries the pinned caption and is live");
        RECT r160{0, 0, 0, 160}, r340{0, 0, 432, 340}, edit_rc{}, client_rc{};
        ::MapDialogRect(dlg, &r160);
        ::MapDialogRect(dlg, &r340);
        ::GetWindowRect(::GetDlgItem(dlg, eb::kIdSpEdit), &edit_rc);
        ::GetClientRect(dlg, &client_rc);
        TEST_CHECK(client_rc.bottom <= r340.bottom &&
                       (edit_rc.bottom - edit_rc.top) >= r160.bottom,
                   "SP S5/261229 W3: dialog client height <= the 340 DLU single-surface "
                   "budget and the enlarged edit box height >= 160 DLU (was 132)");

        Sp5AssertChildrenFit(dlg);
        const std::wstring profile_winner = Sp5Token(
            StringId::SystemPromptWinnerProfile, L"{n}", L"S5 Profile");
        TEST_CHECK(Sp3bCtrlText(dlg, eb::kIdSpSummary).find(profile_winner) != std::wstring::npos &&
                       Sp3bCtrlText(dlg, eb::kIdSpSummary).find(
                           I18n::Get(StringId::SystemPromptModeCustom)) != std::wstring::npos &&
                       Sp3bCtrlText(dlg, eb::kIdSpSummary).find(L"KO \u2192 EN") !=
                           std::wstring::npos,
                   "SP S5: summary line shows saved winner, mode, and language pair");
        TEST_CHECK(Sp3bCtrlText(dlg, eb::kIdSpDraftMarker).empty(),
                   "SP S5: first open is clean and has no unsaved marker");
        TEST_CHECK(Sp5SelectedMode(dlg) == static_cast<int>(SystemPromptMode::Custom) &&
                       Sp3bCtrlText(dlg, eb::kIdSpModeHint) ==
                           I18n::Get(StringId::SystemPromptModeHintCustom),
                   "SP S5: mode combo opens on Custom with matching mode hint");
        // 261229 W3: the preset action hint / provenance paragraphs are
        // retired; the single surface carries one mode-hint line + the warning.
        TEST_CHECK(::GetDlgItem(dlg, eb::kIdSpPresetActionHint) == nullptr &&
                       ::GetDlgItem(dlg, eb::kIdSpPresetProvenance) == nullptr &&
                       Sp5PresetSlotText(dlg, 0).find(
                           I18n::Get(StringId::SystemPromptPresetEmpty)) != std::wstring::npos &&
                       !::IsWindowEnabled(::GetDlgItem(dlg, eb::kIdSpPresetLoad)) &&
                       ::IsWindowEnabled(::GetDlgItem(dlg, eb::kIdSpPresetSave)) &&
                       ::IsWindowEnabled(::GetDlgItem(dlg, eb::kIdSpPresetClear)),
                   "SP S5: empty preset slot disables Load while keeping Save/Clear enabled "
                   "(no preset hint/provenance paragraphs on the single surface)");
        TEST_CHECK(Sp3bSavePng(dlg, TestCapturePath(L"docs/261205_0002_session_v01012-completion/sp5-profile-ko.png")),
                   "SP S5: Korean profile editor rendered offscreen");

        Sp5EditText(dlg, L"scope draft");
        TEST_CHECK(Sp3bCtrlText(dlg, eb::kIdSpDraftMarker) ==
                       I18n::Get(StringId::SystemPromptUnsavedDraft),
                   "SP S5: editing marks unsaved draft");

        // 261229 W3 (CEO decision): the dialog is ONE editing window. The
        // 2-tab strip and the Tab-1 status panels are not part of the
        // template; the surface carries exactly the Keep set (summary row,
        // mode selector, text label + counter, placeholder hint, one mode-hint
        // line, edit, warning line, preset selector row, status row, OK/Cancel).
        TEST_CHECK(!applied && Sp5RetiredControlsAbsent(dlg) &&
                       ::GetDlgItem(dlg, eb::kIdSpTab) == nullptr,
                   "SP S5/261229 W3: single editing surface - no tab strip, no Tab-1 status panels");
        Sp5AssertChildrenFit(dlg);
        const std::wstring summary_now = Sp3bCtrlText(dlg, eb::kIdSpSummary);
        TEST_CHECK(summary_now.find(profile_winner) != std::wstring::npos &&
                       summary_now.find(L"scope draft") == std::wstring::npos &&
                       summary_now.find(L"\r\n") == std::wstring::npos &&
                       Sp3bCtrlText(dlg, eb::kIdSpModeHint) ==
                           I18n::Get(StringId::SystemPromptModeHintCustom) &&
                       Sp3bCtrlText(dlg, eb::kIdSpWarning) ==
                           I18n::Get(StringId::SystemPromptPlaintextWarning),
                   "SP S5/261229 W3: the one summary line keeps the saved winner only "
                   "(never the unsaved draft) and the concise mode hint + warning stay single-purpose");
        TEST_CHECK(Sp3bCtrlText(dlg, eb::kIdSpEdit) == L"scope draft" &&
                       Sp3bCtrlText(dlg, eb::kIdSpDraftMarker) ==
                           I18n::Get(StringId::SystemPromptUnsavedDraft) &&
                       !applied,
                   "SP S5: the unsaved draft stays in the edit without an apply");
        Sp5AssertChildrenFit(dlg);

        SystemPromptPresetEntry preset;
        preset.name = "Shared One";
        preset.text = "Bank {target}";
        preset.occupied = true;
        TEST_CHECK(config.SetSystemPromptPreset(0, preset), "SP S5: preset slot 1 is seeded");
        TEST_CHECK(context.save_config(config), "SP S5: shared bank fixture is persisted once");
        save_calls = 0;
        // 261229 W3: the Tab-1 preset inspection panel is retired; a seeded
        // bank slot only shows through the preset selector (no save, draft kept).
        TEST_CHECK(save_calls == 0 && Sp5RetiredControlsAbsent(dlg) &&
                       Sp3bCtrlText(dlg, eb::kIdSpDraftMarker) ==
                           I18n::Get(StringId::SystemPromptUnsavedDraft),
                   "SP S5: bank inspection performs no save and keeps the scope draft");
        Sp5SelectPresetSlot(dlg, 0);
        TEST_CHECK(::IsWindowEnabled(::GetDlgItem(dlg, eb::kIdSpPresetLoad)),
                   "SP S5: selecting occupied valid slot enables Load");
        Sp5Command(dlg, eb::kIdSpPresetLoad);
        TEST_CHECK(Sp3bCtrlText(dlg, eb::kIdSpEdit) == L"Bank {target}" &&
                       Sp5SelectedMode(dlg) == static_cast<int>(SystemPromptMode::Custom) &&
                       Sp5PresetSlotText(dlg, 0).find(L"Shared One") != std::wstring::npos &&
                       save_calls == 0 &&
                       config.system_prompt_presets[0].text == "Bank {target}",
                   "SP S5: Load copies text into a Custom draft without saving");
        // 261229 W3: [Load default] fills THIS scope's built-in default prompt
        // text (the OpenAI built-in the removed Tab-1 built-in panel used to
        // show) and stages it as a Custom draft: what you see is what is sent.
        {
            const std::wstring builtin_default = ToUtf16(BuildOpenAiSystemPrompt("KO", "EN"));
            Sp5Command(dlg, eb::kIdSpLoadDefault);
            TEST_CHECK(Sp3bCtrlText(dlg, eb::kIdSpEdit) == builtin_default &&
                           Sp5SelectedMode(dlg) ==
                               static_cast<int>(SystemPromptMode::Custom) &&
                           Sp3bCtrlText(dlg, eb::kIdSpCounter) ==
                               Sp5Token(StringId::SystemPromptCounter, L"{n}",
                                        std::to_wstring(builtin_default.size())) &&
                           Sp3bCtrlText(dlg, eb::kIdSpDraftMarker) ==
                               I18n::Get(StringId::SystemPromptUnsavedDraft) &&
                           save_calls == 0 &&
                           config.system_prompt_presets[0].text == "Bank {target}",
                       "SP S5/261229 W3: [Load default] fills the scope's built-in default as a "
                       "Custom draft without saving or touching the preset bank");
        }
        Sp5EditText(dlg, L"Bank edited");
        const int before_declined_save = save_calls;
        confirm_result = false;
        Sp5Command(dlg, eb::kIdSpPresetSave);
        TEST_CHECK(save_calls == before_declined_save &&
                       config.system_prompt_presets[0].text == "Bank {target}",
                   "SP S5: declined overwrite leaves the slot and disk untouched");
        confirm_result = true;
        Sp5Command(dlg, eb::kIdSpOk);
        TEST_CHECK(applied && out.mode == SystemPromptMode::Custom && out.text == "Bank edited",
                   "SP S5: Apply alone commits the loaded and edited scope draft");
        AppConfig reloaded;
        TEST_CHECK(reloaded.LoadFromFile(config_path) && reloaded.openai_profiles.empty() &&
                   reloaded.openai_prompt.text == "OpenAI global {target}" &&
                   reloaded.common_system_prompt.text == "Common {target}",
                   "SP S5: scope Apply does not silently persist a profile or bank edit");
    }
    eb::CloseOpenAiProfilePromptEditorForTest();

    eb::OpenAiProfilePromptContext isolated_context;
    isolated_context.profile_name = "Isolated Profile";
    SystemPromptScopeState isolated_seed;
    isolated_seed.mode = SystemPromptMode::Custom;
    isolated_seed.text = "isolated draft";
    isolated_seed.touched = true;
    bool isolated_applied = false;
    SystemPromptScopeState isolated_out;
    HWND isolated = eb::CreateOpenAiProfilePromptEditorForTest(
        L"S5 isolated", isolated_seed, &isolated_out, &isolated_applied,
        message_parent, isolated_context);
    TEST_CHECK(isolated != nullptr && config.system_prompt_presets[0].text == "Bank {target}",
               "SP S5: contextless isolation never aliases another config's bank");
    if (isolated != nullptr) {
        Sp5SelectPresetSlot(isolated, 0);
        TEST_CHECK(Sp5PresetSlotText(isolated, 0).find(
                           I18n::Get(StringId::SystemPromptPresetEmpty)) != std::wstring::npos &&
                       !::IsWindowEnabled(::GetDlgItem(isolated, eb::kIdSpPresetLoad)),
                   "SP S5: isolated bank starts empty without touching the shared file");
        Sp5Command(isolated, eb::kIdSpPresetSave);
        TEST_CHECK(Sp3bCtrlText(isolated, eb::kIdSpStatus) ==
                       Sp5Token(StringId::SystemPromptPresetSaveFailed, L"{n}", L"1"),
                   "SP S5: isolated bank cannot claim a persisted save");
        Sp5Command(isolated, eb::kIdSpCancel);
    }
    eb::CloseOpenAiProfilePromptEditorForTest();
    AppConfig unchanged_bank;
    TEST_CHECK(unchanged_bank.LoadFromFile(config_path) &&
               unchanged_bank.system_prompt_presets[0].text == "Bank {target}",
               "SP S5: isolated preset attempts leave the real config file unchanged");

    SystemPromptScopeState inherit_seed;
    applied = false;
    dlg = eb::CreateOpenAiProfilePromptEditorForTest(
        L"S5", inherit_seed, &out, &applied, message_parent, context);
    if (dlg != nullptr) {
        // 261229 W3: the Tab-1 effective panel is retired; the surviving
        // saved-state read-out is the summary line (its winner label names the
        // scope that actually wins).
        const std::wstring inherit_summary = Sp3bCtrlText(dlg, eb::kIdSpSummary);
        TEST_CHECK(inherit_summary.find(I18n::Get(StringId::SystemPromptScopeOpenAi)) !=
                           std::wstring::npos &&
                       inherit_summary.find(Sp5Token(StringId::SystemPromptWinnerProfile,
                                                     L"{n}", L"S5 Profile")) ==
                           std::wstring::npos,
                   "SP S5: profile Inherit falls through to the OpenAI global winner");
        Sp5SelectMode(dlg, SystemPromptMode::Empty);
        TEST_CHECK(Sp3bCtrlText(dlg, eb::kIdSpModeHint) ==
                       I18n::Get(StringId::SystemPromptModeHintEmpty),
                   "SP S5: Empty mode updates mode hint");
        Sp5SelectMode(dlg, SystemPromptMode::Builtin);
        TEST_CHECK(Sp3bCtrlText(dlg, eb::kIdSpModeHint) ==
                           I18n::Get(StringId::SystemPromptModeHintBuiltin) &&
                       Sp3bCtrlText(dlg, eb::kIdSpSummary) == inherit_summary &&
                       Sp3bCtrlText(dlg, eb::kIdSpDraftMarker) ==
                           I18n::Get(StringId::SystemPromptUnsavedDraft),
                   "SP S5: choosing Builtin remains a draft until Apply");
        ::SendMessageW(dlg, WM_COMMAND, MAKEWPARAM(eb::kIdSpCancel, BN_CLICKED), 0);
        TEST_CHECK(!applied, "SP S5: Cancel abandons the Builtin scope draft");
    }
    eb::CloseOpenAiProfilePromptEditorForTest();

    // Empty saved winner: the summary line names the saved Empty mode (the
    // Tab-1 effective panel that used to spell out the no-system roles is
    // retired on the single surface; the hub keeps that panel).
    SystemPromptScopeState empty_seed;
    empty_seed.mode = SystemPromptMode::Empty;
    empty_seed.touched = true;
    dlg = eb::CreateOpenAiProfilePromptEditorForTest(
        L"S5 empty", empty_seed, &out, &applied, message_parent, context);
    if (dlg != nullptr) {
        const std::wstring empty_summary = Sp3bCtrlText(dlg, eb::kIdSpSummary);
        TEST_CHECK(empty_summary.find(I18n::Get(StringId::SystemPromptModeEmpty)) !=
                           std::wstring::npos &&
                       Sp5RetiredControlsAbsent(dlg) &&
                       Sp5SelectedMode(dlg) == static_cast<int>(SystemPromptMode::Empty) &&
                       (::GetWindowLongW(::GetDlgItem(dlg, eb::kIdSpEdit),
                                         GWL_STYLE) & ES_READONLY) != 0,
                   "SP S5: Empty saved mode is named on the summary line and keeps the edit read-only-locked");
        Sp5Command(dlg, eb::kIdSpCancel);
    }
    eb::CloseOpenAiProfilePromptEditorForTest();

    fail_save = true;
    const std::string bank_before = config.ToJsonString();
    applied = false;
    dlg = eb::CreateOpenAiProfilePromptEditorForTest(
        L"S5", profile_seed, &out, &applied, message_parent, context);
    if (dlg != nullptr) {
        Sp5EditText(dlg, L"failed bank save");
        Sp5SelectPresetSlot(dlg, 0);
        Sp5Command(dlg, eb::kIdSpPresetSave);
        TEST_CHECK(config.system_prompt_presets[0].text == "Bank {target}" &&
                   config.ToJsonString() == bank_before &&
                   Sp3bCtrlText(dlg, eb::kIdSpStatus).find(L"1") != std::wstring::npos,
                   "SP S5: failed Save-current restores the exact bank and reports failure");
        fail_save = false;
        const int before_clear = save_calls;
        Sp5Command(dlg, eb::kIdSpPresetClear);
        TEST_CHECK(config.system_prompt_presets[0].text.empty() && save_calls == before_clear + 1 &&
                   !::IsWindowEnabled(::GetDlgItem(dlg, eb::kIdSpPresetLoad)),
                   "SP S5: Clear persists immediately and disables empty Load");
        Sp5SelectPresetSlot(dlg, 1);
        Sp5Command(dlg, eb::kIdSpPresetSave);
        ::SendMessageW(dlg, WM_COMMAND, MAKEWPARAM(eb::kIdSpCancel, BN_CLICKED), 0);
        TEST_CHECK(!applied && config.system_prompt_presets[1].text == "failed bank save",
                   "SP S5: Cancel keeps an explicitly persisted bank edit but drops the scope draft");
        AppConfig bank_reloaded;
        TEST_CHECK(bank_reloaded.LoadFromFile(config_path) &&
                   bank_reloaded.system_prompt_presets[1].text == "failed bank save",
                   "SP S5: the bank edit survives Cancel and reloads from disk");
    }
    eb::CloseOpenAiProfilePromptEditorForTest();
    fail_save = false;

    // Unnamed occupied preset slot shows SystemPromptPresetUnnamed in the selector
    // (the Tab-1 inspect panel that mirrored it is retired on the single surface).
    {
        SystemPromptPresetEntry unnamed;
        unnamed.text = "Unnamed slot text";
        unnamed.occupied = true;
        TEST_CHECK(config.SetSystemPromptPreset(2, unnamed), "SP S5: unnamed slot 3 seeded");
        HWND unnamed_dlg = eb::CreateOpenAiProfilePromptEditorForTest(
            L"S5 unnamed", profile_seed, &out, &applied, message_parent, context);
        if (unnamed_dlg != nullptr) {
            Sp5SelectPresetSlot(unnamed_dlg, 2);
            TEST_CHECK(Sp5PresetSlotText(unnamed_dlg, 2).find(
                               I18n::Get(StringId::SystemPromptPresetUnnamed)) !=
                               std::wstring::npos &&
                           ::IsWindowEnabled(::GetDlgItem(unnamed_dlg, eb::kIdSpPresetLoad)) &&
                           Sp5RetiredControlsAbsent(unnamed_dlg),
                       "SP S5: unnamed non-empty slot renders Unnamed label and enables Load "
                       "(the retired Tab-1 inspect panel is absent)");
            Sp5Command(unnamed_dlg, eb::kIdSpCancel);
        }
        eb::CloseOpenAiProfilePromptEditorForTest();
        config.ClearSystemPromptPreset(2);
    }

    config.openai_prompt.mode = SystemPromptMode::Inherit;
    config.openai_prompt.text.clear();
    applied = false;
    dlg = eb::CreateOpenAiProfilePromptEditorForTest(
        L"S5", inherit_seed, &out, &applied, message_parent, context);
    if (dlg != nullptr) {
        const std::wstring common_summary = Sp3bCtrlText(dlg, eb::kIdSpSummary);
        TEST_CHECK(common_summary.find(I18n::Get(StringId::SystemPromptScopeCommon)) !=
                           std::wstring::npos &&
                       common_summary.find(Sp5Token(StringId::SystemPromptWinnerProfile,
                                                     L"{n}", L"S5 Profile")) ==
                           std::wstring::npos,
                   "SP S5: profile and OpenAI Inherit fall through to Common");
        Sp5SelectMode(dlg, SystemPromptMode::Inherit);
        Sp5Command(dlg, eb::kIdSpOk);
        TEST_CHECK(applied && out.mode == SystemPromptMode::Inherit,
                   "SP S5: Inherit remains the explicit recovery and Apply path");
    }
    eb::CloseOpenAiProfilePromptEditorForTest();

    config.openai_prompt.mode = SystemPromptMode::Inherit;
    config.common_system_prompt.mode = SystemPromptMode::Inherit;
    dlg = eb::CreateOpenAiProfilePromptEditorForTest(
        L"S5", inherit_seed, &out, &applied, message_parent, context);
    if (dlg != nullptr) {
        // 261229 W3: the all-Inherit terminal is the built-in prompt; the
        // summary names the Built-in winner and [Load default] fills that text.
        const std::wstring builtin_summary = Sp3bCtrlText(dlg, eb::kIdSpSummary);
        TEST_CHECK(builtin_summary.find(I18n::Get(StringId::SystemPromptModeBuiltin)) !=
                           std::wstring::npos &&
                       Sp5RetiredControlsAbsent(dlg),
                   "SP S5: all-Inherit reaches the built-in terminal");
        Sp5Command(dlg, eb::kIdSpLoadDefault);
        TEST_CHECK(Sp3bCtrlText(dlg, eb::kIdSpEdit) ==
                       ToUtf16(BuildOpenAiSystemPrompt("KO", "EN")) &&
                       Sp5SelectedMode(dlg) == static_cast<int>(SystemPromptMode::Custom),
                   "SP S5/261229 W3: [Load default] on the all-Inherit terminal fills the exact "
                   "built-in OpenAI prompt as Custom");
    }
    eb::CloseOpenAiProfilePromptEditorForTest();

    config.common_system_prompt.mode = SystemPromptMode::Custom;
    config.common_system_prompt.text = "Common {target}";
    config.openai_prompt.mode = SystemPromptMode::Custom;
    config.openai_prompt.text = "OpenAI global {target}";
    profile_seed.mode = SystemPromptMode::Custom;
    profile_seed.text.assign(4001, 'x');
    applied = false;
    dlg = eb::CreateOpenAiProfilePromptEditorForTest(
        L"S5", profile_seed, &out, &applied, message_parent, context);
    if (dlg != nullptr) {
        TEST_CHECK(Sp3bCtrlText(dlg, eb::kIdSpStatus) == I18n::Get(StringId::SystemPromptLoadTruncated) &&
                   ::GetWindowTextLengthW(::GetDlgItem(dlg, eb::kIdSpEdit)) == 4001,
                   "SP S5: over-cap stored text is shown verbatim with corrected copy");
        Sp5Command(dlg, eb::kIdSpOk);
        TEST_CHECK(!applied && ::IsWindow(dlg) &&
                       Sp5RetiredControlsAbsent(dlg) &&
                       Sp3bCtrlText(dlg, eb::kIdSpStatus) == I18n::Get(StringId::SystemPromptTooLong),
                   "SP S5/261229 W3: over-cap Apply stays refused on the single surface and "
                   "keeps the dialog open");
    }
    eb::CloseOpenAiProfilePromptEditorForTest();

    profile_seed.mode = SystemPromptMode::Invalid;
    profile_seed.text.clear();
    dlg = eb::CreateOpenAiProfilePromptEditorForTest(
        L"S5", profile_seed, &out, &applied, message_parent, context);
    if (dlg != nullptr) {
        TEST_CHECK(Sp5SelectedMode(dlg) == -1 &&
                       Sp3bCtrlText(dlg, eb::kIdSpModeHint) ==
                           I18n::Get(StringId::SystemPromptModeHintInvalid) &&
                       Sp3bCtrlText(dlg, eb::kIdSpStatus) ==
                           I18n::Get(StringId::SystemPromptInvalidHint) &&
                       Sp3bCtrlText(dlg, eb::kIdSpSummary).find(
                           I18n::Get(StringId::SystemPromptInvalidShort)) != std::wstring::npos,
                   "SP S5: Invalid sets mode combo -1 and shows dedicated short/long copy");
        Sp5Command(dlg, eb::kIdSpOk);
        TEST_CHECK(!applied && ::IsWindow(dlg) &&
                       Sp5RetiredControlsAbsent(dlg) &&
                       Sp5SelectedMode(dlg) == -1 &&
                       Sp3bCtrlText(dlg, eb::kIdSpStatus) ==
                           I18n::Get(StringId::SystemPromptInvalidHint),
                   "SP S5/261229 W3: unrepaired Invalid Apply refuses on the single surface "
                   "and keeps the Invalid state");
        Sp5SelectMode(dlg, SystemPromptMode::Custom);
        Sp5EditText(dlg, L"");
        TEST_CHECK(Sp3bCtrlText(dlg, eb::kIdSpSummary).find(
                       I18n::Get(StringId::SystemPromptInvalidShort)) != std::wstring::npos &&
                   Sp3bCtrlText(dlg, eb::kIdSpSummary).find(
                       I18n::Get(StringId::SystemPromptScopeCommon)) == std::wstring::npos,
                   "SP S5: repairing Invalid remains a draft and never guesses a saved winner");
        Sp5Command(dlg, eb::kIdSpOk);
        TEST_CHECK(applied && out.mode == SystemPromptMode::Empty && out.text.empty(),
                   "SP S5: an explicit empty repair folds to Empty on Apply");
    }
    eb::CloseOpenAiProfilePromptEditorForTest();

    profile_seed = SystemPromptScopeState{};
    I18n::SetLocale(UiLocale::English);
    dlg = eb::CreateOpenAiProfilePromptEditorForTest(
        L"S5", profile_seed, &out, &applied, message_parent, context);
    if (dlg != nullptr) {
        Sp5AssertChildrenFit(dlg);
        TEST_CHECK(Sp3bSavePng(dlg, TestCapturePath(L"docs/261205_0002_session_v01012-completion/sp5-profile-en.png")),
                   "SP S5: English profile editor rendered offscreen");
        Sp5Command(dlg, eb::kIdSpCancel);
    }
    eb::CloseOpenAiProfilePromptEditorForTest();
    if (message_parent != nullptr) ::DestroyWindow(message_parent);
    std::error_code ec;
    std::filesystem::remove(config_path, ec);
    I18n::SetLocale(UiLocale::English);
    if (g_failed_count == failures_before) {
        std::cout << "[PASS] SP S5 profile prompt editor parity passed." << std::endl;
    } else {
        std::cout << "[FAIL] SP S5 profile prompt editor parity: "
                  << (g_failed_count - failures_before) << " check(s) failed." << std::endl;
    }
}

// ===========================================================================
// 261205_0002 fix round 1 (R1-01 / R1-08 / R1-13 / R1-14): the profile-prompt
// remediation set from fix-list-1.md.
//   (A) R1-01 source: the live AppConfig + single save callback are threaded
//       from main.cpp through ShowOpenAiSettingsDialogEx ->
//       OpenAiProfilePromptContext, and the shadow LoadFromFile/SaveToFile
//       fallback is gone (explicit writer required).
//   (B) R1-01 behavior: shipped bank Save/Clear updates the LIVE config and
//       survives the caller's later live save (isolated fixture path).
//   (C) R1-01 default context: no real-user config access (empty in-memory
//       bank + refused save) and no LoadFromFile on the default path.
//   (D) R1-08: an unknown parent GWLP_USERDATA is never reinterpreted as a
//       typed struct; only the OpenAiSettingsProc-registered owner resolves.
//   (E) R1-13: the builtin-panel write happens exactly once per refresh.
//   (F) R1-14: the U6 fold notice is observable on the parent strip after
//       Apply (the editor closes on the same click).
// ===========================================================================
void Test261205FixR1Profile() {
    std::cout << "[TEST] 261205_0002 fix round 1 R1-01/08/13/14: profile prompt wiring..."
              << std::endl;
    const int failures_before = g_failed_count;
    namespace eb = emebalachat;
    I18n::SetLocale(UiLocale::Korean);

    auto read_src = [](const std::filesystem::path& path, std::string& out) {
        std::ifstream in(path, std::ios::binary);
        if (!in) return false;
        std::string raw((std::istreambuf_iterator<char>(in)),
                        std::istreambuf_iterator<char>());
        std::string norm;
        norm.reserve(raw.size());
        for (std::size_t i = 0; i < raw.size(); ++i) {
            if (raw[i] == '\r' && i + 1 < raw.size() && raw[i + 1] == '\n') continue;
            norm.push_back(raw[i]);
        }
        out.swap(norm);
        return true;
    };
    auto count_of = [](const std::string& hay, const std::string& needle) {
        std::size_t n = 0;
        for (std::size_t p = hay.find(needle); p != std::string::npos;
             p = hay.find(needle, p + needle.size())) ++n;
        return n;
    };

    // ---- (A) R1-01 production wiring (source pins) ------------------------
    {
        std::string main_src;
        std::string osw_src;
        std::string osh_src;
        std::string hub_src;
        const bool main_read =
            !ResolveRepoFile(L"src\\main.cpp").empty() &&
            read_src(ResolveRepoFile(L"src\\main.cpp"), main_src);
        const bool osw_read =
            !ResolveRepoFile(L"src\\ui\\openai_settings_window.cpp").empty() &&
            read_src(ResolveRepoFile(L"src\\ui\\openai_settings_window.cpp"), osw_src);
        const bool osh_read =
            !ResolveRepoFile(L"src\\ui\\openai_settings_window.hpp").empty() &&
            read_src(ResolveRepoFile(L"src\\ui\\openai_settings_window.hpp"), osh_src);
        // 261226_0001 D3: the profile prompt editor merged into the ONE unified
        // SystemPromptDialogProc in settings_hub_window.cpp; its refresh/apply/
        // persist bodies moved there (the profile adapter in openai_settings_window
        // .cpp keeps only the request mapping).
        const bool hub_read =
            !ResolveRepoFile(L"src\\ui\\settings_hub_window.cpp").empty() &&
            read_src(ResolveRepoFile(L"src\\ui\\settings_hub_window.cpp"), hub_src);
        // 270101 W1R Wave E1-H integration: the system-prompt editor lives in
        // settings_hub_prompt_editor.cpp; the R1-01 refresh/persist slices and
        // the R1-13 summary-write count follow it there, so the hub reader
        // concatenates [settings_hub_window.cpp, settings_hub_prompt_editor.cpp]
        // (canonical order: the same bytes and order as the pre-split file).
        std::string hub_prompt_editor_src;
        const bool hub_editor_read =
            !ResolveRepoFile(L"src\\ui\\settings_hub_prompt_editor.cpp").empty() &&
            read_src(ResolveRepoFile(L"src\\ui\\settings_hub_prompt_editor.cpp"),
                     hub_prompt_editor_src);
        TEST_CHECK(hub_editor_read,
                   "270101 E1-H: settings_hub_prompt_editor.cpp resolves for the "
                   "R1-01/R1-13 hub pins");
        hub_src += "\n" + hub_prompt_editor_src;
        TEST_CHECK(main_read && osw_read && osh_read && hub_read,
                   "R1-01: main.cpp + openai_settings_window.cpp/.hpp + "
                   "settings_hub_window.cpp resolve (the wiring pins never pass over "
                   "zero assertions)");
        if (main_read && osw_read && osh_read && hub_read) {
            // main.cpp: the seam supplies the LIVE config + its single save writer.
            TEST_CHECK(main_src.find("g_openai_prompt_context = [&config]()") !=
                           std::string::npos &&
                           main_src.find("ctx.config = &config;") != std::string::npos &&
                           main_src.find("ctx.save_config = [&config]") != std::string::npos,
                       "R1-01: wWinMain publishes the live AppConfig and its save callback "
                       "through the prompt-context seam");
            // 270101 WAVE-D Phase 3: the deferred handler is ControllerWndProc's,
            // in src/app_controller.cpp.
            std::string ctrl_src;
            const bool ctrl_read = ReadAppControllerSrc(ctrl_src);
            TEST_CHECK(ctrl_read &&
                           ctrl_src.find("prompt_context = g_openai_prompt_context();") !=
                           std::string::npos &&
                           ctrl_src.find("&consent_origin_scope, prompt_context);") !=
                               std::string::npos,
                       "R1-01: the deferred handler threads the context through "
                       "ShowOpenAiSettingsDialogEx (6th argument)");
            TEST_CHECK(main_src.find("emebalachat::g_openai_prompt_context = nullptr;") !=
                           std::string::npos,
                       "R1-01: the seam retires at shutdown with its siblings");
            // The dialog side: no shadow config-file I/O for the bank.
            TEST_CHECK(osh_src.find("use_persisted_bank") == std::string::npos,
                       "R1-01: the persisted-bank opt-out flag is gone — persistence "
                       "requires an explicit writer");
            // 261226_0001 D3: the refresh body lives in the unified editor's
            // PromptRefresh (settings_hub_window.cpp); the pin follows it there
            // (same invariant: a refresh never loads the user's persisted config).
            const std::size_t refresh_at = hub_src.find("void PromptRefresh(HWND dlg)");
            const std::size_t refresh_end = hub_src.find("void PromptReadCurrent(", refresh_at);
            TEST_CHECK(refresh_at != std::string::npos && refresh_end != std::string::npos &&
                           refresh_end > refresh_at,
                       "R1-01: PromptRefresh (unified editor refresh) is locatable");
            if (refresh_at != std::string::npos && refresh_end != std::string::npos &&
                refresh_end > refresh_at) {
                TEST_CHECK(hub_src.substr(refresh_at, refresh_end - refresh_at)
                                   .find("LoadFromFile") == std::string::npos,
                           "R1-01: PromptRefresh never loads the user's persisted config");
            }
            std::size_t create_at =
                osw_src.find("HWND CreateOpenAiProfilePromptEditorImpl(");
            // First hit is the forward declaration; the definition is the next.
            if (create_at != std::string::npos) {
                create_at = osw_src.find("HWND CreateOpenAiProfilePromptEditorImpl(",
                                         create_at + 1);
            }
            const std::size_t create_end =
                osw_src.find("bool ShowOpenAiProfilePromptEditor(", create_at);
            TEST_CHECK(create_at != std::string::npos && create_end != std::string::npos &&
                           create_end > create_at,
                       "R1-01: CreateOpenAiProfilePromptEditorImpl is locatable");
            if (create_at != std::string::npos && create_end != std::string::npos &&
                create_end > create_at) {
                TEST_CHECK(osw_src.substr(create_at, create_end - create_at)
                                   .find("LoadFromFile") == std::string::npos,
                           "R1-01: the editor create path installs an EMPTY in-memory bank, "
                           "never a LoadFromFile fallback");
            }
            // 261226_0001 D3: the one shared persist step (PromptPersistConfig):
            // the profile arm (`if (st.profile)`) is explicit-writer-only and
            // precedes the hub surface's SaveToFile default arm.
            const std::size_t persist_at =
                hub_src.find("bool PromptPersistConfig(HWND dlg, bool changed) {");
            const std::size_t persist_end =
                hub_src.find("bool PromptPresetPersistOrRollBack(", persist_at);
            TEST_CHECK(persist_at != std::string::npos && persist_end != std::string::npos &&
                           persist_end > persist_at,
                       "R1-01: PromptPersistConfig (unified bank persist) is locatable");
            if (persist_at != std::string::npos && persist_end != std::string::npos &&
                persist_end > persist_at) {
                const std::string persist_src =
                    hub_src.substr(persist_at, persist_end - persist_at);
                const std::size_t profile_arm = persist_src.find("if (st.profile) {");
                const std::size_t save_to_file = persist_src.find("config->SaveToFile()");
                TEST_CHECK(profile_arm != std::string::npos &&
                               save_to_file != std::string::npos &&
                               profile_arm < save_to_file &&
                               persist_src.find("save_config != nullptr") != std::string::npos,
                           "R1-01: the profile arm of bank persistence is explicit-writer-only "
                           "(no shadow SaveToFile fallback before the hub arm)");
            }
            // (E) R1-13 (261229 W3): the Tab-1 builtin panel is retired - the
            // unified truth refresh writes the single-surface summary line
            // (PromptSummaryText) exactly once and never writes a builtin panel.
            TEST_CHECK(count_of(hub_src, "PromptSetCtrlText(dlg, ids.summary, "
                                         "PromptSummaryText(dlg));") == 1 &&
                           count_of(hub_src, "ids.builtin_panel") == 0 &&
                           count_of(hub_src, "PromptBuiltinPanel(") == 0,
                       "R1-13: PromptRefreshTruth writes the summary line exactly once "
                       "(the builtin-panel write is retired)");
            // (D) R1-08 source: no raw parent-GWLP_USERDATA reinterpret. The
            // lookup moved into the profile adapter's owner-name helper
            // (261226_0001 D3); the unified TU uses GWLP_USERDATA only for its
            // OWN dialog state (WM_INITDIALOG), never on the parent.
            const std::size_t pin_at =
                osw_src.find("std::string SpPromptOwnerProfileName(HWND parent) {");
            const std::size_t pin_end =
                osw_src.find("HWND CreateOpenAiProfilePromptEditorImpl(", pin_at);
            TEST_CHECK(pin_at != std::string::npos && pin_end != std::string::npos &&
                           pin_end > pin_at,
                       "R1-08: SpPromptOwnerProfileName is locatable");
            if (pin_at != std::string::npos && pin_end != std::string::npos &&
                pin_end > pin_at) {
                const std::string pin_src = osw_src.substr(pin_at, pin_end - pin_at);
                TEST_CHECK(pin_src.find("OpenAiDialogStateForParent(") != std::string::npos &&
                               pin_src.find("GWLP_USERDATA") == std::string::npos,
                           "R1-08: the parent-state lookup is gated on the registered "
                           "provenance tag, never a raw GWLP_USERDATA cast");
            }
            TEST_CHECK(osw_src.find("OpenAiDialogOwnerSlot() = OpenAiDialogOwnerTag{dlg, st};") !=
                           std::string::npos,
                       "R1-08: OpenAiSettingsProc registers the owner provenance tag");
        }
    }

    // ---- (B)+(C) R1-01 behavior: live config, explicit writer, defaults ---
    HWND message_parent = ::CreateWindowExW(
        0, L"Message", nullptr, 0, 0, 0, 0, 0, nullptr, nullptr,
        ::GetModuleHandleW(nullptr), nullptr);
    const std::filesystem::path bank_path = std::filesystem::temp_directory_path() /
        ("emebala_r1_bank_" + std::to_string(::GetCurrentProcessId()) + ".json");
    std::error_code fec;
    std::filesystem::remove(bank_path, fec);
    {
        AppConfig live;
        live.type_source_language = "KO";
        live.type_target_language = "EN";
        int writer_calls = 0;
        eb::OpenAiProfilePromptContext ctx;
        ctx.config = &live;
        ctx.profile_name = "Shipped Profile";
        ctx.save_config = [&](AppConfig& cfg) {
            ++writer_calls;
            return cfg.SaveToFile(bank_path);
        };
        ctx.confirm_overwrite = [](int) { return true; };

        SystemPromptScopeState seed;
        bool applied = false;
        SystemPromptScopeState out;
        HWND dlg = eb::CreateOpenAiProfilePromptEditorForTest(
            L"R1-01", seed, &out, &applied, message_parent, ctx);
        TEST_CHECK(dlg != nullptr, "R1-01 (B): the live-config editor opens");
        if (dlg != nullptr) {
            Sp5SelectMode(dlg, SystemPromptMode::Custom);
            Sp5EditText(dlg, L"Bank {target}");
            Sp5SelectPresetSlot(dlg, 0);
            Sp5Command(dlg, eb::kIdSpPresetSave);
            TEST_CHECK(live.system_prompt_presets[0].text == "Bank {target}" &&
                           writer_calls == 1,
                       "R1-01 (B): shipped Save-current updates the LIVE config through the "
                       "caller's writer");
            {
                AppConfig reloaded;
                TEST_CHECK(reloaded.LoadFromFile(bank_path) &&
                               reloaded.system_prompt_presets[0].text == "Bank {target}",
                           "R1-01 (B): Save-current persists through the writer");
            }
            Sp5Command(dlg, eb::kIdSpPresetClear);
            TEST_CHECK(live.system_prompt_presets[0].text.empty() &&
                           live.system_prompt_presets[0].name.empty() && writer_calls == 2,
                       "R1-01 (B): shipped Clear empties the LIVE slot through the writer");
            Sp5Command(dlg, eb::kIdSpPresetSave);
            TEST_CHECK(live.system_prompt_presets[0].text == "Bank {target}" &&
                           writer_calls == 3,
                       "R1-01 (B): Save-current re-fills the LIVE slot after Clear");
            // The caller's later live save (the apply-lambda single persist).
            live.type_source_language = "JA";
            TEST_CHECK(live.SaveToFile(bank_path),
                       "R1-01 (B): the caller's later live save runs");
            AppConfig after;
            TEST_CHECK(after.LoadFromFile(bank_path) &&
                           after.system_prompt_presets[0].text == "Bank {target}" &&
                           after.type_source_language == "JA",
                       "R1-01 (B): the shipped bank Save survives the later live save");
            Sp5Command(dlg, eb::kIdSpCancel);
        }
        eb::CloseOpenAiProfilePromptEditorForTest();

        // (C) the default context: empty bank, refused save, no real-user file.
        eb::OpenAiProfilePromptContext def_ctx;
        SystemPromptScopeState def_seed;
        bool def_applied = false;
        SystemPromptScopeState def_out;
        HWND def_dlg = eb::CreateOpenAiProfilePromptEditorForTest(
            L"R1-01 default", def_seed, &def_out, &def_applied, message_parent, def_ctx);
        TEST_CHECK(def_dlg != nullptr &&
                       Sp5PresetSlotText(def_dlg, 0).find(
                           I18n::Get(StringId::SystemPromptPresetEmpty)) != std::wstring::npos,
                   "R1-01 (C): a default context shows an EMPTY bank (no persisted-file "
                   "read — default tests never touch the real-user config)");
        if (def_dlg != nullptr) {
            Sp5SelectMode(def_dlg, SystemPromptMode::Custom);
            Sp5EditText(def_dlg, L"x");
            Sp5SelectPresetSlot(def_dlg, 0);
            Sp5Command(def_dlg, eb::kIdSpPresetSave);
            TEST_CHECK(Sp3bCtrlText(def_dlg, eb::kIdSpStatus) ==
                           Sp5Token(StringId::SystemPromptPresetSaveFailed, L"{n}", L"1"),
                       "R1-01 (C): without an explicit writer Save rolls back and reports "
                       "failure (never a shadow SaveToFile)");
        }
        eb::CloseOpenAiProfilePromptEditorForTest();
    }

    // ---- (D) R1-08: invalid parent userdata is safe; owner resolves ------
    {
        HWND foreign = ::CreateWindowExW(
            0, L"Message", nullptr, 0, 0, 0, 0, 0, nullptr, nullptr,
            ::GetModuleHandleW(nullptr), nullptr);
        // A non-null value that is NOT a typed struct pointer. The old cast
        // dereferenced it as OpenAiDialogState (access violation).
        ::SetWindowLongPtrW(foreign, GWLP_USERDATA, static_cast<LONG_PTR>(0x10));
        eb::OpenAiProfilePromptContext foreign_ctx; // profile_name intentionally empty
        SystemPromptScopeState seed;
        seed.mode = SystemPromptMode::Custom;
        seed.text = "Owner {target}";
        seed.touched = true;
        bool applied = false;
        SystemPromptScopeState out;
        HWND editor = eb::CreateOpenAiProfilePromptEditorForTest(
            L"R1-08 foreign", seed, &out, &applied, foreign, foreign_ctx);
        TEST_CHECK(editor != nullptr && ::IsWindow(editor),
                   "R1-08: an invalid parent GWLP_USERDATA is never reinterpreted as a "
                   "typed struct (the editor survives)");
        if (editor != nullptr) {
            // 261229 W3: the Tab-1 effective panel is retired; the summary line
            // still names the winning profile ("Profile \"{n}\"") from the same
            // resolver, so the profile-name provenance pin rides it now.
            TEST_CHECK(Sp3bCtrlText(editor, eb::kIdSpSummary)
                               .find(Sp5Token(StringId::SystemPromptWinnerProfile, L"{n}",
                                              L"Owner Derived")) == std::wstring::npos,
                       "R1-08: an unregistered parent resolves no profile name");
        }
        eb::CloseOpenAiProfilePromptEditorForTest();
        if (foreign != nullptr) ::DestroyWindow(foreign);

        OpenAiConfig cfg;
        cfg.base_url = "https://api.example.com";
        cfg.model = "m1";
        OpenAiProfilesFold lib;
        lib.profiles.push_back(MakeProfile("Owner Derived", cfg.base_url, cfg.model));
        OpenAiDeclaredLanguagesFold decl;
        // A non-empty consent-origin channel seeds WM_INITDIALOG directly, so
        // this test never falls back to reading the user's real config file.
        std::string consent_scope = "api.example.com:443";
        HWND dlg = eb::CreateOpenAiSettingsDialogForTest(message_parent, cfg, decl, lib,
                                                         &consent_scope);
        TEST_CHECK(dlg != nullptr,
                   "R1-08: the settings dialog registers its provenance tag");
        if (dlg != nullptr) {
            eb::OpenAiProfilePromptContext owner_ctx; // profile_name intentionally empty
            SystemPromptScopeState owner_seed;
            owner_seed.mode = SystemPromptMode::Custom;
            owner_seed.text = "Owner {target}";
            owner_seed.touched = true;
            bool owner_applied = false;
            SystemPromptScopeState owner_out;
            HWND editor2 = eb::CreateOpenAiProfilePromptEditorForTest(
                L"R1-08 owner", owner_seed, &owner_out, &owner_applied, dlg, owner_ctx);
            TEST_CHECK(editor2 != nullptr &&
                           Sp3bCtrlText(editor2, eb::kIdSpSummary)
                               .find(Sp5Token(StringId::SystemPromptWinnerProfile, L"{n}",
                                              L"Owner Derived")) != std::wstring::npos,
                       "R1-08: the REGISTERED owner parent resolves the profile name from "
                       "its state");
            eb::CloseOpenAiProfilePromptEditorForTest();
        }
        eb::CloseOpenAiSettingsDialogForTest();
    }

    // ---- (F) R1-14: the fold notice is observable on the parent strip -----
    {
        OpenAiConfig cfg;
        cfg.base_url = "https://fold.example.com";
        cfg.model = "m-fold";
        OpenAiProfilesFold lib;
        OpenAiDeclaredLanguagesFold decl;
        // Same consent-channel seed as above: zero real-user config access.
        std::string consent_scope = "fold.example.com:443";
        HWND dlg = eb::CreateOpenAiSettingsDialogForTest(message_parent, cfg, decl, lib,
                                                         &consent_scope);
        TEST_CHECK(dlg != nullptr, "R1-14: the settings dialog opens for the fold proof");
        if (dlg != nullptr) {
            TEST_CHECK(Sp3bCtrlText(dlg, eb::kOpenAiPromptStripModeId) ==
                           I18n::Get(StringId::SystemPromptModeInheritClear),
                       "R1-14: the strip starts on the seeded mode");
            HWND strip_btn = ::GetDlgItem(dlg, eb::kOpenAiPromptStripBtnId);
            ::SendMessageW(dlg, WM_COMMAND,
                           MAKEWPARAM(eb::kOpenAiPromptStripBtnId, BN_CLICKED),
                           reinterpret_cast<LPARAM>(strip_btn));
            HWND editor = eb::CreateOpenAiProfilePromptEditorForTest(
                L"R1-14", SystemPromptScopeState{}, nullptr, nullptr, dlg);
            TEST_CHECK(editor != nullptr, "R1-14: the editor opens from the strip button");
            if (editor != nullptr) {
                Sp5SelectMode(editor, SystemPromptMode::Custom);
                Sp5EditText(editor, L"");
                Sp5Command(editor, eb::kIdSpOk);
                Sp3bPump();
                TEST_CHECK(!::IsWindow(editor),
                           "R1-14: the Custom+\"\" fold applies and closes the editor");
                TEST_CHECK(Sp3bCtrlText(dlg, eb::kOpenAiPromptStripModeId) ==
                               I18n::Get(StringId::SystemPromptFoldedEmpty),
                           "R1-14: the U6 fold notice is surfaced on the parent strip "
                           "after Apply (observable, not written to a closing dialog)");
                // A non-fold apply restores the plain mode label.
                ::SendMessageW(dlg, WM_COMMAND,
                               MAKEWPARAM(eb::kOpenAiPromptStripBtnId, BN_CLICKED),
                               reinterpret_cast<LPARAM>(strip_btn));
                editor = eb::CreateOpenAiProfilePromptEditorForTest(
                    L"R1-14", SystemPromptScopeState{}, nullptr, nullptr, dlg);
                if (editor != nullptr) {
                    Sp5SelectMode(editor, SystemPromptMode::Custom);
                    Sp5EditText(editor, L"not a fold");
                    Sp5Command(editor, eb::kIdSpOk);
                    Sp3bPump();
                    TEST_CHECK(Sp3bCtrlText(dlg, eb::kOpenAiPromptStripModeId) ==
                                   I18n::Get(StringId::SystemPromptModeCustom),
                               "R1-14: a non-fold apply restores the plain mode label");
                }
            }
        }
        eb::CloseOpenAiProfilePromptEditorForTest();
        eb::CloseOpenAiSettingsDialogForTest();
    }

    if (message_parent != nullptr) ::DestroyWindow(message_parent);
    std::error_code ec;
    std::filesystem::remove(bank_path, ec);
    I18n::SetLocale(UiLocale::English);
    if (g_failed_count == failures_before) {
        std::cout << "[PASS] 261205_0002 fix round 1 R1-01/08/13/14 passed." << std::endl;
    } else {
        std::cout << "[FAIL] 261205_0002 fix round 1 R1-01/08/13/14: "
                  << (g_failed_count - failures_before) << " check(s) failed." << std::endl;
    }
}

// ===========================================================================
// 261205_0002 fix round 2 (R2-01 / R2-03 / R2-08 / R2-10): the profile-editor
// half of the unified non-clearing rollback fix (the R1-16 sibling class),
// plus the owned-config/writer pairing rule and the preset slot guards.
//   (A) R2-01: an originally-absent bank rolls back to untouched on a failed
//       first save (byte identity; the next unrelated save emits no preset key).
//   (B) R2-03: a failed write keeps the malformed-container gate AND the
//       source bytes closed; per-entry Invalid stays closed; a successful
//       explicit repair still clears.
//   (C) R2-08: an editor-owned empty config is never paired with a caller
//       writer — a writer is honored only with a non-null live config.
//   (D) R2-10: negative/>2 slots are safe no-ops on Load/Save/Clear.
// ===========================================================================
void Test261205FixR2Profile() {
    std::cout << "[TEST] 261205_0002 fix round 2 R2-01/03/08/10: profile rollback..."
              << std::endl;
    const int failures_before = g_failed_count;
    namespace eb = emebalachat;
    I18n::SetLocale(UiLocale::Korean);

    const std::filesystem::path hub_src_path =
        ResolveRepoFile(L"src\\ui\\settings_hub_window.cpp");
    const std::filesystem::path hub_editor_src_path =
        ResolveRepoFile(L"src\\ui\\settings_hub_prompt_editor.cpp");
    const std::filesystem::path profile_src_path =
        ResolveRepoFile(L"src\\ui\\openai_settings_window.cpp");
    const std::filesystem::path config_cpp_path = ResolveRepoFile(L"src\\config.cpp");
    const std::filesystem::path config_hpp_path = ResolveRepoFile(L"src\\config.hpp");
    auto read_r3_source = [](const std::filesystem::path& path) {
        std::ifstream in(path, std::ios::binary);
        return std::string((std::istreambuf_iterator<char>(in)),
                           std::istreambuf_iterator<char>());
    };
    std::string r3_hub_src = read_r3_source(hub_src_path);
    // 270101 W1R Wave E1-H integration: the R3-02 preset-verb slices follow the
    // prompt editor into settings_hub_prompt_editor.cpp; concatenate both hub
    // TUs in the canonical order so the slices keep their pre-split bytes.
    const std::string r3_hub_editor_src = read_r3_source(hub_editor_src_path);
    TEST_CHECK(!r3_hub_editor_src.empty(),
               "270101 E1-H: settings_hub_prompt_editor.cpp resolves for the "
               "R3-02 hub pins");
    r3_hub_src += "\n" + r3_hub_editor_src;
    const std::string r3_profile_src = read_r3_source(profile_src_path);
    const std::string r3_config_cpp = read_r3_source(config_cpp_path);
    const std::string r3_config_hpp = read_r3_source(config_hpp_path);
    // 261205_0002 R4-04: every anchor find is validated before substr, so a
    // renamed or missing anchor fails the checks below gracefully instead of
    // throwing std::out_of_range from substr(npos, ...) and killing the suite.
    auto r3_slice = [](const std::string& src, std::size_t begin, std::size_t end) {
        if (begin == std::string::npos || begin > src.size()) return std::string();
        if (end == std::string::npos || end < begin) return std::string();
        return src.substr(begin, end - begin);
    };
    const std::size_t r3_rollback_at = r3_config_cpp.find("bool AppConfig::RollbackSystemPromptPreset(");
    const std::size_t r3_rollback_end = r3_config_cpp.find("bool AppConfig::ClearSystemPromptPreset(",
                                                          r3_rollback_at);
    const std::string r3_rollback_src = r3_slice(r3_config_cpp, r3_rollback_at, r3_rollback_end);
    const std::size_t r3_hub_save = r3_hub_src.find("void PromptPresetSave(");
    const std::size_t r3_hub_end = r3_hub_src.find("INT_PTR CALLBACK SystemPromptDialogProc(",
                                                   r3_hub_save);
    const std::string r3_hub_verbs = r3_slice(r3_hub_src, r3_hub_save, r3_hub_end);
    // 261226_0001 D3: the profile-side persist verbs merged into ONE shared
    // implementation in settings_hub_window.cpp (PromptPersistConfig +
    // PromptPresetPersistOrRollBack) — the locked-snapshot invariant now holds
    // once for both surfaces. PromptPresetLoad (the raw-entry read, unchanged
    // from the hub editor) sits AFTER this slice.
    const std::size_t r3_profile_persist =
        r3_hub_src.find("bool PromptPersistConfig(HWND dlg, bool changed) {");
    const std::size_t r3_profile_end =
        r3_hub_src.find("void PromptPresetLoad(", r3_profile_persist);
    const std::string r3_profile_verbs =
        r3_slice(r3_hub_src, r3_profile_persist, r3_profile_end);
    TEST_CHECK(!r3_hub_verbs.empty() && !r3_profile_verbs.empty() &&
                       r3_hub_verbs.find("system_prompt_presets[") == std::string::npos &&
                       r3_profile_verbs.find("system_prompt_presets[") == std::string::npos &&
                       r3_hub_verbs.find("system_prompt_presets_set") == std::string::npos &&
                       r3_profile_verbs.find("system_prompt_presets_set") == std::string::npos &&
                       r3_hub_verbs.find("system_prompt_presets_invalid") == std::string::npos &&
                       r3_profile_verbs.find("system_prompt_presets_invalid") ==
                           std::string::npos &&
                       r3_hub_verbs.find("SystemPromptPresetBankTouched()") == std::string::npos &&
                       r3_profile_verbs.find("SystemPromptPresetBankTouched()") == std::string::npos,
                   "R3-02: both editors use locked snapshots with no raw-array or separate-flag reads");
    // 261226_0001 D3 (blueprint §6 defect 4): the duplicate profile editor was
    // MERGED into the unified SystemPromptDialogProc — its proc, its refresh
    // truth and its preset verbs must be gone from the OpenAI TU (no dead copy).
    TEST_CHECK(r3_profile_src.find("OpenAiProfilePromptEditorProc") == std::string::npos &&
                   r3_profile_src.find("void SpPromptPresetPersist(") == std::string::npos &&
                   r3_profile_src.find("void SpEditorRefreshTruth(") == std::string::npos &&
                   r3_profile_src.find("BuildOpenAiProfilePromptEditorTemplate") ==
                       std::string::npos,
               "R3-02/D3: the duplicate profile prompt editor proc/verbs are removed from "
               "openai_settings_window.cpp (one unified editor)");
    TEST_CHECK(!r3_config_cpp.empty() && !r3_config_hpp.empty() && !r3_rollback_src.empty() &&
                       r3_config_cpp.find("RestoreSystemPromptPresetAbsence") == std::string::npos &&
                       r3_config_hpp.find("RestoreSystemPromptPresetAbsence") == std::string::npos &&
                       r3_config_cpp.find("ClearSystemPromptPresets") == std::string::npos &&
                       r3_config_hpp.find("ClearSystemPromptPresets") == std::string::npos &&
                       r3_config_cpp.find("SystemPromptPresetBankTouched") == std::string::npos &&
                       r3_config_hpp.find("SystemPromptPresetBankTouched") == std::string::npos &&
                       r3_rollback_src.find("invalid flag false->true") != std::string::npos &&
                       r3_rollback_src.find("touched flag false->true") == std::string::npos &&
                       r3_rollback_src.find("touched flag true->false") != std::string::npos &&
                       r3_rollback_src.find("invalid flag true->false") == std::string::npos,
                   "R3-03/R3-04/R4-02/R4-03/R4-06: only reachable transition diagnostics remain "
                   "and the orphan verbs are removed");

    HWND message_parent = ::CreateWindowExW(
        0, L"Message", nullptr, 0, 0, 0, 0, 0, nullptr, nullptr,
        ::GetModuleHandleW(nullptr), nullptr);
    const std::filesystem::path r2_path = std::filesystem::temp_directory_path() /
        ("emebala_r2_bank_" + std::to_string(::GetCurrentProcessId()) + ".json");
    std::error_code fec;
    std::filesystem::remove(r2_path, fec);

    // ---- (A) R2-01: originally-absent failed first save ------------------
    {
        AppConfig absent;
        const std::string baseline = absent.ToJsonString();
        int writes = 0;
        bool write_ok = false;
        eb::OpenAiProfilePromptContext ctx;
        ctx.config = &absent;
        ctx.profile_name = "R2 Profile";
        ctx.confirm_overwrite = [](int) { return true; };
        ctx.save_config = [&](AppConfig& cfg) {
            ++writes;
            return write_ok && cfg.SaveToFile(r2_path);
        };
        SystemPromptScopeState seed;
        seed.mode = SystemPromptMode::Custom;
        seed.text = "Profile draft";
        seed.touched = true;
        bool applied = false;
        SystemPromptScopeState out_state;
        HWND dlg = eb::CreateOpenAiProfilePromptEditorForTest(
            L"R2-01", seed, &out_state, &applied, message_parent, ctx);
        TEST_CHECK(dlg != nullptr,
                   "R2-01: the profile editor opens on the absent-bank fixture");
        if (dlg != nullptr) {
            Sp5SelectMode(dlg, SystemPromptMode::Custom);
            Sp5EditText(dlg, L"first save");
            Sp5SelectPresetSlot(dlg, 0);
            Sp5Command(dlg, eb::kIdSpPresetSave);
            TEST_CHECK(writes == 1 &&
                           !absent.system_prompt_presets_set &&
                           !absent.system_prompt_presets[0].occupied &&
                           absent.ToJsonString() == baseline,
                       "R2-01: a failed first save restores the untouched flag and full byte "
                       "identity on the profile editor");
            SystemPromptScopeState unrelated;
            unrelated.mode = SystemPromptMode::Custom;
            unrelated.text = "unrelated {source}";
            unrelated.touched = true;
            absent.SetCommonSystemPrompt(unrelated);
            write_ok = true;
            TEST_CHECK(absent.SaveToFile(r2_path),
                       "R2-01: the next unrelated save succeeds");
            std::ifstream unrelated_in(r2_path, std::ios::binary);
            const std::string unrelated_bytes(
                (std::istreambuf_iterator<char>(unrelated_in)),
                std::istreambuf_iterator<char>());
            unrelated_in.close();
            TEST_CHECK(unrelated_bytes.find("system_prompt_presets") == std::string::npos,
                       "R2-01: the unrelated save emits no preset key on the profile surface");
        }
        eb::CloseOpenAiProfilePromptEditorForTest();
    }

    // ---- (B) R2-03: the malformed container stays closed -----------------
    {
        const std::string malformed =
            "{\"system_prompt_presets\":[{\"name\":\"1\",\"text\":\"a\"},"
            "{\"name\":\"2\",\"text\":\"b\"},{\"name\":\"3\",\"text\":\"c\"},"
            "{\"name\":\"4\",\"text\":\"d\"}]}";
        AppConfig p_cfg;
        TEST_CHECK(p_cfg.FromJsonString(malformed) && p_cfg.HasInvalidSystemPromptPresets() &&
                       p_cfg.system_prompt_presets_invalid,
                   "R2-03: the profile fixture has a malformed preset container");
        {
            std::ofstream out(r2_path, std::ios::binary | std::ios::trunc);
            out << malformed;
        }
        int writes = 0;
        bool write_ok = true;
        eb::OpenAiProfilePromptContext ctx;
        ctx.config = &p_cfg;
        ctx.profile_name = "R2-03 Profile";
        ctx.confirm_overwrite = [](int) { return true; };
        ctx.save_config = [&](AppConfig& cfg) {
            ++writes;
            return write_ok && cfg.SaveToFile(r2_path);
        };
        SystemPromptScopeState seed;
        bool applied = false;
        SystemPromptScopeState out_state;
        HWND dlg = eb::CreateOpenAiProfilePromptEditorForTest(
            L"R2-03", seed, &out_state, &applied, message_parent, ctx);
        TEST_CHECK(dlg != nullptr, "R2-03: the profile editor opens on the malformed fixture");
        if (dlg != nullptr) {
            Sp5SelectMode(dlg, SystemPromptMode::Custom);
            Sp5EditText(dlg, L"b2");
            write_ok = false;
            Sp5SelectPresetSlot(dlg, 1);
            Sp5Command(dlg, eb::kIdSpPresetSave);
            const bool gate_stays_closed =
                p_cfg.HasInvalidSystemPromptPresets() && !p_cfg.SaveToFile(r2_path);
            std::ifstream fail_in(r2_path, std::ios::binary);
            const std::string fail_bytes((std::istreambuf_iterator<char>(fail_in)),
                                         std::istreambuf_iterator<char>());
            fail_in.close();
            TEST_CHECK(writes == 1 &&
                           p_cfg.system_prompt_presets_invalid &&
                           p_cfg.system_prompt_presets[1].text == "b" &&
                           gate_stays_closed &&
                           fail_bytes == malformed,
                       "R2-03/R3-05: a failed profile repair write restores the container flag "
                       "and keeps the gate and source bytes closed");
            write_ok = true;
            Sp5Command(dlg, eb::kIdSpPresetSave);
            TEST_CHECK(writes == 2 && !p_cfg.HasInvalidSystemPromptPresets() &&
                           p_cfg.system_prompt_presets[1].text == "b2" &&
                           p_cfg.SaveToFile(r2_path),
                       "R2-03: a successful explicit repair still clears the gate on the "
                       "profile editor");
        }
        eb::CloseOpenAiProfilePromptEditorForTest();

        // per-entry Invalid (container clean) stays closed across a failed write
        AppConfig entry_bad;
        TEST_CHECK(entry_bad.FromJsonString(
                       "{\"system_prompt_presets\":[{\"name\":\"a\"},"
                       "{\"name\":\"2\",\"text\":\"b\"},{\"name\":\"3\",\"text\":\"c\"}]}") &&
                       entry_bad.HasInvalidSystemPromptPresets() &&
                       !entry_bad.system_prompt_presets_invalid &&
                       entry_bad.system_prompt_presets[0].invalid,
                   "R3-01: the profile entry-damage fixture loads closed with a clean container");
        int entry_writes = 0;
        bool entry_ok = false;
        eb::OpenAiProfilePromptContext entry_ctx;
        entry_ctx.config = &entry_bad;
        entry_ctx.confirm_overwrite = [](int) { return true; };
        entry_ctx.save_config = [&](AppConfig& cfg) {
            ++entry_writes;
            return entry_ok && cfg.SaveToFile(r2_path);
        };
        bool entry_applied = false;
        SystemPromptScopeState entry_out;
        HWND entry_dlg = eb::CreateOpenAiProfilePromptEditorForTest(
            L"R2-03 entry", seed, &entry_out, &entry_applied, message_parent, entry_ctx);
        TEST_CHECK(entry_dlg != nullptr, "R2-03: the profile editor opens on the entry fixture");
        if (entry_dlg != nullptr) {
            Sp5SelectPresetSlot(entry_dlg, 0);
            TEST_CHECK(Sp5PresetSlotText(entry_dlg, 0).find(
                               I18n::Get(StringId::SystemPromptInvalidShort)) !=
                               std::wstring::npos &&
                           !::IsWindowEnabled(::GetDlgItem(entry_dlg, eb::kIdSpPresetLoad)) &&
                           ::IsWindowEnabled(::GetDlgItem(entry_dlg, eb::kIdSpPresetClear)),
                       "R3-01: invalid preset slot disables Load while keeping Clear enabled");
            Sp5Command(entry_dlg, eb::kIdSpPresetClear);
            TEST_CHECK(entry_writes == 1 &&
                           entry_bad.HasInvalidSystemPromptPresets() &&
                           !entry_bad.system_prompt_presets_invalid &&
                           entry_bad.system_prompt_presets[0].invalid &&
                           !entry_bad.SaveToFile(r2_path),
                       "R3-01: failed profile Clear on invalid slot rolls back cleanly");
            Sp5SelectMode(entry_dlg, SystemPromptMode::Custom);
            Sp5EditText(entry_dlg, L"tentative");
            Sp5SelectPresetSlot(entry_dlg, 1);
            Sp5Command(entry_dlg, eb::kIdSpPresetSave);
            TEST_CHECK(entry_writes == 2 &&
                           entry_bad.HasInvalidSystemPromptPresets() &&
                           !entry_bad.system_prompt_presets_invalid &&
                           entry_bad.system_prompt_presets[0].invalid &&
                           entry_bad.system_prompt_presets[1].text == "b" &&
                           entry_bad.system_prompt_presets[2].text == "c" &&
                           !entry_bad.SaveToFile(r2_path),
                       "R3-01: failed profile Save restores bytes and keeps the clean container "
                       "while per-entry Invalid stays closed");
            Sp5Command(entry_dlg, eb::kIdSpPresetClear);
            TEST_CHECK(entry_writes == 3 &&
                           entry_bad.HasInvalidSystemPromptPresets() &&
                           !entry_bad.system_prompt_presets_invalid &&
                           entry_bad.system_prompt_presets[1].occupied &&
                           entry_bad.system_prompt_presets[1].text == "b" &&
                           !entry_bad.SaveToFile(r2_path),
                       "R3-01: failed profile Clear restores the exact container-clean snapshot");
            entry_ok = true;
            Sp5SelectPresetSlot(entry_dlg, 0);
            Sp5Command(entry_dlg, eb::kIdSpPresetSave);
            TEST_CHECK(entry_writes == 4 &&
                           !entry_bad.system_prompt_presets_invalid &&
                           !entry_bad.system_prompt_presets[0].invalid &&
                           !entry_bad.HasInvalidSystemPromptPresets() &&
                           entry_bad.SaveToFile(r2_path),
                       "R3-05: explicit damaged-slot repair still reopens the profile save gate");
        }
        eb::CloseOpenAiProfilePromptEditorForTest();
    }

    // ---- (C) R2-08: owned empty config never pairs with a caller writer ---
    {
        int orphan_writes = 0;
        eb::OpenAiProfilePromptContext orphan;
        orphan.profile_name = "R2-08 Profile";
        orphan.save_config = [&](AppConfig&) {
            ++orphan_writes;
            return true;
        };
        SystemPromptScopeState seed;
        bool applied = false;
        SystemPromptScopeState out_state;
        HWND dlg = eb::CreateOpenAiProfilePromptEditorForTest(
            L"R2-08", seed, &out_state, &applied, message_parent, orphan);
        TEST_CHECK(dlg != nullptr,
                   "R2-08: the editor still opens view-only without a live config");
        if (dlg != nullptr) {
            Sp5SelectMode(dlg, SystemPromptMode::Custom);
            Sp5EditText(dlg, L"orphan");
            Sp5SelectPresetSlot(dlg, 0);
            Sp5Command(dlg, eb::kIdSpPresetSave);
            TEST_CHECK(orphan_writes == 0 &&
                           Sp3bCtrlText(dlg, eb::kIdSpStatus) ==
                               Sp5Token(StringId::SystemPromptPresetSaveFailed, L"{n}", L"1"),
                       "R2-08: no writer runs without a non-null live config (fail closed)");
            Sp5Command(dlg, eb::kIdSpPresetClear);
            TEST_CHECK(orphan_writes == 0,
                       "R2-08: Clear never invokes the orphaned caller writer either");
        }
        eb::CloseOpenAiProfilePromptEditorForTest();
    }

    // ---- (D) R2-10: negative/>2 slots are safe no-ops ---------------------
    {
        AppConfig live;
        TEST_CHECK(live.SetSystemPromptPreset(0, SystemPromptPresetEntry{"one", "alpha"}),
                   "R2-10: the slot-guard fixture seeds slot 1");
        const std::string before_doc = live.ToJsonString();
        int writes = 0;
        eb::OpenAiProfilePromptContext ctx;
        ctx.config = &live;
        ctx.profile_name = "R2-10 Profile";
        ctx.confirm_overwrite = [](int) { return true; };
        ctx.save_config = [&](AppConfig& cfg) {
            ++writes;
            return cfg.SaveToFile(r2_path);
        };
        SystemPromptScopeState seed;
        bool applied = false;
        SystemPromptScopeState out_state;
        HWND dlg = eb::CreateOpenAiProfilePromptEditorForTest(
            L"R2-10", seed, &out_state, &applied, message_parent, ctx);
        TEST_CHECK(dlg != nullptr, "R2-10: the profile editor opens on the slot-guard fixture");
        if (dlg != nullptr) {
            Sp5SelectMode(dlg, SystemPromptMode::Custom);
            Sp5EditText(dlg, L"guard probe");
            const int bad_slots[] = {-1, 3, 9, 1000000};
            for (int bad : bad_slots) {
                eb::SpPromptPresetSlotVerbForTest(dlg, 0, bad);
                eb::SpPromptPresetSlotVerbForTest(dlg, 1, bad);
                eb::SpPromptPresetSlotVerbForTest(dlg, 2, bad);
            }
            TEST_CHECK(writes == 0 &&
                           live.ToJsonString() == before_doc &&
                           Sp3bCtrlText(dlg, eb::kIdSpEdit) == L"guard probe",
                       "R2-10: out-of-range Load/Save/Clear are safe no-ops (no writer call, "
                       "no mutation, no draft change)");
            Sp5SelectPresetSlot(dlg, 0);
            Sp5Command(dlg, eb::kIdSpPresetSave);
            TEST_CHECK(writes == 1 && live.system_prompt_presets[0].text == "guard probe",
                       "R2-10: the guarded handlers keep working for valid slots");
        }
        eb::CloseOpenAiProfilePromptEditorForTest();
    }

    if (message_parent != nullptr) ::DestroyWindow(message_parent);
    std::error_code ec;
    std::filesystem::remove(r2_path, ec);
    I18n::SetLocale(UiLocale::English);
    if (g_failed_count == failures_before) {
        std::cout << "[PASS] 261205_0002 fix round 2 R2-01/03/08/10 passed." << std::endl;
    } else {
        std::cout << "[FAIL] 261205_0002 fix round 2 R2-01/03/08/10: "
                  << (g_failed_count - failures_before) << " check(s) failed." << std::endl;
    }
}

} // namespace openai_profile_tests
