// SPDX-License-Identifier: GPL-2.0-only
#pragma once

#include <cstdint>
#include <mutex>

namespace rb_blitz::platform {

enum class MobileOrientation { kUnknown, kPortrait, kLandscapeLeft, kLandscapeRight };

struct MobileWindowSample {
  uintptr_t window = 0;
  uint64_t surface = 0;
  int logical_width = 0, logical_height = 0;
  int drawable_width = 0, drawable_height = 0;
  int safe_x = 0, safe_y = 0, safe_width = 0, safe_height = 0;
  MobileOrientation orientation = MobileOrientation::kUnknown;
  bool active = false;
  bool transitioning = false;

  bool operator==(const MobileWindowSample&) const = default;
  bool IsPortrait() const { return drawable_width < drawable_height; }
};

struct MobileWindowGeometry : MobileWindowSample {
  uint64_t version = 0;
};

class MobileWindowGeometryState {
 public:
  MobileWindowGeometry Publish(MobileWindowSample sample) {
    std::lock_guard lock(mutex_);
    if (!sample.window || !sample.surface || sample.surface < minimum_surface_ ||
        sample.surface < latest_.surface) return Observable();
    // A live surface can report new bounds before its orientation or drawable
    // catches up. Hold rendering and input without superseding the last version.
    transitioning_ = sample.active && sample.transitioning && latest_.active &&
                     sample.window == latest_.window && sample.surface == latest_.surface;
    if (transitioning_) return Observable();
    if (!sample.active || sample.transitioning || sample.logical_width <= 0 || sample.logical_height <= 0 ||
        sample.drawable_width <= 0 || sample.drawable_height <= 0 ||
        sample.orientation == MobileOrientation::kUnknown) {
      // Store the lifetime watermark independently of the last usable dimensions.
      minimum_surface_ = sample.surface > minimum_surface_ ? sample.surface : minimum_surface_;
      latest_.active = false;
      return latest_;
    }
    if (sample != static_cast<const MobileWindowSample&>(latest_))
      latest_ = {sample, ++version_};
    return latest_;
  }

  void BeginTitle() {
    std::lock_guard lock(mutex_);
    presented_ = {};
    if (latest_.version) latest_.version = ++version_;
  }

  void Suspend() {
    std::lock_guard lock(mutex_);
    transitioning_ = false;
    latest_.active = false;
  }

  MobileWindowGeometry Latest() const {
    std::lock_guard lock(mutex_);
    return Observable();
  }

  MobileWindowGeometry Presented() const {
    std::lock_guard lock(mutex_);
    return presented_;
  }

  bool ConfirmPresentation(uint64_t version) {
    std::lock_guard lock(mutex_);
    if (!version || !latest_.active || transitioning_ || version != latest_.version ||
        version == presented_.version)
      return false;
    presented_ = latest_;
    return true;
  }

 private:
  MobileWindowGeometry Observable() const {
    auto result = latest_;
    if (transitioning_) result.active = false;
    return result;
  }

  mutable std::mutex mutex_;
  MobileWindowGeometry latest_, presented_;
  uint64_t minimum_surface_ = 0;
  uint64_t version_ = 0;
  bool transitioning_ = false;
};

inline MobileWindowGeometryState g_mobile_window_geometry;

inline MobileWindowGeometry CurrentMobileWindowGeometry() {
  return g_mobile_window_geometry.Latest();
}

inline MobileWindowGeometry CurrentPresentedMobileGeometry() {
  return g_mobile_window_geometry.Presented();
}

}  // namespace rb_blitz::platform
