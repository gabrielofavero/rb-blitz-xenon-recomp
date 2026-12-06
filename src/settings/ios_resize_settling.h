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
  uint64_t geometry_version = 0;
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

// One guest target installation can span several GPU submissions. Normal
// cadence can resume at retirement. Critical thermal recovery starts its own
// observation period at that point.
class IOSResizeSettling {
 public:
  using Clock = std::chrono::steady_clock;

  void Commit(uint32_t width, uint32_t height, uint64_t previous_size_submission,
              uint64_t geometry_version = 0) {
    pending_ = Pending{width, height, previous_size_submission, geometry_version};
  }

  void Retag(uint32_t width, uint32_t height, uint64_t geometry_version) {
    if (!pending_ || pending_->width != width || pending_->height != height ||
        geometry_version <= pending_->geometry_version) return;
    // The mailbox keeps the first submission for the newest geometry tag.
    // An inset-only change can replace the receipt before we sample it.
    pending_->geometry_version = geometry_version;
    ResetCadence();
  }

  void ResetCadence() {
    if (pending_) pending_->observed_since.reset();
  }

  IOSResizeHold Observe(Clock::time_point now, std::optional<IOSResizeGPUProgress> gpu,
                        bool cadence_window_complete, bool thermal_critical) {
    if (!pending_) return IOSResizeHold::kReady;
    auto& pending = *pending_;
    if (!gpu || !gpu->complete || gpu->size_submission <= pending.previous_size_submission ||
        gpu->width != pending.width || gpu->height != pending.height ||
        (pending.geometry_version && gpu->geometry_version != pending.geometry_version)) {
      pending.observed_since.reset();
      return IOSResizeHold::kGPU;
    }
    if (!thermal_critical) {
      pending_.reset();
      return IOSResizeHold::kReady;
    }
    if (!pending.observed_since || pending.observed_size_submission != gpu->size_submission ||
        !cadence_window_complete) {
      pending.observed_since = now;
      pending.observed_size_submission = gpu->size_submission;
      return IOSResizeHold::kCadence;
    }
    if (now - *pending.observed_since < std::chrono::seconds(10))
      return IOSResizeHold::kThermal;
    pending_.reset();
    return IOSResizeHold::kReady;
  }

 private:
  struct Pending {
    uint32_t width;
    uint32_t height;
    uint64_t previous_size_submission;
    uint64_t geometry_version;
    std::optional<Clock::time_point> observed_since{};
    uint64_t observed_size_submission = 0;
  };

  std::optional<Pending> pending_;
};

}  // namespace rb_blitz::settings
