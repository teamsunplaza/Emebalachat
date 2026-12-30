#pragma once

#include <atomic>
#include <cstdint> // 261111_0001 U1 (v0.10.7): uint64_t show/hide generation stamp
#include <functional>
#include <mutex>
#include <windows.h>
#include <d2d1.h>
#include <dwrite.h>

// 261227 2C (design animation audit §3.3-C): one demand-driven animation
// cadence for the whole bar. anim_scheduler.hpp pulls motion.hpp in (Spring1D,
// Tween, easings), so the choreography below needs nothing else.
#include "anim_scheduler.hpp"
#include "layered_renderer.hpp"
#include "theme.hpp"

namespace emebalachat {

// ---- 261226_0001 Wave 2 Unit E (v0.10.14 blueprint §2.2): pure drag-bar
// geometry contract -----------------------------------------------------------
//
// The floating drag bar gained an adjacent [Explain] half (dual-action mode).
// Every geometric decision lives in this header as a constexpr contract so the
// headless suite (tests/explain_spec_tests.inc, tests/explain_feature_tests.inc)
// pins the exact rects without an HWND. All values are DIPs measured from the
// WINDOW origin, i.e. the shadow halo pad (kShadowPadDip) is already added to
// every rect, exactly like the v0.10.13 single-pill geometry the window code
// has always authored at [pad, pad + kSize].
//
// The four DIP constants are the blueprint §2.2 names. The class-scope
// DragIconWindow::kSize / kShadowPadDip ints stay untouched so every existing
// pin (DragIconWindow::kSize + 2 * DragIconWindow::kShadowPadDip) keeps its
// exact integer semantics; these are the float forms the pure contract uses.
inline constexpr float kSize = 32.0f;
inline constexpr float kShadowPadDip = 8.0f;
inline constexpr float kDividerWidthDip = 1.0f;
inline constexpr float kBarButtonWidthDip = 32.0f;

// The action a click on the drag bar resolved to. The numeric values are a
// pinned contract (0/1/2) - the action also rides DragIconWindow's callback.
enum class DragBarAction { None = 0, Translate = 1, Explain = 2 };

// A DIP rect (half-open: left/top included, right/bottom excluded).
struct ExplainRectDip {
    float left_dip;
    float top_dip;
    float right_dip;
    float bottom_dip;
};

// The planned bar layout for one (translate_enabled, explain_enabled) pair.
//   * both false      -> dual=false, 0x0 window, every rect zeroed (the bar
//                        never spawns; main.cpp exits before RequestShowAt);
//   * exactly one on  -> dual=false, 48x48 window (32x32 + 2*8 halo), the one
//                        button at [8,8)..[40,40);
//   * both on         -> dual=true, 81x48 window: Translate [8,40) squared,
//                        1 DIP divider [40,41) x [15,33), Explain [41,73) x
//                        [8,40).
struct DragBarLayout {
    bool dual;
    float window_width_dip;
    float window_height_dip;
    ExplainRectDip bar_rect_dip;
    ExplainRectDip translate_rect_dip;
    ExplainRectDip divider_rect_dip;
    ExplainRectDip explain_rect_dip;
};

constexpr DragBarLayout PlanDragBarLayout(bool translate_enabled,
                                          bool explain_enabled) {
    DragBarLayout l{};
    if (!translate_enabled && !explain_enabled) {
        return l; // 0x0 window, zeroed rects: the bar never spawns
    }
    const float p = kShadowPadDip;
    const float top = p;
    const float bottom = p + kSize;
    if (translate_enabled && explain_enabled) {
        const float translate_right = p + kBarButtonWidthDip; // 40
        const float explain_left = translate_right + kDividerWidthDip; // 41
        const float explain_right = explain_left + kBarButtonWidthDip; // 73
        l.dual = true;
        l.window_width_dip = explain_right + p; // 81
        l.window_height_dip = kSize + 2.0f * p; // 48
        l.bar_rect_dip = ExplainRectDip{p, top, explain_right, bottom};
        l.translate_rect_dip = ExplainRectDip{p, top, translate_right, bottom};
        l.divider_rect_dip = ExplainRectDip{translate_right, top + 7.0f,
                                            explain_left, bottom - 7.0f};
        l.explain_rect_dip = ExplainRectDip{explain_left, top, explain_right, bottom};
        return l;
    }
    l.dual = false;
    l.window_width_dip = kSize + 2.0f * p; // 48
    l.window_height_dip = kSize + 2.0f * p; // 48
    l.bar_rect_dip = ExplainRectDip{p, top, p + kSize, bottom};
    if (translate_enabled) {
        l.translate_rect_dip = l.bar_rect_dip;
    } else {
        l.explain_rect_dip = l.bar_rect_dip;
    }
    return l;
}

// Pure hit test: half-open rect containment, Translate before Explain, and
// everything else (shadow halo, the 1 DIP divider, the hidden layout's zero
// rects) answers None - which is what closes the v0.10.13 halo misclick.
constexpr bool ExplainRectContainsDip(const ExplainRectDip& r, float x, float y) {
    return x >= r.left_dip && x < r.right_dip && y >= r.top_dip && y < r.bottom_dip;
}

constexpr DragBarAction HitTestDragBar(const DragBarLayout& layout,
                                       float win_x_dip, float win_y_dip) {
    if (ExplainRectContainsDip(layout.translate_rect_dip, win_x_dip, win_y_dip)) {
        return DragBarAction::Translate;
    }
    if (ExplainRectContainsDip(layout.explain_rect_dip, win_x_dip, win_y_dip)) {
        return DragBarAction::Explain;
    }
    return DragBarAction::None;
}

// 261111_0001 U1 (v0.10.7, R1-D): pure staleness decision for the drag-icon
// show slot. A show message applies only when its stamp still matches the
// pending slot: 0 means there is no pending show (a Hide() emptied it, or
// nothing was ever requested), and a mismatch means a newer show superseded
// this one (or a forged stamp). DragIconWindow::ShouldApplyShowAt delegates
// here so the decision has ONE source of truth shared with
// DragShowArbiter::TryApply below.
constexpr bool ShouldApplyDragShowAt(uint64_t stamped_gen, uint64_t pending_gen) {
    return stamped_gen != 0 && stamped_gen == pending_gen;
}

// 261111_0001 U1 (v0.10.7, R1-D): the SINGLE arbiter for the drag-icon
// show/hide publication protocol. Every producer (RequestShowAt) and the Hide
// invalidation run under ONE mutex, so {token, coords, slot} publish as one
// atomic unit. This closes three races the previous split-atomic design had
// (four independent atomics: show_gen / pending_show_gen / pending_show_x /
// pending_show_y):
//   (1) a preempted producer could publish an OLDER generation last, so the
//       newest show was dropped and the stale one rendered (the pending slot,
//       not the monotonic counter, was the de-facto arbiter);
//   (2) a Hide() invalidation (slot := 0) could be overwritten by a show whose
//       token predated the hide, resurrecting the icon at a dead selection site;
//   (3) x and y were two separate atomics, so a preempted producer tore the
//       coordinates (x from one show, y from another).
// Pure (no Win32), so the interleaving rules are unit-testable headlessly; the
// live DragIconWindow holds one instance as a file-static (one icon window per
// process, hook/GUI threads share it). Copies the tooltip.cpp:1248
// mutex-guarded by-value publication pattern (single slot, latest-wins).
struct DragShowArbiter {
    // Begin a show under the lock: assign the next monotonic token and publish
    // {token, coords} into the slot as ONE unit. Returns the token to carry in
    // the kShowAtMessage WPARAM. The caller posts OUTSIDE the lock - the slot is
    // the arbiter, so a reordered post still resolves latest-wins.
    uint64_t BeginShow(int x, int y) {
        std::lock_guard<std::mutex> lk(mu_);
        pending_x_ = x;
        pending_y_ = y;
        pending_gen_ = ++show_gen_;
        return pending_gen_;
    }
    // Invalidate (Hide) under the lock: empty the slot and bump the token so
    // every show stamped before this is dropped. A BeginShow that ran before the
    // invalidate but posts after is dropped; a BeginShow after it gets a fresh,
    // higher token and applies.
    //
    // 261111_0001 (v0.10.7) fix-list round 2, G-10: returns the HIDE token -
    // the generation this hide owns. The marshaled kHideMessage carries it and
    // the GUI-side handler re-invalidates only while it is still current
    // (InvalidateIfCurrent below), so a Hide() requested BEFORE a newer
    // BeginShow can no longer empty that newer show's slot when its message is
    // finally drained.
    uint64_t Invalidate() {
        std::lock_guard<std::mutex> lk(mu_);
        pending_gen_ = 0;
        return ++show_gen_;
    }
    // GUI-side completion of a marshaled hide. Returns true when `hide_token`
    // is still the current generation - i.e. no BeginShow/Invalidate has
    // advanced it since this hide was stamped - and re-invalidates in that
    // case; false means a NEWER request owns the state and must be left
    // untouched. Same mutex as BeginShow/TryApply, so the check and the
    // invalidate cannot be split by a concurrent producer.
    bool InvalidateIfCurrent(uint64_t hide_token) {
        std::lock_guard<std::mutex> lk(mu_);
        if (hide_token == 0 || show_gen_ != hide_token) {
            return false;
        }
        pending_gen_ = 0;
        ++show_gen_;
        return true;
    }
    // Decide whether a stamped show still applies and, if so, copy its coords
    // out ATOMICALLY with the decision (no torn read). Runs under the lock.
    bool TryApply(uint64_t stamped, int& out_x, int& out_y) const {
        std::lock_guard<std::mutex> lk(mu_);
        if (!ShouldApplyDragShowAt(stamped, pending_gen_)) {
            return false;
        }
        out_x = pending_x_;
        out_y = pending_y_;
        return true;
    }
private:
    mutable std::mutex mu_;
    uint64_t show_gen_ = 0;
    uint64_t pending_gen_ = 0;
    int pending_x_ = 0;
    int pending_y_ = 0;
};

class DragIconWindow {
public:
    using ClickCallback = std::function<void(int click_x, int click_y)>;
    // 261226_0001 Wave 2 Unit E (blueprint §2.2): the dual-action seam. The
    // window has already hidden itself when the callback runs, and it receives
    // the half the click actually hit (never None - a halo/divider press is
    // ignored inside WM_LBUTTONUP, the halo-misclick fix).
    using ActionCallback = std::function<void(DragBarAction action, int click_x, int click_y)>;

    DragIconWindow();
    ~DragIconWindow();

    bool Create(HINSTANCE hInstance);
    void Destroy();

    // ShowAt/Hide are safe to call from ANY thread: when invoked off the GUI
    // thread that created the window (mouse-hook thread, delayed-click worker),
    // they marshal themselves via PostMessageW to WndProc (REQ-R10, audit §3.4).
    // Same-thread callers run inline.
    void ShowAt(int x, int y);
    void Hide();
    // 261230: bounded wait until the icon window is actually OFF the screen.
    // Hide() off the GUI thread only posts kHideMessage (the teardown runs on
    // the GUI thread's pump), so a screen capture that must not include our
    // own drag bar mirrors TooltipWindow::WaitForCardHidden: poll
    // IsWindowVisible for up to timeout_ms and return false when the icon is
    // still visible (the caller then skips the capture, privacy-first).
    bool WaitForHidden(unsigned timeout_ms);
    void Invalidate() { if (IsVisible()) { if (Render()) UpdateLayered(); } }
    void RefreshTheme() { Invalidate(); }
    bool IsVisible() const { return visible_.load(std::memory_order_relaxed); }

    HWND GetHwnd() const { return hwnd_; }
    // Thin Translate-only wrapper kept for source compatibility: the action
    // seam is the one real callback, so a legacy translate-only caller and the
    // dual bar share ONE dispatch path.
    void SetClickCallback(ClickCallback cb) {
        if (cb) {
            action_cb_ = [cb](DragBarAction action, int x, int y) {
                if (action == DragBarAction::Translate) {
                    cb(x, y);
                }
            };
        } else {
            action_cb_ = nullptr;
        }
    }
    void SetActionCallback(ActionCallback cb) { action_cb_ = std::move(cb); }

    // 261226_0001 Wave 2 Unit E: the 4-state toggle truth table (blueprint
    // §2.2). Both false plans a 0x0 hidden bar: ShowAt refuses to spawn it.
    // GUI thread only (main.cpp calls this at startup and after a config
    // change). A live bar is re-measured and repainted in place.
    void SetBarModes(bool translate_enabled, bool explain_enabled);
    // 261230: account gate removes Explain from the live bar while preserving
    // the user's configured mode for a later sign-in.
    void SetExplainAllowed(bool allowed);
    const DragBarLayout& GetBarLayout() const { return layout_; }

    // REQ-R15 (audit §5 latent item 3): logical pill size in DIPs. The window,
    // the DIB buffer, and UpdateLayeredWindow are sized in PHYSICAL pixels of
    // the monitor the icon is shown on: phys_size_ = ScaleDipsToPixels(kSize,
    // dpi_) with dpi_ from ui::MonitorDpiAtPoint at ShowAt time, and the D2D
    // render target DPI is set to dpi_ so all DIP-authored geometry below
    // (rounded pill, logo rect) rasterizes crisply at 1:1 physical scale.
    static constexpr int kSize = 32;
    // 261128_0001 (designer-report.md §3): soft-shadow halo reserved around
    // the 32 DIP pill. The window/DIB edge is kSize + 2*kShadowPadDip DIP so
    // the expanding shadow layers never clip at the DIB border; the pill
    // geometry itself stays authored in [0, kSize] and is offset by the pad.
    static constexpr int kShadowPadDip = 8;

    // ---- REQ-R10 (audit §3.4): D2D thread marshal for ShowAt ----
    //
    // The D2D factory and DC render target are created SINGLE_THREADED on the
    // main GUI thread (Create() runs in wWinMain). Calling ShowAt() from the
    // mouse-hook thread makes BeginDraw/EndDraw return D2DERR_WRONG_THREAD and
    // the icon renders invisible. RequestShowAt() is the thread-safe seam: it
    // posts kShowAtMessage to the icon's own window, so WndProc - dispatched by
    // the main GUI thread's message pump - performs the actual ShowAt(). Safe
    // from ANY thread including LowLevelMouseProc (PostMessageW never blocks on
    // the target queue; it only enqueues and returns).
    //
    // ---- 261111_0001 U1 (v0.10.7, audit D4/ISSUE-009): show/hide generation seam ----
    //
    // A kShowAtMessage posted BEFORE a Hide() used to land AFTER it (an inline
    // GUI-thread Hide() bypasses the posted queue) and strand a clickable icon
    // at a dead selection site. RequestShowAt() now stamps a monotonically
    // increasing generation: the stamp travels in WPARAM and the x/y pair is
    // held in a single-slot pending request (filled by RequestShowAt just
    // before the post). The kShowAtMessage handler drops any message whose
    // stamp no longer matches the pending slot - a show posted before a Hide()
    // (which empties the slot and bumps the generation) or one superseded by a
    // newer show (rapid releases coalesce, latest wins). The stamp also closes
    // the old coords-in-message forgery surface: a foreign process posting
    // kShowAtMessage can no longer choose WHERE the icon appears (coordinates
    // come from this process's own slot, and a guessed stamp never matches).
    //
    // The Pack* helpers keep the historical full-int coordinate packing as a
    // standalone, test-pinned contract (TestUIMarshaling in tests/run_tests.cpp):
    // MAKELPARAM(x, y) was deliberately NOT used - it truncates each coordinate
    // to 16 bits, which corrupts large negative virtual-screen offsets on
    // multi-monitor rigs (primary spans can push coordinates past INT16).
    // WPARAM/LPARAM are pointer-sized (64-bit on x64, 32-bit on x86, int is
    // 32-bit on both), so the int round-trip is lossless.
    static constexpr UINT kShowAtMessage = WM_APP + 0x101;
    // Hide marshaled the same way (ESC/outside-click dismiss paths run on the
    // keyboard/mouse hook threads). Hide() bumps the generation and empties the
    // pending slot at REQUEST time, so a later-processed stale show is dropped.
    // G-10 (fix-list round 2): WPARAM carries the HIDE TOKEN - the generation
    // that hide owns - and the handler re-invalidates only while that token is
    // still current, so a BeginShow that landed while this message sat in the
    // queue keeps its pending slot (the old unconditional re-invalidation
    // emptied it and dropped the newer show).
    static constexpr UINT kHideMessage = WM_APP + 0x102;

    static constexpr WPARAM PackShowAtX(int x) {
        return static_cast<WPARAM>(static_cast<INT_PTR>(x));
    }
    static constexpr LPARAM PackShowAtY(int y) {
        return static_cast<LPARAM>(static_cast<INT_PTR>(y));
    }
    static constexpr int ShowAtXFromWParam(WPARAM w) {
        return static_cast<int>(static_cast<INT_PTR>(w));
    }
    static constexpr int ShowAtYFromLParam(LPARAM l) {
        return static_cast<int>(static_cast<INT_PTR>(l));
    }

    // 261111_0001 U1 (v0.10.7, audit D4 / R1-D): pure staleness decision
    // (headless-testable, same pattern as TooltipWindow::ShouldRenderForGeneration).
    // Delegates to the free ShouldApplyDragShowAt so the decision has ONE source
    // of truth shared with DragShowArbiter::TryApply.
    static constexpr bool ShouldApplyShowAt(uint64_t stamped_gen, uint64_t pending_gen) {
        return ShouldApplyDragShowAt(stamped_gen, pending_gen);
    }

    // Returns false when hwnd is null (icon Create() failed or was Destroy()d)
    // or when PostMessage failed; callers may treat false as "no icon shown".
    // Thread-safe (REQ-R10): stamps the show/hide generation and fills the
    // single-slot pending coordinates consumed by the kShowAtMessage handler.
    static bool RequestShowAt(HWND hwnd, int x, int y);

private:
    static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    // 261111_0001 (v0.10.7) fix-list round 2, G-10: Hide() is split into
    // (a) request-time invalidation + marshal, and (b) these two GUI-side
    // steps. HideWindow() is the pure GUI teardown (hidden flag + SW_HIDE);
    // CompleteHide() runs from the kHideMessage handler and re-invalidates the
    // arbiter ONLY while the hide's own token is still current, so a newer
    // BeginShow that landed while the hide was queued keeps its pending slot.
    // Round 3 (F-2): when the token is NOT current the newer show already
    // owns the slot, so CompleteHide also skips HideWindow() - a stale hide
    // must not tear down a newer show that already drained.
    void HideWindow();
    void CompleteHide(uint64_t hide_token);
    bool Render(bool reentry_allowed = true);
    void UpdateLayered();
    void StartFadeoutTimer();
    void StopFadeoutTimer();
    void LoadLogoBitmap();
    // R6 Phase 3 (audit item 4, plan §3.1 A3): recreate the DC render target
    // (+ device-dependent logo bitmap) after EndDraw returns
    // D2DERR_RECREATE_TARGET, so a driver reset cannot leave the icon a
    // permanently invisible pill.
    bool RecreateAfterDeviceLost();
    // REQ-R15: (re)allocate the DIB + bind the DC render target at the given
    // physical size / DPI. No-op while geometry is unchanged.
    void EnsureBuffer(UINT dpi, int phys_w, int phys_h);
    void RebindRenderTarget();
    // 261226_0001 Wave 2 Unit E: the per-half hover tooltip + cursor helpers.
    // `ActionAtWindowPoint` hit-tests a WM_MOUSEMOVE/WM_SETCURSOR LPARAM in the
    // DIP space the pure contract uses.
    DragBarAction ActionAtWindowPoint(LPARAM lParam) const;
    void UpdateHoverTooltip(DragBarAction action);
    void CreateHoverTooltip();
    // 261227 2C (§3.3-C): the animation seam. BeginEntryAnimation resets every
    // curve to its pop-in start; SyncFrameValues folds the live curve state into
    // the frame fields Render() reads; AdvanceAnimation is the one scheduler
    // callback per tick; PresentFrameAt blits the cached DIB at the slid screen
    // destination (compositor-only); StartFadeOut runs the 220ms auto-fade.
    void BeginEntryAnimation();
    void SyncFrameValues();
    void EnsureAnimation();
    void StopAnimation();
    void AdvanceAnimation(float dt_seconds);
    bool AnimationSettled() const;
    bool PresentFrameAt();
    void StartFadeOut();
    void CancelFadeOut();
    void ReleasePress();

    HWND hwnd_ = nullptr;
    HINSTANCE hInstance_ = nullptr;
    DWORD gui_thread_id_ = 0; // thread that ran Create(); owns all D2D/GUI calls
    std::atomic<bool> visible_{false}; // read cross-thread via IsVisible()
    // 261226_0001 Wave 2 Unit E (blueprint §2.2): per-half hover state replaces
    // the old single is_hovered_ bool. None = cursor over the halo/divider or
    // outside a button (no highlight, arrow cursor).
    DragBarAction hovered_action_ = DragBarAction::None; // WndProc (GUI thread) only
    BYTE alpha_ = 235;

    // REF-3.6: GDI DIB + memory DC + DC render-target lifetime moved to the
    // shared RAII owner. dc_render_target_ below is a NON-OWNING alias into
    // renderer_.target(), kept in sync at the three points where the target
    // changes (Create / RecreateAfterDeviceLost / Destroy).
    LayeredD2DRenderer renderer_;

    // REQ-R15: physical buffer geometry for the monitor the icon last showed on.
    UINT dpi_ = 96;
    // 261226_0001 Wave 2 Unit E: the single int phys_size_ became a (w, h)
    // pair because the dual bar is 81x48 DIP, not square.
    int phys_w_ = 0; // physical px width of window/DIB
    int phys_h_ = 0; // physical px height of window/DIB

    ID2D1Factory* d2d_factory_ = nullptr;
    ID2D1DCRenderTarget* dc_render_target_ = nullptr; // alias of renderer_.target()
    ID2D1Bitmap* logo_bitmap_ = nullptr;

    // 261226_0001 Wave 2 Unit E: the planned bar layout for the current
    // (translate_enabled, explain_enabled) pair; defaults to the v0.10.13
    // translate-only 48x48 bar so a caller that never calls SetBarModes keeps
    // the pre-v0.10.14 geometry byte-identical.
    DragBarLayout layout_ = PlanDragBarLayout(true, false);
    bool explain_enabled_ = false;
    bool explain_allowed_ = true;
    bool translate_enabled_ = true;
    HWND tooltip_hwnd_ = nullptr; // native TOOLTIPS_CLASSW for the two buttons
    bool tooltip_added_ = false;
    DragBarAction tooltip_action_ = DragBarAction::None;
    // 261227 FR-3 F-02: the tooltip control keeps the lpszText POINTER
    // (TTM_ADDTOOLW / TTM_UPDATETIPTEXTW do not copy the string, KB Q133257),
    // so the hover hint lives in this stable member buffer (mirrors
    // AboutWindow::support_tooltip_text_).
    wchar_t tooltip_text_[128] = {};

    ActionCallback action_cb_;

    // ---- 261227 2C (design animation audit §3.3-C): overlay choreography ----
    //
    // Beat table (all curves from the shared header-only motion primitives):
    //   * Spring pop-in  pop_scale_ Spring1D 0.72 -> 1.0 (k=520, zeta=0.72:
    //                    ~4% of the travel past the mark, a ~1% scale peak,
    //                    visually at rest ~160ms) + alpha_tween_
    //                    0 -> 230 over 120ms EaseOutCubic + slide_tween_
    //                    +6 -> 0 DIP over 180ms EaseOutCubic.
    //   * Magnetic hover hover_scale_ Spring1D 1.0 <-> 1.045 (k=460,
    //                    zeta=0.85) + hover_tween_ wash 0 -> 1 over 110ms
    //                    EaseOutCubic (drives the translucent wash, the
    //                    accent rim aura, the 1 DIP glyph lift and the
    //                    dual-mode divider 1.0 -> 0.5 DIP dim).
    //   * Press          press_tween_ 0 -> 1 over 70ms EaseOutCubic; the
    //                    composed scale dips to kPressScale (0.94).
    //   * Auto-fadeout   kTimerFadeout (2500ms) -> alpha 230 -> 0 + scale
    //                    1.0 -> 0.90 over 220ms EaseInCubic, then SW_HIDE.
    //                    A RequestShowAt mid-fade cancels it instantly (the
    //                    entry beat restarts from the pop-in state).
    //
    // The scheduler owns the single coalesced ~60 FPS WM_TIMER and stops it the
    // moment every spring/tween settles, so a resting bar costs 0 timers. With
    // reduced motion on, every curve snaps in the same synchronous tick and the
    // timer never arms.
    ui::AnimationScheduler animation_scheduler_;
    int animation_id_ = ui::AnimationScheduler::kInvalidId;
    ui::motion::Spring1D pop_scale_{kPopStiffness, kPopDampingRatio};
    ui::motion::Spring1D hover_scale_{kHoverStiffness, kHoverDampingRatio};
    ui::motion::Tween alpha_tween_;
    ui::motion::Tween hover_tween_;
    ui::motion::Tween press_tween_;
    ui::motion::Tween slide_tween_;
    ui::motion::Tween fade_scale_tween_;
    bool fading_out_ = false;     // the 220ms auto-fade is in flight
    // 261227 2C (P3-02): TrackMouseEvent(TME_LEAVE) is armed once per hover
    // entry instead of on every WM_MOUSEMOVE pixel.
    bool tracking_mouse_ = false;
    // Values Render() consumes for the frame being drawn (DIP / 0..1 / 0..255).
    float frame_scale_ = 1.0f;
    float frame_wash_ = 0.0f;
    float frame_lift_dip_ = 0.0f;
    float frame_slide_dip_ = 0.0f;
    float frame_alpha_ = 230.0f;
    // Last geometry the cached DIB was rasterized with, so an alpha-only frame
    // is a PresentAt() compositor blit with zero D2D work.
    float rendered_scale_ = -1.0f;
    float rendered_wash_ = -1.0f;
    float rendered_lift_dip_ = -1.0f;
    float rendered_slide_dip_ = -1.0f;
    // 261227 2C (§3.3-C item 6): the translate half's vector fallback glyph is
    // the round-cap icons::AddSwap geometry, baked once per device.
    ID2D1PathGeometry* swap_geometry_ = nullptr;

    static constexpr UINT_PTR kTimerFadeout = 3001;
    static constexpr DWORD kFadeoutTimeoutMs = 2500;
    // 261227 2C: the audit's documented cadence slot for this surface. The
    // coalesced ui::AnimationScheduler::kTimerId timer serves it now (one timer
    // for every beat), so the id is reserved, never armed.
    static constexpr UINT_PTR kTimerAnim = 3002;
    static_assert(kTimerAnim != kTimerFadeout, "animation cadence ids must not alias");

    // §3.3-C beat constants (DIP, seconds, scale factors).
    static constexpr float kPopStartScale = 0.72f;
    static constexpr float kPopStiffness = 520.0f;
    static constexpr float kPopDampingRatio = 0.72f;
    static constexpr float kHoverScaleTarget = 1.045f;
    static constexpr float kHoverStiffness = 460.0f;
    static constexpr float kHoverDampingRatio = 0.85f;
    static constexpr float kHoverWashSeconds = 0.11f;
    static constexpr float kPressScale = 0.94f;
    static constexpr float kPressSeconds = 0.07f;
    static constexpr float kEntryAlpha = 230.0f;
    static constexpr float kEntryAlphaSeconds = 0.12f;
    static constexpr float kEntrySlideDip = 6.0f;
    static constexpr float kEntrySlideSeconds = 0.18f;
    static constexpr float kFadeOutScale = 0.90f;
    static constexpr float kFadeOutSeconds = 0.22f;
    static constexpr float kGlyphLiftDip = 1.0f;
};

} // namespace emebalachat
