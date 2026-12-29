#pragma once

// 261226_0001 F6 (v0.10.14): first-run interactive tutorial — a fully
// language-free (ZERO on-screen text) animated Direct2D window that teaches
// the product's core gestures by motion only:
//   S1 select + dual drag bar (translate) -> glyph morph
//   S2 explain -> popover rises + mode pills sweep
//   S3 F9 pause/resume, typing, in-place translation, back-translation verify, Enter
//   S4 engine picker (4 tiles) + "change anytime" orbit
//   S5 done check + hold
// Storyboard (authoritative):
//   docs/261226_0001_session_v0.10.14-implementation/prototypes/tutorial/
//   design-spec.md (+ the index.html prototype; ?t=<ms> freezes a frame).
// Loop = 36000 ms, logical stage 860x540 DIP, letterboxed/centered.
// 261229 (layout fit): the letterbox is computed from the ACTUAL client
// rectangle on every frame (PlanStageFit: one uniform scale + centered
// offsets), and every wordless "caption" glyph run is fitted into the box
// that hosts it (shrink-to-fit), so no scene content paints outside its
// container or the client at any DPI (96..240) or client size.
//
// LANGUAGE-FREE CONTRACT: the visuals carry no text in any language and this
// module adds ZERO StringIds. The window's accessibility name reuses the
// existing AppName StringId (never painted — the window is borderless).
//
// Time is injectable (SetClockForTest) and deterministic frames can be
// rendered offscreen to PNG without showing a window (RenderFrameForTest),
// mirroring the AboutWindow / SP-3a headless render seam.
//
// 261227 2F (audit P1-10 / P2-08): scene-step pacing + theme tokens.
//   * Animated playback rides the shared ui::AnimationScheduler (15 ms tick)
//     and auto-kills it whenever the frame is static; the pacing is then a
//     single ONE-SHOT scene timer. Reduced motion (SPI_GETCLIENTAREAANIMATION
//     == FALSE) renders each scene's static keyframe exactly once, paces the
//     steps with that one-shot scene timer, and arms ZERO animation timers.
//   * WM_DPICHANGED is handled: the stage is re-planned for the new DPI, the
//     device-dependent painter resources are recreated at the new physical
//     size and the current frame is re-rendered once.
//   * Every palette color is a ui::ThemeTokens field of the active theme
//     (Editorial / Monolith included); only the Google "G" brand mark keeps
//     its fixed third-party colors.

#include <windows.h>
#include <d2d1.h>

#include <functional>
#include <memory>

namespace emebalachat {

enum class TutorialOutcome {
    Completed, // the full 36000 ms timeline ran to its end
    Skipped,   // Esc / close icon / right-click
};

namespace tutorial {

// ---- pure timeline / layout contracts (headless-testable) -----------------

inline constexpr int kSceneCount = 5; // S1..S5; scene index 5 = hold tail
inline constexpr float kStageWidthDip = 860.0f;
inline constexpr float kStageHeightDip = 540.0f;
inline constexpr double kLoopMs = 36000.0;
inline constexpr double kHoldTailStartMs = 33000.0;

// Scene window starts (S1 0, S2 6600, S3 13600, S4 25200, S5 30600) plus the
// hold tail start (33000). kLoopMs is the end of the loop.
inline constexpr double kSceneStartMs[kSceneCount + 1] = {
    0.0, 6600.0, 13600.0, 25200.0, 30600.0, 33000.0};

// Duration of each scene index (0..4 scenes, 5 hold tail) — sums to kLoopMs
// (S5 spans 30600..33000 = 2400 ms, hold tail 33000..36000 = 3000 ms).
inline constexpr int kSceneDurationMs[kSceneCount + 1] = {
    6600, 7000, 11600, 5400, 2400, 3000};

// 0..4 = scene index; 5 = hold tail (33000..35999).
int SceneIndexAt(double time_ms);
// Maps any time (including negative / past the loop) into [0, kLoopMs).
double LoopTime(double time_ms);
// Fast-forward target: the next scene boundary strictly after time_ms, or the
// scene start + hold boundary; kLoopMs means "complete the tutorial".
double NextBoundaryAfter(double time_ms);

// ---- 261227 2F (audit P1-10): scene-step pacing contract -------------------

// Half-width of the scene-boundary luminance veil window (ms) and the length
// of the loop-end boundary window that closes the hold tail.
inline constexpr double kBoundaryWindowMs = 380.0;
// Static hold inside the hold tail: the animated frame is constant from the
// chrome flip at 33000 (cursor hidden, S5 check drawn on, last ripple dead at
// 32820, veil floor 0.10) until the loop-end boundary window opens at 35620.
inline constexpr double kStaticHoldStartMs = 33000.0;
inline constexpr double kStaticHoldEndMs = kLoopMs - kBoundaryWindowMs; // 35620
// True while the animated frame at time_ms is constant: the AnimationScheduler
// must hold zero entries (its 15 ms timer is killed) across this span.
bool IsStaticHold(double time_ms);
// First time strictly after time_ms at which the animated frame changes again:
// kStaticHoldEndMs inside the static hold, else the next scene boundary, else
// kLoopMs when the play completes first.
double NextMotionWakeMs(double time_ms);
// Scene-boundary luminance veil (peak 0.20) + 0.10 during the hold tail.
float VeilAlpha(double time_ms);
// S3 pause dim amount 0..1 (0 outside S3); the F9-paused badge frame is 1.
float BadgeDimAmount(double time_ms);
// S4 selection: default cube (false) -> bolt (true) at local 2300 ms.
bool EnginePickIsBolt(double time_ms);
// Reduced-motion keyframe: a fully-built static frame inside each scene
// (index 5 = hold tail).
double StaticKeyframeMs(int scene_index);
// First-run trigger predicate: only after the privacy notice was dismissed,
// only while the tutorial record is still false, and only with no modal open.
bool ShouldShowFirstRunTutorial(bool privacy_notice_dismissed, bool tutorial_shown,
                                bool any_modal_open);

enum class ChromeHit {
    None,
    Replay, // 28 DIP hit square centered on (790, 28)
    Skip,   // 28 DIP hit square centered on (826, 28)
};
ChromeHit HitTestChromeDip(float x_dip, float y_dip);

struct Placement {
    int x = 0;
    int y = 0;
    int width_px = 0;
    int height_px = 0;
};
// Center the 860x540 DIP stage on `work_px` at `dpi`, scaling down
// proportionally when the work area is smaller than the stage.
Placement PlanPlacement(const RECT& work_px, UINT dpi);

// 261229 (layout fit): the stage -> client mapping derived from the ACTUAL
// client rectangle (physical px). The 860x540 DIP stage is letterboxed
// uniformly (the SVG preserveAspectRatio="xMidYMid meet" contract): one
// scale (min of width and height ratios) and centered offsets, so the whole
// scene is always inside the client at any DPI or client size. scale_x ==
// scale_y always; offset_dip_* is the top-left of the letterboxed stage in
// DIP of the client.
struct StageFit {
    float scale_x = 1.0f;
    float scale_y = 1.0f;
    float offset_dip_x = 0.0f;
    float offset_dip_y = 0.0f;
};
StageFit PlanStageFit(int client_w_px, int client_h_px, UINT dpi);
// Maps a client point in physical px to logical stage DIP coordinates (the
// inverse of PlanStageFit, used by hit testing and cursor checks).
void ClientPxToStageDip(const StageFit& fit, UINT dpi, int client_x_px, int client_y_px,
                        float& x_dip, float& y_dip);

// Pure inspection of what a frame at time_ms depicts (renderer-consistent —
// the renderer uses the same helpers).
struct FrameProbe {
    int scene = 0;
    float veil_alpha = 0.0f;
    float badge_dim = 0.0f;
    bool engine_pick_bolt = false;
    bool cursor_visible = false;
};
FrameProbe ProbeFrame(double time_ms);

} // namespace tutorial

class TutorialWindow {
public:
    using OutcomeCallback = std::function<void(TutorialOutcome)>;

    TutorialWindow();
    ~TutorialWindow();
    TutorialWindow(const TutorialWindow&) = delete;
    TutorialWindow& operator=(const TutorialWindow&) = delete;

    // Registers the window class and creates the hidden layered window
    // (WS_EX_LAYERED | WS_EX_TOPMOST | WS_EX_TOOLWINDOW, borderless WS_POPUP).
    bool Create(HINSTANCE h_instance, OutcomeCallback on_outcome);
    // Centers the stage on the primary monitor work area, presents the first
    // frame before the window becomes visible, and starts the scene-step
    // pacing: the shared AnimationScheduler tick in animated mode, a single
    // one-shot scene timer (zero animation timers) in reduced motion. 261227 2F.
    void Show();
    // Hides + destroys the window (idempotent). Does NOT invoke the callback.
    void Close();
    // 261227 P1-01: destroys the tutorial HWND and shuts the Direct2D painter
    // down, releasing every COM object (ID2D1Factory, ID2D1DCRenderTarget, the
    // cached path geometries) BEFORE main.cpp's CoUninitialize(). Idempotent;
    // no outcome callback fires; a later Create() re-initializes the painter.
    void TutorialShutdown();
    bool IsVisible() const;
    HWND Hwnd() const;

    // Own-window test for the mouse-hook own-window exemptions. Thread-safe:
    // reads ONLY the atomic hwnd publication (no GUI-thread state).
    static bool OwnsPoint(POINT pt);
    // True while a tutorial window is published visible. Thread-safe (atomic):
    // lets the hook-thread Esc callback leave Esc to the focused tutorial window.
    static bool IsVisibleOnAnyThread();

    // ---- deterministic seams for headless verification --------------------
    // Injectable monotonic clock in ms. Default: steady_clock; Show() anchors
    // the timeline origin at clock().
    void SetClockForTest(std::function<double()> clock_ms);
    // Renders the frame at `time_ms` (loop-wrapped) into an offscreen DIB and
    // writes a real PNG (WIC). Needs no window and touches no desktop pixel;
    // the backdrop is composited opaque so the frame equals the prototype
    // artboard. Returns false on any failure.
    // 261229 probe: optional explicit physical size + backdrop alpha reproduce
    // the LIVE layered-window path (defaults = the offscreen artboard).
    bool RenderFrameForTest(double time_ms, const wchar_t* path, UINT dpi = 96, int width_px = 0,
                            int height_px = 0, float backdrop_alpha = 1.0f);
    // 261229 regression pin: renders the LIVE path (0.55 scrim) at an explicit
    // client size and verifies every pixel with meaningful alpha lies INSIDE
    // the letterboxed stage rect — the on-screen "animation escapes the
    // window" class can never return at any client geometry.
    bool CheckLivePathBoundsForTest(double time_ms, int width_px, int height_px, UINT dpi);
    // 261229 caption-sag pin: renders the LIVE path and verifies the bright
    // glyph ink found inside `region` (stage DIP) sits vertically within
    // [band_t, band_b] (stage DIP). Fails the moment a caption sags below its
    // host chip again (the hollow-figure GetBounds degeneration class).
    bool CheckCaptionInkBandForTest(double time_ms, int width_px, int height_px, UINT dpi,
                                    float region_l, float region_t, float region_r, float region_b,
                                    float band_t, float band_b);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

// 261227 P1-01: process-wide shutdown seam for main.cpp. Calls
// TutorialShutdown() on the live TutorialWindow instance (the first-run
// tutorial object in wWinMain) BEFORE CoUninitialize(), so the D2D COM
// objects release while the apartment is still initialized. No-op when no
// TutorialWindow was ever created.
void TutorialShutdown();

} // namespace emebalachat
