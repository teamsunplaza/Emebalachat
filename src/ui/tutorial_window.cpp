// 261226_0001 F6 (v0.10.14): first-run interactive tutorial — see
// tutorial_window.hpp for the contract and docs/261226_0001_session_v0.10.14-
// implementation/prototypes/tutorial/design-spec.md for the authoritative
// storyboard. The renderer below is a direct Direct2D port of the working
// HTML prototype (index.html in the same folder): same timings, easing
// curves, geometry, seeded script-neutral glyphs and theme-token roles
// (261227 2F replaced the Fluent/navy literals with ui::ThemeTokens fields).
// No text is ever drawn.

#include "tutorial_window.hpp"

#include "anim_scheduler.hpp" // 261227 2F: shared demand-driven 15 ms tick
#include "asset_loader.hpp"   // IsRecoverableDeviceLost
#include "diag_logger.hpp"
#include "dpi.hpp"
#include "layered_renderer.hpp"
#include "motion.hpp"         // 261227 2F: ReducedMotionEnabled gate
#include "theme.hpp"

#include "../i18n.hpp"

#include <d2d1.h> // 261229: explicit — the ink-bounds sink implements ID2D1SimplifiedGeometrySink
#include <wincodec.h>
#include <wrl/client.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

namespace emebalachat {
namespace tutorial {

// ---- pure timeline contract implementation --------------------------------

double LoopTime(double time_ms) {
    double t = std::fmod(time_ms, kLoopMs);
    if (t < 0.0) t += kLoopMs;
    return t;
}

int SceneIndexAt(double time_ms) {
    const double t = LoopTime(time_ms);
    if (t >= kSceneStartMs[5]) return 5;
    for (int i = kSceneCount - 1; i >= 0; --i) {
        if (t >= kSceneStartMs[i]) return i;
    }
    return 0;
}

double NextBoundaryAfter(double time_ms) {
    const double t = LoopTime(time_ms);
    for (int i = 1; i <= kSceneCount; ++i) {
        if (t < kSceneStartMs[i]) return kSceneStartMs[i];
    }
    return kLoopMs;
}

bool IsStaticHold(double time_ms) {
    // 261227 2F (audit P1-10): the renderer draws the SAME frame across
    // (33000, 35620): S5's check finishes at 30600+1500, the last ripple dies
    // at 30600+1600+620 = 32820, the chrome flip lands exactly at 33000 (and
    // the cursor's last leg ends at 33000, inclusive), RenderScene3/4/5 are
    // settled, and the 0.10 hold veil stays flat until the loop-end boundary
    // window opens 380 ms before kLoopMs.
    const double t = LoopTime(time_ms);
    return t > kStaticHoldStartMs && t < kStaticHoldEndMs;
}

double NextMotionWakeMs(double time_ms) {
    const double t = LoopTime(time_ms);
    if (t > kStaticHoldStartMs && t < kStaticHoldEndMs) return kStaticHoldEndMs;
    return NextBoundaryAfter(t);
}

float VeilAlpha(double time_ms) {
    const double t = LoopTime(time_ms);
    static const double kBounds[6] = {0.0, 6600.0, 13600.0, 25200.0, 30600.0, 36000.0};
    double v = 0.0;
    for (double b : kBounds) {
        const double d = std::fabs(t - b);
        if (d < kBoundaryWindowMs) {
            const double val =
                0.20 * std::sin(3.14159265358979323846 * (1.0 - d / kBoundaryWindowMs));
            if (val > v) v = val;
        }
    }
    if (t > 32800.0 && t < 36000.0) v = (std::max)(v, 0.10);
    return static_cast<float>(v);
}

float BadgeDimAmount(double time_ms) {
    const double t = LoopTime(time_ms) - 13600.0;
    if (t < 0.0) return 0.0f;
    const auto clamp01 = [](double v) { return v < 0.0 ? 0.0 : (v > 1.0 ? 1.0 : v); };
    const auto eio = [](double u) {
        return u < 0.5 ? 4.0 * u * u * u : 1.0 - std::pow(-2.0 * u + 2.0, 3.0) / 2.0;
    };
    const double dim_in = eio(clamp01((t - 2700.0) / (3100.0 - 2700.0)));
    const double dim_out = eio(clamp01((t - 5500.0) / (6000.0 - 5500.0)));
    return static_cast<float>(dim_in * (1.0 - dim_out));
}

bool EnginePickIsBolt(double time_ms) {
    const double t = LoopTime(time_ms);
    if (t < 25200.0 || t >= 30600.0) return false;
    return (t - 25200.0) >= 2300.0;
}

double StaticKeyframeMs(int scene_index) {
    // GLOBAL loop times: each is the fully-built frame inside its scene window
    // (S2 6600+6150, S3 13600+10950, S4 25200+4400, S5 30600+1800, hold 34500).
    static const double kKeyframes[kSceneCount + 1] = {
        4900.0, 12750.0, 24550.0, 29600.0, 32400.0, 34500.0};
    const int idx = (scene_index < 0) ? 0 : ((scene_index > kSceneCount) ? kSceneCount : scene_index);
    return kKeyframes[idx];
}

bool ShouldShowFirstRunTutorial(bool privacy_notice_dismissed, bool tutorial_shown,
                                bool any_modal_open) {
    return privacy_notice_dismissed && !tutorial_shown && !any_modal_open;
}

ChromeHit HitTestChromeDip(float x_dip, float y_dip) {
    const auto in_hit = [](float x, float y, float cx, float cy) {
        return x >= cx - 14.0f && x <= cx + 14.0f && y >= cy - 14.0f && y <= cy + 14.0f;
    };
    if (in_hit(x_dip, y_dip, 790.0f, 28.0f)) return ChromeHit::Replay;
    if (in_hit(x_dip, y_dip, 826.0f, 28.0f)) return ChromeHit::Skip;
    return ChromeHit::None;
}

Placement PlanPlacement(const RECT& work_px, UINT dpi) {
    const UINT d = (dpi >= 96) ? dpi : 96;
    const double stage_w_px = static_cast<double>(kStageWidthDip) * d / 96.0;
    const double stage_h_px = static_cast<double>(kStageHeightDip) * d / 96.0;
    const double work_w = static_cast<double>(work_px.right - work_px.left);
    const double work_h = static_cast<double>(work_px.bottom - work_px.top);
    double fit = 1.0;
    if (work_w > 0.0 && stage_w_px > work_w) fit = (std::min)(fit, work_w / stage_w_px);
    if (work_h > 0.0 && stage_h_px > work_h) fit = (std::min)(fit, work_h / stage_h_px);
    Placement p;
    p.width_px = static_cast<int>(std::lround(stage_w_px * fit));
    p.height_px = static_cast<int>(std::lround(stage_h_px * fit));
    if (p.width_px < 1) p.width_px = 1;
    if (p.height_px < 1) p.height_px = 1;
    p.x = work_px.left + ((work_px.right - work_px.left) - p.width_px) / 2;
    p.y = work_px.top + ((work_px.bottom - work_px.top) - p.height_px) / 2;
    return p;
}

// 261229 (layout fit): the stage -> client mapping is derived from the ACTUAL
// client rectangle instead of assuming the client is exactly the DPI-scaled
// stage. The 860x540 DIP stage is letterboxed UNIFORMLY (the prototype's SVG
// preserveAspectRatio="xMidYMid meet"): one scale for both axes, centered
// offsets. A degenerate client (<= 0 px) yields the identity fit.
StageFit PlanStageFit(int client_w_px, int client_h_px, UINT dpi) {
    StageFit fit;
    const UINT d = (dpi >= 96) ? dpi : 96;
    if (client_w_px <= 0 || client_h_px <= 0) return fit;
    const double cw_dip = static_cast<double>(client_w_px) * 96.0 / static_cast<double>(d);
    const double ch_dip = static_cast<double>(client_h_px) * 96.0 / static_cast<double>(d);
    const double s = (std::min)(cw_dip / static_cast<double>(kStageWidthDip),
                                ch_dip / static_cast<double>(kStageHeightDip));
    if (!(s > 0.0)) return fit;
    fit.scale_x = static_cast<float>(s);
    fit.scale_y = static_cast<float>(s);
    fit.offset_dip_x =
        static_cast<float>((cw_dip - static_cast<double>(kStageWidthDip) * s) * 0.5);
    fit.offset_dip_y =
        static_cast<float>((ch_dip - static_cast<double>(kStageHeightDip) * s) * 0.5);
    return fit;
}

void ClientPxToStageDip(const StageFit& fit, UINT dpi, int client_x_px, int client_y_px,
                        float& x_dip, float& y_dip) {
    const UINT d = (dpi >= 96) ? dpi : 96;
    const float dip_x = static_cast<float>(client_x_px) * 96.0f / static_cast<float>(d);
    const float dip_y = static_cast<float>(client_y_px) * 96.0f / static_cast<float>(d);
    const float sx = (fit.scale_x > 0.0f) ? fit.scale_x : 1.0f;
    const float sy = (fit.scale_y > 0.0f) ? fit.scale_y : 1.0f;
    x_dip = (dip_x - fit.offset_dip_x) / sx;
    y_dip = (dip_y - fit.offset_dip_y) / sy;
}

namespace detail {

// ---- cursor waypoints (prototype CURSOR_PATH, global ms) -------------------
struct CursorLeg {
    double t0, t1;
    float x0, y0, x1, y1;
    bool curved;
    float mx, my;
};

const CursorLeg kCursorPath[] = {
    // S1
    {1150, 1500, 980, 96, 560, 150, true, 760, 96},
    {1500, 1800, 560, 150, 240, 238, true, 400, 150},
    {1800, 2850, 176, 238, 430, 238, false, 0, 0},
    {3350, 3650, 430, 238, 492, 244, true, 470, 190},
    {3700, 4950, 492, 244, 492, 244, false, 0, 0},
    {4950, 5500, 492, 244, 250, 150, true, 380, 150},
    {6600, 7300, 250, 150, 120, 80, false, 0, 0},
    // S2
    {7600, 8100, 120, 80, 400, 150, true, 260, 120},
    {8100, 8700, 400, 150, 310, 292, true, 350, 210},
    {8800, 9500, 300, 286, 572, 286, false, 0, 0},
    {9900, 10200, 572, 286, 657, 286, true, 620, 240},
    {10200, 11600, 657, 286, 657, 286, false, 0, 0},
    {11600, 12400, 657, 286, 430, 150, true, 540, 220},
    {13600, 14300, 430, 150, 250, 90, false, 0, 0},
    // S3
    {14350, 15000, 250, 90, 560, 300, true, 420, 180},
    {15500, 16000, 560, 300, 396, 368, true, 470, 330},
    {16000, 17600, 396, 368, 396, 368, false, 0, 0},
    {17600, 19000, 396, 368, 560, 300, true, 470, 330},
    {19200, 19900, 560, 300, 396, 368, false, 0, 0},
    {19900, 20600, 396, 368, 250, 300, true, 330, 340},
    {20600, 20900, 300, 290, 352, 250, false, 0, 0},
    {20900, 23600, 352, 250, 352, 250, false, 0, 0},
    {23800, 24400, 352, 250, 459, 392, true, 420, 320},
    {24400, 25000, 459, 392, 459, 392, false, 0, 0},
    // S4
    {25000, 25600, 459, 392, 600, 190, true, 540, 300},
    {25600, 26400, 600, 190, 500, 240, true, 560, 215},
    {26400, 27100, 500, 240, 472, 258, true, 490, 248},
    {27100, 27600, 472, 258, 472, 258, false, 0, 0},
    {27600, 28800, 472, 258, 880, 300, false, 0, 0},
    // S5
    {30600, 31300, 880, 300, 716, 470, true, 800, 380},
    {31300, 31800, 716, 470, 716, 470, false, 0, 0},
    {31800, 33000, 716, 470, 920, 120, false, 0, 0},
};

constexpr double kPressMs[] = {3700, 9750, 16050, 19000, 24450, 27500};

bool CursorPosAt(double t, float& x, float& y) {
    for (const CursorLeg& leg : kCursorPath) {
        if (t >= leg.t0 && t <= leg.t1) {
            const double raw = (t - leg.t0) / (leg.t1 - leg.t0);
            const double clamped = raw < 0.0 ? 0.0 : (raw > 1.0 ? 1.0 : raw);
            const double u = 1.0 - std::cos(clamped * 3.14159265358979323846 / 2.0);
            if (leg.curved) {
                const double a = (1.0 - u) * (1.0 - u);
                const double b = 2.0 * (1.0 - u) * u;
                const double c = u * u;
                x = static_cast<float>(a * leg.x0 + b * leg.mx + c * leg.x1);
                y = static_cast<float>(a * leg.y0 + b * leg.my + c * leg.y1);
            } else {
                x = static_cast<float>(leg.x0 + (leg.x1 - leg.x0) * u);
                y = static_cast<float>(leg.y0 + (leg.y1 - leg.y0) * u);
            }
            return true;
        }
    }
    return false;
}

} // namespace detail

FrameProbe ProbeFrame(double time_ms) {
    FrameProbe probe;
    const double t = LoopTime(time_ms);
    probe.scene = SceneIndexAt(t);
    probe.veil_alpha = VeilAlpha(t);
    probe.badge_dim = BadgeDimAmount(t);
    probe.engine_pick_bolt = EnginePickIsBolt(t);
    float cx = 0.0f, cy = 0.0f;
    probe.cursor_visible = detail::CursorPosAt(t, cx, cy);
    return probe;
}

} // namespace tutorial

namespace {

// ---- easing (exact design-spec §2 formulas) --------------------------------

constexpr double kPi = 3.14159265358979323846;

inline double Clamp01d(double v) { return v < 0.0 ? 0.0 : (v > 1.0 ? 1.0 : v); }
inline float Clamp01f(float v) { return v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v); }
inline double Seg(double t, double a, double b) { return Clamp01d((t - a) / (b - a)); }
inline double EaseOutCubic(double u) { const double v = 1.0 - u; return 1.0 - v * v * v; }
inline double EaseInCubic(double u) { return u * u * u; }
inline double EaseInOutCubic(double u) {
    return u < 0.5 ? 4.0 * u * u * u : 1.0 - std::pow(-2.0 * u + 2.0, 3.0) / 2.0;
}
inline double EaseOutBack(double u, double s) {
    const double v = u - 1.0;
    return 1.0 + (s + 1.0) * v * v * v + s * v * v;
}

// ---- palette: theme tokens only -------------------------------------------
// 261227 2F (audit P2-08): every color below is a ui::ThemeTokens field of
// the ACTIVE theme (read once per frame into `theme_`), so the tutorial
// follows the Editorial and Monolith palettes instead of painting Fluent/navy
// literals. The role mapping keeps the design-spec roles intact:
//   badge pill gradient   surface_elevated -> surface_card   (was brand navy)
//   badge pill stroke     accent_primary                     (was lapis)
//   seal ring, user tile  warning_stroke                     (was brand gold)
//   star + sparkle        warning_ink                        (was gold-hi)
//   status dot / medallion state_ready                       (was emerald)
//   paused medallion      state_off                          (was slate)
//   keyboard key fill     surface_elevated                   (was #2E333D)
//   typing field fill     surface_pressed                    (spec: field fill)
//   paused pill fill      surface_card                       (was #2A2D34)
//   luminance veil        surface_pressed                    (was #0B0C0E)
//   F9 key micro dots     accent_ink                         (was #3A3200)
//   F9 press ripples      warning_stroke                     (was #8A7A00)
//   cursor soft copy      accent_ink                         (was #0B141A)
//   card drop/outline     border_outer; speculars/bezel  border_inner
// The ONLY fixed colors left are the Google "G" mark's four brand hues: that
// arc is a third-party logo and stays theme-invariant, not a Fluent palette
// literal (design-spec §1 lists the four arcs as "brand").
constexpr UINT32 kGoogleBlue = 0x4285F4;
constexpr UINT32 kGoogleRed = 0xEA4335;
constexpr UINT32 kGoogleYellow = 0xFBBC05;
constexpr UINT32 kGoogleGreen = 0x34A853;

inline UINT32 BlendHex(UINT32 a, UINT32 b, float u) {
    const auto ch = [u](UINT32 x, UINT32 y, int shift) -> UINT32 {
        const float xc = static_cast<float>((x >> shift) & 0xFFu);
        const float yc = static_cast<float>((y >> shift) & 0xFFu);
        return static_cast<UINT32>(xc + (yc - xc) * u + 0.5f) & 0xFFu;
    };
    return (ch(a, b, 16) << 16) | (ch(a, b, 8) << 8) | ch(a, b, 0);
}

// ---- deterministic PRNG (prototype mulberry32, exact bit behavior) --------
struct Rng {
    std::uint32_t state;
    explicit Rng(std::uint32_t seed) : state(seed) {}
    double Next() {
        state += 0x6D2B79F5u;
        std::uint32_t t = (state ^ (state >> 15)) * (1u | state);
        const std::uint32_t t0 = t;
        t = (t0 + ((t0 ^ (t0 >> 7)) * (61u | t0))) ^ t0;
        return static_cast<double>(t ^ (t >> 14)) / 4294967296.0;
    }
};

// ---- D2D path geometry builder --------------------------------------------
class PathSink {
public:
    // 261229 (icon visibility fix): figures meant for FillGeometry must open
    // FILLED — HOLLOW figures are skipped by D2D fills (the cursor, sparkle,
    // star, bolt and arrow head were silently invisible). Stroke-only icons
    // keep the default hollow mode.
    explicit PathSink(ID2D1Factory* factory, bool filled = false) : filled_(filled) {
        if (!factory) return;
        if (FAILED(factory->CreatePathGeometry(&geometry_)) || !geometry_) {
            geometry_.Reset();
            return;
        }
        if (FAILED(geometry_->Open(&sink_)) || !sink_) {
            geometry_.Reset();
            return;
        }
    }
    bool ok() const { return sink_ != nullptr; }

    PathSink& MoveTo(double x, double y) {
        if (!sink_) return *this;
        if (open_) sink_->EndFigure(D2D1_FIGURE_END_OPEN);
        sink_->BeginFigure(D2D1::Point2F(static_cast<float>(x), static_cast<float>(y)),
                           filled_ ? D2D1_FIGURE_BEGIN_FILLED : D2D1_FIGURE_BEGIN_HOLLOW);
        open_ = true;
        curx_ = static_cast<float>(x);
        cury_ = static_cast<float>(y);
        lastcx_ = curx_;
        lastcy_ = cury_;
        last_cubic_ = false;
        return *this;
    }
    PathSink& LineTo(double x, double y) {
        if (!sink_ || !open_) return *this;
        sink_->AddLine(D2D1::Point2F(static_cast<float>(x), static_cast<float>(y)));
        curx_ = static_cast<float>(x);
        cury_ = static_cast<float>(y);
        last_cubic_ = false;
        return *this;
    }
    PathSink& CubicTo(double x1, double y1, double x2, double y2, double x, double y) {
        if (!sink_ || !open_) return *this;
        sink_->AddBezier(D2D1::BezierSegment(
            D2D1::Point2F(static_cast<float>(x1), static_cast<float>(y1)),
            D2D1::Point2F(static_cast<float>(x2), static_cast<float>(y2)),
            D2D1::Point2F(static_cast<float>(x), static_cast<float>(y))));
        lastcx_ = static_cast<float>(x2);
        lastcy_ = static_cast<float>(y2);
        curx_ = static_cast<float>(x);
        cury_ = static_cast<float>(y);
        last_cubic_ = true;
        return *this;
    }
    PathSink& SmoothCubicTo(double x2, double y2, double x, double y) {
        const float c1x = last_cubic_ ? (2.0f * curx_ - lastcx_) : curx_;
        const float c1y = last_cubic_ ? (2.0f * cury_ - lastcy_) : cury_;
        return CubicTo(c1x, c1y, x2, y2, x, y);
    }
    PathSink& Close() {
        if (!sink_ || !open_) return *this;
        sink_->EndFigure(D2D1_FIGURE_END_CLOSED);
        open_ = false;
        return *this;
    }
    void Finish(Microsoft::WRL::ComPtr<ID2D1PathGeometry>& out) {
        if (!sink_) return;
        if (open_) {
            sink_->EndFigure(D2D1_FIGURE_END_OPEN);
            open_ = false;
        }
        const HRESULT hr = sink_->Close();
        sink_.Reset();
        if (SUCCEEDED(hr)) out = geometry_;
        geometry_.Reset();
    }

private:
    Microsoft::WRL::ComPtr<ID2D1PathGeometry> geometry_;
    Microsoft::WRL::ComPtr<ID2D1GeometrySink> sink_;
    bool filled_ = false;
    bool open_ = false;
    float curx_ = 0.0f;
    float cury_ = 0.0f;
    float lastcx_ = 0.0f;
    float lastcy_ = 0.0f;
    bool last_cubic_ = false;
};

// 261229 (caption sag fix): ID2D1Geometry::GetBounds is FILL-based and returns
// the empty sentinel {+inf,+inf,+FLT_MAX,+FLT_MAX} for the stroke-only glyph
// figures (every figure opens D2D1_FIGURE_BEGIN_HOLLOW), which silently
// degenerated the caption ink measurement and collapsed every glyph-run fit
// to identity. Simplify(GEOMETRY_SIMPLIFICATION_OPTION_CUBICS) re-streams the
// raw segments (fill-independent); this sink unions their control points. A
// cubic bezier never leaves the convex hull of its control points, so the
// union is a safe superset of the ink and keeps the fit conservative.
class GlyphInkBoundsSink final : public ID2D1SimplifiedGeometrySink {
public:
    // IUnknown (stack-owned, never refcounted)
    ULONG STDMETHODCALLTYPE AddRef() override { return 1; }
    ULONG STDMETHODCALLTYPE Release() override { return 1; }
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppv) override {
        if (!ppv) return E_POINTER;
        *ppv = nullptr;
        if (riid == __uuidof(IUnknown) || riid == __uuidof(ID2D1SimplifiedGeometrySink)) {
            *ppv = static_cast<ID2D1SimplifiedGeometrySink*>(this);
            return S_OK;
        }
        return E_NOINTERFACE;
    }
    // ID2D1SimplifiedGeometrySink
    void STDMETHODCALLTYPE SetFillMode(D2D1_FILL_MODE) override {}
    void STDMETHODCALLTYPE SetSegmentFlags(D2D1_PATH_SEGMENT) override {}
    void STDMETHODCALLTYPE BeginFigure(D2D1_POINT_2F start, D2D1_FIGURE_BEGIN) override {
        Union(start);
    }
    void STDMETHODCALLTYPE AddLines(const D2D1_POINT_2F* pts, UINT count) override {
        for (UINT i = 0; i < count; ++i) Union(pts[i]);
    }
    void STDMETHODCALLTYPE AddBeziers(const D2D1_BEZIER_SEGMENT* segs, UINT count) override {
        for (UINT i = 0; i < count; ++i) {
            Union(segs[i].point1);
            Union(segs[i].point2);
            Union(segs[i].point3);
        }
    }
    void STDMETHODCALLTYPE EndFigure(D2D1_FIGURE_END) override {}
    HRESULT STDMETHODCALLTYPE Close() override { return S_OK; }
    bool have = false;
    float l = 0.0f;
    float t = 0.0f;
    float r = 0.0f;
    float b = 0.0f;

private:
    void Union(D2D1_POINT_2F p) {
        if (!have) {
            l = p.x;
            r = p.x;
            t = p.y;
            b = p.y;
            have = true;
            return;
        }
        l = (std::min)(l, p.x);
        r = (std::max)(r, p.x);
        t = (std::min)(t, p.y);
        b = (std::max)(b, p.y);
    }
};

// ---- script-neutral scribble glyphs (prototype glyphD + buildScribble) ----
// Four seeded families, cells 22x28, strokes only, NEVER real letters. The
// RNG call order below mirrors the JS source exactly so the captured frames
// match the prototype glyph-for-glyph.
void BuildGlyphGeometry(ID2D1Factory* factory, const char* family, Rng& rng,
                        Microsoft::WRL::ComPtr<ID2D1PathGeometry>& out) {
    PathSink sink(factory);
    if (!sink.ok()) return;
    const auto R = [&rng](double a, double b) { return a + rng.Next() * (b - a); };
    if (std::strcmp(family, "lat") == 0) {
        const double y = R(12, 16);
        const double c1x = R(5, 7), c1y = R(5, 9), c2x = R(8, 11), c2y = R(18, 22);
        const double ex = R(12, 14), ey = R(11, 16);
        const double s2x = R(17, 19), s2y = R(8, 12), sex = R(19.5, 20.5), sey = R(12, 16);
        sink.MoveTo(2.5, y).CubicTo(c1x, c1y, c2x, c2y, ex, ey).SmoothCubicTo(s2x, s2y, sex, sey);
        if (rng.Next() < 0.55) {
            const double ax = R(6, 10), ay = R(4, 7), bx = R(6, 10), by = R(9, 12);
            sink.MoveTo(ax, ay).LineTo(bx, by);
        }
        if (rng.Next() < 0.3) {
            const double dx = R(14, 18), dy = R(24, 27);
            sink.MoveTo(dx, dy).LineTo(dx + 0.1, dy + 0.1);
        }
    } else if (std::strcmp(family, "cjk") == 0) {
        const double x0 = R(4, 6), x1 = R(15, 18);
        const int n = 2 + static_cast<int>(rng.Next() * 2.0);
        for (int i = 0; i < n; ++i) {
            const double yy = 3.5 + i * R(5, 6.5);
            sink.MoveTo(x0, yy).LineTo(x1, yy);
        }
        if (rng.Next() < 0.7) {
            const double xx = R(8, 13), ya = R(5, 7), yb = R(15, 18);
            sink.MoveTo(xx, ya).LineTo(xx, yb);
        }
        if (rng.Next() < 0.4) {
            const double xa = R(6, 9), ya = R(17, 20), dx = R(5, 8);
            sink.MoveTo(xa, ya).LineTo(xa + dx, ya);
        }
    } else if (std::strcmp(family, "arb") == 0) {
        const double y = R(11, 15);
        const double c1x = R(6, 8), c1y = R(y + 6, y + 9);
        const double c2x = R(9, 12), c2y = R(y - 7, y - 4);
        const double ex = R(13, 15), ey = R(y + 1, y + 4);
        const double d1x = R(16, 18), d1y = R(y + 6, y + 8);
        const double d2x = R(18, 20), d2y = R(y - 2, y + 1);
        const double ey2 = R(y + 2, y + 5);
        sink.MoveTo(2.5, y).CubicTo(c1x, c1y, c2x, c2y, ex, ey).CubicTo(d1x, d1y, d2x, d2y, 20.5, ey2);
        const int nd = 1 + (rng.Next() < 0.5 ? 1 : 0);
        for (int i = 0; i < nd; ++i) {
            const double dx = R(6, 15), dy = R(24.5, 27);
            sink.MoveTo(dx, dy - 1.6).LineTo(dx + 1.6, dy).LineTo(dx, dy + 1.6);
            sink.LineTo(dx - 1.6, dy).Close();
        }
    } else { // "cyrl"
        const double x = R(6, 9);
        const double ya = R(5, 7), yb = R(20, 23);
        sink.MoveTo(x, ya).LineTo(x, yb);
        if (rng.Next() < 0.75) {
            const double sy = R(10, 13), bc1x = R(12, 14), bc1y = R(8, 10);
            const double bc2x = R(15, 17), bc2y = R(11, 13), ey = R(15, 17);
            sink.MoveTo(x, sy).CubicTo(bc1x, bc1y, bc2x, bc2y, x, ey);
        }
        if (rng.Next() < 0.5) {
            const double x2 = R(14, 17), ya2 = R(6, 9), yb2 = R(19, 22);
            sink.MoveTo(x2, ya2).LineTo(x2, yb2);
        }
        if (rng.Next() < 0.35) {
            const double xa = R(5, 8), ya3 = R(23.5, 26), dx = R(6, 9);
            sink.MoveTo(xa, ya3).LineTo(xa + dx, ya3);
        }
    }
    sink.Finish(out);
}

struct GlyphCache {
    std::vector<Microsoft::WRL::ComPtr<ID2D1PathGeometry>> glyphs;
    float adv = 24.0f;
    // 261229 (layout fit): control-point ink bounds of the whole run in cell
    // space (glyph 0 origin at (0, 0)), stroke NOT included — measured from
    // the real D2D geometries so the caption fit follows the glyphs the
    // prototype seeds produce. Filled by BuildGlyphCache.
    float ink_left = 0.0f;
    float ink_right = 0.0f;
    float ink_top = 0.0f;
    float ink_bottom = 0.0f;
    bool built = false;
};

void BuildGlyphCache(ID2D1Factory* factory, GlyphCache& cache, const char* family, int count,
                     std::uint32_t seed, float adv_scale) {
    Rng rng(seed);
    const float base_adv = (std::strcmp(family, "lat") == 0 || std::strcmp(family, "arb") == 0)
                               ? 26.0f
                               : 24.0f;
    cache.adv = base_adv * adv_scale;
    cache.glyphs.resize(static_cast<std::size_t>(count));
    bool have_ink = false;
    for (int i = 0; i < count; ++i) {
        BuildGlyphGeometry(factory, family, rng, cache.glyphs[static_cast<std::size_t>(i)]);
        const ID2D1PathGeometry* geom = cache.glyphs[static_cast<std::size_t>(i)].Get();
        // 261229 (caption sag fix): Simplify-based control-point bounds — the
        // hollow stroke-only figures make GetBounds return the empty sentinel.
        GlyphInkBoundsSink ink_sink;
        if (geom && SUCCEEDED(geom->Simplify(D2D1_GEOMETRY_SIMPLIFICATION_OPTION_CUBICS_AND_LINES,
                                             nullptr, D2D1_DEFAULT_FLATTENING_TOLERANCE,
                                             &ink_sink)) &&
            ink_sink.have) {
            const float off = static_cast<float>(i) * cache.adv;
            const float l = ink_sink.l + off;
            const float r = ink_sink.r + off;
            if (!have_ink) {
                cache.ink_left = l;
                cache.ink_right = r;
                cache.ink_top = ink_sink.t;
                cache.ink_bottom = ink_sink.b;
                have_ink = true;
            } else {
                cache.ink_left = (std::min)(cache.ink_left, l);
                cache.ink_right = (std::max)(cache.ink_right, r);
                cache.ink_top = (std::min)(cache.ink_top, ink_sink.t);
                cache.ink_bottom = (std::max)(cache.ink_bottom, ink_sink.b);
            }
        }
    }
    cache.built = have_ink;
}

// ---- 261229 (layout fit): caption glyph-run fitting ------------------------
// The storyboard anchors every wordless caption run by the TOP-LEFT of its
// 22x28 glyph cell (design-spec §4), which leaves the ink hanging below the
// box that hosts it (badge pill, tag chip, selection band, typing field,
// back-translation card). The fit below keeps the anchors and the storyboard
// geometry untouched; it only maps each run into its host box: scale down
// when the ink (incl. half stroke) is larger than the box on either axis,
// keep the authored left edge (clamped inside the box), and center the ink
// vertically in the box.
struct GlyphRunFit {
    float scale = 1.0f;
    float tx = 0.0f;
    float ty = 0.0f;
};

// Authored ink rectangle of one run in stage DIP (incl. half stroke).
struct InkBox {
    float l = 0.0f;
    float t = 0.0f;
    float r = 0.0f;
    float b = 0.0f;
    bool valid = false;
};

InkBox RunInkBox(const GlyphCache& cache, float ox, float oy, float sw) {
    InkBox box;
    if (!cache.built) return box; // build failure -> identity fit
    // 261229 (caption sag fix): reject degenerate (non-finite) measurement —
    // the pre-fix GetBounds sentinel must never reach the fit as real numbers.
    if (!std::isfinite(cache.ink_left) || !std::isfinite(cache.ink_right) ||
        !std::isfinite(cache.ink_top) || !std::isfinite(cache.ink_bottom)) {
        return box;
    }
    const float half = sw * 0.5f;
    box.l = ox + cache.ink_left - half;
    box.r = ox + cache.ink_right + half;
    box.t = oy + cache.ink_top - half;
    box.b = oy + cache.ink_bottom + half;
    box.valid = box.r > box.l && box.b > box.t;
    return box;
}

void UnionInkBox(InkBox& acc, const InkBox& x) {
    if (!x.valid) return;
    if (!acc.valid) {
        acc = x;
        return;
    }
    acc.l = (std::min)(acc.l, x.l);
    acc.r = (std::max)(acc.r, x.r);
    acc.t = (std::min)(acc.t, x.t);
    acc.b = (std::max)(acc.b, x.b);
}

// Fit `ink` into the host box. Runs that are cross-faded into each other
// (the S1 line morph, the S3 typing morph) and rows that must keep their
// relative rhythm (the S2 quoted lines) pass the UNION of their ink boxes so
// they share one transform and never jump relative to each other.
GlyphRunFit FitInkBoxInHost(const InkBox& ink, float host_l, float host_t, float host_r,
                            float host_b) {
    GlyphRunFit fit;
    const float hw = host_r - host_l;
    const float hh = host_b - host_t;
    const float w = ink.r - ink.l;
    const float h = ink.b - ink.t;
    if (!ink.valid || !(hw > 0.0f) || !(hh > 0.0f) || !(w > 0.0f) || !(h > 0.0f)) return fit;
    float s = 1.0f;
    s = (std::min)(s, hw / w);
    s = (std::min)(s, hh / h);
    if (!(s > 0.0f)) return fit; // NaN-guard
    fit.scale = s;
    // Vertical: center the ink inside the host band.
    fit.ty = (host_t + host_b) * 0.5f - s * (ink.t + ink.b) * 0.5f;
    // Horizontal: keep the authored left edge; clamp it so the scaled ink
    // never crosses either side of the host box.
    const float scaled_w = s * w;
    float left = ink.l;
    if (left > host_r - scaled_w) left = host_r - scaled_w;
    if (left < host_l) left = host_l;
    fit.tx = left - s * ink.l;
    return fit;
}

// ---- D2D painter ----------------------------------------------------------
class TutorialPainter {
public:
    TutorialPainter() = default;
    ~TutorialPainter() { Shutdown(); }
    TutorialPainter(const TutorialPainter&) = delete;
    TutorialPainter& operator=(const TutorialPainter&) = delete;

    bool Init();
    void Shutdown();
    // 261227 2F (audit P1-10): WM_DPICHANGED seam. Recreates the only
    // device-dependent resources (the DC render target and its solid brush —
    // the tutorial paints ZERO text, so no DWrite font objects exist) against
    // the new physical pixel size; the next RenderFrame re-rasters the same
    // DIP scene through the new base scale.
    void ResizeForDpi(int width_px, int height_px);
    // Renders the timeline frame at time_ms into the offscreen DIB of the
    // given physical pixel size. backdrop_alpha = 1 makes the frame opaque
    // (prototype artboard); the live layered window uses the scrim alpha.
    // 261229 (layout fit): the stage is letterboxed uniformly into that
    // physical client size at `dpi` (PlanStageFit) instead of being stretched
    // to the buffer's aspect ratio.
    bool RenderFrame(double time_ms, int width_px, int height_px, float backdrop_alpha,
                     UINT dpi = 96);
    void PresentTo(HWND hwnd) {
        if (hwnd && buffer_w_ > 0 && buffer_h_ > 0) {
            renderer_.Present(hwnd, buffer_w_, buffer_h_, 255);
        }
    }
    const void* Bits() const { return renderer_.bits_for_test(); }

private:
    // transforms: local_ is the current SVG-group transform, applied after
    // the logical->pixel base scale.
    void ApplyTransform() { target_->SetTransform(local_ * base_); }
    void PushLocal(const D2D1_MATRIX_3X2_F& m) {
        if (depth_ >= 16) return;
        stack_[depth_++] = local_;
        local_ = m * local_;
        ApplyTransform();
    }
    void PopLocal() {
        if (depth_ <= 0) return;
        local_ = stack_[--depth_];
        ApplyTransform();
    }
    // 261229 (layout fit): push the caption fit (authored stage DIP -> host
    // box) as a local transform; always paired with PopLocal().
    void PushGlyphFit(const GlyphRunFit& fit) {
        PushLocal(D2D1::Matrix3x2F::Scale(fit.scale, fit.scale) *
                  D2D1::Matrix3x2F::Translation(fit.tx, fit.ty));
    }

    // primitives (use the current local transform + galpha_ multiplier)
    void SetColor(UINT32 hex, float alpha);
    void FillRect(float x, float y, float w, float h, UINT32 hex, float alpha);
    void FillRRect(float x, float y, float w, float h, float r, UINT32 hex, float alpha);
    void StrokeRRect(float x, float y, float w, float h, float r, UINT32 hex, float alpha,
                     float sw);
    void FillCircle(float cx, float cy, float r, UINT32 hex, float alpha);
    void StrokeCircle(float cx, float cy, float r, UINT32 hex, float alpha, float sw);
    void Line(float x1, float y1, float x2, float y2, UINT32 hex, float alpha, float sw);
    void FillGeometry(ID2D1PathGeometry* geom, UINT32 hex, float alpha);
    void StrokeGeometry(ID2D1PathGeometry* geom, UINT32 hex, float alpha, float sw);
    void FillVerticalGradientRRect(float x, float y, float w, float h, float r, UINT32 top_hex,
                                   UINT32 bottom_hex, float alpha);
    void DrawCard(float x, float y, float w, float h, float r, UINT32 fill_hex);
    void DrawSoftGlowRRect(float x, float y, float w, float h, float r, UINT32 col, float strength);

    // glyphs
    void DrawGlyphSlot(const GlyphCache& cache, int i, float ox, float oy, UINT32 ink, float alpha,
                       float sw, float sy, float dy);
    void DrawGlyphRun(const GlyphCache& cache, float ox, float oy, UINT32 ink, float alpha,
                      float sw);
    // 261229 (layout fit): draws the run anchored at its authored glyph-cell
    // top-left (ox, oy) and fitted into the host box (shrink-to-fit, vertically
    // centered, authored left edge clamped inside the box). Used for the
    // chip-hosted captions (badge label, engine tag chip, S2 mode pills, S2
    // source line, S3 back-translation lines) whose box is smaller than the
    // authored cell.
    void DrawGlyphRunInBox(const GlyphCache& cache, float ox, float oy, UINT32 ink, float alpha,
                           float sw, float box_l, float box_t, float box_r, float box_b);

    // vector icons (prototype §7 recipes)
    void DrawSwapIcon(float x, float y, float size, UINT32 col);
    void DrawSpeakerIcon(float x, float y, float size, UINT32 col);
    void DrawSparkle(float x, float y, float size, UINT32 col);
    void DrawPinIcon(float x, float y, float size, UINT32 col);
    void DrawXIcon17(float x, float y, UINT32 col);
    void DrawXIcon24(float x, float y, UINT32 col);
    void DrawReplayIcon(float x, float y, UINT32 col);
    void DrawBoltIcon(float x, float y, UINT32 col);
    void DrawCubeIcon(float x, float y, float size, UINT32 col);
    void DrawGRingIcon(float x, float y, float size);
    void DrawUserBoxIcon(float x, float y, float size, UINT32 col);
    void DrawCaretPair(float x, float y, UINT32 col);
    void DrawCheckPartial(float x, float y, float box, UINT32 col, float alpha, float sw,
                          float visible_len);
    void DrawEllipseArc(float cx, float cy, float rx, float ry, double a0, double a1, UINT32 col,
                        float alpha, float sw);
    void DrawRipple(double t, double birth, float x, float y, UINT32 col);

    // scenes (global loop time)
    void RenderScene1(double t);
    void RenderScene2(double t);
    void RenderScene3(double t);
    void RenderScene4(double t);
    void RenderScene5(double t);
    void RenderRipples(double t);
    void RenderCursor(double t);
    void RenderChrome(double t);

    bool BuildStaticGeometry();
    bool EnsureBuffer(int width_px, int height_px);
    void RecreateAfterDeviceLost(int width_px, int height_px);

    Microsoft::WRL::ComPtr<ID2D1Factory> factory_;
    LayeredD2DRenderer renderer_;
    ID2D1DCRenderTarget* target_ = nullptr;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> brush_;
    Microsoft::WRL::ComPtr<ID2D1StrokeStyle> round_style_;
    int buffer_w_ = 0;
    int buffer_h_ = 0;

    const ui::ThemeTokens* theme_ = nullptr;
    D2D1_MATRIX_3X2_F base_ = D2D1::Matrix3x2F::Identity();
    D2D1_MATRIX_3X2_F local_ = D2D1::Matrix3x2F::Identity();
    D2D1_MATRIX_3X2_F stack_[16] = {};
    int depth_ = 0;
    float galpha_ = 1.0f;

    // glyph line caches (one per prototype buildScribble call)
    GlyphCache c_s1_src_, c_s1_dst_;
    GlyphCache c_s2_src_;
    GlyphCache c_s2_q_[3];
    GlyphCache c_s2_pill_[3];
    GlyphCache c_s3_badge_src_, c_s3_badge_dst_, c_s3_tag_;
    GlyphCache c_s3_typed_, c_s3_morph_;
    GlyphCache c_s3_bt_[2];

    // static icon geometry
    Microsoft::WRL::ComPtr<ID2D1PathGeometry> g_cursor_;
    Microsoft::WRL::ComPtr<ID2D1PathGeometry> g_swap_;
    Microsoft::WRL::ComPtr<ID2D1PathGeometry> g_speaker_;
    Microsoft::WRL::ComPtr<ID2D1PathGeometry> g_sparkle_;
    Microsoft::WRL::ComPtr<ID2D1PathGeometry> g_pin_;
    Microsoft::WRL::ComPtr<ID2D1PathGeometry> g_x17_;
    Microsoft::WRL::ComPtr<ID2D1PathGeometry> g_x24_;
    Microsoft::WRL::ComPtr<ID2D1PathGeometry> g_replay_;
    Microsoft::WRL::ComPtr<ID2D1PathGeometry> g_bolt_;
    Microsoft::WRL::ComPtr<ID2D1PathGeometry> g_cube_;
    Microsoft::WRL::ComPtr<ID2D1PathGeometry> g_gring_[4];
    Microsoft::WRL::ComPtr<ID2D1PathGeometry> g_userbox_curve_;
    Microsoft::WRL::ComPtr<ID2D1PathGeometry> g_caret_pair_;
    Microsoft::WRL::ComPtr<ID2D1PathGeometry> g_star_;
    Microsoft::WRL::ComPtr<ID2D1PathGeometry> g_arrow_head_;
};

// ---- primitives -----------------------------------------------------------

void TutorialPainter::SetColor(UINT32 hex, float alpha) {
    brush_->SetColor(ui::ColorFromHex(hex, Clamp01f(alpha * galpha_)));
}

void TutorialPainter::FillRect(float x, float y, float w, float h, UINT32 hex, float alpha) {
    if (w <= 0.0f || h <= 0.0f || alpha * galpha_ <= 0.0005f) return;
    SetColor(hex, alpha);
    target_->FillRectangle(D2D1::RectF(x, y, x + w, y + h), brush_.Get());
}

void TutorialPainter::FillRRect(float x, float y, float w, float h, float r, UINT32 hex,
                                float alpha) {
    if (w <= 0.0f || h <= 0.0f || alpha * galpha_ <= 0.0005f) return;
    SetColor(hex, alpha);
    target_->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(x, y, x + w, y + h), r, r),
                                  brush_.Get());
}

void TutorialPainter::StrokeRRect(float x, float y, float w, float h, float r, UINT32 hex,
                                  float alpha, float sw) {
    if (w <= 0.0f || h <= 0.0f || alpha * galpha_ <= 0.0005f) return;
    SetColor(hex, alpha);
    target_->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(x, y, x + w, y + h), r, r),
                                  brush_.Get(), sw, round_style_.Get());
}

void TutorialPainter::FillCircle(float cx, float cy, float r, UINT32 hex, float alpha) {
    if (r <= 0.0f || alpha * galpha_ <= 0.0005f) return;
    SetColor(hex, alpha);
    target_->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), r, r), brush_.Get());
}

void TutorialPainter::StrokeCircle(float cx, float cy, float r, UINT32 hex, float alpha,
                                   float sw) {
    if (r <= 0.0f || alpha * galpha_ <= 0.0005f) return;
    SetColor(hex, alpha);
    target_->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), r, r), brush_.Get(), sw,
                         round_style_.Get());
}

void TutorialPainter::Line(float x1, float y1, float x2, float y2, UINT32 hex, float alpha,
                           float sw) {
    if (alpha * galpha_ <= 0.0005f) return;
    SetColor(hex, alpha);
    target_->DrawLine(D2D1::Point2F(x1, y1), D2D1::Point2F(x2, y2), brush_.Get(), sw,
                      round_style_.Get());
}

void TutorialPainter::FillGeometry(ID2D1PathGeometry* geom, UINT32 hex, float alpha) {
    if (!geom || alpha * galpha_ <= 0.0005f) return;
    SetColor(hex, alpha);
    target_->FillGeometry(geom, brush_.Get());
}

void TutorialPainter::StrokeGeometry(ID2D1PathGeometry* geom, UINT32 hex, float alpha, float sw) {
    if (!geom || alpha * galpha_ <= 0.0005f) return;
    SetColor(hex, alpha);
    target_->DrawGeometry(geom, brush_.Get(), sw, round_style_.Get());
}

void TutorialPainter::FillVerticalGradientRRect(float x, float y, float w, float h, float r,
                                                UINT32 top_hex, UINT32 bottom_hex, float alpha) {
    if (w <= 0.0f || h <= 0.0f || alpha * galpha_ <= 0.0005f) return;
    const float a = Clamp01f(alpha * galpha_);
    const D2D1_GRADIENT_STOP stops[2] = {
        {0.0f, ui::ColorFromHex(top_hex, a)},
        {1.0f, ui::ColorFromHex(bottom_hex, a)},
    };
    Microsoft::WRL::ComPtr<ID2D1GradientStopCollection> collection;
    Microsoft::WRL::ComPtr<ID2D1LinearGradientBrush> grad;
    if (SUCCEEDED(target_->CreateGradientStopCollection(stops, 2, &collection)) && collection &&
        SUCCEEDED(target_->CreateLinearGradientBrush(
            D2D1::LinearGradientBrushProperties(D2D1::Point2F(x, y), D2D1::Point2F(x, y + h)),
            collection.Get(), &grad)) &&
        grad) {
        target_->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(x, y, x + w, y + h), r, r),
                                      grad.Get());
        return;
    }
    FillRRect(x, y, w, h, r, top_hex, alpha);
}

void TutorialPainter::DrawCard(float x, float y, float w, float h, float r, UINT32 fill_hex) {
    // 261227 2F (audit P2-08): theme tokens instead of Fluent literals — the
    // soft drop and outer hairline use border_outer, the bezel + top specular
    // border_inner. The prototype's 0.80 outline alpha is authored (it is not
    // the token's 0.65 alpha) so the Fluent frame keeps its card edge.
    const auto& th = *theme_;
    FillRRect(x + 1.0f, y + 2.5f, w, h, r, th.border_outer, 0.35f * 0.5f); // soft drop
    FillRRect(x, y, w, h, r, fill_hex, 1.0f);
    StrokeRRect(x + 1.0f, y + 1.0f, w - 2.0f, h - 2.0f, (std::max)(0.0f, r - 1.0f), th.border_inner,
                th.border_inner_alpha, 1.0f);
    StrokeRRect(x, y, w, h, r, th.border_outer, 0.80f, 1.0f);
    Line(x + r, y + 1.0f, x + w - r, y + 1.0f, th.border_inner, 0.10f, 1.0f);
}

void TutorialPainter::DrawSoftGlowRRect(float x, float y, float w, float h, float r, UINT32 col,
                                        float strength) {
    if (strength <= 0.001f) return;
    // Soft blur approximation of the prototype's drop-shadow(0 0 8-14px):
    // many thin, low-alpha outward strokes so no single ring reads as an edge.
    for (int k = 9; k >= 1; --k) {
        const float grow = static_cast<float>(k) * 1.6f;
        const float a = strength * 0.20f * (1.0f - static_cast<float>(k) / 10.0f);
        StrokeRRect(x - grow, y - grow, w + 2.0f * grow, h + 2.0f * grow, r + grow, col, a, 2.4f);
    }
}

// ---- glyph + icon drawing ------------------------------------------------

void TutorialPainter::DrawGlyphSlot(const GlyphCache& cache, int i, float ox, float oy, UINT32 ink,
                                    float alpha, float sw, float sy, float dy) {
    if (i < 0 || static_cast<std::size_t>(i) >= cache.glyphs.size() || alpha <= 0.002f) return;
    ID2D1PathGeometry* geom = cache.glyphs[static_cast<std::size_t>(i)].Get();
    if (!geom) return;
    PushLocal(D2D1::Matrix3x2F::Scale(1.0f, sy) *
              D2D1::Matrix3x2F::Translation(0.0f, dy) *
              D2D1::Matrix3x2F::Translation(ox + static_cast<float>(i) * cache.adv, oy));
    StrokeGeometry(geom, ink, alpha, sw);
    PopLocal();
}

void TutorialPainter::DrawGlyphRun(const GlyphCache& cache, float ox, float oy, UINT32 ink,
                                   float alpha, float sw) {
    for (int i = 0; i < static_cast<int>(cache.glyphs.size()); ++i) {
        DrawGlyphSlot(cache, i, ox, oy, ink, alpha, sw, 1.0f, 0.0f);
    }
}

void TutorialPainter::DrawGlyphRunInBox(const GlyphCache& cache, float ox, float oy, UINT32 ink,
                                        float alpha, float sw, float box_l, float box_t,
                                        float box_r, float box_b) {
    // 261229 (layout fit): the design-spec anchors this run by its glyph-cell
    // TOP-LEFT (design-spec §4 "Cell = 22×28 DIP"); the cell is taller than
    // the chip that hosts it, so the authored ink hangs below the chip. Fit
    // the ink (incl. half stroke) into the host box instead: shrink only when
    // needed, center vertically, keep the authored left edge clamped inside.
    const InkBox ink_box = RunInkBox(cache, ox, oy, sw);
    const GlyphRunFit fit = FitInkBoxInHost(ink_box, box_l, box_t, box_r, box_b);
    PushGlyphFit(fit);
    DrawGlyphRun(cache, ox, oy, ink, alpha, sw);
    PopLocal();
}

void TutorialPainter::DrawSwapIcon(float x, float y, float size, UINT32 col) {
    PushLocal(D2D1::Matrix3x2F::Scale(size / 16.0f, size / 16.0f) *
              D2D1::Matrix3x2F::Translation(x, y));
    StrokeGeometry(g_swap_.Get(), col, 1.0f, 1.7f);
    PopLocal();
}

void TutorialPainter::DrawSpeakerIcon(float x, float y, float size, UINT32 col) {
    PushLocal(D2D1::Matrix3x2F::Scale(size / 16.0f, size / 16.0f) *
              D2D1::Matrix3x2F::Translation(x, y));
    StrokeGeometry(g_speaker_.Get(), col, 1.0f, 1.6f);
    PopLocal();
}

void TutorialPainter::DrawSparkle(float x, float y, float size, UINT32 col) {
    PushLocal(D2D1::Matrix3x2F::Scale(size / 12.0f, size / 12.0f) *
              D2D1::Matrix3x2F::Translation(x, y));
    FillGeometry(g_sparkle_.Get(), col, 1.0f);
    PopLocal();
}

void TutorialPainter::DrawPinIcon(float x, float y, float size, UINT32 col) {
    PushLocal(D2D1::Matrix3x2F::Scale(size / 16.0f, size / 16.0f) *
              D2D1::Matrix3x2F::Translation(x, y));
    StrokeGeometry(g_pin_.Get(), col, 1.0f, 1.5f);
    SetColor(col, 1.0f);
    target_->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(8.0f, 7.3f), 2.1f, 2.1f), brush_.Get(), 1.5f,
                         round_style_.Get());
    PopLocal();
}

void TutorialPainter::DrawXIcon17(float x, float y, UINT32 col) {
    PushLocal(D2D1::Matrix3x2F::Translation(x, y));
    StrokeGeometry(g_x17_.Get(), col, 1.0f, 1.8f);
    PopLocal();
}

void TutorialPainter::DrawXIcon24(float x, float y, UINT32 col) {
    PushLocal(D2D1::Matrix3x2F::Translation(x, y));
    StrokeGeometry(g_x24_.Get(), col, 1.0f, 2.1f);
    PopLocal();
}

void TutorialPainter::DrawReplayIcon(float x, float y, UINT32 col) {
    PushLocal(D2D1::Matrix3x2F::Translation(x, y));
    StrokeGeometry(g_replay_.Get(), col, 1.0f, 2.0f);
    PopLocal();
}

void TutorialPainter::DrawBoltIcon(float x, float y, UINT32 col) {
    PushLocal(D2D1::Matrix3x2F::Translation(x, y));
    FillGeometry(g_bolt_.Get(), col, 1.0f);
    PopLocal();
}

void TutorialPainter::DrawCubeIcon(float x, float y, float size, UINT32 col) {
    PushLocal(D2D1::Matrix3x2F::Scale(size / 32.0f, size / 32.0f) *
              D2D1::Matrix3x2F::Translation(x, y));
    StrokeGeometry(g_cube_.Get(), col, 1.0f, 1.8f);
    PopLocal();
}

void TutorialPainter::DrawGRingIcon(float x, float y, float size) {
    PushLocal(D2D1::Matrix3x2F::Scale(size / 32.0f, size / 32.0f) *
              D2D1::Matrix3x2F::Translation(x, y));
    static const UINT32 kCols[4] = {kGoogleBlue, kGoogleRed, kGoogleYellow, kGoogleGreen};
    for (int i = 0; i < 4; ++i) StrokeGeometry(g_gring_[i].Get(), kCols[i], 1.0f, 3.6f);
    FillRRect(14.6f, 14.4f, 9.6f, 3.6f, 1.8f, kGoogleBlue, 1.0f);
    PopLocal();
}

void TutorialPainter::DrawUserBoxIcon(float x, float y, float size, UINT32 col) {
    PushLocal(D2D1::Matrix3x2F::Scale(size / 32.0f, size / 32.0f) *
              D2D1::Matrix3x2F::Translation(x, y));
    StrokeRRect(3.5f, 8.0f, 25.0f, 20.5f, 3.0f, col, 1.0f, 1.7f);
    Line(3.5f, 13.0f, 28.5f, 13.0f, col, 1.0f, 1.7f);
    SetColor(col, 1.0f);
    target_->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(16.0f, 20.0f), 3.4f, 3.4f), brush_.Get(), 1.7f,
                         round_style_.Get());
    StrokeGeometry(g_userbox_curve_.Get(), col, 1.0f, 1.7f);
    FillRRect(8.0f, 10.2f, 3.4f, 2.2f, 0.7f, col, 1.0f);
    FillRRect(13.0f, 10.2f, 3.4f, 2.2f, 0.7f, col, 1.0f);
    PopLocal();
}

void TutorialPainter::DrawCaretPair(float x, float y, UINT32 col) {
    PushLocal(D2D1::Matrix3x2F::Translation(x, y));
    StrokeGeometry(g_caret_pair_.Get(), col, 1.0f, 2.0f);
    PopLocal();
}

// Partial check draw-on: the prototype strokes the check path with
// stroke-dasharray/dashoffset; the visible length is min(total, dash*progress).
void TutorialPainter::DrawCheckPartial(float x, float y, float box, UINT32 col, float alpha,
                                       float sw, float visible_len) {
    if (visible_len <= 0.0f || alpha * galpha_ <= 0.0005f) return;
    const float k = box / 16.0f;
    const float p0x = x + 2.6f * k, p0y = y + 8.3f * k;
    const float p1x = x + 6.7f * k, p1y = y + 12.4f * k;
    const float p2x = x + 13.6f * k, p2y = y + 3.9f * k;
    const float l1 = std::sqrt((p1x - p0x) * (p1x - p0x) + (p1y - p0y) * (p1y - p0y));
    const float l2 = std::sqrt((p2x - p1x) * (p2x - p1x) + (p2y - p1y) * (p2y - p1y));
    PathSink sink(factory_.Get());
    if (!sink.ok()) return;
    sink.MoveTo(p0x, p0y);
    if (visible_len <= l1) {
        const float f = visible_len / l1;
        sink.LineTo(p0x + (p1x - p0x) * f, p0y + (p1y - p0y) * f);
    } else {
        sink.LineTo(p1x, p1y);
        const float f = (std::min)(1.0f, (visible_len - l1) / l2);
        if (f > 0.0f) sink.LineTo(p1x + (p2x - p1x) * f, p1y + (p2y - p1y) * f);
    }
    Microsoft::WRL::ComPtr<ID2D1PathGeometry> geom;
    sink.Finish(geom);
    if (geom) StrokeGeometry(geom.Get(), col, alpha, sw);
}

void TutorialPainter::DrawEllipseArc(float cx, float cy, float rx, float ry, double a0, double a1,
                                     UINT32 col, float alpha, float sw) {
    if (alpha * galpha_ <= 0.0005f) return;
    const double span = a1 - a0;
    if (std::fabs(span) < 1e-4) return;
    const int steps = (std::max)(2, static_cast<int>(std::ceil(std::fabs(span) / (kPi / 90.0))));
    PathSink sink(factory_.Get());
    if (!sink.ok()) return;
    for (int i = 0; i <= steps; ++i) {
        const double a = a0 + span * static_cast<double>(i) / static_cast<double>(steps);
        const float px = cx + rx * static_cast<float>(std::cos(a));
        const float py = cy + ry * static_cast<float>(std::sin(a));
        if (i == 0) sink.MoveTo(px, py); else sink.LineTo(px, py);
    }
    Microsoft::WRL::ComPtr<ID2D1PathGeometry> geom;
    sink.Finish(geom);
    if (geom) StrokeGeometry(geom.Get(), col, alpha, sw);
}

void TutorialPainter::DrawRipple(double t, double birth, float x, float y, UINT32 col) {
    const double d = t - birth;
    if (d < 0.0 || d > 620.0) return;
    const float u = static_cast<float>(EaseOutCubic(Clamp01d(d / 620.0)));
    StrokeCircle(x, y, 3.0f + u * 24.0f, col, 0.55f * (1.0f - u), 2.2f);
}

// ---- lifecycle -------------------------------------------------------------

bool TutorialPainter::Init() {
    if (!factory_) {
        if (FAILED(::D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED,
                                       IID_PPV_ARGS(&factory_))) ||
            !factory_) {
            return false;
        }
        const D2D1_STROKE_STYLE_PROPERTIES props = D2D1::StrokeStyleProperties(
            D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND,
            D2D1_LINE_JOIN_ROUND, 10.0f, D2D1_DASH_STYLE_SOLID, 0.0f);
        if (FAILED(factory_->CreateStrokeStyle(props, nullptr, 0, &round_style_)) ||
            !round_style_) {
            return false;
        }
        if (!BuildStaticGeometry()) return false;
    }
    if (!target_) {
        if (!renderer_.CreateTarget(factory_.Get(), &target_) || !target_) return false;
    }
    return true;
}

void TutorialPainter::Shutdown() {
    brush_.Reset();
    round_style_.Reset();
    renderer_.ReleaseTarget(&target_);
    renderer_.FreeBuffer();
    buffer_w_ = 0;
    buffer_h_ = 0;
    factory_.Reset();
    auto clear_cache = [](GlyphCache& c) { c.glyphs.clear(); };
    clear_cache(c_s1_src_);
    clear_cache(c_s1_dst_);
    clear_cache(c_s2_src_);
    for (GlyphCache& c : c_s2_q_) clear_cache(c);
    for (GlyphCache& c : c_s2_pill_) clear_cache(c);
    clear_cache(c_s3_badge_src_);
    clear_cache(c_s3_badge_dst_);
    clear_cache(c_s3_tag_);
    clear_cache(c_s3_typed_);
    clear_cache(c_s3_morph_);
    clear_cache(c_s3_bt_[0]);
    clear_cache(c_s3_bt_[1]);
    g_cursor_.Reset();
    g_swap_.Reset();
    g_speaker_.Reset();
    g_sparkle_.Reset();
    g_pin_.Reset();
    g_x17_.Reset();
    g_x24_.Reset();
    g_replay_.Reset();
    g_bolt_.Reset();
    g_cube_.Reset();
    for (auto& g : g_gring_) g.Reset();
    g_userbox_curve_.Reset();
    g_caret_pair_.Reset();
    g_star_.Reset();
    g_arrow_head_.Reset();
}

bool TutorialPainter::BuildStaticGeometry() {
    ID2D1Factory* f = factory_.Get();
    {
        PathSink s(f, true); // 261229: filled (FillGeometry) — hollow would draw nothing
        s.MoveTo(0, 0).LineTo(0, 17.5).LineTo(4.7, 13.4).LineTo(7.6, 20).LineTo(10.5, 18.7);
        s.LineTo(7.6, 12.2).LineTo(13.8, 12.2).Close();
        s.Finish(g_cursor_);
    }
    {
        PathSink s(f);
        s.MoveTo(2.4, 5.4).LineTo(13.2, 5.4);
        s.MoveTo(10.9, 2.9).LineTo(13.6, 5.4).LineTo(10.9, 7.9);
        s.MoveTo(13.6, 10.6).LineTo(2.8, 10.6);
        s.MoveTo(5.1, 8.1).LineTo(2.4, 10.6).LineTo(5.1, 13.1);
        s.Finish(g_swap_);
    }
    {
        PathSink s(f);
        s.MoveTo(2, 6).LineTo(4.6, 6).LineTo(8, 3.2).LineTo(8, 12.8).LineTo(4.6, 10).LineTo(2, 10)
            .Close();
        s.MoveTo(10.2, 5.2).CubicTo(11.4, 6.6, 11.4, 9.4, 10.2, 10.8);
        s.MoveTo(12.4, 3.4).CubicTo(14.6, 5.9, 14.6, 10.1, 12.4, 12.6);
        s.Finish(g_speaker_);
    }
    {
        PathSink s(f, true); // 261229: filled (FillGeometry)
        s.MoveTo(0, -6)
            .CubicTo(0.9, -0.9, 0.9, -0.9, 6, 0)
            .CubicTo(0.9, 0.9, 0.9, 0.9, 0, 6)
            .CubicTo(-0.9, 0.9, -0.9, 0.9, -6, 0)
            .CubicTo(-0.9, -0.9, -0.9, -0.9, 0, -6)
            .Close();
        s.Finish(g_sparkle_);
    }
    {
        PathSink s(f);
        s.MoveTo(8, 1.6)
            .CubicTo(4.6, 1.6, 2, 4.3, 2, 7.6)
            .CubicTo(2, 12.4, 8, 16.4, 8, 16.4)
            .CubicTo(8, 16.4, 14, 12.4, 14, 7.6)
            .CubicTo(14, 4.3, 11.4, 1.6, 8, 1.6)
            .Close();
        s.Finish(g_pin_);
    }
    {
        PathSink s(f);
        s.MoveTo(3.74, 3.74).LineTo(13.26, 13.26);
        s.MoveTo(13.26, 3.74).LineTo(3.74, 13.26);
        s.Finish(g_x17_);
    }
    {
        PathSink s(f);
        s.MoveTo(5.28, 5.28).LineTo(18.72, 18.72);
        s.MoveTo(18.72, 5.28).LineTo(5.28, 18.72);
        s.Finish(g_x24_);
    }
    {
        // replay: SVG arc from (18.72,10.08) to (19.68,14.4), r=7.2, large=1,
        // sweep=0 -> centre (12.5137,13.7272), counter-clockwise 324 deg.
        const float ccx = 12.5137f, ccy = 13.7272f, rr = 7.2f;
        const float a0 = std::atan2(10.08f - ccy, 18.72f - ccx);
        const float a1 = std::atan2(14.40f - ccy, 19.68f - ccx);
        float delta = a1 - a0;
        if (delta > 0.0f) delta -= static_cast<float>(2.0 * kPi);
        PathSink s(f);
        const int steps = 48;
        for (int i = 0; i <= steps; ++i) {
            const float a = a0 + delta * static_cast<float>(i) / static_cast<float>(steps);
            const float px = ccx + rr * std::cos(a);
            const float py = ccy + rr * std::sin(a);
            if (i == 0) s.MoveTo(px, py); else s.LineTo(px, py);
        }
        s.MoveTo(19.2, 4.3).LineTo(19.2, 10.6).LineTo(13.4, 7.9);
        s.Finish(g_replay_);
    }
    {
        PathSink s(f, true); // 261229: filled (FillGeometry)
        s.MoveTo(18, 2).LineTo(8.5, 17.5).LineTo(14, 17.5).LineTo(12.5, 30).LineTo(23.5, 13.5)
            .LineTo(17.5, 13.5).Close();
        s.Finish(g_bolt_);
    }
    {
        PathSink s(f);
        s.MoveTo(16, 3).LineTo(28, 9.5).LineTo(28, 22.5).LineTo(16, 29).LineTo(4, 22.5)
            .LineTo(4, 9.5).Close();
        s.MoveTo(16, 3).LineTo(16, 16);
        s.MoveTo(16, 16).LineTo(4, 9.5);
        s.MoveTo(16, 16).LineTo(28, 9.5);
        s.MoveTo(16, 16).LineTo(16, 29);
        s.Finish(g_cube_);
    }
    {
        const double spans[4][2] = {{-40, 50}, {50, 140}, {140, 230}, {230, 320}};
        for (int k = 0; k < 4; ++k) {
            PathSink s(f);
            const int steps = 16;
            for (int i = 0; i <= steps; ++i) {
                const double ang =
                    (spans[k][0] + (spans[k][1] - spans[k][0]) * static_cast<double>(i) / steps) *
                    kPi / 180.0;
                const float px = 16.0f + 13.0f * static_cast<float>(std::cos(ang));
                const float py = 16.0f + 13.0f * static_cast<float>(std::sin(ang));
                if (i == 0) s.MoveTo(px, py); else s.LineTo(px, py);
            }
            s.Finish(g_gring_[k]);
        }
    }
    {
        PathSink s(f);
        s.MoveTo(10, 26.2).CubicTo(10, 22.6, 22, 22.6, 22, 26.2);
        s.Finish(g_userbox_curve_);
    }
    {
        PathSink s(f);
        s.MoveTo(0, 6).LineTo(8.4, 6);
        s.MoveTo(4, 2.4).LineTo(8.4, 6).LineTo(4, 9.6);
        s.MoveTo(12.4, 14).LineTo(4, 14);
        s.MoveTo(8.4, 10.4).LineTo(4, 14).LineTo(8.4, 17.6);
        s.Finish(g_caret_pair_);
    }
    {
        PathSink s(f, true); // 261229: filled (FillGeometry)
        s.MoveTo(0, -7)
            .CubicTo(0.7, -1.4, 1.4, -0.7, 7, 0)
            .CubicTo(1.4, 0.7, 0.7, 1.4, 0, 7)
            .CubicTo(-0.7, 1.4, -1.4, 0.7, -7, 0)
            .CubicTo(-1.4, -0.7, -0.7, -1.4, 0, -7)
            .Close();
        s.Finish(g_star_);
    }
    {
        PathSink s(f, true); // 261229: filled (FillGeometry)
        s.MoveTo(0, -6).LineTo(10, 0).LineTo(0, 6).Close();
        s.Finish(g_arrow_head_);
    }
    // glyph caches (exact prototype seeds / counts / advances)
    BuildGlyphCache(f, c_s1_src_, "lat", 10, 101u, 1.0f);
    BuildGlyphCache(f, c_s1_dst_, "cjk", 9, 202u, 1.0f);
    BuildGlyphCache(f, c_s2_src_, "cjk", 12, 303u, 1.0f);
    BuildGlyphCache(f, c_s2_q_[0], "arb", 10, 407u, 0.9f);
    BuildGlyphCache(f, c_s2_q_[1], "cyrl", 9, 408u, 0.9f);
    BuildGlyphCache(f, c_s2_q_[2], "lat", 8, 409u, 0.9f);
    BuildGlyphCache(f, c_s2_pill_[0], "lat", 3, 410u, 0.62f);
    BuildGlyphCache(f, c_s2_pill_[1], "cjk", 3, 411u, 0.62f);
    BuildGlyphCache(f, c_s2_pill_[2], "arb", 3, 412u, 0.62f);
    BuildGlyphCache(f, c_s3_badge_src_, "lat", 2, 501u, 0.5f);
    BuildGlyphCache(f, c_s3_badge_dst_, "cjk", 2, 502u, 0.5f);
    BuildGlyphCache(f, c_s3_tag_, "cyrl", 2, 503u, 0.42f);
    BuildGlyphCache(f, c_s3_typed_, "arb", 8, 505u, 1.0f);
    BuildGlyphCache(f, c_s3_morph_, "lat", 8, 506u, 1.0f);
    BuildGlyphCache(f, c_s3_bt_[0], "arb", 8, 507u, 0.62f);
    BuildGlyphCache(f, c_s3_bt_[1], "lat", 7, 508u, 0.62f);
    return g_cursor_ && g_swap_ && g_speaker_ && g_sparkle_ && g_pin_ && g_x17_ && g_x24_ &&
           g_replay_ && g_bolt_ && g_cube_ && g_caret_pair_ && g_star_ && g_arrow_head_ &&
           !c_s1_src_.glyphs.empty() && c_s1_src_.glyphs[0];
}

bool TutorialPainter::EnsureBuffer(int width_px, int height_px) {
    if (width_px < 1 || height_px < 1 || !target_) return false;
    if (buffer_w_ == width_px && buffer_h_ == height_px && renderer_.has_bitmap() && brush_) {
        return true;
    }
    renderer_.ReallocateBuffer(width_px, height_px, 96);
    buffer_w_ = width_px;
    buffer_h_ = height_px;
    if (!brush_) {
        if (FAILED(target_->CreateSolidColorBrush(D2D1::ColorF(0.0f, 0.0f, 0.0f, 1.0f),
                                                  &brush_)) ||
            !brush_) {
            return false;
        }
    }
    return renderer_.bits_for_test() != nullptr;
}

void TutorialPainter::RecreateAfterDeviceLost(int width_px, int height_px) {
    brush_.Reset();
    renderer_.ReleaseTarget(&target_);
    buffer_w_ = 0;
    buffer_h_ = 0;
    if (factory_ && renderer_.CreateTarget(factory_.Get(), &target_) && target_) {
        EnsureBuffer(width_px, height_px);
    }
}

void TutorialPainter::ResizeForDpi(int width_px, int height_px) {
    // 261227 2F (audit P1-10): same device-resource recycle as device-lost
    // recovery — drop the brush + DC target, recreate the target from the
    // factory and reallocate the DIB at the new physical pixel size.
    if (width_px < 1 || height_px < 1) return;
    RecreateAfterDeviceLost(width_px, height_px);
}

bool TutorialPainter::RenderFrame(double time_ms, int width_px, int height_px,
                                  float backdrop_alpha, UINT dpi) {
    if (!Init()) return false;
    if (!EnsureBuffer(width_px, height_px)) return false;
    theme_ = &ui::GetActiveTheme();
    galpha_ = 1.0f;
    depth_ = 0;
    local_ = D2D1::Matrix3x2F::Identity();
    // 261229 (layout fit): the 860x540 DIP stage is letterboxed UNIFORMLY
    // into the ACTUAL client pixel size at `dpi` (PlanStageFit) instead of
    // being stretched to the buffer's aspect ratio. The DC render target is
    // bound at 96 DPI (1 unit = 1 px), so the stage-fit DIP mapping is scaled
    // by dpi/96 into pixels.
    const tutorial::StageFit fit = tutorial::PlanStageFit(width_px, height_px, dpi);
    const float px_per_dip = static_cast<float>((dpi >= 96) ? dpi : 96) / 96.0f;
    base_ = D2D1::Matrix3x2F::Scale(fit.scale_x * px_per_dip, fit.scale_y * px_per_dip) *
            D2D1::Matrix3x2F::Translation(fit.offset_dip_x * px_per_dip,
                                          fit.offset_dip_y * px_per_dip);
    target_->BeginDraw();
    // Clear the WHOLE buffer BEFORE pushing the stage clip: the letterbox
    // bars stay fully transparent on a letterboxed client and stale pixels
    // can never survive a resize.
    target_->SetTransform(D2D1::Matrix3x2F::Identity());
    target_->Clear(D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.0f));
    target_->SetTransform(base_);
    // 261229: hard stage clip in stage DIP (transformed by base_) — no scene
    // element (cursor path, badge slide-in, glyph ink) can paint outside the
    // letterboxed stage, and therefore never outside the client.
    target_->PushAxisAlignedClip(
        D2D1::RectF(0.0f, 0.0f, tutorial::kStageWidthDip, tutorial::kStageHeightDip),
        D2D1_ANTIALIAS_MODE_ALIASED);
    // backplate: opaque prototype artboard in the offscreen seam, dark scrim
    // (~55%) over the live desktop in the layered window.
    FillRect(0.0f, 0.0f, tutorial::kStageWidthDip, tutorial::kStageHeightDip,
             theme_->surface_canvas, backdrop_alpha);

    const double t = tutorial::LoopTime(time_ms);
    RenderScene1(t);
    RenderScene2(t);
    RenderScene3(t);
    RenderScene4(t);
    RenderScene5(t);
    // Luminance veil at scene boundaries (drawn above the scenes, below fx).
    target_->SetTransform(base_);
    const float veil = tutorial::VeilAlpha(t);
    if (veil > 0.001f) {
        // 261227 2F (audit P2-08): the veil is the active theme's deepest
        // surface token (was the Fluent literal #0B0C0E).
        FillRect(0.0f, 0.0f, tutorial::kStageWidthDip, tutorial::kStageHeightDip,
                 theme_->surface_pressed, veil);
    }
    target_->SetTransform(base_);
    RenderRipples(t);
    RenderCursor(t);
    RenderChrome(t);
    target_->SetTransform(base_);
    target_->PopAxisAlignedClip();
    const HRESULT hr = target_->EndDraw();
    if (IsRecoverableDeviceLost(hr)) {
        RecreateAfterDeviceLost(width_px, height_px);
        return false;
    }
    return SUCCEEDED(hr);
}

// ---- scenes ---------------------------------------------------------------

void TutorialPainter::RenderScene1(double t) {
    if (t >= 6600.0) return;
    const auto& th = *theme_;
    const double ex = EaseInCubic(Seg(t, 5450.0, 6400.0));
    const float saved_ga = galpha_;
    galpha_ = saved_ga * static_cast<float>(1.0 - ex * 0.999);
    PushLocal(D2D1::Matrix3x2F::Translation(0.0f, static_cast<float>(-12.0 * ex)));

    // 261229 (layout fit / layering): the selection wash sits BEHIND the line
    // (design-spec S1: "Selection wash grows behind"), so it is painted before
    // the caption run. The prototype appended the wash to the SVG group after
    // the text and the port kept that order; with the caption now fitted
    // inside the wash band, painting it on top would hide the text.
    const double swp = EaseOutCubic(Seg(t, 1800.0, 2850.0));
    const float sel_w = static_cast<float>(swp * (446.0 - 170.0));
    if (swp > 0.0 && sel_w > 0.01f) {
        FillRRect(170.0f, 225.0f, sel_w, 34.0f, 7.0f, th.accent_subtle, 1.0f);
        StrokeRRect(170.0f, 225.0f, sel_w, 34.0f, 7.0f, th.accent_primary, 0.28f, 1.0f);
    }

    // source line entrance: lineG translate(0,(1-ein)*10), opacity ein
    const double ein = EaseOutCubic(Seg(t, 200.0, 950.0));
    PushLocal(D2D1::Matrix3x2F::Translation(0.0f, static_cast<float>((1.0 - ein) * 10.0)));
    const float line_ga = galpha_;
    galpha_ = line_ga * static_cast<float>(ein);

    // 261229 (layout fit): both the source and the target run are fitted into
    // the selection band (170,225..446,259) with ONE shared transform (the
    // union of both ink boxes), so the authored cell-top anchors no longer
    // hang below the wash and a slot never shifts while it morphs.
    InkBox s1_line_ink = RunInkBox(c_s1_src_, 176.0f, 250.0f, 2.3f);
    UnionInkBox(s1_line_ink, RunInkBox(c_s1_dst_, 176.0f, 250.0f, 2.3f));
    const GlyphRunFit s1_line_fit =
        FitInkBoxInHost(s1_line_ink, 170.0f, 225.0f, 446.0f, 259.0f);

    // accent glow sweep over the freshly rewritten line (3850..4450) — the
    // glow rect follows the fitted line (same fit transform as the glyphs).
    const double gl = Seg(t, 3850.0, 4450.0);
    if (gl > 0.0 && gl < 1.0) {
        galpha_ = line_ga;
        const float gx = s1_line_fit.tx + s1_line_fit.scale * 170.0f;
        const float gy = s1_line_fit.ty + s1_line_fit.scale * 246.0f;
        const float gw = s1_line_fit.scale * 222.0f;
        const float gh = s1_line_fit.scale * 36.0f;
        DrawSoftGlowRRect(gx, gy, gw, gh, 12.0f, th.accent_primary,
                          static_cast<float>(std::sin(gl * kPi)) * 0.55f);
        galpha_ = line_ga * static_cast<float>(ein);
    }

    // morph 3750..5000 per-slot stagger (stagger 45, slot 560)
    PushGlyphFit(s1_line_fit);
    const double M0 = 3750.0, ST = 45.0, DUR = 560.0;
    for (int i = 0; i < 10; ++i) {
        const double u = Seg(t, M0 + i * ST, M0 + i * ST + DUR);
        const int ti = (std::min)(i, 8);
        if (u <= 0.0) {
            DrawGlyphSlot(c_s1_src_, i, 176.0f, 250.0f, th.text_secondary, 1.0f, 2.3f, 1.0f, 0.0f);
            DrawGlyphSlot(c_s1_dst_, ti, 176.0f, 250.0f, th.text_primary, 0.0f, 2.3f, 0.6f, 5.0f);
        } else if (u >= 1.0) {
            DrawGlyphSlot(c_s1_dst_, ti, 176.0f, 250.0f, th.text_primary, 1.0f, 2.3f, 1.0f, 0.0f);
        } else {
            const double uo = EaseOutCubic(Clamp01d(u / 0.55));
            const double ui = EaseOutBack(Seg(u, 0.35, 1.0), 1.9);
            DrawGlyphSlot(c_s1_src_, i, 176.0f, 250.0f, th.text_secondary,
                          static_cast<float>(1.0 - uo), 2.3f,
                          static_cast<float>(1.0 - 0.35 * uo), static_cast<float>(-4.0 * uo));
            DrawGlyphSlot(c_s1_dst_, ti, 176.0f, 250.0f, th.text_primary,
                          static_cast<float>(Clamp01d((u - 0.3) / 0.7)), 2.3f,
                          static_cast<float>(0.6 + 0.4 * ui),
                          static_cast<float>(5.0 * (1.0 - ui)));
        }
    }
    PopLocal(); // 261229: shared caption fit
    galpha_ = line_ga;
    PopLocal(); // lineG

    // blinking leading caret on top of the wash (1800..2850)
    if (swp > 0.0 && sel_w > 0.01f) {
        const double blink = std::fmod(t, 900.0) < 600.0 ? 1.0 : 0.35;
        FillRRect(170.0f + sel_w - 3.0f, 227.0f, 3.0f, 30.0f, 1.5f, th.accent_primary,
                  static_cast<float>(blink));
    }

    // dual drag bar pop 2950..3320 (scale about (492,244))
    const float bar_op = static_cast<float>(Seg(t, 2950.0, 3050.0));
    if (bar_op > 0.0f) {
        const double bp = EaseOutBack(Seg(t, 2950.0, 3320.0), 2.1);
        const float sc = static_cast<float>((std::max)(0.001, bp));
        PushLocal(D2D1::Matrix3x2F::Translation(-492.0f, -244.0f) *
                  D2D1::Matrix3x2F::Scale(sc, sc) *
                  D2D1::Matrix3x2F::Translation(492.0f, 244.0f));
        const float bar_ga = galpha_;
        galpha_ = bar_ga * bar_op;
        DrawCard(468.0f, 222.0f, 73.0f, 40.0f, 9.0f, th.surface_elevated);
        const double hw = Seg(t, 3350.0, 3650.0);
        if (hw > 0.0 && t < 4950.0) {
            FillRRect(476.0f, 230.0f, 32.0f, 32.0f, 6.0f, th.surface_hover, 0.60f);
        }
        // 261227 2F (audit P2-08): divider + sparkle are theme tokens now
        // (border_inner hairline, warning_ink gold-hi).
        Line(508.5f, 245.0f, 508.5f, 257.0f, th.border_inner, 0.14f, 1.0f);
        DrawSwapIcon(484.0f, 238.0f, 16.0f, th.accent_primary);
        DrawSpeakerIcon(517.0f, 238.0f, 16.0f, th.text_dim);
        DrawSparkle(528.0f, 231.0f, 9.0f, th.warning_ink);
        galpha_ = bar_ga;
        PopLocal();
    }
    galpha_ = saved_ga;
    PopLocal(); // scene exit group
}

void TutorialPainter::RenderScene2(double t) {
    const double lt = t - 6600.0;
    if (lt < 0.0 || lt >= 7000.0) return;
    const auto& th = *theme_;
    const double ex = EaseInCubic(Seg(lt, 6000.0, 6900.0));
    const float saved_ga = galpha_;
    galpha_ = saved_ga * static_cast<float>(1.0 - ex * 0.999);
    PushLocal(D2D1::Matrix3x2F::Translation(0.0f, static_cast<float>(-10.0 * ex)));

    // 261229 (layout fit / layering): the S2 selection wash is painted BEHIND
    // the source line (design-spec S2 "Sweep ... wash grows"), matching S1.
    // The caret stays on top (drawn after the line below).
    const double swp = EaseOutCubic(Seg(lt, 1500.0, 2350.0));
    const float sel_w = static_cast<float>(swp * (586.0 - 290.0));
    if (swp > 0.0 && sel_w > 0.01f) {
        FillRRect(290.0f, 275.0f, sel_w, 34.0f, 7.0f, th.accent_subtle, 1.0f);
    }

    // source line entrance — 261229 (layout fit): fitted into its selection
    // band (290,275..586,309); the authored cell-top anchor (296,300) left the
    // ink hanging below the wash.
    const double ein = EaseOutCubic(Seg(lt, 150.0, 800.0));
    PushLocal(D2D1::Matrix3x2F::Translation(0.0f, static_cast<float>((1.0 - ein) * 10.0)));
    const float line_ga = galpha_;
    galpha_ = line_ga * static_cast<float>(ein);
    DrawGlyphRunInBox(c_s2_src_, 296.0f, 300.0f, th.text_secondary, 1.0f, 2.3f, 290.0f, 275.0f,
                      586.0f, 309.0f);
    galpha_ = line_ga;
    PopLocal();

    // blinking leading caret on top of the wash (1500..2350)
    if (swp > 0.0 && sel_w > 0.01f) {
        const double blink = std::fmod(lt, 900.0) < 600.0 ? 1.0 : 0.35;
        FillRRect(290.0f + sel_w - 3.0f, 277.0f, 3.0f, 30.0f, 1.5f, th.accent_primary,
                  static_cast<float>(blink));
    }

    // dual drag bar pop at (600,266), Explain half lit
    const float bar_op = static_cast<float>(Seg(lt, 2420.0, 2520.0));
    if (bar_op > 0.0f) {
        const double bp = EaseOutBack(Seg(lt, 2420.0, 2750.0), 2.1);
        const float sc = static_cast<float>((std::max)(0.001, bp));
        PushLocal(D2D1::Matrix3x2F::Translation(-636.5f, -286.0f) *
                  D2D1::Matrix3x2F::Scale(sc, sc) *
                  D2D1::Matrix3x2F::Translation(636.5f, 286.0f));
        const float bar_ga = galpha_;
        galpha_ = bar_ga * bar_op;
        DrawCard(600.0f, 266.0f, 73.0f, 40.0f, 9.0f, th.surface_elevated);
        if (lt > 3000.0 && lt < 5200.0) {
            FillRRect(641.0f, 274.0f, 32.0f, 32.0f, 6.0f, th.surface_hover, 0.60f);
        }
        // 261227 2F (audit P2-08): divider + sparkle are theme tokens now.
        Line(640.5f, 289.0f, 640.5f, 301.0f, th.border_inner, 0.14f, 1.0f);
        DrawSwapIcon(616.0f, 282.0f, 16.0f, th.text_dim);
        DrawSpeakerIcon(649.0f, 282.0f, 16.0f, th.accent_primary);
        DrawSparkle(660.0f, 275.0f, 9.0f, th.warning_ink);
        galpha_ = bar_ga;
        PopLocal();
    }

    // Explain popover rise 3250..3950 + sink 6000..6900
    const float pop_op = static_cast<float>(Seg(lt, 3250.0, 3450.0) *
                                            (1.0 - EaseInCubic(Seg(lt, 6000.0, 6900.0))));
    if (pop_op > 0.001f) {
        PushLocal(D2D1::Matrix3x2F::Translation(
            0.0f, static_cast<float>((1.0 - EaseOutCubic(Seg(lt, 3250.0, 3900.0))) * 26.0)));
        const float pop_ga = galpha_;
        galpha_ = pop_ga * pop_op;
        DrawCard(390.0f, 60.0f, 300.0f, 208.0f, 10.0f, th.surface_card);
        FillRRect(390.0f, 60.0f, 300.0f, 34.0f, 10.0f, th.surface_elevated, 1.0f);
        FillRect(390.0f, 82.0f, 300.0f, 12.0f, th.surface_elevated, 1.0f);
        Line(391.0f, 94.0f, 689.0f, 94.0f, th.border_inner, 0.07f, 1.0f); // 261227 2F: token
        DrawPinIcon(402.0f, 69.0f, 15.0f, th.text_dim);
        FillCircle(646.0f, 77.0f, 3.0f, th.state_ready, 1.0f); // 261227 2F: ready dot (was emerald)
        DrawXIcon17(664.0f, 68.0f, th.text_dim);

        // quoted lines stagger 250 ms (rise 8 px + fade)
        // 261229 (layout fit): the three runs share ONE fit (the union of
        // their ink boxes) into the quote area — popover header bottom 94 to
        // the 196 divider — so the third line no longer crosses the divider /
        // pills, no line hangs below the popover card, and the prototype's
        // line rhythm is preserved.
        const GlyphCache* qcache[3] = {&c_s2_q_[0], &c_s2_q_[1], &c_s2_q_[2]};
        const float qy[3] = {122.0f, 152.0f, 178.0f};
        const UINT32 qink[3] = {th.text_secondary, th.text_dim, th.text_muted};
        InkBox quote_ink;
        for (int i = 0; i < 3; ++i) {
            UnionInkBox(quote_ink, RunInkBox(*qcache[i], 408.0f, qy[i], 2.1f));
        }
        const GlyphRunFit quote_fit = FitInkBoxInHost(quote_ink, 404.0f, 94.0f, 676.0f, 196.0f);
        PushGlyphFit(quote_fit);
        for (int i = 0; i < 3; ++i) {
            const double u = EaseOutCubic(Seg(lt, 3650.0 + i * 250.0, 4050.0 + i * 250.0));
            PushLocal(D2D1::Matrix3x2F::Translation(0.0f, static_cast<float>((1.0 - u) * 8.0)));
            const float q_ga = galpha_;
            galpha_ = q_ga * static_cast<float>(u);
            DrawGlyphRun(*qcache[i], 408.0f, qy[i], qink[i], 1.0f, 2.1f);
            galpha_ = q_ga;
            PopLocal();
        }
        PopLocal(); // 261229: shared quote fit
        Line(404.0f, 196.0f, 676.0f, 196.0f, th.border_inner, 0.06f, 1.0f); // 261227 2F: token

        // mode pill sweep (last matching window wins, exactly like the prototype)
        const double sweep_a[3] = {5000.0, 5550.0, 6100.0};
        const double sweep_b[3] = {5450.0, 6000.0, 6550.0};
        int act = -1;
        for (int i = 0; i < 3; ++i) {
            if (lt >= sweep_a[i] && lt <= sweep_b[i] + 250.0) act = i;
        }
        for (int i = 0; i < 3; ++i) {
            const double u = EaseOutBack(Seg(lt, 4150.0 + i * 200.0, 4520.0 + i * 200.0), 1.9);
            const float sc = static_cast<float>((std::max)(0.001, u));
            const float pcx = 440.0f + static_cast<float>(i) * 72.0f;
            PushLocal(D2D1::Matrix3x2F::Translation(-pcx, -214.0f) *
                      D2D1::Matrix3x2F::Scale(sc, sc) *
                      D2D1::Matrix3x2F::Translation(pcx, 214.0f));
            const float pill_ga = galpha_;
            galpha_ = pill_ga * Clamp01f(static_cast<float>(u));
            const float px = 408.0f + static_cast<float>(i) * 72.0f;
            FillRRect(px, 202.0f, 64.0f, 24.0f, 12.0f,
                      (act == i) ? th.accent_subtle : th.surface_elevated, 1.0f);
            // 261227 2F (audit P2-08): pill rim is border_inner.
            StrokeRRect(px + 0.7f, 202.7f, 62.6f, 22.6f, 11.5f, th.border_inner, 0.09f, 1.0f);
            // 261229 (layout fit): the mini-glyph run is fitted into its pill
            // (202..226, 2 DIP inset): the authored cell-top anchor (218) left
            // half the ink below the pill, and the third pill's run crossed
            // its right edge.
            DrawGlyphRunInBox(c_s2_pill_[i], px + 14.0f, 218.0f, th.text_dim, 1.0f, 2.6f,
                              px + 2.0f, 204.0f, px + 62.0f, 224.0f);
            galpha_ = pill_ga;
            PopLocal();
        }
        if (act >= 0) {
            const float rx = 408.0f + static_cast<float>(act) * 72.0f;
            StrokeRRect(rx, 202.0f, 64.0f, 24.0f, 12.0f, th.accent_primary, 0.9f, 1.6f);
        }
        galpha_ = pop_ga;
        PopLocal(); // popover
    }
    galpha_ = saved_ga;
    PopLocal(); // scene exit group
}

void TutorialPainter::RenderScene3(double t) {
    const double lt = t - 13600.0;
    if (lt < 0.0) return;
    const auto& th = *theme_;
    const float saved_ga = galpha_;

    // ---- Floating badge (240x38 stadium, brand navy, gold seal) ----
    const double bi = EaseOutBack(Seg(lt, 300.0, 1000.0), 1.5);
    const double dim_in = EaseInOutCubic(Seg(lt, 2700.0, 3100.0));
    const double dim_out = EaseInOutCubic(Seg(lt, 5500.0, 6000.0));
    const double dp = dim_in * (1.0 - dim_out);
    const bool dimmed = dp > 0.5;
    const float badge_alpha = static_cast<float>((std::min)(
        1.0, Clamp01d(bi * 1.4) * (1.0 - 0.5 * dim_in) + 0.5 * dim_out));
    if (badge_alpha > 0.001f) {
        PushLocal(D2D1::Matrix3x2F::Translation(
            static_cast<float>((1.0 - EaseOutCubic(Seg(lt, 300.0, 950.0))) * 280.0), 0.0f));
        galpha_ = saved_ga * badge_alpha;
        // 261227 2F (audit P2-08): the badge pill follows the active theme —
        // elevated->card gradient (was brand navy), accent_primary stroke (was
        // lapis), state_ready / state_off medallion (was emerald / slate),
        // warning_stroke seal ring + warning_ink star (was brand gold / gold-hi).
        FillRRect(596.0f, 482.0f, 240.0f, 38.0f, 19.0f, th.border_outer, 0.40f * 0.5f);
        if (dimmed) {
            FillRRect(596.0f, 478.0f, 240.0f, 38.0f, 19.0f, th.surface_card, 1.0f);
        } else {
            FillVerticalGradientRRect(596.0f, 478.0f, 240.0f, 38.0f, 19.0f, th.surface_elevated,
                                      th.surface_card, 1.0f);
        }
        StrokeRRect(596.5f, 478.5f, 239.0f, 37.0f, 18.5f, th.border_inner, 0.10f, 1.0f);
        Line(615.0f, 479.5f, 817.0f, 479.5f, th.border_inner, 0.10f, 1.0f);
        StrokeRRect(596.0f, 478.0f, 240.0f, 38.0f, 19.0f, th.accent_primary,
                    dimmed ? 0.35f : 0.90f, 1.1f);
        // medallion (ready / off when paused) + seal ring + 8-point star
        const UINT32 medal_col = dimmed ? th.state_off : th.state_ready;
        FillCircle(618.0f, 497.0f, 9.0f, medal_col, 0.95f);
        StrokeCircle(618.0f, 497.0f, 9.0f, medal_col, 1.0f, 1.6f);
        StrokeCircle(618.0f, 497.0f, 11.4f, th.warning_stroke, dimmed ? 0.35f : 0.95f, 1.1f);
        PushLocal(D2D1::Matrix3x2F::Scale(0.62f, 0.62f) *
                  D2D1::Matrix3x2F::Translation(618.0f, 497.0f));
        FillGeometry(g_star_.Get(), th.warning_ink, 1.0f);
        PopLocal();
        // language chips + engine tag chip dim together (x (1 - 0.55*dp))
        // 261229 (layout fit): the wordless label runs are fitted into the
        // badge pill's inner band (478..516 inset to 480..514) and the engine
        // tag chip (772..818, 487..507). The authored cell-top anchors
        // (642/700/794, 502) left the ink hanging ~7-12 DIP below the pill
        // and the chip. Host edges stop at the swap icon (676..692) and the
        // chip's right inset (818) so the fitted ink never crosses them.
        const float chip_ga = galpha_;
        galpha_ = chip_ga * static_cast<float>(1.0 - 0.55 * dp);
        DrawGlyphRunInBox(c_s3_badge_src_, 642.0f, 502.0f, th.text_primary, 1.0f, 3.0f, 600.0f,
                          480.0f, 674.0f, 514.0f);
        DrawSwapIcon(676.0f, 490.0f, 16.0f, th.accent_primary);
        DrawGlyphRunInBox(c_s3_badge_dst_, 700.0f, 502.0f, th.text_primary, 1.0f, 3.0f, 692.0f,
                          480.0f, 772.0f, 514.0f);
        FillRRect(772.0f, 487.0f, 48.0f, 20.0f, 4.0f, th.accent_subtle, 1.0f);
        StrokeRRect(772.6f, 487.6f, 46.8f, 18.8f, 3.4f, th.accent_primary, 0.35f, 1.0f);
        FillCircle(784.0f, 497.0f, 3.4f, th.state_ready, 1.0f);
        DrawGlyphRunInBox(c_s3_tag_, 794.0f, 502.0f, th.text_dim, 1.0f, 3.0f, 790.0f, 488.0f,
                          818.0f, 506.0f);
        galpha_ = chip_ga;
        PopLocal(); // badge slide
    }
    galpha_ = saved_ga;

    // ---- pause bubble 3100..3500 (out 5350..5750) ----
    const double pb = EaseOutBack(Seg(lt, 3100.0, 3500.0), 1.8) *
                      (1.0 - EaseInOutCubic(Seg(lt, 5350.0, 5750.0)));
    if (pb > 0.001) {
        PushLocal(D2D1::Matrix3x2F::Translation(
            0.0f, static_cast<float>((1.0 - EaseOutCubic(Seg(lt, 3100.0, 3450.0))) * 8.0)));
        galpha_ = saved_ga * Clamp01f(static_cast<float>(pb));
        StrokeCircle(718.0f, 440.0f, 17.0f, th.border_strong, 0.90f, 1.4f);
        FillCircle(718.0f, 440.0f, 17.0f, th.surface_card, 0.92f);
        FillRRect(711.0f, 433.0f, 14.0f * 0.34f, 14.0f, 14.0f * 0.12f, th.text_muted, 1.0f);
        FillRRect(711.0f + 14.0f * 0.66f, 433.0f, 14.0f * 0.34f, 14.0f, 14.0f * 0.12f,
                  th.text_muted, 1.0f);
        galpha_ = saved_ga;
        PopLocal();
    }

    // ---- keyboard card 1100..1700 (out 11100..11600) ----
    const double ki = EaseOutCubic(Seg(lt, 1100.0, 1700.0));
    const double kb_exit = EaseInCubic(Seg(lt, 11100.0, 11600.0));
    const float kb_op = static_cast<float>(ki * (1.0 - kb_exit));
    if (kb_op > 0.001f) {
        PushLocal(D2D1::Matrix3x2F::Translation(0.0f, static_cast<float>((1.0 - ki) * 14.0)));
        galpha_ = saved_ga * kb_op;
        DrawCard(150.0f, 330.0f, 340.0f, 128.0f, 12.0f, th.surface_card);
        const auto key = [this, &th](float x, float y, float w, float h, UINT32 fill) {
            FillRRect(x, y, w, h, 4.0f, fill, 1.0f);
            StrokeRRect(x + 0.6f, y + 0.6f, w - 1.2f, h - 1.2f, 3.4f, th.border_inner, 0.05f,
                        1.0f);
        };
        // 261227 2F (audit P2-08): key fill is the active theme's elevated
        // surface (was the Fluent literal #2E333D).
        const UINT32 key_fill = th.surface_elevated;
        for (int i = 0; i < 12; ++i) key(162.0f + i * 26.0f, 340.0f, 22.0f, 16.0f, key_fill);
        for (int i = 0; i < 13; ++i) key(162.0f + i * 25.0f, 362.0f, 21.0f, 16.0f, key_fill);
        for (int i = 0; i < 11; ++i) key(162.0f + i * 25.0f, 384.0f, 21.0f, 16.0f, key_fill);
        // Enter wide key: fill lerps elevated -> state_busy (10850..11400)
        const double ep = EaseInOutCubic(Seg(lt, 10850.0, 11400.0));
        const UINT32 enter_fill =
            (ep > 0.0) ? BlendHex(key_fill, th.state_busy, static_cast<float>(ep)) : key_fill;
        key(437.0f, 384.0f, 44.0f, 16.0f, enter_fill);
        for (int i = 0; i < 4; ++i) key(162.0f + i * 25.0f, 406.0f, 21.0f, 16.0f, key_fill);
        key(262.0f, 406.0f, 96.0f, 16.0f, key_fill); // space
        for (int i = 0; i < 3; ++i) key(364.0f + i * 25.0f, 406.0f, 21.0f, 16.0f, key_fill);
        // F9 = 9th function key (370,340): busy fill + 3x3 micro dots, NO text
        const float f9x = 370.0f, f9y = 340.0f;
        float f9dy = 0.0f;
        if (lt >= 2450.0 && lt < 2750.0) {
            f9dy = 1.6f * static_cast<float>(std::sin(kPi * Seg(lt, 2450.0, 2750.0)));
        }
        if (lt >= 5400.0 && lt < 5700.0) {
            f9dy = 1.6f * static_cast<float>(std::sin(kPi * Seg(lt, 5400.0, 5700.0)));
        }
        FillRRect(f9x, f9y + f9dy, 22.0f, 16.0f, 4.0f, th.state_busy, 1.0f);
        StrokeRRect(f9x + 0.6f, f9y + 0.6f, 20.8f, 14.8f, 3.4f, th.border_outer, 0.25f, 1.0f);
        for (int r = 0; r < 3; ++r) {
            for (int c = 0; c < 3; ++c) {
                // 261227 2F (audit P2-08): dark ink on the busy fill (was #3A3200).
                FillCircle(f9x + 7.0f + c * 4.0f, f9y + 5.0f + r * 3.4f, 1.05f, th.accent_ink,
                           1.0f);
            }
        }
        galpha_ = saved_ga;
        PopLocal();
    }

    // ---- typing field card 6100..6600 (out 11000..11400) ----
    const double fi = EaseOutCubic(Seg(lt, 6100.0, 6600.0));
    const double field_exit = EaseInCubic(Seg(lt, 11000.0, 11400.0));
    const float field_op = static_cast<float>(fi * (1.0 - field_exit));
    if (field_op > 0.001f) {
        const double mg = Seg(lt, 9150.0, 9900.0);
        if (mg > 0.0 && mg < 1.0) {
            galpha_ = saved_ga * field_op;
            DrawSoftGlowRRect(330.0f, 190.0f, 360.0f, 68.0f, 10.0f, th.accent_primary,
                              static_cast<float>(std::sin(mg * kPi)) * 0.35f);
            galpha_ = saved_ga;
        }
        PushLocal(D2D1::Matrix3x2F::Translation(0.0f, static_cast<float>((1.0 - fi) * 10.0)));
        galpha_ = saved_ga * field_op;
        DrawCard(330.0f, 190.0f, 360.0f, 68.0f, 10.0f, th.surface_pressed);
        const double kType0 = 7300.0, kStep = 225.0;
        const int kCount = 8;
        // keystroke pulse dot hops across the keyboard rows (behind the glyphs)
        if (lt >= kType0 && lt < kType0 + kCount * kStep) {
            const int idx = (std::min)(kCount - 1, static_cast<int>(std::floor((lt - kType0) / kStep)));
            const float kx = 162.0f + (idx % 13) * 25.0f + 10.0f;
            const float ky = 362.0f + ((idx / 13) % 2) * 22.0f + 8.0f;
            const double age = lt - (kType0 + idx * kStep);
            const double ku = 1.0 - Clamp01d(age / 190.0);
            FillCircle(kx, ky, static_cast<float>(3.0 + 2.0 * (1.0 - ku)), th.accent_primary,
                       static_cast<float>(0.85 * ku));
        }
        // caret follows the typed count; blink 530 ms while typing/morphing
        const int typed_c =
            lt < kType0 ? 0
                        : (std::min)(kCount, 1 + static_cast<int>(std::floor((lt - kType0) / kStep)));
        const float caret_x = 352.0f + static_cast<float>(typed_c) * 26.0f;
        if (lt > 7250.0 && lt < 10150.0) {
            const float caret_a = std::fmod(lt, 530.0) < 330.0 ? 0.95f : 0.15f;
            FillRRect(caret_x, 212.0f, 2.2f, 26.0f, 1.1f, th.accent_primary, caret_a);
        }
        // typing (arb seed 505) + THE MORPH (arb -> lat seed 506) 9150..10150
        // 261229 (layout fit): both runs share ONE fit into the typing field
        // card (330..690, 190..258) via the union of their ink boxes. The
        // authored cell-top anchor (352,236) put the ink 240..264 — across
        // the field's bottom edge — and the fit centers the line (ink center
        // ~224) on the caret (212..238).
        InkBox field_ink = RunInkBox(c_s3_typed_, 352.0f, 236.0f, 2.3f);
        UnionInkBox(field_ink, RunInkBox(c_s3_morph_, 352.0f, 236.0f, 2.3f));
        const GlyphRunFit field_fit =
            FitInkBoxInHost(field_ink, 330.0f, 190.0f, 690.0f, 258.0f);
        PushGlyphFit(field_fit);
        for (int i = 0; i < kCount; ++i) {
            const double born = kType0 + i * kStep;
            const double tu = EaseOutBack(Seg(lt, born, born + 250.0), 2.2);
            float from_op = lt >= born ? Clamp01f(static_cast<float>(tu)) : 0.0f;
            float from_sy = static_cast<float>((std::max)(0.05, tu));
            float from_dy = 0.0f;
            const double u = Seg(lt, 9150.0 + i * 60.0, 9150.0 + i * 60.0 + 700.0);
            float to_op = 0.0f;
            float to_sy = 0.65f;
            float to_dy = 4.0f;
            if (u >= 1.0) {
                from_op = 0.0f;
                to_op = 1.0f;
                to_sy = 1.0f;
                to_dy = 0.0f;
            } else if (u > 0.0) {
                const double uo = EaseOutCubic(Clamp01d(u / 0.5));
                const double ui = EaseOutBack(Seg(u, 0.35, 1.0), 1.9);
                from_op = static_cast<float>(1.0 - uo);
                from_sy = static_cast<float>(1.0 - 0.3 * uo);
                from_dy = static_cast<float>(-3.0 * uo);
                to_op = static_cast<float>(Clamp01d((u - 0.32) / 0.68));
                to_sy = static_cast<float>(0.65 + 0.35 * ui);
                to_dy = static_cast<float>(4.0 * (1.0 - ui));
            }
            if (from_op > 0.0f) {
                DrawGlyphSlot(c_s3_typed_, i, 352.0f, 236.0f, th.text_secondary, from_op, 2.3f,
                              from_sy, from_dy);
            }
            if (u > 0.0 && to_op > 0.0f) {
                DrawGlyphSlot(c_s3_morph_, i, 352.0f, 236.0f, th.text_primary, to_op, 2.3f, to_sy,
                              to_dy);
            }
        }
        PopLocal(); // 261229: shared caption fit
        galpha_ = saved_ga;
        PopLocal();
    }

    // ---- back-translation verification card 9600..10300 (out 11300..11600) ----
    const double br = EaseOutBack(Seg(lt, 9600.0, 10300.0), 1.4);
    const double bt_exit = EaseInCubic(Seg(lt, 11300.0, 11600.0));
    const float bt_op = static_cast<float>(Clamp01d(br) * (1.0 - bt_exit));
    if (bt_op > 0.001f) {
        PushLocal(D2D1::Matrix3x2F::Translation(
            0.0f, static_cast<float>((1.0 - EaseOutCubic(Seg(lt, 9600.0, 10200.0))) * 18.0)));
        galpha_ = saved_ga * bt_op;
        DrawCard(430.0f, 86.0f, 270.0f, 92.0f, 10.0f, th.surface_card);
        StrokeCircle(452.0f, 112.0f, 10.0f, th.state_ready, 0.95f, 1.8f);
        const double cd = EaseInOutCubic(Seg(lt, 10200.0, 10800.0));
        // check draw-on: dasharray 22, offset 22*(1-cd); stroke scales with the box
        DrawCheckPartial(443.5f, 103.5f, 17.0f, th.state_ready, 1.0f, 2.6f * (17.0f / 16.0f),
                         22.0f * static_cast<float>(cd));
        DrawSwapIcon(556.0f, 100.0f, 14.0f, th.text_dim);
        // 261229 (layout fit): line 1 is fitted into the band between the icon
        // row (swap icon bottom 114) and the 138 divider — the authored
        // cell-top anchor (470,118) put the ink 122..146, across the divider.
        // Line 2 is fitted into the band between the divider and the card
        // bottom (178) — the authored cell-top anchor (486,162) put the ink
        // 163..188, past the card's bottom edge and outside the card.
        DrawGlyphRunInBox(c_s3_bt_[0], 470.0f, 118.0f, th.text_muted, 1.0f, 2.4f, 430.0f, 115.0f,
                          700.0f, 137.0f);
        Line(444.0f, 138.0f, 686.0f, 138.0f, th.border_inner, 0.06f, 1.0f); // 261227 2F: token
        DrawCaretPair(446.0f, 148.0f, th.text_dim);
        DrawGlyphRunInBox(c_s3_bt_[1], 486.0f, 162.0f, th.text_secondary, 1.0f, 2.4f, 430.0f,
                          139.0f, 700.0f, 177.5f);
        galpha_ = saved_ga;
        PopLocal();
    }
    galpha_ = saved_ga;
}

void TutorialPainter::RenderScene4(double t) {
    const double lt = t - 25200.0;
    if (lt < 0.0) return;
    const auto& th = *theme_;
    const float saved_ga = galpha_;
    static const float xs[4] = {272.0f, 356.0f, 440.0f, 524.0f};

    // 4 engine tiles fly in (stagger 130 ms) with idle bob, then fade out
    for (int i = 0; i < 4; ++i) {
        const double u = EaseOutBack(Seg(lt, 300.0 + i * 130.0, 1100.0 + i * 130.0), 1.9);
        const double bob = std::sin((lt + i * 400.0) / 700.0) * 3.0;
        const double fade = 1.0 - EaseInCubic(Seg(lt, 4600.0 + i * 140.0, 5300.0 + i * 140.0));
        const float op = static_cast<float>(Clamp01d(u) * fade);
        if (op <= 0.001f) continue;
        const float sc = static_cast<float>((std::max)(0.001, u));
        const float cx = xs[i] + 32.0f;
        const float cy = 222.0f + static_cast<float>(bob) + 32.0f;
        // SVG: translate(x+32, 222+bob+32) scale(u) translate(-32,-32) over
        // TILE-LOCAL coords (0..64) — row-vector D2D order below.
        PushLocal(D2D1::Matrix3x2F::Translation(-32.0f, -32.0f) *
                  D2D1::Matrix3x2F::Scale(sc, sc) *
                  D2D1::Matrix3x2F::Translation(cx, cy));
        galpha_ = saved_ga * op;
        DrawCard(0.0f, 0.0f, 64.0f, 64.0f, 12.0f, th.surface_card);
        switch (i) {
            case 0: DrawCubeIcon(16.0f, 16.0f, 32.0f, th.accent_primary); break;
            case 1: DrawGRingIcon(16.0f, 16.0f, 32.0f); break;
            case 2: DrawBoltIcon(16.0f, 16.0f, th.state_busy); break;
            // 261227 2F (audit P2-08): user tile ink is warning_stroke (was brand gold).
            default: DrawUserBoxIcon(16.0f, 16.0f, 32.0f, th.warning_stroke); break;
        }
        galpha_ = saved_ga;
        PopLocal();
    }

    // selection ring: cube (default) -> bolt at local 2300
    const double so = EaseOutCubic(Seg(lt, 1300.0, 1600.0)) *
                      (1.0 - EaseInCubic(Seg(lt, 4600.0, 5000.0)));
    if (so > 0.001) {
        galpha_ = saved_ga * static_cast<float>(so);
        const float sel_x = (lt >= 2300.0) ? 440.0f : 272.0f;
        StrokeRRect(sel_x, 222.0f, 64.0f, 64.0f, 12.0f, th.accent_primary, 1.0f, 2.0f);
        galpha_ = saved_ga;
    }

    // "change anytime" orbit: ellipse draw-on 2600..3800, comet arc 3800..5000
    const double orbit_op =
        Seg(lt, 2600.0, 2900.0) * (1.0 - EaseInCubic(Seg(lt, 4700.0, 5200.0)));
    if (orbit_op > 0.001) {
        galpha_ = saved_ga * static_cast<float>(orbit_op);
        const double dl = EaseInOutCubic(Seg(lt, 2600.0, 3800.0));
        DrawEllipseArc(430.0f, 258.0f, 208.0f, 88.0f, 0.0, 2.0 * kPi * dl, th.accent_primary, 0.50f,
                       2.0f);
        if (lt >= 3800.0) {
            const double a_deg = std::fmod((lt - 3800.0) / 1200.0 * 360.0, 360.0);
            const double rad = a_deg * kPi / 180.0;
            const float hx = 430.0f + 208.0f * static_cast<float>(std::cos(rad));
            const float hy = 258.0f + 88.0f * static_cast<float>(std::sin(rad));
            // short 18-degree leading arc + arrowhead orbiting the row
            DrawEllipseArc(430.0f, 258.0f, 208.0f, 88.0f, (a_deg + 18.0) * kPi / 180.0,
                           a_deg * kPi / 180.0, th.accent_primary, 1.0f, 3.0f);
            PushLocal(D2D1::Matrix3x2F::Rotation(static_cast<float>(a_deg + 90.0)) *
                      D2D1::Matrix3x2F::Translation(hx, hy));
            FillGeometry(g_arrow_head_.Get(), th.accent_primary, 1.0f);
            PopLocal();
        }
        galpha_ = saved_ga;
    }
    galpha_ = saved_ga;
}

void TutorialPainter::RenderScene5(double t) {
    const double lt = t - 30600.0;
    if (lt < 0.0) return;
    const auto& th = *theme_;
    const float saved_ga = galpha_;
    const double co = EaseOutBack(Seg(lt, 500.0, 950.0), 1.6);
    const float op = static_cast<float>(Clamp01d(co));
    if (op > 0.001f) {
        const float sc = static_cast<float>((std::max)(0.001, co));
        PushLocal(D2D1::Matrix3x2F::Translation(-716.0f, -448.0f) *
                  D2D1::Matrix3x2F::Scale(sc, sc) *
                  D2D1::Matrix3x2F::Translation(716.0f, 448.0f));
        galpha_ = saved_ga * op;
        FillCircle(716.0f, 448.0f, 20.0f, th.surface_card, 0.96f);
        StrokeCircle(716.0f, 448.0f, 20.0f, th.border_inner, 0.10f, 1.0f); // 261227 2F: token
        StrokeCircle(716.0f, 448.0f, 20.0f, th.state_ready, 1.0f, 2.0f);
        const double cd = EaseInOutCubic(Seg(lt, 800.0, 1500.0));
        // check draw-on: dasharray 26, offset 26*(1-cd), stroke scales with the box
        DrawCheckPartial(704.0f, 436.0f, 24.0f, th.state_ready, 1.0f, 2.8f * (24.0f / 16.0f),
                         26.0f * static_cast<float>(cd));
        galpha_ = saved_ga;
        PopLocal();
    }
    galpha_ = saved_ga;
}

void TutorialPainter::RenderRipples(double t) {
    const auto& th = *theme_;
    // 261227 2F (audit P2-08): the F9 press ripples use the theme amber
    // stroke token (was the Fluent literal #8A7A00); the badge ripples use
    // the ready state token (was brand emerald).
    DrawRipple(t, 3700.0, 492.0f, 247.0f, th.accent_primary);
    DrawRipple(t, 9750.0, 657.0f, 290.0f, th.accent_primary);
    DrawRipple(t, 13600.0 + 2500.0, 381.0f, 348.0f, th.warning_stroke);
    DrawRipple(t, 13600.0 + 5450.0, 381.0f, 348.0f, th.warning_stroke);
    DrawRipple(t, 13600.0 + 5750.0, 618.0f, 497.0f, th.state_ready);
    DrawRipple(t, 13600.0 + 10850.0, 459.0f, 392.0f, th.state_busy);
    DrawRipple(t, 13600.0 + 10950.0, 545.0f, 132.0f, th.state_ready);
    DrawRipple(t, 27500.0, 472.0f, 254.0f, th.state_busy);
    DrawRipple(t, 30600.0 + 300.0, 618.0f, 497.0f, th.state_ready);
    DrawRipple(t, 30600.0 + 700.0, 618.0f, 497.0f, th.state_ready);
    DrawRipple(t, 30600.0 + 1600.0, 716.0f, 448.0f, th.state_ready);
}

void TutorialPainter::RenderCursor(double t) {
    float px = 0.0f, py = 0.0f;
    if (!tutorial::detail::CursorPosAt(t, px, py)) return;
    const auto& th = *theme_;
    // comet trail: 12 samples at 16 ms spacing, movement-gated
    for (int k = 12; k >= 1; --k) {
        float qx = 0.0f, qy = 0.0f;
        if (!tutorial::detail::CursorPosAt(t - k * 16.0, qx, qy)) continue;
        float p2x = px, p2y = py;
        if (!tutorial::detail::CursorPosAt(t - (k - 1) * 16.0, p2x, p2y)) {
            p2x = px;
            p2y = py;
        }
        const float dx = p2x - qx;
        const float dy = p2y - qy;
        const float mv = std::sqrt(dx * dx + dy * dy);
        const float gate = Clamp01f(mv / 3.0f);
        const float a = (1.0f - static_cast<float>(k) / 13.0f) * 0.22f * gate;
        if (a < 0.015f) continue;
        FillCircle(qx, qy + 2.0f, 0.7f + (1.0f - static_cast<float>(k) / 12.0f) * 2.2f,
                   th.accent_primary, a);
    }
    float sc = 1.0f;
    for (double pr : tutorial::detail::kPressMs) {
        const double d = t - pr;
        if (d >= 0.0 && d < 150.0) sc = 0.84f;
    }
    // soft black copy beneath, then body fill + 1 px ink outline
    PushLocal(D2D1::Matrix3x2F::Translation(0.8f, 0.8f) * D2D1::Matrix3x2F::Scale(sc, sc) *
              D2D1::Matrix3x2F::Translation(px, py));
    // 261227 2F (audit P2-08): the soft copy uses accent_ink (was #0B141A).
    FillGeometry(g_cursor_.Get(), th.accent_ink, 0.90f);
    PopLocal();
    PushLocal(D2D1::Matrix3x2F::Scale(sc, sc) * D2D1::Matrix3x2F::Translation(px, py));
    FillGeometry(g_cursor_.Get(), th.text_primary, 1.0f);
    StrokeGeometry(g_cursor_.Get(), th.accent_ink, 1.0f, 1.0f);
    PopLocal();
}

void TutorialPainter::RenderChrome(double t) {
    const auto& th = *theme_;
    const float strong = t >= 33000.0 ? 0.95f : 0.60f;
    const float saved_ga = galpha_;
    galpha_ = saved_ga * strong;
    DrawReplayIcon(778.0f, 16.0f, th.text_muted);
    DrawXIcon24(814.0f, 16.0f, th.text_muted);
    galpha_ = saved_ga;
    static const double bounds[5][2] = {
        {0.0, 6600.0}, {6600.0, 13600.0}, {13600.0, 25200.0}, {25200.0, 30600.0},
        {30600.0, 36000.0}};
    for (int i = 0; i < 5; ++i) {
        const bool on = t >= bounds[i][0] && t < bounds[i][1];
        const bool done = t >= bounds[i][1];
        const float opacity = on ? 1.0f : (done ? 0.75f : 0.45f);
        const float r = on ? 3.6f : 3.0f;
        FillCircle(406.0f + static_cast<float>(i) * 12.0f, 514.0f, r,
                   (on || done) ? th.accent_primary : th.border_strong, opacity);
    }
}

// ---- offscreen PNG encoder (WIC) ------------------------------------------

bool EncodePngBgra(const void* bits, int w, int h, const wchar_t* path) {
    using Microsoft::WRL::ComPtr;
    if (!bits || w <= 0 || h <= 0 || path == nullptr) return false;
    const HRESULT co_hr = ::CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    bool ok = false;
    do {
        ComPtr<IWICImagingFactory> wic;
        if (FAILED(::CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                                      IID_PPV_ARGS(&wic))) ||
            !wic) {
            break;
        }
        ComPtr<IWICBitmap> bitmap;
        const UINT stride = static_cast<UINT>(w) * 4u;
        const UINT buf_size = stride * static_cast<UINT>(h);
        if (FAILED(wic->CreateBitmapFromMemory(
                static_cast<UINT>(w), static_cast<UINT>(h), GUID_WICPixelFormat32bppBGRA, stride,
                buf_size, const_cast<BYTE*>(static_cast<const BYTE*>(bits)), &bitmap)) ||
            !bitmap) {
            break;
        }
        ComPtr<IWICStream> stream;
        if (FAILED(wic->CreateStream(&stream)) || !stream) break;
        if (FAILED(stream->InitializeFromFilename(path, GENERIC_WRITE))) break;
        ComPtr<IWICBitmapEncoder> encoder;
        if (FAILED(wic->CreateEncoder(GUID_ContainerFormatPng, nullptr, &encoder)) || !encoder) {
            break;
        }
        if (FAILED(encoder->Initialize(stream.Get(), WICBitmapEncoderNoCache))) break;
        ComPtr<IWICBitmapFrameEncode> frame;
        if (FAILED(encoder->CreateNewFrame(&frame, nullptr)) || !frame) break;
        if (FAILED(frame->Initialize(nullptr))) break;
        if (FAILED(frame->SetSize(static_cast<UINT>(w), static_cast<UINT>(h)))) break;
        WICPixelFormatGUID fmt = GUID_WICPixelFormat32bppBGRA;
        if (FAILED(frame->SetPixelFormat(&fmt))) break;
        if (FAILED(frame->WriteSource(bitmap.Get(), nullptr))) break;
        if (FAILED(frame->Commit())) break;
        if (FAILED(encoder->Commit())) break;
        ok = true;
    } while (false);
    if (SUCCEEDED(co_hr)) ::CoUninitialize();
    return ok;
}

constexpr wchar_t kTutorialClass[] = L"Emebalachat_TutorialWindow";
// 261227 2F (audit P1-10): the old 16 ms repeating timer (kTutorialTimerId /
// kTutorialAnimIntervalMs) is gone. Animated playback rides the shared
// ui::AnimationScheduler (its own 15 ms timer, auto-killed when the last
// entry unregisters); the id below is a ONE-SHOT scene timer, killed the
// moment it fires, that carries the playhead across a static span and paces
// the reduced-motion scene steps (zero animation timers in that mode).
constexpr UINT_PTR kTutorialSceneTimerId = 7741;
// Live layered backdrop: the dark surface_canvas scrim dims the desktop ~55%.
constexpr float kLiveScrimAlpha = 0.55f;

// Cross-thread publication of the visible tutorial hwnd (own-window exemption
// reads ONLY this atomic — never GUI-thread state).
std::atomic<HWND> g_tutorial_hwnd{nullptr};

// 261227 P1-01: the live TutorialWindow instance for the process-wide
// TutorialShutdown() seam. Set by Create(), cleared by ~TutorialWindow when it
// owns the slot (GUI thread only, like every Impl field).
std::atomic<TutorialWindow*> g_tutorial_live_window{nullptr};

} // namespace

struct TutorialWindow::Impl {
    HINSTANCE hinstance = nullptr;
    HWND hwnd = nullptr;
    bool shown = false;
    bool closing = false;
    DWORD gui_thread_id = 0;
    OutcomeCallback callback;
    std::unique_ptr<TutorialPainter> painter;
    std::function<double()> clock_ms;
    double base_ms = 0.0;
    bool animations_enabled = true;
    int reduced_scene = 0;
    int width_px = 0;
    int height_px = 0;
    UINT dpi = 96;
    // 261227 2F (audit P1-10): one shared demand-driven tick (attached in
    // Create, detached on teardown) + the registration id of the scene step
    // that is currently animating (kInvalidId = no animation timer armed).
    ui::AnimationScheduler scheduler_;
    int animation_id_ = ui::AnimationScheduler::kInvalidId;

    static double SteadyNowMs() {
        using namespace std::chrono;
        return static_cast<double>(
                   duration_cast<microseconds>(steady_clock::now().time_since_epoch()).count()) /
               1000.0;
    }
    double Now() const { return clock_ms ? clock_ms() : SteadyNowMs(); }

    static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    // 261229 (layout fit): maps a client point in physical px into logical
    // stage DIP through the SAME fit RenderFrame uses (actual client rect at
    // the current DPI), so chrome hit-testing matches what is painted.
    void ClientToStageDip(int cx_px, int cy_px, float& lx_dip, float& ly_dip) const;
    void RenderAt(double display_t);
    void Replay();
    void AdvanceFromInput();
    void HandlePrimaryClick(float lx_dip, float ly_dip);
    void Finish(TutorialOutcome outcome);
    void TeardownWindow();
    // 261227 2F: scene-step pacing (audit P1-10).
    void StartAnimation();
    void StopAnimation();
    void ArmSceneTimer(double delay_ms);
    void DisarmSceneTimer();
    void StartReducedScene();
    void AdvanceReducedScene();
    void OnAnimTick(float dt);
    void OnSceneTimer();
    void ApplyMotionPreference();
    void HandleDpiChanged(const RECT* suggested);
};

void TutorialWindow::Impl::ClientToStageDip(int cx_px, int cy_px, float& lx_dip,
                                            float& ly_dip) const {
    RECT client = {};
    int cw = width_px;
    int ch = height_px;
    if (hwnd && ::GetClientRect(hwnd, &client) && client.right > client.left &&
        client.bottom > client.top) {
        cw = static_cast<int>(client.right - client.left);
        ch = static_cast<int>(client.bottom - client.top);
    }
    const tutorial::StageFit fit = tutorial::PlanStageFit(cw, ch, dpi);
    tutorial::ClientPxToStageDip(fit, dpi, cx_px, cy_px, lx_dip, ly_dip);
}

void TutorialWindow::Impl::RenderAt(double display_t) {
    if (!painter || !hwnd) return;
    // 261229 (layout fit): the frame is sized from the ACTUAL client rect in
    // physical pixels (GetClientRect), not from the planned placement — the
    // stage fit (PlanStageFit, inside RenderFrame) letterboxes the 860x540
    // DIP stage into whatever the client really is at the current DPI.
    RECT client = {};
    if (::GetClientRect(hwnd, &client) && client.right > client.left &&
        client.bottom > client.top) {
        width_px = static_cast<int>(client.right - client.left);
        height_px = static_cast<int>(client.bottom - client.top);
    }
    if (width_px < 1 || height_px < 1) return;
    if (!painter->RenderFrame(display_t, width_px, height_px, kLiveScrimAlpha, dpi)) {
        // Device-lost frame: the painter already recreated the target; the
        // next timer tick repaints.
        return;
    }
    painter->PresentTo(hwnd);
}

// ---- 261227 2F (audit P1-10): scene-step pacing ----------------------------

void TutorialWindow::Impl::StopAnimation() {
    if (animation_id_ != ui::AnimationScheduler::kInvalidId) {
        scheduler_.Unregister(animation_id_); // last entry out -> timer killed
        animation_id_ = ui::AnimationScheduler::kInvalidId;
    }
}

void TutorialWindow::Impl::StartAnimation() {
    // Animated mode only: the reduced-motion contract is ZERO animation
    // timers, so the scheduler is never given a registration there.
    if (!animations_enabled || animation_id_ != ui::AnimationScheduler::kInvalidId) return;
    animation_id_ = scheduler_.Register([this](float dt) { OnAnimTick(dt); });
}

void TutorialWindow::Impl::ArmSceneTimer(double delay_ms) {
    if (!hwnd) return;
    ::KillTimer(hwnd, kTutorialSceneTimerId);
    double d = delay_ms;
    if (!(d >= 1.0)) d = 1.0; // also absorbs NaN
    if (d > 1000000.0) d = 1000000.0;
    ::SetTimer(hwnd, kTutorialSceneTimerId, static_cast<UINT>(d + 0.5), nullptr);
}

void TutorialWindow::Impl::DisarmSceneTimer() {
    if (hwnd) ::KillTimer(hwnd, kTutorialSceneTimerId);
}

void TutorialWindow::Impl::StartReducedScene() {
    // Reduced motion: render this scene's static keyframe ONCE, then a single
    // one-shot scene timer carries the step to its boundary. The scene switch
    // (the next call into this function) renders the next keyframe once.
    StopAnimation();
    RenderAt(tutorial::StaticKeyframeMs(reduced_scene));
    ArmSceneTimer(static_cast<double>(tutorial::kSceneDurationMs[reduced_scene]));
}

void TutorialWindow::Impl::AdvanceReducedScene() {
    if (reduced_scene >= tutorial::kSceneCount) {
        Finish(TutorialOutcome::Completed);
        return;
    }
    ++reduced_scene;
    StartReducedScene();
}

void TutorialWindow::Impl::OnAnimTick(float /*dt*/) {
    if (!hwnd || !shown || closing) {
        StopAnimation();
        return;
    }
    const double now = Now();
    const double elapsed = now - base_ms;
    if (elapsed >= tutorial::kLoopMs) {
        Finish(TutorialOutcome::Completed);
        return;
    }
    const double t = tutorial::LoopTime(elapsed);
    RenderAt(t);
    // Auto-kill: once the frame is static (the hold tail after the 33000 chrome
    // flip) unregister the step. The scheduler drops its 15 ms timer instead of
    // repainting an unchanging frame; one one-shot scene timer carries the
    // playhead to the next wake point (35620, the loop-end boundary window).
    if (tutorial::IsStaticHold(t)) {
        StopAnimation();
        ArmSceneTimer(tutorial::NextMotionWakeMs(t) - t);
    }
}

void TutorialWindow::Impl::OnSceneTimer() {
    // The WM_TIMER handler already killed the one-shot timer.
    if (!hwnd || !shown || closing) return;
    const double now = Now();
    if (!animations_enabled) {
        AdvanceReducedScene();
        return;
    }
    const double elapsed = now - base_ms;
    if (elapsed >= tutorial::kLoopMs) {
        Finish(TutorialOutcome::Completed);
        return;
    }
    const double t = tutorial::LoopTime(elapsed);
    RenderAt(t);
    if (tutorial::IsStaticHold(t)) {
        // Woke early (timer coalescing) still inside the static span: wait
        // out the remainder instead of re-arming the 60 FPS tick.
        ArmSceneTimer(tutorial::NextMotionWakeMs(t) - t);
        return;
    }
    StartAnimation(); // resume the last scene step (35620..36000)
}

void TutorialWindow::Impl::ApplyMotionPreference() {
    // 261227 2F (audit §1.2 / P1-10): WM_SETTINGCHANGE(SPI_SETCLIENTAREAANIMATION)
    // flipped the OS preference mid-play. Re-pace in place without moving the
    // playhead's scene.
    const bool enabled = !ui::motion::ReducedMotionEnabled();
    if (enabled == animations_enabled) return;
    animations_enabled = enabled;
    if (!hwnd || !shown || closing) return;
    const double now = Now();
    if (animations_enabled) {
        // Reduced -> animated: resume the timeline from the static keyframe
        // the current reduced scene was holding.
        DisarmSceneTimer();
        base_ms = now - tutorial::StaticKeyframeMs(reduced_scene);
        RenderAt(tutorial::LoopTime(now - base_ms));
        StartAnimation();
        return;
    }
    // Animated -> reduced: kill the 60 FPS tick, show the current scene's
    // static keyframe once and pace the rest with the one-shot scene timer.
    StopAnimation();
    DisarmSceneTimer();
    const double elapsed = now - base_ms;
    if (elapsed >= tutorial::kLoopMs) {
        Finish(TutorialOutcome::Completed);
        return;
    }
    reduced_scene = tutorial::SceneIndexAt(elapsed);
    StartReducedScene();
}

void TutorialWindow::Impl::HandleDpiChanged(const RECT* suggested) {
    if (!hwnd || closing) return;
    // 261227 2F (audit P1-10): WM_DPICHANGED was missing entirely. Re-plan
    // the stage for the new DPI (PlanPlacement on the anchor monitor's work
    // area), move + resize the layered window, recreate the device-dependent
    // painter resources at the new physical size and re-render the current
    // frame exactly once.
    RECT anchor = {};
    if (suggested) {
        // 261227 P3-03: lParam is nullable on a synthetic / malformed
        // message; it only anchors the monitor selection here.
        anchor = *suggested;
    } else if (!::GetWindowRect(hwnd, &anchor)) {
        anchor = RECT{0, 0, ::GetSystemMetrics(SM_CXSCREEN), ::GetSystemMetrics(SM_CYSCREEN)};
    }
    const POINT center{anchor.left + (anchor.right - anchor.left) / 2,
                       anchor.top + (anchor.bottom - anchor.top) / 2};
    RECT work = {};
    MONITORINFO mi = {};
    mi.cbSize = sizeof(mi);
    const HMONITOR mon = ::MonitorFromPoint(center, MONITOR_DEFAULTTONEAREST);
    if (mon && ::GetMonitorInfoW(mon, &mi)) {
        work = mi.rcWork;
    } else if (!::SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0)) {
        work = RECT{0, 0, ::GetSystemMetrics(SM_CXSCREEN), ::GetSystemMetrics(SM_CYSCREEN)};
    }
    dpi = ui::WindowDpi(hwnd);
    const tutorial::Placement pl = tutorial::PlanPlacement(work, dpi);
    width_px = pl.width_px;
    height_px = pl.height_px;
    ::SetWindowPos(hwnd, nullptr, pl.x, pl.y, pl.width_px, pl.height_px,
                   SWP_NOZORDER | SWP_NOACTIVATE);
    if (painter) painter->ResizeForDpi(width_px, height_px);
    DIAG_LOG("UI", "first_run_tutorial dpi_changed dpi=%u x=%d y=%d w=%d h=%d", dpi, pl.x, pl.y,
             pl.width_px, pl.height_px);
    if (!shown) return;
    const double now = Now();
    if (!animations_enabled) {
        RenderAt(tutorial::StaticKeyframeMs(reduced_scene));
        return;
    }
    const double elapsed = now - base_ms;
    if (elapsed >= tutorial::kLoopMs) return; // the next tick completes the play
    RenderAt(tutorial::LoopTime(elapsed < 0.0 ? 0.0 : elapsed));
}

void TutorialWindow::Impl::Replay() {
    if (!hwnd || closing) return;
    const double now = Now();
    base_ms = now;
    reduced_scene = 0;
    DisarmSceneTimer();
    if (animations_enabled) {
        RenderAt(0.0);
        StartAnimation(); // no-op when the step tick is already registered
        return;
    }
    StopAnimation();
    RenderAt(tutorial::StaticKeyframeMs(0));
    ArmSceneTimer(static_cast<double>(tutorial::kSceneDurationMs[0]));
}

void TutorialWindow::Impl::AdvanceFromInput() {
    if (!hwnd || !shown || closing) return;
    const double now = Now();
    if (animations_enabled) {
        const double t = tutorial::LoopTime(now - base_ms);
        const double next = tutorial::NextBoundaryAfter(t);
        if (next >= tutorial::kLoopMs) {
            Finish(TutorialOutcome::Completed);
            return;
        }
        DisarmSceneTimer();
        base_ms = now - next;
        RenderAt(next);
        StartAnimation(); // resume the step tick if a static hold had killed it
        return;
    }
    DisarmSceneTimer();
    if (reduced_scene >= tutorial::kSceneCount) {
        Finish(TutorialOutcome::Completed);
        return;
    }
    ++reduced_scene;
    StartReducedScene(); // keyframe once + one-shot timer for the new step
}

void TutorialWindow::Impl::HandlePrimaryClick(float lx_dip, float ly_dip) {
    const tutorial::ChromeHit hit = tutorial::HitTestChromeDip(lx_dip, ly_dip);
    if (hit == tutorial::ChromeHit::Replay) {
        Replay();
        return;
    }
    if (hit == tutorial::ChromeHit::Skip) {
        Finish(TutorialOutcome::Skipped);
        return;
    }
    AdvanceFromInput();
}

void TutorialWindow::Impl::TeardownWindow() {
    // 261227 2F: the scene step tick (AnimationScheduler) and the one-shot
    // scene timer die before the HWND does — no timer outlives the window.
    StopAnimation();
    scheduler_.Detach();
    if (hwnd) {
        ::KillTimer(hwnd, kTutorialSceneTimerId);
        g_tutorial_hwnd.store(nullptr, std::memory_order_release);
        closing = true;
        ::DestroyWindow(hwnd);
        hwnd = nullptr;
    }
    shown = false;
}

void TutorialWindow::Impl::Finish(TutorialOutcome outcome) {
    if (closing) return;
    closing = true;
    StopAnimation();
    if (hwnd) {
        ::KillTimer(hwnd, kTutorialSceneTimerId);
        scheduler_.Detach();
        ::ShowWindow(hwnd, SW_HIDE);
        g_tutorial_hwnd.store(nullptr, std::memory_order_release);
        ::DestroyWindow(hwnd); // WM_DESTROY clears hwnd / shown
    }
    shown = false;
    OutcomeCallback cb = callback;
    callback = nullptr;
    if (cb) cb(outcome);
}

LRESULT CALLBACK TutorialWindow::Impl::WndProc(HWND hwnd, UINT msg, WPARAM wParam,
                                               LPARAM lParam) {
    auto* p = reinterpret_cast<TutorialWindow::Impl*>(
        ::GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
        p = static_cast<TutorialWindow::Impl*>(cs->lpCreateParams);
        ::SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(p));
        return ::DefWindowProcW(hwnd, msg, wParam, lParam);
    }
    if (!p) return ::DefWindowProcW(hwnd, msg, wParam, lParam);
    switch (msg) {
        case WM_ERASEBKGND:
            return 1;
        case WM_MOUSEACTIVATE:
            return MA_ACTIVATE;
        case WM_TIMER:
            // 261227 2F (audit P1-10): the shared AnimationScheduler owns its
            // 15 ms tick (kTimerId 0x7FF0); kTutorialSceneTimerId is the
            // one-shot scene timer, killed the moment it fires.
            if (p->scheduler_.HandleMessage(hwnd, msg, wParam, lParam)) return 0;
            if (wParam == kTutorialSceneTimerId) {
                ::KillTimer(hwnd, kTutorialSceneTimerId); // one-shot
                p->OnSceneTimer();
                return 0;
            }
            break;
        case WM_LBUTTONDOWN: {
            const int cx = static_cast<int>(static_cast<short>(LOWORD(lParam)));
            const int cy = static_cast<int>(static_cast<short>(HIWORD(lParam)));
            // 261229 (layout fit): map through the same letterbox fit the
            // painter uses (actual client rect at the current DPI).
            float lx = 0.0f, ly = 0.0f;
            p->ClientToStageDip(cx, cy, lx, ly);
            p->HandlePrimaryClick(lx, ly);
            return 0;
        }
        case WM_RBUTTONDOWN:
            p->Finish(TutorialOutcome::Skipped);
            return 0;
        case WM_KEYDOWN:
            if (wParam == VK_ESCAPE) {
                p->Finish(TutorialOutcome::Skipped);
                return 0;
            }
            if (wParam == 'R') {
                p->Replay();
                return 0;
            }
            if (wParam == VK_SPACE || wParam == VK_RETURN) {
                p->AdvanceFromInput();
                return 0;
            }
            break;
        case WM_SETCURSOR: {
            POINT pt = {};
            if (::GetCursorPos(&pt)) {
                ::ScreenToClient(hwnd, &pt);
                float lx = 0.0f, ly = 0.0f;
                p->ClientToStageDip(pt.x, pt.y, lx, ly);
                const bool hand = tutorial::HitTestChromeDip(lx, ly) != tutorial::ChromeHit::None;
                ::SetCursor(::LoadCursorW(nullptr, MAKEINTRESOURCEW(hand ? 32649 : 32512)));
                return TRUE;
            }
            break;
        }
        case WM_CLOSE:
            p->Finish(TutorialOutcome::Skipped);
            return 0;
        case WM_SETTINGCHANGE:
            // 261227 2F (audit §1.2 / P1-10): the OS reduced-motion preference
            // can flip mid-play; drop the cached gate and re-pace in place.
            if (wParam == SPI_SETCLIENTAREAANIMATION) {
                ui::motion::InvalidateReducedMotionCache();
                p->ApplyMotionPreference();
                return 0;
            }
            break;
        case WM_DPICHANGED:
            // 261227 2F (audit P1-10): handler added — re-plan the stage,
            // recreate the device resources and re-render the current frame.
            // 261229 (layout fit): HandleDpiChanged adopts the new dpi, and
            // RenderAt re-reads the ACTUAL client rect and re-runs the stage
            // fit (PlanStageFit) at the new DPI, so the fit always re-runs.
            p->HandleDpiChanged(reinterpret_cast<const RECT*>(lParam));
            return 0;
        case WM_DESTROY:
            ::KillTimer(hwnd, kTutorialSceneTimerId);
            p->StopAnimation();
            p->scheduler_.Detach();
            if (p->hwnd == hwnd) p->hwnd = nullptr;
            p->shown = false;
            g_tutorial_hwnd.store(nullptr, std::memory_order_release);
            return 0;
        default:
            break;
    }
    return ::DefWindowProcW(hwnd, msg, wParam, lParam);
}

// ---- TutorialWindow public surface ----------------------------------------

TutorialWindow::TutorialWindow() : impl_(std::make_unique<Impl>()) {}

TutorialWindow::~TutorialWindow() {
    // 261227 P1-01: HWND teardown + painter Shutdown (D2D COM release) travel
    // together with the object. main.cpp calls TutorialShutdown() BEFORE
    // CoUninitialize(), so the COM release is no longer left to this dtor.
    TutorialShutdown();
    if (g_tutorial_live_window.load(std::memory_order_acquire) == this) {
        g_tutorial_live_window.store(nullptr, std::memory_order_release);
    }
}

bool TutorialWindow::Create(HINSTANCE h_instance, OutcomeCallback on_outcome) {
    if (!impl_) impl_ = std::make_unique<Impl>();
    if (impl_->hwnd) return true;
    // 261227 P1-01: publish the live instance for the process-wide
    // TutorialShutdown() seam.
    g_tutorial_live_window.store(this, std::memory_order_release);
    if (!impl_->painter) impl_->painter = std::make_unique<TutorialPainter>();
    if (!impl_->painter->Init()) {
        DIAG_F("TUTORIAL/Create/000: D2D painter init failed\n");
        return false;
    }
    impl_->hinstance = h_instance;
    impl_->callback = std::move(on_outcome);
    impl_->gui_thread_id = ::GetCurrentThreadId();
    static bool class_registered = false;
    if (!class_registered) {
        WNDCLASSEXW wc = {};
        wc.cbSize = sizeof(wc);
        wc.style = CS_HREDRAW | CS_VREDRAW;
        wc.lpfnWndProc = &Impl::WndProc;
        wc.hInstance = h_instance;
        wc.hCursor = ::LoadCursorW(nullptr, MAKEINTRESOURCEW(32512));
        wc.lpszClassName = kTutorialClass;
        if (::RegisterClassExW(&wc) == 0 && ::GetLastError() != ERROR_CLASS_ALREADY_EXISTS) {
            DIAG_F("TUTORIAL/Create/001: RegisterClassExW failed (GLE %lu)\n", ::GetLastError());
            return false;
        }
        class_registered = true;
    }
    // Language-free visuals: the accessibility name reuses the existing
    // AppName StringId (window text is never painted — borderless layered).
    const std::wstring title = I18n::Get(StringId::AppName);
    impl_->width_px = static_cast<int>(tutorial::kStageWidthDip);
    impl_->height_px = static_cast<int>(tutorial::kStageHeightDip);
    impl_->hwnd = ::CreateWindowExW(WS_EX_LAYERED | WS_EX_TOPMOST | WS_EX_TOOLWINDOW,
                                    kTutorialClass, title.c_str(), WS_POPUP, -10000, -10000,
                                    impl_->width_px, impl_->height_px, nullptr, nullptr,
                                    h_instance, impl_.get());
    if (!impl_->hwnd) {
        DIAG_F("TUTORIAL/Create/002: CreateWindowExW failed (GLE %lu)\n", ::GetLastError());
        return false;
    }
    // 261227 2F: the shared animation scheduler is owned by this HWND; with
    // no registration it arms nothing (attaching costs zero timers).
    impl_->scheduler_.Attach(impl_->hwnd);
    impl_->closing = false;
    impl_->shown = false;
    return true;
}

void TutorialWindow::Show() {
    if (!impl_ || !impl_->hwnd || impl_->shown) return;
    RECT work = {};
    if (!::SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0)) {
        work = RECT{0, 0, ::GetSystemMetrics(SM_CXSCREEN), ::GetSystemMetrics(SM_CYSCREEN)};
    }
    const UINT dpi = ui::MonitorDpiAtPoint(POINT{work.left + (work.right - work.left) / 2,
                                                 work.top + (work.bottom - work.top) / 2});
    const tutorial::Placement pl = tutorial::PlanPlacement(work, dpi);
    impl_->width_px = pl.width_px;
    impl_->height_px = pl.height_px;
    impl_->dpi = dpi;
    // 261227 2F (audit P1-10): the shared reduced-motion gate (cached
    // SPI_GETCLIENTAREAANIMATION, invalidated on WM_SETTINGCHANGE) replaces
    // the direct SPI query.
    impl_->animations_enabled = !ui::motion::ReducedMotionEnabled();
    const double now = impl_->Now();
    impl_->base_ms = now;
    impl_->reduced_scene = 0;
    impl_->closing = false;
    // 261227 2F (review F-03): position the (still hidden) window and present
    // the first frame through UpdateLayeredWindow BEFORE the window becomes
    // visible, so the layered surface never flashes empty for one frame.
    ::SetWindowPos(impl_->hwnd, HWND_TOPMOST, pl.x, pl.y, pl.width_px, pl.height_px,
                   SWP_NOACTIVATE);
    impl_->RenderAt(impl_->animations_enabled ? 0.0 : tutorial::StaticKeyframeMs(0));
    impl_->shown = true;
    g_tutorial_hwnd.store(impl_->hwnd, std::memory_order_release);
    ::SetWindowPos(impl_->hwnd, HWND_TOPMOST, pl.x, pl.y, pl.width_px, pl.height_px,
                   SWP_SHOWWINDOW);
    ::SetForegroundWindow(impl_->hwnd);
    ::SetFocus(impl_->hwnd);
    // 261227 2F (audit P1-10): scene-step pacing. Animated: the shared ~60 FPS
    // AnimationScheduler tick (auto-kills when the frame goes static). Reduced
    // motion: ONE one-shot scene timer for the first scene, zero animation
    // timers.
    if (impl_->animations_enabled) {
        impl_->StartAnimation();
    } else {
        impl_->ArmSceneTimer(static_cast<double>(tutorial::kSceneDurationMs[0]));
    }
    DIAG_LOG("UI", "first_run_tutorial shown x=%d y=%d w=%d h=%d dpi=%u animations=%d", pl.x,
             pl.y, pl.width_px, pl.height_px, dpi, impl_->animations_enabled ? 1 : 0);
}

void TutorialWindow::Close() {
    if (!impl_) return;
    impl_->TeardownWindow();
    impl_->callback = nullptr;
    impl_->closing = false;
}

void TutorialWindow::TutorialShutdown() {
    if (!impl_) return;
    // 261227 P1-01: HWND first (no further WM_PAINT / WM_TIMER can reach the
    // painter), then the painter itself — releases the D2D factory, the DC
    // render target, the stroke style and every cached path geometry while
    // the COM apartment is still initialized. The outcome callback is dropped
    // without firing (same contract as Close()).
    impl_->TeardownWindow();
    if (impl_->painter) impl_->painter->Shutdown();
    impl_->callback = nullptr;
}

bool TutorialWindow::IsVisible() const { return impl_ && impl_->shown && impl_->hwnd != nullptr; }

HWND TutorialWindow::Hwnd() const { return impl_ ? impl_->hwnd : nullptr; }

bool TutorialWindow::OwnsPoint(POINT pt) {
    const HWND tutorial = g_tutorial_hwnd.load(std::memory_order_acquire);
    if (!tutorial) return false;
    const HWND under = ::WindowFromPoint(pt);
    if (!under) return false;
    const HWND root = ::GetAncestor(under, GA_ROOT);
    return (root ? root : under) == tutorial;
}

bool TutorialWindow::IsVisibleOnAnyThread() {
    return g_tutorial_hwnd.load(std::memory_order_acquire) != nullptr;
}

void TutorialWindow::SetClockForTest(std::function<double()> clock_ms) {
    if (!impl_) impl_ = std::make_unique<Impl>();
    impl_->clock_ms = std::move(clock_ms);
}

bool TutorialWindow::RenderFrameForTest(double time_ms, const wchar_t* path, UINT dpi,
                                          int width_px, int height_px, float backdrop_alpha) {
    if (!impl_) impl_ = std::make_unique<Impl>();
    if (!impl_->painter) impl_->painter = std::make_unique<TutorialPainter>();
    if (path == nullptr) return false;
    const UINT d = (dpi >= 96) ? dpi : 96;
    int w_px = static_cast<int>((static_cast<double>(tutorial::kStageWidthDip) * d) / 96.0 + 0.5);
    int h_px = static_cast<int>((static_cast<double>(tutorial::kStageHeightDip) * d) / 96.0 + 0.5);
    if (width_px > 0) w_px = width_px;
    if (height_px > 0) h_px = height_px;
    // 261229 (layout fit): the offscreen artboard is the stage at `dpi` — the
    // fit (PlanStageFit) resolves to scale 1 / offset 0 and the dpi/96 pixel
    // scale, exactly the prototype artboard.
    if (!impl_->painter->RenderFrame(time_ms, w_px, h_px, backdrop_alpha, d)) return false;
    const void* bits = impl_->painter->Bits();
    if (!bits) return false;
    return EncodePngBgra(bits, w_px, h_px, path);
}

bool TutorialWindow::CheckLivePathBoundsForTest(double time_ms, int width_px, int height_px,
                                                  UINT dpi) {
    if (!impl_) impl_ = std::make_unique<Impl>();
    if (!impl_->painter) impl_->painter = std::make_unique<TutorialPainter>();
    if (width_px < 2 || height_px < 2) return false;
    const UINT d = (dpi >= 96) ? dpi : 96;
    // The live window always rides the 0.55 scrim (kLiveScrimAlpha).
    if (!impl_->painter->RenderFrame(time_ms, width_px, height_px, kLiveScrimAlpha, d)) {
        return false;
    }
    const unsigned char* px = static_cast<const unsigned char*>(impl_->painter->Bits());
    if (!px) return false;
    // Letterboxed stage rect in physical px (PlanStageFit, scaled by dpi/96).
    const tutorial::StageFit fit = tutorial::PlanStageFit(width_px, height_px, d);
    const double to_px = static_cast<double>(d) / 96.0;
    const double stage_l = static_cast<double>(fit.offset_dip_x) * to_px;
    const double stage_t = static_cast<double>(fit.offset_dip_y) * to_px;
    const double stage_r =
        (static_cast<double>(fit.offset_dip_x) +
         static_cast<double>(tutorial::kStageWidthDip) * static_cast<double>(fit.scale_x)) *
        to_px;
    const double stage_b =
        (static_cast<double>(fit.offset_dip_y) +
         static_cast<double>(tutorial::kStageHeightDip) * static_cast<double>(fit.scale_y)) *
        to_px;
    // 1 px tolerance for antialiased edges on the stage boundary.
    for (int y = 0; y < height_px; ++y) {
        for (int x = 0; x < width_px; ++x) {
            const unsigned char a = px[(static_cast<std::size_t>(y) * width_px + x) * 4 + 3];
            if (a <= 8) continue;
            const double xd = static_cast<double>(x);
            const double yd = static_cast<double>(y);
            if (xd < stage_l - 1.0 || xd > stage_r + 1.0 || yd < stage_t - 1.0 ||
                yd > stage_b + 1.0) {
                return false;
            }
        }
    }
    return true;
}

bool TutorialWindow::CheckCaptionInkBandForTest(double time_ms, int width_px, int height_px,
                                                  UINT dpi, float region_l, float region_t,
                                                  float region_r, float region_b, float band_t,
                                                  float band_b) {
    if (!impl_) impl_ = std::make_unique<Impl>();
    if (!impl_->painter) impl_->painter = std::make_unique<TutorialPainter>();
    if (width_px < 2 || height_px < 2) return false;
    const UINT d = (dpi >= 96) ? dpi : 96;
    if (!impl_->painter->RenderFrame(time_ms, width_px, height_px, kLiveScrimAlpha, d)) {
        return false;
    }
    const unsigned char* px = static_cast<const unsigned char*>(impl_->painter->Bits());
    if (!px) return false;
    // Stage DIP -> physical px.
    const double to_px = static_cast<double>(d) / 96.0;
    const int x0 = (std::max)(0, static_cast<int>(std::lround(region_l * to_px)));
    const int x1 = (std::min)(width_px - 1, static_cast<int>(std::lround(region_r * to_px)));
    const int y0 = (std::max)(0, static_cast<int>(std::lround(region_t * to_px)));
    const int y1 = (std::min)(height_px - 1, static_cast<int>(std::lround(region_b * to_px)));
    const double band_lo = band_t * to_px - 1.0; // 1 px AA tolerance
    const double band_hi = band_b * to_px + 1.0;
    int ink_pixels = 0;
    for (int y = y0; y <= y1; ++y) {
        for (int x = x0; x <= x1; ++x) {
            const unsigned char* p = px + (static_cast<std::size_t>(y) * width_px + x) * 4;
            // Near-white ink (captions draw th.text_primary); the blue pill
            // and dark chips stay below every channel threshold.
            if (p[2] > 170 && p[1] > 170 && p[0] > 170) {
                ++ink_pixels;
                const double yd = static_cast<double>(y);
                if (yd < band_lo || yd > band_hi) return false;
            }
        }
    }
    return ink_pixels > 0;
}

// 261227 P1-01: process-wide shutdown seam (main.cpp calls this BEFORE
// CoUninitialize()). Destroys the live tutorial HWND and shuts its Direct2D
// painter down so all COM objects are released while the apartment is alive.
void TutorialShutdown() {
    TutorialWindow* live = g_tutorial_live_window.load(std::memory_order_acquire);
    if (live) {
        live->TutorialShutdown();
    }
}

} // namespace emebalachat
