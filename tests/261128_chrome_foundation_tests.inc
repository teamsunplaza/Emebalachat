// ---------------------------------------------------------------------------
// 261128_0001 (v0.10.11) — the CHROME-FOUNDATION unit's suite.
//
// This unit added exactly four production files (src/app.manifest,
// src/app_icon.rc, CMakeLists.txt, src/ui/window_chrome.hpp). The window
// wiring it deferred landed in the follow-up settings-tray chrome unit
// (settings_hub_window.cpp + tray.cpp), so this suite proves three things
// mechanically:
//
//   A. Source pins — the manifest declares ComCtl32 v6 + PerMonitorV2
//      (paired with the runtime declaration in src/ui/dpi.cpp) + asInvoker +
//      the Win10/11 supportedOS GUID; app_icon.rc embeds it as RT_MANIFEST
//      (1 24); CMakeLists links dwmapi/uxtheme; the SetDllDirectoryW(L"")
//      hardening and the /DELAYLOAD block are untouched (explicit unit
//      constraints); and exactly five src/ TUs include window_chrome.hpp —
//      the settings hub, the tray (settings-tray unit) and the language
//      search palette / OpenAI settings / GGUF model manager (core-dialog
//      unit) (the wiring pin, A6).
//
//   B. Binary resource pin — the BUILT build/Emebala_chat.exe carries the
//      manifest bytes (Common-Controls / PerMonitorV2 / supportedOS GUID),
//      closing the loop from .rc source to shipped PE resource (research
//      C-09's "exe carries no Common-Controls dependency" is now refuted).
//
//   C. Pure decision helpers — every OS-build gate and constant in
//      window_chrome.hpp is constexpr and headless-tested at both sides of
//      each boundary (18362 / 22000 / 22523), plus the null-HWND guards.
//      The only live calls are the uxtheme ordinal smokes (process-local,
//      no window) and QueryWindowsBuildNumber.
//
// Fixtures: repository files + the built exe only. No window is created.
// ---------------------------------------------------------------------------

#include "../src/ui/window_chrome.hpp"

void TestChromeFoundation() {
    std::cout << "[RUN] Testing 261128_0001 chrome foundation (manifest/"
                 "links/gates)..." << std::endl;
    const int failures_before = g_failed_count;

    namespace chrome = emebalachat::ui::chrome;

    // ---- A. Source pins ---------------------------------------------------

    // A1: src/app.manifest exists and carries the four load-bearing
    // declarations (ComCtl32 v6, PerMonitorV2, asInvoker, Win10/11 GUID).
    {
        const std::filesystem::path manifest_path =
            ResolveRepoFile(L"src\\app.manifest");
        TEST_CHECK(!manifest_path.empty(),
                   "261128 chrome: src/app.manifest resolves via ResolveRepoFile");
        if (!manifest_path.empty()) {
            std::ifstream in(manifest_path, std::ios::binary);
            const std::string xml((std::istreambuf_iterator<char>(in)),
                                  std::istreambuf_iterator<char>());
            TEST_CHECK(xml.find("Microsoft.Windows.Common-Controls") !=
                           std::string::npos,
                       "261128 chrome: manifest declares ComCtl32 v6 (P1 root "
                       "cause A)");
            TEST_CHECK(xml.find("version=\"6.0.0.0\"") != std::string::npos,
                       "261128 chrome: Common-Controls version is exactly 6.0.0.0");
            TEST_CHECK(xml.find("PerMonitorV2") != std::string::npos,
                       "261128 chrome: manifest dpiAwareness is PerMonitorV2");
            TEST_CHECK(xml.find("true/pm") != std::string::npos,
                       "261128 chrome: legacy dpiAware fallback is true/pm "
                       "(never bare true, which would downgrade awareness)");
            TEST_CHECK(xml.find("level=\"asInvoker\"") != std::string::npos,
                       "261128 chrome: requestedExecutionLevel stays asInvoker");
            TEST_CHECK(xml.find("{8e0f7a12-bfb3-4fe8-b9a5-48fd50a15a9a}") !=
                           std::string::npos,
                       "261128 chrome: supportedOS Win10/11 GUID present");
            // The manifest must NOT declare system-aware alone (the report's
            // regression warning) — dpiAware must be true/pm, not true.
            TEST_CHECK(xml.find(">true</dpiAware>") == std::string::npos,
                       "261128 chrome: dpiAware is not bare true (PMv2 "
                       "downgrade guard)");
        }
    }

    // A2: the manifest is embedded as RT_MANIFEST (type 24) id 1 from
    // src/app_icon.rc — the only embedding path this unit added.
    {
        const std::filesystem::path rc_path =
            ResolveRepoFile(L"src\\app_icon.rc");
        TEST_CHECK(!rc_path.empty(),
                   "261128 chrome: src/app_icon.rc resolves via ResolveRepoFile");
        if (!rc_path.empty()) {
            std::ifstream in(rc_path, std::ios::binary);
            const std::string rc((std::istreambuf_iterator<char>(in)),
                                 std::istreambuf_iterator<char>());
            TEST_CHECK(rc.find("1 24 \"app.manifest\"") != std::string::npos,
                       "261128 chrome: app_icon.rc embeds app.manifest as "
                       "RT_MANIFEST (1 24)");
        }
    }

    // A3: the PMv2 manifest pairs with the runtime declaration — dpi.cpp
    // must still set PER_MONITOR_AWARE_V2 so the two layers agree.
    {
        const std::filesystem::path dpi_path =
            ResolveRepoFile(L"src\\ui\\dpi.cpp");
        TEST_CHECK(!dpi_path.empty(),
                   "261128 chrome: src/ui/dpi.cpp resolves via ResolveRepoFile");
        if (!dpi_path.empty()) {
            std::ifstream in(dpi_path, std::ios::binary);
            const std::string src((std::istreambuf_iterator<char>(in)),
                                  std::istreambuf_iterator<char>());
            TEST_CHECK(src.find("DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2") !=
                           std::string::npos,
                       "261128 chrome: runtime still sets PMv2 (matches the "
                       "manifest declaration)");
        }
    }

    // A4: CMakeLists links dwmapi (DwmSetWindowAttribute imports) and
    // uxtheme (SetWindowTheme import). Matched as whole lines so the
    // explanatory comments mentioning the same words do not satisfy the pin.
    {
        const std::filesystem::path cmake_path =
            ResolveRepoFile(L"CMakeLists.txt");
        TEST_CHECK(!cmake_path.empty(),
                   "261128 chrome: CMakeLists.txt resolves via ResolveRepoFile");
        if (!cmake_path.empty()) {
            std::ifstream in(cmake_path, std::ios::binary);
            const std::string txt((std::istreambuf_iterator<char>(in)),
                                  std::istreambuf_iterator<char>());
            TEST_CHECK(txt.find("\n    dwmapi\n") != std::string::npos,
                       "261128 chrome: CMakeLists links dwmapi");
            TEST_CHECK(txt.find("\n    uxtheme\n") != std::string::npos,
                       "261128 chrome: CMakeLists links uxtheme");
            // The RC-embedded manifest only survives the link when the
            // linker's own manifest is suppressed: vs_link_exe otherwise
            // appends /MANIFEST:EMBED,ID=1 and link dies with CVTRES CVT1100
            // (duplicate MANIFEST/1/0x0409) -> LNK1123.
            TEST_CHECK(txt.find("target_link_options(Emebalachat PRIVATE "
                                "/MANIFEST:NO)") != std::string::npos,
                       "261128 chrome: Emebala_chat links with /MANIFEST:NO "
                       "so the RC-embedded app.manifest is the only manifest");
            // Unit constraint: no change to the DLL-hijack hardening or the
            // delay-load wiring.
            TEST_CHECK(txt.find("/DELAYLOAD:cublas64_13.dll") !=
                           std::string::npos,
                       "261128 chrome: CUDA delay-load block untouched");
            TEST_CHECK(txt.find("/DELAYLOAD:vulkan-1.dll") !=
                           std::string::npos,
                       "261128 chrome: Vulkan delay-load entry untouched");
        }
    }

    // A5: src/main.cpp still calls SetDllDirectoryW(L"") — the unit is
    // forbidden from touching it.
    {
        const std::filesystem::path main_path =
            ResolveRepoFile(L"src\\main.cpp");
        TEST_CHECK(!main_path.empty(),
                   "261128 chrome: src/main.cpp resolves via ResolveRepoFile");
        if (!main_path.empty()) {
            std::ifstream in(main_path, std::ios::binary);
            const std::string src((std::istreambuf_iterator<char>(in)),
                                  std::istreambuf_iterator<char>());
            TEST_CHECK(src.find("SetDllDirectoryW(L\"\")") != std::string::npos,
                       "261128 chrome: SetDllDirectoryW(L\"\") hardening intact");
        }
    }

    // A6: wiring pin — exactly FIVE production TUs include window_chrome.hpp
    // now (the 261128_0001 settings-tray chrome unit wired the hub + tray;
    // the follow-up core-dialog chrome unit wired the language search palette,
    // the OpenAI settings dialog and the GGUF model manager). Recursive scan
    // of src/; any additional includer must be a deliberate next unit, not an
    // accident.
    {
        const std::filesystem::path src_root = ResolveRepoFile(L"src");
        TEST_CHECK(!src_root.empty(),
                   "261128 chrome: src/ resolves via ResolveRepoFile");
        if (!src_root.empty()) {
            std::vector<std::string> includers;
            std::error_code ec;
            for (std::filesystem::recursive_directory_iterator it(
                     src_root, ec), end;
                 !ec && it != end; it.increment(ec)) {
                if (!it->is_regular_file(ec)) {
                    continue;
                }
                const std::string ext = it->path().extension().string();
                if (ext != ".cpp" && ext != ".hpp" && ext != ".h") {
                    continue;
                }
                std::ifstream in(it->path(), std::ios::binary);
                const std::string body((std::istreambuf_iterator<char>(in)),
                                       std::istreambuf_iterator<char>());
                if (body.find("window_chrome.hpp") != std::string::npos) {
                    includers.push_back(it->path().filename().string());
                }
            }
            std::sort(includers.begin(), includers.end());
            // 261128_0001 (remaining-dialog chrome unit): the five surfaces
            // above plus the engine-host settings, add-user-language,
            // user-language manager, model-download and translation-editor
            // dialogs — every remaining native dialog is wired.
            // 261226_0001 Wave 1 Unit D: the retired engine-host modal drops the
            // count 11 -> 10 (the Wave 0.2 main.cpp sandbox card stays).
            // 261226_0001 Wave 2 Unit E: the new Explain popover adds the
            // eleventh includer (10 -> 11), sorted first alphabetically.
            // 261226_0001 Wave 3 Unit F: the account auth dialog adds the
            // twelfth (11 -> 12) and sorts ahead of explain_popover_window.
            // 261226_0001 Wave 4a Unit G: the telemetry consent dialog adds the
            // thirteenth (12 -> 13) between settings_hub_window.cpp and
            // translation_editor_window.cpp.
            // 270101 WAVE-D Phase 3: app_controller.cpp inherits main.cpp's
            // include set with the moved ControllerWndProc (its engine-identity
            // arm raises the same dark-chrome notice), adding the fourteenth
            // (13 -> 14) and sorting first.
            // 270101 W1R Wave E1-H: the system-prompt editor TU moved out of
            // settings_hub_window.cpp and needs the same fail-soft dark dialog
            // chrome (ui::chrome inline helpers), so the include set grows
            // 14 -> 15 with settings_hub_prompt_editor.cpp sorting ahead of
            // settings_hub_window.cpp.
            // 270101 W1R Wave E2-H: the hub paint TU moved out of
            // settings_hub_window.cpp and applies the same dark chrome
            // (ui::chrome inline helpers), so the include set grows 15 -> 16
            // with settings_hub_paint.cpp sorting ahead of
            // settings_hub_prompt_editor.cpp.
            TEST_CHECK(includers.size() == 16,
                       "261128 chrome: exactly 16 src/ files include "
                       "window_chrome.hpp (hub shell + hub paint + prompt editor + tray + "
                       "palette + openai + gguf + add-language + manager + "
                       "download + editor wiring + main.cpp first-run sandbox "
                       "card + explain popover + account auth dialog + telemetry "
                       "consent dialog + the controller TU)");
            if (includers.size() == 16) {
                TEST_CHECK(includers[0] == "account_auth_dialog.cpp" &&
                               includers[1] == "app_controller.cpp" &&
                               includers[2] == "explain_popover_window.cpp" &&
                               includers[3] == "gguf_model_manager_window.cpp" &&
                               includers[4] == "language_search_palette.cpp" &&
                               includers[5] == "main.cpp" &&
                               includers[6] == "model_download_dialog.cpp" &&
                               includers[7] == "openai_settings_window.cpp" &&
                               includers[8] == "settings_hub_paint.cpp" &&
                               includers[9] == "settings_hub_prompt_editor.cpp" &&
                               includers[10] == "settings_hub_window.cpp" &&
                               includers[11] == "telemetry_consent_dialog.cpp" &&
                               includers[12] == "translation_editor_window.cpp" &&
                               includers[13] == "tray.cpp" &&
                               includers[14] == "user_language_dialog.cpp" &&
                               includers[15] == "user_language_manager_dialog.cpp",
                           "261128 chrome: the sixteen includers are the "
                           "settings-hub shell, its paint module, its prompt editor, "
                           "the tray, the seven wired dialogs, main.cpp's first-run "
                           "sandbox card, the Explain popover, the account auth "
                           "dialog, the telemetry consent dialog and the "
                           "controller TU");
            }
        }
    }

    // ---- B. Binary resource pin ------------------------------------------

    // The built exe must carry the embedded manifest bytes. ResolveRepoFile
    // probes exe-dir/../ first, so build\Emebala_chat.exe is found whether
    // run_tests runs from the repo root or from build\.
    {
        const std::filesystem::path exe_path =
            ResolveRepoFile(L"build\\Emebala_chat.exe");
        if (exe_path.empty()) {
            std::cout << "[SKIP] build/Emebala_chat.exe not resolvable; "
                         "binary manifest pin skipped." << std::endl;
        } else {
            std::ifstream in(exe_path, std::ios::binary);
            const std::string pe((std::istreambuf_iterator<char>(in)),
                                 std::istreambuf_iterator<char>());
            TEST_CHECK(pe.find("Microsoft.Windows.Common-Controls") !=
                           std::string::npos,
                       "261128 chrome: built Emebala_chat.exe embeds the "
                       "Common-Controls v6 manifest (research C-09 now "
                       "refuted)");
            TEST_CHECK(pe.find("PerMonitorV2") != std::string::npos,
                       "261128 chrome: built Emebala_chat.exe embeds the "
                       "PerMonitorV2 dpiAwareness");
            TEST_CHECK(pe.find("{8e0f7a12-bfb3-4fe8-b9a5-48fd50a15a9a}") !=
                           std::string::npos,
                       "261128 chrome: built Emebala_chat.exe embeds the "
                       "Win10/11 supportedOS GUID");
        }
    }

    // ---- C. Pure decision helpers (constexpr gates + constants) ----------
    // FIX-073 (C4127): volatile witnesses keep these constant pins runtime-
    // evaluated inside TEST_CHECK's `if` (the suite's established discipline).
    const volatile auto attr_dark = chrome::kAttrImmersiveDarkMode;
    const volatile auto attr_corner = chrome::kAttrWindowCornerPreference;
    const volatile auto attr_border = chrome::kAttrBorderColor;
    const volatile auto attr_caption = chrome::kAttrCaptionColor;
    const volatile auto attr_backdrop = chrome::kAttrSystemBackdropType;
    const volatile auto corner_round = chrome::kCornerPreferenceRound;
    const volatile auto ord_app_mode = chrome::kOrdinalSetPreferredAppMode;
    const volatile auto ord_flush_themes = chrome::kOrdinalFlushMenuThemes;
    const volatile auto force_dark = chrome::kPreferredAppModeForceDark;
    const volatile auto build_101903 = chrome::kBuildWin101903;
    const volatile auto build_11 = chrome::kBuildWin11;
    const volatile auto build_11_22h2 = chrome::kBuildWin11_22H2;

    TEST_CHECK(attr_dark == 20,
               "261128 chrome: immersive dark attr id is 20");
    TEST_CHECK(attr_corner == 33,
               "261128 chrome: corner preference attr id is 33");
    TEST_CHECK(attr_border == 34,
               "261128 chrome: border color attr id is 34");
    TEST_CHECK(attr_caption == 35,
               "261128 chrome: caption color attr id is 35");
    TEST_CHECK(attr_backdrop == 38,
               "261128 chrome: system backdrop attr id is 38");
    TEST_CHECK(corner_round == 2,
               "261128 chrome: corner preference value is DWMWCP_ROUND (2)");
    TEST_CHECK(ord_app_mode == 135,
               "261128 chrome: uxtheme ordinal for the app-mode entry is 135");
    TEST_CHECK(ord_flush_themes == 136,
               "261128 chrome: uxtheme ordinal for FlushMenuThemes is 136");
    TEST_CHECK(force_dark == 2,
               "261128 chrome: PreferredAppMode value pinned to ForceDark (2)");
    TEST_CHECK(build_101903 == 18362 &&
                   build_11 == 22000 &&
                   build_11_22h2 == 22523,
               "261128 chrome: build thresholds are 18362 / 22000 / 22523");

    // Immersive dark caption gate (attr 20): both sides of 18362; unknown
    // build (0) stays false -> current light caption, no regression.
    TEST_CHECK(!chrome::SupportsImmersiveDarkCaption(0),
               "261128 chrome: unknown build (0) does not attempt attr 20");
    TEST_CHECK(!chrome::SupportsImmersiveDarkCaption(18361),
               "261128 chrome: build 18361 (pre-1903) does not attempt attr 20");
    TEST_CHECK(chrome::SupportsImmersiveDarkCaption(18362),
               "261128 chrome: build 18362 (1903) attempts attr 20");
    TEST_CHECK(chrome::SupportsImmersiveDarkCaption(22000),
               "261128 chrome: Win11 build 22000 attempts attr 20");

    // Win11 chrome gate (attrs 33/34/35): both sides of 22000.
    TEST_CHECK(!chrome::SupportsWin11WindowChrome(0),
               "261128 chrome: unknown build (0) skips the Win11 trio");
    TEST_CHECK(!chrome::SupportsWin11WindowChrome(19045),
               "261128 chrome: latest Win10 (19045) skips the Win11 trio");
    TEST_CHECK(!chrome::SupportsWin11WindowChrome(21999),
               "261128 chrome: build 21999 skips the Win11 trio");
    TEST_CHECK(chrome::SupportsWin11WindowChrome(22000),
               "261128 chrome: build 22000 (Win11 GA) applies the Win11 trio");

    // System backdrop gate (attr 38): both sides of 22523; opt-in only.
    TEST_CHECK(!chrome::SupportsSystemBackdrop(0),
               "261128 chrome: unknown build (0) skips attr 38");
    TEST_CHECK(!chrome::SupportsSystemBackdrop(22000),
               "261128 chrome: Win11 GA (22000) skips attr 38 (< 22523)");
    TEST_CHECK(!chrome::SupportsSystemBackdrop(22522),
               "261128 chrome: build 22522 skips attr 38");
    TEST_CHECK(chrome::SupportsSystemBackdrop(22523),
               "261128 chrome: build 22523 applies attr 38");

    // uxtheme 18362 gate for BOTH ordinals 135/136: below it, the light
    // fallback (no call at all), per designer §4.3 + research C-29.
    TEST_CHECK(!chrome::ShouldCallUxThemeDarkEntries(0),
               "261128 chrome: unknown build (0) omits uxtheme ordinals");
    TEST_CHECK(!chrome::ShouldCallUxThemeDarkEntries(18361),
               "261128 chrome: build 18361 omits uxtheme ordinals (ordinal "
               "135 would be AllowDarkModeForApp there)");
    TEST_CHECK(chrome::ShouldCallUxThemeDarkEntries(18362),
               "261128 chrome: build 18362 calls uxtheme ordinals "
               "(SetPreferredAppMode semantics)");

    // Null-HWND guards: every wrapper refuses a null handle without any
    // DWM/theme call (headless-safe).
    TEST_CHECK(!chrome::ApplyDarkCaption(nullptr, true),
               "261128 chrome: ApplyDarkCaption(nullptr) is a no-op");
    TEST_CHECK(!chrome::ApplyWin11WindowChrome(nullptr, 0, 0),
               "261128 chrome: ApplyWin11WindowChrome(nullptr) is a no-op");
    TEST_CHECK(!chrome::ApplySystemBackdrop(nullptr, 4),
               "261128 chrome: ApplySystemBackdrop(nullptr) is a no-op");
    TEST_CHECK(!chrome::ApplyDarkExplorerTheme(nullptr),
               "261128 chrome: ApplyDarkExplorerTheme(nullptr) is a no-op");

    // ---- C (live, process-local): build query + uxtheme ordinal smokes ---
    // No window is created. On this Win10/11 x64 target the build query must
    // succeed, and at/above 18362 both private ordinals must resolve (the
    // null-check path then must NOT be what returns false).
    {
        const DWORD build = chrome::QueryWindowsBuildNumber();
        TEST_CHECK(build > 0,
                   "261128 chrome: RtlGetVersion build query succeeds "
                   "(dynamic + null-checked)");
        if (build > 0) {
            const bool expect_dark_entries =
                chrome::ShouldCallUxThemeDarkEntries(build);
            TEST_CHECK(chrome::EnableDarkAppMode() == expect_dark_entries,
                       "261128 chrome: EnableDarkAppMode honors the 18362 "
                       "gate (and resolves ordinal 135 when gated in)");
            TEST_CHECK(chrome::FlushDarkMenuThemes() == expect_dark_entries,
                       "261128 chrome: FlushDarkMenuThemes honors the 18362 "
                       "gate (and resolves ordinal 136 when gated in)");
        }
    }

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] 261128_0001 chrome foundation tests completed."
                  << std::endl;
    } else {
        std::cout << "[FAIL] 261128_0001 chrome foundation tests: "
                  << (g_failed_count - failures_before)
                  << " check(s) failed." << std::endl;
    }
}
