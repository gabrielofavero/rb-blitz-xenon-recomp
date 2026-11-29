// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include <cstdint>
#include <filesystem>
#include <string_view>

namespace rb_blitz::loading {
void ApplyFailedSongRecovery(const std::filesystem::path& user_root);
void ConfigureCrashRecovery(const std::filesystem::path& cache_root, bool settings_restart_boot = false,
                            bool graphics_recovered = false);
void CloseCrashRecovery();
void BeginCrashRecoveryAttempt(const uint8_t* base, uint32_t screen);
void BeforeSongLoadJob();
void EndCrashRecoveryAttempt();
void ObserveRecoveryScreen(std::string_view name, bool stable);
bool CrashRecoveryQuery(std::string_view path, bool* answer);
std::string_view RecoveredSongTitle();
}
