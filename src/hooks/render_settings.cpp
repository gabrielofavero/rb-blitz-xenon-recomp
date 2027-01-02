// SPDX-License-Identifier: GPL-2.0-only
#include "hooks/render_settings.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstring>
#include <array>
#include <mutex>
#include <utility>
#include <vector>
#include "settings/resolution_profiles.h"
#include "settings/render_profile_resources.h"
#include "settings/portrait_render_target.h"
#include "settings/window_policy.h"
#include "settings/boot.h"
#include "settings/schema.h"
#include "ui/portrait_viewport.h"
#include "platform/mobile_window_geometry.h"
#include <rex/gpu/graphics_presentation.h>
#if defined(RB_BLITZ_XBOX_UWP)
#include <rex/gpu/graphics_resolve_reclaim.h>
#endif
#include <rex/kernel/xboxkrnl.h>
#include "input/native_menu.h"
#if defined(_WIN32)
#include <rex/diagnostics/compile_trace.h>
#endif
#if defined(RB_BLITZ_IOS)
#include "diag/framerate_probe.h"
#include "settings/ios_resize_settling.h"
#include <rex/gpu/graphics_resize_memory.h>
#endif
#include "hooks/content_progress.h"
#include "settings/runtime_settings.h"
#include <rex/ppc/call.h>

#include "platform/guest_memory.h"

#include <rex/ppc/hook.h>
#include <rex/logging/log_category.h>
#include <rex/memory/endian.h>
#include <rex/memory/mapped_ptr.h>

namespace {
// 0 = the title derives the width from the height, exactly as it ships.
std::atomic<uint32_t> g_render_width{0};
std::atomic<uint32_t> g_render_height{720};
std::atomic<uint32_t> g_portrait_width{0}, g_portrait_height{0};
std::atomic<bool> g_interface_portrait{false}, g_gameplay_portrait{false}, g_active_portrait{false};
// Source and target widths are published together for UI/camera consumers.
std::atomic<uint64_t> g_portrait_target_widths{0};
std::atomic<uint64_t> g_internal_render_size{0};
std::atomic<uint64_t> g_mobile_layout_extent{0};
bool g_authored_interface_portrait = false;
std::atomic<bool> g_desktop_orientation_ready{false};
uint64_t g_render_geometry_version = 0;
const void* g_geometry_guest = nullptr;

// The title's own screen-space -> 16:9 mapping constants (measured 2026-10-12, see the header):
// two adjacent 9/16 floats in the literal pool of the code that lays the UI out.
constexpr uint32_t kLayoutAspectLo = 0x8201E4CC;
constexpr uint32_t kLayoutAspectHi = 0x8201E4D0;
// 9/16 as big-endian float bits: what the two fields above hold on the supported retail image, and
// therefore the shape guard that keeps this write off any other image.
constexpr uint32_t kAspect16By9Inverse = 0x3F100000;
uint32_t g_written_layout_aspect = 0;
std::mutex g_profiles_mutex;
rb_blitz::settings::DisplayMode g_native;
int g_profile_scale = 0;
bool g_mobile_profiles = false;
bool g_device_profiles = false;
bool g_profile_first_frame = true;
std::map<rb_blitz::settings::SettingId, rb_blitz::settings::Value> g_profiles;
std::vector<rb_blitz::settings::Choice> g_desktop_profile_choices;
struct DesktopDisplayChange {
  uint64_t generation = 0;
  std::map<rb_blitz::settings::SettingId, rb_blitz::settings::Value> settings;
  std::map<rb_blitz::settings::SettingId, rb_blitz::settings::Value> profiles;
  rb_blitz::settings::DisplayMode basis;
  std::vector<rb_blitz::settings::Choice> choices;
};
DesktopDisplayChange g_desktop_display_change;
uint64_t g_desktop_display_generation = 0;
std::atomic<bool> g_desktop_display_pending{false};
#if defined(_WIN32)
std::atomic<bool> g_d3d12_resize_enabled{false};
std::atomic<uint64_t> g_d3d12_profile_generation{0};
std::atomic<uint64_t> g_d3d12_profile_revision{0};
thread_local std::pair<uint64_t, uint32_t> g_d3d12_frame_reset_renderer;
thread_local uint64_t g_d3d12_frame_reset_sequence = 0;
#endif

#if defined(RB_BLITZ_IOS) || defined(_WIN32)
struct ProfileResizeKey {
  uint64_t generation;
  uint64_t route;
  uint64_t geometry_version;
  uint64_t surface;
  uint8_t* base;
  uint32_t renderer;
  uint32_t device;
  uint32_t current_color;
  uint32_t current_depth;
  uint32_t flags;
  rb_blitz::settings::MobileRenderScaleMode mode;
  bool gameplay;
  bool compact;
  uint64_t display_change = 0;
  uint64_t profile_revision = 0;

  bool operator==(const ProfileResizeKey&) const = default;
};

struct PendingProfileResize {
  ProfileResizeKey key;
  std::optional<int> tier;
  uint32_t attempt;
  rb_blitz::settings::DisplayMode guest_size;
  rb_blitz::settings::ProfileFramePreparation preparation;
  rb_blitz::settings::ProfileRenderResources resources;
  double max_prepare_ms = 0;
#if defined(_WIN32)
  uint64_t prepare_started_us = 0;
#endif
};
#endif

#if defined(_WIN32)
std::optional<PendingProfileResize> g_d3d12_pending_resize;
#endif

#if defined(RB_BLITZ_XBOX_UWP)
struct XboxProfileRetirement {
  uint64_t generation = 0;
  uint8_t* base = nullptr;
  uint32_t device = 0;
  std::vector<uint32_t> resources;
};
XboxProfileRetirement g_xbox_profile_retirement;

struct XboxResizeReclaim {
  uint64_t generation = 0;
  uint64_t profile_revision = 0;
  uint64_t route = 0;
  std::vector<int> tiers;
};
std::array<XboxResizeReclaim, 2> g_xbox_resize_reclaim;

void RequestXboxResizeReclaim(bool game, uint64_t route, int tier, uint32_t width, uint32_t height) {
  auto& previous = g_xbox_resize_reclaim[game ? 1 : 0];
  const auto generation = g_d3d12_profile_generation.load(std::memory_order_relaxed);
  const auto revision = g_d3d12_profile_revision.load(std::memory_order_relaxed);
  if (previous.generation != generation || previous.profile_revision != revision || previous.route != route) {
    previous.generation = generation;
    previous.profile_revision = revision;
    previous.route = route;
    previous.tiers.clear();
  }
  if (std::ranges::find(previous.tiers, tier) != previous.tiers.end()) return;
  if (auto* reclaim = REX_INTERFACE(rex::gpu::IGraphicsResolveReclaim)) {
    REXLOG_INFO("render: Xbox resize reclaim requested context={} route={} output={}x{}",
                game ? "gameplay" : "interface", route, width, height);
    reclaim->RequestUnusedResolveReclaim();
    previous.tiers.push_back(tier);
  }
}
#endif

#if !defined(RB_BLITZ_IOS) && !defined(RB_BLITZ_ANDROID) && !defined(RB_BLITZ_XBOX_UWP)
using namespace rb_blitz::settings;
using DesktopClock = std::chrono::steady_clock;
struct DesktopScaleWindow {
  MobileScaleController controller;
  DisplayMode ceiling;
  MobileRenderScaleMode mode = MobileRenderScaleMode::kInactive;
  DesktopClock::time_point started{}, last_frame{}, settle_until{};
  rex::gpu::PresentationState presentation;
  uint64_t route = 0;
  int frame_limit = 0;
};
std::array<DesktopScaleWindow, 2> g_desktop_windows;
std::atomic<MobileRenderScaleMode> g_desktop_mode{MobileRenderScaleMode::kInactive};
bool g_desktop_previous_game = false;

std::optional<int> SelectDesktopTier(DesktopScaleWindow& window, bool game, bool stable,
                                     uint64_t route) {
  const auto now = DesktopClock::now();
  const int limit = FrameRateLimit(title::fps_limit.Get());
  const bool continuous = now - window.last_frame <= std::chrono::seconds(2);
  window.last_frame = now;
  if (game != g_desktop_previous_game || route != window.route || limit != window.frame_limit ||
      !stable || !continuous || now < window.settle_until) {
    window.started = {};
    window.controller.ClearCadence();
    window.route = route;
    window.frame_limit = limit;
    g_desktop_previous_game = game;
    return {};
  }
  if (!game && window.mode == MobileRenderScaleMode::kPerformancePlus)
    return window.controller.EnforceFixedTier();

  const auto elapsed = now - window.started;
  if (window.started != DesktopClock::time_point{} && elapsed < std::chrono::milliseconds(1500))
    return {};
  const auto* presentation = REX_INTERFACE(rex::gpu::IGraphicsPresentation);
  if (!presentation) return {};
  const auto frames = presentation->GetPresentationState();
  const auto previous = window.presentation;
  const bool ready = window.started != DesktopClock::time_point{} &&
      frames.guest_output_refresh >= previous.guest_output_refresh &&
      frames.successful_ui_present >= previous.successful_ui_present;
  window.started = now;
  window.presentation = frames;
  if (!ready) return {};
  const double seconds = std::chrono::duration<double>(elapsed).count();
  const double guest_fps = (frames.guest_output_refresh - previous.guest_output_refresh) / seconds;
  const double paint_fps = (frames.successful_ui_present - previous.successful_ui_present) / seconds;
  const double fps = std::min(guest_fps, paint_fps);
  const auto trial = window.controller.Observe(fps, false, 1 / seconds, limit, true, true, true);
  REXLOG_DEBUG("render: desktop cadence mode={} context={} fps={:.3f} tier={}p trial={}p",
               MobileRenderScaleModeToken(window.mode), game ? "gameplay" : "interface",
               fps, window.controller.tier(), trial.value_or(window.controller.tier()));
  return trial;
}
#endif

#if defined(RB_BLITZ_IOS) || defined(RB_BLITZ_ANDROID) || defined(RB_BLITZ_XBOX_UWP)
using namespace rb_blitz::settings;
using MobileClock = std::chrono::steady_clock;

struct MobileFrameWindow {
  MobileScaleController controller;
  MobileClock::time_point started{}, last_frame{}, settle_until{}, report_after{};
#if defined(RB_BLITZ_IOS)
  uint64_t swap_cursor = 0;
  int preferred_promotion = 0;
#endif
  rex::gpu::PresentationState presentation;
  uint64_t route = 0;
  int frame_limit = 0;
  std::optional<bool> thermal_restricts_resize;
  std::optional<std::pair<int, std::string_view>> deferred_resize;
};

std::array<MobileFrameWindow, 2> g_mobile_windows;
bool g_mobile_native_msaa = false;
bool g_previous_gameplay = false;

#if defined(RB_BLITZ_IOS) || defined(RB_BLITZ_ANDROID)
MobileRenderBudget BudgetWithDrawableOverlap(MobileRenderBudget budget, DisplayMode drawable) {
  if (drawable.width <= 0 || drawable.height <= 0) return budget;
  // A replacing swapchain can own three color images plus compositor staging.
  // Current live drawable storage is already charged against system headroom.
  const uint64_t bytes = uint64_t(drawable.width) * drawable.height * 16;
  budget.app_headroom_bytes -= std::min(budget.app_headroom_bytes, bytes);
  budget.gpu_headroom_bytes -= std::min(budget.gpu_headroom_bytes, bytes);
  return budget;
}
#endif

MobileModeCeiling g_mobile_ceiling;
std::atomic<MobileRenderScaleMode> g_mobile_mode{MobileRenderScaleMode::kInactive};
std::atomic<MobileRenderScaleMode> g_requested_mobile_mode{MobileRenderScaleMode::kInactive};

#if defined(RB_BLITZ_IOS)
bool g_ios_gameplay_entered = false;
DisplayMode g_ios_adaptive_drawable;
thread_local std::pair<uint64_t, uint32_t> g_ios_frame_reset_renderer;

struct IOSDeferredFrameResize {
  ProfileResizeKey key;
  DisplayMode output;
  MobileClock::time_point started, retry_after;
  bool reported_blocker = false;
};

std::mutex g_ios_resize_mutex;
std::atomic<uint64_t> g_ios_profile_generation{0};
std::optional<PendingProfileResize> g_ios_pending_resize;
std::optional<IOSDeferredFrameResize> g_ios_deferred_frame_resize;
uint32_t g_ios_resize_attempt = 0;
uint64_t g_ios_settling_profile_generation = 0;
IOSResizeSettling g_ios_resize_settling;

rex::gpu::ResizeMemoryState ReadIOSResizeMemory() {
  const auto* resize_memory = REX_INTERFACE(rex::gpu::IGraphicsResizeMemory);
  return resize_memory ? resize_memory->GetResizeMemoryState() : rex::gpu::ResizeMemoryState{};
}

std::optional<MobileRenderRisk> MeasureIOSResize(const rex::gpu::ResizeMemoryState& memory,
    DisplayMode current, const GuestScreenPlan& next, const MobileRenderBudget& budget) {
  if (!memory.available || !memory.render_target_bytes || !memory.mailbox_bytes ||
      (g_profile_scale > 1 && !memory.scaled_resolve_limit_bytes && !memory.scaled_resolve_bytes) ||
      !next.supported || current.width <= 0 || current.height <= 0) return {};
  return AssessMeasuredMobileResize(current,
      {next.guest_size.width * next.draw_scale, next.guest_size.height * next.draw_scale},
      g_mobile_native_msaa, g_profile_scale, budget,
      {.scaled_resolves = memory.scaled_resolve_bytes,
       .retiring_scaled_resolves = memory.retired_scaled_resolve_bytes,
       .largest_scaled_resolve = memory.largest_active_scaled_resolve_bytes,
       .scaled_resolve_limit = memory.scaled_resolve_limit_bytes,
       .mailbox = memory.mailbox_bytes}, true);
}

void LogIOSResizeMemory(const rex::gpu::ResizeMemoryState& memory) {
  if (!memory.available) return;
  REXLOG_INFO("render: iOS resize Vulkan memory targets_mib={} retiring_targets_mib={} "
              "resolves_mib={} retiring_resolves_mib={} resolve_limit_mib={} mailbox_mib={} "
              "retiring_mailbox_mib={} retirement_sequence={} submitted={} completed={} "
              "frontbuffer={}x{} size_submission={} geometry={}",
              memory.render_target_bytes >> 20, memory.retired_render_target_bytes >> 20,
              memory.scaled_resolve_bytes >> 20, memory.retired_scaled_resolve_bytes >> 20,
              memory.scaled_resolve_limit_bytes >> 20, memory.mailbox_bytes >> 20,
              memory.retired_mailbox_bytes >> 20, memory.retirement_sequence,
              memory.submitted_submission, memory.completed_submission, memory.guest_frontbuffer_width,
              memory.guest_frontbuffer_height, memory.frontbuffer_size_submission,
              memory.frontbuffer_geometry_version);
}

// Called with both the profile and resize locks held. The gameplay tier lives
// across pauses, so restoring it can increase memory without an adaptive trial.
bool DeferIOSFrameResize(const ProfileResizeKey& key, int tier, const GuestScreenPlan& plan,
                         DisplayMode drawable, bool geometry_change) {
  const auto current = CurrentInternalRenderSize();
  const DisplayMode next{plan.guest_size.width * plan.draw_scale,
                         plan.guest_size.height * plan.draw_scale};
  auto& deferred = g_ios_deferred_frame_resize;
  if (!plan.supported || current.width <= 0 || current.height <= 0 ||
      (next.width == current.width && next.height == current.height) ||
      (!geometry_change && int64_t(next.width) * next.height <= int64_t(current.width) * current.height)) {
    deferred.reset();
    return false;
  }
  const bool retry = deferred && deferred->output.width == next.width &&
                     deferred->output.height == next.height;
  const auto now = MobileClock::now();
  if (retry && now < deferred->retry_after) return true;

  const auto budget = IOSLiveResizeBudget(BudgetWithDrawableOverlap(CurrentMobileRenderBudget(), drawable));
  const uint64_t current_drawable = g_mobile_layout_extent.load();
  const bool drawable_changed = geometry_change && current_drawable &&
      current_drawable != ((uint64_t(drawable.width) << 32) | uint32_t(drawable.height));
  const auto memory = ReadIOSResizeMemory();
  const auto measured = MeasureIOSResize(memory, current, plan,
      drawable_changed ? IOSDrawableResizeBudget(budget) : budget);
  const auto risk = measured ? *measured :
      AssessMobileRenderRisk(current, next, g_mobile_native_msaa, plan.draw_scale, budget, current, true);
  if (risk.high || (geometry_change && (!budget.app_headroom_bytes || !budget.gpu_headroom_bytes))) {
    if (!retry) {
      REXLOG_INFO("render: iOS frame resize deferred route={} tier={}p reason={} "
                  "current={}x{} next={}x{} app_mib={} estimated_app_mib={}",
                  key.route, tier, MobileRenderRiskReasonToken(risk.reason), current.width,
                  current.height, next.width, next.height, budget.app_headroom_bytes >> 20,
                  risk.app_peak_bytes >> 20);
      LogIOSResizeMemory(memory);
    }
    if (!retry) deferred = IOSDeferredFrameResize{key, next, now, now};
    if (geometry_change && !deferred->reported_blocker && now - deferred->started >= std::chrono::seconds(5)) {
      deferred->reported_blocker = true;
      REXLOG_WARN("mobile_geometry: iOS version={} waits for headroom at the selected tier {}p",
                  key.geometry_version, tier);
      LogIOSResizeMemory(memory);
    }
    deferred->retry_after = now + (deferred->reported_blocker ? std::chrono::seconds(1)
                                                            : std::chrono::milliseconds(250));
    return true;
  }
  if (retry) {
    REXLOG_INFO("render: iOS frame resize admitted route={} tier={}p app_mib={}",
                key.route, tier, budget.app_headroom_bytes >> 20);
  }
  deferred.reset();
  return false;
}

void LogIOSResizePhase(uint32_t attempt, std::string_view phase, std::string_view operation = "none") {
  if (!attempt || !rex::log::core.IsEnabled(rex::log::Level::kInfo)) return;
  REXLOG_INFO("render: iOS resize attempt={} phase={} operation={}", attempt, phase, operation);
}
#endif

void InitializeMobileMode(MobileRenderScaleMode mode) {
  g_mobile_mode = mode;
  g_mobile_windows = {};
  g_previous_gameplay = false;
#if defined(RB_BLITZ_IOS)
  g_ios_gameplay_entered = false;
  g_ios_adaptive_drawable = {};
#endif
  const int interface_tier = g_profiles.at(SettingId::kInterfaceRenderScale).integer;
  const int gameplay_tier = g_profiles.at(SettingId::kGameplayRenderScale).integer;
  g_mobile_windows[0].controller.Reset(mode, MobileModeTiers(g_native, InterfacePortraitEnabled(),
                                                              g_mobile_ceiling.interface_tier),
                                       interface_tier);
  g_mobile_windows[1].controller.Reset(mode, MobileModeTiers(g_native, GameplayPortraitEnabled(),
                                                              g_mobile_ceiling.gameplay_tier),
                                       gameplay_tier);
  REXLOG_INFO("render: mobile active mode={} startup_interface={}p startup_gameplay={}p "
              "interface_ceiling={}p gameplay_ceiling={}p capacity={}x",
              MobileRenderScaleModeToken(mode), interface_tier, gameplay_tier, g_mobile_ceiling.interface_tier,
              g_mobile_ceiling.gameplay_tier, g_profile_scale);
}

#if defined(RB_BLITZ_IOS)
// Until the guest commits its first window frame, both tiers are expressed
// against the landscape display basis used by startup admission.
DisplayMode IOSProfileDrawable() {
  return g_ios_adaptive_drawable.height ? g_ios_adaptive_drawable : DeviceProfileSource(g_native, false);
}

void UpdateIOSWindowTiers(DisplayMode drawable, SettingId active, int active_tier) {
  std::lock_guard lock(g_profiles_mutex);
  if (title::settings_safe_graphics.Get() ||
      (drawable.width == g_ios_adaptive_drawable.width && drawable.height == g_ios_adaptive_drawable.height)) return;
  const auto previous = IOSProfileDrawable();
  const auto mode = g_mobile_mode.load();
  const auto rebase = [&](MobileFrameWindow& window, SettingId id, int landscape_ceiling) {
    auto& selected = g_profiles.at(id).integer;
    const int next = id == active ? active_tier : IOSWindowRotationTier(
        mode, previous, drawable, selected, g_profile_scale);
    const int preferred = drawable.width < drawable.height
        ? IOSRenderTierForDensity(selected, previous, drawable) : 0;
    // Keep the landscape tiers available before converting the running height.
    auto tiers = IOSWindowAdaptiveTiers(drawable, g_profile_scale, std::max(landscape_ceiling, int(selected)),
                                       next, preferred);
    const int tier = std::clamp(next, tiers.front(), tiers.back());
    window = {};
    window.preferred_promotion = std::min(preferred, tiers.back());
    window.controller.Reset(mode, std::move(tiers), tier);
    if (IsAdaptiveMobileMode(mode)) selected = tier;
  };
  rebase(g_mobile_windows[0], SettingId::kInterfaceRenderScale, g_mobile_ceiling.interface_tier);
  rebase(g_mobile_windows[1], SettingId::kGameplayRenderScale, g_mobile_ceiling.gameplay_tier);
  g_ios_adaptive_drawable = drawable;
  g_ios_resize_settling.ResetCadence();
  REXLOG_INFO("render: iOS adaptive drawable={}x{} interface_ceiling={}p gameplay_ceiling={}p capacity={}x",
              drawable.width, drawable.height, g_mobile_windows[0].controller.ceiling(),
              g_mobile_windows[1].controller.ceiling(), g_profile_scale);
}
#endif

void SetRunningMobileMode(MobileRenderScaleMode mode) {
#if defined(RB_BLITZ_IOS)
  if (IsAdaptiveMobileMode(mode)) g_ios_resize_settling.ResetCadence();
  else g_ios_resize_settling = {};
#endif
  for (auto& window : g_mobile_windows) {
#if defined(RB_BLITZ_IOS)
    window.controller.SetIOSMode(mode);
#elif defined(RB_BLITZ_XBOX_UWP)
    window.controller.Reset(mode, MobileModeTiers(g_native, false, window.controller.ceiling()),
                            window.controller.tier());
#else
    window.controller.SetMode(mode);
#endif
    window.started = {};
    window.report_after = {};
    window.deferred_resize.reset();
  }
  g_mobile_mode = mode;
  REXLOG_INFO("render: mobile mode {} at interface={}p gameplay={}p",
              MobileRenderScaleModeToken(mode),
              g_profiles.at(SettingId::kInterfaceRenderScale).integer,
              g_profiles.at(SettingId::kGameplayRenderScale).integer);
}

// Called on the guest thread with g_profiles_mutex held. Sample the Xenos
// output mailbox, whose sequence advances on guest frames even when the host
// repaints its last image for an overlay or window event.
std::optional<int> SampleMobileTier(bool game, std::string_view gate, uint64_t route,
                                    [[maybe_unused]] bool interface_portrait,
                                    [[maybe_unused]] bool gameplay_portrait,
                                    [[maybe_unused]] DisplayMode drawable) {
  auto& window = g_mobile_windows[game ? 1 : 0];
  const auto now = MobileClock::now();
  const auto context = game ? "gameplay" : "interface";
  const auto mode = MobileRenderScaleModeToken(g_mobile_mode.load());
  const auto active = game ? SettingId::kGameplayRenderScale : SettingId::kInterfaceRenderScale;
  auto& selected = g_profiles.at(active).integer;
#if defined(RB_BLITZ_IOS)
  int tier = window.controller.tier();
  const auto ceiling = window.controller.ceiling();
#else
  const auto tier = selected;
  const auto ceiling = game ? g_mobile_ceiling.gameplay_tier : g_mobile_ceiling.interface_tier;
#endif
  if (game != g_previous_gameplay) {
    window.started = {};
    window.report_after = {};
    window.controller.ClearCadence();
#if defined(RB_BLITZ_IOS)
    g_ios_resize_settling.ResetCadence();
    // Results and pause options can arrive before there is a stable menu to
    // sample. Carry the running gameplay resolution across that boundary.
    if (!game) {
      const int previous_tier = tier;
      const int gameplay_tier = g_mobile_windows[1].controller.tier();
      tier = window.controller.LimitForContextEntry(IOSInterfaceEntryCeiling(
          drawable, g_profile_scale, tier, gameplay_tier, CurrentInternalRenderSize(), true));
      if (tier < previous_tier) {
        selected = tier;
        REXLOG_INFO("render: iOS interface entry route={} gameplay={}p previous={}p entry={}p",
                    route, gameplay_tier, previous_tier, tier);
      }
    } else if (!std::exchange(g_ios_gameplay_entered, true)) {
      const int planned = tier;
      const auto memory = ReadIOSResizeMemory();
      const auto current = CurrentInternalRenderSize();
      const auto budget = IOSLiveResizeBudget(CurrentMobileRenderBudget());
      std::string_view reason = "startup_plan";
      // The song has loaded since the startup budget was sampled. Validate
      // overlap with the current targets before allocating the first frame.
      while (tier > 720) {
        const auto next = PlanMobileWindowFrame(drawable, tier, g_profile_scale, true).target;
        const auto risk = MeasureIOSResize(memory, current, next, budget);
        if (!risk || !risk->high) break;
        reason = MobileRenderRiskReasonToken(risk->reason);
        tier = window.controller.LimitForContextEntry(tier - 1);
      }
      if (tier < planned) selected = tier;
      REXLOG_INFO("render: iOS gameplay entry route={} planned={}p entry={}p reason={} app_mib={} gpu_mib={}",
                  route, planned, tier, reason, budget.app_headroom_bytes >> 20,
                  budget.gpu_headroom_bytes >> 20);
    }
#endif
    g_previous_gameplay = game;
  }
#if defined(RB_BLITZ_XBOX_UWP)
  // Replacing Xbox attachments can interrupt presentation even in a static
  // menu. Only a different video preset should start a resize.
  const int target = XboxRenderModeTier({g_mobile_ceiling.xbox_performance_tier, ceiling},
                                        g_mobile_mode.load());
  if (tier == target || !gate.empty() || now < window.settle_until) return {};
  auto proposal = window.controller.RequestFixedTier(target);
  if (!proposal) return {};
  const auto budget = CurrentMobileRenderBudget();
#else
  // Count ordinary rendering hitches against the cadence. A long gap likely
  // crosses a suspension or load and would otherwise look like a slow tier.
  const bool continuous = now - window.last_frame <= std::chrono::seconds(2);
  window.last_frame = now;
  if (!gate.empty() || ceiling <= 720 || now < window.settle_until) {
    if (window.started != MobileClock::time_point{}) window.controller.ClearCadence();
    window.started = {};
#if defined(RB_BLITZ_IOS)
    g_ios_resize_settling.ResetCadence();
#endif
    if (now >= window.report_after && now >= window.settle_until) {
      REXLOG_INFO("render: mobile scale mode={} context={} route={} tier={}p ceiling={}p hold={}",
                  mode, context, route, tier, ceiling, ceiling <= 720 ? "ceiling" : gate);
      window.report_after = now + std::chrono::seconds(10);
    }
    return {};
  }
  const int frame_limit = FrameRateLimit(title::fps_limit.Get());
  if (window.route != route || !continuous || window.frame_limit != frame_limit) {
    window.route = route;
    window.frame_limit = frame_limit;
    window.started = {};
    window.controller.ClearCadence();
#if defined(RB_BLITZ_IOS)
    g_ios_resize_settling.ResetCadence();
#endif
  }
  constexpr auto interval = std::chrono::milliseconds(1500);
  const auto elapsed = now - window.started;
  if (window.started != MobileClock::time_point{} && elapsed < interval) return {};
  const auto* presentation = REX_INTERFACE(rex::gpu::IGraphicsPresentation);
  if (!presentation) {
#if defined(RB_BLITZ_IOS)
    g_ios_resize_settling.ResetCadence();
    window.controller.ClearCadence();
    window.started = {};
#endif
    if (now >= window.report_after) {
      REXLOG_INFO("render: mobile scale mode={} context={} route={} tier={}p hold=no_presentation",
                  mode, context, route, tier);
      window.report_after = now + std::chrono::seconds(10);
    }
    return {};
  }
  const auto frames = presentation->GetPresentationState();
  const auto previous = window.presentation;
  const bool ready = window.started != MobileClock::time_point{} &&
      frames.guest_output_refresh >= previous.guest_output_refresh &&
      frames.successful_ui_present >= previous.successful_ui_present;
  window.started = now;
  window.presentation = frames;
  if (!ready) {
#if defined(RB_BLITZ_IOS)
    window.swap_cursor = rb_blitz::diag::framerate_probe::IOSGuestPresentSequence();
#endif
    return {};
  }

#if defined(RB_BLITZ_IOS)
  const auto budget = IOSLiveResizeBudget(CurrentMobileRenderBudget());
  const bool thermal_restricts_resize = budget.thermal_critical;
#else
  const auto budget = CurrentMobileRenderBudget();
  const bool thermal_restricts_resize = budget.thermal_limited;
#endif
  constexpr uint64_t low_headroom = 256ull * 1024 * 1024;
  const auto low = [](uint64_t available) { return available && available < low_headroom; };
  const bool memory_pressure = low(budget.app_headroom_bytes) || low(budget.gpu_headroom_bytes);
  const bool thermal_changed = window.thermal_restricts_resize != thermal_restricts_resize;
  window.thermal_restricts_resize = thermal_restricts_resize;
  const double seconds = std::chrono::duration<double>(elapsed).count();
  const double fps = (frames.guest_output_refresh - previous.guest_output_refresh) / seconds;
  const double paint_fps = (frames.successful_ui_present - previous.successful_ui_present) / seconds;
  const int target = MobileModeFrameTarget(g_mobile_mode.load(), frame_limit);
  bool delivery_steady = true;
#if defined(RB_BLITZ_IOS)
  const auto cadence = rb_blitz::diag::framerate_probe::ReadIOSSwapCadence(window.swap_cursor);
  const bool continuous_window = cadence.continuous && cadence.sample_count >= 8 && paint_fps > 0;
  delivery_steady = continuous_window && IOSResizeCadenceAllowsPromotion(
      cadence.sample_count, cadence.p95_ms, cadence.longest_ms, paint_fps, target, 1 / seconds);
  const auto memory = ReadIOSResizeMemory();
  std::optional<IOSResizeGPUProgress> gpu_progress;
  if (memory.available) {
    gpu_progress = IOSResizeGPUProgress{memory.frontbuffer_size_submission,
        memory.guest_frontbuffer_width, memory.guest_frontbuffer_height,
        memory.frontbuffer_size_submission != 0 &&
            memory.completed_submission >= memory.frontbuffer_size_submission &&
            !memory.retired_render_target_bytes && !memory.retired_scaled_resolve_bytes &&
            !memory.retired_mailbox_bytes, memory.frontbuffer_geometry_version};
  }
  const auto hold = g_ios_resize_settling.Observe(now, gpu_progress, continuous_window, budget.thermal_critical);
  if (hold != IOSResizeHold::kReady || (budget.thermal_critical && !memory.available)) {
    window.controller.ClearCadence();
    if (thermal_changed || now >= window.report_after) {
      REXLOG_INFO("render: mobile scale mode={} context={} route={} tier={}p hold={}",
                  mode, context, route, tier,
                  memory.available ? IOSResizeHoldToken(hold) : "resize_gpu_unavailable");
      LogIOSResizeMemory(memory);
      window.report_after = now + std::chrono::seconds(10);
    }
    return {};
  }
  if (!cadence.continuous) {
    window.controller.ClearCadence();
    return {};
  }
#endif
  bool estimate_density = false;
  constexpr bool allow_cadence_floor = true;
#if defined(RB_BLITZ_IOS)
  estimate_density = drawable.width < drawable.height &&
      g_mobile_mode == MobileRenderScaleMode::kPerformance;
#endif
  auto proposal = window.controller.Observe(fps, memory_pressure, 1 / seconds, frame_limit,
                                             !thermal_restricts_resize, delivery_steady, estimate_density,
                                             allow_cadence_floor);
  bool thermal_reduction = false;
#if defined(RB_BLITZ_IOS)
  if (proposal && *proposal > tier && window.preferred_promotion) {
    proposal = window.controller.PreferPendingPromotion(std::exchange(window.preferred_promotion, 0));
  }
  if (!proposal && budget.thermal_critical && continuous_window && tier > 720) {
    proposal = window.controller.ReduceForThermalPressure();
    thermal_reduction = proposal.has_value();
  }
#endif
  const auto dimensions = CurrentInternalRenderSize();
  if (thermal_changed || now >= window.report_after || proposal) {
    const auto reason = thermal_reduction ? "thermal_downshift" :
        (proposal ? "trial" : MobileScaleHoldToken(window.controller.hold()));
    REXLOG_INFO("render: mobile scale mode={} context={} route={} tier={}p ceiling={}p size={}x{} "
                "guest_fps={:.2f} ui_present_fps={:.2f} target={} limit={} window_ms={:.0f} "
                "thermal_limited={} thermal_critical={} memory_pressure={} app_mib={} gpu_mib={} status={} next={}p",
                mode, context, route, tier, ceiling, dimensions.width, dimensions.height, fps, paint_fps,
                target, frame_limit, seconds * 1000,
                budget.thermal_limited, budget.thermal_critical, memory_pressure, budget.app_headroom_bytes >> 20,
                budget.gpu_headroom_bytes >> 20, reason, proposal.value_or(tier));
    window.report_after = now + std::chrono::seconds(10);
#if defined(RB_BLITZ_IOS)
    REXLOG_INFO("render: iOS mobile scale cadence context={} route={} tier={}p samples={} "
                "p95_ms={:.2f} longest_ms={:.2f} delivery_steady={}",
                context, route, tier, cadence.sample_count, cadence.p95_ms,
                cadence.longest_ms, delivery_steady);
#endif
  }
#endif
  const auto initial_proposal = proposal;
#if defined(RB_BLITZ_IOS)
  if (proposal) LogIOSResizeMemory(memory);
#endif
  while (proposal) {
#if defined(RB_BLITZ_IOS)
    const auto next = PlanMobileWindowFrame(drawable, *proposal, g_profile_scale, true).target;
    const bool supported = next.supported;
    const DisplayMode next_pixels{next.guest_size.width * next.draw_scale, next.guest_size.height * next.draw_scale};
    const auto measured_budget = MeasureIOSResize(memory, dimensions, next, budget);
    auto risk = measured_budget.value_or(MobileRenderRisk{});
    if (!measured_budget && supported) {
      risk = AssessMobileRenderRisk(dimensions, next_pixels, g_mobile_native_msaa, g_profile_scale,
                                    budget, dimensions, true);
      if (*proposal < tier && risk.high) {
        risk = AssessMobileDownshiftRisk(risk, dimensions, next_pixels, g_mobile_native_msaa,
                                        g_profile_scale, budget, true);
        if (!risk.high)
          REXLOG_INFO("render: mobile {} downshift {}p -> {}p within active resize budget ({} MiB app peak)",
                      context, tier, *proposal, risk.app_peak_bytes >> 20);
      }
    }
#else
    const int interface_tier = game ? g_profiles.at(SettingId::kInterfaceRenderScale).integer : *proposal;
    const int gameplay_tier = game ? *proposal : g_profiles.at(SettingId::kGameplayRenderScale).integer;
    const auto extents = PlanMobileRenderExtents(g_native, interface_portrait, gameplay_portrait,
                                                 interface_tier, gameplay_tier, g_profile_scale);
    const bool supported = extents.capacity == g_profile_scale;
#if defined(RB_BLITZ_XBOX_UWP)
    auto risk = *proposal > tier
        ? AssessXboxD3D12Resize(game ? extents.gameplay_pixels : extents.interface_pixels,
                               g_mobile_native_msaa, g_profile_scale, budget)
        : MobileRenderRisk{.high = false, .reason = MobileRenderRiskReason::kNone};
#else
    auto risk = AssessMobileRenderRisk(extents.interface_pixels, extents.gameplay_pixels,
        g_mobile_native_msaa, g_profile_scale, budget, dimensions);
#endif
#endif
    if (supported && !risk.high) {
      if (proposal != initial_proposal)
        REXLOG_INFO("render: mobile {} downshift {}p -> {}p within resize budget", context, tier, *proposal);
#if defined(RB_BLITZ_XBOX_UWP)
      if (window.deferred_resize == std::pair{*proposal,
              MobileRenderRiskReasonToken(MobileRenderRiskReason::kAppHeadroom)}) {
        REXLOG_INFO("render: Xbox promotion budget accepted context={} tier={}p next={}p "
                    "app_bytes={} additional_bytes={} allowed_bytes={}",
                    context, tier, *proposal, budget.app_headroom_bytes, risk.app_peak_bytes,
                    mobile_render_budget::Percent(budget.app_headroom_bytes,
                                                  mobile_render_budget::kMemoryUsePercent));
      }
#endif
      window.deferred_resize.reset();
#if defined(RB_BLITZ_IOS)
      REXLOG_INFO("render: iOS resize budget accepted context={} route={} tier={}p next={}p "
                  "measured={} thermal_limited={} app_mib={} reserve_mib={} gpu_mib={} estimated_app_mib={} "
                  "estimated_gpu_mib={} estimated_resolve_mib={}",
                  context, route, tier, *proposal, measured_budget.has_value(), budget.thermal_limited,
                  budget.app_headroom_bytes >> 20,
                  budget.app_headroom_reserve_bytes >> 20, budget.gpu_headroom_bytes >> 20, risk.app_peak_bytes >> 20,
                  risk.gpu_peak_bytes >> 20, risk.scaled_resolve_peak_bytes >> 20);
#endif
      return proposal;
    }
    const auto reason = supported ? MobileRenderRiskReasonToken(risk.reason) : std::string_view("capacity");
    const auto deferred = std::pair{*proposal, reason};
    if (proposal == initial_proposal && window.deferred_resize != deferred) {
      window.deferred_resize = deferred;
      REXLOG_INFO("render: mobile {} deferred {}p ({}; app={} MiB GPU={} MiB; "
                  "estimated app={} MiB GPU={} MiB resolves={} MiB)",
                  context, *proposal, reason,
                  budget.app_headroom_bytes >> 20, budget.gpu_headroom_bytes >> 20,
                  risk.app_peak_bytes >> 20, risk.gpu_peak_bytes >> 20, risk.scaled_resolve_peak_bytes >> 20);
#if defined(RB_BLITZ_XBOX_UWP)
      REXLOG_INFO("render: Xbox promotion budget context={} tier={}p next={}p "
                  "additional_mib={} allowed_mib={}", context, tier, *proposal, risk.app_peak_bytes >> 20,
                  mobile_render_budget::Percent(budget.app_headroom_bytes,
                                                mobile_render_budget::kMemoryUsePercent) >> 20);
#endif
#if defined(RB_BLITZ_IOS)
      rex::log::Flush();
#endif
    }
#if defined(RB_BLITZ_IOS)
    proposal = *proposal > tier ? window.controller.RetryAdjacentPromotion()
                                : window.controller.TryLowerTierAfterDeferral();
#else
#if defined(RB_BLITZ_XBOX_UWP)
    if (supported && risk.reason == MobileRenderRiskReason::kAppHeadroom) {
      const auto output = game ? extents.gameplay_pixels : extents.interface_pixels;
      RequestXboxResizeReclaim(game, route, *proposal, output.width, output.height);
    }
    window.settle_until = now + std::chrono::milliseconds(1500);
#endif
    proposal.reset();
#endif
  }
  if (initial_proposal) window.controller.Defer();
  return {};
}
#endif

rb_blitz::settings::DisplayMode MobileProfilePixels(
    rb_blitz::settings::DisplayMode native, bool portrait, int value) {
  return rb_blitz::settings::DeviceRenderScalePixels(native, portrait, value);
}
}  // namespace

void rb_blitz::settings::ConfigureResolutionProfiles(DisplayMode native, int draw_scale, bool mobile,
    const std::map<SettingId, Value>& values, bool device, MobileRenderScaleMode mode,
    MobileModeCeiling ceiling, bool native_msaa, [[maybe_unused]] bool d3d12) {
  std::lock_guard lock(g_profiles_mutex);
  g_native = native.width > 0 && native.height > 0 ? native : DisplayMode{1280,720};
  g_profile_scale = draw_scale;
  g_mobile_profiles = mobile;
  g_device_profiles = device;
  g_profile_first_frame = true;
  g_profiles = values;
  g_desktop_profile_choices = mobile ? std::vector<Choice>{} : ProfileResolutionChoices(g_native);
  g_desktop_display_change = {};
  g_desktop_display_pending.store(false, std::memory_order_release);
#if defined(RB_BLITZ_IOS)
  g_ios_profile_generation.fetch_add(1, std::memory_order_relaxed);
#elif defined(_WIN32)
  g_d3d12_profile_generation.fetch_add(1, std::memory_order_relaxed);
  g_d3d12_resize_enabled = d3d12;
#endif
  g_portrait_target_widths = 0;
  g_internal_render_size = 0;
  g_mobile_layout_extent = 0;
#if defined(RB_BLITZ_IOS) || defined(RB_BLITZ_ANDROID) || defined(RB_BLITZ_XBOX_UWP)
  g_mobile_native_msaa = native_msaa;
  g_mobile_ceiling = ceiling;
  g_requested_mobile_mode = mode;
  InitializeMobileMode(mode);
#else
  g_desktop_mode = mode;
  g_desktop_windows = {};
  g_desktop_previous_game = false;
  (void)ceiling;
  (void)native_msaa;
#endif
}

rb_blitz::settings::DisplayMode rb_blitz::settings::CurrentInternalRenderSize() {
  const auto size = g_internal_render_size.load(std::memory_order_relaxed);
  return {int(size >> 32), int(uint32_t(size))};
}

#if defined(RB_BLITZ_IOS) || defined(RB_BLITZ_ANDROID) || defined(RB_BLITZ_XBOX_UWP)
bool rb_blitz::settings::ApplyMobileGraphicsMode(MobileRenderScaleMode mode, std::string* error) {
  if (mode == MobileRenderScaleMode::kInactive) {
    if (error) *error = "unsupported mobile graphics mode";
    return false;
  }
  g_requested_mobile_mode = mode;
  return true;
}

rb_blitz::settings::MobileRenderScaleMode rb_blitz::settings::CurrentMobileGraphicsMode() {
  return g_mobile_mode;
}
#else
bool rb_blitz::settings::ApplyDesktopGraphicsMode(MobileRenderScaleMode mode, std::string* error) {
  std::lock_guard lock(g_profiles_mutex);
  if (g_mobile_profiles) {
    if (error) *error = "unsupported desktop graphics mode";
    return false;
  }
  g_desktop_mode = mode;
  return true;
}
#endif

bool rb_blitz::settings::QueueResolutionProfile(SettingId id, const Value& value, std::string* error) {
  std::lock_guard lock(g_profiles_mutex);
  const bool scale = id == SettingId::kInterfaceRenderScale || id == SettingId::kGameplayRenderScale;
  const bool portrait = g_device_profiles && (id == SettingId::kGameplayRenderScale
      ? GameplayPortraitEnabled() : InterfacePortraitEnabled());
  const auto basis = g_desktop_display_change.choices.empty() ? g_native : g_desktop_display_change.basis;
  const auto pixels = scale ? MobileProfilePixels(g_native, portrait, value.integer)
                            : ProfileResolution(value.text, basis);
  const auto geometry = schema::CurrentReleaseUsesMobileWindowOrientation()
      ? platform::CurrentMobileWindowGeometry() : platform::MobileWindowGeometry{};
  const auto plan = scale && geometry.version
      ? PlanMobileWindowFrame({geometry.drawable_width, geometry.drawable_height},
                              value.integer, g_profile_scale).target
      : ProfileGuestFrame(pixels, g_profile_scale);
  if (!IsResolutionProfile(id) || !g_profile_scale ||
      (scale ? value.kind != ValueKind::kInt || !IsDeviceRenderScaleValue(value.integer)
             : value.kind != ValueKind::kEnum) ||
      !plan.supported) {
    if (error) *error = "the resolution profile cannot be rendered by this device";
    return false;
  }
  g_profiles[id] = value;
#if defined(_WIN32)
  g_d3d12_profile_revision.fetch_add(1, std::memory_order_relaxed);
#endif
  if (g_desktop_display_change.profiles.contains(id)) {
    g_desktop_display_change.profiles[id] = value;
    g_desktop_display_change.generation = ++g_desktop_display_generation;
  }
  return true;
}

bool rb_blitz::settings::QueueDesktopDisplaySetting(SettingId id, const Value& value, DisplayMode basis,
                                                    const std::map<SettingId, Value>& profiles,
                                                    std::string* error) {
  std::lock_guard lock(g_profiles_mutex);
  const auto fail = [&](const char* reason) {
    if (error) *error = reason;
    return false;
  };
  if (!g_profile_scale || !IsDesktopDisplaySetting(id) ||
      schema::CurrentReleaseUsesMobileWindowOrientation())
    return fail("desktop display profiles are unavailable");

  if (id == SettingId::kForce16By9) {
    if (g_mobile_profiles || value.kind != ValueKind::kBool)
      return fail("desktop aspect policy is unavailable");
    auto choices = ProfileResolutionChoices(basis);
    for (const auto profile : {SettingId::kInterfaceResolution, SettingId::kGameplayResolution}) {
      const auto& selection = profiles.at(profile);
      if (!ProfileGuestFrame(ProfileResolution(selection.text, basis), g_profile_scale).supported)
        return fail("the aspect policy needs a larger render allocation");
    }
    g_desktop_display_change.basis = basis;
    g_desktop_display_change.choices = std::move(choices);
    g_desktop_display_change.profiles = profiles;
  }
  g_desktop_display_change.settings.insert_or_assign(id, value);
  g_desktop_display_change.generation = ++g_desktop_display_generation;
  g_desktop_display_pending.store(true, std::memory_order_release);
  return true;
}

void rb_blitz::settings::SetBootRenderFrame(uint32_t width, uint32_t height) {
  // A zero height would ask the title for a degenerate frame; keep the measured 720 instead.
  const uint32_t safe_height = height == 0 ? 720 : height;
  g_render_height.store(safe_height, std::memory_order_relaxed);
  // A width of 0, and any width that is exactly 16:9 of the height, is what the title derives for
  // itself. Leaving the override off in that case keeps every existing boot on the title's own
  // arithmetic - including its 4:3 branch, which no plan would have produced.
  const bool title_derives_it = width == 0 || uint64_t(width) * 9 == uint64_t(safe_height) * 16;
  g_render_width.store(title_derives_it ? 0 : width, std::memory_order_relaxed);
}

void rb_blitz::settings::SetBootRenderHeight(uint32_t height) {
  // Keep the title's measured 540p allocation and let the Xenos backend scale
  // render targets, viewports and resolves. This is rendering at the requested
  // resolution, not resizing an already rendered frame. The 1080p guest allocation path
  // corrupts title-screen assets before the menu is reached.
  g_render_height.store(height == 0 ? 720 : height, std::memory_order_relaxed);
}

uint32_t rb_blitz::settings::BootRenderWidth() {
  return g_render_width.load(std::memory_order_relaxed);
}

uint32_t rb_blitz::settings::BootRenderHeight() {
  return g_render_height.load(std::memory_order_relaxed);
}

void rb_blitz::settings::SetBootPortraitFrame(uint32_t width, uint32_t height) {
  g_portrait_width = width;
  g_portrait_height = height;
}
void rb_blitz::settings::ConfigureOrientations(bool interface_portrait, bool gameplay_portrait) {
  // Each fresh guest image starts with the original literal pool.
  g_written_layout_aspect = 0;
  g_mobile_layout_extent = 0;
  g_authored_interface_portrait = interface_portrait;
  g_interface_portrait = interface_portrait;
  g_gameplay_portrait = gameplay_portrait;
  g_active_portrait = interface_portrait;
}
void rb_blitz::settings::SetDesktopOrientationRouteReady(bool ready) {
  g_desktop_orientation_ready.store(ready, std::memory_order_release);
}
bool rb_blitz::settings::DesktopOrientationRouteReady() {
  return g_desktop_orientation_ready.load(std::memory_order_acquire);
}
bool rb_blitz::settings::AuthoredInterfacePortraitEnabled() {
  return g_authored_interface_portrait && !DesktopOrientationRouteReady();
}
bool rb_blitz::settings::InterfacePortraitEnabled() { return g_interface_portrait.load(); }
bool rb_blitz::settings::GameplayPortraitEnabled() { return g_gameplay_portrait.load(); }
uint32_t rb_blitz::settings::BootPortraitWidth() { return g_active_portrait ? g_portrait_width.load() : 0; }
uint32_t rb_blitz::settings::BootPortraitHeight() { return g_active_portrait ? g_portrait_height.load() : 0; }
uint32_t rb_blitz::settings::GameplayPortraitWidth() { return g_gameplay_portrait ? g_portrait_width.load() : 0; }
uint32_t rb_blitz::settings::GameplayPortraitHeight() { return g_gameplay_portrait ? g_portrait_height.load() : 0; }
float rb_blitz::settings::PortraitRenderTargetProjectionScale() {
  const auto widths = g_portrait_target_widths.load();
  return PortraitTargetProjectionScale(uint32_t(widths >> 32), uint32_t(widths));
}
bool rb_blitz::settings::CompactPortraitRenderTargetActive() {
  return g_portrait_target_widths.load() != 0;
}

// 0x823F382C, the title's own `li r11,720`, before it stores its choice at +68 and derives the
// width from it. Setting r11 here is what lets the title lay out at a height it would not have
// chosen (config/functions.toml carries the entry; src/diag/probe_points.cpp forces the
// half-resolution flag when that height is 540, so the title takes its own 540 path).
void RenderHeightHook(PPCRegister& r11) {
  r11.u32 = rb_blitz::settings::BootRenderHeight();
}

// 0x823F3878, the `stw r7,64(r30)` that publishes the frame width, *before* it runs. The title
// reaches here through either aspect branch:
//
//   0x823F385C  divw r7,height*4,3     (4:3)     -> r29 too
//   0x823F3870  divw r7,height*16,9    (16:9)    -> r29 too
//   0x823F3878  stw r7,64(r30)
//
// r7 is the width field; r29 is the same width carried into the two-rect table the function
// builds right after (+848), so both have to agree or the frame and its viewport disagree.
// With no override (width 0) neither register is touched and the title's own arithmetic stands.
void RenderFrameWidthHook(PPCRegister& r7, PPCRegister& r29) {
  const uint32_t width = rb_blitz::settings::BootRenderWidth();
  if (width == 0) {
    return;
  }
  r7.u32 = width;
  r29.u32 = width;
}

namespace {
// Big-endian helpers: the guest is a big-endian machine and these are its own floats.
uint32_t LoadGuestBe32(const uint8_t* p) {
  return (uint32_t(p[0]) << 24) | (uint32_t(p[1]) << 16) | (uint32_t(p[2]) << 8) | uint32_t(p[3]);
}

void StoreGuestBe32(uint8_t* p, uint32_t value) {
  p[0] = static_cast<uint8_t>(value >> 24);
  p[1] = static_cast<uint8_t>(value >> 16);
  p[2] = static_cast<uint8_t>(value >> 8);
  p[3] = static_cast<uint8_t>(value);
}
}  // namespace

void rb_blitz::settings::WriteGuestLayoutAspect(uint8_t* base) {
  uint32_t width = g_render_width.load(std::memory_order_relaxed);
  uint32_t height = g_render_height.load(std::memory_order_relaxed);
  if (const auto extent = g_mobile_layout_extent.load()) {
    const auto drawable_width = uint32_t(extent >> 32);
    const auto drawable_height = uint32_t(extent);
    // Guest scenes use the source canvas. The compact camera supplies the
    // portrait projection, so inverting the layout again stretches the scene.
    width = std::max(drawable_width, drawable_height);
    height = std::min(drawable_width, drawable_height);
  } else {
    std::lock_guard lock(g_profiles_mutex);
    if (g_profile_scale) {
      // Desktop scene proportions are selected at boot. Pixel rounding in lower tiers
      // must not alter camera ratios or mutate already-loaded scene layouts.
      width = std::max(g_native.width, g_native.height);
      height = std::min(g_native.width, g_native.height);
    }
  }
  // Returning from a custom frame to 16:9 must restore the original layout constants.
  if (base == nullptr || height == 0) {
    return;
  }
  const float inverse_aspect = width ? float(height) / float(width) : 9.0f / 16.0f;
  const uint32_t bits = [&] {
    uint32_t value = 0;
    std::memcpy(&value, &inverse_aspect, sizeof(value));
    return value;
  }();
  auto& written = g_written_layout_aspect;
  if (written == bits) {
    return;  // already this boot's value; do not touch the image again
  }
  // The literal pool is inside the image's code region and the page is read-only (the first
  // attempt on the sibling 16/9 constant was refused as a guest access violation). Our own
  // process owns the page, so it is opened for the write and closed again.
  const auto write_guarded = [&](uint32_t address, uint32_t guard, uint32_t value,
                                 const char* what) -> bool {
    uint8_t* field = rex::memory::GuestPtr<uint8_t*>(base, address);
    if (field == nullptr) {
      return false;
    }
    const uint32_t before = LoadGuestBe32(field);
    // Shape guard: these addresses are only meaningful on the image they were measured on. If the
    // field does not hold its measured value, the image is not that image, and writing a float
    // into whatever is there would be worse than leaving the layout alone.
    if (before != guard && before != written) {
      REXLOG_WARN("render: 0x{:08X} holds {:#010X}, not the measured {:#010X}; {} left alone "
                  "(unsupported image?)",
                  address, before, guard, what);
      return false;
    }
    if (!rb_blitz::platform::WriteProtectedGuestBe32(field, value)) {
      REXLOG_WARN("render: 0x{:08X} could not be opened for the {}", address, what);
      return false;
    }
    REXLOG_INFO("render: {} 0x{:08X} {:#010X} -> {:#010X}", what, address, before, value);
    return true;
  };
  size_t done = 0;
  for (const uint32_t address : {kLayoutAspectLo, kLayoutAspectHi}) {
    if (write_guarded(address, kAspect16By9Inverse, bits, "layout aspect")) {
      ++done;
    }
  }
  // Only latch once the writes really landed, so a boot that reached here before the fields were
  // mapped (or on an image whose guard refused) tries again rather than silently giving up.
  if (done == 2) {
    written = bits;
  }
}

REX_EXTERN(sub_823F1318);  // X360 render-target/depth pair allocation
REX_EXTERN(sub_82508428); // D3D texture allocation
REX_EXTERN(sub_8250EC88); // D3DResource::Release, including deferred GPU destruction
REX_EXTERN(sub_82508270); // texture LockRect
REX_EXTERN(sub_82506828); // texture UnlockRect
REX_EXTERN(sub_823E9CE0); // bind the current color/depth pair and invalidate the material cache
REX_EXTERN(sub_823ED1D8); // RndTex wrapper: bind texture and refresh its dimensions/format
REX_EXTERN(sub_825087A8); // D3D device SetTexture, including raw sampler pointer tracking
REX_EXTERN(__imp__sub_82203260); // lazy frame begin, before native tiling captures its rectangles

namespace {
void ReleaseProfileResource(PPCContext& ctx, uint8_t* base, uint32_t resource) {
  ctx.r3.u32 = resource;
  sub_8250EC88(ctx, base);
}

void ReleaseProfileResources(PPCContext& ctx, uint8_t* base, const std::array<uint32_t, 9>& resources) {
  for (const uint32_t resource : resources)
    if (resource) ReleaseProfileResource(ctx, base, resource);
}

#if defined(RB_BLITZ_XBOX_UWP)
size_t RetireXboxProfileResources(const PPCContext& caller, uint8_t* base, uint32_t device,
                                  uint64_t generation,
                                  const std::array<uint32_t, 9>* replaced = nullptr) {
  auto& retirement = g_xbox_profile_retirement;
  if (retirement.generation != generation || retirement.base != base || retirement.device != device) {
    // A destroyed device or guest image owns its own resource teardown.
    retirement.resources.clear();
    retirement.generation = generation;
    retirement.base = base;
    retirement.device = device;
  }
  if (!replaced && retirement.resources.empty()) return 0;

  // D3DResource::Release waits in sub_8251E390 if the command ring has
  // not consumed the resource's last reference. Read the same cursor that
  // the native wait uses, but leave in-flight resources for a later frame.
  constexpr uint32_t kResourceCursorOffset = 8;
  constexpr uint32_t kCompletedCursorPointerOffset = 11024;
  constexpr uint32_t kIssuedCursorOffset = 11036;
  const uint32_t completed_address = LoadGuestBe32(base + device + kCompletedCursorPointerOffset);
  PPCContext release = caller;
  rex::ppc::OpenCallFrame(release, base, 768);
  if (!completed_address) {
    if (replaced) ReleaseProfileResources(release, base, *replaced);
    return 0;
  }
  const uint32_t issued = LoadGuestBe32(base + device + kIssuedCursorOffset);
  const auto* completed_word = rex::memory::GuestPtr<const rex::be_u32*>(base, completed_address);
  const uint32_t completed = completed_word->Load(std::memory_order_acquire);
  const auto try_release = [&](uint32_t resource) {
    if (rb_blitz::settings::GuestRenderResourceInFlight(
            LoadGuestBe32(base + resource + kResourceCursorOffset), issued, completed)) {
      return false;
    }
    ReleaseProfileResource(release, base, resource);
    return true;
  };
  std::erase_if(retirement.resources, try_release);
  const size_t previously_retired = retirement.resources.size();
  if (replaced)
    for (uint32_t resource : *replaced)
      if (resource && !try_release(resource)) retirement.resources.push_back(resource);
  return retirement.resources.size() - previously_retired;
}
#endif

#if defined(RB_BLITZ_IOS)
void DiscardIOSResize(const PPCContext& caller, const ProfileResizeKey& current, bool cancel_trial,
                      std::string_view reason) {
  if (!g_ios_pending_resize) return;
  const auto discarded = std::exchange(g_ios_pending_resize, std::nullopt);
  // A new guest image has its own heap. Its renderer cannot release a
  // partially prepared resource from the preceding image.
  if (discarded->key.generation != current.generation || discarded->key.base != current.base) {
    LogIOSResizePhase(discarded->attempt, "discarded", "guest_image_changed");
    return;
  }
  LogIOSResizePhase(discarded->attempt, "discard", reason);
  if (cancel_trial && discarded->tier) {
    std::lock_guard lock(g_profiles_mutex);
    g_mobile_windows[discarded->key.gameplay ? 1 : 0].controller.Defer();
  }
  PPCContext ctx = caller;
  rex::ppc::OpenCallFrame(ctx, current.base, 768);
  ReleaseProfileResources(ctx, current.base, discarded->resources.handles);
  LogIOSResizePhase(discarded->attempt, "discarded", reason);
}
#endif

#if defined(_WIN32)
void DiscardD3D12Resize(const PPCContext& caller, const ProfileResizeKey& current) {
  const auto discarded = std::exchange(g_d3d12_pending_resize, std::nullopt);
#if defined(RB_BLITZ_XBOX_UWP)
  if (auto* presentation = REX_INTERFACE(rex::gpu::IGraphicsOutputPreparation))
    presentation->RequestGuestOutputPreparation({});
#endif
  if (discarded->key.generation != current.generation || discarded->key.base != current.base)
    return;
  {
    std::lock_guard lock(g_profiles_mutex);
#if defined(RB_BLITZ_XBOX_UWP)
    g_mobile_windows[discarded->key.gameplay ? 1 : 0].controller.Defer();
#else
    auto& window = g_desktop_windows[discarded->key.gameplay ? 1 : 0];
    window.controller.Defer();
    window.started = {};
#endif
  }
  PPCContext ctx = caller;
  rex::ppc::OpenCallFrame(ctx, current.base, 768);
  ReleaseProfileResources(ctx, current.base, discarded->resources.handles);
}
#endif

void PublishPortraitTarget(PPCContext& ctx, uint8_t* base, uint32_t source_width,
                           uint32_t target_width, bool compact) {
  const uint64_t widths = compact ? (uint64_t(source_width) << 32) | target_width : 0;
  const auto previous = g_portrait_target_widths.exchange(widths);
  if (rb_blitz::settings::PortraitTargetProjectionScale(uint32_t(previous >> 32), uint32_t(previous)) ==
      rb_blitz::settings::PortraitTargetProjectionScale(uint32_t(widths >> 32), uint32_t(widths))) return;
  // Camera selection can precede lazy frame begin. Refresh the already-current
  // camera after publishing the new target, before its first draw uses it.
  rb_blitz::settings::RefreshPortraitRenderTargetCamera(ctx, base,
      LoadGuestBe32(base + 0x8284A108));  // RndCam::sCurrent
}
}  // namespace

void rb_blitz::settings::UpdateResolutionProfile(PPCContext& caller, uint8_t* base, uint32_t renderer) {
  if (!base || !renderer) return;
#if defined(RB_BLITZ_IOS)
  std::lock_guard resize_lock(g_ios_resize_mutex);
#endif
  const auto read = [&](uint32_t offset) { return LoadGuestBe32(base + renderer + offset); };
  const uint32_t flags = read(796);
  const bool tiled = !(flags & 1), vertical = (flags & 2) != 0;
  DisplayMode pixels;
  GuestScreenPlan source_plan, plan;
  int scale;
  bool first_frame;
  SettingId active;
  Value selected, requested_profile;
#if !defined(RB_BLITZ_IOS) && !defined(RB_BLITZ_ANDROID) && !defined(RB_BLITZ_XBOX_UWP)
  std::optional<int> desktop_trial;
#endif
  DesktopDisplayChange desktop;
  const bool game = input::GameplayResolutionActive();
  const bool game_screen = input::GameScreenActive();
  const bool mobile_window = schema::CurrentReleaseUsesMobileWindowOrientation();
  const bool desktop_window = DesktopOrientationRouteReady();
  const bool follows_window = mobile_window || desktop_window;
  const auto geometry = follows_window ? platform::CurrentMobileWindowGeometry()
                                       : platform::MobileWindowGeometry{};
  if (follows_window && !geometry.active) return;
  if (g_geometry_guest != base) {
    g_geometry_guest = base;
    g_render_geometry_version = 0;
  }
  const bool geometry_change = follows_window && geometry.version != g_render_geometry_version;
  if (g_desktop_display_pending.load(std::memory_order_acquire)) {
    std::lock_guard lock(g_profiles_mutex);
    desktop = g_desktop_display_change;
  }
  const bool interface_portrait = follows_window ? geometry.IsPortrait() : InterfacePortraitEnabled();
  const bool gameplay_portrait = follows_window ? interface_portrait : GameplayPortraitEnabled();
  const bool autosave_warning = input::MenuScreenIs("autosave_warning_screen");
  const bool compact = follows_window ? geometry.IsPortrait()
      : CompactPortraitContext(game_screen, game, interface_portrait, gameplay_portrait,
                               input::PortraitSplashActive(), autosave_warning);
  if (!follows_window)
    g_active_portrait = game_screen ? GameplayPortraitEnabled() : InterfacePortraitEnabled();
  const auto publish_desktop = [&] {
    if (desktop.settings.empty()) return;
    std::lock_guard lock(g_profiles_mutex);
    if (!desktop.choices.empty()) {
      g_native = desktop.basis;
      g_desktop_profile_choices = std::move(desktop.choices);
      for (const auto& [id, value] : desktop.profiles) g_profiles.insert_or_assign(id, value);
    }
    g_interface_portrait = interface_portrait;
    g_gameplay_portrait = gameplay_portrait;
    g_active_portrait = game_screen ? gameplay_portrait : interface_portrait;
  };
  const auto accept_geometry = [&]([[maybe_unused]] uint32_t width, [[maybe_unused]] uint32_t height) {
    if (!follows_window) return;
#if !defined(RB_BLITZ_XBOX_UWP)
    if (mobile_window)
      rex::kernel::xboxkrnl::VdSetGuestSwapGeometry(geometry.version, width, height,
                                                  geometry.drawable_width, geometry.drawable_height);
#endif
    if (!geometry_change) return;
    g_render_geometry_version = geometry.version;
    [[maybe_unused]] const auto previous_drawable = mobile_window ? g_mobile_layout_extent.exchange(
        (uint64_t(geometry.drawable_width) << 32) | uint32_t(geometry.drawable_height)) : 0;
    g_interface_portrait = g_gameplay_portrait = g_active_portrait = geometry.IsPortrait();
#if defined(RB_BLITZ_IOS)
    const auto previous_render = CurrentInternalRenderSize();
    if (!previous_drawable) {
      const auto basis = IOSProfileDrawable();
      REXLOG_INFO("mobile_geometry: iOS startup version={} basis={}x{} tier={}p multiplier={} mode={}",
                  geometry.version, basis.width, basis.height, requested_profile.integer, scale,
                  MobileRenderScaleModeToken(g_mobile_mode.load()));
    }
    UpdateIOSWindowTiers({geometry.drawable_width, geometry.drawable_height}, active, selected.integer);
    REXLOG_INFO("mobile_geometry: iOS density version={} render={}x{} previous_render={}x{} "
                "previous_drawable={}x{} multiplier={} mode={}", geometry.version, width * scale,
                height * scale, previous_render.width, previous_render.height, previous_drawable >> 32,
                uint32_t(previous_drawable), scale, MobileRenderScaleModeToken(g_mobile_mode.load()));
#endif
    ui::PublishPortraitViewport({float(geometry.logical_width), float(geometry.logical_height),
        float(geometry.safe_x), float(geometry.safe_y), float(geometry.safe_width),
        float(geometry.safe_height), geometry.version, geometry.drawable_width, geometry.drawable_height});
    REXLOG_INFO("{}: guest version={} surface={} target={}x{} drawable={}x{} "
                "safe={},{} {}x{}", mobile_window ? "mobile_geometry" : "desktop_geometry", geometry.version, geometry.surface, width, height,
                geometry.drawable_width, geometry.drawable_height, geometry.safe_x, geometry.safe_y,
                geometry.safe_width, geometry.safe_height);
  };
#if defined(RB_BLITZ_IOS) || defined(RB_BLITZ_ANDROID) || defined(RB_BLITZ_XBOX_UWP)
  std::optional<int> mobile_trial;
  const auto requested_mode = g_requested_mobile_mode.load();
#if defined(RB_BLITZ_XBOX_UWP)
  // Route every fixed Xbox preset through the same resize preflight.
  const bool adaptive = requested_mode != MobileRenderScaleMode::kInactive;
#else
  const bool adaptive = IsAdaptiveMobileMode(requested_mode);
#endif
  std::string_view gate;
  if (adaptive) {
    if (content_progress::IsFramerateUncapped() || input::MenuScreenIs("loading_screen"))
      gate = "loading";
    else if (game ? !game_screen : !input::MenuAvailable())
      gate = "route_transition";
    else if (autosave_warning
#if !defined(RB_BLITZ_IOS)
             || (input::MenuScreenIs("splash_screen") && !input::MainMenuMusicInputAvailable())
#endif
             )
      gate = "startup";
    else if (input::CalibrationMenuActive())
      gate = "calibration";
  }
  const uint64_t route = adaptive ? input::MenuScreenGeneration() : 0;
  const bool awaiting_geometry = follows_window &&
      platform::CurrentPresentedMobileGeometry().version != geometry.version;
#else
  const auto desktop_mode = g_desktop_mode.load();
  const bool desktop_stable = desktop_mode != MobileRenderScaleMode::kInactive &&
      !content_progress::IsFramerateUncapped() && !input::CalibrationMenuActive() &&
      !autosave_warning && !input::MenuScreenIs("loading_screen") &&
      (game ? game_screen : input::MenuAvailable()) &&
      (!input::MenuScreenIs("splash_screen") || input::MainMenuMusicInputAvailable());
  const uint64_t desktop_route = desktop_stable ? input::MenuScreenGeneration() : 0;
#endif
#if defined(RB_BLITZ_IOS)
  const auto profile_generation = g_ios_profile_generation.load(std::memory_order_relaxed);
  if (g_ios_settling_profile_generation != profile_generation) {
    g_ios_resize_settling = {};
    g_ios_settling_profile_generation = profile_generation;
  }
  const ProfileResizeKey resize_key{profile_generation, route, geometry.version, geometry.surface,
      base, renderer, read(452), read(800), read(808), read(796), requested_mode, game, compact};
  if (g_ios_deferred_frame_resize && g_ios_deferred_frame_resize->key != resize_key)
    g_ios_deferred_frame_resize.reset();
  if (g_ios_pending_resize && (g_ios_pending_resize->key != resize_key ||
      (g_ios_pending_resize->tier && !gate.empty())))
    DiscardIOSResize(caller, resize_key, true, "render_context_changed");
#elif defined(_WIN32)
#if defined(RB_BLITZ_XBOX_UWP)
  const auto resize_mode = requested_mode;
  const auto resize_route = route;
  const bool resize_route_stable = gate.empty() && !awaiting_geometry;
#else
  const auto resize_mode = desktop_mode;
  const auto resize_route = desktop_route;
  const bool resize_route_stable = desktop_stable && desktop.settings.empty() && !geometry_change;
#endif
  const auto profile_generation = g_d3d12_profile_generation.load(std::memory_order_relaxed);
  const ProfileResizeKey resize_key{profile_generation, resize_route, geometry.version, geometry.surface,
      base, renderer, read(452), read(800), read(808), flags, resize_mode, game, compact,
      desktop.generation, g_d3d12_profile_revision.load(std::memory_order_relaxed)};
  if (g_d3d12_pending_resize &&
      (g_d3d12_pending_resize->key != resize_key || !resize_route_stable))
    DiscardD3D12Resize(caller, resize_key);
#endif
  {
    std::lock_guard lock(g_profiles_mutex);
    scale = g_profile_scale;
    first_frame = g_profile_first_frame;
    if (!scale || g_profiles.empty()) return;
#if defined(RB_BLITZ_IOS) || defined(RB_BLITZ_ANDROID) || defined(RB_BLITZ_XBOX_UWP)
    if (g_mobile_mode != requested_mode) SetRunningMobileMode(requested_mode);
#endif
    active = g_mobile_profiles ? (game ? SettingId::kGameplayRenderScale : SettingId::kInterfaceRenderScale)
                               : (game ? SettingId::kGameplayResolution : SettingId::kInterfaceResolution);
#if defined(RB_BLITZ_IOS) || defined(RB_BLITZ_ANDROID) || defined(RB_BLITZ_XBOX_UWP)
    if (g_device_profiles) {
      auto& window = g_mobile_windows[game ? 1 : 0];
#if defined(RB_BLITZ_IOS)
      if (g_ios_pending_resize) mobile_trial = g_ios_pending_resize->tier;
      else
#elif defined(RB_BLITZ_XBOX_UWP)
      if (g_d3d12_pending_resize) mobile_trial = g_d3d12_pending_resize->tier;
      else
#endif
      if (awaiting_geometry) {
        if (window.started != MobileClock::time_point{}) window.controller.ClearCadence();
        window.started = {};
        window.last_frame = {};
#if defined(RB_BLITZ_IOS)
        g_ios_resize_settling.ResetCadence();
#endif
      } else if (adaptive) {
#if defined(RB_BLITZ_IOS)
        if (!g_ios_deferred_frame_resize)
#endif
          mobile_trial = SampleMobileTier(game, gate, route, interface_portrait, gameplay_portrait,
                                        {geometry.drawable_width, geometry.drawable_height});
      } else if (MobileClock::now() >= window.settle_until) {
        mobile_trial = window.controller.EnforceFixedTier();
      }
    }
#endif
    requested_profile = g_profiles.at(active);
    const auto projected = desktop.profiles.find(active);
    selected = projected == desktop.profiles.end() ? requested_profile : projected->second;
#if defined(RB_BLITZ_IOS) || defined(RB_BLITZ_ANDROID) || defined(RB_BLITZ_XBOX_UWP)
    if (mobile_trial) selected.integer = *mobile_trial;
#endif
    if (!g_mobile_profiles) {
      const auto& choices = desktop.choices.empty() ? g_desktop_profile_choices : desktop.choices;
      selected.text = ReconcileProfileResolutionToken(selected.text, choices);
    }
    pixels = g_mobile_profiles
        ? MobileProfilePixels(g_native, g_device_profiles &&
            (game ? gameplay_portrait : interface_portrait), selected.integer)
        : ProfileResolution(selected.text, desktop.choices.empty() ? g_native : desktop.basis);
#if !defined(RB_BLITZ_IOS) && !defined(RB_BLITZ_ANDROID) && !defined(RB_BLITZ_XBOX_UWP)
    if (!g_mobile_profiles) {
      auto& window = g_desktop_windows[game ? 1 : 0];
      const auto mode = desktop_mode;
      const auto context_mode = DesktopContextScaleMode(mode, game);
      if (window.ceiling.width != pixels.width || window.ceiling.height != pixels.height) {
        window = {};
        window.ceiling = pixels;
        window.mode = mode;
        const int initial_tier = context_mode == MobileRenderScaleMode::kPerformancePlus
            ? 720 : pixels.height;
        window.controller.Reset(context_mode, DesktopResolutionTiers(pixels), initial_tier);
      } else if (window.mode != mode) {
        // Off restores the selected ceiling. Other modes switch from the applied tier.
        if (mode == MobileRenderScaleMode::kInactive)
          window.controller.Reset(mode, DesktopResolutionTiers(pixels), pixels.height);
        else
          window.controller.SetMode(context_mode);
        window.controller.ClearCadence();
        window.mode = mode;
        window.started = {};
      }
      if (mode != MobileRenderScaleMode::kInactive && pixels.height > 720) {
        const bool stable = !first_frame && !geometry_change && desktop.settings.empty() && desktop_stable;
#if defined(_WIN32)
        if (g_d3d12_pending_resize) desktop_trial = g_d3d12_pending_resize->tier;
        else
#endif
          desktop_trial = SelectDesktopTier(window, game, stable, desktop_route);
        pixels = DesktopResolutionAtTier(pixels, desktop_trial.value_or(window.controller.tier()));
      }
    }
#endif
    if (desktop_window) {
      const auto desktop_frame = PlanDesktopWindowFrame(pixels,
          {geometry.drawable_width, geometry.drawable_height}, scale);
      plan = desktop_frame.target;
      source_plan.guest_size.width = int(desktop_frame.projection_source_width);
    } else if (mobile_window) {
      const bool allow_tall_portrait =
#if defined(RB_BLITZ_IOS)
          !title::settings_safe_graphics.Get();
#else
          false;
#endif
      const DisplayMode drawable{geometry.drawable_width, geometry.drawable_height};
#if defined(RB_BLITZ_IOS)
      if (allow_tall_portrait && geometry_change) {
        const int rotated = IOSWindowRotationTier(requested_mode, IOSProfileDrawable(),
                                                  drawable, selected.integer, scale);
        // An untiled MSAA frame can exceed the guest EDRAM address space even
        // when its extent fits the host allocation. Keep the current tier in
        // that case so the existing adaptive policy can continue from it.
        if (rotated != selected.integer && IOSWindowFrameFitsEdram(
            PlanMobileWindowFrame(drawable, rotated, scale, true).target.guest_size, tiled, vertical))
          selected.integer = rotated;
      }
#endif
      const auto mobile_frame = PlanMobileWindowFrame(drawable, selected.integer, scale, allow_tall_portrait);
      pixels = mobile_frame.source_pixels;
      plan = mobile_frame.target;
      source_plan.guest_size.width = int(mobile_frame.projection_source_width);
    } else {
      source_plan = ProfileGuestFrame(pixels, scale);
      plan = CompactPortraitRenderTarget(source_plan, compact);
    }
#if defined(RB_BLITZ_XBOX_UWP)
    if (!first_frame && !game && g_device_profiles &&
        g_d3d12_resize_enabled.load(std::memory_order_relaxed) &&
        input::MenuScreenIs("loading_screen")) {
      static std::optional<std::pair<uint64_t, uint64_t>> song_entry_reclaim;
      const auto loading_key = std::pair{profile_generation, input::MenuScreenGeneration()};
      if (song_entry_reclaim != loading_key) {
        const auto gameplay_pixels = MobileProfilePixels(g_native, gameplay_portrait,
            g_profiles.at(SettingId::kGameplayRenderScale).integer);
        const auto gameplay_frame = ProfileGuestFrame(gameplay_pixels, scale);
        if (gameplay_frame.supported &&
            (read(64) != uint32_t(gameplay_frame.guest_size.width) ||
             read(68) != uint32_t(gameplay_frame.guest_size.height))) {
          if (auto* reclaim = REX_INTERFACE(rex::gpu::IGraphicsResolveReclaim)) {
            // Move eviction of retired menu backing ahead of the first gameplay
            // draw. Keep bound textures and the previous frame's resources.
            const auto budget = CurrentMobileRenderBudget();
            const auto risk = AssessXboxD3D12Resize(gameplay_pixels, g_mobile_native_msaa, scale, budget);
            const uint64_t required_headroom =
                (risk.app_peak_bytes * 100 + mobile_render_budget::kMemoryUsePercent - 1) /
                mobile_render_budget::kMemoryUsePercent;
            const uint64_t texture_bytes = budget.app_headroom_bytes
                ? required_headroom - std::min(required_headroom, budget.app_headroom_bytes) : 0;
            REXLOG_INFO("render: Xbox song-entry reclaim requested route={} texture_bytes={}",
                        loading_key.second, texture_bytes);
            reclaim->RequestSongEntryReclaim(texture_bytes);
            song_entry_reclaim = loading_key;
          }
        }
      }
    }
#endif
#if defined(RB_BLITZ_IOS)
    if (g_device_profiles && !first_frame && !mobile_trial && !g_ios_pending_resize &&
        (geometry_change || (adaptive && game)) &&
        DeferIOSFrameResize(resize_key, selected.integer, plan,
            geometry_change ? DisplayMode{geometry.drawable_width, geometry.drawable_height} : DisplayMode{},
            geometry_change)) return;
#endif
  }
#if defined(RB_BLITZ_IOS) || defined(RB_BLITZ_ANDROID) || defined(RB_BLITZ_XBOX_UWP)
  const auto resize_started = mobile_trial ? MobileClock::now() : MobileClock::time_point{};
#endif
  const auto acknowledge = [&](bool applied, const std::string& error = {}) {
    if (applied) {
      const auto width = uint32_t(plan.guest_size.width * plan.draw_scale);
      const auto height = uint32_t(plan.guest_size.height * plan.draw_scale);
      g_internal_render_size.store((uint64_t(width) << 32) | height, std::memory_order_relaxed);
    }
#if defined(RB_BLITZ_IOS) || defined(RB_BLITZ_ANDROID) || defined(RB_BLITZ_XBOX_UWP)
    if (mobile_trial) {
      std::lock_guard lock(g_profiles_mutex);
      auto& window = g_mobile_windows[game ? 1 : 0];
#if defined(RB_BLITZ_IOS)
      window.controller.Acknowledge(*mobile_trial, applied,
          geometry.IsPortrait() && requested_mode == MobileRenderScaleMode::kPerformance);
#else
      window.controller.Acknowledge(*mobile_trial, applied);
#endif
      window.started = {};
      const double guest_ms = std::chrono::duration<double, std::milli>(MobileClock::now() - resize_started).count();
      REXLOG_INFO("render: mobile resize mode={} context={} tier={}p size={}x{} status={} guest_ms={:.2f}",
                  MobileRenderScaleModeToken(g_mobile_mode.load()), game ? "gameplay" : "interface",
                  *mobile_trial, plan.guest_size.width * plan.draw_scale,
                  plan.guest_size.height * plan.draw_scale, applied ? "applied" : "refused", guest_ms);
      if (applied) {
        g_profiles[active] = selected;
        // The first resized submissions still create attachments and resolves.
        // Judge the tier after those frames have passed through the mailbox.
        window.settle_until = MobileClock::now() + std::chrono::milliseconds(250);
      } else if (*mobile_trial == 720) {
        window.settle_until = MobileClock::now() + std::chrono::seconds(2);
      }
      return;
    }
#endif
#if !defined(RB_BLITZ_IOS) && !defined(RB_BLITZ_ANDROID) && !defined(RB_BLITZ_XBOX_UWP)
    if (desktop_trial) {
      std::lock_guard lock(g_profiles_mutex);
      auto& window = g_desktop_windows[game ? 1 : 0];
      window.controller.Acknowledge(*desktop_trial, applied, true);
      window.started = {};
      window.settle_until = DesktopClock::now() + std::chrono::milliseconds(250);
      REXLOG_INFO("render: desktop scale mode={} context={} tier={}p size={}x{} status={}",
                  MobileRenderScaleModeToken(window.mode), game ? "gameplay" : "interface",
                  *desktop_trial, plan.guest_size.width * plan.draw_scale,
                  plan.guest_size.height * plan.draw_scale, applied ? "applied" : "refused");
      return;
    }
#endif
    if (!desktop.settings.empty()) {
      bool latest = false;
      {
        std::lock_guard lock(g_profiles_mutex);
        latest = desktop.generation == g_desktop_display_change.generation;
        if (latest) {
          g_desktop_display_change = {};
          g_desktop_display_pending.store(false, std::memory_order_release);
        }
      }
      if (auto* runtime = boot::SettingsBoot::Current(); runtime && (applied || latest))
        for (const auto& [id, value] : desktop.settings)
          runtime->AcknowledgeResolutionProfile(id, value, applied, error);
    }
    if (geometry_change && !applied) return;
    if (auto* runtime = boot::SettingsBoot::Current())
      runtime->AcknowledgeResolutionProfile(active, requested_profile, applied, error);
  };
  const auto defer = [&]([[maybe_unused]] std::string_view reason) {
#if defined(_WIN32)
    if (g_d3d12_pending_resize) {
      DiscardD3D12Resize(caller, resize_key);
      return;
    }
#endif
#if !defined(RB_BLITZ_IOS) && !defined(RB_BLITZ_ANDROID) && !defined(RB_BLITZ_XBOX_UWP)
    if (desktop_trial) {
      std::lock_guard lock(g_profiles_mutex);
      auto& window = g_desktop_windows[game ? 1 : 0];
      window.controller.Defer();
      window.started = {};
    }
#endif
#if defined(RB_BLITZ_IOS) || defined(RB_BLITZ_ANDROID) || defined(RB_BLITZ_XBOX_UWP)
    if (mobile_trial) {
#if defined(RB_BLITZ_IOS)
      if (g_ios_pending_resize) {
        DiscardIOSResize(caller, resize_key, false, reason);
      } else {
        REXLOG_INFO("render: iOS resize deferred before preparation route={} tier={}p reason={}",
                    route, *mobile_trial, reason);
        rex::log::Flush();
      }
#endif
      std::lock_guard lock(g_profiles_mutex);
      g_mobile_windows[game ? 1 : 0].controller.Defer();
    }
#endif
  };
  if (!plan.supported) {
    static uint64_t unsupported_geometry = 0;
    if (geometry_change && unsupported_geometry != geometry.version) {
      unsupported_geometry = geometry.version;
      REXLOG_WARN("{}: version={} unsupported target at existing capacity={}",
                  mobile_window ? "mobile_geometry" : "desktop_geometry", geometry.version, scale);
    }
    defer("unsupported_frame");
    if (!desktop.settings.empty()) acknowledge(false, "desktop layout cannot use this frame");
    return;
  }
  const uint32_t w = plan.guest_size.width, h = plan.guest_size.height;
#if defined(RB_BLITZ_IOS)
  if (g_ios_pending_resize && (g_ios_pending_resize->guest_size.width != int(w) ||
      g_ios_pending_resize->guest_size.height != int(h))) {
    DiscardIOSResize(caller, resize_key, true, "replacement_extent_changed");
    return;
  }
#elif defined(_WIN32)
  if (g_d3d12_pending_resize && (g_d3d12_pending_resize->guest_size.width != int(w) ||
      g_d3d12_pending_resize->guest_size.height != int(h))) {
    DiscardD3D12Resize(caller, resize_key);
    return;
  }
#endif
#if defined(RB_BLITZ_IOS) || defined(RB_BLITZ_ANDROID) || defined(RB_BLITZ_XBOX_UWP)
  if (awaiting_geometry && !geometry_change && (read(64) != w || read(68) != h)) return;
#endif
  const uint32_t tile_w = tiled && !vertical ? ProfileTileExtent(w) : w;
  const uint32_t tile_h = tiled && vertical ? ProfileTileExtent(h) : h;
#if defined(RB_BLITZ_IOS)
  if (follows_window && !IOSWindowFrameFitsEdram(plan.guest_size, tiled, vertical)) {
    REXLOG_INFO("render: iOS portrait resize refused guest {}x{} with tile {}x{} (EDRAM)",
                w, h, tile_w, tile_h);
    acknowledge(false);
    return;
  }
#endif
#if defined(_WIN32)
#if defined(RB_BLITZ_XBOX_UWP)
  const bool xbox_interface_return = adaptive && !game && !first_frame && !mobile_trial &&
      (read(64) != w || read(68) != h);
  if (xbox_interface_return && !resize_route_stable) return;
  const bool d3d12_trial = g_d3d12_resize_enabled.load(std::memory_order_relaxed) &&
      (mobile_trial.has_value() || xbox_interface_return);
  static MobileClock::time_point xbox_resize_retry_after;
#else
  const bool d3d12_trial = g_d3d12_resize_enabled.load(std::memory_order_relaxed) &&
      desktop_trial.has_value();
#endif
  const bool staged = d3d12_trial &&
      g_d3d12_frame_reset_renderer == std::pair{profile_generation, renderer};
#if defined(RB_BLITZ_XBOX_UWP)
  if (adaptive && d3d12_trial && (!staged || MobileClock::now() < xbox_resize_retry_after)) {
    defer("awaiting_resize_preflight");
    return;
  }
#endif
#else
  constexpr bool d3d12_trial = false;
#endif
  if (auto* runtime = boot::SettingsBoot::Current();
      runtime && !geometry_change &&
      !runtime->BeginResolutionProfileFrame(active, selected, pixels, plan, d3d12_trial)) {
    defer("profile_frame_refused");
    if (!desktop.settings.empty()) acknowledge(false, "desktop layout frame was refused");
    return;
  }
  static DisplayMode failed;
  static uint64_t failed_geometry = 0;
#if defined(RB_BLITZ_IOS) || defined(RB_BLITZ_ANDROID) || defined(RB_BLITZ_XBOX_UWP)
  static MobileClock::time_point retry_mobile_floor_after;
  static unsigned geometry_failures = 0;
  static MobileRenderBudget geometry_failure_budget;
#endif
  const bool initial_tiles_match = !tiled || (read(848) == 2 &&
      read(852) == 0 && read(856) == 0 && read(860) == tile_w && read(864) == tile_h &&
      read(868) == (vertical ? 0 : tile_w) && read(872) == (vertical ? tile_h : 0) &&
      read(876) == w && read(880) == h);
  if (read(64) == w && read(68) == h && (!first_frame || initial_tiles_match)) {
#if defined(RB_BLITZ_IOS)
    DiscardIOSResize(caller, resize_key, false, "targets_already_match");
    if (geometry_change) g_ios_resize_settling.Retag(w, h, geometry.version);
#elif defined(_WIN32)
    if (g_d3d12_pending_resize) DiscardD3D12Resize(caller, resize_key);
#endif
    accept_geometry(w, h);
    publish_desktop();
    if (geometry_change || !desktop.settings.empty()) WriteGuestLayoutAspect(base);
    PublishPortraitTarget(caller, base, source_plan.guest_size.width, w, compact);
    { std::lock_guard lock(g_profiles_mutex); g_profile_first_frame = false; }
    failed = {};
    acknowledge(true);
    return;
  }
  if (desktop.settings.empty() && failed.width == int(w) && failed.height == int(h) &&
      (!follows_window || failed_geometry == geometry.version)) {
#if defined(RB_BLITZ_IOS) || defined(RB_BLITZ_ANDROID) || defined(RB_BLITZ_XBOX_UWP)
    // Full-screen replacement briefly overlaps the old targets. Retry a
    // rotation or required mobile floor after transient allocations retire.
    const auto now = MobileClock::now();
    bool retry = (geometry_change || (g_mobile_mode != MobileRenderScaleMode::kInactive &&
        selected.integer == 720)) && now >= retry_mobile_floor_after;
    if (retry && geometry_change && geometry_failures >= 3) {
      const auto budget = CurrentMobileRenderBudget();
      constexpr uint64_t kRetryHeadroomGain = 64ull << 20;
      retry = budget.app_headroom_bytes >= geometry_failure_budget.app_headroom_bytes + kRetryHeadroomGain &&
              budget.gpu_headroom_bytes >= geometry_failure_budget.gpu_headroom_bytes + kRetryHeadroomGain;
      if (!retry) retry_mobile_floor_after = now + std::chrono::seconds(1);
    }
#else
    constexpr bool retry = false;
#endif
    if (!retry) {
#if !defined(RB_BLITZ_IOS) && !defined(RB_BLITZ_ANDROID) && !defined(RB_BLITZ_XBOX_UWP)
      if (desktop_trial) acknowledge(false, "previous allocation was refused");
      else
#endif
        defer("prior_allocation_refusal");
      return;
    }
  }
  if (!read(452) || !read(800) || !read(808)) { defer("missing_render_targets"); return; }

#if defined(RB_BLITZ_ANDROID)
  if (geometry_change && !first_frame) {
    static uint64_t deferred = 0;
    static MobileClock::time_point retry_after;
    const auto now = MobileClock::now();
    if (deferred == geometry.version && now < retry_after) return;
    const auto current = CurrentInternalRenderSize();
    const auto budget = BudgetWithDrawableOverlap(CurrentMobileRenderBudget(),
        {geometry.drawable_width, geometry.drawable_height});
    const auto risk = AssessMobileRenderRisk(current, {int(w) * scale, int(h) * scale},
                                             g_mobile_native_msaa, scale, budget, current);
    if (risk.high || !budget.app_headroom_bytes || !budget.gpu_headroom_bytes) {
      if (deferred != geometry.version)
        REXLOG_WARN("mobile_geometry: Android resize deferred version={} reason={}", geometry.version,
                    MobileRenderRiskReasonToken(risk.reason));
      deferred = geometry.version;
      retry_after = now + std::chrono::milliseconds(250);
      return;
    }
  }
#endif
#if defined(RB_BLITZ_IOS)
  const bool staged = mobile_trial.has_value() || (geometry_change && !first_frame);
  uint32_t resize_attempt = g_ios_pending_resize ? g_ios_pending_resize->attempt : 0;
  if (!resize_attempt && (mobile_trial || !first_frame)) {
    resize_attempt = ++g_ios_resize_attempt;
    REXLOG_INFO("render: iOS resize attempt={} phase=begin context={} route={} mode={} path={} boundary={} "
                "tier={}p guest={}x{}->{}x{} scale={} compact={}",
                resize_attempt, game ? "gameplay" : "interface", route,
                MobileRenderScaleModeToken(requested_mode), staged ? "staged" : "immediate",
                adaptive && g_ios_frame_reset_renderer == std::pair{profile_generation, renderer}
                    ? "frame_reset" : "lazy_draw",
                selected.integer, read(64), read(68), w, h, scale, compact);
  }
#endif

  // Build a complete replacement before publishing any pointer or size. The
  // guest allocator owns EDRAM layout and resource lifetime. The multiplier
  // stays fixed; obsolete backend caches are pruned after the GPU frame ends.
  PPCContext ctx = caller;
  rex::ppc::OpenCallFrame(ctx, base, 768);
  const uint32_t scratch = ctx.r1.u32 + 128;
  std::memset(base + scratch, 0, 384);
  constexpr std::array<uint32_t, 9> fields{800,808,804,812,816,820,752,756,760};
  ProfileRenderResources immediate_resources;
#if defined(RB_BLITZ_IOS)
  if (staged && !g_ios_pending_resize)
    g_ios_pending_resize.emplace(PendingProfileResize{
        .key = resize_key, .tier = mobile_trial, .attempt = resize_attempt,
        .guest_size = plan.guest_size});
  auto& resources = staged ? g_ios_pending_resize->resources : immediate_resources;
#elif defined(_WIN32)
#if defined(RB_BLITZ_XBOX_UWP)
  const uint32_t output_width = w * plan.draw_scale;
  const uint32_t output_height = h * plan.draw_scale;
  auto* output_preparation = staged ? REX_INTERFACE(rex::gpu::IGraphicsOutputPreparation) : nullptr;
#endif
  if (staged && !g_d3d12_pending_resize) {
    g_d3d12_pending_resize.emplace(PendingProfileResize{
        .key = resize_key,
#if defined(RB_BLITZ_XBOX_UWP)
        .tier = mobile_trial,
#else
        .tier = desktop_trial,
#endif
        .attempt = 0, .guest_size = plan.guest_size,
        .prepare_started_us = rex::diagnostics::compile_trace::Now()});
#if defined(RB_BLITZ_XBOX_UWP)
    // Reuse the first reclaim for this route and tier, including requests from
    // coarse budget admission. Retries still use fresh memory and frame layouts.
    RequestXboxResizeReclaim(game, resize_route, selected.integer, output_width, output_height);
    if (output_preparation) {
      const auto budget = CurrentMobileRenderBudget();
      const uint64_t output_bytes = mobile_render_budget::Align(
          uint64_t(output_width) * output_height * 16, 64 * 1024);
      // An admitted promotion already charges these surfaces. Keep speculative allocation
      // small compared with fresh headroom on downshifts and manual changes as well.
      if (output_bytes <= budget.app_headroom_bytes / 4) {
        const uint32_t old_w = read(64), old_h = read(68);
        const uint64_t reserve = mobile_render_budget::Percent(
            budget.app_headroom_bytes, mobile_render_budget::kMemoryUsePercent);
        output_preparation->RequestGuestOutputPreparation({
            .width = output_width, .height = output_height,
            .guest_width = adaptive ? w : 0, .guest_height = h,
            .tile_width = tile_w, .tile_height = tile_h,
            .previous_guest_width = old_w, .previous_guest_height = old_h,
            .previous_tile_width = tiled && !vertical ? uint32_t(ProfileTileExtent(old_w)) : old_w,
            .previous_tile_height = tiled && vertical ? uint32_t(ProfileTileExtent(old_h)) : old_h,
            .attachment_budget_bytes = reserve - output_bytes});
      } else {
        output_preparation->RequestGuestOutputPreparation({});
      }
    }
#endif
  }
  auto& resources = staged ? g_d3d12_pending_resize->resources : immediate_resources;
#else
  auto& resources = immediate_resources;
#endif
  auto& fresh = resources.handles;
  const auto pair = [&](size_t index, uint32_t samples, uint32_t width, uint32_t height) {
    ctx.r3.u32 = width; ctx.r4.u32 = height; ctx.r5.u32 = samples;
    ctx.r6.u32 = scratch + 64; ctx.r7.u32 = scratch + 68;
    ctx.r8.u32 = scratch + index * 4; ctx.r9.u32 = scratch + (index + 1) * 4;
    sub_823F1318(ctx, base);
    fresh[index] = LoadGuestBe32(base + scratch + index * 4);
    fresh[index + 1] = LoadGuestBe32(base + scratch + (index + 1) * 4);
    resources.tile_layout = {LoadGuestBe32(base + scratch + 64), LoadGuestBe32(base + scratch + 68)};
    return fresh[index] && fresh[index + 1];
  };
  const auto texture = [&](size_t index, uint32_t format) {
    ctx.r3.u32 = w; ctx.r4.u32 = h; ctx.r5.u32 = 1; ctx.r6.u32 = 1;
    ctx.r7.u32 = 0; ctx.r8.u32 = format; ctx.r9.u32 = 0; ctx.r10.u32 = 3;
    StoreGuestBe32(base + ctx.r1.u32 + 88, scratch + index * 4);
    sub_82508428(ctx, base);
    fresh[index] = ctx.r3.u32;
    return fresh[index] != 0;
  };
  const auto lock_texture = [&](uint32_t resource) {
    std::memset(base + scratch + 128, 0, 8);
    ctx.r3.u32 = resource; ctx.r4.u32 = 0; ctx.r5.u32 = scratch + 128;
    ctx.r6.u32 = 0; ctx.r7.u32 = 0;
    sub_82508270(ctx, base);
    return ProfileTextureLock{LoadGuestBe32(base + scratch + 128),
                              LoadGuestBe32(base + scratch + 132)};
  };
  const auto clear_texture = [&](uint32_t data, size_t bytes) {
    std::memset(base + data, 0, bytes);
  };
  const auto unlock_texture = [&](uint32_t resource) {
    ctx.r3.u32 = resource; sub_82506828(ctx, base);
  };
  bool failed_to_initialize = false;
  const auto prepare = [&](size_t step) {
    if (step == 0) return pair(0, flags & 1 ? 1 : 0, w, h);
    if (step == 1) return pair(2, 1, tile_w, tile_h);
    constexpr std::array<uint32_t, 5> formats{0x18280186, 0x18280186, 0x18280106, 0x18280106, 0x1A220197};
    if (step < 2 + formats.size()) return texture(step + 2, formats[step - 2]);
    failed_to_initialize = !InitializeProfileResolveTextures({fresh[6], fresh[7]}, w, h,
                                                               lock_texture, clear_texture, unlock_texture);
    return !failed_to_initialize;
  };
  bool ready = false;
#if defined(RB_BLITZ_IOS)
  const auto prepare_step = [&](size_t step) {
    constexpr std::array<std::string_view, ProfileFramePreparation::kStepCount> operations{
        "allocate_main_pair", "allocate_tiled_pair", "allocate_scene_texture_0",
        "allocate_scene_texture_1", "allocate_resolve_texture_0", "allocate_resolve_texture_1",
        "allocate_depth_texture", "initialize_resolve_textures"};
    LogIOSResizePhase(resize_attempt, "prepare", operations[step]);
    const auto start = MobileClock::now();
    const bool prepared = prepare(step);
    if (staged) {
      const double elapsed_ms =
          std::chrono::duration<double, std::milli>(MobileClock::now() - start).count();
      auto& max_prepare_ms = g_ios_pending_resize->max_prepare_ms;
      max_prepare_ms = std::max(max_prepare_ms, elapsed_ms);
    }
    if (!prepared) LogIOSResizePhase(resize_attempt, "prepare_failed", operations[step]);
    else if (step + 1 == operations.size()) LogIOSResizePhase(resize_attempt, "preparation_complete");
    return prepared;
  };
  if (staged) {
    auto& pending = *g_ios_pending_resize;
    const auto result = pending.preparation.Advance(rb_blitz::diag::framerate_probe::IOSGuestPresentSequence(),
                                                     prepare_step);
    if (result == ProfileFramePreparation::Result::kWaiting) return;
    ready = result == ProfileFramePreparation::Result::kReady;
  } else
#elif defined(_WIN32)
  const auto& prepare_step = prepare;
  if (staged) {
    auto& pending = *g_d3d12_pending_resize;
#if defined(RB_BLITZ_XBOX_UWP)
    using OutputState = rex::gpu::GuestOutputPreparationState;
    const auto output_state = [&](bool claim) {
      return output_preparation ? output_preparation->ClaimGuestOutputPreparation(claim)
                                : OutputState::kUnavailable;
    };
    const auto defer_preflight = [&](OutputState state) {
      xbox_resize_retry_after = MobileClock::now() + std::chrono::milliseconds(1500);
      REXLOG_INFO("render: Xbox resize preflight deferred context={} output={}x{} reason={}",
                  game ? "gameplay" : "interface", output_width, output_height,
                  state == OutputState::kPending ? "timeout" :
                      state == OutputState::kFailed ? "allocation" : "unavailable");
      defer("output_preflight");
    };
    constexpr uint64_t kMaxOutputPreparationUs = 1'000'000;
    const auto waiting_for_output = [&](OutputState state) {
      return state == OutputState::kPending && rex::diagnostics::compile_trace::Now() -
          pending.prepare_started_us < kMaxOutputPreparationUs;
    };
    if (adaptive) {
      // Avoid building guest resources for a plan the host cannot allocate.
      const auto state = output_state(/*claim=*/false);
      if (waiting_for_output(state)) return;
      if (state != OutputState::kReady) {
        defer_preflight(state);
        return;
      }
    }
#endif
    const auto result = pending.preparation.Advance(g_d3d12_frame_reset_sequence, [&](size_t step) {
      const auto start = std::chrono::steady_clock::now();
      const bool prepared = prepare(step);
      const auto elapsed = std::chrono::steady_clock::now() - start;
      pending.max_prepare_ms = std::max(pending.max_prepare_ms,
          std::chrono::duration<double, std::milli>(elapsed).count());
      return prepared;
    });
    if (result == ProfileFramePreparation::Result::kWaiting) return;
    ready = result == ProfileFramePreparation::Result::kReady;
#if defined(RB_BLITZ_XBOX_UWP)
    if (ready) {
      const auto state = output_state(/*claim=*/true);
      if (waiting_for_output(state)) return;
      if (adaptive && state != OutputState::kReady) {
        defer_preflight(state);
        return;
      }
      if (state == OutputState::kPending && output_preparation)
        output_preparation->RequestGuestOutputPreparation({});
    }
#endif
  } else
#else
  const auto& prepare_step = prepare;
#endif
  {
    ready = true;
    for (size_t step = 0; step < ProfileFramePreparation::kStepCount; ++step) {
      if (prepare_step(step)) continue;
      ready = false;
      break;
    }
  }
  if (!ready) {
#if defined(RB_BLITZ_IOS)
    LogIOSResizePhase(resize_attempt, "release_partial_targets");
#endif
    ReleaseProfileResources(ctx, base, fresh);
#if defined(RB_BLITZ_IOS)
    g_ios_pending_resize.reset();
#elif defined(_WIN32)
#if defined(RB_BLITZ_XBOX_UWP)
    if (output_preparation) output_preparation->RequestGuestOutputPreparation({});
#endif
    g_d3d12_pending_resize.reset();
#endif
#if defined(RB_BLITZ_IOS) || defined(RB_BLITZ_ANDROID) || defined(RB_BLITZ_XBOX_UWP)
    if (geometry_change) {
      if (failed_geometry != geometry.version || failed.width != int(w) || failed.height != int(h))
        geometry_failures = 0;
      if (++geometry_failures >= 3) {
        geometry_failure_budget = CurrentMobileRenderBudget();
        REXLOG_WARN("mobile_geometry: version={} allocation failed repeatedly at the selected tier; "
                    "waiting for added headroom", geometry.version);
      }
    }
    retry_mobile_floor_after = MobileClock::now() + std::chrono::seconds(2);
#endif
    failed = {int(w), int(h)};
    failed_geometry = geometry.version;
    const char* error = failed_to_initialize ? "render texture initialization failed" : "render target allocation failed";
    acknowledge(false, error);
    REXLOG_WARN("render: {}x{} {}; keeping the previous frame", w, h, error);
    return;
  }
  if (follows_window) {
    const auto newest = platform::CurrentMobileWindowGeometry();
    if (!newest.active || newest.version != geometry.version) {
      ReleaseProfileResources(ctx, base, fresh);
#if defined(RB_BLITZ_IOS)
      g_ios_pending_resize.reset();
#elif defined(_WIN32)
#if defined(RB_BLITZ_XBOX_UWP)
      if (output_preparation) output_preparation->RequestGuestOutputPreparation({});
#endif
      g_d3d12_pending_resize.reset();
#endif
#if defined(RB_BLITZ_IOS) || defined(RB_BLITZ_ANDROID) || defined(RB_BLITZ_XBOX_UWP)
      if (mobile_trial) {
        std::lock_guard lock(g_profiles_mutex);
        g_mobile_windows[game ? 1 : 0].controller.Defer();
      }
#else
      defer("window_geometry_changed");
#endif
      return;
    }
  }
#if defined(RB_BLITZ_IOS)
  if ((adaptive || geometry_change) && (read(64) != w || read(68) != h)) {
    const auto memory = ReadIOSResizeMemory();
    if (memory.available)
      g_ios_resize_settling.Commit(w, h, memory.frontbuffer_size_submission, geometry.version);
  }
  LogIOSResizePhase(resize_attempt, "commit", "publish_guest_targets");
#endif
#if defined(_WIN32)
  const auto d3d12_commit_start = std::chrono::steady_clock::now();
#endif
  std::array<uint32_t, 9> old{};
  for (size_t i = 0; i < fields.size(); ++i) old[i] = read(fields[i]);
  const auto put = [&](uint32_t offset, uint32_t value) { StoreGuestBe32(base + renderer + offset, value); };
  for (size_t i = 0; i < fields.size(); ++i) put(fields[i], fresh[i]);
  put(64, w); put(68, h); put(468, w); put(472, h); put(572, w); put(576, h);
  put(840, resources.tile_layout[0]); put(844, resources.tile_layout[1]);
  // The full-resolution path tiles two rectangles across the same frame.
  if (tiled) {
    put(848, 2);
    for (uint32_t i = 0; i < 2; ++i) {
      put(852 + i * 16, vertical ? 0 : i * tile_w);
      put(856 + i * 16, vertical ? i * tile_h : 0);
      put(860 + i * 16, vertical || i == 1 ? w : tile_w);
      put(864 + i * 16, !vertical || i == 1 ? h : tile_h);
    }
  }
  SetBootRenderFrame(w, h);
  {
    const auto crop = compact ? DisplayMode{int(w), int(h)} : PortraitCropSize({int(w), int(h)});
    SetBootPortraitFrame(crop.width, crop.height);
  }
  accept_geometry(w, h);
  publish_desktop();
  WriteGuestLayoutAspect(base);
  const uint32_t device = read(452);
#if defined(RB_BLITZ_IOS)
  LogIOSResizePhase(resize_attempt, "commit", "rebind_textures_and_targets");
#endif
  RebindProfileTextureUsers({old[4], old[5], old[6], old[7], old[8]},
      {fresh[4], fresh[5], fresh[6], fresh[7], fresh[8]}, {read(824), read(828), read(832)},
      [&](uint32_t stage) { return LoadGuestBe32(base + device + 12920 + stage * 4); },
      [&](uint32_t stage, uint32_t texture) {
        ctx.r3.u32 = device; ctx.r4.u32 = stage; ctx.r5.u32 = texture;
        ctx.r6.u64 = uint32_t{0x80000000} >> stage;
        sub_825087A8(ctx, base);
      },
      [&](uint32_t wrapper, uint32_t texture) {
        ctx.r3.u32 = wrapper; ctx.r4.u32 = texture;
        sub_823ED1D8(ctx, base);
      });
  // Xbox target bindings store raw surface pointers, without AddRef. Replace
  // those bindings and invalidate the material cache before releasing them.
  // Wrappers and sampler slots above must also stop referring to old textures:
  // a later native SetTexture writes through its previous raw resource pointer.
  ctx.r3.u32 = renderer;
  sub_823E9CE0(ctx, base);
#if defined(RB_BLITZ_IOS)
  LogIOSResizePhase(resize_attempt, "commit", "release_previous_targets");
#endif
#if defined(RB_BLITZ_XBOX_UWP)
  g_xbox_resize_reclaim[game ? 1 : 0].tiers.clear();
  const size_t deferred_guest_releases =
      RetireXboxProfileResources(caller, base, device, profile_generation, &old);
#else
  ReleaseProfileResources(ctx, base, old);
#endif
  PublishPortraitTarget(ctx, base, source_plan.guest_size.width, w, compact);
  { std::lock_guard lock(g_profiles_mutex); g_profile_first_frame = false; }
  failed = {};
  acknowledge(true);
#if defined(RB_BLITZ_IOS)
  LogIOSResizePhase(resize_attempt, "committed");
  if (staged) {
    REXLOG_INFO("render: iOS resize prepared context={} tier={}p steps={} max_guest_prepare_ms={:.2f}",
                game ? "gameplay" : "interface", selected.integer, ProfileFramePreparation::kStepCount,
                g_ios_pending_resize->max_prepare_ms);
    g_ios_pending_resize.reset();
  }
  if (resize_attempt && selected.integer > 0)
    rb_blitz::diag::framerate_probe::CaptureIOSResizeSwaps(resize_attempt, selected.integer, game);
#elif defined(_WIN32)
  if (staged) {
    const double commit_ms = std::chrono::duration<double, std::milli>(
        std::chrono::steady_clock::now() - d3d12_commit_start).count();
    const auto& pending = *g_d3d12_pending_resize;
    REXLOG_INFO("render: D3D12 {} resize context={} tier={}p guest={}x{} boundary=frame_reset "
                "steps={} max_guest_prepare_ms={:.2f} guest_commit_ms={:.2f} prepare_us={} commit_us={}{}",
                !pending.tier ? "profile" : IsAdaptiveMobileMode(resize_mode) ? "adaptive" : "fixed",
                game ? "gameplay" : "interface", pending.tier.value_or(pixels.height), w, h,
                ProfileFramePreparation::kStepCount, pending.max_prepare_ms, commit_ms,
                pending.prepare_started_us, rex::diagnostics::compile_trace::Now(),
#if defined(RB_BLITZ_XBOX_UWP)
                adaptive ? " preflight=ready" : "");
#else
                "");
#endif
#if defined(RB_BLITZ_XBOX_UWP)
    if (xbox_interface_return) {
      std::lock_guard lock(g_profiles_mutex);
      auto& window = g_mobile_windows[0];
      window.started = {};
      window.controller.ClearCadence();
      window.settle_until = MobileClock::now() + std::chrono::milliseconds(250);
    }
#endif
    g_d3d12_pending_resize.reset();
  }
#endif
  caller.fpscr = ctx.fpscr;
#if defined(RB_BLITZ_XBOX_UWP)
  if (deferred_guest_releases)
    REXLOG_INFO("render: Xbox resize deferred {} guest resource releases behind the command cursor",
                deferred_guest_releases);
#endif
  REXLOG_INFO("render: {} profile {}x{} -> guest {}x{} at {}x{}", game ? "gameplay" : "interface",
              pixels.width, pixels.height, w, h, scale, compact ? " (portrait target)" : "");
}

#if defined(RB_BLITZ_IOS) || defined(_WIN32)
REX_EXTERN(__imp__sub_82207DA8);

REX_HOOK_RAW(sub_82207DA8) {
  const uint32_t renderer = ctx.r3.u32;
#if defined(RB_BLITZ_IOS)
  const bool update = IsAdaptiveMobileMode(g_requested_mobile_mode.load()) ||
      rb_blitz::settings::schema::CurrentReleaseUsesMobileWindowOrientation();
#else
  // Returning to a fixed profile is also a live resize.
  const bool update = g_d3d12_resize_enabled.load(std::memory_order_relaxed);
#endif
  if (base && renderer && update &&
      LoadGuestBe32(base + renderer + 452)) {
    // Xbox BeginFrame has already handed off the previous backbuffer. Its
    // first stores reset the lazy draw flag, before draw setup reads the sizes.
    // Make that same state visible to the native rebind routine during resize.
    base[renderer + 247] = 0;
#if defined(RB_BLITZ_IOS)
    g_ios_frame_reset_renderer = {g_ios_profile_generation.load(std::memory_order_relaxed), renderer};
#else
    g_d3d12_frame_reset_renderer = {g_d3d12_profile_generation.load(std::memory_order_relaxed), renderer};
    ++g_d3d12_frame_reset_sequence;
#endif
#if defined(RB_BLITZ_XBOX_UWP)
    RetireXboxProfileResources(ctx, base, LoadGuestBe32(base + renderer + 452),
                              g_d3d12_frame_reset_renderer.first);
#endif
    PPCContext resize = ctx;
    rb_blitz::settings::UpdateResolutionProfile(resize, base, renderer);
#if defined(_WIN32)
  } else {
    g_d3d12_frame_reset_renderer = {};
#endif
  }
  __imp__sub_82207DA8(ctx, base);
}
#endif

REX_HOOK_RAW(sub_82203260) {
  // This function can be called repeatedly inside a frame. Only its first call
  // starts tiling (+247 becomes true). BeginDrawing is already too late: an
  // earlier caller may have captured the old tile rectangles for that frame.
#if defined(RB_BLITZ_IOS)
  const bool updated_at_frame_reset = (IsAdaptiveMobileMode(g_requested_mobile_mode.load()) ||
      rb_blitz::settings::schema::CurrentReleaseUsesMobileWindowOrientation()) &&
      g_ios_frame_reset_renderer == std::pair{g_ios_profile_generation.load(std::memory_order_relaxed), ctx.r3.u32};
#elif defined(_WIN32)
  const bool updated_at_frame_reset = g_d3d12_frame_reset_renderer ==
      std::pair{g_d3d12_profile_generation.load(std::memory_order_relaxed), ctx.r3.u32};
#else
  constexpr bool updated_at_frame_reset = false;
#endif
  if (!updated_at_frame_reset && base && ctx.r3.u32 && base[ctx.r3.u32 + 247] == 0)
    rb_blitz::settings::UpdateResolutionProfile(ctx, base, ctx.r3.u32);
  __imp__sub_82203260(ctx, base);
}
