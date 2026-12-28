// SPDX-License-Identifier: BSD-3-Clause
#pragma once

#include <rex/platform.h>

#if REX_PLATFORM_XBOX_UWP
#include <filesystem>
#include <optional>
#include <vector>

#include <rex/types.h>

namespace rex::platform {

struct XboxFileInfo {
  std::filesystem::path name;
  u64 size = 0;
  u64 write_time = 0;
  bool directory = false;
};

// Optional read access provided by the title for files selected through the Xbox picker.
// The table must outlive its registration. Open returns an owned HANDLE or nullptr.
struct XboxFileAccess {
  void* (*open)(const std::filesystem::path&, u32 sharing);
  std::optional<XboxFileInfo> (*stat)(const std::filesystem::path&);
  std::optional<std::vector<XboxFileInfo>> (*list)(const std::filesystem::path&);
};

REX_API void SetXboxFileAccess(const XboxFileAccess* access);
REX_API void* OpenXboxReadFile(const std::filesystem::path& path, u32 sharing);
REX_API std::optional<XboxFileInfo> StatXboxFile(const std::filesystem::path& path);
REX_API std::optional<std::vector<XboxFileInfo>> ListXboxFiles(const std::filesystem::path& path);

}  // namespace rex::platform
#endif
