// ---------------------------------------------------------------------------
// 261128_0001 (v0.10.11) — the HUB-FUNCTIONAL unit's suite.
//
// The settings hub's pure plan (SECTION A of settings_hub_window) is linked
// into run_tests.exe, so the new behavior is proven BEHAVIORALLY where it
// lives and SOURCE-PINNED only where the pure layer cannot see it (the
// window-side gating, the template rows, the tab-strip accessibility flag):
//
//   * Rep-penalty floor 1.0 (kHubRepPenaltyMin) — aligned with
//     AppConfig::SetSamplingParams; a parseable out-of-range value clamps,
//     it never refuses (the file's long-standing parse contract).
//   * The three shipped preset quads — accurate 0/0.6/20/1.0 (the config
//     defaults), natural 0.7/0.6/20/1.05 (Hy-MT2 README), balanced
//     0.3/0.85/40/1.05 (user-GGUF seed) — plus detect/match honesty: an
//     untouched quad lights its own radio, a hand-edited one lands custom.
//   * The five live engine tokens (auto/local/google/openai/user_gguf) —
//     valid round trip, anything else REFUSES the fold (errors.active_engine
//     gates [확인] through HubFieldErrors::any()).
//   * Fold extensions — active_engine diffs into any_change (the caller
//     persists it), the preset slot validates 0..3 and degrades a lying
//     radio to custom, an untouched draft still folds to ok + no change.
//   * Window/template source pins — the moved cloud-fallback row (old id
//     usage gone, new id + y154 row present), the warmup gap fix (y96->y70),
//     TCS_FOCUSNEVER removed (keyboard-reachable tabs), the engine-aware
//     status/gating call sites, and a 67-AddItem / unique-id mechanical
//     sweep over the template.
//
// Fixtures are in-memory AppConfig values only: no window, no disk, no
// %LOCALAPPDATA% touch.
// ---------------------------------------------------------------------------

#include "../src/ui/settings_hub_window.hpp"

void TestHubFunctional() {
    std::cout << "[RUN] Testing 261128_0001 hub functional (presets/engine/"
                 "gates/pins)..." << std::endl;
    const int failures_before = g_failed_count;

    namespace sh = emebalachat::settings_hub;

    // ---- 1. Rep-penalty floor --------------------------------------------
    // FIX-073 (C4127): volatile witness keeps the pin runtime-evaluated.
    const volatile auto rep_penalty_min = sh::kHubRepPenaltyMin;
    TEST_CHECK(rep_penalty_min == 1.0f,
               "261128 hub: kHubRepPenaltyMin is 1.0 (SetSamplingParams parity)");
    {
        float rep = 0.0f;
        TEST_CHECK(sh::ParseHubFloat("0.5", sh::kHubRepPenaltyMin,
                                     sh::kHubRepPenaltyMax, rep) &&
                       rep == 1.0f,
                   "261128 hub: a parseable 0.5 clamps up to the 1.0 floor "
                   "(never a silent rollback below the setter's minimum)");
        TEST_CHECK(sh::ParseHubFloat("3", sh::kHubRepPenaltyMin,
                                     sh::kHubRepPenaltyMax, rep) &&
                       rep == 2.0f,
                   "261128 hub: an out-of-range rep penalty clamps to the max");
        TEST_CHECK(!sh::ParseHubFloat("abc", sh::kHubRepPenaltyMin,
                                      sh::kHubRepPenaltyMax, rep),
                   "261128 hub: unparsable rep penalty still refuses");
    }

    // ---- 2. The three shipped preset quads --------------------------------
    {
        const sh::HubSamplingPresetValues accurate =
            sh::HubSamplingPresetAt(sh::kHubPresetAccurate);
        const sh::HubSamplingPresetValues natural =
            sh::HubSamplingPresetAt(sh::kHubPresetNatural);
        const sh::HubSamplingPresetValues balanced =
            sh::HubSamplingPresetAt(sh::kHubPresetBalanced);
        TEST_CHECK(accurate.temperature == 0.0f && accurate.top_p == 0.6f &&
                       accurate.top_k == 20 && accurate.repetition_penalty == 1.0f,
                   "261128 hub: accurate == shipped 0 / 0.6 / 20 / 1.0");
        TEST_CHECK(natural.temperature == 0.7f && natural.top_p == 0.6f &&
                       natural.top_k == 20 && natural.repetition_penalty == 1.05f,
                   "261128 hub: natural == Hy-MT2 README 0.7 / 0.6 / 20 / 1.05");
        TEST_CHECK(balanced.temperature == 0.3f && balanced.top_p == 0.85f &&
                       balanced.top_k == 40 &&
                       balanced.repetition_penalty == 1.05f,
                   "261128 hub: balanced == user-GGUF 0.3 / 0.85 / 40 / 1.05");
        // Detect: exact match lights the slot, anything else custom.
        TEST_CHECK(sh::HubDetectSamplingPreset(0.0f, 0.6f, 20, 1.0f) ==
                       sh::kHubPresetAccurate,
                   "261128 hub: the shipped defaults detect as accurate");
        TEST_CHECK(sh::HubDetectSamplingPreset(0.7f, 0.6f, 20, 1.05f) ==
                       sh::kHubPresetNatural,
                   "261128 hub: a Hy-MT2 quad detects as natural");
        TEST_CHECK(sh::HubDetectSamplingPreset(0.3f, 0.85f, 40, 1.05f) ==
                       sh::kHubPresetBalanced,
                   "261128 hub: a user-GGUF quad detects as balanced");
        TEST_CHECK(sh::HubDetectSamplingPreset(0.5f, 0.9f, 50, 1.2f) ==
                       sh::kHubPresetCustom,
                   "261128 hub: a hand-edited quad detects as custom");
        // FIX-073 (C4127): volatile witness keeps the preset-numbering pin
        // runtime-evaluated inside TEST_CHECK's `if`.
        const volatile auto preset_accurate = sh::kHubPresetAccurate;
        TEST_CHECK(preset_accurate == 0 && sh::kHubPresetNatural == 1 &&
                       sh::kHubPresetBalanced == 2 && sh::kHubPresetCustom == 3 &&
                       sh::kHubPresetCount == 4,
                   "261128 hub: the preset slot numbering is 0/1/2/3 (count 4)");
    }

    // ---- 3. The five live engine tokens -----------------------------------
    TEST_CHECK(sh::kHubEngineTokenCount == 5 &&
                   sh::HubEngineTokenIndex("auto") == 0 &&
                   sh::HubEngineTokenIndex("local") == 1 &&
                   sh::HubEngineTokenIndex("google") == 2 &&
                   sh::HubEngineTokenIndex("openai") == 3 &&
                   sh::HubEngineTokenIndex("user_gguf") == 4,
               "261128 hub: the five engine tokens index 0..4 in canonical order");
    TEST_CHECK(sh::HubEngineTokenIndex("AUTO") == -1 &&
                   sh::HubEngineTokenIndex("") == -1 &&
                   sh::HubEngineTokenIndex("bogus") == -1 &&
                   !sh::IsHubEngineToken("bogus"),
               "261128 hub: unknown engine tokens are refused (no case-fold "
               "sugar, no silent default)");
    {
        bool round_trip = true;
        for (int i = 0; i < sh::kHubEngineTokenCount; ++i) {
            if (sh::HubEngineTokenIndex(sh::HubEngineTokenAt(i)) != i) {
                round_trip = false;
            }
        }
        TEST_CHECK(round_trip && sh::HubEngineTokenAt(-1).empty() &&
                       sh::HubEngineTokenAt(9).empty(),
                   "261128 hub: token <-> index round-trips; bad indexes answer \"\"");
    }

    // ---- 4. MakeHubDraft seeding ------------------------------------------
    {
        emebalachat::AppConfig cfg;
        emebalachat::HubRuntimeState runtime;
        sh::HubDraft seed = sh::MakeHubDraft(cfg, runtime);
        TEST_CHECK(seed.active_engine == "auto",
                   "261128 hub: the default config seeds active_engine auto");
        TEST_CHECK(seed.sampling_preset == sh::kHubPresetAccurate,
                   "261128 hub: the shipped quad seeds the accurate radio");

        cfg.engine_type = "google";
        seed = sh::MakeHubDraft(cfg, runtime);
        TEST_CHECK(seed.active_engine == "google",
                   "261128 hub: the draft carries the raw persisted engine_type");

        cfg.temperature = 0.7f;
        cfg.top_p = 0.6f;
        cfg.top_k = 20;
        cfg.repetition_penalty = 1.05f;
        seed = sh::MakeHubDraft(cfg, runtime);
        TEST_CHECK(seed.sampling_preset == sh::kHubPresetNatural,
                   "261128 hub: a persisted Hy-MT2 quad seeds the natural radio");

        cfg.temperature = 0.44f; // nothing matches -> custom
        seed = sh::MakeHubDraft(cfg, runtime);
        TEST_CHECK(seed.sampling_preset == sh::kHubPresetCustom,
                   "261128 hub: an unmatched persisted quad seeds custom");
    }

    // ---- 5. FoldHubDraft: validation + diff -------------------------------
    {
        emebalachat::AppConfig cfg;
        emebalachat::HubRuntimeState runtime;
        sh::HubDraft seed = sh::MakeHubDraft(cfg, runtime);
        // R5-03: the two diag CHECKBOX fields now seed from the diag:: runtime
        // gates, so a hub opened while the logger diverges from the file is a
        // real pending change (the next [확인] lands the visible pair). This
        // block's contract is "an untouched draft writes nothing", so align the
        // display half onto the persisted mirror - the state of an undiverged
        // session - and leave the runtime gates untouched.
        seed.diag_log_enabled = seed.diag_log_enabled_persisted;
        seed.diag_log_content = seed.diag_log_content_persisted;

        // Untouched -> ok, no change, the defaults carried out.
        sh::HubApplyPlan plan = sh::FoldHubDraft(seed, seed);
        TEST_CHECK(plan.ok && !plan.any_change,
                   "261128 hub: an unedited draft still folds to ok + no change");
        TEST_CHECK(plan.extra.active_engine == "auto" &&
                       plan.extra.sampling_preset == sh::kHubPresetAccurate,
                   "261128 hub: the plan carries the seed engine token + accurate slot");

        // A valid engine move is a change the caller must persist.
        sh::HubDraft edited = seed;
        edited.active_engine = "local";
        plan = sh::FoldHubDraft(edited, seed);
        TEST_CHECK(plan.ok && plan.any_change &&
                       plan.extra.active_engine == "local",
                   "261128 hub: switching to local folds to a persisted change");

        // An unknown token REFUSES (the HubFieldErrors::any() gate).
        edited = seed;
        edited.active_engine = "bing";
        plan = sh::FoldHubDraft(edited, seed);
        TEST_CHECK(!plan.ok && plan.errors.active_engine && plan.errors.any(),
                   "261128 hub: an unknown engine token refuses [확인]");

        // Preset range: only 0..3 survive (hand-built drafts included).
        edited = seed;
        edited.sampling_preset = 7;
        plan = sh::FoldHubDraft(edited, seed);
        TEST_CHECK(!plan.ok && plan.errors.sampling_preset,
                   "261128 hub: a preset index outside 0..3 refuses the fold");
        edited.sampling_preset = -1;
        plan = sh::FoldHubDraft(edited, seed);
        TEST_CHECK(!plan.ok && plan.errors.sampling_preset,
                   "261128 hub: a negative preset index refuses the fold");

        // A radio that matches its quad keeps its slot.
        edited = seed;
        edited.sampling_preset = sh::kHubPresetNatural;
        edited.temperature = "0.7";
        edited.top_p = "0.6";
        edited.top_k = "20";
        edited.repetition_penalty = "1.05";
        plan = sh::FoldHubDraft(edited, seed);
        TEST_CHECK(plan.ok && plan.extra.sampling_preset == sh::kHubPresetNatural &&
                       plan.extra.temperature == 0.7f &&
                       plan.extra.repetition_penalty == 1.05f,
                   "261128 hub: a natural preset whose quad agrees stays natural");

        // A LYING radio (named slot, off-table quad) degrades to custom.
        edited = seed;
        edited.sampling_preset = sh::kHubPresetAccurate;
        edited.temperature = "0.5";
        plan = sh::FoldHubDraft(edited, seed);
        TEST_CHECK(plan.ok && plan.extra.sampling_preset == sh::kHubPresetCustom &&
                       plan.extra.temperature == 0.5f && plan.any_change,
                   "261128 hub: an accurate radio over a 0.5 quad lands custom "
                   "and keeps the typed value");

        // Choosing custom is always honored, even over an accurate-looking quad.
        edited = seed;
        edited.sampling_preset = sh::kHubPresetCustom;
        plan = sh::FoldHubDraft(edited, seed);
        TEST_CHECK(plan.ok && plan.extra.sampling_preset == sh::kHubPresetCustom,
                   "261128 hub: the custom radio wins as chosen");

        // Rep-penalty 0.5 through the FOLD: clamped to the 1.0 floor, not refused.
        edited = seed;
        edited.repetition_penalty = "0.5";
        plan = sh::FoldHubDraft(edited, seed);
        TEST_CHECK(plan.ok && plan.extra.repetition_penalty == 1.0f,
                   "261128 hub: the fold clamps a 0.5 rep penalty to the 1.0 floor");
    }

    // ---- 6. Window/template source pins -----------------------------------
    std::string hub_cpp;
    const bool have_hub_src =
        ReadRepoSrc(L"src\\ui\\settings_hub_window.cpp", hub_cpp);
    TEST_CHECK(have_hub_src,
               "261128 hub: settings_hub_window.cpp resolves for the source pins");
    if (have_hub_src) {
        // Accessibility: the tab strip must be keyboard-reachable (no
        // TCS_FOCUSNEVER flag; the comment mentioning the old flag is fine).
        TEST_CHECK(hub_cpp.find("WS_TABSTOP | TCS_FOCUSNEVER") ==
                       std::string::npos,
                   "261128 hub: TCS_FOCUSNEVER is gone (arrow/Ctrl+Tab reach "
                   "the four tabs)");
        TEST_CHECK(hub_cpp.find("WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_CLIPSIBLINGS, "
                                "rc.left") != std::string::npos,
                   "261128 hub: the tab strip still carries WS_TABSTOP (270101 W1R "
                   "adds WS_CLIPSIBLINGS so a sibling repaint cannot bleed over the "
                   "strip)");

        // The warmup gap fix: description at y70, the old y96 row gone.
        TEST_CHECK(hub_cpp.find("tb.AddItem(LBL, 8, 70, 444, 22, kIdWarmupDesc, "
                                "STATIC_CLS, L\"\");") !=
                       std::string::npos,
                   "261128 hub: kIdWarmupDesc moved y96 -> y70 (gap closed)");
        TEST_CHECK(hub_cpp.find("tb.AddItem(LBL, 8, 96, 404, 22, kIdWarmupDesc") ==
                       std::string::npos,
                   "261128 hub: the old y96 warmup description row is gone");

        // Cloud fallback moved: new id + Engines row, old General usage gone.
        TEST_CHECK(hub_cpp.find("tb.AddItem(CHK, 8, 154, 444, 10, "
                                "kIdCloudFallbackEngines, BTN_CLS,") !=
                       std::string::npos,
                   "261128 hub: the cloud-fallback row lives on the Engines tab");
        TEST_CHECK(hub_cpp.find("IsChecked(dlg, kIdCloudFallback);") ==
                       std::string::npos,
                   "261128 hub: no kIdCloudFallback read-back remains");
        TEST_CHECK(hub_cpp.find("kIdExplainOnDrag, kIdExplainAllowOpenAiFallback};") !=
                       std::string::npos,
                   "261128 hub + 261226 Wave 2.5: the 10-entry toggle sync array follows the move and Explain rows");

        // Active-engine selector: population + gating + honest status.
        TEST_CHECK(hub_cpp.find("kIdActiveEngineCombo") != std::string::npos &&
                       hub_cpp.find("StringId::LanguageSearchAutoChip") !=
                           std::string::npos &&
                       hub_cpp.find("StringId::MenuEngineUserGguf") !=
                           std::string::npos,
                   "261128 hub: the engine combo is populated with the five "
                   "localized rows (auto reuses the router chip)");
        TEST_CHECK(hub_cpp.find("SyncSamplingGates(dlg, st->actions);") !=
                       std::string::npos,
                   "261128 hub: the sampling gates run on init and every event");
        // fix-r1 R1-08: the four engine-aware status strings live in the pure
        // HubSamplingStatusId authority (the header) and the window calls it.
        std::string hub_hpp;
        TEST_CHECK(ReadRepoSrc(L"src\\ui\\settings_hub_window.hpp", hub_hpp),
                   "261128 hub: settings_hub_window.hpp resolves for the status pins");
        TEST_CHECK(hub_hpp.find("StringId::SettingsSamplingNotApplicableOpenAi") !=
                           std::string::npos &&
                       hub_hpp.find("StringId::SettingsSamplingNotApplicableGoogle") !=
                           std::string::npos &&
                       hub_hpp.find("StringId::SettingsSamplingGreedyIgnored") !=
                           std::string::npos &&
                       hub_hpp.find("StringId::SettingsSamplingAppliesLocalGguf") !=
                           std::string::npos,
                   "261128 hub: all four engine-aware status strings are wired "
                   "(HubSamplingStatusId)");
        TEST_CHECK(hub_cpp.find("HubSamplingStatusId(") != std::string::npos,
                   "261128 hub: the status row resolves through HubSamplingStatusId");
        TEST_CHECK(hub_cpp.find("SetSamplingQuadTopPkReadOnly(dlg, "
                                "named_lock || greedy);") !=
                       std::string::npos,
                   "261128 hub: temperature 0 locks top_p (and top_k) "
                   "through the read-only lock while openai/google lock "
                   "the whole quad");
        TEST_CHECK(hub_cpp.find("ApplyPresetToControls") != std::string::npos &&
                       hub_cpp.find("SelectPresetRadio(dlg, kHubPresetCustom);") !=
                           std::string::npos,
                   "261128 hub: preset clicks fill the quad and manual edits "
                   "flip the radio to custom");

        // Mechanical: the template emits exactly kHubItemCount AddItem calls
        // (67 = 65 page controls + the two footer buttons) and the page-control
        // table carries no duplicate id (the 4840-collision class).
        const int hub_additems = CountOccurrences(
            hub_cpp.substr(0, hub_cpp.find("void SetHubActions")), "tb.AddItem(");
        TEST_CHECK(hub_additems == static_cast<int>(sh::kHubItemCount),
                   "261128 hub: the template emits exactly kHubItemCount rows");
    }
    {
        bool unique = true;
        for (std::size_t i = 0; i < sh::kHubPageControlCount; ++i) {
            for (std::size_t j = i + 1; j < sh::kHubPageControlCount; ++j) {
                if (sh::kHubPageControlIds[i] == sh::kHubPageControlIds[j]) {
                    unique = false;
                }
            }
        }
        TEST_CHECK(unique,
                   "261128 hub: kHubPageControlIds carries no duplicate id");
        // FIX-073 (C4127): volatile witness keeps the count pin runtime-
        // evaluated (the suite's established discipline).
        const volatile auto hub_item_count = sh::kHubItemCount;
        TEST_CHECK(hub_item_count ==
                       sh::kHubPageControlCount + 3,
                   "261128 hub: item count == page controls + OK + Cancel");
    }

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] 261128_0001 hub functional passed." << std::endl;
    } else {
        std::cout << "[FAIL] 261128_0001 hub functional: "
                  << (g_failed_count - failures_before) << " check(s) failed."
                  << std::endl;
    }
}
