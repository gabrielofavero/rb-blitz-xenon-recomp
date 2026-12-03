// SPDX-License-Identifier: GPL-2.0-only
#include "loading/crash_recovery.h"

#include "localization/catalog.h"
#include "loading/crash_dialog_state.h"
#include "loading/load_policy.h"
#include "library/song_management.h"
#include "platform/guest_memory.h"
#include "platform/song_load_monitor.h"
#include "platform/game_restart.h"
#include <algorithm>
#include <atomic>
#include "settings/runtime_settings.h"
#include "settings/song_management_settings.h"
#include <rex/memory/endian.h>
#include <rex/platform/file.h>
#include <rex/path_settings.h>
#include <rex/logging/log_category.h>
#if defined(_WIN32)
#include <windows.h>
#endif










namespace rb_blitz::loading {
namespace {
platform::song_load::Session session;
std::atomic<bool> configured{false};
CrashDialogState presentation;
rex::ScopeGuard guard_policy_change;
bool inject = false;
bool inject_stall = false;
std::atomic<uint32_t> attempt_seconds{0};
std::string recovered_song_title;

std::string SafeDisplayTitle(std::string_view title) {
  constexpr size_t max_bytes = 72;
  size_t size = std::min(title.size(), max_bytes);
  if (size < title.size()) {
    while (size && (static_cast<unsigned char>(title[size]) & 0xc0) == 0x80) --size;
  }
  std::string text(title.substr(0, size));
  for (char& ch : text) {
    if (static_cast<unsigned char>(ch) < 0x20 || ch == 0x7f || ch == '<' || ch == '>') ch = ' ';
  }
  if (title.size() > size) text += "...";
  return text;
}

platform::song_load::FailedSong LoadSong(const uint8_t* base, uint32_t screen) {
  // LoadingScreen::set_song/get_song (0x822C45A8) and the load job use +76.
  // SongMetadata::Handle (0x8244BC00) reads the corresponding ID, short name and disc flag.
  // The Blitz metadata dispatch (0x821D7918) exposes +115 as is_fake_song.
  constexpr uint32_t loading_vtable = 0x8203DD64;
  if (!base || !screen || uint64_t(screen) + 80 > UINT32_MAX ||
      !platform::GuestRangeReadable(base + screen, 80) ||
      rex::memory::load_and_swap<uint32_t>(base + screen) != loading_vtable) return {};
  const uint32_t metadata = rex::memory::load_and_swap<uint32_t>(base + screen + 76);
  if (!metadata || uint64_t(metadata) + 116 > UINT32_MAX ||
      !platform::GuestRangeReadable(base + metadata, 116) || base[metadata + 115] != 0) return {};
  const auto id = rex::memory::load_and_swap<int32_t>(base + metadata + 48);
  const auto symbol = rex::memory::load_and_swap<uint32_t>(base + metadata + 52);
  const uint8_t on_disc = base[metadata + 56];
  if (!symbol || on_disc > 1) return {};
  constexpr size_t max_key_bytes = 256;
  std::string_view key;
  const char* name = reinterpret_cast<const char*>(base + symbol);
  for (size_t size = 0; size < max_key_bytes && uint64_t(symbol) + size <= UINT32_MAX; ++size) {
    if (!platform::GuestRangeReadable(name + size, 1)) return {};
    if (name[size] == '\0') {
      key = std::string_view(name, size);
      break;
    }
  }
  if (key.empty()) return {};
  const auto matches = library::ResolveSong(key, id, on_disc != 0);
  if (matches.empty()) return {};
  const auto& song = matches.front().song;
  if (!std::ranges::all_of(matches, [&](const auto& match) { return match.song.identity == song.identity; }))
    return {};
  return {song.identity, SafeDisplayTitle(song.title.empty() ? key : song.title)};
}
}

void ApplyFailedSongRecovery(const std::filesystem::path& user_root) {
  std::string error;
  const bool ready = library::InitializeState(user_root, &error);
  if (!ready) REXLOG_WARN("song_management: could not initialize state: {}", error);
  const auto song = platform::song_load::ConsumeFailedSong(platform::CommandLineArguments());
  if (!settings::title::song_load_recovered.Get() || settings::title::song_load_timeout.Get()) return;
  if (!settings::title::auto_hide_failed_songs.Get()) return;
  if (!song) {
    REXLOG_INFO("load_recovery: no exact failed song was supplied by the monitor");
    return;
  }
  if (!ready || !library::Hide(song->identity, library::HideReason::kLoadFailure, &error)) {
    REXLOG_WARN("load_recovery: could not hide failed song: {}", error);
    return;
  }
  recovered_song_title = song->title.empty() ? std::string(localization::Text("recomp.recovery.untitled_song")) : song->title;
  presentation.failed_song_hidden = true;
  presentation.hidden_song_search = settings::SongManagementSearchIncludesHidden();
  REXLOG_INFO("load_recovery: persisted hide for the failed song");
}
void ConfigureCrashRecovery(const std::filesystem::path& cache_root, bool settings_restart_boot,
                            bool graphics_recovered) {
  presentation.recovered = rb_blitz::settings::title::song_load_recovered.Get();
  presentation.graphics_recovered = graphics_recovered;
  presentation.settings_restart = settings_restart_boot;
  presentation.fast_startup = rb_blitz::settings::title::startup_mode.Get() == "fast";
  if (presentation.fast_startup)
    REXLOG_INFO("startup: fast; auto-starting the local user through discovery");
  if (settings_restart_boot)
    REXLOG_INFO("settings_restart: short boot; auto-starting the local user through discovery");
  presentation.timeout_seconds = rb_blitz::settings::title::song_load_timeout.Get();
  inject = rb_blitz::settings::title::song_load_test_crash.Get();
  inject_stall = rb_blitz::settings::title::song_load_test_stall.Get();
  PublishLoadGuardPolicy(rb_blitz::settings::title::song_load_guard.Get());
  guard_policy_change = rb_blitz::settings::title::song_load_guard.OnChange([](const std::string& value) {
    PublishLoadGuardPolicy(value);
  });
  auto args = platform::CommandLineArguments();
  if (!args.empty()) args.erase(args.begin());
  const auto monitor = rex::platform::GetExecutableFolder() / "rb_blitz_load_monitor.exe";
  const auto log = cache_root / "song-load-recovery.log";
  std::string error;
  if (session.Start(monitor, args, log, &error, rb_blitz::settings::title::song_load_crash_recovery.Get())) {
    configured.store(true, std::memory_order_release);
    REXLOG_INFO("load_recovery: external monitor ready pid={} recovered={}", session.monitor_pid(), presentation.recovered);
  } else REXLOG_ERROR("load_recovery: unavailable: {}", error);
}
void CloseCrashRecovery() {
  // Settings are destroyed before some process globals. Retire the callback
  // while its setting and mutex still exist, rather than during static teardown.
  guard_policy_change.Reset();
  if (configured.exchange(false, std::memory_order_acq_rel)) session.SetLoading(false);
}
void BeginCrashRecoveryAttempt(const uint8_t* base, uint32_t screen) {
  if (!configured.load(std::memory_order_acquire)) return;
  const auto seconds = CurrentLoadGuardSeconds();
  attempt_seconds.store(seconds, std::memory_order_relaxed);
  const auto song = LoadSong(base, screen);
  session.SetLoading(true, seconds * 1000, song);
  REXLOG_INFO("load_recovery: song attempt armed timeout_seconds={} known_song={}",
              seconds, !song.identity.empty());
  if (inject) {
    inject = false;
    REXLOG_WARN("load_recovery: injecting one synthetic process failure before song setup");
#if defined(_WIN32)
    ExitProcess(0xC0000005);
#endif
  }
}
void BeforeSongLoadJob() {
  if (!configured.load(std::memory_order_acquire) || !inject_stall) return;
  if (!attempt_seconds.load(std::memory_order_relaxed)) {
    REXLOG_WARN("load_recovery: diagnostic stall deferred because this attempt has no timeout");
    return;
  }
  inject_stall = false;
  REXLOG_WARN("load_recovery: injecting one stalled song job before native work");
#if defined(_WIN32)
  Sleep(INFINITE);
#endif
}
void EndCrashRecoveryAttempt() {
  if (configured.load(std::memory_order_acquire)) session.SetLoading(false);
}
void ObserveRecoveryScreen(std::string_view name, bool stable) {
  presentation.menu_ready = stable && name == "splash_screen";
}
bool CrashRecoveryQuery(std::string_view path, bool* answer) {
  if (path == "rbbz-load/recovery/unlock_error_enter" ||
      path == "rbbz-load/recovery/unlock_error_match")
    REXLOG_WARN("startup: purchased short-boot error-screen probe: {}", path);
  const bool handled = presentation.Query(path, answer);
  if (handled && *answer && path == "rbbz-load/recovery/popup") {
    REXLOG_INFO("load_recovery: main menu ready; consuming native recovery dialog once (graphics={})",
                presentation.graphics_recovered);
  }
  return handled;
}

std::string_view RecoveredSongTitle() { return recovered_song_title; }
}
