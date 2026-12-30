// SPDX-License-Identifier: GPL-2.0-only
#include "check.h"
#include "assets/texture_codec.h"
#include "fs/native_song_chart.h"
#include "fs/atomic_file.h"
#include "fs/native_song_folders.h"
#include "fs/native_song_rb4.h"

#include <algorithm>
#include <bit>
#include <filesystem>
#include <atomic>
#include <fstream>
#include <string>
#include <vector>

namespace {
using namespace rb_blitz::fs;
using namespace rb_blitz::test;
using Bytes = std::vector<uint8_t>;
namespace fs = std::filesystem;

void Word(Bytes& bytes, uint32_t value) {
  for (unsigned i = 0; i < 4; ++i) bytes.push_back(static_cast<uint8_t>(value >> (8 * i)));
}
void Store(Bytes& bytes, size_t offset, uint32_t value) {
  for (unsigned i = 0; i < 4; ++i) bytes.at(offset + i) = static_cast<uint8_t>(value >> (8 * i));
}
void String(Bytes& bytes, const std::string& value) {
  Word(bytes, static_cast<uint32_t>(value.size()));
  bytes.insert(bytes.end(), value.begin(), value.end());
}
bool Contains(const Bytes& bytes, const std::string& text) {
  return !std::ranges::search(bytes, text, [](uint8_t a, char b) { return a == uint8_t(b); }).empty();
}

Bytes Chart() {
  Bytes b;
  Word(b, 16);
  // No compiled playable tables are needed to prove extraction of the MIDI resource.
  for (unsigned i = 0; i < 10; ++i) Word(b, 0);
  Word(b, 1); Word(b, 0xffffffff); Word(b, std::bit_cast<uint32_t>(100.0f));
  Word(b, 0); Word(b, 0); Word(b, 170); Word(b, 0); Word(b, 960);
  b.push_back(0); Word(b, 0); Word(b, 0);
  for (unsigned i = 0; i < 9; ++i) Word(b, 0);
  Word(b, 2); Word(b, 960); Word(b, 2);
  // Tempo track: name, tempo (little-endian low word), 4/4 signature.
  b.push_back(0); Word(b, 0); Word(b, 3);
  Word(b, 0); b.insert(b.end(), {8, 3, 0, 0});
  Word(b, 0); b.insert(b.end(), {2, 7, 0x20, 0xa1});
  Word(b, 0); b.insert(b.end(), {4, 4, 4, 0});
  Word(b, 1); String(b, "TEMPO");
  // An isolated exercise note, independent of any song.
  b.push_back(0); Word(b, 0); Word(b, 3);
  Word(b, 0); b.insert(b.end(), {8, 3, 0, 0});
  Word(b, 480); b.insert(b.end(), {1, 0x90, 96, 100});
  Word(b, 600); b.insert(b.end(), {1, 0x80, 96, 0});
  Word(b, 1); String(b, "PART GUITAR");
  Word(b, 960); b.resize(b.size() + 28); Word(b, 959); b.resize(b.size() + 16);
  Word(b, 0); Word(b, 0); Word(b, 0); Word(b, 0);
  Word(b, 2); String(b, "TEMPO"); String(b, "PART GUITAR");
  return b;
}

}  // namespace

int main(int argc, char** argv) {
  std::string error;
  BeginCase("Fixed RB4 metadata and invalid envelopes");
  Bytes metadata(1202);
  Store(metadata, 0, 11);
  Store(metadata, 28, std::bit_cast<uint32_t>(10000.0f));
  Store(metadata, 32, std::bit_cast<uint32_t>(25000.0f));
  std::copy_n("Fixture title", 13, metadata.begin() + 36);
  std::copy_n("Fixture artist", 14, metadata.begin() + 292);
  std::copy_n("Fixture album", 13, metadata.begin() + 548);
  Store(metadata, 808, 2020); Store(metadata, 884, std::bit_cast<uint32_t>(175.0f));
  const auto parsed = ReadNativeRb4Metadata(metadata, error);
  CHECK_TRUE(parsed && error.empty());
  if (parsed) {
    CHECK_TRUE(parsed->title == "Fixture title" && parsed->artist == "Fixture artist");
    CHECK_TRUE(parsed->album == "Fixture album" && parsed->year == 2020);
    CHECK_TRUE(parsed->preview_start_ms == 10000 && parsed->preview_end_ms == 25000);
    CHECK_EQ(parsed->ranks[0], 175);
  }
  Store(metadata, 32, std::bit_cast<uint32_t>(40001.0f));
  const auto rounded_preview = ReadNativeRb4Metadata(metadata, error);
  CHECK_TRUE(rounded_preview && rounded_preview->preview_start_ms == 10000 &&
             rounded_preview->preview_end_ms == 40000);
  metadata.pop_back(); CHECK_FALSE(ReadNativeRb4Metadata(metadata, error));
  metadata.push_back(0); metadata[0] = 12; CHECK_FALSE(ReadNativeRb4Metadata(metadata, error));
  metadata[0] = 11; std::fill_n(metadata.begin() + 36, 256, 'a');
  CHECK_FALSE(ReadNativeRb4Metadata(metadata, error));

  BeginCase("Packed MIDI preserves authored timing, notes and tempo");
  auto rbmid = Chart();
  const auto midi = ReadNativeRb4Midi(rbmid, error);
  CHECK_TRUE(midi && error.empty());
  if (midi) {
    CHECK_TRUE(Contains(*midi, "PART GUITAR"));
    constexpr char tempo[] = {char(0xff), 0x51, 3, 7, char(0xa1), 0x20};
    CHECK_TRUE(Contains(*midi, std::string(tempo, sizeof(tempo))));
    const auto chart = ReadNativeSongMidi(*midi, error, 2000);
    CHECK_TRUE(chart && chart->parts[static_cast<size_t>(NativeSongPart::kGuitar)]);
  }
  for (size_t end : {size_t(0), size_t(4), rbmid.size() / 2, rbmid.size() - 1}) {
    CHECK_FALSE(ReadNativeRb4Midi(std::span(rbmid).first(end), error));
  }
  rbmid.push_back(0); CHECK_FALSE(ReadNativeRb4Midi(rbmid, error)); rbmid.pop_back();
  Store(rbmid, 4, 0xffffffff); CHECK_FALSE(ReadNativeRb4Midi(rbmid, error));

  BeginCase("Repeated drums combine while backing remains outside playable tracks");
  const auto audio = NormalizeNativeRb4AudioDta(
      "(tracks ((drum (0)) (drum (1 2)) (guitar (3 4)) (fake (5 6))))"
      "(pans (0 -1 1 -1 1 -1 1))(vols (-3 -4 -4 -5 -5 -6 -6))", error);
  CHECK_TRUE(audio && audio->find("(drum (0 1 2 ))") != std::string::npos);
  CHECK_TRUE(audio && audio->find("fake") == std::string::npos);
  CHECK_FALSE(NormalizeNativeRb4AudioDta("(tracks ((guitar (0 0))))(pans (0))(vols (0))", error));
  CHECK_FALSE(NormalizeNativeRb4AudioDta("(tracks ((guitar (1))))(pans (0))(vols (0))", error));
  CHECK_FALSE(NormalizeNativeRb4AudioDta("(tracks ((guitar (0))))(pans (0))(vols (0))(path ../x)", error));
  CHECK_FALSE(NormalizeNativeRb4AudioDta("(tracks ((guitar (0))))(pans (2))(vols (0))", error));

  BeginCase("PS4 BC1 artwork converts to the existing texture envelope");
  Bytes texture;
  Word(texture, 6); Word(texture, 9); texture.resize(8 + 0xac);
  Word(texture, 1); Word(texture, 4); Word(texture, 4); Word(texture, 0); Word(texture, 0);
  Word(texture, 8); texture.resize(texture.size() + 8 + 28);
  const auto artwork = ReadNativeRb4Artwork(texture, error);
  CHECK_TRUE(artwork && !artwork->empty());
  if (artwork) {
    rb_blitz::assets::TextureEnvelope envelope;
    CHECK_TRUE(rb_blitz::assets::ParseTextureEnvelope(
        reinterpret_cast<const uint8_t*>(artwork->data()), artwork->size(), &envelope, &error));
    CHECK_TRUE(envelope.width == 4 && envelope.height == 4);
  }
  texture.pop_back(); CHECK_FALSE(ReadNativeRb4Artwork(texture, error));

  BeginCase("only container candidates enter the speculative music boot walk");
  for (const char* asset : {"title.SONGDTA_PS4", "chart.rbmid_ps4", "audio.mogg.dta",
                            "covers.png_ps4", "param.sfo", "fuzz.rbsong", "album.png",
                            "guitar.ogg", "disc.pkg", "dlc.sng"}) {
    CHECK_TRUE(IsNativeSongAssetPath(asset));
  }
  CHECK_FALSE(IsNativeSongAssetPath("flat-dlc"));
  CHECK_FALSE(IsNativeSongAssetPath("import.CON"));

  BeginCase("RB4 wide backing pans and an authored lane without an isolated stem");
  NativeSongParts parts{};
  parts[static_cast<size_t>(NativeSongPart::kBass)] = true;
  const auto routed = NormalizeNativeRb4AudioDta(
      "(tracks ((drum (0)) (fake (1 2 3))))(pans (0 0 -2.5 2.5))(vols (0 0 0 0))", error, parts);
  CHECK_TRUE(routed && routed->find("(bass (1 ))") != std::string::npos &&
             routed->find("(pans (0 0 -1.0 1.0 ") != std::string::npos);
  CHECK_FALSE(NormalizeNativeRb4AudioDta("(tracks ((drum (0))))(pans (0))(vols (0))", error, parts));

  // Audit an explicit UTF-8 list of read-only song directories with a fresh cache.
  if (argc == 5 && std::string_view(argv[4]) == "--audit") {
    BeginCase("Cold and warm indexed package audit");
    std::ifstream list(argv[1]);
    std::vector<fs::path> roots;
    for (std::string path; std::getline(list, path);) {
      if (!path.empty()) roots.emplace_back(std::u8string(path.begin(), path.end()));
    }
    const fs::path cache(argv[2]);
    const auto expected = static_cast<size_t>(std::stoul(argv[3]));
    if (!list.eof() || roots.empty() || !expected || fs::exists(cache)) return 1;
    std::string report;
    for (int pass = 0; pass < 2; ++pass) {
      DlcInventory inventory;
      NativeSongScanObserver observer;
      observer.inventory = &inventory;
      observer.workers = 8;
      std::atomic<size_t> streams{0};
      observer.bind_audio = [&](const auto&, const auto& file, uint32_t offset) {
        if (offset < 28 || offset >= fs::file_size(file)) return false;
        ++streams;
        return true;
      };
      LibraryScanResult result;
      AppendNativeSongFolders(roots, cache, result, false, {}, false, observer);
      std::fprintf(stderr, "pass %d: %zu imported, %zu streamed, %zu recovered, %zu rejected\n",
                   pass, result.items.size(), streams.load(), result.recovered_tails.size(), result.rejected.size());
      const auto contents = BadSongReport(result);
      if (pass == 0) {
        report = contents;
        CHECK_TRUE(WriteAtomic(cache / kBadSongsReportName, report, &error));
      }
      CHECK_TRUE(contents == report);
      CHECK_TRUE(result.rejected.empty());
      CHECK_EQ(result.items.size(), expected);
      CHECK_EQ(streams.load() + result.recovered_tails.size(), expected);
    }
    return Finish();
  }

  // Opt-in import probe: rb_blitz_native_song_rb4_tests ADDCONT EMPTY_CACHE EXPECTED_COUNT.
  // Source songs stay read-only; caller owns and cleans the isolated cache.
  const bool indexed = argc == 5 && std::string_view(argv[4]) == "--yarg-scan";
  if (argc == 4 || indexed) {
    BeginCase("Extracted add-on library: cold, warm and deep refresh");
    const auto utf8_path = [](const char* argument) {
      const std::string_view text(argument);
      return fs::path(std::u8string(text.begin(), text.end()));
    };
    const fs::path root = utf8_path(argv[1]), cache = utf8_path(argv[2]);
    const auto expected = static_cast<size_t>(std::stoul(argv[3]));
    CHECK_FALSE(fs::exists(cache));
    if (fs::exists(cache)) return 1;
    LibraryScanResult cold;
    uint32_t samples = 0;
    std::vector<fs::path> music_paths;
    NativeSongScanObserver observer{
        [&](uint32_t scanned, uint32_t total) {
          CHECK_EQ(total, expected);
          CHECK_EQ(scanned, samples++);
        },
        [&](const fs::path& path) { music_paths.push_back(path); }};
    DlcHeaderScanProgress headers;
    std::atomic<size_t> streams{0};
    size_t hits = 0;
    if (indexed) {
      headers.inventory = std::make_unique<DlcInventory>();
      headers.inventory->native_asset = IsNativeSongAssetPath;
      cold = ScanDlcLibraries({root}, 0, 8, {}, nullptr, &headers);
      CHECK_TRUE(cold.items.empty());
      observer.inventory = headers.inventory.get();
      observer.workers = 8;
      observer.bind_audio = [&](const fs::path& package, const fs::path& file, uint32_t offset) {
        const auto key = package.parent_path().filename();
        auto name = key;
        name += ".mogg";
        auto prefix = package / "songs" / key / name;
        if (offset < 28 || offset >= fs::file_size(file) || fs::file_size(prefix) > 60000) return false;
        ++streams;
        return true;
      };
      observer.index_hits = [&](size_t count) { hits = count; };
    }
    AppendNativeSongFolders({root}, cache, cold, false, {}, false, observer);
    if (indexed) {
      CHECK_EQ(hits, 0);
      CHECK_EQ(streams.load(), expected);
    }
    CHECK_EQ(samples, expected + 1);
    CHECK_EQ(music_paths.size(), expected);
    for (const auto& rejection : cold.rejected) {
      std::fprintf(stderr, "%s: %s\n", rejection.entry.c_str(), rejection.reason.c_str());
    }
    CHECK_TRUE(cold.rejected.empty()); CHECK_EQ(cold.items.size(), expected);
    LibraryScanResult warm;
    observer.progress = {};
    observer.prepared = {};
    DlcInventory fresh;
    if (indexed) observer.inventory = &fresh;
    AppendNativeSongFolders({root}, cache, warm, false, {}, false, observer);
    if (indexed) {
      CHECK_EQ(hits, expected);
      CHECK_EQ(streams.load(), 2 * expected);
      std::ofstream(cache / "index.bin", std::ios::binary) << "bad index";
      LibraryScanResult repaired;
      AppendNativeSongFolders({root}, cache, repaired, false, {}, false, observer);
      CHECK_EQ(hits, 0);
      CHECK_EQ(repaired.items.size(), expected);
      CHECK_TRUE(repaired.rejected.empty());
      CHECK_EQ(streams.load(), 3 * expected);
    }
    CHECK_TRUE(warm.rejected.empty()); CHECK_EQ(warm.items.size(), expected);
    LibraryScanResult refreshed;
    AppendNativeSongFolders({root}, cache, refreshed, true, {}, true, observer);
    if (indexed) {
      CHECK_EQ(hits, 0);
      CHECK_EQ(streams.load(), 4 * expected);
    }
    CHECK_TRUE(refreshed.rejected.empty()); CHECK_EQ(refreshed.items.size(), expected);
    for (size_t i = 0; i < std::min(cold.items.size(), warm.items.size()); ++i) {
      CHECK_TRUE(cold.items[i].host_path == warm.items[i].host_path);
      if (i < music_paths.size()) CHECK_TRUE(cold.items[i].host_path == music_paths[i]);
      if (i < refreshed.items.size()) {
        CHECK_TRUE(cold.items[i].GuestFileName() == refreshed.items[i].GuestFileName());
        if (!indexed) CHECK_TRUE(cold.items[i].host_path == refreshed.items[i].host_path);
      }
      CHECK_TRUE(fs::is_regular_file(cold.items[i].host_path / "songs/songs.dta"));
    }
  }
  return Finish();
}
