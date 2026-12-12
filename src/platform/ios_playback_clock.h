// SPDX-License-Identifier: GPL-2.0-only
#pragma once

#include <chrono>

namespace rb_blitz::platform {

// The music watchdog measures time available to the audio pipeline. UIKit
// inactivity and an audio session interruption can overlap.
class IOSPlaybackClock {
 public:
  using Clock = std::chrono::steady_clock;

  void SetApplicationActive(bool active, Clock::time_point now) {
    if (app_active_ == active) return;
    const bool was_running = Running();
    app_active_ = active;
    // CoreAudio retries the interrupted device on activation even when iOS
    // omits the interruption-ended notification.
    if (active) audio_interrupted_ = false;
    Update(was_running, now);
  }

  void SetAudioInterrupted(bool interrupted, Clock::time_point now) {
    const bool was_running = Running();
    audio_interrupted_ = interrupted;
    Update(was_running, now);
  }

  Clock::time_point Now(Clock::time_point now) const {
    return (Running() ? now : paused_at_) - paused_duration_;
  }

 private:
  bool Running() const { return app_active_ && !audio_interrupted_; }

  void Update(bool was_running, Clock::time_point now) {
    if (was_running && !Running()) paused_at_ = now;
    if (!was_running && Running()) paused_duration_ += now - paused_at_;
  }

  bool app_active_ = true;
  bool audio_interrupted_ = false;
  Clock::time_point paused_at_{};
  Clock::duration paused_duration_{};
};

}  // namespace rb_blitz::platform
