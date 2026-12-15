// SPDX-License-Identifier: GPL-2.0-only
#pragma once

#include <string_view>

namespace rb_blitz::profile {

constexpr bool SwitchFaceOrder(std::string_view layout) {
  return layout == "nintendo-switch-pro-controller" || layout == "nintendo-switch-joycon" ||
         layout == "nintendo-switch-2-pro-controller" || layout == "nintendo-switch-2-joycon";
}

constexpr std::string_view InvertedFaceSource(std::string_view source) {
  if (source == "a") return "b";
  if (source == "b") return "a";
  if (source == "x") return "y";
  if (source == "y") return "x";
  return source;
}

constexpr bool InvertInterfaceFaceButtons(bool enabled, bool gameplay) {
  return enabled && !gameplay;
}

}  // namespace rb_blitz::profile
