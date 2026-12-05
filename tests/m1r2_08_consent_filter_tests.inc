// ---------------------------------------------------------------------------
// 261203_0001 M1R2-08 (accepted test-closure row, fix-list-m1-round2.md):
// "M1-11 consent filter has zero test pins" — CLOSED here.
//
// The filter now lives in src/repair_consent_filter.hpp as a PURE core
// (IsBuiltinModelLeaf / DropBuiltinModelLeaves) plus a serves-gated wrapper
// (RepairMissingExcludingServedBuiltinModel(missing, bool)) whose filesystem
// probe is injected as a bool, so the whole consent decision is unit-testable
// here without touching the real store. Pins:
//   1  serves=false (fresh install / unknown store): the set is returned
//      VERBATIM — every gap is repaired, including a built-in model row
//      (declined-upgrade consent only applies once a known builtin serves).
//   2  serves=true + canonical leaf (bare or path-prefixed): dropped.
//   3  serves=true + legacy leaf (bare or path-prefixed): dropped.
//   4  serves=true: non-model entries (registry.json, engine binaries, the
//      worker manifest, unrelated/user model files, id-form strings) are kept
//      verbatim and in order — binary gaps still repair.
//   5  serves=true + only builtin models in the set: the result is EMPTY —
//      the caller maps empty to bootstrap/019 success-with-log (NOT a
//      failure); the main.cpp call-site mapping is pinned structurally.
//   6  Narrowness: the id forms ("hy-mt2-1.8b-q8" / "hy-mt3-1.8b-q8") are NOT
//      model-file leaves and survive the filter.
//   7  (261205_0002 R2-05) Negative input shapes: the splitter is
//      FORWARD-SLASH-only (the missing-entry vocabulary is "engine/" /
//      "models/" prefixes and bare filenames), so a backslash-separated or
//      absolute-backslash entry is NOT a builtin leaf and is kept verbatim,
//      while an absolute path whose last FORWARD-SLASH segment is a builtin
//      filename is still dropped by leaf. Pins freeze that boundary so a
//      future separator-aware splitter must flip them deliberately.
// ---------------------------------------------------------------------------

#include <string>
#include <vector>

namespace m1r2_08_consent_filter_tests {

void TestM1R2_08ConsentFilter() {
    std::cout << "[TEST] M1R2-08 served-builtin repair consent filter..."
              << std::endl;
    const int failures_before = g_failed_count;
    namespace rc = emebalachat::repair_consent;

    const std::string kCanonicalFile = "Hy-MT3-1.8B-Q8_0.gguf";
    const std::string kLegacyFile = "Hy-MT2-1.8B-Q8_0.gguf";
    const std::string kRegistry = "registry.json";
    const std::string kWorkerManifest = "worker.ggml-translate.manifest";
    const std::string kEngineBin = "engine/Emebala.Engine.exe";
    const std::string kUserModel = "models/my-user-model.gguf";

    // ---- 1: no serving builtin -> verbatim (declined-upgrade consent is
    //         irrelevant on a store with no serving builtin) ---------------
    {
        const std::vector<std::string> in{kCanonicalFile, kRegistry, kLegacyFile};
        const auto out = rc::RepairMissingExcludingServedBuiltinModel(in, false);
        TEST_CHECK(out == in,
                   "M1R2-08: serves=false returns the missing set verbatim (a "
                   "fresh install still repairs a built-in model gap)");
    }

    // ---- 2/3: serving builtin -> both model leaves dropped ---------------
    {
        const std::vector<std::string> in{kCanonicalFile, kLegacyFile};
        TEST_CHECK(rc::RepairMissingExcludingServedBuiltinModel(in, true).empty(),
                   "M1R2-08: serves=true drops both built-in model leaves");
        const std::vector<std::string> in2{"models/" + kCanonicalFile,
                                           "engine/" + kLegacyFile};
        TEST_CHECK(rc::RepairMissingExcludingServedBuiltinModel(in2, true).empty(),
                   "M1R2-08: path-prefixed built-in model leaves are dropped "
                   "(the LEAF is matched, not the whole entry)");
        // Case folding parity with the model verifier's comparison.
        const std::vector<std::string> in3{"hy-mt3-1.8b-q8_0.gguf"};
        TEST_CHECK(rc::RepairMissingExcludingServedBuiltinModel(in3, true).empty(),
                   "M1R2-08: the leaf match is ASCII case-insensitive (the "
                   "verifier's comparison, not locale rules)");
    }

    // ---- 4: non-model entries survive verbatim and in order --------------
    {
        const std::vector<std::string> in{kRegistry, kWorkerManifest, kEngineBin,
                                          kCanonicalFile, kUserModel};
        const std::vector<std::string> want{kRegistry, kWorkerManifest, kEngineBin,
                                            kUserModel};
        const auto out = rc::RepairMissingExcludingServedBuiltinModel(in, true);
        TEST_CHECK(out == want,
                   "M1R2-08: registry.json, the worker manifest, engine binaries "
                   "and user models are kept verbatim and in order — a genuine "
                   "binary gap is still repaired");
    }

    // ---- 5: filtered-empty is the success-with-log signal -----------------
    {
        const std::vector<std::string> in{kCanonicalFile};
        TEST_CHECK(rc::RepairMissingExcludingServedBuiltinModel(in, true).empty() &&
                       rc::RepairMissingExcludingServedBuiltinModel({}, true).empty() &&
                       rc::RepairMissingExcludingServedBuiltinModel({}, false).empty(),
                   "M1R2-08: a fully filtered (or empty) set is EMPTY — the "
                   "caller treats it as nothing-to-repair, not a failure");
        const std::filesystem::path main_cpp = ResolveRepoFile(L"src\\main.cpp");
        if (main_cpp.empty()) {
            std::cout << "[SKIP] src/main.cpp not resolvable; M1R2-08 call-site "
                         "pin skipped." << std::endl;
        } else {
            std::ifstream in_src(main_cpp, std::ios::binary);
            const std::string src((std::istreambuf_iterator<char>(in_src)),
                                  std::istreambuf_iterator<char>());
            const size_t call = src.find(
                "emebalachat::repair_consent::RepairMissingExcludingServedBuiltinModel(");
            TEST_CHECK(call != std::string::npos,
                       "M1R2-08: main.cpp routes the repair set through the filter");
            if (call != std::string::npos) {
                const size_t region_end = src.find("RepairMissingComponents", call);
                const std::string region =
                    region_end == std::string::npos
                        ? src.substr(call)
                        : src.substr(call, region_end - call);
                TEST_CHECK(region.find("bootstrap/019") != std::string::npos,
                           "M1R2-08: the filtered-empty branch logs bootstrap/019 "
                           "and skips the fetch (empty is success-with-log)");
                TEST_CHECK(region.find("RepairMissingComponents") == std::string::npos ||
                               region.find("bootstrap/019") < region.find("if (repair_missing.empty())"),
                           "M1R2-08: the empty branch precedes the repair launch");
            }
        }
    }

    // ---- 6: id-form strings are not model-file leaves ---------------------
    {
        const std::vector<std::string> in{"hy-mt2-1.8b-q8", "hy-mt3-1.8b-q8",
                                          kLegacyFile};
        const std::vector<std::string> want{"hy-mt2-1.8b-q8", "hy-mt3-1.8b-q8"};
        TEST_CHECK(rc::RepairMissingExcludingServedBuiltinModel(in, true) == want,
                   "M1R2-08: registry id strings (not file leaves) survive — the "
                   "filter cannot widen into non-file entries");
    }

    // ---- 7: negative input shapes (261205_0002 R2-05) ----------------------
    // DropBuiltinModelLeaves splits on '/' ONLY. The producer vocabulary
    // (CheckComponents: RootPrefix("engine/") / ("models/") + bare filenames)
    // is forward-slash relative paths, so these pins freeze the boundary
    // itself: out-of-vocabulary shapes are NOT recognized as builtin leaves
    // and survive the filter, while leaf matching still applies to the last
    // forward-slash segment of an absolute path. If a future change teaches
    // the splitter about '\\', these pins must be updated deliberately (the
    // direction F-05 warned about: a native-separator entry no-ops the filter).
    {
        // (a) backslash-separated entry: no '/' anywhere, so the WHOLE entry
        //     is the "leaf" and does not name a builtin file -> kept.
        const std::string bs_entry = "models\\Hy-MT3-1.8B-Q8_0.gguf";
        TEST_CHECK(!rc::IsBuiltinModelLeaf(bs_entry),
                   "M1R2-08 R2-05: a backslash-separated entry is not a builtin "
                   "leaf (the split is on '/' only)");
        const std::vector<std::string> in{bs_entry, kRegistry};
        const std::vector<std::string> want{bs_entry, kRegistry};
        TEST_CHECK(rc::RepairMissingExcludingServedBuiltinModel(in, true) == want,
                   "M1R2-08 R2-05: a backslash-separated entry is kept verbatim "
                   "when a builtin serves — outside the forward-slash vocabulary");
        // (b) absolute native path: same rule (no '/' at all) -> kept. This is
        //     the exact shape that would silently no-op the consent filter if
        //     a producer ever emitted native separators.
        const std::string abs_bs = "C:\\models\\Hy-MT3-1.8B-Q8_0.gguf";
        TEST_CHECK(!rc::IsBuiltinModelLeaf(abs_bs) &&
                       rc::RepairMissingExcludingServedBuiltinModel({abs_bs}, true) ==
                           std::vector<std::string>{abs_bs},
                   "M1R2-08 R2-05: an absolute backslash path is out of "
                   "vocabulary and is kept (drop = leaf-of-last-'/' only)");
        // Absolute forward-slash path: the leaf is still the file name, so the
        // drop applies — absolute-ness is not part of the contract either.
        const std::string abs_fs = "C:/models/Hy-MT3-1.8B-Q8_0.gguf";
        TEST_CHECK(rc::IsBuiltinModelLeaf("Hy-MT3-1.8B-Q8_0.gguf") &&
                       rc::RepairMissingExcludingServedBuiltinModel({abs_fs}, true).empty(),
                   "M1R2-08 R2-05: an absolute forward-slash path drops by leaf "
                   "(the match is on the last segment, not the whole entry)");
        // And the negative sibling survives: an absolute path to a NON-model
        // file is never dropped, so a genuine gap at an absolute path still
        // repairs.
        const std::string abs_other = "C:/engine/Emebala.Engine.exe";
        TEST_CHECK(rc::RepairMissingExcludingServedBuiltinModel({abs_other}, true) ==
                       std::vector<std::string>{abs_other},
                   "M1R2-08 R2-05: an absolute non-model entry is kept — the "
                   "leaf rule cannot swallow binary gaps");
    }

    std::cout << (g_failed_count == failures_before
                      ? "[OK] M1R2-08 consent filter pins passed"
                      : "[FAIL] M1R2-08 consent filter pins FAILED")
              << std::endl;
}

} // namespace m1r2_08_consent_filter_tests
