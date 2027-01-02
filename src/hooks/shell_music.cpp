// SPDX-License-Identifier: GPL-2.0-only
// rb_blitz - ReXGlue Recompiled Project
//
// Library menu music uses the title's ShellMusic player with file streaming and native
// looping disabled. At EOF, retire the active Stream, load the next source and Start it.
// Load alone does not replace a playing Stream: that was the cause of the apparent
// rotation logging different names while the same audio kept playing.
//
// A session playlist keeps stable song identities and history while a small rolling
// cache mounts nearby packages on demand. Play Current Song publishes only a source producing
// samples, and menu exit clears it without starting another track.
//
// Guest ABI and runtime evidence: docs/engine/main-menu.md, part 2, 2026-10-15 correction.
// With DLC Menu Songs off, the independent navigator can use the three title tracks.

#include <deque>
#include <format>

#include "localization/format.h"
#include "hooks/shell_music.h"

#include "hooks/menu_music_pool.h"
#include "hooks/menu_music_playback.h"
#include "hooks/menu_music_metadata.h"
#include "hooks/menu_music_queue.h"
#include "hooks/menu_music_session.h"
#include "hooks/menu_music_catalog.h"
#include "hooks/menu_music_package.h"
#include "hooks/menu_music_cache.h"
#include "hooks/menu_music_now_playing.h"
#include "input/native_menu.h"
#include "input/input_capture.h"
#include "hooks/menu_audio_policy.h"
#include "library/song_management_runtime.h"
#include "store/store_download_service.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <future>
#include <iterator>
#include <map>
#include <memory>
#include <mutex>
#include <numeric>
#include <random>
#include <string>
#include <system_error>
#include <vector>


#include "settings/runtime_settings.h"
#include <rex/filesystem/file.h>
#include <rex/filesystem/file_system.h>
#include <rex/filesystem/mount_diagnostics.h>
#include <rex/kernel/heap.h>
#include <rex/path_settings.h>
#include <rex/ppc/call.h>
#include <rex/string/path.h>
#include <rex/string/text.h>
#include "input/title_input.h"
#include <rex/ppc/hook.h>
#include <rex/logging/log_category.h>
#include <rex/kernel/title_runtime.h>
#include <rex/memory/endian.h>
#include <rex/memory/mapped_ptr.h>
#include <rex/types.h>

#include "hooks/dlc.h"
#include "hooks/content_progress.h"
#include "diag/dlc_timing.h"
#include "fs/dlc_song_metadata.h"
#include "settings/menu_compat.h"
#include "settings/boot.h"
#include "settings/ultimate_adapter.h"
#include "graphics/preparation_loading.h"

#if defined(RB_BLITZ_IOS)
#include "platform/ios_runtime.h"
#endif

#if defined(_WIN32)
#include <windows.h>
#endif

// Defined by src/enhancements.cpp, which owns the `[enhancements]` table. Both are read here: the
// first is the carrier of the in-game "DLC Menu Songs" row (the boot writes the row into it at the
// config rank), and the second is the retired pool-size row, read only to say it is ignored.








REX_EXTERN(__imp__sub_82757F50);
REX_EXTERN(__imp__sub_82757A88);  // ShellMusic loading predicate used by the panel
REX_EXTERN(__imp__sub_827586D8);
REX_EXTERN(__imp__sub_82758B98);  // ShellMusic::Start
REX_EXTERN(__imp__sub_827583F8);  // ShellMusic::StopStreams
REX_EXTERN(__imp__sub_82758998);  // ShellMusic::Stop (menu exit)
REX_EXTERN(__imp__sub_82758490);  // ShellMusic destructor
REX_EXTERN(__imp__sub_823E5BE0);  // StandardStream constructor, f2 = buffer seconds
REX_EXTERN(__imp__sub_82757D40);  // ShellMusic random start-offset selector
REX_EXTERN(sub_823E3FD8);         // StandardStream::Stop: pause channels, state 3 -> 5
REX_EXTERN(__imp__sub_823E4808);  // StandardStream::Play: resume channels, state 5 -> 3

namespace {

// Keep the actual context, including scratch contexts used during a handoff,
// available to the first-chance logger. This observes faults; it never handles
// one or attempts to continue a damaged stream.
struct MusicFaultScope {
  static inline thread_local MusicFaultScope* current = nullptr;
  PPCContext& context;
  uint8_t* base;
  const char* stage;
  MusicFaultScope* previous;
  MusicFaultScope(PPCContext& ctx, uint8_t* memory, const char* name)
      : context(ctx), base(memory), stage(name), previous(current) { current = this; }
  ~MusicFaultScope() { current = previous; }
};

std::atomic<uintptr_t> g_music_fault_base{0};

#if defined(_WIN32) && !defined(RB_BLITZ_XBOX_UWP)
LONG CALLBACK LogMusicFault(EXCEPTION_POINTERS* info) {
  const auto* scope = MusicFaultScope::current;
  if (!info || !info->ExceptionRecord ||
      info->ExceptionRecord->ExceptionCode != EXCEPTION_ACCESS_VIOLATION ||
      info->ExceptionRecord->NumberParameters < 2) return EXCEPTION_CONTINUE_SEARCH;
  const auto address = uintptr_t(info->ExceptionRecord->ExceptionInformation[1]);
  const auto base = scope ? reinterpret_cast<uintptr_t>(scope->base)
                          : g_music_fault_base.load(std::memory_order_relaxed);
  if (!base || address < base || address - base >= 0x100000) return EXCEPTION_CONTINUE_SEARCH;
  static std::atomic<unsigned> faults{0};
  if (faults.fetch_add(1, std::memory_order_relaxed) >= 8) return EXCEPTION_CONTINUE_SEARCH;
  REXLOG_ERROR("music_nav: fault stage={} guest={:08X} rip={:X} module={:X}",
               scope ? scope->stage : "outside ShellMusic", uint32_t(address - base),
               reinterpret_cast<uintptr_t>(info->ExceptionRecord->ExceptionAddress),
               reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr)));
  if (scope) {
    const auto& ctx = scope->context;
    REXLOG_ERROR("music_nav: fault lr={:08X} sp={:08X} r3={:08X} r4={:08X} "
                 "r11={:08X} r30={:08X} r31={:08X}",
                 uint32_t(ctx.lr), ctx.r1.u32, ctx.r3.u32, ctx.r4.u32,
                 ctx.r11.u32, ctx.r30.u32, ctx.r31.u32);
  }
  void* frames[24]{};
  const auto count = RtlCaptureStackBackTrace(1, 24, frames, nullptr);
  for (USHORT i = 0; i < count; ++i)
    REXLOG_ERROR("music_nav: fault frame {} {:X}", i, reinterpret_cast<uintptr_t>(frames[i]));
  return EXCEPTION_CONTINUE_SEARCH;
}
#endif

void CallMusicGuest(void (*function)(PPCContext&, uint8_t*), PPCContext& ctx,
                    uint8_t* base, const char* stage) {
  const MusicFaultScope scope(ctx, base, stage);
  rex::ppc::OpenCallFrame(ctx, base, 0x100);
  function(ctx, base);
}

// The pool's bookkeeping lives in a header of its own so it can be tested without the SDK
// (tests/menu_music_pool_tests.cpp): the sample and the rotation are host logic, not hooks.
// (BuildPool and Rotation are named in full from the namespace below.)
using rb_blitz::shell_music::PoolEntry;

// The instance `ShellMusic::Load` is hooked at (0x82757F50), and the prefix the panel
// builds every pool entry's path with (`sprintf("sfx/shell/%s", ...)`).
constexpr char kShellMusicPrefix[] = "sfx/shell/";
constexpr size_t kShellMusicPrefixSize = sizeof(kShellMusicPrefix) - 1;

// One guest string buffer per substitution, cycled. Several are kept because the
// engine may still be holding the previous path when the next pool entry arrives: the
// panel asks for the next track as the current one ends.
constexpr size_t kBufferCount = 8;
constexpr size_t kBufferBytes = 512;

// Verified in the retail image: ShellMusic+44 owns StandardStream, whose +0xA0
// counts source samples. EOF is StandardStream state 6, not a guessed duration.
constexpr uint32_t kStreamOffset = 44;
constexpr uint32_t kPositionOffset = 0xA0;
constexpr uint32_t kReceiversBeginOffset = 32;
constexpr uint32_t kReceiversEndOffset = 36;
// StandardStream::PollStream (0x823E61E0) uses the first receiver's padding
// block count to signal EOF after the buffered PCM has drained.
constexpr uint32_t kReceiverDrainBlocksOffset = 32804;
constexpr double kSamplesPerSecond = 44100.0;  // diagnostic display for these mixdowns

std::atomic<bool> g_enabled{false};
std::atomic<bool> g_navigation_enabled{false};
constexpr unsigned kLibraryMusic = 1;
constexpr unsigned kMusicNavigation = 2;
constexpr unsigned kMusicPlayer = 4;
std::atomic<unsigned> g_music_settings{0};
bool g_library_initialized = false;
bool g_shell_source_loaded = false;
int g_default_title_index = 0;
uint8_t g_default_title_memory_mode = 0;
void ApplyMusicSettingsOnGuest(uint8_t* base, PPCContext& ctx, bool loading_source);
bool g_nav_pause_trace = false;
uint32_t g_nav_paused_stream = 0;
uint32_t g_nav_pause_position = 0;
std::chrono::steady_clock::time_point g_nav_pause_log_at{};
namespace nav = rb_blitz::input::menu_music_nav;
std::optional<nav::Request> g_nav_request;
size_t g_nav_target = rb_blitz::shell_music::kNoIndex;
bool g_nav_started = false;
int g_nav_title_target = -1;
int g_title_index = -1;
uint64_t g_nav_epoch = 0;
std::string g_nav_probe;
int32_t g_nav_probe_delay = 5;
std::chrono::steady_clock::time_point g_nav_menu_since{};
rb_blitz::shell_music::MusicSession g_session;
size_t g_stream_song = rb_blitz::shell_music::kNoIndex;

// The setting's own value, as read in Configure(): true when `general.dlc_menu_songs` (the revived
// Background Music row) asked for the pool this boot. `g_enabled` is the stricter fact - the
// setting and a usable pool - and the two differ when neither the base archive nor any DLC
// package provides a readable song. The settings screen reads
// both to say which of the two states a boot is in.
std::atomic<bool> g_menu_music_enabled{false};

// Audible and loading indices are separate. PlaySelection snapshots a press and bridges the
// short handoff without claiming a loading stream is audible. Never read outside g_mutex.
int g_current_index = -1;
int g_pending_index = -1;
rb_blitz::shell_music::PlaySelection g_play_selection;

std::mutex g_mutex;
std::mt19937 MakeRandom() {
  std::random_device entropy;
  std::array<uint32_t, 16> words;
  for (auto& word : words) word = entropy();
  std::seed_seq seed(words.begin(), words.end());
  return std::mt19937(seed);
}
std::mt19937 g_rng = MakeRandom();

// Playback bounds startup and stalled progress separately.
rb_blitz::shell_music::Playback g_playback;
rb_blitz::shell_music::PlaybackAge g_nav_age;
thread_local bool g_nav_start_at_zero = false;

// True while the track playing on `g_music` is one of the library's songs.
bool g_watch = false;

// True for the native title music only when Library mode is off and its
// independent navigator owns that stream.
bool g_watch_title = false;
// Library mode can wait for a cold opening package or an unavailable successor.
bool g_waiting_for_pool = false;

// True while the host or ShellMusic::Start is assembling a track. Both call StopStreams as
// cleanup before the new stream exists (Start does it inside its own body), and that cleanup
// must not be read as the game tearing the menu music down. Never read outside the guest thread.
thread_local bool g_setting_up_music = false;

// The ShellMusic the last substitution went to, and the Load arguments the panel passed
// it - the poll hook replays them when it starts the next track. Zero outside R9.
uint32_t g_music = 0;
double g_gain = 0.0;
uint64_t g_scale_pan = 1;

// Last sampled position of the looping native title track.
uint32_t g_pos = 0;

std::vector<uint32_t> g_buffers;
size_t g_buffer_next = 0;

// Timeline: native EOF to the next stream's advancing samples. This is a playback
// proxy, not an audio-device latency measurement. Source identity is logged at startup.
std::chrono::steady_clock::time_point g_track_started_at{};
std::chrono::steady_clock::time_point g_seam_at{};
std::string g_playing_name;      // the song key of the track R9 last handed the menu

// How often the playing track's position is reported while it plays. The stream's own position is
// the only clock the guest offers, so a line that shows it advancing is what separates "the menu
// is playing this song" from "the menu stopped playing anything".
constexpr int64_t kHeartbeatMs = 60000;
std::chrono::steady_clock::time_point g_heartbeat_at{};

int64_t MillisecondsSince(std::chrono::steady_clock::time_point from) {
  return std::chrono::duration_cast<std::chrono::milliseconds>(
             std::chrono::steady_clock::now() - from)
      .count();
}

int64_t NowMs() {
  return std::chrono::duration_cast<std::chrono::milliseconds>(
             std::chrono::steady_clock::now().time_since_epoch()).count();
}

std::chrono::steady_clock::time_point PlaybackNow() {
#if defined(RB_BLITZ_IOS)
  return rb_blitz::platform::IOSMenuPlaybackNow();
#else
  return std::chrono::steady_clock::now();
#endif
}

int64_t PlaybackMilliseconds(std::chrono::steady_clock::time_point at = PlaybackNow()) {
  return std::chrono::duration_cast<std::chrono::milliseconds>(at.time_since_epoch()).count();
}

int64_t PlaybackMillisecondsSince(std::chrono::steady_clock::time_point from,
                                  std::chrono::steady_clock::time_point now = PlaybackNow()) {
  return std::chrono::duration_cast<std::chrono::milliseconds>(now - from).count();
}

// Record the completed source before starting the next one.
void NoteSeam(uint32_t samples) {
  g_seam_at = std::chrono::steady_clock::now();
  REXLOG_INFO("shell_music: \"{}\" reached its end after {:.1f} s of samples ({:.1f} s in the "
              "menu, native EOF) (R9)",
              g_playing_name.empty() ? std::string("?") : g_playing_name,
              static_cast<double>(samples) / kSamplesPerSecond,
              PlaybackMillisecondsSince(g_track_started_at) / 1000.0);
}

// The guest is big-endian, and its pointers are plain ints in its own image.
uint32_t LoadBe32(uint8_t* base, uint32_t address) {
  const uint8_t* p = rex::memory::GuestPtr<const uint8_t*>(base, address);
  if (p == nullptr) {
    return 0;
  }
  return (uint32_t(p[0]) << 24) | (uint32_t(p[1]) << 16) | (uint32_t(p[2]) << 8) |
         uint32_t(p[3]);
}

uint32_t ReceiverDrainBlocks(uint8_t* base, uint32_t stream) {
  const auto begin = LoadBe32(base, stream + kReceiversBeginOffset);
  if (!begin || begin >= LoadBe32(base, stream + kReceiversEndOffset)) return 0;
  const auto receiver = LoadBe32(base, begin);
  return receiver ? LoadBe32(base, receiver + kReceiverDrainBlocksOffset) : 0;
}

// The package as a read-only guest device: an STFS container mounted where it lies, or
// an already-extracted package directory. Null when the SDK will not mount it.
// (The reader itself is shared with the store's Downloaded matcher; see
// src/fs/dlc_song_metadata.h.)
using rb_blitz::fs::MountPackage;

std::mutex g_package_prepare_mutex;
std::multiset<std::filesystem::path> g_preparing_paths;
std::set<std::filesystem::path> g_deleting_paths;

struct PackageVisibilityIdentity {
  uint64_t catalog_generation;
  std::string identity;
};

struct PreparedPackage {
  size_t index = 0;
  std::shared_ptr<const std::filesystem::path> source_lease;
  std::unique_ptr<rb_blitz::fs::PackageView> device;
  std::vector<PoolEntry> songs;
  std::optional<rb_blitz::fs::TreeFingerprint> catalog_identity;
  std::optional<PackageVisibilityIdentity> visibility_identity;
  std::shared_ptr<std::vector<rb_blitz::shell_music::catalog::Package>> catalog;
  bool catalog_complete = false;
  bool catalog_preload = false;
};

rb_blitz::shell_music::MenuMusicQueue<PreparedPackage> g_queue;
rex::filesystem::IFileSystem* g_file_system = nullptr;
rex::filesystem::IMountDiagnostics* g_mount_diagnostics = nullptr;
struct MountedPackage {
  std::string path;
  size_t open_file_count() const {
    if (!g_file_system || !g_mount_diagnostics) return std::numeric_limits<size_t>::max();
    const auto count = g_mount_diagnostics->GetOpenCount(*g_file_system, path);
    return count ? *count : std::numeric_limits<size_t>::max();
  }
};
std::map<size_t, std::unique_ptr<MountedPackage>> g_mounts;
std::vector<std::filesystem::path> g_packages;  // boot catalog aliases use stable indices
std::map<size_t, PackageVisibilityIdentity> g_visibility_identities;
// Native packages are assigned IDs after the boot package range. Retired slots
// are never reused because guest streams and navigation history keep their IDs.
std::optional<std::vector<std::filesystem::path>> g_pending_native_paths;
std::vector<std::filesystem::path> g_pending_native_additions;
std::vector<std::filesystem::path> g_native_paths;
std::map<std::filesystem::path, size_t> g_native_packages;
std::deque<size_t> g_native_discovery;
size_t g_next_package = 0;
rb_blitz::shell_music::MusicMountCache<MountedPackage> g_cache;
std::optional<PreparedPackage> g_ready_package;
bool g_queue_started = false;
bool g_configured = false;
std::atomic<bool> g_closing{false};
using MusicCatalog = std::vector<rb_blitz::shell_music::catalog::Package>;
std::shared_ptr<MusicCatalog> g_catalog_pending;
std::filesystem::path g_catalog_path;
std::atomic<bool> g_catalog_io_allowed{false};
struct CatalogFileStamp {
  std::uintmax_t size;
  std::filesystem::file_time_type modified;
  bool operator==(const CatalogFileStamp&) const = default;
};
std::optional<CatalogFileStamp> StampCatalog(const std::filesystem::path& path) {
  std::error_code ec;
  const auto size = std::filesystem::file_size(path, ec);
  if (ec || size > 32 * 1024 * 1024) return {};
  const auto modified = std::filesystem::last_write_time(path, ec);
  if (ec) return {};
  return CatalogFileStamp{size, modified};
}
struct PrevalidatedCatalog {
  std::optional<CatalogFileStamp> stamp;
  MusicCatalog packages;
};
struct BootCatalogJob {
  std::filesystem::path path;
  std::shared_future<PrevalidatedCatalog> result;
};
std::optional<BootCatalogJob> g_boot_catalog_job;
bool g_catalog_preload_pending = false;

// Uses only host paths and immutable cache bytes. The saved paths let the
// existing loader validate every cached entry without waiting for DLC's live
// candidate list or touching the runtime, cvars, VFS, or guest memory.
PrevalidatedCatalog PrevalidateCatalog(const std::filesystem::path& path) {
  const auto before = StampCatalog(path);
  if (!before) return {};
  std::ifstream in(path, std::ios::binary);
  const std::string bytes((std::istreambuf_iterator<char>(in)), {});
  MusicCatalog saved;
  if (!rb_blitz::shell_music::catalog::Decode(bytes, &saved)) return {before, {}};
  std::vector<std::filesystem::path> paths;
  paths.reserve(saved.size());
  for (const auto& package : saved) paths.push_back(package.path);
  auto validated = rb_blitz::shell_music::catalog::Load(path, paths);
  const auto after = StampCatalog(path);
  return {before == after ? after : std::nullopt, std::move(validated)};
}

std::optional<MusicCatalog> CatalogFromPreload(
    const std::filesystem::path& path, const std::vector<std::filesystem::path>& paths,
    const std::shared_future<PrevalidatedCatalog>& preload) {
  try {
    const auto& prevalidated = preload.get();
    if (!prevalidated.stamp || prevalidated.stamp != StampCatalog(path)) return {};
    std::map<std::filesystem::path, const rb_blitz::shell_music::catalog::Package*> by_path;
    for (const auto& package : prevalidated.packages)
      by_path.emplace(package.path, &package);
    std::set<std::filesystem::path> used;
    MusicCatalog result;
    result.reserve(paths.size());
    for (const auto& candidate : paths) {
      rb_blitz::shell_music::catalog::Package package{candidate, {}, {}};
      const auto found = by_path.find(candidate);
      if (found != by_path.end() && found->second->identity && used.insert(candidate).second)
        package = *found->second;
      result.push_back(std::move(package));
    }
    return result;
  } catch (const std::exception& error) {
    REXLOG_WARN("shell_music: early catalog validation failed: {}", error.what());
    return {};
  }
}

// The boot thread never waits for a disk-backed validation. A saved catalog
// whose worker is still busy is published from the existing music queue after
// guest launch, before any playlist draw. An absent cache has no stats to do.
std::optional<MusicCatalog> TryLoadBootCatalog(
    const std::filesystem::path& path, const std::vector<std::filesystem::path>& paths) {
  std::error_code ec;
  if (!std::filesystem::is_regular_file(path, ec) || ec)
    return rb_blitz::shell_music::catalog::Load(path, paths);
  if (g_boot_catalog_job && g_boot_catalog_job->path == path &&
      g_boot_catalog_job->result.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
    auto ready = CatalogFromPreload(path, paths, g_boot_catalog_job->result);
    g_boot_catalog_job.reset();
    return ready;
  }
  return {};
}

MusicCatalog LoadBootCatalogOnWorker(
    const std::filesystem::path& path, const std::vector<std::filesystem::path>& paths,
    const std::shared_future<PrevalidatedCatalog>& preload) {
  if (preload.valid())
    if (auto ready = CatalogFromPreload(path, paths, preload)) return std::move(*ready);
  return rb_blitz::shell_music::catalog::Load(path, paths);
}
constexpr size_t kCatalogJob = rb_blitz::shell_music::kNoIndex;
constexpr size_t kPreloadJob = rb_blitz::shell_music::kNoIndex - 1;
std::vector<size_t> g_opening_packages;
size_t g_opening_cursor = 0;
bool g_opening_selected = false;
bool g_probed_scanned_package = false;
std::optional<size_t> g_probing_package;

// Bundled songs stay in the game's ARK and use native relative paths. They
// never occupy or request a slot in the rolling DLC mount cache.
constexpr size_t kBasePackage = rb_blitz::shell_music::kNoIndex;
rb_blitz::settings::ultimate_adapter::ArkIndex g_base_archive;

bool PackageReady(size_t package) {
  return package == kBasePackage || g_cache.Contains(package);
}

const std::filesystem::path& SourcePackagePath(size_t package) {
  static const std::filesystem::path built_in;
  if (package == kBasePackage) return built_in;
  if (package < g_packages.size()) return g_packages[package];
  return g_native_paths.at(package - g_packages.size());
}

void UpdateSongVisibilityLocked(std::optional<size_t> verified_package = {}) {
  namespace library = rb_blitz::library;
  if (!g_menu_music_enabled) return;
  static uint64_t applied_catalog = 0;
  static uint64_t applied_visibility = 0;
  static size_t applied_size = 0;
  const auto catalog = library::CatalogGeneration();
  const auto visibility = library::VisibilityGeneration();
  const auto& sources = g_session.Sources();
  const bool same_generation = catalog == applied_catalog && visibility == applied_visibility;
  if (same_generation && sources.size() == applied_size && !verified_package) return;
  const bool hidden_songs = library::HiddenCount() != 0;
  const bool pending_catalog = hidden_songs && !library::CatalogReady();
  const bool incremental = same_generation && applied_size <= sources.size();
  const size_t first = incremental && !verified_package ? applied_size : 0;
  for (size_t id = first; id < sources.size(); ++id) {
    const auto package = g_session.Package(id);
    if (g_session.PackageRetired(package)) continue;
    if (incremental && id < applied_size && verified_package != package) continue;
    bool hidden = false;
    if (pending_catalog && package != kBasePackage) {
      const auto verified = g_visibility_identities.find(package);
      hidden = verified == g_visibility_identities.end() || verified->second.catalog_generation != catalog ||
               library::IsHidden(library::DlcSongIdentity(
                   verified->second.identity, rb_blitz::shell_music::PoolSongKey(sources[id])));
    } else if (hidden_songs) {
      hidden = library::IsHiddenSong(rb_blitz::shell_music::PoolSongKey(sources[id]),
                                    SourcePackagePath(package));
    }
    g_session.SetHidden(id, hidden);
  }
  applied_catalog = catalog;
  applied_visibility = visibility;
  applied_size = sources.size();
}

size_t DiscoverSessionSongs(size_t package, std::vector<PoolEntry> songs) {
  const auto count = g_session.Discover(package, std::move(songs));
  UpdateSongVisibilityLocked();
  return count;
}

std::string SourcePath(const PoolEntry& source) {
  return source.alias.empty() ? source.stream : source.alias + ":" + source.stream;
}

struct ArchiveSlice {
  std::string part;
  uint64_t offset = 0;
  size_t size = 0;
};

ArchiveSlice FindBaseRecord(std::string_view path) {
  const auto* record = g_base_archive.Find(path);
  if (!g_file_system || !record || record->compressed() || !record->size) return {};
  auto offset = record->offset;
  for (size_t i = 0; i < g_base_archive.parts.size(); ++i) {
    const auto part_size = g_base_archive.part_sizes[i];
    if (offset >= part_size) { offset -= part_size; continue; }
    const auto path = "game:\\" + g_base_archive.parts[i];
    auto part = g_file_system->Stat(path);
    if (!part || offset > part->size || record->size > part_size - offset ||
        record->size > part->size - offset) return {};
    return {path, offset, size_t(record->size)};
  }
  return {};
}

bool ReadBaseRecord(std::string_view path, std::vector<uint8_t>* bytes) {
  const auto slice = FindBaseRecord(path);
  if (slice.part.empty() || slice.size > 2 * 1024 * 1024) return false;
  auto file = g_file_system->Open(slice.part, {});
  if (!file) return false;
  bytes->resize(slice.size);
  auto read = file->file->Read(*bytes, slice.offset);
  return read && *read == slice.size;
}

// Called before guest launch, after the base game is mounted. The audio pool
// uses only metadata-declared streams present in the archive and omits lessons.
void DiscoverBaseSongs(bool build_audio_pool) {
  auto header = g_file_system->Stat("game:\\gen\\main_xbox.hdr");
  if (!header || !header->size || header->size > 2 * 1024 * 1024) return;
  auto file = g_file_system->Open("game:\\gen\\main_xbox.hdr", {});
  if (!file) return;
  std::vector<uint8_t> bytes(static_cast<size_t>(header->size));
  const auto read = file->file->Read(bytes, 0);
  std::string error;
  if (!read || *read != bytes.size() ||
      !rb_blitz::settings::ultimate_adapter::ReadArkIndex(
          bytes.data(), bytes.size(), &g_base_archive, &error)) {
    REXLOG_WARN("shell_music: cannot read base-game song archive: {}", error);
    return;
  }
  if (!ReadBaseRecord("songs/gen/songs.dtb", &bytes)) return;
  const auto metadata = rb_blitz::shell_music::ReadSongMetadata(bytes, true, &error);
  std::vector<rb_blitz::library::Song> built_in;
  for (const auto& song : metadata) {
    built_in.push_back({{}, song.key, song.title, song.artist, song.stream, song.guest_id});
  }
  rb_blitz::library::SetBuiltInSongs("blitz-base", std::move(built_in));
  if (!build_audio_pool) return;

  std::vector<std::string> artwork;
  for (const auto& record : g_base_archive.entries)
    if (record.path.ends_with(".png_xbox") && !FindBaseRecord(record.path).part.empty())
      artwork.push_back(record.path);
  std::vector<PoolEntry> songs;
  for (const auto& song : metadata) {
    if (song.key == "tutorialsong" || song.key == "tutorialsong3") continue;
    const auto stream = rb_blitz::shell_music::StreamIdentity(song.stream);
    if (stream.size() + 1 > kBufferBytes || FindBaseRecord(stream + ".mogg").part.empty()) continue;
    PoolEntry entry{"", stream, song.key, song.title, song.artist};
    entry.artwork_locator = rb_blitz::ui::music::ResolveArtwork(stream, artwork);
    entry.album = song.album;
    songs.push_back(std::move(entry));
  }
  const auto count = DiscoverSessionSongs(kBasePackage, std::move(songs));
  REXLOG_INFO("shell_music: {} bundled song(s) ready through the native game archive", count);
}


std::string MountPath(size_t index) {
  // The VFS canonicalizes root lookups before matching the mount prefix.
  return std::format("\\Device\\BlitzMenuMusic\\{}", index);
}

std::vector<PoolEntry> BuildPackageMusic(rb_blitz::shell_music::PackageMusicFiles files,
                                        const std::vector<rb_blitz::shell_music::SongMetadata>& metadata,
                                        size_t index) {
  const std::string alias = std::format("menumusic{}", index);
  std::vector<PoolEntry> songs;
  for (auto& stream : files.streams) {
    if (alias.size() + stream.size() + 2 > kBufferBytes) continue;
    auto key = rb_blitz::shell_music::SongKeyForStream(metadata, stream);
    if (!metadata.empty() && key.empty()) continue;
    PoolEntry entry{alias, stream, std::move(key)};
    entry.artwork_locator = rb_blitz::ui::music::ResolveArtwork(stream, files.artwork);
    for (const auto& song : metadata) {
      if (song.key == entry.song_key &&
          rb_blitz::shell_music::StreamIdentity(song.stream) ==
              rb_blitz::shell_music::StreamIdentity(stream)) {
        entry.title = song.title;
        entry.artist = song.artist;
        entry.album = song.album;
        break;
      }
    }
    songs.push_back(std::move(entry));
  }
  return songs;
}

// Runs on the worker. No live VFS registration, guest memory, RNG or pool
// access happens here.
std::optional<PreparedPackage> PreparePackage(const std::filesystem::path& package, size_t index,
                                              bool fingerprint, bool for_playback = false) {
  try {
    PreparedPackage prepared;
    prepared.index = index;
    {
      std::lock_guard lock(g_package_prepare_mutex);
      if (g_deleting_paths.contains(package)) return std::nullopt;
      g_preparing_paths.insert(package);
    }
    prepared.source_lease = {new std::filesystem::path(package), [](const auto* path) {
      std::lock_guard lock(g_package_prepare_mutex);
      g_preparing_paths.erase(g_preparing_paths.find(*path));
      delete path;
    }};
    const auto before = fingerprint ? rb_blitz::shell_music::catalog::Identity(package)
                                    : std::nullopt;
    std::error_code ec;
    prepared.device = MountPackage(MountPath(index), package, ec, /*metadata_scan=*/true);
    if (!prepared.device) {
      REXLOG_WARN("shell_music: cannot mount {} as DLC menu music ({})", package.string(),
                  ec ? ec.message() : "not a mountable package");
      return std::nullopt;
    }
    auto files = rb_blitz::shell_music::FindPackageMusicFiles(*prepared.device);
    // Only a package requested for playback needs a visibility identity ahead
    // of the library catalog. Reuse its mount and metadata for the chart reads.
    const auto generation = for_playback ? rb_blitz::library::CatalogGeneration() : 0;
    const bool verify_visibility = for_playback && !rb_blitz::library::CatalogReady() &&
                                   rb_blitz::library::HiddenCount() != 0;
    std::vector<uint8_t> source_bytes;
    const auto metadata = files.streams.empty() ? std::vector<rb_blitz::shell_music::SongMetadata>{}
        : rb_blitz::fs::ReadDeviceSongMetadata(*prepared.device,
                                              verify_visibility ? &source_bytes : nullptr);
    prepared.songs = BuildPackageMusic(std::move(files), metadata, index);
    if (verify_visibility && !prepared.songs.empty() && !source_bytes.empty()) {
      auto identity = rb_blitz::library::ReadPackageIdentity(*prepared.device, source_bytes);
      if (!identity.empty()) {
        prepared.visibility_identity = PackageVisibilityIdentity{generation, std::move(identity)};
      }
    }
    if (before && before == rb_blitz::shell_music::catalog::Identity(package))
      prepared.catalog_identity = before;
    return prepared;
  } catch (const std::exception& error) {
    REXLOG_WARN("shell_music: preparing {} failed: {}", package.string(), error.what());
    return std::nullopt;
  }
}

// Caller holds g_mutex or runs before guest launch. Published song IDs are
// catalog IDs, never positions in the mounted cache or the session playlist.
std::set<size_t> WarmPackagesLocked() {
  std::vector<size_t> pins{g_stream_song};
  if (g_nav_target != rb_blitz::shell_music::kNoIndex) pins.push_back(g_session.SongAt(g_nav_target));
  if (g_pending_index >= 0) pins.push_back(size_t(g_pending_index));
  if (g_current_index >= 0) pins.push_back(size_t(g_current_index));
  const int selected = g_play_selection.Query(NowMs());
  if (selected >= 0) pins.push_back(size_t(selected));
  return g_session.WarmPackages(pins);
}

bool UnmountPackageLocked(size_t package) {
  if (!g_file_system->Unmount(MountPath(package))) return false;
  (void)g_file_system->Unlink(std::format("menumusic{}:", package));
  g_mounts.erase(package);
  return true;
}

void RetireColdLocked() {
  const auto retired = g_cache.RetireCold(WarmPackagesLocked(), UnmountPackageLocked);
  if (retired) REXLOG_INFO("shell_music: retired {} cold package(s); {} resident, {} catalog songs",
                           retired, g_cache.Size(), g_session.Sources().size());
}

void ApplyScannedLibraryPathsLocked() {
  auto additions = std::exchange(g_pending_native_additions, {});
  if (g_pending_native_paths) {
    const std::set<std::filesystem::path> paths(g_pending_native_paths->begin(), g_pending_native_paths->end());
    additions.insert(additions.begin(), std::make_move_iterator(g_pending_native_paths->begin()),
                     std::make_move_iterator(g_pending_native_paths->end()));
    g_pending_native_paths.reset();
    std::set<size_t> retired;
    std::erase_if(g_native_packages, [&](const auto& entry) {
      if (paths.contains(entry.first)) return false;
      g_native_paths[entry.second - g_packages.size()].clear();
      retired.insert(entry.second);
      return true;
    });
    g_session.RetirePackages(retired);
    if (g_probing_package && retired.contains(*g_probing_package)) g_probing_package.reset();
    std::erase_if(g_native_discovery, [&](size_t index) { return retired.contains(index); });
  }

  for (auto& path : additions) {
    if (path.empty()) continue;
    const size_t index = g_packages.size() + g_native_paths.size();
    if (!g_native_packages.emplace(path, index).second) continue;
    {
      std::lock_guard lock(g_package_prepare_mutex);
      g_deleting_paths.erase(path);
    }
    g_native_paths.push_back(std::move(path));
    g_native_discovery.push_back(index);
  }
}

// Returns false only when all residency slots are pinned; keep the prepared
// device pending and retry on a later poll without blocking or growing the cache.
bool PublishPackage(PreparedPackage& prepared) {
  if (prepared.catalog_preload) {
    // The boot thread left placeholder paths rather than waiting for catalog
    // validation. Merge its completed result on this guest-owned poll, before
    // the queue can schedule any cold probes against the shared catalog.
    *g_catalog_pending = std::move(*prepared.catalog);
    size_t cached = 0;
    for (size_t i = 0; i < g_catalog_pending->size(); ++i) {
      if (!(*g_catalog_pending)[i].identity) continue;
      auto songs = (*g_catalog_pending)[i].songs;
      for (auto& song : songs) song.alias = std::format("menumusic{}", i);
      DiscoverSessionSongs(i, std::move(songs));
      ++cached;
    }
    g_catalog_preload_pending = false;
    if (cached == g_packages.size()) {
      g_next_package = g_packages.size();
      g_session.DiscoveryComplete();
      g_session.PlanAhead(g_rng);
      g_catalog_pending.reset();
      rb_blitz::shell_music::BootMusicHandoff().Stop();
    }
    REXLOG_INFO("shell_music: early catalog published {}/{} validated packages; {} song(s)",
                cached, g_packages.size(), g_session.Sources().size());
    return true;
  }
  if (prepared.catalog) {
    if (!prepared.catalog_complete) return true; // another bounded batch follows on menu polls
    for (size_t i = 0; i < prepared.catalog->size(); ++i) {
      auto songs = (*prepared.catalog)[i].songs;
      for (auto& song : songs) song.alias = std::format("menumusic{}", i);
      DiscoverSessionSongs(i, std::move(songs));
    }
    g_next_package = g_packages.size();
    g_session.DiscoveryComplete();
    g_session.PlanAhead(g_rng);
    g_catalog_pending.reset();
    g_probing_package.reset();
    REXLOG_INFO("shell_music: complete catalog ready: {} songs; future draws uniform by song",
                g_session.Sources().size());
    return true;
  }
  const bool probe = g_catalog_pending && g_probing_package == prepared.index;
  const bool boot_probe = probe && prepared.index < g_packages.size();
  if (g_probing_package == prepared.index) g_probing_package.reset();
  if (g_session.PackageRetired(prepared.index)) return true;
  if (!prepared.device) {
    g_session.BlockPackage(prepared.index);
    return true;
  }
  auto probe_songs = boot_probe ? prepared.songs : std::vector<PoolEntry>{};
  if (prepared.visibility_identity) {
    g_visibility_identities.insert_or_assign(prepared.index, std::move(*prepared.visibility_identity));
    prepared.visibility_identity.reset();
    UpdateSongVisibilityLocked(prepared.index);
  }
  DiscoverSessionSongs(prepared.index, std::move(prepared.songs));
  if (boot_probe) {
    auto& record = (*g_catalog_pending)[prepared.index];
    if (!record.identity && record.songs.empty()) {
      record.identity = prepared.catalog_identity;
      record.songs = std::move(probe_songs);
    }
  }
  if (probe) {
    const bool opening = !g_opening_selected;
    const bool selected = opening
        ? g_session.PlanOpeningFromPackage(prepared.index, g_rng)
        : g_session.PlanSuccessorFromPackage(prepared.index, g_rng);
    if (!selected) return true;
    if (opening) g_opening_selected = true;
    const auto position = g_session.Playlist().size() - 1;
    const auto id = g_session.SongAt(position);
    REXLOG_INFO("shell_music: cold {} draw: package {}, song \"{}\" ({} catalog source)",
                opening ? "opening" : "successor", prepared.index,
                PoolSongKey(g_session.Sources()[id]), boot_probe ? "boot" : "scanned");
  }
  if (!g_catalog_pending && g_packages.empty() && !g_opening_selected && !g_nav_request) {
    g_opening_selected = g_session.PlanOpeningFromPackage(prepared.index, g_rng) ||
        g_session.PlanSuccessorFromPackage(prepared.index, g_rng, /*play_next=*/true);
  }
  g_session.PlanAhead(g_rng);
  if (!WarmPackagesLocked().contains(prepared.index)) return true;
  if (g_cache.Contains(prepared.index)) return true;
  RetireColdLocked();
  if (g_cache.Full()) return false;
  const auto mount_path = MountPath(prepared.index);
  if (!g_file_system->Mount(prepared.device->Mount())) {
    g_session.BlockPackage(prepared.index);
    return true;
  }
  if (!g_file_system->Link(std::format("menumusic{}:", prepared.index), mount_path)) {
    (void)g_file_system->Unmount(mount_path);
    g_session.BlockPackage(prepared.index);
    return true;
  }
  auto resident = std::make_unique<MountedPackage>(mount_path);
  if (!g_cache.Insert(prepared.index, resident.get())) {
    (void)g_file_system->Unlink(std::format("menumusic{}:", prepared.index));
    (void)g_file_system->Unmount(mount_path);
    return false;
  }
  g_mounts.emplace(prepared.index, std::move(resident));
  prepared.device.reset();
  prepared.source_lease.reset();
  REXLOG_INFO("shell_music: package {} ready; {} resident, {} catalog songs, {} playlist entries",
              prepared.index, g_cache.Size(), g_session.Sources().size(), g_session.Playlist().size());
  return true;
}

size_t ReadyNextPositionLocked() {
  // A native-only scan may first reach the queue on the very frame of Load.
  // Let the normal asynchronous start path finish that one opening probe.
  // A failed probe releases the bundled fallback on the next poll.
  if (g_packages.empty() && g_probing_package && g_session.Cursor() == rb_blitz::shell_music::kNoIndex)
    return rb_blitz::shell_music::kNoIndex;
  UpdateSongVisibilityLocked();
  g_session.PlanAhead(g_rng);
  const size_t position = g_session.NextPosition();
  return position != rb_blitz::shell_music::kNoIndex &&
         PackageReady(g_session.Package(g_session.SongAt(position)))
      ? position : rb_blitz::shell_music::kNoIndex;
}

bool HasReadyNext() {
  std::lock_guard lock(g_mutex);
  return ReadyNextPositionLocked() != rb_blitz::shell_music::kNoIndex;
}

std::string NextPathLocked() {
  const size_t position = ReadyNextPositionLocked();
  if (position == rb_blitz::shell_music::kNoIndex) {
    g_pending_index = g_current_index = -1;
    g_play_selection.Stop();
    return {};
  }
  g_session.Select(position);
  const size_t id = g_session.SongAt(position);
  g_pending_index = static_cast<int>(id);
  g_current_index = -1;
  g_play_selection.Loading(g_pending_index, NowMs());
  const auto& source = g_session.Sources()[id];
  return SourcePath(source);
}

void SchedulePreparationLocked() {
  if (!g_queue_started || g_ready_package) return;
  if (g_catalog_preload_pending) {
    if (g_queue.Idle()) g_queue.Request(kPreloadJob, true);
    return;
  }
  if (g_catalog_pending) {
    // Alternate between boot candidates and newly prepared packages while the
    // playlist needs tracks. Priority probes can queue between catalog batches.
    while (g_opening_cursor < g_opening_packages.size() &&
           g_session.PackageRetired(g_opening_packages[g_opening_cursor])) ++g_opening_cursor;
    const bool has_boot = g_opening_cursor < g_opening_packages.size();
    const bool has_scanned = !g_native_discovery.empty();
    if (g_session.NeedsDiscovery() && (has_boot || has_scanned)) {
      if (!g_probing_package) {
        const bool from_scan = has_scanned && (!has_boot || !g_probed_scanned_package);
        const auto package = from_scan ? g_native_discovery.front() : g_opening_packages[g_opening_cursor];
        if (g_queue.Request(package, true)) {
          g_probing_package = package;
          g_probed_scanned_package = from_scan;
          if (from_scan) g_native_discovery.pop_front();
          else ++g_opening_cursor;
        }
      }
      return;
    }
    // Once the opener is chosen, build the exact full-song catalog for rotation.
    if (!g_queue.Idle()) return;
    g_catalog_io_allowed = true;
    g_queue.Request(kCatalogJob);
    return;
  }
  if (!g_queue.Idle()) return;
  if (g_next_package == g_packages.size()) g_session.DiscoveryComplete();
  g_session.PlanAhead(g_rng);
  RetireColdLocked();
  if (g_cache.Full()) return;  // backpressure while retired streams still hold Files
  if (g_nav_target != rb_blitz::shell_music::kNoIndex) {
    const auto id = g_session.SongAt(g_nav_target);
    const auto package = g_session.Package(id);
    if (g_session.Usable(id) && !PackageReady(package)) { g_queue.Request(package, true); return; }
  }
  // The immediate successor has priority over previous/history cache warming.
  const auto next = g_session.NextPosition();
  if (next != rb_blitz::shell_music::kNoIndex) {
    const auto package = g_session.Package(g_session.SongAt(next));
    if (!PackageReady(package)) { g_queue.Request(package, true); return; }
  }
  for (size_t package : WarmPackagesLocked()) {
    if (!g_session.PackageBlocked(package) && !PackageReady(package)) {
      g_queue.Request(package);
      return;
    }
  }
  if (!g_native_discovery.empty()) {
    const auto package = g_native_discovery.front();
    if (g_queue.Request(package)) {
      g_native_discovery.pop_front();
      if (g_packages.empty() && !g_opening_selected && !g_probed_scanned_package &&
          g_session.Cursor() == rb_blitz::shell_music::kNoIndex) {
        g_probing_package = package;
        g_probed_scanned_package = true;
      }
    }
    return;
  }
  if (g_session.NeedsDiscovery() && g_next_package < g_packages.size()) {
    if (g_queue.Request(g_next_package)) ++g_next_package;
  }
}

// The title's own pool entries, as the panel's own loader spells them (`sprintf("sfx/shell/%s")`
// over the three `shellmusic_N` entries of config/synth.dtb). Handing one of these back is how the
// menu gets distinct music once the rotation has run out instead of a loop of one song.
constexpr const char* kTitleTracks[] = {"sfx/shell/samples/shellmusic_1",
                                        "sfx/shell/samples/shellmusic_2",
                                        "sfx/shell/samples/shellmusic_3"};

// Retire the stream a ShellMusic currently holds, the way the engine's own Start does
// (0x82758C08): the stream's own destructor with the "remove from the pool" flag, the field
// cleared, then StopStreams. The rotation uses this when handing over to its next track.
void RetireStreamOnGuest(uint8_t* base, PPCContext& parent, uint32_t music) {
  g_nav_paused_stream = 0;
  const uint32_t old_stream = LoadBe32(base, music + kStreamOffset);
  if (old_stream == 0) {
    return;
  }
  {
    PPCContext destroy(parent);
    destroy.r3.u32 = old_stream;
    destroy.r4.u32 = 1;
    const uint32_t destructor = LoadBe32(base, LoadBe32(base, old_stream));
    CallMusicGuest(rex::ppc::ResolveFunction(destructor), destroy, base, "retire");
  }
  std::memset(rex::memory::GuestPtr<uint8_t*>(base, music + kStreamOffset), 0, 4);
  PPCContext stop(parent);
  stop.r3.u32 = music;
  CallMusicGuest(__imp__sub_827583F8, stop, base, "stop streams");
}

// Hand `path` to the same ShellMusic the menu is polling, with the Load arguments the panel chose
// for its own pool entry. Runs on the guest thread from inside the poll and takes no lock while
// calling into the guest. `loop` is the panel's own `loop` argument (Load stores it into
// `ShellMusic+48`, and Start turns it into the stream's own jump at 0x82758D64): off for a DLC
// song, which must end so the rotation can advance, on for a title fallback, which loops exactly
// as the title's own music does.
void LoadOnGuest(uint8_t* base, PPCContext& parent, uint32_t music, uint32_t buffer,
                 const std::string& path, bool loop) {
  // This handoff starts music; the StopStreams cleanup inside Start (0x82758C28) must not be
  // mistaken for the game letting the track go.
  const bool was_setting_up = g_setting_up_music;
  g_setting_up_music = true;
  // Load only changes the source. It does NOT replace the active stream. Dispose of that
  // stream through its own destructor before loading/starting another song, as Start does
  // when stopped (0x82758C08). Otherwise every logged "next" song is still the old audio.
  RetireStreamOnGuest(base, parent, music);
  std::memcpy(rex::memory::GuestPtr<uint8_t*>(base, buffer), path.c_str(), path.size() + 1);
  PPCContext call(parent);
  call.r3.u32 = music;               // this
  call.r4.u32 = buffer;              // filename
  call.f1.f64 = g_gain;              // volume, the one the panel passed
  call.r6.u64 = g_scale_pan;         // preserve the panel's pan scaling
  call.r7.u64 = loop ? 1 : 0;        // the panel's own loop flag (Load stores it at +48)
  // A cold library may have skipped the initial substitution while its mount
  // was pending. Every deferred library Load must select file streaming too.
  if (!loop) *rex::memory::GuestPtr<uint8_t*>(base, music + 60) = 0;
  CallMusicGuest(__imp__sub_82757F50, call, base, "load");
  *rex::memory::GuestPtr<uint8_t*>(base, music + 48) = loop ? 1 : 0;  // same field, read back
  PPCContext start(parent);
  start.r3.u32 = music;
  CallMusicGuest(__imp__sub_82758B98, start, base, "start");
  {
    std::lock_guard lock(g_mutex);
    g_stream_song = !loop && g_pending_index >= 0 ? size_t(g_pending_index)
                                                 : rb_blitz::shell_music::kNoIndex;
  }
  g_title_index = -1;
  if (loop) for (int i = 0; i < 3; ++i) if (path == kTitleTracks[i]) g_title_index = i;
  g_pos = 0;
  g_nav_age.Reset();
  g_track_started_at = PlaybackNow();
  g_heartbeat_at = std::chrono::steady_clock::now();
  g_playback.Begin(PlaybackMilliseconds(g_track_started_at));
  g_setting_up_music = was_setting_up;
}

// Retire the old stream and wait silently when a uniformly selected source is
// still being prepared. Library mode never hands playback to a title track.
void WaitForLibrary(uint8_t* base, PPCContext& parent, uint32_t music) {
  RetireStreamOnGuest(base, parent, music);
  g_watch = g_watch_title = false;
  g_waiting_for_pool = true;
  g_playback.Stop();
  g_playing_name.clear();
  std::lock_guard lock(g_mutex);
  g_stream_song = rb_blitz::shell_music::kNoIndex;
  g_current_index = g_pending_index = -1;
  g_play_selection.Stop();
}

// Retire the old stream and start the next distinct song.
void StartNextTrack(uint8_t* base, PPCContext& parent, uint32_t music) {
  std::string path;
  uint32_t buffer = 0;
  bool new_pass = false;
  {
    std::lock_guard<std::mutex> lock(g_mutex);
    const auto old_pass = g_session.Cursor() == rb_blitz::shell_music::kNoIndex ? 0
        : g_session.Playlist()[g_session.Cursor()].pass;
    path = NextPathLocked();
    new_pass = g_session.Cursor() != rb_blitz::shell_music::kNoIndex &&
               g_session.Playlist()[g_session.Cursor()].pass != old_pass;
    if (!path.empty() && !g_buffers.empty()) {
      buffer = g_buffers[g_buffer_next];
      g_buffer_next = (g_buffer_next + 1) % g_buffers.size();
    }
    g_playing_name = g_pending_index >= 0
        ? rb_blitz::shell_music::PoolSongKey(g_session.Sources()[g_pending_index]) : std::string();
  }
  if (path.empty() || buffer == 0 || path.size() + 1 > kBufferBytes) {
    WaitForLibrary(base, parent, music);
    return;
  }
  g_waiting_for_pool = false;
  g_watch = true;
  g_watch_title = false;
  REXLOG_INFO("shell_music: playing \"{}.mogg\" next (R9), handed over "
              "{} ms after the seam{}",
              path, MillisecondsSince(g_seam_at),
              new_pass ? std::format(", opening a new pass over the {} song(s) of the pool",
                                     g_session.Sources().size())
                       : std::string());
  LoadOnGuest(base, parent, music, buffer, path, /*loop=*/false);
}

// A candidate whose load failed: it sits out the rest of this rotation, the menu gets the next
// song, and a run of failures ends the rotation for this boot rather than spinning on it.
void NoteFailedCandidate(uint8_t* base, PPCContext& parent, uint32_t music) {
  std::string failed;
  {
    std::lock_guard<std::mutex> lock(g_mutex);
    failed = g_playing_name;
    if (!failed.empty()) {
      if (g_pending_index >= 0) g_session.Failed(size_t(g_pending_index));
      g_playing_name.clear();
    }
    g_play_selection.Failed(g_pending_index);
    g_current_index = -1;
  }
  REXLOG_WARN("shell_music: \"{}\" failed to start or stopped advancing ({} ms since start); "
              "it sits out the rest of this rotation (R9)",
              failed, PlaybackMillisecondsSince(g_track_started_at));
  // A single startup candidate can fail before the post-A cache-loading event.
  // Start bounded recovery preparation now instead of waiting for that event.
  rb_blitz::shell_music::StartQueuedPool();
  g_watch = true;
  StartNextTrack(base, parent, music);
}

// Retail StandardStream's slot 7 (0x823E3FD8) pauses every channel through
// 0x823E96B0 and sets state 5; slot 6 (0x823E4808) resumes through 0x823E9640.
// ShellMusic's poll would immediately call Play again (0x827588A0), so the Play
// hook below preserves an explicitly paused stream. State 4 is not this seam.
// Owner listening confirmation and rb_blitz_367.log prove pause across 7.3 s
// with a frozen cursor and same-stream/same-position resume (2026-10-26).
void PublishNavigator(uint8_t* base, uint32_t music) {
  using namespace rb_blitz::shell_music;
  if (!g_navigation_enabled || music != g_music) return;
  PlaybackUpdate update;
  const bool source = music && (g_watch || g_watch_title) && !g_closing;
  const bool available = source &&
      rb_blitz::input::HostInputFocused() &&
      !rb_blitz::input::capture::Armed() && !rb_blitz::input::SystemUIActive() &&
      !rb_blitz::graphics::GraphicsLoadingPending();
  if (source) {
    const auto stream = LoadBe32(base, music + kStreamOffset);
    const auto state = stream ? LoadBe32(base, stream + 20) : 0;
    const auto position = stream ? LoadBe32(base, stream + kPositionOffset) : 0;
    const bool paused = stream && stream == g_nav_paused_stream && state == 5;
    if (paused) g_nav_age.Hold(stream, position);
    else g_nav_age.Observe(stream, state == 3, position);
    update.state = paused ? TransportState::kPaused :
        state == 3 && position > 0 ? TransportState::kPlaying : TransportState::kLoading;
    update.capabilities = {true, true, paused || (state == 3 && position > 0)};
    std::lock_guard lock(g_mutex);
    if (g_watch && g_pending_index >= 0) {
      const auto id = size_t(g_pending_index);
      const auto& song = g_session.Sources()[id];
      update.track = {g_session.Package(id) == kBasePackage ? MusicSource::kBaseGame : MusicSource::kDlc,
                      id, PoolSongKey(song), song.title, song.artist, song.artwork_locator, song.album};
      if (update.track.title.empty()) update.track.title = update.track.key;
    } else if (g_title_index >= 0) {
      update.track = {MusicSource::kTitle, size_t(g_title_index), kTitleTracks[g_title_index],
                     rb_blitz::localization::Format("recomp.music.menu_track", g_title_index + 1), std::string(rb_blitz::localization::Text("recomp.music.unknown_artist")), {}};
    }
    if (update.track.source != MusicSource::kNone) {
      auto position = g_session.NextPosition();
      while (position != kNoIndex && update.up_next.size() < MusicSession::kAhead) {
        const auto id = g_session.SongAt(position);
        const auto& song = g_session.Sources()[id];
        update.up_next.push_back({
            !g_enabled ? rb_blitz::localization::Format("recomp.music.menu_track", id + 1)
                       : song.title.empty() ? PoolSongKey(song) : song.title,
            song.artist});
        position = g_session.FindUsablePosition(position + 1);
      }
    }
  }
  NowPlaying().Publish(g_nav_epoch, std::move(update), available);
}

void FinishNavigator(nav::CompletionStatus status, const std::string& reason = {}) {
  if (g_nav_request) {
    REXLOG_INFO("music_nav: request {} {} ({})", g_nav_request->id,
                status == nav::CompletionStatus::kApplied ? "applied" : "ended", reason);
    rb_blitz::shell_music::NowPlaying().Complete(*g_nav_request, status, reason);
  }
  g_nav_request.reset();
  g_nav_target = rb_blitz::shell_music::kNoIndex;
  g_nav_started = false;
  g_nav_title_target = -1;
}

void ApplyNavigatorCommand(uint8_t* base, PPCContext& ctx, uint32_t music) {
  using namespace rb_blitz::shell_music;
  if (g_closing) {
    FinishNavigator(nav::CompletionStatus::kCancelled, "shutdown");
    return;
  }
  if (!g_navigation_enabled || music != g_music || !(g_watch || g_watch_title)) return;
  const bool blocked = !rb_blitz::input::HostInputFocused() ||
                       rb_blitz::input::capture::Armed() || rb_blitz::input::SystemUIActive() ||
                       rb_blitz::graphics::GraphicsLoadingPending();
  if (blocked) {
    FinishNavigator(nav::CompletionStatus::kCancelled, "input/loading owner changed");
    NowPlaying().SetAvailable(false);
    return;
  }
  if (g_nav_request && g_nav_request->producer != nav::Producer::kControlsPage &&
      !rb_blitz::input::MainMenuMusicInputAvailable()) {
    FinishNavigator(nav::CompletionStatus::kCancelled, "main menu left before handoff");
    return;
  }
  if (!g_nav_request) {
    g_nav_request = nav::Take();
    if (!g_nav_request) return;
    if (g_nav_request->producer != nav::Producer::kControlsPage &&
        !rb_blitz::input::MainMenuMusicInputAvailable()) {
      FinishNavigator(nav::CompletionStatus::kCancelled, "main menu left before execution");
      return;
    }
    if (g_nav_request->command == nav::Command::kPlayPause) {
      const auto stream = LoadBe32(base, music + kStreamOffset);
      const auto state = stream ? LoadBe32(base, stream + 20) : 0;
      const bool resume = stream && stream == g_nav_paused_stream && state == 5;
      if (!stream || (!resume && state != 3)) {
        FinishNavigator(nav::CompletionStatus::kFailed, "native pause unavailable for this stream");
        return;
      }
      PPCContext call(ctx);
      call.r3.u32 = stream;
      const auto position = LoadBe32(base, stream + kPositionOffset);
      if (resume) {
        g_nav_age.Hold(stream, position);
        CallMusicGuest(__imp__sub_823E4808, call, base, "resume");
        if (LoadBe32(base, stream + 20) == 3) g_nav_paused_stream = 0;
      } else {
        CallMusicGuest(sub_823E3FD8, call, base, "pause");
        if (LoadBe32(base, stream + 20) == 5) g_nav_paused_stream = stream;
        g_nav_pause_position = LoadBe32(base, stream + kPositionOffset);
        g_nav_pause_log_at = std::chrono::steady_clock::now();
      }
      g_playback.DeferWatchdog(PlaybackMilliseconds());
      const auto after = LoadBe32(base, stream + 20);
      REXLOG_INFO("music_nav: {} stream {:08X} state {} -> {} samples {} -> {} pause_samples {}",
                  resume ? "resume" : "pause", stream, state, after, position,
                  LoadBe32(base, stream + kPositionOffset), g_nav_pause_position);
      PublishNavigator(base, music);
      const bool applied = after == (resume ? 3u : 5u);
      FinishNavigator(applied ? nav::CompletionStatus::kApplied : nav::CompletionStatus::kFailed,
                      applied ? (resume ? "native resume" : "native pause") : "native pause transition failed");
      return;
    }
    const auto stream = LoadBe32(base, music + kStreamOffset);
    const auto position = stream ? LoadBe32(base, stream + kPositionOffset) : 0;
    g_nav_age.Observe(stream, stream && LoadBe32(base, stream + 20) == 3, position);
    const auto samples = g_nav_request->previous_step_back ? 0 : g_nav_age.samples();
    std::lock_guard lock(g_mutex);
    g_session.PlanAhead(g_rng);
    g_nav_target = g_nav_request->command == nav::Command::kNext ? g_session.NextPosition()
                                                               : g_session.PreviousPosition(samples);
    REXLOG_INFO("music_nav: request {} action {} raw_position {} elapsed_samples {} cursor {} target {}",
                g_nav_request->id, int(g_nav_request->command), position, samples,
                g_session.Cursor(), g_nav_target);
    // A temporary native fallback is audible, but is not an entry in the DLC
    // history. Restart that source after five seconds; before five, return to
    // the last DLC entry rather than skipping another entry backward.
    if (g_enabled && g_watch_title && g_nav_request->command == nav::Command::kPrevious) {
      if (samples >= nav::kRestartSamples || g_session.Cursor() == kNoIndex) {
        g_nav_title_target = g_title_index;
        g_nav_target = kNoIndex;
      } else {
        g_nav_target = g_session.Cursor();
      }
    }
  }
  if (g_nav_started) return; // confirmation follows observation of the new stream
  std::string path;
  uint32_t buffer = 0;
  {
    std::lock_guard lock(g_mutex);
    if (g_nav_title_target >= 0) {
      path = kTitleTracks[g_nav_title_target];
    } else {
      if (g_nav_target == kNoIndex && g_nav_request->command == nav::Command::kNext) {
        g_session.PlanAhead(g_rng);
        g_nav_target = g_session.NextPosition();
        if (g_nav_target == kNoIndex && !g_session.DiscoveryFinished()) {
          SchedulePreparationLocked();
          return;
        }
      }
      if (g_nav_target == kNoIndex) {
        FinishNavigator(nav::CompletionStatus::kFailed, "no successor ready in the session");
        return;
      }
      const auto id = g_session.SongAt(g_nav_target);
      if (!g_session.Usable(id)) {
        FinishNavigator(nav::CompletionStatus::kFailed, "target package unavailable");
        return;
      }
      if (g_enabled && !PackageReady(g_session.Package(id))) {
        SchedulePreparationLocked();
        return; // keep audible track, metadata and cursor while a cold target remounts
      }
      const auto& song = g_session.Sources()[id];
      path = g_enabled ? SourcePath(song) : song.stream;
    }
    if (g_buffers.empty()) {
      FinishNavigator(nav::CompletionStatus::kFailed, "no guest path buffer");
      return;
    }
    if (path.size() + 1 > kBufferBytes) {
      FinishNavigator(nav::CompletionStatus::kFailed, "source path too long");
      return;
    }
    buffer = g_buffers[g_buffer_next];
    g_buffer_next = (g_buffer_next + 1) % g_buffers.size();
    if (g_nav_title_target < 0) {
      g_session.Skipped();
      g_session.Select(g_nav_target);
    }
    g_pending_index = g_enabled && g_nav_title_target < 0 ? int(g_session.SongAt(g_nav_target)) : -1;
    g_current_index = -1;
    g_play_selection.Skipped(g_pending_index, NowMs());
    g_playing_name = g_pending_index >= 0 ? PoolSongKey(g_session.Sources()[g_pending_index]) : path;
  }
  const bool title_track = !g_enabled || g_nav_title_target >= 0;
  g_watch = !title_track;
  g_watch_title = title_track;
  g_waiting_for_pool = false;
  g_nav_started = true;
  REXLOG_INFO("music_nav: request {} loading {} (cursor {})", g_nav_request->id, path, g_nav_target);
  g_nav_start_at_zero = true;
  LoadOnGuest(base, ctx, music, buffer, path, title_track);
  g_nav_start_at_zero = false;
}

  // The path the title is about to stream is one of its own three pool entries; give it
// one of the bundled or loaded DLC songs instead. Anything else - a path that is not the shell
// music pool's - is left exactly as it is.
bool SubstituteFilename(uint8_t* base, PPCContext& ctx) {
  const auto requested = ctx.r4.u32 ? rex::memory::GuestPtr<const char*>(base, ctx.r4.u32) : nullptr;
  const bool shell_source = requested &&
      std::strncmp(requested, kShellMusicPrefix, kShellMusicPrefixSize) == 0;
  if (shell_source) {
    if (g_music != ctx.r3.u32 || !g_menu_music_enabled)
      g_default_title_memory_mode = *rex::memory::GuestPtr<uint8_t*>(base, ctx.r3.u32 + 60);
    ApplyMusicSettingsOnGuest(base, ctx, true);
    if (!g_menu_music_enabled)
      *rex::memory::GuestPtr<uint8_t*>(base, ctx.r3.u32 + 60) = g_default_title_memory_mode;
    for (int i = 0; i < 3; ++i) {
      if (requested == std::string_view(kTitleTracks[i])) g_default_title_index = i;
    }
    g_music = ctx.r3.u32;
    g_shell_source_loaded = true;
    g_gain = ctx.f1.f64;
    g_scale_pan = ctx.r6.u64;
  }
  // Take a completed selected mount without waiting for it. A cold/slow DLC
  // package must never hold the splash screen behind disk I/O, and a ready
  // bundled source must never replace the song selected from the full catalog.
  if (shell_source && g_menu_music_enabled) rb_blitz::shell_music::PublishQueuedPool(true);
  if (g_navigation_enabled && shell_source) {
    FinishNavigator(nav::CompletionStatus::kCancelled, "native source changed");
    g_nav_paused_stream = 0;
    g_nav_epoch = rb_blitz::shell_music::NowPlaying().Reset();
    g_music = ctx.r3.u32;
    g_gain = ctx.f1.f64;
    g_scale_pan = ctx.r6.u64;
    g_nav_age.Reset();
    g_title_index = -1;
    for (int i = 0; i < 3; ++i) if (requested == std::string_view(kTitleTracks[i])) g_title_index = i;
  }
  if (!g_enabled || g_buffers.empty()) {
    if (g_menu_music_enabled && shell_source) {
      g_music = ctx.r3.u32;
      g_watch = g_watch_title = false;
      g_waiting_for_pool = true;
      REXLOG_WARN("shell_music: Library selected without a usable source; waiting silently");
      return true;
    }
    return false;
  }
  const uint32_t filename = ctx.r4.u32;
  if (filename == 0) {
    return false;
  }
  const char* asked = rex::memory::GuestPtr<const char*>(base, filename);
  if (asked == nullptr || std::strncmp(asked, kShellMusicPrefix, kShellMusicPrefixSize) != 0) {
    return false;
  }

  std::string path;
  uint32_t buffer = 0;
  {
    std::lock_guard<std::mutex> lock(g_mutex);
    path = NextPathLocked();
    buffer = g_buffers[g_buffer_next];
    g_buffer_next = (g_buffer_next + 1) % g_buffers.size();
  }
  if (path.empty()) {
    // A warm catalog's chosen song or a cold catalog's random opening package
    // can still be loading. Keep the menu silent until its mount is ready.
    g_music = ctx.r3.u32;
    g_gain = ctx.f1.f64;
    g_scale_pan = ctx.r6.u64;
    g_pos = 0;
    g_watch = false;
    g_watch_title = false;
    g_waiting_for_pool = true;
    g_heartbeat_at = std::chrono::steady_clock::now();
    g_track_started_at = PlaybackNow();
    REXLOG_INFO("shell_music: waiting silently for the library's first random song");
    return true;
  }
  if (path.size() + 1 > kBufferBytes) {
    g_music = ctx.r3.u32;
    g_watch = g_watch_title = false;
    g_waiting_for_pool = true;
    REXLOG_WARN("shell_music: selected library path exceeds guest buffer; waiting silently");
    return true;
  }
  std::memcpy(rex::memory::GuestPtr<uint8_t*>(base, buffer), path.c_str(), path.size() + 1);
  ctx.r4.u32 = buffer;
  // Remember the object and the arguments the panel chose: the poll hook starts every
  // later track of the rotation the same way, when the song it started comes round again.
  g_music = ctx.r3.u32;
  // Stream the library song from its file, with no native jump back to its beginning. The retail
  // shell player otherwise buffers and loops one source indefinitely (0x82758D64).
  *rex::memory::GuestPtr<uint8_t*>(base, g_music + 60) = 0;
  ctx.r7.u64 = 0;
  g_gain = ctx.f1.f64;
  g_scale_pan = ctx.r6.u64;
  g_pos = 0;
  size_t pool_size = 0;
  int index = -1;
  {
    std::lock_guard<std::mutex> lock(g_mutex);
    g_playing_name = rb_blitz::shell_music::PoolSongKey(g_session.Sources()[g_pending_index]);
    pool_size = g_session.Sources().size();
    index = g_pending_index;
  }
  g_track_started_at = PlaybackNow();
  g_seam_at = g_heartbeat_at = std::chrono::steady_clock::now();
  g_playback.Stop();  // Load only stages a path; Start arms the startup watchdog.
  g_watch = true;
  g_watch_title = false;
  REXLOG_INFO("shell_music: the main menu asked for \"{}\"; playing \"{}.mogg\" instead (R9) "
              "(pool {} of {})",
              asked, path, index, pool_size);
  return false;
}

}  // namespace

namespace rb_blitz::shell_music {

void PrepareBootCatalog(const std::filesystem::path& cache_path) {
  if (!rb_blitz::settings::title::enhancements_menu_dlc_songs.Get() || g_boot_catalog_job) return;
  std::error_code ec;
  if (!std::filesystem::is_regular_file(cache_path, ec) || ec) return;
  g_boot_catalog_job.emplace(BootCatalogJob{
      cache_path,
      std::async(std::launch::async, [cache_path] { return PrevalidateCatalog(cache_path); }).share()});
  REXLOG_INFO("shell_music: validating saved song catalog during graphics setup");
}

ui::music::ArtRead ReadArtwork(const ui::music::ArtTag& tag, std::vector<uint8_t>* bytes) {
  using ui::music::ArtRead;
  const auto snapshot = NowPlaying().ReadSnapshot();
  if (!bytes || !snapshot.available || tag.epoch != snapshot.epoch ||
      tag.song != snapshot.playback.track.song || tag.key != snapshot.playback.track.artwork_key)
    return ArtRead::kMissing;
  std::unique_ptr<rex::filesystem::IFile> file;
  size_t size = 0;
  uint64_t offset = 0;
  {
    std::lock_guard lock(g_mutex);
    if (g_closing || !g_navigation_enabled || !g_file_system || tag.song >= g_session.Sources().size())
      return ArtRead::kMissing;
    const auto& source = g_session.Sources()[tag.song];
    if (source.artwork_locator != tag.key) return ArtRead::kMissing;
    std::string path;
    if (g_session.Package(tag.song) == kBasePackage) {
      const auto slice = FindBaseRecord(source.artwork_locator);
      path = slice.part; size = slice.size; offset = slice.offset;
    } else {
      auto* resident = g_cache.Get(g_session.Package(tag.song));
      if (!resident) return ArtRead::kDeferred;
      path = rex::string::utf8_join_guest_paths(resident->path, source.artwork_locator);
      const auto entry = g_file_system->Stat(path);
      if (entry) size = static_cast<size_t>(entry->size);
    }
    if (path.empty() || !size || size > 2*1024*1024) return ArtRead::kMissing;
    auto opened = g_file_system->Open(path, {});
    if (!opened) return ArtRead::kMissing;
    file = std::move(opened->file);
  }
  // The SDK file pins its provider and its accounting prevents cold retirement during I/O.
  bytes->resize(size);
  const auto read = file->Read(*bytes, offset);
  return read && *read == size ? ArtRead::kReady : ArtRead::kMissing;
}

static void EnableLibraryPool(bool from_boot) {
  if (!g_file_system || !g_mount_diagnostics || g_buffers.empty()) return;
  {
    std::lock_guard lock(g_mutex);
    if (!g_library_initialized) {
      // Metadata is cheap to reuse, whereas opening every container competes with
      // startup reads. A complete catalog also gives merged-pack songs equal odds.
      auto saved_catalog = from_boot ? TryLoadBootCatalog(g_catalog_path, g_packages) : std::nullopt;
      // No current packages means no saved DLC records can affect this boot's pool.
      g_catalog_preload_pending = !saved_catalog && !g_packages.empty();
      auto catalog = std::make_shared<MusicCatalog>();
      if (saved_catalog) {
        *catalog = std::move(*saved_catalog);
      } else {
        catalog->reserve(g_packages.size());
        for (const auto& package : g_packages) catalog->push_back({package, {}, {}});
        REXLOG_INFO("shell_music: saved catalog validation is still pending; "
                    "the music worker will publish it without holding guest launch");
      }
      size_t cached = 0;
      for (size_t i = 0; i < catalog->size(); ++i) {
        if (!(*catalog)[i].identity) continue;
        auto songs = (*catalog)[i].songs;
        for (auto& song : songs) song.alias = std::format("menumusic{}", i);
        DiscoverSessionSongs(i, std::move(songs));
        ++cached;
      }
      g_session.RequireCompleteDiscovery();
      if (cached == g_packages.size()) {
        g_next_package = g_packages.size();
        g_session.DiscoveryComplete();
      } else {
        if (from_boot) {
          std::vector<std::filesystem::path> pending;
          pending.reserve(catalog->size() - cached);
          for (const auto& package : *catalog)
            if (!package.identity) pending.push_back(package.path);
          BootMusicHandoff().Start(pending);
        }
        g_catalog_pending = std::move(catalog);
        g_opening_packages.resize(g_packages.size());
        std::iota(g_opening_packages.begin(), g_opening_packages.end(), size_t{0});
        std::shuffle(g_opening_packages.begin(), g_opening_packages.end(), g_rng);
      }
      REXLOG_INFO("shell_music: catalog reused {}/{} packages; {} need background metadata reads",
                  cached, g_packages.size(), g_packages.size() - cached);
      g_library_initialized = true;
    }
    g_enabled = true;
  }
  StartQueuedPool();
}

void QueueMusicSettings(bool library, bool navigation, bool player) {
  g_music_settings.store((library ? kLibraryMusic : 0) | (navigation ? kMusicNavigation : 0) |
                         (player ? kMusicPlayer : 0), std::memory_order_release);
}

bool NavigationEnabled() {
  constexpr unsigned required = kLibraryMusic | kMusicNavigation;
  return (g_music_settings.load(std::memory_order_acquire) & required) == required;
}

bool MusicPlayerEnabled() {
  constexpr unsigned required = kLibraryMusic | kMusicPlayer;
  return (g_music_settings.load(std::memory_order_acquire) & required) == required;
}

void Configure(rex::kernel::TitleRuntime* runtime, const std::filesystem::path& game_data_root) {
  DrainQueuedPool();
  g_queue.Reset();
  g_queue_started = false;
  g_ready_package.reset();
  g_catalog_pending.reset();
  g_cache = {};
  g_mounts.clear();
  g_session = {};
  g_base_archive = {};
  g_packages.clear();
  g_visibility_identities.clear();
  g_native_paths.clear();
  g_native_packages.clear();
  g_native_discovery.clear();
  g_next_package = 0;
  g_buffers.clear();
  g_buffer_next = 0;
  g_music = 0;
  g_shell_source_loaded = false;
  g_watch = g_watch_title = false;
  g_nav_request.reset();
  g_nav_target = rb_blitz::shell_music::kNoIndex;
  g_nav_started = false;
  g_nav_age = {};
  g_playback.Stop();
  g_file_system = nullptr;
  g_mount_diagnostics = REX_INTERFACE(rex::filesystem::IMountDiagnostics);
  {
    std::lock_guard lock(g_mutex);
    g_configured = true;
    g_closing = false;
  }
  (void)game_data_root;
  REXLOG_INFO("shell_music: rolling session: async startup package, {} upcoming and {} recent "
              "songs warm, at most {} resident packages",
              rb_blitz::shell_music::MusicSession::kAhead,
              rb_blitz::shell_music::MusicSession::kBehind,
              rb_blitz::shell_music::MusicSession::kResidentLimit);
  const std::string legacy_note = rb_blitz::settings::menu_compat::LegacyPoolCountNote(
      rb_blitz::settings::title::enhancements_menu_dlc_song_count.Get());
  if (!legacy_note.empty()) {
    REXLOG_WARN("shell_music: {}", legacy_note);
  }
  QueueMusicSettings(rb_blitz::settings::title::enhancements_menu_dlc_songs.Get(),
                     rb_blitz::settings::title::enhancements_background_music_nav.Get(),
                     rb_blitz::settings::title::enhancements_music_player.Get());
  g_navigation_enabled = NavigationEnabled() || MusicPlayerEnabled();
  g_music_fault_base.store(runtime && runtime->IsLoaded()
      ? reinterpret_cast<uintptr_t>(runtime->GetMembase().GetBase()) : 0,
      std::memory_order_relaxed);
#if defined(_WIN32) && !defined(RB_BLITZ_XBOX_UWP)
  if (g_music_fault_base.load(std::memory_order_relaxed)) {
    static const auto handler = AddVectoredExceptionHandler(1, LogMusicFault);
    REXLOG_INFO("music_nav: native fault trace {}", handler ? "installed" : "unavailable");
  }
#endif
  g_nav_pause_trace = rb_blitz::settings::title::background_music_nav_pause_trial.Get();
  g_nav_paused_stream = 0;
  g_nav_epoch = rb_blitz::shell_music::NowPlaying().Reset();
  g_nav_probe = rb_blitz::settings::title::background_music_nav_probe.Get();
  g_nav_probe_delay = rb_blitz::settings::title::background_music_nav_probe_delay.Get();
  if (runtime && runtime->IsLoaded()) {
    for (size_t i = g_buffers.size(); i < kBufferCount; ++i) {
      const auto address = runtime->GetGuestHeap().SystemHeapAlloc(static_cast<uint32_t>(kBufferBytes), 0x20);
      if (!address) break;
      g_buffers.push_back(address);
    }
  }
  if (g_buffers.empty()) g_navigation_enabled = false;
  g_menu_music_enabled = rb_blitz::settings::title::enhancements_menu_dlc_songs.Get();
  // The index only means something for this boot's pool, and this is the one place the pool is
  // built: a fresh boot has no current track until the panel picks one.
  g_current_index = -1;
  g_pending_index = -1;
  g_waiting_for_pool = false;
  g_nav_title_target = -1;
  g_title_index = -1;
  g_opening_packages.clear();
  g_opening_cursor = 0;
  g_opening_selected = false;
  g_probed_scanned_package = false;
  g_probing_package.reset();
  g_play_selection.Stop();
  g_library_initialized = false;
  g_enabled = false;
  g_catalog_path = REX_PATHS().cache_root.Get() / "menu_music_catalog.cache";
  g_default_title_index = 0;
  g_default_title_memory_mode = 0;
  if (runtime && runtime->IsLoaded()) {
    g_file_system = &runtime->GetFileSystem();
    // Base metadata is also used by song management. Keep its in-memory streams ready for a live enable.
    DiscoverBaseSongs(g_mount_diagnostics && !g_buffers.empty());
    g_packages = rb_blitz::dlc::BootCandidatePackagePaths();
  }
  if (g_menu_music_enabled) EnableLibraryPool(true);
}

void QueueScannedLibraryPaths(std::vector<std::filesystem::path> paths, bool complete) {
  std::lock_guard lock(g_mutex);
  if (complete) {
    g_pending_native_paths = std::move(paths);
    g_pending_native_additions.clear();
  } else {
    g_pending_native_additions.insert(g_pending_native_additions.end(),
        std::make_move_iterator(paths.begin()), std::make_move_iterator(paths.end()));
  }
}

std::set<size_t> MenuPackageIndices(const std::filesystem::path& path) {
  std::set<size_t> packages;
  for (size_t i = 0; i < g_packages.size(); ++i)
    if (g_packages[i] == path) packages.insert(i);
  if (auto found = g_native_packages.find(path); found != g_native_packages.end())
    packages.insert(found->second);
  return packages;
}

bool PackageHasMenuSelection(const std::set<size_t>& packages) {
  const auto belongs = [&](size_t song) {
    return song < g_session.Sources().size() && packages.contains(g_session.Package(song));
  };
  return belongs(g_stream_song) || belongs(size_t(g_current_index)) ||
         belongs(size_t(g_pending_index)) || belongs(size_t(g_play_selection.Query(NowMs())));
}

std::string PreparePackageDeletion(const std::filesystem::path& path) {
  std::lock_guard lock(g_mutex);
  const auto packages = MenuPackageIndices(path);
  if (PackageHasMenuSelection(packages))
    return std::string(rb_blitz::localization::Text("recomp.library.manage.package_playing"));
  std::lock_guard prepare_lock(g_package_prepare_mutex);
  if (g_preparing_paths.contains(path)) return std::string(rb_blitz::localization::Text("recomp.library.manage.package_reading"));
  for (const auto package : packages) {
    if (!g_cache.RetirePackage(package, UnmountPackageLocked))
      return std::string(rb_blitz::localization::Text("recomp.library.manage.package_preview"));
  }
  g_deleting_paths.insert(path);
  BootMusicHandoff().Stop();
  return {};
}

void FinishPackageDeletion(const std::filesystem::path& path, bool changed) {
  std::lock_guard lock(g_mutex);
  std::lock_guard prepare_lock(g_package_prepare_mutex);
  if (changed) {
    const auto packages = MenuPackageIndices(path);
    g_session.RetirePackages(packages);
    if (g_probing_package && packages.contains(*g_probing_package)) g_probing_package.reset();
    std::erase_if(g_native_discovery, [&](size_t index) { return packages.contains(index); });
  } else {
    g_deleting_paths.erase(path);
  }
}

bool MenuMusicEnabled() {
  return (g_music_settings.load(std::memory_order_acquire) & kLibraryMusic) != 0;
}

void StartQueuedPool() {
  std::lock_guard lock(g_mutex);
  if (!g_enabled || g_closing || g_queue_started) return;
  g_queue_started = true;
  const auto preload = g_boot_catalog_job && g_boot_catalog_job->path == g_catalog_path
      ? g_boot_catalog_job->result : std::shared_future<PrevalidatedCatalog>{};
  g_queue.Start([packages = g_packages, catalog = g_catalog_pending,
                 catalog_path = g_catalog_path, catalog_cursor = size_t{0}, preload,
                 measure = diag::dlc_timing::Enabled(), catalog_reads = size_t{0},
                 catalog_shared_hits = size_t{0}, catalog_ms = 0.0,
                 demand_reads = size_t{0}, demand_ms = 0.0]
                (size_t index) mutable -> std::optional<PreparedPackage> {
    if (index == kPreloadJob) {
      PreparedPackage completed;
      const auto started = measure ? std::chrono::steady_clock::now()
                                   : std::chrono::steady_clock::time_point{};
      completed.catalog = std::make_shared<MusicCatalog>(
          LoadBootCatalogOnWorker(catalog_path, packages, preload));
      if (measure) {
        const auto hits = std::ranges::count_if(*completed.catalog, [](const auto& record) {
          return record.identity.has_value();
        });
        REXLOG_INFO("dlc_timing: menu_music_preload packages={} cache_hits={} elapsed_ms={:.3f}",
                    completed.catalog->size(), hits,
                    diag::dlc_timing::Milliseconds(std::chrono::steady_clock::now() - started));
      }
      completed.catalog_preload = true;
      return completed;
    }
    if (index == kCatalogJob && catalog) {
      const auto started = std::chrono::steady_clock::now();
      size_t reads = 0;
      size_t handled = 0;
      auto& handoff = BootMusicHandoff();
      for (; catalog_cursor < catalog->size() && handled < 8; ++catalog_cursor) {
        if (g_closing) return {};
        // Yield between slow package reads so a queued song probe can refill
        // the window while the full catalog is still being scanned.
        if (!g_catalog_io_allowed || (handled && MillisecondsSince(started) >= 50)) break;
        auto& record = (*catalog)[catalog_cursor];
        auto shared = handoff.Take(record.path);
        if (record.identity || !record.songs.empty()) continue;
        ++handled;
        if (shared && rb_blitz::shell_music::catalog::Identity(record.path) == shared->stamp) {
          auto songs = BuildPackageMusic(std::move(shared->facts.files), shared->facts.metadata,
                                         catalog_cursor);
          const std::lock_guard lock(g_package_prepare_mutex);
          if (!g_deleting_paths.contains(record.path) && handoff.ApplyIfCurrent(shared->generation, [&] {
                record.identity = shared->stamp;
                record.songs = std::move(songs);
              })) {
            ++catalog_shared_hits;
            continue;
          }
        }
        auto prepared = PreparePackage(record.path, catalog_cursor, true);
        ++reads;
        if (prepared) {
          // Keep songs usable in this session even if their source cannot be
          // fingerprinted for the next launch.
          record.identity = prepared->catalog_identity;
          record.songs = std::move(prepared->songs);
        }
      }
      if (g_closing) return {};
      PreparedPackage completed;
      completed.catalog = catalog;
      completed.catalog_complete = catalog_cursor == catalog->size();
      if (measure) {
        const size_t previous_reads = catalog_reads;
        catalog_reads += reads;
        catalog_ms += diag::dlc_timing::Milliseconds(std::chrono::steady_clock::now() - started);
        if (completed.catalog_complete || (reads && previous_reads == 0) ||
            catalog_reads / 64 > previous_reads / 64) {
          REXLOG_INFO("dlc_timing: menu_music_catalog packages={} visited={} reads={} shared_hits={} "
                      "work_ms={:.3f} complete={}", catalog->size(), catalog_cursor,
                      catalog_reads, catalog_shared_hits, catalog_ms, completed.catalog_complete);
        }
      }
      if (completed.catalog_complete) {
        handoff.Stop();
        std::string why;
        const bool saved = rb_blitz::shell_music::catalog::Save(catalog_path, *catalog, &why);
        REXLOG_INFO("shell_music: background catalog complete; {} packages; saved={} shared_hits={} {}",
                    catalog->size(), saved, catalog_shared_hits, why);
      }
      REXLOG_DEBUG("shell_music: catalog batch: {} packages read in {} ms ({}/{})",
                   reads, MillisecondsSince(started), catalog_cursor, catalog->size());
      return completed;
    }
    std::filesystem::path path;
    if (index < packages.size()) {
      path = packages[index];
    } else {
      std::lock_guard lock(g_mutex);
      const size_t slot = index - packages.size();
      if (slot >= g_native_paths.size() || g_native_paths[slot].empty()) return {};
      path = g_native_paths[slot];
    }
    const bool fingerprint = catalog && index < catalog->size() && !(*catalog)[index].identity &&
                             (*catalog)[index].songs.empty();
    const auto started = measure ? std::chrono::steady_clock::now()
                                 : std::chrono::steady_clock::time_point{};
    auto prepared = PreparePackage(path, index, fingerprint, /*for_playback=*/true);
    if (measure) {
      demand_ms += diag::dlc_timing::Milliseconds(std::chrono::steady_clock::now() - started);
      REXLOG_INFO("dlc_timing: menu_music_demand reads={} work_ms={:.3f} accepted={}",
                  ++demand_reads, demand_ms, prepared.has_value());
    }
    if (prepared) return prepared;
    PreparedPackage failed;
    failed.index = index;
    return failed;  // failures still retire the demand request and discovery slot
  });
  SchedulePreparationLocked();
  REXLOG_INFO("shell_music: rolling preparation started; bounded demand worker, no fixed song cap");
}

void PublishQueuedPool(bool during_loading) {
  if (during_loading) rb_blitz::dlc::PublishPreparingMusic();
  std::lock_guard lock(g_mutex);
  UpdateSongVisibilityLocked();
  // This also runs before the queue starts and on the final loading query.
  // Preparing caches is not evidence that the current music source failed.
  if (during_loading) g_playback.DeferWatchdog(PlaybackMilliseconds());
  const bool active = g_enabled && (during_loading || g_watch || g_watch_title || g_waiting_for_pool);
  g_catalog_io_allowed = !g_closing && active;
  if (g_closing || !g_queue_started || g_setting_up_music) return;
  ApplyScannedLibraryPathsLocked();
  g_queue.Pause(!active);
  if (!active) return;  // no new speculative I/O while gameplay owns audio
  if (!g_ready_package) g_ready_package = g_queue.Take();
  if (g_ready_package && PublishPackage(*g_ready_package)) g_ready_package.reset();
  SchedulePreparationLocked();
}

void CloseQueuedPool() {
  std::lock_guard lock(g_mutex);
  // DLC may stage the next title's publication before Configure drains this
  // already closed queue. Discard only the closing title's pending snapshot.
  if (!g_closing.exchange(true) && g_configured) {
    g_pending_native_paths.reset();
    g_pending_native_additions.clear();
  }
  g_catalog_io_allowed = false;
  BootMusicHandoff().Stop();
  NowPlaying().Reset();
  g_queue.Stop();
}

void DrainQueuedPool() {
  CloseQueuedPool();
  g_queue.Join();
  std::lock_guard lock(g_mutex);
  g_ready_package.reset();
  g_catalog_pending.reset();
}

std::string SelectedSongKey() {
  std::lock_guard lock(g_mutex);
  if (!MenuMusicEnabled() || rb_blitz::store::LibraryLaunchBlocked()) return {};
  UpdateSongVisibilityLocked();
  const int index = g_play_selection.Query(NowMs());
  return index >= 0 && g_session.Usable(static_cast<size_t>(index))
      ? PoolSongKey(g_session.Sources()[index]) : std::string();
}

bool HasPool() {
  std::lock_guard<std::mutex> lock(g_mutex);
  const bool has_base = !g_session.Sources().empty() && g_session.Package(0) == kBasePackage;
  return MenuMusicEnabled() && g_file_system && g_mount_diagnostics && !g_buffers.empty() &&
      (has_base || !g_packages.empty() || !g_native_packages.empty() || !g_pending_native_additions.empty() ||
                       (g_pending_native_paths && !g_pending_native_paths->empty()));
}

std::vector<std::string> PoolSongNames() {
  std::lock_guard<std::mutex> lock(g_mutex);
  std::vector<std::string> names;
  names.reserve(g_session.Sources().size());
  for (const PoolEntry& entry : g_session.Sources()) {
    names.emplace_back(rb_blitz::shell_music::PoolSongKey(entry));
  }
  return names;
}

int CurrentPoolIndex() {
  std::lock_guard<std::mutex> lock(g_mutex);
  return g_current_index;
}

bool AnswerPlayQuery(const std::string_view path, bool* answer) {
  if (!path.starts_with(rb_blitz::shell_music::kPlayNamespace)) {
    return false;
  }
  if (path == "rbbz-play/next" || path == "rbbz-play/previous" || path == "rbbz-play/pause") {
    const auto command = path == "rbbz-play/next" ? nav::Command::kNext :
                         path == "rbbz-play/previous" ? nav::Command::kPrevious : nav::Command::kPlayPause;
    const bool allowed = (NavigationEnabled() || MusicPlayerEnabled()) && !rb_blitz::input::capture::Armed() &&
                         !rb_blitz::input::SystemUIActive();
    const auto result = allowed ? nav::Post(command, nav::Producer::kControlsPage) : nav::PostResult{};
    if (answer) *answer = result.status == nav::PostStatus::kAccepted;
    return true;
  }
  std::lock_guard<std::mutex> lock(g_mutex);
  if (path == "rbbz-play/begin") {
    UpdateSongVisibilityLocked();
    int chosen = !MenuMusicEnabled() || rb_blitz::store::LibraryLaunchBlocked()
        ? -1 : g_play_selection.Capture(NowMs());
    if (chosen >= 0 && !g_session.Usable(static_cast<size_t>(chosen))) {
      g_play_selection.Complete();
      chosen = -1;
    }
    REXLOG_INFO("shell_music: Play Current Song request: selected={} audible={} pending={} "
                "title_fallback={}", chosen, g_current_index, g_pending_index, g_watch_title);
    if (answer) *answer = chosen >= 0;
    return true;
  }
  const int current = g_play_selection.Query(NowMs());
  if (path == "rbbz-play/result/resolved" || path == "rbbz-play/result/no-track" ||
      path == "rbbz-play/result/missing-name" || path == "rbbz-play/result/missing-data") {
    const std::string key = current >= 0 && static_cast<size_t>(current) < g_session.Sources().size()
        ? PoolSongKey(g_session.Sources()[current]) : std::string();
    REXLOG_INFO("shell_music: Play Current Song result: {} (pool {}, key \"{}\")",
                path.substr(std::string_view("rbbz-play/result/").size()), current, key);
    g_play_selection.Complete();
    if (answer) *answer = true;
    return true;
  }
  const int index = rb_blitz::shell_music::PlayProbeIndex(path);
  const bool hit = index >= 0 && index == current;
  // This confirms selection only; the result query separately records the guest's lookup.
  // A malformed probe in our namespace is answered false and never forwarded.
  if (hit) {
    REXLOG_INFO("shell_music: Play Current Song: selected pool {} of {} (\"{}\")",
                index, g_session.Sources().size(),
                index < static_cast<int>(g_session.Sources().size()) ? PoolSongKey(g_session.Sources()[index])
                                                       : std::string("?"));
  }
  if (answer != nullptr) {
    *answer = hit;
  }
  return true;
}

}  // namespace rb_blitz::shell_music

// Load ABI: this=r3, filename=r4, gain=f1, scale_pan=r6, loop=r7. The config's
// play_from_memory field is separate (ShellMusic+60); r7 controls Stream::SetJump.
extern "C" REX_FUNC(sub_82757F50) {
  if (SubstituteFilename(base, ctx)) return;
  __imp__sub_82757F50(ctx, base);
}

namespace {
void ApplyMusicSettingsOnGuest(uint8_t* base, PPCContext& ctx, bool loading_source) {
  using namespace rb_blitz::shell_music;
  if (g_closing || g_setting_up_music) return;
  const unsigned options = g_music_settings.load(std::memory_order_acquire);
  const bool library = (options & kLibraryMusic) != 0;
  const bool navigation = library && !g_buffers.empty() && (options & (kMusicNavigation | kMusicPlayer));
  if (library == g_menu_music_enabled && navigation == g_navigation_enabled) return;
  if (!loading_source && g_music && (ctx.r3.u32 != g_music || !g_shell_source_loaded)) return;

  const bool source_changed = library != g_menu_music_enabled;
  g_menu_music_enabled = library;
  g_navigation_enabled = navigation;
  FinishNavigator(nav::CompletionStatus::kCancelled, "menu music settings changed");
  g_nav_epoch = NowPlaying().Reset();
  if (!source_changed) {
    if (!navigation && !loading_source && g_music && g_nav_paused_stream &&
        g_nav_paused_stream == LoadBe32(base, g_music + kStreamOffset) &&
        LoadBe32(base, g_nav_paused_stream + 20) == 5) {
      PPCContext resume(ctx);
      resume.r3.u32 = g_nav_paused_stream;
      CallMusicGuest(__imp__sub_823E4808, resume, base, "resume after disabling navigation");
      g_playback.DeferWatchdog(PlaybackMilliseconds());
      g_nav_paused_stream = 0;
    }
    return;
  }

  if (library) EnableLibraryPool(false);
  else g_enabled = false;
  g_nav_paused_stream = 0;
  if (!loading_source && g_shell_source_loaded && g_music && !g_buffers.empty()) {
    WaitForLibrary(base, ctx, g_music);
    if (!library) {
      g_waiting_for_pool = false;
      *rex::memory::GuestPtr<uint8_t*>(base, g_music + 60) = g_default_title_memory_mode;
      const auto buffer = g_buffers[g_buffer_next];
      g_buffer_next = (g_buffer_next + 1) % g_buffers.size();
      LoadOnGuest(base, ctx, g_music, buffer, kTitleTracks[g_default_title_index], true);
      g_playback.Stop();
    }
  }
  if (!library) {
    g_watch = g_watch_title = g_waiting_for_pool = false;
    std::lock_guard lock(g_mutex);
    g_queue.Pause(true);
    g_catalog_io_allowed = false;
    g_play_selection.Stop();
    g_current_index = g_pending_index = -1;
    g_stream_song = kNoIndex;
  }
  REXLOG_INFO("shell_music: live music source is {}", library ? "library" : "title soundtrack");
}
}  // namespace

extern "C" REX_FUNC(sub_82757A88) {
  // A deferred Load leaves the native prebuffer flag set without a buffer to
  // finish. Let the panel enter silently so its normal Poll can start the
  // selected library track as soon as the worker publishes the mount.
  if (g_menu_music_enabled && g_waiting_for_pool && g_music && ctx.r3.u32 == g_music) {
    ctx.r3.u64 = 1;
    return;
  }
  __imp__sub_82757A88(ctx, base);
}

// Native Start calls this selector before creating the stream.
// Manual Next/Previous/restart must begin at zero; native and automatic starts
// retain their existing random offsets. No authored offset vector is modified.
extern "C" REX_FUNC(sub_82757D40) {
  if (g_nav_start_at_zero && ctx.r3.u32 == g_music) ctx.r3.u32 = 0;
  else __imp__sub_82757D40(ctx, base);
}

// Stopping a menu stream is navigation, not a song end. In particular, do not start
// another background song while the loading screen is taking over the audio system.
void ForgetMenuMusic(uint32_t music) {
  if (music != g_music) return;
  g_shell_source_loaded = false;
  std::string name;
  bool watched = false;
  {
    std::lock_guard<std::mutex> lock(g_mutex);
    watched = g_watch || g_watch_title;
    name = g_playing_name;
    g_watch = false;
    g_watch_title = false;
    g_waiting_for_pool = false;
    g_nav_paused_stream = 0;
    g_queue.Pause(true);
    g_catalog_io_allowed = false;
    g_playback.Stop();
    g_current_index = -1;
    g_pending_index = -1;
    g_play_selection.Stop();
    FinishNavigator(nav::CompletionStatus::kCancelled, "menu music stopped");
    g_nav_epoch = rb_blitz::shell_music::NowPlaying().Reset();
  }
  if (watched) {
    REXLOG_INFO("shell_music: the game took this menu track down; the rotation stops watching "
                "(\"{}\") (R9)",
                name);
  }
}

void rb_blitz::shell_music::ReleasePackagePlayback(PPCContext& ctx, uint8_t* base,
                                                  const std::filesystem::path& path) {
  uint32_t music;
  {
    std::lock_guard lock(g_mutex);
    if (!g_music || !PackageHasMenuSelection(MenuPackageIndices(path))) return;
    music = g_music;
  }
  ForgetMenuMusic(music);
  RetireStreamOnGuest(base, ctx, music);
  std::lock_guard lock(g_mutex);
  g_stream_song = kNoIndex;
}

extern "C" REX_FUNC(sub_82758998) {
  const auto music = ctx.r3.u32;
  ForgetMenuMusic(ctx.r3.u32);
  __imp__sub_82758998(ctx, base);
  std::lock_guard lock(g_mutex);
  if (music == g_music) g_stream_song = rb_blitz::shell_music::kNoIndex;
}

extern "C" REX_FUNC(sub_82758490) {
  const auto music = ctx.r3.u32;
  ForgetMenuMusic(ctx.r3.u32);
  __imp__sub_82758490(ctx, base);
  std::lock_guard lock(g_mutex);
  if (music == g_music) {
    g_music = 0;
    g_stream_song = rb_blitz::shell_music::kNoIndex;
  }
}

// Start builds the track that was just loaded; its body calls StopStreams as cleanup
// (0x82758C28) before the new stream exists. While it runs, that call is not a teardown.
extern "C" REX_FUNC(sub_82758B98) {
  const auto music = ctx.r3.u32;
  if (g_menu_music_enabled && g_waiting_for_pool && music == g_music) return;
  const auto previous_stream = LoadBe32(base, music + kStreamOffset);
  if (music == g_music) {
    g_shell_source_loaded = true;
    g_nav_paused_stream = 0;
  }
  const bool was_setting_up = g_setting_up_music;
  g_setting_up_music = true;
  __imp__sub_82758B98(ctx, base);
  const bool replaced_stream = LoadBe32(base, music + kStreamOffset) != previous_stream;
  {
    std::lock_guard lock(g_mutex);
    if (music == g_music) {
      if (g_watch && g_pending_index >= 0) {
        g_stream_song = size_t(g_pending_index);
        // The panel can stage Load long before it calls Start. Charging that
        // interval to decoding falsely rejects the boot song on a slow boot.
        // Start rebuilds a stream that is still loading. Rebind that native
        // replacement; repeated Start on the same playing stream retains progress.
        if (!g_playback.active() || replaced_stream) {
          REXLOG_INFO("shell_music: native Start {} ms after Load for '{}' (stream {:08X})",
                      PlaybackMillisecondsSince(g_track_started_at), g_playing_name,
                      LoadBe32(base, music + kStreamOffset));
          g_track_started_at = PlaybackNow();
          g_playback.Begin(PlaybackMilliseconds(g_track_started_at));
          g_heartbeat_at = std::chrono::steady_clock::now();
        }
      }
      else if (g_watch_title) {
        g_stream_song = rb_blitz::shell_music::kNoIndex;
        if (!g_playback.active() || replaced_stream)
          g_playback.Begin(PlaybackMilliseconds());
      }
    }
  }
  g_setting_up_music = was_setting_up;
}

// StandardStream::Init (0x823E5748) stores f2 at +48 and resolves zero through
// synth.stream_buf_size. Channel setup (0x823E52B0) sizes its decoded ring from
// that value times sample rate. Only ShellMusic construction gets extra reserve;
// active-song streams and the host output queue retain their original timing.
extern "C" REX_FUNC(sub_823E5BE0) {
  const auto requested = ctx.f2.f64;
  ctx.f2.f64 = rb_blitz::shell_music::StreamBufferSeconds(g_setting_up_music,requested);
  if (ctx.f2.f64 != requested)
    REXLOG_INFO("shell_music: menu stream reserve {} -> {} seconds",requested,ctx.f2.f64);
  __imp__sub_823E5BE0(ctx,base);
}

// Retail ShellMusic retries Play whenever IsPlaying is false and IsReady true;
// paused state 5 satisfies that condition. Only the navigator's explicit pause
// owns this stream; unrelated/native Play calls continue through unchanged.
extern "C" REX_FUNC(sub_823E4808) {
  if (g_nav_paused_stream && ctx.r3.u32 == g_nav_paused_stream &&
      LoadBe32(base, ctx.r3.u32 + 20) == 5) return;
  __imp__sub_823E4808(ctx, base);
}

// StopStreams is how the game lets the menu music go (the faded-out stop finishing, the poll's
// own end-of-track teardown). That is navigation, never a reason to start the next song. The
// host's own handoffs run with g_setting_up_music set and call __imp__ directly, so only a
// guest-driven teardown reaches here.
extern "C" REX_FUNC(sub_827583F8) {
  const auto music = ctx.r3.u32;
  if (!g_setting_up_music) ForgetMenuMusic(ctx.r3.u32);
  __imp__sub_827583F8(ctx, base);
  std::lock_guard lock(g_mutex);
  if (!g_setting_up_music && music == g_music) g_stream_song = rb_blitz::shell_music::kNoIndex;
}

// Poll observes one-shot completion before the guest's Ready/Play branch. Stop and
// destruction are handled separately, so a screen transition cannot advance the deck.
extern "C" REX_FUNC(sub_827586D8) {
  const MusicFaultScope fault_scope(ctx, base, "poll");
  rb_blitz::shell_music::PublishQueuedPool();
  if (auto* settings = rb_blitz::settings::boot::SettingsBoot::Current()) settings->MenuFrame();
  // R7's refreshed DLC library is handed to the content manager here, and this is the
  // only guest hook that runs every frame while the main menu is up - which is where the
  // refresh row lives. The refresh scans on a worker and finishes on its own schedule
  // (src/hooks/dlc.cpp), so the result waits until the next frame after it is ready; this
  // is that frame. The publish is done from a guest thread on purpose: ContentManager's
  // extra_content_library_ has no lock of its own, so Configure() writes it from exactly
  // this kind of context at boot (src/hooks/dlc.h). One atomic compare-exchange when
  // nothing is waiting, so a frame pays nothing for it. Not gated on R9: the title's own
  // menu music runs through this same poll, so it fires with the toggle off too.
  if (rb_blitz::dlc::RefreshArmed()) {
    rb_blitz::dlc::PublishPendingRefresh();
  }
  const uint32_t music = ctx.r3.u32;
  ApplyMusicSettingsOnGuest(base, ctx, false);
  if (g_watch && music && music == g_music) {
    bool hidden = false;
    {
      std::lock_guard lock(g_mutex);
      hidden = g_session.Hidden(g_stream_song);
    }
    if (hidden) {
      FinishNavigator(nav::CompletionStatus::kCancelled, "the current song was hidden");
      WaitForLibrary(base, ctx, music);
    }
  }
  PublishNavigator(base, music);
  if (g_navigation_enabled && !g_nav_probe.empty() && rb_blitz::input::MainMenuMusicInputAvailable()) {
    if (g_nav_menu_since == std::chrono::steady_clock::time_point{}) g_nav_menu_since = std::chrono::steady_clock::now();
    if (MillisecondsSince(g_nav_menu_since) >= int64_t(std::max(0, g_nav_probe_delay)) * 1000) {
      const auto command = g_nav_probe == "next" ? nav::Command::kNext :
                           g_nav_probe == "previous" ? nav::Command::kPrevious : nav::Command::kPlayPause;
      const auto result = nav::Post(command);
      REXLOG_INFO("music_nav: diagnostic {} status {}", g_nav_probe, int(result.status));
      g_nav_probe.clear();
    }
  }
  ApplyNavigatorCommand(base, ctx, music);
  if (g_menu_music_enabled && g_waiting_for_pool && music != 0 && music == g_music) {
    if (HasReadyNext()) {
      g_seam_at = std::chrono::steady_clock::now();
      StartNextTrack(base, ctx, music);
      PublishNavigator(base, music);
    }
    if (g_waiting_for_pool) return;  // no native title stream exists to poll
  }
  const bool watched = (g_enabled || g_navigation_enabled) && (g_watch || g_watch_title) && !g_session.Sources().empty() &&
                       music != 0 && music == g_music;
  if (watched) {
    const uint32_t stream = LoadBe32(base, music + kStreamOffset);
    const uint32_t state = stream ? LoadBe32(base, stream + 20) : 0;
    const uint32_t position = stream ? LoadBe32(base, stream + kPositionOffset) : 0;
    const auto playback_now = PlaybackNow();
    const auto playback_ms = PlaybackMilliseconds(playback_now);
    const bool paused = stream && stream == g_nav_paused_stream && state == 5;
    if (g_nav_paused_stream && !paused) g_nav_paused_stream = 0;
    if (paused) {
      g_playback.DeferWatchdog(playback_ms);
      if (g_nav_pause_trace && MillisecondsSince(g_nav_pause_log_at) >= 1000) {
        g_nav_pause_log_at = std::chrono::steady_clock::now();
        REXLOG_INFO("music_nav: paused stream {:08X} state {} samples {} pause_samples {}",
                    stream, state, position, g_nav_pause_position);
      }
    }
    if (g_watch_title) {
      // Default mode's native title stream is observed for its navigator.
      if (g_nav_started && state == 3 && position > 0) {
        PublishNavigator(base, music);
        FinishNavigator(nav::CompletionStatus::kApplied);
      }
      if (g_nav_started && PlaybackMillisecondsSince(g_track_started_at, playback_now) >=
          rb_blitz::shell_music::Playback::kStartupDeadlineMs && !(state == 3 && position > 0))
        FinishNavigator(nav::CompletionStatus::kFailed, "title stream failed to start");
      if (state == 6 || (stream == 0 && g_playback.active())) {
        if (g_nav_request)
          FinishNavigator(nav::CompletionStatus::kFailed, "title stream ended before command completion");
        g_watch_title = false;
        REXLOG_WARN("shell_music: the native title track ended; the menu's background music "
                    "stops (R9)");
      } else {
        constexpr uint32_t kLoopSlack = 44100;  // ~1 s of samples: below this, a torn read
        if (position + kLoopSlack < g_pos) {
          REXLOG_INFO("shell_music: the native title track looped after {:.1f} s of samples "
                      "(R9)",
                      static_cast<double>(g_pos) / kSamplesPerSecond);
        }
        if (MillisecondsSince(g_heartbeat_at) >= kHeartbeatMs) {
          g_heartbeat_at = std::chrono::steady_clock::now();
          REXLOG_INFO("shell_music: the native title track is playing at {:.1f} s "
                      "(position {}, state {}) (R9)",
                      static_cast<double>(position) / kSamplesPerSecond, position, state);
        }
      }
      g_pos = position;
    } else {
      // StandardStream's native predicates: IsPlaying == state 3 (0x823E30F0),
      // IsFinished == state 6 (0x823E30D8). Observe EOF before Poll can restart anything.
      // A renderer preparation call can itself block longer than the watchdog,
      // after the loading poll's keepalive. Check the live gate here as well.
      if (rb_blitz::graphics::GraphicsLoadingPending()) g_playback.DeferWatchdog(playback_ms);
      const auto drain_blocks = stream && state == 3 ? ReceiverDrainBlocks(base, stream) : 0;
      const auto event = g_playback.Observe(playback_ms, stream, state == 3, state == 6, position, drain_blocks);
      using Event = rb_blitz::shell_music::Playback::Event;
      if (event == Event::kEnded) {
        NoteSeam(std::max(position, g_playback.position()));
        if (g_nav_started)
          FinishNavigator(nav::CompletionStatus::kFailed, "replacement ended before becoming audible");
        if (!g_nav_request) StartNextTrack(base, ctx, music);
      } else if (event == Event::kFailed) {
        const char* reason = stream && stream != g_playback.stream() ? "stream replaced"
            : g_playback.position() ? "no decoder or drain progress" : "startup timeout";
        REXLOG_WARN("shell_music: native failure snapshot: {} stream={:08X} state={} position={} "
                    "furthest_position={} drain_blocks={}",
                    reason, stream, state, position, g_playback.position(), g_playback.drain_blocks());
        g_seam_at = std::chrono::steady_clock::now();
        if (g_nav_request) FinishNavigator(nav::CompletionStatus::kFailed, "active or replacement stream failed");
        NoteFailedCandidate(base, ctx, music);
      } else {
        if (event == Event::kAudible) {
          const char* source_kind = "unknown";
          {
            std::lock_guard<std::mutex> lock(g_mutex);
            g_current_index = g_pending_index;
            g_play_selection.Audible(g_current_index);
            if (g_current_index >= 0) {
              const auto id = size_t(g_current_index);
              g_session.Heard(id);
              source_kind = g_session.Package(id) == kBasePackage ? "bundled" : "dlc";
            }
          }
          if (g_nav_started) {
            PublishNavigator(base, music);
            FinishNavigator(nav::CompletionStatus::kApplied);
          }
          REXLOG_INFO("shell_music: \"{}\" started playback {} ms after the previous track's end "
                      "(stream {:08X}, source \"{}\") (R9) source_kind={}",
                      g_playing_name, MillisecondsSince(g_seam_at), stream,
                      rex::memory::GuestPtr<const char*>(base, LoadBe32(base, music + 68)), source_kind);
        }
        if (MillisecondsSince(g_heartbeat_at) >= kHeartbeatMs) {
          g_heartbeat_at = std::chrono::steady_clock::now();
          REXLOG_INFO("shell_music: playing \"{}\" at {:.1f} s (position {}, stream {:08X}, "
                      "state {}) (R9)", g_playing_name,
                      static_cast<double>(position) / kSamplesPerSecond, position, stream, state);
        }
      }
    }
  }
  __imp__sub_827586D8(ctx, base);
  PublishNavigator(base, music);
}
