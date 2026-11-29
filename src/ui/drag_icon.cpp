#include "drag_icon.hpp"
#include "diag_logger.hpp"
#include "asset_loader.hpp"
#include "dpi.hpp"
#include "theme.hpp"

namespace emebalachat {

namespace {
const wchar_t kDragIconClassName[] = L"Emebalachat_DragIconClass";

// 261111_0001 U1 (v0.10.7, audit D4/ISSUE-009, R1-D): show/hide generation
// seam state (the arbiter type lives in drag_icon.hpp). s_drag_show_arbiter is
// the monotonic token source + the single pending slot (stamp + coords), so a
// stale or forged kShowAtMessage can never pick the icon position. R1-D folded
// the four former split atomics into this ONE arbiter, which serializes
// {token, coords, slot} and the Hide invalidation under a single mutex.
// One icon window per process, hook/GUI threads share the arbiter.
DragShowArbiter s_drag_show_arbiter;
}

DragIconWindow::DragIconWindow() = default;

DragIconWindow::~DragIconWindow() {
    Destroy();
}

bool DragIconWindow::Create(HINSTANCE hInstance) {
    hInstance_ = hInstance;
    // REQ-R10 (audit §3.4): capture the owning GUI thread. Create() runs on the
    // main thread in wWinMain (and the test main thread in run_tests). ShowAt /
    // Hide called from any other thread (mouse hook, delayed-click worker) are
    // marshaled to WndProc via PostMessageW instead of touching the
    // single-threaded D2D render target cross-thread (D2DERR_WRONG_THREAD).
    gui_thread_id_ = ::GetCurrentThreadId();

    WNDCLASSEXW wc = {};
    wc.cbSize = sizeof(WNDCLASSEXW);
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = DragIconWindow::WndProc;
    wc.hInstance = hInstance_;
    wc.hCursor = ::LoadCursorW(nullptr, MAKEINTRESOURCEW(32649));
    wc.lpszClassName = kDragIconClassName;
    ::RegisterClassExW(&wc);

    hwnd_ = ::CreateWindowExW(
        WS_EX_LAYERED | WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
        kDragIconClassName,
        L"Emebala Chat Drag Icon",
        WS_POPUP,
        -100, -100, kSize + 2 * kShadowPadDip, kSize + 2 * kShadowPadDip,
        nullptr, nullptr, hInstance_, this
    );

    if (!hwnd_) {
        return false;
    }

    // REQ-R15: initial DIB + render-target binding at the default (96 dpi)
    // geometry; ShowAt() re-scales to the monitor the icon actually lands on.
    // 261128_0001: the window carries the pill plus the 8 DIP shadow halo.
    EnsureBuffer(dpi_, emebalachat::ui::ScaleDipsToPixels(
        kSize + 2 * kShadowPadDip, dpi_));

    // Initialize Direct2D
    if (FAILED(::D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, &d2d_factory_))) {
        return false;
    }

    // REF-3.6: target creation + lifetime owned by renderer_; dc_render_target_
    // stays a non-owning alias so the render code below is untouched.
    if (!renderer_.CreateTarget(d2d_factory_, &dc_render_target_)) {
        return false;
    }

    RebindRenderTarget();

    LoadLogoBitmap();

    return true;
}

// REQ-R15: (re)allocate the 32-bit top-down DIB for `phys_edge` physical
// pixels and remember the monitor DPI so Render() can set the matching D2D
// DPI transform. Cheap no-op while geometry is unchanged (the common case:
// rapid ShowAt moves on one monitor).
void DragIconWindow::EnsureBuffer(UINT dpi, int phys_edge) {
    if (renderer_.has_bitmap() && dpi == dpi_ && phys_edge == phys_size_) {
        return;
    }
    dpi_ = dpi;
    phys_size_ = phys_edge;

    // REF-3.6: DIB (re)creation owned by the shared renderer. bind=false keeps
    // this site's original ordering: the buffer is freed/recreated first, then
    // RebindRenderTarget() re-attaches the target (BindDC + SetDpi) at the new
    // square geometry.
    renderer_.ReallocateBuffer(phys_size_, phys_size_, dpi_, /*bind=*/false);
    RebindRenderTarget();
}

void DragIconWindow::RebindRenderTarget() {
    // Render target DPI = monitor DPI: all DIP-authored geometry in Render()
    // then rasterizes 1:1 into the physical-pixel DIB (crisp at 150%/200%).
    // (The original ran SetDpi after BindDC; both are pure state setters, so
    // the shared Rebind's order is not observable.)
    renderer_.Rebind(phys_size_, phys_size_, dpi_, /*set_dpi=*/true);
}

void DragIconWindow::LoadLogoBitmap() {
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

void DragIconWindow::Destroy() {
    if (hwnd_) {
        StopFadeoutTimer();
        ::SetWindowLongPtrW(hwnd_, GWLP_USERDATA, 0);
        ::DestroyWindow(hwnd_);
        hwnd_ = nullptr;
    }

    if (logo_bitmap_) { logo_bitmap_->Release(); logo_bitmap_ = nullptr; }
    renderer_.ReleaseTarget(&dc_render_target_);
    if (d2d_factory_) { d2d_factory_->Release(); d2d_factory_ = nullptr; }

    renderer_.FreeBuffer();
}

// 261111_0001 U1 (v0.10.7, audit D4/ISSUE-009): thread-safe seam. Stamps the
// monotonic generation (carried in WPARAM), fills the single-slot pending
// coordinates, then posts the wake-up. The kShowAtMessage handler only
// applies the show when the stamp still matches the pending slot - a
// request superseded by a newer show or invalidated by a Hide() (which
// empties the slot and bumps the generation) is dropped as stale.
bool DragIconWindow::RequestShowAt(HWND hwnd, int x, int y) {
    if (!hwnd) {
        return false;
    }
    // R1-D: BeginShow assigns the token AND publishes {token, coords} into the
    // slot as one locked unit, then we post OUTSIDE the lock. The slot is the
    // arbiter, so even a post reordered against a concurrent producer still
    // resolves latest-wins on the GUI thread.
    const uint64_t gen = s_drag_show_arbiter.BeginShow(x, y);
    // gen starts at 1 and is 64-bit (x64 target; WPARAM is pointer-sized),
    // so the stamp round-trips losslessly and ShouldApplyShowAt never
    // mistakes it for the "no pending show" zero sentinel.
    return ::PostMessageW(hwnd, kShowAtMessage,
                          static_cast<WPARAM>(gen), 0) == TRUE;
}

void DragIconWindow::ShowAt(int x, int y) {
    if (!hwnd_) return;

    // REQ-R10 (audit §3.4) thread-affinity guard: off the owning GUI thread,
    // marshal through the icon's own window queue (PostMessage, non-blocking for
    // the hook/worker caller). WndProc re-enters this method on the GUI thread,
    // where GetCurrentThreadId()==gui_thread_id_, so the draw runs inline with
    // no recursion.
    if (::GetCurrentThreadId() != gui_thread_id_) {
        RequestShowAt(hwnd_, x, y);
        return;
    }

    // REQ-R15 (audit §5 latent item 3): the LL mouse coordinates arriving here
    // are PHYSICAL pixels of the monitor under the cursor. Query that
    // monitor's effective DPI, scale the 32-DIP logical pill to its physical
    // size, resize the DIB + D2D target DPI accordingly (no-op while the icon
    // stays on one monitor), and clamp in the SAME physical units - the old
    // code mixed a DIP-sized constant (kSize) with physical monitor rects,
    // which offsets the icon by (scale-1)*size/2 on 150%/200% secondary
    // monitors and renders it blurry (DWM stretch) on unaware processes.
    const POINT pt_cursor = { x, y };
    const UINT dpi = emebalachat::ui::MonitorDpiAtPoint(pt_cursor);
    // 261128_0001: physical edge of the pill PLUS the shadow halo; the pill
    // itself stays kSize DIB, centered in this larger window.
    const int phys = emebalachat::ui::ScaleDipsToPixels(kSize + 2 * kShadowPadDip, dpi);
    EnsureBuffer(dpi, phys);

    // Multi-monitor aware bounds clamping (physical px vs physical work area)
    POINT pt = { x, y };
    HMONITOR hMon = ::MonitorFromPoint(pt, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi = {};
    mi.cbSize = sizeof(MONITORINFO);
    if (::GetMonitorInfoW(hMon, &mi)) {
        const POINT clamped = emebalachat::ui::ClampWindowOrigin(x, y, phys_size_, phys_size_, 4, mi.rcWork);
        x = clamped.x;
        y = clamped.y;
    }

    is_hovered_ = false;
    alpha_ = 230;

    ::SetWindowPos(hwnd_, HWND_TOPMOST, x, y, phys_size_, phys_size_, SWP_NOACTIVATE | SWP_SHOWWINDOW);
    visible_.store(true, std::memory_order_release);

    Render();
    UpdateLayered();
    StartFadeoutTimer();
}

void DragIconWindow::Hide() {
    if (!hwnd_) return;
    // 261111_0001 U1 (v0.10.7, audit D4/ISSUE-009) + fix-list round 2 G-10:
    // bump the show/hide generation and empty the pending show slot BEFORE any
    // marshal or teardown, so a kShowAtMessage posted before this Hide() but
    // processed after it (an inline GUI-thread hide bypasses the posted queue)
    // is dropped as stale instead of stranding a clickable icon at a dead
    // selection site. The bump returns this hide's TOKEN: the marshaled
    // kHideMessage carries it and the GUI-side handler re-invalidates ONLY
    // while that token is still current (CompleteHide below), so a BeginShow
    // issued after this request keeps its pending slot instead of having it
    // emptied by this hide's own drain.
    const uint64_t hide_token = s_drag_show_arbiter.Invalidate();
    // Same marshal rule as ShowAt: the ESC/outside-click dismiss paths call this
    // from the keyboard/mouse hook threads. SetWindowPos/ShowWindow/D2D must run
    // on the GUI thread. WndProc re-enters on the GUI thread (no recursion).
    if (::GetCurrentThreadId() != gui_thread_id_) {
        ::PostMessageW(hwnd_, kHideMessage, static_cast<WPARAM>(hide_token), 0);
        return;
    }
    HideWindow();
}

// 261111_0001 (v0.10.7) fix-list round 2, G-10: the GUI-side window teardown,
// factored out so Hide()'s inline path and CompleteHide()'s marshaled path
// share exactly one body and differ only in whether the arbiter is
// re-invalidated. Runs ON the GUI thread.
void DragIconWindow::HideWindow() {
    if (!visible_.load(std::memory_order_acquire)) return;
    StopFadeoutTimer();
    visible_.store(false, std::memory_order_release);
    is_hovered_ = false;
    ::ShowWindow(hwnd_, SW_HIDE);
}

// 261111_0001 (v0.10.7) fix-list round 2, G-10: GUI-thread completion of a
// marshaled hide. The old handler called Hide() again, which unconditionally
// invalidated the arbiter, so a BeginShow that landed while the message sat in
// the queue lost its pending slot (Hide -> pending=0 -> BeginShow -> pending=T
// -> drain -> pending=0 -> TryApply(T) false: the newer show was silently
// dropped). Re-invalidating only while THIS hide's token is still current
// keeps the newer show alive.
//
// F-2 (261111_0001 round 3): a superseded hide must not run the WINDOW
// teardown either. When a newer show already owns the slot (its
// kShowAtMessage was applied - drained out of FIFO order by a filtered pump,
// or applied inline on the GUI thread - so nothing is queued behind this
// stale hide), the old unconditional HideWindow() hid the icon the newer show
// had just placed, and no further show message was left to bring it back: a
// clickable drag icon vanished and the drag-release affordance with it. The
// old claim that "the newer show's own kShowAtMessage re-shows it" only holds
// while that message is still PENDING; it is false for this ordering. So: log
// the drop and leave the window exactly as the newer owner left it.
void DragIconWindow::CompleteHide(uint64_t hide_token) {
    if (!s_drag_show_arbiter.InvalidateIfCurrent(hide_token)) {
        DIAG_LOG("UI", "drag_icon_hide_dropped_stale hide_gen=%llu (a newer show owns the slot)",
                 static_cast<unsigned long long>(hide_token));
        return; // F-2: never tear down what a newer show already applied
    }
    // Still current: this hide owns the state, so the teardown is ours. The
    // already-hidden case stays a no-op through HideWindow()'s visible_ guard.
    HideWindow();
}

void DragIconWindow::StartFadeoutTimer() {
    if (hwnd_) {
        ::KillTimer(hwnd_, kTimerFadeout);
        ::SetTimer(hwnd_, kTimerFadeout, kFadeoutTimeoutMs, nullptr);
    }
}

void DragIconWindow::StopFadeoutTimer() {
    if (hwnd_) {
        ::KillTimer(hwnd_, kTimerFadeout);
    }
}

void DragIconWindow::Render() {
    if (!dc_render_target_) return;

    // REQ-R15: geometry stays authored in DIPs (kSize = 32 logical); the
    // render target DPI (set in EnsureBuffer/RebindRenderTarget) maps DIP ->
    // physical px. BindDC's rect must match the physical buffer.
    renderer_.Rebind(phys_size_, phys_size_, dpi_, /*set_dpi=*/false);

    dc_render_target_->BeginDraw();
    dc_render_target_->Clear(D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.0f));

    const auto& theme = ui::GetActiveTheme();
    const float p = static_cast<float>(kShadowPadDip);
    const float pill_radius = theme.badge_radius + 1.0f;

    // Outer rounded pill container (32x32 rounded icon pill), offset by the
    // shadow halo pad so the pill stays centered inside the larger window.
    D2D1_ROUNDED_RECT pill = D2D1::RoundedRect(
        D2D1::RectF(p + 1.0f, p + 1.0f,
                    p + static_cast<float>(kSize) - 1.0f,
                    p + static_cast<float>(kSize) - 1.0f),
        pill_radius, pill_radius
    );

    // 261128_0001 (designer-report.md §3): soft outer shadow from the shared
    // 3-pass DrawElevatedCard shadow layers. The helper also paints the base
    // card chrome; the pill fill below overpaints it with this surface's own
    // idle/hover treatment, so only the halo (plus the bezel/specular family
    // look) is new.
    ui::DrawElevatedCard(dc_render_target_, pill.rect, pill_radius, 1.0f, theme,
                         1.0f, p);

    ID2D1SolidColorBrush* bgBrush = nullptr;
    ID2D1SolidColorBrush* borderBrush = nullptr;

    // DESIGN-261029 (session 261029_0001): brand navy family instead of the
    // generic slate pill, so the drag icon reads as the same product as the
    // tooltip card; gold border + new warm-white top rim light (the shared
    // "seal" motif).
    if (is_hovered_) {
        dc_render_target_->CreateSolidColorBrush(ui::ColorFromHex(theme.surface_hover, 0.98f), &bgBrush);
        dc_render_target_->CreateSolidColorBrush(ui::ColorFromHex(theme.border_hover, theme.border_hover_alpha), &borderBrush);
    } else {
        dc_render_target_->CreateSolidColorBrush(ui::ColorFromHex(theme.surface_canvas, theme.surface_canvas_alpha), &bgBrush);
        dc_render_target_->CreateSolidColorBrush(ui::ColorFromHex(theme.border_outer, theme.border_outer_alpha), &borderBrush);
    }

    if (bgBrush) {
        dc_render_target_->FillRoundedRectangle(pill, bgBrush);
    }
    if (borderBrush) {
        dc_render_target_->DrawRoundedRectangle(pill, borderBrush, is_hovered_ ? 1.8f : 1.2f);
    }
    // R2-12c (FIX-B2): the top rim light moved AFTER the gold border and down
    // to y = 2.4f. Drawn first at y = 1.5f it was half-covered by the 1.2 DIP
    // idle border and COMPLETELY erased by the 1.8 DIP hover border (which
    // spans y = 0.1..1.9), and its x = 7.0f start reached 2 DIP into the
    // r = 8.0f corner arc. At y = 2.4f (line body 1.9..2.9) it sits just
    // inside the border in both states, and x = 9.0f is past the arc
    // (x ~= 4.5 at that height).
    if (bgBrush) {
        const float inner_r = (std::max)(1.0f, pill_radius - 1.0f);
        const D2D1_ROUNDED_RECT inner_pill = D2D1::RoundedRect(
            D2D1::RectF(p + 2.0f, p + 2.0f,
                        p + static_cast<float>(kSize) - 2.0f,
                        p + static_cast<float>(kSize) - 2.0f),
            inner_r, inner_r
        );
        bgBrush->SetColor(ui::ColorFromHex(theme.border_inner, theme.border_inner_alpha));
        dc_render_target_->DrawRoundedRectangle(inner_pill, bgBrush, 1.0f);




    }

    // Centered 1:1 squircle appicon (24x24 DIP centered in 32x32 container)
    D2D1_RECT_F logoRect = D2D1::RectF(p + 4.0f, p + 4.0f, p + 28.0f, p + 28.0f);

    if (logo_bitmap_) {
        dc_render_target_->DrawBitmap(
            logo_bitmap_,
            logoRect,
            1.0f,
            D2D1_BITMAP_INTERPOLATION_MODE_LINEAR
        );
    } else {
        DrawTabletLogoVector(dc_render_target_, logoRect, is_hovered_);
    }

    if (borderBrush) borderBrush->Release();
    if (bgBrush) bgBrush->Release();

    // R6 Phase 3 (audit item 4, plan §3.1 A3): device-lost recovery - an
    // unrecreated target after D2DERR_RECREATE_TARGET would keep EndDraw
    // failing and leave the drag icon permanently invisible after a driver
    // reset (the next ShowAt repaints on the recreated target).
    const HRESULT hr = dc_render_target_->EndDraw();
    if (IsRecoverableDeviceLost(hr)) {
        RecreateAfterDeviceLost();
    }
}

// R6 Phase 3 (audit item 4): recreate the single-threaded DC render target
// after a device-lost. RebindRenderTarget re-binds the existing DIB + DPI on
// the fresh target; the logo bitmap was created on the lost device and must
// be rebuilt.
void DragIconWindow::RecreateAfterDeviceLost() {
    DIAG_F("DRAG_ICON/DeviceLost/001: D2DERR_RECREATE_TARGET; recreating render target\n");
    renderer_.ReleaseTarget(&dc_render_target_);
    if (!d2d_factory_) {
        return; // Create() never finished; all render paths null-guard already
    }
    if (!renderer_.CreateTarget(d2d_factory_, &dc_render_target_)) {
        DIAG_F("DRAG_ICON/DeviceLost/002: render-target recreation failed; icon stays stale until next Create()\n");
        return;
    }
    RebindRenderTarget();
    LoadLogoBitmap();
}

void DragIconWindow::UpdateLayered() {
    // REQ-R15: blit the PHYSICAL buffer size (matches the DIB and window);
    // renderer_ performs the GetWindowRect-based ptDst + GetDC(nullptr) ULW
    // sequence identical to the previous inline code.
    renderer_.Present(hwnd_, phys_size_, phys_size_, alpha_);
}

LRESULT CALLBACK DragIconWindow::WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    auto* pThis = reinterpret_cast<DragIconWindow*>(::GetWindowLongPtrW(hwnd, GWLP_USERDATA));

    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
        pThis = static_cast<DragIconWindow*>(cs->lpCreateParams);
        ::SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(pThis));
        return ::DefWindowProcW(hwnd, msg, wParam, lParam);
    }

    if (!pThis) {
        return ::DefWindowProcW(hwnd, msg, wParam, lParam);
    }

    switch (msg) {
        // REQ-R10 (audit §3.4): ShowAt marshaled from the mouse-hook thread via
        // RequestShowAt()/PostMessageW. This case runs on the GUI thread that
        // owns the single-threaded D2D render target, curing D2DERR_WRONG_THREAD.
        // 261111_0001 U1 (v0.10.7): payload contract in drag_icon.hpp - WPARAM
        // is the generation stamp, the coordinates come from the pending slot.
        case DragIconWindow::kShowAtMessage: {
            // 261111_0001 U1 (v0.10.7, audit D4/ISSUE-009, R1-D): WPARAM carries
            // the RequestShowAt generation stamp; the coordinates come from the
            // arbiter's single slot. TryApply decides staleness AND copies the
            // coords out under ONE lock, so a stamp that no longer matches the
            // slot (posted before a Hide(), superseded by a newer show, or
            // forged) is dropped and can neither resurrect the icon nor tear (x2,y1).
            const uint64_t stamped = static_cast<uint64_t>(wParam);
            int show_x = 0;
            int show_y = 0;
            if (!s_drag_show_arbiter.TryApply(stamped, show_x, show_y)) {
                return 0;
            }
            pThis->ShowAt(show_x, show_y);
            return 0;
        }

        case DragIconWindow::kHideMessage: {
            // G-10 (fix-list round 2): the WPARAM stamp identifies the hide this
            // message services. CompleteHide re-invalidates the arbiter only while
            // that generation is still current, so a newer BeginShow that landed
            // while this message sat in the queue keeps its pending slot (the old
            // unconditional Hide() re-entry here emptied it and dropped the newer
            // icon).
            // WPARAM==0 is never a real hide token (tokens start at 1), so a
            // token-less post is an unconditional legacy hide: only the
            // production Hide() seam posts, and it always stamps the token.
            const uint64_t hide_token = static_cast<uint64_t>(wParam);
            if (hide_token == 0) {
                pThis->HideWindow();
            } else {
                pThis->CompleteHide(hide_token);
            }
            return 0;
        }

        case WM_MOUSEACTIVATE:
            // Return MA_NOACTIVATE so clicking the drag icon does not take focus
            // from the target window where text is currently selected.
            return MA_NOACTIVATE;

        case WM_SETCURSOR:
            ::SetCursor(::LoadCursorW(nullptr, MAKEINTRESOURCEW(32649)));
            return TRUE;

        case WM_MOUSEMOVE: {
            if (!pThis->is_hovered_) {
                pThis->is_hovered_ = true;
                pThis->StopFadeoutTimer();
                pThis->Render();
                pThis->UpdateLayered();

                TRACKMOUSEEVENT tme = {};
                tme.cbSize = sizeof(TRACKMOUSEEVENT);
                tme.dwFlags = TME_LEAVE;
                tme.hwndTrack = hwnd;
                ::TrackMouseEvent(&tme);
            }
            return 0;
        }

        case WM_MOUSELEAVE: {
            pThis->is_hovered_ = false;
            pThis->StartFadeoutTimer();
            pThis->Render();
            pThis->UpdateLayered();
            return 0;
        }

        case WM_LBUTTONUP: {
            POINT pt = {};
            ::GetCursorPos(&pt);
            auto cb = pThis->click_cb_;
            pThis->Hide();
            if (cb) {
                cb(pt.x, pt.y);
            }
            return 0;
        }

        case WM_TIMER: {
            if (wParam == kTimerFadeout) {
                pThis->Hide();
                return 0;
            }
            break;
        }

        case WM_PAINT: {
            PAINTSTRUCT ps = {};
            ::BeginPaint(hwnd, &ps);
            ::EndPaint(hwnd, &ps);
            if (pThis->IsVisible()) {
                pThis->Render();
                pThis->UpdateLayered();
            }
            return 0;
        }

        case WM_DESTROY:
            return 0;
    }

    return ::DefWindowProcW(hwnd, msg, wParam, lParam);
}

} // namespace emebalachat
