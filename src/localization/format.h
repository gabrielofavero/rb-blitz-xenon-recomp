// SPDX-License-Identifier: GPL-2.0-only
#pragma once

#include <format>
#include <string>
#include <string_view>

#include "localization/catalog.h"

namespace rb_blitz::localization {

template <typename... Args>
std::string Format(std::string_view key, Args&&... args) {
  return std::vformat(Text(key), std::make_format_args(args...));
}

}  // namespace rb_blitz::localization
