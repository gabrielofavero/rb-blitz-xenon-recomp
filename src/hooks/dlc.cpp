// SPDX-License-Identifier: GPL-2.0-only
// rb_blitz - ReXGlue Recompiled Project
//
// The DLC content root. Blitz enumerates its downloadable songs through the emulated
// Xbox content APIs, not by reading a directory of its own: the guest resolves
// XamContentAggregateCreateEnumerator at boot (it is not in the import table), gets
// one item per content package, and opens what it found. The SDK serves all of that
// from the content root under Documents\Rock Band Blitz, which is writable and holds the
// title's own saves, so this layer registers a second, read-only root instead:
//
//   <game_data_root>/dlc/<title_id>/<content_type>/<package>
//
// The packages are mounted where they lie - a real console stores DLC as STFS
// packages, not as extracted directories - and no write path ever resolves into this
// directory. 45410914 is Rock Band 3's title id, which Blitz lists as an alternate
// title id (XEX optional header 0x000407FF: 45410829, 45410869, 45410914) so RB3 DLC
// enumerates for Blitz; 5841122D is Blitz itself. See docs/tech-guides/dlc.md.
//
// A dumped song folder is not built that way: it is thousands of loose CON/LIVE
// containers in no particular arrangement, and it cannot be restructured on a volume
// without links. So a directory that is *not* the layout above is read as a flat
// library instead - each container is placed under the title id its own header names
// and the content type derived from it, by `--dlc_library` or by pointing `--dlc_root`
// at it - and handed
// to the content manager as such (fs::ScanDlcLibraries, then
// ContentManager::set_extra_content_library()). Nothing is copied or renamed: the
// library is resolved where it lies.
//
// Two adaptations, both measured rather than assumed (docs/tech-guides/dlc.md Ã‚Â§2.1):
//   * a saved-game package (00000001) - what a custom-song folder is made of - is
//     presented as marketplace content (00000002), because the title reads its
//     downloadable songs out of the marketplace enumeration and does not list a saved
//     game at all. `dlc_library_content_type` replaces this for the whole library.
//   * a library package with no license entries of its own is licensed with the
//     configured `license_mask` (1 by default), the value XamContentGetLicenseMask
//     answers with: the extra sources have no `.header` file to carry a mask, and an
//     unsigned custom CON carries none, so the title listed such a song and refused to
//     start it. The fallback lives in ContentManager::OpenContent(), beside the
//     `.header` read it stands in for.
//
// Hook hygiene (docs/reference/rb3-references.md Ã‚Â§8): the faithful behaviour, and the reason for the
// deviation.
//
// Faithful behaviour: the guest enumerates downloadable content through the emulated
// Xbox content APIs and the SDK serves them from the writable content root under
// Documents\Rock Band Blitz. The title has no notion of a DLC directory of its own, and
// nothing here disables that root - it keeps working exactly as it did.
//
// Deviation: two read-only sources are registered so packages under
// <game_data_root>/dlc - and in a flat library - enumerate and open like installed
// content. The structured one is mounted in place; the library one is resolved by
// each package's own header, because it has no title_id/content_type levels to mount
// against. Every early return below is a refusal to add a source, not a change to the
// guest's existing view: a missing directory, no usable package, no kernel state or no
// content manager leaves the SDK's own root as the only source, which is the faithful
// behaviour, and each is logged.
//
// Which refusal a source and its scan amount to is pure - fs::DecideDlcRegistration
// and fs::HasStructuredLayout in src/fs/dlc_layout.h, fs::ScanDlcLibraries in
// src/fs/dlc_library.h, covered by tests/dlc_layout_tests.cpp and
// tests/dlc_library_tests.cpp - so only handing the sources to the content manager
// needs a runtime.

#include "hooks/dlc.h"
#include "hooks/content_progress.h"

#include "localization/catalog.h"
#include "ui/notifications.h"

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <exception>
#include <future>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <stop_token>
#include <string>
#include <string_view>
#include <system_error>
#include <thread>
#include <utility>
#include <vector>

#include "settings/runtime_settings.h"
#include <rex/logging/log_category.h>
#include <rex/kernel/title_paths.h>
#include <rex/kernel/title_runtime.h>
#include <rex/kernel/types/content.h>
#include <rex/memory/endian.h>
#include <rex/ppc/hook.h>
#include <rex/xam/content_sources.h>
#include <rex/xam/content_validation.h>
#include <rex/path_settings.h>
#include <rex/platform/file.h>
#include "settings/runtime_values.h"

#include "diag/dlc_timing.h"
#include "hooks/menu_music_package.h"
#include "fs/dlc_layout.h"
#include "fs/dlc_library.h"
#include "fs/dlc_song_metadata.h"
#include "fs/native_song_folders.h"
#include "hooks/shell_music.h"
#include "library/song_management_runtime.h"
#include "platform/desktop_portable_paths.h"
#include "platform/guest_memory.h"
#include "graphics/preparation_loading.h"
#include <chrono>
#include "fs/refresh_state.h"
#include "store/store_download_service.h"
#include "store/store_library.h"
#include "store/store_serve.h"
#include "store/store_transfer.h"

// Defined by src/enhancements.cpp, which owns the `[enhancements]` table.

REX_EXTERN(__imp__sub_8236F148);  // XboxContent::Unmount

namespace rb_blitz::dlc {
namespace {

constexpr uint32_t kContentManagerAddress = 0x8280A64C;
constexpr uint32_t kContentManagerVtable = 0x8205DCCC;
constexpr uint32_t kXboxContentVtable = 0x8205D79C;
constexpr uint32_t kContentManagerStateOffset = 44;
constexpr uint32_t kContentManagerListOffset = 56;
constexpr uint32_t kXboxContentMountAliasOffset = 332;
constexpr uint32_t kXboxContentStateOffset = 344;
constexpr uint32_t kContentManagerReady = 1;
constexpr uint32_t kContentManagerClosing = 7;
constexpr uint32_t kXboxContentMounted = 4;

rex::Result<void> ValidateContentPackage(const rex::filesystem::IMountValidationView& view) {
  if (store::PackageDeletionInProgress())
    return rex::Err(rex::ErrorCategory::kValidation, "DLC package removal is in progress");
  std::string reason;
  if (fs::IsSafeSongContent(view, &reason)) return rex::Ok();
  REXLOG_WARN("dlc: Nope. Not here; refusing song content with {}", reason);
  return rex::Err(rex::ErrorCategory::kValidation, std::move(reason));
}

// A second, independent source: folders holding STFS packages in any arrangement,
// each package identified by the title id and content type in its own header
// (src/fs/dlc_library.h). This is what makes a dumped song folder - thousands of
// loose CON/LIVE containers - usable without restructuring it.


// The content type is how the guest decides what to do with an item, and a custom-song
// library is packaged as saved-game content (00000001) even though the title reads it
// out of the marketplace (00000002) one. Empty keeps each package's own type, which is
// the faithful reading; naming one presents the whole library under it.


// The scan's second lever on a cold library. The per-file cost of a first open is not
// the disk - it is whatever inspects a file the antivirus has not seen (measured ~16 ms
// per file cold against ~0.03 ms warm, on an NVMe SSD, and charged per file rather than
// per byte), so opening several at once overlaps it: the production scan measured 5.6x
// faster per file cold (16.1 ms/file against 2.9 ms/file, disjoint cold trees). The
// walk and the merge stay on the calling thread and in walk order, so the answer -
// items, names, counters, rejections - is exactly the same at any thread count
// (src/fs/dlc_library.h, tests/dlc_library_tests.cpp).


std::string JoinTitles(const std::vector<fs::DlcPackage>& packages) {
  std::vector<std::string> titles;
  for (const auto& package : packages) {
    if (std::find(titles.begin(), titles.end(), package.title_id) == titles.end()) {
      titles.push_back(package.title_id);
    }
  }
  std::sort(titles.begin(), titles.end());

  std::string text;
  for (const auto& title : titles) {
    if (!text.empty()) {
      text += ", ";
    }
    text += title;
  }
  return text;
}

std::string Hex8(uint32_t value) {
  char text[9];
  std::snprintf(text, sizeof(text), "%08X", value);
  return text;
}

std::string JoinLibraryRoots(const std::vector<std::filesystem::path>& roots) {
  std::string text;
  for (const auto& root : roots) {
    if (!text.empty()) {
      text += ", ";
    }
    text += root.string();
  }
  return text;
}

// What the library holds, summarised the way the structured log line summarises title
// directories: one entry per (title id, content type) group, with its package count.
std::string JoinLibraryGroups(const std::vector<fs::LibraryItem>& items) {
  std::map<uint64_t, std::size_t> counts;
  for (const auto& item : items) {
    ++counts[(uint64_t(item.title_id) << 32) | item.content_type];
  }

  std::string text;
  for (const auto& [key, count] : counts) {
    if (!text.empty()) {
      text += ", ";
    }
    text += Hex8(static_cast<uint32_t>(key >> 32)) + "/" +
            Hex8(static_cast<uint32_t>(key)) + " x" + std::to_string(count);
  }
  return text;
}

std::vector<std::filesystem::path> DesktopFallbackDlcRoots(
    const std::filesystem::path& game_data_root, const std::filesystem::path& selected) {
  std::vector<std::filesystem::path> roots;
#if !defined(RB_BLITZ_XBOX_UWP) && !defined(RB_BLITZ_IOS) && !defined(RB_BLITZ_ANDROID)
  // The Windows installer offers Downloaded Content under the default save root.
  // Keep it available when the game data itself is on read-only storage.
  const auto user_root = REX_PATHS().user_root.Get();
  const auto portable_data = platform::DesktopPortableData(rex::platform::GetExecutableFolder());
  const auto local = portable_data.empty() ? fs::ResolveDlcRoot({}, game_data_root)
                                           : portable_data / "DLCs";
  const auto downloaded = portable_data.empty() && !user_root.empty()
      ? user_root / "Downloaded Content" : std::filesystem::path{};
  for (const auto& root : {local, downloaded}) {
    if (root.empty()) continue;
    std::error_code ec;
    const auto absolute = std::filesystem::absolute(root, ec).lexically_normal();
    if (ec || fs::LibraryRootKey(absolute) == fs::LibraryRootKey(selected) ||
        std::filesystem::equivalent(absolute, selected, ec)) continue;
    roots.push_back(absolute);
  }
#endif
  return fs::UniqueLibraryRoots(roots);
}

void AppendExistingDlcRoots(std::vector<std::filesystem::path>& roots,
                            const std::vector<std::filesystem::path>& additional) {
  for (const auto& root : additional) {
    if (fs::IsDlcSourceDirectory(root)) roots.push_back(root);
  }
}

// The library roots the boot path and the in-game refresh both read: the structured
// root when it is *not* the layout (a dumped song folder), plus every configured
// library. The same folder named twice - a `dlc_root` a `dlc_library` entry also names,
// which is the shape the refresh harness drives - is one root, not two: walked twice,
// the scan files every package twice under two names (fs::UniqueLibraryRoots).
std::vector<std::filesystem::path> DiscoverLibraryRoots(const std::filesystem::path& game_data_root,
                                                        const std::filesystem::path& root,
                                                        const bool root_is_library,
                                                        const std::vector<std::filesystem::path>& fallback_roots) {
  std::vector<std::filesystem::path> roots;
  if (root_is_library) {
    roots.push_back(root);
  }
#if defined(RB_BLITZ_XBOX_UWP)
  // LocalState/DLCs also holds store downloads while a read-only drive is selected.
  const auto default_root = REX_PATHS().user_root.Get().parent_path() / "DLCs";
  if (default_root != root) roots.push_back(default_root);
#endif
  AppendExistingDlcRoots(roots, fallback_roots);
  for (const std::string& entry : fs::SplitPathList(rb_blitz::settings::title::dlc_library.Get())) {
    std::error_code ec;
    roots.push_back(std::filesystem::absolute(fs::ResolveDlcRoot(entry, game_data_root), ec));
  }
  return fs::UniqueLibraryRoots(roots);
}

struct BootScanResult {
  fs::LibraryScanResult library;
  fs::LibraryScanCacheStats cache;
  double scan_ms = 0;
};

struct NativeFolderScan {
  std::vector<std::filesystem::path> roots;
  std::filesystem::path cache;
  bool indexed = false;
  bool operator==(const NativeFolderScan&) const = default;
};

struct LibraryScanState {
  fs::DlcHeaderScanProgress headers;
  std::mutex mutex;
  uint32_t scanned = 0;
  uint32_t total = 0;
  std::vector<std::filesystem::path> ready;

  void Begin(const NativeFolderScan& config) {
    if (config.indexed) {
      headers.inventory = std::make_unique<fs::DlcInventory>();
      headers.inventory->native_asset = fs::IsNativeSongAssetPath;
    }
  }

  fs::NativeSongScanObserver Observe(bool publish_music, uint32_t threads) {
    fs::NativeSongScanObserver observer;
    if (headers.inventory) {
      observer.inventory = headers.inventory.get();
      observer.workers = threads ? threads : fs::DefaultDlcScanThreads();
      observer.bind_audio = fs::BindStreamedAudio;
      observer.index_hits = [](size_t hits) {
        REXLOG_INFO("dlc: YARG preparation index hits={}", hits);
      };
    }
    observer.progress = [this](uint32_t current, uint32_t expected) {
      const std::lock_guard lock(mutex);
      scanned = current;
      total = expected;
    };
    if (publish_music) {
      observer.prepared = [this](const auto& path) {
        const std::lock_guard lock(mutex);
        ready.push_back(path);
      };
    }
    return observer;
  }

  void ShowProgress() {
    uint32_t current, expected;
    {
      const std::lock_guard lock(mutex);
      current = scanned;
      expected = total;
    }
    if (!expected) {
      const auto files = headers.total.load(std::memory_order_relaxed);
      if (files) {
        const auto checked = headers.checked.load(std::memory_order_relaxed);
        content_progress::ObserveDiscoveryGate(content_progress::Phase::kCheckingFiles,
            static_cast<uint32_t>(std::min<size_t>(checked, UINT32_MAX)),
            static_cast<uint32_t>(std::min<size_t>(files, UINT32_MAX)));
        return;
      }
    }
    content_progress::ObserveDiscoveryGate(content_progress::Phase::kScanning, current, expected);
  }

  void PublishReadyMusic() {
    std::vector<std::filesystem::path> paths;
    {
      const std::lock_guard lock(mutex);
      paths.swap(ready);
    }
    if (!paths.empty()) shell_music::QueueScannedLibraryPaths(std::move(paths), false);
  }
};

NativeFolderScan NativeFolderConfig(const std::vector<std::filesystem::path>& library_roots,
                                    const std::filesystem::path& root, bool has_root,
                                    const std::filesystem::path& cache_root) {
  const bool indexed = rb_blitz::settings::title::dlc_yarg_scan.Get();
  NativeFolderScan config{library_roots, cache_root / (indexed ? "ny" : "ns"), indexed};
  if (has_root && std::ranges::find(config.roots, root) == config.roots.end()) {
    config.roots.push_back(root);
  }
  return config;
}

void WriteBadSongReports(const NativeFolderScan& config, const fs::LibraryScanResult& library,
                         std::stop_token stop) {
  for (const auto& root : config.roots) {
    if (stop.stop_requested()) return;
    std::error_code ec;
    if (!std::filesystem::is_directory(root, ec)) continue;
    const auto canonical_root = std::filesystem::canonical(root, ec);
    const auto root_key = fs::LibraryRootKey(root);
    const auto canonical_key = ec ? root_key : fs::LibraryRootKey(canonical_root);
    const auto relative_to = [](std::string_view entry, std::string_view base) -> std::string_view {
      if (entry == base) return ".";
      if (!entry.starts_with(base)) return {};
      entry.remove_prefix(base.size());
      if (base.ends_with('/')) return entry;
      return entry.starts_with('/') ? entry.substr(1) : std::string_view{};
    };

    std::set<std::string> lines;
    for (const auto& rejected : library.rejected) {
      auto relative = relative_to(rejected.entry, root_key);
      if (relative.empty()) relative = relative_to(rejected.entry, canonical_key);
      if (relative.empty()) continue;
      std::string line = std::string(relative) + ": " + rejected.reason;
      std::replace_if(line.begin(), line.end(), [](char c) {
        return c == '\r' || c == '\n' || c == '\t';
      }, ' ');
      lines.insert(std::move(line));
    }
    const auto report = root / fs::kBadSongsReportName;
    if (lines.empty()) {
      ec.clear();
      if (std::filesystem::is_regular_file(std::filesystem::symlink_status(report, ec))) {
        std::filesystem::remove(report, ec);
      }
      if (ec == std::errc::no_such_file_or_directory) ec.clear();
      if (ec) REXLOG_WARN("dlc: cannot clear {} ({})", fs::LibraryRootKey(report), ec.message());
      continue;
    }
    std::string contents;
    for (const auto& line : lines) contents += line + '\n';
    if (const auto written = rex::platform::WriteHostFile(report, contents); !written) {
      REXLOG_WARN("dlc: cannot write {} ({})", fs::LibraryRootKey(report), written.error().message);
    }
  }
}

void ScanNativeFolders(const NativeFolderScan& config, fs::LibraryScanResult& library,
                       bool retry_rejected, std::stop_token stop, bool deep_refresh,
                       const fs::NativeSongScanObserver& observer) {
  if (config.roots.empty()) return;
  const auto start = std::chrono::steady_clock::now();
  const auto before = library.items.size();
  fs::AppendNativeSongFolders(config.roots, config.cache, library, retry_rejected, stop,
                             deep_refresh, observer);
  WriteBadSongReports(config, library, stop);
  REXLOG_INFO("dlc: native song scan found {} package(s) from {} root(s) in {:.3f} ms",
              library.items.size() - before, config.roots.size(),
              std::chrono::duration<double, std::milli>(
                  std::chrono::steady_clock::now() - start).count());
}

struct BootScanJob {
  std::vector<std::filesystem::path> roots;
  std::filesystem::path extracted_root;
  std::filesystem::path cache_path;
  uint32_t content_type = 0;
  uint32_t threads = 0;
  NativeFolderScan native_folders;
  std::future<BootScanResult> result;
  std::stop_source stop;
  std::shared_ptr<LibraryScanState> scan_state;
};

// Only the app setup thread owns this slot. The worker owns its paths and
// promise, so an aborted setup can leave it to finish without runtime access.
std::optional<BootScanJob> g_boot_scan;
std::mutex g_initial_scan_mutex;
bool g_initial_scan_pending = false;
unsigned g_initial_scan_failures = 0;

void LogLibraryTiming(std::string_view route, const fs::LibraryScanResult& library,
                      const fs::LibraryScanCacheStats& stats) {
  if (!diag::dlc_timing::Enabled()) return;
  REXLOG_INFO("dlc_timing: library_scan route={} files={} cache_hits={} header_lookups={} "
              "walk_ms={:.3f} header_ms={:.3f}",
              route, library.files_seen, stats.reused, library.files_seen - stats.reused,
              stats.walk_ms, stats.header_ms);
}

void StartBootScan(BootScanJob& job, bool use_cache = true) {
  std::promise<BootScanResult> promise;
  job.result = promise.get_future();
  job.scan_state = std::make_shared<LibraryScanState>();
  std::thread([roots = job.roots, extracted_root = job.extracted_root, cache_path = job.cache_path,
               content_type = job.content_type, threads = job.threads, use_cache,
               stop = job.stop.get_token(), native_folders = job.native_folders,
               scan_state = job.scan_state,
               promise = std::move(promise)]() mutable {
    try {
      const auto started = std::chrono::steady_clock::now();
      fs::LibraryScanCacheStats cache;
      scan_state->Begin(native_folders);
      auto library = use_cache
          ? fs::ScanDlcLibrariesCached(roots, cache_path, content_type, threads, &cache,
                                       extracted_root, &scan_state->headers)
          : fs::ScanDlcLibraries(roots, content_type, threads, extracted_root, &cache,
                                 &scan_state->headers);
      LogLibraryTiming("boot", library, cache);
      auto observer = scan_state->Observe(true, threads);
      if (native_folders.indexed) {
        for (const auto& item : library.items) observer.prepared(item.host_path);
        REXLOG_INFO("dlc: YARG scan directories={} package_candidates={} cached={} native_workers={}",
                    observer.inventory->listings.size(), library.files_seen, cache.reused,
                    std::min(observer.workers, 8u));
      }
      ScanNativeFolders(native_folders, library, false, stop, false, observer);
      scan_state->headers.inventory.reset();
      const double scan_ms = std::chrono::duration<double, std::milli>(
          std::chrono::steady_clock::now() - started).count();
      promise.set_value({std::move(library), cache, scan_ms});
    } catch (...) {
      promise.set_exception(std::current_exception());
    }
  }).detach();
}

// A first-time library has no identity cache. Collect candidates without opening
// STFS headers so menu music can restore its path-keyed catalog
// before launch. False positives are not registered as DLC; the full scan below
// validates every item before the title creates an aggregate enumerator.
std::vector<std::filesystem::path> WalkLibraryCandidates(
    const std::vector<std::filesystem::path>& roots,
    const std::filesystem::path& extracted_root) {
  std::vector<std::filesystem::path> paths;
  auto pending = fs::LibraryWalkRoots(roots, extracted_root);
  std::set<std::filesystem::path> extracted_paths;
  while (!pending.empty()) {
    auto [directory, depth, root] = std::move(pending.back());
    pending.pop_back();
    const bool extracted_only = root == &extracted_root;
    const bool structured_area = fs::IsStructuredDlcArea(directory, extracted_root);
    if (extracted_only && structured_area) continue;
    std::error_code ec;
    if (!structured_area && fs::LooksLikeExtractedXboxDlc(directory)) {
      auto canonical = std::filesystem::canonical(directory, ec);
#if defined(RB_BLITZ_XBOX_UWP)
      if (ec && fs::IsDlcSourceDirectory(directory)) {
        canonical = directory.lexically_normal();
        ec.clear();
      }
#endif
      if (!ec && extracted_paths.insert(canonical).second) paths.push_back(canonical);
      continue;
    }
    std::filesystem::directory_iterator entries(directory,
        std::filesystem::directory_options::none, ec);
#if defined(RB_BLITZ_XBOX_UWP)
    if (ec) {
      if (const auto external = rex::platform::ListXboxFiles(directory)) {
        for (const auto& item : *external) {
          const auto path = directory / item.name;
          if (item.directory) {
            if (depth < fs::kMaxDlcFolderDepth && !fs::IsStoreStagingEntryName(fs::Utf8FileName(path))) {
              pending.push_back({path, depth + 1, root});
            }
          } else if (!extracted_only && fs::Utf8FileName(path) != fs::kBadSongsReportName &&
                     !fs::IsNativeSongAssetPath(path)) {
            paths.push_back(path);
          }
        }
      }
      continue;
    }
#endif
    if (ec) continue;
    const std::filesystem::directory_iterator end;
    while (entries != end) {
      const auto entry = *entries;
      entries.increment(ec);
      if (ec) break;
      if (fs::Utf8FileName(entry.path()) == fs::kBadSongsReportName) continue;
      const auto status = entry.status(ec);
      if (ec) { ec.clear(); continue; }
      if (std::filesystem::is_directory(status)) {
        if (depth < fs::kMaxDlcFolderDepth &&
            !fs::IsStoreStagingEntryName(fs::Utf8FileName(entry.path())) &&
            !entry.is_symlink(ec)) {
          pending.push_back({entry.path(), depth + 1, root});
        }
        ec.clear();
      } else if (!extracted_only && std::filesystem::is_regular_file(status) &&
                 !fs::IsNativeSongAssetPath(entry.path())) {
        paths.push_back(entry.path());
      }
    }
  }
  return paths;
}

void LogLibraryScanWarnings(const fs::LibraryScanResult& library) {
  for (const auto& root : library.depth_limited_roots) {
    REXLOG_WARN("dlc: skipped folders deeper than {} levels under '{}'",
                fs::kMaxDlcFolderDepth, root);
  }
  for (const auto& rejected : library.rejected) {
    REXLOG_WARN("dlc: ignoring {} ({})", rejected.entry, rejected.reason);
  }
}

// The same threaded scan serves boot and refresh. Capture the thread count at boot so
// the worker never reads the cvar registry.
fs::LibraryScanResult ScanLibrary(const std::vector<std::filesystem::path>& roots,
                                  const std::filesystem::path& extracted_root,
                                  const std::filesystem::path& identity_cache,
                                  uint32_t force_content_type, uint32_t scan_threads,
                                  const NativeFolderScan& native_folders, std::stop_token stop,
                                  const char* when, bool deep_refresh, LibraryScanState& scan_state) {
  const auto start = std::chrono::steady_clock::now();
  fs::LibraryScanCacheStats stats;
  scan_state.Begin(native_folders);
  fs::LibraryScanResult result = deep_refresh
      ? fs::RescanDlcLibraries(roots, identity_cache, force_content_type, scan_threads, &stats,
                               extracted_root, store::LegacyPackageCheck(), &scan_state.headers)
      : fs::ScanDlcLibrariesCached(roots, identity_cache, force_content_type, scan_threads, &stats,
                                   extracted_root, &scan_state.headers);
  LogLibraryTiming(when, result, stats);
  ScanNativeFolders(native_folders, result, true, stop, deep_refresh, scan_state.Observe(false, scan_threads));
  REXLOG_INFO("dlc: {} scanned roots='{}' content_type={:08X} packages={} files={} scan_ms={:.3f}",
              when, JoinLibraryRoots(roots), force_content_type, result.items.size(),
              result.files_seen,
              std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count());
  LogLibraryScanWarnings(result);
  return result;
}

// One content type for the whole library when one was named; otherwise
// fs::LibraryContentType() adapts each package. A value that is not hex digits is
// reported and ignored rather than silently dropping the override or the library.
// Read by both the boot path and the refresh so the two agree.
uint32_t ForceContentTypeFromCvar() {
  uint32_t force_content_type = 0;
  const std::string content_type_override = rb_blitz::settings::title::dlc_library_content_type.Get();
  if (!content_type_override.empty()) {
    if (!fs::ParseHex32(content_type_override, &force_content_type) || force_content_type == 0) {
      REXLOG_WARN("dlc: dlc_library_content_type '{}' is not an 8-digit hex content type, "
                  "adapting each package instead",
                  content_type_override);
      force_content_type = 0;
    }
  }
  return force_content_type;
}

// The content manager the DLC sources are handed to, or null before the guest exists.
rex::xam::IContentSources* ContentManagerOf(rex::kernel::TitleRuntime* runtime) {
  return runtime && runtime->IsLoaded() ? REX_INTERFACE(rex::xam::IContentSources) : nullptr;
}

// What the boot path resolved, kept so the in-game refresh - which runs from a
// filesystem hook with no arguments - can rebuild the same sources.
rex::kernel::TitleRuntime* g_runtime = nullptr;
std::filesystem::path g_structured_root;

bool PublishSources(rex::xam::IContentSources* service, std::vector<rex::xam::ContentSourceItem> items) {
  if (!service) return false;
  for (auto& item : items) item.tail = fs::StreamedAudio(item.host_path);
  auto result = service->ReplaceContentSources({g_structured_root, std::move(items)});
  if (!result) REXLOG_ERROR("dlc: content sources could not be published: {}", result.error().message);
  return result.has_value();
}

// Everything the refresh needs, resolved once in Configure() and read from there by both
// paths. The refresh is triggered from a guest thread, and this project's rule is that a
// guest thread never touches the cvar registry (the reason src/hooks/menu_filter.cpp and
// src/hooks/content_progress.cpp capture their settings at boot), so nothing below reads a
// cvar outside Configure().
std::vector<std::filesystem::path> g_library_roots;
std::vector<std::filesystem::path> g_optional_library_roots;
std::filesystem::path g_extracted_root;
std::filesystem::path g_identity_cache_path;
NativeFolderScan g_native_folders;
uint32_t g_force_content_type = 0;
uint32_t g_scan_threads = 1;
std::size_t g_content_count = 0;

// Keep the latest structured and flat package paths so the catalog and menu
// music can reuse the discovery scans. The initial structured paths are kept
// separately while boot waits for a deferred flat scan.
std::vector<std::filesystem::path> g_structured_paths;
std::vector<std::filesystem::path> g_package_paths;
std::map<std::filesystem::path, LibraryPackageSource> g_package_sources;
std::vector<std::filesystem::path> g_boot_candidate_paths;
std::mutex g_package_paths_mutex;
std::mutex g_library_io_mutex;

bool IsPreparedSongPath(const std::filesystem::path& path) {
  return !g_native_folders.cache.empty() &&
      path.parent_path().parent_path() == g_native_folders.cache;
}

void PublishScannedMusicPaths() {
  std::vector<std::filesystem::path> paths;
  {
    const std::lock_guard lock(g_package_paths_mutex);
    const std::set<std::filesystem::path> boot(g_boot_candidate_paths.begin(), g_boot_candidate_paths.end());
    for (const auto& path : g_package_paths) {
      if (!boot.contains(path)) paths.push_back(path);
    }
  }
  shell_music::QueueScannedLibraryPaths(std::move(paths));
}

void RebuildPackagePaths(const std::vector<fs::LibraryItem>& library) {
  const std::lock_guard<std::mutex> lock(g_package_paths_mutex);
  g_package_paths.clear();
  g_package_sources.clear();
  g_package_paths.reserve(g_structured_paths.size() + library.size());
  g_package_paths.insert(g_package_paths.end(), g_structured_paths.begin(),
                         g_structured_paths.end());
  for (const auto& path : g_structured_paths)
    g_package_sources.emplace(path.lexically_normal(), LibraryPackageSource{fs::Utf8FileName(path), {}});
  for (const auto& item : library) {
    g_package_paths.push_back(item.host_path);
    g_package_sources.emplace(item.host_path.lexically_normal(),
                              LibraryPackageSource{item.GuestFileName(), item.original_folder});
  }
}

// R7's in-game refresh. One runs at a time, on a worker thread, so the frame that asked
// for it keeps drawing (the scan is ~31 s on a 1,402-package library - docs/tech-guides/dlc.md Ã‚Â§4.2);
// PublishPendingRefresh() hands the immutable source snapshot to the content service
// from a guest thread before releasing discovery waiters.
//
// `g_refresh_state` decides both rules (src/fs/refresh_state.h); the payload between the
// two threads is `g_refresh_items`/`g_refresh_paths`/`g_refresh_count`, guarded by this
// mutex, written by the worker and moved out by the guest thread that takes it.
fs::RefreshState g_refresh_state;
std::mutex g_refresh_payload_mutex;
std::vector<rex::xam::ContentSourceItem> g_refresh_items;
std::vector<std::filesystem::path> g_refresh_paths;
std::map<std::filesystem::path, LibraryPackageSource> g_refresh_sources;
std::size_t g_refresh_count = 0;
std::uint64_t g_scanned_deletion = 0;
std::atomic<std::uint64_t> g_published_deletion{0};
// True from the instant a publisher takes the finished payload until the list is really
// handed to the content manager (see PublishPendingRefresh). Waiters must not resume on the
// take alone.
std::atomic<bool> g_refresh_publishing{false};

// The worker, kept so a finished one can be joined before the next starts. Its destructor
// detaches rather than joining, so a process that exits mid-scan cannot std::terminate on
// a still-joinable thread - the scan is host I/O and has nothing to tear down.
struct RefreshWorker {
  std::thread thread;
  std::stop_source stop;
  std::shared_ptr<LibraryScanState> scan_state;
  ~RefreshWorker() {
    stop.request_stop();
    if (thread.joinable()) {
      thread.detach();
    }
  }
};
RefreshWorker g_refresh_worker;
std::mutex g_refresh_worker_mutex;
fs::RefreshDepth g_refresh_depth;
bool g_restarting = false;

// The scan half of a refresh: reads the configuration Configure() captured, scans the
// libraries. Pure host work - no guest state, no content manager,
// no cvar registry - which is what makes it safe on a worker thread.
struct RefreshScan {
  std::uint64_t deletion = 0;
  std::vector<rex::xam::ContentSourceItem> items;
  std::vector<std::filesystem::path> paths;  // what R9 draws its menu pool from
  std::map<std::filesystem::path, LibraryPackageSource> sources;
};

RefreshScan ScanLibraryForRefresh(std::stop_token stop, bool deep_refresh, LibraryScanState& scan_state) {
  const std::lock_guard lock(g_library_io_mutex);
  auto roots = g_library_roots;
  auto native_folders = g_native_folders;
  if (!g_optional_library_roots.empty()) {
    // A store download may have created one of these directories since startup.
    AppendExistingDlcRoots(roots, g_optional_library_roots);
    AppendExistingDlcRoots(native_folders.roots, g_optional_library_roots);
    roots = fs::UniqueLibraryRoots(roots);
    native_folders.roots = fs::UniqueLibraryRoots(native_folders.roots);
  }
  const fs::LibraryScanResult library =
      ScanLibrary(roots, g_extracted_root, g_identity_cache_path, g_force_content_type, g_scan_threads,
                  native_folders, stop, "the refresh", deep_refresh, scan_state);

  RefreshScan scan;
  scan.deletion = store::PendingDeletionRefresh();
  scan.items.reserve(library.items.size());
  for (const auto& item : library.items) {
    scan.items.push_back({item.host_path, item.GuestFileName(), item.title_id,
                          rex::kernel::XContentType(item.content_type)});
  }
  // The same order RebuildPackagePaths() produces, built locally: the worker must not
  // touch g_package_paths, which a guest thread reads.
  const auto structured = g_structured_root.empty() ? fs::DlcScanResult{}
                                                    : fs::ScanDlcRoot(g_structured_root);
  scan.paths.reserve(structured.packages.size() + library.items.size());
  for (const auto& package : structured.packages) {
    scan.paths.push_back(package.host_path);
    scan.sources.emplace(package.host_path.lexically_normal(),
                         LibraryPackageSource{fs::Utf8FileName(package.host_path), {}});
  }
  for (const auto& item : library.items) {
    scan.paths.push_back(item.host_path);
    scan.sources.emplace(item.host_path.lexically_normal(),
                         LibraryPackageSource{item.GuestFileName(), item.original_folder});
  }
  return scan;
}

// The refresh's worker half, shared by R7's in-game row and the store's post-install refresh.
// The caller holds g_refresh_worker_mutex and has already won fs::RefreshState::Begin().
void StartRefreshWorker(const char* why, bool deep_refresh) {
  shell_music::BootMusicHandoff().Stop();
  if (g_refresh_worker.thread.joinable()) {
    g_refresh_worker.thread.join();
  }
  REXLOG_INFO("dlc: {} asked for a refresh; scanning {} library root(s) on a worker thread so "
              "the frame keeps drawing",
              why, g_library_roots.size());
  g_refresh_worker.stop = std::stop_source();
  g_refresh_worker.scan_state = std::make_shared<LibraryScanState>();
  g_refresh_worker.thread = std::thread([stop = g_refresh_worker.stop.get_token(), deep_refresh,
                                         scan_state = g_refresh_worker.scan_state] {
    RefreshScan scan = ScanLibraryForRefresh(stop, deep_refresh, *scan_state);
    if (stop.stop_requested()) {
      g_refresh_state.Reset();
      return;
    }
    const std::size_t count = scan.items.size();
    {
      std::lock_guard<std::mutex> lock(g_refresh_payload_mutex);
      g_refresh_items = std::move(scan.items);
      g_refresh_paths = std::move(scan.paths);
      g_refresh_sources = std::move(scan.sources);
      g_refresh_count = count;
      g_scanned_deletion = scan.deletion;
    }
    REXLOG_INFO("dlc: the refresh finished ({} package(s)); the running title's library is "
                "handed over on the next menu frame",
                count);
    g_refresh_state.Finish();
  });
}

// The caller holds g_refresh_worker_mutex. Check running first because Finish()
// sets pending before it clears running.
bool RefreshInFlight() {
  return g_refresh_state.Running() || g_refresh_state.Pending() || g_refresh_publishing.load();
}

bool TryStartRefresh(const char* why, bool deep) {
  if (RefreshInFlight() || !g_refresh_state.Begin()) {
    g_refresh_depth.Join(deep);
    return false;
  }
  StartRefreshWorker(why, g_refresh_depth.Start(deep));
  return true;
}

void FinishRefreshPublication() {
  const std::lock_guard worker_lock(g_refresh_worker_mutex);
  g_refresh_publishing.store(false);
  if (!g_restarting && g_refresh_depth.Queued())
    TryStartRefresh("a queued library refresh", false);
}

}  // namespace

void PrepareBootLibraryScan(const std::filesystem::path& game_data_root,
                            const std::filesystem::path& identity_cache_path) {
  std::error_code ec;
  const auto root = std::filesystem::absolute(
      fs::ResolveDlcRoot(rb_blitz::settings::title::dlc_root.Get(), game_data_root), ec);
  const bool has_root = !ec && fs::IsDlcSourceDirectory(root);
  const bool structured = has_root && fs::HasStructuredLayout(root);
  const bool flat_root = has_root && !structured;
  auto roots = DiscoverLibraryRoots(game_data_root, root, flat_root,
                                     DesktopFallbackDlcRoots(game_data_root, root));
  auto native_folders = NativeFolderConfig(roots, root, has_root, identity_cache_path.parent_path());
  if (roots.empty() && !structured && native_folders.roots.empty()) return;

  BootScanJob job;
  job.roots = roots;
  if (structured) job.extracted_root = root;
  job.cache_path = native_folders.indexed
      ? identity_cache_path.parent_path() / "dlc-yarg-identities.cache" : identity_cache_path;
  job.content_type = ForceContentTypeFromCvar();
  job.threads = rb_blitz::settings::title::dlc_scan_threads.Get();
  job.native_folders = std::move(native_folders);
  // Only the indexed route overlaps a cold inventory with graphics setup.
  // The default route defers cold header I/O until native discovery.
  if (job.native_folders.indexed || (std::filesystem::is_regular_file(job.cache_path, ec) && !ec)) {
    StartBootScan(job);
    if (job.native_folders.indexed) {
      REXLOG_INFO("dlc: started YARG scan during graphics setup");
    } else {
      REXLOG_INFO("dlc: started cached boot library scan during graphics setup");
    }
  } else {
    REXLOG_INFO("dlc: identity cache absent; first header scan will start on the "
                "title's content-discovery screen");
  }
  if (g_boot_scan) g_boot_scan->stop.request_stop();
  g_boot_scan.emplace(std::move(job));
}

bool Configure(rex::kernel::TitleRuntime* runtime, const std::filesystem::path& game_data_root) {
  if (!runtime || !runtime->IsLoaded()) return false;
  {
    std::lock_guard lock(g_refresh_worker_mutex);
    g_refresh_worker.stop.request_stop();
    if (g_refresh_worker.thread.joinable()) g_refresh_worker.thread.join();
    g_refresh_state.Reset();
    g_refresh_depth = {};
    g_refresh_publishing = false;
    g_restarting = false;
  }
  g_structured_root.clear();
  g_content_count = 0;
  g_runtime = runtime;
  rex::xam::IContentSources* content_manager = ContentManagerOf(runtime);
  auto* validation = REX_INTERFACE(rex::xam::IContentValidation);
  if (!content_manager || !validation) {
    REXLOG_ERROR("dlc: content source validation services are unavailable");
    return false;
  }
  if (auto result = validation->SetContentValidator(&ValidateContentPackage); !result) {
    REXLOG_ERROR("dlc: content validation could not be installed: {}", result.error().message);
    return false;
  }

  std::error_code ec;
  const std::filesystem::path root =
      std::filesystem::absolute(fs::ResolveDlcRoot(rb_blitz::settings::title::dlc_root.Get(), game_data_root), ec);
  const bool is_directory = !ec && fs::IsDlcSourceDirectory(root);

  // The structured root is scanned only when the directory is there and actually holds
  // the <title_id>/<content_type>/<package> layout. A folder of loose containers - the
  // case the library exists for - is scanned as a library instead, so pointing
  // --dlc_root at a dumped song folder just works. An absent folder is the normal case
  // and produces no scan's worth of noise.
  const auto structured_start = std::chrono::steady_clock::now();
  fs::DlcScanResult scan;
  bool structured = false;
  if (is_directory) {
    structured = fs::HasStructuredLayout(root);
    if (structured) {
      scan = fs::ScanDlcRoot(root);
      for (const auto& rejected : scan.rejected) {
        REXLOG_WARN("dlc: ignoring {} ({})", rejected.entry, rejected.reason);
      }
    }
  }

  if (structured) g_structured_root = root;

  REXLOG_INFO("dlc_sources: structured_root='{}' structured={} packages={} scan_ms={:.3f} "
              "user_root='{}' cache_root='{}'", root.string(), structured, scan.packages.size(),
              std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - structured_start).count(),
              REX_PATHS().user_root.Get().string(), REX_PATHS().cache_root.Get().string());

  // A dlc_root that is not the structured layout is a library too, so pointing it at a
  // dumped song folder needs no other configuration; the configured libraries join it.
  const auto fallback_roots = DesktopFallbackDlcRoots(game_data_root, root);
  const auto library_roots =
      DiscoverLibraryRoots(game_data_root, root, is_directory && !structured, fallback_roots);

  const uint32_t force_content_type = ForceContentTypeFromCvar();

  const auto latency = settings::WriteRuntimeSetting("kernel.deferred_overlapped_delay_ms", "0", rex::SettingLayer::kTitle);
  if (!latency.accepted()) REXLOG_WARN("dlc: completion latency setting was not applied: {}", latency.error);
  // Captured for the in-game refresh, which runs from a guest thread and must not read
  // the registry (see the comment on g_library_roots). The refresh therefore resolves the
  // same roots, content type and thread count this boot did, and cannot disagree with it.
  g_library_roots = library_roots;
  g_optional_library_roots = fallback_roots;
#if !defined(RB_BLITZ_XBOX_UWP) && !defined(RB_BLITZ_IOS) && !defined(RB_BLITZ_ANDROID)
  if (!is_directory && !root.empty()) g_optional_library_roots.push_back(root);
#endif
  g_extracted_root = structured ? root : std::filesystem::path{};
  g_native_folders = NativeFolderConfig(library_roots, root, is_directory,
                                        REX_PATHS().cache_root.Get());
  shell_music::QueueScannedLibraryPaths({});
  g_force_content_type = force_content_type;
  g_scan_threads = rb_blitz::settings::title::dlc_scan_threads.Get();

  // The selected DLC root is the preferred install destination. A structured root gets
  // 45410914/00000002/ and a flat or newly created root gets loose containers.
  {
    store::DownloadConfig downloads;
    downloads.initially_menu_safe = false;
    downloads.layout.destination_root = root;
    downloads.layout.structured = structured;
    downloads.protected_roots = {REX_PATHS().cache_root.Get(),
        runtime->GetTitlePaths().update_root.Get(), game_data_root / "gen", game_data_root / "ui",
        game_data_root / "songs"};
#if defined(RB_BLITZ_XBOX_UWP)
    const auto default_root = REX_PATHS().user_root.Get().parent_path() / "DLCs";
    if (root != default_root && !rex::platform::IsDirectoryWritable(root)) {
      downloads.layout.destination_root = default_root;
      downloads.layout.structured = fs::HasStructuredLayout(default_root);
      downloads.protected_roots.push_back(root);
      REXLOG_INFO("xbox_dlc: store downloads use '{}' while '{}' is selected",
                  default_root.string(), root.string());
    }
#elif !defined(RB_BLITZ_IOS) && !defined(RB_BLITZ_ANDROID)
    downloads.install_roots = {root};
    downloads.install_roots.insert(downloads.install_roots.end(), fallback_roots.begin(),
                                   fallback_roots.end());
    const auto portable_data = platform::DesktopPortableData(rex::platform::GetExecutableFolder());
    const bool offline_portable_library = !portable_data.empty() && !is_directory &&
        fs::LibraryRootKey(root) != fs::LibraryRootKey(portable_data / "DLCs");
    if (offline_portable_library || !fs::CanWriteDlcRoot(root, rex::platform::IsDirectoryWritable)) {
      downloads.protected_roots.push_back(root);
      for (const auto& fallback : fallback_roots) {
        if (fs::CanWriteDlcRoot(fallback, rex::platform::IsDirectoryWritable)) {
          downloads.layout = {fallback, fs::HasStructuredLayout(fallback)};
          REXLOG_INFO("dlc: store downloads use '{}' while '{}' is unavailable for writing",
                      fallback.string(), root.string());
          break;
        }
        downloads.protected_roots.push_back(fallback);
      }
    }
#endif
    downloads.receipt_path = REX_PATHS().user_root.Get() / "store" / "downloads.tsv";
    downloads.transfer = store::PlatformTransfer();
    // Native discovery refreshes the content sources when the player asks. A completed
    // download can otherwise kick off a scan just as the player starts the next song.
    downloads.packages = store::InstalledSongPackages;
    downloads.record_install = library::RecordPackageInstall;
    downloads.forget_package = store::ForgetInstalledPackage;
    downloads.library_ready = store::LibraryReady;
    downloads.log = [](std::string_view line, bool warning) {
      if (warning) {
        REXLOG_WARN("{}", line);
      } else {
        REXLOG_INFO("{}", line);
      }
    };
    downloads.deletion_roots = library_roots;
    downloads.deletion_roots.insert(downloads.deletion_roots.end(), fallback_roots.begin(),
                                    fallback_roots.end());
    downloads.deletion_roots.push_back(root);
    downloads.library_io = &g_library_io_mutex;
    downloads.verify_package = [](const store::PackageDeleteRequest& request) {
      const auto installed = library::FindCataloguedPackage(request.path);
      if (!installed || installed->identity != request.identity ||
          installed->original_folder != request.original_folder ||
          (request.original_snapshot && (!installed->original_snapshot ||
           *installed->original_snapshot != *request.original_snapshot)))
        return false;
      const auto package = library::ReadPackage(request.path);
      if (!package || package->identity != request.identity) return false;
      std::vector<std::string> members;
      for (const auto& song : package->songs) members.push_back(song.identity);
      return std::ranges::is_permutation(members, request.members);
    };
    downloads.prepare_delete = [runtime](const auto& path) {
      auto reason = shell_music::PreparePackageDeletion(path);
      if (!reason.empty()) return reason;
      for (const auto& mount : runtime->GetFileSystem().GetMounts()) {
        if (mount.source.empty()) continue;
        std::error_code ec;
        if (mount.source == path || std::filesystem::equivalent(mount.source, path, ec)) {
          shell_music::FinishPackageDeletion(path, false);
          return std::string(localization::Text("recomp.library.manage.package_open"));
        }
      }
      return std::string{};
    };
    downloads.finish_delete = [](const auto& path, bool changed) {
      shell_music::FinishPackageDeletion(path, changed);
      if (!changed) return;
      {
        const std::lock_guard lock(g_package_paths_mutex);
        std::erase(g_package_paths, path);
        g_package_sources.erase(path.lexically_normal());
      }
      graphics::NoteContentChanged("a DLC package was removed");
    };
    store::ConfigureDownloads(std::move(downloads));
  }
  // The registration half (P5): a served row's job token is the worker's handle on that offer, so
  // the serving path gets the boot's one registrar here - beside the destination, before any page
  // can be served, and never in a test, which installs its own (store_serve.h).
  store::SetOfferRegistrar([](std::string_view file_id, std::string_view url,
                              std::optional<std::int64_t> api_size, std::string_view title,
                              std::string_view artist, std::string_view song) {
    return store::RegisterOffer(store::OfferRecord{std::string(file_id), std::string(url),
                                                   api_size, std::string(title),
                                                   std::string(artist), std::string(song)})
        .value_or(std::string());
  });
  fs::LibraryScanResult library;
  bool scan_deferred = false;
  bool early_scan_failed = false;
  const auto identity_cache_path = REX_PATHS().cache_root.Get() /
      (g_native_folders.indexed ? "dlc-yarg-identities.cache" : "dlc-library-identities.cache");
  g_identity_cache_path = identity_cache_path;
  if (g_boot_scan && g_boot_scan->roots == library_roots &&
      g_boot_scan->extracted_root == g_extracted_root &&
      g_boot_scan->cache_path == identity_cache_path &&
      g_boot_scan->content_type == force_content_type &&
      g_boot_scan->threads == g_scan_threads &&
      g_boot_scan->native_folders == g_native_folders) {
    if (!g_boot_scan->result.valid() ||
        g_boot_scan->result.wait_for(std::chrono::milliseconds(0)) !=
            std::future_status::ready) {
      scan_deferred = true;
    } else {
      try {
        auto completed = g_boot_scan->result.get();
        library = std::move(completed.library);
        REXLOG_INFO("dlc: cached boot scan completed before launch; scan_ms={:.3f} "
                    "cache_loaded={} reused={} read={} saved={}",
                    completed.scan_ms, completed.cache.loaded, completed.cache.reused,
                    completed.cache.read, completed.cache.saved);
      } catch (const std::exception& error) {
        REXLOG_WARN("dlc: early scan failed ({}); retrying during native discovery", error.what());
        scan_deferred = true;
        early_scan_failed = true;
      }
    }
  } else if (!g_extracted_root.empty() || !g_native_folders.roots.empty()) {
    if (g_boot_scan) g_boot_scan->stop.request_stop();
    g_boot_scan.emplace(BootScanJob{library_roots, g_extracted_root, identity_cache_path, force_content_type,
                                    g_scan_threads, g_native_folders, {}, {}, {}});
    scan_deferred = true;
  } else {
    // A setup-time configuration mismatch is exceptional. Read the resolved
    // roots directly rather than publish a result from the wrong library.
    const auto started = std::chrono::steady_clock::now();
    fs::LibraryScanCacheStats cache;
    library = fs::ScanDlcLibrariesCached(library_roots, identity_cache_path,
                                         force_content_type, g_scan_threads, &cache, g_extracted_root);
    LogLibraryTiming("boot", library, cache);
    REXLOG_INFO("dlc: this boot scan_ms={:.3f} cache_loaded={} reused={} read={} saved={}",
                std::chrono::duration<double, std::milli>(
                    std::chrono::steady_clock::now() - started).count(),
                cache.loaded, cache.reused, cache.read, cache.saved);
  }
  if (!scan_deferred && g_boot_scan) {
    g_boot_scan->stop.request_stop();
    g_boot_scan.reset();
  }

  g_structured_paths.clear();
  g_structured_paths.reserve(scan.packages.size());
  for (const auto& package : scan.packages)
    g_structured_paths.push_back(package.host_path);

  if (scan_deferred) {
    const bool measure = diag::dlc_timing::Enabled();
    const auto candidates_started = measure ? std::chrono::steady_clock::now()
                                            : std::chrono::steady_clock::time_point{};
    // The indexed worker supplies validated paths as soon as headers finish.
    const auto candidates = g_native_folders.indexed ? std::vector<std::filesystem::path>{}
        : WalkLibraryCandidates(library_roots, g_extracted_root);
    if (measure) {
      REXLOG_INFO("dlc_timing: boot_candidates files={} walk_ms={:.3f}", candidates.size(),
                  diag::dlc_timing::Milliseconds(std::chrono::steady_clock::now() - candidates_started));
    }
    {
      const std::lock_guard<std::mutex> lock(g_package_paths_mutex);
      g_package_paths = g_structured_paths;
      g_package_sources.clear();
      for (const auto& path : g_structured_paths)
        g_package_sources.emplace(path.lexically_normal(), LibraryPackageSource{fs::Utf8FileName(path), {}});
      g_package_paths.insert(g_package_paths.end(), candidates.begin(), candidates.end());
      g_boot_candidate_paths = g_package_paths;
    }
    g_content_count = g_structured_paths.size() + candidates.size();
    {
      const std::lock_guard<std::mutex> lock(g_initial_scan_mutex);
      g_initial_scan_pending = true;
      g_initial_scan_failures = early_scan_failed ? 1 : 0;
    }
    if (!PublishSources(content_manager, {})) return false;
    REXLOG_INFO("dlc: first scan deferred to the title's native discovery screen; "
                "{} flat candidate(s) found, window remains available during header I/O",
                candidates.size());
    return true;
  }

  REXLOG_INFO("dlc: this boot scanned roots='{}' content_type={:08X} packages={} files={}",
              JoinLibraryRoots(library_roots), force_content_type, library.items.size(),
              library.files_seen);
  LogLibraryScanWarnings(library);
  g_content_count = scan.packages.size() + library.items.size();
  RebuildPackagePaths(library.items);
  {
    const std::lock_guard<std::mutex> lock(g_package_paths_mutex);
    g_boot_candidate_paths = g_package_paths;
    std::erase_if(g_boot_candidate_paths, IsPreparedSongPath);
  }

  if (!library.items.empty()) {
    if (force_content_type != 0) {
      REXLOG_INFO("dlc: library packages presented as content type {} (dlc_library_content_type)",
                  Hex8(force_content_type));
    } else if (library.adapted_saved_games != 0) {
      REXLOG_INFO("dlc: {} saved-game library package(s) presented as content type {} so the "
                  "title lists and plays them (dlc_library_content_type overrides this)",
                  library.adapted_saved_games, Hex8(fs::kMarketplaceContentType));
    }
  }

  const std::size_t structured_count = structured ? scan.packages.size() : 0;
  const std::size_t library_count = library.items.size();
  // Whether anything at all was asked for: a root to scan or a library to scan.
  // Without either, an absent DLC folder is just the normal case.
  const bool configured = is_directory || !library_roots.empty();

  // Which refusal, if any, the sources amount to. The decision itself is host logic
  // and is pinned by tests/dlc_layout_tests.cpp; only the effects below need a runtime.
  switch (fs::DecideDlcRegistration(configured, structured_count, library_count,
                                    content_manager != nullptr)) {
    case fs::DlcRegistration::kNoDirectory:
      REXLOG_INFO("dlc: no content directory at {}, DLC is served from the content root alone",
                  root.string());
      return true;
    case fs::DlcRegistration::kNoSource:
      REXLOG_WARN(
          "dlc: {} or the configured libraries hold no mountable package, nothing to mount",
          root.string());
      return true;
    case fs::DlcRegistration::kNoContentManager:
      REXLOG_WARN("dlc: no content manager to register the DLC sources with, nothing to mount");
      return true;
    case fs::DlcRegistration::kRegisterStructured:
    case fs::DlcRegistration::kRegisterLibrary:
    case fs::DlcRegistration::kRegisterBoth:
      break;
  }

  // Registering is all that needs doing: enumeration and opening both resolve against
  // these sources, and nothing writes to either.
  if (structured_count != 0) {

    REXLOG_INFO("dlc: {} package(s) for title(s) {} in {} (read-only, mounted in place)",
                structured_count, JoinTitles(scan.packages), root.string());
  }
  {
    std::vector<rex::xam::ContentSourceItem> items;
    items.reserve(library.items.size());
    for (const auto& item : library.items) {
      items.push_back({item.host_path, item.GuestFileName(), item.title_id,
                       rex::kernel::XContentType(item.content_type)});
    }
    if (!PublishSources(content_manager, std::move(items))) return false;
    PublishScannedMusicPaths();
    // Starts with the count the way the structured line does, so the acceptance
    // harness's `dlc: (\d+) package\(s\)` reads either source.
    REXLOG_INFO("dlc: {} package(s), {} not a container, in {} file(s) walked ({}) in {} "
                "by header or song folder (read-only, mounted in place)",
                library_count, library.other_files, library.files_seen,
                JoinLibraryGroups(library.items), JoinLibraryRoots(library_roots));
  }
  return true;
}

bool PublishInitialScanIfReady() {
  const std::lock_guard<std::mutex> lock(g_initial_scan_mutex);
  if (!g_initial_scan_pending) return true;
  if (!g_boot_scan) {
    REXLOG_ERROR("dlc: initial scan job was lost; continuing native discovery without flat DLC");
    ui::notifications::Post("dlc.discovery", ui::notifications::Level::kError,
        std::string(localization::Text("recomp.library.discovery.title")), std::string(localization::Text("recomp.library.discovery.failed")));
    g_initial_scan_pending = false;
    return true;
  }
  if (!g_boot_scan->result.valid()) {
    const bool use_cache = g_initial_scan_failures == 0;
    StartBootScan(*g_boot_scan, use_cache);
    g_boot_scan->scan_state->ShowProgress();
    REXLOG_INFO("dlc: initial header scan started behind the native discovery screen "
                "(cache={})", use_cache ? "enabled" : "disabled after error");
    return false;
  }
  g_boot_scan->scan_state->ShowProgress();
  if (g_boot_scan->result.wait_for(std::chrono::milliseconds(0)) != std::future_status::ready) {
    g_boot_scan->scan_state->PublishReadyMusic();
    return false;
  }

  BootScanResult completed;
  try {
    completed = g_boot_scan->result.get();
  } catch (const std::exception& error) {
    if (++g_initial_scan_failures <= 1) {
      REXLOG_WARN("dlc: initial scan failed ({}); retrying without cache", error.what());
      StartBootScan(*g_boot_scan, false);
      return false;
    }
    REXLOG_ERROR("dlc: initial scan failed twice ({}); continuing without flat DLC", error.what());
    ui::notifications::Post("dlc.discovery", ui::notifications::Level::kError,
        std::string(localization::Text("recomp.library.discovery.title")), std::string(localization::Text("recomp.library.discovery.failed")));
    PublishScannedMusicPaths();
    g_boot_scan.reset();
    g_initial_scan_pending = false;
    return true;
  }

  auto* content_manager = ContentManagerOf(g_runtime);
  bool published = false;
  if (content_manager) {
    std::vector<rex::xam::ContentSourceItem> items;
    items.reserve(completed.library.items.size());
    for (const auto& item : completed.library.items) {
      items.push_back({item.host_path, item.GuestFileName(), item.title_id,
                       rex::kernel::XContentType(item.content_type)});
    }
    published = PublishSources(content_manager, std::move(items));
  } else {
    REXLOG_WARN("dlc: initial scan found {} package(s), but no content manager is available",
                completed.library.items.size());
  }
  if (!published) {
    ui::notifications::Post("dlc.discovery", ui::notifications::Level::kError,
        std::string(localization::Text("recomp.library.discovery.title")), std::string(localization::Text("recomp.library.discovery.unavailable")));
    PublishScannedMusicPaths();
    g_boot_scan.reset();
    g_initial_scan_pending = false;
    return true;
  }
  RebuildPackagePaths(completed.library.items);
  PublishScannedMusicPaths();
  LogLibraryScanWarnings(completed.library);
  g_content_count = g_structured_paths.size() + completed.library.items.size();
  rb_blitz::store::InvalidateLibrary();
  REXLOG_INFO("dlc: initial scan published at native discovery; scan_ms={:.3f} "
              "packages={} files={} cache_loaded={} reused={} read={} saved={}",
              completed.scan_ms, completed.library.items.size(), completed.library.files_seen,
              completed.cache.loaded, completed.cache.reused, completed.cache.read,
              completed.cache.saved);
  g_boot_scan.reset();
  g_initial_scan_pending = false;
  return true;
}

void PublishPendingRefresh() {
  if (!g_refresh_state.Pending() || store::PackageDeletionInProgress()) return;
  std::vector<rex::xam::ContentSourceItem> items;
  std::vector<std::filesystem::path> paths;
  std::map<std::filesystem::path, LibraryPackageSource> sources;
  std::size_t count = 0;
  std::uint64_t deletion = 0;
  bool deep_refresh = false;
  {
    const std::lock_guard worker_lock(g_refresh_worker_mutex);
    if (g_restarting || g_refresh_state.Running()) return;
    if (g_refresh_depth.DeepQueued()) {
      // A deep scan can publish everything this incremental payload saw and
      // bypass stale caches. Discard this payload before starting the successor.
      if (g_refresh_state.Take()) TryStartRefresh("native song discovery", true);
      return;
    }
    std::lock_guard<std::mutex> lock(g_refresh_payload_mutex);
    // Take() is the gate, not the check above it: two guest threads arriving together
    // must publish one result once, and the payload behind it is only moved by the
    // thread that won.
    if (!g_refresh_state.Take()) {
      return;
    }
    // Marked under the same lock as the take, so a thread that sees the pending flag
    // already consumed also sees that the write below has not happened yet - the
    // enumeration wait resumes on both. Cleared after the write: the wait's contract is
    // that a list handed over is visible to whoever resumes (measured 2026-10-15:
    // without this, two of three waiting enumeration messages resumed between the take
    // and the write and created their enumerators against the OLD list).
    g_refresh_publishing.store(true);
    items = std::move(g_refresh_items);
    paths = std::move(g_refresh_paths);
    sources = std::move(g_refresh_sources);
    count = g_refresh_count;
    deletion = g_scanned_deletion;
    deep_refresh = g_refresh_depth.ActiveIsDeep();
  }
  if (deletion != store::PendingDeletionRefresh()) {
    FinishRefreshPublication();
    return;
  }

  rex::xam::IContentSources* content_manager = ContentManagerOf(g_runtime);
  if (content_manager == nullptr) {
    REXLOG_WARN("dlc: the refresh found {} package(s) but there is no content manager to "
                "update",
                count);
    FinishRefreshPublication();
    return;
  }
  if (!PublishSources(content_manager, std::move(items))) {
    FinishRefreshPublication();
    ui::notifications::Post("dlc.discovery", ui::notifications::Level::kError,
        std::string(localization::Text("recomp.library.refresh.title")), std::string(localization::Text("recomp.library.refresh.retry")));
    return;
  }
  // A published list is the one place every content change passes through -
  // the boot scan, a requested refresh and a store install (whose callback is
  // RefreshAfterStoreInstall). Compare as sets, because a rescan may order the
  // same packages differently, and only a real change retires readiness.
  const bool content_changed = [&] {
    auto before = LibraryPackagePaths(), after = paths;
    std::sort(before.begin(), before.end());
    std::sort(after.begin(), after.end());
    return before != after;
  }();
  g_content_count = paths.size();
  {
    const std::lock_guard<std::mutex> lock(g_package_paths_mutex);
    g_package_paths = std::move(paths);
    g_package_sources = std::move(sources);
  }
  if (content_changed || deletion) PublishScannedMusicPaths();
  // The list just changed, so the store's Downloaded index (Ã‚Â§3.2) is stale: drop it rather than
  // letting a page keep marking songs the library no longer (or newly) holds.
  rb_blitz::store::InvalidateLibrary(deep_refresh);
  g_published_deletion.store(deletion);
  // After the list is in place, never before: everything that waits on a refresh waits for
  // this to clear.
  FinishRefreshPublication();
  if (content_changed)
    rb_blitz::graphics::NoteContentChanged("the DLC library changed");
  REXLOG_INFO("dlc: refreshed the running title's DLC library: {} package(s) in {}", count,
              JoinLibraryRoots(g_library_roots));
}

bool DiscoveryCatalogReady() {
  if (library::CatalogReady()) return true;
  content_progress::ObserveDiscoveryGate(content_progress::Phase::kIndexing);
  store::RequestLibraryRefresh("native song discovery");
  return false;
}

bool RefreshReadyForDiscovery(bool needs_install_catalog) {
  using content_progress::Phase;
  const auto scanning = [] {
    content_progress::ObserveDiscoveryGate(Phase::kScanning);
    return false;
  };
  if (store::PackageDeletionInProgress()) return scanning();
  if (!PublishInitialScanIfReady()) return false;
  // Check running first: Finish() publishes pending before clearing running.
  // A scan that finishes during this check is picked up on the next frame.
  if (g_refresh_state.Running()) {
    const std::lock_guard worker_lock(g_refresh_worker_mutex);
    if (g_refresh_worker.scan_state) {
      g_refresh_worker.scan_state->ShowProgress();
      return false;
    }
    return scanning();
  }
  PublishPendingRefresh();
  {
    const std::lock_guard worker_lock(g_refresh_worker_mutex);
    if (RefreshInFlight()) return scanning();
  }
  const auto deletion = store::PendingDeletionRefresh();
  if (deletion && g_published_deletion.load() != deletion) {
    RefreshConfigured();
    return scanning();
  }
  if ((needs_install_catalog || deletion) && !DiscoveryCatalogReady()) return false;
  content_progress::ObserveDiscoveryGate(Phase::kEnumerating);
  return true;
}

bool LibrarySourcesReady() {
  const std::lock_guard lock(g_initial_scan_mutex);
  return !g_initial_scan_pending;
}

std::uint64_t DeletionRevisionForDiscovery() {
  const auto deletion = store::PendingDeletionRefresh();
  return g_published_deletion.load() == deletion ? deletion : 0;
}

void ReleasePackageForDeletion(PPCContext& ctx, uint8_t* base, const std::filesystem::path& path) {
  shell_music::ReleasePackagePlayback(ctx, base, path);
  if (!g_runtime) return;
  auto& filesystem = g_runtime->GetFileSystem();
  const auto mounts = filesystem.GetMounts();
  std::vector<std::string_view> devices;
  for (const auto& mount : mounts) {
    if (!mount.path.starts_with("\\Device\\Content\\")) continue;
    std::error_code ec;
    if (mount.source == path || std::filesystem::equivalent(mount.source, path, ec))
      devices.push_back(mount.path);
  }
  if (devices.empty()) return;

  // XboxContentMgr's native eviction path calls XboxContent::Unmount on the
  // mounted entry and puts the manager into state 7 to poll the close.
  const auto read = [base](uint32_t address) {
    return rex::memory::load_and_swap<uint32_t>(base + address);
  };
  const auto manager = read(kContentManagerAddress);
  if (!platform::GuestRangeReadable(base + manager, kContentManagerListOffset + 4) ||
      read(manager) != kContentManagerVtable ||
      read(manager + kContentManagerStateOffset) != kContentManagerReady) return;
  const auto head = manager + kContentManagerListOffset;
  bool closed = false;
  for (auto node = read(head); node != head && !devices.empty();) {
    if (!platform::GuestRangeReadable(base + node, 12)) break;
    const auto content = read(node + 8);
    const auto next = read(node);
    if (platform::GuestRangeReadable(base + content, kXboxContentStateOffset + 4) &&
        read(content) == kXboxContentVtable &&
        read(content + kXboxContentStateOffset) == kXboxContentMounted) {
      const auto* alias = reinterpret_cast<const char*>(base + read(content + kXboxContentMountAliasOffset));
      if (platform::GuestRangeReadable(alias, 12) && alias[11] == '\0' &&
          std::string_view(alias, 3) == "cnt") {
        const auto device = filesystem.FindLink(std::string(alias, 11) + ':');
        if (device && std::erase(devices, std::string_view(*device))) {
          PPCContext call = ctx;
          call.r3.u32 = content;
          __imp__sub_8236F148(call, base);
          ctx.fpscr = call.fpscr;
          closed = true;
        }
      }
    }
    if (next == node) break;
    node = next;
  }
  if (closed)
    rex::memory::store_and_swap<uint32_t>(base + manager + kContentManagerStateOffset,
                                         kContentManagerClosing);
}

bool NativeContentEnumerationReady(const uint8_t* base) {
  // The native ServerConnectPanel state-29 poll advances on ContentMgr's ready state.
  const auto manager = rex::memory::load_and_swap<uint32_t>(base + kContentManagerAddress);
  return manager && rex::memory::load_and_swap<uint32_t>(base + manager + kContentManagerStateOffset) ==
                        kContentManagerReady;
}

void CompleteDeletionDiscovery(std::uint64_t revision) {
  if (revision && g_published_deletion.load() == revision &&
      store::CompleteDeletionRefresh(revision))
    library::ClearDeletedSongs(revision);
}

void RefreshConfigured(bool deep_refresh) {
  if (store::PackageDeletionInProgress()) return;
  if (DeletionRevisionForDiscovery()) return;
  {
    const std::lock_guard<std::mutex> initial_lock(g_initial_scan_mutex);
    if (g_initial_scan_pending) {
      REXLOG_INFO("dlc: native discovery is already awaiting the initial library scan");
      return;
    }
  }
  {
    std::lock_guard<std::mutex> worker_lock(g_refresh_worker_mutex);
    if (g_restarting) return;
    if (g_runtime == nullptr) {
      return;
    }
    if (g_library_roots.empty() && g_optional_library_roots.empty() && g_structured_root.empty() &&
        g_native_folders.roots.empty()) {
      REXLOG_WARN("dlc: a refresh was asked for but no DLC library is configured, nothing to scan");
      return;
    }
    if (!TryStartRefresh("native song discovery", deep_refresh))
      REXLOG_INFO("dlc: a library refresh is active; native discovery waits for the requested depth");
  }
  // Return to the frame immediately. ServerConnectPanel defers its enumeration
  // until RefreshReadyForDiscovery() succeeds; it never enumerates a stale list.
}

// A verified store install requests the same host scan as Refresh Songs. The
// running guest still needs native discovery to rebuild its registered songs.
void RefreshAfterStoreInstall() {
  std::lock_guard<std::mutex> worker_lock(g_refresh_worker_mutex);
  if (g_restarting || g_runtime == nullptr) {
    return;
  }
  if (g_library_roots.empty() && g_optional_library_roots.empty() && g_structured_root.empty() &&
      g_native_folders.roots.empty()) {
    REXLOG_INFO("dlc: the store installed a package outside the sources configured at boot");
    return;
  }
  if (g_refresh_state.Running()) {
    REXLOG_INFO("dlc: a refresh is already running; the store's install rides it");
    return;
  }
  if (g_refresh_state.Pending() || g_refresh_publishing.load()) {
    // This install may postdate an already finished scan. Keep a successor
    // for it, and let the guest publish or supersede the existing payload first.
    g_refresh_depth.Queue(false);
    return;
  }
  TryStartRefresh("the store's install", false);
}

void DrainRefreshForRestart() {
  // P5: a restart must not race a download into the library. The service cancels the transfer
  // and joins its worker before the refresh barrier below.
  store::StopDownloads();
  std::lock_guard<std::mutex> worker_lock(g_refresh_worker_mutex);
  g_restarting = true;
  g_refresh_worker.stop.request_stop();
  if (g_refresh_worker.thread.joinable()) g_refresh_worker.thread.join();
  {
    std::lock_guard initial_lock(g_initial_scan_mutex);
    if (g_boot_scan) g_boot_scan->stop.request_stop();
    g_boot_scan.reset();
    g_initial_scan_pending = false;
  }
}

bool RefreshArmed() { return g_runtime != nullptr; }

std::size_t ContentItemCount() { return g_content_count; }

std::vector<std::filesystem::path> LibraryPackagePaths() {
  const std::lock_guard<std::mutex> lock(g_package_paths_mutex);
  return g_package_paths;
}

std::map<std::filesystem::path, LibraryPackageSource> LibraryPackageSources() {
  const std::lock_guard lock(g_package_paths_mutex);
  return g_package_sources;
}

std::vector<std::filesystem::path> BootCandidatePackagePaths() {
  const std::lock_guard<std::mutex> lock(g_package_paths_mutex);
  return g_boot_candidate_paths;
}

}  // namespace rb_blitz::dlc
