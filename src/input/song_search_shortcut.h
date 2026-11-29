// SPDX-License-Identifier: GPL-2.0-only
#pragma once

#include <rex/input_keys.h>

namespace rb_blitz::input {

class SongSearchShortcut {
 public:
  void Reset() { held_ = left_command_ = right_command_ = false; }

  // Once accepted, keep F out of the game and its text prompt through key-up.
  template <typename QueueSearch>
  bool Consume(rex::InputEvent& event, bool command_supported, QueueSearch queue_search) {
    using Type = rex::InputEvent::Type;
    if (command_supported && (event.type == Type::kKeyDown || event.type == Type::kKeyUp)) {
      if (event.key == rex::VirtualKey::kLWin) left_command_ = event.type == Type::kKeyDown;
      if (event.key == rex::VirtualKey::kRWin) right_command_ = event.type == Type::kKeyDown;
    }
    if (event.type == Type::kKeyChar) {
      if (!held_ || (event.character != 'f' && event.character != 'F' && event.character != '\x06'))
        return false;
    } else {
      if (event.key != rex::VirtualKey::kF) return false;
      if (event.type == Type::kKeyDown) {
        const auto modifiers = static_cast<unsigned>(event.modifiers);
        const auto ctrl = static_cast<unsigned>(rex::KeyModifiers::kCtrl);
        const auto alt = static_cast<unsigned>(rex::KeyModifiers::kAlt);
        const auto shift = static_cast<unsigned>(rex::KeyModifiers::kShift);
        const bool find_modifier = (modifiers & ctrl) || (left_command_ || right_command_);
        if (!held_ && !event.handled && !event.repeat && find_modifier &&
            !(modifiers & (alt | shift)))
          held_ = queue_search();
        if (!held_) return false;
      } else if (event.type == Type::kKeyUp && held_) {
        held_ = false;
      } else {
        return false;
      }
    }
    event.handled = true;
    return true;
  }

 private:
  bool held_ = false;
  bool left_command_ = false;
  bool right_command_ = false;
};

}  // namespace rb_blitz::input
