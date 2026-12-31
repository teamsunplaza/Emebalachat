# AGENTS.md — Emebalachat

Guidance for AI coding agents working in this repository. Read this first; it summarizes what the project is, how to build/test it, and the conventions that keep the codebase consistent.

## Project Overview

**Emebala Chat** is a native Windows 10/11 x64 real-time translation application (v0.10.14, MIT license). The user types in their own language, presses Enter, and the typed text is erased and replaced with its translation in place — no clipboard pollution, no copy-paste workflow. It is written in **pure C++20 against raw Win32 APIs** (no frameworks, no Electron, no Qt): Direct2D/DirectWrite for UI, WinHTTP for networking, WinMM for audio, `WH_KEYBOARD_LL`/`WH_MOUSE_LL` low-level hooks for input interception.

Key product facts:

- **Translation routes**: a local engine served by the shared per-user host (`Emebala.Engine.exe` orchestrator + `Emebala.Engine.ggml-translate.exe` worker, one unified family name since session 260930_0003, llama.cpp tag `v1.0.0` / build `b12359` loading Tencent Hy-MT3-1.8B, Q8_0 GGUF, ~1.9 GB, Apache-2.0, CUDA GPU offload with CPU fallback; legacy Hy-MT2 remains supported after a declined or failed migration), Google Translate through a direct async WinHTTP client (no API key), and a user-configured OpenAI-compatible WinHTTP client. The Chat app itself carries **no embedded inference**: its exe is llama-free, and local serving fails over through one-click repair → consent-gated cloud → explicit unavailability notice. Engine selection is `auto` / `local` / `google` / `openai` / `user_gguf` via `config.json`. The settings hub (0.10.10+, six tabs since 261226_0001 T1-IA: General / Languages / Engines & Models / Features & Prompts / Account & Privacy / Advanced; `kHubTabCount` = 6, `kHubItemCount` = 99, `kHubPageControlCount` = 96, section cards painted inside `HubPageHostSubclass` with zero new HWNDs) consolidates runtime toggles, engine/language settings, hotkeys, logging, prompts, account/telemetry, and sampling. RT-C (260926_0003): the translate worker auto-gates its GPU offload on the free local VRAM at worker start (DXGI `IDXGIAdapter3::QueryVideoMemoryInfo`, threshold 1.5 GiB; below → CPU leg directly, protecting a co-resident Listener ASR worker's VRAM on 8 GB-class cards). `EMEBALA_MT_GPU=0/1` overrides (inherited environment).
- **The shared engine lives in its own repository** (v0.10.7, 261111_0001 U7): the orchestrator host, the ggml-translate worker, the llama-coupled `Emebalachat_engine_core` library, and the `engine_host_*` client/parsers moved to a sibling checkout `../Emebala_engine` (relative to this repo root) and are consumed via `add_subdirectory` (`EMEBALA_ENGINE_DIR`). Emebala Listener/Reader consume the same engine repo. See "The shared engine repository" below.
- **Sampling authority (v0.10.11, 261128_0001)**: the local/user-`.gguf` sampling quad (`temperature`/`top_p`/`top_k`/`repetition_penalty` in `config.json`) reaches the engine through `src/engine_client_policy_sync.cpp` — a merge-only, cross-process-locked, atomic writer into the family-shared `%LOCALAPPDATA%\Emebala\Common\engine_client_policy.json` under `clients."emebala-chat".sampling` (sibling sections and unknown keys preserved; fail-closed statuses; the 1 MiB document cap gates BOTH the read and the merged output before the atomic write (261128_0001 fix round 2 R2-09 / round 3 R2-11, `DocumentTooLarge`, bytes untouched); value-equality no-op; the hub REFUSES the whole apply, switches to the Advanced tab and focuses the `SettingsSamplingSyncFailed` row (261128_0001 fix round 2 R2-01: the reason must be on the page the user is looking at) when the sync fails; startup sync failure is shape-only-logged and never blocks). The engine host additionally resolves a per-model `SamplingProfile` from the model registry for chat user-`.gguf` jobs (precedence: model profile > chat client policy > compiled-in defaults; app-added models are seeded with the Balanced quad by `BuildUserGgufModelEntry`). The settings hub exposes presets Accurate (0/0.6/20/1.0) / Natural (0.7/0.6/20/1.05) / Balanced (0.3/0.85/40/1.05) / Custom. The OpenAI engine carries a separate opt-in pair (`send_temperature` default false / `temperature` default 0.2 clamped [0,2], inside the `openai` block AND per `openai_profiles` entry): while off, request bytes are pre-session-identical; `top_p`/`top_k`/`repetition_penalty` are never sent to OpenAI; reasoning-model names omit the key and a 400 retries once without it.
- **Privacy-first design**: the app operates no servers; cloud translation is consent-gated; clipboard use is RAII snapshot/restore with Windows Clipboard History exclusion formats; diagnostic logging is OFF by default and shape-only unless `diag_log_content` is explicitly enabled, and a consent change made in the settings hub reaches the runtime logger the moment the apply lands (withdrawal is never deferred to a restart; if the apply's own `SaveToFile()` fails, the **runtime keeps the pair the checkboxes visibly show** so consent fails CLOSED — a withdrawn content consent is never restored ON mid-session, an unpersisted grant stays live — 261128_0001 fix round 4 R2-16; only the in-memory config pair reverts to the surviving file, so the next start re-applies exactly the file; and a hub reopened after such a refusal re-seeds the two checkboxes from the `diag::` runtime gates rather than the reverted config fields, so the dialog can never contradict the logger — 261128_0001 fix round 5 R5-03) and the hub stays open with the `SettingsSaveFailed` caption on the status row, never the sampling-sync wording — 261128_0001 final-completion.
- **Native dark chrome (v0.10.11, 261128_0001)**: `src/app.manifest` (RT_MANIFEST id 1 via `src/app_icon.rc`, shipped with `target_link_options(Emebalachat PRIVATE /MANIFEST:NO)` — removing that flag breaks the link with CVTRES CVT1100) declares ComCtl32 v6 + PerMonitorV2 + asInvoker; `src/ui/window_chrome.hpp` wraps the DWM dark-caption attrs (20 @ build ≥ 18362; 33/34/35 @ ≥ 22000; 38 @ ≥ 22523) and the uxtheme dark entries (ordinals 135/136 resolved via GetProcAddress, gated ≥ 18362) — all fail-soft, so Win10 keeps its light caption; every native dialog/menu surface adopts it (no custom title bar, IME/UIA stay native). Theme tokens lifted `text_dim` to WCAG AA on all 3 themes (pinned by `tests/theme_contrast_tests.inc`), badge/tooltip/drag-icon draw clip-free shadow halos (`shadow_pad_dip`), and the settings hub pumps through `IsDialogMessageW` with an IME-swallowing hotkey-capture subclass.
- **107 translation targets plus Auto Detect** in one 108-row language registry (`kAllLanguages`), each row carrying an `engine_mask` capability column: the built-in local model offers 102 targets with Hy-MT3 or its original 38 when legacy Hy-MT2 is retained (BS/TI/DZ/MAI/GOM are cloud-only rows the local model does not serve), Google offers 102 (BO/NN/WAR/KK-ARAB/MN-MONG have no Google bit), and OpenAI-compatible / user-`.gguf` engines offer all 107. The 18 appended rows are NN/GD/LB/MT/YI/TK/TT/BA/JV/SU/CEB/WAR/SO/MG/KU/CKB/KK-ARAB/MN-MONG. KK/MN remain Cyrillic rows; KK-ARAB/MN-MONG are separate script variants. The 10 RTL codes are AR/FA/UR/HE/UG/PS/SD/YI/CKB/KK-ARAB (`kRtlLanguageCodes` in `src/bidi_utils.cpp`, 10 of the 107 targets); chrome mirroring note — under an RTL UI locale the shared chrome painters flip leading edges and text through `IsRtl` (`dialog_chrome_kit.hpp`, 261227 5A) without any `WS_EX_LAYOUTRTL` window style. This is a capability count, not a uniform 102-by-102 quality claim. Menus list `GetLanguagesForEngine(...)` views and `LocalPairReliable` reads the same masks. UI string tables exist for all 89 locales (Korean and English plus 87 non-KO/EN tables); `StringId`'s `EnumCount` (`src/i18n.hpp`) is **493** (Wave-5 unit 5B added `AboutFreeAccountSync`, `HubExplainFallbackCaption`, `HubExplainHotkeyCaption`; 261230 added `ExplainScreenImageOffer`, `AccountPortalBtn`, `AccountPortalOpenFailed`, `FeatureLoginRequiredHint`, `AccountSupporterTabHint`, `ExplainVisionUnknownTitle`, `ExplainVisionUnknownBody`, `ExplainVisionUnknownTrust`, `SystemPromptLocalReferenceNote`, `PromptReferenceSourceSlot`), and the 87 non-KO/EN tables render 253-264 strings in English draft, including the host-unsupported notice, prompt-editor tabs, mode/preset controls and truth panels, heart link, and unavailable/family-only/unknown model labels added in v0.10.12. Installer UI in 32 languages.
- **Bundled model and migration (v0.10.12)**: canonical `Hy-MT3-1.8B-Q8_0.gguf`, 1,908,528,448 B, publisher SHA `03e246991a57d31fe01ac203331e032eabd327ffd0098e570411b811f6119af8`, revision-pinned URL. The known-model identity table keeps Hy-MT2 as the second row. Ask only when legacy MT2 is present and valid MT3 is absent. Accept migrates; decline/failure keeps MT2; silent installs keep MT2 unless `/MT3REPLACE=1`. Never silently delete the legacy file. The app offers the same migration later. `hymt2-official` remains the compatibility prompt alias; advanced variants stay inactive. MT3 and MT2 share the chat template and 8192 context length, and sampling presets are unchanged. The served local language view is model-conditional: 102 targets with MT3, 38 with retained MT2.
- **System prompts (v0.10.12, remediated two-tab editor)**: `system_prompt_v1` is additive. Five scopes are common, OpenAI global, local, user-GGUF, and each named OpenAI profile. Keys are `system_prompt` and `system_prompt_override` (`custom`/`builtin`). Absent keys inherit and emit nothing. Lone text preserves legacy Custom; `custom` plus empty text means Empty (send none). Precedence is active profile > OpenAI global > common > built-in, or local/user-GGUF scope > common > no system message. Custom renders `{source}`/`{target}` per request. Editor limit is 4000 UTF-16 code units; load/write cap is 16,384 UTF-8 bytes on code-point boundaries. Over-cap saved text is displayed in full but cannot be applied. Present empty/unknown/whitespace-suffixed/mistyped overrides are Invalid, authoritative, stop inheritance, are never shortened into valid text, and refuse saves until explicitly repaired while preserving source bytes. The hub and named-profile editors have exactly two tabs, defaulting to `Edit`: Tab 0 holds the selectors, text, and preset controls; Tab 1 (`Active status & defaults`) holds three scrollable read-only panels for the saved effective preview, built-in/default/reference/rules, and full preset inspection. The saved panel from `system_prompt_editor_core::BuildView` names the winner/profile and mode, never an unsaved draft; a separate dirty marker clears after Apply. OpenAI displays its built-in `system` instruction separately from the `user` message and labels its explanatory schematic as non-wire text. Local/User-GGUF explicitly have no additional system prompt; the hub's Local/Common panel shows the official Hy-MT3 user-message instruction verbatim as a separate reference, while User GGUF follows its own template. One shared `system_prompt_presets` bank holds exactly three empty-by-default `{name,text}` slots for all scopes/profiles. A single selector replaces nine numbered buttons, with shared `Load`, `Save`, and `Clear` actions. Names cap at 96 UTF-8 bytes, text at 16,384; absent banks emit nothing, touched nonempty banks retain three positions, and clear-all writes `[]`. Malformed/extra/over-cap entries block saves. Load copies into a Custom draft requiring Apply; Save-current and Clear persist the selected bank slot immediately without changing scope state or saved winner; failed writes roll the slot back. Presets are storage only and never alter default request bytes. Plaintext scope and preset text is sent to the selected engine/provider with every request once applied; secrets are prohibited. Google never receives it and always shows non-applicability. A custom local/User-GGUF winner carries the unsupported-host caveat, not a claim of decode-level application. Official Hy-MT3 defaults and sampling stay unchanged, and no adapted/official candidate was activated or A/B tested. Settings and About carry heart support links labeled Support on Gumroad / Gumroad에서 응원, opening `https://teamsunplaza.gumroad.com/l/emebala` without donation wording in product UI. Coverage: `system_prompt_tests.inc`, `system_prompt_editor_core_tests.inc`, `system_prompt_ui_tests.inc`, `openai_profile_tests.inc`, `261205_0002_heart_links_tests.inc`, `sp4_wire_tests.inc`, `sp4_render_tests.inc`, `sp4_app_tests.inc`.
- **Built-in model identity (v0.10.12, session 261206_0001/261207_0001)**: `BuiltinModelIdentity` is a typed four-state value, `kOfficialStemKnown`, `kFamilyOnly`, `kAbsent`, or `kUnknown`, resolved from one cached registry snapshot plus live official-file probes. Official Canonical/Legacy choices use only `Hy-MT3-1.8B-Q8_0` / `Hy-MT2-1.8B-Q8_0` stems and the short labels `Hy-MT3 1.8B` / `Hy-MT2 1.8B`; FamilyOnly/Absent/Unknown use separate localized labels and never infer a stem from a filename prefix or quantization suffix. Display identity fails closed, while the capability resolver independently preserves the legacy-MT2 38-target route and the unchanged genuine-Absent 102-target default. The tray menu, settings-hub engine combo, and prompt model line derive from this typed identity. The prompt line adds the official stem, and User GGUF never falls back to a built-in stem. Successful model download/migration refreshes the engine, tray, and open hub; hub re-show refreshes the engine combo, layout, and open prompt editor, and the tray reads the current identity when its menu opens. Read/parse registry errors are retried rather than cached; model-file existence is not cached.
- **Language/input fixes (v0.10.13, session 261209_0001)**: tray language rows carry typed, globally unique per-menu-build command ids (`TrayCommandTable`; dispatch is one `ResolveTrayMenuAction` lookup, no numeric band arithmetic); while the searchable language picker is the owned foreground window, Enter/IME/hotkeys never reach the translation pipeline and each picker session resets pending translation state; the hub Languages page has explicit Source/Target rows whose picks commit immediately (Cancel never rolls them back) and refresh the open hub live after commits and UI-locale changes; registered user languages appear as picker rows for translation targets only (never UI locale); the paste ledger records `Snapshot::type_target_revision`, so a typing-target change forces re-translation of unchanged text (the drag pin moves only on an actual explicit drag-target value change); tray display state is a mutex-guarded `TrayDisplaySnapshot` with GUI-only `Shell_NotifyIconW` application (`WM_TRAY_APPLY_STATUS`); the engine strips terminal orphan `</context>`/`</context_translation>` closers at the output boundary (shared engine stamp `0.10.13.r22`), leaving the leading-context parser, request bytes, and stop policy unchanged; the engine accepts bounded source-mirrored repetition with a source-plus-chunk allowance, caches source analysis per request, and bounds repetition scans; the T5 host-routing suite pins no-spawn and runs wall-clock bounded, with opt-in `EMEBALA_TEST_WATCHDOG_SEC` reaping.
- The produced binary is `Emebala_chat.exe` (CMake target name is `Emebalachat`; rename is via `OUTPUT_NAME`).

## Technology Stack & Runtime Architecture

- **Build system**: CMake ≥ 3.24 + Ninja (MSBuild also possible), MSVC v143 (VS 2022), C++20, static CRT (`/MT`), `/W4 /utf-8 /permissive-`, `/Zc:char8_t-`.
- **Dependencies**: llama.cpp is fetched at configure time via `FetchContent` (pinned tag `v1.0.0` / build `b12359`, static libs) — the fetch, the CUDA backend selection (sm_75/86/89/120), the Vulkan auto-enable (`EMEBALA_VULKAN` option, default ON; auto when the Vulkan SDK with `glslc` **and** the `SPIRV-Headers` CONFIG package are both found, which v1.0.0's ggml-vulkan requires, else CUDA-only with a warning — never a hard fail), and the R18 third-party warning isolation are owned by the engine repo's CMakeLists since the v0.10.7 split. No other third-party libraries.
- **Targets**: the chat app owns three targets in the root `CMakeLists.txt`:
  - `Emebalachat_core` — static library with all chat-side `src/` modules except `main.cpp`. Links `Emebala_engine_host` PUBLIC (the engine repo's host-client/parsers lib), so every core consumer resolves the engine headers; carries no llama symbol.
  - `Emebalachat` — `WIN32` executable → `Emebala_chat.exe` (links core only; no llama symbol).
  - `run_tests` — unit-test console runner, registered as CTest `CoreTests`.
  The engine repo (added via `add_subdirectory("${EMEBALA_ENGINE_DIR}" emebala_engine_build)`) owns four more with identical target/output names: `Emebalachat_engine_core` (llama-coupled inference lib; the only llama-linking target), `Emebalachat_host_v2` (orchestrator modules), `Emebala_engine_host` (engine_host_* client-side sources, PUBLIC include dir = the engine `src/`), `EmebalaEngine` → `Emebala.Engine.exe`, and `EmebalaEngineGgmlTranslate` → `Emebala.Engine.ggml-translate.exe` (also emits its per-family manifest `worker.ggml-translate.manifest`; M7 A-1 scheme `worker.<family>.manifest`; skipped entirely in no-llama builds). The engine exes land in this build's root (`build\`), where the installer bundles them.
- **DLL loading**: CUDA (`cublas64_13`, `cublasLt64_13`, `cudart64_13`) and Vulkan (`vulkan-1.dll`, only when ggml-vulkan was built) are **delay-loaded** so machines without GPU drivers fall back to CPU instead of failing at startup. `main.cpp` calls `SetDllDirectoryW(L"")` at startup to close the CWD DLL-hijack vector (do NOT pass NULL — that restores the CWD in the search order; do NOT use `SetDefaultDllDirectories` — it drops PATH and breaks CUDA resolution). `src/vulkan_guard.cpp` adds a delay-load failure hook plus a loader probe that keeps the ggml Vulkan backend out of the registry on driverless machines.
- **Runtime data flow**: keyboard hook (dedicated message-pump thread) → synthetic-event filter (randomized per-process `EXTRA_INFO_MARKER` in `dwExtraInfo`) → pipeline worker thread → IME flush → select line / Ctrl+C → smart-bypass filter (URLs, numbers, emojis, script mismatch, same-language) → engine router → (local) `engine_host_client` over `\\.\pipe\emebala-engine` (canonical) or `\\.\pipe\emebala-engine-v1` (frozen v1 alias), orchestrator spawns the `ggml-translate` worker on demand → or (cloud) WinHTTP Google client → set clipboard + Ctrl+V with RAII clipboard restore → Direct2D badge/tray/tooltip update.
- **Config**: canonical file `%LOCALAPPDATA%\Emebalachat\config.json` (one-shot migration from a legacy config next to the exe). Template in `config.example.json`; full reference in `README.md` §"Configuration Reference".

## Code Organization

```
CMakeLists.txt          # chat-side build definition (single file, heavily commented);
                        # add_subdirectory()s the engine repo (EMEBALA_ENGINE_DIR)
src/                    # chat-side production C++20 sources; one module per .hpp/.cpp pair
  main.cpp              # entry point: single-instance mutex, privacy notice, message loop
  version.hpp           # version string source of truth (stringizes EMEBALACHAT_VERSION_STR)
  hook.cpp / hook.hpp   # low-level keyboard hook, Enter pipeline gating
  worker.cpp / worker.hpp  # background pipeline worker thread + task queue
  engine.cpp            # engine router (shared engine host / Google / OpenAI-compatible; no embedded llama)
  engine.hpp            # TranslationManager contract; re-exports the engine-repo
                        # helper/protocol headers (kPinnedModelFilename, host client)
  google_translate.cpp  # async WinHTTP Google Translate client
  smart_bypass.cpp      # non-translatable content filter
  win32_input.cpp       # key injection + RAII clipboard manager
  unicode_utils.cpp / bidi_utils.cpp  # UTF conversion, script classification, RTL
  i18n.cpp / config.cpp # UI strings (89 langs) + config serialization / 108-row
                        # language registry with per-engine capability masks
  language_alias.cpp / language_alias.hpp  # generated alias matrix + SearchLanguages
                        # matcher (code / native / English / exonym / script)
  diag_logger.cpp       # opt-in per-run diagnostic log (shape-only by default)
  model_verify_sample.hpp  # shared R1-19 content sample (consumed by the engine repo too)
  engine_client_policy_sync.cpp # shared sampling-policy merge/atomic writer
  gguf_validator.*      # registration-time GGUF header gate (llama-free)
  openai_compatible_client.* # OpenAI-compatible WinHTTP/SSE client
  translation_coordinator.* # cross-engine translation coordination
  translation_history.hpp # 10-entry, memory-only translation history
  user_language_probe.*  # first-use capability-probe runner (one fixed sentence,
                        # verdict cached per engine+model on the user entry)
  sound.cpp / sound_synth.hpp / mouse_hook.cpp / vulkan_guard.cpp / hook_thread.hpp / tray_toggle_debounce.hpp
  ui/                   # Direct2D presentation layer
    badge.cpp  tray.cpp  tooltip.cpp  drag_icon.cpp  about_window.cpp
    language_search_palette.cpp  # searchable language picker (WS_POPUP + EDIT + LISTBOX)
    user_language_dialog.cpp  # "add my language" dialog (typed names -> resolved code + inferred script)
    user_language_manager_dialog.cpp  # "My languages" manager (probe badge, evidence, retest, override)
    layered_renderer.cpp  asset_loader.cpp  dpi.cpp  (Per-Monitor V2 DPI)
    d2d_context.*  # shared D2D/DWrite/WIC factory owner + CardBrushCache (261227 W1)
    motion.hpp  anim_scheduler.hpp  # Spring1D/Tween easings + one coalesced auto-kill animation tick
    typography.hpp  icons.hpp  # shared text-format cache + glyph/icon resources
    dialog_chrome_kit.hpp  # shared secondary-dialog chrome (SetWindowSubclass-based, zero OWNERDRAW)
    gguf_model_manager_window.*  # engine_host_settings_window.* RETIRED (261226_0001 T1-IA; shim-level
                        # references only — its single control is the hub's kIdWarmupCombo)
    openai_settings_window.*  model_download_dialog.*
    builtin_model_identity.hpp  # typed official/family-only/absent/unknown identity
    system_prompt_editor_core.* # shared built-in/effective/draft prompt truth core
    settings_hub_window.*  settings_hub_chrome.hpp  settings_hub_chrome_selfcheck.cpp
    theme.hpp  window_chrome.hpp  # theme tokens + native dark chrome
    translation_editor_window.*  # in-memory correction/re-translate editor
tests/run_tests.cpp     # single-file unit test suite (~24,527 measured v0.10.14 NONLIVE checks;
                        # count is environment-conditional), links
                        # Emebalachat_core + the engine-repo libs (+ m6_engine_host_*.inc,
                        # m7_*, req0xx_*.inc suites); ResolveRepoFile() falls back to the
                        # engine repo (EMEBALA_ENGINE_REPO_DIR) for engine-source pins
installer/              # Inno Setup 6 packaging (setup.iss, README.md, languages/, assets/)
tools/                  # Python/PowerShell verification & gate scripts (see below)
tools/e2e/              # interactive-desktop E2E harness (Notepad + real app)
```

### The shared engine repository (v0.10.7 split, 261111_0001 U7)

The engine half of the product lives in a sibling checkout, default
`../Emebala_engine` relative to this repo root (`EMEBALA_ENGINE_DIR`, overridable with
`-DEMEBALA_ENGINE_DIR=<path>`; the configure fails with a clear error when the
path has no CMakeLists.txt). Configuring this repo executes that checkout's
CMakeLists through `add_subdirectory`, so `EMEBALA_ENGINE_DIR` (default or `-D`
override) is a code-execution trust input: point it only at a trusted engine
checkout. What lives there: `src/engine_core/` (llama-coupled
inference), `host_main.cpp` + `host_v2_*` (the orchestrator),
`ggml_translate_worker.cpp`, `worker_protocol.hpp`, all `engine_host_*` modules,
`engine_host_protocol.hpp`, `single_slot_worker.hpp`, `overlapped_io_util.hpp`,
and `engine_icon.rc`. What stays here: the app, its pipeline/UI, the engine
router (`engine.cpp`), and the support library the engine compiles against
(`Emebalachat_core`: diag_logger, unicode_utils, config, engine.hpp,
smart_bypass, model_verify_sample.hpp, vulkan_guard).

- Emebalachat's CMakeLists defines `Emebalachat_core` FIRST, then
  `add_subdirectory("${EMEBALA_ENGINE_DIR}" emebala_engine_build)`, then links
  `Emebala_engine_host` PUBLIC — engine headers resolve for every core consumer
  without putting `llama.h` on the Chat exe's include path (linking
  `Emebalachat_engine_core` into core would flip translation_common.hpp's
  `__has_include("llama.h")` contract and break the llama-free exe).
- The engine repo's CMakeLists owns the llama FetchContent (+ CUDA/Vulkan/R18)
  and skips it when the parent already provides the `llama` target — exactly
  one llama build per build tree. It is standalone-CONFIGURABLE on its own; a
  full standalone build needs a consumer's support library, so build it through
  this repo (or Listener/Reader).
- Engine-source pins in `tests/` resolve through `ResolveRepoFile`, which tries
  the chat repo first and then the engine repo (compiled-in
  `EMEBALA_ENGINE_REPO_DIR` from the same cache var).
- Engine binaries still land at `build\Emebala.Engine.exe`,
  `build\Emebala.Engine.ggml-translate.exe` and
  `build\worker.ggml-translate.manifest` (engine-repo
  `CMAKE_RUNTIME_OUTPUT_DIRECTORY` = the consumer build root) — the installer
  bundles them by those paths.
docs/                   # session reports, ADRs, release checklist (LOCAL ONLY — gitignored)
assets/                 # logos/icons (PNG/ICO) used by the app and installer
```

## Build & Test Commands

Run from an **x64 Native Tools Command Prompt for VS 2022** on Windows 10/11 x64:

```powershell
# Configure (fetches llama.cpp through the engine repo; requires Git + network
# on first run, and the engine checkout at EMEBALA_ENGINE_DIR)
cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DENABLE_LLAMA_FETCH=ON

# Build
cmake --build build --config Release
# Outputs: build\Emebala_chat.exe, build\run_tests.exe, plus the engine-repo
# targets at build\Emebala.Engine.exe, build\Emebala.Engine.ggml-translate.exe
# and build\worker.ggml-translate.manifest

# Unit tests (or: ctest --test-dir build)
.\build\run_tests.exe
# Require "Failures: 0" and ">>> ALL CORE TESTS PASSED SUCCESSFULLY! <<<"
# Total Checks is environment-conditional (24,527 on the hidden test desktop in the current NONLIVE run),
# not an exact acceptance count.
```

`ctest --test-dir build` runs `CoreTests` plus the translate-pool, VRAM-gate,
installer, and crash-isolation suites (**5/5** in the final r16 run, session
261209_0001). Independent acceptance probes passed **134/134**. The r17 final
installed app, host, and worker hashes match the r16 build, and independent
checks through the running installed host and worker passed **7/7, exit 0**
with the installed legacy Hy-MT2 model. The exact 24,012-unit REQ-R01 input
completed with **4,131 output units, 21 non-empty lines, and 10,293 ms**,
followed by a successful normal translation; context-injected and
no-context outputs contained no orphan closers. The post-install stock run
with `EMEBALA_261209_LIVE=1` measured **21,075 checks, 0 failures, exit 0**,
but its Hy-MT3-assertion blocks were skipped because no MT3 GGUF is installed
and are not counted as live PASS. The r17 installed MT2 checks supply the
equivalent real host/worker completion evidence. All four installer gates
passed again in r17, including the display-text gate on a private desktop,
and the final installer compiled successfully. Interactive desktop E2E and
final visual/manual QA remain unverified.

Useful variants:

- `-DENABLE_LLAMA_FETCH=OFF` — CPU-only build without fetching llama.cpp (defines no `HAVE_LLAMA_CPP`; the app then effectively runs cloud-only; the worker target is skipped).
- `-DEMEBALA_VULKAN=OFF` — force CUDA-only even when the Vulkan SDK is installed.
- `-DEMEBALA_ENGINE_DIR=<path>` — point at a different checkout of the shared engine repo (default `../Emebala_engine` relative to this repo root).
- Standalone engine-repo configure (dry checks): `cmake -S ../Emebala_engine -B <probe> -G Ninja -DCMAKE_BUILD_TYPE=Release -DENABLE_LLAMA_FETCH=ON` (see the engine repo README/AGENTS).
- Separate build trees exist for special configs (`build_gpuoff`, `build_gputest`, …); `build*/` is gitignored.
- **E2E harness** (requires an interactive desktop session — SendInput + real foreground windows; cannot run headless/CI): `python tools\e2e\req027_e2e.py all` (14 scenarios incl. the `autosend_newline` re-baseline scenario added in session 261121_0002 — `all` is positional, not a `--all` flag; individual: `python tools\e2e\req027_e2e.py <scenario>`). Exit policy: 0 = all PASS, 1 = any FAIL, 2 = no FAIL but INCONCLUSIVE, 3 = harness error or config-restore mismatch; `--skip-tray-scenarios` skips the two structurally-INCONCLUSIVE tray scenarios. Built app must exist at `build\Emebala_chat.exe`. Python 3.8+, stdlib only. The harness pins a temporary config fixture (runtime `config.json`, restored byte-verbatim) and replays its parser headlessly against saved evidence logs.
- **Installer gates (mandatory before any installer build/release):**
  - `python tools/check_installer_encoding.py` — encoding gate for all `.iss`/`.isl` text inputs (UTF-8 rules + Inno ≥ 6.4 version guard). Non-zero exit = do not build.
  - `python tools/check_installer_display_text.py` — display-layer mojibake gate (compiles a probe wizard per language and reads memo text back). Non-zero exit = do not ship.
  - `python tools/check_uninstall_contract.py` — static re-derivation of the shared-engine uninstall contract, including the M7 A-3 registry-aware bundled-only cleanup invariants (the pre-A-3 blanket `DelTree` trips the gate). Non-zero exit = do not ship.
  - `python tools/check_installer_mt3_state.py` — mandatory MT3 installer state gate. CHECK 1-6 cover model identity, consent/state wiring, and the FP1 external declaration contract. The external scanner must report `found 0; external declarations scanned=11`, its self-test must PASS, and any non-zero exit means do not build. Depth-3 unclosed echo remains intentionally fail-closed in v0.10.12.
  - **GitHub release-notes gate (fail-closed in the app; session 261104_0001 lesson)**: before publishing a release, run `python tools/check_release_notes.py --tag vX.Y.Z --file installer\output\Emebalachat_Setup_X.Y.Z.exe --notes <notes-file>`; after publishing, re-run without `--notes` (live mode). The release NOTES body must carry a line whose first non-blank content is `SHA256:` + exactly 64 hex chars equal to the setup exe's real hash (`certutil -hashfile <exe> SHA256`), or the in-app updater refuses the download with "다운로드한 파일이 손상되었습니다". Generating the notes straight from CHANGELOG.md drops this line — do not skip the gate. Full procedure: `docs/RELEASE-CHECKLIST.md` §3.
  - Then: `& "C:\Program Files (x86)\Inno Setup 6\ISCC.exe" installer\setup.iss` → `installer\output\Emebalachat_Setup_0.10.14.exe`. (ISCC lives wherever Inno Setup 6 was installed — `check_installer_encoding.py` prints the detected Inno dir, e.g. a per-user `AppData\Local\Programs\Inno Setup 6` — use that `ISCC.exe`.) The installer bundles `build\Emebala.Engine.exe` **and** `build\Emebala.Engine.ggml-translate.exe` + `build\worker.ggml-translate.manifest` (the mandatory engine bundle, per-family manifest scheme — M7 A-1; a missing worker exe fails the compile even in no-llama builds; the worker carries the unified family name since session 260930_0003). REQ-L32 P2-2 (session 260925): the installer ALSO stages the Listener-owned ggml-asr pair + CUDA 13.3 runtime DLLs from `installer\bundled\engine\` (git-ignored, populated at release time per `installer\README.md` §2b; `skipifsourcedoesntexist` + the `SharedSlotReplaceDecision` staged gate) — the Chat installer is a NON-owner of that slot: first-install coverage only, never replaces an existing store file (G3). Inno Setup 6.4+ is a hard requirement (enforced by a compile-time `#error`).

## Development Conventions

- **Language & style**: C++20, RAII throughout, `snake_case` files with paired `.hpp/.cpp`, includes grouped with explanatory trailing comments (`// R6 B1: ...`). No external coding-style file exists — match the surrounding code.
- **Wave-1/2 UI conventions (261227_0001)**: the build is non-UNICODE with explicit-W APIs — NEVER add `#define UNICODE`/`_UNICODE` to a TU; call the `...W` entry points directly and build resource cursors/icons with `MAKEINTRESOURCEW` (e.g. `LoadCursorW(nullptr, MAKEINTRESOURCEW(32512))`). Every overlay animation goes through `ui::AnimationScheduler` (`src/ui/anim_scheduler.hpp`: it auto-kills its timer when the last entry settles, so reduced motion leaves zero sustained timers — no ad-hoc `SetTimer` loops in overlays; motion primitives live in `src/ui/motion.hpp`). Any test that must show a window uses the helpers in `tests/show_offscreen_helper.hpp` (see Testing Strategy). Builder subagents use only the configured model pool for this repo; they must not hand-pick models.
- **Comment annotations**: changes are tagged with requirement/session IDs in comments, e.g. `REQ-006`, `P4-B1`, `R18`, `P5-F1`, and session slugs like `260909_0004`. Keep these tags when editing the code they annotate; add a tag referencing the design doc/decision when making a non-trivial change. Session reports live under `docs/<YYMMDD>_NNNN_session_<slug>/` as `HHMMSS_<type>-<topic>.md` files; each session folder typically has a `decisions.md`.
- **Version bump procedure**: `CMakeLists.txt` `project(... VERSION x.y.z)` is the build's single source of truth (`version.hpp` stringizes `EMEBALACHAT_VERSION_STR` and must receive it UNQUOTED). Mirror the release identity in `installer/setup.iss` `AppVersion`/`OutputBaseFilename`, `README.md` badges/download text, and the matching `CHANGELOG.md` release entry.
- **Third-party warning isolation (R18)**: never loosen warning flags on project code to silence llama.cpp/ggml noise. The isolated set (`llama ggml ggml-base ggml-cpu ggml-cuda ggml-vulkan common llama-common`; v1.0.0 renamed upstream's `common` target to `llama-common`, so both names are listed and the `if(TARGET)` guard makes the absent one a no-op) carries `/W0 /wd4244 /wd4267` (MSVC) and `--diag-suppress=177` (nvcc) plus SYSTEM-include remapping, applied in the engine repo's `CMakeLists.txt` since the v0.10.7 split. Project TUs keep `/W4`.
- **Installer memo pages**: any text passed to `CreateOutputMsgMemoPage` (About/Guide wizard pages) MUST go through the RTF-safe `MessageLines()`/`ToRtf()` in `setup.iss` `[Code]` — never assign plain non-ASCII text to a memo page (TRichEditViewer mojibake under ANSI code pages). The display-text gate extracts and verifies these functions.
- **Model integrity**: `EXPECTED_MODEL_SHA256` in `installer/setup.iss` pins the Hy-MT3-1.8B-Q8_0.gguf SHA-256 `03e246991a57d31fe01ac203331e032eabd327ffd0098e570411b811f6119af8`; the legacy Hy-MT2 row remains `5c3fe0b1408a5ceb0143184ef247b11b579c525f4b02b060e6c851bb76fef1a4`. Recompute with `certutil -hashfile <file> SHA256` if a hosted file changes. The app re-verifies at load time with a `.sha256ok` size+mtime marker cache. Never silently delete the legacy file during migration.
- **Changelog authority**: `CHANGELOG.md` is the canonical public changelog. Update it in the same change as a release or documentation correction; preserve older entries and add matching GitHub release-tag reference links. `CHANGELOG.txt` is the legacy in-repo mirror; it is tracked and the installer ships it into `{app}` (`installer/setup.iss:735`), so regenerate it when `CHANGELOG.md` changes — the shipped copy is what users read, and no gate compares the two.
- **Git**: conventional commits (`feat(ledger):`, `fix(prompt):`, `refactor(capture):`, `test(capture):`). Remote: `github.com/teamsunplaza/Emebalachat`. Releases are GitHub Releases built from the Inno Setup output.

## Testing Strategy

1. **Unit tests** — `tests/run_tests.cpp`, one self-contained file linking `Emebalachat_core` (+ `Emebala_engine_core` for llama-guarded suites), **24,527 checks, 0 failures** in the current v0.10.14 NONLIVE run (session 261227_0001 Wave-4 run `logs/261228_w4_runtests2.log`, 2026-12-28; counts are environment-conditional, e.g. console attachment and clipboard staging; **Failures: 0** is the acceptance invariant) covering every core module (config/languages, unicode/normalization, bidi, smart bypass, engine routing, engine-host protocol/scheduler/worker/registry/manifest/components/bootstrap, UI-audit fixes, clipboard, hooks, worker, UI helpers, vulkan guard). CT14 trailing-orphan-context measured 79/0 NONLIVE; the earlier installed-live CT14 run measured 85/0 with 6 live-only checks but covered the older installed worker. Final r16 CTest passed 5/5, with the equivalent final installed host/worker evidence recorded above from r17. Run after every build; CTest name is `CoreTests`. Add checks there for logic changes. Any test that must show a real window uses the helpers in `tests/show_offscreen_helper.hpp` (`ShowOffscreenForTest`/`ParkOffscreenForTest` park it offscreen, `ShowTransparentForTest` covers live-pixel gates that structurally cannot paint offscreen; enforced by the `TestOffscreenShowConventionPin` source pin) so the suite never flashes windows on the user's desktop. On top of that convention, `main()` starts with a hidden-desktop wrapper (261226_0001): unless `EMEBALA_TEST_HEADLESS=0` is set, the runner creates a private `emebala-tests` desktop (`CreateDesktopW`, no SWITCHDESKTOP) and re-execs itself onto it via `STARTUPINFOW.lpDesktop` with the `--on-emebala-test-desktop` marker, forwarding every original argument, inheriting the environment (watchdog included) and relaying the child's exit code; `CreateDesktopW`/`CreateProcessW` failures WARN and run inline. The re-exec'd child's windows all live on that hidden desktop, so cross-desktop `IsWindow` checks (the own-console-window classifier pair) skip there as documented headless skips (5 console-attachment-conditional checks; the current hidden-desktop run above measures 24,527 checks, 0 failures). Pinned by `TestHiddenDesktopWrapperPins` (source pins + marker-child desktop probe).
2. **E2E harness** — `tools/e2e/req027_e2e.py` drives the real app against a real Notepad window (14 scenarios: capture correctness, multi-language blocks, paste-window suppression, caret-mid-line, backspace clamp, per-hwnd offset isolation, tray UI-language enumeration). Verdicts are judged from the diagnostic log; INCONCLUSIVE is auto-retried once. Interactive desktop only.
3. **Gates** — the four installer gates above (encoding, display text, uninstall contract, MT3 state) plus benchmark/verification scripts under `tools/` (e.g. `run_fidelity_experiment.py`, `fidelity_probe`) used during translation-quality tuning sessions.
4. **Manual QA gate** — `docs/RELEASE-CHECKLIST.md` lists user-verified release items (IME composition behavior, hotkeys, privacy-notice flow) that cannot be automated. Note this file and the whole `docs/` tree are gitignored (local-only).

**Test-isolation limitation (FIX-079, 261231):** the app resolves `%LOCALAPPDATA%` through `FOLDERID_LocalAppData` (`SHGetKnownFolderPath` in `src/config.cpp` and `src/engine.cpp`), **not** the `LOCALAPPDATA` environment variable, so redirecting that env var to a scratch directory does not isolate a live run's config, logs, or shared store; and the single-instance mutex at startup blocks a second live instance on the same desktop session. Live-app smoke isolation therefore requires a **separate user account or session** — until one is available, the unit suite (hidden desktop) and the headless/E2E harnesses remain the primary gate, and no second live instance is launched alongside the user's own.

## Security & Privacy Considerations

- Treat any change touching the clipboard, network, logging, or DLL loading as security-relevant; the repo's history includes multiple security audits (see git log / local docs).
- Never log user content by default: `diag_log_*` fields are opt-in (`diag_log_content` default `false` logs shape only — key codes, lengths, timings, window class). The settings hub pushes both gates into `diag::SetContentLogging`/`SetEnabled` on every apply, so REVOKED consent stops recording in-session; enabling still runs the logger's own gates (master switch + lazy file open + 200 MB prune) and never bypasses them.
- Never send text to the cloud under `engine_type: "local"` unless `cloud_fallback_enabled` is `true`; the first-run privacy notice must stay blocking before any engine/hook/worker creation.
- Preserve the anti-reentrancy marker (`EXTRA_INFO_MARKER` randomization in `dwExtraInfo`), `SetDllDirectoryW(L"")`, delay-load wiring, and SHA-256 model verification when refactoring.
- Do not commit secrets, `config.json`, models (`*.gguf`), build outputs, or `docs/` (all gitignored by `.gitignore`).

## Repository Hygiene Notes

- The working tree accumulates many session artifacts: hundreds of `*.log` files, `*_base_*.log`, `tools_tmp_*` probe directories, `f1_harness/`, stray `.obj` files at root. These are transient verification leftovers (mostly covered by `.gitignore` patterns like `*.log`, `tools_tmp_*`, `tmp_*`). Do not treat them as source; do not "clean them up" unless asked.
- `docs/` (session reports, ADRs, feedback) is intentionally gitignored and never published; `README.md` + `installer/README.md` are the public documentation and must stay accurate with any behavior change.
- There is no package manager manifest (no `package.json`/`pyproject.toml`/`Cargo.toml`); Python scripts in `tools/` are stdlib-only by design.
