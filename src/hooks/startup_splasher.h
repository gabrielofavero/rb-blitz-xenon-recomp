// SPDX-License-Identifier: GPL-2.0-only
#pragma once

#include <atomic>

namespace rb_blitz::hooks::startup_splasher {
inline std::atomic<bool> ultimate_logo_playlist_installed{false};

void ResetBootState();

// Set after the first native startup logo scene begins loading.
bool NativeLogoLoadStarted();

}  // namespace rb_blitz::hooks::startup_splasher
