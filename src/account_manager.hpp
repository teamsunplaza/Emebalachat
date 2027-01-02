#pragma once

// ---------------------------------------------------------------------------
// account_manager (261226_0001 Wave 3 Unit F, T3-Auth, blueprint §3.4.5 +
// decisions.md D4 locked race protocol)
//
// Background worker + mutex-guarded AccountSnapshot for the Family ID session.
//
//   * single worker thread (lazy start, joined at Shutdown);
//   * atomic op-generation discards stale completions after Cancel/Logout;
//   * single-flight refresh under the Local\Emebala_AccountSession_<fnv1a>
//     mutex held ACROSS re-read + POST /api/auth/refresh + atomic write
//     (D4: a concurrent refresh reuse revokes the whole family_id server
//     side, so the cross-process critical section must cover the network
//     call; WAIT_ABANDONED = acquired, overall bound 20 s);
//   * compare refresh_token + updated_at_ms (NOT mtime) for sibling adoption;
//   * terminal 401/403 ACCOUNT_LOCKED clears the store -> Guest (local
//     settings untouched); transient network/5xx/429 preserves the session
//     (offline grace); logout clears local immediately, server call is
//     fire-and-forget;
//   * HARD LOGGING BAN (SEC-03): even with diag enabled + content, never log
//     auth_url / code / verifier / state / nonce / Authorization / JWT /
//     refresh_token / id_token / email / name / avatar or any /api/auth/*
//     body — opaque shape codes only (AUTH/Refresh/001 http=401).
//
// WM_APP band (blueprint §0.3.12): 0x507 kMsgOpenAccountDialog,
// 0x508 kMsgAccountStateChanged (0x506 is SystemTray::WM_TRAY_APPLY_STATUS).
// ---------------------------------------------------------------------------

#include <windows.h>

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <filesystem>
#include <deque>
#include <functional>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>

#include "account_store.hpp"
#include "auth_client.hpp"

namespace emebalachat {
namespace account {

inline constexpr UINT kMsgOpenAccountDialog = WM_APP + 0x507;
inline constexpr UINT kMsgAccountStateChanged = WM_APP + 0x508;

enum class AccountOp {
    None,
    SignIn,
    Register,
    GoogleSignIn,
    SignOut,
    Refresh,
    PasswordReset,
    ResendVerification,
    // 270101 W1R-3C: SetPreferences removed with the dead preferences slice
    // (RequestSetPreferences had zero production callers).
    PortalLink, // 261230: POST /api/auth/portal-link (account differentiation)
};

enum class AccountOpResult {
    None,
    Ok,
    RequiresVerification, // register succeeded; email verification pending
    Cancelled,
    InvalidCredentials,
    EmailInUse,
    RateLimited,
    Network,        // transport / timeout / 5xx — session PRESERVED
    ConsentRequired, // Google signup needs consent + a FRESH OAuth run
    LinkRequired,   // 409: unverified email collision
    Locked,         // 403 ACCOUNT_LOCKED
    // 6-seat remediation #8: explicit outcomes for the two codes that must
    // never read as Generic — PASSWORD_BREACHED (register 400, backend
    // index.ts:231) and AUTH_SESSION_EXPIRED (refresh 401, index.ts:554).
    PasswordBreached,
    SessionExpired,
    Generic,
};

struct AccountSnapshot {
    bool signed_in = false;
    std::string email;
    std::string display_name;
    bool email_verified = false;
    bool busy = false;
    AccountOp last_op = AccountOp::None;
    AccountOpResult last_result = AccountOpResult::None;
    std::uint64_t generation = 0;
};

class AccountManager {
public:
    static AccountManager& Instance();

    AccountManager(const AccountManager&) = delete;
    AccountManager& operator=(const AccountManager&) = delete;

    // `hwnd` receives kMsgAccountStateChanged posts (the controller window).
    void SetNotifyHwnd(HWND hwnd);

    // Flag gate: Start(true) loads the LOCAL session only (no network); the
    // worker starts on the first request. Start(false)/Shutdown leave the
    // manager inert — with the flag OFF no entry point ever enqueues work,
    // so there is no network, no listener and no dialog (zero surface).
    void Start(bool enabled);
    void Shutdown();

    bool enabled() const { return enabled_.load(std::memory_order_acquire); }
    AccountSnapshot GetSnapshot() const;

    // 261230 (account differentiation): THE feature gate. Fail-open on
    // availability — auth-disabled builds (flag OFF) stay fully usable — and
    // signed-in users (including the shared supporter account) get every
    // gated feature; guests under flag-ON get the gated subset (bound
    // hotkeys pass through, Explain/back-translate stay off, the hub greys
    // the gated rows and the drag bar/tooltip hide Explain). GetSnapshot() takes snap_mu_; the copy is
    // short and this is called from the hook/worker threads exactly like the
    // existing GetSnapshot consumers (hub RefreshLiveAccountSection), so no
    // extra caching is needed.
    inline bool FeaturesGateOpen() const {
        return !enabled() || GetSnapshot().signed_in;
    }

    // Requests (any thread; work runs on the worker).
    void RequestSignIn(std::string email, std::string password);
    void RequestRegister(std::string email, std::string password,
                         AuthConsent consent);
    // `signup_with_consent` true -> consent attached to the exchange (Create
    // Account mode); false -> Sign-In mode (server answers CONSENT_REQUIRED
    // for a NEW Google user, which the dialog turns into a fresh OAuth run).
    void RequestGoogleSignIn(bool signup_with_consent);
    void RequestSignOut();
    void RequestPasswordReset(std::string email);
    void RequestResendVerification(std::string email);
    void RequestRefresh(); // proactive startup refresh when the JWT is stale
    // 270101 W1R-3C: RequestSetPreferences removed — zero production callers.
    // 261230 (account differentiation): mint + open the account portal page.
    // Refuses (no-op) while the manager is disabled or not signed in; the
    // POST runs on the worker with ONE 401 -> refresh -> retry, and the
    // validated URL opens via ShellExecuteW from that worker (the OAuth flow
    // already does the same). Result rides last_op/last_result (PortalLink).
    void RequestAccountPortal();
    void CancelGoogleFlow(); // cancel flag for the loopback listener

    // ---- pure decision tables (unit-tested) ------------------------------
    // Also a test seam: the AuthResult -> AccountOpResult mapping is pinned
    // directly (PASSWORD_BREACHED / CONSENT_REQUIRED / link_required / 429...).
    static AccountOpResult MapAuthResult(const AuthResult& r, AccountOp op);

    // Test seam: redirect every store IO to a private path (empty = the real
    // %LOCALAPPDATA% path). Set BEFORE Start() in tests; never called in
    // production. Keeps the behavioral race tests off the user's real session.
    void SetStorePathForTest(const std::filesystem::path& path);

    // Test seam (6-seat remediation behavioral suite): load the current
    // store path's session straight into memory (the startup adopt path),
    // so a scenario can re-establish SignedIn after a fail-closed Guest
    // transition without restarting the singleton. Never called in production.
    void AdoptStoreForTest();

    enum class RefreshRaceAction {
        Refresh,        // disk token == failed token -> POST /api/auth/refresh
        AdoptSibling,   // disk token != failed token -> adopt, NO network
        SignedOut,      // file gone -> Guest
    };
    // Step 2-4 of the locked protocol (pre-refresh classification).
    static RefreshRaceAction ClassifyRefreshRace(bool file_exists,
                                                 bool disk_token_matches_failed);
    // Post-refresh write decision under the SAME mutex hold.
    enum class PostRefreshAction {
        WriteRotated,   // disk unchanged -> atomically write the rotated pair
        AdoptSibling,   // disk moved (updated_at_ms or token changed) -> adopt
        SignedOut,      // file vanished mid-refresh -> Guest
    };
    static PostRefreshAction ClassifyPostRefresh(bool file_exists,
                                                 bool disk_token_changed,
                                                 bool disk_updated_at_changed);

    // JWT exp (seconds since epoch) parser for the skew gate; 0 when the
    // token is not a parsable 3-segment JWT (fail: refresh not scheduled).
    static std::uint64_t JwtExpirySeconds(const std::string& jwt);

    // 261230: pure open-redirect guard for the portal URL — true only for an
    // exact "https://api.emebala.org/" prefix (kPortalUrlPrefix), a non-empty
    // path, at most 2048 bytes, and printable ASCII without shell delimiters,
    // so a look-alike host, a downgraded scheme, or command-line injection
    // never reaches ShellExecuteW.
    static bool PortalUrlAllowed(std::string_view url);

private:
    AccountManager() = default;
    ~AccountManager() = default;

    void EnsureWorkerLocked();
    AuthHttpTransport& CurrentTransport();
    void Enqueue(std::function<void()> fn);
    void WorkerLoop();

    void ApplySessionLocked(const SessionData& data); // snap_mu_ held
    void ClearToGuestLocked();                        // snap_mu_ held
    void CompleteOp(std::uint64_t gen, AccountOp op, AccountOpResult result);
    void NotifyStateChanged();

    void DoSignIn(std::uint64_t gen, std::string email, std::string password);
    void DoRegister(std::uint64_t gen, std::string email, std::string password,
                    AuthConsent consent);
    void DoGoogleSignIn(std::uint64_t gen, bool signup_with_consent);
    void DoSignOut(std::uint64_t gen);
    void DoRefresh(std::uint64_t gen);
    void DoPasswordReset(std::uint64_t gen, std::string email);
    void DoResendVerification(std::uint64_t gen, std::string email);
    // 270101 W1R-3C: DoSetPreferences removed with RequestSetPreferences.
    // 261230: portal-link worker op (401 -> ONE DoRefresh -> retry, then the
    // prefix-guarded ShellExecuteW; see RequestAccountPortal).
    void DoAccountPortal(std::uint64_t gen, std::string bearer);

    // The store path actually used (test override or SessionFilePath()).
    std::filesystem::path StorePath() const;

    mutable std::mutex snap_mu_;
    AccountSnapshot snap_;
    SessionData session_; // in-memory credentials (Guest = empty)
    HWND notify_hwnd_ = nullptr;

    std::mutex mu_; // op-generation + worker lifecycle (NOT stopping_)
    std::uint64_t op_gen_ = 0;
    // 270101 W1R-F-05: hook/worker readers use the atomic flag; Start keeps
    // the write under mu_ with the rest of the lifecycle transition.
    std::atomic<bool> enabled_{false};
    // 6-seat remediation #1: stopping_ is read inside the queue_cv_ predicate
    // (under queue_mu_) while Shutdown used to write it under a DIFFERENT
    // mutex and notify outside the CV's lock — a lost wakeup could hang join()
    // forever and the cross-mutex access was a data race. It is now a
    // std::atomic: store BEFORE notify_all, predicate re-checks after wake.
    std::atomic<bool> stopping_{false};
    std::thread worker_;
    std::mutex queue_mu_;
    std::condition_variable queue_cv_;
    std::deque<std::function<void()>> queue_;

    std::atomic<bool> google_cancel_{false};
    // 261230 test seam: intercepts the portal ShellExecuteW so headless
    // suites never launch a browser (empty = production ShellExecuteW).
    // Guarded by snap_mu_; set BEFORE the portal request in tests.
    std::function<bool(const std::wstring&)> portal_open_hook_;
    // Test-only store redirect (empty = production path); set before Start().
    std::filesystem::path store_path_override_;
    AuthHttpTransport* transport_ = nullptr; // set by SetTransportForTest
    WinHttpAuthTransport own_transport_;

public:
    // Test seam: inject the zero-network transport (nullptr restores the
    // production WinHTTP transport). Never called in production.
    void SetTransportForTest(AuthHttpTransport* transport);
    // 261230 test seam: intercept the portal URL open (nullptr restores the
    // production ShellExecuteW). The hook receives the validated URL and
    // answers whether it "opened". Never called in production.
    void SetPortalOpenHookForTest(std::function<bool(const std::wstring&)> hook);
};

} // namespace account
} // namespace emebalachat
