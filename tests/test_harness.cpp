// ===========================================================================
// Wave-C (270101) modular test harness implementation. See test_harness.hpp.
// ===========================================================================
#include "test_harness.hpp"

int g_test_count = 0;
int g_failed_count = 0;

std::string NormalizeRunnerTagText(const std::string& in) {
    std::string out;
    out.reserve(in.size());
    bool last_space = true;
    for (char ch : in) {
        unsigned char c = static_cast<unsigned char>(ch);
        if (c >= 'A' && c <= 'Z') c = static_cast<unsigned char>(c - 'A' + 'a');
        if (c == '-' || c == '_' || c == ' ' || c == '\t') {
            if (!last_space) {
                out.push_back(' ');
                last_space = true;
            }
            continue;
        }
        out.push_back(static_cast<char>(c));
        last_space = false;
    }
    while (!out.empty() && out.back() == ' ') out.pop_back();
    return out;
}

const char* RunnerTagForCall(const std::string& call_name) {
    const std::size_t sep = call_name.rfind("::");
    const std::string bare =
        (sep == std::string::npos) ? call_name : call_name.substr(sep + 2);
    for (const RunnerSuiteTag& row : kRunnerSuiteTags) {
        if (bare == row.suite) return row.tag;
    }
    return nullptr;
}

bool ParseRunnerFilterArg(const std::wstring& arg, std::wstring* tag_out,
                                 bool* known_out) {
    std::wstring t = arg;
    if (t.size() >= 2 && t.front() == L'[' && t.back() == L']') {
        t = t.substr(1, t.size() - 2);
    } else if (t.size() >= 6 && t.compare(0, 6, L"--tag=") == 0) {
        t = t.substr(6);
    } else {
        return false;
    }
    const std::string norm = NormalizeRunnerTagText(emebalachat::ToUtf8(t));
    bool known = false;
    for (const RunnerSuiteTag& row : kRunnerSuiteTags) {
        if (norm == NormalizeRunnerTagText(row.tag)) {
            known = true;
            break;
        }
    }
    if (tag_out) *tag_out = t;
    if (known_out) *known_out = known;
    return true;
}

bool RunnerShouldRunSuite(const char* call_name) {
    if (g_runner_filters.empty()) return true;
    const char* tag = RunnerTagForCall((call_name != nullptr) ? call_name : "");
    bool run = false;
    if (tag != nullptr) {
        const std::string have = NormalizeRunnerTagText(tag);
        for (const std::wstring& f : g_runner_filters) {
            if (NormalizeRunnerTagText(emebalachat::ToUtf8(f)) == have) {
                run = true;
                break;
            }
        }
    }
    if (run) {
        ++g_runner_ran_suites;
    } else {
        ++g_runner_skipped_suites;
    }
    return run;
}

std::wstring TestCapturePath(const wchar_t* rel) {
    std::wstring out = L"test_out/270101_frames/";
    out += (rel != nullptr) ? rel : L"";
    return out;
}

std::filesystem::path TestCaptureDirOf(const wchar_t* rel) {
    return std::filesystem::path(TestCapturePath(rel)).parent_path();
}

void EnsureTestCaptureDir(const wchar_t* rel) {
    std::error_code ec;
    std::filesystem::create_directories(TestCaptureDirOf(rel), ec);
}

int AuthoredUiLocaleCount() {
    int authored = 0;
    for (const LocaleMapping& mapping : GetLocaleMappings()) {
        if (mapping.authored) ++authored;
    }
    return authored;
}


// L1 portability helper (moved from the monolith runner).
// L1 portability helper: resolve a repo-relative fixture (e.g. "assets\\logo.svg").
// 261209_0001 R-06: the real mechanisms, in resolution order - the `__FILE__`
// source root (this runner's own chat checkout, validated by the chat-unique
// anchor below) FIRST, then the engine-parent base for nested-engine layouts
// (EMEBALA_ENGINE_REPO_DIR's parent plus the engine root itself), then the
// exe-directory and CWD-relative probes up to 2 levels up, mirroring
// FindLogoPath() in src/ui/asset_loader.cpp. Returns empty when not found.
// Never hardcode personal absolute paths in tests again.
std::filesystem::path ResolveRepoFile(const std::wstring& rel) {
    std::vector<std::filesystem::path> bases;
    std::error_code source_ec;
    const std::filesystem::path source_root =
        std::filesystem::canonical(
            std::filesystem::path(__FILE__).parent_path().parent_path(), source_ec);
    // 261209_0001 R-06: anchor the derived root on the CHAT-UNIQUE
    // config.example.json. A CMakeLists.txt anchor is ambiguous - the engine
    // root carries one too, so a CWD-relative __FILE__ derivation could select
    // the engine root as the chat base (nested-engine layouts).
    if (!source_ec && std::filesystem::exists(source_root / L"config.example.json")) {
        bases.push_back(source_root);
    }
#ifdef EMEBALA_ENGINE_REPO_DIR
    bases.emplace_back(std::filesystem::path(EMEBALA_ENGINE_REPO_DIR).parent_path());
    bases.emplace_back(std::filesystem::path(EMEBALA_ENGINE_REPO_DIR));
#endif

    wchar_t exe_path[MAX_PATH] = {0};
    if (::GetModuleFileNameW(nullptr, exe_path, MAX_PATH) > 0) {
        std::filesystem::path dir = std::filesystem::path(exe_path).parent_path();
        bases.push_back(dir);
        bases.push_back(dir / L"..");
        bases.push_back(dir / L".." / L"..");
    }

    std::error_code ec;
    std::filesystem::path cwd = std::filesystem::current_path(ec);
    if (!ec) {
        bases.push_back(cwd);
        bases.push_back(cwd / L"..");
        bases.push_back(cwd / L".." / L"..");
    }

    // 261111_0001 U7 (v0.10.7 engine split) + 261209_0001 R-06: the engine
    // sources moved to the shared engine repo. EMEBALA_ENGINE_REPO_DIR
    // (compiled from the CMake EMEBALA_ENGINE_DIR cache var, normalized to
    // forward slashes) supplies the engine-parent base above - the chat root
    // for a nested-engine layout, the sibling parent otherwise - plus the
    // engine root itself, so the engine-source pins keep their historical
    // L"src\\..." paths. The chat source root is pushed FIRST via the `__FILE__`
    // mechanism named at the top of this helper; no CWD claim is load-bearing.

    for (const auto& base : bases) {
        std::error_code fec;
        std::filesystem::path cand = base / rel;
        if (std::filesystem::exists(cand, fec)) {
            return cand;
        }
    }
    return {};
}

// Repo source reader (moved from the monolith runner's anonymous namespace).
bool ReadRepoSrc(const wchar_t* rel, std::string& out) {
    const std::filesystem::path p = ResolveRepoFile(rel);
    if (p.empty()) {
        return false;
    }
    std::ifstream in(p, std::ios::binary);
    if (!in) {
        return false;
    }
    out.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    return !out.empty();
}

// ---------------------------------------------------------------------------
// 261226_0001 (v0.10.14): hidden-desktop runner wrapper (AGENTS.md §10 zero
// screen intrusion). The ENTIRE suite process - every thread, window, tray
// icon, hook, clipboard owner - runs on a dedicated desktop that is never
// made the input desktop, so nothing the suite creates can surface on the
// user's screen regardless of what any individual suite does. Mirrors the
// proven re-exec pattern in tools/check_installer_display_text.py:
//   - the parent stays on the interactive desktop and creates a private
//     desktop (CreateDesktopW; DESKTOP_READOBJECTS|DESKTOP_CREATEWINDOW|
//     DESKTOP_ENUMERATE|DESKTOP_WRITEOBJECTS = 0x00C3; DESKTOP_SWITCHDESKTOP
//     deliberately absent so the desktop can never become the input desktop);
//   - CreateProcessW re-execs THIS binary onto it via STARTUPINFOW.lpDesktop
//     (lpDesktop, not SetThreadDesktop: SetThreadDesktop fails on any thread
//     that owns windows and a fresh thread cannot inherit a desktop - a fresh
//     PROCESS receives the named desktop for every thread it will ever
//     create, before it creates anything);
//   - the parent waits for the child, relays its exact exit code (watchdog
//     exit 3 included) and closes the desktop.
// Wave-C (270101) parallel-ctest isolation: the desktop name is unique per
// parent process (`emebala-tests-<pid>`), so concurrent test executables
// each get their own private desktop instead of sharing one.
// The child is identified by the marker argument
// `--on-emebala-test-desktop emebala-tests-<parent pid>`. Kill-switch
// EMEBALA_TEST_HEADLESS=0 skips the wrapper and runs inline (legacy
// interactive-desktop behavior; also honored under ctest). Fallbacks, printed
// as WARNING on stderr and then running inline: CreateDesktopW failure,
// uninheritable stdout, CreateProcessW failure. The child inherits the
// parent's environment block (EMEBALA_TEST_WATCHDOG_SEC flows through
// untouched) and its standard handles (inheritable duplicates), so console
// output streams live and no buffering is added between parent and child.
namespace emebala_hidden_desktop {

std::wstring DesktopNameForProcess(DWORD pid) {
    return std::wstring(kDesktopNamePrefix) + std::to_wstring(pid);
}

// DESKTOP_READOBJECTS | DESKTOP_CREATEWINDOW | DESKTOP_ENUMERATE |
// DESKTOP_WRITEOBJECTS. No DESKTOP_SWITCHDESKTOP: the desktop is never made
// the input desktop.
constexpr DWORD kEnvBufChars = 64;

// Name of `desktop` (default: the calling thread's desktop) via
// GetUserObjectInformationW(UOI_NAME); empty on failure.
std::wstring QueryDesktopName(HDESK desktop) {
    const HDESK desk = desktop ? desktop : ::GetThreadDesktop(::GetCurrentThreadId());
    if (!desk) return {};
    DWORD needed = 0;
    ::GetUserObjectInformationW(desk, UOI_NAME, nullptr, 0, &needed);
    if (needed == 0) return {};
    std::wstring name(needed / sizeof(wchar_t), L'\0');
    if (!::GetUserObjectInformationW(desk, UOI_NAME, name.data(), needed, &needed)) {
        return {};
    }
    while (!name.empty() && name.back() == L'\0') name.pop_back();
    return name;
}

// Case-insensitive exact environment-variable match (GetEnvironmentVariableW).
bool EnvEquals(const wchar_t* name, const wchar_t* want) {
    wchar_t value[kEnvBufChars] = {0};
    const DWORD n = ::GetEnvironmentVariableW(name, value, kEnvBufChars);
    if (n == 0 || n >= kEnvBufChars) return false;
    return ::CompareStringOrdinal(value, -1, want, -1, TRUE) == CSTR_EQUAL;
}

// One argument quoted for CommandLineToArgvW's parser (spaces, tabs, quotes,
// trailing backslashes), so ctest tag arguments and paths survive verbatim.
std::wstring QuoteArg(const std::wstring& arg) {
    if (arg.empty()) return L"\"\"";
    if (arg.find_first_of(L" \t\n\v\"") == std::wstring::npos) return arg;
    std::wstring out;
    out.push_back(L'"');
    for (auto it = arg.begin();; ++it) {
        std::size_t backslashes = 0;
        while (it != arg.end() && *it == L'\\') {
            ++it;
            ++backslashes;
        }
        if (it == arg.end()) {
            out.append(backslashes * 2, L'\\');
            break;
        }
        if (*it == L'"') {
            out.append(backslashes * 2 + 1, L'\\');
        } else {
            out.append(backslashes, L'\\');
        }
        out.push_back(*it);
    }
    out.push_back(L'"');
    return out;
}

std::wstring SelfExePath() {
    std::wstring buf(MAX_PATH, L'\0');
    for (;;) {
        const DWORD n =
            ::GetModuleFileNameW(nullptr, buf.data(), static_cast<DWORD>(buf.size()));
        if (n == 0) return {};
        if (n < buf.size()) {
            buf.resize(n);
            return buf;
        }
        buf.resize(buf.size() * 2);
    }
}

// Duplicate `handle` as inheritable: STARTF_USESTDHANDLES forwards only
// INHERITABLE handles (at the same value), and our own std handles are not
// guaranteed to be inheritable (a redirected pipe from ctest or bash is not).
// Null on failure or for a null/INVALID handle.
HANDLE DuplicateInheritable(HANDLE handle) {
    if (handle == nullptr || handle == INVALID_HANDLE_VALUE) return nullptr;
    HANDLE dup = nullptr;
    if (!::DuplicateHandle(::GetCurrentProcess(), handle, ::GetCurrentProcess(), &dup, 0,
                           TRUE, DUPLICATE_SAME_ACCESS)) {
        return nullptr;
    }
    return dup;
}

// Spawn THIS binary on `desktop` (nullptr = inherit the caller's desktop) with
// `args` after argv[0]; wait; return the child's exit code, or -1 when the
// spawn failed (*detail carries the reason). The child's std handles are
// inheritable duplicates of ours (stdout required - without it the child's
// verdict would be lost), the environment block is inherited untouched
// (EMEBALA_TEST_WATCHDOG_SEC and friends flow through), and bInheritHandles
// is TRUE.
int SpawnSelfAndWait(const wchar_t* desktop, const std::vector<std::wstring>& args,
                     std::wstring* detail) {
    const std::wstring exe = SelfExePath();
    if (exe.empty()) {
        if (detail) *detail = L"GetModuleFileNameW failed";
        return -1;
    }
    std::wstring cmd = QuoteArg(exe);
    for (const auto& a : args) {
        cmd.push_back(L' ');
        cmd += QuoteArg(a);
    }
    HANDLE child_in = DuplicateInheritable(::GetStdHandle(STD_INPUT_HANDLE));
    HANDLE child_out = DuplicateInheritable(::GetStdHandle(STD_OUTPUT_HANDLE));
    HANDLE child_err = DuplicateInheritable(::GetStdHandle(STD_ERROR_HANDLE));
    const auto close_dups = [&] {
        if (child_in) ::CloseHandle(child_in);
        if (child_out) ::CloseHandle(child_out);
        if (child_err && child_err != child_out) ::CloseHandle(child_err);
    };
    if (!child_out) {
        close_dups();
        if (detail) *detail = L"stdout is not an inheritable handle";
        return -1;
    }
    if (!child_err) child_err = child_out;  // shared duplicate value, closed once

    STARTUPINFOW si{};
    si.cb = sizeof(si);
    si.lpDesktop = const_cast<LPWSTR>(desktop);
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdInput = child_in;
    si.hStdOutput = child_out;
    si.hStdError = child_err;
    PROCESS_INFORMATION pi{};
    std::vector<wchar_t> mutable_cmd(cmd.begin(), cmd.end());
    mutable_cmd.push_back(L'\0');
    const BOOL spawned = ::CreateProcessW(exe.c_str(), mutable_cmd.data(), nullptr, nullptr, TRUE, 0,
                                          nullptr, nullptr, &si, &pi);
    const DWORD spawn_err = spawned ? 0 : ::GetLastError();
    close_dups();
    if (!spawned) {
        if (detail) {
            *detail = L"CreateProcessW failed, GetLastError=" + std::to_wstring(spawn_err);
        }
        return -1;
    }
    const DWORD waited = ::WaitForSingleObject(pi.hProcess, INFINITE);
    DWORD exit_code = 1;
    const BOOL got_code =
        (waited == WAIT_OBJECT_0) && ::GetExitCodeProcess(pi.hProcess, &exit_code);
    const DWORD code_err = got_code ? 0 : ::GetLastError();
    ::CloseHandle(pi.hThread);
    ::CloseHandle(pi.hProcess);
    if (!got_code) {
        if (detail) {
            *detail = L"wait/GetExitCodeProcess failed, GetLastError=" +
                      std::to_wstring(code_err);
        }
        return 1;
    }
    return static_cast<int>(exit_code);
}

// Prologue helper called at the top of main(). Returns true when the wrapper
// handled this process: either the behavioral probe helper wrote its report
// and exited 0, or the parent waited for the hidden-desktop child (*exit_code
// carries the relayed code). Returns false to keep running inline in this
// process (already the re-exec'd child, kill-switch inline, or a fallback
// after a WARNING).
bool MaybeReexecOnHiddenDesktop(int* exit_code) {
    int argc = 0;
    LPWSTR* raw_argv = ::CommandLineToArgvW(::GetCommandLineW(), &argc);
    std::vector<std::wstring> args;
    if (raw_argv) {
        for (int i = 1; i < argc; ++i) args.emplace_back(raw_argv[i]);
        ::LocalFree(raw_argv);
    }

    // Behavioral probe helper (`--emebala-desktop-probe <outfile>`): report
    // the calling thread's desktop name and exit. The pin test spawns this
    // child WITH the marker argument to prove a re-exec'd child lands on a
    // non-default desktop. Handled before the wrapper so it never recurses.
    for (std::size_t i = 0; i < args.size(); ++i) {
        if (args[i] != kProbeSwitch) continue;
        const std::string utf8 = emebalachat::ToUtf8(QueryDesktopName());
        if (i + 1 < args.size()) {
            std::ofstream out(std::filesystem::path(args[i + 1]),
                              std::ios::binary | std::ios::trunc);
            out << utf8;
        }
        std::cout << "[DESKTOP_PROBE] " << utf8 << std::endl;
        *exit_code = 0;
        return true;
    }

    // Re-exec'd child: born WITH lpDesktop=<parent's per-process desktop
    // name>, so every thread already lives on the hidden desktop; run the
    // suite exactly as today (the child never creates or re-creates it).
    for (const auto& a : args) {
        if (a == kMarkerSwitch) {
            std::cout << "[NOTE] hidden-desktop runner: suite running on desktop \""
                      << emebalachat::ToUtf8(QueryDesktopName()) << "\"" << std::endl;
            return false;
        }
    }

    // Kill-switch: EMEBALA_TEST_HEADLESS=0 runs inline (legacy behavior).
    if (EnvEquals(kKillSwitchEnv, L"0")) {
        std::cout << "[NOTE] EMEBALA_TEST_HEADLESS=0: hidden-desktop wrapper skipped "
                     "(inline run on desktop \""
                  << emebalachat::ToUtf8(QueryDesktopName()) << "\")" << std::endl;
        return false;
    }

    // Parent stays on the interactive desktop: create the per-process hidden
    // desktop, re-exec ourselves onto it, wait, relay the exit code;
    // CloseDesktop either way.
    const std::wstring desktop_name = DesktopNameForProcess(::GetCurrentProcessId());
    const HDESK hdesk =
        ::CreateDesktopW(desktop_name.c_str(), nullptr, nullptr, 0, kDesktopAccess, nullptr);
    if (!hdesk) {
        const DWORD err = ::GetLastError();
        std::cerr << "WARNING: CreateDesktopW(\"" << emebalachat::ToUtf8(desktop_name)
                  << "\") failed (GetLastError=" << err
                  << "); falling back to the interactive desktop - the suite runs inline."
                  << std::endl;
        return false;
    }
    std::cout << "[NOTE] hidden-desktop runner: re-exec onto desktop \""
              << emebalachat::ToUtf8(desktop_name)
              << "\" (parent waits on the interactive desktop)" << std::endl;
    std::vector<std::wstring> child_args = args;
    child_args.emplace_back(kMarkerSwitch);
    child_args.emplace_back(desktop_name);
    std::wstring detail;
    const int child_code = SpawnSelfAndWait(desktop_name.c_str(), child_args, &detail);
    ::CloseDesktop(hdesk);
    if (child_code < 0) {
        std::cerr << "WARNING: re-exec onto hidden desktop \""
                  << emebalachat::ToUtf8(desktop_name) << "\" failed ("
                  << emebalachat::ToUtf8(detail)
                  << "); falling back to the interactive desktop - the suite runs inline."
                  << std::endl;
        return false;
    }
    *exit_code = child_code;
    return true;
}

}  // namespace emebala_hidden_desktop

// ---- domain runner prologue / epilogue -------------------------------------
namespace emebala_test {

void PrintTestBanner(const char* title) {
    std::cout << "========================================" << std::endl;
    std::cout << "  " << title << std::endl;
    std::cout << "========================================" << std::endl;
}

bool RunnerPrologue(const char* banner_title, bool (*early_helper)(int*),
                    int* exit_code) {
    if (exit_code != nullptr) *exit_code = 0;
    // Repository CWD (mirrors the monolith runner's first step).
    {
        int argc = 0;
        LPWSTR* argv = ::CommandLineToArgvW(::GetCommandLineW(), &argc);
        if (argv) {
            const std::filesystem::path repo =
                ResolveRepoFile(L"CMakeLists.txt").parent_path();
            if (!repo.empty()) {
                std::error_code chdir_ec;
                std::filesystem::current_path(repo, chdir_ec);
                if (chdir_ec) {
                    std::cout << "[WARN] repository CWD unavailable: "
                              << chdir_ec.message() << std::endl;
                }
            }
            ::LocalFree(argv);
        }
    }
    // Optional process-helper switch (e.g. the registry-lock append helper).
    if (early_helper != nullptr && early_helper(exit_code)) return false;
    // CTest [tag] filter parse (before the hidden-desktop re-exec).
    {
        int tag_argc = 0;
        LPWSTR* tag_argv = ::CommandLineToArgvW(::GetCommandLineW(), &tag_argc);
        if (tag_argv) {
            for (int i = 1; i < tag_argc; ++i) {
                const std::wstring arg(tag_argv[i]);
                std::wstring tag;
                bool known = false;
                if (!ParseRunnerFilterArg(arg, &tag, &known)) continue;
                if (!known) {
                    std::cerr << "ERROR: unknown test tag \"" << emebalachat::ToUtf8(arg)
                              << "\" (expected [translate-pool], [vram-gate] or "
                                 "[installer])"
                              << std::endl;
                    ::LocalFree(tag_argv);
                    *exit_code = 4;
                    return false;
                }
                g_runner_filters.push_back(tag);
            }
            ::LocalFree(tag_argv);
        }
    }
    // Hidden-desktop wrapper (zero screen intrusion, AGENTS.md).
    {
        int hidden_exit_code = 0;
        if (emebala_hidden_desktop::MaybeReexecOnHiddenDesktop(&hidden_exit_code)) {
            *exit_code = hidden_exit_code;
            return false;
        }
    }
    // Announce the active tag filter once, in the process that runs the suites.
    if (!g_runner_filters.empty()) {
        std::cout << "[NOTE] tag filter active:";
        for (const std::wstring& f : g_runner_filters) {
            std::cout << " [" << emebalachat::ToUtf8(f) << "]";
        }
        std::cout << std::endl;
    }
    // OPT-IN outer watchdog (261209_0001 T5 hang fix).
    {
        std::size_t wd_len = 0;
        if (_wgetenv_s(&wd_len, nullptr, 0, L"EMEBALA_TEST_WATCHDOG_SEC") == 0 &&
            wd_len > 1) {
            std::wstring wd_val(wd_len, L'\0');
            _wgetenv_s(&wd_len, &wd_val[0], wd_len, L"EMEBALA_TEST_WATCHDOG_SEC");
            while (!wd_val.empty() && wd_val.back() == L'\0') wd_val.pop_back();
            const long wd_sec = std::wcstol(wd_val.c_str(), nullptr, 10);
            if (wd_sec > 0) {
                std::thread([wd_sec] {
                    std::this_thread::sleep_for(std::chrono::seconds(wd_sec));
                    std::fprintf(stderr,
                                 "WATCHDOG: %ld s budget exhausted - aborting the runner "
                                 "(exit 3)\n",
                                 wd_sec);
                    std::fflush(stderr);
                    ::TerminateProcess(::GetCurrentProcess(), 3);
                }).detach();
                std::cout << "[NOTE] runner watchdog armed: " << wd_sec << " s" << std::endl;
            }
        }
    }
    emebalachat::ui::EnsurePerMonitorV2ProcessDpiAwareness();
    ::CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    emebalachat::engine_host::SetPathsForTesting(
        nullptr, nullptr, L"\\\\?\\NONEXISTENT_EME_HOST\\engine.exe");
    emebalachat::engine_host::SetCommonModelPathForTesting(
        L"\\\\?\\NONEXISTENT_EME_HOST\\model.gguf");
    PublishBuiltinLanguageModel(BuiltinLanguageModel::Mt3);
    PrintTestBanner(banner_title);
    return true;
}

int RunnerEpilogue() {
    std::cout << "========================================" << std::endl;
    std::cout << "Total Checks: " << g_test_count << std::endl;
    std::cout << "Failures:     " << g_failed_count << std::endl;
    if (!g_runner_filters.empty()) {
        std::cout << "Tag filter:   " << g_runner_ran_suites << " suite(s) ran, "
                  << g_runner_skipped_suites << " skipped" << std::endl;
    }
    std::cout << "========================================" << std::endl;
    ::CoUninitialize();
    emebalachat::ShutdownSound();
    if (!g_runner_filters.empty() && g_runner_ran_suites == 0) {
        std::cerr << "ERROR: tag filter matched no suites (" << g_runner_skipped_suites
                  << " skipped) - check kRunnerSuiteTags" << std::endl;
        return 5;
    }
    if (g_failed_count == 0) {
        std::cout << ">>> ALL CORE TESTS PASSED SUCCESSFULLY! <<<" << std::endl;
        return 0;
    }
    std::cerr << ">>> TEST FAILURES DETECTED! <<<" << std::endl;
    return 1;
}

} // namespace emebala_test
