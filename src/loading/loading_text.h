// SPDX-License-Identifier: GPL-2.0-only
#pragma once

#include <functional>
#include <initializer_list>
#include <optional>
#include <string>
#include <string_view>

namespace rb_blitz::loading::text {

inline constexpr std::string_view kPowerupTipToken = "loading_tip_03";
inline constexpr std::string_view kTutorialTipToken = "loading_tip_00";

struct TokenOverride {
  std::string_view token;
  std::string_view catalog;
  bool touch_only = false;
};

// Token-wide mappings apply to every consumer of the effective locale token.
inline constexpr std::initializer_list<TokenOverride> kTokenOverrides{
#include "loading/loading_text_overrides.inc"
};

constexpr const TokenOverride* OverrideForToken(std::string_view token) {
  for (const auto& entry : kTokenOverrides) {
    if (entry.token == token) return &entry;
  }
  return nullptr;
}

constexpr std::string_view CatalogForToken(std::string_view token) {
  const auto* entry = OverrideForToken(token);
  return entry ? entry->catalog : std::string_view{};
}

enum class Mode { kDefault, kController, kKeyboard, kMouse, kTouch,
                  kTouchInverted, kTouchTilt, kTouchShake };
Mode TouchMode(std::string_view token, bool inverted, std::string_view motion);

enum class Field {
  kInterfaceConfirm,
  kInterfaceCancel,
  kInterfaceStart,
  kGameplayPowerup,
  kGameplayLeft,
  kGameplayRight,
  kGameplayNoteFirst,
  kGameplayNoteSecond,
  kTouchOverdrive,
  kCurrent,
  kTotal,
};

using FieldText = std::function<std::string(Field)>;

// Look up a variant in the active locale, then that locale's default.
std::string_view Template(std::string_view locale, std::string_view catalog_base, Mode mode);

// Field text carries trusted guest glyph markup or a formatted progress value.
// An empty result from the field renderer makes this variant unavailable.
std::optional<std::string> Render(std::string_view message, const FieldText& field_text);

std::string Resolve(std::string_view locale, std::string_view catalog_base, Mode mode,
                    std::string_view original, const FieldText& field_text);

}  // namespace rb_blitz::loading::text
