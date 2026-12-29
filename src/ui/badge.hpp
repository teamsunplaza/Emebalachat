#pragma once

#include <atomic>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <windows.h>
#include <d2d1.h>
#include <dwrite.h>

#include "layered_renderer.hpp"
#include "theme.hpp"
#include "anim_scheduler.hpp"  // 261227 2A: one coalesced 15 ms choreography tick
#include "d2d_context.hpp"     // 261227 2A: CardBrushCache (zero-COM-alloc paints)
#include "motion.hpp"          // 261227 2A: Spring1D / Tween / easings

namespace emebalachat {

enum class BadgeStatus {
    Active,       // Emerald #10B981
    Translating,  // Amber #F59E0B
    Disabled      // Gray #6B7280
};

// 261226_0001 Wave 0 Unit A (RC-1/RC-2): one derived truth table for every
// badge writer. Inactive always wins over in-flight work.
constexpr BadgeStatus EffectiveBadgeStatus(bool effective_active,
                                           int translating_count) noexcept {
    if (!effective_active) return BadgeStatus::Disabled;
    if (translating_count > 0) return BadgeStatus::Translating;
    return BadgeStatus::Active;
};

// 261227 2A (design-animation audit §3.3-A, transient-feedback row): one-shot
// badge feedback beats delivered through WM_BADGE_FEEDBACK (WM_USER + 207).
// Orthogonal to EffectiveBadgeStatus: a feedback beat never rewrites status_,
// and a new BeginTranslating()/pause cancels a beat that is still running.
enum class BadgeFeedback : int {
    Success = 0,  // 380 ms emerald ripple + checkmark crossfade
    Error = 1,    // 320 ms damped shake applied to the window origin
    Bypass = 2    // 260 ms alpha dip 217 -> 150 -> 217
};

// 261122_0001 A4 (F9): the badge's {c}/{t} token fill for the localized
// progress label (StringId::BadgeTranslatingProgress). The Translating arm of
// FloatingBadge::Render calls exactly this function, so Render() output is
// unchanged; it is declared here (not file-local) because it is a PURE string
// transform - no Direct2D, no window - and was otherwise unreachable from the
// unit suite, which left a {c}/{t} swap uncaught (only the arm precedence and
// the per-locale token presence were pinned). index/total are the 1-based
// chunk counter and the plan total; unknown tokens are left untouched.
std::wstring BadgeFillProgressTokens(std::wstring text, std::size_t index, std::size_t total);

// ---------------------------------------------------------------------------
// V10F (261122_0002 P3-C2, UX-3 Option A): the badge pill carries three hit
// zones, so the single-click deferral only ever applies to the medallion:
//   * left medallion - the legacy single click (cancel in flight / toggle
//                      active), still armed on kTimerSingleClick so the OS
//                      double-click window can never lose a click to a cancel
//                      (V10F BUG-01 stays fixed).
//   * center label   - SRC / arrow / TGT each own one slice and dispatch on
//                      WM_LBUTTONUP with no deferral (the audit's "eliminate
//                      the 500 ms lag on the language-pair zone"). A
//                      double-click that STARTS on a language slice skips the
//                      legacy double-click swap because the slice already ran
//                      its action on the first click.
//   * right mini-tag - engine tag text ("G"/"L"/"AI"/"U") plus an optional
//                      auto-send marker; its own click callback.
// Right-click menu, drag move, hover restore and the 5 s idle fade are all
// untouched. The boundaries are produced by Render() from the measured label
// runs; the pure planner below is the ONLY place they are interpreted, which
// is what the unit suite pins (no Win32, constexpr).
enum class BadgeZone : int {
    None = -1,      // outside the pill
    Medallion = 0,  // left medallion + the gap up to the label (legacy toggle)
    Source = 1,     // SRC run of the language pair
    Swap = 2,       // the arrow between SRC and TGT
    Target = 3,     // TGT run of the language pair
    Tag = 4         // right engine mini-tag chip
};

// Zone boundaries in DIP - the badge's authored coordinate space, the same one
// current_width_ and the DirectWrite layout metrics live in. `*_begin` are
// inclusive left edges; a value <= 0 means "not laid out yet" and every point
// falls back to the medallion (so a badge that never rendered keeps the legacy
// whole-pill toggle). tag_begin == -1 means no chip is shown.
struct BadgeZoneLayout {
    int source_begin = 0;
    int swap_begin = 0;
    int target_begin = 0;
    int tag_begin = -1;
};

// R1-04 / R1-05 (261128_0001 fix round 1), doc corrected by R2-12 (fix round
// 3): the ACTUAL geometry the last Render() committed, in window-buffer DIPs
// (origin = the layered window's top-left). Published so the unit suite can
// pin the shadow-halo contract on the real layout instead of restating the
// formula: current_width_ IS the full padded WINDOW DIP width (pill +
// 2*kShadowPadDip; the halo is reserved once, in needed_width — the pre-R1-04
// double-add that made this ambiguous is gone), so window_dip_width carries
// the same value, and the pill card spans [pad+0.5, width-pad-0.5], i.e. both
// halo rings measure shadow_pad + the 0.5 antialias inset (8.5 DIP at the
// shipped pad). The height axis is the counterpart: kHeight stays the
// UNPADDED pill height and window_dip_height = kHeight + 2*shadow_pad.
// tag_* stay (0,0,0,0) while no chip is shown; a never-rendered badge keeps
// window_dip_width == 0 so the pins can detect vacuity.
struct BadgeGeometry {
    float pill_left = 0.0f;
    float pill_top = 0.0f;
    float pill_right = 0.0f;
    float pill_bottom = 0.0f;
    float tag_left = 0.0f;
    float tag_top = 0.0f;
    float tag_right = 0.0f;
    float tag_bottom = 0.0f;
    // DrawTextLayout origin Y of the two glyph bands (both measured against a
    // kHeight band with CENTER paragraph alignment, so the ink center is
    // *_text_top + kHeight/2 — R1-05 is exactly this line for the chip).
    float label_text_top = 0.0f;
    float tag_text_top = 0.0f;
    float tag_band_height = 0.0f; // the layout band the chip label was measured in
    int window_dip_width = 0;   // the full window DIP width; current_width_ carries
                                // this SAME padded value (pill + 2*shadow_pad)
    int window_dip_height = 0;  // kHeight + 2*shadow_pad
    int shadow_pad_dip = 0;     // the pad the render actually used
    bool has_tag = false;
};

// PURE zone planner. Right-to-left precedence turns the four boundaries into a
// TOTAL partition of the pill, so every in-pill x maps to exactly one zone and
// no click is ever swallowed by a gap between runs:
//   [tag_begin, width)      -> Tag       (when a chip is shown)
//   [target_begin, ...)     -> Target
//   [swap_begin, ...)       -> Swap
//   [source_begin, ...)     -> Source
//   [0, source_begin)       -> Medallion (legacy single click)
// Out-of-pill x (negative, >= width, or a non-positive width) -> None.
constexpr BadgeZone BadgeZoneForPoint(int x, int width, const BadgeZoneLayout& layout) noexcept {
    if (width <= 0 || x < 0 || x >= width) {
        return BadgeZone::None;
    }
    if (layout.tag_begin >= 0 && layout.tag_begin < width && x >= layout.tag_begin) {
        return BadgeZone::Tag;
    }
    if (layout.target_begin > 0 && layout.target_begin < width && x >= layout.target_begin) {
        return BadgeZone::Target;
    }
    if (layout.swap_begin > 0 && layout.swap_begin < width && x >= layout.swap_begin) {
        return BadgeZone::Swap;
    }
    if (layout.source_begin > 0 && layout.source_begin < width && x >= layout.source_begin) {
        return BadgeZone::Source;
    }
    return BadgeZone::Medallion;
}

// The int the zone-language callback receives: 0 = source, 1 = swap,
// 2 = target, -1 for the zones that are not part of the language pair.
constexpr int BadgeZoneLanguageIndex(BadgeZone zone) noexcept {
    switch (zone) {
        case BadgeZone::Source: return 0;
        case BadgeZone::Swap:   return 1;
        case BadgeZone::Target: return 2;
        case BadgeZone::Medallion:
        case BadgeZone::Tag:
        case BadgeZone::None:
        default:                return -1;
    }
}

// True for the zones that dispatch on WM_LBUTTONUP WITHOUT the single-click
// deferral (the language slices and the engine tag). The medallion keeps the
// deferral; WM_LBUTTONDBLCLK consults this too, so a double-click on an
// immediate zone never runs a second action.
constexpr bool BadgeZoneIsImmediate(BadgeZone zone) noexcept {
    return zone == BadgeZone::Source || zone == BadgeZone::Swap ||
           zone == BadgeZone::Target || zone == BadgeZone::Tag;
}

class FloatingBadge {
public:
    using ClickCallback = std::function<void()>;

    FloatingBadge();
    ~FloatingBadge();

    // Creates the layered Direct2D pill badge window with optional initial position
    bool Create(HINSTANCE hInstance, std::wstring_view src_code = L"Auto", std::wstring_view tgt_code = L"EN", int initial_x = -1, int initial_y = -1);

    // Closes and destroys the badge window
    void Destroy();

    // 261226_0001 Wave 0 Unit A: effective active state comes only from
    // KeyboardHook::EffectiveActive(). Translating scopes are counted so
    // overlapping worker paths cannot overwrite a pause.
    void SetEffectiveActive(bool effective_active);

    class BadgeTranslatingScope {
    public:
        explicit BadgeTranslatingScope(FloatingBadge& badge);
        ~BadgeTranslatingScope();
        BadgeTranslatingScope(const BadgeTranslatingScope&) = delete;
        BadgeTranslatingScope& operator=(const BadgeTranslatingScope&) = delete;
        BadgeTranslatingScope(BadgeTranslatingScope&&) = delete;
        BadgeTranslatingScope& operator=(BadgeTranslatingScope&&) = delete;
    private:
        FloatingBadge& badge_;
    };

    BadgeStatus StatusForTest() const;

    // 261121_0002 (T4 badge progress): multi-chunk translation progress.
    // Both marshal to the GUI thread like the effective-state setters. SetProgress
    // stores (index, total); a (0,0) payload clears the numbers so the next
    // render falls back to the plain "Translating" label. SetCancellingThreadSafe
    // drives the "Cancelling…" overlay shown while a cancel is being honored.
    void SetProgress(std::size_t index, std::size_t total);
    void SetCancellingThreadSafe(bool cancelling);

    // Updates source and target language codes (thread-safe)
    void SetLanguages(std::wstring_view src_code, std::wstring_view tgt_code);

    // Shows or hides the badge window
    void SetVisible(bool visible);
    bool IsVisible() const;

    // Repositions badge on desktop
    void SetPosition(int x, int y);

    using ActionCallback = std::function<void()>;
    using PositionCallback = std::function<void(int x, int y)>;

    // Sets callbacks for user interaction
    void SetClickCallback(ActionCallback cb);
    void SetDoubleClickCallback(ActionCallback cb);
    void SetRightClickCallback(ActionCallback cb);
    void SetPositionCallback(PositionCallback cb);

    // V10F (261122_0002 P3-C2, UX-3 Option A): 3-zone interaction. Additive
    // only - every callback above keeps its exact pre-existing contract (the
    // medallion click still arrives through the kTimerSingleClick deferral,
    // the double-click still swaps languages, the right click still opens the
    // menu, and a drag still only reports its new position).
    using ZoneClickCallback = std::function<void(int zone)>;
    // SRC (0) / swap (1) / TGT (2) slice click, fired on WM_LBUTTONUP with no
    // deferral. See BadgeZoneLanguageIndex for the numbering.
    void SetZoneLanguageClickCallback(ZoneClickCallback cb);
    // Center-arrow executor. When set it is the ONLY swap executor: the zone
    // language callback is NOT also given zone 1, so wiring both cannot make
    // main.cpp swap twice.
    void SetSwapRequestCallback(ActionCallback cb);
    // Engine mini-tag click (the third zone).
    void SetTagClickCallback(ActionCallback cb);
    // Right mini-tag content: a short engine badge ("G", "L", "AI", "U", ...).
    // nullptr or L"" hides the chip unless SetAutoSendIndicator(true) is on.
    // Thread-safe: the value is stored under data_mutex_ and a GUI marshal
    // only re-renders (the SetLanguages discipline), so no reorder hazard.
    void SetEngineTag(const wchar_t* tag);
    // Appends the auto-send marker to the mini-tag while auto-send (Enter) is
    // enabled. Thread-safe, same marshaling as SetEngineTag.
    void SetAutoSendIndicator(bool on);
    // Snapshot of the last rendered boundaries (DIP) and a physical-pixel
    // client-x hit test through the same pure planner the window uses, so a
    // caller (main.cpp zone tooltips) cannot drift from the real hit boxes.
    BadgeZoneLayout GetZoneLayout() const;
    BadgeZone HitTestZone(int client_x) const;
    // R1-04/R1-05 geometry snapshot of the last Render() (window-buffer
    // DIPs). Test-visible; production consumers use the zone layout above.
    BadgeGeometry GetGeometry() const;

    HWND GetHwnd() const { return hwnd_; }
    int GetCurrentWidth() const { return current_width_; }
    void Invalidate() { Render(); }
    void RefreshTheme() { Render(); }
    // 260922_0001 A4 (fix plan §4.1-A): after an EndDraw device-lost, Render()
    // recreates the target and re-renders exactly once. reentry_allowed caps
    // the recursion depth at 2 (top pass true -> recovery pass false); the
    // recovery pass is a plain call on the same (GUI) thread, so the only
    // re-lock it performs is render_mutex_ — hence the recursive mutex below.
    void Render(bool reentry_allowed = true);

    // 261226_0001 Wave 0 Unit A: SET_STATUS is a value-free wake-up. The
    // setter stores effective_active_/translating_count_ under data_mutex_
    // before posting, so a reordered message can only trigger a re-render.
    static constexpr UINT WM_BADGE_SET_STATUS = WM_USER + 201;
    static constexpr UINT WM_BADGE_SET_LANGS  = WM_USER + 202;
    // 261121_0002 (T4 badge progress): WM_USER+203/204 verified free across
    // src/ (grep WM_USER + 20x hits only the two ids above; main.cpp has none).
    // SET_PROGRESS carries MAKELONG(index, total); a (0,0) payload clears the
    // numbers. SET_CANCELLING carries the bool in wParam (0/1).
    static constexpr UINT WM_BADGE_SET_PROGRESS   = WM_USER + 203;
    static constexpr UINT WM_BADGE_SET_CANCELLING = WM_USER + 204;

    // V10F P3-C2 (UX-3 Option A): WM_USER+205/206 verified free across src/
    // (only 201-204 above are claimed; no other WM_USER + 20x site exists).
    // Both are PURE re-render notifications: the setter already stored the
    // value under data_mutex_ before posting (the SetLanguages discipline), so
    // a reordered message can only ever cause an extra render, never a stale
    // value.
    static constexpr UINT WM_BADGE_SET_TAG      = WM_USER + 205;
    static constexpr UINT WM_BADGE_SET_AUTOSEND = WM_USER + 206;

    // 261227 2A (audit §3.3-A transient-feedback row): WM_USER + 207 verified
    // free across src/ (201-206 are the only claimed ids above). The payload
    // is the BadgeFeedback enum in wParam; the arm starts the beat on the GUI
    // thread exactly like the other marshaled setters.
    static constexpr UINT WM_BADGE_FEEDBACK = WM_USER + 207;
    // Thread-safe feedback trigger (the SetLanguages marshal discipline): the
    // GUI thread runs the beat inline, every other thread posts the message.
    void ShowFeedbackThreadSafe(BadgeFeedback feedback);

    // V10F P3-C2 (UX-3 Option A): the 5 s idle fade floor moves 20% -> 45%.
    // At 51/255 the pill was barely legible over a dark editor, which made the
    // new zone affordances undiscoverable; 115/255 keeps the pill clearly
    // "resting" without hiding them. kFullAlpha (85%) is the hover/activity
    // level every Set* path restores.
    static constexpr BYTE kIdleAlpha = 115;
    static constexpr BYTE kFullAlpha = 217;

private:
    static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    void UpdateAlpha(BYTE alpha);
    void ResetIdleTimer();
    // 261029_0001 U-I (R1-21): re-run the Create/drag clamp against the live
    // monitor union after the display topology changed (monitor unplugged /
    // undocked / resolution changed). No-op when no monitor is attached.
    void ReclampToVisibleMonitors();
    void ReallocateBuffer(int width, int height); // physical px buffer
    // REQ-R15 (audit §5 latent item 3): the layout (current_width_, kHeight)
    // is authored in DIPs; the window, DIB buffer, and UpdateLayeredWindow
    // live in PHYSICAL pixels of the monitor the badge sits on. PhysW/PhysH
    // perform the conversion with the current dpi_.
    int PhysW() const;
    int PhysH() const;
    void RebindRenderTarget();
    // R6 Phase 3 (audit item 4, plan §3.1 A3): recreate the DC render target
    // (+ device-dependent logo bitmap) after EndDraw returns
    // D2DERR_RECREATE_TARGET, so a driver reset cannot leave the badge a
    // permanently blank pill.
    // 260922_0001 A4: returns true only when the target was recreated and
    // rebound — Render() uses it to decide between the one-shot recovery
    // re-render and skipping the UpdateAlpha commit of stale/blank pixels.
    bool RecreateAfterDeviceLost();
    void LoadLogoBitmap();
    // V10F P3-C2 (UX-3 Option A): run the callback for an already-latched
    // zone. GUI thread only (called from WndProc / WM_TIMER), like the state
    // fields below.
    void DispatchZoneClick(BadgeZone zone);
    void BeginTranslating();
    void EndTranslating();
    // 261227 2A: GUI-side status-change hook - cancels a feedback beat on a
    // new BeginTranslating/pause and restarts the orbital clock on the
    // Translating edge (called from the three setters' GUI fast paths and the
    // WM_BADGE_SET_STATUS arm; never holds data_mutex_ while it cancels).
    void OnStatusChangedGui();

    // ---- 261227 2A wave-2 overlay choreography (audit §3.3-A) --------------
    // Every method below runs on the GUI thread (the WndProc / timer thread);
    // the cross-thread entry points marshal through PostMessage like the
    // existing Set* setters. New paint lives here or in DrawBusyOverlay /
    // DrawFeedbackOverlay - the pinned Render()/WndProc lines stay untouched.
    bool OnGuiThread() const;
    // Registers the single AnimationScheduler callback on demand. Auto-kill:
    // OnAnimTick unregisters when every channel has settled, so the scheduler
    // owns 0 timers (and 0% CPU) outside an active beat.
    void EnsureAnimRunning();
    void OnAnimTick(float dt);
    // Entrance (200 ms EaseOutQuart) / exit (130 ms EaseInCubic -> SW_HIDE).
    void BeginEntrance();
    void BeginExit();
    void FinishExit();
    // Idle dim (420 ms EaseInOutCubic 217->115) / wake (140 ms EaseOutCubic).
    // Dim/wake are compositor-only: UpdateAlpha + UpdateLayeredWindow, no D2D.
    void BeginIdleDim();
    void BeginWake();
    // Zone hover wash: 110 ms in / 150 ms out (0 -> 0.55 surface_hover),
    // resolved from hovered_zone_ (a wash zone eases in, anything else out).
    void BeginWashForHoveredZone();
    // Transient feedback (GUI side of WM_BADGE_FEEDBACK).
    void StartFeedback(BadgeFeedback feedback);
    void CancelFeedback();
    // Deferred shrink: the one window/DIB reallocation after the width spring
    // settles (expand allocates immediately, at max(cur, target)).
    void FinishWidthShrink();
    // Spring-driven drawn-card width, clamped to the live DIB.
    float DrawWidthDip() const;
    // P0-09 right-edge anchor decision, shared by the morph paint and the
    // deferred shrink resize.
    bool ShouldRightAnchor() const;
    // Locale-accurate DWrite formats (CloneFormatWithLocale, active UI locale).
    void SyncFormatLocale();
    // Lazily baked, factory-lifetime path geometries (zero per-frame alloc).
    void EnsureOverlayGeometries();
    void DrawBusyOverlay(const ui::ThemeTokens& theme,
                         float center_x, float center_y, float medal_radius,
                         const D2D1_RECT_F& card);
    void DrawFeedbackOverlay(const ui::ThemeTokens& theme,
                             const D2D1_COLOR_F& medal_fill,
                             float center_x, float center_y, float medal_radius,
                             const D2D1_RECT_F& card);
    // Error shake: compositor-only PresentAt at base_origin + dx(t).
    void PresentErrorShake(float t_seconds);
    void PresentErrorRest();
    // 261227 FR-W2-A: re-anchors the shake's rest origin on the LIVE window
    // rect so a move made by another path mid-beat survives the restore.
    void RebaseFeedbackOrigin();

    mutable std::mutex data_mutex_;
    // 260922_0001 A4: std::mutex -> std::recursive_mutex. The one-shot
    // device-lost recovery pass runs as Render(false) from inside the locked
    // Render() body; a NON-recursive lock_guard would self-deadlock on that
    // re-entry (std::mutex is UB/deadlock when locked by its owning thread).
    // Cross-thread semantics are unchanged: only the GUI message thread ever
    // calls Render (worker-side state setters marshal via PostMessage, see the
    // REQ-R10 seam comments), and the recursion is depth-capped at 1 by
    // reentry_allowed.
    mutable std::recursive_mutex render_mutex_;

    HWND hwnd_ = nullptr;
    HINSTANCE hInstance_ = nullptr;
    BadgeStatus status_ = BadgeStatus::Active;
    bool effective_active_ = true;
    int translating_count_ = 0;
    // 261121_0002 (T4 badge progress): chunk progress numbers + cancel
    // overlay flag. Guarded by data_mutex_ like status_/src_code_/tgt_code_;
    // read by Render() for the Translating arm only. (0,0) means "no progress
    // to show" and keeps short/single-chunk labels byte-identical.
    std::size_t progress_index_ = 0;
    std::size_t progress_total_ = 0;
    bool cancelling_ = false;
    std::wstring src_code_ = L"Auto";
    std::wstring tgt_code_ = L"EN";
    // V10F P3-C2 (UX-3 Option A): right mini-tag content. Guarded by
    // data_mutex_ (SetEngineTag / SetAutoSendIndicator may be called from the
    // engine/worker threads and marshal exactly like SetLanguages).
    std::wstring engine_tag_;
    bool auto_send_indicator_ = false;
    std::atomic<bool> visible_{true};
    BYTE current_alpha_ = kFullAlpha; // 85% opacity default
    bool is_hovered_ = false;
    // V10F P3-C2: zone interaction state. GUI-thread-only, the same ownership
    // is_hovered_ above has (written in WndProc, read by Render).
    BadgeZone press_zone_ = BadgeZone::Medallion;       // zone under the press
    BadgeZone hovered_zone_ = BadgeZone::None;          // drives hover wash/cursor
    BadgeZoneLayout zone_layout_;                       // written by Render()
    // R1-04/R1-05: the last Render() pass's committed geometry, published
    // under data_mutex_ with the zone layout above (same snapshot, same lock).
    BadgeGeometry geometry_;
    // R1-04 (fix round 1): the DIP WINDOW width (pill + 2*kShadowPadDip
    // halo), recomputed by Render(); PhysW() scales it without re-padding.
    int current_width_ = 240;
    UINT dpi_ = 96;           // REQ-R15: DPI of the monitor hosting the badge

    // REF-3.6: GDI DIB + memory DC + DC render-target lifetime moved to the
    // shared RAII owner. dc_render_target_ below is a NON-OWNING alias into
    // renderer_.target(), kept in sync at the three points where the target
    // changes (Create / RecreateAfterDeviceLost / Destroy) so the render code
    // referencing it stays untouched.
    LayeredD2DRenderer renderer_;

    // Direct2D & DirectWrite COM pointers
    ID2D1Factory* d2d_factory_ = nullptr;
    ID2D1DCRenderTarget* dc_render_target_ = nullptr; // alias of renderer_.target()
    ID2D1Bitmap* logo_bitmap_ = nullptr;
    IDWriteFactory* dwrite_factory_ = nullptr;
    IDWriteTextFormat* text_format_ = nullptr;
    IDWriteTextFormat* code_format_ = nullptr;

    ActionCallback click_callback_;
    ActionCallback double_click_callback_;
    ActionCallback right_click_callback_;
    PositionCallback position_callback_;
    // V10F P3-C2 (UX-3 Option A): zone callbacks. swap_request_callback_ is
    // the dedicated arrow executor; the zone callback still receives 1 when no
    // swap executor is wired (exactly one of them runs per arrow click).
    ZoneClickCallback zone_click_callback_;
    ActionCallback swap_request_callback_;
    ActionCallback tag_click_callback_;

    // V10F P3-C2: engine mini-tag geometry (DIP). kMaxEngineTagChars keeps the
    // chip a tag rather than a second label ("AI" + the auto-send marker fits
    // the 4-char budget); longer values are truncated at the setter.
    static constexpr std::size_t kMaxEngineTagChars = 4;
    static constexpr float kTagFontSize = 9.5f;
    static constexpr float kTagPadX = 5.0f;
    static constexpr float kTagMinWidth = 22.0f;
    static constexpr float kTagHeight = 18.0f;
    static constexpr float kTagRadius = 4.0f;
    static constexpr float kTagGap = 7.0f;
    // Used only when DirectWrite refuses the tag layout: a rough Consolas
    // advance keeps the chip placed (the label still renders exactly).
    static constexpr float kTagFallbackAdvance = 6.0f;

    static constexpr int kDefaultWidth = 240;
    static constexpr int kHeight = 38;
    // 261128_0001 (designer-report.md §3): soft-shadow halo reserved around the
    // pill. The layered window/DIB is 2*kShadowPadDip DIP larger than the pill
    // in both axes so DrawElevatedCard's expanding shadow layers never clip at
    // the DIB edge; the pill card itself is inset by this pad in Render().
    static constexpr int kShadowPadDip = 8;
    static constexpr float kRadius = 19.0f;
    static constexpr UINT_PTR kTimerIdle = 1001;
    static constexpr UINT_PTR kTimerSingleClick = 1002;
    // 261029_0001 U-I (R1-21): one topology change arrives as a BURST of
    // WM_DISPLAYCHANGE messages (mode set, then the DPI/arrangement settle), so
    // the re-clamp is armed on this timer and re-armed by each further message:
    // SetTimer with an existing id restarts the countdown, collapsing the burst
    // into one reposition. Same SetTimer/WM_TIMER idiom as kTimerIdle above.
    static constexpr UINT_PTR kTimerDisplayChange = 1003;
    static constexpr DWORD kDisplayChangeDebounceMs = 250;
    static constexpr DWORD kIdleTimeoutMs = 5000;
    // 261227 2A: one-shot cleanup for the reduced-motion static feedback tint
    // (300 ms border tint; the AnimationScheduler runs 0 timers under reduced
    // motion, so the tint needs its own plain WM_TIMER).
    static constexpr UINT_PTR kTimerFeedbackStatic = 1005;
    static constexpr DWORD kFeedbackStaticTintMs = 300;

    bool is_mouse_down_ = false;
    // REQ-052 P3: single-click timer delay, captured once at Create() from
    // GetDoubleClickTime() (the OS double-click window, default 500ms). The
    // old fixed 220ms fired the pause-toggle action before a 250-350ms
    // double-click arrived and could cancel it via WM_LBUTTONDBLCLK.
    UINT single_click_delay_ms_ = 220; // overwritten in Create()
    bool is_dragging_ = false;
    POINT drag_start_cursor_ = {};
    POINT drag_start_window_ = {};

    // ---- 261227 2A choreography state (GUI-thread only) --------------------
    // ONE scheduler instance owned by the badge; the callback id is 0 whenever
    // no beat is registered (auto-kill = 0 idle CPU).
    ui::AnimationScheduler anim_scheduler_;
    int anim_cb_id_ = 0;

    // Entrance / exit: alpha 0->217, y +6->0, scale 0.94->1.0 (200 ms
    // EaseOutQuart); exit 130 ms EaseInCubic (alpha->0, scale->0.96) then
    // SW_HIDE. The frame transform is applied INSIDE the 8 DIP halo, so the
    // DIB size never changes.
    ui::motion::Tween enter_alpha_;
    ui::motion::Tween enter_y_;
    ui::motion::Tween enter_scale_;
    bool entrance_running_ = false;
    bool exit_running_ = false;
    float frame_scale_ = 1.0f;
    float frame_y_dip_ = 0.0f;

    // Idle dim / wake (alpha-only fast path).
    ui::motion::Tween idle_alpha_;
    bool idle_running_ = false;

    // Zone hover wash amount, 0..1 (Render multiplies by 0.55 surface_hover).
    ui::motion::Tween wash_;
    bool wash_running_ = false;

    // Pill width morph: Spring1D (k=380, zeta=0.92) on the drawn card width.
    // current_width_ (layout/window truth) jumps to the target immediately;
    // the DIB allocates once at max(cur, target) and the shrink happens once
    // on settle (width_shrink_pending_ -> FinishWidthShrink).
    ui::motion::Spring1D width_spring_{380.0f, 0.92f};
    bool width_morphing_ = false;
    bool width_shrink_pending_ = false;
    bool layout_committed_ = false;
    int buffer_px_w_ = 0;  // live DIB width in physical px (>= PhysW() while
                           // a shrink morph is pending; == PhysW() at rest)

    // Translating Active overlay phases (seconds, loop where noted).
    float busy_arc_t_ = 0.0f;      // 1100 ms orbital loop
    float busy_halo_t_ = 0.0f;     // 1600 ms breathing loop
    float busy_shimmer_t_ = 0.0f;  // 1800 ms diagonal shimmer loop
    bool busy_armed_ = false;      // phases reset on each entry into Translating

    // Transient feedback beat (orthogonal to status_).
    BadgeFeedback feedback_kind_ = BadgeFeedback::Success;
    float feedback_t_ = 0.0f;
    bool feedback_active_ = false;
    // 261227 FR-W2-A: rest origin of the CURRENT shake frame (re-based off the
    // live rect by RebaseFeedbackOrigin), never the stale capture from beat
    // start; feedback_dx_px_ is the x offset this beat last applied, so the
    // final commit lands on the real origin with no residual displacement.
    POINT feedback_origin_ = {};
    int feedback_dx_px_ = 0;
    bool feedback_origin_valid_ = false;

    // Locale tag the live text formats were last cloned under.
    std::wstring format_locale_tag_;

    // Zero-COM-allocation brush cache for the animated overlays.
    ui::CardBrushCache brushes_;
    // Factory-lifetime path geometry (device-independent; released in Destroy).
    ID2D1PathGeometry* busy_arc_geo_ = nullptr;   // 240 deg sweep, r = 11.2
    ID2D1PathGeometry* swap_icon_geo_ = nullptr;  // icons::AddSwap glyph
    ID2D1PathGeometry* check_icon_geo_ = nullptr; // icons::Check glyph
};

} // namespace emebalachat
