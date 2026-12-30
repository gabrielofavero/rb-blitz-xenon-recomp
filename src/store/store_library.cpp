// SPDX-License-Identifier: GPL-2.0-only
// rb_blitz - ReXGlue Recompiled Project
//
// See src/store/store_library.h.

#include "store/store_library.h"
#include "store/store_download_service.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <future>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <system_error>
#include <thread>
#include <utility>
#include <vector>

#include <rex/logging/log_category.h>
#include <rex/string/text.h>

#include "diag/dlc_timing.h"
#include "fs/atomic_file.h"
#include "fs/dlc_layout.h"
#include "hooks/dlc.h"
#include "hooks/menu_music_package.h"
#include "library/song_catalog_cache.h"
#include "settings/runtime_settings.h"
#include "library/song_management_runtime.h"
#include "store/store_serve.h"
#include "store/store_settings.h"

#if defined(RB_BLITZ_XBOX_UWP)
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
bool g_indexed = false;
uint32_t g_read_limit = 4;
bool g_stale = true;  // no build published, or the library changed since the last one
std::uint64_t g_revision = 0;
std::string g_reason;  // why the last build ran
std::filesystem::path g_user_data_root;  // immutable after installation
std::filesystem::path g_cache_path;
bool g_deep_refresh = false;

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
  library::SongCatalogCache cache;
  std::optional<library::SongCatalogCache::FileRevision> cache_revision;
  std::size_t cache_hits = 0;
  std::size_t package_reads = 0;
  std::size_t read_workers = 1;
  bool save_cache = false;
};

struct PackageInspection {
  const std::filesystem::path& path;
  const dlc::LibraryPackageSource& source;
  std::optional<library::PackageFileStamp> stamp;
  std::optional<library::Package> package;
  bool needs_read;
  bool stamp_still_matches;
  bool prepared = false;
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

std::optional<library::PackageFileStamp> ReadPackageStamp(const std::filesystem::path& path) {
#if defined(RB_BLITZ_XBOX_UWP)
  return Stamp(platform::xbox::StatXboxDlcFile(path));
#else
  return library::ReadRegularPackageStamp(path);
#endif
}

void InspectPackage(PackageInspection& inspection, bool deep_refresh,
                    library::PackageReadTiming* timing) {
  auto& handoff = shell_music::BootMusicHandoff();
  const auto& path = inspection.path;
  const auto& stamp = inspection.stamp;
  const auto music_generation = stamp && !inspection.prepared && !deep_refresh && inspection.source.original_folder.empty()
      ? handoff.Wanted(path) : std::nullopt;
  shell_music::PackageMusicFacts music;
  auto& package = inspection.package;
  package = library::ReadPackage(path, timing, music_generation ? &music : nullptr);
  const bool offer_music = music_generation && !music.files.streams.empty();
  if (stamp && (offer_music || (package && (!package->extracted || inspection.prepared))))
    inspection.stamp_still_matches = ReadPackageStamp(inspection.prepared ? path / "complete" : path) == stamp;
  if (offer_music && inspection.stamp_still_matches) {
    handoff.Offer(path, {*music_generation, {stamp->write_time, 1, stamp->size}, std::move(music)});
  }
  inspection.needs_read = false;
}

// Overlap storage latency for large cache misses. Each read owns its mount and
// result. The catalog worker below still publishes once, in source order.
std::size_t InspectPackages(const std::vector<PackageInspection*>& misses, bool deep_refresh,
                               library::PackageReadTiming* timing) {
  constexpr std::size_t kMinParallelReads = 32;
  constexpr std::size_t kMaxReadWorkers = 4;
  const auto worker_count = std::min<std::size_t>(g_read_limit, std::thread::hardware_concurrency());
  if (misses.size() < kMinParallelReads || worker_count < 2) return 1;

  std::atomic<std::size_t> next{0};
  std::array<library::PackageReadTiming, kMaxReadWorkers> worker_timings{};
  const auto read = [&](std::size_t worker) {
    for (;;) {
      const auto index = next.fetch_add(1, std::memory_order_relaxed);
      if (index >= misses.size()) return;
      InspectPackage(*misses[index], deep_refresh, timing ? &worker_timings[worker] : nullptr);
    }
  };

  std::vector<std::future<void>> helpers;
  helpers.reserve(worker_count - 1);
  for (std::size_t worker = 1; worker < worker_count; ++worker) {
    try {
      helpers.emplace_back(std::async(std::launch::async, read, worker));
    } catch (const std::system_error&) {
      break;  // The catalog worker drains the queue even if no helper could start.
    }
  }
  read(0);
  for (auto& helper : helpers) helper.get();

  if (timing) {
    for (const auto& read_timing : worker_timings) {
      timing->mount += read_timing.mount;
      timing->metadata += read_timing.metadata;
      timing->charts += read_timing.charts;
      timing->package_opens += read_timing.package_opens;
      timing->header_reopens += read_timing.header_reopens;
      timing->metadata_reads += read_timing.metadata_reads;
      timing->chart_opens += read_timing.chart_opens;
      timing->chart_bytes += read_timing.chart_bytes;
    }
  }
  return helpers.size() + 1;
}

// The catalog worker owns the output and merges the package inspections.
Discovery Build(bool deep_refresh) {
  Discovery discovery;
  library::SongCatalogCache saved_cache;
  bool loaded = false;
  if (!g_cache_path.empty()) {
    if (deep_refresh) {
      // A deep refresh can find edits with unchanged size and write time. Invalidate
      // the old generation before reading so neither an interrupted refresh nor an
      // older writer can make it eligible for reuse.
      fs::FileLock cache_lock;
      std::string reason;
      if (cache_lock.Acquire(g_cache_path, &reason))
        discovery.cache_revision = library::SongCatalogCache::Invalidate(g_cache_path, &reason);
      if (!reason.empty()) REXLOG_WARN("store_library: cannot invalidate song catalog: {}", reason);
    } else {
      loaded = saved_cache.Load(g_cache_path, &discovery.cache_revision);
    }
  }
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
  auto* timing = measure ? &read_timing : nullptr;
  std::size_t mounted = 0;
  std::size_t failed = 0;
  const auto collect = [&](PackageInspection& inspection) {
    if (inspection.needs_read) InspectPackage(inspection, deep_refresh, timing);
    auto& package = inspection.package;
    const auto& source = inspection.source;
    if (!package) {
      ++failed;
      return;
    }
    if (inspection.stamp && inspection.stamp_still_matches) {
      discovery.cache.Add(*inspection.stamp, *package, inspection.prepared);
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
  };
#if defined(RB_BLITZ_XBOX_UWP)
  const auto stamps = g_cache_path.empty()
      ? std::map<std::filesystem::path, library::PackageFileStamp>{} : PackageStamps(packages);
  const bool batch = true;
#else
  const bool batch = g_indexed;
#endif
  std::vector<PackageInspection> inspections;
  if (batch) inspections.reserve(packages.size());  // keep pointers in misses valid
  std::vector<PackageInspection*> misses;
  for (const auto& [path, source] : packages) {
    const bool prepared = g_indexed && !g_cache_path.empty() &&
        path.parent_path().parent_path() == g_cache_path.parent_path() / "ny";
#if defined(RB_BLITZ_XBOX_UWP)
    const auto found = stamps.find(path);
    auto stamp = found == stamps.end() ? std::nullopt : std::optional{found->second};
#else
    auto stamp = g_cache_path.empty() || prepared || !source.original_folder.empty()
        ? std::nullopt : ReadPackageStamp(path);
#endif
    if (prepared) stamp = ReadPackageStamp(path / "complete");
    auto package = stamp && loaded ? saved_cache.Find(path, *stamp) : std::nullopt;
    if (package) package->extracted = prepared;
    const bool hit = package.has_value();
    if (hit) ++discovery.cache_hits;
    else ++discovery.package_reads;
    PackageInspection inspection{path, source, stamp, std::move(package), !hit, hit, prepared};
    if (!batch) {
      collect(inspection);
      continue;
    }
    inspections.push_back(std::move(inspection));
    if (!hit && (g_indexed || (stamp && source.original_folder.empty())))
      misses.push_back(&inspections.back());
  }
  if (batch) {
    discovery.read_workers = InspectPackages(misses, deep_refresh, timing);
    for (auto& inspection : inspections) collect(inspection);
  }
  discovery.save_cache = discovery.cache_revision.has_value() &&
      (!loaded || discovery.cache_hits != saved_cache.Size() ||
       discovery.cache_hits != discovery.cache.Size());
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
                "chart_bytes={} chart_ms={:.3f} total_ms={:.3f} read_workers={}",
                read_timing.package_opens, mounted, discovery.ownership->size(),
                Milliseconds(read_timing.mount), read_timing.metadata_reads,
                Milliseconds(read_timing.metadata), read_timing.header_reopens,
                read_timing.chart_opens, read_timing.chart_bytes, Milliseconds(read_timing.charts),
                Milliseconds(Clock::now() - started), discovery.read_workers);
  }
  return discovery;
}

bool SaveCatalog(const Discovery& discovery, std::uint64_t revision, std::string& error) {
  if (!discovery.save_cache) return false;
  fs::FileLock cache_lock;
  if (!cache_lock.Acquire(g_cache_path, nullptr, false) ||
      !library::SongCatalogCache::MatchesRevision(g_cache_path, discovery.cache_revision)) return false;

  auto staged_cache = g_cache_path;
  staged_cache += ".pending";
  if (!discovery.cache.Save(staged_cache, &error)) return false;

  std::error_code rename_error;
  {
    const std::lock_guard<std::mutex> lock(g_mutex);
    if (revision == g_revision) {
      std::filesystem::rename(staged_cache, g_cache_path, rename_error);
      if (!rename_error) return true;
    }
  }
  std::error_code ignored;
  std::filesystem::remove(staged_cache, ignored);
  if (rename_error) error = rename_error.message();
  return false;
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
      deep_refresh = std::exchange(g_deep_refresh, false);
    }
    Discovery discovery;
    bool built = false;
    try {
      discovery = Build(deep_refresh);
      built = true;
    } catch (const std::exception& error) {
      REXLOG_ERROR("song_management: package discovery failed: {}", error.what());
    }
    bool accepted = false;
    const auto indexed = discovery.packages.size();
    {
      const std::lock_guard<std::mutex> lock(g_mutex);
      if (revision == g_revision) {
        library::PublishPackages(std::move(discovery.packages));
        g_index = std::move(discovery.ownership);
        g_stale = false;
        ++g_generation;
        accepted = true;
      } else {
        g_pending = true;  // invalidation during a scan must not publish its old snapshot
        g_deep_refresh |= deep_refresh;
      }
      g_building = false;
    }
    if (accepted && built && !g_cache_path.empty()) {
      std::string cache_error;
      const bool saved = SaveCatalog(discovery, revision, cache_error);
      if (!cache_error.empty()) REXLOG_WARN("store_library: cannot save song catalog: {}", cache_error);
#if defined(RB_BLITZ_XBOX_UWP)
      constexpr std::string_view catalog_name = "Xbox song catalog";
#else
      constexpr std::string_view catalog_name = "song catalog";
#endif
      REXLOG_INFO("store_library: {} packages={} cache_hits={} package_reads={} "
                  "indexed={} saved={} read_workers={}", catalog_name,
                  discovery.cache_hits + discovery.package_reads, discovery.cache_hits,
                  discovery.package_reads, indexed, saved, discovery.read_workers);
    }
  }
}

}  // namespace

void InstallStoreLibrary(const std::filesystem::path& user_data_root,
                         const std::filesystem::path& cache_root) {
  {
    const std::lock_guard<std::mutex> lock(g_mutex);
    if (g_installed) {
      return;
    }
    g_installed = true;
    g_user_data_root = user_data_root;
    g_indexed = rb_blitz::settings::title::dlc_yarg_scan.Get();
    if (g_indexed) {
      const auto threads = rb_blitz::settings::title::dlc_scan_threads.Get();
      g_read_limit = threads ? std::min(threads, 4u) : 4u;
    }
#if defined(RB_BLITZ_XBOX_UWP)
    if (!cache_root.empty()) g_cache_path = cache_root / "xbox-song-catalog.cache";
#else
    if (!cache_root.empty()) g_cache_path = cache_root / "song-catalog.cache";
#endif
    if (g_indexed && !cache_root.empty()) g_cache_path = cache_root / "yarg-song-catalog.cache";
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

void InvalidateLibrary(bool deep_refresh) {
  std::uint64_t dropped = 0;
  {
    const std::lock_guard<std::mutex> lock(g_mutex);
    g_stale = true;
    ++g_revision;
    g_deep_refresh |= deep_refresh;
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

std::function<bool(const std::filesystem::path&)> LegacyPackageCheck() {
  struct Snapshot {
    std::once_flag loaded;
    library::SongCatalogCache catalog;
  };
  return [snapshot = std::make_shared<Snapshot>()](const std::filesystem::path& path) {
    std::call_once(snapshot->loaded, [&] {
      if (!g_cache_path.empty()) snapshot->catalog.Load(g_cache_path);
    });
    const auto stamp = ReadPackageStamp(path);
    const auto previous = stamp ? snapshot->catalog.Find(path, *stamp) : std::nullopt;
    if (!previous) return false;
    const auto current = library::ReadPackage(path);
    return current && current->identity == previous->identity;
  };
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
