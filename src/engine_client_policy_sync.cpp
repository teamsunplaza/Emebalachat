// ---------------------------------------------------------------------------
// 261128_0001 (v0.10.11) — engine_client_policy_sync implementation. See the
// header for the merge-only contract. Merge strategy: the frozen protocol
// reader (enginehost::JsonParseObject) keeps nested objects/arrays as RAW
// balanced source text, so untouched sibling sections and untouched unknown
// keys round-trip byte-identically; only the scalar/string values that are
// RE-serialized (unknown scalar keys of the chat section, whose escape style
// is not recoverable from the unescaped parse) can change spelling, never
// value. DIAG: shape-only status/reason codes, never content.
// ---------------------------------------------------------------------------

#include "engine_client_policy_sync.hpp"

#include <atomic>
#include <charconv>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <mutex>    // 270101 W1R-DRIFT08: guards the test-only root override
#include <optional> // 270101 W1R-DRIFT08: SetLocalAppDataRootOverrideForTest
#include <string_view>
#include <system_error>
#include <vector>

#include <windows.h>
#include <shlobj.h> // 270101 W1R-DRIFT08: SHGetKnownFolderPath (FOLDERID_LocalAppData)
#include <objbase.h> // 270101 W1R-DRIFT08: CoTaskMemFree for the known-folder PWSTR

#include "diag_logger.hpp"
#include "engine_host_json_util.hpp" // REQ-043 frozen JSON primitives (reused)

namespace emebalachat {
namespace engine_client_policy_sync {

namespace {

using enginehost::JsonPairs;
using enginehost::JsonValue;

// The only client section this writer owns (CONTRACT-C13 frozen id table;
// the chat id from engine_host_client_policy.hpp).
constexpr std::string_view kChatClientId = "emebala-chat";
constexpr int kSchemaVersion = 1;

// R1-17: the four keys whose duplicated spelling the merge cannot preserve, so
// a duplicate is refused instead of silently collapsed (see the header).
constexpr std::string_view kManagedSamplingKeys[] = {"temperature", "top_p", "top_k",
                                                    "rep_pen"};

// ---- R1-17: cross-process read-merge-write gate ---------------------------

// FNV-1a over the ASCII-folded absolute path: one gate NAME per policy FILE,
// so every writer that ACQUIRES this gate serialises on the same document
// while unrelated documents (a test stage, another user store) never contend
// with each other. Writers that ignore the gate are NOT serialised by it —
// see the R2-06 residual in the header block (post-write verification).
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

// RAII gate. Tries to CREATE (not open) the named mutex: a mutex the writer
// cannot create is a mutex it cannot rely on, and an attacker-controlled
// pre-created object could be held forever, so a foreign holder is still
// tolerated (CreateMutexW succeeds on an existing name) but a CREATE FAILURE
// fails closed. Acquisition waits in slices; WAIT_ABANDONED counts as acquired
// (the previous owner died and we now hold it — the merge re-reads and
// re-validates the whole document inside the gate, so a crashed writer cannot
// leave a half-merged document that survives this path).
class PolicyGate {
public:
    explicit PolicyGate(const std::filesystem::path& policy_path)
        : name_(PolicyGateMutexName(policy_path)) {
        handle_ = ::CreateMutexW(nullptr, FALSE, name_.c_str());
        if (!handle_) {
            reason_ = Reason::CreateFailed;
            return;
        }
        for (int attempt = 0; attempt < kPolicyGateAcquireAttempts; ++attempt) {
            const DWORD wait = ::WaitForSingleObject(handle_,
                                                     static_cast<DWORD>(kPolicyGateSliceWaitMs));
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

    ~PolicyGate() { Release(); }

    PolicyGate(const PolicyGate&) = delete;
    PolicyGate& operator=(const PolicyGate&) = delete;

    bool acquired() const { return acquired_; }
    // Shape-only: distinguishes a permission/name failure from a busy sibling.
    const char* FailureReason() const {
        switch (reason_) {
            case Reason::CreateFailed: return "create-failed";
            case Reason::WaitFailed: return "wait-failed";
            case Reason::Timeout: return "timeout";
            case Reason::None: return "none";
        }
        return "none";
    }

private:
    void Release() {
        if (!handle_) return;
        if (acquired_) {
            ::ReleaseMutex(handle_);
            acquired_ = false;
        }
        ::CloseHandle(handle_);
        handle_ = nullptr;
    }

    enum class Reason { None, CreateFailed, WaitFailed, Timeout };

    std::wstring name_;
    HANDLE handle_ = nullptr;
    bool acquired_ = false;
    Reason reason_ = Reason::None;
};

// ---- R1-18: unpredictable temp names --------------------------------------

// SplitMix64 step over a pid+tick+counter seed: the temp suffix is not
// guessable by a same-user observer, so a pre-planted name/symlink cannot be
// staged for the path this writer is about to use (security review F-2).
std::uint64_t NextTempNonce() {
    static std::atomic<std::uint64_t> state{
        static_cast<std::uint64_t>(::GetCurrentProcessId()) ^
        (static_cast<std::uint64_t>(::GetTickCount64()) << 32) ^ 0x9E3779B97F4A7C15ull};
    std::uint64_t z = state.fetch_add(0xFF51AFD7ED558CCDull, std::memory_order_relaxed) +
                      0x9E3779B97F4A7C15ull;
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
    return z ^ (z >> 31);
}

std::wstring Hex16(std::uint64_t v) {
    static const wchar_t* kDigits = L"0123456789abcdef";
    std::wstring out(16, L'0');
    for (int i = 15; i >= 0; --i) {
        out[static_cast<std::size_t>(i)] = kDigits[v & 0xF];
        v >>= 4;
    }
    return out;
}

// Number of pairs carrying `key` (duplicate detection).
std::size_t CountKey(const JsonPairs& pairs, std::string_view key) {
    std::size_t n = 0;
    for (const auto& [k, v] : pairs) {
        if (k == key) ++n;
    }
    return n;
}

// One raw value compared the way the engine resolver reads it (strtod over the
// raw text cast to float, exactly like ParseRawDouble + static_cast<float>).
bool RawEqualsDouble(const JsonValue& v, float want) {
    if (v.is_string || v.text.empty()) return false;
    char* end = nullptr;
    const double d = std::strtod(v.text.c_str(), &end);
    if (!end || end != v.text.c_str() + v.text.size()) return false;
    return static_cast<float>(d) == want;
}

bool RawEqualsInt(const JsonValue& v, int want) {
    if (v.is_string) return false;
    int n = 0;
    return enginehost::detail::ParseInt(v.text, n) && n == want;
}

// ---- input validation (mirrors AppConfig::SetSamplingParams, config.cpp) --

bool InputValid(const SamplingSyncInput& in) {
    return std::isfinite(in.temperature) && in.temperature >= 0.0f && in.temperature <= 2.0f &&
           std::isfinite(in.top_p) && in.top_p > 0.0f && in.top_p <= 1.0f &&
           in.top_k >= 0 && in.top_k <= 1000 &&
           std::isfinite(in.rep_pen) && in.rep_pen >= 1.0f && in.rep_pen <= 2.0f;
}

// ---- canonical JSON emission ------------------------------------------------

// Minimal JSON string escaper (control chars + quote + backslash; everything
// else passes through as UTF-8 bytes — the documents are UTF-8 text).
void AppendEscapedJsonString(std::string& out, std::string_view s) {
    out += '"';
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
                    std::snprintf(buf, sizeof buf, "\\u%04x", c);
                    out += buf;
                } else {
                    out += static_cast<char>(c);
                }
        }
    }
    out += '"';
}

// Shortest round-trip double formatting (std::to_chars general format);
// "%.9g" snprintf fallback only if to_chars reports an error.
void AppendDouble(std::string& out, double v) {
    char buf[64];
    const auto res = std::to_chars(buf, buf + sizeof buf, v);
    if (res.ec == std::errc()) {
        out.append(buf, res.ptr);
        return;
    }
    std::snprintf(buf, sizeof buf, "%.9g", v);
    out += buf;
}

// Re-emit one parsed value: non-strings keep their RAW source text
// (objects/arrays/scalars byte-identical); strings are re-escaped canonically
// (value-preserving).
void AppendValue(std::string& out, const JsonValue& v) {
    if (v.is_string) {
        AppendEscapedJsonString(out, v.text);
    } else {
        out += v.text;
    }
}

void AppendKeyValue(std::string& out, std::string_view key, const JsonValue& v,
                    bool& first) {
    if (!first) out += ", ";
    first = false;
    AppendEscapedJsonString(out, key);
    out += ": ";
    AppendValue(out, v);
}

// The canonical sampling object text for the four managed keys. Unknown keys
// of an existing sampling object are merged around these by the caller.
void AppendSamplingBody(std::string& out, const SamplingSyncInput& in) {
    out += "{";
    AppendEscapedJsonString(out, "temperature");
    out += ": ";
    AppendDouble(out, static_cast<double>(in.temperature));
    out += ", ";
    AppendEscapedJsonString(out, "top_p");
    out += ": ";
    AppendDouble(out, static_cast<double>(in.top_p));
    out += ", ";
    AppendEscapedJsonString(out, "top_k");
    out += ": ";
    out += std::to_string(in.top_k);
    out += ", ";
    AppendEscapedJsonString(out, "rep_pen");
    out += ": ";
    AppendDouble(out, static_cast<double>(in.rep_pen));
    out += "}";
}

// ---- R2-09 / R2-11: bounded policy-document reader ------------------------

// The engine_host_json::FileReadOutcome vocabulary plus the R2-09 cap arm.
enum class PolicyReadOutcome { Ok, Missing, TooLarge, ReadError };

// Whole-file reader bounded by kPolicyMaxDocumentBytes. The pre-R2-09 call
// used engine_host_json::ReadTextFileUtf8, whose istreambuf_iterator read
// allocates for whatever the file happens to hold; this reader stops one
// chunk over the cap, so a planted or grown oversized document costs at most
// cap + one chunk of memory and I/O and reports TooLarge (no OOM, no
// unbounded parse stall). Semantics otherwise mirror ReadTextFileUtf8
// exactly: Missing only for an absent path (a directory or an unreadable
// path is ReadError), one UTF-8 BOM stripped via the shared predicate.
// Never throws: an allocation failure inside the read maps to ReadError.
PolicyReadOutcome ReadPolicyDocumentCapped(const std::filesystem::path& policy_path,
                                          std::string& out) {
    out.clear();
    HANDLE h = ::CreateFileW(policy_path.c_str(), GENERIC_READ,
                             FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING,
                             FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) {
        const DWORD err = ::GetLastError();
        return (err == ERROR_FILE_NOT_FOUND || err == ERROR_PATH_NOT_FOUND)
                   ? PolicyReadOutcome::Missing
                   : PolicyReadOutcome::ReadError;
    }
    struct HandleGuard {
        HANDLE h;
        ~HandleGuard() {
            if (h && h != INVALID_HANDLE_VALUE) ::CloseHandle(h);
        }
    } guard{h};
    try {
        std::string data;
        char buf[65536];
        for (;;) {
            DWORD got = 0;
            if (!::ReadFile(h, buf, static_cast<DWORD>(sizeof buf), &got, nullptr)) {
                return PolicyReadOutcome::ReadError;
            }
            if (got == 0) break; // EOF: the whole (bounded) document is in
            data.append(buf, got);
            if (data.size() > kPolicyMaxDocumentBytes) {
                return PolicyReadOutcome::TooLarge;
            }
        }
        if (engine_host_json::StartsWithUtf8Bom(data)) data.erase(0, 3);
        out = std::move(data);
        return PolicyReadOutcome::Ok;
    } catch (...) {
        return PolicyReadOutcome::ReadError;
    }
}

// ---- 270101 W1R-DRIFT08: LocalAppData root resolution ---------------------

// Test-only override (see the header): engaged = the root is used verbatim,
// bypassing both the known-folder lookup and the environment fallback. Empty
// optional = production resolution.
std::mutex g_localappdata_override_mu;
std::optional<std::wstring> g_localappdata_override;

// Resolves the LocalAppData root the default store lives under. Known folder
// FIRST (the same FOLDERID_LocalAppData source config.cpp AppConfig
// ::GetLocalAppDataConfigPath and engine.cpp use), so config.json, the logs
// and this policy store can never split across two directories when the
// LOCALAPPDATA environment variable is absent or overridden. The environment
// variable is the FALLBACK for the rare case the known-folder call itself
// fails. Returns an empty string when nothing resolved (the caller fails
// closed). Never throws.
std::wstring ResolveLocalAppDataRoot() {
    {
        std::lock_guard<std::mutex> lk(g_localappdata_override_mu);
        if (g_localappdata_override.has_value()) return *g_localappdata_override;
    }
    PWSTR known = nullptr;
    if (SUCCEEDED(::SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &known)) &&
        known != nullptr) {
        std::wstring out(known);
        ::CoTaskMemFree(known);
        if (!out.empty()) return out;
    }
    std::wstring root;
    std::size_t len = 0;
    if (_wgetenv_s(&len, nullptr, 0, L"LOCALAPPDATA") == 0 && len > 1) {
        std::wstring v(len, L'\0');
        if (_wgetenv_s(&len, &v[0], len, L"LOCALAPPDATA") == 0) {
            while (!v.empty() && v.back() == L'\0') v.pop_back();
            root = std::move(v);
        }
    }
    return root;
}

// 270101 W1R-F07: only LINK-type reparse points are hostile here. OneDrive /
// Cloud Files placeholders (IO_REPARSE_TAG_CLOUD*), NTFS dedup
// (IO_REPARSE_TAG_DEDUP), ProjFS (IO_REPARSE_TAG_PROJFS) and container tags
// all set FILE_ATTRIBUTE_REPARSE_POINT on ordinary synced folders, so a bare
// attribute test refused every store under them. The tag is read from
// WIN32_FIND_DATAW::dwReserved0 (FindFirstFileW reports the link itself, not
// its target).
bool ReparseTagIsLink(DWORD tag) {
    return tag == IO_REPARSE_TAG_SYMLINK || tag == IO_REPARSE_TAG_MOUNT_POINT;
}

} // namespace

void SetLocalAppDataRootOverrideForTest(std::optional<std::wstring> root) {
    std::lock_guard<std::mutex> lk(g_localappdata_override_mu);
    g_localappdata_override = std::move(root);
}

std::wstring PolicyGateMutexName(const std::filesystem::path& policy_path) {
    return L"Local\\Emebala.EngineClientPolicy." + Hex16(NormalizedPathHash(policy_path));
}

bool PathChainHasReparsePoint(const std::filesystem::path& path) {
    // 270101 W1R-F07: GetFileAttributesW runs directly on every component. The
    // old std::filesystem::exists() gate FOLLOWED symlinks, so a dangling or
    // unreadable link looked like "no such file" and skipped the attribute
    // test entirely. GetFileAttributesW reports the attributes of the link
    // itself, so a dangling symlink still surfaces FILE_ATTRIBUTE_REPARSE_POINT.
    // INVALID_FILE_ATTRIBUTES means the component does not exist (or is
    // inaccessible): there is no link object at that component, so the walk
    // continues to its parent.
    std::filesystem::path cur = path;
    for (;;) {
        const DWORD attrs = ::GetFileAttributesW(cur.c_str());
        if (attrs != INVALID_FILE_ATTRIBUTES &&
            (attrs & FILE_ATTRIBUTE_REPARSE_POINT) != 0) {
            WIN32_FIND_DATAW fd = {};
            const HANDLE h = ::FindFirstFileW(cur.c_str(), &fd);
            if (h == INVALID_HANDLE_VALUE) {
                return true; // reparse component whose tag cannot be read: fail closed
            }
            const DWORD tag = fd.dwReserved0;
            ::FindClose(h);
            if (ReparseTagIsLink(tag)) {
                return true; // symlink or junction / volume mount point
            }
            // Non-link reparse tag (cloud, dedup, projfs, ...): accepted.
        }
        if (!cur.has_parent_path() || cur.parent_path() == cur) break;
        cur = cur.parent_path();
    }
    return false;
}

bool WriteFileAtomic(const std::filesystem::path& target, std::string_view content) {
    try {
        if (target.has_parent_path()) {
            std::error_code ec;
            std::filesystem::create_directories(target.parent_path(), ec);
            if (ec) return false;
        }

        // R1-18 (security review F-2): the temp name is pid + a process counter
        // + a SplitMix64 nonce, so it cannot be predicted and pre-planted, and
        // it is created with CREATE_NEW so a name that already exists (a stale
        // leftover or a plant) is REFUSED rather than truncated/reopened.
        // FILE_FLAG_OPEN_REPARSE_POINT closes the second half of the F-2 vector:
        // if a same-user attacker did manage to plant a symlink under a racing
        // name, the open yields the link itself (and CREATE_NEW would have
        // failed anyway) instead of following it, so content can never land on
        // the link target.
        std::filesystem::path tmp_path = target;
        static std::atomic<unsigned long long> tmp_seq{0};
        tmp_path += L".tmp." + std::to_wstring(::GetCurrentProcessId()) + L"." +
                    std::to_wstring(tmp_seq.fetch_add(1, std::memory_order_relaxed)) + L"." +
                    Hex16(NextTempNonce());

        // Every failure path below deletes the temp (security review F-3): the
        // shared Common store must never accumulate orphans from a locked or
        // read-only target. Disarmed only once the rename owns the file.
        struct TempFileGuard {
            const std::filesystem::path& p;
            bool armed = true;
            ~TempFileGuard() {
                if (armed) {
                    std::error_code e;
                    std::filesystem::remove(p, e);
                }
            }
        } temp_guard{tmp_path};

        {
            HANDLE h = ::CreateFileW(tmp_path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW,
                                     FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT,
                                     nullptr);
            if (h == INVALID_HANDLE_VALUE) {
                DIAG_F("CLIENTPOLICYSYNC/012: policy sync temp create refused (winerr=%lu)\n",
                       ::GetLastError());
                return false;
            }
            bool ok = true;
            std::size_t written_total = 0;
            while (written_total < content.size()) {
                const std::size_t remaining = content.size() - written_total;
                const DWORD chunk = static_cast<DWORD>(
                    remaining > 0x40000000ull ? 0x40000000ull : remaining);
                DWORD written = 0;
                if (!::WriteFile(h, content.data() + written_total, chunk, &written, nullptr) ||
                    written != chunk) {
                    ok = false;
                    break;
                }
                written_total += written;
            }
            if (ok) ok = ::FlushFileBuffers(h) != FALSE;
            ::CloseHandle(h);
            if (!ok) {
                DIAG_F("CLIENTPOLICYSYNC/013: policy sync temp write failed (winerr=%lu)\n",
                       ::GetLastError());
                return false;
            }
        }

        // R1-18 residual (documented, bounded): the chain is re-checked here,
        // as close to the move as the API allows. A plant racing between this
        // check and MoveFileExW is still possible; it stays a same-user
        // primitive inside a directory the attacker can already write, which is
        // why the guard is defence-in-depth rather than a boundary. The
        // CREATE_NEW temp open above removes the stronger (predictable-name)
        // half of that window.
        if (PathChainHasReparsePoint(target)) {
            DIAG_F("CLIENTPOLICYSYNC/014: policy sync aborted (reparse point appeared in store "
                   "chain before the move)\n");
            return false;
        }

        // Atomic swap (Backend P2-6 backoff retry: OneDrive sync / AV scan /
        // editor-held files are transient sharing violations, not data loss).
        for (int attempt = 0; attempt < 3; ++attempt) {
            if (::MoveFileExW(tmp_path.c_str(), target.c_str(),
                              MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
                temp_guard.armed = false; // the target now owns the bytes
                return true;
            }
            const DWORD err = ::GetLastError();
            if (err != ERROR_SHARING_VIOLATION && err != ERROR_LOCK_VIOLATION &&
                err != ERROR_ACCESS_DENIED) {
                break;
            }
            ::Sleep(static_cast<DWORD>(100 * (attempt + 1))); // 100, 200 ms
        }

        std::error_code ec;
        std::filesystem::rename(tmp_path, target, ec);
        const bool renamed = !ec;
        if (renamed) temp_guard.armed = false;
        return renamed;
    } catch (...) {
        return false;
    }
}

// ---- R2-06: post-write verification (see the header contract) -------------

PostWriteVerify VerifySamplingPersisted(const std::filesystem::path& policy_path,
                                        const SamplingSyncInput& input) {
    // Claim a clobber only with POSITIVE evidence (header rules): a re-read
    // that cannot be observed (read error, over-cap) is Unverifiable, never a
    // clobber; anything readable that is provably not the document just
    // written (missing, unparseable, structurally deviating at an authority
    // point, or a managed key absent/duplicated/value-divergent) is Clobbered.
    try {
        std::string doc_text;
        const auto read_outcome = ReadPolicyDocumentCapped(policy_path, doc_text);
        if (read_outcome == PolicyReadOutcome::ReadError ||
            read_outcome == PolicyReadOutcome::TooLarge) {
            return PostWriteVerify::Unverifiable;
        }
        if (read_outcome == PolicyReadOutcome::Missing) {
            // The document this writer just landed atomically is GONE: its
            // disappearance is positive evidence the write did not survive.
            return PostWriteVerify::Clobbered;
        }
        const std::string_view doc = engine_host_json::SkipUtf8Bom(doc_text);
        JsonPairs root;
        if (!enginehost::JsonParseObject(doc, root)) return PostWriteVerify::Clobbered;
        // Authority structure: every level this writer emits must still be
        // present exactly once (a duplicated or missing authority key is
        // foreign, because this writer's own document is strict there).
        // schema_version rides the same rule: the emitted document is always
        // v1, so a re-read that is not a v1 document is not the one written.
        if (CountKey(root, "schema_version") != 1) return PostWriteVerify::Clobbered;
        int schema = 0;
        if (!engine_host_json::GetInt(root, "schema_version", schema) ||
            schema != kSchemaVersion) {
            return PostWriteVerify::Clobbered;
        }
        if (CountKey(root, "clients") != 1) return PostWriteVerify::Clobbered;
        const JsonValue* clients_field = enginehost::detail::FindField(root, "clients");
        if (!clients_field || clients_field->is_string || clients_field->text.empty() ||
            clients_field->text.front() != '{') {
            return PostWriteVerify::Clobbered;
        }
        JsonPairs clients;
        if (!enginehost::JsonParseObject(clients_field->text, clients)) {
            return PostWriteVerify::Clobbered;
        }
        if (CountKey(clients, kChatClientId) != 1) return PostWriteVerify::Clobbered;
        const JsonValue* chat_section = enginehost::detail::FindField(clients, kChatClientId);
        if (!chat_section || chat_section->is_string || chat_section->text.empty() ||
            chat_section->text.front() != '{') {
            return PostWriteVerify::Clobbered;
        }
        JsonPairs section;
        if (!enginehost::JsonParseObject(chat_section->text, section)) {
            return PostWriteVerify::Clobbered;
        }
        if (CountKey(section, "sampling") != 1) return PostWriteVerify::Clobbered;
        const JsonValue* sampling_field = enginehost::detail::FindField(section, "sampling");
        if (!sampling_field || sampling_field->is_string || sampling_field->text.empty() ||
            sampling_field->text.front() != '{') {
            return PostWriteVerify::Clobbered;
        }
        JsonPairs sampling;
        if (!enginehost::JsonParseObject(sampling_field->text, sampling)) {
            return PostWriteVerify::Clobbered;
        }
        // The managed quad: exactly once each, engine-resolver-equal to the
        // requested values (the same comparison the value-equality no-op uses).
        for (const std::string_view mk : kManagedSamplingKeys) {
            const std::size_t copies = CountKey(sampling, mk);
            const JsonValue* v =
                copies == 1 ? enginehost::detail::FindField(sampling, mk) : nullptr;
            if (!v) return PostWriteVerify::Clobbered;
            if (mk == "top_k") {
                if (!RawEqualsInt(*v, input.top_k)) return PostWriteVerify::Clobbered;
            } else if (mk == "temperature") {
                if (!RawEqualsDouble(*v, input.temperature)) return PostWriteVerify::Clobbered;
            } else if (mk == "top_p") {
                if (!RawEqualsDouble(*v, input.top_p)) return PostWriteVerify::Clobbered;
            } else {
                if (!RawEqualsDouble(*v, input.rep_pen)) return PostWriteVerify::Clobbered;
            }
        }
        return PostWriteVerify::Persisted;
    } catch (...) {
        return PostWriteVerify::Unverifiable;
    }
}

namespace {

// R2-09: the real body lives here so the public entry below can enforce the
// documented "Never throws" contract with one try/catch around the whole
// read-merge-write-verify sequence.
SyncResult SyncChatSamplingImpl(const std::filesystem::path& policy_path,
                                const SamplingSyncInput& input) {
    SyncResult result;
    result.path = policy_path;

    if (!InputValid(input)) {
        result.status = SyncStatus::InvalidInput;
        DIAG_F("CLIENTPOLICYSYNC/001: sampling sync rejected (invalid input ranges)\n");
        return result;
    }

    // R1-17 (security review F-1): the document is family-shared — Listener and
    // Reader merge their own sections into the SAME file. Everything from the
    // reparse check through the atomic move (and the R2-06 post-write
    // verification) runs under the per-file named mutex; a sibling writer in
    // another process that ACQUIRES THIS GATE can no longer land its update
    // between our read and our move (the lost-update window). Writers that do
    // NOT take the gate (family siblings, another logon session) are not
    // serialised by it — that residual is handled by the post-write
    // verification below and documented in the header (R2-06). Acquisition
    // failure or a full kPolicyGateTotalWaitMs budget FAILS CLOSED: skipping
    // the sync leaves the user's bytes intact, writing without the gate is
    // exactly the corruption the gate exists to prevent. Abandoned mutexes are
    // acquirable and re-validation happens inside the gate, so a crashed
    // writer self-heals on the next sync.
    const PolicyGate gate(policy_path);
    if (!gate.acquired()) {
        result.status = SyncStatus::IoError;
        DIAG_F("CLIENTPOLICYSYNC/015: sampling sync fail-closed (policy gate unavailable: %s)\n",
               gate.FailureReason());
        return result;
    }

    // Reparse safety: never create or replace through a planted junction /
    // symlink anywhere in the existing chain (setup.iss R2-1 convention).
    if (PathChainHasReparsePoint(policy_path)) {
        result.status = SyncStatus::ReparseRefused;
        DIAG_F("CLIENTPOLICYSYNC/002: sampling sync refused (reparse point in store chain)\n");
        return result;
    }

    // ---- read the existing document (absent -> create; R2-09: 1 MiB cap) ---
    std::string doc_text;
    const auto read_outcome = ReadPolicyDocumentCapped(policy_path, doc_text);
    if (read_outcome == PolicyReadOutcome::ReadError) {
        result.status = SyncStatus::IoError;
        DIAG_F("CLIENTPOLICYSYNC/003: sampling sync failed (existing path unreadable)\n");
        return result;
    }
    if (read_outcome == PolicyReadOutcome::TooLarge) {
        // R2-09: fail closed on an oversized document (planted, corrupted or
        // gate-less-grown). The bounded reader already refused to hold more
        // than the cap, and nothing is written.
        result.status = SyncStatus::DocumentTooLarge;
        DIAG_F("CLIENTPOLICYSYNC/023: sampling sync fail-closed (policy document exceeds "
               "the 1 MiB read cap; bytes untouched)\n");
        return result;
    }

    std::string new_doc;
    if (read_outcome == PolicyReadOutcome::Missing) {
        // Create-if-absent (installer seeding semantics): the smallest valid
        // v1 document carrying only the chat section.
        new_doc = "{\n  \"schema_version\": 1,\n  \"clients\": {\n    ";
        AppendEscapedJsonString(new_doc, kChatClientId);
        new_doc += ": {\n      \"sampling\": ";
        AppendSamplingBody(new_doc, input);
        new_doc += "\n    }\n  }\n}\n";
        result.status = SyncStatus::Created;
    } else {
        // ---- merge into the existing document (fail-closed) -----------------
        const std::string_view doc = engine_host_json::SkipUtf8Bom(doc_text);
        JsonPairs root;
        if (!enginehost::JsonParseObject(doc, root)) {
            result.status = SyncStatus::MalformedDocument;
            DIAG_F("CLIENTPOLICYSYNC/004: sampling sync fail-closed (document unparseable)\n");
            return result;
        }
        // R1-17 (security review F-1, second half): a duplicated key this
        // writer has to rebuild is an ambiguous document — FindField resolves
        // the FIRST copy while the pre-fix rebuild loop dropped EVERY copy,
        // silently deleting a sibling app's policy. Refuse instead. Only
        // authority-bearing keys are counted; duplicated ids the writer merely
        // passes through (two sibling ids, unknown root keys) survive as
        // emitted duplicates, so a merge never destroys content it does not
        // own.
        const std::size_t clients_copies = CountKey(root, "clients");
        if (clients_copies > 1) {
            result.status = SyncStatus::MalformedDocument;
            DIAG_F("CLIENTPOLICYSYNC/016: sampling sync fail-closed (duplicate clients keys "
                   "= %u; ambiguous sections refused)\n",
                   static_cast<unsigned>(clients_copies));
            return result;
        }
        const std::size_t schema_copies = CountKey(root, "schema_version");
        if (schema_copies > 1) {
            result.status = SyncStatus::MalformedDocument;
            DIAG_F("CLIENTPOLICYSYNC/017: sampling sync fail-closed (duplicate schema_version "
                   "keys = %u)\n",
                   static_cast<unsigned>(schema_copies));
            return result;
        }
        int schema = 0;
        if (!engine_host_json::GetInt(root, "schema_version", schema) ||
            schema != kSchemaVersion) {
            result.status = SyncStatus::MalformedDocument;
            DIAG_F("CLIENTPOLICYSYNC/005: sampling sync fail-closed (schema_version "
                   "missing or unsupported)\n");
            return result;
        }

        // Root keys: everything except `clients` re-emitted verbatim.
        std::string root_members;
        {
            JsonPairs root_pairs = root;
            bool first = true;
            for (const auto& [key, value] : root_pairs) {
                if (key == "clients") continue;
                AppendKeyValue(root_members, key, value, first);
            }
        }

        // `clients`: required object. ABSENT -> additive create (only possible
        // content is the chat section, so nothing can be clobbered). PRESENT
        // but wrong-typed or unparseable -> fail closed, bytes untouched.
        const JsonValue* clients_field =
            clients_copies == 1 ? enginehost::detail::FindField(root, "clients") : nullptr;
        if (clients_field &&
            (clients_field->is_string || clients_field->text.empty() ||
             clients_field->text.front() != '{')) {
            result.status = SyncStatus::MalformedDocument;
            DIAG_F("CLIENTPOLICYSYNC/006: sampling sync fail-closed (clients "
                   "missing or wrong-typed)\n");
            return result;
        }
        std::string clients_raw;
        std::string clients_members;
        const bool clients_existed = clients_field != nullptr;
        JsonPairs clients;
        if (clients_existed) {
            clients_raw = clients_field->text;
            if (!enginehost::JsonParseObject(clients_raw, clients)) {
                result.status = SyncStatus::MalformedDocument;
                DIAG_F("CLIENTPOLICYSYNC/006b: sampling sync fail-closed (clients "
                       "object unparseable)\n");
                return result;
            }
        }

        // Locate the chat section; rebuild every OTHER section byte-identical.
        const std::size_t chat_copies = CountKey(clients, kChatClientId);
        if (chat_copies > 1) {
            result.status = SyncStatus::MalformedSection;
            DIAG_F("CLIENTPOLICYSYNC/018: sampling sync fail-closed (duplicate chat client "
                   "sections = %u)\n",
                   static_cast<unsigned>(chat_copies));
            return result;
        }
        const JsonValue* chat_section = nullptr;
        bool first = true;
        for (const auto& [key, value] : clients) {
            if (key == kChatClientId) {
                chat_section = &value;
                continue; // replaced below
            }
            AppendKeyValue(clients_members, key, value, first);
        }

        // The chat section itself: must be an object; unknown fields preserved.
        std::string chat_members;
        if (chat_section) {
            if (chat_section->is_string || chat_section->text.empty() ||
                chat_section->text.front() != '{') {
                result.status = SyncStatus::MalformedSection;
                DIAG_F("CLIENTPOLICYSYNC/007: sampling sync fail-closed (chat section "
                       "not an object)\n");
                return result;
            }
            JsonPairs section;
            if (!enginehost::JsonParseObject(chat_section->text, section)) {
                result.status = SyncStatus::MalformedSection;
                DIAG_F("CLIENTPOLICYSYNC/008: sampling sync fail-closed (chat section "
                       "unparseable)\n");
                return result;
            }
            const std::size_t sampling_copies = CountKey(section, "sampling");
            if (sampling_copies > 1) {
                result.status = SyncStatus::MalformedSection;
                DIAG_F("CLIENTPOLICYSYNC/019: sampling sync fail-closed (duplicate sampling "
                       "keys = %zu)\n",
                       sampling_copies);
                return result;
            }

            // ---- R1-06 / R1-15: value-equality no-op -----------------------
            // The section already carries all four managed keys, exactly once
            // each, with EXACTLY the requested effective values (compared the
            // way the engine resolver reads them). A merge would rewrite the
            // whole document in canonical spelling — the startup sync would
            // then stomp the installer's pretty formatting / a hand-authored
            // file's style on every launch while changing nothing of substance.
            // Skip the write entirely: bytes, mtime and formatting survive.
            if (sampling_copies == 1) {
                const JsonValue* sampling_field =
                    enginehost::detail::FindField(section, "sampling");
                bool eligible = sampling_field && !sampling_field->is_string &&
                                !sampling_field->text.empty() &&
                                sampling_field->text.front() == '{';
                JsonPairs sampling_pairs;
                if (eligible) eligible = enginehost::JsonParseObject(sampling_field->text,
                                                                     sampling_pairs);
                if (eligible) {
                    bool equals = true;
                    for (const std::string_view mk : kManagedSamplingKeys) {
                        const std::size_t copies = CountKey(sampling_pairs, mk);
                        const JsonValue* v =
                            copies == 1 ? enginehost::detail::FindField(sampling_pairs, mk)
                                        : nullptr;
                        if (!v) {
                            equals = false; // absent or duplicated -> rewrite path
                            break;
                        }
                        if (mk == "top_k") {
                            equals = equals && RawEqualsInt(*v, input.top_k);
                        } else if (mk == "temperature") {
                            equals = equals && RawEqualsDouble(*v, input.temperature);
                        } else if (mk == "top_p") {
                            equals = equals && RawEqualsDouble(*v, input.top_p);
                        } else {
                            equals = equals && RawEqualsDouble(*v, input.rep_pen);
                        }
                    }
                    if (equals) {
                        result.status = SyncStatus::Ok;
                        result.unchanged = true;
                        DIAG_F("CLIENTPOLICYSYNC/020: sampling sync no-op (effective values "
                               "already equal; file and formatting untouched)\n");
                        return result;
                    }
                }
            }

            bool section_first = true;
            bool sampling_replaced = false;
            for (const auto& [key, value] : section) {
                if (key == "sampling") {
                    // Existing sampling: must be an object; the four managed
                    // keys are rewritten in canonical order (R1-21: they are
                    // emitted FIRST, unknown keys after them — a pre-existing
                    // managed key does NOT keep its source position), and
                    // duplicate managed keys inside it are refused below.
                    if (value.is_string || value.text.empty() || value.text.front() != '{') {
                        result.status = SyncStatus::MalformedSection;
                        DIAG_F("CLIENTPOLICYSYNC/009: sampling sync fail-closed "
                               "(sampling value not an object)\n");
                        return result;
                    }
                    JsonPairs sampling;
                    if (!enginehost::JsonParseObject(value.text, sampling)) {
                        result.status = SyncStatus::MalformedSection;
                        DIAG_F("CLIENTPOLICYSYNC/010: sampling sync fail-closed "
                               "(sampling object unparseable)\n");
                        return result;
                    }
                    for (const std::string_view mk : kManagedSamplingKeys) {
                        if (CountKey(sampling, mk) > 1) {
                            result.status = SyncStatus::MalformedSection;
                            DIAG_F("CLIENTPOLICYSYNC/021: sampling sync fail-closed (duplicate "
                                   "managed sampling key)\n");
                            return result;
                        }
                    }
                    if (!section_first) chat_members += ", ";
                    section_first = false;
                    AppendEscapedJsonString(chat_members, "sampling");
                    chat_members += ": { ";
                    {
                        std::string body;
                        body += "\"temperature\": ";
                        AppendDouble(body, static_cast<double>(input.temperature));
                        body += ", \"top_p\": ";
                        AppendDouble(body, static_cast<double>(input.top_p));
                        body += ", \"top_k\": ";
                        body += std::to_string(input.top_k);
                        body += ", \"rep_pen\": ";
                        AppendDouble(body, static_cast<double>(input.rep_pen));
                        chat_members += body;
                    }
                    bool sampling_first = false; // managed keys already emitted
                    for (const auto& [skey, sval] : sampling) {
                        if (skey == "temperature" || skey == "top_p" || skey == "top_k" ||
                            skey == "rep_pen") {
                            continue;
                        }
                        // AppendKeyValue prepends ", " itself (first == false).
                        AppendKeyValue(chat_members, skey, sval, sampling_first);
                    }
                    chat_members += " }";
                    sampling_replaced = true;
                    continue;
                }
                AppendKeyValue(chat_members, key, value, section_first);
            }
            if (!sampling_replaced) {
                // No sampling key yet: append it after the preserved fields.
                std::string sampling_body;
                AppendSamplingBody(sampling_body, input);
                if (!section_first) chat_members += ", ";
                AppendEscapedJsonString(chat_members, "sampling");
                chat_members += ": ";
                chat_members += sampling_body;
            }
            if (chat_members.empty()) {
                chat_members = "{ }";
            } else {
                chat_members = "{ " + chat_members + " }";
            }
        } else {
            AppendSamplingBody(chat_members, input);
            const std::string wrapped = "{ \"sampling\": " + chat_members + " }";
            chat_members = wrapped;
        }

        // Assemble the merged clients object and the merged root document.
        std::string new_clients = "{ ";
        if (!clients_members.empty()) {
            new_clients += clients_members;
            new_clients += ", ";
        }
        AppendEscapedJsonString(new_clients, kChatClientId);
        new_clients += ": ";
        new_clients += chat_members;
        new_clients += " }";

        new_doc = "{ ";
        if (!root_members.empty()) {
            new_doc += root_members;
            new_doc += ", ";
        }
        new_doc += "\"clients\": ";
        new_doc += new_clients;
        new_doc += " }\n";
        result.status = SyncStatus::Ok;
    }

    // R2-11: the cap governs the MERGED OUTPUT, not only the read. The reader
    // accepts a document of exactly kPolicyMaxDocumentBytes (the bound is
    // inclusive), and the canonical re-emission GROWS the text (shortest
    // round-trip spellings of the widened floats, e.g. 0.3 ->
    // 0.30000001192092896, the "{ " " }" object padding and the trailing
    // newline), so a rewriting merge of a near-cap document can build an
    // output OVER the cap. Writing it would leave a store the NEXT sync's own
    // read refuses (a permanent DocumentTooLarge wedge for the user's
    // sampling applies, repaired only out-of-band), and this sync's
    // post-write verification could not even re-read it (Unverifiable).
    // Refusing HERE keeps the invariant whole: a document this writer lands is
    // always within the cap it reads, the user's bytes stay untouched, and a
    // later sync of the same (still readable, exactly-cap) document still
    // no-ops or rewrites within budget.
    if (new_doc.size() > kPolicyMaxDocumentBytes) {
        result.status = SyncStatus::DocumentTooLarge;
        DIAG_F("CLIENTPOLICYSYNC/027: sampling sync fail-closed (merged output would exceed "
               "the 1 MiB cap; bytes untouched)\n");
        return result;
    }

    if (!WriteFileAtomic(policy_path, new_doc)) {
        result.status = SyncStatus::IoError;
        DIAG_F("CLIENTPOLICYSYNC/011: sampling sync failed (atomic write)\n");
        return result;
    }

    // R2-06: post-write verification, still INSIDE the gate. A gate-less
    // writer (family sibling, other logon session) can still replace the
    // document between our move and this re-read; a proven loss of the
    // managed sampling keys fails closed so the caller never reports a
    // "settings applied" that is not in effect. A sibling update that
    // preserves the managed values is NOT a clobber (no false positives),
    // and a re-read that cannot be observed leaves the write standing,
    // unverified.
    const PostWriteVerify verify = VerifySamplingPersisted(policy_path, input);
    if (verify == PostWriteVerify::Clobbered) {
        result.status = SyncStatus::PostWriteClobber;
        DIAG_F("CLIENTPOLICYSYNC/024: post-write verification detected a clobber of the "
               "managed sampling keys (a gate-less writer raced the move)\n");
        return result;
    }
    result.post_write_verified = (verify == PostWriteVerify::Persisted);
    if (!result.post_write_verified) {
        DIAG_F("CLIENTPOLICYSYNC/025: post-write verification unavailable (store not "
               "observable); the write stands unverified\n");
    }
    return result;
}

} // namespace

SyncResult SyncChatSampling(const std::filesystem::path& policy_path,
                            const SamplingSyncInput& input) {
    // R2-09 exception safety: the documented "Never throws" contract is
    // enforced here — an allocation failure (std::bad_alloc) or any other
    // escape from the read/merge/build/verify path maps to IoError
    // fail-closed instead of propagating into the startup or hub-apply
    // caller.
    try {
        return SyncChatSamplingImpl(policy_path, input);
    } catch (...) {
        SyncResult result;
        result.path = policy_path;
        result.status = SyncStatus::IoError;
        DIAG_F("CLIENTPOLICYSYNC/026: sampling sync fail-closed (unexpected exception)\n");
        return result;
    }
}

SyncResult SyncChatSamplingToDefaultStore(const SamplingSyncInput& input) {
    // R1-16: the default store is LocalAppData-scoped. 270101 W1R-DRIFT08: the
    // root resolves through SHGetKnownFolderPath(FOLDERID_LocalAppData) first,
    // with the LOCALAPPDATA environment variable as the fallback when that
    // known-folder call fails (ResolveLocalAppDataRoot above). When the root is
    // absent, empty, whitespace-only or not fully qualified, there IS no
    // family-shared store this writer may touch — it fails closed to IoError
    // WITHOUT any filesystem access. The pre-fix literal
    // "%LOCALAPPDATA%\Emebala\Common\engine_client_policy.json" fallback was a
    // relative path std::filesystem happily rooted under the process CWD: it
    // created a directory literally named "%LOCALAPPDATA", wrote a policy the
    // engine host never reads there, and left the real store untouched while
    // reporting Ok/Created.
    SyncResult result;
    // 270101 W1R-DRIFT08: known folder first, LOCALAPPDATA env only as the
    // fallback when the known-folder call fails (see ResolveLocalAppDataRoot).
    const std::wstring root = ResolveLocalAppDataRoot();
    bool whitespace_only = !root.empty();
    for (const wchar_t ch : root) {
        if (ch != L' ' && !(ch >= 0x09 && ch <= 0x0D)) {
            whitespace_only = false;
            break;
        }
    }
    // is_absolute() on Windows requires both a root name and a root directory
    // (drive-rooted or UNC), so a bare "foo\bar", a stray " ", or the literal
    // "%LOCALAPPDATA%" spelling never resolves to a store under the CWD.
    const std::filesystem::path resolved{root};
    const bool usable = !root.empty() && !whitespace_only && resolved.is_absolute();
    if (!usable) {
        result.path = resolved;
        result.status = SyncStatus::IoError;
        DIAG_F("CLIENTPOLICYSYNC/022: sampling sync fail-closed (LOCALAPPDATA absent or not an "
               "absolute path; no store resolved)\n");
        return result;
    }
    result = SyncChatSampling(resolved / L"Emebala" / L"Common" / L"engine_client_policy.json",
                              input);
    return result;
}

} // namespace engine_client_policy_sync
} // namespace emebalachat
