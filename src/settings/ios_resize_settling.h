// SPDX-License-Identifier: GPL-2.0-only
#pragma once

#include <chrono>
#include <cstdint>
#include <optional>
#include <string_view>

namespace rb_blitz::settings {

struct IOSResizeGPUProgress {
  uint64_t size_submission = 0;
  uint32_t width = 0;
  uint32_t height = 0;
  bool complete = false;
};

enum class IOSResizeHold { kReady, kGPU, kCadence, kThermal };

constexpr std::string_view IOSResizeHoldToken(IOSResizeHold hold) {
  switch (hold) {
    case IOSResizeHold::kReady: return "ready";
    case IOSResizeHold::kGPU: return "resize_gpu_pending";
    case IOSResizeHold::kCadence: return "resize_cadence_sampling";
    case IOSResizeHold::kThermal: return "resize_thermal_sampling";
  }
  return "unknown";
}

// One guest target installation can span several GPU submissions. Start the
// next cadence and thermal observation period at the first confirmed retirement
// of the matching backend resize.
class IOSResizeSettling {
 public:
  using Clock = std::chrono::steady_clock;

  void Commit(uint32_t width, uint32_t height, uint64_t previous_size_submission) {
    pending_ = Pending{width, height, previous_size_submission};
  }

  void ResetCadence() {
    if (pending_) pending_->observed_since.reset();
  }

  IOSResizeHold Observe(Clock::time_point now, std::optional<IOSResizeGPUProgress> gpu,
                        bool cadence_window_complete, bool thermally_limited) {
    if (!pending_) return IOSResizeHold::kReady;
    auto& pending = *pending_;
    if (!gpu || !gpu->complete || gpu->size_submission <= pending.previous_size_submission ||
        gpu->width != pending.width || gpu->height != pending.height) {
      pending.observed_since.reset();
      return IOSResizeHold::kGPU;
    }
    if (!pending.observed_since || pending.observed_size_submission != gpu->size_submission ||
        !cadence_window_complete) {
      pending.observed_since = now;
      pending.observed_size_submission = gpu->size_submission;
      return IOSResizeHold::kCadence;
    }
    // A cooler sample is a thermal response. When the device is still hot,
    // keep sampling across several frame windows before adding more resize work.
    if (thermally_limited && now - *pending.observed_since < std::chrono::seconds(10))
      return IOSResizeHold::kThermal;
    pending_.reset();
    return IOSResizeHold::kReady;
  }

 private:
  struct Pending {
    uint32_t width;
    uint32_t height;
    uint64_t previous_size_submission;
    std::optional<Clock::time_point> observed_since{};
    uint64_t observed_size_submission = 0;
  };

  std::optional<Pending> pending_;
};

}  // namespace rb_blitz::settings
