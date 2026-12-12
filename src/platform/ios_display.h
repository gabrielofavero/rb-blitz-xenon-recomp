// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include <utility>

namespace rb_blitz::platform {
struct MobileWindowSample;

// UIKit is available before SDL's video subsystem and display enumeration.
std::pair<int, int> IOSNativeDisplaySize();
enum class IOSWindowSampleSource { kObserve, kRepair, kTextInput };
// UI thread only. Returns true for displaced Metal geometry that can be repaired.
// kRepair also restores the frame, outside the paint and UIKit layout callbacks.
bool CompleteIOSWindowSample(MobileWindowSample& sample, void* native_window,
                             IOSWindowSampleSource source = IOSWindowSampleSource::kObserve);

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
