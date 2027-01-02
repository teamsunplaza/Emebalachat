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
    // (plan §1.4/§2.5).
    AboutResetButton,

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

    // 261121_0001 (v0.10.9, session 261121_0001 U-C — contract C5): the
    // reasoning-effort setting's UI copy (OpenAI settings dialog) + the
    // redesigned back-translation card's two section headers. Inserted
    // right AFTER BackTranslateMatchCheck on purpose: every later enum tail
    // run is locked by an adjacency pin owned elsewhere (the 261111_0001 U6 /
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
    // relative position (src/i18n.hpp, right after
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
    // relative position (src/i18n.hpp, right after the profile block); the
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
    // slots are the trailing ones in src/i18n.hpp, so enum order and struct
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
    UserLangNoCodeNotice,      // notice body (see src/i18n_tables.cpp for the full text)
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
    UserLangNameReserved,      // "\"{n}\" ..." refusal (see src/i18n_tables.cpp)
    // Probe evidence detail (D6): the fail-open script-row value when
    // inference returned 0.
    // The evidence STRING itself stays the P9a ASCII shape ("nonempty=1
    // differs=1 script=1 expected=latin detected=latin"), because it is cached
    // per (engine, model) and compared across runs; only these labels around it
    // are localized.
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
    OpenAiDeclaredHint,    // the empty-selection fail-open hint (see src/i18n_tables.cpp)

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
    EditRetranslate,         // "수정 · 재번역" / "Edit / retranslate"
    ApplyToOriginalWindow,   // "원래 창에 적용" / "Apply to original window"
    TranslationEditorTitle,  // "번역 편집기" / "Translation editor"
    CancellingProgress,      // "취소 중…" / "Cancelling..."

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
    // cancelling_progress and right BEFORE language_search_auto_chip (the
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
    SystemPromptApply,
    SystemPromptEffective,
    SystemPromptTooLong,
    SystemPromptSaved,
    SystemPromptLoadTruncated,
    // 261204 SP1-09 (fix-list-sp-round1.md, k3d1/glm security disclosure): the
    // once-per-session legacy/no-capability host notice body, shown beside the
    // existing SystemPromptEditorTitle on the tooltip hint seam
    // (main.cpp MaybeWarnLocalSystemPromptUnsupported). Appended at the enum
    // tail immediately before EnumCount so every landed StringId keeps its
    // numeric value and EnumCount absorbs +1 (303 -> 304); the P5 sentinel
    // moves from EnumCount - 92 to EnumCount - 93. The STRUCT slot is a trailing default in src/i18n.hpp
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
    // The STRUCT slot is a trailing default in src/i18n.hpp ahead of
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
    // the P5 sentinel moves from EnumCount - 94 to EnumCount - 121). The STRUCT slots are trailing defaults in src/i18n.hpp
    // ahead of language_search_auto_chip (the AUTO chip stays the struct-tail
    // closer per the P9b-3 U5 pin); the enum order and the struct order differ
    // on purpose, same as SupportEmebalaLink, and the Get() switch is the
    // mapping. Per-locale fill: Korean and English authored; the other locales
    // take the English trailing default (the SP-3a pattern) so the EnumCount
    // completeness matrix stays non-empty everywhere. {n}/{i} are the runtime
    // token convention; {s} is the caller-composed summary slot.
    SystemPromptNoSystemShort,
    SystemPromptWinnerProfile,
    SystemPromptUnsavedDraft,
    SystemPromptGoogleNotApplicable,
    SystemPromptModeBuiltinNoSystem,
    SystemPromptInvalidHint,
    SystemPromptInvalidShort,
    SystemPromptFoldedEmpty,
    SystemPromptPresetLabel,
    SystemPromptPresetEmpty,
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
    // the P5 sentinel moves from EnumCount - 120 to EnumCount - 121). The STRUCT slot is a trailing default in src/i18n.hpp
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
    // STRUCT slots are trailing defaults in src/i18n.hpp ahead of
    // language_search_auto_chip (the AUTO chip stays the struct-tail closer
    // per the P9b-3 U5 pin); the enum order and the struct order differ on
    // purpose and the Get() switch is the mapping. Per-locale fill: Korean and
    // English authored; the other 87 designated locales take the English
    // trailing defaults.
    LocalModelStatusUnknown,
    LocalModelFamilyOnly,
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
    // slots are trailing defaults in src/i18n.hpp ahead of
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
    // STRUCT slots are trailing defaults in src/i18n.hpp ahead of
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
    // EnumCount - 176). The STRUCT slots are trailing defaults in src/i18n.hpp
    // ahead of language_search_auto_chip (the AUTO chip stays the struct-tail
    // closer); Korean and English are authored, the other 87 designated tables
    // take the English trailing defaults.
    SettingsExplainOnDrag,
    DragActionTranslate,
    DragActionExplain,
    ExplainTitle,
    ExplainLoading,
    ExplainSimpler,
    ExplainDetailed,
    ExplainViewTranslation,
    ExplainCancel,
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
    // EnumCount - 205). The STRUCT slots are trailing defaults in src/i18n.hpp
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
    // STRUCT slots are trailing defaults in src/i18n.hpp ahead of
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
    // defaults in src/i18n.hpp ahead of language_search_auto_chip (the AUTO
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
    // defaults in src/i18n.hpp ahead of language_search_auto_chip (the AUTO chip
    // stays the struct-tail closer); Korean and English are authored, the other
    // 87 designated tables take the English trailing defaults.
    OpenAiSectionConnection,     // "연결" / "Connection"
    OpenAiSectionTranslateModel, // "번역 모델" / "Translate model"
    OpenAiSectionExplainModel,   // "설명 모델" / "Explain model"
    OpenAiExplainModelLabel,     // the row label ("설명 모델" / "Explain model")
    OpenAiExplainModelSameAsTranslate, // the combo cue ("번역 모델과 동일")
    OpenAiExplainModelHint,      // empty = same model; Explain never uses Google/built-in

    // 261226_0001 F4: two-family prompt editor. Appended so landed ids stay
    // stable; EnumCount 444 -> 465 and the P5 sentinel becomes EnumCount - 253.
    PromptFamilyTranslation,
    PromptFamilyExplain,
    PromptExplainBanner,
    PromptExplainBuiltinPreview,
    PromptExplainCustomHint,
    PromptScopeCommonShort,
    PromptScopeOpenAiShort,
    PromptScopeLocalShort,
    PromptScopeUserGgufShort,
    PromptScopeProfileShort,

    // 261226_0001 fix5b (v0.10.14): the About card's tutorial-rewatch row —
    // the visible label plus its hover-hint. Appended at the enum tail
    // immediately before EnumCount so every landed StringId keeps its numeric
    // value and EnumCount absorbs +2 (465 -> 467; the P5 sentinel moves from
    // EnumCount - 253 to EnumCount - 255). The STRUCT slots are trailing
    // defaults in src/i18n.hpp ahead of language_search_auto_chip (the AUTO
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
    // STRUCT slots are trailing defaults in src/i18n.hpp ahead of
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
    // defaults in src/i18n.hpp ahead of language_search_auto_chip (the AUTO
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
    // default in src/i18n.hpp ahead of language_search_auto_chip (the AUTO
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
    // STRUCT slots are trailing defaults in src/i18n.hpp ahead of
    // language_search_auto_chip (the AUTO chip stays the struct-tail
    // closer); Korean and English are authored, the other 87 designated
    // tables take the English trailing defaults.
    AccountPortalBtn,           // "계정 관리 페이지…" / "Manage account page…"
    AccountPortalOpenFailed,    // "계정 페이지를 열지 못했습니다…" / "Could not open the account page…"
    AccountSupporterTabHint,    // shared support account (ID/PW) guidance

    // 261230 (vision trust): the "could not verify vision support" trust
    // confirm card for an image explain run whose vision probe returned
    // Unknown (transport failure, non-2xx, unparseable catalog, or the model
    // absent from the catalog). Wording never claims the model lacks vision;
    // the decline path reuses ExplainNeedsVisionModel. Appended at the ENUM
    // TAIL so every landed StringId keeps its value (EnumCount 487 -> 490; the
    // P5 sentinel moves from EnumCount - 275 to EnumCount - 278). The STRUCT
    // slots are trailing defaults in src/i18n.hpp ahead of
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
    // 280). The STRUCT slots are trailing defaults in src/i18n.hpp ahead of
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
    // is a trailing default in src/i18n.hpp ahead of language_search_auto_chip
    // (the AUTO chip stays the struct-tail closer); Korean and English are
    // authored, the other 87 designated tables take the English trailing
    // default.
    ExplainImageTranslate,          // "이미지 번역" / "Image translate"

    // R6 Phase 5: sentinel for the table-completeness unit test
    // (every StringId below it must return a non-empty value in all locales
    // exposed by GetSupportedUiLocales() - 89 since UI-language-89 phase 3,
    // 261119_0001 batches 1-4).
    // 270101 W1R-3A: the 43 dead ids of audit wave1-architecture §4.1 were
    // removed, so this sentinel now reads 450 (was 493). Their struct fields
    // and every locale table's initializer went with them, so the
    // sizeof(LocalizedStrings) == EnumCount invariant still holds.
    EnumCount
};


// Wave E3 E-3.3 (270102): LocalizedStrings, EMEBALA_LSTR_FIELDS, the
// field-count/static_assert block and the extern table declarations moved
// here from src/i18n.cpp. The 89 locale tables are defined in the generated
// src/i18n_tables.cpp (source of truth: i18n/strings.json); the extern
// declarations below give those definitions external linkage and make them
// visible to GetStrings(UiLocale) in src/i18n.cpp and I18n::Get in the
// generated TU. Regenerate with tools/generate_i18n_tables.py (check with
// --check; drift self-test: --self-test).

// REQ-044 (P3 item 4, option b — Tech Gate E-3a): single-source the field
// list with an X-macro so the struct layout and its field count can never
// drift apart. One entry per field, IN DECLARATION ORDER. The struct and
// kLocalizedStringsFieldCount below are both generated FROM this list, so
// adding/removing a field here is the ONLY edit needed and the
// static_assert keeps all 89 locale tables honest (37 REQ-037 + 52
// UI-language-89 phase-1A).
// 270101 W1R-3A: 7 dead X-macro fields removed (audit wave1-architecture
// §4.1) - about_reset_done, repair_in_progress, openai_saved,
// menu_engine_user_gguf_empty, gguf_manager_err_write_partial,
// update_idle_note, engine_load_settings_menu_row (156 -> 149).
#define EMEBALA_LSTR_FIELDS(X) \
    X(menu_status_active) \
    X(menu_status_paused) \
    X(menu_engine) \
    X(menu_engine_google) \
    X(menu_engine_local) \
    X(menu_source_lang) \
    X(menu_target_lang) \
    X(menu_swap_langs) \
    X(menu_auto_send) \
    X(menu_sound_feedback) \
    X(menu_show_badge) \
    X(menu_start_with_windows) \
    X(menu_cheatsheet) \
    X(menu_exit) \
    X(menu_about) \
    X(cheatsheet_title) \
    X(cheatsheet_body) \
    X(about_title) \
    X(badge_active) \
    X(badge_translating) \
    X(badge_paused) \
    X(tooltip_title) \
    X(tooltip_copy_failed) \
    X(tooltip_no_selection) \
    X(auto_detect) \
    X(app_already_running) \
    X(app_com_failed) \
    X(about_tagline) \
    X(about_feature0) \
    X(about_feature1) \
    X(about_feature2) \
    X(about_etymology) \
    X(about_link_website) \
    X(about_link_contact) \
    X(about_link_reddit) \
    X(about_contact_org) \
    X(about_contact_phone) \
    X(about_contact_lead) \
    X(tooltip_copied) \
    X(tooltip_button_copy) \
    X(tooltip_button_tts) \
    X(menu_ui_language) \
    X(menu_ui_language_auto) \
    X(about_reset_button) \
    X(menu_typing_group) \
    X(menu_tooltip_group) \
    X(app_name) \
    X(tooltip_no_tts_voice) \
    X(privacy_notice_title) \
    X(privacy_notice_body) \
    X(cheatsheet_config_path) \
    X(tooltip_untranslated_above) \
    X(repair_failed_title) \
    X(repair_failed_body) \
    X(menu_engine_openai) \
    X(openai_settings_title) \
    X(openai_settings_action) \
    X(openai_base_url_label) \
    X(openai_api_key_label) \
    X(openai_model_label) \
    X(openai_fetch_models) \
    X(openai_fetch_failed) \
    X(openai_http_warning_title) \
    X(openai_http_warning_body) \
    X(openai_key_masked) \
    X(openai_invalid_base_url) \
    X(menu_engine_user_gguf) \
    X(menu_browse_gguf_file) \
    X(user_gguf_quality_title) \
    X(user_gguf_quality_body) \
    X(user_gguf_registered_title) \
    X(user_gguf_registered_body) \
    X(user_gguf_bundled_duplicate_body) \
    X(menu_manage_gguf_models) \
    X(gguf_manager_title) \
    X(gguf_manager_empty) \
    X(gguf_manager_rename) \
    X(gguf_manager_delete) \
    X(gguf_manager_close) \
    X(gguf_manager_delete_confirm_title) \
    X(gguf_manager_delete_confirm_body) \
    X(gguf_manager_rename_title) \
    X(gguf_manager_rename_body) \
    X(gguf_manager_rename_invalid) \
    X(gguf_manager_done) \
    X(gguf_manager_err_serialize) \
    X(gguf_manager_err_no_localappdata) \
    X(gguf_manager_err_write) \
    X(gguf_manager_err_registry_damaged) \
    X(tooltip_translate_failed) \
    X(repair_transient_body) \
    X(dialog_ok) \
    X(dialog_cancel) \
    X(gguf_manager_add_file) \
    X(gguf_manager_add_hf) \
    X(hf_add_title) \
    X(hf_url_label) \
    X(hf_downloading) \
    X(hf_failed) \
    X(hf_invalid_url) \
    X(hf_done) \
    X(openai_base_url_hint) \
    X(openai_api_key_hint) \
    X(openai_delete_settings) \
    X(update_check) \
    X(update_checking) \
    X(update_checking_hint) \
    X(update_uptodate) \
    X(update_dlg_title) \
    X(update_dlg_version) \
    X(update_dlg_version_cur) \
    X(update_dlg_size) \
    X(update_dlg_size_approx) \
    X(update_dlg_privacy) \
    X(update_dlg_download) \
    X(update_dlg_later) \
    X(update_dl_progress) \
    X(update_dl_cancel) \
    X(update_dl_cancelled) \
    X(update_ready_title) \
    X(update_ready_warn) \
    X(update_ready_install) \
    X(update_ready_later) \
    X(update_err_offline) \
    X(update_err_rate) \
    X(update_err_hash) \
    X(update_err_retry) \
    X(update_snoozed_line) \
    X(model_dl_caption) \
    X(model_dl_consent_body) \
    X(model_dl_privacy) \
    X(model_dl_download) \
    X(model_dl_verifying) \
    X(model_dl_placing) \
    X(model_dl_done) \
    X(model_dl_failed) \
    X(model_dl_disk_space) \
    X(engine_load_settings_title) \
    X(load_mode_on_use) \
    X(load_mode_warmup) \
    X(load_mode_on_use_desc) \
    X(load_mode_warmup_desc) \
    X(gguf_policy_sticky) \
    X(gguf_policy_evict) \
    X(gguf_manager_activate_model) \
    X(gguf_duplicate_warning) \
    X(gguf_manager_dedupe) \
    X(gguf_manager_dedupe_done) \
    X(gguf_manager_dedupe_failed)

struct LocalizedStrings {
#define EMEBALA_LSTR_FIELD(name) const wchar_t* name;
    EMEBALA_LSTR_FIELDS(EMEBALA_LSTR_FIELD)
#undef EMEBALA_LSTR_FIELD
    const wchar_t* menu_ui_theme = L"UI Theme";
    const wchar_t* theme_fluent = L"Fluent Craft";
    const wchar_t* theme_editorial = L"Warm Editorial";
    const wchar_t* theme_monolith = L"Refined Monolith";
    // 261108_0002 (WS3, v0.10.6): floating back-translation verification card
    // + tray toggle. TRAILING default-initialized fields, exactly like the
    // four theme strings above: they are NOT part of EMEBALA_LSTR_FIELDS, so
    // kLocalizedStringsFieldCount (149 after the 261121_0002 SEC-M1 removal)
    // and the X-macro stay untouched, and
    // the 88 designated locale tables carry their own explicit designators
    // below (the English positional table has none).
    // FIX-WS3B added the fifth (back_translate_reference): the card's
    // reference-line label, which used to be a hardcoded Korean literal.
    const wchar_t* menu_back_translation = L"Floating Back-Translation";
    const wchar_t* back_translate_header = L"🔄 Back-Translation";
    const wchar_t* back_translate_match_exact = L"✓ Meaning Matched";
    const wchar_t* back_translate_match_check = L"⚡ Check Nuance";
    // 261121_0001 (v0.10.9, session 261121_0001 U-C — contract C5): the
    // OpenAI settings dialog's reasoning-effort combo label + its
    // "server default" entry, and the redesigned back-translation card's
    // two section headers. Trailing defaults like the blocks above (NOT
    // part of EMEBALA_LSTR_FIELDS, so kLocalizedStringsFieldCount stays
    // 149 after the 261121_0002 SEC-M1 removal): all 88 designated tables carry their own designator and the
    // English POSITIONAL table carries the four literals in this order
    // (slot order chosen so every pre-existing pinned tail run — the P9b-3
    // U5 English AUTO-chip last-initializer pin, the P9c-1b declared-hint
    // adjacency, the P6a/P7/P5 enum adjacencies — stays untouched).
    const wchar_t* openai_reasoning_label = L"Reasoning effort";
    const wchar_t* openai_reasoning_server_default = L"Server default (unset)";
    const wchar_t* back_trans_section_back = L"Back-translation";
    const wchar_t* back_trans_section_original = L"Original text";
    // 261122_0001 B-U2 (OpenAI 설정 창 프로필 재설계, design-pick.md item 6):
    // the OpenAI profile row's six strings. Trailing defaults like the blocks
    // above (NOT part of EMEBALA_LSTR_FIELDS, so kLocalizedStringsFieldCount
    // stays 149 after the 261121_0002 SEC-M1 removal): every one of the 88
    // designated locale tables carries its own designator right after
    // back_trans_section_original, and the English POSITIONAL table carries
    // the six literals in the same slot (right after "Original text"). The
    // enum ids sit mid-enum right after BackTransSectionOriginal; the Get()
    // switch is the mapping. "{h}"/"{m}" are the host-abbrev / model-id
    // tokens of the display-name template and "{n}" is the profile cap
    // (badge label token convention: substitution stays at the call site,
    // this TU has no format layer).
    const wchar_t* openai_profile_label = L"Profile";
    const wchar_t* openai_profile_save = L"Save";
    const wchar_t* openai_profile_delete = L"Delete";
    const wchar_t* openai_profile_name_template = L"{h} / {m}";
    const wchar_t* openai_profile_delete_confirm =
        L"Delete this profile? The stored API key will be removed too.";
    const wchar_t* openai_profile_limit =
        L"You can save up to {n} profiles. Delete unused profiles to add more.";
    // 261121_0002 (v0.10.9 leftover, progress+cancel design): the multi-chunk
    // translation progress + cancel copy. Trailing defaults like the blocks
    // above (NOT part of EMEBALA_LSTR_FIELDS, so kLocalizedStringsFieldCount
    // stays 149 after the 261121_0002 SEC-M1 removal): every one of the 88
    // designated locale tables carries its own designator right after the
    // 261122_0001 B-U2 profile block, and the English POSITIONAL table carries
    // the five literals in the same slot (right after the profile literals).
    // The enum ids sit mid-enum after the profile block; the Get() switch
    // is the mapping. "{c}"/"{t}" are the completed/total chunk tokens and
    // "{n}" is the predicted chunk count (badge label token convention).
    const wchar_t* badge_translating_progress = L"Translating… {c}/{t}";
    const wchar_t* badge_translating_chunks = L"Translating ({n} chunks)";
    const wchar_t* badge_cancelling = L"Cancelling…";
    const wchar_t* tooltip_translation_cancelled = L"Translation cancelled.";
    const wchar_t* tooltip_cancel_hint =
        L"Long translation in progress. Click the badge to cancel.";
    // 261111_0001 U6 (v0.10.7, R1 P1): user-model surface completeness —
    // trailing defaults like the back-translation block above (NOT part of
    // EMEBALA_LSTR_FIELDS; the 89 tables carry their own designators).
    const wchar_t* gguf_invalid_model_body =
        L"Not a valid GGUF model file; it was not registered.";
    const wchar_t* gguf_manager_active_suffix = L"(in use)";
    const wchar_t* gguf_manager_activated = L"This model is now in use.";
    // 261116_0003 P5 (language-menu redesign, plan §4 "Search"): the searchable
    // picker's two internal strings. Trailing defaults, same discipline as the
    // blocks above (NOT part of EMEBALA_LSTR_FIELDS; every one of the 89 tables
    // below carries its own designator — the English POSITIONAL table carries
    // them as its last two initializers).
    const wchar_t* language_search_cue = L"Search languages…";
    const wchar_t* language_search_no_match = L"No matching language";
    // 261116_0003 P6 (language-menu redesign, plan §5 P6 + D3): the "검색…"
    // row label prepended to the six flat language menus (tray in P6a, tooltip
    // in P6b). Trailing default like the P5 block above (NOT part of
    // EMEBALA_LSTR_FIELDS; every one of the 89 tables carries its own
    // designator — the English POSITIONAL table carries it as its last
    // initializer).
    const wchar_t* menu_search_langs = L"Search…";
    // 261116_0003 P7 (language-menu redesign, plan §5 P7): the picker header's
    // count phrase. "{n}" is the runtime-substituted number token (the same
    // convention as model_dl_disk_space's "{s}" and the gguf manager's "{n}"),
    // because this TU has no printf/format layer. Trailing default like the
    // blocks above (NOT part of EMEBALA_LSTR_FIELDS; all 89 tables carry their
    // own designator, and the English POSITIONAL table carries it as its last
    // initializer).
    const wchar_t* language_search_count = L"{n} languages";
    // 261116_0003 P9b-1 (language-menu redesign, plan §4 Phase 3 + D5/D6): the
    // user-language surface's UI copy. Trailing defaults like the blocks above
    // (NOT part of EMEBALA_LSTR_FIELDS, so kLocalizedStringsFieldCount stays
    // 149 after the 261121_0002 SEC-M1 removal): all 88 designated tables carry their own designator and the English
    // POSITIONAL table carries them as its last 23 initializers.
    //
    // STRUCT-vs-ENUM ORDER: these members are the STRUCT tail, while the enum
    // ids sit BEFORE MenuSearchLangs (see src/i18n.hpp: the P5 sentinel pin
    // "EnumCount - 1 == LanguageSearchNoMatch" owns the enum tail). The Get()
    // switch is the mapping between the two orders, and
    // TestP9b1UserLanguageStrings pins the contract.
    const wchar_t* user_langs_group = L"My languages";
    const wchar_t* user_lang_add_title = L"Add my language";
    const wchar_t* user_lang_native_name_label = L"Native name";
    const wchar_t* user_lang_english_name_label = L"English name (optional)";
    const wchar_t* user_lang_code_label = L"Language code";
    const wchar_t* user_lang_script_label = L"Script";
    const wchar_t* user_lang_add = L"Add";
    // This dialog's OWN cancel label. DialogCancel already exists for the other
    // dialogs; the add dialog keeps its own id so P9b-3's surface copy stays
    // independently localizable (same reasoning as the per-dialog
    // title/button ids the gguf manager carries).
    const wchar_t* user_lang_cancel = L"Cancel";
    // D5 "no code = OpenAI/user-.gguf only". The entry stays registered and
    // usable; only the cloud engines that take language NAMES can serve it.
    const wchar_t* user_lang_no_code_notice =
        L"No language code was found. This language is available only with the "
        L"OpenAI-compatible and user .gguf engines.";
    // D6 probe badge states (the three non-empty reaches of
    // DisplayUserLanguageProbeStatus; Unknown draws no badge).
    const wchar_t* user_lang_probe_checking = L"Checking";
    const wchar_t* user_lang_probe_supported = L"Supported";
    // Deliberately hedged: the probe judges ONE sentence, so an unproven
    // verdict is a suspicion, not a fact (D6 evidence + user override exist for
    // exactly this reason).
    const wchar_t* user_lang_probe_unsupported = L"Possibly unsupported";
    const wchar_t* user_lang_probe_evidence_label = L"Evidence";
    const wchar_t* user_lang_probe_retest = L"Test again";
    // D6 "the user is the final authority": the two override answers and the
    // marker that tells the user the displayed verdict is their own.
    const wchar_t* user_lang_override_supported = L"Mark as supported";
    const wchar_t* user_lang_override_unsupported = L"Mark as unsupported";
    const wchar_t* user_lang_override_active = L"Set by you";
    // D6 "support != quality", mandated in UI copy.
    const wchar_t* user_lang_support_not_quality =
        L"Support does not mean translation quality.";
    // Add-dialog refusal. "{n}" is the typed name (the same runtime token
    // convention as language_search_count's "{n}" and gguf_duplicate_warning's
    // name stem); substitution stays at the call site, this TU has no format
    // layer.
    const wchar_t* user_lang_name_reserved =
        L"\"{n}\" is already a language name. Enter a different name.";
    // Probe evidence detail: one label per ProbeEvaluation check bit. The
    // evidence STRING stays the P9a ASCII shape ("nonempty=1 differs=1 ...")
    // because it is cached per (engine, model) and compared across runs; only
    // these labels around it are localized.
    // Fail-open script row value: InferUserLanguageScript() returned 0, so the
    // probe's script check is skipped rather than guessed.
    const wchar_t* user_lang_script_none = L"Not detected";
    // 261116_0003 P9c-1b (language-menu redesign, plan Phase 3 / P9c): the
    // OpenAI settings dialog's declaration checklist copy. These members sit
    // BEFORE language_search_auto_chip on purpose: the English POSITIONAL
    // table must keep the AUTO chip label as its last initializer (the P9b-3
    // U5 tail pin), so the P9c-1b literals take the two slots ahead of it.
    // Trailing defaults like the blocks above (NOT part of
    // EMEBALA_LSTR_FIELDS, so kLocalizedStringsFieldCount stays 149 after the
    // 261121_0002 SEC-M1 removal): the 36
    // designated tables carry their own designators and the English
    // POSITIONAL table carries them before the AUTO chip line. The hint
    // states the documented fail-open (P9c-1a): an empty selection clears the
    // declaration and every OpenAI-capable language is offered again.
    const wchar_t* openai_declared_title = L"Languages this model supports";
    const wchar_t* openai_declared_hint =
        L"Only the languages you select are shown in the language menus. When none are selected, all languages are shown.";
    // 261122_0002 (v0.10.10 phased fixes, Phase-2 i18n worker): the
    // translation-card editor + pin surface's eight strings. Trailing
    // defaults like the blocks above (NOT part of EMEBALA_LSTR_FIELDS, so
    // kLocalizedStringsFieldCount stays 149 after the 261121_0002 SEC-M1
    // removal): the 88 designated locale tables carry their own designators
    // in the same slot (right after openai_declared_hint), and the English
    // POSITIONAL table carries the eight literals in the same slot (right
    // after the declaration hint, ahead of the AUTO chip line, which stays
    // this table's LAST initializer per the P9b-3 U5 tail pin - the same
    // move P9c-1b made). The enum ids sit at the enum tail right before
    // EnumCount, so the enum order and the struct order differ on purpose;
    // the Get() switch is the mapping. Per-locale fill: Korean authored,
    // the other 87 designated tables carry the English draft (261119 policy).
    const wchar_t* pin_tooltip_card = L"Pin";
    const wchar_t* unpin_tooltip_card = L"Unpin";
    const wchar_t* edit_retranslate = L"Edit / retranslate";
    const wchar_t* apply_to_original_window = L"Apply to original window";
    const wchar_t* translation_editor_title = L"Translation editor";
    const wchar_t* cancelling_progress = L"Cancelling...";
    // 261122_0002 (v0.10.10 phased fixes, Phase-3 i18n worker): the settings
    // window redesign's seven strings (the four tab captions, the
    // open-config-folder action, the reset-declared-languages action, and the
    // recent-languages section header). Trailing defaults like the blocks
    // above (NOT part of EMEBALA_LSTR_FIELDS, so kLocalizedStringsFieldCount
    // stays 149 after the 261121_0002 SEC-M1 removal): the 88 designated
    // locale tables carry their own designators in the same slot (right after
    // keep_translated_part), and the English POSITIONAL table carries the
    // seven literals in the same slot (right after the Phase-2 block, ahead
    // of the AUTO chip line, which stays this table's LAST initializer per
    // the P9b-3 U5 tail pin - the same move P9c-1b and Phase-2 made). The
    // enum ids sit at the enum tail right before EnumCount, so the enum order
    // and the struct order differ on purpose; the Get() switch is the
    // mapping. Per-locale fill: Korean authored, the other 87 designated
    // tables carry the English draft (261119 policy).
    const wchar_t* settings_tab_general = L"General";
    const wchar_t* settings_tab_engines = L"Translation engines";
    const wchar_t* settings_tab_languages = L"Languages";
    const wchar_t* settings_tab_advanced = L"Advanced";
    const wchar_t* open_config_folder = L"Open config folder";
    // 261129_0200 (Proposal B unit 4, S6): the action now names WHICH
    // selection it clears (the OpenAI declared-language list, not the
    // translation pair) and carries the action ellipsis the hub button
    // renders - the old "Reset selection (support all)" wording described
    // the effect in language no user recognized.
    const wchar_t* reset_declared_languages = L"Reset OpenAI declared languages...";
    const wchar_t* recent_languages_header = L"Recent languages";
    // 261122_0002 (v0.10.10 phased fixes, Phase-3 i18n micro-pass): the
    // remaining literals the Phase-3 units flagged for this pass (the
    // generic settings-menu label,
    // the settings hub caption + hub copy, the cheat-sheet appendix).
    // Trailing defaults like the blocks above (NOT part of
    // EMEBALA_LSTR_FIELDS, so kLocalizedStringsFieldCount stays 149): the 88
    // designated locale tables carry their own designators in the same slot
    // (right after recent_languages_header), and the English POSITIONAL table
    // carries the nineteen literals in the same slot (right after the Phase-3
    // block, ahead of the AUTO chip line, which stays this table's LAST
    // initializer per the P9b-3 U5 tail pin). The enum ids sit at the enum
    // tail right before EnumCount, so the enum order and the struct order
    // differ on purpose; the Get() switch is the mapping. Per-locale fill:
    // Korean authored, the other 87 designated tables carry the English draft
    // (261119 policy).
    const wchar_t* menu_settings = L"Settings";
    const wchar_t* settings_hub_title = L"Settings";
    const wchar_t* settings_drag_to_translate = L"Drag to translate";
    const wchar_t* settings_cloud_fallback = L"Allow cloud fallback";
    const wchar_t* settings_hotkey_toggle = L"Toggle on/off";
    const wchar_t* settings_hotkey_lang = L"Cycle language";
    const wchar_t* settings_hotkey_mode = L"Toggle auto-send";
    const wchar_t* settings_hotkey_selection = L"Translate selection";
    const wchar_t* settings_diag_log_enabled = L"Diagnostic log";
    const wchar_t* settings_diag_log_content = L"Log user content (typed text, window titles)";
    const wchar_t* settings_diag_content_warning = L"Only for troubleshooting: the log can then contain what you type and the titles of your windows.";
    const wchar_t* settings_temperature = L"Temperature";
    const wchar_t* settings_top_p = L"Top-p";
    const wchar_t* settings_top_k = L"Top-k";
    const wchar_t* settings_repetition_penalty = L"Repetition penalty";
    const wchar_t* cheat_sheet_more_gestures = L"More gestures:";
    const wchar_t* cheat_sheet_selection_translate = L"Translate the selected text";
    const wchar_t* cheat_sheet_double_ctrl_c = L"Copy selected text (Ctrl+C) to see its translation";
    const wchar_t* cheat_sheet_esc_cancel = L"Cancel the translation / close the card";
    // 261123_0001 (v0.10.10 rebuild-2 follow-ups, Bug A): the user-model
    // load-failure tooltip hint. Trailing default like the blocks above (NOT
    // part of EMEBALA_LSTR_FIELDS, so kLocalizedStringsFieldCount stays 149):
    // the 88 designated locale tables carry their own designator in the same
    // slot (right after cheat_sheet_esc_cancel), and the English POSITIONAL
    // table carries the literal in the same slot (right after the micro-pass
    // block, ahead of the AUTO chip line, which stays this table's LAST
    // initializer per the P9b-3 U5 tail pin). The enum id sits at the enum
    // tail right before EnumCount, so the enum order and the struct order
    // differ on purpose; the Get() switch is the mapping. Per-locale fill:
    // Korean authored, the other 87 designated tables carry the English draft
    // (261119 policy).
    const wchar_t* user_model_load_failed_hint = L"Could not load the user model. Check the file and compatibility in Model Manager.";
    // 261123_0001 Unit-C (local context pilot): the settings-hub
    // local-context checkbox label. Trailing default like the blocks above
    // (NOT part of EMEBALA_LSTR_FIELDS, so kLocalizedStringsFieldCount stays
    // 149): the 88 designated locale tables carry their own designator in the
    // same slot (right after user_model_load_failed_hint), and the English
    // POSITIONAL table carries the literal in the same slot (right after the
    // 261123 hint literal, ahead of the AUTO chip line, which stays this
    // table's LAST initializer per the P9b-3 U5 tail pin). The enum id sits at
    // the enum tail right before EnumCount, so the enum order and the struct
    // order differ on purpose; the Get() switch is the mapping. Per-locale
    // fill: Korean authored, the other 87 designated tables carry the English
    // draft (261119 policy).
    const wchar_t* settings_local_context = L"Translate with previous-sentence context";
    // 261124_0001 (model-load-failed modal): the strict-failure wording for a
    // model file that EXISTS but this engine version refused to load.
    // Trailing defaults like the blocks above (NOT part of EMEBALA_LSTR_FIELDS,
    // so kLocalizedStringsFieldCount stays 149): the 88 designated locale
    // tables carry their own designators in the same slots (right after
    // settings_local_context), and the English POSITIONAL table carries the
    // literals in the same slots (right after the Unit-C literal, ahead of the
    // AUTO chip line, which stays this table's LAST initializer per the
    // P9b-3 U5 tail pin). The enum ids sit at the enum tail right before
    // EnumCount, so the enum order and the struct order differ on purpose;
    // the Get() switch is the mapping. Per-locale fill: Korean authored, the
    // other 87 designated tables carry the English draft (261119 policy).
    const wchar_t* model_load_failed_title = L"This model could not be loaded";
    const wchar_t* model_load_failed_body =
        L"Your engine version cannot read this model file. Update Emebala Chat and try again, or choose a different model.";
    // 261128_0001 fix-r1 (R1-14): the settings-hub hotkey SECTION header (a
    // short title; the long capture prompt stays the hotkey EDIT's focus
    // text). Trailing default like the blocks above (NOT part of
    // EMEBALA_LSTR_FIELDS, so kLocalizedStringsFieldCount stays 149): the 88
    // designated locale tables carry their own designator right after
    // model_load_failed_body, and the English POSITIONAL table carries the
    // literal in the same slot (ahead of the AUTO chip line, which stays this
    // table's LAST initializer per the P9b-3 U5 tail pin). The enum id sits
    // at the enum tail right before EnumCount, so the enum order and the
    // struct order differ on purpose; the Get() switch is the mapping.
    // Per-locale fill: Korean authored, the other 87 designated tables carry
    // the English draft (the documented 261119 policy).
    const wchar_t* settings_hotkey_section_header = L"Hotkeys";
    // 261128_0001 (v0.10.11 sampling-i18n): the settings-hub sampling /
    // hotkey-capture / active-engine copy + the OpenAI temperature-control
    // copy (18 fields). Trailing defaults like the blocks above (NOT part of
    // EMEBALA_LSTR_FIELDS, so kLocalizedStringsFieldCount stays 149): all 88
    // designated tables carry their own designator and the English POSITIONAL
    // table carries the 18 literals in this slot (right before the AUTO chip,
    // which stays this table's LAST initializer per the P9b-3 U5 tail pin).
    // The enum ids sit at the enum tail before EnumCount; the Get() switch is
    // the mapping. Per-locale fill: Korean and English authored; the other 87
    // designated tables carry the English draft verbatim (the documented
    // 261119 policy).
    const wchar_t* settings_sampling_section = L"Sampling";
    const wchar_t* settings_preset_accurate = L"Accurate (default)";
    const wchar_t* settings_preset_natural = L"Natural (Hy-MT)";
    const wchar_t* settings_preset_custom = L"Custom";
    const wchar_t* settings_preset_balanced = L"Balanced (user GGUF)";
    const wchar_t* settings_sampling_applies_local_gguf =
        L"Applied to local/GGUF engines when you choose OK";
    const wchar_t* settings_sampling_not_applicable_openai =
        L"Not applied on the OpenAI engine (set temperature in OpenAI settings)";
    const wchar_t* settings_sampling_not_applicable_google =
        L"Not applied on the Google engine (server default is used)";
    const wchar_t* settings_sampling_greedy_ignored =
        L"Temperature 0: top_p/top_k are ignored";
    const wchar_t* openai_send_temperature = L"Send temperature";
    const wchar_t* openai_temperature_auto = L"Auto (server default)";
    const wchar_t* openai_temperature_reasoning_warning =
        L"Reasoning models (o1, gpt-5, …) may reject a temperature request";
    const wchar_t* settings_hotkey_capture_prompt =
        L"Press a key combination, then Enter · Esc cancels";
    const wchar_t* settings_hotkey_capture_success = L"Hotkey saved";
    const wchar_t* settings_hotkey_capture_invalid =
        L"A main key is required after the modifiers";
    const wchar_t* settings_active_engine = L"Active engine";
    const wchar_t* settings_reset_confirm_body =
        L"UI language, translation pairs, drag pins, and theme will reset to defaults. Continue?";
    const wchar_t* settings_sampling_sync_failed =
        L"Could not save the sampling settings to the engine policy file";
    // 261128_0001 fix-r1-remaining (R1-22 N2/N3 + R1-13): the two
    // destructive confirm bodies (declared-language reset / user-language
    // delete) and the hotkey re-apply failure pair (restore-success restart
    // hint / restore-failed error). Trailing defaults like the blocks above
    // (NOT part of EMEBALA_LSTR_FIELDS, so kLocalizedStringsFieldCount stays
    // 149): the 88 designated tables carry their own designators right after
    // settings_sampling_sync_failed, and the English POSITIONAL table carries
    // the four literals in the same slots (ahead of the AUTO chip line, which
    // stays this table's LAST initializer per the P9b-3 U5 tail pin). The
    // enum ids sit at the enum tail right before EnumCount; the Get() switch
    // is the mapping. Per-locale fill: Korean authored, the other 87
    // designated tables carry the English draft (the documented 261119
    // policy).
    const wchar_t* reset_declared_confirm_body =
        L"The declared supported-language list will be reset, and all languages will be shown as supported. Continue?";
    const wchar_t* user_lang_delete_confirm_body =
        L"The selected language will be removed from My languages. Its support-check result is deleted with it and cannot be undone. Continue?";
    const wchar_t* hotkey_reapply_restart_hint =
        L"The hotkey change could not be applied immediately, so the previous hotkeys stay active. The new hotkeys apply after a restart (the periodic self-heal may apply them sooner).";
    const wchar_t* hotkey_reapply_failed_body =
        L"The global hotkeys could not be reinstalled and are currently unavailable. Restart the app to apply the new hotkeys (the periodic self-heal may restore them sooner).";
    // 261128_0001 final-completion (R2-15 caption, the owner decision recorded
    // in coder-report-r3-residuals.md §6): the settings-hub config save-failure
    // caption (NOT the sampling-sync wording - that would state a false
    // reason). Trailing default like the blocks above (NOT part of
    // EMEBALA_LSTR_FIELDS, so kLocalizedStringsFieldCount stays 149): the 88
    // designated locale tables carry their own designator right after
    // hotkey_reapply_failed_body, and the English POSITIONAL table carries the
    // literal in the same slot (ahead of the AUTO chip line, which stays this
    // table's LAST initializer per the P9b-3 U5 tail pin). The enum id sits at
    // the enum tail right before EnumCount; the Get() switch is the mapping.
    // Per-locale fill: Korean and English authored; the other 87 designated
    // tables carry the English draft verbatim (the documented 261119 policy).
    const wchar_t* settings_save_failed = L"Some settings were not saved, and some changes may already be active in the current run";
    // 261129_0200 (Proposal B unit 4, settings_ui_review v3 S5/S7): the three
    // settings-hub copy slots the v3 review found missing (see the StringId
    // block's comment in i18n.hpp). Trailing defaults like the blocks above
    // (NOT part of EMEBALA_LSTR_FIELDS, so kLocalizedStringsFieldCount stays
    // 149): the 88 designated tables carry their own designators right after
    // settings_save_failed, and the English POSITIONAL table carries the three
    // literals in the same slot (ahead of the AUTO chip line, which stays this
    // table's LAST initializer per the P9b-3 U5 tail pin). The enum ids sit at
    // the enum tail right before EnumCount; the Get() switch is the mapping.
    // Per-locale fill: Korean and English authored; the other 87 designated
    // tables carry the English draft verbatim (the documented 261119 policy).
    const wchar_t* settings_reset_scope =
        L"Resets the UI language, translation pairs, drag pins, and theme to their defaults";
    const wchar_t* settings_user_lang_empty =
        L"No languages added yet. Use \"Add my language…\" to add one";
    const wchar_t* settings_user_lang_manage = L"Manage my languages…";
    // 261203_0001 MT3 phase 5b (U5b-i18n): the legacy-upgrade consent pair
    // for the on-demand model download dialog (see the StringId block in
    // i18n.hpp). Trailing defaults like the blocks above (NOT part of
    // EMEBALA_LSTR_FIELDS, so kLocalizedStringsFieldCount stays 149): the 88
    // designated tables carry their own designators right after
    // settings_user_lang_manage, and the English POSITIONAL table carries the
    // two literals in the same slots (ahead of the AUTO chip line, which stays
    // this table's LAST initializer per the P9b-3 U5 tail pin). The enum ids
    // sit at the enum tail right before EnumCount; the Get() switch is the
    // mapping. Per-locale fill: Korean and English authored; the other 87
    // designated tables carry the English draft verbatim (the documented
    // 261119 policy). {o}/{n} are the legacy/canonical model stems and {s} is
    // the human size (update-checker FormatSizeMb) - DoD 2's old/new names,
    // ~1.91 GB network download and Apache-2.0 note.
    const wchar_t* model_dl_upgrade_body =
        L"Replace the installed built-in model {o} with {n}? (about {s} network download)";
    const wchar_t* model_dl_upgrade_note =
        L"Downloading connects to huggingface.co. Hy-MT3 is provided under the Apache-2.0 license.";
    // 261203_0001 SP-3a: system-prompt editor. Trailing English defaults cover
    // locales without an authored translation; KO and EN override them.
    // 261231: feature-name terminology rename (the feature is named
    // "Custom instructions"; wire-level system-prompt wording stays).
    const wchar_t* system_prompt_editor_title = L"Custom instructions";
    const wchar_t* system_prompt_editor_action = L"Custom instructions…";
    const wchar_t* system_prompt_scope_label = L"Scope";
    const wchar_t* system_prompt_scope_common = L"Common default";
    const wchar_t* system_prompt_scope_openai = L"OpenAI";
    const wchar_t* system_prompt_scope_local = L"Local (Hy-MT)";
    const wchar_t* system_prompt_scope_user_gguf = L"User .gguf";
    const wchar_t* system_prompt_mode_label = L"Mode";
    const wchar_t* system_prompt_mode_inherit = L"Apply";
    const wchar_t* system_prompt_mode_custom = L"Custom";
    const wchar_t* system_prompt_mode_empty = L"Empty (send none)";
    const wchar_t* system_prompt_mode_builtin = L"Built-in default";
    const wchar_t* system_prompt_load_default = L"Load default";
    const wchar_t* system_prompt_text_label = L"Custom prompt";
    const wchar_t* system_prompt_placeholder_hint =
        L"Use {source} and {target} for the language names.";
    const wchar_t* system_prompt_plaintext_warning =
        L"This text and preset text are stored in plain text in config.json and, once applied, are sent to the selected engine/provider with every request. Do not enter passwords, API keys, or other secrets.";
    const wchar_t* system_prompt_counter = L"{n} / 4000";
    const wchar_t* system_prompt_apply = L"Apply";
    const wchar_t* system_prompt_effective = L"Effective source: {s}";
    const wchar_t* system_prompt_too_long =
        L"The prompt exceeds 4000 characters. Shorten it before applying.";
    const wchar_t* system_prompt_saved = L"Custom instructions saved.";
    const wchar_t* system_prompt_load_truncated =
        L"The saved prompt exceeds 4000 characters. This editor shows the full length; only up to 4000 characters can be edited or applied.";
    // 261204 SP1-09: the legacy/no-capability host notice body (see the
    // StringId block in i18n.hpp). Trailing default like the blocks above
    // (NOT part of EMEBALA_LSTR_FIELDS, so kLocalizedStringsFieldCount stays
    // 149): ahead of the AUTO chip line, which stays this table's LAST
    // initializer per the P9b-3 U5 tail pin. KO and the English POSITIONAL
    // table override it; the other locale tables take this English default
    // (the SP-3a pattern).
    const wchar_t* system_prompt_host_unsupported =
        L"The connected engine host may not support custom system prompts (engine 0.10.14 or later is required), so this prompt may not be applied.";
    // 261205_0002 (designer heart-links): the heart button's compact
    // support-link caption (settings hub footer caption + About-card heart
    // tooltip). Fix round 2 R2-04: the caption names Gumroad, disclosing the
    // destination/vendor at the affordance only, without donation wording.
    // Trailing default like the blocks above (NOT part of EMEBALA_LSTR_FIELDS,
    // so kLocalizedStringsFieldCount stays 149): it sits AHEAD OF
    // language_search_auto_chip, which stays this table's LAST initializer per
    // the P9b-3 U5 tail pin. Korean and the English POSITIONAL table override it;
    // the other locale tables take this English default (the SP-3a pattern).
    const wchar_t* support_emebala_link = L"Support on Gumroad";
    // 261205_0002 (Option A S4/S7 hub system-prompt editor v2): the first-open
    // truth panels, dynamic built-in caption, Inherit chain hint, Invalid
    // short/long pair, fold notice, Google non-applicability line, shared
    // three-slot preset bank UI and Advanced-tab status summary. Trailing
    // defaults like the blocks above (NOT part of EMEBALA_LSTR_FIELDS, so
    // kLocalizedStringsFieldCount stays 149): they sit AHEAD OF
    // language_search_auto_chip, which stays this table's LAST initializer per
    // the P9b-3 U5 tail pin. Korean and the English POSITIONAL table override
    // them; the other locale tables take these English defaults (the SP-3a
    // pattern). {n}/{i} runtime tokens; {s} caller-composed summary.
    const wchar_t* system_prompt_no_system_short = L"No system prompt";
    const wchar_t* system_prompt_winner_profile = L"Profile \"{n}\"";
    const wchar_t* system_prompt_unsaved_draft =
        L"* Unsaved draft - press Apply to save";
    const wchar_t* system_prompt_google_not_applicable =
        L"This setting does not apply to Google Translate.";
    const wchar_t* system_prompt_mode_builtin_no_system =
        L"Built-in default (no system prompt)";
    const wchar_t* system_prompt_invalid_hint =
        L"The saved custom instructions value in the config file is invalid. Choose a mode to repair it.";
    const wchar_t* system_prompt_invalid_short = L"Config error";
    const wchar_t* system_prompt_folded_empty =
        L"An empty prompt was saved as 'Empty (send none)'.";
    const wchar_t* system_prompt_preset_label = L"Presets (shared by all scopes)";
    const wchar_t* system_prompt_preset_empty = L"[empty]";
    const wchar_t* system_prompt_preset_loaded_from = L"Loaded from preset {n}";
    const wchar_t* system_prompt_preset_modified_from = L"Modified from preset {n}";
    const wchar_t* system_prompt_preset_provenance_none = L"No preset used";
    const wchar_t* system_prompt_preset_overwrite_confirm =
        L"Overwrite preset {n} with the current editor text?";
    const wchar_t* system_prompt_preset_save_failed =
        L"Could not save preset {n}. The previous contents were restored.";
    const wchar_t* system_prompt_preset_saved = L"Saved to preset {n}.";
    const wchar_t* system_prompt_preset_cleared = L"Cleared preset {n}.";
    const wchar_t* system_prompt_status_summary = L"Custom instructions: {s}";
    const wchar_t* system_prompt_preset_default_name = L"Preset {n}";
    // 261205_0002 S6 (Option A model identity): the served-model line's
    // unavailable label. Trailing default like the blocks above (NOT part of
    // EMEBALA_LSTR_FIELDS, so kLocalizedStringsFieldCount stays 149): it sits
    // AHEAD OF language_search_auto_chip, which stays this table's LAST
    // initializer per the P9b-3 U5 tail pin. Korean and the English
    // POSITIONAL table override it; the other locale tables take this English
    // default (the SP-3a pattern). Shown only when the authoritative resolver
    // reports Absent - the stem cases show the exact served stem instead.
    const wchar_t* local_model_unavailable = L"Local model unavailable";
    // 261206_0001 (Wave 1C, local model version & system-prompt UI v3):
    // neutral local-model identity labels + 2-tab prompt editor / preset bank /
    // mode hints / built-in schematic & official reference / User GGUF caveat /
    // modal Close button. Trailing defaults (NOT part of EMEBALA_LSTR_FIELDS,
    // so kLocalizedStringsFieldCount stays 149): they sit AHEAD OF
    // language_search_auto_chip, which stays this table's LAST initializer per
    // the P9b-3 U5 tail pin. Korean and the English POSITIONAL table override
    // them; the other 87 locale tables take these English defaults.
    const wchar_t* local_model_status_unknown = L"Local model status unknown";
    const wchar_t* local_model_family_only =
        L"Built-in translate model (version unknown)";
    const wchar_t* system_prompt_preset_slot_label = L"Preset:";
    const wchar_t* system_prompt_preset_load_btn = L"Load";
    const wchar_t* system_prompt_preset_save_btn = L"Save";
    const wchar_t* system_prompt_preset_clear_btn = L"Clear";
    const wchar_t* system_prompt_preset_unnamed = L"(Unnamed)";
    const wchar_t* system_prompt_preset_hint =
        L"Save/Clear writes immediately; Load stages a Custom draft until Apply.";
    const wchar_t* system_prompt_mode_hint_inherit =
        L"Apply: uses the next prompt in the scope order.";
    const wchar_t* system_prompt_mode_hint_custom =
        L"Sends your custom instruction on every request, with {source}/{target} expanded.";
    const wchar_t* system_prompt_mode_hint_empty =
        L"Sends no system prompt and overrides parent scopes.";
    const wchar_t* system_prompt_mode_hint_builtin =
        L"Uses this engine's built-in default.";
    const wchar_t* system_prompt_mode_hint_invalid =
        L"Saved override is invalid. Choose a valid mode above to repair before saving.";
    const wchar_t* system_prompt_user_gguf_no_template =
        L"User GGUF follows each model's chat template or raw completion format (no universal Hy-MT default). Models without a system role or in raw completion mode may ignore a custom system prompt even on a current host.";
    const wchar_t* system_prompt_close_btn = L"Close";
    // 261226_0001 Wave 0.2 Unit C (v0.10.14 P0 flagship polish): Smart-Bypass
    // pulse micro-reasons, the tooltip provenance chip's local tag, the
    // Shift+click bilingual-copy hint, the first-run sandbox title/prompt and
    // the OpenAI HTTP-400 parameter-strip hint. Trailing defaults (NOT part of
    // EMEBALA_LSTR_FIELDS, so kLocalizedStringsFieldCount stays 149): they sit
    // AHEAD OF language_search_auto_chip, which stays this table's LAST
    // initializer per the P9b-3 U5 tail pin. Korean and the English table
    // override them; the other 87 locale tables take these English defaults.
    const wchar_t* bypass_pulse_already_target =
        L"Already in the target language";
    const wchar_t* bypass_pulse_link_number = L"Link or number skipped";
    const wchar_t* bypass_pulse_script_mismatch = L"Script mismatch";
    const wchar_t* tooltip_chip_local = L"Local";
    const wchar_t* tooltip_bilingual_copy_hint =
        L"Shift+click: copy original + translation";
    const wchar_t* sandbox_title = L"Try it here";
    const wchar_t* sandbox_placeholder = L"Type Korean here and press Enter";
    const wchar_t* openai_param_stripped_hint =
        L"Some parameters were excluded for this model";
    // 261226_0001 Wave 1 follow-up Unit D2: the six-tab hub additions and the
    // tray Auto engine row. Korean and English override these trailing defaults.
    const wchar_t* hub_tab_features = L"Features & Prompts";
    const wchar_t* hub_tab_account = L"Account & Privacy";
    const wchar_t* tray_engine_auto = L"Auto (local first, cloud fallback)";

    // 261226_0001 Wave 2 Unit E: the 24 Explain StringId trailing defaults
    // (English). NOT part of EMEBALA_LSTR_FIELDS (kLocalizedStringsFieldCount
    // stays 149); they sit AHEAD OF language_search_auto_chip, which stays the
    // struct-tail closer. Korean and the English positional table override
    // them; the other 87 designated tables take these defaults.
    const wchar_t* settings_explain_on_drag = L"Show the Explain button on the drag bar";
    const wchar_t* drag_action_translate = L"Translate";
    const wchar_t* drag_action_explain = L"Explain";
    const wchar_t* explain_title = L"Explain";
    const wchar_t* explain_loading = L"Generating an explanation...";
    const wchar_t* explain_simpler = L"Simpler";
    const wchar_t* explain_detailed = L"Detailed";
    const wchar_t* explain_view_translation = L"View translation";
    const wchar_t* explain_cancel = L"Cancel";
    const wchar_t* explain_failed = L"Could not create an explanation.";
    const wchar_t* explain_not_supported_engine = L"The current engine cannot explain text.";
    const wchar_t* explain_configure_open_ai = L"OpenAI-compatible settings...";
    const wchar_t* explain_use_open_ai_once = L"Explain with {p}";
    const wchar_t* explain_user_gguf_caveat = L"This explanation depends on the host's explain_v1 support.";
    const wchar_t* explain_input_truncated = L"The input was trimmed to 4,000 characters.";
    const wchar_t* explain_nothing_to_explain = L"There is nothing to explain.";
    const wchar_t* explain_privacy_cloud_notice = L"The selected text will be sent to the configured OpenAI-compatible endpoint.";
    // 261226_0001 FIX-1 F2 (v0.10.14): neutral wording - the SAME prompt now
    // serves the local/auto fallback card and the OpenAI-engine consent card
    // (the old "the current engine cannot explain" line asserted engine
    // incapability on the OpenAI route, which is false there).
    const wchar_t* explain_cloud_consent_prompt = L"Explain sends the selected text to {p}. Continue?";
    const wchar_t* explain_secret_warning = L"The selected text may contain a secret, key, or password.";
    const wchar_t* explain_mode_plain = L"Plain";
    const wchar_t* explain_mode_summary = L"Summary";
    const wchar_t* explain_mode_context = L"Context";

    // 261226_0001 Wave 3 Unit F (T3-Auth): the 29 Account & Gmail-login
    // trailing defaults (English). NOT part of EMEBALA_LSTR_FIELDS
    // (kLocalizedStringsFieldCount stays 149); they sit AHEAD OF
    // language_search_auto_chip, which stays the struct-tail closer.
    // Korean and the English positional table override them; the other 87
    // designated tables take these English defaults (the SP-3a pattern).
    // {e}/{n} runtime tokens. AccountAuthDisabled is the flag-OFF card.
    const wchar_t* account_auth_disabled = L"Account sign-in is not available yet.";
    const wchar_t* account_signed_in = L"Signed in as {e}";
    const wchar_t* account_sign_in_btn = L"Sign in / Create account…";
    const wchar_t* account_sign_out_btn = L"Sign out";
    const wchar_t* account_reader_notice = L"Edit profile or delete your account in Emebala Reader.";
    const wchar_t* auth_dialog_title = L"Emebala Account";
    const wchar_t* auth_mode_sign_in = L"Sign in";
    const wchar_t* auth_mode_create = L"Create account";
    const wchar_t* auth_mode_forgot = L"Forgot password?";
    const wchar_t* auth_waiting_google = L"Waiting for Google…";
    const wchar_t* auth_email_label = L"Email";
    const wchar_t* auth_password_label = L"Password";
    const wchar_t* auth_show_password = L"Show password";
    const wchar_t* auth_code_counter = L"{n}/256";
    const wchar_t* auth_age_attest = L"I am 16 or older";
    const wchar_t* auth_terms_accepted = L"I accept the Terms of Service";
    const wchar_t* auth_privacy_accepted = L"I accept the Privacy Policy";
    const wchar_t* auth_password_rule = L"15–256 characters (up to 1024 bytes)";
    const wchar_t* auth_google_btn = L"Continue with Google";
    const wchar_t* auth_submit_btn = L"Continue";
    const wchar_t* auth_check_email = L"If the address is valid, we sent an email. Check your inbox.";
    const wchar_t* auth_err_credentials = L"Email or password is incorrect.";
    const wchar_t* auth_err_email_in_use = L"That email is already registered.";
    const wchar_t* auth_err_rate_limited = L"Too many attempts. Wait a moment and try again.";
    const wchar_t* auth_err_network = L"Could not reach the account service. Check your connection and try again.";
    const wchar_t* auth_err_consent_required = L"Your consent is required to create the account. Please try again.";
    const wchar_t* auth_err_link_required = L"An unverified account already exists for this email. Sign in with email to verify it.";
    const wchar_t* auth_err_locked = L"This account has been locked.";
    const wchar_t* auth_err_generic = L"Something went wrong. Please try again.";
    // 6-seat remediation #9: password-reset success names the 30-minute link
    // (trailing default; KO/EN authored; same SP-3a pattern as its siblings).
    const wchar_t* auth_reset_sent_expiry =
        L"If the address is valid, we sent a reset link. It is valid for 30 minutes.";

    // 261226_0001 Wave 4a Unit G (T4a telemetry, blueprint §4.5 + D1
    // amendments): the 17 telemetry strings. Trailing defaults like the blocks
    // above (NOT part of EMEBALA_LSTR_FIELDS): the 88 designated locale tables
    // take these English defaults, Korean and the English positional table
    // override them. No bold plea in the body (D1 amendment); the legal line
    // discloses Cloudflare as processor, the 3-month retention and the
    // Analytics Engine event timestamp honestly.
    // 261226_0001 Wave 4a Unit G; remediation P1-8/P1-9/P3-10: neutral
    // title/body (no small-team or guilt framing; "unless the data schema
    // changes" clause), processor/cross-border/retention/contact/withdrawal
    // disclosures on the legal line and the Hub description.
    const wchar_t* telemetry_consent_title = L"Optional anonymous usage statistics";
    const wchar_t* telemetry_consent_body =
        L"This app can optionally send one anonymous usage summary once per UTC day. It is off by default, and nothing is sent unless you enable it.\n"
        L"\n"
        L"The summary contains only app version, OS family (Win10/11), engine mode, provider class, official model or GGUF size tier, GPU mode, and UTC date. It never includes translation text or personal information.\n"
        L"\n"
        L"Why this data is collected:\n"
        L"- We prioritize fixes and prompt tuning for the engines and model families people actually use.\n"
        L"- We improve GPU/CPU acceleration heuristics for real-world hardware.\n"
        L"\n"
        L"What is never collected or stored:\n"
        L"- Typed or translated text, clipboard content, window titles, prompts, or presets\n"
        L"- API keys, personal .gguf filenames/paths, private server URLs, or custom model names\n"
        L"- Name, email, Emebala account ID, device ID, or language pairs\n"
        L"- Your IP address is never logged, hashed, or stored (used transiently by Cloudflare only for HTTPS delivery and rate limiting)\n"
        L"\n"
        L"Saying no changes nothing - every feature stays 100% identical and free forever. We will not ask again unless the data schema changes, and you can inspect the exact JSON or change this anytime under Settings -> Account & Privacy.";
    const wchar_t* telemetry_consent_preview_link = L"Preview exact JSON packet\u2026";
    const wchar_t* telemetry_consent_source_link = L"Inspect source on GitHub";
    const wchar_t* telemetry_consent_privacy_link = L"Privacy Policy";
    const wchar_t* telemetry_consent_accept = L"Share Anonymous Stats";
    const wchar_t* telemetry_consent_decline = L"Don't Share";
    const wchar_t* telemetry_consent_legal =
        L"Processor & transfer: Cloudflare, Inc. (US/global edge) \u00B7 Timing/method: max 1 HTTPS POST per UTC day after opt-in \u00B7 Retention: Workers Analytics Engine records an event timestamp, automatically purged after 3 months (no IP, User-Agent, or identifier stored) \u00B7 Withdraw: choose Don't share anytime under Settings -> Account & Privacy \u00B7 Contact: teamsunplaza@gmail.com";
    const wchar_t* telemetry_consent_fine_print =
        L"Sent at most once per UTC day to a separate unauthenticated endpoint - never linked to any Emebala account.";
    const wchar_t* telemetry_section = L"Anonymous usage stats";
    const wchar_t* telemetry_share_label =
        L"Share anonymous usage stats (optional \u00B7 off by default)";
    const wchar_t* telemetry_dont_share_label = L"Don't share";
    const wchar_t* telemetry_description =
        L"Sends only app version, OS family (Win10/11), engine mode, provider class, official model/GGUF size tier, GPU mode, and UTC date once per day; never text, keys, filenames, account IDs, or stored IPs. Processor & cross-border transfer: Cloudflare, Inc. (US/global edge). Retention: Workers Analytics Engine records an event timestamp, automatically purged after 3 months. Contact: teamsunplaza@gmail.com. Withdraw: choose Don't share anytime here; turning it off cancels an in-flight request immediately.";
    const wchar_t* telemetry_preview_button = L"Preview Exact JSON\u2026";
    const wchar_t* telemetry_last_sent_never = L"Last sent: Never";
    const wchar_t* telemetry_last_sent_date = L"Last sent: {d} (UTC)";
    const wchar_t* telemetry_preview_title = L"Exact JSON to be sent";

    // 261226_0001 FIX-1 F1 (v0.10.14 fix unit): the supporter trial-login
    // notice card in the auth dialog's Sign In mode - the card title and the
    // two-line credential body ("ID: {id}" / "PW: {pw}"; the tokens are
    // substituted at runtime from account_constants.hpp, Reader parity).
    // Trailing default like the blocks above (NOT part of EMEBALA_LSTR_FIELDS,
    // so kLocalizedStringsFieldCount stays 149): the 87 other designated
    // tables take these English defaults, Korean and the English POSITIONAL
    // table override them.
    const wchar_t* supporter_notice_title =
        L"Try every feature without signing up";
    const wchar_t* supporter_notice_body = L"ID: {id}\nPW: {pw}";

    // 261226_0001 F8 (v0.10.14 fix unit): the unified OpenAI settings window's
    // section titles and the Explain model's note row. Trailing defaults like
    // the blocks above (NOT part of EMEBALA_LSTR_FIELDS, so
    // kLocalizedStringsFieldCount stays 149): the 87 other designated tables
    // take these English defaults, Korean and the English POSITIONAL table
    // override them. The hint states the two contracts the row implements: an
    // empty explain model follows the translate model, and Explain never routes
    // to Google or the built-in engines.
    const wchar_t* openai_section_connection = L"Connection";
    const wchar_t* openai_section_translate_model = L"Translate model";
    const wchar_t* openai_section_explain_model = L"Explain model";
    const wchar_t* openai_explain_model_label = L"Explain model";
    const wchar_t* openai_explain_model_same_as_translate = L"Same as the translate model";
    const wchar_t* openai_explain_model_hint =
        L"Leave empty to use the translate model. Explain only runs on this OpenAI endpoint.";

    // 261226_0001 F4: two-family prompt editor (English trailing defaults).
    const wchar_t* prompt_family_translation = L"Translation prompts";
    const wchar_t* prompt_family_explain = L"Explain prompts";
    const wchar_t* prompt_explain_banner = L"Explain feature, single scope · sent with drag Explain";
    const wchar_t* prompt_explain_builtin_preview = L"Use the built-in mode instruction";
    const wchar_t* prompt_explain_custom_hint =
        L"Plain text replaces the built-in instruction entirely. {source} and {target} stay literal.";
    const wchar_t* prompt_scope_common_short = L"Common";
    const wchar_t* prompt_scope_openai_short = L"OpenAI";
    const wchar_t* prompt_scope_local_short = L"Local";
    const wchar_t* prompt_scope_user_gguf_short = L"User GGUF";
    const wchar_t* prompt_scope_profile_short = L"Profile";

    // 261226_0001 fix5b (v0.10.14): the About card's tutorial-rewatch row
    // (label + hover hint). Trailing defaults ahead of language_search_auto_chip
    // so the AUTO chip stays this struct's LAST member (the P9b-3 U5 tail
    // pin); Korean and English are authored, the other 87 designated tables
    // inherit these English defaults.
    const wchar_t* about_tutorial_row = L"Replay the interactive tutorial";
    const wchar_t* about_tutorial_row_hint = L"A 36-second, wordless animated tour";

    // 261227 5B (v0.10.14 Wave 5, audit §2.3 P2-12): the 3 remaining
    // hardcoded non-StringId labels - the About account-row caption and the
    // settings hub's Explain hotkey / fallback captions. Trailing defaults
    // ahead of language_search_auto_chip so the AUTO chip stays this
    // struct's LAST member (the P9b-3 U5 tail pin); Korean and English are
    // authored, the other 87 designated tables inherit these English
    // defaults.
    const wchar_t* about_free_account_sync = L"Free account · Sync";
    const wchar_t* hub_explain_fallback_caption = L"Allow OpenAI fallback";
    const wchar_t* hub_explain_hotkey_caption = L"Explain selection";

    // 261229_0003 B U8 (Option B UX wave, design consult §B/§D): the prompt
    // provenance line, the edit-as-custom button, the clear Inherit mode
    // label, the image-explain offer/privacy/confirm set, the vision-model
    // requirement line and its action, and the drag-mode image label.
    // Trailing defaults ahead of language_search_auto_chip so the AUTO chip
    // stays this struct's LAST member (the P9b-3 U5 tail pin); Korean and
    // English are authored, the other 87 designated tables inherit these
    // English defaults.
    const wchar_t* prompt_provenance_line =
        L"Currently sent text \u00B7 source: {scope} ({mode})";
    const wchar_t* prompt_edit_as_custom = L"Edit as Custom";
    const wchar_t* system_prompt_mode_inherit_clear = L"Inherit (default)";
    const wchar_t* explain_image_offer_title = L"Explain this image?";
    const wchar_t* explain_image_offer_privacy =
        L"The image is sent only on confirm and is never logged; later images to the same provider are sent without asking again.";
    const wchar_t* explain_image_confirm = L"Explain image";
    const wchar_t* explain_image_mirror_label = L"(image)";
    const wchar_t* explain_needs_vision_model =
        L"Image explanations need a vision-capable model";
    const wchar_t* explain_needs_vision_action = L"Open explain model settings";
    const wchar_t* drag_mode_image_explain = L"Image explain";
    // 261229_0003 R1 (fix 3): the empty-state notice for an editor whose
    // payload sends no system prompt. Trailing default like the block above.
    const wchar_t* prompt_empty_notice = L"No system prompt is sent";

    // 261230: title line, '\n', body line (the popover splits on the first
    // newline). Trailing default ahead of the AUTO chip, like the block above.
    const wchar_t* explain_screen_image_offer =
        L"Screen region image explanation\n"
        L"Send the selected screen region image to the explain model. Continue?";

    // 261230 (account differentiation): the four account-gate strings.
    // Trailing defaults ahead of the AUTO chip, like the block above —
    // Korean/English tables author their own, the other 87 designated tables
    // inherit these English texts.
    const wchar_t* account_portal_btn = L"Manage account page…";
    const wchar_t* account_portal_open_failed =
        L"Could not open the account page. Please try again in a moment.";
    const wchar_t* account_supporter_tab_hint =
        L"To use every feature without an account, type the shared support "
        L"account (ID/PW) shown in the sign-in window.";

    // 261230 (vision trust): the unknown-vision trust confirm card — title,
    // body and confirm button. The body never claims the model lacks vision
    // (the catalog answer was Unknown, not NotVision). Trailing defaults ahead
    // of the AUTO chip, like the block above — Korean/English tables author
    // their own, the other 87 designated tables inherit these English texts.
    const wchar_t* explain_vision_unknown_title = L"Could not verify vision support";
    const wchar_t* explain_vision_unknown_body =
        L"Could not confirm whether this model supports vision (images). "
        L"Trust this model as a vision model and send the image?";
    const wchar_t* explain_vision_unknown_trust = L"Trust as vision model";

    // 261230 (prompt reference substitution): the Local reference's
    // explanatory note (the engine sends no system prompt; the official
    // instruction below rides in the user message) and the display slot that
    // replaces the raw {source_text} placeholder. Trailing defaults ahead of
    // the AUTO chip, like the block above — Korean/English tables author
    // their own, the other 87 designated tables inherit these English texts.
    // 261231 A6 (UI honesty): the note no longer claims the engine ignores
    // system prompts outright. The engine has NO system-role slot, a saved
    // custom instruction rides in the USER message ahead of the official
    // instruction, and hosts older than the custom_prompt_v1 capability
    // ignore it (the host_caveat contract).
    const wchar_t* system_prompt_local_reference_note =
        L"This engine has no system-role slot. A saved custom instruction is "
        L"sent as part of the user message, before the official instruction "
        L"below; hosts older than the custom_prompt_v1 capability ignore it.";
    const wchar_t* prompt_reference_source_slot = L"<text to translate>";

    // 261231 (CEO F5, image translate): the 4th explain mode-pill label. Trailing
    // default ahead of the AUTO chip, like the blocks above — Korean/English
    // tables author their own, the other 87 designated tables inherit this
    // English text.
    const wchar_t* explain_image_translate = L"Image translate";

    // 261116_0003 P9b-3 U5 (language-menu redesign, CEO decision 1.b,
    // decisions.md:540): the picker AUTO-view chip's dedicated label. The Auto
    // view's old chip reused MenuEngineLocal ("내장 로컬 엔진"), hiding that
    // AUTO serves the cloud for languages the local model does not cover; this
    // label names both legs in one line and carries no count. Trailing default
    // like the blocks above (NOT part of EMEBALA_LSTR_FIELDS, so
    // kLocalizedStringsFieldCount stays 149 after the 261121_0002 SEC-M1
    // removal): the 88 designated tables carry
    // their own designator and the English POSITIONAL table carries it as its
    // last initializer. Separator is the hyphen form per R14-10.
    const wchar_t* language_search_auto_chip =
        L"Auto - local for supported languages, cloud for the rest";
};

// Compile-time field count — generated from the SAME X-macro list above,
// so it can never disagree with the struct layout. Fires the moment a
// field is added or removed (Tech Gate E-3a pattern).
inline constexpr std::size_t kLocalizedStringsFieldCount =
    [] { std::size_t n = 0;
#define EMEBALA_LSTR_COUNT(name) ++n;
         EMEBALA_LSTR_FIELDS(EMEBALA_LSTR_COUNT)
#undef EMEBALA_LSTR_COUNT
         return n; }();
// Running total: 57 base fields (REQ-044) + 13 OpenAI (REQ-045 P4-3, 70)
// + 6 user-.gguf (REQ-045 P4-5, 76) + 1 bundled-duplicate body (REQ-047 D2,
// 77) + 1 "(미등록)" tray marker (REQ-047 U1, 78) + 17 gguf-manager family
// (REQ-048 R2-D: 12 manager strings + 5 manager-error strings, 95)
// + tooltip_translate_failed + repair_transient_body (97) + dialog OK/Cancel
// (REQ-050, 99) + the merged-manager Hugging Face block (REQ-050: 2 add-
// method buttons + 6 HF dialog strings, 107) + the OpenAI settings cue-banner
// hints (REQ-050: base-URL + API-key edit placeholders, 109) + the OpenAI
// settings delete-button caption (REQ-051, 110) + the update-checker About
// zone block (REQ-UC 260930_0004: 25 strings, 135) + the on-demand
// model download dialog (REQ-MD: 9 strings, 144) + the REQ-060 load-mode
// block (session 261009_0001: 6 engine-host load-mode strings + 7 manager
// policy/duplicate strings, 157) - 1 (261121_0002 removed the dead SEC-M1
// translate_truncated_notice X-macro field, 156) - 7 (270101 W1R-3A removed
// the dead about_reset_done, repair_in_progress, openai_saved,
// menu_engine_user_gguf_empty, gguf_manager_err_write_partial,
// update_idle_note and engine_load_settings_menu_row X-macro fields, 149).
// The Get() switch maps exactly these 149 named fields.
static_assert(kLocalizedStringsFieldCount == 149,
    "LocalizedStrings field count changed - update all 89 locale tables");

// 261108_0002 (FIX-R1, v0.10.6): the REAL field-count invariant. The assert
// above is generated from the same X-macro that generates the struct, so it can
// never notice the 301 trailing NON-X-macro members (4 theme + 5 back-translation
// + 4 v0.10.9 reasoning/back-trans section strings (261121_0001 U-C) +
// 6 261122_0001 B-U2 OpenAI profile strings (label/save/delete/name template/
// delete confirm/limit) +
// 5 261121_0002 progress/cancel strings (badge_translating_progress/
// badge_translating_chunks/badge_cancelling/tooltip_translation_cancelled/
// tooltip_cancel_hint) +
// 3 user-model + 2 language-picker + 1 search row + 1 count phrase +
// 23 user-language + 2 OpenAI declaration checklist + 1 picker AUTO chip +
// 8 261122_0002 Phase-2 translation-card editor strings (pin/unpin tooltip
// card, open in window, edit/retranslate, apply to original window,
// translation editor title, cancelling progress, keep translated part) +
// 7 261122_0002 Phase-3 settings-window strings (settings tab
// general/engines/languages/advanced, open config folder, reset declared
// languages, recent languages header) +
// 19 261122_0002 Phase-3 micro-pass strings (menu settings label,
// settings hub caption/copy, cheat-sheet appendix);
// 1 261123_0001 Unit-C local-context checkbox string (settings hub);
// 261124_0001: 95 = the previous 93 + the 2 model-load-failed strings;
// 261128_0001 sampling-i18n: 113 = the previous 95 + the 18 sampling strings;
// 261128_0001 fix-r1: 114 = the previous 113 + the 1 hotkey section-header
// string; 261128_0001 fix-r1-remaining: 118 = the previous 114 + the 4
// remaining strings (2 destructive confirms + the 2 hotkey re-apply bodies);
// 261128_0001 final-completion: 119 = the previous 118 + the 1 config
// save-failure caption (SettingsSaveFailed; R2-17 later narrowed its KO/EN
// wording to "some settings were not saved / 일부 설정은 저장되지 않았으며"
// without a count change);
// 261123_0001 Unit-C: 93 now = the previous 92 + the one context string above;
// 261123_0001: 92 = the previous 91 + the one hint string;
// 261122_0002 Phase-3 micro-pass: 91 = the previous 72 + the
// nineteen micro-pass strings;
// 261122_0002 Phase-3: 72 = the previous 65 + the seven settings
// strings; 261122_0002 Phase-2: 65 = the previous 57 + the eight
// card-editor strings; 261122_0001 B-U2: 57 = the previous 51 + the six profile
// strings;
// before that 51 at 261121_0002, 46 at 261121_0001 U-C, 40 at P9c-1b and 39
// at P9b-1, each later session appended or inserted its own trailing block) -
// and the test-side mirror in
// tests/run_tests.cpp is a hand-kept copy that
// catches drift only after someone remembers to update it. This one compares the
// actual struct layout against StringId::EnumCount (the Get() switch's case
// count, i18n.hpp): one member per pointer-sized slot means
// sizeof / sizeof(const wchar_t*) IS the member count. Every LocalizedStrings
// member is a const wchar_t* (X-macro fields + the 301 trailing), so the divisor
// is exact; adding a member of another type would change the quotient and trip
// this assert, which is the intended signal to revisit both sides.
// Fires when: a member is added/removed without a StringId, or a StringId is
// added without a member - the two drift modes the old mirror could not see.
static_assert(sizeof(LocalizedStrings) / sizeof(const wchar_t*) ==
                  static_cast<std::size_t>(StringId::EnumCount),
    "LocalizedStrings member count must equal StringId::EnumCount");

// Wave E3 E-3.3: the 89 locale table declarations
// (definitions: generated src/i18n_tables.cpp, namespace emebalachat).
extern const LocalizedStrings kStringsKorean;
extern const LocalizedStrings kStringsEnglish;
extern const LocalizedStrings kStringsVietnamese;
extern const LocalizedStrings kStringsChineseSimp;
extern const LocalizedStrings kStringsChineseTrad;
extern const LocalizedStrings kStringsJapanese;
extern const LocalizedStrings kStringsSpanish;
extern const LocalizedStrings kStringsFrench;
extern const LocalizedStrings kStringsGerman;
extern const LocalizedStrings kStringsRussian;
extern const LocalizedStrings kStringsThai;
extern const LocalizedStrings kStringsArabic;
extern const LocalizedStrings kStringsPortuguese;
extern const LocalizedStrings kStringsItalian;
extern const LocalizedStrings kStringsIndonesian;
extern const LocalizedStrings kStringsMalay;
extern const LocalizedStrings kStringsFilipino;
extern const LocalizedStrings kStringsKhmer;
extern const LocalizedStrings kStringsLao;
extern const LocalizedStrings kStringsHindi;
extern const LocalizedStrings kStringsBengali;
extern const LocalizedStrings kStringsTurkish;
extern const LocalizedStrings kStringsPolish;
extern const LocalizedStrings kStringsDutch;
extern const LocalizedStrings kStringsUkrainian;
extern const LocalizedStrings kStringsPersian;
extern const LocalizedStrings kStringsUrdu;
extern const LocalizedStrings kStringsHebrew;
extern const LocalizedStrings kStringsCzech;
extern const LocalizedStrings kStringsHungarian;
extern const LocalizedStrings kStringsSwedish;
extern const LocalizedStrings kStringsGreek;
extern const LocalizedStrings kStringsRomanian;
extern const LocalizedStrings kStringsDanish;
extern const LocalizedStrings kStringsFinnish;
extern const LocalizedStrings kStringsNorwegian;
extern const LocalizedStrings kStringsBurmese;
extern const LocalizedStrings kStringsGujarati;
extern const LocalizedStrings kStringsTelugu;
extern const LocalizedStrings kStringsMarathi;
extern const LocalizedStrings kStringsTamil;
extern const LocalizedStrings kStringsTibetan;
extern const LocalizedStrings kStringsKazakh;
extern const LocalizedStrings kStringsMongolian;
extern const LocalizedStrings kStringsUyghur;
extern const LocalizedStrings kStringsCantonese;
extern const LocalizedStrings kStringsBosnian;
extern const LocalizedStrings kStringsSerbian;
extern const LocalizedStrings kStringsCroatian;
extern const LocalizedStrings kStringsSlovenian;
extern const LocalizedStrings kStringsSlovak;
extern const LocalizedStrings kStringsBulgarian;
extern const LocalizedStrings kStringsLithuanian;
extern const LocalizedStrings kStringsLatvian;
extern const LocalizedStrings kStringsEstonian;
extern const LocalizedStrings kStringsAfrikaans;
extern const LocalizedStrings kStringsCatalan;
extern const LocalizedStrings kStringsIcelandic;
extern const LocalizedStrings kStringsAlbanian;
extern const LocalizedStrings kStringsMacedonian;
extern const LocalizedStrings kStringsWelsh;
extern const LocalizedStrings kStringsIrish;
extern const LocalizedStrings kStringsBasque;
extern const LocalizedStrings kStringsGalician;
extern const LocalizedStrings kStringsSwahili;
extern const LocalizedStrings kStringsHaitianCreole;
extern const LocalizedStrings kStringsUzbek;
extern const LocalizedStrings kStringsAzerbaijani;
extern const LocalizedStrings kStringsBelarusian;
extern const LocalizedStrings kStringsKyrgyz;
extern const LocalizedStrings kStringsTajik;
extern const LocalizedStrings kStringsEsperanto;
extern const LocalizedStrings kStringsArmenian;
extern const LocalizedStrings kStringsGeorgian;
extern const LocalizedStrings kStringsSinhala;
extern const LocalizedStrings kStringsMalayalam;
extern const LocalizedStrings kStringsKannada;
extern const LocalizedStrings kStringsPunjabi;
extern const LocalizedStrings kStringsOdia;
extern const LocalizedStrings kStringsAmharic;
extern const LocalizedStrings kStringsTigrinya;
extern const LocalizedStrings kStringsPashto;
extern const LocalizedStrings kStringsSindhi;
extern const LocalizedStrings kStringsNepali;
extern const LocalizedStrings kStringsAssamese;
extern const LocalizedStrings kStringsDzongkha;
extern const LocalizedStrings kStringsSanskrit;
extern const LocalizedStrings kStringsMaithili;
extern const LocalizedStrings kStringsKonkaniGoan;

// UiLocale -> table dispatch (defined in src/i18n.cpp; used by the
// generated I18n::Get switch and by I18n::GetThemeStrings).
const LocalizedStrings& GetStrings(UiLocale loc);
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
