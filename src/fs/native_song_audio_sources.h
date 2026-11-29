// SPDX-License-Identifier: GPL-2.0-only
#pragma once

#include <string_view>

#include "fs/native_song_audio.h"

namespace rb_blitz::fs {

inline bool IsNativeSongAudioName(std::string_view name) {
  const auto dot = name.rfind('.');
  if (dot == name.npos) return false;
  const auto ext = name.substr(dot + 1);
  return ext == "ogg" || ext == "opus" || ext == "wav" || ext == "mp3" || ext == "flac" ||
         ext == "aiff" || ext == "aif";
}

// Filenames are already folded to ASCII lowercase by the source providers.
inline std::optional<NativeSongAudioStem> NativeSongAudioStemForName(std::string_view name) {
  if (!IsNativeSongAudioName(name)) return {};
  constexpr std::array<std::string_view, static_cast<size_t>(NativeSongAudioRole::kCount)> names{
      "drums", "bass", "guitar", "vocals", "keys", "song", "crowd"};
  const auto stem = name.substr(0, name.rfind('.'));
  for (size_t i = 0; i < names.size(); ++i) {
    if (stem == names[i]) return NativeSongAudioStem{static_cast<NativeSongAudioRole>(i)};
  }
  if (stem == "rhythm") return NativeSongAudioStem{NativeSongAudioRole::kBacking, 1};
  const auto underscore = stem.rfind('_');
  if (underscore == stem.npos || stem.size() - underscore != 2 ||
      stem.back() < '1' || stem.back() > '9') return {};
  const auto number = static_cast<uint8_t>(stem.back() - '0');
  const auto prefix = stem.substr(0, underscore);
  if (prefix == "drums") return NativeSongAudioStem{NativeSongAudioRole::kDrums, number};
  if (prefix == "vocals") return NativeSongAudioStem{NativeSongAudioRole::kVocals, number};
  return {};
}

}  // namespace rb_blitz::fs
