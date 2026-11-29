// SPDX-License-Identifier: GPL-2.0-only
#pragma once

#include <stop_token>

#include "fs/native_song_audio.h"

namespace rb_blitz::fs {

// Validates and copies the multichannel Vorbis stream into a v10 MOGG.
std::optional<NativeSongAudioInfo> PrepareNativePs3Mogg(const std::filesystem::path& source,
                                                       const std::filesystem::path& destination,
                                                       std::string& error,
                                                       std::stop_token stop = {});

}  // namespace rb_blitz::fs
