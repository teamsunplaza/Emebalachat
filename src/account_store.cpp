// ---------------------------------------------------------------------------
// account_store.cpp (261226_0001 Wave 3 Unit F, T3-Auth)
// See the header contract. DIAG lines are shape-only: never payload bytes,
// never token lengths, never email.
// ---------------------------------------------------------------------------

#include "account_store.hpp"

#include <windows.h>
#include <shlobj.h> // 270101 W1R-DRIFT08: SHGetKnownFolderPath (FOLDERID_LocalAppData)
#include <objbase.h> // 270101 W1R-DRIFT08: CoTaskMemFree for the known-folder PWSTR
#include <wincrypt.h>
#include <aclapi.h>
#include <accctrl.h>

#include <atomic>
#include <cerrno> // 261231_P2 FIX-052: ERANGE from strtoull
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <vector>

#include "account_constants.hpp"
#include "auth_client.hpp" // ParseSessionJson (shared tolerant parser)
#include "diag_logger.hpp"
#include "engine_client_policy_sync.hpp" // PathChainHasReparsePoint
#include "engine_host_json_util.hpp"

namespace emebalachat {
namespace account {

namespace {

// ---- entropy override (test seam) -----------------------------------------

std::mutex g_entropy_mu;
std::wstring g_entropy_override;

std::wstring ActiveEntropy() {
    std::lock_guard<std::mutex> lock(g_entropy_mu);
    if (!g_entropy_override.empty()) return g_entropy_override;
    return std::wstring(kDpapiEntropy);
}

// ---- base64 (standard alphabet, with padding) -----------------------------

constexpr const char kB64Alphabet[] =
    "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

std::string Base64Encode(const std::uint8_t* data, std::size_t len) {
    std::string out;
    out.reserve((len + 2) / 3 * 4);
    std::size_t i = 0;
    for (; i + 2 < len; i += 3) {
        const std::uint32_t n = (static_cast<std::uint32_t>(data[i]) << 16) |
                                (static_cast<std::uint32_t>(data[i + 1]) << 8) |
                                static_cast<std::uint32_t>(data[i + 2]);
        out += kB64Alphabet[(n >> 18) & 63];
        out += kB64Alphabet[(n >> 12) & 63];
        out += kB64Alphabet[(n >> 6) & 63];
        out += kB64Alphabet[n & 63];
    }
    if (i < len) {
        std::uint32_t n = static_cast<std::uint32_t>(data[i]) << 16;
        if (i + 1 < len) n |= static_cast<std::uint32_t>(data[i + 1]) << 8;
        out += kB64Alphabet[(n >> 18) & 63];
        out += kB64Alphabet[(n >> 12) & 63];
        out += (i + 1 < len) ? kB64Alphabet[(n >> 6) & 63] : '=';
        out += '=';
    }
    return out;
}

int B64Value(char c) {
    if (c >= 'A' && c <= 'Z') return c - 'A';
    if (c >= 'a' && c <= 'z') return c - 'a' + 26;
    if (c >= '0' && c <= '9') return c - '0' + 52;
    if (c == '+') return 62;
    if (c == '/') return 63;
    return -1;
}

bool Base64Decode(std::string_view in, std::vector<std::uint8_t>& out) {
    out.clear();
    if (in.size() % 4 != 0) return false;
    out.reserve(in.size() / 4 * 3);
    for (std::size_t i = 0; i < in.size(); i += 4) {
        int v[4];
        int pad = 0;
        for (int j = 0; j < 4; ++j) {
            const char c = in[i + j];
            if (c == '=') {
                if (j < 2) return false; // '=' only in the final quantum tail
                v[j] = 0;
                ++pad;
                continue;
            }
            v[j] = B64Value(c);
            if (v[j] < 0) return false;
        }
        if (pad > 2) return false;
        out.push_back(static_cast<std::uint8_t>((v[0] << 2) | (v[1] >> 4)));
        if (pad < 2) {
            out.push_back(static_cast<std::uint8_t>(((v[1] & 15) << 4) | (v[2] >> 2)));
        }
        if (pad < 1) {
            out.push_back(static_cast<std::uint8_t>(((v[2] & 3) << 6) | v[3]));
        }
    }
    return true;
}

// ---- FNV-1a path hash + hex (mirror of the policy-sync gate) --------------

std::uint64_t NormalizedPathHash(const std::filesystem::path& p) {
    std::wstring raw;
    try {
        std::error_code ec;
        const std::filesystem::path abs = std::filesystem::absolute(p, ec);
        if (!ec) raw = abs.lexically_normal().native();
    } catch (...) {
        raw.clear();
    }
    if (raw.empty()) raw = p.native();
    for (wchar_t& ch : raw) {
        if (ch >= L'A' && ch <= L'Z') ch = static_cast<wchar_t>(ch - L'A' + L'a');
    }
    std::uint64_t h = 1469598103934665603ull;
    for (const wchar_t ch : raw) {
        h ^= static_cast<std::uint64_t>(static_cast<std::uint32_t>(ch));
        h *= 1099511628211ull;
    }
    return h;
}

std::wstring Hex16(std::uint64_t v) {
    wchar_t buf[17];
    for (int i = 15; i >= 0; --i) {
        buf[i] = static_cast<wchar_t>(L"0123456789abcdef"[v & 0xF]);
        v >>= 4;
    }
    buf[16] = L'\0';
    return std::wstring(buf, 16);
}

// ---- time -----------------------------------------------------------------

std::uint64_t NowUnixMs() {
    FILETIME ft{};
    ::GetSystemTimeAsFileTime(&ft);
    ULARGE_INTEGER u{};
    u.LowPart = ft.dwLowDateTime;
    u.HighPart = ft.dwHighDateTime;
    // FILETIME (100 ns since 1601-01-01) -> unix ms.
    constexpr std::uint64_t kEpochDiff = 116444736000000000ull;
    if (u.QuadPart < kEpochDiff) return 0;
    return (u.QuadPart - kEpochDiff) / 10000ull;
}

// ---- DPAPI ----------------------------------------------------------------

bool ProtectBlob(const std::string& plaintext, std::string& out_b64) {
    out_b64.clear();
    const std::wstring entropy = ActiveEntropy();
    DATA_BLOB in;
    in.pbData = reinterpret_cast<BYTE*>(const_cast<char*>(plaintext.data()));
    in.cbData = static_cast<DWORD>(plaintext.size());
    DATA_BLOB ent;
    ent.pbData = reinterpret_cast<BYTE*>(const_cast<wchar_t*>(entropy.data()));
    ent.cbData = static_cast<DWORD>(entropy.size() * sizeof(wchar_t));
    DATA_BLOB out{};
    // Per-user scope only (never the machine-scope flag) + UI forbidden.
    if (!::CryptProtectData(&in, L"Emebala Family Session", &ent, nullptr,
                            nullptr, CRYPTPROTECT_UI_FORBIDDEN, &out)) {
        DIAG_F("AUTH/Store/001: CryptProtectData failed (winerr=%lu)\n",
               ::GetLastError());
        return false;
    }
    out_b64 = Base64Encode(out.pbData, out.cbData);
    ::SecureZeroMemory(out.pbData, out.cbData);
    ::LocalFree(out.pbData);
    return true;
}

bool UnprotectBlob(std::string_view b64, std::string& out_plaintext) {
    out_plaintext.clear();
    std::vector<std::uint8_t> blob;
    if (!Base64Decode(b64, blob) || blob.empty()) return false;
    const std::wstring entropy = ActiveEntropy();
    DATA_BLOB in;
    in.pbData = blob.data();
    in.cbData = static_cast<DWORD>(blob.size());
    DATA_BLOB ent;
    ent.pbData = reinterpret_cast<BYTE*>(const_cast<wchar_t*>(entropy.data()));
    ent.cbData = static_cast<DWORD>(entropy.size() * sizeof(wchar_t));
    DATA_BLOB out{};
    // 261228_0001 F-07 (P2 #14): UI forbidden mirrors ProtectBlob — the unprotect
    // runs on worker/shutdown paths with no interactive contract, so a DPAPI
    // prompt must never be able to hang them.
    if (!::CryptUnprotectData(&in, nullptr, &ent, nullptr, nullptr,
                              CRYPTPROTECT_UI_FORBIDDEN, &out)) {
        ::SecureZeroMemory(blob.data(), blob.size());
        DIAG_F("AUTH/Store/002: CryptUnprotectData failed (winerr=%lu)\n",
               ::GetLastError());
        return false;
    }
    out_plaintext.assign(reinterpret_cast<const char*>(out.pbData), out.cbData);
    // SecureZeroMemory BEFORE LocalFree (blueprint §3.4.4).
    ::SecureZeroMemory(out.pbData, out.cbData);
    ::LocalFree(out.pbData);
    ::SecureZeroMemory(blob.data(), blob.size());
    return true;
}

// ---- protected DACL (user SID + SYSTEM only, FILE_ALL_ACCESS) -------------

class ProtectedDacl {
public:
    ProtectedDacl() {
        // Current user SID from the process token.
        HANDLE token = nullptr;
        if (!::OpenProcessToken(::GetCurrentProcess(), TOKEN_QUERY, &token)) {
            return;
        }
        DWORD needed = 0;
        ::GetTokenInformation(token, TokenUser, nullptr, 0, &needed);
        std::vector<BYTE> user_buf(needed ? needed : 1);
        bool user_ok = needed != 0 &&
                       ::GetTokenInformation(token, TokenUser, user_buf.data(),
                                             needed, &needed) != FALSE;
        ::CloseHandle(token);
        if (!user_ok) return;
        const SID* user_sid = static_cast<const SID*>(
            reinterpret_cast<const TOKEN_USER*>(user_buf.data())->User.Sid);

        // SYSTEM SID.
        BYTE sys_buf[SECURITY_MAX_SID_SIZE];
        DWORD sys_len = sizeof sys_buf;
        if (!::CreateWellKnownSid(WinLocalSystemSid, nullptr, sys_buf,
                                  &sys_len)) {
            return;
        }

        EXPLICIT_ACCESS_W ea[2];
        ::ZeroMemory(ea, sizeof ea);
        ea[0].grfAccessPermissions = FILE_ALL_ACCESS;
        ea[0].grfAccessMode = SET_ACCESS;
        ea[0].grfInheritance = NO_INHERITANCE;
        ea[0].Trustee.TrusteeForm = TRUSTEE_IS_SID;
        ea[0].Trustee.TrusteeType = TRUSTEE_IS_USER;
        ea[0].Trustee.ptstrName = reinterpret_cast<LPWSTR>(
            const_cast<SID*>(user_sid));
        ea[1].grfAccessPermissions = FILE_ALL_ACCESS;
        ea[1].grfAccessMode = SET_ACCESS;
        ea[1].grfInheritance = NO_INHERITANCE;
        ea[1].Trustee.TrusteeForm = TRUSTEE_IS_SID;
        ea[1].Trustee.TrusteeType = TRUSTEE_IS_WELL_KNOWN_GROUP;
        ea[1].Trustee.ptstrName = reinterpret_cast<LPWSTR>(sys_buf);

        if (::SetEntriesInAclW(2, ea, nullptr, &acl_) != ERROR_SUCCESS) {
            acl_ = nullptr;
            return;
        }
        if (!::InitializeSecurityDescriptor(&sd_, SECURITY_DESCRIPTOR_REVISION)) {
            return;
        }
        if (!::SetSecurityDescriptorDacl(&sd_, TRUE, acl_, FALSE)) {
            return;
        }
        // PROTECTED DACL: inherited ACEs are refused, so only the two
        // explicit entries ever apply.
        if (!::SetSecurityDescriptorControl(&sd_, SE_DACL_PROTECTED,
                                            SE_DACL_PROTECTED)) {
            return;
        }
        sa_.nLength = sizeof(sa_);
        sa_.lpSecurityDescriptor = &sd_;
        sa_.bInheritHandle = FALSE;
        ready_ = true;
    }
    ~ProtectedDacl() {
        if (acl_) ::LocalFree(acl_);
    }
    ProtectedDacl(const ProtectedDacl&) = delete;
    ProtectedDacl& operator=(const ProtectedDacl&) = delete;

    bool ready() const { return ready_; }
    SECURITY_ATTRIBUTES* attributes() { return ready_ ? &sa_ : nullptr; }

private:
    ACL* acl_ = nullptr;
    SECURITY_DESCRIPTOR sd_{};
    SECURITY_ATTRIBUTES sa_{};
    bool ready_ = false;
};

// ---- bounded document reader ---------------------------------------------

enum class DocOutcome { Ok, Missing, TooLarge, ReadError };

DocOutcome ReadDocumentCapped(const std::filesystem::path& path,
                              std::string& out) {
    out.clear();
    // 6-seat remediation: FILE_SHARE_DELETE lets a sibling's gated delete
    // proceed while we read (no ERROR_SHARING_VIOLATION livelock), and
    // FILE_FLAG_OPEN_REPARSE_POINT closes the read-side link-follow vector
    // (the chain check above is the first line; this is defence in depth).
    HANDLE h = ::CreateFileW(path.c_str(), GENERIC_READ,
                             FILE_SHARE_READ | FILE_SHARE_WRITE |
                                 FILE_SHARE_DELETE,
                             nullptr, OPEN_EXISTING,
                             FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT,
                             nullptr);
    if (h == INVALID_HANDLE_VALUE) {
        const DWORD err = ::GetLastError();
        return (err == ERROR_FILE_NOT_FOUND || err == ERROR_PATH_NOT_FOUND)
                   ? DocOutcome::Missing
                   : DocOutcome::ReadError;
    }
    struct HandleGuard {
        HANDLE h;
        ~HandleGuard() {
            if (h && h != INVALID_HANDLE_VALUE) ::CloseHandle(h);
        }
    } guard{h};
    try {
        std::string data;
        char buf[4096];
        for (;;) {
            DWORD got = 0;
            if (!::ReadFile(h, buf, static_cast<DWORD>(sizeof buf), &got,
                            nullptr)) {
                return DocOutcome::ReadError;
            }
            if (got == 0) break;
            data.append(buf, got);
            if (data.size() > kMaxSessionFileBytes) return DocOutcome::TooLarge;
        }
        out = std::move(data);
        return DocOutcome::Ok;
    } catch (...) {
        return DocOutcome::ReadError;
    }
}

std::string SerializeEnvelope(const std::string& payload_b64,
                              std::uint64_t updated_at_ms) {
    std::string doc;
    doc.reserve(payload_b64.size() + 192);
    doc += "{\"schema_version\":";
    doc += std::to_string(kSessionSchemaVersion);
    doc += ",\"api_origin\":\"";
    doc += std::string("https://") + kApiHost;
    doc += "\",\"updated_at_ms\":";
    doc += std::to_string(updated_at_ms);
    doc += ",\"updated_by\":\"";
    doc += kSessionUpdatedBy;
    doc += "\",\"payload_dpapi_b64\":\"";
    doc += payload_b64; // base64 alphabet needs no JSON escaping
    doc += "\"}";
    return doc;
}

} // namespace

// ---- path / mutex ---------------------------------------------------------

std::filesystem::path SessionFilePath() {
    // 270101 W1R-DRIFT08: resolve through the FOLDERID_LocalAppData known
    // folder FIRST — the same source config.cpp / engine.cpp use — so
    // config.json and this session envelope can never split across two
    // directories when the LOCALAPPDATA environment variable is absent or
    // overridden. The environment variable is only the fallback for the rare
    // case the known-folder call itself fails (the pre-fix code read the
    // variable directly).
    std::wstring local;
    PWSTR known = nullptr;
    if (SUCCEEDED(::SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &known)) &&
        known != nullptr) {
        if (known[0] != L'\0') local = known;
        ::CoTaskMemFree(known);
    }
    if (local.empty()) {
        wchar_t buf[MAX_PATH + 1] = {};
        const DWORD n = ::GetEnvironmentVariableW(L"LOCALAPPDATA", buf, MAX_PATH);
        if (n > 0 && n < MAX_PATH) {
            local.assign(buf, n);
        }
    }
    if (!local.empty()) {
        return std::filesystem::path(local) / kSessionFileRelPath;
    }
    // LocalAppData unresolvable (service/session edge): fail closed to a path
    // this interactive app can never write, so the store reads Missing and
    // the account stays Guest instead of landing somewhere shared.
    return std::filesystem::path(L"\\\\?\\NONLOCAL_EMEBALA_NO_STORE\\") /
           kSessionFileRelPath;
}

std::wstring SessionMutexPrefix() { return std::wstring(kSessionMutexPrefix); }

std::wstring SessionMutexName(const std::filesystem::path& path) {
    return SessionMutexPrefix() + Hex16(NormalizedPathHash(path));
}

SessionMutex::SessionMutex(const std::filesystem::path& path)
    : name_(SessionMutexName(path)) {
    // A mutex we cannot create is a mutex we cannot rely on (same rule as
    // PolicyGate); a foreign pre-created object is tolerated, a CREATE
    // FAILURE fails closed.
    handle_ = ::CreateMutexW(nullptr, FALSE, name_.c_str());
    if (!handle_) {
        reason_ = Reason::CreateFailed;
        return;
    }
    // 100 ms slices x 200 = 20 s bound (D4: sibling holds across <= 15 s
    // refresh + bounded file IO).
    for (int attempt = 0; attempt < 200; ++attempt) {
        const DWORD wait = ::WaitForSingleObject(handle_, 100);
        if (wait == WAIT_OBJECT_0 || wait == WAIT_ABANDONED) {
            acquired_ = true;
            return;
        }
        if (wait != WAIT_TIMEOUT) {
            reason_ = Reason::WaitFailed;
            return;
        }
    }
    reason_ = Reason::Timeout;
}

SessionMutex::~SessionMutex() { Release(); }

void SessionMutex::Release() {
    if (!handle_) return;
    if (acquired_) {
        ::ReleaseMutex(handle_);
        acquired_ = false;
    }
    ::CloseHandle(handle_);
    handle_ = nullptr;
}

const char* SessionMutex::failure_reason() const {
    switch (reason_) {
        case Reason::CreateFailed: return "create-failed";
        case Reason::WaitFailed: return "wait-failed";
        case Reason::Timeout: return "timeout";
        case Reason::None: return "none";
    }
    return "none";
}

// ---- payload serialization ------------------------------------------------

namespace {
// Test-only latch (see the header contract); never set in production.
std::atomic<bool> g_write_failure_for_test{false};
} // namespace

void SetWriteFailureForTest(bool fail) {
    g_write_failure_for_test.store(fail, std::memory_order_release);
}

std::string SerializeSessionPayload(const SessionData& data) {
    std::string json;
    json.reserve(data.token.size() + data.refresh_token.size() +
                 data.user.email.size() + 256);
    json += "{\"token\":\"";
    json += JsonEscape(data.token);
    json += "\",\"refresh_token\":\"";
    json += JsonEscape(data.refresh_token);
    json += "\",\"user\":{\"id\":";
    json += std::to_string(data.user.id);
    json += ",\"email\":\"";
    json += JsonEscape(data.user.email);
    json += "\",\"name\":\"";
    json += JsonEscape(data.user.name);
    json += "\",\"avatar_url\":";
    if (data.user.avatar_url.empty()) {
        json += "null";
    } else {
        json += "\"";
        json += JsonEscape(data.user.avatar_url);
        json += "\"";
    }
    json += ",\"email_verified\":";
    json += data.user.email_verified ? "1" : "0";
    json += "}}";
    return json;
}

bool ParseSessionPayload(std::string_view json, SessionData& out) {
    // Same tolerant shape as the wire session ({token, refresh_token, user}).
    return ParseSessionJson(json, out);
}

// ---- read / write / clear -------------------------------------------------

SessionReadOutcome ReadSession(const std::filesystem::path& path,
                               SessionEnvelope& out) {
    out = SessionEnvelope{};
    if (engine_client_policy_sync::PathChainHasReparsePoint(path)) {
        DIAG_F("AUTH/Store/010: reparse point in session path chain\n");
        return SessionReadOutcome::ReadError;
    }
    std::string doc;
    switch (ReadDocumentCapped(path, doc)) {
        case DocOutcome::Missing: return SessionReadOutcome::Missing;
        case DocOutcome::TooLarge: return SessionReadOutcome::TooLarge;
        case DocOutcome::ReadError: return SessionReadOutcome::ReadError;
        case DocOutcome::Ok: break;
    }

    enginehost::JsonPairs pairs;
    if (!enginehost::JsonParseObject(doc, pairs)) {
        return SessionReadOutcome::ParseError;
    }
    int schema = 0;
    {
        const enginehost::JsonValue* v =
            enginehost::detail::FindField(pairs, "schema_version");
        if (!v || v->is_string ||
            !enginehost::detail::ParseInt(v->text, schema) ||
            schema != kSessionSchemaVersion) {
            return SessionReadOutcome::ParseError;
        }
    }
    std::string origin;
    {
        const enginehost::JsonValue* v =
            enginehost::detail::FindField(pairs, "api_origin");
        if (!v || !v->is_string) return SessionReadOutcome::ParseError;
        origin = v->text;
        if (origin != std::string("https://") + kApiHost) {
            return SessionReadOutcome::OriginMismatch;
        }
    }
    std::uint64_t updated_at_ms = 0;
    {
        const enginehost::JsonValue* v =
            enginehost::detail::FindField(pairs, "updated_at_ms");
        if (!v || v->is_string) return SessionReadOutcome::ParseError;
        // 261231_P2 FIX-052: strtoull ACCEPTS a leading '-' and wraps it
        // modulo 2^64 (-1 -> ULLONG_MAX), so the old guard (no digits /
        // trailing junk) let a negative literal through as a giant positive
        // stamp. The envelope grammar is an unsigned decimal integer, so the
        // first byte must be an ASCII digit before strtoull is consulted at
        // all: any sign, whitespace or junk prefix is a ParseError like the
        // sibling malformed fields.
        if (v->text.empty() ||
            v->text.front() < '0' || v->text.front() > '9') {
            return SessionReadOutcome::ParseError;
        }
        // 261231_P2 FIX-052 follow-up (review): an all-digit run past
        // ULLONG_MAX saturates in strtoull and sets ERANGE; the saturated
        // value would be a fabricated stamp. Treat ERANGE as ParseError like
        // the negative-leading case.
        errno = 0;
        char* end = nullptr;
        const unsigned long long parsed =
            std::strtoull(v->text.c_str(), &end, 10);
        if (end == v->text.c_str() || (end && *end != '\0') ||
            errno == ERANGE) {
            return SessionReadOutcome::ParseError;
        }
        updated_at_ms = static_cast<std::uint64_t>(parsed);
    }
    std::string updated_by;
    {
        const enginehost::JsonValue* v =
            enginehost::detail::FindField(pairs, "updated_by");
        if (!v || !v->is_string) return SessionReadOutcome::ParseError;
        updated_by = v->text;
    }
    std::string b64;
    {
        const enginehost::JsonValue* v =
            enginehost::detail::FindField(pairs, "payload_dpapi_b64");
        if (!v || !v->is_string) return SessionReadOutcome::ParseError;
        b64 = v->text;
    }

    std::string payload_json;
    if (!UnprotectBlob(b64, payload_json)) {
        return SessionReadOutcome::CryptoError;
    }
    SessionData data;
    const bool parsed_ok = ParseSessionPayload(payload_json, data);
    SecureZeroMemory(payload_json.data(), payload_json.capacity());
    if (!parsed_ok) {
        SecureClearSessionData(data);
        return SessionReadOutcome::ParseError;
    }

    out.schema_version = schema;
    out.api_origin = std::move(origin);
    out.updated_at_ms = updated_at_ms;
    out.updated_by = std::move(updated_by);
    out.payload = std::move(data);
    return SessionReadOutcome::Ok;
}

bool WriteSession(const std::filesystem::path& path, const SessionData& data) {
    if (g_write_failure_for_test.load(std::memory_order_acquire)) {
        DIAG_F("AUTH/Store/019: forced test write failure (seam)\n");
        return false;
    }
    try {
        if (path.has_parent_path()) {
            std::error_code ec;
            std::filesystem::create_directories(path.parent_path(), ec);
            // Continue even if create_directories reports exists-error; the
            // temp CreateFile below is the authority.
        }
        if (engine_client_policy_sync::PathChainHasReparsePoint(path)) {
            DIAG_F("AUTH/Store/011: reparse point in store chain; write refused\n");
            return false;
        }

        const std::string payload = SerializeSessionPayload(data);
        std::string payload_b64;
        const bool protected_ok = ProtectBlob(payload, payload_b64);
        SecureZeroMemory(const_cast<char*>(payload.data()), payload.capacity());
        if (!protected_ok) return false;

        const std::string doc =
            SerializeEnvelope(payload_b64, NowUnixMs());
        if (doc.size() > kMaxSessionFileBytes) {
            DIAG_F("AUTH/Store/012: envelope exceeds 64 KiB cap\n");
            return false;
        }

        // Temp sibling: unpredictable name, CREATE_NEW, reparse-safe open,
        // PROTECTED DACL at creation (no ACL TOCTOU window).
        static std::atomic<unsigned long long> tmp_seq{0};
        std::filesystem::path tmp = path;
        // pid + monotonic seq + wall-clock ms: CREATE_NEW must never collide
        // with a stale leftover from an earlier run (remediation LOW).
        tmp += L".tmp." + std::to_wstring(::GetCurrentProcessId()) + L"." +
               std::to_wstring(tmp_seq.fetch_add(1, std::memory_order_relaxed)) +
               L"." + std::to_wstring(NowUnixMs());

        ProtectedDacl dacl;
        if (!dacl.ready()) {
            DIAG_F("AUTH/Store/013: protected DACL build failed; write refused\n");
            return false;
        }

        struct TempGuard {
            const std::filesystem::path& p;
            bool armed = true;
            ~TempGuard() {
                if (armed) {
                    std::error_code e;
                    std::filesystem::remove(p, e);
                }
            }
        } temp_guard{tmp};

        {
            HANDLE h = ::CreateFileW(
                tmp.c_str(), GENERIC_WRITE, 0, dacl.attributes(), CREATE_NEW,
                FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
            if (h == INVALID_HANDLE_VALUE) {
                DIAG_F("AUTH/Store/014: temp create refused (winerr=%lu)\n",
                       ::GetLastError());
                return false;
            }
            bool ok = true;
            std::size_t written_total = 0;
            while (written_total < doc.size()) {
                const std::size_t remaining = doc.size() - written_total;
                const DWORD chunk = static_cast<DWORD>(
                    remaining > 0x40000000ull ? 0x40000000ull : remaining);
                DWORD written = 0;
                if (!::WriteFile(h, doc.data() + written_total, chunk, &written,
                                 nullptr) ||
                    written != chunk) {
                    ok = false;
                    break;
                }
                written_total += written;
            }
            if (ok) ok = ::FlushFileBuffers(h) != FALSE;
            ::CloseHandle(h);
            if (!ok) {
                DIAG_F("AUTH/Store/015: temp write failed (winerr=%lu)\n",
                       ::GetLastError());
                return false;
            }
        }

        if (engine_client_policy_sync::PathChainHasReparsePoint(path)) {
            DIAG_F("AUTH/Store/016: reparse point appeared before the move\n");
            return false;
        }

        // Atomic swap with OneDrive/AV backoff (100/200/300 ms).
        for (int attempt = 0; attempt < 3; ++attempt) {
            if (::MoveFileExW(tmp.c_str(), path.c_str(),
                              MOVEFILE_REPLACE_EXISTING |
                                  MOVEFILE_WRITE_THROUGH)) {
                temp_guard.armed = false;
                return true;
            }
            const DWORD err = ::GetLastError();
            if (err != ERROR_SHARING_VIOLATION && err != ERROR_LOCK_VIOLATION &&
                err != ERROR_ACCESS_DENIED) {
                break;
            }
            ::Sleep(static_cast<DWORD>(100 * (attempt + 1)));
        }
        DIAG_F("AUTH/Store/017: MoveFileExW failed (winerr=%lu)\n",
               ::GetLastError());
        return false;
    } catch (...) {
        return false;
    }
}

bool ClearSession(const std::filesystem::path& path) {
    if (::DeleteFileW(path.c_str())) return true;
    const DWORD err = ::GetLastError();
    if (err == ERROR_FILE_NOT_FOUND || err == ERROR_PATH_NOT_FOUND) {
        return true; // already gone
    }
    DIAG_F("AUTH/Store/018: DeleteFileW failed (winerr=%lu)\n", err);
    return false;
}

void SecureClearSessionData(SessionData& data) {
    SecureZeroMemory(data.token.data(), data.token.capacity());
    SecureZeroMemory(data.refresh_token.data(), data.refresh_token.capacity());
    SecureZeroMemory(data.user.email.data(), data.user.email.capacity());
    SecureZeroMemory(data.user.name.data(), data.user.name.capacity());
    SecureZeroMemory(data.user.avatar_url.data(),
                     data.user.avatar_url.capacity());
    data.token.clear();
    data.refresh_token.clear();
    data.user.email.clear();
    data.user.name.clear();
    data.user.avatar_url.clear();
}

void SetSessionEntropyOverrideForTest(const wchar_t* entropy) {
    std::lock_guard<std::mutex> lock(g_entropy_mu);
    if (entropy == nullptr) {
        g_entropy_override.clear();
    } else {
        g_entropy_override = entropy;
    }
}

} // namespace account
} // namespace emebalachat
