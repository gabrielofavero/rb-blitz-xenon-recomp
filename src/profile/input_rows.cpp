// SPDX-License-Identifier: GPL-2.0-only
//
// The `input.*` token grammar. See src/profile/input_rows.h for what a row is.

#include "profile/input_rows.h"

#include "localization/catalog.h"

#include <map>
#include "profile/music_bindings.h"

namespace rb_blitz::profile {
namespace {

constexpr std::string_view kPrefix = "input.";
constexpr std::string_view kGeneralPrefix = "input.general.";
constexpr std::string_view kControllerPrefix = "input.controller.";
constexpr std::string_view kKeyboardMousePrefix = "input.keyboard_mouse.";

std::string Join(std::string_view prefix, std::string_view name) {
  std::string out(prefix);
  out += name;
  return out;
}

// Case-folded copy for the display-name tables: a profile written by hand may spell a key in any
// case, and the row must read the same either way.
std::string LowerAscii(std::string_view text) {
  std::string out;
  out.reserve(text.size());
  for (const char c : text) {
    out.push_back(c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c);
  }
  return out;
}

// The pad controls and stick directions as a row draws them. One line, so the short spellings a
// pad itself prints win over the settings label's prose ("LB", "L3", "D-pad Right").
std::string PadDisplayName(std::string_view name) {
  static const std::map<std::string_view, std::string_view, std::less<>> kNames = {
      {"a", "A"},
      {"b", "B"},
      {"x", "X"},
      {"y", "Y"},
      {"left_shoulder", "LB"},
      {"right_shoulder", "RB"},
      {"left_trigger", "LT"},
      {"right_trigger", "RT"},
      {"back", "Back"},
      {"start", "Start"},
      {"left_thumb", "L3"},
      {"right_thumb", "R3"},
      {"dpad_up", "recomp.input.pad.dpad_up"},
      {"dpad_down", "recomp.input.pad.dpad_down"},
      {"dpad_left", "recomp.input.pad.dpad_left"},
      {"dpad_right", "recomp.input.pad.dpad_right"},
      {"lstick_up", "recomp.input.pad.lstick_up"},
      {"lstick_down", "recomp.input.pad.lstick_down"},
      {"lstick_left", "recomp.input.pad.lstick_left"},
      {"lstick_right", "recomp.input.pad.lstick_right"},
      {"rstick_up", "recomp.input.pad.rstick_up"},
      {"rstick_down", "recomp.input.pad.rstick_down"},
      {"rstick_left", "recomp.input.pad.rstick_left"},
      {"rstick_right", "recomp.input.pad.rstick_right"},
  };
  const auto found = kNames.find(name);
  if (found == kNames.end()) return std::string(name);
  const auto label = found->second;
  return std::string(label.starts_with("recomp.") ? localization::Text(label) : label);
}

// The keys a row shows with their own word: SDL's scancode names are already readable ("F1",
// "Semicolon"), but the names that collide with a direction or a menu action read better spelled
// out ("Right" -> "Arrow Right", "Return" -> "Enter").
std::string KeyDisplayName(std::string_view name) {
  static const std::map<std::string_view, std::string_view, std::less<>> kNames = {
      {"return", "recomp.input.key.return"},      {"enter", "recomp.input.key.return"},       {"escape", "recomp.input.key.escape"},
      {"backspace", "recomp.input.key.backspace"}, {"space", "recomp.input.key.space"},     {"tab", "recomp.input.key.tab"},
      {"delete", "recomp.input.key.delete"},     {"insert", "recomp.input.key.insert"},     {"home", "recomp.input.key.home"},
      {"end", "recomp.input.key.end"},           {"pageup", "recomp.input.key.pageup"},    {"pagedown", "recomp.input.key.pagedown"},
      {"up", "recomp.input.key.up"},       {"down", "recomp.input.key.down"},   {"left", "recomp.input.key.left"},
      {"right", "recomp.input.key.right"}, {"left shift", "recomp.input.key.left_shift"}, {"right shift", "recomp.input.key.right_shift"},
      {"left ctrl", "recomp.input.key.left_ctrl"},  {"right ctrl", "recomp.input.key.right_ctrl"}, {"left alt", "recomp.input.key.left_alt"},
      {"right alt", "recomp.input.key.right_alt"},
      {"mediatracknext", "recomp.input.key.mediatracknext"}, {"mediatrackprevious", "recomp.input.key.mediatrackprevious"},
      {"mediaplaypause", "recomp.input.key.mediaplaypause"},
  };
  const std::string lower = LowerAscii(name);
  if (const auto found = kNames.find(lower); found != kNames.end()) {
    return std::string(localization::Text(found->second));
  }
  // A letter or digit key: one upper-case character reads better in a row.
  if (name.size() == 1 && name[0] >= 'a' && name[0] <= 'z') {
    return std::string(1, static_cast<char>(name[0] - 'a' + 'A'));
  }
  return std::string(name);
}

std::string MouseDisplayName(std::string_view name) {
  if (name == "left") return std::string(localization::Text("recomp.input.mouse.left"));
  if (name == "right") return std::string(localization::Text("recomp.input.mouse.right"));
  if (name == "middle") return std::string(localization::Text("recomp.input.mouse.middle"));
  if (name == "x1") return std::string(localization::Text("recomp.input.mouse.x1"));
  if (name == "x2") return std::string(localization::Text("recomp.input.mouse.x2"));
  if (name == remap::kMouseWheelUp) return std::string(localization::Text("recomp.input.mouse.wheel_up"));
  if (name == remap::kMouseWheelDown) return std::string(localization::Text("recomp.input.mouse.wheel_down"));
  return std::string(name);
}

}  // namespace

bool IsInputToken(const std::string_view token) {
  return token.starts_with(kPrefix);
}

InputRowToken ParseInputRowToken(const std::string_view token) {
  InputRowToken out;
  if (token == "input.reset.music") return {InputRowKind::kResetMusic, {}};
  if (token.starts_with("input.music.")) {
    const auto name = token.substr(12);
    if (music::ActionIndex(name)) return {InputRowKind::kMusicBinding, std::string(name)};
    return {};
  }
  if (token == "input.keyboard_support") {
    out.kind = InputRowKind::kKeyboardSupport;
    return out;
  }
  if (token == "input.mouse_support") {
    out.kind = InputRowKind::kMouseSupport;
    return out;
  }
  if (token == "input.reset.general") {
    out.kind = InputRowKind::kResetGeneral;
    return out;
  }
  if (token == "input.reset.controller") {
    out.kind = InputRowKind::kResetController;
    return out;
  }
  if (token == "input.reset.keyboard_mouse") {
    out.kind = InputRowKind::kResetKeyboardMouse;
    return out;
  }
  if (token.starts_with(kGeneralPrefix)) {
    const std::string_view name = token.substr(kGeneralPrefix.size());
    if (const auto target = remap::ParseTarget(name); target.has_value()) {
      out.kind = InputRowKind::kGeneralBinding;
      out.name = std::string(name);
    }
    return out;
  }
  if (token.starts_with(kControllerPrefix)) {
    const std::string_view name = token.substr(kControllerPrefix.size());
    if (const auto action = gameplay_remap::ParseAction(name); action.has_value()) {
      out.kind = InputRowKind::kControllerBinding;
      out.name = std::string(name);
    }
    return out;
  }
  if (token.starts_with(kKeyboardMousePrefix)) {
    const std::string_view name = token.substr(kKeyboardMousePrefix.size());
    if (const auto action = gameplay_remap::ParseAction(name); action.has_value()) {
      out.kind = InputRowKind::kKeyboardMouseBinding;
      out.name = std::string(name);
    }
    return out;
  }
  return out;
}

std::string_view InputSwitchToken(const InputRowKind kind) {
  switch (kind) {
    case InputRowKind::kKeyboardSupport: return "input.keyboard_support";
    case InputRowKind::kMouseSupport: return "input.mouse_support";
    default: return {};
  }
}

std::string GeneralBindingToken(const remap::Target target) {
  return Join(kGeneralPrefix, remap::TargetName(target));
}

std::string GameplayBindingToken(const gameplay_remap::TableKind kind,
                                 const gameplay_remap::Action action) {
  return Join(kind == gameplay_remap::TableKind::kController ? kControllerPrefix
                                                             : kKeyboardMousePrefix,
              gameplay_remap::ActionName(action));
}

std::string ResetAllToken(const InputRowKind kind) {
  switch (kind) {
    case InputRowKind::kResetGeneral: return "input.reset.general";
    case InputRowKind::kResetController: return "input.reset.controller";
    case InputRowKind::kResetKeyboardMouse: return "input.reset.keyboard_mouse";
    default: return {};
  }
}

std::optional<gameplay_remap::TableKind> BindingTable(const InputRowKind kind) {
  switch (kind) {
    case InputRowKind::kControllerBinding: return gameplay_remap::TableKind::kController;
    case InputRowKind::kKeyboardMouseBinding:
      return gameplay_remap::TableKind::kKeyboardMouse;
    default: return std::nullopt;
  }
}

std::string InputRowSymbol(const std::string_view token) {
  // The canonical symbol drops the wire namespace (`input.`), so `input.general.a` becomes
  // `settings_bind_general_a` - the key the locale and the caption event use.
  std::string_view name = token;
  if (name.starts_with(kPrefix)) {
    name = name.substr(kPrefix.size());
  }
  std::string out = "settings_bind_";
  for (const char c : name) {
    if (c == '.') {
      out.push_back('_');
    } else if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
               c == '_') {
      out.push_back(c);
    } else {
      out.push_back('_');
    }
  }
  return out;
}

InputRowToken ParseInputRowSymbol(const std::string_view symbol) {
  for (const auto name : music::kActions) {
    const std::string token = "input.music." + std::string(name);
    if (InputRowSymbol(token) == symbol) return ParseInputRowToken(token);
  }
  for (const remap::Target target : remap::Targets()) {
    if (InputRowSymbol(GeneralBindingToken(target)) == symbol) {
      InputRowToken out;
      out.kind = InputRowKind::kGeneralBinding;
      out.name = std::string(remap::TargetName(target));
      return out;
    }
  }
  for (const gameplay_remap::TableKind kind : gameplay_remap::TableKinds()) {
    for (const gameplay_remap::Action action : gameplay_remap::Actions()) {
      if (InputRowSymbol(GameplayBindingToken(kind, action)) == symbol) {
        InputRowToken out;
        out.kind = kind == gameplay_remap::TableKind::kController
                       ? InputRowKind::kControllerBinding
                       : InputRowKind::kKeyboardMouseBinding;
        out.name = std::string(gameplay_remap::ActionName(action));
        return out;
      }
    }
  }
  return {};
}

std::string InterfaceTargetLabel(const remap::Target target, std::string_view locale) {
  // D1's vocabulary. The music-library names say what the song list does with the button
  // rather than naming the pad's button, and the two face buttons read as the menu actions they
  // perform - `Confirm`/`Go Back` is also what keeps a player from confusing B with Back/Select.
  switch (target) {
    case remap::Target::kA: return std::string(localization::Text(locale, "recomp.input.interface.confirm"));
    case remap::Target::kB: return std::string(localization::Text(locale, "recomp.input.interface.back"));
    case remap::Target::kX: return std::string(localization::Text(locale, "recomp.input.interface.manage"));
    case remap::Target::kY: return std::string(localization::Text(locale, "recomp.input.interface.shortcuts"));
    case remap::Target::kBack: return std::string(localization::Text(locale, "recomp.input.interface.sort"));
    case remap::Target::kStart: return std::string(localization::Text(locale, "recomp.input.interface.search"));
    case remap::Target::kLeftTrigger: return std::string(localization::Text(locale, "recomp.input.interface.previous_header"));
    case remap::Target::kRightTrigger: return std::string(localization::Text(locale, "recomp.input.interface.next_header"));
    case remap::Target::kDpadUp: return std::string(localization::Text(locale, "recomp.input.interface.up"));
    case remap::Target::kDpadDown: return std::string(localization::Text(locale, "recomp.input.interface.down"));
    case remap::Target::kDpadLeft: return std::string(localization::Text(locale, "recomp.input.interface.left"));
    case remap::Target::kDpadRight: return std::string(localization::Text(locale, "recomp.input.interface.right"));
    case remap::Target::kLeftShoulder:
    case remap::Target::kRightShoulder:
    case remap::Target::kLeftThumb:
    case remap::Target::kRightThumb:
      break;
  }
  return std::string(remap::TargetLabel(target, locale));
}

std::string BindingRowLabel(const InputRowToken& token) {
  switch (token.kind) {
    case InputRowKind::kMusicBinding: return music::Label(token.name);
    case InputRowKind::kGeneralBinding: {
      const auto target = remap::ParseTarget(token.name);
      return target.has_value() ? InterfaceTargetLabel(*target) : token.name;
    }
    case InputRowKind::kControllerBinding:
    case InputRowKind::kKeyboardMouseBinding: {
      const auto action = gameplay_remap::ParseAction(token.name);
      return action.has_value() ? std::string(gameplay_remap::ActionLabel(*action)) : token.name;
    }
    default: return {};
  }
}

std::string SourceDisplayName(const remap::Source& source) {
  switch (source.kind) {
    case remap::SourceKind::kPad: return PadDisplayName(source.name);
    case remap::SourceKind::kKey: return KeyDisplayName(source.name);
    case remap::SourceKind::kMouse: return MouseDisplayName(source.name);
    case remap::SourceKind::kSdl:
      return std::string(source.name.starts_with("button:") ?
          source.name.substr(7) : source.name);
  }
  return std::string(source.name);
}

std::string BindingListText(const std::vector<remap::Source>& sources) {
  std::string text;
  for (const remap::Source& source : sources) {
    if (!text.empty()) {
      text += ", ";
    }
    text += SourceDisplayName(source);
  }
  return text;
}

std::string BindingRowText(const InputRowToken& token,
                           const std::vector<remap::Source>* sources) {
  const std::string label = BindingRowLabel(token);
  if (label.empty()) {
    return {};
  }
  std::string text = label + ": ";
  if (sources == nullptr || sources->empty()) {
    text += localization::Text("recomp.input.bindings.none");
    return text;
  }
  return text + BindingListText(*sources);
}

}  // namespace rb_blitz::profile
