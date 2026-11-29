// ---------------------------------------------------------------------------
// 261128_0001 fix-r1-remaining (sampling-ui-ux v0.10.11, fix-list round 1):
// the cross-surface registration-authority / destructive-confirm /
// hotkey-reapply / hub-user_gguf suite (rows R1-09 remaining authorities,
// R1-13, R1-22 N2/N3, R1-23).
//
// Pure + source-pin only: every target here is a Win32 modal/modeless surface
// or a GUI-thread apply callback, so the behavioral half of the rows is
// proven by source pins on the landed wiring (the established seam-pin
// discipline of this runner: e.g. the req045/r4 source pins) plus one pure
// behavioral leg for the entry authority. No windows are created.
// ---------------------------------------------------------------------------

#include <string>

namespace fix_r1_remaining_tests {

// Local needle counter (the per-suite copy this cluster uses; each .inc in
// the 261128 cluster defines its own so no shared symbol is required).
std::size_t CountOccurrences(const std::string& haystack, const std::string& needle) {
    std::size_t n = 0;
    for (std::size_t p = haystack.find(needle); p != std::string::npos;
         p = haystack.find(needle, p + needle.size())) {
        ++n;
    }
    return n;
}

// ---- R1-09: the shared user-GGUF entry authority (pure) -------------------
void TestRegistrationAuthoritySeed() {
    std::cout << "[RUN] Testing 261128_0001 fix-r1-remaining R1-09 registration authority..."
              << std::endl;
    const int failures_before = g_failed_count;

    // (a) The canonical new entry carries the balanced default profile.
    {
        const engine_host_registry::ModelEntry e =
            emebalachat::modeldownloader::BuildUserGgufModelEntry("user-demo", "demo.gguf");
        TEST_CHECK(e.id == "user-demo" && e.family == "ggml-translate" &&
                       e.files.size() == 1 && e.files[0] == "demo.gguf" &&
                       e.origin == "user",
                   "R1-09: BuildUserGgufModelEntry reproduces the registration-authority "
                   "entry shape (id/family/files/origin)");
        const auto it = e.profiles.find("default");
        TEST_CHECK(it != e.profiles.end(),
                   "R1-09: a fresh user entry is seeded with a \"default\" profile");
        if (it != e.profiles.end()) {
            TEST_CHECK(it->second.name == "default" &&
                           it->second.temperature == 0.3 &&
                           it->second.top_p == 0.85 && it->second.top_k == 40 &&
                           it->second.rep_pen == 1.05,
                       "R1-09: the balanced seed is 0.3 / 0.85 / 40 / 1.05");
        }
    }

    // (b) Existing values are preserved: an entry that already carries a
    //     profile is never reseeded (the helper's preservation contract).
    {
        engine_host_registry::ModelEntry e;
        e.id = "user-old";
        engine_host_registry::SamplingProfile custom;
        custom.name = "default";
        custom.temperature = 0.9f;
        custom.top_p = 0.5f;
        custom.top_k = 7;
        custom.rep_pen = 1.2f;
        e.profiles.emplace("default", custom);
        emebalachat::modeldownloader::EnsureBalancedDefaultProfile(e);
        const auto it = e.profiles.find("default");
        TEST_CHECK(e.profiles.size() == 1 && it != e.profiles.end() &&
                       it->second.temperature == 0.9f && it->second.top_p == 0.5f &&
                       it->second.top_k == 7 && it->second.rep_pen == 1.2f,
                   "R1-09: EnsureBalancedDefaultProfile never touches an existing profile");
    }

    // (c) All THREE production registration authorities construct through
    //     the shared helper (the deferred integration this row closes).
    {
        std::string main_src;
        TEST_CHECK(ReadRepoSrc(L"src\\main.cpp", main_src),
                   "R1-09: src\\main.cpp is readable");
        if (!main_src.empty()) {
            TEST_CHECK(CountOccurrences(main_src, "modeldownloader::BuildUserGgufModelEntry(") == 1,
                       "R1-09: RegisterUserGgufModel builds its fresh entry through "
                       "BuildUserGgufModelEntry (file-picker registration authority)");
        }
        std::string mgr_src;
        TEST_CHECK(ReadRepoSrc(L"src\\ui\\gguf_model_manager_window.cpp", mgr_src),
                   "R1-09: src\\ui\\gguf_model_manager_window.cpp is readable");
        if (!mgr_src.empty()) {
            TEST_CHECK(CountOccurrences(mgr_src, "modeldownloader::BuildUserGgufModelEntry(") == 2,
                       "R1-09: both manager add paths (orphan file + post-download) build "
                       "through BuildUserGgufModelEntry");
            TEST_CHECK(mgr_src.find("#include \"../model_downloader.hpp\"") != std::string::npos,
                       "R1-09: the manager TU consumes the shared authority header");
        }
        std::string md_src;
        TEST_CHECK(ReadRepoSrc(L"src\\model_downloader.hpp", md_src),
                   "R1-09: src\\model_downloader.hpp is readable");
        if (!md_src.empty()) {
            TEST_CHECK(md_src.find("void EnsureBalancedDefaultProfile(") != std::string::npos &&
                           md_src.find("BuildUserGgufModelEntry(") != std::string::npos,
                       "R1-09: the authority is declared in model_downloader.hpp (one contract "
                       "for every registration path)");
        }
    }

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] 261128_0001 fix-r1-remaining R1-09 registration authority passed."
                  << std::endl;
    } else {
        std::cout << "[FAIL] 261128_0001 fix-r1-remaining R1-09 registration authority: "
                  << (g_failed_count - failures_before) << " check(s) failed." << std::endl;
    }
}

// ---- R1-22 N2/N3: destructive confirms ------------------------------------
void TestDestructiveConfirmations() {
    std::cout << "[RUN] Testing 261128_0001 fix-r1-remaining R1-22 N2/N3 confirmations..."
              << std::endl;
    const int failures_before = g_failed_count;

    // (a) N2: the hub's declared-language full reset asks BEFORE it wipes.
    {
        std::string hub_src;
        TEST_CHECK(ReadRepoSrc(L"src\\ui\\settings_hub_window.cpp", hub_src),
                   "R1-22 N2: src\\ui\\settings_hub_window.cpp is readable");
        if (!hub_src.empty()) {
            const std::size_t arm = hub_src.find("case kIdResetDeclared:");
            const std::size_t wipe = hub_src.find("SetOpenAiDeclaredLanguages({})");
            TEST_CHECK(arm != std::string::npos && wipe != std::string::npos && arm < wipe,
                       "R1-22 N2: the declared-reset arm and its wipe verb are locatable");
            if (arm != std::string::npos && wipe != std::string::npos && arm < wipe) {
                const std::string region = hub_src.substr(arm, wipe - arm);
                const std::size_t box = region.find("MessageBoxW");
                TEST_CHECK(box != std::string::npos,
                           "R1-22 N2: a confirmation dialog runs before SetOpenAiDeclaredLanguages({})");
                TEST_CHECK(region.find("StringId::ResetDeclaredConfirmBody") != std::string::npos &&
                               region.find("MB_YESNO") != std::string::npos &&
                               region.find("MB_ICONWARNING") != std::string::npos,
                           "R1-22 N2: the gate is the MB_YESNO|MB_ICONWARNING confirm with the "
                           "dedicated reset body (the reset-defaults posture)");
                TEST_CHECK(box != std::string::npos && region.find("IDYES") != std::string::npos,
                           "R1-22 N2: a non-IDYES answer aborts before the wipe");
            }
        }
    }

    // (b) N3: the user-language manager's [삭제…] asks BEFORE RemoveUserLanguage.
    {
        std::string ulm_src;
        TEST_CHECK(ReadRepoSrc(L"src\\ui\\user_language_manager_dialog.cpp", ulm_src),
                   "R1-22 N3: src\\ui\\user_language_manager_dialog.cpp is readable");
        if (!ulm_src.empty()) {
            const std::size_t arm = ulm_src.find("case kIdDelete:");
            const std::size_t remove = ulm_src.find("RemoveUserLanguage(plan.index)");
            TEST_CHECK(arm != std::string::npos && remove != std::string::npos && arm < remove,
                       "R1-22 N3: the delete arm and its locked removal verb are locatable");
            if (arm != std::string::npos && remove != std::string::npos && arm < remove) {
                const std::string region = ulm_src.substr(arm, remove - arm);
                TEST_CHECK(region.find("MessageBoxW") != std::string::npos,
                           "R1-22 N3: a confirmation dialog runs before RemoveUserLanguage");
                TEST_CHECK(region.find("StringId::UserLangDeleteConfirmBody") != std::string::npos &&
                               region.find("MB_YESNO") != std::string::npos &&
                               region.find("MB_ICONWARNING") != std::string::npos,
                           "R1-22 N3: the gate is the MB_YESNO|MB_ICONWARNING confirm with the "
                           "dedicated delete body (the GGUF-manager delete posture)");
                TEST_CHECK(region.find("IDYES") != std::string::npos,
                           "R1-22 N3: a non-IDYES answer aborts before the removal");
                TEST_CHECK(region.find("plan.enabled") == std::string::npos ||
                               region.find("if (!plan.enabled)") < region.find("MessageBoxW"),
                           "R1-22 N3: a refused plan never raises the dialog (confirm only on a "
                           "removal that would really run)");
            }
        }
    }

    // (c) The confirm bodies resolve non-empty in the live locale table (the
    //     R6 Phase 5 completeness loop covers every other locale).
    TEST_CHECK(!I18n::Get(StringId::ResetDeclaredConfirmBody).empty() &&
                   !I18n::Get(StringId::UserLangDeleteConfirmBody).empty(),
               "R1-22: both confirm bodies resolve non-empty (complete locale tables)");

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] 261128_0001 fix-r1-remaining R1-22 N2/N3 confirmations passed."
                  << std::endl;
    } else {
        std::cout << "[FAIL] 261128_0001 fix-r1-remaining R1-22 N2/N3 confirmations: "
                  << (g_failed_count - failures_before) << " check(s) failed." << std::endl;
    }
}

// ---- R1-13: hook reinstall failure recovery -------------------------------
void TestHotkeyReapplyRecovery() {
    std::cout << "[RUN] Testing 261128_0001 fix-r1-remaining R1-13 hotkey re-apply recovery..."
              << std::endl;
    const int failures_before = g_failed_count;

    std::string main_src;
    TEST_CHECK(ReadRepoSrc(L"src\\main.cpp", main_src),
               "R1-13: src\\main.cpp is readable");
    if (!main_src.empty()) {
        const std::size_t changed = main_src.find("const bool hotkeys_changed =");
        const std::size_t after_apply = main_src.find("/*after_apply=*/");
        TEST_CHECK(changed != std::string::npos && after_apply != std::string::npos &&
                       changed < after_apply,
                   "R1-13: the hub hotkey apply region is locatable");
        if (changed != std::string::npos && after_apply != std::string::npos &&
            changed < after_apply) {
            const std::string region = main_src.substr(changed, after_apply - changed);
            // The previous spec is captured BEFORE the setters overwrite it.
            const std::size_t prev = region.find("const std::string prev_hotkey_toggle");
            const std::size_t first_setter = region.find("config.SetHotkeyToggle(extra.hotkey_toggle)");
            TEST_CHECK(prev != std::string::npos && first_setter != std::string::npos &&
                           prev < first_setter,
                       "R1-13: the pre-change hotkey strings are captured before the locked "
                       "setters overwrite them");
            // The failure leg restores the previous spec through the same seam,
            // then re-publishes the NEW strings (the hub's single save persists
            // the user's edit; it compiles at the next Start()).
            TEST_CHECK(region.find("config.SetHotkeyToggle(prev_hotkey_toggle)") !=
                               std::string::npos &&
                           region.find("config.SetHotkeyLang(prev_hotkey_lang)") != std::string::npos &&
                           region.find("config.SetHotkeyMode(prev_hotkey_mode)") != std::string::npos &&
                           region.find("config.SetHotkeySelectionTranslate(prev_hotkey_selection)") !=
                               std::string::npos,
                       "R1-13: the failure path restores all four previous hotkey strings");
            const std::size_t restore = region.find("config.SetHotkeyToggle(prev_hotkey_toggle)");
            const std::size_t republish =
                region.rfind("config.SetHotkeyToggle(extra.hotkey_toggle);");
            TEST_CHECK(restore != std::string::npos && republish != std::string::npos &&
                           restore < republish,
                       "R1-13: the restore runs first and the NEW strings are re-published after");
            // Both outcomes are surfaced (no silent global-hotkey outage).
            TEST_CHECK(region.find("StringId::HotkeyReapplyRestartHint") != std::string::npos &&
                           region.find("StringId::HotkeyReapplyFailedBody") != std::string::npos,
                       "R1-13: a restore-success restart hint AND a restore-failed error state "
                       "are both wired");
            TEST_CHECK(CountOccurrences(region, "MessageBoxW") == 2,
                       "R1-13: exactly the two declared surfaces (hint / error) raise a dialog");
            TEST_CHECK(region.find("hook.Stop()") == std::string::npos &&
                           region.find("hook.Start()") == std::string::npos,
                       "R1-13: the recovery path never touches raw Stop/Start (the seam only)");
        }
    }

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] 261128_0001 fix-r1-remaining R1-13 hotkey re-apply recovery passed."
                  << std::endl;
    } else {
        std::cout << "[FAIL] 261128_0001 fix-r1-remaining R1-13 hotkey re-apply recovery: "
                  << (g_failed_count - failures_before) << " check(s) failed." << std::endl;
    }
}

// ---- R1-23: hub user_gguf with no registered model ------------------------
void TestHubUserGgufNoModelRoute() {
    std::cout << "[RUN] Testing 261128_0001 fix-r1-remaining R1-23 hub user_gguf routing..."
              << std::endl;
    const int failures_before = g_failed_count;

    std::string main_src;
    TEST_CHECK(ReadRepoSrc(L"src\\main.cpp", main_src),
               "R1-23: src\\main.cpp is readable");
    if (!main_src.empty()) {
        const std::size_t arm = main_src.find("} else if (token == \"user_gguf\") {");
        const std::size_t after_apply = main_src.find("/*after_apply=*/");
        TEST_CHECK(arm != std::string::npos && after_apply != std::string::npos && arm < after_apply,
                   "R1-23: the hub apply user_gguf arm is locatable");
        if (arm != std::string::npos && after_apply != std::string::npos && arm < after_apply) {
            const std::string region = main_src.substr(arm, after_apply - arm);
            // (a) The empty-binding bind fallback (tray parity).
            TEST_CHECK(region.find("origin == \"user\"") != std::string::npos &&
                           region.find("config.SetUserModelId(fallback_id)") != std::string::npos,
                       "R1-23: an empty binding binds to the first registered user entry "
                       "(the tray arm's REQ-050 Q2 fallback)");
            // (b) Nothing registered -> the EXISTING manager offer, and the
            //     engine state is never written on that path.
            const std::size_t offer = region.find("kMsgOpenGgufManager");
            const std::size_t set_type = region.find("config.SetEngineTypeName(\"user_gguf\");");
            TEST_CHECK(offer != std::string::npos,
                       "R1-23: the no-model path routes through the existing manager offer "
                       "(the deferred kMsgOpenGgufManager wake-up the tray arm posts)");
            TEST_CHECK(offer != std::string::npos && set_type != std::string::npos &&
                           offer < set_type,
                       "R1-23: the manager offer short-circuits BEFORE any engine_type write "
                       "(an unavailable pick never reaches the router)");
            TEST_CHECK(region.find("INV-B3 parity") != std::string::npos &&
                           region.find("SetEngineTypeName") != std::string::npos,
                       "R1-23: the unavailable leg documents the unchanged-engine contract "
                       "(never pretend the bundled model)");
            // (c) The normal leg keeps the pinned stem discipline.
            TEST_CHECK(region.find("emebalachat::ResolveUserModelStem(config.user_model_id));") !=
                           std::string::npos,
                       "R1-23: the available leg resolves the display stem from the live "
                       "binding (REQ-051 U-2 unchanged)");
        }
    }

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] 261128_0001 fix-r1-remaining R1-23 hub user_gguf routing passed."
                  << std::endl;
    } else {
        std::cout << "[FAIL] 261128_0001 fix-r1-remaining R1-23 hub user_gguf routing: "
                  << (g_failed_count - failures_before) << " check(s) failed." << std::endl;
    }
}

void TestFixR1Remaining() {
    std::cout << "[RUN] Testing 261128_0001 fix-r1-remaining (R1-09/13/22-N2N3/23)..."
              << std::endl;
    const int failures_before = g_failed_count;
    TestRegistrationAuthoritySeed();
    TestDestructiveConfirmations();
    TestHotkeyReapplyRecovery();
    TestHubUserGgufNoModelRoute();
    if (g_failed_count == failures_before) {
        std::cout << "[PASS] 261128_0001 fix-r1-remaining: 0 failure(s)" << std::endl;
    } else {
        std::cout << "[FAIL] 261128_0001 fix-r1-remaining: "
                  << (g_failed_count - failures_before) << " failure(s)" << std::endl;
    }
}

} // namespace fix_r1_remaining_tests
