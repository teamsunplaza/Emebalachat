#pragma once

// ---------------------------------------------------------------------------
// google_loopback_oauth (261226_0001 Wave 3 Unit F, T3-Auth, blueprint §3.4.2)
//
// Desktop Google OAuth with a loopback redirect listener. Two halves:
//
//   Section A — PURE, zero Win32/Winsock, headless-testable:
//     * PKCE generation through BCryptGenRandom (NEVER a SplitMix-style
//       userland PRNG): 64 random bytes -> 86-char b64url-no-pad verifier,
//       code_challenge = B64URL_NO_PAD(SHA256(verifier)), 32-byte state.
//       Phase 1 nonce == code_challenge, matching the live
//       api.emebala.org contract (googleNonceFromVerifier in
//       backend/src/security.ts); Phase 2 decouples them server-side.
//     * ConstantTimeEquals (XOR accumulator, no early return) checked
//       BEFORE any error-parameter inspection.
//     * Strict GET request parser: exact Host == 127.0.0.1:<port>, exact
//       redirect path match, <= 8 KiB header cap, strict %XX decode that
//       rejects NUL/CR/LF (CRLF request-smuggling / header injection).
//     * Static HTML responses (never reflect query bytes) with
//       no-store / nosniff / CSP default-src 'none'.
//     * Hard-deadline math (3 minutes) as a pure function.
//
//   Section B — Winsock2 listener:
//     * bind(INADDR_LOOPBACK, port 0) with SO_EXCLUSIVEADDRUSE = 1
//       (NEVER SO_REUSEADDR — port hijack defense).
//     * select() in 250 ms slices, polling the caller's cancel flag and the
//       3-minute hard deadline (which covers the browser launch too);
//       SO_RCVTIMEO = 5 s (slowloris).
//     * A state-mismatched callback gets a static 400 and the listener
//       KEEPS LISTENING for the legitimate callback (fixes the Reader
//       CSRF-abort DoS). /favicon.ico -> 404, keep listening. After the
//       first valid capture every later request gets 410.
//     * Single-shot completion via std::atomic<bool>::exchange; the
//       auth_url prefix is validated BEFORE ShellExecuteW; the listening
//       socket closes in an RAII guard on every path.
// ---------------------------------------------------------------------------

#include <atomic>
#include <cstdint>
#include <string>
#include <string_view>

namespace emebalachat {
namespace account {
namespace oauth {

// ---- Section A: PKCE / state ----------------------------------------------

struct PkcePair {
    std::string code_verifier;   // 86 chars, b64url no-pad
    std::string code_challenge;  // 43 chars, b64url no-pad (S256)
    std::string state;           // 43 chars, b64url no-pad
};

// CSPRNG-backed generation (BCryptGenRandom via CNG). Returns false only on
// a CNG failure; output is untouched on failure.
bool GeneratePkce(PkcePair& out);

// Pure helpers (exposed for unit tests).
std::string B64UrlNoPad(const std::uint8_t* data, std::size_t len);
// SHA-256(input) -> b64url-no-pad (BCryptHash). False on a CNG failure.
bool Sha256B64UrlNoPad(std::string_view input, std::string& out);
// XOR-accumulator constant-time compare; zero early return.
bool ConstantTimeEquals(std::string_view a, std::string_view b);

// Builds the full Google authorization URL for the given loopback port.
// Phase 1: nonce == code_challenge (live backend contract).
std::string BuildGoogleAuthUrl(unsigned short port, const PkcePair& pkce);

// Exact-prefix gate run BEFORE any ShellExecuteW.
bool ValidateAuthUrlPrefix(std::string_view url);

// ---- Section A: strict loopback request parser -----------------------------

enum class LoopbackVerdict {
    Capture,        // GET /?code=..&state=<expected>  -> answer 200, done
    StateMismatch,  // valid request, wrong state       -> 400, KEEP LISTENING
    ErrorParam,     // Google sent ?error=...           -> finish as cancelled
    Favicon,        // GET /favicon.ico                -> 404, keep listening
    OtherPath,      // any other path                  -> 404, keep listening
    Malformed,      // bad %XX, NUL/CR/LF, missing params -> 400, keep listening
    HostMismatch,   // Host != 127.0.0.1:<port>        -> 400, keep listening
    NotGet,         // non-GET request line            -> 405, keep listening
    TooLarge,       // header block > 8 KiB            -> 431, keep listening
};

struct LoopbackCapture {
    std::string code;
    std::string state;
    std::string error; // Google-side error token (never logged verbatim)
};

// Parses ONE raw header block (request line + headers through CRLFCRLF, or
// whatever arrived up to the cap). `expected_state` is the PKCE state this
// listener issued. Pure: no sockets, no clocks.
LoopbackVerdict ParseLoopbackRequest(std::string_view raw,
                                     unsigned short port,
                                     std::string_view expected_state,
                                     LoopbackCapture& out);

// Static response builder: status line + fixed headers + fixed body.
// `status` in {200, 400, 404, 405, 410, 431}. Never interpolates input.
std::string BuildStaticResponse(int status);

// Pure 3-minute deadline check (milliseconds since a start stamp).
bool LoopbackDeadlineExpired(std::uint64_t start_ms, std::uint64_t now_ms);

// ---- Section B: the listener ----------------------------------------------

struct LoopbackResult {
    bool ok = false;        // a valid authorization code was captured
    bool cancelled = false; // cancel flag, Google ?error=, or deadline
    bool timed_out = false;
    unsigned short port = 0; // bound loopback port (= redirect_uri port)
    LoopbackCapture capture;
};

// Runs the whole browser authorization: bind loopback, build + prefix-check
// the URL, ShellExecuteW, then serve callbacks until capture / cancel /
// 3-minute deadline. `cancel` is polled every 250 ms slice.
LoopbackResult RunLoopbackAuthorization(const PkcePair& pkce,
                                        const std::atomic<bool>& cancel);

// ---- Round-2 remediation #2: Section B behavioural probe (test seam) -------
// The SAME listener core, but with the browser launch skipped and the bound
// port reported out, so a headless test can drive real sockets against it:
//   * bound - the listener came up and reported its port;
//   * trickle_dropped_at_deadline - a client sending 1 byte / 4 s is closed
//     at the ~10 s per-connection deadline (not held open indefinitely);
//   * accept_loop_alive_after_drop - a second, complete request is answered
//     afterwards (the listener returned to the accept loop);
//   * cancel_returns_within_7s - setting the cancel flag tears the server
//     thread down promptly (bounded by the 1 s receive-poll slice).
// Runs for ~12 s; never launches a browser; zero screen intrusion.
struct LoopbackSectionBProbe {
    bool bound = false;
    bool trickle_dropped_at_deadline = false;
    bool accept_loop_alive_after_drop = false;
    bool cancel_returns_within_7s = false;
};
LoopbackSectionBProbe RunLoopbackSectionBProbeForTest();

} // namespace oauth
} // namespace account
} // namespace emebalachat
