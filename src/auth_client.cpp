// ---------------------------------------------------------------------------
// auth_client.cpp (261226_0001 Wave 3 Unit F, T3-Auth)
// See the header contract. HARD LOGGING BAN: DIAG lines carry shape codes
// and status integers only — never tokens, codes, emails or bodies.
// ---------------------------------------------------------------------------

#include "auth_client.hpp"

#include <windows.h> // winhttp.h requires the full Win32 base first
#include <winhttp.h>

#include <cstdio>
#include <cstring>
#include <ctime>
#include <memory>
#include <mutex>
#include <vector>

#include "engine_host_json_util.hpp" // enginehost::JsonParseObject + accessors
#include "openai_compatible_client.hpp" // ScopedSecretScrub (shared idiom)
#include "diag_logger.hpp"
#include "unicode_utils.hpp" // 261230: ToUtf8/ToUtf16 for CreatePortalLink

namespace emebalachat {
namespace account {

namespace {

// ---- JSON body helpers ----------------------------------------------------

std::string JsonQuote(std::string_view s) {
    std::string out;
    out.reserve(s.size() + 2);
    out += '"';
    out += JsonEscape(s);
    out += '"';
    return out;
}

// ISO-8601 UTC with milliseconds ("2026-12-26T03:04:05.678Z") — inside the
// backend's [now-86400s, now+300s] consent window by construction (D5).
std::string NowIso8601Utc() {
    SYSTEMTIME st{};
    ::GetSystemTime(&st);
    char buf[40];
    std::snprintf(buf, sizeof buf, "%04u-%02u-%02uT%02u:%02u:%02u.%03uZ",
                  static_cast<unsigned>(st.wYear),
                  static_cast<unsigned>(st.wMonth),
                  static_cast<unsigned>(st.wDay),
                  static_cast<unsigned>(st.wHour),
                  static_cast<unsigned>(st.wMinute),
                  static_cast<unsigned>(st.wSecond),
                  static_cast<unsigned>(st.wMilliseconds));
    return std::string(buf);
}

// ---- tolerant value readers ------------------------------------------------

using enginehost::JsonPairs;
using enginehost::JsonValue;

bool FieldString(const JsonPairs& pairs, const char* key, std::string& out) {
    const JsonValue* v = enginehost::detail::FindField(pairs, key);
    if (!v || !v->is_string) return false;
    out = v->text;
    return true;
}

// email_verified tolerance: 0 | 1 (numbers), true | false (bools),
// "1" | "true" | "false" (strings). Anything else -> false (fail closed to
// "unverified", which only ever makes the UI MORE cautious).
bool FieldBoolLoose(const JsonPairs& pairs, const char* key, bool& out) {
    const JsonValue* v = enginehost::detail::FindField(pairs, key);
    if (!v) return false;
    if (v->is_string) {
        out = (v->text == "1" || v->text == "true" || v->text == "TRUE" ||
               v->text == "True");
        return true;
    }
    out = (v->text == "1" || v->text == "true");
    return true;
}

bool ParseUserObject(std::string_view raw, AuthUserInfo& out) {
    JsonPairs pairs;
    if (!enginehost::JsonParseObject(raw, pairs)) return false;
    AuthUserInfo u;
    int id = 0;
    if (const JsonValue* v = enginehost::detail::FindField(pairs, "id")) {
        if (!v->is_string && enginehost::detail::ParseInt(v->text, id)) {
            u.id = id;
        }
    }
    if (!FieldString(pairs, "email", u.email)) return false;
    FieldString(pairs, "name", u.name);
    if (const JsonValue* v = enginehost::detail::FindField(pairs, "avatar_url")) {
        if (v->is_string) u.avatar_url = v->text; // null avatar -> empty
    }
    bool verified = false;
    FieldBoolLoose(pairs, "email_verified", verified);
    u.email_verified = verified;
    out = std::move(u);
    return true;
}

// ---- Auth abort slot (dedicated, token/state-keyed single-owner close) ----

struct AuthRequestState {
    std::mutex mu;
    HINTERNET handle = nullptr;
    bool closed_by_abort = false;
};

std::mutex g_auth_slot_mu;
std::shared_ptr<AuthRequestState> g_auth_slot;

class ScopedAuthRequest {
public:
    ScopedAuthRequest(HINTERNET h) : state_(std::make_shared<AuthRequestState>()) {
        state_->handle = h;
        std::lock_guard<std::mutex> lock(g_auth_slot_mu);
        g_auth_slot = state_; // last publish wins; overlap is abort-imprecise
    }                         // but never double-closes (each owns its state)
    ~ScopedAuthRequest() {
        if (state_) {
            {
                std::lock_guard<std::mutex> lock(state_->mu);
                if (state_->handle != nullptr && !state_->closed_by_abort) {
                    ::WinHttpCloseHandle(state_->handle);
                }
                state_->handle = nullptr;
            }
            std::lock_guard<std::mutex> slot_lock(g_auth_slot_mu);
            if (g_auth_slot == state_) g_auth_slot.reset();
        }
    }
    ScopedAuthRequest(const ScopedAuthRequest&) = delete;
    ScopedAuthRequest& operator=(const ScopedAuthRequest&) = delete;
    HINTERNET get() const {
        return state_ ? state_->handle : nullptr;
    }

private:
    std::shared_ptr<AuthRequestState> state_;
};

struct WinHttpHandleDeleter {
    void operator()(HINTERNET h) const {
        if (h) ::WinHttpCloseHandle(h);
    }
};
using ScopedHInternet = std::unique_ptr<void, WinHttpHandleDeleter>;

} // namespace

void WinHttpAuthTransport::AbortCurrent() {
    std::shared_ptr<AuthRequestState> state;
    {
        std::lock_guard<std::mutex> lock(g_auth_slot_mu);
        state = g_auth_slot;
    }
    if (!state) return;
    std::lock_guard<std::mutex> lock(state->mu);
    if (state->handle != nullptr && !state->closed_by_abort) {
        state->closed_by_abort = true;
        ::WinHttpCloseHandle(state->handle); // owner sees closed_by_abort
        state->handle = nullptr;
    }
}

// ---- production transport --------------------------------------------------

AuthTransportResponse WinHttpAuthTransport::Send(
    const char* method, const char* path, std::string_view body_in,
    const HttpTimeouts& timeouts, std::string_view bearer_token,
    const std::atomic<bool>* abort) {
    AuthTransportResponse out;

    ScopedHInternet hSession(::WinHttpOpen(
        L"EmebalaChat (Emebala Account)", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
        WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0));
    if (!hSession) return out;
    ::WinHttpSetTimeouts(hSession.get(), timeouts.resolve_ms,
                         timeouts.connect_ms, timeouts.send_ms,
                         timeouts.receive_ms);

    // Redirects NEVER, fail-closed: a Bearer header must never ride a
    // redirect (blueprint §0.3.8). 6-seat remediation #5: the NAMED constant
    // replaces the raw literal — winhttp.h pins
    // WINHTTP_OPTION_REDIRECT_POLICY_NEVER == 0 (ALWAYS is 2), so the old
    // `= 0` was already correct; the name makes that reviewable at a glance
    // and immune to the inverted-literal misreading.
    DWORD redirect_policy = WINHTTP_OPTION_REDIRECT_POLICY_NEVER;
    if (!::WinHttpSetOption(hSession.get(), WINHTTP_OPTION_REDIRECT_POLICY,
                            &redirect_policy, sizeof(redirect_policy))) {
        DIAG_F("AUTH/Transport/001: REDIRECT_POLICY_NEVER failed (err=%lu); "
               "refusing to send (fail-closed)\n",
               ::GetLastError());
        return out;
    }

    // TLS floor: 1.2 | 1.3, ERROR_INVALID_PARAMETER -> 1.2, else fail-closed.
    DWORD protocols = WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_2;
#ifdef WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_3
    protocols |= WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_3;
#else
    protocols |= 0x00002000u;
#endif
    if (!::WinHttpSetOption(hSession.get(), WINHTTP_OPTION_SECURE_PROTOCOLS,
                            &protocols, sizeof(protocols))) {
        const DWORD tls_err = ::GetLastError();
        if (tls_err == ERROR_INVALID_PARAMETER) {
            DWORD tls12_only = WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_2;
            if (!::WinHttpSetOption(hSession.get(),
                                    WINHTTP_OPTION_SECURE_PROTOCOLS,
                                    &tls12_only, sizeof(tls12_only))) {
                DIAG_F("AUTH/Transport/002: TLS 1.2 floor failed (err=%lu); "
                       "refusing to send (fail-closed)\n",
                       ::GetLastError());
                return out;
            }
        } else {
            DIAG_F("AUTH/Transport/003: SECURE_PROTOCOLS failed (err=%lu); "
                   "refusing to send (fail-closed)\n",
                   tls_err);
            return out;
        }
    }

    // 64 KiB response-header cap, fail-closed (same idiom as the OpenAI
    // client's remediation).
    {
        DWORD max_header_bytes = 64u * 1024u;
        if (!::WinHttpSetOption(hSession.get(),
                                WINHTTP_OPTION_MAX_RESPONSE_HEADER_SIZE,
                                &max_header_bytes, sizeof(max_header_bytes))) {
            DIAG_F("AUTH/Transport/004: MAX_RESPONSE_HEADER_SIZE failed "
                   "(err=%lu); refusing to send (fail-closed)\n",
                   ::GetLastError());
            return out;
        }
    }

    // kApiHost is a compile-time ASCII literal; widen locally (never from
    // user input) for the Win32 entry point.
    std::wstring whost;
    for (const char* p = kApiHost; *p != '\0'; ++p) {
        whost += static_cast<wchar_t>(static_cast<unsigned char>(*p));
    }
    ScopedHInternet hConnect(
        ::WinHttpConnect(hSession.get(), whost.c_str(), kApiPort, 0));
    if (!hConnect) return out;

    // ASCII-only method + path (compile-time literals from account_constants);
    // widened locally, never from user input. The method rides the actual
    // verb — GET for /api/users/me and preferences reads, PUT for the
    // preferences write, POST for every /api/auth/* mutation.
    std::wstring wmethod;
    std::wstring wpath;
    for (const char* p = method; *p != '\0'; ++p) {
        wmethod += static_cast<wchar_t>(static_cast<unsigned char>(*p));
    }
    for (const char* p = path; *p != '\0'; ++p) {
        wpath += static_cast<wchar_t>(static_cast<unsigned char>(*p));
    }

    ScopedHInternet hRequestRaw(::WinHttpOpenRequest(
        hConnect.get(), wmethod.c_str(), wpath.c_str(), nullptr,
        WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE));
    if (!hRequestRaw) return out;
    ScopedAuthRequest hRequest(hRequestRaw.release());

    std::wstring headers = L"Content-Type: application/json\r\n"
                           L"Accept: application/json\r\n";
    ScopedSecretScrub headers_scrub{headers};
    if (!bearer_token.empty()) {
        std::wstring wide_bearer;
        ScopedSecretScrub bearer_scrub{wide_bearer};
        for (const char c : bearer_token) {
            wide_bearer += static_cast<wchar_t>(static_cast<unsigned char>(c));
        }
        constexpr std::size_t kAuthPrefixLen =
            std::char_traits<wchar_t>::length(L"Authorization: Bearer ");
        headers.reserve(headers.size() + kAuthPrefixLen +
                        wide_bearer.size() + 2);
        headers += L"Authorization: Bearer ";
        headers += wide_bearer;
        headers += L"\r\n";
        bearer_scrub.ScrubNow(); // earliest-safe-point (copy no longer needed)
    }

    std::string body(body_in);
    ScopedSecretScrub body_scrub{body}; // request body may carry credentials
    BOOL send_ok = ::WinHttpSendRequest(
        hRequest.get(), headers.c_str(), static_cast<DWORD>(headers.size()),
        body.empty() ? WINHTTP_NO_REQUEST_DATA
                     : const_cast<char*>(body.data()),
        static_cast<DWORD>(body.size()), static_cast<DWORD>(body.size()), 0);
    if (!send_ok) {
        DIAG_F("AUTH/Transport/005: SendRequest failed (err=%lu)\n",
               ::GetLastError());
        return out;
    }
    if (!::WinHttpReceiveResponse(hRequest.get(), nullptr)) {
        DIAG_F("AUTH/Transport/006: ReceiveResponse failed (err=%lu)\n",
               ::GetLastError());
        return out;
    }
    if (abort != nullptr && abort->load(std::memory_order_acquire)) {
        return out; // aborted after send: fail-closed, body never parsed
    }

    DWORD status = 0;
    DWORD status_size = sizeof status;
    ::WinHttpQueryHeaders(
        hRequest.get(),
        WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
        WINHTTP_HEADER_NAME_BY_INDEX, &status, &status_size,
        WINHTTP_NO_HEADER_INDEX);
    out.status = static_cast<int>(status);

    // 1 MiB success cap, 64 KiB error-body cap (blueprint §3.4.3).
    const std::size_t cap =
        (status >= 200 && status < 300) ? kMaxAuthResponseBytes
                                         : kMaxAuthErrorBodyBytes;
    bool overflow = false;
    DWORD avail = 0;
    while (::WinHttpQueryDataAvailable(hRequest.get(), &avail) && avail > 0) {
        if (abort != nullptr && abort->load(std::memory_order_acquire)) {
            out.status = 0;
            out.body.clear();
            return out;
        }
        if (out.body.size() + static_cast<std::size_t>(avail) > cap) {
            overflow = true;
            break;
        }
        std::vector<char> buf(avail);
        DWORD read = 0;
        if (::WinHttpReadData(hRequest.get(), buf.data(), avail, &read) &&
            read > 0) {
            out.body.append(buf.data(), read);
            if (out.body.size() > cap) {
                overflow = true;
                break;
            }
        } else {
            break;
        }
    }
    if (overflow) {
        // Success body over cap: fail-closed (status 0, nothing parsed).
        // Error body over cap: keep the 64 KiB prefix for error_code lookup.
        if (out.status >= 200 && out.status < 300) {
            out.status = 0;
            out.body.clear();
        } else {
            out.body.resize(cap);
        }
        DIAG_F("AUTH/Transport/007: response exceeded cap (status=%d)\n",
               static_cast<int>(status));
    }
    return out;
}

// ---- pure builders --------------------------------------------------------

std::string JsonEscape(std::string_view s) {
    std::string out;
    out.reserve(s.size());
    for (const unsigned char c : s) {
        switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\b': out += "\\b"; break;
            case '\f': out += "\\f"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (c < 0x20) {
                    char buf[8];
                    std::snprintf(buf, sizeof buf, "\\u%04x",
                                  static_cast<unsigned>(c));
                    out += buf;
                } else {
                    out += static_cast<char>(c);
                }
        }
    }
    return out;
}

std::uint64_t ParseIso8601UtcSeconds(std::string_view iso) {
    // Strict shape: YYYY-MM-DDTHH:MM:SS.mmmZ (the exact stamp we emit).
    if (iso.size() != 24 || iso[4] != '-' || iso[7] != '-' || iso[10] != 'T' ||
        iso[13] != ':' || iso[16] != ':' || iso[19] != '.' || iso[23] != 'Z') {
        return 0;
    }
    int year = 0, mon = 0, day = 0, hour = 0, min = 0, sec = 0, msec = 0;
    // Copy into a NUL-terminated buffer first (string_view::data() is not
    // guaranteed terminated for arbitrary views).
    char buf[32];
    std::memcpy(buf, iso.data(), iso.size());
    buf[iso.size()] = '\0';
    if (::sscanf_s(buf, "%4d-%2d-%2dT%2d:%2d:%2d.%3d", &year, &mon, &day,
                    &hour, &min, &sec, &msec) != 7) {
        return 0;
    }
    if (year < 1970 || mon < 1 || mon > 12 || day < 1 || day > 31 ||
        hour > 23 || min > 59 || sec > 60 || msec > 999) {
        return 0;
    }
    std::tm tm{};
    tm.tm_year = year - 1900;
    tm.tm_mon = mon - 1;
    tm.tm_mday = day;
    tm.tm_hour = hour;
    tm.tm_min = min;
    tm.tm_sec = sec;
    // _mkgtime normalizes and interprets the struct as UTC (no DST rules).
    const std::time_t secs = _mkgmtime(&tm);
    if (secs == static_cast<std::time_t>(-1)) return 0;
    return static_cast<std::uint64_t>(secs);
}

bool ConsentTimestampsWithinWindow(const AuthConsent& consent,
                                   std::uint64_t now_unix_sec) {
    // Backend validators.ts: [now - 86400s, now + 300s].
    const std::string_view stamps[] = {
        consent.terms_accepted_at, consent.privacy_accepted_at,
        consent.age_16_attested_at};
    for (const std::string_view stamp : stamps) {
        const std::uint64_t t = ParseIso8601UtcSeconds(stamp);
        if (t == 0) return false;
        if (t + 86400ull < now_unix_sec) return false; // older than 24h
        if (t > now_unix_sec + 300ull) return false;    // more than 5min ahead
    }
    return true;
}

AuthConsent BuildDefaultConsent() {
    AuthConsent c;
    c.consent_version = kTermsVersion;
    const std::string now = NowIso8601Utc();
    c.terms_accepted_at = now;
    c.privacy_accepted_at = now;
    c.age_16_attested_at = now;
    return c;
}

std::string BuildRegisterBody(const std::string& email,
                              const std::string& password,
                              const AuthConsent& consent) {
    // Backend validateRegisterBody requires ALL seven fields (D5: the FRB
    // path that omitted consent 400s). `name` = the email local part, the
    // same derivation account_api.dart uses.
    std::string local;
    const std::size_t at = email.find('@');
    local = at == std::string::npos ? email : email.substr(0, at);
    std::string body;
    body.reserve(email.size() + password.size() + 256);
    body += "{\"email\":";
    body += JsonQuote(email);
    body += ",\"name\":";
    body += JsonQuote(local);
    body += ",\"password\":";
    body += JsonQuote(password);
    body += ",\"consent_version\":";
    body += JsonQuote(consent.consent_version);
    body += ",\"terms_accepted_at\":";
    body += JsonQuote(consent.terms_accepted_at);
    body += ",\"privacy_accepted_at\":";
    body += JsonQuote(consent.privacy_accepted_at);
    body += ",\"age_16_attested_at\":";
    body += JsonQuote(consent.age_16_attested_at);
    body += "}";
    return body;
}

std::string BuildLoginBody(const std::string& email,
                           const std::string& password) {
    std::string body;
    body.reserve(email.size() + password.size() + 64);
    body += "{\"email\":";
    body += JsonQuote(email);
    body += ",\"password\":";
    body += JsonQuote(password);
    body += "}";
    return body;
}

std::string BuildGoogleExchangeBody(const std::string& code,
                                    const std::string& code_verifier,
                                    const std::string& redirect_uri,
                                    const std::string& nonce,
                                    const AuthConsent* consent) {
    std::string body;
    body.reserve(code.size() + code_verifier.size() + redirect_uri.size() + 320);
    body += "{\"code\":";
    body += JsonQuote(code);
    body += ",\"code_verifier\":";
    body += JsonQuote(code_verifier);
    body += ",\"redirect_uri\":";
    body += JsonQuote(redirect_uri);
    // Phase 1: nonce == code_challenge (live contract; state omitted).
    body += ",\"nonce\":";
    body += JsonQuote(nonce);
    if (consent != nullptr) {
        body += ",\"consent_version\":";
        body += JsonQuote(consent->consent_version);
        body += ",\"terms_accepted_at\":";
        body += JsonQuote(consent->terms_accepted_at);
        body += ",\"privacy_accepted_at\":";
        body += JsonQuote(consent->privacy_accepted_at);
        body += ",\"age_16_attested_at\":";
        body += JsonQuote(consent->age_16_attested_at);
    }
    body += "}";
    return body;
}

std::string BuildRefreshBody(const std::string& refresh_token) {
    std::string body = "{\"refresh_token\":";
    body += JsonQuote(refresh_token);
    body += "}";
    return body;
}

std::string BuildLogoutBody(const std::string& refresh_token) {
    return BuildRefreshBody(refresh_token); // identical shape {refresh_token}
}

std::string BuildEmailBody(const char* key, const std::string& email) {
    std::string body = "{\"";
    body += key;
    body += "\":";
    body += JsonQuote(email);
    body += "}";
    return body;
}

std::string BuildPreferencesBody(bool news) {
    return news ? "{\"news\":true}" : "{\"news\":false}";
}

// ---- tolerant parsers -----------------------------------------------------

bool ParseSessionJson(std::string_view body, AuthSessionData& out) {
    JsonPairs pairs;
    if (!enginehost::JsonParseObject(body, pairs)) return false;
    AuthSessionData s;
    if (!FieldString(pairs, "token", s.token) || s.token.empty()) return false;
    if (!FieldString(pairs, "refresh_token", s.refresh_token) ||
        s.refresh_token.empty()) {
        return false;
    }
    const JsonValue* user = enginehost::detail::FindField(pairs, "user");
    if (!user || user->is_string) return false;
    if (!ParseUserObject(user->text, s.user)) return false;
    out = std::move(s);
    return true;
}

bool ParseUserJson(std::string_view body, AuthUserInfo& out) {
    JsonPairs pairs;
    if (!enginehost::JsonParseObject(body, pairs)) return false;
    const JsonValue* user = enginehost::detail::FindField(pairs, "user");
    if (!user || user->is_string) return false;
    return ParseUserObject(user->text, out);
}

bool ParsePreferencesJson(std::string_view body, bool& news_out) {
    JsonPairs pairs;
    if (!enginehost::JsonParseObject(body, pairs)) return false;
    const JsonValue* v = enginehost::detail::FindField(pairs, "news");
    if (!v || v->is_string) return false;
    if (v->text != "true" && v->text != "false") return false;
    news_out = (v->text == "true");
    return true;
}

std::string ParseErrorCodeJson(std::string_view body) {
    JsonPairs pairs;
    if (!enginehost::JsonParseObject(body, pairs)) return std::string{};
    std::string code;
    if (FieldString(pairs, "error_code", code)) return code;
    // Some handlers answer {"error":"link_required"} without error_code.
    std::string error;
    if (FieldString(pairs, "error", error)) return error;
    return std::string{};
}

// ---- AuthClient ------------------------------------------------------------

AuthResult AuthClient::PostSession(const char* path, std::string body,
                                   const HttpTimeouts& timeouts,
                                   AuthSessionData& out) {
    AuthResult result;
    AuthTransportResponse resp =
        transport_.Send("POST", path, body, timeouts, {}, nullptr);
    // Scrub the request body copy as soon as the transport returned (the
    // body carries the password / refresh token).
    SecureZeroMemory(body.data(), body.capacity());
    // The response body carries the JWT + refresh token; zero it once the
    // session has been moved out (or the failure decided).
    ScopedSecretScrub resp_scrub{resp.body};
    if (resp.transport_failed()) {
        result.transport_failed = true;
        DIAG_F("AUTH/Post/001: transport failure (path-shape only)\n");
        return result;
    }
    result.http_status = resp.status;
    if (resp.status >= 200 && resp.status < 300) {
        if (!ParseSessionJson(resp.body, out)) {
            result.parse_failed = true;
            DIAG_F("AUTH/Post/002: session parse failed (http=%d)\n",
                   resp.status);
        }
        return result;
    }
    result.error_code = ParseErrorCodeJson(resp.body);
    DIAG_F("AUTH/Post/003: http=%d err_code_present=%d\n", resp.status,
           result.error_code.empty() ? 0 : 1);
    return result;
}

AuthResult AuthClient::PostPlain(const char* path, std::string body,
                                 const HttpTimeouts& timeouts,
                                 std::string_view bearer,
                                 std::string* body_out) {
    AuthResult result;
    AuthTransportResponse resp =
        transport_.Send("POST", path, body, timeouts, bearer, nullptr);
    SecureZeroMemory(body.data(), body.capacity());
    ScopedSecretScrub resp_scrub{resp.body}; // remediation #16
    if (resp.transport_failed()) {
        result.transport_failed = true;
        DIAG_F("AUTH/Post/004: transport failure (path-shape only)\n");
        return result;
    }
    result.http_status = resp.status;
    if (resp.status < 200 || resp.status >= 300) {
        result.error_code = ParseErrorCodeJson(resp.body);
        DIAG_F("AUTH/Post/005: http=%d err_code_present=%d\n", resp.status,
               result.error_code.empty() ? 0 : 1);
    } else if (body_out != nullptr) {
        // 261230: copy the 2xx body out BEFORE the scope-exit scrub so the
        // caller (portal-link parse) owns and scrubs its own copy.
        *body_out = resp.body;
    }
    return result;
}

AuthResult AuthClient::Register(const std::string& email,
                                const std::string& password,
                                const AuthConsent& consent,
                                AuthSessionData& out) {
    return PostSession(kPathRegister, BuildRegisterBody(email, password, consent),
                       kAuthTimeouts, out);
}

AuthResult AuthClient::Login(const std::string& email,
                             const std::string& password,
                             AuthSessionData& out) {
    return PostSession(kPathLogin, BuildLoginBody(email, password),
                       kAuthTimeouts, out);
}

AuthResult AuthClient::GoogleExchange(const std::string& code,
                                      const std::string& code_verifier,
                                      const std::string& redirect_uri,
                                      const std::string& nonce,
                                      const AuthConsent* consent_for_new_user,
                                      AuthSessionData& out) {
    return PostSession(
        kPathGoogleExchange,
        BuildGoogleExchangeBody(code, code_verifier, redirect_uri, nonce,
                                consent_for_new_user),
        kAuthTimeouts, out);
}

AuthResult AuthClient::Refresh(const std::string& refresh_token,
                               AuthSessionData& out) {
    // Bounded <= 15 s end to end (kRefreshTimeouts) — the session mutex is
    // held across this call (decisions.md D4).
    return PostSession(kPathRefresh, BuildRefreshBody(refresh_token),
                       kRefreshTimeouts, out);
}

AuthResult AuthClient::Logout(const std::string& refresh_token) {
    // Fire-and-forget: the local session is cleared by the caller BEFORE this
    // runs; a transport failure only means the server row revokes at expiry.
    return PostPlain(kPathLogout, BuildLogoutBody(refresh_token),
                     kLogoutTimeouts);
}

AuthResult AuthClient::ResendVerification(const std::string& email) {
    return PostPlain(kPathResendVerification, BuildEmailBody("email", email),
                     kAuthTimeouts);
}

AuthResult AuthClient::PasswordResetRequest(const std::string& email) {
    return PostPlain(kPathPasswordResetRequest, BuildEmailBody("email", email),
                     kAuthTimeouts);
}

AuthResult AuthClient::GetMe(const std::string& bearer, AuthUserInfo& out) {
    AuthResult result;
    AuthTransportResponse resp =
        transport_.Send("GET", kPathMe, "", kAuthTimeouts, bearer, nullptr);
    // Remediation #16: the profile body carries email/name — zero it as soon
    // as the fields are out (same discipline as the session responses).
    ScopedSecretScrub resp_scrub{resp.body};
    if (resp.transport_failed()) {
        result.transport_failed = true;
        return result;
    }
    result.http_status = resp.status;
    if (resp.status >= 200 && resp.status < 300) {
        if (!ParseUserJson(resp.body, out)) result.parse_failed = true;
        return result;
    }
    result.error_code = ParseErrorCodeJson(resp.body);
    return result;
}

AuthResult AuthClient::GetPreferences(const std::string& bearer,
                                      bool& news_out) {
    AuthResult result;
    // D1: the LIVE route is GET/PUT /api/users/me/preferences.
    const AuthTransportResponse resp =
        transport_.Send("GET", kPathPreferences, "", kAuthTimeouts, bearer,
                        nullptr);
    if (resp.transport_failed()) {
        result.transport_failed = true;
        return result;
    }
    result.http_status = resp.status;
    if (resp.status >= 200 && resp.status < 300) {
        if (!ParsePreferencesJson(resp.body, news_out)) result.parse_failed = true;
        return result;
    }
    result.error_code = ParseErrorCodeJson(resp.body);
    return result;
}

AuthResult AuthClient::PutPreferences(const std::string& bearer, bool news,
                                      bool& news_out) {
    AuthResult result;
    const AuthTransportResponse resp =
        transport_.Send("PUT", kPathPreferences, BuildPreferencesBody(news),
                        kAuthTimeouts, bearer, nullptr);
    if (resp.transport_failed()) {
        result.transport_failed = true;
        return result;
    }
    result.http_status = resp.status;
    if (resp.status >= 200 && resp.status < 300) {
        if (!ParsePreferencesJson(resp.body, news_out)) result.parse_failed = true;
        return result;
    }
    result.error_code = ParseErrorCodeJson(resp.body);
    return result;
}

// 261230 (account differentiation): the portal-link mint. The bearer travels
// as wstring (the manager snapshots the session JWT as UTF-16 for the
// ShellExecuteW-shaped surface) and converts to UTF-8 for the transport.
bool AuthClient::CreatePortalLink(const std::wstring& bearer,
                                  std::wstring& url_out,
                                  int* http_status_out) {
    url_out.clear();
    std::string bearer_utf8 = ToUtf8(bearer);
    std::string body;
    const AuthResult r =
        PostPlain(kPathPortalLink, "{}", kAuthTimeouts, bearer_utf8, &body);
    SecureZeroMemory(bearer_utf8.data(), bearer_utf8.capacity());
    bearer_utf8.clear();
    if (http_status_out != nullptr) *http_status_out = r.http_status;
    if (!r.ok()) {
        // Shape-only DIAG rides PostPlain (AUTH/Post/005); scrub any leftover
        // body copy (error bodies never carry the URL, but scrub anyway).
        SecureZeroMemory(body.data(), body.capacity());
        body.clear();
        return false;
    }
    std::string url8;
    JsonPairs pairs;
    const bool ok = enginehost::JsonParseObject(body, pairs) &&
                    FieldString(pairs, "url", url8) && !url8.empty();
    SecureZeroMemory(body.data(), body.capacity());
    body.clear();
    if (!ok) {
        SecureZeroMemory(url8.data(), url8.capacity());
        url8.clear();
        DIAG_F("AUTH/Portal/005: 2xx body carried no url field\n");
        return false;
    }
    url_out = ToUtf16(url8);
    SecureZeroMemory(url8.data(), url8.capacity());
    url8.clear();
    return true;
}

} // namespace account
} // namespace emebalachat
