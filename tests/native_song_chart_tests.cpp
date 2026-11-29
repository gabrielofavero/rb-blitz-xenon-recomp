// SPDX-License-Identifier: GPL-2.0-only
#include "check.h"
#include "fs/native_song_chart.h"

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <span>
#include <string>
#include <string_view>

namespace {

using namespace rb_blitz::fs;
using namespace rb_blitz::test;
namespace fs = std::filesystem;

bool Contains(std::span<const uint8_t> bytes, std::string_view text) {
  return !std::ranges::search(bytes, text, [](uint8_t a, char b) {
    return a == static_cast<uint8_t>(b);
  }).empty();
}

void Write(const fs::path& path, std::string_view bytes) {
  std::ofstream file(path, std::ios::binary);
  file.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
}

}  // namespace

int main() {
  const auto directory = fs::temp_directory_path() /
                         ("rb_blitz_native_chart_" +
                          std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
  fs::create_directory(directory);
  const auto path = directory / "notes.chart";
  std::string error;
  const auto chart_text = [](std::string_view offset, std::string_view lane) {
    return "[Song]\n{\nResolution = 192\nOffset = " + std::string(offset) +
           "\n}\n[SyncTrack]\n{\n0 = B 120000\n0 = TS 4\n384 = B 150000\n}\n"
           "[Events]\n{\n192 = E \"section Verse\"\n}\n"
           "[ExpertSingle]\n{\n192 = N " + std::string(lane) +
           " 48\n192 = S 2 192\n480 = N 2 0\n}\n"
           "[ExpertDoubleRhythm]\n{\n192 = N 0 0\n}\n";
  };
  Write(path, chart_text("0.25", "1"));
  const auto positive = ReadNativeSongChart(path, error, 2500, 250);
  BeginCase("Combined chart and INI offsets");
  CHECK_TRUE(positive && error.empty());
  if (positive) {
    CHECK_TRUE(positive->midi.size() >= 14 && positive->midi[12] == 0x01 &&
               positive->midi[13] == 0xE0);
    const NativeSongParts expected_parts{false, false, true, false, false};
    CHECK_TRUE(positive->parts == expected_parts);
    CHECK_TRUE(Contains(positive->midi, "EVENTS") && Contains(positive->midi, "BEAT") &&
              Contains(positive->midi, "[section Verse]") &&
              Contains(positive->midi, "[prc_verse_1]") &&
              Contains(positive->midi, "VENUE") &&
              Contains(positive->midi, "[lighting (loop_warm)]") &&
              Contains(positive->midi, "[music_start]") && Contains(positive->midi, "[end]"));
    CHECK_TRUE(positive->warnings.size() == 1 && !Contains(positive->midi, "PART RHYTHM"));
    constexpr char note_at_960[] = {char(0x87), 0x40, char(0x90), 97, 96};
    CHECK_TRUE(Contains(positive->midi, {note_at_960, sizeof(note_at_960)}));
    const auto midi_path = directory / "notes.mid";
    BeginCase("Stable SMF output and bounded track read");
    Write(midi_path, {reinterpret_cast<const char*>(positive->midi.data()), positive->midi.size()});
    const auto moved = ReadNativeSongChart(midi_path, error);
    CHECK_TRUE(moved && moved->midi == positive->midi);
    Write(midi_path, {reinterpret_cast<const char*>(positive->midi.data()), positive->midi.size() - 1});
    CHECK_TRUE(!ReadNativeSongChart(midi_path, error) && !error.empty());
  }

  BeginCase("Negative offset preserves authored events");
  Write(path, chart_text("-0.25", "1"));
  const auto negative = ReadNativeSongChart(path, error, 2500);
  constexpr char note_at_240[] = {char(0x81), 0x70, char(0x90), 97, 96};
  CHECK_TRUE(negative && Contains(negative->midi, {note_at_240, sizeof(note_at_240)}));
  CHECK_TRUE(!ReadNativeSongChart(path, error, 2500, -500) &&
             error.find("before audio time zero") != std::string::npos);

  BeginCase("Forced and tap markers preserve the underlying MIDI notes");
  const auto unmarked_text = chart_text("0", "1");
  Write(path, unmarked_text);
  const auto unmarked = ReadNativeSongChart(path, error, 2500);
  auto marked_text = unmarked_text;
  marked_text.insert(marked_text.find("192 = S"), "192 = N 5 0\n240 = N 6 0\n");
  Write(path, marked_text);
  const auto marked = ReadNativeSongChart(path, error, 2500);
  CHECK_TRUE(unmarked && marked && unmarked->midi == marked->midi);

  BeginCase("Four-lane drums preserve kick, pad, chord and difficulty events");
  const auto drums = unmarked_text +
                     "[ExpertDrums]\n{\n192 = N 0 0\n192 = N 4 0\n192 = N 68 0\n}\n"
                     "[MediumDrums]\n{\n480 = N 1 0\n}\n";
  Write(path, drums);
  const auto drum_chart = ReadNativeSongChart(path, error, 2500);
  const NativeSongParts guitar_and_drums{true, false, true, false, false};
  const char kick[] = {char(0x90), 96, 96};
  const char green[] = {char(0x90), 100, 96};
  const char medium_red[] = {char(0x90), 73, 96};
  CHECK_TRUE(drum_chart && drum_chart->parts == guitar_and_drums &&
             Contains(drum_chart->midi, "PART DRUMS") &&
             Contains(drum_chart->midi, {kick, sizeof(kick)}) &&
             Contains(drum_chart->midi, {green, sizeof(green)}) &&
             Contains(drum_chart->midi, {medium_red, sizeof(medium_red)}));
  Write(path, drums + "[HardDrums]\n{\n192 = N 5 0\n}\n");
  CHECK_TRUE(!ReadNativeSongChart(path, error) && error.find("drum pad") != std::string::npos);

  BeginCase("Open gems require a supported lane mapping");
  Write(path, chart_text("0", "7"));
  CHECK_TRUE(!ReadNativeSongChart(path, error) && error.find("open") != std::string::npos);
  fs::remove(path);
  fs::remove(directory / "notes.mid");
  fs::remove(directory);
  return Finish();
}
