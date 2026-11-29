// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include <string_view>
#include <cstdint>
namespace rb_blitz::loading {
struct CrashDialogState {
  bool recovered = false, start_taken = false, popup_taken = false, menu_ready = false;
  bool settings_restart = false;
  bool fast_startup = false;
  bool graphics_recovered = false;
  bool failed_song_hidden = false;
  bool hidden_song_search = true;
  uint32_t timeout_seconds = 0;
  bool Query(std::string_view path, bool* answer) {
    if (!path.starts_with("rbbz-load/recovery/")) return false;
    *answer = false;
    const bool recovery = recovered || graphics_recovered;
    if (path == "rbbz-load/recovery/graphics") { *answer = graphics_recovered; return true; }
    if (path == "rbbz-load/recovery/song_hidden") {
      *answer = recovered && failed_song_hidden;
      return true;
    }
    if (path == "rbbz-load/recovery/hidden_in_search") {
      *answer = recovered && failed_song_hidden && hidden_song_search;
      return true;
    }
    // Share the guest's short boot route; recovery is owed one explanatory popup.
    if (path == "rbbz-load/recovery/active") {
      *answer = (recovery && !popup_taken) || ((settings_restart || fast_startup) && !start_taken);
      return true;
    }
    if (path == "rbbz-load/recovery/timeout30") { *answer = recovered && timeout_seconds == 30; return true; }
    if (path == "rbbz-load/recovery/timeout60") { *answer = recovered && timeout_seconds == 60; return true; }
    if ((!recovery && !settings_restart && !fast_startup) || !menu_ready) return true;
    if (path == "rbbz-load/recovery/start") *answer = !start_taken;
    else if (path == "rbbz-load/recovery/starting") { start_taken = true; *answer = true; }
    else if (path == "rbbz-load/recovery/popup" && recovery && start_taken && !popup_taken) {
      popup_taken = true;
      *answer = true;
    }
    return true;
  }
};
}
