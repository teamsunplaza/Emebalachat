#pragma once

// ---------------------------------------------------------------------------
// 261227_0001 T2-1D (design-animation audit §4.3 item 2): shared typography
// helpers for the D2D surfaces.
//
//   1. ResolveUiFontFamily(size_dip): runtime probe of the Segoe UI Variable
//      optical-size families (Display / Text / Small), cached per size bucket,
//      always ending at "Segoe UI". ThemeTokens::font_ui stays L"Segoe UI":
//      that literal is frozen by tests/theme_contrast_tests.inc and
//      tests/settings_hub_layout_i18n_tests.inc, so this helper is additive.
//   2. ApplyTabularFigures(format): attaches DWRITE_FONT_FEATURE_TAG_TABULAR_
//      FIGURES (tnum) with an IDWriteTypography. See the note on the function:
//      in DWrite typography is a layout property (IDWriteTextLayout), not an
//      IDWriteTextFormat property, so the helper accepts a layout (it IS an
//      IDWriteTextFormat) and fails soft on a plain format.
//   3. CloneFormatWithLocale(base, bcp47): locale-accurate format clone for
//      CJK/RTL shaping. Forwards to the existing emebalachat::
//      CloneFormatWithLocale in src/ui/dwrite_helpers.hpp (locale is
//      creation-only in DWrite; there is no IDWriteTextFormat::SetLocaleName).
//
// Header-only, GUI-thread only (touches the shared GraphicsContext factories),
// dwrite.h only, no GDI. The DWrite factory comes from unit 1A's shared
// context (src/ui/d2d_context.hpp, ui::GraphicsContext::Get().DWrite());
// inside namespace emebalachat::ui that name resolves to
// emebalachat::ui::GraphicsContext.
// ---------------------------------------------------------------------------

#include <windows.h>
#include <dwrite.h>
#include <wrl/client.h>

#include <atomic>
#include <cstdint>
#include <type_traits>

#include "d2d_context.hpp"
#include "dwrite_helpers.hpp"

namespace emebalachat::ui {

// ---- Segoe UI Variable resolver -------------------------------------------

inline constexpr const wchar_t* kUiFontFallbackFamily = L"Segoe UI";

// Optical-size buckets: Display >= 16 DIP, Text 12..15 DIP, Small <= 11.5 DIP.
// Sizes in the (11.5, 12) gap fall into Small so every float maps to exactly
// one bucket (NaN included).
enum class UiFontBucket : int {
    kDisplay = 0,
    kText = 1,
    kSmall = 2,
};

inline constexpr int kUiFontBucketCount = 3;
inline constexpr float kUiFontDisplayMinDip = 16.0f;
inline constexpr float kUiFontTextMinDip = 12.0f;

inline constexpr const wchar_t* kUiFontVariableFamilies[kUiFontBucketCount] = {
    L"Segoe UI Variable Display",
    L"Segoe UI Variable Text",
    L"Segoe UI Variable Small",
};

constexpr UiFontBucket ClassifyUiFontSize(float size_dip) noexcept {
    if (size_dip >= kUiFontDisplayMinDip) return UiFontBucket::kDisplay;
    if (size_dip >= kUiFontTextMinDip) return UiFontBucket::kText;
    return UiFontBucket::kSmall;
}

namespace typography_detail {

// Accepts either a raw IDWriteFactory* accessor or a ComPtr<IDWriteFactory>
// accessor, so this header binds to the shared context's DWrite() return
// shape whichever form it takes.
template <typename FactoryHandle>
inline IDWriteFactory* RawDWriteFactory(FactoryHandle&& handle) noexcept {
    if constexpr (std::is_pointer_v<std::remove_cvref_t<FactoryHandle>>) {
        return handle;
    } else {
        return handle.Get();
    }
}

// Shared DWrite factory from the 1A GraphicsContext. Null until the context
// is initialized; callers fail soft on null.
inline IDWriteFactory* SharedDWriteFactory() noexcept {
    return RawDWriteFactory(ui::GraphicsContext::Get().DWrite());
}

enum class FamilyProbeStatus : int {
    kFound,
    kAbsent,
    kUnavailable,
};

// Probes the system font collection. kUnavailable means the probe could not
// run (no factory / no collection / FindFamilyName failed); kAbsent means the
// probe ran and the family is not installed.
inline FamilyProbeStatus ProbeSystemFamily(IDWriteFactory* dw,
                                           const wchar_t* family) {
    if (!dw || !family || !family[0]) return FamilyProbeStatus::kUnavailable;
    Microsoft::WRL::ComPtr<IDWriteFontCollection> fonts;
    if (FAILED(dw->GetSystemFontCollection(&fonts)) || !fonts) {
        return FamilyProbeStatus::kUnavailable;
    }
    UINT32 index = 0;
    BOOL exists = FALSE;
    if (FAILED(fonts->FindFamilyName(family, &index, &exists))) {
        return FamilyProbeStatus::kUnavailable;
    }
    return exists ? FamilyProbeStatus::kFound : FamilyProbeStatus::kAbsent;
}

// One resolved family per size bucket. Function-local static in an inline
// function: one instance across every translation unit (C++17+ inline rules).
inline std::atomic<const wchar_t*>* UiFontFamilyCache() noexcept {
    static std::atomic<const wchar_t*> cache[kUiFontBucketCount] = {
        nullptr, nullptr, nullptr};
    return cache;
}

} // namespace typography_detail

// Resolves the preferred UI family for a size in DIPs:
//   Display (>= 16)   -> "Segoe UI Variable Display" -> fallback "Segoe UI"
//   Text    (12..15)  -> "Segoe UI Variable Text"    -> fallback "Segoe UI"
//   Small   (<= 11.5) -> "Segoe UI Variable Small"   -> fallback "Segoe UI"
// The result points to static storage and is valid for the process lifetime.
// Found and absent outcomes are cached per bucket; a probe that could not run
// yet (GraphicsContext not initialized / no system collection) returns
// "Segoe UI" WITHOUT caching so a later call can still resolve the variable
// family. Never mutates ThemeTokens::font_ui.
inline const wchar_t* ResolveUiFontFamily(float size_dip) {
    using namespace typography_detail;
    const int slot = static_cast<int>(ClassifyUiFontSize(size_dip));
    std::atomic<const wchar_t*>* cache = UiFontFamilyCache();
    const wchar_t* hit = cache[slot].load(std::memory_order_acquire);
    if (hit) return hit;

    const wchar_t* const candidate = kUiFontVariableFamilies[slot];
    const FamilyProbeStatus status =
        ProbeSystemFamily(SharedDWriteFactory(), candidate);
    if (status == FamilyProbeStatus::kFound) {
        cache[slot].store(candidate, std::memory_order_release);
        return candidate;
    }
    if (status == FamilyProbeStatus::kAbsent) {
        cache[slot].store(kUiFontFallbackFamily, std::memory_order_release);
    }
    return kUiFontFallbackFamily;
}

// Test seam: clears the per-bucket cache so the next ResolveUiFontFamily call
// re-probes. Production paths never call this.
inline void ResetUiFontFamilyCacheForTest() noexcept {
    std::atomic<const wchar_t*>* cache =
        typography_detail::UiFontFamilyCache();
    for (int i = 0; i < kUiFontBucketCount; ++i) {
        cache[i].store(nullptr, std::memory_order_release);
    }
}

// ---- Tabular figures (tnum) -----------------------------------------------

// Attaches an IDWriteTypography carrying DWRITE_FONT_FEATURE_TAG_TABULAR_
// FIGURES over the full text range, so dynamic counters keep a stable width.
//
// SDK note (dwrite.h 10.0.26100 audit): IDWriteTypography is a LAYOUT
// property. IDWriteTextLayout publishes SetTypography; IDWriteTextFormat (and
// every IDWriteTextFormat1/2/3 extension) has no typography setter. The
// function therefore keeps the requested IDWriteTextFormat* parameter and
// resolves the layout backed by the same object:
//   * pass an IDWriteTextLayout* (it derives from IDWriteTextFormat, so it
//     binds here directly, typically the object CreateTextLayout produced):
//     tnum is attached and the SetTypography HRESULT is returned;
//   * pass a plain IDWriteTextFormat*: returns the QueryInterface failure
//     (E_NOINTERFACE) and changes nothing, so callers fail soft.
// Returns E_INVALIDARG for null, E_FAIL when the shared DWrite factory is not
// available yet, and the CreateTypography / AddFontFeature HRESULT on failure.
inline HRESULT ApplyTabularFigures(IDWriteTextFormat* format) {
    if (!format) return E_INVALIDARG;
    Microsoft::WRL::ComPtr<IDWriteTextLayout> layout;
    const HRESULT qhr = format->QueryInterface(IID_PPV_ARGS(&layout));
    if (FAILED(qhr) || !layout) return FAILED(qhr) ? qhr : E_NOINTERFACE;

    IDWriteFactory* dw = typography_detail::SharedDWriteFactory();
    if (!dw) return E_FAIL;

    Microsoft::WRL::ComPtr<IDWriteTypography> typography;
    HRESULT hr = dw->CreateTypography(&typography);
    if (FAILED(hr) || !typography) return FAILED(hr) ? hr : E_FAIL;

    DWRITE_FONT_FEATURE feature = {};
    feature.nameTag = DWRITE_FONT_FEATURE_TAG_TABULAR_FIGURES;
    feature.parameter = 1;
    hr = typography->AddFontFeature(feature);
    if (FAILED(hr)) return hr;

    DWRITE_TEXT_RANGE range = {};
    range.startPosition = 0;
    range.length = UINT32_MAX; // whole range: tracks text-length changes
    return layout->SetTypography(typography.Get(), range);
}

// ---- Locale-aware format clone --------------------------------------------

// Clones `base` under the BCP-47 locale tag `bcp47` (e.g. L"ko-KR", L"ar-SA",
// L"ja-JP") so DWrite font fallback resolves script-appropriate faces for
// CJK/RTL shaping. DWrite locale is creation-only on IDWriteTextFormat: the
// SDK exposes no SetLocaleName there (SetLocaleName exists only on
// IDWriteTextLayout, for per-range overrides of an existing layout), so this
// forwards to the existing emebalachat::CloneFormatWithLocale in
// dwrite_helpers.hpp (unit B-2, session 260907_0002), which recreates the
// format with the new locale and carries over family, weight, style, stretch,
// size, word wrapping, text/paragraph alignment and reading direction.
//
// Returns a new owning reference (caller Release()s; existing callers wrap it
// in ComPtr), or nullptr on failure so the caller keeps its working format.
// Typography attached via SetTypography lives on the layout and is not part of
// the clone: re-apply ApplyTabularFigures after cloning when needed.
inline IDWriteTextFormat* CloneFormatWithLocale(IDWriteTextFormat* base,
                                                const wchar_t* bcp47) {
    if (!base || !bcp47) return nullptr;
    IDWriteFactory* dw = typography_detail::SharedDWriteFactory();
    if (!dw) return nullptr;
    // Qualified: the two-argument emebalachat::ui overload above would hide
    // the three-argument emebalachat:: helper under unqualified lookup.
    return ::emebalachat::CloneFormatWithLocale(dw, base, bcp47);
}

} // namespace emebalachat::ui
