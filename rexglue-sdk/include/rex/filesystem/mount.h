/**
 * @file        filesystem/mount.h
 *
 * @copyright   Copyright (c) 2026 Tom Clay <tomc@tctechstuff.com>
 *              All rights reserved.
 *
 * @license     BSD 3-Clause License
 *              See LICENSE file in the project root for full license text.
 */

#pragma once

#include <filesystem>
#include <memory>
#include <string>
#include <vector>

#include <rex/bit.h>
#include <rex/filesystem/file_open.h>
#include <rex/filesystem/mount_validation.h>
#include <rex/filesystem/file_system_error.h>
#include <rex/types.h>

namespace rex::filesystem {

using rex::HasFlags;
using rex::operator|;
using rex::operator&;
using rex::operator^;
using rex::operator~;
using rex::operator|=;
using rex::operator&=;
using rex::operator^=;

enum class ProviderType : u8 {
  kHostDirectory,
  kSTFS,      /**< An STFS or SVOD package file, detected from the header. */
  kDiscImage, /**< A GDFX disc image. */
  kNull,      /**< Answers a fixed list of paths with empty files. */
  kOverlay,   /**< A read-only host source merged over an existing mount. */
};

enum class MountFlags : u8 {
  kNone = 0,     /**< Read only. */
  kWritable = 1, /**< Writes, creation and deletion are allowed. */
  kMetadataScan = 2, /**< Resolve large STFS files on first read or view. */
};

/** Immutable composition policy, copied when mounted. Paths use guest case and separators.
 * Exclusions remove only source records. Redirects replace root-level records on both sides.
 * The base is captured at mount time and remains alive after its mount name is removed.
 */
struct OverlayMountOptions {
  std::string base_path;
  std::vector<std::string> excluded_source_paths;
  std::filesystem::path redirect_root;
  std::vector<std::string> redirected_paths;
  /** Optional synchronous diagnostics. Must not throw or reenter the mount table. */
  void (*observe)(std::string_view path, bool open, Access access, FileSystemError error) = nullptr;
};

/** Append a slice of a host file to one read-only file in a directory mount.
 * Both paths are supplied by the host. The guest cannot redirect the slice. */
struct HostFileTail {
  std::filesystem::path relative_path;
  std::filesystem::path source;
  u64 offset;
  u64 source_size;
  std::filesystem::file_time_type modified;
};

struct MountEntry {
  std::string path; /**< Guest mount path, such as \\Device\\Cdrom0. */
  ProviderType type = ProviderType::kHostDirectory;
  std::filesystem::path source; /**< Host folder or container file, empty for kNull. */
  MountFlags flags = MountFlags::kNone;
  std::vector<std::string> null_paths; /**< Paths the null provider answers. */
  std::shared_ptr<const OverlayMountOptions> overlay = {}; /**< Required for kOverlay. */
  std::shared_ptr<const MountValidator> validator = {}; /**< Runs before this mount is published. */
  std::shared_ptr<const HostFileTail> tail = {};
};

}  // namespace rex::filesystem

template <>
inline constexpr bool rex::is_flags_enum<rex::filesystem::MountFlags> = true;
