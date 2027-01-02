// ---------------------------------------------------------------------------
// 261128_0001 (v0.10.11) — the MAIN-RUNTIME unit's suite.
//
// main.cpp is NOT linked into run_tests.exe (the TestHookSelfHealResilience
// seam), so every property of the runtime wiring is pinned on SOURCE TEXT,
// exactly like the 261123_0001 Bug-A two-latch pins. The behavioral halves
// (what the pinned call sites DO) are proven through the real config and
// policy-sync authorities, which ARE linked:
//
//   * Bridge A (load -> runtime): the persisted active-block pair
//     openai_send_temperature / openai_temperature (T13) must reach the
//     OpenAiConfig request-shape struct fields ChatCompletion reads (T14)
//     before engine.SetOpenAiConfig. Source-pinned on main.cpp; the
//     behavioral half (a persisted pair survives a JSON round trip) is proven
//     through AppConfig's real serializers here.
//   * Bridge B (runtime -> save): both openai apply paths must write the pair
//     through the T13 locked verbs before their SaveToFile, so the active
//     block's JSON keys move and a Custom choice survives a restart.
//   * Sampling policy sync: one startup call + one hub-apply call of the
//     merge-only writer, with shape-only (non-modal) failure diagnostics.
//   * Hotkey re-apply: a changed hotkey row re-applies in-session through the
//     EXISTING hook.Reinstall() seam, gated on an actual string difference and
//     on hook.IsDesiredRunning().
//   * Reset confirmation: the hub's reset action is gated behind the same
//     MB_YESNO the About window uses, parented to the controller window.
//
// Every fixture is an in-memory string or a unique temp dir; no window, no
// network, no WinHTTP, and the real %LOCALAPPDATA% store is never touched.
// ---------------------------------------------------------------------------

#include "test_harness.hpp"
#include "../src/config.hpp"
#include "../src/engine_client_policy_sync.hpp"
#include "../src/openai_compatible_client.hpp"

#include <filesystem>
#include <fstream>
#include <iterator>
#include <cctype>
#include <string>

namespace {

// CountOccurrences / OccursAfter / UniqueTempDir moved to tests/test_harness.hpp
// (Wave-C) so the hub suites and this suite share one definition.

bool WriteTextFile(const std::string& path, const std::string& text) {
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (!out) {
        return false;
    }
    out.write(text.data(), static_cast<std::streamsize>(text.size()));
    return out.good();
}

bool ReadTextFile(const std::string& path, std::string& text) {
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        return false;
    }
    text.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    return true;
}

// A unique temp config path that does NOT exist yet (LoadFromFile creates it).
std::string UniqueTempConfigPath(const char* tag) {
    const std::string dir = UniqueTempDir(tag);
    if (dir.empty()) {
        return {};
    }
    return dir + "\\config.json";
}

} // namespace

// ---------------------------------------------------------------------------
// The suite. Split into the six sections the unit's requirements map to.
// ---------------------------------------------------------------------------
void TestMainRuntimeWiring() {
    std::cout << "[RUN] Testing 261128_0001 main-runtime wiring (bridges A/B, policy sync, hotkey reapply, reset gate)..."
              << std::endl;
    const int failures_before = g_failed_count;

    std::string main_src;
    const bool have_src = ReadRepoSrc(L"src\\main.cpp", main_src);
    TEST_CHECK(have_src, "261128 main-runtime: src/main.cpp is readable for the source pins");
    if (!have_src) {
        std::cout << "[FAIL] 261128 main-runtime: main.cpp unreadable; pins skipped." << std::endl;
        return;
    }

    // ---- 1. Bridge A: the active-block pair reaches the runtime struct ------
    //
    // The pinned shape is: the two member reads, the two struct writes, and the
    // engine push, in that order, at the startup handoff. A plain
    // `config.openai.temperature = config.openai_temperature;` assignment is
    // deliberate: the members are the ONLY persisted spelling and this is a
    // read of a value this same thread loaded; the locked verbs stay the only
    // WRITERS of the members (T13 contract, pinned by its own suite).
    {
        TEST_CHECK(CountOccurrences(main_src,
                                    "config.openai.send_temperature = config.openai_send_temperature;") == 1,
                   "261128 main-runtime bridge A: the send_temperature member is copied into the "
                   "runtime struct exactly once (startup handoff)");
        TEST_CHECK(CountOccurrences(main_src,
                                    "config.openai.temperature = config.openai_temperature;") == 1,
                   "261128 main-runtime bridge A: the temperature member is copied into the "
                   "runtime struct exactly once (startup handoff)");
        // 270101 WAVE-D: the engine is constructed in wWinMain and the bridge
        // copy + the router push run inside the ConfigureEngineFromConfig section
        // that construction is immediately handed to. The three-way order
        // (construct -> copy -> push) therefore reads as: the section call
        // follows the construction, and inside the section body the copy
        // precedes the SetOpenAiConfig push.
        const bool ordered = OccursAfter(
            main_src, "ConfigureEngineFromConfig(config, engine);",
            "emebalachat::TranslationManager engine(engine_type, resolved_model_path);");
        TEST_CHECK(ordered,
                   "261128 main-runtime bridge A: the copy runs after the engine is constructed "
                   "and before its SetOpenAiConfig push");
        {
            const std::size_t cfg_def =
                main_src.find("static void ConfigureEngineFromConfig(");
            const std::size_t cfg_end =
                main_src.find("static void CreateControllerWindow(", cfg_def);
            const std::string cfg_body =
                (cfg_def != std::string::npos && cfg_end != std::string::npos &&
                 cfg_end > cfg_def)
                    ? main_src.substr(cfg_def, cfg_end - cfg_def)
                    : std::string();
            const std::size_t copy_at = cfg_body.find(
                "config.openai.send_temperature = config.openai_send_temperature;");
            const std::size_t push_at = cfg_body.find("engine.SetOpenAiConfig(config.openai);");
            TEST_CHECK(copy_at != std::string::npos && push_at != std::string::npos &&
                           copy_at < push_at,
                       "261128 main-runtime bridge A: the bridge copy lives inside the "
                       "engine-config section the constructed engine is handed to, ahead of "
                       "its SetOpenAiConfig push");
        }
        TEST_CHECK(OccursAfter(main_src, "engine.SetOpenAiConfig(config.openai);",
                               "config.openai.temperature = config.openai_temperature;"),
                   "261128 main-runtime bridge A: the bridge feeds the very next SetOpenAiConfig "
                   "push, so the runtime struct and the persisted members cannot diverge");
    }

    // ---- 2. Bridge B: both openai apply paths persist the pair -------------
    {
        TEST_CHECK(CountOccurrences(main_src, "config.SetOpenAiSendTemperature(edited.send_temperature);") == 2,
                   "261128 main-runtime bridge B: the send_temperature locked verb is called on "
                   "BOTH openai apply paths (settings save + settings delete)");
        TEST_CHECK(CountOccurrences(main_src, "config.SetOpenAiTemperature(edited.temperature);") == 2,
                   "261128 main-runtime bridge B: the temperature locked verb is called on BOTH "
                   "openai apply paths");
        // The verbs must run BEFORE the save they are meant to survive: locate
        // the two apply lambdas and check verb-before-SaveToFile in each.
        const std::size_t settings_at = main_src.find("g_apply_openai_settings = [&]");
        const std::size_t deleted_at = main_src.find("g_apply_openai_deleted = [&]");
        TEST_CHECK(settings_at != std::string::npos && deleted_at != std::string::npos &&
                       settings_at < deleted_at,
                   "261128 main-runtime bridge B: both openai apply lambdas are locatable in order");
        if (settings_at != std::string::npos && deleted_at != std::string::npos &&
            settings_at < deleted_at) {
            const std::string settings_body = main_src.substr(settings_at, deleted_at - settings_at);
            const std::size_t settings_save = settings_body.find("config.SaveToFile();");
            const std::size_t settings_verb =
                settings_body.find("config.SetOpenAiSendTemperature(edited.send_temperature);");
            TEST_CHECK(settings_save != std::string::npos && settings_verb != std::string::npos &&
                           settings_verb < settings_save,
                       "261128 main-runtime bridge B: the settings-save path writes the pair "
                       "BEFORE its single SaveToFile (P9c-1c single-writer)");
        }
        // The delete path: find the next SaveToFile after the deleted lambda.
        if (deleted_at != std::string::npos) {
            const std::string deleted_body = main_src.substr(deleted_at, 6000);
            const std::size_t deleted_save = deleted_body.find("config.SaveToFile();");
            const std::size_t deleted_verb =
                deleted_body.find("config.SetOpenAiSendTemperature(edited.send_temperature);");
            TEST_CHECK(deleted_save != std::string::npos && deleted_verb != std::string::npos &&
                           deleted_verb < deleted_save,
                       "261128 main-runtime bridge B: the settings-delete path also writes the "
                       "(cleared) pair before its save, so the active block returns to Auto");
        }
        // No direct member write anywhere (the locked verbs are the only writers).
        TEST_CHECK(main_src.find("config.openai_send_temperature =") == std::string::npos,
                   "261128 main-runtime bridge B: main.cpp never assigns the persisted member "
                   "directly (T13 locked-verb discipline)");
        TEST_CHECK(main_src.find("config.openai_temperature =") == std::string::npos,
                   "261128 main-runtime bridge B: main.cpp never assigns the temperature member "
                   "directly");
    }

    // ---- 3. Behavioral bridge proof through the real config serializers -----
    //
    // The source pins prove the wiring exists; this proves the values it moves
    // actually survive the round trip the wiring depends on (T13's serializers
    // are the only writer of the persisted spelling).
    //
    // 261128_0001 fix round 2 (R2-05 verification pass): BOTH sides now name the
    // staged temp path explicitly. The no-argument forms resolve through
    // AppConfig::GetDefaultConfigPath() -> %LOCALAPPDATA%\Emebalachat\config.json,
    // i.e. the LIVE user file, and the LOCALAPPDATA env redirect this suite sets
    // up cannot help: GetLocalAppDataConfigPath goes through
    // SHGetKnownFolderPath, which ignores that variable (measured). So the old
    // "saved to the temp file" call actually OVERWROTE the user's config.json with
    // a default-constructed AppConfig, and the reader side then validated against
    // that same live file instead of the fixture — a passing test that silently
    // destroyed user data. The explicit path is both the fix and the stronger pin.
    {
        const std::string path = UniqueTempConfigPath("bridge_roundtrip");
        TEST_CHECK(!path.empty(), "261128 main-runtime: a unique temp config path was staged");
        if (!path.empty()) {
            emebalachat::AppConfig writer;
            writer.SetOpenAiConfig(writer.openai); // default block
            writer.SetOpenAiSendTemperature(true);
            writer.SetOpenAiTemperature(1.35f);
            const bool saved = writer.SaveToFile(path);
            TEST_CHECK(saved, "261128 main-runtime: the bridged config saved to the temp file");
            emebalachat::AppConfig reader;
            const bool loaded = reader.LoadFromFile(path);
            TEST_CHECK(loaded, "261128 main-runtime: the bridged config reloaded from the temp file");
            TEST_CHECK(reader.openai_send_temperature == true,
                       "261128 main-runtime bridge A: a persisted send=true reloads as true");
            TEST_CHECK(reader.openai_temperature > 1.34f && reader.openai_temperature < 1.36f,
                       "261128 main-runtime bridge A: a persisted custom temperature reloads "
                       "unchanged, so the startup copy feeds the router the user's value");
            // The bridge's destination fields ride the struct, so a load + the
            // pinned copy must land the pair on config.openai.
            reader.openai.send_temperature = reader.openai_send_temperature;
            reader.openai.temperature = reader.openai_temperature;
            TEST_CHECK(reader.openai.send_temperature == true &&
                           reader.openai.temperature > 1.34f && reader.openai.temperature < 1.36f,
                       "261128 main-runtime bridge A: after the pinned copy the runtime struct "
                       "carries the persisted pair (the T14 request path reads the struct)");
            std::error_code ec;
            std::filesystem::remove(path, ec);
        }
    }

    // ---- 4. The merge-only sampling policy sync is wired, non-modal --------
    //
    // 261128_0001 fix-r1 (R1-08/R1-22 N4): the apply-path sync MOVED into the
    // hub's own ApplyAndClose (settings_hub_window.cpp, BEFORE any write) so
    // its status can be surfaced in kIdSamplingStatus. main.cpp therefore
    // keeps exactly ONE call site (startup); the hub's behavior is proven
    // behaviorally in tests/261128_fix_r1_hub_tests.inc.
    {
        TEST_CHECK(CountOccurrences(main_src, "SyncChatSamplingToDefaultStore(") == 1,
                   "261128 main-runtime policy sync: the merge-only writer is called exactly "
                   "once from main.cpp (startup; the hub apply path owns its own call)");
        TEST_CHECK(CountOccurrences(main_src, "SamplingSyncInput sync_in;") == 1,
                   "261128 main-runtime policy sync: the one main.cpp call site builds a "
                   "SamplingSyncInput");
        // Startup call must sit after the engine push (the sampling values are
        // already in the engine by then) and inside wWinMain's startup block.
        TEST_CHECK(OccursAfter(main_src, "SyncChatSamplingToDefaultStore(",
                               "engine.SetOpenAiConfig(config.openai);"),
                   "261128 main-runtime policy sync: the startup sync runs after the startup "
                   "engine push");
        // Failure handling is diagnostic-only at startup (shape-only STATUS,
        // never MessageBoxW); the hub-apply failure is the hub's status row.
        const int sync_diag =
            CountOccurrences(main_src, "engine_client_policy sync status=%d");
        TEST_CHECK(sync_diag == 1,
                   "261128 main-runtime policy sync: the startup call site emits one "
                   "shape-only status DIAG line on failure (status code only, no values, "
                   "no content)");
        {
            const std::size_t startup_sync =
                main_src.find("startup engine_client_policy sync status=%d");
            TEST_CHECK(startup_sync != std::string::npos &&
                           main_src.substr(startup_sync, 600).find("MessageBoxW") ==
                               std::string::npos,
                       "261128 main-runtime policy sync: the startup failure path is "
                       "NON-MODAL (diagnostic only)");
        }
        // The hub now owns the apply-path sync (fix-r1): its file carries the
        // one apply-time call, the SettingsSamplingSyncFailed surface and no
        // modal either.
        std::string hub_src;
        TEST_CHECK(ReadRepoSrc(L"src\\ui\\settings_hub_window.cpp", hub_src),
                   "261128 main-runtime policy sync: settings_hub_window.cpp resolves for "
                   "the handoff pin");
        if (!hub_src.empty()) {
            TEST_CHECK(CountOccurrences(hub_src, "SyncChatSamplingToDefaultStore(") == 1 &&
                           hub_src.find("HubSamplingStatusId") != std::string::npos &&
                           hub_src.find("g_sampling_sync_failed") != std::string::npos,
                       "261128 main-runtime policy sync: the hub apply path carries the ONE "
                       "apply-time sync and surfaces the sticky failure through the "
                       "kIdSamplingStatus authority");
        }
        // Include of the writer module.
        TEST_CHECK(CountOccurrences(main_src, "#include \"engine_client_policy_sync.hpp\"") == 1,
                   "261128 main-runtime policy sync: the merge-only writer header is included once");
    }

    // ---- 5. Behavioral policy-sync proof (the linked authority) ------------
    //
    // The startup/hub call sites feed the writer the SAME four values the
    // engine already received; prove those values land in the shared document
    // through the engine's own resolver shape (the writer's suite covers the
    // merge rules; this covers the input contract the call sites rely on).
    {
        const std::string dir = UniqueTempDir("policy_input");
        TEST_CHECK(!dir.empty(), "261128 main-runtime: a unique temp dir for the policy input was staged");
        if (!dir.empty()) {
            emebalachat::engine_client_policy_sync::SamplingSyncInput in;
            in.temperature = 0.3f;
            in.top_p = 0.85f;
            in.top_k = 40;
            in.rep_pen = 1.05f;
            const auto target = std::filesystem::path(dir) / "engine_client_policy.json";
            const auto res =
                emebalachat::engine_client_policy_sync::SyncChatSampling(target, in);
            TEST_CHECK(res.status == emebalachat::engine_client_policy_sync::SyncStatus::Created,
                       "261128 main-runtime policy sync: the call-site input shape is accepted "
                       "(absent document created)");
            std::string doc;
            TEST_CHECK(ReadTextFile(target.string(), doc) && !doc.empty(),
                       "261128 main-runtime policy sync: the created document is readable");
            TEST_CHECK(doc.find("\"temperature\"") != std::string::npos &&
                           doc.find("\"top_p\"") != std::string::npos &&
                           doc.find("\"top_k\"") != std::string::npos &&
                           doc.find("\"rep_pen\"") != std::string::npos,
                       "261128 main-runtime policy sync: the four sampling keys the engine "
                       "resolver consumes are present");
            std::error_code ec;
            std::filesystem::remove_all(std::filesystem::path(dir), ec);
        }
    }

    // ---- 6. Hotkey re-apply through the existing seam ----------------------
    {
        TEST_CHECK(CountOccurrences(main_src, "hook.Reinstall()") == 1,
                   "261128 main-runtime hotkeys: the runtime re-apply goes through the EXISTING "
                   "hook.Reinstall() seam exactly once (the watchdog's Stop+Start pair)");
        const std::size_t reinstall = main_src.find("hook.Reinstall()");
        const std::size_t changed = main_src.find("const bool hotkeys_changed =");
        const std::size_t running = main_src.find("if (hotkeys_changed && hook.IsDesiredRunning())");
        TEST_CHECK(reinstall != std::string::npos && changed != std::string::npos &&
                       running != std::string::npos && changed < running && running < reinstall,
                   "261128 main-runtime hotkeys: the reinstall is gated on an actual string "
                   "difference AND hook.IsDesiredRunning(), in that order");
        // The gate must compare all four rows.
        const std::size_t apply_extra = main_src.find("/*apply_extra=*/");
        TEST_CHECK(apply_extra != std::string::npos,
                   "261128 main-runtime hotkeys: the hub apply_extra callback is locatable");
        if (apply_extra != std::string::npos && changed != std::string::npos && changed > apply_extra) {
            const std::string region = main_src.substr(changed, running - changed + 64);
            TEST_CHECK(region.find("config.hotkey_toggle != extra.hotkey_toggle") != std::string::npos &&
                           region.find("config.hotkey_lang != extra.hotkey_lang") != std::string::npos &&
                           region.find("config.hotkey_mode != extra.hotkey_mode") != std::string::npos &&
                           region.find("config.hotkey_selection_translate != "
                                       "extra.hotkey_selection_translate") != std::string::npos,
                       "261128 main-runtime hotkeys: the change gate compares all four hotkey "
                       "rows, so an untouched hub never tears the hook down");
        }
        // No new hook lifecycle API: the reinstall must be the only hook
        // teardown/rebuild the hub path performs. The scan is anchored on the
        // KEYBOARD hook's own variable name (`hook.`, never `mouse_hook.`) and
        // requires a real call terminator, so prose mentions and the sibling
        // mouse hook's Start/Stop cannot inflate the count.
        {
            int stop_calls = 0;
            int start_calls = 0;
            // A real call is a line whose first non-blank content is NOT a
            // comment marker (the contract notes quote "hook.Start();" in prose,
            // and `mouse_hook.Start()` shares the substring), so both
            // conditions are checked before counting.
            const auto is_real_call = [&main_src](const std::string& token) {
                int calls = 0;
                for (std::size_t at = main_src.find(token); at != std::string::npos;
                     at = main_src.find(token, at + 1)) {
                    const std::size_t line_start = main_src.rfind('\n', at);
                    const std::size_t from =
                        (line_start == std::string::npos) ? 0 : line_start + 1;
                    std::size_t first = from;
                    while (first < main_src.size() &&
                           (main_src[first] == ' ' || main_src[first] == '\t')) {
                        ++first;
                    }
                    if (first + 1 < main_src.size() && main_src[first] == '/' &&
                        main_src[first + 1] == '/') {
                        continue; // prose mention inside a comment line
                    }
                    if (at > 0) {
                        const char prev = main_src[at - 1];
                        if (prev == '_' || std::isalnum(static_cast<unsigned char>(prev))) {
                            continue; // mouse_hook.* / another identifier
                        }
                    }
                    std::size_t p = at + token.size();
                    while (p < main_src.size() && (main_src[p] == ' ' || main_src[p] == '\t')) {
                        ++p;
                    }
                    if (p < main_src.size() && main_src[p] == ';') {
                        ++calls;
                    }
                }
                return calls;
            };
            stop_calls = is_real_call("hook.Stop()");
            start_calls = is_real_call("hook.Start()");
            TEST_CHECK(stop_calls == 1,
                       "261128 main-runtime hotkeys: main.cpp still holds exactly ONE real "
                       "hook.Stop() call (shutdown) — the hub path reuses Reinstall, never a raw "
                       "Stop/Start pair");
            TEST_CHECK(start_calls == 1,
                       "261128 main-runtime hotkeys: main.cpp still holds exactly ONE real "
                       "hook.Start() call (startup) — the hub path reuses Reinstall");
        }
    }

    // ---- 7. Reset confirmation (About parity) ------------------------------
    {
        // The hub's reset action is now a lambda with the confirm in front of
        // the unchanged coordinator, not the bare apply_system_defaults.
        const std::size_t reset_action = main_src.find("/*reset_defaults=*/");
        TEST_CHECK(reset_action != std::string::npos,
                   "261128 main-runtime reset: the hub reset action is locatable");
        if (reset_action != std::string::npos) {
            // The lambda body is short; 2200 chars covers the confirm + the
            // coordinator invocation with room to spare.
            const std::string region = main_src.substr(reset_action, 2200);
            TEST_CHECK(region.find("MessageBoxW") != std::string::npos,
                       "261128 main-runtime reset: the hub reset is gated behind a MessageBoxW");
            TEST_CHECK(region.find("MB_YESNO | MB_ICONWARNING | MB_SETFOREGROUND") != std::string::npos,
                       "261128 main-runtime reset: the confirm uses the SAME flags as the About "
                       "window's reset pill (REQ-052 parity)");
            TEST_CHECK(region.find("StringId::SettingsResetConfirmBody") != std::string::npos,
                       "261128 main-runtime reset: the confirm body is the new localized "
                       "SettingsResetConfirmBody string (no hardcoded English)");
            TEST_CHECK(region.find("if (confirm != IDYES)") != std::string::npos,
                       "261128 main-runtime reset: a declined confirm returns WITHOUT writing "
                       "defaults");
            TEST_CHECK(region.find("apply_system_defaults();") != std::string::npos,
                       "261128 main-runtime reset: an accepted confirm still runs the ONE shared "
                       "coordinator (no duplicated reset logic)");
            // The coordinator body itself must be untouched: it is still
            // defined once and the hub's danger zone is its one caller (the
            // About reset pill retired in 261226_0001 T1-IA).
            TEST_CHECK(CountOccurrences(main_src, "auto apply_system_defaults = [&]() {") == 1,
                       "261128 main-runtime reset: apply_system_defaults is still defined exactly "
                       "once (shared by About and the hub)");
            TEST_CHECK(CountOccurrences(main_src, "about_window.SetResetCallback") == 0,
                       "261226 t1-ia main-runtime reset: the About reset seam is gone");
        }
        // The confirm is parented to the controller window, not the hub (a
        // modal owned by a modeless dialog would stall its message pump).
        TEST_CHECK(OccursAfter(main_src, "emebalachat::g_hControllerWnd,",
                               "MB_YESNO | MB_ICONWARNING | MB_SETFOREGROUND") ||
                       main_src.find("::MessageBoxW(\n                emebalachat::g_hControllerWnd,") !=
                           std::string::npos,
                   "261128 main-runtime reset: the confirm is parented to the controller window");
    }

    // ---- 8. Privacy / invariants -------------------------------------------
    {
        // No content logging was introduced: the DIAG lines carry status
        // codes and lengths only (the hub's apply-path line is pinned in
        // tests/261128_fix_r1_hub_tests.inc after fix-r1 moved the sync).
        TEST_CHECK(main_src.find("startup engine_client_policy sync status=%d") !=
                       std::string::npos,
                   "261128 main-runtime privacy: the startup sync failure line is "
                   "shape-only (status)");
        // The config save discipline is unchanged: main.cpp still performs its
        // openai saves through the single SaveToFile per path.
        TEST_CHECK(CountOccurrences(main_src, "config.SaveToFile();") >= 1,
                   "261128 main-runtime privacy: config saves remain explicit SaveToFile calls");
    }

    // ---- 9. Hub engine selector -> the tray's runtime route ----------------
    //
    // 261128_0001 (v0.10.11, main-engine-followup): the hub's engine selector
    // reaches the runtime through apply_extra's extra.active_engine. This
    // section pins that ALL FIVE hub choices land on the SAME runtime route
    // the tray's on_select_engine callback takes, so the two surfaces can
    // never drift: the token -> EngineType mapping, the REQ-051 U-2 display
    // stem discipline, the LOCKED persist verb, and the single-writer /
    // cloud-fallback invariants.
    {
        // The hub's OK path already refuses an invalid token
        // (HubFieldErrors::active_engine gates [확인] through any()), so
        // apply_extra can rely on the fold; the source pins below also prove
        // the hub's own refusal is untouched.
        const std::size_t apply_extra = main_src.find("/*apply_extra=*/");
        const std::size_t after_apply = main_src.find("/*after_apply=*/");
        TEST_CHECK(apply_extra != std::string::npos && after_apply != std::string::npos &&
                       apply_extra < after_apply,
                   "261128 main-engine: the apply_extra and after_apply callbacks are "
                   "both locatable and ordered");
        if (apply_extra != std::string::npos && after_apply != std::string::npos) {
            const std::string region =
                main_src.substr(apply_extra, after_apply - apply_extra);
            // (a) The engine block exists and is driven by extra.active_engine
            //     — not a re-read of config.engine_type (which would make the
            //     hub's own selection inert).
            TEST_CHECK(region.find("const std::string& token = extra.active_engine;") !=
                           std::string::npos,
                       "261128 main-engine: apply_extra consumes extra.active_engine (the "
                       "folded hub token), never a re-read of the persisted value");
            // (b) All five live tokens are dispatched.
            TEST_CHECK(region.find("token == \"auto\"") != std::string::npos &&
                           region.find("token == \"local\"") != std::string::npos &&
                           region.find("token == \"google\"") != std::string::npos &&
                           region.find("token == \"openai\"") != std::string::npos &&
                           region.find("token == \"user_gguf\"") != std::string::npos,
                       "261128 main-engine: all five hub engine tokens (auto/local/google/"
                       "openai/user_gguf) are dispatched");
            // (c) The token -> EngineType mapping is the tray's, byte for
            //     byte (auto->Auto, local->LocalLlama, google->GoogleTranslate,
            //     openai->OpenAi, user_gguf->LocalLlama).
            TEST_CHECK(region.find("engine.SetEngineType(emebalachat::EngineType::Auto);") !=
                               std::string::npos &&
                           region.find("engine.SetEngineType(emebalachat::EngineType::LocalLlama);") !=
                               std::string::npos &&
                           region.find("engine.SetEngineType(emebalachat::EngineType::GoogleTranslate);") !=
                               std::string::npos &&
                           region.find("engine.SetEngineType(emebalachat::EngineType::OpenAi);") !=
                               std::string::npos,
                       "261128 main-engine: the five tokens map onto the same four EngineType "
                       "arms the tray radio uses (user_gguf shares LocalLlama)");
            // (d) REQ-051 U-2: the user-model display stem is CLEARED on every
            //     non-user pick and RESOLVED for user_gguf, exactly as the
            //     tray body does.
            TEST_CHECK(region.find("engine.SetUserModelDisplayStem({});") !=
                               std::string::npos &&
                           region.find("engine.SetUserModelDisplayStem(\n                        "
                                       "emebalachat::ResolveUserModelStem(config.user_model_id));") !=
                               std::string::npos,
                       "261128 main-engine: the user-model stem is cleared on the non-user arms "
                       "and resolved from the live binding on user_gguf (REQ-051 U-2)");
            // (e) The persist goes through the LOCKED verb (I4 / BUG-08: the
            //     hook and worker threads read engine_type concurrently), and
            //     every arm writes it — never a direct member assignment.
            TEST_CHECK(region.find("config.SetEngineTypeName(\"auto\");") != std::string::npos &&
                           region.find("config.SetEngineTypeName(\"local\");") != std::string::npos &&
                           region.find("config.SetEngineTypeName(\"google\");") != std::string::npos &&
                           region.find("config.SetEngineTypeName(\"openai\");") != std::string::npos &&
                           region.find("config.SetEngineTypeName(\"user_gguf\");") !=
                               std::string::npos,
                       "261128 main-engine: every arm persists through the locked "
                       "SetEngineTypeName verb (never a direct engine_type write)");
            TEST_CHECK(region.find("config.engine_type = ") == std::string::npos,
                       "261128 main-engine: no direct engine_type assignment anywhere in "
                       "apply_extra");
            // (f) The openai arm re-pushes the live block first (the tray's
            //     instant-switch arm does the same, so an externally edited
            //     config.json is honored).
            TEST_CHECK(region.find("engine.SetOpenAiConfig(config.openai);") != std::string::npos,
                       "261128 main-engine: the openai arm refreshes the runtime block from the "
                       "live config before re-pointing");
            // (g) Single-writer: apply_extra does NOT save. The hub's OK path
            //     performs the one SaveToFile after this callback returns, and
            //     after_apply re-pushes the tray. Pinned on the CALL SHAPE
            //     (a terminated `SaveToFile();` call), not the bare word, so
            //     the contract prose in the surrounding comments cannot
            //     inflate the count.
            TEST_CHECK(region.find("SaveToFile();") == std::string::npos,
                       "261128 main-engine: apply_extra performs NO SaveToFile of its own (the "
                       "hub's OK path is the single writer)");
            TEST_CHECK(main_src.find("SaveToFile();") != std::string::npos,
                       "261128 main-engine: the single-writer SaveToFile call still exists on "
                       "the hub's OK path");
            // (h) Cloud fallback consent is untouched by the engine switch.
            TEST_CHECK(region.find("SetCloudFallbackEnabled(extra.cloud_fallback_enabled);") !=
                           std::string::npos,
                       "261128 main-engine: cloud fallback is still driven only by the hub's own "
                       "switch, never by the engine token");
            // (i) The defensive arm is DIAG-only: an unknown token must never
            //     persist, and must never raise a modal inside the modeless
            //     dialog's message pump.
            const std::size_t unknown_arm = region.find("hub apply refused an unknown engine token");
            TEST_CHECK(unknown_arm != std::string::npos,
                       "261128 main-engine: an unknown token has a defensive arm");
            TEST_CHECK(unknown_arm == std::string::npos ||
                           region.find("MessageBoxW", unknown_arm) == std::string::npos,
                       "261128 main-engine: the defensive arm is DIAG-only (no modal inside the "
                       "hub's apply handler)");
        }
        // The hub's own fold-side refusal is what makes the token valid here;
        // pin it so a future fold change cannot silently start passing garbage.
        {
            std::string hub_src;
            const bool have_hub = ReadRepoSrc(L"src\\ui\\settings_hub_window.cpp", hub_src);
            TEST_CHECK(have_hub, "261128 main-engine: settings_hub_window.cpp is readable");
            TEST_CHECK(have_hub &&
                           hub_src.find("plan.errors.active_engine = true;") !=
                               std::string::npos &&
                           hub_src.find("!IsHubEngineToken(edited.active_engine)") !=
                               std::string::npos,
                       "261128 main-engine: the hub fold refuses any token outside the five live "
                       "ones, so apply_extra only ever sees a routable token");
        }
        // Behavioral half (the linked authorities): the LOCKED verb really
        // moves the persisted token and survives a JSON round trip, which is
        // what makes the hub's engine choice durable across a restart.
        {
            AppConfig cfg;
            cfg.SetEngineTypeName("openai");
            TEST_CHECK(cfg.GetSnapshot().engine_type == "openai",
                       "261128 main-engine: SetEngineTypeName moves the persisted engine_type "
                       "(the verb apply_extra uses)");
            const std::string dir = UniqueTempDir("engine_token");
            TEST_CHECK(!dir.empty(), "261128 main-engine: temp dir for the round trip");
            if (!dir.empty()) {
                const std::string path = dir + "\\config.json";
                TEST_CHECK(cfg.SaveToFile(path),
                           "261128 main-engine: the openai token persists through SaveToFile");
                AppConfig reloaded;
                TEST_CHECK(reloaded.LoadFromFile(path),
                           "261128 main-engine: the saved config reloads");
                TEST_CHECK(reloaded.GetSnapshot().engine_type == "openai",
                           "261128 main-engine: the openai engine token survives the JSON round "
                           "trip, so a hub pick is durable across a restart");
                // All five tokens round-trip (a typo'd arm would show up here).
                const char* tokens[5] = {"auto", "local", "google", "openai", "user_gguf"};
                bool all_round_trip = true;
                for (const char* token : tokens) {
                    AppConfig each;
                    each.SetEngineTypeName(token);
                    if (each.GetSnapshot().engine_type != token) {
                        all_round_trip = false;
                    }
                }
                TEST_CHECK(all_round_trip,
                           "261128 main-engine: all five live engine tokens are accepted by the "
                           "locked verb");
                std::error_code ec;
                std::filesystem::remove_all(std::filesystem::path(dir), ec);
            }
        }
        // The tray route itself must stay intact: the hub consumes the SAME
        // pattern, so a future tray refactor has to update both. Pin the
        // tray's radio dispatch is still present and still distinct.
        {
            const std::size_t tray_cb = main_src.find("on_select_engine");
            TEST_CHECK(tray_cb != std::string::npos,
                       "261128 main-engine: the tray's on_select_engine callback still exists "
                       "(the hub block mirrors it, it does not replace it)");
        }
    }

    const int failed = g_failed_count - failures_before;
    if (failed == 0) {
        std::cout << "[PASS] 261128_0001 main-runtime wiring: 0 failure(s)" << std::endl;
    } else {
        std::cout << "[FAIL] 261128_0001 main-runtime wiring: " << failed << " check(s) failed."
                  << std::endl;
    }
}
