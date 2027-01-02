// SPDX-License-Identifier: GPL-2.0-only
// Track the native work across the connect panel's entire discovery attempt.
// The authored panel feeds the result into its existing progress Flow.
#include "settings/runtime_values.h"
#include "hooks/content_progress.h"
#include "diag/boot_heartbeat.h"
#include "settings/boot.h"
#include "platform/runtime_symbol.h"
#include <atomic>
#include <chrono>
#include <mutex>
#include <rex/ui/ui_system.h>
#include "settings/runtime_settings.h"
#include <rex/ppc/hook.h>
#include <rex/logging/log_category.h>
#include <rex/kernel/title_runtime.h>
#include <rex/kernel/object/object_table.h>
#include <rex/kernel/object/file_object.h>
#include <rex/filesystem/file.h>
#include <rex/xam/enumeration_info.h>
#include <rex/memory/endian.h>
#include <rex/types.h>


REX_EXTERN(__imp__sub_82759190);  // the engine's own push into the panel
REX_EXTERN(__imp__sub_82759308);
REX_EXTERN(__imp__sub_827593A8);
REX_EXTERN(__imp__sub_827593B8);
REX_EXTERN(__imp__sub_827593C8);

namespace {
using namespace rb_blitz::content_progress;
std::mutex g_mutex;
Model g_model;
// The engine's progress object (its constructor returns it: +4 panel, +8 current, +12
// total). Written once, on the guest thread that builds the panel; read on the thread that
// enumerates. Zero until then.
std::atomic<uint32_t> g_object{0};
int g_delivered_percent = -2;
Phase g_delivered_phase = Phase::kIdle;
bool g_authored_view = false;
bool g_view_open = false;
bool g_return_requested = false;
uint64_t g_native_increments = 0;
int64_t g_start_us = 0;
int64_t g_last_enum_us = 0;
uint64_t g_metadata_reads = 0, g_cache_reads = 0, g_cache_writes = 0;
int64_t g_metadata_us = 0, g_cache_read_us = 0, g_cache_write_us = 0;

int64_t NowMicros() {
  return std::chrono::duration_cast<std::chrono::microseconds>(
      std::chrono::steady_clock::now().time_since_epoch()).count();
}
uint32_t Be32(const uint8_t* p) {
  return rex::memory::load_and_swap<uint32_t>(p);
}
bool OwnsDisplay(uint32_t object) {  // g_mutex held
  return g_view_open && object == g_object.load(std::memory_order_relaxed);
}
using ImportFunc = void (*)(PPCContext&, uint8_t*);
ImportFunc ResolveImport(const char* symbol) {
  return reinterpret_cast<ImportFunc>(rb_blitz::platform::ResolveRuntimeSymbol(symbol));
}
void Forward(const char* symbol, PPCContext& ctx, uint8_t* base) {
  // Each wrapper owns a static resolved function; no mutable cross-thread slot.
  const auto original = ResolveImport(symbol);
  if (original) original(ctx, base);
  else { ctx.r3.u32 = 0x80004005; REXLOG_ERROR("content_pipeline: missing import {}", symbol); }
}
std::atomic<bool> g_uncap_enabled{false};
std::atomic<bool> g_active{false};
std::atomic<uint64_t> g_generation{0};

// kIdle -> kFreeing -> kFreed -> kRestoring -> kIdle, claimed by the guest thread and completed
// by the UI task that performs the write. One transition at a time is the whole synchronisation,
// and a request that finds the machine in any other state is simply not wanted.
enum class Pacing { kIdle, kFreeing, kFreed, kRestoring };

std::atomic<Pacing> g_pacing{Pacing::kIdle};
std::mutex g_pacing_mutex;
rex::ui::IUISystem* g_ui = nullptr;  // Cleared before the app releases its UI service.
std::string g_player_vsync;  // what to put back, under g_pacing_mutex, while kFreed
std::atomic<bool> g_restore_requested{false};
void RequestFrameRateRestore(const char* why);

// `vsync` is defined by the SDK GPU settings owner, so it is read and written by name:
// REXCVAR_GET would need a storage symbol this module does not define.
bool PacingIsFree(const std::string& value) { return value == "false" || value == "0"; }

// UI thread: enter the discovery pacing phase.
void FreeFrameRate() {
#if defined(RB_BLITZ_IOS) || defined(RB_BLITZ_ANDROID)
  // Keep the discovery state for timing consumers and honor the saved FPS cap.
  g_pacing.store(Pacing::kFreed);
  if (g_restore_requested.load()) RequestFrameRateRestore("completion raced pacing startup");
#else
  const std::string before = rb_blitz::settings::InspectRuntimeSetting("vsync").active_value;
  if (!PacingIsFree(before)) {
    if (before.empty() ||
        !rb_blitz::settings::WriteRuntimeSetting("vsync", "false", rex::SettingLayer::kRuntime).accepted() ||
        !PacingIsFree(rb_blitz::settings::InspectRuntimeSetting("vsync").active_value)) {
      REXLOG_WARN("content_progress: could not free the frame rate for the discovery (vsync = "
                  "{}); the phase runs at the player's own frame rate",
                  before.empty() ? "unknown" : before);
      g_pacing.store(Pacing::kIdle);
      return;
    }
    std::lock_guard lock(g_pacing_mutex);
    g_player_vsync = before;
  }
  g_pacing.store(Pacing::kFreed);
  if (g_restore_requested.load()) RequestFrameRateRestore("completion raced pacing startup");
  REXLOG_INFO("content_progress: the frame rate is free for the discovery (vsync false, was {}); "
              "the player's own value goes back when the usable menu is ready",
              before);
#endif
}

// UI thread: put the player's value back.
void RestoreFrameRate() {
  std::string intended;
  {
    std::lock_guard<std::mutex> lock(g_pacing_mutex);
    intended = g_player_vsync;
  }
  if (intended.empty()) {
    g_pacing.store(Pacing::kIdle);
    return;
  }
  if (!rb_blitz::settings::WriteRuntimeSetting("vsync", intended, rex::SettingLayer::kRuntime).accepted() ||
      rb_blitz::settings::InspectRuntimeSetting("vsync").active_value != intended) {
    REXLOG_WARN("content_progress: could not restore vsync = {} after discovery", intended);
    g_pacing.store(Pacing::kIdle);
    return;
  }
  {
    std::lock_guard lock(g_pacing_mutex);
    g_player_vsync.clear();
  }
  g_pacing.store(Pacing::kIdle);
  REXLOG_INFO("content_progress: the frame rate is the player's own again (vsync = {})", intended);
}

// Queue setting writes on the owning UI thread. A closing or later launch retires
// queued requests before they can touch settings from another content attempt.
void SchedulePacing(bool free) {
  std::lock_guard lock(g_pacing_mutex);
  if (!g_active.load() || !g_ui) return;
  const auto generation = g_generation.load();
  g_ui->PostTask([generation, free] {
    if (!g_active.load() || generation != g_generation.load()) return;
    if (free) FreeFrameRate(); else RestoreFrameRate();
  });
}

void ScheduleAsyncCompilationRestore() {
  std::lock_guard lock(g_pacing_mutex);
  if (!g_active.load() || !g_ui) return;
  const auto generation = g_generation.load();
  g_ui->PostTask([generation] {
    if (!g_active.load() || generation != g_generation.load()) return;
    if (auto* settings = rb_blitz::settings::boot::SettingsBoot::Current())
      settings->RestoreAsyncShaderCompilation();
  });
}

// The request side runs on the guest thread and logs each transition once.
void RequestFrameRateFree(const char* why) {
  if (!g_active.load()) return;
  Pacing idle = Pacing::kIdle;
  if (!g_pacing.compare_exchange_strong(idle, Pacing::kFreeing)) {
    return;
  }
#if defined(RB_BLITZ_IOS) || defined(RB_BLITZ_ANDROID)
  REXLOG_INFO("content_progress: {}; the selected FPS limit stays active", why);
#else
  REXLOG_INFO("content_progress: {}; the host lets the frame rate run free for the discovery "
              "(temporary frame pacing)",
              why);
#endif
  g_restore_requested.store(false);
  SchedulePacing(true);
}

void RequestFrameRateRestore(const char* why) {
  if (!g_active.load()) return;
  g_restore_requested.store(true);
  Pacing freed = Pacing::kFreed;
  if (!g_pacing.compare_exchange_strong(freed, Pacing::kRestoring)) {
    return;
  }
#if defined(RB_BLITZ_IOS) || defined(RB_BLITZ_ANDROID)
  REXLOG_INFO("content_progress: {}; discovery pacing phase ended", why);
#else
  REXLOG_INFO("content_progress: {}; the frame rate goes back to the player's own", why);
#endif
  SchedulePacing(false);
}


void BeginAttempt() { // g_mutex held
  rb_blitz::diag::boot_heartbeat::Phase("content_discovery");
  g_model.Begin();
  g_start_us = NowMicros();
  g_last_enum_us = 0;
  g_native_increments = 0;
  g_metadata_reads = g_cache_reads = g_cache_writes = 0;
  g_metadata_us = g_cache_read_us = g_cache_write_us = 0;
  g_delivered_percent = -2;
  g_delivered_phase = Phase::kIdle;
  g_authored_view = g_view_open = g_return_requested = false;
  REXLOG_INFO("content_pipeline: attempt {} started", g_model.Get().attempt);
  REXLOG_INFO("dlc_load: begin attempt={} pacing={}", g_model.Get().attempt,
              g_uncap_enabled.load());
  if (g_uncap_enabled) RequestFrameRateFree("content discovery started");
}

void AbandonAttempt() {  // g_mutex held
  if (!g_model.Abandon()) return;
  const auto& p = g_model.Get();
  REXLOG_INFO("content_pipeline: abandoned attempt={} progress={}", p.attempt, p.percent);
  RequestFrameRateRestore("the connect panel left without opening a menu");
}

std::string_view PhaseName(Phase phase) {
  switch (phase) {
    case Phase::kCheckingFiles: return "checking_files";
    case Phase::kScanning: return "scanning";
    case Phase::kIndexing: return "indexing";
    case Phase::kLoadingCache: return "cache";
    case Phase::kEnumerating: return "enumerating";
    case Phase::kMounting: return "mounting";
    case Phase::kFinalizing: return "finalizing";
    case Phase::kGraphics: return "graphics";
    default: return "inactive";
  }
}

void WatchXmsg(PPCContext& ctx, uint8_t* base, const char* symbol, bool overlapped_call) {
  const bool enumerate = ctx.r3.u32 == 0xFE && ctx.r4.u32 == 0x2000E;
  const uint32_t data = overlapped_call ? ctx.r6.u32 : ctx.r5.u32;
  const uint32_t overlapped = overlapped_call ? ctx.r5.u32 : 0;
  uint32_t handle = 0, total = 0;
  uint32_t attempt = 0;
  if (enumerate && g_active.load()) {
    std::lock_guard lock(g_mutex);
    if (g_model.Get().active()) attempt = g_model.Get().attempt;
  }
  if (attempt && data) {
    const uint32_t extra = Be32(base + data + 8);
    if (extra) {
      handle = Be32(base + extra + 4);
      if (auto* info = REX_INTERFACE(rex::xam::IContentEnumerationInfo)) {
        const auto count = info->GetAggregateItemCount(handle);
        if (count && *count <= UINT32_MAX) total = static_cast<uint32_t>(*count);
      }
    }
  }
  Forward(symbol, ctx, base);
  if (!attempt || !g_active.load()) return;
  // This SDK dispatches the app synchronously even through the Async entry.
  // StartIORequestEx then returns IO_PENDING but stores the actual HRESULT in
  // XAM_OVERLAPPED.result (xam_msg.cpp / AppManager::DispatchMessageAsync).
  uint32_t result = ctx.r3.u32;
  if (overlapped && result == kPending) result = Be32(base + overlapped);
  {
    std::lock_guard lock(g_mutex);
    if (!g_model.Get().active() || g_model.Get().attempt != attempt) return;
    const auto before = g_model.Get();
    g_model.Enumerated(handle, total, result);
    g_last_enum_us = NowMicros();
    const auto& progress = g_model.Get();
    if (progress.batch != before.batch || result != kSuccess ||
        (progress.total && progress.current == progress.total)) {
      REXLOG_INFO("content_pipeline: enumeration attempt={} batch={} handle={:08X} "
                  "completed={}/{} result={:08X} elapsed_ms={:.3f}",
                  progress.attempt, progress.batch, handle, progress.current, progress.total,
                  result, (NowMicros() - g_start_us) / 1000.0);
    }
  }
}
} // namespace

namespace rb_blitz::content_progress {
bool IsFramerateUncapped() {
  const auto pacing = g_pacing.load();
  return pacing == Pacing::kFreed || pacing == Pacing::kRestoring;
}

void Close() {
  rex::ui::IUISystem* ui;
  {
    std::lock_guard lock(g_pacing_mutex);
    ui = g_ui;
  }
  if (ui && !ui->IsUIThread()) {
    if (!ui->RunSynchronous([] { Close(); }))
      REXLOG_WARN("content_progress: UI stopped before pacing cleanup could run");
    return;
  }
  bool restore = false;
  {
    std::lock_guard lock(g_pacing_mutex);
    g_active.store(false);
    g_generation.fetch_add(1);
    g_ui = nullptr;
    restore = !g_player_vsync.empty();
  }
  if (restore) RestoreFrameRate();
  g_pacing.store(Pacing::kIdle);
  g_restore_requested.store(false);
  g_uncap_enabled.store(false);
  g_object.store(0);
  std::lock_guard lock(g_mutex);
  g_model = Model{};
  g_authored_view = g_view_open = g_return_requested = false;
}

void Configure() {
  Close();
  auto* ui = REX_INTERFACE(rex::ui::IUISystem);
  {
    std::lock_guard lock(g_pacing_mutex);
    g_ui = ui;
    g_generation.fetch_add(1);
    g_active.store(true);
  }
  g_uncap_enabled.store(ui && rb_blitz::settings::title::enhancements_dlc_uncap_enumeration.Get());
  REXLOG_INFO("content_pipeline: native discovery progress configured; pacing={}",
              g_uncap_enabled.load());
}

void ObserveDiscoveryGate(Phase phase, uint32_t scanned, uint32_t scan_total) {
  if (!g_active.load()) return;
  std::lock_guard lock(g_mutex);
  if (!g_model.Get().active()) BeginAttempt();
  if (phase == Phase::kEnumerating) g_model.StartEnumeration();
  else if (phase == Phase::kCheckingFiles) g_model.CheckingFiles(scanned, scan_total);
  else g_model.WaitingForSources(phase == Phase::kIndexing, scanned, scan_total);
}

void ObserveGraphics(uint64_t current, uint64_t total) {
  std::lock_guard lock(g_mutex);
  if (g_view_open) g_model.Graphics(current, total);
}

bool ViewQuery(std::string_view path, uint32_t* answer) {
  constexpr std::string_view prefix = "rbbz-discovery/";
  if (!path.starts_with(prefix)) return false;
  path.remove_prefix(prefix.size());
  *answer = path == "fill" ? uint32_t(-1) : 0;
  if (!g_active.load()) return true;
  std::lock_guard lock(g_mutex);
  if (path == "enter") {
    if (g_authored_view && g_model.Get().active()) AbandonAttempt();
    if (!g_model.Get().active()) BeginAttempt();
    g_authored_view = g_view_open = true;
  } else if (path == "return") {
    g_return_requested = g_view_open && g_model.Get().active();
  } else if (path == "leave") {
    g_view_open = false;
    if (!g_return_requested) AbandonAttempt();
  } else if (path == "phase") {
    if (g_view_open) *answer = static_cast<uint32_t>(g_model.Get().phase);
  } else if (path == "scan_total" || path == "scanned") {
    const auto& p = g_model.Get();
    if (g_view_open && (p.phase == Phase::kScanning || p.phase == Phase::kCheckingFiles))
      *answer = path == "scan_total" ? p.scan_total : p.scanned;
  } else if (path == "fill" && g_view_open) {
    const auto& p = g_model.Get();
    *answer = static_cast<uint32_t>(p.percent);
    if (p.percent != g_delivered_percent || p.phase != g_delivered_phase) {
      REXLOG_INFO("content_pipeline: progress attempt={} phase={} percent={} scanned={}/{}",
                  p.attempt, PhaseName(p.phase), p.percent, p.scanned, p.scan_total);
      g_delivered_percent = p.percent;
      g_delivered_phase = p.phase;
    }
  }
  return true;
}

void ObserveScreen(std::string_view screen, std::string_view panel, std::string_view focus,
                   bool available) {
  if (!g_active.load()) return;
  std::lock_guard lock(g_mutex);
  const bool discovery = screen == "server_connect_screen";
  const bool main_menu = screen == "splash_screen" && panel == "splash_panel" && focus == "start.lst";
  const bool return_menu = screen != "splash_screen" && !discovery && !panel.empty();
  const bool returned = g_authored_view ? g_return_requested && (main_menu || return_menu) : main_menu;
  if (available && returned && g_model.MenuReady()) {
    const auto& p = g_model.Get();
    REXLOG_INFO("content_pipeline: usable menu attempt={} total_ms={:.3f} "
                "after_last_enumeration_ms={:.3f} last_batch={} successful={} failures={} "
                "metadata_reads={} metadata_io_ms={:.3f} songcache_reads={} read_ms={:.3f} "
                "songcache_writes={} write_ms={:.3f} progress={}",
                p.attempt, (NowMicros() - g_start_us) / 1000.0,
                g_last_enum_us ? (NowMicros() - g_last_enum_us) / 1000.0 : 0.0,
                p.batch, p.successful, p.failures, g_metadata_reads, g_metadata_us / 1000.0,
                g_cache_reads, g_cache_read_us / 1000.0, g_cache_writes, g_cache_write_us / 1000.0,
                p.percent);
    REXLOG_INFO("dlc_load: end attempt={} total_ms={:.3f} "
                "after_last_enumeration_ms={:.3f} successful={} failures={}",
                p.attempt, (NowMicros() - g_start_us) / 1000.0,
                g_last_enum_us ? (NowMicros() - g_last_enum_us) / 1000.0 : 0.0,
                p.successful, p.failures);
    RequestFrameRateRestore("the usable main menu is current with no transition pending");
    ScheduleAsyncCompilationRestore();
    rb_blitz::diag::boot_heartbeat::Finish("usable menu");
  }
}
IoObservation BeginIo(uint32_t handle, bool write) {
  if (!g_active.load()) return {};
  auto* runtime = REX_RUNTIME();
  if (!runtime || !runtime->IsLoaded()) return {};
  auto file = runtime->GetObjectTable().Get<rex::kernel::FileObject>(handle);
  if (!file) return {};
  std::string name;
  {
    std::lock_guard lock(file->file_lock);
    if (!file->file) return {};
    name = file->file->GetInfo().name;
  }
  int kind = name == "songcache" ? (write ? 3 : 2)
             : !write && (name == "songs.dta" || name == "songs.dtb") ? 1 : 0;
  if (!kind) return {};
  std::lock_guard lock(g_mutex);
  if (!g_model.Get().active()) {
    if (kind != 2 || g_authored_view) return {};
    BeginAttempt();
  }
  if (kind == 2) g_model.LoadingCache();
  return {kind, NowMicros(), g_model.Get().attempt};
}
void EndIo(IoObservation io, uint32_t status) {
  if (!io.kind) return;
  const auto elapsed = NowMicros() - io.start_us;
  std::lock_guard lock(g_mutex);
  if (!g_model.Get().active() || g_model.Get().attempt != io.attempt) return;
  if (status == 0) {
    if (io.kind == 1) { ++g_metadata_reads; g_metadata_us += elapsed; }
    if (io.kind == 2) { ++g_cache_reads; g_cache_read_us += elapsed; }
    if (io.kind == 3) { ++g_cache_writes; g_cache_write_us += elapsed; }
  }
  REXLOG_INFO("content_pipeline: guest_io kind={} result={:08X} elapsed_ms={:.3f}",
               io.kind, status, elapsed / 1000.0);
}
} // namespace rb_blitz::content_progress

// 0x82759308 (constructor): the object exists from here on and carries the panel the push
// writes into at +4, so this is where the host learns where to write. Returns the object in r3.
extern "C" REX_FUNC(sub_82759308) {
  __imp__sub_82759308(ctx, base);
  if (ctx.r3.u32 != 0) {
    g_object.store(ctx.r3.u32, std::memory_order_relaxed);
  }
}

// SetTotal, Increment and Complete still update the native object's counters.
// Only its write to the authored connect panel's display is replaced.
extern "C" REX_FUNC(sub_82759190) {
  {
    std::lock_guard lock(g_mutex);
    if (OwnsDisplay(ctx.r3.u32)) return;
  }
  __imp__sub_82759190(ctx, base);
}

extern "C" REX_FUNC(sub_827593A8) {
  {
    std::lock_guard lock(g_mutex);
    if (OwnsDisplay(ctx.r3.u32)) {
      g_model.SetMountTotal(ctx.r4.s32);
      REXLOG_INFO("content_pipeline: guest mount total={} after enumeration={}/{}",
                  ctx.r4.s32, g_model.ItemsCounted(), g_model.ItemsExpected());
    } else if (ctx.r4.s32 <= 0) {
      ctx.r4.s32 = -1;  // The stock Flow's hidden state.
    }
  }
  __imp__sub_827593A8(ctx, base);
}

extern "C" REX_FUNC(sub_827593B8) {
  {
    std::lock_guard lock(g_mutex);
    if (OwnsDisplay(ctx.r3.u32)) {
      ++g_native_increments;
      g_model.Mounted();
    }
  }
  __imp__sub_827593B8(ctx, base);
}

extern "C" REX_FUNC(sub_827593C8) {
  {
    std::lock_guard lock(g_mutex);
    if (OwnsDisplay(ctx.r3.u32)) {
      g_model.Finalizing();
      REXLOG_INFO("content_pipeline: guest subphase complete native_increments={}",
                  g_native_increments);
    }
  }
  __imp__sub_827593C8(ctx, base);
}
REX_EXTERN(__imp__sub_8236FE10);
REX_EXTERN(__imp__sub_82725E98);
namespace {
// Only ContentMgr's state-2 poll issues these one-record aggregate reads.
// The first requests, other XAM jobs, mounting and UI ticks stay independent.
struct EnumerationBatch {
  unsigned completed = 0;
  static inline thread_local EnumerationBatch* current = nullptr;
  EnumerationBatch() { current = this; }
  ~EnumerationBatch() { current = nullptr; }
};
}

REX_HOOK_RAW(__imp__XamTaskSchedule) {
  const uint32_t message = ctx.r4.u32;
  if (!EnumerationBatch::current || ctx.r3.u32 != 0x82725E98 || !message ||
      ctx.r6.u32 != message + 24 || !Be32(base + message + 8)) {
    Forward("__imp__XamTaskSchedule", ctx, base);
    return;
  }
  // The SDK launches a new guest thread per task. This callback reads the
  // published in-memory list and completes its own XOVERLAPPED. Keep its
  // 512-byte scratch space, object references and 312-byte reply intact.
  rex::memory::store_and_swap<uint32_t>(base + message + 24, 12345);  // SDK stub handle
  PPCContext task = ctx;
  task.r3.u64 = message;
  __imp__sub_82725E98(task, base);
  ++EnumerationBatch::current->completed;
  ctx.r3.u64 = 0;
}

REX_HOOK_RAW(sub_8236FE10) {
  const uint32_t manager = ctx.r3.u32;
  constexpr uint32_t kEnumerating = 2;
  if (!manager || Be32(base + manager + 44) != kEnumerating || EnumerationBatch::current ||
      !g_active.load()) {
    __imp__sub_8236FE10(ctx, base);
    return;
  }
  bool discovering;
  {
    std::lock_guard lock(g_mutex);
    discovering = g_view_open && g_model.Get().active();
  }
  if (!discovering) {
    __imp__sub_8236FE10(ctx, base);
    return;
  }
  // Poll again only after a synchronous completion. A pending request
  // yields immediately. Never poll the next manager state in this loop.
  const auto deadline = NowMicros() + 2000;
  const PPCContext caller = ctx;
  EnumerationBatch batch;
  do {
    const auto before = batch.completed;
    ctx = caller;
    __imp__sub_8236FE10(ctx, base);
    if (before == batch.completed) break;
  } while (batch.completed < 32 && Be32(base + manager + 44) == kEnumerating &&
           NowMicros() < deadline);
}

extern "C" REX_FUNC(__imp__XMsgStartIORequestEx) {
  WatchXmsg(ctx, base, "__imp__XMsgStartIORequestEx", true);
}
extern "C" REX_FUNC(__imp__XMsgInProcessCall) {
  WatchXmsg(ctx, base, "__imp__XMsgInProcessCall", false);
}
extern "C" REX_FUNC(__imp__XMsgSystemProcessCall) {
  WatchXmsg(ctx, base, "__imp__XMsgSystemProcessCall", false);
}
extern "C" REX_FUNC(__imp__NtWriteFile) {
  const auto io = rb_blitz::content_progress::BeginIo(ctx.r3.u32, true);
  const auto iosb = ctx.r7.u32;
  Forward("__imp__NtWriteFile", ctx, base);
  const auto result = iosb && !(ctx.r3.u32 & 0x80000000u) ? Be32(base + iosb) : ctx.r3.u32;
  rb_blitz::content_progress::EndIo(io, result);
}
