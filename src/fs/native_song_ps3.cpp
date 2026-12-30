// SPDX-License-Identifier: GPL-2.0-only
#include "fs/native_song_ps3.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <fstream>
#include <map>
#include <set>
#include <span>
#include <utility>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

#include "assets/texture_codec.h"
#include "fs/native_song_audio.h"
#include "fs/native_song_chart.h"
#include "fs/native_song_edat.h"
#include "fs/native_song_ps3_mogg.h"
#include "fs/native_song_rb4.h"
#include "hooks/menu_music_metadata.h"

namespace rb_blitz::fs {
namespace {

namespace fs = std::filesystem;
constexpr size_t kMaxMetadata = 2 * 1024 * 1024;
constexpr size_t kMaxArtwork = 2 * 1024 * 1024;
constexpr uint32_t kAlbumArtSize = 256;
constexpr uintmax_t kMaxMogg = 256ull * 1024 * 1024;
constexpr size_t kMaxEntries = 4096;
constexpr size_t kMaxSongRecords = 256;

std::string Lower(std::string_view value) {
  std::string result(value);
  for (auto& c : result) if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
  return result;
}

bool SimpleName(std::string_view text) {
  return !text.empty() && text.size() <= 120 && std::ranges::all_of(text, [](char c) {
    return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
           (c >= '0' && c <= '9') || c == '_' || c == '-';
  });
}

bool IsLink(const fs::path& path, const fs::file_status status) {
  if (fs::is_symlink(status)) return true;
#ifdef _WIN32
  const DWORD attributes = GetFileAttributesW(path.c_str());
  return attributes == INVALID_FILE_ATTRIBUTES || (attributes & FILE_ATTRIBUTE_REPARSE_POINT);
#else
  (void)path;
  return false;
#endif
}

struct Entry {
  fs::path path;
  bool directory = false;
};

using Directory = std::map<std::string, Entry, std::less<>>;

std::optional<Directory> Inspect(const fs::path& directory, size_t& budget) {
  std::error_code ec;
  const auto status = fs::symlink_status(directory, ec);
  if (ec || !fs::is_directory(status) || IsLink(directory, status)) return {};
  Directory entries;
  fs::directory_iterator iterator(directory, ec);
  const fs::directory_iterator end;
  for (; !ec && iterator != end; iterator.increment(ec)) {
    if (budget == 0) return {};
    --budget;
    std::error_code status_error;
    const auto type = iterator->symlink_status(status_error);
    if (status_error) return {};
    const auto filename = iterator->path().filename().u8string();
    const auto key = Lower(std::string_view(reinterpret_cast<const char*>(filename.data()),
                                            filename.size()));
    const bool directory_entry = fs::is_directory(type);
    const bool permitted = (directory_entry || fs::is_regular_file(type)) &&
                           !IsLink(iterator->path(), type);
    const auto [found, inserted] = entries.emplace(key, Entry{permitted ? iterator->path() : fs::path{},
                                                              directory_entry});
    if (!inserted) found->second.path.clear();
  }
  if (ec) return {};
  return entries;
}

fs::path Child(const Directory& directory, std::string_view name, bool is_directory = false) {
  const auto found = directory.find(name);
  if (found == directory.end() || found->second.directory != is_directory) return {};
  return found->second.path;
}

std::optional<std::string> ReadBounded(const fs::path& path, size_t limit) {
  std::ifstream input(path, std::ios::binary | std::ios::ate);
  const auto size = input.tellg();
  if (size <= 0 || size > static_cast<std::streamoff>(limit)) return {};
  std::string data(static_cast<size_t>(size), '\0');
  input.seekg(0);
  if (!input.read(data.data(), size)) return {};
  return data;
}

template <typename T>
std::span<const uint8_t> Bytes(const T& text) {
  return {reinterpret_cast<const uint8_t*>(text.data()), text.size()};
}

bool Space(char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; }

// Only identifies record and field boundaries. The existing metadata reader validates each record.
bool SkipSpace(std::string_view text, size_t& pos) {
  while (pos < text.size()) {
    const char c = text[pos];
    if (Space(c)) {
      ++pos;
    } else if (c == ';') {
      const auto end = text.find('\n', pos);
      pos = end == std::string_view::npos ? text.size() : end + 1;
    } else if (text.substr(pos, 2) == "/*") {
      const auto end = text.find("*/", pos + 2);
      if (end == std::string_view::npos) return false;
      pos = end + 2;
    } else {
      return true;
    }
  }
  return true;
}

bool SkipQuoted(std::string_view text, size_t& pos) {
  const char quote = text[pos++];
  while (pos < text.size()) {
    const char c = text[pos++];
    if (c == quote) return true;
    if (c == '\\' && pos < text.size() && (text[pos] == quote || text[pos] == '\\')) ++pos;
  }
  return false;
}

using Tokens = std::vector<std::string_view>;

std::optional<Tokens> DtaTokens(std::string_view text) {
  Tokens tokens;
  size_t pos = 0;
  while (pos < text.size()) {
    if (!SkipSpace(text, pos)) return {};
    if (pos == text.size()) break;
    const size_t start = pos;
    if (text[pos] == '(') {
      int depth = 0;
      do {
        if (!SkipSpace(text, pos) || pos == text.size()) return {};
        const char c = text[pos];
        if (c == '\'' || c == '"') {
          if (!SkipQuoted(text, pos)) return {};
        } else {
          ++pos;
          if (c == '(') ++depth;
          if (c == ')') --depth;
          if (depth > 64) return {};
        }
      } while (depth != 0);
    } else if (text[pos] == '\'' || text[pos] == '"') {
      if (!SkipQuoted(text, pos)) return {};
    } else {
      while (pos < text.size() && !Space(text[pos]) && text[pos] != '(' &&
             text[pos] != ')' && text[pos] != ';') ++pos;
      if (start == pos) return {};
    }
    if (tokens.size() == kMaxEntries) return {};
    tokens.push_back(text.substr(start, pos - start));
  }
  return tokens;
}

std::optional<Tokens> Group(std::string_view token) {
  if (token.size() < 2 || token.front() != '(' || token.back() != ')') return {};
  return DtaTokens(token.substr(1, token.size() - 2));
}

std::string_view Atom(std::string_view token) {
  if (token.size() > 1 && (token.front() == '\'' || token.front() == '"') &&
      token.back() == token.front()) return token.substr(1, token.size() - 2);
  return token;
}

using Fields = std::map<std::string_view, Tokens, std::less<>>;

std::optional<Fields> IndexFields(std::span<const std::string_view> children) {
  Fields result;
  for (const auto child : children) {
    auto group = Group(child);
    if (!group || group->empty()) return {};
    const auto field = Atom(group->front());
    if (!SimpleName(field) || !result.emplace(field, std::move(*group)).second) return {};
  }
  return result;
}

std::optional<Fields> RecordFields(std::string_view record) {
  const auto group = Group(record);
  if (!group || group->size() < 2) return {};
  return IndexFields(std::span{*group}.subspan(1));
}

std::optional<std::string> StaticRecord(std::string_view record) {
  const auto group = Group(record);
  if (!group || group->size() < 2) return {};
  std::string result(record);
  for (const auto child : std::span{*group}.subspan(1)) {
    const auto field = Group(child);
    // Older retail DLC supplies this guest-version predicate. Prepared DLC has
    // its own version and never evaluates expressions from the source.
    if (field && *field == Tokens{"fake", "{==", "$SONG_VERSION", "0}"}) {
      result.erase(child.data() - record.data(), child.size());
      break;
    }
  }
  if (!shell_music::IsStaticSongMetadata(Bytes(result), false, nullptr) || !RecordFields(result)) {
    return {};
  }
  return result;
}

bool FindRecords(std::string_view input, Tokens& records, int wrappers = 0) {
  const auto tokens = DtaTokens(input);
  if (!tokens) return false;
  for (const auto token : *tokens) {
    const auto group = Group(token);
    if (!group || group->empty()) return false;
    if (group->front().starts_with('(') || Atom(group->front()) == "songs") {
      if (wrappers == 2) return false;
      const size_t open = group->front().starts_with('(') ? 1 :
          static_cast<size_t>(group->front().data() - token.data()) + group->front().size();
      if (!FindRecords(token.substr(open, token.size() - open - 1), records, wrappers + 1)) return false;
    } else {
      if (records.size() == kMaxSongRecords) return false;
      records.push_back(token);
    }
  }
  return true;
}

std::optional<std::pair<std::string, std::string>> StreamPath(std::string path) {
  std::ranges::replace(path, '\\', '/');
  if (!Lower(path).starts_with("songs/")) return {};
  std::string_view body(path);
  body.remove_prefix(6);
  const auto slash = body.find('/');
  if (slash == std::string_view::npos || !SimpleName(body.substr(0, slash)) ||
      !SimpleName(body.substr(slash + 1))) return {};
  return std::pair{Lower(body.substr(0, slash)), Lower(body.substr(slash + 1))};
}

bool ReadMagic(const fs::path& path, std::string_view expected) {
  std::array<char, 4> magic{};
  std::ifstream stream(path, std::ios::binary);
  return stream.read(magic.data(), magic.size()) && std::string_view(magic.data(), magic.size()) == expected;
}

std::optional<int> Number(std::string_view token, int low, int high) {
  int value = 0;
  const auto result = std::from_chars(token.data(), token.data() + token.size(), value);
  if (result.ec != std::errc{} || result.ptr != token.data() + token.size() ||
      value < low || value > high) return {};
  return value;
}

bool Decimal(std::string_view token, int limit) {
  if (token.starts_with('-') || token.starts_with('+')) token.remove_prefix(1);
  const auto split = token.find('.');
  if (split == std::string_view::npos) return Number(token, 0, limit).has_value();
  const auto whole = Number(token.substr(0, split), 0, limit);
  const auto fraction = token.substr(split + 1);
  return whole && !fraction.empty() && fraction.size() <= 8 &&
         std::ranges::all_of(fraction, [whole, limit](char c) {
           return c >= '0' && c <= (*whole == limit ? '0' : '9');
         });
}

constexpr std::array<std::string_view, static_cast<size_t>(NativeSongPart::kCount)> kPartNames{
    "drum", "bass", "guitar", "vocals", "keys"};

bool AudioFields(const Fields& fields, uint32_t channels, const NativeSongParts& parts) {
  for (auto name : {"pans", "vols", "cores"}) {
    const auto found = fields.find(name);
    if (found == fields.end() || found->second.size() != 2) return false;
    const auto values = Group(found->second[1]);
    if (!values || values->size() != channels) return false;
    for (auto token : *values) {
      const std::string_view field(name);
      if (field == "cores" ? !Number(token, -1, 1) : !Decimal(token, field == "pans" ? 1 : 150)) return false;
    }
  }
  const auto tracks = fields.find("tracks");
  if (tracks == fields.end() || tracks->second.size() != 2) return false;
  const auto groups = Group(tracks->second[1]);
  if (!groups) return false;
  std::set<std::string_view> names;
  std::set<int> indices;
  for (auto entry : *groups) {
    const auto pair = Group(entry);
    if (!pair || pair->size() != 2) return false;
    const auto name = Atom((*pair)[0]);
    if (std::ranges::find(kPartNames, name) == kPartNames.end() || !names.insert(name).second) {
      return false;
    }
    const auto group = Group((*pair)[1]);
    const auto values = group.value_or(Tokens{(*pair)[1]});
    if (values.empty()) return false;
    for (auto token : values) {
      const auto index = Number(token, 0, static_cast<int>(channels) - 1);
      if (!index || !indices.insert(*index).second) return false;
    }
  }
  for (size_t i = 0; i < kPartNames.size(); ++i) {
    if (parts[i] && !names.contains(kPartNames[i])) return false;
  }
  if (const auto crowd = fields.find("crowd_channels"); crowd != fields.end()) {
    if (crowd->second.size() != 2) return false;
    const auto values = Group(crowd->second[1]);
    if (!values || values->empty()) return false;
    for (const auto token : *values) {
      const auto index = Number(token, 0, static_cast<int>(channels) - 1);
      if (!index || !indices.insert(*index).second) return false;
    }
  }
  if (const auto counts = fields.find("tracks_count"); counts != fields.end()) {
    if (counts->second.size() != 2) return false;
    const auto values = Group(counts->second[1]);
    if (!values || values->empty() || values->size() > 6) return false;
    uint32_t sum = 0;
    for (auto token : *values) {
      const auto count = Number(token, 0, static_cast<int>(channels));
      if (!count) return false;
      sum += *count;
    }
    if (sum != channels) return false;
  }
  return true;
}

std::string Quote(std::string_view text) {
  std::string result(1, '"');
  for (const unsigned char byte : text.substr(0, 240)) {
    if (byte < 32 || byte == 127) { result += ' '; continue; }
    if (byte == '\\' || byte == '"') result += '\\';
    result += static_cast<char>(byte);
  }
  result += '"';
  return result;
}

void AddField(std::string& output, const Fields& fields, std::string_view key) {
  const auto found = fields.find(key);
  if (found == fields.end()) return;
  output += " (";
  for (size_t i = 0; i < found->second.size(); ++i) {
    if (i > 0) output += ' ';
    output += found->second[i];
  }
  output += ")\n";
}

bool Write(const fs::path& path, std::span<const uint8_t> bytes) {
  std::ofstream out(path, std::ios::binary);
  out.write(reinterpret_cast<const char*>(bytes.data()), bytes.size());
  out.close();
  return bool(out);
}

std::string ConvertPs3Artwork(const fs::path& source, uint32_t song_id) {
  if (source.empty()) return {};
  auto art = ReadBounded(source, kMaxArtwork);
  assets::TextureEnvelope envelope;
  if (!art || !assets::ParseTextureEnvelope(Bytes(*art).data(), art->size(), &envelope, nullptr) ||
      envelope.width > 512 || envelope.height > 512) {
    return {};
  }
  if (envelope.format == assets::TextureFormat::kDxt1) {
    assets::SwapSixteenBitWords(reinterpret_cast<uint8_t*>(art->data()) + assets::kTextureEnvelopeBytes,
                                art->size() - assets::kTextureEnvelopeBytes);
    return std::move(*art);
  }

  // Blitz's album art renderer expects DXT1. PS3 blocks use PC word order.
  std::vector<uint8_t> pixels(size_t(envelope.width) * envelope.height * 4);
  assets::DecodeDxt5(Bytes(*art).data() + assets::kTextureEnvelopeBytes,
                    envelope.width, envelope.height, pixels.data());
  std::vector<uint8_t> resized(kAlbumArtSize * kAlbumArtSize * 4);
  assets::ResizeRgba(pixels.data(), envelope.width, envelope.height, resized.data(),
                     kAlbumArtSize, kAlbumArtSize);
  return assets::BuildPlatformTexture(resized.data(), kAlbumArtSize, kAlbumArtSize,
                                      assets::TextureFormat::kDxt1, song_id, true);
}

}  // namespace

std::optional<std::string> NormalizeNativeRb4AudioDta(std::string_view text,
                                                     std::string& error,
                                                     NativeSongParts parts) {
  error.clear();
  const auto fail = [&]() -> std::optional<std::string> {
    error = "invalid RB4 MOGG channel layout";
    return {};
  };
  if (text.size() > 65536) return fail();
  const auto tokens = DtaTokens(text);
  const auto fields = tokens ? IndexFields(*tokens) : std::optional<Fields>{};
  if (!fields) return fail();
  // Reject paths, expressions and unrecognized fields; only audio routing is imported.
  for (const auto& [name, value] : *fields) {
    if (name != "tracks" && name != "pans" && name != "vols") return fail();
  }
  const auto pans = fields->find("pans"), vols = fields->find("vols"), tracks = fields->find("tracks");
  if (pans == fields->end() || vols == fields->end() || tracks == fields->end() ||
      pans->second.size() != 2 || vols->second.size() != 2 || tracks->second.size() != 2) return fail();
  const auto pan_values = Group(pans->second[1]), vol_values = Group(vols->second[1]);
  const auto groups = Group(tracks->second[1]);
  if (!pan_values || !vol_values || !groups || pan_values->empty() || pan_values->size() > 16 ||
      pan_values->size() != vol_values->size()) return fail();
  const auto channels = static_cast<uint32_t>(pan_values->size());
  std::map<std::string_view, std::vector<int>> mapped;
  std::set<int> used;
  for (const auto group : *groups) {
    const auto pair = Group(group);
    if (!pair || pair->size() != 2) return fail();
    const auto name = Atom((*pair)[0]);
    if (std::ranges::find(kPartNames, name) == kPartNames.end() && name != "fake" && name != "crowd") return fail();
    const auto indices = Group((*pair)[1]);
    if (!indices || indices->empty()) return fail();
    for (const auto token : *indices) {
      const auto index = Number(token, 0, static_cast<int>(channels) - 1);
      if (!index || !used.insert(*index).second) return fail();
      mapped[name].push_back(*index);
    }
  }
  // A chart can have one more playable lane than the export has stems.
  // Route it to an explicitly declared backing channel or stereo pair.
  const auto& backing = mapped["fake"];
  size_t next = 0;
  for (size_t i = 0; i < parts.size(); ++i) {
    if (!parts[i] || mapped.contains(kPartNames[i])) continue;
    if (next == backing.size()) return fail();
    auto& lane = mapped[kPartNames[i]];
    const int first = backing[next++];
    lane.push_back(first);
    if (next < backing.size() && backing[next] == first + 1 &&
        (*pan_values)[first].starts_with('-') && !(*pan_values)[first + 1].starts_with('-')) {
      lane.push_back(backing[next++]);
    }
  }
  std::string normalized = " (tracks (";
  for (const auto part : kPartNames) {
    if (!mapped.contains(part)) continue;
    normalized += " (" + std::string(part) + " (";
    for (const auto index : mapped[part]) normalized += std::to_string(index) + " ";
    normalized += "))";
  }
  normalized += "))\n";
  // RB4 exports use wide pan values on backing channels. Blitz accepts
  // stereo endpoints only. Keep authored instrument routing strict.
  normalized += " (pans (";
  for (size_t i = 0; i < channels; ++i) {
    auto value = (*pan_values)[i];
    if (!Decimal(value, 1)) {
      if (!Decimal(value, 3) || std::ranges::find(backing, int(i)) == backing.end()) return fail();
      value = value.starts_with('-') ? "-1.0" : "1.0";
    }
    normalized += std::string(value) + " ";
  }
  normalized += "))\n";
  AddField(normalized, *fields, "vols");
  normalized += " (cores (";
  for (uint32_t i = 0; i < channels; ++i) normalized += "-1 ";
  normalized += "))\n";
  if (mapped.contains("crowd")) {
    normalized += " (crowd_channels (";
    for (const auto index : mapped["crowd"]) normalized += std::to_string(index) + " ";
    normalized += "))\n";
  }
  const auto validated = DtaTokens(normalized);
  const auto indexed = validated ? IndexFields(*validated) : std::optional<Fields>{};
  if (!indexed || !AudioFields(*indexed, channels, {})) return fail();
  return normalized;
}

std::optional<NativePs3Pack> ReadNativePs3Pack(const std::filesystem::path& package_root,
                                             std::string& error, std::string_view group,
                                             const std::filesystem::path& rap_directory) {
  error.clear();
  size_t budget = kMaxEntries;
  const auto root = Inspect(package_root, budget);
  if (!root) return {};
  const auto songs = Inspect(Child(*root, "songs", true), budget);
  if (!songs) return {};
  NativePs3Pack result;
  result.metadata = Child(*songs, "songs.dta");
  if (result.metadata.empty()) return {};
  const auto data = ReadBounded(result.metadata, kMaxMetadata);
  if (!data || data->find('\0') != std::string::npos) {
    error = "invalid PS3 songs.dta size or contents";
    return {};
  }
  std::string_view input(*data);
  if (input.starts_with("\xEF\xBB\xBF")) input.remove_prefix(3);
  Tokens records;
  if (!FindRecords(input, records)) {
    error = "cannot identify PS3 songs.dta record boundaries";
    return {};
  }

  bool have_ps3 = !group.empty();
  const auto source_group = package_root.filename().u8string();
  const std::string group_name = group.empty() ? std::string(source_group.begin(), source_group.end()) :
                                                 std::string(group);
  const auto& licenses = rap_directory.empty() ? package_root : rap_directory;
  std::set<std::string> keys;
  for (const auto record : records) {
    auto normalized = StaticRecord(record);
    if (!normalized) { result.rejected.emplace_back("unsafe or incomplete songs.dta record"); continue; }
    const auto metadata = shell_music::ReadSongMetadata(Bytes(*normalized), false, nullptr);
    if (metadata.size() != 1) { result.rejected.emplace_back("unreadable song record"); continue; }
    const auto& item = metadata.front();
    const std::string label = SimpleName(item.key) ? item.key : "song record";
    const auto base = StreamPath(item.stream);
    if (!base) { result.rejected.push_back(label + ": unsafe song path"); continue; }
    const auto folder = Inspect(Child(*songs, base->first, true), budget);
    if (!folder) { result.rejected.push_back(label + ": missing or ambiguous song directory"); continue; }
    const auto gen = Inspect(Child(*folder, "gen", true), budget);
    const auto& stem = base->second;
    const auto edat = stem + ".mid.edat";
    const auto art = stem + "_keep.png_ps3";
    const bool platform_milo = gen && (gen->contains(stem + ".milo_ps3") || gen->contains("lipsync.milo_ps3"));
    have_ps3 = have_ps3 || folder->contains(edat) || platform_milo || (gen && gen->contains(art));
    const auto reject = [&result, &label](std::string message) {
      result.rejected.push_back(label + ": " + std::move(message));
    };
    if (!SimpleName(item.key) || item.title.empty() || item.artist.empty()) {
      reject("unsafe or incomplete songs.dta record");
      continue;
    }
    const auto midi = Child(*folder, folder->contains(edat) ? edat : stem + ".mid");
    if (midi.empty() || (!ReadMagic(midi, "MThd") && !ReadMagic(midi, std::string_view("NPD\0", 4)))) {
      reject("missing or invalid PS3 MIDI");
      continue;
    }
    const auto mogg = Child(*folder, stem + ".mogg");
    if (mogg.empty()) {
      reject("missing or ambiguous PS3 MOGG");
      continue;
    }
    const auto artwork = gen ? Child(*gen, art) : fs::path{};
    if (gen && gen->contains(art) && artwork.empty()) { reject("ambiguous PS3 artwork"); continue; }
    if (!keys.insert(Lower(item.key)).second) { reject("duplicate song key"); continue; }
    result.songs.push_back({item.key, midi, mogg, artwork, std::move(*normalized), group_name, licenses, {}});
  }
  if (!have_ps3) return {};
  return result;
}

bool PrepareNativePs3Song(const NativePs3Song& song, const std::filesystem::path& staging_root,
                          std::string_view guest_key, uint32_t song_id, std::string& error,
                          std::stop_token stop) {
  error.clear();
  const auto fail = [&error](std::string detail) { error = std::move(detail); return false; };
  if (!SimpleName(guest_key) || song_id == 0 || song_id > 0x7fffffff) return fail("invalid guest song identity");
  const auto metadata = shell_music::ReadSongMetadata(Bytes(song.record), false, nullptr);
  const auto fields = RecordFields(song.record);
  if (metadata.size() != 1 || !fields || !shell_music::IsStaticSongMetadata(Bytes(song.record), false, nullptr)) {
    return fail("unsafe or invalid songs.dta record");
  }
  const auto found = fields->find("song");
  if (found == fields->end()) return fail("missing songs.dta song fields");
  const auto song_fields = IndexFields(std::span{found->second}.subspan(1));
  if (!song_fields) return fail("invalid songs.dta song fields");
  for (auto name : {"milo", "milo_file", "venue_file", "lipsync_file"}) {
    if (fields->contains(name) || song_fields->contains(name)) return fail("unsupported platform-specific song path");
  }
  const auto& stream = metadata.front().stream;
  for (const auto* owner : {&*fields, &*song_fields}) {
    if (const auto midi = owner->find("midi_file"); midi != owner->end() &&
        (midi->second.size() != 2 || Lower(Atom(midi->second[1])) != Lower(stream + ".mid"))) {
      return fail("PS3 MIDI path does not match the song asset path");
    }
  }

  const auto songs_directory = staging_root / "songs";
  const std::string key(guest_key);
  const auto song_directory = songs_directory / key;
  std::error_code ec;
  const auto audio_size = fs::file_size(song.mogg, ec);
  if (ec || audio_size == 0 || audio_size > kMaxMogg) return fail("unreadable or oversized PS3 MOGG");
  if (!fs::create_directories(song_directory, ec)) return fail("cannot create PS3 staging directory");
  const auto midi = ReadNativePs3Midi(song.midi, song.group, song.rap_directory, error, song.fallback_raps);
  if (!midi) return false;
  auto audio = song.rb4_layout
      ? PrepareNativeSongMogg(song.mogg, song_directory / (key + ".mogg"), error, stop,
                              song.streamed_offset, true)
      : PrepareNativePs3Mogg(song.mogg, song_directory / (key + ".mogg"), error, stop);
  if (!audio) return false;
  if (song.recovered_tail) *song.recovered_tail = audio->recovered_tail;
  const auto duration = static_cast<uint32_t>(audio->DurationMs());
  auto chart = ReadNativeSongMidi(*midi, error, duration);
  if (!chart) return false;
  std::optional<std::string> layout;
  std::optional<Fields> routing;
  if (song.rb4_layout) {
    layout = NormalizeNativeRb4AudioDta(*song.rb4_layout, error, chart->parts);
    if (!layout) return false;
    const auto tokens = DtaTokens(*layout);
    if (!tokens || !(routing = IndexFields(*tokens))) return fail("invalid normalized RB4 audio layout");
  }
  const auto& audio_fields = routing ? *routing : *song_fields;
  if (!AudioFields(audio_fields, audio->channels, chart->parts)) {
    return fail("unsafe or unsupported MOGG channel mapping");
  }
  if (!Write(song_directory / (key + ".mid"), chart->midi)) return fail("cannot write PS3 chart");

  const auto art = ConvertPs3Artwork(song.artwork, song_id);
  if (!art.empty()) {
    const auto gen = song_directory / "gen";
    if (!fs::create_directory(gen, ec) || !Write(gen / (key + "_keep.png_xbox"), Bytes(art))) {
      return fail("cannot write converted PS3 artwork");
    }
  }

  std::string dta = "(" + key + "\n (name " + Quote(metadata.front().title) + ")\n (artist " +
      Quote(metadata.front().artist) + ")\n (song (name \"songs/" + key + "/" + key + "\")\n";
  for (auto name : {"tracks", "tracks_count", "pans", "vols", "cores", "crowd_channels"}) {
    AddField(dta, audio_fields, name);
  }
  dta += " (vocal_parts " + std::to_string(chart->vocal_parts) + ")"
         " (drum_solo (seqs (kick.cue snare.cue tom1.cue tom2.cue crash.cue)))"
         " (drum_freestyle (seqs (kick.cue snare.cue hat.cue ride.cue crash.cue)))"
         " (mute_volume -96) (mute_volume_vocals -12) (hopo_threshold 170))\n";
  int preview_start = 0;
  int preview_end = static_cast<int>(std::min<uint32_t>(duration, 30000));
  if (const auto preview = fields->find("preview"); preview != fields->end() && preview->second.size() == 3) {
    const auto start = Number(preview->second[1], 0, static_cast<int>(duration));
    const auto end = Number(preview->second[2], 0, static_cast<int>(duration));
    if (start && end && *end > *start && *end - *start <= 30000) {
      preview_start = *start;
      preview_end = *end;
    }
  }
  dta += " (song_id " + std::to_string(song_id) + ") (song_length " + std::to_string(duration) +
      ")\n (preview " + std::to_string(preview_start) + " " + std::to_string(preview_end) + ")\n";
  int year = 0;
  if (const auto released = fields->find("year_released"); released != fields->end() && released->second.size() == 2) {
    year = Number(released->second[1], 1000, 9999).value_or(0);
  }
  dta += " (year_released " + std::to_string(year) + ")\n";
  dta += " (rank";
  auto rank_field = fields->find("rank");
  const auto rank = rank_field != fields->end() ? IndexFields(std::span{rank_field->second}.subspan(1)) :
                                                std::optional<Fields>{};
  for (size_t i = 0; i < kPartNames.size(); ++i) {
    dta += " (" + std::string(kPartNames[i]) + " ";
    if (!chart->parts[i]) {
      dta += "0)";
      continue;
    }
    const auto value = rank ? rank->find(kPartNames[i]) : Fields::const_iterator{};
    const bool authored = rank && value != rank->end() && value->second.size() == 2 &&
                          Number(value->second[1], 1, 1000).has_value();
    dta += authored ? std::string(value->second[1]) + ")" : "150)";
  }
  dta += " (band 150))\n";
  dta += art.empty() ? " (album_art FALSE)\n" : " (album_art TRUE)\n";
  dta += " (format 10) (version 30) (genre rock) (game_origin ugc_plus) (rating 4) (master TRUE)"
         " (anim_tempo 32) (song_scroll_speed 2300) (bank sfx/tambourine_bank.milo)"
         " (drum_bank sfx/kit01_bank.milo)\n";
  if (!metadata.front().album.empty()) dta += " (album_name " + Quote(metadata.front().album) + ")\n";
  const auto encoding = fields->find("encoding");
  const bool utf8 = encoding != fields->end() && encoding->second.size() == 2 &&
                    Atom(encoding->second[1]) == "utf8";
  dta += utf8 ? " (encoding utf8)\n)\n" : " (encoding latin1)\n)\n";
  if (!shell_music::IsStaticSongMetadata(Bytes(dta), false, &error)) return false;
  return Write(songs_directory / "songs.dta", Bytes(dta)) || fail("cannot write normalized PS3 songs.dta");
}

}  // namespace rb_blitz::fs
