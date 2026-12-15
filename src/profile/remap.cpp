// SPDX-License-Identifier: GPL-2.0-only
// rb_blitz - ReXGlue Recompiled Project
//
// Implementation of the remap vocabulary (src/profile/remap.h).

#include "profile/remap.h"
#include "profile/face_buttons.h"

#include "localization/catalog.h"

#include <algorithm>
#include <array>
#include <initializer_list>
#include <utility>

namespace rb_blitz::profile::remap {
namespace {

// The targets, in the order the panel lists them, with everything the rest of this file needs
// to know about one. One table rather than five switches, so a target cannot be half-added:
// a name with no bit, or a label the panel cannot find.
struct TargetInfo {
  Target target;
  const char* name;
  const char* label;
  uint16_t bit;
};

constexpr std::array<TargetInfo, kTargetCount> kTargetInfo{{
    {Target::kA, "a", "A", 0x1000},
    {Target::kB, "b", "B", 0x2000},
    {Target::kX, "x", "X", 0x4000},
    {Target::kY, "y", "Y", 0x8000},
    {Target::kLeftShoulder, "left_shoulder", "recomp.input.target.left_bumper", 0x0100},
    {Target::kRightShoulder, "right_shoulder", "recomp.input.target.right_bumper", 0x0200},
    // The triggers have no bit: the guest reads them as analog values, so a binding writes the
    // byte instead. See TargetBit.
    {Target::kLeftTrigger, "left_trigger", "recomp.input.target.left_trigger", 0x0000},
    {Target::kRightTrigger, "right_trigger", "recomp.input.target.right_trigger", 0x0000},
    {Target::kBack, "back", "Back", 0x0020},
    {Target::kStart, "start", "Start", 0x0010},
    {Target::kLeftThumb, "left_thumb", "recomp.input.target.left_stick", 0x0040},
    {Target::kRightThumb, "right_thumb", "recomp.input.target.right_stick", 0x0080},
    {Target::kDpadUp, "dpad_up", "recomp.input.pad.dpad_up", 0x0001},
    {Target::kDpadDown, "dpad_down", "recomp.input.pad.dpad_down", 0x0002},
    {Target::kDpadLeft, "dpad_left", "recomp.input.pad.dpad_left", 0x0004},
    {Target::kDpadRight, "dpad_right", "recomp.input.pad.dpad_right", 0x0008},
}};

// The row names this build refuses outright, and the only ones (contracts §2.3). A `[remap]` row
// with one of these keys is not a control, so it is preserved verbatim and never applied; naming
// them is what lets the panel say *why* a preserved row does nothing, instead of reporting it as
// a newer Controller Settings's row it happens not to understand.
constexpr std::string_view kRefusedTargetNames[] = {"guide"};

// The stick directions, in the order `PadDirection` declares them. A direction is a source name
// rather than a target: it is thumb travel the guest reads from the pad's axes, not one of the
// 16 controls its button field carries.
struct DirectionInfo {
  PadDirection direction;
  const char* name;
};

constexpr std::array<DirectionInfo, kPadDirectionCount> kDirectionInfo{{
    {PadDirection::kLeftStickUp, "lstick_up"},
    {PadDirection::kLeftStickDown, "lstick_down"},
    {PadDirection::kLeftStickLeft, "lstick_left"},
    {PadDirection::kLeftStickRight, "lstick_right"},
    {PadDirection::kRightStickUp, "rstick_up"},
    {PadDirection::kRightStickDown, "rstick_down"},
    {PadDirection::kRightStickLeft, "rstick_left"},
    {PadDirection::kRightStickRight, "rstick_right"},
}};

static_assert(kDirectionInfo.size() == kPadDirectionCount,
              "kPadDirectionCount must match the direction table");

static_assert(kTargetInfo.size() == kTargetCount,
              "kTargetCount must match the target table: the panel sizes its ring from it");

const TargetInfo* InfoFor(Target target) {
  for (const TargetInfo& info : kTargetInfo) {
    if (info.target == target) {
      return &info;
    }
  }
  return nullptr;
}

// TOML has no escaping to do here: every name and source this module writes is a bare word.
std::string Trim(std::string_view text) {
  const std::size_t first = text.find_first_not_of(" \t");
  if (first == std::string_view::npos) {
    return {};
  }
  const std::size_t last = text.find_last_not_of(" \t");
  return std::string(text.substr(first, last - first + 1));
}

// The source prefixes, which are the whole grammar: everything after the colon belongs to the
// device that named it.
std::optional<SourceKind> KindForPrefix(std::string_view prefix) {
  if (prefix == "pad") {
    return SourceKind::kPad;
  }
  if (prefix == "key") {
    return SourceKind::kKey;
  }
  if (prefix == "mouse") {
    return SourceKind::kMouse;
  }
  if (prefix == "sdl") return SourceKind::kSdl;
  return std::nullopt;
}

std::string_view PrefixForKind(SourceKind kind) {
  switch (kind) {
    case SourceKind::kPad:
      return "pad";
    case SourceKind::kKey:
      return "key";
    case SourceKind::kMouse:
      return "mouse";
    case SourceKind::kSdl:
      return "sdl";
  }
  return "pad";
}

bool IsKnownMouseName(std::string_view name) {
  return name == "left" || name == "right" || name == "middle" || name == "x1" ||
         name == "x2" || IsMouseWheelSource(name);
}
bool IsKnownExtraName(std::string_view name) {
  return name == "button:misc1" || name == "button:misc2" ||
      name == "button:touchpad" || name == "button:left_paddle1" ||
      name == "button:left_paddle2" || name == "button:right_paddle1" ||
      name == "button:right_paddle2";
}

// A key name is SDL's, which this module deliberately does not link: Controller Settings gets one from
// SDL when it captures a key and the game resolves it back, so all this has to check is that it
// could be a name at all. A name nothing resolves to simply never fires.
bool IsPlausibleSourceName(std::string_view name) {
  if (name.empty() || name.size() > 32 || name.front() == ' ' || name.back() == ' ') {
    return false;
  }
  return std::none_of(name.begin(), name.end(), [](char c) {
    return c == ',' || c == '\t' || c == ':' || static_cast<unsigned char>(c) < 0x20;
  });
}

bool IsKnownPadName(std::string_view name) {
  for (const TargetInfo& info : kTargetInfo) {
    if (info.name == name) {
      return true;
    }
  }
  for (const DirectionInfo& info : kDirectionInfo) {
    if (info.name == name) {
      return true;
    }
  }
  return false;
}

std::optional<Source> ParseOneSource(std::string_view text) {
  // A comma-separated value is written with spaces after the commas ("pad:b, key:space"), so
  // the whitespace around a token is not part of it.
  const std::string token = Trim(text);
  const std::size_t colon = token.find(':');
  if (colon == std::string::npos) {
    return std::nullopt;
  }
  const std::optional<SourceKind> kind = KindForPrefix(std::string_view(token).substr(0, colon));
  if (!kind) {
    return std::nullopt;
  }
  const std::string name = Trim(std::string_view(token).substr(colon + 1));
  switch (*kind) {
    case SourceKind::kPad:
      if (!IsKnownPadName(name)) {
        return std::nullopt;
      }
      break;
    case SourceKind::kMouse:
      if (!IsKnownMouseName(name)) {
        return std::nullopt;
      }
      break;
    case SourceKind::kKey:
      if (!IsPlausibleSourceName(name)) {
        return std::nullopt;
      }
      break;
    case SourceKind::kSdl:
      if (!IsKnownExtraName(name)) return std::nullopt;
      break;
  }
  return Source{*kind, name};
}

}  // namespace

// Nothing when any token is not a source this build knows, which is what makes a value either
// wholly understood or kept verbatim - a half-applied list would silently drop the one source a
// newer Controller Settings meant.
std::optional<std::vector<Source>> ParseSourceList(std::string_view text) {
  std::vector<Source> sources;
  std::size_t start = 0;
  while (start <= text.size()) {
    const std::size_t comma = text.find(',', start);
    const std::size_t end = comma == std::string_view::npos ? text.size() : comma;
    const std::optional<Source> source = ParseOneSource(text.substr(start, end - start));
    if (!source) {
      return std::nullopt;
    }
    // The same source twice is one press, not two.
    if (std::find(sources.begin(), sources.end(), *source) == sources.end()) {
      sources.push_back(*source);
    }
    if (comma == std::string_view::npos) {
      break;
    }
    start = comma + 1;
  }
  return sources;
}

std::string FormatSourceList(const std::vector<Source>& sources) {
  std::string text;
  for (const Source& source : sources) {
    if (!text.empty()) {
      text += ", ";
    }
    text += FormatSource(source);
  }
  return text;
}

const std::vector<Target>& Targets() {
  static const std::vector<Target> targets = [] {
    std::vector<Target> all;
    all.reserve(kTargetInfo.size());
    for (const TargetInfo& info : kTargetInfo) {
      all.push_back(info.target);
    }
    return all;
  }();
  return targets;
}

std::string_view TargetName(Target target) {
  const TargetInfo* info = InfoFor(target);
  return info == nullptr ? std::string_view{} : std::string_view(info->name);
}

std::optional<Target> ParseTarget(std::string_view name) {
  for (const TargetInfo& info : kTargetInfo) {
    if (info.name == name) {
      return info.target;
    }
  }
  return std::nullopt;
}

std::string_view TargetLabel(Target target, std::string_view locale) {
  const TargetInfo* info = InfoFor(target);
  if (!info) return {};
  const std::string_view label = info->label;
  return label.starts_with("recomp.") ? localization::Text(locale, label) : label;
}

const std::vector<PadDirection>& PadDirections() {
  static const std::vector<PadDirection> directions = [] {
    std::vector<PadDirection> all;
    all.reserve(kDirectionInfo.size());
    for (const DirectionInfo& info : kDirectionInfo) {
      all.push_back(info.direction);
    }
    return all;
  }();
  return directions;
}

std::string_view PadDirectionName(PadDirection direction) {
  for (const DirectionInfo& info : kDirectionInfo) {
    if (info.direction == direction) {
      return info.name;
    }
  }
  return {};
}

std::optional<PadDirection> ParsePadDirection(std::string_view name) {
  for (const DirectionInfo& info : kDirectionInfo) {
    if (info.name == name) {
      return info.direction;
    }
  }
  return std::nullopt;
}

bool IsRefusedTargetName(std::string_view name) {
  for (const std::string_view refused : kRefusedTargetNames) {
    if (refused == name) {
      return true;
    }
  }
  return false;
}

std::vector<std::string> RefusedRowNames(const std::vector<ProfileSetting>& rows) {
  std::vector<std::string> refused;
  for (const ProfileSetting& row : rows) {
    if (IsRefusedTargetName(row.key)) {
      refused.push_back(row.key);
    }
  }
  return refused;
}

uint16_t TargetBit(Target target) {
  const TargetInfo* info = InfoFor(target);
  return info == nullptr ? 0 : info->bit;
}

bool TargetIsTrigger(Target target) {
  return target == Target::kLeftTrigger || target == Target::kRightTrigger;
}

const std::vector<Source>* DefaultSources(Target target, bool invert_face_buttons) {
  // One entry per target, indexed by the enum's own value, so adding a target without a default is
  // a compile-time-visible hole rather than a silent one. A control listed here answers to its own
  // pad control *and* the keyboard keys the interface uses; the pad source reads the state before
  // any rewriting, so the pad keeps working exactly as it did.
  //
  // The keyboard half is interface-oriented on purpose (2026-10-19). Gameplay Mapping's
  // Keyboard + Mouse table is on by default, so in play those keys are the gameplay table's
  // business; General Mapping's keys are what navigating the title's menus costs. Confirm is
  // Enter (with the letter key spelling the face button), Back is Escape, Start is Space and
  // Back is Backspace; the D-pad answers to WASD and to the arrow keys, because both are what a
  // person reaches for in a menu.
  static const std::array<std::optional<std::vector<Source>>, kTargetCount> kDefaults = [] {
    std::array<std::optional<std::vector<Source>>, kTargetCount> all;
    const auto set = [&all](Target control, std::initializer_list<const char*> keys) {
      std::vector<Source> sources;
      sources.push_back(Source{SourceKind::kPad, std::string(TargetName(control))});
      for (const char* key : keys) {
        sources.push_back(Source{SourceKind::kKey, key});
      }
      all[static_cast<std::size_t>(control)] = std::move(sources);
    };
    // Pad-only: the interface has no shoulder or stick-click action, so those controls keep
    // working on the pad and have no keyboard stand-in.
    const auto pad_only = [&all](Target control) {
      all[static_cast<std::size_t>(control)] =
          std::vector<Source>{Source{SourceKind::kPad, std::string(TargetName(control))}};
    };
    // The D-pad mirrors WASD for the left hand and the arrow keys for the right; the face
    // buttons use Enter and their own letters, which is how a keyboard talks to a menu.
    set(Target::kDpadUp, {"W", "Up"});
    set(Target::kDpadDown, {"S", "Down"});
    set(Target::kDpadLeft, {"A", "Left"});
    set(Target::kDpadRight, {"D", "Right"});
    set(Target::kA, {"Return", "A"});
    set(Target::kB, {"Escape", "B"});
    set(Target::kX, {"M", "X"});
    set(Target::kY, {"Y"});
    pad_only(Target::kLeftShoulder);
    pad_only(Target::kRightShoulder);
    pad_only(Target::kLeftThumb);
    pad_only(Target::kRightThumb);
    set(Target::kBack, {"Backspace"});
    set(Target::kStart, {"Space"});
    // The guest treats a fully pressed trigger as PageUp/PageDown in the library
    // header. Keep each physical trigger and give keyboard navigation its own key.
    set(Target::kLeftTrigger, {"PageUp"});
    set(Target::kRightTrigger, {"PageDown"});
    return all;
  }();
  static const auto inverted = [] {
    auto defaults = kDefaults;
    for (const auto face : {Target::kA, Target::kB, Target::kX, Target::kY}) {
      auto& pad = defaults[static_cast<std::size_t>(face)]->front();
      pad.name = InvertedFaceSource(pad.name);
    }
    return defaults;
  }();
  const auto& slot = (invert_face_buttons ? inverted : kDefaults)[static_cast<std::size_t>(target)];
  return slot.has_value() ? &*slot : nullptr;
}

bool operator==(const Source& left, const Source& right) {
  return left.kind == right.kind && left.name == right.name;
}

bool PadSourceHeld(const PadState& state, std::string_view name) {
  // The two vocabularies are disjoint - a target name is never a stick direction and vice versa -
  // so the order of the two questions cannot matter.
  if (const std::optional<Target> from = ParseTarget(name)) {
    return TargetIsTrigger(*from)
               ? TriggerPressed(*from == Target::kLeftTrigger ? state.left_trigger
                                                              : state.right_trigger)
               : (state.buttons & TargetBit(*from)) != 0;
  }
  if (const std::optional<PadDirection> direction = ParsePadDirection(name)) {
    return DirectionPressed(state, *direction);
  }
  return false;
}

bool IsMouseWheelSource(const std::string_view name) {
  return name == kMouseWheelUp || name == kMouseWheelDown;
}

int MouseWheelDirection(const std::string_view name) {
  if (name == kMouseWheelUp) {
    return 1;
  }
  if (name == kMouseWheelDown) {
    return -1;
  }
  return 0;
}

std::optional<Source> ParseSource(std::string_view text) { return ParseOneSource(text); }

std::string FormatSource(const Source& source) {
  return std::string(PrefixForKind(source.kind)) + ":" + source.name;
}

Table Table::FromRows(const std::vector<ProfileSetting>& rows) {
  Table table;
  for (const ProfileSetting& row : rows) {
    const std::optional<Target> target = ParseTarget(row.key);
    const std::optional<std::vector<Source>> sources =
        row.value.empty() ? std::optional<std::vector<Source>>{std::vector<Source>{}}
                          : ParseSourceList(row.value);
    if (!target || !sources) {
      table.unknown_.push_back(row);
      continue;
    }
    table.Set(*target, *sources);
  }
  return table;
}

std::vector<ProfileSetting> Table::ToRows() const {
  std::vector<ProfileSetting> rows;
  rows.reserve(bindings_.size() + unknown_.size());
  for (const Target target : Targets()) {
    const std::vector<Source>* sources = Bindings(target);
    if (sources == nullptr) {
      continue;
    }
    // A basic string, always: an empty list and a list are both strings, so the value's style
    // cannot be inferred and does not need to be.
    rows.push_back(ProfileSetting{std::string(TargetName(target)), FormatSourceList(*sources),
                                  ValueStyle::kBasic});
  }
  for (const ProfileSetting& row : unknown_) {
    rows.push_back(row);
  }
  return rows;
}

const std::vector<Source>* Table::Bindings(Target target) const {
  for (const Binding& binding : bindings_) {
    if (binding.target == target) {
      return &binding.sources;
    }
  }
  return nullptr;
}

const std::vector<Source>* Table::Effective(Target target, bool invert_face_buttons) const {
  if (const std::vector<Source>* bound = Bindings(target)) {
    return bound;
  }
  return DefaultSources(target, invert_face_buttons);
}

bool Table::IsDisabled(Target target) const {
  const std::vector<Source>* sources = Bindings(target);
  return sources != nullptr && sources->empty();
}

void Table::Set(Target target, std::vector<Source> sources) {
  for (Binding& binding : bindings_) {
    if (binding.target == target) {
      binding.sources = std::move(sources);
      return;
    }
  }
  bindings_.push_back(Binding{target, std::move(sources)});
}

void Table::Reset(Target target) {
  bindings_.erase(std::remove_if(bindings_.begin(), bindings_.end(),
                                 [target](const Binding& binding) {
                                   return binding.target == target;
                                 }),
                  bindings_.end());
}

void Table::ResetAll() { bindings_.clear(); }

std::size_t Table::BoundCount() const { return bindings_.size(); }

bool Table::AnySourceSet() const {
  return std::any_of(bindings_.begin(), bindings_.end(), [](const Binding& binding) {
    return !binding.sources.empty();
  });
}

uint16_t InvertedFaceButtons(uint16_t buttons) {
  constexpr uint16_t south_and_west = 0x5000;
  constexpr uint16_t east_and_north = 0xA000;
  return uint16_t((buttons & ~(south_and_west | east_and_north)) |
                  ((buttons & south_and_west) << 1) | ((buttons & east_and_north) >> 1));
}

void Apply(const Table& table, const PadState& state, DownFn down, void* context, PadState* out,
           bool invert_face_buttons) {
  // Every binding reads `state` and not `out`, so a pair of bindings that swap two controls
  // both see the pad as it was and neither can feed the other. The refused bits are taken out of
  // the copy rather than out of the end, so no later write can put one back.
  *out = WithoutProhibitedButtons(state);
  for (const Target target : Targets()) {
    const std::vector<Source>* sources = table.Effective(target, invert_face_buttons);
    if (sources == nullptr) {
      continue;
    }
    bool pressed = false;
    for (const Source& source : *sources) {
      bool this_one = false;
      switch (source.kind) {
        case SourceKind::kPad: {
          // A `pad:` name is either one of the 16 controls (answered from the button bit or the
          // trigger byte) or a stick direction (answered from the axes). The two vocabularies are
          // disjoint, so the order of the two questions cannot matter.
          this_one = PadSourceHeld(state, source.name);
          break;
        }
        case SourceKind::kKey:
        case SourceKind::kMouse:
        case SourceKind::kSdl:
          this_one = down != nullptr && down(context, source);
          break;
      }
      if (this_one) {
        pressed = true;
        break;
      }
    }

    if (TargetIsTrigger(target)) {
      // Preserve the analog travel when the binding includes the matching
      // physical trigger. A key or another digital source supplies a full press.
      uint8_t& trigger = target == Target::kLeftTrigger ? out->left_trigger : out->right_trigger;
      const bool own_trigger = std::any_of(sources->begin(), sources->end(),
          [target](const Source& source) {
            return source.kind == SourceKind::kPad && source.name == TargetName(target);
          });
      trigger = own_trigger ? (target == Target::kLeftTrigger ? state.left_trigger
                                                               : state.right_trigger) : 0;
      if (pressed && !TriggerPressed(trigger)) trigger = 0xFF;
    } else if (pressed) {
      out->buttons |= TargetBit(target);
    } else {
      out->buttons &= static_cast<uint16_t>(~TargetBit(target));
    }
  }
}

}  // namespace rb_blitz::profile::remap
