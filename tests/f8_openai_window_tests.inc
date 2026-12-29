// ===========================================================================
// 261226_0001 F8 (v0.10.14 fix unit): the unified OpenAI settings window.
//
// Headless coverage for the four contracts the window and the Explain wire
// carry:
//   (1) the Explain model resolution — override wins, "" follows translate;
//   (2) the model-history normalization — cap / trim / dedupe;
//   (3) the round trip of the two additive config keys;
//   (4) the combo item source — the history+fetched union.
//
// Nothing here touches the network, the dialog template or the config file
// path: every check is a pure value comparison over the production helpers.
// ===========================================================================

namespace emebalachat {
// Namespace-scope helpers defined in the two TUs (the suite forward-declares
// TU-scope symbols it drives, the openai_settings_window.hpp precedent).
std::vector<std::string> BuildOpenAiModelComboItems(
    const std::vector<std::string>& history, const std::vector<std::string>& fetched);
} // namespace emebalachat

void TestF8OpenAiUnifiedWindow() {
    std::cout << "[RUN] Testing 261226_0001 F8 unified OpenAI window contracts..."
              << std::endl;
    const int failures_before = g_failed_count;

    // ---- (1) Explain model: override wins, "" follows the translate model ----
    {
        emebalachat::OpenAiConfig follow;
        follow.model = "gpt-4o-mini";
        TEST_CHECK(emebalachat::ResolveExplainModel(follow) == "gpt-4o-mini",
                   "F8: an empty explain model follows the translate model");

        emebalachat::OpenAiConfig override_cfg;
        override_cfg.model = "gpt-4o-mini";
        override_cfg.explain_openai_model = "gpt-4o";
        TEST_CHECK(emebalachat::ResolveExplainModel(override_cfg) == "gpt-4o",
                   "F8: a non-empty explain model overrides the translate model");

        emebalachat::OpenAiConfig override_only;
        override_only.explain_openai_model = "deployment-explain";
        TEST_CHECK(emebalachat::ResolveExplainModel(override_only) == "deployment-explain",
                   "F8: an override alone still names a sendable model");

        emebalachat::OpenAiConfig empty;
        TEST_CHECK(emebalachat::ResolveExplainModel(empty).empty(),
                   "F8: neither model configured resolves to empty (the refusal arm)");
    }

    // ---- (2) History normalization: cap / trim / dedupe ----------------------
    {
        const auto trimmed = emebalachat::NormalizeOpenAiModelHistory(
            {"  gpt-4o  ", "", "   ", "gpt-4o", "gpt-4o-mini", "\tgpt-4o-mini\t"});
        TEST_CHECK(trimmed.size() == 2 && trimmed[0] == "gpt-4o" &&
                       trimmed[1] == "gpt-4o-mini",
                   "F8: the history trims, drops empties and dedupes exactly");

        std::vector<std::string> many;
        for (int i = 0; i < 40; ++i) {
            many.push_back("model-" + std::to_string(i));
        }
        const auto capped = emebalachat::NormalizeOpenAiModelHistory(many);
        TEST_CHECK(capped.size() == emebalachat::kOpenAiModelHistoryCap,
                   "F8: the history caps at kOpenAiModelHistoryCap");
        TEST_CHECK(!capped.empty() && capped.front() == "model-0",
                   "F8: the cap keeps the first occurrences (history order)");

        // Model ids are case-sensitive: the dedupe must not fold case.
        const auto cased =
            emebalachat::NormalizeOpenAiModelHistory({"Model-A", "model-a"});
        TEST_CHECK(cased.size() == 2,
                   "F8: the history dedupe is case-sensitive (ids are too)");
    }

    // ---- (3) Round trip of the two additive keys ----------------------------
    {
        emebalachat::AppConfig cfg;
        cfg.SetExplainOpenAiModel("gpt-4o");
        cfg.SetOpenAiModelHistory({"  qwen3 ", "gpt-4o", "qwen3"});
        TEST_CHECK(cfg.GetExplainOpenAiModel() == "gpt-4o",
                   "F8: the locked verb writes the explain model");
        TEST_CHECK(cfg.GetSnapshot().explain_openai_model == "gpt-4o",
                   "F8: the explain model reaches the Snapshot the worker reads");
        TEST_CHECK(cfg.openai_model_history.size() == 2,
                   "F8: the history verb normalizes before storing");

        const std::string json = cfg.ToJsonString();
        TEST_CHECK(json.find("\"explain_openai_model\": \"gpt-4o\"") != std::string::npos,
                   "F8: the explain model is always serialized");
        TEST_CHECK(json.find("\"openai_model_history\": [\"qwen3\", \"gpt-4o\"]") !=
                       std::string::npos,
                   "F8: the history is serialized as the normalized array");

        emebalachat::AppConfig loaded;
        TEST_CHECK(loaded.FromJsonString(json), "F8: the serialized config parses");
        TEST_CHECK(loaded.explain_openai_model == "gpt-4o",
                   "F8: the explain model survives the round trip");
        TEST_CHECK(loaded.openai_model_history.size() == 2 &&
                       loaded.openai_model_history[0] == "qwen3" &&
                       loaded.openai_model_history[1] == "gpt-4o",
                   "F8: the history survives the round trip unchanged");
    }

    // An absent pair keeps the defaults (every pre-F8 config.json).
    {
        emebalachat::AppConfig fresh;
        TEST_CHECK(fresh.FromJsonString("{ \"engine_type\": \"openai\" }"),
                   "F8: a pre-F8 config parses");
        TEST_CHECK(fresh.explain_openai_model.empty() &&
                       fresh.openai_model_history.empty(),
                   "F8: the absent keys read as follow-translate + empty history");
    }

    // ---- (4) Combo item source: the history + fetched union -----------------
    {
        const auto items = emebalachat::BuildOpenAiModelComboItems(
            {" saved-a ", "saved-b"}, {"saved-b", "server-c", "", "server-d"});
        TEST_CHECK(items.size() == 4 && items[0] == "saved-a" && items[1] == "saved-b" &&
                       items[2] == "server-c" && items[3] == "server-d",
                   "F8: the combo lists history first, then the server list, deduped");
        TEST_CHECK(emebalachat::BuildOpenAiModelComboItems({}, {}).empty(),
                   "F8: no history and no fetch leaves the combo source empty");
    }

    // ---- (5) Cache identity + provenance chip follow the RESOLVED model -----
    // 261226_0001 3-seat remediation (seat B P2): run.engine_id feeds
    // ExplainCacheKey::model and show.engine_label feeds the popover chip, so
    // BOTH must come from ResolveExplainModel (override wins, "" follows the
    // translate model) or an override change would keep serving the previous
    // answer and the chip would name a model that never generated it.
    {
        emebalachat::OpenAiConfig base;
        base.model = "gpt-4o-mini";
        base.explain_openai_model = "gpt-4o";

        emebalachat::ExplainRun before;
        before.request.text = L"same selection";
        before.engine_id = std::string(emebalachat::ResolveExplainModel(base));

        emebalachat::OpenAiConfig changed = base;
        changed.explain_openai_model = "gpt-4o-mini";
        emebalachat::ExplainRun after = before;
        after.engine_id = std::string(emebalachat::ResolveExplainModel(changed));

        TEST_CHECK(before.engine_id == "gpt-4o" && after.engine_id == "gpt-4o-mini",
                   "F8: the resolved explain model is the override, then the new override");
        TEST_CHECK(!(emebalachat::ExplainCoordinator::MakeKey(before) ==
                      emebalachat::ExplainCoordinator::MakeKey(after)),
                   "F8: an explain-model override change misses the explain cache");

        emebalachat::ExplainCache cache;
        cache.Store(emebalachat::ExplainCoordinator::MakeKey(before), L"cached answer");
        std::wstring hit;
        TEST_CHECK(cache.Lookup(emebalachat::ExplainCoordinator::MakeKey(before), hit) &&
                       hit == L"cached answer",
                   "F8: the unchanged override still hits the cached answer");
        TEST_CHECK(!cache.Lookup(emebalachat::ExplainCoordinator::MakeKey(after), hit),
                   "F8: the changed override never reuses the other model's answer");

        // The two UI sites in main.cpp must read the resolved model, not
        // openai.model (a source pin: the window itself is Win32-only).
        std::string main_src;
        TEST_CHECK(ReadRepoSrc(L"src\\main.cpp", main_src),
                   "F8: src\\main.cpp is readable for the explain identity pin");
        TEST_CHECK(main_src.find("const std::string explain_model(emebalachat::ResolveExplainModel(openai));") !=
                       std::string::npos &&
                       main_src.find("run.engine_id = explain_model;") != std::string::npos &&
                       main_src.find("show.engine_label = emebalachat::ToUtf16(explain_model);") !=
                           std::string::npos,
                   "F8: main.cpp derives the cache identity and the chip from the resolved model");
        TEST_CHECK(main_src.find("run.engine_id = openai.model;") == std::string::npos &&
                       main_src.find("show.engine_label = emebalachat::ToUtf16(openai.model);") ==
                           std::string::npos,
                   "F8: main.cpp never keys the explain cache or the chip on the translate model");
    }

    std::cout << "[DONE] F8 unified OpenAI window checks: "
              << (g_test_count - failures_before)
              << ", failures: " << (g_failed_count - failures_before) << std::endl;
}
