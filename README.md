<p align="center">
  <img src="assets/Emebala_Chat_Logo.png" alt="Emebala Chat" width="640" />
</p>

<h1 align="center">Emebala Chat</h1>

<p align="center">
  <strong>Ultra-Fast Native Real-Time Translation for Windows</strong><br />
  "Never copy-paste again. Type in your language, and let Emebala Chat translate and replace your text in real-time anywhere."<br />
  <em>No more copy-paste context switching (복붙 없는 번역).</em>
</p>

<p align="center">
  <a href="https://github.com/teamsunplaza/Emebalachat/releases"><img src="https://img.shields.io/badge/Release-v0.10.14-blue.svg?style=flat-square" alt="Release" /></a>
  <a href="LICENSE"><img src="https://img.shields.io/badge/License-MIT-green.svg?style=flat-square" alt="License: MIT" /></a>
  <a href="https://microsoft.com/windows"><img src="https://img.shields.io/badge/Platform-Windows%2010%20%2F%2011%20x64-0078D6.svg?style=flat-square&logo=windows" alt="Platform" /></a>
  <a href="https://teamsunplaza.gumroad.com/l/emebala"><img src="https://img.shields.io/badge/Sponsor-Gumroad-FF90A0.svg?style=flat-square&logo=gumroad&logoColor=white" alt="Sponsor" /></a>
</p>

<p align="center">
  <a href="#download-windows-10--11-x64">Download</a> ·
  <a href="#what-it-does">What it does</a> ·
  <a href="#key-features">Features</a> ·
  <a href="#global-hotkeys--mouse-gestures">Hotkeys</a> ·
  <a href="#configuration-reference-configjson">Configuration</a> ·
  <a href="#privacy--data-handling-technical"><strong>Privacy & Data Handling</strong></a> ·
  <a href="#support--sponsorship">Sponsor</a>
</p>

<p align="center">
  <a href="https://youtu.be/dhvRvJWc1L0">
    <img src="assets/youtube_thumbnail.jpg" alt="Watch Emebala Chat 20s Promo on YouTube" width="90%">
  </a>
  <br>
  <em>🎬 <strong>Watch the 20-Second Product Promo on YouTube (1080p 60fps)</strong></em>
</p>

## What it does

Type naturally in your native language, press <kbd>Enter</kbd>, and the text you just typed is erased and replaced with its translation — right where your cursor is.

| Step | What happens |
|:-----|:-------------|
| **Type** | Type naturally in your native language (Discord, Slack, in-game chat, browser, anywhere; editor/IDE windows are deliberately excluded from the Enter pipeline). |
| **Translate** | Offline local AI (**Tencent Hy-MT3-1.8B** via llama.cpp, with a consent-gated legacy Hy-MT2 fallback) or a cloud engine (Google Translate with no API key, or any OpenAI-compatible API you configure yourself). |
| **Replace** | Your original keystrokes are automatically erased and replaced with the translated text, right where your cursor is. In **Auto-Send** mode (or in chat apps where <kbd>Enter</kbd> sends), the translated text is sent too. |

## What it is — and what it is not

**Emebala Chat** (에메발라챗) is an ultra-fast native Windows translation tool engineered in pure modern C++20 and Win32 APIs. It intercepts input text across Windows applications (Discord, Slack, KakaoTalk, browsers, in-game chats, and most other text inputs), translates it via the local LLM or the consent-gated cloud engine, and places the translated text into the active input field with zero clipboard pollution. Editor/IDE windows are deliberately excluded from the Enter-translate pipeline (see Key Features §1).

Traditional desktop translation utilities suffer from clunky Electron wrappers, slow response times (> 500ms), privacy leaks into Windows Clipboard History (<kbd>Win</kbd>+<kbd>V</kbd>), or awkward copy-paste manual workflows. **Emebala Chat** eliminates all of these pain points:

- **Instantaneous Native Performance** — Built in pure C++20 with MSVC static runtime (`/MT`), linking directly against Win32, Direct2D, DirectWrite, and WinHTTP.
- **Multi-Engine Flexibility**:
  - **Local AI Engine**: Powered by [llama.cpp](https://github.com/ggerganov/llama.cpp) tag `v1.0.0` (build `b12359`) loading Tencent's **Hy-MT3-1.8B** (Q8_0 quantized model, ~1.9 GB, Apache-2.0). GPU offload (`n_gpu_layers = 99`, CUDA sm_75+), with automatic CPU-only fallback when CUDA hardware or drivers are absent. Local translations are served by a shared background engine system installed per-user under `%LOCALAPPDATA%\Emebala\Common\engine\`: an orchestrator process, `Emebala.Engine.exe`, keeps a single GPU-resident copy of the model that every installed Emebala app reuses and delegates each translation job to a dedicated translation worker process.
  - **Cloud Engines**: a built-in, high-speed asynchronous WinHTTP Google Translate client that requires **zero API keys and zero external runtime DLLs** (consent-gated and structurally disclosed before first serve), and an OpenAI-compatible client that talks only to the endpoint you configure (see [Privacy & Data Handling](#privacy--data-handling-technical)).
- **Invisible In-Place Translation** — Type naturally in your native language, press <kbd>Enter</kbd>, and watch the text instantly transform—working in any chat, form, or document field. By default the translated text only **replaces** what you typed; toggling Auto-Send (<kbd>Ctrl</kbd>+<kbd>Shift</kbd>+<kbd>Enter</kbd>) makes the app also **send** it for you.
- **Hardware-Accelerated Minimalist UI** — Non-intrusive floating pill badge rendered via hardware Direct2D displaying real-time translation state and language pairs.

**It is not:** an Electron app or a clipboard-history polluter. **Core typing translation is free, server-free, and login-free forever.** Since v0.10.14 the Emebala account surface is on by default (`account_auth_enabled: true`): while signed out, the five global hotkeys, the Explain entries, and the floating back-translation toggle are gated off (`AccountManager::FeaturesGateOpen()`), while typing translation and drag-to-translate keep working. Signing in (email/password or Google), or typing the shared supporter trial account shown in the sign-in window, opens every gated feature; setting `account_auth_enabled: false` removes the account surface and restores the ungated behavior. Optional anonymous usage stats stay off by default (strict allowlist, isolated endpoint) and activate only when you explicitly opt in — see [Privacy & Data Handling](#privacy--data-handling-technical) §1 and ADR-002.

## Download (Windows 10 / 11 x64)

Download **`Emebalachat_Setup_0.10.14.exe`** from [**Releases**](https://github.com/teamsunplaza/Emebalachat/releases) and run it. The installer offers:

- Automatic installation to `%ProgramFiles%\Emebalachat`
- Optional auto-start with Windows login
- Automatic download of the `Hy-MT3-1.8B-Q8_0.gguf` model from a revision-pinned Hugging Face URL into the shared per-user store `%LOCALAPPDATA%\Emebala\Common\models\`, verified against the SHA-256 hash pinned in `EXPECTED_MODEL_SHA256`. When a legacy Hy-MT2 model is present and no valid Hy-MT3 exists, setup asks before migration. Accept switches to Hy-MT3; decline or any download/verification failure keeps Hy-MT2 usable and untouched. Silent installs keep the existing model unless `/MT3REPLACE=1` is passed. The old model file is never silently deleted. A pre-existing model file that fails verification triggers an explicit delete-and-redownload / keep decision. When upgrading from 0.10.0 or earlier, the legacy per-app copy in the install folder (`{app}\models\`) is removed, it is not migrated, and is re-downloaded only if the shared store does not already hold the pinned model
- **Silent installation of the shared inference host** `Emebala.Engine.exe` and translation worker into `%LOCALAPPDATA%\Emebala\Common\engine\` — no separate engine install step. Missing or stale owned components are repaired. When an existing engine differs and the install is interactive, setup asks **Replace** (default, recommended) or **Keep**; a newer installed engine is always kept, and `/SILENT` runs use those same defaults without showing the page. Shared files are removed on uninstall only when no other Emebala app remains installed, no Emebala process is running, and you explicitly confirm the deletion (No/preserve is the default; silent uninstalls always keep them)
- A generated `config.json` in the install folder; when the model download is skipped or declined, it starts with `engine_type: "google"` — cloud mode. This is safe by construction: the app's blocking first-run privacy notice discloses the Google transmission and no translation is served until you acknowledge it (see [Privacy & Data Handling](#privacy--data-handling-technical) §4).
- Bundling of this `README.md` into the install folder (`{app}\README.md`), so the first-run notice's "re-read this in the README file" guidance is actionable on a clean machine
- Installer UI languages: 32 languages registered in `[Languages]` (English, Korean, Japanese, Chinese Simplified/Traditional, plus 27 additional official Inno Setup translations)

> **Note on the default engine:** if you skip the ~1.9 GB model download during setup, the app starts on the Google cloud path — disclosed by a blocking first-run notice before anything can be translated. Read [Privacy & Data Handling §4](#4-the-automatic-fallback-disclosure-and-consent-gate-read-this-if-you-did-not-install-the-local-model) if you did not install the local model. **Since 0.10.2** you can also fetch the model later from inside the app: pick the built-in engine and the app offers a consent + progress download (SHA-256 verified, no setup re-run). The About window likewise has a **Check for updates** button (0.10.2+): on request it checks GitHub, and when a newer release exists it downloads the installer in-app with a progress bar, verifies its SHA-256, and starts the update.

If it enhances your daily workflow: [**Sponsor on Gumroad**](https://teamsunplaza.gumroad.com/l/emebala).

## Key Features

### 1. Zero-Latency Keyboard Hook & Anti-Reentrancy

- Installs an asynchronous low-level keyboard hook (`WH_KEYBOARD_LL`) running on a dedicated message-pump thread.
- **Re-entrancy Protection**: All synthetic key events emitted by Emebala Chat embed a per-process randomized signature marker `EXTRA_INFO_MARKER` (chosen at startup from QPC + PID + ASLR entropy, never a compile-time constant) into `KBDLLHOOKSTRUCT::dwExtraInfo`. The hook instantly ignores all flagged synthetic events, preventing recursive keystroke loops, while third-party processes cannot predict the value to spoof bypassed input.
- **IME Composition Flushing**: Simulates a synthetic right-arrow advance before selection to force Windows CJK/Korean IME composition buffers into committed strings. Enter pressed while an IME composition is open commits the composition first (Korean IMEs route Enter as the commit keystroke), and the translation pipeline only fires when composition state allows it.
- **Pass-through Safety**: <kbd>Shift</kbd>+<kbd>Enter</kbd> (newline), <kbd>Ctrl</kbd>+<kbd>Enter</kbd>, <kbd>Alt</kbd>-bearing and <kbd>Win</kbd>-bearing combinations pass through unhindered. Editor/IDE foreground apps (VS Code family, Cursor, Windsurf, VSCodium, and AI CLI editors, per `kEditorApps`) are excluded from the Enter-translate pipeline entirely, so a bare Enter never captures a whole document there.

### 2. Translation Engines and Routes

- **Local AI Engine**:
  - Local inference runs in the shared engine's llama.cpp worker (tag `v1.0.0`, build `b12359`); the Chat executable itself links no llama.cpp code.
  - Employs **Tencent Hy-MT3-1.8B** (Q8_0 quantization, ~1.9 GB) across the publisher's 102 target languages listed below. A retained legacy Hy-MT2 model keeps its original 38-target set. These are capability counts, not uniform per-pair translation-quality guarantees.
  - The bundled model is `Hy-MT3-1.8B-Q8_0.gguf`, 1,908,528,448 bytes, verified against publisher SHA-256 `03e246991a57d31fe01ac203331e032eabd327ffd0098e570411b811f6119af8` and downloaded from a revision-pinned URL. Hy-MT2 remains supported as a legacy identity with publisher SHA-256 `5c3fe0b1408a5ceb0143184ef247b11b579c525f4b02b060e6c851bb76fef1a4` and as a valid `hymt2-official` prompt alias.
  - On upgrade, migration is offered only when the legacy Hy-MT2 model is present and no valid Hy-MT3 exists. Accept downloads, verifies, and switches the bundled slot; decline or download failure keeps Hy-MT2 usable. The legacy file is never silently deleted. Silent installs keep the existing model unless `/MT3REPLACE=1` is passed. The app's model-download dialog offers the same consent-gated migration.
  - The Apache-2.0 model license and Tencent attribution ship beside the model as `LICENSE_Hy-MT3.txt` and in `{app}\licenses`. The Chat application itself remains MIT-licensed. Advanced GGUF variants are not activated by this migration.
  - GPU offload via CUDA (`n_gpu_layers = 99`, Compute Capability 7.5+ / Turing and newer), automatically falling back to a CPU-only model load when CUDA hardware or drivers are absent.
  - Model file integrity is verified with a SHA-256 hash (cached in a `<model>.sha256ok` marker keyed on size, mtime and a content sample of three fixed 1 MiB windows, so a same-size model swap triggers a full re-hash) before the model is handed to llama.cpp.
  - **On-demand model download (0.10.2+)**: if the model was skipped at setup, choosing the built-in engine offers a consent + progress download from Hugging Face — SHA-256 verified against the pinned hash and atomically installed into the shared store, in all 89 interface languages.
  - **Shared Inference Host (0.10.1+)**: local translations are routed through `Emebala.Engine.exe`, an orchestrator process every Emebala app shares. It loads the model **once** into GPU memory, serves all installed Emebala apps over a local named pipe (current-user ACL + per-boot security token), and hands each job to a dedicated `Emebala.Engine.ggml-translate.exe` worker process (unified family name since session 260930_0003 — one worker name across all Emebala products), so two or three Emebala apps no longer duplicate the model in VRAM and a misbehaving app cannot take the model down. If the engine cannot be used — missing binaries, connection failure, version/token mismatch, busy, timeout — the app does not fail silently: it offers a one-click repair, falls back to the cloud engine under the same consent rules as always (see below), or shows a clear notice that local translation is unavailable. The engine never appears in the Start menu, runs only while needed, and exits by itself after 10 minutes idle (the engine's own default; `engine_host.idle_exit_ms` in config.json is persisted for observability and does not control it).
  - Pairs outside the model's reliable set are routed to the cloud engine under `auto`, or kept on-device (with a degradation warning) under a strict `local` pin without cloud consent.
  - **Sampling controls (0.10.11+)**: the settings hub's Sampling section (presets Accurate / Natural / Balanced / Custom plus the four raw fields) is no longer decorative — on apply the values are merged into the shared engine policy file and take effect on the next local/GGUF translation without a restart. A user-registered `.gguf` model's own registry profile overrides them for that model; Google and OpenAI requests never carry these values. A policy file that cannot be written honestly refuses the apply with an on-screen status line instead of saving settings that do nothing (details under Configuration Reference).
  - **Live built-in model identity**: the tray engine menu, settings-hub engine selector, and prompt editor share a typed four-state identity: official stem known, built-in family only, absent, or status unknown. The official short labels are **Hy-MT3 1.8B** and **Hy-MT2 1.8B**; the other states display **Built-in translate model (version unknown)**, **Local model unavailable**, or **Local model status unknown**. The prompt model line adds the official stem, for example `Hy-MT3 1.8B (Hy-MT3-1.8B-Q8_0)`. User GGUF uses its own model identity, never a built-in fallback. Successful model download or migration refreshes the engine, tray, and open hub; reopening the hub or opening the tray menu re-reads the current identity.
- **Cloud Engines**:
  - **Google Translate (built-in)**:
    - Native asynchronous HTTP client built on `winhttp.dll`.
    - Communicates directly with Google Translate HTTPS endpoints.
    - Requires **no Google Cloud API keys**, no Python runtimes, and zero third-party dynamic libraries.
    - Consent-gated: the `auto` engine policy documents cloud fallback when the local model is absent or a local attempt fails, but with `engine_type` pinned to `local`, nothing is ever sent to the cloud unless you explicitly set `cloud_fallback_enabled` to `true` (default `false`).
  - **OpenAI Compatible (0.10.1+)**: use any OpenAI-compatible API instead of Google. Pick it under **Translation engine → OpenAI Compatible** in the tray menu, enter the Base URL and API key in the settings dialog, then fetch the model list or type a model name. The key is stored Windows-user-encrypted (DPAPI) in `config.json` and only its first 6 characters are ever shown back; requests go only to the base URL you entered — never to Google. Plaintext `http://` endpoints require an explicit on-screen consent, and redirects are refused so your key can never be replayed to another host. With `engine_type` pinned to `openai`, the app never falls back to the local model or Google.

### 3. Floating Pill Badge UI

- **Hardware-Accelerated Direct2D / DirectWrite**:
  - Lightweight, semi-transparent rounded pill badge rendered with hardware acceleration.
  - Per-monitor DPI awareness (`PerMonitorV2`), rendering crisp typography on 1080p, 1440p, and 4K displays.
  - Dynamic width calculation based on active language labels and status state.
- **Interactive Mouse Gestures**:
  - **Left Click**: Instantly toggle translation between Active and Paused.
  - **Double Click**: Swap the typing source and target languages.
  - **Right Click**: Open the full context menu (engine selection, UI language, typing/drag language pairs, Auto-Send, Sound, Show Badge, Start with Windows, About, Cheat Sheet, Exit).
  - **Left Drag**: Freely reposition anywhere across your displays; coordinates automatically persist in `config.json`.
- **Tray Icon Gestures**:
  - **Left Click**: Toggle translation between Active and Paused (with the usual chime).
  - **Double Click**: Show or hide the floating badge. A double-click never toggles translation, so an accidental double-click cannot flip your translation state (a small delay is applied to the single-click action so a double-click is always recognized as such).
- **Native Dark Chrome (0.10.11+)**: the badge, tooltip and About card draw their soft shadows clip-free (the badge pill sits dead-center in its halo), dim helper text clears WCAG AA contrast on all three themes (re-measured by the test suite on every run), and every native window adopts the dark look: dark captions, borders and corner rounding on Windows 11, dark tray/context menus and dialog surfaces on Windows 10 and 11. All of it is gated per OS build and fails soft — on Windows 10 the caption keeps its previous appearance, and no custom title bar replaces the native one (IME and screen-reader support stay intact). The settings hub is now pumped as a real dialog: Tab cycles fields, Enter applies, Esc cancels, and the hotkey fields use a capture box (press the combination, Enter saves, Esc cancels) that swallows typed and IME input while armed.

### 4. Zero-Leak Clipboard Safety & Privacy

- Standard translation tools overwrite the user's clipboard and expose sensitive text to Windows 10/11 Clipboard History.
- Emebala Chat implements comprehensive privacy protections:
  - Registers Windows Clipboard Monitor exclusion format tags:
    - `ExcludeClipboardContentFromMonitorProcessing`
    - `CanIncludeInClipboardHistory` (explicitly set to 0)
    - `CanUploadToCloudClipboard` (explicitly set to 0)
  - **RAII State Backup & Restore**: Completely snapshots existing clipboard contents (including non-text formats while safely skipping volatile GDI handles), performs the paste operation, and restores the original clipboard state afterwards.
  - **Paste Settle Timing**: The translated text is placed on the system clipboard, <kbd>Ctrl</kbd>+<kbd>V</kbd> is sent, and a fixed 120 ms settle delay (`kPasteSettleDelayMs`, measured AFTER the paste) lets the target application finish its asynchronous read before the original clipboard is restored; clipboard reads poll `AddClipboardFormatListener` sequence changes with a timeout gate so a stale copy is never read.
  - **Honest scope of the clipboard window (disclosed, not claimed away)**: for those ~120 ms the translated text is present on the system clipboard and readable by any process that polls it. The exclusion tags above are **advisory**: Windows Clipboard History and Cloud Clipboard honor them, but third-party clipboard managers are not bound by them and may capture the text. The app cannot prevent that; it only keeps the window short and the residue zero (the pre-existing clipboard is restored afterwards, and a copy you make during a translation is preserved).

### 5. Smart Content Bypass

Avoids wasting compute or generating corrupted translations on non-translatable text:

- **URLs & Links**: Automatically detects `http://`, `https://`, `ftp://`, `www.`, and root domain URLs.
- **Numbers & Math**: Skips pure digits, formulas, timestamps, and currency amounts.
- **Emojis & Emoticons**: Skips strings consisting solely of Unicode emojis, symbols, and punctuation.
- **Script Compatibility**: Translation requests are skipped when the source text's script cannot produce the target language's script (e.g. Latin-only text typed while the target is Korean/Chinese/Japanese).
- **Already-Target Equivalence**: When the source language is `Auto Detect` and the detected language equals the target language (e.g. typing English while target is set to English), translation is skipped. With an explicitly pinned source language the request is always honored.

### 6. Supported Languages (per engine)

The language registry holds **107 translation targets plus Auto Detect** in 108 rows, and each engine offers its own view of it. A language appears in a menu only when the active engine can translate it:

| Engine | Targets offered | Menus show | Why the difference |
|:-------|:----------------|:-----------|:-------------------|
| **Built-in local model** (Hy-MT3-1.8B, or legacy Hy-MT2 after a declined migration) | **102 or 38** | Hy-MT3: 102 targets + Auto Detect; retained Hy-MT2: 38 targets + Auto Detect | Hy-MT3's official capability set. Bosnian (`BS`), Tigrinya (`TI`), Dzongkha (`DZ`), Maithili (`MAI`), and Goan Konkani (`GOM`) are cloud-only rows the local model does not serve. A retained Hy-MT2 model keeps its original 38-target capability set. |
| **Google Translate** (built-in cloud) | **102** | 102 targets + Auto Detect | Google has no exact entry for Norwegian Nynorsk (`NN`), Waray (`WAR`), Kazakh Arabic (`KK-ARAB`), or Mongolian Traditional (`MN-MONG`), and carries no capability bit for Tibetan (`BO`). |
| **OpenAI-compatible / your own `.gguf`** | **107** | 107 targets + Auto Detect | Free-form prompt engines: every registered target is offered, or the declared subset when the optional settings declaration is active (see [My languages](#my-languages-user-defined-0108)). |

With the `auto` engine the menus show the **Google** list (102), because auto may serve a pair from either engine; the picker's engine chip always names the list you are looking at. Kazakh (`KK`) and Mongolian (`MN`) remain the Cyrillic rows; `KK-ARAB` and `MN-MONG` are separate script-variant rows. Yiddish (`YI`), Central Kurdish (`CKB`), and Kazakh Arabic (`KK-ARAB`) are right-to-left. `WAR` has no exact Google entry and therefore carries no Google capability bit.

Every language menu (typing and drag source/target in the tray and badge menu, plus both tooltip dropdowns) starts with a **Search…** (검색…) row and lists the active engine's languages:

- **Search** — the picker matches the language code, the native name, the English name, the name in each of the other interface languages that publish a CLDR name list (86 exonym columns from the generated 89-locale alias matrix; English and ht/gom contribute none), and script aliases (`한글`, `漢字`, `kana`, `Cyrillic`, …). Matching folds case and diacritics, so `KO`, `korean`, `Koreanisch`, `한국어` and `한글` all rank Korean first, and `tieng viet` finds Vietnamese.
- **Engine chip** — the picker header names the engine whose list is on screen and how many languages it holds (for example `Google · 102 languages` for a target list; a source list counts Auto Detect too, so it shows one more), and the number is the list size, not the number of search hits, so typing never makes the engine look poorer than it is. Under the `auto` engine the chip instead carries a dedicated label, `Auto - local for supported languages, cloud for the rest`, with no count: the list on screen is the cloud one, and the label names both legs instead of implying everything is local.
- **Ghost row** — a language you pinned stays pinned when you switch engines: if the new engine does not offer it, the menu keeps the row at the top, greyed and checked, and your value is preserved and still sent to the engine as-is instead of being silently reset.
- **`auto` routing** — under the `auto` engine, a pair outside the local model's set is sent to the cloud engine (choosing `auto` is the consent). Pinning `local` keeps that pair on-device and shows the degradation notice instead.

<details>
<summary><strong>Show the 102 built-in local model languages</strong></summary>

| Code | English Name | Native Name | Code | English Name | Native Name |
|:----:|:-------------|:------------|:----:|:-------------|:------------|
| `EN` | English | English | `KO` | Korean | 한국어 |
| `VI` | Vietnamese | Tiếng Việt | `ZH-CN` | Chinese Simplified | 简体中文 |
| `ZH-TW` | Chinese Traditional | 繁體中文 | `JA` | Japanese | 日本語 |
| `ES` | Spanish | Español | `FR` | French | Français |
| `DE` | German | Deutsch | `RU` | Russian | Русский |
| `TH` | Thai | ไทย | `AR` | Arabic | العربية |
| `PT` | Portuguese | Português | `IT` | Italian | Italiano |
| `ID` | Indonesian | Bahasa Indonesia | `MS` | Malay | Bahasa Melayu |
| `FIL` | Filipino | Filipino | `KM` | Khmer | ភាសាខ្មែរ |
| `LO` | Lao | ພາສາລາວ | `HI` | Hindi | हिन्दी |
| `BN` | Bengali | বাংলা | `TR` | Turkish | Türkçe |
| `PL` | Polish | Polski | `NL` | Dutch | Nederlands |
| `UK` | Ukrainian | Українська | `FA` | Persian | فارسی |
| `UR` | Urdu | اردو | `HE` | Hebrew | עברית |
| `CS` | Czech | Čeština | `HU` | Hungarian | Magyar |
| `SV` | Swedish | Svenska | `EL` | Greek | Ελληνικά |
| `RO` | Romanian | Română | `DA` | Danish | Dansk |
| `FI` | Finnish | Suomi | `NO` | Norwegian | Norsk |
| `MY` | Burmese | မြန်မာစာ | `GU` | Gujarati | ગુજરાતી |
| `TE` | Telugu | తెలుగు | `MR` | Marathi | मराठी |
| `TA` | Tamil | தமிழ் | `BO` | Tibetan | བོད་ཡིག |
| `KK` | Kazakh | Қазақ тілі | `MN` | Mongolian | Монгол |
| `UG` | Uyghur | ئۇيغۇرچە | `YUE` | Cantonese | 廣東話 |
| `SR` | Serbian | Српски | `HR` | Croatian | Hrvatski |
| `SL` | Slovenian | Slovenščina | `SK` | Slovak | Slovenčina |
| `BG` | Bulgarian | Български | `LT` | Lithuanian | Lietuvių |
| `LV` | Latvian | Latviešu | `ET` | Estonian | Eesti |
| `AF` | Afrikaans | Afrikaans | `CA` | Catalan | Català |
| `IS` | Icelandic | Íslenska | `SQ` | Albanian | Shqip |
| `MK` | Macedonian | Македонски | `CY` | Welsh | Cymraeg |
| `GA` | Irish | Gaeilge | `EU` | Basque | Euskara |
| `GL` | Galician | Galego | `SW` | Swahili | Kiswahili |
| `HT` | Haitian Creole | Kreyòl Ayisyen | `UZ` | Uzbek | Oʻzbekcha |
| `AZ` | Azerbaijani | Azərbaycanca | `BE` | Belarusian | Беларуская |
| `KY` | Kyrgyz | Кыргызча | `TG` | Tajik | Тоҷикӣ |
| `EO` | Esperanto | Esperanto | `HY` | Armenian | Հայերեն |
| `KA` | Georgian | ქართული | `SI` | Sinhala | සිංහල |
| `ML` | Malayalam | മലയാളം | `KN` | Kannada | ಕನ್ನಡ |
| `PA` | Punjabi | ਪੰਜਾਬੀ | `OR` | Odia | ଓଡ଼ିଆ |
| `AM` | Amharic | አማርኛ | `PS` | Pashto | پښتو |
| `SD` | Sindhi | سنڌي | `NE` | Nepali | नेपाली |
| `AS` | Assamese | অসমীয়া | `SA` | Sanskrit | संस्कृतम् |
| `NN` | Norwegian Nynorsk | Nynorsk | `GD` | Scottish Gaelic | Gàidhlig |
| `LB` | Luxembourgish | Lëtzebuergesch | `MT` | Maltese | Malti |
| `YI` | Yiddish | ייִדיש | `TK` | Turkmen | Türkmen |
| `TT` | Tatar | Татар | `BA` | Bashkir | Башҡорт |
| `JV` | Javanese | Basa Jawa | `SU` | Sundanese | Basa Sunda |
| `CEB` | Cebuano | Binisaya | `WAR` | Waray | Winaray |
| `SO` | Somali | Soomaali | `MG` | Malagasy | Malagasy |
| `KU` | Kurdish | Kurdî | `CKB` | Central Kurdish | کوردیی ناوەندی |
| `KK-ARAB` | Kazakh (Arabic) | قازاقشا | `MN-MONG` | Mongolian (Traditional) | ᠮᠣᠩᠭᠣᠯ |

</details>

<details>
<summary><strong>Show the 5 cloud-only languages (not on the built-in local model; served by Google and OpenAI-compatible / your own model)</strong></summary>

| Code | English Name | Native Name | Code | English Name | Native Name |
|:----:|:-------------|:------------|:----:|:-------------|:------------|
| `BS` | Bosnian | Bosanski | `TI` | Tigrinya | ትግርኛ |
| `DZ` | Dzongkha | རྫོང་ཁ | `MAI` | Maithili | मैथिली |
| `GOM` | Goan Konkani | कोंकणी | | | |

</details>

`Auto Detect` (`AUTO`) is a source-only entry offered by every engine; it is a valid source selection, never a target.

### My languages (user-defined, 0.10.8+)

The 107-target registry covers the mainstream set, but it cannot know what a free-form prompt engine (OpenAI-compatible, or a `.gguf` model you registered yourself) can actually serve. The app lets you register your own languages and judges them by evidence:

- **Adding one.** The tray menu rows **Add my language…** and **My languages…** (directly below the typing and drag language groups) open the add dialog. You type the native name (required) and, optionally, the English name; the app then resolves a registry language code on its own (the built-in alias matrix first, then the language names of your installed Windows locales) and infers the script from the typed name, showing both next to the fields. A name that spells the app's own Auto Detect row, or one the registry already offers, is refused up front.
- **Where it appears.** Your entries form a **My languages** group at the top of the cloud language menus (tray typing source/target, tray drag source/target, and both tooltip dropdowns) and, since 0.10.13, in the searchable language picker's translation-target lists as well, with the same stored native/English names and no fabricated code prefix. The UI-language picker never shows them: user languages are translation targets, not interface languages. The built-in local engine offers no custom rows: its official 102-target Hy-MT3 set is fixed (or 38 targets when the legacy Hy-MT2 model is retained). An entry whose code resolved appears in the Google menu only when Google serves that code; the OpenAI-compatible and your-own-`.gguf` engines list every entry, and an entry with no code is served by those two alone. Under `auto` the menus show the cloud list, so the group appears there too.
- **Capability probe.** The first time you translate into one of your languages on the OpenAI-compatible or your-own-`.gguf` engine, the app sends one fixed probe sentence (never anything you typed), checks the reply (a reply was received, it differs from the input, it carries the expected script), and caches the verdict for that engine and model. Google is publisher-declared and never probed. A cached verdict or your own override already answers the question, so the automatic test fires only once per engine, model, and language.
- **Badges, evidence, retest, override.** Menu rows carry the cached verdict: Checking while the probe runs, then ✓ Supported or ✗ Possibly unsupported, plus a "Set by you" marker when the displayed verdict is your own. The manager dialog (**My languages…**) shows the shape-only evidence string behind the verdict (for example `nonempty=1 differs=1 script=1 expected=latin detected=latin`), re-runs the test on request, and lets you mark the language supported or unsupported yourself or clear your override. Support is a capability signal, not a quality score, and the dialog says so up front.
- **Declaring what your OpenAI-compatible model supports (0.10.8+).** The OpenAI settings window carries an optional **Languages this model supports** checklist. Tick the languages your endpoint actually serves and the OpenAI-compatible menus (and the picker) then offer only that set; leave it empty and the menus keep offering the full set — the checklist never widens what the engine can serve, it only narrows. The declaration lives in `config.json` as `openai_declared_languages` and takes effect immediately; it changes nothing about what is sent to the endpoint.
- **Persistence.** Entries live in `config.json` under `user_languages`, up to 64 languages with 8 cached verdicts each; the full schema, the versioning rule, and the byte caps are documented in `config.example.json`. Verdicts are keyed per engine and model, so switching to a different model re-judges a language on first use.

## Global Hotkeys & Mouse Gestures

> 💡 **Tip — <kbd>F9</kbd> is the master switch.** Real-time translation runs only while you need it: **press <kbd>F9</kbd> to pause** the moment you don't want translation (typing passwords, code, or plain text in your own language) and **press <kbd>F9</kbd> again to resume** when you do. The floating badge and the tray menu always show whether translation is active or paused, and a chime confirms every toggle — toggle freely, as often as you like.

| Trigger | Action | Description |
|:--------|:-------|:------------|
| <kbd>F9</kbd> | **Toggle Active / Paused** | Enables or pauses real-time translation with audio chime + on-screen notice (default `hotkey_toggle` value; configurable, see below) |
| <kbd>Ctrl</kbd> + <kbd>F9</kbd> | **Cycle Target Language** | Cycles forward through the target list of the **typing** pair for the **active engine**, the same view the language menu shows (102 targets with Hy-MT3 or 38 with retained Hy-MT2, 102 on Google, all 107 on the free-form engines, or the declared subset when a declaration is active); a current target outside that list restarts the cycle at its first entry, and a pinned language the active engine does not offer stays usable through the routing rules above |
| <kbd>Ctrl</kbd> + <kbd>Alt</kbd> + <kbd>T</kbd> | **Translate Selection** | Translates the current selection and replaces it in place (0.10.10+), bypassing line-block heuristics; does not fire while paused. Configurable as `hotkey_selection_translate`. |
| *(unset by default)* | **Explain Selection** | Optional global hotkey (`hotkey_explain_selection`, default `""` = nothing registered) that explains the current selection in the Explain popover; it never pastes and restores the clipboard before any network request. |
| <kbd>Ctrl</kbd> + <kbd>Shift</kbd> + <kbd>Enter</kbd> | **Toggle Auto-Send Mode** | Toggles whether <kbd>Enter</kbd> is automatically sent (chat apps) / a newline injected (editors) after translation |
| <kbd>Enter</kbd> | **Translate & Replace** | Intercepts the bare Enter, translates the current input block (only the block being typed after your last manual newline), replaces the text in place, and sends only when Auto-Send allows it |
| <kbd>Shift</kbd> + <kbd>Enter</kbd> | **Newline Pass-through** | Inserted by the host app untouched (chat-app convention); counted internally so the next <kbd>Enter</kbd> translates only the newest block |
| <kbd>Ctrl</kbd> + <kbd>Enter</kbd> / <kbd>Alt</kbd> + <kbd>Enter</kbd> | **Bypass Pass-through** | Always passed directly to host application (Excel newline / full screen, etc.) |
| **Double <kbd>Ctrl</kbd>+<kbd>C</kbd>** | **Translate Selected Text** | Drag-to-translate capture of the current selection (tooltip result card); the only supported `drag_hotkey` pattern |
| **Badge Left-Click** | **Pause / Resume** | Toggles active translation status |
| **Badge Double-Click**| **Swap Languages** | Swaps the typing source and target language pair |
| **Badge Right-Click** | **Context Menu** | Opens the same menu as the tray icon (engine, UI language, typing & drag language pairs, toggles, About, Exit) |
| **Badge Left-Drag** | **Reposition Window** | Moves badge across monitors; saves position persistently |

**Customizing hotkeys via `config.json`** — edit `hotkey_toggle` (default `"F9"`), `hotkey_lang` (default `"Ctrl+F9"`), `hotkey_mode` (default `"Ctrl+Shift+Enter"`), `hotkey_selection_translate` (0.10.10+, default `"Ctrl+Alt+T"`, translates and replaces the current selection), and `hotkey_explain_selection` (0.10.14, default `""` = unset, explains the current selection); values accept `Mod+Key`: Ctrl/Shift/Alt/Win + F1-F24, Enter, Esc, Tab, Space, Insert, Delete, Home, End, PgUp/PgDn, arrows, A-Z, 0-9. Invalid or empty values fall back to the compiled-in defaults. `drag_hotkey` supports only `"double_ctrl_c"`. When combos overlap, one action fires in order: toggle > lang > mode > selection translate (the three main combos are matched as one priority-ordered table before the selection combo is checked, so a selection combo that collides with any of them never fires). Editing the file by hand needs a restart; since 0.10.11 the settings hub applies a changed combo **immediately** (it re-installs the keyboard hook in-session, and if the re-install fails it restores your previous keys and tells you the new ones take effect after a restart, so a bad moment never leaves you hotkey-less in silence). While signed out under the default account gate (`account_auth_enabled: true`), the five hotkeys (toggle, cycle language, auto-send toggle, selection translate, Explain selection) are gated off and their keystrokes pass through to the focused app; the Enter translation pipeline itself keeps working.

**Multi-line posts (forums, editors).** Only the block you are currently typing is translated; lines above your caret are preserved exactly as they are and are never re-translated automatically. If you edited or inserted a line higher up and want just that line translated, place the caret at the end of that line and press <kbd>Enter</kbd> — lines below it stay untouched. When the app intentionally leaves such text untranslated, it shows a one-time notice instead of staying silent. (Selecting text and pressing double <kbd>Ctrl</kbd>+<kbd>C</kbd> shows a read-only translation card at the cursor — it never replaces your text.)

## Settings hub (0.10.10+)

Open **Settings…** from the tray menu to edit runtime options without hand-editing JSON. The modeless window has six tabs:

- **General**: auto-send, previous-sentence context pilot, floating back-translation, sound, badge visibility, start with Windows, drag-to-translate, UI language, theme, all five hotkeys (toggle, cycle target language, auto-send toggle, selection translate, and the optional Explain selection hotkey), and the hotkey guide (cheat sheet).
- **Languages**: the typing and drag pairs each show explicit **Source** and **Target** rows with their own **Change…** buttons (0.10.13), plus Add / Manage My languages. A language pick commits immediately as soon as the picker closes: no Apply step is required, Cancel never rolls a pick back, and an open hub refreshes its language rows after every pick and after a UI-language change without overwriting other drafts.
- **Engines & Models**: active engine selector, cloud-fallback consent, global local-model load policy (`engine_host.warmup`), and entry points for OpenAI settings, the GGUF manager, model download, and declared-language reset.
- **Features & Prompts**: the Explain section (drag-bar Explain switch, OpenAI fallback switch, and its privacy notice) and the unified **Custom instructions / 맞춤 지시문** editor (see below).
- **Account & Privacy**: the two diagnostic-log switches (with the content warning), the Emebala account section (status, sign-in / sign out, the **Manage account page…** button, and the signed-out hint), and the anonymous usage-stats section (share / don't share, exact-JSON preview, last-sent row). A guest under the default account gate sees the gated rows greyed out.
- **Advanced**: the sampling section (presets and the four sampling fields with their status line), the config folder, update check, and reset to defaults (with its scope line). The footer immediately left of **OK** carries a heart button labeled **Support on Gumroad** (**Gumroad에서 응원** in Korean) that opens `https://teamsunplaza.gumroad.com/l/emebala` in your browser. The About window has the same heart button immediately left of **Check for updates**; neither product surface uses donation wording.

**Apply** validates the whole draft before saving. A validation or sampling-policy failure keeps the window open, reveals the tab that owns the error, and leaves Cancel available to discard the pending edits. If saving `config.json` itself fails after other changes have reached their runtime stores, the status row says that some settings were not saved and some changes may already be active; Cancel closes the dialog but cannot roll those changes back. Hotkey, theme, engine, and diagnostic-log changes take effect in the running session; diagnostic consent follows the live logger gates even when saving the settings file fails. The hub uses native Win32 controls with custom themed painting, not a Direct2D rewrite, so keyboard navigation, IME, and UI Automation behavior remain native.

**Custom instructions (0.10.14, 맞춤 지시문).** The **Features & Prompts** tab and the named OpenAI profile editor each open the unified custom-instructions editor. The v0.10.12 two-tab editor and its separate "Active status & defaults" tab are retired: the editor is one surface, and each family has its own view in it.

- **Two families.** The **Translation prompts** family holds the five scopes — **Common default**, **OpenAI**, **Local (Hy-MT)**, **User .gguf**, and each named OpenAI profile (edited from the OpenAI settings window). The **Explain prompts** family holds the single standalone Explain instruction (`explain_system_prompt`): non-empty plain text replaces the built-in mode prompt for every Explain request completely, `{source}` and `{target}` stay literal there, and it never joins the translation precedence chain.
- **Applied-first.** The editor opens with the resolved currently-sent text shown read-only, named by a provenance line (`Currently sent text · source: <scope> (<mode>)`), with the route line naming the engine/model. **Edit as Custom** unlocks the edit box; a separate unsaved-draft marker appears when the current draft differs from the saved state. **[Load default]** fills the edit with the current scope's built-in default prompt as Custom text.
- **Modes.** Apply (Inherit), Custom, Empty (send none), and Built-in default. For local and User GGUF, Built-in is labeled **Built-in default (no system prompt)**; an empty prompt that was saved as Empty renders the **No system prompt is sent** notice inside the box.
- **Resolution chains.** **Active OpenAI profile > OpenAI global > common > built-in**, and **local or User-GGUF scope > common > no system message**. A lone `system_prompt` text key retains legacy Custom behavior; absent keys mean Inherit. Present empty, unknown, whitespace-suffixed, or mistyped override tokens (`system_prompt_override` is `custom` or `builtin`) are Invalid and stop inheritance; Invalid blocks saving and preserves the source file until explicitly repaired, for example by choosing a valid mode (such as Apply) and confirming the editor. Custom text supports `{source}` and `{target}` (rendered per request). The editor limit is 4000 UTF-16 code units and the load/write cap is 16,384 UTF-8 bytes on code-point boundaries. A longer saved value is displayed in full but cannot be applied until shortened; no text is silently truncated into a valid value. Applying Custom with empty text reports that it was saved as Empty.
- **Local delivery (`custom_prompt_v1`).** The built-in Hy-MT engine has no system-role slot, so for the Local and User-GGUF scopes a saved custom instruction is sent to the shared engine host as the optional `custom_prompt` member (capability `custom_prompt_v1`; the host must report `0.10.14.r23` or later) and the worker prepends it to the official user turn — the vendored Jinja chat-template render, the built-in ChatML wrap, and the raw completion form all carry it. It rides ahead of the official instruction; only the app has already expanded `{source}`/`{target}`. Hosts older than `custom_prompt_v1` ignore it, and the editor shows that caveat. The kill switch `custom_prompt_to_engine_enabled` (default `true`) stops the local send when set to `false`.
- **OpenAI.** The built-in reference shows the `system` instruction separately from the `user` message, and the built-in schematic is labeled as explanatory text, not stored Custom text nor literal wire output. The hub's Local/Common reference shows the official Hy-MT3 user-message instruction verbatim with the note that this engine has no system-role slot and a saved custom instruction is sent as part of the user message; User GGUF follows its own model chat template and does not universally use that Hy-MT instruction.

The model line uses the same live typed identity as the tray and settings engine selector: official models show the short label plus official stem, the other built-in states use their localized status label, and User GGUF shows its actual model identity. Family-only and unknown are not reported as model absence or mislabeled as Hy-MT3/Hy-MT2.

**Shared presets 1/2/3.** Presets 1, 2, and 3 are one bank shared by Common, OpenAI, Local, User GGUF, every named OpenAI profile, and the Explain family, not a separate bank or precedence layer. All three start empty. A single preset selector chooses the slot used by the three shared actions. Provenance reports Loaded from, Modified from, or No preset used.

- **Load** copies the selected slot's saved text into the current edit as a **Custom draft**. It does not save the scope. Press **Apply** to persist that draft. Empty slots cannot be loaded. Later bank edits do not change scope text already loaded because Load makes a copy, not a live link.
- **Save** immediately saves the current editor text to the selected shared preset slot, even if that scope draft has not been applied. Overwriting asks for confirmation. It does not change the active scope or its saved winner. A failed write restores the previous slot and reports the failure.
- **Clear** clears the selected bank slot immediately after confirmation, including a damaged slot that needs repair. Already applied scope text is unchanged.

**Google and host caveats.** The editor always states that this setting does not apply to Google Translate; Google never receives a system prompt. For a custom prompt that would use a local or User-GGUF host, the editor warns that a host without the `custom_prompt_v1` capability (engine `0.10.14.r23` or later) ignores it. The provenance line therefore describes the configured/request-selected winner, not proof of decode-level application on an unsupported host.

**Privacy.** Both scope text and preset text are stored in plaintext in `config.json`. Once applied, the selected engine/provider receives the prompt with every request. Never enter passwords, API keys, or other secrets. The empty preset bank and existing absent prompt keys add no request bytes. The official Hy-MT3 defaults and sampling values are unchanged; no adapted or official prompt variant was activated as a new default.

Long translation cards also support progressive chunk output, automatic width changes, pinning, independent back-translation scrolling, and an in-memory editor for correction and re-translation. The editor history holds at most 10 entries and is never written to disk.

## Configuration Reference (`config.json`)

The canonical config file is `%LOCALAPPDATA%\Emebalachat\config.json`. On first launch, missing keys fall back to the compiled-in defaults (the app also one-shot migrates a legacy config found next to the executable). An example template is provided in `config.example.json`:

<details>
<summary><strong>Default <code>config.json</code> template</strong></summary>

```json
{
  "ui_language": "auto",
  "ui_theme": "fluent",
  "engine_type": "auto",
  "model_path": "models/Hy-MT3-1.8B-Q8_0.gguf",
  "user_model_id": "",
  "source_language": "Auto Detect",
  "target_language": "English",
  "drag_source_language": "Auto Detect",
  "drag_target_language": "English",
  "drag_target_pinned": false,
  "type_source_language": "Auto Detect",
  "type_target_language": "English",
  "user_languages_version": 1,
  "user_languages": [],
  "auto_send": false,
  "sound_enabled": true,
  "back_translation_enabled": false,
  "drag_to_translate": true,
  "explain_on_drag": true,
  "explain_allow_openai_fallback": false,
  "explain_cloud_consent": false,
  "explain_cloud_consent_origin": "",
  "explain_openai_model": "",
  "explain_system_prompt": "",
  "account_auth_enabled": true,
  "telemetry_consent": "unset",
  "telemetry_schema_version": 1,
  "telemetry_last_sent_utc_date": "",
  "telemetry_consent_at_utc": "",
  "telemetry_policy_version": "",
  "telemetry_schema_hash": "",
  "telemetry_prompt_shown": false,
  "telemetry_last_attempt_utc_date": "",
  "smart_bypass_pulse": true,
  "badge_visible": true,
  "cloud_fallback_enabled": false,
  "local_context_enabled": false,
  "custom_prompt_to_engine_enabled": true,
  "engine_host": { "enabled": true, "spawn": true, "idle_exit_ms": 600000, "worker_idle_ms": 90000, "warmup": false },
  "openai": { "base_url": "", "model": "", "reasoning_effort": "", "explain_reasoning_effort": "", "api_key_dpapi": "", "api_key_sha256": "", "http_consent_given": false, "http_consent_origin": "", "send_temperature": false, "temperature": 0.2, "explain_send_temperature": false, "explain_temperature": 0.2, "vision_trusted_models": [] },
  "openai_model_history": [],
  "openai_declared_languages": [],
  "diag_log_enabled": false,
  "diag_log_content": false,
  "privacy_notice_shown": false,
  "sandbox_shown": false,
  "tutorial_shown": false,
  "drag_hotkey": "double_ctrl_c",
  "hotkey_toggle": "F9",
  "hotkey_lang": "Ctrl+F9",
  "hotkey_mode": "Ctrl+Shift+Enter",
  "hotkey_selection_translate": "Ctrl+Alt+T",
  "hotkey_explain_selection": "",
  "temperature": 0.0,
  "top_p": 0.6,
  "top_k": 20,
  "repetition_penalty": 1.0,
  "tooltip_font_scale": 1.0,
  "badge_x": -1,
  "badge_y": -1
}
```

Keys that are emitted only after the corresponding feature is used are absent from the template and from
a fresh file: `openai.explain_image_consent_once` + `openai.explain_image_consent_origin` (the one-time
image-send consent record, written only while true and bound to the origin it was granted for),
`openai_profiles`, `system_prompt` / `system_prompt_override` (common and OpenAI), `local`, `user_gguf`,
and `system_prompt_presets`. The app also omits the empty `openai.vision_trusted_models`,
`openai_declared_languages`, `openai_model_history` arrays and a `tooltip_font_scale` of exactly `1.0`; the
template shows them as their default values. `config.example.json` documents every one of these keys with
its `_..._doc` note.

</details>

<details>
<summary><strong>Parameter details (all keys)</strong></summary>

- `ui_language`: Interface language (`"auto"` = follow Windows display language, or a locale code such as `"ko"`, `"en"`, `"ja"`, `"zh-CN"`, `"zh-TW"`). All 89 locales that carry UI string tables are selectable as interface languages, and every one of them carries a complete string table. `StringId`'s `EnumCount` in `src/i18n.hpp` is **450** (43 never-wired IDs removed 270101 W1R-3A). Each of the 87 locales other than Korean and English carries **267** designated initializers; the remaining **183** fields inherit the struct's English trailing defaults (the documented English-draft policy), so a non-Korean UI can mix translated and English labels until the follow-up translation pass. Changeable live from the tray menu: **UI 언어** > **Auto** or **검색…** opens a searchable picker (type a code, an endonym, an English name, or the name in any interface language).
- `ui_theme` (0.10.5+): UI design theme: `"fluent"` (default, Fluent Craft), `"editorial"` (Warm Editorial), or `"monolith"` (Refined Monolith). Changeable live from the tray **UI Theme** submenu or the 3-pill switcher at the top of the About window; the picked value persists in this key. Unknown values fall back to `"fluent"`.
- `engine_type`:
  - `"auto"` (default): Prefers local LLM if the model exists; falls back to Google Translate when the model is absent or a local attempt fails.
  - `"local"`: Strictly forces the local llama.cpp model. Cloud use then requires `cloud_fallback_enabled: true`.
  - `"google"`: Strictly forces Google Translate via WinHTTP.
  - `"openai"` (0.10.1+): Strictly uses the OpenAI-compatible API configured in the `openai` block below; there is no fallback to the local model or Google while it is pinned.
  - `"user_gguf"` (0.10.1+): Uses a `.gguf` model you registered yourself (tray > Translation engine > User-selected (.gguf)). It is served through the same shared engine host as `"local"`, with the registered id kept in `user_model_id`.
- `model_path`: Legacy key, kept only for migrating older configs. Since 0.10.1 the local engine is the shared engine host, which always loads the pinned model from the shared store (`%LOCALAPPDATA%\Emebala\Common\models\Hy-MT3-1.8B-Q8_0.gguf`, or the legacy Hy-MT2 filename when an upgrade is declined); the value of this key drives no serving decision anymore. The installer still records the shared-store absolute path here so existing configs stay valid, but editing it has no effect.
- `source_language` / `target_language`: Legacy single pair, kept only for migrating older configs. The runtime uses the two context pairs below.
- `drag_source_language` / `drag_target_language`: Language pair for **drag-to-translate** (tooltip/drag icon). Defaults on first install: source `Auto Detect`, target = your Windows display language (the OS language at the moment config.json is first created). Once a config.json exists the pair is sticky and later launches keep the stored values.
- `drag_target_pinned` (default `false`): whether the drag target is a target you picked explicitly. `false` (key absent on older configs) marks `drag_target_language` as a never-touched automatic default that the same-language collision pivot may still adjust per request; `true` means the drag target came from an explicit pick and is never re-pivoted. Cleared by the reset-to-defaults action.
- `type_source_language` / `type_target_language`: Language pair for **typing** translation. Defaults: source `Auto Detect`, target `English`.
- `auto_send`: If `true`, an <kbd>Enter</kbd> keypress is synthesized after replacing text (chat send / editor newline). Default `false` (translation replaces text but does not send). Toggle live with <kbd>Ctrl</kbd>+<kbd>Shift</kbd>+<kbd>Enter</kbd>.
- `sound_enabled`: Enables synthesized audio tones for hotkey actions.
- `drag_to_translate`: Master switch for the drag-to-translate (double <kbd>Ctrl</kbd>+<kbd>C</kbd>) feature.
- `back_translation_enabled` (0.10.6+, default `false`): Floating back-translation verification. When `true`, every successful translation is translated back into the language you typed and the result is shown in a floating card, so you can judge whether the meaning survived the round trip. Opt-in because it costs a second engine round trip per translation; toggle live from the tray **Floating Back-Translation** row. Configs written before 0.10.6 lack the key and read it as `false`.
- `cloud_fallback_enabled`: Privacy consent gate. When `false` (default), a strict `local` engine pin NEVER sends your text to the cloud, even after a local failure. (Selecting `engine_type: "auto"` is itself the documented consent to the seamless cloud fallback.)
- `local_context_enabled` (default `false`): Local-engine translate-context pilot. When `true` AND the shared engine host advertises the `context_v1` capability, the app sends the previous translated lines of the same window to the local engine as translation context. Applies to the **built-in local engine only**: the `user_gguf` route (your own registered `.gguf` model, served by the same shared host) is excluded even when this flag is on, because a user model carries an arbitrary chat template. Default `false`: the feature is a pilot, so existing installs (key absent) and fresh installs both start disabled; against a host that does not advertise `context_v1`, nothing is sent. Known residual: the same-window rule compares the window handle AND its owning process, so context never crosses an application, but a same-process window that later inherits a closed window's handle value can be offered that earlier window's lines (same app, same user, on this device, and the pilot is off by default).
- `engine_host` (0.10.1+): Shared local inference engine (`Emebala.Engine.exe` + its translation worker) settings.
  - `enabled` (default `true`): route local translations through the shared engine when it is available.
  - `spawn` (default `true`): start the engine on demand when it is not running (fixed path `%LOCALAPPDATA%\Emebala\Common\engine\Emebala.Engine.exe`).
  - `idle_exit_ms` (default `600000` = 10 minutes): persisted for observability only — the engine applies its own 10-minute idle-exit default and this value does not change it. When the engine exits, the next translation request respawns it automatically.
  - `worker_idle_ms` (0.10.3+, default `90000` = 90 seconds): how long a translation worker may sit unused before the engine host exits it to free its memory. The host reads this value once at startup from `config.json`; values below 5000 clamp to 5000, above 86400000 (24 h) clamp to 86400000, and 0 or negative restores the default. The next translation after an eviction respawns the worker automatically.
  - `warmup` (0.10.3+, default `false`): global translation-model load policy, editable in the settings hub's **Engines & Models** tab combo. When `false` ("Load when used (recommended)"), the worker and the model stay unloaded until your first translation, keeping memory free at the cost of a slower first translation. When `true` ("Preload"), the app holds a standing engine-host connection so the worker is pre-spawned and the pinned model is loaded in the background. The first translation starts immediately, but the model stays resident until the app exits. In the GGUF model manager, **Set model** (or double-clicking a row) activates that model. Since the 2026-11-29 replacement, per-model residency is display-only there; the old per-model **Load mode** button is gone. That change does not remove this global warmup control.
  Whenever the engine cannot be used (missing binaries, connection failure, version/token mismatch, busy, timeout), translation does not fail silently: the app offers a one-click repair, falls back to the cloud engine under the normal consent rules, or shows a clear notice that local translation is unavailable.
- `openai` (0.10.1+): Settings for the OpenAI Compatible engine — `base_url`, `model`, and the API key, stored Windows-user-encrypted as `api_key_dpapi` plus an `api_key_sha256` integrity digest (never in cleartext). Normally written for you by the settings dialog; `http_consent_given` records your explicit consent before a plaintext `http://` endpoint is used; `http_consent_origin` records the canonical origin (`host:port`) the plaintext-`http://` consent was granted for, and a different origin never inherits the grant. Since 0.10.11 the block also carries an opt-in temperature pair: `send_temperature` (default `false`) and `temperature` (default `0.2`, clamped into `[0, 2]` at load and at write). While the switch is `false` — the shipped default — the request body is byte-for-byte what older builds sent: no `temperature` key at all, so the server applies its own default ("Auto (server default)" in the dialog). Setting it to `true` ("Custom") adds `"temperature": <value>` to every chat request; the value is a finite JSON number, never `nan`/`inf`, and exactly `true` (case-sensitive) enables the send — anything else reads as `false`. The pair travels with the named profile: each `openai_profiles` entry keeps its own copy, and profile activation refills the dialog. The switch is deliberately opt-in and `top_p` / `top_k` / `repetition_penalty` are **never** sent to an OpenAI-compatible endpoint. Reasoning models (o1, o3, gpt-5, DeepSeek-R1, QwQ, …) reject a temperature request: the dialog warns you when Custom is on, the client additionally omits the key for a known reasoning model name, and if a server still answers HTTP 400 the app retries once without the temperature key (the extra retry attempt exists only while the switch is on, so default request volume is unchanged). Each `openai_profiles[]` entry is a named profile with the same block shape (name plus the connection, model, prompt and temperature fields); `openai_profiles` is emitted only after a profile is saved, and activating a profile refills the dialog. The block also carries the Explain leg's own `explain_reasoning_effort`, `explain_send_temperature` and `explain_temperature` keys and the one-time `explain_image_consent_once` / `explain_image_consent_origin` record (documented below).
- `openai.explain_reasoning_effort` (default `""`): the Explain leg's own reasoning effort. `""` follows the translate block's `reasoning_effort` (the pre-0.10.14 behavior); a non-empty value overrides the Explain request only, with the same 64-character clamp and server-advertised token rules as `reasoning_effort`. The translate and Explain legs therefore never leak into each other.
- `openai.explain_send_temperature` / `openai.explain_temperature` (default `false` / `0.2`): the Explain leg's opt-in temperature pair with the same names and semantics as the `send_temperature` / `temperature` pair, clamped into `[0, 2]` at load and write. While `false` the Explain request carries no `temperature` key at all; the translate pair never leaks into the Explain leg.
- `openai.explain_image_consent_once` / `openai.explain_image_consent_origin` (conditional, inside the `openai` block only while true): the one-time image-send consent record. The first confirmed image explanation (clipboard image or screen-region capture) stores `explain_image_consent_once: true` together with the canonical origin it was confirmed for. Later images to the same provider are sent without asking again; a different origin, or a stored grant without an origin, re-shows the consent card. Absent on every fresh and pre-0.10.14 file, so the card is shown for the first image.
- `user_model_id` (0.10.1+): Registry id of the `.gguf` model you registered in the user model manager; this is what `engine_type: "user_gguf"` serves.
- `user_languages_version` / `user_languages` (0.10.8+): Your own registered languages (the **My languages** group) and their cached capability-probe verdicts. App-managed through the tray add/manager dialogs; the block-local version is 1, an absent key reads as 1, and a block from a newer schema version is preserved verbatim and refused for editing. The entry/probe schema and every byte cap are documented in `config.example.json`.
- `system_prompt` / `system_prompt_override` (0.10.12; unified **Custom instructions** editor in 0.10.14): optional at the common top level, inside `openai`, inside `local`, inside `user_gguf`, and inside each `openai_profiles[]` entry. Absent keys mean Inherit (shown as **Apply**). A lone text key preserves legacy Custom behavior; `custom` with empty text means Empty (send none); `builtin` selects the built-in prompt. Custom renders `{source}` and `{target}` per request. Invalid, empty, unknown, whitespace-suffixed, or mistyped override tokens stop inheritance and refuse saves until repaired. Text is plaintext and sent to the selected engine/provider with every request; Google is excluded. For the Local and User-GGUF scopes the shared engine host receives the rendered text as the optional `custom_prompt` member (capability `custom_prompt_v1`) and prepends it to the official user turn; hosts older than that capability ignore it. The standalone Explain instruction is `explain_system_prompt` (its own **Explain prompts** family in the editor), not one of these keys.
- `system_prompt_presets` (0.10.12): one optional shared array of at most three `{ "name": "...", "text": "..." }` slots used by every scope, every named profile, and the Explain family. An absent key creates no serialized key and changes no existing bytes; fresh slots are empty. Names are capped at 96 UTF-8 bytes and text at 16,384 UTF-8 bytes. Nonempty banks retain all three positions so clearing one slot never renumbers another; a fully cleared bank is `[]`. Malformed containers or entries, extra slots, non-string fields, and over-cap values are Invalid and block `SaveToFile` while preserving the original file until repaired or cleared. Presets are storage only: Load copies text into a Custom draft requiring Apply, Save writes the bank slot immediately without changing the active scope, and no request reads the bank.
- `custom_prompt_to_engine_enabled` (0.10.14, default `true`): the kill switch for local custom-instruction delivery. When `true`, a custom instruction saved for the Local or User-GGUF scope is sent to the shared engine host (the optional `custom_prompt` member behind the `custom_prompt_v1` capability) and prepended to the official user turn. Set `false` to stop sending it; the OpenAI-compatible engine's own `system_prompt` scopes are unaffected. The key is absent on pre-0.10.14 files and then reads as `true`.
- `diag_log_enabled`: **Master switch** for the diagnostic log FILE. Default `false` — a shipped build writes no log file at all (the file is opened lazily, only on the first enabled write). Tick **Diagnostic log** in Settings → Account & Privacy and press [확인] to start logging in the current session; hand-editing this key in `config.json` takes effect at the next start instead. See [Privacy & Data Handling](#privacy--data-handling-technical) §6.
- `diag_log_content`: Diagnostic-log privacy gate, **subordinate to `diag_log_enabled`**. When `false` (default, and while the master switch is off), logs record **shape only** — key codes, lengths, timings, window class. Set `true` to additionally record user content (typed characters, window titles, captured text, translation output). **Applies through the settings hub immediately in both directions** — un-ticking it stops content recording for the rest of the run, no restart needed (hand-edited, the key follows `diag_log_enabled` at the next start). If the settings file itself cannot be written, the in-session gates **keep** the values the checkboxes show (consent fails CLOSED: a withdrawn content consent stays off for the rest of the run and is never silently re-enabled; 261128_0001 fix round 4, R2-16), while the in-memory config pair reverts to the surviving file, so a restart re-applies the last **saved** consent pair exactly as the file holds it (never an unsaved draft) and the next start cannot silently reverse the decision, and a settings hub reopened afterwards ticks the boxes from those live runtime gates instead of the reverted file values, so the dialog never contradicts what is actually being recorded (261128_0001 fix round 5, R5-03). The dialog stays open with the status row naming the save failure in its own dedicated localized message (261128_0001 final-completion, R2-15 caption). `content: true` with `enabled: false` still writes nothing. Only enable while actively troubleshooting: your typed content will be written to disk.
- `privacy_notice_shown`: One-shot record of the blocking first-run privacy notice. Default `false` — a fresh install shows the notice once; dismissing it sets the flag to `true` so it never re-appears. Do not set this by hand unless you understand what the notice says.
- `drag_hotkey`: Drag-capture gesture pattern; only `"double_ctrl_c"` is supported.
- `hotkey_toggle` / `hotkey_lang` / `hotkey_mode` / `hotkey_selection_translate` (0.10.10+): Trigger combos in `Mod+Key` form (defaults `F9`, `Ctrl+F9`, `Ctrl+Shift+Enter`, `Ctrl+Alt+T`; invalid values fall back to defaults). Selection translation replaces the current selection in place and does not run while paused. Editing the file by hand needs a restart; applying through the settings hub re-installs the keyboard hook in-session (§ "Customizing hotkeys via `config.json`").
- `temperature` / `top_p` / `top_k` / `repetition_penalty`: Sampling parameters for the local and user-`.gguf` engines. These keys have been in `config.json` for a long time, but **since 0.10.11 they actually take effect**: at every app start, and again whenever the settings hub applies a change, the app merges them into the shared engine policy file (`%LOCALAPPDATA%\Emebala\Common\engine_client_policy.json`, under `clients → emebala-chat → sampling`; `repetition_penalty` maps onto the file's `rep_pen` key). The merge rewrites only those four values — the sections belonging to the other Emebala apps and any unknown keys are preserved — and the engine picks the new values up on its next policy read without a restart. The settings hub offers four presets (0.10.11): **Accurate** (the shipped defaults `0 / 0.6 / 20 / 1.0`, deterministic), **Natural** (`0.7 / 0.6 / 20 / 1.05`, the Tencent Hy-MT model card recommendation; the publisher card and GGUF metadata disagree on `top_p`, so existing presets are unchanged), **Balanced** (`0.3 / 0.85 / 40 / 1.05`) and **Custom** (the four edit fields). The hub's status line tells you which engines the values apply to: they do nothing on the Google and OpenAI-compatible engines, and at temperature 0 the engine serves greedy translation so `top_p`/`top_k` are ignored. **If the policy file cannot be written** (unreadable/corrupt document, wrong schema version, another app's section not an object, a document — or a merged rewrite — over the 1 MiB size cap, a reparse point in the path, or an I/O failure) the hub refuses the whole apply, jumps the dialog to the Advanced tab so the line "could not save the sampling settings to the engine policy file" is actually visible and focused, and keeps the dialog open so [취소] still means discard; a failed sync at startup never blocks the app — it is logged shape-only and the engine keeps serving with the last policy it read. A per-model override wins over these values: see `user_model_id` and the model registry profiles below.
- Per-model sampling profiles (0.10.11, engine side): a user-registered `.gguf` model may carry its own `profiles` block in the shared model registry (`%LOCALAPPDATA%\Emebala\Common\models\registry.json`). When the chat engine translates with such a model, the precedence is **model profile → the `emebala-chat` policy values above → compiled-in defaults**, and every model added through the app since 0.10.11 is seeded with the Balanced profile automatically (existing profiles are never touched, and a profile is only used when all four values are inside the valid ranges). The bundled Hy-MT3 model carries no profile, so it is served by the policy values above. MT3 and MT2 share the same chat template and 8192 context length; the migration changes neither sampling presets nor context size.
- `badge_x` / `badge_y`: Screen coordinates of the floating badge (`-1` places it at the bottom-right of the primary monitor, above the taskbar).
- `explain_*` (0.10.14, drag-bar Explain): `explain_on_drag` (default `true`) adds the **Explain** half to the floating drag bar; when the key is ABSENT in an existing `config.json` the app seeds it from `drag_to_translate` at load (a disabled drag bar never comes back) and writes it back. `explain_allow_openai_fallback` (default `false`) lets the built-in local and Google engines route an Explain request to a configured OpenAI-compatible profile WITHOUT asking — it still requires `explain_cloud_consent`. `explain_cloud_consent` (default `false`) is the dedicated consent for generative explanation: text is sent to an OpenAI-compatible endpoint only when it is true (never inferred from `cloud_fallback_enabled` or `engine_type`), and the prompt names the destination host before the first cloud request. `explain_cloud_consent_origin` records the exact host the consent was granted for (a different host never inherits the grant). `explain_openai_model` (`""` = follow `openai.model`) overrides the model for the Explain request only. `explain_system_prompt` (`""` = the app's built-in Explain instructions) is the standalone plaintext Explain prompt (its own **Explain prompts** family in the Custom instructions editor), capped at 16,384 UTF-8 bytes, sent with every Explain request once non-empty; it is not one of the translation prompt scopes and Google and the built-in local model never receive it. Image explanations (a clipboard image, a dropped image file, or a screen-region capture of an image drag) are staged first and sent only after the image consent card is confirmed; the grant then persists once per provider in `openai.explain_image_consent_once` / `openai.explain_image_consent_origin`, and a model whose vision support the catalog cannot confirm asks a separate one-time trust card (`openai.vision_trusted_models`). The built-in Hy-MT model and Google Translate never answer Explain themselves; results are kept in memory only (LRU-20, zeroized on exit) and are never written to disk or logs.
- `hotkey_explain_selection` (default `""`): optional global hotkey that explains the current selection, an alternative to the drag-bar / tooltip Explain entry. Uses the same `Mod+Key` grammar as the other hotkeys; `""` means unset (nothing is registered, so no chord collides) and an invalid value is simply not registered. The hotkey never pastes and restores the clipboard before any network request. It is one of the gated features while signed out under the default account gate.
- `openai.reasoning_effort` (default `""`): reasoning effort sent to the OpenAI-compatible endpoint (settings dialog → Reasoning effort). `""` means UNSET and the request body omits the `reasoning_effort` key entirely — the mandatory default, because a non-reasoning model answers HTTP 400 to that key. Otherwise one of `none`/`minimal`/`low`/`medium`/`high`, or a value the server itself advertises in its `/v1/models` metadata; a server that still rejects the value is retried once without the key, and a value the selected model does not offer is preserved, not silently dropped.
- `openai.vision_trusted_models` (default `[]`, emitted inside the `openai` block only while non-empty): per-`(origin, model)` list of models you trusted as vision-capable although the vision support probe (`GET /v1/models`) could not confirm it. Each entry is one string `"origin|model"` where the origin is the canonical origin of `openai.base_url`; a trust entry binds BOTH parts and never applies across providers or models. Caps: at most 32 entries of at most 1024 bytes each; entries without both parts, with an empty part, or with an extra `|` are dropped at load. Written when you confirm the Explain popover's vision trust card; declining the card is not persisted.
- `openai_model_history` (default `[]`, app-managed): model-id history behind the OpenAI settings window's model combo — the combo lists this history first, then the fetched `/v1/models` list, deduped in that order. At most 32 trimmed entries, empty and duplicate entries dropped in order. A purely local convenience list: it is never sent to any endpoint.
- `telemetry_*` (0.10.14, optional anonymous usage stats, default OFF): `telemetry_consent` (`"unset"` = nothing is ever sent; `"granted"` = one tiny allowlisted HTTPS POST per UTC day), `telemetry_schema_version`, `telemetry_policy_version` and `telemetry_schema_hash` (the local consent record — a schema or policy change resets consent to `unset` and re-asks), `telemetry_last_attempt_utc_date` (caps sends to one per UTC day), `telemetry_last_sent_utc_date` (records the last successful 2xx send), `telemetry_consent_at_utc` (when consent was granted), and `telemetry_prompt_shown` (the app-managed one-shot prompt latch; deleting the key makes the dialog re-ask once). The payload is a strict allowlist (app version, OS family, engine mode, provider booleans, official-model enum, GGUF size bucket, provider class, UTC date) and never carries text, keys, filenames, paths, URLs, account IDs, language pairs, or IPs. Change it any time in the settings hub's Account & Privacy tab, which shows a live preview of the exact JSON. Build-time kill switch: `-DEMEBALA_TELEMETRY=OFF` compiles the feature out entirely. **Worker token note (270101 W1R):** the client now sends the `x-emebala-token` header with a compile-time default token (`emebala-chat-telemetry-v1`, overridable with `-DEMEBALA_TELEMETRY_TOKEN=...`); a deployment binds the Worker's `TELEMETRY_TOKEN` secret to the SAME value (rotate both together). While the binding is absent the Worker accepts writes and answers `204` with an `x-emebala-auth-warning: TELEMETRY_TOKEN-unbound` header. The Worker caps writes at 120 per client per UTC day and its in-memory counter map is bounded (oldest-entry eviction).
- `account_auth_enabled` (default `true`): Emebala Family account sign-in surface (email/password and Google against `https://api.emebala.org`, with a shared supporter trial account shown in the sign-in window for typing in without registering). The session is a DPAPI-wrapped envelope at `%LOCALAPPDATA%\Emebala\Common\account_session.json` (per-user, protected DACL, named-mutex refresh protocol), never stored in `config.json`. This key is also the feature gate (`AccountManager::FeaturesGateOpen()`): while it is `true` and you are signed out, the five global hotkeys (toggle, cycle target language, auto-send toggle, selection translate, Explain selection), the Explain entries (drag bar, tooltip, selection hotkey), and the floating back-translation toggle are gated off — the hook-registered hotkeys pass through to other apps, the Explain selection hotkey is ignored, the hub rows grey out, and typing translation and drag-to-translate keep working. Signing in (or the supporter trial account) opens every gated feature. Set `false` to remove every auth surface and restore the pre-0.10.14 ungated behavior. Account management is reachable from Chat too: the Account & Privacy tab's **Manage account page…** button mints a one-time portal link (`POST /api/auth/portal-link`) and opens the web account page in your browser, where profile editing and account deletion live (Emebala Reader offers the same account portal).
- ~~`account_news_optin`~~ REMOVED 270101 W1R-3C (the key was never wired to any UI; a legacy copy round-trips as an unknown key and can be deleted).
- `badge_visible` (default `true`): show/hide the floating translation badge. Persisted across restarts and written back on every save; the key is absent on `config.json` files written before 0.10.14 and then reads as `true`. The tray row and the badge stay in sync; the key controls only the badge's visibility, not translation.
- `tooltip_font_scale` (default `1.0`): shared reading-text zoom for the translation tooltip's and the Explain popover's −/+ buttons (0.10.14). One scale multiplies the READING text only (the translation body and the back-translation comparison bodies); headers, buttons and the provenance chip keep their own sizes. Each −/+ press steps it by 0.15 and the value clamps into `[0.7, 1.8]` at read/write; the app writes the key only while it differs from `1.0`, and an absent key reads as `1.0`.
- `smart_bypass_pulse` (default `true`, 0.10.14): quiet badge micro-reason when the smart-bypass filter skips your input — a ~1.2 s bubble naming the reason ("already Korean" / "link or number skipped" / "script mismatch"), so "why didn't it translate?" answers itself. Turn it off in the settings hub for a fully silent bypass. Never records or sends anything.
- `sandbox_shown` (default `false`, app-managed, 0.10.14): one-shot first-run practice-card record; the app sets it only after the tiny "try it here" input box has actually been shown. Deleting the key (or setting `false`) makes the card appear once more on the next start. Purely local.
- `tutorial_shown` (default `false`, app-managed, 0.10.14): one-shot first-run interactive tutorial record; the app sets it to `true` once the tutorial has actually been shown, so it appears exactly once. Deleting the key (or setting `false`) makes it show again; an absent key reads as `false`. Purely local, never sent anywhere.

</details>

## Privacy & Data Handling (Technical)

This is the full, technically detailed privacy specification for Emebala Chat. The
first-run privacy popup is only a digest — it ends with "You can re-read this anytime
in the README file", and this section is what that pointer refers to. The installer
ships a copy of this file as `{app}\README.md` (the install folder, typically
`%ProgramFiles%\Emebalachat\README.md`), so it is present on every machine, even one
with no internet access.

### 1. The Privacy Contract (ADR-002)

Emebala Chat follows one three-row privacy contract (ADR-002). The core translation row
is always on. The Emebala account sign-in surface is on by default (`account_auth_enabled:
true`) but account data moves only when you sign in; the anonymous usage stats row is off
by default and activates only when you explicitly opt in. Each row is independent of the
others and of diagnostic logging.

| Surface | Default | What it means |
|:--------|:--------|:--------------|
| **Core translation** | Always on | **Free, server-free, and login-free forever.** No Emebala account or sign-in is ever needed to translate — typing translation and drag-to-translate work while signed out. Emebala runs no translation backend: the local model computes on your own CPU/GPU, and the Google Translate and OpenAI-compatible engines talk directly to the service you chose. |
| **Optional Emebala account** | Sign-in surface on by default (`account_auth_enabled: true`); no account data moves until you sign in | Sign in only if you want optional cross-app sync (presets, glossary, user languages, preferences) shared between Emebala apps through `api.emebala.org`. While signed out under the default account gate, the five global hotkeys, the Explain entries, and the floating back-translation toggle are gated off (`AccountManager::FeaturesGateOpen()`); typing translation and drag-to-translate keep working. Signing in — or the shared supporter trial account — opens them. `account_auth_enabled: false` removes every auth surface and restores the old ungated behavior. |
| **Optional anonymous usage stats** | Off (default OFF) | A neutral one-time choice with equal-weight buttons (default focus "Don't Share"). If you opt in, at most one tiny stateless HTTPS POST per UTC day goes to a separate, isolated endpoint (`https://telemetry.emebala.org/v1/ping`). Strict allowlist only; never linked to an account or an install ID. The Worker stores no IP address, no User-Agent, and no ID. Cloudflare Analytics Engine stores an event timestamp, purged automatically after 3 months. |

- **Core translation: server-free, login-free forever.** There is no Emebala-run
  translation backend and no Emebala server that receives your translated text. Typing
  translation and drag-to-translate never check, need, or nag for an account.
- **Optional Emebala account (sign-in surface on by default; no account data sent until
  you sign in).** Sign in with email/password or Google OAuth in your system browser; a
  shared supporter trial account is shown in the sign-in window to type in without
  registering. While signed in, the shared cross-app session is kept in a
  DPAPI-encrypted file on your device (`%LOCALAPPDATA%\Emebala\Common\account_session.json`);
  account and sync data live on `api.emebala.org` under the [Emebala privacy policy](https://emebala.org/privacy/).
  **The default `account_auth_enabled: true` makes sign-in the gate for five convenience
  features:** the global hotkeys (<kbd>F9</kbd> toggle, <kbd>Ctrl</kbd>+<kbd>F9</kbd>
  cycle language, <kbd>Ctrl</kbd>+<kbd>Shift</kbd>+<kbd>Enter</kbd> auto-send toggle,
  <kbd>Ctrl</kbd>+<kbd>Alt</kbd>+<kbd>T</kbd> selection translate, and the Explain
  selection hotkey), the Explain entries (drag bar, tooltip, selection hotkey), and the
  floating back-translation toggle. While signed out, the hook-registered hotkeys pass
  through to other apps, the Explain selection hotkey is ignored, and the gated hub rows
  grey out. Account management (profile editing, account deletion) lives on the web
  account portal, reachable from the hub's **Manage account page…** button
  (`POST /api/auth/portal-link`) as well as Emebala Reader.
- **Optional anonymous usage stats (default OFF, explicit opt-in only).** Nothing is
  sent before you explicitly opt in. Closing or dismissing the one-time dialog
  counts as "no" forever. The payload is a fixed, stateless allowlist (`schema: 1`):
  `schema`, `app`, `app_ver`, `utc_date` (UTC day only), `os_family`
  (`win10`/`win11`/`other`), `gpu_class`, `engine_mode`, `providers.*`
  (boolean `0`/`1` per provider), `builtin_model` (official stem only),
  `user_gguf_bucket` (file-size bucket only — never a filename), and
  `openai_provider_class` (host class only — never a URL). Never sent: translation
  text, clipboard content, prompts, presets, API keys, filenames or paths, language
  pairs, account IDs, or any persistent identifier. The isolated Worker
  (`telemetry.emebala.org`) stores no IP address, no User-Agent, and no ID;
  Cloudflare Analytics Engine stores an event timestamp, purged automatically after
  3 months. You can turn stats off at any time in the Settings hub; turning them
  off cancels any in-flight request immediately.
- **External communication happens only when you turn it on.** The complete list of every case in which the app talks to the outside world:
  - **Cloud translation, behind the consent gate.** The Google Translate client (§3) sends exactly one thing: the single string you asked to translate, and only under the consent rules of §4. Pinning `engine_type: "local"` with `cloud_fallback_enabled: false` (the default) sends nothing at all.
  - **A user-configured OpenAI-compatible engine.** Requests go only to the base URL you entered yourself, and only after you configured that engine; the app never falls back to it implicitly (its key is stored DPAPI-protected and shown back only masked, see [Key Features §2](#2-translation-engines-and-routes)).
  - **Update and model downloads, on your explicit request.** The About window's **Check for updates** (0.10.2+) fetches the GitHub release metadata and, when you ask it to, downloads the installer; the in-app model download fetches the pinned Hy-MT3 GGUF from its revision-pinned Hugging Face URL. Those two verify the SHA-256 of what they downloaded before anything is run or served. The `.gguf` manager's own **Add from Hugging Face** download (same window family as the model list) is a third, separate request to the URL you entered: it validates the downloaded file's GGUF structure before registering it rather than a pinned hash. Neither runs in the background.
  - **Explain, on your explicit trigger and consent.** A text explanation sends the selected text (never anything else) to the OpenAI-compatible profile you configured, and only after the dedicated `explain_cloud_consent` covers that host. An image explanation sends the staged clipboard image, dropped image file, or screen-region capture only after the image consent card is confirmed (then once per confirmed provider origin); a model whose vision support the catalog cannot confirm asks a separate one-time trust card first. Google and the built-in local model never receive Explain data.
  - **Optional anonymous usage stats, only after explicit opt-in.** At most one HTTPS POST per UTC day to `https://telemetry.emebala.org/v1/ping` with the allowlisted fields above. Nothing is sent while the choice is off or unset, and a fresh install sends nothing.
  - **Optional Emebala account, only after you sign in.** Sign-in and optional cross-app sync talk to `https://api.emebala.org`; a signed-out app sends nothing there. The **Manage account page…** button mints a one-time portal link through the same host and opens it in your browser.
  - Nothing else. The About window's links, including the heart support button, open your *browser*; the app itself fetches nothing from them.
- **Diagnostic logging is OFF by default** (§6): a shipped, untouched install writes no log file at all, and logs are shape-only unless you explicitly opt in to content.

### 2. Translation pipelines — know which one you are on

**(a) Local model → zero egress.** With the `Hy-MT3-1.8B` GGUF model present (or the retained legacy Hy-MT2 model after a declined migration) and the
engine set to `local` (or `auto`, which prefers the local model when it exists),
translation runs entirely on your own CPU/GPU via llama.cpp. This path makes
**zero network calls** — the inference is a pure on-device computation, and no text
leaves the machine while it serves. CUDA GPU offload falls back automatically to
CPU-only loading when no compatible GPU is present; the model file is SHA-256
verified before load (see §7). The 0.10.1 shared inference host
([Key Features §2](#2-translation-engines-and-routes)) is equally local: it talks to
the app over a Windows named pipe reachable only from your own user account —
never over TCP/HTTP — and it follows the same logging policy, shape-only and
opt-in (§6). The pinned model file itself is only ever replaced together with
a matching Emebala app update — no background model swap ever happens.

**(b) Google web translation → cloud.** The cloud path is a plain HTTPS GET against
Google's public, keyless web-translation endpoints. It is real translation by a real
third party (Google): **whatever single text you ask to translate is transmitted to
Google and processed on Google's servers.** §3 states exactly what leaves, over what
transport, and to which hosts.

**(c) OpenAI-compatible endpoint → your own cloud provider.** Only reachable when you
configure it; the request goes to the base URL you entered, carrying the text, your
model name, and your DPAPI-protected key, and never falls back to Google or the local
model on its own.

### 3. The cloud (Google) path, precisely

Implemented in [`src/google_translate.cpp`](src/google_translate.cpp):

- **Endpoints (fixed, hardcoded hosts — no configurable destination exists):**
  - Primary: `https://clients5.google.com/translate_a/t?client=dict-chrome-ex&sl=<src>&tl=<tgt>&q=<text>`
  - Fallback (used only if the primary fails): `https://translate.googleapis.com/translate_a/single?client=gtx&sl=<src>&tl=<tgt>&dt=t&q=<text>`
- **Transport:** HTTPS only. The WinHTTP session is opened with
  `WINHTTP_FLAG_SECURE` (TLS) — there is no plaintext HTTP path in the client.
- **Data sent per request:** the URL-encoded text of the single string being
  translated (`q=`), plus the source and target language codes (`sl=`, `tl=`).
  Nothing else: no machine name, no user identity, no window titles, no clipboard
  history, no other pending text. One translation = one string.
- **No API key, no cookies, no OAuth, no account.** These are the same keyless
  endpoints a Chrome browser hits for in-page translation.
- **Hardened response handling:** the read loop enforces a 10 MiB cap on the
  response body (`kMaxResponseBodyBytes`) and fails closed beyond it; request
  timeouts are pinned per endpoint with a total budget ≤ 8 s, so a hostile or
  hijacked handler cannot hang or memory-exhaust the process.
- **Keystrokes are never transmitted.** The keyboard hook is a local trigger
  mechanism only. In cloud mode, exactly one thing leaves the machine at the moment
  you commit a translation: the finished source string you asked to translate.

### 4. The automatic-fallback disclosure and consent gate (READ THIS IF YOU DID NOT INSTALL THE LOCAL MODEL)

This is the most important privacy behavior in the app, and it is why the first-run
popup exists:

- **Installer default:** if you **skip or decline** the ~1.9 GB model download during
  setup, the installer writes `engine_type: "google"` into the generated
  `config.json` ([`installer/setup.iss`](installer/setup.iss), `CreateConfigFile`).
  A clean machine that declined the model therefore operates on the **Google cloud
  path** — your translated text goes to Google, not to Emebala (there is no Emebala
  server; see §1).
- **Auto-engine fallback:** with `engine_type: "auto"` and no local model present,
  the engine resolves to Google Translate ("Zero-Install") at runtime
  ([`src/engine.cpp`](src/engine.cpp), `RefreshActiveEngine`). Choosing `auto` is
  itself the documented consent to this seamless fallback.
- **The blocking first-run notice:** on the very first launch after install (tracked
  by the `privacy_notice_shown` flag), the app shows a modal privacy notice in your
  UI language **before** the translation engine, worker threads, and keyboard hooks
  are constructed ([`src/main.cpp`](src/main.cpp), REQ-208 block after
  `I18n::Initialize`). This ordering is a structural gate, not a courtesy: while the
  popup is up, no hook procedure exists and nothing can be translated, so **no text
  can reach Google before you have actually seen the disclosure** and dismissed it.
- **Strict no-egress recipe:** install the local model, pin
  `engine_type: "local"` — equivalently, pick **Local LLM** under
  **Translation Engine** in the tray icon menu, which is what the first-run
  privacy popup points to (T7/SEC-1R) — and keep
  `cloud_fallback_enabled: false` (the default).
  Then even a local failure never sends text to the cloud — translation returns
  empty instead ([`src/config.hpp`](src/config.hpp), `cloud_fallback_enabled`).
  A `local` pin with a missing model honestly reports `Local (Model Missing)` and
  pre-blocks requests rather than masquerading as cloud.

### 5. End-to-end data flow (nothing is captured that you do not submit)

Text reaches the translator through exactly two user-triggered flows:

- **Typing pipeline:** you type (keys are intercepted locally, translated locally,
  re-emitted locally); on <kbd>Enter</kbd> the text present in the focused field is
  taken, translated via §2a or §2b, and re-typed in place. Only the final string is
  ever a candidate for the cloud path — and only in cloud mode.
- **Drag-to-translate:** double <kbd>Ctrl</kbd>+<kbd>C</kbd> reads the clipboard
  selection you just made, translates it, and pastes the result on drop. The
  clipboard read happens only on this explicit gesture.
- **Clipboard isolation:** temporary clipboard text is flagged with Windows privacy
  exclusions (`CanIncludeInClipboardHistory = 0`, `CanUploadToCloudClipboard = 0`),
  so it never appears in <kbd>Win</kbd>+<kbd>V</kbd> history or Cloud Clipboard.
  Original clipboard contents are snapshotted (RAII) and fully restored after the
  paste, including non-text formats. **Bounded exposure window:** the translated text
  does sit on the system clipboard for the paste window (the 120 ms settle delay plus
  the paste itself), and those exclusion tags are advisory — Windows honors them,
  third-party clipboard managers are not required to and may read the text while it is
  there. A copy you make while a translation is in flight is kept, not overwritten by
  the restore.
- **TTS:** speech synthesis uses the local Windows voice engine; audio never leaves
  the machine.

**Screen capture exists in exactly one feature, behind an explicit consent card.**
The Explain / Image-Translate feature (`src/win32_input.cpp`, `CaptureScreenRectPng` and
`TryExpandDragRectToImageElement`) is the only code path in `src/` that reads screen
pixels:

- **When it runs.** Only for an Explain request started by an explicit drag-gesture
  Explain (the drag bar's **Explain** half) whose clipboard produced no text and no
  picture. It **never runs on the translation path**: typing translation and
  drag-to-translate never capture the screen, a clipboard image is read only from the
  clipboard your own copy put there, and a dropped image file is read only from the
  path you dropped onto the window.
- **How it captures.** A <kbd>BitBlt</kbd> of the drag rectangle; for a small drag
  (≤ 48 px) the rectangle is first expanded to the whole image element under the drag
  center through UI Automation (`IUIAutomation`: an Image control always, a Group only
  when a bounded subtree probe proves it carries no text). The expansion is bounded,
  fails soft back to the exact drag rectangle, and a capture over the 16 MP source cap
  is refused before any bitmap is allocated.
- **What it protects first.** The app hides its own tooltip, drag bar, and Explain
  popover and waits (bounded) for them to leave the screen before the single capture;
  if any of them cannot be hidden in time the capture is skipped rather than risk
  sending the app's own pixels, and the same skip applies when the popover re-shows
  between the wait and the <kbd>BitBlt</kbd>.
- **What is sent, and when.** Captured or clipboard pixels are normalized and
  re-encoded to PNG in memory through WIC: only decoded pixels are written, so every
  source metadata chunk (EXIF, comments, thumbnails) is dropped. Nothing egresses at
  capture time: the image is staged, the consent card names the destination host, the
  model, and the actual pixel size, and the image is sent only after you confirm. That
  confirmed consent is stored once per exact provider origin
  (`openai.explain_image_consent_once` + `openai.explain_image_consent_origin`); a
  different host asks again. A model whose vision support the catalog cannot confirm
  gets a separate one-time trust card (`openai.vision_trusted_models`) before any image
  is sent. No OCR runs anywhere.

### 6. Diagnostic logs — OFF by default, opt-in, and honestly bounded

- **Master switch `diag_log_enabled`, default `false`:** a shipped, untouched install
  writes **no log file at all** — zero file I/O. The logger defers the file open
  lazily; the first write happens only after you turn logging on — through
  Settings → Account & Privacy → **Diagnostic log** + [확인] (takes effect in the running
  session) or by setting `diag_log_enabled: true` in `config.json` and restarting
  ([`src/diag_logger.cpp`](src/diag_logger.cpp), `SetEnabled`/`OpenLogFileLocked`).
- **Location:** `%LOCALAPPDATA%\Emebalachat\logs\emebalachat_yymmddhhmmss.log`
  (one new file per run), next to `config.json`.
- **Shape-only by default (`diag_log_content: false`):** with logging enabled but
  content off, each real keypress records only **metadata**: virtual-key code, scan
  code, modifier flags (Ctrl/Shift/Alt/Win), IME-composing state, the foreground
  window handle and **class name**, plus timestamps, text *lengths*, engine names,
  and pipeline timings in the other log tags. Typed characters, window titles,
  captured text, and translation output are **not** written
  ([`src/hook.cpp`](src/hook.cpp), shape-only `KEY` line).
- **Honest caveat — shape-only is not anonymity:** a logged sequence of
  (vk code, scan code, modifiers) is **layout-recoverable**. Anyone who knows your
  keyboard layout can partially reconstruct what was typed from shape-only logs
  (e.g., an unshifted `A` keypress is almost certainly the letter "a"). What shape
  logs cannot tell you is where Shift/Caps altered the glyph, IME-composed syllables,
  or on-screen key remaps. If an adversary can read your `%LOCALAPPDATA%`, treat
  enabled logs as sensitive even with `diag_log_content: false`.
- **Storage risk:** logs (and `config.json`) sit **unencrypted** under your user
  profile. If your account uses OneDrive/backup sync of `%LOCALAPPDATA%`, log files
  are synced by that service — that is a Windows/OneDrive behavior, not an Emebala
  transmission, but the practical exposure is similar. Delete the `logs\` folder
  after troubleshooting.
- **Content opt-in `diag_log_content`:** a *separate*, second gate. Only when the
  master switch is on AND this is `true` do typed characters, foreground window
  titles, captured source text, and translation output get written to disk. This is
  the troubleshooting mode that can capture PII — enable it only while actively
  diagnosing, and turn both switches back to `false` afterwards. **Un-ticking it in
  Settings → Account & Privacy and pressing [확인] stops content recording immediately, in the
  running session** — a revoked consent is never left active until a restart.
  (`content: true` alone, with `enabled: false`, still writes nothing.)
- **200 MB cap:** the total `logs\` footprint is pruned automatically — oldest
  `emebalachat_*.log` files are deleted until the directory is at or below
  `kLogDirCapBytes` = 200 MiB — at every startup and again at each new-log open
  ([`src/diag_logger.hpp`](src/diag_logger.hpp)). Pruning is best-effort hygiene and
  can never delete the file currently being written.
- **stderr mirror:** debug-format output is additionally mirrored to the process's
  standard error stream when a console is attached. stderr is not persisted to disk
  and requires deliberately launching the exe from a terminal; it exists so a
  developer with the file sink off still has a live debug channel.
- **The About/Cheat Sheet window** shows the settings path
  `%LOCALAPPDATA%\Emebalachat\config.json` so both switches above are discoverable
  without reading this file first.

### 7. Settings & integrity summary

- **`config.json` location:** `%LOCALAPPDATA%\Emebalachat\config.json` (relative,
  environment-variable form — never hardcode a `C:\Users\<name>` path in docs or
  scripts). All privacy switches described here (`cloud_fallback_enabled`,
  `diag_log_enabled`, `diag_log_content`, and the optional anonymous-stats
  consent) live in this one file.
- **Model integrity:** the GGUF model is SHA-256 verified at install time (hash
  pinned in `installer/setup.iss`) and again at load time (with an on-disk marker
  cache), so a tampered model is refused instead of loaded.
- **Privacy Contract summary (ADR-002):** core translation stays free, server-free,
  and login-free forever. An optional Emebala account (opt-in cross-app sync) and
  optional anonymous usage stats (default OFF, strict allowlist, isolated
  `telemetry.emebala.org` endpoint; the Worker stores no IP/User-Agent/ID and a
  Cloudflare Analytics Engine event timestamp is purged after 3 months) activate
  only when you explicitly choose them.

## Building from Source

<details>
<summary><strong>Prerequisites, CMake + Ninja build, unit tests, and Inno Setup packaging</strong></summary>

### Prerequisites

1. **Windows 10 / 11 64-bit** (Build 19041 or newer)
2. **Visual Studio 2022** (MSVC v143 toolset with C++20 support)
3. **CMake 3.24 or higher**
4. **Ninja Build** (recommended) or MSBuild
5. *(Optional for GPU Acceleration)* **NVIDIA CUDA Toolkit 12.x or 13.x**

### Configure & Build (CMake + Ninja)

Open **x64 Native Tools Command Prompt for VS 2022** and execute:

```powershell
# Navigate to project repository
cd C:\path\to\Emebalachat

# Configure CMake with Release optimization and Ninja generator
cmake -B build -G Ninja `
  -DCMAKE_BUILD_TYPE=Release `
  -DENABLE_LLAMA_FETCH=ON

# Compile core library, executable, and test suite
cmake --build build --config Release
```

The output binaries will be placed in `build\`:

- `build\Emebala_chat.exe` (Win32 GUI application)
- `build\run_tests.exe` (Unit test console runner)

### Running Unit Tests

Emebala Chat includes a self-contained unit test suite. The current v0.10.14 NONLIVE runs measure **26,4xx+ checks, 0 failures** (environment-conditional; **Failures: 0** is the invariant). The total is environment-conditional, for example console-attachment and clipboard-staging checks, so it is not an exact acceptance count. The trailing-orphan-context CT14 suite measured **79 checks, 0 failures** in NONLIVE mode. The suite verifies every core module:

```powershell
.\build\run_tests.exe
```

Expected output (excerpt):

```text
========================================
  Emebalachat C++20 Core Test Suite
========================================
[RUN] Testing Config & Languages...
[PASS] Config & Languages tests completed.
[RUN] Testing Unicode & Normalization...
[PASS] Unicode & Normalization tests completed.
[RUN] Testing Smart Bypass...
[PASS] Smart Bypass tests completed.
...
Total Checks: 26,4xx+ (environment-conditional; Failures: 0 is the invariant)
Failures:     0
========================================
>>> ALL CORE TESTS PASSED SUCCESSFULLY! <<<
```

Shared engine stamp is `0.10.14.r23`. The same binary is registered as the CTest suite `CoreTests`; `ctest --test-dir build` runs it together with the translate-pool, VRAM-gate, installer, and crash-isolation suites (**5/5**). The current v0.10.14 NONLIVE runs measure **26,4xx+ checks, 0 failures** (environment-conditional; Failures: 0 is the invariant) with the installer gates passing and the telemetry-off build compiling clean. Independent acceptance probes passed **134/134**. The r17 final installed app, host, and worker hashes match the r16 build, and independent checks through the running installed host and worker passed **7/7, exit 0** with the installed legacy Hy-MT2 model. The exact 24,012-unit REQ-R01 input completed with **4,131 output units, 21 non-empty lines, and 10,293 ms**, followed by a successful normal translation; context-injected and no-context outputs contained no orphan closers. The post-install stock run with `EMEBALA_261209_LIVE=1` measured **21,075 checks, 0 failures, exit 0**, but its Hy-MT3-assertion blocks were skipped because no MT3 GGUF is installed, so those blocks are not counted as live PASS. The r17 installed MT2 checks supply the equivalent real host/worker completion evidence. All four installer gates passed again in r17, and the final installer compiled successfully. Interactive desktop E2E and final visual/manual QA remain unverified.

### Installer Generation (Inno Setup)

To package Emebala Chat into a single, self-extracting Windows installer:

1. Download and install [Inno Setup 6.4+](https://jrsoftware.org/isinfo.php) (older compilers are rejected at compile time).
2. Ensure `build\Emebala_chat.exe`, `build\Emebala.Engine.exe` (the shared inference host), **and** `build\Emebala.Engine.ggml-translate.exe` + `build\worker.ggml-translate.manifest` (its translation worker — both mandatory bundle components; the worker carries the unified family name since session 260930_0003; the manifest uses the per-family `worker.<family>.manifest` scheme since M7 A-1) have been built. The compile of the host target fails without them when the llama.cpp backend is enabled.
3. Run the installer gates (`python tools\check_installer_encoding.py`, `python tools\check_installer_display_text.py`, `python tools\check_uninstall_contract.py`, and `python tools\check_installer_mt3_state.py`; `python tools\check_listener_bundle.py` on a release machine where the Listener-owned staging files under `installer\bundled\engine\` exist, and `python tools\check_model_sha_sync.py` to confirm the three model-SHA pins still agree), then the Inno Setup compiler:

```powershell
& "C:\Program Files (x86)\Inno Setup 6\ISCC.exe" installer\setup.iss
```

The compiled installer will be output to:

```text
installer\output\Emebalachat_Setup_0.10.14.exe
```

</details>

<details>
<summary><strong>Project structure & architecture diagram</strong></summary>

### Project Structure

```text
C:\path\to\Emebalachat\
├── CMakeLists.txt              # Chat build; consumes the sibling engine repo (llama.cpp FetchContent)
├── LICENSE                     # MIT Permissive Open-Source License
├── README.md                   # This documentation
├── CHANGELOG.md                # Release history through v0.10.14
├── CHANGELOG.txt               # Legacy mirror; the installer ships this copy into {app}
├── AGENTS.md                   # Project guidance for coding agents
├── config.example.json         # Reference configuration template
├── installer\                  # Inno Setup 6.x packaging scripts
│   ├── README.md               # Installer build guide
│   ├── setup.iss               # Inno Setup installer script (0.10.14)
│   ├── languages\              # Bundled non-default .isl files (Chinese S/T)
│   ├── assets\                 # Optional setup icons & wizard graphics
│   └── output\                 # Compiled installer binaries
├── src\                        # Production C++20 source code
│   ├── account_constants.hpp   # Account/auth endpoint & cap constants
│   ├── account_manager.hpp/.cpp # Emebala Family account state machine + feature gate
│   ├── account_store.hpp/.cpp  # DPAPI-wrapped shared account session file
│   ├── app.manifest            # Per-Monitor V2, ComCtl32 v6, asInvoker
│   ├── app_icon.rc             # App icon + embedded manifest resource
│   ├── auth_client.hpp/.cpp    # WinHTTP account/auth client (register/login/refresh/portal-link)
│   ├── bidi_utils.hpp/.cpp     # RTL classification & first-strong direction detection
│   ├── config.hpp/.cpp         # Config serialization & 108-row registry (engine masks)
│   ├── diag_logger.hpp/.cpp    # Per-run diagnostic log (shape-only by default)
│   ├── engine.hpp/.cpp         # Router: shared engine host / Google / OpenAI-compatible
│   ├── engine_client_policy_sync.hpp/.cpp # Shared sampling-policy merge writer
│   ├── explain_coordinator.hpp/.cpp # Explain prompts, vision gates & in-memory answer cache
│   ├── gguf_validator.hpp/.cpp # Registration-time, llama-free GGUF header gate
│   ├── google_loopback_oauth.hpp/.cpp # PKCE loopback OAuth listener for Google sign-in
│   ├── google_translate.hpp/.cpp # Standalone WinHTTP Google Translate client
│   ├── hook.hpp/.cpp           # Low-level keyboard hook (WH_KEYBOARD_LL)
│   ├── hook_thread.hpp        # Dedicated hook message-pump thread
│   ├── i18n.hpp/.cpp           # 89 interface-language string tables
│   ├── language_alias.hpp/.cpp # Generated alias matrix + search matcher
│   ├── main.cpp                # Entry point, mutex, privacy gate & message loop
│   ├── model_downloader.hpp/.cpp # Consent, progress, cancel & hash-verified downloads
│   ├── model_verify_sample.hpp # Shared model-verification content sample
│   ├── mouse_hook.hpp/.cpp     # Low-level mouse hook (drag-to-translate gestures)
│   ├── openai_compatible_client.hpp/.cpp # OpenAI-compatible HTTP/SSE client
│   ├── repair_consent_filter.hpp # One-click engine repair consent filter
│   ├── smart_bypass.hpp/.cpp   # URLs, numbers, emojis, script matching filter
│   ├── sound.hpp/.cpp          # Synthesized WinMM audio notifications
│   ├── telemetry_client.hpp/.cpp # Optional anonymous usage-stats client (fail-silent)
│   ├── telemetry_payload.hpp/.cpp # Strict allowlist telemetry payload builder
│   ├── translation_coordinator.hpp/.cpp # Cross-engine translation coordination
│   ├── translation_context.hpp # Local previous-sentence context builder
│   ├── translation_history.hpp/.cpp # 10-entry, memory-only translation history
│   ├── translation_progress.hpp # Shared chunk-progress calculations
│   ├── tray_toggle_debounce.hpp # Single/double-click arbitration helper
│   ├── unicode_utils.hpp/.cpp  # UTF-8 / UTF-16 conversion & script classification
│   ├── update_checker.hpp/.cpp # GitHub release metadata, hash gate & download
│   ├── user_language_probe.hpp/.cpp # First-use user-language capability probe
│   ├── version.hpp             # App name & version string source
│   ├── vulkan_guard.hpp/.cpp   # Delay-load guard + driverless backend probe
│   ├── win32_input.hpp/.cpp    # Key injection, RAII clipboard manager & Explain image capture
│   ├── worker.hpp/.cpp         # Background pipeline worker thread
│   └── ui\                     # Direct2D presentation + native Win32 dialogs
│       ├── about_window.hpp/.cpp # About, update check & reset-to-defaults
│       ├── account_auth_dialog.hpp/.cpp # Email/password & Google sign-in dialog
│       ├── anim_scheduler.hpp  # One coalesced, auto-killing animation tick
│       ├── asset_loader.hpp/.cpp # PNG/ICO loading for D2D surfaces
│       ├── badge.hpp/.cpp      # Direct2D / DirectWrite floating pill badge
│       ├── badge_transient.hpp # Badge status/transient state helpers
│       ├── builtin_model_identity.hpp # Typed official/family-only/absent/unknown identity
│       ├── d2d_context.hpp/.cpp # Shared D2D/DWrite/WIC factories + card brush cache
│       ├── dialog_chrome_kit.hpp # Shared subclass-based dialog chrome (no owner-draw)
│       ├── dpi.hpp/.cpp        # Per-Monitor V2 DPI awareness helpers
│       ├── drag_icon.hpp/.cpp  # Draggable floating translation icon
│       ├── dwrite_helpers.hpp  # DirectWrite text/layout helpers
│       ├── explain_popover_window.hpp/.cpp # Explain / Image-Translate result popover
│       ├── gguf_model_manager_window.hpp/.cpp # User GGUF registration & activation
│       ├── icons.hpp           # Closed-geometry vector icon library
│       ├── language_search_palette.hpp/.cpp # Searchable language picker
│       ├── layered_renderer.hpp/.cpp # Layered D2D window rendering
│       ├── model_download_dialog.hpp/.cpp # Consent + model download progress
│       ├── motion.hpp          # Spring1D / tween / easing primitives
│       ├── openai_settings_window.hpp/.cpp # Endpoint profiles & model settings
│       ├── settings_hub_chrome.hpp # Native-control themed painting stack
│       ├── settings_hub_chrome_selfcheck.cpp # Painting/layout self-check helpers
│       ├── settings_hub_window.hpp/.cpp # Six-tab modeless settings hub + custom-instructions editor
│       ├── support_link.hpp    # Gumroad support-link constants
│       ├── system_prompt_editor_core.hpp/.cpp # Built-in/effective/draft prompt truth core
│       ├── telemetry_consent_dialog.hpp/.cpp # One-time anonymous usage-stats consent dialog
│       ├── text_zoom.hpp/.cpp  # Shared reading-text zoom (−/+ buttons)
│       ├── theme.hpp           # Three-theme tokens & contrast definitions
│       ├── tooltip.hpp/.cpp    # Translation/back-translation result card
│       ├── translation_editor_window.hpp/.cpp # In-memory correction & re-translate
│       ├── tray.hpp/.cpp       # Shell_NotifyIconW system tray integration
│       ├── tray_command_model.hpp # Typed tray command ids & action resolver
│       ├── tutorial_window.hpp/.cpp # First-run animated interactive tutorial
│       ├── typography.hpp      # Segoe UI Variable text-format resolution
│       ├── user_language_dialog.hpp/.cpp # Add-my-language dialog
│       ├── user_language_manager_dialog.hpp/.cpp # Probe evidence & overrides
│       └── window_chrome.hpp   # DWM/uxtheme native dark-chrome helpers
├── .github\workflows\build-test.yml # CI: configure/build, run_tests, ctest & installer gates (CPU leg)
├── tools\                      # Python/PowerShell verification & gate scripts (stdlib-only)
├── telemetry\                  # Isolated Cloudflare Worker collector (deployed separately)
└── tests\                      # Native unit test suite (run_tests.cpp + the
                                # per-feature *.inc suites it includes)
    └── run_tests.cpp           # 26,4xx+ v0.10.14 NONLIVE checks; environment-conditional (Failures: 0 is the invariant)
```

### Architecture

```mermaid
flowchart TB
    subgraph OS_Layer ["Windows OS & User Interaction"]
        KBD[User Keystroke: Enter / Shift+Enter / Hotkey]
        HOOK[Low-Level Keyboard Hook: WH_KEYBOARD_LL]
        IME[IME Composition Buffer]
        CLIP[Windows System Clipboard]
    end

    subgraph Core_Pipeline ["Emebala Chat C++20 Pipeline Worker"]
        FILTER{"Synthetic Event?\n(randomized per-process marker\nin dwExtraInfo)"}
        DISPATCH{"Alt / Win Pressed\nor Disabled?"}
        TASK[Pipeline Task Queue & Worker Thread]
        IME_FLUSH[Flush IME Composition Buffer]
        SELECT[Select Current Line: Shift + Home]
        COPY[Extract Selection: Ctrl + C]
        BYPASS{"Smart Bypass Check\n(URLs, pure numbers, emojis, same lang)"}
        RESTORE[RAII Clipboard State Restoration]
    end

    subgraph Translation_Engines ["Translation Routes"]
        ROUTER{"Engine Router\n(auto / local / google / openai / user_gguf)"}
        HOST["Shared Emebala.Engine.exe\nNamed Pipe (current-user ACL)"]
        WORKER["Emebala.Engine.ggml-translate.exe\nllama.cpp b12359 / Hy-MT3 (or legacy MT2) or user GGUF\nCUDA / CPU"]
        GTRANS["Google: WinHTTP Client\nConsent-Gated"]
        OPENAI["OpenAI-Compatible: WinHTTP\nUser Endpoint + DPAPI Key"]
    end

    subgraph Presentation_Layer ["Direct2D Presentation, Native Dialogs & Settings"]
        BADGE["Floating Pill Badge\n(Direct2D / DirectWrite / Per-Monitor DPI)"]
        TRAY["System Notification Tray\n(Shell_NotifyIconW Context Menu)"]
        AUDIO["WinMM Audio Feedback\n(Synthesized Status Tones)"]
        HUB["Settings Hub + Native Dialogs\nThemed Win32 Controls"]
    end

    KBD --> HOOK
    HOOK --> FILTER
    FILTER -- Yes --> PASS_THROUGH[Normal OS Pass-through]
    FILTER -- No --> DISPATCH
    DISPATCH -- Yes --> PASS_THROUGH
    DISPATCH -- No --> TASK

    TASK --> IME_FLUSH
    IME_FLUSH --> SELECT
    SELECT --> COPY
    COPY --> CLIP
    CLIP --> BYPASS

    BYPASS -- Bypass Triggered --> RESTORE
    BYPASS -- Needs Translation --> ROUTER

    ROUTER -- Local or User GGUF --> HOST
    HOST --> WORKER
    ROUTER -- Google --> GTRANS
    ROUTER -- OpenAI-Compatible --> OPENAI

    WORKER --> PASTE[Set Text & Paste: Ctrl + V]
    GTRANS --> PASTE
    OPENAI --> PASTE
    PASTE --> RESTORE
    RESTORE --> BADGE
    RESTORE --> AUDIO
    TRAY -. Controls & Updates .-> TASK
    BADGE -. Drag / Click Gestures .-> TASK
    HUB -. Apply Settings .-> ROUTER
    HUB -. Hotkeys, Consent, Theme .-> TASK
```

</details>

## Support & Sponsorship

If **Emebala Chat** enhances your daily workflow, saves you from manual copy-pasting, or helps you communicate across languages, consider supporting ongoing development. The Settings and About windows each provide a heart button for the same support page:

[![Gumroad Sponsor](https://img.shields.io/badge/Gumroad-Sponsor%20Emebala-FF90A0?style=for-the-badge&logo=gumroad&logoColor=white)](https://teamsunplaza.gumroad.com/l/emebala)

Your support directly fuels local AI model performance tuning, new language features, and multi-platform expansion. Thank you!

## Credits & Acknowledgments

- **Team Sunplaza** — Architectural design, native Win32/C++20 development, UI/UX, and maintenance.
- **[llama.cpp](https://github.com/ggerganov/llama.cpp)** by Georgi Gerganov and contributors — High-performance cross-platform LLM inference engine.
- **[Tencent Hunyuan](https://github.com/Tencent/HunyuanTranslation)** — Creator of the **Hy-MT3-1.8B** high-speed multilingual translation model, licensed under Apache-2.0.

## License

This project is licensed under the **MIT License**. See the [LICENSE](LICENSE) file for complete details.

Copyright (c) 2026 **Team Sunplaza**. All rights reserved.
