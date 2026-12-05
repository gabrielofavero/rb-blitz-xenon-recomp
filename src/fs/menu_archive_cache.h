// SPDX-License-Identifier: GPL-2.0-only
#pragma once

#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>

namespace rb_blitz::fs {

class FileLock;

class MenuArchiveCache {
 public:
  MenuArchiveCache();
  ~MenuArchiveCache();

  bool Prepare(const std::filesystem::path& cache_root, uint32_t process_id, std::string* error);
  const std::filesystem::path& directory() const { return directory_; }

  // Call after the title has released its files. After a crash the next launch prunes the archive.
  void Close();

 private:
  std::filesystem::path directory_;
  std::unique_ptr<FileLock> lease_;
};

}  // namespace rb_blitz::fs
