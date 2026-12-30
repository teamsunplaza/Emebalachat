#pragma once

#include <string>
#include <string_view>
#include <vector>
#include <windows.h>

namespace emebalachat {

// REQ-037 (P4 Batch B-3, design §2.1.1) + UI-language-89 phase 1A (2026-11-19,
// docs/context/context-handoff-20261119-ui-language-89.md): the enum carries
// ALL 89 selectable translation-target locales in kAllLanguages registry
// order (src/config.cpp) - Auto first - so the enum, the LocaleMapping table,
// the selector join and the registry share one canonical ordering. The 52
// values appended after Burmese (the GU..GOM P2/P3 registry rows) landed in
// phase 1A with their mapping rows gated authored=false; phase 3
// (261119_0001 batches 1-4) authored all 52 string tables, so the gating
// described below is HISTORY now - all 89 rows are selectable.
//
// History note: the R6-era removal of FR/DE/RU (half-wired locales with no
// translation tables, plan §5.5) is SUPERSEDED by REQ-037's "all 37" mandate -
// the user explicitly forbade silent-English duplicates ("no checklist
// gaming"). The removal MECHANISM survives as the authenticity gate: a locale
// whose table is not authored is withheld from GetSupportedUiLocales() and
// refused by PlanUiLocaleChange (design §2-Q4.2). The first 37 tables are
// authored since B-3; the 52 phase-1A rows were gated until phase 3 authored
// their tables (261119_0001 batches 1-4) - all 89 rows are authored now, and
// the gate stays in place for any future locale.
enum class UiLocale {
    Auto,
    Korean,
    English,
    Vietnamese,
    ChineseSimplified,
    ChineseTraditional,
    Japanese,
    Spanish,
    French,
    German,
    Russian,
    Thai,
    Arabic,
    Portuguese,
    Italian,
    Indonesian,
    Malay,
    Filipino,
    Khmer,
    Lao,
    Hindi,
    Bengali,
    Turkish,
    Polish,
    Dutch,
    Ukrainian,
    Persian,
    Urdu,
    Hebrew,
    Czech,
    Hungarian,
    Swedish,
    Greek,
    Romanian,
    Danish,
    Finnish,
    Norwegian,
    Burmese,
    // ---- UI-language-89 phase 1A (2026-11-19): the remaining 52 registry
    // targets (GU..GOM), appended in kAllLanguages order after MY. The
    // mapping rows landed gated authored=false (authenticity gate) and phase
    // 3 (261119_0001 batches 1-4) authored every string table - all 52 are
    // selectable now; the gate stays in place for any future locale.
    Gujarati,
    Telugu,
    Marathi,
    Tamil,
    Tibetan,
    Kazakh,
    Mongolian,
    Uyghur,
    Cantonese,
    Bosnian,
    Serbian,
    Croatian,
    Slovenian,
    Slovak,
    Bulgarian,
    Lithuanian,
    Latvian,
    Estonian,
    Afrikaans,
    Catalan,
    Icelandic,
    Albanian,
    Macedonian,
    Welsh,
    Irish,
    Basque,
    Galician,
    Swahili,
    HaitianCreole,
    Uzbek,
    Azerbaijani,
    Belarusian,
    Kyrgyz,
    Tajik,
    Esperanto,
    Armenian,
    Georgian,
    Sinhala,
    Malayalam,
    Kannada,
    Punjabi,
    Odia,
    Amharic,
    Tigrinya,
    Pashto,
    Sindhi,
    Nepali,
    Assamese,
    Dzongkha,
    Sanskrit,
    Maithili,
    KonkaniGoan
};

enum class StringId {
    // Menu & Status
    MenuStatusActive,
    MenuStatusPaused,
    MenuEngine,
    MenuEngineGoogle,
    MenuEngineLocal,
    MenuSourceLang,
    MenuTargetLang,
    MenuSwapLangs,
    MenuAutoSend,
    MenuSoundFeedback,
    MenuShowBadge,
    MenuStartWithWindows,
    MenuCheatSheet,
    MenuExit,
    MenuAbout,

    // Cheat Sheet Dialog
    CheatSheetTitle,
    CheatSheetBody,

    // About Window
    AboutTitle,

    // Badge Status Words
    BadgeActive,
    BadgeTranslating,
    BadgePaused,

    // Tray Tooltip
    TooltipTitle,

    // Drag-icon click feedback (REQ-R1, session 260905_0001): transient
    // notice bodies shown when the click cannot produce a translation.
    TooltipCopyFailed,  // clipboard copy could not be confirmed (slow/lost selection)
    TooltipNoSelection, // copy confirmed but the captured text was empty/whitespace

    // ---- R6 Phase 5 (plan §5.2/§5.3): About body + migrated literals ----
    // Startup diagnostics (single-instance notice, COM-failure warning).
    AppAlreadyRunning,
    AppComFailed,

    // About window body copy (marketing text -> translated in all locales;
    // the contact LINES carry universal factual data - phone/address/name -
    // with localized labels, per the plan's §5.2 decision).
    AboutTagline,
    AboutFeature0,
    AboutFeature1,
    AboutFeature2,
    AboutEtymology,
    AboutLinkWebsite,
    AboutLinkContact,
    AboutLinkReddit,   // replaces AboutLinkDownload (Reddit r/emebala, user decision)
    AboutContactOrg,
    AboutContactPhone,
    AboutContactLead,

    // Phase 4 (REQ-020): About-window "Reset to system defaults" button label
    // and its transient post-click confirmation label (plan §1.4/§2.5).
    AboutResetButton,
    AboutResetDone,

    // Tooltip footer buttons + copy feedback (plan §5.3 sweep).
    TooltipCopied,
    TooltipButtonCopy,
    TooltipButtonTts,

    // R6 Phase 6 (plan §5.4): UI-language selector submenu.
    MenuUiLanguage,     // submenu title ("Interface Language")
    MenuUiLanguageAuto, // "Auto (system language)" entry of the selector

    // REQ-025 (Phase A §2.1.A3-25): tray language-picker group headers -
    // "키보드타이핑"(typing-translation) and "번역툴팁"(drag tooltip) contexts.
    MenuTypingGroup,
    MenuTooltipGroup,

    // Common
    AutoDetect,

    // REQ-B-001 (session 260909_0001 Batch-1): per-locale brand display name
    // ("에메발라 챗" etc.). Appended last so the EnumCount completeness loop
    // covers it automatically (49x37 with TooltipNoTtsVoice below).
    AppName,
    // REQ-C-004 (session 260909_0001 Batch-1): no-voice TTS notice body
    // (Phase C, design §1.2.2 - "No Windows voice installed..." message).
    TooltipNoTtsVoice,

    // REQ-206/208 (session 260911_0002 T2, P3 design §2.3/§2.4): first-run
    // privacy consent popup (title + body incl. the mandated "re-read the
    // README anytime" guidance line) and the Cheat Sheet config.json
    // relative-path line. The popup is a MB_OK MessageBoxW, so its OK button
    // is system-localized and needs no StringId here. Appended last so the
    // EnumCount completeness loop covers them automatically (52x37).
    PrivacyNoticeTitle,
    PrivacyNoticeBody,
    CheatSheetConfigPath,

    // REQ-042 (session 260917_0002, 계획-2): notice shown when the Enter path
    // takes the tail-unchanged short-circuit while the verbatim prefix still
    // holds translatable text (the REQ-041 under-slice is policy, not
    // failure). Appended last so the EnumCount completeness loop covers it
    // automatically (58x37 with the REQ-005 repair trio below).
    TooltipUntranslatedAbove,

    // REQ-005 (M6 T6, design §6.4, plan §V2-8.6): engine-host repair
    // guidance. Surfaced when the local engine components are missing and
    // the silent repair (§V2-8.3) is disabled or failed — the "repair
    // unavailable" convergence, never a silent failure. Appended last so
    // the EnumCount completeness loop covers them automatically (57x37).
    RepairInProgress,   // background repair running (tray/tooltip status)
    RepairFailedTitle,  // repair-unavailable notice title
    RepairFailedBody,   // local translation temporarily disabled + cloud-consent guidance

    // REQ-045 P4-3 (design §3b, item 3b): OpenAI Compatible engine. Tray
    // entry + the settings dialog (base URL / key / model / fetch list /
    // http warning / save confirmation / validation errors). Appended last
    // so the EnumCount completeness loop covers them automatically (68x37).
    MenuEngineOpenAi,          // tray engine submenu: "OpenAI Compatible"
    OpenAiSettingsTitle,       // dialog caption
    OpenAiSettingsAction,      // tray/settings entry that opens the dialog
    OpenAiBaseUrlLabel,        // Base URL edit label
    OpenAiApiKeyLabel,         // API Key edit label
    OpenAiModelLabel,          // Model combo label
    OpenAiFetchModels,         // "Fetch model list" button
    OpenAiFetchFailed,         // notice when the model list could not be fetched
    OpenAiHttpWarningTitle,    // plaintext-http consent dialog title
    OpenAiHttpWarningBody,     // plaintext-http consent dialog body
    OpenAiSaved,               // post-save confirmation
    OpenAiKeyMasked,           // masked key read-back display
    OpenAiInvalidBaseUrl,      // validation error when the base URL is unusable

    // REQ-045 P4-5 (item 3a-2, design §A.3/A.4): third-party .gguf user-model
    // registration. Tray "사용자 선택(.gguf)…" submenu + browse entry, the
    // quality-not-guaranteed consent gate (§A.4, shown once per app run before
    // the file picker), and the post-registration notice (incl. the
    // local-engine-selection / host-restart guidance). Appended last so the
    // EnumCount completeness loop covers them automatically (70x37 -> 76x37).
    MenuEngineUserGguf,        // tray engine submenu: "사용자 선택(.gguf)…"
    MenuBrowseGgufFile,        // nested entry: "파일찾기(.gguf)"
    UserGgufQualityTitle,      // quality-gate dialog title
    UserGgufQualityBody,       // quality-gate dialog body (Hy-MT2 미보장 안내)
    UserGgufRegisteredTitle,   // post-registration dialog title
    UserGgufRegisteredBody,    // post-registration body (사용 방법 + 호스트 재기동 안내)
    // REQ-047 D2 (design §B.3): informational body for the bundled-origin
    // reuse-path rejection (re-picking the built-in .gguf through the user
    // registration picker). Title reuses UserGgufRegisteredTitle.
    UserGgufBundledDuplicateBody, // "already built in" notice (76 -> 77)

    // REQ-047 U1 (designer 164500 §5.3): "(미등록)" empty-slot marker. REQ-050
    // (3-1): the tray no longer appends the placeholder — with no model
    // registered the checkable user-model entry is omitted entirely and only
    // the manager row shows. The string stays in the tables (frozen field
    // count); reserved for a future empty-state hint.
    MenuEngineUserGgufEmpty,     // "(미등록)" empty-slot marker (unused by tray)

    // REQ-048 R2-D: registered user-.gguf model manager (rename/delete). Tray
    // engine-submenu row + the manager dialog (list / empty placeholder /
    // Rename / Delete / Close), the rename prompt (title/body/invalid), the
    // delete confirmation (title/body — states the .gguf FILE stays on disk),
    // and the post-apply notice. Appended last so the EnumCount completeness
    // loop covers them automatically (78 -> 90).
    MenuManageGgufModels,          // tray engine submenu: "모델 관리…"
    GgufManagerTitle,              // manager dialog caption
    GgufManagerEmpty,              // placeholder when no user model is registered
    GgufManagerRename,             // "이름 바꾸기…" button
    GgufManagerDelete,             // "삭제…" button
    GgufManagerClose,              // "닫기" button
    GgufManagerDeleteConfirmTitle, // delete confirmation caption
    GgufManagerDeleteConfirmBody,  // delete confirmation body (file kept on disk)
    GgufManagerRenameTitle,        // rename prompt caption
    GgufManagerRenameBody,         // rename prompt instructions
    GgufManagerRenameInvalid,      // validation error (empty/dup/separator/space/length)
    GgufManagerDone,               // post-apply completion notice

    GgufManagerErrSerialize,
    GgufManagerErrNoLocalappdata,
    GgufManagerErrWrite,
    GgufManagerErrWritePartial,
    GgufManagerErrRegistryDamaged,

    TooltipTranslateFailed,      // drag-path failure notice (stale-tooltip fix)
    RepairTransientBody,         // strict-local TRANSIENT failure wording (vs missing-files)

    // REQ-050: localized dialog push-button labels (OK/Cancel). Appended
    // before the HF block below so the EnumCount completeness loop covers
    // them automatically.
    DialogOk,
    DialogCancel,

    // REQ-050 (merged gguf manager): the manager window's two add-methods row
    // ([파일에서 추가…] routes into the existing file-picker registration
    // pipeline; [Hugging Face에서 추가…] opens the download dialog below) plus
    // the Hugging Face add dialog strings. Appended at the tail so the
    // EnumCount completeness loop covers them automatically (109x37 after
    // the two OpenAI cue-banner hints appended below).
    GgufManagerAddFile, // "파일에서 추가…" top-row button
    GgufManagerAddHf,   // "Hugging Face에서 추가…" top-row button
    HfAddTitle,         // HF add dialog caption
    HfUrlLabel,         // "모델 URL" edit label
    HfDownloading,      // "다운로드 중…" status text
    HfFailed,           // generic download/move failure status text
    HfInvalidUrl,       // fail-closed URL rejection notice
    HfDone,             // post-registration completion notice

    // REQ-050 (OpenAI settings cue banners): gray placeholder hints on the
    // two single-line edits (EM_SETCUEBANNER). Appended at the tail so the
    // EnumCount completeness loop covers them automatically (109x37;
    // REQ-051 bumped the tail to 110 — see below).
    OpenAiBaseUrlHint,  // "e.g. https://api.openai.com/v1"
    OpenAiApiKeyHint,   // "sk-..."

    // REQ-051 (Symptom D, decisions.md 260921 17:08 — user-frozen scope): the
    // OpenAI settings dialog [삭제] push button. Clears exactly the saved
    // OpenAI block (base_url / model / api_key_dpapi+sha256 pair / http
    // consent) and leaves the engine selection untouched. Appended at the
    // tail so the EnumCount completeness loop covers it automatically
    // (110x37).
    OpenAiDeleteSettings,  // "설정 삭제" / "Delete settings"

    // REQ-UC (260930_0004, update-checker design §12): the About-card update
    // zone strings (six states + consent dialog + progress + ready + errors).
    // English + Korean authored verbatim from the spec's master string table;
    // the other 35 tables carry careful short imperative translations. The
    // {v}/{s} placeholders are positional tokens replaced by the About window
    // (version string / human size) — every translation keeps them intact.
    // Appended at the tail so the EnumCount completeness loop covers them
    // automatically (135x37).
    UpdateCheck,         // "업데이트 확인" / "Check for updates"
    UpdateIdleNote,      // "Emebala Chat이 최신인지 확인합니다." / "See if you are running the latest Emebala Chat."
    UpdateChecking,      // "업데이트 확인 중…" / "Checking for updates…"
    UpdateCheckingHint,  // "백그라운드에서 실행됩니다 — 이 창을 닫아도 됩니다." / "Runs in the background; you may close this window."
    UpdateUptodate,      // "최신 버전을 사용 중입니다" / "You are up to date"
    UpdateDlgTitle,      // "업데이트를 사용할 수 있습니다" / "Update available"
    UpdateDlgVersion,    // "새 버전" / "Version"
    UpdateDlgVersionCur, // "현재 {v}" / "you have {v}"
    UpdateDlgSize,       // "크기" / "Size"
    UpdateDlgSizeApprox, // "약 {s}" / "about {s}"
    UpdateDlgPrivacy,    // "확인/다운로드 시 GitHub에 연결됩니다." / "Checking and downloading connect to GitHub."
    UpdateDlgDownload,   // "다운로드" / "Download"
    UpdateDlgLater,      // "나중에" / "Later"
    UpdateDlProgress,    // "다운로드 중…" / "Downloading…"
    UpdateDlCancel,      // "취소" / "Cancel"
    UpdateDlCancelled,   // "다운로드가 취소되었습니다" / "Download cancelled."
    UpdateReadyTitle,    // "다운로드 완료, 설치합니다" / "Download complete — ready to install"
    UpdateReadyWarn,     // "설치를 시작하면 앱이 종료됩니다." / "The app will close to install."
    UpdateReadyInstall,  // "지금 설치" / "Install now"
    UpdateReadyLater,    // "나중에" / "Later"
    UpdateErrOffline,    // "오프라인 상태입니다. 인터넷 연결을 확인한 후 다시 시도하세요." / "You are offline. Check your connection, then try again."
    UpdateErrRate,       // "확인 요청이 너무 많습니다. 잠시 후 다시 시도하세요." / "Too many requests. Please try again in a little while."
    UpdateErrHash,       // "다운로드한 파일이 손상되었습니다" / "The downloaded file did not pass verification."
    UpdateErrRetry,      // "다시 시도" / "Retry"
    UpdateSnoozedLine,   // "업데이트를 나중에 설치할 수 있습니다" / "You can install the update later."

    // REQ-MD (260930_0004, decisions.md D9): the on-demand bundled-model
    // download consent/progress dialog. Later/Cancel/Retry/Close/the download
    // label/hash-mismatch line REUSE the update-zone + manager ids; these 9
    // carry the consent, privacy, phase, result and disk-space copy. The
    // {s} placeholders are the human size (update-checker FormatSizeMb).
    // Appended at the tail so the EnumCount completeness loop covers them
    // automatically (144x37).
    ModelDlCaption,      // "모델 다운로드" / "Model download"
    ModelDlConsentBody,  // "내장 번역 모델이 설치되어 있지 않습니다. 지금 다운로드하시겠습니까? (약 {s})" / "The built-in translation model is not installed. Download it now? (about {s})"
    ModelDlPrivacy,      // "다운로드 시 huggingface.co에 연결됩니다." / "Downloading connects to huggingface.co."
    ModelDlDownload,     // "지금 다운로드" / "Download now"
    ModelDlVerifying,    // "다운로드한 파일을 확인하는 중…" / "Verifying the download…"
    ModelDlPlacing,      // "모델을 설치하는 중…" / "Installing the model…"
    ModelDlDone,         // "모델이 준비되었습니다. 로컬 엔진이 다음 번역부터 사용합니다." / "The model is ready. The local engine will use it from the next translation."
    ModelDlFailed,       // "다운로드에 실패했습니다. 연결을 확인하고 다시 시도하세요." / "The download failed. Check your connection and try again."
    ModelDlDiskSpace,    // "디스크 여유 공간이 부족합니다(약 {s} 필요)." / "Not enough free disk space (about {s} required)."

    // REQ-060 (session 261009_0001, engine-idle-eviction-warmup): the
    // translation-model load-mode settings UI. The first six carry the new
    // engine-host settings dialog (src/ui/engine_host_settings_window.*): the
    // tray entry row (wired by the integration agent), the dialog title, the
    // two fixed combo options and their per-selection description lines. The
    // remaining seven extend the gguf-model manager (resident-policy label
    // suffixes, the model-activation button, and the duplicate-file warning /
    // cleanup pair — {n}/{s}/{c} placeholders are the normalized stem, the
    // human size and the copy count). Appended at the tail so the EnumCount
    // completeness loop covers them automatically (157x37).
    // 261129_0001 (urgent v0.10.11 replacement): this block's ninth slot was
    // the [로드 방식 전환] residency-toggle button, which read as "load this
    // model now" while it only flipped the registry eviction hint. The slot is
    // REUSED in place (same ordinal, so every EnumCount/tail-adjacency pin and
    // every table's positional aggregate stays aligned) for the
    // [모델 설정] activation button, which does what the label says.
    EngineLoadSettingsMenuRow, // "번역 모델 로드 설정…" / "Translation model load settings…"
    EngineLoadSettingsTitle,   // "번역 모델 로드" / "Translation model loading"
    LoadModeOnUse,             // "사용할 때 로드 (권장)" / "Load when used (recommended)"
    LoadModeWarmup,            // "미리 로드" / "Preload"
    LoadModeOnUseDesc,         // "메모리를 아껴요. 첫 번째 번역이 잠깐 늦어질 수 있어요." / "Saves memory. The first translation may be a few seconds late."
    LoadModeWarmupDesc,        // "번역이 바로 시작돼요. 모델이 메모리에 계속 올라가 있어요." / "Translation starts right away. The model stays in memory."
    GgufPolicySticky,          // "(상주 유지)" / "(Keep resident)"
    GgufPolicyEvict,           // "(사용 시 로드)" / "(Load on use)"
    GgufManagerActivateModel,  // "모델 설정" / "Set model"
    GgufDuplicateWarning,      // "중복 파일: {n} {s} × {c}" / "Duplicate files: {n} {s} × {c}"
    GgufManagerDedupe,         // "중복 정리" / "Clean up duplicates"
    GgufManagerDedupeDone,     // "중복 파일을 휴지통으로 옮겼습니다." / "The duplicate files were moved to the Recycle Bin."
    GgufManagerDedupeFailed,   // "중복 파일을 정리하지 못했습니다. 파일이 다른 프로그램에서 사용 중인지 확인하세요." / "The duplicate files could not be cleaned up. Check whether another program is using them."

    // UI Theme selector (Direction A: Fluent, Direction B: Editorial, Direction C: Monolith)
    MenuUiTheme,
    ThemeFluent,
    ThemeEditorial,
    ThemeMonolith,

    // 261108_0002 (WS3, v0.10.6): floating back-translation verification card
    // + its tray toggle. The tray row carries the check mark
    // (ID_TRAY_BACK_TRANSLATE); the card itself renders the header line and
    // the two meaning-verdict chips. Appended at the tail so the EnumCount
    // completeness loop covers them automatically (161x37 -> 165x37).
    MenuBackTranslation,     // "역번역 플로팅 표시 (번역 검증)" / "Floating Back-Translation"
    BackTranslateHeader,     // "🔄 역번역 확인" / "🔄 Back-Translation"
    BackTranslateMatchExact, // "✓ 원문 일치" / "✓ Meaning Matched"
    BackTranslateMatchCheck, // "⚡ 표현 확인" / "⚡ Check Nuance"
    // 261108_0002 (FIX-WS3B, v0.10.6): the card's reference-line label. It was
    // a hardcoded Korean literal in tooltip.cpp, so "원문:" leaked into all 37
    // UI languages while the header and the two pills were localized. Appended
    // (not inserted) so every pre-existing StringId keeps its numeric value.
    BackTranslateReference,  // "↳ 원문: " / "↳ Original: "

    // 261121_0001 (v0.10.9, session 261121_0001 U-C — contract C5): the
    // reasoning-effort setting's UI copy (OpenAI settings dialog) + the
    // redesigned back-translation card's two section headers. Inserted
    // right AFTER BackTranslateReference on purpose: every later enum tail
    // run is locked by an adjacency pin owned elsewhere (ws3's 5-run
    // contiguity ends at BackTranslateReference; the 261111_0001 U6 /
    // 261116_0003 P9b-1 / P9b-3 U5 / P9c-1b / P6a / P7 / P5 runs and the
    // "EnumCount - 1 == LanguageSearchNoMatch" sentinel are pinned in
    // tests/run_tests.cpp and p5_language_picker_tests.inc), so this is the
    // only free tail slot. The Get() switch is the mapping; EnumCount
    // absorbs +4 (199 -> 203) and the completeness loop covers them.
    OpenAiReasoningLabel,         // "추론 강도" / "Reasoning effort"
    OpenAiReasoningServerDefault, // "서버 기본값 (미지정)" / "Server default (unset)"
    BackTransSectionBack,         // "역번역" / "Back-translation"
    BackTransSectionOriginal,     // "원문" / "Original text"

    // 261122_0001 B-U2 (OpenAI 설정 창 프로필 재설계, design-pick.md item 6):
    // the OpenAI profile row's six strings: the row label, the upsert and
    // delete buttons, the display-name derivation template ("{h}" = host
    // abbreviation, "{m}" = model id; the tokens stay verbatim, the word order
    // is per-locale), the MB_YESNO delete confirmation (it MUST keep saying
    // that the stored API key goes too), and the profile-cap notice ("{n}").
    // Inserted IMMEDIATELY AFTER BackTransSectionOriginal (the 261121_0002
    // boundary): the six ids sit between BackTransSectionOriginal and the
    // 261121_0002 progress/cancel run, so every later enum value shifts by +6
    // TOGETHER, all relative adjacency pins stay valid, and EnumCount absorbs
    // +6 (207 -> 213). The struct slots are trailing defaults in the same
    // relative position (src/i18n.cpp, right after
    // back_trans_section_original); the Get() switch is the mapping.
    OpenAiProfileLabel,          // "프로필" / "Profile"
    OpenAiProfileSave,           // "저장" / "Save"
    OpenAiProfileDelete,         // "삭제" / "Delete"
    OpenAiProfileNameTemplate,   // "{h}의 {m} 모델" / "{h} / {m}"
    OpenAiProfileDeleteConfirm,  // delete confirmation incl. the API-key loss
    OpenAiProfileLimit,          // profile-cap notice ("{n}")

    // 261121_0002 (v0.10.9 leftover, session 261121_0002 progress+cancel
    // design): the multi-chunk translation PROGRESS + CANCEL UI copy (badge
    // progress label, chunk-count plan label, cancelling feedback, the
    // post-cancel notice, and the one-shot cancel hint). This run was appended
    // at the same boundary per the binding design-pick.md and now follows the
    // 261122_0001 B-U2 profile block: every later enum value shifts TOGETHER,
    // so all relative adjacency pins (the P6a/P7 MenuSearchLangs..
    // LanguageSearchNoMatch run, the P5 "EnumCount - 1 ==
    // LanguageSearchNoMatch" sentinel, the P9c-1b declaration-checklist run)
    // stay valid. The struct fields are trailing defaults in the matching
    // relative position (src/i18n.cpp, right after the profile block); the
    // Get() switch is the mapping. "{c}"/"{t}"/"{n}" are runtime-substituted
    // number tokens.
    BadgeTranslatingProgress,    // "번역 중… {c}/{t}" / "Translating… {c}/{t}"
    BadgeTranslatingChunks,      // "번역 중 ({n}개 청크)" / "Translating ({n} chunks)"
    BadgeCancelling,             // "취소 중…" / "Cancelling…"
    TooltipTranslationCancelled, // "번역이 취소되었습니다." / "Translation cancelled."
    TooltipCancelHint,           // "긴 번역 중입니다. 배지를 클릭하면 취소할 수 있습니다." / "Long translation in progress. Click the badge to cancel."

    // 261111_0001 (v0.10.7) U6 — user-model surface completeness (R1 P1):
    //   * GgufInvalidModelBody: the registration-time GGUF gate rejection
    //     (src/gguf_validator.* wired into the manager's HF/orphan add
    //     paths) — a truncated/corrupt/non-GGUF file is refused BEFORE the
    //     registry write;
    //   * GgufManagerActiveSuffix: the model-manager list marker on the
    //     currently active user-model binding (double-click switches it);
    //   * GgufManagerActivated: the post-switch confirmation notice.
    // Appended at the tail so the EnumCount completeness loop covers them
    // automatically (166x37 -> 169x37).
    GgufInvalidModelBody,  // "올바른 GGUF 모델 파일이 아니어서 등록하지 않았습니다." / "Not a valid GGUF model file; it was not registered."
    GgufManagerActiveSuffix, // "(사용 중)" / "(in use)"
    GgufManagerActivated,  // "사용 중인 모델로 설정했습니다." / "This model is now in use."

    // 261116_0003 P9b-1 (language-menu redesign, plan §4 Phase 3 + D5/D6): the
    // user-language surface's UI copy - the "내 언어" group header, the add
    // dialog, the free-form (no code) notice, the probe badge states + evidence
    // labels + retest action, the two final-authority overrides, the
    // "support is not quality" disclaimer, and the reserved-name refusal. The
    // P9a core (src/config.hpp: UserLanguage / UserLanguageProbe /
    // UserLanguageProbeStatus / ProbeEvaluation / LanguageMenuGroup) owns every
    // behavior; this block owns only the words P9b-2/P9b-3 will render.
    //
    // ENUM PLACEMENT (same workaround as P6a's MenuSearchLangs and P7's
    // LanguageSearchCount, one step earlier): these ids sit BEFORE
    // MenuSearchLangs, not after LanguageSearchNoMatch, because
    // p5_language_picker_tests.inc pins "EnumCount - 1 ==
    // LanguageSearchNoMatch" and that file is outside this unit's write
    // boundary. The P6a/P7 adjacency (MenuSearchLangs + 1 ==
    // LanguageSearchCount, + 2 == LanguageSearchCue, + 3 ==
    // LanguageSearchNoMatch) is therefore left untouched as well. The STRUCT
    // slots are the trailing ones in src/i18n.cpp, so enum order and struct
    // order differ on purpose; the Get() switch is the mapping and a pin in
    // tests/run_tests.cpp asserts this ordering contract (173 -> 196).
    UserLangsGroup,            // "내 언어" / "My languages" (menu group header)
    // Add dialog (P9b-3): title, the two name fields (the English one marked
    // optional), the two DERIVED rows the dialog SHOWS so the user never needs
    // a code (D5), and the two push buttons.
    UserLangAddTitle,          // "내 언어 추가" / "Add my language"
    UserLangNativeNameLabel,   // "원어 이름" / "Native name"
    UserLangEnglishNameLabel,  // "영어 이름 (선택)" / "English name (optional)"
    UserLangCodeLabel,         // "언어 코드" / "Language code" (resolved code row)
    UserLangScriptLabel,       // "문자" / "Script" (inferred script row)
    UserLangAdd,               // "추가" / "Add"
    UserLangCancel,            // "취소" / "Cancel" (this dialog's own label)
    // D5 "no code = OpenAI/user-.gguf only": shown when the ladder resolved
    // nothing, so the entry stays usable on the free-form engines.
    UserLangNoCodeNotice,      // notice body (see src/i18n.cpp for the full text)
    // Probe badge (D6): the three non-empty display states. Unknown renders no
    // badge (nothing has been judged yet), and UserOverridden renders
    // UserLangOverrideActive instead of a verdict.
    UserLangProbeChecking,     // "확인 중" / "Checking"
    UserLangProbeSupported,    // "지원" / "Supported"
    UserLangProbeUnsupported,  // "미지원 의심" / "Possibly unsupported"
    UserLangProbeEvidenceLabel, // "판정 근거" / "Evidence" (shape-only, never text)
    UserLangProbeRetest,       // "다시 시험" / "Test again"
    // Override (D6 "the user is the final authority"): the two answers plus the
    // marker that says the displayed verdict is the user's, not a probe's.
    UserLangOverrideSupported, // "지원함으로 표시" / "Mark as supported"
    UserLangOverrideUnsupported, // "미지원으로 표시" / "Mark as unsupported"
    UserLangOverrideActive,    // "직접 설정함" / "Set by you"
    // D6 "support != quality", mandated in UI copy.
    UserLangSupportNotQuality, // "지원 여부는 번역 품질을 뜻하지 않습니다." / "Support does not mean translation quality."
    // Add-dialog refusal (P9b-3 enforces it): the typed name collides with a
    // registry entry or an "Auto Detect"/AUTO token. Carries the typed name as
    // the "{n}" token (the same runtime-substitution convention as P7's
    // LanguageSearchCount and the gguf manager's "{n}" stem).
    UserLangNameReserved,      // "\"{n}\" ..." refusal (see src/i18n.cpp)
    // Probe evidence detail (D6): one label per check bit ProbeEvaluation
    // reports, plus the fail-open script-row value when inference returned 0.
    // The evidence STRING itself stays the P9a ASCII shape ("nonempty=1
    // differs=1 script=1 expected=latin detected=latin"), because it is cached
    // per (engine, model) and compared across runs; only these labels around it
    // are localized.
    UserLangCheckNonEmpty,     // "응답 있음" / "Reply received"
    UserLangCheckDiffers,      // "원문과 다름" / "Differs from input"
    UserLangCheckScript,       // "문자 일치" / "Script matches"
    UserLangScriptNone,        // "확인 안 됨" / "Not detected" (script mask 0)

    // 261116_0003 P9b-3 U5 (language-menu redesign, CEO decision 1.b,
    // decisions.md:540): the picker's AUTO-view header chip. The Auto view
    // used to render the LOCAL engine name ("내장 로컬 엔진 · N개 언어"),
    // a half-truth that hid AUTO's cloud leg; the Auto chip now carries this
    // dedicated label and NO count (the count stays on the four concrete
    // engine chips). Inserted inside the pre-MenuSearchLangs block for the
    // same P5-sentinel reason as P9b-1/P7; the STRUCT slot is the trailing
    // one and the Get() switch is the mapping.
    LanguageSearchAutoChip, // "자동 - 지원 언어는 로컬, 나머지는 클라우드" / "Auto - local for supported languages, cloud for the rest"

    // 261116_0003 P9c-1b (language-menu redesign, plan Phase 3 / P9c): the
    // OpenAI settings dialog's optional "이 모델이 지원하는 언어" declaration
    // checklist (P9c-1a owns the config half) - the section title and the
    // fail-open hint. Same enum placement rule as P9b-1/U5 (before
    // MenuSearchLangs; the P5 sentinel pin owns the enum tail). The STRUCT
    // slots sit immediately BEFORE language_search_auto_chip (not after it),
    // because the English positional table must keep the AUTO chip label as
    // its LAST initializer (the P9b-3 U5 tail pin) - the Get() switch is the
    // mapping and the enum/struct orders differ on purpose, same as P9b-1.
    OpenAiDeclaredTitle,   // "이 모델이 지원하는 언어" / "Languages this model supports"
    OpenAiDeclaredHint,    // the empty-selection fail-open hint (see src/i18n.cpp)

    // 261116_0003 P6 (language-menu redesign, plan §5 P6 + D3): the "검색…"
    // row label prepended to the six flat language menus (the four tray menus
    // land in P6a, the tooltip pair in P6b). ONE string — the picker's own
    // cue/no-match pair below already exists. Inserted BEFORE the P5 pair on
    // purpose: p5_language_picker_tests.inc pins
    // "sentinel - 1 == LanguageSearchNoMatch" (enum-tail order), and that test
    // file is outside the P6a write boundary, so the new id slots between
    // ThemeMonolith and LanguageSearchCue and the P5 pin stays green
    // untouched (171 -> 172).
    MenuSearchLangs,        // "검색…" / "Search…"

    // 261116_0003 P7 (language-menu redesign, plan §5 P7 "engine chip
    // format"): the picker header's COUNT phrase. Exactly one new id is
    // needed: the chip's engine name reuses MenuEngineGoogle/Local/OpenAi/
    // UserGguf, and the language count itself is substituted at runtime, so
    // the string carries the number as the "{n}" token (the same placeholder
    // convention model_dl_disk_space's "{s}" and the gguf manager's "{n} {s} ×
    // {c}" already use; i18n.cpp has no printf/format layer). Inserted BEFORE
    // the P5 pair for the same reason MenuSearchLangs was: the P5 suite pins
    // "sentinel - 1 == LanguageSearchNoMatch" (enum-tail order) and
    // p5_language_picker_tests.inc is outside the P7 write boundary
    // (172 -> 173).
    LanguageSearchCount,    // "{n}개 언어" / "{n} languages"

    // 261116_0003 P5 (language-menu redesign, plan §4 "Search" / §5 P5): the
    // shared searchable language picker's OWN strings. Exactly two are needed —
    // the cue banner on the search field and the no-match state — because the
    // header line reuses MenuSourceLang/MenuTargetLang, every row reuses
    // GetLanguageDisplayName, and the "검색…" menu ROW label was P6 scope (the
    // engine chip's own count phrase landed in P7 as LanguageSearchCount
    // above; the P5 unit pre-empted neither).
    // Appended at the tail so the EnumCount completeness loop covers them
    // automatically (169 -> 171).
    LanguageSearchCue,      // "언어 검색…" / "Search languages…"
    LanguageSearchNoMatch,  // "일치하는 언어가 없습니다" / "No matching language"

    // 261122_0002 (v0.10.10 phased fixes, Phase-2 i18n worker): the
    // translation-card editor + pin surface's eight strings: the tooltip
    // card's pin/unpin actions, "open in window", the edit/retranslate
    // action, the editor dialog's title, the apply-to-original-window
    // action, the cancelling progress line, and the keep-translated-part
    // action. Inserted at the ENUM TAIL, immediately before EnumCount, so
    // every pre-existing id keeps its numeric value and EnumCount absorbs
    // +8 (213 -> 221); the P5 "EnumCount - 1 == LanguageSearchNoMatch"
    // sentinel therefore becomes EnumCount - 9 (the pin-site list for the
    // Phase-2 test update lives in
    // docs/261122_0002_session_v01010-phased-fixes/i18n-report-p2.md).
    // The STRUCT slots take the eight positions right AFTER
    // openai_declared_hint and right BEFORE language_search_auto_chip (the
    // AUTO chip closes the struct tail per the P9b-3 U5 pin, the same move
    // P9c-1b made), so the enum order and the struct order differ on
    // purpose; the Get() switch is the mapping. Per-locale fill: Korean is
    // authored; every other designated table carries the English draft
    // verbatim (the deliberate machine-draft baseline of the 261119 policy).
    PinTooltipCard,          // "고정" / "Pin"
    UnpinTooltipCard,        // "고정 해제" / "Unpin"
    OpenInWindow,            // "창으로 열기" / "Open in window"
    EditRetranslate,         // "수정 · 재번역" / "Edit / retranslate"
    ApplyToOriginalWindow,   // "원래 창에 적용" / "Apply to original window"
    TranslationEditorTitle,  // "번역 편집기" / "Translation editor"
    CancellingProgress,      // "취소 중…" / "Cancelling..."
    KeepTranslatedPart,      // "번역된 부분만 반영" / "Keep translated part"

    // 261122_0002 (v0.10.10 phased fixes, Phase-3 i18n worker): the settings
    // window redesign's seven strings: the four tab captions (General /
    // Translation engines / Languages / Advanced), the open-config-folder
    // action, the reset-declared-languages action, and the recent-languages
    // section header. Inserted at the ENUM TAIL, immediately before EnumCount,
    // so every pre-existing id keeps its numeric value and EnumCount absorbs
    // +7 (221 -> 228); the P5 "EnumCount - 9 == LanguageSearchNoMatch"
    // sentinel therefore becomes EnumCount - 16 (the pin-site list for the
    // Phase-3 test update lives in
    // docs/261122_0002_session_v01010-phased-fixes/i18n-report-p3.md).
    // The STRUCT slots take the seven positions right AFTER
    // keep_translated_part and right BEFORE language_search_auto_chip (the
    // AUTO chip closes the struct tail per the P9b-3 U5 pin, the same move
    // P9c-1b and Phase-2 made), so the enum order and the struct order differ
    // on purpose; the Get() switch is the mapping. Per-locale fill: Korean is
    // authored; every other designated table carries the English draft
    // verbatim (the deliberate machine-draft baseline of the 261119 policy).
    SettingsTabGeneral,       // "일반" / "General"
    SettingsTabEngines,       // "번역 엔진" / "Translation engines"
    SettingsTabLanguages,     // "언어" / "Languages"
    SettingsTabAdvanced,      // "고급" / "Advanced"
    OpenConfigFolder,         // "config.json 폴더 열기" / "Open config folder"
    ResetDeclaredLanguages,   // "선택 초기화(전체 지원)" / "Reset selection (support all)"
    RecentLanguagesHeader,    // "최근 사용 언어" / "Recent languages"


    // 261122_0002 (v0.10.10 phased fixes, Phase-3 i18n micro-pass): the
    // remaining user-visible English literals the Phase-3 units flagged for
    // this pass: the generic settings-menu label (MenuSettings, the
    // P3-C1 request), the settings hub's own caption + General/Advanced copy
    // (the P3-C3 request, 14 strings), and the cheat sheet's appended-gestures
    // appendix (the P3-C5 request, 4 strings). Inserted at the ENUM TAIL,
    // immediately before EnumCount, so every pre-existing id keeps its numeric
    // value and EnumCount absorbs +19 (228 -> 247); the P5 "EnumCount - 16 ==
    // LanguageSearchNoMatch" sentinel therefore becomes EnumCount - 35 (the
    // pin-site list for the Phase-3 test update lives in
    // docs/261122_0002_session_v01010-phased-fixes/i18n-report-p3-micropass.md).
    // The STRUCT slots take the nineteen positions right AFTER
    // recent_languages_header and right BEFORE language_search_auto_chip (the
    // AUTO chip closes the struct tail per the P9b-3 U5 pin, the same move
    // P9c-1b/Phase-2/Phase-3 made), so the enum order and the struct order
    // differ on purpose; the Get() switch is the mapping. Per-locale fill:
    // Korean is authored; every other designated table carries the English
    // draft verbatim (the deliberate machine-draft baseline of the 261119
    // policy).
    MenuSettings,                 // "환경설정" / "Settings"
    SettingsHubTitle,             // "설정" / "Settings"
    SettingsDragToTranslate,      // "드래그로 번역" / "Drag to translate"
    SettingsCloudFallback,        // "클라우드 대체 번역 허용" / "Allow cloud fallback"
    SettingsHotkeyToggle,         // "켜기/끄기 전환" / "Toggle on/off"
    SettingsHotkeyLang,           // "언어 순환" / "Cycle language"
    SettingsHotkeyMode,           // "자동 전송 켜기/끄기" / "Toggle auto-send"
    SettingsHotkeySelection,      // "선택한 텍스트 번역" / "Translate selection"
    SettingsDiagLogEnabled,       // "진단 로그" / "Diagnostic log"
    SettingsDiagLogContent,       // "사용자 콘텐츠 기록 (입력한 텍스트, 창 제목)" / "Log user content (typed text, window titles)"
    SettingsDiagContentWarning,   // "문제 해결 시에만 사용하세요. 이때 로그에는 입력한 내용과 창 제목이 포함될 수 있습니다." / "Only for troubleshooting: the log can then contain what you type and the titles of your windows."
    SettingsTemperature,          // "Temperature" / "Temperature"
    SettingsTopP,                 // "Top-p" / "Top-p"
    SettingsTopK,                 // "Top-k" / "Top-k"
    SettingsRepetitionPenalty,    // "반복 패널티" / "Repetition penalty"
    CheatSheetMoreGestures,       // "추가 제스처:" / "More gestures:"
    CheatSheetSelectionTranslate, // "선택한 텍스트 번역" / "Translate the selected text"
    CheatSheetDoubleCtrlC,        // "선택한 텍스트를 복사(Ctrl+C)하면 즉시 번역 툴팁" / "Copy selected text (Ctrl+C) to see its translation"
    CheatSheetEscCancel,          // "번역 취소 / 카드 닫기" / "Cancel the translation / close the card"

    // 261123_0001 (v0.10.10 rebuild-2 follow-ups, Bug A): the user-model
    // load-failure tooltip hint, shown instead of reopening the GGUF manager
    // when a repeated user-model load fails (session one-shot per the
    // load-failure class). Inserted at the ENUM TAIL, immediately before
    // EnumCount, so every pre-existing id keeps its numeric value and
    // EnumCount absorbs +1 (247 -> 248); the P5 "EnumCount - 35 ==
    // LanguageSearchNoMatch" sentinel therefore becomes EnumCount - 36 (the
    // pin-site list for the test update lives in
    // docs/261123_0001_session_gguf-missing-defaults-followup/). The STRUCT
    // slot takes the position right AFTER cheat_sheet_esc_cancel and right
    // BEFORE language_search_auto_chip (the AUTO chip closes the struct tail
    // per the P9b-3 U5 pin, the same move every tail pass made), so the enum
    // order and the struct order differ on purpose; the Get() switch is the
    // mapping. Per-locale fill: Korean is authored; every other designated
    // table carries the English draft verbatim (the deliberate machine-draft
    // baseline of the 261119 policy).
    UserModelLoadFailedHint,      // "사용자 모델을 불러오지 못했습니다. 모델 관리에서 파일과 호환성을 확인하세요." / "Could not load the user model. Check the file and compatibility in Model Manager."

    // 261123_0001 Unit-C (local context pilot, the settings-hub checkbox):
    // translate the current sentence together with the previous-sentence
    // context (local engine conversational mode). Inserted at the ENUM TAIL,
    // immediately before EnumCount, so every pre-existing id keeps its numeric
    // value and EnumCount absorbs +1 (248 -> 249); the P5 "EnumCount - 36 ==
    // LanguageSearchNoMatch" sentinel therefore became EnumCount - 37 (the
    // pin-site list for the test update lives in
    // docs/261123_0001_session_gguf-missing-defaults-followup/). The STRUCT
    // slot takes the position right AFTER user_model_load_failed_hint and
    // right BEFORE language_search_auto_chip (the AUTO chip closes the struct
    // tail per the P9b-3 U5 pin, the same move every tail pass made), so the
    // enum order and the struct order differ on purpose; the Get() switch is
    // the mapping. Per-locale fill: Korean is authored; every other designated
    // table carries the English draft verbatim (the deliberate machine-draft
    // baseline of the 261119 policy).
    SettingsLocalContext,      // "이전 문장 문맥과 함께 번역" / "Translate with previous-sentence context"

    // 261124_0001 (model-load-failed error message, design §2.3 C6/C7): the
    // strict-failure modal for a model file that EXISTS but this engine
    // version refused to load (the CEO "지원하지 않는 너무 최신 모델" case).
    // Inserted at the ENUM TAIL, immediately before EnumCount, so every
    // pre-existing id keeps its numeric value and EnumCount absorbs +2
    // (249 -> 251); the P5 sentinel therefore became EnumCount - 39 (the same
    // pin-update pass as every tail append). The STRUCT slots take the
    // position right AFTER settings_local_context and right BEFORE
    // language_search_auto_chip (the AUTO chip stays the struct-tail closer
    // per the P9b-3 U5 pin), so the enum order and the struct order differ on
    // purpose; the Get() switch is the mapping. Per-locale fill: Korean is
    // authored; every other designated table and the English positional table
    // carry the English draft verbatim (the 261119 policy).
    ModelLoadFailedTitle,      // "모델을 불러올 수 없습니다" / "This model could not be loaded"
    ModelLoadFailedBody,       // "설치된 모델 파일을 현재 엔진 버전에서 읽을 수 없습니다..." / "Your engine version cannot read this model file. Update Emebala Chat and try again, or choose a different model."

    // 261128_0001 (v0.10.11 sampling-i18n): the settings-hub sampling /
    // hotkey-capture / active-engine copy + the OpenAI temperature-control
    // copy for the OpenAI settings dialog (18 ids). Inserted at the ENUM TAIL,
    // immediately before EnumCount, so every pre-existing id keeps its numeric
    // value and EnumCount absorbs +18 (251 -> 269); the P5
    // "EnumCount - 39 == LanguageSearchNoMatch" sentinel became EnumCount - 57
    // with this block, - 58 with the fix-r1 header id, and reads
    // EnumCount - 62 since the 4 fix-r1-remaining ids (EnumCount - 63 since the
    // 261128_0001 final-completion save-failure id; the pin-update pass is
    // listed in
    // docs/261128_0001_session_sampling-ui-ux-v01011/coder-report-sampling-i18n.md).
    // The STRUCT slots take the positions right AFTER model_load_failed_body
    // and right BEFORE language_search_auto_chip (the AUTO chip stays the
    // struct-tail closer per the P9b-3 U5 pin), so the enum order and the
    // struct order differ on purpose; the Get() switch is the mapping.
    // Per-locale fill: Korean and English authored; the other 87 designated
    // tables carry the English draft verbatim (the documented 261119 policy).
    SettingsSamplingSection,           // "샘플링" / "Sampling"
    SettingsPresetAccurate,            // "정확·일관 (기본값)" / "Accurate (default)"
    SettingsPresetNatural,             // "자연 (Hy-MT 권장)" / "Natural (Hy-MT)"
    SettingsPresetCustom,              // "사용자 지정" / "Custom"
    SettingsPresetBalanced,            // "균형 (사용자 GGUF)" / "Balanced (user GGUF)"
    SettingsSamplingAppliesLocalGguf,  // "로컬/GGUF 엔진에 즉시 적용됩니다" / "Applies to local/GGUF engines right away"
    SettingsSamplingNotApplicableOpenAi, // "OpenAI 엔진에는 적용되지 않습니다 (temperature는 OpenAI 설정에서 지정)" / "Not applied on the OpenAI engine (set temperature in OpenAI settings)"
    SettingsSamplingNotApplicableGoogle, // "Google 엔진에는 적용되지 않습니다 (서버 기본값 사용)" / "Not applied on the Google engine (server default is used)"
    SettingsSamplingGreedyIgnored,     // "온도 0: top_p/top_k는 무시됩니다" / "Temperature 0: top_p/top_k are ignored"
    OpenAiSendTemperature,            // "온도 전송" / "Send temperature"
    OpenAiTemperatureAuto,            // "자동 (서버 기본값)" / "Auto (server default)"
    OpenAiTemperatureReasoningWarning, // "추론 모델(o1, gpt-5 등)은 온도 요청을 거부할 수 있습니다" / "Reasoning models (o1, gpt-5, …) may reject a temperature request"
    SettingsHotkeyCapturePrompt,      // "키 조합을 누른뒤 Enter · Esc 취소" / "Press a key combination, then Enter · Esc cancels"
    SettingsHotkeyCaptureSuccess,     // "단축키가 저장되었습니다" / "Hotkey saved"
    SettingsHotkeyCaptureInvalid,     // "수식어 뒤에 메인 키가 필요합니다" / "A main key is required after the modifiers"
    SettingsActiveEngine,             // "현재 엔진" / "Active engine"
    SettingsResetConfirmBody,         // "UI 언어, 번역 언어쌍, 드래그 고정, 테마가 기본값으로 재설정됩니다. 계속할까요?" / "UI language, translation pairs, drag pins, and theme will reset to defaults. Continue?"
    SettingsSamplingSyncFailed,       // "샘플링 설정을 엔진 정책 파일에 저장하지 못했습니다" / "Could not save the sampling settings to the engine policy file"

    // 261128_0001 fix-r1 (R1-14): the settings-hub hotkey SECTION header (the
    // short title kIdHotkeyHeader renders; the long capture prompt is the
    // hotkey EDIT's focus text, not a header).
    SettingsHotkeySectionHeader,  // "단축키" / "Hotkeys"

    // 261128_0001 fix-r1-remaining (R1-22 N2/N3 + R1-13): the two destructive
    // confirm bodies (declared-language reset / user-language delete) and the
    // hotkey re-apply failure pair (restore-success restart hint /
    // restore-failed error). MessageBox titles reuse AppName (the
    // reset-defaults confirm precedent). Appended at the enum tail like every
    // session's block, so every landed StringId keeps its value.
    ResetDeclaredConfirmBody,     // "선언한 지원 언어 목록이 초기화되어 전체 언어가 지원 대상으로 표시됩니다. 계속할까요?" / "The declared supported-language list will be reset, and all languages will be shown as supported. Continue?"
    UserLangDeleteConfirmBody,    // "선택한 언어를 내 언어 목록에서 삭제합니다. …" / "The selected language will be removed from My languages. …"
    HotkeyReapplyRestartHint,     // "단축키 변경이 즉시 적용되지 않아 이전 단축키가 계속 동작합니다. …" / "The hotkey change could not be applied immediately, so the previous hotkeys stay active. …"
    HotkeyReapplyFailedBody,      // "단축키를 다시 설치하지 못해 글로벌 단축키가 중단되었습니다. …" / "The global hotkeys could not be reinstalled and are currently unavailable. …"

    // 261128_0001 final-completion (R2-15 caption, the owner decision recorded
    // in coder-report-r3-residuals.md §6): the settings-hub config save-failure
    // caption, shown in the kIdSamplingStatus row when the apply's single
    // SaveToFile fails. It must NOT reuse SettingsSamplingSyncFailed (this
    // apply's policy sync SUCCEEDED - that would state a FALSE reason).
    // Appended at the enum tail, immediately before EnumCount, so every landed
    // StringId keeps its value and EnumCount absorbs +1 (274 -> 275); the P5
    // sentinel therefore becomes EnumCount - 63 (was - 62). The STRUCT slot
    // takes the position right AFTER hotkey_reapply_failed_body and right
    // BEFORE language_search_auto_chip (the AUTO chip stays the struct-tail
    // closer per the P9b-3 U5 pin), so the enum order and the struct order
    // differ on purpose; the Get() switch is the mapping. Per-locale fill:
    // Korean and English authored; the other 87 designated tables carry the
    // English draft verbatim (the documented 261119 policy).
    SettingsSaveFailed,           // "일부 설정은 저장되지 않았으며, 일부 변경은 현재 실행에 적용되어 있을 수 있습니다" / "Some settings were not saved, and some changes may already be active in the current run"

    // 261129_0200 (Proposal B unit 4, settings_ui_review v3 S5/S7): the
    // settings-hub copy the v3 review found missing. Three ids, all appended at
    // the enum tail immediately before EnumCount so every landed StringId keeps
    // its numeric value and EnumCount absorbs +3 (275 -> 278); the P5 sentinel
    // therefore becomes EnumCount - 66 (was - 63).
    //
    // S5: kIdResetScopeLabel used to reuse SettingsResetConfirmBody - the
    // MODAL confirmation question - as a permanent, always-visible label, so
    // the danger zone read "... 계속할까요?" with nothing to answer. This id is
    // the non-question DESCRIPTION of the same scope; SettingsResetConfirmBody
    // stays untouched and keeps serving main.cpp's MessageBoxW confirm gate
    // (261128_main_runtime_tests.inc pins that usage).
    //
    // S7: kIdUserLangManage reused UserLangsGroup ("내 언어") - the same caption
    // as the section header right above it - and RefreshDerivedLabels left
    // kIdUserLangSummary EMPTY when no language was registered, so the section
    // showed a heading with nothing under it. SettingsUserLangManage is the
    // distinct action caption; SettingsUserLangEmpty is the empty-state hint.
    // ComposeUserLanguageSummary({}) stays "" (the p3_c3 pure pin) - the empty
    // hint is a WINDOW-layer decision, applied by RefreshDerivedLabels.
    //
    // STRUCT slots take the positions right AFTER settings_save_failed and
    // right BEFORE language_search_auto_chip (the AUTO chip stays the
    // struct-tail closer per the P9b-3 U5 pin), so the enum order and the
    // struct order differ on purpose; the Get() switch is the mapping.
    // Per-locale fill: Korean and English authored; the other 87 designated
    // tables carry the English draft verbatim (the documented 261119 policy).
    SettingsResetScope,           // "UI 언어, 번역 언어쌍, 드래그 고정, 테마가 기본값으로 재설정됩니다" / "Resets the UI language, translation pairs, drag pins, and theme to their defaults"
    SettingsUserLangEmpty,        // "등록된 언어가 없습니다. \"내 언어 추가…\"로 언어를 등록하세요" / "No languages added yet. Use \"Add my language…\" to add one"
    SettingsUserLangManage,       // "내 언어 관리…" / "Manage my languages…"

    // 261203_0001 MT3 phase 5b (U5b-i18n): the legacy-upgrade consent pair for
    // the on-demand model download dialog. When the shared store still holds
    // the legacy Hy-MT2 bundled file and the canonical Hy-MT3 file is absent,
    // the EXISTING offer dialog must ask the replacement question (old name ->
    // new name) instead of the "not installed" consent — DoD 2. Decline keeps
    // the legacy model and the legacy wording paths stay untouched.
    // ModelDlUpgradeBody's {o}/{n} are the legacy and canonical model stems
    // (Hy-MT2-1.8B-Q8_0 / Hy-MT3-1.8B-Q8_0, extension stripped) and {s} is
    // the human size from update-checker FormatSizeMb (the same ~1820 MB /
    // ~1.91 GB payload the no-model flow shows).
    // ModelDlUpgradeNote takes the dialog's privacy-line slot and adds the
    // Apache-2.0 license note plus the network disclosure; ModelDlPrivacy's
    // no-model wording is retained verbatim (DoD 2: valid-MT3/no-model flows
    // keep their existing copy).
    // Appended at the enum tail, immediately before EnumCount, so every landed
    // StringId keeps its value; the P5 sentinel arithmetic is documented at
    // the tail block below (the single authoritative note).
    // STRUCT slots take the positions right AFTER settings_user_lang_manage
    // and right BEFORE language_search_auto_chip (the AUTO chip stays the
    // struct-tail closer per the P9b-3 U5 pin), so the enum order and the
    // struct order differ on purpose; the Get() switch is the mapping.
    // Per-locale fill: Korean and English authored; the other 87 designated
    // tables carry the English draft verbatim (the documented 261119 policy).
    ModelDlUpgradeBody,   // "설치된 내장 모델 {o}을(를) {n}(으)로 교체하시겠습니까? (네트워크 다운로드 약 {s})" / "Replace the installed built-in model {o} with {n}? (about {s} network download)"
    ModelDlUpgradeNote,   // "다운로드 시 huggingface.co에 연결됩니다. Hy-MT3는 Apache-2.0 라이선스로 제공됩니다." / "Downloading connects to huggingface.co. Hy-MT3 is provided under the Apache-2.0 license."

    // 261203_0001 SP-3a: dedicated system-prompt editor. Appended so every
    // landed StringId keeps its value. KO/EN authored, other locales use the
    // documented English draft. {source}/{target} are prompt placeholders and
    // must remain verbatim in the hint.
    SystemPromptEditorTitle,
    SystemPromptEditorAction,
    SystemPromptScopeLabel,
    SystemPromptScopeCommon,
    SystemPromptScopeOpenAi,
    SystemPromptScopeLocal,
    SystemPromptScopeUserGguf,
    SystemPromptModeLabel,
    SystemPromptModeInherit,
    SystemPromptModeCustom,
    SystemPromptModeEmpty,
    SystemPromptModeBuiltin,
    // 261229 deliberate mid-enum insert (breaks the append-at-tail convention
    // for the first time): kept beside the mode-label family it belongs to.
    // Every cross-id pin is relative, so the +1 shift of the 178 later ids
    // breaks nothing — absolute ordinal pins would be wrong here by design.
    SystemPromptLoadDefault,
    SystemPromptTextLabel,
    SystemPromptPlaceholderHint,
    SystemPromptPlaintextWarning,
    SystemPromptCounter,
    SystemPromptReset,
    SystemPromptApply,
    SystemPromptEffective,
    SystemPromptTooLong,
    SystemPromptSaved,
    SystemPromptSaveFailed,
    SystemPromptLoadTruncated,
    // 261204 SP1-09 (fix-list-sp-round1.md, k3d1/glm security disclosure): the
    // once-per-session legacy/no-capability host notice body, shown beside the
    // existing SystemPromptEditorTitle on the tooltip hint seam
    // (main.cpp MaybeWarnLocalSystemPromptUnsupported). Appended at the enum
    // tail immediately before EnumCount so every landed StringId keeps its
    // numeric value and EnumCount absorbs +1 (303 -> 304); the P5 sentinel
    // moves from EnumCount - 92 to EnumCount - 93. The STRUCT slot is a trailing default in src/i18n.cpp
    // ahead of language_search_auto_chip (the AUTO chip stays the struct-tail
    // closer per the P9b-3 U5 pin); the enum order and the struct order differ
    // on purpose, same as P9c-1b/Phase-2/Phase-3, and the Get() switch is the
    // mapping. Per-locale fill: Korean and English authored; the other
    // locales take the English trailing default (the SP-3a pattern).
    SystemPromptHostUnsupported,

    // 261205_0002 (designer heart-links, CEO request): the compact KO/EN
    // support-link text carried by the new heart button — the settings hub
    // footer caption (left of [확인]/OK) and the About-card heart pill's
    // hover tooltip. The word 'donation' (and its Korean equivalent) is
    // deliberately absent; the copy names support only. Appended at the enum
    // tail immediately before EnumCount so every landed StringId keeps its
    // numeric value and EnumCount absorbs +1 (304 -> 305; the P5 sentinel
    // moves from EnumCount - 93 to EnumCount - 94).
    // The STRUCT slot is a trailing default in src/i18n.cpp ahead of
    // language_search_auto_chip (the AUTO chip stays the struct-tail closer
    // per the P9b-3 U5 pin); the enum order and the struct order differ on
    // purpose, same as SP1-09, and the Get() switch is the mapping.
    // Per-locale fill: Korean and English authored; the other locales take
    // the English trailing default (the SP-3a pattern) so the EnumCount
    // completeness matrix stays non-empty everywhere.
    SupportEmebalaLink,

    // 261205_0002 (Option A S4/S7 hub system-prompt editor v2): the first-open
    // truth panels (built-in default / currently effective), the per-scope
    // dynamic built-in caption, the Inherit chain hint, the Invalid short/long
    // pair, the fold notice, the Google non-applicability line, the shared
    // three-slot preset bank UI, and the Advanced-tab status summary.
    // Appended at the enum tail immediately before EnumCount so every landed
    // StringId keeps its numeric value and EnumCount absorbs +27 (305 -> 332;
    // the P5 sentinel moves from EnumCount - 94 to EnumCount - 121). The STRUCT slots are trailing defaults in src/i18n.cpp
    // ahead of language_search_auto_chip (the AUTO chip stays the struct-tail
    // closer per the P9b-3 U5 pin); the enum order and the struct order differ
    // on purpose, same as SupportEmebalaLink, and the Get() switch is the
    // mapping. Per-locale fill: Korean and English authored; the other locales
    // take the English trailing default (the SP-3a pattern) so the EnumCount
    // completeness matrix stays non-empty everywhere. {n}/{i} are the runtime
    // token convention; {s} is the caller-composed summary slot.
    SystemPromptBuiltinPanelLabel,
    SystemPromptEffectivePanelLabel,
    SystemPromptBuiltinNoSystem,
    SystemPromptNoSystemShort,
    SystemPromptWinnerProfile,
    SystemPromptUnsavedDraft,
    SystemPromptGoogleNotApplicable,
    SystemPromptModeBuiltinNoSystem,
    SystemPromptInheritHint,
    SystemPromptInvalidHint,
    SystemPromptInvalidShort,
    SystemPromptFoldedEmpty,
    SystemPromptPresetLabel,
    SystemPromptPresetLoad,
    SystemPromptPresetSave,
    SystemPromptPresetClear,
    SystemPromptPresetEmpty,
    SystemPromptPresetInspectHead,
    SystemPromptPresetLoadedFrom,
    SystemPromptPresetModifiedFrom,
    SystemPromptPresetProvenanceNone,
    SystemPromptPresetOverwriteConfirm,
    SystemPromptPresetSaveFailed,
    SystemPromptPresetSaved,
    SystemPromptPresetCleared,
    SystemPromptStatusSummary,
    SystemPromptPresetDefaultName,

    // 261205_0002 S6 (Option A model identity): the served-model line's
    // unavailable label. The hub / system-prompt editor model line shows the
    // exact served stem (Hy-MT3-1.8B-Q8_0 / Hy-MT2-1.8B-Q8_0 / the user GGUF
    // stem) when a model is installed, and THIS label when the authoritative
    // resolver reports Absent - never a hardcoded generation name.
    // Appended at the enum tail immediately before EnumCount so every landed
    // StringId keeps its numeric value and EnumCount absorbs +1 (332 -> 333;
    // the P5 sentinel moves from EnumCount - 120 to EnumCount - 121). The STRUCT slot is a trailing default in src/i18n.cpp
    // ahead of language_search_auto_chip (the AUTO chip stays the struct-tail
    // closer per the P9b-3 U5 pin); the enum order and the struct order differ
    // on purpose, same as SupportEmebalaLink, and the Get() switch is the
    // mapping. Per-locale fill: Korean and English authored; the other locales
    // take the English trailing default (the SP-3a pattern).
    LocalModelUnavailable,

    // 261206_0001 (Wave 1C, local model version & system-prompt UI v3):
    // neutral local-model identity labels (unknown status / family-only) +
    // 2-tab system-prompt editor labels, shared single-selector preset bank
    // buttons/hints, per-mode hints, built-in schematic/official-reference
    // panels, User GGUF template caveat, and modal Close button.
    // Appended at the enum tail immediately before EnumCount so every landed
    // StringId keeps its numeric value and EnumCount absorbs +20 (333 -> 353;
    // the P5 sentinel moves from EnumCount - 121 to EnumCount - 141). The
    // STRUCT slots are trailing defaults in src/i18n.cpp ahead of
    // language_search_auto_chip (the AUTO chip stays the struct-tail closer
    // per the P9b-3 U5 pin); the enum order and the struct order differ on
    // purpose and the Get() switch is the mapping. Per-locale fill: Korean and
    // English authored; the other 87 designated locales take the English
    // trailing defaults.
    LocalModelStatusUnknown,
    LocalModelFamilyOnly,
    SystemPromptTabEdit,
    SystemPromptTabStatus,
    SystemPromptPresetSlotLabel,
    SystemPromptPresetLoadBtn,
    SystemPromptPresetSaveBtn,
    SystemPromptPresetClearBtn,
    SystemPromptPresetUnnamed,
    SystemPromptPresetHint,
    SystemPromptModeHintInherit,
    SystemPromptModeHintCustom,
    SystemPromptModeHintEmpty,
    SystemPromptModeHintBuiltin,
    SystemPromptModeHintInvalid,
    SystemPromptPanelSchematicLabel,
    SystemPromptSchematicTag,
    SystemPromptOfficialRefHeader,
    SystemPromptUserGgufNoTemplate,
    SystemPromptCloseBtn,

    // 261226_0001 Wave 0.2 Unit C (v0.10.14 P0 flagship polish, blueprint
    // §7.1-2..5): the 8 new user-facing strings - Smart-Bypass pulse micro-
    // reasons (3), the tooltip provenance chip's local tag, the Shift+click
    // bilingual-copy hint, the first-run "Try it here" sandbox title +
    // prompt, and the OpenAI HTTP-400 parameter-strip hint. Appended at the
    // enum tail immediately before EnumCount so every landed StringId keeps
    // its numeric value and EnumCount absorbs +8 (353 -> 361; the P5
    // sentinel moves from EnumCount - 141 to EnumCount - 149). The STRUCT
    // slots are trailing defaults in src/i18n.cpp ahead of
    // language_search_auto_chip (the AUTO chip stays the struct-tail closer
    // per the P9b-3 U5 pin); Korean and English are authored, the other 87
    // designated tables take the English trailing defaults.
    BypassPulseAlreadyTarget,
    BypassPulseLinkNumber,
    BypassPulseScriptMismatch,
    TooltipChipLocal,
    TooltipBilingualCopyHint,
    SandboxTitle,
    SandboxPlaceholder,
    OpenAiParamStrippedHint,

    // 261226_0001 Wave 1 follow-up Unit D2: the two new hub tab captions and
    // the tray's Auto engine row. Appended at the enum tail so every landed
    // StringId keeps its numeric value and EnumCount absorbs +3 (361 -> 364;
    // the P5 sentinel moves from EnumCount - 149 to EnumCount - 152). The
    // STRUCT slots are trailing defaults in src/i18n.cpp ahead of
    // language_search_auto_chip, which stays the struct-tail closer. Korean
    // and English are authored; the other 87 tables take the English defaults.
    HubTabFeatures,
    HubTabAccount,
    TrayEngineAuto,

    // 261226_0001 Wave 2 Unit E (v0.10.14 blueprint §2.7): the 24 Explain
    // StringIds - the settings toggle label, the two drag-bar hover tooltips,
    // the popover chrome (title / source heading / loading / simpler /
    // detailed / view-translation / cancel / cancelled / failed), the honest
    // capability + fallback + consent + privacy + secret-warning copy, the
    // restricted-markdown mode pills, and the 4,000-unit truncation /
    // user-GGUF caveat strips. Appended at the enum tail immediately before
    // EnumCount so every landed StringId keeps its numeric value and EnumCount
    // absorbs +24 (364 -> 388; the P5 sentinel moves from EnumCount - 152 to
    // EnumCount - 176). The STRUCT slots are trailing defaults in src/i18n.cpp
    // ahead of language_search_auto_chip (the AUTO chip stays the struct-tail
    // closer); Korean and English are authored, the other 87 designated tables
    // take the English trailing defaults.
    SettingsExplainOnDrag,
    DragActionTranslate,
    DragActionExplain,
    ExplainTitle,
    ExplainSourceSection,
    ExplainLoading,
    ExplainSimpler,
    ExplainDetailed,
    ExplainViewTranslation,
    ExplainCancel,
    ExplainCancelled,
    ExplainFailed,
    ExplainNotSupportedEngine,
    ExplainConfigureOpenAi,
    ExplainUseOpenAiOnce,
    ExplainUserGgufCaveat,
    ExplainInputTruncated,
    ExplainNothingToExplain,
    ExplainPrivacyCloudNotice,
    ExplainCloudConsentPrompt,
    ExplainSecretWarning,
    ExplainModePlain,
    ExplainModeSummary,
    ExplainModeContext,

    // 261226_0001 Wave 3 Unit F (T3-Auth, blueprint §3): the 29 Account &
    // Gmail-login StringIds — the Hub Tab 4 account section (disabled card /
    // signed-in line / sign-in+sign-out entries / Reader helper notice), the
    // four-mode auth dialog chrome and form, and the user-facing auth error /
    // status lines. Appended at the enum tail immediately before EnumCount so
    // every landed StringId keeps its numeric value and EnumCount absorbs
    // +29 (388 -> 417; the P5 sentinel moves from EnumCount - 176 to
    // EnumCount - 205). The STRUCT slots are trailing defaults in src/i18n.cpp
    // ahead of language_search_auto_chip (the AUTO chip stays the struct-tail
    // closer); Korean and English are authored, the other 87 designated tables
    // take the English trailing defaults. The flag OFF state uses
    // AccountAuthDisabled (never a hard-coded English sentence).
    AccountAuthDisabled,
    AccountSignedIn,
    AccountSignInBtn,
    AccountSignOutBtn,
    AccountReaderNotice,
    AuthDialogTitle,
    AuthModeSignIn,
    AuthModeCreate,
    AuthModeForgot,
    AuthWaitingGoogle,
    AuthEmailLabel,
    AuthPasswordLabel,
    AuthShowPassword,
    AuthCodeCounter,
    AuthAgeAttest,
    AuthTermsAccepted,
    AuthPrivacyAccepted,
    AuthPasswordRule,
    AuthGoogleBtn,
    AuthSubmitBtn,
    AuthCheckEmail,
    AuthErrCredentials,
    AuthErrEmailInUse,
    AuthErrRateLimited,
    AuthErrNetwork,
    AuthErrConsentRequired,
    AuthErrLinkRequired,
    AuthErrLocked,
    AuthErrGeneric,
    // 6-seat remediation #9: the password-reset success line names the
    // 30-minute link validity (the ONE new StringId of this remediation;
    // EnumCount 417 -> 418, sentinel -205 -> -206).
    AuthResetSentExpiry,

    // 261226_0001 Wave 4a Unit G (T4a telemetry, blueprint §4.5 + decisions.md
    // 2026-12-26 D1): the 17 telemetry StringIds - the one-time neutral
    // consent modal (title / body / preview link / source link / privacy link
    // / equal-weight buttons / legal disclosure / fine print), the Hub Tab 4
    // section (header / share + don't-share radios / description / preview
    // button / last-sent never + date rows), and the preview dialog title.
    // Appended at the enum tail immediately before EnumCount so every landed
    // StringId keeps its numeric value and EnumCount absorbs +17 (418 -> 435;
    // the P5 sentinel moves from EnumCount - 206 to EnumCount - 223). The
    // STRUCT slots are trailing defaults in src/i18n.cpp ahead of
    // language_search_auto_chip (the AUTO chip stays the struct-tail closer);
    // Korean and English are authored, the other 87 designated tables take
    // the English trailing defaults. {d} is the runtime UTC-date token.
    TelemetryConsentTitle,
    TelemetryConsentBody,
    TelemetryConsentPreviewLink,
    TelemetryConsentSourceLink,
    TelemetryConsentPrivacyLink,
    TelemetryConsentAccept,
    TelemetryConsentDecline,
    TelemetryConsentLegal,
    TelemetryConsentFinePrint,
    TelemetrySection,
    TelemetryShareLabel,
    TelemetryDontShareLabel,
    TelemetryDescription,
    TelemetryPreviewButton,
    TelemetryLastSentNever,
    TelemetryLastSentDate,
    TelemetryPreviewTitle,

    // 261226_0001 FIX-1 F1 (v0.10.14 fix unit): the supporter trial-login
    // notice card in the auth dialog's Sign In mode - the card title and the
    // two-line credential body ("ID: {id}" / "PW: {pw}"; the tokens are
    // substituted at runtime from account_constants.hpp, Reader parity -
    // lib/core/constants/account_server.dart). Appended at the enum tail
    // immediately before EnumCount so every landed StringId keeps its numeric
    // value and EnumCount absorbs +2 (435 -> 437; the P5 sentinel moves from
    // EnumCount - 223 to EnumCount - 225). The STRUCT slots are trailing
    // defaults in src/i18n.cpp ahead of language_search_auto_chip (the AUTO
    // chip stays the struct-tail closer); Korean and English are authored,
    // the other 87 designated tables take the English trailing defaults.
    SupporterNoticeTitle,
    SupporterNoticeBody,

    // 261226_0001 F8 (v0.10.14 fix unit): the OpenAI settings window's section
    // map — one title per section (Connection / Translate model / Explain
    // model / Parameters) plus the Explain model's note row. Appended at the
    // enum tail immediately before EnumCount so every landed StringId keeps its
    // numeric value and EnumCount absorbs +7 (437 -> 444; the P5 sentinel moves
    // from EnumCount - 225 to EnumCount - 232). The STRUCT slots are trailing
    // defaults in src/i18n.cpp ahead of language_search_auto_chip (the AUTO chip
    // stays the struct-tail closer); Korean and English are authored, the other
    // 87 designated tables take the English trailing defaults.
    OpenAiSectionConnection,     // "연결" / "Connection"
    OpenAiSectionTranslateModel, // "번역 모델" / "Translate model"
    OpenAiSectionExplainModel,   // "설명 모델" / "Explain model"
    OpenAiExplainModelLabel,     // the row label ("설명 모델" / "Explain model")
    OpenAiExplainModelSameAsTranslate, // the combo cue ("번역 모델과 동일")
    OpenAiExplainModelHint,      // empty = same model; Explain never uses Google/built-in
    OpenAiSectionParameters,     // "매개변수" / "Parameters"

    // 261226_0001 F4: two-family prompt editor. Appended so landed ids stay
    // stable; EnumCount 444 -> 465 and the P5 sentinel becomes EnumCount - 253.
    PromptFamilyTranslation,
    PromptFamilyExplain,
    PromptPurposeTranslation,
    PromptPurposeExplain,
    PromptLadderHeading,
    PromptSourceLine,
    PromptExplainBanner,
    PromptExplainOneLiner,
    PromptExplainBuiltinPreview,
    PromptExplainCustomHint,
    PromptInspectAll,
    PromptScopeCommonShort,
    PromptScopeOpenAiShort,
    PromptScopeLocalShort,
    PromptScopeUserGgufShort,
    PromptScopeProfileShort,
    PromptScopeCommonLine,
    PromptScopeOpenAiLine,
    PromptScopeLocalLine,
    PromptScopeUserGgufLine,
    PromptScopeProfileLine,

    // 261226_0001 fix5b (v0.10.14): the About card's tutorial-rewatch row —
    // the visible label plus its hover-hint. Appended at the enum tail
    // immediately before EnumCount so every landed StringId keeps its numeric
    // value and EnumCount absorbs +2 (465 -> 467; the P5 sentinel moves from
    // EnumCount - 253 to EnumCount - 255). The STRUCT slots are trailing
    // defaults in src/i18n.cpp ahead of language_search_auto_chip (the AUTO
    // chip stays the struct-tail closer); Korean and English are authored,
    // the other 87 designated tables take the English trailing defaults.
    AboutTutorialRow,     // "인터랙티브 시작 튜토리얼 다시 보기" / "Replay the interactive tutorial"
    AboutTutorialRowHint, // "글자 없이, 애니메이션으로 배우는 36초" / "A 36-second, wordless animated tour"

    // 261227 5B (v0.10.14 Wave 5, audit §2.3 P2-12): the 3 remaining
    // hardcoded non-StringId labels - the About card's account row caption
    // and the settings hub's Explain hotkey / OpenAI-fallback captions.
    // Appended at the enum tail immediately before EnumCount so every landed
    // StringId keeps its numeric value and EnumCount absorbs +3 (467 -> 470;
    // the P5 sentinel moves from EnumCount - 255 to EnumCount - 258). The
    // STRUCT slots are trailing defaults in src/i18n.cpp ahead of
    // language_search_auto_chip (the AUTO chip stays the struct-tail closer);
    // Korean and English are authored, the other 87 designated tables take
    // the English trailing defaults.
    AboutFreeAccountSync,      // "무료 계정 · 동기화" / "Free account · Sync"
    HubExplainFallbackCaption, // "OpenAI 폴백 허용" / "Allow OpenAI fallback"
    HubExplainHotkeyCaption,   // "선택한 텍스트 설명" / "Explain selection"

    // 261229_0003 B U8 (Option B UX wave, design consult §B/§D): the 10 ids
    // the follow-up prompt-provenance, mode-readout, image-explain and drag
    // mode units render. Appended at the enum tail immediately before
    // EnumCount so every landed StringId keeps its numeric value and
    // EnumCount absorbs +10 (471 -> 481; the P5 sentinel moves from
    // EnumCount - 259 to EnumCount - 269). The STRUCT slots are trailing
    // defaults in src/i18n.cpp ahead of language_search_auto_chip (the AUTO
    // chip stays the struct-tail closer); Korean and English are authored,
    // the other 87 designated tables take the English trailing defaults.
    // PromptProvenanceLine carries two runtime tokens, {scope} and {mode}
    // (the named-token idiom {s}/{n}/{d}/{id} already uses).
    PromptProvenanceLine,      // "현재 전송 텍스트 · 출처: {scope} ({mode})"
    PromptEditAsCustom,        // "Custom으로 편집" / "Edit as Custom"
    SystemPromptModeInheritClear, // "상속(기본)" / "Inherit (default)" (the old Apply label stays)
    ExplainImageOfferTitle,    // "이 이미지를 설명할까요?" / "Explain this image?"
    ExplainImageOfferPrivacy,  // confirm-only send + never logged
    ExplainImageConfirm,       // "이미지 설명" / "Explain image"
    ExplainImageMirrorLabel,   // "(이미지)" / "(image)"
    ExplainNeedsVisionModel,   // "이미지 설명에는 vision 모델이 필요합니다"
    ExplainNeedsVisionAction,  // "설명 모델 설정 열기" / "Open explain model settings"
    DragModeImageExplain,      // "이미지 설명" / "Image explain"

    // 261229_0003 R1 (Option B review fix 3): the explicit empty-state line
    // for an editor whose payload carries NO system prompt (Explain Empty,
    // translation Empty). Appended at the ENUM TAIL immediately before
    // EnumCount so every landed StringId keeps its numeric value and
    // EnumCount absorbs +1 (481 -> 482; the P5 sentinel moves from
    // EnumCount - 269 to EnumCount - 270). The STRUCT slot is a trailing
    // default in src/i18n.cpp ahead of language_search_auto_chip (the AUTO
    // chip stays the struct-tail closer); Korean and English are authored,
    // the other 87 designated tables take the English trailing defaults.
    PromptEmptyNotice,         // "전송되는 시스템 프롬프트가 없습니다" / "No system prompt is sent"

    // 261230 (screen-region explain fallback): the consent card text for a
    // drag rect captured from the SCREEN (the viewer copied nothing, so the
    // pixels came from BitBlt instead of the clipboard). ONE id carries the
    // title line, '\n', then the body line; the popover splits on the first
    // newline. Appended at the ENUM TAIL so every landed id keeps its value
    // (EnumCount 482 -> 483; the P5 sentinel moves from EnumCount - 270 to
    // EnumCount - 271).
    ExplainScreenImageOffer,   // "화면 영역 이미지 설명\n선택한 화면 영역의 이미지를 설명 모델로 전송합니다. 계속할까요?"

    // 261230 (account differentiation): the four account-gate strings — the
    // hub portal button, its failure status line, the gated-feature hint and
    // the signed-out shared-support-account guidance. Appended at the ENUM
    // TAIL so every landed StringId keeps its value (EnumCount 483 -> 487;
    // the P5 sentinel moves from EnumCount - 271 to EnumCount - 275). The
    // STRUCT slots are trailing defaults in src/i18n.cpp ahead of
    // language_search_auto_chip (the AUTO chip stays the struct-tail
    // closer); Korean and English are authored, the other 87 designated
    // tables take the English trailing defaults.
    AccountPortalBtn,           // "계정 관리 페이지…" / "Manage account page…"
    AccountPortalOpenFailed,    // "계정 페이지를 열지 못했습니다…" / "Could not open the account page…"
    FeatureLoginRequiredHint,   // "로그인하면 사용할 수 있습니다." / "Sign in to use this feature."
    AccountSupporterTabHint,    // shared support account (ID/PW) guidance

    // 261230 (vision trust): the "could not verify vision support" trust
    // confirm card for an image explain run whose vision probe returned
    // Unknown (transport failure, non-2xx, unparseable catalog, or the model
    // absent from the catalog). Wording never claims the model lacks vision;
    // the decline path reuses ExplainNeedsVisionModel. Appended at the ENUM
    // TAIL so every landed StringId keeps its value (EnumCount 487 -> 490; the
    // P5 sentinel moves from EnumCount - 275 to EnumCount - 278). The STRUCT
    // slots are trailing defaults in src/i18n.cpp ahead of
    // language_search_auto_chip (the AUTO chip stays the struct-tail closer);
    // Korean and English are authored, the other 87 designated tables take
    // the English trailing defaults.
    ExplainVisionUnknownTitle, // "비전 지원 여부를 확인하지 못했습니다" / "Could not verify vision support"
    ExplainVisionUnknownBody,  // "이 모델의 비전(이미지) 지원 여부를 확인하지 못했습니다. 이 모델을 비전 모델로 신뢰하고 이미지를 전송할까요?" / EN equivalent
    ExplainVisionUnknownTrust, // "비전 모델로 신뢰" / "Trust as vision model"

    // 261230 (prompt reference substitution): the hub prompt editor's Local
    // reference note (why a no-system-prompt engine still sends an official
    // instruction, inside the USER message) and the display slot that
    // replaces the raw {source_text} placeholder in that reference. Appended
    // at the ENUM TAIL so every landed StringId keeps its value (EnumCount
    // 490 -> 492; the P5 sentinel moves from EnumCount - 278 to EnumCount -
    // 280). The STRUCT slots are trailing defaults in src/i18n.cpp ahead of
    // language_search_auto_chip (the AUTO chip stays the struct-tail closer);
    // Korean and English are authored, the other 87 designated tables take
    // the English trailing defaults.
    SystemPromptLocalReferenceNote, // "이 엔진에는 시스템 역할 슬롯이 없습니다. ..." / "This engine has no system-role slot. ..." (261231 A6)
    PromptReferenceSourceSlot,      // "〈번역할 텍스트〉" / "<text to translate>"

    // 261231 (CEO F5, image translate): the 4th explain mode-pill label. Only
    // rendered for an image run on the OpenAI-compatible route (the popover
    // gates it), so no other surface names it. Appended at the ENUM TAIL so
    // every landed StringId keeps its value (EnumCount 492 -> 493; the P5
    // sentinel moves from EnumCount - 280 to EnumCount - 281). The STRUCT slot
    // is a trailing default in src/i18n.cpp ahead of language_search_auto_chip
    // (the AUTO chip stays the struct-tail closer); Korean and English are
    // authored, the other 87 designated tables take the English trailing
    // default.
    ExplainImageTranslate,          // "이미지 번역" / "Image translate"

    // R6 Phase 5: sentinel for the table-completeness unit test
    // (every StringId below it must return a non-empty value in all locales
    // exposed by GetSupportedUiLocales() - 89 since UI-language-89 phase 3,
    // 261119_0001 batches 1-4).
    EnumCount
};

// ---- REQ-037 (P4 Batch B-3, design §2.1.3): code-mapping table ----------
//
// One row per selectable UI locale (89 rows: the 37 REQ-037 locales + the 52
// GU..GOM phase-1A rows, all authored since phase 3 - NO Auto row).
// StringToLocale,
// LocaleToString, GetLocaleCode and the two phases of DetectSystemLocale are
// all data-driven from this table, so adding a future locale is a one-row
// change plus a string table (design §2.1.3). The table is exposed
// (not file-static) so TestReq037LocaleMapping can pin row integrity,
// round-trips and prefix hygiene headlessly (design §2.1.6).
struct LocaleMapping {
    UiLocale locale;
    // Canonical PERSISTED spelling in config.ui_language (design §2.1.3);
    // case-insensitive at match time, canonical case in storage/output.
    const char* config_code;     // "ko", "zh-CN", "fil", "no", ...
    // BCP-47 language-subtag prefix for DetectSystemLocale phase 1
    // (GetUserDefaultLocaleName returns e.g. "ko-KR"). Matched on the
    // hyphen/underscore boundary (design §5.1 R6): subtag == prefix exactly,
    // never a raw starts_with (L"no" must not hit L"nob", L"fi" must not
    // hit L"fil"). The zh rows carry their canonical prefix for the
    // non-empty-prefix assertion, but Chinese detection is resolved by the
    // explicit script-subtag pre-check BEFORE the generic loop (design
    // §2.1.3), so the zh prefixes never participate in boundary matching.
    const wchar_t* bcp47_prefix;   // L"ko" (never empty)
    // Optional second prefix for locales Windows reports under two tags:
    // Norwegian (nb-NO primary, no-* legacy). nullptr when unused.
    const wchar_t* bcp47_prefix_alt;
    // Representative full BCP-47 tag for DWrite CreateTextFormat localeName
    // (design §2-Q5 verdict A; UI-chrome counterpart of LanguageInfo.bcp47 -
    // two owners, two purposes, cross-reference comment in src/config.cpp).
    const wchar_t* bcp47_full;   // L"ko-KR"
    // PRIMARYLANGID for DetectSystemLocale's fallback phase (design §2.1.3).
    WORD langid_primary;
    // Authenticity gate (design §2-Q4.2): false = no authored string table;
    // the locale is withheld from GetSupportedUiLocales() and therefore
    // refused by PlanUiLocaleChange. All 89 tables are authored since
    // UI-language-89 phase 3 (261119_0001 batches 1-4; MT-draft tables count
    // as authored per the standing 261119_0001 decision - the pending
    // human/native review pass is tracked as a release gate, not by this
    // flag). The flag remains as the gate knob for any future locale.
    bool authored;
};

// The 89 mapping rows, in UiLocale enum order (kAllLanguages registry order).
const std::vector<LocaleMapping>& GetLocaleMappings();

// Pure BCP-47 tag -> UiLocale resolution used by DetectSystemLocale phase 1
// (zh script pre-check + boundary-checked prefix loop). Returns UiLocale::Auto
// as the "no match" sentinel (Auto is never produced by detection itself),
// letting the caller fall through to the LANGID phase. Exposed headless for
// TestReq037LocaleMapping (design §2.1.6: nb-NO -> Norwegian, fil -> Filipino,
// unknown -> sentinel).
UiLocale LocaleFromBcp47Tag(std::wstring_view tag);

// ---- R6 Phase 6 (plan §5.4): UI-language selector data + pure change plan ----

// 261119_0001 U1 (UI-language-89 phase 2, architect-pick.md "Pool build"):
// forward declaration ONLY, so this header can name the pool's element type
// without including config.hpp (the registry's owner) - no include cycle,
// and config.hpp's LanguageInfo remains the single definition.
struct LanguageInfo;

// One selectable UI locale: enum value + ENDONYM (the language's own name,
// the standard for language pickers: "한국어", "日本語", "简体中文" ... - these
// are deliberately NOT translated per entry).
struct UiLocaleEntry {
    UiLocale locale;
    const wchar_t* native_name;
};

// The selector locales the authenticity gate currently exposes (all 89
// authored rows: the 37 REQ-037/B-3 locales + the 52 UI-language-89 phase-1A
// locales), built once by joining the
// LocaleMapping table against the kAllLanguages registry (endonym source of
// truth, design §2.1.4) through the authenticity gate. Display order per
// design §2-Q3: the legacy front block (KO, JA, zh-CN, zh-TW, VI, ES) keeps
// its muscle memory, the remaining 30 follow registry order, English last.
const std::vector<UiLocaleEntry>& GetSupportedUiLocales();

// 261119_0001 U1 (UI-language-89 phase 2, architect-pick.md "Pool build"):
// the searchable picker's UI-locale pool. Authored-only - the SAME
// authenticity gate as the selector (89 authored rows since phase 3,
// 261119_0001 batches 1-4) - and engine-mask independent (a UI chrome locale
// is
// offerable regardless of any translation engine's capability). Row 0 is the
// registry AUTO row; every following row is the registry row of one selector
// entry, in the selector's exact display order, so an empty query reproduces
// the retired flat menu's order. Pointers reference the immutable registry
// statics (valid for the process lifetime); read-only from the GUI thread
// and from tests. The pool is emitted by the SAME single join walk as
// GetSupportedUiLocales(), so selector and picker can never drift.
const std::vector<const LanguageInfo*>& GetSupportedUiLocalePickerPool();

// Surfaces RefreshAllUiForLocaleChange (src/main.cpp) must re-render after a
// locale switch, in the plan §5.4 propagation order.
enum class LocaleSurface : unsigned char {
    Tray,    // menu rebuild (rebuild is lazy per ShowContextMenu) + tip update
    Badge,   // SetLanguages nudge -> localized status/language label
    Tooltip, // RequestLocaleRefresh -> re-render while visible
    About,   // RequestLocaleRefresh -> caption + body re-render while visible
};

struct UiLocaleChangePlan {
    std::string persisted_value;          // value to store in config.ui_language
    UiLocale applied = UiLocale::Auto;    // Auto sentinel = resolve via DetectSystemLocale at apply time
    bool valid = false;                   // false = unknown code: apply NOTHING
    bool changed = false;                 // false = same persisted value (views still refresh: self-heal)
    std::vector<LocaleSurface> surfaces;  // empty unless valid
};

// Pure planner (headless-testable per plan §7.2): "auto" selects the system
// locale at apply time; any AUTHORED-locale code is stored verbatim in
// lowercase-insensitive canonical form (design §2.1.3 aliases accepted).
// Values that are not selectable codes - unknown spellings, or a locale
// withheld by the authenticity gate - are REFUSED (valid=false) so config can
// never carry a half-wired locale again (the gate's enforcement point).
UiLocaleChangePlan PlanUiLocaleChange(std::string_view current_persisted,
                                      std::string_view requested);

// Pure overload taking the selector vector explicitly (design §2-Q4.2): the
// gate's enforcement point is the selector loop, so tests pin "a locale
// withheld from the vector is refused" with a SYNTHETIC reduced selector,
// independent of whether every real locale is authored this batch. The
// production entry point above simply forwards GetSupportedUiLocales().
UiLocaleChangePlan PlanUiLocaleChangeWithSelector(const std::vector<UiLocaleEntry>& selector,
                                                  std::string_view current_persisted,
                                                  std::string_view requested);

struct I18nStrings {
    std::wstring menu_ui_theme = L"UI Theme";
    std::wstring theme_fluent = L"Fluent Craft";
    std::wstring theme_editorial = L"Warm Editorial";
    std::wstring theme_monolith = L"Refined Monolith";
};

class I18n {
public:
    // Initializes localization state based on config override or Windows OS UI language
    static void Initialize(std::string_view config_ui_lang = "auto");

    // Sets active UI locale
    static void SetLocale(UiLocale locale);

    // Returns currently active UI locale
    static UiLocale GetCurrentLocale();

    // Returns locale identifier (e.g. "ko", "ja", "zh-CN", "zh-TW", "vi", "es",
    // "ar", "my", ... - all 89 canonical codes; design §2.1.3 table-driven).
    static std::string_view GetLocaleCode();
    static std::string GetSystemLanguageCode() { return std::string(GetLocaleCode()); }

    // Returns localized UI string for given StringId
    static std::wstring Get(StringId id);

    // Returns localized UI theme strings bundle
    static I18nStrings GetThemeStrings();

    // Returns localized language display name for a given language code (e.g. "KO" -> "한국어 (Korean)")
    static std::wstring GetLanguageDisplayName(std::string_view lang_code);

    // Detects Windows system UI language via GetUserDefaultLocaleName() / GetUserDefaultUILanguage()
    static UiLocale DetectSystemLocale();

    // Conversion helpers
    static UiLocale StringToLocale(std::string_view str);
    static std::string LocaleToString(UiLocale locale);

    // Windows Startup registry helpers
    static bool IsStartWithWindowsEnabled();
    static void SetStartWithWindows(bool enable);
};

} // namespace emebalachat
