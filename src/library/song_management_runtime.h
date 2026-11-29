// SPDX-License-Identifier: GPL-2.0-only
#pragma once

#include "library/song_management.h"

namespace rb_blitz::library {

// Reads and validates one installed package using the same metadata paths as
// discovery. Call from a worker when inspecting or revalidating a package.
std::optional<Package> ReadPackage(const std::filesystem::path& path);
void RecordPackageInstall(const std::filesystem::path& path);

}  // namespace rb_blitz::library
