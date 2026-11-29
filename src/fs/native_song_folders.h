// SPDX-License-Identifier: GPL-2.0-only
#pragma once

#include <filesystem>
#include <stop_token>
#include <vector>

#include "fs/dlc_library.h"

namespace rb_blitz::fs {

// Prepared packages have stable guest names and immutable asset generations.
// The caller publishes them with the library's normal content-source snapshot.
void AppendNativeSongFolders(const std::vector<std::filesystem::path>& roots,
                             const std::filesystem::path& cache,
                             LibraryScanResult& library, bool retry_rejected = false,
                             std::stop_token stop = {}, bool deep_refresh = false);

}  // namespace rb_blitz::fs
