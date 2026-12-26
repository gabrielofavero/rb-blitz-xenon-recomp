// SPDX-License-Identifier: GPL-2.0-only
#pragma once

#include <fstream>
#include <iomanip>
#include <locale>
#include <map>
#include <sstream>

#include "fs/atomic_file.h"
#include "fs/dlc_layout.h"
#include "library/song_management.h"
#include "util/sha256.h"

namespace rb_blitz::library {

struct PackageFileStamp {
  uint64_t size;
  uint64_t write_time;

  bool operator==(const PackageFileStamp&) const = default;
};

// The live scanner supplies the path and native alias. A cache record can only
// supply metadata for one of those paths after its current file stamp matches.
class SongCatalogCache {
 public:
  bool Load(const std::filesystem::path& path) {
    entries_.clear();
    std::ifstream input(path, std::ios::binary | std::ios::ate);
    if (!input) return false;
    const auto length = input.tellg();
    if (length <= 0 || length > kMaxBytes) return false;
    std::string bytes(static_cast<std::size_t>(length), '\0');
    if (!input.seekg(0) || !input.read(bytes.data(), static_cast<std::streamsize>(bytes.size())))
      return false;
    const auto body_offset = util::kSha256HexSize + 1;
    if (bytes.size() <= body_offset || bytes[body_offset - 1] != '\n') return false;
    const auto body = std::string_view(bytes).substr(body_offset);
    if (util::HashHex(body) != std::string_view(bytes).substr(0, body_offset - 1)) return false;

    std::istringstream records{std::string(body)};
    records.imbue(std::locale::classic());
    std::string magic;
    std::size_t count = 0;
    if (!(records >> magic >> count) || magic != kMagic || count > kMaxEntries) return false;
    std::map<std::string, Record> loaded;
    std::size_t total_songs = 0;
    for (std::size_t i = 0; i < count; ++i) {
      std::string key;
      Record entry{};
      std::size_t songs = 0;
      auto& package = entry.package;
      if (!(records >> std::quoted(key) >> entry.stamp.size >> entry.stamp.write_time >>
            package.identity >> std::quoted(package.name) >> songs) ||
          key.empty() || !entry.stamp.size || !entry.stamp.write_time ||
          package.identity.size() != util::kSha256HexSize ||
          package.identity.find_first_not_of("0123456789abcdef") != std::string::npos ||
          !songs || songs > kMaxEntries - total_songs) return false;
      total_songs += songs;
      for (std::size_t j = 0; j < songs; ++j) {
        Song song;
        if (!(records >> std::quoted(song.key) >> std::quoted(song.title) >>
              std::quoted(song.artist) >> std::quoted(song.stream) >> song.guest_id)) return false;
        song.identity = DlcSongIdentity(package.identity, song.key);
        if (song.identity.empty()) return false;
        package.songs.push_back(std::move(song));
      }
      if (!loaded.emplace(std::move(key), std::move(entry)).second) return false;
    }
    records >> std::ws;
    if (!records.eof()) return false;
    entries_ = std::move(loaded);
    return true;
  }

  std::optional<Package> Find(const std::filesystem::path& path, PackageFileStamp stamp) const {
    const auto found = entries_.find(fs::LibraryRootKey(path));
    if (found == entries_.end() || found->second.stamp != stamp) return std::nullopt;
    auto package = found->second.package;
    package.path = path;
    return package;
  }

  void Add(PackageFileStamp stamp, const Package& package) {
    if (!stamp.size || !stamp.write_time || package.extracted ||
        !package.original_folder.empty() || package.songs.empty()) return;
    entries_.insert_or_assign(fs::LibraryRootKey(package.path), Record{stamp, package});
  }

  std::size_t Size() const { return entries_.size(); }

  bool Save(const std::filesystem::path& path, std::string* error) const {
    std::ostringstream records;
    records.imbue(std::locale::classic());
    records << kMagic << '\n' << entries_.size() << '\n';
    std::size_t total_songs = 0;
    // Keep the original metadata bytes, including legacy DTA encodings.
    for (const auto& [key, record] : entries_) {
      const auto& package = record.package;
      total_songs += package.songs.size();
      records << std::quoted(key) << ' ' << record.stamp.size << ' ' << record.stamp.write_time
              << ' ' << package.identity << ' ' << std::quoted(package.name) << ' '
              << package.songs.size() << '\n';
      for (const auto& song : package.songs) {
        records << std::quoted(song.key) << ' ' << std::quoted(song.title) << ' '
                << std::quoted(song.artist) << ' ' << std::quoted(song.stream) << ' '
                << song.guest_id << '\n';
      }
    }
    const auto body = std::move(records).str();
    if (entries_.size() > kMaxEntries || total_songs > kMaxEntries ||
        body.size() + util::kSha256HexSize + 1 > kMaxBytes) {
      if (error) *error = "song catalog exceeds the cache limit";
      return false;
    }
    return fs::WriteAtomic(path, util::HashHex(body) + '\n' + body, error);
  }

 private:
  static constexpr std::string_view kMagic = "RBBSONGCAT1";
  static constexpr std::streamoff kMaxBytes = 32 * 1024 * 1024;
  static constexpr std::size_t kMaxEntries = 150000;

  struct Record {
    PackageFileStamp stamp;
    Package package;
  };

  std::map<std::string, Record> entries_;
};

}  // namespace rb_blitz::library
