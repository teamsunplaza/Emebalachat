// ---------------------------------------------------------------------------
// REQ-048 R2 (user feedback round 2): worker pinned-path absolutization, tray
// pick grace, registry BOM tolerance.
//
//  (a) BOM tolerance — FUNCTIONAL: ParseRegistryJson must accept the UTF-8
//      BOM that setup.iss writes into registry.json (a BOM used to reject the
//      whole document, downgrading user-model resolution to the pinned
//      fallback on every real install).
//  (b) worker pinned-path — STRUCTURAL (ggml_translate_worker.cpp is the
//      worker-process TU, not linked here): the pinned branches must join
//      models_dir into an ABSOLUTE path; the pre-R2 bare-filename return made
//      the load resolve against the worker's cwd and answered model_missing
//      for a present bundled model (the "local engine never serves" defect).
//  (c) tray pick grace — STRUCTURAL (main.cpp pins): selecting the local
//      engine with components missing must converge on the same bounded grace
//      re-check as the boot block, not an immediate modal.
// ---------------------------------------------------------------------------

void TestReq048R2ServingPath() {
    std::cout << "[RUN] Testing REQ-048 R2 serving-path pins..." << std::endl;
    const int failures_before = g_failed_count;

    // ---- (a) BOM tolerance: the installer's registry.json carries a UTF-8 BOM
    {
        const std::string bom = "\xEF\xBB\xBF";
        const std::string doc = bom +
            "{\"schema_version\":1,\"models\":[{\"id\":\"user-x\",\"family\":\"ggml-translate\","
            "\"files\":[\"x.gguf\"],\"origin\":\"user\"}]}";
        const auto parsed = engine_host_registry::ParseRegistryJson(doc);
        TEST_CHECK(parsed.status == engine_host_registry::LoadStatus::Ok,
                   "REQ-048 R2 (a): BOM-prefixed registry parses Ok");
        if (parsed.status == engine_host_registry::LoadStatus::Ok) {
            const auto* m = parsed.registry.FindModel("user-x");
            TEST_CHECK(m != nullptr && m->origin == "user",
                       "REQ-048 R2 (a): BOM-prefixed registry resolves the model entry");
        }
        // And the no-BOM shape must stay Ok (no regression).
        const auto plain = engine_host_registry::ParseRegistryJson(doc.substr(3));
        TEST_CHECK(plain.status == engine_host_registry::LoadStatus::Ok,
                   "REQ-048 R2 (a): plain registry stays Ok");
    }

    // ---- (b) worker pinned-path pins --------------------------------------
    const std::filesystem::path worker_cpp = ResolveRepoFile(L"src\\ggml_translate_worker.cpp");
    if (worker_cpp.empty()) {
        std::cout << "[SKIP] src/ggml_translate_worker.cpp not resolvable; REQ-048 R2 (b) pins skipped."
                  << std::endl;
    } else {
        std::ifstream in(worker_cpp, std::ios::binary);
        const std::string src((std::istreambuf_iterator<char>(in)),
                              std::istreambuf_iterator<char>());
        // Positive: the absolutizing helper exists and is used by BOTH pinned
        // branches (definition + empty-id return + fallback return = 3+).
        std::size_t helper_uses = 0;
        for (std::size_t pos = 0;
             (pos = src.find("pinned_abs", pos)) != std::string::npos;
             pos += 10) {
            ++helper_uses;
        }
        TEST_CHECK(helper_uses >= 3,
                   "REQ-048 R2 (b): pinned_abs helper defined and used by both pinned branches");
        TEST_CHECK(src.find("return models_dir + \"\\\\\" + pinned_name;") != std::string::npos,
                   "REQ-048 R2 (b): pinned branch returns the ABSOLUTE models_dir-pinned join");
        // Negative: the pre-R2 bare-filename pinned return is gone.
        TEST_CHECK(src.find("return std::string(emebalachat::kPinnedModelFilename.begin(),\n"
                            "                           emebalachat::kPinnedModelFilename.end());") ==
                       std::string::npos,
                   "REQ-048 R2 (b): bare-filename pinned return removed");
    }

    // ---- (c) tray pick grace pins -----------------------------------------
    const std::filesystem::path main_cpp = ResolveRepoFile(L"src\\main.cpp");
    if (main_cpp.empty()) {
        std::cout << "[SKIP] src/main.cpp not resolvable; REQ-048 R2 (c) pins skipped."
                  << std::endl;
    } else {
        std::ifstream in(main_cpp, std::ios::binary);
        const std::string src((std::istreambuf_iterator<char>(in)),
                              std::istreambuf_iterator<char>());
        TEST_CHECK(src.find("converging on the grace re-check") != std::string::npos,
                   "REQ-048 R2 (c): tray local pick converges on the grace re-check");
        // 260930_0004 D9 contract change: the bounded wait helper is replaced
        // by the setup-gate observation (OpenMutexW on Local\EmebalaSetup; held
        // path waits on the handle from a detached thread).
        TEST_CHECK(src.find("OpenMutexW(SYNCHRONIZE, FALSE, L\"Local\\\\EmebalaSetup\")") !=
                       std::string::npos &&
                       src.find("WaitForSingleObject(setup_gate, INFINITE)") != std::string::npos,
                   "REQ-048 R2 (c): tray pick binaries path is mutex-gated instant");
    }

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] REQ-048 R2 serving-path checks passed." << std::endl;
    } else {
        std::cout << "[FAIL] REQ-048 R2 serving-path checks: "
                  << (g_failed_count - failures_before) << " check(s) failed." << std::endl;
    }
}

// ---------------------------------------------------------------------------
// REQ-048 R2-D + REQ-050: the registered user-.gguf model manager
// (rename/delete UI) and its merged add-methods row (add-from-file callback +
// Hugging Face resolve-URL download dialog).
// User request: "다른 gguf 모델을 할 거면 이름이라도 수정할 수 있던가, 등록한
// 모델을 삭제라도 할 수 있던가". Five layers:
//   (a) i18n field-count mirror with the NEW total (110) — the same sizeof
//       technique as TestReq044I18nFieldOrder; that suite's mirror in
//       run_tests.cpp is frozen at the pre-REQ-050 count by the editing
//       mandate, so the REQ-051 total is pinned here instead;
//   (b) functional — ValidateUserModelId rules (empty / >64 / separators /
//       whitespace / duplicate / self), UserModelsOf filtering (bundled
//       excluded), rename -> SerializeRegistry -> re-parse (id changed,
//       files + origin intact, bundled + untouched users preserved),
//       delete -> re-parse (entry gone, bundled preserved, rename/delete
//       guards on bundled and duplicate ids);
//   (c) manager-template linkage — BuildGgufManagerTemplate emits through
//       the shared REQ-048 P2 TemplateBuilder with the production item
//       count (7: REQ-050 added the two top-row add buttons), no modal loop
//       entered; REQ-050 adds the HF add-dialog template pins (5 items) and
//       the add-button StringId checks;
//   (d) i18n runtime pins — Korean carries the real translations, English
//       the placeholder strings (37-table completeness rides the existing
//       TestR6P5P6I18n EnumCount loop);
//   (e) structural pins — tray.cpp single merged manager row + WM_APP+0x501
//       deferred post + the frozen 4-way radio IDs (2010~2014) intact;
//       REQ-050 user items 3-1/3-2 — the checkable user-gguf entry exists
//       ONLY while a model is registered and its " - <stem>" suffix shows
//       regardless of the checked engine (main.cpp stem gate pins included);
//       main.cpp kMsgOpenGgufManager + the open/refresh coordinator + the
//       REQ-050 INV-B3 deferred-open; the manager window cpp reuses
//       TemplateBuilder + SerializeRegistry + the config contract and hosts
//       the HF download (WinHTTP + progress bar + value-only worker posts).
// ---------------------------------------------------------------------------

// The header is not part of run_tests.cpp's include block (that TU is
// orchestrator-owned); the .inc includes it directly, exactly like the
// declarations it consumes from core.
#include "../src/ui/gguf_model_manager_window.hpp" // REQ-048 R2-D: pure helpers + BuildGgufManagerTemplate

namespace req048_r2d_detail {

// Mirror of LocalizedStrings (src/i18n.cpp) — field COUNT and TYPE only,
// with the REQ-UC total (78 pre-R2-D fields + 17 gguf-manager family fields
// + tooltip/repair-transient pair + the REQ-050 dialog OK/Cancel pair + the
// 8 merged-manager/HF fields + the 2 OpenAI cue-banner hints + the REQ-051
// OpenAI delete-button caption + the 25 REQ-UC update-zone strings).
// TestReq044I18nFieldOrder pins the count with the identical sizeof technique;
// its copy lives in run_tests.cpp. Both mirrors now record the SAME 199
// (261116_0003 P5 appended the two language-picker strings: 169 -> 171;
// 261116_0003 P6a appended the flat menus' "검색…" row label: 171 -> 172;
// 261116_0003 P7 appended the picker header's count phrase: 172 -> 173;
// 261116_0003 P9b-1 appended the 23 user-language surface strings: 173 -> 196;
// 261116_0003 P9b-3 U5 appended the picker AUTO chip label: 196 -> 197;
// 261116_0003 P9c-1b appended the 2 OpenAI declaration checklist strings,
// struct slots ahead of the AUTO chip so the English table keeps it last:
// 197 -> 199;
// 261121_0001 U-C (v0.10.9) appended the 4 reasoning/back-translation
// section strings right after back_translate_reference: 199 -> 203;
// 261121_0002 removed the dead SEC-M1 translate_truncated_notice field:
// 203 -> 202;
// 261121_0002 progress+cancel unit appended the 5 progress/cancel strings
// right after back_trans_section_original: 202 -> 207;
// 261122_0001 B-U2 inserted the 6 OpenAI profile strings immediately after
// back_trans_section_original, ahead of the progress/cancel run: 207 -> 213)
// (156 X-macro + the 4 v0.10.5 theme strings: MenuUiTheme/ThemeFluent/
// ThemeEditorial/ThemeMonolith + the 5 261108_0002 WS3 back-translation
// strings, the fifth being FIX-WS3B's BackTranslateReference). 261108_0002
// (FIX-R1): the 161 both mirrors carried was the pre-WS3 value, so they
// contradicted the EnumCount pin in the same
// function and could no longer catch anything; the authoritative invariant is
// now the sizeof static_assert in src/i18n.cpp (struct layout vs EnumCount),
// and these mirrors are the per-TU record that it held.
struct Req048R2LstrMirror {
    // 261121_0002: 203 -> 202 (the dead SEC-M1 translate_truncated_notice
    // field removed); 261121_0002 progress+cancel unit: 202 -> 207 (the 5
    // progress/cancel strings after back_trans_section_original);
    // 261122_0001 B-U2: 207 -> 213 (the 6 OpenAI profile strings inserted
    // immediately after back_trans_section_original, ahead of that run);
    // 261122_0002 Phase-2 i18n worker: 213 -> 221 (the 8 translation-card
    // editor + pin surface strings, inserted ahead of the AUTO chip);
    // 261122_0002 Phase-3 i18n worker: 221 -> 228 (the 7 settings-window
    // redesign strings, inserted ahead of the AUTO chip);
    // 261122_0002 Phase-3 i18n micro-pass: 228 -> 247 (the 19 settings-hub /
    // cheat-sheet strings, inserted ahead of the AUTO chip);
    // 261123_0001: 247 -> 248 (the 1 user-model load-failure hint string,
    // inserted ahead of the AUTO chip);
    // 261123_0001 Unit-C: 248 -> 249 (the 1 local-context checkbox string,
    // inserted ahead of the AUTO chip);
    // 261124_0001: 249 -> 251 (the 2 model-load-failed strings, inserted
    // ahead of the AUTO chip);
    // 261128_0001: 251 -> 269 (the 18 sampling-i18n strings, inserted
    // ahead of the AUTO chip).
    // 261128_0001 fix-r1: 269 -> 270 (the hotkey section-header string,
    // inserted ahead of the AUTO chip).
    // 261128_0001 fix-r1-remaining: 270 -> 274 (the 2 destructive confirm
    // bodies + the 2 hotkey re-apply failure strings, inserted ahead of the
    // AUTO chip).
    // 261128_0001 final-completion: 274 -> 275 (the 1 config save-failure
    // caption, inserted ahead of the AUTO chip).
    // 261204 SP1-09: 303 -> 304 (the 1 legacy-host system-prompt notice body,
    // inserted ahead of the AUTO chip).
    // 261206_0001 Wave 1C: 333 -> 361 (the 20 model-identity & prompt-editor-v3
    // strings, inserted ahead of the AUTO chip).
    // 261226_0001 FIX-1 F1: the 2 supporter-notice strings, inserted
    // ahead of the AUTO chip; 261226_0001 fix5b: 465 -> 467 (the 2 About
    // tutorial-rewatch strings, appended at the enum tail before
    // EnumCount); 261227 5B: 467 -> 470 (the 3 Wave 5 labels).
    // 261227 FR-5: replaced the stale 435 -> 444 stop.
    // 261229 W1: 470 -> 471 (the SystemPromptLoadDefault string, inserted
    // after SystemPromptModeBuiltin).
    // 261229_0003 R1 (fix 3): the tail PromptEmptyNotice field: 481 -> 482.
    // 261230: the four account-gate tail ids: 483 -> 490; the two
    // prompt-reference ids (SystemPromptLocalReferenceNote,
    // PromptReferenceSourceSlot): 490 -> 492.
    const wchar_t* f[450];
};

} // namespace req048_r2d_detail

void TestReq048R2GgufManager() {
    std::cout << "[RUN] Testing REQ-048 R2-D gguf model manager..." << std::endl;
    const int failures_before = g_failed_count;

    // ---- (a) i18n field-count mirror (REQ-060 total 156 after the
    // 261121_0002 SEC-M1 removal) ----------------
    static_assert(sizeof(req048_r2d_detail::Req048R2LstrMirror) % sizeof(const wchar_t*) == 0,
                  "REQ-048 R2-D: Req048R2LstrMirror must be an array of uniform pointers");
    constexpr std::size_t kR2dFieldCount =
        sizeof(req048_r2d_detail::Req048R2LstrMirror) / sizeof(const wchar_t*); // == 450 (270101 W1R-3A: 493 - 43 dead ids)
    // 261227 FR-5: the message below said "field count is 364"; the
    // asserted value was 467 before the 3 261227 5B ids and 470 before the
    // 261229 SystemPromptLoadDefault string.
    static_assert(kR2dFieldCount == 450,
                  "REQ-048 R2-D/REQ-050/REQ-051/UC/MD/REQ-060/v0.10.5-theme/261108_0002-WS3/261111_0001-U6/261116_0003-P5/261116_0003-P6a/261116_0003-P7/261116_0003-P9b-1/261116_0003-P9b3U5/261116_0003-P9c1b/261121_0001-U-C/261121_0002/261122_0001-BU2/261122_0002-P2/261122_0002-P3/261122_0002-P3MP/261123_0001/261123_0001-Ctx/261124_0001/261128_0001-sampling-i18n/261128_0001-fix-r1/261128_0001-fix-r1-remaining/261204-SP1-09/261206_0001-Wave1C/261229-W1: LocalizedStrings field count is 471 "
                  "(78 + 17 + 2 + 2 + 8 + 2 + 1 + 25 + 9 + 13 + 4 theme + 5 back-translation + 4 v0.10.9 U-C reasoning/back-trans section strings + 3 user-model + 2 language-picker + 1 P6a menu-search row + 1 P7 count phrase + 23 P9b-1 user-language strings + 1 P9b-3 U5 picker AUTO chip string + 2 P9c-1b OpenAI declaration checklist strings - 1 dead 261121_0002 SEC-M1 translate_truncated_notice string + 5 261121_0002 progress/cancel strings + 6 261122_0001-BU2 OpenAI profile strings + 8 261122_0002 Phase-2 translation-card editor strings + 7 261122_0002 Phase-3 settings-window redesign strings + 19 261122_0002 Phase-3 micro-pass strings + 1 261123_0001 user-model load-failure hint string + 1 261123_0001 Unit-C local-context checkbox string + 2 261124_0001 model-load-failed strings + 18 261128_0001 sampling-i18n strings + the 1 261128_0001 fix-r1 hotkey section-header string + the 4 261128_0001 fix-r1-remaining strings + the 1 261128_0001 final-completion save-failure string + the 1 261204 SP1-09 host-unsupported string + the 1 261205_0002 support string + the 27 261205_0002 prompt-editor-v2 strings + the 1 261205_0002 S6 model-identity string + the 20 261206_0001 Wave 1C strings) - update the i18n.cpp X-macro, "
                  "all 89 locale tables, AND this mirror");
    // Runtime record through a volatile (avoids C4127 under /W4), matching
    // the TestReq044I18nFieldOrder discipline.
    volatile std::size_t observed_field_count = kR2dFieldCount;
    volatile int observed_enum_count = static_cast<int>(StringId::EnumCount);
    // 261227 FR-5: both failure descriptions below said "364"; they now
    // report the live 470 (conditions unchanged).
    // 261229_0003 R1 (fix 3): the tail PromptEmptyNotice field/id: 481 -> 482.
    TEST_CHECK(observed_field_count == 450,
               "REQ-048 R2-D/REQ-050/REQ-051 (a): LocalizedStrings field count is 450");
    TEST_CHECK(observed_enum_count == 450,
               "REQ-048 R2-D/REQ-050/REQ-051 (a): StringId::EnumCount is 450 (struct fields == "
               "switch cases, through the REQ-060 load-mode/policy block, the v0.10.5 theme "
               "strings, the 261108_0002 WS3 back-translation ids, the 4 261121_0001 v0.10.9 "
               "U-C reasoning/back-trans section ids, the 261111_0001 U6 user-model ids, "
               "the 261116_0003 P5/P6a/P7 language-menu ids, the 23 P9b-1 user-language ids, "
               "the 2 P9c-1b OpenAI declaration checklist ids and "
               "the 1 P9b-3 U5 picker AUTO chip id, minus the 1 dead 261121_0002 SEC-M1 "
               "translate_truncated_notice id, plus the 5 261121_0002 progress/cancel ids, "
               "plus the 6 261122_0001 B-U2 OpenAI profile ids, plus the 8 261122_0002 "
               "Phase-2 translation-card editor ids, plus the 7 261122_0002 Phase-3 "
               "settings-window redesign ids, plus the 19 261122_0002 Phase-3 micro-pass "
               "ids, plus the 1 261123_0001 user-model load-failure hint id, plus the 1 "
               "261123_0001 Unit-C local-context checkbox id, plus the 1 261128_0001 "
               "fix-r1 hotkey section-header id, the 4 261128_0001 "
               "fix-r1-remaining ids, the 1 261128_0001 final-completion "
               "save-failure id and the 1 261204 SP1-09 host-unsupported id + the 1 261205_0002 heart-links id + the 27 261205_0002 prompt-editor-v2 ids + the 1 261205_0002 S6 model-identity id + the 20 261206_0001 Wave 1C ids)");

    // ---- (b) functional: validation + rename/delete round-trips ---------
    // Registry doc: one bundled (never listed/renamed/deleted) + two users.
    const std::string doc =
        "{\"schema_version\":1,\"models\":["
        "{\"id\":\"hymt2\",\"family\":\"ggml-translate\","
        "\"files\":[\"Hy-MT2-1.8B-Q8_0.gguf\"],\"origin\":\"bundled\"},"
        "{\"id\":\"user-alpha\",\"family\":\"ggml-translate\","
        "\"files\":[\"alpha.gguf\"],\"origin\":\"user\"},"
        "{\"id\":\"user-beta\",\"family\":\"ggml-translate\","
        "\"files\":[\"beta.gguf\"],\"origin\":\"user\"}"
        "]}";
    const auto loaded = engine_host_registry::ParseRegistryJson(doc);
    TEST_CHECK(loaded.status == engine_host_registry::LoadStatus::Ok,
               "REQ-048 R2-D (b): manager test registry parses Ok");
    engine_host_registry::Registry reg = loaded.registry; // working copy

    // Validation rules (REQ-048 R2-D): empty / length / separators /
    // whitespace / duplicate / self all pinned.
    TEST_CHECK(ValidateUserModelId("", reg, "user-alpha") == GgufModelIdError::Empty,
               "REQ-048 R2-D (b): empty new id rejected");
    TEST_CHECK(ValidateUserModelId(std::string(65, 'x'), reg, "user-alpha") ==
                   GgufModelIdError::TooLong,
               "REQ-048 R2-D (b): 65-char new id rejected (> 64)");
    TEST_CHECK(ValidateUserModelId(std::string(64, 'x'), reg, "user-alpha") ==
                   GgufModelIdError::Ok,
               "REQ-048 R2-D (b): exactly-64-char new id accepted");
    TEST_CHECK(ValidateUserModelId("has space", reg, "user-alpha") == GgufModelIdError::BadChars,
               "REQ-048 R2-D (b): whitespace in new id rejected");
    TEST_CHECK(ValidateUserModelId("a/b", reg, "user-alpha") == GgufModelIdError::BadChars,
               "REQ-048 R2-D (b): '/' separator rejected");
    TEST_CHECK(ValidateUserModelId("a\\b", reg, "user-alpha") == GgufModelIdError::BadChars,
               "REQ-048 R2-D (b): '\\\\' separator rejected");
    TEST_CHECK(ValidateUserModelId("a:b", reg, "user-alpha") == GgufModelIdError::BadChars,
               "REQ-048 R2-D (b): drive colon rejected");
    TEST_CHECK(ValidateUserModelId("user-beta", reg, "user-alpha") == GgufModelIdError::Duplicate,
               "REQ-048 R2-D (b): duplicate of another entry rejected");
    TEST_CHECK(ValidateUserModelId("user-alpha", reg, "user-alpha") == GgufModelIdError::Ok,
               "REQ-048 R2-D (b): current id passes (dialog no-ops new == old)");

    // User listing excludes bundled, registry order kept.
    const auto users = UserModelsOf(reg);
    TEST_CHECK(users.size() == 2 &&
                   users[0]->id == "user-alpha" && users[1]->id == "user-beta",
               "REQ-048 R2-D (b): UserModelsOf lists only the user-origin entries");

    // Rename -> serialize -> re-parse: id changes, files/origin ride along,
    // bundled + untouched user entries are preserved byte-for-byte.
    TEST_CHECK(RenameUserModelEntry(reg, "user-alpha", "user-gamma"),
               "REQ-048 R2-D (b): rename applies in memory");
    const std::string renamed_doc = engine_host_registry::SerializeRegistry(reg);
    TEST_CHECK(!renamed_doc.empty(), "REQ-048 R2-D (b): renamed registry serializes");
    const auto re_parsed = engine_host_registry::ParseRegistryJson(renamed_doc);
    TEST_CHECK(re_parsed.status == engine_host_registry::LoadStatus::Ok &&
                   re_parsed.registry.models.size() == 3,
               "REQ-048 R2-D (b): renamed registry round-trips (3 models)");
    if (re_parsed.status == engine_host_registry::LoadStatus::Ok) {
        const auto* gamma = re_parsed.registry.FindModel("user-gamma");
        TEST_CHECK(gamma != nullptr && gamma->origin == "user" &&
                       gamma->files.size() == 1 && gamma->files[0] == "alpha.gguf",
                   "REQ-048 R2-D (b): renamed id keeps files[] and origin");
        TEST_CHECK(re_parsed.registry.FindModel("user-alpha") == nullptr,
                   "REQ-048 R2-D (b): old id gone after rename");
        TEST_CHECK(re_parsed.registry.FindModel("user-beta") != nullptr,
                   "REQ-048 R2-D (b): untouched user entry preserved");
        const auto* bundled = re_parsed.registry.FindModel("hymt2");
        TEST_CHECK(bundled != nullptr && bundled->origin == "bundled" &&
                       bundled->files.size() == 1 &&
                       bundled->files[0] == "Hy-MT2-1.8B-Q8_0.gguf",
                   "REQ-048 R2-D (b): bundled entry preserved through rename");
    }
    // Rename guards.
    TEST_CHECK(!RenameUserModelEntry(reg, "hymt2", "bundled-new"),
               "REQ-048 R2-D (b): renaming a bundled entry refused");
    TEST_CHECK(!RenameUserModelEntry(reg, "user-beta", "user-gamma"),
               "REQ-048 R2-D (b): rename onto an existing id refused");
    TEST_CHECK(!RenameUserModelEntry(reg, "missing-id", "whatever"),
               "REQ-048 R2-D (b): renaming an unknown id refused");

    // Delete -> serialize -> re-parse: entry removed, bundled survives.
    TEST_CHECK(RemoveUserModelEntry(reg, "user-beta"),
               "REQ-048 R2-D (b): delete applies in memory");
    TEST_CHECK(!RemoveUserModelEntry(reg, "hymt2"),
               "REQ-048 R2-D (b): deleting a bundled entry refused");
    const std::string deleted_doc = engine_host_registry::SerializeRegistry(reg);
    const auto re_parsed2 = engine_host_registry::ParseRegistryJson(deleted_doc);
    TEST_CHECK(re_parsed2.status == engine_host_registry::LoadStatus::Ok &&
                   re_parsed2.registry.models.size() == 2,
               "REQ-048 R2-D (b): deleted registry round-trips (2 models)");
    if (re_parsed2.status == engine_host_registry::LoadStatus::Ok) {
        TEST_CHECK(re_parsed2.registry.FindModel("user-beta") == nullptr,
                   "REQ-048 R2-D (b): deleted user entry gone");
        TEST_CHECK(re_parsed2.registry.FindModel("user-gamma") != nullptr,
                   "REQ-048 R2-D (b): remaining user entry survives deletion");
        TEST_CHECK(re_parsed2.registry.FindModel("hymt2") != nullptr,
                   "REQ-048 R2-D (b): bundled entry survives deletion");
    }

    // ---- (c) manager template linkage + production item set -------------
    // REQ-060: 8 items (2 add buttons + list + empty + 4 action buttons),
    // dialog 284x112. The byte-walk pins the exact ids/geometry/titles the
    // Windows DLGITEMTEMPLATE parser consumes (the req048_detail readers from
    // req048_template_tests.inc, included earlier in this TU).
    // 261227 P1-17: the top-row pair is 131 DLU wide each (8+131 / 145+131 =
    // the 276 DLU right margin) and the list + empty placeholder carry cx=268,
    // so the widened 284-DLU shell no longer leaves a 50-DLU dead right band.
    {
        const UiLocale tpl_locale = I18n::GetCurrentLocale();
        I18n::SetLocale(UiLocale::Korean); // add-button + manager labels
        using namespace req048_detail;
        TemplateBuilder tb;
        tb.Begin(L"probe", 284, 112, /*itemCount=*/8);
        BuildGgufManagerTemplate(tb);
        const BYTE* base = reinterpret_cast<const BYTE*>(tb.Get());
        TEST_CHECK(base != nullptr, "REQ-060 (c): manager template buffer non-null");
        if (base) {
            const WORD cdit = ReadWord(base, 8);
            TEST_CHECK(cdit == 8,
                       "REQ-060 (c): manager template emits 8 items (add-file + add-HF "
                       "+ list + empty + rename + delete + activate + close)");
            // Expected items in emission order: id, x, y, cx, cy, title.
            const WORD kMgrStaticCls = 0x0082;
            const WORD kMgrBtnCls = 0x0080;
            const WORD kMgrListCls = 0x0083;
            struct Exp { WORD id; WORD cls; short x, y, cx, cy; std::wstring title; };
            const Exp kExp[] = {
                {4104, kMgrBtnCls,    8,   5, 131, 13, L"파일에서 추가…"},
                {4105, kMgrBtnCls,    145, 5, 131, 13, L"Hugging Face에서 추가…"},
                {4100, kMgrListCls,   8,   22, 268, 58, L""},
                {4101, kMgrStaticCls, 8,   22, 268, 58,
                 I18n::Get(StringId::GgufManagerEmpty)},
                {4102, kMgrBtnCls,    8,   86, 60, 13,
                 I18n::Get(StringId::GgufManagerRename)},
                {4103, kMgrBtnCls,    76,  86, 60, 13,
                 I18n::Get(StringId::GgufManagerDelete)},
                // 261129_0001: the slot holds [모델 설정] (id GgufManagerActivate
                // Model), formerly the [로드 방식 전환] residency toggle — same
                // id value 4106, same rect, new caption.
                {4106, kMgrBtnCls,    144, 86, 62, 13,
                 I18n::Get(StringId::GgufManagerActivateModel)},
                {IDCANCEL, kMgrBtnCls, 212, 86, 62, 13,
                 I18n::Get(StringId::GgufManagerClose)},
            };
            size_t off = 18; // header: style(4) exstyle(4) cdit(2) x y cx cy
            off += 2;        // menu
            off += 2;        // windowClass
            off += 2 * (1 + std::wstring(L"probe").size()); // title + NUL
            off += 2;        // pointsize
            off += 2 * (1 + std::wstring(L"Segoe UI").size()); // font + NUL
            bool walk_ok = true;
            for (WORD iItem = 0; iItem < cdit && iItem < 8; ++iItem) {
                off += (4 - off % 4) % 4; // DWORD-align relative to the template
                const Exp& e = kExp[iItem];
                const WORD id = ReadWord(base, off + 16);
                const WORD cls = ReadWord(base, off + 20);
                const short x = static_cast<short>(ReadWord(base, off + 8));
                const short y = static_cast<short>(ReadWord(base, off + 10));
                const short cx = static_cast<short>(ReadWord(base, off + 12));
                const short cy = static_cast<short>(ReadWord(base, off + 14));
                size_t toff = off + 22; // fixed part 18 + class array 4
                const std::wstring title = ReadString(base, &toff);
                if (id != e.id || cls != e.cls || x != e.x || y != e.y ||
                    cx != e.cx || cy != e.cy || title != e.title) {
                    walk_ok = false;
                    break;
                }
                off = toff + 2; // creation-data count WORD
            }
            TEST_CHECK(walk_ok,
                       "REQ-060 (c): manager template items 1:1 — add-file/add-HF "
                       "buttons on the top row, four action buttons on the bottom row (8 items)");
            TEST_CHECK(off == tb.size(),
                       "REQ-060 (c): manager template walk consumed exactly size() bytes");
        }
        I18n::SetLocale(tpl_locale); // suite-state hygiene
    }

    // ---- (c2) REQ-050: the HF add-dialog template (5 items) -------------
    {
        const UiLocale tpl_locale = I18n::GetCurrentLocale();
        I18n::SetLocale(UiLocale::English); // DialogOk/Cancel reference
        using namespace req048_detail;
        TemplateBuilder tb;
        tb.Begin(L"probe", 262, 92, /*itemCount=*/5);
        BuildHfAddTemplate(tb);
        const auto* dt = tb.Get();
        TEST_CHECK(dt != nullptr && dt->cdit == 5,
                   "REQ-050 (c2): HF add template emits 5 items (URL label + URL edit "
                   "+ status + Download(IDOK) + Cancel(IDCANCEL))");
        const BYTE* base = reinterpret_cast<const BYTE*>(tb.Get());
        if (base) {
            const WORD kHfStaticCls = 0x0082;
            const WORD kHfEditCls = 0x0081;
            const WORD kHfBtnCls = 0x0080;
            struct Exp { WORD id; WORD cls; short x, y, cx, cy; std::wstring title; };
            const Exp kExp[] = {
                {4300, kHfStaticCls, 8,   6,  140, 9,
                 I18n::Get(StringId::HfUrlLabel)},
                {4301, kHfEditCls,   8,   17, 246, 12, L""},
                {4302, kHfStaticCls, 8,   52, 246, 9,  L""},
                {IDOK, kHfBtnCls,    118, 68, 64,  13,
                 I18n::Get(StringId::DialogOk)},
                {IDCANCEL, kHfBtnCls, 190, 68, 64, 13,
                 I18n::Get(StringId::DialogCancel)},
            };
            size_t off = 18 + 2 + 2;
            off += 2 * (1 + std::wstring(L"probe").size());
            off += 2;
            off += 2 * (1 + std::wstring(L"Segoe UI").size());
            bool walk_ok = true;
            bool scroll_ok = true;
            for (WORD iItem = 0; iItem < 5; ++iItem) {
                off += (4 - off % 4) % 4;
                const Exp& e = kExp[iItem];
                // REQ-050 (single-line edit limits): the URL EDIT (4301) must
                // carry ES_AUTOHSCROLL (0x0080) — without it a single-line
                // EDIT rejects input beyond its visible width (device-
                // confirmed: a 110-char URL truncated at ~76 on paste).
                // EDT style DWORD = 0x50810000 (+0x0080 -> 0x50810080).
                if (e.id == 4301) {
                    scroll_ok = req048_detail::ReadDword(base, off) == 0x50810080u;
                }
                if (ReadWord(base, off + 16) != e.id ||
                    ReadWord(base, off + 20) != e.cls ||
                    static_cast<short>(ReadWord(base, off + 8)) != e.x ||
                    static_cast<short>(ReadWord(base, off + 10)) != e.y ||
                    static_cast<short>(ReadWord(base, off + 12)) != e.cx ||
                    static_cast<short>(ReadWord(base, off + 14)) != e.cy) {
                    walk_ok = false;
                    break;
                }
                size_t toff = off + 22;
                if (ReadString(base, &toff) != e.title) {
                    walk_ok = false;
                    break;
                }
                off = toff + 2;
            }
            TEST_CHECK(walk_ok,
                       "REQ-050 (c2): HF add template items 1:1 — URL edit w=246, "
                       "Download(IDOK)/Cancel reuse DialogOk/DialogCancel");
            TEST_CHECK(scroll_ok,
                       "REQ-050 (c2): the URL edit carries ES_AUTOHSCROLL (0x50810080) "
                       "so long model URLs paste in full");
            TEST_CHECK(off == tb.size(),
                       "REQ-050 (c2): HF add template walk consumed exactly size() bytes");
        }
        I18n::SetLocale(tpl_locale); // suite-state hygiene
    }

    // ---- (d) i18n runtime pins (ko translated / en placeholder) ---------
    const UiLocale initial_locale = I18n::GetCurrentLocale();
    I18n::SetLocale(UiLocale::Korean);
    TEST_CHECK(I18n::Get(StringId::MenuManageGgufModels) == L"모델 관리…",
               "REQ-048 R2-D (d): ko MenuManageGgufModels designated-init mapping intact");
    TEST_CHECK(I18n::Get(StringId::GgufManagerTitle) == L"사용자 모델 관리",
               "REQ-048 R2-D (d): ko GgufManagerTitle designated-init mapping intact");
    // REQ-050: the merged-manager add row + HF dialog Korean references.
    TEST_CHECK(I18n::Get(StringId::GgufManagerAddFile) == L"파일에서 추가…",
               "REQ-050 (d): ko GgufManagerAddFile is the designer reference");
    TEST_CHECK(I18n::Get(StringId::GgufManagerAddHf) == L"Hugging Face에서 추가…",
               "REQ-050 (d): ko GgufManagerAddHf is the designer reference");
    TEST_CHECK(I18n::Get(StringId::HfAddTitle) == L"Hugging Face 모델 추가",
               "REQ-050 (d): ko HfAddTitle is the designer reference");
    TEST_CHECK(I18n::Get(StringId::HfUrlLabel) == L"모델 URL",
               "REQ-050 (d): ko HfUrlLabel is the designer reference");
    TEST_CHECK(I18n::Get(StringId::HfDownloading) == L"다운로드 중…",
               "REQ-050 (d): ko HfDownloading is the designer reference");
    TEST_CHECK(I18n::Get(StringId::HfFailed) == L"다운로드에 실패했습니다.",
               "REQ-050 (d): ko HfFailed is the designer reference");
    TEST_CHECK(I18n::Get(StringId::HfInvalidUrl) ==
                   L"huggingface.co 모델 주소를 입력하세요 (…/resolve/main/파일.gguf 또는 모델 페이지 주소)",
               "REQ-050 (d): ko HfInvalidUrl is the designer reference");
    TEST_CHECK(I18n::Get(StringId::HfDone) == L"등록되었습니다.",
               "REQ-050 (d): ko HfDone is the designer reference");
    I18n::SetLocale(UiLocale::English);
    TEST_CHECK(I18n::Get(StringId::GgufManagerEmpty) == L"No user models registered.",
               "REQ-048 R2-D (d): en GgufManagerEmpty tail field intact");
    TEST_CHECK(I18n::Get(StringId::GgufManagerClose) == L"Close",
               "REQ-048 R2-D (d): en GgufManagerClose tail field intact");
    TEST_CHECK(I18n::Get(StringId::GgufManagerAddFile) == L"Add from file…",
               "REQ-050 (d): en GgufManagerAddFile tail field intact");
    TEST_CHECK(I18n::Get(StringId::HfInvalidUrl) ==
                   L"Enter a huggingface.co model URL (resolve, blob, or model page)",
               "REQ-050 (d): en HfInvalidUrl tail field intact");
    I18n::SetLocale(initial_locale); // suite-state hygiene

    // ---- (e) structural pins --------------------------------------------
    const std::filesystem::path tray_cpp = ResolveRepoFile(L"src\\ui\\tray.cpp");
    if (tray_cpp.empty()) {
        std::cout << "[SKIP] src/ui/tray.cpp not resolvable; REQ-048 R2-D (e) tray pins skipped."
                  << std::endl;
    } else {
        std::ifstream in(tray_cpp, std::ios::binary);
        const std::string src((std::istreambuf_iterator<char>(in)),
                              std::istreambuf_iterator<char>());
        // REQ-050: the browse row is merged into this single manager row —
        // the menu no longer appends ID_TRAY_BROWSE_GGUF (the constant stays
        // defined so the frozen 2010~2014 band numbering is untouched).
        TEST_CHECK(src.find("MF_STRING, ID_TRAY_BROWSE_GGUF") == std::string::npos,
                   "REQ-050 (e): the standalone browse row is gone from the menu");
        // 261226_0001 T1-IA: the manager row LEFT the tray with every other
        // engine-management entry; the single manager surface is Hub > Engines
        // & Models, and the deferred WM_APP+0x501 open stays (the worker's
        // LocalModelMissing path still needs it).
        TEST_CHECK(src.find("MF_STRING, ID_TRAY_MANAGE_GGUF") == std::string::npos,
                   "261226 t1-ia (e): the tray no longer renders a model-manager row");
        // The new row is a PLAIN item (no radio) with its own ID below 2020.
        TEST_CHECK(src.find("ID_TRAY_MANAGE_GGUF = 2015") != std::string::npos,
                   "REQ-048 R2-D (e): tray manage-models row uses its own ID (2015)");
        TEST_CHECK(src.find("StringId::MenuManageGgufModels") == std::string::npos,
                   "261226 t1-ia (e): the tray label for the manager is retired with "
                   "its row (the hub button owns the caption)");
        // REQ-050: the menu wires no on_browse_gguf callback anymore (the
        // file-picker pipeline reaches the manager through the add_from_file
        // argument; see the main.cpp pins below).
        TEST_CHECK(src.find("on_browse_gguf") == std::string::npos,
                   "REQ-050 (e): tray.cpp no longer dispatches an on_browse_gguf callback");
        // Frozen 4-way radio contract (REQ-046) untouched by the new row.
        TEST_CHECK(src.find("ID_TRAY_ENGINE_GOOGLE = 2010") != std::string::npos &&
                       src.find("ID_TRAY_ENGINE_LOCAL = 2011") != std::string::npos &&
                       src.find("ID_TRAY_ENGINE_OPENAI = 2012") != std::string::npos &&
                       src.find("ID_TRAY_ENGINE_USER_GGUF = 2013") != std::string::npos &&
                       src.find("ID_TRAY_BROWSE_GGUF = 2014") != std::string::npos,
                   "REQ-048 R2-D (e): frozen 4-way radio band 2010~2014 intact");
        // Deferred open: same modality-avoidance contract as WM_APP+0x500.
        TEST_CHECK(src.find("WM_APP + 0x501") != std::string::npos,
                   "REQ-048 R2-D (e): tray dispatches the deferred WM_APP+0x501 open");
        // REQ-050 user items 3-1/3-2: the checkable 사용자 선택(.gguf) entry
        // is appended ONLY while a user model is registered (menu with no
        // model = manager row only), and the " - <stem>" suffix rides the
        // label regardless of the checked engine (the old pref==3 gate and
        // the "(미등록)" placeholder are gone). REQ-056: the guard reads the
        // menu-build-time local the resolver just derived (no cached member).
        TEST_CHECK(src.find("if (!view.user_model_stem.empty())") != std::string::npos,
                   "REQ-050 (e) 3-1: the user-gguf append is gated on a registered model");
        TEST_CHECK(src.find("if (pref == 3)") == std::string::npos,
                   "REQ-050 (e) 3-2: the stem suffix is no longer gated on pref==3 (the "
                   "'(미등록)' placeholder id is gone since 270101 W1R-3A)");
        // Ordering: the registration guard opens before the separator join,
        // which precedes the ID_TRAY_ENGINE_USER_GGUF append: the entry is
        // built INSIDE the guard (frozen radio ID, conditional append). Fix
        // R14-10: the join separator is the hyphen form (em-dash banned in
        // user-facing output); the pin tracks the code's literal.
        const size_t guard_pos = src.find("if (!view.user_model_stem.empty())");
        const size_t join_pos = src.find("user_gguf_label += L\" - \"");
        const size_t append_pos = src.find("ID_TRAY_ENGINE_USER_GGUF, user_gguf_label.c_str()");
        TEST_CHECK(guard_pos != std::string::npos && join_pos != std::string::npos &&
                       append_pos != std::string::npos && guard_pos < join_pos &&
                       join_pos < append_pos,
                   "REQ-050 (e) 3-1/3-2: label join + radio append live inside the registration guard");
        // REQ-056: the menu derives both values from the resolver's view at
        // build time — no cached copies remain in the tray.
        TEST_CHECK(src.find("resolver_ ? resolver_() : EngineMenuView{}") != std::string::npos,
                   "REQ-056: ShowContextMenu derives the engine-menu view from the resolver");
    }

    const std::filesystem::path main_cpp = ResolveRepoFile(L"src\\main.cpp");
    if (main_cpp.empty()) {
        std::cout << "[SKIP] src/main.cpp not resolvable; REQ-048 R2-D (e) main pins skipped."
                  << std::endl;
    } else {
        std::ifstream in(main_cpp, std::ios::binary);
        const std::string src((std::istreambuf_iterator<char>(in)),
                              std::istreambuf_iterator<char>());
        // 270101 WAVE-D Phase 3: the id band moved to src/app_controller.hpp.
        std::string ctrl_hpp;
        const bool ctrl_read = ReadRepoSrc(L"src\\app_controller.hpp", ctrl_hpp);
        TEST_CHECK(ctrl_read && ctrl_hpp.find("kMsgOpenGgufManager = WM_APP + 0x501") != std::string::npos,
                   "REQ-048 R2-D (e): app_controller.hpp defines kMsgOpenGgufManager = WM_APP + 0x501");
        TEST_CHECK(src.find("g_open_gguf_model_manager") != std::string::npos,
                   "REQ-048 R2-D (e): main.cpp publishes the open+refresh coordinator");
        TEST_CHECK(src.find("ShowGgufModelManagerDialog") != std::string::npos,
                   "REQ-048 R2-D (e): main.cpp opens the manager dialog on the GUI thread");
        // REQ-050: the INV-B3 empty-registry path now defers the merged
        // manager open (pure (0,0) wake-up) instead of running the picker
        // inline, and the file-picker pipeline travels into the manager as
        // the add_from_file callback.
        TEST_CHECK(src.find("user_gguf selected but no model registered; opening model manager") !=
                       std::string::npos,
                   "REQ-050 (e): INV-B3 (no model registered) routes into the merged manager");
        TEST_CHECK(src.find("RegisterUserGgufModel(config, engine)") != std::string::npos,
                   "REQ-050 (e): the file-picker registration pipeline is still the add-from-file body");
        const size_t invb3_pos = src.find("opening model manager");
        const size_t invb3_post = src.find("kMsgOpenGgufManager", invb3_pos);
        TEST_CHECK(invb3_pos != std::string::npos && invb3_post != std::string::npos &&
                       invb3_pos < invb3_post,
                   "REQ-050 (e): INV-B3 posts kMsgOpenGgufManager (deferred open contract)");
        // REQ-050 user items 3-1/3-2: the stem is resolved whenever a user
        // model is REGISTERED — no longer only when the user-model engine is
        // the preferred one — so the tray can render the checkable entry and
        // its stem under ANY checked engine.
        TEST_CHECK(src.find("if (!config.user_model_id.empty())") != std::string::npos &&
                       src.find("\"user_gguf\" && !config.user_model_id.empty()") ==
                           std::string::npos,
                   "REQ-050 (e) 3-1/3-2: main.cpp resolves the stem for any registered user model "
                   "(engine_type gate dropped)");
        // REQ-050 Q2 (real-device finding, one-shot entry): with the binding
        // EMPTY (config reset/deleted, or cleared after registration) the
        // stem falls back to the FIRST origin=="user" registry entry — both
        // in refresh_tray (so 3-1's conditional append keeps the checkable
        // entry visible) and in the engine-select coordinator (so clicking
        // it BINDS via SetUserModelId(fallback_id) + the user_gguf switch);
        // the INV-B3 manager open only runs when NO user model is registered
        // at all (the "no model registered" log is reached solely after the
        // fallback scan came up empty).
        TEST_CHECK(src.find("emebalachat::GgufFileStem(m.files[0]);") != std::string::npos,
                   "REQ-050 (e) Q2: refresh_tray falls back to the first origin==\"user\" entry "
                   "for the stem when the binding is empty");
        // REQ-051 U-2 added a THIRD site: the shared ResolveUserModelStem
        // helper (main.cpp anon namespace) performs the same first
        // origin=="user" scan for the ENGINE display stem, so the tooltip/
        // log engine name and the tray label can never disagree.
        // 261128_0001 fix-r1-remaining (R1-23) added the FOURTH: the hub
        // apply's user_gguf arm binds through the same fallback before it
        // offers the manager. The pin's intent — every user-model consumer
        // carries the fallback — holds at 4.
        {
            size_t scan_pos = src.find("m.origin == \"user\" && !m.files.empty()");
            int scans = 0;
            while (scan_pos != std::string::npos) {
                ++scans;
                scan_pos = src.find("m.origin == \"user\" && !m.files.empty()", scan_pos + 1);
            }
            TEST_CHECK(scans == 4,
                       "REQ-050 (e) Q2: the origin==\"user\" fallback scan exists in BOTH "
                       "refresh_tray and the engine-select coordinator, plus the REQ-051 U-2 "
                       "ResolveUserModelStem helper and the R1-23 hub apply bind fallback "
                       "(4 sites)");
        }
        TEST_CHECK(src.find("config.SetUserModelId(fallback_id)") != std::string::npos,
                   "REQ-050 (e) Q2: clicking the checkable entry with an empty binding binds the "
                   "first registered user model (SetUserModelId)");
        {
            const size_t bind_pos = src.find("config.SetUserModelId(fallback_id)");
            const size_t invb3_log = src.find("user_gguf selected but no model registered");
            TEST_CHECK(bind_pos != std::string::npos && invb3_log != std::string::npos &&
                           bind_pos < invb3_log,
                       "REQ-050 (e) Q2: the fallback bind precedes the INV-B3 manager-open log "
                       "(manager only when NO user model is registered)");
        }
    }

    const std::filesystem::path mgr_cpp = ResolveRepoFile(L"src\\ui\\gguf_model_manager_window.cpp");
    if (mgr_cpp.empty()) {
        std::cout << "[SKIP] src/ui/gguf_model_manager_window.cpp not resolvable; "
                     "REQ-048 R2-D (e) manager pins skipped." << std::endl;
    } else {
        std::ifstream in(mgr_cpp, std::ios::binary);
        const std::string src((std::istreambuf_iterator<char>(in)),
                              std::istreambuf_iterator<char>());
        TEST_CHECK(src.find("TemplateBuilder") != std::string::npos,
                   "REQ-048 R2-D (e): manager window reuses the REQ-048 P2 TemplateBuilder");
        TEST_CHECK(src.find("SerializeRegistry") != std::string::npos,
                   "REQ-048 R2-D (e): manager persists through the REQ-045 registry writer");
        TEST_CHECK(src.find("SetUserModelId") != std::string::npos,
                   "REQ-048 R2-D (e): manager tracks config.user_model_id across renames/deletes");
        TEST_CHECK(src.find("BuildGgufManagerTemplate") != std::string::npos,
                   "REQ-048 R2-D (e): manager template emission split for the unit suite");
        // REQ-050: the HF download path — WinHTTP, runtime progress bar,
        // value-only worker posts, and the fail-closed URL gate.
        TEST_CHECK(src.find("WinHttpOpen") != std::string::npos &&
                       src.find("WINHTTP_FLAG_SECURE") != std::string::npos,
                   "REQ-050 (e): HF download uses WinHTTP with the secure flag");
        TEST_CHECK(src.find("PROGRESS_CLASSW") != std::string::npos &&
                       src.find("InitCommonControlsEx") != std::string::npos,
                   "REQ-050 (e): HF dialog creates the progress bar at runtime");
        TEST_CHECK(src.find("kHfMsgDone") != std::string::npos &&
                       src.find("std::thread(HfDownloadWorker") != std::string::npos,
                   "REQ-050 (e): the download pumps on a worker thread with value-only posts");
        TEST_CHECK(src.find("IsHfResolveUrl") != std::string::npos &&
                       src.find("https://huggingface.co/") != std::string::npos,
                   "REQ-050 (e): the fail-closed huggingface.co resolve-URL gate is wired");
    }

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] REQ-048 R2-D gguf model manager checks passed." << std::endl;
    } else {
        std::cout << "[FAIL] REQ-048 R2-D gguf model manager checks: "
                  << (g_failed_count - failures_before) << " check(s) failed." << std::endl;
    }
}


// ---------------------------------------------------------------------------
// REQ-048 R2-F (user directive) + REQ-050 tail extension + REQ-051: the
// most-recent StringIds (the gguf manager family + the REQ-050 dialog OK/
// Cancel pair + the 8 merged-manager/HF strings + the 2 OpenAI cue-banner
// hints + the REQ-051 OpenAI delete-button caption, indices 78..109) must be
// REAL translations in every one of the 37 supported locales — no English
// passthrough.
// Language-level English fallback exists only for UNSUPPORTED languages; a
// supported locale that shows English for a shipped string is a defect (the
// REQ-045/047 backlog shipped exactly that way, which this gate now prevents
// from recurring).
// ---------------------------------------------------------------------------

void TestReq048R2I18nCoverage() {
    std::cout << "[RUN] Testing REQ-048 R2 recent-field translation coverage..." << std::endl;
    const int failures_before = g_failed_count;
    const UiLocale initial = I18n::GetCurrentLocale();

    I18n::SetLocale(UiLocale::English);
    std::wstring en[32];
    const int first = static_cast<int>(StringId::MenuManageGgufModels);
    const int last = static_cast<int>(StringId::OpenAiDeleteSettings); // REQ-051 tail (through the delete-button caption)
    for (int id = first; id <= last; ++id) {
        en[id - first] = I18n::Get(static_cast<StringId>(id));
    }

    int english_copy = 0;
    for (int li = static_cast<int>(UiLocale::Korean);
         li <= static_cast<int>(UiLocale::Burmese); ++li) {
        if (li == static_cast<int>(UiLocale::English)) continue; // the reference itself
        I18n::SetLocale(static_cast<UiLocale>(li));
        for (int id = first; id <= last; ++id) {
            if (I18n::Get(static_cast<StringId>(id)) == en[id - first]) ++english_copy;
        }
    }
    I18n::SetLocale(initial); // suite-state hygiene
    TEST_CHECK(english_copy == 0,
               "REQ-048 R2-F/R4 + REQ-050 + REQ-051: the 32 recent strings (manager family through "
               "OpenAiDeleteSettings) are translated in all 37 locales (zero English-identical fields)");

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] REQ-048 R2 recent-field translation coverage passed." << std::endl;
    } else {
        std::cout << "[FAIL] REQ-048 R2 i18n coverage: "
                  << (g_failed_count - failures_before) << " check(s) failed." << std::endl;
    }
}

// ---------------------------------------------------------------------------
// REQ-050: the Hugging Face resolve-URL gate — the headless-logic proof for
// the [Hugging Face에서 추가…] download path. The validator is https-only and
// host-pinned, so a local mock server can never impersonate huggingface.co;
// these pins therefore cover the URL acceptance/rejection matrix and the
// filename derivation, while a REAL-network download against huggingface.co
// stays a manual QA item. The download worker itself (WinHTTP streaming,
// progress, cancel, 20 GB cap) is GUI-threaded and pinned structurally in
// TestReq048R2GgufManager (e).
// ---------------------------------------------------------------------------

void TestReq050HfUrlGate() {
    std::cout << "[RUN] Testing REQ-050 HF resolve-URL gate + filename derivation..."
              << std::endl;
    const int failures_before = g_failed_count;

    // ---- acceptance matrix (the exact shapes the dialog must allow) -------
    TEST_CHECK(IsHfResolveUrl("https://huggingface.co/a/b/resolve/main/m.gguf"),
               "REQ-050: canonical repo/revision/file resolve URL accepted");
    TEST_CHECK(IsHfResolveUrl("https://huggingface.co/user/repo/resolve/v1.0/"
                              "model-Q8_0.gguf"),
               "REQ-050: nested repo path + tagged revision accepted");
    TEST_CHECK(IsHfResolveUrl("https://huggingface.co/a/resolve/main/m.gguf"),
               "REQ-050: single-segment repo accepted");

    // ---- rejection matrix (fail-closed; nothing else may reach WinHTTP) ----
    TEST_CHECK(!IsHfResolveUrl("http://huggingface.co/a/b/resolve/main/m.gguf"),
               "REQ-050: http:// (no TLS) rejected");
    TEST_CHECK(!IsHfResolveUrl("https://evil.com/huggingface.co/a/b/resolve/main/m.gguf"),
               "REQ-050: foreign host with the HF path in it rejected");
    TEST_CHECK(!IsHfResolveUrl("https://huggingface.co.evil.com/a/resolve/main/m.gguf"),
               "REQ-050: lookalike host rejected");
    TEST_CHECK(!IsHfResolveUrl("https://HuggingFace.co/a/b/resolve/main/m.gguf"),
               "REQ-050: case-folded host rejected (pinned, case-sensitive)");
    TEST_CHECK(!IsHfResolveUrl("https://huggingface.co/a/b/blob/main/m.gguf"),
               "REQ-050: /blob/ page URL rejected (only /resolve/ files)");
    TEST_CHECK(!IsHfResolveUrl("https://huggingface.co/a/b/resolve/main/m.gguf?download=true"),
               "REQ-050: query string rejected");
    TEST_CHECK(!IsHfResolveUrl("https://huggingface.co/a/b/resolve/main/m.gguf#frag"),
               "REQ-050: fragment rejected");
    TEST_CHECK(!IsHfResolveUrl("https://huggingface.co/a/b/resolve/main/"),
               "REQ-050: trailing slash (empty last segment) rejected");
    TEST_CHECK(!IsHfResolveUrl("https://huggingface.co/a/b/resolve//m.gguf"),
               "REQ-050: empty revision rejected");
    TEST_CHECK(!IsHfResolveUrl("https://huggingface.co/a/b/resolve/main"),
               "REQ-050: revision-only (no file path) rejected");
    TEST_CHECK(!IsHfResolveUrl("https://huggingface.co//resolve/main/m.gguf"),
               "REQ-050: empty repo rejected");
    TEST_CHECK(!IsHfResolveUrl("https://huggingface.co/a/b/resolve/main/../m.gguf"),
               "REQ-050: dot-dot segment rejected");
    TEST_CHECK(!IsHfResolveUrl("https://huggingface.co/a/b/resolve/main/./m.gguf"),
               "REQ-050: dot segment rejected");
    TEST_CHECK(!IsHfResolveUrl("huggingface.co/a/b/resolve/main/m.gguf"),
               "REQ-050: scheme-less string rejected");
    TEST_CHECK(!IsHfResolveUrl("https://huggingface.co/"),
               "REQ-050: bare host rejected");
    TEST_CHECK(!IsHfResolveUrl(""),
               "REQ-050: empty string rejected");

    // ---- filename derivation ----------------------------------------------
    std::string name;
    TEST_CHECK(HfResolveFilename("https://huggingface.co/a/b/resolve/main/m.gguf", &name) &&
                   name == "m.gguf",
               "REQ-050: filename derived from the last path segment");
    TEST_CHECK(HfResolveFilename(
                   "https://huggingface.co/user/repo/resolve/v1.0/Model Q4_K_M.gguf",
                   &name) && name == "Model Q4_K_M.gguf",
               "REQ-050: filename with spaces preserved (legal bare filename)");
    TEST_CHECK(HfResolveFilename(
                   "https://huggingface.co/a/resolve/main/모델.gguf", &name) &&
                   name == "모델.gguf",
               "REQ-050: non-ASCII filename preserved (registration pipeline allows it)");
    TEST_CHECK(!HfResolveFilename("https://huggingface.co/a/resolve/main/", &name),
               "REQ-050: empty filename rejected");
    TEST_CHECK(!HfResolveFilename("https://huggingface.co/a/resolve/main/..", &name),
               "REQ-050: '..' as the last segment rejected");
    TEST_CHECK(!HfResolveFilename("https://huggingface.co/a/b/blob/main/m.gguf", &name),
               "REQ-050: derivation refuses a /blob/ URL even when the last segment is clean");
    TEST_CHECK(!HfResolveFilename("http://huggingface.co/a/resolve/main/m.gguf", &name),
               "REQ-050: derivation refuses a non-HTTPS URL even when the segment is clean");
    TEST_CHECK(!HfResolveFilename(
                   "https://huggingface.co/a/resolve/main/" +
                   std::string(201, 'x'), &name),
               "REQ-050: over-long filename rejected (kHfMaxFilenameLen=200 ceiling)");
    // out == nullptr is a safe no-op false (defensive API contract).
    TEST_CHECK(!HfResolveFilename("https://huggingface.co/a/resolve/main/m.gguf",
                                  nullptr),
               "REQ-050: null out-parameter rejected without writing");

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] REQ-050 HF resolve-URL gate checks passed." << std::endl;
    } else {
        std::cout << "[FAIL] REQ-050 HF URL gate: "
                  << (g_failed_count - failures_before) << " check(s) failed."
                  << std::endl;
    }
}

// ---------------------------------------------------------------------------
// REQ-060 (fix round): the two pure GGUF-manager helpers the duplicate scan
// and the policy suffix ride on — ManagerDuplicateStem (the ".gguf" tail +
// "_<digits>" copy-suffix normalization) and ManagerPolicySuffixId (sticky ->
// GgufPolicySticky, everything else -> GgufPolicyEvict). The grouping caller
// (ScanModelDuplicates) additionally requires an exact byte-size match; that
// condition is a GUI-threaded scan concern, so it is pinned as a source check
// here rather than exercised at runtime.
// ---------------------------------------------------------------------------

void TestReq060ManagerHelpers() {
    std::cout << "[RUN] Testing REQ-060 manager helper units (duplicate stem + policy suffix)..."
              << std::endl;
    const int failures_before = g_failed_count;

    // ---- ManagerDuplicateStem ----------------------------------------------
    TEST_CHECK(ManagerDuplicateStem("MiLMMT-46-4B_2.gguf") == "MiLMMT-46-4B",
               "REQ-060: _N copy suffix stripped after the .gguf tail");
    TEST_CHECK(ManagerDuplicateStem("MiLMMT-46-4B.gguf") == "MiLMMT-46-4B",
               "REQ-060: bare .gguf tail stripped, no copy suffix");
    TEST_CHECK(ManagerDuplicateStem("model.GGUF") == "model",
               "REQ-060: .gguf tail match is case-insensitive");
    TEST_CHECK(ManagerDuplicateStem("model_2.GGUF") == "model",
               "REQ-060: case-insensitive tail + _N suffix compose");
    TEST_CHECK(ManagerDuplicateStem("model_10.gguf") == "model",
               "REQ-060: multi-digit copy suffix stripped");
    // The copy suffix must sit IMMEDIATELY before the extension: a digit run
    // that is part of the real name (no separating underscore) survives.
    TEST_CHECK(ManagerDuplicateStem("MiLMMT-46-4B.gguf") == "MiLMMT-46-4B",
               "REQ-060: name-embedded digit runs (46-4B) are not a copy suffix");
    TEST_CHECK(ManagerDuplicateStem("model_.gguf") == "model_",
               "REQ-060: bare trailing underscore left alone (no digits)");
    TEST_CHECK(ManagerDuplicateStem("123.gguf") == "123",
               "REQ-060: digits-only stem left alone (suffix needs a prefix)");
    TEST_CHECK(ManagerDuplicateStem("model.bin") == "model.bin",
               "REQ-060: non-.gguf files never normalized (never compared)");
    TEST_CHECK(ManagerDuplicateStem("model.ggufx") == "model.ggufx",
               "REQ-060: near-miss extension not stripped");

    // ---- ManagerPolicySuffixId ----------------------------------------------
    TEST_CHECK(ManagerPolicySuffixId("sticky") == StringId::GgufPolicySticky,
               "REQ-060: sticky maps to the GgufPolicySticky string");
    TEST_CHECK(ManagerPolicySuffixId("evict") == StringId::GgufPolicyEvict,
               "REQ-060: evict maps to the GgufPolicyEvict string");
    TEST_CHECK(ManagerPolicySuffixId("") == StringId::GgufPolicyEvict,
               "REQ-060: empty policy (unregistered default) maps to evict");
    TEST_CHECK(ManagerPolicySuffixId("preload") == StringId::GgufPolicyEvict,
               "REQ-060: any unknown spelling maps to evict (normalization parity)");
    // The strings resolve non-empty in the current locale for both ids.
    TEST_CHECK(!I18n::Get(StringId::GgufPolicySticky).empty() &&
                   !I18n::Get(StringId::GgufPolicyEvict).empty(),
               "REQ-060: both policy suffix strings resolve non-empty");

    // ---- size-match condition (source pin; the scan is GUI-threaded) --------
    const std::filesystem::path mgr_cpp = ResolveRepoFile(L"src\\ui\\gguf_model_manager_window.cpp");
    if (mgr_cpp.empty()) {
        std::cout << "[SKIP] src/ui/gguf_model_manager_window.cpp not resolvable; "
                     "REQ-060 duplicate-scan pins skipped."
                  << std::endl;
    } else {
        std::ifstream in(mgr_cpp, std::ios::binary);
        const std::string src((std::istreambuf_iterator<char>(in)),
                              std::istreambuf_iterator<char>());
        const size_t fn_pos = src.find("ScanModelDuplicates");
        TEST_CHECK(fn_pos != std::string::npos,
                   "REQ-060: ScanModelDuplicates present in the manager TU");
        if (fn_pos != std::string::npos) {
            const size_t fn_end = src.find("\n}\n", fn_pos);
            const std::string fn_body = src.substr(
                fn_pos, fn_end == std::string::npos ? std::string::npos : fn_end - fn_pos);
            // The stem alone is too loose: a same-stem pair only groups when
            // the byte sizes match exactly (the header contract).
            TEST_CHECK(fn_body.find("infos[j].size == g.size") != std::string::npos,
                       "REQ-060: duplicate grouping requires an exact byte-size match");
            TEST_CHECK(fn_body.find("ManagerDuplicateStem(") != std::string::npos,
                       "REQ-060: the scan groups by the ManagerDuplicateStem normalization");
        }
    }

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] REQ-060 manager helper checks passed." << std::endl;
    } else {
        std::cout << "[FAIL] REQ-060 manager helpers: "
                  << (g_failed_count - failures_before) << " check(s) failed."
                  << std::endl;
    }
}

// ---------------------------------------------------------------------------
// REQ-060 security-fix round (session 261009_0001, M-1 / L-3 / L-4):
//  (a) FUNCTIONAL — IsRegisteredModelFile protects EVERY registry entry's
//      EVERY files[] member: the bundled origin (deepseek M-1 — a same-stem
//      +size user copy must never send the pinned Hy-MT2 file to the Recycle
//      Bin) and files[1+] slots (mimo MEDIUM-1 — a hand-edited multi-file
//      entry's secondary reference must stay protected), while genuinely
//      unregistered files remain cleanup targets.
//  (b) STRUCTURAL — the cleanup click path reloads the LIVE registry before
//      building the target set (deepseek L-3: registry.json is a multi-writer
//      document, M7 A-2), and the two new diag lines log the id LENGTH, never
//      its content (deepseek L-4 / mimo LOW-2 — the host/004 shape-only
//      contract).
// ---------------------------------------------------------------------------

void TestReq060RegisteredFileGuard() {
    std::cout << "[RUN] Testing REQ-060 registered-file guard (security-fix round)..."
              << std::endl;
    const int failures_before = g_failed_count;

    // Fixture: the installer-shaped store — the bundled pinned entry plus two
    // user entries, one hand-edited to carry a MULTI-FILE files[] (the mimo
    // MEDIUM-1 shape no writer emits but the parser accepts).
    const std::string doc =
        "{\"schema_version\":1,\"models\":["
        "{\"id\":\"hy-mt2-1.8b-q8\",\"family\":\"ggml-translate-hy-mt2-1.8b-q8\","
        "\"files\":[\"Hy-MT2-1.8B-Q8_0.gguf\"],\"capabilities\":[\"translate\"],"
        "\"origin\":\"bundled\"},"
        "{\"id\":\"user-a\",\"family\":\"ggml-translate-user-a\","
        "\"files\":[\"user-a.gguf\",\"user-a-part2.gguf\"],"
        "\"capabilities\":[\"translate\"],\"origin\":\"user\"},"
        "{\"id\":\"user-b\",\"family\":\"ggml-translate-user-b\","
        "\"files\":[\"user-b.gguf\"],\"capabilities\":[\"translate\"],"
        "\"origin\":\"user\"}]}";
    const auto parsed = engine_host_registry::ParseRegistryJson(doc);
    TEST_CHECK(parsed.status == engine_host_registry::LoadStatus::Ok,
               "REQ-060 M-1: the guard fixture registry parses Ok");
    if (parsed.status == engine_host_registry::LoadStatus::Ok) {
        const auto& reg = parsed.registry;

        // The bundled pinned file is registered even though NO user entry
        // references it (deepseek M-1: the old files[0]-of-user-models guard
        // made the bundled file invisible to the cleanup).
        TEST_CHECK(IsRegisteredModelFile(reg, L"Hy-MT2-1.8B-Q8_0.gguf"),
                   "REQ-060 M-1: the bundled pinned model file is protected");
        // The store compare is ASCII case-insensitive (Windows volume).
        TEST_CHECK(IsRegisteredModelFile(reg, L"hy-mt2-1.8b-q8_0.gguf"),
                   "REQ-060 M-1: bundled protection is case-insensitive");
        // files[1+] of a multi-file entry is protected (mimo MEDIUM-1).
        TEST_CHECK(IsRegisteredModelFile(reg, L"user-a-part2.gguf"),
                   "REQ-060 M-1: files[1+] of a multi-file entry is protected");
        TEST_CHECK(IsRegisteredModelFile(reg, L"USER-A.GGUF"),
                   "REQ-060 M-1: files[0] protection stays case-insensitive");
        // A genuinely unregistered store file is NOT protected — it stays a
        // legitimate cleanup target (the guard must not pin everything).
        TEST_CHECK(!IsRegisteredModelFile(reg, L"some-copy_2.gguf"),
                   "REQ-060 M-1: an unregistered store file stays a cleanup target");
        TEST_CHECK(!IsRegisteredModelFile(reg, L"user-a-part3.gguf"),
                   "REQ-060 M-1: a near-miss sibling name is not protected");
    }
    // An empty registry protects nothing (defensive: no dangling guard).
    const engine_host_registry::Registry empty_reg;
    TEST_CHECK(!IsRegisteredModelFile(empty_reg, L"Hy-MT2-1.8B-Q8_0.gguf"),
               "REQ-060 M-1: an empty registry protects nothing");

    // ---- (b) structural pins ------------------------------------------------
    const std::filesystem::path mgr_cpp =
        ResolveRepoFile(L"src\\ui\\gguf_model_manager_window.cpp");
    const std::filesystem::path worker_cpp = ResolveRepoFile(L"src\\ggml_translate_worker.cpp");
    if (mgr_cpp.empty() || worker_cpp.empty()) {
        std::cout << "[SKIP] manager/worker sources not resolvable; REQ-060 L-3/L-4 pins skipped."
                  << std::endl;
    } else {
        std::ifstream mgr_in(mgr_cpp, std::ios::binary);
        const std::string mgr_src((std::istreambuf_iterator<char>(mgr_in)),
                                  std::istreambuf_iterator<char>());
        std::ifstream worker_in(worker_cpp, std::ios::binary);
        const std::string worker_src((std::istreambuf_iterator<char>(worker_in)),
                                     std::istreambuf_iterator<char>());

        // L-3: RunDuplicateCleanup reloads the live registry at click time,
        // BEFORE the scan that builds the deletion target set.
        const size_t cleanup_pos = mgr_src.find("void RunDuplicateCleanup(");
        TEST_CHECK(cleanup_pos != std::string::npos,
                   "REQ-060 L-3: RunDuplicateCleanup present in the manager TU");
        if (cleanup_pos != std::string::npos) {
            const size_t cleanup_end = mgr_src.find("\n}\n", cleanup_pos);
            const std::string body = mgr_src.substr(
                cleanup_pos, cleanup_end == std::string::npos
                                 ? std::string::npos
                                 : cleanup_end - cleanup_pos);
            const size_t reload_pos = body.find("LoadManagerRegistry(dlg, st)");
            const size_t scan_pos = body.find("ScanModelDuplicates(st)");
            TEST_CHECK(reload_pos != std::string::npos && scan_pos != std::string::npos &&
                           reload_pos < scan_pos,
                       "REQ-060 L-3: the cleanup reloads the live registry BEFORE "
                       "building the target set");
        }
        // L-4 (updated 261129_0001): the shape-only logging contract holds, and
        // the policy-toggle line GgufManager/020 retired WITH the toggle — the
        // manager TU now logs the activation (GgufManager/022) shape-only
        // (id length, never content) and carries no eviction mutation at all.
        TEST_CHECK(mgr_src.find("policy toggled id=%s") == std::string::npos,
                   "REQ-060 L-4: the manager never logged the raw id");
        TEST_CHECK(mgr_src.find("policy toggled id_len=%zu") == std::string::npos,
                   "261129 L-4: GgufManager/020 retired with the residency toggle");
        TEST_CHECK(mgr_src.find("UI/GgufManager/020") == std::string::npos,
                   "261129 L-4: no GgufManager/020 diag code remains in the manager TU");
        TEST_CHECK(mgr_src.find("UI/GgufManager/022: activated registered model ") !=
                           std::string::npos &&
                       mgr_src.find("(id_len=%zu)") != std::string::npos,
                   "261129 L-4: the activation log stays shape-only (id length, "
                   "host/004 contract)");
        TEST_CHECK(worker_src.find("preload kept model resident (id='%s')") ==
                       std::string::npos,
                   "REQ-060 L-4: worker/028 no longer logs the raw id");
        TEST_CHECK(worker_src.find("preload kept model resident (id_len=%zu)") !=
                       std::string::npos,
                   "REQ-060 L-4: worker/028 logs the id length (host/004 shape-only)");
    }

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] REQ-060 registered-file guard checks passed." << std::endl;
    } else {
        std::cout << "[FAIL] REQ-060 registered-file guard: "
                  << (g_failed_count - failures_before) << " check(s) failed."
                  << std::endl;
    }
}
