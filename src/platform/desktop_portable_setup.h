// SPDX-License-Identifier: GPL-2.0-only
#pragma once

#include <filesystem>
#include <optional>

namespace rb_blitz::platform {

// Returns the default game version for a completed setup, or no value on exit.
std::optional<bool> RunDesktopPortableSetup(const std::filesystem::path& data, bool configure);

}  // namespace rb_blitz::platform
