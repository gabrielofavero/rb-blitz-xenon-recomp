// SPDX-License-Identifier: GPL-2.0-only
#pragma once

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <mutex>
#include <optional>

namespace rb_blitz::ui::download_prompt {

using Clock = std::chrono::steady_clock;
inline constexpr auto kHoldTime = std::chrono::seconds(3);
enum class PointerPhase { kDown, kMove, kUp, kCancel };

struct Bounds {
  float left, top, right, bottom;
  bool Contains(float x, float y) const {
    return x >= left && x <= right && y >= top && y <= bottom;
  }
};

// Shared by the guest's input/poll thread and the window's notification renderer.
class Hold {
 public:
  void Context(uint32_t screen, bool ready) {
    std::lock_guard lock(mutex_);
    if (screen_ != screen || !ready) {
      gesture_.reset();
      requested_ = false;
      target_.reset();
      visible_ = false;
    }
    screen_ = screen;
    ready_ = ready;
  }

  void Visible(std::optional<Bounds> bounds) {
    std::lock_guard lock(mutex_);
    visible_ = ready_ && bounds.has_value();
    target_ = visible_ ? bounds : std::nullopt;
    if (!visible_) gesture_.reset();
  }

  bool Start(bool held, bool allowed, Clock::time_point now = Clock::now()) {
    std::lock_guard lock(mutex_);
    const bool pressed = held && !start_down_;
    start_down_ = held;
    if (!allowed) {
      if (gesture_ && !gesture_->pointer) gesture_.reset();
      if (!held) start_captured_ = false;
      return held && !start_captured_;
    }
    if (pressed && visible_ && !gesture_) {
      gesture_ = Gesture{now, false};
      start_captured_ = true;
    }
    if (!start_captured_) return held;
    Advance(now);
    if (held) {
      return false;
    }
    start_captured_ = false;
    const bool short_press = gesture_ && !gesture_->pointer && ready_ && visible_;
    if (gesture_ && !gesture_->pointer) gesture_.reset();
    return short_press;
  }

  bool Pointer(PointerPhase phase, float x, float y, Clock::time_point now = Clock::now()) {
    std::lock_guard lock(mutex_);
    if (phase == PointerPhase::kDown) {
      if (!visible_ || !target_ || !target_->Contains(x, y) || gesture_) return false;
      pointer_captured_ = true;
      gesture_ = Gesture{now, true};
      return true;
    }
    if (!pointer_captured_) return false;
    if (phase != PointerPhase::kMove || !target_ || !target_->Contains(x, y)) {
      if (gesture_ && gesture_->pointer) gesture_.reset();
    }
    if (phase == PointerPhase::kCancel || phase == PointerPhase::kUp) pointer_captured_ = false;
    return true;
  }

  std::optional<float> Progress(Clock::time_point now = Clock::now()) {
    std::lock_guard lock(mutex_);
    if (!gesture_) return {};
    const auto elapsed = now - gesture_->since;
    Advance(now);
    return std::clamp(std::chrono::duration<float>(elapsed).count() / kHoldTime.count(), 0.f, 1.f);
  }

  bool TakeRequest() {
    std::lock_guard lock(mutex_);
    if (!requested_ || !ready_) return false;
    requested_ = false;
    return true;
  }

  bool Ready() {
    std::lock_guard lock(mutex_);
    return ready_;
  }

 private:
  struct Gesture {
    Clock::time_point since;
    bool pointer;
  };

  void Advance(Clock::time_point now) {
    if (gesture_ && now - gesture_->since >= kHoldTime) {
      requested_ = true;
      gesture_.reset();
    }
  }

  std::mutex mutex_;
  uint32_t screen_ = 0;
  bool ready_ = false, visible_ = false, requested_ = false;
  bool start_down_ = false, start_captured_ = false, pointer_captured_ = false;
  std::optional<Bounds> target_;
  std::optional<Gesture> gesture_;
};

inline Hold& RefreshHold() {
  static Hold hold;
  return hold;
}

enum class View { kUnsafe, kShellTransition, kSafe };
// Unsafe by default while startup, suspend, or a guest screen transition is in progress.
void Observe(uint32_t screen, View view, bool hold_available);
void SetForeground(bool foreground);

}  // namespace rb_blitz::ui::download_prompt
