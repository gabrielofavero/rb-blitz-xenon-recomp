// SPDX-License-Identifier: GPL-2.0-only
#pragma once

#include <algorithm>
#include <cstdint>
#include <limits>
#include <string>
#include <string_view>

#include "settings/portrait_render_target.h"
#include "settings/resolution_profiles.h"

namespace rb_blitz::settings {

struct MobileRenderBudget {
  uint64_t app_headroom_bytes = 0;
  uint64_t gpu_headroom_bytes = 0;
  uint64_t gpu_bytes_per_second = 0;
  bool thermal_limited = false;
  uint64_t physical_memory_bytes = 0;
  uint64_t gpu_max_buffer_bytes = 0;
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

struct MobileRenderPresets {
  int interface_tier = 720;
  int performance_tier = 720;
  int quality_tier = 720;

  bool quality_offered() const { return quality_tier != performance_tier; }
};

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

inline uint64_t AlignedPixelCount(DisplayMode extent, int capacity) {
  if (extent.width <= 0 || extent.height <= 0 ||
      extent.width > 1920 * capacity || extent.height > 720 * capacity) return 0;
  const uint64_t tile = 32 * capacity;
  return Align(extent.width, tile) * Align(extent.height, tile);
}

}  // namespace mobile_render_budget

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
    bool native_msaa, int capacity, MobileRenderBudget budget, DisplayMode existing_pixels = {}) {
  using namespace mobile_render_budget;
  MobileRenderRisk risk;
  if (capacity < 1 || capacity > 7) return risk;
  const uint64_t interface_area = AlignedPixelCount(interface_pixels, capacity);
  const uint64_t gameplay_area = AlignedPixelCount(gameplay_pixels, capacity);
  if (!interface_area || !gameplay_area) return risk;
  const uint64_t existing_area = AlignedPixelCount(existing_pixels, capacity);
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
  // MoltenVK reports system memory as its unified device-local heap. The
  // backend reserves three quarters of that heap and independently caps iOS
  // scaled resolve backing at 512 MiB.
  const uint64_t resolve_limit = budget.physical_memory_bytes
      ? std::min(kScaledResolveLimit, budget.physical_memory_bytes / 4) : kScaledResolveLimit;
  if (risk.scaled_resolve_peak_bytes > resolve_limit ||
      (budget.gpu_max_buffer_bytes &&
       risk.largest_scaled_resolve_block_bytes > budget.gpu_max_buffer_bytes))
    risk.reason = MobileRenderRiskReason::kScaledResolveLimit;
  else if (!budget.app_headroom_bytes || !budget.gpu_headroom_bytes)
    risk.reason = MobileRenderRiskReason::kMemoryUnavailable;
  else if (risk.app_peak_bytes > Percent(budget.app_headroom_bytes, kMemoryUsePercent))
    risk.reason = MobileRenderRiskReason::kAppHeadroom;
  else if (risk.gpu_peak_bytes > Percent(budget.gpu_headroom_bytes, kMemoryUsePercent))
    risk.reason = MobileRenderRiskReason::kGpuHeadroom;
  else
    risk.reason = MobileRenderRiskReason::kNone;
  risk.high = risk.reason != MobileRenderRiskReason::kNone;
  return risk;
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

}  // namespace rb_blitz::settings
