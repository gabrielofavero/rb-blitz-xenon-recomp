// SPDX-License-Identifier: GPL-2.0-only
#include "fs/native_song_archive.h"

#include "fs/native_song_audio_sources.h"

#include <set>
#include <algorithm>
#include <array>
#include <cstdint>
#include <fstream>
#include <map>
#include <span>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

namespace rb_blitz::fs {
namespace {

using Bytes = std::vector<uint8_t>;
constexpr uint64_t kMaxArchiveBytes = 2ULL * 1024 * 1024 * 1024;
constexpr size_t kMaxIndexBytes = 1024 * 1024;
constexpr size_t kMaxEntries = 4096;
constexpr size_t kMaxIniBytes = 64 * 1024;

bool Fail(std::string& error, std::string explanation) {
  error = std::move(explanation);
  return false;
}

std::string Lower(std::string text) {
  for (auto& byte : text) {
    if (byte >= 'A' && byte <= 'Z') byte = static_cast<char>(byte + 'a' - 'A');
  }
  return text;
}

uint64_t Little(std::span<const uint8_t> bytes) {
  uint64_t result = 0;
  for (auto it = bytes.rbegin(); it != bytes.rend(); ++it) result = (result << 8) | *it;
  return result;
}

// SNG v1 layout and mask are specified by mdsitton/SngFileFormat. The optional
// YARGSONG wrapper matches the stream in YARG.Core at 3beb94e5. Its key schedule
// reduces modulo 256 to three coefficients, so reads depend only on the offset.
class Archive {
 public:
  bool Open(const std::filesystem::path& path, std::string& error) {
    input_.open(path, std::ios::binary | std::ios::ate);
    const auto length = input_.tellg();
    if (length < 26 || length > static_cast<std::streamoff>(kMaxArchiveBytes)) {
      return Fail(error, "unreadable or oversized song archive");
    }
    size_ = static_cast<uint64_t>(length);
    std::array<uint8_t, 24> header;
    if (!ReadAt(0, header)) return Fail(error, "truncated archive header");
    if (std::ranges::equal(std::span(header).first(8), std::string_view("YARGSONG"))) {
      header_bytes_ = header.size();
      size_ -= header_bytes_;
      const auto table = std::span(header).subspan(9);
      const unsigned stride = header[8] % 255;
      unsigned advance = 0;
      unsigned bias = 0;
      for (unsigned i = 0; i < 24; ++i) {
        const unsigned index = (i * stride) % table.size();
        advance += table[index];
        bias += table[(index + 11) % table.size()];
      }
      advance_ = static_cast<uint8_t>(advance);
      bias_ = static_cast<uint8_t>(bias);
      xor_ = static_cast<uint8_t>(advance + 80);
    }
    return true;
  }

  uint64_t Size() const { return size_; }

  bool ReadAt(uint64_t offset, std::span<uint8_t> destination) {
    if (offset > size_ || destination.size() > size_ - offset) return false;
    if (destination.empty()) return true;
    input_.seekg(static_cast<std::streamoff>(offset + header_bytes_));
    if (!input_.read(reinterpret_cast<char*>(destination.data()),
                     static_cast<std::streamsize>(destination.size()))) {
      return false;
    }
    if (header_bytes_) {
      // Using the low byte of the logical SNG offset makes wraparound explicit.
      auto position = static_cast<uint8_t>(offset);
      for (auto& byte : destination) {
        byte = static_cast<uint8_t>(byte + bias_ - position * advance_) ^ xor_;
        ++position;
      }
    }
    return true;
  }

 private:
  std::ifstream input_;
  uint64_t size_ = 0;
  uint64_t header_bytes_ = 0;
  uint8_t advance_ = 0;
  uint8_t bias_ = 0;
  uint8_t xor_ = 0;
};

struct Cursor {
  std::span<const uint8_t> remainder;

  bool Integer(size_t width, uint64_t& value) {
    if (width > remainder.size()) return false;
    value = Little(remainder.first(width));
    remainder = remainder.subspan(width);
    return true;
  }

  bool String(size_t width, size_t limit, std::string& value) {
    uint64_t size = 0;
    if (!Integer(width, size) || size > limit || size > remainder.size()) return false;
    value.assign(reinterpret_cast<const char*>(remainder.data()), static_cast<size_t>(size));
    remainder = remainder.subspan(static_cast<size_t>(size));
    return true;
  }
};

bool ReadSize(Archive& archive, uint64_t& position, uint64_t& size) {
  std::array<uint8_t, 8> length;
  if (!archive.ReadAt(position, length)) return false;
  position += length.size();
  size = Little(length);
  return size <= archive.Size() - position;
}

bool ReadIndex(Archive& archive, uint64_t& position, Bytes& data) {
  uint64_t size = 0;
  if (!ReadSize(archive, position, size) || size < 8 || size > kMaxIndexBytes) return false;
  data.resize(static_cast<size_t>(size));
  if (!archive.ReadAt(position, data)) return false;
  position += size;
  return true;
}

bool ReadMetadata(std::span<const uint8_t> section, std::string& ini) {
  Cursor cursor{section};
  uint64_t count = 0;
  if (!cursor.Integer(8, count) || count > kMaxEntries) return false;
  std::map<std::string, std::string> metadata;
  for (uint64_t i = 0; i < count; ++i) {
    std::string key;
    std::string value;
    if (!cursor.String(4, 127, key) || !cursor.String(4, 8192, value) || key.empty() ||
        !std::ranges::all_of(key, [](unsigned char c) {
          return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                 (c >= '0' && c <= '9') || c == '_' || c == '-' || c == '.';
        }) || std::ranges::any_of(value, [](unsigned char c) { return c < 32 && c != '\t'; }) ||
        !metadata.emplace(Lower(std::move(key)), std::move(value)).second) {
      return false;
    }
  }
  if (!cursor.remainder.empty()) return false;
  ini = "[song]\n";
  for (const auto& [key, value] : metadata) {
    if (ini.size() + key.size() + value.size() + 4 > kMaxIniBytes) return false;
    ini += key + " = " + value + "\n";
  }
  return true;
}

bool SafeArchivePath(std::string_view path) {
  if (path.empty() || path.back() == '/' || std::ranges::any_of(path, [](unsigned char c) {
        return c < 32 || c == 127 || std::string_view("<>:\"\\|?*").find(c) != std::string_view::npos;
      })) {
    return false;
  }
  while (!path.empty()) {
    const auto slash = path.find('/');
    const auto part = path.substr(0, slash);
    if (part.empty() || part.back() == '.' || part.back() == ' ') return false;
    if (slash == std::string_view::npos) break;
    path.remove_prefix(slash + 1);
  }
  return true;
}

struct File {
  uint64_t offset = 0;
  uint64_t bytes = 0;
};

using Files = std::map<std::string, File, std::less<>>;

bool ReadListings(std::span<const uint8_t> section, uint64_t data_start, uint64_t size,
                  Files& files) {
  Cursor cursor{section};
  uint64_t count = 0;
  if (!cursor.Integer(8, count) || !count || count > kMaxEntries) return false;
  std::vector<File> intervals;
  intervals.reserve(static_cast<size_t>(count));
  for (uint64_t i = 0; i < count; ++i) {
    std::string name;
    File item;
    if (!cursor.String(1, 255, name) || !SafeArchivePath(name) ||
        !cursor.Integer(8, item.bytes) || !cursor.Integer(8, item.offset) ||
        item.offset < data_start || item.offset > size || item.bytes > size - item.offset ||
        !files.emplace(Lower(std::move(name)), item).second) {
      return false;
    }
    if (item.bytes) intervals.push_back(item);
  }
  if (!cursor.remainder.empty()) return false;
  std::ranges::sort(intervals, {}, &File::offset);
  uint64_t end = data_start;
  for (const auto& item : intervals) {
    if (item.offset != end) return false;
    end += item.bytes;
  }
  return end == size;
}

bool CopySidecar(Archive& archive, const File& item, std::span<const uint8_t, 16> mask,
                 const std::filesystem::path& path, std::stop_token stop) {
  std::ofstream output(path, std::ios::binary);
  if (!output) return false;
  std::array<uint8_t, 64 * 1024> buffer;
  for (uint64_t done = 0; done < item.bytes;) {
    if (stop.stop_requested()) return false;
    const auto count = static_cast<size_t>(std::min<uint64_t>(buffer.size(), item.bytes - done));
    auto chunk = std::span(buffer).first(count);
    if (!archive.ReadAt(item.offset + done, chunk)) return false;
    for (size_t i = 0; i < count; ++i) {
      const uint8_t position = static_cast<uint8_t>(done + i);
      chunk[i] ^= mask[position % mask.size()] ^ position;
    }
    if (!output.write(reinterpret_cast<const char*>(chunk.data()),
                      static_cast<std::streamsize>(chunk.size()))) {
      return false;
    }
    done += count;
  }
  output.close();
  return static_cast<bool>(output);
}

Files::const_iterator FirstAvailable(const Files& files, std::span<const std::string_view> names) {
  for (const auto name : names) {
    const auto found = files.find(name);
    if (found != files.end()) return found;
  }
  return files.end();
}

constexpr std::array<std::string_view, 3> kChartNames{"notes.mid", "notes.midi", "notes.chart"};

struct SongArchiveIndex {
  std::array<uint8_t, 26> header;
  std::string ini;
  Files files;
};

bool ReadSongArchiveIndex(const std::filesystem::path& path, Archive& archive,
                          SongArchiveIndex& index, std::string& error) {
  if (!archive.Open(path, error)) return false;
  auto& header = index.header;
  if (!archive.ReadAt(0, header) ||
      !std::ranges::equal(std::span(header).first(6), std::string_view("SNGPKG"))) {
    return Fail(error, "invalid SNG archive signature");
  }
  if (Little(std::span(header).subspan(6, 4)) != 1) {
    return Fail(error, "unsupported SNG archive version");
  }
  uint64_t position = header.size();
  Bytes section;
  if (!ReadIndex(archive, position, section) || !ReadMetadata(section, index.ini)) {
    return Fail(error, "invalid SNG archive metadata");
  }
  uint64_t data_bytes = 0;
  if (!ReadIndex(archive, position, section) || !ReadSize(archive, position, data_bytes) ||
      data_bytes != archive.Size() - position ||
      !ReadListings(section, position, archive.Size(), index.files)) {
    return Fail(error, "invalid SNG archive file index or data bounds");
  }
  return true;
}

}  // namespace

bool NativeSongArchiveNeedsRepreparation(const std::filesystem::path& path) {
  Archive archive;
  SongArchiveIndex index;
  std::string error;
  if (!ReadSongArchiveIndex(path, archive, index, error)) return false;
  const auto chart = FirstAvailable(index.files, kChartNames);
  if (chart != index.files.end() && chart->first == "notes.chart") return true;
  if (index.ini.find("\npreview_start_time = ") != std::string::npos ||
      index.ini.find("\npreview_end_time = ") != std::string::npos) return true;
  return std::ranges::any_of(index.files, [](const auto& entry) {
    const auto name = std::string_view(entry.first);
    const auto stem = NativeSongAudioStemForName(name);
    return stem && (stem->role != NativeSongAudioRole::kBacking || stem->number != 0 ||
                    name.ends_with(".aiff") || name.ends_with(".aif"));
  });
}

bool StageNativeSongArchive(const std::filesystem::path& path,
                            const std::filesystem::path& destination, std::string& error,
                            std::stop_token stop) {
  error.clear();
  Archive archive;
  SongArchiveIndex index;
  if (!ReadSongArchiveIndex(path, archive, index, error)) return false;
  const auto& files = index.files;
  const auto& ini = index.ini;
  const auto mask = std::span<const uint8_t, 26>(index.header).last<16>();

  constexpr std::array<std::string_view, 3> covers{"album.png", "album.jpg", "album.jpeg"};
  constexpr uint64_t mib = 1024 * 1024;
  const auto chart = FirstAvailable(files, kChartNames);
  const auto cover = FirstAvailable(files, covers);
  if (chart == files.end()) return Fail(error, "SNG archive has no supported chart");
  const auto valid_size = [](const auto& entry, uint64_t limit) {
    return entry->second.bytes != 0 && entry->second.bytes <= limit;
  };
  if (!valid_size(chart, 8 * mib) || (cover != files.end() && !valid_size(cover, 16 * mib))) {
    return Fail(error, "invalid SNG chart or cover size");
  }
  std::set<NativeSongAudioStem> stems;
  std::vector<Files::const_iterator> selected;
  uint64_t audio_bytes = 0;
  for (auto item = files.cbegin(); item != files.cend(); ++item) {
    if (item->first.find('/') != std::string::npos) continue;
    const auto stem = NativeSongAudioStemForName(item->first);
    if (!stem) continue;
    if (!stems.insert(*stem).second) return Fail(error, "SNG has multiple files for one song stem");
    if (!valid_size(item, 256 * mib) || item->second.bytes > 512 * mib - audio_bytes) {
      return Fail(error, "SNG audio exceeds limits");
    }
    selected.push_back(item);
    audio_bytes += item->second.bytes;
  }
  if (selected.empty()) return Fail(error, "SNG archive has no supported backing mix or stems");
  selected.push_back(chart);
  if (cover != files.end()) selected.push_back(cover);

  std::error_code ec;
  if (!std::filesystem::create_directory(destination, ec)) {
    return Fail(error, "cannot create a new SNG staging directory");
  }
  for (const auto item : selected) {
    if (!CopySidecar(archive, item->second, mask, destination / item->first, stop)) {
      return Fail(error, "could not stage SNG sidecar " + item->first);
    }
  }
  auto metadata = std::ofstream(destination / "song.ini", std::ios::binary);
  if (metadata) metadata.write(ini.data(), static_cast<std::streamsize>(ini.size()));
  metadata.close();
  if (!metadata) return Fail(error, "could not stage SNG metadata");
  return true;
}

}  // namespace rb_blitz::fs
