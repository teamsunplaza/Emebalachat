// 261209_0001 U5 (v0.10.13): config-owned target identity and F2 drag pin
// predicate. The common runner registration is intentionally deferred.
namespace target_revision_tests {

inline void TestTargetRevisionMatrix() {
    AppConfig config;

    const AppConfig::Snapshot initial = config.GetSnapshot();
    TEST_CHECK(initial.type_target_revision == 0,
               "target revision: Type starts at zero");
    TEST_CHECK(initial.drag_target_revision == 0,
               "target revision: Drag starts at zero");

    config.SetTypeLanguages("Korean", "English");
    AppConfig::Snapshot current = config.GetSnapshot();
    TEST_CHECK(current.type_target_revision == 0 && current.drag_target_revision == 0,
               "target revision: source-only change does not advance either revision");

    config.SetTypeLanguages("Korean", "English");
    current = config.GetSnapshot();
    TEST_CHECK(current.type_target_revision == 0,
               "target revision: same-value Type target does not advance");

    config.SetTypeLanguages("Korean", "Japanese");
    current = config.GetSnapshot();
    TEST_CHECK(current.type_target_revision == 1 && current.drag_target_revision == 0,
               "target revision: Type target change advances only Type");

    config.SetDragLanguages("Auto Detect", "English");
    current = config.GetSnapshot();
    TEST_CHECK(current.type_target_revision == 1 && current.drag_target_revision == 0,
               "target revision: source-only Drag change leaves both revisions unchanged");

    config.SetDragLanguages("Auto Detect", "English");
    current = config.GetSnapshot();
    TEST_CHECK(current.drag_target_revision == 0,
               "target revision: same-value Drag target does not advance");

    config.SetDragLanguages("Auto Detect", "Korean");
    current = config.GetSnapshot();
    TEST_CHECK(current.type_target_revision == 1 && current.drag_target_revision == 1,
               "target revision: Drag target change advances only Drag");

    config.SetDragTargetPinned(true);
    current = config.GetSnapshot();
    TEST_CHECK(current.drag_target_revision == 1,
               "target revision: pin-only write does not advance Drag revision");
    config.SetDragTargetPinned(false);
    TEST_CHECK(config.GetSnapshot().drag_target_revision == 1,
               "target revision: unpin-only write does not advance Drag revision");

    config.SetUiLanguage("ko");
    config.SetUiTheme("editorial");
    config.SetEngineTypeName("google");
    current = config.GetSnapshot();
    TEST_CHECK(current.type_target_revision == 1 && current.drag_target_revision == 1,
               "target revision: UI locale, theme and engine changes leave identities unchanged");

    const std::uint64_t type_before_aba = current.type_target_revision;
    const std::uint64_t drag_before_aba = current.drag_target_revision;
    config.SetTypeLanguages("Korean", "English");
    config.SetTypeLanguages("Korean", "Japanese");
    config.SetDragLanguages("Auto Detect", "English");
    config.SetDragLanguages("Auto Detect", "Korean");
    current = config.GetSnapshot();
    TEST_CHECK(current.type_target_revision == type_before_aba + 2 &&
                   current.drag_target_revision == drag_before_aba + 2,
               "target revision: A->B->A retains both target changes");

    config.SetLanguages("Japanese", "Vietnamese");
    current = config.GetSnapshot();
    TEST_CHECK(current.type_target_revision == type_before_aba + 2 &&
                   current.drag_target_revision == drag_before_aba + 2,
               "target revision: legacy SetLanguages pair does not advance runtime identities");
}

inline void TestTargetRevisionSerialization() {
    AppConfig source;
    const std::string initial_json = source.ToJsonString();
    source.SetTypeLanguages("Auto Detect", "Japanese");
    source.SetDragLanguages("Auto Detect", "Korean");
    source.SetDragTargetPinned(true);
    const std::string changed_json = source.ToJsonString();

    TEST_CHECK(initial_json.find("revision") == std::string::npos &&
                   changed_json.find("revision") == std::string::npos,
               "target revision: no revision key is serialized");

    AppConfig control;
    TEST_CHECK(control.FromJsonString(initial_json), "target revision: baseline JSON parses");
    control.SetTypeLanguages("Auto Detect", "Japanese");
    control.SetDragLanguages("Auto Detect", "Korean");
    control.SetDragTargetPinned(true);
    TEST_CHECK(control.ToJsonString() == changed_json,
               "target revision: identical values produce byte-identical config regardless of revisions");

    AppConfig restarted;
    TEST_CHECK(restarted.FromJsonString(changed_json), "target revision: changed JSON parses");
    const AppConfig::Snapshot loaded = restarted.GetSnapshot();
    TEST_CHECK(loaded.type_target_revision == 0 && loaded.drag_target_revision == 0,
               "target revision: load starts fresh process-local identities");
    TEST_CHECK(loaded.type_target_language == "Japanese" &&
                   loaded.drag_target_language == "Korean" &&
                   loaded.drag_target_pinned,
               "target revision: persisted target values and F2 provenance survive load");

    restarted.SetTypeLanguages("Auto Detect", "English");
    restarted.SetDragLanguages("Auto Detect", "Japanese");
    const AppConfig::Snapshot changed_after_load = restarted.GetSnapshot();
    TEST_CHECK(changed_after_load.type_target_revision == 1 &&
                   changed_after_load.drag_target_revision == 1 &&
                   changed_after_load.type_target_language == "English" &&
                   changed_after_load.drag_target_language == "Japanese" &&
                   changed_after_load.drag_target_pinned,
               "target revision: post-load target writes increment from zero without changing pin provenance");

    AppConfig reused;
    reused.SetTypeLanguages("Auto Detect", "Japanese");
    reused.SetDragLanguages("Auto Detect", "Korean");
    TEST_CHECK(reused.FromJsonString(changed_json),
               "target revision: an existing config can reload persisted JSON");
    TEST_CHECK(reused.GetSnapshot().type_target_revision == 0 &&
                   reused.GetSnapshot().drag_target_revision == 0,
               "target revision: reload resets the previous process-local identities");
}

inline void TestShouldPinDragTargetMatrix() {
    const LanguageSyncPlan drag_plan = PlanLanguageSync(
        LanguageContext::Drag, "Auto Detect", "English", "Korean", "Japanese");
    const LanguageSyncPlan same_plan = PlanLanguageSync(
        LanguageContext::Drag, "Auto Detect", "English", "Auto Detect", "English");
    const LanguageSyncPlan source_plan = PlanLanguageSync(
        LanguageContext::Drag, "Auto Detect", "English", "Korean", "");
    const LanguageSyncPlan invalid_plan = PlanLanguageSync(
        LanguageContext::Drag, "Auto Detect", "English", "", "Not A Language");
    const LanguageSyncPlan type_plan = PlanLanguageSync(
        LanguageContext::Type, "Auto Detect", "English", "Korean", "Japanese");

    TEST_CHECK(drag_plan.valid && drag_plan.changed,
               "pin predicate: changed Drag plan fixture is valid and changed");
    TEST_CHECK(same_plan.valid && !same_plan.changed,
               "pin predicate: same-target Drag plan fixture is valid and unchanged");
    TEST_CHECK(!same_plan.changed,
               "pin predicate: the same-value plan requests a target but changes neither field");
    TEST_CHECK(source_plan.valid && source_plan.changed &&
                   source_plan.target_language == "English",
               "pin predicate: source-only Drag plan fixture is valid and changed only in source");
    TEST_CHECK(!invalid_plan.valid,
               "pin predicate: unresolvable target fixture is invalid");
    TEST_CHECK(type_plan.valid && type_plan.changed,
               "pin predicate: Type plan fixture is valid and changed");

    TEST_CHECK(ShouldPinDragTarget(true, drag_plan.valid, true, "English", drag_plan.target_language),
               "pin predicate: explicit actual Drag target change pins");
    TEST_CHECK(!ShouldPinDragTarget(true, same_plan.valid, true, "English", same_plan.target_language),
               "pin predicate: same-value Drag re-pick does not pin");
    TEST_CHECK(!ShouldPinDragTarget(true, source_plan.valid, false, "English", source_plan.target_language),
               "pin predicate: source-only Drag request does not pin");
    TEST_CHECK(!ShouldPinDragTarget(true, source_plan.valid, true, "English", source_plan.target_language),
               "pin predicate: target_requested cannot pin an unchanged planned target");
    TEST_CHECK(!ShouldPinDragTarget(true, invalid_plan.valid, true, "English", invalid_plan.target_language),
               "pin predicate: invalid Drag plan never pins");
    TEST_CHECK(!ShouldPinDragTarget(false, type_plan.valid, true, "English", type_plan.target_language),
               "pin predicate: Type target change never sets the Drag pin");

    for (int mask = 0; mask < 16; ++mask) {
        const bool is_drag = (mask & 1) != 0;
        const bool plan_valid = (mask & 2) != 0;
        const bool target_requested = (mask & 4) != 0;
        const bool changed = (mask & 8) != 0;
        const bool expected = is_drag && plan_valid && target_requested && changed;
        TEST_CHECK(ShouldPinDragTarget(is_drag, plan_valid, target_requested,
                                       "English", changed ? "Japanese" : "English") == expected,
                   "pin predicate: full four-input truth table");
    }
}

// 261209_0001 R-07: the former "overflow reasoning" runtime checks
// (maximum + 1 == 0 and friends) were tautologies about C++ unsigned
// arithmetic, not about AppConfig - no product path can drive the real
// Snapshot counter to wrap without a production seam. What is load-bearing
// is the TYPE contract (both counters are std::uint64_t, so a wrap is a
// defined unsigned epoch change, never signed overflow UB) plus the REAL
// revision behavior, which the matrix and serialization tests above pin.
inline void TestTargetRevisionCounterTypePins() {
    static_assert(std::is_same_v<decltype(AppConfig::Snapshot{}.type_target_revision),
                                 std::uint64_t>);
    static_assert(std::is_same_v<decltype(AppConfig::Snapshot{}.drag_target_revision),
                                 std::uint64_t>);
}

inline void RegisterTests() {
    // 261209_0001 R-03: the [RUN] banner prints BEFORE any check runs.
    std::cout << "[RUN] 261209_0001 target revision and F2 pin tests" << std::endl;
    TestTargetRevisionMatrix();
    TestTargetRevisionSerialization();
    TestShouldPinDragTargetMatrix();
    TestTargetRevisionCounterTypePins();
}

} // namespace target_revision_tests
