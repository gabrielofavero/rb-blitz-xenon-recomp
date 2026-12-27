// SPDX-License-Identifier: GPL-2.0-only
#pragma once

#include <cstddef>
#include <map>
#include <span>
#include <string>

namespace rb_blitz::library {

struct Song;

struct SongVersion {
  // Group numbers and preference are relative to a single catalog generation.
  size_t group;
  size_t preference;
};

using SongVersionIndex = std::map<std::string, SongVersion, std::less<>>;

SongVersionIndex IndexSongVersions(std::span<const Song* const> songs);

}  // namespace rb_blitz::library
