// ---------------------------------------------------------------------------
// account_manager.cpp (261226_0001 Wave 3 Unit F, T3-Auth)
// See the header contract (D4 race protocol + SEC-03 logging ban).
// ---------------------------------------------------------------------------

#include "account_manager.hpp"

#include <windows.h>

#include <cstdio>
#include <utility>

#include "account_constants.hpp"
#include "diag_logger.hpp"
#include "google_loopback_oauth.hpp"

namespace emebalachat {
namespace account {

namespace {

// base64url decode WITHOUT padding (JWT segment form).
bool B64UrlDecodeSegment(std::string_view in, std::string& out) {
    out.clear();
    static const auto val = [](char c) -> int {
        if (c >= 'A' && c <= 'Z') return c - 'A';
        if (c >= 'a' && c <= 'z') return c - 'a' + 26;
        if (c >= '0' && c <= '9') return c - '0' + 52;
        if (c == '-' || c == '+') return 62;
        if (c == '_' || c == '/') return 63;
        return -1;
    };
    out.reserve(in.size() / 4 * 3 + 3);
    int acc = 0;
    int bits = 0;
    for (const char c : in) {
        if (c == '=') break;
        const int v = val(c);
        if (v < 0) return false;
        acc = (acc << 6) | v;
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            out += static_cast<char>((acc >> bits) & 0xFF);
        }
    }
    return true;
}

std::uint64_t NowUnixSeconds() {
    FILETIME ft{};
    ::GetSystemTimeAsFileTime(&ft);
    ULARGE_INTEGER u{};
    u.LowPart = ft.dwLowDateTime;
    u.HighPart = ft.dwHighDateTime;
    constexpr std::uint64_t kEpochDiff = 116444736000000000ull;
    if (u.QuadPart < kEpochDiff) return 0;
    return (u.QuadPart - kEpochDiff) / 10000000ull;
}

std::string BuildRedirectUri(unsigned short port) {
    return std::string("http://127.0.0.1:") + std::to_string(port);
}

} // namespace

namespace {
// Round-2 remediation #5: the SessionEnvelope's `payload` is DPAPI-unsealed
// PLAINTEXT (tokens + identity). This guard zeroes it on EVERY exit path of
// the scope it is declared in (success, failure, early return, exception) —
// the clean alternative to sprinkling SecureClearSessionData over each arm.
struct EnvelopeScrub {
    SessionEnvelope& envelope;
    ~EnvelopeScrub() { SecureClearSessionData(envelope.payload); }
};
} // namespace

std::filesystem::path AccountManager::StorePath() const {
    // Test redirect (settable before Start); production always answers the
    // shared %LOCALAPPDATA% envelope path.
    return store_path_override_.empty() ? SessionFilePath() : store_path_override_;
}

void AccountManager::SetStorePathForTest(const std::filesystem::path& path) {
    store_path_override_ = path;
}

void AccountManager::AdoptStoreForTest() {
    SessionEnvelope env;
    const SessionReadOutcome outcome = ReadSession(StorePath(), env);
    if (outcome == SessionReadOutcome::Ok) {
        std::lock_guard<std::mutex> lock(snap_mu_);
        ApplySessionLocked(env.payload);
    }
}

AccountManager& AccountManager::Instance() {
    static AccountManager instance;
    return instance;
}

void AccountManager::SetTransportForTest(AuthHttpTransport* transport) {
    transport_ = transport;
}

void AccountManager::SetNotifyHwnd(HWND hwnd) {
    std::lock_guard<std::mutex> lock(snap_mu_);
    notify_hwnd_ = hwnd;
}

// ---- pure decision tables -------------------------------------------------

AccountManager::RefreshRaceAction AccountManager::ClassifyRefreshRace(
    bool file_exists, bool disk_token_matches_failed) {
    if (!file_exists) return RefreshRaceAction::SignedOut;
    if (!disk_token_matches_failed) return RefreshRaceAction::AdoptSibling;
    return RefreshRaceAction::Refresh;
}

AccountManager::PostRefreshAction AccountManager::ClassifyPostRefresh(
    bool file_exists, bool disk_token_changed, bool disk_updated_at_changed) {
    if (!file_exists) return PostRefreshAction::SignedOut;
    if (disk_token_changed || disk_updated_at_changed) {
        return PostRefreshAction::AdoptSibling;
    }
    return PostRefreshAction::WriteRotated;
}

std::uint64_t AccountManager::JwtExpirySeconds(const std::string& jwt) {
    // header.payload.signature — decode ONLY the payload (no verification:
    // this is a staleness hint, never an authorization decision).
    const std::size_t first = jwt.find('.');
    if (first == std::string::npos || first == 0) return 0;
    const std::size_t second = jwt.find('.', first + 1);
    if (second == std::string::npos || second <= first + 1) return 0;
    std::string payload;
    if (!B64UrlDecodeSegment(
            std::string_view(jwt).substr(first + 1, second - first - 1),
            payload)) {
        return 0;
    }
    const std::size_t exp_pos = payload.find("\"exp\"");
    if (exp_pos == std::string::npos) return 0;
    const std::size_t colon = payload.find(':', exp_pos + 5);
    if (colon == std::string::npos) return 0;
    std::size_t i = colon + 1;
    while (i < payload.size() && (payload[i] == ' ' || payload[i] == '\t')) {
        ++i;
    }
    std::uint64_t value = 0;
    bool any = false;
    while (i < payload.size() && payload[i] >= '0' && payload[i] <= '9') {
        value = value * 10 + static_cast<std::uint64_t>(payload[i] - '0');
        any = true;
        ++i;
    }
    return any ? value : 0;
}

AccountOpResult AccountManager::MapAuthResult(const AuthResult& r,
                                              AccountOp op) {
    if (r.transport_failed) return AccountOpResult::Network;
    if (r.parse_failed) return AccountOpResult::Generic;
    const int status = r.http_status;
    if (status >= 200 && status < 300) return AccountOpResult::Ok;
    if (status >= 500) return AccountOpResult::Network; // transient server
    if (status == 429) return AccountOpResult::RateLimited;
    if (status == 403) return AccountOpResult::Locked;
    if (status == 401) {
        return (op == AccountOp::SignIn || op == AccountOp::GoogleSignIn)
                   ? AccountOpResult::InvalidCredentials
                   : AccountOpResult::Generic;
    }
    if (status == 409) {
        if (op == AccountOp::GoogleSignIn &&
            r.error_code == "link_required") {
            return AccountOpResult::LinkRequired;
        }
        return AccountOpResult::EmailInUse; // register / tombstone
    }
    if (status == 400 && r.error_code == "PASSWORD_BREACHED") {
        // Backend register path rejects a breached password BEFORE the user
        // row is written - an explicit outcome, never Generic (remediation #8).
        return AccountOpResult::PasswordBreached;
    }
    if (status == 400 && r.error_code == "CONSENT_REQUIRED") {
        return AccountOpResult::ConsentRequired;
    }
    return AccountOpResult::Generic;
}

// ---- snapshot --------------------------------------------------------------

AccountSnapshot AccountManager::GetSnapshot() const {
    std::lock_guard<std::mutex> lock(snap_mu_);
    return snap_;
}

void AccountManager::ApplySessionLocked(const SessionData& data) {
    session_ = data;
    snap_.signed_in = true;
    snap_.email = data.user.email;
    snap_.display_name = data.user.name;
    snap_.email_verified = data.user.email_verified;
}

void AccountManager::ClearToGuestLocked() {
    SecureClearSessionData(session_);
    snap_.signed_in = false;
    snap_.email.clear();
    snap_.display_name.clear();
    snap_.email_verified = false;
}

void AccountManager::NotifyStateChanged() {
    HWND h = nullptr;
    {
        std::lock_guard<std::mutex> lock(snap_mu_);
        h = notify_hwnd_;
    }
    if (h != nullptr && ::IsWindow(h)) {
        ::PostMessageW(h, kMsgAccountStateChanged, 0, 0);
    }
}

void AccountManager::CompleteOp(std::uint64_t gen, AccountOp op,
                                AccountOpResult result) {
    {
        std::lock_guard<std::mutex> lock(snap_mu_);
        if (gen != snap_.generation) {
            return; // stale completion (Cancel / Logout bumped the generation)
        }
        snap_.busy = false;
        snap_.last_op = op;
        snap_.last_result = result;
    }
    NotifyStateChanged();
}

// ---- worker ---------------------------------------------------------------

void AccountManager::EnsureWorkerLocked() {
    if (worker_.joinable() || stopping_) return;
    worker_ = std::thread([this] { WorkerLoop(); });
}

void AccountManager::Enqueue(std::function<void()> fn) {
    {
        // stopping_ is checked under the SAME mutex the CV predicate uses
        // (round-2 #1): a task can never be queued after Shutdown latched it.
        std::lock_guard<std::mutex> lock(queue_mu_);
        if (stopping_.load(std::memory_order_acquire)) return;
        queue_.push_back(std::move(fn));
    }
    {
        std::lock_guard<std::mutex> lock(mu_);
        EnsureWorkerLocked();
    }
    queue_cv_.notify_one();
}

void AccountManager::WorkerLoop() {
    for (;;) {
        std::function<void()> task;
        {
            std::unique_lock<std::mutex> lock(queue_mu_);
            queue_cv_.wait(lock,
                           [this] { return stopping_ || !queue_.empty(); });
            if (queue_.empty()) {
                if (stopping_) return;
                continue;
            }
            task = std::move(queue_.front());
            queue_.pop_front();
        }
        task();
    }
}

// ---- lifecycle ------------------------------------------------------------

void AccountManager::Start(bool enabled) {
    std::uint64_t refresh_gen = 0;
    bool schedule_refresh = false;
    int load_outcome = -1; // -1 = not read (flag off)
    {
        std::lock_guard<std::mutex> lock(mu_);
        if (stopping_) return;
        enabled_ = enabled;
        if (!enabled_) {
            // Flag OFF: no file read, no worker, no network — zero surface.
            return;
        }
        // LOCAL session load only (no network at Start).
        SessionEnvelope env;
        EnvelopeScrub env_scrub{env}; // round-2 #5: plaintext scrubbed on exit
        const SessionReadOutcome outcome = ReadSession(StorePath(), env);
        load_outcome = static_cast<int>(outcome);
        if (outcome == SessionReadOutcome::Ok) {
            std::lock_guard<std::mutex> snap_lock(snap_mu_);
            ApplySessionLocked(env.payload);
            const std::uint64_t exp = JwtExpirySeconds(env.payload.token);
            const std::uint64_t now = NowUnixSeconds();
            if (exp == 0 ||
                exp <= now + static_cast<std::uint64_t>(kJwtRefreshSkewSec)) {
                // JWT already inside the refresh skew -> single-flight
                // refresh on the worker (still flag-gated: only reached
                // when enabled_ is true).
                refresh_gen = ++op_gen_;
                snap_.generation = refresh_gen;
                snap_.busy = true;
                snap_.last_op = AccountOp::Refresh;
                snap_.last_result = AccountOpResult::None;
                schedule_refresh = true;
            }
        }
    }
    if (schedule_refresh) {
        Enqueue([this, refresh_gen] { DoRefresh(refresh_gen); });
    } else if (load_outcome > 0 &&
               load_outcome != static_cast<int>(SessionReadOutcome::Missing)) {
        // Shape-only: never log which field failed.
        DIAG_F("AUTH/Manager/001: session load outcome=%d\n", load_outcome);
    }
}

void AccountManager::Shutdown() {
    // Round-2 remediation #1: the store AND the notify happen UNDER
    // queue_mu_ — the waiter evaluates the CV predicate while holding that
    // same mutex, so a notify issued outside it could still land between the
    // predicate check and the actual block (classic lost wakeup) and join()
    // would hang forever. Sequence: cancel flag first (unblocks a loopback
    // recv), then {queue_mu_: store stopping_ + notify_all}, then join under
    // mu_ so a racing Enqueue::EnsureWorkerLocked can never spawn a second
    // thread after the join (it sees stopping_ and refuses).
    google_cancel_.store(true, std::memory_order_release); // unblock loopback
    {
        std::lock_guard<std::mutex> lock(queue_mu_);
        stopping_.store(true, std::memory_order_release);
        queue_cv_.notify_all();
    }
    {
        std::lock_guard<std::mutex> lock(mu_);
        if (worker_.joinable()) worker_.join();
    }
    std::lock_guard<std::mutex> lock(snap_mu_);
    SecureClearSessionData(session_);
}

// ---- requests -------------------------------------------------------------

void AccountManager::RequestSignIn(std::string email, std::string password) {
    if (!enabled_) return;
    std::uint64_t gen = 0;
    {
        std::lock_guard<std::mutex> lock(mu_);
        gen = ++op_gen_;
    }
    {
        std::lock_guard<std::mutex> lock(snap_mu_);
        snap_.generation = gen;
        snap_.busy = true;
        snap_.last_op = AccountOp::SignIn;
        snap_.last_result = AccountOpResult::None;
    }
    Enqueue([this, gen, email = std::move(email),
             password = std::move(password)]() mutable {
        DoSignIn(gen, std::move(email), std::move(password));
    });
}

void AccountManager::RequestRegister(std::string email, std::string password,
                                     AuthConsent consent) {
    if (!enabled_) return;
    std::uint64_t gen = 0;
    {
        std::lock_guard<std::mutex> lock(mu_);
        gen = ++op_gen_;
    }
    {
        std::lock_guard<std::mutex> lock(snap_mu_);
        snap_.generation = gen;
        snap_.busy = true;
        snap_.last_op = AccountOp::Register;
        snap_.last_result = AccountOpResult::None;
    }
    Enqueue([this, gen, email = std::move(email),
             password = std::move(password),
             consent = std::move(consent)]() mutable {
        DoRegister(gen, std::move(email), std::move(password),
                   std::move(consent));
    });
}

void AccountManager::RequestGoogleSignIn(bool signup_with_consent) {
    if (!enabled_) return;
    google_cancel_.store(false, std::memory_order_release); // fresh flow
    std::uint64_t gen = 0;
    {
        std::lock_guard<std::mutex> lock(mu_);
        gen = ++op_gen_;
    }
    {
        std::lock_guard<std::mutex> lock(snap_mu_);
        snap_.generation = gen;
        snap_.busy = true;
        snap_.last_op = AccountOp::GoogleSignIn;
        snap_.last_result = AccountOpResult::None;
    }
    Enqueue([this, gen, signup_with_consent] {
        DoGoogleSignIn(gen, signup_with_consent);
    });
}

void AccountManager::RequestSignOut() {
    if (!enabled_) return; // flag OFF: zero surface (no worker, no network)
    // Local state clears IMMEDIATELY (UI flips to Guest at once); the file
    // clear + server revoke ride the worker (fire-and-forget).
    std::uint64_t gen = 0;
    std::string token;
    {
        std::lock_guard<std::mutex> lock(mu_);
        gen = ++op_gen_;
    }
    {
        std::lock_guard<std::mutex> lock(snap_mu_);
        token = session_.refresh_token;
        ClearToGuestLocked();
        snap_.generation = gen;
        snap_.busy = true;
        snap_.last_op = AccountOp::SignOut;
        snap_.last_result = AccountOpResult::None;
    }
    Enqueue([this, gen, token = std::move(token)]() mutable {
        // 6-seat remediation #13: never silently skip the local clear. Try
        // the gated delete first; if the gate times out or the delete fails,
        // fall back to a bounded direct DeleteFileW loop, then VERIFY the
        // file is actually gone - only a verified removal reports Ok.
        const std::filesystem::path path = StorePath();
        {
            SessionMutex guard(path);
            if (guard.acquired()) {
                ClearSession(path);
            }
        }
        auto file_gone = [&path]() {
            const DWORD attrs = ::GetFileAttributesW(path.c_str());
            if (attrs == INVALID_FILE_ATTRIBUTES) {
                const DWORD err = ::GetLastError();
                return err == ERROR_FILE_NOT_FOUND ||
                       err == ERROR_PATH_NOT_FOUND;
            }
            return false;
        };
        if (!file_gone()) {
            for (int attempt = 0; attempt < 3 && !file_gone(); ++attempt) {
                if (::DeleteFileW(path.c_str())) break;
                ::Sleep(static_cast<DWORD>(100 * (attempt + 1)));
            }
        }
        const bool cleared = file_gone();
        if (!cleared) {
            DIAG_F("AUTH/SignOut/001: local session file still present after "
                   "gated + fallback delete\n");
        }
        // Fire-and-forget server revoke (short logout timeouts; failure only
        // means the server row revokes at its own 30d expiry).
        if (!token.empty()) {
            AuthClient client(CurrentTransport());
            client.Logout(token);
        }
        SecureZeroMemory(token.data(), token.capacity());
        token.clear();
        CompleteOp(gen, AccountOp::SignOut,
                   cleared ? AccountOpResult::Ok : AccountOpResult::Generic);
    });
}

void AccountManager::RequestPasswordReset(std::string email) {
    if (!enabled_) return;
    std::uint64_t gen = 0;
    {
        std::lock_guard<std::mutex> lock(mu_);
        gen = ++op_gen_;
    }
    {
        std::lock_guard<std::mutex> lock(snap_mu_);
        snap_.generation = gen;
        snap_.busy = true;
        snap_.last_op = AccountOp::PasswordReset;
        snap_.last_result = AccountOpResult::None;
    }
    Enqueue([this, gen, email = std::move(email)]() mutable {
        DoPasswordReset(gen, std::move(email));
    });
}

void AccountManager::RequestResendVerification(std::string email) {
    if (!enabled_) return;
    std::uint64_t gen = 0;
    {
        std::lock_guard<std::mutex> lock(mu_);
        gen = ++op_gen_;
    }
    {
        std::lock_guard<std::mutex> lock(snap_mu_);
        snap_.generation = gen;
        snap_.busy = true;
        snap_.last_op = AccountOp::ResendVerification;
        snap_.last_result = AccountOpResult::None;
    }
    Enqueue([this, gen, email = std::move(email)]() mutable {
        DoResendVerification(gen, std::move(email));
    });
}

void AccountManager::RequestRefresh() {
    if (!enabled_) return;
    std::uint64_t gen = 0;
    {
        std::lock_guard<std::mutex> lock(mu_);
        gen = ++op_gen_;
    }
    {
        std::lock_guard<std::mutex> lock(snap_mu_);
        snap_.generation = gen;
        snap_.busy = true;
        snap_.last_op = AccountOp::Refresh;
        snap_.last_result = AccountOpResult::None;
    }
    Enqueue([this, gen] { DoRefresh(gen); });
}

void AccountManager::RequestSetPreferences(bool news) {
    if (!enabled_) return;
    std::uint64_t gen = 0;
    {
        std::lock_guard<std::mutex> lock(mu_);
        gen = ++op_gen_;
    }
    {
        std::lock_guard<std::mutex> lock(snap_mu_);
        snap_.generation = gen;
        snap_.busy = true;
        snap_.last_op = AccountOp::SetPreferences;
        snap_.last_result = AccountOpResult::None;
    }
    Enqueue([this, gen, news] { DoSetPreferences(gen, news); });
}

void AccountManager::CancelGoogleFlow() {
    google_cancel_.store(true, std::memory_order_release);
}

// ---- worker operations ----------------------------------------------------

AuthHttpTransport& AccountManager::CurrentTransport() {
    return transport_ != nullptr ? *transport_ : own_transport_;
}

void AccountManager::DoSignIn(std::uint64_t gen, std::string email,
                              std::string password) {
    AuthClient client(CurrentTransport());
    AuthSessionData session;
    const AuthResult r = client.Login(email, password, session);
    SecureZeroMemory(password.data(), password.capacity());
    password.clear();
    email.clear();
    if (!r.ok()) {
        DIAG_F("AUTH/SignIn/001: http=%d transport=%d\n", r.http_status,
               r.transport_failed ? 1 : 0);
        CompleteOp(gen, AccountOp::SignIn, MapAuthResult(r, AccountOp::SignIn));
        return;
    }
    // Persist under the session mutex, then adopt. 6-seat remediation #2
    // (adjacent scan): if the pair cannot reach disk we clear to Guest with
    // an explicit error instead of adopting - memory must never hold a token
    // the store does not, or a later refresh would adopt the stale disk pair.
    {
        SessionMutex guard(StorePath());
        const bool written =
            guard.acquired() && WriteSession(StorePath(), session);
        if (!written) {
            DIAG_F("AUTH/SignIn/002: session persist failed; staying Guest\n");
            SecureClearSessionData(session);
            CompleteOp(gen, AccountOp::SignIn, AccountOpResult::Generic);
            return;
        }
    }
    {
        std::lock_guard<std::mutex> lock(snap_mu_);
        if (gen == snap_.generation) ApplySessionLocked(session);
    }
    SecureClearSessionData(session);
    CompleteOp(gen, AccountOp::SignIn, AccountOpResult::Ok);
}

void AccountManager::DoRegister(std::uint64_t gen, std::string email,
                                std::string password, AuthConsent consent) {
    AuthClient client(CurrentTransport());
    AuthSessionData session;
    const AuthResult r = client.Register(email, password, consent, session);
    SecureZeroMemory(password.data(), password.capacity());
    password.clear();
    email.clear();
    if (!r.ok()) {
        DIAG_F("AUTH/Register/001: http=%d transport=%d\n", r.http_status,
               r.transport_failed ? 1 : 0);
        CompleteOp(gen, AccountOp::Register,
                   MapAuthResult(r, AccountOp::Register));
        return;
    }
    {
        SessionMutex guard(StorePath());
        const bool written =
            guard.acquired() && WriteSession(StorePath(), session);
        if (!written) {
            DIAG_F("AUTH/Register/002: session persist failed; staying Guest\n");
            SecureClearSessionData(session);
            CompleteOp(gen, AccountOp::Register, AccountOpResult::Generic);
            return;
        }
    }
    {
        std::lock_guard<std::mutex> lock(snap_mu_);
        if (gen == snap_.generation) ApplySessionLocked(session);
    }
    SecureClearSessionData(session);
    // D5: consume the register session directly (requires_verification:true
    // is surfaced as its own result so the dialog shows the check-email line).
    CompleteOp(gen, AccountOp::Register, AccountOpResult::RequiresVerification);
}

void AccountManager::DoGoogleSignIn(std::uint64_t gen,
                                    bool signup_with_consent) {
    oauth::PkcePair pkce;
    if (!oauth::GeneratePkce(pkce)) {
        CompleteOp(gen, AccountOp::GoogleSignIn, AccountOpResult::Generic);
        return;
    }
    const oauth::LoopbackResult lr =
        oauth::RunLoopbackAuthorization(pkce, google_cancel_);
    // The verifier stays alive for the exchange below; zero it on EVERY exit.
    struct VerifierGuard {
        std::string& v;
        ~VerifierGuard() {
            SecureZeroMemory(v.data(), v.capacity());
            v.clear();
        }
    } verifier_guard{pkce.code_verifier};

    if (!lr.ok) {
        const AccountOpResult result =
            lr.cancelled ? AccountOpResult::Cancelled
                         : AccountOpResult::Generic; // deadline / launch fail
        DIAG_F("AUTH/Google/001: loopback finished ok=%d cancelled=%d "
               "timed_out=%d\n",
               lr.ok ? 1 : 0, lr.cancelled ? 1 : 0, lr.timed_out ? 1 : 0);
        CompleteOp(gen, AccountOp::GoogleSignIn, result);
        return;
    }

    // Phase 1: nonce == code_challenge (live api.emebala.org contract).
    const std::string nonce = pkce.code_challenge;
    const std::string redirect_uri = BuildRedirectUri(lr.port);
    AuthConsent consent;
    const AuthConsent* consent_ptr = nullptr;
    if (signup_with_consent) {
        consent = BuildDefaultConsent();
        consent_ptr = &consent;
    }
    AuthClient client(CurrentTransport());
    AuthSessionData session;
    const AuthResult r = client.GoogleExchange(
        lr.capture.code, pkce.code_verifier, redirect_uri, nonce, consent_ptr,
        session);
    // The authorization code is single-use and now consumed.
    SecureZeroMemory(const_cast<char*>(lr.capture.code.data()),
                     lr.capture.code.capacity());
    if (!r.ok()) {
        DIAG_F("AUTH/Google/002: http=%d transport=%d code_present=%d\n",
               r.http_status, r.transport_failed ? 1 : 0,
               r.error_code.empty() ? 0 : 1);
        // ConsentRequired / LinkRequired / Locked / RateLimited ride
        // MapAuthResult; the dialog starts a FRESH loopback on
        // ConsentRequired (this code was already consumed at Google).
        CompleteOp(gen, AccountOp::GoogleSignIn,
                   MapAuthResult(r, AccountOp::GoogleSignIn));
        SecureClearSessionData(session);
        return;
    }
    {
        SessionMutex guard(StorePath());
        const bool written =
            guard.acquired() && WriteSession(StorePath(), session);
        if (!written) {
            DIAG_F("AUTH/Google/003: session persist failed; staying Guest\n");
            SecureClearSessionData(session);
            CompleteOp(gen, AccountOp::GoogleSignIn, AccountOpResult::Generic);
            return;
        }
    }
    {
        std::lock_guard<std::mutex> lock(snap_mu_);
        if (gen == snap_.generation) ApplySessionLocked(session);
    }
    SecureClearSessionData(session);
    CompleteOp(gen, AccountOp::GoogleSignIn, AccountOpResult::Ok);
}

void AccountManager::DoSignOut(std::uint64_t gen) {
    // Implemented inline in RequestSignOut (fire-and-forget shape); this
    // entry exists so the op table stays exhaustive.
    CompleteOp(gen, AccountOp::SignOut, AccountOpResult::Ok);
}

void AccountManager::DoRefresh(std::uint64_t gen) {
    // Snapshot the failed token BEFORE taking the cross-process gate.
    std::string failed_token;
    bool nothing_to_refresh = false;
    {
        std::lock_guard<std::mutex> lock(snap_mu_);
        nothing_to_refresh =
            !snap_.signed_in || session_.refresh_token.empty();
        if (!nothing_to_refresh) failed_token = session_.refresh_token;
    }
    if (nothing_to_refresh) {
        CompleteOp(gen, AccountOp::Refresh, AccountOpResult::Ok);
        return;
    }

    const std::filesystem::path path = StorePath();
    // Round-2 remediation #5: plaintext envelope payloads are scrubbed by
    // RAII on every path out of this function.
    SessionEnvelope env;
    EnvelopeScrub env_scrub{env};
    // D4: the mutex is held ACROSS re-read + POST /refresh + atomic write.
    SessionMutex guard(path);
    if (!guard.acquired()) {
        // Could not get the gate within 20 s: preserve the session (offline
        // grace) rather than risk a concurrent-refresh reuse revocation.
        DIAG_F("AUTH/Refresh/000: session gate unavailable (%s)\n",
               guard.failure_reason());
        SecureZeroMemory(failed_token.data(), failed_token.capacity());
        CompleteOp(gen, AccountOp::Refresh, AccountOpResult::Network);
        return;
    }

    // Step 2: re-read the file inside the gate (env declared above so the
    // RAII scrubber owns its plaintext for the whole function).
    const SessionReadOutcome outcome = ReadSession(path, env);
    const bool file_exists = (outcome != SessionReadOutcome::Missing);
    const bool disk_matches =
        (outcome == SessionReadOutcome::Ok) &&
        env.payload.refresh_token == failed_token;

    switch (ClassifyRefreshRace(file_exists, disk_matches)) {
        case RefreshRaceAction::SignedOut: {
            SecureZeroMemory(failed_token.data(), failed_token.capacity());
            {
                std::lock_guard<std::mutex> lock(snap_mu_);
                if (gen == snap_.generation) ClearToGuestLocked();
            }
            CompleteOp(gen, AccountOp::Refresh, AccountOpResult::Ok);
            return;
        }
        case RefreshRaceAction::AdoptSibling: {
            // A sibling app rotated the pair between our failure and this
            // gate acquisition: adopt WITHOUT calling /api/auth/refresh
            // (the old token would revoke the whole family_id).
            DIAG_F("AUTH/Refresh/001: sibling rotation adopted, no network\n");
            if (outcome == SessionReadOutcome::Ok) {
                std::lock_guard<std::mutex> lock(snap_mu_);
                if (gen == snap_.generation) {
                    ApplySessionLocked(env.payload);
                }
            }
            SecureZeroMemory(failed_token.data(), failed_token.capacity());
            CompleteOp(gen, AccountOp::Refresh, AccountOpResult::Ok);
            return;
        }
        case RefreshRaceAction::Refresh:
            break;
    }

    // Step 5: POST /api/auth/refresh (<= 15 s) while STILL holding the gate.
    AuthClient client(CurrentTransport());
    AuthSessionData rotated;
    const AuthResult r = client.Refresh(env.payload.refresh_token, rotated);
    if (!r.ok()) {
        const bool terminal =
            r.http_status == 401 || r.http_status == 403;
        DIAG_F("AUTH/Refresh/002: http=%d transport=%d terminal=%d\n",
               r.http_status, r.transport_failed ? 1 : 0, terminal ? 1 : 0);
        if (terminal) {
            // Terminal: 401 AUTH_SESSION_EXPIRED (reuse/revoked) or 403
            // ACCOUNT_LOCKED -> clear the store, Guest (local settings stay).
            ClearSession(path);
            {
                std::lock_guard<std::mutex> lock(snap_mu_);
                if (gen == snap_.generation) ClearToGuestLocked();
            }
            SecureZeroMemory(failed_token.data(), failed_token.capacity());
            // 401 here IS AUTH_SESSION_EXPIRED (or an outright revoke) -
            // an explicit outcome, never Generic (remediation #8).
            CompleteOp(gen, AccountOp::Refresh,
                       r.http_status == 403 ? AccountOpResult::Locked
                                            : AccountOpResult::SessionExpired);
            return;
        }
        // Transient (transport / 429 / 5xx): PRESERVE the session — offline
        // grace; the next trigger retries.
        SecureZeroMemory(failed_token.data(), failed_token.capacity());
        CompleteOp(gen, AccountOp::Refresh, AccountOpResult::Network);
        return;
    }

    // Step 6: STILL under the same mutex — re-read before writing; adopt on
    // any sibling movement (token OR updated_at_ms; never mtime).
    SessionEnvelope post;
    EnvelopeScrub post_scrub{post};
    const SessionReadOutcome post_out = ReadSession(path, post);
    const bool post_exists = (post_out != SessionReadOutcome::Missing);
    const bool token_changed =
        (post_out == SessionReadOutcome::Ok) &&
        post.payload.refresh_token != env.payload.refresh_token;
    const bool updated_changed =
        (post_out == SessionReadOutcome::Ok) &&
        post.updated_at_ms != env.updated_at_ms;

    switch (ClassifyPostRefresh(post_exists, token_changed, updated_changed)) {
        case PostRefreshAction::SignedOut: {
            std::lock_guard<std::mutex> lock(snap_mu_);
            if (gen == snap_.generation) ClearToGuestLocked();
            break;
        }
        case PostRefreshAction::AdoptSibling: {
            DIAG_F("AUTH/Refresh/003: post-refresh sibling movement; "
                   "adopting disk instead of overwriting\n");
            if (post_out == SessionReadOutcome::Ok) {
                std::lock_guard<std::mutex> lock(snap_mu_);
                if (gen == snap_.generation) ApplySessionLocked(post.payload);
            }
            break;
        }
        case PostRefreshAction::WriteRotated: {
            // 6-seat remediation #2: a rotated pair that cannot reach disk
            // must NEVER be adopted in memory - the next refresh would then
            // see disk != memory, adopt the STALE disk token, and a refresh
            // reuse revokes the whole family_id. Bounded retry, then fail
            // closed to Guest with an explicit error (no divergence).
            bool written = WriteSession(path, rotated);
            if (!written) written = WriteSession(path, rotated); // bounded retry
            if (!written) {
                DIAG_F("AUTH/Refresh/004: atomic write failed after retry; "
                       "clearing in-memory session (no memory/disk divergence)\n");
                {
                    std::lock_guard<std::mutex> lock(snap_mu_);
                    if (gen == snap_.generation) ClearToGuestLocked();
                }
                SecureZeroMemory(failed_token.data(), failed_token.capacity());
                SecureClearSessionData(rotated);
                CompleteOp(gen, AccountOp::Refresh, AccountOpResult::Generic);
                return;
            }
            std::lock_guard<std::mutex> lock(snap_mu_);
            if (gen == snap_.generation) ApplySessionLocked(rotated);
            break;
        }
    }
    SecureZeroMemory(failed_token.data(), failed_token.capacity());
    SecureClearSessionData(rotated);
    CompleteOp(gen, AccountOp::Refresh, AccountOpResult::Ok);
}

void AccountManager::DoPasswordReset(std::uint64_t gen, std::string email) {
    AuthClient client(CurrentTransport());
    const AuthResult r = client.PasswordResetRequest(email);
    email.clear();
    if (!r.ok()) {
        DIAG_F("AUTH/PasswordReset/001: http=%d transport=%d\n", r.http_status,
               r.transport_failed ? 1 : 0);
    }
    CompleteOp(gen, AccountOp::PasswordReset,
               r.ok() ? AccountOpResult::Ok
                      : MapAuthResult(r, AccountOp::PasswordReset));
}

void AccountManager::DoResendVerification(std::uint64_t gen,
                                          std::string email) {
    AuthClient client(CurrentTransport());
    const AuthResult r = client.ResendVerification(email);
    email.clear();
    if (!r.ok()) {
        DIAG_F("AUTH/Resend/001: http=%d transport=%d\n", r.http_status,
               r.transport_failed ? 1 : 0);
    }
    CompleteOp(gen, AccountOp::ResendVerification,
               r.ok() ? AccountOpResult::Ok
                      : MapAuthResult(r, AccountOp::ResendVerification));
}

void AccountManager::DoSetPreferences(std::uint64_t gen, bool news) {
    std::string bearer;
    bool signed_in = false;
    {
        std::lock_guard<std::mutex> lock(snap_mu_);
        signed_in = snap_.signed_in;
        if (signed_in) bearer = session_.token;
    }
    // 6-seat remediation #3: CompleteOp locks snap_mu_ itself - calling it
    // while the guard above was live deadlocked every signed-out request
    // permanently. The guard is released before any CompleteOp path.
    if (!signed_in) {
        CompleteOp(gen, AccountOp::SetPreferences, AccountOpResult::Generic);
        return;
    }
    AuthClient client(CurrentTransport());
    bool news_out = false;
    const AuthResult r = client.PutPreferences(bearer, news, news_out);
    SecureZeroMemory(bearer.data(), bearer.capacity());
    bearer.clear();
    if (!r.ok()) {
        DIAG_F("AUTH/Prefs/001: http=%d transport=%d\n", r.http_status,
               r.transport_failed ? 1 : 0);
    }
    CompleteOp(gen, AccountOp::SetPreferences,
               r.ok() ? AccountOpResult::Ok
                      : MapAuthResult(r, AccountOp::SetPreferences));
}

} // namespace account
} // namespace emebalachat
