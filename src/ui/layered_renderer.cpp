#include "layered_renderer.hpp"

namespace emebalachat {

LayeredD2DRenderer::~LayeredD2DRenderer() {
    ReleaseTarget();
    FreeBuffer();
}

bool LayeredD2DRenderer::CreateTarget(ID2D1Factory* factory,
                                      ID2D1DCRenderTarget** out_target) {
    ReleaseTarget(out_target);
    if (!factory) {
        return false;
    }
    // Byte-identical properties at all four original sites (REF-3.6 §6).
    D2D1_RENDER_TARGET_PROPERTIES rtProps = D2D1::RenderTargetProperties(
        D2D1_RENDER_TARGET_TYPE_DEFAULT,
        D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED)
    );
    ID2D1DCRenderTarget* target = nullptr;
    if (FAILED(factory->CreateDCRenderTarget(&rtProps, &target))) {
        if (out_target) {
            *out_target = nullptr;
        }
        return false;
    }
    target_ = target;
    // P2-07: a fresh target is never bound yet; invalidate any stale binding
    // left by the target this call just released (ReleaseTarget itself stays
    // byte-identical - the device-lost call-order contract is untouched).
    target_bound_ = false;
    if (out_target) {
        *out_target = target;
    }
    return true;
}

void LayeredD2DRenderer::ReleaseTarget(ID2D1DCRenderTarget** out_target) {
    if (target_) {
        target_->Release();
        target_ = nullptr;
    }
    if (out_target) {
        *out_target = nullptr;
    }
}

void LayeredD2DRenderer::ReallocateBuffer(int width, int height, UINT dpi, bool bind) {
    // P2-07: reject degenerate sizes, then skip the GDI triple churn when the
    // live buffer already matches the requested (width, height, dpi) triple.
    // The bind step still runs for a fresh (unbound) target so the device-lost
    // recreate preamble (CreateTarget + ReallocateBuffer with unchanged dims
    // at badge/tooltip/about) keeps its SetDpi + BindDC contract.
    if (width <= 0 || height <= 0) {
        return;
    }
    if (bitmap_ && width == buffer_width_ && height == buffer_height_ &&
        dpi == buffer_dpi_) {
        if (!bind || !target_ || target_bound_) {
            return; // nothing requested, nothing to bind, or already bound
        }
        // Unchanged geometry, fresh target: re-bind only, keep the DIB.
        target_->SetDpi(static_cast<float>(dpi), static_cast<float>(dpi));
        const RECT rcSame = { 0, 0, width, height };
        target_->BindDC(mem_dc_, &rcSame);
        target_bound_ = true;
        return;
    }

    FreeBuffer();

    HDC hScreenDC = ::GetDC(nullptr);
    mem_dc_ = ::CreateCompatibleDC(hScreenDC);

    BITMAPINFO bmi = {};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = width;
    bmi.bmiHeader.biHeight = -height; // Top-down DIB
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;

    bitmap_ = ::CreateDIBSection(mem_dc_, &bmi, DIB_RGB_COLORS, &bits_, nullptr, 0);
    old_bitmap_ = static_cast<HBITMAP>(::SelectObject(mem_dc_, bitmap_));
    ::ReleaseDC(nullptr, hScreenDC);
    if (bitmap_) {
        buffer_width_ = width;
        buffer_height_ = height;
        buffer_dpi_ = dpi;
    }

    if (bind && target_) {
        // REQ-R15: keep the D2D DPI transform in sync with the monitor DPI
        // whenever the physical buffer is re-allocated (initial create and
        // cross-DPI moves both land here).
        target_->SetDpi(static_cast<float>(dpi), static_cast<float>(dpi));
        RECT rc = { 0, 0, width, height };
        target_->BindDC(mem_dc_, &rc);
        target_bound_ = bitmap_ != nullptr;
    }
}

void LayeredD2DRenderer::FreeBuffer() {
    if (mem_dc_) {
        if (old_bitmap_) {
            ::SelectObject(mem_dc_, old_bitmap_);
            old_bitmap_ = nullptr;
        }
        if (bitmap_) {
            ::DeleteObject(bitmap_);
            bitmap_ = nullptr;
        }
        ::DeleteDC(mem_dc_);
        mem_dc_ = nullptr;
        bits_ = nullptr;
    }
    // P2-07: the guard geometry describes the LIVE DIB only; a freed buffer
    // also invalidates any binding the target held to it.
    buffer_width_ = 0;
    buffer_height_ = 0;
    buffer_dpi_ = 0;
    target_bound_ = false;
}

void LayeredD2DRenderer::Rebind(int width, int height, UINT dpi, bool set_dpi) {
    if (!target_ || !mem_dc_) {
        return;
    }
    if (set_dpi) {
        target_->SetDpi(static_cast<float>(dpi), static_cast<float>(dpi));
    }
    const RECT rc = { 0, 0, width, height };
    target_->BindDC(mem_dc_, &rc);
    // P2-07: track whether this bind left the target in the exact state the
    // unchanged-(w,h,dpi) ReallocateBuffer no-op guard assumes (bound to the
    // live DIB at the buffer's geometry and DPI). Conservative on doubt: a
    // false negative only costs one redundant SetDpi + BindDC later.
    const bool geom_matches = (width == buffer_width_ && height == buffer_height_);
    target_bound_ = geom_matches && (set_dpi ? (dpi == buffer_dpi_) : target_bound_);
}

void LayeredD2DRenderer::Present(HWND hwnd, int width, int height, BYTE alpha) {
    // P2-07: !bitmap_ fails soft on a CreateDIBSection failure (mem_dc_ alone
    // would commit a DC with no DIB selected).
    if (!hwnd || !mem_dc_ || !bitmap_) {
        return;
    }

    POINT ptSrc = { 0, 0 };
    SIZE sz = { width, height }; // physical blit size (matches the DIB)
    POINT ptDst = {};
    RECT rcWindow = {};
    ::GetWindowRect(hwnd, &rcWindow);
    ptDst.x = rcWindow.left;
    ptDst.y = rcWindow.top;

    BLENDFUNCTION blend = {};
    blend.BlendOp = AC_SRC_OVER;
    blend.BlendFlags = 0;
    blend.SourceConstantAlpha = alpha;
    blend.AlphaFormat = AC_SRC_ALPHA;

    HDC hScreenDC = ::GetDC(nullptr);
    ::UpdateLayeredWindow(
        hwnd,
        hScreenDC,
        &ptDst,
        &sz,
        mem_dc_,
        &ptSrc,
        0,
        &blend,
        ULW_ALPHA
    );
    ::ReleaseDC(nullptr, hScreenDC);
}

bool LayeredD2DRenderer::PresentAt(HWND hwnd, const POINT& pt_dst,
                                  UINT width, UINT height, BYTE alpha) {
    // P2-07 / audit §3.1: compositor-only present of the cached DIB - no
    // reallocation, no target bind, no D2D redraw. Fail-soft false when any
    // piece is missing or the requested size is not the live DIB's geometry
    // (a mismatched blit would either clip or read past the DIB rows).
    if (!hwnd || !bitmap_ || !mem_dc_) {
        return false;
    }
    if (width != static_cast<UINT>(buffer_width_) ||
        height != static_cast<UINT>(buffer_height_)) {
        return false; // bitmap_ non-null implies buffer_width_/height_ > 0
    }

    POINT ptSrc = { 0, 0 };
    SIZE sz = { static_cast<LONG>(width), static_cast<LONG>(height) };
    POINT ptDst = pt_dst; // explicit screen destination (no GetWindowRect)

    BLENDFUNCTION blend = {};
    blend.BlendOp = AC_SRC_OVER;
    blend.BlendFlags = 0;
    blend.SourceConstantAlpha = alpha;
    blend.AlphaFormat = AC_SRC_ALPHA;

    HDC hScreenDC = ::GetDC(nullptr);
    const BOOL ok = ::UpdateLayeredWindow(
        hwnd,
        hScreenDC,
        &ptDst,
        &sz,
        mem_dc_,
        &ptSrc,
        0,
        &blend,
        ULW_ALPHA
    );
    ::ReleaseDC(nullptr, hScreenDC);
    return ok != FALSE;
}

} // namespace emebalachat
