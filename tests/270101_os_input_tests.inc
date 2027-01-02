// ---------------------------------------------------------------------------
// 270101_os_input_tests.inc — 270101 W1R unit U6a OS-input remediation suite
//
//   W1R-F02  mouse_hook.cpp low-level wheel delta: the signed delta comes from
//            MSLLHOOKSTRUCT::mouseData (HIGH word), NOT from a wheel-delta
//            macro applied to wParam (which is the message id in WH_MOUSE_LL
//            and always read 0). Pure extraction + source pins.
//   W1R-F13  growable Win32 path buffers: the shared GrowWin32PathBuffer
//            retry/doubling/cap contract (run against a stub query, so a deep
//            path is simulated headlessly), the live GetExecutableDir check,
//            and the exact replacement of the three fixed MAX_PATH queries
//            (config_storage.cpp, asset_loader.cpp, win32_input.cpp).
//   W1R-F14  non-HGLOBAL clipboard filter: extended IsGdiClipboardFormat
//            ranges + the skipped-format PARTIAL predicate + the RAII lock and
//            partial marking inside CaptureClipboardSnapshot (source pins), plus
//            a real palette-only clipboard snapshot marking partial.
//   W1R-F16  tray owner subclass self-removes on WM_NCDESTROY (source pin).
//   W1R-SEC14 the config temp name carries a 64-bit CSPRNG hex nonce, the
//            pre-rename reparse check runs before the move, and the CSPRNG
//            failure refuses the save (source pins + the temp-leaf shape read
//            off a real failed save).
//
// REGISTRATION: the 270101 W1R integration pass must add
//   #include "270101_os_input_tests.inc"
// to the .inc cluster in tests/run_tests.cpp (this unit was barred from editing
// the runner) and call
//   os_input_tests::RunOsInputSuite();
// from main().
//
// Safety: no window is shown, no synthetic input is injected. The one
// clipboard-touching leg stages a palette-only clipboard on the real clipboard,
// so the ambient clipboard is backed up first and restored at the end (the
// house pattern: tests/261231_phase1_pipeline_tests.inc). Every temp file lives
// under %TEMP%.
// ---------------------------------------------------------------------------

#include "../src/config.hpp"
#include "unicode_utils.hpp"  // 270102 E4-A: canonical Emebala_common header
#include "../src/win32_input.hpp"

#include <atomic>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <string_view>
#include <thread>

#include <windows.h>

namespace emebalachat {
// 270101 W1R external-linkage seams defined in the edited src TUs. The
// headers carrying them are not in U6a's write set (unicode_utils.hpp is, and
// GrowWin32PathBuffer already lives there).
int SignedWheelDeltaFromLowLevelMouseData(DWORD mouse_data); // src/mouse_hook.cpp
bool SkippedGdiClipboardFormatLosesContent(UINT format, bool have_bitmap_bytes); // src/win32_input.cpp
void SetConfigTempNonceHexForTest(const wchar_t* hex16); // src/config.cpp
} // namespace emebalachat

namespace os_input_tests {

namespace {

std::string LoadOsInputSource(const wchar_t* relative_path) {
    std::string source;
    if (!ReadRepoSrc(relative_path, source)) return std::string{};
    return source;
}

std::size_t CountOfText(const std::string& haystack, const std::string& needle) {
    if (needle.empty()) return 0;
    std::size_t n = 0;
    for (std::size_t at = haystack.find(needle); at != std::string::npos;
         at = haystack.find(needle, at + needle.size())) {
        ++n;
    }
    return n;
}

bool OccursAfterText(const std::string& haystack, const std::string& needle,
                     const std::string& after) {
    const std::size_t at = haystack.find(after);
    if (at == std::string::npos) return false;
    return haystack.find(needle, at) != std::string::npos;
}

std::string SliceText(const std::string& source, const std::string& begin_marker,
                      const std::string& end_marker) {
    const std::size_t begin = source.find(begin_marker);
    if (begin == std::string::npos) return std::string{};
    const std::size_t end = source.find(end_marker, begin + begin_marker.size());
    if (end == std::string::npos) return std::string{};
    return source.substr(begin, end - begin);
}

// A private temp dir under %TEMP% with a pid+tag name.
std::filesystem::path FreshOsDir(const wchar_t* tag) {
    std::error_code ec;
    const auto base = std::filesystem::temp_directory_path(ec);
    if (ec) return {};
    const auto dir = base / (L"emebala_270101_osinput_" +
                             std::to_wstring(::GetCurrentProcessId()) + L"_" + tag + L"_" +
                             std::to_wstring(::GetTickCount64()));
    std::filesystem::remove_all(dir, ec);
    std::filesystem::create_directories(dir, ec);
    if (ec) return {};
    return dir;
}

bool IsLowerHexN(std::wstring_view s, std::size_t n) {
    if (s.size() != n) return false;
    for (const wchar_t c : s) {
        const bool digit = c >= L'0' && c <= L'9';
        const bool lower = c >= L'a' && c <= L'f';
        if (!digit && !lower) return false;
    }
    return true;
}

// Retry-once contention tolerance for the live clipboard leg (same policy as
// the house RunClipboardLiveCheck, self-contained so this include does not
// depend on its position inside run_tests.cpp).
template <typename Body>
bool RunOsClipboardLive(const char* label, Body&& body) {
    for (int attempt = 0; attempt < 2; ++attempt) {
        if (body()) return true;
        if (attempt == 0) ::Sleep(150);
    }
    std::cout << "[SKIP] " << label
              << ": external clipboard contention; the assertion was not evaluated." << std::endl;
    return false;
}

} // namespace

// ---- 1. W1R-F02: signed wheel delta from mouseData -------------------------
void TestOsWheelDeltaExtraction() {
    std::cout << "[RUN] Testing 270101 W1R-F02 low-level wheel delta extraction..."
              << std::endl;
    const int failures_before = g_failed_count;

    // The delta lives in the HIGH word; the LOW word (X-button flags) must be
    // ignored, and the 16-bit value is sign-extended (a negative notch is a
    // negative delta, not 65416).
    TEST_CHECK(emebalachat::SignedWheelDeltaFromLowLevelMouseData(0x00780000u) == 120,
               "W1R-F02: a +120 (WHEEL_DELTA) notch in the HIGH word is +120");
    TEST_CHECK(emebalachat::SignedWheelDeltaFromLowLevelMouseData(0xFF880000u) == -120,
               "W1R-F02: a -120 notch in the HIGH word is sign-extended to -120");
    TEST_CHECK(emebalachat::SignedWheelDeltaFromLowLevelMouseData(0x00000078u) == 0,
               "W1R-F02: a 120 in the LOW word (X-button flags) is NOT the delta");
    TEST_CHECK(emebalachat::SignedWheelDeltaFromLowLevelMouseData(0x00780005u) == 120,
               "W1R-F02: the LOW word's X-button bits do not perturb the delta");
    TEST_CHECK(emebalachat::SignedWheelDeltaFromLowLevelMouseData(0u) == 0,
               "W1R-F02: zero mouseData yields delta 0");
    TEST_CHECK(emebalachat::SignedWheelDeltaFromLowLevelMouseData(0x00010000u) == 1 &&
                   emebalachat::SignedWheelDeltaFromLowLevelMouseData(0xFFFF0000u) == -1,
               "W1R-F02: the 16-bit boundary values sign-extend correctly");

    const std::string mouse_hook = LoadOsInputSource(L"src\\mouse_hook.cpp");
    TEST_CHECK(!mouse_hook.empty(), "W1R-F02: src/mouse_hook.cpp resolves");
    if (!mouse_hook.empty()) {
        // The old pre-fix expression (a wheel-delta macro applied to the
        // message-id wParam) must be gone from code AND comments.
        TEST_CHECK(mouse_hook.find("GET_WHEEL_DELTA_WPARAM(wParam)") == std::string::npos,
                   "W1R-F02: the wParam wheel-delta expression is gone");
        TEST_CHECK(mouse_hook.find("int SignedWheelDeltaFromLowLevelMouseData(DWORD mouse_data)") !=
                           std::string::npos &&
                       mouse_hook.find("static_cast<short>(HIWORD(mouse_data))") !=
                           std::string::npos,
                   "W1R-F02: the shared extractor sign-extends HIWORD(mouseData)");
        const std::string proc = SliceText(
            mouse_hook, "LRESULT CALLBACK MouseHook::LowLevelMouseProc(",
            "} // namespace emebalachat");
        TEST_CHECK(!proc.empty(), "W1R-F02: LowLevelMouseProc body is locatable");
        TEST_CHECK(proc.find("SignedWheelDeltaFromLowLevelMouseData(ms->mouseData)") !=
                       std::string::npos,
                   "W1R-F02: the callback reads the delta from ms->mouseData through the "
                   "shared extractor");
        TEST_CHECK(OccursAfterText(proc, "SignedWheelDeltaFromLowLevelMouseData(ms->mouseData)",
                                   "if (wParam == WM_MOUSEWHEEL) {"),
                   "W1R-F02: the extraction sits inside the WM_MOUSEWHEEL branch");
    }

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] 270101 W1R-F02 wheel delta extraction passed." << std::endl;
    } else {
        std::cout << "[FAIL] 270101 W1R-F02 wheel delta extraction: "
                  << (g_failed_count - failures_before) << " check(s) failed." << std::endl;
    }
}

// ---- 2. W1R-F13: growable path buffer contract + the three query sites -----
void TestOsGrowablePathHelpers() {
    std::cout << "[RUN] Testing 270101 W1R-F13 growable Win32 path helpers..."
              << std::endl;
    const int failures_before = g_failed_count;

    // Contract (a): a path that fits the initial buffer answers in ONE call
    // with the exact produced length (no trailing NUL in the result).
    {
        const std::wstring path = L"C:\\a.exe"; // 8 chars
        int calls = 0;
        const std::wstring got = emebalachat::GrowWin32PathBuffer(
            16, 64,
            [&calls, &path](wchar_t* buffer, std::size_t capacity, std::size_t& produced) {
                ++calls;
                if (path.size() + 1 > capacity) {
                    return emebalachat::GrowablePathStep::NeedMore;
                }
                for (std::size_t i = 0; i < path.size(); ++i) buffer[i] = path[i];
                produced = path.size();
                return emebalachat::GrowablePathStep::Done;
            });
        TEST_CHECK(calls == 1 && got == path,
                   "W1R-F13: a path that fits the first buffer answers in one call");
    }

    // Contract (b): a query that reports truncation until the buffer fits grows
    // on every attempt (8 -> 16) and returns the full string.
    {
        const std::wstring path = L"C:\\a.exe"; // 8 chars + NUL = 9 > capacity 8
        int calls = 0;
        const std::wstring got = emebalachat::GrowWin32PathBuffer(
            8, 64,
            [&calls, &path](wchar_t* buffer, std::size_t capacity, std::size_t& produced) {
                ++calls;
                if (path.size() + 1 > capacity) {
                    return emebalachat::GrowablePathStep::NeedMore;
                }
                for (std::size_t i = 0; i < path.size(); ++i) buffer[i] = path[i];
                produced = path.size();
                return emebalachat::GrowablePathStep::Done;
            });
        TEST_CHECK(got == path && calls == 2,
                   "W1R-F13: a truncated first attempt doubles the buffer and retries once");
    }

    // Contract (c): a deep path (longer than MAX_PATH) is returned verbatim
    // after the doubling growth.
    {
        const std::wstring deep(300, L'x'); // longer than MAX_PATH
        int calls = 0;
        std::size_t last_capacity = 0;
        const std::wstring got = emebalachat::GrowWin32PathBuffer(
            260, 4096,
            [&](wchar_t* buffer, std::size_t capacity, std::size_t& produced) {
                ++calls;
                last_capacity = capacity;
                if (deep.size() < capacity) {
                    for (std::size_t i = 0; i < deep.size(); ++i) buffer[i] = deep[i];
                    produced = deep.size();
                    return emebalachat::GrowablePathStep::Done;
                }
                return emebalachat::GrowablePathStep::NeedMore;
            });
        TEST_CHECK(got == deep && calls == 2 && last_capacity == 520,
                   "W1R-F13: a 300-char path grows 260 -> 520 and returns verbatim");
    }

    // Contract (d): a query that always asks for more stops at the cap and
    // answers empty (never loops forever).
    {
        int calls = 0;
        const std::wstring got = emebalachat::GrowWin32PathBuffer(
            4, 16, [&calls](wchar_t*, std::size_t, std::size_t&) {
                ++calls;
                return emebalachat::GrowablePathStep::NeedMore;
            });
        TEST_CHECK(got.empty() && calls == 3,
                   "W1R-F13: the doubling stops at the cap after 4 -> 8 -> 16 and answers empty");
    }

    // Contract (e): an outright query failure answers empty with ONE call.
    {
        int calls = 0;
        const std::wstring got = emebalachat::GrowWin32PathBuffer(
            4, 16, [&calls](wchar_t*, std::size_t, std::size_t&) {
                ++calls;
                return emebalachat::GrowablePathStep::Failed;
            });
        TEST_CHECK(got.empty() && calls == 1,
                   "W1R-F13: a Failed attempt answers empty without retrying");
    }

    // Contract (f): a Done report that fills the whole buffer is inconsistent
    // with a completed path (no room for the terminator) and is refused.
    {
        const std::wstring got = emebalachat::GrowWin32PathBuffer(
            4, 16, [](wchar_t*, std::size_t capacity, std::size_t& produced) {
                produced = capacity; // fills the buffer
                return emebalachat::GrowablePathStep::Done;
            });
        TEST_CHECK(got.empty(),
                   "W1R-F13: a Done report with produced == capacity is refused");
    }

    // Live check: GetExecutableDir still resolves the running exe's parent and
    // is absolute (the growable query never regresses the normal path).
    {
        const std::filesystem::path exe_dir = emebalachat::GetExecutableDir();
        TEST_CHECK(!exe_dir.empty() && exe_dir.is_absolute(),
                   "W1R-F13: GetExecutableDir still resolves an absolute directory");
    }

    // Source pins: the three fixed MAX_PATH queries are replaced by the shared
    // growable helper, and the old local buffers are gone.
    const std::string config_src = LoadOsInputSource(L"src\\config_storage.cpp");
    const std::string asset_src = LoadOsInputSource(L"src\\ui\\asset_loader.cpp");
    const std::string win32_src = LoadOsInputSource(L"src\\win32_input.cpp");
    TEST_CHECK(!config_src.empty() && !asset_src.empty() && !win32_src.empty(),
               "W1R-F13: config_storage.cpp / asset_loader.cpp / win32_input.cpp resolve");
    if (!config_src.empty() && !asset_src.empty() && !win32_src.empty()) {
        TEST_CHECK(config_src.find("wchar_t exe_path[MAX_PATH]") == std::string::npos &&
                       asset_src.find("wchar_t exePath[MAX_PATH]") == std::string::npos &&
                       win32_src.find("wchar_t image_path[MAX_PATH]") == std::string::npos,
                   "W1R-F13: all three fixed MAX_PATH path buffers are gone");
        TEST_CHECK(CountOfText(config_src, "GrowWin32PathBuffer(") == 1 &&
                       CountOfText(asset_src, "GrowWin32PathBuffer(") == 1 &&
                       CountOfText(win32_src, "GrowWin32PathBuffer(") == 1,
                   "W1R-F13: each site routes its query through the shared growable helper");
        const std::string get_exe_dir = SliceText(
            config_src, "std::filesystem::path GetExecutableDir() {",
            "std::string ResolveModelPath(");
        TEST_CHECK(!get_exe_dir.empty() &&
                       get_exe_dir.find("GetModuleFileNameW") != std::string::npos &&
                       get_exe_dir.find("GrowWin32PathBuffer(") != std::string::npos &&
                       get_exe_dir.find("current_path") != std::string::npos,
                   "W1R-F13: GetExecutableDir grows the module query and keeps the CWD fallback");
        const std::string find_asset = SliceText(
            asset_src, "std::wstring FindAssetPath(", "} // namespace");
        TEST_CHECK(!find_asset.empty() &&
                       find_asset.find("GetModuleFileNameW") != std::string::npos &&
                       find_asset.find("GrowWin32PathBuffer(") != std::string::npos,
                   "W1R-F13: FindAssetPath grows the module query before probing assets");
        const std::string resolve_image = SliceText(
            win32_src, "ImageResolveStatus ResolveImageBasename(", "bool ExeNameEqualsCi(");
        TEST_CHECK(!resolve_image.empty() &&
                       resolve_image.find("QueryFullProcessImageNameW") != std::string::npos &&
                       resolve_image.find("GrowWin32PathBuffer(") != std::string::npos &&
                       resolve_image.find("ERROR_INSUFFICIENT_BUFFER") != std::string::npos,
                   "W1R-F13: ResolveImageBasename grows the image query on "
                   "ERROR_INSUFFICIENT_BUFFER");
    }

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] 270101 W1R-F13 growable path helpers passed." << std::endl;
    } else {
        std::cout << "[FAIL] 270101 W1R-F13 growable path helpers: "
                  << (g_failed_count - failures_before) << " check(s) failed." << std::endl;
    }
}

// ---- 3. W1R-F14: extended non-HGLOBAL clipboard filter ---------------------
void TestOsClipboardGdiFilter() {
    std::cout << "[RUN] Testing 270101 W1R-F14 clipboard GDI/non-HGLOBAL filter..."
              << std::endl;
    const int failures_before = g_failed_count;

    // The pre-existing four GDI standards stay filtered.
    TEST_CHECK(emebalachat::IsGdiClipboardFormat(CF_BITMAP) &&
                   emebalachat::IsGdiClipboardFormat(CF_METAFILEPICT) &&
                   emebalachat::IsGdiClipboardFormat(CF_PALETTE) &&
                   emebalachat::IsGdiClipboardFormat(CF_ENHMETAFILE),
               "W1R-F14: the four original GDI-handle formats stay filtered");

    // The display / owner-display standards are non-HGLOBAL and now filtered.
    TEST_CHECK(emebalachat::IsGdiClipboardFormat(CF_OWNERDISPLAY),
               "W1R-F14: CF_OWNERDISPLAY (hMem must be NULL) is filtered");
    TEST_CHECK(emebalachat::IsGdiClipboardFormat(CF_DSPBITMAP) &&
                   emebalachat::IsGdiClipboardFormat(CF_DSPMETAFILEPICT) &&
                   emebalachat::IsGdiClipboardFormat(CF_DSPENHMETAFILE),
               "W1R-F14: the CF_DSP* display aliases are filtered");
    TEST_CHECK(!emebalachat::IsGdiClipboardFormat(CF_DSPTEXT),
               "W1R-F14: CF_DSPTEXT (a text display alias) is not filtered as GDI");

    // The private and GDI-object ranges are filtered end to end.
    TEST_CHECK(emebalachat::IsGdiClipboardFormat(CF_PRIVATEFIRST) &&
                   emebalachat::IsGdiClipboardFormat(CF_PRIVATELAST) &&
                   emebalachat::IsGdiClipboardFormat(0x250u),
               "W1R-F14: the CF_PRIVATEFIRST..LAST range is filtered");
    TEST_CHECK(emebalachat::IsGdiClipboardFormat(CF_GDIOBJFIRST) &&
                   emebalachat::IsGdiClipboardFormat(CF_GDIOBJLAST) &&
                   emebalachat::IsGdiClipboardFormat(0x350u),
               "W1R-F14: the CF_GDIOBJFIRST..LAST range is filtered");
    TEST_CHECK(!emebalachat::IsGdiClipboardFormat(CF_PRIVATEFIRST - 1) &&
                   emebalachat::IsGdiClipboardFormat(CF_PRIVATELAST + 1) &&
                   emebalachat::IsGdiClipboardFormat(CF_GDIOBJFIRST - 1) &&
                   !emebalachat::IsGdiClipboardFormat(CF_GDIOBJLAST + 1),
               "W1R-F14: the private range ends at CF_PRIVATELAST, the adjacent GDI range "
               "starts at CF_GDIOBJFIRST, and only outside both ranges is unfiltered");

    // Byte-bearing standards stay safe (the snapshot must still capture them).
    TEST_CHECK(!emebalachat::IsGdiClipboardFormat(CF_UNICODETEXT) &&
                   !emebalachat::IsGdiClipboardFormat(CF_TEXT) &&
                   !emebalachat::IsGdiClipboardFormat(CF_HDROP) &&
                   !emebalachat::IsGdiClipboardFormat(CF_DIB) &&
                   !emebalachat::IsGdiClipboardFormat(CF_DIBV5) &&
                   !emebalachat::IsGdiClipboardFormat(CF_LOCALE),
               "W1R-F14: HGLOBAL byte formats stay capturable");

    // The skipped-format PARTIAL predicate: a skipped CF_BITMAP/CF_PALETTE is
    // reproduced from captured CF_DIB bytes, every other filtered format is
    // lost content, and non-GDI formats never mark partial.
    TEST_CHECK(emebalachat::SkippedGdiClipboardFormatLosesContent(CF_BITMAP, true) == false &&
                   emebalachat::SkippedGdiClipboardFormatLosesContent(CF_PALETTE, true) == false,
               "W1R-F14: CF_BITMAP/CF_PALETTE are reproduced by captured DIB bytes");
    TEST_CHECK(emebalachat::SkippedGdiClipboardFormatLosesContent(CF_BITMAP, false) &&
                   emebalachat::SkippedGdiClipboardFormatLosesContent(CF_PALETTE, false),
               "W1R-F14: without captured DIB bytes the skipped bitmap/palette is lost");
    TEST_CHECK(emebalachat::SkippedGdiClipboardFormatLosesContent(CF_ENHMETAFILE, true) &&
                   emebalachat::SkippedGdiClipboardFormatLosesContent(CF_METAFILEPICT, true) &&
                   emebalachat::SkippedGdiClipboardFormatLosesContent(CF_OWNERDISPLAY, true) &&
                   emebalachat::SkippedGdiClipboardFormatLosesContent(CF_DSPBITMAP, true) &&
                   emebalachat::SkippedGdiClipboardFormatLosesContent(CF_DSPMETAFILEPICT, true) &&
                   emebalachat::SkippedGdiClipboardFormatLosesContent(CF_DSPENHMETAFILE, true) &&
                   emebalachat::SkippedGdiClipboardFormatLosesContent(CF_PRIVATEFIRST, true) &&
                   emebalachat::SkippedGdiClipboardFormatLosesContent(CF_GDIOBJFIRST, true),
               "W1R-F14: every other filtered format is lost content even with DIB bytes");
    TEST_CHECK(!emebalachat::SkippedGdiClipboardFormatLosesContent(CF_UNICODETEXT, true) &&
                   !emebalachat::SkippedGdiClipboardFormatLosesContent(CF_DIB, true),
               "W1R-F14: a non-GDI format never marks partial");

    // Source pins: CaptureClipboardSnapshot arms partial for the skipped
    // non-HGLOBAL formats, locks through the RAII guard, and no longer has the
    // raw GlobalLock/GlobalUnlock pair inside the backup loop.
    const std::string win32_src = LoadOsInputSource(L"src\\win32_input.cpp");
    TEST_CHECK(!win32_src.empty(), "W1R-F14: src/win32_input.cpp resolves");
    if (!win32_src.empty()) {
        TEST_CHECK(win32_src.find("if (format >= CF_PRIVATEFIRST && format <= CF_PRIVATELAST)") !=
                           std::string::npos &&
                       win32_src.find("if (format >= CF_GDIOBJFIRST && format <= CF_GDIOBJLAST)") !=
                           std::string::npos &&
                       win32_src.find("case CF_OWNERDISPLAY:") != std::string::npos &&
                       win32_src.find("case CF_DSPBITMAP:") != std::string::npos &&
                       win32_src.find("case CF_DSPMETAFILEPICT:") != std::string::npos &&
                       win32_src.find("case CF_DSPENHMETAFILE:") != std::string::npos,
                   "W1R-F14: the filter covers the display, owner, private and GDI ranges");
        const std::string capture = SliceText(
            win32_src, "bool CaptureClipboardSnapshot(ClipboardBackup& out, DWORD timeout_ms,",
            "void RunClipboardBackupHelper(");
        TEST_CHECK(!capture.empty(), "W1R-F14: CaptureClipboardSnapshot is locatable");
        TEST_CHECK(capture.find("ScopedGlobalLockBytes locked(hData);") != std::string::npos &&
                       capture.find("::GlobalLock(hData)") == std::string::npos &&
                       capture.find("::GlobalUnlock(hData)") == std::string::npos,
                   "W1R-F14: the backup loop locks the HGLOBAL through the RAII guard "
                   "(no raw GlobalLock/GlobalUnlock pair left)");
        TEST_CHECK(capture.find("skipped_gdi_formats.push_back(fmt);") != std::string::npos &&
                       capture.find("SkippedGdiClipboardFormatLosesContent(") != std::string::npos &&
                       capture.find("WIN32_INPUT/BackupClipboard/007:") != std::string::npos,
                   "W1R-F14: skipped non-HGLOBAL formats are tracked and mark the snapshot partial");
        TEST_CHECK(capture.find("if (fmt == CF_DIB || fmt == CF_DIBV5)") != std::string::npos,
                   "W1R-F14: captured DIB bytes are remembered for the synthesis verdict");
    }

    // Behavioral: a clipboard holding only a non-HGLOBAL format (a palette, no
    // text, no byte payload) snapshots with the partial flag set and never
    // places the palette in the byte-payload list. The ambient clipboard is
    // backed up and restored around the fixture; the check is retry-once
    // contention-tolerant (the house RunClipboardLiveCheck pattern).
    {
        emebalachat::ClipboardBackup ambient;
        const bool ambient_ok = emebalachat::BackupClipboard(ambient);

        RunOsClipboardLive("W1R-F14 palette-only clipboard snapshot", [&]() -> bool {
            if (!::OpenClipboard(nullptr)) return false;
            ::EmptyClipboard();
            HPALETTE pal = ::CreateHalftonePalette(nullptr);
            bool staged = false;
            if (pal != nullptr) {
                if (::SetClipboardData(CF_PALETTE, pal) != nullptr) {
                    staged = true; // the clipboard owns the palette now
                } else {
                    ::DeleteObject(pal);
                }
            }
            ::CloseClipboard();
            if (!staged) return false; // staging failed; nothing to assert
            emebalachat::NoteOwnClipboardWrite();
            const DWORD staged_seq = emebalachat::OwnClipboardWriteSeq();
            if (staged_seq == 0 || ::GetClipboardSequenceNumber() != staged_seq) {
                return false; // a foreign write landed
            }
            emebalachat::ClipboardBackup only_gdi;
            if (!emebalachat::BackupClipboard(only_gdi)) return false;
            if (only_gdi.seq_at_backup != staged_seq) return false; // foreign write
            TEST_CHECK(only_gdi.partial,
                       "W1R-F14: skipping the non-HGLOBAL CF_PALETTE marks the snapshot partial");
            bool palette_in_formats = false;
            for (const auto& entry : only_gdi.formats) {
                if (entry.first == CF_PALETTE) palette_in_formats = true;
            }
            TEST_CHECK(!palette_in_formats,
                       "W1R-F14: the palette never reaches the byte-payload list");
            return true;
        });

        if (ambient_ok) {
            emebalachat::NoteOwnClipboardWrite();
            emebalachat::RestoreClipboard(ambient);
        } else {
            emebalachat::SetClipboardText(L"");
        }
    }

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] 270101 W1R-F14 clipboard GDI/non-HGLOBAL filter passed."
                  << std::endl;
    } else {
        std::cout << "[FAIL] 270101 W1R-F14 clipboard GDI/non-HGLOBAL filter: "
                  << (g_failed_count - failures_before) << " check(s) failed." << std::endl;
    }
}

// ---- 4. W1R-F16: tray owner subclass self-removes on WM_NCDESTROY ----------
void TestOsTraySubclassSelfRemove() {
    std::cout << "[RUN] Testing 270101 W1R-F16 tray owner subclass WM_NCDESTROY..."
              << std::endl;
    const int failures_before = g_failed_count;

    const std::string tray_src = LoadOsInputSource(L"src\\ui\\tray.cpp");
    TEST_CHECK(!tray_src.empty(), "W1R-F16: src/ui/tray.cpp resolves");
    if (!tray_src.empty()) {
        const std::string proc = SliceText(
            tray_src, "LRESULT CALLBACK SystemTray::OwnerDpiSubclassProc(",
            "// ---- W1 (R1-22, session 261029_0001)");
        TEST_CHECK(!proc.empty(), "W1R-F16: OwnerDpiSubclassProc body is locatable");
        TEST_CHECK(proc.find("::RemoveWindowSubclass(hwnd, OwnerDpiSubclassProc, uIdSubclass);") !=
                       std::string::npos,
                   "W1R-F16: the proc removes its own subclass with the SAME uIdSubclass it "
                   "was installed with");
        TEST_CHECK(proc.find("if (msg == WM_NCDESTROY) {") != std::string::npos &&
                       OccursAfterText(proc,
                                       "::RemoveWindowSubclass(hwnd, OwnerDpiSubclassProc, uIdSubclass);",
                                       "if (msg == WM_NCDESTROY) {"),
                   "W1R-F16: the removal sits inside the WM_NCDESTROY branch");
        // The removal branch precedes the WM_DPICHANGED consumer and every
        // chained DefSubclassProc call (ComCtl32 contract: remove first).
        const std::size_t destroy_branch = proc.find("if (msg == WM_NCDESTROY) {");
        const std::size_t remove_at =
            proc.find("::RemoveWindowSubclass(hwnd, OwnerDpiSubclassProc, uIdSubclass);");
        const std::size_t dpi_branch = proc.find("if (msg == WM_DPICHANGED) {");
        const std::size_t chain_at = proc.find("::DefSubclassProc(");
        TEST_CHECK(destroy_branch != std::string::npos && remove_at != std::string::npos &&
                       dpi_branch != std::string::npos && chain_at != std::string::npos &&
                       destroy_branch < remove_at && remove_at < dpi_branch,
                   "W1R-F16: the WM_NCDESTROY self-removal precedes the WM_DPICHANGED "
                   "consumer and the chained DefSubclassProc");
        TEST_CHECK(tray_src.find("::SetWindowSubclass(hOwner_, OwnerDpiSubclassProc, kTrayDpiSubclassId,") !=
                       std::string::npos &&
                       tray_src.find("::RemoveWindowSubclass(hOwner_, OwnerDpiSubclassProc, kTrayDpiSubclassId);") !=
                           std::string::npos,
                   "W1R-F16: Destroy() still removes the subclass (idempotent after the "
                   "self-removal)");
    }

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] 270101 W1R-F16 tray owner subclass WM_NCDESTROY passed."
                  << std::endl;
    } else {
        std::cout << "[FAIL] 270101 W1R-F16 tray owner subclass WM_NCDESTROY: "
                  << (g_failed_count - failures_before) << " check(s) failed." << std::endl;
    }
}

// ---- 5. W1R-SEC14: config temp-name nonce + pre-rename reparse check --------
void TestOsConfigTempNonceAndReparse() {
    std::cout << "[RUN] Testing 270101 W1R-SEC14 config temp-name nonce + reparse..."
              << std::endl;
    const int failures_before = g_failed_count;

    const std::string config_src = LoadOsInputSource(L"src\\config_storage.cpp");
    TEST_CHECK(!config_src.empty(), "W1R-SEC14: src/config_storage.cpp resolves");
    if (!config_src.empty()) {
        TEST_CHECK(config_src.find("BCryptGenRandom(nullptr, bytes, static_cast<ULONG>(sizeof(bytes)),") !=
                       std::string::npos &&
                       config_src.find("BCRYPT_USE_SYSTEM_PREFERRED_RNG") != std::string::npos,
                   "W1R-SEC14: the temp nonce comes from BCryptGenRandom (CNG CSPRNG)");
        const std::string locked = SliceText(
            config_src, "bool AppConfig::SaveToFileLocked(",
            "std::string AppConfig::ToJsonString()");
        TEST_CHECK(!locked.empty(), "W1R-SEC14: SaveToFileLocked body is locatable");
        TEST_CHECK(locked.find("GenerateConfigTempNonceHex16()") != std::string::npos &&
                       locked.find("temp_nonce.empty()") != std::string::npos &&
                       locked.find("CFG/Save/005:") != std::string::npos,
                   "W1R-SEC14: an unavailable CSPRNG refuses the save (never a predictable fallback)");
        TEST_CHECK(locked.find("L\".\" + temp_nonce") != std::string::npos,
                   "W1R-SEC14: the nonce is appended to the pid+seq temp name");
        // The old predictable-only name builder (pid+seq, no nonce) is gone.
        TEST_CHECK(locked.find("std::to_wstring(save_tmp_seq.fetch_add(1, std::memory_order_relaxed));") ==
                       std::string::npos,
                   "W1R-SEC14: the pid+seq-only temp name (no nonce) is gone");
        const std::string move_check =
            "if (engine_client_policy_sync::PathChainHasReparsePoint(target_path)) {";
        const std::string move_call = "::MoveFileExW(tmp_path.c_str(), target_path.c_str(),";
        TEST_CHECK(locked.find(move_check) != std::string::npos &&
                       locked.find("CFG/Save/006:") != std::string::npos &&
                       OccursAfterText(locked, move_check, "temp_guard.Arm(tmp_path);") &&
                       OccursAfterText(locked, move_call, move_check),
                   "W1R-SEC14: the target-chain reparse check runs after the temp write and "
                   "before MoveFileExW");
        // The refusal returns false without releasing the armed temp guard, so
        // the guard removes the temp and the target is never touched.
        const std::size_t reparse_diag = locked.find("CFG/Save/006:");
        const std::size_t ret_after =
            reparse_diag == std::string::npos ? std::string::npos
                                              : locked.find("return false;", reparse_diag);
        const std::size_t rel_after =
            reparse_diag == std::string::npos ? std::string::npos
                                              : locked.find("temp_guard.Release();", reparse_diag);
        TEST_CHECK(reparse_diag != std::string::npos && ret_after != std::string::npos &&
                       rel_after != std::string::npos && ret_after < rel_after,
                   "W1R-SEC14: the reparse refusal returns false without releasing the temp guard");
    }

    // Behavioral: the temp leaf the writer creates during a failing save
    // carries <target>.tmp.<pid>.<seq>.<16 lowercase hex nonce>; the pinned
    // test nonce is used verbatim, and the production CSPRNG path keeps the
    // same shape. The target IS a directory, so the swap loses AFTER the temp
    // exists; the move-retry backoff keeps the leaf visible to the watcher.
    {
        const std::filesystem::path dir = FreshOsDir(L"nonce");
        TEST_CHECK(!dir.empty(), "W1R-SEC14: a private temp dir resolves");
        if (!dir.empty()) {
            emebalachat::AppConfig cfg;

            auto run_failing_save_capturing_leaf =
                [&](const std::filesystem::path& occupied_target, bool& out_failed) -> std::wstring {
                std::wstring seen;
                std::atomic<bool> watching{true};
                std::thread watcher([&] {
                    while (watching.load(std::memory_order_relaxed) && seen.empty()) {
                        std::error_code dec;
                        for (std::filesystem::directory_iterator it(dir, dec), end;
                             !dec && it != end; it.increment(dec)) {
                            const std::wstring name = it->path().filename().wstring();
                            if (name.find(L".tmp.") != std::wstring::npos) {
                                seen = name;
                                break;
                            }
                        }
                        ::Sleep(1);
                    }
                });
                out_failed = !cfg.SaveToFile(occupied_target);
                watching.store(false, std::memory_order_relaxed);
                watcher.join();
                return seen;
            };

            std::error_code ec;
            const std::wstring suffix =
                L".tmp." + std::to_wstring(::GetCurrentProcessId()) + L".";

            // Leg 1: pinned nonce -> exact leaf shape + verbatim nonce.
            emebalachat::SetConfigTempNonceHexForTest(L"0123456789abcdef");
            const std::filesystem::path occupied1 = dir / L"occupied_as_dir1";
            std::filesystem::create_directories(occupied1, ec);
            bool failed1 = false;
            const std::wstring seen1 = run_failing_save_capturing_leaf(occupied1, failed1);
            emebalachat::SetConfigTempNonceHexForTest(nullptr);
            TEST_CHECK(failed1,
                       "W1R-SEC14: the directory-target save fails closed after its temp exists");
            const std::wstring prefix1 = L"occupied_as_dir1" + suffix;
            const bool shape1 = seen1.size() > prefix1.size() &&
                                seen1.compare(0, prefix1.size(), prefix1) == 0;
            const std::wstring tail1 = shape1 ? seen1.substr(prefix1.size()) : std::wstring();
            const std::size_t dot1 = tail1.find(L'.');
            const std::wstring seq1 = dot1 == std::wstring::npos ? std::wstring() : tail1.substr(0, dot1);
            const std::wstring nonce1 = dot1 == std::wstring::npos ? std::wstring() : tail1.substr(dot1 + 1);
            TEST_CHECK(!seen1.empty() && shape1 && !seq1.empty() && IsLowerHexN(nonce1, 16),
                       "W1R-SEC14: the config temp leaf is <target>.tmp.<pid>.<seq>.<16 hex>");
            TEST_CHECK(nonce1 == L"0123456789abcdef",
                       "W1R-SEC14: the pinned test nonce is used verbatim in the temp leaf");

            // Leg 2: CSPRNG path (seam cleared) -> same 16-hex nonce shape.
            const std::filesystem::path occupied2 = dir / L"occupied_as_dir2";
            std::filesystem::create_directories(occupied2, ec);
            bool failed2 = false;
            const std::wstring seen2 = run_failing_save_capturing_leaf(occupied2, failed2);
            const std::wstring prefix2 = L"occupied_as_dir2" + suffix;
            const bool shape2 = seen2.size() > prefix2.size() &&
                                seen2.compare(0, prefix2.size(), prefix2) == 0;
            const std::wstring tail2 = shape2 ? seen2.substr(prefix2.size()) : std::wstring();
            const std::size_t dot2 = tail2.find(L'.');
            const std::wstring seq2 = dot2 == std::wstring::npos ? std::wstring() : tail2.substr(0, dot2);
            const std::wstring nonce2 = dot2 == std::wstring::npos ? std::wstring() : tail2.substr(dot2 + 1);
            TEST_CHECK(failed2 && shape2 && !seq2.empty() && IsLowerHexN(nonce2, 16),
                       "W1R-SEC14: the production CSPRNG temp leaf keeps the 16-hex nonce shape");
            emebalachat::SetConfigTempNonceHexForTest(nullptr);
            std::filesystem::remove_all(dir, ec);
        }
    }

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] 270101 W1R-SEC14 config temp-name nonce + reparse passed."
                  << std::endl;
    } else {
        std::cout << "[FAIL] 270101 W1R-SEC14 config temp-name nonce + reparse: "
                  << (g_failed_count - failures_before) << " check(s) failed." << std::endl;
    }
}

void RunOsInputSuite() {
    TestOsWheelDeltaExtraction();
    TestOsGrowablePathHelpers();
    TestOsClipboardGdiFilter();
    TestOsTraySubclassSelfRemove();
    TestOsConfigTempNonceAndReparse();
}

} // namespace os_input_tests
