// SPDX-License-Identifier: GPL-2.0-only
#pragma once

#include <cstdint>
#include <filesystem>
#include <map>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include <rex/string/text.h>

#include "fs/dlc_song_metadata.h"
#include "fs/tree_fingerprint.h"

namespace rb_blitz::shell_music {

struct PackageMusicFiles {
  std::vector<std::string> streams;
  std::vector<std::string> artwork;
};

inline void CollectMusicFiles(const fs::PackageView& package, size_t index, size_t depth,
                              bool songs, std::vector<std::string>& out) {
  const auto nodes = package.Nodes();
  if (index >= nodes.size() || depth > (songs ? 4 : 6)) return;
  for (const auto child : nodes[index].children) {
    const auto& info = nodes[child].info;
    if (rex::HasFlags(info.attributes, rex::filesystem::FileAttributes::kDirectory)) {
      CollectMusicFiles(package, child, depth + 1, songs, out);
    } else if (songs) {
      if (info.name.size() > 5 && info.name.ends_with(".mogg"))
        out.push_back("\\" + info.path.substr(0, info.path.size() - 5));
    } else if (StreamIdentity(info.path).ends_with(".png_xbox")) {
      out.push_back("\\" + info.path);
    }
  }
}

inline PackageMusicFiles FindPackageMusicFiles(const fs::PackageView& package) {
  PackageMusicFiles files;
  const auto nodes = package.Nodes();
  if (nodes.empty()) return files;
  for (const auto index : nodes.front().children) {
    if (rex::string::utf8_equal_case(nodes[index].info.name, "songs")) {
      CollectMusicFiles(package, index, 0, true, files.streams);
      break;
    }
  }
  if (!files.streams.empty()) CollectMusicFiles(package, 0, 0, false, files.artwork);
  return files;
}

struct PackageMusicFacts {
  PackageMusicFiles files;
  std::vector<SongMetadata> metadata;
};

// The boot catalog can take facts from a store mount that has already finished.
// No reader waits for another worker or shares a mounted filesystem with it.
class ColdMusicHandoff {
 public:
  struct Record {
    uint64_t generation;
    fs::TreeFingerprint stamp;
    PackageMusicFacts facts;
  };

  void Start(std::span<const std::filesystem::path> paths) {
    std::map<std::filesystem::path, std::optional<Record>> requests;
    for (const auto& path : paths) requests.try_emplace(path.lexically_normal());
    std::lock_guard lock(mutex_);
    requests_.swap(requests);
    ++generation_;
    ready_ = 0;
  }

  void Stop() { Start({}); }

  std::optional<uint64_t> Wanted(const std::filesystem::path& path) {
    const auto key = path.lexically_normal();
    std::lock_guard lock(mutex_);
    const auto found = requests_.find(key);
    if (ready_ == kMaxReady || found == requests_.end() || found->second) return std::nullopt;
    return generation_;
  }

  void Offer(const std::filesystem::path& path, Record record) {
    if (record.facts.files.streams.empty() || record.facts.files.streams.size() > kMaxEntries ||
        record.facts.files.artwork.size() > kMaxEntries || record.facts.metadata.size() > kMaxEntries)
      return;
    size_t text_bytes = 0;
    for (const auto& stream : record.facts.files.streams) text_bytes += stream.size();
    for (const auto& asset : record.facts.files.artwork) text_bytes += asset.size();
    for (const auto& song : record.facts.metadata)
      text_bytes += song.key.size() + song.stream.size() + song.title.size() + song.artist.size() +
                    song.album.size();
    if (text_bytes > kMaxTextBytes) return;
    const auto key = path.lexically_normal();
    std::lock_guard lock(mutex_);
    if (record.generation != generation_ || ready_ == kMaxReady) return;
    const auto found = requests_.find(key);
    if (found == requests_.end() || found->second) return;
    found->second = std::move(record);
    ++ready_;
  }

  std::optional<Record> Take(const std::filesystem::path& path) {
    const auto key = path.lexically_normal();
    std::lock_guard lock(mutex_);
    const auto found = requests_.find(key);
    if (found == requests_.end()) return std::nullopt;
    auto record = std::move(found->second);
    if (record) --ready_;
    requests_.erase(found);
    return record;
  }

  template <typename Apply>
  bool ApplyIfCurrent(uint64_t generation, Apply&& apply) {
    std::lock_guard lock(mutex_);
    if (generation != generation_) return false;
    apply();
    return true;
  }

 private:
  // A full handoff only makes later lookups take their original reader route.
  static constexpr size_t kMaxReady = 128;
  static constexpr size_t kMaxEntries = 128;
  static constexpr size_t kMaxTextBytes = 32 * 1024;
  std::mutex mutex_;
  std::map<std::filesystem::path, std::optional<Record>> requests_;
  uint64_t generation_ = 0;
  size_t ready_ = 0;
};

inline ColdMusicHandoff& BootMusicHandoff() {
  static ColdMusicHandoff handoff;
  return handoff;
}

}  // namespace rb_blitz::shell_music
