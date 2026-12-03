// SPDX-License-Identifier: GPL-2.0-only
#pragma once

#include <array>
#include <algorithm>
#include <functional>
#include <iterator>
#include <string>
#include <string_view>
#include <vector>

namespace rb_blitz::settings::dependencies {

struct Feature {
  const char* token;
  bool enabled_value = true;
};
// A visibility preference whose stored value means hidden has an inverted enabled value.
inline constexpr Feature kFeatures[] = {
    {"general.dlc_menu_songs"},
    {"interface.music_player"},
    {"general.play_current_song"},
    {"interface.background_music_navigation"},
    {"general.refresh_music_library"},
    {"general.rhythmverse"},
    {"interface.hidden_main_menu.rbbz_rhythmverse", false},
    {"interface.hide_hud", false},
    {"interface.goldprogress"},
    {"interface.progressbar"},
    {"interface.show_timer"},
    {"interface.show_pb"},
    {"interface.show_steak"},
    {"interface.input_viewer"},
    {"interface.show_run_comparison"},
};
struct Link { size_t child, parent; };
inline constexpr Link kLinks[] = {
    {1, 0}, {2, 0}, {3, 0}, {6, 5},
    {8, 7}, {9, 7}, {10, 7}, {11, 7}, {12, 7}, {13, 7},
    {11, 14},
};
inline size_t Index(std::string_view token) {
  for (size_t i = 0; i < std::size(kFeatures); ++i)
    if (token == kFeatures[i].token) return i;
  return std::size(kFeatures);
}
inline bool Contains(std::string_view token) { return Index(token) < std::size(kFeatures); }
inline std::string PromptKey(size_t index, bool enabled) {
  return std::to_string(index) + (enabled ? ".on" : ".off");
}
struct Change { std::string token; bool value; };
struct Plan {
  std::vector<Change> changes;
  std::string prompt;
  bool confirmation = false;
};
// Pure planning: asking for a confirmation never stages or saves a preference. Enabling only
// walks toward prerequisites; disabling only walks toward dependents. Nothing restores children.
inline Plan Prepare(std::string_view token, bool value,
                    const std::function<bool(std::string_view)>& read) {
  Plan plan;
  const auto primary = Index(token);
  if (primary == std::size(kFeatures)) return plan;
  std::array<bool, std::size(kFeatures)> before{}, after{};
  for (size_t i = 0; i < before.size(); ++i)
    before[i] = after[i] = read(kFeatures[i].token) == kFeatures[i].enabled_value;
  const bool enabled = value == kFeatures[primary].enabled_value;
  const auto change = [&](const auto& self, size_t index, bool on) -> void {
    after[index] = on;
    for (const auto& link : kLinks) {
      if (on && link.child == index && !after[link.parent]) self(self, link.parent, true);
      if (!on && link.parent == index && after[link.child]) self(self, link.child, false);
    }
  };
  change(change, primary, enabled);
  plan.changes.push_back({std::string(token), value});
  for (size_t i = 0; i < before.size(); ++i) {
    if (i == primary || before[i] == after[i]) continue;
    plan.changes.push_back({kFeatures[i].token, after[i] == kFeatures[i].enabled_value});
  }
  plan.confirmation = plan.changes.size() > 1;
  // Prerequisites precede the enabled feature. This also lets its legacy normalization read
  // the transaction's new parent value rather than the old boot's value.
  if (enabled && plan.confirmation)
    std::rotate(plan.changes.begin(), plan.changes.begin() + 1, plan.changes.end());
  plan.prompt = PromptKey(primary, enabled);
  return plan;
}

struct Prompt { std::string key, catalog_key; };
inline std::vector<Prompt> Prompts() {
  std::vector<Prompt> out;
  for (size_t i = 0; i < std::size(kFeatures); ++i) {
    const std::string key = std::string("recomp.settings.linked.") + kFeatures[i].token;
    if (std::ranges::any_of(kLinks, [i](const Link& link) { return link.child == i; }))
      out.push_back({PromptKey(i, true), key + ".enable"});
    if (std::ranges::any_of(kLinks, [i](const Link& link) { return link.parent == i; }))
      out.push_back({PromptKey(i, false), key + ".disable"});
  }
  return out;
}
}  // namespace rb_blitz::settings::dependencies
