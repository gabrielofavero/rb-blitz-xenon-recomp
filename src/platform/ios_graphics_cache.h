// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include <filesystem>

namespace rb_blitz::platform {
// Returns the root used by both preparation and the renderer, or the original
// cache root if persistent storage cannot be prepared.
std::filesystem::path PrepareIOSGraphicsCache(const std::filesystem::path& user_root,
                                              const std::filesystem::path& cache_root);
}
