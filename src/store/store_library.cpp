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

#if defined(RB_BLITZ_XBOX_UWP)
#include "library/song_catalog_cache.h"
#include "platform/xbox_dlc_path.h"
#endif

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
#if defined(RB_BLITZ_XBOX_UWP)
std::filesystem::path g_cache_path;
bool g_deep_refresh = false;
#endif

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
#if defined(RB_BLITZ_XBOX_UWP)
  library::SongCatalogCache cache;
  std::size_t cache_hits = 0;
  std::size_t package_reads = 0;
  bool save_cache = false;
#endif
};

#if defined(RB_BLITZ_XBOX_UWP)
std::optional<library::PackageFileStamp> Stamp(
    const std::optional<rex::platform::XboxFileInfo>& file) {
  if (!file || file->directory || !file->size || !file->write_time) return std::nullopt;
  return library::PackageFileStamp{file->size, file->write_time};
}

// Native directory results carry the stamp for all siblings in one read.
// Picker-only folders may need the broker to supply those same properties.
std::map<std::filesystem::path, library::PackageFileStamp> PackageStamps(
    const std::map<std::filesystem::path, dlc::LibraryPackageSource>& packages) {
  std::set<std::filesystem::path> directories;
  std::map<std::filesystem::path, library::PackageFileStamp> stamps;
  for (const auto& [path, source] : packages) {
    if (!source.original_folder.empty()) continue;
    const auto directory = path.parent_path();
    if (directories.insert(directory).second) {
      if (const auto entries = platform::xbox::ListXboxDlcFiles(directory)) {
        for (const auto& entry : *entries) {
          const auto sibling = directory / entry.name;
          if (const auto stamp = Stamp(entry); stamp && packages.contains(sibling)) {
            stamps.emplace(sibling, *stamp);
          }
        }
      }
    }
    if (!stamps.contains(path)) {
      if (const auto stamp = Stamp(platform::xbox::StatXboxDlcFile(path))) stamps.emplace(path, *stamp);
    }
  }
  return stamps;
}
#endif

// One pass over every package the boot enumerated. Runs on the worker thread only.
Discovery Build([[maybe_unused]] bool deep_refresh) {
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
#if defined(RB_BLITZ_XBOX_UWP)
  library::SongCatalogCache saved_cache;
  const bool loaded = !g_cache_path.empty() && !deep_refresh && saved_cache.Load(g_cache_path);
  const auto stamps = g_cache_path.empty()
      ? std::map<std::filesystem::path, library::PackageFileStamp>{} : PackageStamps(packages);
#endif
  for (const auto& [path, source] : packages) {
    std::optional<library::Package> package;
#if defined(RB_BLITZ_XBOX_UWP)
    const auto stamp = stamps.find(path);
    if (stamp != stamps.end()) package = saved_cache.Find(path, stamp->second);
    const bool hit = package.has_value();
    if (hit) ++discovery.cache_hits;
    else ++discovery.package_reads;
#endif
    if (!package) package = library::ReadPackage(path, measure ? &read_timing : nullptr);
    if (!package) {
      ++failed;
      continue;
    }
#if defined(RB_BLITZ_XBOX_UWP)
    if (stamp != stamps.end() && !package->extracted &&
        (hit || Stamp(platform::xbox::StatXboxDlcFile(path)) == stamp->second)) {
      discovery.cache.Add(stamp->second, *package);
    }
#endif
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
#if defined(RB_BLITZ_XBOX_UWP)
  discovery.save_cache = !g_cache_path.empty() &&
      (!loaded || discovery.cache_hits != saved_cache.Size() ||
       discovery.cache_hits != discovery.cache.Size());
#endif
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
    bool deep_refresh = false;
    {
      std::unique_lock<std::mutex> lock(g_mutex);
      g_wake.wait(lock, [] { return g_quit || g_pending; });
      if (g_quit) {
        return;
      }
      g_pending = false;
      g_building = true;
      revision = g_revision;
#if defined(RB_BLITZ_XBOX_UWP)
      deep_refresh = std::exchange(g_deep_refresh, false);
#endif
    }
#if defined(RB_BLITZ_XBOX_UWP)
    if (deep_refresh && !g_cache_path.empty()) {
      // A deep refresh can find edits with an unchanged size and write time.
      // Discard the older generation before reading so an interrupted rebuild
      // cannot leave those records eligible for reuse on the next launch.
      std::error_code error;
      std::filesystem::remove(g_cache_path, error);
      if (error) REXLOG_WARN("store_library: cannot discard the Xbox song catalog: {}", error.message());
    }
#endif
    Discovery discovery;
    [[maybe_unused]] bool built = false;
    try {
      discovery = Build(deep_refresh);
      built = true;
    } catch (const std::exception& error) {
      REXLOG_ERROR("song_management: package discovery failed: {}", error.what());
    }
    [[maybe_unused]] bool accepted = false;
#if defined(RB_BLITZ_XBOX_UWP)
    const auto indexed = discovery.packages.size();
    auto staged_cache = g_cache_path;
    staged_cache += ".pending";
    std::string cache_error;
    const bool staged = built && discovery.save_cache && discovery.cache.Save(staged_cache, &cache_error);
    bool saved = false;
#endif
    {
      const std::lock_guard<std::mutex> lock(g_mutex);
      if (revision == g_revision) {
#if defined(RB_BLITZ_XBOX_UWP)
        if (staged) {
          std::error_code error;
          std::filesystem::rename(staged_cache, g_cache_path, error);
          saved = !error;
          if (error) cache_error = error.message();
        }
#endif
        library::PublishPackages(std::move(discovery.packages));
        g_index = std::move(discovery.ownership);
        g_stale = false;
        ++g_generation;
        accepted = true;
      } else {
        g_pending = true;  // invalidation during a scan must not publish its old snapshot
#if defined(RB_BLITZ_XBOX_UWP)
        g_deep_refresh |= deep_refresh;
#endif
      }
      g_building = false;
    }
#if defined(RB_BLITZ_XBOX_UWP)
    if (staged && !saved) {
      std::error_code ignored;
      std::filesystem::remove(staged_cache, ignored);
    }
    if (!cache_error.empty()) REXLOG_WARN("store_library: cannot save Xbox song catalog: {}", cache_error);
    if (accepted && built && !g_cache_path.empty()) {
      REXLOG_INFO("store_library: Xbox song catalog packages={} cache_hits={} package_reads={} "
                  "indexed={} saved={}", discovery.cache_hits + discovery.package_reads,
                  discovery.cache_hits, discovery.package_reads, indexed, saved);
    }
#endif
  }
}

}  // namespace

void InstallStoreLibrary(const std::filesystem::path& user_data_root,
                         [[maybe_unused]] const std::filesystem::path& cache_root) {
  {
    const std::lock_guard<std::mutex> lock(g_mutex);
    if (g_installed) {
      return;
    }
    g_installed = true;
    g_user_data_root = user_data_root;
#if defined(RB_BLITZ_XBOX_UWP)
    if (!cache_root.empty()) g_cache_path = cache_root / "xbox-song-catalog.cache";
#endif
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

void InvalidateLibrary([[maybe_unused]] bool deep_refresh) {
  std::uint64_t dropped = 0;
  {
    const std::lock_guard<std::mutex> lock(g_mutex);
    g_stale = true;
    ++g_revision;
#if defined(RB_BLITZ_XBOX_UWP)
    g_deep_refresh |= deep_refresh;
#endif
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
