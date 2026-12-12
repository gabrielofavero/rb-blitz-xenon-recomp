// SPDX-License-Identifier: GPL-2.0-only
#pragma once

namespace rb_blitz::ui {

struct TutorialDialogLayout {
  float width;
  static constexpr float height = 260;
  static constexpr float inset = 16;
  static constexpr float action_height = 68;
  static constexpr float action_z = -80;
  static constexpr float body_top = height / 2 - inset;
  static constexpr float body_bottom = action_z + action_height / 2 + 12;
  float TextWidth() const { return width - 2 * inset; }
};

inline constexpr TutorialDialogLayout kPortraitTutorialDialog{208};
inline constexpr TutorialDialogLayout kLandscapeTutorialDialog{352};
inline constexpr float kTutorialShadeOpacity = .56f;

}  // namespace rb_blitz::ui
