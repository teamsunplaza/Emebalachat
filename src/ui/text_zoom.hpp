// 261229 UI simplification: one shared text-zoom scale for the translation
// tooltip and the Explain popover (CEO request: -/+ buttons for low-vision
// users). The scale is persisted in config.json as `tooltip_font_scale`
// (default 1.0, clamped to [kMin, kMax]). GUI-thread only.
#pragma once

namespace emebalachat {
namespace ui {

inline constexpr float kTextZoomMin = 0.7f;
inline constexpr float kTextZoomMax = 1.8f;
inline constexpr float kTextZoomStep = 0.15f;  // one -/+ press
inline constexpr float kTextZoomDefault = 1.0f;

float TextZoomScale();
void SetTextZoomScale(float scale);  // clamps to [kTextZoomMin, kTextZoomMax]

} // namespace ui
} // namespace emebalachat
