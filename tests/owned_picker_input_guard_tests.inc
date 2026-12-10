// ===========================================================================
// 261209_0001 U2 (owned picker keyboard authority, v0.10.13) — headless
// contract of the hook-side owned-picker keyboard guard.
//
// Design of record: docs/261209_0001_session_language-settings-v01013/
// architect-report-nwdeepseekv41flash.md U2 (plus the §14 errata, none of
// which touch this unit).
//
// What this suite pins (all pure or thread-safe module API — it never creates
// a window, never reaches ShowLanguageSearchPalette, never pumps a message):
//   1. TestOwnedPickerForegroundClassMatrix — the exact class + same-PID
//      ownership matrix of IsLanguagePickerForegroundClass: exact class + same
//      PID only; any other class, any other PID, pid 0 (lookup failure), empty
//      / null class, a longer near-miss class and a case variant are all
//      refused. This is the "narrow" half: never "all same-process windows".
//   2. TestOwnedPickerGenerationResetContract — the session generation is
//      monotonic and +1 per open/close commit (including a mouse-only
//      open/close pair), and the hook-side decision table
//      (generation_changed, picker_showing, owned_foreground) maps to the two
//      independent effects reset_translation_state / pass_through_to_picker.
//      Includes the showing-but-not-foreground rows and the mouse-only-close
//      row, and pins that ordinary non-owned input (editor / console /
//      settings-hub Enter) always keeps the normal translation path.
//   3. TestLanguagePickerShowingAtomic — LanguagePickerShowing() keeps its
//      acquire/release contract (stable false while no picker runs, safe to
//      read from any thread) and the live probe pair agrees with the decision
//      table while no picker is open.
//
// Registration (later phase; run_tests.cpp is owned by another unit and is
// deliberately NOT edited here): include this file in the run_tests.cpp suite
// cluster and call TestOwnedPickerInputGuard() (the three section functions
// are named exactly as the architect's U2 test plan).
// ===========================================================================

void TestOwnedPickerForegroundClassMatrix() {
    std::cout << "[RUN] Testing 261209_0001 U2 owned-picker class/PID matrix..."
              << std::endl;
    const int failures_before = g_failed_count;

    const std::wstring_view palette_class =
        language_palette::kLanguagePaletteWindowClass;
    constexpr DWORD kCurrentPid = 4242;
    constexpr DWORD kOtherPid = 9999;

    // ---- 1) exact class + same PID: the ONLY true row --------------------
    {
        TEST_CHECK(language_palette::IsLanguagePickerForegroundClass(
                       palette_class, kCurrentPid, kCurrentPid),
                   "U2 (1): exact palette class + same PID is owned");
    }

    // ---- 2) exact class + other PID: never ours --------------------------
    {
        TEST_CHECK(!language_palette::IsLanguagePickerForegroundClass(
                       palette_class, kOtherPid, kCurrentPid),
                   "U2 (2): exact class + other process PID is not owned "
                   "(a foreign window reusing our class name is never ours)");
    }

    // ---- 3) other class + same PID: not "all same-process windows" -------
    {
        TEST_CHECK(!language_palette::IsLanguagePickerForegroundClass(
                       L"Notepad", kCurrentPid, kCurrentPid),
                   "U2 (3a): another class in our own process is not owned "
                   "(settings hub / About / console keep their Enter)");
        TEST_CHECK(!language_palette::IsLanguagePickerForegroundClass(
                       L"ConsoleWindowClass", kCurrentPid, kCurrentPid),
                   "U2 (3b): the console class is not owned");
        TEST_CHECK(!language_palette::IsLanguagePickerForegroundClass(
                       L"Emebalachat_SettingsHub", kCurrentPid, kCurrentPid),
                   "U2 (3c): a same-brand non-picker class is not owned");
    }

    // ---- 4) other class + other PID --------------------------------------
    {
        TEST_CHECK(!language_palette::IsLanguagePickerForegroundClass(
                       L"Notepad", kOtherPid, kCurrentPid),
                   "U2 (4): other class + other PID is not owned");
    }

    // ---- 5) empty / null class ------------------------------------------
    {
        TEST_CHECK(!language_palette::IsLanguagePickerForegroundClass(
                       std::wstring_view{}, kCurrentPid, kCurrentPid),
                   "U2 (5a): a null/empty class name is not owned");
        TEST_CHECK(!language_palette::IsLanguagePickerForegroundClass(
                       L"", kCurrentPid, kCurrentPid),
                   "U2 (5b): an empty class name is not owned");
    }

    // ---- 6) PID lookup failure (0) never matches -------------------------
    {
        TEST_CHECK(!language_palette::IsLanguagePickerForegroundClass(
                       palette_class, 0, kCurrentPid),
                   "U2 (6a): window PID 0 (GetWindowThreadProcessId failure) "
                   "is not owned");
        TEST_CHECK(!language_palette::IsLanguagePickerForegroundClass(
                       palette_class, 0, 0),
                   "U2 (6b): window PID 0 never matches even a 0 current PID");
    }

    // ---- 7) exact-match discipline: near-miss names are refused ----------
    {
        TEST_CHECK(!language_palette::IsLanguagePickerForegroundClass(
                       L"Emebalachat_LanguageSearchPaletteX", kCurrentPid,
                       kCurrentPid),
                   "U2 (7a): a longer class name that only starts like ours is "
                   "not owned (exact match only)");
        TEST_CHECK(!language_palette::IsLanguagePickerForegroundClass(
                       L"Emebalachat_LanguageSearchPalett", kCurrentPid,
                       kCurrentPid),
                   "U2 (7b): a truncated class name is not owned");
        TEST_CHECK(!language_palette::IsLanguagePickerForegroundClass(
                       L"emebalachat_languagesearchpalette", kCurrentPid,
                       kCurrentPid),
                   "U2 (7c): a case variant is not owned (byte-exact compare)");
    }

    // ---- 8) the pure predicate agrees with IsLanguagePaletteWindowClass --
    {
        TEST_CHECK(language_palette::IsLanguagePaletteWindowClass(palette_class),
                   "U2 (8): the shared class predicate still recognizes the "
                   "picker class (one definition, no drift)");
        TEST_CHECK(!language_palette::IsLanguagePaletteWindowClass(L"Notepad"),
                   "U2 (8b): the shared class predicate still refuses others");
    }

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] 261209_0001 U2 owned-picker class/PID matrix "
                     "completed."
                  << std::endl;
    } else {
        std::cout << "[FAIL] 261209_0001 U2 owned-picker class/PID matrix: "
                  << (g_failed_count - failures_before) << " check(s) failed."
                  << std::endl;
    }
}

void TestOwnedPickerGenerationResetContract() {
    std::cout << "[RUN] Testing 261209_0001 U2 owned-picker session generation "
                 "+ reset decision table..."
              << std::endl;
    const int failures_before = g_failed_count;

    // ---- 1) open/close increments: strictly monotonic, +1 per commit -----
    // The two note functions are the exact production bump sites
    // (ShowLanguageSearchPalette entry / OpenGuard destructor), so this is the
    // real session-transition contract exercised without a window. A mouse-only
    // open/close is exactly "open note + close note" with zero keystrokes.
    {
        const uint64_t g0 = LanguagePickerSessionGeneration();
        NoteLanguagePickerSessionOpened();
        const uint64_t g_open1 = LanguagePickerSessionGeneration();
        NoteLanguagePickerSessionClosed();
        const uint64_t g_close1 = LanguagePickerSessionGeneration();
        TEST_CHECK(g_open1 == g0 + 1,
                   "U2 (1a): open commit bumps the generation by exactly 1");
        TEST_CHECK(g_close1 == g0 + 2,
                   "U2 (1b): close commit bumps the generation by exactly 1 "
                   "(a mouse-only open/close pair advances by 2)");

        NoteLanguagePickerSessionOpened();
        const uint64_t g_open2 = LanguagePickerSessionGeneration();
        NoteLanguagePickerSessionClosed();
        const uint64_t g_close2 = LanguagePickerSessionGeneration();
        NoteLanguagePickerSessionOpened();
        const uint64_t g_open3 = LanguagePickerSessionGeneration();
        NoteLanguagePickerSessionClosed();
        const uint64_t g_close3 = LanguagePickerSessionGeneration();

        TEST_CHECK(g_open2 == g0 + 3 && g_close2 == g0 + 4 && g_open3 == g0 + 5 &&
                       g_close3 == g0 + 6,
                   "U2 (1c): repeated open/close stays +1 per commit (no "
                   "double bump, no lost bump)");
        TEST_CHECK(g_open1 > g0 && g_close1 > g_open1 && g_open2 > g_close1 &&
                       g_close2 > g_open2 && g_open3 > g_close2 &&
                       g_close3 > g_open3,
                   "U2 (1d): the generation is monotonic across session "
                   "transitions (never goes backwards)");
    }

    // ---- 2) reset decision table ----------------------------------------
    // (generation_changed, picker_showing, owned_foreground) -> the two
    // independent effects. "Reset" alone means "retire K/IME/anchor/
    // double-Ctrl-C and then take the normal translation path"; "PassThrough"
    // means CallNextHookEx so the key reaches the picker.
    struct Row {
        bool generation_changed;
        bool picker_showing;
        bool owned_foreground;
        bool expect_reset;
        bool expect_pass;
        const char* what;
    };
    static const Row kRows[] = {
        {false, false, false, false, false,
         "idle editor/console key: normal translation path, no reset"},
        {false, false, true, false, false,
         "class+PID hit while no picker is showing: normal path (the "
         "predicate alone never excludes input)"},
        {false, true, false, false, false,
         "showing-but-not-foreground: normal path (other app or our hub/About "
         "keeps translating)"},
        {false, true, true, false, true,
         "owned picker key mid-session: pass through, no state reset"},
        {true, false, false, true, false,
         "mouse-only close seen at next editor key: reset, then the normal "
         "translation path"},
        {true, false, true, true, false,
         "generation change without a showing picker: reset, normal path"},
        {true, true, false, true, false,
         "generation change + showing-but-not-foreground: reset, normal path"},
        {true, true, true, true, true,
         "first key of a fresh picker session: reset AND pass through"},
    };
    for (const Row& r : kRows) {
        const language_palette::OwnedPickerKeyAction act =
            language_palette::DecideOwnedPickerKeyAction(
                r.generation_changed, r.picker_showing, r.owned_foreground);
        TEST_CHECK(act.reset_translation_state == r.expect_reset &&
                       act.pass_through_to_picker == r.expect_pass,
                   r.what);
    }

    // ---- 3) preservation of normal non-owned input -----------------------
    // Every row whose owned_foreground is false, OR whose picker_showing is
    // false, must keep the ordinary translation path (editor, console,
    // settings-hub/About Enter) even when a picker session transition just
    // happened. Only the two owned rows may pass through.
    {
        int pass_rows = 0;
        int normal_rows = 0;
        for (const Row& r : kRows) {
            const language_palette::OwnedPickerKeyAction act =
                language_palette::DecideOwnedPickerKeyAction(
                    r.generation_changed, r.picker_showing, r.owned_foreground);
            if (!r.picker_showing || !r.owned_foreground) {
                TEST_CHECK(!act.pass_through_to_picker,
                           "U2 (3a): non-owned input is never passed through");
                ++normal_rows;
            } else {
                TEST_CHECK(act.pass_through_to_picker,
                           "U2 (3b): owned picker input is passed through");
                ++pass_rows;
            }
        }
        TEST_CHECK(normal_rows == 6 && pass_rows == 2,
                   "U2 (3c): exactly 6 of 8 rows keep the normal translation "
                   "path and only 2 are picker-owned (narrow exclusion)");
    }

    // ---- 4) the reset effect is gated on the generation ONLY -------------
    // A reset must never fire for an ordinary keystroke, and must fire for
    // every session transition regardless of where focus is.
    {
        TEST_CHECK(!language_palette::DecideOwnedPickerKeyAction(false, true, true)
                        .reset_translation_state,
                   "U2 (4a): mid-session owned keys do not reset state");
        TEST_CHECK(language_palette::DecideOwnedPickerKeyAction(true, false, false)
                        .reset_translation_state,
                   "U2 (4b): a session transition resets even with no picker "
                   "showing and no owned foreground (mouse-only close)");
    }

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] 261209_0001 U2 owned-picker session generation + "
                     "reset decision table completed."
                  << std::endl;
    } else {
        std::cout << "[FAIL] 261209_0001 U2 owned-picker session generation + "
                     "reset decision table: "
                  << (g_failed_count - failures_before) << " check(s) failed."
                  << std::endl;
    }
}

void TestLanguagePickerShowingAtomic() {
    std::cout << "[RUN] Testing 261209_0001 U2 LanguagePickerShowing atomic "
                 "contract + live probe agreement..."
              << std::endl;
    const int failures_before = g_failed_count;

    // ---- 1) stable while no picker runs ---------------------------------
    // The unit suite never opens a picker (the module's only window-creating
    // entry is never called), so the flag must read false and stay false.
    {
        const bool first = LanguagePickerShowing();
        bool stable = true;
        for (int i = 0; i < 256; ++i) {
            if (LanguagePickerShowing() != first) {
                stable = false;
                break;
            }
        }
        TEST_CHECK(stable,
                   "U2 (1a): LanguagePickerShowing() is stable across repeated "
                   "reads");
        TEST_CHECK(!first,
                   "U2 (1b): no picker is showing while the unit suite runs");
    }

    // ---- 2) cross-thread read safety (acquire/release contract) ---------
    // The hook threads read this flag while the GUI thread writes it; a
    // concurrent read of the atomic must be well-formed and never observe a
    // torn/foreign value while the flag is stably false.
    {
        const bool expected = LanguagePickerShowing();
        std::atomic<int> mismatches{0};
        std::atomic<bool> stop{false};
        std::thread reader([&]() {
            while (!stop.load(std::memory_order_relaxed)) {
                if (LanguagePickerShowing() != expected) {
                    mismatches.fetch_add(1, std::memory_order_relaxed);
                }
                // Touch the generation getter on the concurrent reader too:
                // both module atomics are part of the hook-thread contract.
                if (LanguagePickerSessionGeneration() !=
                    LanguagePickerSessionGeneration()) {
                    mismatches.fetch_add(1, std::memory_order_relaxed);
                }
            }
        });
        for (int i = 0; i < 2000; ++i) {
            if (LanguagePickerShowing() != expected) {
                mismatches.fetch_add(1, std::memory_order_relaxed);
            }
        }
        stop.store(true, std::memory_order_relaxed);
        reader.join();
        TEST_CHECK(mismatches.load(std::memory_order_relaxed) == 0,
                   "U2 (2): concurrent hook-thread reads see only the stable "
                   "value (acquire/release, no torn state)");
    }

    // ---- 3) live probe agreement while nothing is open -------------------
    // LanguagePickerOwnsForegroundWindow() must be false in this process (the
    // suite creates no palette window, and a foreign window can never own the
    // class+PID check). Together with showing=false the live decision is
    // exactly the ordinary translation path.
    {
        const bool showing = LanguagePickerShowing();
        const bool owned = LanguagePickerOwnsForegroundWindow();
        TEST_CHECK(!owned,
                   "U2 (3a): the live foreground is not this process's palette "
                   "window while the suite runs");
        const language_palette::OwnedPickerKeyAction act =
            language_palette::DecideOwnedPickerKeyAction(false, showing, owned);
        TEST_CHECK(!act.pass_through_to_picker && !act.reset_translation_state,
                   "U2 (3b): live state maps to the untouched normal "
                   "translation path (ordinary input preserved)");
        // The generation getter is callable from any thread and returns a
        // sane (non-decreasing) value: a second read never goes backwards.
        const uint64_t g_a = LanguagePickerSessionGeneration();
        const uint64_t g_b = LanguagePickerSessionGeneration();
        TEST_CHECK(g_b >= g_a,
                   "U2 (3c): the session generation never decreases between "
                   "reads");
    }

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] 261209_0001 U2 LanguagePickerShowing atomic "
                     "contract + live probe agreement completed."
                  << std::endl;
    } else {
        std::cout << "[FAIL] 261209_0001 U2 LanguagePickerShowing atomic "
                     "contract + live probe agreement: "
                  << (g_failed_count - failures_before) << " check(s) failed."
                  << std::endl;
    }
}

// Single registration entry for the later run_tests.cpp wiring (architect U2
// test plan names the three section functions above).
void TestOwnedPickerInputGuard() {
    TestOwnedPickerForegroundClassMatrix();
    TestOwnedPickerGenerationResetContract();
    TestLanguagePickerShowingAtomic();
}
