// SPDX-License-Identifier: GPL-2.0-only
#pragma once

#include <algorithm>
#include <initializer_list>
#include <string_view>

namespace rb_blitz::loading {

inline constexpr std::initializer_list<std::string_view> kHiddenTips{
#include "loading/hidden_tips.inc"
};
inline constexpr std::string_view kInitialTip = "loading_tip_01";

constexpr bool IsTipHidden(std::string_view token) {
  return std::ranges::find(kHiddenTips, token) != kHiddenTips.end();
}

}  // namespace rb_blitz::loading
