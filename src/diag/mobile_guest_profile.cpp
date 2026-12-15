// SPDX-License-Identifier: GPL-2.0-only
#include "diag/mobile_guest_profile.h"

#include <chrono>
#include <cstdio>
#include <mutex>
#include <string>
#include <unistd.h>

#include <rex/logging/log_category.h>

extern "C" void __llvm_profile_set_filename(const char*);
extern "C" int __llvm_profile_set_file_object(FILE*, int);
extern "C" int __llvm_profile_write_file();

namespace rb_blitz::diag {
namespace {
std::mutex profile_mutex;
std::filesystem::path profile_path;
}  // namespace

void StartMobileGuestProfile(const std::filesystem::path& user_root) {
  std::lock_guard lock(profile_mutex);
  if (!profile_path.empty()) return;
  // Mobile shutdown is not guaranteed to run the compiler runtime's exit hook.
  // Lifecycle checkpoints own the persistent copy for training builds.
  __llvm_profile_set_filename("/dev/null");
  if (!user_root.is_absolute()) {
    REXLOG_WARN("guest_pgo: no writable profile root");
    return;
  }
  const auto directory = user_root / "Diagnostics" / "GuestProfiles";
  std::error_code error;
  std::filesystem::create_directories(directory, error);
  if (error) {
    REXLOG_WARN("guest_pgo: could not create profile directory: {}", error.message());
    return;
  }
  const auto started = std::chrono::system_clock::now().time_since_epoch().count();
  profile_path = directory / ("guest-" + std::to_string(started) + "-" +
                               std::to_string(getpid()) + ".profraw");
  REXLOG_INFO("guest_pgo: training output {}", profile_path.string());
}

void CheckpointMobileGuestProfile() {
  std::lock_guard lock(profile_mutex);
  if (profile_path.empty()) return;
  auto temporary = profile_path;
  temporary += ".tmp";
  auto* file = std::fopen(temporary.c_str(), "wb");
  if (!file) {
    REXLOG_WARN("guest_pgo: could not open profile checkpoint {}", temporary.string());
    return;
  }
  // Counters are cumulative. Replace the previous snapshot so a merge only
  // counts this process once and an incomplete write keeps the prior snapshot.
  const bool written = __llvm_profile_set_file_object(file, 0) == 0 &&
                       __llvm_profile_write_file() == 0;
  __llvm_profile_set_file_object(nullptr, 0);
  const bool closed = std::fclose(file) == 0;
  std::error_code error;
  if (written && closed) {
    std::filesystem::rename(temporary, profile_path, error);
    if (!error) {
      REXLOG_INFO("guest_pgo: checkpoint {}", profile_path.string());
      return;
    }
  }
  REXLOG_WARN("guest_pgo: failed to checkpoint {}", profile_path.string());
  std::filesystem::remove(temporary, error);
}
}  // namespace rb_blitz::diag
