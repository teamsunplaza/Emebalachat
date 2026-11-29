// ---------------------------------------------------------------------------
// 261128_0001 (v0.10.11) — policy-sync writer suite (src/engine_client_policy_sync.*).
// Staged as an .inc next to this runner; defines TestPolicySyncWriter,
// registered in main() after the installer-cluster suites. The suite stages
// every fixture in a unique temp dir (never the real %LOCALAPPDATA% store) and
// cross-checks merged documents THROUGH THE ENGINE RESOLVER
// (engine_host_client_policy::ResolvePolicy) — the exact reader the engine
// host uses — so "applied" here means "the engine would serve these values".
// ---------------------------------------------------------------------------

#include <limits>

#include "engine_client_policy_sync.hpp"
#include "engine_host_client_policy.hpp"

namespace policysync_tests {

inline std::string ReadBytes(const std::filesystem::path& p) {
    std::ifstream f(p, std::ios::binary);
    return std::string((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
}

inline std::filesystem::path FreshStageDir(const wchar_t* tag) {
    auto dir = std::filesystem::temp_directory_path() /
               (L"emebala_policy_sync_tests_" + std::to_wstring(::GetCurrentProcessId()) +
                L"_" + tag);
    std::filesystem::remove_all(dir);
    std::filesystem::create_directories(dir);
    return dir;
}

// Resolve the chat section through the engine's own resolver.
inline emebalachat::enginehost::clientpolicy::ResolveResult ResolveAt(
    const std::filesystem::path& p, std::string_view id) {
    std::string text;
    emebalachat::engine_host_json::ReadTextFileUtf8(p, text);
    return emebalachat::enginehost::clientpolicy::ResolvePolicy(id, text);
}

} // namespace policysync_tests

void TestPolicySyncWriter() {
    using namespace emebalachat::engine_client_policy_sync;
    using namespace policysync_tests;
    using emebalachat::enginehost::clientpolicy::ResolveStatus;

    std::cout << "  - Policy sync writer (engine_client_policy.json merge-only authority)..."
              << std::endl;

    const SamplingSyncInput kVals{0.3f, 0.9f, 40, 1.15f};
    const SamplingSyncInput kDefault{0.0f, 0.6f, 20, 1.0f};

    // ---- 1. absent path/file: created with a valid v1 chat section --------
    {
        const auto dir = FreshStageDir(L"create");
        const auto path = dir / L"nested" / L"engine_client_policy.json";
        const SyncResult r = SyncChatSampling(path, kVals);
        TEST_CHECK(r.status == SyncStatus::Created, "absent file -> Created");
        TEST_CHECK(std::filesystem::exists(path), "created file exists");
        const auto resolved = ResolveAt(path, "emebala-chat");
        TEST_CHECK(resolved.status == ResolveStatus::Ok, "engine resolver accepts created doc");
        TEST_CHECK(resolved.policy.sampling_present, "sampling section present");
        TEST_CHECK(resolved.policy.sampling.temperature == 0.3f, "created temperature");
        TEST_CHECK(resolved.policy.sampling.top_p == 0.9f, "created top_p");
        TEST_CHECK(resolved.policy.sampling.top_k == 40, "created top_k");
        TEST_CHECK(resolved.policy.sampling.rep_pen == 1.15f, "created rep_pen");
        // Only the chat section exists: sibling-free create.
        const std::string text = ReadBytes(path);
        TEST_CHECK(text.find("emebala-listner") == std::string::npos, "create: no listener section");
        TEST_CHECK(text.find("emebala-reader") == std::string::npos, "create: no reader section");
        std::filesystem::remove_all(dir);
    }

    // ---- 2. sibling preservation + unknown fields (Listener/Reader intact) --
    {
        const auto dir = FreshStageDir(L"merge");
        const auto path = dir / L"engine_client_policy.json";
        const std::string seed =
            "{\n"
            "  \"schema_version\": 1,\n"
            "  \"meta\": {\"seeded_by\": \"installer\", \"note\": \"keep me\"},\n"
            "  \"clients\": {\n"
            "    \"emebala-listner\": {\n"
            "      \"model_id\": \"listener-model\",\n"
            "      \"sampling\": {\"temperature\": 0.7, \"top_p\": 0.8, \"top_k\": 50, "
            "\"rep_pen\": 1.05},\n"
            "      \"custom_listener_field\": {\"nested\": [1, 2, 3]}\n"
            "    },\n"
            "    \"emebala-reader\": {\n"
            "      \"profile_name\": \"reader-profile\"\n"
            "    },\n"
            "    \"emebala-chat\": {\n"
            "      \"model_id\": \"user-gguf-x\",\n"
            "      \"profile_name\": \"chat-profile\",\n"
            "      \"prompt_template_ref\": \"custom-tpl\",\n"
            "      \"custom_scalar\": 42,\n"
            "      \"custom_obj\": {\"a\": [true, null]},\n"
            "      \"sampling\": {\"temperature\": 1.4, \"min_p\": 0.05, \"top_k\": 999}\n"
            "    }\n"
            "  }\n"
            "}\n";
        TEST_CHECK(emebalachat::engine_client_policy_sync::WriteFileAtomic(path, seed),
                   "seed write");

        // Capture the raw sibling sections BEFORE the merge.
        const std::string before = ReadBytes(path);
        enginehost::JsonPairs root_before;
        TEST_CHECK(enginehost::JsonParseObject(
                       emebalachat::engine_host_json::SkipUtf8Bom(before), root_before),
                   "seed doc parses");
        std::string clients_raw_before;
        TEST_CHECK(emebalachat::engine_host_json::GetRawObject(root_before, "clients",
                                                               clients_raw_before),
                   "seed clients object");
        enginehost::JsonPairs clients_before;
        TEST_CHECK(enginehost::JsonParseObject(clients_raw_before, clients_before),
                   "seed clients parse");
        std::string listener_before, reader_before;
        for (const auto& [k, v] : clients_before) {
            if (k == "emebala-listner") listener_before = v.text;
            if (k == "emebala-reader") reader_before = v.text;
        }
        TEST_CHECK(!listener_before.empty() && !reader_before.empty(), "sibling sections found");

        const SyncResult r = SyncChatSampling(path, kVals);
        TEST_CHECK(r.status == SyncStatus::Ok, "merge status Ok");

        const std::string after = ReadBytes(path);
        enginehost::JsonPairs root_after;
        TEST_CHECK(enginehost::JsonParseObject(
                       emebalachat::engine_host_json::SkipUtf8Bom(after), root_after),
                   "merged doc parses");
        std::string clients_raw_after;
        TEST_CHECK(emebalachat::engine_host_json::GetRawObject(root_after, "clients",
                                                               clients_raw_after),
                   "merged clients object");
        enginehost::JsonPairs clients_after;
        TEST_CHECK(enginehost::JsonParseObject(clients_raw_after, clients_after),
                   "merged clients parse");
        bool saw_listener = false, saw_reader = false;
        for (const auto& [k, v] : clients_after) {
            if (k == "emebala-listner") {
                saw_listener = true;
                TEST_CHECK(v.text == listener_before, "listener section byte-identical");
            }
            if (k == "emebala-reader") {
                saw_reader = true;
                TEST_CHECK(v.text == reader_before, "reader section byte-identical");
            }
        }
        TEST_CHECK(saw_listener && saw_reader, "sibling sections still present");

        // Unknown root/chat/sampling fields survive.
        TEST_CHECK(after.find("seeded_by") != std::string::npos, "unknown root key kept");
        TEST_CHECK(after.find("custom_listener_field") != std::string::npos,
                   "listener unknown field kept");
        TEST_CHECK(after.find("user-gguf-x") != std::string::npos, "chat model_id kept");
        TEST_CHECK(after.find("chat-profile") != std::string::npos, "chat profile_name kept");
        TEST_CHECK(after.find("custom-tpl") != std::string::npos, "chat template ref kept");
        TEST_CHECK(after.find("custom_scalar") != std::string::npos, "chat custom scalar kept");
        TEST_CHECK(after.find("min_p") != std::string::npos, "unknown sampling key kept");
        const auto chat = ResolveAt(path, "emebala-chat");
        TEST_CHECK(chat.status == ResolveStatus::Ok, "chat section resolves");
        TEST_CHECK(chat.policy.model_id == "user-gguf-x", "chat model_id via resolver");
        TEST_CHECK(chat.policy.profile_name == "chat-profile", "chat profile via resolver");
        TEST_CHECK(chat.policy.prompt_template_ref == "custom-tpl", "chat template via resolver");
        TEST_CHECK(chat.policy.sampling.temperature == 0.3f, "merged temperature");
        TEST_CHECK(chat.policy.sampling.top_p == 0.9f, "merged top_p");
        TEST_CHECK(chat.policy.sampling.top_k == 40, "merged top_k");
        TEST_CHECK(chat.policy.sampling.rep_pen == 1.15f, "merged rep_pen");

        // The Listener's own policy must be served UNCHANGED (shared-policy
        // safety: this writer touches the chat section only).
        const auto listener = ResolveAt(path, "emebala-listner");
        TEST_CHECK(listener.status == ResolveStatus::Ok, "listener still resolves");
        TEST_CHECK(listener.policy.sampling_present, "listener sampling untouched");
        TEST_CHECK(listener.policy.sampling.temperature == 0.7f, "listener temperature intact");
        TEST_CHECK(listener.policy.sampling.top_k == 50, "listener top_k intact");
        TEST_CHECK(listener.policy.model_id == "listener-model", "listener model_id intact");
        const auto reader = ResolveAt(path, "emebala-reader");
        TEST_CHECK(reader.status == ResolveStatus::Ok, "reader still resolves");
        TEST_CHECK(reader.policy.profile_name == "reader-profile", "reader profile intact");
        std::filesystem::remove_all(dir);
    }

    // ---- 3. chat section ABSENT from a healthy doc: added, others intact ----
    {
        const auto dir = FreshStageDir(L"addsection");
        const auto path = dir / L"engine_client_policy.json";
        const std::string seed =
            "{\"schema_version\": 1, \"clients\": {\"emebala-listner\": {\"model_id\": "
            "\"m\"}}}";
        TEST_CHECK(emebalachat::engine_client_policy_sync::WriteFileAtomic(path, seed),
                   "seed write (no chat section)");
        const SyncResult r = SyncChatSampling(path, kVals);
        TEST_CHECK(r.status == SyncStatus::Ok, "additive merge Ok");
        const auto listener = ResolveAt(path, "emebala-listner");
        TEST_CHECK(listener.status == ResolveStatus::Ok, "listener resolves after add");
        TEST_CHECK(listener.policy.model_id == "m", "listener value intact after add");
        const auto chat = ResolveAt(path, "emebala-chat");
        TEST_CHECK(chat.status == ResolveStatus::Ok, "chat section added");
        TEST_CHECK(chat.policy.sampling.top_k == 40, "added sampling value");
        std::filesystem::remove_all(dir);
    }

    // ---- 4. malformed documents fail closed, user bytes untouched ----------
    {
        const auto dir = FreshStageDir(L"malformed");
        // (a) pure garbage
        const auto p1 = dir / L"garbage.json";
        const std::string garbage = "{\"schema_version\": 1, \"clients\": {broken";
        TEST_CHECK(emebalachat::engine_client_policy_sync::WriteFileAtomic(p1, garbage),
                   "garbage seed write");
        TEST_CHECK(SyncChatSampling(p1, kVals).status == SyncStatus::MalformedDocument,
                   "garbage doc fail-closed");
        TEST_CHECK(ReadBytes(p1) == garbage, "garbage bytes untouched");
        // (b) wrong schema_version
        const auto p2 = dir / L"schema2.json";
        const std::string v2 = "{\"schema_version\": 2, \"clients\": {}}";
        TEST_CHECK(emebalachat::engine_client_policy_sync::WriteFileAtomic(p2, v2),
                   "v2 seed write");
        TEST_CHECK(SyncChatSampling(p2, kVals).status == SyncStatus::MalformedDocument,
                   "schema_version 2 fail-closed");
        TEST_CHECK(ReadBytes(p2) == v2, "v2 bytes untouched");
        // (c) clients present but not an object
        const auto p3 = dir / L"clients_scalar.json";
        const std::string cs = "{\"schema_version\": 1, \"clients\": \"nope\"}";
        TEST_CHECK(emebalachat::engine_client_policy_sync::WriteFileAtomic(p3, cs),
                   "scalar clients seed write");
        TEST_CHECK(SyncChatSampling(p3, kVals).status == SyncStatus::MalformedDocument,
                   "scalar clients fail-closed");
        TEST_CHECK(ReadBytes(p3) == cs, "scalar clients bytes untouched");
        std::filesystem::remove_all(dir);
    }

    // ---- 5. structurally broken chat section / sampling: fail closed --------
    {
        const auto dir = FreshStageDir(L"badsection");
        const auto p1 = dir / L"sec_scalar.json";
        const std::string s1 =
            "{\"schema_version\": 1, \"clients\": {\"emebala-chat\": 5}}";
        TEST_CHECK(emebalachat::engine_client_policy_sync::WriteFileAtomic(p1, s1),
                   "scalar section seed write");
        TEST_CHECK(SyncChatSampling(p1, kVals).status == SyncStatus::MalformedSection,
                   "scalar chat section fail-closed");
        TEST_CHECK(ReadBytes(p1) == s1, "scalar section bytes untouched");
        const auto p2 = dir / L"sampling_scalar.json";
        const std::string s2 =
            "{\"schema_version\": 1, \"clients\": {\"emebala-chat\": {\"sampling\": "
            "\"x\"}}}";
        TEST_CHECK(emebalachat::engine_client_policy_sync::WriteFileAtomic(p2, s2),
                   "scalar sampling seed write");
        TEST_CHECK(SyncChatSampling(p2, kVals).status == SyncStatus::MalformedSection,
                   "scalar sampling fail-closed");
        TEST_CHECK(ReadBytes(p2) == s2, "scalar sampling bytes untouched");
        std::filesystem::remove_all(dir);
    }

    // ---- 6. roundtrip: re-sync overwrites only the four managed keys --------
    {
        const auto dir = FreshStageDir(L"roundtrip");
        const auto path = dir / L"engine_client_policy.json";
        TEST_CHECK(SyncChatSampling(path, kVals).status == SyncStatus::Created,
                   "roundtrip create");
        TEST_CHECK(SyncChatSampling(path, kDefault).status == SyncStatus::Ok,
                   "roundtrip overwrite");
        const auto chat = ResolveAt(path, "emebala-chat");
        TEST_CHECK(chat.policy.sampling.temperature == 0.0f, "roundtrip temperature");
        TEST_CHECK(chat.policy.sampling.top_p == 0.6f, "roundtrip top_p");
        TEST_CHECK(chat.policy.sampling.top_k == 20, "roundtrip top_k");
        TEST_CHECK(chat.policy.sampling.rep_pen == 1.0f, "roundtrip rep_pen");
        std::filesystem::remove_all(dir);
    }

    // ---- 7. validation mirrors SetSamplingParams; invalid never writes ------
    {
        const auto dir = FreshStageDir(L"validate");
        const auto path = dir / L"engine_client_policy.json";
        TEST_CHECK(SyncChatSampling(path, kVals).status == SyncStatus::Created,
                   "validate fixture create");
        const std::string good = ReadBytes(path);
        const SamplingSyncInput bad_cases[] = {
            {std::numeric_limits<float>::quiet_NaN(), 0.6f, 20, 1.0f}, // NaN temperature
            {2.5f, 0.6f, 20, 1.0f},                                    // temp > 2
            {-0.1f, 0.6f, 20, 1.0f},                                   // temp < 0
            {0.3f, 0.0f, 20, 1.0f},                                    // top_p == 0
            {0.3f, 1.5f, 20, 1.0f},                                    // top_p > 1
            {0.3f, 0.6f, -1, 1.0f},                                    // top_k < 0
            {0.3f, 0.6f, 1001, 1.0f},                                  // top_k > 1000
            {0.3f, 0.6f, 20, 0.5f},                                    // rep_pen < 1
            {0.3f, 0.6f, 20, 2.5f},                                    // rep_pen > 2
            {std::numeric_limits<float>::infinity(), 0.6f, 20, 1.0f},  // inf temperature
        };
        for (std::size_t i = 0; i < sizeof(bad_cases) / sizeof(bad_cases[0]); ++i) {
            TEST_CHECK(SyncChatSampling(path, bad_cases[i]).status == SyncStatus::InvalidInput,
                       "invalid input rejected");
            TEST_CHECK(ReadBytes(path) == good, "invalid input left file untouched");
        }
        // Boundaries are all valid.
        const SamplingSyncInput edge_cases[] = {
            {0.0f, 1.0f, 0, 1.0f},
            {2.0f, 0.0001f, 1000, 2.0f},
        };
        for (const auto& edge : edge_cases) {
            TEST_CHECK(SyncChatSampling(path, edge).status == SyncStatus::Ok,
                       "boundary input accepted");
        }
        const auto chat = ResolveAt(path, "emebala-chat");
        TEST_CHECK(chat.policy.sampling.temperature == 2.0f, "boundary temperature stored");
        TEST_CHECK(chat.policy.sampling.top_p == 0.0001f, "boundary top_p stored");
        TEST_CHECK(chat.policy.sampling.top_k == 1000, "boundary top_k stored");
        TEST_CHECK(chat.policy.sampling.rep_pen == 2.0f, "boundary rep_pen stored");
        std::filesystem::remove_all(dir);
    }

    // ---- 8. atomic write seam: replace in place, no temp leftovers ----------
    {
        const auto dir = FreshStageDir(L"atomic");
        const auto path = dir / L"file.json";
        TEST_CHECK(emebalachat::engine_client_policy_sync::WriteFileAtomic(path, "hello"),
                   "atomic create");
        TEST_CHECK(ReadBytes(path) == "hello", "atomic create bytes");
        TEST_CHECK(emebalachat::engine_client_policy_sync::WriteFileAtomic(path, "world!"),
                   "atomic replace");
        TEST_CHECK(ReadBytes(path) == "world!", "atomic replace bytes");
        bool tmp_leftover = false;
        for (const auto& e : std::filesystem::directory_iterator(dir)) {
            if (e.path().filename().wstring().find(L".tmp.") != std::wstring::npos) {
                tmp_leftover = true;
            }
        }
        TEST_CHECK(!tmp_leftover, "no temp leftovers after atomic writes");
        // Reparse guard on a plain path: no reparse points anywhere.
        TEST_CHECK(!emebalachat::engine_client_policy_sync::PathChainHasReparsePoint(path),
                   "plain path has no reparse point");
        TEST_CHECK(!emebalachat::engine_client_policy_sync::PathChainHasReparsePoint(
                       dir / L"no" / L"such" / L"file.json"),
                   "nonexistent chain has no reparse point");
        std::filesystem::remove_all(dir);
    }
}
