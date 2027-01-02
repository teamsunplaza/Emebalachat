// ---------------------------------------------------------------------------
// 261231_P2 (Phase 2, group 5 + group 6 tail): settings / account / logging /
// autostart / telemetry / hub-RTL fixes from reports/audit_261231/FIX_SPEC.md.
//
//   FIX-038  RenderSystemPromptPlaceholders single-pass scan (no sequential
//            replace_all re-scan of emitted bytes; existing happy-path pins in
//            tests/system_prompt_tests.inc stay byte-identical).
//   FIX-050  config unknown-key carrier: load -> save preserves unknown
//            top-level and nested (openai.*, engine_host.*) keys byte-wise.
//   FIX-051  Start-with-Windows: truncation detection, quoted real path,
//            stale/foreign value -> OFF, hub refusal routes through the
//            SettingsSaveFailed caption and keeps the dialog open.
//   FIX-052  account_store ReadSession updated_at_ms: non-digit leading text
//            (e.g. "-1") is a ParseError, never a strtoull wrap.
//   FIX-053  diag_logger exclusive-create log name with -N suffix retry.
//   FIX-054  config read path mirrors the write side's reparse discipline.
//   FIX-055  telemetry/worker.js shared-token check + per-client daily cap.
//   FIX-060  settings-hub decoration painters mirror leading-edge geometry
//            under an RTL UI locale.
//
// Safety (AGENTS.md §10): no window is shown; the hub leg uses the hidden
// CreateSettingsHubForTest seam with a no-op save_config witness, the hub
// registry failure is injected through the test seam so the user's real Run
// value is never written; every temp file lives under %TEMP%.
// ---------------------------------------------------------------------------

#include "../src/account_store.hpp"
#include "../src/account_constants.hpp"
#include "../src/ui/settings_hub_window.hpp"
#include "../src/engine_client_policy_sync.hpp" // 270101 W1R-DRIFT08: root override seam
#include <optional> // 270101 W1R-DRIFT08: std::nullopt reset

namespace emebalachat {
// 261231_P2 FIX-038 test seam (defined in src/config.cpp, header is not in
// this unit's write set): the single-pass scan with the two values injected.
std::string RenderSystemPromptPlaceholdersWithValues(std::string_view text,
                                                     std::string_view source_value,
                                                     std::string_view target_value);
// 261231_P2 FIX-051 external-linkage twins (defined in src/i18n.cpp).
bool SetStartWithWindowsChecked(bool enable);
bool StartWithWindowsValueMatchesExe(std::wstring_view value,
                                     std::wstring_view exe_path);
void SetStartWithWindowsWriteFailureForTest(bool fail);
// 261231_P2 FIX-053 (defined in src/diag_logger.cpp? no - only test seam is
// the logger itself; the BuildLogName probe rides CurrentLogPath).
} // namespace emebalachat

namespace emebalachat {
namespace settings_hub {
// 261231_P2 FIX-060 pure mirror helpers (defined in src/ui/settings_hub_window.cpp
// at emebalachat::settings_hub scope, external linkage for this suite).
int HubMirrorXInSpan(int x, int span_left, int span_right);
RECT HubMirrorRectInSpan(const RECT& rc, int span_left, int span_right);
bool HubDecorationsRtl();
} // namespace settings_hub
} // namespace emebalachat

namespace phase2_config_test {

std::string ReadSource(const std::wstring& relative) {
    const std::filesystem::path path = ResolveRepoFile(relative);
    if (path.empty()) return {};
    std::ifstream in(path, std::ios::binary);
    if (!in) return {};
    return std::string((std::istreambuf_iterator<char>(in)),
                       std::istreambuf_iterator<char>());
}

std::wstring WindowText(HWND dlg, int id) {
    HWND c = ::GetDlgItem(dlg, id);
    if (c == nullptr) return std::wstring();
    const int len = ::GetWindowTextLengthW(c);
    if (len <= 0) return std::wstring();
    std::wstring text(static_cast<std::size_t>(len) + 1, L'\0');
    const int got = ::GetWindowTextW(c, text.data(),
                                     static_cast<int>(text.size()));
    if (got <= 0) return std::wstring();
    text.resize(static_cast<std::size_t>(got));
    return text;
}

int CountOcc(const std::string& haystack, const std::string& needle) {
    int n = 0;
    for (std::size_t p = haystack.find(needle); p != std::string::npos;
         p = haystack.find(needle, p + needle.size())) {
        ++n;
    }
    return n;
}

} // namespace phase2_config_test

using namespace emebalachat;
using namespace emebalachat::account;

void Test261231Phase2Config() {
    std::cout << "[RUN] Testing 261231_P2 config/i18n/account/diag/telemetry/hub-RTL fixes..."
              << std::endl;
    const int failures_before = g_failed_count;
    namespace sh = emebalachat::settings_hub;

    // ---- FIX-038: single-pass placeholder render --------------------------
    {
        TEST_CHECK(RenderSystemPromptPlaceholders("Translate {source} into {target}.",
                                                  "ko", "en") ==
                       "Translate Korean into English.",
                   "FIX-038: {source}/{target} render through the registry name ladder");
        TEST_CHECK(RenderSystemPromptPlaceholders("{target} only", "KO", "JA") ==
                       "Japanese only",
                   "FIX-038: canonical codes resolve the same as lowercase ones");
        TEST_CHECK(RenderSystemPromptPlaceholders("{source}", "auto", "en") ==
                       "Auto Detect",
                   "FIX-038: AUTO renders as the registry AUTO name");

        // Adversarial: a replacement value containing the OTHER token must not
        // be re-substituted by a second pass (the old sequential replace_all
        // re-scanned emitted bytes and produced "English" instead of the raw
        // "{target}" that the source value literally carried).
        TEST_CHECK(RenderSystemPromptPlaceholdersWithValues("{source} -> {target}",
                                                           "{target}", "French") ==
                       "{target} -> French",
                   "FIX-038: a source value containing {target} is emitted verbatim "
                   "(single pass, no rescan)");
        TEST_CHECK(RenderSystemPromptPlaceholdersWithValues("{source} {target}",
                                                           "A", "{source}") ==
                       "A {source}",
                   "FIX-038: a target value containing {source} is emitted verbatim");
        TEST_CHECK(RenderSystemPromptPlaceholdersWithValues("{source}{target}{source}",
                                                           "{target}{source}", "X") ==
                       "{target}{source}X{target}{source}",
                   "FIX-038: interleaved tokens emit each value in place exactly once");
        TEST_CHECK(RenderSystemPromptPlaceholdersWithValues("{sources} {targeted}", "a", "b") ==
                       "{sources} {targeted}",
                   "FIX-038: near-miss tokens are left untouched");
        TEST_CHECK(RenderSystemPromptPlaceholdersWithValues("plain text", "a", "b") ==
                       "plain text",
                   "FIX-038: text without placeholders passes through verbatim");

        // Source pin: the single-pass scanner is the ONLY substitution path
        // (no sequential replace_all in the renderer).
        const std::string cfg_cpp =
            phase2_config_test::ReadSource(L"src\\config.cpp");
        TEST_CHECK(!cfg_cpp.empty() &&
                       cfg_cpp.find("RenderSystemPromptPlaceholdersWithValues(") !=
                           std::string::npos &&
                       cfg_cpp.find("replace_all(\"{target}\"") == std::string::npos &&
                       cfg_cpp.find("replace_all(\"{source}\"") == std::string::npos,
                   "FIX-038: the sequential replace_all passes are gone from config.cpp");
    }

    // ---- FIX-050: unknown-key preservation --------------------------------
    {
        // Top-level unknown key + unknown openai.* key round trip.
        const std::string doc =
            "{\"ui_language\": \"ko\", "
            "\"x_future_top\": {\"nested\": [1, 2, 3], \"flag\": true}, "
            "\"openai\": {\"base_url\": \"https://api.openai.com\", "
            "\"future_key\": 42, \"model\": \"gpt-4o-mini\"}, "
            "\"engine_host\": {\"enabled\": true, \"future_tuning\": \"hi\"}}";
        AppConfig cfg;
        const bool loaded = cfg.FromJsonString(doc);
        TEST_CHECK(loaded && cfg.ui_language == "ko" &&
                       cfg.openai.model == "gpt-4o-mini",
                   "FIX-050: the document loads with its known keys intact");
        const std::string saved = cfg.ToJsonString();
        TEST_CHECK(saved.find("\"x_future_top\": {\"nested\": [1, 2, 3], \"flag\": true}") !=
                       std::string::npos,
                   "FIX-050: an unknown top-level key survives load -> save byte-wise");
        TEST_CHECK(saved.find("\"future_key\": 42") != std::string::npos,
                   "FIX-050: an unknown openai.* key survives load -> save byte-wise");
        TEST_CHECK(saved.find("\"future_tuning\": \"hi\"") != std::string::npos,
                   "FIX-050: an unknown engine_host.* key survives load -> save byte-wise");
        // The saved document must still parse (the extension is valid JSON).
        AppConfig again;
        TEST_CHECK(again.FromJsonString(saved) && again.openai.model == "gpt-4o-mini",
                   "FIX-050: the saved document re-parses with the extension in place");
        const std::string saved_twice = again.ToJsonString();
        TEST_CHECK(saved_twice == saved,
                   "FIX-050: the second save is byte-stable (carrier emission is idempotent)");
        // The unknown keys do NOT leak into the known members.
        TEST_CHECK(again.ui_language == "ko" && again.openai_send_temperature == false,
                   "FIX-050: unknown keys never disturb the known members");

        // config.example.json carries _doc annotation keys (unknown to the
        // reader): loading it now PRESERVES them on save (the carrier at work
        // on a real repo file).
        AppConfig plain;
        std::string plain_doc;
        {
            const std::filesystem::path ex = ResolveRepoFile(L"config.example.json");
            if (!ex.empty()) {
                std::ifstream in(ex, std::ios::binary);
                plain_doc.assign((std::istreambuf_iterator<char>(in)),
                                 std::istreambuf_iterator<char>());
            }
        }
        TEST_CHECK(!plain_doc.empty() && plain.FromJsonString(plain_doc),
                   "FIX-050: config.example.json loads");
        const std::string plain_out = plain.ToJsonString();
        TEST_CHECK(plain_doc.find("\"_user_model_id_doc\"") != std::string::npos &&
                       plain_out.find("\"_user_model_id_doc\"") != std::string::npos,
                   "FIX-050: a real repo file's _doc annotation keys survive load -> save");

        // A document with no unknown keys emits no extension (exact old shape).
        AppConfig clean;
        const std::string clean_out =
            (clean.FromJsonString("{\"ui_language\": \"en\"}"), clean.ToJsonString());
        TEST_CHECK(clean_out.find("x_future") == std::string::npos &&
                       clean_out.find("EMEBALA_UNK") == std::string::npos &&
                       clean_out.find("\"badge_y\": ") != std::string::npos &&
                       clean_out.find("\n}\n") != std::string::npos,
                   "FIX-050: a clean document emits no unknown-key extension");

        // Source pin: the carrier lives in an in-object private member (no new
        // header member; config.hpp is outside this unit's write set).
        const std::string cfg_cpp =
            phase2_config_test::ReadSource(L"src\\config_storage.cpp");
        TEST_CHECK(!cfg_cpp.empty() &&
                       cfg_cpp.find("EncodeUnknownKeyCarrier") != std::string::npos &&
                       cfg_cpp.find("CaptureUnknownKeyCarrier") != std::string::npos,
                   "FIX-050: the carrier encode/capture helpers exist in config_storage.cpp");
    }

    // ---- FIX-050 review defect 1: comment-aware span cutter + validation ----
    {
        // (a) An unknown OBJECT value carrying an inner line comment must be
        // cut into a balanced object (the old scanner stopped at the comment
        // and re-emitted an unbalanced fragment -> malformed JSON).
        AppConfig cfg;
        const std::string doc =
            "{\"ui_language\": \"ko\", "
            "\"x_commented_obj\": { \"a\": 1 // note\n"
            "},\n"
            "\"x_commented_arr\": [1, /* block */ 2], "
            "\"x_string_like\": \"has // and /* inside\", "
            "\"x_plain\": 7}";
        const bool loaded = cfg.FromJsonString(doc);
        TEST_CHECK(loaded, "FIX-050c: a document with commented unknown values loads");
        const std::string saved = cfg.ToJsonString();
        // The saved document must be valid JSON again: re-parse must succeed.
        AppConfig again;
        TEST_CHECK(again.FromJsonString(saved),
                   "FIX-050c: the saved document re-parses (valid JSON after comment cut)");
        TEST_CHECK(saved.find("\"x_commented_obj\"") != std::string::npos &&
                       saved.find("\"a\": 1") != std::string::npos,
                   "FIX-050c: the commented object's known content survives the cut");
        TEST_CHECK(saved.find("// note") == std::string::npos &&
                       saved.find("/* block */") == std::string::npos,
                   "FIX-050c: comments are dropped from the re-emitted span");
        TEST_CHECK(saved.find("\"x_commented_arr\"") != std::string::npos &&
                       saved.find("[1,  2]") != std::string::npos,
                   "FIX-050c: the inner block comment of an array is collapsed to a space");
        // A string containing // and /* must keep its bytes exactly.
        TEST_CHECK(saved.find("\"has // and /* inside\"") != std::string::npos,
                   "FIX-050c: a string value with // and /* inside keeps its bytes");
        // Round-trip stability: the second save is byte-identical to the first.
        TEST_CHECK(again.ToJsonString() == saved,
                   "FIX-050c: the commented-document round trip is byte-stable");

        // (b) The validation gate: a span that can never be closed (an
        // unterminated object value) is skipped instead of carried.
        AppConfig bad;
        const std::string bad_doc =
            "{\"ui_language\": \"ko\", \"x_unclosed\": {\"a\": 1";
        // The raw reader rejects the malformed document itself (fail closed).
        TEST_CHECK(!bad.FromJsonString(bad_doc) && bad.ui_language != "ko",
                   "FIX-050c: a malformed document still fails the whole parse");

        // (c) Source pins: comment-aware scanner + validator + skip.
        const std::string cfg_cpp =
            phase2_config_test::ReadSource(L"src\\config_storage.cpp");
        TEST_CHECK(!cfg_cpp.empty() &&
                       cfg_cpp.find("ValidateBalancedJsonValue") != std::string::npos &&
                       cfg_cpp.find("ValidateBalancedJsonValue(out) ? out : std::string()") !=
                           std::string::npos &&
                       cfg_cpp.find("// uncuttable value: skip") != std::string::npos,
                   "FIX-050c: the span cutter validates its output and skips uncuttable keys");
    }

    // ---- FIX-051: Start-with-Windows pure pins + hub refusal seam ---------
    {
        // (a) pure: quoted real path matches; unquoted matches; stale/foreign
        // and malformed values answer false.
        TEST_CHECK(StartWithWindowsValueMatchesExe(
                       L"\"C:\\Apps\\Emebala\\Emebala_chat.exe\"",
                       L"C:\\Apps\\Emebala\\Emebala_chat.exe"),
                   "FIX-051: the quoted Run value equals the real exe path");
        TEST_CHECK(StartWithWindowsValueMatchesExe(
                       L"C:\\Apps\\Emebala\\Emebala_chat.exe",
                       L"C:\\Apps\\Emebala\\Emebala_chat.exe"),
                   "FIX-051: an unquoted Run value still matches");
        TEST_CHECK(StartWithWindowsValueMatchesExe(
                       L"\"c:/apps/emebala/EMEBALA_CHAT.EXE\"",
                       L"C:\\Apps\\Emebala\\Emebala_chat.exe"),
                   "FIX-051: comparison is ASCII case-insensitive with '/' normalised");
        TEST_CHECK(StartWithWindowsValueMatchesExe(
                       L"\"C:\\Apps\\Emebala\\Emebala_chat.exe\" --minimized",
                       L"C:\\Apps\\Emebala\\Emebala_chat.exe"),
                   "FIX-051: a quoted path with an argument tail still matches");
        TEST_CHECK(!StartWithWindowsValueMatchesExe(
                       L"\"C:\\Old\\Emebala_chat.exe\"",
                       L"C:\\Apps\\Emebala\\Emebala_chat.exe"),
                   "FIX-051: a stale (uninstalled) path answers false -> OFF");
        TEST_CHECK(!StartWithWindowsValueMatchesExe(
                       L"\"C:\\Windows\\notepad.exe\"",
                       L"C:\\Apps\\Emebala\\Emebala_chat.exe"),
                   "FIX-051: a foreign path answers false -> OFF");
        TEST_CHECK(!StartWithWindowsValueMatchesExe(L"",
                                                    L"C:\\Apps\\Emebala\\Emebala_chat.exe") &&
                       !StartWithWindowsValueMatchesExe(L"\"unterminated",
                                                        L"C:\\Apps\\Emebala\\Emebala_chat.exe"),
                   "FIX-051: empty and malformed values answer false");

        // (b) truncation detection: GetModuleFileNameW grows the buffer. The
        //     live exe path is well under MAX_PATH, so the behavioral probe is
        //     that IsStartWithWindowsEnabled/Checked never read a fixed buffer:
        //     source pin the growing loop and the RegOpen/Set/Delete results.
        const std::string i18n_cpp =
            phase2_config_test::ReadSource(L"src\\i18n.cpp");
        TEST_CHECK(!i18n_cpp.empty() &&
                       i18n_cpp.find("GetCurrentExePathForRunKey") != std::string::npos &&
                       i18n_cpp.find("if (ret < static_cast<DWORD>(buf.size()))") !=
                           std::string::npos &&
                       i18n_cpp.find("buf.resize(buf.size() * 2);") != std::string::npos,
                   "FIX-051: the exe path query grows the buffer on truncation");
        TEST_CHECK(i18n_cpp.find("const LSTATUS open = ::RegOpenKeyExW(") !=
                           std::string::npos &&
                       i18n_cpp.find("ok = (st == ERROR_SUCCESS);") != std::string::npos &&
                       i18n_cpp.find("I18N/StartWithWindows/001") != std::string::npos &&
                       i18n_cpp.find("I18N/StartWithWindows/003") != std::string::npos,
                   "FIX-051: every registry result is inspected and reported");
        TEST_CHECK(i18n_cpp.find("SetStartWithWindowsChecked") != std::string::npos &&
                       i18n_cpp.find("void I18n::SetStartWithWindows(bool enable) {") !=
                           std::string::npos &&
                       i18n_cpp.find("(void)SetStartWithWindowsChecked(enable);") !=
                           std::string::npos,
                   "FIX-051: the void I18n::SetStartWithWindows delegates to the checked setter");

        // (c) IsStartWithWindowsEnabled parses the value and compares to the
        //     current exe path (stale -> false): it calls the matcher.
        TEST_CHECK(i18n_cpp.find("StartWithWindowsValueMatchesExe(raw, exe_path)") !=
                           std::string::npos &&
                       i18n_cpp.find("return (status == ERROR_SUCCESS && size > 0);") ==
                           std::string::npos,
                   "FIX-051: IsStartWithWindowsEnabled compares the stored path, not presence");

        // (d) behavioral: the hub refusal keeps the dialog open with the
        //     SettingsSaveFailed caption when the registry write fails.
        //     270101 W1R-DRIFT08: the apply's pre-write sampling-policy sync
        //     resolves its default-store root through
        //     SHGetKnownFolderPath(FOLDERID_LocalAppData) first (a LOCALAPPDATA
        //     env redirect no longer moves the store), so the store root is
        //     pinned to a temp dir through the module's test-only override seam
        //     for this leg (never touching the live policy store); the RAII
        //     guard resets production resolution on every exit path.
        namespace fs = std::filesystem;
        std::error_code env_ec;
        const fs::path pol_dir =
            fs::temp_directory_path(env_ec) / L"emebala_p2_cfg_policy";
        fs::remove_all(pol_dir, env_ec);
        fs::create_directories(pol_dir, env_ec);
        struct PolicyRootReset {
            ~PolicyRootReset() {
                emebalachat::engine_client_policy_sync::SetLocalAppDataRootOverrideForTest(
                    std::nullopt);
            }
        } policy_root_reset;
        emebalachat::engine_client_policy_sync::SetLocalAppDataRootOverrideForTest(
            std::optional<std::wstring>(pol_dir.wstring()));
        const HubActions saved_actions = GetHubActions();
        HubActions seam;
        seam.apply_extra = [](const sh::HubExtraSettings&) {};
        seam.save_config = [](AppConfig&) { return true; };
        SetHubActions(seam);
        SetStartWithWindowsWriteFailureForTest(true);
        AppConfig cfg;
        HubRuntimeState runtime;
        // Seed the checkbox to a known state and flip it through the control.
        HWND dlg = CreateSettingsHubForTest(cfg, runtime, HWND_MESSAGE);
        TEST_CHECK(dlg != nullptr && ::IsWindow(dlg),
                   "FIX-051 hub: the hidden hub is created");
        if (dlg != nullptr) {
            const bool seeded =
                ::SendMessageW(::GetDlgItem(dlg, sh::kIdStartWithWindows),
                               BM_GETCHECK, 0, 0) == BST_CHECKED;
            ::SendMessageW(::GetDlgItem(dlg, sh::kIdStartWithWindows), BM_SETCHECK,
                           seeded ? BST_UNCHECKED : BST_CHECKED, 0);
            ::SendMessageW(dlg, WM_COMMAND, MAKEWPARAM(IDOK, BN_CLICKED), 0);
            TEST_CHECK(::IsWindow(dlg),
                       "FIX-051 hub: a failed registry write keeps the dialog open");
            TEST_CHECK(phase2_config_test::WindowText(dlg, sh::kIdSamplingStatus) ==
                           I18n::Get(StringId::SettingsSaveFailed),
                       "FIX-051 hub: the status row states SettingsSaveFailed");
            ::SendMessageW(dlg, WM_COMMAND, MAKEWPARAM(IDCANCEL, BN_CLICKED), 0);
        }
        SetStartWithWindowsWriteFailureForTest(false);
        SetHubActions(saved_actions);
        // policy_root_reset restores the production store root at block exit.
        fs::remove_all(pol_dir, env_ec);

        // Source pin: the hub calls the checked setter and routes the failure.
        const std::string hub_cpp =
            phase2_config_test::ReadSource(L"src\\ui\\settings_hub_window.cpp");
        TEST_CHECK(!hub_cpp.empty() &&
                       hub_cpp.find("if (!SetStartWithWindowsChecked(edited.start_with_windows))") !=
                           std::string::npos &&
                       hub_cpp.find("UI/SettingsHub/019") != std::string::npos,
                   "FIX-051 hub: the apply path depends on the checked verdict");
    }

    // ---- FIX-052: ReadSession updated_at_ms rejects non-digit leading text --
    {
        namespace fs = std::filesystem;
        std::error_code ec;
        const fs::path dir = fs::temp_directory_path(ec) / L"emebala_p2_cfg_store";
        fs::create_directories(dir, ec);
        const fs::path file = dir / L"session.json";
        auto write_doc = [&](const std::string& updated_at) {
            std::ofstream out(file, std::ios::binary | std::ios::trunc);
            out << "{\"schema_version\":1,\"api_origin\":\"https://" << kApiHost
                << "\",\"updated_at_ms\":" << updated_at
                << ",\"updated_by\":\"x\",\"payload_dpapi_b64\":\"AAAA\"}";
        };
        SessionEnvelope env;
        write_doc("-1");
        TEST_CHECK(ReadSession(file, env) == SessionReadOutcome::ParseError,
                   "FIX-052: updated_at_ms -1 is a ParseError (never a strtoull wrap)");
        write_doc("+5");
        TEST_CHECK(ReadSession(file, env) == SessionReadOutcome::ParseError,
                   "FIX-052: a leading '+' is rejected too");
        write_doc("\"12\"");
        TEST_CHECK(ReadSession(file, env) == SessionReadOutcome::ParseError,
                   "FIX-052: a quoted number stays a ParseError");
        write_doc("99999999999999999999999999999999999999");
        TEST_CHECK(ReadSession(file, env) == SessionReadOutcome::ParseError,
                   "FIX-052: an all-digit run past ULLONG_MAX (ERANGE) is a ParseError");
        write_doc("17");
        // A well-formed document advances past the field and fails later at the
        // DPAPI blob (CryptoError here, not ParseError): the digit parse accepted.
        TEST_CHECK(ReadSession(file, env) != SessionReadOutcome::ParseError,
                   "FIX-052: a valid positive integer is accepted (reaches the DPAPI step)");
        fs::remove_all(dir, ec);
    }

    // ---- FIX-053: diag_logger exclusive-create + -N collision suffix ------
    {
        namespace fs = std::filesystem;
        namespace diag_ns = diag;
        std::error_code ec;
        const fs::path dir = fs::temp_directory_path(ec) / L"emebala_p2_diag_excl";
        fs::remove_all(dir, ec);
        const bool inited = diag_ns::Init(dir);
        TEST_CHECK(inited, "FIX-053: the logger initializes on a temp dir");
        if (inited) {
            diag_ns::SetEnabled(true);
            const std::wstring first = diag_ns::CurrentLogPath();
            TEST_CHECK(!first.empty(), "FIX-053: the first lazy open creates a file");
            diag_ns::Flush();
            diag_ns::Shutdown();
            // Re-init and re-enable inside the same second: the -N suffix must
            // pick a NEW file (never share the exclusive-created one).
            const bool reinit = diag_ns::Init(dir);
            TEST_CHECK(reinit, "FIX-053: re-init succeeds");
            if (reinit) {
                diag_ns::SetEnabled(true);
                const std::wstring second = diag_ns::CurrentLogPath();
                TEST_CHECK(!second.empty() && second != first,
                           "FIX-053: a same-second second run gets a different -N file");
                diag_ns::Flush();
                diag_ns::Shutdown();
            }
        }
        fs::remove_all(dir, ec);
        const std::string diag_cpp =
            phase2_config_test::ReadSource(L"src\\diag_logger.cpp");
        TEST_CHECK(!diag_cpp.empty() &&
                       diag_cpp.find("_O_EXCL") != std::string::npos &&
                       diag_cpp.find("rc != EEXIST") != std::string::npos &&
                       diag_cpp.find("BuildLogName(g.dir, attempt)") != std::string::npos,
                   "FIX-053: the log open uses _O_EXCL and retries the -N suffix on EEXIST");
        TEST_CHECK(diag_cpp.find("fs::exists(cand, ec)") == std::string::npos,
                   "FIX-053: the TOCTOU fs::exists name probe is gone");
    }

    // ---- FIX-054: config read path rejects a reparse point ----------------
    {
        namespace fs = std::filesystem;
        std::error_code ec;
        const fs::path dir = fs::temp_directory_path(ec) / L"emebala_p2_cfg_reparse";
        fs::remove_all(dir, ec);
        fs::create_directories(dir, ec);
        const fs::path target = dir / L"real_config.json";
        {
            std::ofstream out(target, std::ios::binary | std::ios::trunc);
            out << "{\"ui_language\": \"ko\"}";
        }
        const fs::path link = dir / L"config.json";
        // Create a symlink if the environment allows it (Developer Mode / admin);
        // otherwise fall back to the source pins.
        fs::create_symlink(target, link, ec);
        const bool linked = !ec && fs::exists(link, ec);
        AppConfig cfg;
        if (linked) {
            TEST_CHECK(!cfg.LoadFromFile(link),
                       "FIX-054: LoadFromFile refuses a reparse-point config path");
            TEST_CHECK(cfg.ui_language != "ko",
                       "FIX-054: the linked target's content was not loaded");
        }
        const std::string cfg_cpp =
            phase2_config_test::ReadSource(L"src\\config_storage.cpp");
        TEST_CHECK(!cfg_cpp.empty() &&
                       cfg_cpp.find("ReadConfigFileReparseSafe") != std::string::npos &&
                       cfg_cpp.find("FILE_FLAG_OPEN_REPARSE_POINT") != std::string::npos &&
                       cfg_cpp.find("CFG/Read/004: reparse point in config path chain") !=
                           std::string::npos,
                   "FIX-054: the config read path mirrors the write side's reparse discipline");
        fs::remove_all(dir, ec);
    }

    // ---- FIX-055: telemetry/worker.js token + daily cap --------------------
    {
        const std::string worker = phase2_config_test::ReadSource(L"telemetry\\worker.js");
        TEST_CHECK(!worker.empty() &&
                       worker.find("constantTimeEqual") != std::string::npos &&
                       worker.find("authorizeRequest") != std::string::npos &&
                       worker.find("TELEMETRY_TOKEN") != std::string::npos &&
                       worker.find("TELEMETRY_DEBUG") != std::string::npos &&
                       worker.find("AUTH_TOKEN_HEADER") != std::string::npos,
                   "FIX-055: the worker has a constant-time shared-token gate with a DEBUG bypass");
        TEST_CHECK(worker.find("DAILY_WRITE_CAP_PER_CLIENT") != std::string::npos &&
                       worker.find("bumpDailyWriteCount") != std::string::npos &&
                       worker.find("plainResponse(429") != std::string::npos,
                   "FIX-055: the worker enforces a per-client daily write cap (429)");
        TEST_CHECK(worker.find("value.schema !== 1") != std::string::npos &&
                       worker.find("hasExactKeys(value, ALLOWED_KEYS)") != std::string::npos,
                   "FIX-055: the schema===1 gate and the exact-key allowlist are unchanged");
        // 261231_P2 FIX-055 (review defect 3b): the gate is enforced only when
        // TELEMETRY_TOKEN is bound; an unbound Worker accepts and warns (the
        // shipped client sends no token header yet).
        TEST_CHECK(worker.find("tokenBindingPresent") != std::string::npos &&
                       worker.find("enforced-only-when-bound") != std::string::npos &&
                       worker.find("AUTH_UNBOUND_WARNING") != std::string::npos &&
                       worker.find("authWarningHeaders(env)") != std::string::npos,
                   "FIX-055: the token gate is enforced only when bound, unbound writes warn");

        // EXECUTED pins: run the worker module under Node (the repo's Node is
        // on PATH; the check skips cleanly when Node is unavailable, the greps
        // above still hold). The probe:
        //   1. constantTimeEqual truth table;
        //   2. authorizeRequest: DEBUG bypass, unbound accept, bound match,
        //      bound wrong/empty/missing -> refuse;
        //   3. authWarningHeaders: unbound -> warning, bound -> undefined;
        //   4. bumpDailyWriteCount: cap -> count 120 then 121, per-client key.
        const std::string probe =
            "import { constantTimeEqual as ct, tokenBindingPresent as tp, "
            "authorizeRequest as ar, authWarningHeaders as aw, "
            "bumpDailyWriteCount as bc, resetDailyWriteCountsForTest as rs, "
            "DAILY_WRITE_CAP_PER_CLIENT as CAP } from './worker.js';\n"
            "const req = (t) => ({ headers: { get: (n) => n === 'x-emebala-token' ? t : null } });\n"
            "let ok = ct('a','a') && !ct('a','b') && !ct('a','aa');\n"
            "ok = ok && ar(req(null), {});\n"
            "ok = ok && ar(req('x'), {});\n"
            "ok = ok && !tp({}) && tp({TELEMETRY_TOKEN:'s'});\n"
            "ok = ok && ar(req('s'), {TELEMETRY_TOKEN:'s'});\n"
            "ok = ok && !ar(req('bad'), {TELEMETRY_TOKEN:'s'});\n"
            "ok = ok && !ar(req(null), {TELEMETRY_TOKEN:'s'});\n"
            "ok = ok && !ar(req(''), {TELEMETRY_TOKEN:'s'});\n"
            "ok = ok && ar(req(null), {TELEMETRY_DEBUG:'1'});\n"
            "const w = aw({});\n"
            "ok = ok && w !== undefined && w['x-emebala-auth-warning'] === 'TELEMETRY_TOKEN-unbound';\n"
            "ok = ok && aw({TELEMETRY_TOKEN:'s'}) === undefined;\n"
            "rs();\n"
            "let n = 0;\n"
            "for (let i = 0; i < CAP; ++i) n = bc('ip', '2026-12-31', CAP);\n"
            "ok = ok && n === CAP && bc('ip', '2026-12-31', CAP) === CAP + 1;\n"
            "ok = ok && bc('ip2', '2026-12-31', CAP) === 1;\n"
            "const fs = await import('node:fs');\n"
            "fs.writeFileSync(new URL('./result.txt', import.meta.url), ok ? 'PASS' : 'FAIL');\n"
            "console.log(ok ? 'P2FIX055_NODE_PASS' : 'P2FIX055_NODE_FAIL');\n";
        namespace fs = std::filesystem;
        std::error_code ec;
        const fs::path dir = fs::temp_directory_path(ec) / L"emebala_p2_cfg_node";
        fs::create_directories(dir, ec);
        const fs::path probe_path = dir / L"probe.mjs";
        {
            std::ofstream out(probe_path, std::ios::binary | std::ios::trunc);
            out << probe;
        }
        // The probe imports './telemetry/worker.js': write a sibling copy of
        // the repo worker next to it so the ESM resolution is local.
        {
            std::ifstream in(ResolveRepoFile(L"telemetry\\worker.js"), std::ios::binary);
            std::string bytes((std::istreambuf_iterator<char>(in)),
                              std::istreambuf_iterator<char>());
            std::ofstream out(dir / L"worker.js", std::ios::binary | std::ios::trunc);
            out << bytes;
        }
        const std::wstring node_exe = L"node";
        std::wstring cmd = L"\"" + node_exe + L"\" \"" + probe_path.wstring() + L"\"";
        std::vector<wchar_t> cmd_buf(cmd.begin(), cmd.end());
        cmd_buf.push_back(L'\0');
        STARTUPINFOW si = {};
        si.cb = sizeof(si);
        si.dwFlags = STARTF_USESHOWWINDOW;
        si.wShowWindow = SW_HIDE;
        PROCESS_INFORMATION pi = {};
        const BOOL spawned =
            ::CreateProcessW(nullptr, cmd_buf.data(), nullptr, nullptr, FALSE,
                             CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi);
        DWORD node_exit = 0;
        if (spawned) {
            ::WaitForSingleObject(pi.hProcess, 30000);
            ::GetExitCodeProcess(pi.hProcess, &node_exit);
            ::CloseHandle(pi.hThread);
            ::CloseHandle(pi.hProcess);
        }
        std::string verdict;
        {
            std::ifstream in(dir / L"result.txt", std::ios::binary);
            if (in) {
                verdict.assign((std::istreambuf_iterator<char>(in)),
                               std::istreambuf_iterator<char>());
            }
        }
        if (verdict == "PASS") {
            TEST_CHECK(true,
                       "FIX-055: Node executed the worker gate maths (constant-time, "
                       "enforced-only-when-bound, unbound warning, daily cap)");
        } else if (spawned) {
            std::cout << "[NOTE] FIX-055 Node probe failed: exit=" << node_exit
                      << " verdict=\"" << verdict << "\"" << std::endl;
            TEST_CHECK(false,
                       "FIX-055: Node executed the worker gate maths and reported failure");
        } else {
            std::cout << "[NOTE] FIX-055 Node probe skipped: node unavailable (grep pins hold)"
                      << std::endl;
        }
        fs::remove_all(dir, ec);
    }

    // ---- FIX-060: hub decoration RTL mirror math + source pins -------------
    {
        // Pure rect flip inside a span.
        const RECT card{10, 20, 210, 60};
        const RECT mirrored = sh::HubMirrorRectInSpan(card, 0, 300);
        TEST_CHECK(mirrored.left == 90 && mirrored.right == 290 &&
                       mirrored.top == 20 && mirrored.bottom == 60,
                   "FIX-060: HubMirrorRectInSpan reflects x inside the span");
        TEST_CHECK(sh::HubMirrorXInSpan(40, 0, 300) == 260,
                   "FIX-060: HubMirrorXInSpan reflects a leading-edge x to the trailing edge");
        // A symmetric span mirrors onto itself.
        const RECT sym = sh::HubMirrorRectInSpan(card, card.left, card.right);
        TEST_CHECK(sym.left == card.left && sym.right == card.right,
                   "FIX-060: a rect symmetric about its own span is unchanged");
        // LTR locale predicate is false under the default English locale.
        const UiLocale saved = I18n::GetCurrentLocale();
        I18n::SetLocale(UiLocale::English);
        TEST_CHECK(!sh::HubDecorationsRtl(),
                   "FIX-060: the RTL seam is false under an LTR UI locale");
        I18n::SetLocale(UiLocale::Arabic);
        TEST_CHECK(sh::HubDecorationsRtl(),
                   "FIX-060: the RTL seam is true under Arabic");
        I18n::SetLocale(saved);

        std::string hub_cpp =
            phase2_config_test::ReadSource(L"src\\ui\\settings_hub_window.cpp");
        // 270101 W1R Wave E2-H: the RTL mirror pins target the paint module
        // that moved to settings_hub_paint.cpp; append it to the hub reader.
        const std::string hub_paint_src =
            phase2_config_test::ReadSource(L"src\\ui\\settings_hub_paint.cpp");
        TEST_CHECK(!hub_paint_src.empty(),
                   "270101 E2-H: settings_hub_paint.cpp resolves for the RTL pins");
        hub_cpp += hub_paint_src;
        TEST_CHECK(!hub_cpp.empty() &&
                       hub_cpp.find("HubMirrorRectInSpan(chip, rc.left, rc.right)") !=
                           std::string::npos &&
                       hub_cpp.find("HubMirrorRectInSpan(pill_ltr, card.left, card.right)") !=
                           std::string::npos &&
                       hub_cpp.find("HubMirrorXInSpan(cx_ltr, static_cast<int>(heart.left)") !=
                           std::string::npos,
                   "FIX-060: swatch rail, status pill and dirty dot mirror under RTL");
        TEST_CHECK(hub_cpp.find("HubDecorationsRtl()") != std::string::npos &&
                       hub_cpp.find("HubMirrorXInSpan(static_cast<int>(host.left)") !=
                           std::string::npos &&
                       hub_cpp.find("draw_left = rtl_decor ?") != std::string::npos,
                   "FIX-060: the footer separator and the lock badge mirror too");
    }

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] 261231_P2 config/i18n/account/diag/telemetry/hub-RTL passed."
                  << std::endl;
    } else {
        std::cout << "[FAIL] 261231_P2 config/i18n/account/diag/telemetry/hub-RTL: "
                  << (g_failed_count - failures_before) << " check(s) failed." << std::endl;
    }
}
