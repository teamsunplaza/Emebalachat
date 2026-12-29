#pragma once

// ---------------------------------------------------------------------------
// account_store (261226_0001 Wave 3 Unit F, T3-Auth, blueprint §3.4.4 +
// decisions.md D4)
//
// DPAPI envelope for the shared cross-app session at
//   %LOCALAPPDATA%\Emebala\Common\account_session.json
// schema v1: {schema_version, api_origin, updated_at_ms, updated_by,
//             payload_dpapi_b64}
// where payload_dpapi_b64 = base64(CryptProtectData({token, refresh_token,
// user}, entropy = L"Emebala.FamilyAuth.v1", CRYPTPROTECT_UI_FORBIDDEN)).
// NO CRYPTPROTECT_LOCAL_MACHINE. NEVER stored in config.json.
//
// Hardening:
//   * explicit PROTECTED DACL (current user SID + SYSTEM, FILE_ALL_ACCESS)
//     passed via SECURITY_ATTRIBUTES at CreateFileW time (closes the ACL
//     TOCTOU window; SE_DACL_PROTECTED keeps inherited ACEs out);
//   * Local\Emebala_AccountSession_<fnv1a> named mutex, WAIT_ABANDONED
//     treated as acquired (the previous owner died mid-write; the reader
//     re-validates the whole document inside the gate);
//   * reparse-point refusal on the whole path chain;
//   * temp + MoveFileExW atomic write with OneDrive/AV backoff;
//   * 64 KiB document cap on read AND write;
//   * SecureZeroMemory before LocalFree / std::string destruction of every
//     plaintext credential buffer.
//
// HONEST CAVEAT (6-seat remediation LOW): the DPAPI entropy
// (L"Emebala.FamilyAuth.v1") is DOMAIN SEPARATION, not a secret against
// same-user malware — CryptProtectData without CRYPTPROTECT_LOCAL_MACHINE
// binds the blob to the CURRENT USER, so any code running as this user can
// unprotect it with the same entropy. The real boundaries are (a) other
// users / SYSTEM-escrowed copies cannot read it, (b) the protected DACL
// keeps the file itself off every other principal, and (c) copy-the-file-
// elsewhere attacks still need this user's token. It hardens against
// offline disk theft and cross-account reads; it is NOT an HSM.
// ---------------------------------------------------------------------------

#include <windows.h> // HANDLE (the SessionMutex RAII member)

#include <cstdint>
#include <filesystem>
#include <string>

#include "auth_client.hpp" // AuthSessionData / AuthUserInfo (the sealed shape)

namespace emebalachat {
namespace account {

// The DPAPI payload seals exactly the wire session shape; ONE shared type
// keeps the store and the AuthClient response from ever drifting (a field
// added to one is compile-visible to the other).
using SessionUser = AuthUserInfo;
using SessionData = AuthSessionData;

struct SessionEnvelope {
    int schema_version = 0;
    std::string api_origin;
    std::uint64_t updated_at_ms = 0;
    std::string updated_by;
    SessionData payload;
};

enum class SessionReadOutcome {
    Ok,
    Missing,      // no file (normal for Guest)
    TooLarge,     // > 64 KiB -> fail closed
    ReadError,    // I/O failure
    ParseError,   // malformed envelope / payload
    CryptoError,  // DPAPI unprotect failed
    OriginMismatch, // api_origin != this build's origin (foreign store)
};

// Resolved store path (%LOCALAPPDATA%\Emebala\Common\account_session.json).
std::filesystem::path SessionFilePath();

// Local\Emebala_AccountSession_<hex16(fnv1a over the ASCII-folded absolute
// path)> — one gate name per store FILE (same rule as PolicyGateMutexName).
std::wstring SessionMutexName(const std::filesystem::path& path);

// RAII cross-process mutex. Create-failure fails closed; acquisition waits
// in 100 ms slices up to 20 s (D4: a sibling may hold it across its own
// <= 15 s /api/auth/refresh); WAIT_ABANDONED counts as acquired.
class SessionMutex {
public:
    explicit SessionMutex(const std::filesystem::path& path);
    ~SessionMutex();
    SessionMutex(const SessionMutex&) = delete;
    SessionMutex& operator=(const SessionMutex&) = delete;

    bool acquired() const { return acquired_; }
    const char* failure_reason() const;

private:
    void Release();
    std::wstring name_;
    HANDLE handle_ = nullptr;
    bool acquired_ = false;
    enum class Reason { None, CreateFailed, WaitFailed, Timeout };
    Reason reason_ = Reason::None;
};

// Caller MUST hold the session mutex for WriteSession/ClearSession (the
// manager holds it across re-read + refresh + write per D4). ReadSession is
// also called under the gate by the race protocol; the startup snapshot read
// may run lock-free (single reader before any writer exists).
SessionReadOutcome ReadSession(const std::filesystem::path& path,
                               SessionEnvelope& out);
bool WriteSession(const std::filesystem::path& path, const SessionData& data);
bool ClearSession(const std::filesystem::path& path);

// Zeros every credential byte in place (tokens + email/name copies).
void SecureClearSessionData(SessionData& data);

// Serialization seams (unit-tested without the filesystem).
std::string SerializeSessionPayload(const SessionData& data);
bool ParseSessionPayload(std::string_view json, SessionData& out);

// Test seam: DPAPI entropy override (nullptr resets to kDpapiEntropy).
// Production never calls this; the override exists so the DPAPI round-trip
// test can run under a test-only domain tag.
void SetSessionEntropyOverrideForTest(const wchar_t* entropy);

// Test seam (6-seat remediation #2): force WriteSession to fail so the
// manager's no-divergence arm (retry -> Guest) is exercised for real.
// Production never calls this; reset to false after the test.
void SetWriteFailureForTest(bool fail);

// Source-level pins (tests assert the exact prefix bytes).
std::wstring SessionMutexPrefix();

} // namespace account
} // namespace emebalachat
