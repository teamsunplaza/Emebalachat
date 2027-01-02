// 261231_P2 Unit G (Phase 2/3, group 6 + group 4 follow-up): UI-layer pins for
// FIX-062, FIX-061, FIX-063, FIX-041 and the FIX-033 settings-row wiring.
// Staged as an .inc next to the runner; entry point: Test261231Phase2Ui().
//
//   FIX-062  the dead `pad_h` local in OpenAiBuildSectionCards (the only C4189
//            production warning) is gone.
//   FIX-061  ChromeKitResources::BeginBuffer puts the previous selection back
//            into the memory DC before it deletes/reallocates the DIB, so an
//            unbalanced BeginBuffer can never DeleteObject a selected bitmap.
//   FIX-063  golden-frame pixel pins for the three layered overlays (badge,
//            tooltip, drag icon) at 96 and 144 DPI: the presented layered
//            surface is read back through PrintWindow(PW_RENDERFULLCONTENT)
//            into a 32bpp DIB, asserted non-blank with sane extents, identical
//            on a repeat read, and scaled 1.5x after a synthetic WM_DPICHANGED
//            driven through the ui::SetWindowDpiOverrideForTesting seam. The
//            device-lost recovery paths are source-pinned (badge / drag icon /
//            tooltip recreate+retry, popover per-render resource rebuild).
//   FIX-041  loopback transport harness: a real Winsock listener on 127.0.0.1
//            serves a real WinHTTP GET whose request line is assembled from the
//            production pure helpers (MapLanguageCode + UrlEncode) in the
//            production shape, with the production ChromeAdditionalHeaders set.
//            The listener captures the raw request bytes (request line, Host,
//            Accept, Accept-Language), answers 429 so the non-200 error-body
//            capture is exercised, then answers 302 to prove the
//            redirect-policy-NEVER closure (no follow-up request).
//   FIX-033  the loopback-only plaintext-http allowlist reaches the settings
//            dialog: one predicate (OpenAiHttpOriginOffLocalMachine) feeds the
//            live URL row, the consent gate and the fetch caption, and the
//            refusal caption reuses an existing StringId.
//
// The overlays are WS_EX_LAYERED windows presented through UpdateLayeredWindow
// and their LayeredD2DRenderer DIB is private, so the pixels are read back the
// way the OS exposes them: PrintWindow(hwnd, dc, PW_RENDERFULLCONTENT) returns
// the composited layered surface (probe-verified: BitBlt from the window DC,
// the screen DC and WM_PRINT all return blank for these windows). Every window
// is parked offscreen (ParkOffscreenForTest) before it is read, so the suite
// never paints on the desktop.
#include "../src/openai_compatible_client.hpp"
#include "../src/google_translate.hpp"
#include "unicode_utils.hpp"  // 270102 E4-A: canonical Emebala_common header
#include "../src/ui/badge.hpp"
#include "../src/ui/dialog_chrome_kit.hpp"
#include "../src/ui/dpi.hpp"
#include "../src/ui/drag_icon.hpp"
#include "../src/ui/openai_settings_window.hpp"
#include "../src/ui/tooltip.hpp"

#include <winhttp.h>

#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace phase2_ui_test {

constexpr UINT kPwRenderFullContent = 2; // PW_RENDERFULLCONTENT (0x00000002)

// ---------------------------------------------------------------- helpers ---

std::size_t CountOf(const std::string& haystack, const std::string& needle) {
    std::size_t n = 0;
    for (std::size_t at = haystack.find(needle); at != std::string::npos;
         at = haystack.find(needle, at + needle.size())) {
        ++n;
    }
    return n;
}

void PumpFor(int ms) {
    const ULONGLONG end = ::GetTickCount64() + static_cast<ULONGLONG>(ms);
    while (::GetTickCount64() < end) {
        MSG msg;
        while (::PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            ::TranslateMessage(&msg);
            ::DispatchMessageW(&msg);
        }
        ::Sleep(10);
    }
}

// ------------------------------------------------------------------ FIX-062 --

void CheckFix062DeadLocalRemoved() {
    std::string cpp;
    TEST_CHECK(ReadRepoSrc(L"src\\ui\\openai_settings_window.cpp", cpp),
               "FIX-062: openai_settings_window.cpp is readable");
    TEST_CHECK(!cpp.empty() && cpp.find("pad_h") == std::string::npos,
               "FIX-062: the dead pad_h local (C4189) is gone from the dialog");
    TEST_CHECK(cpp.find("int OpenAiBuildSectionCards(HWND dlg, RECT* out, int cap) {") !=
                   std::string::npos,
               "FIX-062: the section-card planner is still present (only the dead local left)");
}

// ------------------------------------------------------------------ FIX-061 --

void CheckFix061BeginBufferRestore() {
    std::string hdr;
    TEST_CHECK(ReadRepoSrc(L"src\\ui\\dialog_chrome_kit.hpp", hdr),
               "FIX-061: dialog_chrome_kit.hpp is readable");
    const std::size_t begin_at = hdr.find("HDC BeginBuffer(int width, int height) {");
    TEST_CHECK(begin_at != std::string::npos,
               "FIX-061: ChromeKitResources::BeginBuffer is present");
    const std::size_t restore_at =
        hdr.find("::SelectObject(mem_dc_, old_bitmap_);", begin_at);
    const std::size_t delete_at = hdr.find("::DeleteObject(dib_);", begin_at);
    TEST_CHECK(begin_at != std::string::npos && restore_at != std::string::npos &&
                   delete_at != std::string::npos && restore_at < delete_at,
               "FIX-061: BeginBuffer restores old_bitmap_ BEFORE it deletes the DIB "
               "(restore-before-delete source order)");
    TEST_CHECK(hdr.find("if (old_bitmap_ != nullptr) {\n            ::SelectObject(mem_dc_, old_bitmap_);") !=
                   std::string::npos ||
                   hdr.find("if (old_bitmap_ != nullptr) {") != std::string::npos,
               "FIX-061: the restore is guarded by the old_bitmap_ null check");
    // Companion: Release() must not delete a selected DIB nor let the restore
    // handle outlive the memory DC it belongs to.
    const std::size_t release_at = hdr.find("void Release() noexcept {");
    const std::size_t release_restore =
        hdr.find("::SelectObject(mem_dc_, old_bitmap_);", release_at);
    const std::size_t release_clear = hdr.find("old_bitmap_ = nullptr;", release_at);
    const std::size_t release_delete = hdr.find("::DeleteObject(dib_);", release_at);
    TEST_CHECK(release_at != std::string::npos && release_restore != std::string::npos &&
                   release_clear != std::string::npos && release_delete != std::string::npos &&
                   release_restore < release_delete && release_clear < release_delete,
               "FIX-061: Release() restores and clears the cached selection before it deletes "
               "the DIB");

    // Behavioural balance smoke: the unbalanced pair (BeginBuffer twice, no
    // EndBuffer in between: the larger extent forces the realloc branch that
    // deletes and recreates the DIB) still returns a usable memory DC and the
    // trailing EndBuffer restores the stock bitmap. NOTE: the pre-fix
    // DeleteObject-while-selected path is NOT behaviourally observable on this
    // OS - a DIB section deletes while selected and GDI immediately recycles
    // the handle value, so "the stale handle can still be selected" is true
    // both before and after the fix. The restore-before-delete ORDER pin above
    // is therefore the real gate; this block keeps the live path exercised.
    emebalachat::ui::dialogchrome::ChromeKitResources kit;
    HDC dc = kit.BeginBuffer(64, 32);
    TEST_CHECK(dc != nullptr, "FIX-061: BeginBuffer(64,32) returns a memory DC");
    HBITMAP first =
        dc != nullptr ? static_cast<HBITMAP>(::GetCurrentObject(dc, OBJ_BITMAP)) : nullptr;
    TEST_CHECK(first != nullptr, "FIX-061: the first BeginBuffer selects its DIB");

    HDC dc2 = kit.BeginBuffer(96, 48); // unbalanced on purpose: no EndBuffer
    TEST_CHECK(dc2 == dc && dc2 != nullptr,
               "FIX-061: the unbalanced second BeginBuffer reuses the same memory DC");
    HBITMAP second =
        dc2 != nullptr ? static_cast<HBITMAP>(::GetCurrentObject(dc2, OBJ_BITMAP)) : nullptr;
    TEST_CHECK(second != nullptr && second != first,
               "FIX-061: the realloc selected the fresh DIB over the old one");

    HDC target = ::CreateCompatibleDC(nullptr);
    if (target != nullptr) {
        kit.EndBuffer(target, 1, 1);
        ::DeleteDC(target);
    }
    HBITMAP restored =
        dc != nullptr ? static_cast<HBITMAP>(::GetCurrentObject(dc, OBJ_BITMAP)) : nullptr;
    BITMAP restored_bm{};
    const int restored_got =
        restored != nullptr ? ::GetObjectW(restored, sizeof(restored_bm), &restored_bm) : 0;
    TEST_CHECK(restored_got == static_cast<int>(sizeof(BITMAP)) && restored_bm.bmWidth == 1 &&
                   restored_bm.bmHeight == 1,
               "FIX-061: after the unbalanced pair + EndBuffer the memory DC holds the "
               "restored stock 1x1 bitmap");
    TEST_CHECK(kit.BeginBuffer(0, 0) == nullptr,
               "FIX-061: the zero-extent guard is unchanged");
    kit.Release();
}

// ------------------------------------------------------------------ FIX-063 --

// One window-rect readback of a layered window's composited surface.
struct FrameCapture {
    HDC dc = nullptr;
    HBITMAP bmp = nullptr;
    HGDIOBJ old = nullptr;
    unsigned char* bits = nullptr;
    int w = 0;
    int h = 0;
    int ink = 0;
    int left = 0;
    int top = 0;
    int right = -1;
    int bottom = -1;

    FrameCapture() = default;
    FrameCapture(const FrameCapture&) = delete;
    FrameCapture& operator=(const FrameCapture&) = delete;
    ~FrameCapture() { Reset(); }

    void Reset() {
        if (dc != nullptr) {
            if (old != nullptr) ::SelectObject(dc, old);
            if (bmp != nullptr) ::DeleteObject(bmp);
            ::DeleteDC(dc);
        }
        dc = nullptr;
        bmp = nullptr;
        old = nullptr;
        bits = nullptr;
        w = 0;
        h = 0;
        ink = 0;
        left = 0;
        top = 0;
        right = -1;
        bottom = -1;
    }
};

bool CaptureLayeredFrame(HWND hwnd, FrameCapture& out) {
    out.Reset();
    RECT rc{};
    if (hwnd == nullptr || !::GetWindowRect(hwnd, &rc)) return false;
    const int w = static_cast<int>(rc.right - rc.left);
    const int h = static_cast<int>(rc.bottom - rc.top);
    if (w <= 0 || h <= 0) return false;
    BITMAPINFO bi{};
    bi.bmiHeader.biSize = sizeof(bi.bmiHeader);
    bi.bmiHeader.biWidth = w;
    bi.bmiHeader.biHeight = -h; // top-down, like the layered DIB
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;
    out.dc = ::CreateCompatibleDC(nullptr);
    if (out.dc == nullptr) return false;
    void* bits = nullptr;
    out.bmp = ::CreateDIBSection(out.dc, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (out.bmp == nullptr || bits == nullptr) {
        out.Reset();
        return false;
    }
    out.old = ::SelectObject(out.dc, out.bmp);
    out.bits = static_cast<unsigned char*>(bits);
    out.w = w;
    out.h = h;
    std::memset(out.bits, 0, static_cast<std::size_t>(w) * static_cast<std::size_t>(h) * 4u);
    if (!::PrintWindow(hwnd, out.dc, kPwRenderFullContent)) {
        out.Reset();
        return false;
    }
    // Ink = any non-black BGR pixel (the layered target is B8G8R8A8 with the
    // pill/card colour painted over a zeroed background).
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            const unsigned char* p =
                out.bits + (static_cast<std::size_t>(y) * static_cast<std::size_t>(w) +
                            static_cast<std::size_t>(x)) * 4u;
            if (p[0] != 0 || p[1] != 0 || p[2] != 0) {
                if (out.ink == 0) {
                    out.left = out.right = x;
                    out.top = out.bottom = y;
                }
                if (x < out.left) out.left = x;
                if (x > out.right) out.right = x;
                if (y < out.top) out.top = y;
                if (y > out.bottom) out.bottom = y;
                ++out.ink;
            }
        }
    }
    return true;
}

bool SameFrameBytes(const FrameCapture& a, const FrameCapture& b) {
    if (a.w != b.w || a.h != b.h || a.bits == nullptr || b.bits == nullptr) return false;
    const std::size_t bytes =
        static_cast<std::size_t>(a.w) * static_cast<std::size_t>(a.h) * 4u;
    return std::memcmp(a.bits, b.bits, bytes) == 0;
}

// Forces the window's DPI through the production override seam and runs the
// real WM_DPICHANGED handler (re-measure + reallocate + re-render), so the
// golden frame is produced by the live paint path at that DPI.
void ForceDpi(HWND hwnd, UINT dpi) {
    emebalachat::ui::SetWindowDpiOverrideForTesting(hwnd, dpi);
    ::SendMessageW(hwnd, WM_DPICHANGED, MAKELPARAM(dpi, dpi), 0);
    PumpFor(60);
}

// One golden-frame pair (96 then 144 DPI) for a single overlay window.
void GoldenFramePair(const char* name, HWND hwnd) {
    const std::string label(name);
    TEST_CHECK(hwnd != nullptr && ::IsWindow(hwnd),
               "FIX-063: " + label + " window exists for the golden-frame pins");
    if (hwnd == nullptr || !::IsWindow(hwnd)) return;

    ForceDpi(hwnd, 96);
    FrameCapture f96;
    const bool cap96 = CaptureLayeredFrame(hwnd, f96);
    TEST_CHECK(cap96 && f96.w > 0 && f96.h > 0,
               "FIX-063: " + label + " reads back a 96-DPI frame (PrintWindow full content)");
    TEST_CHECK(f96.ink > 0, "FIX-063: " + label + " 96-DPI frame is non-blank");
    TEST_CHECK(f96.ink * 5 >= f96.w * f96.h,
               "FIX-063: " + label + " 96-DPI frame carries ink over at least a fifth of the window");
    TEST_CHECK(f96.left >= 0 && f96.top >= 0 && f96.right < f96.w && f96.bottom < f96.h &&
                   f96.right - f96.left >= f96.w / 2 && f96.bottom - f96.top >= f96.h / 4,
               "FIX-063: " + label + " 96-DPI ink extents are sane (inside the window, "
               "spanning most of the width and a substantial band of the height)");

    FrameCapture f96b;
    const bool cap96b = CaptureLayeredFrame(hwnd, f96b);
    TEST_CHECK(cap96b && SameFrameBytes(f96, f96b),
               "FIX-063: " + label + " 96-DPI golden frame is deterministic on a repeat read");

    ForceDpi(hwnd, 144);
    FrameCapture f144;
    const bool cap144 = CaptureLayeredFrame(hwnd, f144);
    TEST_CHECK(cap144 && f144.w > 0 && f144.h > 0,
               "FIX-063: " + label + " reads back a 144-DPI frame after WM_DPICHANGED");
    if (!cap96 || !cap144) return;
    const int expect_w = emebalachat::ui::ScaleDipsToPixels(f96.w, 144);
    const int expect_h = emebalachat::ui::ScaleDipsToPixels(f96.h, 144);
    TEST_CHECK(f144.w - expect_w <= 1 && expect_w - f144.w <= 1 && f144.h - expect_h <= 1 &&
                   expect_h - f144.h <= 1,
               "FIX-063: " + label + " 144-DPI window extent is the 1.5x scale of the 96-DPI one");
    TEST_CHECK(f144.ink > 0 && f144.ink > f96.ink,
               "FIX-063: " + label + " 144-DPI frame is non-blank and carries more ink than 96");
    TEST_CHECK(f144.ink * 5 >= f144.w * f144.h,
               "FIX-063: " + label + " 144-DPI frame ink covers at least a fifth of the window");
    TEST_CHECK(f144.left >= 0 && f144.top >= 0 && f144.right < f144.w &&
                   f144.bottom < f144.h && f144.right - f144.left >= f144.w / 2 &&
                   f144.bottom - f144.top >= f144.h / 4,
               "FIX-063: " + label + " 144-DPI ink extents are sane");

    FrameCapture f144b;
    const bool cap144b = CaptureLayeredFrame(hwnd, f144b);
    TEST_CHECK(cap144b && SameFrameBytes(f144, f144b),
               "FIX-063: " + label + " 144-DPI golden frame is deterministic on a repeat read");
}

void CheckFix063GoldenFrames() {
    const HINSTANCE hInst = ::GetModuleHandleW(nullptr);

    // ---- badge ----
    {
        emebalachat::FloatingBadge badge;
        const bool created = badge.Create(hInst, L"KO", L"EN");
        TEST_CHECK(created, "FIX-063: the floating badge creates in this session");
        if (created) {
            ParkOffscreenForTest(badge.GetHwnd());
            PumpFor(120);
            GoldenFramePair("badge", badge.GetHwnd());
            emebalachat::ui::ClearWindowDpiOverrideForTesting(badge.GetHwnd());
            badge.Destroy();
        }
    }

    // ---- tooltip (message card; the long autohide keeps the card alive for
    // both DPI legs) ----
    {
        emebalachat::TooltipWindow tip;
        const bool created = tip.Create(hInst);
        TEST_CHECK(created, "FIX-063: the tooltip window creates in this session");
        if (created) {
            tip.ShowMessage(260, 220, L"261231", L"golden frame probe text",
                            emebalachat::TooltipWindow::kGenNone, 120000);
            PumpFor(180);
            ParkOffscreenForTest(tip.GetHwnd());
            PumpFor(60);
            TEST_CHECK(tip.IsVisible(), "FIX-063: the tooltip fixture card is visible");
            GoldenFramePair("tooltip", tip.GetHwnd());
            emebalachat::ui::ClearWindowDpiOverrideForTesting(tip.GetHwnd());
            tip.Dismiss();
            PumpFor(80);
            tip.Destroy();
        }
    }

    // ---- drag icon ----
    {
        emebalachat::DragIconWindow icon;
        const bool created = icon.Create(hInst);
        TEST_CHECK(created, "FIX-063: the drag icon window creates in this session");
        if (created) {
            emebalachat::DragIconWindow::RequestShowAt(icon.GetHwnd(), 340, 320);
            PumpFor(220);
            ParkOffscreenForTest(icon.GetHwnd());
            PumpFor(60);
            TEST_CHECK(icon.IsVisible(), "FIX-063: the drag icon fixture is visible");
            GoldenFramePair("drag_icon", icon.GetHwnd());
            emebalachat::ui::ClearWindowDpiOverrideForTesting(icon.GetHwnd());
            icon.Hide();
            icon.Destroy();
        }
    }

    // ---- device-lost recovery source pins (the recovery path is private, so
    // the pins hold the recreate + single retry contract in place) ----
    std::string badge_cpp;
    std::string drag_cpp;
    std::string tooltip_cpp;
    std::string popover_cpp;
    TEST_CHECK(ReadRepoSrc(L"src\\ui\\badge.cpp", badge_cpp) &&
                   ReadRepoSrc(L"src\\ui\\drag_icon.cpp", drag_cpp) &&
                   ReadRepoSrc(L"src\\ui\\tooltip.cpp", tooltip_cpp) &&
                   ReadRepoSrc(L"src\\ui\\explain_popover_window.cpp", popover_cpp),
               "FIX-063: the overlay implementation files are readable");
    TEST_CHECK(badge_cpp.find("if (IsRecoverableDeviceLost(hr)) {") != std::string::npos &&
                   badge_cpp.find("if (reentry_allowed && RecreateAfterDeviceLost()) {") !=
                       std::string::npos &&
                   badge_cpp.find("bool FloatingBadge::RecreateAfterDeviceLost() {") !=
                       std::string::npos,
               "FIX-063: the badge recovers from D2DERR_RECREATE_TARGET with one bounded retry");
    TEST_CHECK(drag_cpp.find("if (IsRecoverableDeviceLost(hr)) {") != std::string::npos &&
                   drag_cpp.find("if (reentry_allowed && RecreateAfterDeviceLost()) {") !=
                       std::string::npos &&
                   drag_cpp.find("bool DragIconWindow::RecreateAfterDeviceLost() {") !=
                       std::string::npos &&
                   drag_cpp.find("return renderer_.has_bitmap() && dc_render_target_ != nullptr;") !=
                       std::string::npos,
               "FIX-063: the drag icon recovers from device loss and reports the fresh target");
    TEST_CHECK(tooltip_cpp.find("void TooltipWindow::FinishRender(HRESULT hr) {") !=
                       std::string::npos &&
                   tooltip_cpp.find("void TooltipWindow::RecreateAfterDeviceLost() {") !=
                       std::string::npos &&
                   tooltip_cpp.find("device_recreate_succeeded_ = renderer_.has_bitmap() && "
                                    "scratch_brush_ != nullptr;") != std::string::npos,
               "FIX-063: the tooltip recreates its target and only reports success with a "
               "fresh bitmap and scratch brush");
    TEST_CHECK(popover_cpp.find("void ExplainPopoverWindow::RenderToHdc(HDC hdc, int width_px, "
                                "int height_px, bool include_child) {") != std::string::npos &&
                   popover_cpp.find("if (!CreateD2DResources()) return;") != std::string::npos,
               "FIX-063: the explain popover rebuilds its D2D resources per HDC render "
               "(its device-lost path is the CreateD2DResources gate)");
}

// ------------------------------------------------------------------ FIX-041 --

// Winsock is resolved through ws2_32.dll by hand: this TU is compiled after
// <windows.h> pulled in the legacy <winsock.h>, so <winsock2.h> cannot be
// included here and every entry point is fetched by name instead.
struct WinsockApi {
    HMODULE module = nullptr;
    int(__stdcall* startup)(unsigned short, void*) = nullptr;
    int(__stdcall* cleanup)(void) = nullptr;
    SOCKET(__stdcall* socket_)(int, int, int) = nullptr;
    int(__stdcall* bind_)(SOCKET, const struct sockaddr*, int) = nullptr;
    int(__stdcall* listen_)(SOCKET, int) = nullptr;
    SOCKET(__stdcall* accept_)(SOCKET, struct sockaddr*, int*) = nullptr;
    int(__stdcall* recv_)(SOCKET, char*, int, int) = nullptr;
    int(__stdcall* send_)(SOCKET, const char*, int, int) = nullptr;
    int(__stdcall* closesocket_)(SOCKET) = nullptr;
    int(__stdcall* getsockname_)(SOCKET, struct sockaddr*, int*) = nullptr;

    bool load() {
        if (module != nullptr) return true;
        module = ::LoadLibraryExW(L"ws2_32.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        if (module == nullptr) return false;
        startup = reinterpret_cast<int(__stdcall*)(unsigned short, void*)>(
            ::GetProcAddress(module, "WSAStartup"));
        cleanup = reinterpret_cast<int(__stdcall*)(void)>(
            ::GetProcAddress(module, "WSACleanup"));
        socket_ = reinterpret_cast<SOCKET(__stdcall*)(int, int, int)>(
            ::GetProcAddress(module, "socket"));
        bind_ = reinterpret_cast<int(__stdcall*)(SOCKET, const struct sockaddr*, int)>(
            ::GetProcAddress(module, "bind"));
        listen_ = reinterpret_cast<int(__stdcall*)(SOCKET, int)>(
            ::GetProcAddress(module, "listen"));
        accept_ = reinterpret_cast<SOCKET(__stdcall*)(SOCKET, struct sockaddr*, int*)>(
            ::GetProcAddress(module, "accept"));
        recv_ = reinterpret_cast<int(__stdcall*)(SOCKET, char*, int, int)>(
            ::GetProcAddress(module, "recv"));
        send_ = reinterpret_cast<int(__stdcall*)(SOCKET, const char*, int, int)>(
            ::GetProcAddress(module, "send"));
        closesocket_ = reinterpret_cast<int(__stdcall*)(SOCKET)>(
            ::GetProcAddress(module, "closesocket"));
        getsockname_ = reinterpret_cast<int(__stdcall*)(SOCKET, struct sockaddr*, int*)>(
            ::GetProcAddress(module, "getsockname"));
        return startup != nullptr && cleanup != nullptr && socket_ != nullptr &&
               bind_ != nullptr && listen_ != nullptr && accept_ != nullptr &&
               recv_ != nullptr && send_ != nullptr && closesocket_ != nullptr &&
               getsockname_ != nullptr;
    }
};

unsigned short ToBe16(unsigned short v) {
    return static_cast<unsigned short>(((v & 0x00FFu) << 8) | ((v & 0xFF00u) >> 8));
}
unsigned long ToBe32(unsigned long v) {
    return ((v & 0x000000FFul) << 24) | ((v & 0x0000FF00ul) << 8) |
           ((v & 0x00FF0000ul) >> 8) | ((v & 0xFF000000ul) >> 24);
}

// A single-purpose HTTP/1.1 listener on 127.0.0.1: accepts connections,
// records the raw request bytes, and answers with the queued response (FIFO).
class LoopbackHttpServer {
public:
    ~LoopbackHttpServer() { Stop(); }

    bool Start() {
        if (!api_.load()) return false;
        unsigned char wsa_data[512] = {};
        if (api_.startup(0x0202u, wsa_data) != 0) return false;
        started_ = true;
        listen_sock_ = api_.socket_(2 /*AF_INET*/, 1 /*SOCK_STREAM*/, 0);
        if (listen_sock_ == INVALID_SOCKET) {
            Stop();
            return false;
        }
        struct sockaddr_in addr;
        std::memset(&addr, 0, sizeof(addr));
        addr.sin_family = 2 /*AF_INET*/;
        addr.sin_port = 0;
        addr.sin_addr.s_addr = ToBe32(0x7F000001ul); // 127.0.0.1
        if (api_.bind_(listen_sock_, reinterpret_cast<const struct sockaddr*>(&addr),
                       sizeof(addr)) != 0) {
            Stop();
            return false;
        }
        if (api_.listen_(listen_sock_, 4) != 0) {
            Stop();
            return false;
        }
        int len = sizeof(addr);
        if (api_.getsockname_(listen_sock_, reinterpret_cast<struct sockaddr*>(&addr), &len) !=
            0) {
            Stop();
            return false;
        }
        port_ = ToBe16(static_cast<unsigned short>(addr.sin_port)); // network -> host order
        running_.store(true);
        thread_ = std::thread([this] { Serve(); });
        return true;
    }

    void Stop() {
        if (started_) {
            running_.store(false);
            if (listen_sock_ != INVALID_SOCKET) {
                api_.closesocket_(listen_sock_);
                listen_sock_ = INVALID_SOCKET;
            }
            if (thread_.joinable()) thread_.join();
            api_.cleanup();
            started_ = false;
        }
    }

    unsigned short port() const { return port_; }

    void QueueResponse(int status, const std::string& reason, const std::string& extra_headers,
                       const std::string& body) {
        std::lock_guard<std::mutex> lock(mu_);
        std::string raw = "HTTP/1.1 " + std::to_string(status) + " " + reason + "\r\n";
        raw += extra_headers;
        raw += "Content-Length: " + std::to_string(body.size()) + "\r\n";
        raw += "Content-Type: application/json\r\n";
        raw += "Connection: close\r\n\r\n";
        raw += body;
        responses_.push_back(raw);
    }

    std::size_t request_count() const {
        std::lock_guard<std::mutex> lock(mu_);
        return requests_.size();
    }

    std::string request(std::size_t index) const {
        std::lock_guard<std::mutex> lock(mu_);
        if (index >= requests_.size()) return std::string();
        return requests_[index];
    }

private:
    void Serve() {
        while (running_.load()) {
            SOCKET c = api_.accept_(listen_sock_, nullptr, nullptr);
            if (c == INVALID_SOCKET) break;
            std::string raw;
            char buf[1024];
            while (raw.find("\r\n\r\n") == std::string::npos && raw.size() < 65536u) {
                const int n = api_.recv_(c, buf, sizeof(buf), 0);
                if (n <= 0) break;
                raw.append(buf, static_cast<std::size_t>(n));
            }
            std::string response;
            {
                std::lock_guard<std::mutex> lock(mu_);
                requests_.push_back(raw);
                if (!responses_.empty()) {
                    response = responses_.front();
                    responses_.erase(responses_.begin());
                } else {
                    response =
                        "HTTP/1.1 500 Empty\r\nContent-Length: 0\r\nConnection: close\r\n\r\n";
                }
            }
            std::size_t sent = 0;
            while (sent < response.size()) {
                const int n = api_.send_(c, response.data() + sent,
                                         static_cast<int>(response.size() - sent), 0);
                if (n <= 0) break;
                sent += static_cast<std::size_t>(n);
            }
            api_.closesocket_(c);
        }
    }

    WinsockApi api_;
    bool started_ = false;
    SOCKET listen_sock_ = INVALID_SOCKET;
    unsigned short port_ = 0;
    std::atomic<bool> running_{false};
    std::thread thread_;
    mutable std::mutex mu_;
    std::vector<std::string> requests_;
    std::vector<std::string> responses_;
};

struct HttpGetResult {
    bool ok = false;
    unsigned long status = 0;
    std::string body;
};

// Test-side WinHTTP GET carrying the production header set. The redirect
// policy the production clients set (WINHTTP_OPTION_REDIRECT_POLICY_NEVER,
// google_translate.cpp / openai_compatible_client.cpp) is applied here too.
HttpGetResult LoopbackHttpGet(unsigned short port, const std::string& path_utf8,
                              const std::wstring& extra_headers, bool redirect_never) {
    HttpGetResult result;
    HINTERNET session = ::WinHttpOpen(L"EmebalaTest/261231", WINHTTP_ACCESS_TYPE_NO_PROXY,
                                      WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (session == nullptr) return result;
    ::WinHttpSetTimeouts(session, 5000, 5000, 5000, 5000);
    if (redirect_never) {
        DWORD policy = WINHTTP_OPTION_REDIRECT_POLICY_NEVER;
        ::WinHttpSetOption(session, WINHTTP_OPTION_REDIRECT_POLICY, &policy, sizeof(policy));
    }
    HINTERNET connect = ::WinHttpConnect(session, L"127.0.0.1", port, 0);
    if (connect == nullptr) {
        ::WinHttpCloseHandle(session);
        return result;
    }
    const std::wstring path = emebalachat::ToUtf16(path_utf8);
    HINTERNET request = ::WinHttpOpenRequest(connect, L"GET", path.c_str(), nullptr,
                                             WINHTTP_NO_REFERER,
                                             WINHTTP_DEFAULT_ACCEPT_TYPES, 0);
    bool ok = false;
    if (request != nullptr) {
        const BOOL sent = ::WinHttpSendRequest(
            request, extra_headers.empty() ? WINHTTP_NO_ADDITIONAL_HEADERS
                                           : const_cast<LPWSTR>(extra_headers.c_str()),
            extra_headers.empty() ? 0 : static_cast<DWORD>(extra_headers.size()),
            WINHTTP_NO_REQUEST_DATA, 0, 0, 0);
        if (sent && ::WinHttpReceiveResponse(request, nullptr)) {
            DWORD status = 0;
            DWORD status_size = sizeof(status);
            if (::WinHttpQueryHeaders(request,
                                      WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                                      WINHTTP_HEADER_NAME_BY_INDEX, &status, &status_size,
                                      WINHTTP_NO_HEADER_INDEX)) {
                result.status = status;
                ok = true;
            }
            for (;;) {
                DWORD avail = 0;
                if (!::WinHttpQueryDataAvailable(request, &avail) || avail == 0) break;
                std::string chunk(avail, '\0');
                DWORD read = 0;
                if (!::WinHttpReadData(request, &chunk[0], avail, &read) || read == 0) break;
                result.body.append(chunk.data(), read);
            }
        }
        ::WinHttpCloseHandle(request);
    }
    ::WinHttpCloseHandle(connect);
    ::WinHttpCloseHandle(session);
    result.ok = ok;
    return result;
}

void CheckFix041LoopbackTransport() {
    LoopbackHttpServer server;
    if (!server.Start()) {
        std::cout << "[SKIP] FIX-041: the loopback listener could not bind in this session."
                  << std::endl;
        return;
    }
    TEST_CHECK(server.port() != 0, "FIX-041: the loopback listener bound an ephemeral port");

    // ---- request-line / path assembly through the production pure helpers ----
    const std::string sl = emebalachat::GoogleTranslate::MapLanguageCode("KO");
    const std::string tl = emebalachat::GoogleTranslate::MapLanguageCode("EN");
    const std::string q_utf8 = "\xEC\x95\x88\xEB\x85\x95 \xEC\x84\xB8\xEC\x83\x81"; // 안녕 세상
    const std::string encoded_q = emebalachat::GoogleTranslate::UrlEncode(q_utf8);
    TEST_CHECK(sl == "ko" && tl == "en",
               "FIX-041: MapLanguageCode maps KO/EN to the Google codes ko/en");
    TEST_CHECK(encoded_q == "%EC%95%88%EB%85%95%20%EC%84%B8%EC%83%81",
               "FIX-041: UrlEncode percent-encodes the UTF-8 bytes and the space");
    // The production request-line shape (google_translate.cpp TranslateChunkUtf8
    // path_a); the pin below holds that literal in place.
    const std::string path = "/translate_a/t?client=dict-chrome-ex&sl=" + sl + "&tl=" + tl +
                             "&q=" + encoded_q;
    std::string gsrc;
    TEST_CHECK(ReadRepoSrc(L"src\\google_translate.cpp", gsrc) &&
                   gsrc.find("\"/translate_a/t?client=dict-chrome-ex&sl=\" + sl + \"&tl=\" + tl + "
                             "\"&q=\" + encoded_q") != std::string::npos,
               "FIX-041: the production dict-chrome-ex path is assembled exactly as the "
               "harness assembles it");

    const std::wstring headers = emebalachat::GoogleTranslate::ChromeAdditionalHeaders();
    TEST_CHECK(headers == L"Accept: */*\r\nAccept-Language: en-US,en;q=0.9\r\n",
               "FIX-041: the production Chrome header set is the two-line CRLF block");

    // ---- 1) non-200: the 429 body is captured verbatim ----
    server.QueueResponse(429, "Too Many Requests", "", "{\"error\":\"rate-limited\"}");
    const HttpGetResult throttled = LoopbackHttpGet(server.port(), path, headers, true);
    TEST_CHECK(throttled.ok && throttled.status == 429,
               "FIX-041: the real WinHTTP GET reaches the loopback listener and reads 429");
    TEST_CHECK(throttled.body == "{\"error\":\"rate-limited\"}",
               "FIX-041: the non-200 error body is captured verbatim over the loopback socket");
    TEST_CHECK(emebalachat::classify_google_status(
                   static_cast<unsigned int>(throttled.status)) ==
                   emebalachat::GoogleHttpStatusClass::Throttled,
               "FIX-041: the captured 429 classifies as Throttled (the FIX-034 fallback gate)");

    TEST_CHECK(server.request_count() == 1,
               "FIX-041: the listener saw exactly one request for the 429 exchange");
    const std::string raw = server.request(0);
    std::cout << "[NOTE] FIX-041 loopback request bytes (" << raw.size() << "): "
              << raw.substr(0, raw.find("\r\n\r\n")) << std::endl;
    TEST_CHECK(raw.compare(0, 4, "GET ") == 0 &&
                   raw.find("GET " + path + " HTTP/1.1\r\n") == 0,
               "FIX-041: the request line carries the assembled path byte-for-byte");
    TEST_CHECK(raw.find("\r\nHost: 127.0.0.1:" + std::to_string(server.port()) + "\r\n") !=
                   std::string::npos,
               "FIX-041: the Host header names the loopback authority and port");
    TEST_CHECK(raw.find("\r\nAccept: */*\r\n") != std::string::npos &&
                   raw.find("\r\nAccept-Language: en-US,en;q=0.9\r\n") != std::string::npos,
               "FIX-041: the production Chrome headers reach the wire unchanged");
    TEST_CHECK(raw.find("Accept-Encoding") == std::string::npos,
               "FIX-041: no Accept-Encoding is claimed (WinHTTP does not decompress here)");

    // ---- 2) 3xx closure: redirect policy NEVER returns the 302 to the caller
    // and the listener never receives a follow-up request ----
    server.QueueResponse(302, "Found",
                         "Location: http://127.0.0.1:" + std::to_string(server.port()) +
                             "/elsewhere\r\n",
                         "");
    const HttpGetResult redirect = LoopbackHttpGet(server.port(), path, headers, true);
    TEST_CHECK(redirect.ok && redirect.status == 302,
               "FIX-041: a 302 comes back to the caller under REDIRECT_POLICY_NEVER");
    TEST_CHECK(server.request_count() == 2,
               "FIX-041: the redirect target is never requested (3xx closure, one exchange)");

    server.Stop();
}

// ------------------------------------------------------------------ FIX-033 --

void CheckFix033SettingsRowWiring() {
    std::string cpp;
    TEST_CHECK(ReadRepoSrc(L"src\\ui\\openai_settings_window.cpp", cpp),
               "FIX-033 row: openai_settings_window.cpp is readable");
    TEST_CHECK(cpp.find("bool OpenAiHttpOriginOffLocalMachine(std::string_view base_url) {") !=
                   std::string::npos,
               "FIX-033 row: the off-local plaintext-http predicate exists");
    TEST_CHECK(cpp.find("OpenAiHttpConsentRefusalReason(base_url)[0] != '\\0'") !=
                   std::string::npos,
               "FIX-033 row: the predicate consults OpenAiHttpConsentRefusalReason");
    TEST_CHECK(cpp.find("ClassifyOpenAiBaseUrl(base_url) == OpenAiUrlSecurity::Http &&") !=
                   std::string::npos,
               "FIX-033 row: the predicate only applies to http bases");
    TEST_CHECK(CountOf(cpp, "OpenAiHttpOriginOffLocalMachine(") >= 4,
               "FIX-033 row: the live URL row, the consent gate and the fetch caption all "
               "consult the one predicate");
    TEST_CHECK(cpp.find("I18n::Get(OpenAiHttpOriginOffLocalMachine(ToUtf8(url))") !=
                       std::string::npos &&
                   cpp.find("? StringId::OpenAiInvalidBaseUrl") != std::string::npos,
               "FIX-033 row: a refused http origin shows the existing invalid-URL caption on "
               "the live status row (no new StringId)");
    // The consent gate refuses before the warning prompt is raised.
    const std::size_t gate_at = cpp.find("bool ResolveHttpConsent(HWND dlg, OpenAiDialogState* "
                                         "st, const std::string& base_url) {");
    const std::size_t gate_refuse = cpp.find("if (OpenAiHttpOriginOffLocalMachine(base_url)) {", gate_at);
    const std::size_t gate_prompt = cpp.find("::MessageBoxW(dlg, I18n::Get(StringId::OpenAiHttpWarningBody).c_str(),", gate_at);
    TEST_CHECK(gate_at != std::string::npos && gate_refuse != std::string::npos &&
                   gate_prompt != std::string::npos && gate_refuse < gate_prompt,
               "FIX-033 row: ResolveHttpConsent refuses an off-local http origin before the "
               "consent question (no YES can be collected for an origin the client refuses)");
    const std::size_t refuse_body = cpp.find("return false;\n    }", gate_refuse);
    TEST_CHECK(refuse_body != std::string::npos && refuse_body < gate_prompt,
               "FIX-033 row: the refusal returns false so the caller aborts the save/fetch");
    // The refusal caption the gate writes is the same existing StringId.
    const std::size_t gate_status = cpp.find("SetOpenAiStatus(dlg, I18n::Get(StringId::OpenAiInvalidBaseUrl));", gate_refuse);
    TEST_CHECK(gate_status != std::string::npos && gate_status < gate_prompt,
               "FIX-033 row: the gate reports the refusal on the same status row");

    // Predicate matrix through the shared pure functions the dialog calls.
    struct Row {
        const char* base_url;
        bool off_local;
    };
    const Row rows[] = {
        {"http://127.0.0.1:8080/v1", false},
        {"http://localhost:11434/v1", false},
        {"http://[::1]:8080/v1", false},
        {"http://192.168.1.20:8080/v1", true},
        {"http://example.com/v1", true},
        {"https://api.openai.com/v1", false},
        {"not a url", false},
    };
    for (const Row& row : rows) {
        const bool expected =
            ClassifyOpenAiBaseUrl(row.base_url) == OpenAiUrlSecurity::Http &&
            OpenAiHttpConsentRefusalReason(row.base_url)[0] != '\0';
        TEST_CHECK(expected == row.off_local,
                   std::string("FIX-033 row: the dialog predicate classifies ") + row.base_url +
                       (row.off_local ? " as off-local http (refused)" : " as allowed"));
    }
    TEST_CHECK(OpenAiHttpConsentRefusalReason("127.0.0.1:8080")[0] == '\0' &&
                   OpenAiHttpConsentRefusalReason("192.168.1.20:8080")[0] != '\0',
               "FIX-033 row: the refusal reason token distinguishes loopback from LAN");
}

} // namespace phase2_ui_test

void Test261231Phase2Ui() {
    std::cout << "[RUN] Testing 261231_P2 UI fixes (FIX-061/062/063 + FIX-041 + FIX-033 row)..."
              << std::endl;
    const int failures_before = g_failed_count;

    phase2_ui_test::CheckFix062DeadLocalRemoved();
    phase2_ui_test::CheckFix061BeginBufferRestore();
    phase2_ui_test::CheckFix063GoldenFrames();
    phase2_ui_test::CheckFix041LoopbackTransport();
    phase2_ui_test::CheckFix033SettingsRowWiring();

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] 261231_P2 UI fixes suite passed." << std::endl;
    } else {
        std::cout << "[FAIL] 261231_P2 UI fixes suite: " << (g_failed_count - failures_before)
                  << " check(s) failed." << std::endl;
    }
}
