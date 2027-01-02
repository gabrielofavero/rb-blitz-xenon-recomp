// SPDX-License-Identifier: GPL-2.0-only
#pragma once

#include <algorithm>
#include <cstdint>
#include <limits>
#include <string>
#include <string_view>
#include <vector>

#include "settings/portrait_render_target.h"
#include "settings/mobile_render_scale_policy.h"
#include "settings/resolution_profiles.h"

namespace rb_blitz::settings {

struct MobileRenderBudget {
  uint64_t app_headroom_bytes = 0;
  uint64_t gpu_headroom_bytes = 0;
  uint64_t gpu_bytes_per_second = 0;
  bool thermal_limited = false;
  uint64_t physical_memory_bytes = 0;
  uint64_t gpu_max_buffer_bytes = 0;
  uint64_t app_headroom_reserve_bytes = 0;
  bool thermal_critical = false;
};

struct MobileRenderExtents {
  DisplayMode interface_pixels;
  DisplayMode gameplay_pixels;
  int capacity = 0;
};

enum class MobileRenderRiskReason {
  kNone,
  kInvalidTarget,
  kScaledResolveLimit,
  kMemoryUnavailable,
  kAppHeadroom,
  kGpuHeadroom,
};

constexpr std::string_view MobileRenderRiskReasonToken(MobileRenderRiskReason reason) {
  switch (reason) {
    case MobileRenderRiskReason::kNone: return "within_budget";
    case MobileRenderRiskReason::kInvalidTarget: return "invalid_target";
    case MobileRenderRiskReason::kScaledResolveLimit: return "scaled_resolve_limit";
    case MobileRenderRiskReason::kMemoryUnavailable: return "memory_unavailable";
    case MobileRenderRiskReason::kAppHeadroom: return "app_headroom";
    case MobileRenderRiskReason::kGpuHeadroom: return "gpu_headroom";
  }
  return "unknown";
}

struct MobileRenderRisk {
  bool high = true;
  MobileRenderRiskReason reason = MobileRenderRiskReason::kInvalidTarget;
  uint64_t app_peak_bytes = 0;
  uint64_t gpu_peak_bytes = 0;
  uint64_t scaled_resolve_peak_bytes = 0;
  uint64_t gpu_bytes_per_second = 0;
  uint64_t largest_scaled_resolve_block_bytes = 0;
};

struct MobileResizeAllocations {
  uint64_t scaled_resolves = 0;
  uint64_t retiring_scaled_resolves = 0;
  uint64_t largest_scaled_resolve = 0;
  uint64_t scaled_resolve_limit = 0;
  uint64_t mailbox = 0;
};

struct MobileRenderPresets {
  int interface_tier = 720;
  int performance_tier = 720;
  int quality_tier = 720;

  bool quality_offered() const { return quality_tier != performance_tier; }
};

struct MobileModeCeiling {
  int interface_tier = 720;
  int gameplay_tier = 720;
  int capacity = 1;
  int xbox_performance_tier = 720;
};

constexpr MobileModeCeiling XboxRecoveryModeCeiling(
    MobileModeCeiling admitted, int recovery_draw_scale, bool keep_admitted_capacity) {
  if (!keep_admitted_capacity) return {720, 720, recovery_draw_scale};
  admitted.capacity = std::max(admitted.capacity, recovery_draw_scale);
  return admitted;
}

constexpr int XboxRenderModeTier(XboxResolutionPolicy policy, MobileRenderScaleMode mode) {
  if (mode == MobileRenderScaleMode::kQuality) return policy.adaptive_ceiling;
  if (mode == MobileRenderScaleMode::kPerformance) return policy.recommended_height;
  if (mode == MobileRenderScaleMode::kXbox1080) return std::min(1080, policy.adaptive_ceiling);
  return 720;
}

// Preserve a saved alias when HDMI or the memory budget collapses several
// presets onto one height. Only Series X needs the additional 1080p token.
inline std::vector<Choice> XboxResolutionChoices(XboxResolutionPolicy policy,
                                                 MobileRenderScaleMode selected) {
  using enum MobileRenderScaleMode;
  std::vector<Choice> choices;
  int previous = 0;
  for (const auto mode : {kQuality, kPerformance, kXbox1080, kPerformancePlus}) {
    if (mode == kXbox1080 && policy.recommended_height <= 1080) continue;
    const int height = XboxRenderModeTier(policy, mode);
    if (height == previous) continue;
    previous = height;
    const auto token = selected != kInactive && XboxRenderModeTier(policy, selected) == height
        ? selected : mode;
    const auto suffix = height == 2160 ? "p (Test)" :
        height == 720 && policy.recommended_height > 720 ? "p (Safe)" : "p";
    choices.push_back({std::string(MobileRenderScaleModeToken(token)), std::to_string(height) + suffix});
  }
  return choices;
}

inline MobileModeCeiling XboxMobileModeCeiling(XboxResolutionPolicy policy) {
  const auto extent = DeviceRenderScalePixels(kXboxRenderScaleBasis, false, policy.adaptive_ceiling);
  return {policy.adaptive_ceiling, policy.adaptive_ceiling,
          SelectedResolutionProfileDrawScale(extent, extent), policy.recommended_height};
}

// Sample available host memory for the adaptive controller.
MobileRenderBudget CurrentMobileRenderBudget();

inline std::vector<int> MobileModeTiers(DisplayMode display, bool portrait, int ceiling) {
  const int maximum = std::max(720, std::min(ceiling, DeviceProfileSource(display, portrait).height));
  std::vector<int> tiers{720};
  for (int tier = 810; tier < maximum; tier += 90) tiers.push_back(tier);
  if (maximum > tiers.back()) tiers.push_back(maximum);
  return tiers;
}

// Keep density relative to the drawable when its axes change. The tier
// remains a pixel height within each orientation.
inline int IOSRenderTierForDensity(int tier, DisplayMode from, DisplayMode to) {
  if (from.height <= 0 || to.height <= 0) return tier;
  const int64_t scaled = (int64_t(tier) * to.height + from.height / 2) / from.height;
  return int(std::clamp(scaled, int64_t(std::min(720, to.height)), int64_t(to.height)));
}

// Portrait can use the long edge of the same guest allocation envelope.
inline std::vector<int> IOSWindowAdaptiveTiers(DisplayMode drawable, int capacity,
                                              int landscape_ceiling, int running_tier,
                                              int density_tier = 0) {
  const bool portrait = drawable.width < drawable.height;
  const int running = std::max(720, std::min(running_tier, drawable.height));
  const int ceiling = portrait ? 1920 * capacity : std::max(landscape_ceiling, running);
  auto tiers = MobileModeTiers(drawable, portrait, ceiling);
  while (tiers.size() > 1 &&
         !PlanMobileWindowFrame(drawable, tiers.back(), capacity, true).target.supported)
    tiers.pop_back();
  for (const int tier : {running, density_tier}) {
    if (tier < tiers.front() || tier > tiers.back() ||
        !PlanMobileWindowFrame(drawable, tier, capacity, true).target.supported) continue;
    const auto position = std::lower_bound(tiers.begin(), tiers.end(), tier);
    if (position == tiers.end() || *position != tier) tiers.insert(position, tier);
  }
  return tiers;
}

// The tier is expressed in pixels along the drawable's vertical axis. Convert
// it before planning the first frame after rotation, using the existing guest
// allocation envelope if the new drawable has a different size or aspect.
inline int IOSWindowRotationTier(MobileRenderScaleMode mode, DisplayMode from,
                                 DisplayMode to, int tier, int capacity) {
  if (!IsAdaptiveMobileMode(mode) || from.width <= 0 || from.height <= 0 ||
      to.width <= 0 || to.height <= 0 || (from.width < from.height) == (to.width < to.height))
    return tier;
  const int rotated = IOSRenderTierForDensity(tier, from, to);
  if (PlanMobileWindowFrame(to, rotated, capacity, true).target.supported) return rotated;
  return IOSWindowAdaptiveTiers(to, capacity, rotated, rotated).back();
}

// Startup quality is selected against the landscape display basis before SDL
// creates the game window. Use the actual drawable when allocating the guest's
// first frame, with the same density conversion as a live orientation change.
inline MobileWindowFrame PlanIOSInitialWindowFrame(DisplayMode basis, DisplayMode drawable,
    int tier, int capacity, MobileRenderScaleMode mode) {
  const int oriented_tier = IOSWindowRotationTier(mode, basis, drawable, tier, capacity);
  if (oriented_tier != tier) {
    const auto frame = PlanMobileWindowFrame(drawable, oriented_tier, capacity, true);
    const auto size = frame.target.guest_size;
    // The full-resolution constructor can split its tiles along either axis.
    if (frame.target.supported && IOSWindowFrameFitsEdram(size, true, false) &&
        IOSWindowFrameFitsEdram(size, true, true)) return frame;
  }
  return PlanMobileWindowFrame(drawable, tier, capacity);
}

namespace mobile_render_budget {

constexpr uint64_t kMiB = 1024 * 1024;
constexpr uint64_t kScaledResolveLimit = 512 * kMiB;
constexpr unsigned kMemoryUsePercent = 75;
constexpr unsigned kQualityBandwidthUsePercent = 65;
constexpr unsigned kPerformanceBandwidthUsePercent = 45;

constexpr uint64_t Percent(uint64_t bytes, unsigned percent) {
  return bytes / 100 * percent + bytes % 100 * percent / 100;
}

constexpr uint64_t Align(uint64_t value, uint64_t alignment) {
  return (value + alignment - 1) / alignment * alignment;
}

inline bool ValidDisplay(DisplayMode display, bool portrait) {
  if (display.width <= 0 || display.height <= 0) return false;
  const int64_t wide = std::max(display.width, display.height);
  const int64_t narrow = std::min(display.width, display.height);
  // Legacy tenths multiply the source height before dividing it.
  const auto max_extent = std::numeric_limits<int32_t>::max();
  return wide <= max_extent / 10 && (!portrait || (wide * wide + narrow / 2) / narrow <= max_extent);
}

inline uint64_t AlignedPixelCount(DisplayMode extent, int capacity, bool allow_tall_portrait = false) {
  if (extent.width <= 0 || extent.height <= 0) return 0;
  const bool fits_landscape_limits = extent.width <= 1920 * capacity && extent.height <= 720 * capacity;
  const bool fits_portrait_limits = allow_tall_portrait &&
      extent.width <= 720 * capacity && extent.height <= 1920 * capacity;
  if (!fits_landscape_limits && !fits_portrait_limits) return 0;
  const uint64_t tile = 32 * capacity;
  return Align(extent.width, tile) * Align(extent.height, tile);
}

inline MobileRenderRisk CheckLimits(MobileRenderRisk risk, MobileRenderBudget budget,
                                    uint64_t observed_resolve_limit = 0) {
  // MoltenVK's scaled resolve cap includes live and retiring backing.
  uint64_t resolve_limit = budget.physical_memory_bytes
      ? std::min(kScaledResolveLimit, budget.physical_memory_bytes / 4) : kScaledResolveLimit;
  if (observed_resolve_limit) resolve_limit = std::min(resolve_limit, observed_resolve_limit);
  const uint64_t app_headroom_after_reserve = budget.app_headroom_bytes -
      std::min(budget.app_headroom_bytes, budget.app_headroom_reserve_bytes);
  if (risk.scaled_resolve_peak_bytes > resolve_limit ||
      (budget.gpu_max_buffer_bytes &&
       risk.largest_scaled_resolve_block_bytes > budget.gpu_max_buffer_bytes))
    risk.reason = MobileRenderRiskReason::kScaledResolveLimit;
  else if (!budget.app_headroom_bytes || !budget.gpu_headroom_bytes)
    risk.reason = MobileRenderRiskReason::kMemoryUnavailable;
  else if (risk.app_peak_bytes > std::min(app_headroom_after_reserve,
                                          Percent(budget.app_headroom_bytes, kMemoryUsePercent)))
    risk.reason = MobileRenderRiskReason::kAppHeadroom;
  else if (risk.gpu_peak_bytes > Percent(budget.gpu_headroom_bytes, kMemoryUsePercent))
    risk.reason = MobileRenderRiskReason::kGpuHeadroom;
  else
    risk.reason = MobileRenderRiskReason::kNone;
  risk.high = risk.reason != MobileRenderRiskReason::kNone;
  return risk;
}

}  // namespace mobile_render_budget

inline constexpr int AndroidUploadSnapshotBudgetMiB(const MobileRenderBudget& budget) {
  using namespace mobile_render_budget;
  constexpr int kSnapshotMiB = 32;
  // Allow for the cache's page maps and keep at least half of the existing
  // uncommitted application memory margin for other runtime allocations.
  constexpr uint64_t kSnapshotAllocation = (kSnapshotMiB + 1) * kMiB;
  const uint64_t uncommitted = budget.app_headroom_bytes -
      Percent(budget.app_headroom_bytes, kMemoryUsePercent);
  return uncommitted / 2 >= kSnapshotAllocation ? kSnapshotMiB : 0;
}

inline MobileRenderExtents PlanMobileRenderExtents(DisplayMode display, bool interface_portrait,
    bool gameplay_portrait, int interface_tier, int gameplay_tier, int minimum_capacity = 1) {
  if (!mobile_render_budget::ValidDisplay(display, interface_portrait || gameplay_portrait) ||
      !IsDeviceRenderScaleValue(interface_tier) || !IsDeviceRenderScaleValue(gameplay_tier) ||
      minimum_capacity < 1 || minimum_capacity > 7) return {};
  const auto interface_source = DeviceRenderScalePixels(display, interface_portrait, interface_tier);
  const auto gameplay_source = DeviceRenderScalePixels(display, gameplay_portrait, gameplay_tier);
  // Bound source extents before using the integer admission helpers. These
  // bounds also keep the aligned memory and traffic estimates in uint64_t.
  const auto can_admit = [](DisplayMode source) {
    return source.width <= 1920 * 7 && source.height <= 720 * 7;
  };
  if (!can_admit(interface_source) || !can_admit(gameplay_source)) return {};
  const int capacity = std::max(minimum_capacity,
      SelectedResolutionProfileDrawScale(interface_source, gameplay_source));
  const auto interface_frame = ProfileGuestFrame(interface_source, capacity);
  const auto gameplay_frame = CompactPortraitRenderTarget(
      ProfileGuestFrame(gameplay_source, capacity), interface_portrait && gameplay_portrait);
  if (!interface_frame.supported || !gameplay_frame.supported) return {};
  // Interface results and startup can keep their whole source. Gameplay can
  // also use its whole source if either it or its pause route is landscape.
  const auto pixels = [capacity](GuestScreenPlan frame) -> DisplayMode {
    return {frame.guest_size.width * capacity, frame.guest_size.height * capacity};
  };
  return {pixels(interface_frame), pixels(gameplay_frame), capacity};
}

// Estimate allocation risk for a planned profile pair. Headroom is live and
// may change before allocation. The traffic estimate is used to rank presets.
inline MobileRenderRisk AssessMobileRenderRisk(DisplayMode interface_pixels, DisplayMode gameplay_pixels,
    bool native_msaa, int capacity, MobileRenderBudget budget, DisplayMode existing_pixels = {},
    bool allow_tall_portrait = false) {
  using namespace mobile_render_budget;
  MobileRenderRisk risk;
  if (capacity < 1 || capacity > 7) return risk;
  const uint64_t interface_area = AlignedPixelCount(interface_pixels, capacity, allow_tall_portrait);
  const uint64_t gameplay_area = AlignedPixelCount(gameplay_pixels, capacity, allow_tall_portrait);
  if (!interface_area || !gameplay_area) return risk;
  const uint64_t existing_area = AlignedPixelCount(existing_pixels, capacity, allow_tall_portrait);
  if ((existing_pixels.width || existing_pixels.height) && !existing_area) return risk;

  const uint64_t largest_area = std::max(interface_area, gameplay_area);
  const uint64_t deferred_area = std::max(largest_area, existing_area);
  // A full-width iOS return at guest 1441x663 and 3x requested 173888 KiB.
  // Model five 4-byte planes at tile-aligned extents and 64 KiB granularity.
  // Keep both contexts' resolve pairs, a deferred block and other ranges.
  if (capacity > 1) {
    const uint64_t interface_block = Align(interface_area * 20, 64 * 1024);
    const uint64_t gameplay_block = Align(gameplay_area * 20, 64 * 1024);
    const uint64_t largest_new_block = std::max(interface_block, gameplay_block);
    const uint64_t deferred_block = Align(deferred_area * 20, 64 * 1024);
    risk.largest_scaled_resolve_block_bytes = deferred_block;
    risk.scaled_resolve_peak_bytes = 2 * (interface_block + gameplay_block) +
        deferred_block + (deferred_block - largest_new_block) + 64 * kMiB;
  }

  // Replacement overlaps old and new attachments. Keep another set while
  // GPU retirement catches up, plus room for staging and guest-side copies.
  const uint64_t overlap = interface_area + gameplay_area + deferred_area;
  const uint64_t attachment_bytes = native_msaa ? 48 : 24;
  risk.gpu_peak_bytes = risk.scaled_resolve_peak_bytes + overlap * attachment_bytes + 64 * kMiB;
  risk.app_peak_bytes = risk.gpu_peak_bytes + overlap * 16 + 64 * kMiB;

  // Leave room for backend work that grows with the multiplier even when the
  // visible target is a narrow portrait crop.
  const uint64_t scaled_work_area = uint64_t(768 * 432) * capacity * capacity;
  const uint64_t work_area = std::max(largest_area, scaled_work_area);
  const uint64_t per_pixel_traffic = (native_msaa ? 224 : 128) + 16 * (capacity - 1);
  risk.gpu_bytes_per_second = work_area * per_pixel_traffic * 60;
  return CheckLimits(risk, budget);
}

inline MobileRenderRisk AssessXboxD3D12Resize(DisplayMode next_pixels, bool native_msaa,
                                              int capacity, MobileRenderBudget budget) {
  using namespace mobile_render_budget;
  MobileRenderRisk risk;
  if (capacity < 1 || capacity > 3) return risk;
  const uint64_t next_area = AlignedPixelCount(next_pixels, capacity);
  if (!next_area) return risk;

  // The app's free headroom already excludes resident and fence-retired resources.
  // A live promotion can add a color/depth pair at the new pitch. Bound each
  // target by one scaled EDRAM period plus final-row padding, at up to 64 bpp.
  // Native 2x AA can use a 4x host attachment on this backend.
  constexpr uint64_t edram_tiles_with_padding = 2048 + 128;
  constexpr uint64_t tile_samples = 80 * 16;
  constexpr uint64_t color_and_depth_bytes = 8 + 8;
  const uint64_t attachments = edram_tiles_with_padding * tile_samples * capacity * capacity *
      color_and_depth_bytes * (native_msaa ? 2 : 1);

  // Charge the new resolve range at a five-plane estimate. Previous ranges
  // remain charged to the app and the backend enforces its own committed limit.
  if (capacity > 1) risk.scaled_resolve_peak_bytes = Align(next_area * 20, 64 * 1024);
  risk.gpu_peak_bytes = attachments + risk.scaled_resolve_peak_bytes + next_area * 16;
  risk.app_peak_bytes = risk.gpu_peak_bytes + 64 * kMiB;
  if (!budget.app_headroom_bytes) {
    risk.reason = MobileRenderRiskReason::kMemoryUnavailable;
  } else if (risk.app_peak_bytes > Percent(budget.app_headroom_bytes, kMemoryUsePercent)) {
    risk.reason = MobileRenderRiskReason::kAppHeadroom;
  } else {
    risk.reason = MobileRenderRiskReason::kNone;
  }
  risk.high = risk.reason != MobileRenderRiskReason::kNone;
  return risk;
}

inline MobileRenderRisk AssessMeasuredMobileResize(DisplayMode current_pixels, DisplayMode next_pixels,
    bool native_msaa, int capacity, MobileRenderBudget budget, const MobileResizeAllocations& live,
    bool allow_tall_portrait = false) {
  using namespace mobile_render_budget;
  if (capacity < 1 || capacity > 7) return {};
  const uint64_t current_area = AlignedPixelCount(current_pixels, capacity, allow_tall_portrait);
  const uint64_t next_area = AlignedPixelCount(next_pixels, capacity, allow_tall_portrait);
  if (!current_area || !next_area) return {};

  // Each Xenos color or depth owner spans at most one EDRAM addressing period
  // at its pitch. The Vulkan cache rounds up to a row of 80x16 sample tiles
  // and clamps to the host image height. Wide landscape owners therefore
  // cannot reach the height limit used by narrow portrait owners.
  constexpr uint64_t max_owner_height = 16384;
  constexpr uint64_t color_and_depth_bytes = 10;
  constexpr uint64_t edram_tiles = 2048;
  const uint64_t tile_width = 80 * capacity;
  const uint64_t tile_height = 16 * capacity;
  const uint64_t samples = native_msaa ? 4 : 1;
  const uint64_t owner_width = Align(next_pixels.width, tile_width);
  const uint64_t max_pitch = Align(next_pixels.width * (native_msaa ? 2 : 1), tile_width) / tile_width;
  // Allow row padding at the largest pitch and 2x MSAA backed by a 4x
  // attachment on devices without native 2x. Charge two replacement pairs.
  const uint64_t owner_samples = std::min(owner_width * max_owner_height * samples,
      (edram_tiles + max_pitch - 1) * tile_width * tile_height * (native_msaa ? 2 : 1));
  const uint64_t owner_peak = 2 * owner_samples * color_and_depth_bytes;
  const uint64_t target_peak = std::max(next_area * (native_msaa ? 48 : 24), owner_peak);
  const uint64_t mailbox_peak = std::max(next_area * 12,
      Align(live.mailbox * std::max(current_area, next_area) / current_area, 64 * 1024));
  const uint64_t next_resolve = live.scaled_resolve_limit ? Align(next_area * 20, 64 * 1024) : 0;
  const uint64_t resolve_merge = next_resolve ? live.largest_scaled_resolve : 0;
  const uint64_t resolve_additional = next_resolve * 2 + resolve_merge;

  MobileRenderRisk risk;
  // Non-segmented resolves reuse the backing reserved for the process's draw
  // scale. The segmented path allocates and merges ranges as the frame grows.
  if (live.scaled_resolve_limit)
    risk.scaled_resolve_peak_bytes = live.scaled_resolves + live.retiring_scaled_resolves + resolve_additional;
  risk.largest_scaled_resolve_block_bytes = next_resolve + resolve_merge;
  // Free headroom already excludes resident and retiring allocations. Charge
  // the replacement plus staging here and the entire resolve pool at its cap.
  risk.gpu_peak_bytes = target_peak + mailbox_peak + resolve_additional + 64 * kMiB;
  risk.app_peak_bytes = risk.gpu_peak_bytes + next_area * 16 + 64 * kMiB;
  return CheckLimits(risk, budget, live.scaled_resolve_limit);
}

inline MobileRenderRisk AssessMobileDownshiftRisk(MobileRenderRisk profile_risk,
    DisplayMode current_pixels, DisplayMode next_pixels, bool native_msaa,
    int capacity, MobileRenderBudget budget, bool allow_tall_portrait = false) {
  if (profile_risk.reason != MobileRenderRiskReason::kAppHeadroom &&
      profile_risk.reason != MobileRenderRiskReason::kGpuHeadroom) return profile_risk;
  if (next_pixels.width <= 0 || next_pixels.height <= 0 ||
      next_pixels.width > current_pixels.width || next_pixels.height > current_pixels.height ||
      (next_pixels.width == current_pixels.width && next_pixels.height == current_pixels.height))
    return profile_risk;

  // A live downshift builds one replacement before retiring the current
  // frame. Cold targets from another route are charged at boot and on
  // upgrades. Resident allocations already reduce the sampled headroom.
  // Keep overlap and the resolve limits in the active replacement estimate.
  return AssessMobileRenderRisk(current_pixels, next_pixels, native_msaa, capacity,
                                budget, current_pixels, allow_tall_portrait);
}

inline MobileRenderPresets SelectMobileRenderPresets(DisplayMode display, bool interface_portrait,
    bool gameplay_portrait, bool native_msaa, MobileRenderBudget budget) {
  using namespace mobile_render_budget;
  MobileRenderPresets presets;
  if (!ValidDisplay(display, interface_portrait || gameplay_portrait)) return presets;
  presets.interface_tier = RecommendedDeviceRenderScale(display, interface_portrait, {});
  const auto gameplay = DeviceRenderScaleChoices(display, gameplay_portrait);
  presets.quality_tier = presets.performance_tier = std::stoi(gameplay.front().token);
  if (!budget.app_headroom_bytes || !budget.gpu_headroom_bytes || !budget.gpu_bytes_per_second ||
      budget.thermal_limited) return presets;

  for (const auto& choice : gameplay) {
    const int tier = std::stoi(choice.token);
    const auto plan = PlanMobileRenderExtents(display, interface_portrait, gameplay_portrait,
                                               presets.interface_tier, tier);
    const auto risk = AssessMobileRenderRisk(plan.interface_pixels, plan.gameplay_pixels,
                                              native_msaa, plan.capacity, budget);
    // Measured transfer throughput is a proxy for GPU render traffic. It can
    // rule out a trial preset and needs a separate device cadence check.
    if (risk.high ||
        risk.gpu_bytes_per_second > Percent(budget.gpu_bytes_per_second, kQualityBandwidthUsePercent))
      continue;
    presets.quality_tier = tier;
    if (risk.gpu_bytes_per_second <= Percent(budget.gpu_bytes_per_second, kPerformanceBandwidthUsePercent))
      presets.performance_tier = tier;
  }
  return presets;
}

inline MobileModeCeiling PlanMobileModeCeiling(DisplayMode display, bool interface_portrait,
    bool gameplay_portrait, bool native_msaa, MobileRenderBudget budget, bool adaptive) {
  MobileModeCeiling ceiling;
  const auto minimum = PlanMobileRenderExtents(display, interface_portrait, gameplay_portrait, 720, 720);
  ceiling.capacity = std::max(1, minimum.capacity);
  if (!adaptive || budget.thermal_limited || !budget.app_headroom_bytes || !budget.gpu_headroom_bytes)
    return ceiling;
  auto menu = MobileModeTiers(display, interface_portrait, 5040);
  auto game = MobileModeTiers(display, gameplay_portrait, 5040);
  while (menu.size() > 1 || game.size() > 1) {
    const auto extents = PlanMobileRenderExtents(display, interface_portrait, gameplay_portrait,
                                                  menu.back(), game.back(), ceiling.capacity);
    if (!AssessMobileRenderRisk(extents.interface_pixels, extents.gameplay_pixels, native_msaa,
                                extents.capacity, budget).high)
      return {menu.back(), game.back(), extents.capacity};
    if (menu.size() > 1 && (game.size() == 1 || menu.back() >= game.back())) menu.pop_back();
    else game.pop_back();
  }
  return ceiling;
}

// Metal uses unified memory and MoltenVK backs scaled resolves on demand.
// Reserve a bounded multiplier from device limits rather than today's free
// memory. Live trials still check process and GPU headroom before resizing.
inline MobileRenderBudget IOSMobileCapacityBudget(const MobileRenderBudget& device) {
  return {.app_headroom_bytes = device.physical_memory_bytes / 3,
          .gpu_headroom_bytes = device.physical_memory_bytes / 4,
          .physical_memory_bytes = device.physical_memory_bytes,
          .gpu_max_buffer_bytes = device.gpu_max_buffer_bytes};
}

inline MobileRenderBudget IOSLiveResizeBudget(MobileRenderBudget live) {
  // A lower tier still needs a replacement and can retain prior EDRAM owners.
  // Reserve process headroom through the first GPU submissions at the new tier.
  live.app_headroom_reserve_bytes = 384ull << 20;
  return live;
}

inline MobileRenderBudget IOSDrawableResizeBudget(MobileRenderBudget live) {
  // The measured replacement already charges the old/new drawable overlap,
  // attachment and resolve backing, plus staging. Keep a minimum OS reserve
  // alongside the percentage limit while a required drawable resize catches up.
  live.app_headroom_reserve_bytes = 128ull << 20;
  return live;
}

inline int IOSInterfaceEntryCeiling(DisplayMode drawable, int scale, int interface_tier,
                                    int gameplay_tier, DisplayMode current,
                                    bool allow_tall_portrait = false) {
  const int ceiling = std::max(720, std::min({interface_tier, gameplay_tier,
                                             current.height + scale / 2}));
  const auto next = PlanMobileWindowFrame(drawable, ceiling, scale, allow_tall_portrait).target;
  // A change of orientation or crop can widen the frame even at the same tier.
  return next.supported && next.guest_size.width * scale <= current.width ? ceiling : 720;
}

inline int IOSStartupInterfaceTier(DisplayMode display, bool interface_portrait,
    bool gameplay_portrait, bool native_msaa, MobileModeCeiling ceiling,
    MobileRenderBudget live, bool adaptive) {
  if (!adaptive || live.thermal_critical) return 720;
  // Start the splash and full-width autosave warning with a bounded tier
  // already allocated. Leave the higher interface tiers for live sampling.
  const auto tiers = MobileModeTiers(display, interface_portrait, std::min(1440, ceiling.interface_tier));
  for (auto it = tiers.rbegin(); it != tiers.rend() && *it > 720; ++it) {
    const auto extents = PlanMobileRenderExtents(display, interface_portrait,
        gameplay_portrait, *it, 720, ceiling.capacity);
    if (extents.capacity == ceiling.capacity && !AssessMobileRenderRisk(
        extents.interface_pixels, extents.gameplay_pixels, native_msaa, extents.capacity, live).high)
      return *it;
  }
  return 720;
}

inline int IOSStartupGameplayTier(DisplayMode display, bool interface_portrait,
    bool gameplay_portrait, bool native_msaa, MobileModeCeiling ceiling,
    MobileRenderBudget live, int interface_tier, MobileRenderScaleMode mode) {
  if (!IsAdaptiveMobileMode(mode)) return 720;
  const auto tiers = MobileModeTiers(display, gameplay_portrait, ceiling.gameplay_tier);
  // Before a song supplies cadence samples, budget a fraction of the admitted
  // interface's pixel density for the busier scene. Performance budgets half
  // as many pixels as Quality for its twice-as-high cadence target.
  const uint64_t interface_density = uint64_t(interface_tier) * interface_tier;
  const uint64_t pixels_per_frame = interface_density * 20 / MobileModeFrameTarget(mode);
  for (auto it = tiers.rbegin(); it != tiers.rend() && *it > 720; ++it) {
    if (uint64_t(*it) * *it > pixels_per_frame) continue;
    const auto extents = PlanMobileRenderExtents(display, interface_portrait,
        gameplay_portrait, interface_tier, *it, ceiling.capacity);
    if (extents.capacity == ceiling.capacity && !AssessMobileRenderRisk(
        extents.interface_pixels, extents.gameplay_pixels, native_msaa, extents.capacity, live).high)
      return *it;
  }
  return 720;
}

}  // namespace rb_blitz::settings
