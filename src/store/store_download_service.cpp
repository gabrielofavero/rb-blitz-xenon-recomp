// SPDX-License-Identifier: GPL-2.0-only
// rb_blitz - ReXGlue Recompiled Project
//
// See store_download_service.h.

#include "store/store_download_service.h"

#include "localization/catalog.h"
#include "nlohmann/json.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <charconv>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <fstream>
#include <limits>
#include <map>
#include <mutex>
#include <cstdio>
#include <set>
#include <thread>
#include <tuple>
#include <utility>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

#include "fs/atomic_file.h"
#include "fs/dlc_layout.h"
#include "store/rhythmverse_client.h"
#include "store/store_settings.h"
#include "util/sha256.h"

namespace rb_blitz::store {
namespace {

constexpr std::string_view kStorePrefix = "rbbz-store/";
constexpr std::string_view kReceiptHeader = "# rbbz-store downloads v1";
constexpr std::size_t kMaxQueuedJobs = 8;
constexpr std::size_t kHistoryLimit = 256;
constexpr std::size_t kTransferWorkers = 2;

struct QueueEntry {
  std::uint64_t id = 0;
  OfferRecord offer;
  bool paused = false;
  bool cancelled = false;
  std::string install_target;
  std::string digest;
  std::uint64_t bytes = 0;
};

struct HistoryEntry {
  std::uint64_t id = 0;
  std::string file_id;
  DownloadQueueRow row;
  std::string installed_path;
  bool discovery_pending = false;
  std::int64_t receipt_stamp = 0;
};

struct TransferControl {
  std::atomic<bool> interrupt{false};
};

struct State {
  std::mutex mutex;
  std::mutex worker_mutex;
  std::mutex mutation_mutex;
  std::mutex log_mutex;
  std::condition_variable wake_workers;
  DownloadConfig config;
  bool configured = false;
  bool menu_safe = true;
  bool paused_all = false;
  std::map<std::string, OfferRecord> offers;
  std::map<std::string, JobStatus> jobs;
  std::map<std::string, std::filesystem::path> installed;
  std::deque<std::string> queue;
  std::map<std::string, QueueEntry> entries;
  std::deque<HistoryEntry> history;
  std::vector<DownloadEvent> events;
  std::uint64_t revision = 0;
  std::uint64_t next_id = 0;
  std::map<std::string, PackageDeleteRequest> deletions;
  std::uint64_t next_deletion = 0;
  std::uint64_t pending_deletion_refresh = 0;
  bool deletion_refresh_required = false;
  std::map<std::string, std::shared_ptr<TransferControl>> active;
  bool active_deleting = false;
  bool stopping = false;
  std::array<std::thread, kTransferWorkers> workers;
  std::filesystem::path queue_path;
  std::unique_ptr<fs::FileLock> queue_lock;
  bool can_persist = true;

  ~State() {
    {
      std::lock_guard<std::mutex> lock(mutex);
      stopping = true;
      for (const auto& [_, control] : active) control->interrupt.store(true);
    }
    wake_workers.notify_all();
    for (auto& worker : workers) if (worker.joinable()) worker.join();
  }
};

State& S() {
  static State state;
  return state;
}

void LogLine(const std::string_view line, const bool warning = false) {
  std::function<void(std::string_view, bool)> sink;
  {
    const std::lock_guard<std::mutex> lock(S().mutex);
    sink = S().config.log;
  }
  if (sink) {
    const std::lock_guard callback_lock(S().log_mutex);
    sink(line, warning);
  }
}

std::int64_t Timestamp() {
  return std::chrono::duration_cast<std::chrono::seconds>(
      std::chrono::system_clock::now().time_since_epoch()).count();
}

bool ContainedBy(const std::filesystem::path& path, const std::filesystem::path& root) {
  if (root.empty()) return false;
  const auto relative = path.lexically_relative(root);
  return !relative.empty() && *relative.begin() != "..";
}

std::string StoredPackagePath(const std::filesystem::path& path, const DownloadConfig& config) {
  const auto utf8 = (config.install_roots.empty()
      ? path.lexically_relative(config.layout.destination_root) : path).generic_u8string();
  return {utf8.begin(), utf8.end()};
}

// Persisted paths name a concrete package under a configured install root.
std::filesystem::path PackagePath(std::string_view stored, const DownloadConfig& config) {
  if (stored.empty() || stored.find('\\') != stored.npos || stored.find('\0') != stored.npos)
    return {};
  const auto path = std::filesystem::path(std::u8string(stored.begin(), stored.end()));
  const auto name = path.filename().u8string();
  if (path.filename().empty() || path != path.lexically_normal() ||
      !IsValidInstallName(std::string(name.begin(), name.end()))) return {};
  for (const auto& part : path) if (part == ".." || part == ".") return {};
  if (!path.has_root_path()) {
    const auto& root = config.install_roots.empty() ? config.layout.destination_root
                                                   : config.install_roots.front();
    return root / path;
  }
  if (!path.is_absolute()) return {};
  for (const auto& root : config.install_roots) {
    if (ContainedBy(path, root) && !ContainedBy(root, path)) return path;
  }
  return {};
}

bool SaveQueueLocked(std::string* error = nullptr) {
  if (S().queue_path.empty()) return true;
  if (!S().can_persist) {
    if (error) *error = "the download queue could not be opened";
    return false;
  }
  using nlohmann::json;
  json jobs = json::array();
  for (const auto& token : S().queue) {
    const auto& entry = S().entries.at(token);
    const auto& offer = entry.offer;
    jobs.push_back({{"id", entry.id}, {"file_id", offer.file_id}, {"url", offer.url},
                    {"title", offer.title}, {"artist", offer.artist}, {"song", offer.song},
                    {"api_size", offer.api_size.value_or(0)}, {"paused", entry.paused},
                    {"cancelled", entry.cancelled}, {"target", entry.install_target},
                    {"digest", entry.digest}, {"bytes", entry.bytes}});
  }
  json history = json::array();
  for (const auto& entry : S().history) {
    const auto& row = entry.row;
    history.push_back({{"id", entry.id}, {"file_id", entry.file_id}, {"token", row.token},
                       {"title", row.title}, {"artist", row.artist}, {"stamp", row.stamp},
                       {"state", JobStateToken(row.status.state)}, {"bytes", row.status.received},
                       {"error", DownloadErrorToken(row.status.error)}, {"detail", row.status.detail},
                       {"path", entry.installed_path}, {"pending", entry.discovery_pending},
                       {"receipt_stamp", entry.receipt_stamp}});
  }
  return fs::WriteAtomic(S().queue_path,
      json{{"version", 1}, {"paused_all", S().paused_all}, {"next_id", S().next_id},
           {"jobs", std::move(jobs)}, {"history", std::move(history)}}.dump(
              -1, ' ', false, json::error_handler_t::replace) + "\n", error);
}

std::string QueueTitle(const OfferRecord& offer) {
  return !offer.song.empty() ? offer.song : (!offer.title.empty() ? offer.title : offer.file_id);
}

std::optional<StagedInstall> PlanQueueInstall(const DownloadConfig& config,
                                              std::string_view file_id,
                                              std::string_view title, std::string* error) {
  auto install = PlanInstall(config.layout, file_id, title, error);
  if (install && !config.receipt_path.empty()) {
    // Two profiles can use the same library root. Scope partial files and cleanup to
    // the queue under this profile's lock.
    const auto profile = config.receipt_path.lexically_normal().generic_u8string();
    const auto chars = std::string_view(reinterpret_cast<const char*>(profile.data()), profile.size());
    install->staging_dir /= "queue-" + util::HashHex(chars).substr(0, 16);
    install->part_path = install->staging_dir / install->part_path.filename();
  }
  return install;
}

bool HasPendingLocked() {
  return std::ranges::any_of(S().history, &HistoryEntry::discovery_pending);
}

void TrimHistoryLocked() {
  while (S().history.size() > kHistoryLimit) {
    const auto entry = std::ranges::find_if(S().history,
        [](const auto& item) { return !item.discovery_pending; });
    if (entry == S().history.end()) break;
    S().history.erase(entry);
  }
}

void PostEventLocked(DownloadEvent event) {
  // The game consumes this queue on safe menu frames. Keep terminal events available even
  // when several workers finish in the same frame.
  S().events.push_back(std::move(event));
}

void FinishDownloadLocked(const std::string& token, JobStatus status,
                          std::string installed_path = {}, std::int64_t receipt_stamp = 0) {
  auto entry = S().entries.extract(token);
  if (!entry) return;
  const auto& job = entry.mapped();
  const bool installed = status.state == JobState::kInstalled;
  const std::string title = QueueTitle(job.offer);
  S().history.push_back({job.id, job.offer.file_id,
      {token, title, job.offer.artist, status, Timestamp(), false, job.id},
      std::move(installed_path),
      installed, receipt_stamp});
  TrimHistoryLocked();
  S().jobs[token] = std::move(status);
  std::erase(S().queue, token);
  ++S().revision;
  const bool drained = S().queue.empty() && HasPendingLocked();
  if (installed) {
    PostEventLocked({DownloadEventKind::kInstalled, token, title, drained});
  } else if (S().jobs.at(token).state == JobState::kFailed) {
    const auto& status = S().jobs.at(token);
    PostEventLocked({DownloadEventKind::kFailed, token, title, false, status.error, status.detail});
  }
  if (!installed && drained) PostEventLocked({DownloadEventKind::kDrained, {}, {}, true});
}

void SetFailed(const std::string& token, const DownloadError error, const std::string& detail) {
  {
    const std::lock_guard<std::mutex> lock(S().mutex);
    JobStatus& status = S().jobs[token];
    status.state = JobState::kFailed;
    status.error = error;
    status.bucket = 0;
    status.detail = detail;
    if (S().entries.contains(token)) {
      if (S().entries.at(token).cancelled)
        status = JobStatus{JobState::kCancelled, 0, DownloadError::kCancelled};
      FinishDownloadLocked(token, status);
      SaveQueueLocked();
    }
  }
  LogLine("store_download: job " + token + " failed (" + std::string(DownloadErrorToken(error)) +
              "): " + detail,
          true);
}

void EndInterruptedTransfer(const std::string& token) {
  std::lock_guard<std::mutex> lock(S().mutex);
  auto& entry = S().entries.at(token);
  if (entry.cancelled) {
    FinishDownloadLocked(token, JobStatus{JobState::kCancelled, 0, DownloadError::kCancelled});
    SaveQueueLocked();
  } else {
    // Keep the visible progress while parked. Dispatch resets it before a new transfer.
    S().jobs[token].state = JobState::kQueued;
    ++S().revision;
  }
}

void UpdateProgress(const std::string& token, const std::uint64_t received,
                    const std::uint64_t total) {
  bool report = false;
  const int percent = ProgressBucket(received, total);
  {
    std::lock_guard<std::mutex> lock(S().mutex);
    JobStatus& status = S().jobs[token];
    report = status.total != total || percent / 10 != status.bucket / 10;
    const bool changed = status.total != total || percent != status.bucket;
    status.received = received;
    status.total = total;
    status.bucket = percent;
    if (changed) ++S().revision;
  }
  if (report) {
    LogLine("store_download: job " + token + " progress " + std::to_string(percent) +
            "% (" + std::to_string(received) + "/" + std::to_string(total) + " bytes)");
  }
}

void RunJob(const std::string& token, const TransferControl& control) {
  OfferRecord offer;
  DownloadConfig config;
  {
    const std::lock_guard<std::mutex> lock(S().mutex);
    offer = S().entries.at(token).offer;
    config = S().config;
  }

  std::string plan_error;
  const std::optional<StagedInstall> install =
      PlanQueueInstall(config, offer.file_id, offer.title, &plan_error);
  if (!install) {
    SetFailed(token, DownloadError::kStorage, plan_error);
    return;
  }
  if (!EnsureStagingDirectory(*install, &plan_error)) {
    SetFailed(token, DownloadError::kStorage, plan_error);
    return;
  }

  const auto enabled = [] { return Settings()->enabled; };
  for (int attempt = 0;; ++attempt) {
    if (control.interrupt.load() || !enabled()) {
      DiscardStagedFile(*install);
      EndInterruptedTransfer(token);
      return;
    }
    DiscardStagedFile(*install);
    LogLine("store_download: job " + token + " requesting '" + offer.title +
            "' (attempt " + std::to_string(attempt + 1) + ")");
    UpdateProgress(token, 0, 0);
    const TransferOutcome outcome = TransferPackage(
        offer, install->part_path, config.transfer, &control.interrupt, enabled,
        [&token](const std::uint64_t received, const std::uint64_t total) {
          UpdateProgress(token, received, total);
        }, true);
    if (control.interrupt.load() || !enabled()) {
      DiscardStagedFile(*install);
      EndInterruptedTransfer(token);
      return;
    }

    if (outcome.error == DownloadError::kNone) {
      {
        const std::lock_guard lock(S().mutex);
        S().jobs[token].state = JobState::kWaitingToInstall;
        ++S().revision;
      }
      const std::lock_guard mutation_lock(S().mutation_mutex);
      std::filesystem::path final_path;
      std::string commit_error;
      bool interrupted = false;
      bool committed = false;
      std::int64_t receipt_stamp = 0;
      std::unique_lock<std::mutex> io_lock;
      if (config.library_io) io_lock = std::unique_lock(*config.library_io);
      {
        // The intent and rename form one serialized commit boundary for cancellation.
        const std::lock_guard lock(S().mutex);
        interrupted = control.interrupt.load() || !enabled();
        if (!interrupted) {
          committed = CommitStagedInstall(*install, &final_path, &commit_error,
              [&](const auto& target) {
                auto& entry = S().entries.at(token);
                entry.install_target = StoredPackagePath(target, config);
                entry.digest = outcome.digest;
                entry.bytes = outcome.bytes;
                return SaveQueueLocked();
              });
          if (committed) {
            JobStatus status = S().jobs[token];
            status.state = JobState::kInstalled;
            status.bucket = 100;
            status.received = outcome.bytes;
            status.total = outcome.bytes;
            S().installed[token] = final_path;
            receipt_stamp = Timestamp();
            FinishDownloadLocked(token, status, StoredPackagePath(final_path, config),
                                 receipt_stamp);
            SaveQueueLocked();
          }
        }
      }
      if (io_lock.owns_lock()) io_lock.unlock();
      if (interrupted) {
        DiscardStagedFile(*install);
        EndInterruptedTransfer(token);
        return;
      }
      if (!committed) {
        DiscardStagedFile(*install);
        SetFailed(token, DownloadError::kStorage, commit_error);
        return;
      }
      if (config.record_install) config.record_install(final_path);
      // The quoted name is the job's own title ("Artist - Title", the same string the details
      // page's popup draws). It is what makes a boot log say *which* song was installed, and it is
      // what scripts/acceptance/acceptance_store.ps1 reads to know the title the next boot's song list must
      // carry - the receipt stays a transfer history with no name in it, by design.
      LogLine("store_download: job " + token + " installed '" + offer.title + "' " +
                  final_path.string() + " (" + std::to_string(outcome.bytes) + " bytes, title " +
                  std::to_string(outcome.title_id) + ")",
              false);
      if (!config.receipt_path.empty()) {
        Receipt receipt;
        receipt.file_id = offer.file_id;
        receipt.job = token;
        receipt.package_path = StoredPackagePath(final_path, config);
        receipt.bytes = outcome.bytes;
        receipt.pending = true;
        receipt.stamp = receipt_stamp;
        std::string receipt_error;
        if (!AppendReceipt(config.receipt_path, receipt, &receipt_error)) {
          LogLine("store_download: the install succeeded but its receipt could not be written: " +
                      receipt_error,
                  true);
        }
      }
      if (config.refresh) {
        // The host half of OQ6: the new container is scanned and handed to the content manager.
        // The title's own discovery is not started here; until that is proven, the store says a
        // restart is required (plan §3.2/P5).
        config.refresh();
      }
      return;
    }

    DiscardStagedFile(*install);
    if (outcome.error == DownloadError::kCancelled || outcome.error == DownloadError::kDisabled) {
      EndInterruptedTransfer(token);
      return;
    }
    if (IsTransient(outcome.error, outcome.http_status) &&
        attempt < config.retry.max_retries) {
      const int delay = RetryDelayMs(config.retry, attempt, outcome.retry_after_seconds);
      LogLine("store_download: job " + token + " attempt " + std::to_string(attempt + 1) +
                  " failed (" + std::string(DownloadErrorToken(outcome.error)) + "), retrying in " +
                  std::to_string(delay) + " ms",
              false);
      const auto until = std::chrono::steady_clock::now() + std::chrono::milliseconds(delay);
      while (std::chrono::steady_clock::now() < until) {
        if (control.interrupt.load() || !enabled()) {
          EndInterruptedTransfer(token);
          return;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(25));
      }
      continue;
    }
    SetFailed(token, outcome.error, DescribeTransferFailure(outcome));
    return;
  }
}

bool IsReparsePoint(const std::filesystem::path& path, std::error_code& ec) {
  const auto status = std::filesystem::symlink_status(path, ec);
  if (ec || std::filesystem::is_symlink(status)) return true;
#ifdef _WIN32
  const auto attributes = GetFileAttributesW(path.c_str());
  if (attributes == INVALID_FILE_ATTRIBUTES) {
    ec = {static_cast<int>(GetLastError()), std::system_category()};
    return true;
  }
  return (attributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0;
#else
  return false;
#endif
}

bool IsCandidatePath(const std::filesystem::path& path, const DownloadConfig& config) {
  if (!path.is_absolute() || path == path.root_path() || path != path.lexically_normal() ||
      path.filename().empty()) return false;
  if (std::ranges::any_of(path, [](const auto& part) {
        return rb_blitz::fs::IsStoreStagingEntryName(rb_blitz::fs::LibraryRootKey(part));
      })) return false;
  if (std::ranges::any_of(config.deletion_roots, [&](const auto& root) {
        return ContainedBy(root.lexically_normal(), path);
      })) return false;
  if (!std::ranges::any_of(config.deletion_roots, [&](const auto& root) {
        return ContainedBy(path, root.lexically_normal());
      })) return false;
  return std::ranges::none_of(config.protected_roots, [&](const auto& root) {
    if (root.empty()) return false;
    const auto normal = root.lexically_normal();
    return ContainedBy(path, normal) || ContainedBy(normal, path);
  });
}

struct DeletionTarget {
  std::filesystem::path path;
  bool directory;
};

std::optional<DeletionTarget> VerifyDeletionTarget(
    const std::filesystem::path& path, const DownloadConfig& config,
    const fs::DlcFolderSnapshot* original_snapshot) {
  namespace fs = std::filesystem;
  if (!IsCandidatePath(path, config)) return std::nullopt;
  std::error_code ec;
  auto target = path;
#if defined(__APPLE__)
  // Apple can report app containers through the system's /var alias.
  // Keep rejecting symlinks in the library and in the rest of the path.
  if (ContainedBy(path, "/var") && fs::canonical("/var", ec) == "/private/var" && !ec)
    target = "/private" / path.relative_path();
#endif
  for (auto part = target; part != part.root_path(); part = part.parent_path()) {
    if (IsReparsePoint(part, ec)) return std::nullopt;
  }
  const auto resolved = fs::canonical(target, ec);
  if (ec) return std::nullopt;
  bool within_root = false;
  for (const auto& root : config.deletion_roots) {
    if (root.empty()) continue;
    const auto boundary = fs::canonical(root, ec);
    if (ec) continue;
    if (ContainedBy(boundary, resolved)) return std::nullopt;
    within_root |= ContainedBy(resolved, boundary);
  }
  if (!within_root) return std::nullopt;
  for (const auto& root : config.protected_roots) {
    if (root.empty()) continue;
    const auto boundary = fs::weakly_canonical(root, ec);
    if (!ec && (ContainedBy(resolved, boundary) || ContainedBy(boundary, resolved)))
      return std::nullopt;
  }
  const auto status = fs::symlink_status(target, ec);
  if (ec) return std::nullopt;
  if (fs::is_regular_file(status)) {
    if (original_snapshot || !rb_blitz::fs::LooksLikeContentPackage(target)) return std::nullopt;
  } else if (fs::is_directory(status)) {
    if (original_snapshot) {
      const auto current = SnapshotOriginalSongFolder(target);
      if (!current || *current != *original_snapshot) return std::nullopt;
    } else {
      if (!fs::is_directory(target / "songs", ec) || ec) return std::nullopt;
      const fs::recursive_directory_iterator end;
      for (fs::recursive_directory_iterator it(target, ec); !ec && it != end; it.increment(ec)) {
        if (IsReparsePoint(it->path(), ec)) return std::nullopt;
      }
      if (ec) return std::nullopt;
    }
  } else {
    return std::nullopt;
  }
  return DeletionTarget{std::move(target), fs::is_directory(status)};
}

void RunDelete(const std::string& token, const PackageDeleteRequest& request) {
  DownloadConfig config;
  {
    const std::lock_guard<std::mutex> lock(S().mutex);
    config = S().config;
  }
  std::unique_lock<std::mutex> io_lock;
  if (config.library_io) io_lock = std::unique_lock(*config.library_io);
  const auto& path = request.original_folder.empty() ? request.path : request.original_folder;
  const auto target = VerifyDeletionTarget(path, config, request.original_snapshot.get());
  if (!target || !config.verify_package || !config.verify_package(request)) {
    LogLine("store_download: package verification failed (" +
                std::string(target ? "catalog or membership" : "path or folder snapshot") +
                "): " + path.string(), true);
    SetFailed(token, DownloadError::kStorage, std::string(localization::Text("recomp.library.manage.package_unverified")));
    return;
  }
  if (config.prepare_delete) {
    auto reason = config.prepare_delete(request.path);
    if (!reason.empty()) {
      SetFailed(token, DownloadError::kBusy, reason);
      return;
    }
  }
  std::error_code ec;
  const auto removed = target->directory ? std::filesystem::remove_all(target->path, ec)
                                         : std::uintmax_t(std::filesystem::remove(target->path, ec));
  // The package may already have disappeared, and remove_all cannot report
  // how many members were removed on failure. Both require fresh discovery.
  const bool changed = !ec || target->directory;
  std::uint64_t deletion_revision = 0;
  if (changed) {
    {
      const std::lock_guard<std::mutex> lock(S().mutex);
      deletion_revision = S().next_deletion;
      S().pending_deletion_refresh = deletion_revision;
      S().deletion_refresh_required = ec || removed == 0;
      for (auto it = S().installed.begin(); it != S().installed.end();) {
        if (it->second == path) {
          S().jobs.erase(it->first);
          it = S().installed.erase(it);
        } else ++it;
      }
      for (auto& entry : S().history)
        if (PackagePath(entry.installed_path, config) == path) entry.discovery_pending = false;
      SaveQueueLocked();
    }
  }
  if (config.finish_delete) config.finish_delete(request.path, changed);
  if (changed && config.forget_package) config.forget_package(request.path, deletion_revision);
  if (ec || removed == 0) {
    const auto reason = !ec ? std::string(localization::Text("recomp.library.manage.package_missing"))
        : changed ? std::string(localization::Text("recomp.library.manage.package_partial"))
                  : std::string(localization::Text("recomp.library.manage.package_read_only"));
    SetFailed(token, DownloadError::kStorage, reason);
    if (ec) LogLine("store_download: package removal error: " + ec.message(), true);
    return;
  }
  LogLine("store_download: deleted package " + path.string());
  {
    const std::lock_guard<std::mutex> lock(S().mutex);
    S().jobs[token] = JobStatus{JobState::kDeleted};
  }
}

bool QueueCanRunLocked() {
  return S().menu_safe && !S().paused_all && Settings()->enabled;
}

auto NextTransferLocked() {
  if (S().queue.empty() || !QueueCanRunLocked()) return S().queue.end();
  return std::ranges::find_if(S().queue, [](const auto& token) {
    const auto& entry = S().entries.at(token);
    return !entry.paused && !entry.cancelled && !S().active.contains(token);
  });
}

void WorkerLoop() {
  for (;;) {
    std::string token;
    std::optional<PackageDeleteRequest> deletion;
    std::shared_ptr<TransferControl> control;
    {
      std::unique_lock lock(S().mutex);
      const auto can_work = [] {
        return S().stopping || (S().menu_safe && !S().deletions.empty() &&
                                !S().active_deleting) ||
               NextTransferLocked() != S().queue.end();
      };
      while (!can_work()) {
        if (S().queue.empty()) {
          S().wake_workers.wait(lock);
        } else {
          // Store settings can enable queued downloads without a queue notification.
          S().wake_workers.wait_for(lock, std::chrono::milliseconds(250));
        }
      }
      if (S().stopping) return;
      if (S().menu_safe && !S().active_deleting && !S().deletions.empty()) {
        auto operation = S().deletions.extract(S().deletions.begin());
        token = std::move(operation.key());
        deletion = std::move(operation.mapped());
        S().active_deleting = true;
      } else {
        const auto next = NextTransferLocked();
        if (next == S().queue.end()) continue;
        token = *next;
        control = std::make_shared<TransferControl>();
        S().active.emplace(token, control);
      }
      S().jobs[token] = JobStatus{JobState::kDownloading};
      ++S().revision;
    }
    if (deletion) {
      const std::lock_guard mutation_lock(S().mutation_mutex);
      RunDelete(token, *deletion);
    } else {
      RunJob(token, *control);
    }
    {
      const std::lock_guard lock(S().mutex);
      if (deletion) {
        S().active_deleting = false;
      } else {
        S().active.erase(token);
        const auto entry = S().entries.find(token);
        if (entry != S().entries.end() && entry->second.cancelled) {
          FinishDownloadLocked(token, JobStatus{JobState::kCancelled, 0, DownloadError::kCancelled});
          SaveQueueLocked();
        }
      }
    }
    S().wake_workers.notify_all();
  }
}

bool Enqueue(const std::string& token, const bool download_again) {
  {
    const std::lock_guard lock(S().mutex);
    const auto found = S().offers.find(token);
    if (!S().configured || S().stopping || found == S().offers.end()) return false;
    const auto& offer = found->second;
    const auto reject = [&](DownloadError error, std::string detail = {}) {
      PostEventLocked({DownloadEventKind::kRejected, token, QueueTitle(offer), false,
                       error, std::move(detail)});
      return false;
    };
    if (S().entries.contains(token)) return true;
    if (!Settings()->enabled) {
      S().jobs[token] = JobStatus{JobState::kCancelled, 0, DownloadError::kDisabled};
      return reject(DownloadError::kDisabled);
    }
    std::error_code ec;
    if (!download_again && S().installed.contains(token) &&
        std::filesystem::exists(S().installed.at(token), ec)) return true;
    if (S().queue.size() >= kMaxQueuedJobs) return reject(DownloadError::kBusy);
    S().entries.emplace(token, QueueEntry{++S().next_id, offer});
    S().queue.push_back(token);
    std::string error;
    if (!SaveQueueLocked(&error)) {
      S().queue.pop_back();
      S().entries.erase(token);
      return reject(DownloadError::kStorage, error);
    }
    S().jobs[token] = JobStatus{JobState::kQueued};
    ++S().revision;
    PostEventLocked({DownloadEventKind::kAdded, token, QueueTitle(offer)});
  }
  S().wake_workers.notify_all();
  return true;
}

// --- Receipts -------------------------------------------------------------------------------------

std::string SanitizeField(std::string_view text) {
  std::string out(text);
  for (char& c : out) {
    const unsigned char code = static_cast<unsigned char>(c);
    if (code < 0x20 || code == 0x7F) {
      c = '?';
    }
  }
  return out;
}

std::vector<std::string> SplitTabs(const std::string& line) {
  std::vector<std::string> fields;
  std::size_t start = 0;
  for (;;) {
    const std::size_t tab = line.find('\t', start);
    fields.push_back(line.substr(start, tab == std::string::npos ? std::string::npos : tab - start));
    if (tab == std::string::npos) {
      break;
    }
    start = tab + 1;
  }
  return fields;
}

bool ReadQueueLocked() {
  std::error_code ec;
  if (!std::filesystem::exists(S().queue_path, ec)) return !ec;
  if (std::filesystem::file_size(S().queue_path, ec) > 16 * 1024 * 1024 || ec) return false;
  std::ifstream file(S().queue_path, std::ios::binary);
  using nlohmann::json;
  const auto root = json::parse(file, nullptr, false);
  if (!root.is_object()) return false;
  try {
    if (root.value("version", 0) != 1 || !root.at("jobs").is_array() ||
        !root.at("history").is_array() || root.at("jobs").size() > kMaxQueuedJobs) return false;
    S().paused_all = root.value("paused_all", false);
    S().next_id = root.value("next_id", std::uint64_t{});
    std::set<std::uint64_t> ids;
    for (const auto& item : root.at("history")) {
      HistoryEntry entry;
      entry.id = item.at("id").get<std::uint64_t>();
      if (!entry.id || !ids.insert(entry.id).second) return false;
      S().next_id = std::max(S().next_id, entry.id);
      entry.file_id = item.at("file_id").get<std::string>();
      auto& row = entry.row;
      row.id = entry.id;
      row.token = item.at("token").get<std::string>();
      row.title = item.value("title", std::string{});
      row.artist = item.value("artist", std::string{});
      row.stamp = item.value("stamp", std::int64_t{});
      row.status.state = JobStateFromToken(item.value("state", "")).value_or(JobState::kUnknown);
      row.status.error = DownloadErrorFromToken(item.value("error", "")).value_or(DownloadError::kNone);
      row.status.received = item.value("bytes", std::uint64_t{});
      row.status.detail = item.value("detail", std::string{});
      entry.installed_path = item.value("path", std::string{});
      entry.receipt_stamp = item.value("receipt_stamp", std::int64_t{});
      const auto path = PackagePath(entry.installed_path, S().config);
      if (!path.empty()) entry.installed_path = StoredPackagePath(path, S().config);
      const bool installed = !path.empty() && std::filesystem::is_regular_file(path, ec);
      entry.discovery_pending = installed && item.value("pending", false);
      if (installed) {
        S().installed[row.token] = path;
        S().jobs[row.token] = row.status;
      }
      S().history.push_back(std::move(entry));
    }
    for (const auto& item : root.at("jobs")) {
      QueueEntry entry;
      entry.id = item.at("id").get<std::uint64_t>();
      if (!entry.id || !ids.insert(entry.id).second) return false;
      S().next_id = std::max(S().next_id, entry.id);
      auto& offer = entry.offer;
      offer.file_id = item.at("file_id").get<std::string>();
      const auto parsed = ResolveDownloadUrl(item.at("url").get<std::string>());
      if (!parsed.ok || offer.file_id.empty() || offer.file_id.size() > 4096) continue;
      offer.url = parsed.url;
      const auto size = item.value("api_size", std::int64_t{});
      if (size > 0) offer.api_size = size;
      offer.title = item.value("title", std::string{});
      offer.artist = item.value("artist", std::string{});
      offer.song = item.value("song", std::string{});
      entry.paused = item.value("paused", false);
      entry.cancelled = item.value("cancelled", false);
      entry.install_target = item.value("target", std::string{});
      entry.digest = item.value("digest", std::string{});
      entry.bytes = item.value("bytes", std::uint64_t{});
      const auto token = JobTokenForFileId(offer.file_id);
      if (S().entries.contains(token)) continue;
      S().entries.emplace(token, std::move(entry));
      S().queue.push_back(token);
      S().jobs[token] = JobStatus{JobState::kQueued};
    }
  } catch (const json::exception&) {
    return false;
  }
  return S().next_id < std::numeric_limits<std::uint64_t>::max() - 1024;
}

void ImportReceiptsLocked() {
  std::set<std::tuple<std::string, std::string, std::string, std::uint64_t, std::int64_t>> seen;
  for (const auto& receipt : ReadReceipts(S().config.receipt_path)) {
    if (!IsValidJobToken(receipt.job)) continue;
    const auto path = PackagePath(receipt.package_path, S().config);
    if (path.empty()) continue;
    auto stored = StoredPackagePath(path, S().config);
    if (!seen.emplace(receipt.file_id, receipt.job, stored, receipt.bytes, receipt.stamp).second)
      continue;
    std::error_code ec;
    const bool installed = std::filesystem::is_regular_file(path, ec);
    const auto name = path.filename().u8string();
    auto stamp = receipt.stamp;
    // Older builds saved raw system_clock ticks. Native Windows ticks count 100 ns.
    if (stamp > 1'000'000'000'000'000'000LL) stamp /= 1'000'000'000;
    else if (stamp > 10'000'000'000'000'000LL) stamp /= 10'000'000;
    const JobStatus status{JobState::kInstalled, 100, DownloadError::kNone,
                           receipt.bytes, receipt.bytes};
    const auto id = ++S().next_id;
    S().history.push_back({id, receipt.file_id,
        {receipt.job, std::string(name.begin(), name.end()), {}, status, stamp, false, id},
        std::move(stored), installed && receipt.pending, receipt.stamp});
    if (installed) {
      S().installed[receipt.job] = path;
      S().jobs[receipt.job] = status;
    }
  }
  std::ranges::stable_sort(S().history, {}, [](const HistoryEntry& entry) { return entry.row.stamp; });
  TrimHistoryLocked();
}

void RecoverInterruptedLocked() {
  const auto jobs = S().queue;
  for (const auto& token : jobs) {
    auto& entry = S().entries.at(token);
    const auto target = PackagePath(entry.install_target, S().config);
    std::error_code ec;
    if (!target.empty() && entry.digest.size() == util::kSha256HexSize &&
        std::filesystem::file_size(target, ec) == entry.bytes && !ec &&
        util::HashFileHex(target, nullptr, ec) == entry.digest && !ec) {
      const auto stamp = Timestamp();
      S().installed[token] = target;
      const JobStatus status{JobState::kInstalled, 100, DownloadError::kNone,
                             entry.bytes, entry.bytes};
      FinishDownloadLocked(token, status, StoredPackagePath(target, S().config), stamp);
    } else if (entry.cancelled) {
      FinishDownloadLocked(token, JobStatus{JobState::kCancelled, 0, DownloadError::kCancelled});
    } else {
      entry.install_target.clear();
      entry.digest.clear();
      entry.bytes = 0;
    }
  }
}

void CleanStagingLocked() {
  const auto layout = S().config.layout;
  if (layout.destination_root.empty()) return;
  const auto install = PlanQueueInstall(S().config, "queue-staging", {}, nullptr);
  if (!install) return;
  std::error_code ec;
  if (IsReparsePoint(install->staging_dir.parent_path(), ec) ||
      IsReparsePoint(install->staging_dir, ec)) return;
  const std::filesystem::directory_iterator end;
  for (std::filesystem::directory_iterator it(install->staging_dir, ec); !ec && it != end;
       it.increment(ec)) {
    const auto name = it->path().filename().string();
    if (name.size() != 40 || !name.starts_with("rv_") || !name.ends_with(".part") ||
        !std::ranges::all_of(std::string_view(name).substr(3, 32), [](char c) {
          return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f');
        })) continue;
    std::error_code removal;
    if (std::filesystem::is_regular_file(it->symlink_status(removal)) && !removal)
      std::filesystem::remove(it->path(), removal);
  }
}

}  // namespace

// --- Configuration --------------------------------------------------------------------------------

void ConfigureDownloads(DownloadConfig config) {
  DownloadConfig copy = config;
  std::string storage_error;
  {
    const std::lock_guard worker_lock(S().worker_mutex);
    const std::lock_guard lock(S().mutex);
    if (S().configured && !S().stopping) return;
    S().queue.clear();
    S().entries.clear();
    S().history.clear();
    S().installed.clear();
    S().jobs.clear();
    S().events.clear();
    S().next_id = 0;
    S().paused_all = false;
    S().config = std::move(config);
    S().configured = true;
    S().stopping = false;
    S().menu_safe = copy.initially_menu_safe;
    S().can_persist = true;
    S().queue_path.clear();
    if (!copy.receipt_path.empty()) {
      S().queue_path = copy.receipt_path.parent_path() / "download-queue.json";
      S().queue_lock = std::make_unique<fs::FileLock>();
      S().can_persist = S().queue_lock->Acquire(S().queue_path, &storage_error, false);
      if (S().can_persist) {
        std::error_code ec;
        const bool fresh = !std::filesystem::exists(S().queue_path, ec) && !ec;
        S().can_persist = ReadQueueLocked();
        if (S().can_persist) {
          if (fresh) ImportReceiptsLocked();
          RecoverInterruptedLocked();
          CleanStagingLocked();
          SaveQueueLocked(&storage_error);
        } else {
          S().queue.clear();
          S().entries.clear();
          S().history.clear();
          S().installed.clear();
          S().jobs.clear();
          S().paused_all = false;
          storage_error = "the saved download queue could not be read";
        }
      }
    }
    ++S().revision;
    for (auto& worker : S().workers) worker = std::thread(WorkerLoop);
  }
  if (!storage_error.empty()) LogLine("store_download: " + storage_error, true);
  LogLine("store_download: configured to install under '" +
              copy.layout.destination_root.string() + "' (" +
              (copy.layout.structured ? "structured" : "flat") +
              (copy.transfer ? ", transport ready" : ", no transport") + ")",
          false);
}

bool DownloadsConfigured() {
  const std::lock_guard<std::mutex> lock(S().mutex);
  return S().configured;
}

std::optional<std::string> RegisterOffer(const OfferRecord& offer) {
  if (offer.file_id.empty() || offer.url.empty()) {
    return std::nullopt;
  }
  const std::string token = JobTokenForFileId(offer.file_id);
  const std::lock_guard<std::mutex> lock(S().mutex);
  S().offers[token] = offer;
  const std::size_t limit = S().config.max_offers == 0 ? 512 : S().config.max_offers;
  while (S().offers.size() > limit) {
    // Evict the oldest-looking name that no job is using. A job's offer is kept while it is
    // active or queued, so a running download cannot lose its URL to catalogue scrolling.
    auto victim = S().offers.begin();
    while (victim != S().offers.end() &&
           (victim->first == token || S().entries.contains(victim->first))) {
      ++victim;
    }
    if (victim == S().offers.end()) {
      break;
    }
    S().offers.erase(victim);
  }
  return token;
}

static JobStatus VisibleJobStatus(const std::string& token) {
  auto status = S().jobs.at(token);
  const auto found = S().entries.find(token);
  if (found != S().entries.end()) {
    if (found->second.cancelled) {
      status.state = JobState::kCancelled;
      status.error = DownloadError::kCancelled;
    } else if (found->second.paused || !QueueCanRunLocked()) {
      status.state = JobState::kPaused;
    }
  }
  return status;
}

std::optional<JobStatus> QueryJob(const std::string_view token) {
  const std::lock_guard<std::mutex> lock(S().mutex);
  const std::string key(token);
  if (!S().jobs.contains(key)) return std::nullopt;
  return VisibleJobStatus(key);
}

DownloadQueueSnapshot SnapshotDownloads() {
  const std::lock_guard lock(S().mutex);
  DownloadQueueSnapshot snapshot;
  snapshot.paused_all = S().paused_all;
  snapshot.revision = S().revision;
  for (const auto& token : S().queue) {
    const auto& entry = S().entries.at(token);
    if (!entry.cancelled)
      snapshot.jobs.push_back({token, QueueTitle(entry.offer), entry.offer.artist,
                               VisibleJobStatus(token), 0, entry.paused, entry.id});
  }
  for (auto it = S().history.rbegin(); it != S().history.rend() &&
       snapshot.history.size() < kHistoryLimit; ++it)
    snapshot.history.push_back(it->row);
  return snapshot;
}

std::uint64_t DownloadQueueRevision() {
  const std::lock_guard lock(S().mutex);
  return S().revision;
}

std::vector<DownloadEvent> TakeDownloadEvents() {
  const std::lock_guard lock(S().mutex);
  return std::exchange(S().events, {});
}

void SetDownloadMenuSafe(bool safe) {
  const std::lock_guard lock(S().mutex);
  if (safe == S().menu_safe) return;
  S().menu_safe = safe;
  ++S().revision;
  if (!safe) {
    for (const auto& [_, control] : S().active) control->interrupt.store(true);
  }
  S().wake_workers.notify_all();
}

bool DownloadRefreshAvailable() {
  const std::lock_guard lock(S().mutex);
  return S().queue.empty() && HasPendingLocked();
}

std::vector<PendingDownload> PendingDownloads() {
  const std::lock_guard lock(S().mutex);
  std::vector<PendingDownload> pending;
  for (const auto& entry : S().history) {
    if (entry.discovery_pending) {
      auto path = PackagePath(entry.installed_path, S().config);
      if (!path.empty()) pending.push_back({entry.id, std::move(path)});
    }
  }
  return pending;
}

void AcknowledgeDownloads(const std::vector<std::uint64_t>& ids) {
  const std::lock_guard lock(S().mutex);
  std::vector<HistoryEntry*> changed;
  for (auto& entry : S().history) {
    if (entry.discovery_pending && std::ranges::find(ids, entry.id) != ids.end()) {
      entry.discovery_pending = false;
      changed.push_back(&entry);
    }
  }
  if (changed.empty()) return;
  if (!SaveQueueLocked()) {
    for (auto* entry : changed) entry->discovery_pending = true;
  } else {
    TrimHistoryLocked();
    ++S().revision;
  }
}

std::optional<OfferRecord> FindRegisteredOffer(std::string_view token) {
  const std::lock_guard lock(S().mutex);
  const auto found = S().offers.find(std::string(token));
  if (found == S().offers.end()) return std::nullopt;
  return found->second;
}

std::optional<std::string> QueuePackageDelete(PackageDeleteRequest request) {
  if (request.path.empty() || request.identity.empty() || request.members.empty() ||
      request.original_folder.empty() == bool(request.original_snapshot) ||
      std::ranges::any_of(request.members, [](const auto& member) { return member.empty(); }))
    return std::nullopt;
  std::string token;
  {
    const std::lock_guard lock(S().mutex);
    if (!S().configured || S().stopping || !S().config.verify_package ||
        S().deletion_refresh_required || S().active_deleting || !S().deletions.empty() ||
        S().queue.size() >= kMaxQueuedJobs)
      return std::nullopt;
    if (S().next_deletion) S().jobs.erase("package-delete-" + std::to_string(S().next_deletion));
    token = "package-delete-" + std::to_string(++S().next_deletion);
    S().jobs[token] = JobStatus{JobState::kQueued};
    S().deletions.emplace(token, std::move(request));
  }
  S().wake_workers.notify_all();
  return token;
}

std::uint64_t PendingDeletionRefresh() {
  const std::lock_guard lock(S().mutex);
  return S().pending_deletion_refresh;
}

bool DeletionRefreshRequired() {
  const std::lock_guard lock(S().mutex);
  return S().deletion_refresh_required;
}

bool CompleteDeletionRefresh(std::uint64_t revision) {
  const std::lock_guard lock(S().mutex);
  if (!revision || S().pending_deletion_refresh != revision ||
      S().active_deleting || !S().deletions.empty()) return false;
  S().pending_deletion_refresh = 0;
  S().deletion_refresh_required = false;
  return true;
}

bool PackageDeletionInProgress() {
  const std::lock_guard lock(S().mutex);
  return S().active_deleting || !S().deletions.empty();
}

std::optional<fs::DlcFolderSnapshot> SnapshotOriginalSongFolder(const std::filesystem::path& path) {
  namespace host = std::filesystem;
  std::error_code ec;
  if (IsReparsePoint(path, ec) || !host::is_directory(path, ec) || ec) return {};
  fs::DlcFolderSnapshot result;
  const host::recursive_directory_iterator end;
  for (host::recursive_directory_iterator it(path, ec); !ec && it != end; it.increment(ec)) {
    if (IsReparsePoint(it->path(), ec) || result.size() >= 65536) return {};
    const auto status = it->symlink_status(ec);
    if (ec || (!host::is_regular_file(status) && !host::is_directory(status))) return {};
    const auto time = it->last_write_time(ec);
    if (ec) return {};
    const auto size = host::is_regular_file(status) ? it->file_size(ec) : 0;
    if (ec) return {};
    result.push_back({it->path().lexically_relative(path), time, size, status.type()});
  }
  if (ec || result.empty()) return {};
  std::ranges::sort(result, {}, &fs::DlcFolderEntry::name);
  return result;
}

bool CanDeletePackagePath(const std::filesystem::path& path) {
  const std::lock_guard lock(S().mutex);
  return S().configured && S().config.verify_package && IsCandidatePath(path, S().config);
}

bool LibraryLaunchBlocked() {
  const std::lock_guard lock(S().mutex);
  return S().deletion_refresh_required || S().active_deleting || !S().deletions.empty();
}

std::filesystem::path InstalledPath(const std::string_view token) {
  const std::lock_guard<std::mutex> lock(S().mutex);
  const auto found = S().installed.find(std::string(token));
  return found == S().installed.end() ? std::filesystem::path() : found->second;
}

// --- The guest channels ---------------------------------------------------------------------------

bool AnswerDownloadQuery(const std::string_view path, bool* answer) {
  if (answer == nullptr || !path.starts_with(kStorePrefix)) {
    return false;
  }
  if (path == "rbbz-store/library/refresh-needed") {
    *answer = DeletionRefreshRequired();
    return true;
  }
  if (path == "rbbz-store/library/play-blocked") {
    *answer = LibraryLaunchBlocked();
    return true;
  }
  if (path == "rbbz-store/library/ready") {
    std::function<bool()> ready;
    { const std::lock_guard<std::mutex> lock(S().mutex); ready = S().config.library_ready; }
    *answer = !ready || ready();
    return true;
  }
  constexpr std::string_view owned = "rbbz-store/owned/";
  if (path.starts_with(owned)) {
    DownloadConfig config;
    OfferRecord offer;
    std::filesystem::path installed;
    {
      const std::lock_guard<std::mutex> lock(S().mutex);
      const auto token = std::string(path.substr(owned.size()));
      const auto found = S().offers.find(token);
      if (found == S().offers.end()) { *answer = false; return true; }
      offer = found->second;
      config = S().config;
      if (S().installed.contains(token)) installed = S().installed.at(token);
    }
    std::error_code ec;
    *answer = (!installed.empty() && std::filesystem::exists(installed, ec)) ||
        (config.packages && !config.packages(offer.artist, offer.song).empty());
    return true;
  }
  const std::optional<JobQuery> query = ParseJobQuery(path.substr(kStorePrefix.size()));
  if (!query) {
    return false;
  }
  const std::lock_guard<std::mutex> lock(S().mutex);
  const auto found = S().jobs.find(query->token);
  bool value = false;
  if (found != S().jobs.end()) {
    const JobStatus status = VisibleJobStatus(found->first);
    switch (query->kind) {
      case JobQueryKind::kState:
        value = status.state == query->state;
        break;
      case JobQueryKind::kProgressAtLeast:
        value = status.state == JobState::kDownloading && status.total != 0 &&
                status.bucket >= query->bucket;
        break;
      case JobQueryKind::kError:
        // A refused start is `cancelled` with kDisabled, and a user cancel is `cancelled` with
        // kCancelled; both are terminal states the list must be able to name, so the error
        // predicate reads the terminal pair rather than `failed` alone.
        value = (status.state == JobState::kFailed || status.state == JobState::kCancelled) &&
                status.error == query->error;
        break;
    }
  }
  *answer = value;
  return true;
}

static void ChangeQueue(JobCommandKind command, std::string_view token = {},
                        std::uint64_t id = 0) {
  const std::lock_guard lock(S().mutex);
  if (!S().configured || S().stopping) return;
  const bool all = token.empty() && !id;
  const bool cancelled = command == JobCommandKind::kCancel;
  const bool pause = command == JobCommandKind::kPause;
  const bool previous_global = S().paused_all;
  struct Change {
    std::string token;
    bool old_pause;
    bool old_cancel;
  };
  std::vector<Change> changes;
  if (all && !cancelled) {
    if (S().paused_all == pause) return;
    S().paused_all = pause;
  } else {
    for (auto& [key, entry] : S().entries) {
      if (entry.cancelled || (id && id != entry.id) || (!token.empty() && key != token) ||
          (!cancelled && entry.paused == pause))
        continue;
      changes.push_back({key, entry.paused, entry.cancelled});
      if (cancelled) entry.cancelled = true;
      else entry.paused = pause;
    }
    if (changes.empty()) return;
  }

  std::string error;
  if (!SaveQueueLocked(&error)) {
    S().paused_all = previous_global;
    for (const auto& change : changes) {
      auto& entry = S().entries.at(change.token);
      entry.paused = change.old_pause;
      entry.cancelled = change.old_cancel;
    }
    PostEventLocked({DownloadEventKind::kRejected, std::string(token), {}, false,
                     DownloadError::kStorage, error});
    return;
  }

  if (pause && all) {
    for (const auto& [_, control] : S().active) control->interrupt.store(true);
  }
  bool completed = false;
  for (const auto& change : changes) {
    const auto running = S().active.find(change.token);
    if (running != S().active.end()) {
      if (pause || cancelled) running->second->interrupt.store(true);
    } else if (cancelled) {
      FinishDownloadLocked(change.token, JobStatus{JobState::kCancelled, 0, DownloadError::kCancelled});
      completed = true;
    }
  }
  if (completed) SaveQueueLocked();
  ++S().revision;
  S().wake_workers.notify_all();
}

bool HandleDownloadWrite(const std::string_view path) {
  if (!path.starts_with(kStorePrefix)) {
    return false;
  }
  if (path == "rbbz-store/queue/pause-all") {
    ChangeQueue(JobCommandKind::kPause);
    return true;
  }
  if (path == "rbbz-store/queue/resume-all") {
    ChangeQueue(JobCommandKind::kResume);
    return true;
  }
  if (path == "rbbz-store/queue/cancel-all") {
    ChangeQueue(JobCommandKind::kCancel);
    return true;
  }
  constexpr std::string_view queue_prefix = "rbbz-store/queue/";
  if (path.starts_with(queue_prefix)) {
    const auto action = path.substr(queue_prefix.size());
    const auto slash = action.find('/');
    const auto verb = action.substr(0, slash);
    if (slash == action.npos || (verb != "pause" && verb != "resume" && verb != "cancel"))
      return true;
    const auto digits = action.substr(slash + 1);
    std::uint64_t id = 0;
    const auto [end, error] = std::from_chars(digits.data(), digits.data() + digits.size(), id);
    if (error == std::errc{} && end == digits.data() + digits.size() && id) {
      const auto command = verb == "pause" ? JobCommandKind::kPause :
                           verb == "resume" ? JobCommandKind::kResume : JobCommandKind::kCancel;
      ChangeQueue(command, {}, id);
    }
    return true;
  }
  if (path == "rbbz-store/library/dismiss-warning") {
    return true;
  }
  if (path == "rbbz-store/library/refresh") {
    std::function<void()> refresh;
    { const std::lock_guard<std::mutex> lock(S().mutex); refresh = S().config.refresh; }
    if (refresh) {
      refresh();  // scan the host library on the refresh worker
    }
    return true;
  }
  const std::optional<JobCommand> command = ParseJobCommand(path.substr(kStorePrefix.size()));
  if (!command) {
    LogLine("store_download: refusing a malformed write: " + std::string(path.substr(0, 96)),
            true);
    return true;
  }
  switch (command->kind) {
    case JobCommandKind::kDelete: {
      if (FindRegisteredOffer(command->token)) {
        SetFailed(command->token, DownloadError::kStorage,
                  std::string(localization::Text("recomp.library.manage.landscape")));
      } else {
        LogLine("store_download: refusing an offer-only deletion", true);
      }
      return true;
    }
    case JobCommandKind::kStart:
      if (!Enqueue(command->token, false)) {
        LogLine("store_download: start for " + command->token + " was refused", true);
      } else {
        // Accepted writes are logged too: the guest's half of the pipeline is a button in a retail
        // record, and a boot's evidence has to be able to say the press arrived at all (the states,
        // the progress and the install are what the following lines report).
        LogLine("store_download: start accepted for " + command->token, false);
      }
      break;
    case JobCommandKind::kDownloadAgain:
      if (!Enqueue(command->token, true)) {
        LogLine("store_download: download-again for " + command->token + " was refused", true);
      } else {
        LogLine("store_download: download-again accepted for " + command->token, false);
      }
      break;
    case JobCommandKind::kPause:
    case JobCommandKind::kResume:
    case JobCommandKind::kCancel:
      ChangeQueue(command->kind, command->token);
      break;
  }
  return true;
}

// --- Lifecycle ------------------------------------------------------------------------------------

void StopDownloads() {
  const std::lock_guard worker_lock(S().worker_mutex);
  {
    const std::lock_guard<std::mutex> lock(S().mutex);
    S().stopping = true;
    for (const auto& [_, control] : S().active) control->interrupt.store(true);
    S().deletions.clear();
  }
  S().wake_workers.notify_all();
  for (auto& worker : S().workers) if (worker.joinable()) worker.join();
  std::string error;
  {
    const std::lock_guard<std::mutex> lock(S().mutex);
    if (S().queue_lock && S().can_persist) SaveQueueLocked(&error);
    S().queue_lock.reset();
  }
  if (!error.empty()) LogLine("store_download: the download queue could not be saved: " + error, true);
}

void WaitForDownloadsIdle() {
  std::unique_lock lock(S().mutex);
  const auto idle = [] {
    return S().stopping || (S().active.empty() && !S().active_deleting &&
        (!S().menu_safe || S().deletions.empty()) && NextTransferLocked() == S().queue.end());
  };
  while (!idle()) S().wake_workers.wait_for(lock, std::chrono::milliseconds(250));
}

void ResetDownloadsForTesting() {
  StopDownloads();
  const std::lock_guard<std::mutex> lock(S().mutex);
  S().offers.clear();
  S().jobs.clear();
  S().installed.clear();
  S().queue.clear();
  S().entries.clear();
  S().history.clear();
  S().events.clear();
  S().next_id = 0;
  S().paused_all = false;
  S().queue_path.clear();
  S().deletions.clear();
  S().next_deletion = 0;
  S().pending_deletion_refresh = 0;
  S().deletion_refresh_required = false;
  S().configured = false;
  S().config = DownloadConfig{};
}

// --- Receipts -------------------------------------------------------------------------------------

bool AppendReceipt(const std::filesystem::path& path, const Receipt& receipt,
                   std::string* error) {
  if (path.empty()) {
    if (error != nullptr) {
      *error = "no receipt path";
    }
    return false;
  }
  std::error_code ec;
  std::filesystem::create_directories(path.parent_path(), ec);
  if (ec) {
    if (error != nullptr) {
      *error = DescribeFileError(ClassifyFileError(ec), ec.message());
    }
    return false;
  }
  const bool fresh = !std::filesystem::exists(path, ec);
  std::ofstream file(path, std::ios::binary | std::ios::app);
  if (!file) {
    if (error != nullptr) {
      *error = "the receipt file cannot be opened";
    }
    return false;
  }
  if (fresh) {
    file << kReceiptHeader << "\n";
  }
  file << SanitizeField(receipt.file_id) << '\t' << SanitizeField(receipt.job) << '\t'
       << SanitizeField(receipt.package_path) << '\t' << receipt.bytes << '\t'
       << (receipt.pending ? "pending" : "installed") << '\t' << receipt.stamp << "\n";
  file.flush();
  if (!file.good()) {
    if (error != nullptr) {
      *error = "the receipt file could not be written";
    }
    return false;
  }
  return true;
}

std::vector<Receipt> ReadReceipts(const std::filesystem::path& path) {
  std::vector<Receipt> receipts;
  std::ifstream file(path, std::ios::binary);
  if (!file) {
    return receipts;
  }
  std::string line;
  while (std::getline(file, line)) {
    if (line.empty() || line.front() == '#') {
      continue;
    }
    const std::vector<std::string> fields = SplitTabs(line);
    if (fields.size() != 6) {
      continue;
    }
    Receipt receipt;
    receipt.file_id = fields[0];
    receipt.job = fields[1];
    receipt.package_path = fields[2];
    try {
      receipt.bytes = static_cast<std::uint64_t>(std::stoull(fields[3]));
      receipt.pending = fields[4] == "pending";
      receipt.stamp = std::stoll(fields[5]);
    } catch (...) {
      continue;
    }
    receipts.push_back(std::move(receipt));
  }
  return receipts;
}

}  // namespace rb_blitz::store
