// SPDX-License-Identifier: GPL-2.0-only
#pragma once

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <stop_token>
#include <string_view>
#include <vector>

#ifndef _WIN32
#include <sys/stat.h>
#endif

#include "fs/atomic_file.h"

namespace rb_blitz::fs {
namespace native_cache {

namespace disk = std::filesystem;

inline constexpr std::string_view kPressureMarker = ".pressure";

inline bool IsPlain(const disk::path& path, disk::file_type type) {
  std::error_code ec;
  if (disk::symlink_status(path, ec).type() != type || ec) return false;
#ifdef _WIN32
  const DWORD attributes = GetFileAttributesW(path.c_str());
  return attributes != INVALID_FILE_ATTRIBUTES && !(attributes & FILE_ATTRIBUTE_REPARSE_POINT);
#else
  return true;
#endif
}

class Lease {
 public:
  Lease() = default;
  Lease(const Lease&) = delete;
  Lease& operator=(const Lease&) = delete;
  ~Lease() {
#ifdef _WIN32
    if (handle_ != INVALID_HANDLE_VALUE) CloseHandle(handle_);
#else
    if (handle_ >= 0) close(handle_);
#endif
  }

  bool Open(const disk::path& path) {
#ifdef _WIN32
#if defined(RB_BLITZ_XBOX_UWP)
    CREATEFILE2_EXTENDED_PARAMETERS parameters{};
    parameters.dwSize = sizeof(parameters);
    parameters.dwFileFlags = FILE_FLAG_OPEN_REPARSE_POINT;
    handle_ = CreateFile2(path.c_str(), GENERIC_READ | GENERIC_WRITE,
                          FILE_SHARE_READ | FILE_SHARE_WRITE, OPEN_ALWAYS, &parameters);
#else
    handle_ = CreateFileW(path.c_str(), GENERIC_READ | GENERIC_WRITE,
                          FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_ALWAYS,
                          FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
#endif
    BY_HANDLE_FILE_INFORMATION info{};
    return handle_ != INVALID_HANDLE_VALUE && GetFileInformationByHandle(handle_, &info) &&
           !(info.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) &&
           info.nNumberOfLinks == 1;
#else
    handle_ = open(path.c_str(), O_CREAT | O_RDWR | O_CLOEXEC | O_NOFOLLOW, 0600);
    struct stat info {};
    return handle_ >= 0 && fstat(handle_, &info) == 0 && S_ISREG(info.st_mode) && info.st_nlink == 1;
#endif
  }

  bool Lock(bool exclusive) {
#ifdef _WIN32
    OVERLAPPED range{};
    const DWORD mode = LOCKFILE_FAIL_IMMEDIATELY | (exclusive ? LOCKFILE_EXCLUSIVE_LOCK : 0);
    return LockFileEx(handle_, mode, 0, 1, 0, &range);
#else
    return flock(handle_, (exclusive ? LOCK_EX : LOCK_SH) | LOCK_NB) == 0;
#endif
  }

  bool Unlock() {
#ifdef _WIN32
    OVERLAPPED range{};
    return UnlockFileEx(handle_, 0, 1, 0, &range);
#else
    return flock(handle_, LOCK_UN) == 0;
#endif
  }

 private:
#ifdef _WIN32
  HANDLE handle_ = INVALID_HANDLE_VALUE;
#else
  int handle_ = -1;
#endif
};

using NameView = std::basic_string_view<disk::path::value_type>;

inline bool IsHash(NameView name) {
  return name.size() == 24 && std::ranges::all_of(name, [](auto byte) {
    return (byte >= '0' && byte <= '9') || (byte >= 'a' && byte <= 'f');
  });
}

inline bool IsPackageName(const disk::path& path) {
  const auto name = path.filename().native();
  return name.size() == 27 && name[0] == 'n' && name[1] == 's' && name[2] == '_' &&
         IsHash(NameView(name).substr(3));
}

inline bool IsGenerationName(const disk::path& path) {
  const auto name = path.filename().native();
  return IsHash(NameView(name).substr(0, 24)) &&
         (name.size() == 24 || (name.size() == 26 && name[24] == '-' &&
                                name[25] >= '1' && name[25] <= '7'));
}

struct ScanLimit {
  std::stop_token stop;
  std::chrono::steady_clock::time_point deadline =
      std::chrono::steady_clock::now() + std::chrono::seconds(1);
  size_t entries_left = 32000;

  bool Available() const {
    return entries_left != 0 && !stop.stop_requested() && std::chrono::steady_clock::now() < deadline;
  }
};

struct Generation {
  disk::path path;
  disk::file_time_type written;
  uint64_t bytes;
  bool superseded = false;
};

inline bool AllowedManagedEntry(const disk::recursive_directory_iterator& entry,
                                bool is_directory) {
  const auto& path = entry->path();
  const auto name = path.filename();
  const auto parent = path.parent_path();
  switch (entry.depth()) {
    case 0: return is_directory ? name == "songs" : name == "complete";
    case 1: return is_directory || name == "songs.dta";
    case 2: {
      if (is_directory) return name == "gen";
      auto midi = parent.filename();
      auto audio = midi;
      midi += ".mid";
      audio += ".mogg";
      return name == midi || name == audio;
    }
    case 3: {
      auto art = parent.parent_path().filename();
      art += "_keep.png_xbox";
      return !is_directory && parent.filename() == "gen" && name == art;
    }
    default: return false;
  }
}

// The completion marker and the prepared asset layout identify cache-owned files.
// Refuse trees containing extra paths, links or junctions.
inline std::optional<Generation> InspectGeneration(const disk::path& path, ScanLimit& limit) {
  const auto complete = path / "complete";
  if (!IsPlain(complete, disk::file_type::regular)) return {};
  std::error_code ec;
  const auto written = disk::last_write_time(complete, ec);
  if (ec) return {};
  uint64_t bytes = 0;
  disk::recursive_directory_iterator entry(path, ec), end;
  for (; !ec && entry != end && limit.Available(); entry.increment(ec)) {
    --limit.entries_left;
    const bool directory = IsPlain(entry->path(), disk::file_type::directory);
    if (!AllowedManagedEntry(entry, directory)) return {};
    if (!directory) {
      if (!IsPlain(entry->path(), disk::file_type::regular)) return {};
      const uint64_t length = entry->file_size(ec);
      if (ec || length > UINT64_MAX - bytes) return {};
      bytes += length;
    }
  }
  if (ec || entry != end) return {};
  return Generation{path, written, bytes};
}

inline void Prune(const disk::path& cache, uint64_t budget, std::stop_token stop) {
  const auto older_than = disk::file_time_type::clock::now() - std::chrono::days(7);
  ScanLimit limit{stop};
  std::vector<Generation> generations;
  uint64_t used = 0;
  std::error_code ec;
  disk::directory_iterator package(cache, ec), end;
  for (; !ec && package != end && limit.Available(); package.increment(ec)) {
    --limit.entries_left;
    if (!IsPackageName(package->path()) || !IsPlain(package->path(), disk::file_type::directory)) continue;
    const size_t first = generations.size();
    disk::directory_iterator child(package->path(), ec);
    for (; !ec && child != end && limit.Available(); child.increment(ec)) {
      --limit.entries_left;
      if (!IsGenerationName(child->path()) || !IsPlain(child->path(), disk::file_type::directory)) continue;
      const auto item = InspectGeneration(child->path(), limit);
      if (!item) continue;
      if (item->bytes > UINT64_MAX - used) return;
      used += item->bytes;
      generations.push_back(*item);
    }
    if (ec || child != end) return;
    if (generations.size() - first > 1) {
      auto group = std::span(generations).subspan(first);
      const auto newest = std::ranges::max_element(group, {}, &Generation::written)->written;
      for (auto& item : group) item.superseded = item.written < newest;
    }
  }
  if (ec || package != end || !limit.Available()) return;

  const uint64_t target = budget - budget / 4;
  std::ranges::sort(generations, [](const Generation& lhs, const Generation& rhs) {
    return lhs.superseded != rhs.superseded ? lhs.superseded : lhs.written < rhs.written;
  });
  size_t pruned = 0;
  for (const auto& item : generations) {
    if (used <= target || pruned == 128 || !limit.Available()) break;
    if (!item.superseded && item.written >= older_than) continue;
    if (!IsPlain(item.path, disk::file_type::directory) ||
        disk::canonical(item.path, ec) != item.path || ec) {
      continue;
    }
    disk::remove_all(item.path, ec);
    if (!ec) {
      used -= item.bytes;
      ++pruned;
    }
  }
  if (used <= target) disk::remove(cache / kPressureMarker, ec);
}

}  // namespace native_cache

inline void MarkNativeSongCachePressure(const std::filesystem::path& cache) {
  std::error_code ec;
  std::filesystem::create_directory(cache / native_cache::kPressureMarker, ec);
}

// Every mount and preparation of this private cache must hold a shared lease.
// The registration gate makes releasing an exclusive prune lease and acquiring
// the first shared lease one operation relative to other processes.
inline bool EnsureNativeSongCacheSession(const std::filesystem::path& cache, uint64_t budget,
                                         bool prune_at_startup, std::stop_token stop = {}) {
  namespace disk = std::filesystem;
  using namespace native_cache;
  struct Sessions {
    std::mutex mutex;
    std::map<disk::path, std::unique_ptr<Lease>> leases;
  };
  // The OS closes these shared leases after the process's last guest access,
  // including during application teardown.
  static auto* const sessions = new Sessions;
  std::lock_guard guard(sessions->mutex);
  if (sessions->leases.contains(cache)) return true;
  if (cache.empty() || stop.stop_requested()) return false;

  std::error_code ec;
  disk::create_directories(cache, ec);
  if (ec || !IsPlain(cache, disk::file_type::directory)) return false;
#if defined(RB_BLITZ_XBOX_UWP)
  // The app's LocalCache path is absolute. Store builds can open this
  // directory but cannot necessarily resolve its final volume name.
  if (!cache.is_absolute()) return false;
  const auto root = cache.lexically_normal();
#else
  const auto root = disk::canonical(cache, ec);
  if (ec) return false;
#endif

  auto lease = std::make_unique<Lease>();
  FileLock registration;
  if (!registration.Acquire(root / ".registration", nullptr) ||
      !lease->Open(root / ".mount-leases")) {
    return false;
  }
  if (prune_at_startup && IsPlain(root / kPressureMarker, disk::file_type::directory) &&
      lease->Lock(true)) {
    Prune(root, budget, stop);
    if (!lease->Unlock()) return false;
  }
  if (!lease->Lock(false)) return false;
  sessions->leases.emplace(cache, std::move(lease));
  return true;
}

}  // namespace rb_blitz::fs
