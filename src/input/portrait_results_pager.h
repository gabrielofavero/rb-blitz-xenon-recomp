// SPDX-License-Identifier: GPL-2.0-only
#pragma once

#include <algorithm>
#include <cmath>

namespace rb_blitz::input {

class PortraitResultsPager {
 public:
  static bool Horizontal(float dx, float dy, float minimum) {
    return std::abs(dx) >= minimum && std::abs(dx) >= 1.3f * std::abs(dy);
  }

  float Position(double now) const {
    if (dragging_) return dragged_;
    constexpr double duration = .24;
    const float t = float(std::clamp((now - started_) / duration, 0.0, 1.0));
    const float remaining = 1.f - t;
    return std::lerp(from_, float(accuracy_), 1.f - remaining * remaining * remaining);
  }

  void Drag(float screen_fraction, double now) {
    if (!std::isfinite(screen_fraction)) return;
    if (!dragging_) from_ = Position(now);
    dragging_ = true;
    dragged_ = std::clamp(from_ - screen_fraction, 0.f, 1.f);
  }

  void Release(float dx, float dy, double now) {
    Select(Horizontal(dx, dy, 28.f) ? dx < 0 : accuracy_, now);
  }

  void CancelDrag(double now) { Select(accuracy_, now); }

  void Select(bool accuracy, double now) {
    if (!dragging_ && accuracy_ == accuracy) return;
    from_ = Position(now);
    accuracy_ = accuracy;
    started_ = now;
    dragging_ = false;
  }

 private:
  bool accuracy_ = false, dragging_ = false;
  float from_ = 0, dragged_ = 0;
  double started_ = 0;
};

}  // namespace rb_blitz::input
