// SPDX-License-Identifier: GPL-2.0-only
#include <array>
#include <cstdlib>
#include <iostream>

#include "input/tutorial_text.h"
#include "loading/loading_text.h"
#include "loading/overdrive_icon.h"
#include "localization/catalog.h"

namespace {

using namespace rb_blitz::loading::text;

void Check(bool passed, std::string_view description) {
  if (passed) return;
  std::cerr << description << '\n';
  std::exit(1);
}

std::string FieldValue(Field field) {
  switch (field) {
    case Field::kGameplayPowerup:
      return "<alt1>X</alt1>";
    case Field::kTouchOverdrive:
      return "<alt1>Overdrive</alt1>";
    case Field::kInterfaceConfirm:
      return "<alt1>A</alt1>";
    case Field::kCurrent:
      return "3";
    case Field::kTotal:
      return "10";
    default:
      return {};
  }
}

}  // namespace

int main() {
  using rb_blitz::loading::OverdriveIconIndex;
  using rb_blitz::loading::kOverdriveIcons;
  const auto bandmate = OverdriveIconIndex("autoplay");
  const auto multiplier = OverdriveIconIndex("overdrive");
  Check(bandmate && multiplier && kOverdriveIcons[*bandmate].glyph != kOverdriveIcons[*multiplier].glyph,
        "Bandmate and 2X use their own Overdrive glyphs");
  Check(!OverdriveIconIndex("none") && !OverdriveIconIndex("mine") && !OverdriveIconIndex(""),
        "Empty and passive Power-ups have no Overdrive glyph");
  constexpr std::string_view original = "Native message";
  constexpr std::string_view catalog = "recomp.loading.tip_03";
  for (const auto& entry : kTokenOverrides) {
    Check(CatalogForToken(entry.token) == entry.catalog,
          "A selected token resolves its catalog mapping");
  }
  Check(CatalogForToken("unknown_token").empty(), "Unselected token has no catalog mapping");
  constexpr std::array modes{Mode::kDefault, Mode::kController, Mode::kKeyboard,
                             Mode::kMouse, Mode::kTouch};
  for (const auto locale : rb_blitz::localization::kLocales) {
    for (const auto mode : modes) {
      const auto resolved = Resolve(locale, catalog, mode, original, FieldValue);
      const bool has_icon = mode != Mode::kDefault && mode != Mode::kTouch;
      Check(resolved != original && resolved.contains("<alt1>X</alt1>") == has_icon,
            "Each locale resolves default and four device variants");
      if (mode != Mode::kDefault) {
        Check(resolved != Resolve(locale, catalog, Mode::kDefault, original, FieldValue),
              "Device copy differs from its localized default");
      }
    }
    const auto tutorial = CatalogForToken(kTutorialTipToken);
    Check(Resolve(locale, tutorial, Mode::kController, original, FieldValue) == original,
          "The tutorial keeps its native text on physical input");
    const auto normal = Resolve(locale, tutorial, TouchMode(kTutorialTipToken, false, "none"),
                                original, FieldValue);
    const auto inverted = Resolve(locale, tutorial, TouchMode(kTutorialTipToken, true, "none"),
                                  original, FieldValue);
    Check(normal != original && inverted != original && normal != inverted,
          "Both swipe directions have separate localized instructions");
    const auto tap = Resolve(locale, catalog, TouchMode(kPowerupTipToken, false, "none"),
                             original, FieldValue);
    const auto tilt = Resolve(locale, catalog, TouchMode(kPowerupTipToken, false, "tilt"),
                              original, FieldValue);
    const auto shake = Resolve(locale, catalog, TouchMode(kPowerupTipToken, false, "shake"),
                               original, FieldValue);
    Check(tap.contains("<alt1>Overdrive</alt1>") && tilt.contains("<alt1>Overdrive</alt1>") &&
              shake.contains("<alt1>Overdrive</alt1>") && tap != tilt && tap != shake && tilt != shake,
          "Tap, tilt and shake instructions use the same inline Overdrive art");
  }

  using rb_blitz::input::TouchTutorialText;
  using rb_blitz::input::touch::MotionMode;
  for (const auto locale : rb_blitz::localization::kLocales) {
    rb_blitz::localization::SetActiveLocale(locale);
    for (const auto token : {"tutorial1_lesson1_goal", "tutorial1_lesson1_goal_retry",
                             "tutorial1_lesson2_goal", "tutorial1_lesson2_goal_retry",
                             "tutorial2_lesson2_goal", "tutorial2_lesson2_goal_retry"}) {
      const auto lesson = TouchTutorialText(token, false, MotionMode::kNone);
      Check(!lesson.empty() && !lesson.contains('{') && !lesson.contains("<alt"),
            "Every input-specific lesson and retry has localized touch instructions");
    }
    for (const auto token : {"tutorial1_lesson2_goal", "tutorial1_lesson2_goal_retry"}) {
      const auto left = rb_blitz::localization::Text("recomp.tutorial.swipe_left");
      const auto right = rb_blitz::localization::Text("recomp.tutorial.swipe_right");
      const auto normal = TouchTutorialText(token, false, MotionMode::kNone);
      const auto inverted = TouchTutorialText(token, true, MotionMode::kNone);
      Check(normal.find(right) < normal.rfind(left) && inverted.find(left) < inverted.rfind(right),
            "The first swipe moves right and the second moves left in either swipe mode");
    }
    for (const auto token : {"tutorial2_lesson2_goal", "tutorial2_lesson2_goal_retry"}) {
      const auto tap = TouchTutorialText(token, false, MotionMode::kNone);
      const auto tilt = TouchTutorialText(token, false, MotionMode::kTilt);
      const auto shake = TouchTutorialText(token, false, MotionMode::kShake);
      Check(tilt.starts_with(tap) && shake.starts_with(tap) && tilt != tap && shake != tap &&
                tilt != shake, "Motion instructions retain the tap action for both deployment lessons");
    }
  }
  Check(TouchTutorialText("tutorial1_lesson4_checkpoint", false, MotionMode::kNone).empty(),
        "Lessons that describe the rules keep the native wording");

  Check(Resolve("deu", catalog, Mode::kMouse, original, {}) ==
            Template("deu", catalog, Mode::kDefault),
        "An unavailable glyph falls back to the same language's default");
  Check(Resolve("zzz", catalog, Mode::kController, original, FieldValue) == original,
        "An unsupported locale falls back to native text");
  Check(Resolve("eng", CatalogForToken("unknown_token"), Mode::kController, original, FieldValue) ==
            original,
        "A token outside the mapping falls back to native text");
  Check(Template("mex", catalog, Mode::kKeyboard) == Template("esl", catalog, Mode::kKeyboard),
        "Title locale alias uses the matching Spanish catalog");
  Check(Render("{current}/{total}  {input_interface_confirm}  {input_gameplay_powerup}",
               FieldValue) == "3/10  <alt1>A</alt1>  <alt1>X</alt1>",
        "Several action images and progress values render in one sentence");
  Check(!Render("{input_invalid}", FieldValue), "Unknown fields are rejected");
  Check(!Render("{current:03}", FieldValue), "Guest templates use typed fields");
  Check(!Render("<alt1>A</alt1>", FieldValue), "Catalog templates cannot inject guest markup");
  return 0;
}
