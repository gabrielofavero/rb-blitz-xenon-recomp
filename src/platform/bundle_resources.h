// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include <filesystem>

#if defined(RB_BLITZ_ANDROID)
#include "platform/android_paths.h"
#endif

namespace rb_blitz::platform {
#if defined(RB_BLITZ_ANDROID)
inline std::filesystem::path BundleResources(const std::filesystem::path&) {
  return AndroidAppPaths().resources;
}
#else
inline std::filesystem::path BundleResources(const std::filesystem::path& executable_dir) {
#if defined(__APPLE__)
  if (executable_dir.filename() == "MacOS" && executable_dir.parent_path().filename() == "Contents") {
    return executable_dir.parent_path() / "Resources";
  }
#endif
  return executable_dir;
}
#endif
}  // namespace rb_blitz::platform
