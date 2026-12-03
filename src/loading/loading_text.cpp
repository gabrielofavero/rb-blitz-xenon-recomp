// SPDX-License-Identifier: GPL-2.0-only
#include "loading/loading_text.h"

#include <algorithm>
#include <array>
#include <iterator>
#include <utility>

#include "localization/catalog.h"

namespace rb_blitz::loading::text {
namespace {

using NamedField = std::pair<std::string_view, Field>;
constexpr NamedField kFields[] = {
    {"input_interface_confirm", Field::kInterfaceConfirm},
    {"input_interface_cancel", Field::kInterfaceCancel},
    {"input_interface_start", Field::kInterfaceStart},
    {"input_gameplay_powerup", Field::kGameplayPowerup},
    {"input_gameplay_left", Field::kGameplayLeft},
    {"input_gameplay_right", Field::kGameplayRight},
    {"input_gameplay_note_first", Field::kGameplayNoteFirst},
    {"input_gameplay_note_second", Field::kGameplayNoteSecond},
    {"touch_overdrive", Field::kTouchOverdrive},
    {"current", Field::kCurrent},
    {"total", Field::kTotal},
};

std::string_view Variant(std::string_view locale, std::string_view catalog_base, Mode mode) {
  if (locale == "mex") locale = "esl";
  if (catalog_base.empty() || std::ranges::find(localization::kLocales, locale) ==
                                  localization::kLocales.end()) {
    return {};
  }
  constexpr std::array suffixes{".default", ".controller", ".keyboard", ".mouse", ".touch",
                                ".touch_inverted", ".touch_tilt", ".touch_shake"};
  std::string key(catalog_base);
  key += suffixes[static_cast<size_t>(mode)];
  return localization::Find(locale, key);
}

}  // namespace

Mode TouchMode(std::string_view token, bool inverted, std::string_view motion) {
  if (token == kTutorialTipToken && inverted) return Mode::kTouchInverted;
  if (token == kPowerupTipToken && motion == "tilt") return Mode::kTouchTilt;
  if (token == kPowerupTipToken && motion == "shake") return Mode::kTouchShake;
  return Mode::kTouch;
}

std::string_view Template(std::string_view locale, std::string_view catalog_base, Mode mode) {
  if (const auto message = Variant(locale, catalog_base, mode); !message.empty()) return message;
  if (mode > Mode::kTouch) {
    if (const auto touch = Variant(locale, catalog_base, Mode::kTouch); !touch.empty()) return touch;
  }
  return Variant(locale, catalog_base, Mode::kDefault);
}

std::optional<std::string> Render(std::string_view message, const FieldText& field_text) {
  if (message.empty()) return std::nullopt;
  std::string rendered;
  rendered.reserve(message.size());
  while (!message.empty()) {
    const auto special = message.find_first_of("{}<>");
    rendered.append(message.substr(0, special));
    if (special == std::string_view::npos) break;
    if (message[special] != '{' || !field_text) return std::nullopt;
    const auto close = message.find('}', special + 1);
    if (close == std::string_view::npos) return std::nullopt;
    const auto name = message.substr(special + 1, close - special - 1);
    const auto field = std::ranges::find(kFields, name, &NamedField::first);
    if (field == std::end(kFields)) return std::nullopt;
    const auto replacement = field_text(field->second);
    if (replacement.empty()) return std::nullopt;
    rendered.append(replacement);
    message.remove_prefix(close + 1);
  }
  return rendered;
}

std::string Resolve(std::string_view locale, std::string_view catalog_base, Mode mode,
                    std::string_view original, const FieldText& field_text) {
  if (auto rendered = Render(Variant(locale, catalog_base, mode), field_text)) {
    return std::move(*rendered);
  }
  if (mode > Mode::kTouch) {
    if (auto rendered = Render(Variant(locale, catalog_base, Mode::kTouch), field_text))
      return std::move(*rendered);
  }
  if (mode != Mode::kDefault) {
    if (auto rendered = Render(Variant(locale, catalog_base, Mode::kDefault), field_text)) {
      return std::move(*rendered);
    }
  }
  return std::string(original);
}

}  // namespace rb_blitz::loading::text
