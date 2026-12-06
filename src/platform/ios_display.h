// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include <utility>

namespace rb_blitz::platform {
struct MobileWindowSample;

// UIKit is available before SDL's video subsystem and display enumeration.
std::pair<int, int> IOSNativeDisplaySize();
void CompleteIOSWindowSample(MobileWindowSample& sample, void* native_window);  // UI thread only.

class IOSRefreshRateHint {
 public:
  IOSRefreshRateHint() = default;
  ~IOSRefreshRateHint();
  IOSRefreshRateHint(const IOSRefreshRateHint&) = delete;
  IOSRefreshRateHint& operator=(const IOSRefreshRateHint&) = delete;

  void Update(void* native_window, int fps_limit);  // UI thread only.

 private:
  void* display_link_ = nullptr;
  const void* screen_ = nullptr;
  int preferred_ = -1;
};
}
