#include "win32_input.hpp"
#include "diag_logger.hpp"
#include "unicode_utils.hpp"

#include <atomic>
#include <chrono>
#include <condition_variable> // 261231_P1 (FIX-002): bounded clipboard-backup wait
#include <cstdio>
#include <cwctype>
#include <imm.h> // ImmGetContext/ImmGetCompositionStringW (imm32.lib already linked)
#include <memory> // 261231_P1 (FIX-002): shared helper/waiter state
#include <mutex>
#include <shellapi.h> // 261229 W6: DragQueryFileW for the CF_HDROP explain capture
#include <thread>
#include <unordered_map>
#include <windows.h>
#include <objbase.h>  // 261229_0003 B: CreateStreamOnHGlobal (in-memory PNG encode sink)
#include <uiautomation.h> // 261230: IUIAutomation element query for small-drag image expansion
#include <wincodec.h> // 261229_0003 B: WIC decode/scale/encode for the clipboard image leg
#include <wrl/client.h> // 261229_0003 B: Microsoft::WRL::ComPtr (tutorial_window idiom)

namespace emebalachat {

// 261231_P1 (FIX-001): upper bound on a CF_UNICODETEXT block's byte size
// (GlobalSize result) before the reader is allowed to lock/scan/assign it.
// GlobalSize is clipboard-owner controlled: a pathological block can report a
// multi-gigabyte size while the NUL-scan length (<= sz / sizeof(wchar_t)) still
// reaches a huge std::wstring::assign -> std::bad_alloc / std::length_error
// unwinding the worker thread. 64 MiB comfortably covers any real text
// clipboard payload; anything larger is refused with the reader's established
// false/untouched-out contract.
const SIZE_T kClipboardTextReadCapBytes = 64u * 1024u * 1024u; // 64 MiB

// 261231_P1 (FIX-001): pure size-cap predicate - ONE definition shared by the
// clipboard text reader below and the unit tests (boundary values pinned).
bool ClipboardTextSizeWithinReadCap(SIZE_T byte_size) {
    return byte_size != 0 && byte_size <= kClipboardTextReadCapBytes;
}

namespace {

inline INPUT CreateKeyInput(WORD vk, bool is_up, DWORD extra_info = EXTRA_INFO_MARKER) {
    INPUT input = {};
    input.type = INPUT_KEYBOARD;
    input.ki.wVk = vk;
    input.ki.wScan = static_cast<WORD>(::MapVirtualKeyW(vk, MAPVK_VK_TO_VSC));
    input.ki.dwFlags = is_up ? KEYEVENTF_KEYUP : 0;
    switch (vk) {
        case VK_HOME:
        case VK_END:
        case VK_PRIOR:
        case VK_NEXT:
        case VK_LEFT:
        case VK_UP:
        case VK_RIGHT:
        case VK_DOWN:
        case VK_INSERT:
        case VK_DELETE:
        case VK_RCONTROL:
        case VK_RMENU:
            input.ki.dwFlags |= KEYEVENTF_EXTENDEDKEY;
            break;
    }
    input.ki.time = 0;
    input.ki.dwExtraInfo = extra_info;
    return input;
}

// REQ-R13 (audit §5 latent item 1): OpenClipboard contention with another
// process holding the clipboard. Bounded exponential backoff: up to
// kClipboardOpenMaxAttempts tries with 5/10/20/40 ms sleeps (75 ms total,
// inside the ~100 ms budget) - replaces the old fixed-5 ms retry spin. The
// caller-supplied timeout_ms stays a hard wall-clock cap so tight budgets win.
bool OpenClipboardWithRetry(HWND hwnd, DWORD timeout_ms = 100) {
    const auto start = std::chrono::steady_clock::now();
    for (int attempt = 1; attempt <= kClipboardOpenMaxAttempts; ++attempt) {
        if (::OpenClipboard(hwnd)) {
            return true;
        }
        const DWORD backoff = ClipboardOpenBackoffDelayMs(attempt);
        if (backoff == 0) {
            break; // final scheduled attempt failed
        }
        const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now() - start
        ).count();
        if (static_cast<DWORD>(elapsed) >= timeout_ms) {
            break;
        }
        ::Sleep(backoff);
    }
    return false;
}

// R6 Phase 3 (audit item 5): RAII clipboard scope. The audit confirmed every
// OpenClipboard/CloseClipboard pair below is already balanced on ALL normal
// and failure branches (no early return between open and close). The residual
// gap is exception safety: BackupClipboard allocates std::vector/std::wstring
// while the clipboard is OPEN, and a throw (std::bad_alloc on a huge format
// blob) would unwind past the explicit CloseClipboard - a clipboard left open
// for this process wedges it for EVERY other process on the desktop until we
// exit. Scoping the close in a destructor removes that entire class. Behavior
// on the non-throwing path is identical (CloseClipboard ran exactly once
// before; it still runs exactly once now).
class ScopedClipboard {
public:
    explicit ScopedClipboard(HWND owner, DWORD timeout_ms = 100)
        : opened_(OpenClipboardWithRetry(owner, timeout_ms)) {}
    ~ScopedClipboard() {
        if (opened_) {
            ::CloseClipboard();
        }
    }
    ScopedClipboard(const ScopedClipboard&) = delete;
    ScopedClipboard& operator=(const ScopedClipboard&) = delete;
    explicit operator bool() const { return opened_; }

    // R1-6 (261029_0001): close EARLY. GetClipboardSequenceNumber() read while
    // we still own the open clipboard under-reports the write by the number of
    // not-yet-committed SetClipboardData calls (measured on this build: exactly
    // +3 for SetClipboardText's three exclusion formats; the increments apply at
    // CloseClipboard). Every sequence sample the own-write guard records must be
    // the post-close value, otherwise a later restore mistakes its own write for
    // somebody else's and skips (translated text left on the clipboard).
    void Close() {
        if (opened_) {
            ::CloseClipboard();
            opened_ = false;
        }
    }

private:
    bool opened_;
};

// REQ-R04 driver clock: milliseconds in the same epoch ClipboardCopyWatcher
// expects (steady_clock, monotonic, unaffected by wall-clock adjustments).
uint64_t SteadyNowMs() {
    return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now().time_since_epoch()
    ).count());
}

// W1 (session 260910_0007): shared clipboard/input hygiene helpers. Defined in
// this anonymous namespace so the public API of win32_input.hpp stays unchanged.
//
// W1/A4 (session 260910_0007): shared Ctrl+key chord primitive. Field-by-field
// identical to the three 4-element INPUT arrays this replaces (SelectAll 'A',
// CopySelection 'C', PasteSelection 'V'): modifier down, key down, key up,
// modifier up - every event carries EXTRA_INFO_MARKER, and CreateKeyInput
// supplies the same MapVirtualKeyW scan code + KEYEVENTF_EXTENDEDKEY handling
// as before. Return contract preserved: true only when all 4 events were
// injected (SendInput(4) == 4) - CopySelectionWithSequenceWait branches on it.
// NOTE: worker.cpp ReleaseSelectionOnce is a DIFFERENT 2-input raw primitive
// (no modifier, no CreateKeyInput) and intentionally stays outside this helper.
bool SendModifiedKey(WORD mod, WORD key) {
    // Input P2-2 (v0.10.5): release EVERY physically held modifier BEFORE the
    // chord. Without this a Win key held across the injection (or stuck down
    // by the old suppress_win_keyup_ bug) upgrades the synthetic chord:
    // Ctrl+C -> Win+Ctrl+C (Color Filters), Ctrl+V -> Win+Ctrl+V (Sound
    // flyout), Ctrl+A likewise. Same discipline as SendEnterKey's W1/A5 batch:
    // sample all async states first, ONE SendInput, EXTRA_INFO_MARKER on every
    // event, and the release result stays ignored exactly like the Enter path
    // (only the 4-event chord below reports success).
    const WORD held_mods[] = {
        VK_LSHIFT, VK_RSHIFT, VK_SHIFT,
        VK_LCONTROL, VK_RCONTROL, VK_CONTROL,
        VK_LMENU, VK_RMENU, VK_MENU,
        VK_LWIN, VK_RWIN
    };
    INPUT ups[sizeof(held_mods) / sizeof(held_mods[0])];
    UINT n_up = 0;
    for (WORD m : held_mods) {
        if ((::GetAsyncKeyState(m) & 0x8000) != 0) {
            ups[n_up++] = CreateKeyInput(m, true, EXTRA_INFO_MARKER);
        }
    }
    if (n_up > 0) {
        ::SendInput(n_up, ups, sizeof(INPUT));
        ::Sleep(10); // let the releases land before the chord (SendEnterKey parity)
    }

    INPUT inputs[4] = {
        CreateKeyInput(mod, false, EXTRA_INFO_MARKER),
        CreateKeyInput(key, false, EXTRA_INFO_MARKER),
        CreateKeyInput(key, true, EXTRA_INFO_MARKER),
        CreateKeyInput(mod, true, EXTRA_INFO_MARKER)
    };
    return ::SendInput(4, inputs, sizeof(INPUT)) == 4;
}

// W1/A2 (session 260910_0007): shared CF_UNICODETEXT reader. Byte-for-byte the
// sequence GetClipboardText and BackupClipboard each inlined:
// IsClipboardFormatAvailable -> GetClipboardData -> GlobalSize -> GlobalLock ->
// scan to first NUL within the block -> assign -> GlobalUnlock. The
// clipboard-owned handle is NEVER freed here (owned by the clipboard); the
// return value is false on every missing/empty/unlockable path so callers keep
// their previous conditional-assignment semantics exactly.
// PRECONDITION: the clipboard is already open (ScopedClipboard at both sites).
bool ReadClipboardUnicodeText(std::wstring& out) {
    if (!::IsClipboardFormatAvailable(CF_UNICODETEXT)) {
        return false;
    }
    HANDLE hData = ::GetClipboardData(CF_UNICODETEXT);
    if (!hData) {
        return false;
    }
    SIZE_T sz = ::GlobalSize(hData);
    if (sz == 0) {
        return false; // original order: size probed BEFORE locking (no lock/unlock churn)
    }
    // 261231_P1 (FIX-001): cap BEFORE the lock/NUL-scan/assign below. The
    // pre-fix reader had NO upper bound on the owner-controlled GlobalSize, so
    // a pathological CF_UNICODETEXT block reached out.assign(ptr, len) with a
    // length up to sz / sizeof(wchar_t) and threw bad_alloc/length_error on the
    // worker thread (which had no exception boundary -> std::terminate).
    // Over-cap blocks take the reader's normal failure contract: return false,
    // `out` untouched (callers keep their conditional-assignment semantics).
    if (!ClipboardTextSizeWithinReadCap(sz)) {
        DIAG_F("WIN32_INPUT/ReadClipboardUnicodeText/001: CF_UNICODETEXT block reports %zu bytes "
               "(cap %zu bytes); refusing to read, empty text returned\n",
               static_cast<size_t>(sz), static_cast<size_t>(kClipboardTextReadCapBytes));
        return false;
    }
    const auto* ptr = static_cast<const wchar_t*>(::GlobalLock(hData));
    if (!ptr) {
        return false;
    }
    size_t char_count = sz / sizeof(wchar_t);
    size_t len = 0;
    while (len < char_count && ptr[len] != L'\0') {
        len++;
    }
    out.assign(ptr, len);
    ::GlobalUnlock(hData);
    return true;
}

// W1/A2 (session 260910_0007): allocate a GMEM_MOVEABLE block carrying `text`
// plus its trailing NUL (the exact write pattern of SetClipboardText and the
// RestoreClipboard text fallback). Ownership: on nullptr return the handle is
// already freed internally (lock-failure path); on success the caller owns it
// until a successful SetClipboardData transfers ownership to the clipboard.
HGLOBAL AllocGlobalUnicodeText(std::wstring_view text) {
    size_t byte_len = (text.size() + 1) * sizeof(wchar_t);
    HGLOBAL hMem = ::GlobalAlloc(GMEM_MOVEABLE, byte_len);
    if (!hMem) {
        return nullptr;
    }
    void* ptr = ::GlobalLock(hMem);
    if (!ptr) {
        ::GlobalFree(hMem);
        return nullptr;
    }
    memcpy(ptr, text.data(), text.size() * sizeof(wchar_t));
    static_cast<wchar_t*>(ptr)[text.size()] = L'\0';
    ::GlobalUnlock(hMem);
    return hMem;
}

// W1/A1 (session 260910_0007): write a 4-byte DWORD payload under a registered
// clipboard format. Byte-for-byte the three inline HGLOBAL blocks this replaces
// (history/cloud privacy flags below). Failure semantics preserved:
//  - format == 0 (RegisterClipboardFormatW can fail) -> no-op guard;
//  - GlobalFree ONLY when GlobalLock or SetClipboardData fails (on success the
//    ownership transfers to the clipboard);
//  - fire-and-forget void return - all three call sites ignored outcomes before
//    and do so now.
// PRECONDITION: the clipboard is already open (no OpenClipboard inside - that
// would change the established call semantics).
void SetClipboardDword(UINT format, DWORD val) {
    if (!format) {
        return;
    }
    HGLOBAL hFlag = ::GlobalAlloc(GMEM_MOVEABLE, sizeof(DWORD));
    if (!hFlag) {
        return;
    }
    void* p = ::GlobalLock(hFlag);
    if (!p) {
        ::GlobalFree(hFlag);
        return;
    }
    *static_cast<DWORD*>(p) = val;
    ::GlobalUnlock(hFlag);
    if (!::SetClipboardData(format, hFlag)) {
        ::GlobalFree(hFlag);
    }
}

// L2 fix: build the per-process synthetic-input sentinel.
//
// The old value was the compile-time constant 0x1337BEEF, which any local
// process could hardcode in SendInput dwExtraInfo to make our keyboard and
// mouse hooks silently ignore its events (bypass of text interception).
// The replacement is randomized per process from entropy that an external
// process cannot read: the high-resolution performance counter value and the
// ASLR-randomized address of a stack variable, mixed with the usual cheap
// identifiers through a splitmix64 finalizer.
//
// Deliberately dependency-free (no bcrypt.lib / advapi32 additions). This is
// an anti-spoofing hint, not a cryptographic secret; see the header note.
DWORD MakeSyntheticMarker() {
    auto splitmix64 = [](uint64_t x) {
        x += 0x9E3779B97F4A7C15ULL;
        x = (x ^ (x >> 30)) * 0xBF58476D1CE4E5B9ULL;
        x = (x ^ (x >> 27)) * 0x94D049BB133111EBULL;
        return x ^ (x >> 31);
    };

    LARGE_INTEGER qpc = {};
    ::QueryPerformanceCounter(&qpc);
    volatile int stack_probe = 0;

    uint64_t seed = static_cast<uint64_t>(qpc.QuadPart) ^
                    (static_cast<uint64_t>(::GetCurrentProcessId()) << 16) ^
                    static_cast<uint64_t>(::GetCurrentThreadId()) ^
                    static_cast<uint64_t>(::GetTickCount64()) ^
                    static_cast<uint64_t>(reinterpret_cast<uintptr_t>(&stack_probe));

    seed = splitmix64(seed);
    DWORD marker = static_cast<DWORD>(seed >> 32);
    if (marker == 0) {
        // Never 0: 0 is the dwExtraInfo of ordinary real user input, so a zero
        // sentinel would make the hooks ignore genuine keystrokes/clicks.
        marker = static_cast<DWORD>(seed) | 1u;
    }
    return marker;
}

// 261231_P1 (FIX-003): the paste-chord test seam (nullptr in production ->
// SendModifiedKey(VK_CONTROL, 'V')). Kept in the anonymous namespace; the
// extern setter below (SetPasteSelectionHookForTest) is the only access path.
std::atomic<bool (*)()> g_paste_selection_hook{nullptr};

} // namespace

// Defined here (declared `extern const` in the header) so the producers in this
// file and the consumers in hook.cpp / mouse_hook.cpp / worker.cpp all compare
// against the exact same value chosen once at process start.
const DWORD EXTRA_INFO_MARKER = MakeSyntheticMarker();

bool IsGdiClipboardFormat(UINT format) {
    // 270101 W1R-F14: extended beyond the four GDI-handle standards to the
    // non-HGLOBAL / non-reproducible clipboard formats. These must never reach
    // GlobalSize / GlobalLock or be re-published as GlobalAlloc'd bytes by
    // RestoreClipboard:
    //   - CF_OWNERDISPLAY (0x80): hMem must be NULL (owner-display protocol).
    //   - CF_DSPBITMAP / CF_DSPMETAFILEPICT / CF_DSPENHMETAFILE (0x82/0x83/0x8E):
    //     display aliases carrying a bitmap / metafile-pict / enhanced-metafile
    //     handle, not a byte block.
    //   - CF_PRIVATEFIRST..CF_PRIVATELAST (0x200..0x2FF): app-private handles the
    //     system never frees or converts.
    //   - CF_GDIOBJFIRST..CF_GDIOBJLAST (0x300..0x3FF): the GDI-object format
    //     range. W1R-F14 treats the whole range fail-closed (never probed or
    //     replayed as generic HGLOBAL bytes), so an app-placed GDI-range
    //     handle is skipped and the snapshot is marked partial when skipped.
    if (format >= CF_PRIVATEFIRST && format <= CF_PRIVATELAST) {
        return true;
    }
    if (format >= CF_GDIOBJFIRST && format <= CF_GDIOBJLAST) {
        return true;
    }
    switch (format) {
        case CF_BITMAP:           // 2
        case CF_METAFILEPICT:     // 3
        case CF_PALETTE:          // 9
        case CF_ENHMETAFILE:      // 14
        case CF_OWNERDISPLAY:     // 0x80
        case CF_DSPBITMAP:        // 0x82
        case CF_DSPMETAFILEPICT:  // 0x83
        case CF_DSPENHMETAFILE:   // 0x8E
            return true;
        default:
            return false;
    }
}

// 270101 W1R-F14: does skipping this non-HGLOBAL clipboard format lose content
// the snapshot cannot reproduce? The documented synthesized conversions let
// the system rebuild a skipped format from a captured byte payload:
// CF_DIB / CF_DIBV5 -> CF_BITMAP and CF_PALETTE (have_bitmap_bytes is true
// when the snapshot captured DIB bytes). CF_ENHMETAFILE and CF_METAFILEPICT
// convert only to each other and neither is captured, so a skipped one is
// lost. The display (CF_DSP*), owner-display, private (CF_PRIVATEFIRST..LAST)
// and GDI-object (CF_GDIOBJFIRST..LAST) ranges are never synthesized and are
// always lost when skipped. Non-GDI formats never reach this predicate (false).
bool SkippedGdiClipboardFormatLosesContent(UINT format, bool have_bitmap_bytes) {
    if (!IsGdiClipboardFormat(format)) {
        return false;
    }
    switch (format) {
        case CF_BITMAP:
        case CF_PALETTE:
            return !have_bitmap_bytes; // CF_DIB / CF_DIBV5 synthesize them back
        default:
            return true;
    }
}

void FlushIme() {
    INPUT inputs[2] = {
        CreateKeyInput(VK_RIGHT, false, EXTRA_INFO_MARKER),
        CreateKeyInput(VK_RIGHT, true, EXTRA_INFO_MARKER)
    };
    ::SendInput(2, inputs, sizeof(INPUT));
    ::Sleep(10);
}

bool SelectMessageBlock() {
    // Multi-line block fix: two-stage selection that captures ALL lines from the
    // start of text to the cursor, not just the current physical line.
    //   Stage 1 (Shift+Home)  : extends the selection to the start of the CURRENT
    //                           line — the old, line-bounded behavior.
    //   Stage 2 (Ctrl+Shift+Home): with the modifier already held, extends the
    //                           selection to the START OF TEXT, sweeping every
    //                           preceding line. Standard edit-control navigation
    //                           (works in RichEdit/EDIT, browsers, Electron,
    //                           Notepad, Word, etc.).
    // This is the same successful paste mechanics of Quick Translator et al.
    // Both stages keep the synthetic EXTRA_INFO_MARKER so our keyboard hook
    // ignores its own injection, and the resulting selection spans the full
    // multi-line block, allowing Ctrl+C to capture it verbatim.
    INPUT inputs[8] = {
        CreateKeyInput(VK_SHIFT, false, EXTRA_INFO_MARKER),    // Shift down
        CreateKeyInput(VK_HOME, false, EXTRA_INFO_MARKER),     // Home -> line start
        CreateKeyInput(VK_HOME, true, EXTRA_INFO_MARKER),      // Home up
        CreateKeyInput(VK_CONTROL, false, EXTRA_INFO_MARKER),  // Ctrl down (Shift held)
        CreateKeyInput(VK_HOME, false, EXTRA_INFO_MARKER),     // Home -> text start
        CreateKeyInput(VK_HOME, true, EXTRA_INFO_MARKER),      // Home up
        CreateKeyInput(VK_CONTROL, true, EXTRA_INFO_MARKER),   // Ctrl up
        CreateKeyInput(VK_SHIFT, true, EXTRA_INFO_MARKER)      // Shift up
    };
    return ::SendInput(8, inputs, sizeof(INPUT)) == 8;
}

bool SelectAll() {
    return SendModifiedKey(VK_CONTROL, 'A');
}

namespace {

// F4/A2 (session 260908_0002): shared process-image resolution for
// ClassifyAppWindow and IsEnterTranslateExcludedApp. Returns the exe basename
// (last path segment after '\' or '/', case preserved) via out_basename, or
// an attributed failure stage so the caller can log exactly where a window
// fell to CategoryB (W3 axis C). The basename is a PROCESS NAME, not user
// content, so it is R5/PII-safe to log.
enum class ImageResolveStatus {
    Ok,
    NullOrInvalidWindow, // !hwnd || !::IsWindow
    PidZero,             // GetWindowThreadProcessId returned pid 0
    OpenFailed,          // OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION)
    QueryFailed          // QueryFullProcessImageNameW failed or empty
};

ImageResolveStatus ResolveImageBasename(HWND hwnd, std::wstring& out_basename,
                                        DWORD& out_gle) {
    out_basename.clear();
    out_gle = 0;
    if (!hwnd || !::IsWindow(hwnd)) {
        return ImageResolveStatus::NullOrInvalidWindow;
    }
    DWORD pid = 0;
    ::GetWindowThreadProcessId(hwnd, &pid);
    if (pid == 0) {
        return ImageResolveStatus::PidZero;
    }
    HANDLE hProc = ::OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!hProc) {
        out_gle = ::GetLastError();
        return ImageResolveStatus::OpenFailed;
    }
    // 270101 W1R-F13: growable image-path query. The fixed MAX_PATH buffer
    // made QueryFullProcessImageNameW fail with ERROR_INSUFFICIENT_BUFFER for
    // a target under a >= 260 char path (deep install), which degraded the
    // Category A / editor exclusion to the fail-open CategoryB default. Grow
    // and retry on that error until the call reports the full name.
    DWORD query_gle = 0;
    const std::wstring image_path = GrowWin32PathBuffer(
        MAX_PATH, kGrowableWin32PathMaxChars,
        [hProc, &query_gle](wchar_t* buffer, std::size_t capacity,
                            std::size_t& produced) {
            DWORD size = static_cast<DWORD>(capacity);
            const BOOL ok = ::QueryFullProcessImageNameW(hProc, 0, buffer, &size);
            query_gle = ::GetLastError();
            if (ok) {
                produced = static_cast<std::size_t>(size);
                return GrowablePathStep::Done;
            }
            if (query_gle == ERROR_INSUFFICIENT_BUFFER) {
                return GrowablePathStep::NeedMore;
            }
            return GrowablePathStep::Failed;
        });
    ::CloseHandle(hProc);
    out_gle = query_gle;
    if (image_path.empty()) {
        return ImageResolveStatus::QueryFailed;
    }
    const std::wstring_view path_view(image_path);
    const auto last_slash = path_view.find_last_of(L"\\/");
    const std::wstring_view filename = (last_slash != std::wstring_view::npos)
        ? path_view.substr(last_slash + 1)
        : path_view;
    out_basename.assign(filename);
    return ImageResolveStatus::Ok;
}

bool ExeNameEqualsCi(std::wstring_view a, std::wstring_view b) {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i) {
        if (::towlower(a[i]) != ::towlower(b[i])) return false;
    }
    return true;
}

// Phase 5 (REQ-011): Category A = chat/command apps (Enter = send/execute).
// Static exe-name table, lowercase-insensitive (plan §2.2). Everything not
// listed is Category B (editor-type). Terminals are deliberately NOT listed
// (plan §2.2: synthetic Ctrl+C = SIGINT hazard, Phase 0 §5.2).
// F4/A2 (REQ-011 reversal): Code.exe-family and AI CLI editors were REMOVED
// from this table (bare Enter triggered whole-document SelectAll, V3 verify
// 2076-char overwrite) and moved to kEditorApps below.
const std::wstring_view kCategoryAApps[] = {
    L"KakaoTalk.exe", L"Discord.exe", L"Slack.exe", L"Telegram.exe",
    // Teams.exe / ms-teams.exe precedent: dual entries for the same app
    // family. WhatsApp.Root.exe is the Store (WinUI 3) packaging name.
    L"Teams.exe", L"ms-teams.exe", L"Line.exe", L"WeChat.exe",
    L"WhatsApp.exe", L"WhatsApp.Root.exe"
};

// F4/A2 (W1 결정 1/2 + W0): editors/IDEs excluded from the ENTER translate
// pipeline (bare Enter passes through; the app inserts its native newline).
// VS Code family (5) + AI CLI editors (opencode/claude/codex) per the user's
// REQ-011 list. notepad.exe and browser text areas are intentionally NOT
// here: they are CategoryB targets whose capture is bounded by the EM tail
// path or the capture-size guard (EnterCaptureWithinGuard).
const std::wstring_view kEditorApps[] = {
    L"Code.exe", L"Code - Insiders.exe", L"Cursor.exe", L"Windsurf.exe",
    L"VSCodium.exe", L"opencode.exe", L"claude.exe", L"codex.exe"
};

// V10F FUP-01: terminal-emulator exe names for IsConsoleCaptureUnsafe's
// process-name fallback. These emulators own their top-level GUI window with
// an emulator-specific window class (not a recognizable console class), so
// the class table alone misses them; a synthetic Ctrl+C in any of them is
// still a SIGINT-style hazard, not a copy. The conhost / Windows Terminal
// hosted shells (cmd.exe, powershell.exe, pwsh.exe under conhost/WT) are
// caught by kConsoleWindowClasses instead; pwsh.exe is listed here for the
// standalone / hosted-in-emulator case (its window class is not a console
// class there). Case-insensitive compare via ExeNameEqualsCi.
const std::wstring_view kTerminalApps[] = {
    L"mintty.exe",       // Mintty (Cygwin / MSYS2 / Git-Bash)
    L"alacritty.exe",    // Alacritty
    L"wezterm-gui.exe",  // WezTerm
    L"pwsh.exe"          // PowerShell Core (standalone / emulator-hosted)
};

// V10F D3/FUP-01: the console/terminal window-class table, hoisted out of
// IsConsoleCaptureUnsafe so the pure matcher IsKnownConsoleWindowClass and
// the hwnd predicate share ONE definition (static storage duration, no
// per-call cost). The first three rows are the Phase 8 originals; the rest
// are the common third-party terminal emulators (defense-in-depth: their
// synthetic Ctrl+C is the same SIGINT-class hazard).
const wchar_t* const kConsoleWindowClasses[] = {
    L"ConsoleWindowClass",            // conhost (classic console host)
    L"CASCADIA_HOSTING_WINDOW_CLASS", // Windows Terminal hosting frame
    L"PseudoConsoleWindow",           // OpenConsole / pseudo-console surface
    L"mintty",                        // Mintty (Cygwin / MSYS2 / Git-Bash)
    L"PuTTY",                         // PuTTY session window
    L"Alacritty",                     // Alacritty (winit-registered class)
    L"org.wezfurlong.wezterm"         // WezTerm (winit-registered class)
};

// 261227 FR-1 (R1 P1): the first-run "Try it here" sandbox card's window class
// (main.cpp kFirstRunSandboxClass, created by CreateFirstRunSandboxWindow).
// The card has NO Enter handler of its own: its documented and ONLY path to a
// translation is this process's global WH_KEYBOARD_LL Enter hook. It is
// therefore the single own-process window the blanket exclusion below must
// leave alone. Windows compares class names case-insensitively, so the match
// folds case through the same ExeNameEqualsCi helper the tables use.
constexpr wchar_t kFirstRunSandboxWindowClass[] = L"Emebalachat_TryItSandbox";

bool IsFirstRunSandboxWindow(HWND hwnd) {
    if (!hwnd) {
        return false;
    }
    auto class_is = [](HWND w, const wchar_t* expected) -> bool {
        wchar_t cls[64] = {};
        // Local query, no cross-thread send (hook-thread safe).
        if (::GetClassNameW(w, cls, static_cast<int>(sizeof(cls) / sizeof(cls[0]))) == 0) {
            return false;
        }
        return ExeNameEqualsCi(cls, std::wstring_view(expected));
    };
    auto class_is_sandbox = [&class_is](HWND w) -> bool {
        return class_is(w, kFirstRunSandboxWindowClass);
    };
    if (class_is_sandbox(hwnd)) {
        // 261227 FR-W5 (5C P2-2): the hook hands over the foreground top-level
        // card, so the card's class alone cannot tell the practice EDIT from
        // the Close BUTTON. Read the owning GUI thread's focus (read-only
        // query, hook-thread safe) and withhold the carve-out while the Close
        // button holds focus, so its Enter reaches WM_COMMAND instead of
        // PostTask. No focused descendant keeps the card as the target.
        const DWORD tid = ::GetWindowThreadProcessId(hwnd, nullptr);
        if (tid != 0) {
            GUITHREADINFO gti = {};
            gti.cbSize = sizeof(gti);
            if (::GetGUIThreadInfo(tid, &gti) != FALSE && gti.hwndFocus != nullptr) {
                const HWND focus_root = ::GetAncestor(gti.hwndFocus, GA_ROOT);
                if ((focus_root != nullptr ? focus_root : gti.hwndFocus) == hwnd &&
                    class_is(gti.hwndFocus, L"Button")) {
                    return false;
                }
            }
        }
        return true;
    }
    // The hook hands over the foreground HWND (the top-level card), but the
    // capture path may be driven with the focused child: promote to the
    // top-level frame exactly like IsConsoleCaptureUnsafe does. Only the
    // practice EDIT descendant is the translation target; the Close BUTTON
    // is not.
    const HWND root = ::GetAncestor(hwnd, GA_ROOT);
    if (root == nullptr || root == hwnd || !class_is_sandbox(root)) {
        return false;
    }
    return class_is(hwnd, L"Edit");
}

} // namespace

bool IsChatAppExeNameForEnterTranslation(std::wstring_view basename) {
    for (const auto& app : kCategoryAApps) {
        if (ExeNameEqualsCi(basename, app)) return true;
    }
    return false;
}

bool IsEditorExeNameForEnterExclusion(std::wstring_view basename) {
    for (const auto& app : kEditorApps) {
        if (ExeNameEqualsCi(basename, app)) return true;
    }
    return false;
}

// V10F FUP-01: pure matcher behind IsConsoleCaptureUnsafe's process-name
// fallback (kTerminalApps). Case-insensitive, same discipline as the two
// matchers above.
bool IsTerminalExeNameForConsoleUnsafe(std::wstring_view basename) {
    for (const auto& app : kTerminalApps) {
        if (ExeNameEqualsCi(basename, app)) return true;
    }
    return false;
}

// V10F D3: pure window-class matcher behind IsConsoleCaptureUnsafe
// (kConsoleWindowClasses, hoisted to namespace scope above). Case-insensitive
// via the shared ExeNameEqualsCi fold; class_name must be null-terminated
// (the callers pass a GetClassNameW buffer).
bool IsKnownConsoleWindowClass(std::wstring_view class_name) {
    for (const auto* name : kConsoleWindowClasses) {
        if (ExeNameEqualsCi(class_name, std::wstring_view(name))) return true;
    }
    return false;
}

AppCategory ClassifyAppWindow(HWND hwnd) {
    std::wstring basename;
    DWORD gle = 0;
    const ImageResolveStatus status = ResolveImageBasename(hwnd, basename, gle);
    switch (status) {
        case ImageResolveStatus::Ok:
            break;
        case ImageResolveStatus::NullOrInvalidWindow:
            DIAG_F("WIN32_INPUT/ClassifyAppWindow/001: null/invalid hwnd (%p); fail-open CategoryB (editor path)\n",
                   reinterpret_cast<void*>(hwnd));
            return AppCategory::CategoryB;
        case ImageResolveStatus::PidZero:
            DIAG_F("WIN32_INPUT/ClassifyAppWindow/002: GetWindowThreadProcessId pid==0 (hwnd=%p); fail-open CategoryB\n",
                   reinterpret_cast<void*>(hwnd));
            return AppCategory::CategoryB;
        case ImageResolveStatus::OpenFailed:
            DIAG_F("WIN32_INPUT/ClassifyAppWindow/003: OpenProcess failed (hwnd=%p gle=%lu); fail-open CategoryB\n",
                   reinterpret_cast<void*>(hwnd), static_cast<unsigned long>(gle));
            return AppCategory::CategoryB;
        case ImageResolveStatus::QueryFailed:
            DIAG_F("WIN32_INPUT/ClassifyAppWindow/004: QueryFullProcessImageNameW failed/empty (hwnd=%p gle=%lu); fail-open CategoryB\n",
                   reinterpret_cast<void*>(hwnd), static_cast<unsigned long>(gle));
            return AppCategory::CategoryB;
    }
    if (IsChatAppExeNameForEnterTranslation(basename)) {
        return AppCategory::CategoryA;
    }
    // F4/A2 W3 (axis C): table miss -> CategoryB with the interpreted
    // basename (process name, R5-safe) so a runtime log attributes the
    // fallback to a miss instead of a silent resolution failure.
    DIAG_F("WIN32_INPUT/ClassifyAppWindow/005: no CategoryA table match (basename='%s' hwnd=%p); CategoryB (editor path)\n",
           ToUtf8(basename).c_str(), reinterpret_cast<void*>(hwnd));
    return AppCategory::CategoryB;
}

bool IsEnterTranslateExcludedApp(HWND hwnd) {
    // 261227 P1-05: the global WH_KEYBOARD_LL Enter interception must never
    // fire inside Emebala Chat's OWN windows (translation editor, user-
    // language dialogs, OpenAI/GGUF settings windows): an Enter typed there
    // would otherwise be swallowed into the in-place translation pipeline
    // against the dialog's own input. Every window owned by THIS process is
    // excluded up front. GetWindowThreadProcessId is a cheap local query (no
    // cross-thread send), safe on the hook thread. The owned language picker
    // is already handled earlier by DecideOwnedPickerKeyAction; this gate
    // covers every other own-process surface. pid==0 (dead hwnd) falls
    // through to the existing fail-open resolution below.
    // 261227 FR-1 (R1 P1): EXCEPT the first-run "Try it here" sandbox card
    // (kFirstRunSandboxWindowClass, main.cpp). That card is a deliberate
    // translation TARGET - it has no Enter handler of its own and the global
    // hook is its only path to a translation - so the blanket own-process rule
    // would silently kill first-run onboarding. Checked first, class-based.
    if (hwnd) {
        if (!IsFirstRunSandboxWindow(hwnd)) {
            DWORD owner_pid = 0;
            ::GetWindowThreadProcessId(hwnd, &owner_pid);
            if (owner_pid != 0 && owner_pid == ::GetCurrentProcessId()) {
                return true;
            }
        }
    }
    // V10F FUP-01: consoles/terminals join the editor exclusion. A console
    // surface interprets the CategoryB capture's synthetic Ctrl+C chords as
    // SIGINT (up to 3 interrupts per Enter), and the swallowed bare/IME Enter
    // never reaches the shell - so the Enter must pass through untouched and
    // CopySelectedText must abort before any selection primitive. Class-based
    // detection (conhost/WT/pseudo-console + third-party terminal classes)
    // with the terminal-emulator exe-name fallback; fails open exactly like
    // the editor check below.
    if (IsConsoleCaptureUnsafe(hwnd)) {
        return true;
    }
    std::wstring basename;
    DWORD gle = 0;
    // Fail OPEN (returns false = not excluded) on any resolution failure:
    // the window flows through normal classification where the capture-size
    // guard (EnterCaptureWithinGuard) is the last line of defense.
    if (ResolveImageBasename(hwnd, basename, gle) != ImageResolveStatus::Ok) {
        return false;
    }
    return IsEditorExeNameForEnterExclusion(basename);
}

// Phase 8 Batch 1 (REQ-005, plan 225900 §1.5/§4.1): console/terminal detection
// for the drag-capture SIGINT guard. See win32_input.hpp for the contract.
// Class-name based (not exe-name): the hwnd holding a terminal selection is
// owned by conhost/WindowsTerminal, never by the shell process running inside.
// Checked on the window itself AND its GA_ROOT ancestor because the capture
// target may be the top-level frame (ConsoleWindowClass / CASCADIA_HOSTING...)
// or a nested child (PseudoConsoleWindow under Windows Terminal). Fail-open:
// any query failure returns false so non-terminal apps keep the exact
// pre-Phase-8 clipboard path (regression blocker by construction).
// V10F FUP-01/D3: the class list gained the third-party terminal emulators
// (mintty / PuTTY / Alacritty / WezTerm) and an exe-name fallback for the
// emulators that own a non-console-class window; the predicate now also
// guards the ENTER translate pipeline via IsEnterTranslateExcludedApp (the
// double-Ctrl+C path stays deliberately ungated: user-initiated keystrokes).
bool IsConsoleCaptureUnsafe(HWND hwnd) {
    if (!hwnd || !::IsWindow(hwnd)) {
        return false; // fail-open: invalid handle keeps existing behavior
    }
    // No capture needed: kConsoleWindowClasses has static storage duration
    // (hoisted to namespace scope, V10F D3, so it is shared with the pure
    // matcher IsKnownConsoleWindowClass).
    auto class_is_console = [](HWND w) -> bool {
        wchar_t cls[64] = {};
        // Local, no cross-thread send (same cost profile as the hook-thread
        // class-name cache in hook.cpp). len == 0 means query failed -> not
        // console (fail-open).
        if (::GetClassNameW(w, cls, static_cast<int>(sizeof(cls) / sizeof(cls[0]))) == 0) {
            return false;
        }
        return IsKnownConsoleWindowClass(cls);
    };

    if (class_is_console(hwnd)) {
        return true;
    }
    // Promote to the top-level frame: a child hwnd under a terminal root is
    // still a terminal capture target (GetAncestor failure returns nullptr ->
    // the extra check is simply skipped, fail-open preserved).
    const HWND root = ::GetAncestor(hwnd, GA_ROOT);
    if (root && root != hwnd && class_is_console(root)) {
        return true;
    }
    // V10F FUP-01: exe-name fallback for terminal emulators whose window
    // class is not a recognizable console class (mintty / Alacritty / WezTerm
    // / standalone pwsh): those own their top-level GUI window directly, so
    // the class checks above miss them. Same fail-open polarity: a process
    // resolution failure keeps the pre-V10F class-only behavior. Deliberately
    // NOT hwnd-cached: HWNDs are recycled by the system, so a hwnd-keyed
    // verdict cache could serve a stale process identity; the class check is
    // the cheap fast path and the process query runs only on a class miss.
    std::wstring basename;
    DWORD gle = 0;
    if (ResolveImageBasename(hwnd, basename, gle) == ImageResolveStatus::Ok &&
        IsTerminalExeNameForConsoleUnsafe(basename)) {
        return true;
    }
    return false;
}

bool CopySelection() {
    return SendModifiedKey(VK_CONTROL, 'C');
}

// REQ-R04: pure state machine (declared in win32_input.hpp). No Win32 calls -
// the caller feeds sequence numbers and timestamps so the full timeline matrix
// is unit-testable headlessly (TestClipboardSequencePolling).
//
// Invariants:
//  - Pending until either a post-baseline change settles (Confirmed) or the
//    bounded budget expires (Failed). Terminal states never re-open.
//  - Confirmed requires the sequence to have left pre_seq_ at least once AND
//    to have held stable for kClipboardStableWindowMs, so handlers that write
//    EmptyClipboard() (seq+1) then SetClipboardData() (seq+2) cannot be
//    observed in their empty gap.
//  - A change that is still flapping when the hard deadline
//    (change_timeout_ms_ + kClipboardStableWindowMs) hits is Confirmed: the
//    clipboard demonstrably holds a committed post-Ctrl+C payload.
//  - No change by the instance's change_timeout_ms_ (default
//    kClipboardChangeTimeoutMs; per-attempt backoff values when the caller
//    opts in) is Failed: reading then would return PRE-CopySelectedText
//    content (the audit §2.3 stale-read bug).
ClipboardCopyOutcome ClipboardCopyWatcher::Update(uint32_t current_seq, uint64_t now_ms) {
    if (outcome_ != ClipboardCopyOutcome::Pending) {
        return outcome_;
    }

    if (current_seq != last_seq_) {
        last_seq_ = current_seq;
        last_change_ms_ = now_ms;
        if (current_seq != pre_seq_) {
            advanced_ = true;
        }
    }

    const uint64_t elapsed = (now_ms > start_ms_) ? (now_ms - start_ms_) : 0;
    const uint64_t deadline_ms =
        static_cast<uint64_t>(change_timeout_ms_) + kClipboardStableWindowMs;

    if (advanced_ && (now_ms - last_change_ms_) >= kClipboardStableWindowMs) {
        outcome_ = ClipboardCopyOutcome::Confirmed;
    } else if (advanced_ && elapsed >= deadline_ms) {
        outcome_ = ClipboardCopyOutcome::Confirmed;
    } else if (!advanced_ && elapsed >= change_timeout_ms_) {
        outcome_ = ClipboardCopyOutcome::Failed;
    }
    return outcome_;
}

bool CopySelectionWithSequenceWait(uint32_t change_timeout_ms) {
    // Baseline captured IMMEDIATELY before the keystroke: any sequence jump
    // from the worker's earlier BackupClipboard()/RestoreClipboard() writes is
    // already absorbed here (REQ-R04 directive: re-read after backup/restore).
    const uint32_t pre_seq = ::GetClipboardSequenceNumber();

    if (!CopySelection()) {
        DIAG_F("WIN32_INPUT/CopySelectionWithSequenceWait/001: SendInput(Ctrl+C) failed\n");
        return false;
    }

    const uint64_t start = SteadyNowMs();
    ClipboardCopyWatcher watcher(pre_seq, start, change_timeout_ms);

    while (true) {
        const ClipboardCopyOutcome outcome = watcher.Update(::GetClipboardSequenceNumber(), SteadyNowMs());
        if (outcome == ClipboardCopyOutcome::Confirmed) {
            // R1-6: the copy chord we injected just replaced the clipboard, so
            // that write counts as OURS - the task's scope-exit restore may put
            // the pre-task snapshot back over it. Any write after this point
            // (the user copying during the translation) is somebody else's and
            // wins over the snapshot.
            // FIX-B1 (R2-2): "OURS" is the calling task's ClipboardTaskScope
            // stamp when one is installed (the pipeline task), so a concurrent
            // tooltip copy cannot later read this write as its own.
            NoteOwnClipboardWrite();
            return true;
        }
        if (outcome == ClipboardCopyOutcome::Failed) {
            // Log the EFFECTIVE per-attempt timeout, not the constant, so a
            // field log line says which backoff step refused the read
            // (80 = attempt 1 or a single-shot caller, 120 = retry).
            DIAG_F(
                    "WIN32_INPUT/CopySelectionWithSequenceWait/002: clipboard sequence %lu unchanged %ums after Ctrl+C; "
                    "refusing stale read (copy treated as failure)\n",
                    static_cast<unsigned long>(pre_seq), change_timeout_ms);
            return false;
        }
        ::Sleep(kClipboardPollIntervalMs);
    }
}

bool PasteSelection() {
    // 261231_P1 (FIX-003): test seam. g_paste_selection_hook is nullptr in
    // production (falls through to the real Ctrl+V chord); the unit tests
    // inject a failing/succeeding chord so PasteAndRestore's propagation
    // contract can be exercised headlessly without faking real chords.
    if (const auto hook = g_paste_selection_hook.load(std::memory_order_acquire)) {
        return hook();
    }
    return SendModifiedKey(VK_CONTROL, 'V');
}

// 261231_P1 (FIX-003): install/clear the paste-chord test hook. nullptr restores
// the production chord.
void SetPasteSelectionHookForTest(bool (*hook)()) {
    g_paste_selection_hook.store(hook, std::memory_order_release);
}

// REQ-051 (symptom A-1): the shared copy-chord retry driver - see the header
// contract. Every attempt re-baselines the clipboard sequence inside
// CopySelectionWithSequenceWait (the REQ-R04 stale-read invariant); this
// driver only owns the attempt count / settle pacing.
bool CopyChordWithSettledRetry(int total_attempts, uint32_t settle_ms) {
    for (int attempt = 0; attempt < total_attempts; ++attempt) {
        if (attempt > 0) {
            ::Sleep(settle_ms);
        }
        if (CopySelectionWithSequenceWait(
                CopyChordRetryAttemptTimeoutMs(attempt, total_attempts))) {
            return true;
        }
    }
    return false;
}

std::wstring GetClipboardText(DWORD timeout_ms) {
    // R6 Phase 3 (audit item 5): RAII scope, see ScopedClipboard note.
    ScopedClipboard clip(nullptr, timeout_ms);
    if (!clip) {
        return {};
    }

    std::wstring result;
    // W1/A2: shared reader (assign-only-on-success preserved). 261231_P1
    // (FIX-001): this delegation is the same reader the cap guard protects -
    // GetClipboardText cannot reach out.assign() with an over-cap block.
    ReadClipboardUnicodeText(result);
    return result;
}

std::wstring GetClipboardDroppedFile(DWORD timeout_ms) {
    // 261229 W6 (vision explain): CF_UNICODETEXT is empty for a file drop (the
    // user selected/dropped a file), so the Explain capture cannot see it
    // through GetClipboardText; the path list lives under CF_HDROP instead.
    // Exactly ONE file is returned: zero or many files have no single
    // unambiguous payload and keep the caller's text-only behavior. Read-only
    // (GetClipboardData borrows the handle; the clipboard keeps ownership).
    ScopedClipboard clip(nullptr, timeout_ms);
    if (!clip) {
        return {};
    }
    if (!::IsClipboardFormatAvailable(CF_HDROP)) {
        return {};
    }
    const HDROP drop = static_cast<HDROP>(::GetClipboardData(CF_HDROP));
    if (!drop) {
        return {};
    }
    if (::DragQueryFileW(drop, 0xFFFFFFFFu, nullptr, 0) != 1) {
        return {};
    }
    const UINT needed = ::DragQueryFileW(drop, 0, nullptr, 0);
    if (needed == 0) {
        return {};
    }
    std::wstring path(static_cast<size_t>(needed) + 1, L'\0');
    const UINT copied = ::DragQueryFileW(drop, 0, path.data(), needed + 1);
    if (copied == 0 || copied > needed) {
        return {};
    }
    path.resize(copied);
    return path;
}

// ---- 261229_0003 B (U6, vision explain): clipboard-image capture leg -------
// Internal WIC chain shared by the byte-source and CF_BITMAP entry points.
// `source` is borrowed (frame / scaler / HBITMAP-derived); every COM object
// is RAII-released here and NO GDI handle is created on this path (the
// CF_BITMAP clipboard handle is borrowed read-only and never freed by us).
namespace {

// 261229_0003 R1 (fix 5): RAII owners for the WIC leg's transient resources so
// an exception (e.g. bad_alloc while copying the encoded PNG) can never leak a
// locked HGLOBAL, an unscrubbed staging buffer, or a COM apartment reference.
struct ScopedCoUninit {
    HRESULT hr = E_FAIL;
    explicit ScopedCoUninit(HRESULT co_hr) noexcept : hr(co_hr) {}
    ScopedCoUninit(const ScopedCoUninit&) = delete;
    ScopedCoUninit& operator=(const ScopedCoUninit&) = delete;
    ~ScopedCoUninit() {
        if (SUCCEEDED(hr)) ::CoUninitialize();
    }
};

// Owns a GlobalLock(HGLOBAL) for the duration of the scope: unlocks on every
// exit, and zeroes `scrub_bytes` of the locked span first (security P3-1) so
// the in-memory stream's picture bytes never outlive the copy.
struct ScopedGlobalLockBytes {
    HGLOBAL h = nullptr;
    std::uint8_t* p = nullptr;
    std::size_t scrub_bytes = 0;
    ScopedGlobalLockBytes() = default;
    explicit ScopedGlobalLockBytes(HGLOBAL global) noexcept
        : h(global),
          p(global != nullptr
                ? static_cast<std::uint8_t*>(::GlobalLock(global))
                : nullptr) {}
    ScopedGlobalLockBytes(const ScopedGlobalLockBytes&) = delete;
    ScopedGlobalLockBytes& operator=(const ScopedGlobalLockBytes&) = delete;
    ~ScopedGlobalLockBytes() {
        if (p == nullptr) return;
        if (scrub_bytes != 0) SecureZeroMemory(p, scrub_bytes);
        ::GlobalUnlock(h);
    }
    bool valid() const noexcept { return p != nullptr; }
};

// Scrubs a staging buffer's FULL capacity (not size(), security P3-6) on
// every exit path - success, break, or an exception unwinding through it.
struct ScopedScrubBuffer {
    std::vector<std::uint8_t>& buf;
    explicit ScopedScrubBuffer(std::vector<std::uint8_t>& b) noexcept : buf(b) {}
    ScopedScrubBuffer(const ScopedScrubBuffer&) = delete;
    ScopedScrubBuffer& operator=(const ScopedScrubBuffer&) = delete;
    ~ScopedScrubBuffer() {
        if (buf.capacity() != 0) {
            SecureZeroMemory(buf.data(), buf.capacity());
        }
    }
};

// Decode -> cap -> optional downscale -> 32bppBGRA -> PNG encode into an
// in-memory IStream (CreateStreamOnHGlobal; no temp files). The re-encode IS
// the metadata strip: only decoded pixels are written, so every source chunk
// (tEXt/zTXt/iTXt/eXIf/ICC/...) is dropped by construction. Fail-soft empty.
ClipboardImagePng EncodeClipboardImageToPng(IWICImagingFactory* factory,
                                             IWICBitmapSource* source) {
    using Microsoft::WRL::ComPtr;
    ClipboardImagePng out;
    if (factory == nullptr || source == nullptr) {
        return out;
    }
    UINT w = 0;
    UINT h = 0;
    if (FAILED(source->GetSize(&w, &h)) || w == 0 || h == 0) {
        return out;
    }
    // 16 MP pixel cap on the DECODED source (the 15 MiB byte cap already ran
    // before the decode in NormalizeClipboardImageSource).
    if (ClassifyClipboardImageSourceCap(0, w, h) != ClipboardImageSourceCap::kWithinCaps) {
        return out;
    }
    const ClipboardImageScale target =
        ScaleClipboardImageToLongEdge(w, h, kClipboardImageMaxLongEdge);

    // Downscale only when the long edge exceeds the cap (never upscale); the
    // unscaled path borrows `source` directly.
    ComPtr<IWICBitmapScaler> scaler;
    IWICBitmapSource* final_source = source;
    if (target.width != w || target.height != h) {
        if (FAILED(factory->CreateBitmapScaler(&scaler)) || !scaler ||
            FAILED(scaler->Initialize(source, target.width, target.height,
                                      WICBitmapInterpolationModeFant))) {
            return out;
        }
        final_source = scaler.Get();
    }

    // Same converter idiom as asset_loader's LoadWicBitmap: a fixed 32bppBGRA
    // output so the PNG frame's negotiated pixel format is exact.
    ComPtr<IWICFormatConverter> converter;
    if (FAILED(factory->CreateFormatConverter(&converter)) || !converter ||
        FAILED(converter->Initialize(final_source, GUID_WICPixelFormat32bppBGRA,
                                     WICBitmapDitherTypeNone, nullptr, 0.0f,
                                     WICBitmapPaletteTypeMedianCut))) {
        return out;
    }

    ComPtr<IStream> out_stream;
    if (FAILED(::CreateStreamOnHGlobal(nullptr, TRUE, &out_stream)) || !out_stream) {
        return out;
    }
    ComPtr<IWICBitmapEncoder> encoder;
    if (FAILED(factory->CreateEncoder(GUID_ContainerFormatPng, nullptr, &encoder)) ||
        !encoder) {
        return out;
    }
    if (FAILED(encoder->Initialize(out_stream.Get(), WICBitmapEncoderNoCache))) {
        return out;
    }
    ComPtr<IWICBitmapFrameEncode> out_frame;
    if (FAILED(encoder->CreateNewFrame(&out_frame, nullptr)) || !out_frame ||
        FAILED(out_frame->Initialize(nullptr)) ||
        FAILED(out_frame->SetSize(target.width, target.height))) {
        return out;
    }
    WICPixelFormatGUID fmt = GUID_WICPixelFormat32bppBGRA;
    if (FAILED(out_frame->SetPixelFormat(&fmt)) ||
        FAILED(out_frame->WriteSource(converter.Get(), nullptr)) ||
        FAILED(out_frame->Commit()) || FAILED(encoder->Commit())) {
        return out;
    }

    // Read the encoded bytes back from the HGLOBAL stream (the logical end
    // position, not the allocation size — HGLOBAL rounds allocations up).
    LARGE_INTEGER zero{};
    ULARGE_INTEGER end{};
    if (FAILED(out_stream->Seek(zero, STREAM_SEEK_END, &end)) || end.QuadPart == 0 ||
        end.QuadPart > kClipboardImageMaxSourceBytes) {
        return out; // output over the 15 MiB cap: fail closed
    }
    HGLOBAL hg = nullptr;
    if (FAILED(::GetHGlobalFromStream(out_stream.Get(), &hg)) || hg == nullptr) {
        return out;
    }
    const SIZE_T alloc = ::GlobalSize(hg);
    // 261229_0003 R1 (fix 5): the lock/scrub/unlock triple lives in the RAII
    // guard - a bad_alloc from the assign below can no longer leak the locked
    // HGLOBAL, and the stream's picture bytes are zeroed before the unlock.
    ScopedGlobalLockBytes lock(hg);
    if (!lock.valid()) {
        return out;
    }
    std::size_t n = static_cast<std::size_t>(end.QuadPart);
    if (n > static_cast<std::size_t>(alloc)) {
        n = static_cast<std::size_t>(alloc);
    }
    lock.scrub_bytes = n;
    out.png.assign(lock.p, lock.p + n);
    out.width = target.width;
    out.height = target.height;
    return out;
}

} // namespace

// CF_BITMAP: the clipboard hands over a GDI HBITMAP (not bytes), so it gets
// its own entry into the shared chain above. Fail-soft empty.
// 261230: now ALSO the normalization entry of CaptureScreenRectPng (a screen
// DIB section is the same GDI-bitmap shape), so it lives outside the anonymous
// namespace and the hpp exposes it to the headless tests.
ClipboardImagePng NormalizeClipboardImageFromHbitmap(HBITMAP hbm) {
    using Microsoft::WRL::ComPtr;
    ClipboardImagePng out;
    if (hbm == nullptr) {
        return out;
    }
    // 261229_0003 R1 (fix 5, security P3-2): a GDI bitmap handle carries no
    // byte count, and CreateBitmapFromHBITMAP allocates the whole decoded
    // surface. Read the dimensions through GetObjectW and run the pixel cap
    // BEFORE the WIC conversion, so a huge bitmap fails closed without the
    // memory spike.
    BITMAP bm{};
    if (::GetObjectW(hbm, sizeof(bm), &bm) == 0 || bm.bmWidth <= 0 ||
        bm.bmHeight <= 0) {
        return out;
    }
    if (ClassifyClipboardImageSourceCap(0, static_cast<std::uint32_t>(bm.bmWidth),
                                        static_cast<std::uint32_t>(bm.bmHeight)) !=
        ClipboardImageSourceCap::kWithinCaps) {
        return out;
    }
    // 261229_0003 R1 (fix 5): the COM apartment release is RAII now, so an
    // exception (e.g. bad_alloc inside the encode) can never leak the refcount.
    const ScopedCoUninit co(::CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED));
    do {
        ComPtr<IWICImagingFactory> factory;
        if (FAILED(::CoCreateInstance(CLSID_WICImagingFactory, nullptr,
                                      CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory))) ||
            !factory) {
            break;
        }
        ComPtr<IWICBitmap> bmp;
        // Alpha policy: 32-bit GDI copies frequently carry a zeroed alpha
        // channel (browsers' CF_BITMAP output), so this path IGNORES alpha
        // (reads opaque); real transparency arrives through CF_PNG / CF_DIBV5.
        // The caller owns hbm — borrowed read-only, never DeleteObject'd here
        // (WICBitmapAlphaChannelOption has no "none" member in the SDK).
        if (FAILED(factory->CreateBitmapFromHBITMAP(hbm, nullptr, WICBitmapIgnoreAlpha,
                                                    &bmp)) ||
            !bmp) {
            break;
        }
        out = EncodeClipboardImageToPng(factory.Get(), bmp.Get());
    } while (false);
    return out;
}

UINT ClipboardImagePngFormatId() {
    // The SDK defines no CF_PNG constant; every producer (browsers, snipping
    // tools) registers the SAME system-wide "PNG" format id, so the id is a
    // stable per-session value from RegisterClipboardFormatW.
    static const UINT id = ::RegisterClipboardFormatW(L"PNG");
    return id;
}

UINT SelectClipboardImageFormat(UINT png_format, const UINT* available,
                                std::size_t available_count) {
    // The read-order table: PNG (highest fidelity, already encoded) >
    // CF_DIBV5 (V5 header, alpha mask) > CF_DIB (bare header) > CF_BITMAP
    // (GDI handle, no metadata, unreliable alpha). A 0 png_format (registration
    // failed) is skipped rather than matching slot 0 by accident.
    const UINT priority[] = {png_format, CF_DIBV5, CF_DIB, CF_BITMAP};
    for (const UINT fmt : priority) {
        if (fmt == 0) {
            continue;
        }
        for (std::size_t i = 0; i < available_count; ++i) {
            if (available[i] == fmt) {
                return fmt;
            }
        }
    }
    return 0;
}

ClipboardImagePng NormalizeClipboardImageSource(const void* data, std::size_t size,
                                                UINT format) {
    using Microsoft::WRL::ComPtr;
    ClipboardImagePng out;
    if (data == nullptr || size == 0) {
        return out;
    }
    const bool is_png = (format == ClipboardImagePngFormatId());
    const bool is_dib = (format == CF_DIB || format == CF_DIBV5);
    if (!is_png && !is_dib) {
        return out; // CF_BITMAP and foreign formats refuse (handle, not bytes)
    }
    // 15 MiB byte cap BEFORE any decode — bounds both the WIC work and the
    // DIB staging copy below (the pre-decode call site of the pure classifier).
    if (ClassifyClipboardImageSourceCap(size, 0, 0) !=
        ClipboardImageSourceCap::kWithinCaps) {
        return out;
    }

    // 261229_0003 R1 (fix 5): both the COM apartment release and the staging
    // copy's scrub are RAII now - an exception (bad_alloc during the resize
    // or memcpy) unwinds through both guards: the buffer is zeroed over its
    // full capacity and the refcount is released.
    const ScopedCoUninit co(::CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED));
    std::vector<std::uint8_t> bmp_container; // the ONLY staging copy (scrubbed by the guard)
    const ScopedScrubBuffer bmp_scrub(bmp_container);
    do {
        ComPtr<IWICImagingFactory> factory;
        if (FAILED(::CoCreateInstance(CLSID_WICImagingFactory, nullptr,
                                      CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory))) ||
            !factory) {
            break;
        }
        std::uint8_t* decode_bytes = nullptr;
        UINT decode_size = 0;
        if (is_png) {
            // PNG bytes go in as-is; WICDecodeMetadataCacheOnLoad copies them
            // into WIC's cache during CreateDecoderFromStream, so the caller's
            // buffer is only needed for that call (no copy, nothing to scrub:
            // this is the SOURCE, owned by the clipboard or the caller).
            decode_bytes = const_cast<std::uint8_t*>(static_cast<const std::uint8_t*>(data));
            decode_size = static_cast<UINT>(size);
        } else {
            // CF_DIB / CF_DIBV5 are a bare BITMAPINFOHEADER (+V4/V5 extension)
            // + bits with NO BITMAPFILEHEADER; WIC's BMP decoder needs the
            // 14-byte file header, so a container is staged in memory.
            static_assert(sizeof(BITMAPFILEHEADER) == 14,
                          "261229_0003 B: the SDK packs BITMAPFILEHEADER to 14 bytes");
            if (size < sizeof(BITMAPINFOHEADER)) {
                break;
            }
            const auto* dib = static_cast<const BITMAPINFOHEADER*>(data);
            if (dib->biSize < sizeof(BITMAPINFOHEADER) ||
                static_cast<std::size_t>(dib->biSize) > size || dib->biWidth == 0 ||
                dib->biHeight == 0) {
                break;
            }
            // 261229_0003 R1 (fix 5, qwen P2): palette bytes computed in
            // 64-bit math and bounded BEFORE the bfOffBits geometry check - a
            // huge biClrUsed (0x40000000) wrapped 32-bit past that check and
            // produced a bogus palette offset.
            std::uint64_t palette_bytes = 0;
            if (dib->biClrUsed != 0) {
                palette_bytes = static_cast<std::uint64_t>(dib->biClrUsed) * 4ull; // sizeof(RGBQUAD)
            } else if (dib->biBitCount > 0 && dib->biBitCount <= 8) {
                palette_bytes = (1ull << dib->biBitCount) * 4ull; // 261229_0003 B: no C4334 widening
            }
            if (dib->biCompression == BI_BITFIELDS &&
                dib->biSize == sizeof(BITMAPINFOHEADER)) {
                // The three mask DWORDs follow a bare 40-byte header.
                palette_bytes += 3ull * 4ull;
            }
            const std::uint64_t header_and_palette =
                static_cast<std::uint64_t>(sizeof(BITMAPFILEHEADER)) +
                static_cast<std::uint64_t>(dib->biSize) + palette_bytes;
            if (header_and_palette >
                static_cast<std::uint64_t>(sizeof(BITMAPFILEHEADER)) +
                    static_cast<std::uint64_t>(size)) {
                break; // corrupt palette/mask geometry
            }
            BITMAPFILEHEADER bfh{};
            bfh.bfType = 0x4D42; // 'BM'
            bfh.bfOffBits = static_cast<DWORD>(header_and_palette);
            bfh.bfSize = static_cast<DWORD>(sizeof(BITMAPFILEHEADER) + size);
            bmp_container.resize(sizeof(BITMAPFILEHEADER) + size);
            memcpy(bmp_container.data(), &bfh, sizeof(bfh));
            memcpy(bmp_container.data() + sizeof(BITMAPFILEHEADER), data, size);
            decode_bytes = bmp_container.data();
            decode_size = static_cast<UINT>(bmp_container.size());
        }

        ComPtr<IWICStream> stream;
        ComPtr<IWICBitmapDecoder> decoder;
        ComPtr<IWICBitmapFrameDecode> frame;
        if (FAILED(factory->CreateStream(&stream)) || !stream ||
            FAILED(stream->InitializeFromMemory(decode_bytes, decode_size)) ||
            FAILED(factory->CreateDecoderFromStream(stream.Get(), nullptr,
                                                    WICDecodeMetadataCacheOnLoad,
                                                    &decoder)) ||
            !decoder || FAILED(decoder->GetFrame(0, &frame)) || !frame) {
            break;
        }
        out = EncodeClipboardImageToPng(factory.Get(), frame.Get());
    } while (false);
    // Scrub doctrine: the DIB staging copy is OUR copy - the ScopedScrubBuffer
    // guard zeroizes its FULL capacity on every path (success, break, or an
    // exception); the early returns above happen before it is even allocated.
    return out;
}

ClipboardImagePng ReadClipboardImagePng(DWORD timeout_ms) {
    ClipboardImagePng out;
    // Same open contract as GetClipboardText / GetClipboardDroppedFile: the
    // ScopedClipboard RAII owns the open/close pair on every path.
    ScopedClipboard clip(nullptr, timeout_ms);
    if (!clip) {
        return out;
    }
    const UINT png_format = ClipboardImagePngFormatId();
    UINT available[4];
    std::size_t available_count = 0;
    const UINT candidates[] = {png_format, CF_DIBV5, CF_DIB, CF_BITMAP};
    for (const UINT fmt : candidates) {
        if (fmt != 0 && ::IsClipboardFormatAvailable(fmt)) {
            available[available_count++] = fmt;
        }
    }
    const UINT chosen = SelectClipboardImageFormat(png_format, available, available_count);
    if (chosen == 0) {
        return out; // no image format on the clipboard: the text path keeps it
    }
    if (chosen == CF_BITMAP) {
        // GDI handle path: borrowed read-only (the clipboard owns it), the
        // WIC bitmap it produces is COM-owned and released inside.
        const HBITMAP hbm = static_cast<HBITMAP>(::GetClipboardData(CF_BITMAP));
        return NormalizeClipboardImageFromHbitmap(hbm);
    }
    const HANDLE hdata = ::GetClipboardData(chosen);
    if (hdata == nullptr) {
        return out;
    }
    const SIZE_T sz = ::GlobalSize(hdata);
    if (sz == 0) {
        return out;
    }
    // 261229_0003 R1 (fix 5): the borrowed clipboard HGLOBAL is unlocked on
    // every exit through the guard (a bad_alloc inside the normalizer can no
    // longer leave it locked). The clipboard's own bytes are the SOURCE, not
    // our copy, so scrub_bytes stays 0.
    ScopedGlobalLockBytes locked(hdata);
    if (!locked.valid()) {
        return out;
    }
    out = NormalizeClipboardImageSource(locked.p, static_cast<std::size_t>(sz), chosen);
    return out;
}

// 261230: the screen-region fallback for the Explain capture. BitBlt the
// caller's drag rectangle (physical virtual-screen pixels) into a top-down
// 32bpp DIB and run it through the SAME GDI-bitmap normalizer the CF_BITMAP
// clipboard leg uses, so every cap / downscale / metadata-strip / scrub rule
// is shared instead of re-implemented here.
ClipboardImagePng CaptureScreenRectPng(const RECT& screen_rect_physical) {
    ClipboardImagePng out;
    if (!ScreenCaptureRectUsable(screen_rect_physical)) {
        return out; // zero/negative area: nothing was selected
    }
    const std::int64_t w64 = static_cast<std::int64_t>(screen_rect_physical.right) -
                             static_cast<std::int64_t>(screen_rect_physical.left);
    const std::int64_t h64 = static_cast<std::int64_t>(screen_rect_physical.bottom) -
                             static_cast<std::int64_t>(screen_rect_physical.top);
    if (w64 <= 0 || h64 <= 0 || w64 > LONG_MAX || h64 > LONG_MAX) {
        return out;
    }
    const auto w = static_cast<std::uint32_t>(w64);
    const auto h = static_cast<std::uint32_t>(h64);
    // 16 MP source cap BEFORE any GDI allocation (the normalizer re-checks the
    // decoded surface through the same classifier).
    if (ClassifyClipboardImageSourceCap(0, w, h) !=
        ClipboardImageSourceCap::kWithinCaps) {
        return out;
    }

    // RAII: the DC pair is released and the DIB bits are zeroized + the bitmap
    // deleted on every path (a bad_alloc inside the normalizer included).
    struct ScopedScreenDc {
        HDC dc = nullptr;
        ~ScopedScreenDc() {
            if (dc != nullptr) ::ReleaseDC(nullptr, dc);
        }
    } screen_dc;
    struct ScopedMemDc {
        HDC dc = nullptr;
        ~ScopedMemDc() {
            if (dc != nullptr) ::DeleteDC(dc);
        }
    } mem_dc;
    struct ScopedDibSection {
        HBITMAP bmp = nullptr;
        void* bits = nullptr;
        SIZE_T bytes = 0;
        ~ScopedDibSection() {
            if (bits != nullptr && bytes != 0) SecureZeroMemory(bits, bytes);
            if (bmp != nullptr) ::DeleteObject(bmp);
        }
    } dib;

    screen_dc.dc = ::GetDC(nullptr);
    if (screen_dc.dc == nullptr) {
        return out;
    }
    mem_dc.dc = ::CreateCompatibleDC(screen_dc.dc);
    if (mem_dc.dc == nullptr) {
        return out;
    }
    BITMAPINFO bmi{};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = static_cast<LONG>(w);
    bmi.bmiHeader.biHeight = -static_cast<LONG>(h); // top-down
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;
    dib.bmp = ::CreateDIBSection(screen_dc.dc, &bmi, DIB_RGB_COLORS, &dib.bits,
                                 nullptr, 0);
    if (dib.bmp == nullptr || dib.bits == nullptr) {
        return out;
    }
    dib.bytes = static_cast<SIZE_T>(w) * static_cast<SIZE_T>(h) * 4u;
    const HGDIOBJ previous = ::SelectObject(mem_dc.dc, dib.bmp);
    if (previous == nullptr || previous == HGDI_ERROR) {
        return out;
    }
    const BOOL copied = ::BitBlt(mem_dc.dc, 0, 0, static_cast<int>(w),
                                 static_cast<int>(h), screen_dc.dc,
                                 screen_rect_physical.left,
                                 screen_rect_physical.top,
                                 SRCCOPY | CAPTUREBLT);
    ::SelectObject(mem_dc.dc, previous);
    if (!copied || !::GdiFlush()) {
        return out;
    }
    out = NormalizeClipboardImageFromHbitmap(dib.bmp);
    return out;
}

// 261231 FIX 3: bounded text-bearing subtree probe for the UIA Group <img>
// case. Chrome/Edge expose an <img> WITHOUT alt text as a Group, but a
// paragraph/heading also degrades to Group (or contains Text runs), so a
// candidate Group is accepted ONLY when a bounded subtree scan (at most
// kScreenCaptureElementTextScanMaxNodes nodes through the raw view walker's
// GetFirstChildElement/GetNextSiblingElement) finds NO text-bearing node: the
// candidate's OWN Name and every descendant Name must be empty, and no
// descendant may be Text/Edit/Document (a Hyperlink/Button/Static name carries
// text too). A bare <img> never owns text runs; a paragraph always does.
// 261231 hardening (review): the node budget bounds a hostile or enormous
// subtree FAIL CLOSED - running out of budget answers "text-bearing" (the
// Group is rejected), because an unfinished scan has proven nothing.
namespace {

class UiaElementTextProbeTree final : public ElementTextProbeTree {
public:
    explicit UiaElementTextProbeTree(IUIAutomationTreeWalker* walker) : walker_(walker) {}

    ElementTextProbeType ControlType(const void* node) const override {
        CONTROLTYPEID type = 0;
        if (node == nullptr || FAILED(Element(node)->get_CurrentControlType(&type))) {
            return ElementTextProbeType::kOther;
        }
        switch (type) {
            case static_cast<CONTROLTYPEID>(UIA_TextControlTypeId):
                return ElementTextProbeType::kText;
            case static_cast<CONTROLTYPEID>(UIA_EditControlTypeId):
                return ElementTextProbeType::kEdit;
            case static_cast<CONTROLTYPEID>(UIA_DocumentControlTypeId):
                return ElementTextProbeType::kDocument;
            case static_cast<CONTROLTYPEID>(UIA_GroupControlTypeId):
                return ElementTextProbeType::kGroup;
            case static_cast<CONTROLTYPEID>(UIA_ImageControlTypeId):
                return ElementTextProbeType::kImage;
            default:
                return ElementTextProbeType::kOther;
        }
    }

    bool HasNonEmptyName(const void* node) const override {
        if (node == nullptr) return false;
        BSTR name = nullptr;
        if (FAILED(Element(node)->get_CurrentName(&name)) || name == nullptr) {
            return false;
        }
        const bool named = name[0] != L'\0';
        ::SysFreeString(name);
        return named;
    }

    bool FirstChild(const void* node, void*& out) override {
        out = nullptr;
        if (walker_ == nullptr || node == nullptr) return false;
        Microsoft::WRL::ComPtr<IUIAutomationElement> child;
        if (FAILED(walker_->GetFirstChildElement(Element(node), &child)) || !child) {
            return false;
        }
        out = Own(child.Get());
        return out != nullptr;
    }

    bool NextSibling(const void* node, void*& out) override {
        out = nullptr;
        if (walker_ == nullptr || node == nullptr) return false;
        Microsoft::WRL::ComPtr<IUIAutomationElement> next;
        if (FAILED(walker_->GetNextSiblingElement(Element(node), &next)) || !next) {
            return false;
        }
        out = Own(next.Get());
        return out != nullptr;
    }

private:
    static IUIAutomationElement* Element(const void* node) {
        return static_cast<IUIAutomationElement*>(const_cast<void*>(node));
    }
    // Every element the scan may still visit stays alive until the probe
    // returns (the traversal holds raw handles).
    void* Own(IUIAutomationElement* element) {
        owned_.push_back(element);
        return element;
    }

    IUIAutomationTreeWalker* walker_;
    std::vector<Microsoft::WRL::ComPtr<IUIAutomationElement>> owned_;
};

} // namespace

bool ElementSubtreeHasText(ElementTextProbeTree& tree, const void* root,
                           int& budget) {
    if (root == nullptr) return false;
    // 261231 hardening: budget exhaustion fails CLOSED. Reaching this call
    // with no budget means part of the subtree was never inspected.
    if (budget <= 0) return true;
    // The candidate's own Name: a text-wrapper Group carries its text here,
    // and the child scan below never looks at the root itself.
    if (tree.HasNonEmptyName(root)) return true;
    void* child = nullptr;
    if (!tree.FirstChild(root, child) || child == nullptr) {
        return false;
    }
    while (child != nullptr) {
        if (budget <= 0) return true;
        --budget;
        const ElementTextProbeType type = tree.ControlType(child);
        if (type == ElementTextProbeType::kText || type == ElementTextProbeType::kEdit ||
            type == ElementTextProbeType::kDocument) {
            return true;
        }
        // Any named descendant carries text (Hyperlink/Button/Static names).
        if (tree.HasNonEmptyName(child)) return true;
        if (ElementSubtreeHasText(tree, child, budget)) {
            return true;
        }
        if (budget <= 0) return true;
        void* next = nullptr;
        if (!tree.NextSibling(child, next) || next == nullptr) {
            break;
        }
        child = next;
    }
    return false;
}

// 261230: expand a SMALL drag gesture to the whole UIA element it sits on.
// The explain worker thread carries no COM apartment, so COM is initialized
// per call through the same ScopedCoUninit idiom the WIC leg uses (a thread
// that already owns a different apartment mode keeps it: the RAII owner skips
// CoUninitialize when CoInitializeEx failed, and the UIA in-proc objects still
// activate). Walk: ElementFromPoint(drag center) is depth 0, the raw view
// walker's GetParentElement the rest, capped at
// kScreenCaptureElementExpandMaxAncestorDepth. ONLY a UIA Image control may
// qualify (get_CurrentControlType == UIA_ImageControlTypeId, or
// UIA_GroupControlTypeId with NO text-bearing descendant - see the header for
// the security rationale and the 261231 FIX 3 <img>-as-Group gap). The FIRST
// ancestor rect that passes the pure classifier AND the screen-capture guards
// (ScreenCaptureRectUsable + the 16 MP cap) wins. A cancel flag or the
// kScreenCaptureElementExpandBudgetMs wall-clock budget aborts the walk.
// Fail-soft false on every other path; *out is touched only on success.
bool TryExpandDragRectToImageElement(const RECT& drag, RECT* out,
                                     const std::atomic_bool* cancel) {
    using Microsoft::WRL::ComPtr;
    if (out == nullptr || !ScreenCaptureRectUsable(drag) ||
        !ScreenCaptureDragIsSmallGesture(drag)) {
        return false;
    }
    const auto cancelled = [cancel]() {
        return cancel != nullptr && cancel->load(std::memory_order_relaxed);
    };
    if (cancelled()) {
        return false;
    }
    // 261230 review (both security seats): a hung UIA provider must never
    // stall the explain worker, so the whole query runs under one wall-clock
    // budget and aborts as soon as the caller cancels.
    const ULONGLONG start_ms = ::GetTickCount64();
    const auto over_budget = [start_ms]() {
        return ::GetTickCount64() - start_ms > kScreenCaptureElementExpandBudgetMs;
    };
    const POINT center = {
        static_cast<LONG>((static_cast<std::int64_t>(drag.left) + drag.right) / 2),
        static_cast<LONG>((static_cast<std::int64_t>(drag.top) + drag.bottom) / 2),
    };
    const ScopedCoUninit co(::CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED));
    if (FAILED(co.hr) && co.hr != RPC_E_CHANGED_MODE) {
        return false;
    }
    ComPtr<IUIAutomation> uia;
    if (FAILED(::CoCreateInstance(CLSID_CUIAutomation, nullptr,
                                  CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&uia))) ||
        !uia) {
        return false;
    }
    ComPtr<IUIAutomationElement> element;
    if (FAILED(uia->ElementFromPoint(center, &element)) || !element) {
        return false;
    }
    // The parent is a tree-walker call in the UIA COM API (no CurrentParent
    // property). The RAW view walker keeps every intermediate element (wrapper
    // divs / groups), which is what gives the classifier a chance to hit a
    // photo-sized ancestor instead of jumping straight to the whole document.
    ComPtr<IUIAutomationTreeWalker> walker;
    if (FAILED(uia->get_RawViewWalker(&walker)) || !walker) {
        return false;
    }
    for (int depth = 0; depth < kScreenCaptureElementExpandMaxAncestorDepth && element;
         ++depth) {
        if (cancelled() || over_budget()) {
            return false;
        }
        // 261230 review (security HIGH): the ControlType gate. Geometry alone
        // would let a text selection inside a paragraph (4x-400x area band)
        // swallow the drag rect; only a real UIA Image control may be the
        // expanded element. Our own windows are Panes, so the gate also keeps
        // our UI out of the frame. 261231 FIX 3: Chrome/Edge expose an <img>
        // WITHOUT alt text as UIA_GroupControlTypeId, so a Group is ALSO
        // accepted, but ONLY when the bounded subtree scan finds no
        // text-bearing descendant (a paragraph always owns text runs, a bare
        // <img> never does) - see ElementSubtreeHasText.
        CONTROLTYPEID control_type = 0;
        if (FAILED(element->get_CurrentControlType(&control_type))) {
            return false;
        }
        const bool is_image =
            control_type == static_cast<CONTROLTYPEID>(UIA_ImageControlTypeId);
        const bool is_group =
            control_type == static_cast<CONTROLTYPEID>(UIA_GroupControlTypeId);
        if (is_image || is_group) {
            RECT bounds{};
            if (FAILED(element->get_CurrentBoundingRectangle(&bounds))) {
                return false;
            }
            if (ClassifyElementExpandCandidate(drag, bounds)) {
                // The text probe only gates a Group candidate; an Image is
                // always accepted (the 261230 rule).
                int text_scan_budget = kScreenCaptureElementTextScanMaxNodes;
                bool text_bearing = false;
                if (is_group) {
                    UiaElementTextProbeTree text_tree(walker.Get());
                    text_bearing =
                        ElementSubtreeHasText(text_tree, element.Get(), text_scan_budget);
                }
                if (!text_bearing) {
                    const std::int64_t elem_w =
                        static_cast<std::int64_t>(bounds.right) - bounds.left;
                    const std::int64_t elem_h =
                        static_cast<std::int64_t>(bounds.bottom) - bounds.top;
                    if (ScreenCaptureRectUsable(bounds) && elem_w > 0 && elem_h > 0 &&
                        elem_w <= LONG_MAX && elem_h <= LONG_MAX &&
                        ClassifyClipboardImageSourceCap(0, static_cast<std::uint32_t>(elem_w),
                                                        static_cast<std::uint32_t>(elem_h)) ==
                            ClipboardImageSourceCap::kWithinCaps) {
                        *out = bounds;
                        return true;
                    }
                }
            }
        }
        ComPtr<IUIAutomationElement> parent;
        if (FAILED(walker->GetParentElement(element.Get(), &parent)) || !parent) {
            return false;
        }
        element = std::move(parent);
    }
    return false;
}

// Windows Clipboard Monitor exclusion format IDs (prevents temporary text leaking into Win+V History or Cloud)
static const UINT g_cfExcludeClipboardProcessing = ::RegisterClipboardFormatW(L"ExcludeClipboardContentFromMonitorProcessing");
static const UINT g_cfCanIncludeInHistory = ::RegisterClipboardFormatW(L"CanIncludeInClipboardHistory");
static const UINT g_cfCanUploadToCloud = ::RegisterClipboardFormatW(L"CanUploadToCloudClipboard");

// R1-6 (v0.10.4 sweep, 261029_0001): sequence number of this process's last
// clipboard write. Relaxed atomic: the value is a hint observed across threads
// (pipeline worker, drag worker, UI), never part of a synchronization edge -
// a stale read can only make a restore REFUSE (fail-safe), never destroy.
//
// FIX-B1 (R2-2/R2-4, 261029_0001): this slot is the FALLBACK only - a caller
// with no ClipboardTaskScope installed (the drag path on its worker thread, the
// unit tests). The pipeline task uses its own scope stamp so the tooltip's user
// copy cannot borrow the task's "this was my write" claim.
static std::atomic<DWORD> g_own_clipboard_write_seq{0};

// Innermost ClipboardTaskScope installed on THIS thread, or nullptr. Only the
// three friends of ClipboardTaskScope dereference it. thread_local is the whole
// point: a task writes and restores on one thread, so "my write" can never leak
// between a multi-second translate task and a UI writer.
thread_local ClipboardTaskScope* t_active_clipboard_task_scope = nullptr;

ClipboardTaskScope::ClipboardTaskScope() noexcept {
    previous_ = t_active_clipboard_task_scope;
    installed_ = true;
    t_active_clipboard_task_scope = this;
}

ClipboardTaskScope::~ClipboardTaskScope() {
    if (!installed_) {
        return;
    }
    // Unlink from the chain wherever it sits, so a scope destroyed out of LIFO
    // order can never leave a dangling `previous_` at the top. Depth is 1 for
    // every shipped call site; the walk costs nothing there.
    for (ClipboardTaskScope** link = &t_active_clipboard_task_scope; *link != nullptr;
         link = &(*link)->previous_) {
        if (*link == this) {
            *link = previous_;
            break;
        }
    }
    installed_ = false;
}

DWORD OwnClipboardWriteSeq() {
    if (ClipboardTaskScope* scope = t_active_clipboard_task_scope) {
        return scope->own_write_seq_;
    }
    return g_own_clipboard_write_seq.load(std::memory_order_relaxed);
}

void NoteOwnClipboardWrite() {
    const DWORD seq = ::GetClipboardSequenceNumber();
    if (ClipboardTaskScope* scope = t_active_clipboard_task_scope) {
        // Attribute the write to THIS task only. Publishing it process-wide
        // as well would re-open F-02: a concurrent task (or the drag path)
        // would read it as its own write and replay its snapshot over it.
        scope->own_write_seq_ = seq;
        return;
    }
    g_own_clipboard_write_seq.store(seq, std::memory_order_relaxed);
}

void NoteUserClipboardCopy() {
    // FIX-B1 (R2-2): the clipboard now holds a USER write. Clear the fallback
    // slot so a caller without a scope refuses to replay its snapshot over it,
    // and invalidate a scope on the calling thread (a task cannot own a
    // clipboard that was just filled by the user). Other threads' scopes are
    // untouched by construction - thread_local - and their rule-4 test fails on
    // the sequence number alone.
    g_own_clipboard_write_seq.store(0, std::memory_order_relaxed);
    if (ClipboardTaskScope* scope = t_active_clipboard_task_scope) {
        scope->own_write_seq_ = 0;
    }
}

// M1 (security): Clipboard observation window.
// Between SetClipboardText() and RestoreClipboard() inside PasteAndRestore(), the
// translated text is observable by any process polling GetClipboardData (third-party
// clipboard managers are not bound by the advisory exclusion formats above). The only
// shrinkable part of that window is the artificial "settle" wait after Ctrl+V: the
// target app must finish reading the clipboard (Electron/Slate.js read it asynchronously
// via IPC) before we EmptyClipboard, so it cannot be zero.
// 120 ms is the field-proven value shipped in v0.10.0 (commit f32d724); the 180 ms
// value added 60 ms of pure exposure with no measured benefit (raised defensively in
// d8f6a46). Keep this as small as real-world pastes allow; raise it back ONLY with a
// manual paste test against Discord/Slack/Teams, not by default.
constexpr DWORD kPasteSettleDelayMs = 120;

namespace {

// FIX-B1 (R2-2, 261029_0001): ONE write body for both intents. The write shape
// (empty -> text -> the three exclusion formats -> close -> stamp) must not
// drift between the pipeline's paste write and the tooltip's user copy; only
// the ATTRIBUTION differs, and it differs exactly on the last statement.
// `user_intent` = the user pressed the card's copy button, so the result is a
// USER write (NoteUserClipboardCopy) instead of this task's own write.
bool SetClipboardTextIntent(std::wstring_view text, DWORD timeout_ms, bool user_intent) {
    // W1/A2: allocation + NUL-terminated copy lives in AllocGlobalUnicodeText
    // (byte-identical sequence; the helper already GlobalFreed on its internal
    // lock failure, so the !hMem branch below keeps the exact old behavior).
    HGLOBAL hMem = AllocGlobalUnicodeText(text);
    if (!hMem) {
        return false;
    }

    // R6 Phase 3 (audit item 5): RAII scope, see ScopedClipboard note. On
    // SetClipboardData SUCCESS the hMem ownership transfers to the clipboard
    // (Windows destroys it with the next EmptyClipboard); on failure it stays
    // ours and is freed locally - both unchanged, only the explicit close
    // moved into the guard.
    ScopedClipboard clip(nullptr, timeout_ms);
    if (!clip) {
        ::GlobalFree(hMem);
        return false;
    }

    ::EmptyClipboard();
    HANDLE hRes = ::SetClipboardData(CF_UNICODETEXT, hMem);
    if (!hRes) {
        ::GlobalFree(hMem);
        return false;
    }

    // Protect clipboard privacy: prevent Windows 10/11 Clipboard History (Win+V)
    // and cloud clipboard sync from logging or leaking temporary translated text
    // (W1/A1: three byte-identical HGLOBAL blocks -> SetClipboardDword; values
    // and formats unchanged: 1 = monitor-excluded, 0 = no history, 0 = no cloud.)
    SetClipboardDword(g_cfExcludeClipboardProcessing, 1);
    SetClipboardDword(g_cfCanIncludeInHistory, 0);
    SetClipboardDword(g_cfCanUploadToCloud, 0);

    // R1-6: this write is OURS - RestoreClipboard may replace it with the
    // snapshot a task took before it, while any LATER write by anyone else wins.
    // Close FIRST: the sequence increments of the writes above only land at
    // CloseClipboard (see ScopedClipboard::Close).
    clip.Close();
    if (user_intent) {
        NoteUserClipboardCopy();
    } else {
        NoteOwnClipboardWrite();
    }
    return true;
}

} // namespace

bool SetClipboardText(std::wstring_view text, DWORD timeout_ms) {
    return SetClipboardTextIntent(text, timeout_ms, /*user_intent=*/false);
}

bool SetClipboardTextAsUserCopy(std::wstring_view text, DWORD timeout_ms) {
    return SetClipboardTextIntent(text, timeout_ms, /*user_intent=*/true);
}

// SEC Batch B (Medium 2, confirmed per 235500 §5): per-format cap for the
// byte-blob backup loop below. Unbounded GlobalSize-driven copies of heavy
// image formats (CF_DIB/CF_DIBV5 aliases of one screenshot can reach hundreds
// of MB on photo-editor canvases) held peak RSS across the whole multi-second
// translation and could throw bad_alloc on the worker thread. Over-cap formats
// are skipped individually (enumeration continues); RestoreClipboard already
// tolerates missing formats by construction (it only sets what it has, and
// text restore rides on the separate out.text captured above), so a skipped
// giant image degrades gracefully: the user keeps everything else.
// Rejected alternatives per report §5: unconditional bitmap exclusion (breaks
// clipboard-preservation fidelity for small images) and a total budget across
// formats (starvation: one giant format could evict later text formats).
static constexpr SIZE_T kClipboardBackupFormatCap = 4 * 1024 * 1024; // 4 MiB per format

namespace {

// 261231_P1 (FIX-002): bounded delayed-render clipboard backup.
//
// Pre-fix BackupClipboard called GetClipboardData(format) on the calling
// (worker) thread while holding the clipboard OPEN. A delay-render owner that
// does not answer its WM_RENDERFORMAT (hung UI thread) blocks that call inside
// the OS clipboard manager for the built-in 30 s render timeout (measured on
// this Windows build 2026-12-31: the blocked GetClipboardData returns NULL only
// at ~30 s; an intervening OpenClipboard+CloseClipboard or EmptyClipboard from
// another thread does NOT unblock it). The worker therefore stayed busy for up
// to 30 s and the clipboard stayed open the whole time. Since no Win32 API can
// cancel a pending render early, the bound is enforced on the CALLER:
//   - the unchanged open -> sample -> enumerate -> capture sequence runs on a
//     dedicated helper thread (same code, same seq-under-lock atomicity: the
//     sequence is still sampled while the helper owns the open clipboard);
//   - BackupClipboard waits for the helper at most
//     g_clipboard_backup_render_timeout_ms (production default 2000 ms, test
//     seam SetClipboardBackupRenderTimeoutMsForTest);
//   - on timeout the helper is abandoned (detached) and the backup FAILS with
//     the empty snapshot. The caller's R1-6 contract then applies unchanged:
//     BackupClipboard == false -> ClipboardRestoreArmable false -> the RAII
//     restorer is NOT armed and the clipboard is never emptied. The abandoned
//     helper returns when the OS clipboard timeout ends (<= 30 s), closes its
//     own open clipboard through its ScopedClipboard destructor from the same
//     thread that opened it, and exits without touching `out`;
//   - while an abandoned helper is still stuck, later backups fail fast instead
//     of stacking more blocked threads behind the same hung owner.
// Formats that fail to fetch are still skipped exactly as before (a NULL
// GetClipboardData, the per-format 4 MiB cap); the hung-fetch case degrades to
// a failed (empty) backup rather than a partial snapshot because the blocked
// fetch runs on the same open-clipboard thread as the capture.
// ClipboardBackup fields come from the SAME open-clipboard window as before
// (nothing is re-read after a close), so DecideClipboardRestore and the
// ClipboardRestorer RAII semantics are unchanged.
constexpr DWORD kClipboardBackupRenderTimeoutDefaultMs = 2000;
std::atomic<DWORD> g_clipboard_backup_render_timeout_ms{kClipboardBackupRenderTimeoutDefaultMs};
std::atomic<int> g_clipboard_backup_stuck_helpers{0};
// 261231_P1 (FIX-002 follow-up): format id the last timed-out backup was
// fetching when the bounded wait expired (shape-only observability + test seam).
std::atomic<UINT> g_clipboard_backup_last_timeout_format{0};

struct ClipboardBackupShared {
    std::mutex mu;
    std::condition_variable cv;
    bool finished = false;
    bool abandoned = false;
    bool ok = false;
    ClipboardBackup backup;
    std::atomic<UINT> current_format{0};
};

// The pre-261231_P1 BackupClipboard body, run on the helper thread.
bool CaptureClipboardSnapshot(ClipboardBackup& out, DWORD timeout_ms,
                              std::atomic<UINT>& current_format) {
    // R6 Phase 3 (audit item 5): RAII scope - this is the function the
    // exception-safety note above is about (std::vector allocations inside).
    ScopedClipboard clip(nullptr, timeout_ms);
    if (!clip) {
        return false;
    }

    // R1-6: sample the sequence INSIDE the scope - while we own the open
    // clipboard nobody else can write, so this number identifies exactly the
    // state the snapshot below reproduces. RestoreClipboard compares against it
    // to prove "the clipboard is still what we captured" (no replay needed).
    out.seq_at_backup = ::GetClipboardSequenceNumber();

    // Input P2-3 (v0.10.5): remember an ORIGINALLY EMPTY clipboard so
    // RestoreClipboard can return it to empty instead of leaving our temporary
    // paste text behind. Sampled under the open clipboard, so no other process
    // can add or remove formats between the count and the capture below.
    out.was_originally_empty = (::CountClipboardFormats() == 0);

    // Capture text if available (W1/A2: shared reader; on success out.text is
    // assigned exactly like the old inline block; on every missing/empty/
    // unlockable/over-cap failure out.text stays nullopt as before).
    // 261231_P1 (FIX-002 follow-up): record the format id BEFORE the text read.
    // The realistic hang is the delayed-render CF_UNICODETEXT read below, and
    // the shape-only timeout log must name that format (13) instead of 0.
    current_format.store(CF_UNICODETEXT, std::memory_order_relaxed);
    {
        std::wstring clip_text;
        if (ReadClipboardUnicodeText(clip_text)) {
            out.text = std::move(clip_text);
        }
    }

    // Enumerate formats, safely filtering out GDI objects
    // 270101 W1R-F14: skipped non-HGLOBAL formats are collected so the PARTIAL
    // verdict below can consider what the snapshot DID capture (CF_DIB /
    // CF_DIBV5 bytes synthesize CF_BITMAP / CF_PALETTE back on demand).
    std::vector<UINT> skipped_gdi_formats;
    bool have_bitmap_bytes = false;
    UINT fmt = 0;
    while ((fmt = ::EnumClipboardFormats(fmt)) != 0) {
        if (IsGdiClipboardFormat(fmt)) {
            skipped_gdi_formats.push_back(fmt);
            continue;
        }

        // Shape-only progress for the timeout log (the blocked call is this
        // fetch when the wait expires).
        current_format.store(fmt, std::memory_order_relaxed);
        HANDLE hData = ::GetClipboardData(fmt);
        if (!hData) {
            continue;
        }

        SIZE_T sz = ::GlobalSize(hData);
        if (sz > 0 && sz <= kClipboardBackupFormatCap) {
            // 270101 W1R-F14: RAII lock (unlocks on every exit, including a
            // bad_alloc from the vector allocation below - the old raw
            // GlobalLock/Unlock pair leaked the lock count on that unwind).
            // The clipboard's own bytes are the SOURCE, not our copy, so
            // scrub_bytes stays 0.
            ScopedGlobalLockBytes locked(hData);
            if (locked.valid()) {
                std::vector<uint8_t> buffer(sz);
                memcpy(buffer.data(), locked.p, sz);
                out.formats.emplace_back(fmt, std::move(buffer));
                if (fmt == CF_DIB || fmt == CF_DIBV5) {
                    have_bitmap_bytes = true;
                }
            }
        } else if (sz > kClipboardBackupFormatCap) {
            // R1-20: remember that this snapshot is PARTIAL - RestoreClipboard
            // must never empty a clipboard it cannot fully reproduce.
            out.partial = true;
            DIAG_F("WIN32_INPUT/BackupClipboard/001: format %u size %zu exceeds cap %zu; skipping backup of this format (snapshot marked partial)\n",
                   fmt, sz, kClipboardBackupFormatCap);
        }
    }

    // 270101 W1R-F14: a skipped non-HGLOBAL format the snapshot cannot
    // reproduce from a captured synthesis source is lost content - mark the
    // snapshot PARTIAL (R1-20) so the restore ladder never treats it as
    // complete, and log shape-only (format id only, never bytes).
    for (const UINT skipped : skipped_gdi_formats) {
        if (SkippedGdiClipboardFormatLosesContent(skipped, have_bitmap_bytes)) {
            out.partial = true;
            DIAG_F("WIN32_INPUT/BackupClipboard/007: non-HGLOBAL format %u skipped without a captured synthesis source; snapshot marked partial\n",
                   skipped);
        }
    }

    return true;
}

void RunClipboardBackupHelper(std::shared_ptr<ClipboardBackupShared> shared, DWORD timeout_ms) {
    ClipboardBackup captured;
    bool ok = false;
    try {
        ok = CaptureClipboardSnapshot(captured, timeout_ms, shared->current_format);
    } catch (const std::exception& e) {
        // Shape-only: the exception CLASS only (same discipline as the worker's
        // back-translate boundary; e.what() can carry free-form paths/sizes).
        const char* failure_class = "std_exception";
        if (dynamic_cast<const std::bad_alloc*>(&e) != nullptr) {
            failure_class = "bad_alloc";
        } else if (dynamic_cast<const std::length_error*>(&e) != nullptr) {
            failure_class = "length_error";
        } else if (dynamic_cast<const std::logic_error*>(&e) != nullptr) {
            failure_class = "logic_error";
        } else if (dynamic_cast<const std::runtime_error*>(&e) != nullptr) {
            failure_class = "runtime_error";
        }
        DIAG_F("WIN32_INPUT/BackupClipboard/004: clipboard capture threw class=%s; backup failed\n",
               failure_class);
        ok = false;
    } catch (...) {
        DIAG_F("WIN32_INPUT/BackupClipboard/005: clipboard capture threw unknown exception; backup failed\n");
        ok = false;
    }
    bool orphan = false;
    {
        std::lock_guard<std::mutex> lock(shared->mu);
        orphan = shared->abandoned;
        if (!orphan) {
            shared->ok = ok;
            shared->backup = std::move(captured);
            shared->finished = true;
        }
    }
    if (orphan) {
        // The waiter already counted this helper as stuck (it incremented under
        // the same mutex before leaving it; the lock above ordered the pair).
        g_clipboard_backup_stuck_helpers.fetch_sub(1, std::memory_order_acq_rel);
    }
    shared->cv.notify_all();
}

} // namespace

bool BackupClipboard(ClipboardBackup& out, DWORD timeout_ms) {
    out.text.reset();
    out.formats.clear();
    out.seq_at_backup = 0;
    out.partial = false;
    out.was_originally_empty = false;

    // 261231_P1 (FIX-002): fail fast while a previous fetch is still stuck
    // behind a hung delayed-render owner: another helper would only block too.
    if (g_clipboard_backup_stuck_helpers.load(std::memory_order_acquire) > 0) {
        DIAG_F("WIN32_INPUT/BackupClipboard/002: a previous delayed-render fetch is still blocked behind a hung clipboard owner; backup skipped\n");
        return false;
    }

    const DWORD render_timeout_ms =
        g_clipboard_backup_render_timeout_ms.load(std::memory_order_relaxed);
    auto shared = std::make_shared<ClipboardBackupShared>();
    std::thread helper;
    try {
        helper = std::thread(RunClipboardBackupHelper, shared, timeout_ms);
    } catch (...) {
        DIAG_F("WIN32_INPUT/BackupClipboard/006: clipboard capture helper thread could not be started; backup skipped\n");
        return false;
    }

    bool finished = false;
    {
        std::unique_lock<std::mutex> lock(shared->mu);
        finished = shared->cv.wait_for(lock, std::chrono::milliseconds(render_timeout_ms),
                                       [&shared]() { return shared->finished; });
        if (!finished) {
            // Still holding the lock: the helper's finalize path takes the same
            // lock before reading `abandoned`, so it either publishes a result
            // we pick up on the next branch or becomes an orphan that
            // self-releases when the OS clipboard timeout ends.
            shared->abandoned = true;
            g_clipboard_backup_stuck_helpers.fetch_add(1, std::memory_order_acq_rel);
        }
    }
    if (!finished) {
        if (helper.joinable()) {
            helper.detach();
        }
        const UINT blocked_format = shared->current_format.load(std::memory_order_relaxed);
        g_clipboard_backup_last_timeout_format.store(blocked_format, std::memory_order_relaxed);
        DIAG_F("WIN32_INPUT/BackupClipboard/003: delayed-render fetch did not finish within %lu ms "
               "(format=%u); backup abandoned (the detached helper returns at the OS clipboard "
               "timeout and closes its clipboard; stuck=%d)\n",
               static_cast<unsigned long>(render_timeout_ms),
               static_cast<unsigned int>(blocked_format),
               g_clipboard_backup_stuck_helpers.load(std::memory_order_acquire));
        return false;
    }
    if (helper.joinable()) {
        helper.join();
    }
    if (shared->ok) {
        out = std::move(shared->backup);
        return true;
    }
    return false;
}

// 261231_P1 (FIX-002): test seams for the bounded backup.
//   - SetClipboardBackupRenderTimeoutMsForTest installs the wait budget the
//     synthetic hung-delayed-render test needs (production default 2000 ms);
//     passing 0 restores the default via the getter-free contract below.
//   - ClipboardBackupStuckHelperCountForTest exposes the abandoned-helper count
//     so the test can wait for the orphan to finish before restoring the
//     ambient clipboard.
void SetClipboardBackupRenderTimeoutMsForTest(DWORD timeout_ms) {
    g_clipboard_backup_render_timeout_ms.store(
        timeout_ms == 0 ? kClipboardBackupRenderTimeoutDefaultMs : timeout_ms,
        std::memory_order_relaxed);
}

DWORD ClipboardBackupRenderTimeoutMsForTest() {
    return g_clipboard_backup_render_timeout_ms.load(std::memory_order_relaxed);
}

int ClipboardBackupStuckHelperCountForTest() {
    return g_clipboard_backup_stuck_helpers.load(std::memory_order_acquire);
}

// 261231_P1 (FIX-002 follow-up): format id of the last timed-out backup fetch
// (0 = no timeout yet). The hung CF_UNICODETEXT test asserts this names the
// text format, not the enumeration-loop default 0.
UINT ClipboardBackupLastTimeoutFormatForTest() {
    return g_clipboard_backup_last_timeout_format.load(std::memory_order_relaxed);
}

ClipboardRestoreAction DecideClipboardRestore(const ClipboardBackup& backup, DWORD current_seq,
                                              DWORD own_write_seq) {
    // 1) Nothing captured (a failed BackupClipboard, or a clipboard that held
    //    only GDI formats). There is no snapshot to put back, so the only
    //    possible effect of a restore is destruction: refuse.
    if (!HasClipboardBackupPayload(backup)) {
        return ClipboardRestoreAction::SkipEmptyBackup;
    }
    // 2) The live sequence is still the snapshot's. Nobody wrote the clipboard
    //    since we captured it, so the user's content is ALREADY in place - and
    //    an EmptyClipboard replay could only lose what the snapshot does not
    //    contain (R1-20: a >4 MiB format skipped by the backup cap). No write.
    if (backup.seq_at_backup != 0 && current_seq == backup.seq_at_backup) {
        return ClipboardRestoreAction::AlreadyIntact;
    }
    // 3) The clipboard holds a write that is NOT ours (the user copied during
    //    the multi-second translation, a clipboard manager wrote, ...). Their
    //    content wins: replaying the pre-task snapshot would silently destroy a
    //    copy they just made. own_write_seq == 0 means "we never wrote it".
    if (own_write_seq == 0 || current_seq != own_write_seq) {
        return ClipboardRestoreAction::SkipForeignWrite;
    }
    // 4) The clipboard provably holds OUR own last write (the capture chord's
    //    copied selection or the translated text): replacing it with the user's
    //    pre-task snapshot is exactly the restorer's job, and it destroys
    //    nothing that was not ours.
    return ClipboardRestoreAction::Restore;
}

namespace {

// One shape-only line per restore decision: F-01/C-10 of the step-5 review note
// that the pre-fix code logged nothing, so "restored the user's clipboard" and
// "restored nothing" were indistinguishable in the field log. Sequence numbers
// are counters, never user content.
void LogClipboardRestoreDecision(ClipboardRestoreAction action, const ClipboardBackup& backup,
                                 DWORD current_seq) {
    const unsigned long backup_seq = static_cast<unsigned long>(backup.seq_at_backup);
    const unsigned long cur = static_cast<unsigned long>(current_seq);
    const unsigned long own = static_cast<unsigned long>(OwnClipboardWriteSeq());
    switch (action) {
    case ClipboardRestoreAction::SkipEmptyBackup:
        DIAG_F("WIN32_INPUT/RestoreClipboard/001: backup carries no payload (failed or empty snapshot); clipboard left untouched "
               "(seq_at_backup=%lu current=%lu own=%lu)\n",
               backup_seq, cur, own);
        break;
    case ClipboardRestoreAction::AlreadyIntact:
        DIAG_F("WIN32_INPUT/RestoreClipboard/002: clipboard sequence still equals the snapshot (seq=%lu partial=%d); nothing to restore, "
               "no EmptyClipboard issued\n",
               backup_seq, backup.partial ? 1 : 0);
        break;
    case ClipboardRestoreAction::SkipForeignWrite:
        // scope=1 means the own slot is the calling TASK's stamp (FIX-B1), so a
        // logged own= value that differs from current= is a foreign write seen
        // from a task; scope=0 is the process-wide fallback (drag path/tests).
        DIAG_F("WIN32_INPUT/RestoreClipboard/003: clipboard was written by someone else after our last write (seq_at_backup=%lu current=%lu "
               "own=%lu scope=%d); keeping the newer content, restore skipped\n",
               backup_seq, cur, own, t_active_clipboard_task_scope ? 1 : 0);
        break;
    case ClipboardRestoreAction::Restore:
        DIAG_F("WIN32_INPUT/RestoreClipboard/004: clipboard holds our own write (seq=%lu partial=%d); replaying the snapshot\n", cur,
               backup.partial ? 1 : 0);
        break;
    }
}

} // namespace

bool RestoreClipboard(const ClipboardBackup& in, DWORD timeout_ms) {
    // R1-6/R1-20: decide BEFORE touching the clipboard. The pre-fix code opened
    // the clipboard, called EmptyClipboard() unconditionally and only then
    // discovered it had nothing (or something stale) to put back, which
    // permanently wiped whatever the user had copied.
    DWORD current_seq = ::GetClipboardSequenceNumber();
    ClipboardRestoreAction action =
        DecideClipboardRestore(in, current_seq, OwnClipboardWriteSeq());
    if (action != ClipboardRestoreAction::Restore) {
        LogClipboardRestoreDecision(action, in, current_seq);
        // Input P2-3 (v0.10.5): an originally-empty clipboard has no payload,
        // so the ladder above refuses to replay it (SkipEmptyBackup) - but the
        // paste path's temporary translated text must not LINGER on a clipboard
        // that held nothing before the task. Empty it back IF AND ONLY IF the
        // live sequence still proves it holds THIS process's own write: a user
        // copy made after the paste is a foreign write and always wins.
        if (action == ClipboardRestoreAction::SkipEmptyBackup && in.was_originally_empty) {
            if (OwnClipboardWriteSeq() != 0 && current_seq == OwnClipboardWriteSeq()) {
                ScopedClipboard clip(nullptr, timeout_ms);
                if (!clip) {
                    return false;
                }
                // Re-verify under the open clipboard exactly like the Restore
                // branch below: the OpenClipboard contention backoff can take
                // the whole timeout, and a copy landing in that window wins.
                current_seq = ::GetClipboardSequenceNumber();
                if (OwnClipboardWriteSeq() == 0 || current_seq != OwnClipboardWriteSeq()) {
                    return false;
                }
                ::EmptyClipboard();
                clip.Close();
                NoteOwnClipboardWrite();
                DIAG_F("WIN32_INPUT/RestoreClipboard/005: originally-empty clipboard restored to empty "
                       "(our paste write removed; seq=%lu)\n",
                       static_cast<unsigned long>(current_seq));
                return true;
            }
        }
        return ClipboardRestoreReportsConfirmed(action);
    }

    // R6 Phase 3 (audit item 5): RAII scope, see ScopedClipboard note.
    ScopedClipboard clip(nullptr, timeout_ms);
    if (!clip) {
        return false;
    }

    // Re-decide while we OWN the open clipboard: ScopedClipboard's contention
    // retry can take up to the timeout budget, and a copy landing in that window
    // must still win. With the clipboard open nobody can write between this
    // check and the EmptyClipboard below, and no writes of ours are pending, so
    // this sample is the fully committed value.
    current_seq = ::GetClipboardSequenceNumber();
    action = DecideClipboardRestore(in, current_seq, OwnClipboardWriteSeq());
    if (action != ClipboardRestoreAction::Restore) {
        LogClipboardRestoreDecision(action, in, current_seq);
        return ClipboardRestoreReportsConfirmed(action);
    }

    ::EmptyClipboard();

    if (!in.formats.empty()) {
        // Check if CF_UNICODETEXT is present in formats
        bool has_unicode_text = false;
        for (const auto& [fmt, _] : in.formats) {
            if (fmt == CF_UNICODETEXT) {
                has_unicode_text = true;
                break;
            }
        }

        for (const auto& [fmt, data] : in.formats) {
            // Skip GDI formats and empty data
            if (IsGdiClipboardFormat(fmt) || data.empty()) {
                continue;
            }

            // If CF_UNICODETEXT is present, let Windows synthesize CF_TEXT and CF_OEMTEXT automatically
            if (has_unicode_text && (fmt == CF_TEXT || fmt == CF_OEMTEXT)) {
                continue;
            }

            HGLOBAL hMem = ::GlobalAlloc(GMEM_MOVEABLE, data.size());
            if (!hMem) {
                continue;
            }

            void* ptr = ::GlobalLock(hMem);
            if (!ptr) {
                ::GlobalFree(hMem);
                continue;
            }

            memcpy(ptr, data.data(), data.size());
            ::GlobalUnlock(hMem);

            if (!::SetClipboardData(fmt, hMem)) {
                ::GlobalFree(hMem);
            }
        }
    } else if (in.text.has_value()) {
        // Fallback text restore (W1/A2: shared allocator. Old shape: allocate;
        // if the block exists, write it and set; GlobalFree on lock failure
        // (inside the helper now) or SetClipboardData failure — identical).
        HGLOBAL hMem = AllocGlobalUnicodeText(*in.text);
        if (hMem) {
            if (!::SetClipboardData(CF_UNICODETEXT, hMem)) {
                ::GlobalFree(hMem);
            }
        }
    }

    // R1-6: the clipboard now holds what this process just restored, so a
    // second restore attempt in the same task (F7's retry discipline) sees it
    // as OUR write and is allowed to replay the same snapshot instead of
    // mistaking it for a foreign copy. Close first: the sequence only shows the
    // writes above after CloseClipboard (see ScopedClipboard::Close).
    clip.Close();
    NoteOwnClipboardWrite();
    return true;
}

ClipboardPrePasteRebaseline RebaselineClipboardBeforePaste(const ClipboardBackup& backup,
                                                           ClipboardBackup& out_stash,
                                                           DWORD timeout_ms) {
    out_stash = ClipboardBackup{};

    // Both samples are post-close reads: the committed value, exactly the sample
    // the restore ladder uses (an in-scope read under-reports by the pending
    // SetClipboardData count - see ScopedClipboard::Close).
    const DWORD live_seq = ::GetClipboardSequenceNumber();
    const DWORD task_seq = OwnClipboardWriteSeq() != 0 ? OwnClipboardWriteSeq() : backup.seq_at_backup;
    if (live_seq == 0 || task_seq == 0) {
        // No usable sequence on one side (window-station denial, or a task that
        // neither wrote nor captured one). Keep the pre-fix behaviour instead of
        // re-stashing on a guess.
        return ClipboardPrePasteRebaseline::SequenceUnknown;
    }
    if (!ClipboardForeignWriteObserved(live_seq, task_seq)) {
        return ClipboardPrePasteRebaseline::SameAsTaskWrite;
    }

    // Positive evidence: somebody wrote the clipboard after this task's own
    // write (the user's tooltip copy, a password manager, a sync manager).
    // SetClipboardText below is about to destroy that content, so capture it
    // NOW and let the caller re-publish it after the paste.
    const unsigned long live = static_cast<unsigned long>(live_seq);
    const unsigned long task = static_cast<unsigned long>(task_seq);
    if (BackupClipboard(out_stash, timeout_ms) && HasClipboardBackupPayload(out_stash)) {
        DIAG_F("WIN32_INPUT/RebaselineClipboardBeforePaste/001: clipboard changed under this task (live=%lu task=%lu); re-stashed the "
               "live content (formats=%zu partial=%d) to re-publish it after the paste\n",
               live, task, out_stash.formats.size(), out_stash.partial ? 1 : 0);
        return ClipboardPrePasteRebaseline::StashedUserCopy;
    }

    // The stash failed (clipboard contended, or nothing capturable in it). The
    // fix-list's accepted fallback: keep the PRE-TASK snapshot as the restore
    // target so the translated text never stays on the clipboard, and say so
    // honestly - the mid-task content is forfeit because the paste write below
    // overwrites it either way.
    out_stash = ClipboardBackup{};
    DIAG_F("WIN32_INPUT/RebaselineClipboardBeforePaste/002: clipboard changed under this task (live=%lu task=%lu) but it could not "
           "be re-stashed; keeping the pre-task snapshot (the mid-task copy cannot be re-published)\n",
           live, task);
    return ClipboardPrePasteRebaseline::StashFailed;
}

// ---- REQ-027 (Phase A §A-2): EditCaretTracker --------------------------------
//
// "Translate from the previous translation point up to the caret" offset
// tracking, gated by the B-6b EM_* capability probe (ProbeEmCapability) on
// the CategoryB path - window class names never feed the verdict.
// Public contract and design references: win32_input.hpp §REQ-027 block and
// docs/260907_0001 §A-2 (§2.2.A2 contract, §2.3.A2 state, §2.4.A2 HWND
// resolution, §2.5.A2 deadlock guard, §2.6.A2 selection sequence, §2.9.A2
// REQ-017/023 alignment). All state is file-local and mutex-guarded: the map
// is worker-thread-only today, but the mutex documents safety across
// jthread stop/restart boundaries (I4 pattern, design §2.3.A2).
namespace edit_caret {

struct Key {
    HWND focus_hwnd = nullptr;
    DWORD pid = 0;
    bool operator==(const Key& o) const {
        return focus_hwnd == o.focus_hwnd && pid == o.pid;
    }
};

struct KeyHash {
    size_t operator()(const Key& k) const {
        // HWND values differ mostly in the low bits; mix once before xoring
        // the pid so distinct (hwnd,pid) pairs do not collide trivially.
        auto h = static_cast<size_t>(reinterpret_cast<uintptr_t>(k.focus_hwnd));
        h = (h >> 4) ^ (h << 8);
        return h ^ (static_cast<size_t>(k.pid) * 0x9E3779B9u);
    }
};

// REQ-034 F2-B': sentinel for a baseline document-length sample that could
// not be taken (WM_GETTEXTLENGTH timed out - same §2.5.A2 budget as the
// rest of the EM family). DIAG-only; never compared against a real offset.
constexpr DWORD kBaselineUnknown = UINT32_MAX;

struct Entry {
    DWORD offset = 0;          // UTF-16 code-unit index of the last replacement end
    // REQ-034 F2-B' auxiliary signal: document length (WM_GETTEXTLENGTH) at
    // the moment the offset was stored. Logged by the leading-CRLF self-
    // correction DIAG (/010) for drift attribution only - the PRIMARY verdict
    // is the measured capture prefix (design 260907 173700 §4.1 F2-B'), so
    // this value never gates selection geometry (Boring Technology).
    DWORD baseline_textlen = kBaselineUnknown;
    uint64_t last_used_ms = 0; // LRU stamp (GetTickCount64)
};

// §2.3.A2 memory upper bound: 64 entries max, oldest used-time evicted.
constexpr size_t kMaxEntries = 64;
// §2.5.A2 deadlock guard: no EM_* call may block the worker past 100 ms.
constexpr DWORD kEmTimeoutMs = 100;

std::mutex g_mutex;
std::unordered_map<Key, Entry, KeyHash> g_map;

// DP-5: EM_GETSEL requery failures in NotifyReplacement that fell back to the
// last+pasted_cch estimate. The running counter is logged with every /005
// line so a diag trace can observe estimate drift across a session.
std::atomic<uint64_t> g_requery_failures{0};

// §2.4.A2: resolve the focus-control candidate for the captured top-level
// target hwnd. GetGUIThreadInfo is callable from this (worker) thread for a
// foreign thread and never blocks. A null hwndFocus falls back to the
// top-level hwnd itself (some apps ARE their control); a candidate that is
// not a live window or belongs to nothing resolvable returns false (DP-4(d)
// fail-open: caller falls back to SelectMessageBlock).
bool ResolveFocusCandidate(HWND target, Key& out) {
    if (!target || !::IsWindow(target)) {
        return false;
    }
    DWORD pid = 0;
    const DWORD tid = ::GetWindowThreadProcessId(target, &pid);
    if (tid == 0 || pid == 0) {
        return false;
    }
    HWND focus = nullptr;
    GUITHREADINFO gti = {};
    gti.cbSize = sizeof(gti);
    if (::GetGUIThreadInfo(tid, &gti)) {
        focus = gti.hwndFocus;
    }
    if (!focus) {
        focus = target;
    }
    if (!::IsWindow(focus)) {
        return false;
    }
    out.focus_hwnd = focus;
    out.pid = pid;
    return true;
}

// B-6b (design 192100 §2.3, VP ruling 260907 21:55): the §2.4.A2 class-name
// whitelist IsStandardEditClass is RETIRED (deleted, zero references kept).
// Entry into the EM path is decided by ProbeEmCapability below - how the
// control actually answers the EM_* family - so future EM-capable controls
// are adopted automatically and the whitelist's false negatives cannot
// recur. The class name survives ONLY as QA attribution in DIAG logs.

// Best-effort UTF-8 rendering of the window class name for DIAG attribution
// (never consulted for a verdict). out is always NUL-terminated; the string
// is empty when the class query itself fails.
void ClassNameUtf8(HWND hwnd, char (&out)[128]) {
    out[0] = '\0';
    wchar_t cls[64] = {};
    if (::GetClassNameW(hwnd, cls, static_cast<int>(sizeof(cls) / sizeof(cls[0]))) == 0) {
        return;
    }
    ::WideCharToMultiByte(CP_UTF8, 0, cls, -1, out, static_cast<int>(sizeof(out)),
                          nullptr, nullptr);
}

// §2.5.A2: EVERY cross-process EM_* call goes through this wrapper so a hung
// or message-pump-busy target can never stall the worker beyond
// kEmTimeoutMs. Returns false on any failure or timeout. result receives the
// message return value (callers that need out-parameters, e.g. EM_GETSEL,
// pass their own buffers - see QueryEmSelection below).
bool SendEm(HWND hwnd, UINT msg, WPARAM w, LPARAM l, ULONG_PTR& result) {
    result = 0;
    return ::SendMessageTimeoutW(hwnd, msg, w, l,
                                 SMTO_ABORTIFHUNG | SMTO_BLOCK, kEmTimeoutMs,
                                 &result) != 0;
}

// Input P2-1 (v0.10.5): the ONE read of the current EM selection range, shared
// by every EditCaretTracker consumer below. The offsets come back through the
// EM_GETSEL OUT-POINTER parameters as full 32-bit DWORDs - win32k marshals
// both pointers for the calling process even across process boundaries
// (EM_GETSEL owns the dedicated SfnOPTOUTLPDWORDOPTOUTLPDWORD thunk), so the
// old packed-return LOWORD/HIWORD path and its 65,535-code-unit saturation
// (false empty selection / EM_SETSEL(0, 65535) whole-document overwrite on
// long documents) are gone.
// Input P2-1 round 2 (v0.10.5): the thunk copies its staging buffer back
// UNCONDITIONALLY, so a target that does NOT handle EM_GETSEL (DefWindowProc
// returns 0 without touching the out DWORDs) hands us uninitialized
// kernel-pool garbage where the pre-pointer code read the packed return 0.
// A real edit control always reports through BOTH channels consistently:
// the documented return is the packed selection, which is 0 ONLY for a (0,0)
// caret (where its out DWORDs are (0,0) too) and -1 past 64K (out DWORDs
// still valid). So a zero return with nonzero out DWORDs is proof the target
// ignored the message: coerce back to the established (0,0) "unhandled"
// shape. This restores the pre-change classification of generic windows
// (B-6b: NotCapable / kEditCaretUnknown) while keeping full 32-bit offsets
// for every target that actually answers EM_GETSEL.
bool QueryEmSelection(HWND focus, DWORD& out_start, DWORD& out_end) {
    out_start = 0;
    out_end = 0;
    ULONG_PTR em_result = 0;
    if (!SendEm(focus, EM_GETSEL, reinterpret_cast<WPARAM>(&out_start),
                reinterpret_cast<LPARAM>(&out_end), em_result)) {
        return false;
    }
    if (em_result == 0) {
        out_start = 0;
        out_end = 0;
    }
    return true;
}

// §2.3.B-6b: read-only EM_* capability probe. Every message goes through
// SendEm (SendMessageTimeoutW, 100 ms cap, SMTO_ABORTIFHUNG) so a hung or
// pump-busy target cannot stall the worker (§2.5.A2 deadlock bound), and
// EM_SETSEL is NEVER sent here (the probe mutates nothing). The verdict is
// the pure ClassifyEmProbe over the collected signals - no class names.
// VP-approved hardening over the §2.3 pseudocode: SendMessageTimeoutW also
// returns SUCCESS when DefWindowProc answers 0 to an UNHANDLED message, so
// the ambiguous (0,0) EM_GETSEL reply additionally requires positive EM line
// -model evidence (EM_GETLINECOUNT >= 1, plus EM_LINEFROMCHAR for a non-empty
// document) before Capable is granted. Fast paths (timeout / meaningful
// selection) cost a single message, same traffic as the pre-B-6b hot path.
EmCapability ProbeEmCapability(HWND focus) {
    EmProbeSignals s{};
    // Input P2-1: full 32-bit offsets via the out-pointers (QueryEmSelection,
    // which coerces the kernel-marshaled garbage of non-EM targets back to
    // (0,0) - see its round-2 contract); the (0,0) ambiguous case the
    // cross-checks below disambiguate is therefore unchanged from the
    // pre-pointer behavior.
    s.getsel_handled = edit_caret::QueryEmSelection(focus, s.sel_start, s.sel_end);
    if (!s.getsel_handled || s.sel_start != 0 || s.sel_end != 0) {
        return ClassifyEmProbe(s); // NotCapable (timeout) or Capable (meaningful reply)
    }
    // Ambiguous (0,0): cross-check with independent read-only queries.
    s.limit_ok = SendEm(focus, EM_GETLIMITTEXT, 0, 0, s.limittext);
    s.len_ok = SendEm(focus, WM_GETTEXTLENGTH, 0, 0, s.textlen);
    s.count_ok = SendEm(focus, EM_GETLINECOUNT, 0, 0, s.linecount);
    if (s.len_ok && s.textlen > 0) {
        ULONG_PTR line = 0;
        s.linefromchar_ok =
            SendEm(focus, EM_LINEFROMCHAR, static_cast<WPARAM>(-1), 0, line);
    }
    return ClassifyEmProbe(s);
}

// W1/A3 (session 260910_0007): C++20 assoc-container overload. Same predicate
// (`!::IsWindow(k.focus_hwnd)` — dead focus window), same callers (they hold
// g_mutex), same result set. The erase count is discarded exactly as the old
// manual loop discarded each erase's return value.
void PurgeDeadEntriesLocked() {
    std::erase_if(g_map, [](const auto& kv) { return !::IsWindow(kv.first.focus_hwnd); });
}

// Inserts or refreshes key's entry and refreshes its LRU stamp. Caller must
// hold g_mutex. Enforces the kMaxEntries upper bound by evicting the entry
// with the oldest last_used_ms (§2.3.A2 lifecycle (c)).
// REQ-034 F2-B': baseline_textlen is stored alongside the offset at every
// save site (TrySelectNewText start store, NotifyReplacement requery/
// estimate, self-correct) so the /010 DIAG can attribute drift.
void StoreLocked(const Key& key, DWORD offset, DWORD baseline_textlen) {
    const uint64_t now = ::GetTickCount64();
    auto it = g_map.find(key);
    if (it != g_map.end()) {
        it->second.offset = offset;
        it->second.baseline_textlen = baseline_textlen;
        it->second.last_used_ms = now;
        return;
    }
    if (g_map.size() >= kMaxEntries) {
        auto oldest = g_map.begin();
        for (auto i = g_map.begin(); i != g_map.end(); ++i) {
            if (i->second.last_used_ms < oldest->second.last_used_ms) {
                oldest = i;
            }
        }
        g_map.erase(oldest);
    }
    g_map.emplace(key, Entry{offset, baseline_textlen, now});
}

// ---- W1/A3 headless test seams (declared in win32_input.hpp) ----------------
// Drive PurgeDeadEntriesLocked directly against synthetic composite keys so
// the erase_if rewrite is differentially pinned against the old manual
// erase-loop semantics (dead focus window removed, live window + its data
// survive, other keys untouched). No production caller uses these.
bool TestInsertEntry(HWND focus_hwnd, DWORD pid, DWORD offset) {
    std::lock_guard<std::mutex> lock(g_mutex);
    return g_map
        .insert_or_assign(Key{focus_hwnd, pid},
                          Entry{offset, kBaselineUnknown, ::GetTickCount64()})
        .second; // true = newly inserted, false = overwritten
}

bool TestHasEntry(HWND focus_hwnd, DWORD pid) {
    std::lock_guard<std::mutex> lock(g_mutex);
    return g_map.find(Key{focus_hwnd, pid}) != g_map.end();
}

void TestPurgeDeadEntries() {
    std::lock_guard<std::mutex> lock(g_mutex);
    PurgeDeadEntriesLocked();
}

} // namespace edit_caret

// §2.6.A2 step 1: EM_GETSEL(last-known .. caret) selection. See header for
// the true/false contract. Any failure leaves the map untouched or returns
// false so the caller's SelectMessageBlock fallback reproduces the exact
// pre-REQ-027 behavior (regression-safe by construction).
bool EditCaretTracker_TrySelectNewText(HWND hwnd) {
    edit_caret::Key key{};
    if (!edit_caret::ResolveFocusCandidate(hwnd, key)) {
        DIAG_F("WIN32_INPUT/EditCaretTracker/002: focus candidate unresolved (hwnd=%p); fallback to SelectMessageBlock\n",
               reinterpret_cast<void*>(hwnd));
        return false;
    }
    // B-6b: capability probe replaces the class whitelist. The class name is
    // logged for QA attribution ONLY (app metadata, never user content) and
    // never feeds the verdict. Unknown/NotCapable both fall back to
    // SelectMessageBlock; only the DIAG code differs (/006 vs /007) so the
    // E2E matrix can attribute fallbacks to inconclusive vs refused EM_*.
    char cls_u8[128] = {};
    edit_caret::ClassNameUtf8(key.focus_hwnd, cls_u8);
    const EmCapability capability = edit_caret::ProbeEmCapability(key.focus_hwnd);
    if (capability == EmCapability::Unknown) {
        DIAG_F("WIN32_INPUT/EditCaretTracker/006: EM capability inconclusive (class '%s' attribution only, hwnd=%p); conservative fallback to SelectMessageBlock\n",
               cls_u8, reinterpret_cast<void*>(key.focus_hwnd));
        return false;
    }
    if (capability == EmCapability::NotCapable) {
        DIAG_F("WIN32_INPUT/EditCaretTracker/007: EM_* not handled (class '%s' attribution only, hwnd=%p); fallback to SelectMessageBlock\n",
               cls_u8, reinterpret_cast<void*>(key.focus_hwnd));
        return false;
    }
    DIAG_LOG("EditCaretTracker", "focus_class=%s hwnd=%p capability=capable",
             cls_u8, reinterpret_cast<const void*>(key.focus_hwnd));

    // EM_GETSEL through the out-pointer form: the offsets come back as full
    // 32-bit DWORDs (win32k marshals both pointers cross-process, so documents
    // past 65,535 UTF-16 units no longer saturate into a false empty selection
    // or a truncated EM_SETSEL - Input P2-1, v0.10.5).
    DWORD sel_start = 0;
    DWORD sel_end = 0;
    if (!edit_caret::QueryEmSelection(key.focus_hwnd, sel_start, sel_end)) {
        DIAG_F("WIN32_INPUT/EditCaretTracker/001: EM_GETSEL failed/timed out (hwnd=%p gle=%lu); fallback\n",
               reinterpret_cast<void*>(key.focus_hwnd), ::GetLastError());
        return false;
    }
    (void)sel_start; // the selection start is not consulted on this path

    // REQ-034 F2-B': baseline document length sampled with the start point
    // (auxiliary DIAG signal only - see Entry::baseline_textlen). The stored
    // start stays the pipeline-observed caret; geometry is unchanged.
    ULONG_PTR textlen_res = 0;
    const bool len_ok =
        edit_caret::SendEm(key.focus_hwnd, WM_GETTEXTLENGTH, 0, 0, textlen_res);
    const DWORD baseline = len_ok ? static_cast<DWORD>(textlen_res)
                                  : edit_caret::kBaselineUnknown;

    std::lock_guard<std::mutex> lock(edit_caret::g_mutex);
    edit_caret::PurgeDeadEntriesLocked();
    DWORD last = 0;
    const auto it = edit_caret::g_map.find(key);
    if (it != edit_caret::g_map.end()) {
        last = it->second.offset;
    }
    // §2.3.A2 lifecycle (b): the document shrank below the stored point
    // (user deleted text during the translation network delay - DP-4(b)).
    // Reset to 0 = select from text start (safe, pre-REQ-027 geometry).
    if (last > sel_end) {
        DIAG_F("WIN32_INPUT/EditCaretTracker/004: stored offset %lu > caret %lu (hwnd=%p); clamped to 0\n",
               last, sel_end, reinterpret_cast<void*>(key.focus_hwnd));
        last = 0;
    }

    ULONG_PTR set_sel_result = 0;
    if (!edit_caret::SendEm(key.focus_hwnd, EM_SETSEL, static_cast<WPARAM>(last),
                            static_cast<LPARAM>(sel_end), set_sel_result)) {
        DIAG_F("WIN32_INPUT/EditCaretTracker/003: EM_SETSEL(%lu,%lu) failed/timed out (hwnd=%p gle=%lu); fallback\n",
               last, sel_end, reinterpret_cast<void*>(key.focus_hwnd), ::GetLastError());
        return false;
    }
    // Remember the start point used for this Enter so a later NotifyReplacement
    // can compute the estimate (last + pasted_cch) even without a focus hwnd.
    edit_caret::StoreLocked(key, last, baseline);
    DIAG_LOG("EditCaretTracker", "em_setselect hwnd=%p last=%lu caret=%lu",
             reinterpret_cast<const void*>(key.focus_hwnd), last, sel_end);
    return true;
}

// REQ-034 F2-B' (design 260907 173700 §4.1 rule 4, debug §F2): self-correction
// re-selection, driven exclusively by CopySelectedText when the EM-path
// capture begins with a leading CRLF - measured proof the stored start points
// at a user-inserted (out-of-band) newline. Re-selects [0..caret) (the safe
// whole-block geometry shared with SelectMessageBlock, C-4) and stores start
// 0. ONCE per Enter by construction: a stored start of 0 refuses (a second
// capture would be byte-identical - the document itself begins with the
// newline), so the retry can never bounce. Same gates as TrySelectNewText
// (focus resolution + capability probe + §2.5.A2 100 ms budget).
bool EditCaretTracker_TrySelfCorrectReSelect(HWND hwnd) {
    edit_caret::Key key{};
    if (!edit_caret::ResolveFocusCandidate(hwnd, key)) {
        return false;
    }
    if (edit_caret::ProbeEmCapability(key.focus_hwnd) != EmCapability::Capable) {
        return false; // fallback geometry never drifts this way (design §2.1.1)
    }
    DWORD sel_start = 0;
    DWORD sel_end = 0;
    if (!edit_caret::QueryEmSelection(key.focus_hwnd, sel_start, sel_end)) {
        return false;
    }
    (void)sel_start; // only the caret (selection end) drives the re-select
    ULONG_PTR textlen_res = 0;
    const bool len_ok =
        edit_caret::SendEm(key.focus_hwnd, WM_GETTEXTLENGTH, 0, 0, textlen_res);
    const DWORD baseline_now = len_ok ? static_cast<DWORD>(textlen_res)
                                      : edit_caret::kBaselineUnknown;

    std::lock_guard<std::mutex> lock(edit_caret::g_mutex);
    edit_caret::PurgeDeadEntriesLocked();
    const auto it = edit_caret::g_map.find(key);
    if (it == edit_caret::g_map.end() || it->second.offset == 0) {
        return false; // untracked or already whole-block: retry budget spent
    }
    const DWORD drifted_start = it->second.offset;
    const DWORD stored_baseline = it->second.baseline_textlen;

    ULONG_PTR set_sel_result = 0;
    if (!edit_caret::SendEm(key.focus_hwnd, EM_SETSEL, static_cast<WPARAM>(0),
                            static_cast<LPARAM>(sel_end), set_sel_result)) {
        DIAG_F("WIN32_INPUT/EditCaretTracker/010: self-correct EM_SETSEL(0,%lu) failed/timed out (hwnd=%p gle=%lu); keeping original capture\n",
               sel_end, reinterpret_cast<void*>(key.focus_hwnd), ::GetLastError());
        return false;
    }
    edit_caret::StoreLocked(key, 0, baseline_now);
    // /010 = design §4.1 rule 4. baseline/textlen deltas are attribution only.
    DIAG_F("WIN32_INPUT/EditCaretTracker/010: leading CRLF absorbed; start %lu -> 0 self-correct re-select [0..%lu) (hwnd=%p textlen=%lu baseline=%lu)\n",
           drifted_start, sel_end, reinterpret_cast<void*>(key.focus_hwnd),
           baseline_now, stored_baseline);
    return true;
}

// REQ-036 FIX-2 data-driven newline compensation, width-corrected by REQ-F1
// (docs/260908_0001 session). See the header contract for the full
// rationale. The capture text is passed IN: the leading pairs are recounted
// from it (caller and callee can never disagree), and the document's UTF-16
// newline WIDTH is back-computed from the capture-vs-selection arithmetic
// (EditCaretTracker_DocNewlineWidth): the clipboard CRLF-normalizes every
// newline, but the document may store each newline as a single LF unit -
// the old hardcoded 2-units-per-pair advance overshot Notepad's LF
// document (user log emebalachat_260908062830: selection 60 units vs
// capture 63 over 3 newlines), re-selected INSIDE the block, and left its
// first character(s) outside the replacement ("오"/"처"/"왜 " residue
// ahead of the pasted translation). Returns true when the stored offset
// was advanced by pair_count * width units. When the width is not
// recoverable from the arithmetic the function refuses and changes
// NOTHING - never guess a width; the hardcoded-width guess is exactly the
// F1 defect. The caller keeps its fallback budget either way.
bool EditCaretTracker_CompensateLeadingNewlines(HWND hwnd, std::wstring_view captured) {
    const size_t pair_count = EditCaretTracker_CountLeadingCrlfPairs(captured);
    if (pair_count == 0) {
        return false; // nothing measured: nothing to compensate
    }
    edit_caret::Key key{};
    if (!edit_caret::ResolveFocusCandidate(hwnd, key)) {
        return false;
    }
    if (edit_caret::ProbeEmCapability(key.focus_hwnd) != EmCapability::Capable) {
        return false; // no EM session: the map holds nothing meaningful
    }
    DWORD sel_start = 0;
    DWORD sel_end = 0;
    if (!edit_caret::QueryEmSelection(key.focus_hwnd, sel_start, sel_end)) {
        return false;
    }

    std::lock_guard<std::mutex> lock(edit_caret::g_mutex);
    edit_caret::PurgeDeadEntriesLocked();
    const auto it = edit_caret::g_map.find(key);
    if (it == edit_caret::g_map.end() || it->second.offset == 0) {
        return false; // untracked or already block-head: no drift to repair
    }
    const DWORD drifted_start = it->second.offset;
    // REQ-F1 consistency gate: the width arithmetic assumes the live
    // selection is exactly the [drifted_start..caret) range the capture
    // was copied from. A different live start (or an inverted range)
    // means the geometry was disturbed between copy and compensation -
    // refuse rather than compute a width from unrelated numbers.
    if (sel_start != drifted_start || sel_end < sel_start) {
        return false;
    }
    // REQ-F1 width measurement: back-compute the document's UTF-16
    // newline width from the capture text vs the live selection span.
    // The clipboard CRLF-normalizes; the document may store 1-unit LFs.
    const size_t newline_sequences = EditCaretTracker_CountNewlineSequences(captured);
    const size_t width = EditCaretTracker_DocNewlineWidth(
        captured.size(), static_cast<size_t>(sel_end - sel_start), newline_sequences);
    if (width == 0) {
        // Ambiguous arithmetic (mixed-width document / non-normalized
        // capture / zero-span selection): refusing keeps the original
        // capture AND the stored offset - the safe pre-F1 geometry.
        DIAG_F("WIN32_INPUT/EditCaretTracker/012: document newline width not recoverable (captured %zu units vs span %lu over %zu newline(s)); refusing compensation, keeping capture\n",
               captured.size(), sel_end - sel_start, newline_sequences);
        return false;
    }
    // The clamp mirror (TrySelectNewText /004 rule): if the advanced start
    // would exceed the measured caret the entry is stale beyond repair by
    // arithmetic - refuse, the next Enter's clamp handles it as always.
    const uint64_t advanced = static_cast<uint64_t>(drifted_start) +
                              static_cast<uint64_t>(pair_count) * width;
    if (advanced > sel_end) {
        return false;
    }
    // Re-select EXCLUDING the pairs (same EM_SETSEL-under-lock discipline as
    // TrySelfCorrectReSelect). The pairs are the PREVIOUS blocks' terminators:
    // they must sit OUTSIDE the replacement range, or the paste would delete
    // the separator and merge the blocks (the F2 line-merge mechanism). The
    // capture text the caller holds is trimmed by the same 2*pair_count units,
    // so selection and text stay byte-consistent without a second Ctrl+C.
    ULONG_PTR set_sel_result = 0;
    if (!edit_caret::SendEm(key.focus_hwnd, EM_SETSEL, static_cast<WPARAM>(advanced),
                            static_cast<LPARAM>(sel_end), set_sel_result)) {
        return false; // offset NOT advanced: caller keeps its fallback budget
    }
    it->second.offset = static_cast<DWORD>(advanced);
    it->second.last_used_ms = ::GetTickCount64();
    DIAG_F("WIN32_INPUT/EditCaretTracker/011: leading %zu CRLF pair(s) compensated at doc width %zu unit(s); start %lu -> %lu re-select [%lu..%lu) (hwnd=%p)\n",
           pair_count, width, drifted_start, it->second.offset, it->second.offset, sel_end,
           reinterpret_cast<void*>(key.focus_hwnd));
    return true;
}

// §2.6.A2 step 4 + B-6a call-timing contract (design 210000 §2.2 option (a)):
// after a successful replacement, advance the stored "previous translation
// end" offset. The stored value is the START of the next Enter's EM_SETSEL
// range (TrySelectNewText above), so on paths where a newline is injected the
// caller MUST invoke this AFTER SendEnterKey + the settle poll - the REQ-023
// post-newline caret is the next block's start. Saving pre-newline stored the
// CRLF position and the following selection swallowed + merged the line break
// (ISSUE-1; E2E example1/consecutive gates). Internal logic is unchanged by
// B-6a: real-caret-first requery EM_GETSEL and use its end position; only on
// requery failure fall back to the last+pasted_cch estimate (DP-5). !pasted
// never updates (stale last stays, and the next Enter's clamp guards it -
// design §1.3.4 offset rule (b)).
void EditCaretTracker_NotifyReplacement(HWND hwnd, bool pasted, size_t pasted_cch) {
    if (!pasted) {
        return; // design §2.6.A2: failed/H1-aborted paste leaves the offset untouched
    }
    edit_caret::Key key{};
    if (!edit_caret::ResolveFocusCandidate(hwnd, key) ||
        edit_caret::ProbeEmCapability(key.focus_hwnd) != EmCapability::Capable) {
        return; // no EM session was possible for this window: nothing to advance
    }

    DWORD caret = 0;
    DWORD sel_start = 0;
    bool have_caret = false;
    if (edit_caret::QueryEmSelection(key.focus_hwnd, sel_start, caret)) {
        have_caret = true;
    }
    (void)sel_start; // only the caret (selection end) advances the stored offset
    // REQ-034 F2-B': record the document length AT SAVE TIME on both branches
    // (requery success and estimate alike) so the next Enter's self-correct
    // DIAG can attribute drift. Purely auxiliary: the B-6a offset contract
    // (post-newline save) and the stored offset value are unchanged.
    ULONG_PTR textlen_res = 0;
    const bool len_ok =
        edit_caret::SendEm(key.focus_hwnd, WM_GETTEXTLENGTH, 0, 0, textlen_res);
    const DWORD baseline = len_ok ? static_cast<DWORD>(textlen_res)
                                  : edit_caret::kBaselineUnknown;

    std::lock_guard<std::mutex> lock(edit_caret::g_mutex);
    edit_caret::PurgeDeadEntriesLocked();
    if (have_caret) {
        // If the caret somehow precedes the stored start (deletion during
        // paste), the next Enter's clamp (§2.3.A2 lifecycle (b)) repairs it;
        // storing the real caret directly is the design's priority rule.
        edit_caret::StoreLocked(key, caret, baseline);
        return;
    }
    // Requery failed: estimate from the stored start plus the pasted length.
    // NOTE (B-6a, design §4.1-1): the estimate does NOT include the injected
    // newline (pasted_cch is the translated text only), so a call made
    // pre-newline would merge lines again. The post-newline call site makes
    // the estimate the conservative low bound (caret is >= last+pasted_cch);
    // the /005 counter below lets E2E/QA observe how often this path is taken
    // before any compensation is considered (measure first, 192100 §2.4).
    DWORD last = 0;
    const auto it = edit_caret::g_map.find(key);
    if (it != edit_caret::g_map.end()) {
        last = it->second.offset;
    }
    const uint64_t fails = edit_caret::g_requery_failures.fetch_add(1) + 1;
    const DWORD est = EditCaretTracker_EstimateNextOffset(last, pasted_cch);
    edit_caret::StoreLocked(key, est, baseline);
    DIAG_F("WIN32_INPUT/EditCaretTracker/005: EM_GETSEL requery failed (hwnd=%p gle=%lu); stored estimate %lu = last %lu + pasted %zu (requery_failures=%llu)\n",
           reinterpret_cast<void*>(key.focus_hwnd), ::GetLastError(), est, last, pasted_cch,
           static_cast<unsigned long long>(fails));
}

// REQ-027 B-6a: read-only caret (selection-end) probe. Same gates as
// TrySelectNewText/NotifyReplacement - focus candidate resolution, EM_*
// capability verdict (B-6b; class names unused), EM_GETSEL inside the
// 100 ms deadlock budget (§2.5.A2) - but it never touches the state map.
// kEditCaretUnknown on any gate failure.
DWORD EditCaretTracker_SampleCaret(HWND hwnd) {
    edit_caret::Key key{};
    if (!edit_caret::ResolveFocusCandidate(hwnd, key) ||
        edit_caret::ProbeEmCapability(key.focus_hwnd) != EmCapability::Capable) {
        return kEditCaretUnknown;
    }
    DWORD sel_start = 0;
    DWORD sel_end = 0;
    if (!edit_caret::QueryEmSelection(key.focus_hwnd, sel_start, sel_end)) {
        return kEditCaretUnknown;
    }
    (void)sel_start; // read-only caret probe: only the selection end matters
    return sel_end;
}

// REQ-039: read-only EM-selection emptiness probe for the copy-chord retry
// gate (see CopyChordRetryWarranted). Resolves the same focus candidate and
// capability verdict the capture path uses, then reads EM_GETSEL once. True
// only on Capable + successfully-probed empty range; every gate failure is
// false ("not provably empty"), so a failed copy on a non-EM control is
// always retried under the attempt budget - only the measured
// paste-window-type geometry can skip the retry.
bool EditCaretTracker_SelectionProvablyEmpty(HWND hwnd) {
    edit_caret::Key key{};
    if (!edit_caret::ResolveFocusCandidate(hwnd, key)) {
        return false;
    }
    if (edit_caret::ProbeEmCapability(key.focus_hwnd) != EmCapability::Capable) {
        return false;
    }
    DWORD sel_start = 0;
    DWORD sel_end = 0;
    if (!edit_caret::QueryEmSelection(key.focus_hwnd, sel_start, sel_end)) {
        return false;
    }
    return sel_start == sel_end;
}

// REQ-027 B-6a settle (design §2.2 mandatory companion): SendEnterKey injects
// Enter asynchronously (down + 35 ms hold + up), so the target may not have
// written the CRLF by the time the worker re-samples the caret. Tier 1: fixed
// kNewlineSettleMs wait (same pattern as kPasteSettleDelayMs). Tier 2: poll
// the caret visibility kNewlineSettlePollMax times at kNewlineSettlePollMs
// intervals; stop as soon as it moved off the pre-newline baseline. Exhaustion
// only logs /008 and proceeds WITHOUT +2 compensation (rejected variant (b) -
// single-LF controls would be over-stored); the next Enter's clamp (EditCaretTracker/004)
// remains the last safety net ("settle failure allowed", design §2.2).
void EditCaretTracker_SettleNewlineVisible(HWND hwnd, DWORD pre_newline_caret) {
    ::Sleep(kNewlineSettleMs);
    if (pre_newline_caret == kEditCaretUnknown) {
        return; // no baseline (untracked/non-EM control): fixed wait only
    }
    for (int poll = 0; poll < kNewlineSettlePollMax; ++poll) {
        const DWORD now = EditCaretTracker_SampleCaret(hwnd);
        if (now == kEditCaretUnknown) {
            return; // EM path went away; NotifyReplacement decides on its own
        }
        if (now != pre_newline_caret) {
            return; // newline visible to EM_GETSEL - proceed to save
        }
        ::Sleep(kNewlineSettlePollMs);
    }
    DIAG_F("WIN32_INPUT/EditCaretTracker/008: injected newline not visible after settle (hwnd=%p caret=%lu unchanged); proceeding without compensation\n",
           reinterpret_cast<void*>(hwnd), pre_newline_caret);
}

// REQ-036 FIX-1: the worker sent an Enter that ends the task WITHOUT a paste
// (IME backstop, paste-window send-through, empty/bypass send-through; the
// full enumeration is in the debug-surgical report). That Enter inserted the
// CURRENT block's terminator into the document - the stored offset must
// advance past it or the NEXT Enter's capture begins with the CRLF pair.
// Same settle pattern as the B-6a paste path, then stores the measured
// caret (measurement, not a +2 assumption, so single-LF controls store
// correctly too). No-op when untracked or any EM gate fails.
void EditCaretTracker_NotifySentNewline(HWND hwnd, DWORD pre_newline_caret) {
    if (hwnd == nullptr) {
        return;
    }
    edit_caret::Key key{};
    if (!edit_caret::ResolveFocusCandidate(hwnd, key)) {
        return;
    }
    if (edit_caret::ProbeEmCapability(key.focus_hwnd) != EmCapability::Capable) {
        return; // settle would only burn the fixed 50 ms on a non-EM window
    }
    // Untracked? Nothing to advance (the map holds no entry) - skip the settle.
    {
        std::lock_guard<std::mutex> lock(edit_caret::g_mutex);
        if (edit_caret::g_map.find(key) == edit_caret::g_map.end()) {
            return;
        }
    }
    // Settle (same budget as the B-6a paste path): SendEnterKey's input is
    // async; waiting for the caret to move off the pre-sample proves the
    // newline is visible to EM_GETSEL before we store it.
    EditCaretTracker_SettleNewlineVisible(hwnd, pre_newline_caret);
    DWORD sel_start = 0;
    DWORD caret = 0;
    if (!edit_caret::QueryEmSelection(key.focus_hwnd, sel_start, caret)) {
        return;
    }
    (void)sel_start; // only the measured caret advances the stored offset
    ULONG_PTR textlen_res = 0;
    const bool len_ok =
        edit_caret::SendEm(key.focus_hwnd, WM_GETTEXTLENGTH, 0, 0, textlen_res);
    const DWORD baseline = len_ok ? static_cast<DWORD>(textlen_res)
                                  : edit_caret::kBaselineUnknown;
    {
        std::lock_guard<std::mutex> lock(edit_caret::g_mutex);
        edit_caret::PurgeDeadEntriesLocked();
        const auto it = edit_caret::g_map.find(key);
        if (it == edit_caret::g_map.end() || caret < it->second.offset) {
            return; // untracked, or stale (deletion behind us): leave as-is
        }
        it->second.offset = caret;
        it->second.baseline_textlen = baseline;
        it->second.last_used_ms = ::GetTickCount64();
    }
    DIAG_F("WIN32_INPUT/EditCaretTracker/012: worker-sent newline; start advanced to measured caret %lu (hwnd=%p)\n",
           caret, reinterpret_cast<void*>(key.focus_hwnd));
}

// Input P1-4 (fix-list F-03, review round 1): capture-time focus control of
// the pipeline worker thread. CopySelectedText (the capture seam) records it;
// PasteAndRestore (the injection gate of the SAME task, same thread)
// re-resolves the captured window thread's current hwndFocus and refuses the
// paste when the focus drifted to a sibling control of the same top-level
// window during the translation. thread_local is the binding: capture and
// paste both run on the single-slot pipeline worker thread, the drag path
// never calls either function, and a fresh record is written at every capture.
// An invalid record (failed capture-time GetGUIThreadInfo) degrades the gate
// to the legacy behavior - the same contract the worker's release gate uses
// for a failed focus probe.
struct PasteCaptureFocus {
    bool valid = false;
    HWND focus_hwnd = nullptr;
};
thread_local PasteCaptureFocus t_paste_capture_focus;

std::wstring CopySelectedText(HWND hwnd, int shift_enter_count,
                              EnterCaptureResult* capture_result,
                              RescueProvenance* provenance,
                              std::wstring* out_raw_rescue_text) {
    // V10F FUP-04 (session 261122_0002 P2-D): the raw-rescue carrier is filled
    // ONLY on the two over-guard rescue verdicts below (EmptyTail / GuardAbort
    // of a SelectAll-rescued capture); every other exit leaves it empty, so a
    // caller that always passes it sees a strict opt-in contract.
    if (out_raw_rescue_text) {
        out_raw_rescue_text->clear();
    }
    // Input P1-4 (fix-list F-03): snapshot the focus control of the captured
    // window's thread BEFORE the selection chord, so the PasteAndRestore gate
    // of this task can detect a focus drift to a sibling control. Recorded
    // first: every exit path of this function must leave a record that belongs
    // to THIS task (an aborted capture still belongs to it - no paste of this
    // task will run afterwards).
    t_paste_capture_focus.valid = false;
    t_paste_capture_focus.focus_hwnd = nullptr;
    if (hwnd) {
        DWORD focus_pid = 0;
        const DWORD focus_tid = ::GetWindowThreadProcessId(hwnd, &focus_pid);
        GUITHREADINFO focus_gti{};
        focus_gti.cbSize = sizeof(focus_gti);
        if (focus_tid != 0 && ::GetGUIThreadInfo(focus_tid, &focus_gti)) {
            t_paste_capture_focus.valid = true;
            t_paste_capture_focus.focus_hwnd = focus_gti.hwndFocus; // null possible
        }
    }
    // Session 260913_0001 (Phase B): report the shape-only verdict of every
    // seam decision below so the worker's capture log distinguishes empty-
    // capture causes (guard_abort / copy_chord_failed / empty_selection /
    // empty_tail) instead of collapsing them all into `capture len=0`.
    // Default assumption: a copy-confirmed, guard-passing, NON-EMPTY capture
    // (Ok); the empty-clipboard seam overwrites it with EmptySelection.
    auto report = [&](EnterCaptureResult r) {
        if (capture_result) { *capture_result = r; }
    };
    report(EnterCaptureResult::Ok);
    // BUG-003 (session 260913_0002) + S1 consolidation (260914_0001): the
    // caller-initialized provenance out-param; reset to the default
    // (rescued=false, Origin::none) and marked with the originating rescue
    // site's Origin when the returned capture came from the SelectAll rescue
    // below. EffectiveBlockSliceK consumes it for the paste-saturated-K
    // re-anchor (a whole-document span must not be claimed as "the pasted
    // block"). Shape-only; never user content.
    if (provenance) { *provenance = RescueProvenance{}; }
    RescueProvenance provenance_local;
    auto mark_rescued = [&](RescueProvenance::Origin origin) {
        provenance_local.rescued = true;
        provenance_local.origin = origin;
        if (provenance) { *provenance = provenance_local; }
    };
    // Phase 5 (REQ-011): the old SelectTextForTranslation() helper is inlined
    // here. ClassifyAppWindow is consulted once and its category picks the
    // selection primitive directly.
    //
    // Multi-line block fix (CategoryB path): non-chat apps previously captured
    // only the current physical line (Shift+Home), so a multi-line message
    // typed with Shift+Enter (or pasted with newlines) had ONLY its last line
    // translated when Enter fired. SelectMessageBlock() extends the selection
    // from the cursor to the start of the whole text flow, so the full block
    // reaches the translator. Identical for every language/script: it is pure
    // keyboard geometry.
    //
    // REQ-027 (Phase A §3 B-4): inside CategoryB, the EditCaretTracker EM path
    // gets first shot at a standard EDIT/RichEdit focus control - it performs
    // EM_SETSEL(previous translation end .. caret) IN-PROCESS on the target,
    // selecting ONLY the newly typed text instead of the whole flow. On false
    // (non-standard class, hung target, EM failure) the untouched
    // SelectMessageBlock fallback reproduces the exact pre-REQ-027 behavior;
    // the fallback is encapsulated here so worker.cpp needs no selection
    // wiring. CategoryA is untouched by construction.
    const AppCategory category = ClassifyAppWindow(hwnd);
    // F4 (A2 W1, REQ-011 reversal): editor/IDE exclusion backstop. The hook
    // gate (hook.cpp) already passes editor/IDE bare Enters through, so a
    // task normally never arrives here; if one does (e.g. an IME-composing
    // task queued in a race window, or a future code path), abort to empty
    // BEFORE any selection primitive (SelectAll / EM_SETSEL /
    // SelectMessageBlock) can run on an editor document - the V3
    // whole-document overwrite. Checked ONLY on the CategoryB branch (the
    // F4 kEditorApps exes were removed from CategoryA, so an editor app can
    // never classify CategoryA - no extra process query on the chat hot
    // path). Fail-open: a resolution failure returns false (not excluded),
    // where the capture-size guard (WIN32_INPUT/CopySelectedText/006) is the
    // last line of defense.
    // V10F FUP-01: the same check now also covers consoles/terminals (via
    // IsEnterTranslateExcludedApp -> IsConsoleCaptureUnsafe): the synthetic
    // Ctrl+C chords of the CategoryB capture path would be read by a console
    // as SIGINT, so the abort must fire before the first chord.
    if (category == AppCategory::CategoryB && IsEnterTranslateExcludedApp(hwnd)) {
        DIAG_F("WIN32_INPUT/CopySelectedText/005: editor/IDE/terminal app excluded from Enter translate (hwnd=%p category=%d); returning empty\n",
               reinterpret_cast<void*>(hwnd), static_cast<int>(category));
        report(EnterCaptureResult::EditorExcluded);
        return {};
    }
    bool em_path = false; // REQ-034: self-correction is EM-path only
    bool sel_ok = false;
    // REQ-002 (session 260910_0003 Issue B): post-selection settle before the
    // copy chord. The old 10 ms wall was tuned before the Chromium async
    // pipeline was understood: on Electron targets (Discord et al., CategoryA)
    // the synthetic Ctrl+A travels browser -> renderer IPC -> Blink DOM
    // selection commit, and only THEN does a Ctrl+C read a real selection.
    // A chord arriving before that commit copies the OLD (empty/caret)
    // selection - the sequence never moves, the attempt-0 wait burns its full
    // 80 ms, and the retry cycle re-runs everything (~155 ms of recoverable
    // latency per miss; the user's 260910 log analysis attributed ~58% of
    // Discord attempt-0 misses to this race). 25 ms covers the observed
    // Blink commit window with >2x the old margin while keeping the total
    // two-attempt worst case at 25+80+30+25+120 = 280 ms, inside the REQ-001
    // ~300 ms empty-input ceiling. The EM_SETSEL/keyboard-geometry paths
    // (CategoryB) have a synchronous selection commit but pay the same
    // settle for input-pipeline drain symmetry - the +15 ms is negligible
    // against the surrounding paste/newline settle budget. Same value on the
    // retry site: the retry re-runs the identical async primitive under the
    // identical conditions, and a longer retry settle would only stack
    // latency onto a cycle that is already in its recovery cadence.
    constexpr DWORD kChordSelectionSettleMs = 25;
    // REQ-039 FIX-1 (chat-window Enter capture): Electron/Chromium targets
    // intermittently drop a synthetic Ctrl+C chord (the renderer-side
    // clipboard commit never lands - Discord log signatures L1782/L1860/
    // L1939; same dropped-chord class as PowerToys #46485). A single such
    // drop on the bare-Enter path is an empty capture, which the worker's
    // R5 hold turns into a swallowed Enter. Re-run the WHOLE cycle -
    // selection primitive + Ctrl+C + sequence wait - under the bounded
    // CopyChordRetryWarranted budget: every primitive (SelectAll /
    // SelectMessageBlock keyboard geometry / EM_SETSEL(last, caret)) is
    // idempotent, and each attempt re-baselines the sequence wait, so a
    // LATE commit from an earlier chord is read as a confirmed copy, never
    // stale text. The REQ-034 F3-B paste-window geometry (provably-empty EM
    // selection: Ctrl+C legitimately changes nothing) is exempt - the retry
    // could only add latency before the worker's silent send-through.
    bool copy_confirmed = false;
    // REQ-F3 (log 260908 F3): actual chord attempts executed so far (vs. the
    // kClipboardCopyChordAttempts budget constant) so the final diagnostic
    // reports what really ran - the provably-empty exemption can stop the
    // loop after one attempt.
    int attempts_executed = 0;
    // REQ-051 (symptom A-2): set when the retry loop stopped via the
    // provably-empty EM exemption (the REQ-034 F3-B paste-window geometry -
    // Ctrl+C over an empty selection legitimately changes nothing). The
    // final verdict uses it to keep the benign CopyChordFailed label; a
    // non-exempted exhaustion on a selection-capable geometry is reported as
    // the distinct CopyChordDropped verdict instead.
    bool provably_empty_exempt = false;
    for (int attempt = 0; attempt < kClipboardCopyChordAttempts; ++attempt) {
        if (attempt == 0) {
            if (category == AppCategory::CategoryA) {
                sel_ok = SelectAll();
            } else if (EditCaretTracker_TrySelectNewText(hwnd)) {
                sel_ok = true; // selection already set by EM_SETSEL - skip keyboard geometry
                em_path = true;
            } else {
                sel_ok = SelectMessageBlock();
            }
            ::Sleep(kChordSelectionSettleMs);
        } else {
            ::Sleep(kClipboardCopyChordRetryGapMs);
            // Re-establish the selection: idempotent. CategoryA re-runs
            // Ctrl+A; the EM path re-runs the offset-based EM_SETSEL; the
            // fallback re-runs the Shift/Ctrl+Home geometry.
            if (category == AppCategory::CategoryA) {
                SelectAll();
            } else if (em_path) {
                EditCaretTracker_TrySelectNewText(hwnd);
            } else {
                SelectMessageBlock();
            }
            ::Sleep(kChordSelectionSettleMs);
        }
        // REQ-R04: sequence-number polling replaces the old fixed 35 ms wait.
        // On timeout the clipboard provably still holds pre-copy content, so
        // we treat this attempt as failed (never read stale text).
        // REQ-001 backoff (260910_0003 Issue A): attempt 1 waits the 80 ms
        // single-shot budget; attempt 2 waits 120 ms. The whole cycle is
        // capped <=200 ms so a confirmed-empty copy (Discord empty input)
        // no longer stacks ~1.5 s before the worker's send-through.
        if (CopySelectionWithSequenceWait(CopyAttemptTimeoutMs(attempt))) {
            copy_confirmed = true;
            break;
        }
        attempts_executed = attempt + 1;
        if (attempt + 1 >= kClipboardCopyChordAttempts) {
            break; // attempt budget exhausted - stop before the probe call
        }
        const bool provably_empty = EditCaretTracker_SelectionProvablyEmpty(hwnd);
        if (!CopyChordRetryWarranted(attempt, provably_empty)) {
            provably_empty_exempt = provably_empty;
            if (attempt == 0) {
                // REQ-F3 (log 260908 F3): the provably-empty EM selection is
                // the REQ-034 F3-B paste-window geometry - Ctrl+C on an empty
                // selection legitimately changes nothing, so the retry is
                // skipped by design. This used to log "retrying ..." and then
                // cancel silently, which misread in log analysis as a
                // broken retry loop; state the skip and its reason instead.
                DIAG_F("WIN32_INPUT/CopySelectedText/004: copy chord not confirmed on attempt 1/%d, but EM selection provably empty (hwnd=%p category=%d sel_send=%d); skipping retry by design (paste-window geometry, retry would only add latency)\n",
                        kClipboardCopyChordAttempts,
                        reinterpret_cast<void*>(hwnd), static_cast<int>(category), sel_ok ? 1 : 0);
            }
            break;
        }
        if (attempt == 0) {
            DIAG_F("WIN32_INPUT/CopySelectedText/003: copy chord not confirmed on attempt 1/%d (hwnd=%p category=%d sel_send=%d); retrying full selection+copy cycle\n",
                    kClipboardCopyChordAttempts,
                    reinterpret_cast<void*>(hwnd), static_cast<int>(category), sel_ok ? 1 : 0);
        }
    }
    // BUG-002 (session 260913_0002): the Home-geometry chords cannot confirm
    // on structured contenteditable targets (the editor's selection
    // reconciliation erases the synthetic extension before the copy reads
    // it). Before declaring copy_chord_failed, one rescue cycle with the
    // editor-owned SelectAll (Ctrl+A) gesture. The sequence wait re-baselines
    // inside the call, so a late commit from the geometry chord is either
    // absorbed into the baseline or read as confirmed (REQ-R04 semantics
    // unchanged). A rescued capture flows through the SAME guard/F3 pipeline
    // below (no new capture shapes are introduced).
    if (!copy_confirmed && SelectAllRescueWarranted(em_path, category)) {
        if (SelectAll()) {
            ::Sleep(kChordSelectionSettleMs);
            if (CopySelectionWithSequenceWait(CopyAttemptTimeoutMs(kClipboardCopyChordAttempts - 1))) {
                copy_confirmed = true;
                // BUG-003: whole-document span provenance for the saturated-K
                // re-anchor at the slice below (EffectiveBlockSliceK). S1: the
                // origin records THIS site (the /009 unconfirmed-chord rescue).
                mark_rescued(RescueProvenance::Origin::chord_rescue_009);
                DIAG_F("WIN32_INPUT/CopySelectedText/009: Home-geometry copy unconfirmed after %d attempt(s) (hwnd=%p category=%d); SelectAll (Ctrl+A) rescue cycle confirmed a clipboard commit\n",
                        attempts_executed, reinterpret_cast<void*>(hwnd), static_cast<int>(category));
            }
        }
    }
    if (!copy_confirmed) {
        // REQ-F3 (log 260908 F3): report the ACTUAL number of chord attempts
        // executed, not the budget constant. The old message printed the
        // constant unconditionally, so a first-attempt skip via the
        // provably-empty exemption read as "failed after 3 attempts in the
        // same millisecond" in log analysis.
        DIAG_F(
                "WIN32_INPUT/CopySelectedText/001: copy not confirmed after %d chord attempt(s) (hwnd=%p category=%d sel_send=%d); returning empty\n",
                attempts_executed,
                reinterpret_cast<void*>(hwnd), static_cast<int>(category), sel_ok ? 1 : 0);
        // REQ-051 (symptom A-2): distinguish the genuine dropped chord from
        // the benign paste-window geometry. A non-exempted exhaustion on the
        // BUG-002 rescue-eligible class (CategoryB non-EM - structured
        // contenteditable / Electron editors, where the user typed real text
        // and the synthetic Ctrl+C never committed) reports the distinct
        // CopyChordDropped verdict for the worker's dropped-chord streak
        // policy; CategoryA keeps CopyChordFailed because there a
        // non-confirming chord is indistinguishable from an empty chat input
        // and the established no-selection wording is the accurate surface.
        report((!provably_empty_exempt && SelectAllRescueWarranted(em_path, category))
                   ? EnterCaptureResult::CopyChordDropped
                   : EnterCaptureResult::CopyChordFailed);
        return {};
    }

    std::wstring text = GetClipboardText();
    // R5 observability: log capture SHAPE ONLY (length / newline count /
    // flags). The captured text is user message content - it must never be
    // printed (PII / chat-content leakage into diagnostics). Length and
    // newline count still discriminate empty vs non-empty vs multi-line,
    // which is exactly the gate-11 diagnosis.
    size_t nl = 0;
    for (wchar_t c : text) { if (c == L'\n' || c == L'\r') ++nl; }
    DIAG_F("WIN32_INPUT/CopySelectedText/002: captured %zu chars (%zu newline chars, category=%d)\n",
            text.size(), nl, static_cast<int>(category));

    // BUG-002 (session 260913_0002): a CONFIRMED copy whose payload is empty
    // is the sibling failure shape (the structured editor's copy handler
    // serialized its collapsed model selection and committed an empty
    // payload; the sequence moved, the text did not). Same rescue gate, same
    // contract: one SelectAll cycle, and a non-empty result re-enters the
    // normal pipeline (slice-before-guard re-vet, worker F3 slice, and the
    // recomposition over the whole live selection).
    if (text.empty() && SelectAllRescueWarranted(em_path, category)) {
        if (SelectAll()) {
            ::Sleep(kChordSelectionSettleMs);
            if (CopySelectionWithSequenceWait(CopyAttemptTimeoutMs(kClipboardCopyChordAttempts - 1))) {
                std::wstring rescued = GetClipboardText();
                if (!rescued.empty()) {
                    DIAG_F("WIN32_INPUT/CopySelectedText/010: copy confirmed but clipboard payload empty; SelectAll (Ctrl+A) rescue captured %zu chars (hwnd=%p category=%d)\n",
                            rescued.size(), reinterpret_cast<void*>(hwnd), static_cast<int>(category));
                    text = std::move(rescued);
                    // BUG-003: same whole-document span provenance as /009. S1:
                    // the origin records THIS site (the /010 empty-payload rescue).
                    mark_rescued(RescueProvenance::Origin::chord_rescue_010);
                }
            }
        }
    }

    // REQ-036 FIX-2 (design supersession of the F2-B' start=0 self-correct,
    // documented in the debug-surgical report 260907): a stored EM start that
    // lagged behind out-of-band Enter passes (hook pass-throughs, worker
    // send-throughs - the full enumeration is in the report) makes the
    // capture begin with N leading CRLF pairs. Those pairs are the PREVIOUS
    // blocks' terminators (or the drift itself): they must sit OUTSIDE the
    // replacement, and the blocks BEFORE them must NEVER be re-captured.
    // The pairs are counted from the MEASURED capture text (data-driven -
    // no path enumeration at the capture seam), the stored start and the
    // live selection advance past them, and the capture text is trimmed by
    // the same 2*N units - selection and text stay byte-consistent with no
    // second clipboard round-trip. The former start=0 re-select would have
    // swallowed every preceding already-translated block: exactly the
    // whole-document retranslation defect of REQ-036 (user log
    // emebalachat_260907200313 L322-326/L437-448), only correct when the
    // current block is the document's first.
    if (em_path && EditCaretTracker_HasLeadingCrlf(text)) {
        const size_t pairs = EditCaretTracker_CountLeadingCrlfPairs(text);
        if (EditCaretTracker_CompensateLeadingNewlines(hwnd, text)) {
            // The trim is in CLIPBOARD units: the pairs are literally
            // "\r\n" in the capture text, so each pair strips exactly 2
            // units regardless of the document's storage width (REQ-F1:
            // only the DOCUMENT-side advance is width-dependent).
            text.erase(0, 2 * pairs);
            // Shape only (same R5 rule as /002 - never log user content).
            size_t nl2 = 0;
            for (wchar_t c : text) { if (c == L'\n' || c == L'\r') ++nl2; }
            DIAG_F("WIN32_INPUT/CaptureCompensated/001: %zu leading CRLF pair(s) excluded; capture now %zu chars (%zu newline chars)\n",
                    pairs, text.size(), nl2);
        } else {
            // Refused: untracked / start already 0 (the document itself
            // begins with the newline - whole-block geometry is already the
            // safe bound) / EM gates failed. Keep the original capture; the
            // semantics are unchanged from the F2 /003 refusal.
            DIAG_F("WIN32_INPUT/CaptureCompensated/002: leading CRLF but compensation refused (hwnd=%p sel_send=%d); keeping capture (already-safe geometry)\n",
                    reinterpret_cast<void*>(hwnd), sel_ok ? 1 : 0);
        }
    }
    // F4 (A2 W2 결정 4/5): capture-size guard, applied to the FINAL capture
    // shape (after the EM-path leading-CRLF compensation above). Category-
    // independent and language-neutral: >kMaxEnterTranslateChars UTF-16
    // units or >kMaxEnterTranslateNewlines newline chars means the selection
    // is document-sized (V3 verify: 2076-char overwrite), never a chat
    // message - abort the Enter translate to empty (the worker's existing
    // empty-capture handling holds/send-throughs; the translator never sees
    // a document). The EM tail path (em_path) is EXEMPT by design decision
    // 5: its geometry is bounded by the previous translation end and the
    // long_text E2E (a legitimate 1000-char single line over EM_SETSEL) must
    // keep passing, so the guard only vets SelectAll (CategoryA) and
    // SelectMessageBlock (CategoryB fallback) whole-block captures.
    // Session 260913_0001 (Reddit long-post root fix, debug report 022121
    // §3 H-A / §7 Step 3): for the NON-EM whole-capture geometry the guard
    // now vets the CURRENT BLOCK instead of the [0..caret) accumulation -
    // slice-before-guard via the pure SliceWholeCaptureToBlock (contract in
    // win32_input.hpp). Sub-guard captures return byte-identical (Ok); the
    // slice never engages on them. A block that is itself over-guard keeps
    // the /006 abort semantics (V3 defense intact), and an empty current
    // block reports the distinct empty_tail shape (debug report §8-1).
    size_t nl_final = 0;
    for (wchar_t c : text) { if (c == L'\n' || c == L'\r') ++nl_final; }
    // BUG-003 (session 260913_0002, 23:23 report): a rescued SelectAll capture
    // is a WHOLE-DOCUMENT span; a paste-saturated K must not claim it as "the
    // pasted block" (the whole-document re-translation the user reported).
    // ONE definition (EffectiveBlockSliceK) shared with the worker's F3
    // slice - see its contract in win32_input.hpp.
    const int k_block = EffectiveBlockSliceK(shift_enter_count,
                                             provenance_local.rescued);
    if (k_block != shift_enter_count) {
        DIAG_F("WIN32_INPUT/CopySelectedText/011: SelectAll-rescued whole-document capture with paste-saturated K (%d); block anchor re-based to the document-end block (effective K=%d)\n",
               shift_enter_count, k_block);
    }
    if (!em_path) {
        const WholeCaptureSlice slice = SliceWholeCaptureToBlock(text, k_block);
        switch (slice.result) {
            case EnterCaptureResult::Ok:
                break; // within guard (or empty): the established passthrough
            case EnterCaptureResult::BlockSliced: {
                // Shape-only DIAG /007 (R5 rule, same as /002): lengths and K
                // only - never the captured content. This is the Reddit-
                // composer recovery: the accumulation is over-guard but the
                // current block is a normal message-sized capture.
                size_t nl_block = 0;
                for (wchar_t c : slice.block) { if (c == L'\n' || c == L'\r') ++nl_block; }
                DIAG_F("WIN32_INPUT/CopySelectedText/007: whole capture %zu chars over guard; guard re-vetted against current block %zu chars (%zu newline chars, K=%d); whole capture returned (worker F3 owns the prefix/block split)\n",
                       text.size(), slice.block.size(), nl_block, k_block);
                report(EnterCaptureResult::BlockSliced);
                // P5 review 260913_0001 (corrected): the live selection in the
                // app is still [0..caret) - the WHOLE accumulation - so the
                // paste-back span (Ctrl+V replaces the selection) needs a
                // replacement that covers the whole span. The worker's F3
                // slice runs on the whole capture and recomposes
                // [verbatim prefix][translated block]; returning only the block
                // here would paste a block-only replacement over the whole
                // live selection and destroy the already-translated prefix.
                return text;
            }
            case EnterCaptureResult::EmptyTail:
                // Capture ends on a separator run: the current block is empty
                // (caret on a fresh blank line of an over-long document). The
                // worker's empty-capture machinery owns this shape (send-
                // through / R5); distinct DIAG so log triage separates it
                // from a genuine guard abort (/006).
                DIAG_F("WIN32_INPUT/CopySelectedText/008: whole capture %zu chars over guard; current block empty (capture ends at a separator run, K=%d); returning empty (reason=empty_tail)\n",
                       text.size(), k_block);
                report(EnterCaptureResult::EmptyTail);
                // V10F FUP-04: hand the raw rescued payload out (see the
                // out_raw_rescue_text contract in win32_input.hpp). The RETURN
                // value stays empty - the engine must not receive an
                // over-guard document - but the worker can now consume the
                // still-live whole-document selection instead of treating
                // this as "the user selected nothing".
                if (provenance_local.rescued && out_raw_rescue_text) {
                    *out_raw_rescue_text = text;
                }
                return {};
            case EnterCaptureResult::GuardAbort:
                break; // falls through to the /006 abort below
            default:
                break; // other verdicts originate at the copy/editor seams, not here
        }
    }
    if (!em_path && !EnterCaptureWithinGuard(text.size(), nl_final)) {
        DIAG_F("WIN32_INPUT/CopySelectedText/006: capture exceeds Enter guard even after block slice (chars=%zu newlines=%zu category=%d K=%d); aborting translate\n",
               text.size(), nl_final, static_cast<int>(category), k_block);
        report(EnterCaptureResult::GuardAbort);
        // V10F FUP-04: same raw-rescue handoff as the empty-tail arm above.
        // This is the arm that used to leave the live Ctrl+A selection with no
        // consumer at all (the worker's empty-capture hold only released it
        // with the heuristic VK_RIGHT); the worker now consumes the reported
        // payload with the identity paste before handing the Enter over.
        if (provenance_local.rescued && out_raw_rescue_text) {
            *out_raw_rescue_text = text;
        }
        return {};
    }
    if (text.empty()) {
        // Copy confirmed but the clipboard text is empty: a provably-empty
        // selection reached the clipboard (the chord legitimately changes
        // nothing on an empty input). Phase B: report the distinct shape so
        // the worker log separates it from a chord failure or a guard abort.
        report(EnterCaptureResult::EmptySelection);
    }
    return text;
}

// V10F (L4-C, session 261122_0002 P2-D): the explicit selection-translate
// flow's capture seam - see the contract block in win32_input.hpp. Deliberately
// selection-primitive-free: plain Ctrl+C over whatever the user has selected,
// nothing else. Placed after CopySelectedText so every structural pin over that
// function's body (the /005-before-the-loop ordering, the retry-driver bounds)
// keeps addressing the Enter seam it describes.
std::wstring CopyUserSelectionText(HWND hwnd, EnterCaptureResult* capture_result) {
    // Input P1-4: snapshot the focus control of the captured window's thread
    // BEFORE the chord, so PasteAndRestore's gate can detect a focus drift to a
    // sibling control during the translation (identical record to
    // CopySelectedText - same thread_local, same worker thread, same task).
    t_paste_capture_focus.valid = false;
    t_paste_capture_focus.focus_hwnd = nullptr;
    if (hwnd) {
        DWORD focus_pid = 0;
        const DWORD focus_tid = ::GetWindowThreadProcessId(hwnd, &focus_pid);
        GUITHREADINFO focus_gti{};
        focus_gti.cbSize = sizeof(focus_gti);
        if (focus_tid != 0 && ::GetGUIThreadInfo(focus_tid, &focus_gti)) {
            t_paste_capture_focus.valid = true;
            t_paste_capture_focus.focus_hwnd = focus_gti.hwndFocus; // null possible
        }
    }
    auto report = [&](EnterCaptureResult r) {
        if (capture_result) { *capture_result = r; }
    };
    report(EnterCaptureResult::Ok);

    // FUP-01 interlock: the same editor/terminal exclusion the Enter seam runs
    // before its first selection primitive. Here it also protects the chord
    // itself - an injected Ctrl+C is SIGINT inside a console.
    if (IsEnterTranslateExcludedApp(hwnd)) {
        DIAG_F("WIN32_INPUT/CopyUserSelectionText/001: editor/IDE/terminal app excluded from the selection-translate flow (hwnd=%p); returning empty\n",
               reinterpret_cast<void*>(hwnd));
        report(EnterCaptureResult::EditorExcluded);
        return {};
    }

    // The plain chord. CopyChordWithSettledRetry is the shared, field-proven
    // retry driver (REQ-051): every attempt re-baselines the clipboard sequence
    // immediately before its own Ctrl+C, so a late commit from an earlier chord
    // can never be read as stale text. It performs NO selection primitive,
    // which is exactly this flow's contract, and it leaves the user's selection
    // live for the caller's PasteAndRestore overwrite.
    const bool copy_confirmed =
        CopyChordWithSettledRetry(kDragCopyChordAttempts, kDragCopyRetryBackoffMs);
    if (!copy_confirmed) {
        DIAG_F("WIN32_INPUT/CopyUserSelectionText/002: Ctrl+C of the current selection not confirmed (hwnd=%p); returning empty\n",
               reinterpret_cast<void*>(hwnd));
        report(EnterCaptureResult::CopyChordFailed);
        return {};
    }

    std::wstring text = GetClipboardText();
    size_t nl = 0;
    for (wchar_t c : text) { if (c == L'\n' || c == L'\r') ++nl; }
    DIAG_F("WIN32_INPUT/CopyUserSelectionText/003: captured %zu chars (%zu newline chars) from the user selection\n",
            text.size(), nl);
    if (text.empty()) {
        // The chord committed but nothing was selected: distinct from a dropped
        // chord so the worker can surface the honest no-selection notice.
        report(EnterCaptureResult::EmptySelection);
        return {};
    }
    // V3 abuse-defense parity with the Enter capture: a deliberate selection
    // that is document-sized is refused BEFORE it reaches the engine. Unlike
    // the Enter path there is no block slice to re-vet - the user selected
    // exactly this span - so an over-guard selection is a plain refusal.
    if (!EnterCaptureWithinGuard(text.size(), nl)) {
        DIAG_F("WIN32_INPUT/CopyUserSelectionText/004: selection exceeds the translate guard (chars=%zu newlines=%zu); refusing to translate\n",
               text.size(), nl);
        report(EnterCaptureResult::GuardAbort);
        return {};
    }
    report(EnterCaptureResult::Ok);
    return text;
}

bool IsSameWindowForInjection(HWND expected_target, HWND current_foreground) {
    // No captured target (e.g. drag path with a null hwnd): nothing to verify against.
    if (!expected_target) {
        return true;
    }
    // A target was captured but no foreground window exists now: refuse to inject.
    if (!current_foreground) {
        return false;
    }
    if (current_foreground == expected_target) {
        return true;
    }
    // Tolerate focus moving to a child/re-nested window within the same top-level
    // window (e.g. an embedded input control). GA_ROOTOWNER walks the owner chain.
    HWND expected_root = ::GetAncestor(expected_target, GA_ROOTOWNER);
    HWND current_root = ::GetAncestor(current_foreground, GA_ROOTOWNER);
    return expected_root && (expected_root == current_root);
}

bool PasteAndRestore(std::wstring_view text, const ClipboardBackup& backup, HWND expected_target,
                     bool* clipboard_restored) {
    if (clipboard_restored) {
        *clipboard_restored = false;
    }
    // H1 guard: re-verify the foreground window IMMEDIATELY before the injection
    // sequence. The translation network call above can take seconds; if the user
    // Alt-Tabbed or focus shifted, pasting here would leak translated text into
    // (and send synthetic input to) the wrong application.
    if (!IsSameWindowForInjection(expected_target, ::GetForegroundWindow())) {
        // Abort: clipboard untouched, nothing pasted. The backup was never
        // overwritten here; the caller's scope-exit RAII restorer preserves the
        // original clipboard (it restores the capture-stage Ctrl+C overwrite).
        return false;
    }

    // Input P1-4 (fix-list F-03, review round 1): the strict paste leg. The
    // legacy H1 check above tolerates ANY window under the same GA_ROOTOWNER
    // and never verifies the FOCUS CONTROL: selecting text in control A,
    // clicking a sibling control B of the same top-level window during the
    // multi-second translation, leaves the legacy check satisfied and pastes
    // the translation into B (security seat evidence). Two additional gates,
    // both fail-closed, same suppression shape as the H1 abort (no clipboard
    // write, no Ctrl+V; the caller's RAII restorer preserves the original):
    //   1. EXACT ROOT: the current foreground must resolve to the SAME GA_ROOT
    //      (parent chain) as the captured target. An owned popup/dialog shares
    //      the GA_ROOTOWNER but is a DIFFERENT GA_ROOT, and is now refused.
    //      (Tightened HERE, not inside IsSameWindowForInjection: worker.cpp's
    //      release gate and Enter send gate consume that helper's root-owner
    //      tolerance as their established contract - the round-2 release leg
    //      already carries its own hwndFocus check.)
    //   2. FOCUS CONTROL: the captured window thread's CURRENT hwndFocus must
    //      equal the capture-time hwndFocus recorded by CopySelectedText on
    //      this same thread (see t_paste_capture_focus). An invalid record
    //      (failed capture-time probe) degrades to the legacy behavior.
    if (expected_target) {
        const HWND gate_fg = ::GetForegroundWindow();
        const HWND expected_root = ::GetAncestor(expected_target, GA_ROOT);
        const HWND current_root = gate_fg ? ::GetAncestor(gate_fg, GA_ROOT) : nullptr;
        if (expected_root == nullptr || expected_root != current_root) {
            DIAG_F("WIN32_INPUT/PasteAndRestore/002: paste suppressed (Input P1-4): foreground root drifted "
                   "(owned popup / different GA_ROOT; expected_root=%p current_root=%p)\n",
                   reinterpret_cast<void*>(expected_root), reinterpret_cast<void*>(current_root));
            return false;
        }
        if (t_paste_capture_focus.valid) {
            DWORD gate_pid = 0;
            const DWORD gate_tid = ::GetWindowThreadProcessId(expected_target, &gate_pid);
            GUITHREADINFO gate_gti{};
            gate_gti.cbSize = sizeof(gate_gti);
            const HWND current_focus =
                (gate_tid != 0 && ::GetGUIThreadInfo(gate_tid, &gate_gti))
                    ? gate_gti.hwndFocus
                    : nullptr; // unreadable focus is a drift, not a pass
            if (current_focus != t_paste_capture_focus.focus_hwnd) {
                DIAG_F("WIN32_INPUT/PasteAndRestore/003: paste suppressed (Input P1-4): focus control drifted "
                       "during translation (capture=%p current=%p)\n",
                       reinterpret_cast<void*>(t_paste_capture_focus.focus_hwnd),
                       reinterpret_cast<void*>(current_focus));
                return false;
            }
        }
    }

    // FIX-B1 (R2-2 / fix-list R2-4 option (a), 261029_0001): PRE-PASTE
    // RE-BASELINE. The write below is destructive by construction (EmptyClipboard
    // -> translated text), so a copy the user made during the multi-second
    // translation must be captured BEFORE it disappears. Pre-fix that copy was
    // destroyed here and the restore ladder then saw our own paste write
    // (current == own) and replayed the PRE-TASK snapshot, so the loss was
    // invisible in the log (code-mimo F-02). When a foreign write is observed,
    // the restore target becomes the freshly stashed live clipboard, i.e. the
    // user's LATEST copy is re-published instead of the pre-task snapshot.
    ClipboardBackup mid_task_stash;
    const ClipboardBackup* restore_target = &backup;
    switch (RebaselineClipboardBeforePaste(backup, mid_task_stash)) {
    case ClipboardPrePasteRebaseline::StashedUserCopy:
        restore_target = &mid_task_stash;
        break;
    case ClipboardPrePasteRebaseline::StashFailed:
        // Documented fallback: the mid-task content could not be captured, so
        // the paste write forfeits it. Keep the pre-task snapshot as the target
        // (privacy: the translated text never stays behind); /002 logged why.
        break;
    case ClipboardPrePasteRebaseline::SameAsTaskWrite:
    case ClipboardPrePasteRebaseline::SequenceUnknown:
        break; // no contention evidence: the pre-fix target, unchanged
    }

    bool ok = SetClipboardText(text);
    bool pasted = false;
    if (ok) {
        // 261231_P1 (FIX-003): the chord result is no longer discarded. A
        // failed injection (UIPI, a removed hook, a chord the target never
        // received) used to return true (= clipboard write only), so the
        // caller recorded a ledger success, disarmed its restorer and skipped
        // the REQ-R03 release for a paste that never landed.
        pasted = PasteSelection();
        ::Sleep(kPasteSettleDelayMs); // M1: minimal paste settle (Electron/Slate.js IPC stability)
    }

    // F7 (session 260908_0002, log 문제2 clipboard_restored=0): the original
    // clipboard (text + extra formats) is USER DATA - a silently failed restore
    // leaves the translated text on the clipboard permanently. RestoreClipboard
    // already retries OpenClipboard contention (REQ-R13 backoff inside its
    // ScopedClipboard); on a still-failing result give the target app a short
    // extra window (it may still be releasing the clipboard right after its
    // async read), then report the ACTUAL outcome so the caller never disarms
    // its own scope-exit restorer on a restore that did not happen.
    // 261231_P1 (FIX-003): this restore path runs UNCONDITIONALLY - also when
    // the chord failed - so the mid-task re-baseline stash (FIX-B1 R2-4, see
    // above) is always re-published; the failure is reported only afterwards.
    bool restored = RestoreClipboard(*restore_target);
    if (!restored) {
        ::Sleep(50);
        restored = RestoreClipboard(*restore_target);
    }
    if (clipboard_restored) {
        *clipboard_restored = restored;
    }
    if (!restored) {
        DIAG_F("WIN32_INPUT/PasteAndRestore/001: original clipboard restore NOT confirmed after retries (OpenClipboard contention, or a "
               "deliberate skip logged as WIN32_INPUT/RestoreClipboard/001-003); caller RAII restorer is the final fallback\n");
    }
    // 261231_P1 (FIX-003): the paste chord failed after the clipboard write
    // succeeded. The restore above already ran; report failure so the caller
    // skips the ledger write / REQ-R03 release skip / restorer disarm and
    // treats the task as a no-paste outcome (shape-only log: hwnd only).
    if (ok && !pasted) {
        DIAG_F("WIN32_INPUT/PasteAndRestore/004: paste chord injection failed (hwnd=%p); translation not pasted, reporting failure (restore path already ran)\n",
               reinterpret_cast<void*>(expected_target));
        return false;
    }
    return ok;
}

void SendEnterKey(bool release_shift) {
    (void)release_shift;
    // Explicitly release all modifier keys to prevent Shift+Enter / Ctrl+Enter misinterpretation
    // Input P2-2 (v0.10.5): VK_LWIN/VK_RWIN join the release list - a held Win
    // would otherwise turn the synthetic Enter into Win+Enter (Narrator).
    const WORD mods[] = {
        VK_LSHIFT, VK_RSHIFT, VK_SHIFT,
        VK_LCONTROL, VK_RCONTROL, VK_CONTROL,
        VK_LMENU, VK_RMENU, VK_MENU,
        VK_LWIN, VK_RWIN
    };
    // W1/A5 (session 260910_0007): batched release. All GetAsyncKeyState
    // samples are taken BEFORE any injection (same states observed, same
    // mods[] order as the old per-modifier sends), the released modifiers are
    // collected into one INPUT array, and a single SendInput injects them —
    // the target can no longer observe a half-released modifier state between
    // two sends. Failure semantics checked: the old loop ignored every
    // per-call SendInput result; SendInput(n) returns the count of events
    // actually inserted (events are queued in array order, so a partial batch
    // releases the same prefix the old loop would have released before an
    // equivalent failure point). The return value stays ignored, and with zero
    // modifiers held no SendInput call is made at all — exactly like the old
    // loop body. Hygiene/atomicity only; NOT a perf claim (common case was
    // already 0-2 syscalls).
    INPUT ups[sizeof(mods) / sizeof(mods[0])];
    UINT n = 0;
    for (WORD m : mods) {
        if ((::GetAsyncKeyState(m) & 0x8000) != 0) {
            ups[n++] = CreateKeyInput(m, true, EXTRA_INFO_MARKER);
        }
    }
    if (n > 0) {
        ::SendInput(n, ups, sizeof(INPUT));
    }
    ::Sleep(10);

    // Hardware scancode 0x1C for Enter key with 35ms hold duration
    INPUT enter_down = {};
    enter_down.type = INPUT_KEYBOARD;
    enter_down.ki.wVk = VK_RETURN;
    enter_down.ki.wScan = 0x1C;
    enter_down.ki.dwFlags = 0;
    enter_down.ki.time = 0;
    enter_down.ki.dwExtraInfo = EXTRA_INFO_MARKER;

    ::SendInput(1, &enter_down, sizeof(INPUT));
    ::Sleep(35); // 35ms hold duration

    INPUT enter_up = enter_down;
    enter_up.ki.dwFlags = KEYEVENTF_KEYUP;
    ::SendInput(1, &enter_up, sizeof(INPUT));
}

// REQ-R17 (audit §5 latent item 5): non-empty GCS_COMPSTR on the foreground
// window's IME context == a composition is still open. Passing (LPVOID)0/0
// queries the required buffer size; > 0 means a live composition string.
// See the header contract: NEVER call from a low-level hook callback.
//
// SCOPE DOWNGRADE (Phase 7 report §2.3, REQ-014): this is an IMM32 backstop -
// Korean IME and other legacy IMM32-based IMEs ONLY. Modern Microsoft
// Japanese/Chinese IMEs are TSF-native: they keep composition state in
// ITfContext objects that are never mirrored into the IMM32 context, so
// GCS_COMPSTR reads empty/0 and this function returns FALSE EVEN WHILE a
// TSF composition is open. GATE 2 is therefore a Korean/legacy-IME-only
// backstop and must not be relied on for TSF IME protection; the hook-side
// VK_PROCESSKEY mirror (ImeMirrorNext) is the only language-agnostic signal
// (report §3.4). Failing to detect here lets the pipeline proceed, which is
// why GATE 1 (mirror) remains the primary defense.
bool ForegroundImeComposing() {
    HWND hwnd = ::GetForegroundWindow();
    if (!hwnd) {
        return false;
    }
    HIMC himc = ::ImmGetContext(hwnd);
    if (!himc) {
        return false; // window has no IME context -> nothing composing
    }
    const LONG comp_size = ::ImmGetCompositionStringW(himc, GCS_COMPSTR, nullptr, 0);
    ::ImmReleaseContext(hwnd, himc);
    return comp_size > 0;
}

} // namespace emebalachat
