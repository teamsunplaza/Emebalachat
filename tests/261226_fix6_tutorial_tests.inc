// 261226_0001 F6 (v0.10.14): first-run interactive tutorial — pure timeline /
// placement / trigger contracts, the additive `tutorial_shown` config key,
// main.cpp lifecycle wiring pins, and the headless offscreen frame capture
// (32 deterministic frames across all 5 scenes + hold, written to
// test_out/tutorial_frames as real PNGs via the window's frame-render seam).

void TestUnitF6TutorialContracts() {
    std::cout << "[RUN] Testing Unit F6 tutorial timeline/layout contracts..." << std::endl;
    const int failures_before = g_failed_count;
    using namespace emebalachat;

    // ---- (a) scene boundaries + loop ---------------------------------------
    // Non-const locals keep TEST_CHECK from tripping C4127 (constant condition).
    {
        double loop_ms = tutorial::kLoopMs;
        float stage_w = tutorial::kStageWidthDip;
        float stage_h = tutorial::kStageHeightDip;
        TEST_CHECK(loop_ms == 36000.0 && stage_w == 860.0f && stage_h == 540.0f,
                   "F6 timeline: 36000 ms loop on the 860x540 DIP stage");
    }
    TEST_CHECK(tutorial::SceneIndexAt(0.0) == 0 && tutorial::SceneIndexAt(6599.0) == 0,
               "F6 timeline: S1 spans 0..6600");
    TEST_CHECK(tutorial::SceneIndexAt(6600.0) == 1 && tutorial::SceneIndexAt(13599.0) == 1,
               "F6 timeline: S2 spans 6600..13600");
    TEST_CHECK(tutorial::SceneIndexAt(13600.0) == 2 && tutorial::SceneIndexAt(25199.0) == 2,
               "F6 timeline: S3 spans 13600..25200");
    TEST_CHECK(tutorial::SceneIndexAt(25200.0) == 3 && tutorial::SceneIndexAt(30599.0) == 3,
               "F6 timeline: S4 spans 25200..30600");
    TEST_CHECK(tutorial::SceneIndexAt(30600.0) == 4 && tutorial::SceneIndexAt(32999.0) == 4,
               "F6 timeline: S5 spans 30600..33000");
    TEST_CHECK(tutorial::SceneIndexAt(33000.0) == 5 && tutorial::SceneIndexAt(35999.0) == 5,
               "F6 timeline: hold tail is 33000..36000");
    TEST_CHECK(tutorial::SceneIndexAt(36000.0) == 0 && tutorial::SceneIndexAt(-1.0) == 5,
               "F6 timeline: loop wraps at 36000 (negative time wraps into the hold)");
    int dur_sum = 0;
    for (int i = 0; i <= tutorial::kSceneCount; ++i) dur_sum += tutorial::kSceneDurationMs[i];
    TEST_CHECK(dur_sum == 36000, "F6 timeline: scene durations sum to the 36000 ms loop");

    // ---- (b) fast-forward boundaries ---------------------------------------
    TEST_CHECK(tutorial::NextBoundaryAfter(0.0) == 6600.0 &&
                   tutorial::NextBoundaryAfter(3000.0) == 6600.0,
               "F6 fast-forward: S1 click lands on 6600");
    TEST_CHECK(tutorial::NextBoundaryAfter(6600.0) == 13600.0 &&
                   tutorial::NextBoundaryAfter(17000.0) == 25200.0 &&
                   tutorial::NextBoundaryAfter(26000.0) == 30600.0 &&
                   tutorial::NextBoundaryAfter(31000.0) == 33000.0,
               "F6 fast-forward: each click lands on the next scene boundary");
    TEST_CHECK(tutorial::NextBoundaryAfter(33000.0) == 36000.0 &&
                   tutorial::NextBoundaryAfter(35999.0) == 36000.0,
               "F6 fast-forward: a click in the hold tail completes the tutorial");

    // ---- (c) boundary veil + hold alpha ------------------------------------
    TEST_CHECK(std::fabs(tutorial::VeilAlpha(6600.0 - 190.0) - 0.20f) < 0.001f &&
                   tutorial::VeilAlpha(30600.0 + 190.0) > 0.199f,
               "F6 veil: peak 0.20 at the centre of every 380 ms boundary window");
    TEST_CHECK(tutorial::VeilAlpha(6600.0 - 380.0) == 0.0f &&
                   tutorial::VeilAlpha(6600.0 - 400.0) == 0.0f,
               "F6 veil: zero outside the 380 ms boundary window");
    TEST_CHECK(std::fabs(tutorial::VeilAlpha(34500.0) - 0.10f) < 0.0005f,
               "F6 veil: hold tail carries the 0.10 veil");

    // ---- (d) S3 F9 dim + S4 engine pick ------------------------------------
    TEST_CHECK(std::fabs(tutorial::BadgeDimAmount(13600.0 + 3300.0) - 1.0f) < 0.001f,
               "F6 S3: badge fully dimmed at local 3300 (F9 pause)");
    TEST_CHECK(tutorial::BadgeDimAmount(13600.0 + 1000.0) == 0.0f,
               "F6 S3: badge bright before the F9 press");
    TEST_CHECK(tutorial::BadgeDimAmount(13600.0 + 5900.0) < 0.05f,
               "F6 S3: badge brightens after the second F9 press");
    TEST_CHECK(tutorial::BadgeDimAmount(5000.0) == 0.0f,
               "F6 S3: no badge dim outside S3");
    TEST_CHECK(!tutorial::EnginePickIsBolt(25200.0 + 1400.0) &&
                   tutorial::EnginePickIsBolt(25200.0 + 2300.0) &&
                   tutorial::EnginePickIsBolt(27500.0) &&
                   !tutorial::EnginePickIsBolt(30600.0),
               "F6 S4: cube default then bolt from local 2300 (engine pick)");
    TEST_CHECK(!tutorial::EnginePickIsBolt(10000.0),
               "F6 S4: engine pick flag is false outside S4");

    // ---- (e) reduced-motion static keyframes --------------------------------
    for (int i = 0; i <= tutorial::kSceneCount; ++i) {
        TEST_CHECK(tutorial::SceneIndexAt(tutorial::StaticKeyframeMs(i)) == i,
                   "F6 reduced-motion: static keyframe lies inside its scene");
    }
    TEST_CHECK(tutorial::StaticKeyframeMs(-1) == tutorial::StaticKeyframeMs(0) &&
                   tutorial::StaticKeyframeMs(99) ==
                       tutorial::StaticKeyframeMs(tutorial::kSceneCount),
               "F6 reduced-motion: out-of-range keyframe indices clamp");

    // ---- (f) trigger predicate ---------------------------------------------
    TEST_CHECK(tutorial::ShouldShowFirstRunTutorial(true, false, false),
               "F6 trigger: eligible after the privacy notice, no record, no modal");
    TEST_CHECK(!tutorial::ShouldShowFirstRunTutorial(false, false, false),
               "F6 trigger: never before the privacy notice was dismissed");
    TEST_CHECK(!tutorial::ShouldShowFirstRunTutorial(true, true, false),
               "F6 trigger: the persisted record suppresses it forever");
    TEST_CHECK(!tutorial::ShouldShowFirstRunTutorial(true, false, true),
               "F6 trigger: an open modal defers the tutorial");

    // ---- (g) chrome hit test (28 DIP squares) ------------------------------
    TEST_CHECK(tutorial::HitTestChromeDip(790.0f, 28.0f) == tutorial::ChromeHit::Replay &&
                   tutorial::HitTestChromeDip(776.0f, 14.0f) == tutorial::ChromeHit::Replay,
               "F6 hit: replay hit square");
    TEST_CHECK(tutorial::HitTestChromeDip(826.0f, 28.0f) == tutorial::ChromeHit::Skip &&
                   tutorial::HitTestChromeDip(840.0f, 42.0f) == tutorial::ChromeHit::Skip,
               "F6 hit: skip hit square");
    TEST_CHECK(tutorial::HitTestChromeDip(400.0f, 300.0f) == tutorial::ChromeHit::None &&
                   tutorial::HitTestChromeDip(775.9f, 28.0f) == tutorial::ChromeHit::None,
               "F6 hit: the body is not a chrome target (click advances the scene)");

    // ---- (h) placement / DPI / small-work-area scale-down -------------------
    {
        const RECT work = {0, 0, 1920, 1080};
        const tutorial::Placement p = tutorial::PlanPlacement(work, 96);
        TEST_CHECK(p.width_px == 860 && p.height_px == 540 && p.x == 530 && p.y == 270,
                   "F6 placement: 1920x1080 @96 centers the 860x540 stage");
        const RECT work144 = {0, 0, 2560, 1440};
        const tutorial::Placement p2 = tutorial::PlanPlacement(work144, 144);
        TEST_CHECK(p2.width_px == 1290 && p2.height_px == 810 &&
                       p2.x == (2560 - 1290) / 2 && p2.y == (1440 - 810) / 2,
                   "F6 placement: 2560x1440 @144 scales the stage 1.5x and centers it");
        const RECT small_work = {0, 0, 800, 600}; // NB: 'small' is a Windows macro
        const tutorial::Placement p3 = tutorial::PlanPlacement(small_work, 96);
        TEST_CHECK(p3.width_px == 800 && p3.height_px == 502 && p3.x == 0 && p3.y == 49,
                   "F6 placement: a smaller work area scales the stage down proportionally");
        const RECT offset = {-1920, 0, 0, 1080};
        const tutorial::Placement p4 = tutorial::PlanPlacement(offset, 96);
        TEST_CHECK(p4.x == -1920 + (1920 - 860) / 2 && p4.y == 270,
                   "F6 placement: negative-origin work areas stay centered");
    }

    // ---- (i) frame probe (renderer-consistent state) ------------------------
    {
        const tutorial::FrameProbe s3 = tutorial::ProbeFrame(13600.0 + 3300.0);
        TEST_CHECK(s3.scene == 2 && s3.badge_dim > 0.99f && s3.cursor_visible,
                   "F6 probe: S3 F9-dim frame reports dimmed badge + visible cursor");
        const tutorial::FrameProbe s4 = tutorial::ProbeFrame(27500.0);
        TEST_CHECK(s4.scene == 3 && s4.engine_pick_bolt,
                   "F6 probe: S4 engine-pick frame reports bolt selected");
        const tutorial::FrameProbe idle = tutorial::ProbeFrame(500.0);
        TEST_CHECK(idle.scene == 0 && idle.badge_dim == 0.0f && !idle.engine_pick_bolt &&
                       !idle.cursor_visible,
                   "F6 probe: S1 entrance frame has no cursor and no badge");
    }

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] Unit F6 tutorial timeline/layout contracts passed." << std::endl;
    } else {
        std::cout << "[FAIL] Unit F6 tutorial timeline/layout contracts: "
                  << (g_failed_count - failures_before) << " check(s) failed." << std::endl;
    }
}

void TestUnitF6TutorialConfigAndWiring() {
    std::cout << "[RUN] Testing Unit F6 tutorial config key + main.cpp wiring..." << std::endl;
    const int failures_before = g_failed_count;
    using namespace emebalachat;

    // ---- additive config key `tutorial_shown` (default false) ---------------
    {
        AppConfig cfg;
        TEST_CHECK(!cfg.tutorial_shown && !cfg.GetSnapshot().tutorial_shown,
                   "F6 config: default tutorial_shown is false (member + snapshot)");
        for (const bool value : {false, true}) {
            AppConfig writer;
            writer.SetTutorialShown(value);
            TEST_CHECK(writer.tutorial_shown == value &&
                           writer.GetSnapshot().tutorial_shown == value,
                       "F6 config: locked SetTutorialShown reaches member + snapshot");
            const std::string json = writer.ToJsonString();
            TEST_CHECK(json.find(std::string("\"tutorial_shown\": ") +
                                 (value ? "true" : "false")) != std::string::npos,
                       "F6 config: tutorial_shown is always serialized");
            AppConfig reader;
            if (value) reader.SetTutorialShown(false); // non-default proof
            TEST_CHECK(reader.FromJsonString(json),
                       "F6 config: ToJsonString output parses back");
            TEST_CHECK(reader.tutorial_shown == value &&
                           reader.GetSnapshot().tutorial_shown == value,
                       "F6 config: round trip preserves tutorial_shown (member + snapshot)");
        }
        AppConfig absent;
        TEST_CHECK(absent.FromJsonString("{}") && !absent.tutorial_shown &&
                       !absent.GetSnapshot().tutorial_shown,
                   "F6 config: absent key keeps the compile-time default false (absent-safe)");
        AppConfig wrong_type;
        wrong_type.FromJsonString("{\"tutorial_shown\":17}");
        TEST_CHECK(!wrong_type.tutorial_shown,
                   "F6 config: non-bool tutorial_shown value is absent-safe");
        AppConfig both;
        both.SetTutorialShown(true);
        both.SetSandboxShown(true);
        AppConfig rt;
        rt.FromJsonString(both.ToJsonString());
        TEST_CHECK(rt.tutorial_shown && rt.sandbox_shown &&
                       rt.GetSnapshot().tutorial_shown && rt.GetSnapshot().sandbox_shown,
                   "F6 config: tutorial_shown and sandbox_shown round-trip together");
    }

    // ---- main.cpp lifecycle wiring pins --------------------------------------
    std::string main_src;
    if (ReadRepoSrc(L"src\\main.cpp", main_src)) {
        const std::size_t eligible =
            main_src.find("ShouldShowFirstRunTutorial(");
        TEST_CHECK(eligible != std::string::npos,
                   "F6 wiring: main.cpp consults the tutorial trigger predicate");
        TEST_CHECK(main_src.find("config.tutorial_shown =") == std::string::npos &&
                       main_src.find("config.tutorial_shown=") == std::string::npos,
                   "F6 wiring: no raw config.tutorial_shown write (locked verb only)");
        const std::size_t set_true = main_src.find("config.SetTutorialShown(true);");
        TEST_CHECK(set_true != std::string::npos && set_true > eligible,
                   "F6 wiring: tutorial_shown is persisted ONLY in the outcome callback");
        const std::size_t completed = main_src.find("TutorialOutcome::Completed", set_true);
        const std::size_t sandbox_true =
            main_src.find("config.SetSandboxShown(true);", set_true);
        TEST_CHECK(completed != std::string::npos && sandbox_true != std::string::npos &&
                       completed < sandbox_true,
                   "F6 wiring: COMPLETION also records sandbox_shown=true (supersedes W0.2 card)");
        TEST_CHECK(main_src.find("config.SetTutorialShown(true);") == set_true &&
                       main_src.find("config.SetTutorialShown(true);", set_true + 1) ==
                           std::string::npos,
                   "F6 wiring: no record-then-show write before the tutorial is shown");
        TEST_CHECK(main_src.find("first_run_tutorial.Show();") != std::string::npos,
                   "F6 wiring: the tutorial is shown from the startup trigger block");
        TEST_CHECK(main_src.find("!first_run_tutorial_presented && hook_started") !=
                       std::string::npos,
                   "F6 wiring: the sandbox card block is suppressed when the tutorial was presented");
        TEST_CHECK(main_src.find("TutorialWindow::OwnsPoint(pt)") != std::string::npos &&
                       main_src.find("TutorialWindow::OwnsPoint(release_pt)") !=
                           std::string::npos,
                   "F6 wiring: mouse-down / drag-release own-window exemptions");
        TEST_CHECK(main_src.find("TutorialWindow::IsVisibleOnAnyThread()") != std::string::npos,
                   "F6 wiring: Esc defers to the focused tutorial window (hook-thread safe)");
        TEST_CHECK(main_src.find("FirstRunSandboxState::ShouldShow(privacy_notice_fired_this_run") !=
                       std::string::npos,
                   "F6 wiring: the W0.2 sandbox card logic is preserved");
    } else {
        TEST_CHECK(false, "F6 wiring: src\\main.cpp readable");
    }

    // ---- language-free contract: EnumCount reads 450 (F6 added none; fix5b
    // added 2; 261227 5B added 3; 261229_0003 R1 added 1; 261230 added 7) ---
    volatile int f6_count = static_cast<int>(StringId::EnumCount);
    TEST_CHECK(f6_count == 450, "F6 i18n: EnumCount reads 450 (F6 added none; fix5b added 2; 261227 5B added 3; 261229_0003 R1 added 1; 261230 added 7)");

    std::string tut_src;
    if (ReadRepoSrc(L"src\\ui\\tutorial_window.cpp", tut_src)) {
        TEST_CHECK(tut_src.find("StringId::AppName") != std::string::npos,
                   "F6 a11y: the window name reuses the existing AppName StringId");
        TEST_CHECK(tut_src.find("DrawText(") == std::string::npos &&
                       tut_src.find("DrawTextLayout(") == std::string::npos,
                   "F6 language-free: the tutorial painter never draws text");
        TEST_CHECK(tut_src.find("ShouldShowFirstRunTutorial(bool privacy_notice_dismissed") !=
                       std::string::npos,
                   "F6 source: the trigger predicate is header-declared and defined");
    } else {
        TEST_CHECK(false, "F6 source: src\\ui\\tutorial_window.cpp readable");
    }

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] Unit F6 tutorial config key + wiring passed." << std::endl;
    } else {
        std::cout << "[FAIL] Unit F6 tutorial config key + wiring: "
                  << (g_failed_count - failures_before) << " check(s) failed." << std::endl;
    }
}

void TestUnitF6TutorialFrameCapture() {
    std::cout << "[RUN] Testing Unit F6 tutorial offscreen frame capture..." << std::endl;
    const int failures_before = g_failed_count;

    EnsureTestCaptureDir(L"test_out/tutorial_frames");
    const std::filesystem::path dir = TestCapturePath(L"test_out/tutorial_frames");
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);

    struct FrameSpec {
        double ms;
        const wchar_t* name;
        int scene;
    };
    // The prototype's QA frame list (qa/i3/*.png): all five scenes + hold,
    // including the S3 F9-dim frame (17200) and the S4 engine pick (27500).
    static const FrameSpec kFrames[] = {
        {500, L"t500.png", 0},     {2400, L"t2400.png", 0},   {3250, L"t3250.png", 0},
        {4300, L"t4300.png", 0},   {6100, L"t6100.png", 0},   {7000, L"t7000.png", 1},
        {9200, L"t9200.png", 1},   {11000, L"t11000.png", 1}, {12600, L"t12600.png", 1},
        {13400, L"t13400.png", 1}, {14000, L"t14000.png", 2}, {15100, L"t15100.png", 2},
        {16200, L"t16200.png", 2}, {17200, L"t17200.png", 2}, {19050, L"t19050.png", 2},
        {19600, L"t19600.png", 2}, {21000, L"t21000.png", 2}, {22500, L"t22500.png", 2},
        {23500, L"t23500.png", 2}, {24100, L"t24100.png", 2}, {24600, L"t24600.png", 2},
        {25000, L"t25000.png", 2}, {25800, L"t25800.png", 3}, {26700, L"t26700.png", 3},
        {27500, L"t27500.png", 3}, {28300, L"t28300.png", 3}, {29700, L"t29700.png", 3},
        {30900, L"t30900.png", 4}, {31600, L"t31600.png", 4}, {32400, L"t32400.png", 4},
        {33500, L"t33500.png", 5}, {35500, L"t35500.png", 5},
    };

    emebalachat::TutorialWindow tutorial;
    int rendered = 0;
    int scene_seen_mask = 0;
    for (const FrameSpec& f : kFrames) {
        const std::filesystem::path path = dir / f.name;
        if (tutorial.RenderFrameForTest(f.ms, path.c_str())) {
            ++rendered;
            if (emebalachat::tutorial::SceneIndexAt(f.ms) == f.scene) {
                scene_seen_mask |= (1 << f.scene);
            }
        } else {
            std::cerr << "[F6] frame render failed at t=" << f.ms << std::endl;
        }
    }
    TEST_CHECK(rendered == static_cast<int>(sizeof(kFrames) / sizeof(kFrames[0])),
               "F6 frames: all 32 prototype-matched frames render offscreen to PNG");
    TEST_CHECK(rendered >= 12 && scene_seen_mask == 0x3F,
               "F6 frames: at least 12 frames spanning all 5 scenes + hold");

    // Real PNG signature + non-trivial weight on the key evidence frames.
    for (const wchar_t* name : {L"t500.png", L"t11000.png", L"t17200.png", L"t27500.png",
                                L"t32400.png"}) {
        const std::filesystem::path path = dir / name;
        std::FILE* fp = nullptr;
        if (::_wfopen_s(&fp, path.c_str(), L"rb") == 0 && fp != nullptr) {
            unsigned char sig[8] = {};
            const std::size_t got = std::fread(sig, 1, 8, fp);
            std::fseek(fp, 0, SEEK_END);
            const long size = std::ftell(fp);
            std::fclose(fp);
            const bool png =
                got == 8 && sig[0] == 0x89 && sig[1] == 0x50 && sig[2] == 0x4E &&
                sig[3] == 0x47 && sig[4] == 0x0D && sig[5] == 0x0A && sig[6] == 0x1A &&
                sig[7] == 0x0A;
            TEST_CHECK(png && size > 2000, "F6 frames: captured frame is a real non-empty PNG");
        } else {
            TEST_CHECK(false, "F6 frames: captured frame file readable");
        }
    }
    // The two mandated evidence beats are captured with the right scene state.
    const emebalachat::tutorial::FrameProbe dim = emebalachat::tutorial::ProbeFrame(17200.0);
    TEST_CHECK(dim.scene == 2 && dim.badge_dim > 0.99f,
               "F6 frames: t17200 is the S3 F9-dim evidence frame");
    const emebalachat::tutorial::FrameProbe pick = emebalachat::tutorial::ProbeFrame(27500.0);
    TEST_CHECK(pick.scene == 3 && pick.engine_pick_bolt,
               "F6 frames: t27500 is the S4 engine-pick evidence frame");

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] Unit F6 tutorial offscreen frame capture passed." << std::endl;
    } else {
        std::cout << "[FAIL] Unit F6 tutorial offscreen frame capture: "
                  << (g_failed_count - failures_before) << " check(s) failed." << std::endl;
    }
}

// 261229 (layout fit) regression pin: the live tutorial path (0.55 scrim) must
// keep every meaningful-alpha pixel inside the letterboxed stage at ANY client
// geometry — the on-screen "animation escapes the window" report class.
void TestUnitF6TutorialLivePathBounds() {
    std::cout << "[RUN] Testing Unit F6 tutorial live-path stage bounds..." << std::endl;
    const int failures_before = g_failed_count;

    emebalachat::TutorialWindow tutorial;
    struct BoundsSpec {
        double ms;
        int w;
        int h;
        UINT dpi;
        const char* label;
    };
    const BoundsSpec kSpecs[] = {
        {9200.0, 860, 540, 96, "S2 strip, exact stage"},
        {11000.0, 860, 540, 96, "S2 host card + strip, exact stage"},
        {11000.0, 860, 405, 96, "wide client -> side letterbox"},
        {11000.0, 430, 540, 96, "tall client -> top/bottom letterbox"},
        {11000.0, 1290, 810, 144, "150% DPI stage"},
        {33500.0, 860, 540, 96, "S5 hold tail"},
    };
    for (const BoundsSpec& s : kSpecs) {
        const std::string msg =
            std::string("F6 bounds: live frame stays inside the stage (") + s.label + ")";
        TEST_CHECK(tutorial.CheckLivePathBoundsForTest(s.ms, s.w, s.h, s.dpi), msg.c_str());
    }

    // 261229 caption-sag pin (hollow-figure GetBounds fix): the S2 strip
    // caption ink must sit INSIDE the pill band (275..309 DIP) — pre-fix it
    // sagged to 303..320, hanging below the pill.
    TEST_CHECK(tutorial.CheckCaptionInkBandForTest(11000.0, 860, 540, 96, 290.0f, 265.0f, 586.0f,
                                                   315.0f, 277.0f, 307.0f),
               "F6 bounds: S2 strip caption ink sits inside the pill band (no sag)");
    // The same pin on a mid-scene frame and at 150% DPI.
    TEST_CHECK(tutorial.CheckCaptionInkBandForTest(12600.0, 860, 540, 96, 290.0f, 265.0f, 586.0f,
                                                   315.0f, 277.0f, 307.0f),
               "F6 bounds: mid-scene strip caption ink sits inside the pill band");
    TEST_CHECK(tutorial.CheckCaptionInkBandForTest(11000.0, 1290, 810, 144, 290.0f, 265.0f,
                                                   586.0f, 315.0f, 277.0f, 307.0f),
               "F6 bounds: strip caption ink centered at 150% DPI");

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] Unit F6 tutorial live-path bounds passed." << std::endl;
    } else {
        std::cout << "[FAIL] Unit F6 tutorial live-path bounds: "
                  << (g_failed_count - failures_before) << " check(s) failed." << std::endl;
    }
}

void TestUnitF6TutorialWindowLifecycle() {
    std::cout << "[RUN] Testing Unit F6 tutorial window lifecycle (hidden)..." << std::endl;
    const int failures_before = g_failed_count;
    using namespace emebalachat;

    TutorialWindow tutorial;
    TEST_CHECK(tutorial.Hwnd() == nullptr && !tutorial.IsVisible(),
               "F6 lifecycle: a fresh TutorialWindow owns no window");
    int outcomes = 0;
    HINSTANCE inst = ::GetModuleHandleW(nullptr);
    const bool created = tutorial.Create(inst, [&outcomes](TutorialOutcome) { ++outcomes; });
    TEST_CHECK(created && tutorial.Hwnd() != nullptr && ::IsWindow(tutorial.Hwnd()),
               "F6 lifecycle: Create registers the class and creates the layered window");
    if (created) {
        // The test NEVER shows the window (zero desktop pixels): the atomic
        // own-window publication stays empty until Show().
        TEST_CHECK(!tutorial.IsVisible() && !::IsWindowVisible(tutorial.Hwnd()),
                   "F6 lifecycle: Create leaves the window hidden");
        TEST_CHECK(!TutorialWindow::IsVisibleOnAnyThread(),
                   "F6 lifecycle: the atomic visible publication is empty before Show()");
        TEST_CHECK(!TutorialWindow::OwnsPoint(POINT{ 10, 10 }),
                   "F6 lifecycle: OwnsPoint is false while no tutorial is published");
        const LONG_PTR ex_style = ::GetWindowLongPtrW(tutorial.Hwnd(), GWL_EXSTYLE);
        TEST_CHECK((ex_style & WS_EX_LAYERED) != 0 && (ex_style & WS_EX_TOPMOST) != 0 &&
                       (ex_style & WS_EX_TOOLWINDOW) != 0,
                   "F6 lifecycle: layered TOPMOST+TOOLWINDOW window");
        const LONG_PTR style = ::GetWindowLongPtrW(tutorial.Hwnd(), GWL_STYLE);
        TEST_CHECK((style & WS_POPUP) != 0 && (style & WS_CAPTION) == 0 &&
                       (style & WS_THICKFRAME) == 0,
                   "F6 lifecycle: borderless WS_POPUP (no caption, no frame)");
        wchar_t title[128] = {};
        ::GetWindowTextW(tutorial.Hwnd(), title, 128);
        TEST_CHECK(std::wstring(title) == I18n::Get(StringId::AppName),
                   "F6 lifecycle: the UIA window name reuses the AppName StringId");
        // Close destroys without firing the outcome callback (no done/skip).
        tutorial.Close();
        TEST_CHECK(tutorial.Hwnd() == nullptr && !tutorial.IsVisible() && outcomes == 0,
                   "F6 lifecycle: Close destroys the window without an outcome callback");
        // Create again on the same object (retry path).
        const bool again =
            tutorial.Create(inst, [](TutorialOutcome) {});
        TEST_CHECK(again && tutorial.Hwnd() != nullptr,
                   "F6 lifecycle: the same object can Create again after Close");
        tutorial.Close();
        TEST_CHECK(tutorial.Hwnd() == nullptr, "F6 lifecycle: final Close clears the hwnd");
    }

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] Unit F6 tutorial window lifecycle passed." << std::endl;
    } else {
        std::cout << "[FAIL] Unit F6 tutorial window lifecycle: "
                  << (g_failed_count - failures_before) << " check(s) failed." << std::endl;
    }
}
