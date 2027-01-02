#include "drag_icon.hpp"
#include "accessibility_bridge.hpp" // 270101 WAVE-B: overlay UIA text element
#include "diag_logger.hpp"
#include "asset_loader.hpp"
#include "dpi.hpp"
#include "theme.hpp"
#include "i18n.hpp"
#include "icons.hpp" // 261227 2C: round-cap AddSwap geometry for the vector glyph
#include "explain_popover_window.hpp" // 261226_0001 Wave 2 Unit E: ui::DrawExplainIcon

#include <commctrl.h>
#include <cwchar>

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

// 261228 P2 #5: the hover half the cached DIB was rasterized with. The Explain
// tint and the per-half glyph colours read hovered_action_ directly, so a direct
// Translate <-> Explain crossing between two already-hovered halves changes no
// frame value at all and the shape gate in AdvanceAnimation never repaints.
// One icon window per process (see s_drag_show_arbiter), so the stamp lives here.
DragBarAction s_rendered_hovered_action = DragBarAction::None;

// 261226_0001 Wave 2 Unit E: the two button glyphs live in one place so the
// hover tooltip text and the render branch cannot drift.
constexpr int kExplainIconDip = 18;         // crisp vector glyph box
constexpr float kExplainIconStrokeDip = 1.6f;
} // namespace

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

    // 261226_0001 Wave 2 Unit E (blueprint §2.2): layout_ carries the exact
    // window size for the current 4-state toggle pair (48x48 single, 81x48
    // dual, 0x0 hidden). The window is created at the planned size.
    const int win_w = static_cast<int>(layout_.window_width_dip);
    const int win_h = static_cast<int>(layout_.window_height_dip);

    hwnd_ = ::CreateWindowExW(
        WS_EX_LAYERED | WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
        kDragIconClassName,
        L"Emebala Chat Drag Icon",
        WS_POPUP,
        -100, -100, win_w > 0 ? win_w : 48, win_h > 0 ? win_h : 48,
        nullptr, nullptr, hInstance_, this
    );

    if (!hwnd_) {
        return false;
    }

    // 270101 WAVE-B: name the enabled drag action pair for screen readers.
    ui::a11y::InstallTextElement(hwnd_, [this]() -> std::wstring {
        std::wstring name;
        if (translate_enabled_) {
            name = I18n::Get(StringId::DragActionTranslate);
        }
        if (explain_enabled_ && explain_allowed_) {
            if (!name.empty()) name += L", ";
            name += I18n::Get(StringId::DragActionExplain);
        }
        return name;
    });

    // REQ-R15: initial DIB + render-target binding at the default (96 dpi)
    // geometry; ShowAt() re-scales to the monitor the icon actually lands on.
    // 261128_0001: the window carries the pill plus the 8 DIP shadow halo.
    EnsureBuffer(dpi_, emebalachat::ui::ScaleDipsToPixels(
        static_cast<int>(layout_.window_width_dip), dpi_),
        emebalachat::ui::ScaleDipsToPixels(
            static_cast<int>(layout_.window_height_dip), dpi_));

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

    // 261227 2C: the animation clock is this window's ONE scheduler, attached
    // the moment the HWND exists so a ShowAt in the same tick can register.
    animation_scheduler_.Attach(hwnd_);
    // Every curve starts at rest: an unhovered, fully opaque, unscaled bar. The
    // zero-length Starts also make the Tween defaults explicit (a default Tween
    // reports 0, which is the right alpha only by accident).
    alpha_tween_.Start(kEntryAlpha, kEntryAlpha, 0.0f);
    hover_tween_.Start(0.0f, 0.0f, 0.0f);
    press_tween_.Start(0.0f, 0.0f, 0.0f);
    slide_tween_.Start(0.0f, 0.0f, 0.0f);
    fade_scale_tween_.Start(1.0f, 1.0f, 0.0f);

    // 261226_0001 Wave 2 Unit E: the non-activating native hover tooltip
    // ("번역" / "설명"). Fail-soft: a creation failure only loses the hint.
    CreateHoverTooltip();

    return true;
}

// 261226_0001 Wave 2 Unit E: create the native TOOLTIPS_CLASSW companion.
// TTS_ALWAYSTIP | TTS_NOPREFIX per blueprint §2.2; the tooltip window itself
// is WS_EX_NOACTIVATE + WS_EX_TOOLWINDOW so hovering never steals activation
// from the text source (the bar's whole MA_NOACTIVATE contract).
void DragIconWindow::CreateHoverTooltip() {
    if (!hwnd_ || tooltip_hwnd_) return;
    HWND tip = ::CreateWindowExW(
        WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
        TOOLTIPS_CLASSW, nullptr,
        WS_POPUP | TTS_ALWAYSTIP | TTS_NOPREFIX,
        CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT,
        hwnd_, nullptr, hInstance_, nullptr);
    if (!tip) return;
    tooltip_hwnd_ = tip;
    ::SendMessageW(tooltip_hwnd_, TTM_SETMAXTIPWIDTH, 0, 360);
    ::SendMessageW(tooltip_hwnd_, TTM_SETDELAYTIME, TTDT_INITIAL, 400);
    ::SendMessageW(tooltip_hwnd_, TTM_SETDELAYTIME, TTDT_AUTOPOP, 4000);
    TOOLINFOW ti = {};
    ti.cbSize = sizeof(TOOLINFOW);
    ti.uFlags = TTF_IDISHWND | TTF_SUBCLASS;
    ti.hwnd = hwnd_;
    ti.uId = reinterpret_cast<UINT_PTR>(hwnd_);
    // 261227 FR-3 F-02: point at the stable member buffer (zero-initialized
    // empty text), not a literal - TTM_ADDTOOLW stores the pointer.
    ti.lpszText = tooltip_text_;
    // TTF_SUBCLASS + TTF_IDISHWND: the tooltip subclasses OUR window and
    // answers WM_MOUSEMOVE/WM_LBUTTONDOWN itself; the rect is the full client.
    ::GetClientRect(hwnd_, &ti.rect);
    tooltip_added_ = ::SendMessageW(tooltip_hwnd_, TTM_ADDTOOLW, 0,
                                    reinterpret_cast<LPARAM>(&ti)) != FALSE;
    if (!tooltip_added_) {
        ::DestroyWindow(tooltip_hwnd_);
        tooltip_hwnd_ = nullptr;
    }
}

// 261226_0001 Wave 2 Unit E: swap the hover tooltip text when the hovered
// half changes. Empty text over the halo/divider keeps the hint silent there.
void DragIconWindow::UpdateHoverTooltip(DragBarAction action) {
    if (!tooltip_hwnd_ || !tooltip_added_ || action == tooltip_action_) return;
    tooltip_action_ = action;
    std::wstring text;
    if (action == DragBarAction::Translate) {
        text = I18n::Get(StringId::DragActionTranslate);
    } else if (action == DragBarAction::Explain) {
        text = I18n::Get(StringId::DragActionExplain);
    }
    // 261227 FR-3 F-02: TTM_UPDATETIPTEXTW stores the lpszText POINTER
    // (KB Q133257; Wine copies it, classic comctl32 keeps it). Copy the
    // resolved text into the member buffer instead of handing the control
    // the c_str() of a function-local std::wstring, which died on return
    // (mirrors AboutWindow::ShowRowTooltip's documented member buffer).
    ::wcsncpy_s(tooltip_text_, text.c_str(), _TRUNCATE);
    TOOLINFOW ti = {};
    ti.cbSize = sizeof(TOOLINFOW);
    ti.uFlags = TTF_IDISHWND;
    ti.hwnd = hwnd_;
    ti.uId = reinterpret_cast<UINT_PTR>(hwnd_);
    ti.lpszText = tooltip_text_;
    ::SendMessageW(tooltip_hwnd_, TTM_UPDATETIPTEXTW, 0, reinterpret_cast<LPARAM>(&ti));
    // TTM_ACTIVATE(false) over the inert halo/divider so a stale hint never
    // pops over the shadow; re-enabled the moment a button is hovered.
    ::SendMessageW(tooltip_hwnd_, TTM_ACTIVATE, action != DragBarAction::None ? TRUE : FALSE, 0);
}

// REQ-R15: (re)allocate the 32-bit top-down DIB for phys_w x phys_h physical
// pixels and remember the monitor DPI so Render() can set the matching D2D
// DPI transform. Cheap no-op while geometry is unchanged (the common case:
// rapid ShowAt moves on one monitor).
void DragIconWindow::EnsureBuffer(UINT dpi, int phys_w, int phys_h) {
    // 261227 P2-07: reject degenerate geometry before DIB allocation.
    if (phys_w <= 0 || phys_h <= 0) return;
    if (renderer_.has_bitmap() && dpi == dpi_ && phys_w == phys_w_ && phys_h == phys_h_) {
        return;
    }
    dpi_ = dpi;
    phys_w_ = phys_w;
    phys_h_ = phys_h;

    // REF-3.6: DIB (re)creation owned by the shared renderer. bind=false keeps
    // this site's original ordering: the buffer is freed/recreated first, then
    // RebindRenderTarget() re-attaches the target (BindDC + SetDpi) at the new
    // geometry.
    renderer_.ReallocateBuffer(phys_w_, phys_h_, dpi_, /*bind=*/false);
    RebindRenderTarget();
}

void DragIconWindow::RebindRenderTarget() {
    // Render target DPI = monitor DPI: all DIP-authored geometry in Render()
    // then rasterizes 1:1 into the physical-pixel DIB (crisp at 150%/200%).
    // (The original ran SetDpi after BindDC; both are pure state setters, so
    // the shared Rebind's order is not observable.)
    renderer_.Rebind(phys_w_, phys_h_, dpi_, /*set_dpi=*/true);
}

void DragIconWindow::LoadLogoBitmap() {
    if (!dc_render_target_) return;
    if (logo_bitmap_) {
        logo_bitmap_->Release();
        logo_bitmap_ = nullptr;
    }
    // 261227 2C (§3.3-C item 6): the vector fallback glyph is a device resource
    // too, so it is rebaked next to the logo bitmap (Create + every device-lost
    // recreate). AddSwap authors the two anti-parallel arrows with round caps
    // and round joins, replacing the notched line-by-line pseudo-icon.
    if (swap_geometry_) {
        swap_geometry_->Release();
        swap_geometry_ = nullptr;
    }
    if (d2d_factory_) {
        (void)ui::icons::BakeIcon(d2d_factory_, ui::icons::IconKind::Swap, &swap_geometry_);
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
    // 261227 2C: the scheduler dies before the HWND it timers on.
    StopAnimation();
    animation_scheduler_.Detach();
    if (tooltip_hwnd_) {
        ::DestroyWindow(tooltip_hwnd_);
        tooltip_hwnd_ = nullptr;
        tooltip_added_ = false;
    }
    if (hwnd_) {
        StopFadeoutTimer();
        ::SetWindowLongPtrW(hwnd_, GWLP_USERDATA, 0);
        ::DestroyWindow(hwnd_);
        hwnd_ = nullptr;
    }

    if (logo_bitmap_) { logo_bitmap_->Release(); logo_bitmap_ = nullptr; }
    if (swap_geometry_) { swap_geometry_->Release(); swap_geometry_ = nullptr; }
    renderer_.ReleaseTarget(&dc_render_target_);
    if (d2d_factory_) { d2d_factory_->Release(); d2d_factory_ = nullptr; }

    renderer_.FreeBuffer();
}

// 261226_0001 Wave 2 Unit E (blueprint §2.2, 4-state truth table): apply the
// (translate_enabled, explain_enabled) pair. Both false plans a 0x0 bar that
// ShowAt refuses to spawn. A live bar is re-measured and repainted in place so
// a runtime toggle never leaves a stale 48/81-wide window behind.
void DragIconWindow::SetBarModes(bool translate_enabled, bool explain_enabled) {
    translate_enabled_ = translate_enabled;
    explain_enabled_ = explain_enabled;
    SetExplainAllowed(explain_allowed_);
}

void DragIconWindow::SetExplainAllowed(bool allowed) {
    explain_allowed_ = allowed;
    const DragBarLayout next = PlanDragBarLayout(
        translate_enabled_, explain_enabled_ && explain_allowed_);
    const bool was_dual = layout_.dual;
    // The four flags are recoverable from the planned rects: a non-zero
    // translate/explain rect IS the enable bit, and dual is the both-on case.
    const bool next_translate = next.translate_rect_dip.right_dip > next.translate_rect_dip.left_dip;
    const bool next_explain = next.explain_rect_dip.right_dip > next.explain_rect_dip.left_dip;
    const bool cur_translate = layout_.translate_rect_dip.right_dip > layout_.translate_rect_dip.left_dip;
    const bool cur_explain = layout_.explain_rect_dip.right_dip > layout_.explain_rect_dip.left_dip;
    const bool same = next_translate == cur_translate && next_explain == cur_explain;
    layout_ = next;
    hovered_action_ = DragBarAction::None;
    if (same || !hwnd_) return;
    ui::a11y::NotifyTextChanged(hwnd_);
    if (layout_.window_width_dip <= 0.0f) {
        Hide();
        return;
    }
    if (!visible_.load(std::memory_order_acquire)) return;
    const UINT dpi = dpi_;
    const int pw = emebalachat::ui::ScaleDipsToPixels(
        static_cast<int>(layout_.window_width_dip), dpi);
    const int ph = emebalachat::ui::ScaleDipsToPixels(
        static_cast<int>(layout_.window_height_dip), dpi);
    EnsureBuffer(dpi, pw, ph);
    RECT cur = {};
    ::GetWindowRect(hwnd_, &cur);
    ::SetWindowPos(hwnd_, HWND_TOPMOST, cur.left, cur.top, pw, ph,
                   SWP_NOACTIVATE);
    if (was_dual != layout_.dual) {
        DIAG_LOG("UI", "drag_icon_bar_mode dual=%d w=%d h=%d",
                 layout_.dual ? 1 : 0, static_cast<int>(layout_.window_width_dip),
                 static_cast<int>(layout_.window_height_dip));
    }
    // 261227 P1-06: resize hidden, render, present, then show.
    if (!Render()) return;
    UpdateLayered();
    ::SetWindowPos(hwnd_, nullptr, 0, 0, 0, 0,
                   SWP_NOACTIVATE | SWP_SHOWWINDOW | SWP_NOMOVE | SWP_NOSIZE);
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

    // 261226_0001 Wave 2 Unit E (blueprint §2.2 4-state truth table): both
    // toggles off plans a 0x0 bar - it never spawns.
    if (layout_.window_width_dip <= 0.0f || layout_.window_height_dip <= 0.0f) {
        DIAG_LOG("UI", "drag_icon_show_skipped: bar has no enabled action");
        return;
    }

    // REQ-R15 (audit §5 latent item 3): the LL mouse coordinates arriving here
    // are PHYSICAL pixels of the monitor under the cursor. Query that
    // monitor's effective DPI, scale the planned bar (48x48 or 81x48 DIP) to
    // its physical size, resize the DIB + D2D target DPI accordingly (no-op
    // while the icon stays on one monitor), and clamp in the SAME physical
    // units.
    const POINT pt_cursor = { x, y };
    const UINT dpi = emebalachat::ui::MonitorDpiAtPoint(pt_cursor);
    const int phys_w = emebalachat::ui::ScaleDipsToPixels(
        static_cast<int>(layout_.window_width_dip), dpi);
    const int phys_h = emebalachat::ui::ScaleDipsToPixels(
        static_cast<int>(layout_.window_height_dip), dpi);
    EnsureBuffer(dpi, phys_w, phys_h);

    // Multi-monitor aware bounds clamping (physical px vs physical work area)
    POINT pt = { x, y };
    HMONITOR hMon = ::MonitorFromPoint(pt, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi = {};
    mi.cbSize = sizeof(MONITORINFO);
    if (::GetMonitorInfoW(hMon, &mi)) {
        const POINT clamped = emebalachat::ui::ClampWindowOrigin(x, y, phys_w_, phys_h_, 4, mi.rcWork);
        x = clamped.x;
        y = clamped.y;
    }

    hovered_action_ = DragBarAction::None;
    tooltip_action_ = DragBarAction::None;
    tracking_mouse_ = false;
    alpha_ = static_cast<BYTE>(kEntryAlpha);
    // 261227 2C (§3.3-C): every show restarts the spring pop-in and cancels an
    // in-flight auto-fadeout instantly (fading_out_ + both fade curves reset).
    BeginEntryAnimation();

    ::SetWindowPos(hwnd_, HWND_TOPMOST, x, y, phys_w_, phys_h_, SWP_NOACTIVATE);
    // 261227 P1-06: DWM sees the completed DIB on the first visible frame.
    // 261227 2C: the +6 DIP slide lives inside that DIB (see Render), so this
    // present is at the exact ShowAt position and the window origin never moves.
    if (!Render()) return;
    PresentFrameAt();
    ::SetWindowPos(hwnd_, nullptr, 0, 0, 0, 0,
                   SWP_NOACTIVATE | SWP_SHOWWINDOW | SWP_NOMOVE | SWP_NOSIZE);
    visible_.store(true, std::memory_order_release);
    ui::a11y::NotifyTextChanged(hwnd_);
    StartFadeoutTimer();
    EnsureAnimation();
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

// 261230: bounded wait until the icon window is actually off screen, the
// drag-bar mirror of TooltipWindow::WaitForCardHidden. Hide() called from a
// worker thread only posts kHideMessage, so poll IsWindowVisible until the GUI
// thread drains it; false means the icon is STILL visible at the deadline
// (the caller skips a capture that would otherwise include our own bar).
bool DragIconWindow::WaitForHidden(unsigned timeout_ms) {
    if (!hwnd_) return true;
    constexpr unsigned kStepMs = 10;
    for (unsigned waited = 0;; waited += kStepMs) {
        if (!::IsWindowVisible(hwnd_)) return true;
        if (waited >= timeout_ms) return false;
        ::Sleep(kStepMs);
    }
}

// 261111_0001 (v0.10.7) fix-list round 2, G-10: the GUI-side window teardown,
// factored out so Hide()'s inline path and CompleteHide()'s marshaled path
// share exactly one body and differ only in whether the arbiter is
// re-invalidated. Runs ON the GUI thread.
void DragIconWindow::HideWindow() {
    if (!visible_.load(std::memory_order_acquire)) return;
    StopFadeoutTimer();
    // 261227 2C: a real hide ends the choreography immediately (no fade), so
    // the scheduler stops and the next show starts from a clean entry state.
    StopAnimation();
    fading_out_ = false;
    press_tween_.Start(0.0f, 0.0f, 0.0f);
    visible_.store(false, std::memory_order_release);
    hovered_action_ = DragBarAction::None;
    tracking_mouse_ = false;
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

// ---- 261227 2C (design animation audit §3.3-C): overlay choreography -------
//
// One beat table drives the whole surface:
//   entry   pop_scale_ 0.72->1.0 (zeta 0.72 springs ~4% past its own travel,
//           i.e. a ~1% scale peak, and is visually at rest by ~160ms) +
//           alpha 0->230 (120ms) + slide +6->0 DIP (180ms);
//   hover   hover_scale_ 1.0<->1.045 (k=460, zeta=0.85) + 110ms wash;
//   press   composed scale dips to 0.94 over 70ms;
//   fade    alpha 230->0 and scale 1.0->0.90 over 220ms EaseInCubic.
// Every curve is a value type from motion.hpp, so one SyncFrameValues() folds
// them into the frame fields and one PresentFrameAt() commits them.

void DragIconWindow::BeginEntryAnimation() {
    fading_out_ = false;
    pop_scale_.ResetTo(kPopStartScale, 0.0f, 1.0f);
    hover_scale_.ResetTo(1.0f, 0.0f, 1.0f);
    alpha_tween_.Start(0.0f, kEntryAlpha, kEntryAlphaSeconds, ui::motion::Easing::kOutCubic);
    slide_tween_.Start(kEntrySlideDip, 0.0f, kEntrySlideSeconds, ui::motion::Easing::kOutCubic);
    hover_tween_.Start(0.0f, 0.0f, 0.0f);
    press_tween_.Start(0.0f, 0.0f, 0.0f);
    fade_scale_tween_.Start(1.0f, 1.0f, 0.0f);
    if (ui::motion::ReducedMotionEnabled()) {
        pop_scale_.SnapToTarget();
        hover_scale_.SnapToTarget();
    }
    // Force the entry Render(): the caller must not blit the previous show's
    // pixels at the new geometry.
    rendered_scale_ = -1.0f;
    rendered_wash_ = -1.0f;
    rendered_lift_dip_ = -1.0f;
    rendered_slide_dip_ = -1.0f;
    s_rendered_hovered_action = DragBarAction::None;
    SyncFrameValues();
}

void DragIconWindow::SyncFrameValues() {
    const float press = ui::motion::Lerp(1.0f, kPressScale, ui::motion::Clamp01(press_tween_.Value()));
    frame_scale_ = pop_scale_.Position() * hover_scale_.Position() * press *
                   fade_scale_tween_.Value();
    frame_wash_ = ui::motion::Clamp01(hover_tween_.Value());
    frame_lift_dip_ = kGlyphLiftDip * frame_wash_;
    frame_slide_dip_ = slide_tween_.Value();
    frame_alpha_ = alpha_tween_.Value();
}

void DragIconWindow::EnsureAnimation() {
    if (!hwnd_) return;
    if (ui::motion::ReducedMotionEnabled()) {
        // Zero timers: snap every curve and commit one final frame. The 220ms
        // fade becomes an instant hide, matching the reduced-motion contract.
        pop_scale_.SnapToTarget();
        hover_scale_.SnapToTarget();
        (void)alpha_tween_.Update(0.0f); // Tween::Update snaps under reduced motion
        (void)hover_tween_.Update(0.0f);
        (void)press_tween_.Update(0.0f);
        (void)slide_tween_.Update(0.0f);
        (void)fade_scale_tween_.Update(0.0f);
        SyncFrameValues();
        if (visible_.load(std::memory_order_acquire)) {
            if (Render()) {
                PresentFrameAt();
            }
        }
        return;
    }
    if (animation_id_ != ui::AnimationScheduler::kInvalidId) return;
    animation_id_ = animation_scheduler_.Register(
        [this](float dt_seconds) { AdvanceAnimation(dt_seconds); });
}

void DragIconWindow::StopAnimation() {
    if (animation_id_ == ui::AnimationScheduler::kInvalidId) return;
    const int id = animation_id_;
    animation_id_ = ui::AnimationScheduler::kInvalidId;
    animation_scheduler_.Unregister(id);
}

void DragIconWindow::AdvanceAnimation(float dt_seconds) {
    if (ui::motion::ReducedMotionEnabled()) {
        pop_scale_.SnapToTarget();
        hover_scale_.SnapToTarget();
        (void)alpha_tween_.Update(0.0f);
        (void)hover_tween_.Update(0.0f);
        (void)press_tween_.Update(0.0f);
        (void)slide_tween_.Update(0.0f);
        (void)fade_scale_tween_.Update(0.0f);
    } else {
        pop_scale_.Update(dt_seconds);
        hover_scale_.Update(dt_seconds);
        (void)alpha_tween_.Update(dt_seconds);
        (void)hover_tween_.Update(dt_seconds);
        (void)press_tween_.Update(dt_seconds);
        (void)slide_tween_.Update(dt_seconds);
        (void)fade_scale_tween_.Update(dt_seconds);
    }
    SyncFrameValues();

    if (fading_out_ && alpha_tween_.Settled()) {
        HideWindow(); // SW_HIDE + StopAnimation(); the fade never leaves the DIB up
        return;
    }
    if (visible_.load(std::memory_order_acquire)) {
        // Only a changed scale/wash/lift/slide or hovered half needs D2D work;
        // an alpha-only frame stays one compositor blit (zero redraws). The
        // threshold is sub-pixel at 200% DPI (0.007 DIP), so the ring-down tail
        // of the pop spring stops repainting long before it is at rest.
        const auto changed = [](float a, float b) {
            return std::fabs(a - b) > 1.5e-3f;
        };
        const bool shape_changed = changed(frame_scale_, rendered_scale_) ||
                                   changed(frame_wash_, rendered_wash_) ||
                                   changed(frame_lift_dip_, rendered_lift_dip_) ||
                                   changed(frame_slide_dip_, rendered_slide_dip_) ||
                                   // 261228 P2 #5: the Explain tint / glyph
                                   // colours follow the hovered half, not the
                                   // tweened wash.
                                   s_rendered_hovered_action != hovered_action_;
        if (shape_changed && !Render()) {
            StopAnimation();
            return;
        }
        PresentFrameAt();
    }
    if (AnimationSettled()) {
        StopAnimation();
    }
}

bool DragIconWindow::AnimationSettled() const {
    return !fading_out_ && pop_scale_.Settled() && hover_scale_.Settled() &&
           hover_tween_.Settled() && press_tween_.Settled() && slide_tween_.Settled() &&
           fade_scale_tween_.Settled() && alpha_tween_.Settled();
}

bool DragIconWindow::PresentFrameAt() {
    if (!hwnd_ || !renderer_.has_bitmap() || phys_w_ <= 0 || phys_h_ <= 0) return false;
    RECT rc = {};
    if (!::GetWindowRect(hwnd_, &rc)) return false;
    // 261227 2C (R10 fix): the entry slide lives INSIDE the DIB, so every frame
    // presents at the window's own origin. UpdateLayeredWindow's ptDst is
    // therefore the exact ShowAt position on every frame, never origin+slide.
    const POINT pt = { rc.left, rc.top };
    const float clamped_alpha = ui::motion::Clamp(frame_alpha_, 0.0f, 255.0f);
    alpha_ = static_cast<BYTE>(clamped_alpha + 0.5f);
    return renderer_.PresentAt(hwnd_, pt, static_cast<UINT>(phys_w_),
                               static_cast<UINT>(phys_h_), alpha_);
}

void DragIconWindow::StartFadeOut() {
    if (!visible_.load(std::memory_order_acquire) || fading_out_) return;
    StopFadeoutTimer();
    // Reduced motion: the 220ms fade collapses into the instant hide the audit
    // asks for (0 timers), never a blank-but-visible DIB.
    if (ui::motion::ReducedMotionEnabled()) {
        HideWindow();
        return;
    }
    fading_out_ = true;
    alpha_tween_.Start(alpha_tween_.Value(), 0.0f, kFadeOutSeconds, ui::motion::Easing::kInCubic);
    fade_scale_tween_.Start(fade_scale_tween_.Value(), kFadeOutScale, kFadeOutSeconds,
                            ui::motion::Easing::kInCubic);
    hover_tween_.Start(hover_tween_.Value(), 0.0f, kFadeOutSeconds, ui::motion::Easing::kInCubic);
    hover_scale_.SetTarget(1.0f);
    EnsureAnimation();
}

// A hover or a press that lands while the 220ms auto-fade is in flight takes
// the surface back to full presence in one 110ms breath instead of finishing
// the fade and hiding under the user's cursor.
void DragIconWindow::CancelFadeOut() {
    if (!fading_out_) return;
    fading_out_ = false;
    alpha_tween_.Start(alpha_tween_.Value(), kEntryAlpha, kHoverWashSeconds,
                      ui::motion::Easing::kOutCubic);
    fade_scale_tween_.Start(fade_scale_tween_.Value(), 1.0f, kHoverWashSeconds,
                            ui::motion::Easing::kOutCubic);
}

void DragIconWindow::ReleasePress() {
    // 261227 FR-W2-A (RW2-1-01): a SETTLED press tween is not "no press" -
    // the 70ms ramp settles AT kPressScale, so the old Settled() early-return
    // swallowed every release that landed after it (leave / halo release /
    // capture-lost) and froze the bar at the 0.94 dip; under reduced motion
    // Tween::Start snaps to the target, so every press dipped and stayed.
    // Release on every exit path whenever a press component is still showing;
    // EnsureAnimation() snaps it straight back to 1.0 under reduced motion.
    const float pressed = press_tween_.Value();
    if (pressed <= 0.0f) return; // nothing pressed: composed scale is already 1.0
    press_tween_.Start(pressed, 0.0f, kPressSeconds, ui::motion::Easing::kOutCubic);
    EnsureAnimation();
}

bool DragIconWindow::Render(bool reentry_allowed) {
    if (!dc_render_target_ || phys_w_ <= 0 || phys_h_ <= 0 || !renderer_.has_bitmap()) return false;

    // REQ-R15: geometry stays authored in DIPs; the render target DPI (set in
    // EnsureBuffer/RebindRenderTarget) maps DIP -> physical px. BindDC's rect
    // must match the physical buffer.
    renderer_.Rebind(phys_w_, phys_h_, dpi_, /*set_dpi=*/false);

    dc_render_target_->BeginDraw();
    dc_render_target_->Clear(D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.0f));

    const auto& theme = ui::GetActiveTheme();
    const float p = static_cast<float>(kShadowPadDip);
    const float pill_radius = theme.badge_radius + 1.0f;
    const DragBarLayout& bar = layout_;
    const bool any_hover = hovered_action_ != DragBarAction::None;
    // 261227 2C (§3.3-C): the hover wash is animated, so colour, border weight
    // and the glyph lift all read the tweened progress; any_hover above stays
    // the *target* of the same state machine (the pinned border expression).
    const float wash = ui::motion::Clamp01(frame_wash_);

    // 261227 2C (§3.3-C): the whole card is scaled about the bar centre and
    // translated by the entry slide INSIDE the constant-size DIB, so no frame
    // reallocates the buffer and UpdateLayeredWindow never moves the window
    // origin (R10's ShowAt coordinates stay exact).
    D2D1_MATRIX_3X2_F saved_transform = D2D1::Matrix3x2F::Identity();
    const bool scaled = std::fabs(frame_scale_ - 1.0f) > 1e-4f;
    const bool slid = std::fabs(frame_slide_dip_) > 1e-4f;
    if (scaled || slid) {
        dc_render_target_->GetTransform(&saved_transform);
        D2D1_MATRIX_3X2_F frame_transform =
            D2D1::Matrix3x2F::Translation(0.0f, frame_slide_dip_);
        if (scaled) {
            const D2D1_POINT_2F center =
                D2D1::Point2F(bar.window_width_dip * 0.5f, bar.window_height_dip * 0.5f);
            frame_transform =
                frame_transform * D2D1::Matrix3x2F::Scale(frame_scale_, frame_scale_, center);
        }
        dc_render_target_->SetTransform(frame_transform * saved_transform);
    }

    // Outer rounded pill container covering the planned bar rect, inset 1 DIP
    // exactly like the v0.10.13 translate-only pill ([p+1, p+31]). In dual
    // mode the rect spans both buttons plus the divider: [9, 9 .. 72, 39].
    D2D1_ROUNDED_RECT pill = D2D1::RoundedRect(
        D2D1::RectF(bar.bar_rect_dip.left_dip + 1.0f, bar.bar_rect_dip.top_dip + 1.0f,
                    bar.bar_rect_dip.right_dip - 1.0f, bar.bar_rect_dip.bottom_dip - 1.0f),
        pill_radius, pill_radius
    );

    // 261227 2C (§3.3-C): the pop-in overshoot multiplies every edge by s > 1,
    // moving the outermost point out by at most (s - 1) * half_w. Shrinking the
    // shadow spread by exactly that keeps the halo inside the halo pad, so the
    // overshoot still clips at 0.0 DIP. The entry slide pushes the card down by
    // up to +6 DIP inside the same DIB, so the pad gives that back too (the
    // slide is <= pad, so the remaining spread is never negative).
    const float overshoot = (frame_scale_ > 1.0f)
                                ? (frame_scale_ - 1.0f) * bar.window_width_dip * 0.5f
                                : 0.0f;
    const float slide_inset = (frame_slide_dip_ > 0.0f) ? frame_slide_dip_ : 0.0f;
    const float shadow_pad = (std::max)(0.0f, p - overshoot - slide_inset);

    // 261128_0001 (designer-report.md §3): shared elevated-card shadow and
    // chrome own the idle surface, micro-gradient, and specular rim.
    ui::DrawElevatedCard(dc_render_target_, pill.rect, pill_radius, 1.0f, theme,
                         1.0f, shadow_pad);

    ID2D1SolidColorBrush* bgBrush = nullptr;
    ID2D1SolidColorBrush* borderBrush = nullptr;
    ID2D1SolidColorBrush* tintBrush = nullptr;

    // 261227 P1-09: hover adds a translucent wash; idle keeps the elevated
    // card's gradient/specular visible instead of covering it with a solid fill.
    // 261227 2C: the wash alpha and the border colour now ride frame_wash_, so
    // the 110ms ease-in/out is continuous instead of a two-state snap.
    if (wash > 0.001f) {
        dc_render_target_->CreateSolidColorBrush(
            ui::ColorFromHex(theme.surface_hover, 0.20f * wash), &bgBrush);
    }
    {
        const D2D1_COLOR_F border_base =
            ui::ColorFromHex(theme.border_outer, theme.border_outer_alpha);
        const D2D1_COLOR_F border_hot =
            ui::ColorFromHex(theme.border_hover, theme.border_hover_alpha);
        const D2D1_COLOR_F border_color = D2D1::ColorF(
            border_base.r + (border_hot.r - border_base.r) * wash,
            border_base.g + (border_hot.g - border_base.g) * wash,
            border_base.b + (border_hot.b - border_base.b) * wash,
            border_base.a + (border_hot.a - border_base.a) * wash);
        dc_render_target_->CreateSolidColorBrush(border_color, &borderBrush);
    }

    if (bgBrush) {
        dc_render_target_->FillRoundedRectangle(pill, bgBrush);
    }
    if (borderBrush) {
        const float hover_border_w = any_hover ? 1.8f : 1.2f;
        dc_render_target_->DrawRoundedRectangle(pill, borderBrush,
                                                ui::motion::Lerp(1.2f, hover_border_w, wash));
    }

    // 261227 2C (§3.3-C): accent_primary rim aura on hover - one inflated
    // rounded stroke at low alpha, so the magnetic lift reads as a glow.
    if (wash > 0.001f) {
        ID2D1SolidColorBrush* auraBrush = nullptr;
        if (SUCCEEDED(dc_render_target_->CreateSolidColorBrush(
                ui::ColorFromHex(theme.accent_primary, 0.22f * wash), &auraBrush)) &&
            auraBrush) {
            const float aura_r = pill_radius + 1.5f;
            const D2D1_ROUNDED_RECT aura = D2D1::RoundedRect(
                D2D1::RectF(pill.rect.left - 1.5f, pill.rect.top - 1.5f,
                            pill.rect.right + 1.5f, pill.rect.bottom + 1.5f),
                aura_r, aura_r);
            dc_render_target_->DrawRoundedRectangle(aura, auraBrush, 2.0f);
            auraBrush->Release();
        }
    }

    // 261226_0001 Wave 2 Unit E (blueprint §2.2): per-half highlight in dual
    // mode. The Explain half tints with accent_primary on hover; the Translate
    // half keeps the v0.10.13 hover treatment (base fill + thicker border).
    // 261227 2C: the tint fades in with the same 110ms wash as the rest of the
    // hover state instead of appearing at full strength on the first frame.
    if (bar.dual && hovered_action_ == DragBarAction::Explain && wash > 0.001f) {
        if (SUCCEEDED(dc_render_target_->CreateSolidColorBrush(
                ui::ColorFromHex(theme.accent_primary, 0.22f * wash), &tintBrush)) && tintBrush) {
            const float inner_r = (std::max)(1.0f, pill_radius - 1.0f);
            const D2D1_ROUNDED_RECT explain_tint = D2D1::RoundedRect(
                D2D1::RectF(bar.explain_rect_dip.left_dip + 0.5f,
                            bar.explain_rect_dip.top_dip + 1.0f,
                            bar.explain_rect_dip.right_dip - 1.0f,
                            bar.explain_rect_dip.bottom_dip - 1.0f),
                inner_r, inner_r);
            dc_render_target_->FillRoundedRectangle(explain_tint, tintBrush);
            tintBrush->Release();
            tintBrush = nullptr;
        }
    }

    // R2-12c (FIX-B2): the top rim light sits just inside the border in both
    // states (see the v0.10.13 rationale: drawn at y = 2.4f / x = 9.0f it
    // clears the r = 8.0f corner arc and the 1.8 DIP hover border).
    if (borderBrush) {
        const float inner_r = (std::max)(1.0f, pill_radius - 1.0f);
        const D2D1_ROUNDED_RECT inner_pill = D2D1::RoundedRect(
            D2D1::RectF(bar.bar_rect_dip.left_dip + 2.0f, bar.bar_rect_dip.top_dip + 2.0f,
                        bar.bar_rect_dip.right_dip - 2.0f, bar.bar_rect_dip.bottom_dip - 2.0f),
            inner_r, inner_r
        );
        borderBrush->SetColor(ui::ColorFromHex(theme.border_inner, theme.border_inner_alpha));
        dc_render_target_->DrawRoundedRectangle(inner_pill, borderBrush, 1.0f);
    }

    // ---- Translate half: the v0.10.13 centered 1:1 squircle appicon --------
    // 261227 2C: the glyph rides the 1 DIP hover micro-lift; when no appicon is
    // resolvable the fallback is now the baked round-cap AddSwap geometry
    // (§3.3-C item 6) instead of the notched line-by-line pseudo-icon.
    if (bar.translate_rect_dip.right_dip > bar.translate_rect_dip.left_dip) {
        D2D1_RECT_F logoRect = D2D1::RectF(
            bar.translate_rect_dip.left_dip + 4.0f,
            bar.translate_rect_dip.top_dip + 4.0f - frame_lift_dip_,
            bar.translate_rect_dip.left_dip + 28.0f,
            bar.translate_rect_dip.top_dip + 28.0f - frame_lift_dip_);
        if (logo_bitmap_) {
            dc_render_target_->DrawBitmap(
                logo_bitmap_,
                logoRect,
                1.0f,
                D2D1_BITMAP_INTERPOLATION_MODE_LINEAR
            );
        } else if (swap_geometry_) {
            ID2D1SolidColorBrush* glyphBrush = nullptr;
            if (SUCCEEDED(dc_render_target_->CreateSolidColorBrush(
                    ui::ColorFromHex(theme.accent_primary, any_hover ? 1.0f : 0.92f),
                    &glyphBrush)) &&
                glyphBrush) {
                // 18 DIP placement of the 16 DIP grid glyph, centred in the 32
                // DIP half; the stroke scales with the grid matrix.
                const float glyph_size = 18.0f;
                const D2D1_RECT_F glyph_rect = D2D1::RectF(
                    bar.translate_rect_dip.left_dip + 7.0f,
                    bar.translate_rect_dip.top_dip + 7.0f - frame_lift_dip_,
                    bar.translate_rect_dip.left_dip + 7.0f + glyph_size,
                    bar.translate_rect_dip.top_dip + 7.0f + glyph_size - frame_lift_dip_);
                D2D1_MATRIX_3X2_F before_glyph = D2D1::Matrix3x2F::Identity();
                dc_render_target_->GetTransform(&before_glyph);
                dc_render_target_->SetTransform(ui::icons::GridMatrix(glyph_rect) * before_glyph);
                dc_render_target_->DrawGeometry(
                    swap_geometry_, glyphBrush,
                    ui::icons::kStrokeDip * glyph_size / ui::icons::kGridDip,
                    ui::icons::RoundStrokeStyle(d2d_factory_));
                dc_render_target_->SetTransform(before_glyph);
                glyphBrush->Release();
            }
        }
    }

    // ---- Dual-mode divider: 1 DIP vertical rule between the two halves -----
    // 261227 2C (§3.3-C): the rule dims 1.0 -> 0.5 DIP under the hover wash so
    // the hovered half and the glow read as one surface.
    if (bar.dual && bar.divider_rect_dip.right_dip > bar.divider_rect_dip.left_dip) {
        if (SUCCEEDED(dc_render_target_->CreateSolidColorBrush(
                ui::ColorFromHex(theme.border_subtle, theme.border_subtle_alpha * (1.0f - 0.5f * wash)),
                &tintBrush)) && tintBrush) {
            const float x_mid = (bar.divider_rect_dip.left_dip + bar.divider_rect_dip.right_dip) * 0.5f;
            dc_render_target_->DrawLine(
                D2D1::Point2F(x_mid, bar.divider_rect_dip.top_dip),
                D2D1::Point2F(x_mid, bar.divider_rect_dip.bottom_dip - 0.5f),
                tintBrush, kDividerWidthDip * (1.0f - 0.5f * wash));
            tintBrush->Release();
            tintBrush = nullptr;
        }
    }

    // ---- Explain half: the crisp 18x18 DIP vector glyph (no emoji font) ----
    if (bar.explain_rect_dip.right_dip > bar.explain_rect_dip.left_dip) {
        const float cx = (bar.explain_rect_dip.left_dip + bar.explain_rect_dip.right_dip) * 0.5f;
        const float cy = (bar.explain_rect_dip.top_dip + bar.explain_rect_dip.bottom_dip) * 0.5f -
                         frame_lift_dip_;
        const float half = static_cast<float>(kExplainIconDip) * 0.5f;
        const D2D1_RECT_F icon_rect = D2D1::RectF(cx - half, cy - half, cx + half, cy + half);
        const UINT32 icon_color = (hovered_action_ == DragBarAction::Explain)
                                      ? theme.accent_primary
                                      : theme.text_secondary;
        ui::DrawExplainIcon(dc_render_target_, icon_rect, ui::ColorFromHex(icon_color, 1.0f),
                            kExplainIconStrokeDip);
    }

    // 261227 2C: leave the target at identity for the next BeginDraw/BindDC.
    if (scaled || slid) {
        dc_render_target_->SetTransform(saved_transform);
    }

    if (borderBrush) borderBrush->Release();
    if (bgBrush) bgBrush->Release();

    // 261227 P1-07: retry once after device loss; a failed retry returns false
    // so the caller cannot blit the stale/blank DIB.
    const HRESULT hr = dc_render_target_->EndDraw();
    if (IsRecoverableDeviceLost(hr)) {
        if (reentry_allowed && RecreateAfterDeviceLost()) {
            return Render(false);
        }
        return false;
    }
    if (SUCCEEDED(hr)) {
        // 261227 2C: only a committed frame records the geometry the DIB holds,
        // so a failed EndDraw can never let the next tick present a stale blit.
        rendered_scale_ = frame_scale_;
        rendered_wash_ = frame_wash_;
        rendered_lift_dip_ = frame_lift_dip_;
        rendered_slide_dip_ = frame_slide_dip_;
        s_rendered_hovered_action = hovered_action_; // 261228 P2 #5
        return true;
    }
    return false;
}

// R6 Phase 3 (audit item 4): recreate the single-threaded DC render target
// after a device-lost. RebindRenderTarget re-binds the existing DIB + DPI on
// the fresh target; the logo bitmap was created on the lost device and must
// be rebuilt.
bool DragIconWindow::RecreateAfterDeviceLost() {
    DIAG_F("DRAG_ICON/DeviceLost/001: D2DERR_RECREATE_TARGET; recreating render target\n");
    renderer_.ReleaseTarget(&dc_render_target_);
    if (!d2d_factory_) {
        return false; // Create() never finished; all render paths null-guard already
    }
    if (!renderer_.CreateTarget(d2d_factory_, &dc_render_target_)) {
        DIAG_F("DRAG_ICON/DeviceLost/002: render-target recreation failed; icon stays stale until next Create()\n");
        return false;
    }
    RebindRenderTarget();
    LoadLogoBitmap();
    return renderer_.has_bitmap() && dc_render_target_ != nullptr;
}

void DragIconWindow::UpdateLayered() {
    // 261227 P2-07: never commit an invalid or missing physical buffer.
    if (!hwnd_ || !renderer_.has_bitmap() || phys_w_ <= 0 || phys_h_ <= 0) return;
    // REQ-R15: blit the PHYSICAL buffer size (matches the DIB and window);
    // renderer_ performs the GetWindowRect-based ptDst + GetDC(nullptr) ULW
    // sequence identical to the previous inline code.
    renderer_.Present(hwnd_, phys_w_, phys_h_, alpha_);
}

// 261226_0001 Wave 2 Unit E (blueprint §2.2): hit-test the current cursor
// against the planned bar in the DIP space the pure contract uses.
DragBarAction DragIconWindow::ActionAtWindowPoint(LPARAM lParam) const {
    const int px = static_cast<int>(static_cast<short>(LOWORD(lParam)));
    const int py = static_cast<int>(static_cast<short>(HIWORD(lParam)));
    const float dx = static_cast<float>(emebalachat::ui::ScalePixelsToDips(px, dpi_));
    const float dy = static_cast<float>(emebalachat::ui::ScalePixelsToDips(py, dpi_));
    return HitTestDragBar(layout_, dx, dy);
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
        if (msg == WM_NCDESTROY) ui::a11y::Remove(hwnd);
        return ::DefWindowProcW(hwnd, msg, wParam, lParam);
    }

    switch (msg) {
        case WM_GETOBJECT:
            return ui::a11y::OnGetObject(hwnd, wParam, lParam);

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
            // 261226_0001 Wave 2 Unit E (blueprint §2.2): a hand ONLY over a
            // real button; the shadow halo and the 1 DIP divider keep the
            // arrow so they no longer advertise themselves as clickable.
            if (LOWORD(lParam) == HTCLIENT) {
                POINT cur = {};
                ::GetCursorPos(&cur);
                ::ScreenToClient(hwnd, &cur);
                const DragBarAction action = pThis->ActionAtWindowPoint(
                    MAKELPARAM(static_cast<short>(cur.x), static_cast<short>(cur.y)));
                ::SetCursor(::LoadCursorW(nullptr, MAKEINTRESOURCEW(
                                              action != DragBarAction::None ? 32649 : 32512)));
                return TRUE;
            }
            break;

        case WM_MOUSEMOVE: {
            const DragBarAction action = pThis->ActionAtWindowPoint(lParam);
            if (action != DragBarAction::None) {
                pThis->StopFadeoutTimer();
                pThis->CancelFadeOut();
            }
            if (action != pThis->hovered_action_) {
                pThis->hovered_action_ = action;
                // 261227 2C (§3.3-C): the magnetic lift + wash are one retarget
                // of the two hover curves; the scheduler eases them.
                pThis->hover_scale_.SetTarget(
                    action != DragBarAction::None ? kHoverScaleTarget : 1.0f);
                pThis->hover_tween_.Start(pThis->hover_tween_.Value(),
                                          action != DragBarAction::None ? 1.0f : 0.0f,
                                          kHoverWashSeconds, ui::motion::Easing::kOutCubic);
                pThis->EnsureAnimation();
                // 261228 P2 #5: a Translate <-> Explain crossing retargets both
                // hover curves to the values they already hold, so no tick may
                // follow and the Explain tint / glyph colours would keep the old
                // half. Commit the repaint here.
                if (pThis->IsVisible() && pThis->Render()) {
                    pThis->PresentFrameAt();
                }
            }
            pThis->UpdateHoverTooltip(action);

            // 261227 2C (P3-02): TME_LEAVE is armed once per hover entry, not
            // on every pixel of motion.
            if (!pThis->tracking_mouse_) {
                TRACKMOUSEEVENT tme = {};
                tme.cbSize = sizeof(TRACKMOUSEEVENT);
                tme.dwFlags = TME_LEAVE;
                tme.hwndTrack = hwnd;
                pThis->tracking_mouse_ = ::TrackMouseEvent(&tme) != FALSE;
            }
            return 0;
        }

        case WM_MOUSELEAVE: {
            pThis->tracking_mouse_ = false;
            pThis->hovered_action_ = DragBarAction::None;
            pThis->ReleasePress(); // a press dragged off the bar cannot stay dipped
            pThis->UpdateHoverTooltip(DragBarAction::None);
            pThis->StartFadeoutTimer();
            pThis->hover_scale_.SetTarget(1.0f);
            pThis->hover_tween_.Start(pThis->hover_tween_.Value(), 0.0f,
                                      kHoverWashSeconds, ui::motion::Easing::kOutCubic);
            pThis->EnsureAnimation();
            return 0;
        }

        case WM_LBUTTONDOWN: {
            // 261227 2C (§3.3-C): press feedback only over a real button; the
            // halo/divider keep the pre-existing no-op (and the halo misclick
            // stays closed at the release side too).
            const DragBarAction action = pThis->ActionAtWindowPoint(lParam);
            if (action == DragBarAction::None) {
                return 0;
            }
            pThis->StopFadeoutTimer();
            pThis->CancelFadeOut();
            pThis->press_tween_.Start(pThis->press_tween_.Value(), 1.0f, kPressSeconds,
                                      ui::motion::Easing::kOutCubic);
            pThis->EnsureAnimation();
            return 0;
        }

        case WM_LBUTTONUP: {
            // 261226_0001 Wave 2 Unit E (blueprint §2.2 halo fix): a press on
            // the transparent shadow halo or the 1 DIP divider resolves to
            // None and is IGNORED - no hide, no callback. v0.10.13 fired the
            // translate callback for every WM_LBUTTONUP anywhere in the 48x48
            // window, so a halo click translated with no button under the
            // cursor. The action is hit-tested in DIP space from the click
            // POINT (lParam), not the cursor pos, so a drag-away release
            // cannot pick the wrong half.
            const DragBarAction action = pThis->ActionAtWindowPoint(lParam);
            if (action == DragBarAction::None) {
                pThis->ReleasePress();
                return 0;
            }
            POINT pt = {};
            ::GetCursorPos(&pt);
            auto cb = pThis->action_cb_;
            // 261228 P2 #5: hide BEFORE the action fires. The callback opens the
            // action's own UI, and the bar used to stay painted in front of it for
            // the whole synchronous call. The local copies keep the click point and
            // the callback alive across the Hide().
            pThis->Hide();
            if (cb) {
                cb(action, pt.x, pt.y);
            }
            return 0;
        }

        case WM_CAPTURECHANGED:
        case WM_CANCELMODE:
            pThis->ReleasePress();
            return 0;

        case WM_TIMER: {
            // 261227 2C: the window's ONE coalesced animation timer. Handled
            // before the surface timers so a stale tick never falls through.
            if (pThis->animation_scheduler_.HandleMessage(hwnd, msg, wParam, lParam)) {
                return 0;
            }
            if (wParam == kTimerFadeout) {
                // 261227 2C (§3.3-C): the 2500ms auto-hide is now a 220ms
                // fade (alpha 230->0, scale 1.0->0.90) instead of a hard cut.
                pThis->StartFadeOut();
                return 0;
            }
            break;
        }

        case WM_SETTINGCHANGE:
            // 261227 2C: a changed "show animations in Windows" preference
            // invalidates the shared reduced-motion cache; the live scheduler
            // then dispatches one terminal frame and snaps to rest.
            if (wParam == SPI_SETCLIENTAREAANIMATION) {
                ui::motion::InvalidateReducedMotionCache();
            }
            break;

        case WM_DPICHANGED: {
            // 261226_0001 Wave 2 Unit E (blueprint §2.2): the v0.10.13 icon
            // ignored WM_DPICHANGED, so moving the bar to a monitor with a
            // different scale left the DIB and window at the old pixel size.
            // Mirrors tooltip.cpp / about_window.cpp: re-read the window DPI,
            // adopt the suggested rect at the newly scaled physical extents,
            // reallocate the DIB, repaint.
            const RECT* suggested = reinterpret_cast<const RECT*>(lParam);
            pThis->dpi_ = emebalachat::ui::WindowDpi(hwnd);
            const int pw = emebalachat::ui::ScaleDipsToPixels(
                static_cast<int>(pThis->layout_.window_width_dip), pThis->dpi_);
            const int ph = emebalachat::ui::ScaleDipsToPixels(
                static_cast<int>(pThis->layout_.window_height_dip), pThis->dpi_);
            // 261227 FR-3 F-04 (P3-03): lParam is nullable on a synthetic /
            // malformed message - skip the suggested-origin move instead of
            // dereferencing it.
            if (suggested) {
                ::SetWindowPos(hwnd, nullptr, suggested->left, suggested->top,
                               pw > 0 ? pw : pThis->phys_w_, ph > 0 ? ph : pThis->phys_h_,
                               SWP_NOZORDER | SWP_NOACTIVATE);
            }
            pThis->EnsureBuffer(pThis->dpi_, pw > 0 ? pw : pThis->phys_w_,
                                ph > 0 ? ph : pThis->phys_h_);
            if (pThis->Render()) {
                pThis->UpdateLayered();
            }
            return 0;
        }

        case WM_PAINT: {
            PAINTSTRUCT ps = {};
            ::BeginPaint(hwnd, &ps);
            ::EndPaint(hwnd, &ps);
            if (pThis->IsVisible()) {
                if (pThis->Render()) {
                    pThis->UpdateLayered();
                }
            }
            return 0;
        }

        case WM_NCDESTROY:
            ui::a11y::Remove(hwnd);
            return ::DefWindowProcW(hwnd, msg, wParam, lParam);

        case WM_DESTROY:
            return 0;
    }

    return ::DefWindowProcW(hwnd, msg, wParam, lParam);
}

} // namespace emebalachat
