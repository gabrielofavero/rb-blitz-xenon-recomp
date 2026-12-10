// SPDX-License-Identifier: GPL-2.0-only
// rb_blitz - ReXGlue Recompiled Project
//
// P5 of the RhythmVerse store plan (§5/P5): the download job service behind the guest bridge.
//
// Three properties shape it:
//
//   * **The guest sends a token, nothing else.** The catalogue registers an eligible offer
//     (`RegisterOffer`), the host keeps its validated URL and size, and the DTA can only ask for
//     a job token that was handed to it. No URL, no destination and no file name ever travels
//     from the guest.
//   * Transfers overlap while installs and package deletion use one mutation lane.
//     Queue order and pause states survive shutdown in the profile's store data.
//   * **A receipt is history, never ownership.** A successful install appends one line to
//     `downloads.tsv` and starts the host refresh; the "Downloaded" state itself stays the loaded
//     library's (`store_download` §3.2, P3's index), so deleting a package cannot leave the store
//     claiming it is installed.
//
// SDK-free: the transfer is the injected `TransferFn` (WinHTTP in the game, a fake in the tests)
// and the refresh is the injected callback (`rb_blitz::dlc::RefreshAfterStoreInstall` in the
// game), so `tests/store_download_tests.cpp` runs the whole service against a temporary folder.

#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "store/store_download.h"
#include "store/store_install.h"
#include "fs/dlc_folder_snapshot.h"

namespace rb_blitz::store {

struct PackageDeleteRequest {
  std::filesystem::path path;
  std::string identity;
  std::vector<std::string> members;
  std::filesystem::path original_folder;
  std::shared_ptr<const fs::DlcFolderSnapshot> original_snapshot;
};

struct DownloadConfig {
  InstallLayout layout;
  // When installs can switch roots, the first entry anchors legacy relative paths.
  std::vector<std::filesystem::path> install_roots;
  // `<user_data_root>/store/downloads.tsv`; empty disables receipts.
  std::filesystem::path receipt_path;
  TransferFn transfer;
  // Runs on the worker after a successful install (the host library refresh). May be empty.
  std::function<void()> refresh;
  RetryPolicy retry;
  std::size_t max_offers = 512;
  // The boot's log sink; the service itself stays free of the SDK so the tests can link it.
  std::function<void(std::string_view line, bool warning)> log;
  // Resolve exact artist/title matches to enumerated DLC packages, never guest-supplied paths.
  std::function<std::vector<std::filesystem::path>(std::string_view, std::string_view)> packages;
  std::function<void(const std::filesystem::path&, std::uint64_t)> forget_package;
  std::function<bool()> library_ready;
  std::function<void(const std::filesystem::path&)> record_install;
  std::vector<std::filesystem::path> deletion_roots;
  std::vector<std::filesystem::path> protected_roots;
  std::mutex* library_io = nullptr;
  std::function<bool(const PackageDeleteRequest&)> verify_package;
  // Returns a reason when the package has an active mount or open stream.
  std::function<std::string(const std::filesystem::path&)> prepare_delete;
  std::function<void(const std::filesystem::path&, bool)> finish_delete;
  // The title enables work only after observing a safe menu. Standalone callers default to safe.
  bool initially_menu_safe = true;
};

// Called once at boot (src/hooks/dlc.cpp Configure) on a host thread.
void ConfigureDownloads(DownloadConfig config);
bool DownloadsConfigured();

// The catalogue's half of the contract (P3): an eligible offer becomes a token the store's list
// record can carry. Re-registering the same file id replaces the record (a URL revision) and
// returns the same token; the oldest offer is evicted once `max_offers` is reached.
std::optional<std::string> RegisterOffer(const OfferRecord& offer);
std::optional<OfferRecord> FindRegisteredOffer(std::string_view token);

struct JobStatus {
  JobState state = JobState::kUnknown;
  int bucket = 0;
  DownloadError error = DownloadError::kNone;
  std::uint64_t received = 0;
  std::uint64_t total = 0;
  std::string detail;
};

std::optional<JobStatus> QueryJob(std::string_view token);

struct DownloadQueueRow {
  std::string token;
  std::string title;
  std::string artist;
  JobStatus status;
  std::int64_t stamp = 0;  // Unix seconds
  bool manually_paused = false;
  std::uint64_t id = 0;  // Queue entry identity, distinct from the reusable offer token.
};

struct DownloadQueueSnapshot {
  std::vector<DownloadQueueRow> jobs;
  std::vector<DownloadQueueRow> history;
  bool paused_all = false;
  std::uint64_t revision = 0;
};

enum class DownloadEventKind { kAdded, kInstalled, kFailed, kDrained, kRejected };

struct DownloadEvent {
  DownloadEventKind kind;
  std::string token;
  std::string title;
  bool queue_drained = false;
  DownloadError error = DownloadError::kNone;
  std::string detail;
};

struct PendingDownload {
  std::uint64_t id;
  std::filesystem::path path;
};

DownloadQueueSnapshot SnapshotDownloads();
std::uint64_t DownloadQueueRevision();
std::vector<DownloadEvent> TakeDownloadEvents();
void SetDownloadMenuSafe(bool safe);
bool DownloadRefreshAvailable();
std::vector<PendingDownload> PendingDownloads();
void AcknowledgeDownloads(const std::vector<std::uint64_t>& ids);
// Only a host-resolved and confirmed package can enter this queue.
std::optional<std::string> QueuePackageDelete(PackageDeleteRequest request);
// Fast lexical check for action availability. The worker independently checks
// filesystem containment, package type, identity and complete membership.
bool CanDeletePackagePath(const std::filesystem::path& path);
std::optional<fs::DlcFolderSnapshot> SnapshotOriginalSongFolder(const std::filesystem::path& path);
// Every removal invalidates discovery. Only a missing or partial removal requires
// discovery before the player can continue using the library.
std::uint64_t PendingDeletionRefresh();
bool DeletionRefreshRequired();
bool CompleteDeletionRefresh(std::uint64_t revision);
bool PackageDeletionInProgress();
bool LibraryLaunchBlocked();
// The installed host path once a job has committed (empty otherwise).
std::filesystem::path InstalledPath(std::string_view token);

// The guest's two channels. Both return false for a path outside `rbbz-store/`, so the hook can
// forward it; a path inside the namespace is always consumed.
bool AnswerDownloadQuery(std::string_view path, bool* answer);
bool HandleDownloadWrite(std::string_view path);

// Stops and joins workers, preserving outstanding downloads for the next startup.
void StopDownloads();
// Waits until no job is queued or running (tests, restart). Never call from a guest thread.
void WaitForDownloadsIdle();
// Drops every offer, job and the configuration (tests).
void ResetDownloadsForTesting();

// --- Receipts -------------------------------------------------------------------------------------

// One transfer record. `pending` means the verified package is on disk but the running title has
// not been told about it yet (restart required until guest discovery is proven).
struct Receipt {
  std::string file_id;
  std::string job;
  std::string package_path;  // '/'-separated, legacy entries are relative to the DLC root
  std::uint64_t bytes = 0;
  bool pending = true;
  std::int64_t stamp = 0;  // host clock ticks; ordering only
};

bool AppendReceipt(const std::filesystem::path& path, const Receipt& receipt, std::string* error);
std::vector<Receipt> ReadReceipts(const std::filesystem::path& path);

}  // namespace rb_blitz::store
