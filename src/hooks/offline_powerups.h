// SPDX-License-Identifier: GPL-2.0-only
#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <string_view>

#include "profile/profile.h"

namespace rb_blitz::offline_powerups {

constexpr bool Eligible(profile::LaunchTarget active_target, bool full_license,
                        bool retail_content, bool safe_mode) {
  return active_target == profile::LaunchTarget::kCommon && full_license &&
         retail_content && !safe_mode;
}

constexpr bool CanRestore(bool eligible, bool enabled, bool participating, bool online) {
  return eligible && enabled && participating && !online;
}

struct Powerup {
  std::string_view name;
  std::string_view type;
};

inline constexpr Powerup kSelectable[] = {
    {"overdrive", "active"}, {"autoplay", "active"}, {"ripple", "active"},
    {"grenade", "active"}, {"jackpot", "active"}, {"plasma", "active"},
    {"mine", "passive_a"}, {"firestarter", "passive_a"}, {"arkanoid", "passive_a"},
    {"pursuit", "passive_a"}, {"synchrony", "passive_b"}, {"bonus_drums", "passive_b"},
    {"bonus_bass", "passive_b"}, {"bonus_guitar", "passive_b"}, {"bonus_vocals", "passive_b"},
    {"bonus_keys", "passive_b"},
};

constexpr bool Selectable(std::string_view name) {
  return std::ranges::any_of(kSelectable, [name](const Powerup& powerup) {
    return powerup.name == name;
  });
}

inline constexpr char kActiveQuery[] = "rbbz-powerups/offline";
// Publish the mounted route and its boot preference together.
void ConfigureRoutes(bool ready, bool enabled);
bool RoutesReady();
// Settings can switch the policy only while a validated route is mounted.
bool SetEnabled(bool enabled);
bool Active(const uint8_t* base);

}  // namespace rb_blitz::offline_powerups
