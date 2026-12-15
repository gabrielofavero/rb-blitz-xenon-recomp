// SPDX-License-Identifier: GPL-2.0-only
#pragma once

#include <filesystem>
#include <string>

namespace rb_blitz::platform {

inline constexpr char kDesktopPortableMarker[] = "rb_blitz_desktop.portable";
inline constexpr char kDesktopPortableSetupSwitch[] = "--portable-setup";

inline std::filesystem::path DesktopPortableData(const std::filesystem::path& executable_dir) {
#if !defined(RB_BLITZ_XBOX_UWP) && !defined(RB_BLITZ_IOS) && !defined(__ANDROID__)
  std::error_code error;
  if (executable_dir.empty() ||
      !std::filesystem::is_regular_file(executable_dir / kDesktopPortableMarker, error)) return {};
#if defined(__APPLE__)
  // Keep all writable state outside the signed bundle.
  if (executable_dir.filename() == "MacOS" &&
      executable_dir.parent_path().filename() == "Contents") {
    return executable_dir.parent_path().parent_path().parent_path() / "Data";
  }
#endif
  return executable_dir / "Data";
#else
  return {};
#endif
}

inline std::string DesktopPathText(const std::filesystem::path& path) {
  const auto utf8 = path.u8string();
  return {utf8.begin(), utf8.end()};
}

}  // namespace rb_blitz::platform
