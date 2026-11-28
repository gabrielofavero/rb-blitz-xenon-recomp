// SPDX-License-Identifier: GPL-2.0-only
#include "settings/runtime_values.h"
#include "diag/shader_trace.h"
#include "diag/boot_heartbeat.h"
#include "diag/framerate_probe.h"
#include "graphics/preparation_loading.h"
#include "loading/load_trace.h"
#include "settings/mobile_song_observation.h"
#include "settings/runtime_settings.h"
#include "ui/portrait_menu.h"
#include <rex/diagnostics/compile_trace.h>
#include <rex/ppc/hook.h>
#include <rex/logging/log_category.h>
#include <rex/memory/endian.h>
#include <atomic>
#include <mutex>
#include <string>

REX_EXTERN(__imp__sub_822CB0D0); // ServerConnectPanel::start_connect_process
REX_EXTERN(
    __imp__sub_822CA8E8); // set_state: +56, update_state message, then advance

namespace trace = rex::diagnostics::compile_trace;
namespace rb_blitz::diag::shader_trace {
namespace {
bool menu_seen = false; // guest/UI thread only
bool in_game_screen = false;
std::atomic<bool> native_startup_panel_ready{false};
std::atomic<bool> native_splash_ready{false};
bool startup_finished = false;
unsigned startup_budget = 16;
std::string startup_context;

using framerate_probe::FrameRoute;
using settings::MobileSongRoute;
std::mutex frame_route_mutex;
settings::MobileSongObservationLifecycle frame_attempt;
bool frame_game_panel = false;
bool frame_controller_enabled = false;
uint64_t frame_results_attempt = 0;
uint64_t frame_won_attempt = 0;

void PublishFrameRoute(FrameRoute route, MobileSongRoute song_route) {
  const auto state = frame_attempt.Observe(loading::SongLoadGeneration(), song_route);
  if (state.completed_attempt) frame_results_attempt = state.completed_attempt;
  if (route != FrameRoute::kResults) frame_results_attempt = 0;
  if (route == FrameRoute::kActiveSong && !state.sample_active) route = FrameRoute::kUnknown;
  framerate_probe::ObserveFrameRoute(route, state.attempt_id ? state.attempt_id : frame_results_attempt);
}

void ObserveFrameScreen(std::string_view screen, std::string_view panel, bool transitioning) {
  if (!framerate_probe::FrameCaptureActive()) return;
  std::lock_guard lock(frame_route_mutex);
  frame_game_panel = !transitioning && screen == "game_screen" && panel == "game_panel";
  if (!frame_game_panel) frame_controller_enabled = false;
  if (transitioning || screen.starts_with("trans_") || screen == "submit_results_screen") {
    PublishFrameRoute(FrameRoute::kTransition, MobileSongRoute::kUnknown);
  } else if (frame_game_panel && frame_controller_enabled) {
    PublishFrameRoute(FrameRoute::kActiveSong, MobileSongRoute::kGameplay);
  } else if (screen == "loading_screen" || frame_game_panel) {
    PublishFrameRoute(FrameRoute::kSongLoading, MobileSongRoute::kUnknown);
  } else if (panel == "pause_panel" || screen.starts_with("pause_") ||
             (screen.starts_with("settings_") && screen.ends_with("_pause_screen"))) {
    PublishFrameRoute(FrameRoute::kPaused, MobileSongRoute::kPause);
  } else if (ui::PortraitResultsScreen(screen)) {
    const bool completed =
#if defined(RB_BLITZ_IOS)
        frame_won_attempt && frame_won_attempt == loading::SongLoadGeneration();
#else
        true;
#endif
    PublishFrameRoute(FrameRoute::kResults,
                      completed ? MobileSongRoute::kResults : MobileSongRoute::kAbandoned);
  } else if (screen == "song_select_screen" || screen == "splash_screen") {
    PublishFrameRoute(FrameRoute::kInterface, MobileSongRoute::kSelection);
  } else {
    PublishFrameRoute(screen.empty() ? FrameRoute::kUnknown : FrameRoute::kInterface,
                      MobileSongRoute::kUnknown);
  }
}
} // namespace
void ResetBootState() {
  menu_seen = in_game_screen = startup_finished = false;
  native_startup_panel_ready = false;
  native_splash_ready = false;
  startup_budget = 16;
  startup_context.clear();
  {
    std::lock_guard lock(frame_route_mutex);
    frame_attempt = {};
    frame_game_panel = frame_controller_enabled = false;
    frame_results_attempt = 0;
    frame_won_attempt = 0;
  }
}
bool NativeStartupPanelReady() {
  return native_startup_panel_ready.load(std::memory_order_acquire);
}
bool NativeSplashReady() {
  return native_splash_ready.load(std::memory_order_acquire);
}
void LogConfiguration() {
  if (!trace::Enabled())
    return;
  for (const char *name : {"gpu",
                           "gpu_backend",
                           "cache_root",
                           "game_data_root",
                           "user_data_root",
                           "update_data_root",
                           "launcher_profile",
                           "license_mask",
                           "dlc_root",
                           "dlc_library",
                           "ultimate_mode",
                           "ultimate_payload_root",
                           "vsync",
                           "async_shader_compilation",
                           "store_shaders",
                           "d3d12_pipeline_creation_threads",
                           "vulkan_pipeline_creation_threads",
                           "render_target_path_d3d12",
                           "render_target_path_vulkan",
                           "d3d12_readback_resolve",
                           "vulkan_readback_resolve",
                           "draw_resolution_scale_x",
                           "draw_resolution_scale_y",
                           "resolution_scale",
                           "enhancements_skip_offline_dialog",
                           "mouse_ui_nav"}) {
    REXLOG_INFO("shader_trace: config {}={}", name,
                rb_blitz::settings::InspectRuntimeSetting(name).active_value);
  }
}
void ObserveScreen(std::string_view screen, std::string_view panel,
                   std::string_view focus, bool transitioning) {
  ObserveFrameScreen(screen, panel, transitioning);
  if (!transitioning && !screen.empty() && !panel.empty())
    native_startup_panel_ready.store(true, std::memory_order_release);
  if (!transitioning && screen == "splash_screen" && panel == "splash_panel")
    native_splash_ready.store(true, std::memory_order_release);
  // Small, always-on startup evidence for intermittent blank/blue boots. This
  // observes native UI state only; it cannot establish that pixels rendered.
  // Keep it independent of the expensive shader diagnostic switch.
  if (!startup_finished && startup_budget) {
    const std::string context = std::string(screen) + "/" + std::string(panel) +
                                (transitioning ? "/transition" : "/stable");
    if (context != startup_context) {
      startup_context = context;
      --startup_budget;
      REXLOG_INFO("startup: native UI {} focus={}", context, focus);
      // The stable pre-A title can wait for the player indefinitely. Keep the
      // watchdog alive for the later content load without filling the log here.
      boot_heartbeat::Phase(!transitioning && screen == "splash_screen" &&
                                    panel == "splash_panel"
                                ? "waiting_for_start"
                                : context);
    }
    startup_finished = !transitioning && screen == "splash_screen" && panel == "splash_panel";
  }
  if (!trace::Enabled())
    return;
  static std::string last_context;
  static uint64_t context_begin = 0;
  static unsigned context_budget = 0;
  const uint64_t now = trace::Now();
  const std::string context = std::string(screen) + "/" + std::string(panel) +
                              "/" + std::string(focus) +
                              (transitioning ? "/transition" : "/stable");
  if (last_context != context) {
    last_context = context;
    context_begin = now;
    if (context_budget++ < 512)
      REXLOG_INFO("shader_trace: ui_context={} t_us={}", context, trace::Now());
  }
  in_game_screen = screen == "game_screen" && !transitioning;
  if (transitioning) {
    if (trace::CurrentPhase() == trace::Phase::kActiveSong)
      trace::SetPhase(trace::Phase::kUnknown, "game UI transition");
    return;
  }
  if (screen == "loading_screen") {
    trace::SetPhase(trace::Phase::kSongLoading, "loading_screen (including press A to begin)");
  } else if (in_game_screen) {
    if (panel == "pause_panel")
      trace::SetPhase(trace::Phase::kPaused, "pause_panel");
    else if (trace::CurrentPhase() != trace::Phase::kActiveSong)
      trace::SetPhase(trace::Phase::kSongLoading,
                      "game_screen awaiting enabled controller");
  } else if (screen == "server_connect_screen" ||
             panel == "server_connect_panel") {
    trace::SetPhase(trace::Phase::kPostALoading, "server_connect_screen");
  } else if (screen == "splash_screen" && panel == "splash_panel" &&
             focus == "start.but") {
    // Cancel returns to this same title screen; it must not count as menu
    // readiness. On connect exit the old start.but focus survives for one poll
    // before start.lst is published (measured 9 ms). Debounce only this diagnostic
    // title label; this neither delays guest execution nor establishes a gate.
    if ((menu_seen || trace::CurrentPhase() == trace::Phase::kPostALoading) &&
        now - context_begin < 50000)
      return;
    trace::SetPhase(trace::Phase::kPreA, "splash start.but");
  } else if (screen == "splash_screen" && panel == "splash_panel" &&
             focus == "start.lst") {
    menu_seen = true;
    trace::SetPhase(trace::Phase::kMenu,
                    "splash start.lst with no transition pending");
  } else if (menu_seen) {
    trace::SetPhase(trace::Phase::kMenu, "non-game menu after start.lst");
  }
}
void ObserveSongController(bool accepts_input) {
  if (framerate_probe::FrameCaptureActive()) {
    std::lock_guard lock(frame_route_mutex);
    if (frame_game_panel && frame_controller_enabled != accepts_input) {
      frame_controller_enabled = accepts_input;
      PublishFrameRoute(accepts_input ? FrameRoute::kActiveSong : FrameRoute::kSongLoading,
                        accepts_input ? MobileSongRoute::kGameplay : MobileSongRoute::kUnknown);
    }
  }
  if (!trace::Enabled() || !in_game_screen)
    return;
  if (accepts_input)
    trace::SetPhase(trace::Phase::kActiveSong, "song controller +52 enabled");
  else if (trace::CurrentPhase() == trace::Phase::kActiveSong)
    trace::SetPhase(trace::Phase::kSongLoading, "song controller disabled");
}

void InvalidateFrameCaptureRoute() {
  if (!framerate_probe::FrameCaptureActive()) return;
  std::lock_guard lock(frame_route_mutex);
  frame_attempt.Invalidate(loading::SongLoadGeneration());
  frame_game_panel = frame_controller_enabled = false;
  frame_results_attempt = 0;
  frame_won_attempt = 0;
  framerate_probe::ObserveFrameRoute(FrameRoute::kUnknown, 0);
}

void ObserveFrameSongOutcome(bool won) {
  if (!framerate_probe::FrameCaptureActive()) return;
  std::lock_guard lock(frame_route_mutex);
  frame_won_attempt = won ? loading::SongLoadGeneration() : 0;
}
} // namespace rb_blitz::diag::shader_trace

REX_HOOK_RAW(sub_822CB0D0) {
  rb_blitz::graphics::BeginLoadingAttempt();
  trace::SetPhase(trace::Phase::kPostALoading, "start_connect_process");
  __imp__sub_822CB0D0(ctx, base);
}

REX_HOOK_RAW(sub_822CA8E8) {
  if (trace::Enabled()) {
    static unsigned budget = 0; // all calls on the guest/UI owner thread
    if (budget++ < 512) {
      REXLOG_INFO("shader_trace: connect_state panel={:08X} previous={} "
                  "requested={} t_us={} lr={:08X}",
                  ctx.r3.u32,
                  rex::memory::load_and_swap<uint32_t>(base + ctx.r3.u32 + 56),
                  ctx.r4.u32, trace::Now(), uint32_t(ctx.lr));
    }
  }
  // In particular, OfflineMode can reenter this function from update_state.
  // The probe never delays the callback or rewrites the state/registers.
  __imp__sub_822CA8E8(ctx, base);
}
