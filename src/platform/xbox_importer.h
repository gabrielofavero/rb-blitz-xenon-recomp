// SPDX-License-Identifier: GPL-2.0-only
#pragma once

#include <cstdint>
#include <filesystem>
#include <functional>
#include <stop_token>
#include <string>

namespace rb_blitz::platform::xbox {

struct ImportSources {
  std::filesystem::path retail;
  std::filesystem::path ultimate;
  std::string error;
};

enum class ImportChoice { kRetail, kLocalUltimate, kDownloadUltimate };
enum class ImportPhase { kDownloading, kRetail, kUltimate, kFinalizing };

struct ImportProgress {
  ImportPhase phase;
  std::uint64_t completed = 0;
  std::uint64_t total = 0;
};

struct GameStorage {
  std::filesystem::path local_state;
  std::filesystem::path game_root;
  bool uses_ultimate = false;
};

GameStorage FindGameStorage();
ImportSources FindImportSources(const std::filesystem::path& local_state);
bool InstallGame(const std::filesystem::path& local_state, const ImportSources& sources,
                 ImportChoice choice, std::stop_token stop,
                 const std::function<void(ImportProgress)>& progress, std::string* error);

}  // namespace rb_blitz::platform::xbox
