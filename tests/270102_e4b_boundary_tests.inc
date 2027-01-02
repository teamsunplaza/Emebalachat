// 270102_e4b_boundary_tests.inc — Wave E4-B (E-4.6) permanent boundary pins.
//
// Two read-only source scans that must keep passing after every future wave:
//
//   (1) CANONICAL SOURCE OWNERSHIP (E4-A code-review follow-up 3). Every module
//       whose canonical home moved into the engine repo's Emebala_common must
//       resolve through ResolveRepoFile to the ENGINE root, and the chat repo
//       must keep no copy. ResolveRepoFile is chat-first, so a re-introduced
//       chat copy flips the resolved path and fails the pin; the direct
//       exists() check is the belt-and-braces half of the same assertion.
//
//   (2) ZERO CHAT-HEADER INCLUDES UNDER the engine src/ tree (the E-4.4
//       acceptance proof named in wave-e-i18n-common-architecture.md §1.2:
//       "zero #include "config.hpp" / "engine.hpp" / "i18n.hpp" in any
//       Emebala_engine/src/** TU, enforced by a new source pin").
//
// No process spawn, no network, no user config: pure directory walks + text
// scans, so the suite stays NONLIVE.

namespace e4b_boundary_tests {

// ---- helpers ----------------------------------------------------------------

inline std::string E4bReadFile(const std::filesystem::path& p) {
    std::ifstream in(p, std::ios::binary);
    if (!in) return std::string();
    return std::string((std::istreambuf_iterator<char>(in)),
                       std::istreambuf_iterator<char>());
}

// The chat repo root, derived chat-first from a file that only ever lives in
// the chat repo (config.cpp is the app config schema; it never moves).
inline std::filesystem::path E4bChatRoot() {
    const std::filesystem::path cfg = ResolveRepoFile(L"src\\config.cpp");
    if (cfg.empty()) return std::filesystem::path();
    // <chat>/src/config.cpp -> <chat>
    return cfg.parent_path().parent_path();
}

// The engine repo src/ directory, derived from a file that only ever lives in
// the engine repo.
inline std::filesystem::path E4bEngineSrc() {
    const std::filesystem::path proto = ResolveRepoFile(L"src\\engine_host_protocol.hpp");
    if (proto.empty()) return std::filesystem::path();
    return proto.parent_path();
}

// ---- (1) canonical source ownership ----------------------------------------

void TestE4bCanonicalOwnership() {
    std::cout << "[RUN] Testing 270102 E4-B canonical source ownership..."
              << std::endl;
    const int failures_before = g_failed_count;

    const std::filesystem::path chat_root = E4bChatRoot();
    const std::filesystem::path chat_src = chat_root / "src";
    const std::filesystem::path engine_src = E4bEngineSrc();
    TEST_CHECK(!chat_root.empty() && !engine_src.empty(),
               "E4-B ownership: chat and engine roots both resolve");

    // The E4-A five pairs + the E4-B three pairs. Keep this list complete:
    // it IS the ownership contract from engine AGENTS.md's Common-modules table.
    // (ASCII-only names: widened one byte at a time for ResolveRepoFile.)
    static const char* const kCanonical[] = {
        "diag_logger.cpp",         "diag_logger.hpp",
        "unicode_utils.cpp",       "unicode_utils.hpp",
        "vulkan_guard.cpp",        "vulkan_guard.hpp",
        "model_verify_sample.hpp",
        "script_predicates.cpp",   "script_predicates.hpp",
        "language_core.cpp",       "language_core.hpp",
        "text_window.cpp",         "text_window.hpp",
        "known_folders.cpp",       "known_folders.hpp",
    };

    std::size_t resolved = 0;
    for (const char* name : kCanonical) {
        std::wstring rel = L"src\\";
        for (const char* c = name; *c != '\0'; ++c) {
            rel.push_back(static_cast<wchar_t>(*c));
        }
        const std::filesystem::path got = ResolveRepoFile(rel);
        if (got.empty()) {
            TEST_CHECK(false, std::string("E4-B ownership: ") + name +
                                  " must resolve through ResolveRepoFile");
            continue;
        }
        ++resolved;
        // ResolveRepoFile is chat-first: landing on the engine src/ dir proves
        // the chat copy is absent AND the engine copy is canonical.
        TEST_CHECK(got.parent_path() == engine_src,
                   std::string("E4-B ownership: ") + name +
                       " resolves to the ENGINE canonical copy, not a chat copy");
        // Direct negative: the chat repo must not carry the file at all.
        TEST_CHECK(!std::filesystem::exists(chat_src / name),
                   std::string("E4-B ownership: chat src/ keeps no copy of ") + name);
    }
    TEST_CHECK(resolved == std::size(kCanonical),
               "E4-B ownership: every one of the 16 canonical files resolves");

    // The registry table itself has exactly ONE definition, in language_core.cpp.
    const std::string engine_lc = E4bReadFile(engine_src / "language_core.cpp");
    const std::string chat_cfg = E4bReadFile(chat_src / "config.cpp");
    TEST_CHECK(!engine_lc.empty() && !chat_cfg.empty(),
               "E4-B ownership: language_core.cpp and config.cpp are readable");
    TEST_CHECK(engine_lc.find("const std::vector<LanguageInfo> kAllLanguages = {") !=
                   std::string::npos,
               "E4-B ownership: the 108-row registry table lives in "
               "language_core.cpp");
    TEST_CHECK(chat_cfg.find("const std::vector<LanguageInfo> kAllLanguages = {") ==
                   std::string::npos,
               "E4-B ownership: config.cpp no longer defines the registry table "
               "(single definition)");
    // TruncateHeadTailWindow likewise has exactly ONE definition, in text_window.cpp.
    const std::string engine_tw = E4bReadFile(engine_src / "text_window.cpp");
    const std::string chat_eng = E4bReadFile(chat_src / "engine.cpp");
    TEST_CHECK(engine_tw.find("std::wstring TruncateHeadTailWindow(") !=
                   std::string::npos,
               "E4-B ownership: TruncateHeadTailWindow is defined in "
               "text_window.cpp");
    TEST_CHECK(chat_eng.find("std::wstring TruncateHeadTailWindow(") ==
                   std::string::npos,
               "E4-B ownership: engine.cpp no longer defines "
               "TruncateHeadTailWindow (single definition)");

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] 270102 E4-B canonical source ownership passed."
                  << std::endl;
    } else {
        std::cout << "[FAIL] 270102 E4-B canonical source ownership: "
                  << (g_failed_count - failures_before) << " check(s) failed."
                  << std::endl;
    }
}

// ---- (2) zero chat-header includes in the engine src/ tree ------------------

void TestE4bEngineHasNoChatIncludes() {
    std::cout << "[RUN] Testing 270102 E4-B engine carries no chat header include..."
              << std::endl;
    const int failures_before = g_failed_count;

    const std::filesystem::path engine_src = E4bEngineSrc();
    TEST_CHECK(!engine_src.empty() && std::filesystem::is_directory(engine_src),
               "E4-B boundary: the engine src/ directory resolves");
    if (engine_src.empty()) return;

    // The three chat-side headers the design doc names. Compared on the BASENAME
    // of the quoted include path, so "../config.hpp", "config.hpp" and a nested
    // path all count while "engine_host_client.hpp" / "engine_core_helpers.hpp"
    // / "i18n_tables.cpp" correctly do not.
    const char* const kForbidden[] = {"config.hpp", "engine.hpp", "i18n.hpp"};

    std::size_t scanned = 0;
    std::vector<std::string> offenders;
    std::error_code ec;
    for (std::filesystem::recursive_directory_iterator it(engine_src, ec), last;
         !ec && it != last; it.increment(ec)) {
        if (!it->is_regular_file(ec)) continue;
        const std::string ext = it->path().extension().string();
        if (ext != ".cpp" && ext != ".hpp" && ext != ".h") continue;
        ++scanned;
        const std::string rel = it->path().lexically_relative(engine_src).generic_string();
        const std::string text = E4bReadFile(it->path());
        if (text.empty()) {
            offenders.push_back(rel + " -> <read failure or empty file>");
            continue;
        }

        std::size_t pos = 0;
        while ((pos = text.find("#include", pos)) != std::string::npos) {
            const std::size_t q1 = text.find_first_of("\"<", pos);
            if (q1 == std::string::npos) break;
            const char close = text[q1] == '"' ? '"' : '>';
            const std::size_t q2 = text.find(close, q1 + 1);
            if (q2 == std::string::npos) break;
            const std::string inc = text.substr(q1 + 1, q2 - q1 - 1);
            const std::size_t slash = inc.find_last_of("/\\");
            const std::string base =
                slash == std::string::npos ? inc : inc.substr(slash + 1);
            for (const char* bad : kForbidden) {
                if (base == bad) {
                    offenders.push_back(rel + " -> " + inc);
                }
            }
            pos = q2 + 1;
        }
    }
    TEST_CHECK(!ec,
               "E4-B boundary: the engine src/ walk completes without error");

    // A floor on the scan so an empty/truncated directory can never produce a
    // silent pass (the tree carries 60+ translation units today).
    TEST_CHECK(scanned >= 40,
               "E4-B boundary: the scan actually visited the engine sources");
    TEST_CHECK(offenders.empty(),
               offenders.empty()
                   ? std::string("E4-B boundary: zero #include \"config.hpp\" / "
                                 "\"engine.hpp\" / \"i18n.hpp\" in the engine src/ tree")
                   : ("E4-B boundary: engine sources must not include a chat header; "
                      "first offender: " + offenders.front()));

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] 270102 E4-B engine/chat header boundary passed ("
                  << scanned << " files scanned)." << std::endl;
    } else {
        std::cout << "[FAIL] 270102 E4-B engine/chat header boundary: "
                  << (g_failed_count - failures_before) << " check(s) failed."
                  << std::endl;
    }
}

// ---- entry point ------------------------------------------------------------

void TestE4bBoundary() {
    TestE4bCanonicalOwnership();
    TestE4bEngineHasNoChatIncludes();
}

} // namespace e4b_boundary_tests
