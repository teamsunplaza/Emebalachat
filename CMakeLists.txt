cmake_minimum_required(VERSION 3.24)

# REQ-046 P4-4 history: the version bump in commit 3b3a426 was withdrawn
# per user decision (2026-09-19) and shipped as 0.10.1 rereleases; promoted
# to 0.10.2 on 2026-09-30 (session 260930_0003, CEO decision); promoted to
# 0.10.4 on 2026-10-29 (session 261029_0001, see CHANGELOG "v0.10.4");
# promoted to 0.10.5 on 2026-11-04 (session 261104_0001, see CHANGELOG
# "v0.10.5"); promoted to 0.10.6 on 2026-11-08 (session 261108_0002, see
# CHANGELOG "v0.10.6").
project(Emebalachat VERSION 0.10.14 LANGUAGES C CXX RC)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# MSVC Static CRT (/MT in Release, /MTd in Debug)
#
# 270101 FIX-076 (wave1-build-test Finding 2 / wave1-readiness Dimension-5):
#   * /Zc:char8_t- is NO LONGER a directory-wide add_compile_options. The engine
#     repo's third-party Emebala_llama_jinja target (vendored nlohmann json)
#     re-enables /Zc:char8_t on purpose (FIX-072), and the directory-wide flag
#     made cl emit 7x D9025 "/Zc:char8_t- redefined to /Zc:char8_t". Scoping
#     the flag to the project targets below keeps the ABI/behavior identical
#     for every project TU while the engine's own target keeps its contract.
#     The engine repo's own CMakeLists still carries its directory-wide copy
#     (out of this unit's file boundary): this scope removes the duplicate
#     definition from the Chat targets only.
#   * Release hardening (CETCOMPAT is the link half of the /guard:cf pair):
#     applied per project target below, never to third-party targets.
if (MSVC)
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
    # Release-only compile hardening for project C++ TUs (270101 FIX-076,
    # wave1-readiness Dimension-2/5). Applied through the helper below to the
    # four project targets ONLY - never to third-party engine/llama targets:
    #   /Zi           full debug info so Release dumps symbolicate
    #   /Brepro       reproducible object timestamps (deterministic outputs)
    #   /ZH:SHA_256   SHA-256 algorithm for the PDB file checksums
    #   /guard:cf     Control Flow Guard instrumentation (compile half)
    # NOTE: these are wrapped in a COMPILE_LANGUAGE:CXX genex so rc.exe never
    # receives them (app_icon.rc is compiled with the target's options).
    set(_EMEBALA_MSVC_RELEASE_COMPILE_FLAGS /Zi /Brepro /ZH:SHA_256 /guard:cf)
    # Release-only link hardening (same four targets):
    #   /DEBUG:FULL   full PDB (pairs with the compile-side /Zi)
    #   /OPT:REF /OPT:ICF  dead-code removal + COMDAT folding (deterministic)
    #   /PDBALTPATH:%_PDB%  embed only the PDB file name, never the build path
    #   /Brepro       deterministic PE timestamps + paths
    #   /guard:cf     Control Flow Guard link half (pairs with compile /guard:cf)
    #   /CETCOMPAT    CET / shadow-stack compatibility declaration
    set(_EMEBALA_MSVC_RELEASE_LINK_FLAGS
        /DEBUG:FULL /OPT:REF /OPT:ICF "/PDBALTPATH:%_PDB%" /Brepro /guard:cf /CETCOMPAT)

    # Applies the Release-only compile + link hardening to ONE project target.
    # PRIVATE only; a no-op for non-MSVC configurations via the genex.
    function(emebala_apply_release_hardening tgt)
        foreach(_f IN LISTS _EMEBALA_MSVC_RELEASE_COMPILE_FLAGS)
            target_compile_options(${tgt} PRIVATE
                "$<$<AND:$<CONFIG:Release>,$<COMPILE_LANGUAGE:CXX>>:${_f}>")
        endforeach()
        foreach(_f IN LISTS _EMEBALA_MSVC_RELEASE_LINK_FLAGS)
            target_link_options(${tgt} PRIVATE "$<$<CONFIG:Release>:${_f}>")
        endforeach()
    endfunction()
endif()

# 261111_0001 U7 (v0.10.7): the shared engine (the Emebala.Engine orchestrator,
# the ggml-translate worker, the llama-coupled engine_core library, and the
# engine_host_* client/parsers) lives in its own repository and is consumed via
# add_subdirectory below. The llama.cpp FetchContent (pinned tag v1.0.0 / build
# b12359, the engine repo's pin), the
# CUDA/Vulkan backend selection, and the R18 third-party warning isolation all
# moved into the engine repo's CMakeLists so there is exactly one llama build,
# owned by the engine. These two options stay declared here as cache globals
# and are honored by the engine subdirectory.
option(ENABLE_LLAMA_FETCH "Fetch and configure llama.cpp native library (owned by the engine repo)" ON)
option(EMEBALA_VULKAN "Enable Vulkan GPU backend when Vulkan SDK is present (owned by the engine repo)" ON)
# 261226_0001 Wave 4a Unit G (T4a telemetry, blueprint §4.2 / D2): the
# compile-time kill switch for the anonymous usage-stats surface. ON (default)
# compiles the strict-allowlist payload builder, the isolated HTTPS client and
# the consent modal; OFF defines EMEBALA_DISABLE_TELEMETRY and EXCLUDES those
# sources from Emebalachat_core, so a privacy packager or fork can verify zero
# telemetry code at build time.
option(EMEBALA_TELEMETRY "Build the optional anonymous usage-stats client and consent surfaces (OFF defines EMEBALA_DISABLE_TELEMETRY and excludes the telemetry sources)" ON)
set(EMEBALA_CORE_TELEMETRY_SOURCES)
if (EMEBALA_TELEMETRY)
    set(EMEBALA_CORE_TELEMETRY_SOURCES
        # 261226_0001 Wave 4a Unit G (T4a telemetry, blueprint §4.3/§4.4): the
        # single strict-allowlist payload builder (preview == sender), the
        # consent state machine + isolated WinHTTP client, and the one-time
        # neutral consent modal + shared JSON preview dialog.
        src/telemetry_payload.cpp
        src/telemetry_client.cpp
        src/ui/telemetry_consent_dialog.cpp
    )
    message(STATUS "Emebala telemetry: ENABLED (EMEBALA_TELEMETRY=ON)")
    # 270101 W1R (DRIFT-15 close-out): the client now sends the worker's
    # x-emebala-token gate header. The token is a BOT DETERRENT shipped in the
    # client (NOT a secret — the worker README documents this); the operator
    # mirrors the same value into the TELEMETRY_TOKEN secret binding when
    # deploying telemetry.emebala.org. Overridable at configure time to rotate.
    set(EMEBALA_TELEMETRY_TOKEN "emebala-chat-telemetry-v1" CACHE STRING
        "Shared token the client sends as x-emebala-token (bot deterrent, not a secret)")
    # Indirect value macro (same pattern as EMEBALA_REPAIR_URL below): the code
    # reads EMEBALA_TELEMETRY_TOKEN, which aliases the wide string value macro.
    set(EMEBALA_CORE_TELEMETRY_DEFINES
        "EMEBALA_TELEMETRY_TOKEN_VALUE=L\"${EMEBALA_TELEMETRY_TOKEN}\""
        "EMEBALA_TELEMETRY_TOKEN=EMEBALA_TELEMETRY_TOKEN_VALUE")
else()
    message(STATUS "Emebala telemetry: DISABLED (EMEBALA_TELEMETRY=OFF -> EMEBALA_DISABLE_TELEMETRY, telemetry sources excluded)")
endif()

# The shared Emebala engine repository. Emebala Chat, Listener and Reader
# consume the same engine repo; default is a sibling checkout relative to this
# repo's root (standard sibling-folder layout); override with
# -DEMEBALA_ENGINE_DIR=<path>.
set(EMEBALA_ENGINE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../Emebala_engine" CACHE PATH
    "Path to the shared Emebala engine repository (the v0.10.7 engine split, 261111_0001 U7)")
if (NOT EXISTS "${EMEBALA_ENGINE_DIR}/CMakeLists.txt")
    message(FATAL_ERROR
        "The shared Emebala engine repository was not found at '${EMEBALA_ENGINE_DIR}'. "
        "Clone it there, or reconfigure with -DEMEBALA_ENGINE_DIR=<path> "
        "(261111_0001 U7, v0.10.7: the engine sources moved out of this repo).")
endif()

# Core static library for Emebalachat modules
add_library(Emebalachat_core STATIC
    # 270101 WAVE-D: the AppContext registry — the named owner of the GUI
    # entry TU's former file-scope globals (main.cpp declares the instance and
    # binds the historical g_* names to its members).
    src/app_context.cpp
    # 270101 WAVE-D Phase 3: the controller-window TU — ControllerWndProc and
    # its helper cascade, moved out of main.cpp.
    src/app_controller.cpp
    # 270102 Wave E4-A: diag_logger, unicode_utils, vulkan_guard and
    # model_verify_sample.hpp moved to the engine repo's canonical
    # Emebala_common module (see the PUBLIC link after add_subdirectory below).
    src/config.cpp
    src/config_json_codec.cpp
    src/config_storage.cpp
    # 261116_0003 P4 (language-menu redesign, plan §4 "Aliases"): the
    # CLDR-derived alias matrix (37 UI locales x every target) + fold table.
    # GENERATED FILE — regenerate with tools/generate_language_aliases.py
    # (provenance header inside); the matcher itself is header-inline in
    # language_alias.hpp so regeneration cannot clobber logic.
    src/language_alias.cpp
    src/bidi_utils.cpp
    src/smart_bypass.cpp
    src/sound.cpp
    src/win32_input.cpp
    src/google_translate.cpp
    src/engine.cpp
    # 261128_0001 (v0.10.11): merge-only writer for the family-shared
    # engine_client_policy.json chat sampling section (fully wired: startup
    # sync in main.cpp + the settings-hub apply pre-write sync).
    src/engine_client_policy_sync.cpp
    # V10F-R1 (261122_0002 fix-list round 1, F-12): the translation coordinator
    # is header-inline (translation_coordinator.hpp, the P2-B/L5-B design); this
    # TU compiles the header's contract/static-assert block standalone (the
    # src/update_checker.cpp precedent below) so the contract TU actually
    # participates in every build.
    src/translation_coordinator.cpp
    # REQ-045 P4-3 (design §3b, item 3b): OpenAI Compatible cloud engine —
    # WinHTTP client (google_translate pattern) + DPAPI key protect/unprotect
    # + CNG SHA-256 integrity digest + display masking. Chat exe links this
    # (core), so bcrypt/crypt32 are added to the core link set below.
    src/openai_compatible_client.cpp
    # 261111_0001 U6 (v0.10.7): registration-time GGUF header gate (llama-free).
    src/gguf_validator.cpp
    # REQ-MD (260930_0004, decisions.md D9): on-demand bundled-model download —
    # consent/progress dialog + the fetch/verify/place pipeline (reuses the
    # update checker's DownloadUpdate via the DownloadOptions seam).
    src/model_downloader.cpp
    src/ui/model_download_dialog.cpp
    # REQ-043 (M6 T1, design §4.2/D-1): translation_common.cpp and the
    # llama-adjacent helpers moved to the engine repo's Emebalachat_engine_core
    # (261111_0001 U7); TruncateHeadTailWindow and the TranslationManager
    # routing stay here (conservative boundary).
    # 261111_0001 U7 (v0.10.7): the engine_host_* client + deployment-data
    # parsers (client, registry, manifest, components, bootstrap client,
    # config reader, client policy) moved to the engine repo's
    # Emebala_engine_host static lib; Emebalachat_core links it PUBLIC below,
    # so every core consumer resolves the moved headers/symbols unchanged.
    src/i18n.cpp
    # Wave E3 E-3.3 (270102): generated locale tables + I18n::Get switch, emitted
    # from i18n/strings.json by tools/generate_i18n_tables.py (drift gate:
    # python tools/generate_i18n_tables.py --check; --self-test covers drift).
    src/i18n_tables.cpp
    # REQ-UC (session 260930_0004): update checker — the module is header-only
    # (every function `inline` in update_checker.hpp); this TU compiles the
    # header standalone as a syntax/ODR check and adds nothing else.
    src/update_checker.cpp
    src/ui/about_window.cpp
    # 261226_0001 F6 (v0.10.14): the first-run interactive tutorial — a fully
    # language-free (zero on-screen text) animated D2D layered window that
    # teaches select->translate, Explain, F9 pause/resume + back-translation
    # verify, engine pick and done by motion only. Storyboard:
    # docs/261226_0001_session_v0.10.14-implementation/prototypes/tutorial/.
    # The pure timeline/layout contract is header-inline (headless-tested);
    # this TU owns the layered window, the D2D painter and the offscreen PNG
    # frame-render seam.
    src/ui/tutorial_window.cpp
    # 261116_0003 P5 (language-menu redesign, plan §4 "Search" / §5 P5): the
    # shared searchable language picker. The PURE logic is header-inline
    # (language_search_palette.hpp SECTION A — headless-testable, zero Win32);
    # this TU holds the only window-creating code in the module (WS_POPUP +
    # cue-banner EDIT + LISTBOX + its own modal loop), so the unit suite links
    # it but never enters it.
    src/ui/language_search_palette.cpp
    src/ui/gguf_model_manager_window.cpp # REQ-048 R2-D: registered-model rename/delete manager
    src/ui/openai_settings_window.cpp
    # 261116_0003 P9b-3 U2 (language-menu redesign, plan §5 P9): the
    # add-my-language dialog. SECTION A (the PR9-11 verdict / D5 derivation /
    # outcome fold the suite drives) is in user_language_dialog.hpp+cpp; the
    # only window-creating code is ShowUserLanguageDialogEx, which the unit
    # suite links but never enters. Applies the add IN MEMORY through the
    # locked AppConfig::AddUserLanguage; the caller persists.
    src/ui/user_language_dialog.cpp
    # 261116_0003 P9b-3 U3 (language-menu redesign, plan §5 P9): the first-use
    # capability-probe runner. The pure folds + trigger predicate are
    # header-inline in user_language_probe.hpp (the suite drives them with a
    # fake transport, no network); this TU holds the production
    # TranslationManager::Translate transport and the off-thread completion
    # plumbing (SEC-B5 by-value queue + parameter-less wake-up). Records every
    # verdict through the locked AppConfig::RecordUserLanguageProbeResultFor;
    # the caller persists + refreshes surfaces through the recorded callback.
    src/user_language_probe.cpp
    # 261116_0003 P9b-3 U4b (language-menu redesign, plan §5 P9): the user-
    # language MANAGER dialog — per-entry cached verdict + shape-only evidence,
    # 다시 시험 through the U3 runner, and the two final-authority overrides
    # through U1's locked verbs. SECTION A (the row/rows/verb/outcome folds the
    # suite drives) lives in user_language_manager_dialog.hpp+cpp; the only
    # window-creating code is ShowUserLanguageManagerDialogEx, which the unit
    # suite links but never enters. Applies every change IN MEMORY; the caller
    # persists.
    src/ui/user_language_manager_dialog.cpp
    # V10F UX-2 (261122_0002 P3-C3, v0.10.10 phased fixes): the six-tab
    # settings hub (TemplateBuilder + runtime SysTabControl32 strip; General /
    # Languages / Engines / Features / Account / Advanced). SECTION A (the pure
    # draft / save-plan / display folds the suite drives) is header-inline in
    # settings_hub_window.hpp;
    # this TU holds the only window-creating code (CreateDialogIndirectParamW,
    # modeless single instance). Applies edits through the locked AppConfig
    # verbs / GUI-thread atomic toggles, then SaveToFile; the lock-free fields
    # travel to the caller's injected apply_extra callback.
    src/ui/settings_hub_window.cpp
    src/ui/settings_hub_prompt_editor.cpp
    src/ui/settings_hub_paint.cpp
    src/ui/system_prompt_editor_core.cpp
    # 261226_0001 T1-IA (blueprint §6.1 defect 1, §6.3 Tier 3): the REQ-060
    # translation-model load-mode dialog (src/ui/engine_host_settings_window.*)
    # is RETIRED. Its single control, engine_host.warmup, is the hub's
    # kIdWarmupCombo on the Engines & Models tab, so the app no longer ships a
    # second surface over one setting.
    src/ui/asset_loader.cpp
    # 270101 WAVE-B: server-side UIA text elements for the custom D2D overlays.
    src/ui/accessibility_bridge.cpp
    src/ui/badge.cpp
    src/ui/dpi.cpp
    src/ui/layered_renderer.cpp
    # 261227_0001 T2-1A (design-animation audit §3.1): the shared GUI-thread
    # D2D/DWrite/WIC context (GraphicsContext) and the per-render-target
    # CardBrushCache. Header-inline contract in src/ui/d2d_context.hpp; this TU
    # owns the factory lifecycle and the zero-allocation brush/geometry cache.
    src/ui/d2d_context.cpp
    src/ui/tray.cpp
    src/ui/drag_icon.cpp
    src/ui/tooltip.cpp
    # 261229 W5 (UI simplification): the shared reading-text zoom scale the
    # translation tooltip's and the Explain popover's -/+ buttons step, and
    # the config.json persistence of it (tooltip_font_scale). Header-inline
    # constants in src/ui/text_zoom.hpp; this TU owns the state accessors.
    src/ui/text_zoom.cpp
    # 261226_0001 Wave 2 Unit E (v0.10.14 blueprint §2.4/§2.5): the read-only
    # Explain policy core (pure routing, SEC-04 cap + secret pre-flight, the
    # LRU-20 ExplainCache, the ExplainCoordinator that owns the ONE ExplainCompletion
    # call site) and the dedicated ExplainPopoverWindow.
    src/explain_coordinator.cpp
    src/ui/explain_popover_window.cpp
    # 261226_0001 Wave 3 Unit F (T3-Auth, blueprint §3.4): the Emebala
    # Family ID / Gmail login port — compile-time constants, the hardened
    # loopback OAuth listener (Winsock2), the WinHTTP auth client with its
    # injectable transport seam, the DPAPI session store, the account
    # manager (D4 race protocol) and the four-mode auth dialog. Everything
    # is runtime-gated behind config.account_auth_enabled (default true).
    src/google_loopback_oauth.cpp
    src/auth_client.cpp
    src/account_store.cpp
    src/account_manager.cpp
    src/ui/account_auth_dialog.cpp
    src/mouse_hook.cpp
    src/worker.cpp
    src/hook.cpp
    # 261122_0002 P2-G (v0.10.10 phased fixes, wave 2 unit P2-G): L2-B the
    # in-memory translation history ring (in-memory ONLY, never disk/log) and
    # the translation editor window (single-instance modeless dialog:
    # RichEdit50W panes with an EDIT fallback, [EditRetranslate] /
    # [ApplyToOriginalWindow]). The pure layout plan is header-inline in
    # translation_editor_window.hpp (the suite drives it headlessly); this TU
    # holds the only window-creating code.
    src/translation_history.cpp
    src/ui/translation_editor_window.cpp
    # 261129_0200 fix-r2 (review R2-11): the settings-hub chrome header's
    # standalone TU. It includes ONLY settings_hub_chrome.hpp (never the chrome
    # helper header the header deliberately does not name) and ODR-uses the
    # declarations it depends on, so a re-nested High Contrast seam stops the
    # BUILD instead of waiting for a test to notice. Defines no symbols - the
    # src/update_checker.cpp / translation_coordinator.cpp precedent.
    src/ui/settings_hub_chrome_selfcheck.cpp
    # 261226_0001 Wave 4a Unit G (T4a telemetry): EMPTY in EMEBALA_TELEMETRY=OFF
    # builds (the three sources are defined at the option block above).
    ${EMEBALA_CORE_TELEMETRY_SOURCES}
)

if (NOT EMEBALA_TELEMETRY)
    # 261226_0001 Wave 4a Unit G: the compile-time kill switch. PUBLIC so
    # main.cpp, the settings hub, config.cpp and run_tests all see it and the
    # telemetry call sites compile out.
    target_compile_definitions(Emebalachat_core PUBLIC EMEBALA_DISABLE_TELEMETRY)
else()
    # 270101 W1R: the x-emebala-token gate header value (bot deterrent shipped
    # in the client; see the option block above).
    target_compile_definitions(Emebalachat_core PUBLIC ${EMEBALA_CORE_TELEMETRY_DEFINES})
endif()

target_include_directories(Emebalachat_core PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/src
)

if (MSVC)
    # 270101 FIX-076: /Zc:char8_t- scoped per project target (was a directory-
    # wide add_compile_options above); Release hardening flags apply to this
    # target only, never to the third-party engine/llama targets.
    target_compile_options(Emebalachat_core PRIVATE /W4 /utf-8 /permissive-
        "$<$<COMPILE_LANGUAGE:CXX>:/Zc:char8_t->")
    emebala_apply_release_hardening(Emebalachat_core)
endif()

# REQ-006 (plan §2.4): single source of truth for the runtime version string.
# src/version.hpp stringizes this token (EMBALA_VERSION_STR two-level macro),
# so the value MUST be passed UNQUOTED: quoting it here would double-stringize
# into "\"0.10.2\"" at preprocessing. PUBLIC: every consumer of the core lib
# (Emebalachat exe, run_tests) sees the same value.
target_compile_definitions(Emebalachat_core PUBLIC EMEBALACHAT_VERSION_STR=${PROJECT_VERSION})

# REQ-005 (M6 T6, design §9 R-3b ADOPTED): the repair-manifest URL the app-side
# bootstrapper (engine_host_bootstrap_client) silently fetches missing engine
# components from. A COMPILE-TIME CONSTANT, deliberately NOT a config.json key:
# an empty value means the repair path is COMPLETELY DISABLED (the bootstrapper
# reports "repair unavailable" and the caller converges on the user-facing
# guidance UX), and a non-empty value MUST be an https:// URL (the bootstrapper
# rejects anything else). Provide it at configure time, e.g.
#   cmake -B build -DEMEBALA_REPAIR_URL=https://downloads.example.com/emebala/repair
set(EMEBALA_REPAIR_URL "" CACHE STRING
    "REQ-005/M6 T6: engine-host repair-manifest URL (empty = repair disabled, https only)")
if(EMEBALA_REPAIR_URL STREQUAL "")
    # Empty -> stringize the value macro to "" (the bootstrapper reads that as
    # "repair disabled"). EMEBALA_REPAIR_URL is a plain object-like alias of the
    # value macro in BOTH branches so CompiledRepairUrl() compiles identically
    # whether or not a URL was provided.
    target_compile_definitions(Emebalachat_core PUBLIC
        EMEBALA_REPAIR_URL_VALUE=\"\"
        EMEBALA_REPAIR_URL=EMEBALA_REPAIR_URL_VALUE)
else()
    target_compile_definitions(Emebalachat_core PUBLIC
        EMEBALA_REPAIR_URL_VALUE=\"${EMEBALA_REPAIR_URL}\"
        EMEBALA_REPAIR_URL=EMEBALA_REPAIR_URL_VALUE)
endif()

# Win32 system dependencies
target_link_libraries(Emebalachat_core PUBLIC
    user32
    shell32
    kernel32
    imm32
    winmm
    winhttp
    wtsapi32
    # REQ-045 P4-5 (item 3a-2): GetOpenFileNameW (.gguf picker, main.cpp).
    comdlg32
    # REQ-045 P4-3 (design §3b): bcrypt = CNG SHA-256 (key integrity digest,
    # openai_compatible_client); crypt32 = DPAPI CryptProtectData key storage.
    bcrypt
    crypt32
    # 261226_0001 Wave 3 Unit F (blueprint §0.3.2): ws2_32 = Winsock2 for
    # the loopback OAuth listener (google_loopback_oauth.cpp). The ONLY new
    # system library of v0.10.14; linked on Emebalachat_core ONLY.
    ws2_32
    # REQ-050: the gguf-manager Hugging Face add dialog creates a
    # msctls_progress32 progress bar at runtime (InitCommonControlsEx).
    comctl32
    # 261128_0001 (v0.10.11 chrome foundation): dwmapi = DwmSetWindowAttribute
    # for src/ui/window_chrome.hpp (immersive dark caption attr 20 + the
    # Win11-only attrs 33 corner / 34 border / 35 caption / 38 system backdrop,
    # all fail-soft on Win10). uxtheme = SetWindowTheme ("DarkMode_Explorer"
    # dialog roots); the private ordinals 135/136 (SetPreferredAppMode /
    # FlushMenuThemes) are resolved dynamically via GetProcAddress with a
    # build>=18362 gate inside window_chrome.hpp, so no ordinal import here.
    dwmapi
    uxtheme
    d2d1
    dwrite
    dxgi
    normaliz
    ole32
    oleaut32
    windowscodecs
    # 261230: UIAutomationCore = CLSID_CUIAutomation / IUIAutomation for the
    # small-drag image-element expansion (TryExpandDragRectToImageElement in
    # win32_input.cpp); uuid = the CLSID/IID definitions it resolves.
    uiautomationcore
    uuid
)

# 270102 Wave E4-A: the canonical support modules print the product version in
# the diagnostic SESSION header. Hand the chat PRODUCT_VERSION to the engine
# repo's Emebala_common target (it falls back to its own PROJECT_VERSION when a
# consumer does not set this), keeping the log header byte-identical to the
# pre-move chat copy.
set(EMEBALA_COMMON_VERSION_STR "${PROJECT_VERSION}")

# 261111_0001 U7 (v0.10.7): consume the shared engine repository. Added AFTER
# Emebalachat_core is defined. 270102 Wave E4-B: the engine targets no longer
# link Emebalachat_core at all — the last chat-side headers they compiled
# against (config.hpp / engine.hpp) moved into the engine repo's Emebala_common
# (language_core, text_window, known_folders), so a standalone engine checkout
# builds every target on its own. Only THIS repo's Emebalachat_core still links
# the engine libraries (below).
# 270102 Wave E4-A: the genuinely generic modules (diag_logger, unicode_utils,
# vulkan_guard, model_verify_sample.hpp, script_predicates) now have their
# canonical home in the engine repo's Emebala_common target, which this repo
# links PUBLIC below. The engine CMakeLists skips its own llama FetchContent
# when the parent already provides the `llama` target; here the engine owns the
# fetch, so exactly one llama build exists per build tree.
add_subdirectory("${EMEBALA_ENGINE_DIR}" emebala_engine_build)

# The engine_host_* client/parsers moved to the engine repo (Emebala_engine_host
# static lib; PUBLIC include dir = the engine src/, so `#include
# "engine_host_client.hpp"` and the engine_core/ headers keep resolving for
# every core consumer). PUBLIC (not PRIVATE) so the include dir reaches the
# Emebalachat exe and run_tests through Emebalachat_core. Deliberately NOT
# Emebalachat_engine_core: that lib links llama PUBLIC — linking it here would
# put llama.h on the Chat exe's include path and flip translation_common.hpp's
# __has_include("llama.h") contract, breaking the llama-free Chat exe (REQ-043
# M6 T5). The engine src/ dir carries the headers WITHOUT llama.h; the llama
# symbols reach only run_tests / the engine exes through the engine targets.
target_link_libraries(Emebalachat_core PUBLIC Emebala_engine_host)
# 270102 Wave E4-A: the canonical generic support library (diag_logger,
# unicode_utils, vulkan_guard, model_verify_sample.hpp, script_predicates).
# PUBLIC so the include dir (the engine src/) and the symbols reach the Chat
# exe and every test runner exactly as the old chat copies did.
target_link_libraries(Emebalachat_core PUBLIC Emebala_common)

# REQ-043 (M6 T5, plan §V2-8.6, design §4.2): the T1 transitional llama link
# on Emebalachat_core is REMOVED — the embedded inference path (the
# TranslationManager::LlamaEngine shim, the embedded call block, the preload
# seams) is deleted, so the core library (and therefore the Chat exe) carries
# NO llama symbol and HAVE_LLAMA_CPP is undefined in its TUs. llama links ONLY
# through the engine repo's Emebalachat_engine_core (host / worker /
# test-runner targets).

# 260930_0004 (0.10.2 blind-QA catch): the .rc VERSIONINFO blocks used to
# hardcode 0,10,1 / "0.10.1", so Explorer's Properties showed 0.10.1 while the
# in-app string (EMEBALACHAT_VERSION_STR) showed 0.10.2. Both RC compilations
# are now macro-driven from PROJECT_VERSION, keeping a version bump to the
# canonical 3 places (project() here, setup.iss AppVersion, README).
# PROJECT_VERSION_{MAJOR,MINOR,PATCH} are set automatically by project().
# rc.exe's preprocessor has NO stringize operator, so the string form is passed
# pre-quoted; the numeric parts feed FILEVERSION/PRODUCTVERSION directly.
set(EMEBALA_RC_VER_OPTIONS
    "/dEMEBALACHAT_RC_VER_MAJOR=${PROJECT_VERSION_MAJOR}"
    "/dEMEBALACHAT_RC_VER_MINOR=${PROJECT_VERSION_MINOR}"
    "/dEMEBALACHAT_RC_VER_PATCH=${PROJECT_VERSION_PATCH}"
    "/dEMEBALACHAT_RC_VER_STR=\"${PROJECT_VERSION}\""
)
# 261111_0001 U7: engine_icon.rc moved to the engine repo (the engine CMake
# drives its VERSIONINFO from the engine repo's own PROJECT_VERSION).
set_source_files_properties(src/app_icon.rc
    PROPERTIES COMPILE_OPTIONS "${EMEBALA_RC_VER_OPTIONS}")

# Target 1: Emebalachat (WIN32 executable)
# REQ-R2 (session 260905_0001): the internal target name stays "Emebalachat"
# (minimal-risk: no downstream target references change), but the produced
# binary is renamed via OUTPUT_NAME to the user-facing "Emebala_chat.exe".
# src/app_icon.rc embeds the branded multi-size app icon (see that file).
add_executable(Emebalachat WIN32
    src/main.cpp
    src/app_icon.rc
)

set_target_properties(Emebalachat PROPERTIES OUTPUT_NAME "Emebala_chat")

# 261128_0001 (v0.10.11 chrome foundation): the app manifest ships as an
# RT_MANIFEST resource compiled from src/app.manifest (the `1 24` line in
# src/app_icon.rc). CMake's Ninja+MSVC link wrapper (cmake -E vs_link_exe)
# otherwise appends /MANIFEST:EMBED,ID=1, so link.exe's resource conversion
# sees TWO manifests with id 1 / lang 0x0409 (the RC-embedded one + its own
# generated one) and dies with CVTRES CVT1100 "duplicate language: MANIFEST"
# -> LNK1123. /MANIFEST:NO suppresses the linker-generated manifest and is
# also detected by vs_link_exe so it stops appending the EMBED flag; the
# RC-embedded file is then the single manifest (it already carries the
# assemblyIdentity, asInvoker, PerMonitorV2, and the Win10/11 supportedOS).
target_link_options(Emebalachat PRIVATE /MANIFEST:NO)

target_link_libraries(Emebalachat PRIVATE
    # REQ-043 (M6 T5): the T1 transitional Emebalachat_engine_core link is
    # REMOVED — the Chat exe is now llama-free (no llama/cublas/cudart symbol,
    # design §4.2). Only the shared-host client seam (in Emebalachat_core)
    # talks to the local engine, over a named pipe.
    Emebalachat_core
)

if (MSVC)
    # 270101 FIX-076 (wave1-architecture dead code 4.2.4): the Chat exe is
    # llama-free (REQ-043 M6 T5) and imports NO cublas/cublasLt/cudart/vulkan
    # symbol, so the /DELAYLOAD block that used to sit here was dead: link.exe
    # emitted 4x LNK4199 "ignoring /DELAYLOAD ... no imports found". The exe
    # needs no delay-load entry at all — vulkan_guard.cpp (Emebalachat_core)
    # probes vulkan-1.dll via LoadLibrary at startup. The DELAYLOAD wiring that
    # IS load-bearing stays on run_tests (which links llama) below.
    target_compile_options(Emebalachat PRIVATE /W4 /utf-8 /permissive-
        "$<$<COMPILE_LANGUAGE:CXX>:/Zc:char8_t->")
    # Release hardening applies PRIVATE to this target only; the /MANIFEST:NO
    # line above is untouched (pinned by 261128 chrome foundation).
    emebala_apply_release_hardening(Emebalachat)
endif()

# Target 2: Native Unit Test Runner
add_executable(run_tests
    tests/run_tests.cpp
    # 270101 Wave-C: the shared harness implementations (runner state, tag
    # filter, ReadRepoSrc/ResolveRepoFile, TestCapturePath, ...) live in
    # test_harness.cpp, compiled into every test executable including this one.
    tests/test_harness.cpp
    # 261119 E1-B2b fix R19-15b: the engine repo fences the base client's
    # SetPathsForTesting test seam behind EMEBALA_HOST_CLIENT_TEST_SEAM, so
    # production binaries carry no override entry. The FakeHost suites below
    # drive that seam, so run_tests compiles the one-shot client TU ITSELF
    # with the macro defined: its object satisfies every symbol the link would
    # otherwise pull from the engine lib's seam-free copy (static-lib members
    # are extracted only for still-undefined symbols), so the engine lib's
    # object is never pulled and Emebala_chat.exe keeps the seam-free link.
    "${EMEBALA_ENGINE_DIR}/src/engine_host_client.cpp"
)

target_link_libraries(run_tests PRIVATE
    Emebalachat_core
    # REQ-043 (M6 T1, M-1 gate directive): the test runner compiles
    # HAVE_LLAMA_CPP-guarded tests (TestP7F2GpuOffloadParams etc.) and calls
    # the moved helpers (VerifyModelSha256, IsValidModelPath, Scrub/
    # CollectControlTokenTexts, TruncateHeadTailWindow) — it now links BOTH
    # libraries. Compile + link + green run of this target is the T1
    # completion gate (Total Checks 3,012 / Failures 0, baseline-no-regression).
    Emebalachat_engine_core
    # REQ-043 (M6 T3): TestWorkerManagerStateMachine drives the seam-injected
    # WorkerManager state machine — link its library.
    Emebalachat_host_v2
    # 261122_0001 B-U3 (design-pick.md item 8b): TestOpenAiLabelFits measures
    # every template label/button under the dialog font with GDI
    # (CreateFontW/GetTextExtentPoint32W) — make the run_tests GDI dependency
    # explicit (fix-D R1-13/h, CR4 F-06: Emebalachat_core already calls
    # CreateCompatibleDC/SelectObject via the D2D layers, so gdi32 is not a
    # new subsystem; the named link is the honest declaration).
    gdi32
    # 270102 Wave E4-A: Emebala_common is listed DIRECTLY before delayimp
    # because CMake places directly-listed libraries ahead of the transitive
    # closure. vulkan_guard.cpp in Emebala_common defines the
    # __pfnDliNotifyHook2/__pfnDliFailureHook2 hooks; delayimp.lib's
    # delayhk1/delayhk2 objects define the same symbols, so an earlier scan
    # would satisfy them first and the later guard object would collide
    # (LNK2005).
    Emebala_common
    delayimp
)

if (MSVC)
    # 261128_0001 (T13): the single-file runner TU (90 .inc includes) hit the
    # COFF section ceiling (C1128) once the OpenAI-temperature suite joined it;
    # /bigobj raises the object-file section limit for THIS target only.
    target_compile_options(run_tests PRIVATE /W4 /utf-8 /permissive- /bigobj
        "$<$<COMPILE_LANGUAGE:CXX>:/Zc:char8_t->")
    if (TARGET llama)
        # P4-B1: same guarded delay-load wiring as the Emebalachat target above.
        # cublas/cublasLt/vulkan imports are present because run_tests links
        # llama; cudart64_13.dll is NOT (ggml-cuda links the static cudart), so
        # its /DELAYLOAD was dead and emitted an LNK4199 (270101 W1R warning-0).
        set(_eme_delayload_tests
            "/DELAYLOAD:cublas64_13.dll"
            "/DELAYLOAD:cublasLt64_13.dll")
        if (TARGET ggml-vulkan)
            list(APPEND _eme_delayload_tests "/DELAYLOAD:vulkan-1.dll")
        endif()
        target_link_options(run_tests PRIVATE ${_eme_delayload_tests})
    endif()
    emebala_apply_release_hardening(run_tests)
endif()

# 261111_0001 U7 (v0.10.7 engine split): the engine sources moved to the
# EMEBALA_ENGINE_DIR repo, so ResolveRepoFile() gains the engine repo as an
# additional lookup base (wide-string literal macro; backslashes normalized to
# forward slashes for macro safety). Engine-source pins keep their historical
# L"src\\..." paths; chat-side bases still win for the files that stayed.
string(REPLACE "\\" "/" _eme_engine_dir_norm "${EMEBALA_ENGINE_DIR}")
target_compile_definitions(run_tests PRIVATE
    "EMEBALA_ENGINE_REPO_DIR=L\"${_eme_engine_dir_norm}\"")
# 261119 E1-B2b fix R19-15b: see the target_sources note above — defines the
# fenced test-seam macro for EVERY TU of run_tests (the runner drives
# SetPathsForTesting, and the client TU compiled in above exposes it). The
# Emebalachat exe and Emebalachat_core never see this define.
target_compile_definitions(run_tests PRIVATE EMEBALA_HOST_CLIENT_TEST_SEAM)

# ---------------------------------------------------------------------------
# Wave-C (270101): modular per-domain test executables.
# The monolithic tests/run_tests.cpp (1.8 MB TU, 175 .inc includes, /bigobj)
# is split into four coarse domain executables so an edit recompiles one
# domain TU instead of the whole suite, and `ctest -j` can run the domains
# in parallel. Every tests/*.inc is included by EXACTLY ONE domain exe; the
# full runner `run_tests` (CoreTests) still includes all of them and stays
# registered unchanged. Domain exes mirror run_tests' link set exactly
# (Emebalachat_core + engine libs + gdi32, the engine_host_client test-seam
# TU, /bigobj, delay-loads, hardening).

# Explicit per-domain .inc distribution (target_sources / IDE visibility + the
# configure-time drift check below compares these lists against the #include
# lines of tests/tests_domain_<domain>.cpp and against the tests/*.inc glob).
set(EMEBALA_TESTS_DOMAIN_CORE_INCS
    tests/req051_capture_retry_tests.inc tests/req054_toggle_stem_tests.inc
    tests/test_isolation_pin_test.inc tests/ws1_singleword_tests.inc
    tests/paste_ledger_target_revision_tests.inc tests/target_revision_tests.inc
    tests/261231_phase1_pipeline_tests.inc tests/261231_phase2_config_tests.inc
    tests/261227_wave5b_tests.inc tests/ws2_capture_tests.inc tests/ws3_config_i18n_tests.inc
    tests/v107_lang_detect_tests.inc tests/v107_linebreak_tests.inc
    tests/system_prompt_tests.inc tests/system_prompt_editor_core_tests.inc
    tests/sp4_render_tests.inc tests/sp4_app_tests.inc tests/p1_u1_tests.inc
    tests/p2_d_tests.inc tests/r3_fix_tests.inc tests/p2_f_tests.inc tests/p2_g_tests.inc
    tests/261123_followup_tests.inc tests/270101_os_input_tests.inc
    tests/270101_services_tests.inc tests/sampling_i18n_tests.inc tests/tests_runner_meta.inc
    tests/domain_core_body.inc
)
set(EMEBALA_TESTS_DOMAIN_ENGINE_INCS
    tests/m6_engine_host_registry_tests.inc tests/m6_engine_host_manifest_components_tests.inc
    tests/m6_engine_host_worker_tests.inc tests/m6_engine_host_orchestrator_tests.inc
    tests/p2_1_asr_relay_tests.inc tests/translate_pool_test.inc tests/vram_gate_test.inc
    tests/m6_engine_host_bootstrap_tests.inc tests/m6_engine_host_embedded_removal_tests.inc
    tests/m6_engine_host_verbatim_sync_tests.inc tests/m6_engine_host_settle_tests.inc
    tests/m6_engine_host_wire_comment_tests.inc tests/req045_gguf_tests.inc
    tests/req051_engine_retry_tests.inc tests/req051_json_loader_tests.inc
    tests/req051_decode_budget_tests.inc tests/req055_live_pin_tests.inc
    tests/req056_client_policy_live_tests.inc tests/req057b_t3_dispatcher_policy_tests.inc
    tests/req058_t5_prompt_template_field_tests.inc tests/req_cp_t4_prompt_template_tests.inc
    tests/req059_user_model_prompt_tests.inc tests/req059_jinja_chat_template_tests.inc
    tests/s260930_0003_chunk_stitch_tests.inc tests/v107_engine_decode_tests.inc
    tests/req057_served_model_tests.inc tests/req_l28_pipe_candidates_tests.inc
    tests/m7_worker_manifest_naming_tests.inc tests/registry_lock_tests.inc
    tests/m1_03_refresh_tests.inc tests/m1r2_08_consent_filter_tests.inc
    tests/translate_pool_identity_pin_tests.inc tests/ws1_gates_tests.inc
    tests/261209_context_tail_tests.inc tests/261209_long_repetition_tests.inc
    tests/261231_phase2_engine_tests.inc tests/261231_custom_prompt_engine_tests.inc
    tests/v107_user_model_tests.inc tests/translation_chunker_tests.inc
    tests/translation_progress_tests.inc tests/a2_local_cancel_seam_tests.inc
    tests/sp4_wire_tests.inc tests/mutex_family_pin_tests.inc tests/p2_b_tests.inc
    tests/policy_sync_writer_tests.inc tests/policy_sync_hardening_tests.inc
    tests/gguf_profile_sampling_tests.inc tests/270102_e4b_boundary_tests.inc
    tests/domain_engine_body.inc
)
set(EMEBALA_TESTS_DOMAIN_UI_INCS
    tests/req052_ui_fixes_tests.inc tests/req053_ui_audit_tests.inc
    tests/hub_language_pair_tests.inc tests/owned_picker_input_guard_tests.inc
    tests/palette_user_language_tests.inc tests/tooltip_locale_repaint_tests.inc
    tests/tray_command_identity_tests.inc tests/tray_display_snapshot_tests.inc
    tests/261226_f9_active_desync_tests.inc tests/261226_unit_c_polish_tests.inc
    tests/261226_unit_d2_tests.inc tests/explain_spec_tests.inc tests/explain_feature_tests.inc
    tests/261229_w6_vision_explain_tests.inc tests/261229_b_image_capture_tests.inc
    tests/261230_screen_capture_tests.inc tests/261226_fix4_popover_tests.inc
    tests/261229_b_u7_image_consent_tests.inc tests/261231_image_flow_fixes_tests.inc
    tests/261231_phase1_capture_tests.inc tests/261231_phase2_ui_tests.inc
    tests/261227_motion_tests.inc tests/261227_wave2_tests.inc tests/261227_wave3_tests.inc
    tests/ws3_tooltip_tests.inc tests/v107_drag_tooltip_tests.inc
    tests/p5_language_picker_tests.inc tests/p6_ui_language_picker_tests.inc
    tests/p9a_user_languages_tests.inc tests/p9b2_user_language_menu_tests.inc
    tests/p9b3_user_language_dialog_tests.inc tests/system_prompt_ui_tests.inc
    tests/261229_0002_wave5_tests.inc tests/261226_unit_f4_tests.inc
    tests/261226_fix6_tutorial_tests.inc tests/261226_fix5b_tutorial_rewatch_tests.inc
    tests/261205_0002_heart_links_tests.inc tests/p1_u5_tests.inc tests/p1_u2_tests.inc
    tests/p2_c_tests.inc tests/p2_e_tests.inc tests/p3_c1_tests.inc tests/p3_c2_tests.inc
    tests/p3_c3_tests.inc tests/p3_c4_tests.inc tests/p3_c6_tests.inc tests/r4_fix_tests.inc
    tests/270101_ui_tests.inc tests/270101b_uia_tests.inc
    tests/261128_fix_r1_remaining_tests.inc tests/261128_fix_r1_engine_identity_tests.inc
    tests/theme_contrast_tests.inc tests/261128_main_runtime_tests.inc
    tests/261128_hub_functional_tests.inc tests/261128_hub_interaction_tests.inc
    tests/261128_fix_r1_hub_tests.inc tests/261128_fix_r2_ui_privacy_tests.inc
    tests/261128_chrome_foundation_tests.inc tests/261128_settings_tray_chrome_tests.inc
    tests/261128_core_dialog_chrome_tests.inc tests/261128_remaining_dialog_chrome_tests.inc
    tests/261129_native_color_fix_tests.inc tests/settings_hub_visibility_tests.inc
    tests/settings_hub_layout_i18n_tests.inc tests/settings_hub_theme_safety_tests.inc
    tests/261129_gguf_activation_tests.inc tests/domain_ui_body.inc
)
set(EMEBALA_TESTS_DOMAIN_NET_INCS
    tests/req045_openai_tests.inc tests/req047_tests.inc tests/req048_boot_tests.inc
    tests/req048_template_tests.inc tests/req048_cloud_tests.inc tests/req048_r2_tests.inc
    tests/req050_hf_tests.inc tests/req051_openai_tests.inc tests/f8_openai_window_tests.inc
    tests/m7_registry_merge_uninstall_tests.inc tests/m7_setup_gate_mutex_tests.inc
    tests/bt8_installer_model_pin_tests.inc tests/update_checker_tests.inc
    tests/model_download_tests.inc tests/mt3_final_fix_tests.inc
    tests/261231_phase2_routing_tests.inc tests/261231_phase2_transport_tests.inc
    tests/261231_phase2_transport_seam_tests.inc tests/account_auth_tests.inc
    tests/261230_account_gate_tests.inc tests/261226_fix1_tests.inc
    tests/telemetry_client_tests.inc tests/bt9_installer_upgrade_tests.inc
    tests/261205_display_gate_determinism_tests.inc tests/openai_profile_tests.inc
    tests/p1_u3_tests.inc tests/p1_u4_tests.inc tests/p2_a_tests.inc
    tests/r2_policy_openai_tests.inc tests/270101_netsec_tests.inc
    tests/270101_account_telemetry_tests.inc tests/270101_download_tests.inc
    tests/openai_temperature_config_tests.inc tests/openai_temperature_client_tests.inc
    tests/openai_gguf_followup_tests.inc tests/openai_ui_router_tests.inc
    tests/domain_net_body.inc
)

set(EMEBALA_TESTS_DOMAIN_NAMES core engine ui net)
foreach(_eme_dom IN LISTS EMEBALA_TESTS_DOMAIN_NAMES)
    string(TOUPPER "${_eme_dom}" _eme_dom_upper)
    add_executable(tests_domain_${_eme_dom}
        tests/tests_domain_${_eme_dom}.cpp
        tests/test_harness.cpp
        tests/test_harness.hpp
        ${EMEBALA_TESTS_DOMAIN_${_eme_dom_upper}_INCS}
        # 261119 E1-B2b fix R19-15b: same test-seam TU as run_tests (the
        # domain prologue drives SetPathsForTesting/SetCommonModelPathForTesting
        # and the FakeHost suites drive the seam-injected client).
        "${EMEBALA_ENGINE_DIR}/src/engine_host_client.cpp"
    )
    target_link_libraries(tests_domain_${_eme_dom} PRIVATE
        Emebalachat_core
        Emebalachat_engine_core
        Emebalachat_host_v2
        gdi32
        # 270102 Wave E4-A: Emebala_common before delayimp (hooks) — see the
        # run_tests note above.
        Emebala_common
        delayimp
    )
    target_compile_definitions(tests_domain_${_eme_dom} PRIVATE
        "EMEBALA_ENGINE_REPO_DIR=L\"${_eme_engine_dir_norm}\""
        EMEBALA_HOST_CLIENT_TEST_SEAM
    )
    if (MSVC)
        target_compile_options(tests_domain_${_eme_dom} PRIVATE /W4 /utf-8 /permissive- /bigobj
            "$<$<COMPILE_LANGUAGE:CXX>:/Zc:char8_t->")
        if (TARGET llama)
            set(_eme_delayload_dom
                "/DELAYLOAD:cublas64_13.dll"
                "/DELAYLOAD:cublasLt64_13.dll")
            if (TARGET ggml-vulkan)
                list(APPEND _eme_delayload_dom "/DELAYLOAD:vulkan-1.dll")
            endif()
            target_link_options(tests_domain_${_eme_dom} PRIVATE ${_eme_delayload_dom})
        endif()
        emebala_apply_release_hardening(tests_domain_${_eme_dom})
    endif()
endforeach()

# Configure-time distribution drift check (Wave-C acceptance):
#   * every tests/*.inc on disk is referenced by the #include lines of exactly
#     ONE tests_domain_<domain>.cpp (and every referenced file exists);
#   * each domain's explicit EMEBALA_TESTS_DOMAIN_<D>_INCS list matches the
#     domain cpp's #include list exactly (target_sources == distribution);
#   * the full runner tests/run_tests.cpp still references every tests/*.inc.
# Any drift fails configure.
file(GLOB _eme_all_test_incs RELATIVE "${CMAKE_CURRENT_SOURCE_DIR}/tests"
    CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/tests/*.inc")
list(SORT _eme_all_test_incs)
set(_eme_seen_test_incs "")
foreach(_eme_dom IN LISTS EMEBALA_TESTS_DOMAIN_NAMES)
    string(TOUPPER "${_eme_dom}" _eme_dom_upper)
    file(STRINGS "${CMAKE_CURRENT_SOURCE_DIR}/tests/tests_domain_${_eme_dom}.cpp"
        _eme_dom_inc_lines REGEX "^[ \t]*#include[ \t]+\"[^\"]+\\.inc\"")
    set(_eme_dom_incs "")
    foreach(_eme_line IN LISTS _eme_dom_inc_lines)
        string(REGEX MATCH "[A-Za-z0-9_./-]+\\.inc" _eme_hit "${_eme_line}")
        if (_eme_hit)
            list(APPEND _eme_dom_incs "tests/${_eme_hit}")
        endif()
    endforeach()
    list(SORT _eme_dom_incs)
    set(_eme_cmake_dom_incs "${EMEBALA_TESTS_DOMAIN_${_eme_dom_upper}_INCS}")
    list(SORT _eme_cmake_dom_incs)
    if (NOT "${_eme_dom_incs}" STREQUAL "${_eme_cmake_dom_incs}")
        message(FATAL_ERROR "Wave-C tests/*.inc drift: tests_domain_${_eme_dom}.cpp #include list differs from EMEBALA_TESTS_DOMAIN_${_eme_dom_upper}_INCS: ${_eme_dom_incs} vs ${_eme_cmake_dom_incs}")
    endif()
    foreach(_eme_inc IN LISTS _eme_dom_incs)
        string(REPLACE "tests/" "" _eme_bare "${_eme_inc}")
        if (NOT EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/${_eme_inc}")
            message(FATAL_ERROR "Wave-C: tests_domain_${_eme_dom}.cpp includes missing ${_eme_inc}")
        endif()
        list(FIND _eme_seen_test_incs "${_eme_bare}" _eme_dup)
        if (NOT _eme_dup EQUAL -1)
            message(FATAL_ERROR "Wave-C: ${_eme_inc} is included by more than one domain executable")
        endif()
        list(APPEND _eme_seen_test_incs "${_eme_bare}")
    endforeach()
endforeach()
list(SORT _eme_seen_test_incs)
if (NOT "${_eme_seen_test_incs}" STREQUAL "${_eme_all_test_incs}")
    message(FATAL_ERROR "Wave-C: domain executables do not cover every tests/*.inc (on disk: ${_eme_all_test_incs}; assigned: ${_eme_seen_test_incs})")
endif()
file(STRINGS "${CMAKE_CURRENT_SOURCE_DIR}/tests/run_tests.cpp"
    _eme_rt_inc_lines REGEX "^[ \t]*#include[ \t]+\"[^\"]+\\.inc\"")
set(_eme_rt_incs "")
foreach(_eme_line IN LISTS _eme_rt_inc_lines)
    string(REGEX MATCH "[A-Za-z0-9_./-]+\\.inc" _eme_hit "${_eme_line}")
    if (_eme_hit)
        string(REGEX REPLACE "^.*/" "" _eme_bare "${_eme_hit}")
        list(APPEND _eme_rt_incs "${_eme_bare}")
    endif()
endforeach()
list(SORT _eme_rt_incs)
if (NOT "${_eme_rt_incs}" STREQUAL "${_eme_all_test_incs}")
    message(FATAL_ERROR "Wave-C: tests/run_tests.cpp no longer includes every tests/*.inc (the full runner must keep the complete list; included: ${_eme_rt_incs}; on disk: ${_eme_all_test_incs})")
endif()


# Plan-B (REQ-B009) P6 closure C-2: the §12.2 crash-isolation pin runs in its
# OWN process (the run_tests process cannot create the SECOND concurrent
# named-pipe client — see the PLACEMENT NOTE at the top of
# translate_pool_test.inc). A tiny standalone main hosts the SAME pin +
# handshake; launched via CTest below. Links only host_v2 (the WorkerManager +
# the pool machinery the pin drives).
add_executable(crash_iso_test tests/crash_iso_test_main.cpp)
# host_v2 pulls in diag::Printf / diag::MirrorF (the ENGINEHOST/wmgr/* DIAG
# lines), which now live in the engine repo's Emebala_common (270102 E4-A);
# link the canonical module instead of compiling diag_logger.cpp/unicode_utils.cpp
# copies into this runner.
target_link_libraries(crash_iso_test PRIVATE
    Emebala_common
    Emebalachat_host_v2
    Emebalachat_engine_core
)
if (MSVC)
    target_compile_options(crash_iso_test PRIVATE /W4 /utf-8 /permissive-
        "$<$<COMPILE_LANGUAGE:CXX>:/Zc:char8_t->")
    emebala_apply_release_hardening(crash_iso_test)
endif()


# 261111_0001 U7 (v0.10.7): Targets 3/4 (EmebalaEngine -> Emebala.Engine.exe and
# EmebalaEngineGgmlTranslate -> Emebala.Engine.ggml-translate.exe + the
# worker.ggml-translate.manifest generation) moved to the shared engine repo
# (added above) with identical target/output names. CMAKE_RUNTIME_OUTPUT_DIRECTORY
# in the engine repo keeps both exes and the manifest landing in THIS build's
# root (build\Emebala.Engine.exe etc.), where the installer bundles them.

enable_testing()
add_test(NAME CoreTests COMMAND run_tests)
# Plan-B (REQ-B003) B-T1: translate-pool suite — a standalone ctest entry so
# `ctest -R translate_pool --output-on-failure` selects it (the aggregate
# CoreTests entry cannot ctest -R a sub-suite; technical gate item-7 note).
add_test(NAME translate_pool COMMAND run_tests "[translate-pool]")
# Plan-B (REQ-B004) B-T2: VRAM-gate suite — standalone ctest entry so
# `ctest -R vram_gate --output-on-failure` selects it (lowercase, matching the
# case-sensitive -R; same pattern + caveat as translate_pool above).
add_test(NAME vram_gate COMMAND run_tests "[vram-gate]")
# Plan-B (REQ-B006) B-T8: installer model-bundling pin — a standalone ctest entry
# so `ctest -R installer --output-on-failure` selects it (same pattern + caveat
# as translate_pool/vram_gate above: the pin body lives in the CoreTests
# aggregate run_tests and is tagged in its [RUN] banner).
add_test(NAME installer COMMAND run_tests "[installer]")
# Plan-B (REQ-B009) P6 closure C-2: §12.2 crash-isolation pin — a standalone
# process (see the target comment above); ctest -R crash_isolation runs just
# this pin.
add_test(NAME crash_isolation COMMAND crash_iso_test)

# Wave-C (270101): per-domain test executables - 4 new CTest entries so
# `ctest -j` (and `ctest -R tests_.*_domain`) can run the four domain TUs in
# parallel. The full runner entry `CoreTests` above stays registered until the
# integrator flips after the domain exes are green.
add_test(NAME tests_core_domain COMMAND tests_domain_core)
add_test(NAME tests_engine_domain COMMAND tests_domain_engine)
add_test(NAME tests_ui_domain COMMAND tests_domain_ui)
add_test(NAME tests_net_domain COMMAND tests_domain_net)
# Wave-C tag-argument parity on the hosting domain exe: the same [tag] filter
# contract as run_tests ([translate-pool]/[vram-gate] live in the engine
# domain; [installer] pins live in the net domain). An unmatched tag exits 5
# (zero-suite guard) and an unknown tag exits 4 before any suite runs.
add_test(NAME translate_pool_domain COMMAND tests_domain_engine "[translate-pool]")
add_test(NAME vram_gate_domain COMMAND tests_domain_engine "[vram-gate]")
add_test(NAME installer_domain COMMAND tests_domain_net "[installer]")

# Wave-C (270101) parallel-ctest isolation. Concurrent test executables share
# the ONE interactive-session clipboard (the hidden desktop is per process, but
# the clipboard is per window station), which broke clipboard-touching suites
# under `ctest -j` (win32_input hygiene checks, the FIX-B1 snapshot-replay
# guard, capture suites). Every CTest entry that runs a clipboard-touching
# suite holds the `emebala_clipboard` RESOURCE_LOCK so at most one clipboard
# holder runs at a time; tests_net_domain takes no lock and runs freely in
# parallel.
#   * CoreTests (the full run_tests runner) touches every suite AND duplicates
#     the domain executables, so it is RUN_SERIAL (runs alone) + locked.
#   * tests_core_domain: win32_input/clipboard/FIX-B1 suites live in the core
#     body slice plus 270101_os_input_tests.inc, 261231_phase1_pipeline_tests.inc,
#     req051_capture_retry_tests.inc and p2_g_tests.inc.
#   * tests_ui_domain: Explain capture suites (261229_b_image_capture_tests.inc,
#     explain_feature_tests.inc, r4_fix_tests.inc) touch the clipboard. It also
#     contains the 10,000-iteration Explain secret-shape 10s wall-clock gate;
#     parallel ctest load made that gate exceed 10s while standalone runs pass,
#     so the UI domain is RUN_SERIAL without weakening the timing assertion.
#   * tests_engine_domain: 261209_context_tail_tests.inc performs a live
#     SetClipboardText/GetClipboardText round trip (RunClipboardLiveCheck), so
#     it is locked too.
#   * The tagged entries (translate_pool / vram_gate / installer and their
#     *_domain twins) only run non-clipboard suites and stay unlocked.
set_tests_properties(CoreTests PROPERTIES
    RESOURCE_LOCK emebala_clipboard
    RUN_SERIAL TRUE)
set_tests_properties(tests_core_domain tests_engine_domain PROPERTIES
    RESOURCE_LOCK emebala_clipboard)
set_tests_properties(tests_ui_domain PROPERTIES
    RESOURCE_LOCK emebala_clipboard
    RUN_SERIAL TRUE)
