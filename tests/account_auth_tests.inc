// ---------------------------------------------------------------------------
// account_auth_tests.inc — 261226_0001 Wave 3 Unit F (T3-Auth)
//
// Zero-network suite for the Emebala Family ID / Gmail login port:
//   (1) constants contract + no-secret pin;
//   (2) loopback Section A pure parser / PKCE / deadline / static responses;
//   (3) AuthHttpTransport seam: register/login/refresh/logout/preferences
//       (D1 path) through a fake transport, one call per mutation;
//   (4) account_store DPAPI round-trip (test entropy) + DACL/mutex/reparse/
//       atomic-write source pins + 64 KiB cap + origin gate;
//   (5) manager race-protocol decision tables + JWT skew parser;
//   (6) HARD logging-ban source scan (no secret identifiers in any DIAG line);
//   (7) flag-off zero-surface source pins;
//   (8) i18n EnumCount / tail-chain / sentinel pins (417 / -205);
//   (9) auth-dialog template byte-walk (cdit == 22, IDOK/IDCANCEL present).
// ---------------------------------------------------------------------------

#include "account_constants.hpp"
#include "account_manager.hpp"
#include "account_store.hpp"
#include "auth_client.hpp"
#include "google_loopback_oauth.hpp"
#include "ui/account_auth_dialog.hpp"
#include "ui/openai_settings_window.hpp" // TemplateBuilder (the DLGTEMPLATE contract)
#include "ui/settings_hub_window.hpp"    // CreateSettingsHubForTest + tab ids
#include <winhttp.h>   // WINHTTP_OPTION_REDIRECT_POLICY_* static_assert pins
#include <commctrl.h>  // TCM_SETCURSEL / TCN_SELCHANGE (hub runtime visibility)

#include <cstdio>
#include <deque>   // 261230: ordered per-call response queue for the portal flow
#include <filesystem>
#include <fstream>
#include <vector>

namespace account_auth_test_detail {

using namespace emebalachat::account;

std::string LoadSource(const wchar_t* rel) {
    std::string out;
    if (!ReadRepoSrc(rel, out)) return std::string{};
    return out;
}

// Local little-endian template readers (the other suites keep theirs in
// private namespaces, so this suite carries its own copy).
WORD ReadWordLocal(const BYTE* p, size_t off) {
    return static_cast<WORD>(p[off] | (static_cast<WORD>(p[off + 1]) << 8));
}
std::wstring ReadStringLocal(const BYTE* p, size_t* off) {
    std::wstring out;
    for (;;) {
        const wchar_t ch = static_cast<wchar_t>(ReadWordLocal(p, *off));
        *off += 2;
        if (ch == L'\0') break;
        out += ch;
    }
    return out;
}

// ---- fake transport (zero network) ---------------------------------------

class FakeAuthTransport final : public AuthHttpTransport {
public:
    struct Call {
        std::string method;
        std::string path;
        std::string body;
        std::string bearer;
    };
    std::vector<Call> calls;
    AuthTransportResponse scripted;
    // 261230 (account differentiation): ordered per-call answers consumed
    // BEFORE `scripted` — the portal 401 -> refresh -> retry sequence needs
    // a different response per hop while `scripted` stays the catch-all.
    std::deque<AuthTransportResponse> script;

    AuthTransportResponse Send(const char* method, const char* path,
                               std::string_view body,
                               const HttpTimeouts& /*timeouts*/,
                               std::string_view bearer_token,
                               const std::atomic<bool>* /*abort*/) override {
        calls.push_back(Call{method, path, std::string(body),
                             std::string(bearer_token)});
        if (!script.empty()) {
            AuthTransportResponse r = std::move(script.front());
            script.pop_front();
            return r;
        }
        return scripted;
    }
};

AuthTransportResponse Http(int status, std::string body) {
    AuthTransportResponse r;
    r.status = status;
    r.body = std::move(body);
    return r;
}

const char* kSessionBody =
    R"({"user":{"id":7,"email":"user@example.com","name":"user","avatar_url":null,"email_verified":1},"token":"jwt-abc","refresh_token":"rt-xyz"})";

} // namespace account_auth_test_detail

// The suite functions live at global scope; pull the shared helpers up.
using account_auth_test_detail::LoadSource;
using account_auth_test_detail::ReadStringLocal;
using account_auth_test_detail::ReadWordLocal;

// (1) -----------------------------------------------------------------------
void TestAccountConstantsContract() {
    std::cout << "[RUN] Testing account constants contract..." << std::endl;
    const int failures_before = g_failed_count;
    using namespace emebalachat::account;

    // Volatile reads keep the runtime comparison (the suite's C4127 rule).
    volatile std::size_t cap_success = kMaxAuthResponseBytes;
    volatile std::size_t cap_error = kMaxAuthErrorBodyBytes;
    volatile std::size_t cap_doc = kMaxSessionFileBytes;
    volatile int skew = kJwtRefreshSkewSec;
    volatile int schema = kSessionSchemaVersion;
    TEST_CHECK(cap_success == 1024u * 1024u,
               "account: the success-body cap is exactly 1 MiB");
    TEST_CHECK(cap_error == 64u * 1024u,
               "account: the error-body cap is exactly 64 KiB");
    TEST_CHECK(cap_doc == 64u * 1024u,
               "account: the session document cap is exactly 64 KiB");
    TEST_CHECK(skew == 120,
               "account: the JWT refresh skew is exactly 120 s");
    TEST_CHECK(schema == 1,
               "account: the session envelope schema is version 1");
    TEST_CHECK(std::string(kPathPreferences) == "/api/users/me/preferences",
               "account D1: the LIVE preferences route is "
               "/api/users/me/preferences (never /api/auth/account/preferences)");
    TEST_CHECK(std::string(kPathMe) == "/api/users/me",
               "account: the profile route is /api/users/me");
    TEST_CHECK(std::string(kPathGoogleExchange) ==
                   "/api/auth/google/exchange",
               "account: the Google exchange route is /api/auth/google/exchange");
    TEST_CHECK(std::string(kTermsVersion) == "2026-12-25" &&
                   std::string(kPrivacyVersion) == "2026-12-25.1",
               "account: the legal consent versions are the pinned pair");
    TEST_CHECK(std::string(kGoogleClientId) ==
                   "389504582030-7bdulasnb5fob2t6rudhdv68cv8b5qkh."
                   "apps.googleusercontent.com",
               "account: the Google desktop client id is the pinned public id");
    TEST_CHECK(std::string(kGoogleAuthUrlPrefix) ==
                   "https://accounts.google.com/o/oauth2/v2/auth?",
               "account: the authorization URL prefix is the pinned Google endpoint");

    // No client secret anywhere in the account modules (D7: the exchange
    // secret lives strictly server-side).
    const wchar_t* files[] = {
        L"src\\account_constants.hpp", L"src\\google_loopback_oauth.cpp",
        L"src\\google_loopback_oauth.hpp", L"src\\auth_client.cpp",
        L"src\\auth_client.hpp",         L"src\\account_store.cpp",
        L"src\\account_store.hpp",       L"src\\account_manager.cpp",
        L"src\\account_manager.hpp",     L"src\\ui\\account_auth_dialog.cpp",
        L"src\\ui\\account_auth_dialog.hpp",
    };
    for (const wchar_t* rel : files) {
        const std::string src = LoadSource(rel);
        TEST_CHECK(!src.empty(), "account: the module source resolves");
        TEST_CHECK(src.find("client_secret") == std::string::npos &&
                       src.find("CLIENT_SECRET") == std::string::npos,
                   "account D7: no client secret literal in the account modules");
    }

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] account constants contract completed." << std::endl;
    } else {
        std::cout << "[FAIL] account constants contract: "
                  << (g_failed_count - failures_before) << " check(s) failed."
                  << std::endl;
    }
}

// (2) -----------------------------------------------------------------------
void TestAccountLoopbackSectionA() {
    std::cout << "[RUN] Testing loopback OAuth Section A (pure)..." << std::endl;
    const int failures_before = g_failed_count;
    using namespace emebalachat::account;
    using namespace emebalachat::account::oauth;

    // PKCE generation (BCrypt-backed).
    PkcePair pkce;
    TEST_CHECK(GeneratePkce(pkce), "oauth: GeneratePkce succeeds via CNG");
    TEST_CHECK(pkce.code_verifier.size() == 86,
               "oauth: the verifier is 86 b64url-no-pad chars (64 random bytes)");
    TEST_CHECK(pkce.code_challenge.size() == 43 &&
                   pkce.state.size() == 43,
               "oauth: the challenge and state are 43 b64url-no-pad chars");
    {
        const auto b64url_ok = [](const std::string& v) {
            for (const char c : v) {
                const bool ok = (c >= 'A' && c <= 'Z') ||
                                (c >= 'a' && c <= 'z') ||
                                (c >= '0' && c <= '9') || c == '-' || c == '_';
                if (!ok) return false;
            }
            return !v.empty();
        };
        TEST_CHECK(b64url_ok(pkce.code_verifier) &&
                       b64url_ok(pkce.code_challenge) &&
                       b64url_ok(pkce.state),
                   "oauth: every PKCE value uses only the b64url alphabet");
        std::string recomputed;
        TEST_CHECK(Sha256B64UrlNoPad(pkce.code_verifier, recomputed) &&
                       recomputed == pkce.code_challenge,
                   "oauth: code_challenge == B64URL(SHA256(verifier))");
        PkcePair second;
        TEST_CHECK(GeneratePkce(second) &&
                       second.code_verifier != pkce.code_verifier,
                   "oauth: two generations never collide (CSPRNG)");
    }

    // Constant-time compare.
    TEST_CHECK(ConstantTimeEquals("abc", "abc") &&
                   !ConstantTimeEquals("abc", "abd") &&
                   !ConstantTimeEquals("abc", "ab") &&
                   !ConstantTimeEquals("", "a") &&
                   ConstantTimeEquals("", ""),
               "oauth: ConstantTimeEquals covers equal / differing / "
               "length-mismatched / empty inputs");

    // Strict request parser.
    LoopbackCapture cap;
    const std::string good_host = "127.0.0.1:50123";
    const std::string state = pkce.state;
    {
        const std::string raw =
            "GET /?code=THECODE&state=" + state +
            " HTTP/1.1\r\nHost: 127.0.0.1:50123\r\n\r\n";
        TEST_CHECK(ParseLoopbackRequest(raw, 50123, state, cap) ==
                       LoopbackVerdict::Capture &&
                       cap.code == "THECODE" && cap.state == state,
                   "oauth: a well-formed capture answers Capture with the code");
    }
    {
        const std::string raw =
            "GET /?code=THECODE&state=WRONGSTATE HTTP/1.1\r\n"
            "Host: 127.0.0.1:50123\r\n\r\n";
        TEST_CHECK(ParseLoopbackRequest(raw, 50123, state, cap) ==
                       LoopbackVerdict::StateMismatch,
                   "oauth: a wrong state answers StateMismatch (the listener "
                   "then answers 400 and KEEPS LISTENING - see the source pin "
                   "below)");
    }
    {
        // %XX strictness: NUL / CR / LF / malformed sequences are refused.
        const std::string nul =
            "GET /?code=A%00B&state=" + state + " HTTP/1.1\r\n"
            "Host: 127.0.0.1:50123\r\n\r\n";
        const std::string crlf =
            "GET /?code=A%0d%0aX&state=" + state + " HTTP/1.1\r\n"
            "Host: 127.0.0.1:50123\r\n\r\n";
        const std::string badpct =
            "GET /?code=A%zzB&state=" + state + " HTTP/1.1\r\n"
            "Host: 127.0.0.1:50123\r\n\r\n";
        const std::string truncated =
            "GET /?code=A%4&state=" + state + " HTTP/1.1\r\n"
            "Host: 127.0.0.1:50123\r\n\r\n";
        TEST_CHECK(ParseLoopbackRequest(nul, 50123, state, cap) ==
                       LoopbackVerdict::Malformed &&
                       ParseLoopbackRequest(crlf, 50123, state, cap) ==
                           LoopbackVerdict::Malformed &&
                       ParseLoopbackRequest(badpct, 50123, state, cap) ==
                           LoopbackVerdict::Malformed &&
                       ParseLoopbackRequest(truncated, 50123, state, cap) ==
                           LoopbackVerdict::Malformed,
                   "oauth: strict %XX decode rejects NUL / CR / LF / bad / "
                   "truncated escapes");
        const std::string good_pct =
            "GET /?code=A%41B&state=" + state + " HTTP/1.1\r\n"
            "Host: 127.0.0.1:50123\r\n\r\n";
        TEST_CHECK(ParseLoopbackRequest(good_pct, 50123, state, cap) ==
                       LoopbackVerdict::Capture && cap.code == "AAB",
                   "oauth: a valid %41 decodes to 'A'");
    }
    {
        // Host gate (DNS-rebinding defense).
        const std::string evil_host =
            "GET /?code=C&state=" + state + " HTTP/1.1\r\n"
            "Host: evil.example:50123\r\n\r\n";
        const std::string no_host =
            "GET /?code=C&state=" + state + " HTTP/1.1\r\n\r\n";
        const std::string wrong_port =
            "GET /?code=C&state=" + state + " HTTP/1.1\r\n"
            "Host: 127.0.0.1:50124\r\n\r\n";
        TEST_CHECK(ParseLoopbackRequest(evil_host, 50123, state, cap) ==
                       LoopbackVerdict::HostMismatch &&
                       ParseLoopbackRequest(no_host, 50123, state, cap) ==
                           LoopbackVerdict::HostMismatch &&
                       ParseLoopbackRequest(wrong_port, 50123, state, cap) ==
                           LoopbackVerdict::HostMismatch,
                   "oauth: Host must be exactly 127.0.0.1:<port>");
    }
    {
        // Path / method / favicon / size gates.
        const std::string favicon =
            "GET /favicon.ico?x=1 HTTP/1.1\r\nHost: 127.0.0.1:50123\r\n\r\n";
        const std::string other =
            "GET /callback?code=C&state=" + state + " HTTP/1.1\r\n"
            "Host: 127.0.0.1:50123\r\n\r\n";
        const std::string post =
            "POST /?code=C&state=" + state + " HTTP/1.1\r\n"
            "Host: 127.0.0.1:50123\r\n\r\n";
        TEST_CHECK(ParseLoopbackRequest(favicon, 50123, state, cap) ==
                       LoopbackVerdict::Favicon &&
                       ParseLoopbackRequest(other, 50123, state, cap) ==
                           LoopbackVerdict::OtherPath &&
                       ParseLoopbackRequest(post, 50123, state, cap) ==
                           LoopbackVerdict::NotGet,
                   "oauth: favicon -> 404, foreign path -> 404, non-GET -> 405 "
                   "(all keep listening)");
        std::string huge = "GET /?code=C&state=" + state + " HTTP/1.1\r\n";
        while (huge.size() <= kMaxRequestHeaderBytes + 16) huge += "X-Pad: 0123456789\r\n";
        huge += "\r\n";
        TEST_CHECK(ParseLoopbackRequest(huge, 50123, state, cap) ==
                       LoopbackVerdict::TooLarge,
                   "oauth: header blocks over 8 KiB answer TooLarge");
    }
    {
        // Google-side error with a VALID state -> ErrorParam (flow cancelled).
        const std::string raw =
            "GET /?error=access_denied&state=" + state + " HTTP/1.1\r\n"
            "Host: 127.0.0.1:50123\r\n\r\n";
        TEST_CHECK(ParseLoopbackRequest(raw, 50123, state, cap) ==
                       LoopbackVerdict::ErrorParam && cap.error == "access_denied",
                   "oauth: a valid-state Google error answers ErrorParam");
        // Same error with the WRONG state must stay StateMismatch (state is
        // checked BEFORE the error parameter, constant-time).
        const std::string bad =
            "GET /?error=access_denied&state=NOPE HTTP/1.1\r\n"
            "Host: 127.0.0.1:50123\r\n\r\n";
        TEST_CHECK(ParseLoopbackRequest(bad, 50123, state, cap) ==
                       LoopbackVerdict::StateMismatch,
                   "oauth: ConstantTimeEquals(state) runs BEFORE error inspection");
    }

    // Deadline math (3-minute hard deadline).
    TEST_CHECK(!LoopbackDeadlineExpired(0, kLoopbackHardDeadlineMs - 1) &&
                   LoopbackDeadlineExpired(0, kLoopbackHardDeadlineMs) &&
                   LoopbackDeadlineExpired(1000, 500),
               "oauth: the hard deadline fires at 180000 ms and fails closed "
               "on a backwards clock");

    // Authorization URL: prefix + Phase 1 nonce == code_challenge.
    const std::string url = BuildGoogleAuthUrl(50123, pkce);
    TEST_CHECK(ValidateAuthUrlPrefix(url) &&
                   !ValidateAuthUrlPrefix("http://127.0.0.1:50123/?code=x") &&
                   !ValidateAuthUrlPrefix("https://evil.example/o/oauth2/v2/auth?x"),
               "oauth: ValidateAuthUrlPrefix accepts only the exact Google prefix");
    {
        const std::string nonce_param = "&nonce=" + pkce.code_challenge + "&";
        const std::string challenge_param =
            "&code_challenge=" + pkce.code_challenge + "&";
        TEST_CHECK(url.find(nonce_param) != std::string::npos &&
                       url.find(challenge_param) != std::string::npos,
                   "oauth Phase 1: nonce == code_challenge on the wire "
                   "(live api.emebala.org contract)");
        TEST_CHECK(url.find("code_challenge_method=S256") !=
                       std::string::npos &&
                   url.find("redirect_uri=http://127.0.0.1:50123") !=
                       std::string::npos,
                   "oauth: the URL carries S256 and the loopback redirect_uri");
    }

    // Static responses: fixed bodies, no reflection, full header set.
    for (const int status : {200, 400, 404, 410}) {
        const std::string resp = BuildStaticResponse(status);
        TEST_CHECK(resp.find("Cache-Control: no-store") != std::string::npos &&
                       resp.find("X-Content-Type-Options: nosniff") !=
                           std::string::npos &&
                       resp.find("Content-Security-Policy: default-src 'none'") !=
                           std::string::npos &&
                       resp.find("Referrer-Policy: no-referrer") !=
                           std::string::npos,
                   "oauth: static responses carry no-store/nosniff/CSP/no-referrer");
        TEST_CHECK(resp.find("code=") == std::string::npos &&
                       resp.find("state=") == std::string::npos,
                   "oauth: static responses never reflect query bytes");
    }

    // The state-mismatch arm KEEPS LISTENING (Reader CSRF-abort DoS fix).
    const std::string loop_src = LoadSource(L"src\\google_loopback_oauth.cpp");
    TEST_CHECK(loop_src.find("state mismatch ignored, still listening") !=
                       std::string::npos &&
                   loop_src.find("SO_EXCLUSIVEADDRUSE") != std::string::npos &&
                   loop_src.find("SO_REUSEADDR") == std::string::npos,
               "oauth Section B: mismatch keeps listening; exclusive bind, "
               "never SO_REUSEADDR");
    TEST_CHECK(loop_src.find("kLoopbackHardDeadlineMs") != std::string::npos,
               "oauth Section B: the 3-minute hard deadline is enforced in the run loop");

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] loopback OAuth Section A completed." << std::endl;
    } else {
        std::cout << "[FAIL] loopback OAuth Section A: "
                  << (g_failed_count - failures_before) << " check(s) failed."
                  << std::endl;
    }
}

// (3) -----------------------------------------------------------------------
void TestAccountAuthTransportSeam() {
    std::cout << "[RUN] Testing AuthHttpTransport seam (zero network)..." << std::endl;
    const int failures_before = g_failed_count;
    using namespace emebalachat::account;
    using account_auth_test_detail::FakeAuthTransport;
    using account_auth_test_detail::Http;
    using account_auth_test_detail::kSessionBody;

    FakeAuthTransport fake;
    AuthClient client(fake);

    // Register (D5: consent fields mandatory; consumed directly).
    fake.scripted = Http(201, kSessionBody);
    {
        AuthSessionData session;
        const AuthConsent consent = BuildDefaultConsent();
        const AuthResult r =
            client.Register("user@example.com", "15plus-char-pwd-0123456789",
                            consent, session);
        TEST_CHECK(r.ok() && session.token == "jwt-abc" &&
                       session.refresh_token == "rt-xyz" &&
                       session.user.email == "user@example.com" &&
                       session.user.email_verified == true,
                   "auth seam: register parses the 201 session");
        TEST_CHECK(fake.calls.size() == 1 &&
                       fake.calls.back().path == "/api/auth/register" &&
                       fake.calls.back().method == "POST",
                   "auth seam: register posts exactly once to /api/auth/register");
        TEST_CHECK(fake.calls.back().body.find("\"consent_version\"") !=
                       std::string::npos &&
                       fake.calls.back().body.find("\"terms_accepted_at\"") !=
                           std::string::npos &&
                       fake.calls.back().body.find("\"privacy_accepted_at\"") !=
                           std::string::npos &&
                       fake.calls.back().body.find("\"age_16_attested_at\"") !=
                           std::string::npos,
                   "auth seam: the register body carries all four consent fields");
        TEST_CHECK(fake.calls.back().body.find("\"name\"") != std::string::npos,
                   "auth seam: the register body derives name from the email local part");
    }

    // Login 401 (uniform credentials failure).
    fake.calls.clear();
    fake.scripted = Http(401, R"({"error":"bad credentials"})");
    {
        AuthSessionData session;
        const AuthResult r = client.Login("user@example.com", "wrong", session);
        TEST_CHECK(!r.ok() && r.http_status == 401,
                   "auth seam: login 401 surfaces as http 401");
        TEST_CHECK(fake.calls.size() == 1 &&
                       fake.calls.back().path == "/api/auth/login",
                   "auth seam: login posts exactly once (NO blind retry)");
    }

    // Refresh rotation + reuse-revoke error code.
    fake.calls.clear();
    fake.scripted = Http(
        200,
        R"({"user":{"id":7,"email":"user@example.com","name":"u","avatar_url":null,"email_verified":0},"token":"jwt-new","refresh_token":"rt-new"})");
    {
        AuthSessionData session;
        const AuthResult r = client.Refresh("rt-old", session);
        TEST_CHECK(r.ok() && session.token == "jwt-new" &&
                       session.refresh_token == "rt-new" &&
                       session.user.email_verified == false,
                   "auth seam: refresh parses the ROTATED pair (email_verified "
                   "tolerates the 0 int)");
        TEST_CHECK(fake.calls.size() == 1 &&
                       fake.calls.back().path == "/api/auth/refresh" &&
                       fake.calls.back().body ==
                           R"({"refresh_token":"rt-old"})",
                   "auth seam: refresh posts exactly once with the old token");
    }
    fake.calls.clear();
    fake.scripted =
        Http(401, R"({"error":"invalid","error_code":"AUTH_SESSION_EXPIRED"})");
    {
        AuthSessionData session;
        const AuthResult r = client.Refresh("rt-old", session);
        TEST_CHECK(!r.ok() && r.http_status == 401 &&
                       r.error_code == "AUTH_SESSION_EXPIRED",
                   "auth seam: a reuse-revoked refresh surfaces "
                   "AUTH_SESSION_EXPIRED (family kill is terminal)");
    }

    // Logout (fire-and-forget shape).
    fake.calls.clear();
    fake.scripted = Http(200, R"({"success":true})");
    {
        const AuthResult r = client.Logout("rt-new");
        TEST_CHECK(r.ok() && fake.calls.size() == 1 &&
                       fake.calls.back().path == "/api/auth/logout" &&
                       fake.calls.back().method == "POST",
                   "auth seam: logout posts exactly once");
    }

    // Preferences: D1 path, GET read + PUT write, strict bool body.
    fake.calls.clear();
    fake.scripted = Http(200, R"({"news":true})");
    {
        bool news = false;
        const AuthResult r = client.GetPreferences("jwt-new", news);
        TEST_CHECK(r.ok() && news == true &&
                       fake.calls.size() == 1 &&
                       fake.calls.back().path == "/api/users/me/preferences" &&
                       fake.calls.back().method == "GET" &&
                       fake.calls.back().bearer == "jwt-new",
                   "auth seam D1: GET /api/users/me/preferences with the bearer");
    }
    fake.calls.clear();
    fake.scripted = Http(200, R"({"news":false})");
    {
        bool news = true;
        const AuthResult r = client.PutPreferences("jwt-new", true, news);
        TEST_CHECK(r.ok() && news == false &&
                       fake.calls.size() == 1 &&
                       fake.calls.back().path == "/api/users/me/preferences" &&
                       fake.calls.back().method == "PUT" &&
                       fake.calls.back().body == R"({"news":true})",
                   "auth seam D1: PUT /api/users/me/preferences with "
                   "{\"news\":true} and the strict-bool answer parsed");
    }

    // Resend verification + password reset paths (30-min TTL server-side, D2).
    fake.calls.clear();
    fake.scripted = Http(200, R"({"success":true})");
    {
        const AuthResult a = client.ResendVerification("user@example.com");
        const AuthResult b = client.PasswordResetRequest("user@example.com");
        TEST_CHECK(a.ok() && b.ok() && fake.calls.size() == 2 &&
                       fake.calls[0].path == "/api/auth/resend-verification" &&
                       fake.calls[1].path == "/api/auth/password-reset/request",
                   "auth seam: resend + reset hit their exact routes, one call each");
    }

    // Transport failure + tolerant parsers.
    {
        FakeAuthTransport down;
        down.scripted = AuthTransportResponse{}; // status 0
        AuthClient down_client(down);
        AuthSessionData session;
        const AuthResult r = down_client.Login("a@b.co", "pw", session);
        TEST_CHECK(r.transport_failed && !r.ok() && down.calls.size() == 1,
                   "auth seam: a transport failure is NOT retried");
    }
    {
        AuthSessionData s;
        TEST_CHECK(ParseSessionJson(
                       R"({"user":{"id":1,"email":"e@x.io","name":"n","avatar_url":null,"email_verified":"1"},"token":"t","refresh_token":"r"})",
                       s) &&
                       s.user.email_verified == true,
                   "auth seam: email_verified tolerates the \"1\" string");
        TEST_CHECK(ParseSessionJson(
                       R"({"user":{"id":1,"email":"e@x.io","name":"n","avatar_url":null,"email_verified":true},"token":"t","refresh_token":"r"})",
                       s) &&
                       s.user.email_verified == true,
                   "auth seam: email_verified tolerates the bool");
        TEST_CHECK(ParseSessionJson(
                       R"({"user":{"id":1,"email":"e@x.io","name":"n","avatar_url":null,"email_verified":0},"token":"t","refresh_token":"r"})",
                       s) &&
                       s.user.email_verified == false,
                   "auth seam: email_verified 0 reads as unverified");
        TEST_CHECK(!ParseSessionJson(R"({"token":"t"})", s),
                   "auth seam: a session without refresh_token/user fails closed");
        TEST_CHECK(ParseErrorCodeJson(R"({"error":"link_required","email":"x"})") ==
                       "link_required",
                   "auth seam: the 409 link_required error code is extracted");
        TEST_CHECK(JsonEscape("a\"b\\c\nd") == "a\\\"b\\\\c\\nd",
                   "auth seam: JSON string escaping covers quote/backslash/newline");
    }

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] AuthHttpTransport seam completed." << std::endl;
    } else {
        std::cout << "[FAIL] AuthHttpTransport seam: "
                  << (g_failed_count - failures_before) << " check(s) failed."
                  << std::endl;
    }
}

// (4) -----------------------------------------------------------------------
void TestAccountStoreRoundTrip() {
    std::cout << "[RUN] Testing account_store DPAPI round-trip + hardening pins..."
              << std::endl;
    const int failures_before = g_failed_count;
    using namespace emebalachat::account;

    // Test-only entropy (the production constant stays L"Emebala.FamilyAuth.v1").
    SetSessionEntropyOverrideForTest(L"Emebala.TestEntropy.261226");

    const std::filesystem::path root =
        std::filesystem::temp_directory_path() /
        ("emebala_account_auth_test_" + std::to_string(::GetCurrentProcessId()));
    std::error_code ec;
    std::filesystem::create_directories(root, ec);
    const std::filesystem::path file = root / L"account_session.json";

    SessionData data;
    data.token = std::string("jwt-value-0123456789");
    data.refresh_token = std::string("refresh-value-0123456789");
    data.user.id = 42;
    data.user.email = std::string("roundtrip@example.com");
    data.user.name = std::string("Round Trip");
    data.user.avatar_url = std::string("https://example.com/a.png");
    data.user.email_verified = true;

    TEST_CHECK(WriteSession(file, data), "store: the envelope writes");
    {
        // The written document is a JSON envelope whose payload is DPAPI
        // ciphertext, never plaintext credentials.
        std::ifstream in(file, std::ios::binary);
        std::string doc((std::istreambuf_iterator<char>(in)),
                        std::istreambuf_iterator<char>());
        TEST_CHECK(doc.find("\"schema_version\":1") != std::string::npos &&
                       doc.find("\"payload_dpapi_b64\"") != std::string::npos &&
                       doc.find("roundtrip@example.com") == std::string::npos &&
                       doc.find("jwt-value") == std::string::npos,
                   "store: the envelope seals the payload (no plaintext email "
                   "or token on disk)");
    }

    SessionEnvelope env;
    TEST_CHECK(ReadSession(file, env) == SessionReadOutcome::Ok &&
                   env.schema_version == kSessionSchemaVersion &&
                   env.updated_by == kSessionUpdatedBy &&
                   env.updated_at_ms > 0 &&
                   env.payload.token == data.token &&
                   env.payload.refresh_token == data.refresh_token &&
                   env.payload.user.email == data.user.email &&
                   env.payload.user.id == 42 &&
                   env.payload.user.email_verified == true,
               "store: the DPAPI round-trip restores every field "
               "(test entropy override)");
    TEST_CHECK(env.api_origin == std::string("https://") + kApiHost,
               "store: the envelope stamps this build's api_origin");

    // Missing file -> Missing (the normal Guest read).
    const std::filesystem::path absent = root / L"absent.json";
    TEST_CHECK(ReadSession(absent, env) == SessionReadOutcome::Missing,
               "store: an absent file reads Missing, not an error");

    // 64 KiB document cap: an over-cap payload refuses to write.
    {
        SessionData big;
        big.token = std::string(70 * 1024, 'T');
        big.refresh_token = "r";
        big.user.email = "big@example.com";
        const std::filesystem::path big_file = root / L"big.json";
        TEST_CHECK(!WriteSession(big_file, big),
                   "store: a payload that would exceed the 64 KiB cap is refused");
    }

    // Foreign api_origin fails closed.
    {
        const std::filesystem::path foreign = root / L"foreign.json";
        {
            std::ofstream out(foreign, std::ios::binary);
            out << R"({"schema_version":1,"api_origin":"https://evil.example",)"
                << R"("updated_at_ms":1,"updated_by":"x","payload_dpapi_b64":"AAAA"})";
        }
        TEST_CHECK(ReadSession(foreign, env) == SessionReadOutcome::OriginMismatch,
                   "store: a foreign api_origin reads OriginMismatch (fail closed)");
    }

    TEST_CHECK(ClearSession(file) &&
                   ReadSession(file, env) == SessionReadOutcome::Missing,
               "store: ClearSession deletes the file (Guest)");

    SetSessionEntropyOverrideForTest(nullptr);

    // Hardening source pins.
    const std::string store_src = LoadSource(L"src\\account_store.cpp");
    const std::string store_hpp = LoadSource(L"src\\account_store.hpp");
    const std::string const_hpp = LoadSource(L"src\\account_constants.hpp");
    TEST_CHECK(store_src.find("SE_DACL_PROTECTED") != std::string::npos &&
                   store_src.find("PROTECTED") != std::string::npos,
               "store pin: the DACL is explicitly protected (SE_DACL_PROTECTED)");
    TEST_CHECK(store_src.find("CRYPTPROTECT_UI_FORBIDDEN") != std::string::npos &&
                   store_src.find("CRYPTPROTECT_LOCAL_MACHINE") == std::string::npos,
               "store pin: UI-forbidden DPAPI, NEVER CRYPTPROTECT_LOCAL_MACHINE");
    TEST_CHECK(store_src.find("FILE_FLAG_OPEN_REPARSE_POINT") != std::string::npos &&
                   store_src.find("PathChainHasReparsePoint") != std::string::npos,
               "store pin: reparse-point refusal on open AND on the path chain");
    TEST_CHECK(store_src.find("MOVEFILE_WRITE_THROUGH") != std::string::npos &&
                   store_src.find("FlushFileBuffers") != std::string::npos,
               "store pin: flush + atomic MoveFileExW swap (OneDrive backoff)");
    TEST_CHECK(store_src.find("WAIT_ABANDONED") != std::string::npos,
               "store pin: WAIT_ABANDONED counts as acquired on the session mutex");
    TEST_CHECK(store_hpp.find("SessionMutex") != std::string::npos,
               "store pin: the cross-process session mutex exists");
    TEST_CHECK(const_hpp.find("Emebala.FamilyAuth.v1") != std::string::npos &&
                   const_hpp.find("Local\\\\Emebala_AccountSession_") !=
                       std::string::npos,
               "store pin: the DPAPI entropy + mutex prefix are the pinned constants");
    TEST_CHECK(const_hpp.find("account_session.json") != std::string::npos,
               "store pin: the store path is the shared Common envelope");
    TEST_CHECK(LoadSource(L"src\\config.cpp").find("account_session") ==
                       std::string::npos,
               "store pin: config.cpp never touches the session file "
               "(tokens never land in config.json)");

    std::error_code ec2;
    std::filesystem::remove_all(root, ec2);

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] account_store round-trip + pins completed."
                  << std::endl;
    } else {
        std::cout << "[FAIL] account_store round-trip + pins: "
                  << (g_failed_count - failures_before) << " check(s) failed."
                  << std::endl;
    }
}

// (5) -----------------------------------------------------------------------
void TestAccountManagerRaceProtocol() {
    std::cout << "[RUN] Testing account_manager race protocol tables..." << std::endl;
    const int failures_before = g_failed_count;
    using emebalachat::account::AccountManager;

    // Step 2-4 classification (pre-refresh).
    TEST_CHECK(AccountManager::ClassifyRefreshRace(false, false) ==
                       AccountManager::RefreshRaceAction::SignedOut &&
                   AccountManager::ClassifyRefreshRace(false, true) ==
                       AccountManager::RefreshRaceAction::SignedOut,
               "race: a deleted store file -> SignedOut (Guest)");
    TEST_CHECK(AccountManager::ClassifyRefreshRace(true, false) ==
                       AccountManager::RefreshRaceAction::AdoptSibling,
               "race: a sibling-rotated disk token -> AdoptSibling with NO "
               "/api/auth/refresh call (protects the family_id)");
    TEST_CHECK(AccountManager::ClassifyRefreshRace(true, true) ==
                       AccountManager::RefreshRaceAction::Refresh,
               "race: disk token == failed token -> POST /api/auth/refresh");

    // Post-refresh write decision (same mutex hold).
    TEST_CHECK(AccountManager::ClassifyPostRefresh(false, false, false) ==
                       AccountManager::PostRefreshAction::SignedOut,
               "race: the file vanished mid-refresh -> SignedOut");
    TEST_CHECK(AccountManager::ClassifyPostRefresh(true, true, false) ==
                       AccountManager::PostRefreshAction::AdoptSibling &&
                   AccountManager::ClassifyPostRefresh(true, false, true) ==
                       AccountManager::PostRefreshAction::AdoptSibling,
               "race: any disk movement (token OR updated_at_ms) -> adopt, "
               "never overwrite (mtime is never consulted)");
    TEST_CHECK(AccountManager::ClassifyPostRefresh(true, false, false) ==
                       AccountManager::PostRefreshAction::WriteRotated,
               "race: an unchanged disk -> atomically write the rotated pair");

    // JWT skew parser (pure; drives the 120 s refresh gate).
    {
        const std::string payload = R"({"exp":1700000000,"sub":"1"})";
        std::string b64;
        {
            std::vector<std::uint8_t> bytes(payload.begin(), payload.end());
            b64 = emebalachat::account::oauth::B64UrlNoPad(bytes.data(),
                                                           bytes.size());
        }
        const std::string jwt = "eyJhbGciOiJIUzI1NiJ9." + b64 + ".sig";
        TEST_CHECK(AccountManager::JwtExpirySeconds(jwt) == 1700000000,
                   "race: JwtExpirySeconds decodes the exp claim");
        TEST_CHECK(AccountManager::JwtExpirySeconds("garbage") == 0 &&
                       AccountManager::JwtExpirySeconds("") == 0 &&
                       AccountManager::JwtExpirySeconds("a.!!!.c") == 0,
                   "race: a malformed JWT reads 0 (no refresh scheduled by a lie)");
        const std::string no_exp = R"({"sub":"1"})";
        std::string b64_no;
        {
            std::vector<std::uint8_t> bytes(no_exp.begin(), no_exp.end());
            b64_no = emebalachat::account::oauth::B64UrlNoPad(bytes.data(),
                                                              bytes.size());
        }
        TEST_CHECK(AccountManager::JwtExpirySeconds("h." + b64_no + ".s") == 0,
                   "race: a payload without exp reads 0");
    }

    // The single-flight refresh holds the gate across the network call (D4).
    const std::string mgr_src = LoadSource(L"src\\account_manager.cpp");
    TEST_CHECK(mgr_src.find("SessionMutex guard(path)") != std::string::npos &&
                   mgr_src.find("client.Refresh(env.payload.refresh_token") !=
                       std::string::npos,
               "race D4: the refresh POST runs while the SessionMutex guard "
               "is alive (held across re-read + refresh + write)");
    TEST_CHECK(mgr_src.find("post.updated_at_ms != env.updated_at_ms") !=
                   std::string::npos,
               "race D4: the post-refresh compare uses updated_at_ms, never mtime");

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] account_manager race protocol completed."
                  << std::endl;
    } else {
        std::cout << "[FAIL] account_manager race protocol: "
                  << (g_failed_count - failures_before) << " check(s) failed."
                  << std::endl;
    }
}

// (6) -----------------------------------------------------------------------
void TestAccountLoggingBan() {
    std::cout << "[RUN] Testing the SEC-03 hard logging ban (source scan)..."
              << std::endl;
    const int failures_before = g_failed_count;

    const wchar_t* files[] = {
        L"src\\google_loopback_oauth.cpp", L"src\\auth_client.cpp",
        L"src\\account_store.cpp",         L"src\\account_manager.cpp",
        L"src\\ui\\account_auth_dialog.cpp",
    };
    // Values that must NEVER appear on a DIAG line (opaque shape codes only).
    const char* banned[] = {
        "auth_url",     "code_verifier", "refresh_token", "id_token",
        "Authorization", "Bearer",       "nonce",         "pkce",
        "password",     "email",         "jwt",           "JWT",
        "state=",       "code=",         "@",
    };
    for (const wchar_t* rel : files) {
        const std::string src = LoadSource(rel);
        TEST_CHECK(!src.empty(), "logging ban: the module source resolves");
        std::size_t pos = 0;
        int diag_lines = 0;
        int violations = 0;
        while ((pos = src.find("DIAG_", pos)) != std::string::npos) {
            // 6-seat remediation LOW: scan to the statement terminator ';'
            // (the macro call's end), not just the first physical line — a
            // multi-line DIAG_F is one statement, and trailing code on the
            // same line is not part of the log call.
            const std::size_t semi = src.find(';', pos);
            if (semi == std::string::npos) break;
            const std::string line = src.substr(pos, semi - pos + 1);
            ++diag_lines;
            for (const char* token : banned) {
                if (line.find(token) != std::string::npos) {
                    ++violations;
                    break;
                }
            }
            pos = semi + 1;
        }
        TEST_CHECK(diag_lines > 0,
                   "logging ban: the module actually emits shape-only DIAG lines");
        TEST_CHECK(violations == 0,
                   "logging ban: zero banned identifiers on any DIAG line "
                   "(SEC-03 hard ban holds even with content logging on)");
    }

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] SEC-03 logging ban scan completed." << std::endl;
    } else {
        std::cout << "[FAIL] SEC-03 logging ban scan: "
                  << (g_failed_count - failures_before) << " check(s) failed."
                  << std::endl;
    }
}

// (7) -----------------------------------------------------------------------
void TestAccountFlagOffZeroSurface() {
    std::cout << "[RUN] Testing flag-off zero-surface pins..." << std::endl;
    const int failures_before = g_failed_count;

    const std::string main_src = LoadSource(L"src\\main.cpp");
    const std::string hub_src = LoadSource(L"src\\ui\\settings_hub_window.cpp");
    const std::string mgr_src = LoadSource(L"src\\account_manager.cpp");
    const std::string dlg_src = LoadSource(L"src\\ui\\account_auth_dialog.cpp");

    // The ONE dialog open is behind the flag gate in ControllerWndProc.
    {
        const std::size_t handler =
            main_src.find("kMsgOpenAccountDialog");
        TEST_CHECK(handler != std::string::npos,
                   "flag: the kMsgOpenAccountDialog handler exists in main.cpp");
        const std::size_t gate =
            main_src.find("g_account_auth_flag && g_account_auth_flag()");
        const std::size_t open = main_src.find("ShowAccountAuthDialog(");
        TEST_CHECK(gate != std::string::npos && open != std::string::npos &&
                       gate < open,
                   "flag: the readiness gate is evaluated BEFORE "
                   "ShowAccountAuthDialog (flag OFF = no dialog)");
    }

    // The hub's sign-in button only defers through the injected action; the
    // status renderer disables the entry while the flag is OFF.
    TEST_CHECK(hub_src.find("RunAction(dlg, st, st->actions.open_account_auth)") !=
                       std::string::npos &&
                   hub_src.find("(flag_on && !acc.signed_in && !acc.busy)") !=
                       std::string::npos,
               "flag: the Hub Tab 4 sign-in entry is disabled while the flag "
               "is OFF (calm disabled card, zero surface)");

    // Every manager request bails while disabled (no worker, no network).
    {
        std::size_t pos = 0;
        int gated = 0;
        const std::string needle = "if (!enabled_) return;";
        while ((pos = mgr_src.find(needle, pos)) != std::string::npos) {
            ++gated;
            pos += needle.size();
        }
        TEST_CHECK(gated >= 8,
                   "flag: all eight account_manager requests are gated on "
                   "enabled_ (no network / no listener when OFF)");
    }

    // The dialog itself opens no listener, no HTTP client, no hotkey.
    TEST_CHECK(dlg_src.find("RunLoopbackAuthorization") == std::string::npos &&
                   dlg_src.find("WinHttp") == std::string::npos &&
                   dlg_src.find("WSAStartup") == std::string::npos,
               "flag: the auth dialog constructs no network surface of its own");
    const wchar_t* new_files[] = {
        L"src\\google_loopback_oauth.cpp", L"src\\google_loopback_oauth.hpp",
        L"src\\auth_client.cpp",           L"src\\auth_client.hpp",
        L"src\\account_store.cpp",         L"src\\account_store.hpp",
        L"src\\account_manager.cpp",       L"src\\account_manager.hpp",
        L"src\\ui\\account_auth_dialog.cpp", L"src\\ui\\account_auth_dialog.hpp",
    };
    for (const wchar_t* rel : new_files) {
        const std::string src = LoadSource(rel);
        TEST_CHECK(src.find("RegisterHotKey") == std::string::npos,
                   "flag: no account module registers a global hotkey");
    }

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] flag-off zero-surface pins completed." << std::endl;
    } else {
        std::cout << "[FAIL] flag-off zero-surface pins: "
                  << (g_failed_count - failures_before) << " check(s) failed."
                  << std::endl;
    }
}

// (8) -----------------------------------------------------------------------
void TestAccountI18nPins() {
    std::cout << "[RUN] Testing account i18n sentinel pins..." << std::endl;
    const int failures_before = g_failed_count;
    using emebalachat::StringId;
    using emebalachat::I18n;
    using emebalachat::UiLocale;

    volatile int enum_count = static_cast<int>(StringId::EnumCount);
    volatile int first = static_cast<int>(StringId::AccountAuthDisabled);
    volatile int last = static_cast<int>(StringId::AuthResetSentExpiry);
    volatile int no_match = static_cast<int>(StringId::LanguageSearchNoMatch);
    volatile int explain_last = static_cast<int>(StringId::ExplainModeContext);
    // 261230: EnumCount is 492 after the five 261230 tail ids + the two
    // prompt-reference ids.
    TEST_CHECK(enum_count == 492,
               "account i18n: StringId::EnumCount is 492 (435 + the 2 FIX-1 F1 "
               "supporter-notice ids + the later 261230 tail ids)");
    TEST_CHECK(first == explain_last + 1 && last - first == 29 &&
                   last + 1 == static_cast<int>(StringId::TelemetryConsentTitle) &&
                   static_cast<int>(StringId::TelemetryPreviewTitle) == static_cast<int>(StringId::TelemetryConsentTitle) + 16 &&
                   static_cast<int>(StringId::TelemetryPreviewTitle) + 1 == static_cast<int>(StringId::SupporterNoticeTitle) &&
                   static_cast<int>(StringId::SupporterNoticeBody) + 1 == static_cast<int>(StringId::OpenAiSectionConnection) && static_cast<int>(StringId::OpenAiSectionConnection) + 1 == static_cast<int>(StringId::OpenAiSectionTranslateModel) && static_cast<int>(StringId::OpenAiSectionTranslateModel) + 1 == static_cast<int>(StringId::OpenAiSectionExplainModel) && static_cast<int>(StringId::OpenAiSectionExplainModel) + 1 == static_cast<int>(StringId::OpenAiExplainModelLabel) && static_cast<int>(StringId::OpenAiExplainModelLabel) + 1 == static_cast<int>(StringId::OpenAiExplainModelSameAsTranslate) && static_cast<int>(StringId::OpenAiExplainModelSameAsTranslate) + 1 == static_cast<int>(StringId::OpenAiExplainModelHint) && static_cast<int>(StringId::OpenAiExplainModelHint) + 1 == static_cast<int>(StringId::OpenAiSectionParameters) && static_cast<int>(StringId::OpenAiSectionParameters) + 48 == enum_count,
               "account i18n: the 30 ids are contiguous at the enum tail "
               "(AccountAuthDisabled .. AuthResetSentExpiry) and the 2 FIX-1 F1 "
               "ids close the tail");
    TEST_CHECK(enum_count - 280 == no_match,
               "account i18n: the P5 sentinel re-derives to EnumCount - 280");

    // Every new id resolves non-empty in KO and EN (authored, not defaulted).
    const UiLocale before = I18n::GetCurrentLocale();
    for (const UiLocale loc : {UiLocale::Korean, UiLocale::English}) {
        I18n::SetLocale(loc);
        for (int id = first; id <= last; ++id) {
            const std::wstring text =
                I18n::Get(static_cast<StringId>(id));
            if (text.empty()) {
                TEST_CHECK(false, "account i18n: a new id resolved empty");
                break;
            }
        }
    }
    I18n::SetLocale(before);
    // The flag-OFF card is a real sentence in both authored locales.
    I18n::SetLocale(UiLocale::Korean);
    const std::wstring ko_card = I18n::Get(StringId::AccountAuthDisabled);
    I18n::SetLocale(UiLocale::English);
    const std::wstring en_card = I18n::Get(StringId::AccountAuthDisabled);
    I18n::SetLocale(before);
    TEST_CHECK(ko_card.find(L"로그인") != std::wstring::npos &&
                   en_card == L"Account sign-in is not available yet.",
               "account i18n: the disabled card is authored KO/EN "
               "(never a hard-coded English sentence in the hub)");

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] account i18n sentinel pins completed." << std::endl;
    } else {
        std::cout << "[FAIL] account i18n sentinel pins: "
                  << (g_failed_count - failures_before) << " check(s) failed."
                  << std::endl;
    }
}

// (9) -----------------------------------------------------------------------
void TestAccountDialogTemplate() {
    std::cout << "[RUN] Testing the auth dialog template byte-walk..." << std::endl;
    const int failures_before = g_failed_count;

    volatile int item_count = kAuthDialogItemCount;
    TEST_CHECK(item_count == 22,
               "auth dialog: the template declares exactly 22 items "
               "(17 + the Terms/Privacy link buttons + the 3 FIX-1 F1 "
               "supporter-card controls)");

    emebalachat::TemplateBuilder tb;
    tb.Begin(L"probe", 300, 186, kAuthDialogItemCount);
    emebalachat::BuildAccountAuthTemplate(tb);
    const BYTE* base = reinterpret_cast<const BYTE*>(tb.Get());
    TEST_CHECK(base != nullptr, "auth dialog: the template buffer is non-null");
    if (base != nullptr) {
        const WORD cdit = ReadWordLocal(base, 8);
        TEST_CHECK(cdit == kAuthDialogItemCount,
                   "auth dialog: the emitted cdit matches kAuthDialogItemCount");
        // Walk the items (same layout math as the gguf activation byte-walk).
        size_t off = 18;  // header: style(4) exstyle(4) cdit(2) x y cx cy
        off += 2;         // menu
        off += 2;         // windowClass
        off += 2 * (1 + std::wstring(L"probe").size());
        off += 2;         // pointsize
        off += 2 * (1 + std::wstring(L"Segoe UI").size());
        bool saw_ok = false;
        bool saw_cancel = false;
        int items = 0;
        bool walk_ok = true;
        for (WORD i = 0; i < cdit && walk_ok; ++i) {
            off += (4 - off % 4) % 4;
            if (off + 22 > tb.size()) {
                walk_ok = false;
                break;
            }
            const WORD id = ReadWordLocal(base, off + 16);
            size_t toff = off + 22;
            ReadStringLocal(base, &toff);
            if (id == IDOK) saw_ok = true;
            if (id == IDCANCEL) saw_cancel = true;
            ++items;
            off = toff + 2; // creation-data count WORD
        }
        TEST_CHECK(walk_ok && items == cdit,
                   "auth dialog: every template item walks cleanly");
        TEST_CHECK(saw_ok && saw_cancel,
                   "auth dialog: IDOK (submit) and IDCANCEL (cancel) exist");
    }

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] auth dialog template byte-walk completed."
                  << std::endl;
    } else {
        std::cout << "[FAIL] auth dialog template byte-walk: "
                  << (g_failed_count - failures_before) << " check(s) failed."
                  << std::endl;
    }
}


// (10) ----------------------------------------------------------------------
void TestAccountConfigRoundTrip() {
    std::cout << "[RUN] Testing account config key round-trip..." << std::endl;
    const int failures_before = g_failed_count;
    using emebalachat::AppConfig;

    std::error_code ec;
    const std::filesystem::path base =
        std::filesystem::temp_directory_path() /
        ("emebala_account_cfg_" + std::to_string(::GetCurrentProcessId()));
    std::filesystem::create_directories(base, ec);
    const std::filesystem::path cfg = base / "config.json";

    // (a) absent key -> the compile-time defaults (FIX-1 F1: the readiness
    // flag now seeds ON with the account surface live; the news opt-in
    // still seeds OFF).
    {
        std::ofstream out(cfg, std::ios::binary);
        out << "{}\n";
        out.close();
        AppConfig c;
        TEST_CHECK(c.LoadFromFile(cfg), "cfg: an empty config loads");
        const auto snap = c.GetSnapshot();
        TEST_CHECK(snap.account_auth_enabled && !snap.account_news_optin,
                   "cfg: absent account keys read auth=TRUE (default since "
                   "v0.10.14 FIX-1 F1) and news=FALSE (absent-safe)");
    }

    // (b) both values true persist + snapshot parity.
    {
        AppConfig c;
        TEST_CHECK(c.LoadFromFile(cfg), "cfg: reload for the true write");
        c.SetAccountAuthEnabled(true);
        c.SetAccountNewsOptin(true);
        TEST_CHECK(c.SaveToFile(cfg), "cfg: SaveToFile persists both keys");
        AppConfig re;
        TEST_CHECK(re.LoadFromFile(cfg), "cfg: reload after the true write");
        const auto snap = re.GetSnapshot();
        TEST_CHECK(snap.account_auth_enabled && snap.account_news_optin,
                   "cfg: both keys survive serialize -> deserialize as true");
        TEST_CHECK(re.GetSnapshot().account_auth_enabled &&
                       re.GetSnapshot().account_news_optin,
                   "cfg: GetSnapshot parity with the loaded members");
    }

    // (c) both values false persist (sticky keys, not absent-keys).
    {
        AppConfig c;
        TEST_CHECK(c.LoadFromFile(cfg), "cfg: reload for the false write");
        c.SetAccountAuthEnabled(false);
        c.SetAccountNewsOptin(false);
        TEST_CHECK(c.SaveToFile(cfg), "cfg: SaveToFile persists the false pair");
        AppConfig re;
        TEST_CHECK(re.LoadFromFile(cfg), "cfg: reload after the false write");
        const auto snap = re.GetSnapshot();
        TEST_CHECK(!snap.account_auth_enabled && !snap.account_news_optin,
                   "cfg: both keys persist as false (no resurrection)");
    }

    // (d) a legacy file that predates the keys -> the compile-time defaults
    // (downgrade-safe; FIX-1 F1: auth reads TRUE, news reads FALSE).
    {
        std::ofstream out(cfg, std::ios::binary);
        out << "{\n  \"engine_type\": \"local\"\n}\n";
        out.close();
        AppConfig c;
        TEST_CHECK(c.LoadFromFile(cfg), "cfg: a legacy config loads");
        const auto snap = c.GetSnapshot();
        TEST_CHECK(snap.account_auth_enabled && !snap.account_news_optin,
                   "cfg: a pre-account config reads auth=TRUE (F1 default) and "
                   "news=FALSE");
    }

    std::filesystem::remove_all(base, ec);
    if (g_failed_count == failures_before) {
        std::cout << "[PASS] account config round-trip completed." << std::endl;
    } else {
        std::cout << "[FAIL] account config round-trip: "
                  << (g_failed_count - failures_before) << " check(s) failed."
                  << std::endl;
    }
}

// (11) ----------------------------------------------------------------------
void TestAccountDialogCounterBehavior() {
    std::cout << "[RUN] Testing the live {n}/256 password counter..." << std::endl;
    const int failures_before = g_failed_count;

    HWND dlg = emebalachat::CreateAccountAuthDialogForTest();
    TEST_CHECK(dlg != nullptr, "counter: the hidden test dialog is created");
    if (dlg != nullptr) {
        TEST_CHECK(emebalachat::SetAccountAuthPasswordForTest(dlg, L"abc"),
                   "counter: the password EDIT accepts text");
        TEST_CHECK(emebalachat::ReadAccountAuthCounterForTest(dlg) == L"3/256",
                   "counter: typing 3 code points moves the counter to 3/256 "
                   "(EN_CHANGE -> UpdateCounter wiring)");
        emebalachat::SetAccountAuthPasswordForTest(dlg, L"");
        TEST_CHECK(emebalachat::ReadAccountAuthCounterForTest(dlg) == L"0/256",
                   "counter: clearing the EDIT resets the counter to 0/256");
        // A surrogate pair counts as ONE code point (surrogate-aware counter).
        // A surrogate pair counts as ONE code point (surrogate-aware
        // counter). Built from raw units — C++ forbids surrogate UCNs.
        const std::wstring emoji_pwd =
            std::wstring(L"a") + static_cast<wchar_t>(0xD83D) +
            static_cast<wchar_t>(0xDE00) + L"b";
        emebalachat::SetAccountAuthPasswordForTest(dlg, emoji_pwd.c_str());
        TEST_CHECK(emebalachat::ReadAccountAuthCounterForTest(dlg) == L"3/256",
                   "counter: a surrogate pair counts as a single code point");
        // Round-2 remediation #3 gate evidence: an emoji ALONE is 1 code point
        // (2 UTF-16 units), and 14 digits + that emoji is 15 code points —
        // the exact boundary the Create-mode 15..256 gate accepts. The gate
        // consumes CountCodePoints, the same function wired to EN_CHANGE.
        const std::wstring emoji_only =
            std::wstring(1, static_cast<wchar_t>(0xD83D)) +
            static_cast<wchar_t>(0xDE00);
        emebalachat::SetAccountAuthPasswordForTest(dlg, emoji_only.c_str());
        TEST_CHECK(emebalachat::ReadAccountAuthCounterForTest(dlg) == L"1/256",
                   "counter: an emoji counts as exactly 1 code point (2 UTF-16 units)");
        const std::wstring boundary_pwd =
            std::wstring(L"12345678901234") + emoji_only;
        emebalachat::SetAccountAuthPasswordForTest(dlg, boundary_pwd.c_str());
        TEST_CHECK(emebalachat::ReadAccountAuthCounterForTest(dlg) == L"15/256",
                   "counter: 14 digits + 1 emoji = 15 code points (the "
                   "Create-gate minimum counts the astral character correctly)");
        emebalachat::CloseAccountAuthDialogForTest();
        TEST_CHECK(!::IsWindow(dlg), "counter: the test dialog destroys cleanly");
    }

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] live password counter completed." << std::endl;
    } else {
        std::cout << "[FAIL] live password counter: "
                  << (g_failed_count - failures_before) << " check(s) failed."
                  << std::endl;
    }
}

// (12) ----------------------------------------------------------------------
void TestAccountRedirectPolicyPins() {
    std::cout << "[RUN] Testing the redirect-policy constant pins..." << std::endl;
    const int failures_before = g_failed_count;

    // 6-seat remediation #5 adjudication: winhttp.h (10.0.26100) pins
    // NEVER == 0 and ALWAYS == 2 — the old raw `= 0` literals were ALREADY
    // the NEVER policy; the seats' "0 means ALWAYS" claim is false. What
    // shipped instead: every site now uses the NAMED constant, so a reviewer
    // can never make that misreading again, plus these compile-time pins.
    static_assert(WINHTTP_OPTION_REDIRECT_POLICY_NEVER == 0,
                  "winhttp.h: NEVER is 0 (the seat's inverted-literal claim)");
    static_assert(WINHTTP_OPTION_REDIRECT_POLICY_ALWAYS == 2,
                  "winhttp.h: ALWAYS is 2, NOT 0");
    static_assert(WINHTTP_OPTION_REDIRECT_POLICY_DISALLOW_HTTPS_TO_HTTP == 1,
                  "winhttp.h: 1 is DISALLOW_HTTPS_TO_HTTP — setting the seat's "
                  "suggested value would WEAKEN the block (cross-host https "
                  "redirects allowed)");

    const wchar_t* files[] = {L"src\\auth_client.cpp", L"src\\google_translate.cpp",
                              L"src\\openai_compatible_client.cpp"};
    for (const wchar_t* rel : files) {
        const std::string src = LoadSource(rel);
        TEST_CHECK(!src.empty(), "redirect pin: the client source resolves");
        TEST_CHECK(src.find("DWORD redirect_policy = WINHTTP_OPTION_REDIRECT_POLICY_NEVER;") !=
                       std::string::npos,
                   "redirect pin: the client sets the NAMED NEVER constant");
        TEST_CHECK(src.find("redirect_policy_disable") == std::string::npos,
                   "redirect pin: the ambiguous redirect_policy_disable name is gone");
    }

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] redirect-policy constant pins completed."
                  << std::endl;
    } else {
        std::cout << "[FAIL] redirect-policy constant pins: "
                  << (g_failed_count - failures_before) << " check(s) failed."
                  << std::endl;
    }
}

// (13) ----------------------------------------------------------------------
void TestAccountConsentWindow() {
    std::cout << "[RUN] Testing the consent timestamp window..." << std::endl;
    const int failures_before = g_failed_count;
    using namespace emebalachat::account;

    const AuthConsent fresh = BuildDefaultConsent();
    const std::uint64_t t = ParseIso8601UtcSeconds(fresh.terms_accepted_at);
    TEST_CHECK(t > 0, "consent: BuildDefaultConsent stamps a parsable ISO-8601 UTC");
    TEST_CHECK(ConsentTimestampsWithinWindow(fresh, t),
               "consent: the stamped pair is inside the [now-86400, now+300] window");
    TEST_CHECK(!ConsentTimestampsWithinWindow(fresh, t + 86401ull),
               "consent: a stamp older than 24h falls OUT of the window");
    TEST_CHECK(!ConsentTimestampsWithinWindow(fresh, t - 301ull),
               "consent: a stamp more than 5 min in the future falls OUT");
    TEST_CHECK(ParseIso8601UtcSeconds("not-a-timestamp") == 0 &&
                   ParseIso8601UtcSeconds("") == 0 &&
                   ParseIso8601UtcSeconds("2026-13-40T99:99:99.999Z") == 0,
               "consent: malformed stamps parse to 0 (fail closed)");
    AuthConsent tampered = fresh;
    tampered.privacy_accepted_at = "2020-01-01T00:00:00.000Z";
    TEST_CHECK(!ConsentTimestampsWithinWindow(tampered, t),
               "consent: one stale field fails the whole block");

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] consent timestamp window completed." << std::endl;
    } else {
        std::cout << "[FAIL] consent timestamp window: "
                  << (g_failed_count - failures_before) << " check(s) failed."
                  << std::endl;
    }
}

// (14) ----------------------------------------------------------------------
void TestAccountHubTab4Visibility() {
    std::cout << "[RUN] Testing Hub Tab 4 account visibility..." << std::endl;
    const int failures_before = g_failed_count;
    namespace sh = emebalachat::settings_hub;

    // Pure ownership: every account control belongs to Tab 4.
    TEST_CHECK(sh::HubControlTab(sh::kIdAccountSection) == 4 &&
                   sh::HubControlTab(sh::kIdAccountStatus) == 4 &&
                   sh::HubControlTab(sh::kIdAccountSignIn) == 4 &&
                   sh::HubControlTab(sh::kIdAccountSignOut) == 4 &&
                   sh::HubControlTab(sh::kIdAccountReaderNotice) == 4 &&
                   sh::HubControlTab(sh::kIdAccountPortalBtn) == 4 &&
                   sh::HubControlTab(sh::kIdAccountGuestHint) == 4,
               "hub tab4: all seven account controls map to Tab 4");

    // Runtime: real hidden hub, TCN_SELCHANGE walk (the production path).
    emebalachat::AppConfig cfg;
    emebalachat::HubRuntimeState runtime;
    HWND hub = emebalachat::CreateSettingsHubForTest(cfg, runtime, HWND_MESSAGE);
    TEST_CHECK(hub != nullptr, "hub tab4: the headless hub is created");
    if (hub != nullptr) {
        const auto visible_bit = [](HWND root, WORD id) {
            HWND c = ::GetDlgItem(root, id);
            if (c == nullptr) return false;
            const LONG_PTR style = ::GetWindowLongPtrW(c, GWL_STYLE);
            return (style & WS_VISIBLE) != 0;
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

        // The hub opens on Tab 0 -> the account rows carry no WS_VISIBLE bit.
        TEST_CHECK(!visible_bit(hub, sh::kIdAccountStatus) &&
                       !visible_bit(hub, sh::kIdAccountSignIn) &&
                       !visible_bit(hub, sh::kIdAccountSignOut) &&
                       !visible_bit(hub, sh::kIdAccountPortalBtn) &&
                       !visible_bit(hub, sh::kIdAccountGuestHint),
                   "hub tab4: account rows are hidden while Tab 0 shows");
        select_tab(hub, 4);
        // 261230 (account differentiation): the Reader notice is PERMANENTLY
        // hidden (the portal button took its place), the portal button needs
        // signed-in (this suite runs Guest), and the signed-out hint shows
        // for a flag-ON guest (config default true).
        TEST_CHECK(visible_bit(hub, sh::kIdAccountStatus) &&
                       visible_bit(hub, sh::kIdAccountSignIn) &&
                       !visible_bit(hub, sh::kIdAccountReaderNotice) &&
                       !visible_bit(hub, sh::kIdAccountPortalBtn) &&
                       visible_bit(hub, sh::kIdAccountGuestHint),
                   "hub tab4: account rows appear on Tab 4 (TCN_SELCHANGE), "
                   "the Reader notice stays hidden and the guest hint shows");
        select_tab(hub, 0);
        TEST_CHECK(!visible_bit(hub, sh::kIdAccountStatus),
                   "hub tab4: the account rows hide again when Tab 0 returns");
        ::DestroyWindow(hub);
    }

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] Hub Tab 4 visibility completed." << std::endl;
    } else {
        std::cout << "[FAIL] Hub Tab 4 visibility: "
                  << (g_failed_count - failures_before) << " check(s) failed."
                  << std::endl;
    }
}

// (15) ----------------------------------------------------------------------
void TestAccountManagerBehavioral() {
    std::cout << "[RUN] Testing the manager race protocol end-to-end (injected transport)..."
              << std::endl;
    const int failures_before = g_failed_count;
    using namespace emebalachat::account;
    using account_auth_test_detail::FakeAuthTransport;
    using account_auth_test_detail::Http;

    std::error_code ec;
    const std::filesystem::path base =
        std::filesystem::temp_directory_path() /
        ("emebala_account_beh_" + std::to_string(::GetCurrentProcessId()));
    std::filesystem::create_directories(base, ec);
    const std::filesystem::path file = base / "account_session.json";

    FakeAuthTransport fake;
    AccountManager& mgr = AccountManager::Instance();
    mgr.SetTransportForTest(&fake);
    mgr.SetStorePathForTest(file);

    auto wait_idle = [&mgr](int timeout_ms) {
        for (int waited = 0; waited < timeout_ms; waited += 10) {
            if (!mgr.GetSnapshot().busy) return true;
            ::Sleep(10);
        }
        return !mgr.GetSnapshot().busy;
    };

    // Seed a stale session (jwt "jwt-A" has no parsable exp -> Start
    // schedules the single-flight refresh) and force the WRITE to fail, so
    // the first refresh exercises the no-divergence arm (remediation #2).
    SessionData seed;
    seed.token = std::string("jwt-A");
    seed.refresh_token = std::string("rt-A");
    seed.user.id = 1;
    seed.user.email = std::string("beh@emebala.test");
    seed.user.name = std::string("Behavior");
    TEST_CHECK(WriteSession(file, seed), "behavior: the seed session writes");
    SetWriteFailureForTest(true);
    fake.scripted = Http(200,
        R"({"user":{"id":1,"email":"beh@emebala.test","name":"B","avatar_url":null,"email_verified":1},"token":"jwt-B","refresh_token":"rt-B"})");

    mgr.Start(true);
    TEST_CHECK(wait_idle(10000), "behavior: the startup refresh completes");
    {
        const AccountSnapshot snap = mgr.GetSnapshot();
        TEST_CHECK(!snap.signed_in && snap.last_result == AccountOpResult::Generic,
                   "behavior: a failed rotated-write clears memory to Guest "
                   "with an explicit Generic result (no divergence)");
        TEST_CHECK(fake.calls.size() == 1 &&
                       fake.calls[0].path == "/api/auth/refresh",
                   "behavior: exactly one refresh POST happened");
    }
    {
        SessionEnvelope env;
        TEST_CHECK(ReadSession(file, env) == SessionReadOutcome::Ok &&
                       env.payload.refresh_token == "rt-A",
                   "behavior: the DISK pair is untouched (still rt-A) after "
                   "the failed write — memory and disk cannot disagree");
    }

    // Re-establish SignedIn from the intact disk pair, refresh for real.
    SetWriteFailureForTest(false);
    mgr.AdoptStoreForTest();
    TEST_CHECK(mgr.GetSnapshot().signed_in,
               "behavior: AdoptStoreForTest reloads the disk pair into memory");
    fake.scripted = Http(200,
        R"({"user":{"id":1,"email":"beh@emebala.test","name":"B","avatar_url":null,"email_verified":1},"token":"jwt-C","refresh_token":"rt-C"})");
    mgr.RequestRefresh();
    TEST_CHECK(wait_idle(10000), "behavior: the second refresh completes");
    TEST_CHECK(mgr.GetSnapshot().signed_in && fake.calls.size() == 2,
               "behavior: a matching disk token refreshes over the wire "
               "(call count 1 -> 2)");

    // Sibling adoption: the store moves (rt-C -> rt-D) between our refreshes;
    // the next refresh must ADOPT without any network call (family_id safety).
    SessionData sibling;
    sibling.token = std::string("jwt-D");
    sibling.refresh_token = std::string("rt-D");
    sibling.user.id = 1;
    sibling.user.email = std::string("beh@emebala.test");
    TEST_CHECK(WriteSession(file, sibling), "behavior: the sibling pair writes");
    mgr.RequestRefresh();
    TEST_CHECK(wait_idle(10000), "behavior: the adopt refresh completes");
    TEST_CHECK(mgr.GetSnapshot().signed_in && fake.calls.size() == 2,
               "behavior: sibling rotation is ADOPTED with zero network calls "
               "(the D4 no-/refresh-with-stale-token rule)");

    // File deleted -> Guest (no network).
    std::filesystem::remove(file, ec);
    mgr.RequestRefresh();
    TEST_CHECK(wait_idle(10000), "behavior: the deleted-store refresh completes");
    TEST_CHECK(!mgr.GetSnapshot().signed_in && fake.calls.size() == 2,
               "behavior: a deleted store file -> Guest with zero network calls");

    // Shutdown joins the worker cleanly (also proves the atomic stopping_
    // wake-up: no hang).
    mgr.Shutdown();
    mgr.SetStorePathForTest(std::filesystem::path{});
    mgr.SetTransportForTest(nullptr);

    std::filesystem::remove_all(base, ec);
    if (g_failed_count == failures_before) {
        std::cout << "[PASS] manager behavioral race protocol completed."
                  << std::endl;
    } else {
        std::cout << "[FAIL] manager behavioral race protocol: "
                  << (g_failed_count - failures_before) << " check(s) failed."
                  << std::endl;
    }
}


// (16) ----------------------------------------------------------------------
void TestAccountRound2Remediation() {
    std::cout << "[RUN] Testing round-2 remediation pins (shutdown/scrub/order)..."
              << std::endl;
    const int failures_before = g_failed_count;

    // ---- #1: Shutdown stores + notifies UNDER queue_mu_ ------------------
    {
        const std::string mgr = LoadSource(L"src\\account_manager.cpp");
        const std::size_t fn = mgr.find("void AccountManager::Shutdown() {");
        const std::size_t end = mgr.find("// ---- requests", fn);
        TEST_CHECK(fn != std::string::npos && end != std::string::npos &&
                       end > fn,
                   "round2 #1: the Shutdown body is locatable");
        const std::string region = mgr.substr(fn, end - fn);
        const std::size_t lock_at = region.find(
            "std::lock_guard<std::mutex> lock(queue_mu_);");
        const std::size_t store_at = region.find("stopping_.store(");
        const std::size_t notify_at = region.find("queue_cv_.notify_all();");
        const std::size_t join_at = region.find("worker_.join()");
        TEST_CHECK(lock_at != std::string::npos && store_at != std::string::npos &&
                       notify_at != std::string::npos && join_at != std::string::npos &&
                       lock_at < store_at && store_at < notify_at &&
                       notify_at < join_at,
                   "round2 #1: Shutdown takes queue_mu_ BEFORE the "
                   "stopping_ store, and the notify_all lands inside that "
                   "same critical section before join (no lost wakeup)");
    }

    // ---- #5: RAII plaintext scrubbers in every envelope scope -----------
    {
        const std::string mgr = LoadSource(L"src\\account_manager.cpp");
        const std::size_t start_fn = mgr.find("void AccountManager::Start(");
        const std::size_t start_end = mgr.find("void AccountManager::Shutdown", start_fn);
        const std::string start_region =
            (start_fn != std::string::npos && start_end > start_fn)
                ? mgr.substr(start_fn, start_end - start_fn)
                : std::string{};
        TEST_CHECK(start_region.find("EnvelopeScrub env_scrub") !=
                       std::string::npos,
                   "round2 #5: Start()'s SessionEnvelope payload is covered "
                   "by the RAII scrubber");
        const std::size_t dr_fn = mgr.find("void AccountManager::DoRefresh(");
        const std::size_t dr_end = mgr.find("void AccountManager::DoPasswordReset", dr_fn);
        const std::string dr_region =
            (dr_fn != std::string::npos && dr_end > dr_fn)
                ? mgr.substr(dr_fn, dr_end - dr_fn)
                : std::string{};
        TEST_CHECK(dr_region.find("EnvelopeScrub env_scrub") !=
                       std::string::npos,
                   "round2 #5: DoRefresh's re-read envelope is RAII-scrubbed");
        TEST_CHECK(dr_region.find("EnvelopeScrub post_scrub") !=
                       std::string::npos,
                   "round2 #5: DoRefresh's post-refresh envelope is "
                   "RAII-scrubbed (every exit path)");
    }

    // ---- #3: count BEFORE scrub in ValidateForSubmit ---------------------
    {
        const std::string dlg = LoadSource(L"src\\ui\\account_auth_dialog.cpp");
        const std::size_t fn = dlg.find("bool ValidateForSubmit(");
        const std::size_t end = dlg.find("void ApplyResult(", fn);
        TEST_CHECK(fn != std::string::npos && end > fn,
                   "round2 #3: ValidateForSubmit is locatable");
        const std::string region = dlg.substr(fn, end - fn);
        const std::size_t count_at = region.find("CountCodePoints(pwd_w)");
        // The MAIN-path scrub must exist AFTER the count. (The surrogate
        // rejection arm legitimately scrubs earlier — that buffer is refused,
        // never counted; searching from count_at therefore pins exactly the
        // order the regression broke: if the scrub moves back above the
        // count, no later scrub exists and this fails.)
        const std::size_t scrub_at = region.find(
            "SecureZeroMemory(const_cast<wchar_t*>(pwd_w.data())", count_at);
        TEST_CHECK(count_at != std::string::npos && scrub_at != std::string::npos,
                   "round2 #3: CountCodePoints runs on the LIVE pwd_w buffer "
                   "and the main-path scrub follows it (the astral miscount "
                   "regression)");
        // The success-path narrow copy is scrubbed after the hand-off.
        const std::size_t handoff = region.find("password_out = pwd;");
        const std::size_t narrow_scrub =
            region.find("SecureZeroMemory(pwd.data(), pwd.capacity());", handoff);
        TEST_CHECK(handoff != std::string::npos &&
                       narrow_scrub != std::string::npos && handoff < narrow_scrub,
                   "round2 #4: the success-path narrow pwd copy is scrubbed "
                   "at capacity after the hand-off");
    }

    // ---- #4: UpdateCounter scrubs its password copy ----------------------
    {
        const std::string dlg = LoadSource(L"src\\ui\\account_auth_dialog.cpp");
        const std::size_t fn = dlg.find("void UpdateCounter(HWND dlg) {");
        const std::size_t end = dlg.find("void SetChildVisible(", fn);
        TEST_CHECK(fn != std::string::npos && end > fn,
                   "round2 #4: UpdateCounter is locatable");
        const std::string region = dlg.substr(fn, end - fn);
        TEST_CHECK(region.find("const std::wstring pwd") == std::string::npos,
                   "round2 #4: the counter's password copy is mutable (can be scrubbed)");
        TEST_CHECK(region.find("SecureZeroMemory(pwd.data(), pwd.capacity() * sizeof(wchar_t))") !=
                       std::string::npos,
                   "round2 #4: UpdateCounter scrubs its copy at capacity "
                   "AFTER counting");
    }

    // ---- #2: loopback receive/send deadline wiring (source half) ---------
    {
        const std::string lb = LoadSource(L"src\\google_loopback_oauth.cpp");
        TEST_CHECK(lb.find("RecvHeaderBlock(SOCKET s, std::string& out,") !=
                       std::string::npos,
                   "round2 #2: RecvHeaderBlock takes the connection deadline");
        TEST_CHECK(lb.find("cancel->load(std::memory_order_acquire)") !=
                       std::string::npos,
                   "round2 #2: the cancel flag is checked INSIDE the receive loop");
        TEST_CHECK(lb.find("kLoopbackConnDeadlineMs") != std::string::npos &&
                       lb.find("SO_SNDTIMEO") != std::string::npos &&
                       lb.find("SO_RCVTIMEO,\n                         reinterpret_cast") !=
                           std::string::npos,
                   "round2 #2: per-connection deadline + accepted-socket "
                   "SO_RCVTIMEO/SO_SNDTIMEO are wired");
        TEST_CHECK(lb.find("NowMonotonicMs() >= deadline") != std::string::npos,
                   "round2 #2: SendAll is bounded by a total send deadline");
    }

    // ---- #3: the pure password gate --------------------------------------
    using emebalachat::AccountAuthPasswordAccepts;
    TEST_CHECK(AccountAuthPasswordAccepts(true, 15, 18),
               "gate: a 15-code-point password (14 ASCII + 1 emoji = 18 UTF-8 "
               "bytes) PASSES the Create gate");
    TEST_CHECK(!AccountAuthPasswordAccepts(true, 14, 14),
               "gate: 14 code points fail the Create minimum");
    TEST_CHECK(AccountAuthPasswordAccepts(true, 256, 1024),
               "gate: the 256/1024 upper bound is inclusive");
    TEST_CHECK(!AccountAuthPasswordAccepts(true, 257, 4),
               "gate: 257 code points fail the Create maximum");
    TEST_CHECK(!AccountAuthPasswordAccepts(true, 15, 1025),
               "gate: >1024 UTF-8 bytes fail even inside the code-point window");
    TEST_CHECK(AccountAuthPasswordAccepts(false, 1, 4000),
               "gate: sign-in accepts any non-empty password");
    TEST_CHECK(!AccountAuthPasswordAccepts(false, 0, 0),
               "gate: sign-in rejects an empty password");

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] round-2 remediation pins completed." << std::endl;
    } else {
        std::cout << "[FAIL] round-2 remediation pins: "
                  << (g_failed_count - failures_before) << " check(s) failed."
                  << std::endl;
    }
}

// (17) ----------------------------------------------------------------------
void TestAccountLoopbackSectionB() {
    std::cout << "[RUN] Testing loopback Section B (trickle drop + accept loop)..."
              << std::endl;
    const int failures_before = g_failed_count;

    // Real sockets, real listener, ~12 s, no browser launch (zero screen
    // intrusion): a 1-byte/4 s trickle client must be dropped at the ~10 s
    // connection deadline, a follow-up complete request must still be served
    // (the listener returned to accept), and cancel must tear the server
    // thread down within the 7 s bound (1 s receive-poll slice + margin).
    const emebalachat::account::oauth::LoopbackSectionBProbe probe =
        emebalachat::account::oauth::RunLoopbackSectionBProbeForTest();
    TEST_CHECK(probe.bound,
               "sectionB: the headless listener bound and reported its port");
    TEST_CHECK(probe.trickle_dropped_at_deadline,
               "sectionB: a client trickling 1 byte / 4 s is CLOSED at the "
               "per-connection deadline (not held open)");
    TEST_CHECK(probe.accept_loop_alive_after_drop,
               "sectionB: after the drop a complete request is still answered "
               "(400) — the listener returned to the accept loop");
    TEST_CHECK(probe.cancel_returns_within_7s,
               "sectionB: the cancel flag tears the server thread down within "
               "7 s (Shutdown join cannot stall)");

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] loopback Section B behavioural probe completed."
                  << std::endl;
    } else {
        std::cout << "[FAIL] loopback Section B behavioural probe: "
                  << (g_failed_count - failures_before) << " check(s) failed."
                  << std::endl;
    }
}
