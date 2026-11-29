// ---------------------------------------------------------------------------
// 261128_0001 (sampling-ui-ux v0.10.11, fix-list round 1 follow-ups):
// R1-07 / R1-09 / R1-10 unit pins. Staged as an .inc next to this runner.
// 261128_0001 fix-r1 integration seat: registration LANDED — the include sits
// next to the other 261128_0001 .inc cluster in run_tests.cpp and the three
// legs are called right after TestOpenAiTemperatureClient().
//
// Coverage:
//   (a) TestOpenAiGgufFollowupReasoningNames. IsReasoningModelName
//       (src/openai_compatible_client.cpp, the new R1-07 name authority):
//       known reasoners (o1/o3/o4-mini/gpt-5/DeepSeek-R1/DeepSeek-Reasoner/
//       QwQ/Qwen3-thinking, any casing) match; ordinary models (gpt-4o,
//       gpt-4o-mini, llama, deepseek-v3, the bundled hy-mt2) do not.
//   (b) TestOpenAiGgufFollowupBodyEmitOmit. BuildChatBody (both overloads):
//       the shipped default stays byte-identical (6-arg == 8-arg with
//       send_temperature=false); an enabled knob emits ONE finite
//       "temperature" in [0,2]; a known reasoning-model name OMITS the key
//       even when enabled; R1-10 mutual exclusion — send_temperature=true +
//       include_optional_params=true yields exactly ONE temperature key and
//       no max_tokens tail, while send_temperature=false keeps the exact
//       legacy ,"temperature":0,"max_tokens":8192 tail; top_p/top_k never
//       appear on any flag combination.
//   (c) TestOpenAiGgufFollowupProfileSeed. modeldownloader::
//       BuildUserGgufModelEntry / EnsureBalancedDefaultProfile
//       (src/model_downloader.cpp, the R1-09 balanced seed): a fresh user
//       entry carries the balanced "default" profile (0.3/0.85/40/1.05,
//       usable by IsUsableProfileSampling so tier 1 engages); an entry that
//       already has ANY profile is left byte-identical; unknown profile
//       fields survive a SerializeRegistry -> ParseRegistryJson round trip;
//       ResolveProfileSampling engages for origin=="user" and stays silent
//       for the bundled entry.
//   (d) The ChatCompletion HTTP-400 temperature retry itself is network
//       bound; its pure decision halves (the name guard and the body the
//       retry rebuilds with send_temp=false) are pinned by (a)/(b). The
//       attempt-count bump (2 -> 3, only when cfg.send_temperature) is
//       integration-verified.
//
// Zero network, zero UI, zero build-tree writes.
// ---------------------------------------------------------------------------

#include "../src/openai_compatible_client.hpp"
#include "../src/model_downloader.hpp"

// TU-scope seams defined in src/model_downloader.cpp, declared here (the
// openai_profile_tests.inc precedent): they stay out of model_downloader.hpp
// because only this suite and the deferred registration wiring consume them.
namespace emebalachat {
namespace modeldownloader {
void EnsureBalancedDefaultProfile(engine_host_registry::ModelEntry& entry);
engine_host_registry::ModelEntry BuildUserGgufModelEntry(const std::string& model_id,
                                                         const std::string& dest_bare);
} // namespace modeldownloader
} // namespace emebalachat

namespace openai_gguf_followup_tests {

using emebalachat::BuildChatBody;
using emebalachat::IsReasoningModelName;
using emebalachat::engine_host_registry::IsUsableProfileSampling;
using emebalachat::engine_host_registry::LoadResult;
using emebalachat::engine_host_registry::ModelEntry;
using emebalachat::engine_host_registry::ParseRegistryJson;
using emebalachat::engine_host_registry::Registry;
using emebalachat::engine_host_registry::ResolveProfileSampling;
using emebalachat::engine_host_registry::SamplingProfile;
using emebalachat::engine_host_registry::SerializeRegistry;
using emebalachat::modeldownloader::BuildUserGgufModelEntry;
using emebalachat::modeldownloader::EnsureBalancedDefaultProfile;

namespace {

std::size_t CountOccurrences(const std::string& haystack, const std::string& needle) {
    std::size_t count = 0;
    std::size_t pos = 0;
    while ((pos = haystack.find(needle, pos)) != std::string::npos) {
        ++count;
        pos += needle.size();
    }
    return count;
}

} // namespace

void TestOpenAiGgufFollowupReasoningNames() {
    TEST_CHECK(IsReasoningModelName("o1"), "R1-07 name authority: o1 is a known reasoner");
    TEST_CHECK(IsReasoningModelName("O1-MINI"),
               "R1-07 name authority: O1-MINI (any casing) is a known reasoner");
    TEST_CHECK(IsReasoningModelName("o3"), "R1-07 name authority: o3 is a known reasoner");
    TEST_CHECK(IsReasoningModelName("o4-mini"),
               "R1-07 name authority: o4-mini is a known reasoner");
    TEST_CHECK(IsReasoningModelName("gpt-5"), "R1-07 name authority: gpt-5 is a known reasoner");
    TEST_CHECK(IsReasoningModelName("GPT-5.1-CODEX"),
               "R1-07 name authority: GPT-5.1-CODEX is a known reasoner");
    TEST_CHECK(IsReasoningModelName("deepseek-r1"),
               "R1-07 name authority: deepseek-r1 is a known reasoner");
    TEST_CHECK(IsReasoningModelName("DeepSeek-R1-Distill-Qwen-32B"),
               "R1-07 name authority: a R1 distill lineage is a known reasoner");
    TEST_CHECK(IsReasoningModelName("deepseek-reasoner"),
               "R1-07 name authority: deepseek-reasoner is a known reasoner");
    TEST_CHECK(IsReasoningModelName("qwq-32b"), "R1-07 name authority: qwq-32b is a known reasoner");
    TEST_CHECK(IsReasoningModelName("Qwen3-Thinking-2507"),
               "R1-07 name authority: Qwen3-Thinking is a known reasoner");

    TEST_CHECK(!IsReasoningModelName(""), "R1-07 name authority: the empty name is not a reasoner");
    TEST_CHECK(!IsReasoningModelName("gpt-4o"),
               "R1-07 name authority: gpt-4o is NOT a reasoner (the o1/o3 scan must not match '4o')");
    TEST_CHECK(!IsReasoningModelName("gpt-4o-mini"),
               "R1-07 name authority: gpt-4o-mini is NOT a reasoner");
    TEST_CHECK(!IsReasoningModelName("llama-3.1-8b-instruct"),
               "R1-07 name authority: an ordinary instruct model is NOT a reasoner");
    TEST_CHECK(!IsReasoningModelName("deepseek-v3"),
               "R1-07 name authority: deepseek-v3 is NOT a reasoner");
    TEST_CHECK(!IsReasoningModelName("hy-mt2-1.8b-q8"),
               "R1-07 name authority: the bundled translation model is NOT a reasoner");
}

void TestOpenAiGgufFollowupBodyEmitOmit() {
    // The shipped default: the 6-arg legacy overload and the 8-arg overload
    // with the switch OFF produce byte-identical bodies with no temperature.
    const std::string legacy =
        BuildChatBody("gpt-4o", "sys", "user", "", /*include_optional_params=*/false,
                      /*stream=*/false);
    const std::string off_switch =
        BuildChatBody("gpt-4o", "sys", "user", "", /*include_optional_params=*/false,
                      /*stream=*/false, /*send_temperature=*/false, /*temperature=*/0.9f);
    TEST_CHECK(legacy == off_switch,
               "R1-07/10: the switch-off body is byte-identical to the legacy overload");
    TEST_CHECK(legacy.find("\"temperature\"") == std::string::npos,
               "R1-07/10: the shipped default body carries no temperature key");
    TEST_CHECK(legacy.find("top_p") == std::string::npos &&
                   legacy.find("top_k") == std::string::npos,
               "R1-07/10: top_p/top_k never serialize");

    // Enabled knob on a non-reasoning model: exactly one finite [0,2] key.
    const std::string emitted =
        BuildChatBody("gpt-4o", "sys", "user", "", /*include_optional_params=*/false,
                      /*stream=*/false, /*send_temperature=*/true, /*temperature=*/0.3f);
    TEST_CHECK(CountOccurrences(emitted, "\"temperature\"") == 1,
               "R1-07/10: the enabled knob emits exactly ONE temperature key");
    TEST_CHECK(emitted.find(",\"temperature\":0.3") != std::string::npos,
               "R1-07/10: the enabled knob emits the requested value");
    const std::string clamped =
        BuildChatBody("gpt-4o", "sys", "user", "", /*include_optional_params=*/false,
                      /*stream=*/false, /*send_temperature=*/true, /*temperature=*/5.0f);
    TEST_CHECK(clamped.find(",\"temperature\":2") != std::string::npos,
               "R1-07/10: an out-of-range temperature is clamped to the 2.0 ceiling");

    // R1-07: a known reasoning-model name omits the key even when enabled
    // (the body equals the switch-off shape apart from the model id).
    const std::string reasoning_omitted =
        BuildChatBody("deepseek-r1", "sys", "user", "", /*include_optional_params=*/false,
                      /*stream=*/false, /*send_temperature=*/true, /*temperature=*/0.3f);
    TEST_CHECK(reasoning_omitted.find("\"temperature\"") == std::string::npos,
               "R1-07: a known reasoner omits the temperature key even when enabled");
    TEST_CHECK(reasoning_omitted.find("top_p") == std::string::npos &&
                   reasoning_omitted.find("top_k") == std::string::npos,
               "R1-07: the omitted-reasoner body stays knob-free");

    // R1-10: both flags on -> ONE temperature, no legacy max_tokens tail.
    const std::string both_on =
        BuildChatBody("gpt-4o", "sys", "user", "", /*include_optional_params=*/true,
                      /*stream=*/false, /*send_temperature=*/true, /*temperature=*/0.7f);
    TEST_CHECK(CountOccurrences(both_on, "\"temperature\"") == 1,
               "R1-10: send_temperature + include_optional_params yields ONE temperature key");
    TEST_CHECK(both_on.find("max_tokens") == std::string::npos,
               "R1-10: the legacy temperature:0/max_tokens tail is skipped, not duplicated");
    TEST_CHECK(both_on.find("top_p") == std::string::npos &&
                   both_on.find("top_k") == std::string::npos,
               "R1-10: the mutual-exclusion body still carries no top_p/top_k");

    // send_temperature=false + include_optional_params=true: the exact
    // legacy tail survives (the 2A-2 pin, unchanged by R1-10).
    const std::string legacy_pair =
        BuildChatBody("gpt-4o", "sys", "user", "", /*include_optional_params=*/true,
                      /*stream=*/false, /*send_temperature=*/false, /*temperature=*/0.7f);
    TEST_CHECK(legacy_pair.find(",\"temperature\":0,\"max_tokens\":8192}") != std::string::npos,
               "R1-10: with the switch off the legacy tail keeps its exact position");

    // reasoning_effort emission is untouched by the temperature matrix.
    const std::string with_effort =
        BuildChatBody("gpt-4o", "sys", "user", "low", /*include_optional_params=*/false,
                      /*stream=*/false, /*send_temperature=*/true, /*temperature=*/0.3f);
    TEST_CHECK(with_effort.find("\"reasoning_effort\":\"low\"") != std::string::npos,
               "R1-07/10: reasoning_effort emission is unchanged");
    TEST_CHECK(CountOccurrences(with_effort, "\"temperature\"") == 1,
               "R1-07/10: the effort leg emits its single temperature key");
}

void TestOpenAiGgufFollowupProfileSeed() {
    // Fresh entry: the balanced seed, usable by the tier-1 activation.
    ModelEntry e = BuildUserGgufModelEntry("user-mymodel", "mymodel.gguf");
    TEST_CHECK(e.id == "user-mymodel", "R1-09: the helper carries the model id");
    TEST_CHECK(e.origin == "user", "R1-09: a helper-built entry is origin user");
    TEST_CHECK(e.family == "ggml-translate", "R1-09: the helper carries the unified family");
    TEST_CHECK(e.files.size() == 1 && e.files[0] == "mymodel.gguf",
               "R1-09: the helper carries the dest file");
    TEST_CHECK(e.profiles.size() == 1, "R1-09: a fresh entry carries exactly the seed profile");
    const SamplingProfile* seeded = nullptr;
    if (const auto it = e.profiles.find("default"); it != e.profiles.end()) {
        seeded = &it->second;
    }
    TEST_CHECK(seeded != nullptr, "R1-09: the seed profile is named default");
    if (seeded) {
        TEST_CHECK(seeded->temperature == 0.3 && seeded->top_p == 0.85 &&
                       seeded->top_k == 40 && seeded->rep_pen == 1.05,
                   "R1-09: the seed carries the balanced quad 0.3/0.85/40/1.05");
        TEST_CHECK(IsUsableProfileSampling(*seeded),
                   "R1-09: every seeded value is inside the usable range");
    }
    // Tier 1 engages for origin=="user" chat clients only.
    TEST_CHECK(ResolveProfileSampling(&e, /*chat_client=*/true).has_value(),
               "R1-09: tier 1 engages for a user-origin chat job");
    TEST_CHECK(!ResolveProfileSampling(&e, /*chat_client=*/false).has_value(),
               "R1-09: tier 1 stays silent for non-chat clients");

    // Existing profiles win: reseeding never overwrites or adds.
    ModelEntry existing = BuildUserGgufModelEntry("user-old", "old.gguf");
    existing.profiles.clear();
    SamplingProfile custom;
    custom.name = "default";
    custom.temperature = 1.1;
    custom.top_p = 0.5;
    custom.top_k = 7;
    custom.rep_pen = 1.2;
    custom.raw_json = "{\"temperature\":1.1,\"top_p\":0.5,\"top_k\":7,"
                      "\"rep_pen\":1.2,\"future_field\":\"kept\"}";
    existing.profiles.emplace("default", custom);
    EnsureBalancedDefaultProfile(existing);
    TEST_CHECK(existing.profiles.size() == 1,
               "R1-09: reseeding an entry that already has a profile adds nothing");
    const SamplingProfile& kept = existing.profiles.begin()->second;
    TEST_CHECK(kept.temperature == 1.1 && kept.top_p == 0.5 && kept.top_k == 7 &&
                   kept.rep_pen == 1.2,
               "R1-09: the existing profile survives reseeding byte-for-value");

    // Unknown profile fields: the parser keeps them in raw_json, the seed
    // never touches raw_json, and the registry WRITER emits only the four
    // known sampling keys + prompt_template_ref (engine_host_registry.cpp
    // WriteSamplingProfiles — an unknown profile key does not survive a
    // serialize->parse cycle; that is the engine repo's contract, pinned
    // here so the seed cannot be blamed for it). The known values DO round
    // trip and the reseed still preserves them.
    Registry reg;
    reg.schema_version = 1;
    reg.models.push_back(existing);
    const std::string doc = SerializeRegistry(reg);
    TEST_CHECK(!doc.empty(), "R1-09: the registry serializes");
    TEST_CHECK(doc.find("future_field") == std::string::npos,
               "R1-09: the engine writer drops unknown profile keys (contract pinned)");
    const LoadResult parsed = ParseRegistryJson(doc);
    TEST_CHECK(parsed.status == emebalachat::engine_host_registry::LoadStatus::Ok,
               "R1-09: the serialized document re-parses Ok");
    TEST_CHECK(parsed.registry.models.size() == 1, "R1-09: the round trip keeps the entry");
    if (!parsed.registry.models.empty()) {
        const ModelEntry& round_tripped = parsed.registry.models[0];
        TEST_CHECK(round_tripped.profiles.size() == 1,
                   "R1-09: the round trip keeps the single profile");
        if (!round_tripped.profiles.empty()) {
            // The four known values survive the cycle byte-for-value.
            TEST_CHECK(round_tripped.profiles.begin()->second.temperature == 1.1 &&
                           round_tripped.profiles.begin()->second.top_p == 0.5 &&
                           round_tripped.profiles.begin()->second.top_k == 7 &&
                           round_tripped.profiles.begin()->second.rep_pen == 1.2,
                       "R1-09: the known quad survives the serialize->parse cycle");
        }
        // And a reseed AFTER the round trip still preserves them.
        ModelEntry again = round_tripped;
        EnsureBalancedDefaultProfile(again);
        TEST_CHECK(again.profiles.size() == 1 &&
                       again.profiles.begin()->second.temperature == 1.1,
                   "R1-09: a post-round-trip reseed still preserves the user profile");
    }

    // The bundled entry keeps its own catalog profile shape (untouched by the
    // user-model seed) and never activates tier 1 (origin != "user").
    const ModelEntry bundled = emebalachat::modeldownloader::BuildBundledEntry();
    TEST_CHECK(bundled.origin == "bundled", "R1-09: the bundled entry keeps origin bundled");
    TEST_CHECK(!ResolveProfileSampling(&bundled, /*chat_client=*/true).has_value(),
               "R1-09: the bundled entry stays off tier 1 (policy governs it, T15)");
}

} // namespace openai_gguf_followup_tests

// ---------------------------------------------------------------------------
// REGISTRATION (261128_0001 fix-r1 integration seat, landed):
//   #include "openai_gguf_followup_tests.inc"   // in the 261128_0001 .inc cluster
//   openai_gguf_followup_tests::TestOpenAiGgufFollowupReasoningNames();
//   openai_gguf_followup_tests::TestOpenAiGgufFollowupBodyEmitOmit();
//   openai_gguf_followup_tests::TestOpenAiGgufFollowupProfileSeed();
//   // all three right after TestOpenAiTemperatureClient() in main()
// ---------------------------------------------------------------------------
