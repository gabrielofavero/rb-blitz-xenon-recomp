// SPDX-License-Identifier: GPL-2.0-only
// Exercise the production ShellMusic poll and handoff with synthetic guest
// memory. Runtime services and native callees are stand-ins; no game/UI runs.
// Inclusion makes its private owner state available without a shipping test API.
#include "check.h"
#include <fstream>
#include <future>
#include <rex/ppc/call.h>
#include "sdk_file_test_app.h"
#include <rex/filesystem/file_system_factory.h>
namespace rex::ppc { PPCFunc* ResolveTestFunction(rex::u32 address); }
// Redirect only this included production translation unit's indirect target resolver.
#define ResolveFunction ResolveTestFunction
#include "../src/hooks/shell_music.cpp"
#undef ResolveFunction

namespace {
constexpr uint32_t kMusic = 0x100, kOldStream = 0x200, kNewStream = 0x400;
constexpr uint32_t kVtable = 0x800, kDestroy = 0x1234, kPath = 0x1000;
unsigned loads = 0, starts = 0, stops = 0, destroys = 0, polls = 0;
uint32_t native_start_state = 3, native_start_position = 100, native_start_offset_ms = 0;
uint32_t native_start_stream = kNewStream;
bool native_loading = false;
bool main_menu = true;
bool capture_active = false;
bool modal_active = false;
bool window_focused = true;
bool poll_retries_play = false;
bool native_pause_works = true;
bool native_resume_works = true;
unsigned pause_calls = 0, resume_calls = 0;
std::string loaded;
std::function<void()> mount_gate;
std::function<std::unique_ptr<rb_blitz::fs::PackageView>(
    const std::string&, const std::filesystem::path&)> mount_fixture;
std::function<std::vector<rb_blitz::shell_music::SongMetadata>(
    rb_blitz::fs::PackageView&, std::vector<uint8_t>*)> metadata_fixture;
void Store(uint8_t* base, uint32_t address, uint32_t value) {
  rex::memory::store_and_swap<uint32_t>(base + address, value);
}
void DestroyStream(PPCContext& ctx, uint8_t*) {
  CHECK_TRUE(ctx.r3.u32 == kOldStream || ctx.r3.u32 == kNewStream);
  CHECK_EQ(ctx.r4.u32, 1u);
  CHECK_EQ(ctx.r31.u64, 0xABCDEFu);
  ++destroys;
}
}

namespace rex::ppc {
PPCFunc* ResolveTestFunction(uint32_t address) {
  CHECK_EQ(address, kDestroy);
  return DestroyStream;
}
}
namespace rb_blitz::input {
bool MainMenuMusicInputAvailable() { return main_menu; }
bool HostInputFocused() { return window_focused; }
namespace capture { bool Armed() { return capture_active; } }
}
namespace rb_blitz::input { bool SystemUIActive() { return modal_active; } }
namespace rb_blitz::settings::boot {
SettingsBoot* SettingsBoot::Current() { return nullptr; }
void SettingsBoot::MenuFrame() {}
}
namespace rb_blitz::settings::menu_compat {
std::string LegacyPoolCountNote(int32_t) { return {}; }
}
namespace rb_blitz::graphics { bool GraphicsLoadingPending() { return native_loading; } }
namespace rb_blitz::dlc {
bool RefreshArmed() { return false; }
void PublishPendingRefresh() {}
void PublishPreparingMusic() {}
std::vector<std::filesystem::path> LibraryPackagePaths() { return {}; }
std::vector<std::filesystem::path> BootCandidatePackagePaths() { return {}; }
}
namespace rb_blitz::fs {
std::string PackageView::Path(std::string_view relative) const {
  return rex::string::utf8_join_guest_paths(Mount().path, relative);
}
std::unique_ptr<PackageView> MountPackage(
    const std::string& path, const std::filesystem::path& source, std::error_code&) {
  if (mount_gate) mount_gate();
  if (mount_fixture) return mount_fixture(path, source);
  return {};
}
std::vector<shell_music::SongMetadata> ReadDeviceSongMetadata(PackageView& view,
                                                            std::vector<uint8_t>* bytes) {
  if (metadata_fixture) return metadata_fixture(view, bytes);
  return {};
}
}
namespace rb_blitz::store { bool LibraryLaunchBlocked() { return false; } }

extern "C" REX_FUNC(__imp__sub_82757F50) {
  ++loads;
  CHECK_EQ(ctx.r3.u32, kMusic);
  CHECK_EQ(ctx.r31.u64, 0xABCDEFu);
  loaded = reinterpret_cast<const char*>(base + ctx.r4.u32);
  if (loaded.starts_with("menumusic")) CHECK_EQ(base[kMusic + 60], 0u);
  CHECK_EQ(ctx.r7.u64, loaded.starts_with("sfx/shell/") ? 1u : 0u);
  Store(base, kMusic + 68, ctx.r4.u32);
}
extern "C" REX_FUNC(__imp__sub_82757A88) {
  const auto music = ctx.r3.u32;
  ctx.r3.u64 = !base[music + 60] ||
               (LoadBe32(base, music + 76) && !LoadBe32(base, music + 80));
}
extern "C" REX_FUNC(__imp__sub_82757D40) { ctx.r3.u32 = native_start_offset_ms; }
extern "C" REX_FUNC(__imp__sub_82758B98) {
  ++starts;
  PPCContext offset(ctx);
  sub_82757D40(offset, base);
  Store(base, kMusic + kStreamOffset, native_start_stream);
  Store(base, native_start_stream + 20, native_start_state);
  Store(base, native_start_stream + kPositionOffset, native_start_position + offset.r3.u32 * 44100 / 1000);
}
extern "C" REX_FUNC(__imp__sub_827583F8) {
  ++stops;
  Store(base, kMusic + kStreamOffset, 0);
}
extern "C" REX_FUNC(__imp__sub_827586D8) {
  ++polls;
  CHECK_EQ(ctx.r3.u32, kMusic);
  CHECK_EQ(ctx.r31.u64, 0xABCDEFu);
  const auto stream = LoadBe32(base, kMusic + kStreamOffset);
  if (poll_retries_play && stream && LoadBe32(base, stream + 20) == 5) {
    PPCContext call(ctx);
    call.r3.u32 = stream;
    sub_823E4808(call, base); // retail's IsReady/!IsPlaying branch
  }
}
extern "C" REX_FUNC(sub_823E3FD8) {
  ++pause_calls;
  if (native_pause_works) Store(base, ctx.r3.u32 + 20, 5);
}
extern "C" REX_FUNC(__imp__sub_823E4808) {
  ++resume_calls;
  if (native_resume_works) Store(base, ctx.r3.u32 + 20, 3);
}
extern "C" REX_FUNC(__imp__sub_82758998) {}
extern "C" REX_FUNC(__imp__sub_82758490) {}
extern "C" REX_FUNC(__imp__sub_823E5BE0) {}

std::unique_ptr<rb_blitz::fs::PackageView> MakePreparedView(
    std::string path, const std::filesystem::path& root, std::string song = {}) {
  auto files=REX_INTERFACE(rex::filesystem::IFileSystemFactory)->Create();
  rex::filesystem::MountEntry entry{std::move(path),rex::filesystem::ProviderType::kHostDirectory,root};
  CHECK_TRUE(files->Mount(entry).has_value());
  auto nodes = std::make_shared<std::vector<rex::filesystem::MountValidationNode>>();
  if (!song.empty()) {
    nodes->resize(3);
    (*nodes)[0].info.attributes = rex::filesystem::FileAttributes::kDirectory;
    (*nodes)[0].children = {1};
    (*nodes)[1].info.name = "songs";
    (*nodes)[1].info.attributes = rex::filesystem::FileAttributes::kDirectory;
    (*nodes)[1].children = {2};
    (*nodes)[2].info.name = song + ".mogg";
    (*nodes)[2].info.path = "songs\\" + (*nodes)[2].info.name;
  }
  return std::make_unique<rb_blitz::fs::PackageView>(std::move(files),std::move(entry),
      std::move(nodes));
}

void TestNativeLibraryPublication() {
  using namespace rb_blitz::shell_music;
  rb_blitz::test::BeginCase("prepared native packages join and retire without replacing the open source");

  DrainQueuedPool();
  QueueScannedLibraryPaths({"native-generation-one", "native-generation-one"});
  Configure(nullptr, {});
  CHECK_TRUE(g_pending_native_paths.has_value());
  g_packages = {"boot-package"};
  g_session.Discover(0, {{"menumusic0", "songs/xbox/xbox", "XboxSong"}});
  ApplyScannedLibraryPathsLocked();
  CHECK_EQ(g_native_packages.size(), 1u);
  CHECK_EQ(g_native_discovery.size(), 1u);
  const auto original = g_native_packages.at("native-generation-one");
  CHECK_EQ(original, 1u);
  CHECK_EQ(g_session.Discover(original, {{"menumusic1", "songs/pc/pc", "NativeSong"}}), 1u);
  CHECK_TRUE(g_session.AdoptFirst(1));
  g_stream_song = 1;

  QueueScannedLibraryPaths({"native-generation-early"}, false);
  ApplyScannedLibraryPathsLocked();
  CHECK_TRUE(g_native_packages.contains("native-generation-one"));
  CHECK_TRUE(g_native_packages.contains("native-generation-early"));
  CHECK_TRUE(g_session.Usable(1));

  QueueScannedLibraryPaths({"native-generation-two"});
  ApplyScannedLibraryPathsLocked();
  CHECK_EQ(g_packages.size(), 1u);
  CHECK_EQ(g_native_packages.size(), 1u);
  CHECK_EQ(g_native_discovery.size(), 1u);
  const auto replacement = g_native_packages.at("native-generation-two");
  CHECK_EQ(replacement, 3u);
  CHECK_TRUE(g_session.Usable(0));
  CHECK_FALSE(g_session.Usable(1));
  CHECK_TRUE(g_native_paths[0].empty());
  CHECK_EQ(g_session.SongAt(g_session.Cursor()), g_stream_song);
  CHECK_TRUE(WarmPackagesLocked().contains(original));

  PreparedPackage stale;
  stale.index = original;
  stale.songs = {{"menumusic1", "songs/pc/stale", "Stale"}};
  CHECK_TRUE(PublishPackage(stale));
  CHECK_EQ(g_session.Sources().size(), 2u);
  CHECK_EQ(g_session.Discover(replacement, {{"menumusic3", "songs/pc/pc", "NativeSong"}}), 1u);

  bool selected = true;
  g_play_selection.Audible(1);
  CHECK_TRUE(AnswerPlayQuery("rbbz-play/begin", &selected));
  CHECK_FALSE(selected);

  QueueScannedLibraryPaths({"closing-title"});
  Configure(nullptr, {});
  CHECK_FALSE(g_pending_native_paths.has_value());
  g_stream_song = kNoIndex;
}

void TestNativeStartReplacesLoadingStream() {
  using namespace rb_blitz::shell_music;
  rb_blitz::test::BeginCase("native Start can replace a deferred opener's loading stream without rejecting its song");
  std::array<uint8_t, 65536> memory{};
  auto* base = memory.data();
  PPCContext ctx{};
  ctx.r1.u32 = 0xF000;
  ctx.r3.u32 = kMusic;
  ctx.r31.u64 = 0xABCDEF;
  MountedPackage ready{"\\Device\\ReadyMusic"};
  g_music = kMusic;
  QueueMusicSettings(true, false, false);
  g_navigation_enabled = false;
  g_enabled = g_menu_music_enabled = g_waiting_for_pool = true;
  g_watch = g_watch_title = false;
  g_buffers = {kPath};
  g_queue_started = true; // the synthetic mounted source needs no preparation worker
  g_session = MusicSession{};
  g_cache = MusicMountCache<MountedPackage>{};
  g_session.Discover(0, {{"menumusic0", "songs/startup/audio", "BootSong"}});
  CHECK_TRUE(g_cache.Insert(0, &ready));
  g_packages.clear();
  Store(base, kOldStream, kVtable);
  Store(base, kNewStream, kVtable);
  Store(base, kVtable, kDestroy);
  native_start_stream = kOldStream;
  native_start_state = native_start_position = 0;
  sub_827586D8(ctx, base); // the deferred handoff starts and observes its first loading stream
  CHECK_EQ(LoadBe32(base, kMusic + kStreamOffset), kOldStream);
  CHECK_TRUE(g_playback.active());
  CHECK_EQ(g_current_index, -1);

  native_start_stream = kNewStream;
  sub_82758B98(ctx, base); // retail Start rebuilds a stream that is not yet playing
  sub_827586D8(ctx, base);
  CHECK_TRUE(g_playback.active());
  CHECK_FALSE(g_waiting_for_pool);
  CHECK_EQ(g_pending_index, 0);
  CHECK_EQ(loads, 1u);

  Store(base, kNewStream + 20, 3);
  Store(base, kNewStream + kPositionOffset, 100);
  sub_827586D8(ctx, base);
  CHECK_EQ(g_current_index, 0);
  CHECK_TRUE(SelectedSongKey() == "BootSong");
  CHECK_EQ(g_playback.position(), 100u);

  rb_blitz::test::BeginCase("native Start on the same playing stream retains observed playback progress");
  native_start_state = 3;
  native_start_position = 100;
  sub_82758B98(ctx, base);
  CHECK_EQ(g_playback.position(), 100u);

  g_queue_started = false;
  g_session = MusicSession{};
  g_cache = MusicMountCache<MountedPackage>{};
  g_playback.Stop();
  g_play_selection.Stop();
  g_current_index = g_pending_index = -1;
  g_stream_song = kNoIndex;
  g_watch = g_watch_title = g_waiting_for_pool = false;
  native_start_stream = kNewStream;
  native_start_state = 3;
  native_start_position = 100;
  loads = starts = stops = destroys = polls = 0;
}

void TestLoadingPreservesBootSong() {
  using namespace rb_blitz::shell_music;
  rb_blitz::test::BeginCase("a staged boot song waits for native Start, even on a slow boot");
  std::array<uint8_t, 65536> memory{};
  auto* base = memory.data();
  PPCContext ctx{};
  ctx.r1.u32 = 0xF000;
  ctx.r3.u32 = kMusic;
  ctx.r4.u32 = 0x2000;
  ctx.r31.u64 = 0xABCDEF;
  std::strcpy(reinterpret_cast<char*>(base + ctx.r4.u32), "sfx/shell/samples/shellmusic_1");
  MountedPackage ready{"\\Device\\ReadyMusic"};
  QueueMusicSettings(true, false, false);
  g_enabled = g_menu_music_enabled = true;
  g_navigation_enabled = false;
  g_buffers = {kPath};
  g_session.Discover(0, {{"menumusic0", "songs/startup/audio", "BootSong"}});
  CHECK_TRUE(g_cache.Insert(0, &ready));
  sub_82757F50(ctx, base);
  CHECK_EQ(loads, 1u);
  CHECK_FALSE(g_playback.active());
  g_track_started_at -= std::chrono::seconds(28);
  sub_827586D8(ctx, base); // no stream yet: the panel has not called Start
  CHECK_EQ(loads, 1u);
  CHECK_EQ(starts, 0u);
  CHECK_FALSE(g_queue_started);
  CHECK_EQ(g_pending_index, 0);
  sub_82758B98(ctx, base);
  CHECK_TRUE(g_playback.active());
  sub_827586D8(ctx, base);
  CHECK_EQ(g_current_index, 0);
  CHECK_TRUE(SelectedSongKey() == "BootSong");

  rb_blitz::test::BeginCase("cache publication and a loading stall preserve the audible stream");
  g_session.Discover(1, {{"menumusic1", "songs/next/audio", "Successor"}});
  CHECK_TRUE(g_cache.Insert(1, &ready));
  const auto now = NowMs();
  g_playback.Begin(now - 10000);
  CHECK_TRUE(g_playback.Observe(now - 10000, kNewStream, true, false, 100) == Playback::Event::kAudible);
  PublishQueuedPool(true); // native preparation stalled decoding for >3 s
  sub_827586D8(ctx, base); // still state 3 at the same position
  CHECK_EQ(loads, 1u);
  CHECK_EQ(starts, 1u);
  CHECK_EQ(destroys, 0u);
  CHECK_EQ(LoadBe32(base, kMusic + kStreamOffset), kNewStream);
  CHECK_EQ(g_session.Cursor(), 0u);
  CHECK_EQ(g_current_index, 0);
  CHECK_TRUE(SelectedSongKey() == "BootSong");
  g_playback.Begin(now - 10000);
  g_playback.Observe(now - 10000, kNewStream, true, false, 100);
  native_loading = true; // preparation itself blocked after the last keepalive
  sub_827586D8(ctx, base);
  native_loading = false;
  CHECK_EQ(loads, 1u);
  CHECK_EQ(starts, 1u);
  CHECK_EQ(g_current_index, 0);
  Store(base, kNewStream + kPositionOffset, 200);
  sub_827586D8(ctx, base); // decoding resumes after loading, same stream/song
  CHECK_EQ(loads, 1u);
  CHECK_EQ(starts, 1u);
  CHECK_EQ(g_playback.position(), 200u);

  rb_blitz::test::BeginCase("the menu preserves a regressing decoder sample and a draining tail");
  Store(base, kNewStream + kPositionOffset, 199);
  sub_827586D8(ctx, base);
  CHECK_EQ(loads, 1u);
  CHECK_EQ(g_playback.position(), 200u);
  CHECK_TRUE(SelectedSongKey() == "BootSong");

  constexpr uint32_t kReceivers = 0x1800, kReceiver = 0x2000;
  Store(base, kNewStream + kReceiversBeginOffset, kReceivers);
  Store(base, kNewStream + kReceiversEndOffset, kReceivers + 4);
  Store(base, kReceivers, kReceiver);
  Store(base, kReceiver + kReceiverDrainBlocksOffset, 1);
  Store(base, kNewStream + kPositionOffset, 200);
  g_playback.Begin(now - 10000);
  CHECK_TRUE(g_playback.Observe(now - 10000, kNewStream, true, false, 200) == Playback::Event::kAudible);
  sub_827586D8(ctx, base);
  CHECK_EQ(loads, 1u);
  CHECK_EQ(destroys, 0u);
  CHECK_EQ(g_playback.drain_blocks(), 1u);
  CHECK_TRUE(SelectedSongKey() == "BootSong");

  Store(base, kNewStream, kVtable);
  Store(base, kVtable, kDestroy);
  Store(base, kNewStream + 20, 6);
  sub_827586D8(ctx, base);
  CHECK_EQ(destroys, 1u);
  CHECK_EQ(loads, 2u);
  CHECK_TRUE(loaded.starts_with("menumusic1:"));

  g_session = MusicSession{};
  g_cache = MusicMountCache<MountedPackage>{};
  g_playback.Stop();
  g_play_selection.Stop();
  g_current_index = g_pending_index = -1;
  g_stream_song = kNoIndex;
  loads = starts = stops = destroys = polls = 0;
}

void TestNavigatorRuntime() {
  using namespace rb_blitz::shell_music;
  rb_blitz::test::BeginCase("production navigator: commands, audible metadata, history, restart and gates");
  std::array<uint8_t, 65536> memory{};
  auto* base = memory.data();
  PPCContext ctx{};
  ctx.r1.u32 = 0xF000; ctx.r3.u32 = kMusic; ctx.r31.u64 = 0xABCDEF;
  MountedPackage ready{"\\Device\\ReadyMusic"};
  QueueMusicSettings(true, true, false);
  g_navigation_enabled = g_enabled = g_menu_music_enabled = true;
  g_shell_source_loaded = true;
  g_closing = false;
  g_nav_epoch = NowPlaying().Reset();
  g_buffers = {kPath}; g_music = kMusic;
  g_session = MusicSession{};
  g_session.Discover(0, {{"menumusic0", "songs/one/audio", "One", "First", "Artist One", {}, "Album One"}});
  g_session.Discover(1, {{"menumusic1", "songs/two/audio", "Two", "Second", "Artist Two"}});
  g_session.AdoptFirst(0);
  g_session.PlanAhead(g_rng);
  g_cache = MusicMountCache<MountedPackage>{};
  CHECK_TRUE(g_cache.Insert(0, &ready)); CHECK_TRUE(g_cache.Insert(1, &ready));
  g_watch = true; g_watch_title = false;
  g_pending_index = g_current_index = 0; g_stream_song = 0;
  g_play_selection.Audible(0);
  g_playback.Begin(NowMs());
  Store(base, kMusic + kStreamOffset, kOldStream);
  Store(base, kOldStream, kVtable); Store(base, kVtable, kDestroy);
  Store(base, kNewStream, kVtable);
  Store(base, kOldStream + 20, 3); Store(base, kOldStream + kPositionOffset, 100);
  sub_827586D8(ctx, base);
  auto snapshot = NowPlaying().ReadSnapshot();
  CHECK_TRUE(snapshot.available);
  CHECK_TRUE(snapshot.playback.track.title == "First");
  CHECK_TRUE(snapshot.playback.track.album == "Album One");
  CHECK_EQ(snapshot.playback.up_next.size(), 1u);
  if (!snapshot.playback.up_next.empty()) {
    CHECK_TRUE(snapshot.playback.up_next.front().title == "Second");
    CHECK_TRUE(snapshot.playback.up_next.front().artist == "Artist Two");
  }
  CHECK_TRUE(snapshot.playback.capabilities.play_pause);
  bool answer = false;
  CHECK_TRUE(AnswerPlayQuery("rbbz-play/next", &answer)); CHECK_TRUE(answer);
  native_start_offset_ms = 30000; // native Start would begin at 30 seconds without the manual override
  CHECK_EQ(loads, 0u); // file_exists only posts; it never calls native playback
  CHECK_TRUE(NowPlaying().ReadSnapshot().pending.has_value());
  sub_827586D8(ctx, base);
  CHECK_EQ(loads, 1u); CHECK_EQ(g_session.Cursor(), 1u);
  CHECK_EQ(LoadBe32(base, kNewStream + kPositionOffset), native_start_position);
  snapshot = NowPlaying().ReadSnapshot();
  CHECK_TRUE(snapshot.playback.track.key == "Two");
  CHECK_TRUE(snapshot.playback.up_next.empty());
  CHECK_TRUE(snapshot.result && snapshot.result->status == nav::CompletionStatus::kApplied);
  CHECK_FALSE(snapshot.pending);
  CHECK_TRUE(SelectedSongKey() == "Two"); // no old-song grace after manual skip
  CHECK_TRUE(AnswerPlayQuery("rbbz-play/begin", &answer)); CHECK_TRUE(answer);
  CHECK_TRUE(SelectedSongKey() == "Two");
  g_play_selection.Complete();

  Store(base, kNewStream + kPositionOffset, 7 * 44100);
  CHECK_TRUE(AnswerPlayQuery("rbbz-play/previous", &answer)); CHECK_TRUE(answer);
  sub_827586D8(ctx, base);
  CHECK_EQ(g_session.Cursor(), 1u); CHECK_TRUE(loaded == "menumusic1:songs/two/audio");
  CHECK_EQ(LoadBe32(base, kNewStream + kPositionOffset), 100u);
  CHECK_TRUE(AnswerPlayQuery("rbbz-play/previous", &answer)); CHECK_TRUE(answer);
  sub_827586D8(ctx, base);
  CHECK_EQ(g_session.Cursor(), 0u); CHECK_TRUE(SelectedSongKey() == "One");
  snapshot = NowPlaying().ReadSnapshot();
  CHECK_EQ(snapshot.playback.up_next.size(), 1u);
  if (!snapshot.playback.up_next.empty()) CHECK_TRUE(snapshot.playback.up_next.front().title == "Second");
  CHECK_TRUE(AnswerPlayQuery("rbbz-play/next", &answer)); CHECK_TRUE(answer);
  sub_827586D8(ctx, base);
  CHECK_EQ(g_session.Cursor(), 1u); CHECK_TRUE(SelectedSongKey() == "Two");

  g_session.Discover(2, {{"menumusic2", "songs/cold/audio", "Cold"}});
  g_session.PlanAhead(g_rng);
  const auto before = loads;
  CHECK_TRUE(AnswerPlayQuery("rbbz-play/next", &answer)); CHECK_TRUE(answer);
  sub_827586D8(ctx, base);
  CHECK_EQ(loads, before); CHECK_EQ(g_session.Cursor(), 1u);
  CHECK_TRUE(NowPlaying().ReadSnapshot().playback.track.key == "Two");
  CHECK_TRUE(NowPlaying().ReadSnapshot().pending.has_value());
  CHECK_TRUE(g_cache.Insert(2, &ready));
  sub_827586D8(ctx, base);
  CHECK_EQ(loads, before + 1); CHECK_TRUE(SelectedSongKey() == "Cold");

  CHECK_TRUE(nav::Post(nav::Command::kPrevious).status == nav::PostStatus::kAccepted);
  main_menu = false;
  sub_827586D8(ctx, base);
  CHECK_EQ(loads, before + 1);
  CHECK_TRUE(NowPlaying().ReadSnapshot().result->status == nav::CompletionStatus::kCancelled);
  main_menu = true;
  g_session.DiscoveryComplete();
  g_session.PlanAhead(g_rng);
  Store(base, kNewStream + 20, 6); // automatic EOF publishes the successor too
  sub_827586D8(ctx, base);
  sub_827586D8(ctx, base);
  CHECK_TRUE(NowPlaying().ReadSnapshot().playback.track.key != "Cold");
  CHECK_TRUE(NowPlaying().ReadSnapshot().playback.state == TransportState::kPlaying);
  const auto fallback_cursor = g_session.Cursor();
  const auto fallback_previous = PoolSongKey(g_session.Sources()[g_session.SongAt(fallback_cursor)]);
  g_watch = false; g_watch_title = true; g_waiting_for_pool = false; g_title_index = 0;
  g_nav_age.Reset();
  Store(base, kNewStream + kPositionOffset, 100);
  sub_827586D8(ctx, base);
  g_current_index = g_pending_index = -1; g_play_selection.Stop();
  Store(base, kNewStream + kPositionOffset, 7 * 44100);
  sub_827586D8(ctx, base);
  CHECK_TRUE(AnswerPlayQuery("rbbz-play/previous", &answer)); CHECK_TRUE(answer);
  sub_827586D8(ctx, base);
  CHECK_TRUE(loaded == kTitleTracks[0]);
  CHECK_EQ(g_session.Cursor(), fallback_cursor);
  CHECK_TRUE(NowPlaying().ReadSnapshot().result->status == nav::CompletionStatus::kApplied);
  CHECK_TRUE(AnswerPlayQuery("rbbz-play/previous", &answer)); CHECK_TRUE(answer);
  sub_827586D8(ctx, base);
  CHECK_EQ(g_session.Cursor(), fallback_cursor);
  CHECK_TRUE(SelectedSongKey() == fallback_previous);
  capture_active = true;
  CHECK_TRUE(AnswerPlayQuery("rbbz-play/next", &answer)); CHECK_FALSE(answer);
  capture_active = false;
  modal_active = true;
  CHECK_TRUE(AnswerPlayQuery("rbbz-play/next", &answer)); CHECK_FALSE(answer);
  modal_active = false;
  CHECK_TRUE(AnswerPlayQuery("rbbz-play/pause", &answer)); CHECK_TRUE(answer);
  sub_827586D8(ctx, base);
  CHECK_TRUE(NowPlaying().ReadSnapshot().playback.state == TransportState::kPaused);
  QueueMusicSettings(true, false, false);
  CHECK_TRUE(AnswerPlayQuery("rbbz-play/next", &answer)); CHECK_FALSE(answer);
  sub_827586D8(ctx, base);
  CHECK_FALSE(g_navigation_enabled);
  CHECK_EQ(LoadBe32(base, kNewStream + 20), 3u);
  ForgetMenuMusic(kMusic);
  CHECK_FALSE(NowPlaying().ReadSnapshot().available);
  CHECK_TRUE(NowPlaying().ReadSnapshot().playback.track.key.empty());

  rb_blitz::test::BeginCase("Default soundtrack keeps native playback and disables Library navigation");
  QueueMusicSettings(false, false, false);
  g_session = MusicSession{};
  g_music = 0;
  base[kMusic + 60] = 1;
  Store(base, kMusic + kStreamOffset, 0);
  constexpr uint32_t kTitlePath = 0x2000;
  ctx.r4.u32 = kTitlePath;
  ctx.r7.u64 = 1;
  std::strcpy(reinterpret_cast<char*>(base + ctx.r4.u32), kTitleTracks[1]);
  const auto loads_before_default = loads;
  const auto starts_before_default = starts;
  const auto polls_before_default = polls;
  native_start_offset_ms = 0;
  sub_82757F50(ctx, base);
  CHECK_EQ(loads, loads_before_default + 1);
  CHECK_TRUE(loaded == kTitleTracks[1]);
  CHECK_EQ(LoadBe32(base, kMusic + 68), kTitlePath);
  CHECK_EQ(base[kMusic + 60], 1u);
  CHECK_EQ(g_default_title_index, 1);
  sub_827586D8(ctx, base);
  CHECK_EQ(starts, starts_before_default);
  sub_82758B98(ctx, base);
  sub_827586D8(ctx, base);
  CHECK_EQ(starts, starts_before_default + 1);
  CHECK_EQ(polls, polls_before_default + 2);
  CHECK_EQ(LoadBe32(base, kMusic + kStreamOffset), kNewStream);
  CHECK_FALSE(HasPool());
  CHECK_TRUE(SelectedSongKey().empty());
  CHECK_FALSE(NowPlaying().ReadSnapshot().available);
  CHECK_TRUE(AnswerPlayQuery("rbbz-play/next", &answer)); CHECK_FALSE(answer);
  CHECK_FALSE(NowPlaying().ReadSnapshot().pending);
  ForgetMenuMusic(kMusic);
  g_cache = MusicMountCache<MountedPackage>{};
  loads = starts = stops = destroys = polls = pause_calls = resume_calls = 0;
}

void TestRapidPreviousDuringRestart() {
  using namespace rb_blitz::shell_music;
  rb_blitz::test::BeginCase("rapid Previous survives a slow restart and reaches the boot song");
  std::array<uint8_t, 65536> memory{};
  auto* base = memory.data();
  PPCContext ctx{};
  ctx.r1.u32 = 0xF000; ctx.r3.u32 = kMusic; ctx.r31.u64 = 0xABCDEF;
  MountedPackage ready{"\\Device\\ReadyMusic"};
  QueueMusicSettings(true, true, false);
  g_navigation_enabled = g_enabled = g_menu_music_enabled = true;
  g_nav_epoch = NowPlaying().Reset();
  g_session = MusicSession{};
  g_session.Discover(0, {{"menumusic0", "songs/boot/audio", "Boot"},
                         {"menumusic0", "songs/second/audio", "Second"},
                         {"menumusic0", "songs/third/audio", "Third"}});
  g_session.AdoptFirst(0); g_session.PlanAhead(g_rng);
  CHECK_TRUE(g_session.Select(2));
  const auto before_key = PoolSongKey(g_session.Sources()[g_session.SongAt(2)]);
  g_cache = MusicMountCache<MountedPackage>{}; CHECK_TRUE(g_cache.Insert(0, &ready));
  g_music = kMusic; g_buffers = {kPath};
  g_watch = true; g_watch_title = false; g_waiting_for_pool = false;
  g_current_index = g_pending_index = int(g_session.SongAt(2));
  g_stream_song = g_session.SongAt(2);
  g_play_selection.Audible(g_current_index);
  g_nav_age.Reset(); g_playback.Begin(NowMs());
  Store(base, kMusic + kStreamOffset, kOldStream);
  Store(base, kOldStream, kVtable); Store(base, kNewStream, kVtable);
  Store(base, kVtable, kDestroy);
  Store(base, kOldStream + 20, 3); Store(base, kOldStream + kPositionOffset, 6 * 44100);
  sub_827586D8(ctx, base);
  Store(base, kOldStream + kPositionOffset, 13 * 44100);
  bool answer = false;
  CHECK_TRUE(AnswerPlayQuery("rbbz-play/previous", &answer)); CHECK_TRUE(answer);
  native_start_state = 1; native_start_position = 0; // decoder opens for several polls
  sub_827586D8(ctx, base);
  CHECK_EQ(g_session.Cursor(), 2u); // first press restarts after seven seconds
  CHECK_TRUE(loaded.find(g_session.Sources()[g_session.SongAt(2)].stream) != std::string::npos);
  CHECK_TRUE(g_nav_started);
  CHECK_TRUE(AnswerPlayQuery("rbbz-play/previous", &answer)); CHECK_TRUE(answer);
  CHECK_TRUE(AnswerPlayQuery("rbbz-play/previous", &answer)); CHECK_TRUE(answer);
  CHECK_EQ(NowPlaying().ReadSnapshot().queued.size(), 2u);
  const auto pending_loads = loads;
  sub_827586D8(ctx, base);
  CHECK_EQ(loads, pending_loads);
  CHECK_TRUE(NowPlaying().ReadSnapshot().pending.has_value());
  CHECK_TRUE(NowPlaying().ReadSnapshot().playback.track.key == before_key);
  native_start_state = 3; native_start_position = 100;
  Store(base, kNewStream + 20, 3); Store(base, kNewStream + kPositionOffset, 6 * 44100);
  sub_827586D8(ctx, base); // restart finally plays; queued press becomes pending
  CHECK_EQ(g_session.Cursor(), 2u);
  // Even if execution is delayed beyond five seconds, the queued press was made
  // while loading and must step back, not be reinterpreted as another restart.
  Store(base, kNewStream + kPositionOffset, 13 * 44100);
  sub_827586D8(ctx, base);
  CHECK_EQ(g_session.Cursor(), 1u);
  sub_827586D8(ctx, base);
  CHECK_EQ(g_session.Cursor(), 0u);
  CHECK_TRUE(SelectedSongKey() == "Boot");
  CHECK_FALSE(NowPlaying().ReadSnapshot().pending);
  CHECK_TRUE(NowPlaying().ReadSnapshot().queued.empty());
  CHECK_EQ(loads, pending_loads + 2);

  rb_blitz::test::BeginCase("focus loss cancels the active navigation and its queued burst");
  native_start_state = 1; native_start_position = 0;
  CHECK_TRUE(AnswerPlayQuery("rbbz-play/next", &answer)); CHECK_TRUE(answer);
  sub_827586D8(ctx, base);
  CHECK_TRUE(AnswerPlayQuery("rbbz-play/previous", &answer)); CHECK_TRUE(answer);
  window_focused = false;
  sub_827586D8(ctx, base);
  CHECK_FALSE(NowPlaying().ReadSnapshot().pending);
  CHECK_TRUE(NowPlaying().ReadSnapshot().queued.empty());
  CHECK_FALSE(g_nav_request);
  window_focused = true;
  native_start_state = 3; native_start_position = 100;
  ForgetMenuMusic(kMusic);
  g_navigation_enabled = false;
  g_session = MusicSession{}; g_cache = MusicMountCache<MountedPackage>{};
  g_stream_song = kNoIndex;
  loads = starts = stops = destroys = polls = 0;
}

void TestNativePauseRuntime() {
  using namespace rb_blitz::shell_music;
  rb_blitz::test::BeginCase("native pause: poll ownership, watchdog, same-position resume and skip");
  QueueMusicSettings(true, true, false);
  g_menu_music_enabled = true;
  for (bool title : {false, true}) {
    std::array<uint8_t, 65536> memory{};
    auto* base = memory.data();
    PPCContext ctx{};
    ctx.r1.u32 = 0xF000; ctx.r3.u32 = kMusic; ctx.r31.u64 = 0xABCDEF;
    MountedPackage ready{"\\Device\\PauseMusic"};
    g_navigation_enabled = true;
    g_nav_pause_trace = false; // ordinary boots support pause without the trial flag
    g_enabled = !title; g_closing = false; g_music = kMusic;
    g_watch = !title; g_watch_title = title; g_title_index = title ? 0 : -1;
    g_waiting_for_pool = false; g_nav_paused_stream = 0; g_nav_age.Reset();
    g_nav_epoch = NowPlaying().Reset(); g_buffers = {kPath};
    g_session = MusicSession{};
    g_session.Discover(0, {{"menumusic0", title ? kTitleTracks[0] : "songs/one/audio", "One"}});
    g_session.Discover(1, {{"menumusic1", title ? kTitleTracks[1] : "songs/two/audio", "Two"}});
    g_session.AdoptFirst(0); g_session.PlanAhead(g_rng);
    g_cache = MusicMountCache<MountedPackage>{};
    CHECK_TRUE(g_cache.Insert(0, &ready)); CHECK_TRUE(g_cache.Insert(1, &ready));
    g_pending_index = g_current_index = title ? -1 : 0;
    if (!title) g_play_selection.Audible(0);
    g_playback.Begin(NowMs());
    Store(base, kMusic + kStreamOffset, kOldStream);
    Store(base, kOldStream, kVtable); Store(base, kVtable, kDestroy);
    Store(base, kNewStream, kVtable);
    Store(base, kOldStream + 20, 3); Store(base, kOldStream + kPositionOffset, 123456);
    poll_retries_play = true;
    sub_827586D8(ctx, base);
    const auto track = NowPlaying().ReadSnapshot().playback.track.key;
    CHECK_TRUE(NowPlaying().ReadSnapshot().playback.capabilities.play_pause);
    CHECK_TRUE(nav::Post(nav::Command::kPlayPause).status == nav::PostStatus::kAccepted);
    sub_827586D8(ctx, base);
    CHECK_TRUE(NowPlaying().ReadSnapshot().playback.state == TransportState::kPaused);
    CHECK_TRUE(NowPlaying().ReadSnapshot().result->status == nav::CompletionStatus::kApplied);
    CHECK_EQ(pause_calls, 1u); CHECK_EQ(resume_calls, 0u);
    // A long intentional hold must survive both the host watchdog and native
    // auto-Play without reloading, advancing history or losing song identity.
    g_playback.Begin(NowMs() - 60000);
    g_playback.Observe(NowMs() - 60000, kOldStream, true, false, 123456);
    sub_827586D8(ctx, base);
    CHECK_TRUE(g_playback.active()); CHECK_EQ(g_session.Cursor(), 0u);
    CHECK_EQ(LoadBe32(base, kOldStream + 20), 5u);
    CHECK_EQ(LoadBe32(base, kOldStream + kPositionOffset), 123456u);
    CHECK_EQ(loads + starts + stops + destroys + resume_calls, 0u);
    CHECK_TRUE(NowPlaying().ReadSnapshot().playback.track.key == track);
    // A final in-flight decoder block may settle during pause (owner log 367).
    Store(base, kOldStream + kPositionOffset, 123456 + 4096);
    sub_827586D8(ctx, base);
    CHECK_EQ(g_nav_age.samples(), 0u);
    native_resume_works = false;
    CHECK_TRUE(nav::Post(nav::Command::kPlayPause).status == nav::PostStatus::kAccepted);
    sub_827586D8(ctx, base);
    CHECK_TRUE(NowPlaying().ReadSnapshot().result->status == nav::CompletionStatus::kFailed);
    CHECK_TRUE(NowPlaying().ReadSnapshot().playback.state == TransportState::kPaused);
    CHECK_EQ(g_nav_paused_stream, kOldStream);
    native_resume_works = true;
    CHECK_TRUE(nav::Post(nav::Command::kPlayPause).status == nav::PostStatus::kAccepted);
    sub_827586D8(ctx, base);
    CHECK_EQ(resume_calls, 2u); CHECK_EQ(g_nav_paused_stream, 0u);
    CHECK_TRUE(NowPlaying().ReadSnapshot().playback.state == TransportState::kPlaying);
    CHECK_EQ(LoadBe32(base, kOldStream + kPositionOffset), 123456u + 4096);
    CHECK_TRUE(g_playback.active());
    Store(base, kOldStream + kPositionOffset, 124456 + 4096);
    sub_827586D8(ctx, base);
    CHECK_EQ(g_nav_age.samples(), 1000u);
    // A failed native call never publishes a paused state.
    native_pause_works = false;
    CHECK_TRUE(nav::Post(nav::Command::kPlayPause).status == nav::PostStatus::kAccepted);
    sub_827586D8(ctx, base);
    CHECK_TRUE(NowPlaying().ReadSnapshot().result->status == nav::CompletionStatus::kFailed);
    CHECK_TRUE(NowPlaying().ReadSnapshot().playback.state == TransportState::kPlaying);
    native_pause_works = true;
    CHECK_TRUE(nav::Post(nav::Command::kPlayPause).status == nav::PostStatus::kAccepted);
    sub_827586D8(ctx, base);
    CHECK_TRUE(nav::Post(nav::Command::kNext).status == nav::PostStatus::kAccepted);
    sub_827586D8(ctx, base);
    CHECK_EQ(g_nav_paused_stream, 0u);
    CHECK_EQ(loads, 1u); CHECK_EQ(g_session.Cursor(), 1u);
    CHECK_TRUE(NowPlaying().ReadSnapshot().playback.state == TransportState::kPlaying);
    CHECK_EQ(LoadBe32(base, kNewStream + kPositionOffset), native_start_position);
    CHECK_TRUE(nav::Post(nav::Command::kPlayPause).status == nav::PostStatus::kAccepted);
    sub_827586D8(ctx, base);
    ForgetMenuMusic(kMusic);
    CHECK_EQ(g_nav_paused_stream, 0u);
    CHECK_FALSE(NowPlaying().ReadSnapshot().available);
    // The ownership guard must not suppress a foreign stream's native Play.
    PPCContext foreign(ctx); foreign.r3.u32 = kNewStream;
    const auto calls = resume_calls;
    sub_823E4808(foreign, base);
    CHECK_EQ(resume_calls, calls + 1);
    poll_retries_play = false; g_navigation_enabled = false;
    g_session = MusicSession{}; g_cache = MusicMountCache<MountedPackage>{};
    g_stream_song = kNoIndex;
    loads = starts = stops = destroys = polls = pause_calls = resume_calls = 0;
  }
}

void TestArtworkRead() {
  using namespace rb_blitz;
  using namespace shell_music;
  using ui::music::ArtRead;
  test::BeginCase("production artwork read uses cache leases and revalidates epoch/song/off gates");
  const auto root = std::filesystem::temp_directory_path() /
      ("rbbz-player-art-" + std::to_string(NowMs()));
  std::filesystem::create_directories(root / "songs" / "one" / "gen");
  const auto path = root / "songs" / "one" / "gen" / "one_keep.png_xbox";
  { std::ofstream file(path, std::ios::binary); file << "owned bytes"; }
  auto artwork_files=REX_INTERFACE(rex::filesystem::IFileSystemFactory)->Create();
  const auto mount = MountPath(0);
  CHECK_TRUE(artwork_files->Mount({mount, rex::filesystem::ProviderType::kHostDirectory, root}).has_value());
  CHECK_TRUE(artwork_files->Link("menumusic0:", mount).has_value());
  g_file_system=artwork_files.get();
  MountedPackage device{mount};
  g_closing = false;
  g_navigation_enabled = true;
  g_session = MusicSession{};
  const std::string key = "\\songs\\one\\gen\\one_keep.png_xbox";
  g_session.Discover(0, {{"menumusic0", "songs/one/one", "One", "Title", "Artist", key}});
  g_cache = MusicMountCache<MountedPackage>{};
  CHECK_TRUE(g_cache.Insert(0, &device));
  const auto epoch = NowPlaying().Reset();
  NowPlaying().Publish(epoch, {{MusicSource::kDlc, 0, "One", "Title", "Artist", key},
                              TransportState::kPlaying, {true,true,true}}, true);
  std::vector<uint8_t> bytes;
  const ui::music::ArtTag tag{epoch,0,key};
  CHECK_EQ(ReadArtwork(tag,&bytes),ArtRead::kReady);
  CHECK_TRUE(std::string(bytes.begin(),bytes.end()) == "owned bytes");
  CHECK_EQ(device.open_file_count(),0u);
  CHECK_EQ(g_cache.Size(),1u);
  {
    auto opened = artwork_files->Open("menumusic0:" + key, {});
    CHECK_TRUE(opened.has_value());
    CHECK_EQ(device.open_file_count(), 1u);
    RetireColdLocked();
    CHECK_EQ(g_cache.Size(), 1u);
  }
  CHECK_EQ(device.open_file_count(), 0u);
  CHECK_EQ(ReadArtwork({epoch+1,0,key},&bytes),ArtRead::kMissing);
  CHECK_EQ(ReadArtwork({epoch,1,key},&bytes),ArtRead::kMissing);
  CHECK_EQ(ReadArtwork({epoch,0,"different"},&bytes),ArtRead::kMissing);
  g_navigation_enabled = false;
  CHECK_EQ(ReadArtwork(tag,&bytes),ArtRead::kMissing);
  g_navigation_enabled = true;
  g_cache = MusicMountCache<MountedPackage>{};
  CHECK_EQ(ReadArtwork(tag,&bytes),ArtRead::kDeferred);
  CHECK_EQ(g_cache.Size(),0u);  // optional art never mounts a ninth device
  CHECK_TRUE(g_cache.Insert(0, &device));
  RetireColdLocked();
  CHECK_EQ(g_cache.Size(), 0u);
  CHECK_FALSE(artwork_files->Open("menumusic0:" + key, {}).has_value());
  g_closing = true;
  CHECK_EQ(ReadArtwork(tag,&bytes),ArtRead::kMissing);
  std::filesystem::remove(path);
  std::filesystem::remove(path.parent_path());
  std::filesystem::remove(root / "songs" / "one");
  std::filesystem::remove(root / "songs");
  std::filesystem::remove(root);
  g_file_system = nullptr;
}

void TestMusicFeatureConfiguration() {
  rb_blitz::test::BeginCase("unloaded titles preserve music selection and clear guest navigation buffers");
  using namespace rb_blitz::shell_music;
  for (bool music : {false, true}) for (bool player : {false, true}) for (bool keys : {false, true}) {
    CHECK_TRUE(rb_blitz::settings::title::enhancements_menu_dlc_songs.Set(music).has_value());
    CHECK_TRUE(rb_blitz::settings::title::enhancements_music_player.Set(player).has_value());
    CHECK_TRUE(rb_blitz::settings::title::enhancements_background_music_nav.Set(keys).has_value());
    // A previous title must not lend its guest buffers to an unloaded title.
    g_buffers = {kPath};
    Configure(nullptr, {});
    CHECK_TRUE(g_menu_music_enabled == music);
    CHECK_FALSE(g_navigation_enabled);
    CHECK_TRUE(g_buffers.empty());
  }
  CHECK_TRUE(rb_blitz::settings::title::enhancements_menu_dlc_songs.Set(true).has_value());
  CHECK_TRUE(rb_blitz::settings::title::enhancements_music_player.Set(true).has_value());
  CHECK_TRUE(rb_blitz::settings::title::enhancements_background_music_nav.Set(true).has_value());
  g_navigation_enabled = false;
  g_buffers.clear();
}

void TestEarlyCatalogValidation() {
  using namespace rb_blitz::shell_music;
  rb_blitz::test::BeginCase("early catalog validation preserves warm songs and invalidates changed packages");
  const auto root = std::filesystem::temp_directory_path() /
      ("rbbz-preload-catalog-" + std::to_string(NowMs()));
  std::filesystem::create_directory(root);
  const auto first = root / "first.con", second = root / "second.con", added = root / "added.con";
  { std::ofstream(first) << "first"; std::ofstream(second) << "second"; }
  const auto cache = root / "catalog.cache";
  MusicCatalog saved{
      {first, catalog::Identity(first), {{"", "songs/first/first", "First"}}},
      {second, catalog::Identity(second), {{"", "songs/second/second", "Second"}}}};
  std::string why;
  CHECK_TRUE(catalog::Save(cache, saved, &why));
  CHECK_TRUE(rb_blitz::settings::title::enhancements_menu_dlc_songs.Set(true).has_value());
  PrepareBootCatalog(cache);
  CHECK_TRUE(g_boot_catalog_job.has_value());
  g_boot_catalog_job->result.wait();
  auto ready = TryLoadBootCatalog(cache, {second, first, added});
  CHECK_TRUE(ready.has_value());
  auto loaded = std::move(*ready);
  CHECK_FALSE(g_boot_catalog_job.has_value());
  CHECK_EQ(loaded.size(), 3u);
  CHECK_TRUE(loaded[0].identity == saved[1].identity);
  CHECK_TRUE(loaded[0].songs[0].song_key == "Second");
  CHECK_TRUE(loaded[1].identity == saved[0].identity);
  CHECK_TRUE(loaded[1].songs[0].song_key == "First");
  CHECK_FALSE(loaded[2].identity.has_value());

  { std::ofstream(first, std::ios::app) << " changed"; }
  PrepareBootCatalog(cache);
  CHECK_TRUE(g_boot_catalog_job.has_value());
  g_boot_catalog_job->result.wait();
  ready = TryLoadBootCatalog(cache, {first, second});
  CHECK_TRUE(ready.has_value());
  loaded = std::move(*ready);
  CHECK_FALSE(loaded[0].identity.has_value());
  CHECK_TRUE(loaded[0].songs.empty());
  CHECK_TRUE(loaded[1].identity.has_value());

  // Another process can replace the cache during renderer setup. In that case
  // Configure must read the new cache rather than publishing the old snapshot.
  PrepareBootCatalog(cache);
  CHECK_TRUE(g_boot_catalog_job.has_value());
  g_boot_catalog_job->result.wait();
  const auto old_preload = g_boot_catalog_job->result;
  saved[0].identity = catalog::Identity(first);
  saved[0].songs[0].song_key = "FirstAfterReplacement";
  CHECK_TRUE(catalog::Save(cache, saved, &why));
  ready = TryLoadBootCatalog(cache, {first, second});
  CHECK_FALSE(ready.has_value()); // the boot thread delegates changed cache I/O
  loaded = LoadBootCatalogOnWorker(cache, {first, second}, old_preload);
  CHECK_TRUE(loaded[0].identity.has_value());
  CHECK_TRUE(loaded[0].songs[0].song_key == "FirstAfterReplacement");
  std::promise<PrevalidatedCatalog> blocked;
  g_boot_catalog_job.emplace(BootCatalogJob{cache, blocked.get_future().share()});
  const auto started = std::chrono::steady_clock::now();
  ready = TryLoadBootCatalog(cache, {first, second});
  CHECK_FALSE(ready.has_value());
  CHECK_TRUE(std::chrono::steady_clock::now() - started < std::chrono::milliseconds(100));
  blocked.set_value(PrevalidateCatalog(cache));
  g_boot_catalog_job.reset();
  std::filesystem::remove(first);
  std::filesystem::remove(second);
  std::filesystem::remove(cache);
  std::filesystem::remove(root);
}

void TestBundledMusic(const std::filesystem::path& game = {}) {
  using namespace rb_blitz;
  using namespace shell_music;
  test::BeginCase("bundled songs rotate and navigate with no DLC mounts, retaining native song keys");
  auto vfs_owner=REX_INTERFACE(rex::filesystem::IFileSystemFactory)->Create();
  auto& vfs=*vfs_owner;
  g_session = MusicSession{};
  g_cache = MusicMountCache<MountedPackage>{};
  g_file_system = &vfs;
  if (!game.empty()) {
    CHECK_TRUE(vfs.Mount({"\\Device\\BaseGameTest",rex::filesystem::ProviderType::kHostDirectory,game}).has_value());
    CHECK_TRUE(vfs.Link("game:","\\Device\\BaseGameTest").has_value());
    DiscoverBaseSongs(true);
    CHECK_EQ(g_session.Sources().size(), 3u);
    std::set<std::string> keys;
    for (const auto& song : g_session.Sources()) keys.insert(song.song_key);
    CHECK_TRUE(keys == std::set<std::string>({"deathontwolegs", "oneweek", "thesedaysfoo"}));
  } else {
    g_session.Discover(kBasePackage, {{"", "songs/one/one", "One", "First", "Artist"},
        {"", "songs/two/two", "Two", "Second", "Artist"},
        {"", "songs/three/three", "Three", "Third", "Artist"}});
  }
  if (g_session.Sources().size() != 3) return;
  g_session.DiscoveryComplete();
  QueueMusicSettings(true, true, false);
  g_enabled = g_menu_music_enabled = g_navigation_enabled = true;
  g_closing = false;
  g_buffers = {kPath};
  CHECK_TRUE(HasPool());
  g_nav_epoch = NowPlaying().Reset();
  g_watch = g_watch_title = false;
  g_play_selection.Stop();
  std::array<uint8_t, 65536> memory{};
  auto* base = memory.data();
  PPCContext ctx{};
  ctx.r1.u32 = 0xF000; ctx.r3.u32 = kMusic; ctx.r4.u32 = 0x2000; ctx.r31.u64 = 0xABCDEF;
  std::strcpy(reinterpret_cast<char*>(base + ctx.r4.u32), kTitleTracks[0]);
  Store(base, kNewStream, kVtable); Store(base, kVtable, kDestroy);
  sub_82757F50(ctx, base);
  CHECK_TRUE(loaded.starts_with("songs/")); // native ARK path, without a device alias
  sub_82758B98(ctx, base);
  std::set<std::string> heard;
  for (size_t i = 0; i < 3; ++i) {
    sub_827586D8(ctx, base);
    const auto snapshot = NowPlaying().ReadSnapshot();
    CHECK_TRUE(snapshot.available);
    CHECK_TRUE(snapshot.playback.track.source == MusicSource::kBaseGame);
    CHECK_FALSE(snapshot.playback.track.title.empty());
    bool answer = false;
    CHECK_TRUE(AnswerPlayQuery("rbbz-play/begin", &answer)); CHECK_TRUE(answer);
    CHECK_TRUE(SelectedSongKey() == snapshot.playback.track.key);
    heard.insert(SelectedSongKey());
    g_play_selection.Complete();
    if (!game.empty()) {
      const auto& track = snapshot.playback.track;
      std::vector<uint8_t> bytes;
      CHECK_FALSE(track.artwork_key.empty());
      CHECK_EQ(ReadArtwork({snapshot.epoch, track.song, track.artwork_key}, &bytes), ui::music::ArtRead::kReady);
      CHECK_EQ(bytes.size(), 43680u);
    }
    Store(base, kNewStream + 20, 6); // EOF advances instead of looping a bundled song
    sub_827586D8(ctx, base);
  }
  CHECK_EQ(heard.size(), 3u);
  sub_827586D8(ctx, base);
  const auto cursor = g_session.Cursor();
  CHECK_TRUE(nav::Post(nav::Command::kPrevious).status == nav::PostStatus::kAccepted);
  sub_827586D8(ctx, base);
  CHECK_EQ(g_session.Cursor(), cursor - 1);
  CHECK_TRUE(loaded.starts_with("songs/"));
  CHECK_TRUE(nav::Post(nav::Command::kNext).status == nav::PostStatus::kAccepted);
  sub_827586D8(ctx, base);
  CHECK_EQ(g_session.Cursor(), cursor);
  CHECK_EQ(g_cache.Size(), 0u);
  CHECK_FALSE(g_queue_started);
  CHECK_TRUE(nav::Post(nav::Command::kPlayPause).status == nav::PostStatus::kAccepted);
  sub_827586D8(ctx, base);
  CHECK_TRUE(NowPlaying().ReadSnapshot().playback.state == TransportState::kPaused);
  CHECK_TRUE(nav::Post(nav::Command::kPlayPause).status == nav::PostStatus::kAccepted);
  sub_827586D8(ctx, base);
  CHECK_TRUE(NowPlaying().ReadSnapshot().playback.state == TransportState::kPlaying);

  test::BeginCase("bundled and DLC catalogs deduplicate and share one session");
  const auto song = g_session.Sources().front();
  CHECK_EQ(g_session.Discover(0, {{"menumusic0", song.stream, song.song_key},
                                 {"menumusic0", "songs/dlc/dlc", "DlcSong"}}), 1u);
  CHECK_EQ(g_session.Sources().size(), 4u);
  CHECK_TRUE(PackageReady(kBasePackage));
  CHECK_FALSE(PackageReady(0));
  MountedPackage ready{"\\Device\\ReadyMusic"};
  CHECK_TRUE(g_cache.Insert(0, &ready));
  CHECK_TRUE(PackageReady(0));

  g_session = MusicSession{};
  g_cache = MusicMountCache<MountedPackage>{};
  g_base_archive = {};
  g_file_system = nullptr;
  g_playback.Stop(); g_play_selection.Stop();
  g_current_index = g_pending_index = -1; g_stream_song = kNoIndex;
  g_watch = g_watch_title = false;
  loads = starts = stops = destroys = polls = 0;
}

void TestColdOpeningPublication() {
  using namespace rb_blitz::shell_music;
  rb_blitz::test::BeginCase("a cold package publishes one random DLC opener before the full catalog");
  const auto root = std::filesystem::temp_directory_path() /
      ("rbbz-opening-" + std::to_string(NowMs()));
  std::filesystem::create_directory(root);
  auto vfs_owner=REX_INTERFACE(rex::filesystem::IFileSystemFactory)->Create();
  auto& vfs=*vfs_owner;
  g_file_system = &vfs;
  g_session = MusicSession{};
  g_cache = MusicMountCache<MountedPackage>{};
  g_session.Discover(kBasePackage, {{"", "songs/base/base", "BundledSong"}});
  g_session.DiscoveryComplete();
  g_packages.clear();
  g_probing_package = 0;
  CHECK_EQ(ReadyNextPositionLocked(), kNoIndex);
  PreparedPackage failed;
  failed.index = 0;
  CHECK_TRUE(PublishPackage(failed));
  CHECK_FALSE(g_probing_package.has_value());
  CHECK_TRUE(ReadyNextPositionLocked() != kNoIndex);
  g_session = MusicSession{};
  g_session.Discover(kBasePackage, {{"", "songs/base/base", "BundledSong"}});
  g_session.RequireCompleteDiscovery();
  g_packages = {root, root};
  g_catalog_pending = std::make_shared<MusicCatalog>();
  g_catalog_pending->push_back({root, {}, {}});
  g_catalog_pending->push_back({root, {}, {}});
  g_opening_selected = false;
  g_probing_package = 0;
  g_enabled = g_menu_music_enabled = true;
  g_buffers = {kPath};
  PreparedPackage prepared;
  prepared.index = 0;
  prepared.device = MakePreparedView(MountPath(0), root);
  CHECK_TRUE(prepared.device != nullptr);
  prepared.songs = {{"menumusic0", "songs/a/a", "SongA"},
                    {"menumusic0", "songs/b/b", "SongB"}};
  CHECK_TRUE(PublishPackage(prepared));
  CHECK_TRUE(g_opening_selected);
  CHECK_EQ(g_session.Playlist().size(), 1u);
  CHECK_TRUE(g_session.SongAt(0) >= 1);
  CHECK_TRUE(g_cache.Contains(0));
  CHECK_TRUE(!g_catalog_pending->at(0).songs.empty());
  QueueScannedLibraryPaths({root}, false);
  ApplyScannedLibraryPathsLocked();
  const auto native = g_native_packages.at(root);
  g_queue.Reset();
  g_queue.Start([](size_t) -> std::optional<PreparedPackage> { return {}; });
  g_queue_started = true;
  g_opening_packages = {1};
  g_opening_cursor = 0;
  g_probed_scanned_package = false;
  SchedulePreparationLocked();
  CHECK_TRUE(g_probing_package == native);
  g_queue.Reset();
  g_queue_started = false;
  PreparedPackage successor;
  successor.index = native;
  successor.device = MakePreparedView(MountPath(native), root);
  CHECK_TRUE(successor.device != nullptr);
  successor.songs = {{"menumusic2", "songs/next/next", "NextSong"}};
  CHECK_TRUE(PublishPackage(successor));
  CHECK_EQ(g_session.Playlist().size(), 2u);
  CHECK_TRUE(g_cache.Contains(native));
  CHECK_TRUE(NextPathLocked().starts_with("menumusic0:"));
  rb_blitz::test::BeginCase("Next works before a cold catalog finishes");
  std::array<uint8_t, 65536> memory{};
  auto* base = memory.data();
  PPCContext ctx{};
  ctx.r1.u32 = 0xF000; ctx.r3.u32 = kMusic; ctx.r31.u64 = 0xABCDEF;
  g_music = kMusic;
  QueueMusicSettings(true, true, false);
  g_navigation_enabled = g_watch = true;
  g_watch_title = g_waiting_for_pool = false;
  g_nav_target = kNoIndex;
  g_nav_title_target = -1;
  g_nav_started = false;
  g_nav_request = nav::Request{1, 0, nav::Command::kNext, nav::Producer::kControlsPage};
  Store(base, kMusic + kStreamOffset, kOldStream);
  Store(base, kOldStream, kVtable);
  Store(base, kVtable, kDestroy);
  Store(base, kOldStream + 20, 3);
  Store(base, kOldStream + kPositionOffset, 100);
  ApplyNavigatorCommand(base, ctx, kMusic);
  CHECK_EQ(g_session.Cursor(), 1u);
  CHECK_TRUE(loaded.starts_with("menumusic2:"));
  CHECK_TRUE(g_nav_started);
  g_nav_request.reset();
  g_nav_started = false;
  g_nav_target = kNoIndex;
  g_watch = false;
  g_catalog_pending.reset();
  g_cache = MusicMountCache<MountedPackage>{};
  CHECK_TRUE(vfs.Unmount(MountPath(0)).has_value());
  CHECK_TRUE(vfs.Unmount(MountPath(native)).has_value());
  QueueScannedLibraryPaths({});
  ApplyScannedLibraryPathsLocked();
  g_session = MusicSession{};
  g_play_selection.Stop();
  g_current_index = g_pending_index = -1;
  g_file_system = nullptr;
  loads = starts = stops = destroys = polls = 0;
  std::filesystem::remove(root);
}

void TestAsyncStartup(bool bundled) {
  using namespace rb_blitz::shell_music;
  using namespace std::chrono_literals;
  rb_blitz::test::BeginCase("a blocked startup mount stays silent without blocking Load or close");
  auto entered = std::make_shared<std::promise<void>>();
  auto release = std::make_shared<std::promise<void>>();
  auto released = release->get_future().share();
  auto started = entered->get_future();
  mount_gate = [entered, released] { entered->set_value(); released.wait(); };
  auto vfs = REX_INTERFACE(rex::filesystem::IFileSystemFactory)->Create();
  g_file_system = vfs.get();
  QueueMusicSettings(true, false, false);
  g_enabled = g_menu_music_enabled = true;
  g_navigation_enabled = false;
  g_buffers = {kPath};
  g_packages = {"blocked-startup-package"};
  if (bundled) g_session.Discover(kBasePackage, {{"", "songs/base/base", "BundledSong"}});
  // A cached catalog chooses this DLC song even while its device is blocked.
  // The ready bundled song must not replace it just because it loads faster.
  const auto dlc_id = g_session.Sources().size();
  g_session.Discover(0, {{"menumusic0", "songs/dlc/dlc", "DlcSong"}});
  g_session.DiscoveryComplete();
  g_session.RequireCompleteDiscovery();
  for (unsigned seed = 0;; ++seed) {
    auto trial = g_session;
    std::mt19937 rng(seed);
    trial.PlanAhead(rng);
    if (trial.SongAt(0) == dlc_id) { g_session = std::move(trial); break; }
  }
  g_next_package = g_packages.size();
  StartQueuedPool();
  CHECK_TRUE(started.wait_for(5s) == std::future_status::ready);
  CHECK_EQ(g_next_package, 1u);
  CHECK_EQ(g_session.SongAt(0), dlc_id);
  CHECK_TRUE(HasPool());
  std::array<uint8_t, 65536> memory{};
  PPCContext ctx{};
  ctx.r1.u32 = 0xF000; ctx.r3.u32 = kMusic; ctx.r4.u32 = 0x2000; ctx.r31.u64 = 0xABCDEF;
  memory[kMusic + 60] = 1;  // Retail initializes the player for a memory preload.
  std::strcpy(reinterpret_cast<char*>(memory.data() + ctx.r4.u32), kTitleTracks[0]);
  auto readiness = ctx;
  sub_82757A88(readiness, memory.data());
  CHECK_EQ(readiness.r3.u32, 0u);
  sub_82757F50(ctx, memory.data());
  CHECK_EQ(loads, 0u);
  readiness.r3.u32 = kMusic;
  sub_82757A88(readiness, memory.data());
  CHECK_EQ(readiness.r3.u32, 1u);  // The title screen can enter before the mount finishes.
  constexpr uint32_t other_music = kMusic + 0x100;
  memory[other_music + 60] = 1;
  readiness.r3.u32 = other_music;
  sub_82757A88(readiness, memory.data());
  CHECK_EQ(readiness.r3.u32, 0u);
  sub_82758B98(ctx, memory.data());
  CHECK_EQ(starts, 0u);
  CHECK_TRUE(g_waiting_for_pool);
  CHECK_FALSE(g_watch_title);
  CHECK_EQ(g_session.SongAt(0), dlc_id);
  CHECK_EQ(g_cache.Size(), 0u);
  CloseQueuedPool(); // must return while the worker is still blocked
  release->set_value();
  g_file_system = nullptr;
}

void TestColdCatalog() {
  using namespace rb_blitz::shell_music;
  using namespace std::chrono_literals;
  rb_blitz::test::BeginCase("cold catalog starts off thread before the menu and waits for a complete draw");
  auto entered = std::make_shared<std::promise<void>>();
  auto release = std::make_shared<std::promise<void>>();
  auto released = release->get_future().share();
  auto started = entered->get_future();
  std::atomic<unsigned> mounts{0};
  mount_gate = [entered, released, &mounts] {
    if (++mounts == 1) { entered->set_value(); released.wait(); }
  };
  g_enabled = g_menu_music_enabled = true;
  g_buffers = {kPath};
  g_catalog_pending = std::make_shared<MusicCatalog>();
  for (unsigned i = 0; i < 17; ++i) {
    g_packages.push_back("cold-missing-fixture-" + std::to_string(i));
    g_catalog_pending->push_back({g_packages.back(), {}, {}});
  }
  g_opening_packages.resize(g_packages.size());
  std::iota(g_opening_packages.begin(), g_opening_packages.end(), size_t{0});
  std::shuffle(g_opening_packages.begin(), g_opening_packages.end(), g_rng);
  g_opening_cursor = 0;
  g_opening_selected = false;
  const auto root = std::filesystem::temp_directory_path() / ("rbbz-cold-catalog-" + std::to_string(NowMs()));
  g_catalog_path = root / "catalog.cache";
  g_session.Discover(kBasePackage, {{"", "songs/base/base", "BundledSong"}});
  g_session.RequireCompleteDiscovery();
  main_menu = false;
  StartQueuedPool();
  CHECK_TRUE(started.wait_for(5s) == std::future_status::ready);
  CHECK_FALSE(g_queue.Idle());
  g_session.PlanAhead(g_rng);
  CHECK_TRUE(g_session.Playlist().empty());
  release->set_value();
  const auto deadline = std::chrono::steady_clock::now() + 5s;
  while (g_catalog_pending && std::chrono::steady_clock::now() < deadline) {
    PublishQueuedPool(true);
    std::this_thread::yield();
  }
  CHECK_FALSE(bool(g_catalog_pending));
  CHECK_EQ(g_opening_cursor, 17u);
  CHECK_EQ(mounts, 34u); // random package probes, then the complete catalog
  CHECK_TRUE(g_session.DiscoveryFinished());
  CHECK_TRUE(NextPathLocked() == "songs/base/base"); // only after the missing package has been accounted for
  CHECK_EQ(g_cache.Size(), 0u);
  CloseQueuedPool();
  std::filesystem::remove(g_catalog_path);
  std::filesystem::remove(root);
}

void TestUnfingerprintableCatalogRefills() {
  using namespace rb_blitz::shell_music;
  using namespace std::chrono_literals;
  rb_blitz::test::BeginCase("cold playback keeps refilling from packages that mount without file stats");
  constexpr size_t package_count = 16;
  const auto root = std::filesystem::temp_directory_path() /
      ("rbbz-music-brokered-" + std::to_string(NowMs()));
  std::filesystem::create_directory(root);
  auto vfs = REX_INTERFACE(rex::filesystem::IFileSystemFactory)->Create();
  g_file_system = vfs.get();
  g_enabled = g_menu_music_enabled = true;
  g_buffers = {kPath};
  g_catalog_path = root / "catalog.cache";
  g_catalog_pending = std::make_shared<MusicCatalog>();
  g_session.Discover(kBasePackage, {{"", "songs/base/a", "BaseA"},
                                   {"", "songs/base/b", "BaseB"},
                                   {"", "songs/base/c", "BaseC"}});
  g_session.RequireCompleteDiscovery();
  for (size_t index = 0; index < package_count; ++index) {
    auto source = root / ("fixture" + std::to_string(index));
    g_packages.push_back(source);
    g_catalog_pending->push_back({std::move(source), {}, {}});
    g_opening_packages.push_back(index);
  }
  std::shuffle(g_opening_packages.begin(), g_opening_packages.end(), g_rng);
  CHECK_FALSE(catalog::Identity(g_packages.front()).has_value());
  // Simulate a platform broker supplying a usable mount for a path that
  // std::filesystem cannot stat. The guest audio calls are still test doubles.
  mount_fixture = [&root](const std::string& path, const std::filesystem::path& source) {
    return MakePreparedView(path, root, source.filename().string());
  };
  const auto cleanup = rex::ScopeGuard([&] {
    DrainQueuedPool();
    mount_fixture = {};
    g_file_system = nullptr;
    vfs.reset();
    std::filesystem::remove(g_catalog_path);
    std::filesystem::remove(root);
  });
  StartQueuedPool();
  const auto wait_for = [](auto ready) {
    const auto deadline = std::chrono::steady_clock::now() + 5s;
    while (!ready() && std::chrono::steady_clock::now() < deadline) {
      PublishQueuedPool(true);
      std::this_thread::sleep_for(1ms);
    }
    return ready();
  };
  CHECK_TRUE(wait_for([] { return !g_catalog_pending; }));
  CHECK_EQ(g_opening_cursor, 1 + MusicSession::kAhead);
  CHECK_EQ(g_session.Sources().size(), package_count + 3);
  CHECK_EQ(g_session.UpcomingCount(), 1 + MusicSession::kAhead);
  std::ifstream cache(g_catalog_path, std::ios::binary);
  const std::string bytes((std::istreambuf_iterator<char>(cache)), {});
  cache.close();
  MusicCatalog cached;
  CHECK_TRUE(catalog::Decode(bytes, &cached));
  CHECK_EQ(cached.size(), package_count);
  for (const auto& record : cached) {
    CHECK_FALSE(record.identity.has_value());
    CHECK_TRUE(record.songs.empty());
  }

  std::array<uint8_t, 65536> memory{};
  auto* base = memory.data();
  PPCContext ctx{};
  ctx.r1.u32 = 0xF000;
  ctx.r3.u32 = g_music = kMusic;
  ctx.r31.u64 = 0xABCDEF;
  Store(base, kNewStream, kVtable);
  Store(base, kVtable, kDestroy);
  std::set<std::string> played;
  g_waiting_for_pool = true;
  for (size_t count = 0; count < package_count + 3; ++count) {
    const bool ready = wait_for(HasReadyNext);
    CHECK_TRUE(ready);
    if (!ready) break;
    sub_827586D8(ctx, base);
    CHECK_EQ(loads, count + 1);
    CHECK_TRUE(played.insert(loaded).second);
    CHECK_TRUE(g_cache.Size() <= MusicSession::kResidentLimit);
    Store(base, kNewStream + 20, 6);
  }
  CHECK_EQ(played.size(), package_count + 3);
}

void TestColdHiddenSongs() {
  using namespace rb_blitz::shell_music;
  using namespace std::chrono_literals;
  namespace library = rb_blitz::library;
  rb_blitz::test::BeginCase("cold DLC opens before either catalog is ready and skips hidden songs");
  const auto root = std::filesystem::temp_directory_path() /
      ("rbbz-music-cold-hidden-" + std::to_string(NowMs()));
  std::filesystem::create_directory(root);
  CHECK_TRUE(library::InitializeState(root));
  auto vfs = REX_INTERFACE(rex::filesystem::IFileSystemFactory)->Create();
  g_file_system = vfs.get();
  g_enabled = g_menu_music_enabled = true;
  g_buffers = {kPath};
  g_catalog_path = root / "catalog.cache";
  g_catalog_pending = std::make_shared<MusicCatalog>();
  const auto cleanup = rex::ScopeGuard([&] {
    DrainQueuedPool();
    mount_fixture = {};
    metadata_fixture = {};
    g_file_system = nullptr;
    vfs.reset();
    std::filesystem::remove(g_catalog_path);
    std::filesystem::remove(root / "song_management.json");
    std::filesystem::remove(root / "song_management.json.lock");
    std::filesystem::remove(root);
  });
  g_session.Discover(kBasePackage, {{"", "songs/base/base", "BundledSong"}});
  g_session.RequireCompleteDiscovery();
  g_packages = {root / "Hidden", root / "Unverified", root / "Visible"};
  for (const auto& path : g_packages) g_catalog_pending->push_back({path, {}, {}});
  g_opening_packages = {0, 1, 2};
  mount_fixture = [&root](const std::string& path, const std::filesystem::path& source) {
    return MakePreparedView(path, root, source.filename().string());
  };
  metadata_fixture = [](rb_blitz::fs::PackageView& view, std::vector<uint8_t>* bytes) {
    const auto key = view.Nodes()[2].info.name.substr(0, view.Nodes()[2].info.name.size() - 5);
    if (bytes && key != "Unverified") bytes->assign(key.begin(), key.end());
    return std::vector<SongMetadata>{{key, "songs/" + key}};
  };
  const auto hidden = library::ReadPackage(g_packages[0]);
  const auto visible = library::ReadPackage(g_packages[2]);
  CHECK_TRUE(hidden && visible);
  if (!hidden || !visible) return;
  CHECK_TRUE(library::Hide(hidden->songs.front().identity, library::HideReason::kManual));
  // A partial cache can already have the visible song's metadata. The demand
  // result must update visibility even though it cannot add a new song ID.
  DiscoverSessionSongs(2, {{"menumusic2", "songs/Visible", "Visible"}});
  CHECK_TRUE(g_session.Hidden(1));

  StartQueuedPool();
  const auto deadline = std::chrono::steady_clock::now() + 5s;
  while (!HasReadyNext() && std::chrono::steady_clock::now() < deadline) {
    PublishQueuedPool(true);
    std::this_thread::sleep_for(1ms);
  }
  CHECK_TRUE(HasReadyNext());
  CHECK_TRUE(g_catalog_pending != nullptr);
  CHECK_FALSE(library::CatalogReady());
  CHECK_TRUE(g_session.Hidden(2));
  CHECK_TRUE(g_session.Hidden(3));
  CHECK_TRUE(NextPathLocked().starts_with("menumusic2:"));
  library::PublishPackages({*hidden, *visible});
  UpdateSongVisibilityLocked();
  CHECK_TRUE(g_session.Usable(1));
  CHECK_TRUE(g_session.Hidden(2));
}

int main(int argc, char** argv) {
  class MusicRuntimeApp final : public FileServiceApp {
   public:
    explicit MusicRuntimeApp(bool test_features) : test_features_(test_features) {}
   protected:
    rex::Result<void> OnConfigure(rex::SettingsRegistry& settings) override {
      REX_TRY_VOID(FileServiceApp::OnConfigure(settings));
      REX_TRY_VOID(rb_blitz::settings::RegisterTitleSettings(settings));
      // Restart settings describe this boot only while configuration is still open.
      if (test_features_) TestMusicFeatureConfiguration();
      return rex::Ok();
    }
   private:
    bool test_features_;
  } app(argc == 1);
  CHECK_TRUE(app.Init(rex::CLIArgList::Parse(std::span<const std::string>{})).has_value());
  g_mount_diagnostics=REX_INTERFACE(rex::filesystem::IMountDiagnostics);
  CHECK_TRUE(g_mount_diagnostics != nullptr);
  const auto finish=rex::ScopeGuard([&] { rb_blitz::shell_music::DrainQueuedPool(); app.Shutdown(); });

  if (argc == 2 && std::string_view(argv[1]) == "--cold-catalog") {
    TestColdCatalog();
    return rb_blitz::test::Finish();
  }
  if (argc == 2 && std::string_view(argv[1]) == "--cold-refill") {
    TestUnfingerprintableCatalogRefills();
    return rb_blitz::test::Finish();
  }
  if (argc == 2 && std::string_view(argv[1]) == "--cold-hidden-songs") {
    TestColdHiddenSongs();
    return rb_blitz::test::Finish();
  }
  if (argc == 2 && (std::string_view(argv[1]) == "--startup-blocked" ||
                    std::string_view(argv[1]) == "--startup-no-base")) {
    TestAsyncStartup(std::string_view(argv[1]) == "--startup-blocked");
    return rb_blitz::test::Finish();
  }
  if (argc == 2) {
    TestBundledMusic(argv[1]);
    return rb_blitz::test::Finish();
  }
  TestNativeLibraryPublication();
  TestBundledMusic();
  TestEarlyCatalogValidation();
  TestArtworkRead();
  using namespace rb_blitz::shell_music;
  TestNavigatorRuntime();
  TestRapidPreviousDuringRestart();
  TestNativePauseRuntime();
  TestLoadingPreservesBootSong();
  TestNativeStartReplacesLoadingStream();
  TestColdOpeningPublication();
  rb_blitz::test::BeginCase("a pending library song stays silent until its source is ready");
  std::array<uint8_t, 65536> memory{};
  auto* base = memory.data();
  PPCContext ctx{};
  ctx.r1.u32 = 0xF000;
  ctx.r3.u32 = kMusic;
  ctx.r31.u64 = 0xABCDEF;
  g_music = kMusic;
  QueueMusicSettings(true, false, false);
  g_navigation_enabled = false;
  g_enabled = g_menu_music_enabled = g_waiting_for_pool = true;
  // Retail shell tracks preload from memory. A deferred DLC opener must
  // switch to file streaming before its Load call, as an immediate opener does.
  base[kMusic + 60] = 1;
  g_watch = g_watch_title = false;
  g_buffers = {kPath};
  g_heartbeat_at = std::chrono::steady_clock::now();
  Store(base, kMusic + kStreamOffset, 0);
  Store(base, kOldStream, kVtable);
  Store(base, kVtable, kDestroy);
  Store(base, kNewStream, kVtable);
  g_session.Discover(0, {{"menumusic0", "songs/failed/audio", "FailedStartup"}});
  g_session.PlanAhead(g_rng);
  g_session.Select(0);
  g_session.Failed(0);
  sub_827586D8(ctx, base);
  CHECK_EQ(loads, 0u);
  CHECK_EQ(polls, 0u);
  CHECK_FALSE(g_watch_title);

  // This device object needs no initialization or file I/O here.
  MountedPackage ready{"\\Device\\ReadyMusic"};
  g_session.Discover(1, {{"menumusic1", "songs/next/audio", "QueuedSong"}});
  CHECK_TRUE(g_cache.Insert(1, &ready));
  sub_827586D8(ctx, base);
  CHECK_EQ(loads, 1u);
  CHECK_EQ(starts, 1u);
  CHECK_EQ(stops, 0u);
  CHECK_EQ(destroys, 0u);
  CHECK_EQ(polls, 1u);
  CHECK_TRUE(loaded == "menumusic1:songs/next/audio");
  CHECK_TRUE(g_watch);
  CHECK_FALSE(g_watch_title);
  CHECK_FALSE(g_waiting_for_pool);
  CHECK_EQ(g_pending_index, 1u);
  CHECK_EQ(g_stream_song, 1u);

  sub_827586D8(ctx, base); // advancing successor publishes its actual audible ID
  CHECK_EQ(loads, 1u);
  CHECK_EQ(g_current_index, 1u);
  CHECK_TRUE(SelectedSongKey() == "QueuedSong");

  rb_blitz::test::BeginCase("an exhausted library waits silently after EOF");
  Store(base, kNewStream + 20, 6);
  sub_827586D8(ctx, base);
  CHECK_EQ(loads, 1u);
  CHECK_TRUE(g_waiting_for_pool);
  CHECK_FALSE(g_watch_title);

  rb_blitz::test::BeginCase("a failed pre-A startup song starts recovery preparation immediately");
  g_session = MusicSession{};
  g_session.Discover(0, {{"menumusic0", "songs/startup/audio", "StartupSong"}});
  g_session.PlanAhead(g_rng);
  CHECK_TRUE(g_session.Select(0));
  g_cache = MusicMountCache<MountedPackage>{};
  CHECK_TRUE(g_cache.Insert(0, &ready));
  g_packages = {"fixture-startup", "fixture-successor"};
  g_next_package = 1;
  CHECK_FALSE(g_queue_started);
  g_watch = true;
  g_watch_title = g_waiting_for_pool = false;
  g_pending_index = 0;
  g_current_index = -1;
  g_playing_name = "StartupSong";
  g_playback.Begin(NowMs() - Playback::kStartupDeadlineMs - 1);
  g_track_started_at = std::chrono::steady_clock::now() - std::chrono::seconds(16);
  Store(base, kMusic + kStreamOffset, 0);
  sub_827586D8(ctx, base);
  CHECK_TRUE(g_queue_started);
  CHECK_FALSE(g_watch_title);
  CHECK_TRUE(g_waiting_for_pool);
  CHECK_EQ(loads, 1u);
  CloseQueuedPool();

  rb_blitz::test::BeginCase("hidden built-in and DLC songs leave the live rotation independently");
  namespace library = rb_blitz::library;
  const auto state = std::filesystem::temp_directory_path() /
      ("rbbz-music-hidden-" + std::to_string(NowMs()));
  CHECK_TRUE(library::InitializeState(state));
  library::SetBuiltInSongs("test", {{{}, "Bundled", "Bundled", {}, {}}});
  const auto built_in = library::BuiltInSongIdentity("test", "Bundled");
  const library::Package package{std::string(64, 'a'), "Pack", "fixture-pack", {
      {library::DlcSongIdentity(std::string(64, 'a'), "Hidden"), "Hidden", "Hidden", {}, {}},
      {library::DlcSongIdentity(std::string(64, 'a'), "Sibling"), "Sibling", "Sibling", {}, {}}}};
  library::PublishPackages({package});
  CHECK_TRUE(library::Hide(built_in, library::HideReason::kManual));
  CHECK_TRUE(library::Hide(package.songs[0].identity, library::HideReason::kManual));
  g_session = MusicSession{};
  g_packages = {package.path};
  DiscoverSessionSongs(kBasePackage, {{"", "songs/base/base", "Bundled"}});
  DiscoverSessionSongs(0, {{"menumusic0", "songs/hidden/hidden", "Hidden"},
                           {"menumusic0", "songs/sibling/sibling", "Sibling"}});
  g_session.PlanAhead(g_rng);
  CHECK_TRUE(g_session.Hidden(0));
  CHECK_TRUE(g_session.Hidden(1));
  CHECK_TRUE(g_session.Usable(2));
  CHECK_EQ(g_session.SongAt(g_session.NextPosition()), 2u);
  CHECK_TRUE(library::UnhideAll());
  UpdateSongVisibilityLocked();
  CHECK_TRUE(g_session.Usable(0));
  CHECK_TRUE(g_session.Usable(1));
  std::filesystem::remove(state / "song_management.json");
  std::filesystem::remove(state / "song_management.json.lock");
  std::filesystem::remove(state);
  return rb_blitz::test::Finish();
}
