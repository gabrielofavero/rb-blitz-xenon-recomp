// SPDX-License-Identifier: GPL-2.0-only
#include "check.h"
#include "diag/ios_swap_cadence.h"
#include "settings/mobile_render_budget.h"
#include "settings/mobile_render_scale_policy.h"
#include "settings/mobile_song_observation.h"
#include "settings/render_profile_resources.h"

#include <limits>

namespace {

using namespace rb_blitz::settings;
using rb_blitz::test::BeginCase;

constexpr auto kQuality = MobileRenderScaleMode::kQuality;
constexpr auto kPerformance = MobileRenderScaleMode::kPerformance;
constexpr auto kPerformancePlus = MobileRenderScaleMode::kPerformancePlus;

void ModeTokens() {
  BeginCase("mobile mode tokens and resolution targets respect lower FPS limits");
  CHECK_EQ(ParseMobileRenderScaleMode(""), MobileRenderScaleMode::kInactive);
  CHECK_EQ(ParseMobileRenderScaleMode("manual"), MobileRenderScaleMode::kInactive);
  CHECK_EQ(ParseMobileRenderScaleMode("quality"), kQuality);
  CHECK_EQ(ParseMobileRenderScaleMode("performance"), kPerformance);
  CHECK_EQ(ParseMobileRenderScaleMode("performance_plus"), kPerformancePlus);
  CHECK_EQ(MobileModeFrameTarget(kQuality), 30);
  CHECK_EQ(MobileModeFrameTarget(kQuality, 60), 30);
  CHECK_EQ(MobileModeFrameTarget(kPerformance), 60);
  CHECK_EQ(MobileModeFrameTarget(kPerformance, 30), 30);
  CHECK_EQ(MobileModeFrameTarget(kPerformance, 120), 60);
  CHECK_FALSE(IsAdaptiveMobileMode(kPerformancePlus));
}

void AdaptiveCadence() {
  BeginCase("quality and performance try higher tiers only at their own cadence");
  MobileScaleController quality, performance;
  quality.Reset(kQuality, {720, 810, 900});
  performance.Reset(kPerformance, {720, 810, 900});
  for (int step = 0; step < 2; ++step) {
    CHECK_FALSE(quality.Observe(30, false));
    CHECK_FALSE(performance.Observe(30, false));
  }
  CHECK_EQ(quality.Observe(30, false).value_or(0), 810);
  CHECK_FALSE(quality.Observe(30, false));
  CHECK_FALSE(performance.Observe(30, false));
  quality.Acknowledge(810, true);
  for (int step = 0; step < 2; ++step) {
    CHECK_FALSE(quality.Observe(30, false));
    CHECK_FALSE(performance.Observe(60, false));
  }
  CHECK_EQ(quality.Observe(30, false).value_or(0), 900);
  CHECK_EQ(performance.Observe(60, false).value_or(0), 810);

  BeginCase("missed cadence lowers the active tier and a cooldown delays retrial");
  performance.Acknowledge(810, true);
  CHECK_FALSE(performance.Observe(55, false));
  CHECK_EQ(performance.Observe(55, false).value_or(0), 720);
  performance.Acknowledge(720, true);
  for (int step = 0; step < 10; ++step)
    CHECK_FALSE(performance.Observe(60, false));
  CHECK_EQ(performance.Observe(60, false).value_or(0), 810);

  BeginCase("Quality tolerates one missed frame and downshifts below 30 FPS");
  quality.Reset(kQuality, {720, 810, 900});
  constexpr double seconds = 1.5;
  for (int step = 0; step < 2; ++step)
    CHECK_FALSE(quality.Observe(44 / seconds, false, 1 / seconds, 60));
  CHECK_EQ(quality.Observe(44 / seconds, false, 1 / seconds, 60).value_or(0), 810);
  quality.Acknowledge(810, true);
  CHECK_FALSE(quality.Observe(43 / seconds, false, 1 / seconds, 60));
  CHECK_EQ(quality.Observe(43 / seconds, false, 1 / seconds, 60).value_or(0), 720);

  BeginCase("Performance can raise its tier when it meets a user-selected 30 FPS limit");
  performance.Reset(kPerformance, {720, 810, 900});
  for (int step = 0; step < 2; ++step)
    CHECK_FALSE(performance.Observe(30, false, 0, 30));
  CHECK_EQ(performance.Observe(30, false, 0, 30).value_or(0), 810);

  BeginCase("a slightly short 60 FPS cadence can promote and a narrow deadband holds it");
  performance.Reset(kPerformance, {720, 810, 900});
  for (int step = 0; step < 2; ++step)
    CHECK_FALSE(performance.Observe(59, false, 1 / seconds));
  CHECK_EQ(performance.Observe(59, false, 1 / seconds).value_or(0), 810);
  performance.Acknowledge(810, true);
  for (int step = 0; step < 4; ++step) {
    CHECK_FALSE(performance.Observe(58.5, false, 1 / seconds));
    CHECK_EQ(performance.hold(), MobileScaleHold::kCadence);
  }
  CHECK_FALSE(performance.Observe(57, false, 1 / seconds));
  CHECK_EQ(performance.Observe(57, false, 1 / seconds).value_or(0), 720);

  BeginCase("severe sustained frame loss selects the floor in one resize");
  quality.Reset(kQuality, {720, 810, 900});
  for (const int tier : {810, 900}) {
    for (int step = 0; step < 2; ++step) CHECK_FALSE(quality.Observe(30, false));
    CHECK_EQ(quality.Observe(30, false).value_or(0), tier);
    quality.Acknowledge(tier, true);
  }
  CHECK_FALSE(quality.Observe(20, false));
  CHECK_EQ(quality.Observe(20, false).value_or(0), 720);
}

void AdaptiveSafety() {
  BeginCase("stability resets at route boundaries and refused tiers are not retried");
  MobileScaleController controller;
  controller.Reset(kQuality, {720, 810, 900});
  for (int step = 0; step < 2; ++step)
    CHECK_FALSE(controller.Observe(30, false));
  controller.ClearCadence();
  for (int step = 0; step < 2; ++step)
    CHECK_FALSE(controller.Observe(30, false));
  CHECK_EQ(controller.Observe(30, false).value_or(0), 810);
  controller.Defer();
  for (int step = 0; step < 2; ++step)
    CHECK_FALSE(controller.Observe(30, false));
  CHECK_EQ(controller.Observe(30, false).value_or(0), 810);
  controller.Acknowledge(810, false);
  for (int step = 0; step < 20; ++step)
    CHECK_FALSE(controller.Observe(30, false));

  BeginCase("pressure steps down immediately and a fixed 720p mode never adapts");
  controller.Reset(kQuality, {720, 810, 900});
  for (int step = 0; step < 2; ++step)
    CHECK_FALSE(controller.Observe(30, false));
  CHECK_EQ(controller.Observe(30, false).value_or(0), 810);
  controller.Acknowledge(810, true);
  CHECK_EQ(controller.Observe(30, true).value_or(0), 720);
  controller.Acknowledge(720, true);
  CHECK_FALSE(controller.Observe(1, true));
  controller.Reset(kPerformancePlus, {720, 810, 900});
  for (int step = 0; step < 20; ++step)
    CHECK_FALSE(controller.Observe(120, false));
}

void DesktopCadence() {
  constexpr double fps_per_frame = 1.0 / 1.5;
  MobileScaleController controller;

  BeginCase("Quality and Performance hold desktop interface resolution at 30 FPS and above");
  for (const auto mode : {kQuality, kPerformance}) {
    controller.Reset(DesktopContextScaleMode(mode, false), {720, 810, 900, 990, 1080}, 1080);
    for (const double fps : {45., 45., 30., 30.})
      CHECK_FALSE(controller.Observe(fps, false, fps_per_frame, 60, true, true, true));
    CHECK_EQ(controller.tier(), 1080);
    CHECK_FALSE(controller.Observe(27, false, fps_per_frame, 60, true, true, true));
    CHECK_EQ(controller.Observe(27, false, fps_per_frame, 60, true, true, true).value_or(0), 990);
  }

  BeginCase("desktop Performance+ fixes the interface at 720p and Performance can raise it again");
  controller.Reset(DesktopContextScaleMode(kPerformance, false), {720, 810, 900}, 900);
  controller.SetMode(DesktopContextScaleMode(kPerformancePlus, false));
  CHECK_EQ(controller.EnforceFixedTier().value_or(0), 720);
  controller.Acknowledge(720, true);
  CHECK_FALSE(controller.EnforceFixedTier());
  CHECK_FALSE(controller.Observe(60, false, fps_per_frame, 60, true, true, true));
  controller.SetMode(DesktopContextScaleMode(kPerformance, false));
  for (int i = 0; i < 2; ++i)
    CHECK_FALSE(controller.Observe(45, false, fps_per_frame, 60, true, true, true));
  CHECK_EQ(controller.Observe(45, false, fps_per_frame, 60, true, true, true).value_or(0), 810);

  BeginCase("desktop Performance and Performance+ gameplay adapt toward 60 FPS");
  for (const auto mode : {kPerformance, kPerformancePlus}) {
    controller.Reset(DesktopContextScaleMode(mode, true), {720, 810, 900, 990, 1080}, 1080);
    CHECK_FALSE(controller.EnforceFixedTier());
    CHECK_FALSE(controller.Observe(45, false, fps_per_frame, 60, true, true, true));
    CHECK_EQ(controller.Observe(45, false, fps_per_frame, 60, true, true, true).value_or(0), 900);
  }
}

void LiveModeChanges() {
  BeginCase("switching adaptive modes keeps the applied tier and starts a fresh cadence sample");
  MobileScaleController controller;
  controller.Reset(kPerformance, {720, 810, 900, 990});
  CHECK_FALSE(controller.Observe(60, false));
  CHECK_FALSE(controller.Observe(60, false));
  CHECK_EQ(controller.Observe(60, false).value_or(0), 810);
  controller.Acknowledge(810, true);
  CHECK_FALSE(controller.Observe(60, false));
  CHECK_FALSE(controller.Observe(60, false));
  controller.SetMode(kQuality);
  CHECK_FALSE(controller.Observe(60, false));
  CHECK_FALSE(controller.Observe(60, false));
  CHECK_EQ(controller.Observe(60, false).value_or(0), 900);
  controller.Acknowledge(900, true);

  BeginCase("thermal limits hold the current tier at target FPS and let slow frames lower it");
  for (int step = 0; step < 3; ++step) {
    CHECK_FALSE(controller.Observe(60, false, 0, 60, false));
    CHECK_EQ(controller.hold(), MobileScaleHold::kThermal);
  }
  CHECK_FALSE(controller.Observe(60, false, 0, 60));
  CHECK_FALSE(controller.Observe(60, false, 0, 60));
  CHECK_EQ(controller.Observe(60, false, 0, 60).value_or(0), 990);
  controller.Defer();
  CHECK_FALSE(controller.Observe(25, false, 0, 60, false));
  CHECK_EQ(controller.Observe(25, false, 0, 60, false).value_or(0), 810);
  controller.Acknowledge(810, true);

  BeginCase("Performance+ installs its 720p tier only when the renderer accepts it");
  controller.SetMode(kPerformancePlus);
  CHECK_EQ(controller.EnforceFixedTier().value_or(0), 720);
  CHECK_FALSE(controller.EnforceFixedTier());
  controller.Acknowledge(720, false);
  CHECK_EQ(controller.EnforceFixedTier().value_or(0), 720);
  controller.Acknowledge(720, true);
  CHECK_FALSE(controller.EnforceFixedTier());
  controller.SetMode(kQuality);
  CHECK_FALSE(controller.Observe(60, false));
  CHECK_FALSE(controller.Observe(60, false));
  CHECK_EQ(controller.Observe(60, false).value_or(0), 810);
}

void IOSResumeAdaptiveMode() {
  BeginCase("iOS retries a refused promotion after Performance+ with fresh cadence in both contexts");
  for (const auto mode : {kQuality, kPerformance}) {
    const int fps = MobileModeFrameTarget(mode);
    for (const auto drawable : {DisplayMode{2622, 1206}, DisplayMode{1206, 2622}}) {
      MobileScaleController controller;
      controller.Reset(mode, IOSWindowAdaptiveTiers(drawable, 2, 1206, 720));
      for (int i = 0; i < 2; ++i) CHECK_FALSE(controller.Observe(fps, false));
      CHECK_EQ(controller.Observe(fps, false).value_or(0), 810);
      controller.Acknowledge(810, false);
      controller.SetIOSMode(kPerformancePlus);
      CHECK_FALSE(controller.Observe(fps, false));
      controller.SetIOSMode(mode);
      for (int i = 0; i < 2; ++i) CHECK_FALSE(controller.Observe(fps, false));
      CHECK_EQ(controller.Observe(fps, false).value_or(0), 810);
      controller.Acknowledge(810, true);
      CHECK_EQ(controller.tier(), 810);
    }
  }
}

void XboxLiveModeChanges() {
  BeginCase("Xbox Performance+ recovery keeps live access to fixed presets");
  const auto policy = XboxAdaptiveRenderPolicy(XboxModel::kSeriesX, {3840, 2160}, 5120);
  const auto admitted = XboxMobileModeCeiling(policy);
  const auto ceiling = XboxRecoveryModeCeiling(admitted, 1, true);
  CHECK_EQ(ceiling.interface_tier, 2160);
  CHECK_EQ(ceiling.gameplay_tier, 2160);
  CHECK_EQ(ceiling.capacity, 3);
  CHECK_EQ(XboxRenderModeTier(policy, kQuality), 2160);
  CHECK_EQ(XboxRenderModeTier(policy, kPerformance), 1440);
  CHECK_EQ(ceiling.xbox_performance_tier, 1440);

  const auto startup = XboxRenderModeTier(policy, kPerformancePlus);
  const auto pixels = DeviceRenderScalePixels(kXboxRenderScaleBasis, false, startup);
  const auto frame = ProfileGuestFrame(pixels, ceiling.capacity);
  CHECK_TRUE(frame.supported);
  CHECK_EQ(frame.guest_size.height * frame.draw_scale, 720);
  MobileScaleController controller;
  controller.Reset(kPerformancePlus, MobileModeTiers(kXboxRenderScaleBasis, false, ceiling.interface_tier), startup);
  CHECK_EQ(controller.tier(), 720);
  CHECK_FALSE(controller.EnforceFixedTier());
  for (const auto mode : {kQuality, kPerformance}) {
    controller.SetMode(mode);
    const int target = XboxRenderModeTier(policy, mode);
    CHECK_EQ(controller.RequestFixedTier(target).value_or(0), target);
    controller.Acknowledge(target, true);
    CHECK_FALSE(controller.RequestFixedTier(target));
    controller.SetMode(kPerformancePlus);
    CHECK_EQ(controller.EnforceFixedTier().value_or(0), 720);
    controller.Acknowledge(720, true);
    CHECK_EQ(controller.tier(), 720);
  }

  const auto low_budget = XboxAdaptiveRenderPolicy(XboxModel::kSeriesS, {3840, 2160}, 2048);
  const auto limited = XboxRecoveryModeCeiling(XboxMobileModeCeiling(low_budget), 1, true);
  CHECK_EQ(limited.interface_tier, 720);
  CHECK_EQ(limited.capacity, 1);
  const auto forced_safe = XboxRecoveryModeCeiling(admitted, 1, false);
  CHECK_EQ(forced_safe.interface_tier, 720);
  CHECK_EQ(forced_safe.gameplay_tier, 720);
  CHECK_EQ(forced_safe.capacity, 1);
}

void XboxD3D12LiveResizeBudget() {
  BeginCase("Xbox live admission charges the replacement against sampled shared headroom");
  constexpr auto mib = mobile_render_budget::kMiB;
  const MobileRenderBudget gameplay_budget{803 * mib, 803 * mib};
  const auto gameplay = AssessXboxD3D12Resize({2721, 1530}, false, 3, gameplay_budget);
  CHECK_FALSE(gameplay.high);
  CHECK_TRUE(gameplay.app_peak_bytes > 550 * mib);
  CHECK_TRUE(gameplay.app_peak_bytes < 603 * mib);
  CHECK_EQ(AssessXboxD3D12Resize({2721, 1530}, true, 3, gameplay_budget).reason,
           MobileRenderRiskReason::kAppHeadroom);
  CHECK_EQ(AssessXboxD3D12Resize({2721, 1530}, false, 3, {}).reason,
           MobileRenderRiskReason::kMemoryUnavailable);

  const MobileRenderBudget interface_budget{1633 * mib, 1633 * mib};
  CHECK_FALSE(AssessXboxD3D12Resize({3840, 2160}, false, 3, interface_budget).high);
  CHECK_FALSE(AssessXboxD3D12Resize({3840, 2160}, true, 3, interface_budget).high);
  CHECK_EQ(AssessXboxD3D12Resize({3840, 2160}, false, 3, gameplay_budget).reason,
           MobileRenderRiskReason::kAppHeadroom);
  CHECK_EQ(AssessXboxD3D12Resize({3840, 2160}, false, 2, interface_budget).reason,
           MobileRenderRiskReason::kInvalidTarget);
  CHECK_EQ(AssessXboxD3D12Resize({1280, 720}, false, 1, gameplay_budget).scaled_resolve_peak_bytes, 0);
}

void ThermalReduction() {
  BeginCase("thermal relief lowers an adaptive tier even while it meets its FPS target");
  MobileScaleController controller;
  controller.Reset(kQuality, {720, 810, 900});
  CHECK_FALSE(controller.ReduceForThermalPressure());
  for (const int tier : {810, 900}) {
    CHECK_FALSE(controller.Observe(60, false));
    CHECK_FALSE(controller.Observe(60, false));
    CHECK_EQ(controller.Observe(60, false).value_or(0), tier);
    controller.Acknowledge(tier, true);
  }
  CHECK_FALSE(controller.Observe(60, false, 0, 60, false));
  CHECK_EQ(controller.ReduceForThermalPressure().value_or(0), 810);
  CHECK_FALSE(controller.ReduceForThermalPressure());
  CHECK_EQ(controller.TryLowerTierAfterDeferral().value_or(0), 720);
  CHECK_FALSE(controller.TryLowerTierAfterDeferral());
  controller.Acknowledge(720, true);
  CHECK_FALSE(controller.ReduceForThermalPressure());
  CHECK_FALSE(controller.Observe(60, false));
  CHECK_FALSE(controller.TryLowerTierAfterDeferral());

  controller.Reset(kQuality, {720, 810});
  CHECK_FALSE(controller.Observe(60, false));
  CHECK_FALSE(controller.Observe(60, false));
  CHECK_EQ(controller.Observe(60, false).value_or(0), 810);
  CHECK_FALSE(controller.TryLowerTierAfterDeferral());
  controller.Acknowledge(810, true);
  controller.SetMode(kPerformancePlus);
  CHECK_FALSE(controller.ReduceForThermalPressure());
  CHECK_EQ(controller.EnforceFixedTier().value_or(0), 720);
}

void IOSInterfaceReturn() {
  BeginCase("iOS enters results at the outgoing gameplay tier and recovers through cadence");
  constexpr DisplayMode display{1206, 2622};
  constexpr int scale = 3;
  auto interface_tiers = MobileModeTiers(display, true, 1710);
  MobileScaleController controller;
  controller.Reset(kQuality, interface_tiers, 1620);
  CHECK_EQ(controller.LimitForContextEntry(
      IOSInterfaceEntryCeiling(display, scale, 1620, 720, {330, 720})), 720);
  for (int step = 0; step < 4; ++step)
    CHECK_FALSE(controller.Observe(60, false, 0, 60, false));
  CHECK_FALSE(controller.Observe(60, false));
  CHECK_FALSE(controller.Observe(60, false));
  CHECK_EQ(controller.Observe(60, false).value_or(0), 810);

  BeginCase("iOS interface entry preserves a lower tier and uses the floor for a wider layout");
  CHECK_EQ(IOSInterfaceEntryCeiling(display, scale, 810, 900, {414, 900}), 810);
  controller.Reset(kQuality, interface_tiers, 1620);
  CHECK_EQ(controller.LimitForContextEntry(
      IOSInterfaceEntryCeiling(display, scale, 1620, 900, {372, 810})), 810);
  CHECK_EQ(IOSInterfaceEntryCeiling({2622, 1206}, scale, 1620, 900, {414, 900}), 720);

  BeginCase("iOS interface entry rounds down to a supported tier and skips a refused tier");
  controller.Reset(kQuality, interface_tiers, 1620);
  CHECK_EQ(controller.ReduceForThermalPressure().value_or(0), 1530);
  controller.Acknowledge(1530, false);
  CHECK_EQ(controller.LimitForContextEntry(1550), 1440);
}

void SongPauseAndCompletion() {
  BeginCase("native load, gameplay, pause and resume retain one attempt until results");
  using Route = MobileSongRoute;
  MobileSongObservationLifecycle song;
  CHECK_FALSE(song.Observe(0, Route::kGameplay).sample_active);
  CHECK_EQ(song.Observe(0, Route::kResults).completed_attempt, 0);

  auto state = song.Observe(1, Route::kUnknown);
  CHECK_EQ(state.attempt_id, 1);
  CHECK_FALSE(state.sample_active);
  state = song.Observe(1, Route::kGameplay);
  CHECK_EQ(state.attempt_id, 1);
  CHECK_TRUE(state.sample_active);
  state = song.Observe(1, Route::kPause);
  CHECK_EQ(state.attempt_id, 1);
  CHECK_FALSE(state.sample_active);
  state = song.Observe(1, Route::kUnknown);
  CHECK_EQ(state.attempt_id, 1);
  CHECK_FALSE(state.sample_active);
  state = song.Observe(1, Route::kGameplay);
  CHECK_EQ(state.attempt_id, 1);
  CHECK_TRUE(state.sample_active);
  CHECK_FALSE(song.Observe(1, Route::kUnknown).sample_active);
  state = song.Observe(1, Route::kResults);
  CHECK_EQ(state.completed_attempt, 1);
  CHECK_EQ(state.attempt_id, 0);
  CHECK_EQ(state.abandoned_attempt, 0);
  CHECK_FALSE(state.sample_active);
  CHECK_EQ(song.Observe(1, Route::kResults).completed_attempt, 0);
  CHECK_EQ(song.Observe(1, Route::kSelection).abandoned_attempt, 0);
}

void SongQuitAndFailedLoad() {
  BeginCase("quit and failed loads retire without completion evidence");
  using Route = MobileSongRoute;
  MobileSongObservationLifecycle song;
  CHECK_TRUE(song.Observe(10, Route::kGameplay).sample_active);
  CHECK_FALSE(song.Observe(10, Route::kPause).sample_active);
  auto state = song.Observe(10, Route::kSelection);
  CHECK_EQ(state.abandoned_attempt, 10);
  CHECK_EQ(state.completed_attempt, 0);
  CHECK_FALSE(song.Observe(10, Route::kGameplay).sample_active);
  CHECK_EQ(song.Observe(10, Route::kResults).completed_attempt, 0);

  CHECK_EQ(song.Observe(11, Route::kUnknown).attempt_id, 11);
  state = song.Observe(11, Route::kAbandoned);
  CHECK_EQ(state.abandoned_attempt, 11);
  CHECK_EQ(state.completed_attempt, 0);
  CHECK_FALSE(song.Observe(11, Route::kGameplay).sample_active);

  CHECK_EQ(song.Observe(12, Route::kUnknown).attempt_id, 12);
  state = song.Observe(12, Route::kResults);
  CHECK_EQ(state.abandoned_attempt, 12);
  CHECK_EQ(state.completed_attempt, 0);
}

void SongRestartAndReplay() {
  BeginCase("fresh load generations distinguish restart and replay from a completed run");
  using Route = MobileSongRoute;
  MobileSongObservationLifecycle song;
  CHECK_TRUE(song.Observe(20, Route::kGameplay).sample_active);
  CHECK_FALSE(song.Observe(20, Route::kPause).sample_active);
  auto state = song.Observe(21, Route::kUnknown);
  CHECK_EQ(state.attempt_id, 21);
  CHECK_EQ(state.abandoned_attempt, 20);
  CHECK_EQ(state.completed_attempt, 0);
  CHECK_FALSE(song.Observe(20, Route::kGameplay).sample_active);
  CHECK_EQ(song.Observe(20, Route::kResults).completed_attempt, 0);
  CHECK_EQ(song.Observe(21, Route::kGameplay).attempt_id, 21);
  CHECK_EQ(song.Observe(21, Route::kResults).completed_attempt, 21);

  state = song.Observe(22, Route::kResults);
  CHECK_EQ(state.attempt_id, 22);
  CHECK_EQ(state.completed_attempt, 0);
  CHECK_EQ(state.abandoned_attempt, 0);
  CHECK_EQ(song.Observe(22, Route::kUnknown).attempt_id, 22);
  CHECK_TRUE(song.Observe(22, Route::kGameplay).sample_active);
  CHECK_EQ(song.Observe(22, Route::kResults).completed_attempt, 22);
}

void SongForegroundInvalidation() {
  BeginCase("foreground return invalidates the current load and its late route updates");
  using Route = MobileSongRoute;
  MobileSongObservationLifecycle song;
  CHECK_TRUE(song.Observe(30, Route::kGameplay).sample_active);
  CHECK_EQ(song.Invalidate(31), 30);
  CHECK_EQ(song.Invalidate(30), 0);
  CHECK_FALSE(song.Observe(30, Route::kGameplay).sample_active);
  CHECK_FALSE(song.Observe(31, Route::kGameplay).sample_active);
  CHECK_EQ(song.Observe(31, Route::kResults).completed_attempt, 0);
  CHECK_EQ(song.Observe(32, Route::kGameplay).attempt_id, 32);
  CHECK_EQ(song.Observe(32, Route::kResults).completed_attempt, 32);
}

constexpr uint64_t kMiB = 1024 * 1024;
constexpr MobileRenderBudget kRenderBudget{4096 * kMiB, 4096 * kMiB, 30'000'000'000, false};

void AndroidUploadSnapshotBudget() {
  BeginCase("Android upload snapshots fit the uncommitted mobile memory margin");
  CHECK_EQ(AndroidUploadSnapshotBudgetMiB({}), 0);
  CHECK_EQ(AndroidUploadSnapshotBudgetMiB({263 * kMiB}), 0);
  CHECK_EQ(AndroidUploadSnapshotBudgetMiB({264 * kMiB}), 32);
  CHECK_EQ(AndroidUploadSnapshotBudgetMiB({2585 * kMiB}), 32);
  CHECK_EQ(AndroidUploadSnapshotBudgetMiB(kRenderBudget), 32);
}

void MobileModeCapacity() {
  BeginCase("mobile mode startup reserves enough scope for the live tiers");
  const DisplayMode small = MobileModeDisplayBasis({960, 540});
  CHECK_EQ(small.width, 1280);
  CHECK_EQ(small.height, 720);
  const auto constrained = PlanMobileModeCeiling(small, false, false, false, kRenderBudget, true);
  CHECK_EQ(constrained.interface_tier, 720);
  CHECK_EQ(constrained.gameplay_tier, 720);
  CHECK_EQ(constrained.capacity, 1);

  const DisplayMode phone{2622, 1206};
  const auto adaptive = PlanMobileModeCeiling(phone, false, true, false, kRenderBudget, true);
  CHECK_TRUE(adaptive.interface_tier > 720);
  CHECK_TRUE(adaptive.gameplay_tier > 720);
  const auto extents = PlanMobileRenderExtents(phone, false, true, adaptive.interface_tier,
                                               adaptive.gameplay_tier, adaptive.capacity);
  CHECK_EQ(extents.capacity, adaptive.capacity);
  CHECK_FALSE(AssessMobileRenderRisk(extents.interface_pixels, extents.gameplay_pixels, false,
                                    extents.capacity, kRenderBudget).high);
  CHECK_EQ(MobileModeTiers(phone, true, adaptive.gameplay_tier).front(), 720);
  CHECK_EQ(MobileModeTiers(phone, true, adaptive.gameplay_tier).back(), adaptive.gameplay_tier);
  const auto unknown = PlanMobileModeCeiling(phone, false, true, false, {}, true);
  CHECK_EQ(unknown.interface_tier, 720);
  CHECK_EQ(unknown.gameplay_tier, 720);

  BeginCase("temporary iPhone thermal and memory pressure preserves the boot capacity");
  const MobileRenderBudget cool{4096 * kMiB, 4096 * kMiB, 0, false, 8192 * kMiB, 1024 * kMiB};
  auto warm = cool;
  warm.app_headroom_bytes = 400 * kMiB;
  warm.gpu_headroom_bytes = 200 * kMiB;
  warm.thermal_limited = true;
  CHECK_EQ(PlanMobileModeCeiling(phone, true, true, false, warm, true).capacity, 1);
  const auto cool_ceiling = PlanMobileModeCeiling(phone, true, true, false,
                                                 IOSMobileCapacityBudget(cool), true);
  const auto warm_ceiling = PlanMobileModeCeiling(phone, true, true, false,
                                                 IOSMobileCapacityBudget(warm), true);
  CHECK_EQ(warm_ceiling.capacity, cool_ceiling.capacity);
  CHECK_EQ(warm_ceiling.interface_tier, cool_ceiling.interface_tier);
  CHECK_EQ(warm_ceiling.gameplay_tier, cool_ceiling.gameplay_tier);
  CHECK_TRUE(warm_ceiling.interface_tier >= 1440);
  const auto proposal = PlanMobileRenderExtents(phone, true, true, 810, 720, warm_ceiling.capacity);
  CHECK_TRUE(AssessMobileRenderRisk(proposal.interface_pixels, proposal.gameplay_pixels, false,
                                   proposal.capacity, warm).high);
}

void IOSWindowTiers() {
  constexpr DisplayMode portrait{1206, 2622};
  constexpr DisplayMode landscape{2622, 1206};
  constexpr int capacity = 2;
  constexpr int startup_ceiling = 1206;
  BeginCase("iOS derives adaptive portrait tiers from the oriented allocation envelope");
  const auto tiers = IOSWindowAdaptiveTiers(portrait, capacity, startup_ceiling, startup_ceiling);
  CHECK_EQ(tiers.back(), 2622);
  for (int tier : tiers)
    CHECK_TRUE(PlanMobileWindowFrame(portrait, tier, capacity, true).target.supported);
  MobileScaleController controller;
  controller.Reset(kPerformance, tiers, startup_ceiling);
  CHECK_EQ(controller.ceiling(), 2622);
  CHECK_FALSE(controller.Observe(90, false));
  CHECK_FALSE(controller.Observe(90, false));
  CHECK_EQ(controller.Observe(90, false).value_or(0), 1260);
  const auto next = PlanMobileWindowFrame(portrait, 1260, capacity).target;
  CHECK_EQ(next.guest_size.width * next.draw_scale, 580);
  CHECK_EQ(next.guest_size.height * next.draw_scale, 1260);

  BeginCase("iOS rotation preserves a supported running tier and respects the landscape endpoint");
  const auto rotated = IOSWindowAdaptiveTiers(landscape, capacity, startup_ceiling, 1440);
  CHECK_EQ(rotated.back(), 1206);
  controller.Reset(kPerformance, rotated, rotated.back());
  for (int step = 0; step < 3; ++step) CHECK_FALSE(controller.Observe(90, false));
  CHECK_EQ(controller.hold(), MobileScaleHold::kCeiling);
  controller.SetMode(kPerformancePlus);
  CHECK_EQ(controller.EnforceFixedTier().value_or(0), 720);
  CHECK_EQ(IOSWindowAdaptiveTiers(landscape, capacity, 1080, 900).back(), 1080);
  CHECK_EQ(IOSWindowAdaptiveTiers(portrait, 4, startup_ceiling, 900).back(), 2622);

  BeginCase("iOS carries native density to an upright target at the same multiplier");
  const int preferred = IOSWindowRotationTier(kPerformance, landscape, portrait, startup_ceiling, capacity);
  CHECK_EQ(preferred, 2622);
  CHECK_EQ(IOSWindowRotationTier(kPerformance, portrait, landscape, preferred, capacity), startup_ceiling);
  const auto upright = PlanMobileWindowFrame(portrait, preferred, capacity, true).target;
  CHECK_TRUE(upright.supported);
  CHECK_EQ(upright.guest_size.width, 603);
  CHECK_EQ(upright.guest_size.height, 1311);
  CHECK_EQ(upright.draw_scale, capacity);
  CHECK_TRUE(GuestColorDepthPairFitsEdram(603, 1311, false));
  CHECK_FALSE(GuestColorDepthPairFitsEdram(603, 1311, true));
  CHECK_TRUE(GuestColorDepthPairFitsEdram(ProfileTileExtent(603), 1311, true));
  CHECK_TRUE(GuestColorDepthPairFitsEdram(603, ProfileTileExtent(1311), true));
  CHECK_TRUE(IOSWindowFrameFitsEdram(upright.guest_size, true, false));
  CHECK_TRUE(IOSWindowFrameFitsEdram(upright.guest_size, true, true));
  CHECK_FALSE(IOSWindowFrameFitsEdram(upright.guest_size, false, false));
  CHECK_EQ(mobile_render_budget::AlignedPixelCount(portrait, capacity, true),
           mobile_render_budget::AlignedPixelCount(landscape, capacity));
  CHECK_FALSE(PlanMobileWindowFrame(portrait, 2622, capacity).target.supported);

  BeginCase("iOS falls back to the adjacent trial when the density-matched resize cannot be admitted");
  controller.Reset(kPerformance, tiers, startup_ceiling);
  CHECK_FALSE(controller.Observe(90, false));
  CHECK_FALSE(controller.Observe(90, false));
  CHECK_EQ(controller.Observe(90, false).value_or(0), 1260);
  CHECK_EQ(controller.PreferPendingPromotion(preferred), 2622);
  CHECK_EQ(controller.RetryAdjacentPromotion().value_or(0), 1260);
  controller.Acknowledge(1260, true);
  CHECK_EQ(controller.tier(), 1260);

  BeginCase("iOS carries a subnative adaptive tier and retains the fixed mode's pixel height");
  const int intermediate = IOSWindowRotationTier(kQuality, landscape, portrait, 1080, capacity);
  CHECK_EQ(intermediate, 2348);
  const auto intermediate_tiers = IOSWindowAdaptiveTiers(portrait, capacity, 1080, 1080, intermediate);
  CHECK_TRUE(std::binary_search(intermediate_tiers.begin(), intermediate_tiers.end(), intermediate));
  const auto wide = PlanMobileWindowFrame(landscape, 1080, capacity, true).target;
  const auto tall = PlanMobileWindowFrame(portrait, intermediate, capacity, true).target;
  CHECK_EQ(tall.guest_size.width, wide.guest_size.height);
  CHECK_EQ(tall.guest_size.height, wide.guest_size.width);
  CHECK_EQ(IOSWindowRotationTier(kPerformancePlus, landscape, portrait, 720, capacity), 720);
  CHECK_EQ(IOSWindowRotationTier(kQuality, {}, portrait, 1080, capacity), 1080);
  CHECK_EQ(IOSWindowRotationTier(kQuality, landscape, landscape, 1080, capacity), 1080);
  const int capacity_bound = IOSWindowRotationTier(kQuality, landscape, portrait, 1206, 1);
  CHECK_TRUE(capacity_bound < 2622);
  CHECK_TRUE(PlanMobileWindowFrame(portrait, capacity_bound, 1, true).target.supported);

  BeginCase("Performance estimates a meaningful portrait tier after sustained cadence changes");
  controller.Reset(kPerformance, tiers, 2622);
  CHECK_FALSE(controller.Observe(49.4, false, 0, 0, true, true, true));
  CHECK_EQ(controller.Observe(49.4, false, 0, 0, true, true, true).value_or(0), 2340);
  controller.Acknowledge(2340, true, true);
  for (int sample = 0; sample < 4; ++sample)
    CHECK_FALSE(controller.Observe(80., false, 0, 0, true, true, true));
  CHECK_EQ(controller.Observe(80., false, 0, 0, true, true, true).value_or(0), 2622);

  BeginCase("iOS uses the existing emergency floor for reported memory pressure");
  controller.Reset(kPerformance, tiers, 2622);
  CHECK_EQ(controller.Observe(49.4, true, 0, 0, true, true, true).value_or(0), 720);
}

void IOSStartupTier() {
  BeginCase("iOS adaptive startup picks a higher admitted tier before the first frame");
  constexpr DisplayMode phone{2622, 1206};
  constexpr MobileRenderBudget live{3357 * kMiB, 5461 * kMiB, 0, false, 7644 * kMiB};
  constexpr MobileModeCeiling ceiling{1710, 1800, 3};
  const int tier = IOSStartupInterfaceTier(phone, true, true, false, ceiling, live, true);
  CHECK_EQ(tier, 1440);
  CHECK_EQ(IOSStartupInterfaceTier(phone, true, true, false, ceiling, live, false), 720);
  CHECK_EQ(IOSStartupInterfaceTier(phone, true, true, false, ceiling, {}, true), 720);
  auto hot = live;
  hot.thermal_limited = true;
  CHECK_EQ(IOSStartupInterfaceTier(phone, true, true, false, ceiling, hot, true), tier);
  hot.thermal_critical = true;
  CHECK_EQ(IOSStartupInterfaceTier(phone, true, true, false, ceiling, hot, true), 720);
  CHECK_EQ(IOSStartupInterfaceTier(phone, true, true, false, {720, 720, 1}, live, true), 720);

  BeginCase("iOS gameplay starts from an admitted adaptive tier for the selected mode");
  const auto gameplay = [&](MobileRenderScaleMode mode, MobileRenderBudget budget,
                            MobileModeCeiling limits = {1710, 1800, 3}) {
    return IOSStartupGameplayTier(phone, true, true, false, limits, budget, tier, mode);
  };
  CHECK_EQ(gameplay(kQuality, live), 1170);
  CHECK_EQ(gameplay(kPerformance, live), 810);
  CHECK_EQ(gameplay(kPerformancePlus, live), 720);
  CHECK_EQ(gameplay(kQuality, {}), 720);
  CHECK_EQ(gameplay(kQuality, live, {1440, 990, 3}), 990);
  CHECK_EQ(gameplay(kQuality, live, {1440, 720, 3}), 720);
  MobileScaleController gameplay_controller;
  gameplay_controller.Reset(kQuality, MobileModeTiers(phone, true, ceiling.gameplay_tier), gameplay(kQuality, live));
  CHECK_FALSE(gameplay_controller.Observe(27, false));
  CHECK_EQ(gameplay_controller.Observe(27, false).value_or(0), 1080);

  BeginCase("the interface controller starts from the installed boot tier");
  MobileScaleController controller;
  controller.Reset(kQuality, MobileModeTiers(phone, true, ceiling.interface_tier), tier);
  CHECK_FALSE(controller.Observe(27, false));
  CHECK_EQ(controller.Observe(27, false).value_or(0), 1350);
  controller.Acknowledge(1350, true);
  controller.SetMode(kPerformancePlus);
  CHECK_EQ(controller.EnforceFixedTier().value_or(0), 720);
}

void IOSInitialDrawable() {
  BeginCase("iOS cold portrait launch installs the native boot density before adaptive sampling");
  constexpr DisplayMode landscape{2622, 1206};
  constexpr DisplayMode portrait{1206, 2622};
  constexpr MobileRenderBudget live{3363 * kMiB, 5461 * kMiB, 0, true, 7644 * kMiB};
  const auto ceiling = PlanMobileModeCeiling(landscape, false, false, false, IOSMobileCapacityBudget(live), true);
  CHECK_EQ(ceiling.capacity, 2);
  const int tier = IOSStartupInterfaceTier(landscape, false, false, false, ceiling, live, true);
  CHECK_EQ(tier, 1206);
  for (const auto mode : {kQuality, kPerformance}) {
    const auto wide = PlanIOSInitialWindowFrame(landscape, landscape, tier, ceiling.capacity, mode).target;
    const auto tall = PlanIOSInitialWindowFrame(landscape, portrait, tier, ceiling.capacity, mode).target;
    CHECK_TRUE(wide.supported);
    CHECK_TRUE(tall.supported);
    CHECK_EQ(wide.guest_size.width * wide.draw_scale, 2622);
    CHECK_EQ(wide.guest_size.height * wide.draw_scale, 1206);
    CHECK_EQ(tall.guest_size.width * tall.draw_scale, 1206);
    CHECK_EQ(tall.guest_size.height * tall.draw_scale, 2622);
    CHECK_EQ(tall.draw_scale, wide.draw_scale);
  }

  BeginCase("iOS cold portrait launch maps subnative tiers and retains fixed Performance Plus");
  const auto reduced = PlanIOSInitialWindowFrame(landscape, portrait, 1080, ceiling.capacity, kQuality).target;
  CHECK_TRUE(reduced.supported);
  CHECK_EQ(reduced.guest_size.width * reduced.draw_scale, 1080);
  CHECK_EQ(reduced.guest_size.height * reduced.draw_scale, 2348);
  const auto fixed = PlanIOSInitialWindowFrame(landscape, portrait, 720, ceiling.capacity, kPerformancePlus).target;
  CHECK_TRUE(fixed.supported);
  CHECK_EQ(fixed.guest_size.height * fixed.draw_scale, 720);
}

void ResizePreparation() {
  BeginCase("iOS and D3D12 prepare one operation per guest frame before committing");
  ProfileFramePreparation preparation;
  using Result = ProfileFramePreparation::Result;
  size_t steps = 0;
  const auto allocate = [&](size_t step) {
    CHECK_EQ(step, steps);
    ++steps;
    return true;
  };
  for (size_t swap = 0; swap < ProfileFramePreparation::kStepCount; ++swap) {
    CHECK_EQ(preparation.Advance(swap, allocate), Result::kWaiting);
    CHECK_EQ(preparation.Advance(swap, allocate), Result::kWaiting);
    CHECK_EQ(steps, swap + 1);
  }
  CHECK_EQ(preparation.Advance(ProfileFramePreparation::kStepCount, allocate), Result::kReady);
  CHECK_EQ(steps, ProfileFramePreparation::kStepCount);

  BeginCase("completed guest preparation can wait several frames for host output allocation");
  for (size_t swap = ProfileFramePreparation::kStepCount + 1;
       swap <= ProfileFramePreparation::kStepCount + 3; ++swap) {
    CHECK_EQ(preparation.Advance(swap, allocate), Result::kReady);
    CHECK_EQ(steps, ProfileFramePreparation::kStepCount);
  }

  BeginCase("a failed preparation operation reports failure before any commit");
  ProfileFramePreparation refused;
  CHECK_EQ(refused.Advance(100, [](size_t) { return false; }), Result::kFailed);

  BeginCase("Xbox retires guest resources after the ring consumes their reference");
  CHECK_FALSE(GuestRenderResourceInFlight(0, 10, 7));
  CHECK_FALSE(GuestRenderResourceInFlight(6, 10, 7));
  CHECK_FALSE(GuestRenderResourceInFlight(7, 10, 7));
  CHECK_TRUE(GuestRenderResourceInFlight(8, 10, 7));
  CHECK_TRUE(GuestRenderResourceInFlight(10, 10, 7));
  CHECK_FALSE(GuestRenderResourceInFlight(10, 10, 10));

  BeginCase("Xbox guest resource retirement handles a wrapped issue cursor");
  CHECK_FALSE(GuestRenderResourceInFlight(0xFFFFFFFDu, 3, 0xFFFFFFFEu));
  CHECK_TRUE(GuestRenderResourceInFlight(0xFFFFFFFFu, 3, 0xFFFFFFFEu));
  CHECK_TRUE(GuestRenderResourceInFlight(2, 3, 0xFFFFFFFEu));
  CHECK_FALSE(GuestRenderResourceInFlight(2, 3, 2));
}

void IOSPromotionCadence() {
  BeginCase("iOS requires steady guest swaps and actual paints to promote");
  CHECK_TRUE(IOSResizeCadenceAllowsPromotion(88, 17, 23, 59, 60, 1 / 1.5));
  CHECK_TRUE(IOSResizeCadenceAllowsPromotion(43, 34, 56, 30, 30, 1 / 1.5));
  CHECK_FALSE(IOSResizeCadenceAllowsPromotion(7, 17, 23, 60, 60, 1 / 1.5));
  CHECK_FALSE(IOSResizeCadenceAllowsPromotion(88, 26, 33, 60, 60, 1 / 1.5));
  CHECK_FALSE(IOSResizeCadenceAllowsPromotion(88, 17, 512, 60, 60, 1 / 1.5));
  CHECK_FALSE(IOSResizeCadenceAllowsPromotion(88, 17, 23, 42, 60, 1 / 1.5));

  MobileScaleController controller;
  controller.Reset(kPerformance, {720, 810, 900});
  CHECK_FALSE(controller.Observe(60, false));
  CHECK_FALSE(controller.Observe(60, false));
  CHECK_FALSE(controller.Observe(60, false, 0, 60, true, false));
  CHECK_FALSE(controller.Observe(60, false));
  CHECK_FALSE(controller.Observe(60, false));
  CHECK_EQ(controller.Observe(60, false).value_or(0), 810);

  BeginCase("a rare swap hitch survives percentile sampling and a reset starts a fresh window");
  rb_blitz::diag::framerate_probe::IOSSwapCadenceHistory history;
  history.Reset(500);
  for (uint64_t sequence = 501; sequence <= 540; ++sequence)
    history.Record(sequence, sequence == 520 ? 512'000 : 17'000);
  const auto cadence = history.Read(500, 540);
  CHECK_TRUE(cadence.continuous);
  CHECK_EQ(cadence.sample_count, 39u);
  CHECK_EQ(cadence.p95_ms, 17.0);
  CHECK_EQ(cadence.longest_ms, 512.0);
  CHECK_FALSE(history.Read(1, 540).continuous);
  history.Reset(540);
  CHECK_FALSE(history.Read(500, 540).continuous);
  history.Record(541, 900'000);
  history.Record(542, 17'000);
  CHECK_EQ(history.Read(540, 542).longest_ms, 17.0);

  BeginCase("a ten-second 120 Hz window retains rare guest swap hitches");
  history.Reset(600);
  for (uint64_t sequence = 601; sequence <= 1800; ++sequence)
    history.Record(sequence, sequence == 601 ? 100'000 : 8'333);
  history.Record(700, 33'400);
  history.Record(701, 50'000);
  history.Record(702, 50'001);
  const auto tails = history.Read(600, 1800, true);
  CHECK_TRUE(tails.continuous);
  CHECK_EQ(tails.sample_count, 1199u);
  CHECK_EQ(tails.p95_ms, 8.333);
  CHECK_EQ(tails.p99_ms, 8.333);
  CHECK_EQ(tails.longest_ms, 50.001);
  CHECK_EQ(tails.above_33_4_ms, 2u);
  CHECK_EQ(tails.above_50_ms, 1u);
  CHECK_FALSE(history.Read(600, 2650, true).continuous);
}

void BudgetPlansSourceAndVisibleExtents() {
  BeginCase("budget sizes full-width interface and the widest active gameplay route");
  constexpr DisplayMode display{2622, 1206};
  const auto compact = PlanMobileRenderExtents(display, true, true, 720, 1354);
  CHECK_EQ(compact.capacity, 2);
  CHECK_EQ(compact.interface_pixels.width, 1566);
  CHECK_EQ(compact.interface_pixels.height, 720);
  CHECK_EQ(compact.gameplay_pixels.width, 622);
  CHECK_EQ(compact.gameplay_pixels.height, 1354);

  const auto pause = PlanMobileRenderExtents(display, false, true, 720, 1354);
  CHECK_EQ(pause.capacity, 2);
  CHECK_EQ(pause.gameplay_pixels.width, 2944);
  CHECK_EQ(pause.gameplay_pixels.height, 1354);
  const auto landscape = PlanMobileRenderExtents(display, true, false, 720, 720);
  CHECK_EQ(landscape.capacity, 1);
  CHECK_EQ(landscape.gameplay_pixels.width, 1565);

  const auto live = PlanMobileRenderExtents(display, true, true, 720, 720, 3);
  CHECK_EQ(live.capacity, 3);
  CHECK_EQ(live.interface_pixels.width, 1566);
  CHECK_EQ(live.gameplay_pixels.height, 720);
  CHECK_EQ(PlanMobileRenderExtents(display, false, true, 720, 720, 8).capacity, 0);
  CHECK_EQ(PlanMobileRenderExtents({1, std::numeric_limits<int32_t>::max()},
      true, true, 720, 8).capacity, 0);
}

void BudgetMemoryAndResolveRisk() {
  BeginCase("resolve refusal, GPU retirement overlap and live-only Manual crash risk");
  const auto refused = AssessMobileRenderRisk({4323, 1989}, {720, 1566}, false, 3, kRenderBudget);
  CHECK_TRUE(refused.high);
  CHECK_EQ(refused.reason, MobileRenderRiskReason::kScaledResolveLimit);
  CHECK_EQ(refused.largest_scaled_resolve_block_bytes, 173888 * 1024);
  CHECK_TRUE(refused.scaled_resolve_peak_bytes > 512 * kMiB);
  CHECK_TRUE(refused.app_peak_bytes > refused.gpu_peak_bytes);
  CHECK_TRUE(refused.gpu_peak_bytes > refused.scaled_resolve_peak_bytes);

  const MobileRenderBudget live{800 * kMiB, 800 * kMiB, 0, true};
  const auto single = AssessMobileRenderRisk({1565, 720}, {332, 720}, false, 1, live);
  CHECK_FALSE(single.high);
  CHECK_EQ(single.scaled_resolve_peak_bytes, 0);
  const auto scaled = AssessMobileRenderRisk({1566, 720}, {333, 720}, false, 3, live);
  CHECK_FALSE(scaled.high);
  CHECK_TRUE(scaled.scaled_resolve_peak_bytes > 0);
  CHECK_TRUE(scaled.gpu_bytes_per_second > single.gpu_bytes_per_second);
  auto small_heap = live;
  small_heap.physical_memory_bytes = 256 * kMiB;
  CHECK_EQ(AssessMobileRenderRisk({1566, 720}, {333, 720}, false, 3, small_heap).reason,
           MobileRenderRiskReason::kScaledResolveLimit);
  auto small_buffer = live;
  small_buffer.gpu_max_buffer_bytes = 8 * kMiB;
  CHECK_EQ(AssessMobileRenderRisk({1566, 720}, {333, 720}, false, 3, small_buffer).reason,
           MobileRenderRiskReason::kScaledResolveLimit);

  const auto replacing = AssessMobileRenderRisk({1566, 720}, {333, 720}, false, 3, live, {4323, 1989});
  CHECK_TRUE(replacing.high);
  CHECK_EQ(replacing.reason, MobileRenderRiskReason::kAppHeadroom);
  CHECK_TRUE(replacing.scaled_resolve_peak_bytes > scaled.scaled_resolve_peak_bytes);
  CHECK_TRUE(replacing.gpu_peak_bytes > scaled.gpu_peak_bytes);
  CHECK_EQ(replacing.gpu_bytes_per_second, scaled.gpu_bytes_per_second);
  const auto aa = AssessMobileRenderRisk({1566, 720}, {333, 720}, true, 3, live);
  CHECK_TRUE(aa.gpu_peak_bytes > scaled.gpu_peak_bytes);
  CHECK_TRUE(aa.gpu_bytes_per_second > scaled.gpu_bytes_per_second);

  const auto no_memory = AssessMobileRenderRisk({1565, 720}, {332, 720}, false, 1, {});
  CHECK_TRUE(no_memory.high);
  CHECK_EQ(no_memory.reason, MobileRenderRiskReason::kMemoryUnavailable);
  const auto gpu_limit = AssessMobileRenderRisk({1565, 720}, {332, 720}, false, 1,
      {4096 * kMiB, 100 * kMiB});
  CHECK_TRUE(gpu_limit.high);
  CHECK_EQ(gpu_limit.reason, MobileRenderRiskReason::kGpuHeadroom);
  const auto malformed = AssessMobileRenderRisk({std::numeric_limits<int32_t>::max(), 720},
      {332, 720}, false, 1, live);
  CHECK_TRUE(malformed.high);
  CHECK_EQ(malformed.reason, MobileRenderRiskReason::kInvalidTarget);
}

void IOSDownshiftBudget() {
  BeginCase("a hot gameplay downshift budgets the replacement while the menu target is idle");
  constexpr DisplayMode display{2622, 1206};
  constexpr DisplayMode current{537, 1170};
  constexpr MobileRenderBudget live{897 * kMiB, 3047 * kMiB, 0, true, 7644 * kMiB};
  const auto extents = PlanMobileRenderExtents(display, true, true, 1530, 1080, 3);
  const auto profile_risk = AssessMobileRenderRisk(extents.interface_pixels, extents.gameplay_pixels,
      false, extents.capacity, live, current);
  CHECK_EQ(profile_risk.reason, MobileRenderRiskReason::kAppHeadroom);
  CHECK_FALSE(AssessMobileDownshiftRisk(profile_risk, current, extents.gameplay_pixels,
                                       false, 3, live).high);
  CHECK_TRUE(AssessMobileDownshiftRisk(profile_risk, current, {579, 1260}, false, 3, live).high);

  BeginCase("the active downshift still checks available memory and resolve limits");
  auto constrained = live;
  constrained.app_headroom_bytes = 128 * kMiB;
  CHECK_EQ(AssessMobileDownshiftRisk(profile_risk, current, extents.gameplay_pixels,
                                   false, 3, constrained).reason, MobileRenderRiskReason::kAppHeadroom);
  auto resolve_limit = profile_risk;
  resolve_limit.reason = MobileRenderRiskReason::kScaledResolveLimit;
  CHECK_EQ(AssessMobileDownshiftRisk(resolve_limit, current, extents.gameplay_pixels,
                                   false, 3, live).reason, MobileRenderRiskReason::kScaledResolveLimit);

  BeginCase("iOS preserves app headroom when a hot resize needs another set of targets");
  constexpr DisplayMode hot_current{621, 1350};
  constexpr DisplayMode hot_next{579, 1260};
  constexpr MobileRenderBudget nearly_full{582 * kMiB, 2688 * kMiB, 0, true, 7644 * kMiB};
  CHECK_FALSE(AssessMobileRenderRisk(hot_current, hot_next, false, 3, nearly_full, hot_current).high);
  CHECK_EQ(AssessMobileRenderRisk(hot_current, hot_next, false, 3, IOSLiveResizeBudget(nearly_full),
                                 hot_current).reason, MobileRenderRiskReason::kAppHeadroom);
  auto spacious = nearly_full;
  spacious.app_headroom_bytes = 1133 * kMiB;
  CHECK_FALSE(AssessMobileRenderRisk(hot_current, hot_next, false, 3, IOSLiveResizeBudget(spacious),
                                    hot_current).high);
}

void IOSMeasuredResizeBudget() {
  BeginCase("live iOS resize charges a replacement against free memory and protects the reserve");
  constexpr DisplayMode current{621, 1350};
  constexpr DisplayMode next{579, 1260};
  constexpr MobileResizeAllocations live{.scaled_resolves = 48 * kMiB, .largest_scaled_resolve = 24 * kMiB,
      .scaled_resolve_limit = 512 * kMiB, .mailbox = 18 * kMiB};
  auto budget = IOSLiveResizeBudget({1131 * kMiB, 2688 * kMiB, 0, true, 7644 * kMiB});
  const auto admitted = AssessMeasuredMobileResize(current, next, false, 3, budget, live);
  CHECK_FALSE(admitted.high);
  CHECK_TRUE(admitted.app_peak_bytes > admitted.gpu_peak_bytes);
  CHECK_TRUE(AssessMeasuredMobileResize(next, current, false, 3, budget, live).gpu_peak_bytes >
             admitted.gpu_peak_bytes);
  budget.app_headroom_bytes = budget.app_headroom_reserve_bytes + admitted.app_peak_bytes - 1;
  CHECK_EQ(AssessMeasuredMobileResize(current, next, false, 3, budget, live).reason,
           MobileRenderRiskReason::kAppHeadroom);

  BeginCase("retiring resolve allocations consume the observed pool cap");
  auto resolving = live;
  resolving.scaled_resolve_limit = admitted.scaled_resolve_peak_bytes + kMiB;
  resolving.retiring_scaled_resolves = 2 * kMiB;
  CHECK_EQ(AssessMeasuredMobileResize(current, next, false, 3, budget, resolving).reason,
           MobileRenderRiskReason::kScaledResolveLimit);

  BeginCase("fixed scaled resolve backing is already charged to live headroom");
  auto fixed = live;
  fixed.scaled_resolve_limit = 0;
  fixed.scaled_resolves = 1024 * kMiB;
  const auto reuse = AssessMeasuredMobileResize(current, next, false, 3, budget, fixed);
  CHECK_FALSE(reuse.high);
  CHECK_EQ(reuse.scaled_resolve_peak_bytes, 0u);

  BeginCase("the logged iPhone interface promotion budgets new owners alongside 959 MiB already resident");
  const auto interface_budget = IOSLiveResizeBudget({1579 * kMiB, 3674 * kMiB, 0, false, 7644 * kMiB});
  constexpr MobileResizeAllocations interface_allocations{.scaled_resolves = 105 * kMiB,
      .largest_scaled_resolve = 105 * kMiB, .scaled_resolve_limit = 512 * kMiB,
      .mailbox = 11 * kMiB};
  const auto promotion = AssessMeasuredMobileResize({663, 1440}, {705, 1530}, false, 3,
                                                    interface_budget, interface_allocations);
  CHECK_FALSE(promotion.high);
  CHECK_TRUE(AssessMeasuredMobileResize({663, 1440}, {705, 1530}, true, 3,
                                       interface_budget, interface_allocations).gpu_peak_bytes >
             promotion.gpu_peak_bytes);

  BeginCase("the recorded iPhone gameplay window can promote at Serious with free memory");
  auto iPhone = IOSLiveResizeBudget({1471 * kMiB, 3602 * kMiB, 0, true, 7644 * kMiB});
  constexpr MobileResizeAllocations gameplay{.scaled_resolves = 112 * kMiB,
      .largest_scaled_resolve = 112 * kMiB, .scaled_resolve_limit = 512 * kMiB,
      .mailbox = 3 * kMiB};
  CHECK_FALSE(AssessMeasuredMobileResize({330, 720}, {372, 810}, false, 3, iPhone, gameplay).high);
  const bool steady = IOSResizeCadenceAllowsPromotion(110, 15.12, 16.59, 73.51, 30, 1 / 1.51);
  CHECK_TRUE(steady);
  MobileScaleController quality;
  quality.Reset(kQuality, {720, 810, 900});
  CHECK_FALSE(quality.Observe(73.51, false, 1 / 1.51, 0, !iPhone.thermal_critical, steady));
  CHECK_FALSE(quality.Observe(73.51, false, 1 / 1.51, 0, !iPhone.thermal_critical, steady));
  CHECK_EQ(quality.Observe(73.51, false, 1 / 1.51, 0, !iPhone.thermal_critical, steady).value_or(0), 810);

  iPhone.thermal_critical = true;
  quality.Reset(kQuality, {720, 810, 900});
  for (int window = 0; window < 3; ++window)
    CHECK_FALSE(quality.Observe(73.51, false, 1 / 1.51, 0, !iPhone.thermal_critical, steady));
  iPhone.app_headroom_bytes = 582 * kMiB;
  CHECK_EQ(AssessMeasuredMobileResize(current, next, false, 3, iPhone, live).reason,
           MobileRenderRiskReason::kAppHeadroom);

  BeginCase("rotating the recorded iPhone targets fits at the running adaptive tier");
  auto rotation_budget = IOSLiveResizeBudget({1381 * kMiB, 3510 * kMiB, 0, true, 7644 * kMiB});
  constexpr MobileResizeAllocations rotation{.scaled_resolves = 146 * kMiB,
      .largest_scaled_resolve = 62 * kMiB, .scaled_resolve_limit = 512 * kMiB,
      .mailbox = 8 * kMiB};
  const auto landscape_song =
      AssessMeasuredMobileResize({538, 1170}, {2544, 1170}, false, 2, rotation_budget, rotation);
  CHECK_FALSE(landscape_song.high);
  rotation_budget.app_headroom_bytes = 1281 * kMiB;
  CHECK_FALSE(AssessMeasuredMobileResize({456, 990}, {2152, 990}, false, 2, rotation_budget, rotation).high);
  rotation_budget.app_headroom_bytes = rotation_budget.app_headroom_reserve_bytes +
      landscape_song.app_peak_bytes - 1;
  CHECK_EQ(AssessMeasuredMobileResize({538, 1170}, {2544, 1170}, false, 2, rotation_budget, rotation).reason,
           MobileRenderRiskReason::kAppHeadroom);

  BeginCase("iOS admits the interrupted session's landscape resize at its running tier");
  constexpr MobileResizeAllocations resumed{.scaled_resolves = 145 * kMiB,
      .largest_scaled_resolve = 84 * kMiB, .scaled_resolve_limit = 512 * kMiB,
      .mailbox = 3 * kMiB};
  const MobileRenderBudget observed{681 * kMiB, 2790 * kMiB, 0, true, 7644 * kMiB};
  const auto assess = [&](MobileRenderBudget budget, const MobileResizeAllocations& allocations) {
    return AssessMeasuredMobileResize({332, 720}, {1566, 720}, false, 2, budget, allocations);
  };
  CHECK_EQ(assess(IOSLiveResizeBudget(observed), resumed).reason, MobileRenderRiskReason::kAppHeadroom);
  auto drawable_budget = IOSDrawableResizeBudget(observed);
  CHECK_FALSE(assess(drawable_budget, resumed).high);
  auto resolves_full = resumed;
  resolves_full.retiring_scaled_resolves = 300 * kMiB;
  CHECK_EQ(assess(drawable_budget, resolves_full).reason, MobileRenderRiskReason::kScaledResolveLimit);
  drawable_budget.app_headroom_bytes = 512 * kMiB;
  CHECK_EQ(assess(drawable_budget, resumed).reason, MobileRenderRiskReason::kAppHeadroom);
}

void BudgetPresetChoices() {
  BeginCase("startup presets use resource budgets and offer Quality only for a higher tier");
  constexpr DisplayMode display{2622, 1206};
  const auto estimated = SelectMobileRenderPresets(display, false, false, false, kRenderBudget);
  CHECK_EQ(estimated.interface_tier, 720);
  CHECK_TRUE(DeviceRenderScalePixels(display, false, estimated.performance_tier).height > 720);
  CHECK_TRUE(DeviceRenderScalePixels(display, false, estimated.quality_tier).height >
             DeviceRenderScalePixels(display, false, estimated.performance_tier).height);
  CHECK_TRUE(estimated.quality_offered());

  auto plenty = kRenderBudget;
  plenty.gpu_bytes_per_second = std::numeric_limits<uint64_t>::max();
  const auto fast = SelectMobileRenderPresets(display, false, false, false, plenty);
  CHECK_EQ(fast.performance_tier, 10);
  CHECK_EQ(fast.quality_tier, 10);
  CHECK_FALSE(fast.quality_offered());

  auto no_throughput = kRenderBudget;
  no_throughput.gpu_bytes_per_second = 0;
  const auto unknown = SelectMobileRenderPresets(display, true, false, false, no_throughput);
  CHECK_EQ(unknown.interface_tier, 720);
  CHECK_EQ(unknown.performance_tier, 720);
  CHECK_FALSE(unknown.quality_offered());
  auto no_memory = plenty;
  no_memory.app_headroom_bytes = 1;
  CHECK_EQ(SelectMobileRenderPresets(display, true, false, false, no_memory).quality_tier, 720);
  auto warm = plenty;
  warm.thermal_limited = true;
  CHECK_EQ(SelectMobileRenderPresets(display, true, false, false, warm).quality_tier, 720);
  CHECK_EQ(SelectMobileRenderPresets({1280, 720}, false, false, false, {}).performance_tier, 10);
  CHECK_EQ(SelectMobileRenderPresets({1, std::numeric_limits<int32_t>::max()},
      true, true, true, plenty).performance_tier, 720);
}

void XboxFixedPresets() {
  BeginCase("Series S menu and gameplay use the selected preset without intermediate trials");
  const auto policy = XboxAdaptiveRenderPolicy(XboxModel::kSeriesS, {3840, 2160}, 5120);
  CHECK_EQ(XboxRenderModeTier(policy, kPerformance), 1080);
  CHECK_EQ(XboxRenderModeTier(policy, kQuality), 1440);
  CHECK_EQ(XboxRenderModeTier(XboxAdaptiveRenderPolicy(XboxModel::kSeriesS, {1920, 1080}, 5120),
                              kQuality), 1440);
  const auto series = XboxResolutionChoices(policy, kQuality);
  CHECK_EQ(series.size(), 3u);
  CHECK_TRUE(series[0].label == "1440p" && series[1].label == "1080p");
  const auto x = XboxResolutionChoices(XboxRenderPolicy(XboxModel::kSeriesX), kPerformance);
  CHECK_EQ(x.size(), 4u);
  CHECK_TRUE(x[0].label == "2160p (Test)" && x[2].token == "xbox_1080");
  CHECK_EQ(XboxRenderModeTier(XboxRenderPolicy(XboxModel::kSeriesX),
                              ParseMobileRenderScaleMode(x[2].token)), 1080);
  for (const auto model : {XboxModel::kOneX, XboxModel::kOther}) {
    for (const auto saved : {kQuality, kPerformance, kPerformancePlus}) {
      const auto choices = XboxResolutionChoices(XboxRenderPolicy(model), saved);
      CHECK_EQ(choices.size(), 2u);
      CHECK_TRUE(choices[0].label == "1080p");
      CHECK_TRUE(choices[0].token == MobileRenderScaleModeToken(saved) ||
                 choices[1].token == MobileRenderScaleModeToken(saved));
    }
  }
  CHECK_EQ(XboxResolutionChoices({720, 720}, kPerformancePlus).size(), 1u);
  MobileScaleController controller;
  controller.Reset(kPerformance, MobileModeTiers(kXboxRenderScaleBasis, false, 1440), 1080);
  CHECK_FALSE(controller.RequestFixedTier(1080));
  CHECK_FALSE(controller.RequestFixedTier(2160));
  CHECK_EQ(controller.RequestFixedTier(1440).value_or(0), 1440);
  CHECK_FALSE(controller.RequestFixedTier(1440));
  controller.Defer();
  CHECK_EQ(controller.RequestFixedTier(1440).value_or(0), 1440);
  controller.Acknowledge(1440, false);
  CHECK_FALSE(controller.RequestFixedTier(1440));
  CHECK_EQ(controller.tier(), 1080);
}

}  // namespace

int main() {
  AndroidUploadSnapshotBudget();
  ModeTokens();
  AdaptiveCadence();
  AdaptiveSafety();
  DesktopCadence();
  LiveModeChanges();
  IOSResumeAdaptiveMode();
  XboxLiveModeChanges();
  XboxFixedPresets();
  XboxD3D12LiveResizeBudget();
  ThermalReduction();
  IOSInterfaceReturn();
  SongPauseAndCompletion();
  SongQuitAndFailedLoad();
  SongRestartAndReplay();
  SongForegroundInvalidation();
  MobileModeCapacity();
  IOSWindowTiers();
  IOSStartupTier();
  IOSInitialDrawable();
  ResizePreparation();
  IOSPromotionCadence();
  BudgetPlansSourceAndVisibleExtents();
  BudgetMemoryAndResolveRisk();
  IOSDownshiftBudget();
  IOSMeasuredResizeBudget();
  BudgetPresetChoices();
  return rb_blitz::test::Finish();
}
