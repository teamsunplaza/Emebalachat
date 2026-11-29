// ---------------------------------------------------------------------------
// 261128_0001 fix-r1-19 (sampling-ui-ux v0.10.11, fix-list round 1, row R1-19):
// the EXACT canonical chat-client identity gate.
//
// The T15 gate (host_main.cpp IsChatClient) matched by PREFIX
// (client.rfind("emebala-chat", 0) == 0), so any client id that merely STARTS
// with "emebala-chat" (emebala-chat-x, emebala-chatty, ...) rode the chat
// plane: the chat client-policy section (pins / sampling / prompt template),
// the legacy C1 live user_gguf pin (RelayPinForClient) AND the tier-1
// SamplingProfile override (ResolveProfileSampling's chat_client gate).
// R1-19 replaces the prefix test with the EXACT canonical identity aligned
// with the policy reader (clientpolicy::CanonicalizeClientId: trim + ASCII
// lowercase + alias table), then equality with the frozen id "emebala-chat".
// The predicate lives ONCE in engine_host_registry.hpp (IsChatClientId) and
// host_main.cpp's IsChatClient delegates to it, so routing (pin relay) and
// sampling (profile tier 1) can never disagree.
//
// Pure + source pins (the seam-pin discipline: host_main.cpp is not linked
// into run_tests.exe): the gate's BEHAVIOR is driven through the linked
// IsChatClientId predicate and the clientpolicy resolver; the delegation is
// pinned on the landed host_main.cpp wiring. Covered rows: exact id, ASCII
// case variants, canonical padding (policy-reader alignment), prefix
// impostors, suffix/infix impostors, Listener/Reader (and the
// emebala-listener alias input), empty/whitespace. The built-in id and the
// sibling clients are unchanged. No protocol change.
// ---------------------------------------------------------------------------

#include <string>

namespace fix_r1_engine_identity_tests {

namespace ehr = emebalachat::engine_host_registry;
namespace cp = emebalachat::enginehost::clientpolicy;

// Local needle counter (the per-suite copy this cluster uses).
std::size_t CountOccurrences(const std::string& haystack, const std::string& needle) {
    std::size_t n = 0;
    for (std::size_t p = haystack.find(needle); p != std::string::npos;
         p = haystack.find(needle, p + needle.size())) {
        ++n;
    }
    return n;
}

// Read one repo source file (engine repo fallback through ResolveRepoFile).
std::string ReadRepoText(const std::wstring& rel) {
    const std::filesystem::path p = ResolveRepoFile(rel);
    if (p.empty()) return {};
    std::ifstream in(p, std::ios::binary);
    return std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
}

void TestFixR1EngineIdentity() {
    std::cout << "[RUN] Testing 261128_0001 fix-r1-19 exact chat-client identity..."
              << std::endl;
    const int failures_before = g_failed_count;

    struct Case {
        const char* input;
        bool chat;
        const char* what;
    };
    // The full behavior matrix. Every "was-prefix" row is an id the OLD
    // rfind("emebala-chat", 0) == 0 gate accepted.
    const Case kMatrix[] = {
        // ---- exact + case variants + canonical padding (accepted) ----
        {"emebala-chat", true, "R1-19: the exact built-in id is chat"},
        {"EMEBALA-CHAT", true, "R1-19: uppercase variant canonicalizes to chat"},
        {"EmEbAlA-ChAt", true, "R1-19: mixed-case variant canonicalizes to chat"},
        {"emebala-CHAT", true, "R1-19: partial-case variant canonicalizes to chat"},
        {"  emebala-chat  ", true, "R1-19: padded id canonicalizes to chat (policy-reader trim)"},
        {"\temebala-chat\n", true, "R1-19: tab/LF padded id canonicalizes to chat"},
        // ---- prefix impostors (rejected; ALL were prefix-accepted before) --
        {"emebala-chat-x", false, "R1-19: prefix impostor emebala-chat-x is not chat"},
        {"emebala-chat2", false, "R1-19: prefix impostor emebala-chat2 is not chat"},
        {"emebala-chatty", false, "R1-19: prefix impostor emebala-chatty is not chat"},
        {"emebala-chat_", false, "R1-19: prefix impostor emebala-chat_ is not chat"},
        {"emebala-chat.x", false, "R1-19: prefix impostor emebala-chat.x is not chat"},
        {"emebala-chat-", false, "R1-19: bare emebala-chat- is not chat"},
        {"EMEBALA-CHAT-X", false, "R1-19: case-folded prefix impostor is not chat"},
        // ---- suffix / infix impostors (rejected) ----
        {"x-emebala-chat", false, "R1-19: suffix impostor x-emebala-chat is not chat"},
        {"-emebala-chat", false, "R1-19: suffix impostor -emebala-chat is not chat"},
        {"myemebala-chat", false, "R1-19: suffix impostor myemebala-chat is not chat"},
        {"my-emebala-chat", false, "R1-19: suffix impostor my-emebala-chat is not chat"},
        {"emebala chat", false, "R1-19: spaced spelling is not chat"},
        {"x-emebala-chat-x", false, "R1-19: infix impostor is not chat"},
        // ---- sibling clients + the alias input (rejected; unchanged) ----
        {"emebala-listner", false, "R1-19: Listener (frozen typo id) is not chat"},
        {"emebala-reader", false, "R1-19: Reader is not chat"},
        {"emebala-listener", false, "R1-19: the Listener alias input is not chat"},
        {"EMEBALA-LISTNER", false, "R1-19: case-variant Listener is not chat"},
        {"emebala-reader-x", false, "R1-19: Reader prefix impostor is not chat"},
        // ---- empty / whitespace-only (rejected) ----
        {"", false, "R1-19: empty id is not chat"},
        {"   ", false, "R1-19: whitespace-only id is not chat"},
        {"\t\n", false, "R1-19: control-space-only id is not chat"},
    };

    // ---- 1. the gate's behavior matrix + policy-reader alignment --------
    for (const Case& c : kMatrix) {
        const bool gate = ehr::IsChatClientId(c.input);
        TEST_CHECK(gate == c.chat, c.what);
        // Alignment with the policy reader, mechanically: the gate's verdict
        // is EXACTLY the reader's canonical id equality with "emebala-chat".
        TEST_CHECK(gate == (cp::CanonicalizeClientId(c.input) == "emebala-chat"),
                   "R1-19: gate verdict matches the policy reader's canonical identity");
    }

    // ---- 2. the policy RESOLVER keys sections the same way --------------
    {
        const char* doc =
            "{\"schema_version\":1,\"clients\":{\"emebala-chat\":{"
            "\"model_id\":\"chat-pin\",\"sampling\":{\"temperature\":0.7}}}}";
        const auto exact = cp::ResolvePolicy("EMEBALA-CHAT", doc);
        TEST_CHECK(exact.status == cp::ResolveStatus::Ok &&
                       exact.policy.model_id == "chat-pin",
                   "R1-19: a case variant resolves the chat section (canonical identity)");
        for (const char* impostor :
             {"emebala-chat-x", "x-emebala-chat", "emebala-chatty", "emebala-listner"}) {
            const auto r = cp::ResolvePolicy(impostor, doc);
            TEST_CHECK(r.status == cp::ResolveStatus::UnknownClient &&
                           r.policy.model_id.empty(),
                       "R1-19: an impostor/sibling never resolves the chat policy section");
        }
    }

    // ---- 3. chat PROFILES cannot be reached through an impostor ---------
    {
        const char* doc =
            "{\"schema_version\":1,\"models\":["
            "{\"id\":\"user-plamo\",\"family\":\"ggml-translate\",\"files\":[\"plamo.gguf\"],"
            " \"origin\":\"user\","
            " \"profiles\":{\"default\":{\"temperature\":0.7,\"top_p\":0.85,"
            "\"top_k\":40,\"rep_pen\":1.05}},\"lang_pairs\":[]}"
            "]}";
        const auto r = ehr::ParseRegistryJson(doc);
        TEST_CHECK(r.status == ehr::LoadStatus::Ok, "R1-19: fixture registry parses");
        const ehr::ModelEntry* user = r.registry.FindModel("user-plamo");
        TEST_CHECK(user != nullptr, "R1-19: fixture model resolves");
        TEST_CHECK(ehr::ResolveProfileSampling(user, ehr::IsChatClientId("emebala-chat"))
                       .has_value(),
                   "R1-19: the real chat id still gets the user-model profile");
        TEST_CHECK(ehr::ResolveProfileSampling(user, ehr::IsChatClientId("EMEBALA-CHAT"))
                       .has_value(),
                   "R1-19: a case variant still gets the user-model profile");
        for (const char* impostor : {"emebala-chat-x", "emebala-chatty", "x-emebala-chat",
                                     "emebala-listner", "emebala-reader", "emebala-listener"}) {
            TEST_CHECK(!ehr::ResolveProfileSampling(user, ehr::IsChatClientId(impostor))
                            .has_value(),
                       "R1-19: impostor/sibling never receives the chat profile");
        }
    }

    // ---- 4. source pins: host_main.cpp delegates, prefix form gone ------
    {
        const std::string src = ReadRepoText(L"src\\host_main.cpp");
        TEST_CHECK(!src.empty(), "R1-19: host_main.cpp resolvable and readable");
        if (!src.empty()) {
            TEST_CHECK(CountOccurrences(src, "inline bool IsChatClient(") == 1,
                       "R1-19: host_main still defines the shared gate exactly once");
            TEST_CHECK(src.find("return engine_host_registry::IsChatClientId(client);") !=
                           std::string::npos,
                       "R1-19: the gate delegates to the shared exact-identity predicate");
            TEST_CHECK(src.find("client.rfind(\"emebala-chat\"") == std::string::npos &&
                           src.find("rfind(\"emebala-chat\", 0)") == std::string::npos,
                       "R1-19: the prefix form is gone from host_main.cpp");
            TEST_CHECK(src.find("IsChatClient(client)") != std::string::npos &&
                           src.find("IsChatClient(job.client)") != std::string::npos &&
                           src.find("IsChatClient(item.client)") != std::string::npos,
                       "R1-19: pin relay + both dispatcher stamp sites still ride the gate");
        }
    }

    // ---- 5. source pins: the predicate is the exact canonical compare ---
    {
        const std::string hdr = ReadRepoText(L"src\\engine_host_registry.hpp");
        TEST_CHECK(!hdr.empty(), "R1-19: engine_host_registry.hpp resolvable and readable");
        if (!hdr.empty()) {
            TEST_CHECK(hdr.find("inline bool IsChatClientId(std::string_view client)") !=
                           std::string::npos,
                       "R1-19: the registry header exposes the chat-identity predicate");
            TEST_CHECK(hdr.find("CanonicalizeClientId(client) == \"emebala-chat\"") !=
                           std::string::npos,
                       "R1-19: the predicate is the policy-reader canonical compare "
                       "(exact equality, not a prefix test)");
            TEST_CHECK(hdr.find("rfind(\"emebala-chat\"") == std::string::npos,
                       "R1-19: no prefix form in the predicate's home header");
        }
    }

    const int new_failures = g_failed_count - failures_before;
    std::cout << "[DONE] 261128_0001 fix-r1-19 exact chat-client identity: " << new_failures
              << " failure(s)" << std::endl;
}

} // namespace fix_r1_engine_identity_tests
