// SPDX-License-Identifier: GPL-2.0-only
// rb_blitz - ReXGlue Recompiled Project
//
// See src/hooks/menu_filter.h for what this does and what it owes the title's
// content checksum. The edit itself and its evidence are in
// src/ui/menu_options.{h,cpp} and docs/engine/main-menu.md (part 1, the option list).

#include "hooks/menu_filter.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <shared_mutex>
#include <set>
#include <string>
#include <vector>

#include "settings/runtime_settings.h"
#include <rex/ppc/hook.h>
#include <rex/logging/log_category.h>
#include <rex/memory/endian.h>
#include <rex/memory/mapped_ptr.h>
#include <rex/types.h>

#include "hooks/content_progress.h"
#include "hooks/shell_music.h"
#include "platform/runtime_symbol.h"
#include "platform/guest_memory.h"
#include <rex/platform/thread.h>
#include "settings/menu_compat.h"
#include "settings/boot.h"
#include "store/store_settings.h"
#include "ui/menu_options.h"

#if defined(_WIN32)
#include <windows.h>
#endif
#if defined(_WIN32) && !defined(RB_BLITZ_XBOX_UWP)
#include <condition_variable>
#include <cstdlib>
#include <optional>
#include <span>
#include <system_error>
#include <thread>

#include <rex/filesystem/file.h>
#include <rex/filesystem/file_stat.h>
#include <rex/filesystem/file_system.h>
#include <rex/kernel/title_runtime.h>
#include <rex/kernel/object/file_object.h>
#include <rex/kernel/object/object_table.h>
#include "fs/menu_archive_read_ahead.h"
#include "input/native_menu.h"
#endif

// Defined by src/enhancements.cpp, which owns the `[enhancements]` table.
// Define named symbols the same way, so the cvar declarations live next to their table.








namespace {

// The row list and the toggles, read once at boot: they are restart-scoped, and
// reading them on a guest thread would be a lock nobody needs. A guest read
// that arrives before the boot hook has run finds the faithful defaults.
struct Settings {
  bool hide_rows = true;
  std::vector<std::string> rows;
  bool skip_offline_prompts = false;
  bool tap_refresh_row = false;
  // The refresh entry's own switch (`general.refresh_music_library`): with it off, the row that
  // performs the refresh is hidden even while R7 owns it.
  bool refresh_row_on = false;
  bool relabel_refresh_row = false;

  bool Any() const {
    return hide_rows || skip_offline_prompts || tap_refresh_row ||
           relabel_refresh_row;
  }
};

Settings g_settings;
bool g_configured = false;
std::shared_mutex g_runtime_visibility_mutex;
rb_blitz::menu_filter::RuntimeVisibility g_runtime_visibility;
std::atomic<bool> g_runtime_menu_refresh_ready{false};
std::atomic<bool> g_runtime_pause_menu_refresh_ready{false};
std::atomic<bool> g_runtime_currency_visible{false};
std::atomic<unsigned> g_runtime_menu_query_logs{0};

bool Visible(const rb_blitz::menu_filter::RuntimeVisibility& state, std::string_view row) {
  // Keep Play and the route back to settings available. Exit Game may be hidden on mobile.
  if (row == "splash_start" || row == "splash_options") return true;
  if (row == "splash_exit") return state.exit_game;
  if (row == "pause_achievements") return state.pause_achievements;
  if (row == "pause_exit_game") return state.pause_exit_game;
  if (row == "pause_quick_restart") return state.quick_restart;
  if (row == "splash_dlc" && !state.refresh_songs) return false;
  if (row == "splash_play_current" &&
      (!state.play_current_song || !rb_blitz::shell_music::HasPool())) return false;
  if (row == "splash_dlc_store" && !state.download_content) return false;
  if (row == "rbbz_rhythmverse" && !rb_blitz::store::Settings()->enabled) return false;
  return std::find(state.hidden_rows.begin(), state.hidden_rows.end(), row) ==
         state.hidden_rows.end();
}

// A candidate file the last read cut short: where its bytes are in guest memory, how
// many contiguous bytes followed them, and the archive offset they came from. The next
// read either continues it (and the edit runs on the whole file) or clears it. Per thread:
// a file is read by one thread, and a shared slot would be a race the read hook has no
// lock for.
//
// `head` is a host copy of the bytes read so far. It exists because the two halves of a
// file that spans reads are usually **not** adjacent in guest memory (measured
// 2026-10-10: the locale's second block landed in a buffer 192 KiB from the end of the
// first), so the file is assembled here rather than by the guest.
struct Pending {
  uint8_t* buffer = nullptr;   // the guest buffer the previous read filled
  size_t file_offset = 0;      // where in that buffer the candidate file starts
  size_t length = 0;           // how many contiguous bytes the run holds so far
  uint64_t offset = 0;         // the archive byte offset `buffer` was read from
  std::vector<uint8_t> head;   // the candidate's bytes, `file_offset` to `length`
};
thread_local Pending g_pending;

// Keep boot I/O timing bounded. The guest can read many archive blocks before
// its first frame, and this hook also runs later during gameplay. A short
// per-thread window separates time inside the runtime read from time spent
// scanning the completed buffer for DTB edits without logging every read.
using ReadClock = std::chrono::steady_clock;
ReadClock::time_point g_boot_read_timing_start;
std::atomic<unsigned> g_boot_read_timing_reports{0};
struct ReadTimingWindow {
  ReadClock::time_point last_report;
  uint64_t plain_calls = 0;
  uint64_t scatter_calls = 0;
  uint64_t completed_bytes = 0;
  uint64_t original_us = 0;
  uint64_t max_original_us = 0;
  uint64_t scan_us = 0;
  uint64_t max_scan_us = 0;
};
thread_local ReadTimingWindow g_read_timing;

void ObserveBootRead(bool scatter, uint32_t completed_bytes,
                     ReadClock::time_point started, ReadClock::time_point read_done,
                     ReadClock::time_point scan_started, ReadClock::time_point scan_done) {
  if (!g_configured || started - g_boot_read_timing_start > std::chrono::seconds(90)) return;
  ReadTimingWindow& window = g_read_timing;
  if (window.last_report == ReadClock::time_point{}) window.last_report = started;
  const auto original_us = static_cast<uint64_t>(
      std::chrono::duration_cast<std::chrono::microseconds>(read_done - started).count());
  const auto scan_us = static_cast<uint64_t>(
      std::chrono::duration_cast<std::chrono::microseconds>(scan_done - scan_started).count());
  ++(scatter ? window.scatter_calls : window.plain_calls);
  window.completed_bytes += completed_bytes;
  window.original_us += original_us;
  window.max_original_us = std::max(window.max_original_us, original_us);
  window.scan_us += scan_us;
  window.max_scan_us = std::max(window.max_scan_us, scan_us);
  if (scan_done - window.last_report < std::chrono::seconds(10)) return;
  if (g_boot_read_timing_reports.fetch_add(1, std::memory_order_relaxed) < 16) {
    REXLOG_INFO("boot_io: interval_ms={} thread={} plain_reads={} scatter_reads={} "
                "completed_bytes={} runtime_read_ms={:.1f} max_runtime_read_ms={:.1f} "
                "post_read_scan_ms={:.1f} max_post_read_scan_ms={:.1f}",
                std::chrono::duration_cast<std::chrono::milliseconds>(scan_done - window.last_report).count(),
                rex::platform::GetCallerThreadID(), window.plain_calls, window.scatter_calls,
                window.completed_bytes, window.original_us / 1000.0,
                window.max_original_us / 1000.0, window.scan_us / 1000.0,
                window.max_scan_us / 1000.0);
  }
  window = ReadTimingWindow{};
  window.last_report = scan_done;
}

// The title's content database lives in the loaded image as {const char* name;
// u8 sha1[20]} rows, and a patched file's digest has to be corrected there. The
// window is the image's own extent (the boot log prints image=82000000-82A40000
// and code=82190000-827F6ED4), which brackets the database the title ships.
constexpr uint32_t kImageBase = 0x82000000;
constexpr uint32_t kImageSize = 0x00A40000;

bool ReadableHost(const void* address) {
#if defined(_WIN32)
  MEMORY_BASIC_INFORMATION info{};
  if (VirtualQuery(address, &info, sizeof(info)) == 0 || info.State != MEM_COMMIT) {
    return false;
  }
  switch (info.Protect & 0xFF) {
    case PAGE_READONLY:
    case PAGE_READWRITE:
    case PAGE_EXECUTE_READ:
    case PAGE_EXECUTE_READWRITE:
    case PAGE_WRITECOPY:
    case PAGE_EXECUTE_WRITECOPY:
      return true;
    default:
      return false;
  }
#else
  return rb_blitz::platform::GuestRangeReadable(address, 1);
#endif
}

std::string HexDigest(const uint8_t digest[20]) {
  static const char* kDigits = "0123456789abcdef";
  std::string text(40, '0');
  for (size_t i = 0; i < 20; ++i) {
    text[i * 2] = kDigits[digest[i] >> 4];
    text[i * 2 + 1] = kDigits[digest[i] & 0xF];
  }
  return text;
}

std::string Joined(const std::vector<std::string>& names) {
  std::string text;
  for (const std::string& name : names) {
    if (!text.empty()) {
      text += ", ";
    }
    text += name;
  }
  return text;
}

template <typename Visit>
void VisitReadableChecksumRegions(uint8_t* base, Visit visit) {
  uint8_t* const first = base + kImageBase;
  uint8_t* const limit = first + kImageSize;
  for (uint8_t* at = first; at + 20 <= limit;) {
#if defined(_WIN32)
    MEMORY_BASIC_INFORMATION info{};
    if (VirtualQuery(at, &info, sizeof(info)) == 0) {
      break;
    }
    uint8_t* region_end = static_cast<uint8_t*>(info.BaseAddress) + info.RegionSize;
#else
    size_t available = 0;
    rex::memory::PageAccess access = rex::memory::PageAccess::kNoAccess;
    if (!rex::memory::QueryProtect(at, available, access)) {
      const size_t page = rex::memory::GetPageSize();
      at += std::min(size_t(limit - at), page - reinterpret_cast<uintptr_t>(at) % page);
      continue;
    }
    uint8_t* region_end = at + std::min(size_t(limit - at), available);
#endif
    if (region_end > limit) {
      region_end = limit;
    }
    if (region_end <= at) {
      break;
    }
    if (region_end - at >= 20 && ReadableHost(at)) {
      visit(at, region_end - 20);
    }
    at = region_end;
  }
}

void WriteChecksum(uint8_t* base, uint8_t* at, const uint8_t after[20]) {
  std::memcpy(at, after, 20);
  REXLOG_INFO("menu_filter:   content checksum row at guest {:#010X} now holds the patched digest",
              static_cast<uint32_t>(at - base));
}

// Zero means the file is not in the database, which is common for provider files.
uint32_t RetargetChecksumRow(uint8_t* base, const uint8_t before[20], const uint8_t after[20],
                             const std::function<void()>& pump_startup_window = {}) {
  if (std::memcmp(before, after, 20) == 0) return 0;
  uint32_t rewritten = 0;
  VisitReadableChecksumRegions(base, [&](uint8_t* start, uint8_t* last) {
    for (uint8_t* at = start; at <= last; ++at) {
      if (pump_startup_window && ((at - base) & (256 * 1024 - 1)) == 0) pump_startup_window();
      if (std::memcmp(at, before, 20) != 0) continue;
      WriteChecksum(base, at, after);
      ++rewritten;
    }
  });
  return rewritten;
}

// A guest read that carries a .dtb which is not one of the files these edits are
// for, or one whose edit cannot balance. Both look like "the toggle did nothing"
// unless the reason is written down - but the title reads a few hundred .dtb
// files, so each distinct reason is written once rather than once per file. The
// reasons come from a fixed set in menu_options.cpp, so this stays bounded.
void LogRejectionOnce(const char* edit, const std::string& reason) {
  static std::mutex mutex;
  static std::set<std::string> logged;
  std::lock_guard<std::mutex> lock(mutex);
  if (logged.insert(std::string(edit) + ": " + reason).second) {
    REXLOG_INFO("menu_filter: {} left a .dtb read alone: {}", edit, reason);
  }
}

// The title's content database holds a digest per file and refuses one that does
// not match it, so a patched file's row has to be given the patched digest. The
// payload's own files are not in the database at all: the mod's reads come through
// the overlay device the database does not describe, and then there is no row to
// correct.
void RetargetIfNeeded(uint8_t* base, size_t file_size, const uint8_t before[20],
                      const uint8_t after[20]) {
  const uint32_t rows = RetargetChecksumRow(base, before, after);
  REXLOG_INFO("menu_filter: {} bytes, digest {} -> {}", file_size, HexDigest(before),
              HexDigest(after));
  if (rows == 0) {
    REXLOG_INFO("menu_filter:   the title's content database does not carry this file, so no row "
                "had to be corrected");
  }
}

// Patch whatever this buffer carries that these edits are for. True when the bytes
// were rewritten - a candidate that is one file but not the other must not stop the
// scan, because a single read block can carry both.
struct ChecksumEdit {
  size_t size;
  std::array<uint8_t, 20> before, after;
};

void CommitChecksums(uint8_t* base, const std::vector<ChecksumEdit>& edits) {
  for (const auto& edit : edits)
    RetargetIfNeeded(base, edit.size, edit.before.data(), edit.after.data());
}

bool PatchFile(uint8_t* base, uint8_t* file, size_t available,
               std::vector<ChecksumEdit>& edits) {
  const auto defer = [&](size_t size, const uint8_t* before, const uint8_t* after) {
    ChecksumEdit edit{size};
    std::copy_n(before, 20, edit.before.begin());
    std::copy_n(after, 20, edit.after.begin());
    edits.push_back(edit);
  };
  bool patched = false;

  if (g_settings.hide_rows) {
    const rb_blitz::menu_options::Outcome outcome =
        rb_blitz::menu_options::HideRows(file, available, g_settings.rows);
    if (outcome.applied) {
      REXLOG_INFO("menu_filter: hid {} row(s) from the main menu's option list ({} bytes moved "
                  "into the list's #ifdef macro name): {}",
                  outcome.removed.size(), outcome.freed, Joined(outcome.removed));
      defer(outcome.file_size, outcome.digest_before, outcome.digest_after);
      patched = true;
    } else {
      LogRejectionOnce("hide rows", outcome.reason);
    }
  }

  if (g_settings.skip_offline_prompts) {
    // The panel a start goes through: without Rock Central its connect process
    // fails, and the title asks the player twice before it shows the menu.
    const rb_blitz::menu_options::Skipped skipped =
        rb_blitz::menu_options::SkipOfflinePrompts(file, available);
    if (skipped.applied) {
      REXLOG_INFO("menu_filter: the offline prompts are skipped ({} bytes of unused state "
                  "constants paid for {} bytes of transitions{}): a start goes straight to the "
                  "menu in offline mode",
                  skipped.removed, skipped.added,
                  skipped.padding == 0 ? "" : ", with the leftover parked in a skipped block");
      defer(skipped.file_size, skipped.digest_before, skipped.digest_after);
      patched = true;
    } else {
      LogRejectionOnce("skip offline prompts", skipped.reason);
    }
  }

  if (g_settings.tap_refresh_row) {
    // R7: give the downloadable-content row the native discovery route. This is
    // the byte-budgeted twin of the payload's own body (src/settings/menu_payload.cpp): it owns
    // the retail record, while the record the overlay prefers carries the body already.
    const rb_blitz::menu_options::Tapped tapped =
        rb_blitz::menu_options::TapNativeDiscovery(file, available);
    if (tapped.applied) {
      REXLOG_INFO("menu_filter: the downloadable-content row now enters native song discovery "
                  "({} padding bytes)", tapped.padding);
      defer(tapped.file_size, tapped.digest_before, tapped.digest_after);
      patched = true;
    } else {
      LogRejectionOnce("tap refresh row", tapped.reason);
    }
  }

  if (g_settings.relabel_refresh_row) {
    // The row the refresh job was given draws its label from the locale key it is filed
    // under (`splash_dlc` -> "Download Content"); with R7 on the key names a refresh, so
    // the label says so. The locale file is 76 KB and arrives in two archive blocks; the
    // read that completes it is the one this edit runs on.
    const rb_blitz::menu_options::Renamed renamed = rb_blitz::menu_options::RenameLabel(
        file, available, rb_blitz::menu_options::kDlcRowKey,
        rb_blitz::menu_options::kDlcRowLabel, rb_blitz::menu_options::kDlcRowRefreshLabel);
    if (renamed.applied) {
      REXLOG_INFO("menu_filter: relabelled the downloadable-content row \"{}\" to \"{}\" ({} "
                  "bytes taken from an unused macro name)",
                  renamed.from, renamed.to, renamed.borrowed);
      defer(renamed.file_size, renamed.digest_before, renamed.digest_after);
      patched = true;
    } else {
      LogRejectionOnce("relabel the refresh row", renamed.reason);
    }
  }

  return patched;
}

// The second half of a file that spans two reads has arrived: assemble the whole file in a
// host buffer, let the edits run on it, and put the result back where the guest will still
// read it - the block this read carries, and nowhere else.
//
// Why the bytes are joined here and not by the guest: the two blocks are usually NOT
// adjacent in guest memory. Measured 2026-10-10, the English locale's second block landed
// in a buffer 192 KiB away from the end of the first, so the rule this replaces - which
// required the two guest buffers to be consecutive - dropped the locale on every boot, and
// with it both of R7's relabels (docs/tech-guides/dlc.md Â§4.2). What identifies the continuation is the
// *archive* offset, which the caller has already checked.
//
// Why the first block is not written back, even though it is known to still hold the file's
// first bytes: **the guest has already copied them** out by the time the second read lands.
// Patching it then produced a file whose first half was the old bytes and whose second half
// was the new ones - a file with a four-byte hole where the label grew - and the title
// dereferenced garbage and died (measured, same day: `Unhandled guest access violation:
// read of guest 0x0000000A` immediately after the patch). It is also unsafe in principle:
// the guest reuses read buffers, so that address may belong to something else by then. An
// edit that reaches into the first half is therefore refused here, and said so, rather than
// delivered as a file that cannot parse.
void CompleteSplitFile(uint8_t* base, uint8_t* second, size_t second_length) {
  const size_t head_size = g_pending.head.size();
  std::vector<uint8_t> whole;
  whole.reserve(head_size + second_length);
  whole.insert(whole.end(), g_pending.head.begin(), g_pending.head.end());
  whole.insert(whole.end(), second, second + second_length);

  std::vector<ChecksumEdit> edits;
  if (!PatchFile(base, whole.data(), whole.size(), edits)) {
    LogRejectionOnce("a file spanning two reads", "no edit is for it");
    return;
  }

  if (!rb_blitz::menu_options::DeliverSplitEdit(g_pending.head, whole,
                                               std::span<uint8_t>(second, second_length))) {
    REXLOG_WARN("menu_filter: an edit to a file spanning two reads (ark offset {}) reaches into "
                "the first {} byte(s), which this read does not carry and the guest has already "
                "copied; it was not delivered",
                g_pending.offset + g_pending.file_offset, head_size);
    return;
  }
  CommitChecksums(base, edits);
  REXLOG_INFO("menu_filter: patched a file spanning two reads at ark offset {} ({} bytes before "
              "the seam, {} after; the edit falls entirely after it)",
              g_pending.offset + g_pending.file_offset, head_size, second_length);
}

// The three arguments the scan needs, read out of the guest context **before** the original call.
//
// `ctx` is guest register state and r8/r9/r10 are caller-saved in the PowerPC ABI, so nothing
// guarantees they still hold the caller's arguments once the original host function has run.
// Reading them afterwards works only by luck, and the scan's cost is quadratic in `length` - a
// stale `0xFFFFFFFF` there is a four-billion-iteration loop on a guest thread, which reads from
// outside as a hung boot. (Measured 2026-10-12, while chasing exactly such a hang in Ultimate mode:
// the scan really is where the CPU goes when a boot stalls. That boot's reads were a legitimate
// 64 KiB each, so the capture below is hardening for a real hazard, not the fix for that hang -
// see docs/settings/status.md (part 2, the black startup).)
struct ReadArgs {
  uint32_t length = 0;
  uint32_t buffer = 0;
  uint32_t offset_ptr = 0;
  uint32_t status_ptr = 0;
};

ReadArgs Capture(const PPCContext& ctx) {
  return ReadArgs{ctx.r9.u32, ctx.r8.u32, ctx.r10.u32, ctx.r7.u32};
}

#if defined(_WIN32) && !defined(RB_BLITZ_XBOX_UWP)
class MenuArchiveReadAhead {
 public:
  void Start(rex::filesystem::IFileSystem& filesystem) {
    if (worker_.joinable()) return;
    if (const char* option = std::getenv("RBBLITZ_MENU_ARCHIVE_READ_AHEAD");
        option && std::string_view(option) == "0") return;
    active_.store(true, std::memory_order_release);
    try {
      worker_ = std::jthread([this, &filesystem](std::stop_token stop) { Run(filesystem, stop); });
    } catch (const std::system_error& error) {
      active_.store(false, std::memory_order_release);
      REXLOG_WARN("menu_archive: could not start read-ahead worker: {}", error.what());
    }
  }

  void Stop() {
    active_.store(false, std::memory_order_release);
    if (!worker_.joinable()) return;
    worker_.request_stop();
    CancelSynchronousIo(worker_.native_handle());
    worker_.join();
    std::lock_guard lock(mutex_);
    path_.clear();
    request_.reset();
    window_ = {};
  }

  void Observe(uint32_t handle, const ReadArgs& args, uint8_t* base) {
    if (!active_.load(std::memory_order_acquire) || args.length != Window::kReadBytes ||
        !args.offset_ptr || !rb_blitz::input::MenuScreenIs("song_select_screen")) return;
    const auto* guest_offset = rex::memory::GuestPtr<const uint8_t*>(base, args.offset_ptr);
    auto* runtime = REX_RUNTIME();
    if (!guest_offset || !runtime || !runtime->IsLoaded()) return;
    const uint64_t offset = rex::memory::load_and_swap<uint64_t>(guest_offset);
    const auto file = runtime->GetObjectTable().Get<rex::kernel::FileObject>(handle);
    if (!file) return;
    rex::filesystem::FileStat info;
    {
      std::unique_lock file_lock(file->file_lock, std::try_to_lock);
      if (!file_lock || !file->file) return;
      info = file->file->GetInfo();
    }
    if (!info.absolute_path.ends_with("\\gen\\main_xbox_0.ark")) return;

    std::unique_lock lock(mutex_, std::try_to_lock);
    if (!lock || !active_.load(std::memory_order_relaxed) || info.absolute_path != path_) return;
    if (const auto next = window_.Observe(offset, info.size)) {
      request_ = *next;
      ready_.notify_one();
    }
  }

 private:
  using Window = rb_blitz::fs::MenuArchiveReadAheadWindow;

  void Run(rex::filesystem::IFileSystem& filesystem, std::stop_token stop) {
    rex::platform::SetCurrentThreadName("Menu archive read-ahead");
    if (!SetThreadPriority(GetCurrentThread(), THREAD_MODE_BACKGROUND_BEGIN))
      SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_LOWEST);
    try {
      // Open the backing through the same mounted game view before the library can request a window.
      auto archive = filesystem.Open("game:\\gen\\main_xbox_0.ark", {.require_file = true});
      if (!archive) {
        active_.store(false, std::memory_order_release);
        return;
      }
      const auto info = archive->file->GetInfo();
      std::vector<uint8_t> buffer(Window::kWindowBytes);
      std::unique_lock lock(mutex_);
      path_ = info.absolute_path;
      while (ready_.wait(lock, stop, [this] { return request_.has_value(); }) && !stop.stop_requested()) {
        const auto offset = *request_;
        request_.reset();
        lock.unlock();
        if (offset < info.size && rb_blitz::input::MenuScreenIs("song_select_screen") &&
            !stop.stop_requested()) {
          const auto bytes = std::min<uint64_t>(buffer.size(), info.size - offset);
          if (const auto result = archive->file->Read(std::span(buffer).first(size_t(bytes)), offset);
              result) {
            REXLOG_DEBUG("menu_archive: read-ahead offset={} bytes={}", offset, *result);
          }
        }
        lock.lock();
      }
    } catch (const std::bad_alloc&) {
      active_.store(false, std::memory_order_release);
    }
  }

  std::atomic<bool> active_{false};
  std::mutex mutex_;
  std::condition_variable_any ready_;
  std::string path_;
  Window window_;
  std::optional<uint64_t> request_;
  std::jthread worker_;
};

MenuArchiveReadAhead g_menu_archive_read_ahead;
#endif

void HandleRead(const char* which, PPCContext& ctx, uint8_t* base, const ReadArgs& args) {
  if (!g_configured || !g_settings.Any()) {
    return;
  }
  const uint32_t length = args.length;
  const uint32_t buffer = args.buffer;
  if (buffer == 0 || length < 32) {
    return;
  }
  uint8_t* host = rex::memory::GuestPtr<uint8_t*>(base, buffer);
  if (host == nullptr) {
    return;
  }

  // The byte offset is the plain read's eighth argument (r10 points at a u64).
  const bool plain = std::strcmp(which, "plain") == 0;
  bool have_offset = false;
  uint64_t offset = 0;
  if (plain && args.offset_ptr != 0) {
    if (const uint8_t* at = rex::memory::GuestPtr<const uint8_t*>(base, args.offset_ptr)) {
      offset = 0;
      for (int i = 0; i < 8; ++i) {
        offset = (offset << 8) | at[i];
      }
      have_offset = true;
    }
  }

  // A file larger than one read - the game's English locale is 76,726 bytes, just over the
  // 64 KiB the title reads at a time - arrives as two reads. The first read's bytes are
  // kept (host-side, in g_pending), and the read that resumes at the next archive offset
  // completes the file. See CompleteSplitFile for why the archive offset, and not the
  // guest address, is what is compared.
  if (g_pending.buffer != nullptr) {
    const bool continues = have_offset && !g_pending.head.empty() &&
                           offset == g_pending.offset + g_pending.length;
    if (continues) {
      CompleteSplitFile(base, host, length);
    }
    g_pending = Pending{};
  }

  // The ark aligns neither its entries nor their seeds, so every byte of the
  // block is a candidate for the file's first byte. The header test is what
  // makes the scan cheap enough to run on every read, and the edit's own
  // validation is what keeps a false positive harmless.
  constexpr size_t kNoCandidate = static_cast<size_t>(-1);
  size_t unfinished = kNoCandidate;
  for (size_t at = 0; at + 11 <= length; ++at) {
    if (!rb_blitz::menu_options::LooksLikeDtb(host + at, length - at)) {
      continue;
    }
    std::vector<ChecksumEdit> edits;
    if (PatchFile(base, host + at, length - at, edits)) {
      CommitChecksums(base, edits);
      REXLOG_INFO("menu_filter: patched a file at byte {} of a {} byte {} read", at, length, which);
    } else {
      // Either not a file these edits are for, or one this read cut short - and the
      // next read, if it continues this buffer, is what tells the two apart.
      unfinished = at;
    }
  }

  // Remember only what no edit handled, with a copy of its bytes: a patched file needs no
  // second look, and the one that spans reads is the candidate nearest the end of the block.
  if (plain && have_offset && unfinished != kNoCandidate) {
    g_pending.buffer = host;
    g_pending.file_offset = unfinished;
    g_pending.length = length;
    g_pending.offset = offset;
    g_pending.head.assign(host + unfinished, host + length);
  }
}

// The runtime exports the host wrapper for the guest import under the name the
// recompiled call sites resolve to, and it takes the same PPCContext, so
// forwarding needs no argument marshalling.
using ReadFunc = void (*)(PPCContext&, uint8_t*);

ReadFunc ResolveOriginal(bool scatter) {
  static const ReadFunc plain = reinterpret_cast<ReadFunc>(
      rb_blitz::platform::ResolveRuntimeSymbol("__imp__NtReadFile"));
  static const ReadFunc scatter_fn = reinterpret_cast<ReadFunc>(
      rb_blitz::platform::ResolveRuntimeSymbol("__imp__NtReadFileScatter"));
  const auto original = scatter ? scatter_fn : plain;
  if (!original) {
    const char* symbol = scatter ? "__imp__NtReadFileScatter" : "__imp__NtReadFile";
    REXLOG_ERROR("menu_filter: cannot resolve original SDK import {}; reads will be dropped", symbol);
  }
  return original;
}

}  // namespace

namespace rb_blitz::menu_filter {

#if defined(_WIN32) && !defined(RB_BLITZ_XBOX_UWP)
void StartArchiveReadAhead(rex::filesystem::IFileSystem& filesystem) {
  g_menu_archive_read_ahead.Start(filesystem);
}

void StopArchiveReadAhead() {
  g_menu_archive_read_ahead.Stop();
}
#endif

void RetargetRecord(uint8_t* base, const uint8_t before[20], const uint8_t after[20],
                    const std::function<void()>& pump_startup_window) {
  RetargetChecksumRow(base, before, after, pump_startup_window);
}

void RetargetRecords(uint8_t* base, std::span<const ChecksumRetarget> changes,
                     const std::function<void()>& pump_startup_window) {
  auto sequential = [&] {
    for (const auto& change : changes) {
      RetargetChecksumRow(base, change.before.data(), change.after.data(), pump_startup_window);
    }
  };
  std::array<std::vector<const ChecksumRetarget*>, 256> candidates;
  for (const auto& change : changes) {
    if (change.before == change.after) continue;
    auto& bucket = candidates[change.before.front()];
    if (std::ranges::any_of(bucket, [&](const auto* entry) { return entry->before == change.before; }))
      continue;  // The first replacement already consumes this original digest.
    for (const auto& other : changes) {
      if (change.after == other.before && other.before != other.after) {
        // Leave rewrite chains in the caller's original order.
        sequential();
        return;
      }
    }
    bucket.push_back(&change);
  }
  if (std::ranges::all_of(candidates, [](const auto& bucket) { return bucket.empty(); })) return;

  std::vector<std::pair<uint8_t*, const ChecksumRetarget*>> matches;
  bool overlap = false;
  VisitReadableChecksumRegions(base, [&](uint8_t* start, uint8_t* last) {
    for (uint8_t* at = start; at <= last && !overlap; ++at) {
      if (pump_startup_window && ((at - base) & (256 * 1024 - 1)) == 0) pump_startup_window();
      for (const auto* change : candidates[*at]) {
        if (std::memcmp(at, change->before.data(), change->before.size()) != 0) continue;
        if (!matches.empty() && at - matches.back().first < 20) {
          overlap = true;
          return;
        }
        matches.emplace_back(at, change);
      }
    }
  });
  if (overlap) {
    sequential();
    return;
  }
  for (const auto& [at, change] : matches) WriteChecksum(base, at, change->after.data());
}

void Configure(bool settings_restart_boot) {
  g_boot_read_timing_start = ReadClock::now();
  g_settings.hide_rows = rb_blitz::settings::title::enhancements_hide_menu_options.Get();
  g_settings.skip_offline_prompts = settings_restart_boot || rb_blitz::settings::title::startup_mode.Get() == "fast" ||
                                    rb_blitz::settings::title::enhancements_skip_offline_dialog.Get();
  g_settings.tap_refresh_row = true;
  g_settings.refresh_row_on = rb_blitz::settings::title::enhancements_refresh_music_library.Get();

  // P10: the hide decision is the Â§3.5 rule, not a branch. The in-game page now edits each
  // main-menu entry's visibility directly, so an explicit selection is authoritative even though
  // the old `hide_main_menu` master is no longer drawn: the master stays in the file for backward
  // compatibility, but a selection the player made - including an explicitly empty one - is what
  // applies. An untouched config hides the default list's entries.
  const std::string configured_rows = rb_blitz::settings::title::enhancements_hidden_menu_options.Get();
  rb_blitz::settings::menu_compat::HideRequest request;
  request.selection_explicit = configured_rows != menu_options::kDefaultRows;
  if (const auto* boot = rb_blitz::settings::boot::SettingsBoot::Current(); boot && boot->service()) {
    request.selection_explicit = request.selection_explicit ||
        boot->service()->EffectiveSource(rb_blitz::settings::SettingId::kHiddenMainMenu) !=
            rb_blitz::settings::Source::kCompiledDefault;
  }
  request.master = g_settings.hide_rows || request.selection_explicit;
  request.selected = menu_options::ParseRowNames(configured_rows);
  request.defaults = menu_options::ParseRowNames(menu_options::kDefaultRows);
  request.refresh_row_enabled = g_settings.refresh_row_on;
  const rb_blitz::settings::menu_compat::HideDecision decision =
      rb_blitz::settings::menu_compat::DecideHiddenRows(request);
  g_settings.rows = decision.hidden;
  if (rb_blitz::settings::title::hide_exit_game.Get()) g_settings.rows.push_back("splash_exit");
  // The list is edited whenever the decision named a row: the hide master governs the *selection*,
  // not the refresh entry's own switch, which takes its row away with the master on or off (the
  // decision above says which rows those are, and its note is logged below).
  g_settings.hide_rows = !g_settings.rows.empty();

  if (g_settings.tap_refresh_row) {
    // R7 gives the downloadable-content row a new job (TapNativeDiscovery), so it stays in the list
    // (the decision above says so), and the same toggle repaints the row:
    // the row's shipped label ("Download Content") is an online-store name for something that now
    // refreshes a library.
    if (g_settings.refresh_row_on) {
      g_settings.relabel_refresh_row = true;
      REXLOG_INFO("menu_filter: the downloadable-content row refreshes the DLC library and is drawn "
                  "as \"{}\" (R7)",
                  menu_options::kDlcRowRefreshLabel);
    } else {
      // The entry is off (Help & Options -> Downloadable Content), so the row was hidden by the
      // decision above and there is nothing to repaint.
      REXLOG_INFO("menu_filter: R7 is on but the Refresh Songs entry is off; the "
                  "downloadable-content row is hidden from the menu");
    }
  }
  g_configured = true;

  REXLOG_INFO("menu_filter: R5 {}: {}", request.master ? "on" : "off", decision.note);
  if (decision.alternate_refresh_needed) {
    // Said once and plainly: the refresh lost its row, so the only in-menu way to run it is gone
    // until the merged menu grows its own action (P10's follow-up, plan Â§3.5).
    REXLOG_WARN("menu_filter: the downloadable-content row was hidden by an explicit selection; "
                "the DLC library refresh has no main-menu row in this run");
  }
  if (g_settings.skip_offline_prompts) {
    REXLOG_INFO("menu_filter: answering the offline-mode prompts for the player (R3); a start "
                "goes straight to the main menu");
  } else {
    REXLOG_INFO("menu_filter: R3 off; the failed-login and offline-mode prompts are shown");
  }
}

const std::vector<std::string>& HiddenRows() { return g_settings.rows; }
bool SkipOfflinePromptsEnabled() { return g_settings.skip_offline_prompts; }

void ReadPauseMenuVisibility(RuntimeVisibility& visibility, const settings::Service& service) {
  using settings::SettingId;
  visibility.pause_achievements = !service.EffectiveValue(SettingId::kHidePauseAchievements).boolean;
  visibility.pause_exit_game = !service.EffectiveValue(SettingId::kHidePauseExitGame).boolean;
  visibility.quick_restart = service.EffectiveValue(SettingId::kQuickRestart).boolean;
}

void PublishRuntimeVisibility(RuntimeVisibility visibility) {
  std::unique_lock lock(g_runtime_visibility_mutex);
  g_runtime_visibility = std::move(visibility);
}

RuntimeVisibility SnapshotRuntimeVisibility() {
  std::shared_lock lock(g_runtime_visibility_mutex);
  return g_runtime_visibility;
}

void SetRuntimeMenuRefreshReady(bool ready, bool pause_ready) {
  g_runtime_menu_refresh_ready.store(ready, std::memory_order_release);
  g_runtime_pause_menu_refresh_ready.store(pause_ready, std::memory_order_release);
  REXLOG_INFO("menu_filter: loaded menu refresh route {}", ready ? "ready" : "unavailable");
}

bool RuntimeMenuRefreshReady() {
  return g_runtime_menu_refresh_ready.load(std::memory_order_acquire);
}

bool RuntimePauseMenuRefreshReady() {
  return g_runtime_pause_menu_refresh_ready.load(std::memory_order_acquire);
}

void SetRuntimeCurrencyVisibility(bool visible) {
  g_runtime_currency_visible.store(visible, std::memory_order_release);
}

bool AnswerRuntimeMenuQuery(std::string_view path, bool* answer) {
  constexpr std::string_view prefix = "rbbz-menu/";
  if (!path.starts_with(prefix)) return false;
  if (!answer) return true;
  *answer = false;
  const auto suffix = path.substr(prefix.size());
  if (suffix == "currency") {
    *answer = g_runtime_currency_visible.load(std::memory_order_acquire);
    return true;
  }
  if (suffix == "rows-applied" || suffix == "headers-applied" || suffix == "pause-applied") {
    using rb_blitz::settings::boot::MenuRefreshSurface;
    const auto surface = suffix == "pause-applied" ? MenuRefreshSurface::kPause :
        suffix == "rows-applied" ? MenuRefreshSurface::kRows : MenuRefreshSurface::kHeaders;
    const bool ready = surface == MenuRefreshSurface::kPause
        ? RuntimePauseMenuRefreshReady() : RuntimeMenuRefreshReady();
    uint64_t revision = 0;
    {
      std::shared_lock lock(g_runtime_visibility_mutex);
      revision = g_runtime_visibility.revision;
    }
    if (ready) {
      if (auto* boot = rb_blitz::settings::boot::SettingsBoot::Current()) {
        boot->AcknowledgeMenuRefresh(surface, revision);
      }
    }
    if (g_runtime_menu_query_logs.fetch_add(1, std::memory_order_relaxed) < 64)
      REXLOG_INFO("menu_filter: guest {} rev={} route_ready={}", suffix, revision,
                  ready);
    return true;
  }
  std::shared_lock lock(g_runtime_visibility_mutex);
  if (suffix.starts_with("visible/")) {
    *answer = Visible(g_runtime_visibility, suffix.substr(8));
  } else if (suffix.starts_with("hidden/")) {
    *answer = !Visible(g_runtime_visibility, suffix.substr(7));
  } else if (suffix == "messages") {
    *answer = g_runtime_visibility.messages;
  } else if (suffix == "recommendations") {
    *answer = g_runtime_visibility.recommendations;
  } else if (suffix == "rhythmverse") {
    *answer = rb_blitz::store::Settings()->enabled;
  }
  if (suffix == "hidden/splash_leaderboard" &&
      g_runtime_menu_query_logs.fetch_add(1, std::memory_order_relaxed) < 64)
    REXLOG_INFO("menu_filter: guest hidden/splash_leaderboard={} rev={} route_ready={}",
                *answer, g_runtime_visibility.revision, RuntimeMenuRefreshReady());
  return true;
}

}  // namespace rb_blitz::menu_filter

extern "C" REX_FUNC(__imp__NtReadFile) {
  const auto handle = ctx.r3.u32;
  const auto io = rb_blitz::content_progress::BeginIo(handle, false);
  ReadArgs args = Capture(ctx);
  const auto started = ReadClock::now();
  if (auto original = ResolveOriginal(/*scatter=*/false)) {
    original(ctx, base);
  }
  const auto read_done = ReadClock::now();
  // NtReadFile performs the read synchronously, then may return STATUS_PENDING
  // for APC delivery. The IOSB carries the completed status and actual byte count.
  const uint32_t result = args.status_ptr && !(ctx.r3.u32 & 0x80000000u)
      ? rex::memory::load_and_swap<uint32_t>(base + args.status_ptr) : ctx.r3.u32;
  rb_blitz::content_progress::EndIo(io, result);
  const auto scan_started = ReadClock::now();
  if (result == 0) {
    if (args.status_ptr) args.length = std::min(args.length,
        rex::memory::load_and_swap<uint32_t>(base + args.status_ptr + 4));
#if defined(_WIN32) && !defined(RB_BLITZ_XBOX_UWP)
    g_menu_archive_read_ahead.Observe(handle, args, base);
#endif
    HandleRead("plain", ctx, base, args);
  }
  ObserveBootRead(false, result == 0 ? args.length : 0, started, read_done, scan_started,
                  ReadClock::now());
}

extern "C" REX_FUNC(__imp__NtReadFileScatter) {
  const auto handle = ctx.r3.u32;
  const auto io = rb_blitz::content_progress::BeginIo(handle, false);
  ReadArgs args = Capture(ctx);
  const auto started = ReadClock::now();
  if (auto original = ResolveOriginal(/*scatter=*/true)) {
    original(ctx, base);
  }
  const auto read_done = ReadClock::now();
  const uint32_t result = args.status_ptr && !(ctx.r3.u32 & 0x80000000u)
      ? rex::memory::load_and_swap<uint32_t>(base + args.status_ptr) : ctx.r3.u32;
  rb_blitz::content_progress::EndIo(io, result);
#if defined(_WIN32) && !defined(RB_BLITZ_XBOX_UWP)
  if (result == 0) {
    if (args.status_ptr) args.length = std::min(args.length,
        rex::memory::load_and_swap<uint32_t>(base + args.status_ptr + 4));
    g_menu_archive_read_ahead.Observe(handle, args, base);
  }
#endif
  // r8 is a segment table for Scatter, not a contiguous file buffer. Scanning
  // it as args.length bytes can inspect unrelated guest memory. No locale edit.
  ObserveBootRead(true, result == 0 ? args.length : 0, started, read_done,
                  read_done, read_done);
}
