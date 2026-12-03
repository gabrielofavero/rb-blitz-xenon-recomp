// SPDX-License-Identifier: GPL-2.0-only
#pragma once

#include <cstdint>
#include <filesystem>
#include <functional>
#include <stop_token>
#include <string>

namespace rb_blitz::platform::xbox {

// Runs on the setup worker and publishes only a verified archive.
bool DownloadUltimate(
    const std::filesystem::path& destination, std::stop_token stop,
    const std::function<void(std::uint64_t completed, std::uint64_t total)>& progress,
    std::string* error);

}  // namespace rb_blitz::platform::xbox
