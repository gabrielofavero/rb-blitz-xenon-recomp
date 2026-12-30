// SPDX-License-Identifier: GPL-2.0-only
#pragma once

#include "fs/native_song_chart.h"

#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace rb_blitz::fs {

struct NativeRb4Metadata {
  std::string title, artist, album;
  uint32_t year = 0;
  uint32_t preview_start_ms = 0, preview_end_ms = 0;
  std::array<unsigned, 6> ranks{};  // guitar, bass, vocals, drum, band, keys
};

// Extracted, unencrypted PS4 assets. These readers never install PS4 packages.
std::optional<NativeRb4Metadata> ReadNativeRb4Metadata(std::span<const uint8_t> bytes,
                                                      std::string& error);
std::optional<std::vector<uint8_t>> ReadNativeRb4Midi(std::span<const uint8_t> bytes,
                                                     std::string& error);

// Returns a PC-order Harmonix texture for the existing artwork conversion path.
std::optional<std::string> ReadNativeRb4Artwork(std::span<const uint8_t> bytes,
                                               std::string& error);

// Normalizes repeated drum groups and backing/crowd channels from .mogg.dta.
// Implemented alongside the shared static DTA and audio-layout validation.
std::optional<std::string> NormalizeNativeRb4AudioDta(std::string_view text,
                                                     std::string& error,
                                                     NativeSongParts parts = {});

}  // namespace rb_blitz::fs
