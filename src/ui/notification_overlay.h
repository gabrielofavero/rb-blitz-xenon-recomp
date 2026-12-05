// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include "ui/portrait_viewport.h"

#include <memory>

namespace rex::ui { class IDialog; class IUISystem; }
namespace rb_blitz::ui::notifications {

inline float BannerTop(float width, float height, float frame_height, float banner_height,
                       float gap, const PortraitViewport& viewport) {
  // The lower marquee rail is 16 units high and centered at Z 169.79509
  // in the shared menu background's 480-unit camera.
  constexpr float header_bottom_z = 169.79509f - 8;
  const float header_bottom = height / 2 -
      (frame_height > 0 ? frame_height : height) * header_bottom_z / 480;
  float safe_top = 0, safe_bottom = height;
  if (viewport.width > 0 && viewport.height > 0 &&
      viewport.safe_width > 0 && viewport.safe_height > 0 &&
      std::abs(viewport.width / viewport.height - width / height) <= .02f) {
    const float scale = height / viewport.height;
    safe_top = std::clamp(viewport.safe_y * scale, 0.f, height);
    safe_bottom = std::clamp((viewport.safe_y + viewport.safe_height) * scale, safe_top, height);
  }
  const float top = safe_top + gap;
  return std::clamp(header_bottom + gap, top, std::max(top, safe_bottom - banner_height - gap));
}

std::unique_ptr<rex::ui::IDialog> CreateOverlay(rex::ui::IUISystem& ui);
}
