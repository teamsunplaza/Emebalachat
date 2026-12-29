#pragma once
// 261227_0001 (Unit 1E, Wave 1): unified vector icon library.
// Header-only, pure geometry math: every glyph is authored on a 16 DIP grid and
// stroked at 1.5 DIP with round caps + round joins (RoundStrokeStyle) so the
// notched line-by-line pseudo-icons (DrawSwapIcon / DrawExplainIcon in theme.hpp
// and explain_popover_window.cpp) and the Unicode glyph stand-ins can be
// replaced by baked, cached ID2D1PathGeometry.
//
// Usage:
//   ID2D1PathGeometry* geo = nullptr;
//   if (SUCCEEDED(icons::BakeIcon(factory, icons::IconKind::Check, &geo))) {
//       // bake once, cache on the owner; per frame:
//       rt->DrawGeometry(geo, brush, icons::kStrokeDip,
//                        icons::RoundStrokeStyle(factory));
//   }
// The geometry lives on the 16 DIP grid (kGridDip). To draw at another size,
// scale by target_dip / kGridDip (see GridMatrix) before DrawGeometry; the
// stroke width scales with it (kStrokeDip * target_dip / kGridDip).
//
// Figure policy: closed loops (explain bubble, copy sheets, search ring, heart)
// use D2D1_FIGURE_END_CLOSED so the stroke closes with a round join and no
// seam. Stroke-glyph polylines (check, chevron, X, arrows, magnifier handle)
// stay one open figure per stroke with round caps/joins - closing those
// contours would draw a chord across the glyph. Either way the geometry is
// finalized through ID2D1GeometrySink::Close() inside BakeIcon.

#include <windows.h>
#include <d2d1.h>

#include <cstddef>

namespace emebalachat::ui::icons {

// 16 DIP master grid every glyph below is authored on.
inline constexpr float kGridDip = 16.0f;
// Default stroke weight for the 16 DIP grid.
inline constexpr float kStrokeDip = 1.5f;
// 18 DIP grid variant (larger placements / the explain callout recipe).
inline constexpr float kGridDipLarge = 18.0f;

enum class IconKind : int {
    Swap = 0,     // two anti-parallel arrows (the old DrawSwapIcon glyph)
    Explain,      // speech bubble with two text lines (the old DrawExplainIcon)
    Check,        // checkmark
    Copy,         // two overlapping sheets
    Search,       // magnifier (ring + handle)
    ChevronDown,  // downward chevron
    ClearX,       // dismiss X
    ArrowRight,   // right arrow
    Heart,        // support/heart
    Count
};

inline constexpr int kIconKindCount = static_cast<int>(IconKind::Count);

namespace detail {

// One closed rounded-rectangle contour drawn clockwise with four corner arcs.
inline void AddRoundedRectFigure(ID2D1GeometrySink* sink,
                                 float left, float top, float right, float bottom,
                                 float radius) noexcept {
    if (!sink) return;

    const float w = right - left;
    const float h = bottom - top;
    const float half_min = (w < h ? w : h) * 0.5f;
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

} // namespace detail

// ---------------------------------------------------------------------------
// Shared stroke style: round caps + round joins, solid.
// Cached per ID2D1Factory (fixed slot table, no heap). GUI thread only: the
// table is a plain function-local static with no locking, matching every D2D
// factory in the app (D2D1_FACTORY_TYPE_SINGLE_THREADED, UI thread). The
// returned pointer is owned by the cache and must not be released; it stays
// valid for the process lifetime (D2D resources outlive their factory).
// ---------------------------------------------------------------------------
inline ID2D1StrokeStyle* RoundStrokeStyle(ID2D1Factory* f) noexcept {
    if (!f) return nullptr;

    struct Slot {
        ID2D1Factory* factory;
        ID2D1StrokeStyle* style;
    };
    constexpr std::size_t kSlots = 16;
    static Slot slots[kSlots] = {};
    static std::size_t next_evict = 0;

    for (std::size_t i = 0; i < kSlots; ++i) {
        if (slots[i].style && slots[i].factory == f) return slots[i].style;
    }

    const D2D1_STROKE_STYLE_PROPERTIES props = D2D1::StrokeStyleProperties(
        D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND,
        D2D1_LINE_JOIN_ROUND, 10.0f, D2D1_DASH_STYLE_SOLID, 0.0f);
    ID2D1StrokeStyle* style = nullptr;
    if (FAILED(f->CreateStrokeStyle(&props, nullptr, 0, &style)) || !style) {
        return nullptr;
    }

    for (std::size_t i = 0; i < kSlots; ++i) {
        if (!slots[i].style) {
            slots[i].factory = f;
            slots[i].style = style;
            return style;
        }
    }
    const std::size_t slot = next_evict % kSlots;
    next_evict = slot + 1;
    if (slots[slot].style) slots[slot].style->Release();
    slots[slot].factory = f;
    slots[slot].style = style;
    return style;
}

// ---------------------------------------------------------------------------
// Path builders. Each adds its figures to an OPEN ID2D1GeometrySink; the
// caller (BakeIcon or a custom baker) calls sink->Close().
// ---------------------------------------------------------------------------

// Swap: two anti-parallel horizontal arrows. Top arrow points right (shaft
// y=5, head wings (10.5,2)/(10.5,8) to tip (13.5,5)); bottom arrow points
// left (shaft y=11, head wings (5.5,8)/(5.5,14) to tip (2.5,11)).
inline void AddSwap(ID2D1GeometrySink* sink) noexcept {
    if (!sink) return;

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
}

// Explain: closed speech bubble (tail at lower left, tip (4.5,14)) with two
// inner text lines.
inline void AddExplain(ID2D1GeometrySink* sink) noexcept {
    if (!sink) return;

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
}

// Check: (3,8.5) -> (6.5,12) -> (13,4.5).
inline void AddCheck(ID2D1GeometrySink* sink) noexcept {
    if (!sink) return;

    sink->BeginFigure(D2D1::Point2F(3.0f, 8.5f), D2D1_FIGURE_BEGIN_HOLLOW);
    sink->AddLine(D2D1::Point2F(6.5f, 12.0f));
    sink->AddLine(D2D1::Point2F(13.0f, 4.5f));
    sink->EndFigure(D2D1_FIGURE_END_OPEN);
}

// Copy: two closed rounded rectangles, back (1.5,1.5)-(9.5,9.5) and front
// (6.5,6.5)-(14.5,14.5), radius 2.
inline void AddCopy(ID2D1GeometrySink* sink) noexcept {
    if (!sink) return;

    detail::AddRoundedRectFigure(sink, 1.5f, 1.5f, 9.5f, 9.5f, 2.0f);
    detail::AddRoundedRectFigure(sink, 6.5f, 6.5f, 14.5f, 14.5f, 2.0f);
}

// Search: closed ring centred (7,7) radius 4.75, plus a 45-degree handle
// from the ring edge (10.36,10.36) to (13.5,13.5).
inline void AddSearch(ID2D1GeometrySink* sink) noexcept {
    if (!sink) return;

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
}

// ChevronDown: (4,6) -> (8,10) -> (12,6).
inline void AddChevronDown(ID2D1GeometrySink* sink) noexcept {
    if (!sink) return;

    sink->BeginFigure(D2D1::Point2F(4.0f, 6.0f), D2D1_FIGURE_BEGIN_HOLLOW);
    sink->AddLine(D2D1::Point2F(8.0f, 10.0f));
    sink->AddLine(D2D1::Point2F(12.0f, 6.0f));
    sink->EndFigure(D2D1_FIGURE_END_OPEN);
}

// ClearX: two crossing diagonals (4,4)-(12,12) and (12,4)-(4,12).
inline void AddClearX(ID2D1GeometrySink* sink) noexcept {
    if (!sink) return;

    sink->BeginFigure(D2D1::Point2F(4.0f, 4.0f), D2D1_FIGURE_BEGIN_HOLLOW);
    sink->AddLine(D2D1::Point2F(12.0f, 12.0f));
    sink->EndFigure(D2D1_FIGURE_END_OPEN);

    sink->BeginFigure(D2D1::Point2F(12.0f, 4.0f), D2D1_FIGURE_BEGIN_HOLLOW);
    sink->AddLine(D2D1::Point2F(4.0f, 12.0f));
    sink->EndFigure(D2D1_FIGURE_END_OPEN);
}

// ArrowRight: shaft (2.5,8)-(13.5,8), head wings (10,4.5)/(10,11.5) to tip
// (13.5,8).
inline void AddArrowRight(ID2D1GeometrySink* sink) noexcept {
    if (!sink) return;

    sink->BeginFigure(D2D1::Point2F(2.5f, 8.0f), D2D1_FIGURE_BEGIN_HOLLOW);
    sink->AddLine(D2D1::Point2F(13.5f, 8.0f));
    sink->EndFigure(D2D1_FIGURE_END_OPEN);

    sink->BeginFigure(D2D1::Point2F(10.0f, 4.5f), D2D1_FIGURE_BEGIN_HOLLOW);
    sink->AddLine(D2D1::Point2F(13.5f, 8.0f));
    sink->AddLine(D2D1::Point2F(10.0f, 11.5f));
    sink->EndFigure(D2D1_FIGURE_END_OPEN);
}

// Heart: one closed six-cubic contour, bottom tip (8,13.75), top dip
// (8,4.35), lobes at x=2 / x=14 peaking at y=2.25, sides at y=6.2.
inline void AddHeart(ID2D1GeometrySink* sink) noexcept {
    if (!sink) return;

    sink->BeginFigure(D2D1::Point2F(8.0f, 13.75f), D2D1_FIGURE_BEGIN_HOLLOW);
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
}

// Dispatches one IconKind into an open sink. Returns false for an unknown
// kind (nothing added).
inline bool AddIcon(ID2D1GeometrySink* sink, IconKind kind) noexcept {
    if (!sink) return false;
    switch (kind) {
        case IconKind::Swap:        AddSwap(sink); return true;
        case IconKind::Explain:     AddExplain(sink); return true;
        case IconKind::Check:       AddCheck(sink); return true;
        case IconKind::Copy:        AddCopy(sink); return true;
        case IconKind::Search:      AddSearch(sink); return true;
        case IconKind::ChevronDown: AddChevronDown(sink); return true;
        case IconKind::ClearX:      AddClearX(sink); return true;
        case IconKind::ArrowRight:  AddArrowRight(sink); return true;
        case IconKind::Heart:       AddHeart(sink); return true;
        default:                    return false;
    }
}

// Creates the path geometry for `kind` on the 16 DIP grid and finalizes it
// (Open -> builder -> Close). On success *out receives the geometry (caller
// owns one reference); on failure *out is null and the HRESULT is returned.
inline HRESULT BakeIcon(ID2D1Factory* factory,
                        IconKind kind,
                        ID2D1PathGeometry** out) noexcept {
    if (!out) return E_POINTER;
    *out = nullptr;
    if (!factory) return E_INVALIDARG;

    ID2D1PathGeometry* geometry = nullptr;
    HRESULT hr = factory->CreatePathGeometry(&geometry);
    if (FAILED(hr) || !geometry) {
        if (geometry) geometry->Release();
        return FAILED(hr) ? hr : E_FAIL;
    }

    ID2D1GeometrySink* sink = nullptr;
    hr = geometry->Open(&sink);
    if (FAILED(hr) || !sink) {
        if (sink) sink->Release();
        geometry->Release();
        return FAILED(hr) ? hr : E_FAIL;
    }

    if (!AddIcon(sink, kind)) {
        sink->Release();
        geometry->Release();
        return E_INVALIDARG;
    }

    hr = sink->Close();
    sink->Release();
    if (FAILED(hr)) {
        geometry->Release();
        return hr;
    }

    *out = geometry;
    return S_OK;
}

// Maps the 16 DIP grid into `bounds` (scale + translate). Multiply onto the
// render target transform (or pass to ID2D1Geometry::CreateTransformed...):
//   rt->SetTransform(GridMatrix(rect) * rt->GetTransform());
// Stroke width in the scaled space: kStrokeDip * (rect width / grid_dip).
inline D2D1_MATRIX_3X2_F GridMatrix(const D2D1_RECT_F& bounds,
                                    float grid_dip = kGridDip) noexcept {
    const float grid = (grid_dip > 0.0f) ? grid_dip : kGridDip;
    const float sx = (bounds.right - bounds.left) / grid;
    const float sy = (bounds.bottom - bounds.top) / grid;
    return D2D1::Matrix3x2F::Scale(sx, sy) *
           D2D1::Matrix3x2F::Translation(bounds.left, bounds.top);
}

} // namespace emebalachat::ui::icons
