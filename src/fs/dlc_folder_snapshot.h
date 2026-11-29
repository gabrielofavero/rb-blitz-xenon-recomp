// SPDX-License-Identifier: GPL-2.0-only
#pragma once

#include <cstdint>
#include <filesystem>
#include <vector>

namespace rb_blitz::fs {

struct DlcFolderEntry {
  std::filesystem::path name;
  std::filesystem::file_time_type modified;
  std::uintmax_t size;
  std::filesystem::file_type type;
  bool operator==(const DlcFolderEntry&) const = default;
};

using DlcFolderSnapshot = std::vector<DlcFolderEntry>;

}  // namespace rb_blitz::fs
