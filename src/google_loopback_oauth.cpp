// ---------------------------------------------------------------------------
// google_loopback_oauth.cpp (261226_0001 Wave 3 Unit F, T3-Auth)
// See the header contract. Section A is pure; Section B owns the Winsock
// listener. DIAG lines are shape-only: no code, no state, no query bytes.
// ---------------------------------------------------------------------------

#include "google_loopback_oauth.hpp"

#include <winsock2.h>
#include <ws2tcpip.h>
#include <bcrypt.h>
#include <shellapi.h>

#include <array>
#include <cstdio>
#include <cstring>
#include <functional>
#include <mutex>
#include <thread>
#include <vector>

#include "account_constants.hpp"
#include "diag_logger.hpp"

namespace emebalachat {
namespace account {
namespace oauth {

namespace {

// ---- CNG plumbing (RAII) --------------------------------------------------

class BcryptAlg {
public:
    BcryptAlg() {
        ::BCryptOpenAlgorithmProvider(&handle_, BCRYPT_SHA256_ALGORITHM,
                                      nullptr, 0);
    }
    ~BcryptAlg() {
        if (handle_) ::BCryptCloseAlgorithmProvider(handle_, 0);
    }
    BcryptAlg(const BcryptAlg&) = delete;
    BcryptAlg& operator=(const BcryptAlg&) = delete;
    BCRYPT_ALG_HANDLE get() const { return handle_; }

private:
    BCRYPT_ALG_HANDLE handle_ = nullptr;
};

bool CngRandom(std::uint8_t* out, std::size_t len) {
    if (out == nullptr || len == 0) return false;
    const NTSTATUS st = ::BCryptGenRandom(nullptr, out, static_cast<ULONG>(len),
                                          BCRYPT_USE_SYSTEM_PREFERRED_RNG);
    return st >= 0;
}

// Winsock one-time init. WSACleanup is deliberately never called: other
// translation-lifetime users (none today, but the engine host may add one)
// must not have the process socket layer yanked out from under them.
void EnsureWinsock() {
    static std::once_flag once;
    std::call_once(once, [] {
        WSADATA wsa{};
        ::WSAStartup(MAKEWORD(2, 2), &wsa);
    });
}

// ---- Strict percent-decode -----------------------------------------------
// Rejects malformed %XX AND any decoded NUL / CR / LF (CRLF injection into
// anything that later echoes the value; also kills header-splitting shapes).
bool StrictPercentDecode(std::string_view in, std::string& out) {
    out.clear();
    out.reserve(in.size());
    for (std::size_t i = 0; i < in.size(); ++i) {
        const char c = in[i];
        if (c == '%') {
            if (i + 2 >= in.size()) return false;
            const auto hex = [](char h) -> int {
                if (h >= '0' && h <= '9') return h - '0';
                if (h >= 'a' && h <= 'f') return h - 'a' + 10;
                if (h >= 'A' && h <= 'F') return h - 'A' + 10;
                return -1;
            };
            const int hi = hex(in[i + 1]);
            const int lo = hex(in[i + 2]);
            if (hi < 0 || lo < 0) return false;
            const char decoded = static_cast<char>((hi << 4) | lo);
            if (decoded == '\0' || decoded == '\r' || decoded == '\n') return false;
            out += decoded;
            i += 2;
        } else {
            if (c == '\0' || c == '\r' || c == '\n') return false;
            out += c;
        }
    }
    return true;
}

std::string_view TrimLwsp(std::string_view s) {
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t')) s.remove_prefix(1);
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r')) {
        s.remove_suffix(1);
    }
    return s;
}

bool HeaderNameEquals(std::string_view name, std::string_view want) {
    if (name.size() != want.size()) return false;
    for (std::size_t i = 0; i < name.size(); ++i) {
        char a = name[i];
        char b = want[i];
        if (a >= 'A' && a <= 'Z') a = static_cast<char>(a - 'A' + 'a');
        if (b >= 'A' && b <= 'Z') b = static_cast<char>(b - 'A' + 'a');
        if (a != b) return false;
    }
    return true;
}

// ---- Fixed static pages (never reflect request bytes) ---------------------

constexpr const char kHtmlOk[] =
    "<!doctype html><html><head><meta charset=\"utf-8\"><title>Emebala</title>"
    "</head><body>You can close this window and return to Emebala Chat.</body></html>";
constexpr const char kHtmlError[] =
    "<!doctype html><html><head><meta charset=\"utf-8\"><title>Emebala</title>"
    "</head><body>Sign-in did not complete. You can close this window.</body></html>";
constexpr const char kHtmlGone[] =
    "<!doctype html><html><head><meta charset=\"utf-8\"><title>Emebala</title>"
    "</head><body>This sign-in link was already used. Return to Emebala Chat.</body></html>";

const char* ReasonPhrase(int status) {
    switch (status) {
        case 200: return "OK";
        case 400: return "Bad Request";
        case 404: return "Not Found";
        case 405: return "Method Not Allowed";
        case 410: return "Gone";
        case 431: return "Request Header Fields Too Large";
        default: return "Bad Request";
    }
}

// RAII socket.
class ScopedSocket {
public:
    explicit ScopedSocket(SOCKET s = INVALID_SOCKET) : s_(s) {}
    ~ScopedSocket() {
        if (s_ != INVALID_SOCKET) ::closesocket(s_);
    }
    ScopedSocket(const ScopedSocket&) = delete;
    ScopedSocket& operator=(const ScopedSocket&) = delete;
    SOCKET get() const { return s_; }
    SOCKET release() {
        const SOCKET s = s_;
        s_ = INVALID_SOCKET;
        return s;
    }

private:
    SOCKET s_;
};

} // namespace

// ---- Section A ------------------------------------------------------------

std::string B64UrlNoPad(const std::uint8_t* data, std::size_t len) {
    static constexpr char kAlphabet[] =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";
    std::string out;
    out.reserve((len * 4 + 2) / 3);
    std::size_t i = 0;
    for (; i + 2 < len; i += 3) {
        const std::uint32_t n = (static_cast<std::uint32_t>(data[i]) << 16) |
                                (static_cast<std::uint32_t>(data[i + 1]) << 8) |
                                static_cast<std::uint32_t>(data[i + 2]);
        out += kAlphabet[(n >> 18) & 63];
        out += kAlphabet[(n >> 12) & 63];
        out += kAlphabet[(n >> 6) & 63];
        out += kAlphabet[n & 63];
    }
    if (i < len) {
        std::uint32_t n = static_cast<std::uint32_t>(data[i]) << 16;
        if (i + 1 < len) n |= static_cast<std::uint32_t>(data[i + 1]) << 8;
        out += kAlphabet[(n >> 18) & 63];
        out += kAlphabet[(n >> 12) & 63];
        if (i + 1 < len) {
            out += kAlphabet[(n >> 6) & 63];
        }
    }
    return out;
}

bool Sha256B64UrlNoPad(std::string_view input, std::string& out) {
    out.clear();
    BcryptAlg alg;
    if (!alg.get()) return false;
    BCRYPT_HASH_HANDLE hash = nullptr;
    if (::BCryptCreateHash(alg.get(), &hash, nullptr, 0, nullptr, 0, 0) < 0) {
        return false;
    }
    bool ok = ::BCryptHashData(
                  hash, reinterpret_cast<PUCHAR>(const_cast<char*>(input.data())),
                  static_cast<ULONG>(input.size()), 0) >= 0 &&
             [&] {
                 std::array<std::uint8_t, 32> digest{};
                 const NTSTATUS st =
                     ::BCryptFinishHash(hash, digest.data(),
                                        static_cast<ULONG>(digest.size()), 0);
                 if (st < 0) return false;
                 out = B64UrlNoPad(digest.data(), digest.size());
                 return true;
             }();
    ::BCryptDestroyHash(hash);
    return ok;
}

bool ConstantTimeEquals(std::string_view a, std::string_view b) {
    // XOR accumulator over the FULL length of both strings (no early return;
    // the length difference contributes to the mask instead of short-circuit).
    std::size_t diff = a.size() ^ b.size();
    const std::size_t n = a.size() < b.size() ? a.size() : b.size();
    for (std::size_t i = 0; i < n; ++i) {
        diff |= static_cast<std::size_t>(
            static_cast<unsigned char>(a[i]) ^ static_cast<unsigned char>(b[i]));
    }
    // Fold any tail bytes of the longer string into the mask as well.
    for (std::size_t i = n; i < a.size(); ++i) {
        diff |= static_cast<std::size_t>(static_cast<unsigned char>(a[i]));
    }
    for (std::size_t i = n; i < b.size(); ++i) {
        diff |= static_cast<std::size_t>(static_cast<unsigned char>(b[i]));
    }
    return diff == 0;
}

bool GeneratePkce(PkcePair& out) {
    std::uint8_t verifier_raw[64];
    std::uint8_t state_raw[32];
    if (!CngRandom(verifier_raw, sizeof verifier_raw) ||
        !CngRandom(state_raw, sizeof state_raw)) {
        DIAG_F("AUTH/OAuth/001: BCryptGenRandom failed (CSPRNG source down)\n");
        return false;
    }
    out.code_verifier = B64UrlNoPad(verifier_raw, sizeof verifier_raw);
    ::SecureZeroMemory(verifier_raw, sizeof verifier_raw);
    if (!Sha256B64UrlNoPad(out.code_verifier, out.code_challenge)) {
        DIAG_F("AUTH/OAuth/002: SHA-256 code_challenge failed\n");
        out.code_verifier.clear();
        out.code_challenge.clear();
        return false;
    }
    out.state = B64UrlNoPad(state_raw, sizeof state_raw);
    ::SecureZeroMemory(state_raw, sizeof state_raw);
    // Phase 1 contract: nonce == code_challenge (live api.emebala.org asserts
    // nonce === BASE64URL_NO_PAD(SHA256(code_verifier)); googleNonceFromVerifier
    // in backend/src/security.ts). No separate nonce value is carried.
    return out.code_verifier.size() == 86 && out.code_challenge.size() == 43 &&
           out.state.size() == 43;
}

std::string BuildGoogleAuthUrl(unsigned short port, const PkcePair& pkce) {
    // scope spaces as '+' (Google accepts both; '+' keeps the URL free of
    // raw spaces). Every value here is either our own CSPRNG output
    // (b64url alphabet) or a compile-time literal — nothing is interpolated
    // from user input.
    std::string url;
    url.reserve(512);
    url += account::kGoogleAuthUrlPrefix;
    url += "client_id=";
    url += account::kGoogleClientId;
    url += "&redirect_uri=http://127.0.0.1:";
    url += std::to_string(port);
    url += "&response_type=code&scope=openid+email+profile&access_type=offline";
    url += "&state=";
    url += pkce.state;
    // Phase 1: nonce == code_challenge (see GeneratePkce).
    url += "&nonce=";
    url += pkce.code_challenge;
    url += "&code_challenge=";
    url += pkce.code_challenge;
    url += "&code_challenge_method=S256&prompt=consent";
    return url;
}

bool ValidateAuthUrlPrefix(std::string_view url) {
    const std::string_view prefix = account::kGoogleAuthUrlPrefix;
    return url.size() > prefix.size() && url.compare(0, prefix.size(), prefix) == 0;
}

LoopbackVerdict ParseLoopbackRequest(std::string_view raw, unsigned short port,
                                     std::string_view expected_state,
                                     LoopbackCapture& out) {
    out = LoopbackCapture{};
    if (raw.size() > account::kMaxRequestHeaderBytes) {
        return LoopbackVerdict::TooLarge;
    }
    // Request line: GET <target> HTTP/1.x
    if (raw.size() < 5 || raw.compare(0, 4, "GET ") != 0) {
        return LoopbackVerdict::NotGet;
    }
    const std::size_t line_end = raw.find("\r\n");
    if (line_end == std::string_view::npos) return LoopbackVerdict::Malformed;
    std::string_view target = raw.substr(4, line_end - 4);
    const std::size_t sp = target.rfind(' ');
    if (sp == std::string_view::npos) return LoopbackVerdict::Malformed;
    target = target.substr(0, sp);
    if (target.empty() || target.front() != '/') return LoopbackVerdict::Malformed;

    // Headers through CRLFCRLF.
    const std::size_t headers_end = raw.find("\r\n\r\n", line_end);
    if (headers_end == std::string_view::npos) return LoopbackVerdict::Malformed;

    // Host must be exactly 127.0.0.1:<port> (DNS-rebinding defense).
    bool host_ok = false;
    {
        std::size_t pos = line_end + 2;
        while (pos < headers_end) {
            const std::size_t eol = raw.find("\r\n", pos);
            const std::size_t stop = (eol == std::string_view::npos ||
                                      eol > headers_end)
                                         ? headers_end
                                         : eol;
            const std::string_view line = raw.substr(pos, stop - pos);
            const std::size_t colon = line.find(':');
            if (colon != std::string_view::npos &&
                HeaderNameEquals(TrimLwsp(line.substr(0, colon)), "host")) {
                const std::string want =
                    std::string(account::kLoopbackHostPrefix) +
                    std::to_string(port);
                host_ok = TrimLwsp(line.substr(colon + 1)) == want;
                break;
            }
            pos = stop + 2;
        }
    }
    if (!host_ok) return LoopbackVerdict::HostMismatch;

    // Exact redirect path (redirect_uri carries no query/hash, so the path
    // is exactly "/").
    std::string_view path = target;
    std::string_view query;
    const std::size_t q = target.find('?');
    if (q != std::string_view::npos) {
        path = target.substr(0, q);
        query = target.substr(q + 1);
    }
    if (path == "/favicon.ico") return LoopbackVerdict::Favicon;
    if (path != account::kLoopbackRedirectPath) return LoopbackVerdict::OtherPath;

    // Strict query decode.
    std::string code;
    std::string state;
    std::string error;
    bool have_code = false;
    bool have_state = false;
    bool have_error = false;
    std::size_t pos = 0;
    while (pos <= query.size()) {
        const std::size_t amp = query.find('&', pos);
        const std::size_t stop =
            amp == std::string_view::npos ? query.size() : amp;
        const std::string_view pair = query.substr(pos, stop - pos);
        const std::size_t eq = pair.find('=');
        const std::string_view raw_key =
            eq == std::string_view::npos ? pair : pair.substr(0, eq);
        const std::string_view raw_val =
            eq == std::string_view::npos ? std::string_view{} : pair.substr(eq + 1);
        std::string key;
        std::string val;
        if (!StrictPercentDecode(raw_key, key) ||
            !StrictPercentDecode(raw_val, val)) {
            return LoopbackVerdict::Malformed;
        }
        if (key == "code") {
            code = std::move(val);
            have_code = true;
        } else if (key == "state") {
            state = std::move(val);
            have_state = true;
        } else if (key == "error") {
            error = std::move(val);
            have_error = true;
        }
        if (amp == std::string_view::npos) break;
        pos = amp + 1;
    }

    // State FIRST, constant-time, before any error inspection (SEC-03).
    if (!have_state || !ConstantTimeEquals(state, expected_state)) {
        return LoopbackVerdict::StateMismatch;
    }
    if (have_error && !error.empty()) {
        out.error = error;
        return LoopbackVerdict::ErrorParam;
    }
    if (!have_code || code.empty()) return LoopbackVerdict::Malformed;
    out.code = std::move(code);
    out.state = std::move(state);
    return LoopbackVerdict::Capture;
}

std::string BuildStaticResponse(int status) {
    const char* body = kHtmlError;
    if (status == 200) body = kHtmlOk;
    if (status == 410) body = kHtmlGone;
    if (status == 404 || status == 405) body = kHtmlError;
    std::string resp;
    resp.reserve(std::strlen(body) + 320);
    resp += "HTTP/1.1 ";
    resp += std::to_string(status);
    resp += ' ';
    resp += ReasonPhrase(status);
    resp += "\r\nContent-Type: text/html; charset=utf-8\r\nContent-Length: ";
    resp += std::to_string(std::strlen(body));
    resp += "\r\nCache-Control: no-store\r\nPragma: no-cache";
    resp += "\r\nReferrer-Policy: no-referrer";
    resp += "\r\nX-Content-Type-Options: nosniff";
    resp += "\r\nContent-Security-Policy: default-src 'none'";
    resp += "\r\nConnection: close\r\n\r\n";
    resp += body;
    return resp;
}

bool LoopbackDeadlineExpired(std::uint64_t start_ms, std::uint64_t now_ms) {
    if (now_ms < start_ms) return true; // clock went backwards -> fail closed
    return (now_ms - start_ms) >= static_cast<std::uint64_t>(
                                     account::kLoopbackHardDeadlineMs);
}

// ---- Section B ------------------------------------------------------------

namespace {

std::uint64_t NowMonotonicMs() {
    LARGE_INTEGER freq{};
    LARGE_INTEGER now{};
    ::QueryPerformanceFrequency(&freq);
    ::QueryPerformanceCounter(&now);
    if (freq.QuadPart <= 0) return 0;
    return static_cast<std::uint64_t>(now.QuadPart * 1000 / freq.QuadPart);
}

bool SendAll(SOCKET s, std::string_view data) {
    // Round-2 remediation #2: bounded total send budget (the accepted socket
    // also carries SO_SNDTIMEO, so each send() itself cannot hang forever).
    const std::uint64_t deadline =
        NowMonotonicMs() + static_cast<std::uint64_t>(kLoopbackSendTimeoutMs);
    std::size_t sent = 0;
    while (sent < data.size()) {
        if (NowMonotonicMs() >= deadline) return false;
        const int n = ::send(s, data.data() + sent,
                             static_cast<int>(data.size() - sent), 0);
        if (n <= 0) return false;
        sent += static_cast<std::size_t>(n);
    }
    return true;
}

void Respond(SOCKET s, int status) {
    const std::string resp = BuildStaticResponse(status);
    SendAll(s, resp);
}

// Reads one header block (through CRLFCRLF) with the 8 KiB cap, a
// PER-CONNECTION total deadline (accept -> last byte) and the cancel flag
// checked INSIDE the loop. Round-2 remediation #2: a trickle client that
// dribbles bytes forever is dropped at the connection deadline, and cancel
// is honored within one 1 s select slice even while a header is pending.
// Each wait is select-bounded (slice capped by the remaining deadline), and
// the accepted socket's SO_RCVTIMEO bounds the recv() itself.
bool RecvHeaderBlock(SOCKET s, std::string& out,
                     std::uint64_t deadline_ms,
                     const std::atomic<bool>* cancel) {
    out.clear();
    char buf[2048];
    for (;;) {
        if (cancel != nullptr && cancel->load(std::memory_order_acquire)) {
            return false;
        }
        const std::uint64_t now = NowMonotonicMs();
        if (now >= deadline_ms) return false; // per-connection total deadline
        const std::size_t found = out.find("\r\n\r\n");
        if (found != std::string::npos) return true;
        if (out.size() > account::kMaxRequestHeaderBytes) return false;
        // Wait for data in <=1 s slices so cancel/deadline stay responsive;
        // never wait past the connection deadline.
        fd_set read_set;
        FD_ZERO(&read_set);
        FD_SET(s, &read_set);
        std::uint64_t remain = deadline_ms - now;
        std::uint64_t slice = remain < static_cast<std::uint64_t>(
                                           account::kLoopbackRecvPollSliceMs)
                                  ? remain
                                  : static_cast<std::uint64_t>(
                                        account::kLoopbackRecvPollSliceMs);
        timeval tv;
        tv.tv_sec = static_cast<long>(slice / 1000);
        tv.tv_usec = static_cast<long>((slice % 1000) * 1000);
        const int sel = ::select(0, &read_set, nullptr, nullptr, &tv);
        if (sel < 0) return false;
        if (sel == 0) continue; // slice elapsed: re-check cancel + deadline
        const int n = ::recv(s, buf, static_cast<int>(sizeof buf), 0);
        if (n <= 0) return false;
        out.append(buf, static_cast<std::size_t>(n));
        if (out.size() > account::kMaxRequestHeaderBytes) return false;
    }
}

} // namespace

// The shared listener core. `launch_browser == false` skips the (screen
// intruding) ShellExecuteW so tests can drive real sockets against the very
// same loop; `on_bound` reports the listening port right after listen().
LoopbackResult RunLoopbackCore(const PkcePair& pkce,
                               const std::atomic<bool>& cancel,
                               bool launch_browser,
                               const std::function<void(unsigned short)>& on_bound) {
    LoopbackResult result;
    EnsureWinsock();

    ScopedSocket listener(::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP));
    if (listener.get() == INVALID_SOCKET) {
        DIAG_F("AUTH/OAuth/010: loopback socket() failed (winerr=%d)\n",
               ::WSAGetLastError());
        return result;
    }

    // Exclusive bind: SO_EXCLUSIVEADDRUSE = 1 (never the reuse-address option) so a
    // pre-planted listener cannot share the port.
    BOOL exclusive = TRUE;
    if (::setsockopt(listener.get(), SOL_SOCKET, SO_EXCLUSIVEADDRUSE,
                     reinterpret_cast<const char*>(&exclusive),
                     sizeof exclusive) == SOCKET_ERROR) {
        DIAG_F("AUTH/OAuth/011: SO_EXCLUSIVEADDRUSE failed (winerr=%d)\n",
               ::WSAGetLastError());
        return result;
    }

    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK); // 127.0.0.1 only
    addr.sin_port = 0;                             // ephemeral
    if (::bind(listener.get(), reinterpret_cast<sockaddr*>(&addr), sizeof addr) ==
        SOCKET_ERROR) {
        DIAG_F("AUTH/OAuth/012: loopback bind failed (winerr=%d)\n",
               ::WSAGetLastError());
        return result;
    }
    if (::listen(listener.get(), 4) == SOCKET_ERROR) {
        DIAG_F("AUTH/OAuth/013: loopback listen failed (winerr=%d)\n",
               ::WSAGetLastError());
        return result;
    }

    sockaddr_in bound{};
    int bound_len = sizeof bound;
    if (::getsockname(listener.get(), reinterpret_cast<sockaddr*>(&bound),
                      &bound_len) == SOCKET_ERROR) {
        DIAG_F("AUTH/OAuth/014: getsockname failed (winerr=%d)\n",
               ::WSAGetLastError());
        return result;
    }
    const unsigned short port = ntohs(bound.sin_port);
    if (port == 0) return result;
    result.port = port; // the caller builds redirect_uri from this port
    if (on_bound) on_bound(port);

    // Slowloris defense on accepted sockets (applies before accept() returns
    // a handle we read from; set on the listener so children inherit it).
    const DWORD recv_timeout = static_cast<DWORD>(account::kLoopbackRecvTimeoutMs);
    ::setsockopt(listener.get(), SOL_SOCKET, SO_RCVTIMEO,
                 reinterpret_cast<const char*>(&recv_timeout),
                 sizeof recv_timeout);

    if (launch_browser) {
        const std::string auth_url = BuildGoogleAuthUrl(port, pkce);
        if (!ValidateAuthUrlPrefix(auth_url)) {
            // Defense in depth: BuildGoogleAuthUrl is fully compile-time-
            // literal based, but the gate runs before EVERY ShellExecuteW.
            DIAG_F("AUTH/OAuth/015: authorization URL prefix validation refused\n");
            return result;
        }
        const std::wstring auth_url_w(auth_url.begin(), auth_url.end());
        const HINSTANCE launched =
            ::ShellExecuteW(nullptr, L"open", auth_url_w.c_str(), nullptr,
                            nullptr, SW_SHOWNORMAL);
        if (reinterpret_cast<INT_PTR>(launched) <= 32) {
            DIAG_F("AUTH/OAuth/016: ShellExecuteW failed (rc=%lld)\n",
                   static_cast<long long>(reinterpret_cast<INT_PTR>(launched)));
            return result;
        }
    }

    const std::uint64_t start_ms = NowMonotonicMs();
    std::atomic<bool> captured{false};

    while (true) {
        if (cancel.load(std::memory_order_acquire)) {
            result.cancelled = true;
            return result;
        }
        if (LoopbackDeadlineExpired(start_ms, NowMonotonicMs())) {
            result.timed_out = true;
            DIAG_F("AUTH/OAuth/017: loopback hard deadline reached\n");
            return result;
        }

        fd_set read_set;
        FD_ZERO(&read_set);
        FD_SET(listener.get(), &read_set);
        timeval slice{};
        slice.tv_sec = account::kLoopbackSelectSliceMs / 1000;
        slice.tv_usec = (account::kLoopbackSelectSliceMs % 1000) * 1000;
        const int sel = ::select(0, &read_set, nullptr, nullptr, &slice);
        if (sel == SOCKET_ERROR) {
            DIAG_F("AUTH/OAuth/018: select failed (winerr=%d)\n",
                   ::WSAGetLastError());
            return result;
        }
        if (sel == 0) continue; // slice elapsed: re-poll cancel + deadline

        sockaddr_in peer{};
        int peer_len = sizeof peer;
        ScopedSocket conn(::accept(listener.get(),
                                   reinterpret_cast<sockaddr*>(&peer), &peer_len));
        if (conn.get() == INVALID_SOCKET) continue;

        // Round-2 remediation #2: the I/O timeouts are set on the ACCEPTED
        // socket explicitly (listener-option inheritance is not guaranteed),
        // and every connection gets its own TOTAL deadline from accept.
        {
            const DWORD rcv = static_cast<DWORD>(account::kLoopbackRecvTimeoutMs);
            ::setsockopt(conn.get(), SOL_SOCKET, SO_RCVTIMEO,
                         reinterpret_cast<const char*>(&rcv), sizeof rcv);
            const DWORD snd = static_cast<DWORD>(account::kLoopbackSendTimeoutMs);
            ::setsockopt(conn.get(), SOL_SOCKET, SO_SNDTIMEO,
                         reinterpret_cast<const char*>(&snd), sizeof snd);
        }
        const std::uint64_t conn_deadline =
            NowMonotonicMs() +
            static_cast<std::uint64_t>(account::kLoopbackConnDeadlineMs);

        // Only 127.0.0.1 peers can reach an INADDR_LOOPBACK listener, but the
        // peer check is cheap and keeps the invariant explicit.
        if (peer.sin_addr.s_addr != htonl(INADDR_LOOPBACK)) {
            Respond(conn.get(), 400);
            continue;
        }

        std::string request;
        if (!RecvHeaderBlock(conn.get(), request, conn_deadline, &cancel)) {
            // Deadline / cancel / timeout / overrun: drop the connection
            // WITHOUT a response and return to the accept loop.
            continue;
        }

        LoopbackCapture capture;
        const LoopbackVerdict verdict =
            ParseLoopbackRequest(request, port, pkce.state, capture);
        switch (verdict) {
            case LoopbackVerdict::Capture: {
                if (captured.exchange(true, std::memory_order_acq_rel)) {
                    // Another thread already completed this single-shot flow.
                    Respond(conn.get(), 410);
                    continue;
                }
                Respond(conn.get(), 200);
                result.ok = true;
                result.capture = std::move(capture);
                DIAG_F("AUTH/OAuth/019: loopback code captured (http=200)\n");
                return result;
            }
            case LoopbackVerdict::ErrorParam:
                // Google refused/failed the consent (access_denied etc.):
                // finish the flow as cancelled, keep the response static.
                Respond(conn.get(), 400);
                result.cancelled = true;
                DIAG_F("AUTH/OAuth/020: Google returned an error parameter "
                       "(flow cancelled; nothing logged)\n");
                return result;
            case LoopbackVerdict::StateMismatch:
                // CSRF-shaped callback: answer 400 and KEEP LISTENING for the
                // legitimate callback (Reader CSRF-abort DoS fix).
                Respond(conn.get(), 400);
                DIAG_F("AUTH/OAuth/021: state mismatch ignored, still listening\n");
                continue;
            case LoopbackVerdict::Favicon:
            case LoopbackVerdict::OtherPath:
                Respond(conn.get(), 404);
                continue;
            case LoopbackVerdict::NotGet:
                Respond(conn.get(), 405);
                continue;
            case LoopbackVerdict::TooLarge:
                Respond(conn.get(), 431);
                continue;
            case LoopbackVerdict::HostMismatch:
            case LoopbackVerdict::Malformed:
            default:
                Respond(conn.get(), 400);
                continue;
        }
    }
}

LoopbackResult RunLoopbackAuthorization(const PkcePair& pkce,
                                        const std::atomic<bool>& cancel) {
    return RunLoopbackCore(pkce, cancel, /*launch_browser=*/true, nullptr);
}

// ---- Round-2 remediation #2: headless Section B behavioural probe ----------
LoopbackSectionBProbe RunLoopbackSectionBProbeForTest() {
    LoopbackSectionBProbe probe;
    PkcePair pkce;
    if (!GeneratePkce(pkce)) return probe;

    std::atomic<bool> cancel{false};
    std::atomic<bool> bound{false};
    std::atomic<bool> done{false};
    std::atomic<unsigned short> port{0};

    std::thread server([&] {
        RunLoopbackCore(pkce, cancel, /*launch_browser=*/false,
                        [&](unsigned short p) {
                            port.store(p);
                            bound.store(true);
                        });
        done.store(true);
    });

    // Wait for the bind (<= 3 s).
    for (int i = 0; i < 300 && !bound.load(std::memory_order_acquire); ++i) {
        ::Sleep(10);
    }
    probe.bound = bound.load(std::memory_order_acquire) && port.load() > 0;

    if (probe.bound) {
        const unsigned short p = port.load();
        sockaddr_in dst{};
        dst.sin_family = AF_INET;
        dst.sin_port = htons(p);
        dst.sin_addr.s_addr = htonl(INADDR_LOOPBACK);

        // ---- conn A: trickle 1 byte / 4 s -> dropped at the ~10 s deadline
        SOCKET a = ::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        if (a != INVALID_SOCKET &&
            ::connect(a, reinterpret_cast<sockaddr*>(&dst), sizeof dst) == 0) {
            const char byte = 'G';
            ::send(a, &byte, 1, 0);
            ::Sleep(4000);
            ::send(a, "E", 1, 0);
            ::Sleep(4000);
            ::send(a, "T", 1, 0);
            // t ~8 s; the connection deadline (accept + 10 s) expires at
            // ~10 s, so by t ~11 s the server must have closed conn A.
            ::Sleep(3000);
            fd_set read_set;
            FD_ZERO(&read_set);
            FD_SET(a, &read_set);
            timeval tv{0, 0};
            if (::select(0, &read_set, nullptr, nullptr, &tv) > 0) {
                char tmp[8];
                const int r = ::recv(a, tmp, static_cast<int>(sizeof tmp), 0);
                probe.trickle_dropped_at_deadline = (r <= 0);
            }
        }
        if (a != INVALID_SOCKET) ::closesocket(a);

        // ---- conn B: a complete request must still be served (accept loop)
        SOCKET b = ::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        if (b != INVALID_SOCKET &&
            ::connect(b, reinterpret_cast<sockaddr*>(&dst), sizeof dst) == 0) {
            const std::string req =
                "GET /?state=WRONG HTTP/1.1\r\nHost: 127.0.0.1:" +
                std::to_string(p) + "\r\n\r\n";
            ::send(b, req.data(), static_cast<int>(req.size()), 0);
            fd_set read_set;
            FD_ZERO(&read_set);
            FD_SET(b, &read_set);
            timeval tv;
            tv.tv_sec = 3;
            tv.tv_usec = 0;
            if (::select(0, &read_set, nullptr, nullptr, &tv) > 0) {
                char resp[512];
                const int r = ::recv(b, resp, static_cast<int>(sizeof resp), 0);
                const std::string text =
                    r > 0 ? std::string(resp, static_cast<std::size_t>(r))
                          : std::string{};
                probe.accept_loop_alive_after_drop =
                    text.find("400") != std::string::npos;
            }
        }
        if (b != INVALID_SOCKET) ::closesocket(b);
    }

    // ---- cancel must tear the server down promptly (<= 7 s bound) ---------
    cancel.store(true, std::memory_order_release);
    for (int i = 0; i < 700 && !done.load(std::memory_order_acquire); ++i) {
        ::Sleep(10);
    }
    probe.cancel_returns_within_7s = done.load(std::memory_order_acquire);
    if (server.joinable()) server.join();
    return probe;
}

} // namespace oauth
} // namespace account
} // namespace emebalachat
