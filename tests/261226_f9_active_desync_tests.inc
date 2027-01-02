// 261226_0001 Wave 0 Unit A: F9 effective-active desync regression suite.

void TestEffectiveBadgeStatusTruthTable() {
    std::cout << "[RUN] Testing F9 EffectiveBadgeStatus truth table..." << std::endl;
    const int failures_before = g_failed_count;

    TEST_CHECK(EffectiveBadgeStatus(false, 0) == BadgeStatus::Disabled,
               "F9 truth table: inactive + idle is Disabled");
    TEST_CHECK(EffectiveBadgeStatus(false, 1) == BadgeStatus::Disabled,
               "F9 truth table: inactive + one translation is Disabled");
    TEST_CHECK(EffectiveBadgeStatus(false, 2) == BadgeStatus::Disabled,
               "F9 truth table: inactive + translating is Disabled");
    TEST_CHECK(EffectiveBadgeStatus(true, 0) == BadgeStatus::Active,
               "F9 truth table: active + idle is Active");
    TEST_CHECK(EffectiveBadgeStatus(true, 1) == BadgeStatus::Translating,
               "F9 truth table: active + one translation is Translating");
    TEST_CHECK(EffectiveBadgeStatus(true, 2) == BadgeStatus::Translating,
               "F9 truth table: active + overlapping translations is Translating");
    TEST_CHECK(EffectiveBadgeStatus(true, -1) == BadgeStatus::Active,
               "F9 truth table: a negative count is treated as idle");

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] F9 EffectiveBadgeStatus truth table passed." << std::endl;
    } else {
        std::cout << "[FAIL] F9 EffectiveBadgeStatus truth table: "
                  << (g_failed_count - failures_before) << " check(s) failed." << std::endl;
    }
}

void TestBadgeStatusReorderingAndOverlap() {
    std::cout << "[RUN] Testing F9 badge reorder + overlap..." << std::endl;
    const int failures_before = g_failed_count;

    FloatingBadge badge;
    badge.SetEffectiveActive(true);
    {
        FloatingBadge::BadgeTranslatingScope first(badge);
        FloatingBadge::BadgeTranslatingScope second(badge);
        TEST_CHECK(badge.StatusForTest() == BadgeStatus::Translating,
                   "F9 overlap: two live scopes keep the badge Translating");
        badge.SetEffectiveActive(false);
        TEST_CHECK(badge.StatusForTest() == BadgeStatus::Disabled,
                   "F9 RC-1: pause wins over live worker scopes");
    }
    TEST_CHECK(badge.StatusForTest() == BadgeStatus::Disabled,
               "F9 RC-1: worker completion after pause cannot restore Active");

    badge.SetEffectiveActive(true);
    TEST_CHECK(badge.StatusForTest() == BadgeStatus::Active,
               "F9 overlap: the final scope end restores Active only while active");

    // Forced queue-crossing reorder: the state changes before the value-free
    // WM_BADGE_SET_STATUS wake-up is consumed. Rendering recomputes from state.
    badge.SetEffectiveActive(true);
    badge.SetEffectiveActive(false);
    badge.Render();
    TEST_CHECK(badge.StatusForTest() == BadgeStatus::Disabled,
               "F9 RC-2: a deferred value-free wake-up cannot restore stale Active");

    std::string badge_src;
    TEST_CHECK(ReadRepoSrc(L"src\\ui\\badge.cpp", badge_src),
               "F9 RC-2: badge source is readable");
    TEST_CHECK(badge_src.find("static_cast<BadgeStatus>(wParam)") == std::string::npos,
               "F9 RC-2: WM_BADGE_SET_STATUS never applies a raw wParam status");
    size_t status_wakeups = 0;
    for (size_t at = badge_src.find("WM_BADGE_SET_STATUS, 0, 0");
         at != std::string::npos;
         at = badge_src.find("WM_BADGE_SET_STATUS, 0, 0", at + 1)) {
        ++status_wakeups;
    }
    TEST_CHECK(status_wakeups >= 2,
               "F9 RC-2: all status wake-ups carry no payload");

    std::string worker_src;
    std::string main_src;
    TEST_CHECK(ReadRepoSrc(L"src\\worker.cpp", worker_src) &&
               ReadRepoSrc(L"src\\main.cpp", main_src),
               "F9 RC-1: worker/main sources are readable");
    size_t translating_scopes = 0;
    for (size_t at = worker_src.find("BadgeTranslatingScope badge_translating(badge_);");
         at != std::string::npos;
         at = worker_src.find("BadgeTranslatingScope badge_translating(badge_);", at + 1)) {
        ++translating_scopes;
    }
    for (size_t at = main_src.find("BadgeTranslatingScope badge_translating(badge);");
         at != std::string::npos;
         at = main_src.find("BadgeTranslatingScope badge_translating(badge);", at + 1)) {
        ++translating_scopes;
    }
    TEST_CHECK(translating_scopes == 5,
               "F9 RC-1: all five worker paths use RAII translating scopes");
    TEST_CHECK(worker_src.find("BadgeStatus::Active") == std::string::npos &&
               main_src.find("BadgeStatus::Active") == std::string::npos,
               "F9 RC-1: worker paths never force BadgeStatus::Active");

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] F9 badge reorder + overlap passed." << std::endl;
    } else {
        std::cout << "[FAIL] F9 badge reorder + overlap: "
                  << (g_failed_count - failures_before) << " check(s) failed." << std::endl;
    }
}

void TestTrayFxLatestActiveState() {
    std::cout << "[RUN] Testing F9 tray fx latest-active state..." << std::endl;
    const int failures_before = g_failed_count;

    SystemTray tray;
    std::atomic<bool> latest_active{true};
    tray.SetActiveStateResolver([&]() { return latest_active.load(std::memory_order_relaxed); });
    tray.UpdateStatus(true, {}, "AUTO", "EN", "AUTO", "EN", false, true, true);
    latest_active.store(false, std::memory_order_relaxed);
    tray.ApplyPendingStatus();
    TEST_CHECK(!tray.ActiveForTest(),
               "F9 RC-4: tray apply reads latest EffectiveActive, not queued active=true");

    std::string hook_src;
    std::string tray_src;
    std::string main_src;
    TEST_CHECK(ReadRepoSrc(L"src\\hook.cpp", hook_src),
               "F9 RC-4: hook source is readable");
    TEST_CHECK(ReadRepoSrc(L"src\\ui\\tray.cpp", tray_src),
               "F9 RC-4: tray source is readable");
    TEST_CHECK(ReadRepoSrc(L"src\\main.cpp", main_src),
               "F9 RC-4: main source is readable");
    TEST_CHECK(hook_src.find("DispatchHotkeyFx([this, active]") != std::string::npos &&
               hook_src.find("if (active) {") != std::string::npos,
               "F9 RC-4: audio keeps the transition edge while tray state uses latest active");
    TEST_CHECK(main_src.find("DispatchActiveObserver([&hook, &tooltip, active]") !=
                   std::string::npos &&
               main_src.find("const std::wstring body = std::wstring(active") !=
                   std::string::npos,
               "F9 RC-4: the bubble cue keeps the transition edge");
    TEST_CHECK(hook_src.find("tray_sync_dirty_") != std::string::npos &&
               hook_src.find("hotkey_fx_queue_.clear()") != std::string::npos,
               "F9 RC-4: dropping queued fx work marks tray resync dirty");
    TEST_CHECK(tray_src.find("active_state_resolver_") != std::string::npos,
               "F9 RC-4: tray apply owns the latest-active resolver seam");

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] F9 tray fx latest-active state passed." << std::endl;
    } else {
        std::cout << "[FAIL] F9 tray fx latest-active state: "
                  << (g_failed_count - failures_before) << " check(s) failed." << std::endl;
    }
}

void TestKeyboardHookReinstallRecoveryFromFailedStart() {
    std::cout << "[RUN] Testing F9 hook reinstall recovery..." << std::endl;
    const int failures_before = g_failed_count;

    TEST_CHECK(!ShouldHookWatchdogReinstall(false, false, false, false, false),
               "F9 watchdog: stopped-by-user intent does not reinstall");
    TEST_CHECK(!ShouldHookWatchdogReinstall(false, true, false, true, true),
               "F9 watchdog: no desired intent means no periodic or spike reinstall");
    TEST_CHECK(ShouldHookWatchdogReinstall(true, false, false, false, false),
               "F9 watchdog: desired + failed start retries");
    TEST_CHECK(ShouldHookWatchdogReinstall(true, true, false, false, false),
               "F9 watchdog: desired + unhealthy running hook retries");
    TEST_CHECK(ShouldHookWatchdogReinstall(true, true, true, false, true),
               "F9 watchdog: a callback spike reinstalls even while healthy");
    TEST_CHECK(ShouldHookWatchdogReinstall(true, true, true, true, false),
               "F9 watchdog: desired + healthy hook honors periodic self-heal");
    TEST_CHECK(!ShouldHookWatchdogReinstall(true, true, true, false, false),
               "F9 watchdog: healthy hook waits between periodic reinstalls");

    AppConfig cfg;
    TranslationManager engine(EngineType::GoogleTranslate, "");
    FloatingBadge badge;
    SystemTray tray;
    PipelineWorker worker(cfg, engine, badge);
    KeyboardHook hook(cfg, worker, badge, tray);

    TEST_CHECK(hook.Start(), "F9 recovery: initial Start succeeds");
    TEST_CHECK(hook.IsDesiredRunning(), "F9 recovery: Start records desired intent");
    hook.StopForReinstall();
    TEST_CHECK(!hook.IsRunning() && hook.IsDesiredRunning(),
               "F9 RC-3A: interrupted/failed start keeps desired intent");
    TEST_CHECK(hook.Reinstall(),
               "F9 RC-3A: Reinstall retries even though running_ is false");
    TEST_CHECK(hook.IsRunning() && hook.IsHealthy(),
               "F9 RC-3B: retry restores a healthy hook");
    hook.Stop();
    TEST_CHECK(!hook.IsDesiredRunning(),
               "F9 RC-3A: explicit Stop clears desired intent");
    TEST_CHECK(!hook.Reinstall(),
               "F9 RC-3A: Reinstall after explicit Stop remains a no-op");

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] F9 hook reinstall recovery passed." << std::endl;
    } else {
        std::cout << "[FAIL] F9 hook reinstall recovery: "
                  << (g_failed_count - failures_before) << " check(s) failed." << std::endl;
    }
}

void TestToggleRepeatFilter() {
    std::cout << "[RUN] Testing F9 toggle repeat filter..." << std::endl;
    const int failures_before = g_failed_count;

    ToggleRepeatFilter filter;
    TEST_CHECK(filter.OnKeyDown(true), "F9 repeat: first matched keydown is an edge");
    TEST_CHECK(!filter.OnKeyDown(true), "F9 repeat: held matched keydown is suppressed");
    TEST_CHECK(!filter.OnKeyDown(false), "F9 repeat: unrelated keydown is not an edge");
    filter.OnKeyUp(VK_F10, VK_F9);
    TEST_CHECK(!filter.OnKeyDown(true), "F9 repeat: unrelated keyup does not clear the latch");
    filter.OnKeyUp(VK_F9, VK_F9);
    TEST_CHECK(filter.OnKeyDown(true), "F9 repeat: matching keyup re-arms the edge");
    filter.Reset();
    TEST_CHECK(filter.OnKeyDown(true), "F9 repeat: Reset re-arms a lost-keyup latch");
    filter.Reset();
    TEST_CHECK(filter.OnKeyDown(true), "F9 repeat: held edge before reinstall");
    TEST_CHECK(!filter.OnKeyDown(true),
               "F9 repeat: first keydown while still held after reinstall is suppressed");
    filter.OnKeyUp(VK_F9, VK_F9);
    TEST_CHECK(filter.OnKeyDown(true),
               "F9 repeat: first keydown after matching keyup toggles again");

    std::string hook_src;
    TEST_CHECK(ReadRepoSrc(L"src\\hook.cpp", hook_src),
               "F9 repeat: hook source is readable");
    TEST_CHECK(hook_src.find("const bool cold_start = !desired_running_.exchange(true,") !=
                   std::string::npos &&
               hook_src.find("if (cold_start) toggle_repeat_filter_.Reset();") !=
                   std::string::npos,
               "F9 repeat: only a cold Start resets the latch");
    const size_t stop_for_reinstall = hook_src.find("void KeyboardHook::StopForReinstall()");
    const size_t stop = hook_src.find("void KeyboardHook::Stop()", stop_for_reinstall);
    TEST_CHECK(stop_for_reinstall != std::string::npos && stop != std::string::npos &&
               hook_src.substr(stop_for_reinstall, stop - stop_for_reinstall)
                       .find("toggle_repeat_filter_.Reset()") == std::string::npos,
               "F9 repeat: reinstall teardown keeps a held latch armed");
    TEST_CHECK(hook_src.find("toggle_repeat_filter_.OnKeyDown(") != std::string::npos,
               "F9 repeat: LowLevelKeyboardProc consumes the edge filter");
    TEST_CHECK(hook_src.find("toggle_repeat_filter_.Reset()") != std::string::npos,
               "F9 repeat: cold-start and picker paths reset the latch");

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] F9 toggle repeat filter passed." << std::endl;
    } else {
        std::cout << "[FAIL] F9 toggle repeat filter: "
                  << (g_failed_count - failures_before) << " check(s) failed." << std::endl;
    }
}

void TestStartupHookFailureUiState() {
    std::cout << "[RUN] Testing F9 startup-failure UI state..." << std::endl;
    const int failures_before = g_failed_count;

    FloatingBadge badge;
    badge.SetEffectiveActive(false);
    TEST_CHECK(badge.StatusForTest() == BadgeStatus::Disabled,
               "F9 startup failure: badge reflects effective_active=false");

    std::string hook_src;
    std::string main_src;
    TEST_CHECK(ReadRepoSrc(L"src\\hook.cpp", hook_src),
               "F9 startup failure: hook source is readable");
    TEST_CHECK(ReadRepoSrc(L"src\\main.cpp", main_src),
               "F9 startup failure: main source is readable");
    // 270101 WAVE-D Phase 3: the hook-lifecycle timers are ControllerWndProc's,
    // now in src/app_controller.cpp.
    std::string ctrl_src;
    TEST_CHECK(ReadAppControllerSrc(ctrl_src),
               "F9 startup failure: controller source is readable");
    TEST_CHECK(hook_src.find("PublishEffectiveState()") != std::string::npos,
               "F9 startup failure: Start/Stop publish derived effective state");
    TEST_CHECK(main_src.find("hook.IsActive() ? 1 : 0") == std::string::npos,
               "F9 startup failure: startup diagnostics use effective health");
    TEST_CHECK(ctrl_src.find("ShouldHookWatchdogReinstall(") != std::string::npos,
               "F9 startup failure: production watchdog uses the pinned pure gate");
    TEST_CHECK(ctrl_src.find("MAIN/HookLifecycle/005: keyboard callback spike") !=
                   std::string::npos,
               "F9 startup failure: callback spikes have a distinct shape-only log");
    const size_t tooltip_decl = main_src.find("emebalachat::TooltipWindow tooltip;");
    const size_t hook_decl = main_src.find("emebalachat::KeyboardHook hook(");
    TEST_CHECK(tooltip_decl != std::string::npos && hook_decl != std::string::npos &&
               tooltip_decl < hook_decl,
               "F9 startup failure: tooltip is declared before hook and outlives fx observers");

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] F9 startup-failure UI state passed." << std::endl;
    } else {
        std::cout << "[FAIL] F9 startup-failure UI state: "
                  << (g_failed_count - failures_before) << " check(s) failed." << std::endl;
    }
}
