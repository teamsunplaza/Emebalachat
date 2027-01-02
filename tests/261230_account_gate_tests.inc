// ---------------------------------------------------------------------------
// 261230_account_gate_tests.inc — account differentiation (feature gate +
// account portal button)
//
//   (1) FeatureGate truth table (flag OFF -> open, flag ON + guest -> closed,
//       signed-in -> open) + KO/EN pins for the four new StringIds;
//   (2) source pins: bound-hotkey dispatch falls through when the gate is
//       closed, the Ctrl+Alt+T branch is AND-gated, the explain WM_HOTKEY
//       arm ignores a closed gate, the back-translate wrapper early-returns,
//       and the hub greys/preserves the back-translation row;
//   (3) portal client pins: kPathPortalLink, the exact-URL-prefix
//       open-redirect guard, and the behavioral 401 -> ONE refresh -> retry
//       sequence over the injected transport (open intercepted by the
//       portal-open test hook so no browser ever launches);
//   (4) hub runtime pins: portal button visible only while signed in, the
//       Reader notice never shown, the signed-out hint for flag-ON guests,
//       kIdBackTranslation disabled for guests, and the 96/99 count pins.
//
// Placement contract: run_tests.cpp registers these BETWEEN
// TestAccountHubTab4Visibility() and TestAccountManagerBehavioral() — the
// behavioral suite ends in AccountManager::Shutdown(), which latches
// stopping_ permanently, so every manager-driving test must run BEFORE it.
// The suite restores the singleton to (enabled, Guest) so the behavioral
// suite's own Start(true) seeding behaves exactly as it does today.
// ---------------------------------------------------------------------------

#include "account_constants.hpp"
#include "account_manager.hpp"
#include "account_store.hpp"
#include "auth_client.hpp"
#include "ui/settings_hub_window.hpp" // CreateSettingsHubForTest + tab ids
#include "ui/drag_icon.hpp" // 261230: live guest drag-bar layout

#include <commctrl.h> // TCM_SETCURSEL / TCN_SELCHANGE (hub tab walk)

#include <filesystem>
#include <string>

namespace account_gate_test_detail {

using namespace emebalachat::account;

std::string GateLoadSource(const wchar_t* rel) {
    std::string out;
    if (!ReadRepoSrc(rel, out)) return std::string{};
    return out;
}

} // namespace account_gate_test_detail

// (1) + (2) -----------------------------------------------------------------
void TestAccount261230FeatureGate() {
    std::cout << "[RUN] Testing 261230 feature gate (truth table + source pins)..."
              << std::endl;
    const int failures_before = g_failed_count;
    using account_auth_test_detail::FakeAuthTransport;
    using account_gate_test_detail::GateLoadSource;
    using emebalachat::I18n;
    using emebalachat::StringId;
    using emebalachat::UiLocale;
    using namespace emebalachat::account;

    // ---- source pins: the four gate sites ---------------------------------
    const std::string hook_src = GateLoadSource(L"src\\hook.cpp");
    TEST_CHECK(!hook_src.empty(), "261230 gate: hook.cpp resolves");
    if (!hook_src.empty()) {
        // Bound dispatch: the gate rewrites a matched action to None so the
        // keydown falls through exactly like an unmatched combo.
        TEST_CHECK(hook_src.find("resolved_action != HotkeyAction::None") !=
                           std::string::npos &&
                       hook_src.find("FeaturesGateOpen()") !=
                           std::string::npos,
                   "261230 gate: the bound-hotkey dispatch falls through "
                   "when the feature gate is closed");
        // Both gate CALL sites live in hook.cpp (bound rows + Ctrl+Alt+T
        // branch); the include comment must not count, so match `Gate()`.
        std::size_t gate_hits = 0;
        for (std::size_t p = hook_src.find("FeaturesGateOpen()");
             p != std::string::npos;
             p = hook_src.find("FeaturesGateOpen()", p + 1)) {
            ++gate_hits;
        }
        TEST_CHECK(gate_hits == 2,
                   "261230 gate: hook.cpp gates BOTH the bound-hotkey table "
                   "and the Ctrl+Alt+T selection branch (exactly 2 reads)");
        TEST_CHECK(hook_src.find(
                          "FeaturesGateOpen() &&\n            "
                          "s_instance->selection_replace_cb_") !=
                           std::string::npos ||
                       hook_src.find("FeaturesGateOpen() &&") !=
                           std::string::npos,
                   "261230 gate: the selection-translate branch AND-gates "
                   "FeaturesGateOpen next to IsActive()");
    }

    const std::string main_src = GateLoadSource(L"src\\main.cpp");
    TEST_CHECK(!main_src.empty(), "261230 gate: main.cpp resolves");
    // 270101 WAVE-D Phase 3: the WM_HOTKEY and account-state arms are
    // ControllerWndProc's now (src/app_controller.cpp).
    const std::string ctrl_src = GateLoadSource(L"src\\app_controller.cpp");
    if (!main_src.empty()) {
        std::size_t gate_hits = 0;
        for (std::size_t p = main_src.find("FeaturesGateOpen");
             p != std::string::npos;
             p = main_src.find("FeaturesGateOpen", p + 1)) {
            ++gate_hits;
        }
        TEST_CHECK(gate_hits >= 2,
                   "261230 gate: main.cpp gates the explain WM_HOTKEY arm "
                   "AND the back-translate callback wrapper");
        TEST_CHECK(ctrl_src.find(
                          "if (!account::AccountManager::Instance()"
                          ".FeaturesGateOpen())") !=
                           std::string::npos,
                   "261230 gate: the explain hotkey ignores the message "
                   "while the gate is closed");
        const std::size_t capture_submit = main_src.find("auto submit_explain_capture =");
        const std::size_t text_submit = main_src.find("auto submit_explain_text =");
        const std::size_t capture_gate =
            main_src.find("FeaturesGateOpen", capture_submit);
        const std::size_t text_gate = main_src.find("FeaturesGateOpen", text_submit);
        const std::size_t capture_worker =
            main_src.find("explain_worker.Submit(job);", capture_submit);
        const std::size_t text_worker =
            main_src.find("explain_worker.Submit(job);", text_submit);
        TEST_CHECK(capture_submit != std::string::npos &&
                       text_submit != std::string::npos &&
                       capture_submit < text_submit &&
                       capture_gate > capture_submit && capture_gate < capture_worker &&
                       text_gate > text_submit && text_gate < text_worker,
                   "261230 gate: BOTH Explain submit callbacks return on a closed "
                   "gate before the worker sees a job");
        const std::size_t tray_toggle =
            main_src.find("trayCallbacks.on_toggle_back_translate =");
        const std::size_t tray_gate = main_src.find("FeaturesGateOpen", tray_toggle);
        const std::size_t tray_flip =
            main_src.find("back_translation_enabled.store(", tray_toggle);
        TEST_CHECK(tray_toggle != std::string::npos && tray_gate > tray_toggle &&
                       tray_gate < tray_flip,
                   "261230 gate: the tray back-translation toggle is a no-op "
                   "while the gate is closed");
        // 270101 WAVE-D Phase 3: the wake-up arm is the controller TU's; the
        // three surface refreshes still run in main.cpp's locale-change body.
        TEST_CHECK(ctrl_src.find("kMsgAccountStateChanged") != std::string::npos &&
                       main_src.find("drag_icon.SetExplainAllowed(") != std::string::npos &&
                       main_src.find("tooltip.SetExplainEnabled(") != std::string::npos &&
                       main_src.find("tray.SetBackTranslationAllowed(") != std::string::npos,
                   "261230 gate: account state changes refresh the drag bar, "
                   "tooltip bulb and tray toggle surfaces");
        // The wrapper gate must sit INSIDE the registered callback, before
        // the job is submitted (position-checked so indentation drift in
        // either direction cannot silently unpin this).
        const std::size_t cb_pos =
            main_src.find("worker.SetBackTranslateCallback(");
        const std::size_t submit_pos =
            main_src.find("back_translate_worker.Submit(", cb_pos);
        const std::size_t gate_pos = main_src.find("FeaturesGateOpen", cb_pos);
        TEST_CHECK(cb_pos != std::string::npos &&
                       submit_pos != std::string::npos &&
                       gate_pos != std::string::npos && gate_pos < submit_pos,
                   "261230 gate: the back-translate wrapper early-returns "
                   "before any job submission");
    }

    const std::string tray_src = GateLoadSource(L"src\\ui\\tray.cpp");
    TEST_CHECK(tray_src.find("back_translation_allowed_ ? 0 : MF_GRAYED") !=
                       std::string::npos,
                   "261230 gate: the tray keeps the back-translation row "
                   "visible and greyed while the gate is closed");

    const std::string hub_src = GateLoadSource(L"src\\ui\\settings_hub_window.cpp");
    TEST_CHECK(!hub_src.empty(), "261230 gate: settings_hub_window.cpp resolves");
    if (!hub_src.empty()) {
        TEST_CHECK(hub_src.find("back_tx_gate_open") != std::string::npos,
                   "261230 gate: the Apply path preserves the back-"
                   "translation value while the checkbox is disabled "
                   "(badge_live pattern)");
        TEST_CHECK(hub_src.find("kIdBackTranslation)) {\n"
                                "        ::EnableWindow(c, emebalachat::account") !=
                           std::string::npos ||
                       hub_src.find("GetDlgItem(dlg, kIdBackTranslation))") !=
                           std::string::npos,
                   "261230 gate: RefreshLiveAccountSection enables the "
                   "back-translation row from FeaturesGateOpen");
        TEST_CHECK(hub_src.find("GetDlgItem(dlg, kIdExplainOnDrag)") !=
                           std::string::npos &&
                       hub_src.find("GetDlgItem(dlg, kIdHotkeyExplain)") !=
                           std::string::npos,
                   "261230 gate: the hub also greys Explain-on-drag and the "
                   "Explain hotkey row for guests");
        TEST_CHECK(hub_src.find("explain_on_drag_gate_open") != std::string::npos,
                   "261230 gate: Apply preserves the Explain-on-drag value "
                   "while its checkbox is disabled");
        // 270101 W1R-DEADCTL: the Reader notice row is REMOVED from the hub
        // (not merely hidden) - the portal button took its place in 261230.
        TEST_CHECK(hub_src.find("kIdAccountReaderNotice") == std::string::npos,
                   "270101 W1R: the dead Reader-notice control leaves no hub reference");
    }

    // ---- runtime truth table ----------------------------------------------
    AccountManager& mgr = AccountManager::Instance();
    SetWriteFailureForTest(false);

    // (a) flag OFF -> OPEN (auth-disabled builds stay fully usable).
    mgr.Start(false);
    TEST_CHECK(mgr.FeaturesGateOpen(),
               "261230 gate: flag OFF -> open (fail-open on availability)");

    // (b) flag ON + guest -> CLOSED.
    std::error_code ec;
    const std::filesystem::path base =
        std::filesystem::temp_directory_path() /
        ("emebala_gate_261230_" + std::to_string(::GetCurrentProcessId()));
    std::filesystem::create_directories(base, ec);
    const std::filesystem::path file = base / "account_session.json";
    mgr.SetStorePathForTest(file); // missing file -> Start stays Guest
    mgr.Start(true);
    TEST_CHECK(!mgr.GetSnapshot().signed_in && !mgr.FeaturesGateOpen(),
               "261230 gate: flag ON + guest -> closed");

    // (c) signed in -> OPEN (the shared supporter account rides this same
    // path — there is no client-side special case).
    SessionData seed;
    seed.token = std::string("jwt-gate");
    seed.refresh_token = std::string("rt-gate");
    seed.user.id = 1;
    seed.user.email = std::string("gate@emebala.test");
    seed.user.name = std::string("Gate");
    TEST_CHECK(WriteSession(file, seed), "261230 gate: the seed session writes");
    mgr.AdoptStoreForTest();
    TEST_CHECK(mgr.GetSnapshot().signed_in && mgr.FeaturesGateOpen(),
               "261230 gate: signed in -> open");

    // ---- restore: back to (enabled, Guest) for the following suites -------
    FakeAuthTransport restore_fake; // logout POST must stay zero-network
    mgr.SetTransportForTest(&restore_fake);
    mgr.RequestSignOut();
    for (int waited = 0; waited < 10000 && mgr.GetSnapshot().busy;
         waited += 10) {
        ::Sleep(10);
    }
    TEST_CHECK(!mgr.GetSnapshot().signed_in,
               "261230 gate: the restore sign-out returns the singleton to "
               "Guest");
    mgr.SetTransportForTest(nullptr);
    mgr.SetStorePathForTest(std::filesystem::path{});
    std::filesystem::remove_all(base, ec);

    // ---- the four new StringIds, authored KO + EN --------------------------
    const UiLocale before = I18n::GetCurrentLocale();
    I18n::SetLocale(UiLocale::Korean);
    TEST_CHECK(I18n::Get(StringId::AccountPortalBtn) == L"계정 관리 페이지…" &&
                   I18n::Get(StringId::AccountPortalOpenFailed) ==
                       L"계정 페이지를 열지 못했습니다. 잠시 후 다시 시도해 주세요." &&
                   I18n::Get(StringId::AccountSupporterTabHint).find(L"공용 지원 계정") !=
                       std::wstring::npos,
               "261230 gate: the three remaining new ids are authored in Korean");
    I18n::SetLocale(UiLocale::English);
    TEST_CHECK(I18n::Get(StringId::AccountPortalBtn) ==
                       L"Manage account page…" &&
                   I18n::Get(StringId::AccountPortalOpenFailed) ==
                       L"Could not open the account page. "
                       L"Please try again in a moment." &&
                   I18n::Get(StringId::AccountSupporterTabHint).find(
                       L"shared support account") != std::wstring::npos,
               "261230 gate: the three remaining new ids are authored in English");
    I18n::SetLocale(before);

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] 261230 feature gate completed." << std::endl;
    } else {
        std::cout << "[FAIL] 261230 feature gate: "
                  << (g_failed_count - failures_before)
                  << " check(s) failed." << std::endl;
    }
}

// (3) -----------------------------------------------------------------------
void TestAccount261230PortalFlow() {
    std::cout << "[RUN] Testing the 261230 account portal flow (zero network)..."
              << std::endl;
    const int failures_before = g_failed_count;
    using account_auth_test_detail::FakeAuthTransport;
    using account_auth_test_detail::Http;
    using account_gate_test_detail::GateLoadSource;
    using namespace emebalachat::account;

    // ---- constants + open-redirect guard (pure) ---------------------------
    TEST_CHECK(std::string(kPathPortalLink) == "/api/auth/portal-link",
               "261230 portal: the route constant is /api/auth/portal-link");
    TEST_CHECK(std::string(kPortalUrlPrefix) == "https://api.emebala.org/",
               "261230 portal: the URL prefix constant is the exact "
               "https://api.emebala.org/ form");
    TEST_CHECK(AccountManager::PortalUrlAllowed(
                       "https://api.emebala.org/account?token=abc"),
               "261230 portal: the production portal URL passes the guard");
    TEST_CHECK(!AccountManager::PortalUrlAllowed(
                       "https://evil.example/account?token=abc"),
               "261230 portal: an off-host URL is rejected");
    TEST_CHECK(!AccountManager::PortalUrlAllowed(
                       "http://api.emebala.org/account?token=abc"),
               "261230 portal: a downgraded http scheme is rejected");
    TEST_CHECK(!AccountManager::PortalUrlAllowed(
                       "https://api.emebala.org.evil.example/x"),
               "261230 portal: a look-alike host is rejected");
    TEST_CHECK(!AccountManager::PortalUrlAllowed("https://api.emebala.org"),
               "261230 portal: a bare origin without the slash+path is rejected");
    TEST_CHECK(!AccountManager::PortalUrlAllowed("javascript:alert(1)"),
               "261230 portal: a non-https scheme is rejected");

    // Source pin: the production open is ShellExecuteW from the worker, and
    // the URL-prefix guard runs BEFORE it.
    const std::string mgr_src = GateLoadSource(L"src\\account_manager.cpp");
    TEST_CHECK(!mgr_src.empty(), "261230 portal: account_manager.cpp resolves");
    if (!mgr_src.empty()) {
        const std::size_t guard_pos = mgr_src.find("PortalUrlAllowed(url8)");
        const std::size_t shell_pos = mgr_src.find("::ShellExecuteW(");
        TEST_CHECK(guard_pos != std::string::npos &&
                       shell_pos != std::string::npos && guard_pos < shell_pos,
                   "261230 portal: the prefix guard runs before ShellExecuteW");
        TEST_CHECK(mgr_src.find("DoRefresh(gen)") != std::string::npos &&
                       mgr_src.find("http=401 -> single refresh + retry") !=
                           std::string::npos,
                   "261230 portal: a 401 runs ONE DoRefresh + retry");
    }

    // ---- behavioral: 401 -> refresh -> retry, open intercepted -------------
    AccountManager& mgr = AccountManager::Instance();
    SetWriteFailureForTest(false);

    std::error_code ec;
    const std::filesystem::path base =
        std::filesystem::temp_directory_path() /
        ("emebala_portal_261230_" + std::to_string(::GetCurrentProcessId()));
    std::filesystem::create_directories(base, ec);
    const std::filesystem::path file = base / "account_session.json";

    FakeAuthTransport fake;
    mgr.SetTransportForTest(&fake);
    mgr.SetStorePathForTest(file); // missing file first: Start stays Guest
    mgr.Start(true);
    TEST_CHECK(!mgr.GetSnapshot().signed_in,
               "261230 portal: Start on a missing store leaves Guest");

    SessionData seed;
    seed.token = std::string("jwt-P");
    seed.refresh_token = std::string("rt-P");
    seed.user.id = 1;
    seed.user.email = std::string("portal@emebala.test");
    seed.user.name = std::string("Portal");
    TEST_CHECK(WriteSession(file, seed), "261230 portal: the seed session writes");
    mgr.AdoptStoreForTest();
    TEST_CHECK(mgr.GetSnapshot().signed_in,
               "261230 portal: AdoptStoreForTest establishes the session");

    // The open hook keeps the headless suite off the real browser.
    std::wstring opened_url;
    int open_calls = 0;
    mgr.SetPortalOpenHookForTest(
        [&opened_url, &open_calls](const std::wstring& url) {
            opened_url = url;
            ++open_calls;
            return true;
        });

    // Scripted hops: portal 401 -> refresh 200 (rotated pair) -> portal 200.
    fake.script.push_back(Http(401, R"({"error":"unauthorized","error_code":"AUTH_SESSION_EXPIRED"})"));
    fake.script.push_back(Http(200,
        R"({"user":{"id":1,"email":"portal@emebala.test","name":"P","avatar_url":null,"email_verified":1},"token":"jwt-Q","refresh_token":"rt-Q"})"));
    fake.script.push_back(Http(200, R"({"url":"https://api.emebala.org/account?token=zzz"})"));

    mgr.RequestAccountPortal();
    // Wait for the FINAL state, not just !busy: DoRefresh's intermediate
    // CompleteOp (last_op=Refresh) briefly latches busy=false before the
    // retry re-latches it, so `!busy && last_op == PortalLink` is the only
    // race-free settled condition.
    for (int waited = 0; waited < 15000; waited += 10) {
        const AccountSnapshot s = mgr.GetSnapshot();
        if (!s.busy && s.last_op == AccountOp::PortalLink) break;
        ::Sleep(10);
    }
    {
        const AccountSnapshot snap = mgr.GetSnapshot();
        TEST_CHECK(!snap.busy, "261230 portal: the op settles");
        TEST_CHECK(snap.last_op == AccountOp::PortalLink &&
                       snap.last_result == AccountOpResult::Ok,
                   "261230 portal: 401 -> ONE refresh -> retry ends Ok and "
                   "reports through last_op/last_result");
        TEST_CHECK(fake.calls.size() == 3 &&
                       fake.calls[0].path == "/api/auth/portal-link" &&
                       fake.calls[1].path == "/api/auth/refresh" &&
                       fake.calls[2].path == "/api/auth/portal-link",
                   "261230 portal: the call sequence is portal -> refresh -> "
                   "portal (exactly three hops)");
        TEST_CHECK(fake.calls[0].bearer == "jwt-P" &&
                       fake.calls[2].bearer == "jwt-Q",
                   "261230 portal: the retry carries the ROTATED bearer "
                   "from the refresh");
        TEST_CHECK(open_calls == 1 &&
                       opened_url ==
                           L"https://api.emebala.org/account?token=zzz",
                   "261230 portal: the validated URL is handed to the open "
                   "hook exactly once");
    }

    // ---- 2xx without a URL is a FAILURE, never a silent Ok -----------------
    mgr.RequestSignOut();
    for (int waited = 0; waited < 10000 && mgr.GetSnapshot().busy;
         waited += 10) {
        ::Sleep(10);
    }
    TEST_CHECK(WriteSession(file, seed),
               "261230 portal: the no-url probe re-seeds the session");
    mgr.AdoptStoreForTest();
    fake.script.push_back(Http(200, R"({})"));
    const int opens_before_empty = open_calls;
    mgr.RequestAccountPortal();
    for (int waited = 0; waited < 10000; waited += 10) {
        const AccountSnapshot s = mgr.GetSnapshot();
        if (!s.busy && s.last_op == AccountOp::PortalLink) break;
        ::Sleep(10);
    }
    {
        const AccountSnapshot snap = mgr.GetSnapshot();
        TEST_CHECK(!snap.busy && snap.last_op == AccountOp::PortalLink &&
                       snap.last_result == AccountOpResult::Generic &&
                       open_calls == opens_before_empty,
                   "261230 portal: a 2xx response without a URL reports "
                   "Generic failure and never opens a browser");
    }

    // ---- refusal: guest + flag ON is a pure no-op --------------------------
    mgr.RequestSignOut();
    for (int waited = 0; waited < 10000 && mgr.GetSnapshot().busy;
         waited += 10) {
        ::Sleep(10);
    }
    TEST_CHECK(!mgr.GetSnapshot().signed_in,
               "261230 portal: the restore sign-out returns to Guest");
    const std::size_t calls_after_signout = fake.calls.size();
    mgr.RequestAccountPortal();
    ::Sleep(50);
    {
        const AccountSnapshot snap = mgr.GetSnapshot();
        TEST_CHECK(!snap.busy && snap.last_op == AccountOp::SignOut &&
                       fake.calls.size() == calls_after_signout &&
                       open_calls == 1,
                   "261230 portal: RequestAccountPortal refuses (no-op) "
                   "while not signed in");
    }

    mgr.SetPortalOpenHookForTest(nullptr);
    mgr.SetTransportForTest(nullptr);
    mgr.SetStorePathForTest(std::filesystem::path{});
    std::filesystem::remove_all(base, ec);

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] 261230 account portal flow completed." << std::endl;
    } else {
        std::cout << "[FAIL] 261230 account portal flow: "
                  << (g_failed_count - failures_before)
                  << " check(s) failed." << std::endl;
    }
}

// (4) -----------------------------------------------------------------------
void TestAccount261230HubGateUi() {
    std::cout << "[RUN] Testing the 261230 hub gate UI (headless)..." << std::endl;
    const int failures_before = g_failed_count;
    using emebalachat::AppConfig;
    using emebalachat::HubRuntimeState;
    using namespace emebalachat::account;
    namespace sh = emebalachat::settings_hub;

    // Count pins live here too (the sweep files carry the historical pins).
    volatile int page_controls = static_cast<int>(sh::kHubPageControlCount);
    volatile int item_count = static_cast<int>(sh::kHubItemCount);
    TEST_CHECK(page_controls == 95 && item_count == 98,
               "270101 W1R: 95 page controls / 98 template items after the dead "
               "Reader-notice row is removed");

    AppConfig cfg; // account_auth_enabled defaults to true
    HubRuntimeState runtime;
    const emebalachat::HubActions saved_actions = emebalachat::GetHubActions();
    emebalachat::HubActions wired_actions;
    wired_actions.apply_extra = [](const emebalachat::settings_hub::HubExtraSettings&) {};
    emebalachat::SetHubActions(wired_actions);
    HWND hub = emebalachat::CreateSettingsHubForTest(cfg, runtime, HWND_MESSAGE);
    TEST_CHECK(hub != nullptr, "261230 hub: the headless hub is created");
    if (hub == nullptr) {
        if (g_failed_count == failures_before) {
            std::cout << "[PASS] 261230 hub gate UI completed." << std::endl;
        } else {
            std::cout << "[FAIL] 261230 hub gate UI: "
                      << (g_failed_count - failures_before)
                      << " check(s) failed." << std::endl;
        }
        return;
    }

    const auto visible_bit = [](HWND root, WORD id) {
        HWND c = ::GetDlgItem(root, id);
        if (c == nullptr) return false;
        const LONG_PTR style = ::GetWindowLongPtrW(c, GWL_STYLE);
        return (style & WS_VISIBLE) != 0;
    };
    const auto enabled_bit = [](HWND root, WORD id) {
        HWND c = ::GetDlgItem(root, id);
        if (c == nullptr) return false;
        const LONG_PTR style = ::GetWindowLongPtrW(c, GWL_STYLE);
        return (style & WS_DISABLED) == 0;
    };
    const auto select_tab = [](HWND root, int page) {
        HWND tab = ::GetDlgItem(root, sh::kIdTab);
        if (tab == nullptr) return;
        ::SendMessageW(tab, TCM_SETCURSEL, static_cast<WPARAM>(page), 0);
        NMHDR nm = {};
        nm.hwndFrom = tab;
        nm.idFrom = sh::kIdTab;
        nm.code = TCN_SELCHANGE;
        ::SendMessageW(root, WM_NOTIFY, 0, reinterpret_cast<LPARAM>(&nm));
    };

    // Entry state: flag ON (manager enabled by the portal suite) + guest ->
    // gate CLOSED. The portal button and back-translation row must be off.
    select_tab(hub, 4);
    TEST_CHECK(!visible_bit(hub, sh::kIdAccountPortalBtn),
               "261230 hub: the portal button stays hidden for a guest");
    TEST_CHECK(visible_bit(hub, sh::kIdAccountGuestHint),
               "261230 hub: the signed-out hint shows for a flag-ON guest");
    // 270101 W1R-DEADCTL: the Reader-notice row no longer exists in the
    // template at all (GetDlgItem answers null), so it can never be shown.
    TEST_CHECK(::GetDlgItem(hub, 4904) == nullptr,
               "270101 W1R: the Reader notice id (4904) creates no control");
    TEST_CHECK(!enabled_bit(hub, sh::kIdBackTranslation),
               "261230 hub: kIdBackTranslation is DISABLED while the gate "
               "is closed (flag ON + guest)");
    select_tab(hub, 0);
    TEST_CHECK(!enabled_bit(hub, sh::kIdExplainOnDrag) &&
                   !enabled_bit(hub, sh::kIdHotkeyExplain),
               "261230 hub: Explain-on-drag and the Explain hotkey row stay "
               "visible but DISABLED for guests");
    select_tab(hub, 4);
    TEST_CHECK(enabled_bit(hub, sh::kIdAccountSignIn),
               "261230 hub: the sign-in button stays enabled for a guest");
    emebalachat::DragIconWindow gate_icon;
    gate_icon.SetBarModes(true, true);
    TEST_CHECK(gate_icon.GetBarLayout().dual,
               "261230 gate: a signed-in-style config starts with a dual bar");
    gate_icon.SetExplainAllowed(false);
    TEST_CHECK(!gate_icon.GetBarLayout().dual &&
                   gate_icon.GetBarLayout().translate_rect_dip.right_dip >
                       gate_icon.GetBarLayout().translate_rect_dip.left_dip &&
                   gate_icon.GetBarLayout().explain_rect_dip.right_dip ==
                       gate_icon.GetBarLayout().explain_rect_dip.left_dip,
               "261230 gate: closing the gate removes the Explain half and "
               "keeps Translate visible");
    gate_icon.SetExplainAllowed(true);
    TEST_CHECK(gate_icon.GetBarLayout().dual,
               "261230 gate: opening the gate restores the configured dual bar");

    // Flag OFF -> gate OPEN -> the back-translation row re-enables (and the
    // account rows keep their config-driven state).
    AccountManager::Instance().Start(false);
    select_tab(hub, 4); // re-runs ShowPage -> RefreshLiveAccountSection
    TEST_CHECK(enabled_bit(hub, sh::kIdBackTranslation),
               "261230 hub: kIdBackTranslation re-enables when the flag "
               "turns OFF (fail-open)");
    select_tab(hub, 0);
    TEST_CHECK(enabled_bit(hub, sh::kIdExplainOnDrag) &&
                   enabled_bit(hub, sh::kIdHotkeyExplain),
               "261230 hub: the Explain controls re-enable when the gate opens");
    TEST_CHECK(!visible_bit(hub, sh::kIdAccountPortalBtn),
               "261230 hub: the portal button still needs signed-in");

    ::DestroyWindow(hub);
    emebalachat::SetHubActions(saved_actions);

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] 261230 hub gate UI completed." << std::endl;
    } else {
        std::cout << "[FAIL] 261230 hub gate UI: "
                  << (g_failed_count - failures_before)
                  << " check(s) failed." << std::endl;
    }
}
