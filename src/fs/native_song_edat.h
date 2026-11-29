// SPDX-License-Identifier: GPL-2.0-only
#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace rb_blitz::fs {

inline constexpr size_t kNativePs3EdatHeaderSize = 0x90;

// Returns the local RAP candidate for a supported protected MIDI, even if absent.
std::filesystem::path NativePs3MidiRapPath(std::span<const uint8_t> header,
                                           const std::filesystem::path& rap_directory);
std::filesystem::path NativePs3MidiRapPath(const std::filesystem::path& midi,
                                           const std::filesystem::path& rap_directory);

// Reads plaintext SMF or authenticates and decodes Rock Band MIDI EDAT v2.
// group is the original, case-preserved USRDIR group for freely licensed charts.
// Fallback RAPs are tried in order after the content-ID-named sidecar.
std::optional<std::vector<uint8_t>> ReadNativePs3Midi(const std::filesystem::path& midi,
                                                      std::string_view group,
                                                      const std::filesystem::path& rap_directory,
                                                      std::string& error,
                                                      std::span<const std::filesystem::path> fallback_raps = {});

}  // namespace rb_blitz::fs
