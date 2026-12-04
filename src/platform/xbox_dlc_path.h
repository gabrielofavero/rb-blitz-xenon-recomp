// SPDX-License-Identifier: GPL-2.0-only
#pragma once

#include <filesystem>
#include <string>

namespace rb_blitz::platform::xbox {

bool CanBrowseDlcDirectory(const std::filesystem::path& folder);
std::filesystem::path SavedDlcDirectory(const std::filesystem::path& local_state);
std::filesystem::path ResolveDlcDirectory(const std::filesystem::path& local_state);
bool SaveDlcDirectory(const std::filesystem::path& local_state,
                      const std::filesystem::path& folder, std::string* error);

}  // namespace rb_blitz::platform::xbox
