// SPDX-License-Identifier: GPL-2.0-only
// rb_blitz - ReXGlue Recompiled Project
//
// See store_download_service.h.

#include "store/store_download_service.h"

#include "localization/catalog.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <deque>
#include <fstream>
#include <map>
#include <mutex>
#include <cstdio>
#include <thread>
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

#include "fs/dlc_layout.h"
#include "store/store_settings.h"

namespace rb_blitz::store {
namespace {

constexpr std::string_view kStorePrefix = "rbbz-store/";
constexpr std::string_view kReceiptHeader = "# rbbz-store downloads v1";
constexpr std::size_t kMaxQueuedJobs = 8;

struct State {
  std::mutex mutex;
  std::mutex worker_mutex;
  DownloadConfig config;
  bool configured = false;
  std::map<std::string, OfferRecord> offers;
  std::map<std::string, JobStatus> jobs;
  std::map<std::string, std::filesystem::path> installed;
  std::deque<std::string> queue;
  std::map<std::string, PackageDeleteRequest> deletions;
  std::uint64_t next_deletion = 0;
  std::uint64_t pending_deletion_refresh = 0;
  std::string active;
  bool active_deleting = false;
  std::atomic<bool> cancel{false};
  bool worker_running = false;
  bool stopping = false;
  std::thread worker;

  // A joinable std::thread would terminate the process at static destruction. A process that
  // exits mid-transfer waits at most the transport's own receive timeout for the worker; the
  // in-game restart path calls StopDownloads() explicitly (dlc::DrainRefreshForRestart).
  ~State() {
    {
      cancel.store(true);
      std::lock_guard<std::mutex> lock(mutex);
      stopping = true;
    }
    if (worker.joinable()) {
      worker.join();
    }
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
    sink(line, warning);
  }
}

void SetFailed(const std::string& token, const DownloadError error, const std::string& detail) {
  {
    const std::lock_guard<std::mutex> lock(S().mutex);
    JobStatus& status = S().jobs[token];
    status.state = JobState::kFailed;
    status.error = error;
    status.bucket = 0;
    status.detail = detail;
  }
  LogLine("store_download: job " + token + " failed (" + std::string(DownloadErrorToken(error)) +
              "): " + detail,
          true);
}

void SetCancelled(const std::string& token, const DownloadError error, const std::string& detail) {
  {
    const std::lock_guard<std::mutex> lock(S().mutex);
    JobStatus& status = S().jobs[token];
    status.state = JobState::kCancelled;
    status.error = error;
    status.bucket = 0;
  }
  LogLine("store_download: job " + token + " cancelled (" +
              std::string(DownloadErrorToken(error)) + "): " + detail,
          false);
}

bool StopRequested() {
  std::lock_guard<std::mutex> lock(S().mutex);
  return S().stopping;
}

void UpdateProgress(const std::string& token, const std::uint64_t received,
                    const std::uint64_t total) {
  bool report = false;
  const int percent = ProgressBucket(received, total);
  {
    std::lock_guard<std::mutex> lock(S().mutex);
    JobStatus& status = S().jobs[token];
    report = status.total != total || percent / 10 != status.bucket / 10;
    status.received = received;
    status.total = total;
    status.bucket = percent;
  }
  if (report) {
    LogLine("store_download: job " + token + " progress " + std::to_string(percent) +
            "% (" + std::to_string(received) + "/" + std::to_string(total) + " bytes)");
  }
}

void RunJob(const std::string& token) {
  OfferRecord offer;
  DownloadConfig config;
  bool found_offer = false;
  {
    const std::lock_guard<std::mutex> lock(S().mutex);
    const auto found = S().offers.find(token);
    if (found != S().offers.end()) {
      offer = found->second;
      found_offer = true;
    }
    config = S().config;
  }
  if (!found_offer) {
    SetFailed(token, DownloadError::kUnknownOffer, "the offer is no longer registered");
    return;
  }

  std::string plan_error;
  const std::optional<StagedInstall> install =
      PlanInstall(config.layout, offer.file_id, offer.title, &plan_error);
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
    if (StopRequested() || S().cancel.load()) {
      DiscardStagedFile(*install);
      SetCancelled(token, DownloadError::kCancelled, "the download was stopped");
      return;
    }
    DiscardStagedFile(*install);
    LogLine("store_download: job " + token + " requesting '" + offer.title +
            "' (attempt " + std::to_string(attempt + 1) + ")");
    UpdateProgress(token, 0, 0);
    const TransferOutcome outcome = TransferPackage(
        offer, install->part_path, config.transfer, &S().cancel, enabled,
        [&token](const std::uint64_t received, const std::uint64_t total) {
          UpdateProgress(token, received, total);
        });

    if (outcome.error == DownloadError::kNone) {
      std::filesystem::path final_path;
      std::string commit_error;
      std::unique_lock<std::mutex> io_lock;
      if (config.library_io) io_lock = std::unique_lock(*config.library_io);
      const bool committed = CommitStagedInstall(*install, &final_path, &commit_error);
      if (io_lock.owns_lock()) io_lock.unlock();
      if (!committed) {
        DiscardStagedFile(*install);
        SetFailed(token, DownloadError::kStorage, commit_error);
        return;
      }
      if (config.record_install) config.record_install(final_path);
      {
        const std::lock_guard<std::mutex> lock(S().mutex);
        JobStatus& status = S().jobs[token];
        status.state = JobState::kInstalled;
        status.bucket = 100;
        status.received = outcome.bytes;
        if (status.total == 0) status.total = outcome.bytes;
        S().installed[token] = final_path;
      }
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
        const std::filesystem::path relative =
            final_path.lexically_relative(config.layout.destination_root);
        receipt.relative_path = relative.generic_string();
        receipt.bytes = outcome.bytes;
        receipt.pending = true;
        receipt.stamp = std::chrono::system_clock::now().time_since_epoch().count();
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
    if (outcome.error == DownloadError::kCancelled) {
      SetCancelled(token, DownloadError::kCancelled, outcome.detail);
      return;
    }
    if (outcome.error == DownloadError::kDisabled) {
      SetCancelled(token, DownloadError::kDisabled, "RhythmVerse was turned off");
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
        if (StopRequested() || S().cancel.load()) {
          SetCancelled(token, DownloadError::kCancelled, "the download was stopped");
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

bool ContainedBy(const std::filesystem::path& path, const std::filesystem::path& root) {
  if (root.empty()) return false;
  const auto relative = path.lexically_relative(root);
  return !relative.empty() && *relative.begin() != "..";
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

std::optional<std::filesystem::file_status> VerifiedDeletionPath(
    const std::filesystem::path& path, const DownloadConfig& config,
    const fs::DlcFolderSnapshot* original_snapshot) {
  namespace fs = std::filesystem;
  if (!IsCandidatePath(path, config)) return std::nullopt;
  std::error_code ec;
  for (auto part = path; part != part.root_path(); part = part.parent_path()) {
    if (IsReparsePoint(part, ec)) return std::nullopt;
  }
  const auto resolved = fs::canonical(path, ec);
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
  const auto status = fs::symlink_status(path, ec);
  if (ec) return std::nullopt;
  if (fs::is_regular_file(status)) {
    if (original_snapshot || !rb_blitz::fs::LooksLikeContentPackage(path)) return std::nullopt;
  } else if (fs::is_directory(status)) {
    if (original_snapshot) {
      const auto current = SnapshotOriginalSongFolder(path);
      if (!current || *current != *original_snapshot) return std::nullopt;
    } else {
      if (!fs::is_directory(path / "songs", ec) || ec) return std::nullopt;
      const fs::recursive_directory_iterator end;
      for (fs::recursive_directory_iterator it(path, ec); !ec && it != end; it.increment(ec)) {
        if (IsReparsePoint(it->path(), ec)) return std::nullopt;
      }
      if (ec) return std::nullopt;
    }
  } else {
    return std::nullopt;
  }
  return status;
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
  const auto status = VerifiedDeletionPath(path, config, request.original_snapshot.get());
  if (!status || !config.verify_package || !config.verify_package(request)) {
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
  const bool directory = std::filesystem::is_directory(*status);
  const auto removed = directory ? std::filesystem::remove_all(path, ec)
                                 : std::uintmax_t(std::filesystem::remove(path, ec));
  // The package may already have disappeared, and remove_all cannot report
  // how many members were removed on failure. Both require fresh discovery.
  const bool changed = !ec || directory;
  if (changed) {
    {
      const std::lock_guard<std::mutex> lock(S().mutex);
      S().pending_deletion_refresh = S().next_deletion;
      for (auto it = S().installed.begin(); it != S().installed.end();) {
        if (it->second == path) {
          S().jobs.erase(it->first);
          it = S().installed.erase(it);
        } else ++it;
      }
    }
    if (config.forget_package) config.forget_package(request.path);
  }
  if (config.finish_delete) config.finish_delete(request.path, changed);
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

void WorkerLoop() {
  for (;;) {
    std::string token;
    std::optional<PackageDeleteRequest> deletion;
    {
      const std::lock_guard<std::mutex> lock(S().mutex);
      if (S().stopping || S().queue.empty()) {
        S().worker_running = false;
        return;
      }
      token = S().queue.front();
      S().queue.pop_front();
      S().active = token;
      auto queued_deletion = S().deletions.extract(token);
      if (queued_deletion) deletion = std::move(queued_deletion.mapped());
      S().active_deleting = deletion.has_value();
      S().cancel.store(false);
      JobStatus& status = S().jobs[token];
      status.state = JobState::kDownloading;
      status.error = DownloadError::kNone;
      status.bucket = 0;
      status.received = 0;
      status.total = 0;
      status.detail.clear();
    }
    if (deletion) RunDelete(token, *deletion);
    else RunJob(token);
    {
      const std::lock_guard<std::mutex> lock(S().mutex);
      if (S().active == token) {
        S().active.clear();
        S().active_deleting = false;
      }
    }
  }
}

// Starts the worker when there is none. Called with no lock held.
void EnsureWorker() {
  {
    const std::lock_guard lock(S().mutex);
    if (S().worker_running) return;
  }
  const std::lock_guard worker_lock(S().worker_mutex);
  {
    const std::lock_guard<std::mutex> lock(S().mutex);
    if (!S().configured || S().worker_running || S().stopping || S().queue.empty()) {
      return;
    }
    S().worker_running = true;
  }
  if (S().worker.joinable()) S().worker.join();
  S().worker = std::thread(WorkerLoop);
}

bool Enqueue(const std::string& token, const bool download_again) {
  {
    const std::lock_guard<std::mutex> lock(S().mutex);
    if (!S().configured || S().stopping || S().offers.find(token) == S().offers.end()) {
      return false;
    }
    JobStatus& status = S().jobs[token];
    if (!Settings()->enabled) {
      // Master Off refuses the start itself (plan §1.6: no new catalogue/art/download request),
      // and records why so the list can show the state instead of a silent no-op.
      status.state = JobState::kCancelled;
      status.error = DownloadError::kDisabled;
      return false;
    }
    if (S().active == token ||
        std::find(S().queue.begin(), S().queue.end(), token) != S().queue.end()) {
      return true;  // start is idempotent
    }
    if (status.state == JobState::kInstalled && !download_again) {
      return true;  // already installed; only "Download Again" re-installs
    }
    if (S().queue.size() + (S().active.empty() ? 0 : 1) >= kMaxQueuedJobs) {
      status.state = JobState::kFailed;
      status.error = DownloadError::kBusy;
      return false;
    }
    status = JobStatus{};
    status.state = JobState::kQueued;
    S().queue.push_back(token);
  }
  EnsureWorker();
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

}  // namespace

// --- Configuration --------------------------------------------------------------------------------

void ConfigureDownloads(DownloadConfig config) {
  DownloadConfig copy = config;
  {
    const std::lock_guard<std::mutex> lock(S().mutex);
    S().config = std::move(config);
    S().configured = true;
  }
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
           (victim->first == token || victim->first == S().active ||
            std::find(S().queue.begin(), S().queue.end(), victim->first) != S().queue.end())) {
      ++victim;
    }
    if (victim == S().offers.end()) {
      break;
    }
    S().offers.erase(victim);
  }
  return token;
}

std::optional<JobStatus> QueryJob(const std::string_view token) {
  const std::lock_guard<std::mutex> lock(S().mutex);
  const auto found = S().jobs.find(std::string(token));
  if (found == S().jobs.end()) {
    return std::nullopt;
  }
  return found->second;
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
        S().pending_deletion_refresh || S().active_deleting || !S().deletions.empty() ||
        S().queue.size() + (S().active.empty() ? 0 : 1) >= kMaxQueuedJobs)
      return std::nullopt;
    if (S().next_deletion) S().jobs.erase("package-delete-" + std::to_string(S().next_deletion));
    token = "package-delete-" + std::to_string(++S().next_deletion);
    S().jobs[token] = JobStatus{JobState::kQueued};
    S().deletions.emplace(token, std::move(request));
    S().queue.push_back(token);
  }
  EnsureWorker();
  return token;
}

std::uint64_t PendingDeletionRefresh() {
  const std::lock_guard lock(S().mutex);
  return S().pending_deletion_refresh;
}

bool CompleteDeletionRefresh(std::uint64_t revision) {
  const std::lock_guard lock(S().mutex);
  if (!revision || S().pending_deletion_refresh != revision ||
      S().active_deleting || !S().deletions.empty()) return false;
  S().pending_deletion_refresh = 0;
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
  return S().pending_deletion_refresh || S().active_deleting || !S().deletions.empty();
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
    *answer = PendingDeletionRefresh() != 0;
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
    const JobStatus& status = found->second;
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

bool HandleDownloadWrite(const std::string_view path) {
  if (!path.starts_with(kStorePrefix)) {
    return false;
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
    case JobCommandKind::kCancel: {
      bool active = false;
      bool removed_queued = false;
      {
        const std::lock_guard<std::mutex> lock(S().mutex);
        if (S().active == command->token) {
          active = true;
        } else {
          const auto queued =
              std::find(S().queue.begin(), S().queue.end(), command->token);
          if (queued != S().queue.end() && !S().deletions.contains(command->token)) {
            S().queue.erase(queued);
            JobStatus& status = S().jobs[command->token];
            status.state = JobState::kCancelled;
            status.error = DownloadError::kCancelled;
            removed_queued = true;
          }
        }
      }
      // Logged outside the lock: LogLine takes it too.
      if (removed_queued) {
        LogLine("store_download: queued job " + command->token + " cancelled", false);
      }
      if (active) {
        S().cancel.store(true);
      }
      break;
    }
  }
  return true;
}

// --- Lifecycle ------------------------------------------------------------------------------------

void StopDownloads() {
  const std::lock_guard worker_lock(S().worker_mutex);
  {
    const std::lock_guard<std::mutex> lock(S().mutex);
    S().stopping = true;
    S().cancel.store(true);
    S().queue.clear();
    S().deletions.clear();
  }
  if (S().worker.joinable()) {
    S().worker.join();
  }
  {
    const std::lock_guard<std::mutex> lock(S().mutex);
    S().stopping = false;
    S().worker_running = false;
    S().active.clear();
    S().active_deleting = false;
  }
}

void WaitForDownloadsIdle() {
  for (;;) {
    bool busy = false;
    {
      const std::lock_guard<std::mutex> lock(S().mutex);
      busy = S().worker_running || !S().queue.empty() || !S().active.empty();
    }
    if (!busy) {
      break;
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(5));
  }
}

void ResetDownloadsForTesting() {
  StopDownloads();
  const std::lock_guard<std::mutex> lock(S().mutex);
  S().offers.clear();
  S().jobs.clear();
  S().installed.clear();
  S().deletions.clear();
  S().next_deletion = 0;
  S().pending_deletion_refresh = 0;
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
       << SanitizeField(receipt.relative_path) << '\t' << receipt.bytes << '\t'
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
    receipt.relative_path = fields[2];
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
