// ===========================================================================
// Wave-C (270101): runner meta pins moved out of the inline region of
// tests/run_tests.cpp. Hosted by the core domain executable (and still
// included by the full-runner tests/run_tests.cpp).
// ===========================================================================

// 261226_0001 (v0.10.14): the offscreen-show convention pin. No raw
// show-command ::ShowWindow call may remain anywhere under tests/ except
// tests/show_offscreen_helper.hpp - every test that must show a real window
// goes through ShowOffscreenForTest / ParkOffscreenForTest so the suite never
// flashes a window on the user's desktop (AGENTS.md Testing Strategy).
// SW_HIDE stays allowed; comment lines are skipped by the line rules below.
static void TestOffscreenShowConventionPin() {
    std::cout << "[RUN] Testing offscreen-show convention pin..." << std::endl;
    const int failures_before = g_failed_count;

    const std::filesystem::path tests_dir =
        ResolveRepoFile(L"tests\\run_tests.cpp").parent_path();
    TEST_CHECK(!tests_dir.empty() && std::filesystem::is_directory(tests_dir),
               "offscreen pin: the tests/ directory resolves");

    int violations = 0;
    int files_scanned = 0;
    if (!tests_dir.empty() && std::filesystem::is_directory(tests_dir)) {
        for (const auto& entry :
             std::filesystem::recursive_directory_iterator(tests_dir)) {
            if (!entry.is_regular_file()) continue;
            const std::string name = entry.path().filename().string();
            // The helper header owns the only allowed show-command call.
            if (name == "show_offscreen_helper.hpp") continue;
            const std::string ext = entry.path().extension().string();
            if (ext != ".inc" && ext != ".cpp" && ext != ".hpp") continue;
            std::ifstream in(entry.path(), std::ios::binary);
            if (!in) continue;
            ++files_scanned;
            std::string line;
            int line_no = 0;
            while (std::getline(in, line)) {
                ++line_no;
                if (!line.empty() && line.back() == '\r') line.pop_back();
                const size_t first = line.find_first_not_of(" \t");
                if (first == std::string::npos) continue;
                // Comment lines (// and block-comment continuations) carry
                // historical prose about show commands; they show nothing.
                if (line.compare(first, 2, "//") == 0 ||
                    line.compare(first, 2, "/*") == 0 || line[first] == '*') {
                    continue;
                }
                if (line.find("ShowWindow") == std::string::npos) continue;
                // "SW_SHOW" also matches SW_SHOWNA / SW_SHOWNOACTIVATE /
                // SW_SHOWDEFAULT substrings; SW_HIDE lines never match it.
                if (line.find("SW_SHOW") == std::string::npos) continue;
                ++violations;
                std::cerr << "[FAIL] offscreen pin: raw show-command window "
                             "show at "
                          << name << ":" << line_no << ": " << line << std::endl;
            }
        }
    }
    std::cout << "[NOTE] offscreen pin: " << files_scanned
              << " test source files scanned, " << violations
              << " raw show-command violation(s)" << std::endl;
    TEST_CHECK(violations == 0,
               "offscreen pin: no raw show-command ShowWindow outside "
               "tests/show_offscreen_helper.hpp (SW_HIDE stays allowed)");
    TEST_CHECK(files_scanned > 100,
               "offscreen pin: the scan actually walked the tests/ tree");

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] Offscreen-show convention pin passed." << std::endl;
    } else {
        std::cout << "[FAIL] Offscreen-show convention pin: "
                  << (g_failed_count - failures_before) << " check(s) failed."
                  << std::endl;
    }
}

// 261226_0001 (v0.10.14): the hidden-desktop runner wrapper pins. The wrapper
// (namespace emebala_hidden_desktop in tests/test_harness.cpp + the prologue
// call at the top of main()) re-execs the entire runner onto a dedicated
// non-visible per-process desktop "emebala-tests-<parent pid>" so no window,
// tray icon or hook the suite creates can ever reach the user's screen, and
// concurrent ctest executables never share one hidden desktop. The source pins
// keep every piece of that mechanism wired (CreateDesktopW, unique
// prefix+pid name, lpDesktop, marker arg, kill-switch, inherited handles,
// exit-code relay); the behavioral check spawns a child WITH the marker
// argument and asserts it reports the hidden desktop (never "Default") via
// GetThreadDesktop.
static void TestHiddenDesktopWrapperPins() {
    std::cout << "[RUN] Testing hidden-desktop runner wrapper pins..." << std::endl;
    const int failures_before = g_failed_count;
    namespace hd = emebala_hidden_desktop;

    // Wave-C (270101): the wrapper mechanism moved to the shared harness
    // (tests/test_harness.cpp + tests/test_harness.hpp); main()'s prologue call
    // and its ordering stay pinned on tests/run_tests.cpp.
    std::string runner_src;
    TEST_CHECK(ReadRepoSrc(L"tests\\run_tests.cpp", runner_src),
               "hidden-desktop pin: tests/run_tests.cpp resolves for the source pins");
    std::string harness_src;
    {
        std::string harness_hpp;
        std::string harness_cpp;
        TEST_CHECK(ReadRepoSrc(L"tests\\test_harness.hpp", harness_hpp) &&
                       ReadRepoSrc(L"tests\\test_harness.cpp", harness_cpp),
                   "hidden-desktop pin: tests/test_harness.{hpp,cpp} resolve for the source pins");
        harness_src = harness_hpp + "\n" + harness_cpp;
    }
    const std::string src = runner_src + "\n" + harness_src;
    const std::size_t main_pos = runner_src.find("int main() {");
    const std::size_t wrapper_call = runner_src.find("MaybeReexecOnHiddenDesktop(&hidden_exit_code)");
    const std::size_t dpi_pos =
        runner_src.find("emebalachat::ui::EnsurePerMonitorV2ProcessDpiAwareness();", main_pos);
    TEST_CHECK(main_pos != std::string::npos && wrapper_call != std::string::npos &&
                   wrapper_call > main_pos && dpi_pos != std::string::npos &&
                   wrapper_call < dpi_pos,
               "hidden-desktop pin: main() calls MaybeReexecOnHiddenDesktop BEFORE DPI/COM/watchdog setup");
    TEST_CHECK(
        src.find("::CreateDesktopW(desktop_name.c_str(), nullptr, nullptr, 0, kDesktopAccess, nullptr)") !=
            std::string::npos,
        "hidden-desktop pin: wrapper creates the dedicated desktop via CreateDesktopW");
    TEST_CHECK(
        src.find("constexpr wchar_t kDesktopNamePrefix[] = L\"emebala-tests-\";") !=
                std::string::npos &&
            src.find("std::wstring DesktopNameForProcess(DWORD pid) {") != std::string::npos &&
            src.find("return std::wstring(kDesktopNamePrefix) + std::to_wstring(pid);") !=
                std::string::npos &&
            src.find("DesktopNameForProcess(::GetCurrentProcessId())") != std::string::npos &&
            src.find("constexpr DWORD kDesktopAccess = 0x0001 | 0x0002 | 0x0040 | 0x0080;") !=
                std::string::npos,
        "hidden-desktop pin: per-process desktop name emebala-tests-<pid> (prefix + pid) + access mask 0x00C3 (no DESKTOP_SWITCHDESKTOP)");
    TEST_CHECK(
        src.find("constexpr wchar_t kMarkerSwitch[] = L\"--on-emebala-test-desktop\";") !=
            std::string::npos,
        "hidden-desktop pin: re-exec child marker --on-emebala-test-desktop is pinned");
    TEST_CHECK(
        src.find("constexpr wchar_t kKillSwitchEnv[] = L\"EMEBALA_TEST_HEADLESS\";") !=
                std::string::npos &&
            src.find("if (EnvEquals(kKillSwitchEnv, L\"0\")) {") != std::string::npos,
        "hidden-desktop pin: EMEBALA_TEST_HEADLESS=0 kill-switch is pinned");
    TEST_CHECK(
        src.find("si.lpDesktop = const_cast<LPWSTR>(desktop);") != std::string::npos &&
            src.find("si.dwFlags = STARTF_USESTDHANDLES;") != std::string::npos &&
            src.find("DuplicateHandle(::GetCurrentProcess(), handle, ::GetCurrentProcess(), &dup, 0,") !=
                std::string::npos,
        "hidden-desktop pin: child STARTUPINFOW carries lpDesktop + STARTF_USESTDHANDLES over inheritable duplicates");
    TEST_CHECK(
        src.find("::CreateProcessW(exe.c_str(), mutable_cmd.data(), nullptr, nullptr, TRUE, 0,") !=
            std::string::npos,
        "hidden-desktop pin: CreateProcessW bInheritHandles=TRUE");
    TEST_CHECK(
        src.find("::WaitForSingleObject(pi.hProcess, INFINITE)") != std::string::npos &&
            src.find("::GetExitCodeProcess(pi.hProcess, &exit_code)") != std::string::npos &&
            src.find("*exit_code = child_code;") != std::string::npos &&
            src.find("return hidden_exit_code;") != std::string::npos,
        "hidden-desktop pin: parent waits and relays the child's exact exit code");
    TEST_CHECK(
        src.find("child_args.emplace_back(kMarkerSwitch);") != std::string::npos &&
            src.find("child_args.emplace_back(desktop_name);") != std::string::npos &&
            src.find("SpawnSelfAndWait(desktop_name.c_str(), child_args, &detail)") !=
                std::string::npos,
        "hidden-desktop pin: parent appends the marker + per-process desktop name after the original args");

    // Behavioral: a child spawned WITH the marker reports a non-default
    // desktop. On the hidden-desktop path the suite process itself is already
    // on its parent's per-process desktop (emebala-tests-<parent pid>) and the
    // child inherits it (lpDesktop null); on the inline kill-switch path
    // (EMEBALA_TEST_HEADLESS=0) the pin creates a throwaway desktop and passes
    // it via lpDesktop so the mechanism stays proven both ways. Wave-C
    // (270101): the hidden desktop name is unique per parent process so
    // concurrent ctest executables never share one desktop; the re-exec'd
    // suite asserts the pinned prefix + decimal pid tail AND that the marker-
    // forwarded argument names exactly the desktop it is running on.
    auto is_per_process_desktop = [](const std::wstring& name) {
        const std::wstring prefix = hd::kDesktopNamePrefix;
        if (name.size() <= prefix.size() || name.compare(0, prefix.size(), prefix) != 0) {
            return false;
        }
        for (std::size_t i = prefix.size(); i < name.size(); ++i) {
            if (name[i] < L'0' || name[i] > L'9') return false;
        }
        return true;
    };
    auto arg_after_marker = [](const std::wstring& cl, const std::wstring& marker) {
        const std::size_t mp = cl.find(marker);
        if (mp == std::wstring::npos) return std::wstring();
        std::size_t p = mp + marker.size();
        while (p < cl.size() && cl[p] == L' ') ++p;
        std::size_t e = p;
        while (e < cl.size() && cl[e] != L' ') ++e;
        return cl.substr(p, e - p);
    };
    const std::wstring cmdline = ::GetCommandLineW();
    const std::wstring self_desktop = hd::QueryDesktopName();
    const bool is_reexec_child = cmdline.find(hd::kMarkerSwitch) != std::wstring::npos;
    if (is_reexec_child) {
        const std::wstring marked_desktop = arg_after_marker(cmdline, hd::kMarkerSwitch);
        TEST_CHECK(is_per_process_desktop(self_desktop) && self_desktop != L"Default" &&
                       marked_desktop == self_desktop,
                   "hidden-desktop pin: the re-exec'd suite process runs on the marker-forwarded per-process hidden emebala-tests-<pid> desktop");
    } else {
        std::cout << "[NOTE] hidden-desktop pin: inline run (kill-switch or fallback), current "
                     "desktop \""
                  << emebalachat::ToUtf8(self_desktop)
                  << "\"; probing a throwaway desktop" << std::endl;
    }

    std::wstring probe_desktop;
    HDESK probe_hdesk = nullptr;
    const wchar_t* probe_lpdesktop = nullptr;
    if (is_reexec_child && !self_desktop.empty()) {
        probe_desktop = self_desktop;  // inherit our hidden desktop
    } else {
        probe_desktop = L"emebala-tests-probe-" + std::to_wstring(::GetCurrentProcessId());
        probe_hdesk = ::CreateDesktopW(probe_desktop.c_str(), nullptr, nullptr, 0,
                                       hd::kDesktopAccess, nullptr);
        probe_lpdesktop = probe_desktop.c_str();
        TEST_CHECK(probe_hdesk != nullptr,
                   "hidden-desktop pin: throwaway probe desktop creates (inline path)");
    }
    if (!probe_desktop.empty() && (probe_lpdesktop == nullptr || probe_hdesk != nullptr)) {
        std::error_code tmp_ec;
        const std::filesystem::path report =
            std::filesystem::temp_directory_path(tmp_ec) /
            (L"emebala_desktop_probe_" + std::to_wstring(::GetCurrentProcessId()) + L".txt");
        TEST_CHECK(!report.empty() && !tmp_ec,
                   "hidden-desktop pin: temp directory resolves for the probe report");
        if (!report.empty()) {
            std::error_code ec;
            std::filesystem::remove(report, ec);
            const std::vector<std::wstring> probe_args = {
                hd::kMarkerSwitch, probe_desktop, hd::kProbeSwitch, report.wstring()};
            std::wstring detail;
            const int probe_rc = hd::SpawnSelfAndWait(probe_lpdesktop, probe_args, &detail);
            TEST_CHECK(probe_rc == 0,
                       "hidden-desktop pin: marker child probe exits 0 (desktop name reported)");
            std::string got;
            {
                std::ifstream in(report, std::ios::binary);
                if (in) {
                    std::ostringstream buf;
                    buf << in.rdbuf();
                    got = buf.str();
                }
            }
            const std::string want = emebalachat::ToUtf8(probe_desktop);
            TEST_CHECK(got == want && got != "Default",
                       "hidden-desktop pin: marker child reports the non-default hidden desktop "
                       "(GetThreadDesktop name)");
            std::cout << "[NOTE] hidden-desktop pin: marker child reported desktop \"" << got
                      << "\" (expected \"" << want << "\")" << std::endl;
            std::filesystem::remove(report, ec);
        }
    }
    if (probe_hdesk) ::CloseDesktop(probe_hdesk);

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] Hidden-desktop runner wrapper pins passed." << std::endl;
    } else {
        std::cout << "[FAIL] Hidden-desktop runner wrapper pins: "
                  << (g_failed_count - failures_before) << " check(s) failed." << std::endl;
    }
}

// 270101 FIX-075 (Finding 2): the CTest [tag] filter pin. Proves the tag
// registry is wired (every registered suite name exists as a `RUN_SUITE`
// call in main()'s registration region, the three CTest tags are registered),
// that tag parsing is case/dash/underscore tolerant, and — as the bogus-tag
// contract — that spawning THIS binary with an unknown [tag] exits non-zero
// (exit 4) with the loud stderr message before any suite runs. No filter ->
// full run (verified against a known tag being non-empty).
static void TestRunnerTagFilterPins() {
    std::cout << "[RUN] Testing CTest tag filter pins (FIX-075)..." << std::endl;
    const int failures_before = g_failed_count;

    // (1) The three CTest tags from CMakeLists.txt are registered.
    const char* ctest_tags[] = {"translate-pool", "vram-gate", "installer"};
    for (const char* want : ctest_tags) {
        bool found = false;
        for (const RunnerSuiteTag& row : kRunnerSuiteTags) {
            if (NormalizeRunnerTagText(row.tag) == NormalizeRunnerTagText(want)) {
                found = true;
                break;
            }
        }
        TEST_CHECK(found, "FIX-075: the CTest tag is registered in kRunnerSuiteTags");
    }

    // (2) Every registered suite name is called through RUN_SUITE in main()'s
    // registration region (the registry cannot drift away from the calls).
    std::string runner_src;
    const std::filesystem::path runner_path = ResolveRepoFile(L"tests\\run_tests.cpp");
    if (!runner_path.empty()) {
        std::ifstream in(runner_path, std::ios::binary);
        runner_src.assign((std::istreambuf_iterator<char>(in)),
                          std::istreambuf_iterator<char>());
    }
    TEST_CHECK(!runner_src.empty(), "FIX-075: tests/run_tests.cpp resolves for the tag pin");
    std::string harness_hdr;
    {
        const std::filesystem::path hdr_path = ResolveRepoFile(L"tests\\test_harness.hpp");
        if (!hdr_path.empty()) {
            std::ifstream hdr_in(hdr_path, std::ios::binary);
            harness_hdr.assign((std::istreambuf_iterator<char>(hdr_in)),
                               std::istreambuf_iterator<char>());
        }
    }
    if (!runner_src.empty()) {
        for (const RunnerSuiteTag& row : kRunnerSuiteTags) {
            const std::string needle =
                std::string("RUN_SUITE(\"") + row.suite + "\")";
            const bool direct = runner_src.find(needle) != std::string::npos;
            // Namespace-qualified rows: the RUN_SUITE carries the qualified
            // name while the registry stores the bare tail.
            bool qualified = false;
            if (!direct) {
                const std::string tail = std::string("::") + row.suite + "\")";
                qualified = runner_src.find(tail) != std::string::npos;
            }
            TEST_CHECK(direct || qualified,
                       "FIX-075: kRunnerSuiteTags row has a LIVE RUN_SUITE call in "
                       "main() (no orphan registry entry)");
        }
        // The source-pin surviving-marker: main() carries the filter parse and
        // the zero-match guard, and the RUN_SUITE macro is defined.
        TEST_CHECK(runner_src.find("#define RUN_SUITE(call_name)") != std::string::npos ||
                       harness_hdr.find("#define RUN_SUITE(call_name)") != std::string::npos,
                   "FIX-075: RUN_SUITE macro is defined");
        TEST_CHECK(runner_src.find("ParseRunnerFilterArg(arg, &tag, &known)") != std::string::npos &&
                       runner_src.find("return 4;") != std::string::npos,
                   "FIX-075: main() parses [tag] args and exits 4 on an unknown tag");
        TEST_CHECK(runner_src.find("g_runner_ran_suites == 0") != std::string::npos,
                   "FIX-075: a zero-suite tag filter fails loudly (exit 5 guard)");
    }

    // (3) Tag parsing: tolerant of case and dash/underscore/space spelling,
    // and an unknown bracketed token is reported as unknown (never silently
    // treated as "run everything").
    {
        std::wstring tag;
        bool known = true;
        TEST_CHECK(ParseRunnerFilterArg(L"[translate-pool]", &tag, &known) && known &&
                       emebalachat::ToUtf8(tag) == "translate-pool",
                   "FIX-075: [translate-pool] parses as a known tag");
        TEST_CHECK(ParseRunnerFilterArg(L"[Translate_Pool]", &tag, &known) && known,
                   "FIX-075: [Translate_Pool] is the same tag (case/underscore fold)");
        TEST_CHECK(ParseRunnerFilterArg(L"--tag=vram-gate", &tag, &known) && known,
                   "FIX-075: --tag=vram-gate parses as a known tag");
        TEST_CHECK(ParseRunnerFilterArg(L"[bogus-tag]", &tag, &known) && !known,
                   "FIX-075: [bogus-tag] parses as UNKNOWN (main() exits 4)");
        TEST_CHECK(!ParseRunnerFilterArg(L"--m109-append", &tag, &known),
                   "FIX-075: non-filter switches are not mistaken for tags");
    }

    // (4) Bogus-tag self-test: spawning the real binary with [definitely-not-
    // a-tag] exits non-zero (4) and says ERROR. The probe does NOT re-exec
    // the hidden desktop (the tag check runs before the wrapper), and the
    // child is waited on synchronously. If the spawn itself cannot happen
    // (stdout handle not inheritable), the pin still passes the source-side
    // checks above and notes the skip.
    {
        const std::wstring exe = emebala_hidden_desktop::SelfExePath();
        const bool have_exe = !exe.empty();
        std::wstring cmd = emebala_hidden_desktop::QuoteArg(exe) +
                           L" " + emebala_hidden_desktop::QuoteArg(L"[definitely-not-a-tag]");
        std::vector<wchar_t> mutable_cmd(cmd.begin(), cmd.end());
        mutable_cmd.push_back(L'\0');
        STARTUPINFOW si{};
        si.cb = sizeof(si);
        PROCESS_INFORMATION pi{};
        const BOOL spawned = have_exe &&
            ::CreateProcessW(exe.c_str(), mutable_cmd.data(), nullptr, nullptr, FALSE,
                             CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi);
        if (!spawned) {
            std::cout << "[NOTE] FIX-075: bogus-tag spawn unavailable in this context; "
                         "behavioral check skipped (source-side pin above stands)"
                      << std::endl;
        } else {
            const DWORD waited = ::WaitForSingleObject(pi.hProcess, 30000);
            DWORD code = 999;
            ::GetExitCodeProcess(pi.hProcess, &code);
            ::CloseHandle(pi.hThread);
            ::CloseHandle(pi.hProcess);
            TEST_CHECK(waited == WAIT_OBJECT_0 && code == 4,
                       "FIX-075 self-test: run_tests.exe [definitely-not-a-tag] fails "
                       "loudly with exit code 4 (unknown tag)");
        }
    }

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] CTest tag filter pins passed." << std::endl;
    } else {
        std::cout << "[FAIL] CTest tag filter pins: "
                  << (g_failed_count - failures_before) << " check(s) failed." << std::endl;
    }
}
