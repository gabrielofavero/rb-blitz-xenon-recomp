// SPDX-License-Identifier: GPL-2.0-only
#pragma once

#include "settings/ultimate_runtime.h"

namespace rb_blitz::settings::ultimate_runtime {

inline constexpr std::string_view kSceneryPendingQuery = "rbbz-ultimate/scenery-pending";
inline constexpr std::string_view kSceneryAppliedQuery = "rbbz-ultimate/scenery-applied";
inline constexpr std::array<std::string_view, 3> kPlotTokens = {
    "gameplay.disable_plots", "gameplay.forceplot", "gameplay.which_skybox"};
inline std::atomic<bool> g_scenery_route_ready{false};

inline void SetSceneryRouteReady(bool ready) {
  g_scenery_route_ready.store(ready, std::memory_order_release);
}

inline bool SceneryRouteReady() {
  return g_scenery_route_ready.load(std::memory_order_acquire);
}

inline bool IsSceneryBinding(const ultimate_adapter::RowBinding& binding) {
  return binding.id == SettingId::kDisablePlots || binding.id == SettingId::kForcePlot ||
         binding.id == SettingId::kForceSkybox;
}

inline bool HasScenerySelectors(const std::vector<uint8_t>& source, std::string* reason) {
  using namespace ui::dtb;
  std::vector<Node> roots;
  RootHeader header;
  if (!Parse(source.data(), source.size(), &roots, &header, reason)) return false;

  const auto find = [](const std::vector<Node>& nodes, std::string_view name) -> const Node* {
    const Node* result = nullptr;
    for (const auto& node : nodes) {
      if (node.tag != kArray || node.kids.empty() || node.kids.front().tag != kSymbol ||
          node.kids.front().text != name) continue;
      if (result) return nullptr;
      result = &node;
    }
    return result;
  };
  const auto reads_var = [](const auto& self, const Node& node, std::string_view variable) -> bool {
    if (node.tag == kVar && node.text == variable) return true;
    return std::any_of(node.kids.begin(), node.kids.end(),
                       [&](const Node& child) { return self(self, child, variable); });
  };
  const auto selector = [](const Node* node, std::string_view command) {
    return node && node->kids.size() >= 2 && node->kids[1].tag == kCommand &&
           !node->kids[1].kids.empty() && node->kids[1].kids.front().tag == kSymbol &&
           node->kids[1].kids.front().text == command;
  };

  const Node* settings = find(roots, "settings");
  const Node* palettes = find(roots, "palette_list");
  const Node* palette = settings ? find(settings->kids, "which_palette") : nullptr;
  const Node* skybox = settings ? find(settings->kids, "which_skybox") : nullptr;
  const Node* force_plot = palettes ? find(palettes->kids, "force_plot") : nullptr;
  if (selector(palette, "cond") && reads_var(reads_var, *palette, "disable_plots") &&
      reads_var(reads_var, *palette, "forceplot") && selector(skybox, "switch") &&
      reads_var(reads_var, *skybox, "which_skybox") && selector(force_plot, "symbol") &&
      reads_var(reads_var, *force_plot, "forceplot")) return true;

  if (reason) *reason = "the Ultimate plot or skybox selectors changed";
  return false;
}

inline bool PatchLoadingSceneryRecord(const std::vector<uint8_t>& source,
                                     std::vector<uint8_t>* output, std::string* reason) {
  using namespace ui::dtb;
  if (!output) return false;
  std::vector<Node> roots;
  RootHeader header;
  if (!Parse(source.data(), source.size(), &roots, &header, reason)) return false;

  Node* enter = nullptr;
  for (auto& root : roots) {
    if (root.tag != kCommand || root.kids.size() < 4 || root.kids[0].text != "new" ||
        root.kids[1].text != "LoadingScreen" || root.kids[2].text != "loading_screen") continue;
    for (auto& method : root.kids) {
      if (method.tag != kArray || method.kids.empty() || method.kids[0].text != "enter") continue;
      if (enter) {
        if (reason) *reason = "the Ultimate loading screen has multiple enter methods";
        return false;
      }
      enter = &method;
    }
  }
  if (!enter) {
    if (reason) *reason = "the Ultimate loading screen enter method is missing";
    return false;
  }
  const auto load_gems = std::find_if(enter->kids.begin(), enter->kids.end(), [](const Node& node) {
    return node.tag == kCommand && node.kids.size() == 1 && node.kids[0].tag == kSymbol &&
           node.kids[0].text == "load_gems";
  });
  if (load_gems == enter->kids.end()) {
    if (reason) *reason = "the Ultimate loading screen asset setup changed";
    return false;
  }

  // All three globals feed one native cache. Validate every value before replacing any of them.
  const auto query = [](std::string_view path) {
    return Node::Command({Node::Symbol("file_exists"), Node::String(path)});
  };
  Node guard = query(kSceneryPendingQuery);
  std::vector<Node> refresh{Node::Symbol("do")};
  for (const auto token : kPlotTokens) {
    const auto* binding = ultimate_adapter::BindingForToken(token);
    if (!binding || !IsSceneryBinding(*binding)) {
      if (reason) *reason = "the Ultimate scenery bindings changed";
      return false;
    }
    const std::string path = ValuePath(token);
    guard = Node::Command({Node::Symbol("&&"), std::move(guard), query(path)});
    refresh.push_back(Node::Command({Node::Symbol("set"), Node::Var(binding->variable),
        Node::Command({Node::Symbol("read_file"), Node::String(path)})}));
  }

  // LoadingScreen enters before it builds the next track. Use the same cache sequence the title
  // uses at startup. It re-evaluates which_palette/which_skybox, then reloads both sets of assets.
  for (const auto message : {"assign_palettes", "begin_loading", "finish_load"})
    refresh.push_back(Node::Command({Node::Symbol("plots_cache"), Node::Symbol(message)}));
  refresh.push_back(query(kSceneryAppliedQuery));
  enter->kids.insert(load_gems, Node::Command({Node::Symbol("if"), std::move(guard),
                                             Node::Command(std::move(refresh))}));
  *output = Compile(roots, header);
  if (reason) reason->clear();
  return true;
}

}  // namespace rb_blitz::settings::ultimate_runtime
