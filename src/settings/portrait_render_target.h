// SPDX-License-Identifier: GPL-2.0-only
#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include "settings/resolution_profiles.h"

namespace rb_blitz::settings {

// The active visual orientation can differ from the selected quality profile:
// pause and confirmations retain gameplay quality while using Interface layout.
inline bool CompactPortraitContext(bool game_screen, bool gameplay_profile,
                                    bool interface_portrait, bool gameplay_portrait,
                                    bool authored_interface, bool autosave_warning = false) {
  const bool portrait = game_screen ? gameplay_portrait : interface_portrait;
  // The startup warning keeps the full-width target used by the preceding
  // logos. The presenter crops it to portrait without changing its scene camera.
  return portrait && (game_screen || gameplay_profile || (authored_interface && !autosave_warning));
}

// Keep the original source's vertical coverage while allocating only the
// centered portrait crop. Resolution preferences continue to describe the
// landscape source, so their stored pixel-height and native semantics survive.
inline GuestScreenPlan CompactPortraitRenderTarget(GuestScreenPlan source, bool enabled) {
  if (!source.supported || !enabled) return source;
  const auto width = source.guest_size.width;
  const auto height = source.guest_size.height;
  if (width <= 0 || height <= 0 || width <= height) return source;
  source.guest_size.width = std::max(1, int32_t(
      (int64_t(height) * height + width / 2) / width));
  return source;
}

struct MobileWindowFrame {
  DisplayMode source_pixels;
  GuestScreenPlan target;
  uint32_t projection_source_width = 0;
};

// The existing tier keeps its vertical pixel density. Apply the drawable
// aspect before checking the target's limits, since the portrait projection's
// virtual full-width image never needs backing storage.
inline MobileWindowFrame PlanMobileWindowFrame(DisplayMode drawable, int tier, int scale,
                                                bool allow_tall_portrait = false) {
  if (drawable.width <= 0 || drawable.height <= 0 || scale < 1 || scale > 7) return {};
  const bool portrait = drawable.width < drawable.height;
  const auto pixels = DeviceRenderScalePixels(drawable, portrait, tier);
  const int height = (pixels.height + scale / 2) / scale;
  const int source_width = (pixels.width + scale / 2) / scale;
  const int width = std::max(1, int((int64_t(height) * drawable.width +
                                   drawable.height / 2) / drawable.height));
  const bool fits_landscape_limits = width <= 1920 && height <= 720;
  const bool fits_portrait_limits = allow_tall_portrait && portrait && width <= 720 && height <= 1920;
  if (height <= 0 || (!fits_landscape_limits && !fits_portrait_limits)) return {};
  return {pixels, {true, {width, height}, scale}, uint32_t(source_width)};
}

// Desktop resolution preferences select a pixel-height ceiling independently
// of the window. Portrait uses the drawable's aspect and the source camera's
// landscape projection while preserving that height and the backend multiplier.
inline MobileWindowFrame PlanDesktopWindowFrame(DisplayMode pixels, DisplayMode drawable, int scale) {
  if (pixels.width <= 0 || pixels.height <= 0 || drawable.width <= 0 ||
      drawable.height <= 0 || scale < 1 || scale > 7) return {};
  if (drawable.width >= drawable.height) {
    const auto source = ProfileGuestFrame(pixels, scale);
    return {pixels, source, uint32_t(source.guest_size.width)};
  }
  const int height = (pixels.height + scale / 2) / scale;
  const int width = std::max(1, int((int64_t(height) * drawable.width +
                                   drawable.height / 2) / drawable.height));
  const int short_side = std::min(pixels.width, pixels.height);
  const int long_side = std::max(pixels.width, pixels.height);
  const auto source_width = uint32_t((int64_t(height) * long_side + short_side / 2) / short_side);
  if (height <= 0 || height > 720 || width > 1920) return {};
  return {pixels, {true, {width, height}, scale}, source_width};
}

// The guest places its 32-bit color and depth surfaces in the same 2048-tile
// EDRAM address space. The title's 2x MSAA layout doubles the sample height.
constexpr bool GuestColorDepthPairFitsEdram(int width, int height, bool msaa) {
  return 2 * ((width + 79) / 80) * ((height * (msaa ? 2 : 1) + 15) / 16) <= 2048;
}

inline bool IOSWindowFrameFitsEdram(DisplayMode size, bool tiled, bool vertical) {
  if (size.height <= 720) return true;
  const int tile_width = tiled && !vertical ? ProfileTileExtent(size.width) : size.width;
  const int tile_height = tiled && vertical ? ProfileTileExtent(size.height) : size.height;
  return GuestColorDepthPairFitsEdram(size.width, size.height, !tiled) &&
         GuestColorDepthPairFitsEdram(tile_width, tile_height, true);
}

inline float PortraitTargetProjectionScale(uint32_t source_width, uint32_t target_width) {
  return source_width && target_width && source_width > target_width
      ? float(source_width) / target_width : 1.f;
}

// Keep the frustum consistent with a projection scale along one camera axis.
// Renormalize distance too, preserving native sphere-radius tests.
inline std::array<float, 4> ScaleCameraPlane(std::array<float, 4> plane, float scale,
                                             size_t axis) {
  if (!std::isfinite(scale) || scale <= 0.f || scale == 1.f) return plane;
  auto adjusted = plane;
  adjusted[axis] *= scale;
  const float length = std::hypot(adjusted[0], adjusted[1], adjusted[2]);
  if (!std::isfinite(length) || length <= 0.f) return plane;
  for (auto& value : adjusted) value /= length;
  return adjusted;
}

// Native output observation and pointer mapping use the same frontbuffer aspect.
inline DisplayMode PresentationPointerSource(DisplayMode rendered, DisplayMode video,
                                              bool source_aspect) {
  if (!source_aspect) return video;
  if (rendered.height <= 0) return video;
  if (rendered.width <= 0) rendered.width = int32_t(int64_t(rendered.height) * 16 / 9);
  return rendered;
}

// Full-screen cameras render the same centered crop that the presenter used
// previously. Custom texture cameras and partial viewports have independent
// projections and retain their native setup.
inline bool PortraitTargetCameraEligible(uint32_t texture, float x, float y,
                                         float width, float height) {
  return !texture && x == 0.f && y == 0.f && width == 1.f && height == 1.f;
}

}  // namespace rb_blitz::settings
