// 261229 UI simplification: shared text-zoom state (see text_zoom.hpp).
// The value is seeded from config.json's `tooltip_font_scale` at startup and
// written back through config on every -/+ press, so the choice survives
// restarts. GUI-thread only.
#include "text_zoom.hpp"

#include <algorithm>

#include "../config.hpp"

namespace emebalachat {
namespace ui {

float TextZoomScale() {
    const AppConfig& cfg = GetAppConfig();
    const float s = cfg.tooltip_font_scale;
    return (std::max)(kTextZoomMin, (std::min)(kTextZoomMax, s));
}

void SetTextZoomScale(float scale) {
    AppConfig& cfg = GetAppConfig();
    cfg.tooltip_font_scale =
        (std::max)(kTextZoomMin, (std::min)(kTextZoomMax, scale));
    cfg.SaveToFile();
}

} // namespace ui
} // namespace emebalachat
