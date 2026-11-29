// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace rb_blitz::platform::song_load {
inline constexpr std::string_view kFailedAttemptSwitch = "--song-load-failed-attempt=";
struct FailedSong {
  std::string identity;
  std::string title;
};

bool ShouldRestart(uint32_t exit_code, bool loading);
bool DeadlineExpired(uint64_t now_ms, uint64_t deadline_ms);
std::vector<std::string> RecoveryArguments(const std::vector<std::string>& arguments,
                                         uint32_t timeout_seconds = 0);
// Available only to the replacement process whose monitor transferred the
// anonymous mapping. The receipt is consumed even when auto-hide is disabled.
std::optional<FailedSong> ConsumeFailedSong(const std::vector<std::string>& arguments);

// Owns only host kernel handles. The monitor inherits a real handle to this
// process and an anonymous shared page; it never opens a PID supplied by guests.
class Session {
 public:
  Session();
  ~Session();
  bool Start(const std::filesystem::path& monitor, const std::vector<std::string>& arguments,
             const std::filesystem::path& log, std::string* error, bool recover_crashes = true);
  // Deadline is a per-attempt snapshot. Zero disables timeout; completion/unload
  // retires it atomically. A monitor claim commits restart before termination.
  void SetLoading(bool loading, uint32_t timeout_ms = 0, const FailedSong& song = {});
  uint32_t monitor_pid() const;
 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};

// Standalone monitor entry. arguments exclude argv[0]. No SDK/UI initialization.
int RunMonitor(const std::vector<std::string>& arguments);
}  // namespace rb_blitz::platform::song_load
