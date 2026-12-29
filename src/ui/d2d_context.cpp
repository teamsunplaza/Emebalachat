// 261227_0001 T2-1A (design-animation audit §3.1): implementation of the
// shared GUI-thread D2D/DWrite/WIC context and the per-render-target
// CardBrushCache. See d2d_context.hpp for the contract.

#include "d2d_context.hpp"

#include <algorithm>

namespace emebalachat::ui {

namespace {

// Upper bound accepted by CardGradient: the height is quantized to 1/16 DIP
// and stored in a 32-bit int key, so 32767 DIP (16383.5 is the largest
// quantizable value in practice) keeps every product well below INT_MAX.
constexpr float kMaxGradientHeightDip = 32767.0f;

// One closed rounded-rectangle contour drawn clockwise (the same figure
// recipe ui::icons uses, declared locally so this TU stays independent of the
// icon library's header).
void AddRoundedRectContour(ID2D1GeometrySink* sink,
                           float left, float top, float right, float bottom,
                           float radius) noexcept {
    if (!sink) return;

    const float w = right - left;
    const float h = bottom - top;
    const float half_min = ((w < h) ? w : h) * 0.5f;
    float r = (radius < half_min) ? radius : half_min;
    if (r < 0.0f) r = 0.0f;

    sink->BeginFigure(D2D1::Point2F(left + r, top), D2D1_FIGURE_BEGIN_HOLLOW);
    if (r <= 0.0f) {
        sink->AddLine(D2D1::Point2F(right, top));
        sink->AddLine(D2D1::Point2F(right, bottom));
        sink->AddLine(D2D1::Point2F(left, bottom));
        sink->AddLine(D2D1::Point2F(left, top));
        sink->EndFigure(D2D1_FIGURE_END_CLOSED);
        return;
    }
    const D2D1_SIZE_F arc = D2D1::SizeF(r, r);
    sink->AddLine(D2D1::Point2F(right - r, top));
    sink->AddArc(D2D1::ArcSegment(D2D1::Point2F(right, top + r), arc, 0.0f,
                                  D2D1_SWEEP_DIRECTION_CLOCKWISE, D2D1_ARC_SIZE_SMALL));
    sink->AddLine(D2D1::Point2F(right, bottom - r));
    sink->AddArc(D2D1::ArcSegment(D2D1::Point2F(right - r, bottom), arc, 0.0f,
                                  D2D1_SWEEP_DIRECTION_CLOCKWISE, D2D1_ARC_SIZE_SMALL));
    sink->AddLine(D2D1::Point2F(left + r, bottom));
    sink->AddArc(D2D1::ArcSegment(D2D1::Point2F(left, bottom - r), arc, 0.0f,
                                  D2D1_SWEEP_DIRECTION_CLOCKWISE, D2D1_ARC_SIZE_SMALL));
    sink->AddLine(D2D1::Point2F(left, top + r));
    sink->AddArc(D2D1::ArcSegment(D2D1::Point2F(left + r, top), arc, 0.0f,
                                  D2D1_SWEEP_DIRECTION_CLOCKWISE, D2D1_ARC_SIZE_SMALL));
    sink->EndFigure(D2D1_FIGURE_END_CLOSED);
}

// Writes the contour(s) of `kind` into an OPEN sink. Coordinates are the
// 16 DIP icon grid (same points as src/ui/icons.hpp; Heart and SpinnerArc are
// additive cache-only shapes). Returns false for an out-of-range kind.
bool AddCardIconFigures(ID2D1GeometrySink* sink, CardIconKind kind) noexcept {
    if (!sink) return false;
    switch (kind) {
        case CardIconKind::Explain:
            // Closed speech bubble (tail at lower left, tip (4.5,14)) with two
            // inner text lines (same figure as ui::icons::AddExplain).
            sink->BeginFigure(D2D1::Point2F(1.5f, 2.5f), D2D1_FIGURE_BEGIN_HOLLOW);
            sink->AddLine(D2D1::Point2F(14.5f, 2.5f));
            sink->AddLine(D2D1::Point2F(14.5f, 11.0f));
            sink->AddLine(D2D1::Point2F(7.0f, 11.0f));
            sink->AddLine(D2D1::Point2F(4.5f, 14.0f));
            sink->AddLine(D2D1::Point2F(1.5f, 11.0f));
            sink->EndFigure(D2D1_FIGURE_END_CLOSED);
            sink->BeginFigure(D2D1::Point2F(4.25f, 5.75f), D2D1_FIGURE_BEGIN_HOLLOW);
            sink->AddLine(D2D1::Point2F(11.75f, 5.75f));
            sink->EndFigure(D2D1_FIGURE_END_OPEN);
            sink->BeginFigure(D2D1::Point2F(4.25f, 8.25f), D2D1_FIGURE_BEGIN_HOLLOW);
            sink->AddLine(D2D1::Point2F(8.75f, 8.25f));
            sink->EndFigure(D2D1_FIGURE_END_OPEN);
            return true;

        case CardIconKind::Check:
            sink->BeginFigure(D2D1::Point2F(3.0f, 8.5f), D2D1_FIGURE_BEGIN_HOLLOW);
            sink->AddLine(D2D1::Point2F(6.5f, 12.0f));
            sink->AddLine(D2D1::Point2F(13.0f, 4.5f));
            sink->EndFigure(D2D1_FIGURE_END_OPEN);
            return true;

        case CardIconKind::Copy:
            AddRoundedRectContour(sink, 1.5f, 1.5f, 9.5f, 9.5f, 2.0f);
            AddRoundedRectContour(sink, 6.5f, 6.5f, 14.5f, 14.5f, 2.0f);
            return true;

        case CardIconKind::Search: {
            // Closed ring centred (7,7) radius 4.75 via two half arcs (the
            // sink has no AddEllipse; same figure as ui::icons::AddSearch),
            // plus a 45-degree handle from the ring edge to (13.5,13.5).
            const D2D1_SIZE_F ring = D2D1::SizeF(4.75f, 4.75f);
            sink->BeginFigure(D2D1::Point2F(7.0f, 2.25f), D2D1_FIGURE_BEGIN_HOLLOW);
            sink->AddArc(D2D1::ArcSegment(D2D1::Point2F(7.0f, 11.75f), ring, 0.0f,
                                          D2D1_SWEEP_DIRECTION_CLOCKWISE, D2D1_ARC_SIZE_SMALL));
            sink->AddArc(D2D1::ArcSegment(D2D1::Point2F(7.0f, 2.25f), ring, 0.0f,
                                          D2D1_SWEEP_DIRECTION_CLOCKWISE, D2D1_ARC_SIZE_SMALL));
            sink->EndFigure(D2D1_FIGURE_END_CLOSED);
            sink->BeginFigure(D2D1::Point2F(10.36f, 10.36f), D2D1_FIGURE_BEGIN_HOLLOW);
            sink->AddLine(D2D1::Point2F(13.5f, 13.5f));
            sink->EndFigure(D2D1_FIGURE_END_OPEN);
            return true;
        }

        case CardIconKind::ClearX:
            sink->BeginFigure(D2D1::Point2F(4.0f, 4.0f), D2D1_FIGURE_BEGIN_HOLLOW);
            sink->AddLine(D2D1::Point2F(12.0f, 12.0f));
            sink->EndFigure(D2D1_FIGURE_END_OPEN);
            sink->BeginFigure(D2D1::Point2F(12.0f, 4.0f), D2D1_FIGURE_BEGIN_HOLLOW);
            sink->AddLine(D2D1::Point2F(4.0f, 12.0f));
            sink->EndFigure(D2D1_FIGURE_END_OPEN);
            return true;

        case CardIconKind::Swap:
            sink->BeginFigure(D2D1::Point2F(2.5f, 5.0f), D2D1_FIGURE_BEGIN_HOLLOW);
            sink->AddLine(D2D1::Point2F(13.5f, 5.0f));
            sink->EndFigure(D2D1_FIGURE_END_OPEN);
            sink->BeginFigure(D2D1::Point2F(10.5f, 2.0f), D2D1_FIGURE_BEGIN_HOLLOW);
            sink->AddLine(D2D1::Point2F(13.5f, 5.0f));
            sink->AddLine(D2D1::Point2F(10.5f, 8.0f));
            sink->EndFigure(D2D1_FIGURE_END_OPEN);
            sink->BeginFigure(D2D1::Point2F(13.5f, 11.0f), D2D1_FIGURE_BEGIN_HOLLOW);
            sink->AddLine(D2D1::Point2F(2.5f, 11.0f));
            sink->EndFigure(D2D1_FIGURE_END_OPEN);
            sink->BeginFigure(D2D1::Point2F(5.5f, 8.0f), D2D1_FIGURE_BEGIN_HOLLOW);
            sink->AddLine(D2D1::Point2F(2.5f, 11.0f));
            sink->AddLine(D2D1::Point2F(5.5f, 14.0f));
            sink->EndFigure(D2D1_FIGURE_END_OPEN);
            return true;

        case CardIconKind::ChevronDown:
            sink->BeginFigure(D2D1::Point2F(4.0f, 6.0f), D2D1_FIGURE_BEGIN_HOLLOW);
            sink->AddLine(D2D1::Point2F(8.0f, 10.0f));
            sink->AddLine(D2D1::Point2F(12.0f, 6.0f));
            sink->EndFigure(D2D1_FIGURE_END_OPEN);
            return true;

        case CardIconKind::ArrowRight:
            sink->BeginFigure(D2D1::Point2F(2.5f, 8.0f), D2D1_FIGURE_BEGIN_HOLLOW);
            sink->AddLine(D2D1::Point2F(13.5f, 8.0f));
            sink->EndFigure(D2D1_FIGURE_END_OPEN);
            sink->BeginFigure(D2D1::Point2F(10.0f, 4.5f), D2D1_FIGURE_BEGIN_HOLLOW);
            sink->AddLine(D2D1::Point2F(13.5f, 8.0f));
            sink->AddLine(D2D1::Point2F(10.0f, 11.5f));
            sink->EndFigure(D2D1_FIGURE_END_OPEN);
            return true;

        case CardIconKind::Heart:
            sink->BeginFigure(D2D1::Point2F(8.0f, 13.75f), D2D1_FIGURE_BEGIN_FILLED);
            sink->AddBezier(D2D1::BezierSegment(D2D1::Point2F(10.5f, 11.5f),
                                                D2D1::Point2F(14.0f, 9.2f),
                                                D2D1::Point2F(14.0f, 6.2f)));
            sink->AddBezier(D2D1::BezierSegment(D2D1::Point2F(14.0f, 3.6f),
                                                D2D1::Point2F(12.2f, 2.25f),
                                                D2D1::Point2F(10.3f, 2.25f)));
            sink->AddBezier(D2D1::BezierSegment(D2D1::Point2F(8.9f, 2.25f),
                                                D2D1::Point2F(8.25f, 3.2f),
                                                D2D1::Point2F(8.0f, 4.35f)));
            sink->AddBezier(D2D1::BezierSegment(D2D1::Point2F(7.75f, 3.2f),
                                                D2D1::Point2F(7.1f, 2.25f),
                                                D2D1::Point2F(5.7f, 2.25f)));
            sink->AddBezier(D2D1::BezierSegment(D2D1::Point2F(3.8f, 2.25f),
                                                D2D1::Point2F(2.0f, 3.6f),
                                                D2D1::Point2F(2.0f, 6.2f)));
            sink->AddBezier(D2D1::BezierSegment(D2D1::Point2F(2.0f, 9.2f),
                                                D2D1::Point2F(5.5f, 11.5f),
                                                D2D1::Point2F(8.0f, 13.75f)));
            sink->EndFigure(D2D1_FIGURE_END_CLOSED);
            return true;

        case CardIconKind::SpinnerArc:
            // 270-degree arc of radius 6 about (8, 8): starts at the rightmost
            // point and sweeps clockwise to the top, in three 90-degree arcs
            // (the about_window spinner arc recipe on the 16 DIP grid).
            sink->BeginFigure(D2D1::Point2F(14.0f, 8.0f), D2D1_FIGURE_BEGIN_HOLLOW);
            sink->AddArc(D2D1::ArcSegment(D2D1::Point2F(8.0f, 14.0f), D2D1::SizeF(6.0f, 6.0f),
                                          0.0f, D2D1_SWEEP_DIRECTION_CLOCKWISE,
                                          D2D1_ARC_SIZE_SMALL));
            sink->AddArc(D2D1::ArcSegment(D2D1::Point2F(2.0f, 8.0f), D2D1::SizeF(6.0f, 6.0f),
                                          0.0f, D2D1_SWEEP_DIRECTION_CLOCKWISE,
                                          D2D1_ARC_SIZE_SMALL));
            sink->AddArc(D2D1::ArcSegment(D2D1::Point2F(8.0f, 2.0f), D2D1::SizeF(6.0f, 6.0f),
                                          0.0f, D2D1_SWEEP_DIRECTION_CLOCKWISE,
                                          D2D1_ARC_SIZE_SMALL));
            sink->EndFigure(D2D1_FIGURE_END_OPEN);
            return true;

        default:
            return false;
    }
}

// Builds the path geometry for `kind` from `factory`. On success *out receives
// one owning reference and the HRESULT is S_OK; on failure *out is null.
HRESULT BuildCardIcon(ID2D1Factory* factory, CardIconKind kind,
                      ID2D1PathGeometry** out) noexcept {
    if (!out) return E_POINTER;
    *out = nullptr;
    if (!factory) return E_INVALIDARG;

    Microsoft::WRL::ComPtr<ID2D1PathGeometry> geometry;
    HRESULT hr = factory->CreatePathGeometry(&geometry);
    if (FAILED(hr) || !geometry) {
        return FAILED(hr) ? hr : E_FAIL;
    }

    Microsoft::WRL::ComPtr<ID2D1GeometrySink> sink;
    hr = geometry->Open(&sink);
    if (FAILED(hr) || !sink) {
        return FAILED(hr) ? hr : E_FAIL;
    }

    if (!AddCardIconFigures(sink.Get(), kind)) {
        return E_INVALIDARG;
    }

    // Qualified through Get(): ComPtr::Close() is WRL's own release helper,
    // not ID2D1SimplifiedGeometrySink::Close().
    hr = sink.Get()->Close();
    if (FAILED(hr)) {
        return hr;
    }

    *out = geometry.Detach();
    return S_OK;
}

} // namespace

// ---- GraphicsContext -------------------------------------------------------

GraphicsContext& GraphicsContext::Get() noexcept {
    // Heap-allocated on purpose: no static destructor runs at process exit, so
    // COM is never released after CoUninitialize(). The factories' lifetime is
    // the explicit Init()/Shutdown() pair owned by wWinMain.
    static GraphicsContext* instance = new GraphicsContext();
    return *instance;
}

HRESULT GraphicsContext::Init() noexcept {
    if (d2d_ && dwrite_) {
        return S_OK;  // already initialized (idempotent)
    }

    if (!d2d_) {
        const HRESULT hr = ::D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED,
                                               d2d_.ReleaseAndGetAddressOf());
        if (FAILED(hr) || !d2d_) {
            Shutdown();
            return FAILED(hr) ? hr : E_FAIL;
        }
    }

    if (!dwrite_) {
        const HRESULT hr = ::DWriteCreateFactory(
            DWRITE_FACTORY_TYPE_SHARED,
            __uuidof(IDWriteFactory),
            reinterpret_cast<IUnknown**>(dwrite_.ReleaseAndGetAddressOf()));
        if (FAILED(hr) || !dwrite_) {
            Shutdown();
            return FAILED(hr) ? hr : E_FAIL;
        }
    }

    if (!wic_) {
        // WIC is optional (image decoding only): a failure here, for example
        // when the caller has no COM apartment, leaves WIC() null while the
        // required D2D/DWrite pair stays alive.
        Microsoft::WRL::ComPtr<IWICImagingFactory> wic;
        if (SUCCEEDED(::CoCreateInstance(CLSID_WICImagingFactory, nullptr,
                                         CLSCTX_INPROC_SERVER,
                                         IID_PPV_ARGS(&wic))) &&
            wic) {
            wic_ = wic;
        }
    }

    return S_OK;
}

void GraphicsContext::Shutdown() noexcept {
    // Reverse creation order: WIC, then DWrite, then D2D. Idempotent (ComPtr
    // Reset releases only a live reference), safe before Init().
    wic_.Reset();
    dwrite_.Reset();
    d2d_.Reset();
}

// ---- CardBrushCache --------------------------------------------------------

CardBrushCache::~CardBrushCache() {
    ReleaseAll();
}

void CardBrushCache::Attach(ID2D1RenderTarget* target) noexcept {
    if (target == target_) {
        return;  // redundant re-attach: the warm cache survives
    }
    ReleaseAll();
    target_ = target;
}

void CardBrushCache::ReleaseAll() noexcept {
    solid_.Reset();
    for (GradientSlot& slot : gradients_) {
        slot.brush.Reset();
        slot.height_key = 0;
        slot.theme_key = 0;
        slot.alpha_key = 0;
        slot.last_use = 0;
    }
    gradient_count_ = 0;
    use_clock_ = 0;
    round_stroke_.Reset();
    for (Microsoft::WRL::ComPtr<ID2D1PathGeometry>& geo : icons_) {
        geo.Reset();
    }
    // target_ stays attached on purpose: the surface rebuilds the device
    // resources on the same (recreated) target through the next getter call.
}

ID2D1SolidColorBrush* CardBrushCache::SolidBrush(const D2D1_COLOR_F& color) noexcept {
    if (!target_) {
        return nullptr;
    }
    if (!solid_) {
        if (FAILED(target_->CreateSolidColorBrush(color, solid_.ReleaseAndGetAddressOf())) ||
            !solid_) {
            solid_.Reset();
            return nullptr;
        }
        ++stats_.solid_creates;
        return solid_.Get();
    }
    solid_->SetColor(color);
    ++stats_.solid_recolors;
    return solid_.Get();
}

ID2D1LinearGradientBrush* CardBrushCache::CardGradient(float height_dip, ThemeId theme,
                                                       float alpha, float left_dip,
                                                       float top_dip) noexcept {
    if (!target_) {
        return nullptr;
    }
    if (!(height_dip > 0.0f) || height_dip > kMaxGradientHeightDip) {
        return nullptr;  // NaN / non-positive / absurd heights are refused
    }

    float master_alpha = alpha;
    if (!(master_alpha >= 0.0f)) {
        master_alpha = 0.0f;  // NaN fails the >= test and clamps to 0
    }
    if (master_alpha > 1.0f) {
        master_alpha = 1.0f;
    }

    // Quantize the key components: 1/16 DIP height steps, 1/64 alpha steps.
    const int height_key = static_cast<int>(
        height_dip * static_cast<float>(kHeightLevelsPerDip) + 0.5f);
    const int theme_key = static_cast<int>(theme);
    const int alpha_key = static_cast<int>(
        master_alpha * static_cast<float>(kAlphaLevels) + 0.5f);

    ++use_clock_;
    const D2D1_POINT_2F start = D2D1::Point2F(left_dip, top_dip);
    const D2D1_POINT_2F end = D2D1::Point2F(left_dip, top_dip + height_dip);

    // 1. Existing entry for this (height, theme): exact hit when the alpha
    //    bucket also matches; otherwise the same brush is re-keyed in place
    //    with SetOpacity (still zero COM allocations).
    for (int i = 0; i < gradient_count_; ++i) {
        GradientSlot& slot = gradients_[static_cast<std::size_t>(i)];
        if (slot.brush && slot.height_key == height_key && slot.theme_key == theme_key) {
            const bool exact_alpha = (slot.alpha_key == alpha_key);
            slot.alpha_key = alpha_key;
            slot.last_use = use_clock_;
            slot.brush->SetStartPoint(start);
            slot.brush->SetEndPoint(end);
            slot.brush->SetOpacity(master_alpha);
            if (exact_alpha) {
                ++stats_.gradient_cache_hits;
            } else {
                ++stats_.gradient_rekeys;
            }
            return slot.brush.Get();
        }
    }

    // 2. Miss: pick a free slot, or the least recently used one when full.
    int slot_index = 0;
    bool evicting = false;
    if (gradient_count_ < kMaxGradients) {
        slot_index = gradient_count_;
    } else {
        evicting = true;
        std::uint64_t oldest = gradients_[0].last_use;
        for (int i = 1; i < kMaxGradients; ++i) {
            if (gradients_[static_cast<std::size_t>(i)].last_use < oldest) {
                oldest = gradients_[static_cast<std::size_t>(i)].last_use;
                slot_index = i;
            }
        }
    }

    // 3. Build the brush: the same two-stop recipe as ui::DrawElevatedCard
    //    (offset 0 = surface_canvas lifted +3% luminance, offset 1 = the
    //    surface_canvas token at surface_canvas_alpha). Only the theme's
    //    stops are baked into the stop collection; the caller's alpha rides
    //    the brush opacity so a fade never rebuilds the brush.
    const ThemeTokens& tokens = GetThemeTokens(theme);
    const D2D1_COLOR_F base_fill = ColorFromHex(tokens.surface_canvas, tokens.surface_canvas_alpha);
    const auto lift3 = [](float c) noexcept { return (std::min)(1.0f, c * 1.03f); };
    const D2D1_COLOR_F top_fill = D2D1::ColorF(lift3(base_fill.r), lift3(base_fill.g),
                                               lift3(base_fill.b), base_fill.a);
    const D2D1_GRADIENT_STOP stops[2] = {
        { 0.0f, top_fill },
        { 1.0f, base_fill },
    };
    Microsoft::WRL::ComPtr<ID2D1GradientStopCollection> stop_collection;
    if (FAILED(target_->CreateGradientStopCollection(stops, 2, &stop_collection)) ||
        !stop_collection) {
        return nullptr;
    }
    Microsoft::WRL::ComPtr<ID2D1LinearGradientBrush> created;
    if (FAILED(target_->CreateLinearGradientBrush(
            D2D1::LinearGradientBrushProperties(start, end),
            stop_collection.Get(), &created)) ||
        !created) {
        return nullptr;
    }
    created->SetOpacity(master_alpha);

    GradientSlot& slot = gradients_[static_cast<std::size_t>(slot_index)];
    slot.brush.Reset();
    slot.brush.Attach(created.Detach());
    slot.height_key = height_key;
    slot.theme_key = theme_key;
    slot.alpha_key = alpha_key;
    slot.last_use = use_clock_;
    if (evicting) {
        ++stats_.gradient_evictions;
    } else {
        ++gradient_count_;
    }
    ++stats_.gradient_creates;
    return slot.brush.Get();
}

ID2D1StrokeStyle* CardBrushCache::RoundStroke() noexcept {
    if (!target_) {
        return nullptr;
    }
    if (!round_stroke_) {
        Microsoft::WRL::ComPtr<ID2D1Factory> factory;
        target_->GetFactory(&factory);  // ID2D1Resource::GetFactory returns void
        if (!factory) {
            return nullptr;
        }
        const D2D1_STROKE_STYLE_PROPERTIES props = D2D1::StrokeStyleProperties(
            D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND,
            D2D1_LINE_JOIN_ROUND, 10.0f, D2D1_DASH_STYLE_SOLID, 0.0f);
        if (FAILED(factory->CreateStrokeStyle(&props, nullptr, 0,
                                              round_stroke_.ReleaseAndGetAddressOf())) ||
            !round_stroke_) {
            round_stroke_.Reset();
            return nullptr;
        }
        ++stats_.stroke_creates;
    }
    return round_stroke_.Get();
}

ID2D1PathGeometry* CardBrushCache::Icon(CardIconKind kind) noexcept {
    const int index = static_cast<int>(kind);
    if (index < 0 || index >= kCardIconKindCount) {
        return nullptr;
    }
    if (!target_) {
        return nullptr;
    }
    Microsoft::WRL::ComPtr<ID2D1PathGeometry>& slot =
        icons_[static_cast<std::size_t>(index)];
    if (!slot) {
        Microsoft::WRL::ComPtr<ID2D1Factory> factory;
        target_->GetFactory(&factory);  // ID2D1Resource::GetFactory returns void
        if (!factory) {
            return nullptr;
        }
        ID2D1PathGeometry* built = nullptr;
        if (FAILED(BuildCardIcon(factory.Get(), kind, &built)) || !built) {
            return nullptr;
        }
        slot.Attach(built);
        ++stats_.icon_creates;
    }
    return slot.Get();
}

} // namespace emebalachat::ui
