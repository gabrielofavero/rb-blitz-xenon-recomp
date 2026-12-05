// SPDX-License-Identifier: GPL-2.0-only
#include "fs/menu_archive_cache.h"

#include <algorithm>
#include <chrono>
#include <limits>
#include <string_view>

#if !defined(_WIN32) && !defined(RB_BLITZ_IOS)
#include <cerrno>
#include <csignal>
#endif

#include "fs/atomic_file.h"

namespace rb_blitz::fs {
namespace {

namespace disk = std::filesystem;
using Name = std::basic_string_view<disk::path::value_type>;

constexpr auto kRegistration = ".registration";
constexpr auto kLease = ".in-use";
constexpr auto kLeaseFile = ".in-use.lock";

bool IsPlain(const disk::path& path, disk::file_type type) {
  std::error_code ec;
  if (disk::symlink_status(path, ec).type() != type || ec) return false;
#ifdef _WIN32
  const DWORD attributes = GetFileAttributesW(path.c_str());
  return attributes != INVALID_FILE_ATTRIBUTES && !(attributes & FILE_ATTRIBUTE_REPARSE_POINT);
#else
  return true;
#endif
}

bool AcquireLock(FileLock& lock, disk::path path, std::string* error, bool wait) {
  auto file = path;
  file += ".lock";
  std::error_code ec;
  if (disk::symlink_status(file, ec).type() != disk::file_type::not_found &&
      !IsPlain(file, disk::file_type::regular)) {
    if (error) *error = "invalid menu archive lock: " + file.string();
    return false;
  }
  return lock.Acquire(path, error, wait);
}

uint32_t ParseProcessId(Name name) {
  if (name.empty() || name.size() > 10 || name.front() == '0') return 0;
  uint64_t value = 0;
  for (const auto digit : name) {
    if (digit < '0' || digit > '9') return 0;
    value = value * 10 + (digit - '0');
  }
  return value > std::numeric_limits<uint32_t>::max() ? 0 : static_cast<uint32_t>(value);
}

bool LegacyArchiveMayBeInUse(uint32_t pid) {
#if defined(RB_BLITZ_IOS) || defined(RB_BLITZ_XBOX_UWP)
  // Each app container has one running instance, including when the app is reactivated.
  (void)pid;
  return false;
#elif defined(_WIN32)
  const HANDLE process = OpenProcess(SYNCHRONIZE, FALSE, pid);
  if (!process) return GetLastError() != ERROR_INVALID_PARAMETER;
  const bool may_be_running = WaitForSingleObject(process, 0) != WAIT_OBJECT_0;
  CloseHandle(process);
  return may_be_running;
#else
  if (pid > std::numeric_limits<pid_t>::max()) return false;
  return kill(static_cast<pid_t>(pid), 0) == 0 || errno != ESRCH;
#endif
}

void RemoveArchive(const disk::path& directory) {
  if (!IsPlain(directory, disk::file_type::directory)) return;
  std::error_code ec;
  const auto gen = directory / "gen";
  if (IsPlain(gen, disk::file_type::directory)) {
    for (const char* name : {"patch_xbox.hdr", "patch_xbox_0.ark", "settings_xbox_0.ark"}) {
      const auto file = gen / name;
      if (IsPlain(file, disk::file_type::regular)) disk::remove(file, ec);
    }
    disk::remove(gen, ec);
  }
  const auto lease_file = directory / kLeaseFile;
  if (IsPlain(lease_file, disk::file_type::regular)) disk::remove(lease_file, ec);
  disk::remove(directory, ec);
}

void PruneArchives(const disk::path& root) {
  std::error_code ec;
  for (disk::directory_iterator entry(root, ec), end; !ec && entry != end; entry.increment(ec)) {
    const auto directory = entry->path();
    const auto name = directory.filename().native();
    const auto separator = name.find('-');
    const auto pid = ParseProcessId(Name(name).substr(0, separator));
    if (!pid || !IsPlain(directory, disk::file_type::directory)) continue;

    if (separator == Name::npos) {
      if (LegacyArchiveMayBeInUse(pid)) continue;
    } else {
      const auto stamp = Name(name).substr(separator + 1);
      if (stamp.empty() || stamp.size() > 20 ||
          !std::ranges::all_of(stamp, [](auto digit) { return digit >= '0' && digit <= '9'; })) {
        continue;
      }
      FileLock lease;
      if (!AcquireLock(lease, directory / kLease, nullptr, false)) continue;
    }
    // The registration lock still excludes writers after the probe releases the lease.
    RemoveArchive(directory);
  }
}

}  // namespace

MenuArchiveCache::MenuArchiveCache() = default;
MenuArchiveCache::~MenuArchiveCache() = default;

bool MenuArchiveCache::Prepare(const disk::path& cache_root, uint32_t process_id, std::string* error) {
  if (lease_) return true;
  if (cache_root.empty() || !process_id) {
    if (error) *error = "menu archive cache requires a cache path and process ID";
    return false;
  }
  std::error_code ec;
  const auto root = cache_root / "settings-menu";
  disk::create_directories(root, ec);
  if (ec || !IsPlain(root, disk::file_type::directory)) {
    if (error) *error = "cannot prepare menu archive cache: " + root.string();
    return false;
  }

  FileLock registration;
  if (!AcquireLock(registration, root / kRegistration, error, true)) return false;
  PruneArchives(root);

  const auto stamp = static_cast<uint64_t>(std::chrono::steady_clock::now().time_since_epoch().count());
  const auto directory = root / (std::to_string(process_id) + "-" + std::to_string(stamp));
  if (!disk::create_directory(directory, ec)) {
    if (error) *error = "cannot create menu archive session: " + directory.string();
    return false;
  }
  auto lease = std::make_unique<FileLock>();
  if (!AcquireLock(*lease, directory / kLease, error, false)) {
    lease.reset();
    RemoveArchive(directory);
    return false;
  }
  directory_ = directory;
  lease_ = std::move(lease);
  return true;
}

void MenuArchiveCache::Close() {
  if (!lease_) return;
  FileLock registration;
  const auto root = directory_.parent_path();
  const bool can_remove = IsPlain(root, disk::file_type::directory) &&
      AcquireLock(registration, root / kRegistration, nullptr, false);
  lease_.reset();
  if (can_remove) RemoveArchive(directory_);
  directory_.clear();
}

}  // namespace rb_blitz::fs
