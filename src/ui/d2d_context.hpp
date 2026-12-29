#pragma once

// 261227_0001 T2-1A (design-animation audit §3.1): shared GUI-thread Direct2D
// foundations.
//
//   GraphicsContext  One process-wide owner of the single ID2D1Factory,
//                    IDWriteFactory and IWICImagingFactory (replaces the six
//                    duplicate D2D factories, five DWrite factories and the
//                    per-call WIC CoCreateInstance sites). Lifetime is driven
//                    explicitly by wWinMain: Init() after CoInitializeEx,
//                    Shutdown() before CoUninitialize(). No static destructor
//                    ever releases COM.
//   CardBrushCache   Per-render-target, lazily built, reusable device
//                    resources so a 60 FPS animation tick performs ZERO COM
//                    allocations once warm: one mutable solid brush, an
//                    LRU-capped linear-gradient brush cache (key: height +
//                    theme + alpha), one shared round-cap/round-join stroke
//                    style, and pre-built icon path geometries by enum key.
//
// Threading: GUI thread only. The factories are D2D1_FACTORY_TYPE_SINGLE_THREADED
// and DWRITE_FACTORY_TYPE_SHARED, matching the literals every D2D surface used
// before this unit.
//
// Device-lost discipline: when EndDraw() returns D2DERR_RECREATE_TARGET the
// surface calls CardBrushCache::ReleaseAll() (and rebuilds its own render
// target). Every getter checks the attached target and the cached resource
// and lazily rebuilds what it needs from the owning target, so a null return
// means "no target / COM failure", never a stale resource.

#include <windows.h>
#include <d2d1.h>
#include <dwrite.h>
#include <wincodec.h>
#include <wrl/client.h>

#include <array>
#include <cstddef>
#include <cstdint>

#include "theme.hpp"

namespace emebalachat::ui {

// ---------------------------------------------------------------------------
// GraphicsContext — process-wide factory owner.
// ---------------------------------------------------------------------------
class GraphicsContext {
public:
    // Process-wide GUI-thread context. The reference is valid for the process
    // lifetime; its COM members exist only between Init() and Shutdown() and
    // are null outside that window, so callers fail soft on a null factory
    // (e.g. ui::ResolveUiFontFamily in typography.hpp returns the fallback).
    static GraphicsContext& Get() noexcept;

    GraphicsContext(const GraphicsContext&) = delete;
    GraphicsContext& operator=(const GraphicsContext&) = delete;

    // Creates the shared D2D (SINGLE_THREADED), DWrite (SHARED) and WIC
    // factories. Idempotent: returns S_OK immediately when already ready.
    // D2D and DWrite are required: a failure releases everything this call
    // created and returns the failing HRESULT (IsInitialized() stays false).
    // WIC is optional (image decoding only): a CoCreateInstance failure, for
    // example no COM apartment, leaves WIC() null and still returns S_OK.
    // Call after CoInitializeEx().
    HRESULT Init() noexcept;

    // Releases WIC, then DWrite, then D2D (reverse creation order). Idempotent:
    // safe to call twice, and safe before Init() or after a failed Init().
    // Call before CoUninitialize().
    void Shutdown() noexcept;

    // True when the required D2D + DWrite pair is alive.
    bool IsInitialized() const noexcept { return d2d_ && dwrite_; }

    // Non-owning accessors: the context holds the only reference.
    ID2D1Factory* D2D() const noexcept { return d2d_.Get(); }
    IDWriteFactory* DWrite() const noexcept { return dwrite_.Get(); }
    IWICImagingFactory* WIC() const noexcept { return wic_.Get(); }

private:
    GraphicsContext() noexcept = default;
    // Never runs: Get() allocates the instance on purpose so no static
    // destructor can release COM after CoUninitialize() at process exit.
    ~GraphicsContext() = default;

    Microsoft::WRL::ComPtr<ID2D1Factory> d2d_;
    Microsoft::WRL::ComPtr<IDWriteFactory> dwrite_;
    Microsoft::WRL::ComPtr<IWICImagingFactory> wic_;
};

// ---------------------------------------------------------------------------
// CardIconKind — keys for CardBrushCache::Icon().
//
// Geometries are authored on the same 16 DIP grid as ui::icons
// (src/ui/icons.hpp) and drawn in a (0,0)-(16,16) DIP box. Stroke polylines
// with CardBrushCache::RoundStroke() at 1.5 DIP (scaled with the draw matrix
// for other sizes); Heart is a closed filled contour (FillGeometry).
// ---------------------------------------------------------------------------
// Indices 0..8 intentionally match ui::icons::IconKind one-to-one, so a
// geometry baked by either path is interchangeable on the same 16 DIP grid.
enum class CardIconKind : int {
    Swap = 0,     // two anti-parallel arrows
    Explain,      // speech bubble with two text lines
    Check,        // checkmark polyline (3,8.5)-(6.5,12)-(13,4.5)
    Copy,         // two overlapping rounded sheets
    Search,       // magnifier ring + handle
    ChevronDown,  // down chevron
    ClearX,       // dismiss cross
    ArrowRight,   // right arrow
    Heart,        // closed heart contour (filled)
    SpinnerArc,   // open 270-degree arc, radius 6 about (8,8), rotatable
    Count
};
inline constexpr int kCardIconKindCount = static_cast<int>(CardIconKind::Count);

// ---------------------------------------------------------------------------
// CardBrushCache — per-render-target resource cache (one instance per surface).
//
// Ownership: the cache owns every COM resource it creates and never owns the
// render target (the surface owns that). Attach() the target once after it is
// created; after D2DERR_RECREATE_TARGET call ReleaseAll() and re-Attach() the
// replacement target.
// ---------------------------------------------------------------------------
class CardBrushCache {
public:
    // Gradient cache capacity (LRU eviction) and key quantization. The height
    // is bucketed to 1/16 DIP and the alpha to 1/64 so float noise cannot
    // mint cache keys; both steps are far below one rendered pixel.
    static constexpr int kMaxGradients = 16;
    static constexpr int kAlphaLevels = 64;
    static constexpr int kHeightLevelsPerDip = 16;

    // Cumulative allocation counters (never reset by ReleaseAll, so a caller
    // or a test can measure allocations across a device-lost cycle). A
    // steady-state 60 FPS tick should leave every counter unchanged.
    struct Stats {
        std::uint32_t solid_creates = 0;        // CreateSolidColorBrush calls
        std::uint32_t solid_recolors = 0;       // SetColor calls on reuse
        std::uint32_t gradient_creates = 0;     // brush + stop collection pairs
        std::uint32_t gradient_cache_hits = 0;  // exact key hits
        std::uint32_t gradient_rekeys = 0;      // opacity-only updates (no COM)
        std::uint32_t gradient_evictions = 0;   // LRU slots recycled
        std::uint32_t stroke_creates = 0;       // CreateStrokeStyle calls
        std::uint32_t icon_creates = 0;         // CreatePathGeometry calls
    };

    CardBrushCache() noexcept = default;
    ~CardBrushCache();

    CardBrushCache(const CardBrushCache&) = delete;
    CardBrushCache& operator=(const CardBrushCache&) = delete;

    // Binds the render target that future resources are created from.
    // Same pointer: no-op (the warm cache survives a redundant Attach).
    // Different pointer or null: ReleaseAll() first, then adopt the target.
    // The target is a non-owning pointer; a null target makes every getter
    // return null.
    void Attach(ID2D1RenderTarget* target) noexcept;

    // Drops every COM resource created from the current target (solid brush,
    // gradient brushes, stroke style, icon geometries) and leaves the target
    // attached. Call on D2DERR_RECREATE_TARGET; the next getter rebuilds what
    // it needs. Idempotent.
    void ReleaseAll() noexcept;

    ID2D1RenderTarget* Target() const noexcept { return target_; }
    bool IsAttached() const noexcept { return target_ != nullptr; }

    // One reusable solid brush: created on first use (or after ReleaseAll),
    // recolored with SetColor on reuse. Null without a target or when
    // CreateSolidColorBrush fails. The returned pointer is valid until the
    // next ReleaseAll()/Attach() on this cache.
    ID2D1SolidColorBrush* SolidBrush(const D2D1_COLOR_F& color) noexcept;

    // Vertical card-surface gradient for `theme`, spanning
    // (left_dip, top_dip) -> (left_dip, top_dip + height_dip) with overall
    // opacity `alpha` clamped to [0, 1]. Stops match ui::DrawElevatedCard:
    // offset 0 = surface_canvas lifted +3% luminance, offset 1 = surface_canvas
    // at surface_canvas_alpha; master alpha is the brush opacity.
    // Cached on (height, theme, alpha): an exact hit is allocation-free; a
    // same (height, theme) brush at a different alpha is re-keyed in place
    // with SetOpacity, so a fading alpha is allocation-free too. The returned
    // brush's start/end points are set on every call to the passed rect, so
    // it is ready for FillRoundedRectangle/FillRectangle at that origin.
    // Returns null when there is no target, height_dip is not a positive
    // finite value <= 32767, or COM creation fails. A returned pointer stays
    // valid until a later CardGradient() call evicts its slot (LRU, 16 slots)
    // or ReleaseAll()/Attach() runs: draw with it before calling again.
    ID2D1LinearGradientBrush* CardGradient(float height_dip, ThemeId theme, float alpha,
                                           float left_dip = 0.0f, float top_dip = 0.0f) noexcept;

    // Shared round-cap / round-join solid stroke style (miter limit 10, the
    // D2D1_STROKE_STYLE_PROPERTIES literal explain_popover_window.cpp and
    // tutorial_window.cpp already use). Created once from the target's
    // factory; null without a target or on failure.
    ID2D1StrokeStyle* RoundStroke() noexcept;

    // Lazily baked ID2D1PathGeometry for `kind`, cached by enum key. Null for
    // CardIconKind::Count and out-of-range values, without a target, or on
    // failure. Valid until the next ReleaseAll()/Attach().
    ID2D1PathGeometry* Icon(CardIconKind kind) noexcept;

    const Stats& GetStats() const noexcept { return stats_; }

private:
    struct GradientSlot {
        Microsoft::WRL::ComPtr<ID2D1LinearGradientBrush> brush;
        int height_key = 0;       // height in 1/kHeightLevelsPerDip DIP units
        int theme_key = 0;
        int alpha_key = 0;        // 0..kAlphaLevels
        std::uint64_t last_use = 0;
    };

    ID2D1RenderTarget* target_ = nullptr;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> solid_;
    std::array<GradientSlot, kMaxGradients> gradients_{};
    int gradient_count_ = 0;
    std::uint64_t use_clock_ = 0;
    Microsoft::WRL::ComPtr<ID2D1StrokeStyle> round_stroke_;
    std::array<Microsoft::WRL::ComPtr<ID2D1PathGeometry>,
               static_cast<std::size_t>(kCardIconKindCount)>
        icons_{};
    Stats stats_{};
};

} // namespace emebalachat::ui
