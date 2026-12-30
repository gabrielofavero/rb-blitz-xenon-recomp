// SPDX-License-Identifier: GPL-2.0-only
#pragma once

#include <array>
#include <compare>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>
#include <stop_token>
#include <string>

namespace rb_blitz::fs {

enum class NativeSongAudioRole { kDrums, kBass, kGuitar, kVocals, kKeys, kBacking, kCrowd, kCount };

struct NativeSongAudioStem {
  NativeSongAudioRole role;
  uint8_t number = 0;  // Zero for an unnumbered stem, one for the backing rhythm sidecar.

  auto operator<=>(const NativeSongAudioStem&) const = default;

  bool IsValid() const {
    if (role < NativeSongAudioRole::kDrums || role >= NativeSongAudioRole::kCount) return false;
    if (number == 0) return true;
    if (role == NativeSongAudioRole::kBacking) return number == 1;
    return (role == NativeSongAudioRole::kDrums || role == NativeSongAudioRole::kVocals) && number <= 9;
  }
};

struct NativeSongAudioSource {
  NativeSongAudioRole role;
  std::filesystem::path path;  // Empty for a silent part in a multitrack layout.
  uint8_t stem_number = 0;

  NativeSongAudioStem Stem() const { return {role, stem_number}; }
};

struct NativeSongAudioInfo {
  uint32_t channels = 0;
  uint32_t sample_rate = 0;
  uint64_t samples = 0;
  bool recovered_tail = false;
  std::array<int, static_cast<size_t>(NativeSongAudioRole::kCount)> first_channel{
      -1, -1, -1, -1, -1, -1, -1};

  uint64_t DurationMs() const { return sample_rate ? samples * 1000 / sample_rate : 0; }
  int FirstChannel(NativeSongAudioRole role) const { return first_channel[static_cast<size_t>(role)]; }
};

// Wraps a single Vorbis stream at 44.1 or 48 kHz in a v10 MOGG. Additional
// channels are admitted only when the caller supplies an explicit limit.
// Destination must be a new file in caller-owned staging. Publish it only on success.
std::optional<NativeSongAudioInfo> WrapNativeSongVorbis(const std::filesystem::path& source,
                                                       const std::filesystem::path& destination,
                                                       std::string& error, uint32_t max_channels = 2,
                                                       std::stop_token stop = {});

// Prepares a stereo backing mix or an ordered set of separate stereo pairs.
// Mono inputs are duplicated and shorter stems are padded with silence.
// Stems of the same role are summed into its stereo pair.
std::optional<NativeSongAudioInfo> PrepareNativeSongAudio(
    std::span<const NativeSongAudioSource> sources, const std::filesystem::path& destination,
    std::string& error, std::stop_token stop = {});

// Rebuilds the seek map of an unencrypted v10 MOGG while preserving its Vorbis payload.
// When streamed_offset is supplied only the map is written and the caller must
// append the source bytes starting at the returned offset on every guest read.
// RB4 can opt into a cached copy ending at the last verified packet boundary
// when only the EOS page is damaged. In that case streamed_offset returns 0.
std::optional<NativeSongAudioInfo> PrepareNativeSongMogg(const std::filesystem::path& source,
                                                        const std::filesystem::path& destination,
                                                        std::string& error,
                                                        std::stop_token stop = {},
                                                        uint32_t* streamed_offset = nullptr,
                                                        bool rb4 = false);

}  // namespace rb_blitz::fs
