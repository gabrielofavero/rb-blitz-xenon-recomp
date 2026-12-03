// SPDX-License-Identifier: GPL-2.0-only
#pragma once

#include <cstdint>
#include <optional>
#include <string>

#include "profile/remap.h"

namespace rb_blitz::input::last_device {

// Mouse activity that selects mouse hint art. Change these independently
// without affecting mouse navigation or the bindings themselves.
inline constexpr bool kMouseButtonAndWheelSelectKeyboardLayout = true;
inline constexpr bool kMouseMotionSelectsKeyboardLayout = false;

enum class Family { kController, kKeyboard, kMouse };

struct State {
  Family family = Family::kController;
  std::string scheme = "retail";
  uint64_t revision = 0;
  // Touch shares controller hint art, but owns HUD visibility and start wording.
  bool using_touch = false;
  // Loading copy also responds to deliberate pointer motion on desktop.
  Family loading_family = Family::kController;
};

// Plain-data tracker. Times are monotonic milliseconds supplied by the caller.
// Only new physical activity changes family; held controls and focus changes do not.
class Tracker {
 public:
  explicit Tracker(bool touch_at_launch = false) { state_.using_touch = touch_at_launch; }
  State Current() const { return state_; }
  // Select touch at startup and classify subsequent mouse activity as touch.
  void SetMouseAsTouch(bool enabled);
  void SelectScheme(std::string scheme);
  void Focus(bool focused);
  bool KeyDown(uint64_t now_ms);
  bool Touch(uint64_t now_ms);
  bool MouseButton(uint64_t now_ms);
  bool MouseWheel(uint64_t now_ms);
  bool MouseMove(int x, int y, uint64_t now_ms);
  bool Pad(bool connected, const profile::remap::PadState& pad, uint64_t now_ms);
  // Commits a real opposite-family event deferred by the debounce window.
  bool Tick(uint64_t now_ms);

 private:
  bool Switch(Family family, uint64_t now_ms);
  void SwitchLoadingFamily(Family family, uint64_t now_ms);
  bool TouchSource(bool touch);
  State state_;
  bool mouse_as_touch_ = false;
  bool focused_ = false;
  bool pad_active_ = false;
  bool have_pointer_ = false;
  int pointer_x_ = 0, pointer_y_ = 0;
  int motion_ = 0;
  uint64_t last_switch_ms_ = 0;
  bool switched_ = false;
  std::optional<Family> pending_family_;
  bool have_loading_pointer_ = false;
  int loading_pointer_x_ = 0, loading_pointer_y_ = 0;
  std::optional<uint64_t> last_loading_switch_ms_;
  std::optional<Family> pending_loading_family_;
};

// Process-wide bridge. Observations publish family or touch-source changes.
State Current();
void SetMouseAsTouch(bool enabled);
void SelectScheme(std::string scheme);
void Focus(bool focused);
std::optional<State> KeyDown();
std::optional<State> Touch();
std::optional<State> MouseButton();
std::optional<State> MouseWheel();
std::optional<State> MouseMove(int x, int y);
std::optional<State> Pad(bool connected, const profile::remap::PadState& pad);
std::optional<State> Tick();

}  // namespace rb_blitz::input::last_device
