// SPDX-License-Identifier: GPL-2.0-only
#include "check.h"
#include "settings/mobile_render_budget.h"
#include "settings/mobile_render_scale_policy.h"
#include "settings/mobile_song_observation.h"

#include <limits>

namespace {

using namespace rb_blitz::settings;
using rb_blitz::test::BeginCase;

constexpr auto kManual = MobileRenderScaleMode::kManual;
constexpr auto kQuality = MobileRenderScaleMode::kQuality;
constexpr auto kPerformance = MobileRenderScaleMode::kPerformance;
constexpr MobileScaleSafety kSafe{
    MobileScaleThermal::kNominal, MobileScaleMemory::kSufficient, true};

MobileScaleObservation Headroom(uint64_t generation, int tier, double gpu_p95_ms = 9) {
  return {generation, tier, 1200, 0, gpu_p95_ms, 16.8, 17.4, true, true};
}

void Submit(MobileScaleController& controller, MobileRenderScaleMode mode,
            MobileScaleObservation observation, MobileScaleSafety safety = kSafe) {
  controller.BeginObservation(observation.generation);
  controller.Observe(mode, observation, safety);
}

void ExpectProposal(MobileScaleController& controller, MobileRenderScaleMode mode,
                    int tier, MobileScaleReason reason, MobileScaleSafety safety = kSafe) {
  const auto proposal = controller.AtBoundary(mode, safety);
  CHECK_TRUE(proposal);
  if (proposal) {
    CHECK_EQ(proposal->tier, tier);
    CHECK_EQ(proposal->reason, reason);
  }
}

void ModeTokens() {
  BeginCase("persisted mobile scale tokens and Manual migration default");
  CHECK_EQ(ParseMobileRenderScaleMode(""), kManual);
  CHECK_EQ(ParseMobileRenderScaleMode("unknown"), kManual);
  CHECK_EQ(ParseMobileRenderScaleMode("manual"), kManual);
  CHECK_EQ(ParseMobileRenderScaleMode("quality"), kQuality);
  CHECK_EQ(ParseMobileRenderScaleMode("performance"), kPerformance);
  CHECK_TRUE(MobileRenderScaleModeToken(kManual) == "manual");
  CHECK_TRUE(MobileRenderScaleModeToken(kQuality) == "quality");
  CHECK_TRUE(MobileRenderScaleModeToken(kPerformance) == "performance");
}

void StableHeadroom() {
  BeginCase("Quality applies one step after two completed songs and an acknowledgement");
  MobileScaleController controller(MobileScaleContext::kGameplay, {720, 900, 10}, 720, 0);
  Submit(controller, kQuality, Headroom(1, 720));
  CHECK_FALSE(controller.AtBoundary(kQuality, kSafe));
  Submit(controller, kQuality, Headroom(2, 720));
  CHECK_TRUE(controller.HasConfirmedHeadroom());
  ExpectProposal(controller, kQuality, 900, MobileScaleReason::kHeadroom);
  CHECK_EQ(controller.applied_tier(), 720);
  CHECK_FALSE(controller.AtBoundary(kQuality, kSafe));
  CHECK_FALSE(controller.ConfirmApplied(10, 2));
  CHECK_FALSE(controller.ConfirmApplied(900, 1));
  CHECK_TRUE(controller.ConfirmApplied(900, 2));
  CHECK_EQ(controller.applied_tier(), 900);
  CHECK_FALSE(controller.HasConfirmedHeadroom());
  CHECK_FALSE(controller.AtBoundary(kQuality, kSafe));

  Submit(controller, kQuality, Headroom(3, 900));
  Submit(controller, kQuality, Headroom(4, 900));
  ExpectProposal(controller, kQuality, 10, MobileScaleReason::kHeadroom);
  CHECK_TRUE(controller.ConfirmApplied(10, 4));
  Submit(controller, kQuality, Headroom(5, 10));
  Submit(controller, kQuality, Headroom(6, 10));
  CHECK_TRUE(controller.HasConfirmedHeadroom());
  CHECK_FALSE(controller.AtBoundary(kQuality, kSafe));
}

void ModeMargins() {
  BeginCase("Performance requires more gameplay margin and shares the interface policy");
  MobileScaleController quality(MobileScaleContext::kGameplay, {720, 900}, 720, 0);
  MobileScaleController performance(MobileScaleContext::kGameplay, {720, 900}, 720, 0);
  for (uint64_t generation = 1; generation <= 3; ++generation) {
    const auto observation = Headroom(generation, 720, 11.5);
    Submit(quality, kQuality, observation);
    Submit(performance, kPerformance, observation);
  }
  ExpectProposal(quality, kQuality, 900, MobileScaleReason::kHeadroom);
  CHECK_FALSE(performance.AtBoundary(kPerformance, kSafe));
  Submit(performance, kPerformance, Headroom(4, 720));
  Submit(performance, kPerformance, Headroom(5, 720));
  CHECK_FALSE(performance.AtBoundary(kPerformance, kSafe));
  Submit(performance, kPerformance, Headroom(6, 720));
  ExpectProposal(performance, kPerformance, 900, MobileScaleReason::kHeadroom);

  MobileScaleController menu(MobileScaleContext::kInterface, {720, 900}, 720, 0);
  Submit(menu, kQuality, Headroom(1, 720, 11.5));
  Submit(menu, kPerformance, Headroom(2, 720, 11.5));
  ExpectProposal(menu, kPerformance, 900, MobileScaleReason::kHeadroom);
}

void ObservationAttribution() {
  BeginCase("missing results, retries, stale tiers, sparse windows and unverified data");
  MobileScaleController controller(MobileScaleContext::kGameplay, {720, 900}, 720, 0);
  Submit(controller, kQuality, Headroom(1, 720));

  auto incomplete = Headroom(2, 720);
  incomplete.completed = false;
  Submit(controller, kQuality, incomplete);
  controller.Observe(kQuality, Headroom(2, 720), kSafe);
  CHECK_FALSE(controller.AtBoundary(kQuality, kSafe));

  controller.BeginObservation(3);
  controller.Observe(kQuality, Headroom(2, 720), kSafe);
  controller.Observe(kQuality, Headroom(3, 900), kSafe);
  CHECK_FALSE(controller.AtBoundary(kQuality, kSafe));

  auto sparse = Headroom(3, 720);
  sparse.active_samples = 20;
  controller.Observe(kQuality, sparse, kSafe);
  CHECK_FALSE(controller.AtBoundary(kQuality, kSafe));

  auto unverified = Headroom(4, 720);
  unverified.measurements_valid = false;
  Submit(controller, kQuality, unverified);
  Submit(controller, kQuality, Headroom(5, 720, std::numeric_limits<double>::infinity()));
  Submit(controller, kQuality, Headroom(6, 720));
  CHECK_FALSE(controller.AtBoundary(kQuality, kSafe));

  controller.ResetEvidence(7);
  controller.Observe(kQuality, Headroom(7, 720), kSafe);
  Submit(controller, kQuality, Headroom(8, 720));
  CHECK_FALSE(controller.AtBoundary(kQuality, kSafe));
  Submit(controller, kQuality, Headroom(9, 720));
  ExpectProposal(controller, kQuality, 900, MobileScaleReason::kHeadroom);
}

void GpuPressureAndCooldown() {
  BeginCase("a downgrade needs sustained GPU pressure and delays the next trial");
  MobileScaleController controller(MobileScaleContext::kGameplay, {720, 900, 10}, 900, 0);
  auto slow = Headroom(1, 900);
  slow.missed_deadlines = 180;
  slow.delivered_p95_ms = 20;
  slow.delivered_p99_ms = 31;
  Submit(controller, kPerformance, slow);
  CHECK_FALSE(controller.AtBoundary(kPerformance, kSafe));

  auto isolated = Headroom(2, 900, 15.7);
  isolated.missed_deadlines = 1;
  Submit(controller, kPerformance, isolated);
  CHECK_FALSE(controller.AtBoundary(kPerformance, kSafe));

  slow.generation = 3;
  slow.gpu_p95_ms = 15.7;
  Submit(controller, kPerformance, slow);
  ExpectProposal(controller, kPerformance, 720, MobileScaleReason::kGpuPressure);
  CHECK_TRUE(controller.ConfirmApplied(720, 3));
  for (uint64_t generation = 4; generation <= 7; ++generation) {
    Submit(controller, kPerformance, Headroom(generation, 720));
    CHECK_FALSE(controller.AtBoundary(kPerformance, kSafe));
  }
  Submit(controller, kPerformance, Headroom(8, 720));
  ExpectProposal(controller, kPerformance, 900, MobileScaleReason::kHeadroom);
}

void SafetyAndRefusals() {
  BeginCase("memory and thermal gates, recoverable refusals and fixed fallback");
  MobileScaleController controller(MobileScaleContext::kInterface, {720, 900, 10}, 900, 0);
  Submit(controller, kQuality, Headroom(1, 900));
  Submit(controller, kQuality, Headroom(2, 900));
  CHECK_FALSE(controller.AtBoundary(kQuality, {}));
  CHECK_FALSE(controller.AtBoundary(kQuality, kSafe));

  auto safety = kSafe;
  safety.thermal = MobileScaleThermal::kFair;
  Submit(controller, kQuality, Headroom(3, 900), safety);
  Submit(controller, kQuality, Headroom(4, 900), safety);
  CHECK_FALSE(controller.AtBoundary(kQuality, safety));

  Submit(controller, kQuality, Headroom(5, 900));
  Submit(controller, kQuality, Headroom(6, 900));
  safety = kSafe;
  safety.transient_fits = false;
  CHECK_FALSE(controller.AtBoundary(kQuality, safety));
  ExpectProposal(controller, kQuality, 10, MobileScaleReason::kHeadroom);
  controller.Defer(10);
  ExpectProposal(controller, kQuality, 10, MobileScaleReason::kHeadroom);
  CHECK_FALSE(controller.Reject(720));
  CHECK_TRUE(controller.Reject(10));
  CHECK_EQ(controller.applied_tier(), 900);
  for (uint64_t generation = 7; generation <= 12; ++generation) {
    Submit(controller, kQuality, Headroom(generation, 900));
    CHECK_FALSE(controller.AtBoundary(kQuality, kSafe));
  }

  safety = kSafe;
  safety.thermal = MobileScaleThermal::kSerious;
  CHECK_FALSE(controller.AtBoundary(kManual, safety));
  safety.transient_fits = false;
  CHECK_FALSE(controller.AtBoundary(kQuality, safety));
  safety.transient_fits = true;
  ExpectProposal(controller, kQuality, 720, MobileScaleReason::kThermal, safety);
  controller.Defer(720);
  safety.memory = MobileScaleMemory::kPressure;
  ExpectProposal(controller, kQuality, 720, MobileScaleReason::kMemoryPressure, safety);
  CHECK_TRUE(controller.Reject(720));
  CHECK_FALSE(controller.AtBoundary(kQuality, safety));
  CHECK_EQ(controller.applied_tier(), 900);

  controller.Reset({720}, 720, 12);
  Submit(controller, kQuality, Headroom(13, 720));
  Submit(controller, kQuality, Headroom(14, 720));
  CHECK_FALSE(controller.AtBoundary(kQuality, kSafe));
  CHECK_FALSE(controller.AtBoundary(kQuality, safety));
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

}  // namespace

int main() {
  ModeTokens();
  StableHeadroom();
  ModeMargins();
  ObservationAttribution();
  GpuPressureAndCooldown();
  SafetyAndRefusals();
  SongPauseAndCompletion();
  SongQuitAndFailedLoad();
  SongRestartAndReplay();
  SongForegroundInvalidation();
  BudgetPlansSourceAndVisibleExtents();
  BudgetMemoryAndResolveRisk();
  BudgetPresetChoices();
  return rb_blitz::test::Finish();
}
