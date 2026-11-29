// SPDX-License-Identifier: GPL-2.0-only
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace rb_blitz::fs {

enum class NativeSongPart : uint8_t { kDrums, kBass, kGuitar, kVocals, kKeys, kCount };
using NativeSongParts = std::array<bool, static_cast<size_t>(NativeSongPart::kCount)>;

struct NativeSongChart {
  NativeSongParts parts{};
  unsigned vocal_parts = 0;
  std::vector<uint8_t> midi;
  std::vector<std::string> warnings;
};

// Reads standard PC MIDI or a five-fret .chart and emits gameplay tracks in SMF 1.
// Audio duration bounds generated structural end markers when an authored end is absent.
// Positive delay shifts the chart later relative to the unchanged audio.
std::optional<NativeSongChart> ReadNativeSongChart(const std::filesystem::path& path,
                                                  std::string& error,
                                                  uint32_t audio_duration_ms = 0,
                                                  int32_t delay_ms = 0);

std::optional<NativeSongChart> ReadNativeSongMidi(std::span<const uint8_t> midi,
                                                 std::string& error,
                                                 uint32_t audio_duration_ms);

}  // namespace rb_blitz::fs
