// SPDX-License-Identifier: GPL-2.0-only
#include "input/last_device.h"

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <mutex>
#include <utility>

namespace rb_blitz::input::last_device {
namespace {
constexpr uint64_t kDebounceMs = 100;
constexpr int kMouseMotionPixels = 12;
constexpr uint8_t kTriggerThreshold = 30;

uint64_t NowMs() {
  return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
      std::chrono::steady_clock::now().time_since_epoch()).count());
}

bool Active(const profile::remap::PadState& pad) {
  const int threshold = profile::remap::kStickThreshold;
  return pad.buttons || pad.left_trigger > kTriggerThreshold ||
         pad.right_trigger > kTriggerThreshold ||
         std::abs(int(pad.left_x)) > threshold ||
         std::abs(int(pad.left_y)) > threshold ||
         std::abs(int(pad.right_x)) > threshold ||
         std::abs(int(pad.right_y)) > threshold;
}

std::mutex g_mutex;
#if defined(RB_BLITZ_IOS) || defined(__ANDROID__)
Tracker g_tracker(true);
#else
Tracker g_tracker;
#endif

template <typename F>
std::optional<State> Observe(F&& observe) {
  std::lock_guard lock(g_mutex);
  if (!observe(g_tracker, NowMs())) return std::nullopt;
  return g_tracker.Current();
}
}  // namespace

void Tracker::SelectScheme(std::string scheme) {
  if (scheme.empty()) scheme = "retail";
  if (state_.scheme == scheme) return;
  state_.scheme = std::move(scheme);
  ++state_.revision;
}

void Tracker::SetMouseAsTouch(bool enabled) {
  mouse_as_touch_ = enabled;
  if (enabled) {
    TouchSource(true);
    pending_family_.reset();
    pending_loading_family_.reset();
    state_.loading_family = Family::kController;
    last_loading_switch_ms_.reset();
    if (state_.family != Family::kController) {
      state_.family = Family::kController;
      ++state_.revision;
    }
  }
}

void Tracker::Focus(bool focused) {
  focused_ = focused;
  have_pointer_ = false;
  have_loading_pointer_ = false;
  motion_ = 0;
  // A background release may never arrive. The next focused pad observation can
  // establish a fresh edge, but focus loss itself never changes the family.
  if (!focused) {
    pad_active_ = false;
    pending_family_.reset();
    pending_loading_family_.reset();
  }
}

bool Tracker::Switch(Family family, uint64_t now_ms) {
  if (state_.family == family) {
    pending_family_.reset();
    return false;
  }
  if (switched_ && now_ms >= last_switch_ms_ &&
      now_ms - last_switch_ms_ < kDebounceMs) {
    pending_family_ = family;
    return false;
  }
  pending_family_.reset();
  state_.family = family;
  ++state_.revision;
  last_switch_ms_ = now_ms;
  switched_ = true;
  motion_ = 0;
  have_pointer_ = false;
  return true;
}

bool Tracker::Tick(uint64_t now_ms) {
  if (focused_ && pending_loading_family_) SwitchLoadingFamily(*pending_loading_family_, now_ms);
  if (!pending_family_ || !focused_ || now_ms < last_switch_ms_ ||
      now_ms - last_switch_ms_ < kDebounceMs) return false;
  return Switch(*pending_family_, now_ms);
}

void Tracker::SwitchLoadingFamily(Family family, uint64_t now_ms) {
  if (family != Family::kMouse) have_loading_pointer_ = false;
  if (state_.loading_family == family) {
    pending_loading_family_.reset();
    return;
  }
  if (last_loading_switch_ms_ && now_ms >= *last_loading_switch_ms_ &&
      now_ms - *last_loading_switch_ms_ < kDebounceMs) {
    pending_loading_family_ = family;
    return;
  }
  pending_loading_family_.reset();
  state_.loading_family = family;
  last_loading_switch_ms_ = now_ms;
}

bool Tracker::TouchSource(bool touch) {
  if (state_.using_touch == touch) return false;
  state_.using_touch = touch;
  have_pointer_ = false;
  have_loading_pointer_ = false;
  motion_ = 0;
  ++state_.revision;
  return true;
}
bool Tracker::KeyDown(uint64_t now_ms) {
  if (!focused_) return false;
  SwitchLoadingFamily(Family::kKeyboard, now_ms);
  const bool source_changed = TouchSource(false);
  return Switch(Family::kKeyboard, now_ms) || source_changed;
}
bool Tracker::Touch(uint64_t now_ms) {
  if (!focused_) return false;
  SwitchLoadingFamily(Family::kController, now_ms);
  const bool source_changed = TouchSource(true);
  return Switch(Family::kController, now_ms) || source_changed;
}
bool Tracker::MouseButton(uint64_t now_ms) {
  if (mouse_as_touch_) return Touch(now_ms);
  if (!focused_) return false;
  SwitchLoadingFamily(Family::kMouse, now_ms);
  if (!kMouseButtonAndWheelSelectKeyboardLayout) return false;
  const bool source_changed = TouchSource(false);
  return Switch(Family::kMouse, now_ms) || source_changed;
}
bool Tracker::MouseWheel(uint64_t now_ms) {
  return MouseButton(now_ms);
}

bool Tracker::MouseMove(int x, int y, uint64_t now_ms) {
  if (mouse_as_touch_) return Touch(now_ms);
  if (!focused_) return false;
  // Physical mouse motion can leave touch mode without changing the ordinary
  // keyboard/controller motion policy. Touch-generated mouse events use Touch().
  if (!kMouseMotionSelectsKeyboardLayout && !state_.using_touch) {
    if (!have_loading_pointer_) {
      loading_pointer_x_ = x;
      loading_pointer_y_ = y;
      have_loading_pointer_ = true;
    } else if (std::abs(int64_t(x) - loading_pointer_x_) +
               std::abs(int64_t(y) - loading_pointer_y_) >= kMouseMotionPixels) {
      loading_pointer_x_ = x;
      loading_pointer_y_ = y;
      SwitchLoadingFamily(Family::kMouse, now_ms);
    }
    return false;
  }
  if (!have_pointer_) {
    pointer_x_ = x; pointer_y_ = y; have_pointer_ = true;
    return false;
  }
  motion_ = std::min(kMouseMotionPixels, motion_ +
      std::abs(x - pointer_x_) + std::abs(y - pointer_y_));
  pointer_x_ = x; pointer_y_ = y;
  if (motion_ < kMouseMotionPixels) return false;
  motion_ = 0;
  SwitchLoadingFamily(Family::kMouse, now_ms);
  const bool source_changed = TouchSource(false);
  return Switch(Family::kMouse, now_ms) || source_changed;
}

bool Tracker::Pad(bool connected, const profile::remap::PadState& pad, uint64_t now_ms) {
  const bool active = connected && Active(pad);
  const bool edge = active && !pad_active_;
  pad_active_ = active;
  if (!focused_ || !edge) return false;
  SwitchLoadingFamily(Family::kController, now_ms);
  const bool source_changed = TouchSource(false);
  return Switch(Family::kController, now_ms) || source_changed;
}

State Current() { std::lock_guard lock(g_mutex); return g_tracker.Current(); }
void SetMouseAsTouch(bool enabled) {
  std::lock_guard lock(g_mutex);
  g_tracker.SetMouseAsTouch(enabled);
}
void SelectScheme(std::string scheme) {
  std::lock_guard lock(g_mutex);
  g_tracker.SelectScheme(std::move(scheme));
}
void Focus(bool focused) { std::lock_guard lock(g_mutex); g_tracker.Focus(focused); }
std::optional<State> KeyDown() {
  return Observe([](Tracker& t, uint64_t now) { return t.KeyDown(now); });
}
std::optional<State> Touch() {
  return Observe([](Tracker& t, uint64_t now) { return t.Touch(now); });
}
std::optional<State> MouseButton() {
  return Observe([](Tracker& t, uint64_t now) { return t.MouseButton(now); });
}
std::optional<State> MouseWheel() {
  return Observe([](Tracker& t, uint64_t now) { return t.MouseWheel(now); });
}
std::optional<State> MouseMove(int x, int y) {
  return Observe([&](Tracker& t, uint64_t now) { return t.MouseMove(x, y, now); });
}
std::optional<State> Pad(bool connected, const profile::remap::PadState& pad) {
  return Observe([&](Tracker& t, uint64_t now) { return t.Pad(connected, pad, now); });
}
std::optional<State> Tick() {
  return Observe([](Tracker& t, uint64_t now) { return t.Tick(now); });
}
}  // namespace rb_blitz::input::last_device
