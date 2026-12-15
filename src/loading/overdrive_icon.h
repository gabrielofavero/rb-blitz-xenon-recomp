// SPDX-License-Identifier: GPL-2.0-only
#pragma once

#include <array>
#include <cstddef>
#include <optional>
#include <string_view>

namespace rb_blitz::loading {

struct OverdriveIcon {
  std::string_view powerup;
  char glyph;
};

// These characters are reserved in the alternate hint font for inline artwork.
inline constexpr std::array kOverdriveIcons{
    OverdriveIcon{"overdrive", '#'}, OverdriveIcon{"autoplay", '$'},
    OverdriveIcon{"ripple", '%'}, OverdriveIcon{"grenade", '&'},
    OverdriveIcon{"jackpot", '('}, OverdriveIcon{"plasma", ')'}};

constexpr std::optional<size_t> OverdriveIconIndex(std::string_view powerup) {
  for (size_t i = 0; i < kOverdriveIcons.size(); ++i)
    if (kOverdriveIcons[i].powerup == powerup) return i;
  return std::nullopt;
}

}  // namespace rb_blitz::loading
