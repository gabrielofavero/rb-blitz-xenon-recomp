// SPDX-License-Identifier: GPL-2.0-only
#include "fs/native_song_pkg.h"

#include <algorithm>
#include <array>
#include <cstdio>
#include <fstream>
#include <map>
#include <utility>

#include <excrypt.h>

namespace rb_blitz::fs {
namespace {

constexpr uint32_t kMagic = 0x7f504b47;
constexpr uint16_t kFinalized = 0x8000;
constexpr uint16_t kPs3 = 1;
constexpr size_t kHeaderSize = 0x80;
constexpr size_t kDigestSize = 0x40;
constexpr size_t kRecordSize = 0x20;
constexpr size_t kMaxEntries = 16384;
constexpr size_t kMaxNameSize = 256;
constexpr size_t kMaxMetadataSize = 1024 * 1024;
constexpr size_t kMaxMetadataEntries = 128;
constexpr uint64_t kMaxPackageSize = 4ULL * 1024 * 1024 * 1024;
constexpr size_t kBlockSize = 16;
constexpr size_t kChunkSize = 64 * 1024;

// PS3 outer package CTR key. Asset-level protection uses a separate format.
constexpr std::array<uint8_t, kBlockSize> kPs3PackageKey{
    0x2e, 0x7b, 0x71, 0xd7, 0xc9, 0xc9, 0xa1, 0x4e,
    0xa3, 0x22, 0x1f, 0x18, 0x88, 0x28, 0xb8, 0xf8};

const EXCRYPT_AES_STATE& PackageAes() {
  // ExCrypt's AES-NI schedule uses aligned loads/stores.
  struct alignas(kBlockSize) AlignedSchedule {
    EXCRYPT_AES_STATE key;
  };
  static const auto schedule = [] {
    AlignedSchedule result{};
    ExCryptAesKey(&result.key, kPs3PackageKey.data());
    return result;
  }();
  return schedule.key;
}

uint64_t Big(std::span<const uint8_t> bytes) {
  uint64_t value = 0;
  for (const auto byte : bytes) value = (value << 8) | byte;
  return value;
}

bool InRange(uint64_t offset, uint64_t size, uint64_t end) {
  return offset <= end && size <= end - offset;
}

bool Fail(std::string& error, std::string message) {
  error = std::move(message);
  return false;
}

std::string Lower(std::string name) {
  for (auto& byte : name) {
    if (byte >= 'A' && byte <= 'Z') byte += 'a' - 'A';
  }
  return name;
}

bool IdByte(unsigned char c) {
  return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
         (c >= '0' && c <= '9') || c == '_' || c == '-';
}

bool SafeName(std::string_view name) {
  if (name.empty() || std::ranges::any_of(name, [](unsigned char c) {
        return c < 32 || c >= 127 || std::string_view("<>:\"\\|?*~").contains(c);
      })) {
    return false;
  }
  while (true) {
    const auto slash = name.find('/');
    const auto component = name.substr(0, slash);
    if (component.empty() || component.back() == '.' || component.back() == ' ') return false;
    auto stem = component.substr(0, component.find('.'));
    while (!stem.empty() && stem.back() == ' ') stem.remove_suffix(1);
    const auto folded = Lower(std::string(stem));
    if (folded == "con" || folded == "prn" || folded == "aux" || folded == "nul" ||
        (folded.size() == 4 && (folded.starts_with("com") || folded.starts_with("lpt")) &&
         folded.back() >= '0' && folded.back() <= '9')) {
      return false;
    }
    if (slash == std::string_view::npos) return true;
    name.remove_prefix(slash + 1);
  }
}

bool ReadAt(std::ifstream& stream, uint64_t offset, std::span<uint8_t> destination) {
  if (destination.empty()) return true;
  stream.clear();
  stream.seekg(static_cast<std::streamoff>(offset));
  return static_cast<bool>(stream.read(reinterpret_cast<char*>(destination.data()),
                                       static_cast<std::streamsize>(destination.size())));
}

void AddCounter(std::array<uint8_t, kBlockSize>& counter, uint64_t value) {
  for (auto byte = counter.rbegin(); value && byte != counter.rend(); ++byte) {
    value += *byte;
    *byte = static_cast<uint8_t>(value);
    value >>= 8;
  }
}

std::FILE* CreateStageFile(const std::filesystem::path& destination) {
#ifdef _WIN32
  std::FILE* stream = nullptr;
  _wfopen_s(&stream, destination.c_str(), L"wbx");
  return stream;
#else
  return std::fopen(destination.c_str(), "wbx");
#endif
}

}  // namespace

struct NativeSongPkg::Input {
  std::ifstream stream;
  uint64_t data_offset = 0;
  uint64_t data_size = 0;
  bool finalized = false;
  std::array<uint8_t, kBlockSize> iv{};
  EXCRYPT_SHA_STATE debug_seed{};

  void SetCipher(std::span<const uint8_t> header, bool is_finalized) {
    finalized = is_finalized;
    if (finalized) {
      std::ranges::copy(header.subspan(0x70, kBlockSize), iv.begin());
    } else {
      // Both halves of the QA digest are repeated in the SHA-1 block input.
      // Cache the state after the shared prefix so seeks only hash the index.
      std::array<uint8_t, 56> prefix{};
      const auto digest = header.subspan(0x60, 16);
      std::ranges::copy(digest.first(8), prefix.begin());
      std::ranges::copy(digest.first(8), prefix.begin() + 8);
      std::ranges::copy(digest.last(8), prefix.begin() + 16);
      std::ranges::copy(digest.last(8), prefix.begin() + 24);
      ExCryptShaInit(&debug_seed);
      ExCryptShaUpdate(&debug_seed, prefix.data(), prefix.size());
    }
  }

  // The cipher position is relative to the data region. An entry may start or
  // end mid-block, and a caller can read an arbitrary slice of that entry.
  bool Read(uint64_t position, std::span<uint8_t> bytes) {
    if (!InRange(position, bytes.size(), data_size) ||
        !ReadAt(stream, data_offset + position, bytes)) {
      return false;
    }
    uint64_t block = position / kBlockSize;
    size_t skip = position % kBlockSize;
    auto counter = iv;
    AddCounter(counter, block);
    const auto* aes = finalized ? &PackageAes() : nullptr;
    while (!bytes.empty()) {
      std::array<uint8_t, kBlockSize> mask;
      if (aes) {
        ExCryptAesEcb(aes, counter.data(), mask.data(), 1);
        AddCounter(counter, 1);
      } else {
        std::array<uint8_t, 8> index;
        for (size_t i = 0; i < index.size(); ++i) {
          index[index.size() - 1 - i] = static_cast<uint8_t>(block >> (8 * i));
        }
        auto sha = debug_seed;
        ExCryptShaUpdate(&sha, index.data(), index.size());
        ExCryptShaFinal(&sha, mask.data(), mask.size());
        ++block;
      }
      const size_t count = std::min(bytes.size(), kBlockSize - skip);
      for (size_t i = 0; i < count; ++i) bytes[i] ^= mask[i + skip];
      bytes = bytes.subspan(count);
      skip = 0;
    }
    return true;
  }
};

NativeSongPkg::NativeSongPkg() : input_(std::make_unique<Input>()) {}
NativeSongPkg::~NativeSongPkg() = default;
NativeSongPkg::NativeSongPkg(NativeSongPkg&&) noexcept = default;
NativeSongPkg& NativeSongPkg::operator=(NativeSongPkg&&) noexcept = default;

std::optional<NativeSongPkg> NativeSongPkg::Open(const std::filesystem::path& path,
                                                 std::string& error, std::stop_token stop) {
  error.clear();
  const auto reject = [&](std::string reason) -> std::optional<NativeSongPkg> {
    error = std::move(reason);
    return std::nullopt;
  };
  if (stop.stop_requested()) return reject("PS3 PKG indexing cancelled");

  std::error_code status_error;
  if (!std::filesystem::is_regular_file(std::filesystem::symlink_status(path, status_error)) ||
      status_error) {
    return reject("PS3 PKG is not a regular file");
  }
  NativeSongPkg package;
  auto& input = *package.input_;
  input.stream.open(path, std::ios::binary | std::ios::ate);
  const auto length = input.stream.tellg();
  if (length < static_cast<std::streamoff>(kHeaderSize) ||
      length > static_cast<std::streamoff>(kMaxPackageSize)) {
    return reject("unreadable or oversized PS3 PKG");
  }
  const uint64_t file_size = static_cast<uint64_t>(length);
  std::array<uint8_t, kHeaderSize> header;
  if (!ReadAt(input.stream, 0, header) || Big(std::span{header}.first(4)) != kMagic) {
    return reject("invalid PS3 PKG signature");
  }
  const auto field = [&](size_t offset, size_t width) {
    return Big(std::span{header}.subspan(offset, width));
  };
  const auto revision = field(4, 2);
  if ((revision != 0 && revision != kFinalized) || field(6, 2) != kPs3) {
    return reject("unsupported platform or revision in PS3 PKG");
  }
  package.finalized_ = revision == kFinalized;
  input.data_offset = field(0x20, 8);
  input.data_size = field(0x28, 8);
  const auto metadata_offset = field(8, 4);
  const auto metadata_count = field(0x0c, 4);
  const auto metadata_size = field(0x10, 4);
  const auto entry_count = field(0x14, 4);
  if (field(0x18, 8) != file_size || !InRange(input.data_offset, input.data_size, file_size) ||
      metadata_offset < kHeaderSize + kDigestSize || metadata_size < kDigestSize ||
      metadata_size > kMaxMetadataSize || metadata_count > kMaxMetadataEntries ||
      !InRange(metadata_offset, metadata_size, input.data_offset) || entry_count == 0 ||
      entry_count > kMaxEntries || entry_count * kRecordSize > input.data_size) {
    return reject("invalid PS3 PKG header ranges or counts");
  }
  const auto identifier = std::span{header}.subspan(0x30, 0x30);
  const auto id_end = std::ranges::find(identifier, 0);
  if (id_end == identifier.begin() || !std::all_of(identifier.begin(), id_end, IdByte) ||
      !std::all_of(id_end, identifier.end(), [](uint8_t value) { return value == 0; })) {
    return reject("invalid PS3 PKG content ID");
  }
  package.content_id_.assign(identifier.begin(), id_end);

  const auto metadata_end = metadata_offset + metadata_size - kDigestSize;
  uint64_t cursor = metadata_offset;
  for (uint64_t i = 0; i < metadata_count; ++i) {
    std::array<uint8_t, 8> item;
    if (!InRange(cursor, item.size(), metadata_end) || !ReadAt(input.stream, cursor, item)) {
      return reject("invalid PS3 PKG metadata header");
    }
    cursor += item.size();
    const auto size = Big(std::span{item}.last(4));
    if (!InRange(cursor, size, metadata_end)) return reject("invalid PS3 PKG metadata range");
    cursor += size;
  }

  input.SetCipher(header, package.finalized_);
  std::vector<uint8_t> index(static_cast<size_t>(entry_count) * kRecordSize);
  if (!input.Read(0, index)) return reject("unreadable PS3 PKG item table");
  EXCRYPT_SHA_STATE index_hash;
  ExCryptShaInit(&index_hash);
  ExCryptShaUpdate(&index_hash, header.data(), static_cast<uint32_t>(header.size()));
  ExCryptShaUpdate(&index_hash, index.data(), static_cast<uint32_t>(index.size()));
  package.entries_.reserve(static_cast<size_t>(entry_count));
  struct IndexedPath {
    std::string spelling;
    bool directory;
  };
  std::map<std::string, IndexedPath, std::less<>> names;
  std::vector<std::pair<uint64_t, uint64_t>> ranges;
  ranges.reserve(static_cast<size_t>(entry_count) * 2);
  for (size_t i = 0; i < entry_count; ++i) {
    if (stop.stop_requested()) return reject("PS3 PKG indexing cancelled");
    const auto record = std::span{index}.subspan(i * kRecordSize, kRecordSize);
    const auto name_offset = Big(record.first(4));
    const auto name_size = Big(record.subspan(4, 4));
    const auto data_offset = Big(record.subspan(8, 8));
    const auto data_size = Big(record.subspan(16, 8));
    const auto flags = Big(record.subspan(24, 4));
    const auto type = flags & 0xff;
    const bool directory = type == 4;
    if ((flags & ~0x800000ffULL) != 0 || (type < 1 || type > 4) || Big(record.last(4))) {
      return reject("unsupported PS3 PKG item type");
    }
    if (name_size == 0 || name_size > kMaxNameSize || name_offset < index.size() ||
        !InRange(name_offset, name_size, input.data_size) ||
        !InRange(data_offset, data_size, input.data_size) ||
        (directory && data_size != 0) || (data_size != 0 && data_offset < index.size())) {
      return reject("invalid PS3 PKG item range");
    }
    std::array<uint8_t, kMaxNameSize> buffer;
    const auto name_bytes = std::span{buffer}.first(static_cast<size_t>(name_size));
    if (!input.Read(name_offset, name_bytes)) return reject("unreadable PS3 PKG item name");
    ExCryptShaUpdate(&index_hash, name_bytes.data(), static_cast<uint32_t>(name_bytes.size()));
    const auto name_end = std::ranges::find(name_bytes, 0);
    if (!std::all_of(name_end, name_bytes.end(), [](uint8_t value) { return value == 0; })) {
      return reject("invalid PS3 PKG item name padding");
    }
    std::string_view name(reinterpret_cast<const char*>(name_bytes.data()),
                          static_cast<size_t>(name_end - name_bytes.begin()));
    // Some older custom PKG writers prefix a single slash on every name.
    if (name.starts_with('/')) name.remove_prefix(1);
    if (!SafeName(name)) return reject("unsafe PS3 PKG item path");
    std::string spelling(name);
    if (!names.emplace(Lower(spelling), IndexedPath{spelling, directory}).second) {
      return reject("duplicate PS3 PKG item path");
    }
    ranges.emplace_back(name_offset, name_offset + name_size);
    if (directory) continue;
    if (data_size != 0) ranges.emplace_back(data_offset, data_offset + data_size);
    NativeSongPkgEntry entry;
    entry.name = std::move(spelling);
    entry.size = data_size;
    entry.index_ = package.entries_.size();
    entry.offset_ = data_offset;
    package.entries_.push_back(std::move(entry));
  }

  std::string_view previous_key;
  std::string_view previous_spelling;
  for (const auto& [key, path_entry] : names) {
    // Adjacent sorted entries with a common parent must agree on its spelling,
    // even when the package does not list an explicit directory record.
    const auto common = std::ranges::mismatch(key, previous_key).in1 - key.begin();
    const auto parent_end = std::string_view(key).substr(0, common).rfind('/');
    if (parent_end != std::string_view::npos &&
        std::string_view(path_entry.spelling).substr(0, parent_end) !=
            previous_spelling.substr(0, parent_end)) {
      return reject("conflicting PS3 PKG item paths");
    }
    previous_key = key;
    previous_spelling = path_entry.spelling;
    for (size_t slash = key.find('/'); slash != std::string::npos; slash = key.find('/', slash + 1)) {
      const auto parent = names.find(std::string_view(key).substr(0, slash));
      if (parent != names.end() && (!parent->second.directory ||
          parent->second.spelling != std::string_view(path_entry.spelling).substr(0, slash))) {
        return reject("conflicting PS3 PKG item paths");
      }
    }
  }
  std::ranges::sort(ranges);
  ExCryptShaFinal(&index_hash, package.index_digest_.data(),
                  static_cast<uint32_t>(package.index_digest_.size()));
  for (size_t i = 1; i < ranges.size(); ++i) {
    if (ranges[i].first < ranges[i - 1].second) return reject("overlapping PS3 PKG item ranges");
  }
  return package;
}

const NativeSongPkgEntry* NativeSongPkg::CheckedEntry(const NativeSongPkgEntry& entry) const {
  if (!input_ || entry.index_ >= entries_.size()) return nullptr;
  const auto& indexed = entries_[entry.index_];
  return indexed.name == entry.name && indexed.size == entry.size && indexed.offset_ == entry.offset_
             ? &indexed : nullptr;
}

bool NativeSongPkg::Read(const NativeSongPkgEntry& entry, uint64_t offset,
                         std::span<uint8_t> destination, std::string& error) {
  error.clear();
  if (!CheckedEntry(entry) || !InRange(offset, destination.size(), entry.size)) {
    return Fail(error, "invalid read range for PS3 PKG item");
  }
  if (!input_->Read(entry.offset_ + offset, destination)) {
    return Fail(error, "unreadable PS3 PKG item payload");
  }
  return true;
}

bool NativeSongPkg::Stage(const NativeSongPkgEntry& entry, const std::filesystem::path& destination,
                          std::string& error, std::stop_token stop) {
  error.clear();
  if (!CheckedEntry(entry)) return Fail(error, "unknown PS3 PKG item");
  if (stop.stop_requested()) return Fail(error, "PS3 PKG staging cancelled");
  auto* stream = CreateStageFile(destination);
  if (!stream) return Fail(error, "could not create new staging file for PS3 PKG item");

  std::array<uint8_t, kChunkSize> buffer;
  for (uint64_t position = 0; position < entry.size;) {
    if (stop.stop_requested()) {
      error = "PS3 PKG staging cancelled";
      break;
    }
    const auto count = static_cast<size_t>(std::min<uint64_t>(buffer.size(), entry.size - position));
    if (!Read(entry, position, std::span{buffer}.first(count), error)) break;
    if (std::fwrite(buffer.data(), 1, count, stream) != count) {
      error = "could not write staging file for PS3 PKG item";
      break;
    }
    position += count;
  }
  const bool closed = std::fclose(stream) == 0;
  if (!closed && error.empty()) error = "could not close staging file for PS3 PKG item";
  if (stop.stop_requested() && error.empty()) error = "PS3 PKG staging cancelled";
  if (!error.empty()) {
    std::error_code ec;
    std::filesystem::remove(destination, ec);
    return false;
  }
  return true;
}

}  // namespace rb_blitz::fs
