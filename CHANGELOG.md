# Changelog

All notable changes to Emebala Chat are documented in this file.

The format is based on [Keep a Changelog](https://keepachangelog.com/en/1.1.0/),
and this project adheres to [Semantic Versioning](https://semver.org/spec/v2.0.0.html).

## [Unreleased] - 2027-01-01

Wave-1 report remediation: fixes and documentation alignment for the 2026-12-31 /
2027-01-01 multi-report audit (architecture, stability, security, UI/prompts,
build/test, readiness). The version number and installer are finalized at release.

### Docs-to-code alignment

- **Privacy contract**: the README privacy section now discloses the
  consent-gated Explain screen capture (BitBlt + UIA image-element expansion,
  WIC re-encode with metadata stripped, never on the translation path) and the
  account feature gate, replacing the claims that no screen-capture code and no
  account check existed.
- **Account and features**: the README, `config.example.json` and AGENTS.md now
  describe `account_auth_enabled` (default `true`) as the feature gate for the
  five global hotkeys, the Explain entries, and the floating back-translation
  toggle, how setting it to `false` restores the old behavior, the
  email/password and supporter-trial sign-in, and the in-Chat **Manage account
  page…** portal.
- **Custom instructions**: the README, AGENTS.md and `config.example.json`
  describe the unified applied-first editor (Translation + Explain families,
  five scopes + Explain), local delivery through `custom_prompt_v1`, and the
  `custom_prompt_to_engine_enabled` kill switch.
- **Settings hub**: the README documents the six tabs, the five hotkeys, and the
  new locations of prompts, diagnostics and account; the retired "Translation
  model load settings" dialog reference is removed.
- **Configuration reference**: `config.example.json` gains the 18 keys that
  were serialized but undocumented (including
  `custom_prompt_to_engine_enabled`, the Explain reasoning/temperature keys, the
  image-consent record, the language-pair keys, and the conditional
  scope/preset/profile blocks).
- **Counts and inventory**: the `StringId` `EnumCount` is documented as 493
  (280 designated initializers per non-KO/EN table, 213 inherited), the module
  trees and CMake target lists are brought up to date, and the bundled engine
  revision is documented as `0.10.14.r23`.
- **Telemetry deployment note**: the README records that the Worker enforces
  `x-emebala-token` only while `TELEMETRY_TOKEN` is bound and that the v0.10.14
  client does not send the header, so the token must stay unbound until a
  header-sending client lands.
- **Changelog backfill**: the missing 2026-12-30/31 entries were added to
  this file and to the shipped `CHANGELOG.txt`.

### Hardened

- **Privacy and consent**: the Explain file-image path no longer probes network
  paths before consent and always strips metadata; the secret pre-flight check
  detects split Google/AWS keys; HTTP header injection through API keys, base
  URLs and Bearer tokens is rejected; the plaintext-HTTP consent allowlist is
  narrowed to loopback/link-local; the account portal URL is validated before
  it is opened in the browser.
- **Installer**: reparse-point TOCTOU races on user-writable paths are closed,
  and bare executables are invoked by absolute path.
- **Engine and IPC**: the shared host's named pipes add first-instance,
  remote-client rejection, anonymous security and worker peer checks; the
  worker no longer inherits handles or keeps the worker token in its
  environment; the local control-token scrub covers the resolved target
  language; crash dumps and build hardening (PDB, Brepro, guard:cf, CETCOMPAT)
  cover the engine binaries.
- **Lifecycle and stability**: the file-dialog title use-after-free, missing
  `WM_ENDSESSION` handling, uncaught thread-spawn exceptions, the mouse-wheel
  delta read, the telemetry `WinHttpOpen` flag misuse, the per-chunk
  `PostMessageW` flood, account-manager shutdown hangs, the auth-client request
  race, the `%LOCALAPPDATA%` path-resolution split, the reparse-point path
  chain, fixed `MAX_PATH` truncations, clipboard format filtering, the tray
  subclass teardown and the static brush leak are all fixed.
- **UI**: the prompt editor's Explain family is a two-state Built-in/Custom
  selector (no silent overwrite), Apply saves both prompt families
  symmetrically, the OpenAI profile editor keeps its custom instructions on
  confirm, the hub's tab-hover flicker is fixed at its five causes, and the
  dead account notice control is removed.
- **Build and test**: `run_tests.exe` honors the CTest filter arguments and no
  longer clobbers the user's real `config.json` or writes image artifacts into
  the repo tree; the CI workflow runs the build, tests and installer gates
  without duplicating runs; dead `/DELAYLOAD` options are removed; the manifest
  gains long-path and version fields.

### Repository hygiene

- The seven untracked internal `security-review-*.md` reports at the repository
  root moved under the git-ignored `reports/audit_261231/` folder, so a
  `git add .` can no longer commit them to the public repository.

## [0.10.14] - 2026-12-26

Trust-foundation and interface release: a six-root-cause fix for the F9
green-light desync, a slimmed tray with a six-tab settings hub, drag-bar
Explain (consent-gated OpenAI-compatible routing), the Emebala Family account and
optional anonymous usage-statistics infrastructure, and a round of P0 polish
and copy corrections. The bundled model, the official Hy-MT3 defaults, and the
sampling presets are unchanged.

### Fixed

- **F9 green-light desync (six verified root causes)**: the badge could show
  translation active (green) while <kbd>Enter</kbd> passed through
  untranslated. The fix collapses badge and tray state onto one derived truth
  table, replaces the raw `wParam` status message with a value-free wake-up,
  splits hook intent from running state so a failed `Start()` can be retried
  by the watchdog, re-reads the latest effective-active state in the tray fx
  worker instead of capturing a stale value, and adds an edge-triggered F9
  auto-repeat filter. The six root causes are RC-1 through RC-5 (workers
  forcing Active after pause, the raw `wParam`/GUI fast-path reorder, the
  broken reinstall rollback plus dead self-heal watchdog plus silent OS
  unhook, the stale by-value fx capture, and the F9 repeat/config-string
  race) together with RC-6, the set of paths where the hook is legitimately
  green (documented as non-bugs, not fixed away).

### Added

- **Slim tray and six-tab settings hub**: the tray menu is trimmed, the orphan
  engine-host modal is retired into the hub, and the settings hub becomes six
  tabs. The engine radio rows collapse to a single Auto/Google pair, the badge
  engine switcher and About cleanup land, and the Explain toggle lives on hub
  tab 3 only (no tray row). A language pick commits immediately and an open
  hub refreshes live.
- **Drag Explain**: the floating drag bar gains an [Explain] half.
  `explain_on_drag` (default true) is seeded from `drag_to_translate` on first
  load so a disabled bar never comes back. Explain uses a configured
  OpenAI-compatible profile, is gated by the dedicated
  `explain_cloud_consent` (never inferred from other flags), pins the
  destination host before the first cloud request, keeps results in memory
  only (LRU-20, zeroized on exit) and never writes them to disk or logs.
  Google Translate remains unsupported.
- **Emebala Family account infrastructure**: Google OAuth sign-in with PKCE, a
  strict loopback redirect handler, a DPAPI-protected shared session file, and
  a hardened WinHTTP auth client. The account surface is enabled by default
  through `account_auth_enabled`; Google sign-in remains subject to OAuth
  service verification.
- **Optional anonymous usage statistics**: an opt-in telemetry service with a
  strict single-schema allowlist payload, a one-time neutral consent modal
  (Model C: default "Don't Share", equal-weight buttons, live JSON preview),
  and an isolated Cloudflare Worker. Default OFF, fail-silent while the
  endpoint is dark, and never sent without an affirmative consent.
- **P0 polish**: a reason-specific smart-bypass pulse on the two drag /
  double-Ctrl+C bypass gates, a tooltip engine-provenance chip with
  Shift+click bilingual copy, a first-run "Try it here" sandbox card, and an
  OpenAI HTTP 400 parameter-strip indicator.

### Changed

- **Copy corrections across 89 locales**: the About feature line now says 107
  languages (was 37) in every locale table, the stale "held shortcut /
  clipboard untouched" claim is rewritten to match the real F9 toggle and the
  ~120 ms RAII clipboard behavior, and other trust-foundation copy drift is
  corrected. Zero behavior change.

### Completeness pass (same-day)

- **Supporter trial account**: the sign-in dialog displays shared supporter
  credentials for manual type-in, with no autofill shortcut. The normal
  refresh flow keeps the session active indefinitely, and the account surface
  is enabled by default.
- **Explain consent-flow dead-end fixed**: the missing-consent path now shows
  the one-shot cloud-consent card for configured OpenAI-compatible profiles
  across supported engines, with Google remaining unsupported. Consent is
  bound to the exact destination host displayed on the card, so a profile
  change cannot redirect the confirmed request.
- **Explain popover redesign**: a modern, unclipped layout adds a clear header,
  quoted-source panel, mode controls, provenance and destination labels, and a
  footer that keeps every action inside narrow and resized windows.
- **Interactive first-run tutorial**: a 36-second, language-free animated
  tutorial demonstrates drag-to-translate, Explain, the F9 pause/resume
  toggle, back-translation before Enter, and engine selection. It supports
  skip, replay, click-to-advance, keyboard controls, and reduced motion.
- **System-prompt editor redesign**: a two-column editor separates scope and
  precedence context from the editing surface, adds a dedicated Explain prompt
  scope, and keeps saved-effective state, presets, and host support details
  visible without changing translation prompt precedence.
- **Unified OpenAI settings**: translation and Explain model pickers, saved
  model history, connection details, parameters, language declarations, and
  prompt controls now live in one scrollable window. Explain can use its own
  saved model or follow the translation model.
- **Beginner-friendly first-run privacy notice**: the notice now explains the
  local-model privacy boundary, Google routing, diagnostic-log defaults,
  optional account and statistics choices, and how to keep text off the cloud
  in short, plain language.

### Design and animation audit pass (2026-12-27/28)

- **Stability and correctness**: all nine P0 findings from the consolidated
  design/animation/architecture audit are fixed — the low-level-hook deadlock
  path, a settings-hub out-of-bounds hotkey row, the prompt editor's swallowed
  Enter and white GDI borders, a download dialog whose progress control was a
  non-rendering list box, quadratic DPI font scaling, white RichEdit panes,
  off-screen badge overflow, and a detached About spinner.
- **Shared UI foundations**: one GUI-thread `GraphicsContext` (single
  D2D/DWrite/WIC factories plus a zero-allocation card brush cache), an
  analytical spring/easing motion library on a coalesced 60 FPS scheduler that
  auto-kills on settle (zero sustained timers under reduced motion),
  Segoe UI Variable typography resolution with tabular figures and locale
  cloning, a closed-geometry vector icon library, and a shared subclass-based
  dialog chrome kit (no owner-draw) now uniform across every secondary dialog.
- **Motion and polish**: badge, tooltip, drag icon, About, Explain popover and
  the first-run tutorial gained the audit's choreography (compositor-only
  `PresentAt` frames, spring width morphs, translating arcs, success/error/
  bypass feedback wired to real pipeline events, soft synthesized chimes
  replacing raw beeps), the tray caches DPI-aware icons, and the settings hub
  paints section cards with a sliding tab indicator and semantic status
  banners under an opt-in Mica Alt backdrop.
- **Accessibility and world-readiness**: chrome painters mirror for the ten
  RTL locales, three hardcoded labels moved into the string tables
  (`StringId::EnumCount` 467 → 470), High Contrast re-processing and keyboard
  traversal gaps are closed across the dialogs, and the first-run sandbox
  follows the shared theme tokens.
- Final NONLIVE suite this pass: 24,555 checks, 0 failures (see the final
  gate run below for the shipping numbers).

### Final verification polish (2026-12-28)

A six-auditor independent review of the audit pass itself landed five
surgical P0 fixes and a P1/P2 cluster; all are fixed in this build.

- **P0 visual/crash fixes**: the shared dialog chrome no longer wipes the
  text interior of every subclassed input (offscreen `SRCCOPY` copy-in
  before the border paint), the translation editor lays out from DIP
  coordinates at any DPI (no more double-scaled panes off-screen), the
  OpenAI settings window keeps its height when the scroll metrics update,
  the My-languages manager sizes its outer window with the non-client
  extents (footer row visible again), and the system-prompt editor no
  longer recurses into a stack overflow under High Contrast.
- **Motion and overlay correctness**: the badge's translating orbital arc
  uses the correct transform order and short translations arm their
  animation, the About hovered heart and close button draw in place, the
  tooltip and Explain popover release their 66 Hz timers on every exit
  path, the badge wash-out keeps its zone through the fade and never dims
  mid-translation, and the drag bar repaints direct Translate-to-Explain
  hovers.
- **Hub and prompt editor**: hotkey capture is scoped to its own dialog,
  the prompt layout derives from the footer at 768p/150% DPI, the profile
  editor re-anchors its footer when clamped and re-maps its template on
  DPI change, and the hub editor clamps to its monitor on both axes.
- **Security**: the async GGUF copy completion is replay-proof (ready flag,
  atomic consume, busy latch through the completion), the OpenAI chat path
  validates the consent origin like every other HTTP path, a spoofed
  `WM_DPICHANGED` can no longer crash the app, the config-folder shortcut
  refuses reparse points, and DPAPI unwraps without UI prompts.
- **Hygiene**: the language-manager list row height applies, the GGUF
  manager refreshes live after an async add and lays RTL rows correctly,
  cue banners greet the My-language name edits, High Contrast covers the
  download, account, and telemetry dialogs, the scheduler stops
  re-arming its timer every frame, the picker highlight follows wheel
  scroll, and the Korean installer typo (`폸더`) is corrected.
- Final NONLIVE suite this polish: 24,556 checks, 0 failures; CTest 5/5;
  all four installer gates pass; the telemetry-off build compiles clean;
  the shipping installer is `Emebalachat_Setup_0.10.14.exe` (860,295,517
  bytes, SHA-256 `bf4f7f28a311c19551b7c1a291d9555e346346e851be72cb023d47f5b5c6c0a6`).
  Superseded the same day by the interface-simplification build below.

### Interface simplification (2026-12-29)

A direct pass on the settings and tooltip surfaces from real use:

- **Settings window**: content surfaces are fully opaque now (the layered
  see-through look is gone); clicking a control shows a subtle accent tint
  instead of a strong color block, and the focus ring appears only for
  keyboard focus.
- **System prompt editors** (translation and Explain alike): one window
  each — the second status tab is gone, the editing area takes the space,
  a [Load default] button fills the scope's built-in prompt, the mode
  explanations are one plain sentence, mouse-wheel scrolling is immediate
  (no more judder), and "inherit" is now "apply" in every language.
- **Explain popover**: the mode buttons (plain / summary / context) respond
  in every state, opening the popover starts the explanation right away in
  plain mode (the consent card still gates the first request, and granting
  consent now persists with the exact host it was granted for), the text
  no longer clips at the bottom, and granting consent no longer dead-ends.
- **Translation tooltip**: the glittering shimmer sweep is removed; the
  chunk progress keeps its solid fill; new −/+ buttons resize the reading
  text for low-vision users (the choice persists in config.json and is
  shared with the Explain popover).
- Final NONLIVE suite this pass: 24,547 checks, 0 failures; CTest 5/5; all
  four installer gates pass; the telemetry-off build compiles clean; the
  shipping installer is `Emebalachat_Setup_0.10.14.exe` (860,279,726 bytes,
  SHA-256 `2eac16dde691c257dd288c65bc6b6f5167bd15e081a663eac57212b3dd31a391`).
- **Crash fix**: a GPU device-lost blip during the language picker's repaint
  no longer crashes the app — the freed draw target is dropped from the
  paint in the same breath (a use-after-free that called a null address).

### Settings and OpenAI follow-ups (2026-12-29)

A second pass on the settings surfaces and the Explain leg, plus vision
support for the Explain drag:

- **Settings hub one-surface redesign**: every section card now sits on one
  opaque canvas — the per-label fill layers are gone, section text answers the
  canvas brush, and the theme token values stay unchanged (only the rebase
  bases move), so the hub reads as one continuous sheet in all three themes.
- **System prompt editor fit + white-edit fix**: the editor shell shrinks from
  740 DLU of dead canvas to a 463x410 DLU fit, and the white edit box root
  cause is fixed — the scope lock makes the edit read-only (`EM_SETREADONLY`,
  never disabled), and the dialog answers both `WM_CTLCOLOREDIT` and
  `WM_CTLCOLORSTATIC` for the edit with the explicit dark field brush pair
  instead of falling into the shared holder's disabled-EDIT `COLOR_BTNFACE`
  arm.
- **Per-purpose reasoning effort + temperature**: the translation model and
  the Explain model each carry their own reasoning-effort and opt-in
  temperature pair (an empty Explain effort follows the translate block, and
  the pair defaults OFF so the explain body emits no `temperature` key until
  enabled), so a thinking-model translate preset no longer leaks into
  explanations.
- **Reasoning effort xhigh / max**: the two top rungs join the accepted list
  and the standard fallback ladder (none < minimal < low < medium < high <
  xhigh < max).
- **Tutorial caption-sag and invisible-icon fixes**: the first-run tutorial's
  caption band no longer sags below the frame, and its icon renders at every
  DPI.
- **Vision Explain**: when the configured Explain model advertises vision in
  its model catalog, dropping or selecting a local image file (PNG / JPEG /
  WebP / GIF / BMP, up to 15 MiB) explains the picture through the same
  consent gates, the same in-memory cache and the same popover as text — the
  request rides as a multimodal chat completion with a base64 data URL, and
  every failure mode (unknown type, oversize file, non-vision model, catalog
  probe outage) keeps the existing "nothing to explain" notice.

### Security

- **Redirect policy uses the named constant**: the three pre-existing WinHTTP
  clients (auth, Google, OpenAI) that pinned redirect policy through a raw
  `= 0` literal now use the named `WINHTTP_OPTION_REDIRECT_POLICY_NEVER`
  constant (same value, self-documenting), guarded by compile-time
  `static_assert`s and source pins. The `= 0` literals were already the NEVER
  policy, so this hardens against a misreading rather than fixing a live
  redirect vulnerability.

### Engine and verification

- The shared engine binaries are unchanged at this point in the release, so the
  installer's `ENGINE_REVISION` stayed `.r22`; a later pass (see the 2026-12-31
  entry below) ships the `custom_prompt_v1` engine capability and moves the
  bundled engine revision to `0.10.14.r23`.
- Final NONLIVE suite: 23,178 checks, 0 failures, exit 0 (fix-program tree,
  2026-12-27). CTest: 5/5. Counts are environment-conditional; failures must
  always be 0.

### Prompt editor Option B, vision trust and screen-capture Explain (2026-12-30)

- **Applied-first prompt editor (Option B)**: the prompt editor opens on the
  resolved currently-sent text as a read-only preview with a provenance line and
  an **Edit as Custom** unlock; the resolution ladder and send-source panel are
  gone, empty modes say "No system prompt is sent", and the General tab drops its
  painted row bands for a 34-DIP row rhythm.
- **Opaque dialog chrome**: every themed dialog declares zero frame margins and
  `DWMSBT_NONE` so the hub, prompt editor and OpenAI settings window no longer
  band on real screens; the settings hub's Mica Alt backdrop is removed.
- **Built-in prompt reference**: the editor shows the scope's built-in default
  as clearly read-only reference (Common: translation default; Local: the
  official Hy-MT3 user-message instruction; User GGUF: chat-template note) that
  can never leak into a saved draft; the Local reference substitutes
  `{source}`/`{target}` and explains that the engine has no system-role slot.
- **Vision trust gate**: the vision probe is three-valued (Vision / NotVision /
  Unknown). A catalog that cannot confirm vision no longer hard-refuses image
  Explain: Unknown asks a one-time per-`(origin, model)` trust card persisted in
  `openai.vision_trusted_models`; declining is zero egress, and the image
  consent card still gates every first send. A literal `"vision": false` stays a
  definitive no, and an absent key now classifies Unknown instead of NotVision.
- **Clipboard image Explain**: a webpage image drag arrives as a clipboard bitmap
  (CF_PNG/DIBV5/DIB/BITMAP); the capture leg normalizes it to PNG in memory
  (15 MiB / 16 MP / 4096-px caps, WIC re-encode with metadata stripped, RAII
  scrub) and feeds the existing vision attach channel behind an image consent
  card fired before the planner.
- **Screen-region Explain**: when an Explain drag's clipboard produced nothing,
  the drag rectangle itself is captured with BitBlt (8 px minimum extent, 16 MP
  cap) and sent through the same consent and vision gates; the app hides its
  tooltip and drag bar and waits (bounded) for them before the capture.
- **UIA image-element expansion**: a small drag (≤ 48 px) over an embedded image
  expands to the whole image element through UI Automation (Image control type
  only; drag icon hidden before the single BitBlt), and the consent card
  discloses the actual capture dimensions.
- **Account feature gate and account portal**: `AccountManager::FeaturesGateOpen()`
  now gates the five global hotkeys, the Explain entries and the floating
  back-translation toggle while signed out under the default
  `account_auth_enabled: true`; the hub's Account & Privacy tab gains a
  **Manage account page…** button (`POST /api/auth/portal-link`) and a
  supporter-account hint, replacing the Emebala Reader notice.
- **Prompt reference placeholder fix**: the Local reference substitutes its
  placeholders and carries the explanatory note (`EnumCount` 490 → 492).
- Full NONLIVE suite passed with 0 failures this pass (counts are
  environment-conditional; failures must always be 0).

### Custom instructions reach the local engine; Image Translate; once-consent; UIA capture (2026-12-31)

- **Custom instructions (`custom_prompt_v1`)**: the feature is renamed
  **Custom instructions / 맞춤 지시문** across the UI (wire-level wording stays).
  The local and User-GGUF custom instructions now reach the shared engine host
  as the optional `custom_prompt` member (capability `custom_prompt_v1`, 16 KiB
  cap) and are prepended to the official user turn by the worker on the Jinja
  chat-template render, the built-in ChatML wrap, and the raw completion form;
  hosts older than the capability ignore it. `custom_prompt_to_engine_enabled`
  (default `true`) is the kill switch, read live from `config.json` with
  last-known-good semantics on a torn file. The host capability floor rises to
  `0.10.14.r23`.
- **Image Translate mode**: the Explain popover gains a fourth mode, **Image
  translate / 이미지 번역** (image runs on the OpenAI-compatible route only),
  reusing the capture, consent and vision-trust infrastructure and asking for
  the translated text only.
- **Once-per-provider image consent**: the image-send consent card is shown once
  per provider origin (`openai.explain_image_consent_once` +
  `explain_image_consent_origin`); the grant is origin-bound and never follows a
  host change, and the card discloses the real capture dimensions and that later
  images to the same provider are sent without asking again.
- **UIA capture hardening**: the small-drag element probe accepts a Group only
  when a bounded subtree scan proves it carries no text (fail-closed on budget
  exhaustion), the drag icon is hidden before the single BitBlt, and the
  Explain popover no longer overdraws the confirm button; body line spacing
  fixes first-line clipping.
- **Engine revision**: the shared engine now carries `custom_prompt_v1` plus the
  Phase-2 pipe/close fixes, so `ENGINE_REVISION` moves from `.r22` to `.r23`
  (`ENGINE_BUNDLED_VERSION` = `0.10.14.r23`).

### 261231 full-tree audit remediation (Phase 1-3) (2026-12-31)

- **Phase 1 hardening**: the pipeline worker catches exceptions at the task
  boundary so a pathological clipboard can no longer terminate the app; the
  clipboard read is capped and the format-backup wait is bounded so a hung
  delay-render owner cannot block forever; a failed Ctrl+V is propagated so the
  paste ledger never records a paste that did not land; the Explain capture
  dismisses a pinned/visible popover and re-arms the hidden gate right before the
  BitBlt (skip rather than leak our own card pixels); a failed Explain-selection
  hotkey registration restores the previous binding and reports it.
- **Phase 2 remediation**: the Google capability bit is enforced at the cloud
  seam (BO/NN/WAR/KK-ARAB/MN-MONG fail honestly); the user-language probe no
  longer persists transient failures as a permanent Unsupported verdict; 429/403
  no longer trigger an immediate identical re-send; the OpenAI plaintext-HTTP
  consent origin is read through an mtime/size cache and the consent is
  restricted to loopback/link-local with a refusal reason; the updater gains an
  empty-by-default release-tag-to-digest pinned map (a future table can only
  narrow, never widen) and a saturating Content-Length parse; 400-parameter
  retries get a bounded cancel-aware backoff; unknown config keys are captured
  and re-emitted verbatim; start-with-Windows writes the full exe path and
  reports failures at the hub; the diagnostic log is opened `_O_EXCL` with retry;
  the config read path is reparse-safe; the telemetry Worker enforces
  `x-emebala-token` only when `TELEMETRY_TOKEN` is bound and adds a per-client
  daily write cap; the crash-dump handler fails soft (System32-only dbghelp,
  10-file rotation).
- **Phase 3 tests and tooling**: new suites cover engine pipe cancel windows,
  routing gates/probes/consent cache, transport consent and a real WinHTTP
  loopback harness, config carriers and Node-executed telemetry checks, and UI
  chrome/overlay golden-frame pixel gates at 96/144 DPI; all test-TU warnings
  were cleared with zero assertion drift. The transport seam is test-only
  (production default byte-identical) and pins request-line/headers, non-200
  body capture, 302 never-followed and 429 bodies against a loopback server.
- **CI and release tooling**: `.github/workflows/build-test.yml` configures,
  builds, runs `run_tests.exe` and `ctest`, and runs the four installer gates on
  a Windows CPU runner (two-repo checkout through `EMEBALA_ENGINE_DIR`);
  `tools/check_listener_bundle.py` gates the Listener engine-bundle staging
  (release machine only, since the staging folder is git-ignored); the Inno
  script gains a commented SignTool template behind `SIGNED_BUILD 0` pending a
  certificate and the release checklist gains the PENDING-CERT signing step.

## [0.10.13] - 2026-12-10

Language and input correctness fixes across the tray, the searchable
language picker, the settings hub, and the paste pipeline, plus engine
trailing-context, long-repetition, and test-runner fixes. Default request
bytes, official Hy-MT3 defaults, and the sampling presets are unchanged.

### Fixed

- **Globally unique typed tray commands**: language-menu rows now get typed,
  per-menu-build command ids instead of numeric band arithmetic that could
  collide with fixed commands (search, ghost, drag-swap). Dispatch is one
  typed lookup; unknown ids do nothing and log a shape-only diagnostic.
- **Language-picker keystrokes no longer leak into translation**: while the
  searchable picker owns the foreground, <kbd>Enter</kbd>, IME composition,
  and hotkeys are handled by the picker alone, and each picker session
  resets pending translation state, so opening the picker mid-capture never
  translates the picker's own text or fires a hotkey twice.
- **Explicit Source/Target rows in the settings hub**: each of the typing
  and drag pairs shows its own Source and Target rows with separate Change
  actions. A pick commits immediately (no Apply step; Cancel never rolls a
  pick back), and an open hub refreshes its language rows after each commit
  and after a UI-language change without overwriting other drafts or moving
  focus.
- **Custom user languages in the picker**: registered "My languages" rows
  join the searchable picker's translation-target list the same way they
  join the tray and tooltip menus, with their stored native/English names
  and no fabricated code prefix. They never appear in the UI-language
  picker.
- **Target-revision paste ledger**: the paste ledger records the typing
  target revision with each successful paste, so pressing <kbd>Enter</kbd>
  on unchanged text after changing the target re-translates to the new
  target instead of re-sending the previous translation. Source-only edits,
  same-value re-picks, and theme/UI writes keep the established
  send-of-output behavior.
- **Tray display snapshot and GUI ownership**: tray icon, tooltip text, and
  tray state are applied on the GUI thread from a value snapshot; worker
  threads no longer call the shell notification API directly, removing a
  data race and a teardown race.
- **Trailing orphan context closers**: a keyboard translation whose model
  output ends in a terminal orphan `</context>` or `</context_translation>`
  closer no longer leaks that closer into the replaced text. The engine
  strips only trailing orphan closers under the existing request-context
  gate; the leading-context parser, request bytes, wire protocol, and
  generation stop policy are unchanged.
- **T5 hermetic and bounded test remediation**: the engine-host routing
  suite no longer freezes the stock runner (its arm phase pins no-spawn,
  runs under an explicit wall-clock bound, and detects any spawned child),
  policy-sync interlock gates are time-bounded, and an opt-in
  `EMEBALA_TEST_WATCHDOG_SEC` watchdog can reap a stalled run. With the
  variable unset the runner behaves exactly as before.
- **Long repetitive sources and chunked translations**: repetitive source
  text is no longer rejected just because the translated result mirrors its
  repetition. The formatting-line allowance is bounded by the source plus
  the exact source-chunk count, so chunk allowances compose without allowing
  unbounded output amplification. Source analysis is cached per request and
  repetition scans have explicit bounds. Line repetitions that fill a
  bounded scan window use a 1.5x line-count ratio ceiling only when BOTH
  sides are window-bound; token repetitions use a 1.5x token-count ratio
  ceiling when either side is window-bound and only inside a qualifying
  token suffix. Both are bounded acceptance guards, not a translation-
  quality claim. A real in-process 24,012-unit input
  returned 57,047 units in 281 lines in 100.1 seconds, exit 0. This verifies
  that the input completes, not a translation-quality improvement.

### Engine and verification

- Shared engine stamp is `0.10.13.r22` (`.r21` to `.r22`) because the
  trailing-context and long-repetition output gates changed; llama.cpp `b12359`, the chat
  template, the 8192 context length, sampling presets, and `hymt2-official`
  are unchanged.
- Current full NONLIVE suite: **21,075 checks, 0 failures, exit 0**
  (r16, session 261209_0001, 2026-12-10). CTest: **5/5**. Independent
  acceptance probes: **134/134**. CT14 trailing-orphan-context: **79 checks,
  0 failures** in NONLIVE mode. The earlier installed-live CT14 run measured
  **85 checks, 0 failures**, with 6 live-only checks, but covered the older
  installed worker. Counts are environment-conditional; failures must always
  be 0.
- The r17 final installed app, host, and worker hashes match the r16 build.
  Independent checks against the running installed host and worker passed
  **7/7, exit 0**, using the installed legacy Hy-MT2 model. The exact
  24,012-unit REQ-R01 input completed with **4,131 output units, 21 non-empty
  lines, and 10,293 ms**, followed by a successful normal translation.
  Context-injected and no-context outputs contained no orphan closers.
  The post-install stock run with `EMEBALA_261209_LIVE=1` also measured
  **21,075 checks, 0 failures, exit 0**, but its Hy-MT3-assertion blocks were
  skipped because no MT3 GGUF is installed; those skipped blocks are not
  counted as live PASS. The r17 installed MT2 host/worker checks supply the
  equivalent real-runtime completion evidence.
- The four installer gates passed again in r17, including the Inno
  display-text gate on a private desktop, and the final installer compiled
  successfully. Interactive desktop E2E and final visual/manual QA remain
  unverified. No translation-quality improvement is claimed; no official or
  adapted prompt candidate was activated.

## [0.10.12] - 2026-12-05

Same-version 0.10.12 replacements are documented below. The current public
documentation describes the remediated implementation: exactly two prompt
editor tabs, a typed four-state built-in model identity, a preset selector
with three shared actions, and saved-versus-draft prompt state. Existing
models, official Hy-MT3 defaults, sampling values, and default request bytes
remain unchanged.

### Added

- **Hy-MT3 with 102 local targets**: fresh installs use Tencent Hy-MT3-1.8B
  Q8_0 (~1.9 GB), downloaded from a revision-pinned URL and verified against
  publisher SHA-256 `03e246991a57d31fe01ac203331e032eabd327ffd0098e570411b811f6119af8`.
  A retained legacy Hy-MT2 model keeps its original 38-target set.
  The registry grows to 107 targets plus Auto Detect. Eighteen rows are
  appended: Norwegian Nynorsk, Scottish Gaelic, Luxembourgish, Maltese,
  Yiddish, Turkmen, Tatar, Bashkir, Javanese, Sundanese, Cebuano, Waray,
  Somali, Malagasy, Kurdish, Central Kurdish, Kazakh Arabic, and Mongolian
  Traditional. Kazakh and Mongolian retain separate Cyrillic and
  Arabic/Traditional script rows. Yiddish, Central Kurdish, and Kazakh
  Arabic are right-to-left.
- **Consent-gated model migration**: when legacy Hy-MT2 is present and valid
  Hy-MT3 is absent, accept downloads, verifies, and switches the bundled
  model slot. Decline or any failure keeps Hy-MT2 usable. Silent installs
  keep the existing model unless `/MT3REPLACE=1` is passed. The legacy file
  is never silently deleted, and the app offers the same migration later.
- **Optional system prompts**: Settings > Advanced and the named OpenAI
  profile editor each use exactly two tabs, opening on **Edit**. Tab 0 has
  text, one preset selector, and shared **Load**, **Save**, and **Clear**
  buttons, plus a mode selector in both editors and a scope selector in the hub. Tab 1, **Active status & defaults**, has three
  scrollable read-only panels for the saved effective preview, built-in
  defaults/official reference/rules, and full preset inspection. The saved
  preview names the winning scope/profile and mode; an edited draft stays
  separate with an unsaved marker until Apply, and switching tabs does not
  save it. OpenAI shows its built-in system instruction separately from the
  user message and labels its schematic as non-wire text. Local and User GGUF
  explicitly have no additional system prompt. The hub's Local/Common panel
  shows the official Hy-MT3 user-message instruction verbatim as a separate
  reference, not a default system prompt; User GGUF follows its own template.
- **Exact scope chains and modes**: Inherit, Custom, Empty (send none), and
  Built-in are supported. Resolution is active profile > OpenAI global >
  common > built-in, or local/user-GGUF scope > common > no system message.
  A lone text key preserves legacy Custom behavior. Invalid, empty, unknown,
  whitespace-suffixed, or mistyped overrides stop inheritance and refuse
  saves until explicitly repaired, preserving source bytes. Custom text
  renders `{source}` and `{target}`, accepts 4000 UTF-16 code units in the
  editor, and is capped at 16,384 UTF-8 bytes on code-point boundaries.
  Longer saved text is shown in full but cannot be applied; no silent
  truncation occurs. Absent keys preserve existing request bytes.
- **Shared presets 1/2/3**: one three-slot bank is shared by every scope and
  named profile, with empty defaults and no request-layer precedence. A
  single selector replaces the former nine numbered buttons, with shared
  Load, Save-current, and Clear actions for the selected slot. Load copies
  that slot into a Custom draft requiring Apply. Save-current persists the
  bank slot immediately, asks before overwrite, and never changes the
  active scope or saved winner. Clear persists immediately, including repair
  of a damaged slot. Failed writes restore the previous slot. The inspector
  shows each name and full text with the selected slot highlighted; provenance
  reports Loaded from, Modified from, or No preset used. Names cap at 96 UTF-8
  bytes, text at 16,384. Malformed, extra, non-string, or over-cap entries
  block saves while preserving source bytes.
- **Typed model identity**: tray, settings engine selector, and prompt model
  line share four explicit built-in states: official stem known, family only,
  absent, and status unknown. Official models display `Hy-MT3 1.8B` or
  `Hy-MT2 1.8B`; the prompt line adds the official stem, for example
  `Hy-MT3 1.8B (Hy-MT3-1.8B-Q8_0)`. Family-only, absent, and unknown states
  keep separate localized labels and never infer a model from a filename
  prefix. User GGUF uses its own identity, never a built-in fallback.
  Successful model download or migration refreshes the engine, tray, and open
  hub; hub re-show and tray-menu opening re-read the current identity.
- **Heart support links**: Settings and About each provide a heart button
  labeled "Support on Gumroad" ("Gumroad에서 응원" in Korean), opening
  `https://teamsunplaza.gumroad.com/l/emebala` in the browser. Product UI uses
  no donation wording. Keyboard access and the native themed appearance are
  retained.
- Scope and preset text remain plaintext and are sent to the selected
  engine/provider with every request once applied; secrets are prohibited.
  Google always reports non-applicability and never receives a system
  prompt. A custom local/User-GGUF winner warns when a host may not support
  the additive `system_prompt_v1` capability, without claiming decode-level
  application.
- **Apache-2.0 model attribution**: the Hy-MT3 license ships beside the model
  as `LICENSE_Hy-MT3.txt` and in `{app}\licenses`. The Chat app remains MIT.

### Fixed

- Context translation no longer leaks `<context>` or
  `<context_translation>` blocks into translated output.
- Settings-hub swatches, the hotkey-capture ring, and Advanced danger-zone
  frame remain visible after painting. The danger-zone separator and
  clipped Search-button text are repaired.
- The decode time floor for long user-registered GGUF jobs rises from 20 s
  to 30 s.
- The installer records the bundled model size and hash in the shared model
  registry, ending recurring ENGINEHOST/Registry/101 warnings.
- Invalid prompt scopes no longer index past the four-mode editor table,
  disappear into Inherit, or overwrite the malformed source document. Both
  the hub and profile editor preserve Invalid and name the save refusal.
- Installer external handle/pointer parameters use Integer rather than
  Int64, with a static gate and C++ scanner self-tests.

### Engine and verification

- Shared engine stamp is `0.10.12.r21` (`.r20` to `.r21`), with llama.cpp
  `b12359` unchanged. Hy-MT3 shares Hy-MT2's chat template. Sampling
  presets and the 8192 context length are unchanged. `hymt2-official`
  remains a valid compatibility prompt alias, advanced variants are not
  activated, and the served-model display reflects the resolved model.
- Current remediated implementation full-suite gate: **20,206 checks,
  0 failures** (session 261207_0001, measured 2026-12-07). The count is
  environment-conditional by a few, for example console-attachment checks;
  failures must always be 0.
- No official or adapted Hy-MT3 prompt candidate was activated. No offline
  prompt A/B evaluation was run, so no translation-quality improvement is
  claimed. Official defaults and the sampling presets are unchanged.
- Installer gates cover encoding, display text, uninstall contract, and
  `tools/check_installer_mt3_state.py` external declaration/state checks.

### Same-version replacements

- **2026-12-06**: the system-prompt editor gained first-open built-in and
  saved-effective panels, explicit winner/draft state, a shared three-slot
  Load/Apply/Save/Clear preset bank, profile-editor parity, live model
  identity, and the unsupported-host caveat. Settings and About gained
  heart support links. The version remains 0.10.12.
- **2026-12-07, documentation prepared before commit/release**: current
  public documentation now describes the remediated two-tab editors,
  four-state model identity, preset selector with three shared actions,
  and saved-versus-draft state, and records the 20,206-check measurement.
  This note records a same-version documentation replacement only; it does
  not claim that a new installer or deployment has already shipped. The
  version remains 0.10.12 and the existing `v0.10.12` tag is not moved here.

### Known limitations

- The local engine offers 102 targets with Hy-MT3, or the original 38-target
  set when legacy Hy-MT2 is retained. These are capability counts, not a
  guarantee of uniform quality for every language pair.
- Publisher materials disagree on the recommended Hy-MT `top_p`; existing
  sampling presets remain unchanged.
- An accepted migration leaves the inactive legacy Hy-MT2 file on disk.
- System-prompt text is stored in plaintext and transmitted per request.

## [0.10.11] - 2026-11-28

Sampling that takes effect, a darker native surface, settings that tell you
the truth. The settings hub's sampling controls now reach the local and
user-`.gguf` engines, native windows adopt the active dark theme, and a
refused settings apply names the failure instead of looking successful.
The installer was replaced in place on 2026-11-29, 2026-11-30, and
2026-12-01 without changing this version or its download link.

### Added

- **Live local/GGUF sampling**: Accurate / Natural / Balanced / Custom presets
  and the four raw fields are merged into Emebala Chat's section of
  `%LOCALAPPDATA%\Emebala\Common\engine_client_policy.json` at startup and on
  every settings-hub apply. The engine reads the policy per job, so changes
  take effect without a restart. Google and OpenAI-compatible requests never
  carry these values. Sibling clients' sections and unknown keys are preserved.
- **Per-model sampling profiles**: a user-registered `.gguf` model's registry
  profile overrides the chat policy, which overrides compiled-in defaults.
  Models added through the app are seeded with the Balanced profile; existing
  profiles and the bundled Hy-MT2 model are not rewritten.
- **Opt-in OpenAI temperature**: `send_temperature` defaults to `false`, keeping
  default request bytes unchanged. Custom sends a value clamped to `[0, 2]`
  and travels with each named profile. Known reasoning models omit the key,
  and an HTTP 400 caused by it is retried once without it. `top_p`, `top_k`,
  and repetition penalty are never sent to OpenAI-compatible endpoints.
- **Native dark chrome**: a manifest declares Per-Monitor V2 and ComCtl32 v6.
  Windows 11 captions, borders, menus, and dialog surfaces follow the active
  theme, with OS-build gates and fail-soft behavior. Windows 10 keeps its
  light caption. Native controls, IME, and UI Automation behavior are retained.
- **Card polish and accessible contrast**: badge, tooltip, and About shadows
  are no longer clipped; the badge halo is centered and card surfaces have a
  gradient with a top highlight. Dim text clears WCAG AA on all three themes,
  measured across the theme and surface matrix by the test suite.
- **Settings hub dialog behavior**: Tab cycles fields, Enter applies, Esc
  cancels, and the hotkey capture box swallows typed and IME input while armed.

### Fixed

- Engine changes made in the settings hub route new translations immediately.
- Clearing all declared OpenAI languages, deleting a user language, and
  resetting to defaults ask for confirmation first.
- A refused apply reveals the relevant tab and focuses its error row. Nothing
  is applied and Cancel still discards the pending edits.
- Withdrawing diagnostic-log or content-log consent takes effect in the
  running session. If the settings save fails, the runtime keeps the pair
  shown by the checkboxes, while the in-memory config reverts to the saved
  file. A reopened hub shows the live logger gates, not contradictory file
  values, and the status row names the save failure.
- Failed hotkey changes restore the previous keys and explain that the new
  keys apply after a restart.
- With `%LOCALAPPDATA%` missing or malformed, the sampling-policy sync fails
  closed instead of creating stray folders under the current directory.
- A shared policy file sitting at its 1 MiB size limit no longer locks the
  sampling setting out: the merged rewrite is measured against the same limit
  before the file is replaced, so an oversized rewrite is refused with the
  existing file untouched.
- The config writer refuses reparse-point temp paths, cleans up failed temp
  files, and treats a zero-byte-progress write as failure.
- The user-GGUF row offers the model manager when no model is registered
  instead of showing a false model name.

### Same-version replacements

- **2026-11-29**: the GGUF manager's old per-model **Load mode** button became
  **Set model**, which activates the selected model through the same path as
  double-click. Per-model residency is now display-only. The global
  `engine_host.warmup` policy remains editable in the settings hub's
  **Translation engines** tab. Disabled and read-only native controls received
  readable color pairs.
- **2026-11-30**: all four settings-hub tabs paint their native Win32 controls
  in the active theme without a Direct2D rewrite. An automated sweep over
  89 locales, three themes, and 96/144 DPI found zero clipped or overlapping
  headers. Read-only sampling values use the readable dim-text token.
- **2026-12-01**: page backgrounds are clipped against sibling controls so the
  first paint no longer erases the settings content. At temperature 0,
  `top_p` and `top_k` are read-only rather than disabled and unlock immediately
  when temperature changes.

### Engine and verification

- The shared engine rebuilt from the same verified source revision with stamp
  `0.10.11.r20` and llama.cpp `b12359`. Protocol, worker source behavior, and
  bundled model are unchanged. `ENGINE_REVISION` remains `.r20`.
- Final released-tree gate: **17,897 checks, 0 failures**. The total is
  environment-conditional and can differ by a few between machines (for
  example, console-attachment checks); failures must always be 0.

### Known limitations

- The shared policy lock serializes adopting writers. A concurrent foreign
  write is detected by the post-write verification rather than prevented;
  the apply fails visibly with the file left intact. Lock timeouts also fail
  closed.
- Dark captions and corner rounding are Windows 11 features. Windows 10 keeps
  its light caption by design.
- A model sampling profile is honored only when all four values are in range.

## [0.10.10] - 2026-11-22

Any translation model, its own prompt format. OpenAI-compatible endpoint
profiles, universal cancel, progressive long-form translation, a translation
editor, and a consolidated settings hub arrived in this release. The shared
engine moved to llama.cpp `v1.0.0` (build `b12359`) and can render a user
model's own embedded Jinja chat template. Same-version rebuilds through
2026-11-24 are included below.

### Added

- **OpenAI endpoint profiles**: named endpoint + model combinations each keep
  their own DPAPI-protected API key, HTTP consent, reasoning effort, and
  temperature controls. Existing settings migrate to the first profile;
  saving the same endpoint and model pair updates it in place. The
  supported-language declaration is a separate top-level
  `openai_declared_languages` view filter, not per-profile state.
- **Universal cancel**: Esc, badge click, and app exit cancel typing, drag,
  selection, re-translation, and back-translation jobs. Stalled network
  requests abort by closing their socket. Local-engine cancellation reaches
  the frozen pipe protocol's in-flight request and its retry.
- **Progressive long-form translation**: completed chunks append to the card
  as they arrive, OpenAI endpoints support SSE streaming, and a network retry
  resumes from the failed chunk while keeping partial results.
- **Reading and editing surface**: long-text cards widen through
  360/480/620 DIP, can be pinned, and the back-translation card scrolls its
  panels independently with RTL rendering. The card's edit action opens a
  resizable original/translation/back-translation editor with re-translate
  and apply-back actions. Its 10-entry history is memory-only and is never
  written to disk.
- **Selection translation**: `Ctrl+Alt+T` translates the current selection and
  replaces it in place, bypassing line-block heuristics. It does not fire
  while translation is paused.
- **Settings hub**: General / Translation engines / Languages / Advanced tabs consolidate
  runtime toggles, engine selection and management, language pairs, user
  languages, hotkeys, diagnostic logging, and sampling. The optional
  previous-sentence context pilot applies only to the built-in local engine
  when the host advertises `context_v1`; it defaults off and excludes
  user-`.gguf` and cloud requests.
- **Interface completion**: TTS voice lookup uses Windows locale names across
  all 89 targets. The badge has separate pause, language, and engine/tag
  zones. The tray menu has a recent-language submenu and a My Languages
  manager with Add and Delete actions.

### Fixed

- Enter in Windows Terminal, cmd, PowerShell, and other terminals passes
  through without injecting Ctrl+C. Drag gestures over terminals no longer
  show misleading empty-selection notices.
- Badge and tray double-clicks no longer trigger their single-click action
  first. Tooltip language-picker selection and Esc no longer dismiss the card.
- OpenAI settings update reasoning choices and model lists immediately,
  preserve HTTP consent per origin, reject bracketed IPv6 parse regressions,
  and ignore superseded model fetches.
- Exiting during a probe or translation cancels it, saves config, removes the
  tray icon, and cannot leak strict-local text to Google.
- OpenAI typing failures show the real HTTP error. Model downloads can be
  cancelled, including while stalled, and releases without a SHA-256 notes
  line are refused before download.
- Very large documents: the 262,144-character guard no longer risks wiping a
  whole document on a trailing blank line, and local chunks stay below the
  1 MiB engine pipe-frame limit with terminology carried between chunks.
- GGUF manager fixes cover in-use deletion, duplicate cleanup refresh,
  progress display, case-only filename duplicates, URL spaces, and reopening
  the manager only once per session for an incompatible loaded model.
- API keys are removed from synthesized profiles when settings are deleted,
  profile writes use locked setters, profile fields are size-capped, and
  cleartext request/dialog buffers are zeroed after use.
- The second-instance notice no longer steals focus.

### Same-version rebuilds

- **2026-11-22 rebuild 2**: reliability, long-form, and interface completion
  described above; 14,971 checks, 0 failures.
- **2026-11-23 rebuild 3**: incompatible user-GGUF loads open the manager once
  per session, fresh installs seed the drag target from the real OS language,
  and the per-model policy button says Load mode.
- **2026-11-23 rebuild 4**: optional previous-sentence context pilot in the
  settings hub, default off and gated by `context_v1`.
- **2026-11-24 rebuild 5**: the installer asks before replacing a different
  shared engine and never silently downgrades a newer installed engine.
  `ENGINE_REVISION` moves `.r17` to `.r18`.
- **2026-11-24 rebuild 6**: llama.cpp moves from `b6099` to `v1.0.0` / `b12359`.
  Unsupported GGUF files now report possible engine/model incompatibility
  instead of falsely reporting a missing file. `ENGINE_REVISION` moves `.r18`
  to `.r19`.
- **2026-11-24 rebuild 7**: user models with unknown embedded formats render
  through their own Jinja chat template. Templates above 64 KiB are declined,
  stalled renders hit a watchdog, and render failure falls back to the prior
  behavior. `ENGINE_REVISION` moves `.r19` to `.r20`; 15,515 checks, 0 failures.

### Known limitations

- Downgrading to a pre-profile build keeps the active profile but drops the
  stored profile library on the next save. Back up profiles before downgrading.
- Long profile names are truncated only in the closed picker.
- Saved profile display names do not re-translate when the UI language changes.
- New UI strings (pin/edit/hub labels, cheat-sheet gestures) ship with English
  text in the locales other than Korean for now; translations land in a
  follow-up pass. The pass had not landed by v0.10.11: 63 of the 278 string
  fields (`settings_hub_title`, the four tab captions, the sampling rows, the
  editor actions, and the cheat-sheet lines) still hold the English draft in
  all 87 locales other than Korean and English.

## [0.10.9] - 2026-11-21

Reliability release for every engine. Short OpenAI-compatible requests stop
failing on provider-specific request defaults, the local engine stops
rejecting correct translations, and long text is translated in full.

### Added

- **Reasoning effort**: the OpenAI settings window gains a Reasoning effort
  dropdown. The app reads the server's advertised values from the same
  `/v1/models` response it already fetches, falls back to the standard list
  (server default / none / minimal / low / medium / high) when the server
  advertises none, omits the key entirely when left at the server default
  (a non-reasoning model answers HTTP 400 to that key), and retries once
  without the key if a server rejects it.
- Back-translation shows original and translated-back text in separate,
  independently scrolling panels without stealing focus or clipping.
- Multi-chunk progress is visible in the badge, and cancel stops at the next
  cloud chunk boundary or when the current local request returns. Original
  text remains in place and no Enter is sent.

### Fixed

- The OpenAI-compatible non-streaming receive timeout is 60 seconds rather
  than 5. Requests no longer hard-code temperature or an 8,192-token limit.
- Array-form content, null content with a finish reason, and embedded
  thinking blocks parse correctly and expose the real failure cause.
- Local length-ratio and foreign-script gates apply only above their documented
  length thresholds, preserving valid proper nouns and natural expansion.
  Internal output line breaks are normalized instead of truncating the answer.
- No-space CJK/Thai sentences are no longer rejected as single words.
- Text above 1,500 characters is split at blank lines, line breaks, sentence
  endings, or clauses, translated in order, and reassembled with separators
  preserved. The local 15-chunk pre-refusal and fixed 30-second IPC timeout
  are removed; the deadline scales with the request.
- Enter capture accepts up to 262,144 characters and 16,384 line breaks (was
  16,384 / 256, which dropped longer multi-line input with a false "no
  selection").
- Every translation request has a total time budget and response-size cap.

## [0.10.8] - 2026-11-19

Language-menu redesign. Each engine now offers its own language list instead of
one shared 38-entry table: the built-in local model offers its official 38
targets, Google offers 88, and OpenAI-compatible or your own `.gguf` model
offers all 89 registered targets. Every language menu starts with a search row
that opens a searchable picker, the picker names the engine whose list it shows
together with the list size, and a language you pinned stays pinned when you
switch to an engine that does not offer it. With the `auto` engine, a pair
outside the local model's official set is routed to the cloud engine instead of
being served locally in degraded quality.

### Added

- **Per-engine language lists**: the registry holds 90 rows (Auto Detect + 89
  targets) and each row declares which engines can translate it. The built-in
  local model exposes exactly the 38 targets in Tencent's Hy-MT2 official set;
  Google exposes 88 (Tibetan is absent from Google's published table); the
  free-form OpenAI-compatible and user-`.gguf` engines expose all 89. Menus
  list the active engine's view instead of the whole registry.
- **Searchable language picker**: a **Search…** row tops all six language
  menus (typing and drag source/target in the tray and badge menu, plus both
  tooltip dropdowns) and opens a picker with live filtering, arrow-key and
  Enter selection, Esc to dismiss, and Tab to flip source and target. Matching
  covers the code, the native name, the English name, the language's name in
  each of the 89 interface languages, and script aliases (`한글`, `漢字`,
  `kana`, `Cyrillic`, …), folded for case and diacritics, so `KO`, `korean`,
  `Koreanisch`, `한국어` and `한글` all rank Korean first and `tieng viet`
  finds Vietnamese.
- **52 new translation targets** (37 → 89) and 12 new script classes, so
  scripts the app previously could not label or script-gate (Tamil, Telugu,
  Gujarati, Tibetan, Armenian, Georgian, Sinhala, Malayalam, Kannada,
  Gurmukhi, Odia, Ethiopic) now translate end to end.
- **All 89 targets as interface languages** (was 37): the tray's **UI
  언어** menu now offers every translation target as a UI language, each
  fully translated (menus, badge, tooltips, cheat sheet, About, the
  searchable pickers, the download and settings dialogs). Because a flat
  89-row menu is unusable, the menu is **Auto** plus a single **검색…**
  row that opens the same searchable picker: live filtering over the code,
  the endonym, the English name, the language's name in any of the 89
  interface languages, and script aliases, with the current language
  preselected and arrow/Enter/Esc keyboard flow. A locale ships only when
  its string table is complete, so the picker can never offer a
  half-translated interface.

### Changed

- **Engine chip**: the picker header names the engine whose list is on screen
  and how many languages it holds (for example `Google · 88 languages`), so
  the size of the list is never a guess.
- **Ghost row**: a pinned language the active engine does not offer stays
  visible at the top of the menu, greyed and checked, and its value is still
  sent to the engine as-is instead of being silently reset.
- **`auto` routing is live again**: a target outside the local model's
  official set (or a pinned pair with an unofficial source) is routed to the
  cloud engine under `auto`. A strict `local` pin still keeps the pair
  on-device and shows the degradation notice instead.
- **Ctrl+F9** cycles the target list of the ACTIVE engine (the same view the
  language menu shows): 38 targets on the local engine, 88 on Google, all 89
  on the free-form engines. A current target outside the active list restarts
  the cycle at the top of that list.
- **Repo-relative engine checkout default**: the build now looks for the
  shared engine at `../Emebala_engine` next to this repo root instead of a
  machine-specific absolute path. `EMEBALA_ENGINE_DIR` still overrides it.

### Known limitations (documented)

- Support on the free-form engines means the language is offered to the model,
  not that the model translates it well; a model that does not handle a
  language will show it in the answer.

## [0.10.7] - 2026-11-12

Completeness and fairness release. Drag-to-translate no longer dies where a
translation card is parked, multi-line (Shift+Enter) translation works for
IME users, language detection no longer lets a single foreign character
decide the language, the local engine translates long documents in small
context-carrying chunks with consistent terminology, user-registered models
get early validation and one-click activation, external providers report the
real cause of a failure with the API key masked, and the shared engine moved
to its own repository (`teamsunplaza/Emebala_engine`) so Chat, Listener, and
Reader build from one source.

### Added

- **Registered-model activation**: double-click a model in the model manager
  to make it active (the active row is marked). Switching takes effect on the
  next request through the existing per-request model pin; no restart, no new
  IPC.
- **GGUF registration validation**: a header-only, llama-free check (GGUF
  magic, version, bounded metadata walk, first tensor-info record) rejects
  truncated or corrupt files at registration with a localized message instead
  of failing later at engine load. Bounded memory (one 64 KiB window); large
  tokenizer metadata is streamed, not buffered.
- **External-provider failure detail**: OpenAI-compatible failures now
  surface the HTTP status and the provider's own message in the failure
  notice, with the API key masked at the single write site and diagnostics
  kept shape-only. A 503 "credit accounting unavailable" is visible instead
  of a silent empty result.

### Fixed

Drag-to-translate:

- **The translation-card dead zone is gone.** A visible card no longer
  suppresses a later drag: a completed drag gesture dismisses the card and
  still shows the icon. Tooltip-internal button clicks never summon an icon,
  and the app's own popup menus stay exempt.
- Off-thread tooltip dismissal now clears visibility before returning and
  marshals its teardown exactly once, so a fast re-drag is never dropped and
  a failed post can never strand a shown card.
- An empty translation result shows the transient failure notice and returns
  on every drag-family path (drag icon and double-Ctrl+C); no permanent empty
  ghost card.
- The smart-bypass drop shows a notice instead of vanishing silently.
- Drag-icon show/hide ordering is serialized under one arbiter with a
  monotonic generation, so a stale icon cannot appear at a dead selection
  site, and a stale hide cannot erase a newer show.
- The drag threshold follows the Windows system drag metric
  (SM_CXDRAG/SM_CYDRAG, DPI-aware) instead of a hard-coded 15 pixels.

Multi-line and editing:

- **Shift+Enter during IME composition counts.** Korean (and other IME)
  users' multi-line messages translate as a whole; a line break typed while
  the input method is composing is no longer dropped from the count.
- Fixing a typo with Backspace no longer erases earlier lines: the count is
  decremented only when the current line is empty.
- Long inputs (up to 16,384 characters and 256 lines) are translated instead
  of being refused with a misleading "no text selected" notice.

Language fairness (all 89 interface languages / 89 translation targets):

- **Detection follows the dominant script.** A single foreign character no
  longer relabels a selection: one Korean letter at the end of an English
  sentence is no longer a Korean-to-Korean no-op, and one Vietnamese,
  Ukrainian, Urdu, or Persian marker no longer relabels dominant text.
- Short Latin-script words (for example "bonjour" or "hola" dragged while
  translating into English) are translated instead of being silently skipped
  as "already English"; English claims now require positive evidence.
- Every label that reaches an engine prompt resolves through the gated
  detector (typing path, drag re-detect, back-translation source).

Local engine (Hy-MT2-1.8B):

- **Terminology stays consistent.** The first decode pass no longer penalizes
  a word for repeating, so a recurring domain term translates the same way
  twice; a single penalty-guided retry (1.10) still protects against
  repetition loops. Shipped `repetition_penalty` default is now 1.0.
- **Long documents translate in ~300-token chunks** with the previous chunk
  as read-only context, instead of one diluted pass that dropped or
  summarized middle sentences. Requests whose projected chunk work exceeds
  the request budget are refused up front with the honest failure notice.
- Output far shorter or far longer than the source (band [30%, 250%],
  short sources exempt) is rejected instead of shipping truncated or
  invented text.

Security and robustness:

- The OpenAI-compatible client's sanitizer strips bidi and zero-width format
  characters BEFORE masking, so a provider cannot split an echoed API key
  with invisible characters and have it reassemble in cleartext; error
  details are bounded on UTF-8 boundaries.
- The `/v1/models` parser cannot be spun into an infinite loop by a hostile
  provider body (non-progress guard), and the model-id list is capped.
- The redirect-policy option on the key-carrying request now fails closed.
- A stale drag-icon hide can no longer erase a newer show.

### Changed

- **The shared engine now lives in its own repository**,
  `github.com/teamsunplaza/Emebala_engine` (orchestrator, worker, engine
  core, host protocol). The Chat build consumes it through
  `EMEBALA_ENGINE_DIR` (default `../Emebala_engine` relative to this repo
  root, overridable). Listener and Reader will consume the same engine. The Chat
  app itself still ships with no inference code (verified: no llama/ggml
  symbols in `Emebala_chat.exe`).
- Unit test suite: 11,318 checks (was 9,070), 0 failures.

### Upgrade notes

Upgrading from any 0.10.x build is fully supported. The installer verifies
the engine binaries it copies, repairs stale engine slots on upgrade
(`ENGINE_REVISION` `.r15`; the engine binaries changed in this release), and
no longer reports success over a broken engine.

## [0.10.6] - 2026-11-08

Feature and fix release. Single-word hallucinations from the local engine are
closed at the prompt, decode, and output-gate layers; consecutive
multi-sentence in-place translation now works after the first translation;
and a floating back-translation card lets you check that the meaning
survived. The installer verifies the engine binaries it copies, repairs
stale engine slots on upgrade, and no longer reports success over a broken
engine. Upgrading from any 0.10.x build is fully supported.

### Added

- **Floating Back-Translation Verification** (역번역 플로팅 확인): an
  optional floating card that shows your translation translated back into
  the language you typed, so you can judge whether the meaning survived the
  round trip. Off by default because it costs a second engine round trip per
  translation; toggle it from the tray **Floating Back-Translation** row or
  the new `back_translation_enabled` config key (`false` by default; configs
  written before 0.10.6 lack the key and read it as off). The card, its tray
  row, and its strings are translated in all 89 interface languages,
  including right-to-left languages.

### Fixed

Translation:

- **Single-word hallucinations** from the built-in local engine and
  user-registered GGUF models no longer produce invented sentences:
  - The "Auto Detect" source prompt no longer wraps your text in brand-name
    fence markers or appends a 46-word meta-instruction, so a one-word input
    is no longer treated as a chat command.
  - A single ASCII-shaped word now resolves to English instead of collapsing
    into "Auto Detect" and taking the two-stage completion path.
  - Decoded output is stripped of role headers (`assistant:`, `model:`,
    `<|assistant|>`, ...); the meta-leakage needle table now covers
    `assistant:`, `user:`, `system:`, `model:`, `<|im_start|>`,
    `<|im_end|>`, `emebala`, `emebala_source` and `이메발라`; and a
    single-word-to-sentence structural gate rejects answers that turn one
    word into a whole sentence.
  - Single-word generation is capped at 16 tokens, and the amplification
    floors are lowered so 14-32 code-point hallucinations are caught.
  - Chat-template models no longer degrade to the untemplated completion form
    when an answer is rejected: the request fails honestly (retry, cloud
    consent rules, or a clear notice) instead of inventing continuations.
- **Consecutive multi-sentence in-place translation** after a first
  translation:
  - Tail slicing no longer feeds the engine a leading space, and the tail
    gets its own language decision instead of inheriting the first
    sentence's.
  - The paste ledger re-anchors on a smart-bypassed Enter, and a
    deterministic same-line splitter separates already-translated sentences
    from newly typed source-language text when the ledger cannot match.
  - The 16-token echo probe no longer false-aborts on mixed-script
    continuations, the leading-colon stripper no longer eats `:shortcode:`
    emoji, and untranslated source-script dominance is rejected.

Interface:

- **The back-translation card's reference line is now localized.** Its
  "↳ 원문:" label was a hardcoded Korean literal, so it appeared in Korean
  under every one of the 89 interface languages while the card's header and
  verdict chips were translated. The label is now a translated string
  ("↳ Original: ", "↳ Originale: ", "↳ 原文: ", ...) with the arrow carried
  inside the localized text.
- **The back-translation card no longer overlaps its header and verdict
  chip in long-string languages.** On the fixed 360-pixel-wide card, long
  localized headers and chips (Italian "Verifica retrotraduzione" +
  "Controlla la sfumatura", German "Rückübersetzungs-Prüfung" + "Nuance
  prüfen") ran into each other. The card now measures both and, when they
  cannot share a row, moves the chip to its own row below the header and
  grows by exactly that row; the close button stays on the header row. The
  chip is never clipped, and the header is only trimmed when it cannot fit
  even alone.

Installer & upgrade safety:

- The installer now SHA-256-verifies every engine binary after copying it,
  and only verified components advance the recorded version.
- Owned engine slots are replaced whenever the recorded version or the bytes
  on disk differ, so a same-version reinstall can no longer keep stale
  binaries; the worker manifest is an independent repair target.
- Engine processes are terminated with a bounded wait before the store is
  touched, the legacy worker name included.
- When the elevated profile differs from the invoking user's, the engine
  store is also deployed to the user's own profile, so the app running as
  that user finds a working engine.
- The uninstall shared-store cleanup refuses junction/symlink redirection.
- Post-install verification surfaces failures loudly instead of finishing
  "successfully" with a broken engine.
- `ENGINE_REVISION` is bumped to `.r14` (the engine binaries changed in this
  release).

## [0.10.5] - 2026-11-04

Patch release. Single-word translation hallucinations, input-pipeline
defects (stuck Win key, foreign-window key injection, over-selection), and
engine-host reliability (mid-inference abort, orphaned workers, version
comparison) were audited by independent review teams and fixed. Upgrading
from any 0.10.x build is fully supported.

### Added

- Three user-selectable UI design themes: **Fluent Craft** (default),
  **Warm Editorial**, and **Refined Monolith**, switchable live from the
  tray "UI Theme" submenu or the 3-pill switcher at the top of the About
  window; the choice persists in the new `ui_theme` config key
  (`"fluent"` / `"editorial"` / `"monolith"`). The theme UI is translated
  in all 89 interface languages, including right-to-left languages.
- Direct2D vector icons (Copy, Check, Speak, Swap) rendered in the active
  theme, replacing the emoji-style stand-ins.

### Fixed

Translation:

- `PIPE-1`: the Enter pipeline now passes the detected source language to
  the translation engine instead of raw "Auto Detect", and the
  drag-to-translate pipeline now applies the same smart-bypass gate (URLs,
  numbers, emoji, same-language) as Enter.
- `RC-1`: single words and 1-2 Latin-token phrases (for example "hello",
  "good morning") no longer fall through "Auto Detect" into the two-stage
  completion path that produced invented sentences; short inputs now
  resolve to a real language via core vocabulary, distinctive diacritics,
  or a stopword vote.
- `RC-2`: short inputs no longer come back as long invented text: the
  amplification guard now covers 5-15 character words with ratio checks,
  and 2-character AA / 4-character ABAB words (for example "각각",
  "바이바이", "haha") are no longer misread as laughter repetition.
- `RC-3`: prompts for "Auto Detect" sources now wrap your text in explicit
  source markers with a literal-text instruction, so one-word inputs are
  no longer answered as chat commands or questions.
- `RC-4`: short single-line inputs (up to 16 bytes) are now capped at 64
  generation tokens instead of the 256-token floor that left room for
  hallucinated essays.
- `RC-5`: on chat-template models, an engine answer that echoes the input
  is accepted as-is instead of triggering a raw completion retry that
  invented continuations; any remaining completion retry stops at the
  first line break and keeps all output guards.
- `RC-6`: Vietnamese detection no longer hijacks Romanian/Croatian text
  containing Ă/Đ alone (Vietnamese now needs Vietnamese-only letters or a
  Vietnamese stopword), and short pure-kanji Japanese words are no longer
  forced to Chinese Simplified (unambiguous ones resolve correctly,
  ambiguous ones stay on "Auto Detect"). Enter path fixed; the
  drag-to-translate path keeps a residual for ambiguous short pure-kanji
  strings, as documented by the fix team.
- `BUG-7`: a mostly-foreign sentence containing a few target-script
  characters (for example an English sentence with one Korean word) is no
  longer skipped entirely just because the detected language matches the
  target; the skip now requires the target script to be at least 70% of
  the letters.
- `BUG-8`: Google Translate responses whose translated text contains
  square brackets no longer truncate or misalign the response parser.
- `BUG-9`: the OpenAI-compatible engine no longer sends a broken "from
  Auto Detect to ..." system prompt and now caps `max_tokens` at 8192.
- `BUG-10`: multilingual conversational/refusal prefixes (for example
  "번역 결과:", "죄송합니다", "申し訳", "以下是", "翻译结果") are filtered out of
  translation output as meta-leakage, with guards against false positives
  when your source text itself contains the phrase.

Input & UI:

- `Input P0-1`: hotkeys no longer perform disk writes or tray icon updates
  on the low-level keyboard hook thread; those ride a background worker,
  removing the risk of Windows silently unhooking the app.
- `Input P1-1`: a missing worker destructor that could deadlock process
  shutdown was added.
- `Input P1-2`: pressing a Win-key hotkey no longer leaves the Win key
  stuck down OS-wide (the Win key release always reaches Windows; a dummy
  Ctrl tap masks the Start menu).
- `Input P1-3`: diagnostic key logging no longer destroys dead-key state
  on European keyboard layouts.
- `Input P1-4`: switching to another app mid-translation no longer
  injects a right-arrow keypress into the app you switched to (the release
  is gated on the captured window still being foreground and focused).
- `Input P1-5`: pasting a single line no longer arms a 64-line
  over-selection; the internal counter now follows the actual number of
  pasted line breaks, decreases on Backspace, and resets on Ctrl+A/X/Z.
- `Input P1-6`: IME composition state is now reset on mouse click and on
  foreground-window changes (the modern TSF detection gap itself remains
  documented, per the audit scope).
- `Input P2-1`: edit-selection offsets are read as full 32-bit values, so
  texts over 65,535 characters no longer truncate.
- `Input P2-2`: physically held Win keys are now released before synthetic
  key chords, closing the Win+Ctrl+C / Win+Ctrl+V side effects.
- `Input P2-3`: an originally empty clipboard is restored truly empty
  instead of leaving the translated text behind.
- `Input P2-4`: mouse hook click/drag state now resets when the hook
  disables or a drag completes.
- `Input P3-2`: Unicode normalization retries with the API-requested
  buffer size instead of giving up on `ERROR_INSUFFICIENT_BUFFER`.
- Badge single-click and tray left-click now act immediately; the old
  500 ms double-click recognition delay is removed (`UI-BUG-3`).
- The model-download dialog's error text now meets WCAG AA contrast (deep
  crimson on light gray) (`UI-BUG-1`).
- The tray status dot now antialiases at subpixel level instead of showing
  a stairstep edge (`UI-BUG-2`).
- The About window's update-animation timer now runs only during
  indeterminate progress (`UI-BUG-6`).

Backend & Engine Host:

- `Backend P0-1`: the translation worker now responds to abort and
  shutdown while a translation is still running; a dedicated pipe reader
  thread unwinds the in-flight decode within milliseconds instead of after
  up to 30 seconds. (The pipe-settle half of the finding was adjudicated
  and deliberately left unchanged to preserve the settle unit-test
  contract; the reaper covers genuinely wedged workers.)
- `Backend P0-2`: a recycled engine connection can no longer answer a new
  client with the previous client's queued jobs; every session carries a
  generation counter verified under the write lock, and a dead session's
  pending jobs are purged.
- `Backend P0-3`: Protocol v2 translate requests now parse the `session`
  field, so session model binding and teardown work.
- `Backend P1-1`: canceled pipe reads are now drained synchronously at all
  four `CancelIoEx` sites before the stack buffer leaves scope.
- `Backend P1-2`: cancel requests now verify connection ownership, and the
  v2 dispatcher can cancel a job that is still running.
- `Backend P1-3`: multi-paragraph local translations now run under one
  accumulated 28-second whole-request deadline, so per-paragraph decoding
  no longer overruns the 30-second IPC timeout.
- `Backend P1-4`: model paths under non-ASCII Windows user folders (for
  example Korean or Japanese account names) are no longer corrupted.
- `Backend P1-5`: translation worker processes are bound to a Job Object
  with kill-on-close, so a dead engine host no longer strands a worker
  holding ~2 GiB of VRAM.
- `Backend P2-1`: component version comparison is now numeric, so
  "0.10.5" correctly compares newer than "0.9.9" (the lexicographic
  compare got this wrong).
- `Backend P2-2`: a crashed worker's reserved VRAM and process/pipe
  handles are now reclaimed.
- `Backend P2-3`: a successful worker send now refreshes the heartbeat
  timestamp.
- `Backend FIX`: the translation worker is spawned with the correct
  environment flags, so the built-in local engine and user-registered
  custom models translate again (an early 0.10.5 build could refuse to
  start the worker and answer every local request as `model_missing`).
- `Backend P2-6`: the config parser now skips `/* ... */` block comments,
  and config saving retries the atomic replace on transient sharing
  violations.
- `Backend P3-3`: the engine route resolves the config path once per
  process instead of probing the shell folder on every request.
- `Backend P3-4`: the diagnostic stderr mirror now returns early while
  disabled and unattached instead of formatting and flushing every line.

## [0.10.4] - 2026-10-29

Patch release. Translation reliability, clipboard safety, and installation
security were audited end-to-end by independent review teams and hardened.
Upgrading from any 0.10.x build is fully supported.

### Fixed

- Nonsense-output guard: the local engine now rejects assistant-style
  replies, repetition loops, wrong-language answers, and meta text ("I
  can't translate", "Please contact us for assistance") instead of
  shipping them; rejected output follows the existing honest failure path
  (retry / cloud consent rules / clear notice). Works with any model,
  including models you add yourself.
- Repetition-penalty sampling is now actually applied during local
  translation (previously dropped silently when temperature was 0), which
  stops most loops before they are produced.
- Clipboard protection: a copy you make while a translation is in flight
  now survives (the app re-checks the clipboard before restoring and keeps
  your newest content); a failed backup can no longer wipe the clipboard;
  large (over 4 MiB) clipboard content is no longer destroyed.
- The floating badge repositions itself when you unplug a monitor or
  change display scale, so it can no longer be stranded off-screen.
- Engine-host privacy hardening: the app verifies the identity of the
  local translation engine before sending any text or token, closing a
  same-machine interception path.
- Installer hardening: elevated install and uninstall steps refuse to
  write through planted directory links, and the shared-store cleanup
  path is guarded too.
- Model verification now samples actual file content in its cache, raising
  the cost of tampering; the served-model label in diagnostics names the
  correct model (previously mislabeled as the speech model on the default
  route).
- Transient engine connection failures retry once as designed (a label
  mismatch previously disabled the retry entirely).
- Cloud clients now ask WinHTTP to refuse HTTP redirects (with a logged
  fallback when the policy cannot be applied), so request text and tokens
  are never replayed to a redirect target.
- Docs: README corrected on engine idle-exit semantics; the clipboard
  exposure window is now disclosed.

### Changed

- UI refresh: the badge, tooltip, and drag icon adopt the Emebala brand
  navy and gold "signet" design with improved contrast and typography.
- Tray convenience: the hover tip shows the active engine and language
  pair; the tip menu gains a Swap item for the drag pair; Ctrl+F9 shows an
  on-screen bubble naming the new target language; the pause bubble shows
  your actual configured hotkey instead of a hardcoded "F9".

### Known limitations (documented)

- Translated text is momentarily on the system clipboard during paste
  (~120 ms settle); Clipboard-History exclusion tags are advisory.
- The model-verification cache is a tamper-cost measure, not a security
  boundary against a same-user attacker.

[0.10.14]: https://github.com/teamsunplaza/Emebalachat/releases/tag/v0.10.14
[0.10.13]: https://github.com/teamsunplaza/Emebalachat/releases/tag/v0.10.13
[0.10.12]: https://github.com/teamsunplaza/Emebalachat/releases/tag/v0.10.12
[0.10.11]: https://github.com/teamsunplaza/Emebalachat/releases/tag/v0.10.11
[0.10.10]: https://github.com/teamsunplaza/Emebalachat/releases/tag/v0.10.10
[0.10.9]: https://github.com/teamsunplaza/Emebalachat/releases/tag/v0.10.9
[0.10.8]: https://github.com/teamsunplaza/Emebalachat/releases/tag/v0.10.8
[0.10.7]: https://github.com/teamsunplaza/Emebalachat/releases/tag/v0.10.7
[0.10.6]: https://github.com/teamsunplaza/Emebalachat/releases/tag/v0.10.6
[0.10.5]: https://github.com/teamsunplaza/Emebalachat/releases/tag/v0.10.5
[0.10.4]: https://github.com/teamsunplaza/Emebalachat/releases/tag/v0.10.4
