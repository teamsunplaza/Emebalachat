// ---------------------------------------------------------------------------
// 261128_0001 (v0.10.11) — the HUB-INTERACTION unit's suite.
//
// The settings-hub interaction rework, proven BEHAVIORALLY at the pure layer
// and SOURCE-PINNED at the window layer (linked into run_tests.exe, so no
// window ever opens here):
//
//   * Key-capture state machine (HubHotkeyCaptureState) — focus arms the
//     session, modifier keys are absorbed, any other key becomes the main
//     key (a later key replaces a mis-press), the live chord renders in the
//     PARSER'S OWN vocabulary (HotkeySpecToDisplayString over MakePressSpec,
//     so the display can never drift from the persisted spelling), Enter
//     resolves through the same MakeHubHotkeyField parser authority, and the
//     modifier-only case is the inline-explanation verdict (no beep). Enter
//     with no key pressed at all is a silent no-op, so focus alone never
//     raises an error.
//   * Live theme preview session (HubThemePreviewState) — a radio click
//     returns the runtime token to APPLY (never persisted from this path),
//     every discard path returns the seed to RESTORE (or "" when nothing was
//     previewed), and [확인] settles with nothing to restore. The "no record
//     before OK" contract holds because only the pure state is tested here
//     and the window persists solely through the locked SetUiTheme verb.
//   * Window/template source pins — the MessageBeep + NormalizeHotkeyEdit
//     feedback is GONE (replaced by the inline STATIC), the capture subclass
//     arms only on the four hotkey EDITs, the hotkey header carries the short
//     section title (fix-r1 R1-14; the capture prompt is the EDIT's focus
//     text), the pair buttons carry explicit Source/Target captions, the
//     reset button sits in its own danger-zone row with the scope label, and
//     NO owner-draw style appears anywhere in the template.
//
// Fixtures are in-memory values only: no window, no disk, no %LOCALAPPDATA%
// touch, no theme mutation (the preview functions return TOKENS; the caller
// applies them, so this suite never touches ui::ActiveThemeIdStorage()).
// ---------------------------------------------------------------------------

#include "../src/ui/settings_hub_window.hpp"

void TestHubInteraction() {
    std::cout << "[RUN] Testing 261128_0001 hub interaction (key capture / "
                 "theme preview / pins)..." << std::endl;
    const int failures_before = g_failed_count;

    namespace sh = emebalachat::settings_hub;

    // 270101 Wave-C: the domain executables run the UI suites without the
    // other domains' suites in between, so any locale a neighbor suite left
    // behind is now visible here. Pin the locale this suite's string
    // assertions assume (Korean) and restore the shared state at the end.
    const emebalachat::UiLocale locale_before = emebalachat::I18n::GetCurrentLocale();
    emebalachat::I18n::SetLocale(emebalachat::UiLocale::Korean);
    struct HubInteractionLocaleRestore {
        emebalachat::UiLocale prev;
        ~HubInteractionLocaleRestore() { emebalachat::I18n::SetLocale(prev); }
    } hub_interaction_locale_restore{locale_before};

    // ---- 1. The modifier-vk predicate -------------------------------------
    TEST_CHECK(sh::HubHotkeyIsModifierVk(VK_CONTROL) &&
                   sh::HubHotkeyIsModifierVk(VK_LCONTROL) &&
                   sh::HubHotkeyIsModifierVk(VK_RCONTROL) &&
                   sh::HubHotkeyIsModifierVk(VK_SHIFT) &&
                   sh::HubHotkeyIsModifierVk(VK_LSHIFT) &&
                   sh::HubHotkeyIsModifierVk(VK_RSHIFT) &&
                   sh::HubHotkeyIsModifierVk(VK_MENU) &&
                   sh::HubHotkeyIsModifierVk(VK_LMENU) &&
                   sh::HubHotkeyIsModifierVk(VK_RMENU) &&
                   sh::HubHotkeyIsModifierVk(VK_LWIN) &&
                   sh::HubHotkeyIsModifierVk(VK_RWIN),
               "261128 hub-i: every left/right modifier vk is absorbed");
    TEST_CHECK(!sh::HubHotkeyIsModifierVk(VK_F9) &&
                   !sh::HubHotkeyIsModifierVk('A') &&
                   !sh::HubHotkeyIsModifierVk(VK_RETURN) &&
                   !sh::HubHotkeyIsModifierVk(VK_TAB) &&
                   !sh::HubHotkeyIsModifierVk(VK_ESCAPE),
               "261128 hub-i: real keys are never treated as modifiers");

    // ---- 2. Inactive session consumes nothing ------------------------------
    {
        sh::HubHotkeyCaptureState st; // active == false
        TEST_CHECK(!sh::HubHotkeyCaptureKey(st, VK_F9, false, false, false, false),
                   "261128 hub-i: an inactive session lets the key through");
        TEST_CHECK(!st.saw_key && !st.has_main_key,
                   "261128 hub-i: an inactive session records nothing");
    }

    // ---- 3. Modifier-only accumulation is the invalid case -----------------
    {
        sh::HubHotkeyCaptureState st;
        st.active = true;
        TEST_CHECK(sh::HubHotkeyCaptureKey(st, VK_CONTROL, true, false, false, false),
                   "261128 hub-i: the Ctrl key-down is consumed");
        TEST_CHECK(!st.has_main_key && sh::HubHotkeyCaptureChord(st).empty(),
                   "261128 hub-i: modifiers alone build no chord");
        TEST_CHECK(sh::HubHotkeyCaptureKey(st, VK_SHIFT, true, true, false, false),
                   "261128 hub-i: a second modifier extends the set");
        const sh::HubHotkeyCaptureCommit commit = sh::HubHotkeyCaptureFinish(st);
        TEST_CHECK(!commit.ok && commit.canonical.empty(),
                   "261128 hub-i: a modifier-only chord refuses (the inline "
                   "explanation case, no beep)");
    }

    // ---- 4. Full chords render in the parser's own vocabulary --------------
    {
        sh::HubHotkeyCaptureState st;
        st.active = true;
        sh::HubHotkeyCaptureKey(st, VK_CONTROL, true, false, false, false);
        sh::HubHotkeyCaptureKey(st, VK_F9, true, false, false, false);
        TEST_CHECK(sh::HubHotkeyCaptureChord(st) == "Ctrl+F9",
                   "261128 hub-i: Ctrl+F9 renders exactly as the parser spells it");
        const sh::HubHotkeyCaptureCommit commit = sh::HubHotkeyCaptureFinish(st);
        TEST_CHECK(commit.ok && commit.canonical == "Ctrl+F9",
                   "261128 hub-i: the commit is the parser-normalized spelling");
        // The chord re-parses through the ONE authority (no second vocabulary).
        const sh::HubHotkeyField round_trip =
            sh::MakeHubHotkeyField(sh::HubHotkeyCaptureChord(st));
        TEST_CHECK(round_trip.valid && round_trip.canonical == "Ctrl+F9",
                   "261128 hub-i: the captured chord round-trips MakeHubHotkeyField");
    }

    // ---- 5. A mis-press is corrected by simply pressing the right key ------
    {
        sh::HubHotkeyCaptureState st;
        st.active = true;
        sh::HubHotkeyCaptureKey(st, VK_F9, false, false, false, false);
        sh::HubHotkeyCaptureKey(st, VK_F8, false, false, false, false);
        TEST_CHECK(sh::HubHotkeyCaptureChord(st) == "F8",
                   "261128 hub-i: the later main key replaces the mis-press");
        sh::HubHotkeyCaptureKey(st, VK_RETURN, false, true, false, false);
        TEST_CHECK(sh::HubHotkeyCaptureChord(st) == "Shift+Enter",
                   "261128 hub-i: the modifier snapshot arrives with the event");
    }

    // ---- 6. Win / bare / empty-commit semantics ----------------------------
    {
        sh::HubHotkeyCaptureState win_st;
        win_st.active = true;
        sh::HubHotkeyCaptureKey(win_st, VK_LWIN, false, false, false, true);
        sh::HubHotkeyCaptureKey(win_st, 'M', false, false, false, true);
        TEST_CHECK(sh::HubHotkeyCaptureChord(win_st) == "Win+M",
                   "261128 hub-i: the Win key is a modifier, not the main key");

        sh::HubHotkeyCaptureState bare_st;
        bare_st.active = true;
        sh::HubHotkeyCaptureKey(bare_st, VK_F9, false, false, false, false);
        TEST_CHECK(sh::HubHotkeyCaptureFinish(bare_st).canonical == "F9",
                   "261128 hub-i: a bare function key is a valid hotkey");

        sh::HubHotkeyCaptureState empty_st;
        empty_st.active = true; // focused, Enter pressed with NO key at all
        TEST_CHECK(!sh::HubHotkeyCaptureFinish(empty_st).ok,
                   "261128 hub-i: an untouched session refuses a commit "
                   "(the window turns this into a silent no-op)");
    }

    // ---- 7. The live theme preview session ---------------------------------
    {
        sh::HubThemePreviewState st;
        st.seed = "fluent";
        TEST_CHECK(!sh::HubThemePreviewActive(st),
                   "261128 hub-i: no preview is active at open");

        const std::string apply = sh::HubThemePreviewBegin(st, "EDITORIAL");
        TEST_CHECK(apply == "editorial" && sh::HubThemePreviewActive(st),
                   "261128 hub-i: begin normalizes and applies the chosen token");
        TEST_CHECK(st.seed == "fluent",
                   "261128 hub-i: the seed never moves");

        // A second click re-arms the preview (cancel still restores the seed).
        TEST_CHECK(sh::HubThemePreviewBegin(st, "monolith") == "monolith" &&
                       sh::HubThemePreviewActive(st),
                   "261128 hub-i: a second radio click re-arms the preview");

        const std::string restore = sh::HubThemePreviewCancel(st);
        TEST_CHECK(restore == "fluent" && !sh::HubThemePreviewActive(st),
                   "261128 hub-i: cancel returns the seed token to restore");
        TEST_CHECK(sh::HubThemePreviewCancel(st).empty(),
                   "261128 hub-i: a second cancel has nothing to restore");
    }
    {
        sh::HubThemePreviewState st;
        st.seed = "monolith";
        TEST_CHECK(sh::HubThemePreviewCancel(st).empty(),
                   "261128 hub-i: cancel without a preview is a no-op");
        sh::HubThemePreviewBegin(st, "fluent");
        TEST_CHECK(sh::HubThemePreviewCommit(st).empty() &&
                       !sh::HubThemePreviewActive(st),
                   "261128 hub-i: commit settles the preview (nothing to restore)");
        TEST_CHECK(sh::HubThemePreviewCancel(st).empty(),
                   "261128 hub-i: a settled session restores nothing later");
    }

    // ---- 8. The fold contract is untouched by the preview/capture work -----
    {
        AppConfig cfg;
        HubRuntimeState runtime;
        sh::HubDraft seed = sh::MakeHubDraft(cfg, runtime);
        // R5-03: align the display half onto the persisted mirror so the
        // "untouched draft folds to no change" leg means what it says even when
        // the live diag runtime gates differ from the file.
        seed.diag_log_enabled = seed.diag_log_enabled_persisted;
        seed.diag_log_content = seed.diag_log_content_persisted;
        sh::HubDraft edited = seed;
        edited.ui_theme = "editorial";
        const sh::HubApplyPlan plan = sh::FoldHubDraft(edited, seed);
        TEST_CHECK(plan.ok && plan.any_change && plan.ui_theme == "editorial",
                   "261128 hub-i: a theme move still folds to a persisted change");
        const sh::HubApplyPlan untouched = sh::FoldHubDraft(seed, seed);
        TEST_CHECK(untouched.ok && !untouched.any_change,
                   "261128 hub-i: an untouched draft still folds to no change");
    }

    // ---- 9. Window/template source pins ------------------------------------
    {
        std::string hub_cpp;
        ReadRepoSrc(L"src\\ui\\settings_hub_window.cpp", hub_cpp);
        // 270101 W1R Wave E1-H: the prompt editor moved to its own TU; the hub
        // reader concatenates [settings_hub_window.cpp,
        // settings_hub_prompt_editor.cpp] so these pins keep the pre-split
        // file's linear order and proof strength.
        std::string hub_prompt_editor_src;
        TEST_CHECK(ReadRepoSrc(L"src\\ui\\settings_hub_prompt_editor.cpp",
                               hub_prompt_editor_src),
                   "270101 E1-H: settings_hub_prompt_editor.cpp resolves for the pins");
        hub_cpp += hub_prompt_editor_src;
        // 270101 W1R Wave E2-H: the paint module moved out of the shell into
        // settings_hub_paint.cpp; the hub reader concatenates
        // [settings_hub_window.cpp, settings_hub_prompt_editor.cpp,
        // settings_hub_paint.cpp] so the paint pins keep the pre-split file's
        // proof strength.
        std::string hub_paint_src;
        TEST_CHECK(ReadRepoSrc(L"src\\ui\\settings_hub_paint.cpp", hub_paint_src),
                   "270101 E2-H: settings_hub_paint.cpp resolves for the pins");
        hub_cpp += hub_paint_src;
        TEST_CHECK(!hub_cpp.empty(),
                   "261128 hub-i: settings_hub_window.cpp resolves for the pins");
        if (!hub_cpp.empty()) {
            // The capture feedback is fully visual: no beep anywhere in the
            // capture helpers. The ONE MessageBeep that survives is the
            // pre-existing fold-refusal signal inside ApplyAndClose (the
            // sampling/engine parse errors) - out of this unit's scope and
            // pinned to exactly that one site so the count can never grow.
            TEST_CHECK(CountOccurrences(hub_cpp, "::MessageBeep") == 1 &&
                           OccursAfter(hub_cpp, "::MessageBeep(MB_ICONWARNING);",
                                       "void ApplyAndClose"),
                       "261128 hub-i: the only remaining beep is the fold-"
                       "refusal one inside ApplyAndClose; the capture path is "
                       "silent");
            TEST_CHECK(hub_cpp.find("NormalizeHotkeyEdit") == std::string::npos,
                       "261128 hub-i: the beep+spring-back normalizer is gone");
            TEST_CHECK(hub_cpp.find("SettingsHotkeyCaptureInvalid") !=
                           std::string::npos &&
                       hub_cpp.find("SettingsHotkeyCaptureSuccess") !=
                           std::string::npos &&
                       hub_cpp.find("SettingsHotkeyCapturePrompt") !=
                           std::string::npos,
                       "261128 hub-i: the inline prompt/success/invalid strings "
                       "drive the capture feedback");
            // The capture subclass arms ONLY on the four hotkey EDITs and is
            // removed at destroy.
            TEST_CHECK(hub_cpp.find("SetWindowSubclass(edit, "
                                    "HubHotkeyEditSubclass") != std::string::npos,
                       "261128 hub-i: the capture subclass arms the four edits");
            TEST_CHECK(hub_cpp.find("RemoveWindowSubclass(edit, "
                                    "HubHotkeyEditSubclass") != std::string::npos,
                       "261128 hub-i: the capture subclass is removed at destroy");
            // Enter/Esc route through IsDialogMessage to IDOK/IDCANCEL, so the
            // handlers are capture-aware (commit / cancel, not apply / close).
            TEST_CHECK(hub_cpp.find("case IDOK:") != std::string::npos &&
                       hub_cpp.find("CommitHotkeyCapture(dlg, st);") !=
                           std::string::npos &&
                       hub_cpp.find("CancelHotkeyCaptureIfAny(dlg, st);") !=
                           std::string::npos,
                       "261128 hub-i: IDOK/IDCANCEL are capture-aware");
            // The theme radio click previews at runtime only; the discard
            // paths restore the seed.
            TEST_CHECK(hub_cpp.find("PreviewHubTheme") != std::string::npos &&
                       hub_cpp.find("RestoreHubThemePreview") !=
                           std::string::npos &&
                       hub_cpp.find("HubThemePreviewCommit") !=
                           std::string::npos,
                       "261128 hub-i: theme preview/restore/commit are wired");
            TEST_CHECK(hub_cpp.find("ui::SetActiveTheme") != std::string::npos,
                       "261128 hub-i: the preview applies ui::SetActiveTheme "
                       "(the about-window runtime precedent)");
            // WM_PAINT paints the swatch rail + chrome; no owner draw anywhere.
            TEST_CHECK(hub_cpp.find("DrawThemeSwatchRail") != std::string::npos &&
                       hub_cpp.find("DrawCaptureAndDangerChrome") !=
                           std::string::npos,
                       "261128 hub-i: the swatch rail + chrome are parent-painted");
            // 261227 FR-2b: owner paint is limited to the prompt controls and
            // now has an explicit HC system-color path.
            const std::size_t draw_at = hub_cpp.find("case WM_DRAWITEM:");
            const std::size_t draw_end = hub_cpp.find("case WM_SIZE:", draw_at);
            const std::string draw_body = draw_at != std::string::npos &&
                draw_end != std::string::npos
                ? hub_cpp.substr(draw_at, draw_end - draw_at) : std::string();
            TEST_CHECK(hub_cpp.find("constexpr DWORD kPromptOwnerDraw = 0x000B;") !=
                           std::string::npos &&
                       hub_cpp.find("static_assert(kPromptOwnerDraw == BS_OWNERDRAW);") !=
                           std::string::npos &&
                       hub_cpp.find("const DWORD SEG = WS_CHILD | WS_TABSTOP | kPromptOwnerDraw;") !=
                           std::string::npos &&
                       hub_cpp.find("tb.AddItem(SEG, 8, 34, 448, 27, kIdPromptFamily") !=
                           std::string::npos &&
                       hub_cpp.find("tb.AddItem(SEG, 0, 0, 500, 28, kIdPromptScopeBar") !=
                           std::string::npos &&
                       hub_cpp.find("tb.AddItem(SEG, 0, 82, 500, 32, kIdPromptModeBar") !=
                           std::string::npos,
                       "261227 FR-2b: the native 0x000B owner-paint style is pinned to family/scope/mode segments");
            const std::size_t hc_branch = draw_body.find(
                "if (ui::chrome::ShouldUseSystemHighContrastColors())");
            const std::size_t hc_paint = draw_body.find("PromptHcPaintItem(dlg,");
            const std::size_t themed_paint = draw_body.find("PromptDrawItem(dlg,");
            TEST_CHECK(hc_branch != std::string::npos &&
                       hc_branch < hc_paint && hc_paint != std::string::npos &&
                       hc_paint < themed_paint && themed_paint != std::string::npos &&
                       hub_cpp.find("::GetSysColorBrush(fill)") != std::string::npos &&
                       draw_body.find("return TRUE;") != std::string::npos &&
                       hub_cpp.find("case WM_PRINTCLIENT:") != std::string::npos &&
                       hub_cpp.find("if (ui::chrome::ShouldUseSystemHighContrastColors()) return FALSE;") !=
                           std::string::npos &&
                       hub_cpp.find("return ::DefSubclassProc(hwnd, msg, wp, lp);") !=
                           std::string::npos,
                       "261227 FR-2b: WM_DRAWITEM dispatches HC to system-color paint and native print/subclass paths delegate");
            // Labels: the header carries the SHORT section title (fix-r1
            // R1-14; the long capture prompt is the EDIT's focus text), and
            // MenuCheatSheet lives only on the cheat-sheet button (now on the
            // General page).
            TEST_CHECK(hub_cpp.find("{kIdHotkeyHeader, "
                                    "StringId::SettingsHotkeySectionHeader, false}") !=
                           std::string::npos,
                       "261128 hub-i: the hotkey header carries the short section header");
            TEST_CHECK(hub_cpp.find("tb.AddItem(BTN, 132, 226, 120, 14, "
                                    "kIdCheatSheet, BTN_CLS") != std::string::npos,
                       "261128 hub-i: the cheat-sheet button sits on the General "
                       "page under the hotkey rows (dead General row absorbed)");
            TEST_CHECK(hub_cpp.find("{kIdTypingPairChange, StringId::MenuSourceLang, true}") !=
                           std::string::npos &&
                       hub_cpp.find("{kIdTypingTargetChange, StringId::MenuTargetLang, true}") !=
                           std::string::npos,
                       "261209_0001 hub-i: both pairs carry explicit Source/Target captions");
            // The danger zone: the scope sentence above, the reset alone below.
            // 261129_0200 (Proposal B unit 4, S5): the scope label now carries
            // its OWN non-question copy (SettingsResetScope). This pin used to
            // require the hub to link SettingsResetConfirmBody here, which
            // locked in the defect the v3 review reported - the standing label
            // read "... 계속할까요?" with nothing to answer. The modal body
            // string stays for main.cpp's confirm gate (pinned separately by
            // 261128_main_runtime_tests.inc).
            TEST_CHECK(hub_cpp.find("kIdResetScopeLabel") != std::string::npos &&
                       hub_cpp.find("StringId::SettingsResetScope") !=
                           std::string::npos &&
                       hub_cpp.find("kIdResetDefaults, BTN_CLS") !=
                           std::string::npos,
                       "261128 hub-i: the reset sits in its own danger-zone row "
                       "with the non-question scope label");
            TEST_CHECK(hub_cpp.find("kIdResetScopeLabel, STATIC_CLS,\n"
                                    "               I18n::Get(StringId::SettingsResetConfirmBody)") ==
                           std::string::npos,
                       "261128 hub-i: the scope label no longer reuses the modal "
                       "confirmation question (S5)");

            // 261129_0200 (Proposal B unit 4, S9): the NAMED-PRESET LOCK. A
            // named preset (Accurate / Natural / Balanced) means the four
            // values ARE that preset's table, so the quad goes READ-ONLY; the
            // Custom radio is the explicit hand-editing slot and releases it.
            // The earlier behavior let EN_CHANGE silently flip the radio to
            // Custom, so a "named preset" could display numbers the user had
            // already diverged from with no visible lock.
            //
            // The mechanism MUST be EM_SETREADONLY and not EnableWindow: the
            // engine gate already owns WS_DISABLED (openai/google), and the two
            // states have to stay visually and semantically distinct
            // (ES_READONLY = card + text_dim, >= 4.5:1; disabled = classic
            // graytext, pinned by the 261129 A-section).
            TEST_CHECK(hub_cpp.find("void SetSamplingQuadReadOnly(HWND dlg, "
                                    "bool read_only)") != std::string::npos &&
                           hub_cpp.find("::SendMessageW(edit, EM_SETREADONLY, "
                                        "read_only ? TRUE : FALSE, 0);") !=
                               std::string::npos,
                       "261128 hub-i: the named-preset lock uses EM_SETREADONLY "
                       "(not EnableWindow) on all four sampling edits");
            TEST_CHECK(hub_cpp.find("bool PresetIsNamedReadOnly(int preset)") !=
                               std::string::npos &&
                           hub_cpp.find("preset != kHubPresetCustom") !=
                               std::string::npos,
                       "261128 hub-i: every preset EXCEPT Custom is a named "
                       "(locking) preset");
            TEST_CHECK(hub_cpp.find("const bool named_lock = "
                                    "PresetIsNamedReadOnly(SelectedPreset(dlg));") !=
                           std::string::npos &&
                       hub_cpp.find("SetSamplingQuadReadOnly(dlg, named_lock);") !=
                           std::string::npos,
                       "261128 hub-i: the lock follows the LIVE radio state on "
                       "every re-gate (init / preset click / quad edit / engine)");
            // The engine gate must not have been turned into the lock: WS_DISABLED
            // stays SetCtrlEnabled's job (openai/google), and the read-only call
            // must not be conditional on the engine token.
            TEST_CHECK(hub_cpp.find("SetCtrlEnabled(dlg, kIdTemperature, extras "
                                    "&& !engine_blocks);") != std::string::npos,
                       "261128 hub-i: the engine gate still owns WS_DISABLED "
                       "(openai/google), separate from the read-only lock");
            // A read-only EDIT keeps routing EN_CHANGE (real typing, paste and
            // the careted field all still reach us), so the manual-edit path
            // must still exist to release the lock instead of trapping the user.
            TEST_CHECK(hub_cpp.find("if (!g_syncing_controls) {\n"
                                    "                    SelectPresetRadio(dlg, "
                                    "kHubPresetCustom);") != std::string::npos,
                       "261128 hub-i: a manual quad edit still flips the radio to "
                       "Custom, which releases the read-only lock");
            // The S9 terminology/behaviour wording: the status row must no
            // longer promise an immediate apply ("즉시 적용") that contradicts
            // the [확인]-then-apply contract the dialog actually implements.
            // The authority is the i18n string; the hub reads it through
            // HubSamplingStatusId, so pinning the string is enough.
            TEST_CHECK(I18n::Get(StringId::SettingsSamplingAppliesLocalGguf) ==
                               L"확인을 누르면 로컬/GGUF 엔진에 적용됩니다" &&
                           I18n::Get(StringId::SettingsSamplingAppliesLocalGguf)
                                   .find(L"즉시") == std::wstring::npos,
                       "261128 hub-i: the sampling status copy says it applies on "
                       "OK, not immediately (S9)");
        }
        // Counts: the mechanical sweep the hub-functional suite runs pins the
        // AddItem count to kHubItemCount; here pin the new ids' page ownership
        // and the item/page-control relationship.
        TEST_CHECK(sh::HubControlTab(sh::kIdHotkeyToggleMsg) == 0 &&
                       sh::HubControlTab(sh::kIdHotkeySelectionMsg) == 0 &&
                       sh::HubControlTab(sh::kIdResetScopeLabel) == 5,
                   "261128 hub-i: the message rows are General, the reset scope "
                   "label is Advanced");
        // FIX-073 (C4127): volatile witness keeps the 99-item budget pin
        // runtime-evaluated inside TEST_CHECK's `if`.
        const volatile auto hub_item_count = sh::kHubItemCount;
        TEST_CHECK(hub_item_count == sh::kHubPageControlCount + 3 &&
                       hub_item_count == 98,
                   "261128 hub-i + 270101 W1R: 98 items = 95 page controls + OK + Cancel + heart");
    }

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] 261128_0001 hub interaction passed." << std::endl;
    } else {
        std::cout << "[FAIL] 261128_0001 hub interaction: "
                  << (g_failed_count - failures_before) << " check(s) failed."
                  << std::endl;
    }
}
