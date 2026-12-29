#pragma once

// ---------------------------------------------------------------------------
// telemetry_client (261226_0001 Wave 4a Unit G, T4a telemetry, blueprint §4.2
// + §4.4, decisions.md 2026-12-26 D1/D2)
//
// Consent state machine + the ONE isolated HTTPS client for the anonymous
// daily ping.
//
//   * consent tokens: "unset" | "granted" | "declined" (default "unset").
//     A schema-version mismatch resets the effective state to "unset" so a
//     widened schema can never inherit an old consent.
//   * prompt latch (remediation P1-1): telemetry_prompt_shown is persisted
//     BEFORE the modal is displayed, so a restart mid-modal never nags again;
//     consent stays "unset" until an explicit click. A schema reset clears the
//     latch so the re-prompt actually appears.
//   * rate cap (remediation P1-3): the ATTEMPT-day cap
//     (telemetry_last_attempt_utc_date) is separate from the confirmed
//     2xx send date (telemetry_last_sent_utc_date, updated ONLY on success).
//     At most ONE attempt per UTC day, client-side, process-local AND persisted.
//   * ONE captured UTC date (remediation P1-2) is threaded through the
//     decision, the persistence, the payload build and the sender; this module
//     never reads the system clock for a send.
//   * fail-closed consistency (R2-16 / R5-03 parity): withdrawal cancels any
//     in-flight WinHTTP request immediately; the runtime gate is what the Hub
//     re-seeds from after a failed SaveToFile; a failed save reverts the config
//     fields (consent record, last-sent, last-attempt) on both the Hub and the
//     modal paths.
//   * transport hardening: compile-time fixed host telemetry.emebala.org,
//     TLS 1.2 | 1.3 with ERROR_INVALID_PARAMETER -> TLS 1.2 fallback (then
//     fail-closed), WINHTTP_OPTION_REDIRECT_POLICY_NEVER fail-closed, cookies
//     and authentication disabled, no Authorization header, neutral
//     User-Agent "EmebalaChat/<ver>", ONE absolute 5 s monotonic wire deadline
//     (abort/close at expiry, covers the drip loop), 4 KiB response cap, zero
//     retries, zero disk backlog.
//   * a low-priority background thread owns the send; never the GUI or hook
//     thread. Fail-silent on offline / 429 / 5xx.
//
// Compile-time kill switch: -DEMEBALA_TELEMETRY=OFF defines
// EMEBALA_DISABLE_TELEMETRY and excludes this TU + telemetry_payload.cpp.
// ---------------------------------------------------------------------------

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>

#include "telemetry_payload.hpp"

namespace emebalachat {

struct AppConfig;

namespace telemetry {

// ---- consent state machine ------------------------------------------------

inline constexpr const char* kTelemetryConsentUnset = "unset";
inline constexpr const char* kTelemetryConsentGranted = "granted";
inline constexpr const char* kTelemetryConsentDeclined = "declined";

enum class TelemetryConsent : unsigned char { Unset, Granted, Declined };

const char* TelemetryConsentToken(TelemetryConsent consent);
TelemetryConsent ParseTelemetryConsent(std::string_view token);

// The EFFECTIVE consent given the stored token + stored schema version. Any
// schema mismatch answers Unset (never silently widen scope: re-prompt).
TelemetryConsent EffectiveTelemetryConsent(std::string_view stored_consent,
                                           int stored_schema_version);

// The one-time modal trigger decision (remediation P1-1). Pure:
//   * fresh install (privacy notice fired THIS run)      -> SkipFreshInstall
//   * already granted or declined (and schema-sound)     -> SkipDecided
//   * prompt latch already persisted (restart mid-modal) -> SkipPrompted
//   * otherwise (post-upgrade, consent unset)            -> Show
enum class TelemetryModalDecision : unsigned char {
    Show,
    SkipFreshInstall,
    SkipDecided,
    SkipPrompted
};
TelemetryModalDecision DecideTelemetryConsentModal(
    bool privacy_notice_fired_this_run, TelemetryConsent effective,
    bool prompt_shown);

// The exact local consent record persisted on a click (D1 amendment,
// GDPR Art. 7(1) demonstration): consent, decision timestamp, policy version,
// schema hash, current schema version. Pure.
struct TelemetryConsentRecord {
    std::string consent;          // "granted" | "declined"
    std::string consent_at_utc;   // "YYYY-MM-DDTHH:MM:SSZ"
    std::string policy_version;   // kTelemetryPolicyVersion
    std::string schema_hash;      // 64 hex (TelemetrySchemaHashHex)
    int schema_version = kTelemetrySchemaVersion;
};
TelemetryConsentRecord MakeTelemetryConsentRecord(TelemetryConsent choice,
                                                  std::string_view now_iso_utc);

// The shared consent-record + attempt-stamp writer used by BOTH the modal path
// and the Hub Tab 4 apply (remediation P1-2/P1-3). Caller supplies the ONE
// captured UTC date; nothing here reads the clock for the cap.
//   * pushes the runtime gate FIRST (a withdrawal cancels in-flight at once);
//   * when `write_record`, writes the D1 consent record + schema version via
//     the locked SetTelemetryConsentRecord verb;
//   * when the resulting consent is Granted and a ping is due on
//     `captured_today_utc` (DecideTelemetrySend over the persisted attempt
//     date), stamps telemetry_last_attempt_utc_date = captured_today_utc and
//     reports send_due + send_utc_date. telemetry_last_sent_utc_date is NEVER
//     touched here — only RecordTelemetrySendSuccess (2xx) updates it.
// Does NOT save; the caller owns the single persist (hub save seam or
// PersistTelemetryConsentChoice).
struct TelemetryConsentWriteOutcome {
    bool granted = false;
    bool send_due = false;
    std::string send_utc_date;
};
TelemetryConsentWriteOutcome WriteTelemetryConsentToConfig(
    AppConfig& config, TelemetryConsent choice, std::string_view now_iso_utc,
    std::string_view captured_today_utc, bool write_record);

// Already-granted daily ping (startup path): when DecideTelemetrySend allows a
// ping on `captured_today_utc`, stamps telemetry_last_attempt_utc_date =
// captured_today_utc and returns true. Does NOT save and never touches
// telemetry_last_sent_utc_date.
bool StampTelemetryAttemptForToday(AppConfig& config,
                                   std::string_view captured_today_utc);

// Confirmed 2xx send: telemetry_last_sent_utc_date = captured_utc_date (the
// ONE captured date of that attempt). Does NOT save.
void RecordTelemetrySendSuccess(AppConfig& config,
                                std::string_view captured_utc_date);

// Modal-path persistence helper (the startup one-time consent dialog):
// captures the pre-apply telemetry document fields, runs
// WriteTelemetryConsentToConfig (record + attempt stamp), persists with
// SaveToFile(path) (or `save_override` for the failure-path test seam), and on
// a FAILED save reverts the config MEMORY fields (consent record, last-sent,
// last-attempt) through the locked verbs while the runtime gate keeps the
// pushed state (consent fails closed — the hub path's contract). send_due is
// true ONLY when the save landed (send-after-persist ordering).
struct TelemetryConsentPersistResult {
    bool persisted = false;
    bool send_due = false;
    std::string today_utc_date;
};
TelemetryConsentPersistResult PersistTelemetryConsentChoice(
    AppConfig& config, TelemetryConsent choice, std::string_view now_iso_utc,
    std::string_view today_utc_date,
    const std::filesystem::path& path = std::filesystem::path(),
    const std::function<bool(AppConfig&)>& save_override = {});

// ---- rate-cap / send decision ---------------------------------------------

struct TelemetrySendDecision {
    bool should_send = false;
    const char* reason = "";
};

// Pure: should this process send a ping now?
//   not_granted         runtime consent != Granted (unset/declined -> 0 sends)
//   schema_mismatch     stored schema version != kTelemetrySchemaVersion
//   invalid_date        today is not a valid YYYY-MM-DD
//   rate_capped         telemetry_last_attempt_utc_date == today (max 1/UTC day)
//   attempted           this process already attempted today
//   allowed             exactly one attempt is due
// `last_attempt_utc_date` is the ATTEMPT-day cap (NOT the confirmed send date).
TelemetrySendDecision DecideTelemetrySend(TelemetryConsent consent,
                                          int schema_version,
                                          std::string_view last_attempt_utc_date,
                                          std::string_view today_utc_date,
                                          bool attempted_this_process);

// ---- runtime consent gate (R2-16 fail-closed parity with diag toggles) ----

// Atomic runtime state the Hub re-seeds from and the sender reads. Setting a
// non-Granted state IMMEDIATELY cancels any in-flight telemetry request.
void SetRuntimeTelemetryConsent(TelemetryConsent consent);
TelemetryConsent RuntimeTelemetryConsent();
void CancelInFlightTelemetry();

// ---- transport seam -------------------------------------------------------

struct TelemetryTransportResponse {
    int status = 0;            // HTTP status; 0 = transport failure
    std::size_t body_bytes = 0; // bounded body bytes received (<= 4 KiB)
    bool transport_failed = true;
};

class TelemetryTransport {
public:
    TelemetryTransport() = default;
    virtual ~TelemetryTransport() = default;
    TelemetryTransport(const TelemetryTransport&) = delete;
    TelemetryTransport& operator=(const TelemetryTransport&) = delete;
    // Sends the exact JSON body once. Never throws. `abort` (non-null) is
    // polled between steps; a tripped abort fails the call.
    virtual TelemetryTransportResponse PostPing(std::string_view body,
                                                const std::atomic<bool>* abort) = 0;
};

class WinHttpTelemetryTransport final : public TelemetryTransport {
public:
    TelemetryTransportResponse PostPing(std::string_view body,
                                        const std::atomic<bool>* abort) override;
    // Closes the in-flight request handle (if any) from another thread. Safe
    // with nothing in flight (no-op) and never double-closes; all handle
    // access is guarded by the request state's own mutex.
    static void AbortCurrent();
};

// ---- pure attempt orchestration + background service ----------------------

struct TelemetryAttemptResult {
    bool sent = false;       // the transport was called
    bool ok = false;         // 2xx response
    int http_status = 0;
    std::string reason;      // decision reason, or "ok" / "failed" / "timeout" / "too_large"
};

// Pure synchronous attempt: applies DecideTelemetrySend, builds the body with
// the SAME BuildTelemetryPayload() the preview uses, enforces the 1024 B cap,
// and calls the transport at most once under ONE absolute monotonic deadline
// (default kTelemetryWireDeadlineMs): a watchdog trips the abort latch and
// closes any in-flight WinHTTP handle at expiry (covers a drip response).
// Zero sends unless every gate passes.
TelemetryAttemptResult RunTelemetryAttempt(TelemetryTransport& transport,
                                           TelemetryConsent runtime_consent,
                                           int schema_version,
                                           std::string_view last_attempt_utc_date,
                                           std::string_view today_utc_date,
                                           bool attempted_this_process,
                                           const TelemetryPayloadInput& payload,
                                           int deadline_ms = kTelemetryWireDeadlineMs);

class TelemetryService {
public:
    using CompletionCallback = std::function<void(const std::string& utc_date, bool ok)>;

    static TelemetryService& Instance();

    // Test seam: use `transport` instead of the production WinHTTP transport.
    // nullptr restores production. The pointee must outlive any in-flight send.
    void SetTransportForTest(TelemetryTransport* transport);

    // Invoked on the background thread after an attempt completes with the
    // CAPTURED UTC date of that attempt and the 2xx verdict. main.cpp wires it
    // to RecordTelemetrySendSuccess + SaveToFile + a posted GUI refresh.
    void SetCompletionCallback(CompletionCallback callback);

    // Test seam (remediation P2-6): runs immediately after the abort latch is
    // re-armed inside StartSendAsync and BEFORE the runtime-consent re-check,
    // so the suite can withdraw consent in that exact window.
    void SetWithdrawHookForTest(std::function<void()> hook);

    // Starts ONE low-priority background send when the runtime gate is
    // Granted and this process has not attempted on `today_utc_date`. The
    // caller has ALREADY persisted the consent + attempt date — order is
    // pinned by the source tests. Returns true when a thread was launched.
    bool StartSendAsync(const TelemetryPayloadInput& payload,
                        std::string_view today_utc_date);

    // Trips the abort latch + closes any in-flight handle (off-thread safe).
    void CancelInFlight();

    // Shutdown sweep: cancel, then join the worker (bounded by the 5 s
    // transport budget — the abort usually ends it immediately).
    void Shutdown();

    bool WaitIdleForTest(unsigned timeout_ms);
    bool RunningForTest() const { return running_.load(std::memory_order_acquire); }
    int LastHttpStatus() const { return last_status_.load(std::memory_order_relaxed); }
    unsigned AttemptCountForTest() const {
        return attempt_count_.load(std::memory_order_relaxed);
    }
    bool LastAttemptOk() const { return last_ok_.load(std::memory_order_relaxed); }
    void ResetForTest();

private:
    TelemetryService() = default;
    ~TelemetryService() = default;
    TelemetryService(const TelemetryService&) = delete;
    TelemetryService& operator=(const TelemetryService&) = delete;

    std::mutex mu_;
    std::thread worker_;
    TelemetryTransport* test_transport_ = nullptr; // guarded by mu_
    CompletionCallback completion_cb_;             // guarded by mu_
    std::function<void()> withdraw_hook_for_test_; // guarded by mu_
    std::string attempted_date_;                   // process-local, guarded by mu_
    std::atomic<bool> abort_{false};
    std::atomic<bool> running_{false};
    std::atomic<unsigned> attempt_count_{0};
    std::atomic<int> last_status_{0};
    std::atomic<bool> last_ok_{false};
};

} // namespace telemetry
} // namespace emebalachat
