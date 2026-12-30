// SPDX-License-Identifier: GPL-2.0-only
#pragma once

#include <cstdint>
#include <filesystem>
#include <optional>
#include <stop_token>
#include <string>
#include <string_view>
#include <vector>

namespace rb_blitz::fs {

struct NativePs3Song {
  std::string key;
  std::filesystem::path midi;
  std::filesystem::path mogg;
  std::filesystem::path artwork;
  std::string record;
  std::string group;
  std::filesystem::path rap_directory;
  std::vector<std::filesystem::path> fallback_raps;
  // Other extracted formats can reuse normalization with plain v10 audio only.
  std::optional<std::string_view> rb4_layout;
  uint32_t* streamed_offset = nullptr;
  bool* recovered_tail = nullptr;
};

struct NativePs3Pack {
  std::filesystem::path metadata;
  std::vector<NativePs3Song> songs;
  std::vector<std::string> rejected;
};

// Looks for decrypted PS3 song sources under songs/songs.dta. A non-PS3 directory
// returns no result and leaves error empty. Rejects unproven platform dependencies.
std::optional<NativePs3Pack> ReadNativePs3Pack(const std::filesystem::path& package_root,
                                             std::string& error, std::string_view group = {},
                                             const std::filesystem::path& rap_directory = {});

// Writes a single normalized song into caller-owned staging for later publication.
bool PrepareNativePs3Song(const NativePs3Song& song, const std::filesystem::path& staging_root,
                          std::string_view guest_key, uint32_t song_id, std::string& error,
                          std::stop_token stop = {});

}  // namespace rb_blitz::fs
