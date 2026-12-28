// Copyright 2026. Released under the BSD license - see LICENSE.
#pragma once
#include <algorithm>
#include <cmath>
#include <limits>
#include <rex/types.h>
namespace rex::ui::detail {
struct WindowCoordinates { int width; int height; };
// WindowConfig uses backing pixels. Only Cocoa's desktop API consumes points.
inline WindowCoordinates ResolveWindowCoordinates(u32 width, u32 height,
                                                   bool uses_points, float pixel_density) {
  const double scale = uses_points && std::isfinite(pixel_density) && pixel_density > 0
      ? static_cast<double>(pixel_density) : 1.0;
  const auto dimension = [scale](u32 pixels) {
    return static_cast<int>(std::llround(std::clamp(static_cast<double>(pixels) / scale,
        1.0, static_cast<double>((std::numeric_limits<int>::max)()))));
  };
  return {dimension(width), dimension(height)};
}
}  // namespace rex::ui::detail
