// SPDX-License-Identifier: GPL-2.0-only
#pragma once

#include <cstdint>
#include <filesystem>
#include <optional>

namespace rb_blitz::platform::xbox {
struct GameStorage;
struct ImportSources;
}

namespace rb_blitz::ui {

std::optional<std::uint64_t> XboxAppModeMemoryLimit();
int RunXboxAppModeDialog(std::uint64_t memory_limit, const platform::xbox::GameStorage& storage);
bool RunXboxSetupDialog(const std::filesystem::path& local_state,
                        const platform::xbox::ImportSources& sources);

}  // namespace rb_blitz::ui
