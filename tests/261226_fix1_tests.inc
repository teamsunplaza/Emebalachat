// ---------------------------------------------------------------------------
// 261226_fix1_tests.inc — 261226_0001 FIX-1 (v0.10.14 fix unit: F1 + F2 + F5)
//
//   (1) F1 supporter trial login: the Reader-mirror credential constants
//       (account_server.dart:56-62), the account_auth_enabled DEFAULT TRUE
//       flip (fresh / absent-key / legacy / explicit-false), NO client-side
//       special-casing (the sign-in goes through the normal RequestSignIn
//       path; the manager/client/store/main never reference the supporter
//       constants or the literal), the notice card's {id}/{pw} substitution
//       + Sign-In-only visibility (hidden-dialog posture), and the D4
//       refresh-rotation source pins that keep the session alive
//       indefinitely (no supporter-specific session lifetime).
//   (2) F2 Explain consent dead-end fix: planner behaviour (openai+profile
//       +consent=false => OpenAi route with ZERO egress; the origin-bound
//       one-shot grants consent for exactly one request; local+profile
//       unchanged; openai no-profile still egress-denied) + main.cpp source
//       pins for the PromptFallback consent-card branch, the honest
//       no-profile SetupRequired fall-through, and the SEEDED [OpenAI 설정]
//       wiring through open_openai_settings_deferred.
//   (3) F5 privacy notice rewrite: KO body <= 500 UTF-16 units, README as
//       the LAST line, the built-in local engine named EXACTLY once, the
//       beginner-friendly content tokens (free/open-source/small team/
//       anonymous stats off by default/tray opt-out), the blocking
//       MessageBoxW(title, body, MB_OK) contract untouched, and two
//       non-KO/EN native titles pinned byte-exact (the 87 tables keep their
//       existing native text).
//
// Hermetic: no network, no visible window (the dialog seam runs HIDDEN).
// ---------------------------------------------------------------------------

#include "account_constants.hpp"
#include "explain_coordinator.hpp"
#include "openai_compatible_client.hpp" // CanonicalOpenAiOrigin
#include "ui/account_auth_dialog.hpp"

#include <filesystem>
#include <string>

namespace fix1_test_detail {

std::string ReadSrc(const wchar_t* rel) {
    std::string out;
    if (!ReadRepoSrc(rel, out)) return std::string{};
    return out;
}

std::size_t Count(const std::string& body, const std::string& needle) {
    if (needle.empty()) return 0;
    std::size_t n = 0;
    std::size_t pos = 0;
    while ((pos = body.find(needle, pos)) != std::string::npos) {
        ++n;
        pos += needle.size();
    }
    return n;
}

// The README closer invariant (mirrors run_tests T2/T7): the first "README"
// hit's next newline must be the body's final byte.
bool ReadmeIsLastLine(const std::wstring& body) {
    const std::size_t readme = body.rfind(L"README");
    if (readme == std::wstring::npos) return false;
    const std::size_t nl = body.find(L'\n', readme);
    return nl != std::wstring::npos && nl == body.size() - 1;
}

// The local-engine core appears exactly once (the T7 no-duplication rule).
bool AppearsExactlyOnce(const std::wstring& body, const std::wstring& needle) {
    const std::size_t first = body.find(needle);
    if (first == std::wstring::npos) return false;
    return body.find(needle, first + 1) == std::wstring::npos;
}

} // namespace fix1_test_detail

// (1) F1 supporter trial login -----------------------------------------------
void TestFix1SupporterTrialLogin() {
    std::cout << "[RUN] Testing FIX-1 F1 supporter trial login..." << std::endl;
    const int failures_before = g_failed_count;
    namespace f1 = fix1_test_detail;

    // ---- (a) constants mirror Reader's public supporter account -----------
    {
        TEST_CHECK(std::wstring_view(emebalachat::account::kSupporterAccountEmailW) ==
                       L"please@supportus.emebala",
                   "F1: kSupporterAccountEmailW mirrors Reader supporterAccountEmail "
                   "(account_server.dart:56)");
        TEST_CHECK(std::wstring_view(emebalachat::account::kSupporterAccountPasswordW) ==
                       L"Let's!work!together!to!make!the!world!a!better!place!",
                   "F1: kSupporterAccountPasswordW mirrors Reader supporterAccountPassword "
                   "(account_server.dart:57-62)");
    }

    // ---- (b) account_auth_enabled DEFAULT TRUE (the F1 flip) --------------
    // 270101 W1R-3C: the account_news_optin default check removed with the
    // dead key.
    {
        AppConfig fresh;
        TEST_CHECK(fresh.GetSnapshot().account_auth_enabled,
                   "F1: a fresh AppConfig defaults account_auth_enabled to TRUE");

        AppConfig absent;
        TEST_CHECK(absent.FromJsonString("{}") &&
                       absent.GetSnapshot().account_auth_enabled,
                   "F1: an absent account_auth_enabled key reads the TRUE default");
        AppConfig legacy;
        TEST_CHECK(legacy.FromJsonString(R"({"engine_type": "local"})") &&
                       legacy.GetSnapshot().account_auth_enabled,
                   "F1: a pre-account legacy config still opens the account surface");
        AppConfig off;
        TEST_CHECK(off.FromJsonString(R"({"account_auth_enabled": false})") &&
                       !off.GetSnapshot().account_auth_enabled,
                   "F1: an explicit false still restores the zero-surface gate");
        AppConfig on;
        TEST_CHECK(on.FromJsonString(R"({"account_auth_enabled": true})") &&
                       on.GetSnapshot().account_auth_enabled,
                   "F1: an explicit true round-trips");
    }

    // ---- (c) NO client-side special-casing: the normal login path ---------
    {
        const std::string constants_src = f1::ReadSrc(L"src\\account_constants.hpp");
        const std::string dialog_src = f1::ReadSrc(L"src\\ui\\account_auth_dialog.cpp");
        const std::string mgr_src = f1::ReadSrc(L"src\\account_manager.cpp");
        const std::string client_src = f1::ReadSrc(L"src\\auth_client.cpp");
        const std::string store_src = f1::ReadSrc(L"src\\account_store.cpp");
        const std::string main_src = f1::ReadSrc(L"src\\main.cpp");
        TEST_CHECK(!constants_src.empty() && !dialog_src.empty() && !mgr_src.empty() &&
                       !client_src.empty() && !store_src.empty() && !main_src.empty(),
                   "F1: every source file the no-special-casing scan needs is readable");

        // The constants are DEFINED once and DISPLAYED by the notice card.
        TEST_CHECK(constants_src.find("kSupporterAccountEmailW") != std::string::npos &&
                       constants_src.find("kSupporterAccountPasswordW") != std::string::npos,
                   "F1: both supporter constants live in account_constants.hpp");
        TEST_CHECK(dialog_src.find("account::kSupporterAccountEmailW") != std::string::npos &&
                       dialog_src.find("account::kSupporterAccountPasswordW") != std::string::npos,
                   "F1: the sign-in dialog DISPLAYS the constants (notice card substitution)");
        // The raw credentials never appear as literals outside the constants
        // header - the dialog substitutes, never re-types, them.
        TEST_CHECK(f1::Count(dialog_src, "please@supportus") == 0 &&
                       f1::Count(main_src, "please@supportus") == 0,
                   "F1: no raw supporter-email literal outside account_constants.hpp");
        // The login path itself never branches on the supporter identity:
        // no manager/client/store/main reference to the constants or the
        // literal (the flow is RequestSignIn like any other account).
        for (const std::string* src : {&mgr_src, &client_src, &store_src, &main_src}) {
            TEST_CHECK(src->find("kSupporterAccount") == std::string::npos &&
                           src->find("please@supportus") == std::string::npos,
                       "F1: the login/refresh/logout modules carry ZERO supporter "
                       "special-casing (normal RequestSignIn path)");
        }
        TEST_CHECK(dialog_src.find("mgr.RequestSignIn(std::move(email), std::move(password))") !=
                       std::string::npos,
                   "F1: the dialog's IDOK submit goes through the normal RequestSignIn call");
    }

    // ---- (d) session persistence: D4 refresh-rotation keeps it alive ------
    {
        const std::string mgr_src = f1::ReadSrc(L"src\\account_manager.cpp");
        // The D4 protocol: the cross-process session mutex is acquired, the
        // store re-read, client.Refresh runs UNDER the gate, and the rotated
        // pair is written back - so a supporter session refreshes like any
        // other and never expires while the machine is on (indefinite
        // lifetime; no supporter-specific TTL exists anywhere).
        const std::size_t refresh =
            mgr_src.find("client.Refresh(env.payload.refresh_token, rotated);");
        const std::size_t guard =
            mgr_src.rfind("SessionMutex guard(path);", refresh == std::string::npos
                                                            ? mgr_src.size()
                                                            : refresh);
        const std::size_t write = mgr_src.find("WriteSession(path, rotated)");
        TEST_CHECK(guard != std::string::npos && refresh != std::string::npos &&
                       guard < refresh,
                   "F1: the session mutex guard precedes client.Refresh (D4 single-flight "
                   "refresh runs under the cross-process gate)");
        TEST_CHECK(write != std::string::npos && refresh < write,
                   "F1: the rotated pair is written back after the refresh (rotation, not "
                   "expiry - the session never ages out on its own)");
        volatile int skew = emebalachat::account::kJwtRefreshSkewSec; // runtime read (C4127)
        TEST_CHECK(skew == 120,
                   "F1: the 120 s refresh skew is unchanged (refresh fires BEFORE the "
                   "access token expires, so the session rolls over indefinitely)");
        TEST_CHECK(mgr_src.find("kSupporterAccount") == std::string::npos,
                   "F1: account_manager.cpp carries no supporter-specific session rule");
    }

    // ---- (e) the notice card (hidden dialog behavioural seam) -------------
    {
        const UiLocale before = I18n::GetCurrentLocale();
        I18n::SetLocale(UiLocale::English);
        HWND dlg = CreateAccountAuthDialogForTest();
        TEST_CHECK(dlg != nullptr, "F1: the auth dialog is created (hidden) for the card seam");
        if (dlg != nullptr) {
            const std::wstring title = ReadAccountAuthSupporterTitleForTest(dlg);
            const std::wstring body = ReadAccountAuthSupporterBodyForTest(dlg);
            TEST_CHECK(title == I18n::Get(StringId::SupporterNoticeTitle) &&
                           !title.empty(),
                       "F1: the card title STATIC carries SupporterNoticeTitle");
            TEST_CHECK(body.rfind(L"ID: ", 0) == 0,
                       "F1: the card body starts with the ID line");
            TEST_CHECK(
                body.find(emebalachat::account::kSupporterAccountEmailW) != std::wstring::npos &&
                    body.find(emebalachat::account::kSupporterAccountPasswordW) !=
                        std::wstring::npos,
                "F1: {id}/{pw} are substituted into the body from the constants "
                "(selectable text, no autofill button)");

            // The controls exist, are VISIBLE in the default Sign In mode,
            // and the body EDIT is a read-only multiline field.
            // (4937/4938/4939 mirror the TU-local ids in
            // account_auth_dialog.cpp; a renumber must update both.)
            HWND frame = ::GetDlgItem(dlg, 4937);
            HWND title_c = ::GetDlgItem(dlg, 4938);
            HWND body_c = ::GetDlgItem(dlg, 4939);
            TEST_CHECK(frame != nullptr && title_c != nullptr && body_c != nullptr,
                       "F1: the supporter card controls (frame/title/body) exist in the template");
            if (frame != nullptr && title_c != nullptr && body_c != nullptr) {
                const bool visible =
                    (::GetWindowLongPtrW(frame, GWL_STYLE) & WS_VISIBLE) != 0 &&
                    (::GetWindowLongPtrW(title_c, GWL_STYLE) & WS_VISIBLE) != 0 &&
                    (::GetWindowLongPtrW(body_c, GWL_STYLE) & WS_VISIBLE) != 0;
                TEST_CHECK(visible,
                           "F1: the card is VISIBLE in the default Sign In mode");
                const LONG_PTR style = ::GetWindowLongPtrW(body_c, GWL_STYLE);
                TEST_CHECK((style & ES_READONLY) != 0 && (style & ES_MULTILINE) != 0,
                           "F1: the credential body is an ES_READONLY + ES_MULTILINE "
                           "EDIT (selectable, not typeable into the form)");

                // Sign In ONLY: switching to Create (4921) hides the card
                // (the consent block owns that band), back to Sign In (4920)
                // shows it again.
                ::SendMessageW(dlg, WM_COMMAND, MAKEWPARAM(4921, BN_CLICKED), 0);
                const bool hidden_in_create =
                    (::GetWindowLongPtrW(frame, GWL_STYLE) & WS_VISIBLE) == 0 &&
                    (::GetWindowLongPtrW(body_c, GWL_STYLE) & WS_VISIBLE) == 0;
                TEST_CHECK(hidden_in_create,
                           "F1: the card is HIDDEN in Create mode (the consent block "
                           "owns the same band)");
                ::SendMessageW(dlg, WM_COMMAND, MAKEWPARAM(4920, BN_CLICKED), 0);
                const bool visible_again =
                    (::GetWindowLongPtrW(frame, GWL_STYLE) & WS_VISIBLE) != 0 &&
                    (::GetWindowLongPtrW(body_c, GWL_STYLE) & WS_VISIBLE) != 0;
                TEST_CHECK(visible_again,
                           "F1: the card returns when the mode switches back to Sign In");
            }
            CloseAccountAuthDialogForTest();
        }
        I18n::SetLocale(before);
    }

    // ---- (f) flag gating + Google button (no change expected) -------------
    {
        const std::string main_src = f1::ReadSrc(L"src\\main.cpp");
        // 270101 WAVE-D Phase 3: the dialog-open gate is ControllerWndProc's,
        // so the pinned text may sit in either GUI-entry TU.
        const std::string gui_src = ReadGuiEntryText();
        TEST_CHECK(gui_src.find("g_account_auth_flag && g_account_auth_flag()") !=
                       std::string::npos,
                   "F1: the one dialog-open handler still gates on the (now default-ON) "
                   "readiness flag");
        const std::string dialog_src = f1::ReadSrc(L"src\\ui\\account_auth_dialog.cpp");
        TEST_CHECK(dialog_src.find("StringId::AuthGoogleBtn") != std::string::npos,
                   "F1: the Google button stays in the template (Testing-mode server "
                   "errors are handled by the existing error mapping)");
    }

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] FIX-1 F1 supporter trial login completed." << std::endl;
    } else {
        std::cout << "[FAIL] FIX-1 F1 supporter trial login: "
                  << (g_failed_count - failures_before) << " check(s) failed."
                  << std::endl;
    }
}

// (2) F2 Explain consent dead-end fix ----------------------------------------
void TestFix1ExplainConsentCard() {
    std::cout << "[RUN] Testing FIX-1 F2 explain consent card..." << std::endl;
    const int failures_before = g_failed_count;
    namespace f1 = fix1_test_detail;

    // ---- (a) planner behaviour (pure) -------------------------------------
    {
        const std::wstring text = L"hello world that qualifies for explain";

        // THE bug scenario: engine=openai + profile + consent=false.
        const ExplainRequestPolicy openai_denied =
            MakeExplainRequestPolicy("openai", /*has_profile=*/true,
                                     /*fallback=*/false, /*consent=*/false);
        const ExplainDispatchPlan denied =
            PlanExplainDispatch(openai_denied, text);
        TEST_CHECK(denied.route == ExplainRoute::OpenAi && !denied.egress_allowed &&
                       denied.payload.empty(),
                   "F2: openai+profile+consent=false resolves the OpenAi route with "
                   "ZERO egress (the planner still never sends without consent)");

        // The one-shot click grants consent for THIS request, origin-bound.
        const std::string base_url = "https://api.openai.com/v1";
        const std::string origin = CanonicalOpenAiOrigin(base_url);
        TEST_CHECK(!origin.empty(), "F2: the probe base_url has a canonical origin");
        const ExplainOneShotPlan shot =
            PlanExplainOneShot(openai_denied, text, base_url, origin);
        TEST_CHECK(!shot.origin_mismatch && shot.dispatch.route == ExplainRoute::OpenAi &&
                       shot.dispatch.egress_allowed && !shot.dispatch.payload.empty(),
                   "F2: the origin-bound one-shot grants consent for exactly this "
                   "request (the [Explain with {p}] click path)");

        // local + profile: the pre-fix PromptFallback route is UNCHANGED.
        const ExplainRequestPolicy local_policy =
            MakeExplainRequestPolicy("local", /*has_profile=*/true,
                                     /*fallback=*/false, /*consent=*/false);
        const ExplainDispatchPlan local_plan = PlanExplainDispatch(local_policy, text);
        TEST_CHECK(local_plan.route == ExplainRoute::PromptFallbackToOpenAi &&
                       !local_plan.egress_allowed,
                   "F2: local+profile+consent=false still prompts (unchanged)");

        // openai WITHOUT a profile: still egress-denied at the planner, so
        // main.cpp falls through to the honest SetupRequired card.
        const ExplainRequestPolicy no_profile =
            MakeExplainRequestPolicy("openai", /*has_profile=*/false,
                                     /*fallback=*/false, /*consent=*/false);
        const ExplainDispatchPlan np = PlanExplainDispatch(no_profile, text);
        TEST_CHECK(np.route == ExplainRoute::OpenAi && !np.egress_allowed,
                   "F2: openai without a profile stays egress-denied");
    }

    // ---- (b) main.cpp: the consent-card branch ----------------------------
    {
        const std::string main_src = f1::ReadSrc(L"src\\main.cpp");
        TEST_CHECK(!main_src.empty(), "F2: src\\main.cpp is readable");
        const std::size_t gate = main_src.find("if (!plan.egress_allowed)");
        TEST_CHECK(gate != std::string::npos,
                   "F2: run_explain still gates on the planner's egress verdict");
        if (gate != std::string::npos) {
            const std::string branch = main_src.substr(gate, 2600);
            TEST_CHECK(branch.find("plan.route == emebalachat::ExplainRoute::OpenAi") !=
                           std::string::npos &&
                       branch.find("!openai.model.empty()") != std::string::npos &&
                       branch.find("ExplainPopoverState::PromptFallback") !=
                           std::string::npos &&
                       branch.find("StringId::ExplainPrivacyCloudNotice") !=
                           std::string::npos &&
                       branch.find("p.consented_origin = emebalachat::ToUtf16(pinned_origin)") !=
                           std::string::npos,
                       "F2: engine=openai + profile + consent=false renders the "
                       "ORIGIN-BOUND PromptFallback consent card (not the dead-end "
                       "SetupRequired card)");
            TEST_CHECK(branch.find("ExplainPopoverState::SetupRequired") !=
                           std::string::npos &&
                       branch.find("StringId::ExplainNotSupportedEngine") !=
                           std::string::npos,
                       "F2: the NO-profile case keeps the honest SetupRequired card "
                       "(unchanged behaviour)");
            // The SetupRequired body is only reachable through the else arm,
            // i.e. it can no longer be the unconditional egress-denied answer.
            const std::size_t prompt = branch.find("ExplainPopoverState::PromptFallback");
            const std::size_t setup = branch.find("ExplainPopoverState::SetupRequired");
            TEST_CHECK(prompt != std::string::npos && setup != std::string::npos &&
                           prompt < setup,
                       "F2: the consent card is chosen BEFORE the SetupRequired arm");
        }

        // The one-shot grant path this card relies on is intact.
        TEST_CHECK(main_src.find("emebalachat::PlanExplainOneShot(") !=
                       std::string::npos &&
                       main_src.find("on_use_openai_once") != std::string::npos,
                   "F2: the PromptFallback [Explain with {p}] one-shot path is wired");

        // Neutral consent wording (the old line asserted engine incapability,
        // which is false on the OpenAI route).
        const std::string i18n_src = f1::ReadSrc(L"src\\i18n_tables.cpp");
        TEST_CHECK(i18n_src.find("Explain sends the selected text to {p}. Continue?") !=
                       std::string::npos,
                   "F2: the EN consent prompt is neutral");
        TEST_CHECK(i18n_src.find(
                       "이 텍스트를 {p}로 보낼까요?") == std::string::npos,
                   "F2: the old 'engine cannot explain' consent line is gone (KO)");
    }

    // ---- (c) the SetupRequired card's [OpenAI 설정] button ----------------
    {
        const std::string main_src = f1::ReadSrc(L"src\\main.cpp");
        const std::size_t cb = main_src.find(
            "cbs.on_configure_openai = [&open_openai_settings_deferred]");
        TEST_CHECK(cb != std::string::npos,
                   "F2: the popover [OpenAI 설정] callback binds the ONE deferred-open "
                   "seam (not a raw message post)");
        if (cb != std::string::npos) {
            const std::string cb_body = main_src.substr(cb, 1400);
            TEST_CHECK(cb_body.find("open_openai_settings_deferred();") !=
                           std::string::npos,
                       "F2: the callback INVOKES the seam, so the dialog is opened with "
                       "the seeded config + profile library (an unseeded post used to "
                       "open value_or(OpenAiConfig{}))");
        }
        TEST_CHECK(main_src.find("s_pending_openai_cfg = config.openai;") !=
                       std::string::npos &&
                       main_src.find("s_pending_openai_profiles = config.openai_profiles;") !=
                           std::string::npos,
                   "F2: the deferred-open seam seeds BOTH the openai block and the "
                   "profile library before the post");
    }

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] FIX-1 F2 explain consent card completed." << std::endl;
    } else {
        std::cout << "[FAIL] FIX-1 F2 explain consent card: "
                  << (g_failed_count - failures_before) << " check(s) failed."
                  << std::endl;
    }
}

// (3) F5 privacy notice rewrite ----------------------------------------------
void TestFix1PrivacyNoticeRewrite() {
    std::cout << "[RUN] Testing FIX-1 F5 privacy notice rewrite..." << std::endl;
    const int failures_before = g_failed_count;
    namespace f1 = fix1_test_detail;

    const UiLocale before = I18n::GetCurrentLocale();

    // ---- (a) KO (authored this session) ------------------------------------
    I18n::SetLocale(UiLocale::Korean);
    {
        const std::wstring title = I18n::Get(StringId::PrivacyNoticeTitle);
        const std::wstring body = I18n::Get(StringId::PrivacyNoticeBody);
        TEST_CHECK(title == L"에메발라 챗 개인정보 안내",
                   "F5 KO: the rewritten beginner-friendly title");
        TEST_CHECK(!body.empty() && body.size() <= 500,
                   "F5 KO: the body stays within ~500 UTF-16 units");
        // (1) what the app is.
        TEST_CHECK(body.find(L"무료") != std::wstring::npos &&
                       body.find(L"오픈소스") != std::wstring::npos &&
                       body.find(L"소규모 팀") != std::wstring::npos,
                   "F5 KO: names free + open-source + made by a small team");
        // (2) harmlessness: local never leaves / Google only on choice /
        // diagnostic logs off by default.
        TEST_CHECK(body.find(L"기기를 벗어나지 않습니다") != std::wstring::npos,
                   "F5 KO: local model = text never leaves the device");
        TEST_CHECK(body.find(L"Google") != std::wstring::npos &&
                       body.find(L"직접 전송") != std::wstring::npos,
                   "F5 KO: Google leg = direct transmission on choice/auto-fallback");
        TEST_CHECK(body.find(L"진단 로그") != std::wstring::npos &&
                       body.find(L"기본으로 꺼져") != std::wstring::npos,
                   "F5 KO: diagnostic logs OFF by default");
        // (3) benefit to the developers, off by default, user's choice.
        TEST_CHECK(body.find(L"익명 사용 통계") != std::wstring::npos &&
                       body.find(L"무료 계정") != std::wstring::npos &&
                       body.find(L"기본 꺼짐") != std::wstring::npos,
                   "F5 KO: optional anonymous stats + free account help the small team "
                   "(off by default, your choice)");
        // (4) one-line cloud opt-out through the tray, naming the engine ONCE.
        TEST_CHECK(body.find(L"트레이") != std::wstring::npos &&
                       f1::AppearsExactlyOnce(body, L"내장 로컬 엔진"),
                   "F5 KO: one-line tray opt-out naming the built-in local engine "
                   "exactly once");
        // Structure: README closes the body (last line, trailing newline).
        TEST_CHECK(f1::ReadmeIsLastLine(body),
                   "F5 KO: the README guidance line is the LAST line of the body");
        // The blocking MessageBoxW contract is content-only: strings only.
        TEST_CHECK(body.find(L'\n', body.rfind(L"README")) == body.size() - 1,
                   "F5 KO: nothing follows the README line except the final newline");
    }

    // ---- (b) EN (authored this session) ------------------------------------
    I18n::SetLocale(UiLocale::English);
    {
        const std::wstring title = I18n::Get(StringId::PrivacyNoticeTitle);
        const std::wstring body = I18n::Get(StringId::PrivacyNoticeBody);
        TEST_CHECK(title == L"Emebala Chat privacy notice",
                   "F5 EN: the rewritten beginner-friendly title");
        TEST_CHECK(body.find(L"free, open-source") != std::wstring::npos &&
                       body.find(L"small team") != std::wstring::npos,
                   "F5 EN: names free + open-source + made by a small team");
        TEST_CHECK(body.find(L"never leaves your device") != std::wstring::npos,
                   "F5 EN: local model = text never leaves the device");
        TEST_CHECK(body.find(L"off by default") != std::wstring::npos &&
                       body.find(L"Diagnostic logs are off by default") !=
                           std::wstring::npos,
                   "F5 EN: logs / stats / account all read as off by default");
        TEST_CHECK(f1::AppearsExactlyOnce(body, L"Built-in Local Engine"),
                   "F5 EN: the built-in local engine appears exactly once (T7 core)");
        TEST_CHECK(f1::ReadmeIsLastLine(body),
                   "F5 EN: the README guidance line is the LAST line of the body");
    }

    // ---- (c) blocking MessageBoxW contract untouched (content-only) --------
    {
        const std::string main_src = f1::ReadSrc(L"src\\main.cpp");
        TEST_CHECK(main_src.find("UINT notice_type = MB_OK | MB_ICONINFORMATION;") !=
                       std::string::npos,
                   "F5: the first-run notice keeps the blocking MB_OK contract");
        TEST_CHECK(main_src.find("StringId::PrivacyNoticeBody") != std::string::npos &&
                       main_src.find("StringId::PrivacyNoticeTitle") != std::string::npos,
                   "F5: the notice still renders title + body through the one MessageBoxW");
    }

    // ---- (d) the 87 non-KO/EN tables keep their native text ----------------
    {
        I18n::SetLocale(UiLocale::Japanese);
        TEST_CHECK(I18n::Get(StringId::PrivacyNoticeTitle) ==
                       L"プライバシーに関するご案内",
                   "F5: the Japanese table keeps its native title (byte-exact)");
        I18n::SetLocale(UiLocale::German);
        TEST_CHECK(I18n::Get(StringId::PrivacyNoticeTitle) == L"Datenschutzhinweis",
                   "F5: the German table keeps its native title (byte-exact)");
        I18n::SetLocale(UiLocale::French);
        TEST_CHECK(I18n::Get(StringId::PrivacyNoticeTitle) ==
                       L"Avertissement de confidentialité",
                   "F5: the French table keeps its native title (byte-exact)");
    }

    I18n::SetLocale(before);
    if (g_failed_count == failures_before) {
        std::cout << "[PASS] FIX-1 F5 privacy notice rewrite completed." << std::endl;
    } else {
        std::cout << "[FAIL] FIX-1 F5 privacy notice rewrite: "
                  << (g_failed_count - failures_before) << " check(s) failed."
                  << std::endl;
    }
}
