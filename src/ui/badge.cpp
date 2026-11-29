#include "badge.hpp"
#include "diag_logger.hpp"
#include "asset_loader.hpp"
#include "../i18n.hpp"
#include "../unicode_utils.hpp"
#include "../bidi_utils.hpp"   // 261128_0001: DirectionForLocale gate for label tracking
#include "dpi.hpp"
#include "../translation_progress.hpp"  // 261121_0002 (T4): ShowChunkProgress gate
#include "theme.hpp"

#include <cmath>
#include <vector>

#include <dwrite_1.h>  // v0.10.4 design sweep: IDWriteTextLayout1 tracking

#pragma comment(lib, "d2d1.lib")
#pragma comment(lib, "dwrite.lib")

namespace emebalachat {

namespace {
const wchar_t kWindowClassName[] = L"Emebalachat_FloatingBadgeClass";

// 261121_0002 (T4 badge progress): find/replace-all primitive for the badge
// label tokens, modeled on MdReplace in model_download_dialog.cpp; kept as a
// private badge copy per the unit boundary — model_download_dialog.cpp is not
// touched.
void BadgeReplaceAll(std::wstring& text, std::wstring_view token, const std::wstring& value) {
    std::size_t pos = 0;
    while ((pos = text.find(token, pos)) != std::wstring::npos) {
        text.replace(pos, token.size(), value);
        pos += value.size();
    }
}

} // namespace

// {c}/{t} fill for the localized cloud-tick label (BadgeTranslatingProgress).
// 261122_0001 A4 (F9): exported through badge.hpp so the unit suite pins the
// replacement itself (a {c}/{t} swap used to be uncaught: only the arm
// precedence and the per-locale token presence were pinned). The body below is
// the SAME code the Translating arm calls, so Render() output is unchanged.
std::wstring BadgeFillProgressTokens(std::wstring text, std::size_t index, std::size_t total) {
    BadgeReplaceAll(text, L"{c}", std::to_wstring(index));
    BadgeReplaceAll(text, L"{t}", std::to_wstring(total));
    return text;
}

FloatingBadge::FloatingBadge() = default;

FloatingBadge::~FloatingBadge() {
    Destroy();
}

bool FloatingBadge::Create(HINSTANCE hInstance, std::wstring_view src_code, std::wstring_view tgt_code, int initial_x, int initial_y) {
    hInstance_ = hInstance;
    // REQ-052 P3: capture the single-click delay once at init so the pause
    // toggle always outlives the OS double-click window (GetDoubleClickTime,
    // default 500ms) instead of the old fixed 220ms that raced ahead of a
    // slow double-click.
    single_click_delay_ms_ = ::GetDoubleClickTime();
    {
        std::lock_guard<std::mutex> lock(data_mutex_);
        src_code_ = src_code;
        tgt_code_ = tgt_code;
    }

    // Register window class
    WNDCLASSEXW wc = {};
    wc.cbSize = sizeof(WNDCLASSEXW);
    wc.style = CS_HREDRAW | CS_VREDRAW | CS_DBLCLKS;
    wc.lpfnWndProc = FloatingBadge::WndProc;
    wc.hInstance = hInstance_;
    wc.hCursor = ::LoadCursorW(nullptr, MAKEINTRESOURCEW(32512));
    wc.lpszClassName = kWindowClassName;
    ::RegisterClassExW(&wc);

    current_width_ = kDefaultWidth;
    int posX = 0;
    int posY = 0;

    // REQ-R15 (audit §5 latent item 3): the badge is sized in DIPs by Render()
    // (DirectWrite metrics are DPI-independent), but the window, the DIB and
    // UpdateLayeredWindow must live in PHYSICAL pixels of the monitor it sits
    // on. The persisted position and the LL-hook coordinates are physical, so
    // all comparisons below convert the DIP extents via the target DPI.
    if (initial_x >= 0 && initial_y >= 0) {
        posX = initial_x;
        posY = initial_y;
        // Multi-monitor aware bounds clamping: find the nearest active monitor
        POINT pt = { posX, posY };
        dpi_ = emebalachat::ui::MonitorDpiAtPoint(pt);
        HMONITOR hMon = ::MonitorFromPoint(pt, MONITOR_DEFAULTTONEAREST);
        MONITORINFO mi = {};
        mi.cbSize = sizeof(MONITORINFO);
        const int pw = PhysW();
        const int ph = PhysH();
        if (::GetMonitorInfoW(hMon, &mi)) {
            const POINT clamped = emebalachat::ui::ClampWindowOrigin(posX, posY, pw, ph, 0, mi.rcWork);
            posX = clamped.x;
            posY = clamped.y;
        }
    } else {
        RECT workArea = {};
        ::SystemParametersInfoW(SPI_GETWORKAREA, 0, &workArea, 0);
        dpi_ = emebalachat::ui::MonitorDpiAtPoint(POINT{ workArea.left + 1, workArea.top + 1 });
        // Initial default position: bottom right of primary monitor, above taskbar
        posX = workArea.right - PhysW() - 30;
        posY = workArea.bottom - PhysH() - 30;
    }

    // Create layered, topmost, toolwindow (no taskbar button)
    hwnd_ = ::CreateWindowExW(
        WS_EX_LAYERED | WS_EX_TOPMOST | WS_EX_TOOLWINDOW,
        kWindowClassName,
        L"Emebala Chat Badge",
        WS_POPUP,
        posX, posY, PhysW(), PhysH(),
        nullptr, nullptr, hInstance_, this
    );

    if (!hwnd_) {
        return false;
    }

    // Initialize Direct2D & DirectWrite (REQ-R15: the DIB + render-target
    // binding happens once, after the target exists, below - ReallocateBuffer
    // both allocates the physical-pixel buffer and binds + DPI-sets the target)
    if (FAILED(::D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, &d2d_factory_))) {
        return false;
    }

    // REF-3.6: target creation + lifetime owned by renderer_; dc_render_target_
    // stays a non-owning alias so the render code below is untouched.
    if (!renderer_.CreateTarget(d2d_factory_, &dc_render_target_)) {
        return false;
    }

    // REQ-R15: render-target DPI maps the DIP-authored layout onto the
    // physical-pixel buffer (crisp text at 125%/150%/200%); ReallocateBuffer
    // above ran before the target existed, so rebind + set DPI now.
    ReallocateBuffer(PhysW(), PhysH());

    if (FAILED(::DWriteCreateFactory(
        DWRITE_FACTORY_TYPE_SHARED,
        __uuidof(IDWriteFactory),
        reinterpret_cast<IUnknown**>(&dwrite_factory_)
    ))) {
        return false;
    }

    // Prefer Segoe UI Variable Text (Windows 11 Fluent font), fallback to Segoe UI
    const wchar_t* fontName = L"Segoe UI Variable Text";
    IDWriteFontCollection* sysFonts = nullptr;
    if (SUCCEEDED(dwrite_factory_->GetSystemFontCollection(&sysFonts)) && sysFonts) {
        UINT32 index = 0;
        BOOL exists = FALSE;
        if (FAILED(sysFonts->FindFamilyName(fontName, &index, &exists)) || !exists) {
            fontName = L"Segoe UI";
        }
        sysFonts->Release();
    }

    dwrite_factory_->CreateTextFormat(
        fontName,
        nullptr,
        DWRITE_FONT_WEIGHT_SEMI_BOLD,
        DWRITE_FONT_STYLE_NORMAL,
        DWRITE_FONT_STRETCH_NORMAL,
        12.5f,
        L"",
        &text_format_
    );

    if (text_format_) {
        text_format_->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        text_format_->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
        text_format_->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);
    }

    dwrite_factory_->CreateTextFormat(
        L"Consolas",
        nullptr,
        DWRITE_FONT_WEIGHT_SEMI_BOLD,
        DWRITE_FONT_STYLE_NORMAL,
        DWRITE_FONT_STRETCH_NORMAL,
        12.0f,
        L"",
        &code_format_
    );

    if (code_format_) {
        code_format_->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        code_format_->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
        code_format_->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);
    }

    LoadLogoBitmap();

    // Initial render and show
    Render();
    ::ShowWindow(hwnd_, SW_SHOWNOACTIVATE);
    ResetIdleTimer();

    return true;
}

void FloatingBadge::Destroy() {
    if (hwnd_) {
        ::KillTimer(hwnd_, kTimerIdle);
        ::KillTimer(hwnd_, kTimerSingleClick);
        ::KillTimer(hwnd_, kTimerDisplayChange);
        ::SetWindowLongPtrW(hwnd_, GWLP_USERDATA, 0);
        ::DestroyWindow(hwnd_);
        hwnd_ = nullptr;
    }

    if (logo_bitmap_) { logo_bitmap_->Release(); logo_bitmap_ = nullptr; }
    if (text_format_) { text_format_->Release(); text_format_ = nullptr; }
    if (code_format_) { code_format_->Release(); code_format_ = nullptr; }
    if (dwrite_factory_) { dwrite_factory_->Release(); dwrite_factory_ = nullptr; }
    renderer_.ReleaseTarget(&dc_render_target_);
    if (d2d_factory_) { d2d_factory_->Release(); d2d_factory_ = nullptr; }

    renderer_.FreeBuffer();
}

void FloatingBadge::SetStatus(BadgeStatus status) {
    if (!hwnd_) return;
    // 260905 diagnostics: badge pill state transitions (recorded BEFORE the
    // marshal decision so the log shows both the request and its routing).
    DIAG_LOG("UI", "badge_status -> %s",
             status == BadgeStatus::Active      ? "Active"
             : status == BadgeStatus::Disabled  ? "Disabled"
             : status == BadgeStatus::Translating ? "Translating"
                                                 : "Unknown");
    DWORD winThreadId = ::GetWindowThreadProcessId(hwnd_, nullptr);
    if (::GetCurrentThreadId() == winThreadId) {
        {
            std::lock_guard<std::mutex> lock(data_mutex_);
            status_ = status;
            current_alpha_ = kFullAlpha;
        }
        Render();
        ResetIdleTimer();
    } else {
        ::PostMessageW(hwnd_, WM_BADGE_SET_STATUS, static_cast<WPARAM>(status), 0);
    }
}

// 261121_0002 (T4 badge progress): worker-thread progress ticks, marshaled
// with the same PostMessage discipline as SetStatus above. Both numbers ride
// in one wParam (MAKELONG(index, total)); a (0,0) payload clears the numbers
// so the label falls back to plain "Translating". The 1200-unit chunk cap
// makes 16-bit fields effectively unbounded, but they are clamped anyway so a
// wrapped count can never display as a smaller plausible number.
void FloatingBadge::SetProgress(std::size_t index, std::size_t total) {
    if (!hwnd_) return;
    const auto clamp16 = [](std::size_t v) -> WORD {
        return static_cast<WORD>((std::min)(v, static_cast<std::size_t>(0xFFFF)));
    };
    const WPARAM payload = static_cast<WPARAM>(MAKELONG(clamp16(index), clamp16(total)));
    DWORD winThreadId = ::GetWindowThreadProcessId(hwnd_, nullptr);
    if (::GetCurrentThreadId() == winThreadId) {
        {
            std::lock_guard<std::mutex> lock(data_mutex_);
            progress_index_ = static_cast<std::size_t>(LOWORD(payload));
            progress_total_ = static_cast<std::size_t>(HIWORD(payload));
        }
        Render();
        ResetIdleTimer(); // progress must never fade
    } else {
        ::PostMessageW(hwnd_, WM_BADGE_SET_PROGRESS, payload, 0);
    }
}

// 261121_0002 (T4 badge progress): cancel feedback flag ("Cancelling…"),
// marshaled on its own message so it can never corrupt a (index,total)
// payload.
void FloatingBadge::SetCancellingThreadSafe(bool cancelling) {
    if (!hwnd_) return;
    DWORD winThreadId = ::GetWindowThreadProcessId(hwnd_, nullptr);
    if (::GetCurrentThreadId() == winThreadId) {
        {
            std::lock_guard<std::mutex> lock(data_mutex_);
            // 261121_0002 (R3-4): the SAME guard as the posted handler below.
            // This fast path is the GUI click path (RequestCancelTranslation -
            // main.cpp), so its set-true can only be legitimate while the
            // badge sits in the Translating arm; a set-true observed under any
            // other status is a stale straggler (the task ended between
            // IsBusy() and here) and is dropped. The clear always applies, so
            // the flag can never stick.
            if (!cancelling || status_ == BadgeStatus::Translating) {
                cancelling_ = cancelling;
            }
        }
        Render();
        ResetIdleTimer(); // the cancelling label must never fade either
    } else {
        ::PostMessageW(hwnd_, WM_BADGE_SET_CANCELLING, cancelling ? 1 : 0, 0);
    }
}

void FloatingBadge::SetLanguages(std::wstring_view src_code, std::wstring_view tgt_code) {
    if (!hwnd_) return;
    // 260905 diagnostics: language label change (old→new visible across
    // successive lines; wstrings here are short ASCII-ish codes).
    DIAG_LOG("UI", "badge_langs \"%s\" -> \"%s\"", ToUtf8(src_code).c_str(), ToUtf8(tgt_code).c_str());
    DWORD winThreadId = ::GetWindowThreadProcessId(hwnd_, nullptr);
    {
        std::lock_guard<std::mutex> lock(data_mutex_);
        src_code_ = src_code;
        tgt_code_ = tgt_code;
    }
    if (::GetCurrentThreadId() == winThreadId) {
        Render();
    } else {
        ::PostMessageW(hwnd_, WM_BADGE_SET_LANGS, 0, 0);
    }
}

void FloatingBadge::SetVisible(bool visible) {
    visible_ = visible;
    if (hwnd_) {
        ::ShowWindow(hwnd_, visible ? SW_SHOWNOACTIVATE : SW_HIDE);
        if (visible) {
            // 261029_0001 U-I (R1-21): re-showing is the user's recovery gesture
            // after "the badge disappeared" (tray double-click / tray toggle),
            // and the env-robustness report notes that this gesture used to show
            // the pill wherever it was left. If the topology changed while the
            // badge was hidden - or the OS broadcast never reached this window -
            // pull it back onto a live monitor BEFORE drawing, so the recovery
            // gesture cannot present an off-screen pill. No-op when the current
            // position is already inside a monitor (the common case).
            ReclampToVisibleMonitors();
            Render();
            ResetIdleTimer();
        }
    }
}

bool FloatingBadge::IsVisible() const {
    return visible_;
}

void FloatingBadge::SetPosition(int x, int y) {
    if (hwnd_) {
        ::SetWindowPos(hwnd_, HWND_TOPMOST, x, y, PhysW(), PhysH(), SWP_NOACTIVATE | SWP_NOSIZE);
    }
}

// 261029_0001 U-I (R1-21, env research F4): undocking a laptop or unplugging
// the display that hosted the badge left this layered window at absolute
// coordinates on a monitor that no longer exists, so the pill vanished until
// the app restarted - Create() and the drag path were the only clamps. This
// re-runs that exact policy against the CURRENT monitor union: pick the nearest
// live monitor from the enumerated work areas, refresh that monitor's DPI
// (physical extents depend on it), then ClampWindowOrigin - one clamp
// implementation shared with Create/drag, no second copy of the edge math.
//
// The persisted badge_x/badge_y are deliberately NOT rewritten: they are the
// user's intent (restored on the next launch, when the display may be back),
// and main.cpp's position callback is the only writer that persists - drag is
// the only gesture the design ever re-persisted.
void FloatingBadge::ReclampToVisibleMonitors() {
    if (!hwnd_) {
        return;
    }
    if (is_dragging_) {
        // The drag path owns the position and re-clamps per WM_MOUSEMOVE
        // against the monitor under the cursor; moving the window underneath
        // the pointer mid-gesture would fight it.
        return;
    }

    size_t primary_index = emebalachat::ui::kNoWorkArea;
    const std::vector<RECT> work_areas = emebalachat::ui::MonitorWorkAreas(&primary_index);
    if (work_areas.empty()) {
        // Headless / RDP console session: no monitor exists to clamp into.
        // Skipping is the documented degradation - inventing an origin would be
        // worse than leaving the window where the OS put it.
        DIAG_F("BADGE/Reclamp/003: no monitor enumerated; display-change re-clamp skipped\n");
        return;
    }

    RECT rc = {};
    if (!::GetWindowRect(hwnd_, &rc)) {
        return;
    }
    const int old_x = rc.left;
    const int old_y = rc.top;

    const size_t index = emebalachat::ui::NearestWorkAreaIndex(
        old_x, old_y, work_areas.data(), work_areas.size(), primary_index);
    if (index == emebalachat::ui::kNoWorkArea) {
        return;
    }
    const RECT& work = work_areas[index];

    // Refresh the DPI BEFORE measuring PhysW/PhysH: an undocked 150% laptop
    // panel and a 100% external monitor give different physical extents, and
    // clamping with the stale scale would leave the pill over the new edge.
    // The 1x1 clamp turns the chosen work rect into a point inside itself, so
    // MonitorDpiAtPoint cannot fall back to a neighbouring display.
    const POINT probe = emebalachat::ui::ClampWindowOrigin(old_x, old_y, 1, 1, 0, work);
    const UINT target_dpi = emebalachat::ui::MonitorDpiAtPoint(probe);

    bool resized = false;
    if (target_dpi != dpi_) {
        dpi_ = target_dpi;
        ReallocateBuffer(PhysW(), PhysH());
        resized = true;
    }

    const POINT clamped = emebalachat::ui::ClampWindowOrigin(
        old_x, old_y, PhysW(), PhysH(), 0, work);

    if (clamped.x == old_x && clamped.y == old_y && !resized) {
        return; // already on a live monitor at the right scale: no jitter
    }

    DIAG_F("BADGE/Reclamp/001: display change; badge %d,%d -> %d,%d (monitor %llu/%llu, dpi %u)\n",
           old_x, old_y, clamped.x, clamped.y,
           static_cast<unsigned long long>(index),
           static_cast<unsigned long long>(work_areas.size()), target_dpi);

    // Size is only re-applied when the DPI change reallocated the DIB at a new
    // physical extent; SWP_NOSIZE otherwise (same contract as the drag path).
    ::SetWindowPos(hwnd_, nullptr, clamped.x, clamped.y, PhysW(), PhysH(),
                   SWP_NOZORDER | SWP_NOACTIVATE | (resized ? 0 : SWP_NOSIZE));
    if (resized) {
        // ReallocateBuffer destroyed the DIB, so its contents must be redrawn;
        // Render() terminates in UpdateAlpha(), i.e. the re-blit happens inside
        // this call (mirrors the WM_DPICHANGED house pattern below).
        Render();
    }
}

// REQ-R15: physical window size helpers. current_width_/kHeight stay DIP;
// 261128_0001: the layered window carries the pill plus the 8 DIP shadow halo
// on every side, so both physical extents add 2*kShadowPadDip to the DIP value.
// R1-04 (261128_0001 fix round 1): the width axis used to add the halo TWICE
// — once in needed_width and once here — so the window came out 16 DIP
// wider than the pill needed and the card sat 8 DIP off-center with an
// 8-vs-24-DIP asymmetric halo. current_width_ now IS the window DIP width
// (pill + 2*kShadowPadDip, reserved once in needed_width), so PhysW only
// scales it; the height axis never double-counted (kHeight is the UNPADDED
// pill height and PhysH adds the halo exactly once) and stays unchanged.
int FloatingBadge::PhysW() const {
    return emebalachat::ui::ScaleDipsToPixels(current_width_, dpi_);
}

int FloatingBadge::PhysH() const {
    return emebalachat::ui::ScaleDipsToPixels(kHeight + 2 * kShadowPadDip, dpi_);
}

void FloatingBadge::RebindRenderTarget() {
    renderer_.Rebind(PhysW(), PhysH(), dpi_, /*set_dpi=*/false);
}

void FloatingBadge::SetClickCallback(ActionCallback cb) {
    click_callback_ = std::move(cb);
}

void FloatingBadge::SetDoubleClickCallback(ActionCallback cb) {
    double_click_callback_ = std::move(cb);
}

void FloatingBadge::SetRightClickCallback(ActionCallback cb) {
    right_click_callback_ = std::move(cb);
}

void FloatingBadge::SetPositionCallback(PositionCallback cb) {
    position_callback_ = std::move(cb);
}

// ---------------------------------------------------------------------------
// V10F (261122_0002 P3-C2, UX-3 Option A): 3-zone badge interaction.
// ---------------------------------------------------------------------------

void FloatingBadge::SetZoneLanguageClickCallback(ZoneClickCallback cb) {
    zone_click_callback_ = std::move(cb);
}

void FloatingBadge::SetSwapRequestCallback(ActionCallback cb) {
    swap_request_callback_ = std::move(cb);
}

void FloatingBadge::SetTagClickCallback(ActionCallback cb) {
    tag_click_callback_ = std::move(cb);
}

// Right mini-tag content. The value is stored under data_mutex_ BEFORE the
// thread check (the SetLanguages discipline) and the cross-thread branch only
// posts a re-render, so a reordered WM_BADGE_SET_TAG can never roll the chip
// back to an older tag. Truncated to kMaxEngineTagChars so the chip stays a
// tag instead of growing into a second label.
void FloatingBadge::SetEngineTag(const wchar_t* tag) {
    std::wstring value;
    if (tag != nullptr) {
        value.assign(tag);
    }
    if (value.size() > kMaxEngineTagChars) {
        value.resize(kMaxEngineTagChars);
    }
    DIAG_LOG("UI", "badge_engine_tag len=%d", static_cast<int>(value.size()));
    bool changed = false;
    {
        std::lock_guard<std::mutex> lock(data_mutex_);
        changed = (engine_tag_ != value);
        engine_tag_ = std::move(value);
    }
    if (!hwnd_ || !changed) {
        return;
    }
    DWORD winThreadId = ::GetWindowThreadProcessId(hwnd_, nullptr);
    if (::GetCurrentThreadId() == winThreadId) {
        Render();
    } else {
        ::PostMessageW(hwnd_, WM_BADGE_SET_TAG, 0, 0);
    }
}

void FloatingBadge::SetAutoSendIndicator(bool on) {
    DIAG_LOG("UI", "badge_autosend %d", on ? 1 : 0);
    bool changed = false;
    {
        std::lock_guard<std::mutex> lock(data_mutex_);
        changed = (auto_send_indicator_ != on);
        auto_send_indicator_ = on;
    }
    if (!hwnd_ || !changed) {
        return;
    }
    DWORD winThreadId = ::GetWindowThreadProcessId(hwnd_, nullptr);
    if (::GetCurrentThreadId() == winThreadId) {
        Render();
    } else {
        ::PostMessageW(hwnd_, WM_BADGE_SET_AUTOSEND, on ? 1 : 0, 0);
    }
}

BadgeZoneLayout FloatingBadge::GetZoneLayout() const {
    std::lock_guard<std::mutex> lock(data_mutex_);
    return zone_layout_;
}

// Physical-pixel client x -> the DIP zone planner. WndProc uses it for the
// press zone, the hover wash and WM_SETCURSOR; the same function is exposed so
// a caller's zone tooltips cannot drift from the real hit boxes.
// R1-04/R1-05: the last Render() pass's committed geometry snapshot. A badge
// that never rendered reports window_dip_width == 0, so a pin cannot pass
// vacuously on default-constructed zeros.
BadgeGeometry FloatingBadge::GetGeometry() const {
    std::lock_guard<std::mutex> lock(data_mutex_);
    return geometry_;
}

BadgeZone FloatingBadge::HitTestZone(int client_x) const {
    BadgeZoneLayout layout;
    {
        std::lock_guard<std::mutex> lock(data_mutex_);
        layout = zone_layout_;
    }
    const int x_dip = emebalachat::ui::ScalePixelsToDips(client_x, dpi_);
    return BadgeZoneForPoint(x_dip, current_width_, layout);
}

// Exactly ONE executor per arrow click: the dedicated swap callback wins over
// the generic zone callback, so a main.cpp that wires both cannot swap twice.
void FloatingBadge::DispatchZoneClick(BadgeZone zone) {
    switch (zone) {
        case BadgeZone::Source:
        case BadgeZone::Target:
            if (zone_click_callback_) {
                zone_click_callback_(BadgeZoneLanguageIndex(zone));
            }
            break;
        case BadgeZone::Swap:
            if (swap_request_callback_) {
                swap_request_callback_();
            } else if (zone_click_callback_) {
                zone_click_callback_(BadgeZoneLanguageIndex(BadgeZone::Swap));
            }
            break;
        case BadgeZone::Tag:
            if (tag_click_callback_) {
                tag_click_callback_();
            }
            break;
        case BadgeZone::Medallion:
        case BadgeZone::None:
        default:
            // Legacy whole-pill behaviour: the medallion (and anything the
            // planner could not attribute) is the pause/cancel toggle.
            if (click_callback_) {
                click_callback_();
            }
            break;
    }
}

void FloatingBadge::ResetIdleTimer() {
    if (hwnd_) {
        ::KillTimer(hwnd_, kTimerIdle);
        ::SetTimer(hwnd_, kTimerIdle, kIdleTimeoutMs, nullptr);
    }
}

// REF-3.6: DIB (re)creation + SetDpi/BindDC tail owned by the shared
// renderer (REQ-R15: DPI tracks the monitor on every reallocation - initial
// create and cross-DPI drags both land here).
void FloatingBadge::ReallocateBuffer(int width, int height) {
    renderer_.ReallocateBuffer(width, height, dpi_);
}

void FloatingBadge::LoadLogoBitmap() {
    if (!dc_render_target_) return;
    if (logo_bitmap_) {
        logo_bitmap_->Release();
        logo_bitmap_ = nullptr;
    }

    std::wstring iconPath = FindAppIconPath();
    if (iconPath.empty()) {
        iconPath = FindLogoPath();
    }
    if (!iconPath.empty()) {
        LoadWicBitmap(dc_render_target_, iconPath, &logo_bitmap_);
    }
}

void FloatingBadge::UpdateAlpha(BYTE alpha) {
    current_alpha_ = alpha;
    // REQ-R15: blit at the physical buffer size; renderer_ performs the
    // GetWindowRect-based ptDst + GetDC(nullptr) ULW sequence identical to the
    // previous inline code.
    renderer_.Present(hwnd_, PhysW(), PhysH(), current_alpha_);
}

// 260922_0001 A4: reentry_allowed caps the device-lost recovery re-render at
// one nested pass (top-level true -> recovery pass false). render_mutex_ is a
// recursive mutex so the nested lock on the same GUI thread is safe.
void FloatingBadge::Render(bool reentry_allowed) {
    if (!hwnd_) return;
    std::lock_guard<std::recursive_mutex> render_lock(render_mutex_);

    BadgeStatus status;
    std::wstring src_code;
    std::wstring tgt_code;
    // 261121_0002 (T4 badge progress): progress numbers + cancel flag ride
    // the same data-mutex snapshot as status_/src_code_/tgt_code_.
    std::size_t progress_index;
    std::size_t progress_total;
    bool cancelling;
    // V10F P3-C2: the right mini-tag payload rides the same data snapshot.
    std::wstring engine_tag;
    bool auto_send_indicator;
    {
        std::lock_guard<std::mutex> lock(data_mutex_);
        status = status_;
        src_code = src_code_;
        tgt_code = tgt_code_;
        progress_index = progress_index_;
        progress_total = progress_total_;
        cancelling = cancelling_;
        engine_tag = engine_tag_;
        auto_send_indicator = auto_send_indicator_;
    }

    const auto& theme = ui::GetActiveTheme();
    D2D1_COLOR_F statusColor;
    D2D1_COLOR_F statusTextColor;
    std::wstring statusText;
    switch (status) {
        case BadgeStatus::Active:
            statusColor = ui::ColorFromHex(theme.state_ready);
            statusTextColor = ui::ColorFromHex(theme.state_ready);
            statusText = I18n::Get(StringId::BadgeActive);
            break;
        case BadgeStatus::Translating:
            statusColor = ui::ColorFromHex(theme.state_busy);
            statusTextColor = ui::ColorFromHex(theme.state_busy);
            // 261121_0002 (T4 badge progress): precedence — the cancel
            // feedback label wins over everything; then the local plan-known
            // tick (index 0 + total >= 2), then the cloud per-chunk counter
            // ("{c}/{t}") for genuine multi-chunk runs (ShowChunkProgress).
            // index 0 + total >= 2 is the LOCAL engine's plan-known signal:
            // the frozen protocol carries no per-chunk events, so the client
            // predicts the total at the same 1200-unit cap; "0/n" would be
            // wrong, the chunk COUNT is the honest information. Every other
            // case keeps the pre-feature label byte-identical.
            if (cancelling) {
                statusText = I18n::Get(StringId::BadgeCancelling);
            } else if (progress_index == 0 && emebalachat::ShowChunkProgress(progress_total)) {
                statusText = I18n::Get(StringId::BadgeTranslatingChunks);
                BadgeReplaceAll(statusText, L"{n}", std::to_wstring(progress_total));
            } else if (emebalachat::ShowChunkProgress(progress_total)) {
                statusText = BadgeFillProgressTokens(
                    I18n::Get(StringId::BadgeTranslatingProgress),
                    progress_index, progress_total);
            } else {
                statusText = I18n::Get(StringId::BadgeTranslating);
            }
            break;
        case BadgeStatus::Disabled:
        default:
            statusColor = ui::ColorFromHex(theme.state_off);
            statusTextColor = ui::ColorFromHex(theme.text_secondary);
            statusText = I18n::Get(StringId::BadgePaused);
            break;
    }

    std::wstring display_src = (src_code == L"AUTO" || src_code == L"Auto" || src_code == L"Auto Detect")
        ? I18n::Get(StringId::AutoDetect) : src_code;
    std::wstring lang_part = display_src + L" \u2192 " + tgt_code;
    std::wstring div_part = L"  |  ";
    std::wstring status_part = statusText;
    std::wstring display_label = lang_part + div_part + status_part;

    // Measure exact text dimensions using DirectWrite TextLayout
    IDWriteTextLayout* textLayout = nullptr;
    DWRITE_TEXT_METRICS metrics = {};
    IDWriteTextFormat* baseFormat = text_format_ ? text_format_ : code_format_;
    if (dwrite_factory_ && baseFormat) {
        dwrite_factory_->CreateTextLayout(
            display_label.c_str(),
            static_cast<UINT32>(display_label.size()),
            baseFormat,
            2000.0f,
            static_cast<float>(kHeight),
            &textLayout
        );
        if (textLayout) {
            // 261128_0001: the v0.10.4 sweep COMMENT claimed +0.3 DIP character
            // tracking but never applied it (dead branch) — the claim is now
            // real: IDWriteTextLayout1 (Win8+) gets 0.3 DIP lead/trail spacing
            // over the whole label; the QI simply fails on anything older and
            // the label renders untracked (safe no-op). Metrics are read AFTER
            // the spacing is applied, so the centering math below and the
            // dynamic pill width stay exact. Skipped for the 4 RTL UI locales
            // (ar/fa/ur/he): extra advance on joining Arabic-script runs can
            // visually split ligatures, and the badge label there carries the
            // localized status text.
            const bool tracking_safe =
                DirectionForLocale(I18n::GetCurrentLocale()) != TextDirection::RTL;
            if (theme.use_mono_tags) {
                textLayout->SetFontFamilyName(
                    theme.font_mono,
                    DWRITE_TEXT_RANGE{0, static_cast<UINT32>(lang_part.size())});







            }
            if (tracking_safe) {
                IDWriteTextLayout1* layout1 = nullptr;
                if (SUCCEEDED(textLayout->QueryInterface(
                        __uuidof(IDWriteTextLayout1),
                        reinterpret_cast<void**>(&layout1))) && layout1) {
                    layout1->SetCharacterSpacing(
                        0.3f, 0.3f, 0.0f,
                        DWRITE_TEXT_RANGE{0, static_cast<UINT32>(display_label.size())});
                    layout1->Release();
                }
            }
            textLayout->GetMetrics(&metrics);
        }
    }

    // Mathematical symmetrical centering calculation:
    // 18x18 mini circular medallion with status glow ring
    float medallionSize = 18.0f;
    float medallionRadius = medallionSize * 0.5f; // 9.0f
    float gap = 8.5f;
    // R2-12b (FIX-B2): the gold seal ring is drawn OUTSIDE medallionSize. The
    // layout used to size the medallion at 18 DIP while the ring's outer edge
    // reached 22.4 DIP (r=13.0 + 0.4 stroke), so it ate 4.4 DIP of the gap
    // before the label (8.5 -> 4.1 DIP) and shifted the group 2.2 DIP left.
    // kRingPad is the ring's reserved half-width: the ring now sits at
    // medallionRadius + 2.5f (= 11.5, outer edge 11.95) inside the 12.0 pad.
    const float kRingPad = 0.0f;
    const float medallionVisualW = medallionSize + kRingPad * 2.0f; // 24.0f
    float textWidth = metrics.widthIncludingTrailingWhitespace;

    // V10F P3-C2 (UX-3 Option A): right mini-tag = engine tag ("G"/"L"/"AI"/
    // "U") plus the optional auto-send marker. Measured at 9.5 DIP in the same
    // Consolas format the code runs already use, so the chip keeps the
    // "instrument tag" look without a second text format. No tag -> zero added
    // width, which keeps every pre-existing pill-width pin (dynamic sizing /
    // drag-pair guard) byte-identical.
    std::wstring tag_text;
    if (!engine_tag.empty()) {
        tag_text = engine_tag;
    }
    if (auto_send_indicator) {
        if (!tag_text.empty()) {
            tag_text += L' ';
        }
        tag_text += L"\u21B5";
    }
    const bool has_tag = !tag_text.empty();
    float tagWidth = 0.0f;
    if (has_tag && dwrite_factory_ && code_format_) {
        IDWriteTextLayout* tagMeasureLayout = nullptr;
        dwrite_factory_->CreateTextLayout(
            tag_text.c_str(),
            static_cast<UINT32>(tag_text.size()),
            code_format_,
            1000.0f,
            static_cast<float>(kHeight),
            &tagMeasureLayout);
        if (tagMeasureLayout) {
            tagMeasureLayout->SetFontSize(
                kTagFontSize, DWRITE_TEXT_RANGE{0, static_cast<UINT32>(tag_text.size())});
            DWRITE_TEXT_METRICS tagMetrics = {};
            if (SUCCEEDED(tagMeasureLayout->GetMetrics(&tagMetrics))) {
                tagWidth = tagMetrics.widthIncludingTrailingWhitespace + kTagPadX * 2.0f;
            }
            tagMeasureLayout->Release();
        }
        if (tagWidth <= 0.0f) {
            // DirectWrite refused the layout: estimate from a rough advance so
            // the chip still lands on the right edge (the label stays exact).
            tagWidth = kTagPadX * 2.0f +
                       static_cast<float>(tag_text.size()) * kTagFallbackAdvance;
        }
        tagWidth = (std::max)(kTagMinWidth, tagWidth);
    }
    const float tagGap = has_tag ? kTagGap : 0.0f;
    float totalContentWidth =
        medallionVisualW + gap + textWidth + (has_tag ? tagGap + tagWidth : 0.0f);
    float sidePadding = 18.0f; // pill curvature breathing room on each side

    // 261128_0001: reserve the 8 DIP shadow halo on both sides so the pill
    // card (inset by kShadowPadDip in the DIB) still fits the content width.
    // R1-04 (fix round 1): this is the ONE place the width-axis halo is
    // added — current_width_ (and therefore GetZoneLayout/HitTestZone) is
    // the full window DIP width; PhysW() scales it without re-padding.
    int needed_width = static_cast<int>(std::ceil(totalContentWidth + (sidePadding * 2.0f))) +
                       2 * kShadowPadDip;
    int dynamic_width = (std::max)(180, needed_width);

    // If width changed or buffer unallocated, reallocate buffer and resize window
    if (dynamic_width != current_width_ || !renderer_.has_bitmap()) {
        current_width_ = dynamic_width;
        // REQ-R15: DIP layout width -> physical buffer & window width.
        ReallocateBuffer(PhysW(), PhysH());
        if (hwnd_) {
            ::SetWindowPos(hwnd_, nullptr, 0, 0, PhysW(), PhysH(), SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
        }
    }

    if (!dc_render_target_) {
        if (textLayout) textLayout->Release();
        return;
    }

    // Exact horizontal and vertical dead-center coordinates
    // Mathematical symmetry: Left margin to medallion == Right margin from text end to pill edge
    // R2-12b (FIX-B2): the VISUAL medallion (ring included) is the layout box,
    // so the ring's outer edge and the label's start are what get balanced.
    float startX = (static_cast<float>(current_width_) - totalContentWidth) / 2.0f;
    float dotCenterX = startX + medallionVisualW * 0.5f;
    float dotCenterY = static_cast<float>(kHeight + 2 * kShadowPadDip) / 2.0f;

    float textX = startX + medallionVisualW + gap;
    const float tagX = textX + textWidth + tagGap;

    // V10F P3-C2 (UX-3 Option A): derive the three hit zones from the measured
    // label runs. HitTestTextPosition returns the exact DIP offset of the arrow
    // glyph and of the first TGT character inside the SAME layout that is
    // drawn, so the zones follow each locale's real advances (CJK targets, the
    // localized "Auto Detect", the mono face) instead of character counts. A
    // proportional split is the fallback when the hit test fails; the planner
    // only needs the boundaries to be monotonic.
    BadgeZoneLayout zone_layout;
    zone_layout.source_begin = static_cast<int>(std::floor(textX));
    {
        float swap_offset = -1.0f;
        float target_offset = -1.0f;
        if (textLayout) {
            const UINT32 swap_pos = static_cast<UINT32>(display_src.size() + 1);
            const UINT32 target_pos = static_cast<UINT32>(display_src.size() + 3);
            DWRITE_HIT_TEST_METRICS htm = {};
            float hit_x = 0.0f;
            float hit_y = 0.0f;
            if (SUCCEEDED(textLayout->HitTestTextPosition(swap_pos, FALSE, &hit_x, &hit_y, &htm))) {
                swap_offset = hit_x;
            }
            if (SUCCEEDED(textLayout->HitTestTextPosition(target_pos, FALSE, &hit_x, &hit_y, &htm))) {
                target_offset = hit_x;
            }
        }
        if (swap_offset < 0.0f || target_offset <= swap_offset) {
            const float label_len =
                static_cast<float>(display_label.empty() ? 1u : display_label.size());
            swap_offset =
                textWidth * (static_cast<float>(display_src.size() + 1) / label_len);
            target_offset =
                textWidth * (static_cast<float>(display_src.size() + 3) / label_len);
        }
        zone_layout.swap_begin = static_cast<int>(std::floor(textX + swap_offset));
        zone_layout.target_begin = static_cast<int>(std::floor(textX + target_offset));
        // Keep the planner total under every metric quirk: a boundary can never
        // collapse onto (or invert with) the boundary to its left.
        if (zone_layout.swap_begin <= zone_layout.source_begin) {
            zone_layout.swap_begin = zone_layout.source_begin + 1;
        }
        if (zone_layout.target_begin <= zone_layout.swap_begin) {
            zone_layout.target_begin = zone_layout.swap_begin + 1;
        }
        zone_layout.tag_begin = has_tag ? static_cast<int>(std::floor(tagX)) : -1;
        if (zone_layout.tag_begin >= 0 && zone_layout.tag_begin <= zone_layout.target_begin) {
            zone_layout.tag_begin = zone_layout.target_begin + 1;
        }
    }
    // R1-04 / R1-05 (261128_0001 fix round 1): the vertical anchors are
    // hoisted ABOVE the publish so the snapshot and the draw pass read the
    // very same values. The pill band sits at Y = kShadowPadDip with CENTER
    // paragraph alignment against a kHeight layout band (ink-center =
    // pad + kHeight/2 = pill center); the chip band centers inside the full
    // padded window height.
    const float textY = static_cast<float>(kShadowPadDip);
    const bool chip_shown = has_tag && tagWidth > 0.0f;
    const float tag_top =
        (static_cast<float>(kHeight + 2 * kShadowPadDip) - kTagHeight) * 0.5f;

    BadgeGeometry geometry;
    geometry.pill_left = static_cast<float>(kShadowPadDip) + 0.5f;
    geometry.pill_top = static_cast<float>(kShadowPadDip) + 0.5f;
    geometry.pill_right =
        static_cast<float>(current_width_) - static_cast<float>(kShadowPadDip) - 0.5f;
    geometry.pill_bottom =
        static_cast<float>(kShadowPadDip) + static_cast<float>(kHeight) - 0.5f;
    geometry.tag_left = chip_shown ? tagX : 0.0f;
    geometry.tag_top = chip_shown ? tag_top : 0.0f;
    geometry.tag_right = chip_shown ? tagX + tagWidth : 0.0f;
    geometry.tag_bottom = chip_shown ? tag_top + kTagHeight : 0.0f;
    geometry.label_text_top = textY;
    geometry.tag_text_top = chip_shown ? tag_top : 0.0f;
    geometry.tag_band_height = chip_shown ? kTagHeight : 0.0f;
    geometry.window_dip_width = current_width_;
    geometry.window_dip_height = kHeight + 2 * kShadowPadDip;
    geometry.shadow_pad_dip = kShadowPadDip;
    geometry.has_tag = chip_shown;
    {
        std::lock_guard<std::mutex> lock(data_mutex_);
        zone_layout_ = zone_layout;
        geometry_ = geometry;
    }

    // REQ-R15 note: everything above is authored in DIPs; the render target
    // DPI converts to physical at rasterization. The DirectWrite layout was
    // measured against the same DIP coordinate space, so centering math is
    // scale-correct on any monitor.

    // ROOT CAUSE FIX:
    // text_format_ has SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER).
    // When textLayout is created with maxHeight = kHeight (38.0f), DirectWrite
    // automatically centers the text line vertically inside [0, kHeight].
    // 261128_0001: the window is now kHeight + 2*kShadowPadDip tall, so the
    // layout band must be OFFSET by the top pad (DrawTextLayout at Y =
    // kShadowPadDip); any offset inside the band would double-center the text.
    // Drawing at exactly Y = kShadowPadDip keeps the 100% dead-center
    // alignment (textY hoisted above with the geometry snapshot).

    RebindRenderTarget();
    dc_render_target_->BeginDraw();
    dc_render_target_->Clear(D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.0f));

    // 1. Pill background: Emebala navy (brand palette, session 261029_0001) —
    //    a subtle top-to-bottom illumination over the poster navy, matching
    //    the tooltip card / About window family instead of the old generic
    //    obsidian AI-pill gradient.
    // 261128_0001 (designer-report.md §3): the pill card sits kShadowPadDip
    // inside the window on every side; DrawElevatedCard's expanding soft
    // shadow then has a full 8 DIP of transparent DIB to fade into and never
    // clips at the layered-window edge.
    // R1-04 (fix round 1): with the halo added once (in needed_width),
    // current_width_ IS the window DIP width, so the pill card spans
    // [pad, window - pad] and BOTH halo rings measure exactly
    // kShadowPadDip — the vertical band [pad, pad + kHeight] inside the
    // kHeight + 2*pad window, mirrored onto x.
    const D2D1_RECT_F cardRect = D2D1::RectF(
        geometry.pill_left, geometry.pill_top,
        geometry.pill_right, geometry.pill_bottom);
    ui::DrawElevatedCard(
        dc_render_target_,
        cardRect,
        theme.badge_radius,
        1.0f,
        theme,
        1.0f,
        static_cast<float>(kShadowPadDip));
    if (is_hovered_) {
        ID2D1SolidColorBrush* hoverBorderBrush = nullptr;
        dc_render_target_->CreateSolidColorBrush(
            ui::ColorFromHex(theme.border_hover, theme.border_hover_alpha),
            &hoverBorderBrush);
        if (hoverBorderBrush) {
            const D2D1_ROUNDED_RECT hoverRr = D2D1::RoundedRect(
                cardRect, theme.badge_radius, theme.badge_radius);
            dc_render_target_->DrawRoundedRectangle(hoverRr, hoverBorderBrush, 1.0f);
            hoverBorderBrush->Release();
        }
    }

    // V10F P3-C2 (UX-3 Option A): the hovered language slice gets a soft
    // surface wash drawn with the same rounded-rect vocabulary as the card (no
    // new assets). It sits UNDER the label text, so the run stays crisp.
    if (is_hovered_) {
        float wash_left = 0.0f;
        float wash_right = 0.0f;
        switch (hovered_zone_) {
            case BadgeZone::Source:
                wash_left = static_cast<float>(zone_layout.source_begin);
                wash_right = static_cast<float>(zone_layout.swap_begin);
                break;
            case BadgeZone::Swap:
                wash_left = static_cast<float>(zone_layout.swap_begin);
                wash_right = static_cast<float>(zone_layout.target_begin);
                break;
            case BadgeZone::Target:
                wash_left = static_cast<float>(zone_layout.target_begin);
                wash_right = has_tag ? tagX : (textX + textWidth);
                break;
            default:
                break;
        }
        if (wash_right > wash_left) {
            ID2D1SolidColorBrush* washBrush = nullptr;
            dc_render_target_->CreateSolidColorBrush(
                ui::ColorFromHex(theme.surface_hover, 0.55f), &washBrush);
            if (washBrush) {
                const float wash_h = 22.0f;
                const float wash_top =
                (static_cast<float>(kHeight + 2 * kShadowPadDip) - wash_h) * 0.5f;
                const D2D1_ROUNDED_RECT washRr = D2D1::RoundedRect(
                    D2D1::RectF(wash_left, wash_top, wash_right, wash_top + wash_h),
                    4.0f, 4.0f);
                dc_render_target_->FillRoundedRectangle(washRr, washBrush);
                washBrush->Release();
            }
        }
    }
    /*












            ),


        );

    }



        kRadius,
        kRadius
    );

    if (bgGradient) {
        dc_render_target_->FillRoundedRectangle(&fillRect, bgGradient);
        bgGradient->Release();
    } else {
        ID2D1SolidColorBrush* solidBg = nullptr;

        if (solidBg) {
            dc_render_target_->FillRoundedRectangle(&fillRect, solidBg);
            solidBg->Release();
        }
    }

    // 2. Hairline border: 1px lapis + warm-white top rim light (the "seal"
    //    motif shared with the tooltip card and the About window; replaces
    //    the old white→status gradient rim that read as a generic glow pill).
    //    R2-12e (FIX-B2): the hairline was #33507E @0.85, which measures only
    //    1.96:1 against a dark-navy IDE backdrop (#0B1324) and let the pill's
    //    silhouette dissolve. #4A6CA3 (lapis-hi) @0.90 keeps the same brand
    //    hue while the edge stays readable over dark apps.
    ID2D1SolidColorBrush* borderBrush = nullptr;


    D2D1_ROUNDED_RECT strokeRect = D2D1::RoundedRect(
        D2D1::RectF(0.5f, 0.5f, static_cast<float>(current_width_) - 0.5f, static_cast<float>(kHeight) - 0.5f),
        kRadius - 0.5f,
        kRadius - 0.5f
    );

    if (borderBrush) {
        dc_render_target_->DrawRoundedRectangle(&strokeRect, borderBrush, 1.0f);
        borderBrush->SetColor(D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.10f));
        // R2-12a (FIX-B2): the rim light must stay inside the capsule's flat
        // top tangent segment. At y = 1.5f the border curve sits at
        // x = kRadius - sqrt((kRadius-0.5)^2 - (kRadius-1.5)^2) ~= 13.0 DIP,
        // so the old 0.6 x kRadius start (11.4) poked ~1.6 DIP of white line
        // outside the rounded corners (the "whisker" visible at 144 DPI).

            D2D1::Point2F(kRadius, 1.5f),
            D2D1::Point2F(static_cast<float>(current_width_) - kRadius, 1.5f),
            borderBrush, 1.0f);
        borderBrush->Release();
    }

    */
    // 3. Logo medallion (18x18): status-tinted disc with crisp status ring.
    //    the status disc stays saturated for glanceability, ringed by its own
    //    crisp status ring and a thin antique-gold outer ring echoing the About
    //    window's twin-gold seal.
    //    R2-12b (FIX-B2): the intermediate status-tinted outerRing that used to
    //    sit at r + 2.4f is GONE. With the gold ring near it the two warm rings
    //    read as one fuzzy "onion ring" in the Translating state (amber #F59E0B
    //    @0.38 and gold #D4AF37 were only 0.7 px apart), so the medallion is now
    //    a clean 2-ring signet: saturated status disc ring + gold seal ring.
    D2D1_ELLIPSE medalCircle = D2D1::Ellipse(D2D1::Point2F(dotCenterX, dotCenterY), medallionRadius, medallionRadius);

    // Medallion base (REQ-024: circular background tinted with the status
    // color — Active=emerald, Translating=amber, Disabled=slate — instead of
    // the previous fixed dark fill. statusColor is already computed by the
    // switch above; halo/ring/text/alpha logic untouched, same 0.95f alpha.)
    ID2D1SolidColorBrush* medalBgBrush = nullptr;
    const D2D1_COLOR_F medalFill = (status == BadgeStatus::Disabled)
        ? ui::ColorFromHex(theme.surface_elevated, 0.95f)
        : D2D1::ColorF(statusColor.r, statusColor.g, statusColor.b, 0.95f);
    dc_render_target_->CreateSolidColorBrush(medalFill, &medalBgBrush);
    if (medalBgBrush) {
        dc_render_target_->FillEllipse(&medalCircle, medalBgBrush);
        medalBgBrush->Release();
    }

    // Medallion icon / logo content (centered 13x13 within the 18x18 medallion)
    if (logo_bitmap_) {
        D2D1_RECT_F logoRect = D2D1::RectF(dotCenterX - 6.5f, dotCenterY - 6.5f, dotCenterX + 6.5f, dotCenterY + 6.5f);
        dc_render_target_->DrawBitmap(
            logo_bitmap_,
            logoRect,
            1.0f,
            D2D1_BITMAP_INTERPOLATION_MODE_LINEAR
        );
    } else {
        // Fallback: core status dot if no bitmap is loaded
        ID2D1SolidColorBrush* coreBrush = nullptr;
        dc_render_target_->CreateSolidColorBrush(statusColor, &coreBrush);
        if (coreBrush) {
            D2D1_ELLIPSE core = D2D1::Ellipse(D2D1::Point2F(dotCenterX, dotCenterY), 4.0f, 4.0f);
            dc_render_target_->FillEllipse(&core, coreBrush);
            coreBrush->Release();
        }
    }

    // Status ring stroke around the medallion
    ID2D1SolidColorBrush* statusRingBrush = nullptr;
    const D2D1_COLOR_F medalRing = (status == BadgeStatus::Disabled)
        ? ui::ColorFromHex(theme.border_subtle, theme.border_subtle_alpha)
        : statusColor;
    dc_render_target_->CreateSolidColorBrush(medalRing, &statusRingBrush);
    if (statusRingBrush) {
        dc_render_target_->DrawEllipse(&medalCircle, statusRingBrush, 1.2f);
        statusRingBrush->Release();
    }

    // Gold signet ring — the outermost, thinnest ring (About-window seal cue).
    // R2-12b (FIX-B2): r = medallionRadius + 2.5f with a 0.9 stroke puts the
    // ring's outer edge at 11.95 DIP, exactly inside the kRingPad (12.0) the
    /*
    {


        if (goldRingBrush) {
            D2D1_ELLIPSE goldRing = D2D1::Ellipse(D2D1::Point2F(dotCenterX, dotCenterY),
                                                  medallionRadius + 2.5f, medallionRadius + 2.5f);
            dc_render_target_->DrawEllipse(&goldRing, goldRingBrush, 0.9f);
            goldRingBrush->Release();
        }
    }

    */
    // 4. Label text (multi-tone typography & mathematically centered)
    //    brand sand-white + lapis-gray divider per the 261029_0001 palette)
    ID2D1SolidColorBrush* langBrush = nullptr;
    ID2D1SolidColorBrush* divBrush = nullptr;
    ID2D1SolidColorBrush* statusTextBrush = nullptr;

    dc_render_target_->CreateSolidColorBrush(ui::ColorFromHex(theme.text_primary, 1.0f), &langBrush);
    dc_render_target_->CreateSolidColorBrush(ui::ColorFromHex(theme.text_secondary, 0.65f), &divBrush);
    dc_render_target_->CreateSolidColorBrush(statusTextColor, &statusTextBrush);

    if (textLayout) {
        if (langBrush) {
            DWRITE_TEXT_RANGE langRange = { 0, static_cast<UINT32>(lang_part.length()) };
            textLayout->SetDrawingEffect(langBrush, langRange);
            textLayout->SetFontWeight(DWRITE_FONT_WEIGHT_MEDIUM, langRange);
        }
        if (divBrush) {
            DWRITE_TEXT_RANGE divRange = {
                static_cast<UINT32>(lang_part.length()),
                static_cast<UINT32>(div_part.length())
            };
            textLayout->SetDrawingEffect(divBrush, divRange);
            textLayout->SetFontWeight(DWRITE_FONT_WEIGHT_REGULAR, divRange);
        }
        if (statusTextBrush) {
            DWRITE_TEXT_RANGE statusRange = {
                static_cast<UINT32>(lang_part.length() + div_part.length()),
                static_cast<UINT32>(status_part.length())
            };
            textLayout->SetDrawingEffect(statusTextBrush, statusRange);
            textLayout->SetFontWeight(DWRITE_FONT_WEIGHT_SEMI_BOLD, statusRange);
        }

        dc_render_target_->DrawTextLayout(
            D2D1::Point2F(textX, textY),
            textLayout,
            langBrush ? langBrush : statusTextBrush
        );
    }

    if (langBrush) langBrush->Release();
    if (divBrush) divBrush->Release();
    if (statusTextBrush) statusTextBrush->Release();
    if (textLayout) textLayout->Release();

    // V10F P3-C2 (UX-3 Option A): right mini-tag chip. Same primitives as the
    // pill (rounded rect + 1 DIP stroke) so it reads as part of the badge and
    // not as a second widget; hovering it warms the stroke to the theme hover
    // token, the only affordance such a small target can afford.
    if (chip_shown) {
        // R1-05 (261128_0001 fix round 1): the chip rect and its label come
        // from the SAME snapshot. Pre-fix the label layout was measured
        // against a kHeight band and drawn at Y = 0, so CENTER paragraph
        // alignment ink-centered it at kHeight/2 = 19 DIP - 8 DIP above the
        // chip center at tag_top + kTagHeight/2 = 27. Drawing a chip-height
        // band at the chip origin co-centers text and chip.
        const D2D1_ROUNDED_RECT tagRr = D2D1::RoundedRect(
            D2D1::RectF(geometry.tag_left, geometry.tag_top,
                        geometry.tag_right, geometry.tag_bottom),
            kTagRadius, kTagRadius);
        const bool tag_hovered = is_hovered_ && hovered_zone_ == BadgeZone::Tag;
        ID2D1SolidColorBrush* tagFillBrush = nullptr;
        dc_render_target_->CreateSolidColorBrush(
            ui::ColorFromHex(theme.surface_hover, tag_hovered ? 0.90f : 0.55f),
            &tagFillBrush);
        if (tagFillBrush) {
            dc_render_target_->FillRoundedRectangle(tagRr, tagFillBrush);
            tagFillBrush->Release();
        }
        ID2D1SolidColorBrush* tagEdgeBrush = nullptr;
        dc_render_target_->CreateSolidColorBrush(
            tag_hovered ? ui::ColorFromHex(theme.border_hover, theme.border_hover_alpha)
                        : ui::ColorFromHex(theme.border_subtle, theme.border_subtle_alpha),
            &tagEdgeBrush);
        if (tagEdgeBrush) {
            dc_render_target_->DrawRoundedRectangle(tagRr, tagEdgeBrush, 1.0f);
            tagEdgeBrush->Release();
        }
        IDWriteTextLayout* tagLayout = nullptr;
        if (dwrite_factory_ && code_format_) {
            dwrite_factory_->CreateTextLayout(
                tag_text.c_str(),
                static_cast<UINT32>(tag_text.size()),
                code_format_,
                tagWidth,
                geometry.tag_band_height, // R1-05: the CHIP band, not kHeight
                &tagLayout);
        }
        ID2D1SolidColorBrush* tagTextBrush = nullptr;
        dc_render_target_->CreateSolidColorBrush(
            ui::ColorFromHex(theme.text_secondary, 1.0f), &tagTextBrush);
        if (tagLayout) {
            tagLayout->SetFontSize(
                kTagFontSize, DWRITE_TEXT_RANGE{0, static_cast<UINT32>(tag_text.size())});
            tagLayout->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
            if (tagTextBrush) {
                dc_render_target_->DrawTextLayout(
                    D2D1::Point2F(geometry.tag_left, geometry.tag_text_top),
                    tagLayout, tagTextBrush);
            }
        }
        if (tagTextBrush) tagTextBrush->Release();
        if (tagLayout) tagLayout->Release();
    }

    // R6 Phase 3 (audit item 4, plan §3.1 A3): device-lost recovery. A driver
    // reset fails EndDraw with D2DERR_RECREATE_TARGET; without recreation the
    // badge stays a permanently blank pill.
    // 260922_0001 A4 (fix plan §4.1-A): the previous pass committed the blank
    // DIB via UpdateAlpha immediately after recreation, so the badge showed an
    // empty pill until the next unrelated state change. Now a successful
    // recovery re-renders once (reentry_allowed=false caps the recursion at
    // depth 2) and returns through that pass's own UpdateAlpha commit; a
    // failed recovery (or the already-recovering pass) SKIPS the commit so no
    // stale/blank bitmap ever reaches the layered window.
    const HRESULT hr = dc_render_target_->EndDraw();
    if (IsRecoverableDeviceLost(hr)) {
        if (reentry_allowed && RecreateAfterDeviceLost()) {
            Render(false);
            return;
        }
        return; // commit skipped: nothing valid to blit this pass
    }

    // Commit pixels to layered window
    UpdateAlpha(current_alpha_);
}

// R6 Phase 3 (audit item 4): recreate the single-threaded DC render target
// after a device-lost. ReallocateBuffer re-binds SetDpi + BindDC on the fresh
// target; the logo bitmap was created on the lost device and must be rebuilt.
// 260922_0001 A4: returns true only when the target exists again (create
// succeeded); false on the factory-null / CreateTarget failure paths so the
// caller skips the pixel commit and retries recovery on the next Render.
bool FloatingBadge::RecreateAfterDeviceLost() {
    DIAG_F("BADGE/DeviceLost/001: D2DERR_RECREATE_TARGET; recreating render target\n");
    renderer_.ReleaseTarget(&dc_render_target_);
    if (!d2d_factory_) {
        return false; // Create() never finished; all render paths null-guard already
    }
    if (!renderer_.CreateTarget(d2d_factory_, &dc_render_target_)) {
        DIAG_F("BADGE/DeviceLost/002: render-target recreation failed; badge stays stale until next Create()\n");
        return false;
    }
    ReallocateBuffer(PhysW(), PhysH());
    LoadLogoBitmap();
    return true;
}

LRESULT CALLBACK FloatingBadge::WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    FloatingBadge* self = nullptr;

    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
        self = reinterpret_cast<FloatingBadge*>(cs->lpCreateParams);
        ::SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
    } else {
        self = reinterpret_cast<FloatingBadge*>(::GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    }

    if (!self) {
        return ::DefWindowProcW(hwnd, msg, wParam, lParam);
    }

    switch (msg) {
        case WM_LBUTTONDOWN: {
            self->is_mouse_down_ = true;
            self->is_dragging_ = false;
            // V10F P3-C2: latch the zone under the press so the click-in-place
            // dispatch on WM_LBUTTONUP uses press-zone semantics (a drag
            // anywhere still cancels the click exactly as before).
            self->press_zone_ =
                self->HitTestZone(static_cast<int>(static_cast<short>(LOWORD(lParam))));
            ::GetCursorPos(&self->drag_start_cursor_);
            RECT rc = {};
            ::GetWindowRect(hwnd, &rc);
            self->drag_start_window_ = { rc.left, rc.top };
            ::SetCapture(hwnd);

            self->UpdateAlpha(kFullAlpha);
            self->ResetIdleTimer();
            return 0;
        }

        case WM_MOUSEMOVE: {
            if (self->is_mouse_down_) {
                POINT ptNow = {};
                ::GetCursorPos(&ptNow);
                int dx = ptNow.x - self->drag_start_cursor_.x;
                int dy = ptNow.y - self->drag_start_cursor_.y;

                if (!self->is_dragging_) {
                    // REQ-052 P2: use the system drag threshold. A
                    // registry-set metric of 0 would make abs(d) >= 0 always
                    // true and turn mere click tremor into a drag, silently
                    // swallowing every click - so fall back to the historical
                    // 3px when the metric is unavailable.
                    int dragX = ::GetSystemMetrics(SM_CXDRAG);
                    int dragY = ::GetSystemMetrics(SM_CYDRAG);
                    if (dragX <= 0) dragX = 3;
                    if (dragY <= 0) dragY = 3;
                    if (abs(dx) >= dragX || abs(dy) >= dragY) {
                        self->is_dragging_ = true;
                        ::KillTimer(hwnd, kTimerSingleClick);
                    }
                }

                if (self->is_dragging_) {
                    int newX = self->drag_start_window_.x + dx;
                    int newY = self->drag_start_window_.y + dy;

                    // Multi-monitor aware bounds clamping: find nearest monitor to badge center.
                    // REQ-R15: cursor deltas and monitor rects are PHYSICAL px; the badge
                    // extents must be converted from DIP before they mix. Re-check the
                    // monitor DPI each move so a drag onto a differently-scaled monitor
                    // keeps the pill visually the same physical footprint once it lands.
                    POINT ptCenter = { newX + self->PhysW() / 2, newY + self->PhysH() / 2 };
                    const UINT targetDpi = emebalachat::ui::MonitorDpiAtPoint(ptCenter);
                    bool dpiChanged = false;
                    if (targetDpi != self->dpi_) {
                        self->dpi_ = targetDpi;
                        // REQ-052 P1: ReallocateBuffer destroys the DIB, so the
                        // contents must be re-rendered below; ReallocateBuffer
                        // alone left the badge transparent until the next state
                        // change.
                        self->ReallocateBuffer(self->PhysW(), self->PhysH());
                        dpiChanged = true;
                    }
                    HMONITOR hMon = ::MonitorFromPoint(ptCenter, MONITOR_DEFAULTTONEAREST);
                    MONITORINFO mi = {};
                    mi.cbSize = sizeof(MONITORINFO);
                    if (::GetMonitorInfoW(hMon, &mi)) {
                        const POINT clamped = emebalachat::ui::ClampWindowOrigin(
                            newX, newY, self->PhysW(), self->PhysH(), 0, mi.rcWork);
                        newX = clamped.x;
                        newY = clamped.y;
                    }

                    // REQ-052 P1: when the DPI change above reallocated the DIB
                    // at a new physical size, the size must actually be applied -
                    // SWP_NOSIZE would leave the window at the old scale and the
                    // blit would be rescaled (ghost pill).
                    ::SetWindowPos(hwnd, HWND_TOPMOST, newX, newY,
                                   self->PhysW(), self->PhysH(),
                                   SWP_NOACTIVATE | (dpiChanged ? 0 : SWP_NOSIZE));
                    if (dpiChanged) {
                        // Full render path restores the destroyed DIB contents;
                        // Render() terminates in UpdateAlpha(current_alpha_), so
                        // the re-blit happens in the same call. Mirrors the
                        // WM_DPICHANGED house pattern in tooltip.cpp /
                        // about_window.cpp (resize -> reallocate -> re-render).
                        self->Render();
                    }
                }
            } else {
                // V10F P3-C2: track which zone the cursor is over, so the hover
                // wash and the WM_SETCURSOR hand cursor follow the real hit boxes.
                // One render per zone change; is_hovered_ stays the whole-pill
                // hover flag it always was.
                const BadgeZone hover_zone =
                    self->HitTestZone(static_cast<int>(static_cast<short>(LOWORD(lParam))));
                const bool zone_changed = (hover_zone != self->hovered_zone_);
                if (zone_changed) {
                    self->hovered_zone_ = hover_zone;
                }
                if (!self->is_hovered_) {
                    self->is_hovered_ = true;
                    self->current_alpha_ = kFullAlpha;
                    self->Render(); // Re-render hover border & restore full opacity on hover

                    TRACKMOUSEEVENT tme = {};
                    tme.cbSize = sizeof(TRACKMOUSEEVENT);
                    tme.dwFlags = TME_LEAVE;
                    tme.hwndTrack = hwnd;
                    ::TrackMouseEvent(&tme);
                } else if (zone_changed) {
                    self->Render(); // V10F P3-C2: redraw the zone hover wash
                }
                self->ResetIdleTimer();
            }
            return 0;
        }

        case WM_LBUTTONUP: {
            if (::GetCapture() == hwnd) {
                ::ReleaseCapture();
            }

            if (self->is_dragging_) {
                self->is_dragging_ = false;
                self->is_mouse_down_ = false;
                if (self->position_callback_) {
                    RECT rcWnd = {};
                    ::GetWindowRect(hwnd, &rcWnd);
                    self->position_callback_(rcWnd.left, rcWnd.top);
                }
            } else if (self->is_mouse_down_) {
                self->is_mouse_down_ = false;
                // Click in place: start single-click timer (sized to the OS
                // double-click window captured at Create) to allow double-click
                // detection.
                // V10F BUG-01 (261104_0001 UI-BUG-3 regression): the callback
                // used to fire here immediately, so a badge double-click
                // (language swap) first toggled pause/cancel before
                // WM_LBUTTONDBLCLK could run, while main.cpp's click contract
                // documents the kTimerSingleClick deferral exactly so a
                // double-click is never swallowed by a cancel. Re-arm the
                // timer: WM_LBUTTONDBLCLK (and a drag start) KillTimer it,
                // WM_TIMER dispatches the callback once the double-click
                // window has passed without a second click.
                // V10F P3-C2 (UX-3 Option A): a click that lands on the
                // language slices or the engine chip is a ZONE action and runs
                // immediately on this message (no 500 ms wait). The double-click
                // cannot double-fire it: WM_LBUTTONDBLCLK skips the legacy swap
                // for exactly these zones. Only the medallion keeps the BUG-01
                // deferral - the same SetTimer call main.cpp's click contract
                // pins stays byte-identical.
                if (BadgeZoneIsImmediate(self->press_zone_)) {
                    self->DispatchZoneClick(self->press_zone_);
                } else if (self->click_callback_) {
                    ::SetTimer(hwnd, kTimerSingleClick, self->single_click_delay_ms_, nullptr);
                }
            }
            return 0;
        }

        case WM_LBUTTONDBLCLK: {
            if (::GetCapture() == hwnd) {
                ::ReleaseCapture();
            }
            self->is_mouse_down_ = false;
            self->is_dragging_ = false;
            ::KillTimer(hwnd, kTimerSingleClick); // Cancel pending single-click toggle!

            // V10F P3-C2: a double-click that STARTED on an immediate zone
            // (SRC / arrow / TGT / engine chip) already ran that zone's action
            // on the first WM_LBUTTONUP, so the legacy language swap is skipped
            // there - otherwise the arrow would swap twice (net no-op). A
            // double-click that starts on the medallion or its gap is unchanged:
            // it still swaps languages.
            if (!BadgeZoneIsImmediate(self->press_zone_) && self->double_click_callback_) {
                self->double_click_callback_();
            }
            return 0;
        }

        case WM_RBUTTONUP: {
            if (self->right_click_callback_) {
                self->right_click_callback_();
            }
            return 0;
        }

        case WM_BADGE_SET_STATUS: {
            {
                std::lock_guard<std::mutex> lock(self->data_mutex_);
                self->status_ = static_cast<BadgeStatus>(wParam);
                self->current_alpha_ = kFullAlpha;
            }
            self->Render();
            self->ResetIdleTimer();
            return 0;
        }

        case WM_BADGE_SET_LANGS: {
            self->Render();
            return 0;
        }

        // V10F P3-C2 (UX-3 Option A): pure re-render notifications for the
        // right mini-tag. The setter already stored the value under
        // data_mutex_ before posting (the SetLanguages discipline), so no
        // wParam payload is read here and a reordered message cannot roll the
        // chip back.
        case WM_BADGE_SET_TAG:
        case WM_BADGE_SET_AUTOSEND: {
            self->Render();
            return 0;
        }

        // 261121_0002 (T4 badge progress): progress tick / cancel flag. Both
        // restore full opacity like WM_BADGE_SET_STATUS (a progress run must
        // never sit at the faded 20% alpha), then re-render and restart the
        // idle timer so the numbers never fade away mid-translation.
        case WM_BADGE_SET_PROGRESS: {
            {
                std::lock_guard<std::mutex> lock(self->data_mutex_);
                self->progress_index_ = static_cast<std::size_t>(LOWORD(wParam));
                self->progress_total_ = static_cast<std::size_t>(HIWORD(wParam));
                self->current_alpha_ = kFullAlpha;
            }
            self->Render();
            self->ResetIdleTimer();
            return 0;
        }

        case WM_BADGE_SET_CANCELLING: {
            {
                std::lock_guard<std::mutex> lock(self->data_mutex_);
                // 261121_0002 (F5): cross-thread PostMessage order is not
                // FIFO, so a "set true" posted before the task-end "set false"
                // clear can arrive AFTER it and leak "Cancelling..." into the
                // next task's Translating arm. RequestCancelTranslation only
                // ever fires while a task is in flight (status_ IS
                // Translating at that moment), so a set-true that observes
                // any other status here is a stale straggler — drop it
                // entirely (no flag, no alpha bump). The set-false clear
                // always applies.
                if (wParam == 0 || self->status_ == BadgeStatus::Translating) {
                    self->cancelling_ = (wParam != 0);
                    self->current_alpha_ = kFullAlpha;
                }
            }
            self->Render();
            self->ResetIdleTimer();
            return 0;
        }

        case WM_MOUSELEAVE: {
            self->is_hovered_ = false;
            self->hovered_zone_ = BadgeZone::None;
            self->Render();
            self->is_hovered_ = false;
            self->ResetIdleTimer();
            return 0;
        }

        // V10F P3-C2 (UX-3 Option A): zone hover cursors. The medallion keeps
        // the arrow (status toggle / cancel); every clickable zone (the
        // language slices and the engine chip) shows the hand. The zone is
        // resolved from the live cursor rather than the last WM_MOUSEMOVE so
        // the cursor cannot lag a fast sweep across the pill.
        case WM_SETCURSOR: {
            if (LOWORD(lParam) == HTCLIENT) {
                POINT ptCursor = {};
                ::GetCursorPos(&ptCursor);
                ::ScreenToClient(hwnd, &ptCursor);
                if (BadgeZoneIsImmediate(self->HitTestZone(ptCursor.x))) {
                    ::SetCursor(::LoadCursorW(nullptr, MAKEINTRESOURCEW(32649))); // IDC_HAND
                } else {
                    ::SetCursor(::LoadCursorW(nullptr, MAKEINTRESOURCEW(32512))); // IDC_ARROW
                }
                return TRUE;
            }
            return ::DefWindowProcW(hwnd, msg, wParam, lParam);
        }

        case WM_TIMER: {
            if (wParam == kTimerSingleClick) {
                ::KillTimer(hwnd, kTimerSingleClick);
                if (self->click_callback_) {
                    self->click_callback_();
                }
            } else if (wParam == kTimerIdle) {
                // If idle for 5 seconds, not hovered, and not mouse-down, fade to
                // the 45% rest level (V10F P3-C2: 20% left the new zone
                // affordances illegible over a dark editor).
                if (!self->is_hovered_ && !self->is_mouse_down_ &&
                    self->current_alpha_ > kIdleAlpha) {
                    self->UpdateAlpha(kIdleAlpha);
                }
            } else if (wParam == kTimerDisplayChange) {
                // 261029_0001 U-I (R1-21): the topology burst has settled -
                // re-clamp once, through the same routine Create/drag use.
                ::KillTimer(hwnd, kTimerDisplayChange);
                self->ReclampToVisibleMonitors();
            }
            return 0;
        }

        case WM_NCDESTROY: {
            ::SetWindowLongPtrW(hwnd, GWLP_USERDATA, 0);
            return ::DefWindowProcW(hwnd, msg, wParam, lParam);
        }

        // 261029_0001 U-I (R1-21, env research F4): monitor topology change
        // (undock / unplug / resolution change). Windows broadcasts
        // WM_DISPLAYCHANGE to every top-level window, and this badge is a
        // WS_POPUP top-level window, so it hears the event directly - no
        // main.cpp routing needed. A single topology change arrives as a burst
        // (mode set, then the arrangement/DPI settle), so the handler only
        // arms a short timer and each further message restarts it (SetTimer on
        // an existing id resets the countdown). WM_TIMER then re-clamps once.
        case WM_DISPLAYCHANGE: {
            ::SetTimer(hwnd, kTimerDisplayChange, kDisplayChangeDebounceMs, nullptr);
            return 0;
        }

        // 260922_0001 A3 (fix plan §5 A3): live per-monitor DPI change. The
        // badge used to re-scale only during cross-DPI drags (WM_MOUSEMOVE
        // path) or at the next state change, so a display-scaling change on a
        // stationary badge left the physical DIB stale and the DWM compositor
        // upscaled the UpdateLayeredWindow blit — blurry pill text. Ports the
        // 5-step house pattern from tooltip.cpp WM_DPICHANGED (and
        // about_window.cpp): suggested origin + dpi refresh + own-extent
        // resize + buffer reallocation + full re-render.
        case WM_DPICHANGED: {
            const RECT* suggested = reinterpret_cast<const RECT*>(lParam);
            self->dpi_ = emebalachat::ui::WindowDpi(hwnd);
            // Keep our own PhysW()/PhysH() extents (ScaleDipsToPixels
            // rounding) instead of the suggested size: DIB and window rect
            // must match exactly or the blit is rescaled — the very defect
            // being fixed (tooltip.cpp:2174-2176 contract).
            ::SetWindowPos(hwnd, nullptr, suggested->left, suggested->top,
                           self->PhysW(), self->PhysH(),
                           SWP_NOZORDER | SWP_NOACTIVATE);
            self->ReallocateBuffer(self->PhysW(), self->PhysH());
            // Render() terminates in UpdateAlpha(current_alpha_), so the
            // re-blit happens inside this call (no separate Present needed);
            // the A4 reentry_allowed guard applies through it too.
            self->Render();
            return 0;
        }

        case WM_PAINT: {
            PAINTSTRUCT ps = {};
            ::BeginPaint(hwnd, &ps);
            ::EndPaint(hwnd, &ps);
            self->Render();
            return 0;
        }

        case WM_DESTROY: {
            return 0;
        }

        default:
            return ::DefWindowProcW(hwnd, msg, wParam, lParam);
    }
}

} // namespace emebalachat
