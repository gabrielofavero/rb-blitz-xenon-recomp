// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include "ui/download_prompt.h"
#include "ui/notifications.h"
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

inline download_prompt::Bounds SnackbarArea(float width, float height, float frame_height,
                                           const PortraitViewport& viewport) {
  float left = 0, right = width, top = 0, bottom = height;
  if (viewport.width > 0 && viewport.height > 0 &&
      viewport.safe_width > 0 && viewport.safe_height > 0 &&
      std::abs(viewport.width / viewport.height - width / height) <= .02f) {
    const float sx = width / viewport.width, sy = height / viewport.height;
    left = std::clamp(viewport.safe_x * sx, 0.f, width);
    right = std::clamp((viewport.safe_x + viewport.safe_width) * sx, left, width);
    top = std::clamp(viewport.safe_y * sy, 0.f, height);
    bottom = std::clamp((viewport.safe_y + viewport.safe_height) * sy, top, height);
  }
  // Clear the portrait footer row in both the centered guest frame and
  // screens that fit their controls inside the device safe area.
  constexpr float footer_top = 178.f / 480.f;
  bottom = std::min(height / 2 + frame_height * footer_top,
                    bottom - (bottom - top) * (.5f - footer_top)) - 8;
  const float center = (left + right) / 2;
  const float half_width = std::clamp((right - left) / 2 - 12, 0.f, 280.f);
  return {center - half_width, top + 8, center + half_width, bottom};
}

enum class PointerSource { kMouse, kTouch };

class CloseButton {
 public:
  struct Target {
    uint64_t id;
    download_prompt::Bounds bounds;
  };

  bool Present(std::optional<Target> target) {
    std::lock_guard lock(mutex_);
    target_ = target;
    if (press_ && (!target_ || press_->id != target_->id)) press_->armed = false;
    return press_ && press_->armed;
  }

  bool Pointer(Queue& queue, PointerSource source, download_prompt::PointerPhase phase,
               float x, float y) {
    using download_prompt::PointerPhase;
    std::lock_guard lock(mutex_);
    const bool hit = target_ && target_->bounds.Contains(x, y);
    if (phase == PointerPhase::kDown) {
      if (press_ || !hit) return false;
      press_ = Press{source, target_->id, true};
      return true;
    }
    if (!press_ || press_->source != source) return false;
    press_->armed &= hit;
    if (phase == PointerPhase::kUp || phase == PointerPhase::kCancel) {
      if (phase == PointerPhase::kUp && press_->armed) queue.Close(press_->id);
      press_.reset();
    }
    return true;
  }

 private:
  struct Press { PointerSource source; uint64_t id; bool armed; };
  std::mutex mutex_;
  std::optional<Target> target_;
  std::optional<Press> press_;
};

bool RouteClosePointer(PointerSource source, download_prompt::PointerPhase phase, float x, float y);
std::unique_ptr<rex::ui::IDialog> CreateOverlay(rex::ui::IUISystem& ui);
}
