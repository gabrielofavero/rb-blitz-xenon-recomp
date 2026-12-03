// SPDX-License-Identifier: GPL-2.0-only
#pragma once

#include <cstdint>
#include <optional>

namespace rb_blitz::ui {

std::optional<std::uint64_t> XboxAppModeMemoryLimit();
int RunXboxAppModeDialog(std::uint64_t memory_limit);

}  // namespace rb_blitz::ui
