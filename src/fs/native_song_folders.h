// SPDX-License-Identifier: GPL-2.0-only
#pragma once

#include <cstdint>
#include <filesystem>
#include <functional>
#include <stop_token>
#include <vector>

#include "fs/dlc_library.h"

namespace rb_blitz::fs {

struct NativeSongScanObserver {
  std::function<void(uint32_t scanned, uint32_t total)> progress;
  std::function<void(const std::filesystem::path&)> prepared;
  const DlcInventory* inventory = nullptr;
  uint32_t workers = 1;
  std::function<bool(const std::filesystem::path&, const std::filesystem::path&, uint32_t)> bind_audio;
  std::function<void(size_t)> index_hits;
};

// Used by speculative music discovery and indexed format dispatch. The
// default container scanner always checks headers independently of names.
bool IsNativeSongAssetPath(const std::filesystem::path& path);

// Prepared packages have stable guest names and immutable asset generations.
// The caller publishes them with the library's normal content-source snapshot.
void AppendNativeSongFolders(const std::vector<std::filesystem::path>& roots,
                             const std::filesystem::path& cache,
                             LibraryScanResult& library, bool retry_rejected = false,
                             std::stop_token stop = {}, bool deep_refresh = false,
                             const NativeSongScanObserver& observer = {});

}  // namespace rb_blitz::fs
