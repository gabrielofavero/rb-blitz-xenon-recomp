// SPDX-License-Identifier: GPL-2.0-only
#include "fs/native_song_folders.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <fstream>
#include <future>
#include <mutex>
#include <limits>
#include <map>
#include <optional>
#include <random>
#include <set>
#include <span>

#include "assets/texture_codec.h"
#include "fs/native_song_archive.h"
#include "fs/native_song_audio.h"
#include "fs/native_song_audio_sources.h"
#include "fs/native_song_cache_session.h"
#include "fs/native_song_chart.h"
#include "fs/native_song_edat.h"
#include "fs/native_song_pkg.h"
#include "fs/native_song_ps3.h"
#include "fs/native_song_rb4.h"
#include "platform/image_decode.h"
#include "util/sha256.h"

namespace rb_blitz::fs {
namespace {

namespace fs = std::filesystem;
constexpr uint32_t kRockBand3Title = 0x45410914;
constexpr PackageIdentity kIdentity{kRockBand3Title, kMarketplaceContentType};
constexpr std::string_view kCacheVersion = "native-song-12";
constexpr std::string_view kTextChartCacheVersion = "native-song-chart-12";
constexpr std::string_view kStemCacheVersion = "native-song-stems-12";
// The guest caches metadata by package name. A schema revision must trigger
// rediscovery even on a warm boot, while song keys and score IDs stay stable.
constexpr std::string_view kGuestPackageSuffix = "_2";
constexpr uint64_t kCacheBudget = 4ull * 1024 * 1024 * 1024;
constexpr uint64_t kCachePressure = kCacheBudget - kCacheBudget / 8;
constexpr uint64_t kSourceAudioLimit = 256ull * 1024 * 1024;
constexpr uint64_t kImageLimit = 16ull * 1024 * 1024;
constexpr uint32_t kArtSize = 256;
constexpr size_t kDirectoryBudget = 100000;
constexpr size_t kEntryBudget = 1000000;

std::string PathUtf8(const fs::path& path) {
  const auto encoded = path.generic_u8string();
  return {encoded.begin(), encoded.end()};
}

std::string LowerAscii(std::string text) {
  for (auto& c : text) {
    if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
  }
  return text;
}

std::string_view Trim(std::string_view value) {
  constexpr std::string_view space = " \t\r\n";
  const auto first = value.find_first_not_of(space);
  if (first == std::string_view::npos) return {};
  return value.substr(first, value.find_last_not_of(space) - first + 1);
}

bool IsLink(const fs::directory_entry& entry, const fs::file_status status) {
  if (fs::is_symlink(status)) return true;
#ifdef _WIN32
  const DWORD attributes = GetFileAttributesW(entry.path().c_str());
  return attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_REPARSE_POINT);
#else
  (void)entry;
  return false;
#endif
}

std::optional<std::string> ReadBounded(const fs::path& file, uint64_t max_bytes) {
  std::error_code ec;
  const auto bytes = fs::file_size(file, ec);
  if (ec || bytes == 0 || bytes > max_bytes) return {};
  std::string content(static_cast<size_t>(bytes), '\0');
  std::ifstream stream(file, std::ios::binary);
  if (!stream.read(content.data(), static_cast<std::streamsize>(content.size()))) return {};
  return content;
}

bool WriteFile(const fs::path& path, std::span<const char> bytes) {
  std::ofstream stream(path, std::ios::binary | std::ios::trunc);
  stream.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
  stream.close();
  return bool(stream);
}

struct NativeSource {
  fs::path ini;
  fs::path chart;
  std::vector<NativeSongAudioSource> audio;
  fs::path art;
  fs::path archive;
};

struct SourceFiles {
  std::map<std::string, fs::path> known;
  std::vector<fs::path> audio;
  std::vector<fs::path> children;
  std::vector<fs::path> archives;
  std::vector<fs::path> raps;
  std::vector<fs::path> rb4_metadata;
  bool ambiguous = false;
};

SourceFiles InspectDirectory(const fs::path& directory, size_t& entries_left,
                             const DlcInventory* inventory = nullptr) {
  SourceFiles files;
  const auto inspect = [&](const fs::directory_entry& entry) {
    --entries_left;
    std::error_code status_error;
    const auto status = entry.symlink_status(status_error);
    if (status_error || IsLink(entry, status)) return;
    const auto name = LowerAscii(Utf8FileName(entry.path()));
    if (fs::is_directory(status)) {
      if (!IsStoreStagingEntryName(name)) files.children.push_back(entry.path());
    } else if (fs::is_regular_file(status)) {
      const auto ext = LowerAscii(PathUtf8(entry.path().extension()));
      if (IsNativeSongAudioName(name)) files.audio.push_back(entry.path());
      if (ext == ".sng" || ext == ".yargsong" || ext == ".pkg") files.archives.push_back(entry.path());
      if (ext == ".rap" && entry.file_size(status_error) == 16 && !status_error) {
        files.raps.push_back(entry.path());
      }
      if (ext == ".songdta_ps4") files.rb4_metadata.push_back(entry.path());
      if (name == "song.ini" || name == "notes.mid" || name == "notes.midi" ||
          name == "notes.chart" || name == "album.png" || name == "album.jpg" ||
          name == "album.jpeg" || ext == ".songdta_ps4" || ext == ".rbmid_ps4" ||
          ext == ".mogg" || ext == ".png_ps4" || name.ends_with(".mogg.dta")) {
        if (!files.known.emplace(name, entry.path()).second) files.ambiguous = true;
      }
    }
  };
  if (inventory) {
    const auto found = inventory->listings.find(directory);
    if (found != inventory->listings.end()) {
      for (const auto& entry : found->second) {
        if (!entries_left) break;
        inspect(entry);
      }
      return files;
    }
  }
  std::error_code ec;
  fs::directory_iterator entry(directory, fs::directory_options::skip_permission_denied, ec);
  const fs::directory_iterator end;
  for (; !ec && entry != end && entries_left != 0; entry.increment(ec)) inspect(*entry);
  return files;
}

std::optional<NativeSource> ClassifyFolder(const SourceFiles& files, std::string& error) {
  const auto ini = files.known.find("song.ini");
  if (ini == files.known.end()) return {};
  if (files.ambiguous) {
    error = "case-duplicate song files";
    return {};
  }
  NativeSource source{ini->second, {}, {}, {}, {}};
  for (const char* chart : {"notes.mid", "notes.midi", "notes.chart"}) {
    if (const auto found = files.known.find(chart); found != files.known.end()) {
      source.chart = found->second;
      break;
    }
  }
  if (source.chart.empty()) {
    error = "no supported notes file";
    return {};
  }
  std::set<NativeSongAudioStem> stems;
  for (const auto& file : files.audio) {
    const auto stem = NativeSongAudioStemForName(LowerAscii(Utf8FileName(file)));
    if (!stem) continue;
    if (!stems.insert(*stem).second) {
      error = "multiple audio files for one song stem";
      return {};
    }
    source.audio.push_back({stem->role, file, stem->number});
  }
  if (source.audio.empty()) {
    error = "no supported backing mix or instrument stems";
    return {};
  }
  std::ranges::sort(source.audio, {}, &NativeSongAudioSource::Stem);
  for (const char* art : {"album.png", "album.jpg", "album.jpeg"}) {
    if (const auto found = files.known.find(art); found != files.known.end()) {
      source.art = found->second;
      break;
    }
  }
  return source;
}

// A content scan reads each dependency in bounded chunks and can be canceled
// between reads. Boot uses the metadata-only fingerprint.
std::optional<std::string> Fingerprint(std::span<const fs::path> files, uint64_t limit,
                                       bool deep = false, std::stop_token stop = {},
                                       bool tolerate_invalid = false,
                                       std::string_view version = kCacheVersion) {
  util::Sha256 hash;
  hash.Update(version);
  for (const auto& file : files) {
    if (file.empty()) continue;
    if (stop.stop_requested()) return {};
    std::error_code ec;
    const auto size = fs::file_size(file, ec);
    hash.Update(PathUtf8(file.filename()));
    const auto time = ec ? fs::file_time_type{} : fs::last_write_time(file, ec);
    if (ec || size == 0 || size > limit) {
      if (!tolerate_invalid) return {};
      hash.Update("/unavailable\n");
      continue;
    }
    const auto ticks = time.time_since_epoch().count();
    hash.Update("/" + std::to_string(size) + "/");
    if constexpr (sizeof(ticks) > sizeof(long long)) {
      // libc++ can use a wider file clock. Retain all its timestamp bits.
      hash.Update(std::string_view(reinterpret_cast<const char*>(&ticks), sizeof(ticks)));
    } else {
      hash.Update(std::to_string(static_cast<long long>(ticks)));
    }
    hash.Update("\n");
    if (!deep) continue;
    util::Sha256 contents;
    std::array<char, 64 * 1024> buffer;
    std::ifstream stream(file, std::ios::binary);
    uint64_t left = size;
    while (left != 0 && !stop.stop_requested()) {
      const auto bytes = static_cast<std::streamsize>(std::min<uint64_t>(left, buffer.size()));
      if (!stream.read(buffer.data(), bytes)) break;
      contents.Update(buffer.data(), static_cast<size_t>(bytes));
      left -= static_cast<uint64_t>(bytes);
    }
    if (stop.stop_requested()) return {};
    if (left != 0 || stream.peek() != std::char_traits<char>::eof()) {
      if (!tolerate_invalid) return {};
      hash.Update("/unreadable\n");
      continue;
    }
    const auto digest = contents.Final();
    hash.Update(digest.bytes, sizeof(digest.bytes));
  }
  return util::ToHex(hash.Final()).substr(0, 24);
}

std::optional<std::string> ArchiveGeneration(const fs::path& archive, bool deep = false,
                                             std::stop_token stop = {}) {
  return Fingerprint(std::span(&archive, 1), 2ull * 1024 * 1024 * 1024, deep, stop);
}

std::optional<std::string> WithLicenses(std::optional<std::string> generation,
                                        const std::set<fs::path>& licenses) {
  if (!generation || licenses.empty()) return generation;
  util::Sha256 hash;
  hash.Update(*generation);
  for (const auto& license : licenses) {
    hash.Update(PathUtf8(license));
    hash.Update("\n");
    std::error_code ec;
    const fs::directory_entry parent(license.parent_path(), ec);
    const auto parent_status = parent.symlink_status(ec);
    if (ec || !fs::is_directory(parent_status) || IsLink(parent, parent_status)) {
      hash.Update("0");
      continue;
    }
    const fs::directory_entry entry(license, ec);
    const auto status = entry.symlink_status(ec);
    if (!ec && fs::is_regular_file(status) && !IsLink(entry, status)) {
      if (const auto content = ReadBounded(license, 16); content && content->size() == 16) {
        hash.Update("1");
        hash.Update(*content);
        continue;
      }
    }
    hash.Update("0");
  }
  return util::ToHex(hash.Final()).substr(0, 24);
}

std::optional<std::string> PkgGeneration(const fs::path& path, const NativeSongPkg& pkg,
                                         const std::set<fs::path>& licenses, bool deep = false,
                                         std::stop_token stop = {}) {
  const auto stat = Fingerprint(std::span(&path, 1), kCacheBudget, deep, stop);
  if (!stat) return {};
  util::Sha256 hash;
  hash.Update(*stat);
  const auto& index = pkg.index_digest();
  hash.Update(index.data(), index.size());
  return WithLicenses(util::ToHex(hash.Final()).substr(0, 24), licenses);
}

std::optional<std::string> GenerationKey(const NativeSource& source, bool deep = false,
                                          std::stop_token stop = {}) {
  if (!source.archive.empty()) return ArchiveGeneration(source.archive, deep, stop);
  std::vector<fs::path> files{source.ini, source.chart, source.art};
  for (const auto& stem : source.audio) files.push_back(stem.path);
  auto version = kCacheVersion;
  if (LowerAscii(PathUtf8(source.chart.extension())) == ".chart") version = kTextChartCacheVersion;
  if (source.audio.size() != 1 || source.audio.front().role != NativeSongAudioRole::kBacking) {
    version = kStemCacheVersion;
  }
  return Fingerprint(files, kSourceAudioLimit, deep, stop, false, version);
}

using IniFields = std::map<std::string, std::string>;

struct SongIni {
  IniFields fields;
  int32_t delay_ms = 0;
  int year = 0;
  std::optional<uint32_t> preview_start_ms;
  std::optional<uint32_t> preview_end_ms;
};

std::optional<SongIni> ReadIni(const fs::path& path, std::string& error) {
  const auto input = ReadBounded(path, 64 * 1024);
  if (!input || input->find('\0') != std::string::npos) {
    error = "cannot read song.ini";
    return {};
  }
  SongIni metadata;
  auto& fields = metadata.fields;
  std::string_view rest(*input);
  if (rest.starts_with("\xEF\xBB\xBF")) rest.remove_prefix(3);
  bool inside_song = false;
  while (!rest.empty()) {
    auto next = rest.find('\n');
    auto line = Trim(rest.substr(0, next));
    rest.remove_prefix(next == std::string_view::npos ? rest.size() : next + 1);
    if (line.starts_with('[')) {
      inside_song = LowerAscii(std::string(line)) == "[song]";
    } else if (inside_song && !line.empty() && line.front() != ';' && line.front() != '#') {
      if (const auto split = line.find('='); split != std::string_view::npos) {
        fields.try_emplace(LowerAscii(std::string(Trim(line.substr(0, split)))),
                           Trim(line.substr(split + 1)));
      }
    }
  }
  if (fields["name"].empty() || fields["artist"].empty()) {
    error = "song.ini has no song name or artist";
    return {};
  }
  if (const auto year = fields.find("year"); year != fields.end()) {
    const auto& value = year->second;
    const auto end = value.data() + value.size();
    int parsed = 0;
    const auto result = std::from_chars(value.data(), end, parsed);
    if (result.ec == std::errc() && result.ptr == end && parsed >= 1000 && parsed <= 9999) {
      metadata.year = parsed;
    }
  }
  if (const auto delay = fields.find("delay"); delay != fields.end()) {
    auto value = std::string_view(delay->second);
    if (value.starts_with('+')) value.remove_prefix(1);
    const auto result = std::from_chars(value.data(), value.data() + value.size(),
                                        metadata.delay_ms);
    if (result.ec != std::errc() || result.ptr != value.data() + value.size()) {
      error = "invalid song.ini delay";
      return {};
    }
  }
  const auto read_preview_time = [&fields](const char* key) -> std::optional<uint32_t> {
    const auto field = fields.find(key);
    if (field == fields.end()) return {};
    const auto& value = field->second;
    uint32_t ms = 0;
    const auto end = value.data() + value.size();
    const auto result = std::from_chars(value.data(), end, ms);
    if (result.ec != std::errc() || result.ptr != end) return {};
    return ms;
  };
  metadata.preview_start_ms = read_preview_time("preview_start_time");
  metadata.preview_end_ms = read_preview_time("preview_end_time");
  for (const auto* key : {"multiplier_note", "star_power_note"}) {
    if (const auto value = fields.find(key); value != fields.end() && value->second != "116") {
      error = "unsupported overdrive note";
      return {};
    }
  }
  if (const auto value = fields.find("five_lane_drums"); value != fields.end()) {
    const auto enabled = LowerAscii(value->second);
    if (enabled == "true" || enabled == "yes" || enabled == "1") {
      error = "five-lane drums are unsupported";
      return {};
    }
  }
  return metadata;
}

std::string DtaString(std::string_view source) {
  std::string value(1, '"');
  for (unsigned char byte : source.substr(0, 240)) {
    if (byte < 32 || byte == 127) byte = ' ';
    if (byte == '\\' || byte == '"') value += '\\';
    value += static_cast<char>(byte);
  }
  value += '"';
  return value;
}

std::string BuildDta(SongIni& metadata, const std::string& key, uint32_t id,
                     const NativeSongChart& chart, const NativeSongAudioInfo& audio,
                     bool art) {
  const auto duration_ms = static_cast<uint32_t>(audio.DurationMs());
  const auto authored_start = metadata.preview_start_ms.value_or(0);
  const auto preview_start = authored_start < duration_ms ? authored_start : 0;
  const auto authored_end = metadata.preview_end_ms.value_or(0);
  const auto preview_end = std::min(duration_ms,
      authored_end > preview_start ? authored_end : preview_start + 30000);
  auto& ini = metadata.fields;
  const auto album = ini.find("album");
  std::string text = "(" + key +
      "\n (name " + DtaString(ini["name"]) + ")\n (artist " + DtaString(ini["artist"]) + ")\n";
  if (album != ini.end() && !album->second.empty()) {
    text += " (album_name " + DtaString(album->second) + ")\n";
  }
  text += " (year_released " + std::to_string(metadata.year) + ")\n";
  constexpr std::array parts{"drum", "bass", "guitar", "vocals", "keys"};
  text += " (song (name \"songs/" + key + "/" + key + "\") (tracks_count (";
  for (uint32_t i = 0; i < audio.channels / 2; ++i) text += i ? " 2" : "2";
  text += ")) (tracks (";
  for (size_t i = 0; i < parts.size(); ++i) {
    if (!chart.parts[i]) continue;
    const auto role = static_cast<NativeSongAudioRole>(i);
    const auto first = audio.FirstChannel(role);
    text += " (" + std::string(parts[i]) + " (" + std::to_string(first) + " " +
            std::to_string(first + 1) + "))";
  }
  text += ")) (pans (";
  for (uint32_t i = 0; i < audio.channels; ++i) text += i % 2 ? "1.0 " : "-1.0 ";
  text += ")) (vols (";
  for (uint32_t i = 0; i < audio.channels; ++i) text += "0.0 ";
  text += ")) (cores (";
  for (uint32_t i = 0; i < audio.channels; ++i) text += "-1 ";
  text += ")) (vocal_parts " + std::to_string(chart.vocal_parts) + ")"
      " (drum_solo (seqs (kick.cue snare.cue tom1.cue tom2.cue crash.cue)))"
      " (drum_freestyle (seqs (kick.cue snare.cue hat.cue ride.cue crash.cue)))";
  text += " (mute_volume -96) (mute_volume_vocals -12)";
  text += " (hopo_threshold 170)";
  if (const auto crowd = audio.FirstChannel(NativeSongAudioRole::kCrowd); crowd >= 0) {
    text += " (crowd_channels (" + std::to_string(crowd) + " " + std::to_string(crowd + 1) + "))";
  }
  text += ")\n";
  text += " (song_id " + std::to_string(id) + ") (song_length " +
      std::to_string(duration_ms) + ")\n (preview " + std::to_string(preview_start) + " " +
      std::to_string(preview_end) + ")\n";
  text += " (rank";
  for (size_t i = 0; i < parts.size(); ++i) {
    text += " (" + std::string(parts[i]) + (chart.parts[i] ? " 150)" : " 0)");
  }
  text += " (band 150))\n";
  text += art ? " (album_art TRUE)\n" : " (album_art FALSE)\n";
  text += " (format 10) (version 30) (genre rock) (game_origin ugc_plus)"
          " (rating 4) (master TRUE) (anim_tempo 32) (song_scroll_speed 2300)"
          " (bank sfx/tambourine_bank.milo) (drum_bank sfx/kit01_bank.milo)"
          " (encoding utf8)\n)\n";
  return text;
}

bool ConvertArtwork(const fs::path& source, const fs::path& target, uint32_t id) {
  if (source.empty()) return false;
  const auto input = ReadBounded(source, kImageLimit);
  if (!input) return false;
  std::vector<uint8_t> rgba;
  uint32_t width = 0, height = 0;
  std::string error;
  if (!platform::DecodeImageRgba(reinterpret_cast<const uint8_t*>(input->data()), input->size(),
                                 2048, &rgba, &width, &height, &error)) return false;
  std::vector<uint8_t> resized(kArtSize * kArtSize * 4);
  assets::ResizeRgba(rgba.data(), width, height, resized.data(), kArtSize, kArtSize);
  const auto texture = assets::BuildPlatformTexture(resized.data(), kArtSize, kArtSize,
                                                    assets::TextureFormat::kDxt1, id, true);
  std::error_code ec;
  if (texture.empty()) return false;
  fs::create_directories(target.parent_path(), ec);
  return !ec && WriteFile(target, texture);
}

uint32_t NativeSongId(std::string_view identity) {
  uint32_t numeric = 0;
  std::from_chars(identity.data(), identity.data() + 7, numeric, 16);
  return 1700000000 + numeric;
}

struct PackageSize {
  uint64_t bytes = 0;
  std::string manifest;
  std::vector<uint32_t> song_ids;
  std::string source_hash;
  uint32_t streamed_offset = 0;
  bool recovered_tail = false;
  std::vector<std::string> rejected;
};

std::optional<PackageSize> PreparedFiles(const fs::path& directory) {
  PackageSize size;
  std::error_code ec;
  const auto add = [&](const fs::path& file, bool optional) {
    const auto bytes = fs::file_size(file, ec);
    if (ec && optional && ec == std::errc::no_such_file_or_directory) {
      ec.clear();
      size.manifest += "0\n";
      return true;
    }
    if (ec || bytes == 0 || bytes > kSourceAudioLimit + 1024 * 1024) return false;
    size.manifest += std::to_string(bytes) + "\n";
    size.bytes += bytes;
    return true;
  };
  const auto songs = directory / "songs";
  if (!add(songs / "songs.dta", false)) return {};
  std::map<std::string, fs::path> children;
  fs::directory_iterator entry(songs, ec);
  const fs::directory_iterator end;
  for (; !ec && entry != end; entry.increment(ec)) {
    auto status = entry->symlink_status(ec);
    if (ec || IsLink(*entry, status)) return {};
    if (fs::is_directory(status)) children.emplace(Utf8FileName(entry->path()), entry->path());
    if (children.size() > 512) return {};
  }
  if (ec || children.empty()) return {};
  for (const auto& [key, base] : children) {
    if (key.size() != 27 || !key.starts_with("ns_") ||
        key.find_first_not_of("0123456789abcdef", 3) != key.npos) return {};
    size.song_ids.push_back(NativeSongId(std::string_view(key).substr(3)));
    size.manifest += key + "\n";
    if (!add(base / (key + ".mid"), false) || !add(base / (key + ".mogg"), false) ||
        !add(base / "gen" / (key + "_keep.png_xbox"), true)) return {};
  }
  return size;
}

// Keep the small immutable completion records together for quick starts. The
// live walk still owns discovery, file stamps and generation selection. Never
// turn a record key into a path or let an index hit bypass asset validation.
class PreparationIndex {
 public:
  explicit PreparationIndex(const fs::path& root, bool load) : file_(root / "index.bin") {
    if (!load) return;
    const auto bytes = ReadBounded(file_, kLimit);
    if (!bytes || bytes->size() < util::kSha256HexSize + kVersion.size()) return;
    const std::string_view all(*bytes);
    const auto body = all.substr(util::kSha256HexSize);
    if (!body.starts_with(kVersion) || util::HashHex(body) != all.substr(0, util::kSha256HexSize)) return;
    size_t pos = kVersion.size();
    Records records;
    while (pos < body.size()) {
      uint32_t size;
      uint64_t stamp;
      if (!detail::TakeU64(body, &pos, &stamp) || !detail::TakeU32(body, &pos, &size) ||
          !size || size > kManifestLimit || records.size() >= kDirectoryBudget ||
          body.size() - pos < util::kSha256HexSize + size) return;
      const auto key = body.substr(pos, util::kSha256HexSize);
      pos += key.size();
      if (!records.emplace(key, Record{stamp, std::string(body.substr(pos, size))}).second) return;
      pos += size;
    }
    saved_ = std::move(records);
  }

  std::optional<std::string> Read(const fs::path& marker) {
    std::error_code ec;
    const auto time = fs::last_write_time(marker, ec);
    if (ec) return {};
    const uint64_t stamp = static_cast<uint64_t>(time.time_since_epoch().count());
    const auto key = util::HashHex(PathUtf8(marker));
    std::optional<std::string> bytes;
    const auto match = saved_.find(key);
    const bool hit = match != saved_.end() && match->second.stamp == stamp &&
                     fs::file_size(marker, ec) == match->second.bytes.size() && !ec;
    if (hit) bytes = match->second.bytes;
    else bytes = ReadBounded(marker, kManifestLimit);
    if (bytes && fs::last_write_time(marker, ec) == time && !ec) {
      const std::lock_guard lock(mutex_);
      if (hit) ++hits_;
      const auto cost = bytes->size() + key.size() + 12;
      if (cost <= remaining_ && current_.size() < kDirectoryBudget &&
          current_.try_emplace(key, Record{stamp, *bytes}).second) remaining_ -= cost;
    }
    return bytes;
  }

  size_t Hits() const { return hits_; }

  void Save() const {
    if (current_ == saved_) return;
    std::string body(kVersion);
    for (const auto& [key, record] : current_) {
      detail::AppendU64(&body, record.stamp);
      detail::AppendU32(&body, static_cast<uint32_t>(record.bytes.size()));
      body += key;
      body += record.bytes;
    }
    FileLock lock;
    std::string error;
    if (lock.Acquire(file_, &error)) WriteAtomic(file_, util::HashHex(body) + body, &error);
  }

 private:
  static constexpr size_t kLimit = 32 * 1024 * 1024;
  static constexpr size_t kManifestLimit = 128 * 1024;
  static constexpr std::string_view kVersion = "RBBPREP1";
  struct Record {
    uint64_t stamp;
    std::string bytes;
    bool operator==(const Record&) const = default;
  };
  using Records = std::map<std::string, Record>;
  fs::path file_;
  Records saved_, current_;
  std::mutex mutex_;
  size_t hits_ = 0;
  size_t remaining_ = kLimit - kVersion.size() - util::kSha256HexSize;
};

std::optional<PackageSize> ReadPrepared(const fs::path& directory, PreparationIndex* index = nullptr) {
  const auto manifest = index ? index->Read(directory / "complete")
                              : ReadBounded(directory / "complete", 128 * 1024);
  if (!manifest) return {};
  auto size = PreparedFiles(directory);
  if (!size || !manifest->starts_with(size->manifest)) return {};
  std::string_view fields = std::string_view(*manifest).substr(size->manifest.size());
  if (fields.empty()) return size;
  if (!fields.starts_with("source ") || fields.size() < 32 || fields[31] != '\n') return {};
  size->source_hash = fields.substr(7, 24);
  if (size->source_hash.find_first_not_of("0123456789abcdef") != std::string::npos) return {};
  fields.remove_prefix(32);
  if (fields == "recovered-eos\n") {
    size->recovered_tail = true;
    return size;
  }
  if (fields.starts_with("stream ")) {
    fields.remove_prefix(7);
    const auto end = fields.find('\n');
    if (end == fields.npos) return {};
    const auto parsed = std::from_chars(fields.data(), fields.data() + end, size->streamed_offset);
    if (parsed.ec != std::errc{} || parsed.ptr != fields.data() + end || size->streamed_offset < 28)
      return {};
    fields.remove_prefix(end + 1);
  }
  while (!fields.empty()) {
    const auto newline = fields.find('\n');
    if (!fields.starts_with("reject ") || newline == fields.npos) return {};
    size->rejected.emplace_back(fields.substr(7, newline - 7));
    fields.remove_prefix(newline + 1);
  }
  return size;
}

uint64_t UsedCacheBytes(const fs::path& directory) {
  std::error_code ec;
  fs::recursive_directory_iterator entry(directory, fs::directory_options::skip_permission_denied,
                                         ec);
  const fs::recursive_directory_iterator end;
  uint64_t bytes = 0;
  for (size_t seen = 0; !ec && entry != end && seen < kDirectoryBudget; ++seen, entry.increment(ec)) {
    std::error_code status_error;
    auto status = entry->symlink_status(status_error);
    if (status_error || IsLink(*entry, status)) {
      entry.disable_recursion_pending();
    } else if (fs::is_regular_file(status)) {
      const uint64_t size = entry->file_size(status_error);
      if (!status_error) {
        if (size >= kCacheBudget - bytes) return kCacheBudget;
        bytes += size;
      }
    }
  }
  return entry == end ? bytes : kCacheBudget;
}

struct StagingDirectory {
  fs::path path;
  ~StagingDirectory() {
    std::error_code ec;
    if (!path.empty()) fs::remove_all(path, ec);
  }
};

// Staging can overlap, but a successful rename must debit the same budget
// that the next publisher checks, even when several workers finish together.
struct PreparationBudget {
  std::mutex mutex;
  std::optional<uint64_t> used;
};

struct GenerationTarget {
  PreparationBudget& budget;
  fs::path path;
  std::string source_hash;
  const PackageSize* retain = nullptr;
};

std::optional<uint64_t> PublishGeneration(StagingDirectory& staging, const GenerationTarget& target,
                                           uint64_t remaining_bytes, std::string& error,
                                           std::span<const std::string> rejected = {}, uint32_t streamed_offset = 0,
                                           bool recovered_tail = false) {
  const auto size = PreparedFiles(staging.path);
  if (!size || size->bytes > remaining_bytes) {
    error = "incomplete cache generation or native song cache budget exhausted";
    return {};
  }
  // A retry can recover a failed record without evicting successful records
  // if an unrelated file becomes temporarily unavailable during that retry.
  if (target.retain &&
      (!std::ranges::includes(size->song_ids, target.retain->song_ids) ||
       (size->song_ids == target.retain->song_ids && !rejected.empty()))) return 0;

  auto manifest = size->manifest + "source " + target.source_hash + "\n";
  if (recovered_tail) manifest += "recovered-eos\n";
  if (streamed_offset) manifest += "stream " + std::to_string(streamed_offset) + "\n";
  for (const auto& reason : rejected) {
    if (manifest.size() >= 120 * 1024) break;
    auto line = reason.substr(0, 512);
    std::ranges::replace(line, '\n', ' ');
    std::ranges::replace(line, '\r', ' ');
    manifest += "reject " + line + "\n";
  }
  const std::lock_guard lock(target.budget.mutex);
  auto& used = *target.budget.used;
  if (size->bytes + manifest.size() > kCacheBudget - used) {
    error = "native song cache budget exhausted";
    return {};
  }
  if (!WriteFile(staging.path / "complete", manifest)) {
    error = "cannot write native song cache manifest";
    return {};
  }
  std::error_code ec;
  fs::rename(staging.path, target.path, ec);
#ifdef _WIN32
  // A newly closed staging file can briefly have an external reader that
  // denies deletion, preventing the directory rename on Windows.
  for (unsigned retry = 0; ec && retry < 5 &&
       (ec.value() == ERROR_SHARING_VIOLATION || ec.value() == ERROR_ACCESS_DENIED); ++retry) {
    std::this_thread::sleep_for(std::chrono::milliseconds(5 << retry));
    fs::rename(staging.path, target.path, ec);
  }
#endif
  if (ec) {
    if (const auto concurrent = ReadPrepared(target.path);
        concurrent && concurrent->source_hash == target.source_hash) return 0;
    error = "cannot publish native song cache generation: " + ec.message();
    return {};
  }
  staging.path.clear();
  used += size->bytes + manifest.size();
  return size->bytes + manifest.size();
}

struct GenerationLocation {
  fs::path path;
  std::optional<PackageSize> assets;
};

fs::path GenerationSelector(const fs::path& parent, std::string_view generation) {
  return parent / ("current-" + std::string(generation));
}

fs::path ExtraGeneration(const fs::path& parent, std::string_view generation) {
  const auto nonce = std::string(generation) + "/" + std::to_string(std::random_device{}()) + "/" +
                     std::to_string(std::random_device{}());
  return parent / util::HashHex(nonce).substr(0, 24);
}

// Rebuild beside an invalid generation so an existing mount keeps its path.
std::optional<GenerationLocation> FindGeneration(const fs::path& parent,
                                                  const std::string& generation,
                                                  PreparationIndex* index = nullptr) {
  if (const auto selected = ReadBounded(GenerationSelector(parent, generation), 48);
      selected && selected->find_first_not_of("0123456789abcdef-") == std::string::npos) {
    const auto name = fs::path(*selected);
    if (native_cache::IsGenerationName(name)) {
      const auto path = parent / name;
      if (auto prepared = ReadPrepared(path, index)) return GenerationLocation{path, std::move(prepared)};
      return GenerationLocation{ExtraGeneration(parent, generation), {}};
    }
  }
  for (unsigned repair = 0; repair != 8; ++repair) {
    const auto path = parent / (repair == 0 ? generation
                                          : generation + "-" + std::to_string(repair));
    std::error_code ec;
    if (!fs::exists(path, ec) && !ec) return GenerationLocation{path, {}};
    if (auto prepared = ReadPrepared(path, index)) {
      return GenerationLocation{path, std::move(prepared)};
    }
  }
  return {};
}

std::optional<GenerationLocation> SelectGeneration(const fs::path& parent,
                                                    const std::string& generation,
                                                    GenerationLocation candidate,
                                                    std::string& error) {
  const auto name = PathUtf8(candidate.path.filename());
  if (name == generation) return candidate;

  // The prepared directories are immutable. Serialize only the pointer update
  // so parallel retries cannot replace a better snapshot of the same source.
  const auto selector = GenerationSelector(parent, generation);
  FileLock lock;
  if (!lock.Acquire(selector, &error)) return {};
  if (auto current = FindGeneration(parent, generation);
      current && current->path != candidate.path && current->assets &&
      current->assets->source_hash == candidate.assets->source_hash &&
      (!std::ranges::includes(candidate.assets->song_ids, current->assets->song_ids) ||
       (candidate.assets->song_ids == current->assets->song_ids &&
        current->assets->rejected.size() <= candidate.assets->rejected.size()))) {
    return current;
  }
  if (!WriteAtomic(selector, name, &error)) return {};
  return candidate;
}

std::optional<uint64_t> PrepareFolder(const NativeSource& source, const GenerationTarget& target,
                                      const std::string& key, uint32_t id,
                                      const std::string& generation, uint64_t remaining_bytes,
                                      std::string& error, std::stop_token stop, bool deep) {
  const auto& cache = target.path;
  if (const auto current = ReadPrepared(cache); current && current->source_hash == target.source_hash) return 0;
  const auto rejected_path = cache.parent_path() / ("rejected-" + generation);
  std::error_code ec;
  constexpr uint64_t reserve = 17 * 1024 * 1024;
  if (remaining_bytes < reserve) {
    error = "native song cache budget exhausted";
    return {};
  }
  auto ini = ReadIni(source.ini, error);
  if (!ini) return {};
  fs::create_directories(cache.parent_path(), ec);
  if (ec) {
    error = "cannot create native song cache";
    return {};
  }
  const auto staging_path = cache.parent_path().parent_path() /
                            (".stage-" + std::to_string(std::random_device{}()));
  if (!fs::create_directory(staging_path, ec) || ec) {
    error = "cannot create native song staging directory";
    return {};
  }
  StagingDirectory staging{staging_path};
  const auto remember_failure = [&] {
    if (GenerationKey(source) == generation) {
      std::error_code discard;
      const auto rejected_stage = staging.path / "rejection";
      const auto contents = "current: " + error;
      if (WriteFile(rejected_stage, contents)) fs::rename(rejected_stage, rejected_path, discard);
    }
  };
  const auto base = staging.path / "songs" / key;
  fs::create_directories(base, ec);
  if (ec) {
    error = "cannot create native song asset directory";
    return {};
  }
  const auto mogg_path = base / (key + ".mogg");
  auto stems = source.audio;
  const auto parts = ReadNativeSongChart(source.chart, error, 0, ini->delay_ms);
  if (!parts) {
    remember_failure();
    return {};
  }
  // Blitz changes each playable lane's channel gain during gameplay. Put a
  // stereo mix on the backing pair and give lanes without stems silent channels.
  for (size_t i = 0; i < parts->parts.size(); ++i) {
    const auto role = static_cast<NativeSongAudioRole>(i);
    if (parts->parts[i] && std::ranges::find(stems, role, &NativeSongAudioSource::role) == stems.end()) {
      stems.push_back({role, {}});
    }
  }
  const auto audio = PrepareNativeSongAudio(stems, mogg_path, error, stop);
  if (!audio) return {};
  if (audio->DurationMs() == 0 || audio->DurationMs() > std::numeric_limits<int32_t>::max()) {
    error = "song audio has an invalid duration";
    return {};
  }
  const auto duration_ms = static_cast<uint32_t>(audio->DurationMs());
  const auto chart = ReadNativeSongChart(source.chart, error, duration_ms, ini->delay_ms);
  if (!chart) {
    remember_failure();
    return {};
  }
  const auto art_path = base / "gen" / (key + "_keep.png_xbox");
  const bool art = ConvertArtwork(source.art, art_path, id);
  if (!art) fs::remove(art_path, ec);
  ec.clear();
  const auto midi_path = base / (key + ".mid");
  const auto dta_path = staging.path / "songs/songs.dta";
  const auto dta = BuildDta(*ini, key, id, *chart, *audio, art);
  if (!WriteFile(midi_path, {reinterpret_cast<const char*>(chart->midi.data()), chart->midi.size()}) ||
      !WriteFile(dta_path, dta)) {
    error = "cannot write native song assets";
    return {};
  }
  if (stop.stop_requested() || GenerationKey(source) != generation ||
      (deep && GenerationKey(source, true, stop) != target.source_hash)) {
    error = "source changed or became unavailable during preparation";
    return {};
  }
  return PublishGeneration(staging, target, remaining_bytes, error);
}

std::optional<uint64_t> PrepareArchive(const fs::path& archive, const GenerationTarget& target,
                                       const std::string& key, uint32_t id,
                                       const std::string& generation, uint64_t remaining_bytes,
                                       std::string& error, std::stop_token stop, bool deep) {
  const auto& output = target.path;
  if (const auto current = ReadPrepared(output); current && current->source_hash == target.source_hash) return 0;
  std::error_code ec;
  fs::create_directories(output.parent_path(), ec);
  if (ec) {
    error = "cannot create native song cache";
    return {};
  }
  const auto scratch = output.parent_path().parent_path() /
                       (".archive-" + std::to_string(std::random_device{}()));
  if (!fs::create_directory(scratch, ec) || ec) {
    error = "cannot allocate native archive staging path";
    return {};
  }
  StagingDirectory staging{scratch};
  const auto unpacked = scratch / "source";
  if (!StageNativeSongArchive(archive, unpacked, error, stop)) return {};
  size_t entries_left = 32;
  const auto files = InspectDirectory(unpacked, entries_left);
  auto source = ClassifyFolder(files, error);
  if (!source) {
    if (error.empty()) error = "archive has no usable song metadata";
    return {};
  }
  source->archive = archive;
  return PrepareFolder(*source, target, key, id, generation, remaining_bytes, error, stop, deep);
}

struct Ps3Record {
  const NativePs3Song* source;
  std::string key;
  uint32_t id;
};

struct Rb4Source {
  fs::path metadata, midi, mogg, audio, artwork;
};

template <typename CheckSource>
std::optional<uint64_t> PrepareRb4(const Rb4Source& source, const GenerationTarget& target,
                                  const std::string& key, uint32_t id, bool stream_audio, CheckSource check_source,
                                  uint64_t remaining_bytes, std::string& error, std::stop_token stop) {
  if (stop.stop_requested()) return {};
  const auto metadata_bytes = ReadBounded(source.metadata, 4096);
  const auto midi_bytes = ReadBounded(source.midi, 32 * 1024 * 1024);
  const auto audio_text = ReadBounded(source.audio, 65536);
  if (!metadata_bytes || !midi_bytes || !audio_text) {
    error = "cannot read extracted RB4 song metadata, chart or audio layout";
    return {};
  }
  const auto bytes = [](const std::string& text) {
    return std::span(reinterpret_cast<const uint8_t*>(text.data()), text.size());
  };
  const auto metadata = ReadNativeRb4Metadata(bytes(*metadata_bytes), error);
  if (!metadata) return {};
  const auto midi = ReadNativeRb4Midi(bytes(*midi_bytes), error);
  if (!midi) return {};
  std::error_code ec;
  const auto audio_size = fs::file_size(source.mogg, ec);
  if (ec || audio_size == 0 || audio_size > kSourceAudioLimit || (!stream_audio && audio_size > remaining_bytes)) {
    error = "RB4 audio is unreadable or exceeds cache space";
    return {};
  }
  fs::create_directories(target.path.parent_path(), ec);
  const auto scratch = target.path.parent_path().parent_path() /
                       (".rb4-" + std::to_string(std::random_device{}()));
  if (ec || !fs::create_directory(scratch, ec) || ec) {
    error = "cannot allocate RB4 song staging path";
    return {};
  }
  StagingDirectory staging{scratch};
  const auto input = scratch / "source";
  if (!fs::create_directory(input, ec) || ec) {
    error = "cannot create RB4 conversion staging";
    return {};
  }
  NativePs3Song normalized;
  normalized.key = key;
  normalized.midi = input / "notes.mid";
  normalized.mogg = source.mogg;
  normalized.rb4_layout = *audio_text;
  bool recovered_tail = false;
  normalized.recovered_tail = &recovered_tail;
  uint32_t streamed_offset = 0;
  if (stream_audio) normalized.streamed_offset = &streamed_offset;
  if (!WriteFile(normalized.midi, {reinterpret_cast<const char*>(midi->data()), midi->size()})) {
    error = "cannot stage RB4 MIDI";
    return {};
  }
  if (const auto art_bytes = ReadBounded(source.artwork, kImageLimit)) {
    std::string ignored;
    if (const auto art = ReadNativeRb4Artwork(bytes(*art_bytes), ignored)) {
      const auto path = input / "album.png_ps3";
      if (WriteFile(path, *art)) normalized.artwork = path;
    }
  }
  normalized.record = "(source (name " + DtaString(metadata->title) + ") (artist " +
      DtaString(metadata->artist) + ") (album_name " + DtaString(metadata->album) +
      ") (encoding utf8) (song (name songs/source/source))" +
      " (year_released " + std::to_string(metadata->year) + ") (preview " +
      std::to_string(metadata->preview_start_ms) + " " + std::to_string(metadata->preview_end_ms) + ") (rank";
  constexpr std::array names{"guitar", "bass", "vocals", "drum", "band", "keys"};
  for (size_t i = 0; i < names.size(); ++i) {
    normalized.record += " (" + std::string(names[i]) + " " + std::to_string(metadata->ranks[i]) + ")";
  }
  normalized.record += "))";
  if (!PrepareNativePs3Song(normalized, scratch, key, id, error, stop)) return {};
  fs::remove_all(input, ec);
  if (ec || stop.stop_requested() || !check_source()) {
    error = "RB4 song changed or preparation was canceled";
    return {};
  }
  return PublishGeneration(staging, target, remaining_bytes, error, {}, streamed_offset, recovered_tail);
}

template <typename CheckSource>
std::optional<uint64_t> PreparePs3(std::span<const Ps3Record> records, const GenerationTarget& target,
                                  const std::string& generation, CheckSource check_source,
                                  uint64_t remaining_bytes,
                                  std::vector<std::string>& rejected,
                                  std::string& error, std::stop_token stop) {
  const auto& output = target.path;
  if (const auto current = ReadPrepared(output); current && current->source_hash == target.source_hash) return 0;
  std::error_code ec;
  fs::create_directories(output.parent_path(), ec);
  const auto scratch = output.parent_path().parent_path() /
                       (".ps3-" + std::to_string(std::random_device{}()));
  if (ec || !fs::create_directory(scratch, ec) || ec) {
    error = "cannot allocate PS3 song staging path";
    return {};
  }
  StagingDirectory staging{scratch};
  const auto songs = staging.path / "songs";
  fs::create_directory(songs, ec);
  if (ec) {
    error = "cannot create PS3 song directory";
    return {};
  }
  std::string metadata;
  uint64_t used = 0;
  size_t license_failures = 0;
  for (const auto& record : records) {
    if (stop.stop_requested()) {
      error = "PS3 song preparation canceled";
      return {};
    }
    const auto& source = *record.source;
    const auto audio_size = fs::file_size(source.mogg, ec);
    if (ec || audio_size > remaining_bytes - used) {
      rejected.push_back(source.key + ": cannot read PS3 audio or cache space exhausted");
      continue;
    }
    const auto record_path = staging.path / "record";
    if (!fs::create_directory(record_path, ec) || ec) {
      error = "cannot create PS3 record directory";
      return {};
    }
    StagingDirectory record_stage{record_path};
    std::string reason;
    if (!PrepareNativePs3Song(source, record_stage.path, record.key, record.id, reason, stop)) {
      if (reason == "PS3 MIDI EDAT requires a matching 16-byte local RAP" ||
          (reason == "PS3 MIDI EDAT header authentication failed" &&
           !NativePs3MidiRapPath(source.midi, source.rap_directory).empty())) {
        ++license_failures;
      }
      rejected.push_back(source.key + ": " + reason);
      continue;
    }
    const auto bytes = PreparedFiles(record_stage.path);
    const auto record_dta = ReadBounded(record_stage.path / "songs/songs.dta", 64 * 1024);
    if (!bytes || !record_dta || bytes->bytes > remaining_bytes - used ||
        record_dta->size() >= 2 * 1024 * 1024 - metadata.size()) {
      rejected.push_back(source.key + ": PS3 song exceeds asset or metadata limits");
      continue;
    }
    fs::rename(record_stage.path / "songs" / record.key, songs / record.key, ec);
    if (ec) {
      error = "cannot stage PS3 track assets";
      return {};
    }
    metadata += *record_dta;
    metadata += '\n';
    used += bytes->bytes;
  }
  if (!records.empty() && license_failures == records.size() && !stop.stop_requested() && check_source()) {
    error = "PS3 song group requires a matching local RAP";
    const auto marker = staging.path / "rejection";
    if (WriteFile(marker, error)) fs::rename(marker, output.parent_path() / ("rejected-" + generation), ec);
    return {};
  }
  if (metadata.empty() || stop.stop_requested() || !WriteFile(songs / "songs.dta", metadata)) {
    error = "cannot stage PS3 song records";
    return {};
  }
  if (!check_source()) {
    error = "PS3 song changed or became unavailable during preparation";
    return {};
  }
  return PublishGeneration(staging, target, remaining_bytes, error, rejected);
}

struct Ps3PkgAsset {
  const NativeSongPkgEntry* entry;
  fs::path relative;
};

struct Ps3PkgGroup {
  std::string name;
  const NativeSongPkgEntry* metadata = nullptr;
  std::vector<Ps3PkgAsset> assets;
};

using RapLibrary = std::map<std::string, std::vector<fs::path>>;
using RapFallbacks = std::map<fs::path, std::vector<fs::path>>;

void AddRapFallback(std::vector<fs::path>& candidates, const fs::path& expected,
                    const fs::path& candidate) {
  if (candidate != expected && std::ranges::find(candidates, candidate) == candidates.end()) {
    candidates.push_back(candidate);
  }
}

RapLibrary ReadSharedRaps(const fs::path& root, std::stop_token stop) {
  RapLibrary result;
  for (const auto& directory : {root, root / "raps"}) {
    std::error_code ec;
    const fs::directory_entry source(directory, ec);
    if (ec) continue;
    const auto status = source.symlink_status(ec);
    if (ec || !fs::is_directory(status) || IsLink(source, status)) continue;
    std::vector<fs::path> files;
    fs::directory_iterator entry(directory, fs::directory_options::skip_permission_denied, ec);
    for (size_t seen = 0; !ec && entry != fs::directory_iterator{} && seen < kEntryBudget;
         ++seen, entry.increment(ec)) {
      if (stop.stop_requested()) return {};
      if (LowerAscii(PathUtf8(entry->path().extension())) != ".rap") continue;
      std::error_code status_error;
      const auto file_status = entry->symlink_status(status_error);
      if (!status_error && fs::is_regular_file(file_status) && !IsLink(*entry, file_status)) {
        files.push_back(entry->path());
      }
    }
    std::ranges::sort(files);
    for (auto& file : files) {
      result[LowerAscii(Utf8FileName(file))].push_back(std::move(file));
    }
  }
  return result;
}

std::vector<Ps3PkgGroup> Ps3PkgGroups(const NativeSongPkg& pkg) {
  std::map<std::string, Ps3PkgGroup> groups;
  constexpr uint64_t mib = 1024 * 1024;
  for (const auto& entry : pkg.entries()) {
    const std::string_view name = entry.name;
    if (name.size() < 16 || LowerAscii(std::string(name.substr(0, 7))) != "usrdir/") continue;
    const auto group_end = name.find('/', 7);
    if (group_end == name.npos) continue;
    const auto relative = name.substr(group_end + 1);
    const auto lower = LowerAscii(std::string(relative));
    if (!lower.starts_with("songs/")) continue;
    const auto group_name = std::string(name.substr(7, group_end - 7));
    if (group_name.empty()) continue;
    auto& group = groups[group_name];
    group.name = group_name;
    if (lower == "songs/songs.dta" && entry.size <= 2 * mib) {
      group.metadata = &entry;
      continue;
    }
    const auto stem_end = lower.find('/', 6);
    if (stem_end == lower.npos) continue;
    const auto asset = lower.substr(stem_end + 1);
    const bool direct = asset.find('/') == asset.npos;
    const bool midi = direct && (asset.ends_with(".mid") || asset.ends_with(".mid.edat")) &&
                      entry.size <= 16 * mib;
    const bool audio = direct && asset.ends_with(".mogg") && entry.size <= kSourceAudioLimit;
    const bool art = asset.starts_with("gen/") && asset.find('/', 4) == asset.npos &&
                     asset.ends_with("_keep.png_ps3") && entry.size <= 2 * mib;
    if (midi || audio || art) {
      const auto filename = relative.substr(relative.rfind('/') + 1);
      const auto path = fs::u8path(lower.substr(0, stem_end + (art ? 5 : 0))) / fs::u8path(filename);
      group.assets.push_back({&entry, path});
    }
  }
  std::vector<Ps3PkgGroup> result;
  for (auto& [name, group] : groups) {
    if (group.metadata) result.push_back(std::move(group));
  }
  return result;
}

std::optional<uint64_t> PreparePs3Pkg(NativeSongPkg& pkg, const fs::path& source,
                                     std::span<const Ps3PkgGroup> groups,
                                     const GenerationTarget& target, const std::string& key,
                                     const RapFallbacks& rap_fallbacks,
                                     const std::set<fs::path>& licenses,
                                     const std::set<uint32_t>& published_ids,
                                     const std::string& generation, uint64_t remaining_bytes,
                                     std::vector<std::string>& rejected, std::string& error,
                                     std::stop_token stop, bool deep) {
  const auto& output = target.path;
  std::error_code ec;
  fs::create_directories(output.parent_path(), ec);
  const auto scratch = output.parent_path().parent_path() /
                       (".pkg-" + std::to_string(std::random_device{}()));
  if (ec || !fs::create_directory(scratch, ec)) {
    error = "cannot allocate PS3 package staging path";
    return {};
  }
  StagingDirectory staging{scratch};
  std::vector<NativePs3Song> songs;
  const auto staging_budget = std::min(remaining_bytes, kCacheBudget / 2);
  uint64_t staged = 0;
  for (size_t i = 0; i < groups.size(); ++i) {
    if (stop.stop_requested()) break;
    const auto& group = groups[i];
    if (group.metadata->size > staging_budget - staged) {
      rejected.push_back(group.name + ": PS3 package staging budget exhausted");
      continue;
    }
    const auto root = scratch / std::to_string(i);
    fs::create_directories(root / "songs", ec);
    std::string reason;
    if (ec || !pkg.Stage(*group.metadata, root / "songs/songs.dta", reason, stop)) {
      rejected.push_back(group.name + ": cannot stage songs.dta " + reason);
      continue;
    }
    staged += group.metadata->size;
    for (const auto& asset : group.assets) {
      if (stop.stop_requested()) break;
      const auto destination = root / asset.relative;
      if (asset.entry->size > staging_budget - staged) {
        rejected.push_back(asset.entry->name + ": PS3 package staging budget exhausted");
        continue;
      }
      fs::create_directories(destination.parent_path(), ec);
      if (ec || !pkg.Stage(*asset.entry, destination, reason, stop)) {
        rejected.push_back(asset.entry->name + ": cannot stage PS3 song asset " + reason);
        continue;
      }
      staged += asset.entry->size;
    }
    auto pack = ReadNativePs3Pack(root, reason, group.name, source.parent_path());
    if (!pack) {
      rejected.push_back(group.name + ": " + (reason.empty() ? "unreadable song group" : reason));
      continue;
    }
    for (auto& issue : pack->rejected) rejected.push_back(group.name + ": " + std::move(issue));
    for (auto& song : pack->songs) {
      if (songs.size() == 512) break;
      const auto adjacent_rap = NativePs3MidiRapPath(song.midi, song.rap_directory);
      if (const auto found = rap_fallbacks.find(adjacent_rap); found != rap_fallbacks.end()) {
        song.fallback_raps = found->second;
      }
      songs.push_back(std::move(song));
    }
  }
  std::vector<Ps3Record> records;
  std::set<uint32_t> ids;
  for (const auto& song : songs) {
    const auto identity = util::HashHex(key + "/" + song.group + "/" + song.key);
    const auto id = NativeSongId(identity);
    if (published_ids.contains(id) || !ids.insert(id).second) {
      rejected.push_back(song.key + ": duplicate PS3 package song identity");
      continue;
    }
    records.push_back({&song, "ns_" + identity.substr(0, 24), id});
  }
  return PreparePs3(records, target, generation, [&] {
    std::string ignored;
    auto current = NativeSongPkg::Open(source, ignored, stop);
    return current && PkgGeneration(source, *current, licenses) == generation &&
           (!deep || PkgGeneration(source, *current, licenses, true, stop) == target.source_hash);
  }, remaining_bytes, rejected, error, stop);
}

}  // namespace

bool IsNativeSongAssetPath(const fs::path& path) {
  const auto name = LowerAscii(Utf8FileName(path));
  const auto dot = name.rfind('.');
  const auto ext = dot == name.npos ? std::string_view{} : std::string_view(name).substr(dot);
  return name == "song.ini" || name == "param.sfo" || IsNativeSongAudioName(name) ||
      ext.ends_with("_ps4") || ext.ends_with("_ps3") || ext.ends_with("_xbox") ||
      ext == ".mogg" || ext == ".moggsong" || ext == ".rbsong" ||
      ext == ".dta" || ext == ".dtb" || ext == ".mid" || ext == ".midi" || ext == ".chart" ||
      ext == ".edat" || ext == ".rap" || ext == ".pkg" || ext == ".sng" || ext == ".yargsong" ||
      ext == ".png" || ext == ".jpg" || ext == ".jpeg" || ext == ".bmp";
}

void AppendNativeSongFolders(const std::vector<fs::path>& roots, const fs::path& cache,
                             LibraryScanResult& library, bool retry_rejected,
                             std::stop_token stop, bool deep_refresh,
                             const NativeSongScanObserver& observer) {
  if (roots.empty() || cache.empty() || stop.stop_requested()) return;
  if (!EnsureNativeSongCacheSession(cache, kCacheBudget, !retry_rejected, stop)) {
    library.rejected.push_back({"native song cache", "cannot lease the preparation cache"});
    return;
  }
  struct NativeLibrary {
    const fs::path* configured_root;
    std::optional<RapLibrary> shared_raps;
  };
  std::vector<DlcScanDirectory> pending;
  std::map<fs::path, NativeLibrary> rap_libraries;
  for (const auto& root : roots) {
    std::error_code ec;
    auto resolved = fs::canonical(root, ec);
    if (!ec && rap_libraries.try_emplace(resolved, &root, std::nullopt).second) {
      pending.push_back({std::move(resolved), 0, &root});
    }
  }
  const auto add_shared_raps = [&](const fs::path& expected, std::vector<fs::path>& candidates,
                                   std::set<fs::path>& licenses) {
    // The nearest configured ancestor owns the shared license collection.
    for (auto root = expected.parent_path(); !root.empty();) {
      if (const auto library_root = rap_libraries.find(root); library_root != rap_libraries.end()) {
        auto& shared = library_root->second.shared_raps;
        if (!shared) shared = ReadSharedRaps(root, stop);
        licenses.insert(root / expected.filename());
        licenses.insert(root / "raps" / expected.filename());
        if (const auto found = shared->find(LowerAscii(Utf8FileName(expected))); found != shared->end()) {
          for (const auto& path : found->second) AddRapFallback(candidates, expected, path);
        }
        return;
      }
      auto parent = root.parent_path();
      if (parent == root) break;
      root = std::move(parent);
    }
  };
  std::ranges::sort(pending, std::greater<>{}, &DlcScanDirectory::path);
  PreparationBudget budget;
  std::unique_ptr<PreparationIndex> index;
  if (observer.inventory) index = std::make_unique<PreparationIndex>(cache, !deep_refresh);
  size_t entries_left = kEntryBudget;
  std::set<fs::path> visited;
  std::set<uint32_t> song_ids;
  std::set<std::string> package_names;
  for (const auto& item : library.items) {
    if (item.title_id == kIdentity.title_id && item.content_type == kIdentity.content_type)
      package_names.insert(LowerAscii(item.GuestFileName()));
  }
  const auto append = [&](LibraryScanResult& output, std::set<uint32_t>& ids,
                          std::set<std::string>& names, const fs::path& path,
                          const std::string& generation, bool archive,
                          auto hash_source, auto prepare, std::vector<std::string>* pack_rejected = nullptr,
                          const fs::path& loose_ini = {}, const fs::path& original_folder = {},
                          const fs::path& stream = {}, const std::function<bool()>& still_current = {}) {
    const auto display = PathUtf8(path);
    const auto identity = util::HashHex(display);
    const auto key = "ns_" + identity.substr(0, 24);
    const auto package_name = key + std::string(kGuestPackageSuffix);
    const uint32_t id = NativeSongId(identity);
    if (names.contains(package_name)) {
      output.rejected.push_back({display, "native song identity collides"});
      return;
    }
    auto prepared = FindGeneration(cache / key, generation, index.get());
    if (!prepared) {
      output.rejected.push_back({display, "cannot allocate a cache generation"});
      return;
    }
    const bool partial = prepared->assets && !prepared->assets->rejected.empty();
    const bool retry_pack = retry_rejected && pack_rejected && prepared->assets &&
                            (partial || prepared->assets->source_hash.empty());
    bool upgrade_legacy = false;
    if (prepared->assets && prepared->assets->source_hash.empty()) {
      if (archive) {
        upgrade_legacy = NativeSongArchiveNeedsRepreparation(path);
      } else if (!loose_ini.empty()) {
        std::string unused;
        const auto ini = ReadIni(loose_ini, unused);
        upgrade_legacy = ini && (ini->preview_start_ms.value_or(0) != 0 ||
                                 ini->preview_end_ms.value_or(0) != 0);
      }
    }
    auto source_hash = deep_refresh || retry_pack ? hash_source() : std::optional<std::string>{};
    const bool changed = deep_refresh && prepared->assets && source_hash &&
                         *source_hash != prepared->assets->source_hash;
    if (deep_refresh && !source_hash) {
      if (!stop.stop_requested()) output.rejected.push_back({display, "cannot read source for deep refresh"});
      if (!prepared->assets || !stream.empty() || stop.stop_requested()) return;
    }
    if (!prepared->assets || changed || upgrade_legacy || (retry_pack && source_hash)) {
      if (!retry_rejected && !deep_refresh) {
        const auto rejection = cache / key / ("rejected-" + generation);
        if (auto reason = ReadBounded(rejection, 2048)) {
          if (reason->starts_with("current: ")) {
            output.rejected.push_back({display, reason->substr(9)});
            return;
          }
          if (!archive || !NativeSongArchiveNeedsRepreparation(path)) {
            output.rejected.push_back({display, std::move(*reason)});
            return;
          }
        }
      }
      uint64_t available;
      {
        const std::lock_guard lock(budget.mutex);
        if (!budget.used) budget.used = std::min(kCacheBudget, UsedCacheBytes(cache));
        if (*budget.used >= kCachePressure) MarkNativeSongCachePressure(cache);
        available = kCacheBudget - *budget.used;
      }
      // A streamed source is already read in full for Vorbis validation. Its
      // first explicit deep refresh upgrades the stamp to a content digest.
      if (!source_hash && !stream.empty()) source_hash = generation;
      if (!source_hash) source_hash = hash_source();
      if (!source_hash) {
        if (!stop.stop_requested()) output.rejected.push_back({display, "cannot read source for preparation"});
        return;
      }
      const auto parent = prepared->path.parent_path();
      const auto* retain = retry_pack && *source_hash == prepared->assets->source_hash
                               ? &*prepared->assets : nullptr;
      GenerationTarget target{budget, prepared->assets ? ExtraGeneration(parent, generation) : prepared->path,
                              *source_hash, retain};
      std::string error;
      const auto added_bytes = prepare(target, key, id, available, error);
      if (added_bytes) {
        {
          const std::lock_guard lock(budget.mutex);
          if (*budget.used >= kCachePressure) MarkNativeSongCachePressure(cache);
        }
        auto completed = ReadPrepared(target.path, index.get());
        if (completed && completed->source_hash == target.source_hash) {
          if (auto selected = SelectGeneration(parent, generation,
                                               {std::move(target.path), std::move(completed)}, error)) {
            prepared = std::move(selected);
            std::error_code ec;
            fs::remove(parent / ("rejected-" + generation), ec);
          }
        } else if (!retain) {
          error = "cannot read prepared song generation";
        }
      } else if (error.empty()) {
        error = "cannot prepare native song assets";
      }
      if (!error.empty()) output.rejected.push_back({display, std::move(error)});
      if (stop.stop_requested()) return;
    }
    if (!prepared->assets) return;
    // A previous normalized copy remains playable if refresh fails. A stale
    // seek map cannot safely refer to the changed bytes of a live stream.
    if (!stream.empty() && changed && prepared->assets->source_hash != *source_hash) return;
    if (pack_rejected) {
      pack_rejected->insert(pack_rejected->end(), prepared->assets->rejected.begin(),
                            prepared->assets->rejected.end());
      std::ranges::sort(*pack_rejected);
      const auto duplicates = std::ranges::unique(*pack_rejected);
      pack_rejected->erase(duplicates.begin(), duplicates.end());
    }
    if (std::ranges::any_of(prepared->assets->song_ids, [&](uint32_t song) { return ids.contains(song); })) {
      output.rejected.push_back({display, "prepared song identity collides"});
      return;
    }
    if (!stream.empty() && !prepared->assets->recovered_tail && (!prepared->assets->streamed_offset ||
        !observer.bind_audio(prepared->path, stream, prepared->assets->streamed_offset) ||
        !still_current())) {
      output.rejected.push_back({display, "cannot bind streamed song audio"});
      return;
    }
    if (prepared->assets->recovered_tail) output.recovered_tails.push_back(display);
    names.insert(package_name);
    ids.insert(prepared->assets->song_ids.begin(), prepared->assets->song_ids.end());
    output.items.push_back({prepared->path, package_name, kIdentity.title_id, kIdentity.content_type,
                             original_folder});
    if (&output == &library && observer.prepared) observer.prepared(prepared->path);
  };
  // Inventory once so preparation has a stable denominator without rescanning the
  // tree. One source can be a loose song, a multi-song pack, or an archive.
  struct SongDirectory {
    fs::path path;
    SourceFiles files;
    std::optional<NativePs3Pack> ps3;
    std::optional<std::string> ps3_metadata_stamp;
  };
  const auto metadata_stamp = [&](const fs::path& file) {
    return Fingerprint(std::span(&file, 1), kSourceAudioLimit, false, stop);
  };
  std::vector<SongDirectory> sources;
  uint32_t total = 0;
  for (size_t seen = 0; !pending.empty() && seen < kDirectoryBudget && entries_left != 0;
       ++seen) {
    if (stop.stop_requested()) return;
    auto [directory, depth, scan_root] = std::move(pending.back());
    pending.pop_back();
    if (!visited.insert(directory).second || directory == cache) continue;
    // A configured root gets its full depth allowance even if an outer root reaches it first.
    if (const auto root = rap_libraries.find(directory); root != rap_libraries.end()) {
      depth = 0;
      scan_root = root->second.configured_root;
    }

    auto files = InspectDirectory(directory, entries_left, observer.inventory);
    if (entries_left == 0) break;
    const bool loose_song = files.known.contains("song.ini");
    std::optional<NativePs3Pack> ps3;
    if (!loose_song && std::ranges::any_of(files.children, [](const auto& child) {
          return LowerAscii(Utf8FileName(child)) == "songs";
        })) {
      std::string error;
      ps3 = ReadNativePs3Pack(directory, error);
      if (!error.empty()) library.rejected.push_back({PathUtf8(directory), std::move(error)});
    }
    if (!loose_song && !ps3) {
      if (depth < kMaxDlcFolderDepth) {
        std::sort(files.children.begin(), files.children.end(), std::greater<>{});
        for (auto& child : files.children) {
          pending.push_back({std::move(child), depth + 1, scan_root});
        }
      } else if (!files.children.empty()) {
        library.depth_limited_roots.insert(LibraryRootKey(*scan_root));
      }
    }
    const auto count = files.rb4_metadata.size() + (loose_song || ps3 ? 1 : files.archives.size());
    if (!count) continue;
    total += static_cast<uint32_t>(count);
    files.children.clear();
    if (observer.workers > 1 && !ps3 && !loose_song && files.rb4_metadata.empty() &&
        files.archives.size() > 1) {
      // A flat collection of archives still has one work item per source.
      std::ranges::sort(files.archives);
      for (auto& archive : files.archives) {
        SourceFiles single;
        single.archives.push_back(std::move(archive));
        sources.push_back({directory, std::move(single), {}, {}});
      }
      continue;
    }
    auto stamp = ps3 ? metadata_stamp(ps3->metadata) : std::nullopt;
    sources.push_back({std::move(directory), std::move(files), std::move(ps3), std::move(stamp)});
  }
  if (!pending.empty() || entries_left == 0)
    library.rejected.push_back({"native song folders", "directory scan limit reached"});

  uint32_t scanned = 0;
  if (observer.progress) observer.progress(scanned, total);
  std::mutex progress_mutex;
  const auto scan_source = [&](auto prepare) {
    prepare();
    if (!stop.stop_requested() && observer.progress) {
      const std::lock_guard lock(progress_mutex);
      observer.progress(++scanned, total);
    }
  };
  const auto process = [&](SongDirectory& work, LibraryScanResult& output,
                           std::set<uint32_t>& ids, std::set<std::string>& names) {
    auto& [directory, files, pack, ps3_metadata_stamp] = work;
    if (stop.stop_requested()) return;
    std::ranges::sort(files.rb4_metadata);
    for (const auto& metadata : files.rb4_metadata) {
      if (stop.stop_requested()) return;
      scan_source([&] {
        const auto display = PathUtf8(metadata);
        if (files.ambiguous) {
          output.rejected.push_back({display, "case-duplicate RB4 song files"});
          return;
        }
        const auto stem = LowerAscii(PathUtf8(metadata.stem()));
        const auto find = [&](const std::string& suffix) {
          const auto found = files.known.find(stem + suffix);
          return found == files.known.end() ? fs::path{} : found->second;
        };
        const Rb4Source source{metadata, find(".rbmid_ps4"), find(".mogg"), find(".mogg.dta"), find(".png_ps4")};
        if (source.midi.empty() || source.mogg.empty() || source.audio.empty()) {
          output.rejected.push_back({display, "extracted RB4 song requires matching .rbmid_ps4, .mogg and .mogg.dta files"});
          return;
        }
        const std::array dependencies{source.metadata, source.midi, source.mogg, source.audio, source.artwork};
        const auto fingerprint = [&](bool deep = false) {
          return Fingerprint(dependencies, kSourceAudioLimit, deep, stop, false,
                             observer.bind_audio ? "native-song-rb4-stream-1" : "native-song-rb4-1");
        };
        const auto generation = fingerprint();
        if (!generation) {
          output.rejected.push_back({display, "cannot fingerprint RB4 song assets"});
          return;
        }
        append(output, ids, names, metadata, *generation, false, [&] { return fingerprint(true); },
               [&](const GenerationTarget& target, const auto& key, uint32_t id,
                   uint64_t remaining, std::string& reason) {
          return PrepareRb4(source, target, key, id, bool(observer.bind_audio), [&] {
            return fingerprint() == generation &&
                   (!deep_refresh || fingerprint(true) == target.source_hash);
          }, remaining, reason, stop);
        }, nullptr, {}, directory, observer.bind_audio ? source.mogg : fs::path{},
           [&] { return fingerprint() == generation; });
      });
    }
    if (pack) {
      scan_source([&] {
        for (auto& rejected : pack->rejected) {
          output.rejected.push_back({PathUtf8(directory), std::move(rejected)});
        }
        const auto pack_identity = directory / ".ps3";
        std::vector<Ps3Record> records;
        std::vector<fs::path> dependencies{pack->metadata};
        std::set<fs::path> licenses;
        std::set<uint32_t> pack_ids;
        std::ranges::sort(files.raps);
        const auto pack_rap_name = LowerAscii(Utf8FileName(directory)) + ".rap";
        for (auto& song : pack->songs) {
          const auto identity = util::HashHex(PathUtf8(pack_identity / song.key));
          const auto id = NativeSongId(identity);
          if (ids.contains(id) || !pack_ids.insert(id).second) {
            output.rejected.push_back({PathUtf8(directory), song.key + ": song identity collides"});
            continue;
          }
          records.push_back({&song, "ns_" + identity.substr(0, 24), id});
          dependencies.insert(dependencies.end(), {song.midi, song.mogg, song.artwork});
          if (const auto rap = NativePs3MidiRapPath(song.midi, song.rap_directory); !rap.empty()) {
            licenses.insert(rap);
            const auto id_name = LowerAscii(Utf8FileName(rap));
            const auto song_rap_name = LowerAscii(Utf8FileName(song.midi.parent_path())) + ".rap";
            for (const auto& local : files.raps) {
              const auto name = LowerAscii(Utf8FileName(local));
              if (files.raps.size() == 1 || name == id_name ||
                  name == song_rap_name || name == pack_rap_name) {
                AddRapFallback(song.fallback_raps, rap, local);
              }
            }
            add_shared_raps(rap, song.fallback_raps, licenses);
            licenses.insert(song.fallback_raps.begin(), song.fallback_raps.end());
          }
        }
        if (!records.empty()) {
          const auto fingerprint = [&](bool deep = false) {
            return WithLicenses(Fingerprint(dependencies, kSourceAudioLimit, deep, stop, true), licenses);
          };
          const auto generation = fingerprint();
          if (!generation) {
            output.rejected.push_back({PathUtf8(directory), "cannot fingerprint PS3 assets"});
            return;
          }
          if (!ps3_metadata_stamp || metadata_stamp(pack->metadata) != ps3_metadata_stamp) {
            output.rejected.push_back({PathUtf8(directory), "PS3 metadata changed during discovery"});
            return;
          }
          std::vector<std::string> rejected;
          append(output, ids, names, pack_identity, *generation, false, [&] { return fingerprint(true); },
                 [&](const GenerationTarget& target, const auto&, uint32_t,
                     uint64_t remaining, std::string& reason) {
            return PreparePs3(records, target, *generation, [&] {
              return fingerprint() == generation &&
                     (!deep_refresh || fingerprint(true) == target.source_hash);
            }, remaining, rejected, reason, stop);
          }, &rejected, {}, directory);
          for (auto& entry : rejected) {
            output.rejected.push_back({PathUtf8(directory), std::move(entry)});
          }
        }
      });
      return;
    }
    if (!files.known.contains("song.ini")) {
      std::sort(files.archives.begin(), files.archives.end());
      for (const auto& archive : files.archives) {
        if (stop.stop_requested()) return;
        scan_source([&] {
          if (LowerAscii(PathUtf8(archive.extension())) == ".pkg") {
            std::string error;
            auto pkg = NativeSongPkg::Open(archive, error, stop);
            if (!pkg) {
              output.rejected.push_back({PathUtf8(archive), std::move(error)});
              return;
            }
            const auto groups = Ps3PkgGroups(*pkg);
            if (groups.empty()) {
              output.rejected.push_back({PathUtf8(archive), "PS3 package has no Rock Band song groups"});
              return;
            }
            auto pkg_rap = archive;
            pkg_rap.replace_extension(".rap");
            RapFallbacks rap_fallbacks;
            std::set<fs::path> licenses;
            std::array<uint8_t, kNativePs3EdatHeaderSize> header;
            for (const auto& group : groups) {
              for (const auto& asset : group.assets) {
                if (stop.stop_requested()) return;
                if (asset.entry->size < header.size() ||
                    !LowerAscii(PathUtf8(asset.relative.extension())).ends_with(".edat") ||
                    !pkg->Read(*asset.entry, 0, header, error)) continue;
                if (const auto rap = NativePs3MidiRapPath(header, archive.parent_path()); !rap.empty()) {
                  const auto [fallbacks, added] = rap_fallbacks.try_emplace(rap);
                  if (!added) continue;
                  auto& candidates = fallbacks->second;
                  AddRapFallback(candidates, rap, pkg_rap);
                  add_shared_raps(rap, candidates, licenses);
                  licenses.insert(rap);
                  licenses.insert(candidates.begin(), candidates.end());
                }
              }
            }
            const auto generation = PkgGeneration(archive, *pkg, licenses);
            if (!generation) {
              output.rejected.push_back({PathUtf8(archive), "cannot fingerprint PS3 package"});
              return;
            }
            std::vector<std::string> rejected;
            append(output, ids, names, archive, *generation, false, [&] { return PkgGeneration(archive, *pkg, licenses, true, stop); },
                   [&](const GenerationTarget& target, const auto& key, uint32_t,
                       uint64_t remaining, std::string& reason) {
              return PreparePs3Pkg(*pkg, archive, groups, target, key, rap_fallbacks, licenses, ids,
                                   *generation, remaining, rejected, reason, stop, deep_refresh);
            }, &rejected);
            for (auto& reason : rejected) {
              output.rejected.push_back({PathUtf8(archive), std::move(reason)});
            }
            return;
          }
          const auto generation = ArchiveGeneration(archive);
          if (!generation) {
            output.rejected.push_back({PathUtf8(archive), "cannot fingerprint song archive"});
            return;
          }
          append(output, ids, names, archive, *generation, true, [&] { return ArchiveGeneration(archive, true, stop); },
                 [&](const GenerationTarget& target, const auto& key, uint32_t id,
                     uint64_t remaining, std::string& error) {
            return PrepareArchive(archive, target, key, id, *generation, remaining, error, stop, deep_refresh);
          });
        });
      }
      return;
    }
    scan_source([&] {
      std::string error;
      const auto source = ClassifyFolder(files, error);
      std::optional<std::string> generation;
      if (source) generation = GenerationKey(*source);
      if (!source || !generation) {
        output.rejected.push_back({PathUtf8(directory),
                                    error.empty() ? "cannot fingerprint native song files" : error});
        return;
      }

      append(output, ids, names, directory, *generation, false, [&] { return GenerationKey(*source, true, stop); },
             [&](const GenerationTarget& target, const auto& key, uint32_t id,
                 uint64_t remaining, std::string& reason) {
        return PrepareFolder(*source, target, key, id, *generation, remaining, reason, stop, deep_refresh);
      }, nullptr, source->ini, directory);
    });
  };

  // Packs resolve shared licenses and filter individual records against earlier
  // IDs. Drain independent work before processing one of these in source order.
  const auto independent = [](const SongDirectory& source) {
    return !source.ps3 && std::ranges::none_of(source.files.archives, [](const auto& file) {
      return LowerAscii(PathUtf8(file.extension())) == ".pkg";
    });
  };
  const auto workers = std::clamp(observer.workers, 1u, 8u);
  for (size_t first = 0; first < sources.size() && !stop.stop_requested();) {
    if (workers == 1 || !independent(sources[first])) {
      process(sources[first++], library, song_ids, package_names);
      continue;
    }
    // Bound completed-but-unpublished work, especially before the first menu track.
    size_t end = first + 1;
    while (end < sources.size() && end - first < workers * 2 && independent(sources[end])) ++end;
    std::vector<LibraryScanResult> results(end - first);
    std::atomic<size_t> next{first};
    const auto run = [&] {
      while (!stop.stop_requested()) {
        const size_t index = next.fetch_add(1, std::memory_order_relaxed);
        if (index >= end) return;
        std::set<uint32_t> ids;
        std::set<std::string> names;
        process(sources[index], results[index - first], ids, names);
      }
    };
    std::vector<std::future<void>> helpers;
    for (size_t i = 1; i < workers && i < results.size(); ++i) {
      try {
        helpers.push_back(std::async(std::launch::async, run));
      } catch (const std::system_error&) {
        break;
      }
    }
    run();
    for (auto& helper : helpers) helper.get();
    if (stop.stop_requested()) return;
    for (auto& result : results) {
      for (auto& rejected : result.rejected) library.rejected.push_back(std::move(rejected));
      for (auto& path : result.recovered_tails) library.recovered_tails.push_back(std::move(path));
      for (auto& item : result.items) {
        // Each independent package has one song with the same ns_ key as its parent.
        const auto key = Utf8FileName(item.host_path.parent_path());
        const auto id = NativeSongId(std::string_view(key).substr(3));
        if (package_names.contains(item.file_name) || song_ids.contains(id)) {
          library.rejected.push_back({PathUtf8(item.host_path), "prepared song identity collides"});
          continue;
        }
        song_ids.insert(id);
        package_names.insert(item.file_name);
        if (observer.prepared) observer.prepared(item.host_path);
        library.items.push_back(std::move(item));
      }
    }
    first = end;
  }
  if (index && !stop.stop_requested()) {
    index->Save();
    if (observer.index_hits) observer.index_hits(index->Hits());
  }
}

}  // namespace rb_blitz::fs
