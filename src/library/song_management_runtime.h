// SPDX-License-Identifier: GPL-2.0-only
#pragma once

#include <chrono>
#include <cstdint>

#include "library/song_management.h"

namespace rb_blitz::fs { class PackageView; }
namespace rb_blitz::shell_music { struct PackageMusicFacts; }

namespace rb_blitz::library {

struct PackageReadTiming {
  std::chrono::steady_clock::duration mount{};
  std::chrono::steady_clock::duration metadata{};
  std::chrono::steady_clock::duration charts{};
  uint64_t package_opens = 0;
  uint64_t header_reopens = 0;
  uint64_t metadata_reads = 0;
  uint64_t chart_opens = 0;
  uint64_t chart_bytes = 0;
};

// Reads and validates one installed package using the same metadata paths as
// discovery. Call from a worker when inspecting or revalidating a package.
std::optional<Package> ReadPackage(const std::filesystem::path& path,
                                   PackageReadTiming* timing = nullptr,
                                   shell_music::PackageMusicFacts* music = nullptr);

// Uses previously read metadata and the already mounted package. Chart reads
// are synchronous, so callers should use this from a worker.
std::string ReadPackageIdentity(fs::PackageView& view, std::span<const uint8_t> metadata);
void RecordPackageInstall(const std::filesystem::path& path);

}  // namespace rb_blitz::library
