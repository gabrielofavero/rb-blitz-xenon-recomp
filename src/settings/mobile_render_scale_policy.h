// SPDX-License-Identifier: GPL-2.0-only
#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <optional>
#include <string_view>
#include <utility>
#include <vector>

namespace rb_blitz::settings {

enum class MobileRenderScaleMode { kInactive, kQuality, kPerformance, kPerformancePlus, kXbox1080 };

constexpr MobileRenderScaleMode ParseMobileRenderScaleMode(std::string_view token) {
  if (token == "quality") return MobileRenderScaleMode::kQuality;
  if (token == "performance") return MobileRenderScaleMode::kPerformance;
  if (token == "performance_plus") return MobileRenderScaleMode::kPerformancePlus;
  if (token == "xbox_1080") return MobileRenderScaleMode::kXbox1080;
  return MobileRenderScaleMode::kInactive;
}

constexpr bool IsAdaptiveMobileMode(MobileRenderScaleMode mode) {
  return mode == MobileRenderScaleMode::kQuality || mode == MobileRenderScaleMode::kPerformance;
}

constexpr std::string_view MobileRenderScaleModeToken(MobileRenderScaleMode mode) {
  switch (mode) {
    case MobileRenderScaleMode::kQuality: return "quality";
    case MobileRenderScaleMode::kPerformance: return "performance";
    case MobileRenderScaleMode::kPerformancePlus: return "performance_plus";
    case MobileRenderScaleMode::kXbox1080: return "xbox_1080";
    case MobileRenderScaleMode::kInactive: return "manual";
  }
  return "manual";
}

constexpr int MobileModeFrameTarget(MobileRenderScaleMode mode, int frame_limit = 0) {
  const int target = mode == MobileRenderScaleMode::kQuality ? 30 : 60;
  return frame_limit > 0 ? std::min(target, frame_limit) : target;
}

constexpr MobileRenderScaleMode DesktopContextScaleMode(MobileRenderScaleMode mode, bool gameplay) {
  // The 60 FPS adaptive target only applies to gameplay frames.
  if (!gameplay && mode == MobileRenderScaleMode::kPerformance)
    return MobileRenderScaleMode::kQuality;
  if (gameplay && mode == MobileRenderScaleMode::kPerformancePlus)
    return MobileRenderScaleMode::kPerformance;
  return mode;
}

enum class MobileScaleCadence { kSlow, kNearTarget, kAtTarget };

constexpr MobileScaleCadence ClassifyMobileScaleCadence(double fps, int target,
                                                        double fps_per_frame) {
  // Count-based samples have a one-frame boundary error. Also allow a small
  // margin for a display or pacer delivering slightly below its nominal rate.
  if (fps + fps_per_frame >= target || fps >= target * .98)
    return MobileScaleCadence::kAtTarget;
  if (fps >= target * .97) return MobileScaleCadence::kNearTarget;
  return MobileScaleCadence::kSlow;
}

constexpr bool IOSResizeCadenceAllowsPromotion(std::size_t sample_count, double p95_ms,
    double longest_ms, double present_fps, int target, double fps_per_frame) {
  if (sample_count < 8 || target <= 0) return false;
  const double frame_ms = 1000.0 / target;
  return p95_ms > 0 && p95_ms <= frame_ms * 1.20 &&
      longest_ms >= p95_ms && longest_ms <= frame_ms * 3 &&
      ClassifyMobileScaleCadence(present_fps, target, fps_per_frame) == MobileScaleCadence::kAtTarget;
}

enum class MobileScaleHold { kSampling, kCadence, kThermal, kCooldown, kFloor, kCeiling, kRefused };

constexpr std::string_view MobileScaleHoldToken(MobileScaleHold hold) {
  switch (hold) {
    case MobileScaleHold::kSampling: return "sampling";
    case MobileScaleHold::kCadence: return "cadence";
    case MobileScaleHold::kThermal: return "thermal";
    case MobileScaleHold::kCooldown: return "cooldown";
    case MobileScaleHold::kFloor: return "floor";
    case MobileScaleHold::kCeiling: return "ceiling";
    case MobileScaleHold::kRefused: return "renderer_refused";
  }
  return "unknown";
}

// A controller owns one context. It changes the running tier only after the
// guest has installed its target. Sustained cadence drives the next trial.
class MobileScaleController {
 public:
  void Reset(MobileRenderScaleMode mode, std::vector<int> tiers, int initial_tier = 720) {
    mode_ = mode;
    tiers_ = std::move(tiers);
    refused_.assign(tiers_.size(), false);
    const auto initial = std::find(tiers_.begin(), tiers_.end(), initial_tier);
    applied_ = initial != tiers_.end() ? std::size_t(initial - tiers_.begin()) : 0;
    pending_.reset();
    cooldown_ = 0;
    ClearCadence();
  }

  void SetMode(MobileRenderScaleMode mode) {
    if (mode == mode_) return;
    mode_ = mode;
    pending_.reset();
    cooldown_ = 0;
    ClearCadence();
  }

  void SetIOSMode(MobileRenderScaleMode mode) {
    // Performance+ can retire the allocations that blocked a previous trial.
    // Recheck the ladder through normal cadence and live memory admission.
    if (mode_ == MobileRenderScaleMode::kPerformancePlus && IsAdaptiveMobileMode(mode))
      std::fill(refused_.begin(), refused_.end(), false);
    SetMode(mode);
  }

  // Seed an inactive context from the frame it will replace. Keep known
  // allocation refusals and let normal cadence govern future increases.
  int LimitForContextEntry(int ceiling) {
    while (applied_ > 0 && (tiers_[applied_] > ceiling || refused_[applied_]))
      --applied_;
    Defer();
    return tiers_[applied_];
  }

  std::optional<int> EnforceFixedTier() {
    if (mode_ != MobileRenderScaleMode::kPerformancePlus || !applied_ || pending_) return {};
    return Propose(0);
  }

  // A player-selected preset can skip intermediate tiers. A failed allocation
  // stays refused until the player changes modes.
  std::optional<int> RequestFixedTier(int tier) {
    if (pending_ || tiers_.empty() || tiers_[applied_] == tier) return {};
    const auto it = std::find(tiers_.begin(), tiers_.end(), tier);
    if (it == tiers_.end()) return {};
    const auto index = std::size_t(it - tiers_.begin());
    if (refused_[index]) return {};
    return Propose(index);
  }

  std::optional<int> ReduceForThermalPressure() {
    if (!IsAdaptiveMobileMode(mode_) || pending_) return {};
    return LowerTier(false);
  }

  std::optional<int> TryLowerTierAfterDeferral() {
    if (!pending_ || *pending_ >= applied_) return {};
    for (std::size_t i = *pending_; i > 0; --i) {
      if (!refused_[i - 1]) return Propose(i - 1);
    }
    return {};
  }

  // An orientation change can retain an already admitted pixel density.
  // Try that tier once, after the ordinary cadence checks have passed.
  int PreferPendingPromotion(int tier) {
    if (!pending_ || *pending_ <= applied_ || tier <= tiers_[*pending_])
      return pending_ ? tiers_[*pending_] : this->tier();
    const auto found = std::lower_bound(tiers_.begin(), tiers_.end(), tier);
    if (found == tiers_.end() || *found != tier || refused_[found - tiers_.begin()])
      return tiers_[*pending_];
    return Propose(found - tiers_.begin());
  }

  std::optional<int> RetryAdjacentPromotion() {
    if (!pending_ || *pending_ <= applied_ + 1 || refused_[applied_ + 1]) return {};
    return Propose(applied_ + 1);
  }

  std::optional<int> Observe(double fps, bool pressure, double fps_per_frame = 0,
                             int frame_limit = 0, bool can_raise = true, bool delivery_steady = true,
                             bool estimate_density = false, bool allow_cadence_floor = true) {
    if (!IsAdaptiveMobileMode(mode_) || tiers_.empty() || pending_) return {};
    const int target = MobileModeFrameTarget(mode_, frame_limit);
    const auto cadence = ClassifyMobileScaleCadence(fps, target, fps_per_frame);
    hold_ = MobileScaleHold::kCadence;
    if (pressure || cadence == MobileScaleCadence::kSlow) {
      steady_windows_ = 0;
      if (slow_windows_ < 2) ++slow_windows_;
      if (!pressure && slow_windows_ < 2) return {};
      if (!pressure && estimate_density && std::isfinite(fps) && fps > 0.) {
        // Pixel work varies with area. Use the estimate to select a trial,
        // then measure again because fixed work does not scale with pixels.
        const double height = tier() * std::sqrt(fps / target);
        for (std::size_t i = applied_; i > 0; --i) {
          if (!refused_[i - 1] && tiers_[i - 1] <= height) return Propose(i - 1);
        }
        return LowerTier(height < tiers_.front());
      }
      return LowerTier(pressure || (allow_cadence_floor && !estimate_density && fps < target * .8));
    }

    slow_windows_ = 0;
    if (!can_raise) {
      steady_windows_ = 0;
      hold_ = MobileScaleHold::kThermal;
      return {};
    }
    if (cooldown_ != 0) {
      --cooldown_;
      hold_ = MobileScaleHold::kCooldown;
      return {};
    }
    if (cadence == MobileScaleCadence::kNearTarget || !delivery_steady) {
      steady_windows_ = 0;
      return {};
    }
    if (applied_ + 1 == tiers_.size()) {
      hold_ = MobileScaleHold::kCeiling;
      return {};
    }
    if (refused_[applied_ + 1]) {
      hold_ = MobileScaleHold::kRefused;
      return {};
    }
    hold_ = MobileScaleHold::kSampling;
    if (steady_windows_ < 3) ++steady_windows_;
    if (steady_windows_ >= 3) {
      std::size_t candidate = applied_ + 1;
      if (estimate_density) {
        const double height = tier() * std::sqrt(fps / target);
        while (candidate + 1 < tiers_.size() && tiers_[candidate + 1] <= height &&
               !refused_[candidate + 1]) ++candidate;
      }
      return Propose(candidate);
    }
    return {};
  }

  MobileScaleHold hold() const { return hold_; }
  int tier() const { return tiers_.empty() ? 720 : tiers_[applied_]; }
  int ceiling() const { return tiers_.empty() ? 720 : tiers_.back(); }

  void Acknowledge(int tier, bool applied, bool estimate_density = false) {
    if (!pending_ || tiers_[*pending_] != tier) return;
    refused_[*pending_] = !applied;
    if (!applied || *pending_ < applied_) cooldown_ = applied && estimate_density ? 2 : 8;
    if (applied) applied_ = *pending_;
    pending_.reset();
    ClearCadence();
  }

  void Defer() {
    pending_.reset();
    ClearCadence();
  }

  void ClearCadence() {
    slow_windows_ = 0;
    steady_windows_ = 0;
    hold_ = MobileScaleHold::kSampling;
  }

 private:
  std::optional<int> LowerTier(bool floor_first) {
    for (std::size_t step = 0; step < applied_; ++step) {
      const std::size_t index = floor_first ? step : applied_ - step - 1;
      if (!refused_[index]) return Propose(index);
    }
    hold_ = applied_ ? MobileScaleHold::kRefused : MobileScaleHold::kFloor;
    return {};
  }

  int Propose(std::size_t index) {
    pending_ = index;
    return tiers_[index];
  }

  MobileRenderScaleMode mode_ = MobileRenderScaleMode::kInactive;
  std::vector<int> tiers_;
  std::vector<bool> refused_;
  std::size_t applied_ = 0;
  std::optional<std::size_t> pending_;
  unsigned slow_windows_ = 0;
  unsigned steady_windows_ = 0;
  unsigned cooldown_ = 0;
  MobileScaleHold hold_ = MobileScaleHold::kSampling;
};

}  // namespace rb_blitz::settings
