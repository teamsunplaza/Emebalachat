#pragma once

// ---------------------------------------------------------------------------
// account_constants (261226_0001 Wave 3 Unit F, T3-Auth, blueprint §3.4.1)
//
// Compile-time constants for the Emebala Family ID / Gmail login port. Every
// endpoint path, legal version, size cap and timeout lives HERE so a reviewer
// can diff this single header against the live backend contract
// (Emebala_Reader/backend/src/index.ts route table + validators.ts) without
// walking the implementation files.
//
// No client secret is EVER embedded: the Google desktop flow is PKCE public
// client only (the exchange secret stays server-side, D7).
// ---------------------------------------------------------------------------

#include <cstddef>
#include <cstdint>

namespace emebalachat {
namespace account {

// ---- API origin -----------------------------------------------------------
// Overridable at configure time for zero-network tests:
//   cmake -DEMEBALA_ACCOUNT_API_HOST="127.0.0.1" ...
#ifdef EMEBALA_ACCOUNT_API_HOST
inline constexpr const char* kApiHost = EMEBALA_ACCOUNT_API_HOST;
#else
inline constexpr const char* kApiHost = "api.emebala.org";
#endif
inline constexpr unsigned short kApiPort = 443; // HTTPS only
inline constexpr const char* kApiOrigin = "https://api.emebala.org";
// 261230: the EXACT prefix a portal URL must carry before ShellExecuteW
// (open-redirect guard; equals kApiOrigin + "/" by design).
inline constexpr const char* kPortalUrlPrefix = "https://api.emebala.org/";

// ---- Endpoint paths (verified against the live route table) ---------------
// D1: the preferences route is /api/users/me/preferences (the Dart constant
// authAccountPreferencesPath = /api/auth/account/preferences is STALE).
inline constexpr const char* kPathRegister = "/api/auth/register";
inline constexpr const char* kPathLogin = "/api/auth/login";
inline constexpr const char* kPathGoogleExchange = "/api/auth/google/exchange";
inline constexpr const char* kPathRefresh = "/api/auth/refresh";
inline constexpr const char* kPathLogout = "/api/auth/logout";
inline constexpr const char* kPathResendVerification = "/api/auth/resend-verification";
inline constexpr const char* kPathPasswordResetRequest = "/api/auth/password-reset/request";
inline constexpr const char* kPathMe = "/api/users/me";
inline constexpr const char* kPathPreferences = "/api/users/me/preferences";
// 261230 (account differentiation): the account-portal link mint. POST with
// the session Bearer -> {"url": "https://api.emebala.org/account?token=..."};
// the client opens the URL in the default browser (Reader portal parity).
inline constexpr const char* kPathPortalLink = "/api/auth/portal-link";

// ---- Google desktop OAuth (public PKCE client, no secret) -----------------
// Exact prefix validated before ANY ShellExecuteW of an authorization URL.
inline constexpr const char* kGoogleAuthUrlPrefix =
    "https://accounts.google.com/o/oauth2/v2/auth?";
inline constexpr const char* kGoogleClientId =
    "389504582030-7bdulasnb5fob2t6rudhdv68cv8b5qkh.apps.googleusercontent.com";
inline constexpr const char* kGoogleScope = "openid email profile";

// ---- Public supporter trial account (CEO 2026-12-26, Reader parity) -------
// Mirrors Emebala_Reader lib/core/constants/account_server.dart:56-62
// (supporterAccountEmail / supporterAccountPassword). The credentials are
// intentionally PUBLIC: the server marks the account is_supporter
// (backend/migrations/0010_supporter.sql) so its password cannot be changed
// and it cannot be deleted. The Chat client only DISPLAYS them in the sign-in
// notice card (account_auth_dialog) - the sign-in itself goes through the
// normal RequestSignIn path with NO client-side special-casing (pinned by
// TestFix1SupporterTrialLogin).
inline constexpr wchar_t kSupporterAccountEmailW[] =
    L"please@supportus.emebala";
inline constexpr wchar_t kSupporterAccountPasswordW[] =
    L"Let's!work!together!to!make!the!world!a!better!place!";

// ---- Legal consent constants (D5: mandatory on register) ------------------
inline constexpr const char* kTermsVersion = "2026-12-25";
inline constexpr const char* kPrivacyVersion = "2026-12-25.1";
inline constexpr const char* kLegalTermsUrl = "https://api.emebala.org/legal/terms";
inline constexpr const char* kLegalPrivacyUrl = "https://api.emebala.org/legal/privacy";

// ---- Size / time caps -----------------------------------------------------
inline constexpr std::size_t kMaxAuthResponseBytes = 1024u * 1024u;      // 1 MiB
inline constexpr std::size_t kMaxAuthErrorBodyBytes = 64u * 1024u;       // 64 KiB
inline constexpr std::size_t kMaxSessionFileBytes = 64u * 1024u;          // 64 KiB
// JWT skew: refresh this long before the access token's exp (1h HS256).
inline constexpr int kJwtRefreshSkewSec = 120;
// Server pace floor (D11): login/refresh/reset answer no faster than 750 ms;
// the client must never treat a fast answer as an error nor race retries.
inline constexpr int kServerPaceFloorMs = 750;

// ---- HTTP timeouts (blueprint §3.4.3) -------------------------------------
// {resolve, connect, send, receive} in milliseconds.
struct HttpTimeouts {
    int resolve_ms;
    int connect_ms;
    int send_ms;
    int receive_ms;
};
inline constexpr HttpTimeouts kAuthTimeouts{5000, 10000, 15000, 30000};
inline constexpr HttpTimeouts kLogoutTimeouts{3000, 3000, 3000, 5000};
// The race-protocol refresh is bounded to <= 15 s wall clock end to end
// (decisions.md D4: the session mutex is held across this call, so the bound
// is part of the cross-app contract).
inline constexpr HttpTimeouts kRefreshTimeouts{2000, 3000, 4000, 6000};

// ---- Session store (decisions.md D4 / blueprint §3.4.4) -------------------
inline constexpr int kSessionSchemaVersion = 1;
inline constexpr wchar_t kDpapiEntropy[] = L"Emebala.FamilyAuth.v1";
// Relative to %LOCALAPPDATA%.
inline constexpr wchar_t kSessionFileRelPath[] =
    L"Emebala\\Common\\account_session.json";
inline constexpr wchar_t kSessionMutexPrefix[] = L"Local\\Emebala_AccountSession_";
inline constexpr const char* kSessionUpdatedBy = "emebala-chat";

// ---- Loopback OAuth listener (blueprint §3.4.2) ---------------------------
inline constexpr int kLoopbackSelectSliceMs = 250;
inline constexpr int kLoopbackHardDeadlineMs = 180 * 1000; // 3 minutes
inline constexpr int kLoopbackRecvTimeoutMs = 5000;        // slowloris guard
// Round-2 remediation #2: per-connection TOTAL deadline (accept -> last byte)
// and the accepted-socket send budget — a trickle client can hold at most
// this long before the server drops it and returns to the accept loop.
inline constexpr int kLoopbackConnDeadlineMs = 10 * 1000;
inline constexpr int kLoopbackSendTimeoutMs = 5000;
// Cancel/deadline re-check slice INSIDE the receive loop (select bound), so
// Shutdown's cancel is honored within ~1 s even mid-header.
inline constexpr int kLoopbackRecvPollSliceMs = 1000;
inline constexpr std::size_t kMaxRequestHeaderBytes = 8192; // 8 KiB
inline constexpr const char* kLoopbackRedirectPath = "/";
inline constexpr const char* kLoopbackHostPrefix = "127.0.0.1:";

} // namespace account
} // namespace emebalachat
