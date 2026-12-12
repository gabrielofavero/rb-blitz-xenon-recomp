// SPDX-License-Identifier: GPL-2.0-only
#pragma once

#include <string>
#include <string_view>

#include "input/touch_gestures.h"
#include "localization/format.h"

namespace rb_blitz::input {

inline std::string TouchTutorialText(std::string_view token, bool inverted,
                                     touch::MotionMode motion) {
  using localization::Text;
  if (token == "tutorial1_lesson1_goal") return std::string(Text("recomp.tutorial.notes"));
  if (token == "tutorial1_lesson1_goal_retry") return std::string(Text("recomp.tutorial.notes_retry"));
  if (token == "tutorial1_lesson2_goal" || token == "tutorial1_lesson2_goal_retry") {
    const auto left = Text("recomp.tutorial.swipe_left");
    const auto right = Text("recomp.tutorial.swipe_right");
    return localization::Format(token == "tutorial1_lesson2_goal" ?
        "recomp.tutorial.switch" : "recomp.tutorial.switch_retry",
        inverted ? left : right, inverted ? right : left);
  }
  if (token == "tutorial2_lesson2_goal" || token == "tutorial2_lesson2_goal_retry") {
    std::string text(token == "tutorial2_lesson2_goal" ?
        Text("recomp.tutorial.deploy") : Text("recomp.tutorial.deploy_retry"));
    if (motion == touch::MotionMode::kTilt) text.append(" ").append(Text("recomp.tutorial.tilt"));
    if (motion == touch::MotionMode::kShake) text.append(" ").append(Text("recomp.tutorial.shake"));
    return text;
  }
  return {};
}

}  // namespace rb_blitz::input
