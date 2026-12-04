// SPDX-License-Identifier: GPL-2.0-only
#include "platform/xbox_importer.h"

#include <array>
#include <fstream>
#include <stdexcept>
#include <utility>
#include <vector>

#include <rex/utility.h>
#include <windows.h>
#include <winrt/Windows.ApplicationModel.h>
#include <winrt/Windows.Storage.h>

#include "fs/atomic_file.h"
#include "import_session.h"
#include "localization/catalog.h"
#include "platform/xbox_ultimate_download.h"
#include "util.h"

namespace rb_blitz::platform::xbox {
namespace {

namespace fs = std::filesystem;
namespace setup = installer::ios;
namespace portable = installer::portable;
const std::vector<std::string> kRetailRoles{"entrypoint", "archive-header", "archive-data"};

setup::ImportSessionConfig ImportConfig() {
  auto config = setup::EmbeddedImportSessionConfig();
  config.marker_name = ".xbox-import-v1";
  config.marker_magic = "rb-blitz-xbox-import";
  config.ultimate.require_pinned_archives = true;
  return config;
}

bool HasPackageHeader(const fs::path& file) {
  std::ifstream stream(file, std::ios::binary);
  std::array<char, 4> signature;
  if (!stream.read(signature.data(), signature.size())) return false;
  const std::string_view magic(signature.data(), signature.size());
  return magic == "LIVE" || magic == "PIRS" || magic == "CON ";
}

std::string SetupText(std::string_view key) { return std::string(localization::Text(key)); }

}  // namespace

GameStorage FindGameStorage() {
  GameStorage storage;
  storage.local_state = winrt::Windows::Storage::ApplicationData::Current().LocalFolder().Path().c_str();
  if (storage.local_state.empty()) throw std::runtime_error("Xbox LocalState is unavailable");

  const auto package = winrt::Windows::ApplicationModel::Package::Current();
  if (package.Id().Name() == L"RBBlitz.DevModeBundled") {
    const fs::path installed = package.InstalledLocation().Path().c_str();
    if (installed.empty()) throw std::runtime_error("Xbox package storage is unavailable");
    storage.game_root = installed / "Game";
    storage.uses_ultimate = portable::HasUltimate(storage.game_root);
    return storage;
  }

  setup::ImportSession session(storage.local_state / "Game", ImportConfig());
  if (session.OpenCached()) {
    storage.game_root = session.GameRoot();
    storage.uses_ultimate = session.Choice() != setup::UltimateChoice::kSkip;
  }
  return storage;
}

ImportSources FindImportSources(const fs::path& local_state) {
  ImportSources sources;
  const auto inbox = local_state / "Import";
  std::error_code code;
  fs::create_directories(inbox, code);
  if (code || !fs::is_directory(fs::symlink_status(inbox, code)) || code) {
    sources.error = SetupText("recomp.xbox.setup.import_unavailable");
    return sources;
  }

  const auto config = ImportConfig();
  std::vector<fs::path> retail;
  std::vector<fs::path> ultimate;
  installer::GameSourcePlan plan;
  std::string ignored;
  if (portable::ProbeFolder(inbox, config.game, kRetailRoles, {}, &plan, &ignored) &&
      plan.location == inbox) retail.push_back(inbox);

  std::string invalid_package;
  for (fs::directory_iterator it(inbox, code), end; !code && it != end; it.increment(code)) {
    const auto status = it->symlink_status(code);
    if (code) break;
    const auto& path = it->path();
    if (fs::is_directory(status)) {
      if (portable::ProbeFolder(path, config.game, kRetailRoles, {}, &plan, &ignored))
        retail.push_back(plan.location);
      continue;
    }
    if (!fs::is_regular_file(status)) continue;
    // Keep the source open without write sharing while inspecting it. Device
    // Portal can expose the filename before it has finished writing the upload.
    const winrt::file_handle read_guard{CreateFile2(path.c_str(), GENERIC_READ, FILE_SHARE_READ,
                                                  OPEN_EXISTING, nullptr)};
    if (!read_guard) {
      const auto last_error = GetLastError();
      if (last_error == ERROR_SHARING_VIOLATION || last_error == ERROR_LOCK_VIOLATION) return {};
      continue;
    }
    if (installer::EqualsIgnoreCase(path.extension().string(), ".zip")) {
      ultimate.push_back(path);
    } else if (HasPackageHeader(path)) {
      std::string error;
      if (portable::ProbePackage(path, config.game, kRetailRoles, {}, &plan, &error))
        retail.push_back(path);
      else
        invalid_package = std::move(error);
    }
  }
  if (code) {
    sources.error = SetupText("recomp.xbox.setup.import_unavailable");
  } else if (retail.size() > 1 || ultimate.size() > 1) {
    sources.error = SetupText("recomp.xbox.setup.multiple_sources");
  } else {
    if (!retail.empty()) sources.retail = std::move(retail.front());
    // An interrupted Ultimate installation can resume from the imported retail tree.
    const auto prepared = local_state / "Game";
    if (sources.retail.empty() &&
        portable::ProbeFolder(prepared, config.game, kRetailRoles, {}, &plan, &ignored))
      sources.retail = prepared;
    if (!ultimate.empty()) sources.ultimate = std::move(ultimate.front());
    if (sources.retail.empty()) sources.error = std::move(invalid_package);
  }
  return sources;
}

bool InstallGame(const fs::path& local_state, const ImportSources& sources,
                 ImportChoice choice, std::stop_token stop,
                 const std::function<void(ImportProgress)>& progress, std::string* error) {
  if (!sources.error.empty() || sources.retail.empty()) {
    installer::SetError(error, sources.error.empty()
        ? SetupText("recomp.xbox.setup.input_needed") : sources.error);
    return false;
  }

  const auto report = [&](ImportPhase phase, std::uint64_t completed = 0, std::uint64_t total = 0) {
    if (progress) progress({phase, completed, total});
  };
  rb_blitz::fs::FileLock lock;
  const auto game = local_state / "Game";
  if (!lock.Acquire(game, error, false)) return false;
  auto config = ImportConfig();
  if (setup::ImportSession(game, config).OpenCached()) return true;

  fs::path downloaded;
  rex::ScopeGuard cleanup([&] {
    std::error_code ignored;
    if (!downloaded.empty()) fs::remove(downloaded, ignored);
  });
  if (choice == ImportChoice::kDownloadUltimate) {
    const auto setup_work = local_state / "Setup";
    if (!installer::EnsureDirectory(setup_work, error)) return false;
    downloaded = setup_work / "Ultimate.zip";
    if (!installer::RemoveFile(downloaded, error)) return false;
    report(ImportPhase::kDownloading);
    if (!DownloadUltimate(downloaded, stop, [&](std::uint64_t completed, std::uint64_t total) {
          report(ImportPhase::kDownloading, completed, total);
        }, error)) return false;
    config.ultimate.download = [&](const fs::path& destination, const auto&, const auto&,
                                   std::string* transport_error) {
      std::error_code code;
      fs::rename(downloaded, destination, code);
      if (code) installer::SetError(transport_error, code.message());
      return !code;
    };
  }

  report(ImportPhase::kRetail);
  portable::ImportCallbacks callbacks;
  callbacks.cancelled = [&] { return stop.stop_requested(); };
  callbacks.translate = static_cast<std::string_view (*)(std::string_view)>(localization::Text);
  callbacks.progress = [&](int percent, std::string_view) { report(ImportPhase::kRetail, percent, 100); };
  setup::ImportSession session(game, std::move(config));
  if (session.Open(nullptr)) return true;
  if (!session.BaseReady() && !session.ImportSource(sources.retail, callbacks, error)) return false;

  auto ultimate_choice = setup::UltimateChoice::kSkip;
  if (choice == ImportChoice::kLocalUltimate) ultimate_choice = setup::UltimateChoice::kLocal;
  if (choice == ImportChoice::kDownloadUltimate) ultimate_choice = setup::UltimateChoice::kDownload;
  const auto phase = choice == ImportChoice::kRetail ? ImportPhase::kFinalizing : ImportPhase::kUltimate;
  report(phase);
  callbacks.progress = [&](int percent, std::string_view) { report(phase, percent, 100); };
  if (!session.Finish(ultimate_choice, sources.ultimate, callbacks, nullptr, error)) return false;
  report(ImportPhase::kFinalizing);
  return true;
}

}  // namespace rb_blitz::platform::xbox
