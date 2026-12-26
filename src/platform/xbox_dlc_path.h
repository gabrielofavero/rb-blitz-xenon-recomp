// SPDX-License-Identifier: GPL-2.0-only
#pragma once

#include <filesystem>
#include <string>
#include <system_error>

#if defined(RB_BLITZ_XBOX_UWP)
#include <span>
#include <optional>
#include <vector>

#include <rex/platform/xbox_file_access.h>

namespace winrt::Windows::Storage { struct StorageFolder; }
#endif

namespace rb_blitz::platform::xbox {

bool CanBrowseDlcDirectory(const std::filesystem::path& folder, std::error_code* reason = nullptr);
std::filesystem::path SavedDlcDirectory(const std::filesystem::path& local_state);
std::filesystem::path ResolveDlcDirectory(const std::filesystem::path& local_state);
bool SaveDlcDirectory(const std::filesystem::path& local_state,
                      const std::filesystem::path& folder, std::string* error);

#if defined(RB_BLITZ_XBOX_UWP)
bool SavePickedDlcDirectory(const std::filesystem::path& local_state,
                            const winrt::Windows::Storage::StorageFolder& source,
                            std::string* error);
std::optional<std::vector<std::filesystem::path>> ListXboxDlcFolders(const std::filesystem::path& path);
std::optional<std::vector<rex::platform::XboxFileInfo>> ListXboxDlcFiles(
    const std::filesystem::path& path);
std::optional<rex::platform::XboxFileInfo> StatXboxDlcFile(const std::filesystem::path& path);
bool ReadXboxDlcPrefix(const std::filesystem::path& path, std::span<char> prefix,
                       std::size_t& read, std::uintmax_t& size);
#endif

}  // namespace rb_blitz::platform::xbox
