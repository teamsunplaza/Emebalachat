// ---------------------------------------------------------------------------
// telemetry_client.cpp (261226_0001 Wave 4a Unit G, T4a telemetry; remediation
// 261226_0001 Wave 4a remediation P1-1..P2-6)
// See the header contract. Shape-only DIAG lines: never the payload, never a
// header value, never an exception.
// ---------------------------------------------------------------------------

#include "telemetry_client.hpp"

#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstring>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include <windows.h>
#include <winhttp.h>

#include "config.hpp"
#include "diag_logger.hpp"
#include "version.hpp"

namespace emebalachat {
namespace telemetry {

namespace {

std::atomic<int> g_runtime_consent{static_cast<int>(TelemetryConsent::Unset)};

std::wstring WidenAscii(std::string_view s) {
    std::wstring out;
    out.reserve(s.size());
    for (const char ch : s) {
        out += static_cast<wchar_t>(static_cast<unsigned char>(ch));
    }
    return out;
}

// ---- dedicated abort slot (single-owner close; every handle access is under
// the request state's mutex — remediation P2-5) ------------------------------

struct TelemetryRequestState {
    std::mutex mu;
    HINTERNET handle = nullptr;
    bool closed_by_abort = false;
};

std::mutex g_tel_slot_mu;
std::shared_ptr<TelemetryRequestState> g_tel_slot;

class ScopedTelemetryRequest {
public:
    explicit ScopedTelemetryRequest(HINTERNET h)
        : state_(std::make_shared<TelemetryRequestState>()) {
        state_->handle = h;
        std::lock_guard<std::mutex> lock(g_tel_slot_mu);
        g_tel_slot = state_;
    }
    ~ScopedTelemetryRequest() {
        if (state_) {
            {
                std::lock_guard<std::mutex> lock(state_->mu);
                if (state_->handle != nullptr && !state_->closed_by_abort) {
                    ::WinHttpCloseHandle(state_->handle);
                }
                state_->handle = nullptr;
            }
            std::lock_guard<std::mutex> slot_lock(g_tel_slot_mu);
            if (g_tel_slot == state_) g_tel_slot.reset();
        }
    }
    ScopedTelemetryRequest(const ScopedTelemetryRequest&) = delete;
    ScopedTelemetryRequest& operator=(const ScopedTelemetryRequest&) = delete;
    // The ONLY reader of state_->handle; guarded by state_->mu so the abort
    // thread's write can never race an unsynchronized read.
    HINTERNET get() const {
        if (!state_) return nullptr;
        std::lock_guard<std::mutex> lock(state_->mu);
        return state_->closed_by_abort ? nullptr : state_->handle;
    }

private:
    std::shared_ptr<TelemetryRequestState> state_;
};

// ---- absolute monotonic deadline (remediation P1-4) ------------------------

// Runs ONE transport call under a single monotonic budget. At expiry a
// watchdog trips the abort latch and closes any in-flight WinHTTP handle, so
// a slow header or a dripping response body can never outlive the deadline.
TelemetryTransportResponse RunTransportBounded(TelemetryTransport& transport,
                                               std::string_view body,
                                               std::atomic<bool>& abort_flag,
                                               int deadline_ms,
                                               bool& timed_out) {
    timed_out = false;
    if (deadline_ms <= 0) {
        return transport.PostPing(body, &abort_flag);
    }
    std::mutex mu;
    std::condition_variable cv;
    bool done = false;
    bool fired = false;
    std::thread watchdog([&]() {
        std::unique_lock<std::mutex> lock(mu);
        if (!cv.wait_for(lock, std::chrono::milliseconds(deadline_ms),
                         [&]() { return done; })) {
            fired = true;
            lock.unlock();
            abort_flag.store(true, std::memory_order_release);
            WinHttpTelemetryTransport::AbortCurrent();
        }
    });
    TelemetryTransportResponse response = transport.PostPing(body, &abort_flag);
    {
        std::lock_guard<std::mutex> lock(mu);
        done = true;
    }
    cv.notify_all();
    if (watchdog.joinable()) watchdog.join();
    timed_out = fired;
    if (fired) {
        response.status = 0;
        response.transport_failed = true;
    }
    return response;
}

} // namespace

// ---- consent state machine -------------------------------------------------

const char* TelemetryConsentToken(TelemetryConsent consent) {
    switch (consent) {
        case TelemetryConsent::Granted: return kTelemetryConsentGranted;
        case TelemetryConsent::Declined: return kTelemetryConsentDeclined;
        case TelemetryConsent::Unset:
        default: return kTelemetryConsentUnset;
    }
}

TelemetryConsent ParseTelemetryConsent(std::string_view token) {
    if (token == kTelemetryConsentGranted) return TelemetryConsent::Granted;
    if (token == kTelemetryConsentDeclined) return TelemetryConsent::Declined;
    return TelemetryConsent::Unset;
}

TelemetryConsent EffectiveTelemetryConsent(std::string_view stored_consent,
                                           int stored_schema_version) {
    if (stored_schema_version != kTelemetrySchemaVersion) {
        // A future/foreign schema never inherits an old consent: re-prompt.
        return TelemetryConsent::Unset;
    }
    return ParseTelemetryConsent(stored_consent);
}

TelemetryModalDecision DecideTelemetryConsentModal(
    bool privacy_notice_fired_this_run, TelemetryConsent effective,
    bool prompt_shown) {
    if (privacy_notice_fired_this_run) {
        // Fresh install: the existing privacy notice is the only modal.
        return TelemetryModalDecision::SkipFreshInstall;
    }
    if (effective != TelemetryConsent::Unset) {
        return TelemetryModalDecision::SkipDecided;
    }
    if (prompt_shown) {
        // A previous run persisted the latch before showing the modal and the
        // app was killed/interrupted before a choice: never nag again.
        return TelemetryModalDecision::SkipPrompted;
    }
    return TelemetryModalDecision::Show;
}

TelemetryConsentRecord MakeTelemetryConsentRecord(TelemetryConsent choice,
                                                  std::string_view now_iso_utc) {
    TelemetryConsentRecord record;
    record.consent = choice == TelemetryConsent::Granted
                         ? kTelemetryConsentGranted
                         : kTelemetryConsentDeclined;
    record.consent_at_utc = std::string(now_iso_utc);
    record.policy_version = kTelemetryPolicyVersion;
    record.schema_hash = kTelemetrySchemaHash;
    record.schema_version = kTelemetrySchemaVersion;
    return record;
}

// ---- shared consent-record + attempt-stamp writer --------------------------

TelemetryConsentWriteOutcome WriteTelemetryConsentToConfig(
    AppConfig& config, TelemetryConsent choice, std::string_view now_iso_utc,
    std::string_view captured_today_utc, bool write_record) {
    TelemetryConsentWriteOutcome out;
    // Runtime gate FIRST: fail-closed (a withdrawal cancels in-flight now).
    SetRuntimeTelemetryConsent(choice);
    if (write_record) {
        if (choice == TelemetryConsent::Granted ||
            choice == TelemetryConsent::Declined) {
            const TelemetryConsentRecord record =
                MakeTelemetryConsentRecord(choice, now_iso_utc);
            config.SetTelemetryConsentRecord(record.consent, record.schema_version,
                                             record.consent_at_utc,
                                             record.policy_version,
                                             record.schema_hash);
        } else {
            config.SetTelemetryConsent(kTelemetryConsentUnset);
        }
    }
    if (choice == TelemetryConsent::Granted) {
        out.granted = true;
        const AppConfig::Snapshot snap = config.GetSnapshot();
        const TelemetrySendDecision decision = DecideTelemetrySend(
            TelemetryConsent::Granted, kTelemetrySchemaVersion,
            snap.telemetry_last_attempt_utc_date, captured_today_utc, false);
        if (decision.should_send) {
            // The ATTEMPT-day cap advances here; telemetry_last_sent_utc_date is
            // untouched until a 2xx (RecordTelemetrySendSuccess).
            config.SetTelemetryLastAttemptUtcDate(std::string(captured_today_utc));
            out.send_due = true;
            out.send_utc_date = std::string(captured_today_utc);
        }
    }
    return out;
}

bool StampTelemetryAttemptForToday(AppConfig& config,
                                   std::string_view captured_today_utc) {
    const AppConfig::Snapshot snap = config.GetSnapshot();
    if (EffectiveTelemetryConsent(snap.telemetry_consent,
                                  snap.telemetry_schema_version) !=
        TelemetryConsent::Granted) {
        return false;
    }
    const TelemetrySendDecision decision = DecideTelemetrySend(
        TelemetryConsent::Granted, snap.telemetry_schema_version,
        snap.telemetry_last_attempt_utc_date, captured_today_utc, false);
    if (!decision.should_send) return false;
    config.SetTelemetryLastAttemptUtcDate(std::string(captured_today_utc));
    return true;
}

void RecordTelemetrySendSuccess(AppConfig& config,
                                std::string_view captured_utc_date) {
    config.SetTelemetryLastSentUtcDate(std::string(captured_utc_date));
}

TelemetryConsentPersistResult PersistTelemetryConsentChoice(
    AppConfig& config, TelemetryConsent choice, std::string_view now_iso_utc,
    std::string_view today_utc_date, const std::filesystem::path& path,
    const std::function<bool(AppConfig&)>& save_override) {
    TelemetryConsentPersistResult out;
    out.today_utc_date = std::string(today_utc_date);
    // Capture the pre-apply telemetry document fields so a failed save can
    // revert the config MEMORY fields (hub path's contract, remediation P1-3).
    const AppConfig::Snapshot before = config.GetSnapshot();
    const TelemetryConsentWriteOutcome written = WriteTelemetryConsentToConfig(
        config, choice, now_iso_utc, today_utc_date, /*write_record=*/true);
    const bool persisted = save_override ? save_override(config)
                                         : config.SaveToFile(path);
    if (!persisted) {
        config.SetTelemetryConsentRecord(
            before.telemetry_consent, before.telemetry_schema_version,
            before.telemetry_consent_at_utc, before.telemetry_policy_version,
            before.telemetry_schema_hash);
        config.SetTelemetryLastSentUtcDate(before.telemetry_last_sent_utc_date);
        config.SetTelemetryLastAttemptUtcDate(
            before.telemetry_last_attempt_utc_date);
    }
    out.persisted = persisted;
    out.send_due = persisted && written.send_due;
    return out;
}

TelemetrySendDecision DecideTelemetrySend(TelemetryConsent consent,
                                          int schema_version,
                                          std::string_view last_attempt_utc_date,
                                          std::string_view today_utc_date,
                                          bool attempted_this_process) {
    TelemetrySendDecision out;
    if (consent != TelemetryConsent::Granted) {
        out.reason = "not_granted";
        return out;
    }
    if (schema_version != kTelemetrySchemaVersion) {
        out.reason = "schema_mismatch";
        return out;
    }
    if (!IsValidTelemetryUtcDate(today_utc_date)) {
        out.reason = "invalid_date";
        return out;
    }
    if (last_attempt_utc_date == today_utc_date) {
        out.reason = "rate_capped";
        return out;
    }
    if (attempted_this_process) {
        out.reason = "attempted";
        return out;
    }
    out.should_send = true;
    out.reason = "allowed";
    return out;
}

// ---- runtime gate ----------------------------------------------------------

void SetRuntimeTelemetryConsent(TelemetryConsent consent) {
    g_runtime_consent.store(static_cast<int>(consent), std::memory_order_release);
    if (consent != TelemetryConsent::Granted) {
        // R2-16 parity: withdrawal cancels any in-flight request right now.
        CancelInFlightTelemetry();
    }
}

TelemetryConsent RuntimeTelemetryConsent() {
    return static_cast<TelemetryConsent>(
        g_runtime_consent.load(std::memory_order_acquire));
}

void CancelInFlightTelemetry() {
    TelemetryService::Instance().CancelInFlight();
}

// ---- production WinHTTP transport -----------------------------------------

void WinHttpTelemetryTransport::AbortCurrent() {
    std::shared_ptr<TelemetryRequestState> state;
    {
        std::lock_guard<std::mutex> lock(g_tel_slot_mu);
        state = g_tel_slot;
    }
    if (!state) return;
    std::lock_guard<std::mutex> lock(state->mu);
    if (state->handle != nullptr && !state->closed_by_abort) {
        state->closed_by_abort = true;
        ::WinHttpCloseHandle(state->handle);
        state->handle = nullptr;
    }
}

TelemetryTransportResponse WinHttpTelemetryTransport::PostPing(
    std::string_view body_in, const std::atomic<bool>* abort) {
    TelemetryTransportResponse out;
    // ONE absolute monotonic deadline for the whole request (remediation P1-4).
    const auto deadline =
        std::chrono::steady_clock::now() +
        std::chrono::milliseconds(kTelemetryWireDeadlineMs);
    const auto expired = [&deadline]() {
        return std::chrono::steady_clock::now() >= deadline;
    };
    const auto aborted = [&]() {
        return (abort != nullptr && abort->load(std::memory_order_acquire)) ||
               expired();
    };
    if (aborted()) return out;
    if (body_in.size() > kTelemetryMaxPayloadBytes) return out;

    const std::wstring user_agent = L"EmebalaChat/" + std::wstring(kAppVersionW);
    const HINTERNET session = ::WinHttpOpen(
        user_agent.c_str(), WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME,
        WINHTTP_NO_PROXY_BYPASS, 0);
    if (session == nullptr) {
        DIAG_F("TELEMETRY/Transport/000: WinHttpOpen failed (err=%lu)\n",
               ::GetLastError());
        return out;
    }
    struct SessionGuard {
        HINTERNET h;
        ~SessionGuard() {
            if (h) ::WinHttpCloseHandle(h);
        }
    } session_guard{session};

    // Phase timeouts are additionally clamped by the absolute deadline; the
    // sum (500+1500+1000+2000) equals the 5 s budget.
    ::WinHttpSetTimeouts(session, 500, 1500, 1000, 2000);

    // Redirects NEVER, fail-closed: a 30x must never re-target the ping.
    DWORD redirect_policy = WINHTTP_OPTION_REDIRECT_POLICY_NEVER;
    if (!::WinHttpSetOption(session, WINHTTP_OPTION_REDIRECT_POLICY, &redirect_policy,
                            sizeof(redirect_policy))) {
        DIAG_F("TELEMETRY/Transport/001: REDIRECT_POLICY_NEVER failed (err=%lu); "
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
    if (!::WinHttpSetOption(session, WINHTTP_OPTION_SECURE_PROTOCOLS, &protocols,
                            sizeof(protocols))) {
        const DWORD tls_err = ::GetLastError();
        if (tls_err == ERROR_INVALID_PARAMETER) {
            DWORD tls12_only = WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_2;
            if (!::WinHttpSetOption(session, WINHTTP_OPTION_SECURE_PROTOCOLS,
                                    &tls12_only, sizeof(tls12_only))) {
                DIAG_F("TELEMETRY/Transport/002: TLS 1.2 floor failed (err=%lu); "
                       "refusing to send (fail-closed)\n",
                       ::GetLastError());
                return out;
            }
        } else {
            DIAG_F("TELEMETRY/Transport/003: SECURE_PROTOCOLS failed (err=%lu); "
                   "refusing to send (fail-closed)\n",
                   tls_err);
            return out;
        }
    }

    // 16 KiB response-header cap, fail-closed.
    {
        DWORD max_header_bytes = 16u * 1024u;
        if (!::WinHttpSetOption(session, WINHTTP_OPTION_MAX_RESPONSE_HEADER_SIZE,
                                &max_header_bytes, sizeof(max_header_bytes))) {
            DIAG_F("TELEMETRY/Transport/004: MAX_RESPONSE_HEADER_SIZE failed "
                   "(err=%lu); refusing to send (fail-closed)\n",
                   ::GetLastError());
            return out;
        }
    }

    if (aborted()) return out;
    const std::wstring host = WidenAscii(kTelemetryEndpointHost);
    const std::wstring path = WidenAscii(kTelemetryEndpointPath);
    const HINTERNET connect = ::WinHttpConnect(session, host.c_str(),
                                               kTelemetryEndpointPort, 0);
    if (connect == nullptr) return out;
    struct HandleGuard {
        HINTERNET h;
        ~HandleGuard() {
            if (h) ::WinHttpCloseHandle(h);
        }
    } connect_guard{connect};

    if (aborted()) return out;
    const HINTERNET request_raw = ::WinHttpOpenRequest(
        connect, L"POST", path.c_str(), nullptr, WINHTTP_NO_REFERER,
        WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE);
    if (request_raw == nullptr) return out;
    ScopedTelemetryRequest request(request_raw);

    // 270101 W1R-F-03: WINHTTP_DISABLE_* are request options, not WinHttpOpen flags.
    DWORD disable_features = WINHTTP_DISABLE_COOKIES | WINHTTP_DISABLE_REDIRECTS |
                             WINHTTP_DISABLE_AUTHENTICATION;
    if (!::WinHttpSetOption(request.get(), WINHTTP_OPTION_DISABLE_FEATURE,
                            &disable_features, sizeof(disable_features))) {
        DIAG_F("TELEMETRY/Transport/007: DISABLE_FEATURE failed (err=%lu); "
               "refusing to send (fail-closed)\n",
               ::GetLastError());
        return out;
    }
    if (aborted()) return out;

    // Fixed headers: content type + accept, plus the compiled bot-deterrent
    // token when non-empty. No cookies, no Authorization.
    const std::wstring headers =
        BuildTelemetryRequestHeaders(EMEBALA_TELEMETRY_TOKEN);
    if (!::WinHttpAddRequestHeaders(
            request.get(), headers.c_str(), static_cast<DWORD>(headers.size()),
            WINHTTP_ADDREQ_FLAG_ADD | WINHTTP_ADDREQ_FLAG_REPLACE)) {
        return out;
    }
    if (aborted()) return out;
    if (!::WinHttpSendRequest(
            request.get(), WINHTTP_NO_ADDITIONAL_HEADERS, 0,
            const_cast<char*>(body_in.data()), static_cast<DWORD>(body_in.size()),
            static_cast<DWORD>(body_in.size()), 0)) {
        DIAG_F("TELEMETRY/Transport/005: SendRequest failed (err=%lu)\n",
               ::GetLastError());
        return out;
    }
    if (aborted()) return out;
    if (!::WinHttpReceiveResponse(request.get(), nullptr)) {
        DIAG_F("TELEMETRY/Transport/006: ReceiveResponse failed (err=%lu)\n",
               ::GetLastError());
        return out;
    }
    if (aborted()) return out;

    DWORD status = 0;
    DWORD status_size = sizeof status;
    if (!::WinHttpQueryHeaders(
            request.get(), WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
            WINHTTP_HEADER_NAME_BY_INDEX, &status, &status_size,
            WINHTTP_NO_HEADER_INDEX)) {
        return out;
    }

    // 4 KiB response cap + absolute deadline: a dripping response is cut off
    // the moment the 5 s budget expires (guards close the handle on return).
    std::size_t total = 0;
    DWORD available = 0;
    while (total < kTelemetryMaxResponseBytes &&
           ::WinHttpQueryDataAvailable(request.get(), &available) && available > 0) {
        if (aborted()) return out;
        const DWORD want = static_cast<DWORD>(
            (kTelemetryMaxResponseBytes - total) < available
                ? (kTelemetryMaxResponseBytes - total)
                : available);
        std::vector<char> buf(want);
        DWORD read = 0;
        if (!::WinHttpReadData(request.get(), buf.data(), want, &read) || read == 0) {
            break;
        }
        total += read;
        if (aborted()) return out;
    }
    out.status = static_cast<int>(status);
    out.body_bytes = total;
    out.transport_failed = false;
    return out;
}

// ---- pure attempt orchestration -------------------------------------------

TelemetryAttemptResult RunTelemetryAttempt(TelemetryTransport& transport,
                                           TelemetryConsent runtime_consent,
                                           int schema_version,
                                           std::string_view last_attempt_utc_date,
                                           std::string_view today_utc_date,
                                           bool attempted_this_process,
                                           const TelemetryPayloadInput& payload,
                                           int deadline_ms) {
    TelemetryAttemptResult out;
    const TelemetrySendDecision decision = DecideTelemetrySend(
        runtime_consent, schema_version, last_attempt_utc_date, today_utc_date,
        attempted_this_process);
    out.reason = decision.reason;
    if (!decision.should_send) return out;
    const std::string body = BuildTelemetryPayload(payload);
    if (body.empty() || body.size() > kTelemetryMaxPayloadBytes) {
        out.reason = "too_large"; // fail-closed: never send an over-cap body
        return out;
    }
    out.sent = true;
    std::atomic<bool> abort_flag{false};
    bool timed_out = false;
    const TelemetryTransportResponse response = RunTransportBounded(
        transport, body, abort_flag, deadline_ms, timed_out);
    out.http_status = response.status;
    out.ok = !timed_out && !response.transport_failed && response.status >= 200 &&
             response.status < 300;
    out.reason = timed_out ? "timeout" : (out.ok ? "ok" : "failed");
    return out;
}

// ---- background service ----------------------------------------------------

TelemetryService& TelemetryService::Instance() {
    static TelemetryService service;
    return service;
}

void TelemetryService::SetTransportForTest(TelemetryTransport* transport) {
    std::lock_guard<std::mutex> lock(mu_);
    test_transport_ = transport;
}

void TelemetryService::SetCompletionCallback(CompletionCallback callback) {
    std::lock_guard<std::mutex> lock(mu_);
    completion_cb_ = std::move(callback);
}

void TelemetryService::SetWithdrawHookForTest(std::function<void()> hook) {
    std::lock_guard<std::mutex> lock(mu_);
    withdraw_hook_for_test_ = std::move(hook);
}

bool TelemetryService::StartSendAsync(const TelemetryPayloadInput& payload,
                                      std::string_view today_utc_date) {
    if (RuntimeTelemetryConsent() != TelemetryConsent::Granted) return false;
    if (!IsValidTelemetryUtcDate(today_utc_date)) return false;
    std::thread finished;
    {
        std::lock_guard<std::mutex> lock(mu_);
        if (running_.load(std::memory_order_acquire)) return false;
        if (std::string_view(attempted_date_) == today_utc_date) return false;
        TelemetryTransport* const transport = test_transport_;
        CompletionCallback completion = completion_cb_;
        // Re-arm the abort latch, then IMMEDIATELY re-check the runtime
        // consent (remediation P2-6): a withdrawal that landed between the
        // outer check and this re-arm must win, and a withdrawal after this
        // re-check still trips abort_ before the worker posts.
        abort_.store(false, std::memory_order_release);
        if (withdraw_hook_for_test_) {
            const std::function<void()> hook = withdraw_hook_for_test_;
            hook(); // test-only window injection
        }
        if (RuntimeTelemetryConsent() != TelemetryConsent::Granted ||
            abort_.load(std::memory_order_acquire)) {
            abort_.store(true, std::memory_order_release);
            return false;
        }
        if (worker_.joinable()) finished = std::move(worker_); // finished prior run
        attempted_date_ = std::string(today_utc_date);
        running_.store(true, std::memory_order_release);
        attempt_count_.fetch_add(1, std::memory_order_relaxed);
        worker_ = std::thread([this, payload, transport, completion,
                               date = std::string(today_utc_date)]() {
            ::SetThreadPriority(::GetCurrentThread(), THREAD_PRIORITY_LOWEST);
            const std::string body = BuildTelemetryPayload(payload);
            TelemetryTransportResponse response;
            bool timed_out = false;
            if (body.empty() || body.size() > kTelemetryMaxPayloadBytes ||
                abort_.load(std::memory_order_acquire) ||
                RuntimeTelemetryConsent() != TelemetryConsent::Granted) {
                response.transport_failed = true; // zero network sends
            } else if (transport != nullptr) {
                response = RunTransportBounded(*transport, body, abort_,
                                               kTelemetryWireDeadlineMs, timed_out);
            } else {
                WinHttpTelemetryTransport production;
                response = RunTransportBounded(production, body, abort_,
                                               kTelemetryWireDeadlineMs, timed_out);
            }
            const bool ok = !timed_out && !response.transport_failed &&
                            response.status >= 200 && response.status < 300;
            last_status_.store(response.status, std::memory_order_relaxed);
            last_ok_.store(ok, std::memory_order_relaxed);
            DIAG_F("TELEMETRY/Send/001: http=%d body_bytes=%zu bytes=%zu timeout=%d\n",
                   response.status, response.body_bytes, body.size(),
                   timed_out ? 1 : 0);
            running_.store(false, std::memory_order_release);
            if (completion) completion(date, ok);
        });
    }
    if (finished.joinable()) finished.join();
    return true;
}

void TelemetryService::CancelInFlight() {
    abort_.store(true, std::memory_order_release);
    WinHttpTelemetryTransport::AbortCurrent();
}

void TelemetryService::Shutdown() {
    abort_.store(true, std::memory_order_release);
    WinHttpTelemetryTransport::AbortCurrent();
    std::thread worker;
    {
        std::lock_guard<std::mutex> lock(mu_);
        worker = std::move(worker_);
    }
    if (worker.joinable()) worker.join();
    running_.store(false, std::memory_order_release);
}

bool TelemetryService::WaitIdleForTest(unsigned timeout_ms) {
    const auto deadline = std::chrono::steady_clock::now() +
                          std::chrono::milliseconds(timeout_ms);
    while (running_.load(std::memory_order_acquire)) {
        if (std::chrono::steady_clock::now() >= deadline) return false;
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    std::thread worker;
    {
        std::lock_guard<std::mutex> lock(mu_);
        worker = std::move(worker_);
    }
    if (worker.joinable()) worker.join();
    return true;
}

void TelemetryService::ResetForTest() {
    Shutdown();
    std::lock_guard<std::mutex> lock(mu_);
    test_transport_ = nullptr;
    completion_cb_ = nullptr;
    withdraw_hook_for_test_ = nullptr;
    attempted_date_.clear();
    attempt_count_.store(0, std::memory_order_relaxed);
    last_status_.store(0, std::memory_order_relaxed);
    last_ok_.store(false, std::memory_order_relaxed);
}

} // namespace telemetry
} // namespace emebalachat
