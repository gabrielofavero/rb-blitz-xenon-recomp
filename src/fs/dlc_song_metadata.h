// SPDX-License-Identifier: GPL-2.0-only
#pragma once

#include <filesystem>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

#include <rex/filesystem/file_system.h>
#include <rex/filesystem/mount_validation.h>
#include "hooks/menu_music_metadata.h"

namespace rb_blitz::fs {

// Live source bindings only. Cache manifests never supply a host path.
bool BindStreamedAudio(const std::filesystem::path& package, const std::filesystem::path& source,
                       uint32_t offset);
std::shared_ptr<const rex::filesystem::HostFileTail> StreamedAudio(const std::filesystem::path& package);

// Bytes from unambiguous metadata candidates in one validated mount.
class ValidatedSongMetadata {
 public:
  void Remember(std::string_view path, std::vector<uint8_t> bytes);
  std::span<const uint8_t> Find(std::string_view exact_path, uint64_t size) const;

 private:
  struct Entry {
    std::string path;
    std::vector<uint8_t> bytes;
  };
  std::vector<Entry> entries_;
};

/** A read-only package mounted in an isolated SDK filesystem. The descriptor can
 * be mounted in the title filesystem after host discovery; publication validates
 * that new provider independently before guest access.
 */
class PackageView {
 public:
  PackageView(std::unique_ptr<rex::filesystem::IFileSystem> files,
              rex::filesystem::MountEntry mount,
              std::shared_ptr<std::vector<rex::filesystem::MountValidationNode>> nodes,
              std::shared_ptr<const ValidatedSongMetadata> metadata = {})
      : files_(std::move(files)), mount_(std::move(mount)), nodes_(std::move(nodes)),
        metadata_(std::move(metadata)) {}
  rex::filesystem::IFileSystem& Files() const { return *files_; }
  const rex::filesystem::MountEntry& Mount() const { return mount_; }
  std::span<const rex::filesystem::MountValidationNode> Nodes() const { return *nodes_; }
  std::span<const uint8_t> ValidatedMetadata(const rex::filesystem::FileStat& entry) const;
  std::string Path(std::string_view relative) const;
 private:
  std::unique_ptr<rex::filesystem::IFileSystem> files_;
  rex::filesystem::MountEntry mount_;
  std::shared_ptr<std::vector<rex::filesystem::MountValidationNode>> nodes_;
  std::shared_ptr<const ValidatedSongMetadata> metadata_;
};

std::unique_ptr<PackageView> MountPackage(const std::string& mount_path,
                                         const std::filesystem::path& package,
                                         std::error_code& ec, bool metadata_scan = false);

std::vector<shell_music::SongMetadata> ReadDeviceSongMetadata(
    PackageView& package, std::vector<uint8_t>* source_bytes = nullptr);

/** Checks every exact metadata node, including duplicate and case-variant names. */
bool IsSafeSongContent(const rex::filesystem::IMountValidationView& view, std::string* reason,
                       ValidatedSongMetadata* metadata = nullptr);

}  // namespace rb_blitz::fs
