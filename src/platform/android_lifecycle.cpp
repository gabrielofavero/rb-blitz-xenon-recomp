// SPDX-License-Identifier: GPL-2.0-only
#include "platform/android_lifecycle.h"

#include <mutex>

#include "platform/ios_auto_pause.h"

namespace rb_blitz::platform {
namespace {

std::mutex pause_mutex;
IOSAutoPause pause_state;

}  // namespace

void SetAndroidActive(bool active) {
  std::lock_guard lock(pause_mutex);
  pause_state.SetActive(active);
}

void SetAndroidInSong(bool in_song) {
  std::lock_guard lock(pause_mutex);
  pause_state.SetInSong(in_song);
}

bool ConsumeAndroidAutoPause() {
  std::lock_guard lock(pause_mutex);
  return pause_state.Consume();
}

}  // namespace rb_blitz::platform
