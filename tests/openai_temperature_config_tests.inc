// ---------------------------------------------------------------------------
// 261128_0001 (v0.10.11) — OpenAI opt-in temperature config suite.
// Included directly by tests/run_tests.cpp after the harness macros exist.
// Covers the config half of the safe-optional OpenAI temperature:
//   (a) compile-time defaults (send off / 0.2) and emission inside the
//       "openai" block (sticky-key round trip);
//   (b) persistence: verbs -> JSON -> reload, profile entries, and the
//       one-shot migration synthesis inheriting the active pair;
//   (c) invalid values: verb and load chokes clamp byte-identically
//       (finite -> [0,2], non-finite/junk -> default 0.2), unknown keys in
//       the block/entry are tolerated;
//   (d) thread-safe verbs under a concurrent serialising reader;
//   (e) profile semantics: each stored entry carries its own pair, the
//       active block carries the live pair, SetOpenAiConfig (dialog save)
//       does NOT clobber them.
// All documents are in-memory fixtures except one SaveToFile/LoadFromFile
// round trip staged in a unique temp file (never the real config store).
// ---------------------------------------------------------------------------

#include <cmath>
#include <limits>

void TestOpenAiTemperatureConfig() {
    std::cout << "[RUN] Testing OpenAI opt-in temperature config (261128_0001)..."
              << std::endl;
    const int failures_before = g_failed_count;

    const auto approx = [](float a, float b) { return std::fabs(a - b) < 1e-6f; };

    // ---- 1. defaults --------------------------------------------------------
    {
        AppConfig cfg;
        TEST_CHECK(!cfg.openai_send_temperature,
                   "T13: default openai_send_temperature is false (opt-in OFF)");
        TEST_CHECK(approx(cfg.openai_temperature, 0.2f),
                   "T13: default openai_temperature is 0.2");
        TEST_CHECK(cfg.GetOpenAiSendTemperature() == false &&
                       approx(cfg.GetOpenAiTemperature(), 0.2f),
                   "T13: the locked getters read the same defaults");

        OpenAiProfile profile;
        TEST_CHECK(!profile.send_temperature && approx(profile.temperature, 0.2f),
                   "T13: a fresh profile entry defaults to the same pair");

        // Emission: both keys ride the ALWAYS-serialized openai block, in
        // order, after http_consent_origin and before the block close.
        const std::string json = cfg.ToJsonString();
        const std::size_t block_at = json.find("\"openai\": {");
        const std::size_t origin_at = json.find("\"http_consent_origin\"");
        const std::size_t send_at = json.find("\"send_temperature\": false");
        const std::size_t temp_at = json.find("\"temperature\": 0.2");
        TEST_CHECK(block_at != std::string::npos && origin_at != std::string::npos &&
                       send_at != std::string::npos && temp_at != std::string::npos &&
                       block_at < origin_at && origin_at < send_at && send_at < temp_at,
                   "T13: the writer emits send_temperature + temperature inside the openai "
                   "block, after http_consent_origin");
        // The temperature key must be the BLOCK's, not the top-level sampler
        // key: the top-level one is emitted much later (after repetition_penalty).
        const std::size_t sampler_temp_at = json.find("\"temperature\": 0,");
        TEST_CHECK(sampler_temp_at != std::string::npos && temp_at < sampler_temp_at,
                   "T13: the block temperature precedes the top-level sampler temperature");

        // Unknown-key tolerance: a block carrying extra keys still parses and
        // the defaults still apply for absent pair keys.
        AppConfig tolerated;
        TEST_CHECK(tolerated.FromJsonString(
                       "{\"openai\": {\"base_url\": \"https://api.openai.com\", "
                       "\"future_key\": 42, \"model\": \"gpt-4o-mini\"}}") &&
                       !tolerated.openai_send_temperature &&
                       approx(tolerated.openai_temperature, 0.2f) &&
                       tolerated.openai.model == "gpt-4o-mini",
                   "T13: unknown keys inside the openai block are tolerated; absent pair "
                   "keys keep the defaults");
    }

    // ---- 2. persistence: verbs -> JSON -> reload ----------------------------
    {
        AppConfig cfg;
        cfg.SetOpenAiSendTemperature(true);
        cfg.SetOpenAiTemperature(1.5f);
        TEST_CHECK(cfg.GetOpenAiSendTemperature() && approx(cfg.GetOpenAiTemperature(), 1.5f),
                   "T13: the locked verbs write what they read back");

        AppConfig reloaded;
        TEST_CHECK(reloaded.FromJsonString(cfg.ToJsonString()),
                   "T13: a config carrying the pair parses back");
        TEST_CHECK(reloaded.openai_send_temperature &&
                       approx(reloaded.openai_temperature, 1.5f),
                   "T13: the pair round-trips through ToJsonString/FromJsonString");
        TEST_CHECK(reloaded.ToJsonString() == cfg.ToJsonString(),
                   "T13: the pair's emission is idempotent (second save byte-identical)");

        // Verb clamp mirrors the load choke (SetSamplingParams contract):
        // verb-written out-of-range value survives save/load already clamped.
        AppConfig clamped;
        clamped.SetOpenAiTemperature(7.5f);
        TEST_CHECK(approx(clamped.GetOpenAiTemperature(), 2.0f),
                   "T13: SetOpenAiTemperature saturates above 2 to 2");
        AppConfig clamped_re;
        TEST_CHECK(clamped_re.FromJsonString(clamped.ToJsonString()) &&
                       approx(clamped_re.openai_temperature, 2.0f),
                   "T13: a verb-clamped value survives the round trip unchanged");

        // File round trip through SaveToFile/LoadFromFile (unique temp file).
        const std::filesystem::path temp_file =
            std::filesystem::temp_directory_path() /
            (L"emebala_openai_temp_cfg_" + std::to_wstring(::GetCurrentProcessId()) + L".json");
        std::error_code ec;
        std::filesystem::remove(temp_file, ec); // stale fixture from a prior run
        AppConfig disk;
        disk.SetOpenAiSendTemperature(true);
        disk.SetOpenAiTemperature(0.7f);
        TEST_CHECK(disk.SaveToFile(temp_file), "T13: SaveToFile persists the pair");
        AppConfig disk_re;
        TEST_CHECK(disk_re.LoadFromFile(temp_file) && disk_re.openai_send_temperature &&
                       approx(disk_re.openai_temperature, 0.7f),
                   "T13: LoadFromFile restores the pair from disk");
        std::filesystem::remove(temp_file, ec);
    }

    // ---- 3. invalid values: both chokes clamp byte-identically --------------
    {
        // Verb side.
        AppConfig verb;
        verb.SetOpenAiTemperature(std::numeric_limits<float>::quiet_NaN());
        TEST_CHECK(approx(verb.GetOpenAiTemperature(), 0.2f),
                   "T13: verb NaN falls back to the 0.2 default");
        verb.SetOpenAiTemperature(std::numeric_limits<float>::infinity());
        TEST_CHECK(approx(verb.GetOpenAiTemperature(), 0.2f),
                   "T13: verb +Inf falls back to the 0.2 default");
        verb.SetOpenAiTemperature(-0.5f);
        TEST_CHECK(approx(verb.GetOpenAiTemperature(), 0.0f),
                   "T13: verb negative clamps to 0 (finite [0,2] clamp)");
        verb.SetOpenAiTemperature(3.0f);
        TEST_CHECK(approx(verb.GetOpenAiTemperature(), 2.0f),
                   "T13: verb 3.0 clamps to 2");
        verb.SetOpenAiTemperature(0.0f);
        TEST_CHECK(approx(verb.GetOpenAiTemperature(), 0.0f),
                   "T13: verb 0 stays meaningful (not confused with the default)");
        verb.SetOpenAiSendTemperature(true);
        verb.SetOpenAiSendTemperature(false);
        TEST_CHECK(verb.GetOpenAiSendTemperature() == false,
                   "T13: SetOpenAiSendTemperature overwrites");

        // Load side (quoted "nan"/"inf" strings parse via stof, the SEC-B class).
        AppConfig load;
        TEST_CHECK(load.FromJsonString(
                       "{\"openai\": {\"temperature\": \"nan\", \"send_temperature\": true}}"),
                   "T13: a block with a quoted-nan temperature parses");
        TEST_CHECK(approx(load.openai_temperature, 0.2f) && load.openai_send_temperature,
                   "T13: load NaN falls back to 0.2; the bool half is independent");

        AppConfig inf;
        TEST_CHECK(inf.FromJsonString("{\"openai\": {\"temperature\": \"inf\"}}") &&
                       approx(inf.openai_temperature, 0.2f),
                   "T13: load +Inf falls back to 0.2");

        AppConfig neg;
        TEST_CHECK(neg.FromJsonString("{\"openai\": {\"temperature\": -1}}") &&
                       approx(neg.openai_temperature, 0.0f),
                   "T13: load -1 clamps to 0");

        AppConfig big;
        TEST_CHECK(big.FromJsonString("{\"openai\": {\"temperature\": 99}}") &&
                       approx(big.openai_temperature, 2.0f),
                   "T13: load 99 clamps to 2");

        AppConfig junk;
        TEST_CHECK(junk.FromJsonString("{\"openai\": {\"temperature\": \"junk\"}}") &&
                       approx(junk.openai_temperature, 0.2f),
                   "T13: an unparseable temperature keeps the 0.2 default");

        AppConfig bool_junk;
        TEST_CHECK(bool_junk.FromJsonString(
                       "{\"openai\": {\"send_temperature\": \"yes\"}}") &&
                       !bool_junk.openai_send_temperature,
                   "T13: only the exact string \"true\" enables the send");

        // The pair and the TOP-LEVEL sampler temperature never collide.
        AppConfig both;
        TEST_CHECK(both.FromJsonString(
                       "{\"temperature\": 0.9, \"openai\": {\"temperature\": 1.25}}") &&
                       approx(both.temperature, 0.9f) &&
                       approx(both.openai_temperature, 1.25f),
                   "T13: top-level sampler temperature and block temperature are independent");

        // Unknown pair keys stay tolerated after the new branches exist.
        AppConfig unknown;
        TEST_CHECK(unknown.FromJsonString(
                       "{\"openai\": {\"send_temperature\": true, \"mystery\": [1,2]}}") &&
                       unknown.openai_send_temperature,
                   "T13: unknown sibling keys do not disturb the pair");
    }

    // ---- 4. profile semantics: entries carry their own pair -----------------
    {
        // A stored entry round-trips its pair.
        AppConfig cfg;
        OpenAiProfile p;
        p.name = "local / llama";
        p.cfg.base_url = "http://localhost:11434";
        p.cfg.model = "llama-3";
        p.send_temperature = true;
        p.temperature = 1.75f;
        std::vector<OpenAiProfile> library;
        library.push_back(p);
        cfg.SetOpenAiProfiles(std::move(library));

        AppConfig re;
        TEST_CHECK(re.FromJsonString(cfg.ToJsonString()) && re.openai_profiles.size() == 1,
                   "T13: a library with the pair parses back");
        TEST_CHECK(re.openai_profiles[0].send_temperature &&
                       approx(re.openai_profiles[0].temperature, 1.75f),
                   "T13: the profile entry carries its own pair across the round trip");
        TEST_CHECK(re.ToJsonString() == cfg.ToJsonString(),
                   "T13: profile-entry pair emission is idempotent");

        // A pre-261128_0001 entry (no pair keys) reads the defaults.
        AppConfig legacy;
        TEST_CHECK(legacy.FromJsonString(
                       "{\"openai_profiles\": [{\"name\": \"old\", \"base_url\": "
                       "\"https://api.openai.com\", \"model\": \"gpt-4o-mini\"}]}") &&
                       legacy.openai_profiles.size() == 1 &&
                       !legacy.openai_profiles[0].send_temperature &&
                       approx(legacy.openai_profiles[0].temperature, 0.2f),
                   "T13: a legacy entry without the pair keys keeps the defaults");

        // An entry with invalid pair values clamps through the same choke.
        AppConfig entry_bad;
        TEST_CHECK(entry_bad.FromJsonString(
                       "{\"openai_profiles\": [{\"name\": \"p\", \"temperature\": 42, "
                       "\"send_temperature\": \"true-ish\"}]}") &&
                       entry_bad.openai_profiles.size() == 1 &&
                       approx(entry_bad.openai_profiles[0].temperature, 2.0f) &&
                       !entry_bad.openai_profiles[0].send_temperature,
                   "T13: profile-entry values clamp exactly like the active block");

        // Migration synthesis: a legacy config (active block only, no library
        // key) synthesizes ONE profile that inherits the active pair.
        AppConfig mig;
        TEST_CHECK(mig.FromJsonString(
                       "{\"openai\": {\"base_url\": \"https://api.openai.com\", "
                       "\"model\": \"gpt-4o-mini\", \"send_temperature\": true, "
                       "\"temperature\": 1.1}}") &&
                       mig.openai_profiles.size() == 1,
                   "T13: the migration synthesizes a profile from the active block");
        TEST_CHECK(mig.openai_profiles[0].send_temperature &&
                       approx(mig.openai_profiles[0].temperature, 1.1f),
                   "T13: the synthesized mirror inherits the active block's pair");

        // The dialog-save verb SetOpenAiConfig replaces the identity block but
        // must NOT clobber the pair (they are separate AppConfig members).
        AppConfig live;
        live.SetOpenAiSendTemperature(true);
        live.SetOpenAiTemperature(1.4f);
        OpenAiConfig edited;
        edited.base_url = "https://api.openai.com";
        edited.model = "gpt-4o-mini";
        live.SetOpenAiConfig(edited);
        TEST_CHECK(live.openai.base_url == "https://api.openai.com" &&
                       live.GetOpenAiSendTemperature() &&
                       approx(live.GetOpenAiTemperature(), 1.4f),
                   "T13: SetOpenAiConfig (dialog save) leaves the pair untouched");
    }

    // ---- 5. thread-safe verbs under a concurrent serialising reader ---------
    {
        AppConfig cfg;
        cfg.SetOpenAiTemperature(0.7f); // prime so the reader never sees the default
        std::atomic<bool> stop{false};
        std::atomic<long long> bad_reads{0};
        std::atomic<long long> total_reads{0};
        std::atomic<long long> torn_saves{0};

        std::thread writer([&cfg, &stop]() {
            for (int i = 0; i < 20000 && !stop.load(std::memory_order_relaxed); ++i) {
                cfg.SetOpenAiTemperature((i & 1) ? 1.4f : 0.7f);
                cfg.SetOpenAiSendTemperature((i & 1) != 0);
            }
        });
        std::thread reader([&cfg, &stop, &bad_reads, &total_reads, &torn_saves, &approx]() {
            while (!stop.load(std::memory_order_relaxed)) {
                const float t = cfg.GetOpenAiTemperature();
                total_reads.fetch_add(1, std::memory_order_relaxed);
                if (!(approx(t, 0.7f) || approx(t, 1.4f))) {
                    bad_reads.fetch_add(1, std::memory_order_relaxed);
                }
                // A save-shaped read must always see a coherent pair: one of
                // the two written temperatures with a parseable bool half.
                const std::string json = cfg.ToJsonString();
                const bool has_send =
                    json.find("\"send_temperature\": true") != std::string::npos ||
                    json.find("\"send_temperature\": false") != std::string::npos;
                const bool has_temp =
                    json.find("\"temperature\": 1.4") != std::string::npos ||
                    json.find("\"temperature\": 0.7") != std::string::npos;
                if (!has_send || !has_temp) {
                    torn_saves.fetch_add(1, std::memory_order_relaxed);
                }
            }
        });
        writer.join();
        stop.store(true, std::memory_order_relaxed);
        reader.join();

        TEST_CHECK(total_reads.load() > 0, "T13: the concurrent reader actually ran");
        TEST_CHECK(bad_reads.load() == 0,
                   "T13: zero illegal temperature reads under concurrent locked writes");
        TEST_CHECK(torn_saves.load() == 0,
                   "T13: every concurrent serialisation carried a coherent pair");

        // Last write wins and is visible through the locked getters.
        cfg.SetOpenAiTemperature(1.25f);
        cfg.SetOpenAiSendTemperature(true);
        TEST_CHECK(approx(cfg.GetOpenAiTemperature(), 1.25f) &&
                       cfg.GetOpenAiSendTemperature(),
                   "T13: the last locked write wins");
    }

    // ---- 6. source pins (the locked-verb + choke discipline) ----------------
    {
        const std::filesystem::path config_hpp = ResolveRepoFile(L"src\\config.hpp");
        const std::filesystem::path config_cpp = ResolveRepoFile(L"src\\config.cpp");
        const std::filesystem::path config_storage = ResolveRepoFile(L"src\\config_storage.cpp");
        std::string hpp_src, cpp_src, storage_src;
        auto read_src = [](const std::filesystem::path& p, std::string& out) {
            std::ifstream in(p, std::ios::binary);
            if (!in) return false;
            out.assign((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
            return !out.empty();
        };
        const bool hpp_ok = !config_hpp.empty() && read_src(config_hpp, hpp_src);
        const bool cpp_ok = !config_cpp.empty() && read_src(config_cpp, cpp_src);
        const bool storage_ok = !config_storage.empty() && read_src(config_storage, storage_src);
        TEST_CHECK(hpp_ok && cpp_ok && storage_ok,
                   "T13: src/config.hpp + src/config.cpp + src/config_storage.cpp resolve for the source pins");
        if (hpp_ok) {
            TEST_CHECK(hpp_src.find("void SetOpenAiSendTemperature(bool enabled);") !=
                               std::string::npos &&
                           hpp_src.find("void SetOpenAiTemperature(float value);") !=
                               std::string::npos &&
                           hpp_src.find("bool GetOpenAiSendTemperature() const;") !=
                               std::string::npos &&
                           hpp_src.find("float GetOpenAiTemperature() const;") !=
                               std::string::npos,
                       "T13: the four locked verbs are declared on AppConfig");
            TEST_CHECK(hpp_src.find("bool openai_send_temperature = false;") !=
                           std::string::npos &&
                           hpp_src.find("float openai_temperature = 0.2f;") !=
                               std::string::npos,
                       "T13: the members carry the shipped defaults");
        }
        if (cpp_ok && storage_ok) {
            TEST_CHECK(cpp_src.find("float ClampOpenAiTemperature(float value)") !=
                           std::string::npos &&
                           storage_src.find("ParseOpenAiTemperatureControls") != std::string::npos,
                       "T13: the shared clamp and the block parser exist");
            TEST_CHECK(storage_src.find("openai_send_temperature = temperature_controls.") !=
                           std::string::npos,
                       "T13: the load path assigns through the raw-block parser");
            TEST_CHECK(storage_src.find("synthesized.send_temperature = openai_send_temperature;") !=
                           std::string::npos,
                       "T13: the migration synthesis inherits the pair");
            // The fix-E whole-block invariant must survive this unit: exactly
            // one `openai = ` in config.cpp, the locked verb's move-in.
            std::size_t openai_assign = 0;
            for (std::size_t at = cpp_src.find("openai = "); at != std::string::npos;
                 at = cpp_src.find("openai = ", at + 1)) {
                ++openai_assign;
            }
            TEST_CHECK(openai_assign == 1,
                       "T13: still exactly one `openai = ` whole-block writer (fix-E)");
        }
    }

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] 261128_0001 OpenAI opt-in temperature config passed."
                  << std::endl;
    } else {
        std::cout << "[FAIL] 261128_0001 OpenAI opt-in temperature config: "
                  << (g_failed_count - failures_before) << " check(s) failed." << std::endl;
    }
}
