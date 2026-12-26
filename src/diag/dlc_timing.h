// SPDX-License-Identifier: GPL-2.0-only
#pragma once

#include <chrono>
#include <cstdlib>
#include <string_view>

namespace rb_blitz::diag::dlc_timing {

using Clock = std::chrono::steady_clock;

inline bool Enabled() {
  static const bool enabled = [] {
#if defined(_WIN32)
    char value[2]{};
    std::size_t length = 0;
    return getenv_s(&length, value, sizeof(value), "RBBLITZ_DLC_TIMING") == 0 &&
           length == sizeof(value) && value[0] == '1';
#else
    const char* value = std::getenv("RBBLITZ_DLC_TIMING");
    return value && std::string_view(value) == "1";
#endif
  }();
  return enabled;
}

inline double Milliseconds(Clock::duration elapsed) {
  return std::chrono::duration<double, std::milli>(elapsed).count();
}

class Timer {
 public:
  explicit Timer(Clock::duration* elapsed)
      : elapsed_(elapsed), started_(elapsed ? Clock::now() : Clock::time_point{}) {}

  ~Timer() {
    if (elapsed_) *elapsed_ += Clock::now() - started_;
  }

  Timer(const Timer&) = delete;
  Timer& operator=(const Timer&) = delete;

 private:
  Clock::duration* elapsed_;
  Clock::time_point started_;
};

}  // namespace rb_blitz::diag::dlc_timing
