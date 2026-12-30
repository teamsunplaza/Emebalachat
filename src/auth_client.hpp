#pragma once

// ---------------------------------------------------------------------------
// auth_client (261226_0001 Wave 3 Unit F, T3-Auth, blueprint §3.4.3)
//
// WinHTTP client for the Emebala account API (api.emebala.org). Clones the
// openai_compatible_client hardening idioms:
//   * ScopedHInternet RAII handles;
//   * WINHTTP_OPTION_REDIRECT_POLICY_NEVER, FAIL-CLOSED if the set fails;
//   * WINHTTP_OPTION_SECURE_PROTOCOLS TLS 1.2 | 1.3 with
//     ERROR_INVALID_PARAMETER -> TLS 1.2 fallback, fail-closed if that fails;
//   * ScopedSecretScrub over every Authorization-bearing buffer;
//   * a dedicated Auth abort slot (token-keyed, single-owner close);
//   * 1 MiB success-body cap, 64 KiB error-body cap;
//   * timeouts {5,10,15,30}s ({3,3,3,5}s for logout);
//   * NO blind retries on any mutation (login/register/exchange/refresh).
//
// The transport is an injectable seam (AuthHttpTransport) so the whole
// request/parse layer runs zero-network in unit tests.
//
// HARD LOGGING BAN (SEC-03): no DIAG line in this TU may carry auth_url,
// code, code_verifier, state, nonce, Authorization, JWT, refresh_token,
// id_token, email, name, avatar or any /api/auth/* body. Opaque shape codes
// only (e.g. "AUTH/Refresh/001 http=401").
// ---------------------------------------------------------------------------

#include <atomic>
#include <cstdint>
#include <string>
#include <string_view>

#include "account_constants.hpp"

namespace emebalachat {
namespace account {

// ---- transport seam -------------------------------------------------------

struct AuthTransportResponse {
    int status = 0;      // HTTP status; 0 = transport failure
    std::string body;    // bounded body (success cap or 64 KiB error cap)
    bool transport_failed() const { return status == 0; }
};

class AuthHttpTransport {
public:
    AuthHttpTransport() = default;
    virtual ~AuthHttpTransport() = default;
    AuthHttpTransport(const AuthHttpTransport&) = delete;
    AuthHttpTransport& operator=(const AuthHttpTransport&) = delete;

    // Sends one request to an absolute path on the configured API host.
    // `method` is "GET" / "POST" / "PUT" (the live route table needs all
    // three: POST for /api/auth/*, GET+PUT for /api/users/me/preferences,
    // GET for /api/users/me). Never throws.
    virtual AuthTransportResponse Send(const char* method, const char* path,
                                       std::string_view body,
                                       const HttpTimeouts& timeouts,
                                       std::string_view bearer_token,
                                       const std::atomic<bool>* abort) = 0;
};

// Production transport (winhttp.lib). Also exposes the dedicated Auth abort
// slot so a caller can cancel an in-flight request from another thread.
class WinHttpAuthTransport final : public AuthHttpTransport {
public:
    AuthTransportResponse Send(const char* method, const char* path,
                               std::string_view body,
                               const HttpTimeouts& timeouts,
                               std::string_view bearer_token,
                               const std::atomic<bool>* abort) override;

    // Closes the in-flight Auth request handle (if any) from another thread.
    // Safe to call with nothing in flight (no-op).
    static void AbortCurrent();
};

// ---- parsed models --------------------------------------------------------

struct AuthUserInfo {
    int id = 0;
    std::string email;
    std::string name;
    std::string avatar_url;
    bool email_verified = false;
};

struct AuthSessionData {
    std::string token;         // 1h HS256 JWT
    std::string refresh_token; // 30d opaque rotating token
    AuthUserInfo user;
};

// Consent evidence for register / Google signup (D5: MANDATORY on register).
struct AuthConsent {
    std::string consent_version;
    std::string terms_accepted_at;
    std::string privacy_accepted_at;
    std::string age_16_attested_at;
};

// Builds a consent block stamped with the current UTC time (ISO-8601 with
// milliseconds + 'Z'), valid for the backend's [now-86400s, now+300s] window.
AuthConsent BuildDefaultConsent();

// Pure helpers for the client-side consent pre-flight (remediation LOW):
// parse "YYYY-MM-DDTHH:MM:SS.mmmZ" to unix seconds (0 on failure), and check
// every consent timestamp against the backend window [now-86400, now+300].
// Never authoritative — the server re-validates — but a dialog that is about
// to POST an out-of-window stamp fails locally instead of burning a 400.
std::uint64_t ParseIso8601UtcSeconds(std::string_view iso);
bool ConsentTimestampsWithinWindow(const AuthConsent& consent,
                                   std::uint64_t now_unix_sec);

struct AuthResult {
    int http_status = 0;
    std::string error_code; // server error_code (may be empty)
    bool transport_failed = false;
    bool parse_failed = false;
    bool ok() const {
        return !transport_failed && !parse_failed && http_status >= 200 &&
               http_status < 300;
    }
};

// ---- tolerant parsers (exposed for unit tests) ----------------------------

// Session payload: {user:{...}, token, refresh_token} (+ optional
// requires_verification). email_verified tolerates 0|1|true|false|"1"|"true".
bool ParseSessionJson(std::string_view body, AuthSessionData& out);
// {user:{...}} for GET /api/users/me.
bool ParseUserJson(std::string_view body, AuthUserInfo& out);
// {news: bool} for GET/PUT /api/users/me/preferences (strict bool, D1 path).
bool ParsePreferencesJson(std::string_view body, bool& news_out);
// {"error": "...", "error_code": "..."} — extracts error_code only.
std::string ParseErrorCodeJson(std::string_view body);

// ---- client ----------------------------------------------------------------

class AuthClient {
public:
    explicit AuthClient(AuthHttpTransport& transport) : transport_(transport) {}

    // Public mutations. No retries, ever.
    AuthResult Register(const std::string& email, const std::string& password,
                        const AuthConsent& consent, AuthSessionData& out);
    AuthResult Login(const std::string& email, const std::string& password,
                     AuthSessionData& out);
    AuthResult GoogleExchange(const std::string& code,
                              const std::string& code_verifier,
                              const std::string& redirect_uri,
                              const std::string& nonce,
                              const AuthConsent* consent_for_new_user,
                              AuthSessionData& out);
    AuthResult Refresh(const std::string& refresh_token, AuthSessionData& out);
    AuthResult Logout(const std::string& refresh_token);
    AuthResult ResendVerification(const std::string& email);
    AuthResult PasswordResetRequest(const std::string& email);

    // Bearer-authenticated reads/writes.
    AuthResult GetMe(const std::string& bearer, AuthUserInfo& out);
    AuthResult GetPreferences(const std::string& bearer, bool& news_out);
    AuthResult PutPreferences(const std::string& bearer, bool news,
                              bool& news_out);

    // 261230 (account differentiation): POST /api/auth/portal-link with the
    // session Bearer; parses the "url" field of a 2xx body into url_out
    // (UTF-16, ready for ShellExecuteW). Returns true only when a non-empty
    // url was parsed. http_status_out (optional) receives the raw HTTP status
    // (0 on transport failure) so the manager can run its single 401
    // refresh-and-retry; the bearer is converted to UTF-8 for PostPlain and
    // the response body copy is scrubbed before return (SEC-03: the portal
    // URL carries a one-time token, so callers scrub url_out after use).
    bool CreatePortalLink(const std::wstring& bearer, std::wstring& url_out,
                          int* http_status_out = nullptr);

private:
    AuthResult PostSession(const char* path, std::string body,
                           const HttpTimeouts& timeouts, AuthSessionData& out);
    AuthResult PostPlain(const char* path, std::string body,
                         const HttpTimeouts& timeouts,
                         std::string_view bearer = {},
                         // 261230: optional 2xx body hand-out (the portal-link
                         // parse needs it); the caller scrubs its copy.
                         std::string* body_out = nullptr);
    AuthHttpTransport& transport_;
};

// ---- pure request-body builders (unit-testable, no network) ---------------

std::string BuildRegisterBody(const std::string& email,
                              const std::string& password,
                              const AuthConsent& consent);
std::string BuildLoginBody(const std::string& email,
                           const std::string& password);
std::string BuildGoogleExchangeBody(const std::string& code,
                                    const std::string& code_verifier,
                                    const std::string& redirect_uri,
                                    const std::string& nonce,
                                    const AuthConsent* consent);
std::string BuildRefreshBody(const std::string& refresh_token);
std::string BuildLogoutBody(const std::string& refresh_token);
std::string BuildEmailBody(const char* key, const std::string& email);
std::string BuildPreferencesBody(bool news);
// RFC 8259 string escaping for the JSON bodies we assemble.
std::string JsonEscape(std::string_view s);

} // namespace account
} // namespace emebalachat
