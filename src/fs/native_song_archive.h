// SPDX-License-Identifier: GPL-2.0-only
#pragma once

#include <filesystem>
#include <stop_token>
#include <string>

namespace rb_blitz::fs {

// Check the bounded archive index for assets whose preparation rules changed.
bool NativeSongArchiveNeedsRepreparation(const std::filesystem::path& archive);

// Stage the selected song sidecars under a new private destination.
// The caller owns the staging path and discards it on failure.
bool StageNativeSongArchive(const std::filesystem::path& archive,
                            const std::filesystem::path& destination,
                            std::string& error, std::stop_token stop = {});

}  // namespace rb_blitz::fs
