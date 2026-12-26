// SPDX-License-Identifier: GPL-2.0-only
// rb_blitz - ReXGlue Recompiled Project
//
// See src/store/store_library.h.

#include "store/store_library.h"
#include "store/store_download_service.h"

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include <rex/logging/log_category.h>
#include <rex/string/text.h>

#include "diag/dlc_timing.h"
#include "fs/dlc_layout.h"
#include "hooks/dlc.h"
#include "library/song_management_runtime.h"
#include "store/store_serve.h"
#include "store/store_settings.h"

namespace rb_blitz::store {
namespace {

using Clock = std::chrono::steady_clock;

void Run();  // the worker loop, defined below its build step

std::mutex g_mutex;
std::condition_variable g_wake;
std::shared_ptr<const LoadedSongIndex> g_index;  // null until the first build publishes
std::uint64_t g_generation = 0;
bool g_building = false;
bool g_pending = false;
bool g_quit = false;
bool g_installed = false;
bool g_stale = true;  // no build published, or the library changed since the last one
std::uint64_t g_revision = 0;
std::string g_reason;  // why the last build ran
std::filesystem::path g_user_data_root;  // immutable after installation

class Worker {
 public:
  Worker() : thread_([this] { Run(); }) {}

  ~Worker() {
    {
      const std::lock_guard<std::mutex> lock(g_mutex);
      g_quit = true;
    }
    g_wake.notify_all();
    if (thread_.joinable()) {
      thread_.join();
    }
  }

 private:
  std::thread thread_;
};

Worker& TheWorker() {
  static Worker worker;
  return worker;
}

struct Discovery {
  std::shared_ptr<LoadedSongIndex> ownership = std::make_shared<LoadedSongIndex>();
  std::vector<library::Package> packages;
};

// One pass over every package the boot enumerated. Runs on the worker thread only.
Discovery Build() {
  Discovery discovery;
  auto packages = rb_blitz::dlc::LibraryPackageSources();
  // XAM also enumerates common marketplace content from the writable content root. Those
  // manually installed packages never appear in the extra DLC roots' scan.
  if (!g_user_data_root.empty()) {
    for (const auto& package : fs::ScanDlcRoot(g_user_data_root / "0000000000000000").packages) {
      if (package.content_type == "00000002") {
        packages.try_emplace(package.host_path.lexically_normal(), dlc::LibraryPackageSource{
                             rex::string::PathToUTF8(package.host_path.filename()), {}});
      }
    }
  }
  const Clock::time_point started = Clock::now();
  library::PackageReadTiming read_timing;
  const bool measure = diag::dlc_timing::Enabled();
  std::size_t mounted = 0;
  std::size_t failed = 0;
  for (const auto& [path, source] : packages) {
    auto package = library::ReadPackage(path, measure ? &read_timing : nullptr);
    if (!package) {
      ++failed;
      continue;
    }
    package->native_name = source.native_name;
    package->original_folder = source.original_folder;
    if (!source.original_folder.empty()) {
      package->name = rex::string::PathToUTF8(source.original_folder.filename());
      if (auto snapshot = SnapshotOriginalSongFolder(source.original_folder))
        package->original_snapshot = std::make_shared<const fs::DlcFolderSnapshot>(std::move(*snapshot));
    }
    ++mounted;
    for (const auto& song : package->songs) {
      discovery.ownership->Add(song.artist, song.title, package->path);
    }
    discovery.packages.push_back(std::move(*package));
  }
  std::string date_error;
  if (!library::ObservePackages(discovery.packages, &date_error))
    REXLOG_WARN("song_management: cannot record discovery dates: {}", date_error);
  const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - started);
  const std::string reason = [&] {
    const std::lock_guard<std::mutex> lock(g_mutex);
    return g_reason;
  }();
  REXLOG_INFO("store_library: the loaded DLC library declares {} song(s) across {} package(s) "
              "({} could not be indexed) in {} ms ({})",
              discovery.ownership->size(), mounted, failed, elapsed.count(), reason);
  if (measure) {
    using diag::dlc_timing::Milliseconds;
    REXLOG_INFO("dlc_timing: store_index packages={} accepted={} songs={} mount_ms={:.3f} "
                "metadata_calls={} metadata_ms={:.3f} header_reopens={} chart_opens={} "
                "chart_bytes={} chart_ms={:.3f} total_ms={:.3f}",
                read_timing.package_opens, mounted, discovery.ownership->size(),
                Milliseconds(read_timing.mount), read_timing.metadata_reads,
                Milliseconds(read_timing.metadata), read_timing.header_reopens,
                read_timing.chart_opens, read_timing.chart_bytes, Milliseconds(read_timing.charts),
                Milliseconds(Clock::now() - started));
  }
  return discovery;
}

void Run() {
  for (;;) {
    std::uint64_t revision;
    {
      std::unique_lock<std::mutex> lock(g_mutex);
      g_wake.wait(lock, [] { return g_quit || g_pending; });
      if (g_quit) {
        return;
      }
      g_pending = false;
      g_building = true;
      revision = g_revision;
    }
    Discovery discovery;
    try {
      discovery = Build();
    } catch (const std::exception& error) {
      REXLOG_ERROR("song_management: package discovery failed: {}", error.what());
    }
    {
      const std::lock_guard<std::mutex> lock(g_mutex);
      if (revision == g_revision) {
        library::PublishPackages(std::move(discovery.packages));
        g_index = std::move(discovery.ownership);
        g_stale = false;
        ++g_generation;
      } else {
        g_pending = true;  // invalidation during a scan must not publish its old snapshot
      }
      g_building = false;
    }
  }
}

}  // namespace

void InstallStoreLibrary(const std::filesystem::path& user_data_root) {
  {
    const std::lock_guard<std::mutex> lock(g_mutex);
    if (g_installed) {
      return;
    }
    g_installed = true;
    g_user_data_root = user_data_root;
  }
  // The serving policy asks this once per offer when a page is written (store_serve.h). Reading the
  // published snapshot is a mutex plus a set lookup - cheap enough for the guest thread, and it
  // never scans a package from there.
  SetDownloadedPredicate(
      [](const Offer& offer) { return IsDownloadedSong(offer.artist, offer.name); });
  TheWorker();  // start the thread now, so the first request only has to wake it
  if (dlc::LibrarySourcesReady()) RequestLibraryRefresh("the boot found its DLC sources");
}

void RequestLibraryRefresh(std::string_view why) {
  {
    const std::lock_guard<std::mutex> lock(g_mutex);
    if (!g_installed || g_quit || g_building || g_pending) {
      return;  // single flight; a build in progress already covers this request
    }
    if (g_index && !g_stale) {
      return;  // the published index still describes the library
    }
    g_pending = true;
    g_reason = std::string(why);
  }
  g_wake.notify_one();
  REXLOG_INFO("store_library: indexing the loaded library ({})", why);
}

void InvalidateLibrary() {
  std::uint64_t dropped = 0;
  {
    const std::lock_guard<std::mutex> lock(g_mutex);
    g_stale = true;
    ++g_revision;
    library::InvalidateCatalog();
    if (g_index) {
      dropped = g_index->size();
      g_index.reset();
    }
  }
  RequestLibraryRefresh("DLC library changed");
  if (dropped != 0) {
    REXLOG_INFO("store_library: rebuilding the index after invalidating {} song(s)", dropped);
  }
}

bool LibraryReady() {
  const std::lock_guard<std::mutex> lock(g_mutex);
  return g_index != nullptr;
}

std::size_t LoadedSongCount() {
  const std::lock_guard<std::mutex> lock(g_mutex);
  return g_index ? g_index->size() : 0;
}

std::uint64_t LibraryGeneration() {
  const std::lock_guard<std::mutex> lock(g_mutex);
  return g_generation;
}

bool IsDownloadedSong(std::string_view artist, std::string_view title) {
  std::shared_ptr<const LoadedSongIndex> index;
  {
    const std::lock_guard<std::mutex> lock(g_mutex);
    index = g_index;
  }
  return index != nullptr && index->Contains(artist, title);
}

std::vector<std::filesystem::path> InstalledSongPackages(std::string_view artist,
                                                       std::string_view title) {
  std::vector<std::filesystem::path> paths;
  {
    const std::lock_guard<std::mutex> lock(g_mutex);
    if (g_index) paths = g_index->Packages(artist, title);
  }
  std::erase_if(paths, [](const auto& path) {
    std::error_code ec;
    return !std::filesystem::exists(path, ec) || ec;
  });
  return paths;
}

void ForgetInstalledPackage(const std::filesystem::path& package, std::uint64_t deletion_revision) {
  const std::lock_guard<std::mutex> lock(g_mutex);
  library::ForgetPackage(package, deletion_revision);
  // Copy-on-write: readers may still own the previous immutable snapshot.
  if (g_index) {
    auto next = std::make_shared<LoadedSongIndex>(*g_index);
    next->RemovePackage(package);
    g_index = std::move(next);
  }
  ++g_revision;
  ++g_generation;
}

}  // namespace rb_blitz::store
