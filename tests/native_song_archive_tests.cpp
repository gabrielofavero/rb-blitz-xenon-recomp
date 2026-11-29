// SPDX-License-Identifier: GPL-2.0-only
#include "check.h"
#include "fs/native_song_archive.h"

#include <array>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <string_view>

namespace {

using namespace rb_blitz::test;
using rb_blitz::fs::StageNativeSongArchive;
namespace fs = std::filesystem;

void Number(std::string& bytes, uint64_t value, unsigned width) {
  for (unsigned i = 0; i < width; ++i) {
    bytes.push_back(static_cast<char>(value & 255));
    value >>= 8;
  }
}

void String(std::string& bytes, std::string_view value, unsigned width) {
  Number(bytes, value.size(), width);
  bytes += value;
}

std::string Read(const fs::path& path) {
  std::ifstream input(path, std::ios::binary);
  return {std::istreambuf_iterator<char>(input), {}};
}

void Write(const fs::path& path, std::string_view bytes) {
  std::ofstream output(path, std::ios::binary);
  output.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
}

constexpr std::string_view kChart = "chart fixture, byte count intentionally odd";
constexpr std::string_view kCover = "cover fixture";
constexpr std::string_view kIni = "[song]\nartist = Test Artist\nname = Test Song\n";

std::string Sng(std::string_view audio, std::string_view extra = "extras/video.webm",
                bool overlap = false) {
  std::string header = "SNGPKG";
  Number(header, 1, 4);
  constexpr std::array<unsigned, 16> kMask{
      11, 97, 14, 160, 104, 31, 112, 93, 211, 97, 50, 209, 4, 203, 143, 161};
  for (const auto value : kMask) header.push_back(static_cast<char>(value));

  std::string metadata;
  Number(metadata, 2, 8);
  String(metadata, "name", 4);
  String(metadata, "Test Song", 4);
  String(metadata, "Artist", 4);
  String(metadata, "Test Artist", 4);
  String(header, metadata, 8);

  const std::array<std::pair<std::string_view, std::string_view>, 4> files{{
      {"notes.chart", kChart},
      {"song.ogg", audio},
      {"album.jpg", kCover},
      {extra, "ignored content"},
  }};
  size_t index_size = 8;
  for (const auto& [name, content] : files) index_size += 1 + name.size() + 16;
  const size_t data_start = header.size() + 8 + index_size + 8;
  std::string index;
  std::string data;
  Number(index, files.size(), 8);
  for (const auto& [name, content] : files) {
    String(index, name, 1);
    Number(index, content.size(), 8);
    Number(index, name == "song.ogg" && overlap ? data_start + 1 : data_start + data.size(), 8);
    for (size_t i = 0; i < content.size(); ++i) {
      data.push_back(static_cast<char>(static_cast<unsigned char>(content[i]) ^
                                       (i & 255) ^ kMask[i % 16]));
    }
  }
  String(header, index, 8);
  String(header, data, 8);
  return header;
}

std::string YargSong(std::string_view sng) {
  std::string wrapped = "YARGSONG";
  wrapped.push_back(13);
  for (int i = 0; i < 15; ++i) wrapped.push_back(static_cast<char>(247 - i * 13));
  // Independent reference values for this header under YARG.Core 3beb94e5.
  // Its unsigned-byte key, signed bias and offset multiplier reduce to 240, -43 and 160.
  for (size_t i = 0; i < sng.size(); ++i) {
    const unsigned raw = static_cast<unsigned char>(sng[i]);
    wrapped.push_back(static_cast<char>(((raw ^ 240) + (i & 255) * 160 - 43) & 255));
  }
  return wrapped;
}

}  // namespace

int main() {
  const auto root = fs::temp_directory_path() /
                    ("rb_blitz_archive_" +
                     std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
  fs::create_directory(root);
  const auto archive = root / "fixture.sng";
  const auto wrapper = root / "fixture.yargsong";
  std::string audio(131081, 0);
  for (size_t i = 0; i < audio.size(); ++i) audio[i] = static_cast<char>(i * 19 + (i >> 8));
  const auto sng = Sng(audio);
  const auto yargsong = YargSong(sng);
  Write(archive, sng);
  Write(wrapper, yargsong);

  BeginCase("Archive and wrapped archive expose the same selected files");
  std::string error;
  for (const auto& input : {archive, wrapper}) {
    const auto staged = root / (input.extension() == ".sng" ? "from-sng" : "from-wrapper");
    CHECK_TRUE(StageNativeSongArchive(input, staged, error));
    CHECK_TRUE(error.empty());
    CHECK_TRUE(Read(staged / "song.ini") == kIni);
    CHECK_TRUE(Read(staged / "notes.chart") == kChart);
    CHECK_TRUE(Read(staged / "song.ogg") == audio);
    CHECK_TRUE(Read(staged / "album.jpg") == kCover);
    CHECK_FALSE(fs::exists(staged / "extras"));
    CHECK_FALSE(StageNativeSongArchive(input, staged, error));
    CHECK_TRUE(Read(staged / "song.ogg") == audio);
    for (const char* file : {"song.ini", "notes.chart", "song.ogg", "album.jpg"}) {
      fs::remove(staged / file);
    }
    fs::remove(staged);
  }
  CHECK_TRUE(Read(archive) == sng && Read(wrapper) == yargsong);

  BeginCase("An archive stages named and numbered stems with the backing mix");
  const auto staged_stems = root / "stem-result";
  for (const auto* stem : {"guitar.flac", "drums_1.ogg", "vocals_2.wav", "rhythm.opus", "keys.aiff"}) {
    const auto with_stem = Sng(audio, stem);
    Write(archive, with_stem);
    Write(wrapper, YargSong(with_stem));
    for (const auto& input : {archive, wrapper}) {
      CHECK_TRUE(StageNativeSongArchive(input, staged_stems, error));
      CHECK_TRUE(Read(staged_stems / stem) == "ignored content");
      CHECK_TRUE(Read(staged_stems / "song.ogg") == audio);
      fs::remove_all(staged_stems);
    }
  }

  BeginCase("Invalid sizes, paths, aliases and signatures cannot stage a song");
  const auto destination = root / "invalid-result";
  std::string truncated = sng.substr(0, sng.size() - 1);
  std::string unknown_version = sng;
  unknown_version[6] = 2;
  std::string invalid_wrapper = yargsong;
  invalid_wrapper[24] ^= 1;
  const std::array invalid{std::move(truncated), std::move(unknown_version), Sng(audio, "../escape"),
                           Sng(audio, "extras/video.webm", true), Sng(audio, "SONG.OGG"),
                           Sng(audio, "song.wav"),
                           std::move(invalid_wrapper)};
  for (const auto& bytes : invalid) {
    Write(archive, bytes);
    CHECK_FALSE(StageNativeSongArchive(archive, destination, error));
    CHECK_FALSE(error.empty());
    CHECK_FALSE(fs::exists(destination));
  }
  fs::remove(archive);
  fs::remove(wrapper);
  fs::remove(root);
  return Finish();
}
